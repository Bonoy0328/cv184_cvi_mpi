// SPDX-License-Identifier: GPL-2.0
/* KY50 schematic sheets 3, 4 and 12. Claim the reader resources only while
 * the factory test holds its fd. Release them even when the process exits. */
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/machine.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/delay.h>
#include <linux/poll.h>
#include "ky50_pwm.h"
#include <linux/uaccess.h>
#include "em4100.h"

static void __iomem *mux;
struct card_pin { u16 offset; u8 function; u32 saved; };
static struct card_pin ic_pins[] = {{0x90, 3}, {0x98, 3}};
static struct card_pin id_pins[] = {{0x34, 3}, {0x68, 2}};
static DEFINE_MUTEX(owners);
static bool ic_opened, id_opened;
static struct gpio_desc *data_pin;
static struct pwm_device *carrier;
/* The GPIO both-edge IRQ can lose whole runs during preview. Four samples
 * per RF/32 half-bit also cover the slower RF/64 cards. */
#define ID_SAMPLE_NS 32000
static struct hrtimer id_timer;
static int last_level;
static u32 last_sample;
static struct em_decoder decoder;
static struct em_window repeated[2];
static u8 previous_id[5];
static bool have_previous;
static u32 last_edge;
static unsigned int edge_count;
static unsigned char card_id[5];
static bool ready;
static DECLARE_WAIT_QUEUE_HEAD(wait_id);

static void select_pins(struct card_pin pins[2])
{
    int i;
    for (i = 0; i < 2; i++) {
        pins[i].saved = readl(mux + pins[i].offset) & 7;
        writel((readl(mux + pins[i].offset) & ~7U) | pins[i].function, mux + pins[i].offset);
    }
}

static void restore_pins(struct card_pin pins[2])
{
    int i;
    for (i = 1; i >= 0; i--)
        writel((readl(mux + pins[i].offset) & ~7U) | pins[i].saved, mux + pins[i].offset);
}

static void id_edge(u32 now, unsigned int level)
{
    unsigned int elapsed = now - last_edge;
    unsigned char value[5];
    struct em_window *winner = NULL;
    unsigned int i;
    enum em_result direct;
    bool valid;
    last_edge = now;
    edge_count++;
    direct = em_edge(&decoder, elapsed, level, value);
    valid = direct != EM4100_NONE;
    for (i = 0; !valid && i < ARRAY_SIZE(repeated); i++) {
        valid = em_observe(&repeated[i], now, level, 8 - i, value);
        if (valid)
            winner = &repeated[i];
    }
    if (valid) {
        if (direct == EM4100_CLEAN ||
            (have_previous && !memcmp(previous_id, value, sizeof(value)))) {
            memcpy(card_id, value, sizeof(card_id));
            smp_store_release(&ready, true);
            wake_up_interruptible(&wait_id);
        } else {
            memcpy(previous_id, value, sizeof(value));
            have_previous = true;
            /* Confirmation must use new edges, including when it comes
             * from a different rate or the direct Manchester decoder. */
            memset(&decoder, 0, sizeof(decoder));
            for (i = 0; i < ARRAY_SIZE(repeated); i++)
                if (&repeated[i] != winner)
                    repeated[i] = (struct em_window){};
        }
    }
}

static enum hrtimer_restart sample_id(struct hrtimer *timer)
{
    int level = gpiod_get_value(data_pin);
    u32 now = (u32)div_u64(ktime_get_ns(), 1000);

    /* Locate a transition halfway between samples, including timer jitter.
     * The decoder expects the level immediately preceding the transition. */
    if (level >= 0 && last_level >= 0 && level != last_level) {
        id_edge(last_sample + (now - last_sample) / 2, last_level);
        if (ready)
            return HRTIMER_NORESTART;
    }
    last_level = level;
    last_sample = now;
    hrtimer_forward_now(timer, ID_SAMPLE_NS);
    return HRTIMER_RESTART;
}

static int match_gpio(struct gpio_chip *chip, void *label)
{
    return !strcmp(chip->label, label);
}

