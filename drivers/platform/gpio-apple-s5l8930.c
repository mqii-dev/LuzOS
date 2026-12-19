// SPDX-License-Identifier: GPL-2.0
/*
 * GPIO minimo do Apple S5L8930 (A4, n81ap / iPod touch 4) -- ESQUELETO
 * NAO testado em hardware. Modelo de registradores tirado do OpeniBoot
 * plat-a4 (src/openiBoot/plat-a4/gpio.c e includes/hardware/gpio.h):
 *
 *   - base 0xBFA00000, IRQ agregada 0x74 (gpio.h:5-8)
 *   - 1 registrador de 32 bits por pino: base + 4*indice,
 *     indice = 8*port + pin do "pinport" 0xP0N (gpio.c:230-256)
 *   - bit 0 = nivel/valor do pino (gpio.c:238,254)
 *   - modo via mascara 0x27E: entrada 0x210, saida 0x212/0x213,
 *     funcoes alternativas 0x230/0x250/0x270 (gpio.c:277-337)
 *   - pull up/down nos bits 7-8 (gpio.c:258-275)
 *   - IRQ por pino: modo nos bits 1-3 + bit 0x200 (gpio.c:161-190);
 *     enable/disable/status em blocos de 32 pinos nos offsets
 *     0x840/0x800/0x880, pendencia agregada em 0xC00
 *     (gpio.h:17-20, gpio.c:124-217)
 *
 * SEGURANCA (primeiro teste em RAM, so leitura):
 *   - probe NAO le nem escreve no hardware; so mapeia e registra.
 *   - direction_input() e' no-op (sucesso sem escrever) enquanto
 *     allow_input_writes=0: confia no estado deixado pelo OpeniBoot
 *     (botoes 0-3 ja sao entrada/polling la). Isso permite ler os
 *     botoes via GPIO cdev sem tocar em nenhum registrador de modo.
 *   - direction_output()/set() so escrevem com allow_output=1
 *     (padrao 0). Nenhum pino de power/reset Wi-Fi/BT deve ser
 *     acionado nesta fase.
 *   - IRQ: o handler encadeado so e' instalado com enable_irq=1
 *     (padrao 0) e irq_mask/unmask/set_type so escrevem com
 *     allow_irq_writes=1 (padrao 0). Primeiro teste e' polling.
 *
 * TODO(hardware): ngpio real (NUM_GPIO 276 em gpio.c:14 vs tabela de
 * reset com 176 entradas em gpio.c:28-51; aqui o padrao e' 176),
 * tamanho real do bloco MMIO, semantica exata dos bits de modo/pull,
 * clock-gate do bloco (GPIO_CLOCKGATE 0x2C em gpio.h:34 colide com
 * SPI1_CLOCKGATE 0x2C em spi.h:12 -- nao resolvido), pinctrl de
 * verdade (funcoes alternativas/pull) fica para depois.
 */
#include <linux/gpio/driver.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

#define S5L_GPIO_PIN_REG(n)		(4 * (n))
#define S5L_GPIOIC_DISABLE		0x800
#define S5L_GPIOIC_ENABLE		0x840
#define S5L_GPIOIC_INTSTS		0x880
#define S5L_GPIOIC_INT			0xc00

#define S5L_PIN_VALUE			BIT(0)
#define S5L_PIN_MODE_MASK		0x27e
#define S5L_PIN_MODE_INPUT		0x210
#define S5L_PIN_MODE_OUTPUT		0x212
#define S5L_PIN_IRQ_MODE_MASK		0xe
#define S5L_PIN_IRQ_ENABLE_BIT		0x200

/* gpio.c:14 diz 276; a tabela de reset (gpio.c:28-51) tem 176. */
#define S5L_GPIO_NGPIO_DEFAULT		176
#define S5L_GPIO_NGPIO_MAX		276

static bool allow_input_writes;
module_param(allow_input_writes, bool, 0644);
MODULE_PARM_DESC(allow_input_writes,
	"Escrever modo de entrada (0x210) em direction_input (padrao: nao, no-op)");

static bool allow_output;
module_param(allow_output, bool, 0644);
MODULE_PARM_DESC(allow_output,
	"Permitir direction_output/set (padrao: nao; nao usar em power/reset)");

static bool enable_parent_irq;
module_param_named(enable_irq, enable_parent_irq, bool, 0644);
MODULE_PARM_DESC(enable_irq,
	"Instalar handler encadeado da IRQ agregada (padrao: nao, polling)");

