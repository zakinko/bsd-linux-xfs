#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Damage the log of an image that is to be replayed, and see that xfsrw
# survives it: it may replay the log or refuse to, but not crash, have a
# sanitizer complain, or go on forever.
#
# usage: corrupt_log.py xfsrw image rounds [seed]
#	 corrupt_log.py xfsrw image length | lsn
#
# The second makes one log that XFS is known never to finish with, and has the
# kernel of this machine, which is Linux, try the same.  Needs root.  So does
# the first if there is no end: it is no failure if Linux has none either.
#
# In two of three rounds the checksums of the records are put right again, as
# somebody would who means harm.  Then the damage is to what the operations in
# a record say, as a transaction that XFS wrote never has it.  XFS itself takes
# the word of a log whose checksums are right for some of that.  Where the code
# from Linux falls over it the place is listed, and only other failures count.

import copy
import os
import random
import re
import signal
import struct
import subprocess
import sys
import tempfile
import time

from corrupt import SANITIZERS, crc32c, damage, is_clean

SECT = 512
MAGIC = 0xfeedbabe
CYCLES = 64             # words of cycle data in a header of 512 bytes
HDR_SUM = 328           # so much of a header is in the checksum
EXT_SUM = 4 + 4 * CYCLES


class Record:
    """A record of the log, with the words back that the cycle replaced."""

    def __init__(self, log, at):
        (self.cycle, self.version, self.len, self.lsn, self.tail, self.crc,
         self.prev, self.nops) = struct.unpack(">4xIIIQQ4sII",
                                               log[at:at + 44])
        self.at = at
        size, = struct.unpack(">I", log[at + 320:at + 324])
        self.nhdr = max(1, -(-size // (CYCLES * SECT)))
        self.head = bytearray(log[at:at + self.nhdr * SECT])
        start = at + self.nhdr * SECT
        disk = log[start:start + self.len]
        self.whole = len(disk) == self.len and self.len % SECT == 0 and \
            0 < self.len <= size <= 1 << 18 and self.version == 2
        self.good = self.whole and self.sum(disk) == self.crc
        self.data = bytearray(disk)
        if self.good:
            for i in range(self.len // SECT):
                w = self.word(i)
                self.data[i * SECT:i * SECT + 4] = self.head[w:w + 4]

    @staticmethod
    def word(i):
        """Where the header has the first word of a sector."""
        hdr, i = divmod(i, CYCLES)
        return 44 + 4 * i if hdr == 0 else hdr * SECT + 4 + 4 * i

    def sum(self, disk):
        head = bytearray(self.head[:HDR_SUM])
        head[32:36] = bytes(4)
        n = max(1, -(-self.len // (CYCLES * SECT)))
        for i in range(1, n):
            head += self.head[i * SECT:i * SECT + EXT_SUM]
        return struct.pack("<I", crc32c(bytes(head) + disk))

    def pack(self):
        """What belongs on the disk."""
        disk = bytearray(self.data)
        for i in range(self.len // SECT):
            w = self.word(i)
            self.head[w:w + 4] = disk[i * SECT:i * SECT + 4]
            disk[i * SECT:i * SECT + 4] = struct.pack(">I", self.cycle)
        self.head[32:36] = self.sum(bytes(disk))
        return bytes(self.head + disk)

    def ops(self):
        """The operations, as (offset, length without the header)."""
        at = 0
        for _ in range(self.nops):
            if at + 12 > self.len:
                return
            n, = struct.unpack(">I", self.data[at + 4:at + 8])
            yield at, min(n, self.len - at - 12)
            at += 12 + n


def find_log(f):
    """Its place in the image, from the super block."""
    f.seek(0)
    sb = f.read(SECT)
    bsize, = struct.unpack(">I", sb[4:8])
    start, = struct.unpack(">Q", sb[48:56])
    agblocks, = struct.unpack(">I", sb[84:88])
    blocks, = struct.unpack(">I", sb[96:100])
    agno, agbno = start >> sb[124], start & ((1 << sb[124]) - 1)
    return (agno * agblocks + agbno) * bsize, blocks * bsize


def live_records(log):
    """Those that will be replayed."""
    found = []
    for at in range(0, len(log), SECT):
        if log[at:at + 4] == struct.pack(">I", MAGIC):
            r = Record(log, at)
            if r.good:
                found.append(r)
    if not found:
        return []
    tail = max(found, key=lambda r: r.lsn).tail
    return [r for r in found if r.lsn >= tail]


def damage_ops(rnd, r):
    ops = list(r.ops())
    for _ in range(rnd.randrange(1, 4)):
        at, n = rnd.choice(ops)
        # small ones are what describes a change, and more fun than its data
        if n > 256 and rnd.random() < 0.8:
            at, n = rnd.choice(ops)
        if n == 0 or rnd.random() < 0.2:
            start, n = at, 12
        else:
            start = at + 12
        part = r.data[start:start + n]
        damage(rnd, part, None)
        r.data[start:start + n] = part


def forge_length(f, start, live):
    """Give the buffer of an inode the length -1."""
    # not of the last ones, whose transaction may lack its end
    for r in live[len(live) // 2:]:
        for at, n in r.ops():
            # struct xfs_inode_log_format, in the byte order of the machine
            if n != 56:
                continue
            kind, parts = struct.unpack("=HH", r.data[at + 12:at + 16])
            if kind == 0x123b and 2 <= parts <= 4:
                r.data[at + 60:at + 64] = b"\xff" * 4
                f.seek(start + r.at)
                f.write(r.pack())
                return True
    return False


def forge_lsn(f, start, live):
    """Have the last record say that it is far ahead of where it is."""
    r = max(live, key=lambda r: r.lsn)
    r.head[16:20] = struct.pack(">I", 0xf723)
    f.seek(start + r.at)
    f.write(r.pack())
    return True


def one_round(rnd, f, start, live):
    """Returns what was done."""
    how = rnd.randrange(3)
    r = copy.deepcopy(rnd.choice(live))
    size = len(r.head) + r.len
    if how == 0:
        # anywhere, and nobody corrects the checksum
        f.seek(start + r.at)
        buf = bytearray(f.read(size))
        damage(rnd, buf, None)
        what = "bytes"
    elif how == 1:
        damage_ops(rnd, r)
        buf = r.pack()
        what = "operations"
    else:
        # fields of the header, the checksum is right
        at = rnd.choice((4, 8, 12, 16, 24, 36, 40, 300, 320))
        r.pack()
        r.head[at:at + 4] = rnd.choice(
            (bytes(4), b"\xff" * 4, b"\x7f\xff\xff\xff", rnd.randbytes(4),
             struct.pack(">I", rnd.randrange(1 << 16))))
        disk = r.data
        for i in range(r.len // SECT):
            disk[i * SECT:i * SECT + 4] = struct.pack(">I", r.cycle)
        r.head[32:36] = r.sum(bytes(disk))
        buf = r.head + disk
        what = "header"
    f.seek(start + r.at)
    f.write(buf)
    return what


def backtraces(p):
    r = subprocess.run(["gdb", "-p", str(p.pid), "-batch", "-ex",
                        "thread apply all backtrace 25"],
                       stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.DEVNULL)
    return r.stdout.decode(errors="replace")


def recover(xfsrw, img):
    """Returns how it ended, or where all threads were if it did not.

    What takes long and ends after all may wait for something that XFS does
    every 30 seconds, so show that."""
    with tempfile.TemporaryFile() as err:
        p = subprocess.Popen([xfsrw, img, "recover"],
                             stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=err,
                             env={**os.environ, **SANITIZERS})
        slow = stacks = None
        try:
            p.wait(timeout=15)
        except subprocess.TimeoutExpired:
            stacks = backtraces(p)
        try:
            p.wait(timeout=105)
            slow, stacks = stacks, None
        except subprocess.TimeoutExpired:
            stacks = backtraces(p)
            p.kill()
            p.wait()
        err.seek(0)
        text = err.read()
    if slow:
        main_thread = slow[slow.rfind("\nThread 1 "):]
        print("slow, status %d:%s\n%s" % (p.returncode, main_thread,
              text[-1500:].decode(errors="replace")), flush=True)
    return subprocess.CompletedProcess(p.args, p.returncode, stacks, text)


def waits_for(stacks):
    """Who in xfs/ waits for what it will never get, if any: so much memory,
    or space in the log."""
    m = re.search(r"\bxport_memory_wait \(.*\n#\d+ .* at (xfs/\S+:\d+)",
                  stacks) or \
        re.search(r"\bxlog_grant_head_wait \(.* at (xfs/\S+:\d+)", stacks)
    return m and m.group(1)


def place(stderr):
    """The first line of this program in the report of a sanitizer.

    Whoever asks for too much memory is to blame, not the allocator."""
    text = stderr.decode(errors="replace")
    if "out of memory" in text or "allocation-size-too-big" in text:
        text = re.sub(r"^ *#\d+ .*\b(?:port/slab|os/user/os_user)\.c:.*$", "",
                      text, flags=re.M)
    m = re.search(r"^(\S+:\d+):\d+: runtime error:", text, re.M) or \
        re.search(r"^ *#\d+ 0x\w+ in \S+ ((?:\S*/)?(?:xfs|port|os)/\S+?:\d+)",
                  text, re.M)
    if m is None:
        return "?"
    # The directory above may well be called something-xfs.
    return re.sub(r"^.*/(?=(?:xfs|port|os)/)", "", m.group(1))


def fewer_groups(stderr):
    """XFS takes over the super block from the log before it refuses one with
    fewer groups, and then frees no more groups than that one has.  Nothing
    but that may be wrong."""
    return b"Shrinking AG count in log recovery" in stderr and \
        b"runtime error:" not in stderr and \
        b"AddressSanitizer:DEADLYSIGNAL" not in stderr and \
        re.findall(rb"ERROR: (\w+):", stderr) == [b"LeakSanitizer"] and \
        all(b" in xfs_initialize_perag " in leak for leak in
            re.split(rb"\n(?=(?:Direct|Indirect) leak )", stderr)[1:])


def ends(what, argv):
    """Does this command of the kernel's come to an end?"""
    p = subprocess.Popen(argv, stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        status = p.wait(timeout=120)
    except subprocess.TimeoutExpired:
        with open("/proc/%d/stack" % p.pid) as f:
            print("Linux %s: %s: no end\n%s" %
                  (os.uname().release, what, f.read()), flush=True)
        return None
    print("Linux %s: %s ends with status %d" %
          (os.uname().release, what, status), flush=True)
    return status


def linux_ends(img):
    """Does the kernel come to an end with this one?  Says what it did."""
    where = tempfile.mkdtemp()
    status = ends("mount", ["mount", "-t", "xfs", "-o", "loop,nouuid", img,
                            where])
    if status == 0:
        status = ends("umount", ["umount", where])
    return status is not None


def try_forged(xfsrw, img, start, live, forge):
    victim = img + ".forged"
    subprocess.run(["cp", "--sparse=always", img, victim], check=True)
    with open(victim, "r+b") as f:
        if not forge(f, start, live):
            sys.exit("nothing to forge in this log")
    # before we touch it
    subprocess.run(["cp", "--sparse=always", victim, victim + ".linux"],
                   check=True)
    r = recover(xfsrw, victim)
    if r.stdout is None:
        print("we end with status %d, %s" % (r.returncode, place(r.stderr)))
    else:
        print("we: no end, by %s" % waits_for(r.stdout))
    linux_ends(victim + ".linux")
    os.unlink(victim)


def linux_as_well(img, seed, start, live):
    """The same damage again, for the kernel."""
    victim = img + ".linux%d" % seed
    subprocess.run(["cp", "--sparse=always", img, victim], check=True)
    with open(victim, "r+b") as f:
        one_round(random.Random(seed), f, start, live)
    if not linux_ends(victim):
        return True     # it still has the file
    os.unlink(victim)
    return False


def stopped(number, frame):
    sys.exit("stopped by signal %d" % number)


FORGE = {"length": forge_length, "lsn": forge_lsn}


def main():
    xfsrw, img, rounds = sys.argv[1], sys.argv[2], sys.argv[3]
    seed = int(sys.argv[4]) if len(sys.argv) > 4 else 1
    victim = img + ".damaged"
    with open(img, "rb") as f:
        start, size = find_log(f)
        f.seek(start)
        log = f.read(size)
    live = live_records(log)
    print("%d records to replay" % len(live), flush=True)
    if not live:
        return
    if rounds in FORGE:
        return try_forged(xfsrw, img, start, live, FORGE[rounds])
    signal.signal(signal.SIGTERM, stopped)
    rounds = int(rounds)
    tally, bad = {}, 0
    longest, spent, start_of_all = (0, None), 0, time.monotonic()
    for i in range(seed, seed + rounds):
        rnd = random.Random(i)
        subprocess.run(["cp", "--sparse=always", img, victim], check=True)
        with open(victim, "r+b") as f:
            what = one_round(rnd, f, start, live)
        began = time.monotonic()
        try:
            r = recover(xfsrw, victim)
        except SystemExit:
            print("seed %d: %s: stopped after %d seconds" %
                  (i, what, time.monotonic() - began), flush=True)
            raise
        took = time.monotonic() - began
        spent += took
        if r.stdout is None:
            longest = max(longest, (took, i))
        if r.stdout is not None:
            where = waits_for(r.stdout)
            if what != "bytes" and where and \
                    linux_as_well(img, i, start, live):
                key = what, "believed for ever by " + where + \
                    ", by Linux as well"
                tally[key] = tally.get(key, 0) + 1
                continue
            print("seed %d: %s: no end" % (i, what))
            print(r.stdout, r.stderr[-3000:].decode(errors="replace"),
                  flush=True)
            bad += 1
            continue
        if is_clean(r):
            key = what, "refused" if r.returncode else "replayed"
            tally[key] = tally.get(key, 0) + 1
            continue
        where = place(r.stderr)
        if fewer_groups(r.stderr):
            where = "xfs/xfs_buf_item_recover.c:758"
        if what != "bytes" and where.startswith("xfs/"):
            key = what, "believed by " + where
            tally[key] = tally.get(key, 0) + 1
            continue
        print("seed %d: %s: status %d" % (i, what, r.returncode))
        print(r.stderr[-5000:].decode(errors="replace"))
        bad += 1
    os.unlink(victim)
    for (what, came), n in sorted(tally.items()):
        print("%5d %s, %s" % (n, what, came))
    print("the longest that ended took %.1f seconds, seed %s" % longest)
    print("%d of %d seconds went into recovery" %
          (spent, time.monotonic() - start_of_all))
    print("%d of %d rounds failed" % (bad, rounds), flush=True)
    sys.exit(bad != 0)


main()
