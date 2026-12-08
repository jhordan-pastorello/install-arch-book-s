#!/usr/bin/env bash
# Instala a câmera frontal do Galaxy Book S (IPU Lakefield 8086:9830 + sensor Hi-1A1).
# Uso: sudo ./camera/scripts/install-camera.sh [--yes] [--no-autostart] [--build]
#
# O que faz:
#   1. confere kernel, firmware e pacotes (libcamera, pipewire-libcamera);
#   2. usa os módulos prontos de camera/prebuilt/<kernel> se existirem para o kernel atual
#      (confere SHA256 e vermagic); senão (ou com --build) compila para o kernel atual;
#   3. instala tudo em /opt/book-s-camera;
#   4. instala o ajuste de imagem do libcamera e a regra do WirePlumber;
#   5. ativa o serviço que liga a câmera depois do desktop (com proteção contra boot travado).
# Nada é instalado em /lib/modules: os módulos são carregados com insmod pelo serviço.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST=/opt/book-s-camera
FW=/usr/lib/firmware/intel/ipu/ipu4p_fw.bin
YES=0
AUTOSTART=1
BUILD=0

log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

for a in "$@"; do
  case "$a" in
    --yes) YES=1 ;;
    --no-autostart) AUTOSTART=0 ;;
    --build) BUILD=1 ;;
    -h|--help) sed -n 2,12p "$0"; exit 0 ;;
    *) die "opção desconhecida: $a" ;;
  esac
done

[[ $EUID -eq 0 ]] || die "rode como root: sudo $0"
lspci -nn | grep -q '8086:9830' || die "IPU 8086:9830 (Lakefield) não encontrado: este instalador é só para o Galaxy Book S"

KVER="$(uname -r)"
PREBUILT="$ROOT/prebuilt/$KVER"
[[ -d $PREBUILT && $BUILD -eq 0 ]] || BUILD=1
[[ $BUILD -eq 0 || -d /lib/modules/$KVER/build ]] || die "faltam os headers do kernel $KVER (pacote linux-headers)"
[[ "$KVER" == 7.3.6-* ]] || echo "AVISO: testado só no kernel 7.3.6; você está no $KVER"

if [[ ! -f $FW ]]; then
  cat >&2 <<EOF

ERRO: firmware do IPU não encontrado em $FW

O firmware é da Intel/Microsoft e não pode ser redistribuído aqui. Copie o arquivo
cpd_component_signed.bin do driver de câmera do Windows para $FW:
  - de uma instalação do Windows neste notebook:
      C:\\Windows\\System32\\DriverStore\\FileRepository\\iacamera64.inf_*\\cpd_component_signed.bin
  - ou do pacote "Intel Corporation - System - 50.18362.4.1914" do Microsoft Update Catalog
    (SHA1 do CAB c109e8f659dbb1ed5fb097052351bcbeb5046448).
Depois: sudo install -Dm644 cpd_component_signed.bin $FW
EOF
  exit 1
fi

if [[ $YES -eq 0 ]]; then
  echo "Isso vai compilar e instalar os drivers da câmera em $DEST e (opcional) ativar o serviço de boot."
  read -r -p "Continuar? [s/N] " r
  [[ "$r" == [sSyY]* ]] || exit 1
fi

log "Pacotes: libcamera, libcamera-ipa, libcamera-tools, pipewire-libcamera"
pacman -S --needed --noconfirm libcamera libcamera-ipa libcamera-tools pipewire-libcamera

rm -rf "$DEST.new"
mkdir -p "$DEST.new"
cp -a "$ROOT/src" "$ROOT/scripts" "$ROOT/configs" "$DEST.new/"
if [[ $BUILD -eq 0 ]]; then
  log "Usando os módulos prontos para $KVER"
  (cd "$PREBUILT" && sha256sum -c --quiet SHA256SUMS) || die "SHA256 dos módulos prontos não confere"
  for k in "$PREBUILT"/*.ko; do
    [[ "$(modinfo -F vermagic "$k" | cut -d' ' -f1)" == "$KVER" ]] || die "vermagic de $(basename "$k") não é $KVER"
  done
  cp "$PREBUILT/int346f-discrete.ko" "$DEST.new/src/int346f/"
  cp "$PREBUILT/ipu-bridge.ko" "$DEST.new/src/bridge/"
  cp "$PREBUILT/intel-ipu6.ko" "$PREBUILT/intel-ipu6-isys.ko" "$DEST.new/src/ipu/"
  cp "$PREBUILT/hi1a1.ko" "$DEST.new/src/hi1a1/"
else
  log "Compilando os módulos para $KVER"
  for m in int346f bridge ipu hi1a1; do
    make -C "/lib/modules/$KVER/build" M="$DEST.new/src/$m" modules >/dev/null
  done
fi
for k in int346f/int346f-discrete.ko bridge/ipu-bridge.ko ipu/intel-ipu6.ko ipu/intel-ipu6-isys.ko hi1a1/hi1a1.ko; do
  [[ -f "$DEST.new/src/$k" ]] || die "módulo não gerado: $k"
done
rm -rf "$DEST.old"; [[ -d $DEST ]] && mv "$DEST" "$DEST.old"
mv "$DEST.new" "$DEST"
rm -rf "$DEST.old"

log "Ajuste de imagem do libcamera e regra do WirePlumber"
install -Dm644 "$ROOT/configs/hi1a1.yaml" /etc/libcamera/ipa/simple/hi1a1.yaml
install -Dm644 "$ROOT/configs/50-book-s-camera.conf" /etc/wireplumber/wireplumber.conf.d/50-book-s-camera.conf

log "Serviço de boot"
install -Dm644 "$ROOT/configs/book-s-camera.service" /etc/systemd/system/book-s-camera.service
systemctl daemon-reload
if [[ $AUTOSTART -eq 1 ]]; then
  systemctl enable book-s-camera.service
else
  echo "serviço instalado mas não ativado (--no-autostart); ligue na mão com: sudo $DEST/scripts/cam-load.sh"
fi

cat <<EOF

Pronto.
  - Ligar agora (sem reiniciar):  sudo $DEST/scripts/cam-load.sh
  - Testar:                       cam -l   e   cam -c1 --capture=24
  - Firefox: about:config -> media.webrtc.camera.allow-pipewire = true
    (opcional) media.navigator.video.default_width = 1280, default_height = 720
  - Log do serviço:               /var/log/book-s-camera.log
  - Remover:                      sudo $ROOT/scripts/uninstall-camera.sh
EOF
