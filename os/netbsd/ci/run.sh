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

sudo rm -rf root
mkdir root
for s in base etc rescue; do
	sudo tar -xJpf "$sets/$s.tar.xz" -C root
done
sudo cp "$here/guest-rc" root/etc/rc
sudo cp "$module" root/xfs.kmod
rm -f root.img ld1.img sd0.img ld2.img ld3.img console.log
truncate -s 1536M root.img
sudo mke2fs -q -t ext2 -O none,filetype,sparse_super -I 128 -b 4096 \
    -d root -F root.img
sudo chmod 666 root.img
truncate -s 64M ld1.img sd0.img ld2.img
want=$(sudo sh "$here/image.sh" ld3.img)
sudo chmod 666 ld3.img
echo "$want"

set -- -M q35 -smp 4 -m 1024 -display none -monitor none -no-reboot \
    -serial file:console.log -kernel "$kernel" \
    -append "console=com root=ld0d rw" \
    -drive if=virtio,format=raw,file=root.img \
    -drive if=virtio,format=raw,file=ld1.img,discard=unmap \
    -drive if=virtio,format=raw,file=ld3.img,readonly=on \
    -device virtio-scsi-pci -drive if=none,id=sd,format=raw,file=sd0.img,discard=unmap \
    -device scsi-hd,drive=sd,dpofua=on \
    -drive if=none,id=nv,format=raw,file=ld2.img,discard=unmap \
    -device nvme,serial=xfs,id=nvme0 \
    -device nvme-ns,drive=nv,logical_block_size=4096,physical_block_size=4096
[ -w /dev/kvm ] && set -- -enable-kvm -cpu host "$@"

touch console.log
qemu-system-x86_64 "$@" &
pid=$!
n=0
while kill -0 $pid 2> /dev/null; do
	if [ $n -gt 900 ] || grep -qE 'panic:|fatal .*trap|db\{' console.log
	then
		sleep 5
		kill $pid
		echo "stopped the guest"
		break
	fi
	sleep 1
	n=$((n + 1))
done
wait $pid || true

tr -d '\r' < console.log > console.txt
sed -n '/^T /,$p' console.txt | tail -200
grep -q '^T end' console.txt || { tail -60 console.txt; exit 1; }
grep -qF "$want" console.txt || { echo "the image reads differently"; exit 1; }
! grep -E '^T FAIL|selftest: FAIL|panic|lock error|assertion' console.txt
