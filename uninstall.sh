#!/usr/bin/env bash
# Remove os ajudantes instalados pelo install.sh.
set -euo pipefail

SRC_NAME="acpi_call"
SRC_VERSION="1.0"

log() { printf '\n==> %s\n' "$*"; }

if [[ $EUID -ne 0 ]]; then
  echo "Rode este script como root: sudo ./uninstall.sh" >&2
  exit 1
fi

log "Parando o serviço do sensor de tampa"
systemctl disable --now galaxybook-lidd.service 2>/dev/null || true
rm -f /etc/systemd/system/galaxybook-lidd.service /usr/local/bin/galaxybook-lidd
systemctl daemon-reload

log "Descarregando o acpi_call"
modprobe -r acpi_call 2>/dev/null || true

log "Removendo a entrada DKMS"
dkms remove -m "$SRC_NAME" -v "$SRC_VERSION" --all 2>/dev/null || true
rm -rf "/usr/src/${SRC_NAME}-${SRC_VERSION}"

log "Removendo helper, hook, carga do módulo e drop-in do logind"
rm -f /usr/local/bin/galaxybook-lidctl
rm -f /usr/lib/systemd/system-sleep/galaxybook-lid
rm -f /etc/modules-load.d/acpi_call.conf
rm -f /etc/systemd/logind.conf.d/10-lid.conf

log "Recarregando o logind"
systemctl reload systemd-logind || true

log "Pronto"
echo "Kernel, UFS e display não foram alterados."
