#!/usr/bin/env bash
# Installer for the Samsung Galaxy Book S lid/suspend helpers.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_NAME="acpi_call"
SRC_VERSION="1.0"
SRC_DIR="/usr/src/${SRC_NAME}-${SRC_VERSION}"

log() { printf '\n==> %s\n' "$*"; }

if [[ $EUID -ne 0 ]]; then
  echo "Run this script as root: sudo ./install.sh" >&2
  exit 1
fi

KVER="$(uname -r)"
KDIR="/lib/modules/${KVER}/build"

log "Kernel: ${KVER}"
if [[ ! -d "$KDIR" ]]; then
  echo "Missing kernel headers at ${KDIR}." >&2
  echo "Install the headers matching your running kernel, then reboot into that kernel." >&2
  echo "Do NOT run a blind sysupgrade here: this setup was validated on 7.3.6-arch1-1." >&2
  exit 1
fi

for tool in make gcc dkms; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    log "Installing missing tool: ${tool}"
    pacman -S --needed --noconfirm "$tool"
  fi
done

log "Installing patched acpi_call source to ${SRC_DIR}"
install -d -m 755 "$SRC_DIR"
install -m 644 "$REPO_DIR/files/acpi_call.c" "$SRC_DIR/acpi_call.c"
install -m 644 "$REPO_DIR/files/Makefile" "$SRC_DIR/Makefile"
install -m 644 "$REPO_DIR/files/dkms.conf" "$SRC_DIR/dkms.conf"

log "Registering, building and installing the DKMS module"
dkms remove -m "$SRC_NAME" -v "$SRC_VERSION" --all >/dev/null 2>&1 || true
dkms add -m "$SRC_NAME" -v "$SRC_VERSION"
dkms build -m "$SRC_NAME" -v "$SRC_VERSION"
dkms install -m "$SRC_NAME" -v "$SRC_VERSION" --force

log "Loading acpi_call at boot"
install -d -m 755 /etc/modules-load.d
printf 'acpi_call\n' > /etc/modules-load.d/acpi_call.conf
modprobe acpi_call

log "Installing lid control helper"
install -m 755 "$REPO_DIR/files/galaxybook-lidctl" /usr/local/bin/galaxybook-lidctl

log "Installing resume hook"
install -m 755 "$REPO_DIR/files/galaxybook-lid-sleep-hook" \
  /usr/lib/systemd/system-sleep/galaxybook-lid

log "Installing logind drop-in"
install -d -m 755 /etc/systemd/logind.conf.d
install -m 644 "$REPO_DIR/files/10-lid.conf" /etc/systemd/logind.conf.d/10-lid.conf
systemctl reload systemd-logind || true

if [[ ! -e /proc/acpi/call ]]; then
  echo "ERROR: /proc/acpi/call was not created." >&2
  exit 1
fi

log "Done"
echo "Kernel: ${KVER} (unchanged)"
echo "Test with: galaxybook-lidctl status"
echo "Suspend via lid path: galaxybook-lidctl close"
echo "WARNING: physical lid close still does not emit an event on this hardware."
