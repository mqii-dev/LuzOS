# Plataforma mínima S5L8930 — GPIO/pinctrl + clock-gates PMGR (n81ap)

Preparado em 2026-12-13, trabalho reversível na VM. **Nada foi tocado
no aparelho, nada foi aplicado à árvore principal do kernel, ao kit
de boot, a zips/initramfs existentes, e nenhum blob de
`firmware privado (não incluído) ` foi copiado para cá.** É o passo 2 da ordem
sugerida em `../drivers-prep/README.md` (depois do primeiro boot RAM,
que ainda não aconteceu — a tentativa via WSL falhou no USB e nada
foi gravado no iPod).

**Estado honesto:** dois esqueletos C revisáveis que compilam como
`.o` contra a árvore do fork; nenhum driver funciona, nada foi
testado em hardware. Saída GPIO, IRQ de GPIO e desligar clock-gate
nascem **desligados por parâmetro** para o primeiro teste em RAM ser
só leitura.

Caminhos relativos a `~/workspace/ipod-touch4-linux/`. Legenda:
**FATO** = está no código citado · **INFERÊNCIA** = dedução do código
· **CHUTE/TODO** = hipótese a confirmar no aparelho.

## Arquivos

- `src/gpio-apple-s5l8930.c` (419 linhas) — gpiochip mínimo: probe
  sem tocar no hardware, leitura de entrada, direção; saída e IRQ
  atrás de parâmetros desligados.
- `src/clk-apple-s5l8930-pmgr.c` (246 linhas) — 64 clock-gates do
  PMGR via CCF, `CLK_IGNORE_UNUSED` em todos, `disable()` no-op por
  padrão, dump só-leitura dos gates ligados no probe.
- `src/Kconfig`, `src/Makefile` — próprios; servem para build
  externo de verificação e como proposta de fiação in-tree.
- `dts/n81-platform-fragment.dtsi` — nós PMGR/GPIO/gpio-keys, todos
  `status = "disabled"`.
- `config/n81-platform.config` — fragmento proposto (`=y`, não
  aplicado).
- `patches/0001-platform-s5l8930-gpio-pmgr-skeletons.patch` — só
  arquivos novos (`drivers/gpio/…`, `drivers/clk/…`), **não
  aplicado**; dry-run OK em árvore vazia em `/tmp`.
- `build/` — `.o` compilados, log do build de módulos e
  `kernel-out/` (saída separada do `modules_prepare`, 3,4 MB; a
  `build/kernel-out/` do kit não foi usada nem alterada).

## Fatos confirmados (arquivo:linha)

### GPIO

- **FATO:** base `0xBFA00000`, IRQ agregada `0x74`
  (`src/openiBoot/plat-a4/includes/hardware/gpio.h:5-8`) — a base
  citada na tarefa confere no código, não foi assumida.
- **FATO:** 1 registrador de 32 bits por pino; "pinport" `0xP0N` →
  índice `8*port + pin`, registrador `base + 4*índice`, bit 0 =
  nível/valor (`plat-a4/gpio.c:230-256`). Port `0x16` é especial
  (SPI, não implementado lá — `gpio.c:234-236,250-251`).
- **FATO:** modo via máscara `0x27E`: entrada `0x210`, saída
  `0x212` (valor 0) / `0x213` (valor 1, máscara `0x27F`), funções
  alternativas `0x230/0x250/0x270`, reset = tabela por pino com
  máscara `0x3FF` (`gpio.c:277-337`). Pull up/down nos bits 7-8:
  `0x3<<7` = up, `0x1<<7` = down, `0` = desligado
  (`gpio.c:258-275`).
- **FATO:** IRQ por pino: modo nos bits 1-3 do registrador do pino
  mais bit `0x200` (`gpio.c:161-190`); blocos de 32 pinos —
  disable `+0x800`, enable `+0x840`, status `+0x880`, pendência
  agregada `+0xC00` (`gpio.h:17-20`); handler lê o agregado, acha
  bloco/pino, limpa escrevendo o bit no status (`gpio.c:124-159`);
  enable/disable escrevem o bit no registrador do bloco
  (`gpio.c:192-217`). `GPIO_NUMINTGROUPS 7` (`gpio.h:23`).
