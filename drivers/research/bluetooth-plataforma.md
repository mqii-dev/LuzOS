# Bluetooth + plataforma (GPIO/pinctrl/clocks/IRQ/I2C/SPI/UART, GPIO keys) — iPod touch 4 (n81ap, S5L8930)

Auditoria de código em 2026-12-13, **antes do primeiro boot em RAM** (que ainda não
aconteceu — `docs/build-status.md`). Nada aqui foi testado no aparelho, nenhum patch
foi aplicado e nenhum firmware proprietário foi baixado. O `.hcd` de Bluetooth
**ainda não foi extraído** (listagem de `/usr/share/firmware` em andamento); nenhum
nome de arquivo do iOS é afirmado neste documento.

Fontes auditadas (caminhos relativos a `~/workspace/ipod-touch4-linux/`):

- Kernel: `src/linux-apple-n90/` (fork archeYR/linux, branch apple-n90, 6.17.0-rc1),
  config em `build/kernel.config`, DTS n81 em `build/dts/s5l8930-apple-n81.dts`.
- OpeniBoot: `src/openiBoot/plat-a4/` (+ `includes/`).
- Referência: `src/n72-linux/` (iPod touch 2, S5L8720 — **outro SoC**; só padrão, nunca números).

Legenda: **FATO** = está no código citado · **INFERÊNCIA** = dedução a partir do
código · **CHUTE** = hipótese sem fonte, a confirmar no aparelho/iOS.

## Resumo executivo

- **FATO:** a pilha Bluetooth UART/Broadcom do kernel está presente
  (`hci_bcm`/`btbcm`/`hci_uart` serdev), mas na config atual ela é **módulo**
  (`CONFIG_BT=m`, `CONFIG_BT_HCIUART=m`, `CONFIG_BT_BCM=m`;
  `CONFIG_BT_HCIUART_BCM=y` é só o bool do protocolo dentro do módulo) e o build
  registrado compilou só `zImage dtbs` — **módulos não foram compilados nem estão
  no initramfs**. Do jeito que está, o kit de primeiro boot não tem Bluetooth.
- **FATO:** o DTS já traz **UART0** (via `s5l8930.dtsi` do fork, herdado pelo n81),
  os 4 VICs PL192, timer e USB. Não traz: as outras UARTs, GPIO/pinctrl, I2C, SPI,
  clocks do PMGR, gpio-keys nem nó Bluetooth.
- **FATO:** não existe driver de GPIO/pinctrl, I2C, SPI nem clock-gate para o
  S5L8930 no fork. Os drivers Samsung genéricos que estão na config
  (`PINCTRL_SAMSUNG`, `I2C_S3C2410`, `SPI_S3C64XX`) descrevem **outro modelo de
  registradores** e nenhum compatible deles casa com este SoC (detalhes abaixo).
  Sem GPIO não há `shutdown-gpios`/`device-wakeup-gpios` do BT nem gpio-keys.
- **INFERÊNCIA:** o caminho mais curto para BT é: (1) compilar BT embutido ou
  entregar os módulos, (2) descobrir **qual UART** liga ao combo Wi-Fi/BT e como ele
  é alimentado/resetado (dado que **não está** nem no fork nem no OpeniBoot plat-a4),
  (3) escrever o driver GPIO/pinctrl S5L8930 a partir do OpeniBoot, (4) extrair o
  `.hcd` do próprio aparelho e instalá-lo com o nome que o `btbcm` procura.
  Nenhuma dessas etapas é bloqueante para o primeiro boot em RAM.

## Existe / falta por subsistema

