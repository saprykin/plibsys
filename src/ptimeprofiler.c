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
#include "ptimeprofiler.h"
#include "ptimeprofiler-private.h"

P_LIB_API PTimeProfiler *
p_time_profiler_new (void)
{
	PTimeProfiler *ret;

	if (P_UNLIKELY ((ret = p_malloc0 (sizeof (PTimeProfiler))) == NULL)) {
		P_ERROR ("PTimeProfiler: failed to allocate memory");
		return NULL;
	}

	ret->valid = p_time_profiler_get_ticks_internal (&ret->counter);

	return ret;
}

P_LIB_API void
p_time_profiler_reset (PTimeProfiler *profiler)
{
	puint64 counter;

	if (P_UNLIKELY (profiler == NULL))
		return;

	if (P_LIKELY (p_time_profiler_get_ticks_internal (&counter) == TRUE)) {
		profiler->counter = counter;
		profiler->valid	  = TRUE;
	} else {
		profiler->counter = 0;
		profiler->valid	  = FALSE;
	}
}

pboolean
p_time_profiler_elapsed_modular_usecs (puint64 last_counter, puint64 now, puint64 divisor, puint64 *usecs)
{
	puint64 diff;

	/*
	 * Modular half-range delta preserves ordering across 0 on signed
	 * counters and 2^63 wraparound, supporting forward intervals up to
	 * P_MAXINT64 raw units while rejecting backward clock steps. Divide
	 * after subtraction so sub-microsecond steps are neither rounded up
	 * nor masked.
	 */
	diff = now - last_counter;

	if (P_UNLIKELY (diff > (puint64) P_MAXINT64))
		return FALSE;

	*usecs = diff / divisor;

	return TRUE;
}

pboolean
p_time_profiler_elapsed_scaled_usecs (puint64  last_counter,
				      puint64  now,
				      puint64  numer,
				      puint64  denom,
				      puint64  scale,
				      puint64 *usecs)
{
	puint64 ticks;
	puint64 quot;
	puint64 rem;

	if (P_UNLIKELY (now < last_counter))
		return FALSE;

	/*
	 * Split ticks by denom, then quot by scale, into whole and fractional
	 * terms to preserve exact integer floor division without multiplying
	 * the full tick count by numer. Overflow-freedom relies on the
	 * preconditions documented in ptimeprofiler-private.h.
	 */
	ticks = now - last_counter;
	quot  = ticks / denom;
	rem   = ticks % denom;

	*usecs = (quot / scale) * numer + ((quot % scale) * numer + (rem * numer) / denom) / scale;

	return TRUE;
}

pboolean
p_time_profiler_try_elapsed_usecs (const PTimeProfiler *profiler, puint64 *usecs)
{
	if (P_UNLIKELY (profiler == NULL || usecs == NULL || profiler->valid == FALSE))
		return FALSE;

	return p_time_profiler_elapsed_usecs_internal (profiler, usecs);
}

P_LIB_API puint64
p_time_profiler_elapsed_usecs (const PTimeProfiler *profiler)
{
	puint64 usecs;

	if (P_UNLIKELY (p_time_profiler_try_elapsed_usecs (profiler, &usecs) == FALSE))
		return 0;

	return usecs;
}

P_LIB_API void
p_time_profiler_free (PTimeProfiler *profiler)
{
	p_free (profiler);
}