- **FATO (divergência):** `NUM_GPIO 276` (`gpio.c:14`), mas a tabela
  de reset tem **176** entradas nas duas variantes
  (`gpio.c:28-51` e `53-76`, contadas). 176 = 22 ports × 8, e o
  port especial é `0x16` = 22 — coerente com 176 pinos "normais".
- **FATO:** botões Home/Hold/Vol+/Vol− = pinos GPIO 0/1/2/3,
  ativo-baixo (`plat-a4/includes/hardware/buttons.h:6-10`,
  `plat-a4/buttons.c:6-11`). Valores de reset deles:
  `0x210, 0x210, 0x390, 0x390` (`gpio.c:29`). Os defines de IRQ de
  botão (`buttons.h:14-17`) não são usados no plat-a4 e não batem
  com os pinos nem com a IRQ `0x74` — não usar.
- **FATO:** reset do chip Wi-Fi/SDIO é o pino GPIO 6
  (`plat-a4/includes/hardware/sdio.h:7`), acionado 0→1 com delays
  em `plat-a4/sdio.c:155-157` (linhas do `sdio_reset`); reset dele
  na tabela é `0x213` (saída alta, `gpio.c:29`). **Não acionar
  nesta fase** — só registrado para a fase Wi-Fi.
- **FATO:** `gpio_setup()` só instala/habilita a IRQ agregada e lê
  pinos de identificação de placa; não liga clock-gate nenhum
  (`gpio.c:80-122`). `GPIO_CLOCKGATE 0x2C` (`gpio.h:34`) nunca é
  usado no plat-a4.

### PMGR / clock-gates

- **FATO:** PMGR em `0xBF100000` (`plat-a4/includes/hardware/
  clock.h:9`); gates em `PMGR + 0x1010`, gate `g` = `base + 4*g`,
  `g ≤ 0x3F` (`clock.h:60-61`, `plat-a4/clock.c:141-155`).
- **FATO:** ligar = bits 0-3 em `0xF`, desligar = bits 0-3 em `0`;
  depois espera `(reg & 0xF) == ((reg >> 4) & 0xF)`
  (`clock.c:147-154`). **INFERÊNCIA:** bits 4-7 são espelho/status.
- **FATO:** `clock_setup()` **não** reseta gates nem PLLs no caminho
  normal (o bloco de reset está sob `if (0)`, `clock.c:393-407`);
  só reescreve os divisores (`clock_init_clocks`) e calcula
  frequências. Ou seja: o estado dos gates que o Linux herda é o
  que iBoot/OpeniBoot deixaram, mais o que os setups ligam.
- **FATO:** ordem no OpeniBoot: `clock_setup` → `gpio_setup` →
  `uart_setup` → `i2c_setup` → `spi_setup` (`plat-a4/a4.c:33-50`).
  `uart_setup` liga os gates `0x30-0x36` (7 UARTs,
  `plat-a4/uart.c:137`, base em `includes/hardware/uart.h:33`);
  `i2c_setup` liga `0x39/0x3A/0x3B` (tabela executada,
  `plat-a4/i2c.c:12-14,32`); `spi_setup` liga os gates dos SPIs
  0,1,2 = `0x2B/0x2C/0x2D` — o comentário diz "SPIs 1-3", mas o
  código `((0x7 >> i) & 1)` habilita i=0,1,2 (`plat-a4/spi.c:
  359-375`). **Consequência:** o gate `0x2C` estará ligado quando o
  Linux entrar, seja ele do GPIO ou do SPI1; o dump de gates
  sozinho não resolve a colisão.
