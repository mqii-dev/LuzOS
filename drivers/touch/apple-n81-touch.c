// SPDX-License-Identifier: GPL-2.0
/*
 * apple-n81-touch - multitouch do iPod touch 4 (n81ap, Apple A4/S5L8930)
 *
 * Controlador Apple "N1" (firmware N1F55,1 do N81.mtprops) ligado no SPI1,
 * protocolo da familia Zephyr2/HBPP: upload do "Constructed Firmware" a
 * cada boot, calibracao opcional, EXECUTE, negociacao E2/reports e frames
 * EA/EB com header 0x44 + dedos de 30 bytes.
 *
 * Ligacoes (device tree do iOS n90/n92, mesmas no n81; ver README da
 * build-v2-touch): SPI1 0x82100000, reset GPIO 0x204 (linear 20),
 * ATN/IRQ GPIO 0x205 (linear 21), CS GPIO 0x601 (linear 49), clock de
 * referencia = PMU (Dialog D1815, I2C0 0x83200000 addr 0xE8) GPIO0,
 * alimentacao = PMU LDO10 (reg 0x15 bit 0x10; no iPhone 4 e LDO12).
 *
 * Driver autocontido de proposito (MMIO direto de SPI/GPIO/PMGR/I2C0):
 * a arvore ainda nao tem SPI/GPIO/I2C do S5L8930, e o kit v5 precisa de
 * touch sem depender dessas frentes. Quando existirem drivers de
 * barramento, este arquivo deve migrar para spi_device + gpiod.
 *
 * NADA aqui foi testado em hardware ainda. Cada etapa loga com prefixo
 * "n81-touch:" e o estado fica em /sys/.../state para diagnostico na
 * tela/dmesg. Firmware e calibracao sao blobs privados do aparelho da
 * dona, carregados via request_firmware, nunca embutidos neste fonte.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/firmware.h>
#include <linux/of.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/ktime.h>

/* --- registradores SPI (layout spi-apple / OpeniBoot plat-a4) --- */
#define SPI_CTRL	0x00
#define SPI_CTRL_RUN	BIT(0)
#define SPI_CTRL_TXRST	BIT(2)
#define SPI_CTRL_RXRST	BIT(3)
#define SPI_CFG		0x04
#define SPI_CFG_CPHA	BIT(1)
#define SPI_CFG_CPOL	BIT(2)
#define SPI_CFG_ENSCK_MASTER 0x18
#define SPI_CFG_MODE_IRQ 0x20
#define SPI_CFG_CLKSRC	BIT(14)	/* NCLK no OpeniBoot plat-a4 */
#define SPI_CFG_IE	0x180	/* RX-complete | TX/RX-thresh */
#define SPI_CFG_IE_TXC	BIT(21)
#define SPI_STATUS	0x08
#define SPI_PIN		0x0c
#define SPI_TXDATA	0x10
#define SPI_RXDATA	0x20
#define SPI_CLKDIV	0x30
#define SPI_RXCNT	0x34
#define SPI_WORD_DELAY	0x38
#define SPI_TXCNT	0x4c
#define SPI_FIFO_DEPTH	0x1f
#define SPI_TX_LEVEL(st) (((st) >> 6) & 0x1f)
#define SPI_RX_LEVEL(st) (((st) >> 11) & 0x1f)

/* --- GPIO S5L8930: 1 registrador por pino, base + 4*linear --- */
#define GPIO_MODE_MASK	0x27e
#define GPIO_IN		0x210
#define GPIO_OUT_LOW	0x212
#define GPIO_OUT_HIGH	0x213

/* --- PMGR clock-gates: janela PMGR+0x1010, gate g em +4*g --- */
#define GATE_SPI1	0x2c
#define GATE_I2C0	0x39

/* --- PMU D1815 --- */
#define PMU_ADDR8	0xe8
#define PMU_LDO10_REG	0x15
#define PMU_LDO10_MASK	0x10
#define PMU_GPIO0_REG	0x50
#define PMU_GPIO0_CLOCK	0x51	/* clock 32k high-Z (T4: "native clock 51") */

#define MAX_FINGERS	10
#define FRAME_MAX	0x300
#define RAW_X_MAX_DEF	5000
#define RAW_Y_MAX_DEF	7500

enum n81_state {
	ST_PROBE, ST_WAIT_FW, ST_BRINGUP, ST_RUNNING, ST_FAILED,
};

struct n81_touch {
	struct device *dev;
	struct input_dev *input;
	void __iomem *spi, *gpio, *pmgr, *i2c0;
	struct delayed_work bringup_work, poll_work;
	struct mutex lock;		/* serializa SPI */
	enum n81_state state;
	char last_error[96];
	int bringup_tries;

	u32 reset_pin, atn_pin, cs_pin;
	u32 clkdiv_frame, clkdiv_fw, cs_delay_us, poll_ms;
	u32 raw_x_max, raw_y_max, size_x, size_y;
	bool atn_active_low, no_pmu, flip_nop;
	const char *fw_name, *cal_name;
	u8 seq;
	int family, chip_id;
	unsigned long frames, finger_frames, frame_errors, atn_polls;
	int last_x, last_y, last_fingers;
	u8 *txbuf, *rxbuf;
};

