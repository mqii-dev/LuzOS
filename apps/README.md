# Apps da v8 do LuzOS (Frente B)

Módulos C integráveis à UI v5 (640×960, A4/256 MB), no padrão do
`term_v7`: desenho por callbacks (`src/luz_draw.h`), entrada por
`key`/`touch`/`tick`, zero dependências além da libc POSIX.
**Tudo host-side**: touch e áudio ainda **não** foram provados no
iPod; cada dependência está rotulada abaixo e nas próprias telas.
A UI v5 não foi tocada; integração em `INTEGRATION.md`.
Nenhum kit foi montado e nada foi postado.

## Estado de cada app

| App | O que faz de verdade | Depende de |
|---|---|---|
| Calculadora (`app_calc`) | Expressões `+ - * / % ^ ( ) sqrt pi`, histórico, toque + setas | touch p/ digitar tocando |
| Notas (`app_notes`) | Lista/cria/edita/salva `.txt` em pasta, apaga com confirmação, teclado na tela c/ acentos | touch p/ digitar; rootfs gravável p/ persistir |
| Relógio (`app_clock`) | Alarme persistido em arquivo, cronômetro c/ voltas, timer c/ barra | som do alarme/timer = áudio CS42L59 (hoje só visual) |
| Leitor (`app_reader`) | TXT e EPUB simples (ZIP+inflate próprios, container/OPF/spine, XHTML→texto), paginação, fonte A-/A+, marcador `.luzpos` | imagens internas do EPUB fora (só texto, rotulado) |
| Snake (`app_games`) | Jogável: deslize ou setas, comida, recorde, velocidade crescente, pausa/fim/reinício | touch p/ deslize (setas funcionam) |
| Quebra-blocos (`app_games`) | Jogável: arrastar raquete ou setas, 6×8 tijolos, vidas, níveis, pausa | idem |
| Arquivos (`app_files`) | Navega pastas (pastas 1º, tamanhos), abre TXT/EPUB no Leitor, abre imagem PPM/BMP/PNG (decoder PNG próprio), apaga e renomeia **com confirmação** (renomear c/ teclado na tela) | escrita real = rootfs gravável; sem lixeira nesta versão (avisado na tela) |
| Música (`app_music`) | Biblioteca MP3 recursiva, ID3v1/v2, duração por frames MPEG, fila, aleatório, repetir (fila/uma), tela de reprodução | **reprodução**: motor externo `mpg123`/`ffmpeg` no PATH (detectado, não embutido) **+** driver de áudio CS42L59 não provado — a UI diz isso em vez de fingir que toca |
| Gravador (`app_recorder`) | **Só UI honesta** "aguardando áudio", botão desabilitado, lista `.wav` existentes | microfone = codec CS42L59 (I2C/I2S), driver inexistente ainda; nada é gravado |

Base compartilhada: `luz_draw.h` (interface/paleta/botões),
`luz_kb` (teclado na tela), `luz_zip` (ZIP + inflate RFC 1951
próprios, usados por EPUB e PNG), `luz_adapter_v5.h` (liga o
`Canvas` da v5 aos módulos; compile-provado pelo harness).

### Sobre o motor de decodificação MP3

Escrever um decoder MPEG Layer III correto do zero não é viável
com segurança nesta frente, então **não** há decoder embutido.
O que existe e foi testado: parser ID3/frames completo e detecção
+ uso de motor externo (`ffmpeg` no host decodificou um MP3 real
para 352.800 bytes de PCM no smoke; `mpg123`/`ffmpeg` têm pacotes
Alpine ARMv7). Mesmo com motor, o som no iPod depende do driver
CS42L59. Caminho futuro avaliado: vendorizar **minimp3** (CC0,
arquivo único, leve p/ ARMv7) após auditoria de licença — decisão
do coordenador/mantenedora, não incluído aqui.

## Build, testes e previews

```sh
make test     # fixtures (EPUB/PNG/PPM/notas + MP3 via ffmpeg) + 51 testes
make preview  # 16 PNGs 640x960 em preview/
make arm      # ARMv7 estático (arm-linux-gnueabihf, mesmos flags do ui-test)
make check    # tudo
```

- Testes: **51/51** no host (calculadora, notas salvar/apagar c/
  confirmação, alarme/cronômetro/timer c/ tempo falso, TXT+EPUB,
  snake comer/morrer, quebra-blocos tijolo/vida, arquivos
  abrir/renomear/apagar, música ID3/fila/decode real, gravador).
- ARM: `build/test_apps-arm` e `build/preview_main-arm` compilam e
  linkam estáticos (ELF ARM EABI5, ~450 KB). **Não executados**:
  não há qemu-arm neste ambiente nem teste no aparelho.
- Previews em `preview/01..16-*.png`, renderizados pelo harness
  com a fonte/paleta da UI v5 sobre dados de demonstração
  (`fixtures/make_fixtures.py`, pasta `/tmp/luz-v8-demo`).

## Pastas e arquivos

```
src/         módulos (app_*.c/h, luz_draw.h, luz_kb, luz_zip, adaptador)
tests/       test_apps.c (smoke/testes host)
preview/     preview_main.c + font_glyphs.inc (extraído da v5) + PNGs
fixtures/    make_fixtures.py (dados demo; MP3 gerados no Makefile)
INTEGRATION.md  como ligar na cópia de trabalho da UI
```

Dados no aparelho (via `LUZ_HOME`): `notas/`, `musica/`,
`gravacoes/`, `relogio.cfg`, marcadores `.luzpos` ao lado dos
livros. No initramfs atual tudo isso é volátil; persistência
depende do rootfs gravável (etapa futura, fora desta frente).
