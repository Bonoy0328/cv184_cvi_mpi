SHELL := /bin/bash
.DEFAULT_GOAL := all
SDK := $(abspath ../../..)
TOOL := $(SDK)/host-tools/gcc/arm-gnu-toolchain-11.3.rel1-x86_64-arm-none-linux-musleabihf/bin/arm-none-linux-musleabihf-
# UI generation: 1 = original, 2 = Qingyu V2-01.
KY50_UI_VERSION ?= 2
ifneq ($(words $(KY50_UI_VERSION)),1)
$(error KY50_UI_VERSION must be 1 or 2)
endif
ifeq ($(filter 1 2,$(KY50_UI_VERSION)),)
$(error KY50_UI_VERSION must be 1 or 2)
endif
# Product feature switches. Set each to 0 (off) or 1 (on).
KY50_ENABLE_FINGERPRINT ?= 0
KY50_ENABLE_FACE ?= 0
KY50_ENABLE_PALM ?= 0
# Temporary palm angle overlay. Never enables an algorithm or adds model files.
KY50_SHOW_PALM_ANGLES ?= 0
# Match U-Boot CONFIG_KY50_LCD_RST_K13. Only set on the rewired board.
KY50_LCD_RST_K13 ?= 0
# KY50 with U15 WL_REG_ON wired to K15. Set to 0 for the L14 revision.
KY50_WIFI_EN_K15 ?= 1
export KY50_WIFI_EN_K15
# Dedicated CviPQTool build. Keep device licensing independent of inference.
KY50_ISP_TUNING ?= 0
BIOMETRIC_SWITCHES := KY50_ENABLE_FINGERPRINT KY50_ENABLE_FACE KY50_ENABLE_PALM
FEATURE_SWITCHES := $(BIOMETRIC_SWITCHES) KY50_SHOW_PALM_ANGLES KY50_LCD_RST_K13 KY50_ISP_TUNING KY50_WIFI_EN_K15
$(foreach f,$(FEATURE_SWITCHES),$(if $(or $(filter-out 0 1,$($(f))),$(filter-out 1,$(words $($(f))))),$(error $(f) must be 0 or 1)))
ENABLED := $(filter 1,$(foreach f,$(BIOMETRIC_SWITCHES),$($(f))))
LICENSE_ENABLED := $(strip $(ENABLED) $(filter 1,$(KY50_ISP_TUNING)))
TARGET ?= board
ifeq ($(TARGET),host)
CC := gcc
LINK := $(CC)
BIN := ui_preview
APP := ui.c status.c fonts.c settings.c preview.c user_ui.c ime.c access.c access_store.c
LIBS := -lm -lpthread -l:libsodium.so.23
else
CC := $(TOOL)gcc
CXX := $(TOOL)g++
LINK := $(CXX)
ARCH_FLAGS := -mcpu=cortex-a53 -mfpu=neon-vfpv4
BIN := ky50_ui
SNS := $(SDK)/build/media/SensorSupportList
SNS_SRC := $(SNS)/gcore_gc2083/gc2083_cmos.c $(SNS)/gcore_gc2083/gc2083_sensor_ctl.c $(SNS)/sensor_i2c/sensor_i2c.c
APP := ui.c status.c fonts.c input.c main.c palm_queue.c camera_port.c display_port.c scale.c pixels.c settings.c factory.c factory_io.c factory_wifi.c factory_rtc.c card_reader.c rtsp_stream.c gc0328.c hand_overlay.c user_ui.c ime.c access.c access_store.c
PVA_SOURCE := $(SDK)/libpva_face
TTS_SOURCE := $(SDK)/cvi_mpi/sample_app/tts_cv184x
TTS_ASSETS ?= $(abspath $(SDK)/../TPU_SDK/tts_stage1_cv184x_20261217/runtime)
BM_LIB := $(SDK)/install/soc_cv1842hp_wevb_0014a_spinand/rootfs/system/lib
ifneq ($(LICENSE_ENABLED),)
APP += device_license.c
CPP_APP := device_license_check.cpp
PVA_LIBS := pva/lib/libdeviceCerf.a pva/lib/libsodium.a
PVA_LINK := -ldeviceCerf -lsodium
endif
ifneq ($(ENABLED),)
CPP_APP += handpose_bridge.cpp
PVA_LIBS += pva/lib/libpva.a
CPPFLAGS += -Ipva/include -I$(PVA_SOURCE)/third_party/nlohmann
PVA_LINK += -lpva
CPPFLAGS += -I$(PVA_SOURCE)/src/api -I$(PVA_SOURCE)/src/core
endif
ifneq ($(strip $(ENABLED) $(filter 1,$(KY50_LCD_RST_K13))),)
PVA_RUNTIME := -L$(BM_LIB) -lbmrt -lbmlib -lstdc++fs -Wl,-rpath,/system/lib -Wl,-rpath-link,$(BM_LIB)
endif
ifeq ($(KY50_LCD_RST_K13),1)
CPP_APP += tts_task.cpp
APP += factory_mic.c mic_anr.c intercom.c call_audio.c call_video.c call_media.c
SSP_LIB := $(SDK)/cvi_mpi/lib/libcvi_ssp.a
# The public wrapper is shared by the SDK examples. Use the Linux MPI
# cvi_comm_aio.h for the configuration, never the RTOS version.
SSP_INC := $(SDK)/rt-thread/components/cvi_comps/cvi_mpi/include
build/board/mic_anr.o build/board/call_audio.o: CPPFLAGS += -idirafter $(SSP_INC)
PVA_LINK += $(SSP_LIB)
TTS_LIBS := -Lbuild/flite/build/arm-linux-musleabihf/lib -lflite_cmu_us_kal16 -lflite_usenglish -lflite_cmulex -lflite -Wl,--wrap=bmrt_launch_data
PVA_LINK += $(TTS_LIBS)
endif
CPPFLAGS += -I$(SDK)/cvi_mpi/include -I$(SDK)/cvi_mpi/include/isp -I$(SNS)/sensor_i2c
CPPFLAGS += -I$(SDK)/osal/include
CPPFLAGS += -I$(SDK)/cvi_mpi/self_test/audio_ut/audio_pcm -I$(SDK)/linux_5.10/sound/soc/cvitek
RTSP_DIR := $(SDK)/ipcamera/components/comps_install/arm-none-linux-musleabihf
RTSP_LIBS := $(RTSP_DIR)/rtsp/lib/libcomp_rtsp.a $(RTSP_DIR)/ringbuffer/lib/libcomp_ringbuffer.a $(RTSP_DIR)/osal/lib/libcomp_osal.a
CPPFLAGS += -I$(RTSP_DIR)/rtsp/include
CPPFLAGS += -DARCH_CV184X
CPPFLAGS += -I$(SDK)/linux_5.10/build/cv1842hp_wevb_0014a_spinand/arm/usr/include
LIBS := -static-libstdc++ -static-libgcc -Wl,-Bstatic -L$(SDK)/cvi_mpi/lib -Lpva/lib -Wl,--start-group -lvi -lmipi -lmipi_tx -lsys -lisp -lcvi_bin -lawb -lae -laf -lisp_algo -lvpss -lvo -lgdc $(PVA_LINK) -lsodium -lvenc $(RTSP_LIBS) -Wl,--end-group -Wl,-Bdynamic \
    $(PVA_RUNTIME) -lpthread -lm -latomic -ldl
