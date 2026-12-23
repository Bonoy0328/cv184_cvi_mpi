// SPDX-License-Identifier: GPL-2.0
/* KY50 SPI NAND, no SD0. UART1 is J6. UART3 feeds BOTH J19 transceivers.
 * The DW driver owns clocks, IRQs, tty and baud rate. Only switch pads while
 * the test holds its guard fd, after the tty has been put in raw mode.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/io.h>

struct ky_uart {
    struct miscdevice guard;
    struct platform_device *created;
    struct gpio_desc *held[2];
    unsigned int id, pins[2]; /* RX first, then TX */
    u32 saved[2];
    bool registered;
};

static void __iomem *mux;
static DEFINE_MUTEX(lock);
static struct ky_uart *owner;

static int bank_a(struct gpio_chip *chip, void *data)
{
    return !strcmp(chip->label, "3020000.gpio");
}

static void restore_pins(struct ky_uart *u)
{
    int i;
    for (i = 1; i >= 0; --i) {
        void __iomem *reg = mux + 4*u->pins[i];
        if (!u->held[i]) continue;
        writel((readl(reg) & ~7U) | u->saved[i], reg);
        gpiochip_free_own_desc(u->held[i]);
        u->held[i] = NULL;
    }
}

static int guard_open(struct inode *inode, struct file *file)
{
    struct ky_uart *u = container_of(file->private_data, struct ky_uart, guard);
    struct gpio_chip *chip = gpiochip_find(NULL, bank_a);
    struct gpio_desc *pin;
    int i, ret = -EBUSY;

    if (!chip) return -ENODEV;
    mutex_lock(&lock);
    if (owner) goto out;
    for (i = 0; i < 2; ++i) {
        unsigned int n = u->pins[i];
        u32 fn = readl(mux + 4*n) & 7;
        if (fn != 0 && fn != 4) goto fail;
        pin = gpiochip_request_own_desc(chip, n, u->guard.name,
                                        GPIO_ACTIVE_HIGH, GPIOD_ASIS);
        if (IS_ERR(pin)) {
            ret = PTR_ERR(pin);
            goto fail;
        }
        u->held[i] = pin;
        u->saved[i] = fn;
    }
    for (i = 0; i < 2; ++i) {
        void __iomem *reg = mux + 4*u->pins[i];
        writel((readl(reg) & ~7U) | 4, reg);
        if ((readl(reg) & 7) != 4) { ret = -EIO; goto fail; }
    }
    owner = u;
    ret = 0;
    goto out;
fail:
    restore_pins(u);
out:
    mutex_unlock(&lock);
    return ret;
}

static int guard_release(struct inode *inode, struct file *file)
{
    mutex_lock(&lock);
    restore_pins(owner);
    owner = NULL;
    mutex_unlock(&lock);
    return 0;
}

static const struct file_operations ops = {
    .owner = THIS_MODULE, .open = guard_open, .release = guard_release,
};

static struct ky_uart ports[] = {
    { .guard = { .minor = MISC_DYNAMIC_MINOR, .name = "ky50-uart1", .fops = &ops },
      .id = 1, .pins = {11, 10} },
    { .guard = { .minor = MISC_DYNAMIC_MINOR, .name = "ky50-uart3", .fops = &ops },
      .id = 3, .pins = {12, 9} },
};

/* Use the shipped DT node, including its serial alias, just as the KY50
 * I2C1 bridge does. Never register a second instance on an enabled DT. */
static int bind_uart(struct ky_uart *u, struct device_node *node)
{
    struct platform_device *dev;
    struct resource res[2] = {};
    int irq, ret;

    if (!node || !of_device_is_compatible(node, "snps,dw-apb-uart") ||
        of_alias_get_id(node, "serial") != u->id) return -ENODEV;
    if (of_device_is_available(node)) return 0;
    /* A disabled UART1 on the legacy KY50 DT belongs to RT-Thread.
     * Only the matching Linux DT + console-free FIP may expose J6. */
    if (u->id == 1) return -EBUSY;
    if (of_node_check_flag(node, OF_POPULATED)) return -EBUSY;
    ret = of_address_to_resource(node, 0, &res[0]);
    if (ret) return ret;
    irq = of_irq_get(node, 0);
    if (irq <= 0) return irq ? irq : -ENODEV;
    res[1].start = res[1].end = irq;
    res[1].flags = IORESOURCE_IRQ;
    dev = platform_device_alloc("ky50-serial", u->id);
    if (!dev) return -ENOMEM;
    dev->dev.of_node = of_node_get(node);
    dev->dev.fwnode = of_fwnode_handle(node);
    ret = platform_device_add_resources(dev, res, ARRAY_SIZE(res));
    if (!ret) ret = platform_device_add(dev);
    if (ret) { platform_device_put(dev); return ret; }
    if (!dev->dev.driver) { platform_device_unregister(dev); return -ENODEV; }
    u->created = dev;
    return 0;
}

static void remove_port(struct ky_uart *u)
{
    if (u->registered) misc_deregister(&u->guard);
    if (u->created) platform_device_unregister(u->created);
}

static void __exit ky_uart_exit(void)
{
    int i;
    for (i = 0; i < ARRAY_SIZE(ports); i++) remove_port(&ports[i]);
    iounmap(mux);
}

static int __init ky_uart_init(void)
{
    struct device_node *node = of_find_node_by_path("/cv-sd@4310000");
    int i, ret, count = 0;
    if (node) {
        bool busy = of_device_is_available(node);
        of_node_put(node);
        if (busy) return -EBUSY;
    }
    mux = ioremap(0x03001000, 0x34);
    if (!mux) return -ENOMEM;
    for (i = 0; i < ARRAY_SIZE(ports); i++) {
        struct ky_uart *u = &ports[i];
        node = of_find_node_by_path(u->id == 1 ? "/serial@04150000" : "/serial@04170000");
        ret = bind_uart(u, node);
        of_node_put(node);
        if (!ret) ret = misc_register(&u->guard);
        if (ret) {
            pr_warn("ky50_uart: UART%u unavailable (%d)\n", u->id, ret);
            if (u->created) platform_device_unregister(u->created);
            u->created = NULL;
            continue;
        }
        u->registered = true;
        ++count;
    }
    if (count) return 0;
    iounmap(mux);
    return -ENODEV;
}
module_init(ky_uart_init);
module_exit(ky_uart_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("KY50 J6 and J19 UART factory test pin ownership");
