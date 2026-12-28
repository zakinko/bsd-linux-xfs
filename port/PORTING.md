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
complete example, `os/user/vnode.c` and `os/user/cache.c` are one of a system
with files and a page cache.

## Writing

Space first, blocks later: XFS reserves space when a program writes, and
chooses blocks when the data is written back. The system keeps the data in
between. What that asks of it:

- Nothing becomes dirty without a reservation. Writes come through
  `xport_write()`. A page that is mapped is kept read-only until
  `xport_write_fault()` has been called for it, and again after each time it was
  written back, because its blocks may be shared by then.
- `xport_writeback()` starts transactions, which wait for space in the log and
  for memory. A thread that frees memory for others must not call it or wait
  for one that does. It has `xport_writeback_nowait()`, which writes data that
  goes over its own old blocks and refuses the rest, and it wakes a thread of
  the system's for what was refused.
- A piece is done when `done` is called, not when the device says so: blocks
  that were never written before, or that replace shared ones, are put into the
  file by a transaction after that.
- `EAGAIN` from there means that the data is still dirty. Any other error is
  final, and is to be reported by the next `os_vn_sync()`.
- `os_vn_next_dirty()` has to find all that is dirty or being written. XFS
  gives back the space where it finds nothing.

`port/os_vfs.h` has a table of the locks that are held in each call, and
`port/xport.h` says at each function whether it sleeps and on what.

## Rules

Checked by `ci/check-port.sh`:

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
