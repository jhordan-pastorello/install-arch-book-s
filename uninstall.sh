#!/usr/bin/env bash
# Removes the lid/suspend helpers installed by install.sh.
set -euo pipefail

SRC_NAME="acpi_call"
SRC_VERSION="1.0"

log() { printf '\n==> %s\n' "$*"; }

if [[ $EUID -ne 0 ]]; then
  echo "Run this script as root: sudo ./uninstall.sh" >&2
  exit 1
fi

log "Unloading acpi_call"
modprobe -r acpi_call 2>/dev/null || true

log "Removing DKMS entry"
dkms remove -m "$SRC_NAME" -v "$SRC_VERSION" --all 2>/dev/null || true
rm -rf "/usr/src/${SRC_NAME}-${SRC_VERSION}"

log "Removing helper, hook, module load and logind drop-in"
rm -f /usr/local/bin/galaxybook-lidctl
rm -f /usr/lib/systemd/system-sleep/galaxybook-lid
rm -f /etc/modules-load.d/acpi_call.conf
rm -f /etc/systemd/logind.conf.d/10-lid.conf

log "Reloading logind"
systemctl reload systemd-logind || true

log "Done"
echo "Kernel, UFS and display configuration were not changed."
