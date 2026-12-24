// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>

#include "mschar_ioctl.h"

#define DEV_NAME "mschar"
#define BUF_SIZE 256

static dev_t devno;
static struct cdev ms_cdev;
static struct class *ms_class;
static char kbuf[BUF_SIZE];
static size_t data_len;
static DEFINE_MUTEX(ms_lock);

static int ms_open(struct inode *inode, struct file *f)
{
	pr_info("mschar: open\n");
	return 0;
}

static int ms_release(struct inode *inode, struct file *f)
{
	pr_info("mschar: release\n");
	return 0;
}

static ssize_t ms_read(struct file *f, char __user *ubuf,
		       size_t count, loff_t *ppos)
{
	ssize_t ret;

	mutex_lock(&ms_lock);
	if (*ppos >= data_len) {
		ret = 0;			/* EOF */
		goto out;
	}
	if (count > data_len - *ppos)
		count = data_len - *ppos;
	if (copy_to_user(ubuf, kbuf + *ppos, count)) {
		ret = -EFAULT;
		goto out;
	}
	*ppos += count;
	ret = count;
out:
	mutex_unlock(&ms_lock);
	return ret;
}

static ssize_t ms_write(struct file *f, const char __user *ubuf,
			size_t count, loff_t *ppos)
{
	ssize_t ret;

	if (count > BUF_SIZE)
		count = BUF_SIZE;
	mutex_lock(&ms_lock);
	if (copy_from_user(kbuf, ubuf, count)) {
		ret = -EFAULT;
		goto out;
	}
	data_len = count;		/* each write replaces the buffer */
	ret = count;
out:
	mutex_unlock(&ms_lock);
	return ret;
}

static long ms_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	unsigned int len;

	switch (cmd) {
	case MSCHAR_CLEAR:
		mutex_lock(&ms_lock);
		memset(kbuf, 0, BUF_SIZE);
		data_len = 0;
		mutex_unlock(&ms_lock);
		pr_info("mschar: buffer cleared\n");
		return 0;
	case MSCHAR_GET_LEN:
		mutex_lock(&ms_lock);
		len = data_len;
		mutex_unlock(&ms_lock);
		if (copy_to_user((unsigned int __user *)arg, &len, sizeof(len)))
			return -EFAULT;
		return 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations ms_fops = {
	.owner   = THIS_MODULE,
	.open    = ms_open,
	.release = ms_release,
	.read    = ms_read,
	.write   = ms_write,
	.unlocked_ioctl = ms_ioctl,
};

static int __init ms_init(void)
{
	struct device *dev;
	int ret;

	ret = alloc_chrdev_region(&devno, 0, 1, DEV_NAME);
	if (ret)
		return ret;

	cdev_init(&ms_cdev, &ms_fops);
	ms_cdev.owner = THIS_MODULE;
	ret = cdev_add(&ms_cdev, devno, 1);
	if (ret)
		goto err_unreg;

	ms_class = class_create(DEV_NAME);
	if (IS_ERR(ms_class)) {
		ret = PTR_ERR(ms_class);
		goto err_cdev;
	}

	dev = device_create(ms_class, NULL, devno, NULL, DEV_NAME);
	if (IS_ERR(dev)) {
		ret = PTR_ERR(dev);
		goto err_class;
	}

	pr_info("mschar: loaded, major=%d minor=%d\n",
		MAJOR(devno), MINOR(devno));
	return 0;

err_class:
	class_destroy(ms_class);
err_cdev:
	cdev_del(&ms_cdev);
err_unreg:
	unregister_chrdev_region(devno, 1);
	return ret;
}

static void __exit ms_exit(void)
{
	device_destroy(ms_class, devno);
	class_destroy(ms_class);
	cdev_del(&ms_cdev);
	unregister_chrdev_region(devno, 1);
	pr_info("mschar: unloaded\n");
}

module_init(ms_init);
module_exit(ms_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("Simple buffer character driver");