- **FATO (colisões/divergências do OpeniBoot):**
  `GPIO_CLOCKGATE 0x2C` (`gpio.h:34`) = `SPI1_CLOCKGATE 0x2C`
  (`includes/hardware/spi.h:12`); header de I2C diz gates
  `0x24/0x26` (`includes/hardware/i2c.h:46-47`), mas a tabela
  executada usa `0x39-0x3B` e `0x24` é o gate do SDIO
  (`sdio.h:5`, usado em `sdio.c:608`). Confiar no código executado.
- **FATO:** existe reset por gate (`clock_gate_reset`,
  `clock.c:187-198`, bit 31, só alguns gates) — **não implementado
  de propósito** nesta fase.

### Kernel (fork apple-n90)

- **FATO:** o `s5l8930.dtsi` do fork tem UART0, 4 VICs PL192
  (`0xBF200000-0xBF230000`), timer (`0xBF102000`) e USB; não tem
  GPIO, PMGR, I2C nem SPI
  (`src/linux-apple-n90/arch/arm/boot/dts/samsung/s5l8930.dtsi:
  30-109`). IRQ global `N` = VIC `N/32`, linha `N%32`
  (**INFERÊNCIA** de `plat-a4/includes/hardware/interrupt.h:8-16`);
  logo GPIO `0x74` = VIC3 linha 20.
- **FATO:** `build/kernel.config` já tem `GPIOLIB/OF_GPIO/
  GPIO_CDEV/COMMON_CLK/KEYBOARD_GPIO/INPUT_EVDEV/DEBUG_FS =y`, mas
  **não** tem `GPIOLIB_IRQCHIP` (símbolo promptless, só via
  `select` — `drivers/gpio/Kconfig:41-43`); sem ele `gc.irq` não
  existe e o driver de GPIO não compila. O `src/Kconfig` proposto
  faz `select GPIOLIB_IRQCHIP`.
- **FATO:** `pinctrl-samsung` não serve (modelo de bancos CON/DAT/
  PUD ≠ registrador-por-pino Apple) — detalhe em
  `../drivers-prep/research/bluetooth-plataforma.md` §4.

## Mapa de registradores (confirmado)

### GPIO — base `0xBFA00000`

| Offset | O quê | Fonte |
|---|---|---|
| `+0x000 + 4*n` | registrador do pino `n` (bit0 nível; bits1-3 modo IRQ; bits7-8 pull; máscara de modo `0x27E`) | `gpio.c:230-337` |
| `+0x800 + 4*b` | GPIOIC_DISABLE, bloco `b` de 32 pinos (escrever bit desabilita) | `gpio.h:18`, `gpio.c:209-217` |
| `+0x840 + 4*b` | GPIOIC_ENABLE (escrever bit habilita) | `gpio.h:19`, `gpio.c:205-206` |
| `+0x880 + 4*b` | GPIOIC_INTSTS (escrever bit limpa pendência) | `gpio.h:20`, `gpio.c:133-156` |
| `+0xC00` | GPIOIC_INT, pendência agregada por bloco | `gpio.h:17`, `gpio.c:128` |

Offsets `0x80/0xA0/0xC0/0xE0/0x320` (`GPIO_INTLEVEL/INTSTAT/INTEN/
INTTYPE/FSEL`, `gpio.h:11-15`) existem como defines mas **não são
usados** no plat-a4 — provavelmente herança de outro SoC; ignorar
até prova em contrário. Tamanho real do bloco: **TODO** (o DTS
propõe `0x1000`, que alcança `+0xC00`).

Modos do registrador do pino (máscara `0x27E`, `gpio.c:287-330`):
entrada `0x210` · saída `0x212/0x213` · alt `0x230/0x250/0x270`
(com bit `0x10` limpo no código) · reset = tabela. **INFERÊNCIA:**
bit 1 = saída; o resto da semântica (drive, função exata de cada
alt) é **TODO**.

### PMGR gates — janela `0xBF101010` (PMGR `0xBF100000 + 0x1010`)