| Subsistema | Existe (FATO) | Falta / risco |
|---|---|---|
| BT HCI UART BCM | `drivers/bluetooth/hci_bcm.c`, `btbcm.c`, serdev; compatible `brcm,bcm4329-bt` (`hci_bcm.c:1589`) | Config como módulo não compilado; sem nó DT; sem UART do BT; sem GPIOs de power/wake; sem `.hcd` |
| UART S5L | Driver `apple,s5l-uart` no `samsung_tty.c`; nó UART0 no dtsi; `CONFIG_SERIAL_SAMSUNG=y` | Só UART0 no DTS; clock é `fixed-clock` de 24 MHz (chute do fork); sem clock-gate; pinmux/RTS-CTS desconhecidos |
| IRQ | 4× PL192 VIC no dtsi; `CONFIG_ARM_VIC=y`, `ARM_VIC_NR=4`; `irq-vic.c:514` | Nenhum consumidor além de UART0/timer/USB; IRQ do GPIO (0x74) sem driver |
| GPIO/pinctrl | Só o modelo do OpeniBoot (`plat-a4/gpio.c`) | **Driver novo necessário**; `pinctrl-samsung` é incompatível |
| Clocks | `osc24M` fixo no dtsi; timer `apple,s5l8930-timer` | Sem driver PMGR/clock-gate; depende do estado deixado pelo OpeniBoot |
| I2C | 3 controladores descritos no OpeniBoot; `CONFIG_I2C_S3C2410=y` | Sem nó DT; layout de registradores difere do s3c2410 → driver novo provável |
| SPI | 5 controladores descritos no OpeniBoot; `CONFIG_SPI_S3C64XX=y` | Sem nó DT; controlador Apple ≠ s3c64xx → driver novo |
| Botões | Pinos/nível no OpeniBoot; `CONFIG_KEYBOARD_GPIO=y`, `INPUT_EVDEV=y` | Sem GPIO → sem gpio-keys; IRQ dos botões inconsistente no OpeniBoot |
| Reguladores BT | `CONFIG_REGULATOR=y`, `REGULATOR_FIXED_VOLTAGE=y`, `REGULATOR_GPIO=y` | Sem PMU no DT; `vbat`/`vddio` do `hci_bcm` sem fonte real |

## 1. Bluetooth (hci_bcm / hci_uart / firmware .hcd)

### O que o código faz (FATO)

- O driver DT é um **serdev**: `bcm_serdev_probe()` em
  `src/linux-apple-n90/drivers/bluetooth/hci_bcm.c:1509`, registrado em
  `hci_bcm.c:1606-1623`; o nó Bluetooth tem de ser **filho do nó da UART**.
  Compatibles aceitos em `hci_bcm.c:1587-1601`, incluindo `brcm,bcm4329-bt`
  (`hci_bcm.c:1589`). Binding: `Documentation/devicetree/bindings/net/bluetooth/brcm,bluetooth.yaml`
  (só `compatible` é obrigatório; `shutdown-gpios`, `reset-gpios`,
  `device-wakeup-gpios`, `interrupts`/`interrupt-names = "host-wakeup"`, `clocks`
  `txco`/`lpo`, `vbat-supply`/`vddio-supply`, `max-speed` são opcionais).
- Recursos lidos no probe: GPIOs `device-wakeup`, `shutdown`, `reset` (todos
  opcionais, `hci_bcm.c:1109-1121`), clocks `txco`/`lpo` opcionais
  (`hci_bcm.c:1068-1107`), reguladores `vbat`+`vddio` via
  `devm_regulator_bulk_get()` (`hci_bcm.c:1126-1131` — sem supplies no DT, o
  comportamento depende de dummy regulator; **não verificado**), IRQ
  `host-wakeup` via `of_irq_get_byname()` (`hci_bcm.c:1234`) e `max-speed` →
  `oper_speed` (`hci_bcm.c:1232`).
- Sem `shutdown-gpios`, o probe avisa *"No reset resource, using default baud
  rate"* e fixa `oper_speed = init_speed` (`hci_bcm.c:1541-1545`); a velocidade
  inicial do protocolo BCM é 115200 (`hci_bcm.c:1302`). Ou seja: **o driver sobe
  sem GPIO nenhum**, desde que o chip já esteja alimentado e respondendo na UART.
- A inicialização (`btbcm_initialize()`, `drivers/bluetooth/btbcm.c:566`) faz
  reset HCI, lê a versão local, identifica o chip pela tabela de subversões UART
  (`btbcm.c:495-519`; ex.: `0x4217 → "BCM4329B1"`, `btbcm.c:513`) e procura o
  patchram nesta ordem (`btbcm.c:649-667`), onde `board_name` é o primeiro
  `compatible` da raiz do DT com `/`→`-` (`btbcm.c:541-563`):

  1. `brcm/<HW>.apple-n81.hcd` (só se a subversão casar com a tabela)
  2. `brcm/<HW>.hcd`
  3. `brcm/BCM.apple-n81.hcd`
  4. `brcm/BCM.hcd`

  Se nada for achado, ele apenas loga *"firmware Patch file not found, tried: …"*
  e **continua sem patch** (`btbcm.c:685-689`) — o HCI pode até aparecer, sem
  garantia de funcionar bem (no n72 o patch era necessário para A2DP estável,
  `src/n72-linux/docs/hardware/wireless-and-pmu.md:9-11`; isso é do BCM4325/n72,
  não prova nada sobre o n81).
