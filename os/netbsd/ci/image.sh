#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# image.sh FILE
#
# Have Linux make an XFS image in FILE, and print the line that the module
# should print after it has read everything.  For root on Linux.

set -eu
img=$1
mnt=$(mktemp -d)

rm -f "$img"
truncate -s 512M "$img"
mkfs.xfs -q -f "$img"
mount -o loop "$img" "$mnt"

# Directories in each of the forms they have, from the inode to a B+tree.
mkdir "$mnt/empty" "$mnt/few" "$mnt/many"
for i in 1 2 3 4; do
	echo "file $i" > "$mnt/few/$i"
done
(cd "$mnt/many" && seq -f 'a-name-that-takes-some-room-%06g' 1 20000 |
    xargs touch)
cp -R /usr/include "$mnt/include"

# Holes, preallocated space that reads as zeroes, and many extents.
dd if=/dev/urandom of="$mnt/large" bs=1M count=20 2> /dev/null
truncate -s 1G "$mnt/hole"
dd if=/dev/urandom of="$mnt/hole" bs=4k count=3 seek=1000 conv=notrunc \
    2> /dev/null
fallocate -l 3M "$mnt/unwritten"
python3 - "$mnt/extents" << 'EOF'
import sys
with open(sys.argv[1], 'wb') as f:
    for i in range(3000):
        f.seek(i * 8192)
        f.write(bytes([i % 251]) * 4096)
EOF
printf 'end not at a block' > "$mnt/short"

ln -s few/1 "$mnt/link"
ln -s "$(printf '%01000d' 0)" "$mnt/longlink"
mkfifo "$mnt/fifo"
mknod "$mnt/dev" c 1 3
sync

python3 - "$mnt" << 'EOF'
import os, stat, sys, zlib
dirs = files = others = size = total = 0
for top, d, names in os.walk(sys.argv[1]):
    dirs += 1
    links = [n for n in d if os.path.islink(os.path.join(top, n))]
    for n in names + links:
        p = os.path.join(top, n)
        st = os.lstat(p)
        if stat.S_ISREG(st.st_mode):
            s = 1
            with open(p, 'rb') as f:
                while b := f.read(1 << 20):
                    s = zlib.adler32(b, s)
            files += 1
            size += st.st_size
            total += s
        else:
            others += 1
            if stat.S_ISLNK(st.st_mode):
                total += zlib.adler32(os.readlink(p).encode())
print(f'xfs walk: dirs {dirs} files {files} others {others} '
      f'bytes {size} sum {total}')
EOF
umount "$mnt"
rmdir "$mnt"
