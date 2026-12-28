#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# Keep xfs/ and port/ free of any particular operating system.

cd "$(dirname "$0")/.." || exit 1

bad=$(grep -rnE \
    -e '__(NetBSD|FreeBSD|OpenBSD|DragonFly|APPLE|linux|sun)__' \
    -e '#[[:space:]]*include[[:space:]]*<(sys|uvm|vm|machine|miscfs|dev)/' \
    -e '#[[:space:]]*include[[:space:]]*<(pthread|unistd|stdio|stdlib|string)\.h' \
    --include='*.[ch]' xfs port | grep -v '^port/tests/')
if [ -n "$bad" ]; then
	echo "xfs/ and port/ must not depend on one operating system:"
	echo "$bad"
	exit 1
fi
echo "xfs/ and port/ name no operating system"
