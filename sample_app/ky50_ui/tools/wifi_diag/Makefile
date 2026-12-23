# Standalone factory tool. Keep the diagnostic module out of the product image.
SDK := $(abspath ../../../../..)
CROSS := $(SDK)/host-tools/gcc/arm-gnu-toolchain-11.3.rel1-x86_64-arm-none-linux-musleabihf/bin/arm-none-linux-musleabihf-
KOUT := $(SDK)/linux_5.10/build/cv1842hp_wevb_0014a_spinand
OUT := $(abspath ../../build/wifi-diag)
KY50_WIFI_EN_K15 ?= 1
.PHONY: all
all:
	mkdir -p $(OUT)/module
	cp ky50_sdprobe.c ../../kernel/ky50_wifi_en.h $(OUT)/module/
	echo 'obj-m += ky50_sdprobe.o' >$(OUT)/module/Makefile
	echo 'CFLAGS_ky50_sdprobe.o += -DKY50_WIFI_EN_K15=$(KY50_WIFI_EN_K15)' >>$(OUT)/module/Makefile
	$(MAKE) -C $(SDK)/linux_5.10 O=$(KOUT) ARCH=arm CROSS_COMPILE=$(CROSS) M=$(OUT)/module modules
	install -m 644 $(OUT)/module/ky50_sdprobe.ko $(OUT)/
	install -m 755 probe.sh $(OUT)/

# The K15 application and standalone diagnostics share the verified vendor build.
RTL_VER := v5.15.17-27.1-3-g434ab4d57.20241119
PKG := RTL8189FS_linux_$(RTL_VER)
ARCHIVE ?= $(SDK)/../Doc/wifi/$(PKG).tar(179500)(1).gz
RTL_SRC := $(abspath $(OUT))/$(PKG)
RTL_SHA := e93e042cad4fea8fae5703f053986b35a9106dcd163a9d1edaeca20c40a8ef1c

.PHONY: vendor
vendor: all
	printf '%s  %s\n' '$(RTL_SHA)' "$(ARCHIVE)" | sha256sum -c -
	mkdir -p "$(RTL_SRC)"
	tar -xOzf "$(ARCHIVE)" "$(PKG)/driver/rtl8189FS_linux_$(RTL_VER).tar.gz" >"$(RTL_SRC).tar.gz"
	tar -xzf "$(RTL_SRC).tar.gz" --strip-components=1 -C "$(RTL_SRC)"
	$(MAKE) -C $(SDK)/linux_5.10 O=$(KOUT) ARCH=arm CROSS_COMPILE=$(CROSS) M="$(RTL_SRC)" \
		CONFIG_RTL8189FS=m CONFIG_PLATFORM_I386_PC=n CONFIG_MP_INCLUDED=n \
		KCFLAGS="-DCONFIG_LITTLE_ENDIAN -DCONFIG_IOCTL_CFG80211 -DRTW_USE_CFG80211_STA_EVENT -Wno-error=date-time" modules
	$(CROSS)strip --strip-debug -o "$(OUT)/8189fs.ko" "$(RTL_SRC)/8189fs.ko"
	$(CROSS)gcc -std=gnu11 -Wall -Wextra -Werror -O2 -static -s -I../.. \
		radio.c ../../factory_wifi.c -o "$(OUT)/radio"
	cd "$(OUT)" && sha256sum 8189fs.ko radio ky50_sdprobe.ko probe.sh >SHA256SUMS
