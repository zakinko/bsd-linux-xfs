/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Run a program whose standard input and output are a TCP connection.
 *
 *	conn address port program [argument ...]
 */

#include <sys/types.h>
#include <sys/socket.h>

#include <netinet/in.h>
#include <netinet/tcp.h>

#include <arpa/inet.h>

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TRIES	30		/* seconds until the network is up */

static int
try_connect(const struct sockaddr_in *sin)
{
	int fd, on = 1;

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd == -1)
		err(1, "socket");
	(void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
	if (connect(fd, (const struct sockaddr *)sin, sizeof(*sin)) == 0)
		return fd;
	(void)close(fd);
	return -1;
}

int
main(int argc, char **argv)
{
	struct sockaddr_in sin;
	int fd, i;

	if (argc < 4) {
		fprintf(stderr, "usage: conn address port program ...\n");
		return 2;
	}
	memset(&sin, 0, sizeof(sin));
	sin.sin_len = sizeof(sin);
	sin.sin_family = AF_INET;
	sin.sin_port = htons(atoi(argv[2]));
	if (inet_pton(AF_INET, argv[1], &sin.sin_addr) != 1)
		errx(1, "%s: no address", argv[1]);

	for (i = 0; (fd = try_connect(&sin)) == -1; i++) {
		if (i == TRIES)
			err(1, "connect");
		(void)sleep(1);
	}
	if (dup2(fd, STDIN_FILENO) == -1 || dup2(fd, STDOUT_FILENO) == -1)
		err(1, "dup2");
	(void)close(fd);
	execvp(argv[3], argv + 3);
	err(1, "%s", argv[3]);
}
