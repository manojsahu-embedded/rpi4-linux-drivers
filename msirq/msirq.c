// SPDX-License-Identifier: GPL-2.0
/*
 * msirq - top half vs bottom halves with a REAL GPIO interrupt.
 * A kthread pulls GPIO17 (open-drain) low; a jumper carries the edge to
 * GPIO27, whose falling-edge IRQ we handle. Because we know when we pulled
 * the line, we measure real edge->ISR latency, then the start latency of
 * the threaded IRQ, tasklet, BH workqueue, timer_list and workqueue.
 * Single-instance demo: state is static. Results are printed on unbind/rmmod.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/workqueue.h>
#include <linux/timer.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/sched.h>
#include <linux/string.h>

static int period_ms = 20;
module_param(period_ms, int, 0444);
static int nshots = 100;
module_param(nshots, int, 0444);

struct bh_stat {
	const char *name;
	const char *ctx;
	char comm[TASK_COMM_LEN];
	int cpu;
	bool irqs_off;
	u64 n, sum_ns, min_ns, max_ns;
};

enum { S_TOP, S_THREAD, S_TASKLET, S_BHWQ, S_TIMER, S_WQ, S_NUM };
static struct bh_stat st[S_NUM] = {
	[S_TOP]     = { .name = "top-half" },
	[S_THREAD]  = { .name = "threaded" },
	[S_TASKLET] = { .name = "tasklet" },
	[S_BHWQ]    = { .name = "bh-wq" },
	[S_TIMER]   = { .name = "timer" },
	[S_WQ]      = { .name = "workqueue" },
};

static struct gpio_desc *irq_gpio, *trig_gpio;
static int irq;
static struct task_struct *trig_task;
static struct tasklet_struct my_tasklet;
static struct work_struct bh_work, wq_work;
static struct timer_list my_timer;
static ktime_t t_edge;	/* kthread writes, top half reads */
static ktime_t t_irq;	/* top half writes, bottom halves read */

static const char *ctx_name(void)
{
	if (in_hardirq())
		return "hardirq";
	if (in_serving_softirq())
		return "softirq";
	if (in_task())
		return "task";
	return "other";
}

static void record(int idx, s64 lat_ns)
{
	struct bh_stat *s = &st[idx];

	if (!s->n) {
		s->ctx = ctx_name();
		s->cpu = raw_smp_processor_id();
		s->irqs_off = irqs_disabled();
		strscpy(s->comm, current->comm, sizeof(s->comm));
		s->min_ns = U64_MAX;
	}
	if (lat_ns < 0)
		lat_ns = 0;
	s->n++;
	s->sum_ns += lat_ns;
	s->min_ns = min_t(u64, s->min_ns, lat_ns);
	s->max_ns = max_t(u64, s->max_ns, lat_ns);
}

static s64 since_irq(void)
{
	return ktime_to_ns(ktime_sub(ktime_get(), READ_ONCE(t_irq)));
}

/* ---- bottom halves ---- */
static void tasklet_fn(struct tasklet_struct *t) { record(S_TASKLET, since_irq()); }
static void bh_work_fn(struct work_struct *w)    { record(S_BHWQ, since_irq()); }
static void timer_fn(struct timer_list *t)       { record(S_TIMER, since_irq()); }
static void wq_work_fn(struct work_struct *w)    { record(S_WQ, since_irq()); }

/* ---- top half: the real GPIO27 interrupt ---- */
static irqreturn_t msirq_top(int irq, void *data)
{
	ktime_t now = ktime_get();

	record(S_TOP, ktime_to_ns(ktime_sub(now, READ_ONCE(t_edge))));
	WRITE_ONCE(t_irq, now);

	tasklet_schedule(&my_tasklet);
	queue_work(system_bh_wq, &bh_work);
	mod_timer(&my_timer, jiffies);
	queue_work(system_wq, &wq_work);
	return IRQ_WAKE_THREAD;			/* also run msirq_thread() */
}

/* ---- threaded IRQ: its own kernel thread, may sleep ---- */
static irqreturn_t msirq_thread(int irq, void *data)
{
	record(S_THREAD, since_irq());
	return IRQ_HANDLED;
}

