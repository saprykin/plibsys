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

#include "pcondvariable.h"
#include "pmem.h"
#include "pmutex.h"
#include "puthread.h"
#include "puthread-private.h"

#include <setjmp.h>
#include <stdlib.h>

#include <proto/exec.h>
#include <proto/dos.h>

#define PUTHREAD_AMIGA_MIN_STACK 524288

typedef struct PUThreadInfo_ {
	struct PUThreadInfo_ *next;
	pint		      id;
	struct Task	     *task;
	jmp_buf		      jmpbuf;
	ppointer	      tls_state;
	pboolean	      is_managed;
	pboolean	      has_id;
} PUThreadInfo;

struct PUThread_ {
	PUThreadBase   base;
	PUThreadFunc   proxy;
	PCondVariable *join_cond;
	struct Task   *task;
	pboolean       finished;
};

static PMutex	    *pp_uthread_glob_mutex = NULL;
static PUThreadInfo *pp_uthread_list	   = NULL;
static pint	     pp_uthread_last_id	   = 0;

static pint	     pp_uthread_get_amiga_priority (PUThreadPriority prio);
static pint	     pp_uthread_find_next_id (void);
static PUThreadInfo *pp_uthread_find_thread_info (const struct Task *task);
static PUThreadInfo *pp_uthread_find_or_create_thread_info (struct Task *task, PUThreadInfo **unused_out);
static void	     pp_uthread_unlink_thread_info (PUThreadInfo *target);
static pint	     pp_uthread_amiga_proxy (void);

static pint
pp_uthread_get_amiga_priority (PUThreadPriority prio)
{
	/* Priority limit is [-128, 127] */

	switch (prio) {
	case P_UTHREAD_PRIORITY_INHERIT:
		return 0;
	case P_UTHREAD_PRIORITY_IDLE:
		return -128;
	case P_UTHREAD_PRIORITY_LOWEST:
		return -50;
	case P_UTHREAD_PRIORITY_LOW:
		return -25;
	case P_UTHREAD_PRIORITY_NORMAL:
		return 0;
	case P_UTHREAD_PRIORITY_HIGH:
		return 25;
	case P_UTHREAD_PRIORITY_HIGHEST:
		return 50;
	case P_UTHREAD_PRIORITY_TIMECRITICAL:
		return 127;
	default:
		return 0;
	}
}

/* Must be used only inside a protected critical region */

static pint
pp_uthread_find_next_id (void)
{
	const PUThreadInfo *thread_info;
	pboolean	    have_dup;
	pboolean	    was_found  = FALSE;
	pint		    cur_id     = pp_uthread_last_id;
	pint		    of_counter = 0;

	while (was_found == FALSE && of_counter < 2) {
		have_dup = FALSE;
		cur_id	 = (cur_id == P_MAXINT32) ? 0 : cur_id + 1;

		if (cur_id == 0)
			++of_counter;

		for (thread_info = pp_uthread_list; thread_info != NULL; thread_info = thread_info->next) {
			if (thread_info->id == cur_id) {
				have_dup = TRUE;
				break;
			}
		}

		if (have_dup == FALSE)
			was_found = TRUE;
	}

	if (P_UNLIKELY (of_counter == 2))
		return -1;

	pp_uthread_last_id = cur_id;

	return cur_id;
}

/* Must be used only inside a protected critical region */

static PUThreadInfo *
pp_uthread_find_thread_info (const struct Task *task)
{
	PUThreadInfo *thread_info;

	for (thread_info = pp_uthread_list; thread_info != NULL; thread_info = thread_info->next) {
		if (thread_info->task == task)
			return thread_info;
	}

	return NULL;
}

/* Must be called and returns with pp_uthread_glob_mutex locked */