- `CONFIG_FW_LOADER=y` está na config, mas `CONFIG_EXTRA_FIRMWARE=""`: o `.hcd`
  terá de vir do rootfs/initramfs em `/lib/firmware/brcm/…`, não embutido.

### Dependência do .hcd (sem inventar nome)

- **FATO:** o `.hcd` ainda não foi extraído; o nome que ele tem no iOS é
  desconhecido para esta auditoria e **não** é afirmado aqui.
- **INFERÊNCIA:** quando extraído do aparelho de teste, ele provavelmente
  precisará ser **copiado/renomeado** para um dos nomes que o `btbcm` procura
  (lista acima, ex. `brcm/BCM.apple-n81.hcd` como nome genérico seguro, ou o nome
  específico `<HW>` depois que a subversão real for lida no log). Qual `<HW>`
  vale só se sabe com o chip respondendo — o log do `btbcm` imprime os nomes
  tentados, o que dispensa chute.
- **CHUTE a evitar:** assumir que o combo é "BCM4329" só porque o compatible
  existe. O Wi-Fi extraído tem `devid 0x432f` (registrado no projeto), o que é
  compatível com a família 4329, mas a parte BT e sua subversão só se confirmam
  via HCI. O n72 usa `brcm,bcm4329-bt` para um BCM4325
  (`wireless-and-pmu.md:9`), ou seja, o compatible é genérico da família.

### O que falta para o BT (FATO/INFERÊNCIA)

1. **Config/módulos (FATO):** `CONFIG_BT=m`, `CONFIG_BT_HCIUART=m`,
   `CONFIG_BT_BCM=m`, `CONFIG_BT_HCIUART_SERDEV=y`, `CONFIG_BT_HCIUART_H4=y`,
   `CONFIG_BT_HCIUART_BCM=y` em `build/kernel.config`; build só de `zImage dtbs`
   (`docs/build-status.md`). Ou embute (`=y`) ou compila e entrega os `.ko` +
   firmware no initramfs/rootfs. `CONFIG_SERIAL_DEV_BUS=y` já está presente, e o
   serial core registra a porta como controlador serdev
   (`drivers/tty/serial/serial_core.c:3147-3154`) — **INFERÊNCIA:** o
   `samsung_tty` não precisa de código serdev próprio.
2. **Qual UART (desconhecido):** nem o fork nem o OpeniBoot plat-a4 mencionam
   Bluetooth/Wi-Fi (`grep` por bluetooth/bcm4329/wifi em `plat-a4/` e `includes/`
   não retorna nada). No n72 o BT fica na UART1, mas isso é outro SoC/placa —
   **não transferir**. Fonte provável: device tree do iOS / `BlueTool` /
   observação no aparelho após o boot.
3. **Power/reset/wake (desconhecido):** sem GPIO driver e sem saber o pino
   `BT_REG_ON`/`BT_WAKE`/`HOST_WAKE` (nem se o power é compartilhado com o Wi-Fi
   via PMU, como no n72 — `wireless-and-pmu.md:5`), o primeiro teste depende de o
   OpeniBoot/iBoot ter deixado o combo ligado. **CHUTE:** não assumir que deixou.
4. **Flow control:** o binding de exemplo usa `uart-has-rtscts`; se os pinos
   RTS/CTS do BT estão muxados é desconhecido (depende do pinctrl).

## 2. UART S5L8930

- **FATO:** o dtsi do fork já define UART0: `serial@82500000`,
  `compatible = "apple,s5l-uart"`, `reg = <0x82500000 0x1000>`, IRQ `0x16` no
  `vic0`, `clocks = <&osc24M>`, `clock-names = "uart"`
  (`arch/arm/boot/dts/samsung/s5l8930.dtsi:30-39`). O n81 herda isso ao incluir o
  dtsi; o DTS n81 em si não adiciona UART. (A premissa "sem UART" vale para o
  arquivo n81, não para o DT final.)
