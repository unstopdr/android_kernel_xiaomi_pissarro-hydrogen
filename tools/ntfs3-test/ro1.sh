#!/system/bin/sh
# Byte-level read-only immutability test.
# For each scenario: hash the whole image BEFORE mount, mount ro (and exercise
# reads), unmount, hash AFTER. Any difference = the ro mount wrote to disk.
K=/data/adb/modules/ceshi/kpmctl
B=/data/data/com.termux/files/usr/bin
BB=/data/adb/ap/bin/busybox
export LD_LIBRARY_PATH=/data/data/com.termux/files/usr/lib
$K su unload DevSafe >/dev/null 2>&1
setenforce 0

# ntfs3 was rmmod'ed during cleanup - must reload before any mount test
insmod /data/local/tmp/ntfs3_fix4.ko 2>/dev/null
lsmod | grep -q ntfs3 || { echo "FATAL: ntfs3 not loaded"; exit 1; }
echo "ntfs3 已加载: $(lsmod|grep ntfs3|awk '{print $1, $2}')"

hashimg() {
  # hash the raw backing file; must be done with no loop device attached
  $BB md5sum "$1" 2>/dev/null | cut -d' ' -f1
}

run_scenario() {
  NAME="$1"; IMG="$2"; MODE="$3"
  echo "================ $NAME ================"
  H0=$(hashimg "$IMG")
  echo "  before: $H0"
  L=$($B/losetup -f); $B/losetup $L "$IMG"
  mkdir -p /mnt/rotest
  OUT=$($B/mount -t ntfs3 -o "$MODE" $L /mnt/rotest 2>&1); RC=$?
  echo "  mount($MODE) rc=$RC ${OUT:+msg=$OUT}"
  if [ $RC -eq 0 ]; then
    # exercise a broad set of READ operations (this is where atime etc. could fire)
    echo "  --- 执行大量读操作 ---"
    N=0
    for f in $(find /mnt/rotest -type f 2>/dev/null | head -40); do
      $BB md5sum "$f" >/dev/null 2>&1
      stat -c%s "$f" >/dev/null 2>&1
      N=$((N+1))
    done
    echo "    读取文件数=$N"
    # directory reads, statfs, readdir
    $B/df /mnt/rotest >/dev/null 2>&1
    ls -la /mnt/rotest >/dev/null 2>&1
    # explicitly atime-sensitive: cat a file twice
    find /mnt/rotest -type f 2>/dev/null | head -3 | while read -r f; do
      head -c 4096 "$f" >/dev/null 2>&1
    done
    # read the raw block device too
    $BB dd if=$L bs=1M count=1 2>/dev/null | $BB md5sum >/dev/null 2>&1
    sync
    $B/umount /mnt/rotest 2>/dev/null; UR=$?
    echo "  umount rc=$UR"
  fi
  $B/losetup -d $L 2>/dev/null
  sleep 1
  H1=$(hashimg "$IMG")
  echo "  after : $H1"
  if [ "$H0" = "$H1" ]; then
    echo "  >>> IMMUTABLE (字节完全一致)"
  else
    echo "  >>> !! 磁盘被修改 !!"
  fi
  echo
}

echo "########## 准备测试镜像 ##########"
# A: clean volume with data
A=/data/local/tmp/ro_clean.img
rm -f $A
dd if=/dev/zero of=$A bs=1M count=64 2>/dev/null
$B/mkntfs -F -Q -L ROCLEAN $A >/dev/null 2>&1
# populate it
L=$($B/losetup -f); $B/losetup $L $A
mkdir -p /mnt/roprep
$B/mount -t ntfs3 -o rw $L /mnt/roprep
mkdir -p /mnt/roprep/sub
for i in 1 2 3; do dd if=/dev/urandom of=/mnt/roprep/f$i.bin bs=1M count=2 2>/dev/null; done
echo "hello" > /mnt/roprep/sub/t.txt
sync
$B/umount /mnt/roprep
$B/losetup -d $L
echo "  clean image ready"
echo

run_scenario "A. 干净卷 ro 挂载" "$A" "ro"
run_scenario "B. 干净卷 ro+noatime 挂载" "$A" "ro,noatime"
run_scenario "C. 干净卷 默认(无ro) 挂载" "$A" "defaults"

echo "########## 最终确认 ##########"
echo "  最终 md5=$(hashimg $A)"
echo "DONE"