endif
APP += design_assets.c ui_theme.c ir_exposure.c app_config.c biometric_worker.c relay_control.c face_ir_calibration.c eth_ui.c eth_config.c
ifeq ($(TARGET),board)
APP += eth_client.c wlan_client.c factory_time.c rtc_clock.c factory_ports.c factory_usb.c
endif
ifeq ($(KY50_UI_VERSION),2)
APP := $(filter-out fonts.c,$(APP))
APP += ui_v2/screens.c ui_v2/light.c ui_v2/history.c ui_v2/fonts.c ui_v2/qingyu/gate.c
build/$(TARGET)/ui_v2/fonts.o: ui_v2/extra_fonts.bin
build/$(TARGET)/ui_v2/qingyu/gate.o: CPPFLAGS += -DKY50_QY_PRODUCT=1
build/$(TARGET)/ui_v2/qingyu/gate.o: ui_v2/qingyu/assets.bin
else
APP += factory_font.c
endif
APP += wlan_ui.c ports_ui.c upgrade_ui.c sip_config.c sip_ui.c display_light.c
build/$(TARGET)/access.o: CPPFLAGS += -I$(SDK)/libpva_face/build/cv184x-deps/install/include
CPPFLAGS += -I. -Ivendor/lvgl -Ivendor/lvgl/include -DLV_CONF_INCLUDE_SIMPLE -Ivendor/sqlite -Ipva/include
CFLAGS := -std=gnu11 -O2 -g -ffunction-sections -fdata-sections -Wall -Wextra $(ARCH_FLAGS)
LV_SRC := $(sort $(shell rg --files vendor/lvgl/src -g '*.c'))
OBJ := $(addprefix build/$(TARGET)/,$(APP:.c=.o) $(CPP_APP:.cpp=.o) $(LV_SRC:.c=.o)) build/$(TARGET)/vendor/sqlite/sqlite3.o
SNS_OBJ := $(addprefix build/$(TARGET)/sensor/,$(notdir $(SNS_SRC:.c=.o)))
.PHONY: all host test kernel clean
all: $(BIN)
build/board/mic_anr.o build/board/call_audio.o: ../ky50_audio/voice_rate.h
ifeq ($(TARGET),board)
all: build/ky50_eth build/ky50_wlan
OPENSSL_DIR := $(SDK)/ipcamera/prebuilt/openssl
WLAN_SDK := $(SDK)/ramdisk/rootfs/public/wifi/musl_arm/usr
build/ky50_wlan: wlan_agent.c wlan.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Werror -s -I$(OPENSSL_DIR)/include $< -L$(OPENSSL_DIR)/musl_arm32_lib -lcrypto -o $@
build/ky50_eth: eth_apply.c eth_config.c eth_config.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Werror -static -s eth_apply.c eth_config.c -o $@
endif
ifeq ($(TARGET)-$(KY50_ISP_TUNING),board-1)
all: build/ky50_isp_ctrl
build/ky50_isp_ctrl: isp_ctrl.c Makefile $(SDK)/cvi_mpi/lib/libcvi_ispd2.a $(SDK)/cvi_mpi/lib/libisp_ipc_client.a
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Werror -static -s $< -L$(SDK)/cvi_mpi/lib -Wl,--start-group \
	    -lcvi_ispd2 -lisp_ipc_client -lsys -lvo -lvpss -lvi -lcvi_bin -lpthread -lm -Wl,--end-group -o $@
