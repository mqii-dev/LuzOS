# Display — auditoria para Linux no iPod touch 4 (n81ap / iPod4,1, A4/S5L8930)

Data: 2026-12-13. Escopo: somente leitura de código local. Nada foi aplicado,
compilado ou testado no aparelho; `build/boot-kit`, zImage e initramfs não
foram tocados. Fontes locais: kernel `src/linux-apple-n90` (fork
archeYR/linux, branch `apple-n90`, Linux 6.17.0-rc1), OpeniBoot
`src/openiBoot/plat-a4`, referência `src/n72-linux` (só documentação local),
`build/kernel.config`, `build/dts/s5l8930-apple-n81.dts`,
`docs/build-status.md`.

Legenda: **FATO** = está no código citado. **INFERÊNCIA** = conclusão minha a
partir do código. **CHUTE** = valor/hipótese sem confirmação no aparelho.

## Resumo executivo

1. **FATO:** não existe driver de display nativo para S5L8930/n90/n81 na
   árvore do kernel. O único caminho de tela no primeiro boot é o
   `simple-framebuffer` do DTS consumido pelo `simpledrm`
   (`CONFIG_DRM_SIMPLEDRM=y`), que só escreve numa região de RAM e depende de
   o bootloader já ter inicializado CLCD + MIPI DSI + painel + backlight e de
   essa região ser exatamente a que o hardware está fazendo scanout.
2. **FATO (achado principal):** no OpeniBoot plat-a4, o framebuffer de
   scanout **não** é um endereço fixo: é um `memalign` no heap
   (`plat-a4/clcd.c:721`), e é esse ponteiro que vai para o registrador de
   scanout `DISPLAY_PIPE+0x4044` (`clcd.c:724`). A macro
   `CLCD_FRAMEBUFFER 0x4F700000` existe (`plat-a4/includes/hardware/clcd.h:17`)
   mas não é usada em nenhum outro lugar do plat-a4 (busca só encontra a
   definição).
3. **INFERÊNCIA (maior risco do primeiro boot):** portanto o
   `simple-framebuffer@0xf700000` do DTS n81 (chute herdado do n90) tem
   chance real de **não** coincidir com o buffer que o OpeniBoot deixou em
   scanout. Nesse caso o kernel pode subir normalmente (USB gadget
   respondendo) e a tela ficar congelada na imagem do OpeniBoot, preta ou
   com lixo — sem que isso signifique que o kernel travou.
4. **FATO:** a favor do simplefb: o `boot_linux` do OpeniBoot não desliga o
   display. `platform_shutdown()` só desliga caches/MMU
   (`plat-a4/a4.c:66-72`), não há `MODULE_EXIT` registrado no plat-a4 e
   `lcd_shutdown()`/`pinot_quiesce()` não são chamados no caminho de boot
   (`src/openiBoot/actions.c:456-503`, `boot_linux`). **INFERÊNCIA:** painel,
   DSI, CLCD, display pipe e backlight tendem a permanecer ligados após o
   salto para o kernel — falta só o endereço certo do buffer.
5. **FATO:** os timings do n81 no OpeniBoot são idênticos aos do n90 e fecham
   em 60,0 Hz exatos (detalhes na tabela). Isso sustenta reaproveitar
   640x960, mas não prova nada sobre o endereço do framebuffer.

## O que existe / o que falta no kernel

### Existe

