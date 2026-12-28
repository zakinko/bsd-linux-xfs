#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Fill a mounted XFS file system with something of everything that is stored in
# more than one way.  usage: populate.py mountpoint

import os
import random
import socket
import stat
import subprocess
import sys

rnd = random.Random(1)
small = "SMALL" in os.environ


def many(n):
    return n // 10 if small else n


def put(path, data=b""):
    with open(path, "wb") as f:
        f.write(data)


def files(top):
    bsize = os.statvfs(top).f_bsize
    os.mkdir("files")
    os.chdir("files")
    put("empty")
    put("one", b"x")
    put("block", rnd.randbytes(bsize))
    put("tail", rnd.randbytes(3 * bsize + 17))
    put("large", rnd.randbytes(many(9 << 20)))

    # holes, with data in between and a hole at the end
    with open("sparse", "wb") as f:
        for off in (5 << 10, 3 << 20, 70 << 20, many(200 << 20)):
            f.seek(off)
            f.write(rnd.randbytes(5000))
        f.truncate(many(300 << 20) + 3)

    # so many extents that they need a btree
    with open("extents", "wb") as f:
        for i in range(many(3000)):
            f.seek(2 * i * bsize)
            f.write(bytes([i % 255 + 1]) * bsize)

    # space without data: must read as zeroes, whatever is there on the disk
    fd = os.open("unwritten", os.O_RDWR | os.O_CREAT)
    os.posix_fallocate(fd, 0, 8 << 20)
    os.pwrite(fd, rnd.randbytes(10000), 1 << 20)
    os.pwrite(fd, rnd.randbytes(100), (6 << 20) + 50)
    os.close(fd)
    put("past-end", b"short")
    subprocess.run(["fallocate", "-n", "-l", "1M", "past-end"], check=True)
    put("punched", rnd.randbytes(4 << 20))
    subprocess.run(["fallocate", "-p", "-o", "1M", "-l", "1M", "punched"],
                   check=True)

    # blocks shared by two files, one of them changed afterwards
    if subprocess.run(["cp", "--reflink=always", "large", "clone"],
                      stderr=subprocess.DEVNULL).returncode == 0:
        with open("clone", "r+b") as f:
            f.seek(1 << 19)
            f.write(b"changed" * 1000)
    os.chdir("..")


def special():
    os.mkdir("special")
    os.chdir("special")
    os.mkfifo("fifo")
    os.mknod("char", 0o600 | stat.S_IFCHR, os.makedev(5, 1))
    os.mknod("blk", 0o660 | stat.S_IFBLK, os.makedev(259, 70000))
    s = socket.socket(socket.AF_UNIX)
    s.bind("sock")
    s.close()

    put("hard1", b"linked")
    os.link("hard1", "hard2")
    os.link("hard1", "../hard3")

    for n in (1, 10, 300, 400, 500, 900, 1023):
        os.symlink("t" * n, "sym%d" % n)
    os.symlink("../files/one", "relative")

    put("setid", b"#!")
    os.chown("setid", 70000, 4000000000)
    os.chmod("setid", 0o6755)
    os.mkdir("sticky")
    os.chmod("sticky", 0o1777)

    for name, sec, nsec in (("epoch", 0, 0), ("before", -86401, 999999999),
                            ("1902", -2140000000, 1),
                            ("2037", 2145916800, 123456789),
                            ("2100", 4102444800, 5)):
        put("time-" + name)
        os.utime("time-" + name, ns=(0, sec * 10**9 + nsec))
    os.chdir("..")


def names():
    os.mkdir("names")
    os.chdir(b"names")
    for n in (b"with space", b"back\\slash", b"new\nline", b"n" * 255,
              "日本語".encode(), b"\xff\xfe", b"-dash", b"..."):
        put(n, n)
    os.chdir("..")


def directories():
    # short form, one block, one leaf, a node above the leaves, and so many
    # blocks in pieces that the map of the directory is a btree
    for name, count, length in (("dir-0", 0, 1), ("dir-sf", 4, 10),
                                ("dir-block", 30, 20), ("dir-leaf", 400, 30),
                                ("dir-node", many(6000), 60),
                                ("dir-big", many(25000), 120)):
        os.mkdir(name)
        for i in range(count):
            p = "%s/%06d-%s" % (name, i, "e" * length)
            put(p, b"%d" % i if i % 50 == 0 else b"")
        # leave free space inside
        for i in range(0, count, 7):
            os.unlink("%s/%06d-%s" % (name, i, "e" * length))

    d = "."
    for i in range(40):
        d += "/deep"
        os.mkdir(d)

    # Two directories that grow in turns get no two blocks in a row.
    os.mkdir("dir-a")
    os.mkdir("dir-b")
    for i in range(many(8000)):
        for d in ("dir-a", "dir-b"):
            put("%s/%05d-%s" % (d, i, "f" * 200))


def attributes():
    os.mkdir("attrs")
    os.chdir("attrs")
    put("small")
    os.setxattr("small", "user.a", b"1")
    os.setxattr("small", "user.empty", b"")
    os.setxattr("small", "trusted.t", b"\x00\xff")
    os.setxattr("small", "security.s", b"secret")

    put("leaf")
    for i in range(20):
        os.setxattr("leaf", "user.name%d" % i, rnd.randbytes(100))

    # All the names together must fit in what listxattr can return, 64k.
    put("node")
    for i in range(many(600)):
        os.setxattr("node", "user.%s%d" % ("n" * (i % 100), i),
                    rnd.randbytes(i % 250))
    for i in range(0, many(600), 9):
        os.removexattr("node", "user.%s%d" % ("n" * (i % 100), i))

    put("remote")
    for n in (3000, 10000, 65536):
        os.setxattr("remote", "user.value%d" % n, rnd.randbytes(n))

    os.mkdir("on-dir")
    os.setxattr("on-dir", "user.d", b"directory")
    os.symlink("nowhere", "on-link")
    os.setxattr("on-link", "trusted.l", b"link", follow_symlinks=False)
    os.chdir("..")


def main():
    top = sys.argv[1]
    os.chdir(top)
    files(top)
    special()
    names()
    directories()
    attributes()


main()
