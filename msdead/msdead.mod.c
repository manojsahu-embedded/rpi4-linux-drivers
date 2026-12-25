#include <linux/module.h>
#include <linux/export-internal.h>
#include <linux/compiler.h>

MODULE_INFO(name, KBUILD_MODNAME);

__visible struct module __this_module
__section(".gnu.linkonce.this_module") = {
	.name = KBUILD_MODNAME,
	.init = init_module,
#ifdef CONFIG_MODULE_UNLOAD
	.exit = cleanup_module,
#endif
	.arch = MODULE_ARCH_INIT,
};



static const struct modversion_info ____versions[]
__used __section("__versions") = {
	{ 0xa5b02437, "__platform_driver_register" },
	{ 0xb43f9365, "ktime_get" },
	{ 0xa6257a2f, "complete" },
	{ 0xf3fe8045, "__tracepoint_sched_set_state_tp" },
	{ 0x01000e51, "schedule" },
	{ 0xb3f7646e, "kthread_should_stop" },
	{ 0x53bbefe1, "__trace_set_current_state" },
	{ 0xba8fbd64, "_raw_spin_lock" },
	{ 0x9e7d6bd0, "__udelay" },
	{ 0xb5b54b34, "_raw_spin_unlock" },
	{ 0x34db050b, "_raw_spin_lock_irqsave" },
	{ 0xd35cce70, "_raw_spin_unlock_irqrestore" },
	{ 0xb2e6aa3d, "gpiod_set_value_cansleep" },
	{ 0xc3055d20, "usleep_range_state" },
	{ 0x1571ef61, "devm_gpiod_get" },
	{ 0xbf1c0eb3, "gpiod_to_irq" },
	{ 0xa00973b4, "devm_request_threaded_irq" },
	{ 0x88b2a12c, "kthread_create_on_node" },
	{ 0x39dd2e6f, "wake_up_process" },
	{ 0x972a913d, "kthread_bind" },
	{ 0x25974000, "wait_for_completion" },
	{ 0xa093a209, "kthread_stop" },
	{ 0x3ce4ca6f, "disable_irq" },
	{ 0xa5823c30, "_dev_info" },
	{ 0xbd5d4c2b, "dev_err_probe" },
	{ 0xe40f8786, "platform_driver_unregister" },
	{ 0xfef216eb, "_raw_spin_trylock" },
	{ 0xb8c2f93b, "param_ops_int" },
	{ 0xdb0cfe74, "param_ops_bool" },
	{ 0x09c947fb, "module_layout" },
};

MODULE_INFO(depends, "");

MODULE_ALIAS("of:N*T*Cmanoj,msirq");
MODULE_ALIAS("of:N*T*Cmanoj,msirqC*");

MODULE_INFO(srcversion, "41FC62C21D2E279FAE3ECAA");