| Peça | Estado | Fonte |
|---|---|---|
| `simple-framebuffer` 640x960 `x8r8g8b8`, stride 2560, em `0x0f700000`, + `reserved-memory/fbmem` `no-map` no mesmo endereço | **FATO**, presente no DTS n81 (e idêntico no n90, exceto memória) | `build/dts/s5l8930-apple-n81.dts`; `src/linux-apple-n90/arch/arm/boot/dts/samsung/s5l8930-apple-n90.dts` |
| `simpledrm` | **FATO** `CONFIG_DRM_SIMPLEDRM=y`, `CONFIG_DRM_SYSFB_HELPER=y`; casa com `compatible = "simple-framebuffer"` | `build/kernel.config`; `drivers/gpu/drm/sysfb/simpledrm.c:871` |
| Console em framebuffer | **FATO** `CONFIG_FRAMEBUFFER_CONSOLE=y`, `CONFIG_DRM_FBDEV_EMULATION=y`, cliente DRM padrão fbdev | `build/kernel.config` |
| Infra MIPI DSI genérica | **FATO** `CONFIG_DRM_MIPI_DSI=y` (só a camada genérica de host/panel) | `build/kernel.config` |
| `samsung-dsim` (bridge DSI Samsung) | **FATO** `CONFIG_DRM_SAMSUNG_DSIM=y`, mas o `of_match` só tem `fsl,imx8mm-mipi-dsim` e `fsl,imx8mp-mipi-dsim` — nenhum compatible S5L8930/Apple | `drivers/gpu/drm/bridge/samsung-dsim.c:2115-2128` |
| Painéis genéricos | **FATO** `CONFIG_DRM_PANEL=y` e alguns painéis Samsung antigos `=y` (LD9040, S6E63J0X03); nenhum é o painel "pinot" do n81; `panel-simple.c` existe na árvore | `build/kernel.config`; `drivers/gpu/drm/panel/` |
| Backlight genérico | **FATO** `CONFIG_BACKLIGHT_CLASS_DEVICE=y`, `CONFIG_BACKLIGHT_PWM=y`, `CONFIG_PWM_SAMSUNG=y`; existe até `drivers/pwm/pwm-apple.c` e `drivers/video/backlight/apple_dwi_bl.c` (`apple,dwi-bl`, de Mac) — nenhum serve ao PMU do n81 sem driver novo | `build/kernel.config`; busca por `s5l8930` em `drivers/` |
| Drivers S5L8930 existentes (não-display) | **FATO**: clocksource (`drivers/clocksource/s5l8930.c`), cpufreq Apple, PHY USB `phy-s5l8702-usb2`, PWM Apple, serial Samsung, DWC2. Nenhum de display | busca por `s5l8930\|apple,s5l` em `drivers/` e `arch/arm/` |

### Falta (tudo que seria um driver de display de verdade)

- **FATO:** nenhum nó de display no DTSI: `s5l8930.dtsi` só tem CPU, UART0
  `apple,s5l-uart@0x82500000`, 4× VIC PL192, timer e USB. Sem CLCD, sem
  display pipe, sem DSIM, sem painel, sem backlight, sem GPIO/I2C/PMU.
- **FATO:** nenhum driver CLCD/display-pipe/DSIM para S5L8930:
  `CONFIG_DRM_EXYNOS` e `CONFIG_DRM_PL111` desligados; `drivers/video/fbdev/s3c-fb.c`
  existe na árvore mas é o framebuffer S3C/S5P clássico (platform ids
  próprios, sem compatible S5L8930) e não está habilitado no config
  (sem `CONFIG_FB_S3C` em `build/kernel.config`).
- **FATO:** sem driver de clocks do S5L8930: `drivers/clk/samsung/` só tem
  Exynos/S3C64xx/S5PV210; o DTSI só declara um `fixed-clock` de 24 MHz
  (`osc24M`). Sem isso, um driver CLCD/DSI futuro não tem como ligar gates
  nem divisores pelo framework de clocks.
- **FATO:** sem pinctrl/GPIO S5L8930: `CONFIG_PINCTRL_SAMSUNG=y`, mas
  `drivers/pinctrl/samsung/` só tem Exynos e S3C64xx. O reset do painel
  (GPIO `0x206` no OpeniBoot) não tem como ser controlado pelo kernel hoje.
- **FATO:** sem driver de PMU/I2C para o backlight: no OpeniBoot o backlight
  é via registradores do PMU por I2C (regs `0x66/0x67/0x68`), não PWM.
  `BACKLIGHT_PWM`+`PWM_SAMSUNG` não se aplicam sem hardware correspondente
  descrito — **INFERÊNCIA:** não usar como caminho.
- **FATO:** `arch/arm/mach-s5l8930/mach-s5l8930.c` é mínimo (só
  `dt_compat = "samsung,s5l8930"` e restart); nenhum setup de display.

**INFERÊNCIA:** para o primeiro boot RAM, isso é aceitável — simplefb não
precisa de nenhum desses drivers, desde que (a) o OpeniBoot inicialize o
painel e (b) o endereço do simplefb seja o do scanout. Para qualquer coisa
além de console estático (blanking, backlight, troca de modo, UI com
aceleração), será preciso escrever driver(s) novos: display pipe + CLCD +
DSIM + painel pinot + backlight PMU, mais clocks/GPIO mínimos.

