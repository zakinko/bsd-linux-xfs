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
MAKEOBJDIR=$out "$dir"/tools/bin/nbmake-amd64 -j"$(nproc)" \
    NETBSDSRCDIR="$dir/src" MKCTF=no MKDTRACE=no NB_DEBUG=yes \
    COPTS="-O2 -g" "$@"
ls -l "$out/xfs.kmod"
