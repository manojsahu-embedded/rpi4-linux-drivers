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

#define MSADC_FIFO_SIZE		256	/* samples: 2 s at 128 SPS */

static const unsigned int msadc_rates[8] = { 8, 16, 32, 64, 128, 250, 475, 860 };

struct msadc {
	struct device *dev;
	struct regmap *regmap;
	struct miscdevice misc;
	struct mutex lock;		/* config + users */
	struct mutex read_lock;		/* one consumer at a time */
	unsigned int users;
	unsigned int channel;		/* 0..3: AINx vs GND */
	unsigned int dr;		/* index into msadc_rates */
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

static int msadc_mv(s16 raw)
{
	return raw * 125 / 1000;	/* +-4.096 V range: 1 LSB = 125 uV */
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

	if (!kfifo_put(&p->fifo, raw))			/* full: reader too slow */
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
	if (p->users == 0) {				/* first reader: start converting */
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
	if (--p->users == 0)				/* last reader: power down */
		regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, false));
	mutex_unlock(&p->lock);
	return 0;
}

/* returns whole lines, one per sample, in millivolts */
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
			return ret;				/* -ERESTARTSYS on Ctrl+C */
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

	return sysfs_emit(buf, "%u\n", msadc_rates[p->dr]);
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
	for (i = 0; i < ARRAY_SIZE(msadc_rates); i++)
		if (msadc_rates[i] == rate)
			break;
	if (i == ARRAY_SIZE(msadc_rates))
		return -EINVAL;				/* 8 16 32 64 128 250 475 860 */

	mutex_lock(&p->lock);
	p->dr = i;
	if (p->users)
		ret = regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, true));
	mutex_unlock(&p->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(rate);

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
	&dev_attr_channel.attr,
	&dev_attr_rate.attr,
	&dev_attr_latest_mv.attr,
	&dev_attr_samples.attr,
	&dev_attr_overruns.attr,
	NULL
};
ATTRIBUTE_GROUPS(msadc);

/* ---------- probe / remove ---------- */

static const struct regmap_config msadc_regmap_cfg = {
	.reg_bits     = 8,
	.val_bits     = 16,			/* big-endian on the wire, as the chip wants */
	.max_register = MSADC_REG_HI_THRESH,
};

static int msadc_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct msadc *p;
	unsigned int cfg;
	int ret;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = dev;
	p->channel = 0;
	p->dr = 4;				/* 128 SPS */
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

	/* NULL primary handler: kernel masks the line and wakes our thread */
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

	dev_info(dev, "probed: /dev/msadc, irq %d (ALERT/RDY), power-on config 0x%04x\n",
		 client->irq, cfg);
	return 0;
}

static void msadc_remove(struct i2c_client *client)
{
	struct msadc *p = i2c_get_clientdata(client);

	misc_deregister(&p->misc);
	regmap_write(p->regmap, MSADC_REG_CONFIG, msadc_cfg(p, false));
}

static const struct of_device_id msadc_of_match[] = {
	{ .compatible = "manoj,msads1115" },
	{ }
};
MODULE_DEVICE_TABLE(of, msadc_of_match);

static const struct i2c_device_id msadc_id[] = {
	{ "msads1115", 0 },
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
MODULE_DESCRIPTION("ADS1115 ADC: ALERT/RDY threaded IRQ, regmap, kfifo, blocking read and poll");