## OpeniBoot plat-a4: como o display é inicializado

Sequência em `platform_init()` (`plat-a4/a4.c:56-60`): se
`displaypipe_init()` retorna sucesso, monta o framebuffer de texto e põe
backlight em 1500 (de máx. 2047).

`displaypipe_init()` (`plat-a4/clcd.c:238-381`), em resumo:

1. Liga clock gates: `0xB` (HPERF2), `0x12` (DISPLAY_PIPE) e `0xF`
   (`clcd.c:243-251`).
2. Configura o display pipe (compositor): `+0x104C`, `+0x1030`
   (largura<<16|altura), `+0x205C/0x2060/0x105C/0x2064` (blend/underrun;
   cor de underrun azul) (`clcd.c:260-274`).
3. Reseta e configura o CLCD: `+0x00` (reset), `+0x04`, `+0x14`, `+0x18`,
   `+0x50=0`, `+0x54` (polaridades VIDCON1), `+0x58` (porches verticais),
   `+0x5C` (porches horizontais), `+0x60` (HOZVAL/LINEVAL) — todos a partir
   da tabela de timings (`clcd.c:275-300`).
4. Cria a janela: `createWindow()` aloca o framebuffer com
   `memalign(16, lineBytes*height)` (`clcd.c:721`), programa
   `DISPLAY_PIPE+0x4040` (formato RGB888), `+0x4044` = **endereço do buffer
   alocado**, `+0x4048` (stride), `+0x4060` (dimensões) (`clcd.c:723-733`).
5. Configura o clock do LCD: `configureLCDClock()` usa divisores de clock
   índices 14 e 36 sobre `CalculatedFrequencyTable[3]` para chegar aos
   51,3 MHz da tabela (`clcd.c:204-236,337`).
6. `pinot_init()` (`clcd.c:387-468`): pulso de reset do painel no GPIO
   `0x206` (0 por 10 ms, depois 1, espera 6 ms), `mipi_dsim_init()`, comando
   DSI `0x00`, liga HS (`mipi_dsim_framebuffer_on_off(ON)`), lê o panel ID
   (comando `0xB1` via `mipi_dsim_read_write(0x14, ...)`), depois
   sleep-out `0x11` e display-on `0x29` (comandos DCS padrão), e calibração
   de backlight via PMU regs `0x6B/0x6C` (`sub_5FF08870`, `clcd.c:153-160`).
   Se o panel ID não for lido, aborta e desliga (`clcd.c:441-445`).
7. Instala tabelas gamma conforme o panel ID (há 4 tabelas comentadas como
   iPod touch 4G em `clcd.c:44-64`) nas janelas 4/5/6 do CLCD
   (`clcd.c:366-372,580-618`) e liga o scanout (`lcd_fill_switch(ON)`,
   `CLCD+0x50 |= 1`, `clcd.c:162-185`).

`mipi_dsim_init()` (`plat-a4/mipi_dsim.c:84-208`): gate de clock `0x11`
(`MIPI_DSIM_CLOCKGATE`), PLL do DSIM a partir do campo `unkn18` da tabela
(p/m/s), reset, `MDRESOL` = 640x960 com bit standby, `MVPORCH` da tabela
com `CMD_ALLOW=0xD`, `MSYNC` com VSPW da tabela e HSPW=1, **`MHPORCH`
fixo no código** (HFP=15, HBP=14 — ignora os porches horizontais da tabela,
`mipi_dsim.c:165-166`), `CONFIG` = vídeo + burst + auto + HSE, formato de
pixel 7 (24 bpp), FIFO, sequência ULPS e ajuste final para o nº de lanes da
tabela (**3 lanes** no n81).

Backlight (`clcd.c:105-111,756-777`, caminho não-iPad): PMU reg `0x68=0x15`
liga; nível 0–2047 vai dividido nos regs `0x66` (alto, `level>>3`) e `0x67`
(baixo, `level&7`); desligar é `0x68=0`.

### O endereço do framebuffer, em detalhe

- **FATO:** RAM física começa em `0x40000000` (`RAMStart`,
  `plat-a4/includes/hardware/a4.h:10`); no n81 `RAMEnd=0x50000000` (256 MB),
  no iPhone 4 `0x60000000` (512 MB). O OpeniBoot apresenta a RAM ao Linux a
  partir de 0: ATAG de memória em `MemoryStart=0` com tamanho
  `RAMEnd-RAMStart` e ajuste do endereço de execução
  (`src/openiBoot/actions.c:402,460-463`). **INFERÊNCIA:** é por isso que o
  DTS usa `memory@0` e endereços como `0x0f700000` — são offsets dentro da
  RAM, e o endereço físico correspondente seria `0x4f700000`.
