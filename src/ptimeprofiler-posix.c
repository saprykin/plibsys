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

#include "ptimeprofiler.h"
#include "ptimeprofiler-private.h"

#include <unistd.h>
#include <time.h>
#include <sys/time.h>

#ifdef P_OS_IRIX
#  define PLIBSYS_TIME_PROFILER_USE_CLOCK_GETTIME 1
#  define PLIBSYS_TIME_PROFILER_CLOCK_ID	  CLOCK_SGI_CYCLE
#elif defined (CLOCK_MONOTONIC) && defined (_POSIX_MONOTONIC_CLOCK) && \
	((_POSIX_MONOTONIC_CLOCK - 0 > 0) ||                           \
	 ((_POSIX_MONOTONIC_CLOCK - 0 == 0) && defined (_SC_MONOTONIC_CLOCK)))
#  define PLIBSYS_TIME_PROFILER_USE_CLOCK_GETTIME 1
#  define PLIBSYS_TIME_PROFILER_CLOCK_ID	  CLOCK_MONOTONIC
#endif

typedef pboolean (*PPOSIXTicksFunc) (puint64 *ticks);

static PPOSIXTicksFunc pp_time_profiler_ticks_func = NULL;

/* clang-format off */
#ifdef PLIBSYS_TIME_PROFILER_USE_CLOCK_GETTIME
static pboolean pp_time_profiler_get_ticks_clock (puint64 *ticks);
#endif

static pboolean pp_time_profiler_get_ticks_gtod (puint64 *ticks);
/* clang-format on */

#ifdef PLIBSYS_TIME_PROFILER_USE_CLOCK_GETTIME
static pboolean
pp_time_profiler_get_ticks_clock (puint64 *ticks)
{
	struct timespec ts;

	if (P_UNLIKELY (clock_gettime (PLIBSYS_TIME_PROFILER_CLOCK_ID, &ts) != 0)) {
		P_ERROR ("PTimeProfiler::pp_time_profiler_get_ticks_clock: clock_gettime() failed");
		return FALSE;
	}

	*ticks = (puint64) ts.tv_sec * 1000000000 + (puint64) ts.tv_nsec;

	return TRUE;
}
#endif

static pboolean
pp_time_profiler_get_ticks_gtod (puint64 *ticks)
{
	struct timeval tv;

	if (P_UNLIKELY (gettimeofday (&tv, NULL) != 0)) {
		P_ERROR ("PTimeProfiler::pp_time_profiler_get_ticks_gtod: gettimeofday() failed");
		return FALSE;
	}

	*ticks = (puint64) tv.tv_sec * 1000000000 + (puint64) tv.tv_usec * 1000;

	return TRUE;
}

pboolean
p_time_profiler_get_ticks_internal (puint64 *ticks)
{
	if (P_UNLIKELY (pp_time_profiler_ticks_func == NULL))
		return FALSE;

	return pp_time_profiler_ticks_func (ticks);
}

pboolean
p_time_profiler_elapsed_usecs_internal (const PTimeProfiler *profiler, puint64 *usecs)
{
	puint64 ticks;
	puint64 diff;

	if (P_UNLIKELY (p_time_profiler_get_ticks_internal (&ticks) == FALSE))
		return FALSE;

	/*
	 * Modular half-range delta preserves ordering across the Unix epoch
	 * and 2^63 wraparound, supporting forward intervals up to P_MAXINT64
	 * nsecs while rejecting backward clock steps. Divide after subtraction
	 * so sub-microsecond steps are neither rounded up nor masked.
	 */
	diff = ticks - profiler->counter;

	if (P_UNLIKELY (diff > (puint64) P_MAXINT64))
		return FALSE;

	*usecs = diff / 1000;

	return TRUE;
}

void
p_time_profiler_init (void)
{
#ifdef PLIBSYS_TIME_PROFILER_USE_CLOCK_GETTIME
	struct timespec ts;
	pboolean	use_clock;

#  ifdef P_OS_IRIX
	use_clock = TRUE;
#  elif (_POSIX_MONOTONIC_CLOCK - 0 > 0)
	use_clock = TRUE;
#  else
	use_clock = (sysconf (_SC_MONOTONIC_CLOCK) > 0) ? TRUE : FALSE;
#  endif

	if (use_clock == TRUE) {
		if (P_LIKELY (clock_gettime (PLIBSYS_TIME_PROFILER_CLOCK_ID, &ts) == 0)) {
			pp_time_profiler_ticks_func = pp_time_profiler_get_ticks_clock;
			return;
		}

		P_WARNING ("PTimeProfiler::p_time_profiler_init: clock_gettime() failed, using gettimeofday()");
	}
#endif

	pp_time_profiler_ticks_func = pp_time_profiler_get_ticks_gtod;
}

void
p_time_profiler_shutdown (void)
{
	pp_time_profiler_ticks_func = NULL;
}
