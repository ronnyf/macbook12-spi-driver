#!/bin/sh
# usage: build-debian-source.sh <applespi-<version>.tar.gz> [sign]
# Builds a Debian source package (.dsc/.changes/.tar.xz) from a release
# tarball plus this repo's debian/ directory, for upload to a PPA.
# With "sign", signs with the default GPG key (dpkg-buildpackage -S);
# without it, builds unsigned (-us -uc) for local checking.
# Requires: dpkg-dev, debhelper (>= 13), build-essential.
set -eu
TARBALL=$1
SIGN=${2:-}
[ -f "$TARBALL" ] || { echo "no such tarball: $TARBALL" >&2; exit 1; }
BASE=$(basename "$TARBALL" .tar.gz)          # applespi-1.1.0
PKGVER=${BASE#applespi-}
DEBVER=$(head -1 debian/changelog | sed -n 's/^applespi (\(.*\)) .*/\1/p')
case "$DEBVER" in "$PKGVER"-*) ;; *) echo "debian/changelog version $DEBVER does not match tarball $PKGVER" >&2; exit 1;; esac

# 3.0 (quilt) needs the upstream tarball next to the build directory.
cp "$TARBALL" "applespi_${PKGVER}.orig.tar.gz"
rm -rf _debsrc
mkdir -p _debsrc
tar -xzf "$TARBALL" -C _debsrc
cp -a debian _debsrc/
cd _debsrc
if [ "$SIGN" = sign ]; then
    dpkg-buildpackage -S -sa
else
    dpkg-buildpackage -S -us -uc
fi
cd ..
ls -lh *.dsc *.changes *.tar.xz
