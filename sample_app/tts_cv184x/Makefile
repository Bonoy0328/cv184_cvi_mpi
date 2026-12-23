SDK := $(abspath ../../..)
ASSETS ?= $(abspath $(SDK)/../TPU_SDK/tts_eval_cv184x_20261217)
CROSS ?= $(SDK)/host-tools/gcc/arm-gnu-toolchain-11.3.rel1-x86_64-arm-none-linux-musleabihf/bin/arm-none-linux-musleabihf-
LIB := $(SDK)/install/soc_cv1842hp_wevb_0014a_spinand/rootfs/system/lib
INC := -isystem $(SDK)/libsophon/tpu-runtime/include -isystem $(SDK)/libsophon/bmlib/include
FLAGS := -O2 -std=c++17 -Wall -Wextra -Werror -ffunction-sections -fdata-sections
LINK := -lbmrt -lbmlib -latomic -pthread -ldl -lm
PKG := build/runtime
.PHONY: all runtime host
all: runtime

build/tts_demo: tts_demo.cpp tts_engine.hpp Makefile
	mkdir -p build
	$(CROSS)g++ $(FLAGS) $(INC) -mcpu=cortex-a53 -mfpu=neon-vfpv4 $< \
		-static-libstdc++ -static-libgcc -L$(LIB) -Wl,-rpath-link,$(LIB) \
		-Wl,-rpath,/system/lib -Wl,--gc-sections $(LINK) -s -o $@

runtime: build/tts_demo
	python3 pack.py "$(ASSETS)" $(PKG) $<
	cp bench.sh $(PKG)
	cd $(PKG) && sha256sum bench.sh >> SHA256SUMS

host: tts_demo.cpp tts_engine.hpp
	test -f "$(CMODEL)/libcmodel.so"
	mkdir -p build
	g++ $(FLAGS) $(INC) $< -L$(CMODEL) -Wl,-rpath-link,$(CMODEL) -Wl,--disable-new-dtags,-rpath,$(CMODEL) $(LINK) -o build/tts_host
