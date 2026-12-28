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
headers:
	@for h in $(patsubst $(TOP)/port/%,%,$(wildcard \
	    $(TOP)/port/linux/*.h $(TOP)/port/asm/*.h)); do \
		echo "#include <$$h>" | $(CC) $(WARN) $(CPPFLAGS) \
		    -fsyntax-only -x c - || exit 1; \
	done
