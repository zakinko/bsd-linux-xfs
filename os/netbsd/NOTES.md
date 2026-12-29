# Putting XFS under NetBSD's vnode and page cache layers

Notes of 2026-12-29, for the netbsd-11 branch (11.1) and -current.  Functions
are named with their file under `sys/`.  Names starting with `xport_` and
`os_vn_` are those of `port/xport.h` and `port/os_vfs.h`.

| | |
|---|---|
| `nb_vfsops.c` | mount, unmount, sync, loading a vnode |
| `nb_vnops.c`, `nb_names.c`, `nb_rename.c`, `nb_acl.c` | vnode operations |
| `nb_pageio.c` | page faults, writing back, the thread that writes |
| `nb_pages.c` | `os_vn_*`: what XFS wants done with cached data |
| `nb_inode.c` | the side of `port/`, behind the plain types of `nb_xfs.h` |

The headers of the kernel and those of `port/linux` define many of the same
names, so no file includes both.

## 1. What os_*.c rests on

* `biodone()` (`kern/vfs_bio.c`) runs `b_iodone` in the soft interrupt
  SOFTINT_BIO when it is called from a hard interrupt, and otherwise directly
  in the thread of the driver, `vnd` for one.  A completion function may
  therefore run in either and must not sleep in both.
* No lock is a `kmutex_t`.  Linux frees memory with locks in it and
  initializes them again, and LOCKDEBUG panics at that.  Spin locks are a word
  and count in `ci_mtx_count` like those of `kern/kern_mutex.c`.  They block
  IPL_VM, as kmem and pools do.  (A `kmutex_t` below IPL_VM would be adaptive
  and might sleep, which XFS does not expect inside an RCU reader.)
* RCU: a reader disables preemption, and `xc_barrier(0)` waits until every CPU
  has run a thread of the lowest priority, which it cannot do inside a reader.
* No list of functions is called when memory runs short.  ZFS
  (`external/cddl/osnet/dist/uts/common/fs/zfs/arc.c`, `arc_reclaim_thread`)
  looks at `uvm_availmem()` once a second, and we do the same.  In addition
  `uvmpd_pool_drain_thread()` (`uvm/uvm_pdaemon.c`) drains one pool a round,
  whose hook wakes our thread.
* `kmem_alloc()` does not align a power of two to its size, which XFS wants
  for its buffers; we have pool caches of our own for that.
* `dk_discard()` (`dev/dksubr.c`) puts a block number in units of the sector
  into `b_blkno`, where `dk_translate()` expects DEV_BSIZE and divides once
  more.  On a disk with 4 KB sectors a discard hits an eighth of the offset:
  `ci/guest-rc` asks for 9 MB from 8 MB on, and loses 1 MB to 10 MB, on 11.1
  and on -current.  `os_block.c` refuses discards on such disks.
* A kernel thread has 12 KB of stack on amd64 (`arch/amd64/include/param.h`;
  Linux has 16 KB).  Below it is a page that is not mapped, so running out of
  it is a page fault and not silent.  KSTACK_CHECK_MAGIC writes to that page;
  a kernel with that option does not boot.
* `ld_virtio_vq_done1()` (`dev/pci/ld_virtio.c`) calls `kmem_free()` for a
  finished discard in the hard interrupt.  With DIAGNOSTIC the kernel panics
  in `kern/subr_kmem.c`.  The tests turn discard off for virtio disks.

## 2. Vnode and inode

`vcache_get()` (`kern/vfs_vnode.c`) finds a vnode by key, waits while one
with that key is being loaded or reclaimed, and otherwise calls
`VFS_LOADVNODE()`.  That is also what Linux's inode cache does for XFS, but
XFS has its own cache underneath and uses many inodes that have no vnode.

* Key: the inode number, 8 bytes.
* `v_data`: `struct nb_node`, which starts with `struct genfs_node`, since
  `VTOG()` casts `v_data`.  It has the pointer to the inode and the last write
  error.  It lives from `VFS_LOADVNODE()` to `VOP_RECLAIM()`.  It cannot be a
  part of the XFS inode, which may be recycled for another file or outlive the
  vnode.
