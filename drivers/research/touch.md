# Touch — auditoria para Linux no iPod touch 4 (n81ap / iPod4,1)

Data: 2026-12-13. Escopo: somente pesquisa. Nada foi aplicado à árvore
principal, nenhum patch foi feito, o kit de primeiro boot não foi tocado e
nenhum firmware proprietário foi baixado, aberto ou copiado. Do firmware já
extraído pela mantenedora só são citados nome/tamanho já conhecidos:
`N81.mtprops` do aparelho (74.950 B, não incluído), chave `N1F55,1`,
“Constructed Firmware” de 53.196 B.

Legenda usada em todo o documento:

- **FATO** — está no código/documento citado (`arquivo:linha`).
- **INFERÊNCIA** — conclusão razoável a partir de fatos citados; ainda
  precisa de confirmação no n81.
- **CHUTE** — hipótese sem evidência direta no n81; não usar como base de
  código sem medir antes.

Contexto de partida (**FATO**): kernel fork `archeYR/linux` branch
`apple-n90`, Linux 6.17.0-rc1, em `src/linux-apple-n90`; config em
`build/kernel.config` com `CONFIG_INPUT_TOUCHSCREEN=y`
(`build/kernel.config:2214`); DTS n81 em
`build/dts/s5l8930-apple-n81.dts` sem nó de touch, SPI, I2C ou GPIO (só
framebuffer simples, memória e ramoops). O DTSI do SoC
(`src/linux-apple-n90/arch/arm/boot/dts/samsung/s5l8930.dtsi:30-98`) só
descreve `uart0@82500000`, VICs PL192 em `0xBF200000..0xBF230000`,
`timer@BF102000`, clock fixo de 24 MHz e USB. O primeiro boot em RAM ainda
não aconteceu (`docs/build-status.md`, seção “O que falta para o primeiro
boot em RAM”).

## 1. Veredito curto: o que existe e o que falta

| Peça | Estado | Resumo |
|---|---|---|
| Driver touch p/ o controlador do n81 | **Falta** | Nenhum driver da árvore fala o protocolo Apple/Zephyr embarcado desta geração (ver §2). |
| Protocolo provável | **INFERÊNCIA forte, não confirmado** | Família Apple multitouch via **SPI + linha ATN/IRQ + upload de firmware “constructed”** (HBPP nas gerações Z2), não I2C nem HID. Detalhes do n81 (`N1F55,1`) podem diferir do Z2 antigo (ver §3). |
| Controlador SPI do S5L8930 no kernel | **Falta, mas há base reaproveitável** | `spi-apple.c` (Asahi, SoCs modernos) tem o mesmo mapa central de registradores que o OpeniBoot plat-a4 usa no A4; precisa de quirk/adaptação (ver §4.1). `spi-s3c64xx` **não** serve. |
| GPIO/pinctrl/IRQ do S5L8930 no kernel | **Falta** | Sem isso não há CS, reset, power nem ATN. O OpeniBoot plat-a4 documenta base, registradores e codificação dos pinos (ver §4.3). |
| Clocks (PMGR) do S5L8930 no kernel | **Falta** | Só existe clock fixo de 24 MHz no DTSI. Gates de SPI/I2C/GPIO estão no OpeniBoot (ver §4.4). |
| I2C do S5L8930 | **Falta, e provavelmente não é o barramento do touch** | Endereços/gates/IRQs conhecidos via OpeniBoot, mas o IP não é o `i2c-s3c2410` clássico (ver §4.2). Útil p/ outros periféricos, não p/ touch. |
| Firmware/calibr. do touch | **Existe local, proprietário** | `N81.mtprops` já extraído dela. Calibração (`MtCl`/syscfg ou `multi-touch-calibration` do ioreg) ainda **não** consta como extraída — confirmar. Sem upload de firmware o controlador provavelmente fica mudo. |
| DTS (nó touch/SPI/GPIO) | **Falta** | Precisa ser criado depois de confirmar bus/CS/GPIOs; hoje seria chute. |
| Testabilidade no 1º boot | **Só observação passiva** | Sem os drivers acima, o 1º boot RAM serve p/ confirmar shell/USB/framebuffer e, no máximo, ler registradores/GPIO com cuidado (ver §7). Não prometer touch no 1º boot. |

Em uma frase: **touch é um subsistema inteiro a construir** (pinctrl/GPIO +
clock-gate + SPI do A4 + driver de protocolo + firmware/calibr. dela), não
um `CONFIG_*=y` que faltou ligar.

## 2. Auditoria dos drivers touch existentes na árvore

### 2.1 `apple_z2` — o nome engana; é Touch Bar de MacBook, não serve direto

- **FATO**: `src/linux-apple-n90/drivers/input/touchscreen/apple_z2.c:3-5`
  é da Asahi Linux; os únicos compatibles são `apple,j293-touchbar` e
  `apple,j493-touchbar` (`apple_z2.c:447-449`), ou seja, Touch Bar de
  MacBooks Apple Silicon. Kconfig exige `SPI && (ARCH_APPLE ||
  COMPILE_TEST)` (`drivers/input/touchscreen/Kconfig:106-112`) — o nosso
  config é `ARCH_S5L8930`, nem compila sem mexer, e não está ligado.
- **FATO**: o protocolo dele é outro: comando de leitura `0xEB`
  (`apple_z2.c:17`), firmware com magic `0x5746325A` (“ZF2W”)
  (`apple_z2.c:19`), upload via blobs HBPP `0x3001` (`apple_z2.c:18,218-316`),
  reset GPIO + IRQ + `firmware-name` obrigatórios (`apple_z2.c:371-383`),
  frame com nº de dedos no offset 16 e dedos no offset 24
  (`apple_z2.c:14-15`), estados 3=início/4=movimento (`apple_z2.c:16`).
