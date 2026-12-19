#!/usr/bin/env bash
# boot-live.sh — boot de TESTE (RAM-only) do Linux no iPod touch 4
# a partir de um pendrive Linux live (Ubuntu "Try Ubuntu").
#
# Uso:
#   ./boot-live.sh --check   # so confere arquivos/ambiente, NAO toca no iPod
#   ./boot-live.sh --boot    # guia o boot, com confirmacao (SIM) antes de
#                            # cada passo que fala com o aparelho
#   ./boot-live.sh --ping    # so testa ping 172.16.1.1 e mostra "ip addr"
#
# Pasta do kit: por padrao ./kit ao lado deste script. Outras opcoes:
#   KIT=/caminho/do/kit ./boot-live.sh --check
# (sem ./kit, tenta ../build/boot-kit-ui-test, util no repositorio.)
#
# Avisos honestos:
# - Tudo roda somente em RAM. Nada escreve em NAND/NOR do iPod.
#   Hard reset (Power + Home ate a maca) volta ao iOS intacto.
# - Este e o caminho CONFIAVEL: no Linux live o USB e direto, sem o
#   usbipd do WSL que perdeu o iPod na reenumeracao em 2026-12-13
#   ("Connection failed / Unable to reconnect" + segfault).
# - Este script nao baixa firmware nenhum e nao apaga arquivo nenhum.
#   O iBSS.n81ap precisa ja estar na pasta do kit (vem no zip privado
#   de testes dela; ele NAO vem neste script nem no zip sem blobs).
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
KIT="${KIT:-$SCRIPT_DIR/kit}"
[ -d "$KIT" ] || KIT="$SCRIPT_DIR/../build/boot-kit-ui-test"
MODE="${1:---check}"

# Initrd: prefere o com interface de teste; aceita o initramfs simples
# do kit de primeiro boot, se for esse o kit presente.
INITRD="initramfs-ui-test.cpio.gz"
[ -f "$KIT/$INITRD" ] || INITRD="initramfs.cpio.gz"

say() { printf '%s\n' "$*"; }
warn() { printf 'AVISO: %s\n' "$*"; }
fail() { printf 'ERRO: %s\n' "$*"; }

confirm() {
  # confirm "pergunta" — so continua se digitar SIM
  printf '%s\nDigite SIM para continuar (qualquer outra coisa cancela): ' "$1"
  read -r ans
  [ "$ans" = "SIM" ] || { say "Cancelado. Nada foi enviado ao iPod neste passo."; exit 1; }
}
pause_enter() { printf '%s\nPressione Enter quando estiver pronto... ' "$1"; read -r _; }

apt_hint() {
  say "No Ubuntu live, instale as dependencias (precisa de internet/Wi-Fi):"
  say "  sudo apt update"
  say "  sudo apt install -y libusb-1.0-0 libreadline8t64 libcurl4t64 usbutils iputils-ping unzip"
  say "Se algum nome nao existir na sua versao, tente libreadline8 e libcurl4"
  say "no lugar de libreadline8t64/libcurl4t64 (mudanca de nome no Ubuntu 24.04)."
}

check() {
  local ok=1
  say "== Checagem (nao toca no iPod) =="
  say "Pasta do kit: $KIT"
  if grep -qi microsoft /proc/sys/kernel/osrelease 2>/dev/null; then
    warn "Isto parece WSL, nao o pendrive live. Funciona para conferir"
    warn "arquivos, mas para o BOOT use o pendrive (o WSL ja perdeu o"
    warn "iPod na troca de identidade USB; veja o guia do pendrive)."
  else
    say "OK: Linux direto (live ou instalado), sem WSL no meio do USB."
  fi
  for f in ipt_4g_openiboot.bin zImage-n81-dtb "$INITRD" \
           host-tools/loadibec-syringe host-tools/oibc SHA256SUMS; do
    if [ -f "$KIT/$f" ]; then say "OK: $f"; else fail "faltando: $KIT/$f"; ok=0; fi
  done
  if [ -f "$KIT/iBSS.n81ap" ]; then
    warn "iBSS.n81ap presente: este kit e PRIVADO, nao compartilhe a pasta."
  else
    warn "iBSS.n81ap ausente: sem ele o loadibec-syringe tenta baixar da Apple."
    warn "Copie o iBSS.n81ap do seu kit privado (zip v2, pasta kit) para:"
    warn "  $KIT/iBSS.n81ap"
    warn "Nunca baixe iBSS de site aleatorio."
    ok=0
  fi
  if [ -f "$KIT/SHA256SUMS" ]; then
    say "-- Conferindo hashes (sha256sum -c) --"
    if (cd "$KIT" && sha256sum -c SHA256SUMS); then
      say "OK: hashes conferem."
    else
      fail "hash nao confere: arquivo corrompido ou trocado. Extraia/copie de novo."
      ok=0
    fi
  fi
  for t in loadibec-syringe oibc; do
    if [ -f "$KIT/host-tools/$t" ]; then
      [ -x "$KIT/host-tools/$t" ] || chmod +x "$KIT/host-tools/$t" 2>/dev/null || true
      if ldd "$KIT/host-tools/$t" 2>/dev/null | grep -q "not found"; then
        fail "$t: biblioteca faltando."
        apt_hint
        ok=0
      else
        say "OK: host-tools/$t abre (bibliotecas presentes)."
      fi
    fi
  done
  if command -v lsusb >/dev/null 2>&1; then
    say "-- USB visivel agora (lsusb) --"; lsusb || true
    say "DFU do iPod aparece como 05ac:1227. Se ele nao esta em DFU agora,"
    say "e normal nao aparecer nesta checagem."
  else
    warn "lsusb nao instalado (sudo apt install usbutils). Nao bloqueia,"
    warn "mas ajuda muito a diagnosticar o DFU. Instale antes do boot."
  fi
  command -v ping >/dev/null 2>&1 || warn "ping nao encontrado (sudo apt install iputils-ping)."
  command -v ip >/dev/null 2>&1 || warn "comando ip nao encontrado (sudo apt install iproute2)."
  if [ "$ok" = 1 ]; then say "== Checagem passou. Proximo: ./boot-live.sh --boot =="; return 0
  else say "== Checagem com problemas (veja acima). Corrija antes do boot. =="; return 1; fi
}

