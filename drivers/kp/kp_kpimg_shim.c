// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * KernelPatch builtin kpimg-capability bridge (kernel tree, not submodule).
 *
 * kpimg's FolkPatch / AVC policy sources are written for the bare-metal kpimg
 * environment: they reach libc-style helpers through kfunc pointers (kf_xxx),
 * use their own headers via -nostdinc, and install syscall hooks through
 * hook_syscalln_override(). drivers/kp/Kbuild compiles those sources with the
 * same explicit -nostdinc rule as folkpatch_uts.c and links the resulting
 * objects into kernelpatch.o. This file supplies the kernel-side counterparts
 * for all their external symbols plus the SuperCall entry point.
 *
 * Only the kernel-tree bridge and kp-4.14-compat.patch carry these changes;
 * drivers/kp-src remains a pristine submodule.
 */
#include <linux/compiler.h>
#include <linux/cred.h>
#include <linux/errno.h>
#include <linux/export.h>
#include <linux/kernel.h>
#include <linux/kallsyms.h>
#include <linux/list.h>
#include <linux/mm.h>
#include <linux/printk.h>
#include <linux/random.h>
#include <linux/rcupdate.h>
#include <linux/sched.h>
#include <linux/security.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <asm/unistd.h>

#include <scdefs.h>

#include "lkm/include/kp_lkm.h"
#include "lkm/infra/syscall_table.h"
#include "lkm/supercall/kstorage.h"
#include "lkm/supercall/sucompat.h"

/* -------------------------------------------------------------------------
 * kpimg runtime globals and kfunc pointers
 *
 * The types below must match the kpimg declarations in
 * kernel/linux/include/linux/*.h and kernel/include/*.h because the
 * independently compiled objects call through these pointers directly.
 * ------------------------------------------------------------------------- */
uint32_t kver = LINUX_VERSION_CODE;

void (*kpimg_printk)(const char *fmt, ...);
unsigned long (*kpimg_kallsyms_lookup_name)(const char *name);

void *(*kf_memcpy)(void *dest, const void *src, size_t count) = memcpy;
void *(*kf_memmove)(void *dest, const void *src, size_t count) = memmove;
void *(*kf_memset)(void *s, int c, size_t count) = memset;
void *(*kf_memchr)(const void *s, int c, size_t n) = memchr;
int (*kf_memcmp)(const void *cs, const void *ct, size_t count) = memcmp;
char *(*kf_strncpy)(char *dest, const char *src, size_t count) = strncpy;
int (*kf_strcmp)(const char *cs, const char *ct) = strcmp;
int (*kf_strncmp)(const char *cs, const char *ct, size_t count) = strncmp;
size_t (*kf_strlen)(const char *s) = strlen;
size_t (*kf_strnlen)(const char *s, size_t count) = strnlen;
int (*kf_snprintf)(char *buf, size_t size, const char *fmt, ...) = snprintf;
void *(*kf_vmalloc)(unsigned long size) = vmalloc;
/* 4.14 has no vmalloc_noprof(); the kpimg wrapper tries vmalloc first. */
void *(*kf_vmalloc_noprof)(unsigned long size) = vmalloc;
void (*kf_vfree)(const void *addr) = vfree;
void (*kf_kvfree)(const void *addr) = kvfree;
void (*kf_kfree)(const void *addr) = kfree;
void *(*kf_memdup_user)(const void __user *src, size_t len) = memdup_user;
void (*kf_call_rcu)(struct rcu_head *head, rcu_callback_t func) = call_rcu;
void (*kf___rcu_read_lock)(void) = __rcu_read_lock;
void (*kf___rcu_read_unlock)(void) = __rcu_read_unlock;
int (*kf_security_secctx_to_secid)(const char *secdata, u32 seclen, u32 *secid) =
	security_secctx_to_secid;

/* kpimg's raw_spinlock_t is a 4-byte atomic_t wrapper; the kernel's
 * _raw_spin_lock_irqsave takes its own raw_spinlock_t (also 4 bytes on
 * arm64). The void * cast preserves the exact calling convention. */