static bool allow_irq_writes;
module_param(allow_irq_writes, bool, 0644);
MODULE_PARM_DESC(allow_irq_writes,
	"Permitir escritas de IRQ (mask/unmask/set_type) (padrao: nao)");

struct s5l_gpio {
	void __iomem *base;
	struct gpio_chip gc;
	raw_spinlock_t lock;	/* serializa read-modify-write por pino */
	int parent_irq;
};

static void __iomem *s5l_pin_reg(struct s5l_gpio *s5l, unsigned int offset)
{
	return s5l->base + S5L_GPIO_PIN_REG(offset);
}

static int s5l_gpio_get(struct gpio_chip *gc, unsigned int offset)
{
	struct s5l_gpio *s5l = gpiochip_get_data(gc);

	/* gpio.c:238 -- leitura pura, bit 0. */
	return !!(readl(s5l_pin_reg(s5l, offset)) & S5L_PIN_VALUE);
}

static int s5l_gpio_get_direction(struct gpio_chip *gc, unsigned int offset)
{
	struct s5l_gpio *s5l = gpiochip_get_data(gc);
	u32 val = readl(s5l_pin_reg(s5l, offset));

	/*
	 * INFERENCIA: bit 1 distingue saida (0x212) de entrada (0x210) e
	 * das funcoes alternativas (0x230/0x250/0x270, bit 1 = 0).
	 * Retorna 0 = saida, 1 = entrada (convencao do gpiolib).
	 */
	return !(val & BIT(1));
}

static int s5l_gpio_direction_input(struct gpio_chip *gc, unsigned int offset)
{
	struct s5l_gpio *s5l = gpiochip_get_data(gc);
	unsigned long flags;
	u32 val;

	if (!allow_input_writes) {
		/*
		 * Primeiro teste: nao escrever nada. O OpeniBoot ja le os
		 * botoes 0-3 por polling neste estado (buttons.c:6-11).
		 * TODO: confirmar se volume (reset 0x390, gpio.c:29)
		 * precisa de 0x210 para ler certo no Linux.
		 */
		dev_dbg(gc->parent,
			"direction_input(%u): no-op (allow_input_writes=0)\n",
			offset);
		return 0;
	}

	raw_spin_lock_irqsave(&s5l->lock, flags);
	val = readl(s5l_pin_reg(s5l, offset));
	val = (val & ~S5L_PIN_MODE_MASK) | S5L_PIN_MODE_INPUT;
	writel(val, s5l_pin_reg(s5l, offset));
	raw_spin_unlock_irqrestore(&s5l->lock, flags);
	return 0;
}

static int s5l_gpio_direction_output(struct gpio_chip *gc, unsigned int offset,
				     int value)
{
	struct s5l_gpio *s5l = gpiochip_get_data(gc);
	unsigned long flags;
	u32 val;

	if (!allow_output) {
		dev_warn(gc->parent,
			 "direction_output(%u) recusado: allow_output=0\n",
			 offset);
		return -EPERM;
	}

	/* gpio.c:299-307 -- mascara 0x27F inclui o bit de valor. */
	raw_spin_lock_irqsave(&s5l->lock, flags);
	val = readl(s5l_pin_reg(s5l, offset));
	val = (val & ~(S5L_PIN_MODE_MASK | S5L_PIN_VALUE)) |
	      S5L_PIN_MODE_OUTPUT | (value ? S5L_PIN_VALUE : 0);
	writel(val, s5l_pin_reg(s5l, offset));
	raw_spin_unlock_irqrestore(&s5l->lock, flags);
	return 0;
}

static int s5l_gpio_set(struct gpio_chip *gc, unsigned int offset, int value)
{
	struct s5l_gpio *s5l = gpiochip_get_data(gc);
	unsigned long flags;
	u32 val;

	if (!allow_output) {
		dev_warn_ratelimited(gc->parent,
				     "set(%u) ignorado: allow_output=0\n",
				     offset);
		return -EPERM;
	}

	/* gpio.c:253-254 -- so o bit 0. */
	raw_spin_lock_irqsave(&s5l->lock, flags);
	val = readl(s5l_pin_reg(s5l, offset));
	val = (val & ~S5L_PIN_VALUE) | (value ? S5L_PIN_VALUE : 0);
	writel(val, s5l_pin_reg(s5l, offset));
	raw_spin_unlock_irqrestore(&s5l->lock, flags);
	return 0;
}

/* --- IRQ por pino (desligada por padrao; ver enable_irq) --- */

