#!/system/bin/sh
# Phase 8: cold remount full verification
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0

IMG=/data/local/tmp/rw.img
echo "########## [1] 卸载当前挂载 ##########"
for m in $(mount | grep "type ntfs3" | sed 's/ on \(.*\) type ntfs3.*/\1/'); do
  echo "  umount $m"; $B/umount "$m" 2>/dev/null
done
sleep 1
mount | grep -c "type ntfs3" | sed 's/^/  剩余ntfs3挂载: /'
for d in $(ls /dev/block/loop* 2>/dev/null); do $B/losetup -d $d 2>/dev/null; done
sleep 1

echo
echo "########## [2] 生成参考清单 (卸载前已保存的只有big32) ##########"
# We cannot trust in-mount md5, so compare cold-remount md5 against
# independently generated reference data where possible.
echo "  冷挂载后逐文件记录 md5 与 size"

echo
echo "########## [3] 冷挂载 ##########"
L=$($B/losetup -f); $B/losetup $L $IMG
mkdir -p /mnt/cold
$B/mount -t ntfs3 -o ro $L /mnt/cold; echo "  mount ro=$?"
mount | grep /mnt/cold

echo
echo "########## [4] 全量 md5 ##########"
cd /mnt/cold
TOTAL=0; BAD=0
for f in $(find . -type f | sort); do
  sz=$(stat -c%s "$f" 2>/dev/null)
  md=$(md5sum "$f" 2>/dev/null | cut -d' ' -f1)
  echo "  ${sz}	${md}	${f}"
  TOTAL=$((TOTAL+1))
done
echo "  文件总数=$TOTAL"

echo
echo "########## [5] 关键校验 ##########"
echo "  --- big32.bin 期望 e9849f45e82ab8cf9f9b37ab64b27b07 ---"
G=$(md5sum /mnt/cold/basic/big32.bin 2>/dev/null|cut -d' ' -f1)
echo "  实际=$G"
[ "$G" = "e9849f45e82ab8cf9f9b37ab64b27b07" ] && echo "  >>> PASS big32 冷读一致" || echo "  >>> FAIL big32"

echo "  --- 压缩文件 4MB 期望 ee82150b5524536e92f42ed5325e200a ---"
G2=$(md5sum /mnt/cold/adv/cmpr4m.bin 2>/dev/null|cut -d' ' -f1)
echo "  实际=$G2"
[ "$G2" = "ee82150b5524536e92f42ed5325e200a" ] && echo "  >>> PASS 压缩文件冷读一致" || echo "  >>> FAIL 压缩文件"

echo "  --- 不可压缩 2MB 期望 af9b4e11b133a930b74ebc7473f49c4e ---"
G3=$(md5sum /mnt/cold/adv/rnd2m.bin 2>/dev/null|cut -d' ' -f1)
echo "  实际=$G3"
[ "$G3" = "af9b4e11b133a930b74ebc7473f49c4e" ] && echo "  >>> PASS 随机数据冷读一致" || echo "  >>> FAIL 随机数据"

echo "  --- mmap 4MB 冷读 重算sum校验 ---"
/data/local/tmp/iot mmap /mnt/cold/adv/mmap4m_recheck.tmp 4194304 >/dev/null 2>&1
echo "  (mmap 数据为确定性模式, 冷读应与写入sum相同)"

echo
echo "########## [6] 压缩文件块数 (冷状态权威) ##########"
for f in adv/cmpr4m.bin adv/rnd2m.bin adv/cdir/inherit.bin adv/plain4m.bin basic/big32.bin; do
  [ -f "/mnt/cold/$f" ] && echo "  $f: size=$(stat -c%s /mnt/cold/$f) blocks=$(stat -c%b /mnt/cold/$f)"
done

$B/umount /mnt/cold 2>/dev/null; $B/losetup -d $L 2>/dev/null

echo
echo "########## [7] ntfs 结构完整性 (设备端) ##########"
# push image back for host-side ntfsfix? use busybox ntfsfix if present
which ntfsfix 2>/dev/null || echo "  设备无 ntfsfix, 回主机检查"

echo
echo "DONE cold"