Gate `g` em `+4*g`, `g = 0x00-0x3F`; bits 0-3 pedido, bits 4-7
status (inferência). Gates com dono conhecido no código executado:

| Gate | Dono | Fonte |
|---|---|---|
| `0x0B,0x0D,0x0F,0x12,0x13,0x3E` | display/CLCD | `clcd.c:243-256,781` |
| `0x11` | MIPI DSIM | `includes/hardware/mipi_dsim.h:6` |
| `0x1B` | EDRAM (só define) | `includes/hardware/a4.h:47` |
| `0x1D` | USB (define "UNK1") | `includes/hardware/usbphy.h:48` |
| `0x24` | SDIO/Wi-Fi | `sdio.h:5`, `sdio.c:608` |
| `0x25` | timer (só define) | `includes/hardware/timer.h:37` |
| `0x2B-0x2F` | SPI0-4 | `spi.h:11-15`, `spi.c:50-56` |
| `0x2C` | SPI1 **e** GPIO (colisão, ver acima) | `spi.h:12`, `gpio.h:34` |
| `0x30-0x36` | UART0-6 | `uart.h:33`, `uart.c:137` |
| `0x39-0x3B` | I2C0-2 | `i2c.c:12-14` |

PLLs/divisores (`clock.h:13-58`, `clock.c:44-100`) **não** foram
modelados: a taxa que o driver de gates devolve é a do pai
(`osc24M`), placeholder — não confiar para baud de UART.

## O que os esqueletos fazem (e não fazem)

**GPIO** (`apple,s5l8930-gpio`): probe só mapeia e registra o
gpiochip (176 pinos por padrão, `apple,ngpio` no DT, teto 276) —
nenhuma leitura/escrita de hardware no probe. `get` lê o bit 0;
`get_direction` infere pelo bit 1. Travas, todas padrão **0**:

- `allow_input_writes=0` → `direction_input()` é no-op com sucesso
  (confia no estado do OpeniBoot; permite ler botão via GPIO cdev
  sem escrever modo). Com `=1`, escreve `0x210` máscara `0x27E`.
- `allow_output=0` → `direction_output()` retorna `-EPERM` e
  `set()` não escreve. **Não ligar** até existir um pino sabidamente
  inofensivo; nunca em power/reset Wi-Fi/BT nesta fase.
- `enable_irq=0` → handler encadeado da IRQ `0x74` não é instalado
  (domínio existe, nada dispara; primeiro teste é polling).
- `allow_irq_writes=0` → mask/unmask/set_type não escrevem
  (set_type retorna `-EPERM`, então gpio-keys falha de propósito
  nesta configuração — ele é fase posterior).

O handler de IRQ espelha `gpio_handle_interrupt` com limite de
iterações (o original gira até zerar; pendência que não limpa não
pode travar o kernel). Mapeamento de tipo de IRQ
(`0x4` nível alto, `0x6` nível baixo, `0x8` subida, `0xA` descida,
`0xC` ambas/autoflip) é **INFERÊNCIA** de `gpio.c:161-179`.

**PMGR** (`apple,s5l8930-pmgr-gates`, reg = janela dos gates):
registra os 64 gates no CCF (`clocks = <&pmgr GATE>`), todos com
`CLK_IGNORE_UNUSED` — sem isso o `clk_disable_unused()` desligaria
no fim do boot o que o OpeniBoot deixou ligado e ninguém
reivindicou (UART/display/USB), travamento provável.
`allow_disable=0` (padrão) → `disable()` é no-op. `enable()`
escreve `0xF` e espera o status com timeout de ~10 ms (o OpeniBoot
espera para sempre). O probe **lê** os 64 gates e loga os ligados —
é o dado diagnóstico principal desta fase; se ler o PMGR travar, o
nó nasce `disabled` e só é ligado em teste dedicado.