- **FATO:** `CLCD_FRAMEBUFFER` vale `0x5F700000` no iPhone 4 e `0x4F700000`
  nos demais (`clcd.h:14-18`) — ou seja, offset `0x1f700000` no iPhone 4 e
  `0x0f700000` no n81. Curioso: o DTS do n90 usa `0x0f700000`, que **não**
  corresponde ao `CLCD_FRAMEBUFFER` do iPhone 4. **INFERÊNCIA:** o valor do
  fork pode ter vindo de outro fluxo de boot (iBoot/iOS, não OpeniBoot) ou
  ser simplesmente uma área reservada escolhida pelo autor; sem o relato do
  autor, não dá para saber. **CHUTE** continua sendo a classificação certa
  para o n81, como já está no DTS e em `docs/build-status.md`.
- **FATO:** no fluxo OpeniBoot, quem manda é o `malloc`: heap começa em
  `HeapStart = LargeMemoryStart(0x46000000) + 0x02000000 = 0x48000000`
  (`a4.h`), e o framebuffer de 640*960*4 = 2.457.600 bytes (0x258000) é
  alocado ali no meio das outras alocações do boot. O endereço exato depende
  da ordem/tamanho das alocações anteriores — **não é determinístico a
  partir do DTS** e quase certamente não é `0x4f700000` (que fica ~124 MB
  depois do início do heap).
- **FATO:** existe comando de diagnóstico pronto: `clcd_dump`
  (`clcd.c:487-514`) despeja, entre outros, `DISPLAY_PIPE+0x4000` (31
  registradores), o que inclui `+0x4044` (endereço de scanout atual),
  `+0x4048` (stride) e `+0x4040` (formato). Isso permite **medir** o
  endereço real no aparelho antes do boot do Linux, sem escrever nada.

## Tabela de endereços e timings (com fontes)

### Endereços de hardware (físicos)

| Bloco | Endereço | Fonte | Classe |
|---|---|---|---|
| RAM | `0x40000000`–`0x50000000` (256 MB, n81) | `plat-a4/includes/hardware/a4.h:10-15` | FATO |
| DISPLAY_PIPE0 (compositor) | `0x89000000` | `plat-a4/includes/hardware/clcd.h:4,10` | FATO |
| DISPLAY_PIPE1 (só Apple TV) | `0x89100000` | `clcd.h:5` | FATO |
| CLCD | `0x89200000` | `clcd.h:6` | FATO |
| MIPI DSIM | `0x89500000` | `plat-a4/includes/hardware/mipi_dsim.h:5` | FATO |
| RGBOUT (só Apple TV) | `0x89600000` | `clcd.h:7` | FATO |
| PMGR0 (clocks) | `0xBF100000`; gates em `+0x1010`, divisores em `+0x40` | `plat-a4/includes/hardware/clock.h` | FATO |
| Scanout (janela UI0) | `DISPLAY_PIPE+0x4044` = ponteiro do `memalign` | `clcd.c:721,724` | FATO |
| `CLCD_FRAMEBUFFER` (macro não usada) | `0x4F700000` (n81) / `0x5F700000` (iPhone 4) | `clcd.h:14-18` | FATO (definição); CHUTE (uso) |
| simplefb no DTS n81 | offset `0x0f700000`, tamanho `640*960*4`, fim em `0x0f958000` | `build/dts/s5l8930-apple-n81.dts` | CHUTE herdado do n90 |
| ramoops no DTS n81 | offset `0x0ffe0000`, 128 KiB (termina no fim dos 256 MB) | idem | CHUTE herdado do n90 |
| GPIO de reset do painel | `0x206` (codificação interna do OpeniBoot) | `clcd.c:397,404,481` | FATO |
| Backlight | PMU (I2C) regs `0x66/0x67/0x68`; calibração `0x6B/0x6C` | `clcd.c:105-111,153-160,756-777` | FATO |
| Clock gates de display | `0xB` HPERF2, `0x12` DISPLAY_PIPE, `0xF`, `0x11` DSIM | `clcd.c:243-251`; `mipi_dsim.h:6` | FATO |
| Divisores do clock LCD | índices 14 e 36 | `clcd.c:230-231` | FATO |

