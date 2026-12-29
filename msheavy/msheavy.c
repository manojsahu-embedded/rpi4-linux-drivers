// SPDX-License-Identifier: GPL-2.0
/*
 * msheavy - a heavy kernel thread, with and without giving the CPU back.
 *
 *   mode=0  hog, preemption ON   (result depends on the kernel's preemption model)
 *   mode=1  hog, preemption OFF  (like holding a spinlock the whole time) -> soft lockup
 *   mode=2  same work in 10 ms chunks + cond_resched()                   -> no lockup
 *
 * The thread is bound to CPU 'cpu' (default 3, away from CPU0's IRQs) and
 * busy-works for 'secs' seconds, then prints how much time it gave to others.
 */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/sched.h>
#include <linux/cpumask.h>

static int mode;
module_param(mode, int, 0444);
MODULE_PARM_DESC(mode, "0=hog preempt on, 1=hog preempt off, 2=chunks+cond_resched");
static int secs = 30;
module_param(secs, int, 0444);
MODULE_PARM_DESC(secs, "seconds of work (1..60)");
static int cpu = 3;
module_param(cpu, int, 0444);
MODULE_PARM_DESC(cpu, "CPU to bind the thread to");

static struct task_struct *task;

static int heavy_fn(void *data)
{
	u64 start = ktime_get_ns();
	u64 end = start + (u64)secs * NSEC_PER_SEC;
	u64 t, prev = start, gap, max_gap = 0, elapsed;
	unsigned long chunks = 0;

	pr_info("msheavy: start mode=%d secs=%d on CPU%d\n",
		mode, secs, raw_smp_processor_id());

	if (mode == 1)
		preempt_disable();		/* BUG on purpose: nobody else may run here */

	while ((t = ktime_get_ns()) < end) {
		gap = t - prev;			/* one loop = 10 ms of work + time away */
		if (gap > max_gap)
			max_gap = gap;
		prev = t;

		if (mode == 2) {
			preempt_disable();	/* the chunk itself is short */
			mdelay(10);
			preempt_enable();
			cond_resched();		/* FIX: give the CPU back if someone waits */
		} else {
			mdelay(10);		/* busy-wait 10 ms, never yields */
		}
		chunks++;
	}

	if (mode == 1)
		preempt_enable();

	elapsed = (ktime_get_ns() - start) / NSEC_PER_MSEC;
	pr_info("msheavy: done mode=%d: %lu chunks x 10 ms in %llu ms, gave away ~%lld ms, max loop %llu ms\n",
		mode, chunks, elapsed, (s64)elapsed - (s64)chunks * 10,
		max_gap / NSEC_PER_MSEC);

	/* work done: sleep until rmmod calls kthread_stop() */
	while (!kthread_should_stop()) {
		set_current_state(TASK_INTERRUPTIBLE);
		if (!kthread_should_stop())
			schedule();
		__set_current_state(TASK_RUNNING);
	}
	return 0;
}

static int __init msheavy_init(void)
{
	if (mode < 0 || mode > 2 || secs < 1 || secs > 60)
		return -EINVAL;
	if (cpu < 0 || cpu >= nr_cpu_ids || !cpu_online(cpu))
		return -EINVAL;

	task = kthread_create(heavy_fn, NULL, "msheavy/%d", cpu);
	if (IS_ERR(task))
		return PTR_ERR(task);
	kthread_bind(task, cpu);
	wake_up_process(task);
	return 0;
}

static void __exit msheavy_exit(void)
{
	kthread_stop(task);
	pr_info("msheavy: unloaded\n");
}

module_init(msheavy_init);
module_exit(msheavy_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("Heavy kernel thread: hog vs cond_resched()");
