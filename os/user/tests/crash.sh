#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Have the kernel of this machine, which is Linux, leave file systems behind
# with a log to be replayed, and replay them with recover.sh.  Needs root.
#
# usage: crash.sh xfsrw directory seed states [mkfs.xfs options]
#
# With LOG set the log is on a device of its own.  Then, or if the kernel
# cannot record writes, the file system is shut down in the middle of the
# load, once for each state.
#
# With DAMAGE set each log is replayed so many times with corrupt_log.py, and
# nothing is compared.  DAMAGE=length and DAMAGE=lsn are those XFS never ends
# with.
#
# What the logs hold is counted in directory/items.

set -eu

here=$(cd "$(dirname "$0")" && pwd)
xfsrw=$1
dir=$2
seed=$3
states=$4
shift 4
size=$((400 * 1024 * 1024))
mkdir -p "$dir/mnt"

one() {
	# xfs_logprint gives up at times, which is its own business
	xfs_logprint -o "$1" 2>/dev/null |
	    grep -aoE '^(EFI|EFD|RUI|RUD|CUI|CUD|BUI|BUD|ATTRI|ATTRD|XMI|XMD|ICR|IUL)' \
	    >> "$dir/items" || :
	if [ -n "${DAMAGE:-}" ]; then
		python3 "$here/corrupt_log.py" "$xfsrw" "$1" "$DAMAGE"
	else
		sh "$here/recover.sh" "$xfsrw" "$@"
	fi
}

record() {
	truncate -s $size "$dir/disk"
	truncate -s 8G "$dir/writes"
	disk=$(losetup -f --show "$dir/disk")
	writes=$(losetup -f --show "$dir/writes")
	dmsetup create xfscrash --table \
	    "0 $((size / 512)) log-writes $disk $writes"
	mkfs.xfs -q -K "$@" /dev/mapper/xfscrash
	mount /dev/mapper/xfscrash "$dir/mnt"
	python3 "$here/load.py" "$dir/mnt" 12 "$seed" 4
	umount "$dir/mnt"
	dmsetup remove xfscrash
	losetup -d "$disk"
	losetup -d "$writes"
	rm "$dir/disk"
	python3 "$here/replay.py" "$dir/writes" $size "$states" "$seed" \
	    sh "$here/crash.sh" "$xfsrw" "$dir" ONE 0 || bad=1
	rm "$dir/writes"
}

shut_down() {
	i=0
	while [ $i -lt "$states" ]; do
		i=$((i + 1))
		img=$dir/shut$i
		rm -f "$img" "$img.log"
		truncate -s $size "$img"
		logdev=
		if [ -n "${LOG:-}" ]; then
			truncate -s 70M "$img.log"
			logdev=$(losetup -f --show "$img.log")
		fi
		mkfs.xfs -q ${logdev:+-l "logdev=$logdev"} "$@" "$img"
		mount -o "loop${logdev:+,logdev=$logdev}" "$img" "$dir/mnt"
		python3 "$here/load.py" "$dir/mnt" 60 $((seed + i)) 4 &
		sleep $((3 + i % 4))
		[ $((i % 2)) -eq 0 ] && flush=-f || flush=
		xfs_io -x -c "shutdown $flush" "$dir/mnt"
		wait
		umount "$dir/mnt"
		[ -z "$logdev" ] || losetup -d "$logdev"
		one "$img" ${logdev:+"$img.log"} || bad=1
		rm -f "$img" "$img.log"
	done
}

if [ "$seed" = ONE ]; then
	one "$1"
	exit
fi
bad=0
if [ -z "${LOG:-}" ] && modprobe dm-log-writes; then
	record "$@"
else
	shut_down "$@"
fi
sort "$dir/items" 2>/dev/null | uniq -c
exit $bad
