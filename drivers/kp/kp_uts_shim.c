// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * KernelPatch builtin USV-spoof shim (bridge layer, kernel tree).
 *
 * drivers/kp-prep.sh syncs the submodule's kernel/patch/common/folkpatch_uts.c
 * into the build. That file is written for the bare-metal kpimg environment:
 * it reaches libc-style helpers through kpimg's kfunc pointers (kf_memcpy etc.,
 * resolved from kernel symbols at kpimg runtime) and pokes the target strings
 * through raw page-table walks.
 *
 * A builtin build runs in the real kernel, so this shim supplies the pieces
 * that differ:
 *
 *   - kf_memcpy / kf_memcmp / kf_strnlen / kf_memchr: kpimg declares these as
 *     function pointers (kfunc_def) filled in via kallsyms. Here we define
 *     them as pointers to the kernel's own implementations.
 *   - compat_strncpy_from_user(): kpimg's user-string copy wrapper; in the
 *     kernel this is just strncpy_from_user().
 *   - kp_uts_kernel_write(): a safe write into writable .data. init_uts_ns
 *     lives in .data (writable) in a builtin kernel, so the raw page-table
 *     walk kpimg uses is unnecessary; probe_kernel_write() (aliased to
 *     copy_to_kernel_nofault() by kp_compat.h) does the job.
 *     kp-4.14-compat.patch rewrites folkpatch_uts_write() to call this, which
 *     also drops the need for page_shift/pgd_va/pgtable_entry/__flush_dcache_area.
 *
 * Everything else in folkpatch_uts.c (resolve / save_originals / set / reset)
 * is platform-independent and used verbatim, so KP updates carry it forward.
 */
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/version.h>

/* The shared kpimg kfunc pointers and user-copy helpers used by
 * folkpatch_uts.c are provided by kp_kpimg_shim.c. */

int kp_uts_kernel_write(char *dst, const char *src, int len)
{
	if (!dst || !src || len <= 0)
		return -22; /* -EINVAL */
	return probe_kernel_write(dst, src, len);
}

/*
 * Super-call entry points (drivers/kp/lkm/supercall/dispatch.c calls these
 * for SUPERCALL_UTS_SET / SUPERCALL_UTS_RESET). The platform-independent
 * implementation lives in the synced folkpatch_uts.c; forward to it.
 */
extern long folkpatch_uts_set(const char __user *u_release, const char __user *u_version);
extern long folkpatch_uts_reset(void);

long kp_uts_set(const char __user *u_release, const char __user *u_version)
{
	return folkpatch_uts_set(u_release, u_version);
}

long kp_uts_reset(void)
{
	return folkpatch_uts_reset();
}
