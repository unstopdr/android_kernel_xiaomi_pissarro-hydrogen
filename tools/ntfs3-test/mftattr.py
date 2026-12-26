#!/usr/bin/env python3
"""mftattr.py - dump NTFS MFT record attributes straight from a raw image.

Why this exists: the decisive question for the compressed-attribute behaviour
is whether a file's ATTR_DATA is RESIDENT (data inlined in the MFT record) or
NONRESIDENT (clusters allocated).  ntfs3 refuses to change the compressed or
sparse bit on a nonresident non-empty attribute, so being able to see the
resident flag offline is what separates "the driver rejected this" from "the
driver could not have accepted this".  ntfsinfo was not usable on the device
(no output for -F), hence a standalone parser.

Usage:
    mftattr.py <image>                 list every named record, show DATA layout
    mftattr.py <image> --name res.txt  only records whose name matches
    mftattr.py <image> --rec 16        dump one record's attribute list
    mftattr.py <image> --all           include metadata files ($MFT, ...)

Reads only the first 512 KiB plus the MFT run, so it works on a truncated copy.

Caveats: single-chunk MFT only (the run at 0x30).  Good enough for images made
with mkntfs -Q and a few hundred files; not a general ntfs reader.
"""
import struct
import sys

ATTR_NAMES = {
    0x10: 'STD_INFO', 0x20: 'ATTR_LIST', 0x30: 'FILE_NAME', 0x40: 'OBJ_ID',
    0x50: 'SEC_DESC', 0x60: 'VOL_NAME', 0x70: 'VOL_INFO', 0x80: 'DATA',
    0x90: 'INDEX_ROOT', 0xA0: 'INDEX_ALLOC', 0xB0: 'BITMAP', 0xC0: 'REPARSE',
    0xD0: 'EA_INFO', 0xE0: 'EA', 0x100: 'LOG_UTIL',
}

FA_BITS = [
    (0x0001, 'readonly'), (0x0002, 'hidden'), (0x0004, 'system'),
    (0x0010, 'directory'), (0x0020, 'archive'), (0x0080, 'normal'),
    (0x0100, 'temporary'), (0x0200, 'sparse'), (0x0400, 'reparse'),
    (0x0800, 'compressed'), (0x1000, 'offline'), (0x2000, 'notindexed'),
    (0x4000, 'encrypted'),
]

AFLAG_BITS = [(0x0001, 'COMPRESSED'), (0x4000, 'ENCRYPTED'),
              (0x8000, 'SPARSED')]


def boot(img):
    with open(img, 'rb') as f:
        b = f.read(512)
    if len(b) < 512 or b[3:11] != b'NTFS    ':
        sys.exit(f"{img}: not an NTFS image")
    bps = struct.unpack('<H', b[11:13])[0]
    spc = b[13]
    return bps, spc, bps * spc


def read_rec(img, idx, csz, mft_lcn):
    with open(img, 'rb') as f:
        f.seek(mft_lcn * csz + idx * csz)
        return bytearray(f.read(csz))


def apply_fixup(r):
    """Replace each sector's trailing USA value with the original bytes.

    Without this the tail of the last attribute in every record is garbage,
    which silently corrupts sizes - the bug that made the first version of
    this script report nothing.
    """
    usa_off = struct.unpack('<H', r[4:6])[0]
    usa_cnt = struct.unpack('<H', r[6:8])[0]
    if not usa_off or usa_cnt < 2 or usa_off + usa_cnt * 2 > len(r):
        return r
    usn = bytes(r[usa_off:usa_off + 2])
    per = len(r) // usa_cnt
    for i in range(1, usa_cnt):
        p = i * per - 2
        if 0 <= p and p + 2 <= len(r):
            r[p:p + 2] = usn
    return r


def walk_attrs(r):
    """Yield (type, offset, length, nonresident, attr_flags)."""
    off = struct.unpack('<H', r[0x14:0x16])[0]
    used = struct.unpack('<I', r[0x18:0x1C])[0]
    while off + 8 <= min(used, len(r)):
        t = struct.unpack('<I', r[off:off + 4])[0]
        if t == 0xFFFFFFFF:
            return
        alen = struct.unpack('<I', r[off + 4:off + 8])[0]
        if alen < 8 or off + alen > len(r):
            return
        nonres = r[off + 8]
        aflags = struct.unpack('<H', r[off + 0x0C:off + 0x0E])[0]
        yield t, off, alen, nonres, aflags
        off += alen


