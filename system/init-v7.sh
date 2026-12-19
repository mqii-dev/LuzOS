#!/bin/sh
# init de DIAGNOSTICO v7 - iPod touch 4 (n81ap), RAM-only.
# USB gadget configfs (ECM+RNDIS+ACM) dono unico do UDC; botoes
# gpio-keys-polled; tela de diagnostico antes da UI; log em
# /tmp/diag.log (acessivel pelo shell ACM ttyGS0 / nc 172.16.1.1:2323).
mount -t proc proc /proc 2>/dev/null
mount -t sysfs sysfs /sys 2>/dev/null
mount -t devtmpfs devtmpfs /dev 2>/dev/null || mount -t tmpfs tmpfs /dev
mkdir -p /dev/pts /run /tmp /sys/kernel/config /sys/kernel/debug
mount -t devpts devpts /dev/pts 2>/dev/null
mount -t tmpfs tmpfs /tmp 2>/dev/null
mount -t configfs configfs /sys/kernel/config 2>/dev/null
mount -t debugfs debugfs /sys/kernel/debug 2>/dev/null
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
LOG=/tmp/diag.log
echo "=== n81ap Linux v7 DIAG (RAM-only) ==="
uname -a; cat /proc/cmdline; free 2>/dev/null | head -2

setup_usb() {
  # espera o UDC (dwc2 pode vir de probe adiado)
  UDC=""
  for i in $(seq 1 20); do
    UDC=$(ls /sys/class/udc 2>/dev/null | head -1)
    [ -n "$UDC" ] && break
    sleep 1
  done
  echo "UDC: ${UDC:-NENHUM (dwc2 nao probou? ver dmesg)}"
  [ -z "$UDC" ] && return 1
  G=/sys/kernel/config/usb_gadget/n81
  if [ ! -d "$G" ]; then
    mkdir -p "$G" || { echo "configfs: mkdir gadget FALHOU"; return 1; }
    echo 0x1d6b > "$G/idVendor"; echo 0x0104 > "$G/idProduct"
    echo 0x0200 > "$G/bcdUSB"
    mkdir -p "$G/strings/0x409" "$G/configs/c.1/strings/0x409"
    echo "n81ap-diag" > "$G/strings/0x409/serialnumber"
    echo "Linux" > "$G/strings/0x409/manufacturer"
    echo "iPod touch 4 Linux v7" > "$G/strings/0x409/product"
    echo "ECM+RNDIS+ACM" > "$G/configs/c.1/strings/0x409/configuration"
    echo 250 > "$G/configs/c.1/MaxPower"
    # MACs fixos locais: host .2 / device .1 (evita MAC aleatorio a cada boot)
    mkdir -p "$G/functions/ecm.usb0" "$G/functions/rndis.usb0" "$G/functions/acm.usb0"
    echo "02:81:00:00:00:01" > "$G/functions/ecm.usb0/dev_addr"
    echo "02:81:00:00:00:02" > "$G/functions/ecm.usb0/host_addr"
    echo "02:81:00:00:00:01" > "$G/functions/rndis.usb0/dev_addr"
    echo "02:81:00:00:00:02" > "$G/functions/rndis.usb0/host_addr"
    # descritores MS p/ RNDIS no Windows (inofensivo no Linux)
    echo 1 > "$G/os_desc/use" 2>/dev/null
    echo 0xcd > "$G/os_desc/b_vendor_code" 2>/dev/null
    echo MSFT100 > "$G/os_desc/qw_sign" 2>/dev/null
    echo RNDIS > "$G/functions/rndis.usb0/os_desc/interface.rndis/compatible_id" 2>/dev/null
    echo 5162001 > "$G/functions/rndis.usb0/os_desc/interface.rndis/sub_compatible_id" 2>/dev/null
    ln -s "$G/functions/rndis.usb0" "$G/configs/c.1/" 2>/dev/null
    ln -s "$G/functions/ecm.usb0" "$G/configs/c.1/" 2>/dev/null
    ln -s "$G/functions/acm.usb0" "$G/configs/c.1/" 2>/dev/null
    ln -s "$G/configs/c.1" "$G/os_desc/" 2>/dev/null
  fi
  echo "$UDC" > "$G/UDC" && echo "USB gadget ligado em $UDC" || echo "USB gadget: bind FALHOU"
  for i in $(seq 1 10); do ip link show usb0 >/dev/null 2>&1 && break; sleep 1; done
  if ip link show usb0 >/dev/null 2>&1; then
    ip addr add 172.16.1.1/24 dev usb0 2>/dev/null
    ip link set usb0 up
    echo "rede: usb0 = 172.16.1.1/24 (no notebook: ip addr add 172.16.1.2/24 dev <iface>; ping 172.16.1.1)"
  else
    echo "rede: usb0 NAO apareceu (ver dmesg | grep -i dwc2)"
  fi
}
setup_usb

