#!/system/bin/sh
# Phase 5: error paths - ENOSPC, read-only, dirty volume, boundary
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0

echo "########## A. 满盘写入 (ENOSPC 行为) ##########"
# small 16MB image to fill quickly
dd if=/dev/zero of=/data/local/tmp/tiny.img bs=1M count=16 2>/dev/null
$B/mkntfs -F -Q -L TINY /data/local/tmp/tiny.img >/dev/null 2>&1
LT=$($B/losetup -f); $B/losetup $LT /data/local/tmp/tiny.img
mkdir -p /mnt/tiny
$B/mount -t ntfs3 -o rw $LT /mnt/tiny; echo "  mount=$?"
echo "  容量: $($B/df -h /mnt/tiny|tail -1)"

# fill with 1MB chunks until failure
echo "  --- 逐步填充 ---"
i=0
while [ $i -lt 40 ]; do
  i=$((i+1))
  dd if=/dev/urandom of=/mnt/tiny/fill$i.bin bs=1M count=1 2>/dev/null
  rc=$?
  if [ $rc -ne 0 ]; then
    echo "  第 $i 个 1MB 写入失败 rc=$rc (ENOSPC 预期)"
    break
  fi
done
sync
echo "  已写文件数=$((i-1)) 可用=$($B/df /mnt/tiny|tail -1|awk '{print $4}')KB"

# try one more write, must fail cleanly not hang
echo "  --- 满盘后继续写 (必须有界失败, 不挂死) ---"
START=$(date +%s)
dd if=/dev/urandom of=/mnt/tiny/over.bin bs=1M count=4 2>/dev/null
RC=$?
END=$(date +%s)
echo "  满盘写4MB: rc=$RC 耗时=$((END-START))s (rc非0 且 耗时应<30s)"
echo "  over.bin size=$(stat -c%s /mnt/tiny/over.bin 2>/dev/null || echo none)"

echo "  --- 满盘写小文件 ---"
START=$(date +%s)
echo "tiny" > /mnt/tiny/small.txt 2>/dev/null
RC=$?
END=$(date +%s)
echo "  小文件写: rc=$RC 耗时=$((END-START))s"

echo "  --- 校验已有文件未损坏 ---"
$BB md5sum /mnt/tiny/fill1.bin 2>/dev/null | sed 's/^/    fill1: /'

$B/umount /mnt/tiny 2>/dev/null; $B/losetup -d $LT 2>/dev/null

echo
echo "########## B. 只读挂载 ##########"
IMG=/data/local/tmp/rw.img
LR=$($B/losetup -f); $B/losetup $LR $IMG
mkdir -p /mnt/ro1
$B/mount -t ntfs3 -o ro $LR /mnt/ro1; echo "  mount ro=$?"
mount | grep /mnt/ro1
echo "  --- 读已存在文件 ---"
head -c 16 /mnt/ro1/basic/w_4096.bin 2>/dev/null | $BB od -An -c | head -1 | sed 's/^/    /'
echo "  --- 尝试写 (必须失败) ---"
echo test > /mnt/ro1/nope.txt 2>/dev/null; echo "    写文件 rc=$? (应非0)"
[ -f /mnt/ro1/basic/w_4096.bin ] && { printf 'XX' | dd of=/mnt/ro1/basic/w_4096.bin bs=1 seek=0 conv=notrunc 2>/dev/null; echo "    覆盖写 rc=$? (应非0)"; }
mkdir /mnt/ro1/nodir 2>/dev/null; echo "    建目录 rc=$? (应非0)"
rm -f /mnt/ro1/basic/w_4096.bin 2>/dev/null; echo "    删除 rc=$? (应非0)"
echo "  --- 只读下文件仍在 ---"
[ -f /mnt/ro1/basic/w_4096.bin ] && echo "    PASS w_4096.bin 仍存在 size=$(stat -c%s /mnt/ro1/basic/w_4096.bin)" || echo "    FAIL 文件消失!"
$B/umount /mnt/ro1 2>/dev/null; $B/losetup -d $LR 2>/dev/null

echo
echo "########## C. 脏卷检测 ##########"
# mark volume dirty by mounting rw and killing without sync? Use a copy of dirty image
DC=/data/local/tmp/dirtyc.img
dd if=/dev/zero of=$DC bs=1M count=64 2>/dev/null
$B/mkntfs -F -Q -L DIRTY $DC >/dev/null 2>&1
LD=$($B/losetup -f); $B/losetup $LD $DC
mkdir -p /mnt/dirty
$B/mount -t ntfs3 -o rw $LD /mnt/dirty 2>/dev/null
echo "  rw mount=$?"
dd if=/dev/urandom of=/mnt/dirty/f.bin bs=1M count=8 2>/dev/null
sync
# force dirty flag by writing then not cleanly unmounting: use -l
$B/umount -l /mnt/dirty 2>/dev/null
sleep 1
$B/losetup -d $LD 2>/dev/null
sleep 1
LD2=$($B/losetup -f); $B/losetup $LD2 $DC
mkdir -p /mnt/dirty2
$B/mount -t ntfs3 -o rw $LD2 /mnt/dirty2 2>&1; RC=$?
echo "  脏卷 rw 挂载 rc=$RC (若脏则应为非0 且提示 dirty)"
$B/umount /mnt/dirty2 2>/dev/null
$B/mount -t ntfs3 -o ro $LD2 /mnt/dirty2 2>&1; echo "  脏卷 ro 挂载 rc=$? (只读应成功)"
[ -f /mnt/dirty2/f.bin ] && echo "    可读 size=$(stat -c%s /mnt/dirty2/f.bin) md5=$(md5sum /mnt/dirty2/f.bin|cut -d' ' -f1)"
$B/umount /mnt/dirty2 2>/dev/null
$B/losetup -d $LD2 2>/dev/null

echo
echo "########## D. dmesg ##########"
dmesg | grep -iE "ntfs3:|WARNING|BUG|ENOSPC|dirty" | tail -10
echo
echo "DONE phase5"
