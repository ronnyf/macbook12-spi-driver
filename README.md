Input driver for the SPI keyboard / trackpad found on 12" MacBooks (2015 and later) and newer MacBook Pros (late 2016 through mid 2018), as well a simple touchbar and ambient-light-sensor driver for late 2016 MacBook Pro's and later.

The keyboard / trackpad driver here is now included in the kernel as of v5.3.

NOTE:
-----
The touchbar driver was refactored in late 2018; if you're upgrading from the `appletb` driver, please see the [Upgrading](#upgrading) section; if you're running a kernel before 4.16 then please check out the [legacy](../../tree/touchbar-driver-monolithic) branch instead.

Using it:
---------
If you're on any MacBook or MacBook Pro other than MacBook8,1 (2015), and you're running a kernel before 4.11, then you'll need to boot the kernel with `intremap=nosid`. In all cases make sure you don't have `noapic` in your kernel options.

**Minimum kernel version: 4.14**. Earlier kernels are not supported.

On all MacBook's and MacBook Pros you need to make sure the `spi_pxa2xx_platform` and `intel_lpss_pci` modules are loaded (if these don't exist, you need to (re)compile your kernel with `CONFIG_SPI_PXA2XX=m` and `CONFIG_MFD_INTEL_LPSS_PCI=m`).

For best results everywhere, make sure all three modules (this `applespi` driver plus the two core ones mentioned above) are present in your initramfs/initrd so that the keyboard is functional by the time the prompt for the disk password appears. Also, having them loaded early also appears to remove the need for the `irqpoll` kernel parameter on MacBook8,1's.

