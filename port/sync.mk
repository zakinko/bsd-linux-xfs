# SPDX-License-Identifier: BSD-2-Clause
#
# Locks, waiting, threads and memory.  To be included with PORT set to the
# directory this is in.

PORT_SYNC_SRCS=	atomic64.c kthread.c list_lru.c mutex.c percpu.c rcupdate.c \
		report.c rwsem.c semaphore.c shrinker.c slab.c spinlock.c task.c \
		wait.c waitlist.c workqueue.c