endif
# Only the feature-aware objects need recompiling when the selection changes.
FEATURE_HEADER := build/$(TARGET)/ky50_features.h
build/$(TARGET)/design_assets.o: assets/design/ky50.bin
FEATURE_OBJECTS := ui_v2/screens ui_v2/light ui_v2/history ui_theme upgrade_ui ports_ui wlan_ui eth_ui sip_ui main ui user_ui preview handpose_bridge display_port factory
$(addprefix build/$(TARGET)/,$(addsuffix .o,$(FEATURE_OBJECTS))): $(FEATURE_HEADER)
CPPFLAGS += -Ibuild/$(TARGET)
.PHONY: force-features
$(FEATURE_HEADER): force-features
	@mkdir -p $(@D)
	@{ echo '#define KY50_UI_VERSION $(KY50_UI_VERSION)'; $(foreach f,$(FEATURE_SWITCHES),echo '#define $(f) $($(f))';) \
	   echo '#define KY50_BIOMETRICS (KY50_ENABLE_PALM || KY50_ENABLE_FACE || KY50_ENABLE_FINGERPRINT)'; \
	   echo '#define KY50_DEVICE_LICENSE (KY50_BIOMETRICS || KY50_ISP_TUNING)'; } > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

$(BIN): $(OBJ) $(SNS_OBJ) $(PVA_LIBS) $(RTSP_LIBS) $(SSP_LIB)
	$(LINK) -Wl,--gc-sections $(OBJ) $(SNS_OBJ) $(LIBS) -o $@
build/$(TARGET)/%.o: %.c lv_conf.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@
build/flite/ready: $(TTS_SOURCE)/vendor/flite-2.2-kal16.tar.xz $(TTS_SOURCE)/build_flite.sh
	cd $(TTS_SOURCE) && sh build_flite.sh "$(CURDIR)/build/flite" "$(TOOL)"
build/board/tts_task.o: tts_task.cpp Makefile build/flite/ready
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) -std=c++17 -O2 -g -ffunction-sections -fdata-sections -Wall -Wextra -Werror $(ARCH_FLAGS) \
	    -isystem build/flite/include -isystem $(SDK)/libsophon/tpu-runtime/include -isystem $(SDK)/libsophon/bmlib/include \
	    -MMD -MP -c $< -o $@
.PHONY: tts-test
tts-test:
	mkdir -p build/tests
	g++ -std=c++17 -O2 -Wall -Wextra -Werror tools/tts_text_test.cpp -o build/tests/tts_text_test
	build/tests/tts_text_test $(TTS_SOURCE)/mandarin.tsv $(TTS_ASSETS)/phone_id_map.txt
	mkdir -p build/tests/greeting
	echo '#define KY50_LCD_RST_K13 1' > build/tests/greeting/ky50_features.h
	gcc -Ibuild/tests/greeting -I. -Ipva/include -Ivendor/sqlite -std=gnu11 -O2 -Wall -Wextra -Werror \
	    -ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,--wrap=posix_spawn,--wrap=waitpid,--wrap=kill \
	    tools/greeting_test.c factory.c access_store.c -o build/tests/greeting/test
	build/tests/greeting/test
ifeq ($(KY50_LCD_RST_K13),1)
runtime: build/ky50_zh
build/ky50_zh: tts_mandarin.cpp tts_channel.hpp $(TTS_SOURCE)/tts_engine.hpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) -std=c++17 -O2 -Wall -Wextra -Werror $(ARCH_FLAGS) -static-libstdc++ -static-libgcc \
	    -isystem $(SDK)/libsophon/tpu-runtime/include -isystem $(SDK)/libsophon/bmlib/include \
	    $< -Wl,--wrap=bmrt_launch_data -s $(PVA_RUNTIME) -latomic -lpthread -lm -o $@
build/tts_check: tools/tts_check.cpp build/board/tts_task.o
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -static-libstdc++ -static-libgcc $^ \
	    -Wl,--start-group $(TTS_LIBS) -Wl,--end-group -s $(PVA_RUNTIME) -latomic -lpthread -lm -o $@
