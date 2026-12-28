#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# images.sh DIR ROUNDS
#
# Make the images of os/user/tests, one with access control lists, and ways to
# damage the small one.  For root on Linux.

set -eu
dir=$1 rounds=$2
here=$(cd "$(dirname "$0")" && pwd)
tests=$here/../../user/tests

# Linux is now and then not done with a loop device when it hands it out
# again, and the mount fails with "already mounted".
sh "$tests/images.sh" "$dir" || {
	sleep 5
	sh "$tests/images.sh" "$dir"
}

cp --sparse=always "$dir/small.img" "$dir/work.img"
PRISTINE=$dir/small.img PATCHES=$dir/patches \
    python3 "$tests/corrupt.py" "$here/tools/savediff.py" "$dir/work.img" \
    "$rounds"

# Users 1001 and 1002 are in no group of interest, and 1003 is in 2001.  The
# mode of each file alone would give the wrong answer; guest-mount-rc asks.
truncate -s 512M "$dir/acl.img"
mkfs.xfs -q "$dir/acl.img"
mnt=$(mktemp -d)
mount -o loop "$dir/acl.img" "$mnt"
for f in user mask group other; do
	echo "$f" > "$mnt/$f"
	chown 0:2001 "$mnt/$f"
	chmod 640 "$mnt/$f"
done
setfacl -m u:1001:r "$mnt/user"
setfacl -m u:1001:r,m::- "$mnt/mask"
setfacl -m u:1001:r,g::- "$mnt/group"
chmod 604 "$mnt/other"
setfacl -m u:1002:- "$mnt/other"
umount "$mnt"
rmdir "$mnt"
