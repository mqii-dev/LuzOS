// SPDX-License-Identifier: GPL-2.0
/*
 * Clock-gates do PMGR do Apple S5L8930 (A4, n81ap) -- ESQUELETO
 * NAO testado em hardware. Modelo tirado do OpeniBoot plat-a4:
 *
 *   - PMGR0_BASE 0xBF100000 (includes/hardware/clock.h:9)
 *   - gates em PMGR + 0x1010, gate g = base + 4*g, g <= 0x3F
 *     (clock.h:60-61, plat-a4/clock.c:141-155)
 *   - ligar: bits 0-3 = 0xF; desligar: bits 0-3 = 0 (clock.c:148-150)
 *   - espera ate (reg & 0xF) == ((reg >> 4) & 0xF) (clock.c:154):
 *     INFERENCIA de que bits 4-7 sao o espelho/status do gate.
 *
 * O no DT aponta direto para a janela dos gates
 * (reg = <0xbf101010 0x100>), nao para o PMGR inteiro, para nao
 * sobrepor o timer (0xBF102000 no s5l8930.dtsi do fork).
 *
 * SEGURANCA:
 *   - Todos os gates levam CLK_IGNORE_UNUSED: sem isso o
 *     clk_disable_unused() do CCF desligaria no fim do boot tudo o
 *     que o OpeniBoot deixou ligado e nenhum driver reivindicou
 *     (UART, display, USB...) -- travamento provavel.
 *   - disable() e' no-op enquanto allow_disable=0 (padrao): gate
 *     ligado fica ligado (vazamento proposital nesta fase).
 *   - enable() tem timeout; o OpeniBoot espera para sempre
 *     (clock.c:154) e aqui isso viraria hang sem log.
 *   - probe le os 64 gates uma vez e loga os ligados (so leitura).
 *     Se ler o PMGR travar, o problema aparece ja no probe -- por
 *     isso o no nasce disabled no DTS e so e' ligado em teste RAM
 *     dedicado, depois do primeiro boot estavel.
 *
 * TODO(hardware): taxa real de cada gate (a tabela de clocks/
 * divisores de clock.c:44-100 nao foi modelada; recalc_rate devolve
 * a taxa do pai, placeholder), nome/funcao de todos os gates,
 * colisoes do OpeniBoot (GPIO 0x2C vs SPI1 0x2C; I2C header
 * 0x24/0x26 vs tabela executada 0x39-0x3B), reset por gate
 * (clock_gate_reset, clock.c:187-198 -- NAO implementado de
 * proposito: reset de Wi-Fi/BT fica fora desta fase).
 */
#include <linux/clk-provider.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

#define S5L_PMGR_NUM_GATES	64	/* CLOCK_GATE_MAX 0x3F (clock.h:61) */
#define S5L_GATE_MASK		0xf
#define S5L_GATE_STATUS_SHIFT	4

static bool allow_disable;
module_param(allow_disable, bool, 0644);
MODULE_PARM_DESC(allow_disable,
	"Permitir desligar gates de verdade (padrao: nao, disable e' no-op)");

struct s5l_pmgr {
	void __iomem *base;	/* janela dos gates: PMGR + 0x1010 */
	spinlock_t lock;
	struct clk_hw *hws[S5L_PMGR_NUM_GATES];
};

struct s5l_gate {
	struct clk_hw hw;
	struct s5l_pmgr *pmgr;
	unsigned int id;
};

#define to_s5l_gate(_hw) container_of(_hw, struct s5l_gate, hw)

static void __iomem *s5l_gate_reg(struct s5l_gate *gate)
{
	return gate->pmgr->base + 4 * gate->id;
}

static int s5l_gate_enable(struct clk_hw *hw)
{
	struct s5l_gate *gate = to_s5l_gate(hw);
	unsigned long flags;
	u32 val;
	int i;

	spin_lock_irqsave(&gate->pmgr->lock, flags);
	val = readl(s5l_gate_reg(gate));
	writel(val | S5L_GATE_MASK, s5l_gate_reg(gate));
	spin_unlock_irqrestore(&gate->pmgr->lock, flags);

	/* clock.c:154, com timeout de ~10 ms em vez de espera infinita. */
	for (i = 0; i < 10000; i++) {
		val = readl(s5l_gate_reg(gate));
		if ((val & S5L_GATE_MASK) ==
		    ((val >> S5L_GATE_STATUS_SHIFT) & S5L_GATE_MASK))
			return 0;
		udelay(1);
	}

	pr_warn("s5l8930-pmgr: gate 0x%02x nao estabilizou (reg=0x%08x)\n",
		gate->id, val);
	return -ETIMEDOUT;
}