# vigia tardia: se o UDC/usb0 so aparecer depois, configura (2 min)
( for i in $(seq 1 24); do
    sleep 5
    if ! ip addr show usb0 2>/dev/null | grep -q 172.16.1.1; then setup_usb >>"$LOG" 2>&1; fi
  done ) &

diag_summary() {
  echo "----- DIAG $(cat /proc/uptime | cut -d' ' -f1)s -----"
  echo "[rede]"; ip -brief link 2>/dev/null; ip -brief addr 2>/dev/null
  echo "[UDC] $(ls /sys/class/udc 2>/dev/null)  [gadget] $(cat /sys/kernel/config/usb_gadget/n81/UDC 2>/dev/null)"
  echo "[input/botoes/touch]"; ls /dev/input/ 2>/dev/null
  grep -E "^N: Name|^H: Handlers" /proc/bus/input/devices 2>/dev/null
  echo "[wifi]"; ls /sys/class/net/ 2>/dev/null; rfkill list 2>/dev/null | head -6
  dmesg 2>/dev/null | grep -iE "brcm|sdio|mmc|wlan" | tail -5
  echo "[usb/dwc2]"; dmesg 2>/dev/null | grep -iE "dwc2|gadget|udc|s5l8702" | tail -8
  echo "[gpio]"; dmesg 2>/dev/null | grep -iE "gpio|button" | tail -5
  echo "[touch] $(cat /sys/bus/platform/devices/82100000.touchscreen/state 2>/dev/null || echo sem-state)"
  dmesg 2>/dev/null | grep -i "n81-touch" | tail -8
  echo "[wifi-test] rode 'wifi-test' no shell p/ detalhe; 'wifi-connect' p/ associar"
  echo "[dmesg tail]"; dmesg 2>/dev/null | tail -15
  echo "----- fim diag (log: /tmp/diag.log; rode 'diag' no shell) -----"
}
cp /usr/bin/diag /tmp/diag 2>/dev/null
diag_summary | tee -a "$LOG"
echo "Tela de diag por 12s... (Home desbloqueia a UI depois; Vol navega; Power volta)"
sleep 12
diag_summary >>"$LOG" 2>&1

# shell serial ACM + shell nc (so rede USB local, teste em RAM)
if [ -e /dev/ttyGS0 ]; then
  ( while true; do setsid sh -c 'exec sh </dev/ttyGS0 >/dev/ttyGS0 2>&1'; sleep 1; done ) &
fi
( while true; do nc -l -p 2323 -e /bin/sh 2>/dev/null || sleep 5; done ) &

if [ -e /dev/fb0 ] && [ -x /usr/bin/n81-ui ]; then
  echo "n81-ui: iniciando (Home=desbloquear/confirmar Vol=navegar Power=voltar)"
  setsid sh -c 'exec /usr/bin/n81-ui --fb --theme /usr/share/n81-ui/themes/aurora.json >/tmp/n81-ui.log 2>&1' &
else
  echo "n81-ui: sem /dev/fb0"
fi
echo "Shell de emergencia no console. 'diag' repete o resumo."
exec setsid sh -c 'exec sh </dev/console >/dev/console 2>&1'
