#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Say what a mounted file system holds, the way "xfsread sum" does.
# usage: manifest.py mountpoint

import os
import stat
import sys
import zlib

TYPES = {stat.S_IFREG: "f", stat.S_IFDIR: "d", stat.S_IFLNK: "l",
         stat.S_IFCHR: "c", stat.S_IFBLK: "b", stat.S_IFIFO: "p",
         stat.S_IFSOCK: "s"}


def esc(name):
    return "".join(chr(c) if 0x20 < c < 0x7f and c != 0x5c else "\\%03o" % c
                   for c in name)


def crc_file(path):
    crc = 0
    with open(path, "rb") as f:
        while True:
            data = f.read(1 << 20)
            if not data:
                return crc
            crc = zlib.crc32(data, crc)


def show(path, name):
    st = os.lstat(path)
    crc = crc_file(path) if stat.S_ISREG(st.st_mode) else 0
    line = "%s %04o %d %d %d %d %d %d %d.%09d %d,%d %08x %s" % (
        TYPES[stat.S_IFMT(st.st_mode)], stat.S_IMODE(st.st_mode), st.st_uid,
        st.st_gid, st.st_nlink, st.st_ino, st.st_size, st.st_blocks,
        st.st_mtime_ns // 10**9, st.st_mtime_ns % 10**9,
        os.major(st.st_rdev), os.minor(st.st_rdev), crc, esc(name))
    if stat.S_ISLNK(st.st_mode):
        line += " -> " + esc(os.readlink(path))
    print(line)

    for x in os.listxattr(path, follow_symlinks=False):
        # The kernel makes these up from others.
        if x.startswith("system."):
            continue
        val = os.getxattr(path, x, follow_symlinks=False)
        print("x %d %08x %s %s" % (len(val), zlib.crc32(val),
                                   esc(os.fsencode(x)), esc(name)))
    return stat.S_ISDIR(st.st_mode)


# After many renames of directories a path can be too long for a system call,
# so each is entered.
def walk(path, name):
    if not show(path, name):
        return
    os.chdir(path)
    for e in os.listdir(b"."):
        walk(e, (b"" if name == b"/" else name) + b"/" + e)
    os.chdir(b"..")


sys.setrecursionlimit(10000)
walk(os.fsencode(sys.argv[1]), b"/")
