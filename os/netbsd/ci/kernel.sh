#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# kernel.sh BRANCH DIR
#
# Build NetBSD's cross tools and the test kernel under DIR, and leave only
# what building a module and booting need.  Runs on Linux.

set -eu
branch=$1 dir=$2
here=$(cd "$(dirname "$0")" && pwd)

mkdir -p "$dir"
cd "$dir"
git clone -q --depth 1 --branch "$branch" https://github.com/NetBSD/src.git src
git -C src log -1 --format='%H %cd' | tee source
cp "$here/XFSTEST" src/sys/arch/amd64/conf/XFSTEST

cd src
quiet() {
	"$@" > "$dir/log" 2>&1 || { tail -80 "$dir/log"; exit 1; }
}
quiet ./build.sh -U -u -m amd64 -j"$(nproc)" -V MKCTF=no -V MKDTRACE=no \
    -O "$dir/obj" -T "$dir/tools" -D "$dir/dest" tools
quiet ./build.sh -U -u -m amd64 -j"$(nproc)" -V MKCTF=no -V MKDTRACE=no \
    -O "$dir/obj" -T "$dir/tools" -D "$dir/dest" kernel=XFSTEST
cd ..

find obj -path '*XFSTEST/netbsd' -exec cp '{}' netbsd ';'
ls -l netbsd
rm -rf obj dest log src/.git
find src -mindepth 1 -maxdepth 1 ! -name sys ! -name common ! -name share \
    -exec rm -rf '{}' +
find src/share -mindepth 1 -maxdepth 1 ! -name mk -exec rm -rf '{}' +
find src/sys/external -name dist -path '*drm*' -prune -exec rm -rf '{}' +
du -sh .
