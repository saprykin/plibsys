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
#include <pthread.h>
#include <time.h>

/* On some OS like OpenBSD it must follow <pthread.h> */
#ifdef PLIBSYS_NEED_PTHREAD_NP_H
#  include <pthread_np.h>
#endif

#ifdef PLIBSYS_HAS_POSIX_SCHEDULING
#  ifndef P_OS_VMS
#    include <sched.h>
#  endif
#endif

#ifdef PLIBSYS_HAS_PTHREAD_PRCTL
#  include <sys/prctl.h>
#  include <linux/prctl.h>
#endif

#ifdef P_OS_QNX6
#  include <sys/neutrino.h>
#endif

#ifdef P_OS_HAIKU
#  include <kernel/OS.h>
int pthread_setname_np (pthread_t thread, const char *name);
#endif

/* Some systems without native pthreads may lack some of the constants,
 * leave them zero as we are not going to use them anyway */

#ifndef PTHREAD_CREATE_JOINABLE
#  define PTHREAD_CREATE_JOINABLE	0
#endif

#ifndef PTHREAD_CREATE_DETACHED
#  define PTHREAD_CREATE_DETACHED	0
#endif

#ifdef PLIBSYS_HAS_POSIX_SCHEDULING
#  ifndef PTHREAD_INHERIT_SCHED
#    define PTHREAD_INHERIT_SCHED	0
#  endif

#  ifndef PTHREAD_EXPLICIT_SCHED
#    define PTHREAD_EXPLICIT_SCHED	0
#  endif

/* Old Linux kernels may lack a definition */
#  if defined (P_OS_LINUX) && !defined (SCHED_IDLE)
#    define SCHED_IDLE 5
#  endif
#endif

/* Max length of a thead name */
#if defined(P_OS_LINUX)
#  define PUTHREAD_MAX_NAME		16
#elif defined(P_OS_NETBSD)
#  define PUTHREAD_MAX_NAME		PTHREAD_MAX_NAMELEN_NP
#elif defined(P_OS_DRAGONFLY)
#  define PUTHREAD_MAX_NAME		16
#elif defined(P_OS_SOLARIS)
#  define PUTHREAD_MAX_NAME		32
#elif defined(P_OS_TRU64)
#  define PUTHREAD_MAX_NAME		32
#elif defined(P_OS_VMS)
#  define PUTHREAD_MAX_NAME		32
#elif defined(P_OS_QNX6)
#  define PUTHREAD_MAX_NAME		_NTO_THREAD_NAME_MAX
#elif defined(P_OS_HAIKU)
#  define PUTHREAD_MAX_NAME		32
#endif

typedef pthread_t puthread_hdl;

struct PUThread_ {
	PUThreadBase base;
	puthread_hdl hdl;
};

static pthread_key_t pp_uthread_tls_root_key;
static pboolean	     pp_uthread_tls_root_inited = FALSE;

#ifdef PLIBSYS_HAS_POSIX_SCHEDULING
static pboolean pp_uthread_get_unix_priority (PUThreadPriority prio, int *sched_policy, int *sched_priority);
#endif

#ifdef PLIBSYS_HAS_POSIX_SCHEDULING
static pboolean
pp_uthread_get_unix_priority (PUThreadPriority prio, int *sched_policy, int *sched_priority)
{
	pint lowBound;
	pint upperBound;
	pint prio_min;
	pint prio_max;
	pint native_prio;

#  ifdef SCHED_IDLE
	if (prio == P_UTHREAD_PRIORITY_IDLE) {
		*sched_policy	= SCHED_IDLE;
		*sched_priority = 0;
		return TRUE;
	}

	lowBound = (pint) P_UTHREAD_PRIORITY_LOWEST;
#  else
	lowBound = (pint) P_UTHREAD_PRIORITY_IDLE;
#  endif
	upperBound = (pint) P_UTHREAD_PRIORITY_TIMECRITICAL;

	prio_min = sched_get_priority_min (*sched_policy);
	prio_max = sched_get_priority_max (*sched_policy);

	if (P_UNLIKELY (prio_min == -1 || prio_max == -1))
		return FALSE;

	native_prio = ((pint) prio - lowBound) * (prio_max - prio_min) / (upperBound - lowBound) + prio_min;

	if (P_UNLIKELY (native_prio > prio_max))
		native_prio = prio_max;

	if (P_UNLIKELY (native_prio < prio_min))
		native_prio = prio_min;

	*sched_priority = native_prio;

	return TRUE;
}
#endif

pboolean
p_uthread_init_internal (void)
{
	if (P_LIKELY (pp_uthread_tls_root_inited == FALSE)) {
		if (P_UNLIKELY (pthread_key_create (&pp_uthread_tls_root_key, p_uthread_tls_cb_native_dtor) != 0)) {
			P_ERROR ("PUThread::p_uthread_init_internal: pthread_key_create() failed");
			return FALSE;
		}

		pp_uthread_tls_root_inited = TRUE;
	}

	return TRUE;
}

