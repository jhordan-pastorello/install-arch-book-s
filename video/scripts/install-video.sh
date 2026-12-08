#!/usr/bin/env bash
# Instalação completa do caminho de vídeo nativo: i915 + Mesa + configurações.
# Uso: sudo ./install-video.sh [--yes] [--kernel-src /caminho/para/linux-7.3.6] [--cstate-seguro]
set -euo pipefail

VIDEO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
KVER_ESPERADO="7.3.6-arch1-1"
YES=0
KERNEL_SRC=""
CSTATE_SEGURO=0

log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

usage() {
  cat <<'USO'
Uso: sudo ./install-video.sh [opções]

  --yes                 Não pede confirmação (use só se você tem backup)
  --kernel-src CAMINHO  Usa uma árvore local do kernel 7.3.6 já baixada
  --workdir CAMINHO     Diretório de trabalho (padrão: /var/tmp/install-arch-book-s-video)
  --cstate-seguro       Limita a CPU ao C1 (intel_idle.max_cstate=1). Mais estável em
                        aparelhos onde a suspensão falhar, mas gasta ~25% a mais parado
  --help                Mostra esta ajuda

Variáveis de ambiente:
  ALLOW_OTHER_KERNEL=1  Permite outro kernel (não recomendado)
USO
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --yes) YES=1; shift ;;
    --kernel-src)
      [[ -n "${2:-}" ]] || die "--kernel-src precisa de um caminho"
      KERNEL_SRC="$2"; shift 2 ;;
    --workdir)
      [[ -n "${2:-}" ]] || die "--workdir precisa de um caminho"
      WORKDIR="$2"; shift 2 ;;
    --cstate-seguro) CSTATE_SEGURO=1; shift ;;
    --help|-h) usage; exit 0 ;;
    *) die "Opção desconhecida: $1" ;;
  esac
done

WORKDIR="${WORKDIR:-/var/tmp/install-arch-book-s-video}"

[[ $EUID -eq 0 ]] || die "Rode como root: sudo $0"

KVER="$(uname -r)"
if [[ "$KVER" != "$KVER_ESPERADO" && "${ALLOW_OTHER_KERNEL:-0}" != "1" ]]; then
  die "Este pacote foi validado no kernel $KVER_ESPERADO (encontrado: $KVER)."
fi

log "Verificando pré-requisitos"
[[ -d "/lib/modules/$KVER/build" ]] || die "Faltam os headers do kernel em /lib/modules/$KVER/build"

for cmd in curl tar patch make gcc zstd python3 pacman makepkg; do
  command -v "$cmd" >/dev/null 2>&1 || die "Ferramenta ausente: $cmd"
done

if command -v mokutil >/dev/null 2>&1 && mokutil --sb-state 2>/dev/null | grep -qi 'enabled'; then
  die "Secure Boot está ativo. Desative-o ou assine os módulos antes de continuar."
fi

if command -v dkms >/dev/null 2>&1 && ! dkms status 2>/dev/null | grep -qi 'books-ufs'; then
  echo "AVISO: não encontrei o DKMS books-ufs. Confirme que o UFS do seu aparelho já está funcionando."
fi

if [[ $YES -eq 0 ]]; then
  cat <<'AVISO'

ATENÇÃO
-------
Este script substitui o módulo i915 e reconstrói o Mesa. Ele NÃO altera o kernel,
nem o UFS HS-G3/DKMS, mas mexe no módulo de vídeo e no GRUB.

Antes de continuar:
  1. Tenha um pendrive Arch ao lado, capaz de montar o eUFS.
  2. Tenha um backup do /etc/default/grub e dos arquivos de configuração.
  3. Nunca reinicie por sysrq neste aparelho; use: systemctl reboot

AVISO
  read -r -p "Confirmar instalação do vídeo? [s/N] " resposta
  [[ "$resposta" == "s" || "$resposta" == "S" ]] || { echo "Cancelado."; exit 1; }
fi

install -d -m 700 "$WORKDIR"