static bool debug_frames;
module_param(debug_frames, bool, 0644);
MODULE_PARM_DESC(debug_frames, "hexdump dos primeiros frames e dos erros");

#define tlog(t, fmt, ...) dev_info((t)->dev, "n81-touch: " fmt, ##__VA_ARGS__)
#define terr(t, fmt, ...) dev_err((t)->dev, "n81-touch: " fmt, ##__VA_ARGS__)

static void set_state(struct n81_touch *t, enum n81_state st, const char *err)
{
	t->state = st;
	if (err)
		strscpy(t->last_error, err, sizeof(t->last_error));
}

/* ---------- GPIO / PMGR ---------- */
static u32 gpio_reg(struct n81_touch *t, u32 pin)
{
	return readl(t->gpio + 4 * pin);
}
static int gpio_level(struct n81_touch *t, u32 pin)
{
	return gpio_reg(t, pin) & 1;
}
static void gpio_write(struct n81_touch *t, u32 pin, u32 val)
{
	u32 old = gpio_reg(t, pin);
	u32 new = (old & ~GPIO_MODE_MASK) | (val & GPIO_MODE_MASK);

	if (pin == t->reset_pin || pin == t->cs_pin)
		new = (new & ~1) | (val & 1);
	writel(new, t->gpio + 4 * pin);
}
static bool atn_asserted(struct n81_touch *t)
{
	int lvl = gpio_level(t, t->atn_pin);

	return t->atn_active_low ? !lvl : !!lvl;
}
static void gate_enable(struct n81_touch *t, u32 gate, const char *name)
{
	void __iomem *r = t->pmgr + 4 * gate;
	u32 v = readl(r);
	int i;

	tlog(t, "gate %s (0x%02x) = 0x%08x na entrada\n", name, gate, v);
	if ((v & 0xf) == 0xf)
		return;
	writel(v | 0xf, r);
	for (i = 0; i < 1000; i++) {
		v = readl(r);
		if ((v & 0xf) == ((v >> 4) & 0xf))
			break;
		udelay(10);
	}
	tlog(t, "gate %s apos enable = 0x%08x\n", name, readl(r));
}

/* ---------- PMU via I2C0 (polling, sequencia do pmutool/OpeniBoot) ---------- */
static int pmu_xfer(struct n81_touch *t, bool write, u8 reg, u8 *buf, int len)
{
	u32 st = 0;
	int i, tries;

	writel(readl(t->i2c0 + 0x0c), t->i2c0 + 0x0c);
	writel(PMU_ADDR8 >> 1, t->i2c0 + 0x00);
	writel(0, t->i2c0 + 0x14);
	writel(reg, t->i2c0 + 0x10);
	writel(len, t->i2c0 + 0x18);
	if (write)
		for (i = 0; i < len; i++)
			writel(buf[i], t->i2c0 + 0x20);
	writel((write ? 1 : 0) | 4, t->i2c0 + 0x24);
	for (tries = 0; tries < 2000 && !(st = readl(t->i2c0 + 0x0c)); tries++)
		udelay(50);
	if (!st)
		return -ETIMEDOUT;
	if (st & 0x20) {
		writel(st, t->i2c0 + 0x0c);
		return -EIO;
	}
	if (!write)
		for (i = 0; i < len; i++)
			buf[i] = readl(t->i2c0 + 0x20);
	writel(st, t->i2c0 + 0x0c);
	return 0;
}
static int pmu_rmw(struct n81_touch *t, u8 reg, u8 mask, u8 val, const char *what)
{
	u8 old, new;
	int ret = pmu_xfer(t, false, reg, &old, 1);

	if (ret) {
		terr(t, "PMU %s: leitura reg 0x%02x falhou (%d)\n", what, reg, ret);
		return ret;
	}
	new = (old & ~mask) | (val & mask);
	if (new == old) {
		tlog(t, "PMU %s: reg 0x%02x ja = 0x%02x\n", what, reg, old);
		return 0;
	}
	ret = pmu_xfer(t, true, reg, &new, 1);
	if (!ret)
		pmu_xfer(t, false, reg, &new, 1);
	tlog(t, "PMU %s: reg 0x%02x 0x%02x -> 0x%02x%s\n", what, reg, old, new,
	     ret ? " (ESCRITA FALHOU)" : "");
	return ret;
}

/* ---------- SPI polling ---------- */
static void spi_setup(struct n81_touch *t, u32 clkdiv)
{
	writel(0, t->spi + SPI_CTRL);
	writel(clkdiv, t->spi + SPI_CLKDIV);
	writel(SPI_CFG_ENSCK_MASTER | SPI_CFG_CPHA | SPI_CFG_CPOL |
	       SPI_CFG_MODE_IRQ | SPI_CFG_CLKSRC, t->spi + SPI_CFG);
	writel(2, t->spi + SPI_PIN);	/* CS do controlador inativo */
}

