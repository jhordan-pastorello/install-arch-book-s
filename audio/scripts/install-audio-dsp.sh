#!/usr/bin/env bash
# Áudio completo do Galaxy Book S pelo DSP da Intel (avs): alto-falantes, fone e MICROFONE EMBUTIDO.
# Uso: sudo ./audio/scripts/install-audio-dsp.sh /caminho/dsp_fw_release.bin [--yes]
#
# Precisa do firmware do DSP do pacote Intel SST do Windows (10.28.0.9174, arquivo Fw/dsp_fw_release.bin,
# catálogo do Microsoft Update, hardware VEN_8086&DEV_98C8). O do linux-firmware é recusado pelo Lakefield.
# Não é redistribuível, por isso não está no repositório.
#
# O que faz:
#   1. copia o firmware para /lib/firmware/updates/intel/avs/lkf/dsp_basefw.bin;
#   2. /etc/modprobe.d/book-s-audio.conf: dsp_driver=4 (avs); remove a regra do modo HDA;
#   3. book-s-audio-init.service: liga os 4 amplificadores e põe o "DMIC Volume" no máximo (ele começa em 0);
#   4. pede para reiniciar (o DSP só troca de driver num boot limpo).
# Voltar ao modo HDA (sem microfone embutido): sudo ./audio/scripts/install-audio.sh
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
FW="" YES=0
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }
for a in "$@"; do case "$a" in --yes) YES=1 ;; -h|--help) sed -n 2,15p "$0"; exit 0 ;; *) FW="$a" ;; esac; done
[[ $EUID -eq 0 ]] || die "rode como root: sudo $0 <firmware>"
lspci -nn | grep -q '8086:98c8' || die "controlador 8086:98c8 (Lakefield) não encontrado"
[[ -f $FW ]] || die "informe o dsp_fw_release.bin do pacote Intel SST do Windows"
command -v hda-verb >/dev/null || die "instale o alsa-tools (hda-verb)"
if [[ $YES -eq 0 ]]; then read -r -p "Instalar o áudio pelo DSP (alto-falantes, fone e microfone)? [s/N] " r; [[ $r =~ ^[sSyY]$ ]] || exit 0; fi
install -Dm644 "$FW" /lib/firmware/updates/intel/avs/lkf/dsp_basefw.bin
install -Dm644 "$ROOT/configs/dsp/book-s-audio.conf" /etc/modprobe.d/book-s-audio.conf
rm -f /etc/udev/rules.d/60-book-s-audio.rules /lib/firmware/book-s-alc298.fw
install -Dm644 "$ROOT/configs/dsp/book-s-alc298.verbs" /usr/local/share/book-s-audio/book-s-alc298.verbs
install -m755 "$ROOT/configs/dsp/book-s-audio-init" /usr/local/bin/book-s-audio-init
install -m644 "$ROOT/configs/dsp/book-s-audio-init.service" /etc/systemd/system/book-s-audio-init.service
udevadm control --reload; systemctl daemon-reload; systemctl enable book-s-audio-init.service
echo; echo "Pronto. Reinicie para aplicar."
