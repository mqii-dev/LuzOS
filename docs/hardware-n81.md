# Extração v7 — achados do device tree real do n81 (2026-12-18)

Fonte: `extração privada do device tree (não incluída)` (device tree completo
do iOS via idevicediagnostics, 243961 B) + `ioregistry-completo.txt` +
`info-aparelho.txt`. O `ioreg-ios.txt` do Drive veio vazio (0 B) e o firmware
Bluetooth `.hcd` ainda NÃO foi extraído. Nada aqui contém MAC, serial ou
calibração despejada: esses dados são privados do aparelho de teste e ficam
fora de qualquer fork/pacote compartilhável.

## Como decodificar `function-*` (fato, verificado nos botões)

Formato: `<phandle BE32> <tag 4 chars invertida> <payload>`.
Tags vistas: `OIPG`="GPIO", `pmuL` (LDO do PMU), `STAT`, `bklE`, `swiB`,
`ARST` (reset PMGR), `clkG/pwrG`, `lcdE`, `accP/accR/accA`, `CHRG`, `DMON`.

Payload GPIO (8 bytes): `[pino, porta, 0, 0, modo, ativo, ?, ?]`
- Índice linear = porta*8 + pino. Conferido: botões porta 0 pinos 0–3
  (menu/hold/volup/voldown), reset Wi-Fi porta 0 pino 6 = GPIO 6 (igual ao
  OpeniBoot), CS touch porta 6 pino 1 = GPIO 49, reset touch porta 2 pino 4
  = GPIO 20.
- modo: 0=entrada (botões, ALS), 1=saída, 2=função alternativa (TX/RTS UART).
- ativo: nível ativo inferido (reset=0 ativo-baixo; CS/wake=1). INFERÊNCIA.
- byte 6 =1 nos SCL/SDA de I2C (open-drain? INFERÊNCIA); byte 7 =2 no
  clock_enable do touch e nos GPIOs de câmera (drive strength? INFERÊNCIA).

Payload `pmuL` (4 bytes): `[id_do_LDO, valor, 0, 0]`, phandle = PMU
`pmu,d1815` em i2c0@3200000 endereço 0x74 (0xE8 em 8 bits). O segundo byte
(2 ou 3) provavelmente é índice de tensão/tipo — INFERÊNCIA, não escrever no
PMU sem mapear o registrador antes.

## Mapa decodificado (fato salvo onde marcado)

### Touch — spi1@2100000 (0x82100000), multi-touch@0, compatible multi-touch,n18
- IRQ GPIO 0x15 = 21 (porta 2 pino 5, ATN), interrupt-parent = GPIO.
- enable_cs: GPIO porta 6 pino 1 = 49, saída, ativo 1.
- reset: GPIO porta 2 pino 4 = 20, saída, ativo 0.
- power_ldo: PMU LDO 10 (valor 2).
- clock_enable: phandle PMU, tag GPIO, payload [0,0,0,0,1,1,0,2] — GPIO0 do
  PMU como clock de referência (bate com o driver apple-n81-touch.c).
- multi-touch-calibration: 1024 B presente. Extraída para
  `arquivo privado de calibração (não incluído)` (privada) e incluída só no initramfs privado de teste como
  `lib/firmware/apple/n81-touch-cal.bin`.
- reg do nó traz ainda valores de SPI (0x7c000000 etc.) não decodificados.

### Bluetooth — uart1@2600000 (0x82600000), compatible bluetooth,n88
- vendor-id 0x05ac, product-id 0x129e (LE), transport-speed 3000000,
  coex=2, transport-encoding=3.
- bt_reset: GPIO porta 1 pino 0 = 8, saída, ativo 0.
- bt_wake: GPIO porta 0 pino 7 = 7, saída, ativo 1.
- UART1: tx GPIO porta 6 pino 6 (modo 2), rts porta 0 pino 7 (modo 2) —
  atenção: rts e bt_wake caem no mesmo pino físico (porta 0 pino 7);
  provavelmente o bt_wake reaproveita o RTS. INFERÊNCIA.
- Sem `.hcd`: Bluetooth fica degradado/desligado na v7, sem travar o boot.

### Wi-Fi — sdio@0, 0x80000000, IRQ 0x26 (VIC1 linha 6)
- device_reset: GPIO porta 0 pino 6 = 6, saída, ativo 0 (igual OpeniBoot).
- clock-gates=0x30?? (bytes 30 00 00 00, LE=0x30) e clock-ids LE=0x129 —
  ATENÇÃO: difere do gate 0x24 assumido na v5/v6 a partir do OpeniBoot.
  Não trocar sem teste: registrar os dois e conferir no boot v7 qual gate
  está ligado (diag). Fato: o DT diz 0x30; o OpeniBoot usa 0x24.