* Loading: get the inode with `xport_iget()`, which may find one that waits
  for reclaim and revive it, then `xport_inode_attach()`.
* Lookup, create: XFS returns a referenced inode; `vcache_get()` with its
  number; drop the reference.  The vnode has its own.  `VFS_NEWVNODE()` is
  not needed, and gives nothing here: XFS has to choose the number first.
* Reclaim: `vcache_reclaim()` calls `vinvalbuf(V_SAVE)`, `cache_purge()` and
  `VOP_INACTIVE()`, then `VOP_RECLAIM()`, which does
  `xport_inode_detach()` and drops the reference.  This only queues the inode
  for inactivation; there is no transaction in it.
* `VOP_INACTIVE()` sets `*a_recycle` when the link count is 0 or
  `xport_inode_dontcache()` says so.

Rules that follow:

1. Inactivation, log commit and recovery never call `vcache_get()`.  They
   could wait for the reclaim of a vnode which waits for them.  A comment in
   `zfs_netbsd_fsync()` (`zfs_vnops.c`) tells of that deadlock.
2. The page daemon takes no vnode at all, and the thread that writes for it
   uses `vcache_tryvget()` and `vrele_async()`.
3. The number may be in use again with another generation.  `VFS_FHTOVP()`
   compares the generation after it has the vnode.
4. `xport_inode_detach()` waits for the users of `os_vn_*`.  None of those may
   hold the last reference to that vnode, or wait for its reclaim.

## 3. Page cache

Space for data is reserved when it is written to memory, so that a process
hears of ENOSPC while it can still do something about it.  `nb_pages.h` says
what the state of a page means: a dirty page that is not PG_RDONLY has space
for all of its blocks, and processes may write to it without asking.  Every
other page is mapped read-only.

### Reading and faults

`genfs_getpages()` (`miscfs/genfs/genfs_io.c`) reads.  `VOP_BMAP()` reports
delayed and unwritten extents as holes: a page that has been written is in the
cache until it is on disk, so nobody reads zeros instead of data.
`invalidate_lock` is held around it, or the blocks could be given to another
file between the mapping and the I/O.

A write fault does not go to genfs.  `xport_write_fault()` reserves the space
with `invalidate_lock` held, then the page is marked dirty and writable.
uvm_fault() wants the page busy, and XFS must not wait for busy pages, so it is
let go of and taken again; if it was written back in between, all is done once
more.  This covers shared extents (reflink) too: their pages are read-only when
clean like all others, so the first write asks.

With PGO_LOCKED uvm_fault() would take clean pages to write to, so that is
refused for writing.

### write(2)

`xport_write()` reserves the space and calls `os_vn_write()`.  This copies the
data of the program to a buffer first, as the memory it comes from may be the
very pages it goes to, then takes the pages, reading what is not overwritten,
and copies.  `ubc_uiomove()` cannot be used: it holds pages busy while it
faults on the program's memory, and wants pages that are writable for
processes.  Every MB the data before it begins to be written back.

### Write back

`genfs_do_putpages()` collects neighbouring dirty pages and calls
`nb_gop_write()`, which hands them to `xport_writeback()`.  Before that it marks
them read-only and clean, because the reservation is used up.  When XFS is done
with all of the blocks, and with the transaction that follows if there is one,
`nb_wb_done()` lets go of the pages and then lowers `v_numoutput`, in the order
of `uvm_aio_aiodone()`.  The other way round `genfs_putpages()`, which waits for
`v_numoutput`, tells `vcache_reclaim()` that the vnode has no more pages before
they are freed.  Once they are, somebody else may reclaim the vnode, so
`nb_vop_reclaim()` waits for `v_numoutput` as well.

`uvm_aio_aiodone_pages()` (`uvm/uvm_pager.c`) makes a page dirty again for
ENOMEM only, and nobody keeps other errors.  Ours stay in the node for the next
`os_vn_sync()` or fsync.  sync(2) says that there are some, and leaves them.

With PGO_SYNCIO `genfs_do_putpages()` passes over pages that are busy, though
they may be dirty and busy only because somebody reads them; without it, it
waits for each.  An fsync that misses data is not what we want, so
`nb_putpages_sync()` leaves the flag out, and waits for the writes itself.

