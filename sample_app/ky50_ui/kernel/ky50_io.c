// SPDX-License-Identifier: GPL-2.0
/* KY50 5" J19 only. No relay access. T12/T13 invert the D0/D1 outputs. */
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/interrupt.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/uaccess.h>
#include "wiegand.h"

enum { KEY_IN, DOOR, FIRE, RX0, RX1, TX0, TX1 };
static struct line {
    const char *name;
    u8 number, offset, function, saved;
    struct gpio_desc *gpio;
} pins[] = {
    {"ky50-open-key", 3, 0x84, 3}, {"ky50-door", 7, 0x94, 3},
    {"ky50-fire", 3, 0xf8, 3}, {"ky50-wg-in0", 2, 0xac, 0},
    {"ky50-wg-in1", 11, 0xb4, 3}, {"ky50-wg-out0", 0, 0xa4, 0},
    {"ky50-wg-out1", 1, 0xa8, 0},
};
static void __iomem *mux;
static DEFINE_MUTEX(owner);
static bool opened;
static int irqs[2];
static DEFINE_SPINLOCK(state_lock);
static struct ky50_inputs state;
static u8 rx[WG_MAX], count, tx[WG_MAX], length, index_tx;
static s64 last_bit;
static struct hrtimer timer;
static bool pulse;

static void finish_frame(s64 now)
{
    if (count && now - last_bit >= 25000000) {
        state.rx_count = count;
        memcpy(state.bits, rx, sizeof(rx));
        count = 0;
    }
}

static irqreturn_t receive(int irq, void *data)
{
    s64 now;
    unsigned long flags;
    spin_lock_irqsave(&state_lock, flags);
    now = ktime_get_ns();
    finish_frame(now);
    if (count < WG_MAX) rx[count++] = data == &pins[RX1];
    else count = WG_MAX + 1; /* Never accept a truncated long frame. */
    last_bit = now;
    spin_unlock_irqrestore(&state_lock, flags);
    return IRQ_HANDLED;
}

/* 80 us active-low at J19, nominal 2 ms between leading edges. Schedule
 * relative to the actual transition so interrupt latency cannot merge bits. */
static enum hrtimer_restart transmit(struct hrtimer *t)
{
    unsigned long flags;
    enum hrtimer_restart restart = HRTIMER_RESTART;
    spin_lock_irqsave(&state_lock, flags);
    pulse = !pulse;
    gpiod_set_value(pins[TX0 + tx[index_tx]].gpio, pulse);
    if (!pulse && ++index_tx == length) {
        state.tx_done = length;
        state.tx_busy = 0;
        restart = HRTIMER_NORESTART;
    } else {
        hrtimer_set_expires(t, ktime_add_ns(ktime_get(), pulse ? 80000 : 1920000));
    }
    spin_unlock_irqrestore(&state_lock, flags);
    return restart;
}

static ssize_t io_write(struct file *f, const char __user *buf, size_t size, loff_t *pos)
{
    unsigned long flags;
    u8 n;
    if (size != 1) return -EINVAL;
    if (get_user(n, buf)) return -EFAULT;
    if (n != 26 && n != 34) return -EINVAL;
    spin_lock_irqsave(&state_lock, flags);
    if (state.tx_busy) {
        spin_unlock_irqrestore(&state_lock, flags);
        return -EBUSY;
    }
    wg_encode(tx, n, WG_TEST_ID);
    length = state.tx_busy = n;
    index_tx = state.tx_done = 0;
    pulse = false;
    spin_unlock_irqrestore(&state_lock, flags);
    hrtimer_start(&timer, ns_to_ktime(10000), HRTIMER_MODE_REL);
    return 1;
}

