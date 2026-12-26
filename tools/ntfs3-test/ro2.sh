#!/system/bin/sh
# Locate exactly which bytes an rw (pure-read) mount modifies.
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0
insmod /data/local/tmp/ntfs3_fix4.ko 2>/dev/null
lsmod | grep -q ntfs3 || { echo "FATAL: ntfs3 not loaded"; exit 1; }

SRC=/data/local/tmp/ro_clean.img
BASE=/data/local/tmp/ro_base.img
RWIMG=/data/local/tmp/ro_rw.img
rm -f $BASE $RWIMG

echo "########## 建立基准: 副本 ro 挂载一次 ##########"
cp $SRC $BASE
L=$($B/losetup -f); $B/losetup $L $BASE
mkdir -p /mnt/rb
$B/mount -t ntfs3 -o ro $L /mnt/rb && echo "  ro mount ok"
find /mnt/rb -type f 2>/dev/null | head -10 | while read -r f; do $BB md5sum "$f" >/dev/null 2>&1; done
sync; $B/umount /mnt/rb; $B/losetup -d $L
sleep 1
H_BASE=$($BB md5sum $BASE|cut -d' ' -f1)
echo "  baseline md5=$H_BASE"

echo
echo "########## 实验: 同一份镜像 rw 挂载并只读访问 ##########"
cp $SRC $RWIMG
L=$($B/losetup -f); $B/losetup $L $RWIMG
mkdir -p /mnt/rw
$B/mount -t ntfs3 -o rw $L /mnt/rw && echo "  rw mount ok"
find /mnt/rw -type f 2>/dev/null | head -10 | while read -r f; do $BB md5sum "$f" >/dev/null 2>&1; done
$B/df /mnt/rw >/dev/null 2>&1
sync; $B/umount /mnt/rw; $B/losetup -d $L
sleep 1
H_RW=$($BB md5sum $RWIMG|cut -d' ' -f1)
echo "  after-rw md5=$H_RW"

echo
echo "########## 逐块比对 (4KB 粒度) ##########"
if [ "$H_BASE" = "$H_RW" ]; then
  echo "  无差异"
else
  echo "  有差异, 定位中..."
  BS=4096
  N=$((67108864 / BS))
  i=0
  DIFFS=0
  while [ $i -lt $N ]; do
    OA=$($BB dd if=$BASE bs=$BS skip=$i count=1 2>/dev/null | $BB md5sum | cut -d' ' -f1)
    OB=$($BB dd if=$RWIMG bs=$BS skip=$i count=1 2>/dev/null | $BB md5sum | cut -d' ' -f1)
    if [ "$OA" != "$OB" ]; then
      echo "    DIFF block=$i offset=$((i*BS)) ($((i*BS/1024))KB)"
      DIFFS=$((DIFFS+1))
      [ $DIFFS -ge 20 ] && { echo "    (停止, 已达20处)"; break; }
    fi
    i=$((i+1))
  done
  echo "  总计差异块=$DIFFS"
fi
echo "DONE locate"
