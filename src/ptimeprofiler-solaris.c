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

#include "ptimeprofiler.h"
#include "ptimeprofiler-private.h"

#include <sys/time.h>

pboolean
p_time_profiler_get_ticks_internal (puint64 *ticks)
{
	hrtime_t val;

	val = gethrtime ();

#ifdef P_OS_HPUX
	if (P_UNLIKELY (val == (hrtime_t) -1)) {
		P_ERROR ("PTimeProfiler::p_time_profiler_get_ticks_internal: gethrtime() failed");
		return FALSE;
	}
#endif

	*ticks = (puint64) val;

	return TRUE;
}

pboolean
p_time_profiler_elapsed_usecs_internal (const PTimeProfiler *profiler, puint64 *usecs)
{
	puint64 now;
	puint64 diff;

	if (P_UNLIKELY (p_time_profiler_get_ticks_internal (&now) == FALSE))
		return FALSE;

	/*
	 * Modular half-range delta preserves ordering across 0 on signed
	 * hrtime_t and 2^63 wraparound, supporting forward intervals up to
	 * P_MAXINT64 nsecs while rejecting backward clock steps / negative
	 * jitter.
	 */
	diff = now - profiler->counter;

	if (P_UNLIKELY (diff > (puint64) P_MAXINT64))
		return FALSE;

	*usecs = diff / 1000;

	return TRUE;
}

void
p_time_profiler_init (void)
{
	/* Not required */
}

void
p_time_profiler_shutdown (void)
{
	/* Not required */
}
