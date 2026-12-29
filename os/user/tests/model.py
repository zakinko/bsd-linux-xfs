#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Change an image at random by way of "xfsrw image shell", keep a model of what
# the files should be like, and compare.
#
# usage: model.py [options] xfsrw image
#
#	--seed n	the same number gives the same operations
#	--ops n		how many in each thread
#	--seconds n	stop after that time, if they are not done by then
#	--threads n	each works in a directory of its own
#	--dir name	prefix of these directories, which must be new
#	--crash n	have the power fail after n writes; then the model that
#			is saved has only what was made durable before
#	--full mb	fill the file system first, but for that much
#	--chaos		all threads in one directory, and no model
#	--save file	where to write the model, for --check
#	--arg x		one more argument for xfsrw
#	--bsd		there is a BSD kernel behind it, which has not all of the
#			calls, and other rules for some
#
# usage: model.py --check file < manifest
#
# where the manifest is from manifest.py or "xfsread sum".

import argparse
import errno
import os
import pickle
import random
import stat
import subprocess
import sys
import threading
import time
import zlib

KEEP, PUNCH, COLLAPSE, ZERO, INSERT, UNSHARE = 1, 2, 8, 16, 32, 64
NOREPLACE, EXCHANGE, WHITEOUT = 1, 2, 4
APPEND, DSYNC, SYNC = 1, 2, 4
BSD_MAXPATH = 900       # of 1024, the rest is for the mount point
MAXSIZE = 4 << 20
NPATTERN = 65536


def make_pattern():
    x, out = 1, bytearray()
    for i in range(NPATTERN):
        x = (x * 1103515245 + 12345) & 0xffffffff
        out.append(x >> 16 & 0xff)
    return bytes(out + out)


PATTERN = make_pattern()


