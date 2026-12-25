// SPDX-License-Identifier: GPL-2.0
/*
 * msdead - Lesson 4: an ISR and a thread share data.
 * Reuses the msirq loopback node (GPIO17 -> jumper -> GPIO27, falling-edge IRQ).
 * A worker pinned to CPU0 (where GPIO IRQs land) updates pair {a,b}, which
 * must always be equal; the ISR checks and updates it too.
 *  mode 0: no lock                 -> ISR sees torn pairs
 *  mode 1: spin_lock in the thread -> ISR WOULD deadlock (detected, not hung)
 *  mode 2: spin_lock_irqsave       -> correct; ISR is delayed instead
 *  mode 3: real deadlock, needs really=1, freezes CPU0 -> power-cycle!
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/spinlock.h>
#include <linux/kthread.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/sched.h>

static int mode;
module_param(mode, int, 0444);
static bool really;
module_param(really, bool, 0444);
static int run_ms = 2000;
module_param(run_ms, int, 0444);
static int period_us = 500;		/* one edge every 500 us */
module_param(period_us, int, 0444);
static int hold_us = 5;			/* length of the critical section */
module_param(hold_us, int, 0444);

static const char * const mode_name[] = { "none", "spin_lock", "irqsave", "DEADLOCK" };

static DEFINE_SPINLOCK(lock);
static struct { u32 a, b; } pair;	/* invariant: a == b */
static int owner_cpu = -1;		/* which CPU holds 'lock' (mode 1) */

static struct gpio_desc *irq_gpio, *trig_gpio;
static int irq;
static ktime_t t_edge;
static DECLARE_COMPLETION(worker_done);

/* results: written only by the ISR (thread_loops only by the worker) */
static u64 n_irq, n_torn, n_would_deadlock, n_contended, lat_sum_ns, lat_max_ns;
static u64 thread_loops;

static void isr_update_pair(void)
{
	if (pair.a != pair.b)
		n_torn++;		/* we interrupted a half-finished update */
	pair.a++;
	pair.b++;
}

static irqreturn_t msdead_isr(int irq, void *data)
{
	s64 lat = ktime_to_ns(ktime_sub(ktime_get(), READ_ONCE(t_edge)));

	if (lat > 0) {
		lat_sum_ns += lat;
		if (lat > lat_max_ns)
			lat_max_ns = lat;
	}
	n_irq++;

	switch (mode) {
	case 0:					/* no lock at all */
		isr_update_pair();
		break;
	case 1:	/* what spin_lock() would do: the owner can only be the
		 * thread we interrupted (pinned to this CPU), so a failed
		 * trylock == a deadlock that spin_lock() would never leave */
		if (!spin_trylock(&lock)) {
			n_would_deadlock++;
			break;
		}
		isr_update_pair();
		spin_unlock(&lock);
		break;
	default:				/* modes 2 and 3 */
		spin_lock(&lock);		/* IRQs already off in an ISR */
		isr_update_pair();
		spin_unlock(&lock);
		break;
	}
	return IRQ_HANDLED;
}

static int worker_fn(void *unused)
{
	ktime_t end = ktime_add_ms(ktime_get(), run_ms);
	unsigned long flags;

	while (ktime_before(ktime_get(), end)) {
		switch (mode) {
		case 0:				/* deliberately unprotected */
			pair.a++;
			udelay(hold_us);
			pair.b++;
			break;
		case 1:
		case 3:
			spin_lock(&lock);	/* WRONG when an ISR takes it */
			WRITE_ONCE(owner_cpu, raw_smp_processor_id());
			pair.a++;
			udelay(hold_us);
			pair.b++;
			WRITE_ONCE(owner_cpu, -1);
			spin_unlock(&lock);
			break;
		case 2:
			spin_lock_irqsave(&lock, flags);	/* RIGHT */
			pair.a++;
			udelay(hold_us);
			pair.b++;
			spin_unlock_irqrestore(&lock, flags);
			break;
		}
		thread_loops++;
		cond_resched();
	}
	complete(&worker_done);

	set_current_state(TASK_INTERRUPTIBLE);
	while (!kthread_should_stop()) {
		schedule();
		set_current_state(TASK_INTERRUPTIBLE);
	}
	__set_current_state(TASK_RUNNING);
	return 0;
}

