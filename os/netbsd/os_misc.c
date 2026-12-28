/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Time, chance, messages, and starting and stopping all of os/netbsd.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/cprng.h>
#include <sys/ksyms.h>
#include <sys/syslog.h>
#include <sys/time.h>
#include <sys/timevar.h>

#ifdef NB_DDB
#include <machine/db_machdep.h>
#include <ddb/db_interface.h>
#endif

uint64_t
os_uptime(void)
{
	struct timespec ts;

	nanouptime(&ts);
	return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

void
os_realtime(int64_t *sec, uint32_t *nsec)
{
	struct timespec ts;

	nanotime(&ts);
	*sec = ts.tv_sec;
	*nsec = ts.tv_nsec;
}

void
os_random(void *buf, size_t len)
{

	cprng_fast(buf, len);
}

/*
 * log(9) reaches the console only while syslogd is not running, and an error
 * in a file system may be the reason that it cannot write.
 */
void
os_vlog(int level, const char *fmt, va_list ap)
{

	if (level <= LOG_WARNING)
		vprintf(fmt, ap);
	else
		vlog(level, fmt, ap);
}

void
os_panic(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vpanic(fmt, ap);
}

void
os_backtrace(void)
{

#ifdef NB_DDB
	db_stacktrace();
#endif
}

#ifdef OS_HAS_SYMBOL
void
os_symbol(const void *addr, char *buf, size_t size)
{
	const vaddr_t v = (vaddr_t)addr;
	const char *mod, *name;
	unsigned long start;

	if (ksyms_getname(&mod, &name, v, KSYMS_PROC | KSYMS_CLOSEST) == 0 &&
	    ksyms_getval(mod, name, &start, KSYMS_ANY) == 0)
		snprintf(buf, size, "%s+%#jx", name, (uintmax_t)(v - start));
	else
		snprintf(buf, size, "?");
}
#endif

int
nb_os_init(void)
{
	int error;

	nb_sync_init();
	nb_reclaim_init();
	error = nb_mem_init();
	if (error)
		goto fail_mem;
	error = nb_thread_init();
	if (error)
		goto fail_thread;
	error = nb_rcu_init();
	if (error)
		goto fail_rcu;
	error = nb_reclaim_start();
	if (error)
		goto fail_reclaim;
	return 0;

fail_reclaim:
	nb_rcu_fini();
fail_rcu:
	nb_thread_fini();
fail_thread:
	nb_mem_fini();
fail_mem:
	nb_reclaim_fini();
	nb_sync_fini();
	return error;
}

void
nb_os_fini(void)
{

	nb_reclaim_stop();
	nb_rcu_fini();
	nb_thread_fini();
	nb_mem_fini();
	nb_reclaim_fini();
	nb_sync_fini();
}
