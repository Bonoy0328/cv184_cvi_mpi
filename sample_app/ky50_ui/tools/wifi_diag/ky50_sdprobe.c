// SPDX-License-Identifier: GPL-2.0
/* KY50 5-inch, BL-M8189FS6. One-shot GPIO check on the dedicated pads while
 * the SDIO1 host is idle. Run on demand, never as a boot-time driver. */
#include <linux/module.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/mmc/host.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/delay.h>
#include <linux/io.h>
#include "ky50_wifi_en.h"

/* Exported by the SDK's 5.10 MMC core, declared in drivers/mmc/core/core.h. */
extern int __mmc_claim_host(struct mmc_host *, struct mmc_ctx *, atomic_t *);
extern void mmc_release_host(struct mmc_host *);

static int result;
module_param(result, int, 0444);
static unsigned int hold_ms;
module_param(hold_ms, uint, 0);
MODULE_PARM_DESC(hold_ms, "0: CMD5 query, 100..10000: duration of each meter state");
struct bus {
    struct gpio_desc *cmd, *clk;
    unsigned int cycles, clk_mismatch;
};

static int bank_match(struct gpio_chip *gc, void *name)
{
    return !strcmp(gc->label, name);
}

static int clock_bit(struct bus *bus)
{
    int v;
    udelay(5);
    /* On KY50 the GPIO getter reads EXT_PORTA, not the output latch.
     * These levels only describe the CPU side of the series resistor. */
    if (gpiod_get_value(bus->clk) != 0) bus->clk_mismatch++;
    gpiod_set_value(bus->clk, 1);
    udelay(5);
    if (gpiod_get_value(bus->clk) != 1) bus->clk_mismatch++;
    bus->cycles++;
    v = gpiod_get_value(bus->cmd);
    gpiod_set_value(bus->clk, 0);
    return v;
}

/* Both commands have argument zero. Last byte is CRC7 plus the end bit.
 * Send in wire order and release CMD before the next rising edge. */
static int command(struct bus *bus, bool query)
{
    u8 tx[6] = {query ? 0x45 : 0x40, 0, 0, 0, 0, query ? 0x5b : 0x95};
    u8 reply[6] = {};
    int i, n = 0, mismatch = 0, err;
    err = gpiod_direction_output(bus->cmd, 1);
    if (err) return err;
    for (i = 0; i < 8; i++) clock_bit(bus);
    for (i = 0; i < 48; i++) {
        int v = (tx[i/8] >> (7-i%8)) & 1;
        gpiod_set_value(bus->cmd, v);
        if (clock_bit(bus) != v) mismatch++;
    }
    err = gpiod_direction_input(bus->cmd);
    if (err) return err;
    for (i = 0; i < 144; i++) {
        int v = clock_bit(bus);
        if (v < 0) return v;
        if ((!n && v) || n >= 48) continue;
        reply[n/8] |= v << (7-n%8);
        n++;
    }
    if (mismatch) {
        pr_err("ky50_sdprobe: TX mismatch bits=%d\n", mismatch);
        return -EIO;
    }
    if (!query) return 0;
    if (!n) {
        pr_info("ky50_sdprobe: CMD5 TX OK, no response start in 144 clocks\n");
        return -ETIMEDOUT;
    }
    pr_info("ky50_sdprobe: CMD5 RX bits=%d frame=%*ph\n", n, 6, reply);
    return n == 48 && reply[0] == 0x3f && reply[5] == 0xff &&
           (reply[1] & 0x70) ? 0 : -EBADMSG;
}

static int query_card(struct bus *bus)
{
    int i, rc, ok = 0;
    for (i = 0; i < 100; i++) clock_bit(bus);
    rc = command(bus, false);
    if (rc) return rc;
    usleep_range(2000, 3000);
    for (i = 0; i < 3; i++) {
        rc = command(bus, true);
        if (!rc) ok++;
        else if (rc != -ETIMEDOUT) return rc;
        msleep(5);
    }
    pr_info("ky50_sdprobe: valid CMD5 replies=%d/3\n", ok);
    return ok == 3 ? 0 : -ETIMEDOUT;
}

/* No clocks while driving CMD low. Release CMD to the board pull-ups before
 * testing CLK. Each state has a hard time limit even if SSH disconnects. */
static int meter(struct bus *bus)
{
    static const u8 pattern[][2] = {{1,0},{0,0},{1,0},{1,1},{1,0}};
    unsigned int i;
    for (i = 0; i < ARRAY_SIZE(pattern); i++) {
        int cmd = pattern[i][0], clk = pattern[i][1], rc;
        rc = cmd ? gpiod_direction_input(bus->cmd) : gpiod_direction_output(bus->cmd,0);
        if (rc) return rc;
        gpiod_set_value(bus->clk, clk);
        usleep_range(1000, 1500);
        if (gpiod_get_value(bus->cmd) != cmd || gpiod_get_value(bus->clk) != clk)
            return -EIO;
        pr_info("ky50_sdprobe: meter step %u/5 CPU CMD=%d CLK=%d hold_ms=%u\n",
                i+1, cmd, clk, hold_ms);
        msleep(hold_ms);
    }
    return 0;
}

