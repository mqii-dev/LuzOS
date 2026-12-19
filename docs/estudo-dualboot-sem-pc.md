# Estudo: dual boot sem PC no iPod touch 4 (LuzOS)

Data: 2026-12-19. Escopo: **só estudo**. Nada aqui foi implementado, nada foi
escrito no aparelho. Aparelho: iPod touch 4 32 GB (n81ap), Apple A4/S5L8930,
256 MB RAM, iOS 6.1.6 jailbroken (Cydia/OpenSSH), LuzOS hoje bootando em RAM
via DFU + limera1n + OpeniBoot (fork archeYR) com PC.

## Resumo executivo

- **Menu de boot antes do iOS (estilo GRUB ao ligar): improvável.** Não existe
  exploit público de bootrom do A4 explorável a partir da NOR (o que daria
  untethered pré-iOS). limera1n e SHAtter são exploits de **DFU via USB**:
  exigem cabo e host a cada boot. alloc8 é do S5L8920 (iPhone 3GS), não do A4.
  checkm8 cobre A5–A11, não A4.
- **Dual boot sem PC é viável por outro caminho: o iOS boota primeiro** (ele já
  boota untethered com jailbreak), e um seletor dentro do iOS jailbroken
  carrega o LuzOS da NAND para a RAM e salta para ele, estilo kexec. Para a
  usuária, a experiência é: ligou → tela de escolha (ou direto no último
  sistema) → LuzOS, sem cabo. O custo é o tempo de boot do iOS antes do salto
  e o trabalho de engenharia do salto em si.
- **Armazenamento persistente é a segunda metade do problema**: a partição de
  dados do iOS é HFS+ protegido com chave em effaceable storage; o Linux não
  monta isso "de graça". As saídas realistas são rootfs em initramfs (RAM,
  sem persistência), imagem de rootfs lida pelo iOS e entregue ao Linux, ou
  driver NAND/FTL + HFS+ + chaves extraídas no iOS (o caminho mais longo).
- **Nada de NOR, nada de reparticionar.** O próprio OpeniBoot avisa que escrita
  NAND na versão A4 pode exigir restore e deixar dano permanente em blocos, e
  que no iPhone 4/iPad/3GS novo "você não pode instalar, só rodar".

## 1. Seletor dentro do iOS: saltar do iOS para o Linux

### 1.1 O que precisa acontecer tecnicamente

Um salto estilo kexec em ARMv7 exige, em ordem:

1. **Carregar o payload em RAM física** em endereços que o kernel novo espera
   (zImage+DTB, initramfs; ou um estágio intermediário tipo OpeniBoot/U-Boot).
   No nosso boot atual via OpeniBoot, o framebuffer confirmado é 0x0f700000 e o
   kernel já boota com DTB anexado — o payload pode ser exatamente o mesmo.
2. **Quiescer o hardware**: parar DMA de display, USB, Wi-Fi/Bluetooth, NAND e
   timers; sincronizar/desmontar filesystems do iOS (senão o HFS+ do /var fica
   sujo e o próximo boot do iOS faz fsck ou pior). Um núcleo só no A4 ajuda:
   não há CPUs secundárias para estacionar, que é metade da dor do kexec SMP.
3. **Desligar interrupções (IRQ/FIQ), limpar/invalidar caches L1+L2, desligar
   MMU** via SCTLR com código em mapeamento identidade, e saltar para o entry
   point do payload com os registradores no estado que ele espera. É o mesmo
   ritual do `cpu_reset`/`soft_restart` do kexec ARM no Linux: identity
   mapping, caches desligados, MMU desligada antes do salto.
4. O kernel Linux então inicializa o hardware do zero, como já faz hoje quando
   vem do OpeniBoot. A diferença é o estado inicial dos periféricos: vindo do
   iOS, clocks/PMGR/PMU estão configurados pelo iOS, não pelo OpeniBoot.
   Drivers que hoje assumem estado pós-OpeniBoot podem precisar de reset
   explícito (touch, Wi-Fi e USB são os candidatos óbvios).

### 1.2 De onde vem o privilégio para fazer isso

Um app comum não faz nada disso. Precisa de código em kernel (XNU) ou de
escrita arbitrária na memória do kernel:

