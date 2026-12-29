# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# A disk for QEMU which knows what is safe from a loss of power: a server for
# the NBD protocol of https://github.com/NetworkBlockDevice/nbd, with a file
# behind it.  What is written stays in memory until the guest has the cache
# emptied.  When the power fails, any part of that reaches the file.

import os
import random
import socket
import struct
import threading

MAGIC, OPT_MAGIC, REPLY_MAGIC = 0x4e42444d41474943, 0x49484156454F5054, \
    0x3e889045565a9
OPT_EXPORT_NAME, OPT_ABORT, OPT_LIST, OPT_INFO, OPT_GO = 1, 2, 3, 6, 7
REP_ACK, REP_INFO, REP_ERR_UNSUP = 1, 3, 0x80000001
READ, WRITE, DISC, FLUSH, TRIM = 0, 1, 2, 3, 4
CMD_FUA = 1
# has flags, flush, FUA, trim
FLAGS = 1 | 4 | 8 | 32
SECTOR = 512
EIO, EINVAL = 5, 22


class Disk:
    def __init__(self, path, name, crash=0, seed=0, bad=0):
        self.f = open(path, "r+b", buffering=0)
        self.size = os.fstat(self.f.fileno()).st_size
        self.rnd = random.Random(seed)
        self.crash = crash      # after how many writes the power fails
        self.failed = threading.Event()
        self.cache = {}         # sector: data that may be lost
        self.old = []           # writes since the last flush, in order
        self.writes = self.flushes = 0
        self.bad = bad          # after how many writes all is EIO
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.bind(name)
        self.sock.listen(1)
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    # The disk

    def read(self, off, n):
        data = bytearray(os.pread(self.f.fileno(), n, off))
        if self.cache:
            for i in range(n // SECTOR):
                s = self.cache.get(off // SECTOR + i)
                if s is not None:
                    data[i * SECTOR:(i + 1) * SECTOR] = s
        return data

    def write(self, off, data):
        self.writes += 1
        self.old.append((off, data))
        for i in range(0, len(data), SECTOR):
            self.cache[(off + i) // SECTOR] = data[i:i + SECTOR]

    def flush(self):
        self.flushes += 1
        for off, data in self.old:
            os.pwrite(self.f.fileno(), data, off)
        self.old, self.cache = [], {}

    def lose(self):
        """A write that was not flushed is there, or not, or a part of it."""
        lost = 0
        for off, data in self.old:
            what = self.rnd.randrange(3)
            if what == 2:
                n = self.rnd.randrange(len(data) // SECTOR + 1) * SECTOR
                data = data[:n]
            if what > 0:
                os.pwrite(self.f.fileno(), data, off)
            lost += what != 1
        print("power failure after %d writes and %d flushes: %d of %d lost" %
              (self.writes, self.flushes, lost, len(self.old)))
        self.old, self.cache = [], {}

    # The protocol

    def take(self, n):
        data = bytearray()
        while len(data) < n:
            part = self.conn.recv(min(n - len(data), 1 << 20))
            if not part:
                raise EOFError
            data += part
        return bytes(data)

    def option_reply(self, opt, kind, data=b""):
        self.conn.sendall(struct.pack(">QIII", REPLY_MAGIC, opt, kind,
                                      len(data)) + data)

    def negotiate(self):
        """True if the guest is to have the disk."""
        self.conn.sendall(struct.pack(">QQH", MAGIC, OPT_MAGIC, 3))
        nozeroes = struct.unpack(">I", self.take(4))[0] & 2
        while True:
            _, opt, n = struct.unpack(">QII", self.take(16))
            self.take(n)
            if opt == OPT_EXPORT_NAME:
                self.conn.sendall(struct.pack(">QH", self.size, FLAGS) +
                                  (b"" if nozeroes else bytes(124)))
                return True
            if opt in (OPT_GO, OPT_INFO):
                self.option_reply(opt, REP_INFO, struct.pack(
                    ">HQH", 0, self.size, FLAGS))
                self.option_reply(opt, REP_ACK)
                if opt == OPT_GO:
                    return True
            elif opt == OPT_ABORT:
                self.option_reply(opt, REP_ACK)
                return False
            else:
                self.option_reply(opt, REP_ERR_UNSUP)

    def answer(self, handle, error, data=b""):
        self.conn.sendall(struct.pack(">IIQ", 0x67446698, error, handle) +
                          data)

    def request(self):
        """One of them; False when there are no more."""
        _, flags, kind, handle, off, n = struct.unpack(">IHHQQI",
                                                       self.take(28))
        data = self.take(n) if kind == WRITE else b""
        if kind == DISC:
            return False
        if self.bad and self.writes >= self.bad:
            self.answer(handle, EIO)
            return True
        if kind == READ:
            data = self.read(off, n)
        elif kind == WRITE:
            if self.crash and self.writes >= self.crash:
                self.failed.set()
                return False
            self.write(off, data)
            if flags & CMD_FUA:
                self.flush()
            data = b""
        elif kind == FLUSH:
            self.flush()
        elif kind != TRIM:
            self.answer(handle, EINVAL)
            return True
        self.answer(handle, 0, data)
        return True

    def serve(self):
        while not self.failed.is_set():
            self.conn, _ = self.sock.accept()
            try:
                if self.negotiate():
                    while self.request():
                        pass
            except (EOFError, ConnectionError):
                pass
            if not self.failed.is_set():
                self.conn.close()

    def close(self):
        """QEMU is gone.  Without a power failure the disk keeps it all."""
        if self.crash:
            self.lose()
        else:
            self.flush()
        self.f.close()
