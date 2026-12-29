/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 *
 * Hold all mbuf clusters for some seconds, in sockets that nobody reads.  One
 * of them gets whatever comes in by ICMP, so that a network driver does not see
 * the clusters again that it passes on.  For root, and kern.sbmax has to be
 * large.
 *
 * usage: mbufhog seconds
 */

#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>

#include <netinet/in.h>

#include <err.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHILDREN	16
#define PAIRS		100
#define SPACE		(200 * 1024)

/* Whoever finds no cluster sleeps in write(2) until the others are killed. */
static void
hold(void)
{
	static char buf[32 * 1024];
	const int space = SPACE;
	int i, s[2];

	for (i = 0; i < PAIRS; i++) {
		if (socketpair(AF_LOCAL, SOCK_STREAM, 0, s) == -1)
			break;
		(void)setsockopt(s[0], SOL_SOCKET, SO_SNDBUF, &space,
		    sizeof(space));
		(void)setsockopt(s[1], SOL_SOCKET, SO_RCVBUF, &space,
		    sizeof(space));
		(void)fcntl(s[0], F_SETFL, O_NONBLOCK);
		while (write(s[0], buf, sizeof(buf)) > 0)
			continue;
	}
	for (;;)
		(void)pause();
}

static void
listen_all(void)
{
	const int space = 16 * 1024 * 1024;
	int s;

	if ((s = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP)) == -1 ||
	    setsockopt(s, SOL_SOCKET, SO_RCVBUF, &space, sizeof(space)) == -1)
		err(1, "raw socket");
}

int
main(int argc, char **argv)
{
	pid_t pid[CHILDREN];
	struct rlimit rl;
	int i;

	if (argc != 2)
		errx(1, "usage: mbufhog seconds");
	if (getrlimit(RLIMIT_NOFILE, &rl) == 0) {
		rl.rlim_cur = rl.rlim_max;
		(void)setrlimit(RLIMIT_NOFILE, &rl);
	}
	listen_all();
	for (i = 0; i < CHILDREN; i++) {
		if ((pid[i] = fork()) == -1)
			err(1, "fork");
		if (pid[i] == 0)
			hold();
	}
	(void)sleep((unsigned int)atoi(argv[1]));
	for (i = 0; i < CHILDREN; i++)
		(void)kill(pid[i], SIGKILL);
	while (wait(NULL) > 0)
		continue;
	return 0;
}
