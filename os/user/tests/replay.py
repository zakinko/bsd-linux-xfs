#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# From what the dm-log-writes target of Linux has recorded, make the disk as a
# loss of power could have left it at several moments: with all that was
# written up to a flush, and after it any part of the rest.
#
# usage: replay.py log size count seed command...
#
# The command is run with the name of each image added.  The format is that of
# Documentation/admin-guide/device-mapper/log-writes.rst.

import os
import random
import struct
import subprocess
import sys

MAGIC = 0x6a736677736872
FLUSH, FUA, DISCARD, MARK = 1, 2, 4, 8


def entries(f):
    magic, version, count, sect = struct.unpack("<QQQI", f.read(28))
    if magic != MAGIC or version != 1:
        sys.exit("not a log of writes")
    pos = sect
    for _ in range(count):
        f.seek(pos)
        sector, nr, flags, _ = struct.unpack("<QQQQ", f.read(32))
        pos += sect
        data = 0 if flags & (DISCARD | MARK) else nr * sect
        yield flags, sector * sect, pos, data
        pos += data


def apply(log, img, e):
    _, off, pos, n = e
    while n > 0:
        log.seek(pos)
        data = log.read(min(n, 1 << 20))
        img.seek(off)
        img.write(data)
        off, pos, n = off + len(data), pos + len(data), n - len(data)


def split(every):
    """Into runs that end where the disk was told to empty its cache."""
    runs, cur = [], []
    for e in every:
        if e[0] & FLUSH and cur:
            runs.append(cur)
            cur = []
        cur.append(e)
    runs.append(cur)
    return runs


def main():
    size, count = int(sys.argv[2]), int(sys.argv[3])
    rnd = random.Random(int(sys.argv[4]))
    command = sys.argv[5:]
    bad = 0
    with open(sys.argv[1], "rb") as log:
        runs = split(entries(log))
        first = len(runs) // 10
        points = set(rnd.sample(range(first, len(runs)),
                                min(count, len(runs) - first)))
        print("%d flushes, %d states of the disk" % (len(runs), len(points)))
        base = sys.argv[1] + ".base"
        with open(base, "w+b") as img:
            img.truncate(size)
            for i, run in enumerate(runs):
                if i in points:
                    img.flush()
                    copy = "%s.%d" % (sys.argv[1], i)
                    subprocess.run(["cp", "--sparse=always", base, copy],
                                   check=True)
                    keep = rnd.random()
                    with open(copy, "r+b") as c:
                        for e in run:
                            if e[0] & FUA or rnd.random() < keep:
                                apply(log, c, e)
                    bad |= subprocess.run(command + [copy]).returncode
                    os.unlink(copy)
                for e in run:
                    apply(log, img, e)
        os.unlink(base)
    sys.exit(bad != 0)


main()