static int trig_fn(void *unused)
{
	while (!kthread_should_stop()) {
		gpiod_set_value_cansleep(trig_gpio, 1);		/* release */
		usleep_range(period_us / 2, period_us / 2 + 20);
		WRITE_ONCE(t_edge, ktime_get());
		gpiod_set_value_cansleep(trig_gpio, 0);		/* falling edge */
		usleep_range(period_us / 2, period_us / 2 + 20);
	}
	gpiod_set_value_cansleep(trig_gpio, 1);
	return 0;
}

static int msdead_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct task_struct *trig, *worker;
	int ret;

	if (mode < 0 || mode > 3 || hold_us < 1 || period_us < 100)
		return -EINVAL;
	if (mode == 3 && !really)
		return dev_err_probe(dev, -EPERM,
			"mode 3 freezes CPU0 - run 'sync' and load with really=1\n");

	irq_gpio = devm_gpiod_get(dev, "irq", GPIOD_IN);
	if (IS_ERR(irq_gpio))
		return dev_err_probe(dev, PTR_ERR(irq_gpio), "irq-gpios\n");
	trig_gpio = devm_gpiod_get(dev, "trig", GPIOD_OUT_HIGH);
	if (IS_ERR(trig_gpio))
		return dev_err_probe(dev, PTR_ERR(trig_gpio), "trig-gpios\n");
	irq = gpiod_to_irq(irq_gpio);
	if (irq < 0)
		return dev_err_probe(dev, irq, "gpiod_to_irq\n");

	ret = devm_request_irq(dev, irq, msdead_isr, IRQF_TRIGGER_FALLING,
			       "msdead", NULL);
	if (ret)
		return dev_err_probe(dev, ret, "request irq\n");

	trig = kthread_run(trig_fn, NULL, "msdead-trig");
	if (IS_ERR(trig))
		return PTR_ERR(trig);

	worker = kthread_create(worker_fn, NULL, "msdead-worker");
	if (IS_ERR(worker)) {
		kthread_stop(trig);
		return PTR_ERR(worker);
	}
	kthread_bind(worker, 0);	/* same CPU as the GPIO interrupt */
	wake_up_process(worker);

	wait_for_completion(&worker_done);	/* run_ms of collisions */
	kthread_stop(trig);			/* 1. stop the edges     */
	disable_irq(irq);			/* 2. wait for the ISR   */
	kthread_stop(worker);			/* 3. stop the worker    */

	dev_info(dev, "mode=%-9s hold=%dus irqs=%llu torn=%llu would_deadlock=%llu contended=%llu isr_lat avg/max=%llu/%llu us loops=%llu a=%u b=%u\n",
		 mode_name[mode], hold_us, n_irq, n_torn, n_would_deadlock,
		 n_contended, n_irq ? lat_sum_ns / n_irq / 1000 : 0,
		 lat_max_ns / 1000, thread_loops, pair.a, pair.b);
	return 0;
}

static void msdead_remove(struct platform_device *pdev) { }

static const struct of_device_id msdead_of_match[] = {
	{ .compatible = "manoj,msirq" },	/* reuse the msirq loopback node */
	{ }
};
MODULE_DEVICE_TABLE(of, msdead_of_match);

static struct platform_driver msdead_driver = {
	.probe  = msdead_probe,
	.remove = msdead_remove,
	.driver = {
		.name = "msdead",
		.of_match_table = msdead_of_match,
	},
};
module_platform_driver(msdead_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("ISR/thread shared data: none / spin_lock (deadlock) / spin_lock_irqsave");
