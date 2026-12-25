// SPDX-License-Identifier: GPL-2.0
/* KY50 5" J19 only. No relay access. T12/T13 invert the D0/D1 outputs. */
#include <linux/module.h>
#include <linux/device.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/interrupt.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/uaccess.h>
#include "wiegand.h"
#include "bell.h"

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

/* E14 ADC2/XGPIOB2 -> R147 -> U20 -> J19 BL+/BL-. Only claim it
 * on an explicit test. Never take over an alternate pin function. */
static struct gpio_desc *bell;
static struct hrtimer bell_timer;
static bool bell_was_input;

static enum hrtimer_restart bell_off(struct hrtimer *t)
{
    gpiod_set_value(bell, 0);
    pr_info("ky50_bell: timer off GPIOB2=%d\n", gpiod_get_value(bell));
    return HRTIMER_NORESTART;
}

/* Called with owner held. Drain the timer before releasing its descriptor. */
static void bell_release(void)
{
    if (!bell) return;
    hrtimer_cancel(&bell_timer);
    gpiod_set_value(bell, 0);
    if (bell_was_input) gpiod_direction_input(bell);
    gpiochip_free_own_desc(bell);
    bell = NULL;
}

static int bell_start(void)
{
    struct gpio_chip *chip = gpiochip_find("3021000.gpio", match);
    struct gpio_desc *pin;
    int rc;

    if (!chip) return -ENODEV;
    if (hrtimer_active(&bell_timer)) return -EBUSY;
    bell_release();
    if ((readl(mux + 0xf4) & 7) != 3) return -EBUSY;
    pin = gpiochip_request_own_desc(chip, 2, "ky50-bell", GPIO_ACTIVE_HIGH, GPIOD_ASIS);
    if (IS_ERR(pin)) return PTR_ERR(pin);
    rc = gpiod_get_direction(pin);
    if (rc < 0) goto fail;
    bell_was_input = rc != 0;
    if (gpiod_cansleep(pin) || gpiod_get_value(pin) != 0) {
        rc = -EBUSY;
        goto fail;
    }
    rc = gpiod_direction_output(pin, 0);
    if (rc) goto fail;
    bell = pin;
    gpiod_set_value(bell, 1);
    hrtimer_start(&bell_timer, ms_to_ktime(1000), HRTIMER_MODE_REL);
    usleep_range(50, 100);
    if (gpiod_get_value(bell) != 1) {
        bell_release();
        return -EIO;
    }
    pr_info("ky50_bell: GPIOB2=1 pulse=1000ms\n");
    return 0;
fail:
    gpiochip_free_own_desc(pin);
    return rc;
}

static long io_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
    long rc = 0;
    mutex_lock(&owner);
    switch (cmd) {
    case KY50_BELL_PULSE:
        rc = bell_start();
        break;
    case KY50_BELL_ACTIVE:
        if (hrtimer_active(&bell_timer)) rc = 1;
        else if (bell) {
            if (gpiod_get_value(bell) != 0) rc = -EIO;
            bell_release();
        }
        break;
    case KY50_BELL_STOP:
        bell_release();
        break;
    default:
        rc = -ENOTTY;
    }
    mutex_unlock(&owner);
    return rc;
}

#ifdef KY50_P12_INPUT
/* BL2 has already released U24. Keep PWR_GPIO3 reserved even with no
 * /dev/ky50-io user, including on failed opens and page transitions. */
#define FIRST_PAGE_LINE DOOR
MODULE_INFO(ky50_p12, "input");

static int reserve_key(void)
{
    struct gpio_chip *pwr = gpiochip_find("5021000.gpio", match);
    struct line *p = &pins[KEY_IN];
    u32 reg = readl(mux + p->offset);
    int dir;

    if (!pwr) return -ENODEV;
    if ((reg & 7) && (reg & 7) != p->function) return -EBUSY;
    p->gpio = gpiochip_request_own_desc(pwr, p->number, p->name,
                                        GPIO_ACTIVE_HIGH, GPIOD_IN);
    if (IS_ERR(p->gpio)) return PTR_ERR(p->gpio);
    dir = gpiod_get_direction(p->gpio);
    if (dir != GPIO_LINE_DIRECTION_IN || gpiod_cansleep(p->gpio)) goto fail;
    if ((reg & 7) != p->function)
        writel((reg & ~7U) | p->function, mux + p->offset);
    if ((readl(mux + p->offset) & 7) != p->function) goto fail;
    pr_info("KY50 P12 Linux mux=%u dir=in level=%d\n",
            p->function, gpiod_get_value(p->gpio));
    return 0;
fail:
    gpiochip_free_own_desc(p->gpio);
    return dir < 0 ? dir : -EIO;
}

/* Passive measurement only. Reading this attribute never arms the relay. */
static ssize_t p12_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct line *p = &pins[KEY_IN];
    int dir = gpiod_get_direction(p->gpio);
    int level = gpiod_get_value(p->gpio);
    if (dir < 0) return dir;
    if (level < 0) return level;
    return sysfs_emit(buf, "mux=%u dir=%s level=%d\n",
                      readl(mux + p->offset) & 7, dir ? "in" : "out", level);
}
static DEVICE_ATTR_RO(p12);
static struct attribute *ky50_io_attrs[] = { &dev_attr_p12.attr, NULL };
ATTRIBUTE_GROUPS(ky50_io);
#else
#define FIRST_PAGE_LINE KEY_IN
#endif

static void release_lines(void)
{
    int i;
    bell_release();
    hrtimer_cancel(&timer);
    for (i = 0; i < 2; i++) {
        if (irqs[i]) free_irq(irqs[i], &pins[RX0+i]);
        irqs[i] = 0;
    }
    for (i = TX1; i >= FIRST_PAGE_LINE; i--) {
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
    for (i = FIRST_PAGE_LINE; i <= TX1; i++) {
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
    .unlocked_ioctl = io_ioctl,
    .read = io_read, .write = io_write, .llseek = no_llseek,
};
static struct miscdevice dev = {
    .minor = MISC_DYNAMIC_MINOR, .name = "ky50-io", .fops = &ops, .mode = 0600,
#ifdef KY50_P12_INPUT
    .groups = ky50_io_groups,
#endif
};

static void release_resources(void)
{
#ifdef KY50_P12_INPUT
    /* Leave the mux and direction alone, including during module unload. */
    gpiochip_free_own_desc(pins[KEY_IN].gpio);
#endif
    iounmap(mux);
}

static int __init io_init(void)
{
    int rc;
    mux = ioremap(0x03001000, 0x100);
    if (!mux) return -ENOMEM;
#ifdef KY50_P12_INPUT
    rc = reserve_key();
    if (rc) {
        pr_err("KY50 P12 input reservation failed: %d\n", rc);
        iounmap(mux);
        return rc;
    }
#endif
    hrtimer_init(&timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
    timer.function = transmit;
    hrtimer_init(&bell_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
    bell_timer.function = bell_off;
    rc = misc_register(&dev);
    if (rc) release_resources();
    return rc;
}
static void __exit io_exit(void)
{
    misc_deregister(&dev);
    release_resources();
}
module_init(io_init);
module_exit(io_exit);
MODULE_LICENSE("GPL");
MODULE_VERSION("2.0");
MODULE_DESCRIPTION("KY50 J19 inputs, WG26/WG34 and timed doorbell output");
