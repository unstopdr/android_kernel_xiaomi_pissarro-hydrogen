#!/system/bin/sh
# Rigorous block-layer read-only test. Judges by ACTUAL mount mode, not rc.
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0
insmod /data/local/tmp/ntfs3_fix4.ko 2>/dev/null
lsmod | grep -q ntfs3 || { echo "FATAL: ntfs3 not loaded"; exit 1; }

IMG=/data/local/tmp/roblk2.img
rm -f $IMG
dd if=/dev/zero of=$IMG bs=1M count=32 2>/dev/null
$B/mkntfs -F -Q -L ROBLK2 $IMG >/dev/null 2>&1
H0=$($BB md5sum $IMG|cut -d' ' -f1)
echo "pristine md5=$H0"

L=$($B/losetup -f)
# termux losetup rejects -r together with setup; use busybox for -r
if ! $BB losetup -r $L $IMG 2>/dev/null; then
  $B/losetup -r $L $IMG 2>/dev/null || $B/losetup $L $IMG 2>/dev/null
  $BB blockdev --setro $L 2>/dev/null
fi
echo "loop=$L ro=$(cat /sys/block/$(basename $L)/ro 2>/dev/null)"
mkdir -p /mnt/rbl2

echo
echo "########## 关键: rw 挂载请求是否被内核降级 ##########"
OUT=$($B/mount -t ntfs3 -o rw $L /mnt/rbl2 2>&1); RC=$?
echo "  mount rc=$RC  msg=$OUT"
ACTUAL=$(mount | grep "/mnt/rbl2" | sed 's/.*(\(.*\))/\1/')
echo "  实际挂载选项: $ACTUAL"
case "$ACTUAL" in
  ro,*|ro) echo "  >>> PASS 已被强制降级为只读" ;;
  *)      echo "  >>> !! 仍是可写 !!" ;;
esac

echo
echo "########## 降级后尝试各种写操作 ##########"
echo x > /mnt/rbl2/t.txt 2>/dev/null; echo "  写新文件 rc=$?"
mkdir /mnt/rbl2/d1 2>/dev/null; echo "  mkdir rc=$?"
touch /mnt/rbl2/t2 2>/dev/null; echo "  touch rc=$?"
$B/umount /mnt/rbl2 2>/dev/null

echo
echo "########## 裸写只读块设备 (不用管道, 取真rc) ##########"
$BB dd if=/dev/zero of=$L bs=512 count=1 >/tmp/dd.out 2>/tmp/dd.err
DRC=$?
echo "  dd rc=$DRC"
echo "  stderr: $(cat /tmp/dd.err)"
echo "  (rc=1 表示被拒绝, 即为期望)"

echo
echo "########## 使用 system blockdev 二次确认 ##########"
/system/bin/blockdev --getro $L 2>/dev/null | sed 's/^/  system blockdev getro=/'
echo "  尝试 setrw:"
/system/bin/blockdev --setrw $L 2>&1 | sed 's/^/    /'
echo "  setrw 后 getro=$(/system/bin/blockdev --getro $L 2>/dev/null)"

echo
echo "########## 最终不变性 ##########"
$B/losetup -d $L 2>/dev/null
sleep 1
H1=$($BB md5sum $IMG|cut -d' ' -f1)
echo "  before=$H0"
echo "  after =$H1"
[ "$H0" = "$H1" ] && echo "  >>> 字节完全不变" || echo "  >>> 磁盘被修改!"
echo "DONE roblk2"
