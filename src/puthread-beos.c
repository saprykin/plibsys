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

#include <kernel/OS.h>
#include <kernel/scheduler.h>
#include <support/TLS.h>

typedef thread_id puthread_hdl;

struct PUThread_ {
	PUThreadBase base;
	puthread_hdl hdl;
	PUThreadFunc proxy;
};

static pint pp_uthread_tls_root_idx = -1;

static pint pp_uthread_get_beos_priority (PUThreadPriority prio);
static pint pp_uthread_beos_proxy (ppointer data);

static pint
pp_uthread_get_beos_priority (PUThreadPriority prio)
{
	switch (prio) {
	case P_UTHREAD_PRIORITY_INHERIT: {
		thread_info thr_info;

		memset (&thr_info, 0, sizeof (thr_info));

		if (P_UNLIKELY (get_thread_info (find_thread (NULL), &thr_info) != B_OK)) {
			P_WARNING ("PUThread::pp_uthread_get_beos_priority: failed to get thread info");
			return B_NORMAL_PRIORITY;
		} else
			return thr_info.priority;
	}

	case P_UTHREAD_PRIORITY_IDLE:
		return B_LOW_PRIORITY;
	case P_UTHREAD_PRIORITY_LOWEST:
		return B_NORMAL_PRIORITY / 4;
	case P_UTHREAD_PRIORITY_LOW:
		return B_NORMAL_PRIORITY / 2;
	case P_UTHREAD_PRIORITY_NORMAL:
		return B_NORMAL_PRIORITY;
	case P_UTHREAD_PRIORITY_HIGH:
		return B_DISPLAY_PRIORITY;
	case P_UTHREAD_PRIORITY_HIGHEST:
		return B_URGENT_DISPLAY_PRIORITY;
	case P_UTHREAD_PRIORITY_TIMECRITICAL:
		return B_REAL_TIME_PRIORITY;
	}
}

static pint
pp_uthread_beos_proxy (ppointer data)
{
	PUThread *thread = data;

	thread->proxy (thread);
	p_uthread_tls_cb_managed_exit ();
	p_uthread_worker_finish (thread);

	return 0;
}

pboolean
p_uthread_init_internal (void)
{
	if (P_LIKELY (pp_uthread_tls_root_idx < 0)) {
		if (P_UNLIKELY ((pp_uthread_tls_root_idx = tls_allocate ()) < 0)) {
			P_ERROR ("PUThread::p_uthread_init_internal: tls_allocate() failed");
			return FALSE;
		}
	}

	return TRUE;
}

void
p_uthread_shutdown_internal (void)
{
	/* BeOS does not provide a tls_free() or similar API to release TLS slots,
	 * so we retain pp_uthread_tls_root_idx across init/shutdown cycles. */
}

ppointer
p_uthread_tls_root_get (void)
{
	if (P_UNLIKELY (pp_uthread_tls_root_idx < 0))
		return p_uthread_tls_root_error ();

	return tls_get (pp_uthread_tls_root_idx);
}

pboolean
p_uthread_tls_root_set (ppointer value)
{
	if (P_UNLIKELY (pp_uthread_tls_root_idx < 0))
		return FALSE;

	tls_set (pp_uthread_tls_root_idx, value);

	return TRUE;
}

pboolean
p_uthread_tls_root_has_dtor (void)
{
	return FALSE;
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

	P_UNUSED (stack_size);

	if (P_UNLIKELY ((ret = p_malloc0 (sizeof (PUThread))) == NULL)) {
		P_ERROR ("PUThread::p_uthread_create_internal: failed to allocate memory");
		return NULL;
	}

	ret->proxy = func;

	if (P_UNLIKELY ((ret->hdl = spawn_thread ((thread_func) pp_uthread_beos_proxy,
						  "",
						  pp_uthread_get_beos_priority (prio),
						  ret)) < B_OK)) {
		P_ERROR ("PUThread::p_uthread_create_internal: spawn_thread() failed");
		p_free (ret);
		return NULL;
	}

	if (P_UNLIKELY (resume_thread (ret->hdl) != B_OK)) {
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
	PUThread *thread = p_uthread_tls_cb_managed_exit ();

	if (P_LIKELY (thread != NULL))
		p_uthread_worker_finish (thread);

	exit_thread (0);
}

void
p_uthread_wait_internal (PUThread *thread)
{
	status_t exit_value;

	wait_for_thread (thread->hdl, &exit_value);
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

	if (namelen > B_OS_NAME_LENGTH - 1) {
		if (P_UNLIKELY ((thr_name = p_malloc0 (namelen + 1)) == NULL)) {
			P_ERROR ("PUThread::p_uthread_set_name_internal: failed to allocate memory");
			return;
		}

		memcpy (thr_name, thread->base.name, B_OS_NAME_LENGTH - 1);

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
	snooze ((bigtime_t) 0);
}

P_LIB_API pboolean
p_uthread_set_priority (PUThread *thread, PUThreadPriority prio)
{
	if (P_UNLIKELY (thread == NULL))
		return FALSE;

	if (set_thread_priority (thread->hdl, pp_uthread_get_beos_priority (prio)) < B_OK) {
		P_ERROR ("PUThread::p_uthread_set_priority: set_thread_priority() failed");
		return FALSE;
	}

	thread->base.prio = prio;

	return TRUE;
}

P_LIB_API P_HANDLE
p_uthread_current_id (void)
{
	return (P_HANDLE) ((psize) find_thread (NULL));
}
