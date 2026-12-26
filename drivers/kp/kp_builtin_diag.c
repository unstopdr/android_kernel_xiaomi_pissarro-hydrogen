// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * KernelPatch builtin diagnostics (kernel-tree bridge layer, experiment B).
 *
 * /proc/kp_builtin_status — world-readable (0444) snapshot of the builtin
 * KP init result and live subsystem state. The whole point: a builtin
 * initcall failure is silent (4.14 do_initcalls only pr_debug()s the rc)
 * and every KP log reader (dmesg) needs root, which the broken KP itself
 * cannot provide. This node must be readable without root.
 *
 * All state readers are safe to call regardless of where kernelpatch_init
 * stopped: kp_is_su_allow_uid() checks su_group < 0 internally,
 * kp_manager_appid() is a READ_ONCE, and kp_sys_call_table is NULL-checked.
 */
#include <asm/pgtable-hwdef.h>
#include <asm/pgtable.h>
#include <linux/cred.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kallsyms.h>
#include <linux/kernel.h>
#include <linux/kmsg_dump.h>
#include <linux/mm_types.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/version.h>

#include "lkm/infra/syscall_table.h"
#include "lkm/include/kp_lkm.h"
#include "lkm/manager/manager.h"
#include "lkm/supercall/accctl.h"
#include "lkm/supercall/sucompat.h"
#include "lkm/supercall/userd.h"

#define KP_SC_NR 45	  /* __NR3264_truncate, the supercall channel */
#define KP_EXECVE_NR 221 /* __NR_execve, the su-redirect hook */

#define DIAG_NOT_RUN INT_MIN

/* Set by kernelpatch_builtin_init before returning (see below). */
static int diag_init_rc = DIAG_NOT_RUN;

void kp_builtin_diag_publish(int init_rc)
{
	diag_init_rc = init_rc;
}

/* 4.14 arm64 uses sys_xxx; 5.x GKI uses __arm64_sys_xxx. Try both so the
 * diag stays correct if this file outlives the 4.14 tree. */
static unsigned long diag_lookup2(const char *base)
{
	unsigned long a;
	char wrapped[64];

	a = kallsyms_lookup_name(base);
	if (a)
		return a;
	snprintf(wrapped, sizeof(wrapped), "__arm64_%s", base);
	return kallsyms_lookup_name(wrapped);
}

static void diag_entry_line(struct seq_file *m, const char *name, int nr,
			    const char *orig_symbol)
{
	unsigned long orig, cur;

	orig = diag_lookup2(orig_symbol);
	if (!kp_sys_call_table) {
		seq_printf(m, "%-10s table=unresolved orig_sym=%s(%px)\n", name,
			   orig_symbol, (void *)orig);
		return;
	}
	cur = (unsigned long)kp_sys_call_table[nr];
	seq_printf(m, "%-10s entry=%px orig_sym=%s(%px) hooked=%s\n", name,
		   (void *)cur, orig_symbol, (void *)orig,
		   (orig && cur != orig) ? "yes" : "no");
}

/* Strong definition overriding fs/proc/version.c's __weak stub: the diag
 * body is appended to /proc/version, the only proc file MIUI sepolicy lets
 * an unprivileged shell read. */
void kp_builtin_diag_seq(struct seq_file *m);

/* Manager defer-scan status, defined in kernelpatch_builtin.c. */
extern int kp_diag_mgr_state;
extern int kp_diag_mgr_attempts;
extern int kp_diag_mgr_su_rc;
extern int kp_diag_mgr_scan_rc;
/* Stage-2 (deferred hook installation) status, defined in kernelpatch_builtin.c. */
extern int kp_diag_late_state;
extern int kp_diag_late_rc;
/* APatch user daemon launch status, defined in kernelpatch_builtin.c. */
extern int kp_diag_apd_state;
extern int kp_diag_apd_pfd_rc;
extern int kp_diag_apd_serv_rc;
extern long kp_diag_policy_magisk;
extern int kp_diag_probe[4];

/* Kernel-ring-buffer tail: the only log channel that works here. dmesg over
 * adb is denied by MIUI sepolicy (shell lacks the syslog permission and the
 * magisk domain is not in the loaded policy), but this tail is assembled
 * kernel-side from the printk ring buffer and written into the diag seq
 * output — SELinux only gates the /proc file itself (shell-readable), not
 * the content. Repeated reads = live tail of kernel log incl. the
 * kp_late breadcrumbs. */
static char diag_kmsg_buf[16384];

