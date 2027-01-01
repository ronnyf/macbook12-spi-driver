# Packaging: AUR, Launchpad PPA, COPR

All three packages are source-only DKMS: they install
`dkms.conf`, `*.c`, `*.h` and `Makefile` into `/usr/src/applespi-<version>/`
and let DKMS build the four modules for every installed kernel.

| Distro | Package | Source here |
|---|---|---|
| Arch / CachyOS | AUR `applespi` | `packaging/aur/` |
| Ubuntu / Debian | PPA `applespi` | `debian/` |
| Fedora | COPR `applespi` (DKMS) | `packaging/fedora/applespi.spec` |

Version is carried in `PKGBUILD`, `dkms.conf`, `Makefile`,
`packaging/aur/PKGBUILD`, `debian/changelog` and
`packaging/fedora/applespi.spec`. Bump all together; `scripts/check-versions.sh`
(and CI) fails if any disagree. The AUR `sha256sums` is the GitHub release
tarball's digest — update it from the release, then regenerate
`packaging/aur/.SRCINFO` with `makepkg --printsrcinfo`.

The PPA is deployed by CI on each `v*` tag (`.github/workflows/ppa.yml`);
AUR and COPR still need accounts/keys that CI does not have, so those are
published by hand, once, after the GitHub Release exists. None of these
have been published yet (as of 1.1.0): AUR has no `applespi`, and the
old `meeuw/macbook12-spi-driver-kmod` COPR project is gone.

## AUR (Arch / CachyOS)

Requires an [AUR account](https://aur.archlinux.org/) with an SSH key
registered. First submission:

```bash
git clone ssh://aur@aur.archlinux.org/applespi.git
cp packaging/aur/PKGBUILD packaging/aur/.SRCINFO applespi/
cd applespi && git add -A && git commit -m 'Initial import: applespi 1.1.0-1' && git push
```

Later releases: bump `pkgver`/`pkgrel` and `sha256sums` in
`packaging/aur/PKGBUILD`, regenerate `.SRCINFO`, copy both into the AUR
clone, commit, push. Users install with any AUR helper (`paru -S applespi`)
or `makepkg -si` in the clone. CachyOS works the same — install
`linux-cachyos-headers` first; DKMS picks the clang toolchain from the
headers' `.config` (see `Makefile`).

## Launchpad PPA (Ubuntu)

Deployed by CI: `.github/workflows/ppa.yml` runs on each `v*` tag (or
manually via *Run workflow* with an existing tag). It builds the unsigned
source package from the release-style tarball, signs it with `debsign`,
and uploads with `dput`. One-time setup:

1. Launchpad account, a GPG key uploaded to Launchpad (its fingerprint
   must be the one signing the upload), and a PPA (`launchpad.net` →
   `+ New resource` → Personal package archive, e.g. `ppa:ronnyf/macbook12-spi`).
2. Repo secrets: `LAUNCHPAD_GPG_PRIVATE_KEY` (armored private key,
   `gpg --armor --export-secret-keys <keyid>`), `LAUNCHPAD_GPG_PASSPHRASE`,
   `LAUNCHPAD_GPG_KEY_ID` (key ID or fingerprint). Optionally the `PPA`
   repo variable (`user/name`); the default is `ronnyf/macbook12-spi`. An
   The `ppa-signing` GitHub environment holds the secrets and may require approval before upload.

Launchpad builds the `.deb` for every series the PPA supports; the
changelog distribution is `unstable`, which Launchpad accepts for PPAs.
Users:

```bash
sudo add-apt-repository ppa:ronnyf/macbook12-spi
sudo apt install applespi
```

## COPR (Fedora)

Fedora's equivalent of a PPA/AUR is a [COPR](https://copr.fedorainfracloud.org/)
project (there is no DKMS-free official route for out-of-tree modules;
akmods would need a kmodtool-generated per-kernel spec, so this ships
the same DKMS packaging as Arch/Debian). Requires a Fedora account with
an SSH key and `copr-cli` (`dnf install copr-cli`):

```bash
copr-cli create --enable-net --init-build-root macbook12-spi-driver
# Build an SRPM, then let COPR build it for each Fedora release:
rpmbuild -bs packaging/fedora/applespi.spec   # needs rpm-build; Source0
                                              # is the release tarball
copr-cli build ronnyf/macbook12-spi-driver --chroot fedora-45-x86_64 \
    applespi-1.1.0-1.fc45.src.rpm
```

Add `--chroot fedora-46-x86_64` etc. for other releases, and a
`--chroot` per release on each update. Users:

```bash
sudo dnf copr enable ronnyf/macbook12-spi-driver
sudo dnf install applespi
```

## Checking without publishing

CI (`.github/workflows/packaging.yml`) runs `scripts/check-versions.sh`,
regenerates the AUR `.SRCINFO` and diffs it, builds the Debian source
package and the Fedora RPM. Locally:

```bash
scripts/check-versions.sh
(cd packaging/aur && makepkg --printsrcinfo | diff - .SRCINFO)
```
