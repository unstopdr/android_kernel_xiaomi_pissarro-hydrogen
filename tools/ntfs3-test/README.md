# ntfs3 test tooling

Host-side tools and on-device scripts used to validate the ntfs3 backport on
`pissarro` (Redmi Note 12, MT6877, kernel 4.14.357-Hydrogen-v3.2).

These were originally written under `/tmp`. `/tmp` here is **root ext4, not
tmpfs**, but `systemd-tmpfiles` still sweeps it after 30 days, so the sources
live here now. Build output is not tracked - rebuild it.

## nmeta - NTFS metadata reader/writer

Static aarch64 binary, no libc, raw syscalls only. Reads and writes two
different metadata layers:

| layer | channel |
| --- | --- |
| NTFS file attributes | `system.ntfs_attrib` xattr, u32 little-endian |
| POSIX perm/owner | `$LXUID` / `$LXGID` / `$LXMOD` EAs, written by the driver |
| VFS timestamps | `utimensat` |

### Build

```sh
CLANG=/mnt/d/aospclang/r563880c/src/clang-r563880/bin/clang
$CLANG --target=aarch64-linux-android21 -static -nostdlib -ffreestanding \
       -fno-builtin -fno-stack-protector -O2 -Wall -o nmeta nmeta.c
```

Push and **chmod after every push** - `adb push` does not preserve the mode:

```sh
adb push nmeta /data/local/tmp/nmeta
adb shell chmod 0755 /data/local/tmp/nmeta
```

### Commands

```
nmeta get <path>                all metadata
nmeta raw <path>                ntfs_attrib hex only
nmeta set <path> <hex>          write system.ntfs_attrib
nmeta "+hidden,+system" <path>  add bits (comma list, per-item sign)
nmeta "-hidden,+readonly" <path>  remove and add in one call
nmeta times <path> <mtime> [atime]
nmeta mode <path> <octal>
nmeta own <path> <uid> <gid>
nmeta xtar <path>               list xattrs
nmeta xget <path> <name>        read xattr as hex
nmeta xset <path> <name> <hex>  write xattr, two hex digits per byte
nmeta xrm <path> <name>
nmeta dump <dir>                recursive listing
nmeta cmp <a> <b>               field-by-field metadata diff
nmeta selftest <dir>            round-trip verification
```

### Verified behaviour (driver-specific, do not assume otherwise)

1. `system.ntfs_attrib` does **not** appear in `listxattr`. `ntfs_listxattr()`
   only walks the EA chain (xattr.c:689), while the attrib handlers take a
   private path (xattr.c:732). They are disjoint by design.
2. `$LXMOD` holds POSIX mode as a **little-endian u32**. `nmeta xget` prints
   raw bytes in order, so a mode of `0100644` (0x81a4) shows as
   `a4810000` - that is the byte stream, not a number. Decode it with
   `od -An -tu4 -j0 -N4` or read it backwards. The driver writes
   `cpu_to_le32(inode->i_mode)` at xattr.c:927.
3. The directory bit is forced by the driver: `xattr.c:838` does
   `if (S_ISDIR) new_fa |= FILE_ATTRIBUTE_DIRECTORY;`, so asking for `0x22`
   on a directory stores `0x10000022`.
4. `+compressed` on a **nonresident, non-empty** attribute is refused with
   `-EOPNOTSUPP`. The real condition is residency, not emptiness: the guard in
   `ni_new_attr_flags()` is

   ```c
   if (!attr->non_res)
           goto out;                  /* resident: allowed, no size check */
   if (attr->nres.data_size) {        /* nonresident + non-empty: refuse */
           return -EOPNOTSUPP;
   }
   ```

   Upstream `master` is line-for-line identical here (only indentation and a
   leading `ni = ni->base;` differ), so this is not a backport artefact.

   Practically it still looks like "empty files only", because **ntfs3 never
   creates resident DATA attributes** - even a 0-byte file lands as
   `NONRESIDENT data_size=0` - so the empty-file case is the only one you can
   reach with files ntfs3 itself made. ntfs-3g and Windows do create resident
   files, and those accept the compressed bit regardless of size:

   | file | created by | DATA layout | `set 0x800` |
   | --- | --- | --- | --- |
   | `one.bin` (1 B) | ntfs3 | NONRESIDENT data_size=1 | refused |
   | `emp.bin` (0 B) | ntfs-3g | RESIDENT data_size=0 | accepted |
   | `res.txt` (30 B) | ntfs-3g | RESIDENT data_size=30 | accepted, content intact |

   Setting the bit on a resident file only flips a flag - the data is inlined
   in the MFT, so nothing is compressed. Whether the later transition to
   nonresident actually compresses is a separate question and has **not** been
   verified; that was inferred from reading `attr_set_size()`, not measured.
5. ntfs3 has **no alternate data stream support** via `file:stream`. A colon
   is an ordinary filename character - verified on device.

## Other tools

- `iot.c` - raw-syscall I/O exerciser (mmap / O_DIRECT / random / compare /
  selftest). Built the same way as nmeta.
- `setfa.c`, `wt3.c`, `wtest*.c`, `dbg.c` - earlier focused probes.
- `volflags.py <img>` - parse `$Volume` (MFT record 3), decode
  `VOLUME_INFO::flags` from the raw image without mounting.
- `mftattr.py <img>` - dump MFT record attributes straight from a raw image.
  Prints whether each file's `ATTR_DATA` is RESIDENT or NONRESIDENT, its
  attribute flags and its `std_fa`. This is the tool that settled the
  compressed-attribute question: `--name res.txt`, `--rec 16`, `--all` to
  include `$`-files. Needs only the first 512 KiB plus the MFT run, so it
  works on a partially pulled image. Single-chunk MFT only.

  Note it reads `std_fa` from `STD_INFO`'s value at `+0x20`. The record header
  has no such field: offset 0x38 is the start of the attribute area, so
  reading u32 there returns the first attribute type (0x10) and makes every
  file look like a directory. That mistake was made once here.
- `setdirty.py <img> set|clear|show` - force/clear/read the NTFS dirty bit
  offline. Needed because a plain `umount` or SIGKILL does not set it.
- `p1..p10.sh`, `ro1.sh`, `ro2.sh` - on-device test batteries. Run as root
  via `su`; each wraps its work in `timeout`.

### Device prerequisites for any ntfs3 test

```sh
/data/adb/modules/ceshi/kpmctl su unload DevSafe   # else losetup is blocked
setenforce 0                                       # else writes fail to associate
insmod /data/local/tmp/ntfs3_fix4.ko
```

Restore afterwards:

```sh
setenforce 1
/data/adb/modules/ceshi/kpmctl su load /data/adb/modules/ceshi/kpm/DevSafe-2.0.kpm
```

termux binaries need `LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib`;
`losetup`/`mount` come from there, while `mkntfs`/`md5sum`/`fallocate` come
from `/data/adb/ap/bin/busybox`.

Two `losetup` traps on this build:

- `-r` cannot be combined with `-f`: get the slot first, then
  `losetup -r $LOOP $IMG`.
- `blockdev --setrw` will clear the read-only flag, so block-layer read-only
  is not something root cannot undo.
