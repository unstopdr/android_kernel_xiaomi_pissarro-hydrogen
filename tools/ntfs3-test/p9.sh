#!/system/bin/sh
# Does block-layer read-only (losetup -r / blockdev --setro) hold as an
# absolute barrier, even if ntfs3 tried to write or an error path fired?
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0
insmod /data/local/tmp/ntfs3_fix4.ko 2>/dev/null
lsmod | grep -q ntfs3 || { echo "FATAL: ntfs3 not loaded"; exit 1; }

IMG=/data/local/tmp/roblk.img
rm -f $IMG
dd if=/dev/zero of=$IMG bs=1M count=32 2>/dev/null
$B/mkntfs -F -Q -L ROBLK $IMG >/dev/null 2>&1

echo "########## [0] 工具能力探测 ##########"
$B/losetup --help 2>&1 | grep -iE "read-only|-r," | head -3
echo "  busybox losetup -r ?"
$BB losetup --help 2>&1 | grep -iE "read-only|\\-r" | head -3
echo "  blockdev 存在? $(which blockdev 2>/dev/null || echo NO)"
echo "  busybox blockdev 存在? $($BB blockdev --help 2>&1|head -1)"

H0=$($BB md5sum $IMG|cut -d' ' -f1)
echo "  pristine md5=$H0"

echo
echo "########## [1] 以只读方式挂接 loop ##########"
L=$($B/losetup -f)
OK=""
if $B/losetup -r $L $IMG 2>/dev/null; then OK="losetup -r"; else
  $BB losetup -r $L $IMG 2>/dev/null && OK="busybox losetup -r"
fi
if [ -z "$OK" ]; then
  $B/losetup $L $IMG 2>/dev/null || $BB losetup $L $IMG 2>/dev/null
  $BB blockdev --setro $L 2>/dev/null && OK="blockdev --setro"
fi
echo "  方法=$OK  loop=$L"
echo "  /sys ro = $(cat /sys/block/$(basename $L)/ro 2>/dev/null)"
echo "  blockdev --getro = $($BB blockdev --getro $L 2>/dev/null)"

echo
echo "########## [2] 块层只读 + mount ro (应成功) ##########"
mkdir -p /mnt/rblk
OUT=$($B/mount -t ntfs3 -o ro $L /mnt/rblk 2>&1); RC=$?
echo "  rc=$RC ${OUT:+msg=$OUT}"
if [ $RC -eq 0 ]; then
  ls -la /mnt/rblk >/dev/null 2>&1
  $B/df /mnt/rblk >/dev/null 2>&1
  find /mnt/rblk -type f 2>/dev/null | head -5 | while read -r f; do $BB md5sum "$f" >/dev/null 2>&1; done
  $B/umount /mnt/rblk; echo "  umount rc=$?"
fi

echo
echo "########## [3] 块层只读 + mount rw (块层应拒绝) ##########"
OUT=$($B/mount -t ntfs3 -o rw $L /mnt/rblk 2>&1); RC=$?
echo "  rc=$RC ${OUT:+msg=$OUT}"
[ $RC -ne 0 ] && echo "  >>> PASS 块层拒绝 rw 挂载" || { echo "  >>> rw 挂载竟然成功!"; $B/umount /mnt/rblk; }

echo
echo "########## [4] 块层只读 + mount rw,force (应同样拒绝) ##########"
OUT=$($B/mount -t ntfs3 -o rw,force $L /mnt/rblk 2>&1); RC=$?
echo "  rc=$RC ${OUT:+msg=$OUT}"
[ $RC -ne 0 ] && echo "  >>> PASS 块层拒绝 force rw" || { echo "  >>> 竟然成功!"; $B/umount /mnt/rblk; }

echo
echo "########## [5] 直接向只读块设备写入 (应失败) ##########"
OUT=$($BB dd if=/dev/zero of=$L bs=512 count=1 2>&1 | tail -1); RC=$?
echo "  dd rc=$RC msg=$OUT"
[ $RC -ne 0 ] && echo "  >>> PASS 块层拒绝裸写" || echo "  >>> 裸写竟然成功!"

echo
echo "########## [6] 最终不变性 ##########"
$B/losetup -d $L 2>/dev/null || $BB losetup -d $L 2>/dev/null
sleep 1
H1=$($BB md5sum $IMG|cut -d' ' -f1)
echo "  before=$H0"
echo "  after =$H1"
[ "$H0" = "$H1" ] && echo "  >>> 字节完全不变" || echo "  >>> 磁盘被修改!"

echo
echo "########## [7] dmesg 相关 ##########"
dmesg | grep -iE "ntfs3|EROFS|read-only" | tail -6
echo "DONE roblk"
