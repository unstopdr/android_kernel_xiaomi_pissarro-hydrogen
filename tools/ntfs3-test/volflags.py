#!/usr/bin/env python3
"""Parse $Volume (MFT record 3) ATTR_VOL_INFO flags from a raw NTFS image.
Authoritative dirty-bit reader - does not trust ntfsinfo's formatting."""
import struct
import sys

def main(path):
    with open(path, "rb") as f:
        img = f.read()

    # Boot sector
    bytes_per_sector = struct.unpack_from("<H", img, 0x0B)[0]
    sectors_per_cluster = img[0x0D]
    mft_lcn = struct.unpack_from("<Q", img, 0x30)[0]
    cluster_size = bytes_per_sector * sectors_per_cluster
    mft_off = mft_lcn * cluster_size

    print(f"bytes_per_sector={bytes_per_sector} sectors_per_cluster={sectors_per_cluster}")
    print(f"cluster_size={cluster_size} mft_lcn={mft_lcn} mft_off={mft_off}")

    # FILE record 3 = $Volume
    rec_size = 1024
    rec = img[mft_off + 3 * rec_size: mft_off + 4 * rec_size]

    magic = rec[0:4]
    usa_ofs = struct.unpack_from("<H", rec, 4)[0]
    usa_cnt = struct.unpack_from("<H", rec, 6)[0]
    print(f"record magic={magic!r} usa_ofs={usa_ofs} usa_cnt={usa_cnt}")

    # Apply fixups
    rec = bytearray(rec)
    usa = rec[usa_ofs: usa_ofs + usa_cnt * 2]
    for i in range(1, usa_cnt):
        off = i * bytes_per_sector - 2
        rec[off:off + 2] = usa[i * 2: i * 2 + 2]

    attr_off = struct.unpack_from("<H", rec, 0x14)[0]
    print(f"first attr offset=0x{attr_off:x}")

    # Walk attributes
    off = attr_off
    while off < rec_size - 8:
        atype = struct.unpack_from("<I", rec, off)[0]
        if atype == 0xFFFFFFFF:
            print("  [end marker]")
            break
        alen = struct.unpack_from("<I", rec, off + 4)[0]
        if alen == 0 or alen > 0x10000:
            print(f"  bad attr len {alen} at 0x{off:x}")
            break
        non_res = rec[off + 8]
        name_len = rec[off + 9]
        name_off = struct.unpack_from("<H", rec, off + 10)[0]
        flags = struct.unpack_from("<H", rec, off + 12)[0]
        name = ""
        if name_len:
            name = rec[off + name_off: off + name_off + name_len * 2].decode(
                "utf-16-le", "replace")
        print(f"  attr type=0x{atype:x} len={alen} nonres={non_res} flags=0x{flags:x} name={name!r}")

        if atype == 0x70:  # ATTR_VOL_INFO
            data_len = struct.unpack_from("<I", rec, off + 16)[0]
            data_off = struct.unpack_from("<H", rec, off + 20)[0]
            data = rec[off + data_off: off + data_off + data_len]
            print(f"    VOL_INFO data_len={data_len} data_off=0x{data_off:x}")
            print(f"    raw={data.hex()}")
            if len(data) >= 0x0C:
                res1 = struct.unpack_from("<Q", data, 0)[0]
                major = data[8]
                minor = data[9]
                vflags = struct.unpack_from("<H", data, 0x0A)[0]
                print(f"    major={major} minor={minor}")
                print(f"    VOLUME_FLAGS = 0x{vflags:04x}")
                print(f"    DIRTY bit (0x0001) = {vflags & 1}")
                print(f"    RESIZE_LOG_FILE (0x0002) = {(vflags >> 1) & 1}")
                print(f"    UPGRADE_ON_MOUNT (0x0004) = {(vflags >> 2) & 1}")
                print(f"    MOUNTED_ON_NT4 (0x0008) = {(vflags >> 3) & 1}")
                print(f"    DELETE_USN_UNDERWAY (0x0010) = {(vflags >> 4) & 1}")
                print(f"    MODIFIED_BY_CHKDSK (0x8000) = {(vflags >> 15) & 1}")
        off += alen

if __name__ == "__main__":
    main(sys.argv[1])
