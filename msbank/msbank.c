// SPDX-License-Identifier: GPL-2.0
/* msbank - exercise: two threads deposit into one balance. Add a mutex! */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/mutex.h>                /* TODO 1: include the mutex header */

static int balance;			/* shared by both threads */

static DEFINE_MUTEX(bank_lock);   	/* TODO 2: define a mutex here */

static struct completion done[2];

static int deposit_fn(void *arg)
{
	int id = (long)arg;
	int i, tmp;

	for (i = 0; i < 1000; i++) {
		mutex_lock(&bank_lock);	        /* TODO 3: lock here */
		tmp = balance;			/* 1. read           */
		usleep_range(10, 20);		/* 2. slow work (sleeps!) */
		balance = tmp + 1;		/* 3. write          */
		mutex_unlock(&bank_lock);       /* TODO 4: unlock here */
	}
	complete(&done[id]);
	while (!kthread_should_stop())
		msleep(10);
	return 0;
}

static int __init msbank_init(void)
{
	struct task_struct *t[2];
	int i;

	for (i = 0; i < 2; i++) {
		init_completion(&done[i]);
		t[i] = kthread_run(deposit_fn, (void *)(long)i, "msbank/%d", i);
		if (IS_ERR(t[i]))
			return PTR_ERR(t[i]);	/* (keeping it short) */
	}
	for (i = 0; i < 2; i++)
		wait_for_completion(&done[i]);
	for (i = 0; i < 2; i++)
		kthread_stop(t[i]);

	pr_info("msbank: expected=2000 balance=%d lost=%d\n",
		balance, 2000 - balance);
	return 0;
}

static void __exit msbank_exit(void) { }

module_init(msbank_init);
module_exit(msbank_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Exercise: protect a shared balance with a mutex");
