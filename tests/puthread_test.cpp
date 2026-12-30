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

P_TEST_SUITE_BEGIN()
{
	P_TEST_SUITE_RUN_CASE (puthread_nomem_test);
	P_TEST_SUITE_RUN_CASE (puthread_bad_input_test);
	P_TEST_SUITE_RUN_CASE (puthread_general_test);
	P_TEST_SUITE_RUN_CASE (puthread_nonjoinable_test);
	P_TEST_SUITE_RUN_CASE (puthread_tls_test);
}
P_TEST_SUITE_END()