- **FATO:** o driver é o `samsung_tty.c` com variante Apple: dados
  `s5l_serial_drv_data` (`drivers/tty/serial/samsung_tty.c:2551-2575`,
  `TYPE_APPLE_S5L`, FIFO 16, `UPIO_MEM32`), match DT `apple,s5l-uart`
  (`samsung_tty.c:2654-2655`), earlycon (`samsung_tty.c:2863`). Há tratamento
  específico de threshold/timeout Apple (`samsung_tty.c:299-300, 410-425,
  969-977, 1294-1296` etc.). `CONFIG_SERIAL_SAMSUNG=y`,
  `CONFIG_SERIAL_SAMSUNG_UARTS=4`, `CONFIG_SERIAL_SAMSUNG_CONSOLE=y`.
  **Atenção:** `SERIAL_SAMSUNG_UARTS=4` limita a 4 portas registradas; o SoC tem
  7 UARTs (abaixo) — se o BT estiver numa UART de índice ≥4, é preciso aumentar.
- **FATO (OpeniBoot):** 7 UARTs a partir de `0x82500000`, stride `0x100000`
  (`plat-a4/includes/hardware/uart.h:7-16,32`), IRQ base `0x16` + índice
  (`uart.h:34`, `plat-a4/uart.c:184-186`), clock-gate `0x30` + índice
  (`uart.h:33`, `uart.c:136-137`), registradores estilo Samsung
  ULCON/UCON/UFCON/UMCON/UTRSTAT/UFSTAT/UTXH/URXH/UBAUD/UDIVSLOT
  (`uart.h:18-29`). UART0 não tem UMCON/UMSTAT na tabela (`uart.c:13-16`).
  `uart_setup()` liga os gates de todas, põe 115200 e clock externo UCLK0
  (`uart.c:136-155`) — **INFERÊNCIA:** o kernel herda gates ligados se o boot
  passar pelo OpeniBoot, mas isso é estado herdado, não garantia.
- **CHUTE do fork:** `osc24M` como clock da UART. O baud é calculado a partir da
  taxa desse clock (`samsung_tty.c:1377-1448, 1494-1518`); se a taxa real do
  clock selecionado (UCLK0 no OpeniBoot) não for 24 MHz, o baud sai errado e o
  BT/console falham de forma silenciosa. Confirmar no primeiro boot (console
  UART0, se acessível, ou medindo o comportamento do BT a 115200).

## 3. IRQ (VIC) e clocks

- **FATO:** 4 VICs PL192 em `0xBF200000/0xBF210000/0xBF220000/0xBF230000` no dtsi
  (`s5l8930.dtsi:41-64`), driver `drivers/irqchip/irq-vic.c:514`
  (`arm,pl192-vic`). OpeniBoot confirma bases e o modelo: 128 IRQs, separador
  `0x20` por VIC (`plat-a4/includes/hardware/interrupt.h:8-16`,
  `plat-a4/interrupt.c:50-72`). Logo, IRQ global *N* = `vic(N/32)`, bit `N%32`
  (**INFERÊNCIA** direta do código): UART0 `0x16`→vic0/22 (como no dtsi), GPIO
  `0x74`→vic3/20, I2C `0x13-0x15`→vic0/19-21, SPI `0x1D-0x21`→vic0/29-31 e
  vic1/0-1.
- **FATO:** não há driver de clock do PMGR no fork (só `osc24M` fixo e o timer).
  OpeniBoot: PMGR em `0xBF100000`, gates em `+0x1010`, gate *g* = registrador
  `base + 4*g`, liga com bits `0xF` (`plat-a4/includes/hardware/clock.h:9,60-61`,
  `plat-a4/clock.c:141-152`). Gates conhecidos: I2C0-2 = `0x39,0x3A,0x3B`
  (`plat-a4/i2c.c:12-14`), SPI0-4 = `0x2B-0x2F`
  (`plat-a4/includes/hardware/spi.h:11-15`), UART0-6 = `0x30-0x36`
  (`uart.h:33`), GPIO = `0x2C` (`plat-a4/includes/hardware/gpio.h:34` — **nota:**
  colide com o gate do SPI1 na tabela do SPI; um dos dois pode estar errado no
  OpeniBoot, não resolver por chute).
- **INFERÊNCIA:** para o primeiro boot e para testes iniciais, depender do estado
  deixado pelo OpeniBoot (`a4.c:33-50` chama clock/gpio/uart/i2c/spi setup) é
  aceitável; para suspend/resume e para ligar o BT sob demanda, será preciso um
  driver de clock-gate mínimo (`apple,s5l8930-pmgr` ou similar) — não existe.

## 4. GPIO / pinctrl