- O iOS 6.1.6 da mantenedora já é jailbroken untethered (família p0sixspwn:
  exploit de kernel via posix_spawn/CVE-2013-3954, bypass de assinatura e
  untether via `launchd.conf`, com payload em `/var/untether/`). Ou seja,
  **a cada boot já roda código nosso cedo, como root, com kernel patchável**.
  É esse gancho que um seletor usaria: um daemon/app root que, ao receber o
  comando "bootar LuzOS", carrega o payload e executa o trampolim em kernel.
- Na prática seria uma kext ou um payload de kernel injetado pelo mesmo canal
  que o jailbreak já usa para patchar o XNU. Não é um caminho novo de
  exploração; é reaproveitar o privilégio que o jailbreak já entrega.

### 1.3 Precedentes históricos (o que já foi provado por outros)

- **Bootlace/iDroid (iPhone 2G/3G, iPod touch 1G)**: app no Cydia que instalava
  OpeniBoot **na NOR** e o Android em `/private/var/idroid`, com menu de boot
  ao ligar e QuickBoot de dentro do iOS. Provou a experiência (escolher o
  sistema sem PC), mas dependia de jailbreak que permitisse imagens NOR não
  assinadas (redsn0w/PwnageTool/blackra1n; Spirit/JailbreakMe não serviam) e
  só existiu para S5L8900. **Não transfere para o A4**: no A4 não há como
  instalar OpeniBoot na NOR (ver seção 2).
- **n72-linux (iPod touch 2G)**: o projeto de referência do LuzOS tem hoje um
  "untethered OS Picker" (n72-picker) que alterna entre iOS 4.2.1 e Linux sem
  PC, via exploit de kernel (kern_sploit) + U-Boot, com rootfs em imagem
  (`rootimg`) sobre discos FTL (`/dev/nanddata`, `/dev/nandlinux`). É a prova
  de conceito mais próxima do que queremos — mas o touch 2G tem bootrom
  antiga explorável (24Kpwn) e iOS 4, um cenário bem mais permissivo que
  A4 + iOS 6.1.6. O desenho (picker via kernel exploit, rootfs em imagem)
  transfere; o exploit, não.
- **Project Sandcastle / checkra1n / pongoOS (A10/A11)**: Android/Linux em
  iPhone 7+ via checkm8 (bootrom, DFU, **com cabo**) + pongoOS como ambiente
  pré-boot que carrega kernel Linux. Não transfere por dois motivos: checkm8
  não cobre A4, e mesmo lá o boot é tethered por USB — o oposto do que
  queremos aqui. O que transfere é só a lição de arquitetura: um estágio
  intermediário pequeno e controlado (pongoOS lá, OpeniBoot aqui) facilita
  muito a vida do kernel.
- **Dual boot iOS+iOS (nyansatan)**: reparticionar a NAND (LwVM/GPT), segundo
  iOS em partições próprias, bootchain patchada, keybags refeitas. Provado em
  vários aparelhos, mas é o caminho mais perigoso da lista (a própria
  documentação chama o reparticionamento de "a parte mais perigosa" e avisa
  que errar o patch de effaceable storage destrói o primeiro iOS e força
  restore). Para Linux não precisamos de nada disso.

### 1.4 Variantes do seletor

- **A. App/daemon root com trampolim de kernel** (descrito acima): salto
  direto iOS → zImage. Menos peças, mais código de kernel nosso.
- **B. App root carrega o OpeniBoot em RAM e salta para ele**; o OpeniBoot,
  já em ambiente bare-metal conhecido, carrega kernel+initramfs de onde
  estiverem (RAM pré-carregada pelo iOS, ou NAND se um dia o FTL de leitura
  funcionar). Reaproveita o caminho de boot já provado no aparelho da mantenedora
  e isola o estado do hardware: o OpeniBoot reinicializa display/USB do
  jeito que nossos drivers já esperam. **É a variante recomendada para o
  primeiro experimento.**
- **C. Gancho no untether (launchd.conf)**: o seletor roda antes do
  SpringBoard, com timeout e "último sistema lembrado" gravado em arquivo no
  /var. Experiência mais próxima de um menu de boot de verdade, sem tocar em
  NOR. Risco: se o seletor travar, o boot do iOS trava junto — precisa de
  watchdog/timeout que sempre caia para o iOS em caso de dúvida.

