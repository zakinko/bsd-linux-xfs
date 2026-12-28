# Putting XFS under NetBSD's vnode and page cache layers

Notes of 2026-12-28, from reading the netbsd-11 branch (11.1).  Functions are
named with their file under `sys/`.  What exists is mounting for reading,
section 7, in `nb_vfsops.c`, `nb_vnops.c` and `nb_inode.c`.  Whatever is said
about writing is a plan.  Names starting with `xport_` and `os_vn_` are those
of `port/xport.h` and `port/os_vfs.h`.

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
* `v_data`: a structure of ours that starts with `struct genfs_node`, since
  `VTOG()` casts `v_data`.  It has the pointer to the inode, the count of I/O
  not finished yet and the last write error.  It lives from `VFS_LOADVNODE()`
  to `VOP_RECLAIM()`.  It cannot be a part of the XFS inode, which may be
  recycled for another file or outlive the vnode.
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
2. The page daemon may take a vnode with `vcache_tryvget()` only.  Its last
   `vrele()` is put off by `vrelel()`.
3. The number may be in use again with another generation.  `VFS_FHTOVP()`
   compares the generation after it has the vnode.

`xport_inode_detach()` waits for the users of `os_vn_*`.  None of those may
hold the last reference to that vnode, or wait for its reclaim.

## 3. Page cache

### Reading and faults

`genfs_getpages()` (`miscfs/genfs/genfs_io.c`) takes `g_glock` as writer if
it may have to allocate and as reader otherwise, widens the request to whole
file system blocks and calls `genfs_getpages_read()`.  Where `VOP_BMAP()`
returns -1 the page is zeroed and, unless this is a write, marked PG_RDONLY.
A write fault on such a page calls `GOP_ALLOC()`, with the pages busy.

* `GOP_ALLOC()` for XFS reserves space for a delayed allocation.  This needs
  ILOCK but no transaction.  When space is short XFS wants to write back data
  to turn estimates into real numbers.  That must be handed to another thread
  and not waited for with pages busy; the caller lets go and tries again.
* `VOP_BMAP()` must report delayed and unwritten extents as holes.  A page
  that has been written is in the cache until it is on disk, so nobody reads
  the zeros instead of data.
* Shared extents (reflink) have a block but must be PG_RDONLY too, so that
  the first write faults and gets a COW reservation.  genfs has no way to say
  this.  We need our own `getpages` around `genfs_getpages()` that marks the
  pages afterwards, before they are unbusied, or a small addition to genfs.
  Until then do not mount file systems with reflink for writing.

### write(2)

`ubc_fault()` (`uvm/uvm_bio.c`) passes PGO_NOBLOCKALLOC and relies on pages
in the window not being PG_RDONLY.  So blocks must be there before the copy.
FFS does it in `ufs_balloc_range()` (`ufs/ufs/ufs_inode.c`): lock genfs node
as writer, `VOP_GETPAGES()` with PGO_GLOCKHELD, `GOP_ALLOC()`, clear
PG_RDONLY, mark dirty.  XFS needs the same with a reservation in place of the
allocation, and must give the reservation back when the copy fails.

### Write back

`genfs_do_putpages()` collects neighbouring dirty pages up to MAXPHYS, within
what `GOP_PUTRANGE()` allows, marks them busy and calls `GOP_WRITE()` without
the object lock.  `genfs_do_io()` then maps and issues the I/O and silently
leaves out what has block -1.  With delayed allocation that would lose data:
we need our own `GOP_WRITE()` which

1. asks XFS for the mapping, allocating as needed (a transaction, ILOCK);
2. sends one buf for each extent;
3. at completion queues work if the extent was unwritten or COW, or the size
   on disk grows, as this needs a transaction;
4. only after that work finishes the pages and lowers `v_numoutput`, so that
   whoever waits for `v_numoutput` has waited for all of it.

`uvm_aio_aiodone_pages()` (`uvm/uvm_pager.c`) makes a page dirty again for
ENOMEM only.  After any other error it becomes clean and the data is lost,
and nobody keeps the error.  We record it in our node for the next
`os_vn_sync()` and fsync.

### The page daemon

`uvmpd_scan_queue()` puts one page at a time with PGO_CLEANIT|PGO_FREE.  If
it allocated space it would start a transaction, which waits for log space,
which may wait for memory: the page daemon would wait for itself.

* ZFS: `zfs_putapage()` fails with ENOMEM in the page daemon, so the page
  stays dirty and waits for the next sync.
* LFS: `lfs_putpages()` (`ufs/lfs/lfs_pages.c`) lets genfs free clean pages;
  for dirty ones it queues the inode for the writer thread and returns
  EWOULDBLOCK.

XFS should do as LFS: clean pages are freed at once, dirty ones wake a thread
of the mount that writes back the file.  NetBSD has nothing like
PF_MEMALLOC, so this thread needs what it allocates set aside: a pool with a
low water mark for its bufs and ioends.  Writing overwrites of written extents
straight from the page daemon, if ILOCK can be had without waiting, can come
later.

### mmap and pages that are being written

genfs does not always write protect a page when it cleans it.  A process may
change it again without a fault and without a new reservation.  This is
harmless if the block is the file's own.  Before blocks become shared
(reflink, dedupe, exchange) take `g_glock` as writer and put the range with
PGO_CLEANIT|PGO_SYNCIO|PGO_FREE, so that the next access faults.  Punching a
hole must free the pages as well.

## 4. Lock order

    vnode lock
      IOLOCK (i_rwsem)
        MMAPLOCK (invalidate_lock) = g_glock
          busy pages
            transaction, log reservation
              ILOCK
                buffers