static int probe_pads(void)
{
    struct gpio_chip *gc = gpiochip_find("5021000.gpio", bank_match);
    struct bus bus = {};
    struct gpio_desc *data[4];
    const char *owner;
    void __iomem *mux;
    u32 saved[6];
    int i, claimed = 0, rc = -EBUSY;
    if (!gc || gc->can_sleep || !gc->get || !gc->get_direction) return -ENODEV;
    owner = gpiochip_is_requested(gc,KY50_WLAN_GPIO);
    if (!owner || strcmp(owner,"ky50-wlan-en")) return -ENODEV;
    mux = ioremap(0x030010d0,24);
    if (!mux) return -ENOMEM;
    for (i = 0; i < 6; i++) {
        saved[i] = readl(mux+4*i);
        if ((saved[i]&7) || gpiochip_is_requested(gc,18+i)) goto out;
    }
    /* Release DAT3..0 from the powered-off host. DAT3 must stay high to
     * avoid selecting GSPI on this module. */
    for (i = 18; i <= 23; i++)
        if (gc->get_direction(gc,i) != GPIO_LINE_DIRECTION_IN) goto out;
    for (i = 0; i < ARRAY_SIZE(data); i++) {
        data[i] = gpiochip_request_own_desc(gc,18+i,"ky50-test-dat",GPIO_ACTIVE_HIGH,GPIOD_IN);
        if (IS_ERR(data[i])) { rc = PTR_ERR(data[i]); goto out; }
        claimed++;
    }
    bus.clk = gpiochip_request_own_desc(gc,23,"ky50-test-clk",GPIO_ACTIVE_HIGH,GPIOD_OUT_LOW);
    if (IS_ERR(bus.clk)) { rc = PTR_ERR(bus.clk); goto out; }
    bus.cmd = gpiochip_request_own_desc(gc,22,"ky50-test-cmd",GPIO_ACTIVE_HIGH,GPIOD_IN);
    if (IS_ERR(bus.cmd)) { rc = PTR_ERR(bus.cmd); goto release_clk; }
    for (i = 5; i >= 0; i--) writel(saved[i]|3,mux+4*i);
    msleep(10);
    if (gc->get(gc,KY50_WLAN_GPIO)!=1 || gc->get(gc,18)!=1 || gpiod_get_value(bus.cmd)!=1) {
        pr_err("ky50_sdprobe: idle check failed, check EN/DAT3/CMD\n");
        rc = -EIO;
    } else {
        if (hold_ms) {
            rc = meter(&bus);
        } else {
            rc = query_card(&bus);
            pr_info("ky50_sdprobe: CPU CLK cycles=%u level_mismatches=%u\n",
                    bus.cycles, bus.clk_mismatch);
            if (bus.clk_mismatch) rc = -EIO;
        }
    }
    gpiod_set_value(bus.clk,0);
    gpiod_direction_input(bus.cmd);
    for (i = 0; i < 6; i++) writel(saved[i],mux+4*i);
    gpiochip_free_own_desc(bus.cmd);
release_clk:
    gpiod_direction_input(bus.clk);
    gpiochip_free_own_desc(bus.clk);
out:
    while (claimed)
        gpiochip_free_own_desc(data[--claimed]);
    iounmap(mux);
    return rc;
}

static int __init probe_init(void)
{
    struct device_node *node;
    struct platform_device *pdev;
    struct device *child;
    struct mmc_host *host;
    int rc = -EBUSY;
    if (hold_ms && (hold_ms < 100 || hold_ms > 10000)) return -EINVAL;
    pr_info("ky50_sdprobe: begin %s\n", hold_ms ? "meter" : "query");
    node = of_find_node_by_path("/wifi-sd@4320000");
    if (!node) return -ENODEV;
    pdev = of_find_device_by_node(node);
    of_node_put(node);
    if (!pdev) return -ENODEV;
    child = device_find_child_by_name(&pdev->dev,"mmc0");
    platform_device_put(pdev);
    if (!child) return -ENODEV;
    if (!child->class || strcmp(child->class->name,"mmc_host")) {
        put_device(child);
        return -ENODEV;
    }
    host = container_of(child,struct mmc_host,class_dev);
    __mmc_claim_host(host,NULL,NULL);
    if (!host->card && host->ios.power_mode==MMC_POWER_OFF && !host->ios.clock)
        rc = probe_pads();
    mmc_release_host(host);
    put_device(child);
    pr_info("ky50_sdprobe: %s result=%d, released host\n",hold_ms?"meter":"query",rc);
    /* Report the measurement separately from module loading. Some insmod
     * implementations retry failed loads, which would repeat the test. */
    result = rc;
    return 0;
}
static void __exit probe_exit(void) {}
module_init(probe_init);
module_exit(probe_exit);
MODULE_LICENSE("GPL");
MODULE_INFO(wifi_en, KY50_WLAN_PAD);
MODULE_DESCRIPTION("KY50 BL-M8189FS6 offline SDIO1 diagnostic");
