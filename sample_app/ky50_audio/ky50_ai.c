// SPDX-License-Identifier: GPL-2.0
/* KY50 J15 internal ADC -> I2S0 RX, no bound ASoC capture driver.
 * No resources are claimed or sampled before the factory page opens it.
 */
#include <linux/clk.h>
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/machine.h>
#include <linux/gpio/consumer.h>
#include <linux/iopoll.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/workqueue.h>
#include <dt-bindings/clock/cv184x-clock.h>
#include <dt-bindings/reset/cv184x-resets.h>
#include "ky50_stream.h"
#include "plat_i2s.h"
#include "plat_i2s_subsys.h"
#include "codec_common.h"

#define I2S0_BASE 0x04100000
#define ADC_BASE  0x0300a100
#define AINL_MUX  0x030011c0 /* C23, followed by C22 (AINR) */
#define BURST     8
#define PERIOD    (960 * 4) /* 20 ms of 48 kHz S16_LE stereo */
#define PERIODS   16
#define RING      (PERIOD * PERIODS)
#define ACK_PER_PERIOD (PERIOD / (BURST * 4))
#define MAX_PERIODS (30 * 50)

static const u16 i2s_regs[] = {
	BLK_MODE_SETTING, FRAME_SETTING, SLOT_SETTING1, SLOT_SETTING2, DATA_FORMAT,
	I2S_INT_EN, FIFO_THRESHOLD, I2S_CLK_CTRL1, I2S_CLK_CTRL0,
};
static const u16 adc_regs[] = {
	AUDIO_PHY_RXADC_CTRL1, AUDIO_PHY_RXADC_CLK, AUDIO_PHY_RXADC_ANA2,
	AUDIO_PHY_RXADC_ANA3, AUDIO_PHY_RXADC_ANA7, AUDIO_PHY_RXADC_ANA8,
};
struct capture {
	struct device *dev;
	struct gpio_desc *pad[2];
	void __iomem *mux, *i2s, *adc, *reset;
	u32 pins[2], saved_i2s[ARRAY_SIZE(i2s_regs)], saved_adc[ARRAY_SIZE(adc_regs)];
	struct clk *apb, *aud;
	unsigned long old_rate;
	struct dma_chan *rx;
	dma_addr_t dma;
	u8 *ring;
	struct delayed_work timeout;
	struct mutex lock;
	ktime_t start;
	u16 prev_ack;
	unsigned int bursts, consumed;
	bool expired, call;
};

static void modify(void __iomem *addr, u32 mask, u32 val)
{
	writel((readl(addr) & ~mask) | (val & mask), addr);
}

static void reset_adc(struct capture *c)
{
	unsigned long flags;

	local_irq_save(flags);
	modify(c->reset, BIT(RST_AUDADC), 0);
	modify(c->reset, BIT(RST_AUDADC), BIT(RST_AUDADC));
	local_irq_restore(flags);
}

/* Follow codec_adc.c and start ADC clocks before the RX reset.
 * Input 4 already routes to port 0. Leave routing and I2S3/DAC alone.
 */
