#!/usr/bin/env bash
# luzos-boot.sh — boot do LuzOS no iPod touch 4 em UM comando.
#
#   ./luzos-boot.sh            # automático: verifica, espera o DFU,
#                              # envia tudo e boota (você só põe em DFU)
#   ./luzos-boot.sh --check    # só verifica arquivos/dependências
#   ./luzos-boot.sh --manual   # modo antigo guiado (boot-live.sh)
#   ./luzos-boot.sh --ping     # só testa a rede USB 172.16.1.1
#   ./luzos-boot.sh --simular  # simulação sem iPod (testes do script)
#
# RAM-only: nada escreve em NAND/NOR. Hard reset (Power+Home até a
# maçã) volta ao iOS intacto. Kit padrão: ./kit ao lado do script
# (ou KIT=/caminho). O iBSS.n81ap (iOS 4.1, 145796 bytes) precisa
# estar na pasta kit — vem no zip privado, nunca baixe de terceiros.
#
# SINCRONIZAÇÃO COM O OPENIBOOT (correção 2026-12-19): o console
# ACM do OpeniBoot é orientado a pacotes e só rearma a recepção
# USB DEPOIS de terminar cada comando; o oibc, por sua vez, ignora
# erro de timeout ao enviar. Despejar comandos com pausas fixas
# fazia o "sendfile" se perder enquanto o comando anterior ainda
# imprimia, e os bytes do kernel eram interpretados como comandos
# ("ACM: Starting <lixo>... No such item"). Por isso o modo
# automático agora manda UM comando por vez e espera a confirmação
# do OpeniBoot no output ("ACM: Done: ..." / "ACM: Received
# file") antes do próximo. Se a confirmação não vier no prazo, o
# script ABORTA sem mandar mais nada (nunca manda "boot" no escuro)
# e indica o modo --manual.
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
KIT="${KIT:-$SCRIPT_DIR/kit}"
[ -d "$KIT" ] || KIT="$SCRIPT_DIR/../build/boot-kit-ui-test"
MODE="${1:-auto}"
INITRD="initramfs-ui-test.cpio.gz"
[ -f "$KIT/$INITRD" ] || INITRD="initramfs.cpio.gz"
SIM=0; [ "$MODE" = "--simular" ] && SIM=1

# Ganchos de simulação (testes): comandos substituíveis por ambiente.
LSUSB="${LUZOS_LSUSB:-lsusb}"
SUDO="${LUZOS_SUDO:-sudo}"
[ "$SIM" = 1 ] && SUDO=""

say()  { printf '%s\n' "$*"; }
step() { printf '\n[%s] %s\n' "$1" "$2"; }
warn() { printf 'AVISO: %s\n' "$*"; }
fail() { printf 'ERRO: %s\n' "$*"; }

LOG_DIR="$SCRIPT_DIR/logs"; mkdir -p "$LOG_DIR" 2>/dev/null || LOG_DIR=/tmp
LOG="$LOG_DIR/luzos-boot-$(date +%Y%m%d-%H%M%S).log"
log() { printf '%s\n' "$*" >> "$LOG" 2>/dev/null || true; }

usb_tem() { $LSUSB 2>/dev/null | grep -qi "$1"; }

instalar_deps() {
  # Oferece instalar o que falta (Fedora/dnf ou Ubuntu/apt).
  printf 'Instalar as dependências agora? [Enter = sim, Ctrl+C = não] '
  read -r _
  if command -v dnf >/dev/null 2>&1; then
    $SUDO dnf install -y libusbx readline libcurl usbutils iputils iproute unzip util-linux
  elif command -v apt-get >/dev/null 2>&1; then
    $SUDO apt-get update && $SUDO apt-get install -y libusb-1.0-0 libreadline8 libcurl4 usbutils iputils-ping iproute2 unzip
  else
    fail "Não achei dnf nem apt. Instale: libusb, readline, libcurl, usbutils."
    return 1
  fi
}

