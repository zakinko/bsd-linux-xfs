#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Make an XFS image with the kernel of this machine, which is Linux, and the
# list of what is in it.  Needs root.
#
# usage: image.sh image [mkfs.xfs options]
#
# With LOG set the log is in a file of its own, image.log.
# With SMALL set there is less of everything.  SIZE is the size of the image.
#
# Leaves image, image.manifest, and image.dirty: a copy with a log that has to
# be replayed.

set -eu

here=$(cd "$(dirname "$0")" && pwd)
img=$1
shift
mnt=$(mktemp -d)
logdev=
cleanup() {
	umount "$mnt" 2>/dev/null || :
	rmdir "$mnt"
	[ -z "$logdev" ] || losetup -d "$logdev"
}
trap cleanup EXIT

rm -f "$img"
truncate -s "${SIZE:-1G}" "$img"
opts=loop
if [ -n "${LOG:-}" ]; then
	truncate -s 100M "$img.log"
	logdev=$(losetup -f --show "$img.log")
	set -- "$@" -l "logdev=$logdev"
	opts=loop,logdev=$logdev
fi
mkfs.xfs -q "$@" "$img"
mount -o $opts,noatime "$img" "$mnt"
python3 "$here/populate.py" "$mnt"
umount "$mnt"

mount -o $opts,ro "$img" "$mnt"
python3 "$here/manifest.py" "$mnt" > "$img.raw"
LC_ALL=C sort "$img.raw" > "$img.manifest"
rm "$img.raw"
wc -l "$img.manifest"
umount "$mnt"

[ -z "$logdev" ] || exit 0
cp --sparse=always "$img" "$img.dirty"
mount -o loop,noatime "$img.dirty" "$mnt"
mkdir "$mnt/late"
touch "$mnt/late/file"
xfs_io -x -c 'shutdown -f' "$mnt"
umount "$mnt"
