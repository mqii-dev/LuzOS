# Wi-Fi/SDIO no iPod touch 4 (n81ap, S5L8930) — auditoria

Data: 2026-12-13. Escopo: só pesquisa. Nada foi aplicado à árvore do kernel,
ao DTS do kit de primeiro boot nem ao aparelho; nenhum firmware proprietário
foi baixado, copiado ou redistribuído. O primeiro boot em RAM ainda não
aconteceu (`docs/build-status.md`), então **nada aqui foi testado em hardware**
e funcionamento de Wi-Fi não é prometido em nenhuma etapa abaixo.

Convenções: **FATO** = lido no código/arquivo citado; **INFERÊNCIA** =
conclusão razoável a partir dos fatos, ainda sem prova no n81; **CHUTE** =
hipótese fraca, só para orientar um teste futuro. Caminhos relativos a
`~/workspace/ipod-touch4-linux/`. Kernel: `src/linux-apple-n90` (fork
archeYR/linux, branch apple-n90, Linux 6.17.0-rc1). OpeniBoot:
`src/openiBoot` (plat-a4, alvo IPT4G).

## Resumo executivo

- **FATO:** o controlador SDIO do A4 está mapeado no OpeniBoot em
  `0x80000000`, IRQ global `0x26`, clock-gate `0x24`, GPIO de reset do chip
  `0x6`, e o layout de registradores é o SDHCI padrão + extensões Samsung
  HSMMC (`CONTROL2/3/4` em `0x80/0x84/0x8c`).
- **INFERÊNCIA forte:** o glue `sdhci-s3c` já compilado no kernel
  (`CONFIG_MMC_SDHCI_S3C=y`) é o candidato natural a host controller, sem
  driver novo — mas ele exige clocks nomeados `hsmmc`/`mmc_busclk.N` e
  ninguém liga o clock-gate `0x24` nem o reset/power do chip hoje.
- **FATO:** não existe no fork driver GPIO/pinctrl/clock/PMU do S5L8930, nem
  nó SDIO/Wi-Fi/GPIO no DTS n81/n90/`s5l8930.dtsi`. Sem isso (ou um hack
  equivalente), o chip nem enumera.
- **FATO:** o `brcmfmac` suporta BCM4329 via SDIO (device ID `0x4329`,
  chip ID `0x4329`) e pediria `brcm/brcmfmac4329-sdio.bin` + `.txt`
  (NVRAM), com variante por placa `...sdio.apple-n81.bin/.txt` tentada
  antes. **Não há suporte a `0x432f`** em lugar nenhum do driver.
- **Ponto crítico em aberto:** o `devid=0x432f` do `loco.txt` é campo de
  NVRAM, não prova nem o SDIO device ID (CIS) nem o chip ID (chipcommon)
  que o `brcmfmac` lê do hardware. Se um dos dois vier `0x432f`, é preciso
  patch pequeno no `brcmfmac` (tabela de IDs e/ou mapeamento de firmware);
  se vierem `0x4329`, o driver atual basta nessa parte. Só o hardware
  (OpeniBoot `sdio_setup` ou primeiro boot) responde.
- Firmware local do projeto (`firmware privado (não incluído) `, só nomes/tamanhos):
  `loco.bin` 237124 B, `loco-wapi.bin` 240993 B, `loco.txt` 465 B
  (NVRAM Broadcom, vendid `0x14e4`, devid `0x432f`, sem MAC). Mapeamento
  proposto na seção 5, **somente no aparelho/rootfs dela**.

## 1. O que existe / o que falta