static void s5l_gpio_irq_mask(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct s5l_gpio *s5l = gpiochip_get_data(gc);
	unsigned int hwirq = irqd_to_hwirq(d);

	if (!allow_irq_writes)
		return;
	/* gpio.c:209-217 -- escrita do bit desabilita o bloco. */
	writel(BIT(hwirq & 31),
	       s5l->base + S5L_GPIOIC_DISABLE + 4 * (hwirq >> 5));
	gpiochip_disable_irq(gc, hwirq);
}

static void s5l_gpio_irq_unmask(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct s5l_gpio *s5l = gpiochip_get_data(gc);
	unsigned int hwirq = irqd_to_hwirq(d);

	if (!allow_irq_writes)
		return;
	gpiochip_enable_irq(gc, hwirq);
	/* gpio.c:192-207 -- limpa pendencia (modo nivel) e habilita. */
	if ((readl(s5l_pin_reg(s5l, hwirq)) & 0xc) == 4)
		writel(BIT(hwirq & 31),
		       s5l->base + S5L_GPIOIC_INTSTS + 4 * (hwirq >> 5));
	writel(BIT(hwirq & 31),
	       s5l->base + S5L_GPIOIC_ENABLE + 4 * (hwirq >> 5));
}

static int s5l_gpio_irq_set_type(struct irq_data *d, unsigned int type)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct s5l_gpio *s5l = gpiochip_get_data(gc);
	unsigned int hwirq = irqd_to_hwirq(d);
	unsigned long flags;
	u32 mode, val;

	/*
	 * INFERENCIA a partir de gpio.c:161-179:
	 *   autoflip (ambas as bordas) = 0xC, nivel alto = 0x4,
	 *   nivel baixo = 0x6, borda de subida = 0x8, descida = 0xA.
	 * TODO(hardware): confirmar polaridade; buttons.h:19-35 sugere
	 * tipo 1/autoflip 1 p/ botoes, sem uso no plat-a4.
	 */
	switch (type & IRQ_TYPE_SENSE_MASK) {
	case IRQ_TYPE_EDGE_BOTH:
		mode = 0xc;
		break;
	case IRQ_TYPE_LEVEL_HIGH:
		mode = 0x4;
		break;
	case IRQ_TYPE_LEVEL_LOW:
		mode = 0x6;
		break;
	case IRQ_TYPE_EDGE_RISING:
		mode = 0x8;
		break;
	case IRQ_TYPE_EDGE_FALLING:
		mode = 0xa;
		break;
	default:
		return -EINVAL;
	}

	if (!allow_irq_writes)
		return -EPERM;

	raw_spin_lock_irqsave(&s5l->lock, flags);
	val = readl(s5l_pin_reg(s5l, hwirq));
	val = (val & ~S5L_PIN_IRQ_MODE_MASK) | mode | S5L_PIN_IRQ_ENABLE_BIT;
	writel(val, s5l_pin_reg(s5l, hwirq));
	raw_spin_unlock_irqrestore(&s5l->lock, flags);
	return 0;
}

static struct irq_chip s5l_gpio_irq_chip = {
	.name = "apple-s5l8930-gpio",
	.irq_mask = s5l_gpio_irq_mask,
	.irq_unmask = s5l_gpio_irq_unmask,
	.irq_set_type = s5l_gpio_irq_set_type,
	.flags = IRQCHIP_IMMUTABLE,
	GPIOCHIP_IRQ_RESOURCE_HELPERS,
};

static void s5l_gpio_irq_handler(struct irq_desc *desc)
{
	struct gpio_chip *gc = irq_desc_get_handler_data(desc);
	struct s5l_gpio *s5l = gpiochip_get_data(gc);
	struct irq_chip *chip = irq_desc_get_chip(desc);
	u32 pending;
	int guard = 0;

	chained_irq_enter(chip, desc);

	/*
	 * Espelho de gpio_handle_interrupt (gpio.c:124-159), com limite
	 * de iteracoes: o OpeniBoot gira ate zerar; aqui uma pendencia
	 * que nunca limpa nao pode travar o kernel.
	 */
	while ((pending = readl(s5l->base + S5L_GPIOIC_INT)) != 0) {
		unsigned int block = fls(pending) - 1;
		void __iomem *sts_reg =
			s5l->base + S5L_GPIOIC_INTSTS + 4 * block;
		u32 sts = readl(sts_reg);

		if (++guard > 256) {
			dev_warn_ratelimited(gc->parent,
					     "GPIOIC pendente demais (0x%08x), abortando handler\n",
					     pending);
			break;
		}
		if (!sts)
			break;

		while (sts) {
			unsigned int sub = __ffs(sts);
			unsigned int hwirq = block * 32 + sub;

			sts &= ~BIT(sub);
			if (hwirq < gc->ngpio)
				generic_handle_domain_irq(gc->irq.domain,
							  hwirq);
			/* gpio.c:147/156 -- escrita do bit limpa. */
			writel(BIT(sub), sts_reg);
		}
	}

	chained_irq_exit(chip, desc);
}