- **INFERÊNCIA**: serve como **referência de estrutura** (driver SPI +
  `request_firmware` + `input_mt_*` + threaded IRQ) e mostra que a Apple
  manteve ideias HBPP/Z2 por gerações, mas o formato de frame, o magic de
  firmware e os comandos **não** podem ser assumidos para o `N1F55,1` do
  n81. Ligar esse driver no n81 sem prova seria chute.

### 2.2 `appletouch` e `bcm5974` — trackpads USB de Mac, não servem

- **FATO**: `drivers/input/mouse/appletouch.c:3` é “Apple USB Touchpad
  (post-February 2005 PowerBooks and MacBooks)”, baseado em
  `linux/usb/input.h` e URBs (`appletouch.c:18,35`). Desligado no config
  (`build/kernel.config:2173`).
- **FATO**: `drivers/input/mouse/bcm5974.c:3` é “Apple USB BCM5974
  (Macbook Air and Penryn Macbook Pro) multitouch driver”, com IDs USB
  Apple `0x05ac` e modelos Wellspring (`bcm5974.c:23-70`). Também desligado.
- **FATO/INFERÊNCIA**: o controlador do n81 não é um dispositivo USB nem
  HID; é um chip embarcado atrás de SPI (ver §3). Esses drivers só valem
  como exemplo de decodificação de dedos p/ `input_mt`, nada mais.

### 2.3 `zforce` — Neonode infravermelho I2C, não é “Zephyr”

- **FATO**: `drivers/input/touchscreen/zforce_ts.c` é o driver Neonode
  zForce (Kconfig: “Neonode zForce infrared touchscreens”, depende de I2C),
  probe I2C (`zforce_ts.c:681`), frames começando com `0xEE`
  (`zforce_ts.c:29`), comandos próprios (`zforce_ts.c:40-47`). Desligado
  no config (`# CONFIG_TOUCHSCREEN_ZFORCE is not set`).
- **FATO**: apesar do nome parecido, não tem relação com o “Zephyr2” da
  Apple. Não serve.

### 2.4 `hid-multitouch` e HID em geral — sem HID, sem uso

- **FATO**: `drivers/hid/hid-multitouch.c:3` é o driver genérico p/
  painéis **HID** multitouch; está desligado
  (`build/kernel.config:4509`). `CONFIG_HID_APPLE=y` e `CONFIG_I2C_HID=y`
  estão ligados, mas `CONFIG_I2C_HID_OF` não — e, mais importante, não há
  evidência de que o controlador do n81 exponha HID (descritor, reports)
  em barramento algum.
- **INFERÊNCIA**: se um dia o protocolo cru for decodificado, reportar via
  `input_mt_*` direto (como `apple_z2` e o `zephyr2` do n72 fazem) é mais
  simples que inventar uma camada HID. `hid-multitouch` não entra.

### 2.5 Genéricos SPI/I2C de touchscreen — nenhum fala Apple/Zephyr

- **FATO**: a árvore tem os genéricos de sempre (ex.: `ads7846.c` SPI
  resistivo TI, compatibles `ti,ads7846` etc. em `ads7846.c:1134-1138`;
  `atmel_mxt_ts.c` I2C, `atmel,maxtouch` em `atmel_mxt_ts.c:3411-3416`;
  `mms114.c` I2C Melfas, `melfas,mms114` em `mms114.c:688`). No config
  atual só `CONFIG_TOUCHSCREEN_MMS114=y` (`build/kernel.config:2253`) e
  `CONFIG_TOUCHSCREEN_ATMEL_MXT=m` estão ligados — resíduo do defconfig do
  fork, sem nó no DTS, portanto inertes no n81.
- **FATO/INFERÊNCIA**: todos falam o protocolo do respectivo fabricante
  (registradores/comandos próprios). Nenhum faz upload de firmware
  “constructed”, handshake ATN/HBPP ou parse de frame Apple. Não servem
  além de referência de `input_mt`/touchscreen-properties.

### 2.6 O que a árvore **não** tem (busca direta)

- **FATO**: busca por `zephyr|AppleMultitouch|s5l.*spi|s5l.*i2c|s5l.*gpio|
  s5l.*pinctrl` em `drivers/`, `arch/arm/` e `include/` do fork não achou
  driver algum do S5L8930 p/ SPI/I2C/GPIO/pinctrl/touch — só ocorrências
  irrelevantes (ACPI Zephyr RTOS, Bluetooth etc.). O suporte S5L8930 do
  fork é: mach mínimo (`arch/arm/mach-s5l8930/mach-s5l8930.c:24-31`, só
  compat + restart), timer (`drivers/clocksource/s5l8930.c`), UART, USB e
  framebuffer simples. Touch no iPhone 4 (n90, mesmo SoC) consta como
  “Broken” na página do port (ver fontes web, §8) — coerente com a
  ausência de driver.

## 3. Protocolo provável do controlador do n81 e incertezas

### 3.1 O que as gerações anteriores faziam (FATO, código local)

O OpeniBoot local tem driver multitouch **só** para a plataforma antiga
S5L8900, não para o A4:

- **FATO**: `src/openiBoot/plat-s5l8900/multitouch-z2.c` (1.106 linhas) e
  `multitouch-z1.c` (791 linhas) existem; `src/openiBoot/plat-a4/SConscript`
  lista as fontes do A4 (`a4.c, aes.c, buttons.c, chipid.c, clock.c,
  event.c, gpio.c, i2c.c, interrupt.c, mipi_dsim.c, clcd.c, miu.c, mmu.c,
  pmu.c, power.c, spi.c, timer.c, uart.c, cdma.c, usbphy.c, h2fmi.c,
  sdio.c`) — **sem nenhum arquivo de multitouch**. O alvo iPod touch 4
  (`plat-a4/iPodTouch4G.SConscript:8-17`) só adiciona `audiohw-null.c` e
  `accel.c`. Ou seja: **o OpeniBoot do n81 não sabe falar com o touch**;
  ele só fornece SPI/I2C/GPIO/clock genéricos do A4.
