/*
 * The MIT License
 *
 * Copyright (C) 2013-2026 Alexander Saprykin <saprykin.spb@gmail.com>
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

#include "plibsys.h"
#include "ptestmacros.h"

#include <stdlib.h>

P_TEST_MODULE_INIT ();

static volatile pint free_counter = 0;

extern "C" ppointer  pmem_alloc (psize nbytes)
{
	P_UNUSED (nbytes);
	return (ppointer) NULL;
}

extern "C" ppointer pmem_realloc (ppointer block, psize nbytes)
{
	P_UNUSED (block);
	P_UNUSED (nbytes);
	return (ppointer) NULL;
}

extern "C" void pmem_free (ppointer block)
{
	P_UNUSED (block);
}

extern "C" void free_with_check (ppointer mem)
{
	p_free (mem);
	p_atomic_int_inc (&free_counter);
}

static void count_dtor (ppointer val)
{
	p_atomic_int_inc ((volatile pint *) val);
}

static ppointer nomem_thread_func (ppointer data)
{
	P_UNUSED (data);

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_nomem_test)
{
	p_libsys_init ();

	PUThreadKey *thread_key = p_uthread_local_new (p_free);
	P_TEST_CHECK (thread_key != NULL);

	PMemVTable vtable;

	vtable.f_free	 = pmem_free;
	vtable.f_malloc	 = pmem_alloc;
	vtable.f_realloc = pmem_realloc;

	P_TEST_CHECK (p_mem_set_vtable (&vtable) == TRUE);

	pint dummy_1 = 0;
	pint dummy_2 = 0;

	P_TEST_CHECK (p_uthread_create (nomem_thread_func, &dummy_1, TRUE, NULL) == NULL);

	P_TEST_CHECK (p_uthread_create_full (nomem_thread_func, &dummy_2, TRUE, P_UTHREAD_PRIORITY_NORMAL, 0, NULL) ==
		      NULL);

	P_TEST_CHECK (p_uthread_current () == NULL);
	P_TEST_CHECK (p_uthread_local_new (NULL) == NULL);

	p_uthread_exit (0);

	p_uthread_set_local (thread_key, PINT_TO_POINTER (10));

	ppointer tls_value = p_uthread_get_local (thread_key);

	if (tls_value != NULL) {
		P_TEST_CHECK (tls_value == PINT_TO_POINTER (10));
		p_uthread_set_local (thread_key, NULL);
	}

	p_uthread_replace_local (thread_key, PINT_TO_POINTER (12));

	tls_value = p_uthread_get_local (thread_key);

	if (tls_value != NULL) {
		P_TEST_CHECK (tls_value == PINT_TO_POINTER (12));
		p_uthread_set_local (thread_key, NULL);
	}

	p_mem_restore_vtable ();

	p_uthread_local_free (thread_key);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

P_TEST_CASE_BEGIN (puthread_bad_input_test)
{
	p_libsys_init ();

	P_TEST_CHECK (p_uthread_create (NULL, NULL, FALSE, NULL) == NULL);
	P_TEST_CHECK (p_uthread_create_full (NULL, NULL, FALSE, P_UTHREAD_PRIORITY_NORMAL, 0, NULL) == NULL);
	P_TEST_CHECK (p_uthread_join (NULL) == -1);
	P_TEST_CHECK (p_uthread_set_priority (NULL, P_UTHREAD_PRIORITY_NORMAL) == FALSE);
	P_TEST_CHECK (p_uthread_get_local (NULL) == NULL);
	p_uthread_set_local (NULL, NULL);
	p_uthread_replace_local (NULL, NULL);
	p_uthread_ref (NULL);
	p_uthread_unref (NULL);
	p_uthread_local_free (NULL);
	p_uthread_exit (0);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct GeneralThreadCtx {
	PUThreadKey   *tls_key;
	volatile pint *is_working;
	P_HANDLE       thread_id;
	PUThread      *thread_obj;
	pint	       wakes;
};

static ppointer test_thread_func (ppointer data)
{
	GeneralThreadCtx *ctx = static_cast<GeneralThreadCtx *> (data);

	ctx->thread_id	= p_uthread_current_id ();
	ctx->thread_obj = p_uthread_current ();

	p_uthread_set_local (ctx->tls_key, (ppointer) p_uthread_current_id ());

	ctx->wakes = 0;

	while (p_atomic_int_get (ctx->is_working) == 1) {
		p_uthread_sleep (10);
		++ctx->wakes;
		p_uthread_yield ();

		if (p_uthread_get_local (ctx->tls_key) != (ppointer) p_uthread_current_id ())
			p_uthread_exit (-1);
	}

	p_uthread_exit (ctx->wakes);

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_general_test)
{
	p_libsys_init ();

	PUThreadKey *tls_key = p_uthread_local_new (NULL);
	P_TEST_CHECK (tls_key != NULL);

	/* There is no guarantee that we wouldn't get one of the IDs
	 * of the finished test threads */

	P_HANDLE	 main_id    = p_uthread_current_id ();
	volatile pint	 is_working = 1;

	GeneralThreadCtx ctx1;
	ctx1.tls_key	= tls_key;
	ctx1.is_working = &is_working;
	ctx1.thread_id	= (P_HANDLE) NULL;
	ctx1.thread_obj = NULL;
	ctx1.wakes	= 0;

	GeneralThreadCtx ctx2;
	ctx2.tls_key	= tls_key;
	ctx2.is_working = &is_working;
	ctx2.thread_id	= (P_HANDLE) NULL;
	ctx2.thread_obj = NULL;
	ctx2.wakes	= 0;

	PUThread *thr1 = p_uthread_create_full (test_thread_func,
						&ctx1,
						TRUE,
						P_UTHREAD_PRIORITY_NORMAL,
						64 * 1024,
						"thread_name");

	PUThread *thr2 = p_uthread_create_full (test_thread_func,
						&ctx2,
						TRUE,
						P_UTHREAD_PRIORITY_NORMAL,
						64 * 1024,
						"very_long_name_for_thread_testing");

	P_TEST_REQUIRE (thr1 != NULL);
	P_TEST_REQUIRE (thr2 != NULL);

	p_uthread_ref (thr1);

	p_uthread_set_priority (thr1, P_UTHREAD_PRIORITY_NORMAL);

	p_uthread_sleep (5000);

	p_atomic_int_set (&is_working, 0);

	P_TEST_CHECK (p_uthread_join (thr1) == ctx1.wakes);
	P_TEST_CHECK (p_uthread_join (thr2) == ctx2.wakes);

	P_TEST_REQUIRE (ctx1.thread_id != ctx2.thread_id);
	P_TEST_CHECK (ctx1.thread_id != main_id && ctx2.thread_id != main_id);

	P_TEST_CHECK (ctx1.thread_obj == thr1);
	P_TEST_CHECK (ctx2.thread_obj == thr2);

	p_uthread_local_free (tls_key);
	p_uthread_unref (thr1);
	p_uthread_unref (thr2);

	p_uthread_unref (thr1);

	PUThread *cur_thr = p_uthread_current ();
	P_TEST_CHECK (cur_thr != NULL);

	P_TEST_CHECK (p_uthread_ideal_count () > 0);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct NonjoinableCtx {
	PMutex	      *mutex;
	PCondVariable *cond;
	pint	       counter;
	pint	       target;
	pboolean       done;
};