| Peça | Estado | Evidência |
|---|---|---|
| Host SDIO no DTS (n81, n90, dtsi) | **Falta** — nenhum nó mmc/sdio/wifi/gpio | `build/dts/s5l8930-apple-n81.dts` (só fb/memória); `src/linux-apple-n90/arch/arm/boot/dts/samsung/s5l8930.dtsi:24-109` (uart, VICs, timer, USB); idem n90 |
| Glue SDHCI Samsung | **Existe, compilado** `=y`, com DMA | `build/kernel.config:4838-4841` `MMC_SDHCI=y`, `MMC_SDHCI_S3C=y`, `MMC_SDHCI_S3C_DMA=y`; `MMC_SDHCI_PLTFM` desligado |
| dw_mmc (DesignWare) | Compilado, mas **não serve** (ver §2) | `build/kernel.config` `MMC_DW=y`, `MMC_DW_EXYNOS=y` |
| brcmfmac SDIO | **Existe como módulo `=m`, não compilado no 1º kit** | `build/kernel.config:1404,2051-2053` `CFG80211=m`, `BRCMFMAC=m`, `BRCMFMAC_SDIO=y`; `docs/build-status.md` (módulos não compilados) |
| cfg80211/mac80211/brcmutil | `=m`, idem | `build/kernel.config` `MAC80211=m`, `BRCMUTIL=m` |
| mmc-pwrseq-simple | **Existe** `=y` (reset-gpios + delay) | `build/kernel.config:4827`; `drivers/mmc/core/pwrseq_simple.c:118` |
| Driver GPIO/pinctrl S5L8930 | **Falta** | sem `CONFIG_GPIO_SAMSUNG`; `PINCTRL_SAMSUNG/EXYNOS=y` cobre Exynos/S3C64xx, não o bloco GPIO do A4 em `0xBFA00000`; nenhum `apple,s5l8930-gpio`/clock no fork |
| Driver clock/PMGR S5L8930 | **Falta** — só `fixed-clock` de 24 MHz no DTS | `s5l8930.dtsi:76-86` (`osc24M`); `COMMON_CLK_SAMSUNG=y` é Exynos |
| Driver PMU (LDOs do WLAN) | **Falta** | nenhum nó/driver PMU no DTS/fork para o n81 |
| Firmware/NVRAM locais | **Existem** (extraídos dela) | `loco.bin` 237124 B, `loco-wapi.bin` 240993 B, `loco.txt` 465 B |
| MAC address | **Falta** — `loco.txt` não tem MAC; DTS não tem `mac-address` | §5.3 |
| Userspace Wi-Fi (wpa_supplicant/iw) | **Falta** no initramfs atual | `build/make-initramfs.sh` (Alpine mínimo, só shell + gadget USB) |

## 2. Host controller SDIO/MMC do S5L8930

### 2.1 Fatos do OpeniBoot plat-a4

- **FATO:** base `SDIO 0x80000000`, registradores SDHCI padrão
  (`SDMA 0x0`, `BLK 0x4`, `ARGU 0x8`, `CMD 0xe`, `RESP0-3 0x10-0x1c`,
  `DBUF 0x20`, `STATE 0x24`, `HOSTCTL 0x28`, `PWRCON 0x29`, `CLKCON 0x2c`,
  `SWRESET 0x2f`, `IRQ 0x30`, `CAPLO/HI 0x40/0x44`, `ADMA 0x54`,
  `INFO 0xfc`), clock-gate `0x24`, IRQ `0x26`, GPIO de reset `0x6`,
  frequência base 51,3 MHz / máx. 51,9 MHz:
  `src/openiBoot/plat-a4/includes/hardware/sdio.h:5-10,49-50`.
- **FATO:** a struct de registradores inclui `control2/control3/control4`
  após `adma_addr` (offsets `0x80/0x84/0x8c`):
  `src/openiBoot/plat-a4/sdio.c:13-54`. São exatamente os registradores
  extras do HSMMC Samsung que o `sdhci-s3c` define
  (`S3C_SDHCI_CONTROL2 0x80`, `CONTROL3 0x84`, `S3C64XX_SDHCI_CONTROL4
  0x8c`): `drivers/mmc/host/sdhci-s3c.c:31-33`.
- **INFERÊNCIA forte:** o bloco SDIO do A4 é um SDHCI/HSMMC de linhagem
  Samsung (o S5L8930 é Samsung) e o glue `sdhci-s3c` tem chance real de
  funcionar com um nó DTS `compatible = "samsung,s3c6410-sdhci"`. Não é
  prova: diferenças de clock/reset/pinmux podem exigir quirk ou glue
  próprio (`apple,s5l8930-sdio` reaproveitando `sdhci-s3c.c`).
- **FATO:** `dw_mmc`/`dw_mmc-exynos` é outro IP (DesignWare MSHC,
  registradores diferentes) e não casa com o layout acima; os compatibles
  dele são só Exynos/Artpec: `drivers/mmc/host/dw_mmc-exynos.c:49-81`.
  Descartar para este bloco.
- **FATO:** sequência de bring-up que o OpeniBoot faz em `sdio_setup()`
  (comando manual `sdio_setup`, **não** chamado no `platform_init`):
  instala IRQ `0x26`, liga clock-gate `0x24`, `pwr_control = 0xF`,
  configura controlador (20 MHz, largura **1**, speed mode 1 — o
  comentário diz buswidth=4 mas o argumento é `1`), pulsa o reset via
  GPIO, depois CMD5/CMD3/CMD7 e leitura de CIS:
  `src/openiBoot/plat-a4/sdio.c:587-738` (IRQ/gate/power em `:605-613`,
  comando em `:738`); `platform_init` sem SDIO em
  `src/openiBoot/plat-a4/a4.c:25-64`.