- **FATO**: a interface comum está em `src/openiBoot/includes/multitouch.h:32-78`:
  `multitouch_setup(constructedFirmware, len)` (exceto iPhone 2G, que usa
  ASpeed+main), `multitouch_on()`, `multitouch_run()`, e as structs
  `MTFrameHeader` (type, frameNum, headerLen, timestamp, isImage,
  numFingers, fingerDataLen…) e `FingerData` (id, event, x, y, velX, velY,
  raios, ângulo, contactDensity…).
- **FATO**: no Z2 antigo o transporte é **SPI** com CS por GPIO e linha de
  atenção (ATN) por interrupção GPIO:
  `plat-s5l8900/includes/hardware/multitouch.h:10-19` define (fora do
  iPhone 2G) `MT_GPIO_POWER 0x701`, `MT_ATN_INTERRUPT 0x9b`, `MT_SPI 2`
  (iPhone 3G: SPI1), `MT_SPI_CS GPIO_SPI2_CS0`. Velocidades: normal
  83 kHz, rápida 4,5 MHz p/ upload (`multitouch-z2.c:47-48`); modo SPI via
  `spi_set_baud(MT_SPI, speed, SPIWordSize8, 1, 1, 1)` — master, CPOL=1,
  CPHA=1 (`multitouch-z2.c:1040-1058`, funções `mt_spi_tx/txrx`), CS
  abaixado manualmente por GPIO ao redor de cada transferência.
- **FATO**: sequência de boot Z2 (`multitouch-z2.c:812-1038`,
  `multitouch_setup`): registra IRQ ATN, liga power (GPIO 0→1 com delays,
  `multitouch-z2.c:61-72`), pulsa outro GPIO (`0x606`, reset?) até 4×,
  envia o **Constructed Firmware inteiro** numa transferência SPI rápida e
  espera ACK HBPP `0x4BC1` (`multitouch-z2.c:172-189`), carrega calibração
  de proximidade (`PxCl` do syscfg) e calibração multitouch (`MtCl`) em
  pacotes `0x18E1` p/ endereços `0x400180`/`0x400200`
  (`multitouch-z2.c:191-277`), calibra (lê versão Zephyr2 em `0x10008FFC`,
  espera `0x5A020028`; comando `0x1F01`; `multitouch-z2.c:335-391`), envia
  EXECUTE `0x1D53` (`multitouch-z2.c:393-418`), depois negocia interface
  com pacotes de 16 B `0xE2` (versão/tamanho máx.), `0xE3`/`0xE6`/`0xE7`
  (reports: family ID `0xD1`, sensor info `0xD3`, região `0xD0`/`0xA1`,
  dimensões `0xD9` — `multitouch.h:22-26` da plat-s5l8900), e lê frames com
  NOP `0xEA`/`0xEB` alternado conforme BCD (`multitouch-z2.c:665-810`).
  Checksums são somas simples de bytes, com endianness “middle-endian” no
  bootloader e little-endian depois do firmware principal
  (`multitouch-z2.c:124-170,439-442`).
- **FATO**: frame de toque Z2: header tipo `0x43`/`0x44`, dedos após
  `headerLen`, cada dedo `fingerDataLen` bytes (`multitouch-z2.c:630-663`).

### 3.2 O que o n72 (iPod touch 2) confirma — e o que não transfere

- **FATO**: o `src/n72-linux` local é só documentação + installer; o kernel
  do n72 é outro repo (não está na árvore). A doc local diz: touch
  “Zephyr2 SPI multitouch (`zephyr2` over `spi-s5l8720`)”, exigindo
  `apple/z2-n72.bin` + `apple/z2-n72-cal.bin`
  (`src/n72-linux/README.md`, tabela de hardware), conectado em
  “SPI4 (`spi@3e100000`, `apple,s5l8720-spi`; CS GPIO 87, reset GPIO 86,
  IRQ `0x6d`)”, firmware extraído de `iPod.mtprops` chave `Z2F53,1` e
  calibração da propriedade `multi-touch-calibration`
  (`src/n72-linux/docs/hardware/display-and-touch.md:12-18`). O installer
  extrai exatamente `Constructed Firmware` do mtprops e a calibração via
  `ioreg -rn AppleMultitouchSPI`
  (`src/n72-linux/installer/n72_installer/extract.py:359-363,509-535`).
- **INFERÊNCIA**: isso reforça o padrão da família — **SPI + CS/reset/IRQ
  GPIO + Constructed Firmware do mtprops + calibração separada** — e o nome
  da personalidade no iOS, `AppleMultitouchSPI`. Os números do n72
  (SPI@`0x3e100000`, GPIO 86/87, IRQ `0x6d`, chave `Z2F53,1`) são do
  S5L8720 e **não** valem para o n81; a própria chave do n81 é outra
  (`N1F55,1`, não `Z2F53,1`).

### 3.3 E o n81 especificamente?

- **FATO**: só temos, do aparelho dela, o `N81.mtprops` com chave
  `N1F55,1` e Constructed Firmware de 53.196 B. Não há no projeto device
  tree do iOS do n81, dump de `ioreg`, nem log de boot ainda.
- **INFERÊNCIA (forte)**: o controlador é da mesma família Apple
  multitouch embarcada, ligado por **SPI** (não I2C, não HID), com linha
  ATN/IRQ, GPIO(s) de power/reset, CS por GPIO ou pelo controlador SPI, e
  exige upload do Constructed Firmware + calibração a cada boot (o chip
  não tem armazenamento não-volátil próprio nas gerações conhecidas;
  cf. comentário equivalente no `apple_z2.c:277`). Sem esse upload,
  provavelmente não há frames de toque para ler.
