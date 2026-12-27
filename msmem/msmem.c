// SPDX-License-Identifier: GPL-2.0
/*
 * msmem - memory-bug lab for SLUB debug (slub_debug=FZPU), KASAN, kmemleak.
 *   bug=0  out-of-bounds write (1 byte past a 60-byte kmalloc)
 *   bug=1  use-after-free write
 *   bug=2  double free
 *   bug=3  leak: 'count' x 1000-byte objects, pointers dropped
 * Run bug=1 and bug=2 ONLY with slub_debug enabled (or KASAN).
 */
#include <linux/module.h>
#include <linux/slab.h>

static int bug = -1;
module_param(bug, int, 0444);
static int count = 3000;
module_param(count, int, 0444);

static noinline void msmem_oob(void)
{
	char *p = kmalloc(60, GFP_KERNEL);

	if (!p)
		return;
	pr_info("msmem: oob   p=%px size=60, writing p[60]\n", p);
	OPTIMIZER_HIDE_VAR(p);
	p[60] = 'X';				/* BUG: valid indexes are 0..59 */
	kfree(p);
}

static noinline void msmem_uaf(void)
{
	char *p = kmalloc(64, GFP_KERNEL);

	if (!p)
		return;
	kfree(p);
	pr_info("msmem: uaf   p=%px freed, writing p[0]\n", p);
	OPTIMIZER_HIDE_VAR(p);
	p[0] = 'U';				/* BUG: memory already freed */
}

static noinline void msmem_dfree(void)
{
	char *p = kmalloc(64, GFP_KERNEL);

	if (!p)
		return;
	pr_info("msmem: dfree p=%px kfree twice\n", p);
	kfree(p);
	OPTIMIZER_HIDE_VAR(p);
	kfree(p);				/* BUG: second free */
}

static noinline void msmem_leak(void)
{
	int i;

	for (i = 0; i < count; i++) {
		void *p = kmalloc(1000, GFP_KERNEL);	/* kmalloc-1k */

		OPTIMIZER_HIDE_VAR(p);		/* pointer dropped = leak */
	}
	pr_info("msmem: leak  %d x 1000 bytes in kmalloc-1k\n", count);
}

static int __init msmem_init(void)
{
	switch (bug) {
	case 0: msmem_oob();   break;
	case 1: msmem_uaf();   break;
	case 2: msmem_dfree(); break;
	case 3: msmem_leak();  break;
	default:
		pr_info("msmem: bug=0 oob, 1 uaf, 2 double free, 3 leak\n");
	}
	return 0;
}

static void __exit msmem_exit(void) { }

module_init(msmem_init);
module_exit(msmem_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("memory bug lab: oob, uaf, double free, leak");
