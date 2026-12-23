// SPDX-License-Identifier: GPL-2.0
/* KY50 5-inch U15. Use only the dedicated SDIO1 pads. The SDK's default
 * wifi_pin (A18) belongs to the ID coil on this board, never use it. */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/of_irq.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/machine.h>
#include <linux/gpio/consumer.h>
#include <linux/io.h>
#include <linux/delay.h>
#include "ky50_wifi_en.h"

extern int cvi_sdio_rescan(void);

static int match(struct gpio_chip *chip, void *label)
{
    return !strcmp(chip->label, label);
}

/* The no-SD image has the Wi-Fi controller described but disabled. Register
 * the same resources once, without changing the live tree or SD0. */
static int register_host(struct device_node *node)
{
    struct resource res[2] = {};
    struct platform_device *host;
    int irq, rc = of_address_to_resource(node, 0, &res[0]);
    if (rc) return rc;
    irq = irq_of_parse_and_map(node, 0);
    if (!irq) return -EINVAL;
    res[1].start = res[1].end = irq;
    res[1].flags = IORESOURCE_IRQ;
    host = platform_device_alloc("4320000.wifi-sd", PLATFORM_DEVID_NONE);
    if (!host) return -ENOMEM;
    host->dev.of_node = of_node_get(node);
    rc = platform_device_add_resources(host, res, ARRAY_SIZE(res));
    if (!rc) rc = platform_device_add(host);
    if (rc) platform_device_put(host);
    return rc;
}

static int __init wifi_init(void)
{
    struct device_node *node = of_find_node_by_path("/wifi-sd@4320000");
    struct platform_device *existing;
    struct gpio_chip *chip;
    struct gpio_desc *en;
    void __iomem *top, *pads;
    int rc = -ENODEV, off;
    u32 saved, bias[6];
    bool rescan;

    if (!node) return rc;
    if (!of_device_is_compatible(node, "cvitek,cv184x-sdio")) goto put;
    existing = of_find_device_by_node(node);
    rescan = !!existing;
    if (existing) platform_device_put(existing);
    if (!rescan && of_device_is_available(node)) goto put;
    chip = gpiochip_find("5021000.gpio", match);
    if (!chip) goto put;
    top = ioremap(0x03000000, 0x2000);
    if (!top) { rc = -ENOMEM; goto put; }
    rc = -EBUSY;
    if (readl(top + 0x294) & BIT(10)) goto unmap;
    for (off = 0x10d0; off <= 0x10e4; off += 4)
        if (readl(top + off) & 7) goto unmap;
    saved = readl(top + KY50_WLAN_MUX);
    /* K15 also carries UART4_TX (function 5) on the non-reworked board.
     * The K15 build is for boards with UART2 and UART4 disabled. */
    if ((saved & 7) && (saved & 7) != 3 &&
        !(KY50_WIFI_EN_K15 && (saved & 7) == 5)) goto unmap;
    /* CV184x sdhci_reg.h defines DAT3..0, CMD as pull-up and CLK as
     * pull-down. U-Boot did not apply these on the SPI-NAND boot path. */
    pads = ioremap(0x05027058, 24);
    if (!pads) { rc = -ENOMEM; goto unmap; }
    en = gpiochip_request_own_desc(chip, KY50_WLAN_GPIO, "ky50-wlan-en",
                                   GPIO_ACTIVE_HIGH, GPIOD_OUT_LOW);
    if (IS_ERR(en)) { rc = PTR_ERR(en); iounmap(pads); goto unmap; }
    for (off = 0; off < 6; off++) {
        u32 v = readl(pads+4*off);
        bias[off] = v & 0xc;
        writel((v & ~0xcU) | (off == 5 ? 8 : 4), pads+4*off);
    }
    writel((saved & ~7U) | 3, top + KY50_WLAN_MUX);
    msleep(20);
    gpiod_set_value_cansleep(en, 1);
    msleep(150);
    rc = rescan ? cvi_sdio_rescan() : register_host(node);
    if (rc) {
        gpiod_set_value_cansleep(en, 0);
        writel(saved, top + KY50_WLAN_MUX);
        gpiochip_free_own_desc(en);
        for (off = 0; off < 6; off++)
            writel((readl(pads+4*off) & ~0xcU) | bias[off], pads+4*off);
    } else {
        pr_info("ky50_wifi: %s PWR_GPIO%d enabled, SDIO1 %s\n",
                KY50_WLAN_PAD, KY50_WLAN_GPIO,
                rescan ? "rescanned" : "registered");
    }
    iounmap(pads);
unmap:
    iounmap(top);
put:
    of_node_put(node);
    return rc;
}
/* Board power and SDIO host stay registered until reboot. The CV184x host
 * driver cannot safely be detached and reattached on this kernel. */
module_init(wifi_init);
MODULE_LICENSE("GPL");
MODULE_INFO(wifi_en, KY50_WLAN_PAD);
MODULE_DESCRIPTION("KY50 5-inch RTL8189FTV power and SDIO1");
