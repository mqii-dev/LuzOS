#!/bin/sh
# wifi-test -- diagnostico Wi-Fi BCM4329 no n81ap (RAM-only, build v2)
# Uso no shell do initramfs:  wifi-test [scan]
# Nao promete associacao: mostra ate onde o bring-up chegou.
# Ordem de leitura: MMC enumerou? brcmfmac ligou? firmware carregou?
# wlan0 existe? scan enxerga redes?
echo "=== wifi-test $(date 2>/dev/null) ==="
echo "--- cmdline:"; cat /proc/cmdline
echo "--- firmware no rootfs:"
ls -l /lib/firmware/brcm/ 2>&1
echo "--- MMC/SDIO no sysfs:"
ls /sys/class/mmc_host/ 2>&1
for d in /sys/bus/sdio/devices/*; do
	[ -e "$d" ] || continue
	echo "$d vendor=$(cat $d/vendor 2>/dev/null) device=$(cat $d/device 2>/dev/null) class=$(cat $d/class 2>/dev/null)"
done
echo "--- interfaces:"
ip link 2>&1 || ifconfig -a 2>&1
echo "--- rfkill:"
rfkill list 2>&1
echo "--- dmesg (mmc/sdio/brcm/gpio/pmgr/firmware):"
dmesg 2>/dev/null | grep -iE 'mmc|sdio|brcm|s5l8930|firmware|wlan|cfg80211' | tail -n 80
# Se wlan0 existe, tenta subir e (opcional) escanear -- sem associar.
if ip link show wlan0 >/dev/null 2>&1; then
	echo "--- wlan0 existe; subindo interface"
	ip link set wlan0 up 2>&1
	sleep 1
	ip link show wlan0
	iw dev wlan0 info 2>&1
	if [ "$1" = "scan" ]; then
		echo "--- scan (pode demorar; Ctrl-C se travar):"
		iw dev wlan0 scan 2>&1 | grep -E 'BSS |SSID:|signal:|freq:' | head -n 60
	fi
	echo "Para associar (rede dela, digitado na hora, nada gravado):"
	echo "  wifi-connect 'NOME_DA_REDE' 'SENHA'"
else
	echo "--- wlan0 NAO existe. Diagnostico pelo dmesg acima:"
	echo "  sem mmc0            -> gate PMGR/GPIO/pinmux/power do chip"
	echo "  mmc0 sem SDIO       -> reset (GPIO6) ou power do chip"
	echo "  SDIO 02d0:4329/432f -> host ok; problema e brcmfmac/firmware"
	echo "  'Direct firmware load failed' -> nome/caminho do firmware"
	echo "  'Unknown chip'      -> chip ID novo; anotar o numero"
fi
echo "=== fim wifi-test ==="
