#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Change a mounted XFS file system in every way there is until it goes away or
# the time is up, so that its log is full of all kinds of things.
# usage: load.py directory seconds seed processes

import ctypes
import errno
import fcntl
import os
import random
import stat
import struct
import sys
import time

FICLONERANGE = 0x4020940d
XFS_IOC_EXCHANGE_RANGE = 0x40285881
KEEP_SIZE, PUNCH, COLLAPSE, ZERO, INSERT, UNSHARE = 1, 2, 8, 16, 32, 64
NOREPLACE, EXCHANGE, WHITEOUT = 1, 2, 4
AT_FDCWD = -100

libc = ctypes.CDLL(None, use_errno=True)
libc.fallocate.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int64,
                           ctypes.c_int64]
libc.renameat2.argtypes = [ctypes.c_int, ctypes.c_char_p, ctypes.c_int,
                           ctypes.c_char_p, ctypes.c_uint]

EXPECTED = (errno.ENOENT, errno.EEXIST, errno.EINVAL, errno.ENOTEMPTY,
            errno.EISDIR, errno.ENOTDIR, errno.ENOSPC, errno.EOPNOTSUPP,
            errno.ENOTTY, errno.ENODATA, errno.ELOOP, errno.EXDEV,
            errno.EPERM, errno.ENXIO, errno.EFBIG, errno.EBUSY,
            errno.ENAMETOOLONG)


def check(r):
    if r < 0:
        e = ctypes.get_errno()
        raise OSError(e, os.strerror(e))


class Load:
    def __init__(self, seed):
        self.rnd = random.Random(seed)
        self.held = []
        self.ops = [getattr(self, n) for n in dir(self) if n[:3] == "op_"]

    def name(self):
        r = self.rnd
        n = r.randrange(120)
        d = "d%d" % r.randrange(4)
        return "%s/%d%s" % (d, n, "x" * (n * 3 % 230))

    def open(self, flags=0):
        return os.open(self.name(), os.O_RDWR | os.O_NOFOLLOW |
                       os.O_NONBLOCK | flags, 0o644)

    def range(self):
        r = self.rnd
        off = r.randrange(1 << r.randrange(10, 23))
        n = r.randrange(1, 1 << r.randrange(5, 20))
        if r.random() < 0.6:
            off &= ~4095
            n = (n + 4095) & ~4095
        return off, n

    def op_write(self):
        fd = self.open(os.O_CREAT)
        off, n = self.range()
        try:
            os.pwrite(fd, self.rnd.randbytes(n), off)
            if self.rnd.random() < 0.2:
                os.fsync(fd)
        finally:
            os.close(fd)

    op_write2 = op_write3 = op_write

    def op_pieces(self):
        """An extent for each block, so that maps grow into a btree."""
        fd = self.open(os.O_CREAT)
        try:
            for i in range(self.rnd.randrange(400)):
                os.pwrite(fd, b"p", i * 8192)
        finally:
            os.close(fd)

    def op_create_many(self):
        for i in range(self.rnd.randrange(100)):
            os.close(os.open(self.name(), os.O_CREAT | os.O_WRONLY, 0o600))

    def op_truncate(self):
        os.truncate(self.name(), self.range()[0])

    def op_fallocate(self):
        mode = self.rnd.choice((0, KEEP_SIZE, PUNCH | KEEP_SIZE, COLLAPSE,
                                ZERO, INSERT, UNSHARE))
        off, n = self.range()
        fd = self.open()
        try:
            check(libc.fallocate(fd, mode, off, n))
        finally:
            os.close(fd)

    op_fallocate2 = op_fallocate

    def op_clone(self):
        a = self.open()
        try:
            b = self.open(os.O_CREAT)
            try:
                off, n = self.range()
                off &= ~4095
                fcntl.ioctl(b, FICLONERANGE,
                            struct.pack("qQQQ", a, off, 0, off))
            finally:
                os.close(b)
        finally:
            os.close(a)

    op_clone2 = op_clone

    def op_exchange(self):
        a = self.open()
        try:
            b = self.open()
            try:
                size = min(os.fstat(a).st_size, os.fstat(b).st_size)
                fcntl.ioctl(b, XFS_IOC_EXCHANGE_RANGE,
                            struct.pack("iIQQQQ", a, 0, 0, 0,
                                        size & ~4095, 0))
            finally:
                os.close(b)
        finally:
            os.close(a)

    op_exchange2 = op_exchange

    def op_mkdir(self):
        os.mkdir(self.name())

    def op_rmdir(self):
        os.rmdir(self.name())

    def op_unlink(self):
        os.unlink(self.name())

    op_unlink2 = op_unlink

    def hold(self, fd):
        self.held.append(fd)
        if len(self.held) > 60:
            os.close(self.held.pop(self.rnd.randrange(60)))

    def op_unlink_open(self):
        """The file stays until it is closed, or until the log is replayed."""
        n = self.name()
        fd = os.open(n, os.O_RDWR | os.O_CREAT | os.O_NONBLOCK)
        self.hold(fd)
        os.unlink(n)

    def op_tmpfile(self):
        self.hold(os.open("d0", os.O_TMPFILE | os.O_RDWR))

    def op_link(self):
        os.link(self.name(), self.name(), follow_symlinks=False)

    def op_symlink(self):
        os.symlink("t" * self.rnd.randrange(1, 1023), self.name())

    def op_mknod(self):
        # no pipe: the next to open it for writing would wait for ever
        os.mknod(self.name(), stat.S_IFSOCK | 0o600)

    def op_rename(self):
        flags = self.rnd.choice((0, 0, NOREPLACE, EXCHANGE, WHITEOUT))
        check(libc.renameat2(AT_FDCWD, self.name().encode(), AT_FDCWD,
                             self.name().encode(), flags))

    op_rename2 = op_rename

    def op_setxattr(self):
        n = self.name()
        for i in range(self.rnd.randrange(30)):
            os.setxattr(n, "trusted.%d" % self.rnd.randrange(60),
                        self.rnd.randbytes(self.rnd.choice(
                            (0, 10, 200, 3000, 20000))),
                        follow_symlinks=False)

    op_setxattr2 = op_setxattr

    def op_removexattr(self):
        n = self.name()
        for x in os.listxattr(n, follow_symlinks=False):
            os.removexattr(n, x, follow_symlinks=False)

    def op_attr(self):
        n = self.name()
        os.chown(n, self.rnd.randrange(5000), 3, follow_symlinks=False)
        os.utime(n, (1, self.rnd.randrange(1 << 33)), follow_symlinks=False)

    def op_sync(self):
        if self.rnd.random() < 0.1:
            os.sync()

    def run(self, end):
        while time.monotonic() < end:
            try:
                self.rnd.choice(self.ops)()
            except OSError as e:
                if e.errno in (errno.EIO, errno.EROFS, errno.ESHUTDOWN):
                    return
                if e.errno not in EXPECTED:
                    raise


def main():
    top, seconds, seed, procs = sys.argv[1], float(sys.argv[2]), \
        int(sys.argv[3]), int(sys.argv[4])
    os.chdir(top)
    for i in range(4):
        os.makedirs("d%d" % i, exist_ok=True)
    end = time.monotonic() + seconds
    for i in range(procs):
        if os.fork() == 0:
            Load(seed * 100 + i).run(end)
            os._exit(0)
    bad = 0
    for i in range(procs):
        bad |= os.wait()[1]
    sys.exit(bad != 0)


main()
