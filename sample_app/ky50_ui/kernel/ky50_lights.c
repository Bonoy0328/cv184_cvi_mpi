// SPDX-License-Identifier: GPL-2.0
/* KY50 V1.0 sheets 4/7: LED_PWM = GPIOA19, ILED-PWM = GPIOA8.
 * A19 can also use PWM7. A7 (LCD-PWM) remains requested by the LCD
 * application, which sets its GPIO fallback level before changing mux.
 * Never touch LCD reset, IR PWM or the reader carrier (PWM6).
 */
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/mutex.h>
#include <linux/io.h>
#include <linux/uaccess.h>
#include "ky50_pwm.h"

static struct gpio_desc *lights[2]; /* white, infrared */
static void __iomem *mux[2];
static u32 saved_mux[2];
static bool opened, enabled[2];
static DEFINE_MUTEX(lock);
enum { WHITE, LCD };
static void __iomem *lcd_mux;
static struct pwm_device *outputs[2];
static const unsigned int periods[] = {200000, 1000000}; /* ns */

static void route(unsigned int which, bool pwm)
{
    void __iomem *reg = which == LCD ? lcd_mux : mux[0];
    u32 value = readl(reg);
    u32 mode = pwm ? (which == LCD ? 5 : 2) : 3;

    if ((value & 7) != mode)
        writel((value & ~7U) | mode, reg);
}

/* Only connect an already running PWM. Steady endpoints use GPIO so the
 * CV184x 100% polarity workaround never touches the shared controller. */
static int dim(unsigned int which, unsigned int level)
{
    unsigned int max = which == LCD ? 255 : 10;
    unsigned int duty, period = periods[which];
    struct pwm_device *pwm = outputs[which];
    int rc;

    if (level > max)
        return -EINVAL;
    if (!level || level == max) {
        if (which == WHITE)
            gpiod_set_value_cansleep(lights[0], !!level);
        route(which, false);
    } else {
        if (!pwm) {
            pwm = pwm_request(which == LCD ? 15 : 7,
                              which == LCD ? "ky50-backlight" : "ky50-white");
            if (IS_ERR(pwm))
                return PTR_ERR(pwm);
            if (pwm->hwpwm != (which == LCD ? 3 : 1) ||
                strcmp(dev_name(pwm->chip->dev), which == LCD ? "3062000.pwm" : "3061000.pwm")) {
                pwm_free(pwm);
                return -ENODEV;
            }
            outputs[which] = pwm;
        }
        duty = which == LCD ? period / 10 + (period * 9 / 10) * (level - 1) / 254
                            : period * level / 10;
        rc = ky50_pwm_config(pwm, duty, period);
        if (!rc)
            rc = pwm_enable(pwm);
        if (rc)
            return rc;
        route(which, true);
    }
    if (which == WHITE)
        enabled[0] = !!level;
    return 0;
}

static void lights_off(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        gpiod_set_value_cansleep(lights[i], 0);
        enabled[i] = false;
    }
}

static int lights_open(struct inode *inode, struct file *file)
{
    int rc = 0;
    mutex_lock(&lock);
    if (opened)
        rc = -EBUSY;
    else {
        lights_off();
        opened = true;
    }
    mutex_unlock(&lock);
    return rc;
}

static int lights_close(struct inode *inode, struct file *file)
{
    int i;
    mutex_lock(&lock);
    lights_off();
    for (i = 0; i < 2; i++) {
        if (!outputs[i])
            continue;
        route(i, false);
        pwm_disable(outputs[i]);
        pwm_free(outputs[i]);
        outputs[i] = NULL;
    }
    opened = false;
    mutex_unlock(&lock);
    pr_info("ky50_lights: both OFF (owner closed)\n");
    return 0;
}

/* Legacy ASCII w0/w1, i0/i1. Binary W + byte 0..10, L + byte 0..255.
 * L0/L255 release PWM to the LCD owner's already programmed GPIO. */
