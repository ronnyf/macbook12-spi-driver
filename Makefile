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
_KERN_CLANG := $(shell grep -q CONFIG_CC_IS_CLANG $(KDIR)/.config 2>/dev/null && echo 1)
_KERN_LLD := $(shell grep -q CONFIG_LLD_VERSION $(KDIR)/.config 2>/dev/null && echo 1)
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

all:
	$(MAKE) -C $(KDIR) M=$(PWD) $(_KERN_FLAGS) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -rf pkg src

install:
	$(MAKE) -C $(KDIR) M=$(PWD) modules_install

test: all
	sync
	-rmmod applespi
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
	rm -rf $(DKMS_SRC)
	mkdir -p $(DKMS_SRC)
	bash -o pipefail -c 'tar -C "$(DKMS_TREE)" --exclude=.git --exclude="*.ko" --exclude="*.o" --exclude="*.mod*" \
	    --exclude=".*.cmd" --exclude="*.tar.gz" --exclude="*.pkg.tar.zst" \
	    --exclude=Module.symvers --exclude=modules.order \
	    -cf - . | tar -C "$(DKMS_SRC)" -xf -'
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

package-pacman: all
	tar czf $(PKGNAME)-$(PKGVER).tar.gz --exclude-vcs --exclude='*.tar.gz' --exclude='.git' .
	makepkg --force -s