static ppointer test_thread_nonjoinable_func (ppointer data)
{
	NonjoinableCtx *ctx = static_cast<NonjoinableCtx *> (data);

	for (pint i = ctx->target; i > 0; --i) {
		p_uthread_sleep (10);
		p_mutex_lock (ctx->mutex);
		++ctx->counter;
		p_mutex_unlock (ctx->mutex);
		p_uthread_yield ();
	}

	p_mutex_lock (ctx->mutex);
	ctx->done = TRUE;
	p_cond_variable_broadcast (ctx->cond);
	p_mutex_unlock (ctx->mutex);

	p_uthread_exit (0);

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_nonjoinable_test)
{
	p_libsys_init ();

	NonjoinableCtx ctx;
	ctx.mutex   = p_mutex_new ();
	ctx.cond    = p_cond_variable_new ();
	ctx.counter = 0;
	ctx.target  = 100;
	ctx.done    = FALSE;

	P_TEST_REQUIRE (ctx.mutex != NULL);
	P_TEST_REQUIRE (ctx.cond != NULL);

	PUThread *thr1 = p_uthread_create (test_thread_nonjoinable_func, &ctx, FALSE, NULL);

	P_TEST_REQUIRE (thr1 != NULL);

	p_uthread_sleep (3000);

	P_TEST_CHECK (p_uthread_join (thr1) == -1);

	p_mutex_lock (ctx.mutex);

	while (ctx.done == FALSE) {
		if (p_cond_variable_wait (ctx.cond, ctx.mutex) == FALSE) {
			p_mutex_unlock (ctx.mutex);
			p_uthread_yield ();
			p_mutex_lock (ctx.mutex);
		}
	}

	P_TEST_CHECK (ctx.counter == ctx.target);
	p_mutex_unlock (ctx.mutex);

	p_uthread_unref (thr1);
	p_cond_variable_free (ctx.cond);
	p_mutex_free (ctx.mutex);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

static void wait_for_stage (volatile pint *stage, pint target)
{
	for (pint i = 0; i < 5000 && p_atomic_int_add (stage, 0) < target; ++i)
		p_uthread_sleep (1);

	P_TEST_REQUIRE (p_atomic_int_add (stage, 0) >= target);
}

struct LifecycleCtx {
	PUThreadKey  *key;
	volatile pint stage;
	volatile pint dtors;
	volatile pint after_exit;
	pint	      exit_code;
	pboolean      use_exit;
	pboolean      wait_for_main;
	pboolean      check_current;
	pboolean      signal_on_dtor;
	pboolean      ran;
	pboolean      current_ok;
};

static void lifecycle_dtor (ppointer val)
{
	LifecycleCtx *ctx = static_cast<LifecycleCtx *> (val);

	p_atomic_int_inc (&ctx->dtors);

	if (ctx->signal_on_dtor == TRUE)
		p_atomic_int_inc (&ctx->stage);
}

static ppointer lifecycle_worker (ppointer data)
{
	LifecycleCtx *ctx = static_cast<LifecycleCtx *> (data);

	ctx->ran = TRUE;

	if (ctx->key != NULL)
		p_uthread_set_local (ctx->key, ctx);

	if (ctx->check_current == TRUE) {
		PUThread *cur = p_uthread_current ();

		p_uthread_ref (cur);
		p_uthread_unref (cur);

		ctx->current_ok = (cur != NULL && p_uthread_current () == cur) ? TRUE : FALSE;
	}

	if (ctx->wait_for_main == TRUE) {
		p_atomic_int_inc (&ctx->stage);
		wait_for_stage (&ctx->stage, 2);
	}

	if (ctx->use_exit == TRUE) {
		p_uthread_exit (ctx->exit_code);
		p_atomic_int_inc (&ctx->after_exit);
	}

	return NULL;
}

static void lifecycle_ctx_init (LifecycleCtx *ctx, PUThreadKey *key)
{
	ctx->key	    = key;
	ctx->stage	    = 0;
	ctx->dtors	    = 0;
	ctx->after_exit	    = 0;
	ctx->exit_code	    = 0;
	ctx->use_exit	    = FALSE;
	ctx->wait_for_main  = FALSE;
	ctx->check_current  = FALSE;
	ctx->signal_on_dtor = FALSE;
	ctx->ran	    = FALSE;
	ctx->current_ok	    = FALSE;
}

P_TEST_CASE_BEGIN (puthread_lifecycle_test)
{
	p_libsys_init ();

	PUThreadKey *key = p_uthread_local_new (lifecycle_dtor);
	P_TEST_REQUIRE (key != NULL);

	/* Explicit p_uthread_exit() skips code after it and still runs TLS destructors */
	pint exit_codes[2] = {42, 0};

	for (pint i = 0; i < 2; ++i) {
		LifecycleCtx ctx;

		lifecycle_ctx_init (&ctx, key);
		ctx.exit_code	  = exit_codes[i];
		ctx.use_exit	  = TRUE;
		ctx.wait_for_main = (i == 0) ? TRUE : FALSE;

		PUThread *thr = p_uthread_create (lifecycle_worker, &ctx, TRUE, NULL);
		P_TEST_REQUIRE (thr != NULL);

		if (i == 0) {
			wait_for_stage (&ctx.stage, 1);
			p_atomic_int_inc (&ctx.stage);
		}

		P_TEST_CHECK (p_uthread_join (thr) == exit_codes[i]);
		P_TEST_CHECK (ctx.ran == TRUE);
		P_TEST_CHECK (p_atomic_int_add (&ctx.dtors, 0) == 1);
		P_TEST_CHECK (p_atomic_int_add (&ctx.after_exit, 0) == 0);

		p_uthread_unref (thr);
	}

	/* p_uthread_create_full() with portable priorities, default stack size, and empty/NULL names */
	PUThreadPriority prios[2] = {P_UTHREAD_PRIORITY_INHERIT, P_UTHREAD_PRIORITY_NORMAL};
	const pchar	*names[2] = {"", NULL};

	for (pint i = 0; i < 2; ++i) {
		LifecycleCtx pctx;

		lifecycle_ctx_init (&pctx, (i == 0) ? key : NULL);

		PUThread *thr = p_uthread_create_full (lifecycle_worker, &pctx, TRUE, prios[i], 0, names[i]);
		P_TEST_REQUIRE (thr != NULL);

		P_TEST_CHECK (p_uthread_join (thr) == 0);
		P_TEST_CHECK (pctx.ran == TRUE);
		P_TEST_CHECK (p_atomic_int_add (&pctx.dtors, 0) == ((i == 0) ? 1 : 0));

		p_uthread_unref (thr);
	}

	/* Main thread identity stability, p_uthread_sleep()/p_uthread_yield(), and empty p_uthread_clear_local() */
	PUThread *cur = p_uthread_current ();
	P_TEST_CHECK (cur != NULL);
	P_TEST_CHECK (p_uthread_current () == cur);
	P_TEST_CHECK (p_uthread_sleep (0) == 0);
	P_TEST_CHECK (p_uthread_sleep (10) == 0);
	p_uthread_yield ();
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);

	/* Immediately-unreffed detached thread runs to completion and executes its TLS destructor */
	LifecycleCtx det;

	lifecycle_ctx_init (&det, key);
	det.wait_for_main  = TRUE;
	det.check_current  = TRUE;
	det.signal_on_dtor = TRUE;

	PUThread *thr = p_uthread_create (lifecycle_worker, &det, FALSE, NULL);
	P_TEST_REQUIRE (thr != NULL);
	p_uthread_unref (thr);

	wait_for_stage (&det.stage, 1);
	p_atomic_int_inc (&det.stage);
	wait_for_stage (&det.stage, 3);

	P_TEST_CHECK (det.ran == TRUE);
	P_TEST_CHECK (det.current_ok == TRUE);
	P_TEST_CHECK (p_atomic_int_add (&det.dtors, 0) == 1);

	p_uthread_local_free (key);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct TlsWorkerCtx {
	PUThreadKey   *tls_key;
	volatile pint *is_working;
	pboolean       self_thread_free;
};

struct TlsCreateWorkerCtx {
	PUThreadKey *tls_key;
	PUThreadKey *tls_key_2;
};

static ppointer test_thread_tls_func (ppointer data)
{
	TlsWorkerCtx *ctx	= static_cast<TlsWorkerCtx *> (data);
	pint	     *tls_value = (pint *) p_malloc0 (sizeof (pint));

	*tls_value = 0;
	p_uthread_set_local (ctx->tls_key, (ppointer) tls_value);

	pint prev_tls = 0;
	pint counter  = 0;

	while (p_atomic_int_get (ctx->is_working) == 1) {
		p_uthread_sleep (10);

		pint *last_tls = (pint *) p_uthread_get_local (ctx->tls_key);

		if ((*last_tls) != prev_tls)
			p_uthread_exit (-1);

		pint *tls_new_value = (pint *) p_malloc0 (sizeof (pint));

		*tls_new_value = (*last_tls) + 1;
		prev_tls       = (*last_tls) + 1;

		p_uthread_replace_local (ctx->tls_key, (ppointer) tls_new_value);

		if (ctx->self_thread_free == TRUE)
			p_free (last_tls);

		++counter;

		p_uthread_yield ();
	}

	if (ctx->self_thread_free == TRUE) {
		pint *last_tls = (pint *) p_uthread_get_local (ctx->tls_key);

		if ((*last_tls) != prev_tls)
			p_uthread_exit (-1);

		p_free (last_tls);

		p_uthread_replace_local (ctx->tls_key, (ppointer) NULL);
	}

	p_uthread_exit (counter);

	return NULL;
}

static ppointer test_thread_tls_create_func (ppointer data)
{
	TlsCreateWorkerCtx *ctx		= static_cast<TlsCreateWorkerCtx *> (data);
	pint		   *tls_value	= (pint *) p_malloc0 (sizeof (pint));
	pint		   *tls_value_2 = (pint *) p_malloc0 (sizeof (pint));

	*tls_value   = 0;
	*tls_value_2 = 0;

	p_uthread_set_local (ctx->tls_key, (ppointer) tls_value);
	p_uthread_set_local (ctx->tls_key_2, (ppointer) tls_value_2);

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_test)
{
	p_libsys_init ();

	/* With destroy notification */
	volatile pint is_working = 1;

	TlsWorkerCtx  wctx;
	wctx.tls_key	      = p_uthread_local_new (free_with_check);
	wctx.is_working	      = &is_working;
	wctx.self_thread_free = FALSE;

	P_TEST_REQUIRE (wctx.tls_key != NULL);

	p_atomic_int_set (&free_counter, 0);

	PUThread *thr1 = p_uthread_create (test_thread_tls_func, &wctx, TRUE, NULL);
	PUThread *thr2 = p_uthread_create (test_thread_tls_func, &wctx, TRUE, NULL);

	P_TEST_REQUIRE (thr1 != NULL);
	P_TEST_REQUIRE (thr2 != NULL);

	p_uthread_sleep (5000);

	p_atomic_int_set (&is_working, 0);

	pint total_counter = 0;

	total_counter += (p_uthread_join (thr1) + 1);
	total_counter += (p_uthread_join (thr2) + 1);

	P_TEST_CHECK (total_counter == p_atomic_int_get (&free_counter));

	p_uthread_local_free (wctx.tls_key);
	p_uthread_unref (thr1);
	p_uthread_unref (thr2);

	/* Without destroy notification */
	wctx.tls_key	      = p_uthread_local_new (NULL);
	wctx.self_thread_free = TRUE;

	P_TEST_REQUIRE (wctx.tls_key != NULL);

	p_atomic_int_set (&free_counter, 0);
	p_atomic_int_set (&is_working, 1);

	thr1 = p_uthread_create (test_thread_tls_func, &wctx, TRUE, NULL);
	thr2 = p_uthread_create (test_thread_tls_func, &wctx, TRUE, NULL);

	P_TEST_REQUIRE (thr1 != NULL);
	P_TEST_REQUIRE (thr2 != NULL);

	p_uthread_sleep (5000);

	p_atomic_int_set (&is_working, 0);

	total_counter = 0;

	total_counter += (p_uthread_join (thr1) + 1);
	total_counter += (p_uthread_join (thr2) + 1);

	P_TEST_CHECK (total_counter > 0);
	P_TEST_CHECK (p_atomic_int_get (&free_counter) == 0);

	p_uthread_local_free (wctx.tls_key);
	p_uthread_unref (thr1);
	p_uthread_unref (thr2);

	/* With implicit thread exit */
	TlsCreateWorkerCtx cctx;
	cctx.tls_key   = p_uthread_local_new (free_with_check);
	cctx.tls_key_2 = p_uthread_local_new (free_with_check);

	P_TEST_REQUIRE (cctx.tls_key != NULL);
	P_TEST_REQUIRE (cctx.tls_key_2 != NULL);

	p_atomic_int_set (&free_counter, 0);

	thr1 = p_uthread_create (test_thread_tls_create_func, &cctx, TRUE, NULL);
	thr2 = p_uthread_create (test_thread_tls_create_func, &cctx, TRUE, NULL);

	P_TEST_REQUIRE (thr1 != NULL);
	P_TEST_REQUIRE (thr2 != NULL);

	p_uthread_join (thr1);
	p_uthread_join (thr2);

	P_TEST_CHECK (p_atomic_int_get (&free_counter) == 4);

	p_uthread_local_free (cctx.tls_key);
	p_uthread_local_free (cctx.tls_key_2);
	p_uthread_unref (thr1);
	p_uthread_unref (thr2);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct NestedReplaceCtx {
	PUThreadKey   *aux_key;
	volatile pint *old_count;
	volatile pint *aux_new_val;
};

static void nested_replace_dtor (ppointer val)
{
	NestedReplaceCtx *ctx = static_cast<NestedReplaceCtx *> (val);

	p_atomic_int_inc (ctx->old_count);
	p_uthread_replace_local (ctx->aux_key, const_cast<pint *> (ctx->aux_new_val));
}

P_TEST_CASE_BEGIN (puthread_tls_replace_test)
{
	p_libsys_init ();

	volatile pint c1 = 0;
	volatile pint c2 = 0;
	volatile pint c3 = 0;

	/* p_uthread_set_local() never invokes the destructor; p_uthread_replace_local() does only on non-NULL */
	PUThreadKey  *key = p_uthread_local_new (count_dtor);

	P_TEST_REQUIRE (key != NULL);

	p_uthread_replace_local (key, NULL);
	P_TEST_CHECK (p_atomic_int_get (&c1) == 0);

	p_uthread_replace_local (key, const_cast<pint *> (&c1));
	P_TEST_CHECK (p_atomic_int_get (&c1) == 0);
	P_TEST_CHECK (p_uthread_get_local (key) == &c1);

	p_uthread_set_local (key, const_cast<pint *> (&c2));
	P_TEST_CHECK (p_atomic_int_get (&c1) == 0);
	P_TEST_CHECK (p_uthread_get_local (key) == &c2);

	p_uthread_set_local (key, NULL);
	P_TEST_CHECK (p_atomic_int_get (&c2) == 0);
	P_TEST_CHECK (p_uthread_get_local (key) == NULL);

	p_uthread_set_local (key, const_cast<pint *> (&c1));
	p_uthread_replace_local (key, const_cast<pint *> (&c2));
	P_TEST_CHECK (p_atomic_int_get (&c1) == 1);
	P_TEST_CHECK (p_atomic_int_get (&c2) == 0);
	P_TEST_CHECK (p_uthread_get_local (key) == &c2);

	p_uthread_replace_local (key, NULL);
	P_TEST_CHECK (p_atomic_int_get (&c2) == 1);
	P_TEST_CHECK (p_uthread_get_local (key) == NULL);

	/* A destructor called by p_uthread_replace_local() may safely modify another TLS key */
	PUThreadKey *outer = p_uthread_local_new (nested_replace_dtor);
	PUThreadKey *aux   = p_uthread_local_new (count_dtor);

	P_TEST_REQUIRE (outer != NULL);
	P_TEST_REQUIRE (aux != NULL);

	NestedReplaceCtx nested;
	nested.aux_key	   = aux;
	nested.old_count   = &c1;
	nested.aux_new_val = &c3;

	p_uthread_set_local (outer, &nested);
	p_uthread_set_local (aux, const_cast<pint *> (&c2));
	p_uthread_replace_local (outer, const_cast<pint *> (&c3));

	P_TEST_CHECK (p_atomic_int_get (&c1) == 2);
	P_TEST_CHECK (p_atomic_int_get (&c2) == 2);
	P_TEST_CHECK (p_atomic_int_get (&c3) == 0);
	P_TEST_CHECK (p_uthread_get_local (outer) == &c3);
	P_TEST_CHECK (p_uthread_get_local (aux) == &c3);

	p_uthread_set_local (outer, NULL);
	p_uthread_set_local (aux, NULL);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);

	p_uthread_local_free (key);
	p_uthread_local_free (outer);
	p_uthread_local_free (aux);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct EarlyFreeCtx {
	PUThreadKey   *key1;
	PUThreadKey   *key2;
	volatile pint *val1;
	volatile pint  stage;
	pboolean       key2_was_null;
};

static ppointer early_free_worker (ppointer data)
{
	EarlyFreeCtx *ctx = static_cast<EarlyFreeCtx *> (data);

	p_uthread_set_local (ctx->key1, const_cast<pint *> (ctx->val1));
	p_atomic_int_set (&ctx->stage, 1);

	while (p_atomic_int_get (&ctx->stage) < 2)
		p_uthread_sleep (1);

	ctx->key2_was_null = (p_uthread_get_local (ctx->key2) == NULL) ? TRUE : FALSE;
	p_uthread_set_local (ctx->key2, p_malloc0 (sizeof (pint)));

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_key_lifecycle_test)
{
	p_libsys_init ();

	/* Creating and freeing many keys over time exceeds OS key limits (e.g. PTHREAD_KEYS_MAX) */
	volatile pint calls = 0;

	for (pint i = 0; i < 1024; ++i) {
		PUThreadKey *k = p_uthread_local_new (count_dtor);
		P_TEST_REQUIRE (k != NULL);
		p_uthread_set_local (k, const_cast<pint *> (&calls));
		P_TEST_CHECK (p_uthread_get_local (k) == &calls);
		p_uthread_local_free (k);
	}

	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&calls) == 1024);

	/* Many simultaneously live keys remain independent */
	PUThreadKey  *keys[256];
	volatile pint c0 = 0;
	volatile pint c1 = 0;
	volatile pint c2 = 0;

	for (pint i = 0; i < 256; ++i) {
		keys[i] = p_uthread_local_new (count_dtor);
		P_TEST_REQUIRE (keys[i] != NULL);
	}

	p_uthread_set_local (keys[0], const_cast<pint *> (&c0));
	p_uthread_set_local (keys[127], const_cast<pint *> (&c1));
	p_uthread_set_local (keys[255], const_cast<pint *> (&c2));

	P_TEST_CHECK (p_uthread_get_local (keys[0]) == &c0);
	P_TEST_CHECK (p_uthread_get_local (keys[127]) == &c1);
	P_TEST_CHECK (p_uthread_get_local (keys[255]) == &c2);

	p_uthread_set_local (keys[127], NULL);
	P_TEST_CHECK (p_uthread_get_local (keys[127]) == NULL);
	P_TEST_CHECK (p_uthread_get_local (keys[0]) == &c0);
	P_TEST_CHECK (p_uthread_get_local (keys[255]) == &c2);

	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&c0) == 1);
	P_TEST_CHECK (p_atomic_int_get (&c1) == 0);
	P_TEST_CHECK (p_atomic_int_get (&c2) == 1);

	for (pint i = 0; i < 256; ++i)
		p_uthread_local_free (keys[i]);

	/* Freeing a key while a worker holds a value still runs its destructor on worker exit */
	volatile pint d1_calls = 0;
	p_atomic_int_set (&free_counter, 0);

	EarlyFreeCtx ctx;
	ctx.key1	  = p_uthread_local_new (count_dtor);
	ctx.key2	  = NULL;
	ctx.val1	  = &d1_calls;
	ctx.key2_was_null = FALSE;
	p_atomic_int_set (&ctx.stage, 0);
	P_TEST_REQUIRE (ctx.key1 != NULL);

	PUThread *thr = p_uthread_create (early_free_worker, &ctx, TRUE, NULL);
	P_TEST_REQUIRE (thr != NULL);

	while (p_atomic_int_get (&ctx.stage) < 1)
		p_uthread_sleep (1);

	p_uthread_local_free (ctx.key1);
	ctx.key1 = NULL;
	ctx.key2 = p_uthread_local_new (free_with_check);
	P_TEST_REQUIRE (ctx.key2 != NULL);

	p_atomic_int_set (&ctx.stage, 2);

	P_TEST_CHECK (p_uthread_join (thr) == 0);
	p_uthread_unref (thr);
	p_uthread_local_free (ctx.key2);

	P_TEST_CHECK (ctx.key2_was_null == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&d1_calls) == 1);
	P_TEST_CHECK (p_atomic_int_get (&free_counter) == 1);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct PassCtx {
	PUThreadKey  *rearm_key;
	PUThreadKey  *chain_key;
	volatile pint rearm_calls;
	volatile pint chain_calls;
	pboolean      self_cleared;
	pboolean      has_current;
};

