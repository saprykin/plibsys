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

#define PATOMIC_ORDER_LOCK_FREE_ROUNDS 20000
#define PATOMIC_ORDER_SIMULATED_ROUNDS 500

PMutex	      *fence_mutex	= NULL;
PCondVariable *fence_cond	= NULL;
pint	       fence_arrived	= 0;
pint	       fence_generation = 0;
pint	       buf_values[2]	= {0};
pint	       buf_results[2]	= {0};
ppointer       buf_pvalues[2]	= {0};
ppointer       buf_presults[2]	= {0};
pint	       violations[4]	= {0};

static void    test_order_barrier (void)
{
	pint generation;

	P_TEST_REQUIRE (p_mutex_lock (fence_mutex) == TRUE);
	generation = fence_generation;

	if (++fence_arrived == 2) {
		fence_arrived = 0;
		++fence_generation;
		P_TEST_REQUIRE (p_cond_variable_broadcast (fence_cond) == TRUE);
	} else {
		while (generation == fence_generation)
			P_TEST_REQUIRE (p_cond_variable_wait (fence_cond, fence_mutex) == TRUE);
	}

	P_TEST_REQUIRE (p_mutex_unlock (fence_mutex) == TRUE);
}

static void *test_order_thread (void *data)
{
	pint	 index	= PPOINTER_TO_INT (data);
	pint	 other	= 1 - index;
	pint	 rounds = p_atomic_is_lock_free () ? PATOMIC_ORDER_LOCK_FREE_ROUNDS : PATOMIC_ORDER_SIMULATED_ROUNDS;
	ppointer one	= PINT_TO_POINTER (1);

	for (pint i = 0; i < rounds; ++i) {
		if (index == 0) {
			p_atomic_int_set (&buf_values[0], 0);
			p_atomic_int_set (&buf_values[1], 0);
			p_atomic_pointer_set (&buf_pvalues[0], NULL);
			p_atomic_pointer_set (&buf_pvalues[1], NULL);
		}

		test_order_barrier ();

		if ((i & 1) == 0) {
			/* Store buffering (SB): both loads returning zero is forbidden. */
			p_atomic_int_set (&buf_values[index], 1);
			buf_results[index] = p_atomic_int_get (&buf_values[other]);
			p_atomic_pointer_set (&buf_pvalues[index], one);
			buf_presults[index] = p_atomic_pointer_get (&buf_pvalues[other]);
		} else {
			/* Load buffering (LB): both loads returning one is forbidden. */
			buf_results[index] = p_atomic_int_get (&buf_values[other]);
			p_atomic_int_set (&buf_values[index], 1);
			buf_presults[index] = p_atomic_pointer_get (&buf_pvalues[other]);
			p_atomic_pointer_set (&buf_pvalues[index], one);
		}

		test_order_barrier ();

		if (index == 0) {
			if ((i & 1) == 0) {
				if (buf_results[0] == 0 && buf_results[1] == 0)
					++violations[0];
				if (buf_presults[0] == NULL && buf_presults[1] == NULL)
					++violations[1];
			} else {
				if (buf_results[0] == 1 && buf_results[1] == 1)
					++violations[2];
				if (buf_presults[0] == one && buf_presults[1] == one)
					++violations[3];
			}
		}
	}

	p_uthread_exit (0);

	return NULL;
}

