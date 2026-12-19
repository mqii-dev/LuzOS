# Firmware: extraia do SEU aparelho (não redistribuímos)

O LuzOS precisa de arquivos proprietários da Apple/Broadcom que **não**
podem ser redistribuídos. Cada pessoa extrai do próprio iPod/IPSW e
coloca localmente, fora do git (o `.gitignore` já bloqueia).

| Arquivo | Para quê | De onde sai |
|---|---|---|
| `iBSS.n81ap` (versão do iOS **4.1** — a ferramenta de boot espera essa, não a do 6.1.6) | subir o OpeniBoot via DFU | `Firmware/dfu/iBSS.n81ap.RELEASE.dfu` do IPSW do iPod4,1 |
| `loco.bin` / `loco.txt` | firmware/NVRAM do Wi-Fi BCM4329 | `/usr/share/firmware/` do iOS (jailbreak + OpenSSH), leitura apenas |
| `N81.mtprops` | firmware do controlador de touch | idem, no iOS |
| calibração de touch (1024 B) | toque cair no lugar certo | device tree via `idevicediagnostics ioreg IODeviceTree multi-touch` (libimobiledevice) — é dado do **seu** aparelho, não compartilhe |
| `.hcd` do Bluetooth | firmware do BT | `/usr/share/firmware/` do iOS (ainda não extraído no projeto) |

Regras: extração somente leitura, nada escrito no aparelho; testes em
RAM primeiro (Power+Home volta ao iOS intacto); nunca commite esses
arquivos — rode `tools/verificar-sem-blobs.sh` antes de qualquer push.