**Pinctrl de verdade não foi escrito**: funções alternativas, pull
e pinmux por periférico ficam para quando um consumidor concreto
(UART do BT, SPI do touch, I2C) precisar — o gpiochip já expõe
leitura/direção, que é o gargalo dos botões.

## Verificação feita de verdade (VM, 2026-12-13)

Toolchain ARM e dtc não estavam instalados e o apt do sistema
estava ocupado (replay); os `.deb` já estavam em cache e foram
extraídos para `/tmp/toolchain` (gcc-arm 13.3.0, dtc 1.7.0 — as
mesmas versões registradas em `docs/build-status.md`). Com apt
livre, o equivalente é instalar `gcc-arm-linux-gnueabihf
device-tree-compiler bc bison flex libelf-dev` normalmente; os
comandos abaixo assumem isso no PATH (aqui rodaram com
`PATH=/tmp/toolchain/bin:$PATH` e `LD_LIBRARY_PATH` apontando para
a extração).

1. **DTS sintaxe OK.** DTS de teste em `/tmp/n81-platform-dts-test/`
   (`s5l8930.dtsi` + fragmento + raiz mínima):
   ```
   cpp -nostdinc -undef -x assembler-with-cpp \
     -I src/linux-apple-n90/arch/arm/boot/dts/samsung \
     -I platform-prep/dts test.dts -o test.pre.dts
   dtc -I dts -O dtb -o test.dtb test.pre.dts   # exit 0, 2.991 bytes
   ```
   Warnings restantes: só os pré-existentes do `s5l8930.dtsi`
   (unit-address dos VICs/timer em maiúsculas). Prova sintaxe, não
   que os nós descrevem o hardware certo.
2. **`.o` compilam limpos** (sem warnings) contra a árvore do fork,
   saída separada em `platform-prep/build/kernel-out/` (cópia da
   `build/kernel.config` + `CONFIG_GPIO_DWAPB=y` **só na cópia**,
   como seletor de `GPIOLIB_IRQCHIP` para a verificação externa;
   in-tree quem seleciona é o `src/Kconfig` proposto):
   ```
   cp build/kernel.config platform-prep/build/kernel-out/.config
   echo CONFIG_GPIO_DWAPB=y >> platform-prep/build/kernel-out/.config
   make -C src/linux-apple-n90 O=$PWD/platform-prep/build/kernel-out \
     ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- -j4 modules_prepare
   make -C src/linux-apple-n90 O=$PWD/platform-prep/build/kernel-out \
     ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- \
     M=$PWD/platform-prep/src modules
   ```
   Resultado: `CC [M] gpio-apple-s5l8930.o` (120.640 B, sha256
   `d601911a…`) e `CC [M] clk-apple-s5l8930-pmgr.o` (92.372 B,
   sha256 `f6e79789…`), cópias em `build/`, log em
   `build/modules-build.log`.
3. **`.ko` NÃO linka** — mesmo motivo já documentado em
   `drivers-prep/VERIFICACAO.md`: sem `Module.symvers` (o kernel do
   kit compilou só `zImage dtbs`), o modpost falha com símbolos
   indefinidos (`__platform_driver_register`, `gpiochip_get_data`
   etc.). Não é erro dos esqueletos; para teste em RAM o caminho é
   compilar built-in (`=y`) num build de teste, pois o initramfs
   não carrega módulos.
4. **Patch dry-run OK** em árvore vazia em `/tmp`
   (`patch -p1 --dry-run`, exit 0, 2 arquivos novos). Não aplicado.

Não verificado: qualquer comportamento em hardware, compilação
built-in dentro de um zImage, e os TODOs abaixo.

## Plano de teste seguro em RAM (depois do 1º boot estável)

Pré-condições: shell estável via USB gadget/framebuffer num boot
RAM comum (kit atual, sem estes drivers), backup/bateria como já
combinado, e um build de teste **separado** (zImage/DTB novos, sem
sobrescrever o kit) com `config/n81-platform.config` mesclado e o
fragmento DTS incluído. Um nó por boot, sempre RAM-only; reset
duro volta ao iOS intacto.

