/*
 * The MIT License
 *
 * Copyright (C) 2010-2026 Alexander Saprykin <saprykin.spb@gmail.com>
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
#include <thread.h>

#ifdef P_OS_UNIXWARE
#  define PLIBSYS_THREAD_MIN_PRIO 0
#  define PLIBSYS_THREAD_MAX_PRIO 126
#else
#  define PLIBSYS_THREAD_MIN_PRIO 0
#  define PLIBSYS_THREAD_MAX_PRIO 127
#endif

typedef thread_t puthread_hdl;

struct PUThread_ {
	PUThreadBase base;
	puthread_hdl hdl;
};

static thread_key_t pp_uthread_tls_root_key;
static pboolean	    pp_uthread_tls_root_inited = FALSE;

static pint pp_uthread_get_unix_priority (PUThreadPriority prio);

static pint
pp_uthread_get_unix_priority (PUThreadPriority prio)
{
	pint lowBound;
	pint upperBound;

	lowBound   = (pint) P_UTHREAD_PRIORITY_IDLE;
	upperBound = (pint) P_UTHREAD_PRIORITY_TIMECRITICAL;

	return ((pint) prio - lowBound) * (PLIBSYS_THREAD_MAX_PRIO - PLIBSYS_THREAD_MIN_PRIO) / upperBound +
	       PLIBSYS_THREAD_MIN_PRIO;
}

pboolean
p_uthread_init_internal (void)
{
	if (P_LIKELY (pp_uthread_tls_root_inited == FALSE)) {
		if (P_UNLIKELY (thr_keycreate (&pp_uthread_tls_root_key, p_uthread_tls_cb_native_dtor) != 0)) {
			P_ERROR ("PUThread::p_uthread_init_internal: thr_keycreate() failed");
			return FALSE;
		}

		pp_uthread_tls_root_inited = TRUE;
	}

	return TRUE;
}

void
p_uthread_shutdown_internal (void)
{
#ifdef PLIBSYS_HAS_THR_KEYDELETE
	if (P_LIKELY (pp_uthread_tls_root_inited == TRUE)) {
		if (P_UNLIKELY (thr_keydelete (pp_uthread_tls_root_key) != 0))
			P_ERROR ("PUThread::p_uthread_shutdown_internal: thr_keydelete() failed");
		else
			pp_uthread_tls_root_inited = FALSE;
	}
#endif
}

ppointer
p_uthread_tls_root_get (void)
{
	ppointer value = NULL;

	if (P_UNLIKELY (pp_uthread_tls_root_inited == FALSE))
		return p_uthread_tls_root_error ();

	if (P_UNLIKELY (thr_getspecific (pp_uthread_tls_root_key, &value) != 0))
		return p_uthread_tls_root_error ();

	return value;
}

pboolean
p_uthread_tls_root_set (ppointer value)
{
	if (P_UNLIKELY (pp_uthread_tls_root_inited == FALSE))
		return FALSE;

	return (thr_setspecific (pp_uthread_tls_root_key, value) == 0) ? TRUE : FALSE;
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
	pint32	  flags;
	psize	  min_stack;

	if (P_UNLIKELY ((ret = p_malloc0 (sizeof (PUThread))) == NULL)) {
		P_ERROR ("PUThread::p_uthread_create_internal: failed to allocate memory");
		return NULL;
	}

	if (stack_size > 0) {
#ifdef P_OS_UNIXWARE
		min_stack = thr_minstack ();
#else
		min_stack = thr_min_stack ();
#endif

		if (P_UNLIKELY (stack_size < min_stack))
			stack_size = min_stack;
	}

	flags = THR_SUSPENDED;
	flags |= joinable ? 0 : THR_DETACHED;

	if (P_UNLIKELY (thr_create (NULL, stack_size, func, ret, flags, &ret->hdl) != 0)) {
		P_ERROR ("PUThread::p_uthread_create_internal: thr_create() failed");
		p_free (ret);
		return NULL;
	}

	if (P_UNLIKELY (thr_setprio (ret->hdl, pp_uthread_get_unix_priority (prio)) != 0))
		P_WARNING ("PUThread::p_uthread_create_internal: thr_setprio() failed");

	if (P_UNLIKELY (thr_continue (ret->hdl) != 0)) {
		P_ERROR ("PUThread::p_uthread_create_internal: thr_continue() failed");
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
	thr_exit (P_INT_TO_POINTER (0));
}

void
p_uthread_wait_internal (PUThread *thread)
{
	if (P_UNLIKELY (thr_join (thread->hdl, NULL, NULL) != 0))
		P_ERROR ("PUThread::p_uthread_wait_internal: thr_join() failed");
}

void
p_uthread_set_name_internal (PUThread *thread)
{
	P_UNUSED (thread);
}

void
p_uthread_free_internal (PUThread *thread)
{
	p_free (thread);
}

P_LIB_API void
p_uthread_yield (void)
{
	thr_yield ();
}

P_LIB_API pboolean
p_uthread_set_priority (PUThread *thread, PUThreadPriority prio)
{
	if (P_UNLIKELY (thread == NULL))
		return FALSE;

	if (P_UNLIKELY (thr_setprio (thread->hdl, pp_uthread_get_unix_priority (prio)) != 0)) {
		P_WARNING ("PUThread::p_uthread_set_priority: thr_setprio() failed");
		return FALSE;
	}

	thread->base.prio = prio;

	return TRUE;
}

P_LIB_API P_HANDLE
p_uthread_current_id (void)
{
	return (P_HANDLE) ((psize) thr_self ());
}
