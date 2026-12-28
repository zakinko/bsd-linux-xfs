#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Replay the log of an image with the kernel of this machine, which is Linux,
# and with xfsrw, and see that the results are the same.  Needs root.
#
# usage: recover.sh xfsrw image [log]

set -u

here=$(cd "$(dirname "$0")" && pwd)
xfsrw=$1
img=$2
log=${3:-}
bad=0
dir=$(mktemp -d "$img.XXXXXX")
mkdir "$dir/mnt"

export ASAN_OPTIONS=exitcode=99:fast_unwind_on_fatal=1 UBSAN_OPTIONS=exitcode=99
export LSAN_OPTIONS=exitcode=99

fail() {
	echo "FAILED: $img: $*"
	bad=1
}

# Give the log a device, as the kernel cannot use a file.
with_log() {
	name=$1
	shift
	logdev=
	[ -z "$log" ] || logdev=$(losetup -f --show "$dir/$name.log")
	"$@"
	status=$?
	[ -z "$log" ] || losetup -d "$logdev"
	return $status
}

# Once in a while mount says that an image it has never seen is mounted already.
# Perhaps the loop device of a removed one, whose inode this is now, goes late.
try_mount() {
	for i in 1 2 3 4 5; do
		mount -o "loop,nouuid$2${logdev:+,logdev=$logdev}" "$1" \
		    "$dir/mnt" && return 0
		sleep 1
	done
	return 1
}

by_kernel() {
	try_mount "$dir/linux" "" && umount "$dir/mnt"
}

manifest() {
	try_mount "$dir/$1" ",ro,norecovery" || fail "$1: mount"
	python3 "$here/manifest.py" "$dir/mnt" | LC_ALL=C sort > "$dir/$1.sum"
	umount "$dir/mnt"
}

# An attribute whose value was being written is still there, incomplete, after
# the kernel has replayed the log as well.  xfs_repair does not like that.
repair() {
	xfs_repair -n ${logdev:+-l "$logdev"} "$dir/$1" > "$dir/out" 2>&1 ||
	    grep -q INCOMPLETE "$dir/out" ||
	    { tail -30 "$dir/out"; fail "$1: xfs_repair"; }
	# groups are looked at in any order
	grep -v "agno =" "$dir/out" | LC_ALL=C sort > "$dir/$1.repair"
}

for name in linux ours; do
	cp --sparse=always "$img" "$dir/$name"
	[ -z "$log" ] || cp --sparse=always "$log" "$dir/$name.log"
done

with_log linux by_kernel
linux=$?
began=$(date +%s)
"$xfsrw" ${log:+-l "$dir/ours.log"} "$dir/ours" recover 2> "$dir/ours.err"
ours=$?
took=$(($(date +%s) - began))
if [ $ours -ne 0 ]; then
	tail -40 "$dir/ours.err"
	fail "xfsrw: status $ours, the kernel $linux"
fi
for name in linux ours; do
	with_log $name repair $name
	with_log $name manifest $name
done
cmp -s "$dir/linux.repair" "$dir/ours.repair" ||
    { diff "$dir/linux.repair" "$dir/ours.repair" | head -30
    fail "xfs_repair says something else"; }
if cmp -s "$dir/linux.sum" "$dir/ours.sum"; then
	grep -h "Starting recovery" "$dir/ours.err" > /dev/null &&
	    what=replayed || what="had an empty log"
	echo "$(basename "$img"): $what in $took s, $(wc -l < "$dir/ours.sum") lines"
else
	diff "$dir/linux.sum" "$dir/ours.sum" | head -20
	fail "manifests differ"
fi
rm -rf "$dir"
exit $bad
