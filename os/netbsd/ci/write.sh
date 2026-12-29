#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# write.sh KERNEL MODULE SETS SEED WHAT ROUNDS [mkfs.xfs options]
#
# Have KERNEL change XFS file systems, and see what Linux and xfs_repair make
# of them.  For root on Linux.
#
# WHAT is	rules	what guest-rules and guest-errors do
#		short	have it write more than there is memory for
#		or else as for os/user/tests/rw.sh, which has guest.py in place
#			of xfsrw and xfsread

set -eu
KERNEL=$(realpath "$1") module=$2 sets=$3 seed=$4 what=$5 rounds=$6
shift 6
here=$(cd "$(dirname "$0")" && pwd)
tests=$here/../../user/tests
. "$here/vm.sh"

# The root is written to by nobody, so one does for all.
if [ ! -f root.img ]; then
	mkdir -p extra
	cp "$here/guest-rules" "$here/guest-errors" "$here/guest-short" extra/
	make_root "$module" "$sets" "$here/guest-write-rc"
	mkdir -p obj
	for p in xfsrw xfsread; do
		printf '#!/bin/sh\nexec python3 %s/guest.py "$@"\n' "$here" \
		    > obj/$p
		chmod +x obj/$p
	done
fi
ROOT=$PWD/root.img CONSOLE=$PWD/console.log
export KERNEL ROOT CONSOLE

bad=0
fail() {
	echo "FAILED: $*"
	bad=1
}

repair() {
	xfs_repair -n "$1" > repair.txt 2>&1 ||
	    { tail -30 repair.txt; fail "$1: xfs_repair"; }
}

# The list for each new file in the directory, and one for a file.
make_image() {
	rm -f rules.img
	truncate -s 1G rules.img
	mkfs.xfs -q "$@" rules.img
	mount -o loop rules.img mnt
	mkdir mnt/acl
	setfacl -d -m u:1001:rwx,g::-,o::- mnt/acl
	echo old > mnt/acl/old
	setfacl -m u:1001:rw,g::-,o::- mnt/acl/old
	umount mnt
}

rules() {
	mkdir -p mnt
	make_image "$@"
	obj/xfsrw rules.img guest-rules || fail "guest-rules"
	repair rules.img
	mount -o loop,ro,nouuid rules.img mnt || { fail mount; return; }
	getfacl -cnER mnt/acl | tee acl.txt
	[ "$(getfacl -cnE mnt/acl/new | tr '\n' ' ')" = \
	    "user::rw- user:1001:rwx group::--- mask::rw- other::---  " ] ||
	    fail "the list of a new file"
	[ "$(cat mnt/later)" = again ] || fail "later"
	umount mnt

	for n in 30 300 1500; do
		obj/xfsrw -E $n rules.img guest-errors ||
		    fail "guest-errors $n"
		obj/xfsrw rules.img recover || fail "recovery after errors"
		repair rules.img
	done
}

# How many pages the page daemon wrote and left; false if that is not enough to
# tell anything.  With large blocks it is little: once it has met a part of one,
# the thread of the mount writes the whole file.
daemon() {
	awk '{ n[$4] += $5 }
	    END { print "page daemon: wrote", n["wrote"] + 0, "left", \
		n["left"] + 0; exit n["wrote"] < 48 || !n["left"] }' daemon.log
}

# Far more data than memory, by write(2) and by mmap(2).
short() {
	mkdir -p mnt
	rm -f short.img
	truncate -s 1G short.img
	mkfs.xfs -q "$@" short.img
	obj/xfsrw short.img guest-short || fail "guest-short"
	daemon || fail "the page daemon had too little to do"
	repair short.img
	mount -o loop,ro,nouuid short.img mnt || { fail mount; return; }
	for f in over sparse; do
		cmp mnt/written mnt/$f || fail "$f"
	done
	[ "$(stat -c %s mnt/written)" -eq $((100 << 20)) ] || fail "size"
	umount mnt
}

rm -f daemon.log
touch daemon.log
case $what in
rules)	rules "$@";;
short)	short "$@";;
*)	MODEL="--bsd" sh "$tests/rw.sh" obj t "$seed" "$rounds" "$what" "$@" ||
	    bad=1
	;;
esac
[ $bad -eq 0 ] || cp console.log "console-$what.log"
exit $bad