/* ---- edge generator: process context, so the _cansleep calls are fine ---- */
static int trig_fn(void *unused)
{
	int i;

	for (i = 0; i < nshots && !kthread_should_stop(); i++) {
		gpiod_set_value_cansleep(trig_gpio, 1);	/* release: pull-up -> high */
		msleep(period_ms / 2);
		WRITE_ONCE(t_edge, ktime_get());
		gpiod_set_value_cansleep(trig_gpio, 0);	/* pull low: falling edge */
		msleep(period_ms / 2);
	}
	gpiod_set_value_cansleep(trig_gpio, 1);

	set_current_state(TASK_INTERRUPTIBLE);
	while (!kthread_should_stop()) {
		schedule();
		set_current_state(TASK_INTERRUPTIBLE);
	}
	__set_current_state(TASK_RUNNING);
	return 0;
}

static int msirq_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	int ret;

	if (period_ms < 2 || nshots < 1)
		return -EINVAL;

	irq_gpio = devm_gpiod_get(dev, "irq", GPIOD_IN);
	if (IS_ERR(irq_gpio))
		return dev_err_probe(dev, PTR_ERR(irq_gpio), "irq-gpios\n");
	trig_gpio = devm_gpiod_get(dev, "trig", GPIOD_OUT_HIGH);	/* released */
	if (IS_ERR(trig_gpio))
		return dev_err_probe(dev, PTR_ERR(trig_gpio), "trig-gpios\n");
	irq = gpiod_to_irq(irq_gpio);
	if (irq < 0)
		return dev_err_probe(dev, irq, "gpiod_to_irq\n");

	tasklet_setup(&my_tasklet, tasklet_fn);
	INIT_WORK(&bh_work, bh_work_fn);
	INIT_WORK(&wq_work, wq_work_fn);
	timer_setup(&my_timer, timer_fn, 0);

	ret = devm_request_threaded_irq(dev, irq, msirq_top, msirq_thread,
					IRQF_TRIGGER_FALLING, "msirq", NULL);
	if (ret)
		return dev_err_probe(dev, ret, "request irq %d\n", irq);

	trig_task = kthread_run(trig_fn, NULL, "msirq-trig");
	if (IS_ERR(trig_task))
		return PTR_ERR(trig_task);

	dev_info(dev, "irq %d: %d edges every %d ms - rmmod to see results\n",
		 irq, nshots, period_ms);
	return 0;
}

static void msirq_remove(struct platform_device *pdev)
{
	int i;

	kthread_stop(trig_task);	/* 1. stop the edge source        */
	disable_irq(irq);		/* 2. wait for top half + thread  */
	tasklet_kill(&my_tasklet);	/* 3. then every other consumer   */
	cancel_work_sync(&bh_work);
	timer_delete_sync(&my_timer);
	cancel_work_sync(&wq_work);

	pr_info("msirq: %-9s %-7s irqoff cpu running-as       latency us min/avg/max (n)\n",
		"who", "context");
	for (i = 0; i < S_NUM; i++) {
		struct bh_stat *s = &st[i];

		if (!s->n) {
			pr_info("msirq: %-9s never ran\n", s->name);
			continue;
		}
		pr_info("msirq: %-9s %-7s %-6d %-3d %-16s %llu/%llu/%llu (%llu)\n",
			s->name, s->ctx, s->irqs_off, s->cpu, s->comm,
			s->min_ns / 1000, s->sum_ns / s->n / 1000,
			s->max_ns / 1000, s->n);
	}
}

static const struct of_device_id msirq_of_match[] = {
	{ .compatible = "manoj,msirq" },
	{ }
};
MODULE_DEVICE_TABLE(of, msirq_of_match);

static struct platform_driver msirq_driver = {
	.probe  = msirq_probe,
	.remove = msirq_remove,
	.driver = {
		.name = "msirq",
		.of_match_table = msirq_of_match,
	},
};
module_platform_driver(msirq_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("Real GPIO IRQ: top half vs threaded IRQ / tasklet / BH wq / timer / workqueue");
