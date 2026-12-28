/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The loadable module.  All of XFS is in it, but nothing yet that would let
 * the kernel mount one.  "modload -b selftest=true" tries out what port/
 * stands on, and "-s mount=/dev/..." reads all of an image.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"
#ifdef XPORT_SELFTEST
#include "selftest_mount.h"
#endif

#include <sys/module.h>

#include <prop/proplib.h>

MODULE(MODULE_CLASS_VFS, xfs, NULL);

static int
nb_modcmd_init(prop_dictionary_t props)
{
	int error;
#ifdef XPORT_SELFTEST
	const char *device = NULL, *image = NULL;
	bool run = false;
#endif

	error = nb_os_init();
	if (error)
		return error;

#ifdef XPORT_SELFTEST
	if (props != NULL) {
		(void)prop_dictionary_get_bool(props, "selftest", &run);
		(void)prop_dictionary_get_string(props, "device", &device);
		(void)prop_dictionary_get_string(props, "mount", &image);
	}
	if (run)
		error = nb_selftest(device);
	if (error)
		goto fail;
#endif
	error = xport_init();
	if (error)
		goto fail;
#ifdef XPORT_SELFTEST
	if (image != NULL)
		error = nb_st_mount(image);
	if (error) {
		xport_fini();
		goto fail;
	}
#endif
	return 0;

fail:
	nb_os_fini();
	return error;
}

static int
xfs_modcmd(modcmd_t cmd, void *arg)
{

	switch (cmd) {
	case MODULE_CMD_INIT:
		return nb_modcmd_init(arg);
	case MODULE_CMD_FINI:
		xport_fini();
		nb_os_fini();
		return 0;
	case MODULE_CMD_AUTOUNLOAD:
		return EBUSY;
	default:
		return ENOTTY;
	}
}
