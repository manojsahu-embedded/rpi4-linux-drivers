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
	{ 0x4dfa8d4b, "mutex_lock" },
	{ 0x3213f038, "mutex_unlock" },
	{ 0xa65c6def, "alt_cb_patch_nops" },
	{ 0xa6257a2f, "complete" },
	{ 0xf3fe8045, "__tracepoint_sched_set_state_tp" },
	{ 0x01000e51, "schedule" },
	{ 0xb3f7646e, "kthread_should_stop" },
	{ 0xba8fbd64, "_raw_spin_lock" },
	{ 0xb5b54b34, "_raw_spin_unlock" },
	{ 0x53bbefe1, "__trace_set_current_state" },
	{ 0xdcb764ad, "memset" },
	{ 0x608741b5, "__init_swait_queue_head" },
	{ 0x88b2a12c, "kthread_create_on_node" },
	{ 0xa093a209, "kthread_stop" },
	{ 0xc60d0620, "__num_online_cpus" },
	{ 0x972a913d, "kthread_bind" },
	{ 0xb43f9365, "ktime_get" },
	{ 0x39dd2e6f, "wake_up_process" },
	{ 0x25974000, "wait_for_completion" },
	{ 0x92997ed8, "_printk" },
	{ 0xf0fdf6cb, "__stack_chk_fail" },
	{ 0xb8c2f93b, "param_ops_int" },
	{ 0x09c947fb, "module_layout" },
};

MODULE_INFO(depends, "");


MODULE_INFO(srcversion, "A4196001EEAFE258FDAD1F7");
