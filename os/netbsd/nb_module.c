/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The loadable module.  There is no file system in it yet: it brings up what
 * port/ stands on, and with "modload -b selftest=true" tries it out.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/module.h>

#include <prop/proplib.h>

MODULE(MODULE_CLASS_VFS, xfs, NULL);

static int
nb_modcmd_init(prop_dictionary_t props)
{
	int error;
#ifdef XPORT_SELFTEST
	const char *device = NULL;
	bool run = false;
#endif

	error = nb_os_init();
	if (error)
		return error;

#ifdef XPORT_SELFTEST
	if (props != NULL) {
		(void)prop_dictionary_get_bool(props, "selftest", &run);
		(void)prop_dictionary_get_string(props, "device", &device);
	}
	if (run)
		error = nb_selftest(device);
	if (error)
		nb_os_fini();
#endif
	return error;
}

static int
xfs_modcmd(modcmd_t cmd, void *arg)
{

	switch (cmd) {
	case MODULE_CMD_INIT:
		return nb_modcmd_init(arg);
	case MODULE_CMD_FINI:
		nb_os_fini();
		return 0;
	case MODULE_CMD_AUTOUNLOAD:
		return EBUSY;
	default:
		return ENOTTY;
	}
}