- **FATO:** reset do chip: GPIO `0x6` em 0 por 12 ms, depois 1, espera
  150 ms: `src/openiBoot/plat-a4/sdio.c:152-163`. Pela codificação do
  `gpio_pin_output` (pin = bits 0-2, port = bits 8-15), `0x6` = port 0,
  pin 6, registrador em `GPIO + 6*4` com `GPIO = 0xBFA00000`:
  `src/openiBoot/plat-a4/gpio.c:246-257`,
  `src/openiBoot/plat-a4/includes/hardware/gpio.h:5`. Ou seja, é GPIO do
  SoC, não GPIO de PMU. **INFERÊNCIA:** ativo-baixo (0 = reset, 1 = roda).
- **FATO:** IRQ global `0x26` = 38; o OpeniBoot divide em VICs de 32
  linhas, logo VIC1 linha 6: `src/openiBoot/plat-a4/interrupt.c:56-73`,
  `src/openiBoot/plat-a4/includes/hardware/interrupt.h:8-16`. No DTS isso
  vira `interrupt-parent = <&vic1>; interrupts = <6>;` (VICs já existem em
  `s5l8930.dtsi:41-64`). **INFERÊNCIA:** o mesmo vale para o kernel, pois
  uart/timer/USB do DTS já usam essa convenção em `vic0`.
- **FATO:** clock-gate: registrador em `PMGR0_BASE 0xBF100000 + 0x1010 +
  gate*4`, ligar = bits `0xF`, com espera de sincronização:
  `src/openiBoot/plat-a4/clock.c:141-155`,
  `src/openiBoot/plat-a4/includes/hardware/clock.h:9,60-61`. Gate do SDIO
  = `0x24` (36) → `0xBF100000+0x1010+0x90 = 0xBF1010A0`.
- **FATO:** no boot o OpeniBoot **desliga** esse gate: `clock_reset()`
  liga só `defaultClocks = 0x80000080300002` (bits 1, 20, 21, 39, 63) e
  desliga o resto: `src/openiBoot/plat-a4/clock.c:224-227`. Logo, sem
  alguém ligar o gate 36, o bloco SDIO está sem clock quando o kernel
  sobe. Hack de teste (não solução): rodar `sdio_setup` ou
  `enable_all_clocks` no OpeniBoot antes do `boot` — mas isso também
  mexe em reset/power do chip e pode mascarar o que o kernel precisa
  fazer sozinho.
- **FATO:** DMA: o bloco expõe SDMA (`0x0`) e ADMA (`0x54`) no layout
  SDHCI; o core `sdhci.c` decide SDMA/ADMA2 pelos bits de capability
  lidos do hardware e `CONFIG_MMC_SDHCI_S3C_DMA=y` evita o quirk
  `BROKEN_DMA`: `drivers/mmc/host/sdhci-s3c.c:594-601`,
  `drivers/mmc/host/sdhci.c:4313-4325`. **INFERÊNCIA:** não precisa do
  DMA genérico do A4 (`0x87000000`, `plat-a4/includes/hardware/dma.h:7`)
  nem de PL330 para o SDIO; se DMA der problema, primeiro teste pode
  forçar PIO desligando `MMC_SDHCI_S3C_DMA` num build de teste.
  **CHUTE:** ADMA pode ter quirks no A4; começar em PIO/SDMA é mais seguro.
- **FATO:** largura de barramento: OpeniBoot enumera em 1 bit (acima).
  **INFERÊNCIA:** 4 bits é o esperado para BCM4329 (família SDIO 4-bit),
  mas só confirmar após enumerar em 1 bit; `bus-width = <4>` no DTS é
  hipótese de trabalho, não fato do n81.

### 2.2 O que o `sdhci-s3c` exige e hoje falta

- **FATO:** compatibles OF aceitos: só `samsung,s3c6410-sdhci` e
  `samsung,exynos4210-sdhci` (este com ops de CMU Exynos, inadequado
  aqui): `drivers/mmc/host/sdhci-s3c.c:754-762`. Usar o primeiro, ou
  adicionar compatible próprio num patch futuro.
- **FATO:** probe exige IRQ (`platform_get_irq`), clock `hsmmc`
  obrigatório e pelo menos um clock de barramento `mmc_busclk.0..3`,
  senão falha com `-ENOENT`: `drivers/mmc/host/sdhci-s3c.c:498-500,530-558`.
  O `set_clock` do S3C6410 seleciona a fonte em `CONTROL2.SELBASECLK` e
  escreve `CONTROL3/CONTROL4`: `drivers/mmc/host/sdhci-s3c.c:225-292`
  (aprox.). **INFERÊNCIA:** com um único `mmc_busclk.0` de taxa fixa
  próxima de 51,3 MHz (a base que o OpeniBoot assume), o divisor SDHCI
  padrão cobre 400 kHz de enumeração até ~25 MHz. Um `fixed-clock` de
  51300000 no DTS satisfaz o probe como **hack de bring-up**; o correto é
  um driver de clock do PMGR que também ligue o gate 36 e saiba a taxa
  real da fonte (que pode mudar com o perfil de clock do OpeniBoot).
