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

.PATH:		${XPORT}/os/netbsd

KMOD=		xfs
SRCS=		nb_module.c
SRCS+=		os_block.c os_mem.c os_misc.c os_rcu.c os_reclaim.c
SRCS+=		os_sync.c os_thread.c

XPORT_SELFTEST?=	yes
.if ${XPORT_SELFTEST} != "no"
CPPFLAGS+=	-DXPORT_SELFTEST
SRCS+=		selftest.c selftest_block.c
.endif

# Kernels without DDB have no db_stack_trace_print; say NB_DDB=no for those.
NB_DDB?=	yes
.if ${NB_DDB} != "no"
CPPFLAGS+=	-DNB_DDB
.endif

# For a kernel with the same options, say NB_DEBUG=yes.
NB_DEBUG?=	no
.if ${NB_DEBUG} != "no"
CPPFLAGS+=	-DDIAGNOSTIC -DDEBUG -DLOCKDEBUG
.endif

.include <bsd.own.mk>

# mips and arm64 kernels may be configured for other sizes than these.
.if !empty(MACHINE_ARCH:Msparc64) || !empty(MACHINE_ARCH:Malpha)
OS_PAGE_SHIFT?=	13
.else
OS_PAGE_SHIFT?=	12
.endif
CPPFLAGS+=	-DOS_PAGE_SHIFT=${OS_PAGE_SHIFT}
CPPFLAGS+=	-I${XPORT}/os/netbsd

USE_FORT=	no
WARNS=		5
NOMAN=		yes

.include <bsd.kmodule.mk>
