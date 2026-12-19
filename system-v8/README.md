# LuzOS v8.0 — frente C (sistema)

Wi-Fi pela interface, brilho real, loja local de temas/wallpapers,
backup exportável de configurações e relatório de diagnóstico em um
toque. Tudo **host-side, com mocks e testes**: nada disto foi provado
no iPod ainda (kit v7.2 não testado; touch/Wi-Fi/brilho seguem sem
prova no aparelho). Nenhum kit foi montado e nada foi postado.

## Estado honesto por item

| Item | Feito e testado no host | Depende de (não provado) |
|---|---|---|
| 1. Wi-Fi pela interface | Varredura via `iw` (parser testado com fixture + mock-bin), lista com sinal/segurança, senha no teclado na tela, conexão via `wpa_supplicant`+`udhcpc` (máquina de estados sem travar a UI), rede salva (só PSK derivado) e reconexão automática no boot | Driver SDIO/brcmfmac enumerar `wlan0` e associar de verdade; touch p/ tocar nas linhas (botões Volume/setas já navegam) |
| 2. Brilho real | Escreve em `/sys/class/backlight/<dev>/brightness` mapeando %→raw, confere lendo de volta; slider da central de controle ligado; sem device, fallback honesto rotulado "SIMULADO" (dim por software da v5) | Existir driver de backlight no n81ap (hoje não há device conhecido; a tabela de backlight da extração ainda não virou driver) |
| 3. Loja de temas | Catálogo local com 6 temas (4 com wallpaper PPM 320×480, 2 gerados), aplicar sem reiniciar, exportar/importar pacote `.luztema` (arquivo único, CRC, anti-adulteração) | Nada de hardware; catálogo online fica p/ quando houver rede provada |
| 4. Backup | `.luzbackup` arquivo único: settings + temas instalados + wallpapers (+ redes salvas, opcional `--sem-wifi`), importar restaura | Persistência: no initramfs RAM o estado some no reboot; backup é justamente a ponte até haver armazenamento |
| 5. Diagnóstico | Um toque (app Sistema ou `luzsys diagnostico`) gera `.txt` com dmesg, rede, inputs, bateria, versão, mounts, settings; MAC mascarado, senha/PSK nunca entram | Meio de enviar o arquivo (USB gadget/Wi-Fi ainda não provados); bateria depende de driver PMU |

Limites assumidos, de propósito:

- **WPA3 puro (SAE) é recusado** com explicação: o `wpa_supplicant`
  exigiria guardar a senha em texto. WPA2 e modo misto WPA2/WPA3
  funcionam via PSK derivado (PBKDF2-HMAC-SHA1, igual ao
  `wpa_passphrase`, conferido contra vetor conhecido).
- A senha digitada **nunca é gravada**: `wifi-saved.conf` (0600) guarda
  só o PSK derivado. Quem lê esse arquivo (ou um backup com Wi-Fi)
  entra nas redes — tratar como segredo.
- Pacotes `.luztema`/`.luzbackup` têm CRC (detecta corrupção/
  adulteração acidental), **não** são criptografados nem assinados.

## Arquitetura

```
src/luzsys.h/.c     biblioteca de sistema (sem dependência além da libc)
src/luzsys_cli.c    CLI `luzsys` (scripts de init, terminal, testes)
ui/n81_ui_v8.c      UI v8 = cópia da v5 + patch (a v5 não é tocada)
ui/luz_v8_state.inc estado/ações v8 dentro da UI
ui/luz_v8_screens.inc telas Wi-Fi / Loja / Sistema / teclado de senha
ui/luz_v8_keys.inc  teclas e toque dessas telas
catalog/            loja local (6 temas + wallpapers/)
scripts/            autoconectar, diagnóstico, instalar num rootfs
tests/              unitários + mock-bin (iw/wpa/udhcpc/ip/dmesg falsos)
preview/            PNGs das telas (mock)
tools/              patch v5→v8 e gerador dos wallpapers do catálogo
```

A UI v8 regenera de forma determinística da v5:
`make ui-v8` (copia `../ui-test/src/n81_ui_v5.c` e aplica
`tools/apply_ui_v8_patch.py`, âncoras verificadas; hash idêntico ao
arquivo entregue). Hash da v5 conferido antes/depois: intacta.

Estado em `/var/lib/luzos` (`settings.conf`, `wifi-saved.conf`,
`temas/`, `wallpapers/`, `exportados/`, `importar/`,
`diagnosticos/`, `run/`). Variáveis: `LUZOS_STATE_DIR`,
`LUZOS_CATALOG_DIR` (padrão `/usr/share/luzos/catalogo`),
`LUZOS_WIFI_IFACE` (padrão `wlan0`), `LUZOS_ROOT_PREFIX` (sysfs falso
nos testes), `LUZOS_MOCK=1` (Wi-Fi simulado determinístico).

## Como testar no host