static int start_id(void)
{
    int rc;
    struct gpio_chip *chip = gpiochip_find("3020000.gpio", match_gpio);
    if (!chip)
        return -ENODEV;
    /* PWM6 on this SoC is channel 0 of the second six-channel controller. */
    carrier = pwm_request(6, "ky50-id-125k");
    if (IS_ERR(carrier))
        return PTR_ERR(carrier);
    if (carrier->hwpwm != 0 || strcmp(dev_name(carrier->chip->dev), "3061000.pwm")) {
        rc = -ENODEV;
        goto free_pwm;
    }
    data_pin = gpiochip_request_own_desc(chip, 13, "ky50-ID_SDA", GPIO_ACTIVE_HIGH, GPIOD_IN);
    if (IS_ERR(data_pin)) {
        rc = PTR_ERR(data_pin);
        goto free_pwm;
    }
    if (gpiod_cansleep(data_pin)) {
        rc = -EOPNOTSUPP;
        goto free_gpio;
    }
    rc = ky50_pwm_config(carrier, 4000, 8000);
    if (rc)
        goto free_gpio;
    select_pins(id_pins);
    memset(&decoder, 0, sizeof(decoder));
    memset(repeated, 0, sizeof(repeated));
    have_previous = false;
    edge_count = 0;
    ready = false;
    rc = pwm_enable(carrier);
    if (rc)
        goto restore;
    last_level = gpiod_get_value(data_pin);
    last_sample = (u32)div_u64(ktime_get_ns(), 1000);
    last_edge = last_sample;
    hrtimer_init(&id_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL_PINNED);
    id_timer.function = sample_id;
    hrtimer_start(&id_timer, ID_SAMPLE_NS, HRTIMER_MODE_REL_PINNED);
    return 0;
restore:
    restore_pins(id_pins);
free_gpio:
    gpiochip_free_own_desc(data_pin);
free_pwm:
    pwm_free(carrier);
    return rc;
}

static int open_id(struct inode *inode, struct file *file)
{
    int rc;
    mutex_lock(&owners);
    rc = id_opened ? -EBUSY : start_id();
    if (!rc)
        id_opened = true;
    mutex_unlock(&owners);
    return rc;
}

static int close_id(struct inode *inode, struct file *file)
{
    mutex_lock(&owners);
    hrtimer_cancel(&id_timer);
    pwm_disable(carrier);
    restore_pins(id_pins);
    gpiochip_free_own_desc(data_pin);
    pwm_free(carrier);
    pr_info("ky50-id: edges=%u valid=%d\n", edge_count, ready);
    id_opened = false;
    mutex_unlock(&owners);
    return 0;
}

static ssize_t read_id(struct file *file, char __user *buf, size_t n, loff_t *pos)
{
    if (!smp_load_acquire(&ready))
        return -EAGAIN;
    return simple_read_from_buffer(buf, n, pos, card_id, sizeof(card_id));
}

static __poll_t poll_id(struct file *file, poll_table *table)
{
    poll_wait(file, &wait_id, table);
    return smp_load_acquire(&ready) ? EPOLLIN | EPOLLRDNORM : 0;
}

/* The populated reader responds on N12/P13 using slow open-drain I2C.
 * Each file transaction selects a register at the fixed 7-bit address 0x28.
 * Never drive a logic one across the board's level shifters. */
static struct gpio_desc *scl, *sda;
static DEFINE_MUTEX(ic_bus);

static void drive(struct gpio_desc *pin, bool release)
{
    if (release)
        gpiod_direction_input(pin);
    else
        gpiod_direction_output(pin, 0);
    udelay(8);
}

static int clock_high(void)
{
    unsigned int i;
    drive(scl, true);
    for (i = 0; i < 100; i++) {
        if (gpiod_get_value(scl))
            return 0;
        udelay(5);
    }
    return -ETIMEDOUT;
}

static int ic_start(void)
{
    drive(sda, true);
    if (clock_high())
        return -ETIMEDOUT;
    if (!gpiod_get_value(sda))
        return -EBUSY;
    drive(sda, false);
    drive(scl, false);
    return 0;
}

static void ic_stop(void)
{
    drive(sda, false);
    clock_high();
    drive(sda, true);
}

static int ic_send(u8 byte)
{
    int bit, ack;
    for (bit = 7; bit >= 0; bit--) {
        drive(sda, byte & BIT(bit));
        if (clock_high())
            return -ETIMEDOUT;
        drive(scl, false);
    }
    drive(sda, true);
    if (clock_high())
        return -ETIMEDOUT;
    ack = !gpiod_get_value(sda);
    drive(scl, false);
    return ack ? 0 : -EREMOTEIO;
}

static int ic_recv(u8 *byte, bool last)
{
    int bit;
    *byte = 0;
    drive(sda, true);
    for (bit = 0; bit < 8; bit++) {
        if (clock_high())
            return -ETIMEDOUT;
        *byte = (*byte << 1) | !!gpiod_get_value(sda);
        drive(scl, false);
    }
    drive(sda, last); /* ACK until final byte */
    if (clock_high())
        return -ETIMEDOUT;
    drive(scl, false);
    drive(sda, true);
    return 0;
}

