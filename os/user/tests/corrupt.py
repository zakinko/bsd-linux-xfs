#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Damage an image at random and see that xfsread survives it: any exit status
# is fine, a signal, a sanitizer's report or no end is not.
#
# usage: corrupt.py xfsread image rounds [seed]
#
# Every other round the checksum of a damaged block is put right again, as
# somebody would who means harm.  Otherwise almost nothing gets past it.

import os
import random
import struct
import subprocess
import sys

POLY = 0x82f63b78
TABLE = []
for n in range(256):
    c = n
    for _ in range(8):
        c = (c >> 1) ^ (POLY if c & 1 else 0)
    TABLE.append(c)

# magic number: (its offset, offset of the checksum, size or None for a block)
SECTOR, INODE, DIRBLK, BLOCK = "sect", "inode", "dir", "block"
KINDS = [
    (b"XFSB", 0, 224, SECTOR), (b"XAGF", 0, 216, SECTOR),
    (b"XAGI", 0, 312, SECTOR), (b"XAFL", 0, 32, SECTOR),
    (b"AB3B", 0, 52, BLOCK), (b"AB3C", 0, 52, BLOCK),
    (b"IAB3", 0, 52, BLOCK), (b"FIB3", 0, 52, BLOCK),
    (b"RMB3", 0, 52, BLOCK), (b"R3FC", 0, 52, BLOCK),
    (b"BMA3", 0, 64, BLOCK),
    (b"XDB3", 0, 4, DIRBLK), (b"XDD3", 0, 4, DIRBLK),
    (b"XDF3", 0, 4, DIRBLK),
    (b"\x3d\xf1", 8, 12, DIRBLK), (b"\x3d\xff", 8, 12, DIRBLK),
    (b"\x3e\xbe", 8, 12, DIRBLK), (b"\x3b\xee", 8, 12, BLOCK),
    (b"XARM", 0, 12, BLOCK), (b"XSLM", 0, 12, BLOCK),
    (b"IN", 0, 100, INODE),
]


def crc32c(data):
    c = 0xffffffff
    for b in data:
        c = TABLE[(c ^ b) & 0xff] ^ (c >> 8)
    return c ^ 0xffffffff


def find(img):
    """Offsets of metadata, as (offset, size, offset of the checksum)."""
    f = open(img, "rb")
    sb = f.read(512)
    bsize, = struct.unpack(">I", sb[4:8])
    sect, isize = struct.unpack(">HH", sb[102:106])
    size = {SECTOR: sect, INODE: isize, BLOCK: bsize,
            DIRBLK: bsize << sb[192]}
    found = {}
    end = os.path.getsize(img)
    off = 0
    while off < end:
        try:
            off = os.lseek(f.fileno(), off, os.SEEK_DATA)
        except OSError:
            break
        off -= off % sect
        f.seek(off)
        data = f.read(1 << 20)
        for i in range(0, len(data), min(sect, isize)):
            for magic, at, crc, kind in KINDS:
                if data.startswith(magic, i + at) and \
                        ((off + i) % (isize if kind == INODE else sect) == 0):
                    found.setdefault(magic, []).append(
                        (off + i, size[kind], crc))
                    break
        off += 1 << 20
    return found


def damage(rnd, buf, crc_at):
    how = rnd.randrange(4)
    at = rnd.randrange(len(buf)) if rnd.random() < 0.3 \
        else rnd.randrange(min(len(buf), 256))
    if how == 0:
        buf[at] ^= 1 << rnd.randrange(8)
    elif how == 1:
        buf[at] = rnd.choice((0, 1, 0x7f, 0x80, 0xff))
    elif how == 2:
        at &= ~3
        buf[at:at + 4] = rnd.choice((b"\xff" * 4, b"\0" * 4,
                                     b"\x7f\xff\xff\xff", rnd.randbytes(4)))
    else:
        n = min(rnd.randrange(1, 64), len(buf) - at)
        buf[at:at + n] = rnd.randbytes(n)


def one_round(rnd, f, found, fix):
    """Damage a few blocks.  Returns what was there before."""
    undo = []
    for _ in range(rnd.randrange(1, 5)):
        # each kind as often as the others, however few there are
        off, size, crc_at = rnd.choice(found[rnd.choice(sorted(found))])
        f.seek(off)
        old = f.read(size)
        if len(old) < size:
            continue
        buf = bytearray(old)
        damage(rnd, buf, crc_at)
        if fix:
            buf[crc_at:crc_at + 4] = bytes(4)
            buf[crc_at:crc_at + 4] = struct.pack("<I", crc32c(buf))
        f.seek(off)
        f.write(buf)
        undo.append((off, old))
    f.flush()
    return undo


def outcome(r):
    """What the damage came to, to see that the rounds are worth something."""
    if r.returncode == 0:
        return "not noticed"
    err = r.stderr.decode(errors="replace")
    if "xfsread: mount:" in err:
        return "not mounted"
    if "CRC error" in err:
        return "bad checksum"
    if "etadata corruption" in err or "Internal error" in err:
        return "found by a check"
    return "other error"


# What the sanitizers find must not look like an error that xfsread reports,
# whose exit status is 1 as well unless they are told otherwise.
SANITIZERS = {"ASAN_OPTIONS": "exitcode=99", "UBSAN_OPTIONS": "exitcode=99",
              "LSAN_OPTIONS": "exitcode=99"}


def is_clean(r):
    return r.returncode in (0, 1) and b"runtime error:" not in r.stderr and \
        b"Sanitizer" not in r.stderr


def survives(xfsread, img, args, desc, tally):
    try:
        r = subprocess.run([xfsread, "-m", "0x20000000"] + args,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                           env={**os.environ, **SANITIZERS}, timeout=300)
    except subprocess.TimeoutExpired:
        print("%s: no end" % desc)
        return False
    if is_clean(r):
        what = outcome(r)
        if what == "other error" and what not in tally:
            print("%s, for one:" % desc,
                  r.stderr[-300:].decode(errors="replace"))
        tally[what] = tally.get(what, 0) + 1
        return True
    print("%s: status %d" % (desc, r.returncode))
    print(r.stderr[-6000:].decode(errors="replace"))
    return False


def main():
    xfsread, img, rounds = sys.argv[1], sys.argv[2], int(sys.argv[3])
    seed = int(sys.argv[4]) if len(sys.argv) > 4 else 1
    found = find(img)
    print("; ".join("%s %d" % (k.decode("latin1").encode("unicode_escape")
                               .decode(), len(v))
                    for k, v in sorted(found.items())))
    bad = 0
    tally = {}
    with open(img, "r+b") as f:
        for i in range(seed, seed + rounds):
            rnd = random.Random(i)
            undo = one_round(rnd, f, found, i % 2 == 0)
            if not survives(xfsread, img, ["-n", img, "sum"],
                            "seed %d" % i, tally):
                bad += 1
            for off, old in reversed(undo):
                f.seek(off)
                f.write(old)
            f.flush()
    for what, n in sorted(tally.items()):
        print("%5d %s" % (n, what))
    print("%d of %d rounds failed" % (bad, rounds))
    sys.exit(bad != 0)


if __name__ == "__main__":
    main()
