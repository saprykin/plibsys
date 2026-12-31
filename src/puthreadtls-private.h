/*
 * The MIT License
 *
 * Copyright (C) 2026 Alexander Saprykin <saprykin.spb@gmail.com>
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

#ifndef PLIBSYS_HEADER_PUTHREADTLS_PRIVATE_H
#define PLIBSYS_HEADER_PUTHREADTLS_PRIVATE_H

#include "pmacros.h"
#include "ptypes.h"
#include "puthread.h"

P_BEGIN_DECLS

/* Native TLS root hooks:
 *   - p_uthread_tls_root_get(), p_uthread_tls_root_set(), and
 *     p_uthread_tls_root_has_dtor() are implemented by each
 *     src/puthread-*.c backend.
 *   - p_uthread_tls_root_error() is implemented by src/puthreadtls.c and
 *     returned by p_uthread_tls_root_get() only on backend query failure;
 *     it points to a static retired sentinel state so every read/write/detach
 *     path fails closed without overwriting the native root slot:
 *       NULL                       = confirmed empty
 *       p_uthread_tls_root_error() = backend query failed (retired sentinel)
 *       else                       = live PUThreadTlsState *
 */
extern ppointer	 p_uthread_tls_root_get (void);
extern pboolean	 p_uthread_tls_root_set (ppointer value);
extern pboolean	 p_uthread_tls_root_has_dtor (void);
extern ppointer	 p_uthread_tls_root_error (void);

/* Backend teardown callbacks (implemented by src/puthreadtls.c, called by src/puthread-*.c) */
extern void	 p_uthread_tls_cb_native_dtor (ppointer state_ptr);
extern PUThread *p_uthread_tls_cb_managed_exit (void);

/* Core lifecycle and thread-identity hooks (implemented by src/puthreadtls.c, called by src/puthread.c) */
extern pboolean	 p_uthread_tls_core_is_ready (void);
extern pboolean	 p_uthread_tls_core_can_init (void);
extern pboolean	 p_uthread_tls_core_init (void);
extern void	 p_uthread_tls_core_detach (void);
extern void	 p_uthread_tls_core_shutdown (void);
extern PUThread *p_uthread_tls_core_exit_get (void);
extern pboolean	 p_uthread_tls_core_current_get (PUThread **current_out);
extern pboolean	 p_uthread_tls_core_current_set (PUThread *thread);

P_END_DECLS

#endif /* PLIBSYS_HEADER_PUTHREADTLS_PRIVATE_H */
