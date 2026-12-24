// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/regmap.h>
#include <linux/interrupt.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/kfifo.h>
#include <linux/kstrtox.h>

#define MSADC_REG_CONV		0x00
#define MSADC_REG_CONFIG	0x01
#define MSADC_REG_LO_THRESH	0x02
#define MSADC_REG_HI_THRESH	0x03

#define MSADC_FIFO_SIZE		256
#define MSADC_NUM_RATES		8

/* per-chip data, selected by the DT compatible string */
struct msadc_chip {
	const char *name;
	unsigned int bits;				/* ADC resolution */
	unsigned int rates[MSADC_NUM_RATES];		/* SPS for DR code 0..7 */
};

static const struct msadc_chip ads1115_chip = {
	.name = "ADS1115", .bits = 16,
	.rates = { 8, 16, 32, 64, 128, 250, 475, 860 },
};

static const struct msadc_chip ads1015_chip = {
	.name = "ADS1015", .bits = 12,
	.rates = { 128, 250, 490, 920, 1600, 2400, 3300, 3300 },
};

struct msadc {
	struct device *dev;
	struct regmap *regmap;
	const struct msadc_chip *chip;
	struct miscdevice misc;
	struct mutex lock;		/* config + users */
	struct mutex read_lock;		/* one consumer at a time */
	unsigned int users;
	unsigned int channel;		/* 0..3: AINx vs GND */
	unsigned int dr;		/* DR code 0..7 */
	s16 latest;
	unsigned long samples;
	unsigned long overruns;
	wait_queue_head_t wq;
	DECLARE_KFIFO(fifo, s16, MSADC_FIFO_SIZE);
};

/*
 * CONFIG: OS=0 | MUX=100+ch (AINx vs GND) | PGA=001 (+-4.096 V)
 *         MODE=0 continuous / 1 power-down | DR | COMP_QUE=00 (ALERT active)
 */
static unsigned int msadc_cfg(struct msadc *p, bool run)
{
	return ((4 + p->channel) << 12) | (1 << 9) | ((run ? 0 : 1) << 8) | (p->dr << 5);
}

/* both chips left-justify to the same full scale: 1 LSB of the 16-bit value = 125 uV */
static int msadc_mv(s16 raw)
{
	return raw * 125 / 1000;
}

/* ---------- interrupt: one ALERT/RDY pulse per conversion ---------- */

static irqreturn_t msadc_irq_thread(int irq, void *data)
{
	struct msadc *p = data;
	unsigned int v;
	s16 raw;

	if (regmap_read(p->regmap, MSADC_REG_CONV, &v))	/* I2C: sleeps, so threaded */
		return IRQ_HANDLED;

	raw = (s16)v;
	WRITE_ONCE(p->latest, raw);
	WRITE_ONCE(p->samples, p->samples + 1);

	if (!kfifo_put(&p->fifo, raw))
		WRITE_ONCE(p->overruns, p->overruns + 1);

	wake_up_interruptible(&p->wq);
	return IRQ_HANDLED;
}

/* ---------- /dev/msadc ---------- */

static int msadc_open(struct inode *inode, struct file *f)
{
	struct msadc *p = container_of(f->private_data, struct msadc, misc);
	int ret = 0;

	mutex_lock(&p->lock);
	if (p->users == 0) {
		kfifo_reset(&p->fifo);
		ret = regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, true));
	}
	if (!ret)
		p->users++;
	mutex_unlock(&p->lock);

	return ret ? ret : stream_open(inode, f);
}

static int msadc_release(struct inode *inode, struct file *f)
{
	struct msadc *p = container_of(f->private_data, struct msadc, misc);

	mutex_lock(&p->lock);
	if (--p->users == 0)
		regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, false));
	mutex_unlock(&p->lock);
	return 0;
}

