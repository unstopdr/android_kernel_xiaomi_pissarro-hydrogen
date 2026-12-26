#!/usr/bin/env python3
"""Force the NTFS VOLUME_FLAG_DIRTY bit in a raw image's $Volume record."""
import struct
import sys


def main(path, mode):
    with open(path, "r+b") as f:
        img = bytearray(f.read())

    bytes_per_sector = struct.unpack_from("<H", img, 0x0B)[0]
    sectors_per_cluster = img[0x0D]
    mft_lcn = struct.unpack_from("<Q", img, 0x30)[0]
    cluster_size = bytes_per_sector * sectors_per_cluster
    mft_off = mft_lcn * cluster_size

    rec_off = mft_off + 3 * 1024
    rec = bytearray(img[rec_off: rec_off + 1024])

    usa_ofs = struct.unpack_from("<H", rec, 4)[0]
    usa_cnt = struct.unpack_from("<H", rec, 6)[0]
    usa = bytes(rec[usa_ofs: usa_ofs + usa_cnt * 2])
    for i in range(1, usa_cnt):
        off = i * bytes_per_sector - 2
        rec[off:off + 2] = usa[i * 2: i * 2 + 2]

    attr_off = struct.unpack_from("<H", rec, 0x14)[0]
    off = attr_off
    while off < 1024 - 8:
        atype = struct.unpack_from("<I", rec, off)[0]
        if atype == 0xFFFFFFFF:
            break
        alen = struct.unpack_from("<I", rec, off + 4)[0]
        if atype == 0x70:
            data_off = struct.unpack_from("<H", rec, off + 20)[0]
            flags_pos = off + data_off + 0x0A
            old = struct.unpack_from("<H", rec, flags_pos)[0]
            if mode == "set":
                new = old | 0x0001
            elif mode == "clear":
                new = old & ~0x0001
            else:
                print(f"current=0x{old:04x} dirty={old & 1}")
                return
            struct.unpack_from  # noqa
            struct.pack_into("<H", rec, flags_pos, new)
            print(f"VOLUME_FLAGS 0x{old:04x} -> 0x{new:04x} (dirty={new & 1})")

            # restore fixups before writing back
            for i in range(1, usa_cnt):
                o = i * bytes_per_sector - 2
                rec[o:o + 2] = usa[i * 2: i * 2 + 2]
            img[rec_off: rec_off + 1024] = rec
            with open(path, "wb") as g:
                g.write(img)
            print("written")
            return
        off += alen
    print("ATTR_VOL_INFO not found")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "show")