## 2. Exploits A4 e o sonho untethered pré-iOS

| Exploit | Chip | Vetor | Untethered pré-iOS? |
|---|---|---|---|
| limera1n (geohot, 2010) | S5L8920/8930 e outros | Heap overflow no handler DFU via USB | Não: exige DFU + host a cada boot |
| SHAtter (posixninja/pod2g, 2010) | Só A4 (S5L8930) | Segment overflow SHA-1 via USB/DFU | Não: também é DFU; implementação no ipwndfu |
| alloc8 (axi0mX, 2017) | Só S5L8920 (3GS bootrom nova) | malloc quebrado do bootrom, payload em NOR | Sim, mas **não existe para A4** |
| 24Kpwn | S5L8720/8920 bootrom antiga | Overflow 0x24000 no carregamento do LLB da NOR | Sim, aparelhos antigos apenas |
| checkm8 (axi0mX, 2019) | A5–A11 | Use-after-free no bootrom via DFU | Não cobre A4; e é tethered |

Conclusões:

- Os dois exploits públicos do A4 (limera1n, SHAtter) só funcionam com o
  aparelho em DFU falando com um host USB. É exatamente o boot atual do
  LuzOS. Nenhum deles pode ser "instalado" para rodar sozinho ao ligar.
- alloc8 mostra que um untether de NOR é *concebível* quando o bootrom tem o
  bug certo (malloc retornando 0x8 em vez de NULL no S5L8920). Não há
  evidência pública de bug equivalente no bootrom 574.4 do A4, e pesquisar
  isso é projeto de meses sem garantia — fora do escopo, registrado aqui só
  para fechar a porta com honestidade.
- Escrever OpeniBoot ou qualquer coisa na NOR do A4 esbarra na verificação de
  assinatura do LLB pelo bootrom e no aviso explícito do projeto OpeniBoot:
  escrita NAND na versão A4 pode forçar restore e deixar dano permanente em
  blocos; em iPhone 4/iPad/3GS novo, instalar não é suportado, só rodar.
  **NOR está fora dos planos**, como já decidido.

## 3. Armazenamento: onde o LuzOS mora

Hoje o LuzOS vive inteiro em RAM (kernel + initramfs). Para dual boot sem PC,
kernel/initramfs podem continuar vindo de arquivos no /var do iOS (lidos pelo
seletor, que roda no iOS e enxerga o filesystem descriptografado). O problema
é a **persistência**: configurações, temas, downloads, arquivos da usuária.

Realidades do armazenamento no iOS 6/A4:

- A NAND é gerenciada por FTL proprietária (H2FMI/VFL/FTL). No log do
  OpeniBoot no aparelho da mantenedora, o VSVFL abriu em leitura e o FTL **não
  abriu** — ou seja, hoje nem leitura confiável da NAND temos fora do iOS.
- A partição de dados é HFS+ com proteção de dados: chave de filesystem em
  effaceable storage, keybags do sistema. Montar isso no Linux exigiria
  driver FTL + HFS+ (leitura/escrita) + extrair e usar as chaves — três
  projetos difíceis empilhados, com risco real de corromper o iOS se a
  escrita errar.
- O n72-linux resolveu com driver FTL próprio expondo discos e rootfs em
  imagem sobre a partição de dados; mesmo lá há relatos atuais de chips NAND
  em que o VFL não encontra contexto válido e os discos não aparecem.

Caminhos de persistência, do mais simples ao mais difícil:

1. **Sem persistência (initramfs puro)**: LuzOS sempre "novo" a cada boot;
   configurações somem. Aceitável para beta/teste, ruim como sistema.
2. **Imagem de rootfs em arquivo no /var, entregue pelo seletor**: o seletor
   (no iOS) lê `linux.img` descriptografado e ou (a) copia para RAM — limitado
   pelos 256 MB, inviável para rootfs grande, ou (b) entrega ao Linux o mapa
   de extents físicos do arquivo para montar via dm-linear, como projetos
   recentes fazem em hardware Apple mais novo. O item (b) exige que o Linux
   enxergue a NAND crua nos mesmos endereços lógicos que o iOS usa — ou seja,
   depende do driver FTL de leitura. Sem FTL, (b) não anda.