def pattern(seed, n):
    start = seed * 4099 % NPATTERN
    block = PATTERN[start:start + NPATTERN]
    return (block * (n // NPATTERN + 1))[:n]


def quote(s):
    if isinstance(s, str):
        s = os.fsencode(s)
    return "".join(chr(c) if chr(c).isalnum() and c < 128 or c in b"-._/@"
                   else "%%%02x" % c for c in s)


def esc(name):
    return "".join(chr(c) if 0x20 < c < 0x7f and c != 0x5c else "\\%03o" % c
                   for c in os.fsencode(name))


class Stopped(Exception):
    """The power has failed."""


class Shell:
    """The program, and the way to ask it something from many threads."""

    def __init__(self, argv, crash):
        self.crash = crash
        self.p = subprocess.Popen(argv, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE)
        self.lock = threading.Lock()
        self.cond = threading.Condition()
        self.answers = {}
        self.ended = False
        self.reader = threading.Thread(target=self.read)
        self.reader.start()

    def read(self):
        for line in self.p.stdout:
            f = line.split()
            with self.cond:
                self.answers[int(f[0])] = (int(f[1]), f[2:])
                self.cond.notify_all()
        with self.cond:
            self.ended = True
            self.cond.notify_all()

    def ask(self, thread, op, *args):
        line = " ".join([str(thread), op] + [str(a) for a in args]) + "\n"
        try:
            with self.lock:
                self.p.stdin.write(line.encode())
                self.p.stdin.flush()
        except (BrokenPipeError, ValueError):
            raise Stopped
        with self.cond:
            while thread not in self.answers:
                if self.ended:
                    raise Stopped
                self.cond.wait()
            return self.answers.pop(thread)

    def close(self):
        try:
            self.p.stdin.close()
        except BrokenPipeError:
            pass
        self.reader.join()
        return self.p.wait()


class Node:
    def __init__(self, kind, mode, target=None, rdev="0,0"):
        self.kind = kind
        self.mode = mode
        self.uid, self.gid = os.geteuid(), os.getegid()
        self.nlink = 2 if kind == "d" else 1
        self.data = bytearray()
        self.target = target
        self.rdev = rdev
        self.xattrs = {}
        self.names = {}
        self.mtime = None
        self.unknown = False    # the contents, after a failure half way

    def lines(self, path, brief=False):
        """What the manifest should say, with None for what is not known."""
        size = len(self.data) if self.kind == "f" else \
            len(self.target) if self.kind == "l" else None
        crc = "%08x" % zlib.crc32(self.data)
        if self.unknown:
            size = crc = None
        elif size is not None:
            size = str(size)
        nlink = None if brief else str(self.nlink)
        main = (self.kind, "%04o" % self.mode, str(self.uid), str(self.gid),
                nlink, size, None if brief else self.mtime, self.rdev, crc,
                esc(self.target) if self.kind == "l" else "")
        attrs = {esc(n): (str(len(v)), "%08x" % zlib.crc32(v))
                 for n, v in self.xattrs.items()}
        return main, attrs


class Failed(Exception):
    pass


NOSPACE = (errno.ENOSPC, errno.EDQUOT)


class Thread:
    def __init__(self, shell, number, args):
        self.sh = shell
        self.n = number
        self.args = args
        self.rnd = random.Random("%d/%d" % (args.seed, number))
        self.top = "/%s%d" % (args.dir, number)
        self.root = Node("d", 0o755)
        self.dirs = {self.top: self.root}
        self.held = {}
        self.durable = {}
        self.serial = 0
        self.log = []
        self.nospace = 0
        self.done = 0
        self.features = args.features
        self.ops = []
        for n in dir(self):
            if n[:3] == "op_" and not (args.bsd and
                                       n in ("op_clone", "op_seek")):
                weight = getattr(self, n).__defaults__
                self.ops += [getattr(self, n)] * (weight or (4,))[0]

    # Asking

    def ask(self, *args):
        self.log.append(" ".join(str(a)[-80:] for a in args))
        r = self.sh.ask(self.n, *args)
        self.log[-1] += " = %d %s" % (r[0], b" ".join(r[1]).decode())
        del self.log[:-40]
        return r

    def turns(self):
        end = time.monotonic() + self.args.seconds
        while self.done < self.args.ops and time.monotonic() < end:
            self.done += 1
            yield self.done

    def fail(self, what):
        raise Failed("thread %d: %s\n\t%s" % (self.n, what,
                                             "\n\t".join(self.log)))

    def expect(self, ok, *args):
        """Ask, and see that it works or fails as it should."""
        error, result = self.ask(*args)
        if error in NOSPACE and ok and self.args.full:
            self.nospace += 1
            return None
        if (error == 0) != bool(ok):
            self.fail("expected %s" % ("success" if ok else "an error"))
        return result if error == 0 else None

    # Names

    def pick_dir(self):
        return self.rnd.choice(list(self.dirs))

    def pick_name(self):
        """A path, and the directory, name and file if there is one."""
        path = self.pick_dir()
        n = self.rnd.randrange(24)
        name = "%d" % n + ("é \\%" if n % 7 == 0 else "") + "x" * (n * 11 % 230)
        if self.args.bsd and len(path) + len(name) * 2 > BSD_MAXPATH:
            name = "%d" % n
        d = self.dirs[path]
        if d.names and self.rnd.random() < 0.5:
            name = self.rnd.choice(list(d.names))
        return path + "/" + name, d, name, d.names.get(name)

    def pick_file(self, kind="f"):
        """A path or a held file, and its node."""
        if self.held and self.rnd.random() < 0.15:
            slot = self.rnd.choice(list(self.held))
            if self.held[slot].kind in kind:
                return "@%d" % slot, self.held[slot]
        for i in range(20):
            path, d, name, node = self.pick_name()
            if node is not None and node.kind in kind:
                return path, node
        return None, None

    def touch(self, node):
        """It is about to change, so it is not durable any more."""
        for p in [p for p, (n, l) in self.durable.items() if n is node]:
            del self.durable[p]
        node.mtime = None

    def forget(self, path):
        """The same for a name and all below it."""
        for p in list(self.durable):
            if p == path or p.startswith(path + "/"):
                del self.durable[p]

    def add(self, path, d, name, node):
        d.names[name] = node
        d.mtime = None
        if node.kind == "d":
            d.nlink += 1
            self.add_dirs(path, node)

    def add_dirs(self, path, node):
        self.dirs[path] = node
        for n, c in node.names.items():
            if c.kind == "d":
                self.add_dirs(path + "/" + n, c)

    def take(self, path, d, name):
        node = d.names.pop(name)
        d.mtime = None
        if node.kind == "d":
            d.nlink -= 1
            for p in list(self.dirs):
                if p == path or p.startswith(path + "/"):
                    del self.dirs[p]
        return node

    def drop_link(self, node):
        node.nlink -= 2 if node.kind == "d" else 1

    def make(self, node, path, d, name, exists, *args):
        if self.args.bsd:
            node.gid = d.gid
        if exists is None:
            self.forget(path)
        r = self.expect(exists is None, *args)
        if r is not None:
            self.add(path, d, name, node)
            self.touch(d)

    def op_create(self, weight=6):
        path, d, name, node = self.pick_name()
        mode = self.rnd.choice((0o644, 0o600, 0o755, 0o4755, 0o444))
        self.make(Node("f", mode), path, d, name, node, "mknod", quote(path),
                  stat.S_IFREG | mode, 0, 0)

    def op_mkdir(self, weight=2):
        path, d, name, node = self.pick_name()
        if path.count("/") > 7 or len(self.dirs) > 30:
            return
        self.make(Node("d", 0o755), path, d, name, node, "mknod", quote(path),
                  stat.S_IFDIR | 0o755, 0, 0)

    def op_mknod(self, weight=1):
        path, d, name, node = self.pick_name()
        kinds = (("c", stat.S_IFCHR), ("b", stat.S_IFBLK),
                 ("p", stat.S_IFIFO), ("s", stat.S_IFSOCK))
        kind, fmt = self.rnd.choice(kinds[:3] if self.args.bsd else kinds)
        major, minor = self.rnd.randrange(200), self.rnd.randrange(70000)
        if kind in "ps":
            major = minor = 0
        self.make(Node(kind, 0o640, rdev="%d,%d" % (major, minor)), path, d,
                  name, node, "mknod", quote(path), fmt | 0o640, major, minor)

    def op_symlink(self, weight=2):
        path, d, name, node = self.pick_name()
        target = "t/" * self.rnd.choice((1, 20, 100, 300, 511))
        self.make(Node("l", 0o777, target=target), path, d, name, node,
                  "symlink", quote(path), quote(target))

    def op_link(self):
        src, node = self.pick_file("flcbps")
        path, d, name, exists = self.pick_name()
        if node is None or self.args.bsd and src[0] == "@":
            return
        self.touch(node)
        if exists is None:
            self.forget(path)
        r = self.expect(exists is None and node.nlink > 0, "link", quote(src),
                        quote(path))
        if r is not None:
            node.nlink += 1
            self.add(path, d, name, node)

    def op_unlink(self, weight=4):
        path, d, name, node = self.pick_name()
        self.forget(path)
        if node is not None:
            self.touch(node)
        ok = node is not None and node.kind != "d"
        if self.expect(ok, "unlink", quote(path)) is not None:
            self.drop_link(self.take(path, d, name))

    def op_rmdir(self, weight=2):
        path, d, name, node = self.pick_name()
        self.forget(path)
        ok = node is not None and node.kind == "d" and not node.names
        if self.expect(ok, "rmdir", quote(path)) is not None:
            self.drop_link(self.take(path, d, name))

    def rename_ok(self, a, b, src, dst, flags):
        if src is None or flags & NOREPLACE and dst is not None:
            return False
        if src is dst:
            return True
        if (b + "/").startswith(a + "/") and src.kind == "d" and a != b:
            return False
        if (a + "/").startswith(b + "/") and dst is not None and \
                dst.kind == "d" and a != b:
            return False
        if flags & EXCHANGE:
            return dst is not None
        if dst is None:
            return True
        if (src.kind == "d") != (dst.kind == "d"):
            return False
        return dst.kind != "d" or not dst.names

    def too_long(self, a, b):
        longest = max(len(p) for p in self.dirs
                      if p == a or p.startswith(a + "/"))
        return longest + len(b) - len(a) > BSD_MAXPATH - 250

    def op_rename(self, weight=6):
        a, ad, aname, src = self.pick_name()
        b, bd, bname, dst = self.pick_name()
        flags = self.rnd.choice((0, 0, 0, NOREPLACE, EXCHANGE, WHITEOUT))
        if self.args.bsd:
            flags = 0
            if a in self.dirs and self.too_long(a, b):
                return
        self.forget(a)
        self.forget(b)
        for n in (src, dst):
            if n is not None:
                self.touch(n)
        self.settled = False
        ok = self.rename_ok(a, b, src, dst, flags)
        if self.expect(ok, "rename", quote(a), quote(b), flags) is None:
            return
        if src is dst:
            # Of two names for one file, rename(2) of a BSD takes the first.
            if self.args.bsd and a != b:
                self.drop_link(self.take(a, ad, aname))
            return
        self.take(a, ad, aname)
        if dst is not None:
            self.take(b, bd, bname)
        self.add(b, bd, bname, src)
        if flags & EXCHANGE:
            self.add(a, ad, aname, dst)
        elif dst is not None:
            self.drop_link(dst)
        if flags & WHITEOUT:
            self.add(a, ad, aname, Node("c", 0))

    # Files open while their names go

    def op_hold(self, weight=2):
        path, d, name, node = self.pick_name()
        slot = self.rnd.randrange(6)
        if self.args.bsd and node is not None and node.kind not in "fd":
            return
        if self.expect(node is not None, "hold", slot, quote(path)) \
                is not None:
            self.held[slot] = node

    def op_drop(self, weight=1):
        if self.held:
            slot = self.rnd.choice(list(self.held))
            del self.held[slot]
            self.expect(True, "drop", slot)

    # Data

    def range(self, node):
        r = self.rnd
        off = r.randrange(1 << r.randrange(9, 22))
        n = r.randrange(1, 1 << r.randrange(4, 19))
        x = r.random()
        if x < 0.4:
            off &= ~4095
            n = (n + 4095) & ~4095
        elif x < 0.6 and node.data:
            off = r.randrange(len(node.data) + 1)
        return off, n

    def set_size(self, node, size):
        if size > len(node.data):
            node.data += bytes(size - len(node.data))
        else:
            del node.data[size:]

    def put(self, node, off, data):
        if off > len(node.data):
            self.set_size(node, off)
        node.data[off:off + len(data)] = data

    def op_write(self, weight=24):
        path, node = self.pick_file()
        if node is None:
            return
        off, n = self.range(node)
        flags = self.rnd.choice((0,) * 20 + (APPEND,) * 6 + (DSYNC, SYNC))
        present = n
        if self.rnd.random() < 0.03:
            present = self.rnd.randrange(n)
        self.serial += 1
        self.touch(node)
        # The write(2) of a BSD does all of it or nothing, but what was there
        # before may have changed.
        ok = present == n if self.args.bsd else present > 0
        r = self.expect(ok, "write", quote(path), off, n, self.serial, flags,
                        present)
        if r is None:
            if self.args.bsd and off < len(node.data) and not flags & APPEND:
                node.unknown = True
            return
        done, end = int(r[0]), int(r[1])
        if flags & APPEND:
            off = len(node.data) if not node.unknown else end - done
        if end != off + done or \
                done != present and not (self.args.full and done > 0):
            self.fail("wrote %d of %d" % (done, present))
        self.put(node, off, pattern(self.serial, done))

    def op_store(self, weight=8):
        path, node = self.pick_file()
        if node is None or node.unknown or not node.data:
            return
        off = self.rnd.randrange(len(node.data))
        n = min(len(node.data) - off, self.rnd.randrange(1, 100000))
        self.serial += 1
        self.touch(node)
        if self.expect(True, "store", quote(path), off, n, self.serial) \
                is None:
            node.unknown = True     # some of it may be there
        else:
            self.put(node, off, pattern(self.serial, n))

    def op_read(self, weight=10):
        path, node = self.pick_file()
        if node is None:
            return
        off, n = self.range(node)
        r = self.expect(True, "read", quote(path), off, n)
        data = bytes(node.data[off:off + n])
        want = [b"%d" % len(data), b"%08x" % zlib.crc32(data)]
        if r != want and not node.unknown:
            self.fail("expected %s" % want)

    def op_truncate(self, weight=5):
        path, node = self.pick_file()
        if node is None:
            return
        size = self.rnd.choice((0, self.rnd.randrange(MAXSIZE),
                                self.rnd.randrange(len(node.data) + 1)))
        self.touch(node)
        if self.expect(True, "setattr", quote(path), "size", size) is None:
            node.unknown = True
        else:
            if size == 0:
                node.unknown = False
            self.set_size(node, size)

    def fallocate_ok(self, node, mode, off, n):
        size, mask = len(node.data), self.args.bsize - 1
        if mode & (COLLAPSE | INSERT) and (off | n) & mask:
            return False
        if mode & COLLAPSE:
            return off + n < size
        if mode & INSERT:
            return off < size
        return True

    def op_fallocate(self, weight=10):
        path, node = self.pick_file()
        if node is None or node.unknown:
            return
        mode = self.rnd.choice((0, KEEP, PUNCH | KEEP, PUNCH | KEEP, ZERO,
                                ZERO | KEEP, COLLAPSE, INSERT, UNSHARE))
        if self.args.bsd:
            mode = self.rnd.choice((0, PUNCH | KEEP))
        off, n = self.range(node)
        if mode in (COLLAPSE, INSERT) and self.rnd.random() < 0.9:
            mask = self.args.bsize - 1
            off, n = off & ~mask, (n + mask) & ~mask
        if mode == INSERT and len(node.data) > 2 * MAXSIZE:
            return
        ok = self.fallocate_ok(node, mode, off, n)
        self.touch(node)
        if self.expect(ok, "fallocate", quote(path), mode, off, n) is None:
            node.unknown |= ok
            return
        size, end = len(node.data), off + n
        if mode & COLLAPSE:
            del node.data[off:end]
            return
        if mode & INSERT:
            node.data[off:off] = bytes(n)
            return
        if mode & (PUNCH | ZERO) and off < size:
            stop = min(end, size)
            node.data[off:stop] = bytes(stop - off)
        if not mode & KEEP and end > size:
            self.set_size(node, end)

    def clone_ok(self, src, soff, dst, doff, n):
        size, mask = len(src.data), self.args.bsize - 1
        if not self.features["reflink"] or (soff | doff) & mask:
            return False
        if soff > size or soff + n > size:
            return False
        if n & mask and (soff + n != size or doff + n < len(dst.data)):
            return False
        return src is not dst or soff + n <= doff or doff + n <= soff

    def op_clone(self, weight=8):
        a, src = self.pick_file()
        b, dst = self.pick_file()
        if src is None or dst is None or src.unknown or dst.unknown:
            return
        mask = ~(self.args.bsize - 1)
        size = len(src.data)
        soff = self.rnd.randrange(size + 1) & mask
        doff = self.rnd.randrange(MAXSIZE) & mask
        n = self.rnd.choice((0, self.rnd.randrange(1, 300000) & mask,
                             max(size - soff, 0), 1000))
        if self.rnd.random() < 0.3:
            soff = doff = 0
        length = n or size - soff
        ok = self.clone_ok(src, soff, dst, doff, length)
        self.touch(dst)
        if self.expect(ok, "clone", quote(a), soff, quote(b), doff, n) is None:
            dst.unknown |= bool(ok)
        elif length > 0:
            self.put(dst, doff, bytes(src.data[soff:soff + length]))

    def op_seek(self, weight=12):
        path, node = self.pick_file()
        if node is None or node.unknown:
            return
        size = len(node.data)
        pos = self.rnd.randrange(size + 10)
        data = self.rnd.randrange(2)
        error, r = self.ask("seek", quote(path), pos, data)
        if pos >= size or error != 0:
            if error != errno.ENXIO or \
                    pos < size and (not data or any(node.data[pos:])):
                self.fail("there is something from %d on" % pos)
            return
        found = int(r[0])
        if found < pos or found > size:
            self.fail("not between %d and %d" % (pos, size))
        if data and any(node.data[pos:found]):
            self.fail("data before that")
        if not data and found < size and node.data[found]:
            self.fail("this is no hole")

    def op_close(self, weight=6):
        path, node = self.pick_file()
        if node is not None:
            self.expect(True, "close", quote(path))

    # Attributes

    def op_setattr(self):
        path, node = self.pick_file("fdcbps")
        if node is None:
            return
        what = self.rnd.choice(("mode", "uid", "gid", "mtime", "atime"))
        value = self.rnd.randrange(0o1000) if what == "mode" else \
            self.rnd.randrange(1 << 31)
        self.touch(node)
        if self.expect(True, "setattr", quote(path), what, value) is None:
            return
        if what == "mtime":
            node.mtime = "%d.000000000" % value
        elif what != "atime":
            setattr(node, what, value)
        # The chown(2) of NetBSD takes this bit away, from root as well.
        if self.args.bsd and what == "uid":
            node.mode &= ~stat.S_ISUID

    def op_setxattr(self, weight=8):
        path, node = self.pick_file("fdcbpsl")
        if node is None:
            return
        name = self.rnd.choice(("user.", "trusted.", "security.")) + \
            "a%d" % self.rnd.randrange(12)
        flags = self.rnd.choice((0, 0, 0, 1, 2))
        value = self.rnd.randbytes(self.rnd.choice((0, 3, 60, 300, 3000,
                                                    20000, 65536)))
        ok = not (flags == 1 and name in node.xattrs or
                  flags == 2 and name not in node.xattrs)
        if name.startswith("user.") and node.kind not in "fd":
            ok = False
        mtime = node.mtime
        self.touch(node)
        node.mtime = mtime
        r = self.expect(ok, "setxattr", quote(path), name, flags,
                        "".join("%%%02x" % c for c in value) or "%")
        if r is not None:
            node.xattrs[name] = value or b"%"

    def op_rmxattr(self, weight=3):
        path, node = self.pick_file("fdcbpsl")
        if node is None or not node.xattrs:
            return
        name = self.rnd.choice(list(node.xattrs))
        self.touch(node)
        if self.expect(True, "rmxattr", quote(path), name) is not None:
            del node.xattrs[name]

    def op_stat(self):
        path, node = self.pick_file("fdcbpsl")
        if node is None:
            return
        r = self.expect(True, "stat", quote(path))
        got = [int(r[0], 8) & 0o7777] + [int(x) for x in r[1:4]]
        if got != [node.mode, node.nlink, node.uid, node.gid]:
            self.fail("expected %o %d %d %d" % (node.mode, node.nlink,
                                                node.uid, node.gid))
        if node.kind == "f" and not node.unknown and \
                int(r[4]) != len(node.data):
            self.fail("expected size %d" % len(node.data))

    def op_readdir(self, weight=2):
        path = self.pick_dir()
        r = self.expect(True, "readdir", quote(path))
        if int(r[0]) != len(self.dirs[path].names) + 2:
            self.fail("expected %d names" % (len(self.dirs[path].names) + 2))

    # Durability

    def record(self, path, node):
        self.durable[path] = (node, node.lines(path, brief=True))

    def op_fsync(self, weight=5):
        path, node = self.pick_file("f")
        if node is None or path[0] == "@":
            return
        if self.expect(True, "fsync", quote(path),
                       self.rnd.randrange(2)) is None:
            return
        # A directory on the way may have been renamed since.
        if self.settled and not node.unknown:
            self.record(path, node)

    settled = True      # no directory renamed since the last sync

    def op_sync(self, weight=1):
        self.expect(True, "sync")

        def walk(path, node):
            # sync(2) of a BSD does not wait for data.
            if not node.unknown and not (self.args.bsd and node.kind == "f"):
                self.record(path, node)
            for n, c in node.names.items():
                walk(path + "/" + n, c)
        walk(self.top, self.root)
        self.settled = True

    def op_forget(self, weight=1):
        self.expect(True, "forget")

    # All of it

    def run(self):
        self.expect(True, "mknod", self.top, stat.S_IFDIR | 0o755, 0, 0)
        for i in self.turns():
            self.rnd.choice(self.ops)()
        for slot in self.held:
            self.expect(True, "drop", slot)


class Chaos(Thread):
    """Everybody everywhere; what comes of it nobody can say."""

    def expect(self, ok, *args):
        if self.rnd.random() < 0.02:
            self.names()
        error, result = self.ask(*args)
        return None

    def names(self):
        self.root.names = {str(i): Node(self.rnd.choice("ffffd"), 0)
                           for i in range(12)}
        self.dirs = {self.top: self.root}
        for i in range(12):
            if self.root.names[str(i)].kind == "d":
                self.dirs[self.top + "/%d" % i] = d = Node("d", 0)
                d.names = {str(j): Node("f", 0) for j in range(12)}
        for d in self.dirs.values():
            for n in d.names.values():
                n.data = bytearray(1 << 18)

    def fail(self, what):
        pass

    def run(self):
        self.top = "/" + self.args.dir
        self.names()
        self.ask("mknod", self.top, stat.S_IFDIR | 0o755, 0, 0)
        for i in self.turns():
            try:
                self.rnd.choice(self.ops)()
            except (TypeError, IndexError, KeyError):
                pass    # there was no answer to look at


def fill(sh, left):
    """Leave only so many bytes, by files that take space and do nothing."""
    for i in range(6):
        error, r = sh.ask(0, "statfs")
        free = int(r[1]) * fill.bsize
        n = (free - left) // 2 if i < 5 else free - left
        if n <= 0:
            return
        sh.ask(0, "mknod", "/fill%d" % i, stat.S_IFREG | 0o600, 0, 0)
        sh.ask(0, "fallocate", "/fill%d" % i, KEEP, 0, n)


def expected(threads):
    """All files that should be there, by path."""
    out = {}

    def walk(path, node):
        out[esc(path)] = node.lines(path)
        for n, c in node.names.items():
            walk(path + "/" + n, c)
    for t in threads:
        walk(t.top, t.root)
    return out


def check(name, f):
    with open(name, "rb") as m:
        kind, want = pickle.load(m)
    files, attrs = {}, {}
    for line in f:
        w = line.rstrip("\n").split(" ")
        if w[0] == "x":
            attrs.setdefault(w[4], {})[w[3]] = (w[1], w[2])
            continue
        #  0 type 1 mode 2 uid 3 gid 4 nlink 5 ino 6 size 7 blocks 8 mtime
        #  9 rdev 10 crc 11 path 12 -> 13 target
        files[w[11]] = (w[0], w[1], w[2], w[3], w[4], w[6], w[8], w[9], w[10],
                        w[13] if w[0] == "l" else "")
    bad = 0
    for path, (main, xattrs) in want.items():
        got = files.get(path)
        if got is None:
            what = "it is not there"
        elif any(a is not None and a != b for a, b in zip(main, got)):
            what = "it is %s" % (got,)
        elif xattrs != attrs.get(path, {}):
            what = "attributes are %s and not %s" % (attrs.get(path), xattrs)
        else:
            continue
        print("%s: should be %s, but %s" % (path[-60:], main, what))
        bad += 1
    tops = {"/" + p.split("/")[1] for p in want}
    if kind == "all":
        for path in files:
            if "/" + path.split("/")[1] in tops and path not in want:
                print("%s: should not be there" % path)
                bad += 1
    print("%d files checked, %d bad" % (len(want), bad))
    return 1 if bad else 0


def geometry(image):
    """Block size and features, from the super block."""
    with open(image, "rb") as f:
        sb = f.read(512)
    fill.bsize = int.from_bytes(sb[4:8], "big")
    v5 = int.from_bytes(sb[100:102], "big") & 15 == 5
    ro_compat = int.from_bytes(sb[212:216], "big") if v5 else 0
    return fill.bsize, {"reflink": bool(ro_compat & 4)}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--ops", type=int, default=1000)
    p.add_argument("--seconds", type=float, default=float("inf"))
    p.add_argument("--threads", type=int, default=4)
    p.add_argument("--dir", default="t")
    p.add_argument("--crash", type=int, default=0)
    p.add_argument("--full", type=int, default=0)
    p.add_argument("--chaos", action="store_true")
    p.add_argument("--save")
    p.add_argument("--bsd", action="store_true")
    p.add_argument("--check")
    p.add_argument("--arg", action="append", default=[])
    p.add_argument("names", nargs="*")
    args = p.parse_args()
    if args.check:
        sys.exit(check(args.check, sys.stdin))

    xfsrw, image = args.names
    args.bsize, args.features = geometry(image)
    argv = [xfsrw] + args.arg
    if args.crash:
        argv += ["-C", "%d,%d" % (args.crash, args.seed)]
    sh = Shell(argv + [image, "shell"], args.crash)
    errors = []
    threads = [(Chaos if args.chaos else Thread)(sh, i, args)
               for i in range(args.threads)]

    def run(t):
        try:
            t.run()
        except Stopped:
            pass
        except Failed as e:
            errors.append(str(e))
        except Exception as e:
            errors.append("thread %d: %r\n\t%s" % (t.n, e,
                                                   "\n\t".join(t.log)))

    try:
        if args.full:
            fill(sh, args.full << 20)
        runners = [threading.Thread(target=run, args=(t,)) for t in threads]
        for r in runners:
            r.start()
        for r in runners:
            r.join()
        sh.ask(0, "forget")
        print("pager:", b" ".join(sh.ask(0, "pager")[1]).decode())
    except Stopped:
        pass
    if args.seconds != float("inf"):
        print("operations:", sum(t.done for t in threads))
    status = sh.close()
    for e in errors:
        print("FAILED:", e)
    if status != 0:
        print("FAILED: status", status)
    if args.full:
        print("no space:", sum(t.nospace for t in threads))
    if args.save and not args.chaos:
        with open(args.save, "wb") as f:
            if args.crash:
                want = {esc(p): l for t in threads
                        for p, (n, l) in t.durable.items()}
                pickle.dump(("durable", want), f)
            else:
                pickle.dump(("all", expected(threads)), f)
    sys.exit(1 if errors or status != 0 else 0)


main()
