#!/usr/bin/env bash
# Remove o que o install-camera.sh instalou. Os módulos já carregados só saem no próximo boot.
# Uso: sudo ./camera/scripts/uninstall-camera.sh [--packages]   (--packages remove também os pacotes do libcamera)
set -euo pipefail
[[ $EUID -eq 0 ]] || { echo "rode como root: sudo $0" >&2; exit 1; }

systemctl disable book-s-camera.service 2>/dev/null || true
rm -f /etc/systemd/system/book-s-camera.service
systemctl daemon-reload
rm -f /etc/libcamera/ipa/simple/hi1a1.yaml
rm -f /etc/wireplumber/wireplumber.conf.d/50-book-s-camera.conf
rm -rf /opt/book-s-camera /var/lib/book-s-camera
if [[ "${1:-}" == --packages ]]; then
  pacman -Rns --noconfirm pipewire-libcamera libcamera-tools libcamera-ipa libcamera || true
fi
echo "removido. O firmware em /usr/lib/firmware/intel/ipu/ipu4p_fw.bin foi mantido. Reinicie para descarregar os módulos."
