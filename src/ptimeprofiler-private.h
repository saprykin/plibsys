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

#if !defined (PLIBSYS_H_INSIDE) && !defined (PLIBSYS_COMPILATION)
#  error "Header files shouldn't be included directly, consider using <plibsys.h> instead."
#endif

#ifndef PLIBSYS_HEADER_PTIMEPROFILER_PRIVATE_H
#define PLIBSYS_HEADER_PTIMEPROFILER_PRIVATE_H

#include "pmacros.h"
#include "ptimeprofiler.h"
#include "ptypes.h"

P_BEGIN_DECLS

/** Time profiler opaque data structure. */
struct PTimeProfiler_ {
	puint64	 counter; /**< Ticks counter.                         */
	pboolean valid;	  /**< Whether counter holds a valid reading. */
};

/*
 * Backend-provided functions (implemented by each src/ptimeprofiler-*.c).
 * Preconditions enforced by core callers in src/ptimeprofiler.c:
 * - p_time_profiler_get_ticks_internal() expects non-NULL ticks.
 * - p_time_profiler_elapsed_usecs_internal() expects non-NULL profiler and
 *   usecs with profiler->valid == TRUE; callers outside src/ptimeprofiler.c
 *   must go through p_time_profiler_try_elapsed_usecs().
 */
extern pboolean p_time_profiler_get_ticks_internal (puint64 *ticks);
extern pboolean p_time_profiler_elapsed_usecs_internal (const PTimeProfiler *profiler, puint64 *usecs);
extern void	p_time_profiler_init (void);
extern void	p_time_profiler_shutdown (void);

/*
 * Core helpers (implemented by src/ptimeprofiler.c):
 * - p_time_profiler_try_elapsed_usecs() validates profiler, usecs, and
 *   profiler->valid, then delegates to the backend. Returns TRUE and writes
 *   *usecs for valid non-negative intervals (including 0); returns FALSE
 *   (leaving *usecs unspecified) on invalid arguments/baseline, backend
 *   failure, or a clock reading strictly before the baseline.
 * - p_time_profiler_elapsed_modular_usecs() converts a signed-epoch / modular
 *   64-bit counter reading to elapsed microseconds (preconditions: divisor > 0,
 *   non-NULL usecs). Forward intervals up to P_MAXINT64 raw units are accepted;
 *   backward steps return FALSE.
 * - p_time_profiler_elapsed_scaled_usecs() converts a monotonic 64-bit counter
 *   reading to elapsed microseconds via numer / (denom * scale). Backward steps
 *   (now < last_counter) return FALSE. Preconditions: denom > 0, scale > 0,
 *   non-NULL usecs, and for now >= last_counter with ticks = now -
 *   last_counter, quot = ticks / denom, and rem = ticks % denom, the caller
 *   must ensure each of these fits in puint64:
 *   - rem * numer
 *   - (quot % scale) * numer + (rem * numer) / denom
 *   - the final elapsed microsecond count (including whole and fractional
 *     terms)
 */
extern pboolean p_time_profiler_try_elapsed_usecs (const PTimeProfiler *profiler, puint64 *usecs);
extern pboolean
p_time_profiler_elapsed_modular_usecs (puint64 last_counter, puint64 now, puint64 divisor, puint64 *usecs);
extern pboolean p_time_profiler_elapsed_scaled_usecs (puint64  last_counter,
						      puint64  now,
						      puint64  numer,
						      puint64  denom,
						      puint64  scale,
						      puint64 *usecs);

P_END_DECLS

#endif /* PLIBSYS_HEADER_PTIMEPROFILER_PRIVATE_H */
