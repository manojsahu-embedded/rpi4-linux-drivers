// SPDX-License-Identifier: GPL-2.0
/* msabba - Lesson 5: ABBA deadlock with two mutexes. fix=1 uses one lock order. */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/mutex.h>
#include <linux/delay.h>

static bool fix;
module_param(fix, bool, 0444);

static DEFINE_MUTEX(lock_x);
static DEFINE_MUTEX(lock_y);
static struct task_struct *ta, *tb;

static int thread_a(void *unused)
{
	int i;

	for (i = 0; i < 5; i++) {
		mutex_lock(&lock_x);		/* A: X then Y */
		msleep(10);			/* widen the window */
		mutex_lock(&lock_y);
		pr_info("msabba: A got X+Y (%d)\n", i);
		mutex_unlock(&lock_y);
		mutex_unlock(&lock_x);
	}
	pr_info("msabba: A done\n");
	while (!kthread_should_stop())
		msleep(100);
	return 0;
}

static int thread_b(void *unused)
{
	int i;

	for (i = 0; i < 5; i++) {
		if (fix) {			/* RIGHT: same order as A */
			mutex_lock(&lock_x);
			msleep(10);
			mutex_lock(&lock_y);
		} else {			/* WRONG: opposite order  */
			mutex_lock(&lock_y);
			msleep(10);
			mutex_lock(&lock_x);
		}
		pr_info("msabba: B got both (%d)\n", i);
		mutex_unlock(&lock_x);
		mutex_unlock(&lock_y);
	}
	pr_info("msabba: B done\n");
	while (!kthread_should_stop())
		msleep(100);
	return 0;
}

static int __init msabba_init(void)
{
	ta = kthread_run(thread_a, NULL, "msabba-A");
	if (IS_ERR(ta))
		return PTR_ERR(ta);
	tb = kthread_run(thread_b, NULL, "msabba-B");
	if (IS_ERR(tb)) {
		kthread_stop(ta);
		return PTR_ERR(tb);
	}
	pr_info("msabba: started, fix=%d\n", fix);
	return 0;
}

static void __exit msabba_exit(void)
{
	kthread_stop(ta);
	kthread_stop(tb);
}

module_init(msabba_init);
module_exit(msabba_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ABBA deadlock demo: two mutexes, opposite order");