def get_name(r):
    for t, off, alen, nonres, aflags in walk_attrs(r):
        if t != 0x30:
            continue
        voff = struct.unpack('<H', r[off + 0x14:off + 0x16])[0]
        base = off + voff            # FILE_NAME value starts here
        nlen = r[base + 0x40]        # name_len lives at value+0x40, NOT in hdr
        try:
            return r[base + 0x42:base + 0x42 + nlen * 2].decode('utf-16-le')
        except UnicodeDecodeError:
            return None
    return None


def get_fa(r):
    """File attributes live in STD_INFO's value at +0x20.

    NOT in the record header: there is no such field there.  0x38 is where
    the attribute area starts, so reading u32 at 0x38 yields the first
    attribute's type (usually 0x10 = STD_INFO) - which is why an earlier
    version of this script labelled every file as a directory.
    """
    for t, off, alen, nonres, aflags in walk_attrs(r):
        if t != 0x10 or nonres:
            continue
        voff = struct.unpack('<H', r[off + 0x14:off + 0x16])[0]
        return struct.unpack('<I', r[off + voff + 0x20:off + voff + 0x24])[0]
    return 0


def describe_data(r):
    """Return a one-line description of every DATA attribute in the record."""
    out = []
    for t, off, alen, nonres, aflags in walk_attrs(r):
        if t != 0x80:
            continue
        fl = [n for b, n in AFLAG_BITS if aflags & b]
        flags = ','.join(fl) if fl else '-'
        if nonres:
            cu = r[off + 0x0A]
            asz = struct.unpack('<Q', r[off + 0x28:off + 0x30])[0]
            dsz = struct.unpack('<Q', r[off + 0x30:off + 0x38])[0]
            out.append(f"NONRESIDENT data_size={dsz} alloc={asz} "
                       f"c_unit={cu} flags={flags}")
        else:
            dsz = struct.unpack('<I', r[off + 0x10:off + 0x14])[0]
            out.append(f"RESIDENT     data_size={dsz} flags={flags}")
    return out


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    img = sys.argv[1]
    want_name = None
    want_rec = None
    show_all = '--all' in sys.argv
    if '--name' in sys.argv:
        want_name = sys.argv[sys.argv.index('--name') + 1]
    if '--rec' in sys.argv:
        want_rec = int(sys.argv[sys.argv.index('--rec') + 1])

    bps, spc, csz = boot(img)
    with open(img, 'rb') as f:
        f.seek(0x30)
        mft_lcn = struct.unpack('<q', f.read(8))[0]
    print(f"# {img}: {bps}B/sector, {spc} sectors/cluster, "
          f"cluster={csz}, mft_lcn={mft_lcn}")

    recs = []
    for idx in range(0, 512):
        r = apply_fixup(read_rec(img, idx, csz, mft_lcn))
        if r[:4] != b'FILE':
            continue
        name = get_name(r)
        if name is None:
            continue
        recs.append((idx, name, r))

    if want_rec is not None:
        for idx, name, r in recs:
            if idx != want_rec:
                continue
            fa = get_fa(r)
            bits = ' '.join(n for b, n in FA_BITS if fa & b)
            print(f"\nrec {idx} {name!r}  std_fa=0x{fa:08x} {bits}")
            for t, off, alen, nonres, aflags in walk_attrs(r):
                fl = [n for b, n in AFLAG_BITS if aflags & b]
                extra = ' ' + ','.join(fl) if fl else ''
                print(f"  @0x{off:04x} {ATTR_NAMES.get(t, hex(t)):12s} "
                      f"len={alen:3d} nonres={nonres}{extra}")
        return

    shown = 0
    for idx, name, r in recs:
        if want_name and name != want_name:
            continue
        if not show_all and not want_name and name.startswith('$'):
            continue
        fa = get_fa(r)
        bits = ' '.join(n for b, n in FA_BITS if fa & b)
        datas = describe_data(r)
        print(f"\nrec {idx:3d} {name!r}  std_fa=0x{fa:08x} {bits}")
        for d in datas:
            print(f"   DATA {d}")
        if not datas:
            print("   (no DATA attribute)")
        shown += 1
    print(f"\n{shown} record(s) shown")


if __name__ == '__main__':
    main()