- tx-calibration-2.4: 8 B (privado). bcom.* params presentes (coex etc.).
- SDIO product info do aparelho: P=N81 m=2.2 — módulo 2.2.

### Áudio — i2c0 0x4A audio-control,cs42l59 + i2s0@4500400 audio-data,cs42l59
- spkr_mute: GPIO porta 1 pino 20?? — payload [1,20,...]: pino 1 porta 20
  = linear 161 (porta 20 existe: #gpio-ports=0x16=22). Saída, ativo 0.
- int_mic_power: PMU LDO 7 (valor 2). IRQ GPIO 0x0b=11.
- lineout2a-spkr, mic1-intmic, mic2-extmic presentes; spkr-gain-db [0,-8].
- Sem driver de barramento I2C S5L8930 nem ASoC CS42L59 na árvore: áudio
  fica documentado, fora do boot v7 (nó disabled no fragmento).

### Sensores — i2c2@3400000 (0x83400000)
- accelerometer,lis331dlh @0x19, IRQs GPIO 0x24 e 0x26, orientação presente,
  calibração de sensibilidade 40 B (privada).
- gyro,ap3gdl @0x68 e gyro1 @0x6A (dois nós, mesmo IRQ GPIO 0x21/0x05),
  tabelas de calibração (privadas). INFERÊNCIA: um dos dois é variante não
  populada; só o ACK no barramento diz qual.
- als,tsl2581 @0x49, int_status GPIO porta 4 pino 5 = 37, entrada.
- I2C2: scl porta 10 pino 0, sda porta 9 pino 7 (modo saída, byte6=1).
  I2C0: scl porta 9 pino 4, sda porta 9 pino 3.
- Drivers IIO ST existem na árvore (st_accel/st_gyro como módulo), mas sem
  barramento I2C S5L8930 não sondam. Fora do boot v7.

### Botões / backlight / PMU / outros
- buttons: menu GPIO0, hold GPIO1, volup GPIO2, voldown GPIO3 (entrada);
  wake via PMU STAT 0x80 (menu) e 0x81 (hold).
- backlight: backlight-id 11, tabela 1024 B + marketing 68 B (privadas),
  enable via PMU (bklE), update via SWI (swi@3F600000, swiB). Sem escrita
  no PMU/SWI na v7: backlight segue como o OpeniBoot deixou.
- lcd (pinot): lcd_ldo PMU LDO 15 (valor 3), reset GPIO porta 2 pino 6 = 22.
- PMU: keepact GPIO porta 2 pino 3 = 19; panic_reset via watchdog.
- gpio@3FA00000: #gpio-ports=22, #interrupt-groups=6, IRQ 0x74.
  (ngpio 176 assumido = 22 portas × 8 — consistente.)
- pmgr@3F100000, vic@3F200000 (4 VICs PL192), spi0@2000000 cs porta5 pino5,
  uart0 tx porta17 pino7, uart2 (debug) tx porta7 pino2 / rts porta7 pino4.

## O que a v7 faz com isso

1. **Touch ligado de verdade**: na config da v6 o driver estava DESLIGADO
   (`CONFIG_TOUCHSCREEN_APPLE_N81 is not set`) — causa provável do toque
   morto na v6. A v7 liga o driver (built-in) e inclui a calibração real
   de 1024 B no initramfs privado. Pinos/LDO/clock do driver já batiam com
   a extração (20/21/49, LDO10, PMU GPIO0). NÃO provado até bootar.
2. Wi-Fi: mantém o desenho v6 (gate 0x24) e registra a divergência 0x30
   do DT para conferir no diag; reset GPIO6 confirmado pela extração.
3. Bluetooth: nó documentado (UART1, reset GPIO8, wake GPIO7, 3 Mbaud),
   desligado sem `.hcd`, sem travar boot.
4. Áudio/sensores/backlight: documentados acima; dependem de barramento
   I2C S5L8930 + escrita PMU mapeada — próxima frente, fora deste boot.
5. UI v4 (terminal/Spotify) + wallpaper padrão noite-violeta (tema aurora)
   no initramfs; botões/USB como na v6.

## Falta / só o próximo boot prova
- `.hcd` do Bluetooth (extração SSH pendente) e ioreg-ios.txt vazio.
- Touch responder (frames EA/EB, 4 cantos), Wi-Fi enumerar (gate 0x24 vs
  0x30), ping USB 172.16.1.1, botões na UI.
- Barramento I2C S5L8930 para áudio/sensores/PMU com segurança.

Nota: `ioregistry-completo.txt` (45505 B) traz só a raiz do IORegistry com
diagnósticos de classes (children vazio) — confirma os drivers do iOS
(AppleCS42L59Audio, AppleD1815PMU*, AppleARMBacklight, AppleAP3GDL), mas
não traz a árvore de serviços. O device tree completo é o
`calibracao-touch.txt`.
