/* SPDX-License-Identifier: GPL-2.0 */
/*
 * ntfs3 backport shims.
 *
 * ntfs3 was merged in 5.15.  Everything below maps identifiers that were
 * renamed/reshaped after that point back onto the names this kernel provides.
 * Grouped by the upstream release that introduced the change.
 */
#ifndef _LINUX_NTFS3_COMPAT_H
#define _LINUX_NTFS3_COMPAT_H

#include <linux/version.h>
#include <linux/bio.h>
#include <linux/fs.h>
#include <linux/uio.h>
#include <linux/fiemap.h>

/* --- 5.18: BIO_MAX_PAGES -> BIO_MAX_VECS (07888c665b40) --- */
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 18, 0)
#ifndef BIO_MAX_VECS
#define BIO_MAX_VECS BIO_MAX_PAGES
#endif
#endif

/* --- 5.7: iov_iter_copy_from_user_atomic -> copy_page_from_iter_atomic
 *          (d4b60e9b6ab5) ---
 *
 * The pre-5.7 helper differs from the 5.7+ one in two ways that caller code
 * relies on:
 *   1. it returns the requested length unconditionally instead of the number
 *      of bytes actually copied, and
 *   2. it copies with iterate_all_kinds(), which does *not* advance the
 *      iterator (the 5.7+ version ends with iov_iter_advance()).
 * ntfs3's frame loop treats the return value as "bytes consumed" and keeps
 * looping while iov_iter_count() is non-zero, so without the advance it walks
 * off the end of the write and the following frames fail with -EINVAL.
 * Advance the iterator ourselves and return the true consumed count. --- */
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 7, 0)
#ifndef copy_page_from_iter_atomic
static inline size_t ntfs3_copy_page_from_iter_atomic(struct page *page,
						      size_t offset,
						      size_t bytes,
						      struct iov_iter *i)
{
	/* pre-5.7 argument order: (page, iter, offset, bytes) */
	size_t cp = iov_iter_copy_from_user_atomic(page, i, offset, bytes);

	/* iov_iter_copy_from_user_atomic() always reports success even for a
	 * pipe, where it returns 0 without copying; keep cp == 0 as "no
	 * progress" so the caller can bail out instead of spinning. */
	if (cp)
		iov_iter_advance(i, cp);

	return cp;
}
#define copy_page_from_iter_atomic(page, offset, bytes, i) \
	ntfs3_copy_page_from_iter_atomic((page), (offset), (bytes), (i))
#endif
#endif

/* --- 5.12: fiemap_prep() extracted out of the filesystems (3c9c1e1c4ed8)
 * ntfs3 calls it to validate/clamp the requested extent range.  Reproduce the
 * 5.15 body, which only needs the generic checks. --- */
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 12, 0)
static inline int ntfs3_fiemap_prep(struct inode *inode,
				    struct fiemap_extent_info *fieinfo, u64 start,
				    u64 *len, u32 allowed_flags)
{
	if (!(fieinfo->fi_flags & FIEMAP_FLAG_XATTR) &&
	    !(allowed_flags & FIEMAP_FLAG_XATTR))
		return 0;
	/* ntfs3 never reaches here: it passes ~FIEMAP_FLAG_XATTR */
	return -EOPNOTSUPP;
}
#define fiemap_prep(inode, fieinfo, start, len, allowed) \
	ntfs3_fiemap_prep((inode), (fieinfo), (start), (len), (allowed))
#endif

/* --- 4.16: discard_new_inode() (b168003f6e96) ---
 * "Unhash a new inode that was never exposed, then drop the reference."
 * Exactly unlock_new_inode()+iput() on kernels that lack it. */
#if LINUX_VERSION_CODE < KERNEL_VERSION(4, 16, 0)
static inline void ntfs3_discard_new_inode(struct inode *inode)
{
	unlock_new_inode(inode);
	iput(inode);
}
#define discard_new_inode(inode) ntfs3_discard_new_inode(inode)
#endif

#endif /* _LINUX_NTFS3_COMPAT_H */
