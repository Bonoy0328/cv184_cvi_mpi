// SPDX-License-Identifier: GPL-2.0
/*
 * KY50 V1.0, CV1842HP, LCD_RST on K13 or LCD disconnected, no ASoC.
 * One blocking prompt per write, or continuous K13 streaming via ioctl.
 * Use the SDK plat_i2s.c / codec_dac.c settings and the DT's TX DMA channel.
 * Never register a sound card, claim the ADC or change the boot configuration.
 */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/machine.h>
#include <linux/gpio/consumer.h>
#include <linux/iopoll.h>
#include <linux/kfifo.h>
#include <linux/workqueue.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/sched/signal.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <dt-bindings/clock/cv184x-clock.h>
#include <dt-bindings/reset/cv184x-resets.h>
#include "plat_i2s.h"
#include "plat_i2s_subsys.h"
#include "codec_common.h"
#include "ky50_stream.h"
#include "ao_start.h"

#define I2S3_BASE  0x04130000
#define DAC_BASE   0x0300a000
#define SUB_BASE   0x04108000
#define FMUX_BASE  0x03001000
#define SPK_EN     0x03c
#define AOUTL      0x1c8
#define AOUTR      0x1cc
#define PERIOD     (AO_ACKS_PER_PERIOD * AO_BURST_FRAMES * 4)
#define PERIODS    8
#define RING_SIZE  (PERIOD * PERIODS)
#define BURST      AO_BURST_FRAMES
#define LEAD       60
#define TAIL       15
#define STREAM_QUEUE (128 * 1024)

struct ao_client {
	struct mutex writer;
	struct work_struct work;
	wait_queue_head_t space;
	struct kfifo queue;
	void *data;
	bool eof, cancel, done, call;
	int result;
	struct ky50_stream_stats stats;
};

static unsigned int volume = 32;
module_param(volume, uint, 0444);
MODULE_PARM_DESC(volume, "KY50 DAC gain 1..32");

static DEFINE_MUTEX(play_lock);
static bool k13;
static struct gpio_desc *audio_c25;
module_param(k13, bool, 0444);
MODULE_PARM_DESC(k13, "LCD reset rewired to K13, keep C24/C25 in DAC mode");
static struct device *i2s_dev;
static struct dma_chan *tx;
static dma_addr_t ring_dma;
static u8 *ring;
static struct clk *aud, *apb;
static void __iomem *i2s, *dac, *sub, *mux, *gpio_c, *reset;
static struct gpio_chip *portc;
static struct gpio_desc *shutdown_pin;

static const u16 i2s_regs[] = {
	BLK_MODE_SETTING, FRAME_SETTING, SLOT_SETTING1, SLOT_SETTING2,
	DATA_FORMAT, I2S_INT_EN, FIFO_THRESHOLD, I2S_CLK_CTRL1, I2S_CLK_CTRL0,
};
static const u16 dac_regs[] = {
	AUDIO_PHY_TXDAC_CTRL1, AUDIO_PHY_TXDAC_AFE0, AUDIO_PHY_TXDAC_AFE1,
	AUDIO_PHY_TXDAC_ANA2,
};
static const u16 sub_regs[] = { SCLK_IN_SEL, FS_IN_SEL, SDO_OUT_SEL };
static const u16 mux_regs[] = { SPK_EN, AOUTL, AOUTR };

static void save_regs(void __iomem *base, const u16 *regs, u32 *values, int n)
{
	int i;

	for (i = 0; i < n; i++)
		values[i] = readl(base + regs[i]);
}

static void restore_regs(void __iomem *base, const u16 *regs, const u32 *values, int n)
{
	int i;

	for (i = 0; i < n; i++)
		writel(values[i], base + regs[i]);
}

static void modify(void __iomem *addr, u32 mask, u32 val)
{
	writel((readl(addr) & ~mask) | (val & mask), addr);
}

/* Same reset_cntl field as codec_dac.c. The no-audio DT supplies no
 * standard resets phandle. Only pulse AUDDAC, while the amp is shut down. */
static void reset_dac(void)
{
	unsigned long flags;

	local_irq_save(flags);
	modify(reset, BIT(RST_AUDDAC), 0);
	modify(reset, BIT(RST_AUDDAC), BIT(RST_AUDDAC));
	local_irq_restore(flags);
}

static int route_outputs(void)
{
	modify(mux + AOUTL, 7, 0);
	modify(mux + AOUTR, 7, 0);
	return ((readl(mux + AOUTL) | readl(mux + AOUTR)) & 7) ? -EIO : 0;
}

