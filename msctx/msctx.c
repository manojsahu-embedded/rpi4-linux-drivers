// SPDX-License-Identifier: GPL-2.0
/*
 * msctx - Lesson 1b: what does an interrupt save, and what did it interrupt?
 * Reuses the msirq loopback node (GPIO17 -> jumper -> GPIO27).
 * In the ISR, get_irq_regs() = the pt_regs saved at exception entry.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/sched.h>
#include <linux/sched/task_stack.h>
#include <linux/string.h>
#include <asm/irq_regs.h>
#include <asm/ptrace.h>
#include <asm/stack_pointer.h>

static bool dump;			/* dump_stack() on the first IRQ */
module_param(dump, bool, 0444);
static int nshots = 12;
module_param(nshots, int, 0444);

struct sample {
	u64 pc, sp, pstate;
	bool user, regs_on_task_stack, isr_on_task_stack;
	int cpu;
	char comm[TASK_COMM_LEN];
};
static struct sample smp[32];
static int nsmp;

static struct gpio_desc *irq_gpio, *trig_gpio;
static int irq;
static struct task_struct *trig;

static bool on_task_stack_of_current(unsigned long addr)
{
	unsigned long base = (unsigned long)task_stack_page(current);

	return addr - base < THREAD_SIZE;
}

static irqreturn_t msctx_isr(int irq, void *data)
{
	struct pt_regs *regs = get_irq_regs();	/* saved at exception entry */
	struct sample *s;

	if (dump && nsmp == 0)
		dump_stack();			/* once: see the entry path */

	if (!regs || nsmp >= ARRAY_SIZE(smp))
		return IRQ_HANDLED;

	s = &smp[nsmp++];
	s->pc = instruction_pointer(regs);	/* where the code was stopped */
	s->sp = regs->sp;
	s->pstate = regs->pstate;
	s->user = user_mode(regs);
	s->regs_on_task_stack = on_task_stack_of_current((unsigned long)regs);
	s->isr_on_task_stack = on_task_stack_of_current(current_stack_pointer);
	s->cpu = raw_smp_processor_id();
	strscpy(s->comm, current->comm, sizeof(s->comm));
	return IRQ_HANDLED;
}

static int trig_fn(void *unused)
{
	int i;

	for (i = 0; i < nshots && !kthread_should_stop(); i++) {
		gpiod_set_value_cansleep(trig_gpio, 1);
		usleep_range(25000, 26000);
		gpiod_set_value_cansleep(trig_gpio, 0);	/* falling edge -> IRQ */
		usleep_range(25000, 26000);
	}
	while (!kthread_should_stop())
		msleep(20);
	return 0;
}

static int msctx_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	int ret;

	irq_gpio = devm_gpiod_get(dev, "irq", GPIOD_IN);
	if (IS_ERR(irq_gpio))
		return dev_err_probe(dev, PTR_ERR(irq_gpio), "irq-gpios\n");
	trig_gpio = devm_gpiod_get(dev, "trig", GPIOD_OUT_HIGH);
	if (IS_ERR(trig_gpio))
		return dev_err_probe(dev, PTR_ERR(trig_gpio), "trig-gpios\n");
	irq = gpiod_to_irq(irq_gpio);
	if (irq < 0)
		return irq;

	ret = devm_request_irq(dev, irq, msctx_isr, IRQF_TRIGGER_FALLING,
			       "msctx", NULL);
	if (ret)
		return ret;

	trig = kthread_create(trig_fn, NULL, "msctx-trig");
	if (IS_ERR(trig))
		return PTR_ERR(trig);
	kthread_bind(trig, 1);		/* trigger on CPU1, IRQ lands on CPU0 */
	wake_up_process(trig);
	dev_info(dev, "irq %d: %d edges - rmmod to see results\n", irq, nshots);
	return 0;
}

static void msctx_remove(struct platform_device *pdev)
{
	int i;

	kthread_stop(trig);
	disable_irq(irq);

	pr_info("msctx: # cpu task             mode pc (interrupted)                  pstate     regs@task-stack isr-sp@task-stack\n");
	for (i = 0; i < nsmp; i++) {
		struct sample *s = &smp[i];

		if (s->user)
			pr_info("msctx: %-2d %d  %-16s EL0  0x%-30llx 0x%08llx %d %d\n",
				i, s->cpu, s->comm, s->pc, s->pstate,
				s->regs_on_task_stack, s->isr_on_task_stack);
		else
			pr_info("msctx: %-2d %d  %-16s EL1  %-32pS 0x%08llx %d %d\n",
				i, s->cpu, s->comm, (void *)s->pc, s->pstate,
				s->regs_on_task_stack, s->isr_on_task_stack);
	}
}

static const struct of_device_id msctx_of_match[] = {
	{ .compatible = "manoj,msirq" },	/* reuse the msirq loopback node */
	{ }
};
MODULE_DEVICE_TABLE(of, msctx_of_match);

static struct platform_driver msctx_driver = {
	.probe  = msctx_probe,
	.remove = msctx_remove,
	.driver = { .name = "msctx", .of_match_table = msctx_of_match },
};
module_platform_driver(msctx_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Manoj Sahu");
MODULE_DESCRIPTION("Lesson 1b: show the context saved and interrupted by an IRQ");
