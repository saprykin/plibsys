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

#include "ptimeprofiler.h"
#include "ptimeprofiler-private.h"

#define INCL_DOSPROFILE
#define INCL_DOSERRORS
#include <os2.h>

static puint64 pp_time_profiler_freq = 0;

pboolean
p_time_profiler_get_ticks_internal (puint64 *ticks)
{
	QWORD tcounter;

	if (P_UNLIKELY (pp_time_profiler_freq == 0))
		return FALSE;

	if (P_UNLIKELY (DosTmrQueryTime (&tcounter) != NO_ERROR)) {
		P_ERROR ("PTimeProfiler::p_time_profiler_get_ticks_internal: DosTmrQueryTime() failed");
		return FALSE;
	}

	*ticks = (((puint64) tcounter.ulHi) << 32) | (puint64) tcounter.ulLo;

	return TRUE;
}

pboolean
p_time_profiler_elapsed_usecs_internal (const PTimeProfiler *profiler, puint64 *usecs)
{
	puint64 ticks;
	puint64 quot;
	puint64 rem;

	if (P_UNLIKELY (p_time_profiler_get_ticks_internal (&ticks) == FALSE))
		return FALSE;

	if (P_UNLIKELY (ticks < profiler->counter)) {
		P_WARNING ("PTimeProfiler::p_time_profiler_elapsed_usecs_internal: negative jitter");
		return FALSE;
	}

	ticks -= profiler->counter;

	quot = ticks / pp_time_profiler_freq;
	rem  = ticks % pp_time_profiler_freq;

	*usecs = quot * 1000000 + (rem * 1000000) / pp_time_profiler_freq;

	return TRUE;
}

void
p_time_profiler_init (void)
{
	ULONG freq;

	if (P_UNLIKELY (DosTmrQueryFreq (&freq) != NO_ERROR || freq == 0)) {
		P_ERROR ("PTimeProfiler::p_time_profiler_init: DosTmrQueryFreq() failed");
		return;
	}

	pp_time_profiler_freq = (puint64) freq;
}

void
p_time_profiler_shutdown (void)
{
	pp_time_profiler_freq = 0;
}