### Timings n81 (idênticos ao n90)

Estrutura `LCDInfo` em `plat-a4/includes/mipi_dsim.h:7-27`; linha do n81 em
`plat-a4/clcd.c:75` (a linha comentada em `clcd.c:74` difere só no último
campo, `unkn18`).

| Campo | Valor | Observação |
|---|---|---|
| `unkn1` (tipo) | `0xA` | caminho CLCD (não RGBOUT) |
| `DrivingClockFrequency` | `0x30EC6A0` = 51.300.000 Hz | pixel clock |
| `DotPitch` | `0x146` | sem uso no caminho principal além de guardar |
| `width` × `height` | 640 × 960 | |
| H back/front porch, sync | 0x47=71 / 0x47=71 / 0x49=73 | total H = 855 |
| V back/front porch, sync | 0xC=12 / 0xC=12 / 0x10=16 | total V = 1000 |
| Refresh calculado | 51,3 MHz / (855×1000) = **60,0 Hz** | INFERÊNCIA (aritmética sobre FATO) |
| Polaridades IVClk/IHSync/IVSync/IVDen | 0/0/0/0 | `CLCD+0x54 = 0` |
| `bitsPerPixel` | 24 | formato DSI 7; buffer em memória é 32 bpp (RGB888) |
| `unkn17` | 3 | seleciona caminho "pinot" (DSI) em `clcd.c:338` |
| `unkn18` | `0x08391643` | lanes = 3 (`&0xF`); PLL DSIM p=2, m=57, s=1; prescaler escape = 4 (`mipi_dsim.c:93-99,106`) |
| `unkn18` alternativo (comentado) | `0x35731643` | também 3 lanes; PLL diferente — **CHUTE** qual vale para cada revisão de painel |

Ressalva **FATO**: os porches horizontais da tabela só vão para o CLCD
(`CLCD+0x5C`); no DSIM os valores são fixos no código (HFP=15, HBP=14,
HSPW=1, `mipi_dsim.c:165-166`). Um driver futuro deve reproduzir os dois
conjuntos, não só a tabela.

## Comparação com n72-linux (iPod touch 2, S5L8720)

- **FATO:** localmente `src/n72-linux` contém só documentação e instalador —
  não há fonte de kernel para auditar. O que dá para comparar é o desenho
  descrito em `src/n72-linux/docs/hardware/display-and-touch.md` e no
  README.
- **FATO (documentado lá):** o n72 também começa por `simple-framebuffer`
  (320x480 em `0x0fc00000`, perto do fim dos 128 MB) e depois um driver DRM
  nativo assume: CLCD de 3 planos (`n72-clcd*.c`), painel MIPI DSI
  (`n72-lcd.c`, `apple,n72-lcd`, com sleep/unblank e save/restore de
  registradores) e backlight como sub-device do PMU
  (`apple-n72-pmu-backlight.c`).
- **INFERÊNCIA:** esse é o roteiro natural para o n81 também: (1) simplefb
  para o primeiro boot, (2) driver KMS próprio para display pipe+CLCD,
  (3) painel pinot + DSIM, (4) backlight via PMU. Endereços/timings do n72
  **não** transplantam (SoC e painel diferentes); o que transplantam são a
  arquitetura e as lições (ex.: save/restore de registradores ao blankar).

## Riscos

1. **Endereço do simplefb ≠ scanout (risco principal).** Como mostrado
   acima, o OpeniBoot faz scanout de um buffer de heap. Se o DTS apontar
   para outro lugar, o console do kernel escreve numa RAM que ninguém
   mostra. Sintoma esperado: tela congelada com o console/menu do OpeniBoot
   (ou preta, se algo apagar), mesmo com o kernel vivo no USB.
2. **Colisão de memória.** O `reserved-memory` protege `0x0f700000`–
   `0x0f958000` e o ramoops, mas **não** protege o buffer real do OpeniBoot
   no heap (a partir de offset `0x08000000` em diante, na visão do Linux).
   **INFERÊNCIA:** o kernel pode reutilizar e sobrescrever essa região
   (alocador, initramfs em `INITRD_LOAD = RAMStart+0x08000000`,
   `actions.c:48-52`) — o que, ironicamente, pode fazer a imagem congelada
   virar lixo durante o boot, e é mais um motivo para medir o endereço real
   e reservá-lo no DTS ou mover o scanout para a área reservada.