unsigned long (*kf__raw_spin_lock_irqsave)(void *lock) =
	(unsigned long (*)(void *))_raw_spin_lock_irqsave;
void (*kf__raw_spin_unlock_irqrestore)(void *lock, unsigned long flags) =
	(void (*)(void *, unsigned long))_raw_spin_unlock_irqrestore;

/* kernel/patch/common/kp_spinlock.c uses the kfunc pair above; keep the
 * exported entry points as direct kernel spinlock wrappers. */
unsigned long kp_private_spin_lock(void *lock)
{
	unsigned long flags;
	spin_lock_irqsave((spinlock_t *)lock, flags);
	return flags;
}

void kp_private_spin_unlock(void *lock, unsigned long flags)
{
	spin_unlock_irqrestore((spinlock_t *)lock, flags);
}

/* kpimg's asm/current.h probing variables (only used by avc_policy.c here). */
int sp_el0_is_current = 1;
int sp_el0_is_thread_info = 0;
int thread_info_in_task = IS_ENABLED(CONFIG_THREAD_INFO_IN_TASK);
int thread_size = THREAD_SIZE;
int task_in_thread_info_offset = 0;

/* 17 x int16_t, matching kernel/linux/include/linux/sched.h. */
struct kpimg_task_struct_offset {
	int16_t pid_offset;
	int16_t tgid_offset;
	int16_t thread_pid_offset;
	int16_t ptracer_cred_offset;
	int16_t real_cred_offset;
	int16_t cred_offset;
	int16_t comm_offset;
	int16_t fs_offset;
	int16_t files_offset;
	int16_t loginuid_offset;
	int16_t sessionid_offset;
	int16_t seccomp_offset;
	int16_t security_offset;
	int16_t stack_offset;
	int16_t tasks_offset;
	int16_t mm_offset;
	int16_t active_mm_offset;
};
struct kpimg_task_struct_offset task_struct_offset = {
	.cred_offset = offsetof(struct task_struct, cred),
	.real_cred_offset = offsetof(struct task_struct, real_cred),
	.comm_offset = offsetof(struct task_struct, comm),
	.tasks_offset = offsetof(struct task_struct, tasks),
	.stack_offset = offsetof(struct task_struct, stack),
};

/* lib_* helpers (kernel/include/baselib.h), used by avc_policy.c. */
void *lib_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
void *lib_memset(void *dst, int c, size_t n) { return memset(dst, c, n); }
int lib_strcmp(const char *s1, const char *s2) { return strcmp(s1, s2); }
size_t lib_strlen(const char *s) { return strlen(s); }
int lib_strncmp(const char *s1, const char *s2, size_t n) { return strncmp(s1, s2, n); }

static void kpimg_vprintk(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	vprintk(fmt, args);
	va_end(args);
}

unsigned long kallsyms_lookup_name_by_suffix(const char *name)
{
	return kpimg_kallsyms_lookup_name ? kpimg_kallsyms_lookup_name(name) : 0;
}

void log_boot(const char *fmt, ...)
{
	/* kpimg's early boot log ring is not present in a builtin kernel. */
}

void print_bootlog(void)
{
	pr_info("kernelpatch-lkm: bootlog lives in the kernel log buffer\n");
}

static void kpimg_compat_log_init(void)
{
	kpimg_printk = kpimg_vprintk;
	kpimg_kallsyms_lookup_name = kallsyms_lookup_name;
}

/* kputils.h user-copy helpers: compat_copy_to_user returns bytes copied,
 * compat_strncpy_from_user returns the length INCLUDING the terminating NUL
 * (or count when truncated). */
int compat_copy_to_user(void __user *to, const void *from, int n)
{
	if (n < 0)
		return 0;
	return copy_to_user(to, from, n) ? 0 : n;
}

long compat_strncpy_from_user(char *dest, const char __user *src, long count)
{
	long rc;

	if (count <= 0)
		return 0;
	rc = strncpy_from_user(dest, src, count);
	if (rc < 0)
		return rc;
	if (rc >= count) {
		dest[count - 1] = '\0';
		return count;
	}
	return rc + 1;
}