- **INFERÊNCIA (média)**: o prefixo `N1` em `N1F55,1` (contra `Z2F53,1`
  do n72 e `Z2…` das gerações S5L8900) sugere uma **geração N1** do
  controlador, posterior ao Zephyr2. A busca web achou referência
  explícita a não confundir “Zephyr2/Z2F52” com “a later N1 protocol
  identity” em emulação de iPhone antigo (ver §8) — ou seja, o protocolo
  pode ter mudado em comandos, endereços de calibração, formato de frame
  ou handshake. Tratar o `multitouch-z2.c` como **mapa da família**, não
  como especificação do n81.
- **CHUTE (não assumir)**: qual SPI do A4 (0–4) é o do touch, qual GPIO é
  CS/power/reset/ATN, velocidades/modo SPI exatos, endereços de
  calibração, valores de ACK, layout do frame e escala de coordenadas
  p/ 640×960. Tudo isso precisa vir do device tree/ioreg do iOS dela
  (fase 0, via SSH no aparelho jailbroken) e/ou de medição no boot RAM.
  Copiar os valores do S5L8900 (`MT_SPI 2`, power `0x701`, ATN `0x9b`,
  reset `0x606`) para o n81 seria chute — inclusive porque a codificação
  de GPIO e os endereços mudaram no A4 (ver §4.3).
- **INFERÊNCIA**: também pode existir um clock de referência p/ o
  controlador (nas gerações Z2 a calibração exige referência de 32 kHz
  estável — patente citada em §8; no A5 há relato de clock via PWM p/ o
  digitizer). No n81 isso é **a confirmar**; não consta no OpeniBoot
  plat-a4 nenhum tratamento de clock de touch.

## 4. Barramentos e SoC: endereços, IRQs, gates (OpeniBoot plat-a4)

Tudo nesta seção é **FATO** do código local do OpeniBoot, salvo indicação
contrária. Atenção: alguns headers plat-a4 parecem herdados/copiados e
**divergem** dos `.c` — onde divergem, o `.c` é a referência melhor, e a
divergência está marcada.

### 4.1 SPI do A4 — 5 controladores; `spi-apple` é a base certa, `spi-s3c64xx` não

- **FATO**: bases/IRQ/gate (`plat-a4/includes/hardware/spi.h:4-21` e tabela
  em `plat-a4/spi.c:52-58`):

  | Bus | Base | IRQ (VIC) | Clock-gate |
  |---|---|---|---|
  | SPI0 | `0x82000000` | `0x1D` | `0x2B` |
  | SPI1 | `0x82100000` | `0x1E` | `0x2C` |
  | SPI2 | `0x82200000` | `0x1F` | `0x2D` |
  | SPI3 | `0x82300000` | `0x20` | `0x2E` |
  | SPI4 | `0x82400000` | `0x21` | `0x2F` |

- **FATO**: registradores (offsets a partir da base, `plat-a4/spi.c:14-31,52-58`):
  `control 0x00`, `config 0x04`, `status 0x08`, `pin 0x0C`, `txData 0x10`,
  `rxData 0x20`, `clkDiv 0x30`, `rxCount 0x34`, `reg20 0x38`…`txCount 0x4C`.
  Bits usados: CPHA=bit1, CPOL=bit2, word-size shift 15, clock-source
  bit14 (`hardware/spi.h:24-35`); master/ENSCK = `0x18`, modo IRQ = `0x20`
  (DMA seria `0x40`), IE RX-complete/TX-RX-thresh = `0x180`, IE
  TX-complete = bit21 (`plat-a4/spi.c:95-112,196-260`); `pin=2` (CS) em
  `spi_set_baud` (`plat-a4/spi.c:110`); FIFO TX máx. `0x1F` palavras,
  níveis no `status` (TX bits 6.., RX bits 11.. — `hardware/spi.h:37-40`).
  Divisor = `freq_fonte / baud` (`plat-a4/spi.c:98-101`), fonte NCLK
  (fixed) p/ todos (`plat-a4/spi.c:371-375`).
- **FATO**: `spi_setup()` liga o gate e instala IRQ só p/ os buses em que
  `(0x7 >> i) & 1` — ou seja **SPI0, SPI1 e SPI2**, apesar do comentário
  “Only enable SPIs 1-3” (`plat-a4/spi.c:359-382`). **INFERÊNCIA**: o
  touch (e demais periféricos SPI que o OpeniBoot esperava) está entre
  SPI0–SPI2, mas isso não diz qual; SPI3/SPI4 podem simplesmente não ter
  sido necessários p/ boot.
- **FATO**: o `spi-apple.c` da árvore (Asahi) usa **os mesmos offsets
  centrais**: CTRL `0x000`, CFG `0x004` (CPHA bit1, CPOL bit2, MODE
  bits5-6 com IRQ=1 ⇒ `0x20`, IE bits 7/8/21, word-size bits15-16), STATUS
  `0x008`, PIN `0x00C` (CS bit1), TXDATA `0x010`, RXDATA `0x020`, CLKDIV
  `0x030`, RXCNT `0x034`, TXCNT `0x04C`
  (`drivers/spi/spi-apple.c:20-60`). As diferenças são os registradores
  novos que ele usa p/ FIFO/IRQ/delays: FIFOSTAT `0x10C`, IE/IF_XFER
  `0x130/0x134`, IE/IF_FIFO `0x138/0x13C`, SHIFTCFG `0x150`, PINCFG
  `0x154`, DELAY `0x160/0x168` (`spi-apple.c:62-104`), além de exigir
  `clk` do framework e compatible `apple,spi` (`spi-apple.c:464-514`).
- **INFERÊNCIA (forte)**: é o **mesmo IP de SPI da Apple** em gerações
  diferentes. O caminho certo é adaptar o `spi-apple` com um quirk
  “S5L8930”: sem FIFOSTAT/IE_XFER/SHIFTCFG/PINCFG/DELAY (ou provar que
  existem no A4 lendo-os), usando STATUS+config IE como o OpeniBoot faz,
  clock via gate do PMGR (ou clock fixo até existir driver de clock), CS
  pelo registrador PIN e/ou GPIO conforme o board exigir. Não está ligado
  no config (`CONFIG_SPI_APPLE` ausente) e o Kconfig dele é de SoC moderno
  — conferir dependência antes de prometer compilação em ARM32.
