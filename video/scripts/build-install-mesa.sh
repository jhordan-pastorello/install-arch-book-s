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
  tar -xf "$WORKDIR/mesa-${TAG}.tar.gz" -C "$WORKDIR"
  mv "$WORKDIR/$TAG" "$WORKDIR/mesa-pkg"
else
  log "Reaproveitando $WORKDIR/mesa-pkg"
fi

cp -a "$PATCH_ORIGEM" "$WORKDIR/mesa-pkg/$PATCH_DESTINO"

log "Adicionando o patch ao PKGBUILD"
python3 - "$WORKDIR/mesa-pkg/PKGBUILD" "$WORKDIR/mesa-pkg/$PATCH_DESTINO" <<'PY'
import hashlib
import sys

pkgbuild, patch = sys.argv[1], sys.argv[2]
text = open(pkgbuild, encoding="utf-8").read()
dados = open(patch, "rb").read()
digest_sha = hashlib.sha256(dados).hexdigest()
digest_b2 = hashlib.blake2b(dados).hexdigest()


def adicionar_bloco(conteudo, nome, linha, marcador):
    inicio = conteudo.index(nome + "=(")
    abre = conteudo.index("(", inicio)
    nivel, i = 1, abre + 1
    while nivel:
        if conteudo[i] == "(":
            nivel += 1
        elif conteudo[i] == ")":
            nivel -= 1
        i += 1
    fecha = i - 1
    bloco = conteudo[abre + 1:fecha]
    if marcador in bloco:
        return conteudo
    return conteudo[:fecha].rstrip() + "\n  " + linha + "\n" + conteudo[fecha:]


text = adicionar_bloco(text, "source", "0008-mesa-iris-add-lakefield-9840.patch", "0008-mesa-iris-add-lakefield-9840.patch")
text = adicionar_bloco(text, "sha256sums", "'" + digest_sha + "'", digest_sha)
text = adicionar_bloco(text, "b2sums", "'" + digest_b2 + "'", digest_b2)
open(pkgbuild, "w", encoding="utf-8").write(text)
PY

bash -n "$WORKDIR/mesa-pkg/PKGBUILD" || die "PKGBUILD gerado inválido"

LIBGALLIUM="$(find /usr/lib -maxdepth 1 -name 'libgallium-26.3.1*.so' -print -quit)"
if [[ -n "$LIBGALLIUM" && ! -e "${LIBGALLIUM}.orig" ]]; then
  log "Fazendo backup de $LIBGALLIUM"
  cp -a "$LIBGALLIUM" "${LIBGALLIUM}.orig"
fi

log "Instalando dependências de build e reconstruindo o Mesa (pode demorar)"
pacman -S --needed --noconfirm base-devel >/dev/null
cd "$WORKDIR/mesa-pkg"
makepkg -s --asroot --skippgpcheck --noconfirm -i

log "Mesa reconstruído e instalado"
echo "Verifique com: strings /usr/lib/libgallium-26.3.1*.so | grep 'LKF GT2'"
echo "Reinicie com: systemctl reboot"
