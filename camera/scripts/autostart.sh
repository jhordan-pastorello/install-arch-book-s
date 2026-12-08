#!/usr/bin/env bash
# Chamado pelo book-s-camera.service depois do desktop.
# Proteção: marca "tentando" antes de carregar e só apaga depois de dar certo. Se um boot travou no meio
# (a marca ainda existe), os boots seguintes NÃO carregam a câmera até a marca ser apagada:
#   sudo rm /var/lib/book-s-camera/trying
LOG=/var/log/book-s-camera.log
STATE=/var/lib/book-s-camera
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
mkdir -p "$STATE"
{
  echo "== $(date) autostart"
  if [[ -e $STATE/trying ]]; then
    echo "o boot anterior não terminou de carregar a câmera: pulando (apague $STATE/trying para tentar de novo)"
    exit 0
  fi
  touch "$STATE/trying"; sync
  sleep 15
  "$DIR/cam-load.sh"; rc=$?
  echo "rc=$rc"
  [[ $rc -eq 0 ]] && rm -f "$STATE/trying"
  sync
} >> "$LOG" 2>&1