static ssize_t msadc_read(struct file *f, char __user *ubuf, size_t count, loff_t *ppos)
{
	struct msadc *p = container_of(f->private_data, struct msadc, misc);
	size_t max = min_t(size_t, count, 512), len = 0;
	char *kbuf;
	s16 raw;
	int ret;

	if (max < 12)
		return -EINVAL;

	if (mutex_lock_interruptible(&p->read_lock))
		return -ERESTARTSYS;

	while (kfifo_is_empty(&p->fifo)) {
		mutex_unlock(&p->read_lock);
		if (f->f_flags & O_NONBLOCK)
			return -EAGAIN;
		ret = wait_event_interruptible(p->wq, !kfifo_is_empty(&p->fifo));
		if (ret)
			return ret;
		if (mutex_lock_interruptible(&p->read_lock))
			return -ERESTARTSYS;
	}

	kbuf = kmalloc(max, GFP_KERNEL);
	if (!kbuf) {
		mutex_unlock(&p->read_lock);
		return -ENOMEM;
	}
	while (len + 12 <= max && kfifo_get(&p->fifo, &raw))
		len += scnprintf(kbuf + len, max - len, "%d\n", msadc_mv(raw));
	mutex_unlock(&p->read_lock);

	ret = copy_to_user(ubuf, kbuf, len) ? -EFAULT : len;
	kfree(kbuf);
	return ret;
}

static __poll_t msadc_poll(struct file *f, poll_table *wait)
{
	struct msadc *p = container_of(f->private_data, struct msadc, misc);

	poll_wait(f, &p->wq, wait);
	return kfifo_is_empty(&p->fifo) ? 0 : EPOLLIN | EPOLLRDNORM;
}

static const struct file_operations msadc_fops = {
	.owner   = THIS_MODULE,
	.open    = msadc_open,
	.release = msadc_release,
	.read    = msadc_read,
	.poll    = msadc_poll,
};

/* ---------- sysfs: /sys/bus/i2c/devices/1-0048/ ---------- */

static ssize_t chip_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct msadc *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s (%u-bit)\n", p->chip->name, p->chip->bits);
}
static DEVICE_ATTR_RO(chip);

static ssize_t channel_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct msadc *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", p->channel);
}

static ssize_t channel_store(struct device *dev, struct device_attribute *a,
			     const char *buf, size_t count)
{
	struct msadc *p = dev_get_drvdata(dev);
	unsigned int ch;
	int ret;

	ret = kstrtouint(buf, 0, &ch);
	if (ret)
		return ret;
	if (ch > 3)
		return -EINVAL;

	mutex_lock(&p->lock);
	p->channel = ch;
	if (p->users)
		ret = regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, true));
	mutex_unlock(&p->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(channel);

static ssize_t rate_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct msadc *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", p->chip->rates[p->dr]);
}

static ssize_t rate_store(struct device *dev, struct device_attribute *a,
			  const char *buf, size_t count)
{
	struct msadc *p = dev_get_drvdata(dev);
	unsigned int rate, i;
	int ret;

	ret = kstrtouint(buf, 0, &rate);
	if (ret)
		return ret;
	for (i = 0; i < MSADC_NUM_RATES; i++)
		if (p->chip->rates[i] == rate)
			break;
	if (i == MSADC_NUM_RATES)
		return -EINVAL;			/* see available_rates */

	mutex_lock(&p->lock);
	p->dr = i;
	if (p->users)
		ret = regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, true));
	mutex_unlock(&p->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(rate);

static ssize_t available_rates_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct msadc *p = dev_get_drvdata(dev);
	int i, len = 0;

	for (i = 0; i < MSADC_NUM_RATES; i++)
		if (i == 0 || p->chip->rates[i] != p->chip->rates[i - 1])
			len += sysfs_emit_at(buf, len, "%u ", p->chip->rates[i]);
	len += sysfs_emit_at(buf, len, "\n");
	return len;
}
static DEVICE_ATTR_RO(available_rates);

static ssize_t latest_mv_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct msadc *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", msadc_mv(READ_ONCE(p->latest)));
}
static DEVICE_ATTR_RO(latest_mv);

static ssize_t samples_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct msadc *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%lu\n", READ_ONCE(p->samples));
}
static DEVICE_ATTR_RO(samples);

static ssize_t overruns_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct msadc *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%lu\n", READ_ONCE(p->overruns));
}
static DEVICE_ATTR_RO(overruns);

static struct attribute *msadc_attrs[] = {
	&dev_attr_chip.attr,
	&dev_attr_channel.attr,
	&dev_attr_rate.attr,
	&dev_attr_available_rates.attr,
	&dev_attr_latest_mv.attr,
	&dev_attr_samples.attr,
	&dev_attr_overruns.attr,
	NULL
};
ATTRIBUTE_GROUPS(msadc);

