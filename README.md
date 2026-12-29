# bsd-linux-xfs

A port of the Linux XFS file system to other operating systems, NetBSD first.

**This is a test version. Do not point it at data you care about, and do not
load it into a machine that you need: an error in it can take the whole system
down.**

There is a kernel module for NetBSD, see below, and there are userland programs
that read and change an image through the real XFS code:

    make
    obj/xfsread image ls-R
    obj/xfsread image cat path/to/file
    obj/xfsread image sum
    obj/xfsrw image recover         # replay the log
    obj/xfsrw image shell           # make, write, rename, ...; see shell.c

Most of the code is taken from Linux unchanged. Only the part that depends on
the operating system is written here, the way XFS itself was divided when it
came from IRIX to Linux.

    xfs/          fs/xfs from Linux, see xfs/UPSTREAM
    port/         what XFS asks of the operating system, and the pieces that
                  can be written once for all of them
    os/user/      userland, for tests; holds xfsread and xfsrw
    os/netbsd/    NetBSD

port/PORTING.md says how the parts fit together and port/FILES.md which files
of XFS are used.

To port it to another system, add a directory under os/. Nothing under xfs/ or
port/ may test for a particular system or include its headers; CI checks this.

The V4 on-disk format is not supported. Linux has it disabled by default and
plans to remove it.

## NetBSD

This is for NetBSD 11 and newer. It has been tested on amd64 only.

### Build

Do this as root, with the "comp" set installed, in this directory. The kernel
sources have to be those of the release that is running:

    ftp https://cdn.NetBSD.org/pub/NetBSD/NetBSD-$(uname -r)/source/sets/syssrc.tgz
    tar -xzpf syssrc.tgz -C /
    (cd os/netbsd/module && make XPORT_SELFTEST=no)
    (cd os/netbsd/mount_xfs && make && make install)

If the sources are not in /usr/src, add `NETBSDSRCDIR=` and the directory to
the first make. Add `NB_DDB=no` for a kernel without `options DDB`, and
`NB_DEBUG=yes` for one with `DIAGNOSTIC`, `DEBUG` and `LOCKDEBUG`.

### Make a file system

There is no mkfs.xfs here. Use the one of Linux, on a disk or, as in this
example, on a file:

    truncate -s 1G xfs.img
    mkfs.xfs xfs.img

### Mount

    modload ./os/netbsd/module/xfs.kmod
    vndconfig vnd0 xfs.img
    mount_xfs /dev/vnd0d /mnt

For a disk, leave out vndconfig and name its partition, such as /dev/sd0e.
`-o ro` mounts read-only, but still replays a log that is dirty;
`-o ro,norecovery` does not. Options that mount(8) does not know go to XFS.

### Unmount

    umount /mnt
    vndconfig -u vnd0
    modunload xfs

### What it cannot do

* Quotas.
* Mount a snapshot made by fssconfig(8). Copy /dev/rfss0 to a file and mount
  that, with `-o nouuid` if the original is mounted. While there is a snapshot,
  a system that runs out of memory may hang.
* The flags uchg, uappnd, opaque and arch of chflags(1), for which XFS has no
  place. nodump, schg and sappnd work.
* Write to a file system with blocks of more than 64 KB.
* What Linux offers by ioctl(2): growing the file system, sharing blocks
  between files, defragmentation, online repair. Files that already share
  blocks can be read and written.
* Repair. Check the file system with xfs_repair on Linux.

os/netbsd/NOTES.md says how it works and how it is tested.

## Licence

XFS is GPL version 2, and so is this repository as a whole. Each file carries
its own SPDX line. See COPYING.