Lastly, please see the [Keyboard/Touchpad/Touchbar](https://gist.github.com/roadrunner2/1289542a748d9a104e7baec6a92f9cd7#keyboardtouchpadtouchbar) section of my gist for recommended user-space configurations and more details.

DKMS module (Debian & co):
--------------------------
From a checkout of this repo, as root:
```
sudo make dkms-install
```
This stages a clean copy in `/usr/src/applespi-1.1.0` and runs `dkms install`
for all four modules; DKMS rebuilds them on future kernel upgrades. It also
writes `/etc/modprobe.d/apple-ibridge.conf` with `blacklist hid-sensor-hub`,
so the ALS interface is claimed by `apple_ib_als` rather than the generic
sensor stack. This blacklist also affects other HID sensor hubs on the machine.

Debian/Ubuntu users who need the keyboard at the early-boot password prompt
must still add the three modules to the initramfs and rebuild it:
```
echo -e "\n# applespi\napplespi\nspi_pxa2xx_platform\nintel_lpss_pci" >> /etc/initramfs-tools/modules
sudo update-initramfs -u
```
Then reboot with `sudo reboot`.

To remove everything again: `sudo make dkms-uninstall` then reboot. This removes
the DKMS source and `/etc/modprobe.d/apple-ibridge.conf`.

Manual DKMS alternative (as root):
```
apt install dkms
git clone https://github.com/ronnyf/macbook12-spi-driver.git /usr/src/applespi-1.1.0
dkms install -m applespi -v 1.1.0
printf '%s\n' 'blacklist hid-sensor-hub' > /etc/modprobe.d/apple-ibridge.conf
```
Use the initramfs step above as well when needed, and remove the blacklist file
when uninstalling a manual install.

Akmods module (RPM Fusion / Red Hat & co):
------------------------------------------
You can build the akmod package from this repository:

https://pagure.io/fedora-macbook12-spi-driver-kmod

Or use this [copr repository](https://copr.fedorainfracloud.org/coprs/meeuw/macbook12-spi-driver-kmod/):
```
$ dnf copr enable meeuw/macbook12-spi-driver-kmod

$ dnf install macbook12-spi-driver-kmod
```

Pacman package (Arch Linux & co):
---------------------------------
The package is source-only: the `dkms` pacman hooks build and install the
modules for every installed kernel and rebuild them on kernel updates. Install
the headers for each kernel you boot (`linux-headers`, `linux-lts-headers`, ...).

Install the prebuilt package from the latest [GitHub Release](https://github.com/ronnyf/macbook12-spi-driver/releases):

```bash
curl -LO https://github.com/ronnyf/macbook12-spi-driver/releases/latest/download/applespi-1.1.0-1-x86_64.pkg.tar.zst
sudo pacman -U applespi-1.1.0-1-x86_64.pkg.tar.zst
```

On CachyOS the same prebuilt package works: install
`linux-cachyos-headers` first, then `pacman -U` the package as above.
DKMS builds against the clang-built kernel automatically (the Makefile
picks the toolchain from the headers' `.config`).

If pacman reports `Missing <kernel> kernel modules tree`, a headers package
is installed for a kernel that is no longer present. Remove the stale headers
package (for example, `sudo pacman -R linux-headers`) or install its matching
kernel, then retry. Do not delete files under `/usr/lib/modules` manually.

Or download the `PKGBUILD` from the latest release (it carries the release
tarball's sha256) and build it in an empty directory:

```bash
mkdir applespi && cd applespi
wget https://github.com/ronnyf/macbook12-spi-driver/releases/latest/download/PKGBUILD
makepkg -si
```

Debian/Ubuntu package:
----------------------
The `.deb` from a [GitHub Release](https://github.com/ronnyf/macbook12-spi-driver/releases)
is also source-only DKMS: its maintainer scripts run `dkms add` and `dkms install`
for every kernel with headers installed, and remove the modules on uninstall.

```bash
sudo apt install dkms linux-headers-generic
sudo dpkg -i applespi_1.1.0_all.deb
```

If the kernel headers are installed afterwards, run `sudo dkms autoinstall`.

To build from the repository locally:

```bash
make package-pacman
makepkg -si
```

What doesn't work:
------------------
* Autodetection of ISO layout
* Resume on MacBook8,1

Debugging:
----------
Packet tracing is exposed via the kernel tracepoints framework. Tracing of individual packet types can be enabled with something like the following:
```
echo 1 | sudo tee /sys/kernel/debug/tracing/events/applespi/applespi_keyboard_data/enable
```
The packets are then visible in `/sys/kernel/debug/tracing/trace`

Trackpad dimensions logging can be enabled with
```
echo 1 | sudo tee /sys/kernel/debug/applespi/enable_tp_dim
```
and then viewed with something like
```
sudo watch /sys/kernel/debug/applespi/tp_dim
```

Touchbar/ALS/iBridge:
---------------------
The touchbar and ambient-light-sensor (ALS) are part of the iBridge chip, and hence there are 3 modules corresponding to these (`apple_ibridge`, `apple_ib_tb`, and `apple_ib_als`). Generally loading any one of these will load the others, unless you are loading them via `insmod`. If loading manually (i.e. via `insmod`), you need to first load the `industrialio_triggered_buffer` module.

The touchbar driver provides basic touchbar functionality (enabling the touchbar and switching between modes based on the FN key). The touchbar is automatically dimmed and later switched off if no (internal) keyboard, touchpad, or touchbar input is received for a period of time; any (internal) keyboard, touchpad, or touchbar input switches it back on. The timeouts till the touchbar is dimmed and turned off can be changed via the `idle_timeout` and `dim_timeout` module params or sysfs attributes (`/sys/class/input/input9/device/...`); they default to 5 min and 4.5 min, respectively. See also `modinfo apple_ib_tb`.

The ALS driver exposes the ambient light sensor; if you have the `iio-sensor-proxy` installed then it should be recognized and handled automatically.

Kernel 7.3+ removed `struct acpi_driver` (commit `541b293ab186`), so `apple-ibridge` binds to the ACPI-created `APP7777` platform device via `platform_driver` + `ACPI_COMPANION` on kernels >= 7.3, and to the `acpi_driver` on older kernels. It powers the T1 on via the `SOCW` ACPI method at probe; without it the iBridge never enumerates on USB (`05ac:8600`) and the Touch Bar stays dark.

Deep sleep (MacBookPro13,2):
-----------------------------
Out of the box the machine suspends into deep S3 and never resumes. The
`sleep/` files fix that (verified on a MacBookPro13,2, kernel 7.4):

```
sudo make install-sleep
sudo systemctl suspend   # wake with the power button
```

To undo all three sleep changes, run `sudo make uninstall-sleep`.

* `61-mbp132-nvme-d3cold.rules` — the Apple S3X NVMe must not enter D3cold.
* `90-mbp132-deep.conf` — pins `MemorySleepMode=deep`.
* `mbp132-s3` — a `system-sleep` hook that PCI-removes the two Alpine Ridge
  Thunderbolt upstreams (`03:00.0`, `79:00.0`) and the BCM43602 Wi-Fi
  (`02:00.0`) before sleep and rescans after resume; wake sources that fire
  instantly (ARPT, SPIT, PCIe root ports, TBT xHCI) are masked for the sleep
  and restored after. The firmware cuts power to the Thunderbolt controllers
  in S3 whatever the kernel asks, and the Wi-Fi firmware hangs across S3.

Known limitation: after a very short sleep one Thunderbolt side may not
return until the next, longer sleep. The keyboard cannot wake from suspend
(SPIT is masked because ghost events woke the machine in seconds); use the
power button or the lid.

Unmount every Thunderbolt volume, and turn off swap on it, before suspend: the
firmware cuts power to the controller whether or not the hook removes it. The
hook does not remove a side that it finds in use (including LUKS, LVM and
multi-disk btrfs or bcachefs), but this is untested on hardware. It does not
see ZFS pools: export them.

After updating this repository, run `sudo make install-sleep` again to update
the installed hook.

Verified (MacBookPro13,2, kernel 7.4.0-6-cachyos): suspend → power-button
wake, Wi-Fi reconnects, Touch Bar and iBridge unaffected. Without the hook,
the journal stops at `PM: suspend entry (deep)` and the machine never
resumes.

Upgrading:
----------
The touchbar and ALS drivers used to be in a single module, `appletb`. This has now been split up into 3 modules, `apple_ibridge`, `apple_ib_tb`, and `apple_ib_als`. Generally whereever you were using `appletb` (e.g. in the initrd/dracut/whatever configs) you want to use `apple_ib_tb` now. Also, make sure to remove the old `appletb` module, either by first removing every installed version with `sudo dkms remove applespi/<version> --all` (list them with `dkms status applespi`) before upgrading, or by manually removing the driver (e.g. `sudo find /lib/modules/ -name appletb.ko | xargs rm`).

Some useful threads:
--------------------
* https://bugzilla.kernel.org/show_bug.cgi?id=108331
* https://bugzilla.kernel.org/show_bug.cgi?id=99891