void
p_uthread_shutdown_internal (void)
{
#ifdef PLIBSYS_HAS_PTHREAD_KEY_DELETE
	if (P_LIKELY (pp_uthread_tls_root_inited == TRUE)) {
		if (P_UNLIKELY (pthread_key_delete (pp_uthread_tls_root_key) != 0))
			P_ERROR ("PUThread::p_uthread_shutdown_internal: pthread_key_delete() failed");
		else
			pp_uthread_tls_root_inited = FALSE;
	}
#endif
}

ppointer
p_uthread_tls_root_get (void)
{
#ifdef PLIBSYS_HAS_PTHREAD_GETSPECIFIC_2ARGS
	ppointer value = NULL;
#endif

	if (P_UNLIKELY (pp_uthread_tls_root_inited == FALSE))
		return p_uthread_tls_root_error ();

#ifdef PLIBSYS_HAS_PTHREAD_GETSPECIFIC_2ARGS
	if (P_UNLIKELY (pthread_getspecific (pp_uthread_tls_root_key, &value) != 0))
		return p_uthread_tls_root_error ();

	return value;
#else
	return pthread_getspecific (pp_uthread_tls_root_key);
#endif
}

pboolean
p_uthread_tls_root_set (ppointer value)
{
	if (P_UNLIKELY (pp_uthread_tls_root_inited == FALSE))
		return FALSE;

	return (pthread_setspecific (pp_uthread_tls_root_key, value) == 0) ? TRUE : FALSE;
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
	PUThread      *ret;
	pthread_attr_t attr;
	pint	       create_code;
#ifdef PLIBSYS_HAS_POSIX_SCHEDULING
	struct sched_param sched;
	pint		   native_prio;
	pint		   sched_policy;
#endif

#if defined (PLIBSYS_HAS_POSIX_STACKSIZE) && defined (_SC_THREAD_STACK_MIN)
	plong min_stack;
#endif

	if (P_UNLIKELY ((ret = p_malloc0 (sizeof (PUThread))) == NULL)) {
		P_ERROR ("PUThread::p_uthread_create_internal: failed to allocate memory");
		return NULL;
	}

	ret->base.joinable = joinable;

	if (P_UNLIKELY (pthread_attr_init (&attr) != 0)) {
		P_ERROR ("PUThread::p_uthread_create_internal: pthread_attr_init() failed");
		p_free (ret);
		return NULL;
	}

	if (P_UNLIKELY (
		    pthread_attr_setdetachstate (&attr, joinable ? PTHREAD_CREATE_JOINABLE : PTHREAD_CREATE_DETACHED) !=
		    0)) {
		P_ERROR ("PUThread::p_uthread_create_internal: pthread_attr_setdetachstate() failed");
		pthread_attr_destroy (&attr);
		p_free (ret);
		return NULL;
	}

#ifdef PLIBSYS_HAS_POSIX_SCHEDULING
	if (prio == P_UTHREAD_PRIORITY_INHERIT) {
		if (P_UNLIKELY (pthread_attr_setinheritsched (&attr, PTHREAD_INHERIT_SCHED) != 0))
			P_WARNING ("PUThread::p_uthread_create_internal: pthread_attr_setinheritsched() failed");
	} else {
		if (P_LIKELY (pthread_attr_getschedpolicy (&attr, &sched_policy) == 0)) {
			if (P_LIKELY (pp_uthread_get_unix_priority (prio, &sched_policy, &native_prio) == TRUE)) {
				memset (&sched, 0, sizeof (sched));
				sched.sched_priority = native_prio;

				if (P_LIKELY (pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED) != 0 ||
					      pthread_attr_setschedpolicy (&attr, sched_policy) != 0 ||
					      pthread_attr_setschedparam (&attr, &sched) != 0))
					P_WARNING ("PUThread::p_uthread_create_internal: failed to set priority");
			} else
				P_WARNING (
					"PUThread::p_uthread_create_internal: pp_uthread_get_unix_priority() failed");
		} else
			P_WARNING ("PUThread::p_uthread_create_internal: pthread_attr_getschedpolicy() failed");
	}
#endif

#ifdef PLIBSYS_HAS_POSIX_STACKSIZE
#  ifdef _SC_THREAD_STACK_MIN
	if (stack_size > 0) {
		min_stack = (plong) sysconf (_SC_THREAD_STACK_MIN);

		if (P_LIKELY (min_stack > 0)) {
			if (P_UNLIKELY (stack_size < (psize) min_stack))
				stack_size = (psize) min_stack;
		} else
			P_WARNING ("PUThread::p_uthread_create_internal: sysconf() with _SC_THREAD_STACK_MIN failed");

		if (P_UNLIKELY (pthread_attr_setstacksize (&attr, stack_size) != 0))
			P_WARNING ("PUThread::p_uthread_create_internal: pthread_attr_setstacksize() failed");
	}
