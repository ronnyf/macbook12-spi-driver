#!/bin/bash
# Developer compile check: builds this checkout against Arch `linux` and
# `linux-lts` headers in a throwaway container. Useful on hosts without
# kernel headers (e.g. macOS with Docker Desktop). Not part of the package.
#
# Usage: scripts/docker-build.sh
set -euo pipefail
cd "$(dirname "$0")/.."
command -v docker >/dev/null 2>&1 || { echo "docker not found (install Docker/Docker Desktop)"; exit 1; }
docker run --rm -i --platform linux/amd64 -v "$PWD":/src:ro archlinux:latest bash -s <<'IN'
pacman -Syu --noconfirm --needed --disable-sandbox base-devel linux-headers linux-lts-headers >/dev/null ||
	{ echo "pacman failed"; exit 1; }
rc=0
shopt -s nullglob
dirs=(/usr/lib/modules/*/build)
[ ${#dirs[@]} -gt 0 ] || { echo "no kernel headers found"; exit 1; }
for b in "${dirs[@]}"; do
	K=${b%/build}
	K=${K##*/}
	rm -rf /b && cp -r /src /b && make -C /b KVERSION="$K" clean >/dev/null 2>&1 || { echo "setup/clean failed for $K"; rc=1; continue; }
	if make -C /b KVERSION="$K" all >/tmp/log 2>&1; then
		echo "OK   $K ($(grep -ci 'warning:' /tmp/log) warnings)"
		grep -i -A3 'warning:' /tmp/log || true
	else
		echo "FAIL $K"; grep -iE -A3 'error|warning:|\*\*\*' /tmp/log || tail -n 20 /tmp/log; rc=1
	fi
done
exit $rc
IN
