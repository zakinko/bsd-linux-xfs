#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Compare what xfsread finds in images made by image.sh with what the kernel
# found.  usage: compare.sh xfsread image...

set -u

xfsread=$1
shift
bad=0

# What a sanitizer finds must not pass for an error that xfsread reports.
export ASAN_OPTIONS=exitcode=99:fast_unwind_on_fatal=1 UBSAN_OPTIONS=exitcode=99
export LSAN_OPTIONS=exitcode=99

fail() {
	echo "FAILED: $*"
	bad=1
}

for img in "$@"; do
	log=
	[ -f "$img.log" ] && log="-l $img.log"
	"$xfsread" $log "$img" sum > "$img.raw" || fail "$img: exit status $?"
	LC_ALL=C sort "$img.raw" > "$img.sum"
	if cmp -s "$img.manifest" "$img.sum"; then
		echo "$img: $(wc -l < "$img.sum") lines, all the same"
	else
		diff "$img.manifest" "$img.sum" | head -20
		fail "$img differs"
	fi
	rm -f "$img.raw"

	line=$("$xfsread" $log "$img" stat /files/one 2>/dev/null)
	grep -qxF "$line" "$img.manifest" || fail "$img: no /files/one"
	[ "$("$xfsread" $log "$img" cat /files/one 2>/dev/null)" = x ] ||
	    fail "$img: /files/one"

	[ -z "$log" ] || continue

	# It cannot replay a log, and must say so and not guess.
	"$xfsread" "$img.dirty" sum > "$img.out" 2>&1
	[ $? -eq 1 ] || fail "$img.dirty: not refused"
	[ -s "$img.out" ] || fail "$img.dirty: refused without a word"
	"$xfsread" -n "$img.dirty" ls-R > /dev/null || fail "$img.dirty -n"
done

# A changed byte in the data of a file must show, or the above says nothing.
# The word is in files/clone, which populate.py writes; "$img" is the last one.
off=$(grep -abo -m1 changedchanged "$img" | head -n 1 | cut -d: -f1)
if [ -n "$off" ]; then
	printf X | dd of="$img" bs=1 seek="$off" conv=notrunc 2>/dev/null
	"$xfsread" "$img" sum 2>/dev/null | LC_ALL=C sort > "$img.sum"
	printf c | dd of="$img" bs=1 seek="$off" conv=notrunc 2>/dev/null
	diff "$img.manifest" "$img.sum" | grep '^[<>]' > "$img.out"
	grep -v ' /files/clone$' "$img.out" && fail "control: other files"
	[ "$(wc -l < "$img.out")" -eq 2 ] || fail "control: not noticed"
else
	fail "control: no changed data in $img"
fi
exit $bad