#  endif
#endif

	create_code = pthread_create (&ret->hdl, &attr, func, ret);

#ifdef EPERM
	if (create_code == EPERM) {
#  ifdef PLIBSYS_HAS_POSIX_SCHEDULING
		pthread_attr_setinheritsched (&attr, PTHREAD_INHERIT_SCHED);
#  endif
		create_code = pthread_create (&ret->hdl, &attr, func, ret);
	}
#endif

	if (P_UNLIKELY (create_code != 0)) {
		P_ERROR ("PUThread::p_uthread_create_internal: pthread_create() failed");
		pthread_attr_destroy (&attr);
		p_free (ret);
		return NULL;
	}

	ret->base.prio = prio;
	pthread_attr_destroy (&attr);

	return ret;
}

void
p_uthread_exit_internal (void)
{
	pthread_exit (P_INT_TO_POINTER (0));
}

void
p_uthread_wait_internal (PUThread *thread)
{
	if (P_UNLIKELY (pthread_join (thread->hdl, NULL) != 0))
		P_ERROR ("PUThread::p_uthread_wait_internal: pthread_join() failed");
}

void
p_uthread_set_name_internal (PUThread *thread)
{
	pchar	*thr_name = NULL;
	pint	 res	  = 0;
	pboolean is_alloc = FALSE;
#ifdef PUTHREAD_MAX_NAME
	psize namelen = 0;
#endif

	thr_name = thread->base.name;

#ifdef PUTHREAD_MAX_NAME
	namelen = strlen (thr_name);

	if (namelen > PUTHREAD_MAX_NAME - 1) {
		if (P_UNLIKELY ((thr_name = p_malloc0 (namelen + 1)) == NULL)) {
			P_ERROR ("PUThread::p_uthread_set_name_internal: failed to allocate memory");
			return;
		}

		memcpy (thr_name, thread->base.name, PUTHREAD_MAX_NAME - 1);

		is_alloc = TRUE;
	}
#endif

#if defined(PLIBSYS_HAS_PTHREAD_SETNAME)
#  if defined(P_OS_MAC)
	if (thread->hdl != pthread_self ())
		P_WARNING ("PUThread::p_uthread_set_name_internal: only calling thread is supported in macOS");
	else
		res = pthread_setname_np (thr_name);
#  elif defined(P_OS_NETBSD)
	res = pthread_setname_np (thread->hdl, "%s", thr_name);
#  elif defined(P_OS_TRU64) || defined(P_OS_VMS)
	res = pthread_setname_np (thread->hdl, thr_name, 0);
#  else
	res = pthread_setname_np (thread->hdl, thr_name);
#  endif
#elif defined(PLIBSYS_HAS_PTHREAD_SET_NAME)
	pthread_set_name_np (thread->hdl, thr_name);
#elif defined(PLIBSYS_HAS_PTHREAD_PRCTL)
	if (thread->hdl != pthread_self ())
		P_WARNING ("PUThread::p_uthread_set_name_internal: prctl() can be used on calling thread only");
	else
		res = prctl (PR_SET_NAME, thr_name, NULL, NULL, NULL);
#elif defined(P_OS_HAIKU)
	res = rename_thread (find_thread (NULL), thr_name);
#endif

	if (is_alloc == TRUE)
		p_free (thr_name);

	if (res != 0)
		P_WARNING ("PUThread::p_uthread_set_name_internal: failed to set thread system name");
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
#ifdef PLIBSYS_HAS_POSIX_SCHEDULING
	struct sched_param sched;
	pint		   policy;
	pint		   native_prio;
#endif

	if (P_UNLIKELY (thread == NULL))
		return FALSE;

#ifdef PLIBSYS_HAS_POSIX_SCHEDULING
	if (P_UNLIKELY (pthread_getschedparam (thread->hdl, &policy, &sched) != 0)) {
		P_ERROR ("PUThread::p_uthread_set_priority: pthread_getschedparam() failed");
		return FALSE;
	}

	if (P_UNLIKELY (pp_uthread_get_unix_priority (prio, &policy, &native_prio) == FALSE)) {
		P_ERROR ("PUThread::p_uthread_set_priority: pp_uthread_get_unix_priority() failed");
		return FALSE;
	}

	memset (&sched, 0, sizeof (sched));
	sched.sched_priority = native_prio;

	if (P_UNLIKELY (pthread_setschedparam (thread->hdl, policy, &sched) != 0)) {
		P_ERROR ("PUThread::p_uthread_set_priority: pthread_setschedparam() failed");
		return FALSE;
	}
#endif

	thread->base.prio = prio;
	return TRUE;
}

P_LIB_API P_HANDLE
p_uthread_current_id (void)
{
	return (P_HANDLE) ((psize) pthread_self ());
}