static void rearm_dtor (ppointer val)
{
	PassCtx *ctx = static_cast<PassCtx *> (val);

	if (p_uthread_get_local (ctx->rearm_key) != NULL)
		ctx->self_cleared = FALSE;

	if (p_uthread_current () == NULL)
		ctx->has_current = FALSE;

	if (p_atomic_int_get (&ctx->rearm_calls) == 0)
		p_uthread_set_local (ctx->chain_key, const_cast<pint *> (&ctx->chain_calls));

	p_atomic_int_inc (&ctx->rearm_calls);
	p_uthread_set_local (ctx->rearm_key, ctx);
}

static ppointer cleanup_passes_worker (ppointer data)
{
	PassCtx *ctx = static_cast<PassCtx *> (data);

	p_uthread_set_local (ctx->rearm_key, ctx);
	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_cleanup_passes_test)
{
	p_libsys_init ();

	PassCtx ctx;
	ctx.rearm_key	 = p_uthread_local_new (rearm_dtor);
	ctx.chain_key	 = p_uthread_local_new (count_dtor);
	ctx.self_cleared = TRUE;
	ctx.has_current	 = TRUE;
	p_atomic_int_set (&ctx.rearm_calls, 0);
	p_atomic_int_set (&ctx.chain_calls, 0);

	P_TEST_REQUIRE (ctx.rearm_key != NULL);
	P_TEST_REQUIRE (ctx.chain_key != NULL);

	PUThread *thr = p_uthread_create (cleanup_passes_worker, &ctx, TRUE, NULL);
	P_TEST_REQUIRE (thr != NULL);
	P_TEST_CHECK (p_uthread_join (thr) == 0);
	p_uthread_unref (thr);

	P_TEST_CHECK (ctx.self_cleared == TRUE);
	P_TEST_CHECK (ctx.has_current == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&ctx.rearm_calls) == 4);
	P_TEST_CHECK (p_atomic_int_get (&ctx.chain_calls) == 1);

	p_uthread_local_free (ctx.rearm_key);
	p_uthread_local_free (ctx.chain_key);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct ClearLocalCtx {
	PUThreadKey   *key;
	volatile pint *dtor_calls;
	pboolean       ret;
	pboolean       kept_value;
};