### The page daemon

`uvmpd_scan_queue()` puts one page at a time with PGO_CLEANIT|PGO_FREE.  If
it allocated space it would start a transaction, which waits for log space,
which may wait for memory: the page daemon would wait for itself.  It calls
`xport_writeback_nowait()`, which overwrites blocks that are there and have been
written, and refuses all else.  What it refuses stays dirty, as in LFS
(`ufs/lfs/lfs_pages.c`), and the file goes to the queue of the thread
"xfswrite" of the mount.  A page fault and write(2) write back themselves when
memory is short.
`vmstat -e` counts the pages that the page daemon wrote and left ("xfs").

## 4. Lock order

    vnode lock
      IOLOCK (i_rwsem)
        MMAPLOCK (invalidate_lock)
          g_glock
            busy pages
              transaction, log reservation
                ILOCK
                  buffers

* Holding a transaction or ILOCK, never wait for a busy page, copy to or from
  user space, or call `os_vn_*` except `os_vn_dirty()`.
* Writing back begins a transaction with pages busy, so whoever waits for a
  busy page must not have one.
* A page fault takes no vnode lock, so IOLOCK stays, though the vnode lock
  already covers most of what it is for.
* Pages of a range are made busy from the lowest one up.
* A page fault keeps a reference to the inode and not `xport_inode_enter()`:
  genfs waits in it for a vnode that is being reclaimed, and the reclaim would
  wait for the fault.
* Two vnodes: XFS orders inodes by number.  Rename takes vnode locks in the
  order of `genfs_rename` (`miscfs/genfs/genfs_rename.c`), parent first, and
  ILOCKs inside of them by number, which does not conflict.

## 5. Directories, names, fsync, snapshots

* readdir: the actor gets the position **of** the entry.  A NetBSD cookie
  (`ufs_readdir()`, `ufs/ufs/ufs_vnops.c`) is the offset **after** it.  So
  each call stores the cookie of the entry before, and the last one is the
  final `ctx->pos`.  Cookies are allocated with `malloc(M_TEMP)`.
  Positions fit in 31 bits.
* Name cache: `cache_lookup()`, `cache_enter()` with negative entries, and
  `cache_purge()` where names change.  Leave out `cache_enter_id()` at first:
  it lets lookups skip `VOP_ACCESS()`, and ACLs would have to agree.
* `VOP_FSYNC()`: `xport_fsync()`, which writes back, waits, and forces the log
  up to the inode's last change.  FSYNC_LAZY starts the I/O only.
* Rename that differs in case only, in a file system without regard to case,
  does nothing.  genfs would take it for two links to one file and remove one.
* New files get the group of their directory ("grpid"), as in all file systems
  here.  The mount option "nogrpid" gives them that of the process.
* chmod(2) of a file with an ACL changes its entries as well, and new files
  inherit the default ACL of the directory.  XFS leaves both to its caller.
* `VOP_SETACL()` follows `ufs/ufs/ufs_acl.c`, except that a list which says no
  more than the mode is not kept, as on Linux.  The list goes to the disk
  before the mode, in a transaction of its own, also as on Linux.  A crash
  between them leaves the new list with the old mode.
* Suspension keeps callers out, which is enough for an unmount or an update.
  It does not quiesce the log or stop XFS's own workers.
* `fss(4)` snapshots have what a crash at that moment would leave after all had
  been synced: the log is not empty.  They cannot be mounted, since the device
  does not tell its size with DIOCGPARTINFO and could not be written for the
  recovery.  A copy of one can.  `fscow_run()` (`kern/vfs_trans.c`), which saves
  the old blocks, is called by `spec_strategy()`, so all that `os_block.c`
  writes goes through it.  It refuses the page daemon, for which a thread of the
  device writes.  When all memory is taken by dirty pages, the system
  hangs: they cannot be written before fss(4) has saved what they replace, and
  its thread waits for pages to do so in its file.

## 6. Block size and page size

Larger than a page:

