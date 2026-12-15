/* kinjector core: module init/exit, the /dev/kinjector misc device, ioctl dispatch,
 * and helpers shared across concerns. */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/sched/task.h>
#include <linux/pid.h>
#include <linux/cred.h>
#include <linux/uidgid.h>
#include <linux/miscdevice.h>
#include <linux/kprobes.h>
#include <linux/kallsyms.h>

#include "kinjector.h"

unsigned long kinjector_kallsyms_lookup(const char *name)
{
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 7, 0)
	return kallsyms_lookup_name(name);
#else
	struct kprobe kp = { .symbol_name = name };
	unsigned long addr;

	if (register_kprobe(&kp) < 0)
		return 0;
	addr = (unsigned long)kp.addr;
	unregister_kprobe(&kp);
	return addr;
#endif
}

unsigned long kinjector_prot_to_vm(unsigned int prot)
{
	unsigned long vm = 0;

	if (prot & KINJECTOR_PROT_READ)
		vm |= VM_READ;
	if (prot & KINJECTOR_PROT_WRITE)
		vm |= VM_WRITE;
	if (prot & KINJECTOR_PROT_EXEC)
		vm |= VM_EXEC;

	vm |= VM_MAYREAD | VM_MAYWRITE | VM_MAYEXEC;

	return vm;
}

struct task_struct *kinjector_get_task(pid_t pid)
{
	struct task_struct *task;

	if (pid == 0) {
		task = current;
		get_task_struct(task);
		return task;
	}

	rcu_read_lock();
	task = pid_task(find_vpid(pid), PIDTYPE_PID);
	if (task)
		get_task_struct(task);
	rcu_read_unlock();
	return task;
}

struct mm_struct *kinjector_get_target_mm(pid_t pid)
{
	struct task_struct *task = kinjector_get_task(pid);
	struct mm_struct *mm;

	if (!task)
		return NULL;
	mm = get_task_mm(task);
	put_task_struct(task);
	return mm;
}

bool kinjector_is_root(void)
{
	return uid_eq(current_uid(), GLOBAL_ROOT_UID);
}

struct kinjector_handler {
	unsigned int cmd;
	long (*fn)(unsigned long arg);
};

static const struct kinjector_handler kinjector_handlers[] = {
	{ KINJECTOR_IOC_MEMORY_ALLOC,	    kinjector_memory_alloc_handle	      },
	{ KINJECTOR_IOC_MEMORY_FREE,	    kinjector_memory_free_handle	      },
	{ KINJECTOR_IOC_MEMORY_DETACH,	    kinjector_memory_detach_handle	      },
	{ KINJECTOR_IOC_MEMORY_READ,	    kinjector_memory_read_handle	      },
	{ KINJECTOR_IOC_MEMORY_WRITE,	    kinjector_memory_write_handle	      },
	{ KINJECTOR_IOC_MEMORY_PROTECT,	    kinjector_memory_protect_handle	      },
	{ KINJECTOR_IOC_MAPS_SET_ATTRS,	    kinjector_maps_set_attrs_handle	      },
	{ KINJECTOR_IOC_MAPS_SET_PROCESS_FLAGS, kinjector_maps_set_process_flags_handle },
	{ KINJECTOR_IOC_HIDE_ADD,		    kinjector_hide_add_handle	      },
	{ KINJECTOR_IOC_HIDE_REMOVE,	    kinjector_hide_remove_handle	      },
	{ KINJECTOR_IOC_ADD_TASK_WORK,	    kinjector_task_work_handle	      },
};

static long kinjector_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	size_t i;

	for (i = 0; i < ARRAY_SIZE(kinjector_handlers); i++) {
		if (kinjector_handlers[i].cmd == cmd)
			return kinjector_handlers[i].fn(arg);
	}
	return -ENOTTY;
}

/* nonseekable_open() replaces the .llseek = no_llseek pattern dropped in 6.12. */
static int kinjector_open(struct inode *inode, struct file *filp)
{
	return nonseekable_open(inode, filp);
}

static const struct file_operations kinjector_fops = {
	.owner		= THIS_MODULE,
	.open		= kinjector_open,
	.unlocked_ioctl = kinjector_ioctl,
	.compat_ioctl	= kinjector_ioctl,
};

static struct miscdevice kinjector_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name  = "kinjector",
	.fops  = &kinjector_fops,
	.mode  = 0600,
};

static int __init kinjector_init(void)
{
	int ret;

	ret = kinjector_memory_init();
	if (ret)
		return ret;

	ret = kinjector_maps_init();
	if (ret)
		goto err_maps;

	ret = kinjector_task_work_init();
	if (ret)
		goto err_task_work;

	ret = kinjector_hide_init();
	if (ret)
		goto err_hide;

	ret = misc_register(&kinjector_dev);
	if (ret)
		goto err_misc;

	pr_info("kinjector: loaded, /dev/kinjector ready\n");
	return 0;

err_misc:
	kinjector_hide_exit();
err_hide:
	kinjector_task_work_exit();
err_task_work:
	kinjector_maps_exit();
err_maps:
	kinjector_memory_exit();
	return ret;
}

static void __exit kinjector_exit(void)
{
	misc_deregister(&kinjector_dev);
	kinjector_hide_exit();
	kinjector_task_work_exit();
	kinjector_maps_exit();
	kinjector_memory_exit();
	pr_info("kinjector: unloaded\n");
}

module_init(kinjector_init);
module_exit(kinjector_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("KInjector");
MODULE_DESCRIPTION("Kernel-side support for the kinjector shared-library injector");
