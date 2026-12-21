SHELL := /bin/bash

OPENWRT ?= $(HOME)/projects/openwrt
KDIR ?= $(OPENWRT)/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/linux-6.12.122
STAGING ?= $(OPENWRT)/staging_dir/target-aarch64_cortex-a53_musl
TOOLCHAIN ?= $(OPENWRT)/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.3.0_musl/bin
CROSS_COMPILE ?= $(TOOLCHAIN)/aarch64-openwrt-linux-musl-
SYMVERS ?= $(OPENWRT)/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/symvers/mac80211.symvers
ARCH ?= arm64

export STAGING_DIR := $(STAGING)

NOSTDINC_FLAGS := -nostdinc -isystem $(shell $(CROSS_COMPILE)gcc -print-file-name=include) \
	-I$(STAGING)/usr/include/mac80211-backport \
	-I$(STAGING)/usr/include/mac80211-backport/uapi \
	-I$(STAGING)/usr/include/mac80211 \
	-I$(STAGING)/usr/include/mac80211/uapi \
	-include backport/backport.h

KDIR_MAKE := $(MAKE) -C $(KDIR) \
	ARCH=$(ARCH) \
	CROSS_COMPILE=$(CROSS_COMPILE) \
	M=$(CURDIR) \
	NOSTDINC_FLAGS="$(NOSTDINC_FLAGS)" \
	KBUILD_EXTRA_SYMBOLS="$(SYMVERS)"

.PHONY: all clean

all:
	$(KDIR_MAKE) modules

clean:
	$(KDIR_MAKE) clean
