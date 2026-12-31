# Maintainer: Ronny F. <ronnyf@icloud.com>

pkgname=applespi
pkgver=1.1.0
pkgrel=1
pkgdesc='Input driver for the SPI keyboard/trackpad found on 12" MacBooks and newer MacBook Pros, plus touchbar and ALS drivers for iBridge (T1) chip'
arch=(x86_64)
url='https://github.com/ronnyf/macbook12-spi-driver'
license=('GPL-2.0-only')
depends=('dkms')
optdepends=('linux-cachyos-headers: CachyOS kernel headers'
            'linux-lts-headers: Arch LTS kernel headers'
            'linux-zen-headers: Arch Zen kernel headers'
            'clang: for LLVM-based builds with fewer warnings')
# The release workflow publishes this PKGBUILD as a release asset with the
# tarball's sha256 filled in; SKIP here only serves `make package-pacman`.
source=("${pkgname}-${pkgver}.tar.gz::https://github.com/ronnyf/macbook12-spi-driver/releases/download/v${pkgver}/${pkgname}-${pkgver}.tar.gz")
sha256sums=('SKIP')

# Source-only DKMS package: the dkms pacman hooks build, install and depmod
# the modules for every installed kernel (and remove them on uninstall).
package() {
  install -Dm0644 -t "${pkgdir}/usr/src/${pkgname}-${pkgver}/" dkms.conf *.c *.h Makefile
}