static void reenter_clear_dtor (ppointer val)
{
	*static_cast<pboolean *> (val) = p_uthread_clear_local ();
}

static ppointer clear_local_worker (ppointer data)
{
	ClearLocalCtx *ctx = static_cast<ClearLocalCtx *> (data);

	p_uthread_set_local (ctx->key, const_cast<pint *> (ctx->dtor_calls));
	ctx->ret	= p_uthread_clear_local ();
	ctx->kept_value = (p_uthread_get_local (ctx->key) == ctx->dtor_calls) ? TRUE : FALSE;

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_clear_local_test)
{
	pboolean before_init = p_uthread_clear_local ();

	p_libsys_init ();

	P_TEST_CHECK (before_init == FALSE);

	/* Idempotent when no TLS state exists */
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);

	PUThreadKey  *key1	  = p_uthread_local_new (count_dtor);
	PUThreadKey  *key2	  = p_uthread_local_new (count_dtor);
	PUThreadKey  *reenter_key = p_uthread_local_new (reenter_clear_dtor);
	volatile pint calls	  = 0;

	P_TEST_REQUIRE (key1 != NULL);
	P_TEST_REQUIRE (key2 != NULL);
	P_TEST_REQUIRE (reenter_key != NULL);

	/* Cleans up keys on the calling thread and is idempotent afterward */
	p_uthread_set_local (key1, const_cast<pint *> (&calls));
	p_uthread_set_local (key2, const_cast<pint *> (&calls));
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&calls) == 2);
	P_TEST_CHECK (p_uthread_get_local (key1) == NULL);
	P_TEST_CHECK (p_uthread_get_local (key2) == NULL);

	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&calls) == 2);

	/* TLS can be used again after cleanup */
	p_uthread_set_local (key1, const_cast<pint *> (&calls));
	P_TEST_CHECK (p_uthread_get_local (key1) == &calls);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&calls) == 3);

	/* Reentrant cleanup inside a destructor is rejected */
	pboolean reenter_ret = TRUE;
	p_uthread_set_local (reenter_key, &reenter_ret);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (reenter_ret == FALSE);

	/* Managed worker threads cannot invoke p_uthread_clear_local(); exit still cleans them up */
	ClearLocalCtx wctx;
	wctx.key	= key1;
	wctx.dtor_calls = &calls;
	wctx.ret	= TRUE;
	wctx.kept_value = FALSE;

	PUThread *thr = p_uthread_create (clear_local_worker, &wctx, TRUE, NULL);
	P_TEST_REQUIRE (thr != NULL);
	P_TEST_CHECK (p_uthread_join (thr) == 0);
	p_uthread_unref (thr);

	P_TEST_CHECK (wctx.ret == FALSE);
	P_TEST_CHECK (wctx.kept_value == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&calls) == 4);

	p_uthread_local_free (key1);
	p_uthread_local_free (key2);
	p_uthread_local_free (reenter_key);

	p_libsys_shutdown ();

	/* After shutdown (avoid P_TEST_CHECK after shutdown for patomic-sim.c) */
	if (p_uthread_clear_local () != FALSE) {
		printf ("%s:%d: expected FALSE after p_libsys_shutdown()\n", __FILE__, __LINE__);
		return -1;
	}
}
P_TEST_CASE_END ()