static int setup_audio(void)
{
	u32 val;
	int i, ret;

	/* Route only I2S3. Leave all other serial ports and input pads alone. */
	for (i = 0; i < ARRAY_SIZE(sub_regs); i++)
		modify(sub + sub_regs[i], 0xf000, 0x7000);
	modify(mux + SPK_EN, 7, 3);
	if (route_outputs())
		return -EIO;

	writel(0, i2s + I2S_INT_EN);
	modify(i2s + BLK_MODE_SETTING, DMA_MODE_MASK | SAMPLE_EDGE_MASK | ROLE_MASK | TXRX_MODE_MASK,
	       HW_DMA_MODE | MASTER_MODE | TX_MODE | RX_SAMPLE_EDGE_P);
	writel(FRAME_LENGTH(32) | FS_ACT_LENGTH(16) | FS_OFFSET_1_BIT, i2s + FRAME_SETTING);
	writel(SLOT_NUM(2) | SLOT_SIZE(16) | DATA_SIZE(16), i2s + SLOT_SETTING1);
	writel(3, i2s + SLOT_SETTING2);
	writel(WORD_LEN_16, i2s + DATA_FORMAT);
	writel(RX_FIFO_THRESHOLD(7) | TX_FIFO_THRESHOLD(7) |
	       TX_FIFO_HIGH_THRESHOLD(31), i2s + FIFO_THRESHOLD);
	/* 24.576 MHz / 2 / 8 / 32 = 48000 stereo frames/s. */
	writel(MCLK_DIV(2) | BCLK_DIV(8), i2s + I2S_CLK_CTRL1);
	writel(AUD_ENABLE | MCLK_OUT_EN, i2s + I2S_CLK_CTRL0);
	modify(dac + AUDIO_PHY_TXDAC_CTRL1, AUDIO_PHY_REG_TXDAC_CIC_OPT_MASK, 0);
	modify(dac + AUDIO_PHY_TXDAC_AFE0, AUDIO_PHY_REG_TXDAC_INIT_DLY_CNT_MASK, 0x19);
	modify(dac + AUDIO_PHY_TXDAC_AFE1, AUDIO_PHY_REG_TXDAC_GAIN_UB_0_MASK |
	       AUDIO_PHY_REG_TXDAC_GAIN_UB_1_MASK, DAC_VOL_L(volume) | DAC_VOL_R(volume));
	modify(dac + AUDIO_PHY_TXDAC_ANA2, AUDIO_PHY_REG_DA_DEMR_TXDAC_OW_EN_MASK |
	       AUDIO_PHY_REG_DA_DEML_TXDAC_OW_EN_MASK, 0);

	writel(TX_FIFO_RESET_PULL_UP, i2s + FIFO_RESET);
	writel(0, i2s + FIFO_RESET);
	writel(I2S_RESET_TX_PULL_UP, i2s + I2S_RESET);
	ret = readl_poll_timeout(i2s + TX_STATUS, val, val & RESET_TX_SCLK, 1, 10000);
	writel(0, i2s + I2S_RESET);
	writel(I2S_INT_TXDA_RAW | I2S_INT_TXFO_RAW | I2S_INT_TXFU_RAW, i2s + I2S_INT);
	if (ret)
		pr_err("ky50_ao: I2S3 TX reset timeout, status=%#x\n", val);
	return ret;
}

/* The CVI DMA driver uses a circular descriptor list. The TX ACK counter
 * advances once per burst of eight 32-bit words. Refill only complete periods
 * behind that hardware position. LEAD and TAIL apply to legacy writes only.
 */
