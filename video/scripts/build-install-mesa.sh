#!/usr/bin/env bash
# Reconstrói o pacote Mesa 26.3.1-3 do Arch com o patch Lakefield e instala.
# Usa o PKGBUILD oficial fixado na versão testada; o patch só adiciona o ID 0x9840.
set -euo pipefail

VIDEO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORKDIR="${WORKDIR:-/var/tmp/install-arch-book-s-video}"
TAG="1-26.3.1-3"
URL="https://gitlab.archlinux.org/archlinux/packaging/packages/mesa/-/archive/${TAG}/${TAG}.tar.gz"
PATCH_ORIGEM="$VIDEO_DIR/patches/0008-mesa-iris-add-lakefield-9840.patch"
PATCH_DESTINO="0008-mesa-iris-add-lakefield-9840.patch"

log() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERRO: %s\n' "$*" >&2; exit 1; }

[[ $EUID -eq 0 ]] || die "Rode como root: sudo $0"
[[ -f "$PATCH_ORIGEM" ]] || die "Patch não encontrado: $PATCH_ORIGEM"

for cmd in curl tar patch python3 makepkg pacman; do
  command -v "$cmd" >/dev/null 2>&1 || die "Ferramenta ausente: $cmd"
done

log "Preparando diretório de trabalho: $WORKDIR"
install -d -m 700 "$WORKDIR"

if [[ ! -d "$WORKDIR/mesa-pkg" ]]; then
  log "Baixando o PKGBUILD oficial do Mesa ($TAG)"
  curl -fL --retry 3 -o "$WORKDIR/mesa-${TAG}.tar.gz" "$URL"
  rm -rf "$WORKDIR/mesa-pkg"
  # O GitLab nomeia a pasta como <projeto>-<tag>-<commit>; pega o nome real do tarball.
  TOPO="$(tar -tzf "$WORKDIR/mesa-${TAG}.tar.gz" | head -1 | cut -d/ -f1)"
  [[ -n "$TOPO" ]] || die "Tarball do PKGBUILD vazio ou inválido"
  rm -rf "${WORKDIR:?}/$TOPO"
  tar -xf "$WORKDIR/mesa-${TAG}.tar.gz" -C "$WORKDIR"
  mv "$WORKDIR/$TOPO" "$WORKDIR/mesa-pkg"
else
  log "Reaproveitando $WORKDIR/mesa-pkg"
fi

cp -a "$PATCH_ORIGEM" "$WORKDIR/mesa-pkg/$PATCH_DESTINO"

log "Adicionando o patch ao PKGBUILD"
python3 - "$WORKDIR/mesa-pkg/PKGBUILD" "$WORKDIR/mesa-pkg/$PATCH_DESTINO" <<'PY'
import hashlib
import os
import sys

# O PKGBUILD do Mesa acrescenta os crates Rust a source=() num loop depois da lista
# principal. Inserir o patch no meio de source=() e as somas no fim dos arrays de
# checksum desalinha tudo. Por isso o patch e as somas vao juntos no fim do arquivo,
# com +=, e ficam sempre na ultima posicao dos tres arrays. O prepare() aplica todo
# *.patch de source=().
pkgbuild, patch = sys.argv[1], sys.argv[2]
nome = os.path.basename(patch)
dados = open(patch, "rb").read()
sha = hashlib.sha256(dados).hexdigest()
b2 = hashlib.blake2b(dados).hexdigest()

linhas = open(pkgbuild, encoding="utf-8").read().splitlines()
marca = "# install-arch-book-s: patch Lakefield 9840"
# Remove edicoes anteriores (inclusive do formato antigo) para poder rodar de novo.
limpas = [l for l in linhas if nome not in l and sha not in l and b2 not in l and l != marca]
limpas += [
    marca,
    "source+=(" + nome + ")",
    "sha256sums+=('" + sha + "')",
    "b2sums+=('" + b2 + "')",
]
open(pkgbuild, "w", encoding="utf-8").write("\n".join(limpas) + "\n")
PY

bash -n "$WORKDIR/mesa-pkg/PKGBUILD" || die "PKGBUILD gerado inválido"

LIBGALLIUM="$(find /usr/lib -maxdepth 1 -name 'libgallium-26.3.1*.so' -print -quit)"
if [[ -n "$LIBGALLIUM" && ! -e "${LIBGALLIUM}.orig" ]]; then
  log "Fazendo backup de $LIBGALLIUM"
  cp -a "$LIBGALLIUM" "${LIBGALLIUM}.orig"
fi

log "Instalando dependências de build e reconstruindo o Mesa (pode demorar)"
pacman -S --needed --noconfirm base-devel >/dev/null

# O makepkg não roda como root (a opção --asroot saiu no pacman 4.2).
# Compila como o usuário que chamou o sudo ou, sem ele, como um usuário de build temporário.
BUILD_USER="${SUDO_USER:-}"
if [[ -z "$BUILD_USER" || "$BUILD_USER" == root ]]; then
  BUILD_USER=lkf-mesa-build
  id "$BUILD_USER" >/dev/null 2>&1 || useradd -r -M -d "$WORKDIR" -s /usr/bin/nologin "$BUILD_USER"
fi
chmod 755 "$WORKDIR"
chown -R "$BUILD_USER:" "$WORKDIR/mesa-pkg"
cd "$WORKDIR/mesa-pkg"

log "Instalando as dependências do PKGBUILD"
mapfile -t DEPS < <(runuser -u "$BUILD_USER" -- makepkg --printsrcinfo \
  | awk -F' = ' '/^[[:space:]]+(make)?depends = /{print $2}' | sort -u)
pacman -S --needed --noconfirm --asdeps "${DEPS[@]}"

log "Compilando como $BUILD_USER"
runuser -u "$BUILD_USER" -- makepkg -f --nodeps --nocheck --skippgpcheck --noconfirm

log "Instalando só os pacotes do Mesa que já estão no sistema"
INSTALAR=()
while read -r f; do
  [[ -f $f ]] || continue
  n=$(pacman -Qqp "$f")
  if [[ $n == mesa ]] || pacman -Qq "$n" >/dev/null 2>&1; then INSTALAR+=("$f"); fi
done < <(runuser -u "$BUILD_USER" -- makepkg --packagelist)
[[ ${#INSTALAR[@]} -gt 0 ]] || die "Nenhum pacote do Mesa foi gerado"
pacman -U --noconfirm "${INSTALAR[@]}"

log "Mesa reconstruído e instalado"
echo "Verifique com: strings /usr/lib/libgallium-26.3.1*.so | grep 'LKF GT2'"
echo "Reinicie com: systemctl reboot"