log "Fazendo backups de segurança"
copiar_se_ausente() {
  [[ -f "$1" && ! -e "$2" ]] && cp -a "$1" "$2" || true
}
copiar_se_ausente /etc/default/grub /etc/default/grub.bak-s2idle
copiar_se_ausente /etc/modprobe.d/i915-lkf.conf /etc/modprobe.d/i915-lkf.conf.bak-s2idle
LIBGALLIUM="$(find /usr/lib -maxdepth 1 -name 'libgallium-26.3.1*.so' -print -quit)"
[[ -n "$LIBGALLIUM" ]] && copiar_se_ausente "$LIBGALLIUM" "${LIBGALLIUM}.orig"

log "Preparando a árvore do kernel 7.3.6"
if [[ -n "$KERNEL_SRC" ]]; then
  SRC="$KERNEL_SRC"
else
  SRC="$WORKDIR/linux-7.3.6"
  if [[ ! -d "$SRC" ]]; then
    curl -fL --retry 3 -o "$WORKDIR/linux-7.3.6.tar.xz" \
      https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-7.3.6.tar.xz
    rm -rf "$SRC"
    tar -xf "$WORKDIR/linux-7.3.6.tar.xz" -C "$WORKDIR"
  fi
fi
[[ -d "$SRC/drivers/gpu/drm/i915" ]] || die "Árvore de kernel inválida: $SRC"

if [[ ! -e "$SRC/.install-arch-book-s-patched" ]]; then
  for p in "$VIDEO_DIR"/patches/000[1-7]-*.patch; do
    log "Aplicando $(basename "$p")"
    (cd "$SRC" && patch -p1 --forward < "$p") || die "Falha ao aplicar $(basename "$p")"
  done
  touch "$SRC/.install-arch-book-s-patched"
else
  log "Árvore do kernel já está patchada"
fi

log "Compilando e instalando o i915"
"$VIDEO_DIR/scripts/build-install-i915.sh" "$SRC"

log "Reconstruindo e instalando o Mesa"
"$VIDEO_DIR/scripts/build-install-mesa.sh"

log "Instalando configurações"
install -m 644 "$VIDEO_DIR/configs/i915-lkf.conf" /etc/modprobe.d/i915-lkf.conf
install -m 644 "$VIDEO_DIR/configs/99-lkf-runtime-pm.rules" /etc/udev/rules.d/99-lkf-runtime-pm.rules

python3 - "$CSTATE_SEGURO" <<'PY'
import re
import sys

caminho = "/etc/default/grub"
# Por padrão a CPU usa todos os C-states do ACPI (C1, C2 e C3): no aparelho testado
# o consumo parado caiu de 4,6 W para 3,5 W e a suspensão s2idle voltou em todos os testes.
# Com --cstate-seguro, volta a trava antiga intel_idle.max_cstate=1.
seguro = sys.argv[1] == "1"
desejadas = "loglevel=3 i915.enable_dc=0".split()
if seguro:
    desejadas.append("intel_idle.max_cstate=1")
conteudo = open(caminho, encoding="utf-8").read()
match = re.search(r'^GRUB_CMDLINE_LINUX_DEFAULT="(.*)"', conteudo, re.M)

if match:
    atual = match.group(1).split()
    for opcao in desejadas:
        chave = opcao.split("=")[0]
        atual = [item for item in atual if not (item == chave or item.startswith(chave + "="))]
        atual.append(opcao)
    if not seguro:
        atual = [item for item in atual if not item.startswith("intel_idle.max_cstate=")]
    novo = " ".join(atual)
    conteudo = conteudo[:match.start()] + f'GRUB_CMDLINE_LINUX_DEFAULT="{novo}"' + conteudo[match.end():]
else:
    conteudo += f'\nGRUB_CMDLINE_LINUX_DEFAULT="{" ".join(desejadas)}"\n'

open(caminho, "w", encoding="utf-8").write(conteudo)
PY

grub-mkconfig -o /boot/grub/grub.cfg >/dev/null
udevadm control --reload
systemctl unmask sleep.target suspend.target >/dev/null 2>&1 || true

log "Instalação de vídeo concluída"
echo "Reinicie com: systemctl reboot"
echo "Depois rode: sudo ./video/scripts/verify.sh"
echo "Para desfazer: sudo ./video/scripts/rollback.sh"
echo "Não use sysrq neste aparelho."