- **FATO:** card-detect: `non-removable` → `CD_PERMANENT` +
  `MMC_CAP_NONREMOVABLE`; `broken-cd` → sem CD; sem nada → CD interno:
  `drivers/mmc/host/sdhci-s3c.c:445-463`. Para chip soldado, o certo é
  `non-removable` (+ `cap-sdio-irq` se o IRQ em banda funcionar; o core
  já anuncia `MMC_CAP_SDIO_IRQ`: `drivers/mmc/host/sdhci.c:4508`).
- **FATO:** alimentação: o glue não liga regulador nenhum por conta
  própria; `vmmc-supply`/`vqmmc-supply` viriam do `mmc_of_parse` se
  existissem nós de regulador — não existem. **INFERÊNCIA:** ou o trilho
  do WLAN já vem ligado pelo iBoot/OpeniBoot e permanece, ou falta ligar
  LDO de PMU (desconhecido qual). O OpeniBoot só programa PMU GPIO0 e
  LDO10 a 1,8 V no `platform_init`, sem dizer para quê:
  `src/openiBoot/plat-a4/a4.c:62-63`; tabela de LDOs em
  `src/openiBoot/plat-a4/pmu.c:27-47`, PMU via I2C0 em
  `src/openiBoot/plat-a4/includes/hardware/pmu.h:5-8,28-35`.
  **CHUTE:** LDO10/1,8 V pode ser do WLAN ou do touch; não assumir.
- **FATO:** pinmux dos pinos SDIO (CLK/CMD/D0-D3): nenhum código no
  OpeniBoot plat-a4 configura função alternativa para SDIO (o
  `gpio_setup` só trata botões/interrupções). **INFERÊNCIA:** ou os pinos
  já vêm na função certa do iBoot e o OpeniBoot não desfaz, ou a função é
  fixa no silício. Se o kernel enumerar sem tocar em pinctrl, ótimo; se
  não, é mais um bloco a mapear (GPIO FSEL em `0xBFA00000+0x320`:
  `plat-a4/includes/hardware/gpio.h:15,27-32`).

## 3. GPIOs power/reset/wake

| Sinal | Conhecido? | Fonte / observação |
|---|---|---|
| Reset do chip (WL_RST) | **Sim**: SoC GPIO port0/pin6, pulso 0→1, 12 ms/150 ms | `sdio.h:7`, `sdio.c:152-163` (plat-a4). Sem driver GPIO S5L8930, não dá para usar `reset-gpios`/`mmc-pwrseq-simple` ainda |
| Power enable (WL_REG_ON / trilho 3,3 V) | **Não** | OpeniBoot não liga nada específico de WLAN; só `pwr_control=0xF` no host SDHCI (`sdio.c:610`). Pode ser trilho sempre ligado, LDO de PMU ou GPIO — **CHUTE** qualquer um |
| Host-wake (OOB IRQ do chip) | **Não** | Nenhum GPIO de wake no plat-a4. O `brcmfmac` aceita OOB IRQ opcional via nó `brcm,bcm4329-fmac` (`of.c:139-152`); sem ele, usa IRQ SDIO em banda (DAT1), que o host suporta em tese |
| Device-wake / BT compartilhado | **Não** (fora de escopo; BT é outro UART) | Referência n72 (outro SoC/chip): power compartilhado via PMU GPIO + reset com delay de 50 ms — **não** transplantar números para o n81: `src/n72-linux/docs/hardware/wireless-and-pmu.md:5-10` |
| Clock LPO 32,768 kHz | **Não** | `brcmfmac` procura clock `lpo` opcional no nó Wi-Fi: `of.c:118-122`. Sem ele, segue sem LPO (pode afetar sleep, não a enumeração) |

Comparando com o DTS n90: **FATO** — não há GPIO/Wi-Fi nenhum lá também
(`s5l8930-apple-n90.dts` inteiro, 53 linhas), então não há referência de
placa irmã para copiar; o OpeniBoot é a única fonte hoje. A outra fonte
futura é o device tree do iOS do próprio aparelho (fase 0), que deve
nomear GPIOs/LDOs do WLAN — **recomendado extrair antes de chutar power**.