/* Transferencia full-duplex (rx NULL = so TX). CS e do chamador. */
static int spi_xfer(struct n81_touch *t, const u8 *tx, u8 *rx, int len,
		    u32 clkdiv)
{
	int tx_done = 0, rx_done = 0;
	ktime_t deadline = ktime_add_ms(ktime_get(), 200 + len / 16);

	spi_setup(t, clkdiv);
	writel(SPI_CTRL_TXRST | SPI_CTRL_RXRST, t->spi + SPI_CTRL);
	writel(rx ? len : 0, t->spi + SPI_RXCNT);
	writel(len, t->spi + SPI_TXCNT);
	writel(readl(t->spi + SPI_CFG) | SPI_CFG_IE | SPI_CFG_IE_TXC,
	       t->spi + SPI_CFG);
	while (tx_done < len && tx_done < SPI_FIFO_DEPTH)
		writel(tx[tx_done++], t->spi + SPI_TXDATA);
	writel(SPI_CTRL_RUN, t->spi + SPI_CTRL);

	while (rx ? rx_done < len
		  : tx_done < len || SPI_TX_LEVEL(readl(t->spi + SPI_STATUS))) {
		u32 st = readl(t->spi + SPI_STATUS);
		int avail, space;

		if (rx) {
			avail = min_t(int, SPI_RX_LEVEL(st), len - rx_done);
			while (avail-- > 0)
				rx[rx_done++] = readl(t->spi + SPI_RXDATA);
		}
		space = SPI_FIFO_DEPTH - SPI_TX_LEVEL(st);
		while (space-- > 0 && tx_done < len)
			writel(tx[tx_done++], t->spi + SPI_TXDATA);
		if (ktime_after(ktime_get(), deadline)) {
			terr(t, "SPI timeout len=%d tx=%d rx=%d status=0x%08x\n",
			     len, tx_done, rx_done, st);
			writel(0, t->spi + SPI_CTRL);
			return -ETIMEDOUT;
		}
		udelay(2);
	}
	writel(0, t->spi + SPI_CTRL);
	writel(readl(t->spi + SPI_STATUS), t->spi + SPI_STATUS);
	return 0;
}

static int mt_txrx(struct n81_touch *t, const u8 *tx, u8 *rx, int len,
		   u32 clkdiv)
{
	int ret;

	gpio_write(t, t->cs_pin, GPIO_OUT_LOW);
	udelay(t->cs_delay_us);
	ret = spi_xfer(t, tx, rx, len, clkdiv);
	gpio_write(t, t->cs_pin, GPIO_OUT_HIGH);
	return ret;
}
static int mt_tx(struct n81_touch *t, const u8 *tx, int len, u32 clkdiv)
{
	return mt_txrx(t, tx, NULL, len, clkdiv);
}

/* ---------- HBPP (bootloader) ---------- */
/* Espera ATN e le o ACK de 2 bytes. Retorna ACK ou 0xFFFF em timeout. */
static u16 hbpp_ack(struct n81_touch *t, int timeout_ms)
{
	u8 tx[2] = { 0x1a, 0xa1 }, rx[2] = { 0, 0 };
	int waited = 0;

	while (!atn_asserted(t)) {
		if (waited >= timeout_ms)
			return 0xffff;
		msleep(1);
		waited++;
	}
	if (mt_txrx(t, tx, rx, 2, t->clkdiv_frame))
		return 0xfffe;
	return (rx[0] << 8) | rx[1];
}

static int hbpp_upload(struct n81_touch *t, const u8 *fw, int len)
{
	int try;
	u16 ack = 0;

	for (try = 0; try < 5; try++) {
		tlog(t, "upload firmware %d bytes (tentativa %d, clkdiv %u)\n",
		     len, try + 1, t->clkdiv_fw);
		if (mt_tx(t, fw, len, t->clkdiv_fw))
			continue;
		ack = hbpp_ack(t, 2000);
		tlog(t, "ACK pos-firmware = 0x%04x (esperado 0x4bc1), ATN=%d\n",
		     ack, gpio_level(t, t->atn_pin));
		if (ack == 0x4bc1)
			return 0;
	}
	return -EIO;
}