static ssize_t io_read(struct file *f, char __user *buf, size_t size, loff_t *pos)
{
    struct ky50_inputs snapshot;
    unsigned long flags;
    int i, level;
    if (size < sizeof(snapshot)) return -EINVAL;
    spin_lock_irqsave(&state_lock, flags);
    finish_frame(ktime_get_ns());
    snapshot = state;
    state.rx_count = state.tx_done = 0;
    spin_unlock_irqrestore(&state_lock, flags);
    for (i = 0; i <= RX1; i++) {
        level = gpiod_get_value(pins[i].gpio);
        if (level < 0) return level;
        if (i < RX0) snapshot.level[i] = level;
        else snapshot.rx_level[i-RX0] = level;
    }
    if (copy_to_user(buf, &snapshot, sizeof(snapshot))) return -EFAULT;
    return sizeof(snapshot);
}

static int match(struct gpio_chip *chip, void *label)
{
    return !strcmp(chip->label, label);
}

static void release_lines(void)
{
    int i;
    hrtimer_cancel(&timer);
    for (i = 0; i < 2; i++) {
        if (irqs[i]) free_irq(irqs[i], &pins[RX0+i]);
        irqs[i] = 0;
    }
    for (i = TX1; i >= 0; i--) {
        struct line *p = &pins[i];
        if (!p->gpio) continue;
        if (i >= TX0) gpiod_set_value_cansleep(p->gpio, 0);
        writel((readl(mux+p->offset) & ~7U) | p->saved, mux+p->offset);
        gpiochip_free_own_desc(p->gpio);
        p->gpio = NULL;
    }
}

static int io_open(struct inode *inode, struct file *f)
{
    int i, irq, rc = -EBUSY;
    struct gpio_chip *pwr = gpiochip_find("5021000.gpio", match);
    struct gpio_chip *b = gpiochip_find("3021000.gpio", match);
    if (!pwr || !b) return -ENODEV;
    mutex_lock(&owner);
    if (opened) goto out;
    memset(&state, 0, sizeof(state));
    count = 0;
    for (i = 0; i <= TX1; i++) {
        struct line *p = &pins[i];
        u32 reg = readl(mux+p->offset);
        p->saved = reg & 7;
        if (p->saved && p->saved != p->function) goto fail;
        p->gpio = gpiochip_request_own_desc(i == FIRE ? b : pwr, p->number,
            p->name, GPIO_ACTIVE_HIGH, i < TX0 ? GPIOD_IN : GPIOD_OUT_LOW);
        if (IS_ERR(p->gpio)) {
            rc = PTR_ERR(p->gpio);
            p->gpio = NULL;
            goto fail;
        }
        if (gpiod_cansleep(p->gpio)) { rc = -EOPNOTSUPP; goto fail; }
        writel((reg & ~7U) | p->function, mux+p->offset);
    }
    for (i = 0; i < 2; i++) {
        struct line *p = &pins[RX0+i];
        irq = gpiod_to_irq(p->gpio);
        if (irq <= 0) { rc = irq ? irq : -ENXIO; goto fail; }
        rc = request_irq(irq, receive, IRQF_TRIGGER_FALLING, p->name, p);
        if (rc) goto fail;
        irqs[i] = irq;
    }
    opened = true;
    goto out;
fail:
    release_lines();
out:
    mutex_unlock(&owner);
    return rc;
}

static int io_close(struct inode *inode, struct file *f)
{
    mutex_lock(&owner);
    release_lines();
    opened = false;
    mutex_unlock(&owner);
    return 0;
}

static const struct file_operations ops = {
    .owner = THIS_MODULE, .open = io_open, .release = io_close,
    .read = io_read, .write = io_write, .llseek = no_llseek,
};
static struct miscdevice dev = {
    .minor = MISC_DYNAMIC_MINOR, .name = "ky50-io", .fops = &ops, .mode = 0600,
};
static int __init io_init(void)
{
    int rc;
    mux = ioremap(0x03001000, 0x100);
    if (!mux) return -ENOMEM;
    hrtimer_init(&timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
    timer.function = transmit;
    rc = misc_register(&dev);
    if (rc) iounmap(mux);
    return rc;
}
static void __exit io_exit(void)
{
    misc_deregister(&dev);
    iounmap(mux);
}
module_init(io_init);
module_exit(io_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("KY50 J19 inputs and WG26/WG34 test");