static int stream(const u8 *pcm, size_t len, struct ao_client *s)
{
	struct dma_async_tx_descriptor *desc;
	unsigned int end = s ? UINT_MAX : LEAD + DIV_ROUND_UP(len, PERIOD) + TAIL;
	unsigned int next = 0, active = 0, prompt_ready = 0;
	unsigned int filled = PERIODS, played = 0;
	u32 ack0, ack, flags, status, ctrl = readl(dac + AUDIO_PHY_TXDAC_CTRL0);
	ktime_t start;
	s64 ms;
	int rc = 0;
	bool amp_on = false;

	memset(ring, 0, RING_SIZE);
	desc = dmaengine_prep_dma_cyclic(tx, ring_dma, RING_SIZE, PERIOD,
					DMA_MEM_TO_DEV, DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (IS_ERR_OR_NULL(desc))
		return desc ? PTR_ERR(desc) : -ENOMEM;
	rc = dma_submit_error(dmaengine_submit(desc));
	if (rc)
		return rc;
	ack0 = readl(i2s + DMA_ACK_COUNT);
	dma_async_issue_pending(tx);
	start = ktime_get();
	writel(ctrl | AUDIO_PHY_REG_TXDAC_EN_ON | AUDIO_PHY_REG_I2S_RX_EN_ON,
	       dac + AUDIO_PHY_TXDAC_CTRL0);
	writel(I2S_ON, i2s + I2S_ENABLE);
	do {
		usleep_range(3000, 5000);
		ms = ktime_ms_delta(ktime_get(), start);
		ack = readl(i2s + DMA_ACK_COUNT) - ack0;
		played = ack / AO_ACKS_PER_PERIOD;
		flags = readl(i2s + I2S_INT);
		status = readl(dac + AUDIO_PHY_TXDAC_ANA3);
		if (signal_pending(current) || (s && READ_ONCE(s->cancel))) {
			rc = -EINTR;
			break;
		}
		if (played >= filled || flags & (I2S_INT_TXFO_RAW | I2S_INT_TXFU_RAW)) {
			rc = -EPIPE;
			break;
		}
		if (ms > played * AO_PERIOD_MS + 150 || played * AO_PERIOD_MS > ms + 150) {
			rc = -ETIMEDOUT;
			break;
		}
		if (!amp_on && played >= 10) {
			if ((status & 7) != 7) {
				rc = -EIO;
				break;
			}
			gpiod_set_raw_value(shutdown_pin, 0);
			amp_on = true;
			if (s && !s->call)
				prompt_ready = ao_prompt_ready(readl(i2s + DMA_ACK_COUNT) - ack0);
			pr_info("ky50_ao: I2S3 %lu Hz DAC=%#x gain=%u SPK_EN=%d mux=%u/%u\n",
				clk_get_rate(aud) / 512, status, volume, gpiod_get_raw_value(shutdown_pin),
				readl(mux + AOUTL) & 7, readl(mux + AOUTR) & 7);
		}
		while (filled < played + PERIODS) {
			u8 *dst = ring + (filled % PERIODS) * PERIOD;
			size_t pos = filled < LEAD ? len : (filled - LEAD) * PERIOD;
			size_t bytes = pos < len ? min_t(size_t, PERIOD, len - pos) : 0;

			if (bytes)
				memcpy(dst, pcm + pos, bytes);
			memset(dst + bytes, 0, PERIOD - bytes);
			dma_wmb();
			filled++;
		}
		if (s && end == UINT_MAX) {
			bool eof = smp_load_acquire(&s->eof);
			unsigned int queued = kfifo_len(&s->queue);

			/* DAC ready does not mean the LM4871 has settled. Keep DMA
			 * clocking silence until it is safe to schedule sample zero. */
			if (!next && (queued >= (s->call ? 2 : 6) * PERIOD || eof))
				next = ao_first_period(played, prompt_ready, s->call);
			if (next && next < played + 3) {
				s->stats.gaps += played + 3 - next;
				next = played + 3;
			}
			while (next && next < filled && queued && (queued >= PERIOD || eof)) {
				u8 *dst = ring + (next % PERIODS) * PERIOD;
				unsigned int n = kfifo_out(&s->queue, dst, min_t(unsigned int, queued, PERIOD));
				unsigned int i;

				if (!active)
					for (i = 0; i < n; i += 4)
						if (abs((int)*(s16 *)(dst + i)) > 64) {
							active = next;
							break;
						}
				dma_wmb();
				queued -= n;
				s->stats.frames += n / 4;
				next++;
				wake_up(&s->space);
			}
			if (eof && !queued)
				end = next + 4;
			if (ms > (s->call ? (KY50_CALL_SECONDS + 2) * 1000 : 70000) || (!next && ms > 8000)) {
				rc = -ETIMEDOUT;
				break;
			}
		}
		if (s && active && !s->stats.first_ns && played >= active)
			s->stats.first_ns = ktime_get_ns();
	} while (played < end);
	gpiod_set_raw_value(shutdown_pin, 1);
	usleep_range(2000, 3000);
	writel(I2S_OFF, i2s + I2S_ENABLE);
	writel(ctrl, dac + AUDIO_PHY_TXDAC_CTRL0);
	dmaengine_terminate_sync(tx);
	pr_info("ky50_ao: rc=%d ms=%lld periods=%u/%u ack=%u irq=%#x DAC=%#x shutdown=%d\n",
		rc, ms, played, end, ack, flags, status, gpiod_get_raw_value(shutdown_pin));
	return rc;
}

static int play(const u8 *pcm, size_t len, struct ao_client *s)
{
	u32 old_i2s[ARRAY_SIZE(i2s_regs)], old_dac[ARRAY_SIZE(dac_regs)];
	u32 old_sub[ARRAY_SIZE(sub_regs)], old_mux[ARRAY_SIZE(mux_regs)];
	unsigned long old_rate = clk_get_rate(aud);
	struct gpio_desc *c25;
	bool output, level;
	int rc;

	c25 = k13 ? audio_c25 :
		gpiochip_request_own_desc(portc, 25, "ky50-ao", GPIO_ACTIVE_HIGH, GPIOD_ASIS);
	if (IS_ERR(c25))
		return PTR_ERR(c25);
	output = !!(readl(gpio_c + 4) & BIT(25));
	level = !!(readl(gpio_c) & BIT(25)); /* output latch, not the analog input */
	rc = clk_prepare_enable(apb);
	if (rc)
		goto put_c25;
	rc = clk_set_rate(aud, FREQ_24576_MHZ);
	if (rc)
		goto apb_off;
	rc = clk_prepare_enable(aud);
	if (rc)
		goto rate;
	if (clk_get_rate(aud) < 24550000 || clk_get_rate(aud) > 24600000 ||
	    readl(i2s + I2S_ENABLE) || (readl(dac + AUDIO_PHY_TXDAC_CTRL0) & 3) ||
	    !(readl(reset) & BIT(RST_AUDDAC)) || gpiod_get_raw_value(shutdown_pin) != 1) {
		rc = -EBUSY;
		goto clocks;
	}
	save_regs(i2s, i2s_regs, old_i2s, ARRAY_SIZE(i2s_regs));
	save_regs(dac, dac_regs, old_dac, ARRAY_SIZE(dac_regs));
	save_regs(sub, sub_regs, old_sub, ARRAY_SIZE(sub_regs));
	save_regs(mux, mux_regs, old_mux, ARRAY_SIZE(mux_regs));
	rc = k13 ? 0 : gpiod_direction_input(c25);
	if (!rc) {
		reset_dac();
		rc = setup_audio();
		if (!rc)
			rc = stream(pcm, len, s);
		reset_dac();
	}
	restore_regs(dac, dac_regs, old_dac, ARRAY_SIZE(dac_regs));
	restore_regs(i2s, i2s_regs, old_i2s, ARRAY_SIZE(i2s_regs));
	restore_regs(sub, sub_regs, old_sub, ARRAY_SIZE(sub_regs));
	if (!k13 && output && gpiod_direction_output_raw(c25, level))
		rc = -EIO;
	/* K13 retains both DAC pads across successful and interrupted writes. */
	restore_regs(mux, mux_regs, old_mux, k13 ? 1 : ARRAY_SIZE(mux_regs));
clocks:
	clk_disable_unprepare(aud);
rate:
	if (clk_set_rate(aud, old_rate))
		rc = -EIO;
apb_off:
	clk_disable_unprepare(apb);
put_c25:
	if (!k13)
		gpiochip_free_own_desc(c25);
	return rc;
}

static void stream_work(struct work_struct *work)
{
	struct ao_client *s = container_of(work, struct ao_client, work);

	s->result = -EBUSY;
	if (mutex_trylock(&play_lock)) {
		s->result = play(NULL, 0, s);
		mutex_unlock(&play_lock);
	}
	smp_store_release(&s->done, true);
	wake_up(&s->space);
}

static int ao_open(struct inode *inode, struct file *file)
{
	struct ao_client *s = kzalloc(sizeof(*s), GFP_KERNEL);

	if (!s)
		return -ENOMEM;
	mutex_init(&s->writer);
	init_waitqueue_head(&s->space);
	INIT_WORK(&s->work, stream_work);
	file->private_data = s;
	return 0;
}

static int ao_close(struct inode *inode, struct file *file)
{
	struct ao_client *s = file->private_data;

	if (s->data) {
		WRITE_ONCE(s->cancel, true);
		flush_work(&s->work);
		kvfree(s->data);
	}
	kfree(s);
	return 0;
}

static long ao_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct ao_client *s = file->private_data;
	long rc = -ENOTTY;

	if (!k13 || !(file->f_mode & FMODE_WRITE))
		return -EPERM;
	if (mutex_lock_interruptible(&s->writer))
		return -EINTR;
	if ((cmd == KY50_STREAM_START || cmd == KY50_CALL_OUTPUT) && !s->data) {
		s->call = cmd == KY50_CALL_OUTPUT;
		s->data = kvmalloc(STREAM_QUEUE, GFP_KERNEL);
		rc = -ENOMEM;
		if (s->data) {
			kfifo_init(&s->queue, s->data, STREAM_QUEUE);
			queue_work(system_unbound_wq, &s->work);
			rc = 0;
		}
	} else if (cmd == KY50_STREAM_DRAIN && s->data) {
		smp_store_release(&s->eof, true);
		rc = wait_event_interruptible(s->space, smp_load_acquire(&s->done));
		if (!rc)
			rc = s->result;
		if (!rc && copy_to_user((void __user *)arg, &s->stats, sizeof(s->stats)))
			rc = -EFAULT;
	}
	mutex_unlock(&s->writer);
	return rc;
}

