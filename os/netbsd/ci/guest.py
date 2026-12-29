#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Stand in for xfsrw and xfsread in the scripts of os/user/tests, but have a
# NetBSD kernel do it.
#
# usage: guest.py [options] image shell | recover | sum
#	 guest.py image script [argument ...]
#
#	shell		as "xfsrw image shell": what comes from the standard
#			input goes to xfssh in the guest
#	recover		mount and unmount it
#	sum		as "xfsread image sum"
#	script		a program in /extra of the guest, which gets the disk
#			and the arguments
#	-p		leave little more memory than that for data
#	-C		have the power fail after so many writes
#	-E writes	have every request fail after so many
#
# The environment has KERNEL and ROOT, an image made by make_root with
# guest-write-rc.  The console goes to the file CONSOLE, if it is set.  With
# LIMIT the guest may take so many seconds, and with VIOIF it gets a second
# network interface, a vioif(4).

import getopt
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nbd  # noqa: E402

LIMIT = int(os.environ.get("LIMIT", "900"))     # seconds
BASE_MB = 24            # what the kernel is left with besides
BAD = re.compile(r"^T FAIL|panic|lock error|assertion|kernel stack|"
                 r"fatal .*trap|Stopped in pid|db\{|root device|"
                 r"XFS.*(Assertion|BUG|WARNING|orruption)|uvm_fault")
DEAD = re.compile(r"panic:|fatal .*trap|Stopped in pid|db\{|root device")


