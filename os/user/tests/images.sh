#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Make images of every kind, with image.sh.  usage: images.sh directory

set -eu

here=$(cd "$(dirname "$0")" && pwd)
dir=$1
mkdir -p "$dir"

image() {
	name=$1
	shift
	echo "$name: $*"
	sh "$here/image.sh" "$dir/$name.img" "$@"
}

image default
image b1k -b size=1024
image b64k -b size=65536
image sect4k -s size=4096
image old -m rmapbt=0,reflink=0,bigtime=0,inobtcount=0,finobt=0 \
    -i sparse=0,nrext64=0
image inode2k -i size=2048
image dir64k -n size=65536
image ci -n version=ci
image new -m metadir=1 -n parent=1 -i exchange=1
LOG=1 image extlog
SIZE=4G image ags -d agcount=24

# Something small, to be damaged many times.
SMALL=1 image small -b size=1024
