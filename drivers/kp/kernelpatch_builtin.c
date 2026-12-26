// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * KernelPatch builtin initialization (bridge layer, kernel tree).
 *
 * When CONFIG_KERNELPATCH=y, the upstream lkm/core/init.c module_init() does
 * not create an initcall (that only happens for MODULE builds). This file
 * provides the device_initcall for builtin builds. It lives in the kernel
 * tree (drivers/kp/), not in the drivers/kp-src submodule, so submodule
 * updates never touch it. Includes resolve against the sources synced in by
 * drivers/kp-prep.sh (lkm/ sits beside this file at build time).
 */
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kallsyms.h>
#include <linux/kernel.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/version.h>

#include "lkm/infra/patch_memory.h"
#include "lkm/infra/symbol_resolver.h"
#include "lkm/infra/syscall_table.h"
#include "lkm/infra/secpass.h"
#include "lkm/manager/manager.h"
#include "lkm/supercall/accctl.h"
#include "lkm/supercall/kstorage.h"
#include "lkm/supercall/sucompat.h"
#include "lkm/supercall/supercall.h"
#include "lkm/supercall/userd.h"
#include "lkm/kpm/module.h"
#include "lkm/hook/hook_runtime.h"

/* init.c provides a no-op kernelpatch_exit for builtin builds (see
 * kp-4.14-compat.patch); the LKM build uses its own static exit. */
extern int __init kernelpatch_init(void);
extern int kernelpatch_late_init(void);
extern void __exit kernelpatch_exit(void);

/* kp_builtin_diag.c (same module): publishes the init result to
 * /proc/kp_builtin_status so a silent initcall failure is diagnosable
 * without root. */
extern void kp_builtin_diag_publish(int init_rc);

/* Manager defer-scan status, read by kp_builtin_diag.c.
 * state: 0=not spawned 1=running 2=crowned 3=gave up */
int kp_diag_mgr_state;
int kp_diag_mgr_attempts;
int kp_diag_mgr_su_rc;
int kp_diag_mgr_scan_rc;

/* Stage-2 (deferred post-boot work) status, read by kp_builtin_diag.c. */
int kp_diag_late_state;
int kp_diag_late_rc = -1;

/* Legacy UMH/apd diagnostics, kept so /proc/version keeps its layout. apd is
 * now launched by init from the injected /dev/user_init.rc (userd), so these
 * stay at their idle values. */
int kp_diag_apd_state;
int kp_diag_apd_pfd_rc = -1;
int kp_diag_apd_serv_rc = -1;
long kp_diag_policy_magisk = -999;
int kp_diag_probe[4] = { -1, -1, -1, -1 };

/* The builtin initcall runs before PID1 execs /init, so all boot-critical
 * hooks (task_ext, SELinux bypass, supercall, sucompat, userd init.rc
 * redirection) are already installed by kernelpatch_init(). The deferred
 * thread below only runs post-boot work (KPM loader, manager scan with retry,
 * packages.list rename hook). It waits a few seconds so the shell/zygote
 * boot has settled and /data is mounted. */
#define KP_MGR_DEFER_MAX_TRIES 90 /* ~6 min at 4 s per round */
#define KP_LATE_INIT_DELAY_MS 3000

static int kp_manager_defer_thread(void *arg)
{
	int attempts;

	kp_diag_late_state = 1;
	msleep_interruptible(KP_LATE_INIT_DELAY_MS);
	kp_diag_late_rc = kernelpatch_late_init();
	if (kp_diag_late_state < 10)
		kp_diag_late_state = kp_diag_late_rc ? 3 : 2;

	for (attempts = 1; attempts <= KP_MGR_DEFER_MAX_TRIES; attempts++) {
		kp_diag_mgr_attempts = attempts;
		kp_diag_mgr_su_rc = kp_commit_su(0, NULL);
		if (!kp_diag_mgr_su_rc) {
			kp_diag_mgr_scan_rc = kp_manager_refresh();
			if (!kp_diag_mgr_scan_rc) {
				kp_diag_mgr_state = 2;
				return 0;
			}
		}
		msleep_interruptible(4000);
	}
	kp_diag_mgr_state = 3;
	return 0;
}

static void kp_builtin_after_init(int rc)
{
	struct task_struct *t;

	kp_builtin_diag_publish(rc);

	t = kthread_run(kp_manager_defer_thread, NULL, "kp_mgr_defer");
	if (IS_ERR(t)) {
		kp_diag_mgr_state = 0;
		pr_warn("kp_builtin: manager defer thread spawn failed: %ld\n",
			PTR_ERR(t));
	} else {
		kp_diag_mgr_state = 1;
	}
}

#if defined(CONFIG_STACKPROTECTOR) && defined(CONFIG_ARM64) && !defined(MODULE) && \
    !defined(CONFIG_STACKPROTECTOR_PER_TASK)
extern unsigned long __stack_chk_guard;
extern void __init setup_stack_chk_guard(void);

__attribute__((naked)) int __init kernelpatch_init_early(void)
{
	asm("mov x19, x30;"
	    "bl setup_stack_chk_guard;"
	    "mov x30, x19;"
	    "b kernelpatch_init;");
}
static int __init kernelpatch_builtin_init(void)
{
	int rc = kernelpatch_init_early();
	kp_builtin_after_init(rc);
	return rc;
}
#else
static int __init kernelpatch_builtin_init(void)
{
	int rc = kernelpatch_init();
	kp_builtin_after_init(rc);
	return rc;
}
#endif

static void __exit kernelpatch_builtin_exit(void)
{
	kernelpatch_exit();
}

device_initcall(kernelpatch_builtin_init);
module_exit(kernelpatch_builtin_exit);