- **FATO**: `spi-s3c64xx` (ligado: `build/kernel.config:2530`) tem mapa
  totalmente diferente (CH_CFG `0x00`, CLK_CFG `0x04`, MODE_CFG `0x08`,
  CS_REG `0x0C`, INT_EN `0x10`, STATUS `0x14`, TX `0x18`, RX `0x1C`,
  PACKET_CNT `0x20` — `drivers/spi/spi-s3c64xx.c:29-40`) e compatibles
  Samsung (`spi-s3c64xx.c:1642-1670`). **Não serve** p/ o SPI do A4, apesar
  de o SoC ser “Samsung S5L”. Idem `spi-pl022` (ARM PrimeCell, outro IP).
- **FATO**: `CONFIG_SPI_GPIO=y` e `CONFIG_SPI_BITBANG=y` estão ligados
  (`build/kernel.config:2524`), mas sem driver GPIO do A4 eles não têm
  pinos p/ bit-bang. `CONFIG_SPI_SPIDEV` está **desligado**
  (`build/kernel.config:2545`) — p/ teste cru em userspace seria preciso
  ligá-lo num kernel de teste (ver §7), nunca no kit atual sem decisão.

### 4.2 I2C do A4 — existe, mas não é o touch (e não é s3c2410)

- **FATO**: bases `I2C0 0x83200000`, `I2C1 0x83300000`, `I2C2 0x83400000`
  (`plat-a4/includes/hardware/i2c.h:4-6`). A tabela real de init
  (`plat-a4/i2c.c:11-15`, struct em `includes/i2c.h:48-71`) é:

  | Bus | SCL GPIO | SDA GPIO | IRQ | Gate | Registradores |
  |---|---|---|---|---|---|
  | I2C0 | `0x904` | `0x903` | `0x13` | `0x39` | base+`0x00,0x08,0x0C,0x10,0x14,0x18,0x20,0x24` |
  | I2C1 | `0x905` | `0x906` | `0x14` | `0x3A` | idem |
  | I2C2 | `0xA00` | `0x907` | `0x15` | `0x3B` | idem |

  Init escreve `0x30` em base+8 e `0x37` em base+0xC, faz bit-bang de
  stop nos GPIOs e instala IRQ (`plat-a4/i2c.c:29-52`). Transferência é
  por registradores de endereço/contagem/FIFO (base+0, +0x10, +0x18,
  +0x20, +0x24 — `plat-a4/i2c.c:100-131`), bem diferente do I2C clássico
  Samsung.
- **FATO (divergência)**: o header `hardware/i2c.h:36-43` traz valores
  **diferentes e provavelmente obsoletos** (`I2C0_SCL_GPIO 0xB02`,
  `I2C0_CLOCKGATE 0x24` etc.) e constantes tipo S3C (`IICCON_INIT 0x3F00`,
  ACKGEN bit7…) que o `i2c.c` do A4 nem usa. Não confiar no header sem
  conferir no hardware.
- **FATO**: `i2c-s3c2410` (ligado: `build/kernel.config:2481`) espera
  IICCON `0x00`/IICSTAT `0x04`/IICADD `0x08`/IICDS `0x0C`
  (`drivers/i2c/busses/i2c-s3c2410.c:38-42`) — não casa com o IP do A4
  acima. `i2c-exynos5` (HSI2C) também é outro IP. **Nenhum serve direto.**
- **INFERÊNCIA**: I2C no n81 deve servir p/ PMU/áudio/sensores etc., não
  p/ o touch. Não gastar o primeiro esforço de touch em I2C; se o
  device tree do iOS disser o contrário, revisa-se.

### 4.3 GPIO/pinctrl/IRQ do A4 — base e codificação conhecidas, pinos do touch não

- **FATO**: base GPIO `0xBFA00000`, IRQ agregada `0x74` (116) no VIC,
  276 GPIOs, registradores de interrupção em offsets `0x80/0xA0/0xC0/0xE0`
  (legado) e bloco GPIOIC em `0x800` (disable), `0x840` (enable),
  `0x880` (status), `0xC00` (resumo) (`plat-a4/includes/hardware/gpio.h:4-25`,
  `plat-a4/gpio.c:14,118-160`).
- **FATO**: codificação de pino nas APIs de saída/entrada é
  `pinport = (port << 8) | pin`, pin 0–7, índice linear `8*port + pin`,
  registrador do pino em `GPIO + 4*índice` (`plat-a4/gpio.c:231-337`).
  Modos de `gpio_custom_io`: 0=entrada (`0x210`), 1=saída (`0x212`),
  2=saída 0, 3=saída 1, 4=reset (tabela `gpio_reset_table`, que difere
  p/ iPod touch 4 — `plat-a4/gpio.c:28-78`), 5/6/7=funções alternativas
  (`0x230/0x250/0x270` sem bit `0x10`). Pull up/down nos bits 7-8
  (`plat-a4/gpio.c:248-262`). Porta `0x16` é especial (SPI, não
  implementado — `plat-a4/gpio.c:238-240,286-288`).
- **FATO (armadilha)**: `gpio_register_interrupt()` trata o argumento como
  **índice linear**, não `pinport` (`plat-a4/gpio.c:161-190`: registrador
  `GPIO+4*interrupt`, bloco `interrupt>>5`). É assim que o Z2 antigo
  registra ATN `0x9b` (=155 linear). Misturar as duas codificações é erro
  fácil; o driver novo deve usar **uma** numeração (a linear, como o
  Linux espera) e converter na borda.
