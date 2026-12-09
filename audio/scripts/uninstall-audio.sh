#!/usr/bin/env bash
# Remove a configuração de áudio do Book S. Uso: sudo ./audio/scripts/uninstall-audio.sh
set -euo pipefail
[[ $EUID -eq 0 ]] || { echo "rode como root: sudo $0" >&2; exit 1; }
rm -f /lib/firmware/book-s-alc298.fw /etc/modprobe.d/book-s-audio.conf /etc/udev/rules.d/60-book-s-audio.rules
udevadm control --reload
echo "Removido. Reinicie para voltar ao comportamento padrão (sem placa de som)."