Sequência mínima que um driver/pwrseq futuro precisa reproduzir
(INFERÊNCIA a partir do OpeniBoot): ligar gate 36 → (power do chip, se
existir) → reset 0 por ≥12 ms → reset 1 → esperar ~150 ms → enumerar
SDIO. O `mmc-pwrseq-simple` faz reset-gpios com lógica invertida
(pre_power_on = 1, post = 0, pensando em reset ativo-baixo via
`GPIO_ACTIVE_LOW`): `drivers/mmc/core/pwrseq_simple.c:55-92`. Com
`reset-gpios = <&gpio 6 GPIO_ACTIVE_LOW>` e
`post-power-on-delay-ms = <150>` ele reproduz o pulso — **quando existir
driver GPIO do A4**.

## 4. brcmfmac e o chip (BCM4329 vs `0x432f`)

- **FATO:** SDIO device IDs aceitos incluem `0x4329`
  (`SDIO_VENDOR_ID_BROADCOM 0x02d0`): `include/linux/mmc/sdio_ids.h:56,59`,
  tabela em `drivers/net/wireless/broadcom/brcm80211/brcmfmac/bcmsdh.c:980-1006`
  (4329 em `:983`), com block size F2 de 128 B para o 4329 (`bcmsdh.c:48,922-924`).
  **Não há `0x4325` nem `0x432f`** na tabela.
- **FATO:** depois de enumerar, o driver lê o chip ID do chipcommon;
  barramento SB (Sonics) só é aceito se o chip for exatamente
  `BRCM_CC_4329_CHIP_ID (0x4329)`, com cores SDIO/SOCRAM/ARM em
  `0x18011000/0x18003000/0x18002000`:
  `drivers/net/wireless/broadcom/brcm80211/brcmfmac/chip.c:85-91,985-1025`,
  `include/brcm_hw_ids.h:25`. Quirk `NEED_MPC` para 4329:
  `brcmfmac/feature.c:361-363`. Watermark F2 específico:
  `brcmfmac/sdio.c:4308-4320`.
- **FATO:** o `devid=0x432f` conhecido vem do `loco.txt` (NVRAM), junto de
  vendid `0x14e4` (PCI vendor Broadcom, não o SDIO vendor `0x02d0`).
  **INFERÊNCIA:** `0x432f` pode ser só o ID que o firmware/NVRAM da Apple
  usa para esta variante (família 4329), e o hardware pode se apresentar
  como `0x4329` no CIS e no chipcommon — ou pode se apresentar como
  `0x432f` de verdade. Não dá para decidir sem ler o hardware.
- Se vier `0x432f`, o patch futuro (não aplicado) é pequeno e localizado:
  1. SDIO ID: adicionar `0x432f` em `sdio_ids.h` + linha na tabela do
     `bcmsdh.c` (+ block size F2 128 como o 4329);
  2. chip ID: aceitar `0x432f` no caminho SB do `chip.c` tratando como
     4329 (cores/quirks idênticos — **CHUTE** até provar);
  3. firmware: mapear chip `0x432f` para o basename `brcmfmac4329-sdio`
     na tabela `brcmf_sdio_fwnames` (`brcmfmac/sdio.c:635-666`), ou criar
     basename `brcmfmac432f-sdio` — decisão na hora, conforme o log.
- **FATO:** nó DT do Wi-Fi: compatible `brcm,bcm4329-fmac`, `reg = <1>`
  (função SDIO 1), OOB IRQ opcional (`host-wake`), `reset-gpios` opcional,
  `mac-address` opcional, clock `lpo` opcional:
  `Documentation/devicetree/bindings/net/wireless/brcm,bcm4329-fmac.yaml`,
  consumo em `brcmfmac/of.c:69-155` (só entra no caminho OOB/MAC/ccode se
  o compatible for exatamente `brcm,bcm4329-fmac`, `of.c:124-125`).
  Sem nó filho, o `brcmfmac` ainda pode ligar pelo SDIO ID; o nó é para
  MAC/OOB/board-type.

## 5. Firmware: nomes esperados e mapeamento local

### 5.1 O que o brcmfmac pede (FATO, lido no código)

- Basename para chip 4329: `brcm/brcmfmac4329-sdio`
  (`BRCMF_FW_DEF(4329, "brcmfmac4329-sdio")`, `brcmfmac/sdio.c:608`;
  prefixo `brcm/` em `brcmfmac/firmware.h:12,32-35`; entrada chip→nome em
  `sdio.c:640`). Itens pedidos: `.bin` (código), `.txt` (NVRAM),
  `.clm_blob` (opcional): `brcmfmac/sdio.c:4424-4448`.
- **Variante por placa tentada antes:** board-type = primeiro compatible
  da raiz do DT com `/`→`-`, ou seja `apple-n81` com o DTS atual; o
  driver tenta `brcm/brcmfmac4329-sdio.apple-n81.bin` (e `.txt`) e só
  depois o nome canônico: `brcmfmac/of.c:99-116`,
  `brcmfmac/firmware.c:617-675` (alt path), `:748-800` (ordem de
  tentativa). Dá para forçar com `brcm,board-type` no nó Wi-Fi
  (`of.c:85-87`), mas não é necessário.
