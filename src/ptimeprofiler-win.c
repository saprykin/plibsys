/*
 * The MIT License
 *
 * Copyright (C) 2015-2026 Alexander Saprykin <saprykin.spb@gmail.com>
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

/* https://msdn.microsoft.com/ru-ru/library/windows/desktop/dn553408(v=vs.85).aspx */

#include "ptimeprofiler.h"
#include "ptimeprofiler-private.h"

typedef puint64 (WINAPI *PWin32Tick64Func) (void);
typedef DWORD (WINAPI *PWin32Tick32Func) (void);
typedef pboolean (*PWin32TicksFunc) (puint64 *ticks);
typedef pboolean (*PWin32ElapsedFunc) (puint64 last_counter, puint64 *usecs);

static PWin32Tick64Func	 pp_time_profiler_tick64_func  = NULL;
static PWin32Tick32Func	 pp_time_profiler_tick32_func  = NULL;
static PWin32TicksFunc	 pp_time_profiler_ticks_func   = NULL;
static PWin32ElapsedFunc pp_time_profiler_elapsed_func = NULL;
static puint64		 pp_time_profiler_freq	       = 0;

static pboolean pp_time_profiler_get_hr_ticks (puint64 *ticks);
static pboolean pp_time_profiler_get_tick64 (puint64 *ticks);
static pboolean pp_time_profiler_get_tick32 (puint64 *ticks);
static pboolean pp_time_profiler_elapsed_hr (puint64 last_counter, puint64 *usecs);
static pboolean pp_time_profiler_elapsed_tick64 (puint64 last_counter, puint64 *usecs);
static pboolean pp_time_profiler_elapsed_tick (puint64 last_counter, puint64 *usecs);

static pboolean
pp_time_profiler_get_hr_ticks (puint64 *ticks)
{
	LARGE_INTEGER tcounter;

	if (P_UNLIKELY (QueryPerformanceCounter (&tcounter) == FALSE)) {
		P_ERROR ("PTimeProfiler::pp_time_profiler_get_hr_ticks: QueryPerformanceCounter() failed");
		return FALSE;
	}

	*ticks = (puint64) tcounter.QuadPart;

	return TRUE;
}

static pboolean
pp_time_profiler_get_tick64 (puint64 *ticks)
{
	if (P_UNLIKELY (pp_time_profiler_tick64_func == NULL))
		return FALSE;

	*ticks = pp_time_profiler_tick64_func ();

	return TRUE;
}

static pboolean
pp_time_profiler_get_tick32 (puint64 *ticks)
{
	if (P_UNLIKELY (pp_time_profiler_tick32_func == NULL))
		return FALSE;

	*ticks = (puint64) pp_time_profiler_tick32_func ();

	return TRUE;
}

static pboolean
pp_time_profiler_elapsed_hr (puint64 last_counter, puint64 *usecs)
{
	puint64 ticks;
	puint64 quot;
	puint64 rem;

	if (P_UNLIKELY (pp_time_profiler_freq == 0 || pp_time_profiler_get_hr_ticks (&ticks) == FALSE ||
			ticks < last_counter))
		return FALSE;

	ticks -= last_counter;
	quot = ticks / pp_time_profiler_freq;
	rem  = ticks % pp_time_profiler_freq;

	*usecs = quot * 1000000 + (rem * 1000000) / pp_time_profiler_freq;

	return TRUE;
}

static pboolean
pp_time_profiler_elapsed_tick64 (puint64 last_counter, puint64 *usecs)
{
	puint64 ticks;

	if (P_UNLIKELY (pp_time_profiler_get_tick64 (&ticks) == FALSE || ticks < last_counter))
		return FALSE;

	*usecs = (ticks - last_counter) * 1000;

	return TRUE;
}

static pboolean
pp_time_profiler_elapsed_tick (puint64 last_counter, puint64 *usecs)
{
	puint64 val;

	if (P_UNLIKELY (pp_time_profiler_get_tick32 (&val) == FALSE))
		return FALSE;

	/*
	 * 32-bit GetTickCount() measures intervals modulo 2^32 ms (~49.7 days)
	 * and cannot distinguish backward jitter from counter rollover.
	 */
	*usecs = ((puint64) ((puint32) val - (puint32) last_counter)) * 1000;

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
	if (P_UNLIKELY (pp_time_profiler_elapsed_func == NULL))
		return FALSE;

	return pp_time_profiler_elapsed_func (profiler->counter, usecs);
}

void
p_time_profiler_init (void)
{
	LARGE_INTEGER tcounter;
	HMODULE	      hmodule;
	pboolean      has_qpc;

	has_qpc = (QueryPerformanceCounter (&tcounter) != 0) ? TRUE : FALSE;

	if (has_qpc == TRUE) {
		if (P_UNLIKELY (QueryPerformanceFrequency (&tcounter) == 0 || tcounter.QuadPart <= 0)) {
			P_ERROR ("PTimeProfiler::p_time_profiler_init: QueryPerformanceFrequency() failed");
			has_qpc = FALSE;
		} else {
			pp_time_profiler_freq	      = (puint64) tcounter.QuadPart;
			pp_time_profiler_ticks_func   = pp_time_profiler_get_hr_ticks;
			pp_time_profiler_elapsed_func = pp_time_profiler_elapsed_hr;
		}
	}

	if (P_UNLIKELY (has_qpc == FALSE)) {
		hmodule = GetModuleHandleA ("kernel32.dll");

		if (P_UNLIKELY (hmodule == NULL)) {
			P_ERROR ("PTimeProfiler::p_time_profiler_init: failed to load kernel32.dll module");
			return;
		}

		pp_time_profiler_tick64_func = (PWin32Tick64Func) GetProcAddress (hmodule, "GetTickCount64");

		if (pp_time_profiler_tick64_func != NULL) {
			pp_time_profiler_ticks_func   = pp_time_profiler_get_tick64;
			pp_time_profiler_elapsed_func = pp_time_profiler_elapsed_tick64;
		} else {
			pp_time_profiler_tick32_func = (PWin32Tick32Func) GetProcAddress (hmodule, "GetTickCount");

			if (pp_time_profiler_tick32_func != NULL) {
				pp_time_profiler_ticks_func   = pp_time_profiler_get_tick32;
				pp_time_profiler_elapsed_func = pp_time_profiler_elapsed_tick;
			} else {
				P_ERROR ("PTimeProfiler::p_time_profiler_init: no reliable tick counter");
				pp_time_profiler_ticks_func   = NULL;
				pp_time_profiler_elapsed_func = NULL;
			}
		}
	}
}

void
p_time_profiler_shutdown (void)
{
	pp_time_profiler_freq	      = 0;
	pp_time_profiler_tick64_func  = NULL;
	pp_time_profiler_tick32_func  = NULL;
	pp_time_profiler_ticks_func   = NULL;
	pp_time_profiler_elapsed_func = NULL;
}
