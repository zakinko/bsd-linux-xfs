# bsd-linux-xfs

A port of the Linux XFS file system to other operating systems, NetBSD first.

**This is under development. Do not point it at data you care about.**

What works are userland programs that read and change an image through the
real XFS code:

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

## Licence

XFS is GPL version 2, and so is this repository as a whole. Each file carries
its own SPDX line. See COPYING.