- Busca no filesystem: `/lib/firmware/updates/...`, `/lib/firmware/...`
  (ou `firmware_class.path=`): `drivers/base/firmware_loader/main.c:474-486`.
  Parâmetro `alternative_fw_path` do módulo também existe
  (`brcmfmac/common.c:53-56`), útil se virar built-in via cmdline
  `brcmfmac.alternative_fw_path=...` — **INFERÊNCIA**, não testado.
- NVRAM (`.txt`) é **obrigatória** no caminho SDIO (só o `.clm_blob` é
  opcional): `brcmfmac/sdio.c:4440-4444`. Sem `.txt`, o probe falha
  depois de baixar o `.bin` — ou antes, conforme a ordem dos itens.

### 5.2 Mapeamento dos arquivos dela (só no aparelho/rootfs dela)

Instalar **localmente**, nunca versionar/publicar os blobs, a partir dos
arquivos já extraídos do aparelho dela:

| Origem (dela) | Tamanho | Destino no rootfs dela | Observação |
|---|---|---|---|
| `loco.bin` | 237124 B | `/lib/firmware/brcm/brcmfmac4329-sdio.bin` | candidato principal |
| `loco.txt` | 465 B | `/lib/firmware/brcm/brcmfmac4329-sdio.txt` | NVRAM; conferir se o parser aceita as chaves dela (ele ignora linhas inválidas/comentários: `brcmfmac/firmware.c:67-203`) |
| `loco-wapi.bin` | 240993 B | **não instalar** na 1ª tentativa | **INFERÊNCIA:** variante WAPI (padrão chinês); só testar se o `loco.bin` for recusado pelo chip, trocando o conteúdo do mesmo destino, um de cada vez |

Opcional, para deixar explícito que é desta placa (e não colidir com um
futuro firmware genérico 4329 no mesmo rootfs): usar os nomes
`brcmfmac4329-sdio.apple-n81.bin/.txt`, que são tentados primeiro
(§5.1). Recomendação de bring-up: começar pelos nomes canônicos
(mais fácil de conferir no log `using brcm/... for chip ...`,
`brcmfmac/firmware.c:826-828`) e migrar depois se quiser.

Se o chip se apresentar como `0x432f` e o patch da §4 criar basename
próprio, os destinos viram `brcmfmac432f-sdio.bin/.txt` — o conteúdo é o
mesmo `loco.*`, só muda o nome. **Não** renomear os originais em
`firmware privado (não incluído) `; copiar/renomear só na montagem do rootfs dela.

### 5.3 NVRAM e MAC

- **FATO:** `loco.txt` (465 B) tem chaves de calibração/board
  (`sromrev`, `vendid`, `devid`, `boardtype`, `boardrev`, `boardflags`,
  `xtalfreq`, parâmetros de PA/RSSI, `ccode`, `regrev`, `sd_gpout/val/dc`,
  `nvramver` etc.) e **não tem `macaddr`**. Não reproduzo valores aqui.
- **FATO:** sem MAC na NVRAM e sem `mac-address` no DT, o driver não
  injeta `macaddr=` (ele só injeta se `eth_platform_get_mac_address`
  achar MAC no DT: `brcmfmac/firmware.c:395-448`,
  `net/ethernet/eth.c:487-504`; e o `of.c:131` lê `mac-address` do nó
  Wi-Fi). Aí o MAC vem do que o firmware decidir (OTP/SROM do chip, se
  houver, ou padrão do firmware). **INFERÊNCIA:** pode vir um MAC válido
  do OTP, um MAC genérico repetido, ou zero — só o teste mostra
  (`ip link` após o probe).
- Plano, em ordem de preferência:
  1. Se o firmware devolver o MAC real do aparelho (conferir contra o
     MAC Wi-Fi que o iOS mostra nos Ajustes dela), não fazer nada.
  2. Se vier genérico/zero, colocar o MAC real dela como
     `mac-address = [xx xx xx xx xx xx];` no nó Wi-Fi do DTS **local**
     (não versionar o MAC dela em documento público) ou acrescentar
     `macaddr=...` só na cópia local do `.txt` no rootfs dela. O DT tem
     precedência: com MAC no DT, o parser **remove** o `macaddr` da
     NVRAM e injeta o do DT (`firmware.c:128-132,408-432`).
  3. Nunca inventar MAC aleatório permanente sem registrar; para teste
     descartável em RAM, MAC localmente administrado temporário via
     `ip link set dev wlan0 address ...` serve, se o driver aceitar.
