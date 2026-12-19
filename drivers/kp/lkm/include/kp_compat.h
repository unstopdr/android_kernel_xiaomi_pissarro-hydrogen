/* kp_compat.h - KernelPatch LKM compatibility layer for Linux 4.14
 *
 * Forced-included via ccflags-y -include. Provides APIs that exist on the
 * 5.10+ kernels KP officially targets but not on 4.14.
 */
#ifndef KP_COMPAT_H
#define KP_COMPAT_H

#include <linux/version.h>
#include <linux/sched.h>
/* 4.14 has the sched.h split backported: get_task_struct lives here. */
#include <linux/sched/task.h>

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 3, 0)
/* 5.3 renamed probe_kernel_write() to copy_to_kernel_nofault() (same
 * contract: returns 0 or -EFAULT). */
#include <linux/uaccess.h>
#ifndef copy_to_kernel_nofault
#define copy_to_kernel_nofault probe_kernel_write
#endif
#endif

#ifndef MODULE_IMPORT_NS
/* Added in 5.4; namespace imports do not exist on 4.14. */
#define MODULE_IMPORT_NS(name)
#endif

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 6, 0)
/* 5.6 replaced task_work_add()'s bool notify with this enum. On 4.14 the
 * parameter is bool, so TWA_NONE maps to false and the rest to true (the
 * ABI passes both as a 32-bit register value). */
#ifndef TWA_SIGNAL
enum task_work_notify_mode {
	TWA_NONE,
	TWA_RESUME,
	TWA_SIGNAL,
};
#endif
#endif

#ifndef PTE_GP
/* BTI guard bit (arm64 PTE[50]); no BTI hardware support on 4.14. */
#define PTE_GP (0)
#endif

#if LINUX_VERSION_CODE < KERNEL_VERSION(4, 15, 0)
/* find_get_task_by_vpid() landed after 4.14, and find_task_by_vpid() is
 * not EXPORT_SYMBOL on this tree; find_vpid() + get_pid_task() are both
 * exported and give the same refcounted result. */
#include <linux/pid.h>
static inline struct task_struct *find_get_task_by_vpid(pid_t nr)
{
	struct pid *pid = find_vpid(nr);
	return pid ? get_pid_task(pid, PIDTYPE_PID) : NULL;
}
#endif

#if defined(CONFIG_ARM64) && LINUX_VERSION_CODE < KERNEL_VERSION(5, 0, 0)
/* arm64 gained __pte_to_phys() after 4.14; pte_pfn() exists here. */
#ifndef __pte_to_phys
#define __pte_to_phys(pte) (pte_pfn(pte) << PAGE_SHIFT)
#endif
#endif

#endif /* KP_COMPAT_H */