3. **Painel não inicializado pelo OpeniBoot compilado.** O binário IPT4G
   nunca rodou no aparelho (`docs/build-status.md`). Se `pinot_init()`
   falhar na leitura do panel ID, ele desliga o display e retorna erro
   (`clcd.c:441-445`); aí nem o console do OpeniBoot aparece, e o problema é
   anterior ao Linux. As tabelas gamma e o `unkn18` alternativo comentado
   sugerem variação entre revisões de painel — **CHUTE** qual combinação o
   aparelho de teste tem.
4. **Backlight apagado ≠ display morto.** Backlight é PMU/I2C e fica no
   nível que o OpeniBoot deixou (1500). Se algo resetar o PMU, a tela pode
   parecer preta com imagem presente (visível com lanterna encostada —
   truque de diagnóstico, não promessa).
5. **Formato/stride.** DTS diz `x8r8g8b8`, stride 2560; OpeniBoot usa
   RGB888 em buffer de 32 bpp com `lineBytes=2560` e stride programado como
   `(lineBytes & ~0x3F) | 2` (`clcd.c:725`). **INFERÊNCIA:** compatível; se
   as cores saírem trocadas (vermelho↔azul), o formato alternativo a testar
   depois é `a8b8g8r8` — só com evidência visual, não por chute.
6. **Sem driver nativo, sem recuperação:** se o painel entrar em sleep, o
   backlight cair ou o DSIM perder sincronismo durante a sessão, o kernel
   atual não tem como reinicializar nada. Sessão de primeiro boot deve ser
   curta e observada.
7. **Relógio/gates:** nenhum driver do kernel mexe nos gates de display —
   bom para o simplefb (nada desliga), mas qualquer driver futuro que
   "arrume" clocks sem conhecer os gates `0xB/0xF/0x11/0x12` pode apagar a
   tela. Registrar antes de mexer.

## Próximo passo concreto (antes ou junto do primeiro boot)

Medir, não chutar — nesta ordem, tudo em RAM e reversível:

1. No console do OpeniBoot (oibc), **antes** de carregar o kernel, rodar
   `clcd_dump` e fotografar/anotar a saída, em especial o bloco
   `DISPLAY_PIPE+0x4000`: o 18º registrador (`+0x4044`) é o endereço físico
   de scanout; conferir também `+0x4040` (formato), `+0x4048` (stride) e o
   bloco CLCD/DSIM. Se `clcd_dump` não existir no binário compilado, anotar
   isso também — é informação.
2. Converter: offset no Linux = endereço físico − `0x40000000`. Comparar com
   `0x0f700000` do DTS. **INFERÊNCIA:** devem diferir; o valor medido é o
   que deve ir para `simple-framebuffer` **e** para o `reserved-memory`
   numa próxima iteração do DTS (não nesta, sem aprovação).
3. Alternativa estrutural (decisão posterior, com aprovação): em vez de o
   DTS perseguir o heap, fazer o OpeniBoot alocar o framebuffer num endereço
   fixo conhecido (ex.: usar o `CLCD_FRAMEBUFFER 0x4F700000` já definido) ou
   passar o endereço ao kernel. Isso torna o simplefb determinístico entre
   boots e revisões. Não fazer sem revisar o impacto no heap/kernel/initrd.
4. Só depois de o console aparecer de forma repetível, planejar o driver
   nativo seguindo o roteiro do n72 (KMS display-pipe/CLCD → DSIM+pinot →
   backlight PMU), reaproveitando registradores/timings desta auditoria.

## Como testar no primeiro boot RAM (sem prometer funcionamento)

Pré-condições já documentadas em `build/boot-kit/README.md` (iBSS do IPSW
dela, Linux live, hashes). Acrescentar a observação de display:

1. **OpeniBoot sobe?** Ao carregar o OpeniBoot, a tela deve mostrar o
   console/menu dele com backlight. Se ficar preta já aqui, o problema é
   OpeniBoot/painel (risco 3), não o kernel — fotografar e parar por aí
   nessa tentativa.
