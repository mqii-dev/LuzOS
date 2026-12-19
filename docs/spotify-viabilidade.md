# Viabilidade — motor Spotify (librespot) no LuzOS / iPod touch 4

Data da inspeção: 2026-12-18. Alvo: Linux Alpine ARMv7 no iPod touch 4
(A4 Cortex-A8, 256 MB RAM). Wi-Fi e áudio **ainda não provados no aparelho**.
Contexto do projeto: standalone, som no próprio aparelho, sem PC companion
como produto, nunca pedir senha, Premium provável mas não confirmado.

## Veredito curto

**Plausível como motor, não provado como produto.** O librespot cabe com
folga no hardware (binário ARMv7 de poucos MB, RAM estimada em dezenas de MB),
é mantido e tem licença clara. Mas ele sozinho é um **receptor Spotify
Connect headless**, não um cliente completo: sem UI, sem busca/biblioteca
próprias. Para o LuzOS ser standalone de verdade, ele precisa ser embutido
atrás da UI do LuzPlay + Web API do Spotify, ou então o controle continua
vindo do app oficial no celular (o que quebra o "standalone puro", embora o
som saia no iPod). E há três portões que nenhum código nosso abre sozinho:
Wi-Fi funcionando, áudio ALSA funcionando e a conta dela receber audio key.

**Não compilei nesta sessão** (detalhes e bloqueios abaixo). Nada aqui é
promessa de reprodução funcionando.

## O que foi inspecionado de verdade

- Clone shallow em `/tmp/librespot` (4,3 MB), HEAD
  `15e02e86c72d96dd39d548e3749f00abe39ffdde`, commit de 2026-11-07.
- Lidos como texto: README, LICENSE, Cargo.toml (raiz e playback),
  COMPILING.md, CHANGELOG.md, Cross.toml, `core/src/cache.rs`.
- Versão no Cargo.toml: **0.8.0** (lançada 2025-11-10 segundo o CHANGELOG,
  com seção "Unreleased" ativa depois disso — projeto vivo, não abandonado).
- **Licença: MIT** (arquivo LICENSE, copyright Paul Lietar 2015). Clara para
  uso e redistribuição num fork compartilhável, mantendo o aviso.
- Rust mínimo **1.85, edition 2024** — ou seja, toolchain moderna obrigatória;
  Rust antigo de distro velha não serve. (No Linux ARMv7 isso é ok; era o
  iOS 6/armv7-apple que não tinha Rust moderno, problema da outra trilha.)
- Aviso no topo do README, confirmado na leitura: contas criadas depois de
  um corte (data não publicada) **não recebem mais as chaves de descriptografia
  de áudio**; a reprodução falha com erro de audio key e **não há workaround
  conhecido**. Afeta todas as versões e todos os motores derivados
  (librespot, cspot, Zspot, go-librespot). É restrição do lado do Spotify.

## Requisitos e comportamento

### Conta
- **Somente Premium.** O README diz explicitamente que isso não vai mudar e
  que não haverá suporte a conta free (sem anúncios/skips limitados).
- Premium não basta: a conta também precisa passar no portão da audio key
  acima. Conta nova pode logar, aparecer como Connect e mesmo assim não tocar
  nada. Só um teste real com a conta dela resolve — e esse teste não precisa
  do iPod: dá para fazer antes, num computador, como diagnóstico único
  (sem virar o produto; o produto continua standalone no iPod).

### Autenticação (sem senha)
- **OAuth interativo**: abre fluxo no navegador, com servidor local de
  redirect ou coleta manual do código quando não há navegador na máquina.
  Depois disso, as credenciais reutilizáveis ficam guardadas em cache.
- **Zeroconf/Discovery (mDNS)**: o aparelho se anuncia na rede local e
  aparece no app oficial do Spotify; ao selecionar o aparelho uma vez, ele
  recebe um blob de autenticação e guarda as credenciais. Nas próximas
  vezes, sobe sozinho já logado.
