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

fail() {
	echo "FAILED: $*"
	bad=1
}

for img in "$@"; do
	"$xfsread" "$img" sum > "$img.raw" || fail "$img: exit status $?"
	LC_ALL=C sort "$img.raw" > "$img.sum"
	if cmp -s "$img.manifest" "$img.sum"; then
		echo "$img: $(wc -l < "$img.sum") lines, all the same"
	else
		diff "$img.manifest" "$img.sum" | head -20
		fail "$img differs"
	fi
	rm -f "$img.raw"

	# It cannot replay a log, and must say so and not guess.
	"$xfsread" "$img.dirty" sum > "$img.out" 2>&1
	[ $? -eq 1 ] || fail "$img.dirty: not refused"
	[ -s "$img.out" ] || fail "$img.dirty: refused without a word"
	"$xfsread" -n "$img.dirty" ls-R > /dev/null || fail "$img.dirty -n"
done
exit $bad