static int start_rx(struct capture *c)
{
	void __iomem *i2s = c->i2s, *adc = c->adc;
	struct dma_async_tx_descriptor *desc;
	u32 status;
	int rc;

	reset_adc(c);
	modify(c->mux, 7, 0);
	modify(c->mux + 4, 7, 0);
	if ((readl(c->mux) | readl(c->mux + 4)) & 7)
		return -EIO;
	writel(0, i2s + I2S_INT_EN);
	writel(HW_DMA_MODE | SLAVE_MODE | RX_MODE | RX_SAMPLE_EDGE_P, i2s + BLK_MODE_SETTING);
	writel(FRAME_LENGTH(32) | FS_ACT_LENGTH(16) | FS_OFFSET_1_BIT, i2s + FRAME_SETTING);
	writel(SLOT_NUM(2) | SLOT_SIZE(16) | DATA_SIZE(16), i2s + SLOT_SETTING1);
	writel(3, i2s + SLOT_SETTING2);
	writel(WORD_LEN_16, i2s + DATA_FORMAT);
	writel(RX_FIFO_THRESHOLD(7) | TX_FIFO_THRESHOLD(7) |
	       TX_FIFO_HIGH_THRESHOLD(31), i2s + FIFO_THRESHOLD);
	writel(MCLK_DIV(2) | BCLK_DIV(8), i2s + I2S_CLK_CTRL1);
	writel(AUD_ENABLE, i2s + I2S_CLK_CTRL0);

	modify(adc + AUDIO_PHY_RXADC_CTRL1, AUDIO_PHY_REG_RXADC_CIC_OPT_MASK |
	       AUDIO_PHY_REG_RXADC_CHN_SWAP_MASK | AUDIO_PHY_REG_RXADC_SINGLE_MASK |
	       AUDIO_ADC_IGR_INIT_EN, AUDIO_ADC_IGR_INIT_EN);
	modify(adc + AUDIO_PHY_RXADC_ANA3, AUDIO_PHY_REG_CTUNE_RXADC_MASK, RXADC_CTUNE_MCLK_12288);
	modify(adc + AUDIO_PHY_RXADC_CLK, AUDIO_RXADC_SCK_DIV_MASK | AUDIO_RXADC_DLYEN_MASK,
	       RXADC_SCK_DIV(4) | RXADC_DLYEN(0x19));
	/* Left microphone at +30 dB (SDK adc_vol_list[30]), mute the right DAC reference. */
	modify(adc + AUDIO_PHY_RXADC_ANA2, AUDIO_PHY_REG_MUTEL_ON | AUDIO_PHY_REG_MUTER_ON,
	       AUDIO_PHY_REG_MUTER_ON);
	writel(0x05000000, adc + AUDIO_PHY_RXADC_ANA7);
	writel(1, adc + AUDIO_PHY_RXADC_ANA8);
	writel(AUDIO_PHY_REG_RXADC_EN_ON | AUDIO_PHY_REG_I2S_TX_EN_ON |
	       AUDIO_PHY_REG_RXADC_DCB_FIX_ON, adc + AUDIO_PHY_RXADC_CTRL0);
	writel(RX_FIFO_RESET_PULL_UP, i2s + FIFO_RESET);
	writel(0, i2s + FIFO_RESET);
	writel(I2S_RESET_RX_PULL_UP, i2s + I2S_RESET);
	rc = readl_poll_timeout(i2s + RX_STATUS, status, status & RESET_RX_SCLK, 5, 20000);
	writel(0, i2s + I2S_RESET);
	writel(I2S_INT_RXDA_RAW | I2S_INT_RXFO_RAW | I2S_INT_RXFU_RAW, i2s + I2S_INT);
	if (rc) {
		pr_err("ky50_ai: RX reset timeout rx=%#x adc=%#x\n", status,
		       readl(adc + AUDIO_PHY_RXADC_STATUS));
		return rc;
	}
	desc = dmaengine_prep_dma_cyclic(c->rx, c->dma, RING, PERIOD,
					DMA_DEV_TO_MEM, DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (IS_ERR_OR_NULL(desc))
		return desc ? PTR_ERR(desc) : -ENOMEM;
	rc = dma_submit_error(dmaengine_submit(desc));
	if (rc) {
		dmaengine_terminate_sync(c->rx);
		return rc;
	}
	c->prev_ack = readl(i2s + DMA_ACK_COUNT);
	dma_async_issue_pending(c->rx);
	c->start = ktime_get();
	writel(I2S_ON, i2s + I2S_ENABLE);
	return 0;
}

static void disable_input(struct capture *c)
{
	writel(I2S_OFF, c->i2s + I2S_ENABLE);
	writel(0, c->adc + AUDIO_PHY_RXADC_CTRL0);
}

/* Shut the ADC off even if the UI stalls or the owner stops reading. */
static void time_limit(struct work_struct *work)
{
	struct capture *c = container_of(to_delayed_work(work), struct capture, timeout);

	mutex_lock(&c->lock);
	disable_input(c);
	c->expired = true;
	mutex_unlock(&c->lock);
}

static void restore(struct capture *c)
{
	int i;

	disable_input(c);
	reset_adc(c);
	for (i = 0; i < ARRAY_SIZE(adc_regs); i++)
		writel(c->saved_adc[i], c->adc + adc_regs[i]);
	for (i = 0; i < ARRAY_SIZE(i2s_regs); i++)
		writel(c->saved_i2s[i], c->i2s + i2s_regs[i]);
	for (i = 0; i < 2; i++)
		modify(c->mux + 4 * i, 7, c->pins[i]);
}

static void free_capture(struct capture *c)
{
	int i;

	if (c->ring) {
		memzero_explicit(c->ring, RING);
		dma_free_coherent(c->rx->device->dev, RING, c->ring, c->dma);
	}
	if (!IS_ERR_OR_NULL(c->rx))
		dma_release_channel(c->rx);
	for (i = 0; i < 2; i++)
		if (!IS_ERR_OR_NULL(c->pad[i]))
			gpiochip_free_own_desc(c->pad[i]);
	if (!IS_ERR_OR_NULL(c->aud))
		clk_put(c->aud);
	if (!IS_ERR_OR_NULL(c->apb))
		clk_put(c->apb);
	devres_release_group(c->dev, c);
	put_device(c->dev);
	kfree(c);
}

static int match_chip(struct gpio_chip *chip, void *label)
{
	return !strcmp(chip->label, label);
}

static int ai_open(struct inode *inode, struct file *file)
{
	struct of_phandle_args spec;
	struct gpio_chip *portc;
	struct capture *c;
	struct device *dev;
	struct dma_slave_config conf = {
		.direction = DMA_DEV_TO_MEM, .src_addr = I2S0_BASE + RX_RD_PORT_CH0,
		.src_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES, .src_maxburst = BURST,
	};
	int i, rc;

	if (file->f_mode & FMODE_WRITE)
		return -EINVAL;
	portc = gpiochip_find("3022000.gpio", match_chip);
	if (!portc)
		return -ENODEV;
	c = kzalloc(sizeof(*c), GFP_KERNEL);
	if (!c)
		return -ENOMEM;
	dev = bus_find_device_by_name(&platform_bus_type, NULL, "4100000.i2s");
	if (!dev || dev->driver || !devres_open_group(dev, c, GFP_KERNEL)) {
		put_device(dev);
		kfree(c);
		return -EBUSY;
	}
	c->dev = dev;
	rc = -EBUSY;
	if (!devm_request_mem_region(dev, I2S0_BASE, 0x100, "ky50-ai") ||
	    !devm_request_mem_region(dev, ADC_BASE, 0x100, "ky50-ai"))
		goto fail;
	rc = -ENOMEM;
	c->i2s = devm_ioremap(dev, I2S0_BASE, 0x100);
	c->adc = devm_ioremap(dev, ADC_BASE, 0x100);
	c->mux = devm_ioremap(dev, AINL_MUX, 8);
	c->reset = devm_ioremap(dev, 0x03003000, 4);
	if (!c->i2s || !c->adc || !c->mux || !c->reset)
		goto fail;
	for (i = 0; i < 2; i++) {
		c->pad[i] = gpiochip_request_own_desc(portc, 23 - i, "ky50-ai",
						     GPIO_ACTIVE_HIGH, GPIOD_ASIS);
		if (IS_ERR(c->pad[i])) {
			rc = PTR_ERR(c->pad[i]);
			goto fail;
		}
		c->pins[i] = readl(c->mux + 4 * i) & 7;
		rc = -EBUSY;
		if (gpiod_get_direction(c->pad[i]) != 1 || (c->pins[i] && c->pins[i] != 3))
			goto fail;
	}
	rc = of_parse_phandle_with_args(dev->of_node, "clocks", "#clock-cells", 0, &spec);
	if (rc)
		goto fail;
	spec.args[0] = CV184X_CLK_APB_I2S0;
	c->apb = of_clk_get_from_provider(&spec);
	of_node_put(spec.np);
	c->aud = of_clk_get(dev->of_node, 0);
	if (IS_ERR(c->aud) || IS_ERR(c->apb)) {
		rc = -ENODEV;
		goto fail;
	}
	c->rx = dma_request_chan(dev, "rx");
	if (IS_ERR(c->rx)) {
		rc = PTR_ERR(c->rx);
		goto fail;
	}
	rc = dmaengine_slave_config(c->rx, &conf);
	if (rc)
		goto fail;
	c->ring = dma_alloc_coherent(c->rx->device->dev, RING, &c->dma, GFP_KERNEL);
	if (!c->ring) {
		rc = -ENOMEM;
		goto fail;
	}
	rc = clk_prepare_enable(c->apb);
	if (rc)
		goto fail;
	c->old_rate = clk_get_rate(c->aud);
	rc = clk_set_rate(c->aud, FREQ_24576_MHZ);
	if (rc)
		goto apb_off;
	rc = clk_prepare_enable(c->aud);
	if (rc)
		goto rate;
	rc = -EBUSY;
	if (clk_get_rate(c->aud) < 24550000 || clk_get_rate(c->aud) > 24600000 ||
	    readl(c->i2s + I2S_ENABLE) || readl(c->adc + AUDIO_PHY_RXADC_CTRL0) ||
	    !(readl(c->reset) & BIT(RST_AUDADC)))
		goto clocks;
	for (i = 0; i < ARRAY_SIZE(i2s_regs); i++)
		c->saved_i2s[i] = readl(c->i2s + i2s_regs[i]);
	for (i = 0; i < ARRAY_SIZE(adc_regs); i++)
		c->saved_adc[i] = readl(c->adc + adc_regs[i]);
	rc = start_rx(c);
	if (!rc) {
		devres_close_group(dev, c);
		file->private_data = c;
		mutex_init(&c->lock);
		INIT_DELAYED_WORK(&c->timeout, time_limit);
		schedule_delayed_work(&c->timeout, 30 * HZ);
		return nonseekable_open(inode, file);
	}
	restore(c);
clocks:
	clk_disable_unprepare(c->aud);
rate:
	clk_set_rate(c->aud, c->old_rate);
apb_off:
	clk_disable_unprepare(c->apb);
fail:
	pr_err("ky50_ai: capture setup failed %d\n", rc);
	free_capture(c);
	return rc;
}

static int ai_close(struct inode *inode, struct file *file)
{
	struct capture *c = file->private_data;

	cancel_delayed_work_sync(&c->timeout);
	disable_input(c);
	dmaengine_terminate_sync(c->rx);
	restore(c);
	clk_disable_unprepare(c->aud);
	clk_set_rate(c->aud, c->old_rate);
	clk_disable_unprepare(c->apb);
	free_capture(c);
	return 0;
}

/* Read a whole period, leaving one ACK burst for the last DMA write.
 */
static ssize_t ai_read(struct file *file, char __user *buf, size_t count, loff_t *pos)
{
	struct capture *c = file->private_data;
	u32 ack, flags, ready;
	s64 elapsed;
	ssize_t rc;

	if (count < PERIOD)
		return -EINVAL;
	mutex_lock(&c->lock);
	ack = readl(c->i2s + DMA_ACK_COUNT);
	c->bursts += (u16)(ack - c->prev_ack);
	c->prev_ack = ack;
	ready = c->bursts / ACK_PER_PERIOD;
	elapsed = ktime_ms_delta(ktime_get(), c->start);
	flags = readl(c->i2s + I2S_INT);
	if (c->consumed >= (c->call ? (KY50_CALL_SECONDS + 2) * 50 : MAX_PERIODS))
		rc = 0;
	else if (flags & (I2S_INT_RXFO_RAW | I2S_INT_RXFU_RAW) ||
		 ready >= c->consumed + PERIODS - 1 || ready * 20 > elapsed + 120 ||
		 (!c->expired && elapsed > ready * 20 + 200)) {
		pr_err("ky50_ai: ms=%lld ack=%#x periods=%u/%u irq=%#x rx=%#x adc=%#x\n",
		       elapsed, ack, c->consumed, ready, flags, readl(c->i2s + RX_STATUS),
		       readl(c->adc + AUDIO_PHY_RXADC_STATUS));
		rc = -EPIPE;
	} else if (c->bursts <= (c->consumed + 1) * ACK_PER_PERIOD)
		rc = c->expired ? 0 : -EAGAIN;
	else {
		dma_rmb();
		rc = copy_to_user(buf, c->ring + c->consumed % PERIODS * PERIOD, PERIOD) ?
			-EFAULT : PERIOD;
		if (rc > 0)
			c->consumed++;
	}
	mutex_unlock(&c->lock);
	return rc;
}

/* Opt in before consuming the first DMA period. Both inputs share the
 * same ADC clock, so the right channel is a sample-synchronous AEC reference. */
static long ai_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct capture *c = file->private_data;
	int ret = -EBUSY;

	if (cmd != KY50_CALL_INPUT)
		return -ENOTTY;
	mutex_lock(&c->lock);
	if (!c->expired && !c->call && !c->consumed &&
	    ktime_ms_delta(ktime_get(), c->start) < 1000) {
		c->call = true;
		modify(c->adc + AUDIO_PHY_RXADC_ANA2, AUDIO_PHY_REG_MUTER_ON, 0);
		mod_delayed_work(system_wq, &c->timeout, (KY50_CALL_SECONDS + 2) * HZ);
		ret = 0;
	}
	mutex_unlock(&c->lock);
	return ret;
}

static const struct file_operations ai_fops = {
	.owner = THIS_MODULE, .open = ai_open, .read = ai_read, .unlocked_ioctl = ai_ioctl,
	.release = ai_close, .llseek = no_llseek,
};
static struct miscdevice ai = {
	.minor = MISC_DYNAMIC_MINOR, .name = "ky50-ai", .fops = &ai_fops, .mode = 0600,
};
module_misc_device(ai);
MODULE_LICENSE("GPL");
MODULE_VERSION("1.1");
MODULE_DESCRIPTION("KY50 CV1842HP J15 ADC / I2S0 factory microphone");
