#!/bin/sh
# Instala a frente C num rootfs/initramfs JA EXTRAIDO (nao monta kit,
# nao gera cpio, nao toca no aparelho). Uso:
#   scripts/instalar-no-rootfs.sh /caminho/do/initramfs-root
# Requer build ARM feito antes (make arm). O coordenador decide quando
# isto entra num kit; Wi-Fi/touch/brilho seguem nao provados.
set -eu
ROOT=${1:?uso: instalar-no-rootfs.sh DIR_DO_ROOTFS}
cd "$(dirname "$0")/.."
[ -x build/n81-ui-arm-v8 ] && [ -x build/luzsys-arm ] || {
  echo "rode 'make arm' antes" >&2; exit 1; }
[ -d "$ROOT/usr/bin" ] || { echo "$ROOT nao parece um rootfs" >&2; exit 1; }
install -m 0755 build/n81-ui-arm-v8 "$ROOT/usr/bin/n81-ui"
install -m 0755 build/luzsys-arm "$ROOT/usr/bin/luzsys"
mkdir -p "$ROOT/usr/share/luzos/catalogo/wallpapers" "$ROOT/var/lib/luzos"
cp catalog/*.json "$ROOT/usr/share/luzos/catalogo/"
cp catalog/wallpapers/*.ppm "$ROOT/usr/share/luzos/catalogo/wallpapers/"
install -m 0755 scripts/luzos-autoconectar.sh "$ROOT/usr/bin/luzos-autoconectar"
install -m 0755 scripts/luzos-diagnostico.sh "$ROOT/usr/bin/luzos-diagnostico"
# comandos que a luzsys chama (ja existem no initramfs v7.2; so avisa)
for c in usr/sbin/iw sbin/wpa_supplicant sbin/wpa_cli sbin/udhcpc sbin/ip; do
  [ -e "$ROOT/$c" ] || echo "AVISO: $c ausente no rootfs (Wi-Fi nao vai funcionar)"
done
echo "frente C instalada em $ROOT (UI v8 + luzsys + catalogo da loja)"
echo "estado em /var/lib/luzos (RAM no initramfs: some no reboot ate haver persistencia)"
