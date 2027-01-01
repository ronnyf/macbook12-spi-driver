#!/bin/sh
# Verify every packaging file carries the same version. Run by CI and
# before publishing; bump all of them together on a release.
set -eu
cd "$(dirname "$0")/.."

fail() { echo "version mismatch: $*" >&2; exit 1; }

PKGVER=$(sed -n 's/^pkgver=//p' PKGBUILD)
PKGREL=$(sed -n 's/^pkgrel=//p' PKGBUILD)
[ -n "$PKGVER" ] && [ -n "$PKGREL" ] || fail "no pkgver/pkgrel in PKGBUILD"

grep -qx "PACKAGE_VERSION=\"$PKGVER\"" dkms.conf || fail "dkms.conf PACKAGE_VERSION != $PKGVER"
grep -qx "PKGVER = $PKGVER" Makefile || fail "Makefile PKGVER != $PKGVER"
grep -qx "pkgver=$PKGVER" packaging/aur/PKGBUILD || fail "packaging/aur/PKGBUILD pkgver != $PKGVER"
grep -qx "pkgrel=$PKGREL" packaging/aur/PKGBUILD || fail "packaging/aur/PKGBUILD pkgrel != $PKGREL"
head -1 debian/changelog | grep -qx "applespi ($PKGVER-$PKGREL) unstable; urgency=medium" \
    || fail "debian/changelog != $PKGVER-$PKGREL"
grep -Eq "^Version:[[:space:]]*$PKGVER\$" packaging/fedora/applespi.spec \
    || fail "packaging/fedora/applespi.spec Version != $PKGVER"
grep -Eq "^Release:[[:space:]]*$PKGREL%\\{\\?dist\\}\$" packaging/fedora/applespi.spec \
    || fail "packaging/fedora/applespi.spec Release != $PKGREL"

echo "versions consistent: $PKGVER-$PKGREL"