- **FATO**: trigger de IRQ GPIO: modos `0x4/0x6/0x8/0xA/0xC` nos bits 1-3
  do registrador do pino + bit `0x200` (`plat-a4/gpio.c:161-190`); handler
  lê resumo em `GPIO+0xC00`, status por bloco em `+0x880`, limpa escrevendo
  o bit (`plat-a4/gpio.c:124-160`). **INFERÊNCIA**: o bloco
  `0x800/0x840/0x880` é disable/enable/status — a busca web achou relato
  equivalente p/ A5 (`AppleS5L8930XGPIOIC`, §8), coerente com o código.
- **FATO**: na árvore do kernel não há pinctrl/GPIO do S5L8930:
  `pinctrl-apple-gpio.c` é o pinctrl moderno (`apple,pinctrl`,
  `drivers/pinctrl/pinctrl-apple-gpio.c:518`, depende de `ARCH_APPLE`);
  `CONFIG_PINCTRL_SAMSUNG/EXYNOS=y` (`build/kernel.config:2603`) são p/
  Exynos/S3C, outro IP. `CONFIG_GPIO_CDEV=y` (`build/kernel.config:2611`)
  e `CONFIG_KEYBOARD_GPIO=y` existem, mas sem GPIO chip do A4 não há pino
  algum p/ expor.
- **CHUTE (a confirmar)**: GPIOs de CS, power, reset e ATN do touch no
  n81, função alternativa dos pinos SPI (qual modo 5/6/7, ou se o
  OpeniBoot/iBoot já deixa os pinos muxados e o Linux herda isso no boot
  RAM), polaridade do ATN e do reset, e se power é GPIO direto ou via PMU.

### 4.4 Clocks/PMGR e VIC

- **FATO**: PMGR0 em `0xBF100000`; gates em `PMGR0+0x1010 + 4*gate`,
  ligar = OR `0xF` e esperar eco nos bits 4-7; gate máx. `0x3F`
  (`plat-a4/includes/hardware/clock.h:15,52-53`, `plat-a4/clock.c:141-155`).
  Gates relevantes: SPI0–4 = `0x2B..0x2F`, I2C0–2 = `0x39,0x3A,0x3B`
  (tabela do `i2c.c`, não o header). O header de GPIO diz
  `GPIO_CLOCKGATE 0x2C` (`hardware/gpio.h:37`), que **colide** com o gate
  do SPI1 — **FATO** da colisão, **INFERÊNCIA** de que é resíduo de outra
  plataforma; não usar sem medir. `clock_reset()` desliga quase todos os
  gates (default `0x80000080300002`) e o setup religa os necessários
  (`plat-a4/clock.c:222-228`; ordem em `plat-a4/a4.c:38-50`: gpio, i2c,
  spi). **INFERÊNCIA**: no boot via OpeniBoot, o Linux herda gates/pinos
  no estado que o OpeniBoot deixar; um driver que assuma “tudo desligado”
  ou “tudo ligado” sem ler o estado inicial vai falhar de forma confusa.
- **FATO**: VICs PL192 em `0xBF200000/0xBF210000/0xBF220000/0xBF230000`
  (`plat-a4/includes/hardware/interrupt.h:12-15`), já descritos no DTSI do
  fork como `arm,pl192-vic`. IRQs citadas (SPI `0x1D..0x21`, I2C
  `0x13..0x15`, GPIO `0x74`) são números globais nesse esquema de 4 VICs
  de 32 linhas; **a confirmar** como o DTS deve expressá-las
  (`interrupt-parent` + índice local vs. global) comparando com
  uart0/timer/USB que já funcionam no fork.

## 5. GPIOs/buses a confirmar (lista de perguntas p/ fase 0 / boot RAM)

Sem responder isto, qualquer nó DTS de touch é chute:

1. **Bus**: qual SPI (0–4) liga no controlador? CS é GPIO (qual?) ou o
   CS do registrador PIN do controlador SPI? Há outros dispositivos no
   mesmo bus?
2. **Pinos**: GPIO linear de ATN/IRQ, reset e power (e polaridades,
   tempos de pulso). Power é GPIO, PMU ou sempre ligado?
3. **Mux**: função alternativa dos pinos SCK/MOSI/MISO/CS e dos GPIOs
   acima; o estado herdado do iBoot/OpeniBoot já está correto?
4. **Clock**: gate do SPI escolhido, frequência-fonte real do divisor
   (NCLK/fixed = quanto em Hz no n81?), e se o controlador precisa de
   clock de referência (32 kHz/PWM) p/ calibrar.
5. **Protocolo N1**: comandos/ACKs de boot, endereço/formato de
   calibração, se prox-cal existe no n81, formato do frame e escala de
   coordenadas, nº máx. de dedos, BCD/versão que muda o NOP.
6. **Calibração**: extrair a dela (`MtCl` do syscfg e/ou
   `multi-touch-calibration` do `ioreg -rn AppleMultitouchSPI`, como o
   installer do n72 faz) e guardar como firmware privado local, igual ao
   mtprops. Confirmar também family/sensor-info via ioreg, se houver.
7. **Fonte primária**: device tree do iOS do n81 (nó do multitouch: bus,
   GPIOs, interrupts, clocks) — é a resposta mais barata p/ 1–4, via SSH
   no aparelho jailbroken dela, sem abrir o blob do mtprops.

## 6. Esqueleto de driver proposto (pseudocódigo/TODOs)

Ordem de construção sugerida (**INFERÊNCIA** de engenharia, não fato):
(1) pinctrl/GPIO S5L8930 mínimo; (2) clock-gate PMGR mínimo ou gate
hardcoded com leitura de estado; (3) quirk S5L8930 no `spi-apple`;
(4) driver touch SPI novo (não reaproveitar `apple_z2` além da estrutura);
(5) DTS só então. O skeleton já existente em
`drivers-prep/skeletons/apple-zephyr-touch/` (probe retorna `-ENODEV` de
propósito) é o ponto de partida honesto; abaixo, o desenho-alvo.