/* Pacote de dados do bootloader (calibracao), formato middle-endian z2. */
static int hbpp_load_cal(struct n81_touch *t, const u8 *cal, int len)
{
	u32 addr = 0x400200;
	int left = (len + 3) & ~3;

	while (left > 0) {
		int chunk = min(left, 0x3f0), i, try;
		u32 cksum = 0;
		u8 *o = t->txbuf;

		memset(o, 0, chunk + 0x10);
		o[0] = 0x18; o[1] = 0xe1; o[2] = 0x30; o[3] = 0x01;
		o[4] = ((chunk >> 2) >> 10) & 0xff;
		o[5] = (chunk >> 2) & 0xff;
		o[6] = (addr >> 8) & 0xff; o[7] = addr & 0xff;
		o[8] = (addr >> 24) & 0xff; o[9] = (addr >> 16) & 0xff;
		for (i = 4; i < 10; i++)
			cksum += o[i];
		o[10] = cksum >> 8; o[11] = cksum;
		for (i = 0; i + 3 < chunk; i += 4) {
			const u8 *d = cal + i;

			o[12 + i] = d[1]; o[13 + i] = d[0];
			o[14 + i] = d[3]; o[15 + i] = d[2];
		}
		cksum = 0;
		for (i = 12; i < chunk + 12; i++)
			cksum += o[i];
		o[chunk + 12] = cksum >> 8; o[chunk + 13] = cksum;
		o[chunk + 14] = cksum >> 24; o[chunk + 15] = cksum >> 16;

		for (try = 0; try < 5; try++) {
			u16 ack;

			if (mt_tx(t, o, chunk + 0x10, t->clkdiv_fw))
				continue;
			ack = hbpp_ack(t, 2000);
			if (ack == 0x4bc1)
				break;
			tlog(t, "cal @0x%x ACK=0x%04x (tentativa %d)\n",
			     addr, ack, try + 1);
		}
		if (try == 5)
			return -EIO;
		addr += chunk;
		cal += chunk;
		left -= chunk;
	}
	return 0;
}

static u32 hbpp_read_reg(struct n81_touch *t, u32 addr)
{
	u8 tx[8], rx[8];
	u32 cksum = 0;
	int i, waited = 0;

	tx[0] = 0x1c; tx[1] = 0x73;
	tx[2] = addr >> 8; tx[3] = addr; tx[4] = addr >> 24; tx[5] = addr >> 16;
	for (i = 2; i < 6; i++)
		cksum += tx[i];
	tx[6] = cksum >> 8; tx[7] = cksum;
	if (mt_txrx(t, tx, rx, 8, t->clkdiv_frame))
		return 0xffffffff;
	while (!atn_asserted(t) && waited++ < 1000)
		msleep(1);
	/* long ACK: 1a a1 18 e1 18 e1 18 e1 -> valor nos bytes 2..5 */
	memcpy(tx, "\x1a\xa1\x18\xe1\x18\xe1\x18\xe1", 8);
	if (mt_txrx(t, tx, rx, 8, t->clkdiv_frame))
		return 0xfffffffe;
	return (rx[2] << 8) | rx[3] | (rx[4] << 24) | (rx[5] << 16);
}

/* ---------- interface pos-EXECUTE (little-endian) ---------- */
static void pkt16_cksum(u8 *p)
{
	u32 c = 0;
	int i;

	for (i = 0; i < 14; i++)
		c += p[i];
	p[14] = c;
	p[15] = c >> 8;
}
static bool pkt16_valid(const u8 *p)
{
	u32 c = 0;
	int i;

	for (i = 0; i < 14; i++)
		c += p[i];
	return (p[14] | (p[15] << 8)) == (c & 0xffff);
}

static int get_report(struct n81_touch *t, u8 id, u8 *buf, int *out_len)
{
	u8 tx[16], rx[16];
	int try, len;

	for (try = 0; try < 4; try++) {
		memset(tx, 0, 16);
		tx[0] = 0xe3; tx[1] = id;
		pkt16_cksum(tx);
		mt_txrx(t, tx, rx, 16, t->clkdiv_frame);
		udelay(100);
		mt_txrx(t, tx, rx, 16, t->clkdiv_frame);
		if (rx[0] == 0xe3 && pkt16_valid(rx))
			break;
	}
	if (try == 4 || rx[2]) {
		tlog(t, "report 0x%02x: sem resposta valida (rx0=0x%02x err=%d)\n",
		     id, rx[0], rx[2]);
		return -EIO;
	}
	len = rx[3] | (rx[4] << 8);
	if (len <= 0 || len > 0x200)
		return -EINVAL;
	*out_len = len;

	for (try = 0; try < 4; try++) {
		int total = len < 12 ? 16 : len + 5;
		u32 c = 0;
		int i;

		memset(t->txbuf, 0, total);
		t->txbuf[0] = len < 12 ? 0xe6 : 0xe7;
		t->txbuf[1] = id;
		t->txbuf[3] = len; t->txbuf[4] = len >> 8;
		for (i = 0; i < 5; i++)
			c += t->txbuf[i];
		t->txbuf[14] = c; t->txbuf[15] = c >> 8;
		mt_txrx(t, t->txbuf, t->rxbuf, 16, t->clkdiv_frame);
		udelay(100);
		t->txbuf[2] = 1;
		if (total > 16) {
			t->txbuf[14] = t->txbuf[15] = 0;
			t->txbuf[3 + len] = c;
			t->txbuf[4 + len] = c >> 8;
		}
		mt_txrx(t, t->txbuf, t->rxbuf, total, t->clkdiv_frame);
		c = 0;
		for (i = 0; i < (total > 16 ? len + 3 : 14); i++)
			c += t->rxbuf[i];
		if ((t->rxbuf[total - 2] | (t->rxbuf[total - 1] << 8)) ==
		    (c & 0xffff)) {
			memcpy(buf, t->rxbuf + 3, len);
			return 0;
		}
	}
	tlog(t, "report 0x%02x: checksum nao bateu\n", id);
	return -EIO;
}

