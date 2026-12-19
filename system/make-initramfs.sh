#!/bin/sh
# Monta initramfs minimo Alpine ARMv7 para o iPod touch 4 (n81ap), boot em RAM.
# Uso: ./make-initramfs.sh [caminho-do-minirootfs.tar.gz]
set -eu
cd "$(dirname "$0")"
ROOTFS_TAR="${1:-downloads/alpine-minirootfs-3.25.0-armv7.tar.gz}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/rootfs"
tar -xzf "$ROOTFS_TAR" -C "$WORK/rootfs"
cd "$WORK/rootfs"
mkdir -p proc sys dev run tmp etc
# Nos de dispositivo basicos (caso devtmpfs nao monte)
[ -e dev/console ] || mknod -m 600 dev/console c 5 1 2>/dev/null || true
[ -e dev/null ] || mknod -m 666 dev/null c 1 3 2>/dev/null || true
cat > init <<'INIT'
#!/bin/sh
# init minimo fase 1: console/framebuffer + USB gadget ethernet (se kernel suportar)
mount -t proc proc /proc 2>/dev/null
mount -t sysfs sysfs /sys 2>/dev/null
mount -t devtmpfs devtmpfs /dev 2>/dev/null || mount -t tmpfs tmpfs /dev
mkdir -p /dev/pts /run
mount -t devpts devpts /dev/pts 2>/dev/null
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
echo "=== n81ap Linux (RAM-only) ==="
uname -a
cat /proc/cmdline
free 2>/dev/null || cat /proc/meminfo | head -3
# USB gadget ethernet via configfs (precisa CONFIG_USB_CONFIGFS + UDC s5l8930)
if [ -d /sys/kernel/config ]; then
  mount -t configfs configfs /sys/kernel/config 2>/dev/null
  G=/sys/kernel/config/usb_gadget/n81
  if mkdir -p "$G" 2>/dev/null; then
    echo 0x1d6b > "$G/idVendor"; echo 0x0104 > "$G/idProduct"
    mkdir -p "$G/strings/0x409" "$G/configs/c.1/strings/0x409" "$G/functions/ecm.usb0"
    echo "n81ap" > "$G/strings/0x409/product"
    echo "Linux" > "$G/strings/0x409/manufacturer"
    echo "ecm" > "$G/configs/c.1/strings/0x409/configuration"
    ln -s "$G/functions/ecm.usb0" "$G/configs/c.1/" 2>/dev/null
    UDC=$(ls /sys/class/udc 2>/dev/null | head -1)
    [ -n "$UDC" ] && echo "$UDC" > "$G/UDC" && echo "USB gadget ECM em $UDC"
  fi
fi
# Rede no gadget, se existir
for i in usb0 eth0; do
  if ip link show "$i" >/dev/null 2>&1; then
    ip addr add 172.16.1.1/24 dev "$i" 2>/dev/null
    ip link set "$i" up
    echo "rede: $i = 172.16.1.1/24 (host: 172.16.1.2)"
    break
  fi
done
ip addr 2>/dev/null | grep -E "inet |^[0-9]"
echo "Shell de emergencia. 'dmesg' para o log do kernel."
# Shell no console (framebuffer/serial) e, se houver ttyGS0, tambem la
if [ -e /dev/ttyGS0 ]; then
  setsid sh -c 'exec sh </dev/ttyGS0 >/dev/ttyGS0 2>&1' &
fi
exec setsid sh -c 'exec sh </dev/console >/dev/console 2>&1'
INIT
chmod +x init
# hostname e banner
echo "n81ap" > etc/hostname
find . -print0 | cpio --null -ov --format=newc 2>/dev/null | gzip -9 > "$OLDPWD/initramfs.cpio.gz"
cd "$OLDPWD"
ls -lh initramfs.cpio.gz
sha256sum initramfs.cpio.gz
