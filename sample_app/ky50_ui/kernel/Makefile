obj-m += ky50_i2c1.o
obj-m += ky50_touch.o
obj-m += ky50_relay.o
obj-m += ky50_lights.o
obj-m += ky50_cards.o
ccflags-y += -I$(srctree)/sound/soc/cvitek
obj-m += ky50_wifi.o
KY50_WIFI_EN_K15 ?= 1
CFLAGS_ky50_wifi.o += -DKY50_WIFI_EN_K15=$(KY50_WIFI_EN_K15)
obj-m += ky50_io.o
ifeq ($(KY50_P12_INPUT),1)
CFLAGS_ky50_io.o += -DKY50_P12_INPUT
endif
obj-m += ky50_uart.o
