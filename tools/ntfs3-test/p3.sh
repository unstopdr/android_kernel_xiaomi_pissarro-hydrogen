#!/system/bin/sh
# Verify sparse file content integrity with byte-exact comparison
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0

echo "########## 稀疏文件内容完整性 (字节级) ##########"
# Build a reference: 8MB where everything is 0 except "MID" at 4194304
REF=/mnt/p1/ref_zero8m.bin
: > $REF
$BB truncate -s 8388608 $REF
printf 'MID' | dd of=$REF bs=1 seek=4194304 conv=notrunc 2>/dev/null
sync
echo "  ref: size=$(stat -c%s $REF) blocks=$(stat -c%b $REF)"

# Now test several sparse scenarios
echo
echo "--- [S1] truncate 扩展, 然后写中点 ---"
S1=/mnt/p1/sp_a.bin
: > $S1
/data/local/tmp/setfa set $S1 0x800 >/dev/null 2>&1
$BB truncate -s 8388608 $S1
sync
echo "    扩展后: size=$(stat -c%s $S1) blocks=$(stat -c%b $S1)"
printf 'MID' | dd of=$S1 bs=1 seek=4194304 conv=notrunc 2>/dev/null
sync
echo "    写中点后: size=$(stat -c%s $S1) blocks=$(stat -c%b $S1)"
echo "    md5=$($BB md5sum $S1|cut -d' ' -f1)"
echo "    ref_md5=$($BB md5sum $REF|cut -d' ' -f1)"
/data/local/tmp/iot cmp $S1 $REF >/dev/null 2>&1
echo "    >>> $( [ $? -eq 0 ] && echo 'PASS 与参考完全一致' || echo 'FAIL 内容不符' )"

echo
echo "--- [S2] 写首尾 ---"
S2=/mnt/p1/sp_b.bin
: > $S2
/data/local/tmp/setfa set $S2 0x800 >/dev/null 2>&1
$BB truncate -s 8388608 $S2
printf 'HEAD' | dd of=$S2 bs=1 seek=0 conv=notrunc 2>/dev/null
printf 'TAIL' | dd of=$S2 bs=1 seek=8388604 conv=notrunc 2>/dev/null
sync
echo "    size=$(stat -c%s $S2) blocks=$(stat -c%b $S2)"
REF2=/mnt/p1/ref_zero8m2.bin
: > $REF2
$BB truncate -s 8388608 $REF2
printf 'HEAD' | dd of=$REF2 bs=1 seek=0 conv=notrunc 2>/dev/null
printf 'TAIL' | dd of=$REF2 bs=1 seek=8388604 conv=notrunc 2>/dev/null
sync
/data/local/tmp/iot cmp $S2 $REF2 >/dev/null 2>&1
echo "    >>> $( [ $? -eq 0 ] && echo 'PASS 与参考完全一致' || echo 'FAIL 内容不符' )"

echo
echo "--- [S3] 随机写穿透稀疏区域 ---"
S3=/mnt/p1/sp_c.bin
: > $S3
/data/local/tmp/setfa set $S3 0x800 >/dev/null 2>&1
$BB truncate -s 8388608 $S3
sync
# write 4KB at 2MB and 4KB at 6MB
dd if=/dev/urandom of=/mnt/p1/blk1.bin bs=4096 count=1 2>/dev/null
dd if=/dev/urandom of=/mnt/p1/blk2.bin bs=4096 count=1 2>/dev/null
dd if=/mnt/p1/blk1.bin of=$S3 bs=4096 seek=512 conv=notrunc 2>/dev/null
dd if=/mnt/p1/blk2.bin of=$S3 bs=4096 seek=1536 conv=notrunc 2>/dev/null
sync
echo "    size=$(stat -c%s $S3) blocks=$(stat -c%b $S3)"
REF3=/mnt/p1/ref_zero8m3.bin
: > $REF3
$BB truncate -s 8388608 $REF3
dd if=/mnt/p1/blk1.bin of=$REF3 bs=4096 seek=512 conv=notrunc 2>/dev/null
dd if=/mnt/p1/blk2.bin of=$REF3 bs=4096 seek=1536 conv=notrunc 2>/dev/null
sync
/data/local/tmp/iot cmp $S3 $REF3 >/dev/null 2>&1
echo "    >>> $( [ $? -eq 0 ] && echo 'PASS 与参考完全一致' || echo 'FAIL 内容不符' )"

echo
echo "########## 冷读回 ##########"
sync
echo "  (需要卸载重挂, 由下一阶段执行)"
echo "DONE sparse"
