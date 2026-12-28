# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Build XFS as a program, for tests.  GNU make.
#
#	make				obj/xfsread and obj/xfsrw
#	make SANITIZE=address,undefined
#	make XFS_DEBUG=1		with the assertions of XFS
#	make Q=			show the commands

include port/files.mk

OBJ=		obj
CC?=		cc
OPT?=		-O2 -g
Q?=		@

# Linux compiles xfs/ without some of the warnings of -Wextra, and so do we.
# It also has int64_t as long long everywhere.  Where it is long, which is as
# large, every format that prints one would be complained about.
WARN=		-Wall -Wextra -Werror -Wno-unused-parameter -Wno-sign-compare
NO_FORMAT?=	-Wno-format
WARN_XFS=	$(WARN) -Wno-pointer-sign -Wno-type-limits \
		-Wno-address-of-packed-member -Wno-unused-but-set-variable \
		-Wno-missing-field-initializers $(NO_FORMAT) \
		-Wno-format-security

CPPFLAGS+=	-I port -I os/user -include port/config.h \
		-D_FILE_OFFSET_BITS=64
CPPFLAGS_XFS=	-I xfs -I xfs/libxfs
CFLAGS+=	-std=gnu11 $(OPT) -fno-strict-aliasing \
		-fno-delete-null-pointer-checks -fwrapv -MMD -MP
LDLIBS+=	-lpthread

ifdef SANITIZE
CFLAGS+=	-fsanitize=$(SANITIZE) -fno-sanitize-recover=all \
		-fno-omit-frame-pointer
LDFLAGS+=	-fsanitize=$(SANITIZE)
endif
ifdef XFS_DEBUG
CPPFLAGS+=	-DXPORT_XFS_DEBUG
endif

LIBXFS_OBJS=	$(XFS_LIBXFS_SRCS:%.c=$(OBJ)/xfs/libxfs/%.o)
CORE_OBJS=	$(XFS_CORE_SRCS:%.c=$(OBJ)/xfs/%.o)
PORT_OBJS=	$(patsubst %.c,$(OBJ)/%.o,$(wildcard port/*.c))
OS_OBJS=	$(patsubst %.c,$(OBJ)/%.o,$(wildcard os/user/*.c))
PROGS=		$(OBJ)/xfsread $(OBJ)/xfsrw
PROG_OBJS=	$(PROGS:$(OBJ)/%=$(OBJ)/os/user/%.o)
OBJS=		$(LIBXFS_OBJS) $(CORE_OBJS) $(PORT_OBJS) \
		$(filter-out $(PROG_OBJS),$(OS_OBJS))

all: $(PROGS)

libxfs: $(LIBXFS_OBJS)
core: $(CORE_OBJS)
port: $(PORT_OBJS)

$(PROGS): $(OBJ)/%: $(OBJ)/os/user/%.o $(OBJS)
	@echo "  LD $@"
	$(Q)$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(OBJ)/xfs/%.o: xfs/%.c
	@mkdir -p $(@D)
	@echo "  CC $<"
	$(Q)$(CC) $(CPPFLAGS) $(CPPFLAGS_XFS) $(CFLAGS) $(WARN_XFS) -c -o $@ $<

ifdef SANITIZE
# The code for all kinds of B+trees takes the address of a 32 bit pointer or
# record for that of a union with a 64 bit one, and then looks at the 32 bits
# only.
$(OBJ)/xfs/libxfs/%.o: CFLAGS+= -fno-sanitize=alignment
# It also takes the address of the first member of what a pointer that may be
# NULL points to.  Really using it ends the program as well.
$(OBJ)/xfs/%.o: CFLAGS+= -fno-sanitize=null
endif

# What BSD kernels are built with, and so what port/ has to live with.
$(OBJ)/port/%.o: CFLAGS+= -Wshadow -Wcast-qual -Wpointer-arith \
		-Wwrite-strings -Wstrict-prototypes -Wmissing-prototypes \
		-Wold-style-definition
# The glue knows what is inside an XFS inode, and includes headers that are not
# made for that.
$(OBJ)/port/xfs_glue.o: CPPFLAGS+= $(CPPFLAGS_XFS)
$(OBJ)/port/xfs_glue.o: WARN+= -Wno-shadow -Wno-cast-qual -Wno-pointer-arith \
		-Wno-write-strings

$(OBJ)/%.o: %.c
	@mkdir -p $(@D)
	@echo "  CC $<"
	$(Q)$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -c -o $@ $<

clean:
	rm -rf $(OBJ)

.PHONY: all libxfs core port clean

-include $(OBJS:.o=.d) $(PROG_OBJS:.o=.d)
