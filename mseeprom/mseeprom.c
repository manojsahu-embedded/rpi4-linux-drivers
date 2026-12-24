// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/property.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/log2.h>
#include <linux/string.h>
#include <linux/sched/signal.h>
#include "mseeprom_ioctl.h"

#define MS_MAX_XFER	256		/* bytes per read()/write() call */
#define MS_WRITE_TMO_MS	25		/* datasheet write cycle is 5 ms max */

struct mseeprom {
	struct i2c_client *client;
	struct miscdevice misc;
	struct mutex lock;		/* one transfer sequence at a time */
	u32 size;
	u32 pagesize;
	u8 *wbuf;			/* 2 address bytes + one page */
	unsigned int last_polls;	/* ACK polls needed by the last page write */
};

/* ---------- low level: I2C transfers ---------- */

/* set the 16-bit address (write), then read len bytes (repeated START) */
static int ms_read_chunk(struct mseeprom *ee, u16 off, u8 *buf, size_t len)
{
	u8 addr[2] = { off >> 8, off & 0xff };
	struct i2c_msg msgs[2] = {
		{ .addr = ee->client->addr, .flags = 0,        .len = 2,   .buf = addr },
		{ .addr = ee->client->addr, .flags = I2C_M_RD, .len = len, .buf = buf  },
	};
	int ret = i2c_transfer(ee->client->adapter, msgs, 2);

	if (ret == 2)
		return 0;
	return ret < 0 ? ret : -EIO;
}

/* write within ONE page, then ACK-poll until the internal write cycle ends */
static int ms_write_page(struct mseeprom *ee, u16 off, const u8 *data, size_t len)
{
	struct i2c_msg msg = {
		.addr = ee->client->addr, .flags = 0, .len = len + 2, .buf = ee->wbuf,
	};
	unsigned long timeout;
	unsigned int polls = 0;
	int ret;

	ee->wbuf[0] = off >> 8;
	ee->wbuf[1] = off & 0xff;
	memcpy(ee->wbuf + 2, data, len);

	ret = i2c_transfer(ee->client->adapter, &msg, 1);
	if (ret != 1)
		return ret < 0 ? ret : -EIO;

	/*
	 * While it programs the cells (up to 5 ms), the chip NACKs its own
	 * address. Poll with a 1-byte read until it ACKs again.
	 */
	timeout = jiffies + msecs_to_jiffies(MS_WRITE_TMO_MS);
	do {
		u8 dummy;
		struct i2c_msg poll = {
			.addr = ee->client->addr, .flags = I2C_M_RD, .len = 1, .buf = &dummy,
		};

		polls++;
		if (i2c_transfer(ee->client->adapter, &poll, 1) == 1) {
			ee->last_polls = polls;
			return 0;
		}
		usleep_range(500, 1000);
	} while (time_before(jiffies, timeout));

	dev_err(&ee->client->dev, "write cycle timeout at 0x%04x\n", off);
	return -ETIMEDOUT;
}

/* ---------- /dev/mseeprom ---------- */

static loff_t ms_llseek(struct file *f, loff_t off, int whence)
{
	struct mseeprom *ee = container_of(f->private_data, struct mseeprom, misc);

	return fixed_size_llseek(f, off, whence, ee->size);
}

static ssize_t ms_read(struct file *f, char __user *ubuf, size_t count, loff_t *ppos)
{
	struct mseeprom *ee = container_of(f->private_data, struct mseeprom, misc);
	loff_t pos = *ppos;
	size_t len;
	u8 *kbuf;
	int ret;

	if (pos >= ee->size)
		return 0;				/* EOF */
	len = min_t(size_t, count, ee->size - pos);
	len = min_t(size_t, len, MS_MAX_XFER);

	kbuf = kmalloc(len, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;

	mutex_lock(&ee->lock);
	ret = ms_read_chunk(ee, pos, kbuf, len);
	mutex_unlock(&ee->lock);

	if (!ret && copy_to_user(ubuf, kbuf, len))
		ret = -EFAULT;
	kfree(kbuf);
	if (ret)
		return ret;

	*ppos = pos + len;
	return len;
}

static ssize_t ms_write(struct file *f, const char __user *ubuf, size_t count, loff_t *ppos)
{
	struct mseeprom *ee = container_of(f->private_data, struct mseeprom, misc);
	loff_t pos = *ppos;
	size_t len, done = 0;
	u8 *kbuf;
	int ret = 0;

	if (pos >= ee->size)
		return count ? -ENOSPC : 0;
	len = min_t(size_t, count, ee->size - pos);
	len = min_t(size_t, len, MS_MAX_XFER);

	kbuf = memdup_user(ubuf, len);
	if (IS_ERR(kbuf))
		return PTR_ERR(kbuf);

	mutex_lock(&ee->lock);
	while (done < len) {
		u16 off = pos + done;
		size_t room = ee->pagesize - (off & (ee->pagesize - 1));	/* to page end */
		size_t chunk = min_t(size_t, len - done, room);

		ret = ms_write_page(ee, off, kbuf + done, chunk);
		if (ret)
			break;
		done += chunk;
	}
	mutex_unlock(&ee->lock);
	kfree(kbuf);

	if (done) {
		*ppos = pos + done;
		return done;
	}
	return ret;
}

static long ms_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	struct mseeprom *ee = container_of(f->private_data, struct mseeprom, misc);
	void __user *uarg = (void __user *)arg;

	switch (cmd) {
	case MSEE_GET_INFO: {
		struct msee_info info = { .size = ee->size, .pagesize = ee->pagesize };

		return copy_to_user(uarg, &info, sizeof(info)) ? -EFAULT : 0;
	}
	case MSEE_GET_POLLS:
		return put_user((__u32)READ_ONCE(ee->last_polls), (__u32 __user *)uarg);

	case MSEE_ERASE: {
		u8 *ff;
		u32 off;
		int ret = 0;

		if (!(f->f_mode & FMODE_WRITE))		/* opened read-only? */
			return -EBADF;

		ff = kmalloc(ee->pagesize, GFP_KERNEL);
		if (!ff)
			return -ENOMEM;
		memset(ff, 0xff, ee->pagesize);

		mutex_lock(&ee->lock);
		for (off = 0; off < ee->size; off += ee->pagesize) {
			if (fatal_signal_pending(current)) {	/* allow kill -9 during ~2 s erase */
				ret = -EINTR;
				break;
			}
			ret = ms_write_page(ee, off, ff, ee->pagesize);
			if (ret)
				break;
		}
		mutex_unlock(&ee->lock);
		kfree(ff);

		if (!ret)
			dev_info(&ee->client->dev, "erased %u bytes\n", ee->size);
		return ret;
	}
	default:
		return -ENOTTY;
	}
}

