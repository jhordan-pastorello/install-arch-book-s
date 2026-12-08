#!/bin/bash
# Recompila o pacote libfprint do Arch com o driver canvasbio_spi (CB2100) e instala.
# Chamado pelo gancho do pacman (via book-s-fingerprint-rebuild.service) ou à mão.
# Se algo falhar, o libfprint oficial continua instalado: a digital para de
# funcionar, mas o login por senha não é afetado.
set -euo pipefail

BASE=/opt/book-s-fingerprint
WORK=/var/cache/book-s-fingerprint
LOG=/var/log/book-s-fingerprint-rebuild.log
LIB=/usr/lib/libfprint-2.so.2

exec > >(tee -a "$LOG") 2>&1
echo "=== $(date '+%F %T') rebuild ==="

# Espera o pacman que disparou o gancho terminar.
for _ in $(seq 1800); do
    [ -e /var/lib/pacman/db.lck ] || break
    sleep 1
done
[ -e /var/lib/pacman/db.lck ] && { echo "pacman ainda travado; desisto"; exit 1; }

if [ "${1:-}" != "--force" ] && grep -q canvasbio_spi "$LIB" 2>/dev/null; then
    echo "libfprint instalado já tem o driver CB2100; nada a fazer"
    exit 0
fi

ver=$(pacman -Q libfprint | awk '{print $2}')
echo "libfprint instalado: $ver"

rm -rf "$WORK"
install -d -o nobody -g nobody "$WORK"
cp "$BASE/cb2100-libfprint.patch" "$WORK/"
chown nobody:nobody "$WORK/cb2100-libfprint.patch"

asnobody() { runuser -u nobody -- env HOME="$WORK" GNUPGHOME="$WORK/.gnupg" "$@"; }

cd "$WORK"
asnobody git clone -q https://gitlab.archlinux.org/archlinux/packaging/packages/libfprint.git pkg
cd pkg
if asnobody git rev-parse -q --verify "refs/tags/$ver" >/dev/null; then
    asnobody git checkout -q "$ver"
else
    echo "aviso: sem tag $ver no repositório do pacote; usando a versão mais nova"
fi
mv ../cb2100-libfprint.patch .

cat >> PKGBUILD <<'PKG'

# --- book-s-fingerprint: driver canvasbio_spi (CanvasBio CB2100) ---
pkgrel="${pkgrel}.1"
pkgdesc+=" (com driver CanvasBio CB2100)"
source+=(cb2100-libfprint.patch)
b2sums+=(SKIP)
eval "_arch_$(declare -f prepare)"
prepare() {
  _arch_prepare
  cd "$srcdir/$pkgname"
  git apply "$srcdir/cb2100-libfprint.patch"
}
PKG
chown nobody:nobody PKGBUILD

# --skippgpcheck: a tag é assinada, mas o usuário de build não tem a chave;
# o código vem do GitLab oficial do freedesktop por HTTPS.
asnobody makepkg --nocheck --skippgpcheck --noconfirm -f

pkg=$(ls libfprint-[0-9]*.pkg.tar.zst | grep -v -- -debug- | head -1)
echo "instalando $pkg"
pacman -U --noconfirm "$WORK/pkg/$pkg"

grep -q canvasbio_spi "$LIB" && echo "ok: driver CB2100 instalado"
systemctl try-restart fprintd.service || true
