#!/usr/bin/env bash
# Instala o leitor de digital do Galaxy Book S (CanvasBio CB2100 no SPI).
# Uso: sudo ./fingerprint/scripts/install-fingerprint.sh [--yes] [--sudo]
#
# O que faz:
#   1. instala o fprintd e as dependências de compilação do libfprint;
#   2. instala a regra do udev que liga o leitor ao spidev (e o buffer do spidev);
#   3. instala em /opt/book-s-fingerprint o patch do driver e o script de recompilação;
#   4. instala o gancho do pacman que recompila o libfprint sozinho a cada atualização;
#   5. libera para o fprintd o acesso aos GPIOs do leitor (reset e detecção do dedo);
#   6. compila e instala agora o libfprint do Arch com o driver canvasbio_spi;
#   7. com --sudo, aceita a digital no sudo (a senha continua valendo).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST=/opt/book-s-fingerprint
YES=0
PAM_SUDO=0

log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

for a in "$@"; do
  case "$a" in
    --yes) YES=1 ;;
    --sudo) PAM_SUDO=1 ;;
    -h|--help) sed -n 2,11p "$0"; exit 0 ;;
    *) die "opção desconhecida: $a" ;;
  esac
done

[[ $EUID -eq 0 ]] || die "rode como root: sudo $0"
[[ -e /sys/bus/spi/devices/spi-CB2100:00 ]] || die "leitor CB2100 não encontrado no SPI: este instalador é só para o Galaxy Book S"

if [[ $YES -eq 0 ]]; then
  read -r -p "Instalar o driver do leitor de digital (substitui o pacote libfprint por um recompilado)? [s/N] " r
  [[ $r =~ ^[sSyY]$ ]] || exit 0
fi

log "Pacotes"
pacman -S --needed --noconfirm fprintd base-devel git meson glib2-devel gobject-introspection \
  gtk-doc python-cairo python-gobject systemd

log "udev + spidev"
install -Dm644 "$ROOT/pkg/60-cb2100-spidev.rules" /etc/udev/rules.d/60-cb2100-spidev.rules
install -Dm644 "$ROOT/pkg/book-s-fingerprint.conf" /etc/modprobe.d/book-s-fingerprint.conf
udevadm control --reload
if [[ ! -e /sys/bus/spi/devices/spi-CB2100:00/driver ]]; then
  modprobe spidev bufsiz=65536
  echo spidev > /sys/bus/spi/devices/spi-CB2100:00/driver_override
  echo spi-CB2100:00 > /sys/bus/spi/drivers/spidev/bind
elif [[ $(cat /sys/module/spidev/parameters/bufsiz 2>/dev/null) -lt 10755 ]]; then
  echo "aviso: spidev carregado com buffer pequeno; reinicie para aplicar bufsiz=65536"
fi

log "Recompilação automática"
install -Dm755 "$ROOT/pkg/rebuild.sh" "$DEST/rebuild.sh"
install -Dm644 "$ROOT/pkg/cb2100-libfprint.patch" "$DEST/cb2100-libfprint.patch"
install -Dm644 "$ROOT/pkg/book-s-fingerprint-rebuild.service" /etc/systemd/system/book-s-fingerprint-rebuild.service
install -Dm644 "$ROOT/pkg/90-libfprint-cb2100.hook" /etc/pacman.d/hooks/90-libfprint-cb2100.hook
install -Dm644 "$ROOT/pkg/fprintd-cb2100-gpio.conf" /etc/systemd/system/fprintd.service.d/cb2100-gpio.conf
systemctl daemon-reload

log "Compilando o libfprint com o driver (alguns minutos)"
"$DEST/rebuild.sh" --force

if [[ $PAM_SUDO -eq 1 ]] && ! grep -q pam_fprintd /etc/pam.d/sudo; then
  log "Digital no sudo"
  cp -a /etc/pam.d/sudo /etc/pam.d/sudo.bak-fprint
  sed -i 's/^auth[[:space:]]*include[[:space:]]*system-auth/auth\t\tsufficient\tpam_fprintd.so timeout=10\n&/' /etc/pam.d/sudo
fi

log "Pronto"
fprintd-list "${SUDO_USER:-root}" || true
echo "Cadastre um dedo nas Configurações do GNOME (Usuários > Login por impressão digital)"
echo "ou com: fprintd-enroll   (15 toques, mudando um pouco a posição a cada toque)"
