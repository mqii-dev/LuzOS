# Preparação de drivers — Linux no iPod touch 4 (n81ap)

Auditoria e esqueletos preparados em 2026-12-13, a pedido do projeto
("Começa a preparar os drivers": tela, touch, Wi-Fi, Bluetooth).

**Estado honesto:** nenhum driver novo funciona, nada foi testado no
aparelho, o primeiro boot em RAM ainda não aconteceu. Nada aqui foi
aplicado à árvore principal do kernel nem ao kit de primeiro boot
(`build/boot-kit/`, zImage e initramfs intactos). Firmwares
proprietários extraídos do aparelho dela ficam em
`../firmware privado (não incluído) `, fora daqui, sem redistribuição.

Detalhes com fontes arquivo:linha e marcação FATO/INFERÊNCIA/CHUTE:
`research/display.md`, `research/touch.md`, `research/wifi-sdio.md`,
`research/bluetooth-plataforma.md` (1.948 linhas no total).

## Matriz por subsistema

| Subsistema | Existe hoje | Falta | Próximo passo | Como testar (pós-1º boot RAM) |
|---|---|---|---|---|
| **Tela** | `simple-framebuffer` + `simpledrm` (`DRM_SIMPLEDRM=y`), fbcon. Timings n81 sólidos no OpeniBoot: 640×960, 51,3 MHz, 60 Hz, DSI 3 lanes | Driver CLCD/DSI/painel/backlight S5L8930 (não existe); clocks/pinctrl/GPIO/PMU do SoC. **Crítico:** scanout do OpeniBoot é `memalign` no heap, não endereço fixo — `simplefb@0xf700000` é chute e provavelmente não coincide; reserved-memory não protege o buffer real | Rodar `clcd_dump` no oibc **antes** de bootar o Linux e anotar `DISPLAY_PIPE+0x4044` (endereço físico real de scanout; DISPLAY_PIPE `0x89000000`, CLCD `0x89200000`, DSIM `0x89500000`) | Separar diagnóstico: ping no gadget USB prova kernel vivo mesmo com tela congelada; `dmesg`, `/proc/iomem`, padrão em `/dev/fb0` |
| **Touch** | Subsistema input/evdev; firmware `N81.mtprops` extraído (N1F55,1, Constructed Firmware 53.196 B, blob privado). Nenhum driver da árvore serve (appletouch/bcm5974 = USB, zforce = Neonode I2C, apple_z2 = Touch Bar) | Driver de protocolo novo; barramento/GPIOs não confirmados; calibração dela (`MtCl`) ainda não extraída; GPIO/pinctrl/clock do A4 | Confirmar bus/GPIOs via device tree/ioreg do iOS dela; protocolo provável = SPI + ATN/IRQ + upload de firmware, mas geração N1 pode diferir do Zephyr2/Z2 — não copiar valores | Etapas em RAM: observação passiva → GPIO → SPI cru → ATN → upload com ACK logado → frames crus → `input_mt`. Skeleton em `skeletons/apple-zephyr-touch/` (probe retorna `-ENODEV` de propósito) |
| **Wi-Fi** | `brcmfmac` suporta BCM4329 SDIO (ID/chip `0x4329`), compatible `brcm,bcm4329-fmac`; firmwares `loco.bin`/`loco.txt` extraídos. Host SDIO mapeado no OpeniBoot: `0x80000000`, IRQ `0x26`, gate `0x24`, reset GPIO port0/pin6; layout SDHCI+Samsung → inferência forte de que `sdhci-s3c` (`=y`) serve | Nó DTS SDIO/Wi-Fi; GPIO/pinctrl/clock/PMU para ligar gate/reset/power; power-enable e host-wake desconhecidos; `BRCMFMAC=m` e módulos não compilados; suporte a `0x432f` não existe (devid do NVRAM não prova ID do hardware) | No OpeniBoot, `sdio_setup` para ler CIS manufacturer/product ID e confirmar 4329 vs 432f antes de qualquer patch | CIS → host sem Wi-Fi → brcmfmac + firmware local (`loco.bin`→`brcm/brcmfmac4329-sdio.bin`, `loco.txt`→`.txt`, só no rootfs dela) → scan |
| **Bluetooth** | `hci_bcm`/`btbcm` serdev, compatible `brcm,bcm4329-bt`; UART0 no DTSI (`0x82500000`, IRQ `0x16`) com driver Samsung/Apple | `BT=m`/`HCIUART=m`, módulos não compilados; `.hcd` ainda não extraído (nome do iOS desconhecido; kernel procura `brcm/<HW>.apple-n81.hcd` etc.); **qual UART liga ao combo BT é desconhecido**; GPIOs wake/shutdown | Terminar a listagem `/usr/share/firmware` e extrair o `.hcd`; confirmar UART/GPIOs via iOS/OpeniBoot | HCI cru na UART candidata, subversão lida define nome do `.hcd`; sem patch, kernel loga e continua sem firmware |
| **Plataforma** (base de todos) | VICs PL192 ×4, timer, UART, USB gadget — é o que o DTSI tem (110 linhas) | **Driver GPIO/pinctrl S5L8930** (bloco `0xBFA00000`, IRQ `0x74`), clock-gates PMGR (`0xBF100000`), I2C (`0x83200000..`), SPI (base certa é `spi-apple` Asahi com quirk, não `spi-s3c64xx`), PMU. Botões Home/Hold/Vol = GPIO 0–3 ativo-baixo, mas sem GPIO não ligam | Escrever GPIO/pinctrl + clock-gate mínimos a partir do modelo do OpeniBoot plat-a4 — é o gargalo comum de touch/Wi-Fi/BT/botões | Ler/escrever um GPIO inofensivo e conferir IRQ de botão nos logs, tudo em RAM |

## Arquivos desta pasta

- `research/display.md` · `research/touch.md` · `research/wifi-sdio.md`
  · `research/bluetooth-plataforma.md` — auditorias completas.
- `dts/n81-drivers-fragment.dtsi` — nós propostos, todos
  `status = "disabled"`, endereços do OpeniBoot onde há fato, TODOs
  onde não há. Não aplicado.
- `config/n81-drivers.config` — fragmento proposto (built-in para
  teste em RAM, pois o initramfs não carrega módulos). Não aplicado.
- `skeletons/apple-zephyr-touch/` — skeleton C + Makefile de módulo
  externo; compila o `.o`, probe falha de propósito.
- `patches/0001-input-touchscreen-apple-zephyr-touch-skeleton.patch`
  — mesmo skeleton como patch revisável; **não aplicado**.
- `VERIFICACAO.md` — o que foi verificado de verdade e o que falhou.

## Ordem sugerida (próximos 3 passos)

1. **Primeiro boot em RAM** (iBSS do IPSW dela + pendrive Linux live),
   com `clcd_dump` no oibc antes do salto para medir o framebuffer
   real. Sem shell/logs, driver é chute.
2. **Plataforma mínima:** GPIO/pinctrl + clock-gates PMGR do S5L8930
   a partir do OpeniBoot, testando botão/GPIO inofensivo em RAM.
3. **Um subsistema por vez**, na ordem Wi-Fi (host SDIO + CIS) →
   Bluetooth (UART + `.hcd`) → touch (SPI cru) → tela própria
   (CLCD/DSI), sempre RAM-only e com critério de parada por etapa
   nos `research/*.md`.