static void diag_kmsg_noop(struct kmsg_dumper *dumper,
			   enum kmsg_dump_reason reason)
{
}

static struct kmsg_dumper diag_dumper = {
	.dump = diag_kmsg_noop,
	.max_reason = KMSG_DUMP_PANIC,
};

static void diag_kmsg_tail(struct seq_file *m)
{
	size_t len = 0;

	kmsg_dump_rewind(&diag_dumper);
	if (!kmsg_dump_get_buffer(&diag_dumper, false, diag_kmsg_buf,
				  sizeof(diag_kmsg_buf) - 1, &len))
		return;
	seq_printf(m, "kmsg_tail(%zu bytes):\n", len);
	seq_write(m, diag_kmsg_buf, len);
	seq_puts(m, "\n-- kmsg_tail end --\n");
}

/* Independent re-walk of the page tables for &sys_call_table[45], mirroring
 * kp_phys_from_virt() (patch_memory.c) level by level. Decisive evidence for
 * the -ENOENT data-patch failure: shows exactly which descriptor failed and
 * its raw value. */
static void diag_walk_dump(struct seq_file *m)
{
	unsigned long mm_addr = kallsyms_lookup_name("init_mm");
	unsigned long addr;
	struct mm_struct *mm = (struct mm_struct *)mm_addr;
	pgd_t *pgd;
	p4d_t *p4d;
	pud_t *pud;
	pmd_t *pmd;
	pte_t *pte;

	if (!kp_sys_call_table) {
		seq_printf(m, "walk             : skipped (no table)\n");
		return;
	}
	addr = (unsigned long)&kp_sys_call_table[45];
	seq_printf(m, "walk_init_mm     : %px\n", (void *)mm_addr);
	seq_printf(m, "walk_target      : %px\n", (void *)addr);
	if (!mm_addr) {
		seq_printf(m, "walk stop: init_mm unresolved\n");
		return;
	}

	pgd = pgd_offset(mm, addr);
	seq_printf(m, "pgd              : val=%016lx bad=%d\n",
		   pgd_val(*pgd), pgd_none(*pgd) || pgd_bad(*pgd));
	if (pgd_none(*pgd) || pgd_bad(*pgd))
		return;
	p4d = p4d_offset(pgd, addr);
	pud = pud_offset(p4d, addr);
	seq_printf(m, "pud              : val=%016lx bad=%d\n",
		   pud_val(*pud), pud_none(*pud) || pud_bad(*pud));
	if (pud_none(*pud) || pud_bad(*pud))
		return;
	pmd = pmd_offset(pud, addr);
	seq_printf(m, "pmd              : val=%016lx sect=%d bad=%d\n",
		   pmd_val(*pmd),
		   (int)((pmd_val(*pmd) & PMD_TYPE_MASK) == PMD_TYPE_SECT),
		   pmd_none(*pmd) || pmd_bad(*pmd));
	if ((pmd_val(*pmd) & PMD_TYPE_MASK) == PMD_TYPE_SECT) {
		seq_printf(m, "walk phys(sect)  : %016lx\n",
			   (pmd_val(*pmd) & PHYS_MASK & PMD_MASK) +
				   (addr & ~PMD_MASK));
		return;
	}
	if (pmd_none(*pmd) || pmd_bad(*pmd))
		return;
	pte = pte_offset_kernel(pmd, addr);
	seq_printf(m, "pte              : %px val=%016lx present=%d\n", pte,
		   pte ? pte_val(*pte) : 0, pte && pte_present(*pte));
	if (pte && pte_present(*pte))
		seq_printf(m, "walk phys(pte)   : %016lx\n",
			   __pte_to_phys(*pte) + (addr & ~PAGE_MASK));
}

static int diag_show(struct seq_file *m, void *v)
{
	kp_builtin_diag_seq(m);
	return 0;
}