static ssize_t ao_write(struct file *file, const char __user *buf, size_t count, loff_t *off)
{
	struct ao_client *s = file->private_data;
	void *pcm;
	ssize_t rc;

	if (!count || count % 4 || count > 60 * 48000 * 4)
		return -EINVAL;
	if (mutex_lock_interruptible(&s->writer))
		return -EINTR;
	if (s->data) {
		unsigned int n;

		rc = -EPIPE;
		if (s->eof)
			goto out;
		rc = wait_event_interruptible(s->space, smp_load_acquire(&s->done) ||
					      kfifo_avail(&s->queue) >= 4);
		if (rc)
			goto out;
		if (smp_load_acquire(&s->done)) {
			rc = s->result ? s->result : -EPIPE;
			goto out;
		}
		rc = kfifo_from_user(&s->queue, buf, count, &n);
		if (!rc)
			rc = n;
		else
			WRITE_ONCE(s->cancel, true);
		goto out;
	}
	rc = -EBUSY;
	if (!mutex_trylock(&play_lock))
		goto out;
	pcm = vmemdup_user(buf, count);
	rc = IS_ERR(pcm) ? PTR_ERR(pcm) : play(pcm, count, NULL);
	if (!IS_ERR(pcm))
		kvfree(pcm);
	mutex_unlock(&play_lock);
	if (!rc)
		rc = count;
out:
	mutex_unlock(&s->writer);
	return rc;
}

