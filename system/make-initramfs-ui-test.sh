#!/bin/sh
# Monta initramfs-ui-test.cpio.gz + boot-kit-ui-test/ a partir do
# initramfs Alpine existente, SEM alterar os artefatos originais.
# Uso: ./system/make-initramfs-ui-test.sh   (a partir de ui-test/)
set -eu
cd "$(dirname "$0")/.."
ROOT="$(cd ../.. && pwd)"            # ~/workspace
PROJ="$ROOT/ipod-touch4-linux"
BASE="$PROJ/build/initramfs.cpio.gz"
OUT="$PROJ/build/initramfs-ui-test.cpio.gz"
KIT="$PROJ/build/boot-kit-ui-test"
[ -f "$BASE" ] || { echo "falta $BASE"; exit 1; }
[ -f build/n81-ui-arm ] || { echo "compile antes: make build/n81-ui-arm"; exit 1; }
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/rootfs"
cd "$WORK/rootfs"
zcat "$BASE" | cpio -idm --quiet
# interface + temas
mkdir -p usr/bin usr/share/n81-ui/themes
cp "$PROJ/ui-test/build/n81-ui-arm" usr/bin/n81-ui
chmod +x usr/bin/n81-ui
cp "$PROJ/ui-test/themes/"*.json usr/share/n81-ui/themes/
# /init: mantem rede USB + shell; interface sobe em segundo plano se
# houver /dev/fb0, sem travar o boot se nao houver.
python3 - <<'PY'
import pathlib
p = pathlib.Path("init"); s = p.read_text()
snippet = '''
# Interface de teste (nao bloqueia o shell; sem fb0, so registra e segue)
if [ -e /dev/fb0 ] && [ -x /usr/bin/n81-ui ]; then
  echo "n81-ui: iniciando interface de teste em /dev/fb0"
  setsid sh -c 'exec /usr/bin/n81-ui --fb --theme /usr/share/n81-ui/themes/aurora.json >/tmp/n81-ui.log 2>&1' &
else
  echo "n81-ui: sem /dev/fb0, interface nao iniciada (shell normal)"
fi
'''
marker = 'echo "Shell de emergencia.'
assert marker in s and "n81-ui" not in s
s = s.replace(marker, snippet + marker)
p.write_text(s)
PY
chmod +x init
find . -print0 | cpio --null -o --format=newc --quiet | gzip -9 > "$OUT"
cd "$PROJ"
# kit compartilhavel de teste: copia do boot-kit SEM iBSS/blobs,
# trocando o initramfs pelo de interface.
rm -rf "$KIT"
mkdir -p "$KIT/host-tools"
cp build/boot-kit/ipt_4g_openiboot.bin build/boot-kit/zImage-n81 \
   build/boot-kit/zImage-n81-dtb build/boot-kit/s5l8930-apple-n81.dtb "$KIT/"
cp build/boot-kit/host-tools/* "$KIT/host-tools/"
cp "$OUT" "$KIT/initramfs-ui-test.cpio.gz"
cp ui-test/themes/*.json "$KIT/" 2>/dev/null || true
mkdir -p "$KIT/themes" && mv "$KIT"/*.json "$KIT/themes/"
cat > "$KIT/README.md" <<'EOF'
# Kit de boot de TESTE com interface — iPod touch 4 (n81ap)

Igual ao kit de primeiro boot, mas com `initramfs-ui-test.cpio.gz`:
Alpine minimo + interface de teste `n81-ui` (tela de bloqueio, tela
inicial, apps de teste, temas). Tudo roda somente em RAM; nada escreve
em NAND/NOR; hard reset (Power + Home) volta ao iOS intacto.

Este kit NAO contem iBSS nem nenhum blob proprietario. Para bootar,
coloque nesta pasta o seu `iBSS.n81ap` (extraido do seu IPSW) — ou use
o zip privado de testes, que ja vem com ele, sem compartilhar.

Sequencia no oibc (igual ao kit original, trocando o initrd):
  !zImage-n81-dtb
  kernel
  !initramfs-ui-test.cpio.gz
  initrd
  boot

Sucesso: console do kernel e/ou gadget USB 172.16.1.1; se /dev/fb0
existir, a interface de teste desenha na tela (Enter desbloqueia se
houver teclado; touch ainda nao tem driver). Se a tela ficar preta
mas o USB responder, o kernel esta vivo — anote/fotografe os logs.
EOF
cd "$KIT" && sha256sum ipt_4g_openiboot.bin zImage-n81 zImage-n81-dtb \
  s5l8930-apple-n81.dtb initramfs-ui-test.cpio.gz host-tools/* > SHA256SUMS
ls -lh "$OUT" "$KIT"
sha256sum "$OUT"
cat "$KIT/SHA256SUMS"
