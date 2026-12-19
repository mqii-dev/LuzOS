#!/bin/sh
# Gera o relatorio de diagnostico e mostra onde ficou.
# O testador envia esse arquivo (USB/Drive/e-mail, conforme o que funcionar).
export PATH=/usr/sbin:/sbin:/usr/bin:/bin:$PATH
LUZSYS=${LUZSYS:-/usr/bin/luzsys}
[ -x "$LUZSYS" ] || LUZSYS=luzsys
exec "$LUZSYS" diagnostico "$@"
