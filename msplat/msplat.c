// SPDX-License-Identifier: GPL-2.0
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
#include <linux/interrupt.h>
#include <linux/workqueue.h>
#include <linux/wait.h>
#include <linux/jiffies.h>
#include <linux/sched.h>
#include <linux/preempt.h>

static bool trace_ctx;
module_param(trace_ctx, bool, 0644);
MODULE_PARM_DESC(trace_ctx, "log execution context of ISR, work and read");

struct msplat_priv {
	struct miscdevice misc;
	struct device *dev;
	const char *label;

	struct gpio_desc *led;
	bool led_on;
	struct mutex lock;		/* protects LED state */

	struct gpio_desc *button;
	int irq;
	u32 debounce_ms;
	int btn_state;			/* last stable state, 1 = pressed */
	unsigned long press_count;
	wait_queue_head_t wq;
	struct delayed_work btn_work;
};

/* per-open state: each reader tracks which press it has already seen */
struct msplat_file {
	struct msplat_priv *p;
	unsigned long seen;
};

/* caller holds p->lock */
static void msplat_set_led(struct msplat_priv *p, bool on)
{
	gpiod_set_value_cansleep(p->led, on);
	p->led_on = on;
}

/* ---------- button: IRQ + debounce work ---------- */

static irqreturn_t msplat_btn_irq(int irq, void *data)
{
	struct msplat_priv *p = data;

	/* every edge restarts the timer; work runs once the line is stable */
	mod_delayed_work(system_wq, &p->btn_work,
			 msecs_to_jiffies(p->debounce_ms));
	if (trace_ctx)
		pr_info_ratelimited("msplat: ISR  hardirq=%d task=%d cpu=%d current=%s\n",
			!!in_hardirq(), !!in_task(), raw_smp_processor_id(), current->comm);
	return IRQ_HANDLED;
}

static void msplat_btn_work(struct work_struct *work)
{
	struct msplat_priv *p = container_of(to_delayed_work(work),
					     struct msplat_priv, btn_work);
	int pressed = gpiod_get_value_cansleep(p->button);
	if (trace_ctx)
		pr_info("msplat: WORK hardirq=%d task=%d cpu=%d current=%s\n",
			!!in_hardirq(), !!in_task(), raw_smp_processor_id(), current->comm);

	if (pressed < 0)
		return;

	if (pressed && !p->btn_state) {
		WRITE_ONCE(p->press_count, p->press_count + 1);
		wake_up_interruptible(&p->wq);
		dev_dbg(p->dev, "press %lu\n", p->press_count);
	}
	p->btn_state = pressed;
}

static void msplat_cancel_work(void *data)
{
	struct msplat_priv *p = data;

	cancel_delayed_work_sync(&p->btn_work);
}

/* ---------- /dev/msplat0 ---------- */

static int msplat_open(struct inode *inode, struct file *f)
{
	struct msplat_priv *p = container_of(f->private_data,
					     struct msplat_priv, misc);
	struct msplat_file *fp;

	fp = kzalloc(sizeof(*fp), GFP_KERNEL);
	if (!fp)
		return -ENOMEM;
	fp->p = p;
	fp->seen = READ_ONCE(p->press_count);
	f->private_data = fp;
	return stream_open(inode, f);
}

static int msplat_release(struct inode *inode, struct file *f)
{
	kfree(f->private_data);
	return 0;
}

static ssize_t msplat_read(struct file *f, char __user *ubuf,
			   size_t count, loff_t *ppos)
{
	struct msplat_file *fp = f->private_data;
	struct msplat_priv *p = fp->p;
	unsigned long cnt;
	char line[32];
	int len, ret;

	if (f->f_flags & O_NONBLOCK) {
		if (READ_ONCE(p->press_count) == fp->seen)
			return -EAGAIN;
	} else {
		ret = wait_event_interruptible(p->wq,
				READ_ONCE(p->press_count) != fp->seen);
		if (ret)
			return ret;		/* -ERESTARTSYS on Ctrl+C */
	}

	cnt = READ_ONCE(p->press_count);
	fp->seen = cnt;
	if (trace_ctx)
		pr_info("msplat: READ hardirq=%d task=%d cpu=%d current=%s pid=%d\n",
			!!in_hardirq(), !!in_task(), raw_smp_processor_id(), current->comm, current->pid);
	len = scnprintf(line, sizeof(line), "press %lu\n", cnt);
	if (count < len)
		return -EINVAL;
	if (copy_to_user(ubuf, line, len))
		return -EFAULT;
	return len;
}

static ssize_t msplat_write(struct file *f, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	struct msplat_file *fp = f->private_data;
	bool on;
	int ret;

	ret = kstrtobool_from_user(ubuf, count, &on);
	if (ret)
		return ret;

	mutex_lock(&fp->p->lock);
	msplat_set_led(fp->p, on);
	mutex_unlock(&fp->p->lock);
	return count;
}

static const struct file_operations msplat_fops = {
	.owner   = THIS_MODULE,
	.open    = msplat_open,
	.release = msplat_release,
	.read    = msplat_read,
	.write   = msplat_write,
};

/* ---------- sysfs ---------- */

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

static ssize_t press_count_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct msplat_priv *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%lu\n", READ_ONCE(p->press_count));
}
static DEVICE_ATTR_RO(press_count);

static struct attribute *msplat_attrs[] = {
	&dev_attr_led.attr,
	&dev_attr_press_count.attr,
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
	init_waitqueue_head(&p->wq);
	INIT_DELAYED_WORK(&p->btn_work, msplat_btn_work);
	platform_set_drvdata(pdev, p);

	if (device_property_read_string(dev, "label", &p->label))
		p->label = dev_name(dev);
	if (device_property_read_u32(dev, "debounce-interval", &p->debounce_ms))
		p->debounce_ms = 20;

	p->led = devm_gpiod_get(dev, "led", GPIOD_OUT_LOW);
	if (IS_ERR(p->led))
		return dev_err_probe(dev, PTR_ERR(p->led),
				     "failed to get led gpio\n");

	p->button = devm_gpiod_get(dev, "button", GPIOD_IN);
	if (IS_ERR(p->button))
		return dev_err_probe(dev, PTR_ERR(p->button),
				     "failed to get button gpio\n");

	p->btn_state = gpiod_get_value_cansleep(p->button);
	if (p->btn_state < 0)
		return dev_err_probe(dev, p->btn_state,
				     "failed to read button\n");

	/* devm runs in reverse: IRQ freed first, then work cancelled */
	ret = devm_add_action_or_reset(dev, msplat_cancel_work, p);
	if (ret)
		return ret;

	p->irq = gpiod_to_irq(p->button);
	if (p->irq < 0)
		return dev_err_probe(dev, p->irq, "button has no IRQ\n");

	ret = devm_request_irq(dev, p->irq, msplat_btn_irq,
			       IRQF_TRIGGER_RISING | IRQF_TRIGGER_FALLING,
			       dev_name(dev), p);
	if (ret)
		return dev_err_probe(dev, ret, "request_irq failed\n");

	p->misc.minor  = MISC_DYNAMIC_MINOR;
	p->misc.name   = p->label;
	p->misc.fops   = &msplat_fops;
	p->misc.parent = dev;

	ret = misc_register(&p->misc);
	if (ret)
		return dev_err_probe(dev, ret, "misc_register failed\n");

	dev_info(dev, "probed: /dev/%s, LED + button (irq %d, debounce %u ms)\n",
		 p->label, p->irq, p->debounce_ms);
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
MODULE_DESCRIPTION("DT-bound platform driver: GPIO LED + debounced button IRQ");
