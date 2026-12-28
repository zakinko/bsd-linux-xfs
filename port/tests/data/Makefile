# SPDX-License-Identifier: BSD-2-Clause
#
# make && ./test-data
#
# SAN is for the sanitizers.  The program needs GNU make.

TOP=		../../..
include $(TOP)/port/data.mk

CFLAGS?=	-O2 -g
WARN=		-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-Wno-sign-compare
CPPFLAGS+=	-I. -I$(TOP)/port

SRCS=		$(addprefix $(TOP)/port/,$(PORT_SRCS) spinlock.c report.c)
SRCS+=		os.c main.c arith.c text.c lists.c trees.c hash.c threads.c
OBJS=		$(notdir $(SRCS:.c=.o))
vpath %.c .:$(TOP)/port

test-data: $(OBJS)
	$(CC) $(CFLAGS) $(SAN) $(LDFLAGS) -o $@ $(OBJS) -pthread

$(OBJS): $(wildcard *.h $(TOP)/port/*.h $(TOP)/port/*/*.h)

%.o: %.c
	$(CC) $(CFLAGS) $(SAN) $(WARN) $(CPPFLAGS) -pthread -c -o $@ $<

clean:
	rm -f $(OBJS) test-data

# Each header has to be enough by itself.
LINUX_H=	align array_size bitmap bitops bug build_bug cleanup \
		container_of crc32c ctype err errno kconfig kdev_t \
		kernel limits list list_sort llist log2 magic major \
		math math64 minmax overflow printk radix-tree random \
		ratelimit ratelimit_types rbtree rhashtable sort \
		stddef string stringify types unaligned uuid xarray \
		xattr
ASM_H=		byteorder div64 page param

headers:
	@for h in $(LINUX_H:%=linux/%.h) $(ASM_H:%=asm/%.h); do \
		echo "#include <$$h>" | $(CC) $(WARN) $(CPPFLAGS) \
		    -fsyntax-only -x c - || exit 1; \
	done
