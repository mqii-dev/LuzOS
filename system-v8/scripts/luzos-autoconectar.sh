#!/bin/sh
# Reconecta numa rede Wi-Fi salva (chamar no init, depois do driver subir).
# Sem wlan0 ou sem rede salva: sai sem erro fatal - o boot continua.
# Depende do driver Wi-Fi enumerar wlan0 (ainda nao provado no aparelho).
export PATH=/usr/sbin:/sbin:/usr/bin:/bin:$PATH
LUZSYS=${LUZSYS:-/usr/bin/luzsys}
[ -x "$LUZSYS" ] || LUZSYS=luzsys
if [ ! -e /sys/class/net/wlan0 ]; then
  echo "luzos-autoconectar: sem wlan0 (driver Wi-Fi nao provado); pulando"
  exit 0
fi
"$LUZSYS" wifi autoconectar || echo "luzos-autoconectar: nao conectou (ver luzsys wifi status)"
