#!/usr/bin/env bash
# Remove tudo: volta o vídeo ao estado anterior e remove o workaround de tampa.
# Uso: sudo ./uninstall-all.sh
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

[[ $EUID -eq 0 ]] || die "Rode como root: sudo $0"

log "Revertendo vídeo/display"
"$ROOT_DIR/video/scripts/rollback.sh"

log "Removendo workaround de tampa/suspensão"
"$ROOT_DIR/uninstall.sh"

log "Pronto"
echo "Reinicie com: systemctl reboot"