struct ConcurrentTlsCtx {
	PUThreadKey **keys;
	pint	      key_count;
	pint	      tid;
	pboolean      ok;
};

struct DetachedTlsCtx {
	PUThreadKey  *key;
	volatile pint ready;
	volatile pint dtors;
};

static ppointer concurrent_tls_worker (ppointer data)
{
	ConcurrentTlsCtx *ctx = static_cast<ConcurrentTlsCtx *> (data);
	pboolean	  ok  = TRUE;

	for (pint iter = 0; iter < 100; ++iter) {
		pint  idx = (iter + ctx->tid * 5) % ctx->key_count;
		pint *val = static_cast<pint *> (p_malloc (sizeof (pint)));

		if (val == NULL) {
			ok = FALSE;
			break;
		}

		*val = ctx->tid * 1000 + iter;
		p_uthread_replace_local (ctx->keys[idx], val);

		pint *got = static_cast<pint *> (p_uthread_get_local (ctx->keys[idx]));

		if (got == NULL || *got != *val)
			ok = FALSE;

		PUThreadKey *tmp = p_uthread_local_new (NULL);

		if (tmp == NULL) {
			ok = FALSE;
		} else {
			p_uthread_set_local (tmp, &ctx->tid);

			if (p_uthread_get_local (tmp) != &ctx->tid)
				ok = FALSE;

			p_uthread_set_local (tmp, NULL);
			p_uthread_local_free (tmp);
		}
	}

	ctx->ok = ok;
	return NULL;
}

static ppointer detached_tls_worker (ppointer data)
{
	DetachedTlsCtx *ctx = static_cast<DetachedTlsCtx *> (data);

	p_uthread_set_local (ctx->key, const_cast<pint *> (&ctx->dtors));
	p_atomic_int_inc (&ctx->ready);
	p_uthread_sleep (20);

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_concurrent_test)
{
	p_libsys_init ();

	/* Multiple threads concurrently using shared and temporary TLS keys */
	PUThreadKey *shared[16];

	for (pint i = 0; i < 16; ++i) {
		shared[i] = p_uthread_local_new (p_free);
		P_TEST_REQUIRE (shared[i] != NULL);
	}

	ConcurrentTlsCtx cctx[4];
	PUThread	*workers[4];

	for (pint i = 0; i < 4; ++i) {
		cctx[i].keys	  = shared;
		cctx[i].key_count = 16;
		cctx[i].tid	  = i;
		cctx[i].ok	  = FALSE;
		workers[i]	  = p_uthread_create (concurrent_tls_worker, &cctx[i], TRUE, NULL);
		P_TEST_REQUIRE (workers[i] != NULL);
	}

	for (pint i = 0; i < 4; ++i) {
		P_TEST_CHECK (p_uthread_join (workers[i]) == 0);
		p_uthread_unref (workers[i]);
		P_TEST_CHECK (cctx[i].ok == TRUE);
	}

	for (pint i = 0; i < 16; ++i)
		p_uthread_local_free (shared[i]);

	/* Detached workers complete TLS cleanup before p_libsys_shutdown() finishes */
	DetachedTlsCtx dctx;
	dctx.key = p_uthread_local_new (count_dtor);
	p_atomic_int_set (&dctx.ready, 0);
	p_atomic_int_set (&dctx.dtors, 0);
	P_TEST_REQUIRE (dctx.key != NULL);

	for (pint i = 0; i < 4; ++i) {
		PUThread *thr = p_uthread_create (detached_tls_worker, &dctx, FALSE, NULL);
		P_TEST_REQUIRE (thr != NULL);
		p_uthread_unref (thr);
	}

	while (p_atomic_int_get (&dctx.ready) < 4)
		p_uthread_sleep (1);

	p_uthread_local_free (dctx.key);
	p_libsys_shutdown ();

	if (dctx.dtors != 4) {
		printf ("%s:%d: expected 4 detached TLS destructors, got %d\n", __FILE__, __LINE__, dctx.dtors);
		return -1;
	}
}
P_TEST_CASE_END ()

enum KeyReuseMode {
	KEY_REUSE_UNTOUCHED   = 0,
	KEY_REUSE_CLEAR_NEW   = 1,
	KEY_REUSE_REPLACE_NEW = 2,
	KEY_REUSE_NULL_DTOR   = 3
};

struct KeyReuseCtx {
	PUThreadKey  *key1;
	PUThreadKey  *key2;
	volatile pint stage;
	volatile pint old_calls;
	volatile pint new_calls;
	KeyReuseMode  mode;
	pboolean      mid_ok;
};

static ppointer key_reuse_worker (ppointer data)
{
	KeyReuseCtx *ctx = static_cast<KeyReuseCtx *> (data);

	p_uthread_set_local (ctx->key1, const_cast<pint *> (&ctx->old_calls));
	p_atomic_int_inc (&ctx->stage);

	wait_for_stage (&ctx->stage, 2);

	switch (ctx->mode) {
	case KEY_REUSE_CLEAR_NEW:
		p_uthread_set_local (ctx->key2, NULL);
		p_uthread_replace_local (ctx->key2, NULL);

		if (p_uthread_get_local (ctx->key2) == NULL && p_atomic_int_add (&ctx->old_calls, 0) == 0 &&
		    p_atomic_int_add (&ctx->new_calls, 0) == 0)
			ctx->mid_ok = TRUE;
		break;
	case KEY_REUSE_REPLACE_NEW:
		p_uthread_replace_local (ctx->key2, const_cast<pint *> (&ctx->new_calls));

		if (p_uthread_get_local (ctx->key2) == &ctx->new_calls && p_atomic_int_add (&ctx->old_calls, 0) == 0 &&
		    p_atomic_int_add (&ctx->new_calls, 0) == 0)
			ctx->mid_ok = TRUE;
		break;
	case KEY_REUSE_NULL_DTOR:
		if (p_uthread_get_local (ctx->key2) == NULL && p_atomic_int_add (&ctx->old_calls, 0) == 0 &&
		    p_atomic_int_add (&ctx->new_calls, 0) == 0)
			ctx->mid_ok = TRUE;
		break;
	case KEY_REUSE_UNTOUCHED:
	default:
		if (p_atomic_int_add (&ctx->old_calls, 0) == 0 && p_atomic_int_add (&ctx->new_calls, 0) == 0)
			ctx->mid_ok = TRUE;
		break;
	}

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_key_reuse_test)
{
	p_libsys_init ();

	/* Freeing and reusing a key while a worker holds a value preserves old destructor semantics */
	KeyReuseMode modes[4] = {KEY_REUSE_UNTOUCHED, KEY_REUSE_CLEAR_NEW, KEY_REUSE_REPLACE_NEW, KEY_REUSE_NULL_DTOR};

	for (pint i = 0; i < 4; ++i) {
		PDestroyFunc old_dtor = (modes[i] == KEY_REUSE_NULL_DTOR) ? NULL : count_dtor;

		KeyReuseCtx  ctx;
		ctx.key1      = p_uthread_local_new (old_dtor);
		ctx.key2      = NULL;
		ctx.stage     = 0;
		ctx.old_calls = 0;
		ctx.new_calls = 0;
		ctx.mode      = modes[i];
		ctx.mid_ok    = FALSE;

		P_TEST_REQUIRE (ctx.key1 != NULL);

		PUThread *thr = p_uthread_create (key_reuse_worker, &ctx, TRUE, NULL);
		P_TEST_REQUIRE (thr != NULL);

		wait_for_stage (&ctx.stage, 1);

		p_uthread_local_free (ctx.key1);
		ctx.key1 = NULL;
		ctx.key2 = p_uthread_local_new (count_dtor);
		P_TEST_REQUIRE (ctx.key2 != NULL);

		p_atomic_int_inc (&ctx.stage);

		P_TEST_CHECK (p_uthread_join (thr) == 0);
		P_TEST_CHECK (ctx.mid_ok == TRUE);
		P_TEST_CHECK (p_atomic_int_add (&ctx.old_calls, 0) == ((modes[i] == KEY_REUSE_NULL_DTOR) ? 0 : 1));
		P_TEST_CHECK (p_atomic_int_add (&ctx.new_calls, 0) == ((modes[i] == KEY_REUSE_REPLACE_NEW) ? 1 : 0));

		p_uthread_unref (thr);
		p_uthread_local_free (ctx.key2);
	}

	/* Non-LIFO free and reuse across 128 simultaneously live keys preserves surviving entries */
	volatile pint cells[192];
	PUThreadKey  *keys[192];

	for (pint i = 0; i < 192; ++i)
		cells[i] = 0;

	for (pint i = 0; i < 128; ++i) {
		keys[i] = p_uthread_local_new (count_dtor);
		P_TEST_REQUIRE (keys[i] != NULL);
		p_uthread_set_local (keys[i], const_cast<pint *> (&cells[i]));
	}

	for (pint i = 0; i < 64; ++i)
		p_uthread_local_free (keys[2 * i + 1]);

	for (pint i = 0; i < 64; ++i) {
		keys[128 + i] = p_uthread_local_new (count_dtor);
		P_TEST_REQUIRE (keys[128 + i] != NULL);
	}

	pboolean preserved_ok = TRUE;

	for (pint i = 0; i < 64; ++i) {
		if (p_uthread_get_local (keys[2 * i]) != &cells[2 * i])
			preserved_ok = FALSE;

		if (p_uthread_get_local (keys[128 + i]) != NULL)
			preserved_ok = FALSE;

		p_uthread_set_local (keys[128 + i], const_cast<pint *> (&cells[128 + i]));
	}

	P_TEST_CHECK (preserved_ok == TRUE);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);

	pboolean all_destroyed = TRUE;

	for (pint i = 0; i < 192; ++i) {
		if (p_atomic_int_add (&cells[i], 0) != 1)
			all_destroyed = FALSE;
	}

	P_TEST_CHECK (all_destroyed == TRUE);

	for (pint i = 0; i < 64; ++i) {
		p_uthread_local_free (keys[2 * i]);
		p_uthread_local_free (keys[128 + i]);
	}

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct ReplaceGrowthCtx {
	PUThreadKey  **keys;
	PUThreadKey   *self;
	volatile pint *sibling_calls;
	pint	       key_count;
	pint	       calls;
	pboolean       saw_self;
};

