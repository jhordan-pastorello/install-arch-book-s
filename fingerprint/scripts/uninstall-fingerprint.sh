#!/usr/bin/env bash
# Remove o driver do leitor de digital e volta ao libfprint oficial do Arch.
# Uso: sudo ./fingerprint/scripts/uninstall-fingerprint.sh
set -euo pipefail
[[ $EUID -eq 0 ]] || { echo "rode como root: sudo $0" >&2; exit 1; }

rm -f /etc/pacman.d/hooks/90-libfprint-cb2100.hook \
      /etc/systemd/system/book-s-fingerprint-rebuild.service \
      /etc/udev/rules.d/60-cb2100-spidev.rules \
      /etc/modprobe.d/book-s-fingerprint.conf \
      /etc/systemd/system/fprintd.service.d/cb2100-gpio.conf
rm -rf /opt/book-s-fingerprint /var/cache/book-s-fingerprint
systemctl daemon-reload
udevadm control --reload

# Reinstala o pacote oficial (o nosso tem pkgrel .1, então o pacman avisa que é "mais antigo").
pacman -S --noconfirm libfprint
systemctl try-restart fprintd.service || true
if grep -q "pam_fprintd" /etc/pam.d/sudo; then
  sed -i '/pam_fprintd\.so/d' /etc/pam.d/sudo
  echo "digital removida do sudo"
fi
echo "Driver removido. As digitais cadastradas ficam em /var/lib/fprint (apague se quiser)."