#undef current_uid
uid_t current_uid(void)
{
	return from_kuid(current_user_ns(), current_cred()->uid);
}

/* -------------------------------------------------------------------------
 * Syscall hook bridge for kpimg's hook_syscalln_override() / unhook_syscalln()
 *
 * kernel/base/hook.c (already compiled into kernelpatch.o via hook_engine.c)
 * provides hook_wrap()/hook_unwrap_remove() and _transit{0,4,8,12}, which
 * capture the hooked function's direct register arguments into fargs->args[].
 * 4.14 arm64 sys_call_table holds sys_xxx(arg0, ...) direct-argument functions
 * (no __arm64_sys_xxx(struct pt_regs *) wrapper, and no invoke_syscall), so
 * syscall_args() in syscall.h must take fargs->args directly, i.e.
 * has_syscall_wrapper = 0. Setting it to 1 would make syscall_argn() treat
 * arg0 (e.g. an fd) as a struct pt_regs * and fault in the FolkPatch hooks.
 * ------------------------------------------------------------------------- */
int has_syscall_wrapper = 0;

extern int hook_wrap(void *func, int32_t argno, void *before, void *after, void *udata);
extern void hook_unwrap_remove(void *func, void *before, void *after, int remove);

static void *kpimg_syscall_entry(int nr)
{
	void *func;

	if (!kp_sys_call_table || nr < 0 || nr >= __NR_syscalls)
		return NULL;
	func = (void *)kp_sys_call_table[nr];
	/* arm64 kernel text is in the top half of the address space. */
	if (!func || ((unsigned long)func & 0x8000000000000000ULL) == 0)
		return NULL;
	return func;
}

int hook_syscalln_override(int nr, int narg, void *before, void *after, void *udata)
{
	void *func = kpimg_syscall_entry(nr);

	if (!func)
		return 4095; /* HOOK_BAD_ADDRESS */
	return hook_wrap(func, narg, before, after, udata);
}

void unhook_syscalln(int nr, void *before, void *after)
{
	void *func = kpimg_syscall_entry(nr);

	if (func)
		hook_unwrap_remove(func, before, after, 1);
}

/* -------------------------------------------------------------------------
 * kstorage bridge: suaudit uses group 2 (KSTORAGE_SU_AUDIT_GROUP), which is
 * the third group allocated by the LKM (0 = SU list, 1 = exclude list).
 * ------------------------------------------------------------------------- */
int try_alloc_kstroage_group(void)
{
	return kp_kstorage_alloc_group();
}

int kstorage_group_size(int gid)
{
	return kp_kstorage_group_size(gid);
}

int write_kstorage(int gid, long did, void *data, int offset, int len, bool data_is_user)
{
	return kp_kstorage_write(gid, did, data, offset, len, data_is_user);
}

int read_kstorage(int gid, long did, void *data, int offset, int len, bool data_is_user)
{
	return kp_kstorage_read(gid, did, data, offset, len, data_is_user);
}

int list_kstorage_ids(int gid, long *ids, int idslen, bool data_is_user)
{
	return kp_kstorage_list_ids(gid, ids, idslen, data_is_user);
}

int remove_kstorage(int gid, long did)
{
	return kp_kstorage_remove(gid, did);
}

/* -------------------------------------------------------------------------
 * Upstream kpimg supercalls that have no LKM counterpart yet
 * ------------------------------------------------------------------------- */
#define KP_SHIM_SUPER_KEY_LEN 128
static char kp_shim_superkey[KP_SHIM_SUPER_KEY_LEN] = "su";
static bool kp_shim_auth_root_key;

const char *get_superkey(void)
{
	return kp_shim_superkey;
}

void reset_superkey(const char *key)
{
	unsigned long len;

	if (!key)
		return;
	len = strnlen(key, KP_SHIM_SUPER_KEY_LEN - 1);
	memset(kp_shim_superkey, 0, sizeof(kp_shim_superkey));
	memcpy(kp_shim_superkey, key, len);
}