3. **Overlay gravável via USB/rede**: persistência fora do aparelho. Não é
   "sem PC" de verdade; só como quebra-galho.
4. **Driver NAND/FTL de leitura e escrita + HFS+ + chaves**: o caminho
   completo e o mais arriscado. Escrita na FTL errada pode custar o iOS e os
   dados. Só depois de leitura provada por muito tempo, backup completo e
   restore testado — a mesma cautela já combinada para qualquer NAND.

Tamanho/desempenho (estimativas, não medidas): Alpine enxuto + UI cabem em
imagem de 512 MB–2 GB com folga nos 32 GB; leitura sequencial da NAND dessa
geração é da ordem de dezenas de MB/s, suficiente para boot e uso leve. O
gargalo real é RAM (256 MB), não armazenamento.

## 4. Retorno ao iOS e segurança

- **Do LuzOS para o iOS**: hard reset (Power+Home até a maçã) sempre volta ao
  iOS, porque nada foi escrito na NOR/NAND pelo caminho do seletor — o iOS
  continua sendo o sistema "de verdade" do aparelho. Um botão "reiniciar no
  iOS" no LuzOS é só um reboot normal.
- **Se o salto travar no meio** (payload errado, hardware em estado ruim): o
  aparelho congela ou reinicia; hard reset resolve, iOS intacto, desde que o
  seletor tenha sincronizado os filesystems antes de saltar. O risco real é
  filesystem do iOS sujo se o salto acontecer com escrita pendente — mitigado
  com sync + remontar /var somente-leitura antes do trampolim, e com o
  seletor nunca saltar com bateria baixa.
- **Se o seletor quebrar o boot do iOS** (variante C, gancho no untether):
  precisa de timeout/watchdog e de um modo seguro (ex.: segurar Volume+ ao
  ligar pula o seletor). Sem isso, um bug vira bootloop e restore.
- **Restore DFU** continua sendo a rede de segurança final em todos os
  caminhos que não escrevem NOR/NAND: com backup e IPSW 6.1.6, o aparelho
  sempre volta. É por isso que os caminhos com escrita em NOR/FTL ficam no
  fim da fila: eles são os únicos que podem tirar essa rede.
- **Dados**: o seletor roda como root no iOS; um bug nele pode apagar coisas
  no /var. Backup completo antes de qualquer experimento, sempre.

## 5. Experiência do usuário (desenho proposto)

- Ligou o iPod → iOS boota (tempo normal dele) → antes do SpringBoard ou por
  um app, aparece a tela de escolha LuzOS/iOS com **timeout de ~5 s** caindo
  para o **último sistema usado** (arquivo de estado no /var). Quem só usa
  LuzOS quase não vê a tela; quem quer iOS segura um botão ou toca.
- Tempo total estimado até o LuzOS (estimativa, não medido): boot do iOS
  (~20–40 s num touch 4) + leitura do payload + boot do kernel/UI (segundos).
  É mais lento que um menu pré-iOS seria, mas é sem cabo, sem PC e sem risco
  de NOR. Otimização futura: seletor o mais cedo possível no boot do iOS.
- No LuzOS, "Reiniciar no iOS" e "Desligar" no menu de energia; o estado
  "último sistema" é atualizado pelos dois lados via arquivo compartilhado
  (o LuzOS precisaria escrever nesse arquivo — volta ao problema de
  persistência; alternativa: o seletor assume LuzOS como padrão após o salto
  e só muda quando a usuária escolhe iOS na tela de escolha).

## 6. Caminhos ranqueados

