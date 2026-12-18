#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/property.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/gpio/consumer.h>
#include <linux/kstrtox.h>

struct msplat_priv {
	struct miscdevice misc;
	struct device *dev;
	const char *label;
	char *buf;
	u32 buf_size;
	size_t data_len;
	struct gpio_desc *led;
	bool led_on;
	struct mutex lock;
};

/* caller holds p->lock */
static void msplat_set_led(struct msplat_priv *p, bool on)
{
	gpiod_set_value_cansleep(p->led, on);
	p->led_on = on;
}

/* ---------- /dev/msplat0 ---------- */

static ssize_t msplat_read(struct file *f, char __user *ubuf,
			   size_t count, loff_t *ppos)
{
	struct msplat_priv *p = container_of(f->private_data,
					     struct msplat_priv, misc);
	ssize_t ret;

	mutex_lock(&p->lock);
	ret = simple_read_from_buffer(ubuf, count, ppos, p->buf, p->data_len);
	mutex_unlock(&p->lock);
	return ret;
}

static ssize_t msplat_write(struct file *f, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	struct msplat_priv *p = container_of(f->private_data,
					     struct msplat_priv, misc);
	ssize_t ret;

	if (count > p->buf_size)
		count = p->buf_size;

	mutex_lock(&p->lock);
	if (copy_from_user(p->buf, ubuf, count)) {
		ret = -EFAULT;
		goto out;
	}
	p->data_len = count;

	/* "1..." switches the LED on, "0..." switches it off */
	if (count && (p->buf[0] == '1' || p->buf[0] == '0'))
		msplat_set_led(p, p->buf[0] == '1');

	ret = count;
out:
	mutex_unlock(&p->lock);
	return ret;
}

static const struct file_operations msplat_fops = {
	.owner = THIS_MODULE,
	.read  = msplat_read,
	.write = msplat_write,
};

/* ---------- sysfs: /sys/bus/platform/devices/msplat/led ---------- */

static ssize_t led_show(struct device *dev,
			struct device_attribute *attr, char *buf)
{
	struct msplat_priv *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", p->led_on);
}

static ssize_t led_store(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count)
{
	struct msplat_priv *p = dev_get_drvdata(dev);
	bool on;
	int ret;

	ret = kstrtobool(buf, &on);
	if (ret)
		return ret;

	mutex_lock(&p->lock);
	msplat_set_led(p, on);
	mutex_unlock(&p->lock);
	return count;
}
static DEVICE_ATTR_RW(led);

static struct attribute *msplat_attrs[] = {
	&dev_attr_led.attr,
	NULL
};
ATTRIBUTE_GROUPS(msplat);

/* ---------- probe / remove ---------- */

static int msplat_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct msplat_priv *p;
	int ret;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = dev;
	mutex_init(&p->lock);
	platform_set_drvdata(pdev, p);

	if (device_property_read_string(dev, "label", &p->label))
		p->label = dev_name(dev);
	if (device_property_read_u32(dev, "manoj,buffer-size", &p->buf_size))
		p->buf_size = 64;
	if (!p->buf_size || p->buf_size > PAGE_SIZE)
		return dev_err_probe(dev, -EINVAL,
				     "invalid buffer size %u\n", p->buf_size);

	p->buf = devm_kzalloc(dev, p->buf_size, GFP_KERNEL);
	if (!p->buf)
		return -ENOMEM;

	/* looks up "led-gpios" in DT, requests it, sets it as output, low */
	p->led = devm_gpiod_get(dev, "led", GPIOD_OUT_LOW);
	if (IS_ERR(p->led))
		return dev_err_probe(dev, PTR_ERR(p->led),
				     "failed to get led gpio\n");

	p->misc.minor  = MISC_DYNAMIC_MINOR;
	p->misc.name   = p->label;
	p->misc.fops   = &msplat_fops;
	p->misc.parent = dev;

	ret = misc_register(&p->misc);
	if (ret)
		return dev_err_probe(dev, ret, "misc_register failed\n");

	dev_info(dev, "probed: /dev/%s, buffer %u bytes, LED gpio ready\n",
		 p->label, p->buf_size);
	return 0;
}

static void msplat_remove(struct platform_device *pdev)
{
	struct msplat_priv *p = platform_get_drvdata(pdev);

	misc_deregister(&p->misc);
	mutex_lock(&p->lock);
	msplat_set_led(p, false);
	mutex_unlock(&p->lock);
	dev_info(&pdev->dev, "removed\n");
}

static const struct of_device_id msplat_of_match[] = {
	{ .compatible = "manoj,msplat" },
	{ }
};
MODULE_DEVICE_TABLE(of, msplat_of_match);

static struct platform_driver msplat_driver = {
	.probe  = msplat_probe,
	.remove = msplat_remove,
	.driver = {
		.name           = "msplat",
		.of_match_table = msplat_of_match,
		.dev_groups     = msplat_groups,
	},
};
module_platform_driver(msplat_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("DT-bound platform driver with misc device and GPIO LED");
