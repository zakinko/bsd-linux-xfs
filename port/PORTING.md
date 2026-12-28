# How the port is put together

The code in `xfs/` includes `<linux/...>` and `<asm/...>` headers. The ones it
finds are in `port/linux/` and `port/asm/`. They declare the Linux functions
XFS calls, with the meaning XFS relies on, on top of `port/os.h` and
`port/os_block.h`. So an operating system does not have to look like Linux;
it has to supply what those two files list, and the glue to its own VFS and
page cache.

An operating system supplies what is in `os.h`, `os_block.h` and `os_vfs.h`,
and calls XFS through `xport.h` only. `FILES.md` lists which files of XFS are
compiled and why the others are not. `os/user/xfsread.c` is the smallest
complete example.

Rules, checked by `ci/check-port.sh`:

- Nothing in `xfs/` or `port/` tests for an operating system or includes one of
  its headers. If the two systems differ, the difference goes into `os.h` as a
  function with a stated meaning.
- What can be written with a lock and memory is written once, in `port/`.
- A change to a file from Linux is as small as it can be, and is made in a
  commit of its own that says why the port cannot do without it.

Names. A function in `port/` has the name Linux gives it, but the symbol the
linker sees starts with `xport_`, by way of a macro, so that it cannot collide
with the kernel XFS is linked into or with another Linux compatibility layer.

Style. New files follow the BSD kernel style (NetBSD's `share/misc/style`):
tabs, declarations first, the return type on a line of its own. Functions are
short, and each does one thing.

The code in `port/` and `os/` is written from what XFS needs and from the
documentation. Do not copy from the Linux sources into it: those files carry a
BSD licence.