P_TEST_CASE_BEGIN (patomic_general_test)
{
	p_libsys_init ();

	(void) p_atomic_is_lock_free ();

	pint atomic_int = 0;
	p_atomic_int_set (&atomic_int, 10);

	P_TEST_CHECK (p_atomic_int_add (&atomic_int, 5) == 10);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 15);

	p_atomic_int_add (&atomic_int, -5);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 10);

	p_atomic_int_inc (&atomic_int);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 11);

	P_TEST_CHECK (p_atomic_int_dec_and_test (&atomic_int) == FALSE);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 10);

	P_TEST_CHECK (p_atomic_int_compare_and_exchange (&atomic_int, 10, -10) == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == -10);
	P_TEST_CHECK (p_atomic_int_compare_and_exchange (&atomic_int, 10, 20) == FALSE);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == -10);

	p_atomic_int_inc (&atomic_int);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == -9);

	p_atomic_int_set (&atomic_int, 4);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 4);

	P_TEST_CHECK (p_atomic_int_xor ((puint *) &atomic_int, (puint) 1) == 4);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 5);

	P_TEST_CHECK (p_atomic_int_or ((puint *) &atomic_int, (puint) 2) == 5);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 7);

	P_TEST_CHECK (p_atomic_int_and ((puint *) &atomic_int, (puint) 1) == 7);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 1);

	p_atomic_int_set (&atomic_int, 51);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 51);

	for (pint i = 51; i > 1; --i) {
		P_TEST_CHECK (p_atomic_int_dec_and_test (&atomic_int) == FALSE);
		P_TEST_CHECK (p_atomic_int_get (&atomic_int) == (i - 1));
	}

	P_TEST_CHECK (p_atomic_int_dec_and_test (&atomic_int) == TRUE);
	P_TEST_CHECK (p_atomic_int_get (&atomic_int) == 0);

	ppointer atomic_pointer = NULL;
	p_atomic_pointer_set (&atomic_pointer, PUINT_TO_POINTER (P_MAXSIZE));
	P_TEST_CHECK (p_atomic_pointer_get (&atomic_pointer) == PUINT_TO_POINTER (P_MAXSIZE));

	p_atomic_pointer_set (&atomic_pointer, PUINT_TO_POINTER (100));
	P_TEST_CHECK (p_atomic_pointer_get (&atomic_pointer) == PUINT_TO_POINTER (100));
	P_TEST_CHECK (p_atomic_pointer_add (&atomic_pointer, (pssize) 100) == 100);
	P_TEST_CHECK (p_atomic_pointer_get (&atomic_pointer) == PUINT_TO_POINTER (200));

	p_atomic_pointer_set (&atomic_pointer, PINT_TO_POINTER (4));
	P_TEST_CHECK (p_atomic_pointer_get (&atomic_pointer) == PINT_TO_POINTER (4));

	P_TEST_CHECK (p_atomic_pointer_xor (&atomic_pointer, (psize) 1) == 4);
	P_TEST_CHECK (p_atomic_pointer_get (&atomic_pointer) == PINT_TO_POINTER (5));

	P_TEST_CHECK (p_atomic_pointer_or (&atomic_pointer, (psize) 2) == 5);
	P_TEST_CHECK (p_atomic_pointer_get (&atomic_pointer) == PINT_TO_POINTER (7));

	P_TEST_CHECK (p_atomic_pointer_and (&atomic_pointer, (psize) 1) == 7);
	P_TEST_CHECK (p_atomic_pointer_get (&atomic_pointer) == PINT_TO_POINTER (1));

	P_TEST_CHECK (p_atomic_pointer_compare_and_exchange (&atomic_pointer, PUINT_TO_POINTER (1), NULL) == TRUE);
	P_TEST_CHECK (p_atomic_pointer_get (&atomic_pointer) == NULL);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

P_TEST_CASE_BEGIN (patomic_order_test)
{
	PUThread *threads[2];

	p_libsys_init ();

	fence_mutex = p_mutex_new ();
	fence_cond  = p_cond_variable_new ();

	P_TEST_REQUIRE (fence_mutex != NULL);
	P_TEST_REQUIRE (fence_cond != NULL);

	for (pint i = 0; i < 2; ++i) {
		threads[i] = p_uthread_create ((PUThreadFunc) test_order_thread, PINT_TO_POINTER (i), TRUE, NULL);
		P_TEST_REQUIRE (threads[i] != NULL);
	}

	for (pint i = 0; i < 2; ++i) {
		P_TEST_CHECK (p_uthread_join (threads[i]) == 0);
		p_uthread_unref (threads[i]);
	}

	P_TEST_CHECK (violations[0] == 0); /* Integer SB */
	P_TEST_CHECK (violations[1] == 0); /* Pointer SB */
	P_TEST_CHECK (violations[2] == 0); /* Integer LB */
	P_TEST_CHECK (violations[3] == 0); /* Pointer LB */

	p_cond_variable_free (fence_cond);
	p_mutex_free (fence_mutex);
	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

P_TEST_SUITE_BEGIN()
{
	P_TEST_SUITE_RUN_CASE (patomic_general_test);
	P_TEST_SUITE_RUN_CASE (patomic_order_test);
}
P_TEST_SUITE_END()
