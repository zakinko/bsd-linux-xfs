/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FS_PARSER_H_
#define _PORT_LINUX_FS_PARSER_H_

/*
 * Mount options, by a table.
 */

#include <linux/fs_context.h>

struct constant_table {
	const char	*name;
	int		 value;
};

struct fs_parameter {
	const char	*key;
	char		*string;	/* NULL if there was no '=' */
};

struct fs_parse_result {
	bool		 negated;
	u32		 uint_32;
};

enum fs_param_type {
	XPORT_PARAM_FLAG,
	XPORT_PARAM_U32,
	XPORT_PARAM_STRING,
	XPORT_PARAM_ENUM
};

struct fs_parameter_spec {
	const char		*name;
	int			 opt;
	enum fs_param_type	 type;
	const struct constant_table *names;
};

#define fs_param_deprecated	1

/* Deprecated options may be given with a value or without. */
#define __fsparam(TYPE, NAME, OPT, FLAGS, DATA)				\
	{ .name = (NAME), .opt = (OPT), .type = XPORT_PARAM_FLAG }
#define fsparam_flag(NAME, OPT)						\
	{ .name = (NAME), .opt = (OPT), .type = XPORT_PARAM_FLAG }
#define fsparam_u32(NAME, OPT)						\
	{ .name = (NAME), .opt = (OPT), .type = XPORT_PARAM_U32 }
#define fsparam_string(NAME, OPT)					\
	{ .name = (NAME), .opt = (OPT), .type = XPORT_PARAM_STRING }
#define fsparam_enum(NAME, OPT, TAB)					\
	{ .name = (NAME), .opt = (OPT), .type = XPORT_PARAM_ENUM,	\
	    .names = (TAB) }

#define fs_parse		xport_fs_parse

/* The option's number, or a negative errno. */
int	 fs_parse(struct fs_context *, const struct fs_parameter_spec *,
	    struct fs_parameter *, struct fs_parse_result *);

#endif /* _PORT_LINUX_FS_PARSER_H_ */
