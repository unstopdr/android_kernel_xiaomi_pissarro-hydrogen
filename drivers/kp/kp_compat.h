/* kp_compat.h - KernelPatch 4.14 compatibility layer (bridge, kernel-tree).
 *
 * Force-included via ccflags-y -include from drivers/kp/Kbuild. Lives in the
 * kernel tree (drivers/kp/), NOT in the drivers/kp-src submodule, so submodule
 * updates never clobber it. Re-verified against each KP bump.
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
 * parameter is bool, so TWA_NONE maps to false and the rest to true. */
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
/* find_get_task_by_vpid() landed after 4.14; find_vpid()+get_pid_task() are
 * both exported and give the same refcounted result. */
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

/* compat_uptr_t is defined under CONFIG_COMPAT in asm/compat.h. When
 * CONFIG_COMPAT is unset, filter.h still references it. */
#ifndef CONFIG_COMPAT
#ifndef compat_uptr_t
#define compat_uptr_t unsigned long
#endif
#endif

/* task_stack_page(): 4.14 keeps it in sched/task_stack.h, which KP sources
 * do not include. Pull it in when available; otherwise provide a fallback
 * (arm64 with __HAVE_THREAD_FUNCTIONS set but CONFIG_THREAD_INFO_IN_TASK
 * unset defines neither). */
#if defined(CONFIG_THREAD_INFO_IN_TASK)
#include <linux/sched/task_stack.h>
#else
static inline void *task_stack_page(const struct task_struct *task)
{
	return task->stack;
}
#endif

#endif /* KP_COMPAT_H */
