/* SPDX-License-Identifier: GPL-2.0 */
#ifndef KY50_WIFI_EN_H
#define KY50_WIFI_EN_H

/* U15 pin 12. Both variants select function 3 in the 1.8 V PWR bank.
 * Keep the SDIO diagnostic and the power driver on the same physical pad. */
#if KY50_WIFI_EN_K15 == 1
#define KY50_WLAN_GPIO   14
#define KY50_WLAN_MUX    0x10c0 /* K15, UART2_TX */
#define KY50_WLAN_PAD    "K15"
#elif KY50_WIFI_EN_K15 == 0
#define KY50_WLAN_GPIO   10
#define KY50_WLAN_MUX    0x10b0 /* L14, CLK32K */
#define KY50_WLAN_PAD    "L14"
#else
#error "KY50_WIFI_EN_K15 must be 0 or 1"
#endif

#endif