/* ---------- frames ---------- */
static void report_frame(struct n81_touch *t, const u8 *p, int len)
{
	int nfing, flen, i, active = 0;

	if (len < 24 || (p[0] != 0x44 && p[0] != 0x43)) {
		t->frame_errors++;
		if (debug_frames || t->frame_errors < 4)
			terr(t, "frame invalido type=0x%02x len=%d\n", p[0], len);
		return;
	}
	nfing = p[16];
	flen = p[17];
	if (flen < 22 || p[2] < 24 || p[2] + nfing * flen > len) {
		t->frame_errors++;
		terr(t, "frame bounds: hlen=%d nfing=%d flen=%d len=%d\n",
		     p[2], nfing, flen, len);
		return;
	}
	t->frames++;
	if (nfing)
		t->finger_frames++;
	for (i = 0; i < nfing && i < MAX_FINGERS; i++) {
		const u8 *f = p + p[2] + i * flen;
		int id = f[0] & 0x0f, ev = f[1];
		s16 x = f[4] | (f[5] << 8), y = f[6] | (f[7] << 8);
		u16 force = f[18] | (f[19] << 8);
		int sx, sy;

		input_mt_slot(t->input, id);
		if (ev == 0 || ev == 7 || force == 0) {
			input_mt_report_slot_state(t->input, MT_TOOL_FINGER,
						   false);
			continue;
		}
		sx = clamp_val(x, 0, (int)t->raw_x_max) *
		     (int)(t->size_x - 1) / (int)t->raw_x_max;
		sy = ((int)t->raw_y_max - clamp_val(y, 0, (int)t->raw_y_max)) *
		     (int)(t->size_y - 1) / (int)t->raw_y_max;
		input_mt_report_slot_state(t->input, MT_TOOL_FINGER, true);
		input_report_abs(t->input, ABS_MT_POSITION_X, sx);
		input_report_abs(t->input, ABS_MT_POSITION_Y, sy);
		input_report_abs(t->input, ABS_MT_PRESSURE,
				 min_t(int, force, 255));
		t->last_x = sx;
		t->last_y = sy;
		active++;
		if (debug_frames)
			tlog(t, "dedo id=%d ev=%d raw=(%d,%d) -> (%d,%d) force=%u\n",
			     id, ev, x, y, sx, sy, force);
	}
	t->last_fingers = active;
	input_mt_sync_frame(t->input);
	input_mt_report_pointer_emulation(t->input, true);
	input_sync(t->input);
}

static int read_frame(struct n81_touch *t)
{
	u8 tx[16], rx[16];
	int len, total, try;

	for (try = 0; try < 3; try++) {
		memset(tx, 0, 16);
		tx[0] = t->flip_nop && t->seq == 2 ? 0xeb : 0xea;
		tx[1] = t->seq;
		pkt16_cksum(tx);
		if (mt_txrx(t, tx, rx, 16, t->clkdiv_frame))
			return -EIO;
		/* N1: [0]=EA/EB [1]=seq [2:4]=L ; z2 antigo: L em [1:3] */
		len = rx[2] | (rx[3] << 8);
		if (len < 2 || len > 0x294)
			len = rx[1] | (rx[2] << 8);
		if (len >= 2 && len <= 0x294)
			break;
		if (debug_frames || t->frame_errors < 4)
			terr(t, "header frame estranho: %*ph\n", 16, rx);
		udelay(500);
	}
	if (try == 3) {
		t->frame_errors++;
		return -EINVAL;
	}
	total = len + 5;
	memset(t->txbuf, 0, total);
	t->txbuf[0] = tx[0];
	t->txbuf[1] = t->seq;
	t->txbuf[2] = 1;
	{
		u32 c = 0;
		int i;

		for (i = 0; i < 14; i++)
			c += t->txbuf[i];
		t->txbuf[total - 2] = c;
		t->txbuf[total - 1] = c >> 8;
	}
	if (mt_txrx(t, t->txbuf, t->rxbuf, total, t->clkdiv_frame))
		return -EIO;
	if (t->seq == 1)
		t->seq = 2;
	else
		t->seq = 1;

	{
		u32 c = 0;
		int i, flen = t->rxbuf[2] | (t->rxbuf[3] << 8);

		if (flen >= 2 && flen <= 0x294 && flen != len) {
			/* confia no comprimento do proprio frame (fix T4) */
			if (debug_frames)
				tlog(t, "L header=%d frame=%d, usando frame\n",
				     len, flen);
			len = flen;
			total = len + 5;
		}
		for (i = 5; i < len + 3 && i < total; i++)
			c += t->rxbuf[i];
		if (total > FRAME_MAX ||
		    (t->rxbuf[len + 3] | (t->rxbuf[len + 4] << 8)) !=
			    (c & 0xffff)) {
			t->frame_errors++;
			if (debug_frames || t->frame_errors < 4)
				terr(t, "checksum frame: L=%d rx=%*ph\n",
				     len, min(total, 32), t->rxbuf);
			return -EINVAL;
		}
	}
	if (debug_frames && t->frames < 3)
		tlog(t, "frame cru L=%d: %*ph\n", len, min(total, 64), t->rxbuf);
	report_frame(t, t->rxbuf + 5, len - 2);
	return 0;
}

