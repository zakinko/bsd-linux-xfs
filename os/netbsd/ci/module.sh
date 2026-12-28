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