struct ReenterClearCtx {
	pint	 calls;
	pboolean clear_ret;
};

struct ReplaceExitNode {
	volatile pint calls;
	pboolean      call_exit;
	pboolean      continued;
};

struct ReplaceExitCtx {
	PUThreadKey    *key;
	ReplaceExitNode old_node;
	ReplaceExitNode new_node;
	pboolean	new_installed;
};

struct ExitCleanupCtx {
	PUThreadKey  *keys[5];
	PUThread     *thr;
	volatile pint stage;
	pint	      calls[4];
	volatile pint live_calls;
	pboolean      current_ok;
};

struct ExitCleanupNode {
	ExitCleanupCtx *ctx;
	pint		step;
};

static void replace_growth_dtor (ppointer val)
{
	ReplaceGrowthCtx *ctx = static_cast<ReplaceGrowthCtx *> (val);

	++ctx->calls;

	if (p_uthread_get_local (ctx->self) != ctx)
		ctx->saw_self = FALSE;

	for (pint i = 0; i < ctx->key_count; ++i) {
		if (ctx->keys[i] != ctx->self)
			p_uthread_set_local (ctx->keys[i], const_cast<pint *> (ctx->sibling_calls));
	}
}

static void replace_reenter_clear_dtor (ppointer val)
{
	ReenterClearCtx *ctx = static_cast<ReenterClearCtx *> (val);

	++ctx->calls;
	ctx->clear_ret = p_uthread_clear_local ();
}

static void replace_exit_dtor (ppointer val)
{
	ReplaceExitNode *node = static_cast<ReplaceExitNode *> (val);

	p_atomic_int_inc (&node->calls);

	if (node->call_exit == TRUE) {
		p_uthread_exit (99);
		node->continued = TRUE;
	}
}

static ppointer replace_exit_worker (ppointer data)
{
	ReplaceExitCtx *ctx = static_cast<ReplaceExitCtx *> (data);

	p_uthread_set_local (ctx->key, &ctx->old_node);
	p_uthread_replace_local (ctx->key, &ctx->new_node);

	if (p_uthread_get_local (ctx->key) == &ctx->new_node)
		ctx->new_installed = TRUE;

	p_uthread_exit (7);

	return NULL;
}

static void exit_cleanup_dtor (ppointer val)
{
	ExitCleanupNode *node = static_cast<ExitCleanupNode *> (val);
	ExitCleanupCtx	*ctx  = node->ctx;

	if (p_uthread_current () != ctx->thr)
		ctx->current_ok = FALSE;

	++ctx->calls[node->step];

	if (node->step == 0)
		p_uthread_exit (99);

	if (node->step < 2)
		p_uthread_set_local (ctx->keys[node->step + 1], node + 1);
	else if (node->step == 3)
		p_uthread_set_local (ctx->keys[3], const_cast<pint *> (&ctx->live_calls));
}