void kp_builtin_diag_seq(struct seq_file *m)
{
	/* NOTE: the earlier in-read root grant (prepare_kernel_cred/commit_creds
	 * + kp_commit_su) is REMOVED for isolation: on fix6 every /proc/version
	 * read failed with rc=1 and no output, and the 60 s panic coincides with
	 * the defer thread's first kp_commit_su — the cred path is the unified
	 * suspect on 4.14. This build reads diag with untouched credentials; the
	 * kmsg tail below carries the kp_late breadcrumbs instead of dmesg. */

	seq_printf(m, "\n\nKernelPatch builtin diagnostics (kernel %x, KP %x)\n",
		   (unsigned)LINUX_VERSION_CODE, kpver);
	seq_printf(m, "init_rc         : %d (%s)\n", diag_init_rc,
		   diag_init_rc == 0 ? "ok" :
		   diag_init_rc == DIAG_NOT_RUN ? "not-run" : "FAILED-INITCALL");
	{
		int st = kp_diag_late_state;
		const char *phase, *name = "";
		if (st < 10) {
			phase = st == 0 ? "idle" : st == 1 ? "delaying" :
				st == 2 ? "installed" : "failed";
		} else if (st >= 50) {
			phase = "alive";
			name = "";
			seq_printf(m, "late_state      : %d (post-hook alive %d/6)\n",
				   st, st - 50);
			st = -1; /* already printed */
		} else {
			switch (st % 10) {
			case 1: name = "bypass_kcfi"; break;
			case 2: name = "kpm_init"; break;
			case 3: name = "supercall_install"; break;
			case 4: name = "sucompat_hook"; break;
			case 5: name = "manager_init"; break;
			case 6: name = "rename_lsm"; break;
			case 7: name = "execve_table"; break;
			case 8: name = "getname_flags"; break;
			}
			phase = st / 10 == 1 ? "entering" :
				st / 10 == 2 ? "done" :
				st / 10 == 6 ? "skipped" : "FAILED";
		}
		if (st >= 0)
			seq_printf(m, "late_state      : %d (%s%s%s)\n", st, phase,
				   name[0] ? " " : "", name);
	}
	seq_printf(m, "late_rc         : %d\n", kp_diag_late_rc);
	seq_printf(m, "userd_rc        : state=%d origin=%s\n",
		   kp_diag_userd_state,
		   kp_diag_userd_origin[0] ? kp_diag_userd_origin : "(none)");
	seq_printf(m, "apd             : state=%d pfd_rc=%d services_rc=%d\n",
		   kp_diag_apd_state, kp_diag_apd_pfd_rc,
		   kp_diag_apd_serv_rc);
	seq_printf(m, "policy_magisk   : %ld\n", kp_diag_policy_magisk);
	seq_printf(m, "umh_probe       : exit7=%d tmp=%d kmsg=%d true=%d\n",
		   kp_diag_probe[0], kp_diag_probe[1], kp_diag_probe[2],
		   kp_diag_probe[3]);

	seq_printf(m, "syscall_table   : %px\n", (void *)kp_sys_call_table);
	diag_entry_line(m, "sc45", KP_SC_NR, "sys_truncate");
	diag_entry_line(m, "execve", KP_EXECVE_NR, "sys_execve");
	diag_entry_line(m, "openat", 56, "sys_openat");
	diag_entry_line(m, "execveat", 281, "sys_execveat");

	seq_printf(m, "su_allow_root   : %d (uid 0)\n", kp_is_su_allow_uid(0));
	seq_printf(m, "su_allow_shell  : %d (uid 2000)\n", kp_is_su_allow_uid(2000));
	seq_printf(m, "su_path         : %s\n", kp_su_get_path());

	seq_printf(m, "manager_appid   : %d (%s)\n", kp_manager_appid(),
		   kp_manager_appid() == KP_INVALID_APPID ?
			   "not crowned" : "crowned");
	seq_printf(m, "is_manager(2000): %d\n", kp_is_manager_uid(2000));

	seq_printf(m, "mgr_defer       : state=%d attempts=%d su_rc=%d scan_rc=%d\n",
		   kp_diag_mgr_state, kp_diag_mgr_attempts, kp_diag_mgr_su_rc,
		   kp_diag_mgr_scan_rc);
	diag_walk_dump(m);
	diag_kmsg_tail(m);
}

static int diag_open(struct inode *inode, struct file *file)
{
	return single_open(file, diag_show, NULL);
}

static const struct file_operations diag_fops = {
	.owner = THIS_MODULE,
	.open = diag_open,
	.read = seq_read,
	.llseek = seq_lseek,
	.release = single_release,
};

static int __init kp_builtin_diag_init(void)
{
	if (kmsg_dump_register(&diag_dumper))
		pr_warn("kp_diag: kmsg dumper register failed\n");
	if (!proc_create("kp_builtin_status", 0444, NULL, &diag_fops))
		pr_warn("kp_diag: /proc/kp_builtin_status create failed\n");
	return 0;
}
device_initcall(kp_builtin_diag_init);
MODULE_LICENSE("GPL");
