/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The loadable module.  "modload -b selftest=true" tries out what port/
 * stands on, and "-s mount=/dev/..." reads all of an image without the vnode
 * layer.
 */

#include <sys/cdefs.h>

#include "nb_node.h"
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
	bool port = true, run = false;
#endif

	error = nb_os_init();
	if (error)
		return error;

#ifdef XPORT_SELFTEST
	if (props != NULL) {
		(void)prop_dictionary_get_bool(props, "selftest", &run);
		(void)prop_dictionary_get_bool(props, "port", &port);
		(void)prop_dictionary_get_string(props, "device", &device);
		(void)prop_dictionary_get_string(props, "mount", &image);
	}
	if (run)
		error = nb_selftest(device, port);
	if (error)
		goto fail;
#endif
	error = xport_init();
	if (error)
		goto fail;
#ifdef XPORT_SELFTEST
	if (image != NULL)
		error = nb_st_mount(image);
	if (error)
		goto fail_xport;
#endif
	error = vfs_attach(&nb_vfsops);
	if (error)
		goto fail_xport;
	return 0;

fail_xport:
	xport_fini();
fail:
	nb_os_fini();
	return error;
}

/* Fails as long as something is mounted. */
static int
nb_modcmd_fini(void)
{
	int error;

	error = vfs_detach(&nb_vfsops);
	if (error)
		return error;
	xport_fini();
	nb_os_fini();
	return 0;
}

static int
xfs_modcmd(modcmd_t cmd, void *arg)
{

	switch (cmd) {
	case MODULE_CMD_INIT:
		return nb_modcmd_init(arg);
	case MODULE_CMD_FINI:
		return nb_modcmd_fini();
	case MODULE_CMD_AUTOUNLOAD:
		return EBUSY;
	default:
		return ENOTTY;
	}
}