ping_test() {
  say "== Teste da rede USB (gadget) =="
  if command -v ip >/dev/null 2>&1; then
    say "-- Interfaces de rede (ip addr) --"
    ip addr || true
    say "Procure uma interface nova (usb0, enx... ou parecida) que so"
    say "aparece com o Linux rodando no iPod."
  fi
  say "-- ping 172.16.1.1 (o Linux no iPod) --"
  if ping -c 3 -W 2 172.16.1.1; then
    say "OK: o Linux esta VIVO no iPod (respondeu no USB), mesmo se a"
    say "tela estiver preta. Fotografe/anote isso."
    return 0
  else
    say "Sem resposta ainda. Se a interface USB nova existe mas sem"
    say "endereco, configure o lado do notebook (troque usb0 pelo nome"
    say "que apareceu no ip addr) e teste de novo:"
    say "  sudo ip addr add 172.16.1.2/24 dev usb0"
    say "  ping 172.16.1.1"
    say "Se nenhuma interface nova apareceu, o kernel pode nao ter"
    say "chegado ao gadget USB; anote em que etapa parou."
    return 1
  fi
}

boot() {
  check || { fail "Corrija a checagem antes de bootar."; exit 1; }

  # Log datado: guarda a saida do loadibec (tee) e a sessao do oibc
  # (comando "script", se existir), incluindo o clcd_dump.
  LOG_DIR="$SCRIPT_DIR/logs"
  mkdir -p "$LOG_DIR" 2>/dev/null || LOG_DIR="$SCRIPT_DIR"
  LOG="$LOG_DIR/boot-live-$(date +%Y%m%d-%H%M%S).log"
  : >> "$LOG" 2>/dev/null || LOG="/tmp/boot-live-$(date +%Y%m%d-%H%M%S).log"
  say ""
  say "Log desta sessao: $LOG"
  say "(Se a persistencia do pendrive estiver ativa, ele fica salvo"
  say " entre reinicializacoes. Fotografe a tela tambem, por garantia.)"
  {
    say "=== boot-live.sh $(date) kit=$KIT initrd=$INITRD ==="
  } >> "$LOG" 2>/dev/null || true

  say ""
  say "== Boot de teste em RAM pelo pendrive Linux live =="
  say "Antes: backup no iTunes feito, bateria acima de 80%, cabo de"
  say "30 pinos firme, direto no notebook (sem hub USB, se possivel)."
  say "Nada sera gravado no iPod. Para sair a qualquer momento:"
  say "Power + Home ate a maca."
  confirm "O backup esta feito e a bateria esta acima de 80%?"

  say ""
  say "1) Coloque o iPod em DFU:"
  say "   - Conecte o cabo, desligue o iPod."
  say "   - Segure Power + Home JUNTOS por 10 segundos (conte devagar)."
  say "   - Solte o Power e continue segurando o Home por mais 5 segundos."
  say "   - A tela fica PRETA (se aparecer a maca, segurou demais; se"
  say "     aparecer o desenho do cabo/iTunes, e recuperacao, nao DFU;"
  say "     nos dois casos desligue e tente de novo)."
  pause_enter "iPod em DFU (tela preta) e conectado no notebook?"
  if command -v lsusb >/dev/null 2>&1; then
    lsusb || true
    if lsusb 2>/dev/null | grep -qi "05ac:1227"; then
      say "OK: DFU detectado (05ac:1227)."
    else
      warn "DFU (05ac:1227) NAO visto no lsusb."
      say "Confira: tela realmente preta? Cabo firme? Tente outra porta"
      say "USB do notebook (de preferencia USB 2.0, sem hub) e refaca o DFU."
      say "Sem o DFU no lsusb, nao adianta enviar o OpeniBoot."
      confirm "Mesmo sem ver o DFU no lsusb, quer tentar enviar assim mesmo?"
    fi
  else
    warn "Sem lsusb nao da para confirmar o DFU. Instale usbutils se puder."
    confirm "Continuar mesmo sem confirmar o DFU pelo lsusb?"
  fi

  confirm "Enviar o OpeniBoot agora? (loadibec-syringe, a partir da pasta do kit)"
  say "-- loadibec-syringe (saida tambem no log) --" | tee -a "$LOG"
  (cd "$KIT" && sudo ./host-tools/loadibec-syringe ipt_4g_openiboot.bin) 2>&1 | tee -a "$LOG"
  rc=${PIPESTATUS[0]}
  if [ "$rc" -ne 0 ]; then
    say ""
    fail "loadibec-syringe terminou com erro (codigo $rc). Parando aqui."
    say "Diagnostico provavel, nesta ordem:"
    say "  1. iPod nao estava em DFU de verdade (tela preta, 05ac:1227"
    say "     no lsusb). Refaça os tempos dos botoes com calma."
    say "  2. Cabo/porta: troque de porta USB (sem hub), confira o cabo."
    say "  3. iBSS.n81ap faltando ou na pasta errada (a checagem acima"
    say "     teria avisado; ele fica DENTRO da pasta kit)."
    say "  4. 'Connection failed / Unable to reconnect': no pendrive"
    say "     live isso e bem menos esperado que no WSL; se aparecer,"
    say "     fotografe a tela inteira do terminal."
    say "Isso NAO gravou nada no iPod; a tela preta e o DFU."
    say "Para tentar de novo: hard reset (Power + Home ate a maca),"
    say "volte ao DFU e rode ./boot-live.sh --boot desde o comeco."
    say "Log salvo em: $LOG — mande ele (ou foto) para a Muse."
    exit "$rc"
  fi

  say ""
  say "Se deu certo, a tela do iPod mostra o console/menu do OpeniBoot."
  say "Fotografe essa tela! O iPod muda de identidade USB agora; no"
  say "Linux live nao precisa reanexar nada (diferente do WSL), so"
  say "esperar alguns segundos."
  sleep 3
  if command -v lsusb >/dev/null 2>&1; then
    say "-- lsusb depois do OpeniBoot --"; lsusb || true
  fi
  pause_enter "OpeniBoot na tela do iPod?"

  say ""
  say "2) Vou abrir o console do OpeniBoot (oibc). Dentro dele, digite"
  say "   NESTA ordem, uma linha de cada vez, esperando o prompt voltar:"
  say "     clcd_dump"
  say "   ANTES de continuar, fotografe/copie TODA a saida do clcd_dump,"
  say "   principalmente o bloco 'UI0 regs': ele guarda o endereco real"
  say "   da tela, que hoje e um chute no kernel. (A sessao tambem fica"
  say "   gravada no log, mas a foto e a garantia.) So depois dele:"
  say "     !zImage-n81-dtb"
  say "     kernel"
  say "     !$INITRD"
  say "     initrd"
  say "     boot"
  say "   (!arquivo envia o arquivo; kernel/initrd marcam o que foi"
  say "    enviado; boot inicia o Linux. Cada envio pode demorar.)"
  confirm "Abrir o oibc agora?"
  say "-- sessao oibc (clcd_dump primeiro!) --" >> "$LOG" 2>/dev/null || true
  if command -v script >/dev/null 2>&1; then
    # "script" grava a sessao interativa inteira no log, sem quebrar
    # o terminal do oibc (um tee simples quebraria a edicao de linha).
    (cd "$KIT" && script -q -a -c "sudo ./host-tools/oibc" "$LOG")
  else
    warn "comando 'script' nao encontrado: a sessao do oibc nao sera"
    warn "gravada no log. Fotografe o clcd_dump com atencao redobrada."
    (cd "$KIT" && sudo ./host-tools/oibc)
  fi

  say ""
  say "3) Depois do boot, sucesso pode ser qualquer um destes:"
  say "   A) Texto do kernel/shell na tela do iPod."
  say "   B) Interface de teste desenhada (relogio grande, pilula)."
  say "   C) Tela preta/congelada, MAS ping respondendo (kernel vivo)."
  say "Fotografe a tela do iPod do jeito que ela ficou."
  say "Espere ~15 segundos apos o 'boot' antes de testar o ping."
  pause_enter "Ja esperou e fotografou a tela do iPod?"
  ping_test || true
  say ""
  say "Log desta sessao: $LOG"
  say "Para sair do Linux no iPod: hard reset Power + Home ate a maca."
  say "O iOS volta sem alteracoes, porque tudo rodou so na memoria."
  say "Para sair do Ubuntu live: desligue pelo menu, tire o pendrive e"
  say "ligue o notebook de novo — o Windows volta normal."
}

case "$MODE" in
  --check) check ;;
  --boot) boot ;;
  --ping) ping_test ;;
  --help|-h) say "Uso: $0 [--check|--boot|--ping]   (KIT=/caminho/do/kit para outra pasta)";;
  *) fail "modo desconhecido: $MODE (use --check, --boot ou --ping)"; exit 2 ;;
esac