endif
build/$(TARGET)/%.o: %.cpp Makefile
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) -std=c++11 -O2 -g -ffunction-sections -fdata-sections -Wall -Wextra -Werror $(ARCH_FLAGS) -MMD -MP -c $< -o $@
$(addprefix build/$(TARGET)/,$(APP:.c=.o)): CFLAGS += -Werror
build/$(TARGET)/vendor/sqlite/sqlite3.o: CPPFLAGS += -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DQS=0 -DSQLITE_DEFAULT_MEMSTATUS=0
build/board/pixels.o: CFLAGS += -mcpu=cortex-a53 -mfpu=neon-vfpv4
define sensor_rule
build/$(TARGET)/sensor/$(notdir $(1:.c=.o)): $(1) Makefile
	@mkdir -p $$(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $$< -o $$@
endef
$(foreach src,$(SNS_SRC),$(eval $(call sensor_rule,$(src))))
host:
	$(MAKE) TARGET=host
test: host people-test overlay-test access-test exposure-test queue-test biometric-test async-test store-wal-test relay-test fingerprint-test factory-test license-test scanout-test
	mkdir -p build/previews
	./ui_preview build/previews
.PHONY: scanout-test
scanout-test: tools/scanout_test.c scanout.h pixels.c pixels.h
	mkdir -p build/tests
	gcc -I. -std=gnu11 -Wall -Wextra -Werror -O2 tools/scanout_test.c pixels.c -o build/tests/scanout_test
	./build/tests/scanout_test
.PHONY: license-test
license-test:
	mkdir -p build/tests
	gcc -std=gnu11 -Wall -Wextra -Werror -O2 -I. -Ipva/include tools/device_license_test.c device_license.c \
	    -Wl,--wrap=socket,--wrap=ioctl,--wrap=access -o build/tests/device_license
	./build/tests/device_license
overlay-test: tools/hand_overlay_test.c hand_overlay.c hand_overlay.h
	mkdir -p build/tests
	gcc -I. -Ipva/include -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/hand_overlay_test.c hand_overlay.c -lm -o build/tests/hand_overlay_test
	./build/tests/hand_overlay_test
access-test:
	$(MAKE) TARGET=host build/host/vendor/sqlite/sqlite3.o
	mkdir -p build/tests
	gcc -I. -Ivendor/sqlite -Ipva/include -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/access_test.c access.c access_store.c -I$(SDK)/libpva_face/build/cv184x-deps/install/include -l:libsodium.so.23 biometric_worker.c ir_exposure.c app_config.c face_ir_calibration.c ime.c build/host/vendor/sqlite/sqlite3.o -lm -lpthread -o build/tests/access_test
	./build/tests/access_test
exposure-test:
	mkdir -p build/tests
	gcc -I. -Ipva/include -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/ir_exposure_test.c ir_exposure.c -o build/tests/ir_exposure_test
	./build/tests/ir_exposure_test
pva-sync:
	mkdir -p pva/include pva/lib pva/models pva/licenses
	cp $(PVA_SOURCE)/build/cv184x-delivery/include/*.h pva/include/
	cp $(PVA_SOURCE)/build/cv184x-delivery/lib/*.a pva/lib/
	cp $(PVA_SOURCE)/build/cv184x-delivery/models/pva.model $(PVA_SOURCE)/build/cv184x-delivery/models/manifest.json $(PVA_SOURCE)/build/cv184x-delivery/models/pva_face.model $(PVA_SOURCE)/build/cv184x-delivery/models/face* $(PVA_SOURCE)/build/cv184x-delivery/models/pva_fingerprint.model* $(PVA_SOURCE)/build/cv184x-delivery/models/fingerprint* pva/models/
	cp $(PVA_SOURCE)/build/cv184x-delivery/licenses/* pva/licenses/
	cd pva && sha256sum include/*.h lib/*.a models/* pvaConf.json licenses/* > SHA256SUMS
KBUILD := -C $(SDK)/linux_5.10 O=$(SDK)/linux_5.10/build/cv1842hp_wevb_0014a_spinand ARCH=arm CROSS_COMPILE=$(TOOL)
kernel:
	$(MAKE) $(KBUILD) M=$(CURDIR)/kernel modules
# Keep Realtek build products outside the SDK driver source directory.
RTL_SRC := $(SDK)/osdrv/extdrv/wireless/realtek/rtl8189fs
RTL_DIR := $(CURDIR)/build/rtl8189fs
.PHONY: wifi factory-test wlan-test
wlan-test:
	mkdir -p build/tests
	@set -eu; p=$$(mktemp -d); trap 'rmdir "$$p"' EXIT; \
	gcc -std=gnu11 -O2 -Wall -Wextra -Werror -DWLAN_DIR="\"$$p/config\"" tools/wlan_test.c -o build/tests/wlan_test -lcrypto; \
	build/tests/wlan_test
	$(TOOL)gcc -std=gnu11 -O2 -Wall -Wextra -Werror -I. -s wlan_client.c tools/wlan_scan.c -o build/tests/wlan_scan
wifi:
ifeq ($(KY50_WIFI_EN_K15),1)
	$(MAKE) -C tools/wifi_diag vendor KY50_WIFI_EN_K15=1
WLAN_MODULE := build/wifi-diag/8189fs.ko
else
	mkdir -p $(RTL_DIR)
	cp -a $(RTL_SRC)/. $(RTL_DIR)/
	$(MAKE) $(KBUILD) M=$(RTL_DIR) CONFIG_RTL8189FS=m CONFIG_PLATFORM_I386_PC=n KCFLAGS="-DCONFIG_LITTLE_ENDIAN -DCONFIG_IOCTL_CFG80211 -DRTW_USE_CFG80211_STA_EVENT -Wno-error=date-time" modules
WLAN_MODULE := $(RTL_DIR)/8189fs.ko
endif
factory-test:
	$(MAKE) mic-test
	mkdir -p build/tests
	gcc -std=gnu11 -Wall -Wextra -Werror -I. -Ipva/include tools/factory_ports_test.c -pthread -lutil -o build/tests/factory_ports
	./build/tests/factory_ports
	gcc -std=gnu11 -Wall -Wextra -Werror tools/factory_rtc_test.c factory_rtc.c factory_time.c -o build/tests/factory_rtc
	gcc -std=gnu11 -Wall -Wextra -Werror tools/factory_wg_test.c -o build/tests/factory_wg
	./build/tests/factory_rtc
	gcc -std=gnu11 -Wall -Wextra -Werror tools/factory_time_test.c factory_time.c -Wl,--wrap=posix_spawn,--wrap=clock_gettime,--wrap=clock_settime,--wrap=adjtimex -o build/tests/factory_time
	./build/tests/factory_time
	gcc -std=gnu11 -Wall -Wextra -Werror -I. -Ipva/include tools/rtc_clock_test.c factory_rtc.c -Wl,--wrap=factory_rtc_read,--wrap=factory_rtc_calibrate -pthread -o build/tests/rtc_clock
	./build/tests/rtc_clock
	./build/tests/factory_wg
	gcc -std=gnu11 -Wall -Wextra -Werror tools/factory_wifi_test.c -o build/tests/factory_wifi
	./build/tests/factory_wifi
	gcc -std=gnu11 -Wall -Wextra -Werror -I. -Ipva/include -Ivendor/sqlite tools/factory_io_test.c factory_io.c factory_rtc.c factory_time.c rtc_clock.c status.c -Wl,--wrap=open,--wrap=close,--wrap=read,--wrap=write,--wrap=mkdir,--wrap=rmdir,--wrap=access,--wrap=ioctl -pthread -o build/tests/factory_io
	./build/tests/factory_io
pixel_check: tools/pixel_check.c pixels.c pixels.h
	$(TOOL)gcc -I. -O2 -Wall -Wextra -Werror -mcpu=cortex-a53 -mfpu=neon-vfpv4 -static tools/pixel_check.c pixels.c -o $@
access_inspect: tools/access_inspect.c build/board/vendor/sqlite/sqlite3.o
	$(TOOL)gcc -Ivendor/sqlite -O2 -Wall -Wextra -Werror -static $^ -lm -lpthread -o $@
dvp_probe: tools/dvp_probe.c gc0328.c gc0328.h gc0328_regs.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -Werror tools/dvp_probe.c gc0328.c -static -L$(SDK)/cvi_mpi/lib -Wl,--start-group -lvi -lmipi -lsys -Wl,--end-group -lpthread -lm -o $@
camera_restart_check dvp_pipeline_check: %: tools/%.c gc0328.c camera_port.c scale.c pixels.c hand_overlay.c $(SNS_OBJ) gc0328.h gc0328_regs.h media.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -Werror $(filter %.c %.o,$^) -static -L$(SDK)/cvi_mpi/lib -Wl,--start-group -lvi -lmipi -lsys -lisp -lcvi_bin -lisp_algo -lae -lawb -laf -lvpss -lvo -lgdc -lmipi_tx -Wl,--end-group -lpthread -lm -latomic -o $@
# Minimal payload shared by the board image and the standalone deployment.
.PHONY: mic-test
mic-test:
	mkdir -p build/tests
	gcc -std=gnu11 -Wall -Wextra -Werror -I. -Ipva/include -I../../include -DARCH_CV184X \
	    -idirafter $(SDK)/rt-thread/components/cvi_comps/cvi_mpi/include tools/factory_mic_test.c mic_anr.c -o build/tests/factory_mic
	./build/tests/factory_mic

RUNTIME := build/runtime
.PHONY: runtime firmware-install
runtime: all kernel wifi
	mkdir -p $(RUNTIME)/assets/ime $(RUNTIME)/licenses
	$(TOOL)strip -o $(RUNTIME)/ky50_ui ky50_ui
	$(RM) $(RUNTIME)/ky50_isp_ctrl
ifeq ($(KY50_ISP_TUNING),1)
	install -m 755 build/ky50_isp_ctrl $(RUNTIME)/
endif
	install -m 755 run.sh stop.sh build/ky50_eth $(RUNTIME)/
	install -m 644 kernel/ky50_{i2c1,touch,relay,lights,cards,io,uart,wifi}.ko $(RUNTIME)/
	$(TOOL)strip --strip-debug -o $(RUNTIME)/8189fs.ko $(WLAN_MODULE)
	install -d $(RUNTIME)/wifi
	install -m 755 build/ky50_wlan $(WLAN_SDK)/sbin/wpa_supplicant $(RUNTIME)/wifi/
	install -m 755 wifi_lease.sh $(RUNTIME)/wifi/lease.sh
	install -m 644 $(WLAN_SDK)/lib/libnl-{,genl-}3.so.200 $(RUNTIME)/wifi/
	install -m 644 $(SDK)/osdrv/extdrv/wireless/icommsemi/sv6115/tools/hostap_v2.10/README $(RUNTIME)/licenses/wpa_supplicant-BSD.txt
	install -m 644 assets/ime/pinyin.tsv $(RUNTIME)/assets/ime/
	rm -rf $(RUNTIME)/spk $(RUNTIME)/tts
	$(RM) $(RUNTIME)/licenses/{Flite-2.2-COPYING,pypinyin-0.53.0-LICENSE}.txt
ifeq ($(KY50_LCD_RST_K13),1)
	$(MAKE) -C ../ky50_audio all
	install -d $(RUNTIME)/spk
	install -m 755 ../ky50_audio/build/ky50_play $(RUNTIME)/spk/
	install -m 644 ../ky50_audio/build/module/ky50_{ao,ai}.ko assets/spk/long.wav \
	    $(addprefix assets/spk/,$(shell cut -d '"' -f2 assets/spk/tracks.def)) $(RUNTIME)/spk/
	install -d $(RUNTIME)/tts
	install -m 755 build/ky50_zh $(RUNTIME)/tts/
	install -m 644 $(TTS_ASSETS)/{enc,dec,voc4}_BF16.bmodel $(TTS_ASSETS)/{tables.f32,phone_id_map.txt} $(TTS_SOURCE)/mandarin.tsv $(RUNTIME)/tts/
	cd $(RUNTIME)/tts && sha256sum -c $(TTS_SOURCE)/models.sha256
	install -m 644 $(TTS_SOURCE)/vendor/*.txt $(RUNTIME)/licenses/
endif
	$(RM) $(RUNTIME)/ky50_amp.ko $(RUNTIME)/assets/recognition_success.s16le
	install -m 644 vendor/lvgl/LICENCE.txt $(RUNTIME)/licenses/LVGL-MIT.txt
	install -m 644 FONT-LICENSE.txt licenses/*.txt $(RUNTIME)/licenses/
	rm -rf $(RUNTIME)/pva $(RUNTIME)/assets/face_ir_calibration.conf
	$(RM) $(RUNTIME)/device_authorize
ifneq ($(LICENSE_ENABLED),)
	install -m 755 $(PVA_SOURCE)/build/cv184x-delivery/bin/device_authorize $(RUNTIME)/
	install -m 644 pva/licenses/* $(RUNTIME)/licenses/
endif
ifneq ($(ENABLED),)
	mkdir -p $(RUNTIME)/pva
	python3 tools/package_pva.py $(RUNTIME)/pva $(KY50_ENABLE_PALM) $(KY50_ENABLE_FACE) $(KY50_ENABLE_FINGERPRINT)
endif
ifeq ($(KY50_ENABLE_FACE),1)
	install -m 644 assets/face_ir_calibration.conf $(RUNTIME)/assets/
endif
# The stock prebuilt VI still resets the drained dual-CSI path at every
# close. Install the matching driver in the normal MPP boot location.
VI_DIR := $(SDK)/osdrv/interdrv/vi
.PHONY: ky50-vi
ky50-vi:
	cd $(VI_DIR) && $(MAKE) ARCH=arm CHIP_ARCH_L=cv184x CROSS_COMPILE=$(TOOL) \
		KERNEL_DIR=$(SDK)/linux_5.10/build/cv1842hp_wevb_0014a_spinand

firmware-install: runtime ky50-vi
	test -n "$(ROOTFS_DIR)" && test -d "$(ROOTFS_DIR)/etc/init.d"
	install -D -m 644 $(VI_DIR)/cv184x_vi.ko "$(ROOTFS_DIR)/system/ko/cv184x_vi.ko"
	mkdir -p "$(ROOTFS_DIR)/system/ky50-ui"
	rm -rf "$(ROOTFS_DIR)/system/ky50-ui/pva" "$(ROOTFS_DIR)/system/ky50-ui/assets/face_ir_calibration.conf" "$(ROOTFS_DIR)/system/ky50-ui/spk" "$(ROOTFS_DIR)/system/ky50-ui/tts"
	$(RM) "$(ROOTFS_DIR)/system/ky50-ui/device_authorize" "$(ROOTFS_DIR)/system/ky50-ui/ky50_isp_ctrl"
	$(RM) "$(ROOTFS_DIR)/system/ky50-ui/ky50_amp.ko" "$(ROOTFS_DIR)/system/ky50-ui/assets/recognition_success.s16le"
	cp -a $(RUNTIME)/. "$(ROOTFS_DIR)/system/ky50-ui/"
	python3 tools/install_eth.py "$(ROOTFS_DIR)/etc/init.d/S20network"
ifeq ($(KY50_EARLY_DISPLAY),1)
	if test -f "$(ROOTFS_DIR)/etc/init.d/S99user"; then mv "$(ROOTFS_DIR)/etc/init.d/S99user" "$(ROOTFS_DIR)/etc/init.d/S21user"; fi
	test -x "$(ROOTFS_DIR)/etc/init.d/S21user"
	$(RM) "$(ROOTFS_DIR)/etc/init.d/S99zz_ky50_ui"
	install -m 755 firmware-init.sh "$(ROOTFS_DIR)/etc/init.d/S22ky50_ui"
else
	if test -f "$(ROOTFS_DIR)/etc/init.d/S21user"; then mv "$(ROOTFS_DIR)/etc/init.d/S21user" "$(ROOTFS_DIR)/etc/init.d/S99user"; fi
	$(RM) "$(ROOTFS_DIR)/etc/init.d/S22ky50_ui"
	install -m 755 firmware-init.sh "$(ROOTFS_DIR)/etc/init.d/S99zz_ky50_ui"
endif
.PHONY: package overlay-test pva-sync
package: runtime pixel_check access_inspect
	mkdir -p build/deploy/licenses build/deploy/evidence/pva build/deploy/evidence/access build/deploy/evidence/performance build/deploy/evidence/lights build/deploy/tools
	rm -rf build/deploy/pva build/deploy/assets/face_ir_calibration.conf build/deploy/device_authorize build/deploy/spk build/deploy/tts
	$(RM) build/deploy/ky50_isp_ctrl build/deploy/ky50_amp.ko build/deploy/assets/recognition_success.s16le
	cp -a $(RUNTIME)/. build/deploy/
	cp kernel/ky50_i2c1.ko kernel/ky50_touch.ko kernel/ky50_relay.ko kernel/ky50_lights.ko run.sh stop.sh boot.sh install-local.sh pixel_check tools/soak.sh build/deploy/
	cp README.md DEVELOPMENT.md THIRD_PARTY.md USER_DATABASE.md access_inspect build/deploy/
	cp tools/make_pinyin.py tools/access_inspect.c build/deploy/tools/
	cp tools/check_rtsp.py tools/rtsp_check.c build/deploy/tools/
	mkdir -p build/deploy/evidence/rtsp
	cp evidence/rtsp/* build/deploy/evidence/rtsp/
	cp evidence/pva/VALIDATION.md build/deploy/evidence/pva/
	cp evidence/access/VALIDATION.md build/deploy/evidence/access/
	cp evidence/performance/VALIDATION.md evidence/performance/summary.json build/deploy/evidence/performance/
	cp -r evidence/lights/. build/deploy/evidence/lights/
	mkdir -p build/deploy/evidence/fingerprint
	cp -r evidence/fingerprint/. build/deploy/evidence/fingerprint/
	mkdir -p build/deploy/evidence/async-recognition
	cp evidence/async-recognition/* build/deploy/evidence/async-recognition/
	mkdir -p build/deploy/evidence/success-relay
	cp evidence/success-relay/* build/deploy/evidence/success-relay/
	mkdir -p build/deploy/evidence/palm-ae
	cp evidence/palm-ae/* build/deploy/evidence/palm-ae/
	mkdir -p build/deploy/evidence/ir-strong
	cp evidence/ir-strong/* build/deploy/evidence/ir-strong/
	mkdir -p build/deploy/evidence/image-resample
	cp evidence/image-resample/* build/deploy/evidence/image-resample/
	cp -r assets/ime build/deploy/assets/
	cp vendor/lvgl/LICENCE.txt build/deploy/licenses/LVGL-MIT.txt
	cp FONT-LICENSE.txt build/deploy/licenses/
	cp licenses/*.txt build/deploy/licenses/
	chmod +x build/deploy/ky50_ui build/deploy/*.sh build/deploy/pixel_check
	cd build/deploy && sha256sum ky50_ui ky50_eth $(if $(LICENSE_ENABLED),device_authorize) $(if $(filter 1,$(KY50_ISP_TUNING)),ky50_isp_ctrl) access_inspect pixel_check *.ko *.sh wifi/* $(if $(filter 1,$(KY50_ENABLE_FACE)),assets/face_ir_calibration.conf) assets/ime/* $(if $(filter 1,$(KY50_LCD_RST_K13)),spk/* tts/*) $(if $(ENABLED),pva/*) tools/* > SHA256SUMS
clean:
	rm -rf build ky50_ui ui_preview
-include $(OBJ:.o=.d)

.PHONY: queue-test biometric-test
.PHONY: relay-test
relay-test:
	mkdir -p build/tests
	gcc -I. -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined tools/relay_control_test.c -o build/tests/relay_control_test
	./build/tests/relay_control_test
queue-test:
	mkdir -p build/tests
	gcc -I. -Ipva/include -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/palm_queue_test.c palm_queue.c -lpthread -o build/tests/palm_queue_test
	./build/tests/palm_queue_test
biometric-test:
	$(MAKE) TARGET=host build/host/vendor/sqlite/sqlite3.o
	mkdir -p build/tests
	gcc -I. -Ipva/include -Ivendor/sqlite -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/biometric_test.c access.c access_store.c -I$(SDK)/libpva_face/build/cv184x-deps/install/include -l:libsodium.so.23 biometric_worker.c ir_exposure.c app_config.c face_ir_calibration.c build/host/vendor/sqlite/sqlite3.o -lm -lpthread -o build/tests/biometric_test
	./build/tests/biometric_test

.PHONY: calibration-test
.PHONY: async-test store-wal-test
async-test:
	$(MAKE) TARGET=host build/host/vendor/sqlite/sqlite3.o
	mkdir -p build/tests
	gcc -I. -Ipva/include -Ivendor/sqlite -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/async_biometric_test.c access.c access_store.c -I$(SDK)/libpva_face/build/cv184x-deps/install/include -l:libsodium.so.23 biometric_worker.c ir_exposure.c app_config.c face_ir_calibration.c build/host/vendor/sqlite/sqlite3.o -lm -lpthread -o build/tests/async_biometric_test
	./build/tests/async_biometric_test
store-wal-test:
	$(MAKE) TARGET=host build/host/vendor/sqlite/sqlite3.o
	mkdir -p build/tests
	gcc -I. -Ivendor/sqlite -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/store_wal_test.c access_store.c build/host/vendor/sqlite/sqlite3.o -lm -lpthread -o build/tests/store_wal_test
	./build/tests/store_wal_test
calibration-test:
	mkdir -p build/tests
	gcc -I. -Ipva/include -Ivendor/sqlite -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/face_ir_calibration_test.c face_ir_calibration.c biometric_worker.c -lm -lpthread -o build/tests/face_ir_calibration_test
	./build/tests/face_ir_calibration_test

rtsp_check: tools/rtsp_check.c build/board/camera_port.o build/board/gc0328.o build/board/rtsp_stream.o $(SNS_OBJ) $(RTSP_LIBS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Werror -c tools/rtsp_check.c -o build/board/rtsp_check.o
	$(LINK) build/board/rtsp_check.o build/board/camera_port.o build/board/gc0328.o build/board/rtsp_stream.o $(SNS_OBJ) $(LIBS) -o $@

.PHONY: fingerprint-test
fingerprint-test:
	$(MAKE) TARGET=host build/host/vendor/sqlite/sqlite3.o
	mkdir -p build/tests
	gcc -I. -Ipva/include -Ivendor/sqlite -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer tools/fingerprint_test.c access.c access_store.c -I$(SDK)/libpva_face/build/cv184x-deps/install/include -l:libsodium.so.23 biometric_worker.c ir_exposure.c app_config.c face_ir_calibration.c build/host/vendor/sqlite/sqlite3.o -lm -lpthread -o build/tests/fingerprint_test
	./build/tests/fingerprint_test

.PHONY: people-test maintenance-test
people-test: maintenance-test
maintenance-test:
	$(MAKE) TARGET=host build/host/vendor/sqlite/sqlite3.o
	mkdir -p build/tests
	gcc -I. -Ivendor/sqlite -Ipva/include -I$(SDK)/libpva_face/build/cv184x-deps/install/include \
	    -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer \
	    tools/maintenance_test.c access.c access_store.c biometric_worker.c ir_exposure.c app_config.c \
	    face_ir_calibration.c build/host/vendor/sqlite/sqlite3.o -lm -lpthread -l:libsodium.so.23 -o build/tests/maintenance_test
	./build/tests/maintenance_test

people-test:
	$(MAKE) TARGET=host build/host/vendor/sqlite/sqlite3.o
	mkdir -p build/tests
	gcc -I. -Ivendor/sqlite -Ipva/include -I$(SDK)/libpva_face/build/cv184x-deps/install/include \
	    -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-omit-frame-pointer \
	    tools/people_test.c access.c access_store.c biometric_worker.c ir_exposure.c app_config.c \
	    face_ir_calibration.c build/host/vendor/sqlite/sqlite3.o -lm -lpthread -l:libsodium.so.23 -o build/tests/people_test
	./build/tests/people_test

.PHONY: template-stage-test
people-test: template-stage-test
template-stage-test:
	@mkdir -p build/tests
	g++ -std=c++11 -Wall -Wextra -Werror -I$(SDK)/libpva_face/src/api tools/template_stage_test.cpp -o build/tests/template_stage_test
	build/tests/template_stage_test
