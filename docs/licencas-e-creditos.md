# Licenças e créditos

## Código nosso (aprovado pela mantenedora em 2026-12-18)
- Drivers/kernel (`drivers/`, `kernel/`): **GPL-2.0** (o driver de touch já
  traz `SPDX-License-Identifier: GPL-2.0`, compatível com o kernel).
- Interface/temas/artes (`ui/`, `themes/`, `wallpapers/`, `assets/`): **MIT**.
- Arquivos `LICENSE`, `LICENSES/GPL-2.0.txt` e `LICENSES/MIT.txt` aplicados no pacote.

## Terceiros (não copiados aqui; clone + patches)
| Projeto | Uso | Licença | Fonte pinada |
|---|---|---|---|
| Linux (fork archeYR, branch `apple-n90`) | kernel 6.17-rc1 + suporte S5L8930 | GPL-2.0 | github.com/archeYR/linux @ `8e79d535d` |
| OpeniBoot (fork archeYR) | bootloader que sobe o kernel em RAM | GPL-2.0 | github.com/archeYR/openiBoot @ `0e6178b` |
| OpeniBoot/OiBC/syringe (iDroid/Chronic-Dev) | ferramentas de host/DFU | GPL | github.com/iDroid-Project, github.com/Chronic-Dev/syringe @ `af0d999` |
| n72-linux | referência do port do iPod touch 2 | GPL | github.com/n72-linux/n72-linux @ `2d92a02` |
| Alpine Linux | base do sistema (minirootfs ARMv7) | licenças próprias por pacote | alpinelinux.org |
| librespot | motor Spotify Connect (planejado, não incluído) | MIT | github.com/librespot-org/librespot |

Apple, iPod e Spotify são marcas dos respectivos donos; este projeto não
é afiliado a eles. Nenhum firmware proprietário é redistribuído.