static const struct file_operations ms_fops = {
	.owner  = THIS_MODULE,
	.llseek = ms_llseek,
	.read   = ms_read,
	.write  = ms_write,
	.unlocked_ioctl = ms_ioctl,
	.compat_ioctl   = compat_ptr_ioctl,
};

/* ---------- sysfs ---------- */

static ssize_t size_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct mseeprom *ee = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", ee->size);
}
static DEVICE_ATTR_RO(size);

static ssize_t pagesize_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct mseeprom *ee = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", ee->pagesize);
}
static DEVICE_ATTR_RO(pagesize);

static ssize_t last_polls_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct mseeprom *ee = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", READ_ONCE(ee->last_polls));
}
static DEVICE_ATTR_RO(last_polls);

static struct attribute *ms_attrs[] = {
	&dev_attr_size.attr,
	&dev_attr_pagesize.attr,
	&dev_attr_last_polls.attr,
	NULL
};
ATTRIBUTE_GROUPS(ms);

/* ---------- probe / remove ---------- */

static int ms_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct mseeprom *ee;
	const char *label;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return dev_err_probe(dev, -EOPNOTSUPP, "adapter can't do plain I2C\n");

	ee = devm_kzalloc(dev, sizeof(*ee), GFP_KERNEL);
	if (!ee)
		return -ENOMEM;
	ee->client = client;
	mutex_init(&ee->lock);
	i2c_set_clientdata(client, ee);

	if (device_property_read_u32(dev, "size", &ee->size))
		ee->size = 32768;
	if (device_property_read_u32(dev, "pagesize", &ee->pagesize))
		ee->pagesize = 64;
	if (!ee->size || ee->size > 65536 ||
	    !is_power_of_2(ee->pagesize) || ee->pagesize > 256)
		return dev_err_probe(dev, -EINVAL, "bad size %u / pagesize %u\n",
				     ee->size, ee->pagesize);

	ee->wbuf = devm_kzalloc(dev, ee->pagesize + 2, GFP_KERNEL);
	if (!ee->wbuf)
		return -ENOMEM;

	if (device_property_read_string(dev, "label", &label))
		label = "mseeprom";

	/* is anybody there? a 1-byte current-address read must be ACKed */
	ret = i2c_smbus_read_byte(client);
	if (ret < 0)
		return dev_err_probe(dev, ret, "no ACK at 0x%02x\n", client->addr);

	ee->misc.minor  = MISC_DYNAMIC_MINOR;
	ee->misc.name   = label;
	ee->misc.fops   = &ms_fops;
	ee->misc.parent = dev;

	ret = misc_register(&ee->misc);
	if (ret)
		return dev_err_probe(dev, ret, "misc_register failed\n");

	dev_info(dev, "probed: /dev/%s, %u bytes, %u-byte pages\n",
		 label, ee->size, ee->pagesize);
	return 0;
}

static void ms_remove(struct i2c_client *client)
{
	struct mseeprom *ee = i2c_get_clientdata(client);

	misc_deregister(&ee->misc);
}

static const struct of_device_id ms_of_match[] = {
	{ .compatible = "manoj,ms24c256" },
	{ }
};
MODULE_DEVICE_TABLE(of, ms_of_match);

static const struct i2c_device_id ms_id[] = {
	{ "ms24c256", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ms_id);

static struct i2c_driver ms_driver = {
	.driver = {
		.name           = "mseeprom",
		.of_match_table = ms_of_match,
		.dev_groups     = ms_groups,
	},
	.probe    = ms_probe,
	.remove   = ms_remove,
	.id_table = ms_id,
};
module_i2c_driver(ms_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("AT24C256 I2C EEPROM driver: page writes, ACK polling, llseek");
