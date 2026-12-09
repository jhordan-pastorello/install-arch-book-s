#!/usr/bin/env bash
# Áudio do Galaxy Book S: alto-falantes (estéreo, 4 amplificadores) e fone de ouvido (driver HDA comum).
# Uso: sudo ./audio/scripts/install-audio.sh [--yes]
#
# O microfone embutido ainda não funciona (veja audio/README.md).
#
# O que faz:
#   1. /etc/modprobe.d/book-s-audio.conf: usa o snd_hda_intel (dsp_driver=1) com o ajuste Samsung do ALC298
#      e carrega /lib/firmware/book-s-alc298.fw (liga os amplificadores dos alto-falantes);
#   2. /etc/udev/rules.d/60-book-s-audio.rules: ensina o snd_hda_intel o ID 8086:98c8 (Lakefield) como Ice Lake;
#   3. aplica agora, sem reiniciar.
# Não altera o kernel nem o initramfs. Para desfazer: audio/scripts/uninstall-audio.sh
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
YES=0
log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

for a in "$@"; do
  case "$a" in
    --yes) YES=1 ;;
    -h|--help) sed -n 2,11p "$0"; exit 0 ;;
    *) die "opção desconhecida: $a" ;;
  esac
done

[[ $EUID -eq 0 ]] || die "rode como root: sudo $0"
lspci -nn | grep -q '8086:98c8' || die "controlador de áudio 8086:98c8 (Lakefield) não encontrado: este instalador é só para o Galaxy Book S"

if [[ $YES -eq 0 ]]; then
  read -r -p "Instalar a configuração de áudio (alto-falantes e fone)? [s/N] " r
  [[ $r =~ ^[sSyY]$ ]] || exit 0
fi

log "Configuração"
systemctl disable --now book-s-audio-init.service 2>/dev/null || true
rm -f /etc/systemd/system/book-s-audio-init.service /usr/local/bin/book-s-audio-init
install -Dm644 "$ROOT/configs/book-s-alc298.fw" /lib/firmware/book-s-alc298.fw
install -Dm644 "$ROOT/configs/book-s-audio.conf" /etc/modprobe.d/book-s-audio.conf
install -Dm644 "$ROOT/configs/60-book-s-audio.rules" /etc/udev/rules.d/60-book-s-audio.rules
udevadm control --reload

log "Aplicando agora"
if [[ -e /sys/module/snd_soc_avs ]]; then
  modprobe -r snd_soc_avs 2>/dev/null || echo "aviso: snd_soc_avs em uso; reinicie para aplicar"
fi
modprobe -r snd_hda_intel 2>/dev/null || true
modprobe -r snd_intel_dspcfg 2>/dev/null || true
modprobe snd_intel_dspcfg
modprobe snd_hda_intel
echo "8086 98c8 ffffffff ffffffff 0 0 46202403" > /sys/bus/pci/drivers/snd_hda_intel/new_id 2>/dev/null || true
sleep 3
cat /proc/asound/cards || true
echo
echo "Pronto. Se não sair som dos alto-falantes, reinicie. Se o Firefox ficar mudo, feche e abra de novo."
