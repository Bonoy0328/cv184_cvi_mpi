# Diagnostic tool for NFS testing and standalone SPI-NAND firmware.
SDK := $(abspath ../../../../..)
MPI := $(SDK)/cvi_mpi
CROSS := $(SDK)/host-tools/gcc/arm-gnu-toolchain-11.3.rel1-x86_64-arm-none-linux-musleabihf/bin/arm-none-linux-musleabihf-
KOUT := $(SDK)/linux_5.10/build/cv1842hp_wevb_0014a_spinand
OUT := $(abspath ../../build/tp-diag)
PKG := $(OUT)/package
CFLAGS := -std=gnu11 -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections
INCLUDES := -I$(OUT) -I$(MPI)/include -I$(SDK)/osal/include -I$(KOUT)/arm/usr/include
LIBS := -static -Wl,--gc-sections -L$(MPI)/lib -Wl,--start-group -lvo -lmipi_tx -lsys -Wl,--end-group -lpthread -lm
.PHONY: all module firmware-install
all: $(PKG)/ky50_tp_diag module
	install -m 755 run.sh $(PKG)/
	install -m 644 ../../FONT-LICENSE.txt $(PKG)/
	cd $(PKG) && sha256sum ky50_tp_diag ky50_touch.ko run.sh FONT-LICENSE.txt > SHA256SUMS

$(PKG):
	mkdir -p $@

$(OUT)/glyphs.h: make_glyphs.py page.c | $(PKG)
	python3 $< > $@.tmp
	mv $@.tmp $@

$(PKG)/ky50_tp_diag: main.c controller.c page.c diag.h $(OUT)/glyphs.h Makefile \
                     ../../../ky50_sensor/display.c ../../../ky50_lcd/sample_ky50_lcd.c \
                     $(wildcard ../../../ky50_lcd/*.h) | $(PKG)
	$(CROSS)gcc -DARCH_CV184X $(CFLAGS) $(INCLUDES) main.c controller.c page.c $(LIBS) -o $@
	$(CROSS)strip $@

module: | $(PKG)
	mkdir -p $(OUT)/module
	cp ../../kernel/ky50_touch.c ../../kernel/ky50_i2c1.c $(OUT)/module/
	printf '%s\n' 'obj-m := ky50_touch.o ky50_i2c1.o' 'CFLAGS_ky50_touch.o := -DKY50_TOUCH_DIAGNOSTICS' > $(OUT)/module/Makefile
	$(MAKE) -C $(SDK)/linux_5.10 O=$(KOUT) ARCH=arm CROSS_COMPILE=$(CROSS) M=$(OUT)/module modules
	install -m 644 $(OUT)/module/ky50_touch.ko $(PKG)/

firmware-install: $(PKG)/ky50_tp_diag module
	test -n "$(ROOTFS_DIR)" && test -d "$(ROOTFS_DIR)/etc/init.d"
	test ! -e "$(ROOTFS_DIR)/etc/init.d/S99zz_ky50_ui"
	install -d "$(ROOTFS_DIR)/system/ky50-tp-diag"
	install -m 755 $(PKG)/ky50_tp_diag "$(ROOTFS_DIR)/system/ky50-tp-diag/"
	install -m 644 $(OUT)/module/ky50_touch.ko $(OUT)/module/ky50_i2c1.ko ../../FONT-LICENSE.txt "$(ROOTFS_DIR)/system/ky50-tp-diag/"
	install -m 755 firmware-init.sh "$(ROOTFS_DIR)/etc/init.d/S99zz_ky50_tp_diag"