- **FATO (OpeniBoot):** base `0xBFA00000`, IRQ `0x74`
  (`plat-a4/includes/hardware/gpio.h:5-8`). Modelo **um registrador de 32 bits
  por pino**: índice = `8*port + pin` (port = bits altos do "pinport"
  `0xP0N`), registrador = `GPIO + 4*índice`, bit 0 = estado/valor
  (`plat-a4/gpio.c:230-256`). Modos via máscara `0x27E`: entrada `0x210`, saída
  `0x212/0x213`, funções alternativas `0x230/0x250/0x270` (`gpio.c:277-337`);
  pull up/down nos bits 7-8 (`gpio.c:258-275`). Interrupção por pino: modo nos
  bits 1-3 do registrador do pino + `0x200` (`gpio.c:161-190`), enable/disable/
  status em blocos de 32 pinos em `+0x840/+0x800/+0x880`, pendência agregada em
  `+0xC00` (`gpio.h:17-20`, `gpio.c:124-217`). `NUM_GPIO 276` (`gpio.c:14`),
  embora a tabela de reset tenha 176 entradas (`gpio.c:28-51`) — divergência a
  resolver ao escrever o driver.
- **FATO (kernel):** `drivers/pinctrl/samsung/` só casa compatibles
  Exynos/S5PV210/S3C64xx (`pinctrl-samsung.c:1467-1513`), com modelo de bancos
  CON/DAT/PUD — **incompatível** com o registrador-por-pino Apple. Não há
  `gpio-samsung.c` separado nem qualquer compatible `apple,s5l8930-gpio`/
  `pinctrl` no fork. `CONFIG_PINCTRL_SAMSUNG=y`/`PINCTRL_EXYNOS=y` na config são
  peso morto para este SoC.
- **Conclusão (INFERÊNCIA):** é preciso um driver novo
  (ex.: `drivers/pinctrl/pinctrl-apple-s5l8930.c` ou `drivers/gpio/gpio-apple-s5l8930.c`)
  implementando gpiolib + irqchip filho (IRQ pai `0x74`) a partir do modelo
  acima. Ele é pré-requisito de: gpio-keys, `shutdown/wakeup-gpios` do BT,
  reset/power do Wi-Fi, e qualquer pinmux de UART/I2C/SPI. O n72 tem um
  `pinctrl-s5l8720` funcionando (`src/n72-linux/README.md:23`) — serve de
  referência de desenho, mas o código dele **não está** neste repositório
  (só docs) e o SoC é outro.

## 5. I2C e SPI

- **FATO (OpeniBoot I2C):** 3 controladores em `0x83200000/0x83300000/0x83400000`
  (`plat-a4/includes/hardware/i2c.h:5-7`), IRQ `0x13/0x14/0x15`, gates
  `0x39/0x3A/0x3B`, pinos SCL/SDA (pinport) `0x904/0x903`, `0x905/0x906`,
  `0xA00/0x907` (`plat-a4/i2c.c:12-14`; campos em `includes/i2c.h:58-70`).
  Registradores usados nos offsets `0x0,0x8,0xC,0x10,0x14,0x18,0x20,0x24`
  (`i2c.h:10-17`), com init escrevendo `0x30` em `+0x8` e `0x37` em `+0xC`
  (`i2c.c:31-54`). PMU fica no barramento 0, endereços de escrita/leitura
  `0xE9/0xE8` (`plat-a4/includes/hardware/pmu.h:5-8`), com 10 GPIOs de PMU
  (`pmu.h:28-30`) — relevante se o power do combo sair da PMU.
  **Nota:** os defines `I2C0_SCL_GPIO 0xB02` etc. em `i2c.h:41-44` divergem da
  tabela de `i2c.c:12-14`; confiar na tabela executada, não no header.
- **INFERÊNCIA (I2C kernel):** o layout acima não é o do `i2c-s3c2410`
  (compatibles em `drivers/i2c/busses/i2c-s3c2410.c:140-145`, nenhum Apple).
  `CONFIG_I2C_S3C2410=y` não vai bindar; provável driver novo
  `i2c-apple-s5l8930` (o controlador parece ser o "I2C" proprietário Apple com
  registradores de operação, a julgar por `i2c.c:95-129`). Sem I2C não há PMU,
  sensores nem codec — mas nada disso bloqueia o primeiro boot.
- **FATO (OpeniBoot SPI):** 5 controladores em `0x82000000`–`0x82400000` stride
  `0x100000`, IRQ `0x1D-0x21`, gates `0x2B-0x2F`
  (`plat-a4/includes/hardware/spi.h:5-23`, tabela em `plat-a4/spi.c:50-56`);
  `spi_setup()` só habilita SPI1-3 (`spi.c:362-369`). Registrador de setup com
  bits próprios (master, word size, clock source — `spi.h:25-35`).