static void s5l_gate_disable(struct clk_hw *hw)
{
	struct s5l_gate *gate = to_s5l_gate(hw);
	unsigned long flags;
	u32 val;

	if (!allow_disable) {
		pr_debug("s5l8930-pmgr: disable gate 0x%02x ignorado (allow_disable=0)\n",
			 gate->id);
		return;
	}

	spin_lock_irqsave(&gate->pmgr->lock, flags);
	val = readl(s5l_gate_reg(gate));
	writel(val & ~S5L_GATE_MASK, s5l_gate_reg(gate));
	spin_unlock_irqrestore(&gate->pmgr->lock, flags);
}

static int s5l_gate_is_enabled(struct clk_hw *hw)
{
	struct s5l_gate *gate = to_s5l_gate(hw);

	/* INFERENCIA: ligado = pedido 0xF (clock.c:148). */
	return (readl(s5l_gate_reg(gate)) & S5L_GATE_MASK) == S5L_GATE_MASK;
}

static unsigned long s5l_gate_recalc_rate(struct clk_hw *hw,
					  unsigned long parent_rate)
{
	/* TODO: divisores reais (clock.c:44-100); placeholder. */
	return parent_rate;
}

static const struct clk_ops s5l_gate_ops = {
	.enable = s5l_gate_enable,
	.disable = s5l_gate_disable,
	.is_enabled = s5l_gate_is_enabled,
	.recalc_rate = s5l_gate_recalc_rate,
};

static struct clk_hw *s5l_pmgr_of_clk_get(struct of_phandle_args *clkspec,
					  void *data)
{
	struct s5l_pmgr *pmgr = data;
	unsigned int id = clkspec->args[0];

	if (id >= S5L_PMGR_NUM_GATES)
		return ERR_PTR(-EINVAL);
	return pmgr->hws[id];
}

static int s5l_pmgr_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct s5l_pmgr *pmgr;
	const char *parent_name;
	unsigned int i;
	int ret;

	pmgr = devm_kzalloc(dev, sizeof(*pmgr), GFP_KERNEL);
	if (!pmgr)
		return -ENOMEM;

	pmgr->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(pmgr->base))
		return PTR_ERR(pmgr->base);

	spin_lock_init(&pmgr->lock);

	/*
	 * Pai placeholder (osc24M do dtsi). A taxa devolvida NAO e'
	 * confiavel ate modelar PLLs/divisores; quem precisar de taxa
	 * exata (UART baud) nao deve confiar neste numero ainda.
	 */
	parent_name = of_clk_get_parent_name(dev->of_node, 0);
	if (!parent_name)
		parent_name = "osc24M";

	for (i = 0; i < S5L_PMGR_NUM_GATES; i++) {
		struct s5l_gate *gate;
		struct clk_init_data init = { };
		char name[32];

		gate = devm_kzalloc(dev, sizeof(*gate), GFP_KERNEL);
		if (!gate)
			return -ENOMEM;
		gate->pmgr = pmgr;
		gate->id = i;

		snprintf(name, sizeof(name), "s5l8930-gate-0x%02x", i);
		init.name = name;
		init.ops = &s5l_gate_ops;
		init.parent_names = &parent_name;
		init.num_parents = 1;
		/* Critico: nunca desligar gate nao reivindicado. */
		init.flags = CLK_IGNORE_UNUSED;
		gate->hw.init = &init;

		ret = devm_clk_hw_register(dev, &gate->hw);
		if (ret)
			return dev_err_probe(dev, ret,
					     "registrar gate 0x%02x\n", i);
		pmgr->hws[i] = &gate->hw;
	}

	ret = devm_of_clk_add_hw_provider(dev, s5l_pmgr_of_clk_get, pmgr);
	if (ret)
		return ret;

	/*
	 * Diagnostico so-leitura: quais gates o bootloader deixou
	 * ligados. E' o dado que falta para resolver as colisoes
	 * (ex.: 0x2C) sem escrever nada.
	 */
	for (i = 0; i < S5L_PMGR_NUM_GATES; i++) {
		u32 val = readl(pmgr->base + 4 * i);

		if (val & S5L_GATE_MASK)
			dev_info(dev, "gate 0x%02x ligado na entrada (reg=0x%08x)\n",
				 i, val);
	}

	dev_info(dev,
		 "64 clock-gates registrados (allow_disable=%d) -- esqueleto nao testado\n",
		 allow_disable);
	return 0;
}

static const struct of_device_id s5l_pmgr_of_match[] = {
	{ .compatible = "apple,s5l8930-pmgr-gates" },
	{ }
};
MODULE_DEVICE_TABLE(of, s5l_pmgr_of_match);

static struct platform_driver s5l_pmgr_driver = {
	.probe = s5l_pmgr_probe,
	.driver = {
		.name = "clk-apple-s5l8930-pmgr",
		.of_match_table = s5l_pmgr_of_match,
	},
};
module_platform_driver(s5l_pmgr_driver);

MODULE_DESCRIPTION("Clock-gates PMGR Apple S5L8930 (esqueleto, nao testado)");
MODULE_LICENSE("GPL");