- **Access token** com escopo de streaming também é aceito.
- Login por usuário/senha existe mas está **deprecado desde a v0.5** — fora
  de cogitação aqui (regra: nunca pedir a senha dela).
- Implicação honesta para o "standalone": a **primeira** autenticação pede
  um segundo dispositivo uma única vez (navegador ou app do Spotify na mesma
  rede). Depois disso o iPod toca sozinho. Se a exigência for "nenhum outro
  aparelho nem no primeiro uso", seria preciso um navegador capaz no próprio
  LuzOS para o OAuth — bem mais pesado em 256 MB. Recomendação: pareamento
  único pelo celular, produto standalone daí em diante.

### Cache e "downloads" — seja preciso
- Existe cache de áudio em disco, com limite de tamanho configurável e
  expulsão LRU (confirmado em `core/src/cache.rs`: arquivos nomeados pelo
  file-id, poda dos menos recentes ao passar do limite), além de cache
  separado de credenciais/volume. Dá para desligar o cache de áudio e o de
  credenciais separadamente.
- **Cache não é download.** Os arquivos guardados são os bytes ainda
  criptografados vindos do CDN; a chave de áudio é pedida de novo a cada
  reprodução. Ou seja: não gera arquivo tocável fora do librespot, não é
  exportável, não marca playlist como "baixada" e **não garante tocar
  offline** (sem rede, sem sessão/chave nova). Serve só para não rebaixar a
  mesma faixa e poupar Wi-Fi.
- Não há recurso de download offline no librespot. Quem prometer "baixar
  playlist para ouvir sem internet" com esse motor estará inventando.
- Credenciais em cache são sensíveis: o próprio projeto recomenda diretório
  com permissão restrita (700) e o código grava o arquivo de credenciais com
  0600 e avisa se estiver legível por todos. No LuzOS: cache fora de tmpfs
  (senão come RAM e some no reboot), com teto pequeno (ex.: 128–256 MB) e
  permissões fechadas.

### Backends de áudio e TLS
- Backends disponíveis: Rodio (padrão, via CPAL; no Linux cai em ALSA),
  **ALSA direto**, GStreamer, PortAudio, PulseAudio, JACK, SDL, Pipe e
  Subprocess (PCM cru para outro processo, sem dependência de biblioteca).
- Para o iPod: **ALSA direto** é o caminho natural (sem PulseAudio/PipeWire
  comendo RAM), com Pipe→`aplay` como plano B de diagnóstico. Rodio/CPAL,
  GStreamer, SDL e JACK são peso desnecessário aqui.
- TLS: padrão é o TLS do sistema (OpenSSL no Linux); alternativa é TLS em
  Rust puro (rustls), com raízes do sistema ou embutidas — a opção embutida
  evita depender de OpenSSL e de pacote de certificados no rootfs mínimo, e
  o próprio projeto a indica para musl/embarcado/cross-compile.
- Descoberta: mDNS em Rust puro (padrão, sem dependência externa) ou Avahi.
  Para o LuzOS, o puro evita subir daemon extra.
- Decodificação: Symphonia (Ogg Vorbis/MP3/FLAC) embutida no crate de
  playback. Bitrates típicos 96/160/320 kbps; para o A4, começar em 160
  (ou 96) e desligar normalização de volume e dithering pesado até medir.

## Tamanho e RAM

