/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <stdlib.h>
#include <string.h>

#include "tool.h"

const char *tool_name = "tool";

static int errors;
static uint32_t crctab[256];

void *
tool_malloc(size_t n)
{
	void *p = malloc(n);

	if (p == NULL) {
		fprintf(stderr, "%s: out of memory\n", tool_name);
		exit(2);
	}
	return p;
}

/* The polynomial of ISO 3309, low bit first. */
static void
crc_init(void)
{
	uint32_t c;
	int i, j;

	for (i = 0; i < 256; i++) {
		c = i;
		for (j = 0; j < 8; j++)
			c = (c >> 1) ^ ((c & 1) ? 0xedb88320U : 0);
		crctab[i] = c;
	}
}

uint32_t
tool_crc(uint32_t c, const void *data, size_t len)
{
	const uint8_t *p = data;

	c = ~c;
	while (len-- > 0)
		c = crctab[(c ^ *p++) & 0xff] ^ (c >> 8);
	return ~c;
}

void
tool_put_name(FILE *f, const char *s, size_t len)
{
	unsigned char c;

	while (len-- > 0) {
		c = *s++;
		if (c > ' ' && c < 0x7f && c != '\\')
			putc(c, f);
		else
			fprintf(f, "\\%03o", c);
	}
}

void
tool_complain(const char *what, const char *path, int error)
{
	fflush(stdout);
	fprintf(stderr, "%s: %s: ", tool_name, what);
	tool_put_name(stderr, path, strlen(path));
	fprintf(stderr, ": %s\n", strerror(error));
	errors++;
}

void
tool_check(const char *what, int error)
{
	if (error == 0)
		return;
	fprintf(stderr, "%s: %s: %s\n", tool_name, what, strerror(error));
	exit(1);
}

int
tool_open(struct tool *t, const char *path, struct os_vnode **vnp)
{
	struct os_vnode *dir;
	size_t len;
	int error;

	error = vn_root(&t->mnt, t->sb, vnp);
	while (error == 0) {
		path += strspn(path, "/");
		len = strcspn(path, "/");
		if (len == 0)
			break;
		dir = *vnp;
		error = vn_lookup(dir, path, len, vnp);
		vn_put(dir);
		path += len;
	}
	return error;
}

/* Stop XFS and look for what it has left behind. */
static void
tool_end(struct tool *t)
{
	xport_fini();
	xport_thread_exit(os_thread_local());	/* what a thread has */
	os_user_bdev_close(t->bdev);
	if (os_user_allocated() != 0) {
		fprintf(stderr, "%s: %zu bytes of memory lost\n", tool_name,
		    os_user_allocated());
		errors++;
	}
}

static void
mount_options(const struct tool *t, char *buf, size_t size)
{
	int n;

	n = snprintf(buf, size, "%s%s%s", t->options != NULL ? t->options : "",
	    t->logdev != NULL ? ",logdev=" : "",
	    t->logdev != NULL ? t->logdev : "");
	if (n < 0 || (size_t)n >= size)
		tool_check("options", ENAMETOOLONG);
}

void
tool_start(struct tool *t, const char *image)
{
	struct xport_mount_args args;
	char options[1024];
	int error;

	crc_init();
	mount_options(t, options, sizeof(options));
	tool_check(image, os_user_bdev_open(image, t->readonly, 512,
	    &t->bdev));
	tool_check("start", xport_init());
	mnt_init(&t->mnt);
	if (t->maxpages != 0)
		t->mnt.maxpages = t->maxpages;
	t->mnt.maxunused = t->maxunused;
	memset(&args, 0, sizeof(args));
	args.bdev = t->bdev;
	args.mnt = &t->mnt;
	args.options = options;
	args.dev = 1;
	args.readonly = t->readonly;
	error = xport_mount(&args, &t->sb);
	if (error != 0) {
		tool_end(t);
		if (errors != 0)
			exit(3);
		tool_check("mount", error);
	}
	if (!t->readonly)
		mnt_start(&t->mnt, t->sb);
}

int
tool_stop(struct tool *t)
{
	mnt_stop(&t->mnt);
	xport_unmount(t->sb);
	tool_end(t);
	if (fflush(stdout) != 0)
		errors++;
	return errors != 0;
}