- **FATO:** o parser acrescenta `boardrev=0xff` se faltar boardrev
  (`firmware.c:23,368-378`) — o `loco.txt` já tem `boardrev`, então não
  deve interferir. Chaves Apple-específicas desconhecidas tendem a ser
  ignoradas pelo firmware ou pelo parser; se o firmware recusar a NVRAM,
  o log do `brcmfmac` é a fonte, não chute.

## 6. Fragmento DTS/config proposto (comentado, NÃO aplicado)

Para uma fase futura, depois do primeiro boot em RAM com shell. Pressupõe
dois drivers que **ainda não existem** (GPIO e clock/PMGR do S5L8930);
sem eles, os phandles `&gpio`/`&pmgr` não resolvem e o fragmento não
compila — é proposital, para não fingir que está pronto. Alternativa de
bring-up sem esses drivers está nas notas após o fragmento.

```dts
/* TODO(wifi): fragmento PROPOSTO, nao aplicado, nao testado.
 * Pre-requisitos inexistentes hoje: driver GPIO S5L8930 (0xBFA00000)
 * e driver clock/PMGR (gate 36 = SDIO). Ver research/wifi-sdio.md. */
&soc {
	/* TODO: no gpio@bfa00000 (compatible a definir, ex.
	 * "apple,s5l8930-gpio"), interrupt-parent vic3 linha 20
	 * (IRQ global 0x74 do OpeniBoot), #gpio-cells = <2>. */
	/* TODO: no pmgr@bf100000 expondo clock do SDIO (gate 0x24)
	 * com taxa real da fonte (~51,3 MHz assumidos no OpeniBoot). */

	wifi_pwrseq: wifi-pwrseq {
		compatible = "mmc-pwrseq-simple";
		/* Reset SoC GPIO port0/pin6, ativo-baixo (INFERENCIA).
		 * TODO: confirmar numeracao no driver GPIO futuro
		 * (6 = port*8+pin, se a numeracao for linear). */
		reset-gpios = <&gpio 6 GPIO_ACTIVE_LOW>;
		post-power-on-delay-ms = <150>; /* espera do OpeniBoot */
		/* TODO: power enable desconhecido (LDO PMU? GPIO?
		 * trilho sempre ligado?). Sem isso pode nao enumerar. */
	};

	sdio0: mmc@80000000 {
		/* INFERENCIA: bloco HSMMC Samsung; se nao funcionar,
		 * compatible proprio + quirk no sdhci-s3c. */
		compatible = "samsung,s3c6410-sdhci";
		reg = <0x80000000 0x1000>; /* TODO: tamanho real do bloco */
		interrupt-parent = <&vic1>;
		interrupts = <6>; /* IRQ global 0x26 - 32 */
		clocks = <&pmgr /* TODO gate SDIO */>,
			 <&pmgr /* TODO fonte mmc_busclk.0 */>;
		clock-names = "hsmmc", "mmc_busclk.0";
		bus-width = <4>; /* TODO: comecar com <1> no 1o teste */
		non-removable;
		cap-sdio-irq;
		/* TODO: max-frequency conservadora no inicio,
		 * ex. <25000000> (OpeniBoot usa 20 MHz). */
		mmc-pwrseq = <&wifi_pwrseq>;
		/* TODO: vmmc-supply/vqmmc-supply quando houver PMU. */
		status = "disabled"; /* habilitar um teste por vez */

		#address-cells = <1>;
		#size-cells = <0>;

		wifi@1 {
			compatible = "brcm,bcm4329-fmac";
			reg = <1>;
			/* TODO: interrupts host-wake (GPIO desconhecido);
			 * sem ele, IRQ SDIO em banda. */
			/* TODO: mac-address real dela, so no DTS local,
			 * se o firmware nao devolver o MAC (secao 5.3). */
			/* TODO: clocks lpo 32,768 kHz, se existir fonte. */
		};
	};
};
```

Notas de bring-up sem os drivers novos (hacks de teste em RAM, nesta
ordem, um por vez):

1. `fixed-clock` de 51300000 para `hsmmc` e `mmc_busclk.0` (satisfaz o
   probe do `sdhci-s3c`; taxa é **CHUTE** herdado do OpeniBoot).
2. Ligar o gate 36 e pulsar o reset **antes** do kernel, pelo OpeniBoot
   (`sdio_setup`), e subir o kernel em seguida sem reset do aparelho.
   Se enumerar assim, o problema é só "quem liga gate/reset", não o host.
3. Só depois investir nos drivers GPIO/PMGR/PMU de verdade.

Config proposta para o build de teste (não aplicada; hoje tudo é `=m`
não compilado). Built-in evita depender de `modules_install`/depmod no
initramfs mínimo; custo é kernel maior — medir nos 256 MB:

```ini
# Wi-Fi SDIO built-in para teste em RAM (proposto)
CONFIG_CFG80211=y
CONFIG_MAC80211=y
CONFIG_BRCMUTIL=y
CONFIG_BRCMFMAC=y
CONFIG_BRCMFMAC_SDIO=y
# Host: ja =y hoje, manter; PIO primeiro se DMA falhar:
CONFIG_MMC=y
CONFIG_MMC_SDHCI=y
CONFIG_MMC_SDHCI_S3C=y
# CONFIG_MMC_SDHCI_S3C_DMA is not set   # variante de teste sem DMA
CONFIG_PWRSEQ_SIMPLE=y
CONFIG_RFKILL=y
# Debug util no bring-up:
CONFIG_MMC_DEBUG=y
# CONFIG_BRCMDBG=y   # verboso; so se precisar
```

## 7. Como testar após o primeiro boot (sem prometer funcionamento)

Pré-condição: primeiro boot em RAM estável, com shell e log (`dmesg`)
capturável, de preferência com rede pelo gadget USB para não depender do
Wi-Fi para depurar o próprio Wi-Fi. Cada etapa é um build/boot em RAM
separado; NAND intocada; reset duro volta ao iOS.

1. **Identificar o chip sem kernel novo (OpeniBoot):** rodar `sdio_setup`
   no OpeniBoot e guardar a saída: caps do host, OCR/CMD5, e
   principalmente `device manufacturer ID / product ID` do CIS
   (`plat-a4/sdio.c:517` imprime os dois). Isso decide a §4: product ID
   `0x4329` → caminho limpo; `0x432f` → patch de IDs. Se nem o OpeniBoot
   enumerar, o problema é power/reset/clock, não Linux.
2. **Host no kernel, sem Wi-Fi:** build de teste com o nó `mmc@80000000`
   (hack de clock fixo, `bus-width = <1>`, sem pwrseq), gate/reset via
   OpeniBoot antes do boot. Sucesso parcial = `mmc0` aparece, CMD5
   responde, `dmesg` mostra SDIO vendor/device e funções. Falhas
   esperadas: timeout de CMD5 (power/reset/clock), IRQ nunca chega
   (conferir VIC1/6), clock nunca estabiliza (taxa da fonte errada).
3. **brcmfmac + firmware local:** mesmo build + config da §6 +
   `loco.bin/loco.txt` renomeados no initramfs/rootfs dela (§5.2).
   Observar no `dmesg`: `using brcm/brcmfmac4329-sdio for chip ...`,
   download de firmware, criação de `wlan0`, MAC obtido. Falhas
   esperadas: `Unknown chip` (chip ID `0x432f` → §4), firmware não
   encontrado (nome/caminho), NVRAM recusada, timeout no F2.
4. **Scan antes de conectar:** com `iw`/`wpa_supplicant` adicionados ao
   rootfs de teste (não existem no initramfs atual), primeiro só
   `ip link set wlan0 up` + scan. Scan enxergando redes = RF/NVRAM
   minimamente certos. Só depois associar à rede dela e DHCP.
5. **Refinos, um por vez:** `bus-width = <4>`, DMA ligado, pwrseq/GPIO
   de verdade (sem depender do OpeniBoot), OOB wake, LPO, suspend/resume.
   Cada um pode quebrar; manter o último build que enumerou como
   referência.

Critérios honestos de parada: se o passo 1 não enumerar nem no
OpeniBoot, parar e mapear power/PMU (device tree do iOS) antes de
escrever driver; se enumerar no OpeniBoot mas nunca no kernel com
gate/reset garantidos, o glue `sdhci-s3c` não basta e vira trabalho de
glue próprio/quirk — estimar de novo nessa hora, sem promessa prévia.

## 8. Fontes principais

- OpeniBoot plat-a4: `includes/hardware/sdio.h`, `sdio.c`, `gpio.c`,
  `clock.c`, `interrupt.c`, `pmu.c`, `a4.c` (linhas citadas no texto).
- Kernel fork: `drivers/mmc/host/sdhci-s3c.c`, `drivers/mmc/host/sdhci.c`,
  `drivers/mmc/core/pwrseq_simple.c`,
  `drivers/net/wireless/broadcom/brcm80211/brcmfmac/{bcmsdh,chip,sdio,of,firmware,feature}.c`,
  `arch/arm/boot/dts/samsung/s5l8930.dtsi` + DTS n90/n81,
  `Documentation/devicetree/bindings/net/wireless/brcm,bcm4329-fmac.yaml`.
- Projeto: `docs/build-status.md`, `build/kernel.config`,
  `build/dts/s5l8930-apple-n81.dts`, `firmware privado (não incluído) ` (só
  nomes/tamanhos), `src/n72-linux/docs/hardware/wireless-and-pmu.md`
  (referência de outro aparelho, não transplantar valores).
