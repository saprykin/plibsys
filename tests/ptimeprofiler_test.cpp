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

static puint64 wait_for_elapsed_usecs (const PTimeProfiler *profiler)
{
	puint64 elapsed;
	pint	attempts;

	p_uthread_sleep (1200);
	elapsed = p_time_profiler_elapsed_usecs (profiler);

	for (attempts = 0; elapsed == 0 && attempts < 10; ++attempts) {
		p_uthread_sleep (200);
		elapsed = p_time_profiler_elapsed_usecs (profiler);
	}

	return elapsed;
}

extern "C" ppointer pmem_alloc (psize nbytes)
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

P_TEST_CASE_BEGIN (ptimeprofiler_nomem_test)
{
	p_libsys_init ();

	PMemVTable vtable;

	vtable.f_free	 = pmem_free;
	vtable.f_malloc	 = pmem_alloc;
	vtable.f_realloc = pmem_realloc;

	P_TEST_CHECK (p_mem_set_vtable (&vtable) == TRUE);

	P_TEST_CHECK (p_time_profiler_new () == NULL);

	p_mem_restore_vtable ();

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

P_TEST_CASE_BEGIN (ptimeprofiler_bad_input_test)
{
	p_libsys_init ();

	P_TEST_CHECK (p_time_profiler_elapsed_usecs (NULL) == 0);
	p_time_profiler_reset (NULL);
	p_time_profiler_free (NULL);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

P_TEST_CASE_BEGIN (ptimeprofiler_general_test)
{
	const puint64  max_expected_usecs = (puint64) 3600 * 1000000;
	PTimeProfiler *profiler		  = NULL;
	PTimeProfiler *older		  = NULL;
	PTimeProfiler *younger		  = NULL;
	puint64	       before_reset;
	puint64	       after_reset;
	puint64	       older_elapsed;
	puint64	       younger_elapsed;

	p_libsys_init ();

	profiler = p_time_profiler_new ();
	P_TEST_REQUIRE (profiler != NULL);

	before_reset = wait_for_elapsed_usecs (profiler);
	P_TEST_CHECK (before_reset > 0);
	P_TEST_CHECK (before_reset < max_expected_usecs);

	p_time_profiler_reset (profiler);
	after_reset = p_time_profiler_elapsed_usecs (profiler);
	P_TEST_CHECK (after_reset < before_reset);

	p_time_profiler_free (profiler);

	older = p_time_profiler_new ();
	P_TEST_REQUIRE (older != NULL);
	p_uthread_sleep (50);
	younger = p_time_profiler_new ();
	P_TEST_REQUIRE (younger != NULL);

	/* Read the younger profiler first so preemption cannot invert the check. */
	younger_elapsed = p_time_profiler_elapsed_usecs (younger);
	older_elapsed	= p_time_profiler_elapsed_usecs (older);
	P_TEST_CHECK (younger_elapsed < max_expected_usecs);
	P_TEST_CHECK (older_elapsed < max_expected_usecs);
	P_TEST_CHECK (older_elapsed >= younger_elapsed);

	p_time_profiler_free (younger);
	p_time_profiler_free (older);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

P_TEST_CASE_BEGIN (ptimeprofiler_reinit_test)
{
	const puint64  max_expected_usecs = (puint64) 3600 * 1000000;
	PTimeProfiler *profiler		  = NULL;
	puint64	       elapsed;

	p_libsys_init ();

	profiler = p_time_profiler_new ();
	P_TEST_REQUIRE (profiler != NULL);
	p_time_profiler_free (profiler);

	p_libsys_shutdown ();

	p_libsys_init ();

	profiler = p_time_profiler_new ();
	P_TEST_REQUIRE (profiler != NULL);

	elapsed = wait_for_elapsed_usecs (profiler);
	P_TEST_CHECK (elapsed > 0);
	P_TEST_CHECK (elapsed < max_expected_usecs);

	p_time_profiler_free (profiler);

	p_libsys_shutdown ();
}
P_TEST_CASE_END ()

P_TEST_SUITE_BEGIN()
{
	P_TEST_SUITE_RUN_CASE (ptimeprofiler_nomem_test);
	P_TEST_SUITE_RUN_CASE (ptimeprofiler_bad_input_test);
	P_TEST_SUITE_RUN_CASE (ptimeprofiler_general_test);
	P_TEST_SUITE_RUN_CASE (ptimeprofiler_reinit_test);
}
P_TEST_SUITE_END()
