#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# mount.sh KERNEL MODULE SETS IMAGES ROUNDS
#
# Boot KERNEL with what images.sh made in the directory IMAGES, run
# guest-mount-rc there, and compare what it read with what Linux had written.

set -eu
kernel=$1 module=$2 sets=$3 images=$4 rounds=$5
here=$(cd "$(dirname "$0")" && pwd)
. "$here/vm.sh"

all="default b1k b64k sect4k old inode2k dir64k ci new extlog ags small"
unit=0
drives=
mkdir -p extra out
cp "$images/patches" extra/
echo "images='$all' rounds=$rounds" > extra/disks

# disk NAME FILE [OPTIONS]
disk() {
	echo "disk_$1=sd${unit}d" >> extra/disks
	drives="$drives $(scsi $unit "$images/$2" "${3:-}")"
	unit=$((unit + 1))
}
for i in $all; do
	case $i in
	sect4k)	disk $i $i.img ,logical_block_size=4096,physical_block_size=4096;;
	*)	disk $i $i.img;;
	esac
done
disk log extlog.img.log
echo 'opts_extlog=,logdev=/dev/$disk_log' >> extra/disks
disk dirty default.img.dirty
disk acl acl.img
ln -sf "$images/default.img.dirty" dirtyro.img

make_root "$module" "$sets" "$here/guest-mount-rc"
rc=0
LINES_SHOWN=400 boot "$kernel" 2400 $(blk root 8 readonly=off) \
    $(blk dirtyro 9 readonly=on) \
    -device virtio-scsi-pci,addr=11,id=scsi0 $drives || rc=1

for i in $all; do
	for how in read mmap handle; do
		: > out/raw
		debugfs -R "dump /out/$i.$how out/raw" root.img 2> /dev/null
		LC_ALL=C sort out/raw > out/sorted
		if cmp -s "$images/$i.img.manifest" out/sorted; then
			echo "$i, $how: $(wc -l < out/sorted) lines, all the same"
		else
			echo "$i, $how: DIFFERENT"
			diff "$images/$i.img.manifest" out/sorted | head -10
			rc=1
		fi
	done
done
exit $rc
