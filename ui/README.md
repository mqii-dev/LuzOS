# LuzOS UI v5 — gestos estilo iOS atual

Base: `src/n81_ui_v5.c` (sobre a v4; v4 intacta). Ícones escuros,
Terminal, Spotify e botões reais continuam. **Touch ainda não foi
provado no aparelho** (v7 em integração com a calibração real da
a mantenedora); esta camada fica pronta para quando o driver responder.

## Mapa de gestos

| Gesto | Ação |
|---|---|
| Deslizar de baixo para cima (barra de gestos) | Volta à tela inicial / desbloqueia |
| Deslizar de baixo e segurar no meio | Tela de recentes |
| Recentes: tocar num cartão | Abre o app |
| Recentes: deslizar o cartão para cima | Fecha (remove dos recentes) |
| Deslizar de cima para baixo | Central de controle |
| Central: tocar Wi-Fi/Bluetooth/Lanterna | Alterna estado visual (honesto: driver em prova; lanterna decorativa) |
| Central: arrastar Brilho/Volume | Ajusta seguindo o dedo (brilho = véu na UI até haver backlight) |
| Deslizar da borda esquerda | Voltar (app → home) |
| Toque longo num ícone | Menu rápido: Abrir / Ver recentes / Fechar app |
| Toque num ícone | Abre o app |

Painel da central e cartão de recentes seguem o dedo durante o
arrasto; soltar antes do limiar volta, passar completa. Blur fraco
pré-calculado/cacheado herdado, zero alocação por frame.

## Entrada

- Alvo: evdev multitouch em todos os `/dev/input/event*` —
  `ABS_MT_POSITION_X/Y` + `ABS_MT_TRACKING_ID` (e `BTN_TOUCH`/
  `ABS_X/Y` como reserva), coordenadas escaladas pelo
  `EVIOCGABS` de cada dispositivo para 640×960. Botões físicos
  continuam no mesmo loop. Hold/toque longo detectados por tick
  de 50 ms enquanto o dedo está na tela.
- Host (teste/preview): `--gesture home|recents|control|back|longpress:N`
  e `--touch "down:320,940;move:320,760;wait:500;up:320,760"`.

## Builds e previews

`make check-v5` compila host + ARMv7 estático, gera previews e roda
as simulações de gesto. Previews em `preview-v5/`:
`home-gestos.png`, `recentes.png`, `central-controle.png`,
`menu-toque-longo.png` (wallpaper noite-violeta).

## Limites honestos

- Nada disto rodou no iPod ainda: depende do driver de touch
  responder e da calibração dela; limiares (70/120/150 px,
  380/520 ms) são estimativas a ajustar com o dedo real.
- Recentes são cartões da UI (apps são telas do mesmo processo,
  não processos separados); fechar remove do cartão, não mata nada.
- Wi-Fi/Bluetooth na central são estado visual até os drivers
  provarem; brilho é véu de software até o backlight existir.
- Integração no kit v7/v7.1: copiar `build/n81-ui-arm-v5` como
  binário da UI no initramfs (mesmo lugar do v6).
