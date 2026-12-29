# SPDX-License-Identifier: BSD-2-Clause
#
# Build with NetBSD's make on NetBSD, or with nbmake from its cross tools:
#
#	make NETBSDSRCDIR=/usr/src
#
# Then "modload ./xfs.kmod", or to try out what is under port/ on a device
# that may be overwritten,
#
#	modload -b selftest=true -s device=/dev/vnd0d ./xfs.kmod

NETBSDSRCDIR?=	/usr/src
S=		${NETBSDSRCDIR}/sys
XPORT=		${.CURDIR}/../../..

.PATH:		${XPORT}/os/netbsd ${XPORT}/port

KMOD=		xfs
SRCS=		nb_module.c
SRCS+=		os_block.c os_mem.c os_misc.c os_rcu.c os_reclaim.c
SRCS+=		os_sync.c os_thread.c os_vfs.c
SRCS+=		nb_inode.c nb_vfsops.c nb_vnops.c nb_names.c nb_rename.c
SRCS+=		nb_acl.c nb_pages.c nb_pageio.c

# All of port/, and the files of xfs/ that port/files.mk lists.
.include "${XPORT}/port/files.mk"
PORT_SRCS!=	cd ${XPORT}/port && echo *.c
XFS_SRCS=	${XFS_LIBXFS_SRCS} ${XFS_CORE_SRCS}
SRCS+=		${PORT_SRCS} ${XFS_SRCS}
.PATH:		${XPORT}/xfs ${XPORT}/xfs/libxfs

.for f in ${PORT_SRCS} ${XFS_SRCS} nb_inode.c selftest_mount.c
CPPFLAGS.${f}+=	-include ${XPORT}/port/config.h
.endfor
# Warnings that Linux does not enable for these, as in ../../../Makefile.
.for f in ${XFS_SRCS} xfs_glue.c
CPPFLAGS.${f}+=	-I${XPORT}/xfs -I${XPORT}/xfs/libxfs
COPTS.${f}+=	-Wno-pointer-arith -Wno-write-strings -Wno-cast-qual
COPTS.${f}+=	-Wno-sign-compare -Wno-shadow -Wno-format
COPTS.${f}+=	-Wno-unused-but-set-variable -Wno-missing-field-initializers
.endfor

XPORT_SELFTEST?=	yes
.if ${XPORT_SELFTEST} != "no"
CPPFLAGS+=	-DXPORT_SELFTEST
SRCS+=		selftest.c selftest_block.c selftest_port.c
SRCS+=		selftest_mount.c
SRCS+=		sync_locks.c sync_memory.c sync_waits.c sync_wkq.c
.PATH:		${XPORT}/port/tests
CPPFLAGS+=	-I${XPORT}/os/netbsd/ktest -I${XPORT}/port/tests
.endif

# Kernels without DDB have no db_stack_trace_print; say NB_DDB=no for those.
NB_DDB?=	yes
.if ${NB_DDB} != "no"
CPPFLAGS+=	-DNB_DDB
.endif

# For a kernel with the same options, say NB_DEBUG=yes.  DEBUG would turn on
# half of the assertions of XFS, so turn on all.
NB_DEBUG?=	no
.if ${NB_DEBUG} != "no"
CPPFLAGS+=	-DDIAGNOSTIC -DDEBUG -DLOCKDEBUG
CPPFLAGS+=	-DXPORT_DEBUG -DXPORT_XFS_DEBUG
.endif

.include <bsd.own.mk>

# mips and arm64 kernels may be configured for other sizes than these.
.if !empty(MACHINE_ARCH:Msparc64) || !empty(MACHINE_ARCH:Malpha)
OS_PAGE_SHIFT?=	13
.else
OS_PAGE_SHIFT?=	12
.endif
CPPFLAGS+=	-DOS_PAGE_SHIFT=${OS_PAGE_SHIFT}
CPPFLAGS+=	-I${XPORT}/os/netbsd -I${XPORT}/port

USE_FORT=	no
WARNS=		5
NOMAN=		yes

.include <bsd.kmodule.mk>
