#!/system/bin/sh
# Comprehensive ntfs3 read/write test - Phase 1: basic size matrix
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0
for i in 1 2 3; do umount /mnt/p1 2>/dev/null; umount /mnt/p2 2>/dev/null; done
for d in $(ls /dev/block/loop* 2>/dev/null); do $B/losetup -d $d 2>/dev/null; done
rmmod ntfs3 2>/dev/null; sleep 1
insmod /data/local/tmp/ntfs3_fix4.ko || { echo "INSMOD FAIL"; exit 1; }

# fresh image: 512MB for room
if [ ! -f /data/local/tmp/rw.img ]; then
  dd if=/dev/zero of=/data/local/tmp/rw.img bs=1M count=512 2>/dev/null
  $B/mkntfs -F -Q -L RWTEST /data/local/tmp/rw.img >/dev/null 2>&1
fi
IMG=/data/local/tmp/rw.img
L=$($B/losetup -f); $B/losetup $L $IMG; mkdir -p /mnt/p1
$B/mount -t ntfs3 -o rw $L /mnt/p1 || { echo "MOUNT FAIL"; exit 1; }
echo "== mounted: $(mount | grep /mnt/p1)"
echo "== 容量: $($B/df -h /mnt/p1 | tail -1)"
echo

D=/mnt/p1/basic
mkdir -p $D

echo "########## A. 单次写各尺寸 (A 重复数据) ##########"
for sz in 1 512 1023 4096 4097 65535 65536 65537 131072 1048576 1048577; do
  f=$D/w_$sz.bin
  head -c $sz /dev/zero | $BB tr '\000' 'A' > $f 2>/dev/null
  rc=$?
  a=$(stat -c%s $f 2>/dev/null)
  printf "  write %-8s rc=%d size=%-8s %s\n" "$sz" $rc "$a" \
    "$([ "$a" = "$sz" ] && echo OK || echo MISMATCH)"
done
sync

echo
echo "########## B. dd 各 block size 4MB ##########"
for bs in 512 1024 4096 8192 16384 65536 131072 1048576; do
  f=$D/dd_$bs.bin
  dd if=/dev/zero of=$f bs=$bs count=$((4194304/bs)) 2>/dev/null
  rc=$?
  a=$(stat -c%s $f 2>/dev/null)
  printf "  dd bs=%-8s rc=%d size=%-8s %s\n" "$bs" $rc "$a" \
    "$([ "$a" = "4194304" ] && echo OK || echo MISMATCH)"
done
sync

echo
echo "########## C. 追加写 (append) ##########"
f=$D/app.bin
: > $f
for i in 1 2 3 4 5; do
  head -c 100000 /dev/zero | $BB tr '\000' "$i" >> $f 2>/dev/null
done
sync
echo "  5x100000 append: size=$(stat -c%s $f) (应500000)"
echo "  md5=$(md5sum $f|cut -d' ' -f1)"

echo
echo "########## D. 覆盖写 (in-place overwrite) ##########"
f=$D/ovr.bin
head -c 1048576 /dev/zero | $BB tr '\000' 'X' > $f
sync
dd if=/dev/zero of=$f bs=4096 count=1 seek=128 conv=notrunc 2>/dev/null
sync
echo "  1MB 全X, 覆盖 offset=524288 一页为0"
# verify: bytes 524288..528384 should be 0, rest X
$BB dd if=$f bs=4096 skip=128 count=1 2>/dev/null | $BB od -An -tx1 | head -1 | sed 's/^/  该页首字节: /'
$BB dd if=$f bs=4096 skip=129 count=1 2>/dev/null | $BB od -An -tx1 | head -1 | sed 's/^/  下一页首字节(应58=X): /'

echo
echo "########## E. 大文件分块顺序写 32MB ##########"
f=$D/big32.bin
dd if=/dev/urandom of=$f bs=1M count=32 2>/dev/null
rc=$?
sync
echo "  rc=$rc size=$(stat -c%s $f) blocks=$(stat -c%b $f)"
echo "  md5=$(md5sum $f|cut -d' ' -f1)"

echo
echo "########## F. 冷读回校验 ##########"
md5sum $D/big32.bin | cut -d' ' -f1 > /data/local/tmp/exp_big32.txt
echo "  已保存期望 md5"

echo
echo "########## G. dmesg ##########"
dmesg | grep -iE "ntfs3:|WARNING|BUG|corrupt|error" | tail -8
echo
echo "DONE phase1"