static int s5l_gpio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct s5l_gpio *s5l;
	struct resource *res;
	u32 ngpio = S5L_GPIO_NGPIO_DEFAULT;
	int ret;

	s5l = devm_kzalloc(dev, sizeof(*s5l), GFP_KERNEL);
	if (!s5l)
		return -ENOMEM;

	s5l->base = devm_platform_get_and_ioremap_resource(pdev, 0, &res);
	if (IS_ERR(s5l->base))
		return PTR_ERR(s5l->base);

	/*
	 * O bloco precisa alcancar GPIOIC_INT (0xC00). O tamanho real
	 * do bloco e' TODO; o DTS propoe 0x1000.
	 */
	if (resource_size(res) < S5L_GPIOIC_INT + 4)
		return dev_err_probe(dev, -EINVAL,
				     "reg pequeno demais: %pa bytes\n",
				     &res->start);

	of_property_read_u32(dev->of_node, "apple,ngpio", &ngpio);
	if (!ngpio || ngpio > S5L_GPIO_NGPIO_MAX)
		return dev_err_probe(dev, -EINVAL, "apple,ngpio invalido: %u\n",
				     ngpio);

	raw_spin_lock_init(&s5l->lock);

	s5l->gc.label = "apple-s5l8930-gpio";
	s5l->gc.parent = dev;
	s5l->gc.owner = THIS_MODULE;
	s5l->gc.base = -1;
	s5l->gc.ngpio = ngpio;
	s5l->gc.get = s5l_gpio_get;
	s5l->gc.get_direction = s5l_gpio_get_direction;
	s5l->gc.direction_input = s5l_gpio_direction_input;
	s5l->gc.direction_output = s5l_gpio_direction_output;
	s5l->gc.set = s5l_gpio_set;
	s5l->gc.can_sleep = false;

	/*
	 * IRQ pai 0x74 (gpio.h:8) = VIC3 linha 20. So instala o handler
	 * encadeado se enable_irq=1; sem isso o dominio existe mas nada
	 * dispara (primeiro teste e' polling dos botoes).
	 */
	s5l->parent_irq = platform_get_irq_optional(pdev, 0);
	s5l->gc.irq.chip = &s5l_gpio_irq_chip;
	s5l->gc.irq.parent_handler = NULL;
	s5l->gc.irq.num_parents = 0;
	s5l->gc.irq.default_type = IRQ_TYPE_NONE;
	s5l->gc.irq.handler = handle_bad_irq;

	ret = devm_gpiochip_add_data(dev, &s5l->gc, s5l);
	if (ret)
		return ret;

	if (enable_parent_irq) {
		if (s5l->parent_irq < 0)
			return dev_err_probe(dev, s5l->parent_irq,
					     "enable_irq=1 sem IRQ pai no DT\n");
		irq_set_chained_handler_and_data(s5l->parent_irq,
						 s5l_gpio_irq_handler,
						 &s5l->gc);
	}

	dev_info(dev,
		 "gpiochip %u pinos (leitura; input_writes=%d output=%d irq=%d irq_writes=%d) -- esqueleto nao testado\n",
		 ngpio, allow_input_writes, allow_output, enable_parent_irq,
		 allow_irq_writes);
	return 0;
}

static const struct of_device_id s5l_gpio_of_match[] = {
	{ .compatible = "apple,s5l8930-gpio" },
	{ }
};
MODULE_DEVICE_TABLE(of, s5l_gpio_of_match);

static struct platform_driver s5l_gpio_driver = {
	.probe = s5l_gpio_probe,
	.driver = {
		.name = "gpio-apple-s5l8930",
		.of_match_table = s5l_gpio_of_match,
	},
};
module_platform_driver(s5l_gpio_driver);

MODULE_DESCRIPTION("GPIO minimo Apple S5L8930 (esqueleto, nao testado)");
MODULE_LICENSE("GPL");
