#!/bin/sh
# Falha se qualquer firmware proprietario/dado privado entrar na arvore.
set -u
cd "$(dirname "$0")/.." || exit 2
fail=0
for pat in 'iBSS*' '*.dfu' 'loco.bin' 'loco-wapi.bin' 'loco.txt' '*.mtprops' \
           '*.hcd' 'n81-touch-cal.bin' '*.ipsw' '*.cpio.gz' 'zImage*'; do
  found=$(find . -name "$pat" -print)
  if [ -n "$found" ]; then echo "PROIBIDO ($pat): $found"; fail=1; fi
done
# MAC real (ignora os ficticios 02:81:.. do gadget USB) e caminhos pessoais
if grep -rInE '([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}' . --exclude='*.ppm' --exclude='*.jpg' \
     | grep -vE '02:([0-9A-Fa-f]{2}:){4}[0-9A-Fa-f]{2}' | grep -v verificar-sem-blobs; then
  echo "PROIBIDO: possivel MAC real acima"; fail=1
fi
if grep -rInE '/home/[a-z]+/|192\.168\.' . --exclude='*.ppm' --exclude='*.jpg' \
     | grep -v verificar-sem-blobs; then
  echo "PROIBIDO: caminho pessoal/IP local acima"; fail=1
fi
[ "$fail" -eq 0 ] && echo "OK: nenhum blob privado na arvore."
exit "$fail"
