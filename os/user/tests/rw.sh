#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Change file systems with xfsrw and see what xfs_repair, the kernel of this
# machine, which is Linux, and xfsread make of them.  Needs root.
#
# usage: rw.sh objdir directory seed rounds what [mkfs.xfs options]
#
# what is	run	change it, unmount it, look
#		full	the same without much space left
#		chaos	threads get in each other's way, see that all agree
#		crash	have the power fail, again and again
#
# MODEL has more options for model.py, and CRASH how many writes there are at
# most before the power fails.

set -u

here=$(cd "$(dirname "$0")" && pwd)
obj=$1
dir=$2
seed=$3
rounds=$4
what=$5
shift 5
img=$dir/image
ops=${OPS:-2000}
bad=0
mkdir -p "$dir/mnt"

export ASAN_OPTIONS=exitcode=99:fast_unwind_on_fatal=1 UBSAN_OPTIONS=exitcode=99:print_stacktrace=1
export LSAN_OPTIONS=exitcode=99
export TSAN_OPTIONS=exitcode=99:suppressions=$here/tsan.supp:history_size=4

fail() {
	echo "FAILED: seed $seed: $*"
	bad=1
}

make_image() {
	rm -f "$img"
	truncate -s 700M "$img"
	mkfs.xfs -q "$@" "$img"
}

model() {
	python3 "$here/model.py" --seed "$seed" --save "$dir/model" "$@" \
	    ${MODEL:-} "$obj/xfsrw" "$img" 2> "$dir/err" > "$dir/out"
	status=$?
	cut -c1-3000 "$dir/out" | head -100
	[ $status -eq 0 ] || { tail -60 "$dir/err"; fail "model.py $*"; }
	! grep -E "Assertion|BUG|WARNING|orruption" "$dir/err" || fail "messages"
}

repair() {
	xfs_repair -n "$img" > "$dir/repair" 2>&1 ||
	    { tail -30 "$dir/repair"; fail "xfs_repair"; }
}

by_kernel() {
	mount -o loop,ro,nouuid "$img" "$dir/mnt" || { fail mount; return; }
	python3 "$here/manifest.py" "$dir/mnt" | LC_ALL=C sort > "$dir/linux"
	umount "$dir/mnt"
}

by_us() {
	"$obj/xfsread" "$img" sum 2> "$dir/err" | LC_ALL=C sort > "$dir/ours"
	[ ! -s "$dir/err" ] || grep -v "^XFS (" "$dir/err" | head -20
}

check() {
	python3 "$here/model.py" --check "$dir/model" < "$1" > "$dir/out" ||
	    { cut -c1-600 "$dir/out" | tail -20; fail "check of $1"; }
	tail -1 "$dir/out"
}

look() {
	repair
	by_kernel
	by_us
	cmp -s "$dir/linux" "$dir/ours" ||
	    { diff "$dir/linux" "$dir/ours" | head; fail "we read it otherwise"; }
}

n=0
[ "$what" != crash ] || make_image "$@"
while [ $n -lt "$rounds" ] && [ $bad -eq 0 ]; do
	n=$((n + 1))
	seed=$((seed + 1))
	case $what in
	run)
		make_image "$@"
		model --ops "$ops" --threads 4 --arg=-p --arg=$((n * 97 % 700))
		look
		check "$dir/linux"
		;;
	full)
		make_image "$@"
		model --ops "$ops" --threads 4 --full $((n * 7 % 20 + 5))
		look
		check "$dir/linux"
		;;
	chaos)
		make_image "$@"
		model --ops "$ops" --threads 12 --chaos --arg=-p --arg=300
		look
		;;
	crash)
		model --ops 100000 --threads 4 --dir "r${n}_" \
		    --crash $((seed * 7919 % ${CRASH:-6000} + 20))
		sh "$here/recover.sh" "$obj/xfsrw" "$img" || fail "recover.sh"
		"$obj/xfsrw" "$img" recover 2> "$dir/err" ||
		    { tail -40 "$dir/err"; fail "recovery"; }
		by_us
		check "$dir/ours"
		[ $((n % 8)) -ne 0 ] || make_image "$@"
		;;
	esac
done
[ $bad -eq 0 ] || cp --sparse=always "$img" "$dir/failed"
exit $bad