check() {
  local ok=1 falta_dep=0
  step "1/6" "Verificando arquivos e dependências (não toca no iPod)"
  say "Kit: $KIT"
  grep -qi microsoft /proc/sys/kernel/osrelease 2>/dev/null && \
    warn "Parece WSL: confira arquivos aqui, mas boote pelo Linux live."
  for f in ipt_4g_openiboot.bin zImage-n81-dtb "$INITRD" \
           host-tools/loadibec-syringe host-tools/oibc SHA256SUMS; do
    if [ -f "$KIT/$f" ]; then say "  OK  $f"; else fail "faltando: $f"; ok=0; fi
  done
  if [ -f "$KIT/iBSS.n81ap" ]; then
    local tam; tam=$(stat -c%s "$KIT/iBSS.n81ap" 2>/dev/null || echo 0)
    if [ "$tam" = 145796 ]; then say "  OK  iBSS.n81ap (145796 bytes, iOS 4.1 — o certo)"
    else fail "iBSS.n81ap tem $tam bytes; o certo é 145796 (iOS 4.1). O de 68036 (6.1.6) NÃO boota."; ok=0; fi
  else
    fail "iBSS.n81ap ausente na pasta kit (vem no zip privado)."; ok=0
  fi
  if [ -f "$KIT/SHA256SUMS" ]; then
    if (cd "$KIT" && sha256sum -c --quiet SHA256SUMS) 2>/dev/null; then
      say "  OK  hashes conferem"
    else fail "hash não confere: extraia o kit de novo."; ok=0; fi
  fi
  for t in loadibec-syringe oibc; do
    [ -f "$KIT/host-tools/$t" ] || continue
    [ -x "$KIT/host-tools/$t" ] || chmod +x "$KIT/host-tools/$t" 2>/dev/null || true
    if ldd "$KIT/host-tools/$t" 2>/dev/null | grep -q "not found"; then
      fail "$t: biblioteca faltando."; falta_dep=1
    else say "  OK  host-tools/$t abre"; fi
  done
  command -v "${LSUSB%% *}" >/dev/null 2>&1 || { warn "lsusb faltando (usbutils)."; falta_dep=1; }
  if [ "$falta_dep" = 1 ]; then
    if [ "$MODE" = auto ]; then
      instalar_deps && exec "$0" "$MODE" || ok=0
    else
      say "Dependência faltando: rode sem --check para instalar, ou"
      say "instale libusb/readline/libcurl/usbutils pelo gerenciador."
    fi
  fi
  [ "$ok" = 1 ] && say "Verificação passou." || say "Corrija o acima antes de bootar."
  return $((1-ok))
}

esperar_usb() { # esperar_usb "05ac:1227" segundos "descrição"
  local id="$1" limite="$2" desc="$3" t=0
  while [ "$t" -lt "$limite" ]; do
    usb_tem "$id" && return 0
    sleep 1; t=$((t+1))
    [ $((t % 15)) = 0 ] && say "  ...ainda esperando $desc (${t}s, Ctrl+C cancela)"
  done
  return 1
}

ping_test() {
  step "6/6" "Testando a rede USB do iPod (172.16.1.1)"
  local t=0 limite=45
  [ "$SIM" = 1 ] && limite=4
  while [ "$t" -lt "$limite" ]; do
    if ping -c 1 -W 1 172.16.1.1 >/dev/null 2>&1; then
      say "OK: LuzOS vivo e respondendo pelo cabo USB."
      return 0
    fi
    # Interface nova sem endereço? Configura o lado do notebook.
    local iface
    iface=$(ip -o link show 2>/dev/null | awk -F': ' '{print $2}' | grep -E '^(usb|enx)' | head -1)
    if [ -n "${iface:-}" ] && ! ip addr show "$iface" 2>/dev/null | grep -q '172.16.1.2'; then
      say "  Interface $iface achada; configurando 172.16.1.2 nela..."
      $SUDO ip addr add 172.16.1.2/24 dev "$iface" 2>/dev/null || true
    fi
    sleep 2; t=$((t+2))
  done
  warn "Sem ping ainda. Se a interface está na tela, o boot deu certo;"
  warn "a rede USB é o próximo diagnóstico (foto da tela ajuda)."
  return 1
}

