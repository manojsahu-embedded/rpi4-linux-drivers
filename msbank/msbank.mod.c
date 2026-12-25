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
	{ 0xc3055d20, "usleep_range_state" },
	{ 0x3213f038, "mutex_unlock" },
	{ 0xa6257a2f, "complete" },
	{ 0xf9a482f9, "msleep" },
	{ 0xb3f7646e, "kthread_should_stop" },
	{ 0x608741b5, "__init_swait_queue_head" },
	{ 0x88b2a12c, "kthread_create_on_node" },
	{ 0x39dd2e6f, "wake_up_process" },
	{ 0x25974000, "wait_for_completion" },
	{ 0xa093a209, "kthread_stop" },
	{ 0x92997ed8, "_printk" },
	{ 0xf0fdf6cb, "__stack_chk_fail" },
	{ 0x09c947fb, "module_layout" },
};

MODULE_INFO(depends, "");


MODULE_INFO(srcversion, "2EE6CDE77CD6165AB0173C2");
