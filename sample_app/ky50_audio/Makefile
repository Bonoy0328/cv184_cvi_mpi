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

SSP2 := $(SDK)/cvi_mpi/lib/libcvi_ssp2.a
build/ky50_play: ky50_play.c playback.h voice_fx.c voice_fx.h ky50_stream.h wave_reader.h build/clear_taps.h $(SSP2) Makefile
	mkdir -p build
	$(CROSS)gcc $(CFLAGS) -DARCH_CV184X -DKY50_CVI_FX -I$(SDK)/cvi_mpi/include \
	    -static -s $< voice_fx.c $(SSP2) -lm -pthread -o $@

# Standalone 16 kHz HPF comparison tool. Production DnVQE lives in voice_fx.c.
.PHONY: dnvqe
dnvqe: build/ky50_dnvqe

build/ky50_dnvqe: ky50_dnvqe.c voice_rate.h wave_reader.h $(SSP2) Makefile
	mkdir -p build
	$(CROSS)gcc $(CFLAGS) -DARCH_CV184X -I$(SDK)/cvi_mpi/include -static -s $< $(SSP2) -lm -pthread -o $@

module: ky50_ao.c ky50_ai.c ky50_stream.h ao_start.h Kbuild
	mkdir -p build/module
	cp -u $^ build/module/
	$(MAKE) -C $(SDK)/linux_5.10 O=$(KDIR) ARCH=arm CROSS_COMPILE=$(CROSS) M=$(CURDIR)/build/module modules

package: all
	mkdir -p build/runtime
	cp build/ky50_play build/module/ky50_ao.ko run.sh rst_k13.sh build/runtime/
	cp "$(WAV)" build/runtime/custom.wav
	cd build/runtime && sha256sum custom.wav ky50_ao.ko ky50_play rst_k13.sh run.sh > SHA256SUMS

test: ky50_play.c playback.h voice_fx.h ky50_stream.h wave_reader.h build/clear_taps.h test_start.c ao_start.h
	mkdir -p build
	$(CC) $(CFLAGS) $< -o build/host_play
	$(CC) $(CFLAGS) test_start.c -o build/test_start
	./build/test_start
	python3 test_wav.py "$(WAV)"

listen: test package
	python3 -B evidence/listen.py