static PUThreadInfo *
pp_uthread_find_or_create_thread_info (struct Task *task, PUThreadInfo **unused_out)
{
	PUThreadInfo *thread_info;
	PUThreadInfo *candidate;
	pint	      task_id;

	thread_info = pp_uthread_find_thread_info (task);

	if (thread_info != NULL)
		return thread_info;

	p_mutex_unlock (pp_uthread_glob_mutex);

	candidate = p_malloc0 (sizeof (PUThreadInfo));

	p_mutex_lock (pp_uthread_glob_mutex);

	thread_info = pp_uthread_find_thread_info (task);

	if (thread_info != NULL) {
		*unused_out = candidate;
		return thread_info;
	}

	if (P_UNLIKELY (candidate == NULL)) {
		P_ERROR ("PUThread::pp_uthread_find_or_create_thread_info: failed to allocate memory");
		return NULL;
	}

	task_id = pp_uthread_find_next_id ();

	if (P_UNLIKELY (task_id == -1)) {
		*unused_out = candidate;
		P_ERROR ("PUThread::pp_uthread_find_or_create_thread_info: no free thread slots left");
		return NULL;
	}

	candidate->id	      = task_id;
	candidate->task	      = task;
	candidate->tls_state  = NULL;
	candidate->is_managed = FALSE;
	candidate->has_id     = FALSE;
	candidate->next	      = pp_uthread_list;
	pp_uthread_list	      = candidate;

	return candidate;
}

/* Must be used only inside a protected critical region */

static void
pp_uthread_unlink_thread_info (PUThreadInfo *target)
{
	PUThreadInfo **link = &pp_uthread_list;

	while (*link != NULL) {
		if (*link == target) {
			*link	     = target->next;
			target->next = NULL;
			return;
		}

		link = &(*link)->next;
	}
}

static pint
pp_uthread_amiga_proxy (void)
{
	PUThread     *thread;
	PUThreadInfo *thread_info;
	struct Task  *task;

	/* Wait for outer routine to finish data initialization */

	p_mutex_lock (pp_uthread_glob_mutex);

	task	    = IExec->FindTask (NULL);
	thread	    = (PUThread *) (task->tc_UserData);
	thread_info = pp_uthread_find_thread_info (task);

	p_mutex_unlock (pp_uthread_glob_mutex);

	IExec->SetTaskPri (task, pp_uthread_get_amiga_priority (thread->base.prio));

	if (!setjmp (thread_info->jmpbuf))
		thread->proxy (thread);

	/* Clean up managed TLS values and free thread info outside pp_uthread_glob_mutex */

	p_uthread_tls_cb_managed_exit ();

	p_mutex_lock (pp_uthread_glob_mutex);
	pp_uthread_unlink_thread_info (thread_info);
	p_mutex_unlock (pp_uthread_glob_mutex);

	p_free (thread_info);

	p_mutex_lock (pp_uthread_glob_mutex);
	thread->finished = TRUE;
	p_mutex_unlock (pp_uthread_glob_mutex);

	/* Signal possible waiter while thread is still alive */

	p_cond_variable_broadcast (thread->join_cond);
	p_uthread_worker_finish (thread);

	return 0;
}

pboolean
p_uthread_init_internal (void)
{
	if (P_LIKELY (pp_uthread_glob_mutex == NULL)) {
		pp_uthread_glob_mutex = p_mutex_new ();

		if (P_UNLIKELY (pp_uthread_glob_mutex == NULL)) {
			P_ERROR ("PUThread::p_uthread_init_internal: failed to allocate mutex");
			return FALSE;
		}

		pp_uthread_list	   = NULL;
		pp_uthread_last_id = 0;
	}

	return TRUE;
}

void
p_uthread_shutdown_internal (void)
{
	PMutex	     *mutex;
	PUThreadInfo *list;
	PUThreadInfo *next;

	if (P_UNLIKELY (pp_uthread_glob_mutex == NULL))
		return;

	p_mutex_lock (pp_uthread_glob_mutex);

	list		= pp_uthread_list;
	pp_uthread_list = NULL;

	p_mutex_unlock (pp_uthread_glob_mutex);

	mutex		      = pp_uthread_glob_mutex;
	pp_uthread_glob_mutex = NULL;
	p_mutex_free (mutex);

	while (list != NULL) {
		next = list->next;
		p_free (list);
		list = next;
	}
}