* Holding a transaction or ILOCK, never wait for a busy page, copy to or from
  user space, or call `os_vn_*` except `os_vn_dirty()`.
* A page fault takes no vnode lock, so IOLOCK stays, though the vnode lock
  already covers most of what it is for.
* MMAPLOCK and `g_glock` protect the same thing, and only
  `genfs_getpages()` takes `g_glock`; putpages does not.  So `invalidate_lock`
  should be `g_glock`.  Then writing back and freeing pages with it held is
  fine, but anything that faults, `ubc_zerorange()` for one, would take it
  again.  To clear part of a page: get it with PGO_GLOCKHELD, for which genfs
  wants the lock held as writer, and clear it by hand.
* `g_glock` is a krwlock and must be released by the thread that took it.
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
* `VOP_FSYNC()`: put the range with PGO_CLEANIT|PGO_SYNCIO, wait until
  `v_numoutput` is 0, then force the log up to the inode's last change.
  FSYNC_DATAONLY may skip the time stamps, FSYNC_RECLAIM needs no log force,
  FSYNC_LAZY starts the I/O only.
* Suspend: with IMNT_HAS_TRANS `vnode_if.c` puts every operation inside
  fstrans, so `VFS_SUSPENDCTL()` keeps callers out by setting
  FSTRANS_SUSPENDING, syncs, quiesces the log with XFS's `freeze_fs` and sets
  FSTRANS_SUSPENDED.  XFS's own workers (inodegc, blockgc, ioends) do not come
  through an operation.  They have to be stopped by `freeze_fs`, or enter
  fstrans themselves; the latter only if the transaction begins and ends in
  one thread, as fstrans belongs to a thread.
* `fss(4)` snapshots copy old blocks through `fscow_run()`
  (`kern/vfs_trans.c`) from `spec_strategy()`.  `os_block.c` calls the
  device's strategy function itself and does not go through there.  Before
  snapshots are supported, it must run `fscow_run()` for writes.

## 6. Block size and page size

Larger than a page:

* `genfs_getpages()` already reads whole blocks, by `mnt_fs_bshift`.
* Write back collects dirty pages only.  If a block is unwritten or COW, all
  of its pages have to go out before it is converted, or the rest of the block
  shows old contents.  `GOP_PUTRANGE()` widens the range, and the clean pages
  of the block have to be marked dirty first.  `check_dirty()`
  (`ufs/lfs/lfs_pages.c`) does this for LFS.
* A 64 KB block is exactly MAXPHYS where that is 64 KB, so it is one cluster
  at most, and must start at the block.

Smaller than a page (sparc64 has 8 KB pages, and 1 KB blocks exist):

* One page has several extents and one buf for each.  There is no dirty
  state by block.  Blocks that were holes stay holes, which is what
  `genfs_do_io()` does by itself.  Writing a clean block again is harmless
  unless it is shared; then it costs a needless copy.
* A write through mmap reserves space for the whole page.

## 7. Mounting for reading

The headers of the kernel and those of `port/linux` define many of the same
names, so no file includes both.  `nb_inode.c` is on the side of `port/`; the
vnode layer calls it, and `xport_*()`, through the plain types of `nb_xfs.h`.

* A mount that is not read-only gives EROFS, a remount EOPNOTSUPP.
* When `VFS_MOUNT()` fails for a new mount nobody calls `VFS_UNMOUNT()`.  What
  can fail (`set_statvfs_info()`) therefore comes before the mount itself.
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
* Recovery of a dirty log writes even for a read-only mount.  `os_block.c`
  opens the device for reading only, so such a mount is refused, except with
  `norecovery`.
* Unmount: `vflush()`, which detaches all inodes, then `xport_unmount()`, then
  `os_bdev_close()`.
* The page daemon only frees clean pages, and nothing here ever dirties one.

To use it, `modload ./xfs.kmod` and `mount_xfs -o ro /dev/sd0d /mnt`; options
that mount(8) does not know go to XFS.  `ci/mount.sh` compares the contents of
the images of `os/user/tests` with what Linux listed, by read(2), by mmap(2)
and by file handles, and then tries damaged ones.

## 8. port/os_vfs.h: can NetBSD do it?

| | |
|---|---|
| `os_vn_sync` | Yes: `VOP_PUTPAGES()` with PGO_CLEANIT\|PGO_SYNCIO, and wait for ioends.  The earlier error comes from our node. |
| `os_vn_discard` | Yes: PGO_FREE for whole pages; the parts at the ends see section 4. |
| `os_vn_invalidate` | Yes, but in two steps: look for dirty pages in the range, then free it.  With `g_glock` held nothing gets in between except through pages already mapped. |
| `os_vn_setsize` | `uvm_vnp_setsize()` (`uvm/uvm_vnode.c`), which already frees the whole pages past a smaller end and waits for those being written. |
| `os_vn_dirty` | Yes, as a hint, from `v_numoutput` and VI_ONWORKLST without a lock. |
| `os_mount_sync_data` | Yes: a `vfs_vnode_iterator`, as in `ffs_sync()`. |
| `os_bdev_open`, `os_bdev_close` | Done in `os_block.c`. |
| `os_cred_*` | Yes, from `kauth_cred_get()`.  ADMIN, OWNER, SETID and RESOURCE map to kauth's system and vnode scopes.  A worker thread has the credentials of the kernel. |

What the header should say in addition: whether `invalidate_lock` is held in
each call.  It decides whether clearing part of a page passes PGO_GLOCKHELD or
deadlocks.