* A block is written as a whole or not at all: if it is unwritten or shared,
  the rest of it would show old contents afterwards.  So all pages of a block
  are dirty, or none.  `nb_gop_putrange()` starts at a block, and if a page is
  missing in what genfs collected, because somebody had it, all go back and
  `nb_block_complete()` sees to it that the next time none is missing.
* There are no pages past the last one of the file.  A page of zeros takes
  their place when the last block is written.
* A block must fit in MAXPHYS, 64 KB on most machines.  Larger ones can be read
  only.

Smaller than a page (sparc64 has 8 KB pages, and 1 KB blocks exist):

* One page has several extents and one buf for each.  There is no dirty
  state by block.
* A write through mmap reserves space for the whole page, but not past the end
  of the file.  When the file grows, its last page is made read-only.

## 7. Mounting

* When `VFS_MOUNT()` fails for a new mount nobody calls `VFS_UNMOUNT()`.  What
  can fail (`set_statvfs_info()`) therefore comes before the mount itself.
* Recovery of a dirty log writes even for a read-only mount.  The device is
  opened for writing if it can be.  If not, a dirty log is refused, except with
  `norecovery`.
* An update to read-only fails with files open for writing, unless forced.
  "noatime" does not change with an update.
* `genfs_getpages_read()` sends its bufs to the vnode that `VOP_BMAP()` names,
  not through `VOP_STRATEGY()`.  Naming the realtime device there is all that
  its files need.  Inline and unwritten data is a hole to it.
* `genfs_getpages()` rounds the size of the file up to blocks and pages, which
  overflows close to 2^63.  `v_size` stops short of that; stat(2) shows the
  real size.
* Extended attributes keep their names from Linux with the prefix, as in
  `ufs/ext2fs`.  "user." is in the USER name space and all others in SYSTEM.
* ACLs are honoured, through `genfs_can_access_acl_posix1e()`.  The group bits
  of a file with an ACL are its mask, so without the ACL the owning group could
  do more than it may.  An ACL that cannot be read denies access.
* Every vnode operation runs in an fstrans transaction, and `dounmount()` and
  an update suspend the file system first (`kern/vfs_trans.c`).  genfs begins
  one for a page fault and for writing back.  To wait there with locks of XFS
  held would be a deadlock, so a page fault begins it earlier, "xfswrite" pauses
  before the suspension, and `os_mount_sync_data()`, which a thread of XFS may
  call while a write(2) waits for it, uses a lazy one.
* Unmount: `vflush()`, which detaches all inodes, then `xport_unmount()`, then
  `os_bdev_close()`.
* sync(2) starts to write and does not wait, like in the other file systems.
* File flags: XFS has a place for SF_IMMUTABLE, SF_APPEND and UF_NODUMP.  Any
  other gives EOPNOTSUPP.  Who may change them is as in `ufs_setattr()`.
* There are no quotas, as
  `port/config.h` leaves them out.

To use it, `modload ./xfs.kmod` and `mount_xfs /dev/sd0d /mnt`; options that
mount(8) does not know go to XFS.

## 8. Tests

* `ci/mount.sh` compares the contents of the images of `os/user/tests` with
  what Linux listed, by read(2), by mmap(2) and by file handles, and then tries
  damaged ones.
* `ci/write.sh` runs the scripts of `os/user/tests` that change file systems at
  random, with `ci/guest.py` in place of xfsrw.  A guest does the system calls.
  Its disk is `ci/nbd.py`, which knows what has been flushed, and loses the rest
  at a power failure.  Linux and xfs_repair look at the result.
* `ci/guest-short` writes more than there is memory for, so that the page daemon
  has to write.  Nothing in the scripts of `os/user/tests` makes it do so.
* `ci/guest-rules`, `ci/guest-flags`, `ci/guest-snapshot` and `ci/guest-errors`
  are for what is particular to NetBSD.
* `ci/write.sh soak` and `mess` change one file system for an hour.  They run
  only when the workflow is started by hand.
* `ci/guest-bugs` shows whether NetBSD still has the bugs that the port and its
  tests work around.  It is started by hand as well.
* `.github/workflows/readme.yml` does what README.md says, with the GENERIC
  kernel of the last release.
