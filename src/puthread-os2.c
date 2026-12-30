/*
 * The MIT License
 *
 * Copyright (C) 2017-2026 Alexander Saprykin <saprykin.spb@gmail.com>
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

#define INCL_DOSPROCESS
#define INCL_DOSERRORS
#include <os2.h>
#include <process.h>

#ifdef P_DEBUG
#  undef P_DEBUG
#endif

#include "pmem.h"
#include "puthread.h"
#include "puthread-private.h"

#include <stdlib.h>

typedef TID puthread_hdl;

struct PUThread_ {
	PUThreadBase base;
	puthread_hdl hdl;
	PUThreadFunc proxy;
};

static PULONG pp_uthread_tls_root_slot = NULL;

static void pp_uthread_get_os2_priority (PUThreadPriority prio, PULONG thr_class, PLONG thr_level);
static void pp_uthread_os2_proxy (ppointer data);

static void
pp_uthread_get_os2_priority (PUThreadPriority prio, PULONG thr_class, PLONG thr_level)
{
	switch (prio) {
	case P_UTHREAD_PRIORITY_INHERIT: {
		APIRET ulrc;
		PTIB   ptib = NULL;

		if (P_UNLIKELY (DosGetInfoBlocks (&ptib, NULL) != NO_ERROR)) {
			P_WARNING ("PUThread::pp_uthread_get_os2_priority: DosGetInfoBlocks() failed");
			*thr_class = PRTYC_REGULAR;
			*thr_level = 0;
		} else {
			*thr_class = ((ptib->tib_ptib2->tib2_ulpri) >> 8) & 0x00FF;
			*thr_level = (ptib->tib_ptib2->tib2_ulpri) & 0x001F;
		}

		return;
	}
	case P_UTHREAD_PRIORITY_IDLE: {
		*thr_class = PRTYC_IDLETIME;
		*thr_level = 0;

		return;
	}
	case P_UTHREAD_PRIORITY_LOWEST: {
		*thr_class = PRTYC_REGULAR;
		*thr_level = PRTYD_MINIMUM;

		return;
	}
	case P_UTHREAD_PRIORITY_LOW: {
		*thr_class = PRTYC_REGULAR;
		*thr_level = PRTYD_MINIMUM / 2;

		return;
	}
	case P_UTHREAD_PRIORITY_NORMAL: {
		*thr_class = PRTYC_REGULAR;
		*thr_level = 0;

		return;
	}
	case P_UTHREAD_PRIORITY_HIGH: {
		*thr_class = PRTYC_REGULAR;
		*thr_level = PRTYD_MAXIMUM / 2;

		return;
	}
	case P_UTHREAD_PRIORITY_HIGHEST: {
		*thr_class = PRTYC_REGULAR;
		*thr_level = PRTYD_MAXIMUM;

		return;
	}
	case P_UTHREAD_PRIORITY_TIMECRITICAL: {
		*thr_class = PRTYC_TIMECRITICAL;
		*thr_level = 0;

		return;
	}
	}
}

static void
pp_uthread_os2_proxy (ppointer data)
{
	PUThread *thread = (PUThread *) data;

	thread->proxy (thread);
	p_uthread_tls_cb_managed_exit ();
	p_uthread_worker_finish (thread);
}

pboolean
p_uthread_init_internal (void)
{
	if (P_LIKELY (pp_uthread_tls_root_slot == NULL)) {
		if (P_UNLIKELY (DosAllocThreadLocalMemory (1, &pp_uthread_tls_root_slot) != NO_ERROR)) {
			P_ERROR ("PUThread::p_uthread_init_internal: DosAllocThreadLocalMemory() failed");
			return FALSE;
		}
	}

	return TRUE;
}

void
p_uthread_shutdown_internal (void)
{
	if (P_LIKELY (pp_uthread_tls_root_slot != NULL)) {
		if (P_UNLIKELY (DosFreeThreadLocalMemory (pp_uthread_tls_root_slot) != NO_ERROR))
			P_ERROR ("PUThread::p_uthread_shutdown_internal: DosFreeThreadLocalMemory() failed");

		pp_uthread_tls_root_slot = NULL;
	}
}

ppointer
p_uthread_tls_root_get (void)
{
	if (P_UNLIKELY (pp_uthread_tls_root_slot == NULL))
		return p_uthread_tls_root_error ();

	return (ppointer) (*pp_uthread_tls_root_slot);
}

pboolean
p_uthread_tls_root_set (ppointer value)
{
	if (P_UNLIKELY (pp_uthread_tls_root_slot == NULL))
		return FALSE;

	*pp_uthread_tls_root_slot = (ULONG) value;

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

	if (P_UNLIKELY ((ret = p_malloc0 (sizeof (PUThread))) == NULL)) {
		P_ERROR ("PUThread::p_uthread_create_internal: failed to allocate memory");
		return NULL;
	}

	ret->base.joinable = joinable;
	ret->proxy	   = func;

	if (P_UNLIKELY (
		    (ret->hdl =
			     _beginthread ((void (*) (void *)) pp_uthread_os2_proxy, NULL, (puint) stack_size, ret)) <=
		    0)) {
		P_ERROR ("PUThread::p_uthread_create_internal: _beginthread() failed");
		p_free (ret);
		return NULL;
	}

	ret->base.prio = P_UTHREAD_PRIORITY_INHERIT;
	p_uthread_set_priority (ret, prio);

	return ret;
}

void
p_uthread_exit_internal (void)
{
	PUThread *thread = p_uthread_tls_cb_managed_exit ();

	if (P_LIKELY (thread != NULL))
		p_uthread_worker_finish (thread);

	_endthread ();
}

void
p_uthread_wait_internal (PUThread *thread)
{
	APIRET ulrc;

	while ((ulrc = DosWaitThread (&thread->hdl, DCWW_WAIT)) == ERROR_INTERRUPT)
		;

	if (P_UNLIKELY (ulrc != NO_ERROR && ulrc != ERROR_INVALID_THREADID))
		P_ERROR ("PUThread::p_uthread_wait_internal: DosWaitThread() failed");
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
	DosSleep (0);
}

P_LIB_API pboolean
p_uthread_set_priority (PUThread *thread, PUThreadPriority prio)
{
	APIRET ulrc;
	PTIB   ptib = NULL;
	LONG   cur_level;
	LONG   new_level;
	ULONG  new_class;

	if (P_UNLIKELY (thread == NULL))
		return FALSE;

	if (P_UNLIKELY (DosGetInfoBlocks (&ptib, NULL) != NO_ERROR)) {
		P_WARNING ("PUThread::p_uthread_set_priority: DosGetInfoBlocks() failed");
		return FALSE;
	}

	cur_level = (ptib->tib_ptib2->tib2_ulpri) & 0x001F;

	pp_uthread_get_os2_priority (prio, &new_class, &new_level);

	if (P_UNLIKELY (DosSetPriority (PRTYS_THREAD, new_class, new_level - cur_level, 0) != NO_ERROR)) {
		P_WARNING ("PUThread::p_uthread_set_priority: DosSetPriority() failed");
		return FALSE;
	}

	thread->base.prio = prio;
	return TRUE;
}

P_LIB_API P_HANDLE
p_uthread_current_id (void)
{
	return (P_HANDLE) (_gettid ());
}