```c
/* apple-n81-touch.c — PROPOSTO, não existe, não testado.
 * compatible proposto: "apple,n81-multitouch" (filho do nó SPI do A4)
 * TODO(binding): documentar em Documentation/devicetree/bindings/input/
 */
struct n81_touch {
    struct spi_device *spi;
    struct input_dev *input;
    struct gpio_desc *atn;      /* TODO: confirmar GPIO/polaridade */
    struct gpio_desc *reset;    /* TODO: confirmar se existe */
    struct gpio_desc *power;    /* TODO: GPIO ou regulator/PMU? */
    /* TODO: clock de referencia 32k/PWM, se o N1 exigir */
    u8 *tx, *rx;                /* buffers HBPP, tamanho a confirmar */
    int cur_nop;                /* 0xEA/0xEB? TODO: vale p/ N1? */
    bool booted;
};

/* Transporte: 8 bits, CPOL/CPHA a confirmar (Z2 antigo: 1/1),
 * velocidade baixa p/ comandos, alta p/ upload (Z2: 83k / 4.5M).
 * CS manual com delays a confirmar. NUNCA chutar e deixar no codigo:
 * valores vem do DT (spi-max-frequency, delays) apos medicao. */
static int n81_xfer(struct n81_touch *t, const u8 *out, u8 *in, size_t len);

static int n81_wait_atn_ack(struct n81_touch *t, u16 expected, int timeout_ms)
{
    /* TODO: esperar IRQ ATN (threaded) com timeout; ler ACK (Z2: 0x1AA1);
     * logar ACK recebido em debug; -ETIMEDOUT se nao vier.
     * Nao fazer busy-wait infinito como o OpeniBoot antigo. */
}

static int n81_boot(struct n81_touch *t)
{
    /* 1. power/reset com tempos a confirmar; logar estado dos GPIOs.
     * 2. request_firmware("apple/n81-touch-fw.bin")  // dela, fora do repo
     *    request_firmware("apple/n81-touch-cal.bin") // idem, a extrair
     *    NUNCA embutir blob no kernel/DTS; firmware-name via DT.
     * 3. upload Constructed Firmware (formato/pacotes a confirmar p/ N1;
     *    Z2 enviava o blob inteiro e esperava ACK 0x4BC1).
     * 4. upload calibracao (enderecos a confirmar; Z2: 0x400180/0x400200).
     * 5. calibrar + EXECUTE (comandos a confirmar; Z2: 0x1F01, 0x1D53).
     * 6. negociar interface/reports (Z2: 0xE2, family 0xD1, sensor 0xD3,
     *    dimensoes 0xD9) e so entao registrar input / habilitar IRQ.
     * Qualquer passo falhando: dev_err com passo+ACK, retorna erro,
     * NAO registra input device "funcionando". */
}

static irqreturn_t n81_irq_thread(int irq, void *data)
{
    /* TODO: ler frame (len + dados, checksums a confirmar);
     * validar type/headerLen/fingerDataLen antes de parsear;
     * p/ cada dedo: input_mt_slot + report_slot_state + X/Y escalados
     * p/ 640x960 (touchscreen_parse_properties) + pressao/raio se houver;
     * input_mt_sync_frame + input_sync. Frame invalido: contar, logar
     * hexdump limitado em debug, descartar — nunca reportar lixo. */
}

static int n81_probe(struct spi_device *spi)
{
    /* TODO: gpios via devm_gpiod_get_optional + erro claro se faltar;
     * input_mt_init_slots(input, MAX_FINGERS_A_CONFIRMAR, INPUT_MT_DIRECT);
     * ABS_MT_POSITION_X 0..639, Y 0..959 (ou escala crua + props do DT);
     * threaded IRQ ATN com IRQF_ONESHOT, desabilitada ate o boot ok;
     * suspend/resume: refazer n81_boot (firmware nao persiste). */
}
```

TODOs bloqueantes, em ordem: confirmar §5 itens 1–4 (bus/pinos/clock) →
GPIO/pinctrl + gate → SPI A4 funcionando com um periférico conhecido ou
loopback/leitura crua → protocolo N1 (§5 item 5) com logs → só então
`input_mt`. Pular etapas e “testar o touch” direto mistura 4 variáveis e
não diagnostica nada.

## 7. Como testar sem prometer funcionamento

### 7.1 No primeiro boot RAM (kernel atual, sem driver novo)

Objetivo é só o que o kit já promete: shell no framebuffer e/ou USB
gadget. Touch **não** é critério de sucesso. Observações passivas úteis,
se houver shell (todas **INFERÊNCIA** de procedimento; fazer só leitura,
um passo de cada vez, e anotar):

- `dmesg`, `/proc/interrupts`, `/sys/bus/spi/devices`,
  `/sys/bus/i2c/devices`, `/sys/class/gpio` — confirmar que, como esperado,
  não há SPI/I2C/GPIO do A4 registrados (valida a auditoria, não é bug).
- Se houver `/dev/mem` e permissão no initramfs de teste: **ler** (nunca
  escrever) os registradores de status dos SPI0–SPI4
  (`0x82000000..0x82400000` + `0x00/0x04/0x08/0x0C`), gates do PMGR
  (`0xBF101010 + 4*gate` p/ gates `0x2B..0x2F,0x39..0x3B`) e resumo GPIO
  (`0xBFA00C00`), p/ registrar o estado herdado do OpeniBoot. Escrita em
  registrador desconhecido pode travar o SoC ou ligar/desligar periférico;
  em RAM o risco é só perder a sessão, mas mesmo assim: primeiro boot é
  p/ provar boot, não p/ experimentar no touch.
- Não tentar upload de firmware, pulso de reset/power ou varredura de
  GPIOs no primeiro boot: sem saber os pinos, isso pode mexer em PMU,
  display ou NAND. Reset duro volta ao iOS; o experimento é reversível,
  mas o diagnóstico seria inútil.

