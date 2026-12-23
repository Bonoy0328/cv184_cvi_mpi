SDK := $(abspath ../../..)
CROSS ?= $(SDK)/host-tools/gcc/arm-gnu-toolchain-11.3.rel1-x86_64-arm-none-linux-musleabihf/bin/arm-none-linux-musleabihf-
KDIR ?= $(SDK)/linux_5.10/build/cv1842hp_wevb_0014a_spinand
WAV ?= $(SDK)/../TPU_SDK/tts_stage1_cv184x_20261217/measurements/board_20261217/reboot/additional/9/custom.wav
CFLAGS := -std=gnu11 -O2 -Wall -Wextra -Werror -Ibuild
.PHONY: all module package test listen
all: build/ky50_play module

build/clear_taps.h: design_clear.py
	mkdir -p build
	python3 $< $@

build/ky50_play: ky50_play.c ky50_stream.h build/clear_taps.h Makefile
	mkdir -p build
	$(CROSS)gcc $(CFLAGS) -static -s $< -o $@

module: ky50_ao.c ky50_ai.c ky50_stream.h Kbuild
	mkdir -p build/module
	cp -u $^ build/module/
	$(MAKE) -C $(SDK)/linux_5.10 O=$(KDIR) ARCH=arm CROSS_COMPILE=$(CROSS) M=$(CURDIR)/build/module modules

package: all
	mkdir -p build/runtime
	cp build/ky50_play build/module/ky50_ao.ko run.sh rst_k13.sh build/runtime/
	cp "$(WAV)" build/runtime/custom.wav
	cd build/runtime && sha256sum custom.wav ky50_ao.ko ky50_play rst_k13.sh run.sh > SHA256SUMS

test: ky50_play.c ky50_stream.h build/clear_taps.h
	mkdir -p build
	$(CC) $(CFLAGS) $< -o build/host_play
	python3 test_wav.py "$(WAV)"

listen: test package
	python3 -B evidence/listen.py