void enable_auth_root_key(bool enable)
{
	kp_shim_auth_root_key = enable;
}

int has_preset_superkey(void)
{
	return 1;
}

static long kp_shim_skey_get(char __user *out_key, int out_len)
{
	const char *key = get_superkey();
	int klen = strlen(key);

	if (!out_key || out_len <= klen)
		return -ENOBUFS;
	if (compat_copy_to_user(out_key, key, klen + 1) != klen + 1)
		return -EFAULT;
	return 0;
}

static long kp_shim_skey_set(char __user *new_key)
{
	char buf[KP_SHIM_SUPER_KEY_LEN + 2] = { 0 };
	long copied = compat_strncpy_from_user(buf, new_key, sizeof(buf));
	unsigned long len;

	if (copied < 0)
		return copied;
	if (!copied)
		return -EFAULT;
	len = strnlen(buf, sizeof(buf));
	if (!len)
		return -EINVAL;
	if (len >= KP_SHIM_SUPER_KEY_LEN)
		return -E2BIG;
	reset_superkey(buf);
	memset(buf, 0, sizeof(buf));
	return 0;
}

static long kp_shim_skey_root_enable(int enable)
{
	enable_auth_root_key(!!enable);
	return 0;
}

static long kp_shim_klog(const char __user *msg)
{
	char buf[1024];
	long len = compat_strncpy_from_user(buf, msg, sizeof(buf));

	if (len <= 0)
		return -EINVAL;
	buf[sizeof(buf) - 1] = '\0';
	logki("user log: %s", buf);
	return 0;
}

static long kp_shim_panic(void)
{
	panic("!!!! kernel_patch panic !!!!");
	return 0;
}

/* Forward declarations for the independently compiled kpimg objects. */
extern long folkpatch_supercall(int is_authed, long cmd, long arg1, long arg2,
				long arg3, long arg4);
extern long kp_avc_policy_sc(long op, long arg2, long arg3, long arg4);
extern int folkpatch_suaudit_init(void);

/* Initialized after kp_syscall_table_init() and kp_sucompat_init(). */
int kp_kpimg_cap_init(void)
{
	int rc;

	kpimg_compat_log_init();
	rc = folkpatch_suaudit_init();
	if (rc)
		logkw("folkpatch suaudit init failed: %d\n", rc);
	return 0;
}

long kp_kpimg_supercall(long cmd, long a1, long a2, long a3, long a4)
{
	switch (cmd) {
	case SUPERCALL_KLOG:
		return kp_shim_klog((const char __user *)a1);
	case SUPERCALL_SKEY_GET:
		return kp_shim_skey_get((char __user *)a1, (int)a2);
	case SUPERCALL_SKEY_SET:
		return kp_shim_skey_set((char __user *)a1);
	case SUPERCALL_SKEY_ROOT_ENABLE:
		return kp_shim_skey_root_enable((int)a1);
	case SUPERCALL_AP_LOAD_PACKAGE_CONFIG:
		return kp_su_load_config();
	case SUPERCALL_KSTORAGE_REMOVE_GROUP:
		return -ENOSYS;
	case SUPERCALL_AVC_POLICY:
		return kp_avc_policy_sc(a1, a2, a3, a4);
	case SUPERCALL_BOOTLOG:
		print_bootlog();
		return 0;
	case SUPERCALL_PANIC:
		return kp_shim_panic();
	case SUPERCALL_TEST:
		return 0;
	default:
		break;
	}

	if ((cmd >= SUPERCALL_FOLKPATCH_MIN && cmd <= SUPERCALL_FOLKPATCH_MAX) ||
	    (cmd >= SUPERCALL_FOLKPATCH_AUDIT_MIN && cmd <= SUPERCALL_FOLKPATCH_AUDIT_MAX))
		return folkpatch_supercall(1, cmd, a1, a2, a3, a4);

	return -ENOSYS;
}