- **INFERÊNCIA (SPI kernel):** controlador proprietário Apple, ≠ `spi-s3c64xx`
  (compatibles em `drivers/spi/spi-s3c64xx.c:1641-1669`, nenhum Apple);
  `CONFIG_SPI_S3C64XX=y` não binda. Driver novo necessário quando algum
  periférico SPI for alvo (ex.: touch/NAND não são SPI aqui — não assumir).

## 6. Botões (Home / power / volume) e gpio-keys

- **FATO (OpeniBoot):** `BUTTONS_HOME 0x0`, `BUTTONS_HOLD 0x1` (power/sleep),
  `BUTTONS_VOLUP 0x2`, `BUTTONS_VOLDOWN 0x3`, `BUTTONS_RINGERAB 0x4` (não existe
  no iPod) em `plat-a4/includes/hardware/buttons.h:6-10`. Como esses valores vão
  direto para `gpio_pin_state()` (`plat-a4/buttons.c:6-11`), eles são índices de
  pino GPIO 0-3 (port 0), **ativos em nível baixo** (pressionado = estado 0).
  O menu do OpeniBoot usa polling desses pinos (`menu/menu.c:97-122`).
- **FATO (inconsistência):** os defines de IRQ dos botões
  (`BUTTONS_HOLD_IRQ 0x2D`, `VOLUP 0x29`, `VOLDOWN 0x2A`, sem `HOME_IRQ`,
  `buttons.h:14-17`) **não são usados** em nenhum lugar do plat-a4 e não batem
  com os índices de pino 0-3 nem com a IRQ única do GPIO (`0x74`). Não usar
  esses números no DTS; o caminho coerente é IRQ do GPIO por pino via driver
  novo (seção 4), com `autoflip`/nível a confirmar (`buttons.h:19-35` sugere
  tipo 1, autoflip 1, nível 1 p/ Home/Hold e 0 p/ volume — **CHUTE** até testar).
- **FATO (kernel):** `drivers/input/keyboard/gpio_keys.c` casa `gpio-keys`
  (`gpio_keys.c:832`), lê `linux,code`, `debounce-interval` (default 5 ms),
  `wakeup-source` (`gpio_keys.c:795-823`); `CONFIG_KEYBOARD_GPIO=y` e
  `CONFIG_INPUT_EVDEV=y` já estão na config. Falta só o GPIO por baixo.
  `CONFIG_KEYBOARD_GPIO_POLLED` está desligado — polling seria um plano B
  temporário sem IRQ, mas ainda precisa do driver GPIO.

## 7. Fragmento DTS proposto (NÃO aplicado — só proposta comentada)

Para uma fase pós-primeiro-boot, sobre o `s5l8930.dtsi` + n81. Tudo que é
desconhecido está como `TODO`; **não compilar isto como está** sem resolver os
TODOs (os nós de GPIO/I2C/SPI pressupõem drivers que ainda não existem).

