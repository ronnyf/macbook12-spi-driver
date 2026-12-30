#!/bin/sh
# usage: build-deb.sh <source-dir> <version> <base-version>
# Builds a DKMS source .deb from a release tarball extraction, mirroring
# the layout the PKGBUILD installs: /usr/src/applespi-<base> with
# dkms.conf, *.c, *.h and Makefile. DKMS builds the four modules for
# every installed kernel on configure, and removes them on prerm.
set -eu
SRC=$1 VERSION=$2 BASE=$3
GITHUB_REPOSITORY=${GITHUB_REPOSITORY:-ronnyf/macbook12-spi-driver}
PKG=applespi
DEB="${PKG}_${VERSION}_all.deb"

rm -rf _deb
R=_deb
DEST="$R/usr/src/${PKG}-${BASE}"
mkdir -p "$DEST" "$R/DEBIAN"

cp "$SRC/dkms.conf" "$SRC"/*.c "$SRC"/*.h "$SRC/Makefile" "$DEST/"

printf '%s\n' \
  "Package: ${PKG}" \
  "Version: ${VERSION}" \
  "Architecture: all" \
  "Maintainer: Ronny F. <ronnyf@icloud.com>" \
  "Section: kernel" \
  "Priority: optional" \
  "Depends: dkms" \
  "Recommends: linux-headers-generic" \
  "Homepage: https://github.com/${GITHUB_REPOSITORY}" \
  "Installed-Size: $(du -sk "$R" | cut -f1)" \
  "Description: DKMS source package for the MacBook SPI keyboard/trackpad, Touch Bar and ALS drivers" \
  " Builds the applespi, apple-ibridge, apple-ib-tb and apple-ib-als" \
  " kernel modules via DKMS, rebuilding automatically on each kernel update." \
  > "$R/DEBIAN/control"

printf '%s\n' \
  '#!/bin/sh' 'set -e' \
  "N=${PKG}" "V=${BASE}" \
  'case "$1" in' \
  '  configure|abort-upgrade|abort-remove|abort-deconfigure)' \
  '    dkms add -m "$N" -v "$V" 2>/dev/null || true' \
  '    # Every kernel with headers. None: still configured. Build error: fail.' \
  '    fail=0' \
  '    for kdir in /lib/modules/*/build; do' \
  '        [ -e "$kdir" ] || continue' \
  '        dkms install -m "$N" -v "$V" -k "$(basename "$(dirname "$kdir")")" --force || fail=1' \
  '    done' \
  '    [ "$fail" = 0 ]' \
  '    ;;' \
  'esac' \
  > "$R/DEBIAN/postinst"

printf '%s\n' \
  '#!/bin/sh' 'set -e' \
  "N=${PKG}" "V=${BASE}" \
  'case "$1" in' \
  '  remove|upgrade|deconfigure)' \
  '    dkms remove -m "$N" -v "$V" --all 2>/dev/null || true' \
  '    ;;' \
  'esac' \
  > "$R/DEBIAN/prerm"

chmod 755 "$R/DEBIAN/postinst" "$R/DEBIAN/prerm"
dpkg-deb --build --root-owner-group "$R" "$DEB"

dpkg-deb -I "$DEB"
dpkg-deb -c "$DEB" | sed -n 1,20p