class Guest:
    def __init__(self, image, job, crash=0, seed=0, pages=None, bad=0):
        self.dir = tempfile.mkdtemp(prefix="guest")
        self.disk = nbd.Disk(image, self.dir + "/disk", crash, seed, bad)
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.console = os.environ.get("CONSOLE", self.dir + "/console")
        self.job(job, pages)
        self.p = subprocess.Popen(self.command(), stdout=sys.stderr)
        self.killed = False
        self.watcher = threading.Thread(target=self.watch, daemon=True)
        self.watcher.start()

    def job(self, job, pages):
        """What guest-write-rc reads from the second disk."""
        port = self.listener.getsockname()[1]
        text = "port=%d job='%s'\n" % (port, job)
        if pages is not None:
            text += "leave=%d\n" % (BASE_MB + pages * 4 // 1024)
        with open(self.dir + "/job", "wb") as f:
            f.write(text.encode().ljust(4096, b"\n"))

    def command(self):
        opts = ["qemu-system-x86_64", "-M", "q35", "-smp", "4",
                "-m", "1024", "-display", "none", "-no-reboot",
                "-monitor", "unix:%s/mon,server=on,wait=off" % self.dir,
                "-chardev", "socket,id=con,path=%s/con,server=on,wait=off,"
                "logfile=%s" % (self.dir, self.console),
                "-serial", "chardev:con",
                "-kernel", os.environ["KERNEL"],
                "-append", "console=com root=ld0d rw",
                # vioif(4) stops for good when it cannot get an mbuf for any
                # of its receive buffers.  wm(4) keeps those it has.
                "-nic", "user,model=e1000"]
        if os.environ.get("VIOIF"):
            opts += ["-nic", "user,model=virtio,net=10.0.3.0/24"]
        if os.access("/dev/kvm", os.W_OK):
            opts += ["-enable-kvm", "-cpu", "host"]
        disks = [("root", os.environ["ROOT"], "snapshot=on"),
                 ("job", self.dir + "/job", "readonly=on"),
                 ("xfs", "nbd+unix:///?socket=" + self.dir + "/disk",
                  "cache=none")]
        for slot, (name, where, more) in enumerate(disks, 8):
            opts += ["-drive", "if=none,id=%s,format=raw,file=%s,%s" %
                     (name, where, more), "-device",
                     "virtio-blk-pci,drive=%s,addr=%d%s" %
                     (name, slot, ",discard=off" if name == "xfs" else "")]
        return opts

    def watch(self):
        """Kill the guest when its time has come."""
        for i in range(LIMIT * 5):
            if self.disk.failed.wait(0.2) or DEAD.search(self.log()):
                break
        else:
            print("the guest took too long", file=sys.stderr)
            self.look()
        if not self.disk.failed.is_set():
            self.disk.failed.wait(3)    # for the rest of what it says
        self.killed = True
        self.p.kill()

    def look(self):
        """What all threads of a guest that hangs wait for."""
        def talk(name):
            s = socket.socket(socket.AF_UNIX)
            s.connect(self.dir + "/" + name)
            threading.Thread(target=drain, args=(s,), daemon=True).start()
            return s

        def drain(s):
            """QEMU would wait for somebody to read it."""
            try:
                while s.recv(1 << 16):
                    pass
            except OSError:
                pass

        with talk("con") as con, talk("mon") as mon:
            mon.sendall(b"chardev-send-break con\n")
            time.sleep(2)
            con.sendall(b"ps/l\r")
            time.sleep(5)
            table = self.log().rsplit("ps/l", 1)[-1]
            for lwp in re.findall(r" (f{4}[0-9a-f]{12}) ", table):
                con.sendall(b"bt/a 0x%s\r" % lwp.encode())
                time.sleep(0.2)
            time.sleep(2)
        shutil.copy(self.console, "console-hang.log")

    def log(self):
        try:
            with open(self.console, errors="replace") as f:
                return f.read().replace("\r", "")
        except FileNotFoundError:
            return ""

    def connect(self):
        """The connection of the program in the guest, or None."""
        self.listener.settimeout(1)
        while self.p.poll() is None:
            try:
                conn = self.listener.accept()[0]
                conn.settimeout(None)
                conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                return conn
            except TimeoutError:
                pass
        return None

    def finish(self):
        """Wait for the end, and say whether all went well."""
        self.p.wait()
        failed = self.disk.failed.is_set()
        self.disk.close()
        log = self.log()
        start = log.find("\nT ")
        lines = log[start + 1:].splitlines() if start >= 0 else []
        # A disk that fails is something to complain about.
        what = re.compile("^T FAIL") if self.disk.bad else BAD
        bad = [x for x in lines if what.search(x) or DEAD.search(x)]
        ok = not bad and (failed or "T end" in lines)
        if not ok:
            tail = lines[-150:] or log.splitlines()[-60:]
            print("\n".join(tail), file=sys.stderr)
            print("FAILED in the guest:", "\n".join(bad[:10]) or
                  "it did not come to its end", file=sys.stderr)
        for x in lines:
            if "Starting recovery" in x:
                print(x, file=sys.stderr)
        with open("daemon.log", "a") as f:
            f.writelines(x + "\n" for x in lines if "T page daemon" in x)
        shutil.rmtree(self.dir)
        return ok, lines


def feed(conn):
    """Give the guest what comes from the standard input."""
    try:
        while True:
            data = os.read(0, 1 << 16)
            if not data:
                break
            conn.sendall(data)
        conn.shutdown(socket.SHUT_WR)
    except OSError:
        pass


def relay(guest, talk):
    conn = guest.connect()
    if conn is None:
        return
    if talk:
        threading.Thread(target=feed, args=(conn,), daemon=True).start()
    try:
        while True:
            data = conn.recv(1 << 16)
            if not data:
                break
            sys.stdout.buffer.write(data)
            sys.stdout.buffer.flush()
    except OSError:
        pass


def main():
    opts, args = getopt.getopt(sys.argv[1:], "p:C:E:")
    opts = dict(opts)
    if len(args) < 2:
        sys.exit("usage: guest.py [options] image what")
    crash, seed = map(int, opts.get("-C", "0,0").split(","))
    # The power failure is reported there; the answers have the other.
    out, sys.stdout = sys.stdout, sys.stderr
    guest = Guest(args[0], " ".join(args[1:]), crash, seed,
                  int(opts["-p"]) if "-p" in opts else None,
                  int(opts.get("-E", "0")))
    sys.stdout = out
    if args[1] in ("shell", "sum"):
        relay(guest, args[1] == "shell")
        sys.stdout.flush()
        os.close(1)
    sys.stdout = sys.stderr
    ok, lines = guest.finish()
    if args[1] not in ("shell", "sum"):
        print("\n".join(x for x in lines if x.startswith("T ")))
    os._exit(0 if ok else 1)


main()
