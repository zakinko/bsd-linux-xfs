#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# module.sh DIR OUT [make arguments]
#
# Build xfs.kmod with what kernel.sh left in DIR.

set -eu
dir=$1 out=$2
shift 2
here=$(cd "$(dirname "$0")" && pwd)

mkdir -p "$out"
cd "$here/../module"
"$dir"/tools/bin/nbmake-amd64 -j"$(nproc)" \
    NETBSDSRCDIR="$dir/src" MKCTF=no MKDTRACE=no NB_DEBUG=yes \
    MAKEVERBOSE=1 COPTS="-O2 -g" "$@"
# nbmake-amd64 forgets MAKEOBJDIR, so the objects are here.
cp xfs.kmod "$out/"
ls -l "$out/xfs.kmod"

# The programs for the guest, against the headers and libraries of SYSROOT.
if [ -n "${SYSROOT:-}" ]; then
	cc="$dir/tools/bin/x86_64--netbsd-gcc --sysroot=$SYSROOT -static -O2"
	cc="$cc -Wall -Wextra -Werror"
	$cc -I "$here/.." -o "$out/mount_xfs" "$here/../mount_xfs/mount_xfs.c" \
	    -lutil
	for p in conn manifest patchdev; do
		$cc -o "$out/$p" "$here/tools/$p.c"
	done
	for p in fsyncskip mbufhog; do
		$cc -o "$out/$p" "$here/tools/$p.c" -lpthread
	done
	# A table of functions, which do not all need all of their arguments.
	$cc -Wno-unused-parameter -o "$out/xfssh" "$here/tools/xfssh.c" \
	    -lpthread
fi
