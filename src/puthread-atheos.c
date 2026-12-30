/*
 * The MIT License
 *
 * Copyright (C) 2016-2026 Alexander Saprykin <saprykin.spb@gmail.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * 'Software'), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED 'AS IS', WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#include "pmem.h"
#include "puthread.h"
#include "puthread-private.h"

#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#include <atheos/threads.h>
#include <atheos/tld.h>

typedef thread_id puthread_hdl;

struct PUThread_ {
	PUThreadBase base;
	puthread_hdl hdl;
};

static pint pp_uthread_tls_root_tld = -1;

static pint pp_uthread_get_atheos_priority (PUThreadPriority prio);

static pint
pp_uthread_get_atheos_priority (PUThreadPriority prio)
{
	switch (prio) {
	case P_UTHREAD_PRIORITY_INHERIT: {
		thread_info thr_info;

		memset (&thr_info, 0, sizeof (thr_info));

		if (P_UNLIKELY (get_thread_info (get_thread_id (NULL), &thr_info) != 0)) {
			P_WARNING ("PUThread::pp_uthread_get_atheos_priority: failed to get thread info");
			return NORMAL_PRIORITY;
		} else
			return thr_info.ti_priority;
	}

	case P_UTHREAD_PRIORITY_IDLE:
		return IDLE_PRIORITY;
	case P_UTHREAD_PRIORITY_LOWEST:
		return LOW_PRIORITY / 2;
	case P_UTHREAD_PRIORITY_LOW:
		return LOW_PRIORITY;
	case P_UTHREAD_PRIORITY_NORMAL:
		return NORMAL_PRIORITY;
	case P_UTHREAD_PRIORITY_HIGH:
		return DISPLAY_PRIORITY;
	case P_UTHREAD_PRIORITY_HIGHEST:
		return URGENT_DISPLAY_PRIORITY;
	case P_UTHREAD_PRIORITY_TIMECRITICAL:
		return REALTIME_PRIORITY;
	}
}

pboolean
p_uthread_init_internal (void)
{
	if (P_LIKELY (pp_uthread_tls_root_tld < 0)) {
		if (P_UNLIKELY ((pp_uthread_tls_root_tld = alloc_tld (p_uthread_tls_cb_native_dtor)) < 0)) {
			P_ERROR ("PUThread::p_uthread_init_internal: alloc_tld() failed");
			return FALSE;
		}
	}

	return TRUE;
}

void
p_uthread_shutdown_internal (void)
{
	if (P_LIKELY (pp_uthread_tls_root_tld >= 0)) {
		if (P_UNLIKELY (free_tld (pp_uthread_tls_root_tld) != 0))
			P_ERROR ("PUThread::p_uthread_shutdown_internal: free_tld() failed");
		else
			pp_uthread_tls_root_tld = -1;
	}
}

ppointer
p_uthread_tls_root_get (void)
{
	if (P_UNLIKELY (pp_uthread_tls_root_tld < 0))
		return p_uthread_tls_root_error ();

	return get_tld (pp_uthread_tls_root_tld);
}

pboolean
p_uthread_tls_root_set (ppointer value)
{
	if (P_UNLIKELY (pp_uthread_tls_root_tld < 0))
		return FALSE;

#ifdef PLIBSYS_HAS_SET_TLD_INT
	return (set_tld (pp_uthread_tls_root_tld, value) == 0) ? TRUE : FALSE;
#else
	set_tld (pp_uthread_tls_root_tld, value);
	return TRUE;
#endif
}

pboolean
p_uthread_tls_root_has_dtor (void)
{
	return TRUE;
}

void
p_uthread_win32_thread_detach (void)
{
	/* Not required */
}

PUThread *
p_uthread_create_internal (PUThreadFunc func, pboolean joinable, PUThreadPriority prio, psize stack_size)
{
	PUThread *ret;

	if (P_UNLIKELY ((ret = p_malloc0 (sizeof (PUThread))) == NULL)) {
		P_ERROR ("PUThread::p_uthread_create_internal: failed to allocate memory");
		return NULL;
	}

	if (P_UNLIKELY ((ret->hdl = spawn_thread ("", func, pp_uthread_get_atheos_priority (prio), stack_size, ret)) <
			0)) {
		P_ERROR ("PUThread::p_uthread_create_internal: spawn_thread() failed");
		p_free (ret);
		return NULL;
	}

	if (P_UNLIKELY (resume_thread (ret->hdl) != 0)) {
		P_ERROR ("PUThread::p_uthread_create_internal: resume_thread() failed");
		p_free (ret);
		return NULL;
	}

	ret->base.joinable = joinable;
	ret->base.prio	   = prio;

	return ret;
}

void
p_uthread_exit_internal (void)
{
	exit_thread (0);
}

void
p_uthread_wait_internal (PUThread *thread)
{
	wait_for_thread (thread->hdl);
}

void
p_uthread_set_name_internal (PUThread *thread)
{
	pchar	*thr_name = NULL;
	psize	 namelen  = 0;
	pint	 res	  = 0;
	pboolean is_alloc = FALSE;

	thr_name = thread->base.name;
	namelen	 = strlen (thr_name);

	if (namelen > OS_NAME_LENGTH - 1) {
		if (P_UNLIKELY ((thr_name = p_malloc0 (namelen + 1)) == NULL)) {
			P_ERROR ("PUThread::p_uthread_set_name_internal: failed to allocate memory");
			return;
		}

		memcpy (thr_name, thread->base.name, OS_NAME_LENGTH - 1);

		is_alloc = TRUE;
	}

	if (rename_thread (thread->hdl, thr_name) != 0)
		P_WARNING ("PUThread::p_uthread_set_name_internal: failed to set thread system name");

	if (is_alloc == TRUE)
		p_free (thr_name);
}

void
p_uthread_free_internal (PUThread *thread)
{
	p_free (thread);
}

P_LIB_API void
p_uthread_yield (void)
{
	sched_yield ();
}

P_LIB_API pboolean
p_uthread_set_priority (PUThread *thread, PUThreadPriority prio)
{
	if (P_UNLIKELY (thread == NULL))
		return FALSE;

	set_thread_priority (thread->hdl, pp_uthread_get_atheos_priority (prio));

	thread->base.prio = prio;

	return TRUE;
}

P_LIB_API P_HANDLE
p_uthread_current_id (void)
{
	return (P_HANDLE) ((psize) get_thread_id (NULL));
}
