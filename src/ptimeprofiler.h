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

/**
 * @file ptimeprofiler.h
 * @brief Time profiler
 * @author Alexander Saprykin
 *
 * #PTimeProfiler acts like a stopwatch: at any moment you can query how much
 * time has elapsed since the profiler was created or last reset with
 * p_time_profiler_reset(). Querying elapsed time does not modify the baseline.
 *
 * This profiler is useful to gather information about execution time for calls
 * or parts of the code. It can help to identify bottlenecks in your code.
 *
 * To start using a profiler create a new one with p_time_profiler_new() and
 * call p_time_profiler_elapsed_usecs() to get elapsed time since creation or
 * the last reset. If you need to restart measurement from the current moment,
 * use p_time_profiler_reset(). Remove a profiler with p_time_profiler_free().
 *
 * All functions require an initialized library (after p_libsys_init() and
 * before p_libsys_shutdown()). Profilers must be freed before
 * p_libsys_shutdown().
 */

#if !defined (PLIBSYS_H_INSIDE) && !defined (PLIBSYS_COMPILATION)
#  error "Header files shouldn't be included directly, consider using <plibsys.h> instead."
#endif

#ifndef PLIBSYS_HEADER_PTIMEPROFILER_H
#define PLIBSYS_HEADER_PTIMEPROFILER_H

#include <pmacros.h>
#include <ptypes.h>

P_BEGIN_DECLS

/** Time profiler opaque data structure. */
/* clang-format off */
typedef struct PTimeProfiler_ PTimeProfiler;
/* clang-format on */

/**
 * @brief Creates a new #PTimeProfiler object.
 * @return Pointer to a newly created #PTimeProfiler object, or NULL on memory
 * allocation failure.
 * @since 0.0.1
 *
 * If the initial clock read fails during an initialized library lifetime, an
 * allocated profiler is still returned, but p_time_profiler_elapsed_usecs()
 * returns 0 until a subsequent p_time_profiler_reset() succeeds.
 */
P_LIB_API PTimeProfiler *p_time_profiler_new (void);

/**
 * @brief Resets the #PTimeProfiler baseline to the current moment.
 * @param profiler Time profiler to reset, or NULL (no-op).
 * @since 0.0.1
 *
 * After a successful reset the time profiler counts elapsed time from that
 * moment. If reading the clock fails, the previous baseline is invalidated so
 * p_time_profiler_elapsed_usecs() returns 0 until a later reset succeeds.
 */
P_LIB_API void		 p_time_profiler_reset (PTimeProfiler *profiler);

/**
 * @brief Calculates elapsed time since creation or the last reset.
 * @param profiler Time profiler to calculate elapsed time for, or NULL.
 * @return Microseconds elapsed since creation or the last reset, or 0 on error
 * or backward clock step.
 * @since 0.0.1
 *
 * This call does not modify the profiler's baseline. It returns 0 if
 * @a profiler is NULL, has an invalid baseline, the clock read fails, or the
 * clock reads strictly before the baseline. A failed read preserves the last
 * good baseline for future calls. A valid elapsed interval may also
 * legitimately be 0.
 *
 * On the Windows 32-bit GetTickCount() fallback, intervals are measured modulo
 * 2^32 ms (~49.7 days) and backward jitter cannot be distinguished from
 * rollover.
 */
P_LIB_API puint64	 p_time_profiler_elapsed_usecs (const PTimeProfiler *profiler);

/**
 * @brief Frees #PTimeProfiler object.
 * @param profiler #PTimeProfiler to free, or NULL (no-op).
 * @since 0.0.1
 *
 * Must be called before p_libsys_shutdown() for every non-NULL profiler.
 */
P_LIB_API void		 p_time_profiler_free (PTimeProfiler *profiler);

P_END_DECLS

#endif /* PLIBSYS_HEADER_PTIMEPROFILER_H */
