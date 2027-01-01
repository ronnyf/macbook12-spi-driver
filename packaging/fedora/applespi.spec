# DKMS source package, mirroring the Arch (PKGBUILD) and Debian (debian/)
# packages: %post installs the source into /usr/src and DKMS builds the
# modules for every installed kernel. No kernel-devel is needed at
# package-build time. Built on COPR; see packaging/README.md.
Name:           applespi
Version:        1.1.0
Release:        2%{?dist}
Summary:        DKMS source for the MacBook SPI keyboard/trackpad, Touch Bar and ALS drivers
License:        GPL-2.0-only
URL:            https://github.com/ronnyf/macbook12-spi-driver
Source0:        %{name}-%{version}.tar.gz
BuildArch:      noarch
Requires:       dkms

%description
Source-only DKMS package: builds the applespi, apple-ibridge,
apple-ib-tb and apple-ib-als kernel modules for every installed
kernel and rebuilds them on kernel updates.

# The release tarball unpacks with the sources at the top level, so
# extract it directly instead of using %setup.
%prep
tar -xzf %{SOURCE0}

%install
install -Dm0644 -t %{buildroot}%{_usrsrc}/%{name}-%{version}/ \
    dkms.conf *.c *.h Makefile

%post
dkms add -m %{name} -v %{version} 2>/dev/null || true
# Every kernel with headers. None: still configured. Build error: fail.
fail=0
for kdir in /usr/lib/modules/*/build; do
    [ -e "$kdir" ] || continue
    dkms install -m %{name} -v %{version} -k "$(basename "$(dirname "$kdir")")" --force || fail=1
done
[ "$fail" = 0 ]

%preun
if [ $1 -eq 0 ]; then
    dkms remove -m %{name} -v %{version} --all 2>/dev/null || true
fi

%files
%dir %{_usrsrc}/%{name}-%{version}
%{_usrsrc}/%{name}-%{version}/*

%changelog
* Wed Dec 30 2026 Ronny F. <ronnyf@icloud.com> - 1.1.0-1
- Initial COPR release as a DKMS source package.