static ppointer exit_cleanup_worker (ppointer data)
{
	ExitCleanupNode *nodes = static_cast<ExitCleanupNode *> (data);
	ExitCleanupCtx	*ctx   = nodes[0].ctx;

	p_uthread_set_local (ctx->keys[0], &nodes[0]);
	p_uthread_set_local (ctx->keys[4], &nodes[3]);

	p_atomic_int_inc (&ctx->stage);
	wait_for_stage (&ctx->stage, 2);

	p_uthread_exit (55);

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_callback_safety_test)
{
	p_libsys_init ();

	/* p_uthread_replace_local() destructor observes old value and can populate many other keys safely */
	pint targets[2] = {0, 80};

	for (pint t = 0; t < 2; ++t) {
		PUThreadKey *growth_keys[81];
		pint	     target_idx = targets[t];

		for (pint i = 0; i < 81; ++i) {
			PDestroyFunc dtor = (i == target_idx) ? replace_growth_dtor : count_dtor;

			growth_keys[i] = p_uthread_local_new (dtor);
			P_TEST_REQUIRE (growth_keys[i] != NULL);
		}

		PUThreadKey	*target	       = growth_keys[target_idx];
		volatile pint	 sibling_calls = 0;

		ReplaceGrowthCtx old_val;
		old_val.keys	      = growth_keys;
		old_val.self	      = target;
		old_val.sibling_calls = &sibling_calls;
		old_val.key_count     = 81;
		old_val.calls	      = 0;
		old_val.saw_self      = TRUE;

		ReplaceGrowthCtx new_val;
		new_val.keys	      = growth_keys;
		new_val.self	      = target;
		new_val.sibling_calls = &sibling_calls;
		new_val.key_count     = 81;
		new_val.calls	      = 0;
		new_val.saw_self      = TRUE;

		p_uthread_set_local (target, &old_val);
		p_uthread_replace_local (target, &new_val);

		P_TEST_CHECK (p_uthread_get_local (target) == &new_val);
		P_TEST_CHECK (old_val.calls == 1);
		P_TEST_CHECK (old_val.saw_self == TRUE);
		P_TEST_CHECK (new_val.calls == 0);

		p_uthread_replace_local (target, NULL);

		P_TEST_CHECK (p_uthread_get_local (target) == NULL);
		P_TEST_CHECK (new_val.calls == 1);
		P_TEST_CHECK (new_val.saw_self == TRUE);

		pboolean siblings_ok = TRUE;

		for (pint i = 0; i < 81; ++i) {
			if (growth_keys[i] != target && p_uthread_get_local (growth_keys[i]) != &sibling_calls)
				siblings_ok = FALSE;
		}

		P_TEST_CHECK (siblings_ok == TRUE);
		P_TEST_CHECK (p_uthread_clear_local () == TRUE);
		P_TEST_CHECK (p_atomic_int_add (&sibling_calls, 0) == 80);
		P_TEST_CHECK (old_val.calls == 1);
		P_TEST_CHECK (new_val.calls == 1);

		for (pint i = 0; i < 81; ++i)
			p_uthread_local_free (growth_keys[i]);
	}

	/* Reentrant p_uthread_clear_local() in p_uthread_replace_local() destructor is rejected, keeping siblings */
	PUThreadKey  *reenter_key = p_uthread_local_new (replace_reenter_clear_dtor);
	PUThreadKey  *sibling_key = p_uthread_local_new (count_dtor);
	volatile pint sib_calls	  = 0;

	P_TEST_REQUIRE (reenter_key != NULL);
	P_TEST_REQUIRE (sibling_key != NULL);

	ReenterClearCtx old_rctx;
	old_rctx.calls	   = 0;
	old_rctx.clear_ret = TRUE;

	ReenterClearCtx new_rctx;
	new_rctx.calls	   = 0;
	new_rctx.clear_ret = TRUE;

	p_uthread_set_local (reenter_key, &old_rctx);
	p_uthread_set_local (sibling_key, const_cast<pint *> (&sib_calls));
	p_uthread_replace_local (reenter_key, &new_rctx);

	P_TEST_CHECK (old_rctx.calls == 1);
	P_TEST_CHECK (old_rctx.clear_ret == FALSE);
	P_TEST_CHECK (new_rctx.calls == 0);
	P_TEST_CHECK (p_uthread_get_local (reenter_key) == &new_rctx);
	P_TEST_CHECK (p_uthread_get_local (sibling_key) == &sib_calls);
	P_TEST_CHECK (p_atomic_int_add (&sib_calls, 0) == 0);

	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (new_rctx.calls == 1);
	P_TEST_CHECK (new_rctx.clear_ret == FALSE);
	P_TEST_CHECK (p_atomic_int_add (&sib_calls, 0) == 1);

	p_uthread_local_free (reenter_key);
	p_uthread_local_free (sibling_key);

	/* Reentrant p_uthread_exit() inside p_uthread_replace_local() destructor is rejected and keeps exit code */
	ReplaceExitCtx ectx;
	ectx.key		= p_uthread_local_new (replace_exit_dtor);
	ectx.old_node.calls	= 0;
	ectx.old_node.call_exit = TRUE;
	ectx.old_node.continued = FALSE;
	ectx.new_node.calls	= 0;
	ectx.new_node.call_exit = FALSE;
	ectx.new_node.continued = FALSE;
	ectx.new_installed	= FALSE;

	P_TEST_REQUIRE (ectx.key != NULL);

	PUThread *ew = p_uthread_create (replace_exit_worker, &ectx, TRUE, NULL);
	P_TEST_REQUIRE (ew != NULL);

	P_TEST_CHECK (p_uthread_join (ew) == 7);
	P_TEST_CHECK (p_atomic_int_add (&ectx.old_node.calls, 0) == 1);
	P_TEST_CHECK (ectx.old_node.continued == TRUE);
	P_TEST_CHECK (p_atomic_int_add (&ectx.new_node.calls, 0) == 1);
	P_TEST_CHECK (ectx.new_installed == TRUE);

	p_uthread_unref (ew);
	p_uthread_local_free (ectx.key);

	/* clang-format off */
	/* Thread-exit cleanup chain, early-freed key arming a live key, and p_uthread_exit() rejection in exit dtor */
	PDestroyFunc dtors[5] = {exit_cleanup_dtor,
				 exit_cleanup_dtor,
				 exit_cleanup_dtor,
				 count_dtor,
				 exit_cleanup_dtor};
	/* clang-format on */

	ExitCleanupCtx cctx;
	cctx.thr	= NULL;
	cctx.stage	= 0;
	cctx.live_calls = 0;
	cctx.current_ok = TRUE;

	for (pint i = 0; i < 4; ++i)
		cctx.calls[i] = 0;

	for (pint i = 0; i < 5; ++i) {
		cctx.keys[i] = p_uthread_local_new (dtors[i]);
		P_TEST_REQUIRE (cctx.keys[i] != NULL);
	}

	ExitCleanupNode nodes[4];

	for (pint i = 0; i < 4; ++i) {
		nodes[i].ctx  = &cctx;
		nodes[i].step = i;
	}

	cctx.thr = p_uthread_create (exit_cleanup_worker, nodes, TRUE, NULL);
	P_TEST_REQUIRE (cctx.thr != NULL);

	wait_for_stage (&cctx.stage, 1);

	p_uthread_local_free (cctx.keys[4]);
	cctx.keys[4] = NULL;

	p_atomic_int_inc (&cctx.stage);

	P_TEST_CHECK (p_uthread_join (cctx.thr) == 55);
	P_TEST_CHECK (cctx.current_ok == TRUE);
	P_TEST_CHECK (cctx.calls[0] == 1);
	P_TEST_CHECK (cctx.calls[1] == 1);
	P_TEST_CHECK (cctx.calls[2] == 1);
	P_TEST_CHECK (cctx.calls[3] == 1);
	P_TEST_CHECK (p_atomic_int_add (&cctx.live_calls, 0) == 1);

	p_uthread_unref (cctx.thr);

	for (pint i = 0; i < 4; ++i)
		p_uthread_local_free (cctx.keys[i]);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

struct ClearRearmCtx {
	PUThreadKey *key;
	pint	     calls;
};

struct ClearCurrentCtx {
	pboolean has_current;
};

struct ShutdownDtorCtx {
	PUThreadKey  *key;
	volatile pint calls;
	volatile pint failed;
	volatile pint ready;
	volatile pint go;
};

static void clear_rearm_dtor (ppointer val)
{
	ClearRearmCtx *ctx = static_cast<ClearRearmCtx *> (val);

	++ctx->calls;
	p_uthread_set_local (ctx->key, ctx);
}

static void clear_current_dtor (ppointer val)
{
	ClearCurrentCtx *ctx = static_cast<ClearCurrentCtx *> (val);

	ctx->has_current = (p_uthread_current () != NULL) ? TRUE : FALSE;
}

static void shutdown_dtor (ppointer val)
{
	ShutdownDtorCtx *ctx = static_cast<ShutdownDtorCtx *> (val);
	PMutex		*m   = p_mutex_new ();
	ppointer	 mem = p_malloc (64);
	pboolean	 ok  = FALSE;

	if (m != NULL && mem != NULL && p_uthread_current () != NULL && p_mutex_lock (m) == TRUE &&
	    p_mutex_unlock (m) == TRUE)
		ok = TRUE;

	p_mutex_free (m);
	p_free (mem);

	p_atomic_int_inc (&ctx->calls);

	if (ok == FALSE)
		p_atomic_int_inc (&ctx->failed);
}

static ppointer shutdown_worker (ppointer data)
{
	ShutdownDtorCtx *ctx = static_cast<ShutdownDtorCtx *> (data);

	p_uthread_set_local (ctx->key, ctx);
	p_atomic_int_inc (&ctx->ready);

	wait_for_stage (&ctx->go, 1);

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_shutdown_and_clear_test)
{
	/* Foreign p_uthread_clear_local(): identity-only, 4-pass re-arm + reuse, first p_uthread_current() in dtor */
	p_libsys_init ();

	P_TEST_CHECK (p_uthread_current () != NULL);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_uthread_current () != NULL);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);

	PUThreadKey *rearm_key	 = p_uthread_local_new (clear_rearm_dtor);
	PUThreadKey *reuse_key	 = p_uthread_local_new (count_dtor);
	PUThreadKey *current_key = p_uthread_local_new (clear_current_dtor);

	P_TEST_REQUIRE (rearm_key != NULL);
	P_TEST_REQUIRE (reuse_key != NULL);
	P_TEST_REQUIRE (current_key != NULL);

	ClearRearmCtx rctx;
	rctx.key   = rearm_key;
	rctx.calls = 0;

	p_uthread_set_local (rearm_key, &rctx);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (rctx.calls == 4);

	volatile pint reuse_calls = 0;

	p_uthread_set_local (reuse_key, const_cast<pint *> (&reuse_calls));
	P_TEST_CHECK (p_uthread_get_local (reuse_key) == &reuse_calls);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_atomic_int_add (&reuse_calls, 0) == 1);

	ClearCurrentCtx cur_ctx;
	cur_ctx.has_current = FALSE;

	p_uthread_set_local (current_key, &cur_ctx);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (cur_ctx.has_current == TRUE);

	p_uthread_local_free (rearm_key);
	p_uthread_local_free (reuse_key);
	p_uthread_local_free (current_key);

	p_libsys_shutdown ();

	/* Repeated init/shutdown cycles drain main-thread and detached-worker TLS with live primitives */
	for (pint cycle = 0; cycle < 3; ++cycle) {
		p_libsys_init ();

		ShutdownDtorCtx ctx;
		ctx.key	   = p_uthread_local_new (shutdown_dtor);
		ctx.calls  = 0;
		ctx.failed = 0;
		ctx.ready  = 0;
		ctx.go	   = 0;

		P_TEST_REQUIRE (ctx.key != NULL);

		for (pint i = 0; i < 2; ++i) {
			PUThread *thr = p_uthread_create (shutdown_worker, &ctx, FALSE, NULL);
			P_TEST_REQUIRE (thr != NULL);
			p_uthread_unref (thr);
		}

		wait_for_stage (&ctx.ready, 2);

		p_uthread_set_local (ctx.key, &ctx);
		p_uthread_local_free (ctx.key);

		p_atomic_int_inc (&ctx.go);

		p_libsys_shutdown ();

		if (ctx.calls != 3 || ctx.failed != 0) {
			printf ("%s:%d: expected 3 shutdown destructors with 0 failures, got %d (%d failed)\n",
				__FILE__,
				__LINE__,
				ctx.calls,
				ctx.failed);
			return -1;
		}
	}
}
P_TEST_CASE_END ()

