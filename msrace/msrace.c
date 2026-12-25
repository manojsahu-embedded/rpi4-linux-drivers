// SPDX-License-Identifier: GPL-2.0
/* msrace - show a race condition, then fix it with mutex / spinlock / atomic */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/atomic.h>
#include <linux/ktime.h>
#include <linux/cpumask.h>
#include <linux/sched.h>
#include <linux/completion.h>

static int mode;		/* 0 none, 1 mutex, 2 spinlock, 3 atomic */
module_param(mode, int, 0444);
MODULE_PARM_DESC(mode, "0=no lock 1=mutex 2=spinlock 3=atomic");
static int nthreads = 4;
module_param(nthreads, int, 0444);
static int iters = 1000000;
module_param(iters, int, 0444);

static const char * const mode_name[] = { "none", "mutex", "spinlock", "atomic" };

static int counter;			/* shared, NOT safe by itself */
static atomic_t acounter = ATOMIC_INIT(0);
static DEFINE_MUTEX(mlock);
static DEFINE_SPINLOCK(slock);
static struct completion done[8];

static int race_fn(void *arg)
{
	int id = (long)arg;
	int i;

	for (i = 0; i < iters; i++) {
		switch (mode) {
		case 0:			/* load, add, store: racy */
			WRITE_ONCE(counter, READ_ONCE(counter) + 1);
			break;
		case 1:
			mutex_lock(&mlock);
			WRITE_ONCE(counter, READ_ONCE(counter) + 1);
			mutex_unlock(&mlock);
			break;
		case 2:
			spin_lock(&slock);
			WRITE_ONCE(counter, READ_ONCE(counter) + 1);
			spin_unlock(&slock);
			break;
		case 3:
			atomic_inc(&acounter);
			break;
		}
		if (!(i & 0xffff))
			cond_resched();		/* be polite to other tasks */
	}
	complete(&done[id]);		/* tell init: my work is finished */
	
	/* work done: wait here until init calls kthread_stop() */
	set_current_state(TASK_INTERRUPTIBLE);
	while (!kthread_should_stop()) {
		schedule();
		set_current_state(TASK_INTERRUPTIBLE);
	}
	__set_current_state(TASK_RUNNING);
	return 0;
}

static int __init msrace_init(void)
{
	struct task_struct *t[8];
	long expected = (long)nthreads * iters, got;
	ktime_t t0;
	s64 us;
	int i, j;

	if (mode < 0 || mode > 3 || nthreads < 1 || nthreads > 8 || iters < 1)
		return -EINVAL;

	for (i = 0; i < nthreads; i++) {
		init_completion(&done[i]);
		t[i] = kthread_create(race_fn, (void *)(long)i, "msrace/%d", i);
		if (IS_ERR(t[i])) {
			for (j = 0; j < i; j++)
				kthread_stop(t[j]);
			return PTR_ERR(t[i]);
		}
		kthread_bind(t[i], i % num_online_cpus());	/* one per CPU */
	}

	t0 = ktime_get();
	for (i = 0; i < nthreads; i++)
		wake_up_process(t[i]);		/* start them all */
	for (i = 0; i < nthreads; i++)
		wait_for_completion(&done[i]);	/* every thread really ran */
	us = ktime_us_delta(ktime_get(), t0);
	for (i = 0; i < nthreads; i++)
		kthread_stop(t[i]);		/* now safe to stop them */
	
	got = (mode == 3) ? atomic_read(&acounter) : READ_ONCE(counter);
	pr_info("msrace: mode=%-8s threads=%d expected=%ld got=%ld lost=%ld time=%lld us\n",
		mode_name[mode], nthreads, expected, got, expected - got, us);
	return 0;
}

static void __exit msrace_exit(void) { }

module_init(msrace_init);
module_exit(msrace_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("Race condition demo: none / mutex / spinlock / atomic");