```dts
/* ===== Plataforma S5L8930 — proposta, NÃO aplicada =====
 * Endereços/IRQs: OpeniBoot plat-a4 (citado no texto). GPIOs de BT e
 * índice da UART do BT: DESCONHECIDOS — TODO, não chutar.
 */

/* TODO(driver): pinctrl/gpio Apple novo. Modelo: 1 reg/pino em
 * 0xBFA00000, IRQ pai 0x74 = vic3 bit 20. Compatible inventado
 * aqui só como placeholder do driver a escrever. */
gpio: gpio@bfa00000 {
	compatible = "apple,s5l8930-gpio"; /* TODO: driver inexistente */
	reg = <0xbfa00000 0x1000>;        /* TODO: tamanho real do bloco */
	interrupt-parent = <&vic3>;
	interrupts = <20>;                /* 0x74 - 3*32 */
	gpio-controller;
	#gpio-cells = <2>;
	interrupt-controller;
	#interrupt-cells = <2>;
	/* clocks = <&pmgr TODO gate 0x2c?>; */ /* ver colisão SPI1/gpio */
};

/* Botões: pinos 0-3, ativo baixo (OpeniBoot buttons.h:6-10,
 * buttons.c:6-11). HOLD = power/sleep. */
gpio-keys {
	compatible = "gpio-keys";
	home {
		label = "Home";
		linux,code = <102>; /* KEY_HOME — TODO: confirmar p/ UI */
		gpios = <&gpio 0 1>; /* GPIO_ACTIVE_LOW */
		debounce-interval = <20>; /* TODO: medir */
		wakeup-source;
	};
	power {
		label = "Power";
		linux,code = <116>; /* KEY_POWER */
		gpios = <&gpio 1 1>;
		debounce-interval = <20>;
		wakeup-source;
	};
	volume-up {
		label = "Volume Up";
		linux,code = <115>; /* KEY_VOLUMEUP */
		gpios = <&gpio 2 1>;
		debounce-interval = <20>;
	};
	volume-down {
		label = "Volume Down";
		linux,code = <114>; /* KEY_VOLUMEDOWN */
		gpios = <&gpio 3 1>;
		debounce-interval = <20>;
	};
};

/* UARTs além da UART0: base 0x82500000 + n*0x100000, IRQ 0x16+n
 * (uart.h:7-16,34). Exemplo genérico p/ UART1 — TODO: confirmar
 * qual UART é do BT antes de pendurar o nó bluetooth nela. */
uart1: serial@82600000 {
	compatible = "apple,s5l-uart";
	reg = <0x82600000 0x1000>;
	reg-io-width = <4>;
	id = <1>;
	interrupt-parent = <&vic0>;
	interrupts = <0x17>;
	clocks = <&osc24M>; /* TODO: taxa real do UCLK — ver seção 2 */
	clock-names = "uart";
	/* uart-has-rtscts; */ /* TODO: só se RTS/CTS muxados p/ o BT */
	status = "disabled";   /* TODO: habilitar só a UART confirmada */

	bluetooth {
		compatible = "brcm,bcm4329-bt"; /* TODO: confirmar família/subversão via HCI */
		/* max-speed = <921600>; */     /* TODO: só após 115200 funcionar */
		/* shutdown-gpios = <&gpio TODO 0>; */      /* BT_REG_ON: pino desconhecido */
		/* device-wakeup-gpios = <&gpio TODO 0>; */ /* BT_WAKE: pino desconhecido */
		/* interrupt-parent = <&gpio>; */           /* HOST_WAKE: pino desconhecido */
		/* interrupts = <TODO 2>; interrupt-names = "host-wakeup"; */
		/* vbat-supply = <&TODO>; vddio-supply = <&TODO>; */ /* PMU? */
	};
};

/* I2C: 0x832/833/83400000, IRQ 0x13/14/15 (i2c.c:12-14).
 * TODO(driver): controlador Apple, não usar samsung,s3c2410-i2c. */
i2c0: i2c@83200000 {
	compatible = "apple,s5l8930-i2c"; /* TODO: driver inexistente */
	reg = <0x83200000 0x1000>;
	interrupt-parent = <&vic0>;
	interrupts = <0x13>;
	#address-cells = <1>;
	#size-cells = <0>;
	status = "disabled";
	/* pmu@... { TODO: PMU no bus 0, addr escrita 0xe9/leitura 0xe8
	 * (pmu.h:5-8) — endereçamento incomum, modelar com cuidado }; */
};

/* SPI: 0x820..82400000, IRQ 0x1d..0x21 (spi.h:5-21).
 * TODO(driver): controlador Apple, não usar samsung,s3c6410-spi. */
spi1: spi@82100000 {
	compatible = "apple,s5l8930-spi"; /* TODO: driver inexistente */
	reg = <0x82100000 0x1000>;
	interrupt-parent = <&vic0>;
	interrupts = <0x1e>;
	#address-cells = <1>;
	#size-cells = <0>;
	status = "disabled";
};
```

### Fragmento de config proposto (NÃO aplicado)

```text
# Bluetooth embutido (alternativa: compilar módulos e entregá-los
# no initramfs/rootfs — hoje BT=m e módulo nenhum é compilado)
CONFIG_BT=y
CONFIG_BT_BREDR=y
CONFIG_BT_LE=y
CONFIG_BT_HCIUART=y
CONFIG_BT_HCIUART_SERDEV=y   # já =y
CONFIG_BT_HCIUART_H4=y       # já =y
CONFIG_BT_HCIUART_BCM=y      # já =y (bool dentro do HCIUART)
CONFIG_BT_BCM=y              # segue o BT_HCIUART_BCM
CONFIG_SERIAL_DEV_BUS=y      # já =y
CONFIG_FW_LOADER=y           # já =y; .hcd vai em /lib/firmware/brcm/

# Plataforma já presente e suficiente p/ gpio-keys quando houver GPIO:
CONFIG_KEYBOARD_GPIO=y       # já =y
CONFIG_INPUT_EVDEV=y         # já =y
CONFIG_GPIOLIB=y             # já =y
CONFIG_GPIO_CDEV=y           # já =y (útil p/ depurar pinos)

# TODO: subir se a UART do BT tiver índice >= 4 (SoC tem 7 UARTs)
# CONFIG_SERIAL_SAMSUNG_UARTS=7

# Peso morto p/ este SoC (não bindam; remover só numa limpeza geral,
# não é requisito): PINCTRL_SAMSUNG/EXYNOS, I2C_S3C2410, SPI_S3C64XX
```