static void poll_work_fn(struct work_struct *work)
{
	struct n81_touch *t = container_of(work, struct n81_touch,
					   poll_work.work);
	int guard = 0;

	if (t->state != ST_RUNNING)
		return;
	mutex_lock(&t->lock);
	t->atn_polls++;
	while (atn_asserted(t) && guard++ < 8)
		if (read_frame(t))
			break;
	mutex_unlock(&t->lock);
	schedule_delayed_work(&t->poll_work, msecs_to_jiffies(t->poll_ms));
}

/* ---------- bring-up ---------- */
static int bringup(struct n81_touch *t, const struct firmware *fw,
		   const struct firmware *cal)
{
	u8 report[0x200];
	int rlen, try;
	u16 ack;

	gate_enable(t, GATE_SPI1, "SPI1");
	gate_enable(t, GATE_I2C0, "I2C0");
	if (!t->no_pmu) {
		pmu_rmw(t, PMU_LDO10_REG, PMU_LDO10_MASK, PMU_LDO10_MASK,
			"LDO10 (touch)");
		pmu_rmw(t, PMU_GPIO0_REG, 0xff, PMU_GPIO0_CLOCK,
			"GPIO0 clock 32k");
		msleep(20);
	}
	tlog(t, "GPIO reset(0x204)=0x%03x atn(0x205)=0x%03x cs(0x601)=0x%03x\n",
	     gpio_reg(t, t->reset_pin), gpio_reg(t, t->atn_pin),
	     gpio_reg(t, t->cs_pin));
	gpio_write(t, t->cs_pin, GPIO_OUT_HIGH);
	gpio_write(t, t->atn_pin, GPIO_IN);

	for (try = 0; try < 3; try++) {
		gpio_write(t, t->reset_pin, GPIO_OUT_LOW);
		msleep(100);
		spi_setup(t, t->clkdiv_fw);	/* SCLK preset (CPOL=1) */
		gpio_write(t, t->reset_pin, GPIO_IN);	/* release high-Z */
		msleep(50);
		tlog(t, "pos-reset: ATN nivel=%d (ativo-%s), drenando HBPP\n",
		     gpio_level(t, t->atn_pin),
		     t->atn_active_low ? "baixo" : "alto");
		while ((ack = hbpp_ack(t, 300)) != 0xffff)
			tlog(t, "HBPP sync ACK=0x%04x\n", ack);
		if (!hbpp_upload(t, fw->data, fw->size))
			break;
	}
	if (try == 3) {
		set_state(t, ST_FAILED, "firmware sem ACK 0x4bc1");
		return -EIO;
	}
	tlog(t, "firmware N1F55 aceito (%zu bytes)\n", fw->size);

	if (cal) {
		if (hbpp_load_cal(t, cal->data, cal->size))
			terr(t, "calibracao sem ACK; seguindo sem ela\n");
		else
			tlog(t, "calibracao aceita (%zu bytes)\n", cal->size);
	} else {
		tlog(t, "SEM calibracao (%s ausente): pode haver toques "
			"fantasma; extrair multi-touch-calibration do iOS\n",
		     t->cal_name);
	}

	t->chip_id = hbpp_read_reg(t, 0x10008ffc);
	tlog(t, "chip version reg 0x10008ffc = 0x%08x (N1 esperado 0x4e31xxxx)\n",
	     t->chip_id);

	/* calibrar (0x1f01) + EXECUTE (0x1d53), como no z2 */
	{
		u8 tx[12] = { 0x1f, 0x01 }, rx[12];
		u32 c = 0;
		int i;

		mt_txrx(t, tx, rx, 2, t->clkdiv_frame);
		msleep(65);
		tlog(t, "calibrate ACK=0x%04x\n", hbpp_ack(t, 1000));

		memset(tx, 0, sizeof(tx));
		tx[0] = 0x1d; tx[1] = 0x53; tx[2] = 0x18; tx[4] = 0x10;
		tx[7] = 0x01;
		for (i = 2; i < 10; i++)
			c += tx[i];
		tx[10] = c >> 8; tx[11] = c;
		mt_txrx(t, tx, rx, 12, t->clkdiv_frame);
		msleep(10);
		tlog(t, "EXECUTE enviado, ATN=%d\n", gpio_level(t, t->atn_pin));
	}

	/* interface E2 */
	for (try = 0; try < 4; try++) {
		u8 tx[16] = { 0xe2 }, rx[16];

		pkt16_cksum(tx);
		mt_txrx(t, tx, rx, 16, t->clkdiv_frame);
		udelay(500);
		mt_txrx(t, tx, rx, 16, t->clkdiv_frame);
		if (rx[0] == 0xe2 && pkt16_valid(rx)) {
			tlog(t, "interface E2: versao=%d max_packet=%d\n",
			     rx[2], rx[3] | (rx[4] << 8));
			break;
		}
		if (try == 3)
			terr(t, "E2 sem resposta valida (rx=%*ph); seguindo\n",
			     16, rx);
	}
	if (!get_report(t, 0xd1, report, &rlen)) {
		t->family = report[0];
		tlog(t, "family ID = 0x%02x (esperado 0x55)\n", t->family);
	}
	if (!get_report(t, 0xd3, report, &rlen))
		tlog(t, "sensor info (%d B): %*ph\n", rlen, min(rlen, 16),
		     report);
	if (!get_report(t, 0xd9, report, &rlen))
		tlog(t, "sensor dim (%d B): %*ph\n", rlen, min(rlen, 16),
		     report);

	set_state(t, ST_RUNNING, "");
	t->seq = 1;
	tlog(t, "PRONTO: polling ATN a cada %u ms; toque na tela e veja "
		"frames em /sys ou evtest\n", t->poll_ms);
	schedule_delayed_work(&t->poll_work, msecs_to_jiffies(t->poll_ms));
	return 0;
}

