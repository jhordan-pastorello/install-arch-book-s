#!/usr/bin/env bash
# Desfaz as mudanças de vídeo, mantendo o workaround de tampa/suspensão.
# Uso: sudo ./rollback.sh   (reinicie depois com: systemctl reboot)
set -euo pipefail

KVER="$(uname -r)"
MODDIR="/lib/modules/$KVER/kernel/drivers/gpu/drm/i915"

log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

[[ $EUID -eq 0 ]] || die "Rode como root: sudo $0"

log "Restaurando o módulo i915"
if [[ -f "$MODDIR/i915.ko.zst.orig" ]]; then
  cp -a "$MODDIR/i915.ko.zst.orig" "$MODDIR/i915.ko.zst"
elif [[ -f "$MODDIR/i915.ko.zst.prev" ]]; then
  cp -a "$MODDIR/i915.ko.zst.prev" "$MODDIR/i915.ko.zst"
else
  echo "AVISO: não encontrei backup do i915; reinstale o pacote linux se necessário."
fi
depmod -a "$KVER"
mkinitcpio -p linux

log "Restaurando o Mesa"
LIBGALLIUM="$(find /usr/lib -maxdepth 1 -name 'libgallium-26.3.1*.so' -print -quit)"
if [[ -n "$LIBGALLIUM" && -f "${LIBGALLIUM}.orig" ]]; then
  cp -a "${LIBGALLIUM}.orig" "$LIBGALLIUM"
else
  echo "AVISO: não encontrei backup do libgallium; rode: sudo pacman -S mesa"
fi

log "Restaurando configurações"
[[ -f /etc/default/grub.bak-s2idle ]] && cp -a /etc/default/grub.bak-s2idle /etc/default/grub
[[ -f /etc/modprobe.d/i915-lkf.conf.bak-s2idle ]] && \
  cp -a /etc/modprobe.d/i915-lkf.conf.bak-s2idle /etc/modprobe.d/i915-lkf.conf
rm -f /etc/udev/rules.d/99-lkf-runtime-pm.rules
grub-mkconfig -o /boot/grub/grub.cfg >/dev/null 2>&1 || true
udevadm control --reload || true

log "Pronto"
echo "O workaround de tampa/suspensão foi mantido."
echo "Reinicie com: systemctl reboot"
