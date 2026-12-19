# Integração dos apps v8 na UI v5 (sem quebrar a v5)

A UI atual (`../ui-test/src/n81_ui_v5.c`) **não foi modificada**.
Os apps são módulos no mesmo padrão do `term_v7`: não conhecem
framebuffer/evdev/fonte; desenham por callbacks (`LuzDraw`,
`src/luz_draw.h`) e recebem `key`/`touch`/`tick` por funções.

## O que já está provado

- `src/luz_adapter_v5.h` liga um `Canvas` da v5 a um `LuzDraw`
  usando as primitivas existentes (`rect/rrect/circle/ring/line/text`).
- O harness `preview/preview_main.c` define primitivas com as
  **mesmas assinaturas** da v5, inclui o adaptador e renderiza as
  16 telas — ou seja, o adaptador compila contra essa superfície.
- Builds host e ARMv7 estático dos módulos + testes: `make check`.

## Passo a passo na cópia de trabalho (coordenador)

1. Copiar `n81_ui_v5.c` → `n81_ui_v6.c` (v5 intacta ao lado, como
   nas versões anteriores) e compilar junto os `src/app_*.c`,
   `src/luz_kb.c`, `src/luz_zip.c` desta pasta.
2. Depois das primitivas de desenho e antes de `draw_app`:
   ```c
   #include "../../apps-v8/src/luz_adapter_v5.h"
   #include "../../apps-v8/src/app_calc.h"
   /* ... demais app_*.h ... */
   static Calc calc; static Notes notes; /* etc., init preguiçoso
      como o term_ensure() existente */
   ```
3. Em `draw_app`, para os ícones novos/existentes
   (Notas/Relógio/Arquivos/Música já existem na grade; Calculadora,
   Leitor, Snake, Quebra-blocos e Gravador são novos):
   ```c
   LuzDraw d = luz_draw_from_canvas(c);
   calc_draw(&calc, &d);   /* ou notes_draw/clock_draw/... */
   ```
   Atenção: os módulos desenham o próprio fundo/cabeçalho
   (`luz_header`), então chamar **antes** do véu/ícone genérico do
   `draw_app`, como já acontece com o Terminal.
4. Entrada:
   - `handle_key`: traduzir setas/Enter/Esc para `LUZ_KEY_*` e
     repassar ao app aberto; caracteres ASCII vão como estão.
     Volume vira `LUZ_KEY_VOLUP/VOLDOWN` dentro dos apps (o Leitor
     usa p/ fonte); Home continua voltando p/ a tela inicial.
   - Touch: `touch_down/move/up` da v5 chamam
     `app_touch(&estado, x, y, LUZ_TOUCH_DOWN/MOVE/UP, now_ms)`.
     Gestos de borda (home/recentes/central/voltar) continuam da UI:
     só repassar toques que não sejam gesto do sistema.
   - Loop: chamar `clock_tick/snake_tick/breakout_tick/music_tick`
     com `now_ms()` e a hora local em segundos do dia p/ o alarme;
     redesenhar quando retornarem 1 (jogos/relógio/música) — os
     demais apps só redesenham em evento, como a v5 já faz.
5. Pastas no aparelho: definir `LUZ_HOME` (ex.: `/root/luzos`) no
   init; os apps usam `$LUZ_HOME/notas`, `.../musica`,
   `.../gravacoes`, `.../relogio.cfg`. Sem `LUZ_HOME`, caem para
   pastas relativas ao cwd. No initramfs atual isso é volátil —
   persistência de verdade depende do rootfs gravável (etapa NAND).

## Decisão que fica p/ o coordenador/mantenedora

A grade da home da v5 tem 13 apps em 4 colunas; somando os 5 ícones
novos são 18, que não cabem acima do dock no layout atual
(`gy=306, dy=132`). Opções: segunda página com deslize lateral,
grade 4×5 mais compacta, ou substituir placeholders
(Wi-Fi/Bluetooth/Sistema) pelos apps reais. Não decidi isso aqui
para não redesenhar a home sem ela ver.

## Dependências rotuladas (não provadas no aparelho)

- **Touch**: toda digitação/arrasto depende do driver multitouch
  responder (v7.2 ainda sem teste de dedo). Setas/botões cobrem a
  navegação básica de quase todos os apps.
- **Áudio CS42L59**: alarme/timer são visuais; Música não emite som
  e o Gravador não grava até o driver de áudio (I2C/I2S) existir.
- **Motor MP3**: a Música detecta `mpg123`/`ffmpeg` no PATH
  (pacotes Alpine ARMv7) p/ decodificar; sem motor, a UI avisa.
  Alternativa avaliada: vendorizar minimp3 (CC0) após auditoria.