/* clang-format off */
static pboolean oom_mem_fail = FALSE;
static pint	oom_mem_live = 0;
/* clang-format on */

extern "C" ppointer oom_mem_realloc (ppointer block, psize nbytes)
{
	pboolean was_null = (block == NULL) ? TRUE : FALSE;

	if (oom_mem_fail == TRUE)
		return NULL;

	ppointer ptr = (was_null == TRUE) ? malloc (nbytes) : realloc (block, nbytes);

	if (ptr != NULL && was_null == TRUE)
		++oom_mem_live;

	return ptr;
}

extern "C" ppointer oom_mem_alloc (psize nbytes)
{
	return oom_mem_realloc (NULL, nbytes);
}

extern "C" void oom_mem_free (ppointer block)
{
	if (block == NULL)
		return;

	--oom_mem_live;
	free (block);
}

static ppointer oom_noop_worker (ppointer data)
{
	P_UNUSED (data);

	return NULL;
}

P_TEST_CASE_BEGIN (puthread_tls_oom_and_leak_test)
{
	oom_mem_fail = FALSE;
	oom_mem_live = 0;

	PMemVTable vtable;
	vtable.f_malloc	 = oom_mem_alloc;
	vtable.f_realloc = oom_mem_realloc;
	vtable.f_free	 = oom_mem_free;

	p_libsys_init_full (&vtable);

	/* High key churn with early free drains cleanly on p_uthread_clear_local() */
	volatile pint churn_calls = 0;

	for (pint i = 0; i < 1024; ++i) {
		PUThreadKey *k = p_uthread_local_new (count_dtor);
		P_TEST_REQUIRE (k != NULL);
		p_uthread_set_local (k, const_cast<pint *> (&churn_calls));
		p_uthread_local_free (k);
	}

	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_atomic_int_add (&churn_calls, 0) == 1024);

	/* Public operations under OOM preserve existing entries and pending destructors */
	PUThreadKey  *keys[72];
	volatile pint counts[6];

	for (pint i = 0; i < 6; ++i)
		counts[i] = 0;

	for (pint i = 0; i < 72; ++i) {
		keys[i] = p_uthread_local_new (count_dtor);
		P_TEST_REQUIRE (keys[i] != NULL);
	}

	PUThread *cur = p_uthread_current ();
	P_TEST_REQUIRE (cur != NULL);

	for (pint i = 0; i < 4; ++i)
		p_uthread_set_local (keys[i], const_cast<pint *> (&counts[i]));

	p_uthread_local_free (keys[3]);
	keys[3] = p_uthread_local_new (count_dtor);
	P_TEST_REQUIRE (keys[3] != NULL);

	oom_mem_fail = TRUE;

	pboolean create_failed	= (p_uthread_create (oom_noop_worker, NULL, TRUE, NULL) == NULL) ? TRUE : FALSE;
	pboolean key_new_failed = (p_uthread_local_new (count_dtor) == NULL) ? TRUE : FALSE;
	pboolean cur_kept	= (p_uthread_current () == cur) ? TRUE : FALSE;
	pboolean live_read_ok	= (p_uthread_get_local (keys[0]) == &counts[0]) ? TRUE : FALSE;
	pboolean empty_read_ok	= (p_uthread_get_local (keys[4]) == NULL) ? TRUE : FALSE;

	p_uthread_set_local (keys[1], NULL);
	p_uthread_replace_local (keys[2], NULL);

	p_uthread_set_local (keys[3], const_cast<pint *> (&counts[4]));

	ppointer rec_val    = p_uthread_get_local (keys[3]);
	pboolean rec_stored = (rec_val == &counts[4]) ? TRUE : FALSE;
	pboolean rec_valid  = (rec_val == NULL || rec_stored == TRUE) ? TRUE : FALSE;

	pint	 failed_idx  = -1;
	pint	 stored_ok   = 0;
	pboolean sweep_valid = TRUE;

	for (pint i = 4; i < 72 && failed_idx < 0; ++i) {
		p_uthread_set_local (keys[i], const_cast<pint *> (&counts[5]));

		ppointer val = p_uthread_get_local (keys[i]);

		if (val == NULL)
			failed_idx = i;
		else if (val == &counts[5])
			++stored_ok;
		else
			sweep_valid = FALSE;
	}

	oom_mem_fail = FALSE;

	P_TEST_CHECK (create_failed == TRUE);
	P_TEST_CHECK (key_new_failed == TRUE);
	P_TEST_CHECK (cur_kept == TRUE);
	P_TEST_CHECK (live_read_ok == TRUE);
	P_TEST_CHECK (empty_read_ok == TRUE);
	P_TEST_CHECK (rec_valid == TRUE);
	P_TEST_CHECK (sweep_valid == TRUE);
	P_TEST_CHECK (p_uthread_get_local (keys[0]) == &counts[0]);
	P_TEST_CHECK (p_uthread_get_local (keys[1]) == NULL);
	P_TEST_CHECK (p_uthread_get_local (keys[2]) == NULL);
	P_TEST_CHECK (p_atomic_int_add (&counts[0], 0) == 0);
	P_TEST_CHECK (p_atomic_int_add (&counts[1], 0) == 0);
	P_TEST_CHECK (p_atomic_int_add (&counts[2], 0) == 1);
	P_TEST_CHECK (p_atomic_int_add (&counts[3], 0) == 0);
	P_TEST_CHECK (p_atomic_int_add (&counts[4], 0) == 0);
	P_TEST_CHECK (p_atomic_int_add (&counts[5], 0) == 0);

	/* Failed stores recover after allocator restoration and drain all pending destructors */
	if (rec_stored == FALSE) {
		p_uthread_set_local (keys[3], const_cast<pint *> (&counts[4]));
		P_TEST_CHECK (p_uthread_get_local (keys[3]) == &counts[4]);
	}

	if (failed_idx >= 0) {
		p_uthread_set_local (keys[failed_idx], const_cast<pint *> (&counts[5]));
		P_TEST_CHECK (p_uthread_get_local (keys[failed_idx]) == &counts[5]);
		++stored_ok;
	}

	P_TEST_CHECK (p_uthread_clear_local () == TRUE);
	P_TEST_CHECK (p_atomic_int_add (&counts[0], 0) == 1);
	P_TEST_CHECK (p_atomic_int_add (&counts[1], 0) == 0);
	P_TEST_CHECK (p_atomic_int_add (&counts[2], 0) == 1);
	P_TEST_CHECK (p_atomic_int_add (&counts[3], 0) == 1);
	P_TEST_CHECK (p_atomic_int_add (&counts[4], 0) == 1);
	P_TEST_CHECK (p_atomic_int_add (&counts[5], 0) == stored_ok);

	/* p_uthread_current() fails cleanly under OOM on an unattached thread and recovers */
	oom_mem_fail	  = TRUE;
	PUThread *oom_cur = p_uthread_current ();
	oom_mem_fail	  = FALSE;

	P_TEST_CHECK (oom_cur == NULL);
	P_TEST_CHECK (p_uthread_current () != NULL);
	P_TEST_CHECK (p_uthread_clear_local () == TRUE);

	for (pint i = 0; i < 72; ++i)
		p_uthread_local_free (keys[i]);

	p_libsys_shutdown ();

	if (oom_mem_live != 0) {
		printf ("%s:%d: expected 0 live allocations, got %d\n", __FILE__, __LINE__, oom_mem_live);
		return -1;
	}
}
P_TEST_CASE_END ()

P_TEST_SUITE_BEGIN()
{
	P_TEST_SUITE_RUN_CASE (puthread_nomem_test);
	P_TEST_SUITE_RUN_CASE (puthread_bad_input_test);
	P_TEST_SUITE_RUN_CASE (puthread_general_test);
	P_TEST_SUITE_RUN_CASE (puthread_nonjoinable_test);
	P_TEST_SUITE_RUN_CASE (puthread_lifecycle_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_replace_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_key_lifecycle_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_cleanup_passes_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_clear_local_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_concurrent_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_key_reuse_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_callback_safety_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_shutdown_and_clear_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_oom_and_leak_test);
}
P_TEST_SUITE_END()
