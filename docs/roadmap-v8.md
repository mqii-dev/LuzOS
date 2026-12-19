# Roadmap LuzOS v8 — aprovado pela mantenedora em 2026-12-19

Meta da v8: transformar o LuzOS de prova técnica em sistema usável no
iPod touch 4 (n81ap, A4, 256 MB), assumindo touch/Wi-Fi provados na
linha v7.x. Tudo continua RAM-only até decisão explícita sobre NAND.

## Aprovado (ordem sugerida de execução)

### Usar de verdade
1. **Wi-Fi pela interface** — lista de redes, senha no teclado na tela,
   rede salva para reconectar sozinho.
2. **Brilho real no slider** da central de controle, usando a tabela
   de backlight do display extraída do device tree.
3. **Navegador leve de leitura** — sites simples/texto (Wikipedia,
   blogs, docs, fóruns); sem promessa de web apps pesados.
4. **Arquivos de verdade** — navegar pastas, abrir texto/imagem,
   apagar e renomear.

### Cara de sistema
5. **Tela de bloqueio viva** — relógio grande personalizável,
   notificações e atalhos (referências que ela mandou em 2026-12-13).
6. **Loja de temas** — baixar/aplicar temas e wallpapers
   exportáveis, identidade própria (sem copiar Apple), blur fraco
   pré-computado.
7. **Música local MP3** — tocar arquivos do aparelho antes mesmo do
   Spotify Connect.
8. **Captura de tela Power+Volume** — para testadores mandarem prova
   fácil.

### Beta
9. **Relatório de diagnóstico em um toque** — gera arquivo com logs
   para o testador enviar.
10. **Kit simplificado ao máximo** (prioridade dela) — boot em um
    comando: `luzos-boot.sh` verifica tudo, espera o DFU sozinho,
    envia OpeniBoot/kernel/initrd/boot automaticamente, progresso em
    português, log salvo; modo manual como reserva.
    Implementação inicial: `live-usb/luzos-boot.sh` (2026-12-19),
    testada em simulação; prova final é no aparelho dela.

### Extras aprovados (2026-12-19, segunda rodada)
11. **Modo noturno automático** — por horário ou luz ambiente
    (sensor de luz depende de driver I2C).
12. **Widgets na home** — relógio, bateria, música, clima (clima
    depende de Wi-Fi).
13. **Lanterna via tela** — brilho máximo em tela branca; depende do
    controle de backlight (item 2), sem LED no aparelho.
14. **Gravador de voz** — só quando o áudio/microfone acordar
    (codec CS42L59 + I2C); não prometer antes.
15. **Calculadora, Notas e Relógio completos** — apps próprios leves
    (cronômetro, timer, alarmes).
16. **Leitor de e-books TXT/EPUB leve** — texto refluído, sem motor
    web pesado.
17. **Jogos leves próprios** — 2D simples dentro do orçamento do A4
    (ex.: cobrinha, quebra-blocos), identidade LuzOS.
18. **Backup exportável de configurações** — temas, wallpapers, redes
    e ajustes em arquivo único para guardar/restaurar.
19. **Acessibilidade** — fonte maior, contraste alto e vibração
    apenas se o motor responder via driver (não provado).
20. **Tela de boas-vindas inicial** — primeira configuração guiada
    (idioma, Wi-Fi, tema) no primeiro boot.

## Meta paralela (não trava a v8)
- **Bluetooth** — aguarda firmware `.hcd` da extração.
- **Áudio CS42L59** — aguarda barramento I2C do S5L8930.
- **Spotify Connect** (librespot) — depende de Wi-Fi + áudio provados
  e conta Premium com audio key; download = cache offline no app.

## Regras que não mudam
- Nada de escrita em NAND/NOR sem backup verificado e decisão dela.
- Blobs proprietários, calibração e MACs fora de qualquer fork.
- Nada é "funcionando" sem prova no aparelho dela.
