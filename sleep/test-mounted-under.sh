#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
set -eu

cd "$(dirname "$0")/.."

mount_dev=$(lsblk -nrpo NAME | head -n 1)
kname=$(lsblk -nro KNAME | head -n 1)
if [[ -z $mount_dev || ! -b $mount_dev ]]; then
    echo "no block device available" >&2
    exit 1
fi

# Simulate a mounted device with a device-mapper dependency under 03:00.0.
cat() { printf '%s /mnt test rw 0 0\n' "$mount_dev"; }
lsblk() { printf 'dm-0\n'; }
realpath() { printf '/sys/devices/pci0000:00/0000:03:00.0/block/dm-0\n'; }

# Use a fake /sys/fs/btrfs, so that the host's own filesystems don't count.
btrfs=$(mktemp -d)
trap 'rm -rf "$btrfs"' EXIT
source <(sed -n '/^mounted_under()/,/^}/p' sleep/mbp132-s3 | sed "s|/sys/fs/btrfs|$btrfs|g")

if ! mounted_under 0000:03:00.0; then
    echo "mounted_under did not detect the device-mapper volume" >&2
    exit 1
fi

# bcachefs names all its disks in one source, joined by ':'.
# /dev/null stands for a first disk that does not match.
cat() { printf '/dev/null:%s /mnt bcachefs rw 0 0\n' "$mount_dev"; }

if ! mounted_under 0000:03:00.0; then
    echo "mounted_under did not split the bcachefs source" >&2
    exit 1
fi

# A disk of a multi-disk btrfs that no mount line names.
cat() { :; }
mkdir -p "$btrfs/fsid/devices"
: > "$btrfs/fsid/devices/$kname"

if ! mounted_under 0000:03:00.0; then
    echo "mounted_under did not detect the second btrfs disk" >&2
    exit 1
fi

# The same disk under another PCI device must not count.
realpath() { printf '/sys/devices/pci0000:00/0000:79:00.0/block/dm-0\n'; }

if mounted_under 0000:03:00.0; then
    echo "mounted_under matched a disk under another PCI device" >&2
    exit 1
fi
