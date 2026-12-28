#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# run.sh KERNEL MODULE SETS
#
# Boot KERNEL in QEMU on a root made of the sets in the directory SETS, and
# run guest-rc there.  Fails unless everything in it went well.

set -eu
kernel=$1 module=$2 sets=$3
here=$(cd "$(dirname "$0")" && pwd)
. "$here/vm.sh"

make_root "$module" "$sets" "$here/guest-rc"
truncate -s 64M ld1.img sd0.img sd1.img ld3.img ld4.img
want=$(sudo sh "$here/image.sh" ld2.img)
sudo chmod 666 ld2.img
echo "$want"

# The virtio disks cannot discard: ld_virtio_vq_done1() calls kmem_free() in
# the interrupt, at which a kernel with DIAGNOSTIC panics.
k4=logical_block_size=4096,physical_block_size=4096
boot "$kernel" 900 \
    $(blk root 8 readonly=off) $(blk ld1 9 readonly=off),discard=off \
    $(blk ld2 10 readonly=on) \
    -device virtio-scsi-pci,addr=11,id=scsi0 \
    $(scsi 0 sd0.img ,dpofua=on) $(scsi 1 sd1.img ,$k4) \
    -drive if=none,id=nv,format=raw,file=ld3.img,discard=unmap \
    -device nvme,serial=xfs,id=nvme0,addr=12 -device nvme-ns,drive=nv,$k4 \
    $(blk ld4 13 readonly=off),discard=off,$k4
grep -qF "$want" console.txt || { echo "the image reads differently"; exit 1; }
