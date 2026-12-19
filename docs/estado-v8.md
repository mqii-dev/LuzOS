# LuzOS v8.0 — estado da produção (host-side, 2026-12-19)

Tudo abaixo foi produzido e verificado no host. **Nada da v8 rodou no iPod ainda.**
A v7.2 ainda não foi testada no aparelho; touch, Wi-Fi, áudio e backlight seguem
não provados. O binário fica pronto para integrar no kit quando a v7.2 provar
touch/Wi-Fi. Nenhum kit final foi montado e nada foi postado.

## Frente A — UI v6 (`ui-test/src/n81_ui_v6.c`, v5 intacta)
Widgets na home (relógio/bateria/música), modo noturno automático 19h–07h,
bloqueio vivo (relógio com 3 estilos, notificações, atalhos), boas-vindas na
1ª abertura, acessibilidade (fonte maior/contraste), captura Power+Volume
(PNG), lanterna via tela em brilho máximo. Gestos/botões/Terminal/Spotify
mantidos. `make check-v6` OK; ARMv7 estático `build/n81-ui-arm-v6` (500K);
16 previews em `ui-test/preview-v6/`. Detalhe: `ui-test/README-v6.md`.
Dependências: toque dos widgets/atalhos (driver de touch), bateria real
(hoje 82% estimada rotulada), backlight real para a lanterna, FS gravável
para config/capturas persistirem entre boots.

## Frente B — Apps (`apps-v8/`, módulos C integráveis, v5 intacta)
Calculadora, Notas (arquivos .txt reais), Relógio (alarme/cronômetro/timer),
Leitor TXT/EPUB (ZIP/inflate próprios), Snake e Quebra-blocos, Arquivos de
verdade (navegar/abrir/apagar/renomear com confirmação), Música local MP3
(biblioteca/ID3/fila; sem decoder embutido — detecta mpg123/ffmpeg; som
depende do áudio CS42L59 não provado; minimp3 CC0 é opção a auditar),
Gravador só UI honesta "aguardando áudio".
51/51 testes host; ARMv7 estático compila/link (sem qemu-arm, não executado);
16 previews em `apps-v8/preview/`. Integração: `apps-v8/INTEGRATION.md`.
Correção de design da mantenedora (2026-12-19): a grade compacta de 18
ícones foi **rejeitada**; a home da UI v6 agora é **enxuta** (8
favoritos grandes + dock com botão da gaveta) e os 18 apps vivem numa
**gaveta com barra de pesquisa** (teclado na tela, filtro por nome).
Previews em `ui-test/preview-v6/home-widgets.png`, `gaveta.png` e
`gaveta-pesquisa.png`; ligar os módulos apps-v8 ao desenho/entrada da
UI segue sendo a integração pendente.

## Frente C — Sistema (`system-v8/`, v5 intacta)
Wi-Fi pela interface (varredura `iw`, lista com sinal/segurança, senha no
teclado mascarada, `wpa_supplicant`+`udhcpc`, rede salva com PSK derivado em
arquivo 0600 — senha nunca gravada; WPA3 puro recusado com explicação),
brilho real via `/sys/class/backlight` com fallback rotulado "SIMULADO",
loja de temas/wallpapers (catálogo local, `.luztema` exportar/importar com
CRC), backup exportável `.luzbackup`, diagnóstico em um toque (`.txt` com
dmesg/rede/inputs/bateria, MAC mascarado, sem segredos).
`make check`: 68 verificações, 0 falhas; ARMv7 estáticas `luzsys-arm` (442K)
e `n81-ui-arm-v8` (532K); previews em `system-v8/preview/`.
Dependências: `wlan0` enumerar/associar, touch, driver de backlight
(hoje inexistente — "SIMULADO" é o esperado no aparelho), estado em
`/var/lib/luzos` volátil enquanto for initramfs RAM.

## Próximo passo
Testar a v7.2 no aparelho (touch/Wi-Fi). Com isso provado, integrar UI v6 +
apps + sistema num kit v8 (com o boot de um comando da frente de
simplificação) e decidir o layout da home com os apps novos.

## Atualização 2026-12-19 — v8.0 testada no aparelho
Kit v8.0 (kernel v7.2) bootou em RAM no iPod da mantenedora pelo modo
manual, após a falha do script automático de um comando (comandos
embaralhados no OpeniBoot; script corrigido depois, aguardando prova).
CORREÇÃO 2026-12-19 14:31 America/Bahia: a mantenedora confirmou que o
touch NÃO está pegando e ela não conseguiu entrar nos apps. Touch
continua NÃO provado; os vídeos em arquivos locais de prova são
prova de boot da v8.0 e da UI renderizando, não de touch.
Wi-Fi conectado, Bluetooth, áudio e brilho real seguem não provados.

## Atualização 2026-12-19 (teste v8.0 no aparelho)

- Boot em RAM da v8.0, interface renderizando e botões físicos: provados.
- Touch: o driver agora sobe e cria o dispositivo de entrada (event1),
  mas trava no bringup: as transferências SPI não recebem resposta do
  chip (`rx=0`, timeout repetindo no HBPP), então nenhum toque é
  registrado. Touch segue NÃO provado e é o próximo alvo de correção.
- Wi-Fi: nenhuma interface `wlan` enumerou ainda. Não provado.
- Áudio (CS42L59), Bluetooth (falta firmware `.hcd`) e brilho real:
  aguardando driver/firmware. Não provados.
- Boot de um comando (`tools/luzos-boot.sh`): corrigido para esperar a
  confirmação de cada comando do OpeniBoot antes de enviar o próximo;
  provado em simulação, aguardando novo teste no aparelho.