static ssize_t lights_write(struct file *file, const char __user *buf,
                           size_t n, loff_t *pos)
{
    u8 command[2];
    int index, on, rc;
    if (n != sizeof(command))
        return -EINVAL;
    if (copy_from_user(command, buf, sizeof(command)))
        return -EFAULT;
    if (command[0] == 'W' || command[0] == 'L') {
        mutex_lock(&lock);
        rc = dim(command[0] == 'L' ? LCD : WHITE, command[1]);
        mutex_unlock(&lock);
        if (rc)
            return rc;
        return n;
    }
    if ((command[0] != 'w' && command[0] != 'i') ||
        (command[1] != '0' && command[1] != '1'))
        return -EINVAL;
    index = command[0] == 'i';
    on = command[1] == '1';
    mutex_lock(&lock);
    gpiod_set_value_cansleep(lights[index], on);
    if (!index)
        route(WHITE, false);
    enabled[index] = on;
    mutex_unlock(&lock);
    pr_info("ky50_lights: %s %s\n", index ? "IR" : "WHITE", on ? "ON" : "OFF");
    return n;
}

/* Reports commanded GPIO states, white then infrared, for diagnostics. */
static ssize_t lights_read(struct file *file, char __user *buf,
                          size_t n, loff_t *pos)
{
    char state[3];
    mutex_lock(&lock);
    state[0] = '0' + enabled[0];
    state[1] = '0' + enabled[1];
    state[2] = '\n';
    mutex_unlock(&lock);
    return simple_read_from_buffer(buf, n, pos, state, sizeof(state));
}

static const struct file_operations ops = {
    .owner = THIS_MODULE, .open = lights_open, .release = lights_close,
    .read = lights_read, .write = lights_write, .llseek = no_llseek,
};
static struct miscdevice dev = {
    .minor = MISC_DYNAMIC_MINOR, .name = "ky50-lights", .fops = &ops, .mode = 0600,
};
static int match(struct gpio_chip *chip, void *data)
{
    return !strcmp(chip->label, data);
}

static int __init lights_init(void)
{
    static const unsigned int pins[] = {19, 8};
    static const unsigned long addresses[] = {0x03001064, 0x03001020};
    static const char * const names[] = {"ky50-white-light", "ky50-ir-light"};
    struct gpio_chip *chip = gpiochip_find("3020000.gpio", match);
    int i, rc;
    if (!chip)
        return -ENODEV;
    lcd_mux = ioremap(0x0300101c, 4);
    if (!lcd_mux)
        return -ENOMEM;
    /* Acquire both lines and mappings before changing either pin's mux. */
    for (i = 0; i < 2; i++) {
        lights[i] = gpiochip_request_own_desc(chip, pins[i], names[i],
                                            GPIO_ACTIVE_HIGH, GPIOD_OUT_LOW);
        if (IS_ERR(lights[i])) {
            rc = PTR_ERR(lights[i]);
            lights[i] = NULL;
            goto fail;
        }
        mux[i] = ioremap(addresses[i], 4);
        if (!mux[i]) {
            rc = -ENOMEM;
            goto fail;
        }
        saved_mux[i] = readl(mux[i]);
    }
    for (i = 0; i < 2; i++)
        writel((saved_mux[i] & ~7U) | 3, mux[i]);
    rc = misc_register(&dev);
    if (!rc) {
        pr_info("ky50_lights: WHITE GPIOA19, IR GPIOA8, high=ON, both OFF\n");
        return 0;
    }
    for (i = 0; i < 2; i++)
        writel(saved_mux[i], mux[i]);
fail:
    iounmap(lcd_mux);
    for (i = 0; i < 2; i++) {
        if (mux[i]) iounmap(mux[i]);
        if (lights[i]) gpiochip_free_own_desc(lights[i]);
    }
    return rc;
}

static void __exit lights_exit(void)
{
    int i;
    misc_deregister(&dev);
    iounmap(lcd_mux);
    lights_off();
    for (i = 0; i < 2; i++) {
        writel(saved_mux[i], mux[i]);
        iounmap(mux[i]);
        gpiochip_free_own_desc(lights[i]);
    }
}
module_init(lights_init);
module_exit(lights_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("KY50 LCD and white PWM, infrared GPIO");
MODULE_VERSION("2.1");
