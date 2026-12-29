# SPDX-License-Identifier: BSD-2-Clause
#
# Functions to boot a NetBSD kernel in QEMU, for the scripts here to include.

# make_root MODULE SETS RC: root.img, whose /etc/rc is RC, with the programs
# next to MODULE in /bin and what the directory extra holds, if there is one.
make_root() {
	mnt=$(mktemp -d)
	for s in base etc rescue; do
		sudo tar -xJpf "$2/$s.tar.xz" -C "$mnt"
	done
	sudo cp "$3" "$mnt/etc/rc"
	sudo cp "$1" "$mnt/xfs.kmod"
	for p in mount_xfs conn manifest patchdev xfssh \
	    fsyncskip mbufhog; do
		sudo cp "$(dirname "$1")/$p" "$mnt/bin/"
	done
	sudo mkdir -p "$mnt/out" "$mnt/mnt" "$mnt/mnt2"
	[ ! -d extra ] || sudo cp -R extra "$mnt/extra"
	: > root.img
	truncate -s 2G root.img
	sudo mke2fs -q -t ext2 -O none,filetype,sparse_super -I 128 -b 4096 \
	    -d "$mnt" -F root.img
	sudo chmod 666 root.img
}

# blk NAME SLOT OPTIONS: a virtio disk.  ld(4) counts in the order of the PCI
# slots, so say which they are.
blk() {
	echo "-drive if=none,id=$1,format=raw,file=$1.img,$3" \
	    "-device virtio-blk-pci,drive=$1,addr=$2"
}

# scsi UNIT FILE OPTIONS: an image as sd<unit> of the controller scsi0.  What
# the guest writes to it is lost.
scsi() {
	echo "-drive if=none,id=disk$1,format=raw,file=$2,snapshot=on,discard=unmap" \
	    "-device scsi-hd,drive=disk$1,bus=scsi0.0,scsi-id=$1$3"
}

# boot KERNEL SECONDS QEMU-OPTIONS...: leaves console.txt.  Fails unless the
# guest said "T end" and nothing that it should not.
boot() {
	kernel=$1 limit=$2
	shift 2
	set -- -M q35 -smp 4 -m 1024 -display none -monitor none -no-reboot \
	    -serial file:console.log -kernel "$kernel" \
	    -append "console=com root=ld0d rw" "$@"
	[ -w /dev/kvm ] && set -- -enable-kvm -cpu host "$@"
	: > console.log
	qemu-system-x86_64 "$@" &
	pid=$!
	n=0
	while kill -0 $pid 2> /dev/null; do
		if [ $n -gt "$limit" ] ||
		    grep -qE 'panic:|fatal .*trap|Stopped in pid|db\{|root device' console.log
		then
			sleep 5
			kill $pid 2> /dev/null || true	# it may have halted
			echo "stopped the guest after $n seconds"
			break
		fi
		sleep 1
		n=$((n + 1))
	done
	wait $pid || true

	tr -d '\r' < console.log > console.txt
	sed -n '/^T /,$p' console.txt | tail -"${LINES_SHOWN:-200}"
	grep -q '^T end' console.txt ||
	    { tail -100 console.txt; return 1; }
	! grep -E '^T FAIL|selftest: FAIL|panic|lock error|assertion|kernel stack' \
	    console.txt
}