static const struct file_operations ao_fops = {
	.owner = THIS_MODULE,
	.open = ao_open,
	.release = ao_close,
	.unlocked_ioctl = ao_ioctl,
	.write = ao_write,
	.llseek = no_llseek,
};
static struct miscdevice ao = {
	.minor = MISC_DYNAMIC_MINOR, .name = "ky50-ao", .fops = &ao_fops, .mode = 0600,
};

static int match_chip(struct gpio_chip *chip, void *label)
{
	return !strcmp(chip->label, label);
}

static void release_resources(void)
{
	if (!IS_ERR_OR_NULL(audio_c25))
		gpiochip_free_own_desc(audio_c25);
	if (ring)
		dma_free_coherent(tx->device->dev, RING_SIZE, ring, ring_dma);
	if (!IS_ERR_OR_NULL(tx))
		dma_release_channel(tx);
	if (!IS_ERR_OR_NULL(aud))
		clk_put(aud);
	if (!IS_ERR_OR_NULL(apb))
		clk_put(apb);
	devres_release_group(i2s_dev, &ao);
	put_device(i2s_dev);
}

static int __init ao_init(void)
{
	struct of_phandle_args spec;
	struct gpio_chip *porta;
	struct gpio_desc *c24;
	const char *speaker, *lineout;
	struct dma_slave_config conf = {
		.direction = DMA_MEM_TO_DEV,
		.dst_addr = I2S3_BASE + TX_WR_PORT_CH0,
		.dst_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES,
		.dst_maxburst = BURST,
	};
	int rc;

	if (volume < 1 || volume > 32)
		return -EINVAL;
	/* These two static GPIO hogs belong to the no-audio KY50 DT. Keep
	 * them requested. Only toggle the speaker's shutdown level during TX. */
	porta = gpiochip_find("3020000.gpio", match_chip);
	portc = gpiochip_find("3022000.gpio", match_chip);
	if (!porta || !portc)
		return -ENODEV;
	speaker = gpiochip_is_requested(porta, 15);
	lineout = gpiochip_is_requested(portc, 24);
	if (!speaker || strcmp(speaker, "ky50-speaker-shutdown") ||
	    !lineout || strcmp(lineout, "ky50-lineout-disabled"))
		return -ENODEV;
	shutdown_pin = gpio_to_desc(porta->base + 15);
	c24 = gpio_to_desc(portc->base + 24);
	if (!shutdown_pin || !c24 ||
	    gpiod_get_direction(shutdown_pin) != 0 || gpiod_get_direction(c24) != 1)
		return -ENODEV;
	i2s_dev = bus_find_device_by_name(&platform_bus_type, NULL, "4130000.i2s");
	if (!i2s_dev)
		return -ENODEV;
	if (i2s_dev->driver || !devres_open_group(i2s_dev, &ao, GFP_KERNEL)) {
		put_device(i2s_dev);
		return -EBUSY;
	}
	rc = -EBUSY;
	if (!devm_request_mem_region(i2s_dev, I2S3_BASE, 0x100, "ky50-ao") ||
	    !devm_request_mem_region(i2s_dev, DAC_BASE, 0x100, "ky50-ao") ||
	    !devm_request_mem_region(i2s_dev, SUB_BASE, 0x100, "ky50-ao"))
		goto fail;
	rc = -ENOMEM;
	i2s = devm_ioremap(i2s_dev, I2S3_BASE, 0x100);
	dac = devm_ioremap(i2s_dev, DAC_BASE, 0x100);
	sub = devm_ioremap(i2s_dev, SUB_BASE, 0x100);
	mux = devm_ioremap(i2s_dev, FMUX_BASE, 0x200);
	gpio_c = devm_ioremap(i2s_dev, 0x03022000, 8);
	reset = devm_ioremap(i2s_dev, 0x03003000, 4);
	if (!i2s || !dac || !sub || !mux || !gpio_c || !reset)
		goto fail;
	rc = of_parse_phandle_with_args(i2s_dev->of_node, "clocks", "#clock-cells", 0, &spec);
	if (rc)
		goto fail;
	spec.args[0] = CV184X_CLK_APB_I2S3;
	apb = of_clk_get_from_provider(&spec);
	of_node_put(spec.np);
	aud = of_clk_get(i2s_dev->of_node, 0);
	if (IS_ERR(aud) || IS_ERR(apb)) {
		rc = -ENODEV;
		goto fail;
	}
	tx = dma_request_chan(i2s_dev, "tx");
	if (IS_ERR(tx)) {
		rc = PTR_ERR(tx);
		goto fail;
	}
	rc = dmaengine_slave_config(tx, &conf);
	if (rc)
		goto fail;
	ring = dma_alloc_coherent(tx->device->dev, RING_SIZE, &ring_dma, GFP_KERNEL);
	if (!ring) {
		rc = -ENOMEM;
		goto fail;
	}
	if (k13) {
		/* Refuse to take a driven LCD reset or an unmuted amplifier.
		 * The legacy DT already reserves C24 as an input. */
		rc = -EBUSY;
		if ((readl(mux + 0x0c8) & 7) != 3 ||
		    (readl(gpio_c + 4) & (BIT(24) | BIT(25))) ||
		    gpiod_get_raw_value(shutdown_pin) != 1)
			goto fail;
		audio_c25 = gpiochip_request_own_desc(portc, 25, "ky50-ao",
						      GPIO_ACTIVE_HIGH, GPIOD_ASIS);
		if (IS_ERR(audio_c25)) {
			rc = PTR_ERR(audio_c25);
			goto fail;
		}
		rc = route_outputs();
		if (rc)
			goto fail;
		pr_info("ky50_ao: K13 idle C24/C25 mux=0/0 shutdown=1\n");
	}
	devres_close_group(i2s_dev, &ao);
	rc = misc_register(&ao);
	if (!rc)
		return 0;
fail:
	pr_err("ky50_ao: resource setup failed %d\n", rc);
	release_resources();
	return rc;
}

static void __exit ao_exit(void)
{
	misc_deregister(&ao);
	release_resources();
}

module_init(ao_init);
module_exit(ao_exit);
MODULE_LICENSE("GPL");
MODULE_VERSION("2.2");
MODULE_DESCRIPTION("KY50 CV1842HP I2S3 output test, requires free C24 and C25");
