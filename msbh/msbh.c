// SPDX-License-Identifier: GPL-2.0
/*
 * msbh - top half vs bottom halves.
 * An hrtimer is a fake device interrupt (hard IRQ context). Each "interrupt"
 * defers work to a tasklet, a BH workqueue, a timer_list and a workqueue.
 * We record the context each one runs in and its start latency.
 * Results are printed on rmmod (no printk in atomic context).
 */
#include <linux/module.h>
#include <linux/hrtimer.h>
#include <linux/interrupt.h>
#include <linux/workqueue.h>
#include <linux/timer.h>
#include <linux/ktime.h>
#include <linux/sched.h>
#include <linux/preempt.h>
#include <linux/string.h>

static int period_ms = 100;
module_param(period_ms, int, 0444);
static int nshots = 20;
module_param(nshots, int, 0444);

struct bh_stat {
	const char *name;
	const char *ctx;
	char comm[TASK_COMM_LEN];
	int cpu;
	bool irqs_off;
	u64 n, sum_ns, min_ns, max_ns;
};

enum { S_TOP, S_TASKLET, S_BHWQ, S_TIMER, S_WQ, S_NUM };
static struct bh_stat st[S_NUM] = {
	[S_TOP]     = { .name = "top-half" },
	[S_TASKLET] = { .name = "tasklet" },
	[S_BHWQ]    = { .name = "bh-wq" },
	[S_TIMER]   = { .name = "timer" },
	[S_WQ]      = { .name = "workqueue" },
};

static struct hrtimer fake_irq;
static struct tasklet_struct my_tasklet;
static struct work_struct bh_work, wq_work;
static struct timer_list my_timer;
static ktime_t t_irq;	/* one writer (top half), many readers: READ/WRITE_ONCE */
static int shots;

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

	if (!s->n) {			/* first call: remember where we ran */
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

/* ---- top half: the fake device interrupt ---- */
static enum hrtimer_restart fake_irq_fn(struct hrtimer *t)
{
	ktime_t now = ktime_get();

	/* top-half latency = how late the timer interrupt arrived */
	record(S_TOP, ktime_to_ns(ktime_sub(now, hrtimer_get_expires(t))));
	WRITE_ONCE(t_irq, now);

	tasklet_schedule(&my_tasklet);
	queue_work(system_bh_wq, &bh_work);
	mod_timer(&my_timer, jiffies);		/* at the next timer tick */
	queue_work(system_wq, &wq_work);

	if (++shots >= nshots)
		return HRTIMER_NORESTART;
	hrtimer_forward_now(t, ms_to_ktime(period_ms));
	return HRTIMER_RESTART;
}

static int __init msbh_init(void)
{
	if (period_ms < 1 || nshots < 1)
		return -EINVAL;

	tasklet_setup(&my_tasklet, tasklet_fn);
	INIT_WORK(&bh_work, bh_work_fn);
	INIT_WORK(&wq_work, wq_work_fn);
	timer_setup(&my_timer, timer_fn, 0);
	hrtimer_setup(&fake_irq, fake_irq_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	hrtimer_start(&fake_irq, ms_to_ktime(period_ms), HRTIMER_MODE_REL);

	pr_info("msbh: %d fake interrupts every %d ms - rmmod to see results\n",
		nshots, period_ms);
	return 0;
}

static void __exit msbh_exit(void)
{
	int i;

	hrtimer_cancel(&fake_irq);	/* 1. stop the source first ... */
	tasklet_kill(&my_tasklet);	/* 2. ... then every consumer   */
	cancel_work_sync(&bh_work);
	timer_delete_sync(&my_timer);
	cancel_work_sync(&wq_work);

	pr_info("msbh: %-9s %-7s irqoff cpu running-as       latency us min/avg/max (n)\n",
		"who", "context");
	for (i = 0; i < S_NUM; i++) {
		struct bh_stat *s = &st[i];

		if (!s->n) {
			pr_info("msbh: %-9s never ran\n", s->name);
			continue;
		}
		pr_info("msbh: %-9s %-7s %-6d %-3d %-16s %llu/%llu/%llu (%llu)\n",
			s->name, s->ctx, s->irqs_off, s->cpu, s->comm,
			s->min_ns / 1000, s->sum_ns / s->n / 1000,
			s->max_ns / 1000, s->n);
	}
}

module_init(msbh_init);
module_exit(msbh_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("Top half vs tasklet / BH workqueue / timer / workqueue");
