// SPDX-License-Identifier: GPL-2.0
/* msoops - deliberate NULL pointer write to practise crash analysis */
#include <linux/module.h>

static int __init msoops_init(void)
{
	volatile int *p = NULL;

	pr_info("msoops: about to write to NULL\n");
	*p = 42;				/* line 10: Oops */
	return 0;
}
module_init(msoops_init);
MODULE_LICENSE("GPL");
