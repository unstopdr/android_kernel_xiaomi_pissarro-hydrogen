#!/system/bin/sh
# Phase 4: metadata ops, concurrency, hardlink/symlink, dirs
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0
D=/mnt/p1/meta
mkdir -p $D

echo "########## A. rename ##########"
echo hello > $D/r1.txt
mv $D/r1.txt $D/r2.txt; echo "  mv rc=$?"
[ -f $D/r2.txt ] && [ ! -f $D/r1.txt ] && echo "  PASS rename ok, content=$(cat $D/r2.txt)" || echo "  FAIL"

echo
echo "########## B. 硬链接 ##########"
echo hl > $D/h1.txt
ln $D/h1.txt $D/h2.txt 2>/dev/null; echo "  ln rc=$?"
if [ -f $D/h2.txt ]; then
  n1=$(stat -c%h $D/h1.txt); n2=$(stat -c%h $D/h2.txt)
  i1=$(stat -c%i $D/h1.txt); i2=$(stat -c%i $D/h2.txt)
  echo "  links=$n1/$n2 inode=$i1/$i2 (应相同)"
  echo "  content h2=$(cat $D/h2.txt)"
else
  echo "  ln 不支持 (NTFS 无硬链接, 正常)"
fi

echo
echo "########## C. 符号链接 ##########"
echo sl > $D/s_target.txt
ln -s s_target.txt $D/s_link 2>/dev/null; echo "  ln -s rc=$?"
if [ -L $D/s_link ]; then
  echo "  link -> $(readlink $D/s_link)"
  echo "  通过链接读取: $(cat $D/s_link)"
else
  echo "  符号链接不可用 (NTFS 需特权, 正常)"
fi

echo
echo "########## D. 目录嵌套与列出 ##########"
for i in 1 2 3; do mkdir -p $D/d$i/sub$i; echo "f$i" > $D/d$i/sub$i/f.txt; done
echo "  find 结果:"
find $D -type f | sort | sed 's/^/    /'
echo "  内容校验:"
for i in 1 2 3; do echo "    d$i/sub$i/f.txt = $(cat $D/d$i/sub$i/f.txt)"; done

echo
echo "########## E. 权限位 ##########"
echo perm > $D/p.txt
chmod 600 $D/p.txt; echo "  chmod 600 -> $(stat -c%a $D/p.txt)"
chmod 755 $D/p.txt; echo "  chmod 755 -> $(stat -c%a $D/p.txt)"
chmod 444 $D/p.txt; echo "  chmod 444 -> $(stat -c%a $D/p.txt)"
chmod 644 $D/p.txt

echo
echo "########## F. xattr (system.ntfs_attrib) ##########"
echo xa > $D/x.txt
echo "  初始: $(/data/local/tmp/setfa get $D/x.txt|grep value)"
/data/local/tmp/setfa set $D/x.txt 0x8020 >/dev/null 2>&1; echo "  set 0x8020 rc=$?"
echo "  读取: $(/data/local/tmp/setfa get $D/x.txt|grep value)"
/data/local/tmp/setfa set $D/x.txt 0x20 >/dev/null 2>&1
echo "  还原: $(/data/local/tmp/setfa get $D/x.txt|grep value)"

echo
echo "########## G. 并发写 (4进程同写不同文件) ##########"
for i in 1 2 3 4; do
  (dd if=/dev/urandom of=$D/conc_$i.bin bs=1M count=4 2>/dev/null; echo $? > $D/conc_$i.rc) &
done
wait
for i in 1 2 3 4; do
  echo "  conc_$i: rc=$(cat $D/conc_$i.rc) size=$(stat -c%s $D/conc_$i.bin 2>/dev/null) md5=$(md5sum $D/conc_$i.bin 2>/dev/null|cut -d' ' -f1)"
done
sync

echo
echo "########## H. 并发追加同一文件 ##########"
CF=$D/conc_same.txt
: > $CF
for i in 1 2 3 4; do ( echo "line$i" >> $CF ) & done
wait
echo "  内容行数=$(wc -l < $CF) (应4)"
sort $CF | sed 's/^/    /'

echo
echo "########## I. 大量小文件 (500个) ##########"
SD=$D/many
mkdir -p $SD
for i in $(seq 1 500); do echo "d$i" > $SD/f$i.txt; done
echo "  文件数=$(ls $SD | wc -l)"
echo "  抽查 f1=$(cat $SD/f1.txt) f250=$(cat $SD/f250.txt) f500=$(cat $SD/f500.txt)"
sync

echo
echo "########## J. 删除与空间回收 ##########"
F0=$(df /mnt/p1|tail -1|awk '{print $4}')
dd if=/dev/urandom of=$D/del.bin bs=1M count=16 2>/dev/null
sync
F1=$(df /mnt/p1|tail -1|awk '{print $4}')
rm -f $D/del.bin
sync
F2=$(df /mnt/p1|tail -1|awk '{print $4}')
echo "  写16MB used=$((F0-F1))KB, 删除回收=$((F2-F1))KB"
echo "  >>> $( [ $((F2-F1)) -gt 15000 ] && echo 'PASS' || echo "FAIL 回收不足" )"

echo
echo "########## K. dmesg ##########"
dmesg | grep -iE "ntfs3:|WARNING|BUG|corrupt" | tail -6
echo
echo "DONE phase4"
