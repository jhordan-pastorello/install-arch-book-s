#!/usr/bin/env bash
# Instalador dos ajudantes de tampa/suspensão do Samsung Galaxy Book S.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_NAME="acpi_call"
SRC_VERSION="1.0"
SRC_DIR="/usr/src/${SRC_NAME}-${SRC_VERSION}"

log() { printf '\n==> %s\n' "$*"; }

if [[ $EUID -ne 0 ]]; then
  echo "Rode este script como root: sudo ./install.sh" >&2
  exit 1
fi

KVER="$(uname -r)"
KDIR="/lib/modules/${KVER}/build"

log "Kernel: ${KVER}"
if [[ ! -d "$KDIR" ]]; then
  echo "Faltam os headers do kernel em ${KDIR}." >&2
  echo "Instale os headers da versão exata do kernel em uso e reinicie nesse kernel." >&2
  echo "NÃO faça um sysupgrade cego aqui: isto foi validado em 7.3.6-arch1-1." >&2
  exit 1
fi

for tool in make gcc dkms; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    log "Instalando ferramenta faltando: ${tool}"
    pacman -S --needed --noconfirm "$tool"
  fi
done

log "Instalando o source corrigido do acpi_call em ${SRC_DIR}"
install -d -m 755 "$SRC_DIR"
install -m 644 "$REPO_DIR/files/acpi_call.c" "$SRC_DIR/acpi_call.c"
install -m 644 "$REPO_DIR/files/Makefile" "$SRC_DIR/Makefile"
install -m 644 "$REPO_DIR/files/dkms.conf" "$SRC_DIR/dkms.conf"

log "Registrando, compilando e instalando o módulo DKMS"
dkms remove -m "$SRC_NAME" -v "$SRC_VERSION" --all >/dev/null 2>&1 || true
dkms add -m "$SRC_NAME" -v "$SRC_VERSION"
dkms build -m "$SRC_NAME" -v "$SRC_VERSION"
dkms install -m "$SRC_NAME" -v "$SRC_VERSION" --force

log "Carregando o acpi_call no boot"
install -d -m 755 /etc/modules-load.d
printf 'acpi_call\n' > /etc/modules-load.d/acpi_call.conf
modprobe acpi_call

log "Instalando o helper de controle da tampa"
install -m 755 "$REPO_DIR/files/galaxybook-lidctl" /usr/local/bin/galaxybook-lidctl

log "Instalando o hook de resume"
install -m 755 "$REPO_DIR/files/galaxybook-lid-sleep-hook" \
  /usr/lib/systemd/system-sleep/galaxybook-lid

log "Instalando o drop-in do logind"
install -d -m 755 /etc/systemd/logind.conf.d
install -m 644 "$REPO_DIR/files/10-lid.conf" /etc/systemd/logind.conf.d/10-lid.conf
systemctl reload systemd-logind || true

if [[ ! -e /proc/acpi/call ]]; then
  echo "ERRO: /proc/acpi/call não foi criado." >&2
  exit 1
fi

log "Instalando o serviço do sensor de tampa (ISH -> ACPI LID0)"
pacman -S --needed --noconfirm python >/dev/null
install -m 755 "$REPO_DIR/files/galaxybook-lidd" /usr/local/bin/galaxybook-lidd
install -m 644 "$REPO_DIR/files/galaxybook-lidd.service" /etc/systemd/system/galaxybook-lidd.service
systemctl daemon-reload
systemctl enable --now galaxybook-lidd.service

log "Pronto"
echo "Kernel: ${KVER} (sem alteração)"
echo "Teste com: galaxybook-lidctl status"
echo "Suspender pelo caminho da tampa: galaxybook-lidctl close"
echo "Fechar a tampa suspende (serviço galaxybook-lidd; ignora a tampa no 1º minuto após o boot)."
echo "Desligar o serviço: sudo touch /etc/galaxybook-lidd.disable  (ou systemctl disable --now galaxybook-lidd)"