## 8. Como testar após o primeiro boot (sem promessa de funcionamento)

Pré-condição: shell estável via framebuffer/USB gadget, como no plano atual.
Nada abaixo pressupõe que o BT responda; cada passo tem um resultado negativo
informativo.

1. **Inventário:** `dmesg | grep -i -E 'serial|ttyS|vic|gpio|bluetooth|hci'`,
   `ls /sys/class/tty/`, `cat /proc/interrupts`. Esperado hoje: só UART0
   (`ttyS0`?) e nenhum `hci0`. Se nem a UART0 aparecer, o problema é anterior
   (clock/IRQ/DTS), não é Bluetooth.
2. **Config primeiro:** rebuild com o fragmento de config acima (ou módulos
   entregues) e conferir `zcat /proc/config.gz | grep CONFIG_BT` se
   `IKCONFIG` estiver ligado (não verificado) — sem isso, qualquer teste de BT
   é inválido.
3. **Descobrir a UART do BT sem chutar:** fontes fora do kernel — device tree do
   iOS da fase 0, strings do `BlueTool`/firmware do próprio aparelho, e a
   listagem de `/usr/share/firmware` em andamento. Só depois habilitar **uma**
   UART candidata por vez no DTS (nó `bluetooth` filho dela), mantendo as demais
   `disabled`.
4. **Primeiro contato HCI:** com o nó presente e **sem** `.hcd` ainda, subir a
   interface (`hciconfig hci0 up` ou `bluetoothctl`) e ler o log: se o chip
   responder, o `btbcm` imprime nome/subversão e os nomes de `.hcd` tentados
   (`btbcm.c:625-627, 686-688`). Timeout/sem resposta ⇒ hipóteses, nesta ordem:
   UART errada, combo sem power/reset, baud errado (clock `osc24M` chutado),
   RTS/CTS. Não concluir "chip morto".
5. **Firmware:** instalar o `.hcd` extraído do próprio aparelho em
   `/lib/firmware/brcm/` com um dos nomes que o log pediu (seção 1), reiniciar a
   interface e conferir *"Patch"* aplicado no log (`btbcm.c:672-674`). Se o
   patch falhar, registrar o erro exato antes de trocar nome/arquivo.
6. **GPIO/botões (depois do driver novo):** validar pinos 0-3 com
   `gpioget`/sysfs debug e `evtest` nos eventos Home/Power/Vol+/Vol-, conferindo
   ativo-baixo e debounce; só então ligar `shutdown/wakeup-gpios` do BT, um de
   cada vez, observando se o HCI some/aparece de forma reproduzível.
7. **I2C/SPI:** só após drivers novos; começar por leitura não destrutiva
   (ex.: registrador conhecido da PMU no I2C0) e `i2cdetect` com cautela —
   endereços de escrita/leitura distintos da PMU (`0xE9/0xE8`) podem confundir
   ferramentas genéricas.

## Lacunas que esta auditoria não resolve

- Qual UART liga ao combo Wi-Fi/BT, pinos `BT_REG_ON`/`BT_WAKE`/`HOST_WAKE`,
  fonte de alimentação do combo (PMU? GPIO do SoC?) e pinmux/RTS-CTS.
- Nome/conteúdo do `.hcd` no iOS (extração em andamento) e a subversão real do
  controlador BT.
- Taxa real do clock da UART (o `osc24M` do dtsi é chute do fork) e tamanho real
  dos blocos MMIO de GPIO/I2C/SPI.
- Divergências internas do OpeniBoot: gate do GPIO (`0x2C`) vs SPI1 (`0x2C`);
  pinos I2C do header vs tabela executada; `NUM_GPIO 276` vs tabela de 176;
  IRQs de botão não usadas e incompatíveis com os pinos.
- Se o estado deixado pelo OpeniBoot (gates ligados, UARTs a 115200) sobrevive
  até o kernel no caminho de boot real — só o primeiro boot em RAM diz.