static void bringup_work_fn(struct work_struct *work)
{
	struct n81_touch *t = container_of(work, struct n81_touch,
					   bringup_work.work);
	const struct firmware *fw = NULL, *cal = NULL;
	int ret;

	set_state(t, ST_WAIT_FW, "");
	ret = request_firmware(&fw, t->fw_name, t->dev);
	if (ret) {
		if (++t->bringup_tries <= 45) {
			if (t->bringup_tries == 1 || t->bringup_tries % 10 == 0)
				tlog(t, "aguardando firmware %s no initramfs "
					"(tentativa %d)\n",
				     t->fw_name, t->bringup_tries);
			schedule_delayed_work(&t->bringup_work,
					      msecs_to_jiffies(2000));
		} else {
			set_state(t, ST_FAILED, "firmware nao encontrado");
			terr(t, "firmware %s nao apareceu em ~90s; touch "
				"desligado. Confira /lib/firmware no initramfs\n",
			     t->fw_name);
		}
		return;
	}
	if (request_firmware(&cal, t->cal_name, t->dev))
		cal = NULL;
	set_state(t, ST_BRINGUP, "");
	mutex_lock(&t->lock);
	ret = bringup(t, fw, cal);
	mutex_unlock(&t->lock);
	release_firmware(fw);
	release_firmware(cal);
	if (ret)
		terr(t, "bring-up falhou: %s (estado em sysfs)\n",
		     t->last_error);
}

/* ---------- sysfs diagnostico ---------- */
static ssize_t state_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct n81_touch *t = dev_get_drvdata(dev);
	static const char *names[] = {
		"probe", "aguardando-firmware", "bringup", "rodando", "falhou"
	};

	return sysfs_emit(buf,
		"estado=%s erro=%s family=0x%02x chip=0x%08x frames=%lu "
		"finger_frames=%lu erros=%lu atn_nivel=%d atn_ativo_%s "
		"dedos=%d ultimo=(%d,%d)\n",
		names[t->state], t->last_error, t->family, t->chip_id,
		t->frames, t->finger_frames, t->frame_errors,
		gpio_level(t, t->atn_pin),
		t->atn_active_low ? "baixo" : "alto",
		t->last_fingers, t->last_x, t->last_y);
}
static DEVICE_ATTR_RO(state);