/* ---------- probe / remove ---------- */

static const struct regmap_config msadc_regmap_cfg = {
	.reg_bits     = 8,
	.val_bits     = 16,
	.max_register = MSADC_REG_HI_THRESH,
};

static int msadc_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct msadc *p;
	unsigned int cfg, i;
	int ret;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = dev;

	p->chip = i2c_get_match_data(client);		/* from .data of the matching entry */
	if (!p->chip)
		return dev_err_probe(dev, -ENODEV, "unknown chip variant\n");

	p->channel = 0;
	p->dr = 0;
	for (i = 0; i < MSADC_NUM_RATES; i++)		/* default: 128 SPS on either chip */
		if (p->chip->rates[i] == 128)
			p->dr = i;

	mutex_init(&p->lock);
	mutex_init(&p->read_lock);
	init_waitqueue_head(&p->wq);
	INIT_KFIFO(p->fifo);
	i2c_set_clientdata(client, p);

	p->regmap = devm_regmap_init_i2c(client, &msadc_regmap_cfg);
	if (IS_ERR(p->regmap))
		return dev_err_probe(dev, PTR_ERR(p->regmap), "regmap init failed\n");

	ret = regmap_read(p->regmap, MSADC_REG_CONFIG, &cfg);
	if (ret)
		return dev_err_probe(dev, ret, "no response at 0x%02x\n", client->addr);

	/* ALERT/RDY as conversion-ready: Hi_thresh MSB = 1, Lo_thresh MSB = 0 */
	ret = regmap_write(p->regmap, MSADC_REG_HI_THRESH, 0x8000);
	if (!ret)
		ret = regmap_write(p->regmap, MSADC_REG_LO_THRESH, 0x0000);
	if (!ret)
		ret = regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, false));
	if (ret)
		return dev_err_probe(dev, ret, "configuration failed\n");

	if (client->irq < 0)
		return dev_err_probe(dev, client->irq, "IRQ not ready\n");
	if (client->irq == 0)
		return dev_err_probe(dev, -EINVAL, "no interrupt in device tree\n");

	ret = devm_request_threaded_irq(dev, client->irq, NULL, msadc_irq_thread,
					IRQF_ONESHOT, dev_name(dev), p);
	if (ret)
		return dev_err_probe(dev, ret, "request IRQ %d failed\n", client->irq);

	p->misc.minor  = MISC_DYNAMIC_MINOR;
	p->misc.name   = "msadc";
	p->misc.fops   = &msadc_fops;
	p->misc.parent = dev;
	ret = misc_register(&p->misc);
	if (ret)
		return dev_err_probe(dev, ret, "misc_register failed\n");

	dev_info(dev, "probed %s (%u-bit): /dev/msadc, irq %d, %u SPS\n",
		 p->chip->name, p->chip->bits, client->irq, p->chip->rates[p->dr]);
	return 0;
}

static void msadc_remove(struct i2c_client *client)
{
	struct msadc *p = i2c_get_clientdata(client);

	misc_deregister(&p->misc);
	regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, false));
}

static const struct of_device_id msadc_of_match[] = {
	{ .compatible = "manoj,msads1115", .data = &ads1115_chip },
	{ .compatible = "manoj,msads1015", .data = &ads1015_chip },
	{ }
};
MODULE_DEVICE_TABLE(of, msadc_of_match);

static const struct i2c_device_id msadc_id[] = {
	{ "msads1115", (kernel_ulong_t)&ads1115_chip },
	{ "msads1015", (kernel_ulong_t)&ads1015_chip },
	{ }
};
MODULE_DEVICE_TABLE(i2c, msadc_id);

static struct i2c_driver msadc_driver = {
	.driver = {
		.name           = "msadc",
		.of_match_table = msadc_of_match,
		.dev_groups     = msadc_groups,
	},
	.probe    = msadc_probe,
	.remove   = msadc_remove,
	.id_table = msadc_id,
};
module_i2c_driver(msadc_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("ADS1115/ADS1015 ADC: ALERT/RDY threaded IRQ, regmap, kfifo, blocking read and poll");
