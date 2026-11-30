#!/usr/bin/env bash
# Compila e instala o módulo i915 com os patches Lakefield.
# Uso: sudo ./build-install-i915.sh /caminho/para/linux-7.3.6
set -euo pipefail

SRC="${1:-${KERNEL_SRC:-}}"
KVER_ESPERADO="7.3.6-arch1-1"

log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

[[ $EUID -eq 0 ]] || die "Rode como root: sudo $0 /caminho/para/linux-7.3.6"
[[ -n "$SRC" ]] || die "Uso: $0 /caminho/para/linux-7.3.6"

KVER="$(uname -r)"
if [[ "$KVER" != "$KVER_ESPERADO" && "${ALLOW_OTHER_KERNEL:-0}" != "1" ]]; then
  die "Kernel esperado: $KVER_ESPERADO (encontrado: $KVER). Use ALLOW_OTHER_KERNEL=1 se souber o que está fazendo."
fi

B="/usr/lib/modules/$KVER/build"
M="$B/drivers/gpu/drm/i915"
MODDIR="/lib/modules/$KVER/kernel/drivers/gpu/drm/i915"

[[ -d "$SRC/drivers/gpu/drm/i915" ]] || die "Árvore de kernel inválida: $SRC"
[[ -d "$B" ]] || die "Faltam os headers do kernel em $B"
for cmd in make gcc zstd; do
  command -v "$cmd" >/dev/null 2>&1 || die "Ferramenta ausente: $cmd"
done

log "Copiando os fontes patched do i915 para a árvore de headers (cópia real, não symlink)"
rm -rf "$M"
cp -a "$SRC/drivers/gpu/drm/i915" "$M"
cp -a "$SRC/drivers/platform/x86/intel_ips.h" "$B/drivers/platform/x86/"

log "Compilando o i915 para $KVER com $(gcc --version | head -1)"
make -C "$B" M="$M" modules -j"$(nproc)"
[[ -f "$M/i915.ko" ]] || die "i915.ko não foi gerado"

log "Fazendo backup e instalando o módulo"
mkdir -p "$MODDIR"
if [[ -f "$MODDIR/i915.ko.zst" && ! -e "$MODDIR/i915.ko.zst.orig" ]]; then
  cp -a "$MODDIR/i915.ko.zst" "$MODDIR/i915.ko.zst.orig"
fi
[[ -f "$MODDIR/i915.ko.zst" ]] && cp -a "$MODDIR/i915.ko.zst" "$MODDIR/i915.ko.zst.prev"
zstd -19 -q -f -o /tmp/i915-new.ko.zst "$M/i915.ko"
install -m 644 /tmp/i915-new.ko.zst "$MODDIR/i915.ko.zst"
depmod -a "$KVER"
mkinitcpio -p linux

log "Módulo instalado"
modinfo -F vermagic "$MODDIR/i915.ko.zst" || true
modinfo -F srcversion "$MODDIR/i915.ko.zst" || true

log "Limpando a árvore de headers"
rm -rf "$M"
mkdir -p "$M"
cp -a "$SRC/drivers/gpu/drm/i915/Kconfig" \
      "$SRC/drivers/gpu/drm/i915/Kconfig.debug" \
      "$SRC/drivers/gpu/drm/i915/Kconfig.profile" "$M/"
rm -f "$B/drivers/platform/x86/intel_ips.h"

log "Pronto"
echo "Reinicie com: systemctl reboot"
echo "Depois rode: sudo ./video/scripts/verify.sh"