```sh
make check        # build host+ARM, 68 verificações, previews
make test         # só os testes (mocks + sysfs falso)
make preview      # regenera preview/*.png

# CLI com Wi-Fi simulado
LUZOS_CATALOG_DIR=$PWD/catalog ./build/luzsys --mock wifi scan
LUZOS_CATALOG_DIR=$PWD/catalog ./build/luzsys --mock wifi conectar CasaDaTati senha-certa-123
./build/luzsys --mock temas listar
./build/luzsys diagnostico /tmp/diag.txt

# UI simulada (teclas e toque)
LUZOS_CATALOG_DIR=$PWD/catalog ./build/n81-ui-v8 --mock --screen app:8 \
  --keys enter,type:senha-certa-123,enter --out /tmp/wifi.png
LUZOS_CATALOG_DIR=$PWD/catalog ./build/n81-ui-v8 --mock --screen app:10 \
  --keys down,down,down,down,enter,e --out /tmp/loja.png
```

Nos apps: Wi-Fi — setas/Volume escolhem, Enter conecta (abre o
teclado de senha se precisar), `R` busca, `F` esquece, toque na linha
selecionada conecta; Loja — Enter aplica, `E` exporta `.luztema` p/
`exportados/`, `I` importa o mais novo de `importar/`, `W` alterna
wallpaper (herdado da v5); Sistema — Enter executa
Diagnóstico/Backup/Restaurar. Central de controle: tile Wi-Fi liga/
desliga de verdade (radio + reconexão), slider de brilho escreve no
sysfs quando existe device e rotula "SIMULADO" quando não existe.

## Builds verificadas

- Host x86-64: `build/luzsys`, `build/n81-ui-v8` (warnings apenas os
  dois já existentes na v5).
- ARMv7 estático (initramfs Alpine): `build/luzsys-arm` (442 KB),
  `build/n81-ui-arm-v8` (532 KB), `arm-linux-gnueabihf-gcc
  -march=armv7-a -mfpu=neon -mfloat-abi=hard -static`. Sem qemu-arm
  neste host: verificação ARM é compilar+linkar estático, não execução.
- Testes: 68 verificações, 0 falhas (`tests/run_tests.sh`): parser do
  `iw` (dedupe, aberta/WEP/WPA2/WPA3/mista, oculta), PBKDF2 contra
  vetor, mock completo (senha errada não salva, certa salva sem gravar
  senha, reconexão, esquecer, radio), caminho real via mock-bin
  (`iw`/`wpa_supplicant`/`wpa_cli`/`udhcpc` falsos no PATH, conf com
  PSK 0600), backlight em sysfs falso (50%→raw 128/255, 1% não apaga)
  e ausência honesta, loja aplicar/exportar/importar + pacote
  adulterado recusado, backup com/sem Wi-Fi + restauração, diagnóstico
  com MAC mascarado e sem senha/PSK.
- Previews conferidas visualmente: `preview/wifi-v8.png`,
  `wifi-senha-v8.png` (teclado), `wifi-conectado-v8.png` (SALVA/
  CONECTADO + IP + arcos na status bar), `loja-v8.png`,
  `sistema-diagnostico-v8.png`, `central-controle-v8.png`
  (BRILHO (SIMULADO) rotulado).

## Integração num kit futuro (coordenador)

Não montado aqui, por instrução. Quando for a hora:

```sh
make arm
scripts/instalar-no-rootfs.sh /caminho/do/initramfs-root
# instala /usr/bin/n81-ui (v8), /usr/bin/luzsys, catálogo em
# /usr/share/luzos/catalogo e avisa se iw/wpa/udhcpc/ip faltarem
# (no initramfs v7.2 já existem: usr/sbin/iw, sbin/wpa_*, udhcpc, ip)
```

E no init, após subir a UI (ou antes, tanto faz — a UI também tenta):
`luzos-autoconectar` (sai sem erro se não houver `wlan0`/rede salva).
A UI no `--fb` já chama `v8_init()` + reconexão se `wifi_ligado=1`.

Ordem de prova sugerida no aparelho, quando a v7.2/v8 for testada:
1. `wifi-test` (já existe) → `wlan0` existe? scan enxerga?
2. App Wi-Fi: buscar → conectar na rede dela → IP aparece?
3. Reboot → reconectou sozinho? (estado em RAM: só se o kit
   preservar `/var/lib/luzos` ou via backup importado)
4. Slider de brilho: continua "SIMULADO" até haver driver de
   backlight — esperado, não é regressão.
5. Sistema → Diagnóstico → enviar o `.txt` gerado.

## Formatos

Pacote arquivo-único `LUZPK1`: cabeçalho, entradas
`F <nome_len> <tamanho> <crc32>` + nome + dados, `END`. Nomes
restritos (sem `..`, sem absoluto), tetos de tamanho, CRC conferido.
`.luztema` = `tema.json` + `wallpaper.ppm` (opcional) + `meta.txt`.
`.luzbackup` = `meta.txt` + `settings.conf` + `wifi-saved.conf`
(opcional) + `temas/*.json` + `wallpapers/*.ppm`. Importação recusa
arquivo inesperado/adulterado sem gravar nada parcial do item ruim.
