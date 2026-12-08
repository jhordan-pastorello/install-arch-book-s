#!/usr/bin/env bash
# Carrega a pilha da câmera (uma vez por boot). Uso: sudo /opt/book-s-camera/scripts/cam-load.sh
# O ISYS do Lakefield não pode ser desligado com o firmware rodando: não descarregue intel_ipu6_isys.
set -euo pipefail
S="$(cd "$(dirname "${BASH_SOURCE[0]}")/../src" && pwd)"

if lsmod | grep -q '^intel_ipu6_isys'; then
  echo "câmera já carregada"
  exit 0
fi

for m in v4l2-cci intel_skl_int3472_common videobuf2-dma-sg v4l2-fwnode v4l2-async videodev mc; do
  modprobe "$m"
done
lsmod | grep -q '^int346f_discrete' || insmod "$S/int346f/int346f-discrete.ko"
lsmod | grep -q '^ipu_bridge' || insmod "$S/bridge/ipu-bridge.ko"
lsmod | grep -q '^intel_ipu6 ' || insmod "$S/ipu/intel-ipu6.ko"
insmod "$S/ipu/intel-ipu6-isys.ko"
insmod "$S/hi1a1/hi1a1.ko"
sleep 2
ls /dev/media* >/dev/null 2>&1 || { echo "nenhum /dev/media apareceu" >&2; exit 1; }

# o WirePlumber pode ter subido antes da câmera: reiniciar para o libcamera enxergar o dispositivo
for u in $(loginctl list-users --no-legend | awk '{print $2}'); do
  systemctl --user -M "$u@" restart wireplumber 2>/dev/null && echo "wireplumber reiniciado ($u)" || true
done
echo "câmera carregada"
