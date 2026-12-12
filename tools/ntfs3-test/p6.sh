#!/system/bin/sh
# Create a genuinely dirty NTFS image and verify ntfs3 dirty-volume protection
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0

SRC=/data/local/tmp/dt_src.img
SNP=/data/local/tmp/dt_dirty.img
rm -f $SRC $SNP
dd if=/dev/zero of=$SRC bs=1M count=64 2>/dev/null
$B/mkntfs -F -Q -L DTSRC $SRC >/dev/null 2>&1
echo "== 源镜像已建 =="

# 1) mount rw -> kernel sets VOLUME_FLAG_DIRTY on disk
L=$($B/losetup -f); $B/losetup $L $SRC
mkdir -p /mnt/dsrc
$B/mount -t ntfs3 -o rw $L /mnt/dsrc || { echo "MOUNT FAIL"; exit 1; }
dd if=/dev/urandom of=/mnt/dsrc/payload.bin bs=1M count=8 2>/dev/null
sync
echo "== 已可写挂载并写入 8MB payload =="

# 2) snapshot the RAW backing file WHILE STILL MOUNTED -> dirty bit set
dd if=$SRC of=$SNP bs=1M 2>/dev/null
sync
echo "== 已快照 raw 镜像 (挂载中, dirty 位应为1) =="

# 3) clean unmount the source
$B/umount /mnt/dsrc; $B/losetup -d $L
echo "== 源卷已干净卸载 =="

echo
echo "########## 验证快照为脏卷 ##########"
L2=$($B/losetup -f); $B/losetup $L2 $SNP
mkdir -p /mnt/dchk
echo "--- rw 挂载脏卷 (应被拒绝) ---"
OUT=$($B/mount -t ntfs3 -o rw $L2 /mnt/dchk 2>&1); RC=$?
echo "  rc=$RC"
echo "  msg=$OUT"
if [ $RC -ne 0 ]; then echo "  >>> PASS 脏卷被拒绝 rw 挂载"; else echo "  >>> FAIL 脏卷竟然允许 rw"; $B/umount /mnt/dchk; fi

echo
echo "--- rw + force 挂载脏卷 (应允许) ---"
$B/mount -t ntfs3 -o rw,force $L2 /mnt/dchk 2>&1; RC2=$?
echo "  rc=$RC2"
if [ $RC2 -eq 0 ]; then
  echo "  >>> PASS force 覆盖生效"
  echo "  payload size=$(stat -c%s /mnt/dchk/payload.bin 2>/dev/null)"
  echo "  payload md5=$(md5sum /mnt/dchk/payload.bin 2>/dev/null|cut -d' ' -f1)"
  $B/umount /mnt/dchk
else
  echo "  >>> FAIL force 未生效"
fi

echo
echo "--- ro 挂载脏卷 (应允许, 且不写) ---"
$B/mount -t ntfs3 -o ro $L2 /mnt/dchk 2>&1; RC3=$?
echo "  rc=$RC3"
if [ $RC3 -eq 0 ]; then
  echo "  >>> PASS 只读可挂"
  echo "  payload size=$(stat -c%s /mnt/dchk/payload.bin 2>/dev/null)"
  echo "  payload md5=$(md5sum /mnt/dchk/payload.bin 2>/dev/null|cut -d' ' -f1)"
  echo test > /mnt/dchk/nope.txt 2>/dev/null; echo "  写尝试 rc=$? (应非0)"
  $B/umount /mnt/dchk
else
  echo "  >>> ro 挂载失败 (不理想)"
fi
$B/losetup -d $L2 2>/dev/null

echo
echo "########## 对照: 干净卷应可 rw 挂载 ##########"
L3=$($B/losetup -f); $B/losetup $L3 $SRC
mkdir -p /mnt/dcln
$B/mount -t ntfs3 -o rw $L3 /mnt/dcln 2>&1; RC4=$?
echo "  干净卷 rw rc=$RC4 $([ $RC4 -eq 0 ] && echo '(PASS 正常)' || echo '(FAIL)')"
$B/umount /mnt/dcln 2>/dev/null; $B/losetup -d $L3 2>/dev/null

echo
echo "########## dmesg ##########"
dmesg | grep -iE "ntfs3:.*(dirty|force)|volume is dirty" | tail -6
echo "DONE dirty"