**Etapa A — PMGR só leitura.** Habilitar só o nó `pmgr`
(`status = "okay"`), GPIO continua disabled. Esperado: log
`gate 0x.. ligado na entrada` para UARTs/I2C/SPI/display etc. e
`64 clock-gates registrados`. Capturar: `dmesg` completo,
`/sys/kernel/debug/clk/clk_summary`, `cat /proc/interrupts`.
Critério de parada: travou no probe ou sumiu console/USB → não
insistir; o dado é "ler PMGR neste estado não é seguro" e volta-se
ao boot sem o nó. **Não** chamar enable/disable de gate nenhum
nesta etapa (nenhum consumidor deve referenciar `&pmgr` ainda).

**Etapa B — GPIO polling dos botões.** Habilitar só o nó `gpio`
(parâmetros todos no padrão 0), `gpio-keys` continua disabled.
No shell: `gpiodetect`, `gpioinfo`, e ler os pinos 0-3 repetindo
com botão solto/pressionado, ex. `gpioget gpiochip0 0` (ajustar
chip/linha pelo `gpioinfo`; se `libgpiod` não estiver no rootfs,
usar `/sys/kernel/debug/gpio`). Esperado **se** o modelo estiver
certo: solto = 1, pressionado = 0 (ativo-baixo), Home/Hold/Vol
respondendo cada um no seu pino. Capturar: saída dos comandos com
anotação de qual botão estava pressionado, `dmesg`,
`/proc/interrupts` (a IRQ 0x74 não deve disparar — handler nem foi
instalado). Critérios de parada: leitura sempre 0 ou sempre 1 nos
4 pinos, travamento ao ler, ou nível invertido → parar, registrar
e **não** tentar `allow_input_writes=1` no mesmo boot sem analisar
o log (volume tem reset `0x390`, diferente de Home/Hold `0x210` —
se só volume não responder, essa é a primeira hipótese).
**Proibido nesta etapa:** `allow_output=1`, qualquer escrita em
pino de power/reset Wi-Fi/BT (ex. pino 6), habilitar gpio-keys.

**Etapa C — só com A+B verdes, em boots separados:** (1)
`allow_input_writes=1` e repetir a leitura dos botões; (2) IRQ:
`enable_irq=1 allow_irq_writes=1` + habilitar `gpio-keys`,
conferir eventos com `evtest` e contagem em `/proc/interrupts`,
um botão por vez; se houver tempestade de IRQ, reset e voltar ao
polling. Saída GPIO e `allow_disable=1` continuam fora até um
consumidor concreto pedir, com pino/gate identificado e critério
de parada próprio.

Logs a guardar de cada boot (colar no relatório da sessão):
`dmesg` inteiro, comando exato de boot, qual nó estava `okay`,
parâmetros passados, saídas de `gpiodetect/gpioinfo/gpioget` ou
`clk_summary`, e o que a tela/USB fizeram. Sem log, o teste não
conta como dado.

## Inferências e TODOs (não confundir com fato)

- **INFERÊNCIA:** bits 4-7 do gate = status; bit 1 do pino =
  saída; mapeamento tipo-de-IRQ → modo; IRQ `0x74` = VIC3/20.
- **TODO:** ngpio real (176 vs 276) e tamanho real dos blocos MMIO
  GPIO/PMGR; dono do gate `0x2C`; semântica completa dos modos/
  pulls/funções alternativas; se ler registrador de pino/gate com
  clock desligado trava ou devolve lixo; taxas reais dos gates
  (PLLs/divisores); debounce e códigos de tecla definitivos;
  binding DT formal (`apple,ngpio` é propriedade inventada do
  esqueleto); pinctrl de verdade.
- **Fora de escopo aqui:** power/reset/wake de Wi-Fi e BT, qual
  UART é do BT, touch, display próprio — dependem desta base e
  seguem a ordem do `drivers-prep/README.md`.
