obj-m += applespi.o
obj-m += apple-ibridge.o
obj-m += apple-ib-tb.o
obj-m += apple-ib-als.o

CFLAGS_applespi.o = -I$(src)	# for tracing

KVERSION := $(KERNELRELEASE)
ifeq ($(origin KERNELRELEASE), undefined)
KVERSION := $(shell uname -r)
endif
KDIR := /lib/modules/$(KVERSION)/build
PWD := $(shell pwd)

# Match the compiler/toolchain used to build the running kernel
# Anchored: GCC kernels carry "# CONFIG_CC_IS_CLANG is not set" and CONFIG_LLD_VERSION=0.
_KERN_CLANG := $(shell grep -q '^CONFIG_CC_IS_CLANG=y' $(KDIR)/.config 2>/dev/null && echo 1)
_KERN_LLD := $(shell grep -q '^CONFIG_LD_IS_LLD=y' $(KDIR)/.config 2>/dev/null && echo 1)
_KERN_FLAGS :=
ifeq ($(_KERN_CLANG),1)
  _CLANG := $(shell which clang 2>/dev/null)
  _LLVM_AR := $(shell which llvm-ar 2>/dev/null)
  _LLVM_NM := $(shell which llvm-nm 2>/dev/null)
  _LLVM_OBJCOPY := $(shell which llvm-objcopy 2>/dev/null)
  _LLVM_OBJDUMP := $(shell which llvm-objdump 2>/dev/null)
  ifneq ($(_CLANG),)
    _KERN_FLAGS += CC=clang
    ifneq ($(_LLVM_AR),)
      _KERN_FLAGS += AR=$(_LLVM_AR)
    endif
    ifneq ($(_LLVM_NM),)
      _KERN_FLAGS += NM=$(_LLVM_NM)
    endif
    ifneq ($(_LLVM_OBJCOPY),)
      _KERN_FLAGS += OBJCOPY=$(_LLVM_OBJCOPY)
    endif
    ifneq ($(_LLVM_OBJDUMP),)
      _KERN_FLAGS += OBJDUMP=$(_LLVM_OBJDUMP)
    endif
  endif
endif
ifeq ($(_KERN_LLD),1)
  _LLD := $(shell which ld.lld 2>/dev/null)
  ifneq ($(_LLD),)
    _KERN_FLAGS += LD=$(_LLD)
  endif
endif

.PHONY: all clean distclean install test package-pacman

all:
	$(MAKE) -C $(KDIR) M=$(PWD) $(_KERN_FLAGS) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

# makepkg leftovers from package-pacman; kept out of clean, which DKMS runs.
distclean: clean
	rm -rf pkg src $(PKGNAME)-$(PKGVER).tar.gz

install:
	$(MAKE) -C $(KDIR) M=$(PWD) modules_install

# Not a test suite: reloads applespi.ko only (the iBridge modules must not
# be live-reloaded). insmod loads no dependencies; modprobe applespi once first.
test: all
	@test "$$(id -u)" = 0 || { echo "run as root: sudo make test"; exit 1; }
	if grep -q '^applespi ' /proc/modules; then rmmod applespi; fi
	insmod ./applespi.ko

PKGNAME = applespi
PKGVER = 1.0.0

# DKMS install/uninstall. DKMS rebuilds the modules on future kernel
# upgrades (AUTOINSTALL). Reboot after installing: the iBridge stack
# must not be live-reloaded.
DKMS_SRC := /usr/src/$(PKGNAME)-$(PKGVER)
# Stage from this Makefile's directory, not the caller's cwd.
DKMS_TREE := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

.PHONY: dkms-install dkms-uninstall

dkms-install:
	@test "$$(id -u)" = 0 || { echo "run as root: sudo make dkms-install"; exit 1; }
	command -v dkms >/dev/null || { echo "dkms not installed"; exit 1; }
	@if command -v pacman >/dev/null 2>&1 && pacman -Qo $(DKMS_SRC) >/dev/null 2>&1; then \
		echo "$(DKMS_SRC) is owned by pacman; refusing to overwrite it"; \
		exit 1; \
	fi
	@test "$(realpath $(DKMS_TREE))" != "$(realpath $(DKMS_SRC))" || { echo "run from a checkout outside $(DKMS_SRC)"; exit 1; }
	rm -rf $(DKMS_SRC).new
	mkdir -p $(DKMS_SRC).new
	bash -o pipefail -c 'tar -C "$(DKMS_TREE)" --exclude=.git --exclude="*.ko" --exclude="*.o" --exclude="*.mod*" \
	    --exclude=".*.cmd" --exclude="*.tar.gz" --exclude="*.pkg.tar.zst" --exclude='./scripts' \
	    --exclude=Module.symvers --exclude=modules.order \
	    -cf - . | tar -C "$(DKMS_SRC).new" -xf -'
