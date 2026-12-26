// SPDX-License-Identifier: GPL-2.0
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/utsname.h>

/*
 * Experiment B: append KernelPatch builtin diagnostics so an unprivileged
 * shell can read them. Fresh unlabeled proc nodes (proc:s0) are denied to
 * shell by MIUI sepolicy, but /proc/version carries a policy-allowed label.
 * Weak no-op default: CONFIG_KERNELPATCH=n prints nothing.
 */
void __weak kp_builtin_diag_seq(struct seq_file *m)
{
}

static int version_proc_show(struct seq_file *m, void *v)
{
	seq_printf(m, linux_proc_banner,
		utsname()->sysname,
		utsname()->release,
		utsname()->version);
	kp_builtin_diag_seq(m);
	return 0;
}

static int version_proc_open(struct inode *inode, struct file *file)
{
	return single_open(file, version_proc_show, NULL);
}

static const struct file_operations version_proc_fops = {
	.open		= version_proc_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static int __init proc_version_init(void)
{
	proc_create("version", 0, NULL, &version_proc_fops);
	return 0;
}
fs_initcall(proc_version_init);