### 7.2 Kernels de teste seguintes (um subsistema por vez, sempre RAM)

1. **GPIO/pinctrl**: nó DTS só do GPIO `0xBFA00000` + IRQ `0x74`;
   sucesso = `gpiochip` aparece, leitura de pinos conhecidos (botões)
   muda ao apertar, IRQ GPIO conta em `/proc/interrupts`. Sem escrever
   em pino desconhecido.
2. **SPI A4**: nó de **um** SPI (o candidato do touch, após §5) com quirk
   no `spi-apple`; sucesso inicial = probe sem travar, registradores
   lidos de volta coerentes. Com `CONFIG_SPI_SPIDEV=y` **só no kernel de
   teste** e um nó `spidev` temporário, fazer leitura crua: enviar
   comandos curtos conhecidos da família (ex.: ACK poll) em velocidade
   baixa, logar TX/RX em hex, com timeout. Resposta `0x00`/`0xFF` em tudo
   = CS/bus/modo errados ou controlador sem power/firmware — não insistir
   aumentando velocidade.
3. **ATN**: com GPIO+SPI de pé, observar se a linha ATN muda ao
   power/reset (se os pinos forem confirmados) e se a IRQ dispara uma vez
   por evento, sem tempestade. Logar contagem e timestamps.
4. **Boot do controlador**: upload do firmware dela via
   `request_firmware` a partir do initramfs (blob fora do repo), um passo
   por vez, logando cada ACK esperado vs. recebido. Só avançar quando o
   ACK bater; divergência aqui é informação sobre o protocolo N1, não
   motivo p/ tentar comandos aleatórios.
5. **Frames**: com interface negociada, logar frames crus ao tocar (hex,
   tamanho, checksum ok/nok) **antes** de ligar `input_mt`. Só depois
   mapear coordenadas e testar com `evtest`/`libinput` em 640×960.
6. Em todas as etapas: kernel/initramfs de teste separados do kit,
   `SHA256SUMS` próprios, e critério de parada definido antes (timeout,
   IRQ storm, aquecimento, travamento repetido no mesmo passo).

O que **não** prometer: prazo, que o protocolo Z2 antigo funcione no N1,
que o `spi-apple` funcione sem quirk, ou touch utilizável na interface
antes das etapas 1–5 passarem em RAM repetidas vezes.

## 8. Fontes

Locais (código lido como texto; nada executado a partir delas nesta
auditoria além de leitura/busca):

- `docs/build-status.md` — estado do kit e do primeiro boot.
- `build/kernel.config`, `build/dts/s5l8930-apple-n81.dts`,
  `src/linux-apple-n90/arch/arm/boot/dts/samsung/s5l8930.dtsi`.
- `src/linux-apple-n90/drivers/input/touchscreen/apple_z2.c`,
  `.../zforce_ts.c`, `drivers/input/mouse/appletouch.c`,
  `drivers/input/mouse/bcm5974.c`, `drivers/hid/hid-multitouch.c`,
  `drivers/spi/spi-apple.c`, `drivers/spi/spi-s3c64xx.c`,
  `drivers/i2c/busses/i2c-s3c2410.c`, `drivers/pinctrl/pinctrl-apple-gpio.c`.
- `src/openiBoot/plat-a4/` (`spi.c`, `i2c.c`, `gpio.c`, `clock.c`, `a4.c`,
  `SConscript`, `iPodTouch4G.SConscript`, `includes/hardware/*.h`),
  `src/openiBoot/includes/multitouch.h`,
  `src/openiBoot/plat-s5l8900/multitouch-z1.c`, `multitouch-z2.c`,
  `plat-s5l8900/includes/hardware/multitouch.h` e `spi.h`.
- `src/n72-linux/README.md`, `docs/hardware/display-and-touch.md`,
  `installer/n72_installer/extract.py`.
- `drivers-prep/skeletons/apple-zephyr-touch/apple-zephyr-touch.c` e
  `drivers-prep/dts/n81-drivers-fragment.dtsi` (preparação existente;
  compatíveis propostos, nós desabilitados).

Web (busca pública, sem baixar blobs; usar como pista, não como prova
p/ o n81):

- Emulação de iPod touch 1G em QEMU — multitouch via SPI, device tree do
  iOS como fonte de ligações: https://devos50.github.io/blog/2022/ipod-touch-qemu/
- Driver Zephyr2 do iDroid (iPhone 3G) e a afirmação de mesma solução do
  iPod touch 1G ao iPad da época:
  http://www.redmondpie.com/android-on-iphone-3g-update-multitouch-video-9140715/
- Patente Apple US8510481B2 — HBPP/Zephyr2, ATN/ATN_ACK, calibração com
  referência de 32 kHz: https://patents.google.com/patent/US8510481B2/en
- Página do port iPhone 4 (apple-n90) — touchscreen “Broken”, boot via
  OpeniBoot/DFU: https://moritz.ddns.berlin/kiwix/content/wiki.nura.eco_en_all_maxi_2026-10/Apple_iPhone_4_(apple-n90)
- Série `spi-apple` da Asahi (contexto do driver moderno):
  https://lwn.net/Articles/878526/
- Relatos de port A5 (S5L8942X) com `apple-z2`, HBPP, GPIOIC
  `0x800/0x840/0x880` e clock do digitizer — geração diferente, só
  analogia: https://deepwiki.com/rzxvx/Project-Cascadia/4.3-touchscreen-(z2)-and-input
  e https://deepwiki.com/rzxvx/Project-Cascadia/4.2-bus-and-pin-drivers-(spi-i2c-gpio-pmgr-phy)
- Nota de emulação distinguindo Zephyr2/Z2F52 de identidade de protocolo
  N1 posterior: https://github.com/lakr233/qemu-ios-4/blob/HEAD/AGENTS.md