static int ic_transfer(u8 reg, u8 *data, size_t n, bool reading)
{
    size_t i;
    int rc = ic_start();
    if (!rc) rc = ic_send(0x28 << 1);
    if (!rc) rc = ic_send(reg);
    if (!rc && reading) rc = ic_start();
    if (!rc && reading) rc = ic_send((0x28 << 1) | 1);
    for (i = 0; !rc && i < n; i++)
        rc = reading ? ic_recv(&data[i], i + 1 == n) : ic_send(data[i]);
    ic_stop();
    return rc;
}

static int open_ic(struct inode *inode, struct file *file)
{
    struct gpio_chip *chip;
    int rc = 0;
    mutex_lock(&owners);
    if (ic_opened) { rc = -EBUSY; goto out; }
    chip = gpiochip_find("5021000.gpio", match_gpio);
    if (!chip) { rc = -ENODEV; goto out; }
    scl = gpiochip_request_own_desc(chip, 6, "ky50-IC-SCL", GPIO_ACTIVE_HIGH, GPIOD_IN);
    if (IS_ERR(scl)) { rc = PTR_ERR(scl); goto out; }
    sda = gpiochip_request_own_desc(chip, 8, "ky50-IC-SDA", GPIO_ACTIVE_HIGH, GPIOD_IN);
    if (IS_ERR(sda)) { rc = PTR_ERR(sda); gpiochip_free_own_desc(scl); goto out; }
    select_pins(ic_pins);
    ic_opened = true;
out:
    mutex_unlock(&owners);
    return rc;
}

static int close_ic(struct inode *inode, struct file *file)
{
    u8 off = 0x80;
    mutex_lock(&owners);
    ic_transfer(0x14, &off, 1, false); /* antenna off, including on process death */
    restore_pins(ic_pins);
    gpiochip_free_own_desc(sda);
    gpiochip_free_own_desc(scl);
    ic_opened = false;
    mutex_unlock(&owners);
    return 0;
}

static ssize_t read_ic(struct file *f, char __user *out, size_t n, loff_t *pos)
{
    u8 data[64];
    int rc;
    if (*pos < 0 || *pos > 0x3f || !n || n > sizeof(data)) return -EINVAL;
    mutex_lock(&ic_bus);
    rc = ic_transfer(*pos, data, n, true);
    mutex_unlock(&ic_bus);
    if (rc) return rc;
    return copy_to_user(out, data, n) ? -EFAULT : n;
}

static ssize_t write_ic(struct file *f, const char __user *in, size_t n, loff_t *pos)
{
    u8 data[64];
    int rc;
    if (*pos < 0 || *pos > 0x3f || !n || n > sizeof(data)) return -EINVAL;
    if (copy_from_user(data, in, n)) return -EFAULT;
    mutex_lock(&ic_bus);
    rc = ic_transfer(*pos, data, n, false);
    mutex_unlock(&ic_bus);
    return rc ? rc : n;
}

static const struct file_operations id_ops = {
    .owner = THIS_MODULE, .open = open_id, .release = close_id, .read = read_id, .poll = poll_id,
};
static const struct file_operations ic_ops = {
    .owner = THIS_MODULE, .open = open_ic, .release = close_ic, .read = read_ic, .write = write_ic,
};
static struct miscdevice id_dev = {.minor=MISC_DYNAMIC_MINOR, .name="ky50-id", .fops=&id_ops, .mode=0600};
static struct miscdevice ic_dev = {.minor=MISC_DYNAMIC_MINOR, .name="ky50-ic", .fops=&ic_ops, .mode=0600};

static int __init cards_init(void)
{
    int rc;
    mux = ioremap(0x03001000, 0x100);
    if (!mux)
        return -ENOMEM;
    rc = misc_register(&id_dev);
    if (!rc) {
        rc = misc_register(&ic_dev);
        if (!rc)
            return 0;
        misc_deregister(&id_dev);
    }
    iounmap(mux);
    return rc;
}

static void __exit cards_exit(void)
{
    misc_deregister(&ic_dev);
    misc_deregister(&id_dev);
    iounmap(mux);
}

module_init(cards_init);
module_exit(cards_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("KY50 onboard IC pin routing and 125 kHz ID reader");
MODULE_VERSION("2.0");