ppointer
p_uthread_tls_root_get (void)
{
	PUThreadInfo *thread_info;
	ppointer      value = NULL;

	if (P_UNLIKELY (pp_uthread_glob_mutex == NULL))
		return p_uthread_tls_root_error ();

	p_mutex_lock (pp_uthread_glob_mutex);

	thread_info = pp_uthread_find_thread_info (IExec->FindTask (NULL));

	if (P_LIKELY (thread_info != NULL))
		value = thread_info->tls_state;

	p_mutex_unlock (pp_uthread_glob_mutex);

	return value;
}

pboolean
p_uthread_tls_root_set (ppointer value)
{
	PUThreadInfo *thread_info;
	PUThreadInfo *unused  = NULL;
	PUThreadInfo *to_free = NULL;
	pboolean      ret     = FALSE;

	if (P_UNLIKELY (pp_uthread_glob_mutex == NULL))
		return FALSE;

	if (value != NULL) {
		p_mutex_lock (pp_uthread_glob_mutex);

		thread_info = pp_uthread_find_or_create_thread_info (IExec->FindTask (NULL), &unused);

		if (P_LIKELY (thread_info != NULL)) {
			thread_info->tls_state = value;
			ret		       = TRUE;
		}

		p_mutex_unlock (pp_uthread_glob_mutex);

		p_free (unused);

		return ret;
	}

	p_mutex_lock (pp_uthread_glob_mutex);

	thread_info = pp_uthread_find_thread_info (IExec->FindTask (NULL));

	if (thread_info != NULL) {
		thread_info->tls_state = NULL;

		if (thread_info->is_managed == FALSE && thread_info->has_id == FALSE) {
			pp_uthread_unlink_thread_info (thread_info);
			to_free = thread_info;
		}
	}

	p_mutex_unlock (pp_uthread_glob_mutex);

	p_free (to_free);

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

void
p_uthread_free_internal (PUThread *thread)
{
	p_cond_variable_free (thread->join_cond);
	p_free (thread);
}

PUThread *
p_uthread_create_internal (PUThreadFunc func, pboolean joinable, PUThreadPriority prio, psize stack_size)
{
	PUThread     *ret;
	PUThreadInfo *thread_info;
	struct Task  *task;
	pint	      task_id;

	if (P_UNLIKELY ((ret = p_malloc0 (sizeof (PUThread))) == NULL)) {
		P_ERROR ("PUThread::p_uthread_create_internal: failed to allocate memory");
		return NULL;
	}

	if (P_UNLIKELY ((ret->join_cond = p_cond_variable_new ()) == NULL)) {
		P_ERROR ("PUThread::p_uthread_create_internal: failed to allocate condvar");
		p_uthread_free_internal (ret);
		return NULL;
	}

	if (P_UNLIKELY ((thread_info = p_malloc0 (sizeof (PUThreadInfo))) == NULL)) {
		P_ERROR ("PUThread::p_uthread_create_internal: failed to allocate memory (2)");
		p_uthread_free_internal (ret);
		return NULL;
	}

	p_mutex_lock (pp_uthread_glob_mutex);

	task_id = pp_uthread_find_next_id ();

	if (P_UNLIKELY (task_id == -1)) {
		p_mutex_unlock (pp_uthread_glob_mutex);
		P_ERROR ("PUThread::p_uthread_create_internal: no free thread slots left");
		p_uthread_free_internal (ret);
		p_free (thread_info);
		return NULL;
	}

	ret->proxy	   = func;
	ret->base.prio	   = prio;
	ret->base.joinable = joinable;

	if (stack_size < PUTHREAD_AMIGA_MIN_STACK)
		stack_size = PUTHREAD_AMIGA_MIN_STACK;

	task = (struct Task *) IDOS->CreateNewProcTags (NP_Entry,
							pp_uthread_amiga_proxy,
							NP_StackSize,
							stack_size,
							NP_UserData,
							ret,
							NP_Child,
							TRUE,
							TAG_END);

	if (P_UNLIKELY (task == NULL)) {
		p_mutex_unlock (pp_uthread_glob_mutex);
		P_ERROR ("PUThread::p_uthread_create_internal: CreateTaskTags() failed");
		p_uthread_free_internal (ret);
		p_free (thread_info);
		return NULL;
	}

	thread_info->task	= task;
	thread_info->id		= task_id;
	thread_info->tls_state	= NULL;
	thread_info->is_managed = TRUE;
	thread_info->has_id	= FALSE;
	thread_info->next	= pp_uthread_list;

	pp_uthread_list = thread_info;

	ret->task = task;

	p_mutex_unlock (pp_uthread_glob_mutex);

	return ret;
}

void
p_uthread_exit_internal (void)
{
	PUThreadInfo *thread_info;

	p_mutex_lock (pp_uthread_glob_mutex);

	thread_info = pp_uthread_find_thread_info (IExec->FindTask (NULL));

	p_mutex_unlock (pp_uthread_glob_mutex);

	if (P_UNLIKELY (thread_info == NULL)) {
		P_WARNING ("PUThread::p_uthread_exit_internal: trying to exit from foreign thread");
		return;
	}

	longjmp (thread_info->jmpbuf, 1);
}

void
p_uthread_wait_internal (PUThread *thread)
{
	if (P_UNLIKELY (pp_uthread_glob_mutex == NULL))
		return;

	p_mutex_lock (pp_uthread_glob_mutex);

	while (thread->finished == FALSE) {
		if (P_UNLIKELY (p_cond_variable_wait (thread->join_cond, pp_uthread_glob_mutex) == FALSE)) {
			p_mutex_unlock (pp_uthread_glob_mutex);
			p_uthread_yield ();
			p_mutex_lock (pp_uthread_glob_mutex);
		}
	}

	p_mutex_unlock (pp_uthread_glob_mutex);
}

void
p_uthread_set_name_internal (PUThread *thread)
{
	struct Task *task = thread->task;

	task->tc_Node.ln_Name = thread->base.name;
}

P_LIB_API void
p_uthread_yield (void)
{
	BYTE	     old_prio;
	struct Task *task;

	task = IExec->FindTask (NULL);

	old_prio = IExec->SetTaskPri (task, -10);
	IExec->SetTaskPri (task, old_prio);
}

P_LIB_API pboolean
p_uthread_set_priority (PUThread *thread, PUThreadPriority prio)
{
	if (P_UNLIKELY (thread == NULL))
		return FALSE;

	IExec->SetTaskPri (thread->task, pp_uthread_get_amiga_priority (prio));

	thread->base.prio = prio;
	return TRUE;
}

P_LIB_API P_HANDLE
p_uthread_current_id (void)
{
	PUThreadInfo *thread_info;
	PUThreadInfo *unused = NULL;
	pint	      id     = 0;
	pboolean      found  = FALSE;

	if (P_UNLIKELY (pp_uthread_glob_mutex == NULL))
		return (P_HANDLE) NULL;

	p_mutex_lock (pp_uthread_glob_mutex);

	thread_info = pp_uthread_find_or_create_thread_info (IExec->FindTask (NULL), &unused);

	if (P_LIKELY (thread_info != NULL)) {
		thread_info->has_id = TRUE;
		id		    = thread_info->id;
		found		    = TRUE;
	}

	p_mutex_unlock (pp_uthread_glob_mutex);

	p_free (unused);

	if (P_UNLIKELY (found == FALSE))
		P_WARNING ("PUThread::p_uthread_current_id: failed to integrate foreign thread");

	return (found == FALSE) ? (P_HANDLE) NULL : (P_HANDLE) ((psize) id);
}
