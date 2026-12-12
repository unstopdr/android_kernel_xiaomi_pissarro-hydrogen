#!/system/bin/sh
# Definitive dirty-bit test: read the $Volume MFT record from the block device
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0

IMG=/data/local/tmp/dbg2.img
rm -f $IMG
dd if=/dev/zero of=$IMG bs=1M count=64 2>/dev/null
$B/mkntfs -F -Q -L DBG2 $IMG >/dev/null 2>&1

L=$($B/losetup -f); $B/losetup $L $IMG
echo "loop=$L"
mkdir -p /mnt/dbg2

echo "=== [1] 挂载前 raw bytes (Volume Info 属性) ==="
# $Volume is MFT record 3. Dump a chunk and locate the VOL_INFO attr (0x70)
$BB hexdump -C -s $((3*1024)) -n 1024 $L 2>/dev/null | head -8

echo
echo "=== [2] rw 挂载 ==="
$B/mount -t ntfs3 -o rw $L /mnt/dbg2; echo "  mount=$?"

echo
echo "=== [3] 挂载后立即读 raw (未写) ==="
$BB hexdump -C -s $((3*1024)) -n 1024 $L 2>/dev/null | head -8

echo
echo "=== [4] 创建一个新文件 (触发 NTFS_DIRTY_DIRTY) ==="
echo hello > /mnt/dbg2/created.txt; echo "  create rc=$?"
sync
sleep 2

echo
echo "=== [5] 创建后读 raw ==="
$BB hexdump -C -s $((3*1024)) -n 1024 $L 2>/dev/null | head -8

echo
echo "=== [6] 干净卸载 ==="
$B/umount /mnt/dbg2; echo "  umount=$?"
sleep 1
echo "=== [7] 卸载后读 raw (dirty 应被清除) ==="
$BB hexdump -C -s $((3*1024)) -n 1024 $L 2>/dev/null | head -8
$B/losetup -d $L

echo
echo "DONE dbg2"
