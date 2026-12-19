#!/bin/sh
# wifi-connect 'SSID' 'SENHA' -- associacao manual no initramfs (RAM-only)
# Nada e gravado em NAND; a config vive em /tmp e some no reboot.
# So faz sentido se wifi-test mostrar wlan0 + scan enxergando redes.
set -eu
SSID="${1:?uso: wifi-connect 'SSID' 'SENHA'}"
PASS="${2:?uso: wifi-connect 'SSID' 'SENHA'}"
ip link set wlan0 up
wpa_passphrase "$SSID" "$PASS" > /tmp/wpa.conf
echo "subindo wpa_supplicant (log em /tmp/wpa.log)..."
wpa_supplicant -B -i wlan0 -D nl80211 -c /tmp/wpa.conf -f /tmp/wpa.log
sleep 5
wpa_cli -i wlan0 status || true
echo "pedindo IP via DHCP (udhcpc)..."
udhcpc -i wlan0 -n -q -t 10 || echo "DHCP falhou; ver /tmp/wpa.log e: wpa_cli -i wlan0 status"
ip addr show wlan0
ip route
echo "teste: ping -c3 <gateway>  (gateway aparece no ip route)"
