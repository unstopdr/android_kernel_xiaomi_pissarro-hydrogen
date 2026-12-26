#!/system/bin/sh
# Phase 2: compression, sparse, fallocate, mmap/dio/rand
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0
IMGDIR=/mnt/p1
IMG=/data/local/tmp/rw.img
echo "== 使用已挂载的 /mnt/p1: $(mount|grep -c /mnt/p1)"
D=$IMGDIR/adv
mkdir -p $D $D/cdir

echo "########## A. 压缩目录继承 ##########"
/data/local/tmp/setfa set $D/cdir 0x10000800 >/dev/null 2>&1
echo "  cdir attr=$(/data/local/tmp/setfa get $D/cdir|grep value)"
head -c 2097152 /dev/zero | $BB tr '\000' 'A' > $D/cdir/inherit.bin
sync
echo "  inherit.bin attr=$(/data/local/tmp/setfa get $D/cdir/inherit.bin|grep value)"
echo "  size=$(stat -c%s $D/cdir/inherit.bin) blocks=$(stat -c%b $D/cdir/inherit.bin) (压缩应=512)"

echo
echo "########## B. 压缩 vs 非压缩 同数据对比 4MB ##########"
head -c 4194304 /dev/zero | $BB tr '\000' 'Q' > $D/plain4m.bin
: > $D/cmpr4m.bin
/data/local/tmp/setfa set $D/cmpr4m.bin 0x820 >/dev/null
$BB cat $D/plain4m.bin > $D/cmpr4m.bin
sync
P=$(stat -c%b $D/plain4m.bin); C=$(stat -c%b $D/cmpr4m.bin)
echo "  plain4m: blocks=$P ($((P/2))KB)"
echo "  cmpr4m : blocks=$C ($((C/2))KB)"
echo "  压缩比=$((P*100/C))%  $([ $C -lt $P ] && echo 'PASS 确实压缩' || echo 'FAIL 未压缩')"
echo "  md5 plain=$(md5sum $D/plain4m.bin|cut -d' ' -f1)"
echo "  md5 cmpr =$(md5sum $D/cmpr4m.bin|cut -d' ' -f1)"

echo
echo "########## C. 不可压缩数据 (urandom) ##########"
: > $D/rnd2m.bin
/data/local/tmp/setfa set $D/rnd2m.bin 0x820 >/dev/null
dd if=/dev/urandom of=$D/rnd2m.bin bs=1M count=2 2>/dev/null
sync
echo "  size=$(stat -c%s $D/rnd2m.bin) blocks=$(stat -c%b $D/rnd2m.bin) (不可压缩, 应4096)"
echo "  md5=$(md5sum $D/rnd2m.bin|cut -d' ' -f1)"

echo
echo "########## D. 稀疏文件 ##########"
S=$D/sparse.bin
: > $S
/data/local/tmp/setfa set $S 0x800 >/dev/null 2>&1
echo "  sparse attr=$(/data/local/tmp/setfa get $S 2>/dev/null|grep value)"
dd if=/dev/zero of=$S bs=1 count=0 seek=8388608 2>/dev/null
sync
echo "  seek 8MB: size=$(stat -c%s $S) blocks=$(stat -c%b $S) (稀疏应远小于16384)"
printf 'HEAD' | dd of=$S bs=1 seek=0 conv=notrunc 2>/dev/null
printf 'TAIL' | dd of=$S bs=1 seek=8388604 conv=notrunc 2>/dev/null
sync
echo "  写入首尾后 blocks=$(stat -c%b $S)"
echo "  首4字节=$($BB dd if=$S bs=1 count=4 2>/dev/null)"
echo "  末4字节=$($BB dd if=$S bs=1 skip=8388604 count=4 2>/dev/null)"

echo
echo "########## E. fallocate ##########"
F=$D/falloc.bin
$BB fallocate -l 16777216 $F
sync
echo "  fallocate 16MB: size=$(stat -c%s $F) blocks=$(stat -c%b $F) (应32768)"
$BB truncate -s 8388608 $F
sync
echo "  truncate 8MB : size=$(stat -c%s $F) blocks=$(stat -c%b $F)"

echo
echo "########## F. mmap 写 4MB ##########"
/data/local/tmp/iot mmap $D/mmap4m.bin 4194304; echo "  rc=$?"

echo
echo "########## G. O_DIRECT 1MB ##########"
/data/local/tmp/iot dio $D/dio1m.bin 1048576; echo "  rc=$?"

echo
echo "########## H. 随机偏移 RMW 1MB x 300 ##########"
/data/local/tmp/iot rand $D/rand1m.bin 1048576 300; echo "  rc=$?"

echo
echo "########## I. dmesg ##########"
dmesg | grep -iE "ntfs3:|WARNING|BUG|corrupt|EINVAL" | tail -8
echo
echo "DONE phase2"
