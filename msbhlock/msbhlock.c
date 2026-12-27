// SPDX-License-Identifier: GPL-2.0
/*
 * msbhlock - Lesson 6: data shared between a timer (softirq) and a kthread.
 *   mode=0  no lock              -> timer sees torn data
 *   mode=1  spin_lock (WRONG)    -> timer would deadlock (trylock counts it)
 *   mode=2  spin_lock_bh (RIGHT) -> no tear, no deadlock, timer just delayed
 * Worker and timer are both pinned to CPU0.
 */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include <linux/delay.h>
#include <linux/completion.h>

static int mode = 2;
module_param(mode, int, 0444);
static int hold_us = 2000;
module_param(hold_us, int, 0444);

static DEFINE_SPINLOCK(lk);
static struct { u64 a, b; } pair;		/* must always be equal */
static struct timer_list tmr;
static bool stopping;
static u64 loops, runs, torn, would_dl, max_gap_us, last_ns, not_cpu0, not_softirq;
static DECLARE_COMPLETION(done);
static const char * const names[] = { "none", "spin_lock", "spin_lock_bh" };

static void tmr_cb(struct timer_list *t)		/* softirq context, CPU0 */
{
	u64 now = ktime_get_ns();

	if (last_ns && (now - last_ns) / 1000 > max_gap_us)
		max_gap_us = (now - last_ns) / 1000;
	last_ns = now;
	runs++;
	if (smp_processor_id() != 0)
		not_cpu0++;
	if (!in_serving_softirq())
		not_softirq++;

	switch (mode) {
	case 0:
		if (READ_ONCE(pair.a) != READ_ONCE(pair.b))
			torn++;
		break;
	case 1:
		/* real code would call spin_lock() here and spin forever */
		if (!spin_trylock(&lk)) {
			would_dl++;
			break;
		}
		if (pair.a != pair.b)
			torn++;
		spin_unlock(&lk);
		break;
	case 2:
		spin_lock(&lk);		/* already in BH context: plain lock is enough */
		if (pair.a != pair.b)
			torn++;
		spin_unlock(&lk);
		break;
	}

	if (!READ_ONCE(stopping)) {
		tmr.expires = jiffies + 1;
		add_timer_on(&tmr, 0);
	}
}

static int worker(void *unused)			/* process context, CPU0 */
{
	u64 end = ktime_get_ns() + 2ULL * NSEC_PER_SEC;

	while (ktime_get_ns() < end) {
		if (mode == 1)
			spin_lock(&lk);
		else if (mode == 2)
			spin_lock_bh(&lk);

		WRITE_ONCE(pair.a, pair.a + 1);
		udelay(hold_us);			/* timer tick can arrive here */
		WRITE_ONCE(pair.b, pair.b + 1);

		if (mode == 1)
			spin_unlock(&lk);
		else if (mode == 2)
			spin_unlock_bh(&lk);	/* pending softirqs run HERE */

		loops++;
		udelay(200);
		cond_resched();
	}
	complete(&done);
	return 0;
}

static int __init msbhlock_init(void)
{
	struct task_struct *t;

	if (mode < 0 || mode > 2)
		return -EINVAL;

	t = kthread_create(worker, NULL, "msbhlock");
	if (IS_ERR(t))
		return PTR_ERR(t);
	kthread_bind(t, 0);

	timer_setup(&tmr, tmr_cb, 0);
	tmr.expires = jiffies + 1;
	add_timer_on(&tmr, 0);
	wake_up_process(t);

	wait_for_completion(&done);
	WRITE_ONCE(stopping, true);
	timer_delete_sync(&tmr);

	pr_info("msbhlock: mode=%s hold=%dus loops=%llu timer_runs=%llu torn=%llu would_deadlock=%llu max_gap=%lluus not_cpu0=%llu not_softirq=%llu\n",
		names[mode], hold_us, loops, runs, torn, would_dl, max_gap_us,
		not_cpu0, not_softirq);
	return 0;
}

static void __exit msbhlock_exit(void) { }

module_init(msbhlock_init);
module_exit(msbhlock_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("timer softirq vs kthread: none / spin_lock / spin_lock_bh");
