#!/usr/bin/env bash
# Instalação completa: workaround de tampa/suspensão + vídeo/display nativo.
# Uso: sudo ./install-all.sh [--yes] [--lid-only] [--kernel-src CAMINHO] [--cstate-seguro]
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LID_ONLY=0
YES=0
EXTRA_ARGS=()

log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

usage() {
  cat <<'USO'
Uso: sudo ./install-all.sh [opções]

  --yes                 Confirma automaticamente a etapa de vídeo
  --lid-only            Instala apenas o workaround de tampa/suspensão
  --kernel-src CAMINHO  Usa uma árvore local do kernel 7.3.6
  --workdir CAMINHO     Diretório de trabalho do build de vídeo
  --cstate-seguro       Limita a CPU ao C1 (intel_idle.max_cstate=1), ver video/docs/INSTALL.md
  --help                Mostra esta ajuda
USO
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --yes) YES=1; shift ;;
    --lid-only) LID_ONLY=1; shift ;;
    --kernel-src|--workdir)
      [[ -n "${2:-}" ]] || die "$1 precisa de um valor"
      EXTRA_ARGS+=("$1" "$2"); shift 2 ;;
    --cstate-seguro) EXTRA_ARGS+=("$1"); shift ;;
    --help|-h) usage; exit 0 ;;
    *) die "Opção desconhecida: $1" ;;
  esac
done

[[ $EUID -eq 0 ]] || die "Rode como root: sudo $0"

log "Etapa 1/2: tampa e suspensão"
"$ROOT_DIR/install.sh"

if [[ $LID_ONLY -eq 1 ]]; then
  log "Somente a etapa de tampa foi instalada"
  exit 0
fi

log "Etapa 2/2: vídeo e display nativo"
if [[ $YES -eq 1 ]]; then
  "$ROOT_DIR/video/scripts/install-video.sh" --yes "${EXTRA_ARGS[@]}"
else
  "$ROOT_DIR/video/scripts/install-video.sh" "${EXTRA_ARGS[@]}"
fi

log "Instalação completa finalizada"
echo "Reinicie com: systemctl reboot"
echo "Verifique com: sudo ./video/scripts/verify.sh"