# Prove the new source builds before the working modules are removed.
	$(MAKE) -C $(DKMS_SRC).new all || { rm -rf $(DKMS_SRC).new; exit 1; }
	$(MAKE) -C $(DKMS_SRC).new clean
	rm -rf $(DKMS_SRC)
	mv $(DKMS_SRC).new $(DKMS_SRC)
	@if [ -n "$$(dkms status -m $(PKGNAME) -v $(PKGVER) 2>/dev/null)" ]; then \
		dkms remove -m $(PKGNAME) -v $(PKGVER) --all; \
	fi
	dkms install -m $(PKGNAME) -v $(PKGVER)
	printf '%s\n' 'blacklist hid-sensor-hub' > /etc/modprobe.d/apple-ibridge.conf
	@echo "Installed: $$(dkms status -m $(PKGNAME) -v $(PKGVER))"
	@echo "Reboot now (sudo reboot). After reboot the Touch Bar should light"
	@echo "and 'lsusb' should show 05ac:8600 (iBridge)."

dkms-uninstall:
	@test "$$(id -u)" = 0 || { echo "run as root: sudo make dkms-uninstall"; exit 1; }
	command -v dkms >/dev/null || { echo "dkms not installed"; exit 1; }
	@if command -v pacman >/dev/null 2>&1 && pacman -Qo $(DKMS_SRC) >/dev/null 2>&1; then \
		echo "$(DKMS_SRC) is owned by pacman; refusing to overwrite it"; \
		exit 1; \
	fi
	@if [ -n "$$(dkms status -m $(PKGNAME) -v $(PKGVER) 2>/dev/null)" ]; then \
		dkms remove -m $(PKGNAME) -v $(PKGVER) --all; \
	else \
		echo "not installed for any kernel; skipping dkms remove"; \
	fi
	rm -f /etc/modprobe.d/apple-ibridge.conf
	rm -rf $(DKMS_SRC)
	@echo "Removed. Reboot (sudo reboot) to unload the modules."

# Deep (S3) sleep for MacBookPro13,2: NVMe D3cold ban, MemorySleepMode=deep,
# and a system-sleep hook that PCI-removes the Thunderbolt upstreams and
# the BCM43602 Wi-Fi before sleep and rescans after resume. Wake sources
# that fire instantly are masked for the sleep. See sleep/ and README.
.PHONY: install-sleep uninstall-sleep

install-sleep:
	@test "$$(id -u)" = 0 || { echo "run as root: sudo make install-sleep"; exit 1; }
	@test "$$(cat /sys/class/dmi/id/product_name 2>/dev/null)" = MacBookPro13,2 || { echo "install-sleep is only for MacBookPro13,2"; exit 1; }
	install -m 0755 sleep/mbp132-s3 /usr/lib/systemd/system-sleep/mbp132-s3
	install -m 0644 sleep/61-mbp132-nvme-d3cold.rules /etc/udev/rules.d/61-mbp132-nvme-d3cold.rules
	mkdir -p /etc/systemd/sleep.conf.d
	install -m 0644 sleep/90-mbp132-deep.conf /etc/systemd/sleep.conf.d/90-mbp132-deep.conf
	udevadm control --reload-rules
	udevadm trigger --subsystem-match=pci --action=change
	@echo "Installed. Test with: sudo systemctl suspend (wake with the power button)."

uninstall-sleep:
	@test "$$(id -u)" = 0 || { echo "run as root: sudo make uninstall-sleep"; exit 1; }
	rm -f /usr/lib/systemd/system-sleep/mbp132-s3
	rm -f /etc/udev/rules.d/61-mbp132-nvme-d3cold.rules
	rm -f /etc/systemd/sleep.conf.d/90-mbp132-deep.conf
	udevadm control --reload-rules
	@echo "Removed. Reboot or reload systemd sleep configuration as needed."

package-pacman:
	tar czf $(PKGNAME)-$(PKGVER).tar.gz --exclude-vcs --exclude='*.tar.gz' --exclude='.git' .
	makepkg --force -s