| # | Caminho | Viabilidade | Risco | O que falta provar |
|---|---|---|---|---|
| 1 | Seletor no iOS → OpeniBoot em RAM → LuzOS initramfs | Alta (peças existem) | Baixo (RAM-only) | Trampolim de kernel + estado do hardware pós-iOS |
| 2 | Seletor no untether com timeout/último sistema | Alta | Médio (bootloop se mal feito) | Watchdog + modo seguro |
| 3 | Persistência via imagem lida pelo seletor (RAM/extents) | Média | Baixo–médio | FTL de leitura para extents; RAM limita cópia |
| 4 | Driver FTL leitura → rootfs imagem na NAND | Média-baixa | Médio | VFL/FTL do A4 lendo de forma confiável |
| 5 | Driver FTL escrita + HFS+ + chaves | Baixa | Alto (dados/iOS) | Tudo acima + escrita segura |
| 6 | OpeniBoot na NOR / menu pré-iOS | Inviável hoje | Alto (brick/restore) | Exploit de NOR do A4 que não existe publicamente |
| 7 | Reparticionar (dual boot estilo iOS+iOS) | Possível, desnecessário | Alto | LwVM/keybags; não recomendado |

## 7. Próximos experimentos seguros (RAM-only, nesta ordem)

1. **Payload mínimo a partir do iOS**: app/daemon root carrega um payload
   bare-metal de poucos KB que só desenha um padrão no framebuffer
   (0x0f700000) e trava de propósito. Prova: trampolim, desligar MMU/caches,
   salto. Saída: hard reset → iOS intacto. Nada escrito em NAND/NOR.
2. **OpeniBoot a partir do iOS**: mesmo trampolim, payload = OpeniBoot
   archeYR já usado hoje, com kernel+initramfs pré-carregados em RAM pelo
   seletor. Prova: o caminho de boot conhecido funciona vindo do iOS.
3. **LuzOS completo via seletor** (initramfs, sem persistência): boot até a
   UI, botões/touch/Wi-Fi comparados com o boot via DFU. Prova: estado do
   hardware pós-iOS não quebra nossos drivers (ou lista o que precisa reset).
4. **Leitura de NAND somente-leitura no Linux**: escanear VFL/FTL sem escrever
   um byte, comparar com o que o iOS enxerga. Só leitura, log completo.
   Prova: se o caminho 4 da tabela é real neste aparelho.
5. **Seletor com timeout** (variante C) só depois de 1–3 provados, com modo
   seguro por botão e watchdog desde o primeiro dia.

Pré-condições de todos: backup completo do iPod, bateria alta, restore DFU
testado/conhecido, e a mantenedora presente para hard reset e fotos.

## Fontes

- OpeniBoot (aviso A4, instalação só em aparelhos antigos):
  https://github.com/iDroid-Project/openiBoot/blob/master/README.md
- Bootlace/iDroid (dual boot via NOR em 2G/3G):
  https://maketecheasier.com/run-android-os-on-your-iphone-2g3g/ e
  https://www.macworld.com/article/672539/how-to-install-android-on-iphone.html
- n72-linux, picker untethered e FTL/rootimg (issue atual):
  https://github.com/n72-linux/n72-linux/issues/2
- alloc8 (só 3GS/S5L8920):
  https://www.theiphonewiki.com/w/index.php?title=Alloc8_Exploit&oldid=57021
- SHAtter (só A4, via DFU): https://theapplewiki.com/wiki/SHAtter
- limera1n (bootrom via DFU, tethered sem userland):
  https://www.theiphonewiki.com/w/index.php?title=Limera1n&direction=prev&oldid=10353
- checkm8 (A5–A11, não A4): https://en.wikipedia.org/wiki/Checkm8 e
  https://kb.cert.org/vuls/id/941987
- p0sixspwn (untether 6.1.6, launchd.conf):
  https://theapplewiki.com/wiki/P0sixspwn
- Kernel iOS 6, patching a partir de userspace (winocm):
  https://winocm.com/technical/2014/05/30/disarming_the_ios_kernel/index.html
- Dual boot iOS+iOS, reparticionamento e effaceable storage:
  https://nyansatan.github.io/dualboot/partitioning.html e
  https://nyansatan.github.io/dualboot/modifyingfilesystems.html
- kexec ARM (identity mapping, MMU/caches desligados no salto):
  https://lore.kernel.org/linux-sh/20111022022016.GA9208@verge.net.au/T/
- Sandcastle/pongoOS (tethered via checkm8, não transfere):
  https://idevicecentral.com/apple/how-to-run-linux-on-iphone-ios/
