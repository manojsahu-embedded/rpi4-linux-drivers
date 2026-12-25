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
	{ 0xa093a209, "kthread_stop" },
	{ 0x3ce4ca6f, "disable_irq" },
	{ 0x0ea3c74e, "tasklet_kill" },
	{ 0x03c12dfe, "cancel_work_sync" },
	{ 0x82ee90dc, "timer_delete_sync" },
	{ 0x92997ed8, "_printk" },
	{ 0x1571ef61, "devm_gpiod_get" },
	{ 0xbf1c0eb3, "gpiod_to_irq" },
	{ 0xa07d1b3c, "tasklet_setup" },
	{ 0xf9ddb5d9, "timer_init_key" },
	{ 0xa00973b4, "devm_request_threaded_irq" },
	{ 0xbd5d4c2b, "dev_err_probe" },
	{ 0x88b2a12c, "kthread_create_on_node" },
	{ 0x39dd2e6f, "wake_up_process" },
	{ 0xa5823c30, "_dev_info" },
	{ 0xb2e6aa3d, "gpiod_set_value_cansleep" },
	{ 0xf9a482f9, "msleep" },
	{ 0xb43f9365, "ktime_get" },
	{ 0xb3f7646e, "kthread_should_stop" },
	{ 0xf3fe8045, "__tracepoint_sched_set_state_tp" },
	{ 0x01000e51, "schedule" },
	{ 0x53bbefe1, "__trace_set_current_state" },
	{ 0x476b165a, "sized_strscpy" },
	{ 0xe40f8786, "platform_driver_unregister" },
	{ 0xa65c6def, "alt_cb_patch_nops" },
	{ 0xd8e99ff5, "system_bh_wq" },
	{ 0xc5b6f236, "queue_work_on" },
	{ 0x15ba50a6, "jiffies" },
	{ 0xc38c83b8, "mod_timer" },
	{ 0x2d3385d3, "system_wq" },
	{ 0x9d2ab8ac, "__tasklet_schedule" },
	{ 0xb8c2f93b, "param_ops_int" },
	{ 0x09c947fb, "module_layout" },
};

MODULE_INFO(depends, "");

MODULE_ALIAS("of:N*T*Cmanoj,msirq");
MODULE_ALIAS("of:N*T*Cmanoj,msirqC*");

MODULE_INFO(srcversion, "8DC851C5FB6DC255D67B7DE");