boot_auto() {
  check || exit 1
  log "=== luzos-boot $(date) kit=$KIT initrd=$INITRD ==="
  say ""
  say "Log desta sessão: $LOG"
  say "Antes: backup feito, bateria acima de 80%, cabo firme direto"
  say "no notebook (sem hub). Nada será gravado no iPod."
  printf 'Enter para começar (Ctrl+C cancela)... '; read -r _
  [ "$SIM" = 0 ] && { $SUDO -v || { fail "sudo recusado."; exit 1; }; }

  step "2/6" "Esperando o iPod em DFU"
  say "  Cabo conectado, iPod desligado: Power+Home juntos 10s,"
  say "  solte o Power e segure o Home mais 5s. Tela PRETA = DFU."
  if esperar_usb "05ac:1227" 300 "o DFU (tela preta)"; then
    say "  DFU detectado. Enviando OpeniBoot..."
  else
    fail "DFU não apareceu em 5 min. Confira cabo/porta e tente de novo."
    say "Nada foi enviado. Hard reset (Power+Home até a maçã) e repita."
    exit 1
  fi

  step "3/6" "Enviando OpeniBoot (loadibec + limera1n)"
  (cd "$KIT" && $SUDO ./host-tools/loadibec-syringe ipt_4g_openiboot.bin) 2>&1 | tee -a "$LOG"
  local rc=${PIPESTATUS[0]}
  if [ "$rc" != 0 ]; then
    fail "loadibec falhou (código $rc). Nada gravado; tela preta é o DFU."
    say "Tente outra porta USB, refaça o DFU e rode de novo."
    say "Log: $LOG (mande foto dele se repetir)."
    exit "$rc"
  fi

  step "4/6" "Esperando o OpeniBoot aparecer no USB"
  if esperar_usb "0525:1280" 60 "o OpeniBoot"; then
    say "  OpeniBoot no ar. Conectando o console..."
  else
    fail "OpeniBoot não apareceu no USB em 60s."
    say "Fotografe a tela do iPod. Hard reset e tente de novo; log: $LOG"
    exit 1
  fi

  step "5/6" "Enviando kernel + initrd e bootando (automático)"
  # Um comando por vez, esperando a confirmação do OpeniBoot no
  # output do oibc antes do próximo (ver cabeçalho). O output vai
  # para um arquivo de sessão que o script vigia; um tail mostra
  # ao vivo no terminal. stdbuf -oL força o oibc a entregar cada
  # linha na hora (sem isso o stdout em arquivo fica bufferizado
  # e a confirmação demora a aparecer).
  local fifo oibc_log oibc_pid tail_pid stdbuf_cmd=""
  fifo=$(mktemp -u /tmp/luzos-oibc.XXXXXX); mkfifo "$fifo"
  oibc_log="$LOG_DIR/oibc-$(date +%Y%m%d-%H%M%S).log"; : > "$oibc_log"
  command -v stdbuf >/dev/null 2>&1 && stdbuf_cmd="stdbuf -oL -eL"
  [ -z "$stdbuf_cmd" ] && warn "stdbuf não achado: confirmações podem demorar a aparecer."
  (cd "$KIT" && $SUDO $stdbuf_cmd ./host-tools/oibc < "$fifo" >> "$oibc_log" 2>&1) &
  oibc_pid=$!
  tail -n +1 -f "$oibc_log" 2>/dev/null &
  tail_pid=$!
  exec 3>"$fifo"

  enviar() { say "  > $1"; log "> $1"; printf '%s\n' "$1" >&3; }

  # esperar_ack "padrão" ocorrências timeout "descrição"
  esperar_ack() {
    local padrao="$1" alvo="$2" limite="$3" desc="$4" t=0 n
    while [ "$t" -lt "$limite" ]; do
      n=$(grep -c -F -- "$padrao" "$oibc_log" 2>/dev/null); n=${n:-0}
      if [ "$n" -ge "$alvo" ]; then
        say "  OK: $desc confirmado pelo OpeniBoot."
        sleep 1  # respiro para a recepção USB ser rearmada
        return 0
      fi
      sleep 1; t=$((t+1))
      [ $((t % 15)) = 0 ] && say "  ...aguardando $desc (${t}s de ${limite}s, Ctrl+C cancela)"
    done
    return 1
  }

  abortar_oibc() {
    fail "$1"
    say "Nada mais foi enviado e nada foi gravado no iPod."
    say "Hard reset (Power+Home até a maçã), refaça o DFU e use o"
    say "modo manual: ./luzos-boot.sh --manual"
    say "Log da sessão: $oibc_log (mande foto se repetir)."
    exec 3>&- 2>/dev/null || true
    kill "$tail_pid" "$oibc_pid" 2>/dev/null || true
    cat "$oibc_log" >> "$LOG" 2>/dev/null || true
    rm -f "$fifo"
    exit 1
  }

  local t_cmd="${LUZOS_TIMEOUT_CMD:-60}" t_arq="${LUZOS_TIMEOUT_ARQUIVO:-240}"

  esperar_ack "OiB client connected" 1 30 "console conectado" \
    || abortar_oibc "oibc não conectou no OpeniBoot em 30s."
  # "ACM: Ready." pode já ter passado; se não vier, segue após o
  # respiro — o clcd_dump com confirmação é o teste de verdade.
  esperar_ack "ACM: Ready." 1 15 "console pronto" \
    || { warn "sem 'ACM: Ready.'; aguardando o console assentar..."; sleep 3; }

  enviar "clcd_dump"
  esperar_ack "ACM: Done: clcd_dump" 1 "$t_cmd" "clcd_dump" \
    || abortar_oibc "clcd_dump sem confirmação em ${t_cmd}s."

  enviar "!zImage-n81-dtb"
  esperar_ack "ACM: Received file" 1 "$t_arq" "kernel recebido" \
    || abortar_oibc "kernel sem confirmação de recebimento em ${t_arq}s."

  enviar "kernel"
  esperar_ack "ACM: Done: kernel" 1 "$t_cmd" "comando kernel" \
    || abortar_oibc "comando kernel sem confirmação em ${t_cmd}s."

  enviar "!$INITRD"
  esperar_ack "ACM: Received file" 2 "$t_arq" "initrd recebido" \
    || abortar_oibc "initrd sem confirmação de recebimento em ${t_arq}s."

  enviar "initrd"
  esperar_ack "ACM: Done: initrd" 1 "$t_cmd" "comando initrd" \
    || abortar_oibc "comando initrd sem confirmação em ${t_cmd}s."

  enviar "boot"
  sleep 5
  exec 3>&-
  # oibc costuma sair quando o USB some no boot; não espera para sempre.
  local espera=0
  while kill -0 "$oibc_pid" 2>/dev/null && [ "$espera" -lt 10 ]; do
    sleep 1; espera=$((espera+1))
  done
  kill "$tail_pid" "$oibc_pid" 2>/dev/null || true
  cat "$oibc_log" >> "$LOG" 2>/dev/null || true
  rm -f "$fifo"
  say "  Boot enviado. A tela do iPod deve mostrar diagnóstico e"
  say "  depois a interface do LuzOS (fotografe o diagnóstico!)."

  ping_test || true
  say ""
  say "Pronto. Log salvo em: $LOG"
  say "Sair do LuzOS: Power+Home até a maçã — o iOS volta intacto."
}

case "$MODE" in
  --check) check ;;
  --ping) ping_test ;;
  --manual)
    if [ -x "$SCRIPT_DIR/boot-live.sh" ]; then exec "$SCRIPT_DIR/boot-live.sh" --boot
    else fail "boot-live.sh não encontrado ao lado deste script."; exit 1; fi ;;
  auto|--simular) boot_auto ;;
  --help|-h) say "Uso: $0 [--check|--manual|--ping|--simular]  (sem nada = boot automático)" ;;
  *) fail "modo desconhecido: $MODE"; exit 2 ;;
esac