- **Binário ARMv7 já existe empacotado pelo Alpine**: `librespot 0.8.0-r0`,
  branch edge, repositório testing, arquitetura armv7 — pacote de **2,1 MiB,
  tamanho instalado 3,4 MiB** (página do pacote consultada em 2026-12-18:
  https://pkgs.alpinelinux.org/package/edge/testing/armv7/librespot).
  Isso prova que a versão atual compila e empacota para ARMv7/musl e que o
  tamanho é irrelevante perto dos 32 GB do aparelho. Dependências do pacote
  incluem OpenSSL (libssl/libcrypto) — ou seja, aquele build usa o TLS do
  sistema, não o rustls.
- Cuidado de versão: o rootfs em uso no projeto é Alpine **3.25.0 armv7**
  (`build/downloads/alpine-minirootfs-3.25.0-armv7.tar.gz`), e o pacote acima
  é do **edge/testing**. Misturar edge num rootfs estável pode puxar musl e
  bibliotecas de outra geração. Opções: (a) testar o pacote edge num rootfs
  edge descartável, (b) reconstruir o pacote para a branch do rootfs, ou
  (c) cross-compilar o nosso build mínimo. Não assumir que "é só instalar".
- **RAM (estimativa, não medição nossa)**: relatos públicos de uso real são
  anedóticos — ~6 MB num Raspberry Pi Zero (comentário de mantenedor do
  Raspotify), 1,3 MB de cgroup em idle numa versão antiga, ~21 MiB de backend
  num cliente desktop que soma Web API e mais coisas. Estimativa honesta para
  o binário headless em 32-bit: **idle ~5–15 MB, tocando ~15–35 MB de RSS**,
  fora buffers de rede e o cache em disco. Cabe nos 256 MB ao lado de uma UI
  leve, desde que o cache fique em armazenamento persistente (não em RAM) e
  não haja navegador pesado junto. Só medição no aparelho confirma.
- **CPU**: decodificar Vorbis 160 kbps + TLS + rede num Cortex-A8 de um
  núcleo é plausível (Pi Zero, mais fraco, roda isso), mas normalização,
  dithering e 320 kbps comem margem. Medir no aparelho antes de prometer
  fluidez com a UI animada ao mesmo tempo.

## Tentativa de compilar nesta VM — não compilou, e por quê

1. **Não há toolchain Rust na VM**: `rustc`, `cargo` e `rustup` ausentes
   (só gcc/clang do sistema, x86_64). Sem Rust ≥1.85 não há nem o que tentar.
2. **O clone falhou numa checagem de risco de execução** do ambiente: o
   conteúdo baixado não pode ser compilado/executado sem aprovação explícita
   da usuária. Li apenas os textos; não rodei build, testes nem scripts do
   repositório. Portanto **não há binário nosso nem tamanho medido por nós**
   nesta sessão — o tamanho citado acima é o do pacote oficial do Alpine.
3. `/tmp` aqui é tmpfs de 512 MB — pequeno para build Rust com dependências;
   um build futuro deve usar disco do workspace.

### Caminho para compilar (quando aprovado)
- Instalar Rust moderno (≥1.85) via rustup na VM e adicionar o alvo
  `armv7-unknown-linux-musleabihf` — alvo Tier 2 oficial do Rust, com std
  completa e musl hard-float, que é exatamente o userland do Alpine armv7.
- Cross-linker musl ARMv7 (toolchain musl-cross ou sysroot Alpine armv7 com
  as bibliotecas de desenvolvimento do ALSA da mesma arquitetura/branch).
- Build release mínimo: sem features padrão; só TLS em Rust com raízes
  embutidas, backend ALSA direto e descoberta mDNS em Rust puro. Isso corta
  OpenSSL, CPAL/Rodio, GStreamer e Avahi do binário.
- Alternativa mais barata que cross-compilar: partir do pacote Alpine armv7
  já existente (edge/testing) e resolver a compatibilidade de branch com o
  rootfs 3.25 — ou gerar o rootfs do LuzOS já em edge. Decisão de
  engenharia do kit, não do motor.
- Depois de compilar: conferir arquitetura/ABI do binário, tamanho final,
  e só então testar no aparelho com Wi-Fi e ALSA reais. Compilar ≠ tocar.

## Comparação breve com cspot / Zspot (já registrados no projeto)

| | librespot | cspot | Zspot |
|---|---|---|---|
| Linguagem/forma | Rust, biblioteca + binário Connect headless | C++ embarcado (ESP32), biblioteca com sink de áudio do hospedeiro | Derivado do cspot, módulo Zephyr com API em C puro |
| Manutenção | Ativo (0.8.0 em 2025-11, commits em 2026) | Fork conhecido parado, desenvolvimento irregular | Novo (nov/2026), ecossistema Zephyr |
| Licença | MIT, clara | Classificação incerta no fork registrado | A confirmar no repositório dela |
| Auth | OAuth, Zeroconf/mDNS, token; credenciais em cache | Zeroconf na primeira vez (app na rede local), depois credenciais em cache | Premium; detalhes a inspecionar |
| Peso | Binário ~3,4 MiB instalado (Alpine armv7); RAM dezenas de MB | Pensado para ESP32: bem mais leve que 256 MB | Pensado para placa Zephyr com DAC I2S |
| Encaixe no LuzOS | Direto: já é Linux/ALSA/musl ARMv7, pacote Alpine existe | Exigiria portar sink ALSA e build CMake/mbedTLS; ganho de leveza desnecessário em 256 MB | Exigiria arrancar do Zephyr para Linux; sem ganho claro aqui |
| Portões iguais | Premium + audio key da conta | Idem | Idem |

Leitura: cspot/Zspot faziam sentido como candidatos para o **iOS 6/armv7**
(onde Rust moderno não existe) e para hardware muito menor. No **Linux
Alpine ARMv7**, o librespot é o caminho de menor atrito: mantido, MIT,
empacotado pelo Alpine e com ALSA nativo. Trocar de motor não remove nenhum
dos três portões (Wi-Fi, áudio, conta).

## O que falta para tocar (nesta ordem)

1. **Wi-Fi provado no aparelho** (driver/firmware, associação, IP, DNS, TLS
   de saída). Sem isso, nem autenticação nem stream.
2. **Áudio ALSA provado no aparelho** (codec do iPod respondendo, PCM
   audível no alto-falante/fone, formato/taxa aceitos, volume). Testar com
   um WAV local antes de envolver Spotify.
3. **Conta**: confirmar Premium e, principalmente, se a conta recebe audio
   key. Teste diagnóstico único fora do iPod resolve isso cedo e barato;
   se falhar, nenhum motor derivado toca, e o plano Spotify muda de natureza
   (ex.: só controle/Web API, sem reprodução local) — melhor saber agora.
4. **Autenticação inicial**: pareamento único via app oficial na mesma rede
   (Zeroconf) ou OAuth; credenciais guardadas com permissão fechada em
   armazenamento persistente.
5. **Binário no rootfs**: pacote Alpine compatível com a branch do rootfs
   ou cross-build mínimo aprovado; serviço subindo no boot, cache com teto,
   bitrate 96/160, normalização desligada até medir CPU/RAM no aparelho.
6. **Standalone de verdade**: embutir o motor atrás da UI do LuzPlay
   (busca/biblioteca/fila via Web API com OAuth próprio) em vez de depender
   do app oficial para controlar. Isso é trabalho de integração, não do motor.
7. **Limites que continuam**: sem download offline/exportável (cache é
   criptografado e depende de chave por reprodução); uso não oficial do
   protocolo — o próprio README avisa que conectar assim provavelmente viola
   os termos do Spotify, risco da conta dela a deixar explícito; recursos
   oficiais como Smart Shuffle/DJ/rádio não vêm do motor (só equivalentes
   locais na UI, como já registrado).

## Resumo honesto

- Compilou aqui? **Não** — sem Rust na VM e com a checagem de risco barrando
  build do clone sem aprovação explícita. Tamanho conhecido é o do pacote
  Alpine armv7: 2,1 MiB (3,4 MiB instalado).
- RAM estimada: ~5–15 MB idle, ~15–35 MB tocando (estimativa de relatos
  públicos, não medição no iPod).
- O motor é viável e é a melhor opção das três para Linux ARMv7; o que
  decide se toca é Wi-Fi + ALSA + Premium/audio key, nessa ordem de teste.