2. **`clcd_dump`** no oibc e anotar `DISPLAY_PIPE+0x4044` (passo acima).
3. **Boot do Linux** pela sequência do kit. Observar e fotografar a tela em
   cada estágio: (a) imagem do OpeniBoot congela; (b) tela preta; (c) lixo/
   cores; (d) console do kernel (pinguim/texto) aparece. Cada resultado
   aponta para uma causa diferente — nenhum deles, sozinho, prova sucesso
   ou fracasso do kernel.
4. **Confirmar o kernel pelo USB** independentemente da tela: interface
   gadget nova no PC, `ping 172.16.1.1` (conforme README do kit). Kernel
   vivo + tela congelada = hipótese do endereço do simplefb (risco 1)
   fortalecida.
5. **Se houver shell** (USB ou tela): coletar `dmesg | grep -i -E
   'simpledrm|framebuffer|console'`, `cat /proc/cmdline`,
   `cat /proc/iomem` (conferir a reserva do fb) e `ls /dev/fb*`. Um teste
   visual simples e reversível: escrever um padrão conhecido no framebuffer
   (ex.: encher `/dev/fb0` com uma cor via `dd` a partir de `/dev/zero` ou
   arquivo gerado) e ver se a tela muda — se nada muda, o simplefb não é o
   scanout. Não usar `devmem`/escrita direta em registradores de display
   nesta fase sem plano revisado.
6. **Encerrar** com hard reset (Power+Home) e confirmar que o iOS volta
   intacto. Anotar: endereço medido no `clcd_dump`, comportamento da tela,
   resultado do ping e saídas do passo 5. Com isso, a iteração seguinte do
   DTS deixa de ser chute.

Expectativa honesta: é perfeitamente possível o primeiro boot ter kernel
funcionando no USB e tela inútil, só pelo endereço do framebuffer. Isso é
progresso mensurável, não fracasso — e é exatamente o que o `clcd_dump`
transforma em correção de uma linha no DTS.

## Fragmento DTS comentado (proposta, NÃO aplicado)

Apenas para registrar a direção; compatibles inventados estão marcados.
Não colar no DTS sem medir o endereço (passo 1) e sem aprovação.

```dts
/*
 * PROPOSTA — nao aplicado. Valores entre <...> sao CHUTE ate medir
 * DISPLAY_PIPE+0x4044 via clcd_dump no OpeniBoot.
 */
/ {
	chosen {
		/* Manter a forma atual; trocar SOMENTE o endereco pelo
		 * medido (fisico - 0x40000000) quando houver medicao. */
		framebuffer@f700000 {
			compatible = "simple-framebuffer";
			reg = <0xf700000 (640 * 960 * 4)>; /* CHUTE atual */
			width = <640>;
			height = <960>;
			stride = <(640 * 4)>;
			format = "x8r8g8b8";
		};
	};

	reserved-memory {
		/* Deve acompanhar o endereco medido do simplefb, para o
		 * kernel nao reutilizar o buffer em scanout. */
		fbmem: fbmem@f700000 {
			reg = <0xf700000 (640 * 960 * 4)>; /* CHUTE atual */
			no-map;
		};
	};

	soc {
		/*
		 * Futuro driver nativo (compativels INVENTADOS, CHUTE):
		 * enderecos fisicos sao FATO (OpeniBoot plat-a4), mas
		 * clocks/gpio/pmu ainda nao existem no kernel, entao
		 * status = "disabled" ate haver driver + clock + gpio.
		 */
		display-pipe@89000000 {
			compatible = "apple,s5l8930-display-pipe"; /* CHUTE */
			reg = <0x89000000 0x10000>;
			status = "disabled";
		};

		clcd@89200000 {
			compatible = "apple,s5l8930-clcd"; /* CHUTE */
			reg = <0x89200000 0x1000>;
			/* timings FATO (OpeniBoot clcd.c:75):
			 * 640x960@60, pixel-clock 51300000,
			 * hfront/hback/hsync = 71/71/73,
			 * vfront/vback/vsync = 12/12/16 */
			status = "disabled";
		};

		dsim@89500000 {
			compatible = "apple,s5l8930-dsim"; /* CHUTE */
			reg = <0x89500000 0x1000>;
			/* 3 lanes, video/burst, 24bpp (mipi_dsim.c) */
			status = "disabled";

			panel@0 {
				compatible = "apple,n81-pinot-panel"; /* CHUTE */
				reg = <0>;
				/* reset GPIO 0x206 e backlight PMU
				 * 0x66/0x67/0x68 ainda sem driver */
				status = "disabled";
			};
		};
	};
};
```