static int n81_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct n81_touch *t;
	int ret;

	t = devm_kzalloc(dev, sizeof(*t), GFP_KERNEL);
	if (!t)
		return -ENOMEM;
	t->dev = dev;
	mutex_init(&t->lock);
	INIT_DELAYED_WORK(&t->bringup_work, bringup_work_fn);
	INIT_DELAYED_WORK(&t->poll_work, poll_work_fn);

	t->spi = devm_platform_ioremap_resource_byname(pdev, "spi");
	t->gpio = devm_platform_ioremap_resource_byname(pdev, "gpio");
	t->pmgr = devm_platform_ioremap_resource_byname(pdev, "pmgr");
	t->i2c0 = devm_platform_ioremap_resource_byname(pdev, "i2c0");
	if (IS_ERR(t->spi) || IS_ERR(t->gpio) || IS_ERR(t->pmgr) ||
	    IS_ERR(t->i2c0))
		return -ENODEV;

	t->reset_pin = 20; t->atn_pin = 21; t->cs_pin = 49;
	t->clkdiv_frame = 3; t->clkdiv_fw = 5;
	t->cs_delay_us = 500; t->poll_ms = 4;
	t->raw_x_max = RAW_X_MAX_DEF; t->raw_y_max = RAW_Y_MAX_DEF;
	t->size_x = 640; t->size_y = 960;
	t->atn_active_low = !of_property_read_bool(np, "apple,atn-active-high");
	t->no_pmu = of_property_read_bool(np, "apple,no-pmu");
	t->flip_nop = of_property_read_bool(np, "apple,flip-nop");
	of_property_read_u32(np, "apple,reset-pin", &t->reset_pin);
	of_property_read_u32(np, "apple,atn-pin", &t->atn_pin);
	of_property_read_u32(np, "apple,cs-pin", &t->cs_pin);
	of_property_read_u32(np, "apple,spi-clkdiv-frame", &t->clkdiv_frame);
	of_property_read_u32(np, "apple,spi-clkdiv-fw", &t->clkdiv_fw);
	of_property_read_u32(np, "apple,cs-delay-us", &t->cs_delay_us);
	of_property_read_u32(np, "apple,poll-ms", &t->poll_ms);
	of_property_read_u32(np, "touchscreen-size-x", &t->size_x);
	of_property_read_u32(np, "touchscreen-size-y", &t->size_y);
	if (of_property_read_string(np, "firmware-name", &t->fw_name))
		t->fw_name = "apple/n81-touch-fw.bin";
	if (of_property_read_string(np, "apple,cal-firmware-name", &t->cal_name))
		t->cal_name = "apple/n81-touch-cal.bin";

	t->txbuf = devm_kmalloc(dev, FRAME_MAX + 0x410, GFP_KERNEL);
	t->rxbuf = devm_kmalloc(dev, FRAME_MAX + 0x410, GFP_KERNEL);
	if (!t->txbuf || !t->rxbuf)
		return -ENOMEM;

	t->input = devm_input_allocate_device(dev);
	if (!t->input)
		return -ENOMEM;
	t->input->name = "Apple N81 Multitouch";
	t->input->phys = "apple-n81-touch/input0";
	t->input->id.bustype = BUS_SPI;
	input_set_capability(t->input, EV_ABS, ABS_MT_POSITION_X);
	input_set_capability(t->input, EV_ABS, ABS_MT_POSITION_Y);
	input_set_capability(t->input, EV_ABS, ABS_MT_PRESSURE);
	input_set_abs_params(t->input, ABS_MT_POSITION_X, 0, t->size_x - 1,
			     0, 0);
	input_set_abs_params(t->input, ABS_MT_POSITION_Y, 0, t->size_y - 1,
			     0, 0);
	input_set_abs_params(t->input, ABS_MT_PRESSURE, 0, 255, 0, 0);
	ret = input_mt_init_slots(t->input, MAX_FINGERS,
				  INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return ret;
	ret = input_register_device(t->input);
	if (ret)
		return ret;

	platform_set_drvdata(pdev, t);
	ret = device_create_file(dev, &dev_attr_state);
	if (ret)
		dev_warn(dev, "sem sysfs state (%d)\n", ret);

	tlog(t, "probe ok: SPI1 reset=%u atn=%u cs=%u clkdiv frame/fw=%u/%u "
		"fw=%s cal=%s\n", t->reset_pin, t->atn_pin, t->cs_pin,
	     t->clkdiv_frame, t->clkdiv_fw, t->fw_name, t->cal_name);
	schedule_delayed_work(&t->bringup_work, msecs_to_jiffies(100));
	return 0;
}

static void n81_remove(struct platform_device *pdev)
{
	struct n81_touch *t = platform_get_drvdata(pdev);

	cancel_delayed_work_sync(&t->bringup_work);
	cancel_delayed_work_sync(&t->poll_work);
	device_remove_file(&pdev->dev, &dev_attr_state);
}

static int __maybe_unused n81_resume(struct device *dev)
{
	struct n81_touch *t = dev_get_drvdata(dev);

	/* firmware nao persiste: refaz bring-up */
	t->bringup_tries = 0;
	set_state(t, ST_WAIT_FW, "");
	schedule_delayed_work(&t->bringup_work, msecs_to_jiffies(100));
	return 0;
}
static SIMPLE_DEV_PM_OPS(n81_pm_ops, NULL, n81_resume);

static const struct of_device_id n81_of_match[] = {
	{ .compatible = "apple,n81-multitouch" },
	{ }
};
MODULE_DEVICE_TABLE(of, n81_of_match);

static struct platform_driver n81_driver = {
	.probe = n81_probe,
	.remove = n81_remove,
	.driver = {
		.name = "apple-n81-touch",
		.of_match_table = n81_of_match,
		.pm = &n81_pm_ops,
	},
};
module_platform_driver(n81_driver);

MODULE_DESCRIPTION("Apple N81 (iPod touch 4) multitouch via SPI1/HBPP");
MODULE_LICENSE("GPL");
MODULE_FIRMWARE("apple/n81-touch-fw.bin");
MODULE_FIRMWARE("apple/n81-touch-cal.bin");
