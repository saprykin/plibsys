/*
 * The MIT License
 *
 * Copyright (C) 2010-2026 Alexander Saprykin <saprykin.spb@gmail.com>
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

/*
 * Unified thread-local storage (TLS) layer.
 *
 * Each threading backend supplies a single native TLS root slot through
 * p_uthread_tls_root_get() and p_uthread_tls_root_set() and reports whether
 * that slot invokes a native thread-exit destructor via
 * p_uthread_tls_root_has_dtor(). On query failure p_uthread_tls_root_get()
 * returns the static retired sentinel from p_uthread_tls_root_error() so
 * callers fail closed without overwriting the native root slot. That slot
 * holds a per-thread PUThreadTlsState containing:
 *
 *   - current: the thread's PUThread * identity (managed or foreign).
 *   - low:     dense array for recycled key IDs 0..63 (grows 4..64).
 *   - high:    open-addressed hash table (linear probing) for IDs >= 64
 *              (starts at 8 slots, rehashes above 75% load).
 *   - retired: list of displaced old-generation (destroy, value) pairs
 *              waiting for thread-exit drain.
 *   - flags/cb_depth: CLEANING, RETIRED, active pass (0..4), and nested
 *              destroy-callback depth.
 *
 * Key management is serialized by pp_uthread_key_mutex. Each PUThreadKey
 * combines a recycled 32-bit ID (4-slot inline freelist plus heap overflow)
 * with a monotonic non-zero 64-bit stamp to detect ID reuse and an
 * init-cycle epoch to reject stale handles after shutdown/re-init.
 *
 * Teardown separates three operations: free releases memory without running
 * destructors, drain runs up to PP_UTHREAD_TLS_MAX_CLEANS (4) destructor
 * passes while keeping the root attached, and detach drains the state,
 * clears the native root slot, and frees the state (or marks it RETIRED if
 * clearing the root fails). Each drain pass snapshots eligible low slots as a
 * 64-bit mask before draining retired entries, then drains low entries from
 * the snapshot and high entries via clean_gen pass tags (restarting the scan
 * if a destructor rehashes high). Keys re-armed during a pass wait for the
 * next pass.
 *
 * The private API in puthreadtls-private.h is grouped by prefix:
 *   - p_uthread_tls_root_*: native root slot contract.
 *   - p_uthread_tls_cb_*:   teardown callbacks called by backends for
 *     managed or foreign thread exit.
 *   - p_uthread_tls_core_*: lifecycle and thread-identity hooks called by
 *     puthread.c.
 *
 * Per-thread state machine and transitions:
 *
 *   [UNATTACHED] (root == NULL)
 *       |  p_uthread_set_local() / p_uthread_replace_local() (val != NULL)
 *       |  or p_uthread_tls_core_current_set()
 *       v
 *   [ACTIVE] (flags == 0, cb_depth == 0)          <--+
 *       |                                            ^
 *       | p_uthread_replace_local() calls free_func  | cb_depth returns to 0
 *       v                                            |
 *   [ACTIVE + IN_CALLBACK] (flags == 0, cb_depth >= 1)
 *
 *   [ACTIVE]
 *       |  pp_uthread_tls_state_detach() (one-way; never returns to ACTIVE)
 *       v
 *   [CLEANING]
 *       |  CLEANING set; clean_pass cycles 1..4 then resets to 0;
 *       |  in ordinary teardown (entered at cb_depth == 0), cb_depth
 *       |  is 0 between destructors and >= 1 inside destructors
 *       |
 *       +------------------------------------------+
 *       | p_uthread_tls_root_set(NULL) OK          | p_uthread_tls_root_set(NULL) fails
 *       v                                          v
 *   [UNATTACHED]                               [RETIRED]
 *   (pp_uthread_tls_state_free())              (pp_uthread_tls_state_free_inner();
 *                                               flags = RETIRED; terminal)
 *
 *   [RETIRED] (PP_UTHREAD_TLS_FLAG_RETIRED set) is terminal and fail-closed.
 *   It is reached either when pp_uthread_tls_state_detach() fails
 *   p_uthread_tls_root_set(NULL) (leaving an emptied tombstone in the native
 *   root slot) or observed via p_uthread_tls_root_get() on backend query
 *   failure. Never mutate or free a RETIRED state.
 */

#include "pmem.h"
#include "pmutex.h"
#include "puthread.h"
#include "puthread-private.h"

#include <string.h>

#define PP_UTHREAD_TLS_FREE_INLINE_CAP	  4
#define PP_UTHREAD_TLS_FREE_HEAP_INIT_CAP 16
#define PP_UTHREAD_TLS_LOW_INIT_CAP	  4
#define PP_UTHREAD_TLS_LOW_MAX		  64
#define PP_UTHREAD_TLS_HIGH_INIT_SHIFT	  3  /* 2^3 = 8 slots (256 B on LP64)                              */
#define PP_UTHREAD_TLS_HIGH_MAX_SHIFT	  27 /* Safe upper bound < P_MAXSIZE / sizeof(PUThreadTlsHashSlot) */
#define PP_UTHREAD_TLS_HIGH_HASH_MULT	  ((puint32) 2654435761U) /* Knuth golden-ratio multiplier         */
#define PP_UTHREAD_TLS_MAX_CLEANS	  4
#define PP_UTHREAD_TLS_MAX_CB_DEPTH	  P_MAXUINT8

#define PP_UTHREAD_TLS_FLAG_CLEANING   ((puint8) 0x01)
#define PP_UTHREAD_TLS_FLAG_RETIRED    ((puint8) 0x02)
#define PP_UTHREAD_TLS_PASS_SHIFT      2
#define PP_UTHREAD_TLS_PASS_MASK       ((puint8) 0x1C) /* bits 2..4: active cleanup pass 0..4 */

#define PP_UTHREAD_TLS_GET_PASS(flags) \
	((puint8) (((flags) & PP_UTHREAD_TLS_PASS_MASK) >> PP_UTHREAD_TLS_PASS_SHIFT))
#define PP_UTHREAD_TLS_SET_PASS(flags, pass) \
	((puint8) (((flags) & ~PP_UTHREAD_TLS_PASS_MASK) | \
		   ((((puint8) (pass)) << PP_UTHREAD_TLS_PASS_SHIFT) & PP_UTHREAD_TLS_PASS_MASK)))

struct PUThreadKey_ {
	puint64	     stamp;	/* Monotonic non-zero generation (1..P_MAXUINT64), never resets */
	puint64	     epoch;	/* Init-cycle epoch (1..P_MAXUINT64) to reject stale handles    */
	PDestroyFunc free_func; /* Destroy callback (may be NULL)                               */
	puint32	     id;	/* Recycled logical index (0..P_MAXUINT32)                      */
};

typedef struct {
	puint64	     stamp;
	PDestroyFunc destroy;
	ppointer     value;
} PUThreadTlsEntry; /* 24 B on LP64, 16 B on ILP32 */

typedef struct {
	puint32		 id;	    /* Key logical ID (>= 64)                               */
	puint8		 clean_gen; /* Pass barrier tag (0..4) for rehash-safe 4-pass drain */
	puint8		 pad[3];    /* Padding                                              */
	PUThreadTlsEntry entry;	    /* stamp == 0 means empty slot                          */
} PUThreadTlsHashSlot;		    /* 32 B on LP64, 24 B on ILP32                          */

typedef struct PUThreadTlsRetired_ {
	PDestroyFunc		    destroy;
	ppointer		    value;
	struct PUThreadTlsRetired_ *next;
} PUThreadTlsRetired; /* 24 B on LP64, 12 B on ILP32 */

typedef struct {
	PUThread	    *current;	 /* 8 B: dedicated p_uthread_current() identity      */
	PUThreadTlsRetired  *retired;	 /* 8 B: displaced old-generation pending callbacks  */
	PUThreadTlsEntry    *low;	 /* 8 B: dense array for IDs 0..63 (cap 0,4..64)     */
	PUThreadTlsHashSlot *high;	 /* 8 B: open-addressed hash table for IDs >= 64     */
	puint32		     high_used;	 /* 4 B: occupied slots in high (stamp != 0)         */
	puint8		     high_shift; /* 1 B: 0 when high==NULL, else 3..27 (cap=1<<s)    */
	puint8		     low_cap;	 /* 1 B: 0, 4, 8, 16, 32, or 64                      */
	puint8		     cb_depth;	 /* 1 B: nested destroy-callback depth               */
	puint8		     flags;	 /* 1 B: CLEANING | RETIRED | clean_pass (bits 2..4) */
} PUThreadTlsState;			 /* 40 B total on LP64, 24 B on ILP32                */

/* clang-format off */
static pboolean		    pp_uthread_tls_low_ensure (PUThreadTlsState *state, puint32 id);
static puint32		    pp_uthread_tls_high_hash (puint32 id, puint8 shift);
static PUThreadTlsHashSlot *pp_uthread_tls_high_find (PUThreadTlsState *state, puint32 id);
static pboolean		    pp_uthread_tls_high_rehash (PUThreadTlsState *state);
static void		    pp_uthread_tls_high_insert (PUThreadTlsState *state,
							puint32		  id,
							puint64		  stamp,
							PDestroyFunc	  destroy,
							ppointer	  value);
static pboolean		    pp_uthread_tls_entry_is_armed (const PUThreadTlsEntry *entry);
static PUThreadTlsEntry	   *pp_uthread_tls_entry_find (PUThreadTlsState *state, puint32 id);
static pboolean		    pp_uthread_tls_entry_retire (PUThreadTlsState *state, PDestroyFunc destroy, ppointer value);
static pboolean		    pp_uthread_tls_entry_overwrite (PUThreadTlsState *state,
							    PUThreadTlsEntry *entry,
							    puint64	      stamp,
							    PDestroyFunc      destroy,
							    ppointer	      value,
							    pboolean	     *was_same_armed_out);
static pboolean		    pp_uthread_tls_entry_store (PUThreadTlsState *state,
							puint32		  id,
							puint64		  stamp,
							PDestroyFunc	  destroy,
							ppointer	  value);
static void		    pp_uthread_tls_entry_write (PUThreadTlsState *state,
							PUThreadTlsEntry *entry,
							PUThreadKey	 *key,
							ppointer	  value);
static void		    pp_uthread_tls_state_create (puint32      id,
							 puint64      stamp,
							 PDestroyFunc destroy,
							 ppointer     value);
static void		    pp_uthread_tls_state_free_retired (PUThreadTlsState *state);
static void		    pp_uthread_tls_state_free_inner (PUThreadTlsState *state);
static void		    pp_uthread_tls_state_free (PUThreadTlsState *state);
static void		    pp_uthread_tls_state_drain (PUThreadTlsState *state);
static pboolean		    pp_uthread_tls_state_detach (PUThreadTlsState *state, PUThread **current_out);
/* clang-format on */

static pboolean pp_uthread_tls_ready  = FALSE;
static PMutex  *pp_uthread_key_mutex  = NULL;
static puint64	pp_uthread_epoch      = P_UINT64_C (0);
static puint64	pp_uthread_last_stamp = P_UINT64_C (0);
static puint32	pp_uthread_next_id    = 0;
static psize	pp_uthread_live_keys  = 0;
static puint32	pp_uthread_free_inline[PP_UTHREAD_TLS_FREE_INLINE_CAP];
static puint32 *pp_uthread_free_heap  = NULL;
static psize	pp_uthread_free_count = 0;
static psize	pp_uthread_free_cap   = 0;

/* Static retired sentinel returned by p_uthread_tls_root_get() on backend
 * query failure. Must never be mutated or freed. */
static PUThreadTlsState pp_uthread_tls_root_err_state =
	{NULL, NULL, NULL, NULL, 0, 0, 0, 0, PP_UTHREAD_TLS_FLAG_RETIRED};

static pboolean
pp_uthread_tls_low_ensure (PUThreadTlsState *state, puint32 id)
{
	puint32		  new_cap;
	PUThreadTlsEntry *new_low;

	if (id < (puint32) state->low_cap)
		return TRUE;

	new_cap = (state->low_cap == 0) ? PP_UTHREAD_TLS_LOW_INIT_CAP : (puint32) state->low_cap;

	while (new_cap <= id)
		new_cap <<= 1;

	if (state->low == NULL)
		new_low = p_malloc0 ((psize) new_cap * sizeof (PUThreadTlsEntry));
	else
		new_low = p_realloc (state->low, (psize) new_cap * sizeof (PUThreadTlsEntry));

	if (P_UNLIKELY (new_low == NULL)) {
		P_ERROR ("PUThread::pp_uthread_tls_low_ensure: failed to allocate memory");
		return FALSE;
	}

	if (state->low != NULL)
		memset (new_low + state->low_cap,
			0,
			((psize) new_cap - (psize) state->low_cap) * sizeof (PUThreadTlsEntry));

	state->low     = new_low;
	state->low_cap = (puint8) new_cap;

	return TRUE;
}

static puint32
pp_uthread_tls_high_hash (puint32 id, puint8 shift)
{
	return (puint32) ((id * PP_UTHREAD_TLS_HIGH_HASH_MULT) >> (32 - (puint32) shift));
}

static PUThreadTlsHashSlot *
pp_uthread_tls_high_find (PUThreadTlsState *state, puint32 id)
{
	puint32 cap;
	puint32 mask;
	puint32 idx;

	if (state->high == NULL)
		return NULL;

	cap  = ((puint32) 1U << state->high_shift);
	mask = cap - 1;
	idx  = pp_uthread_tls_high_hash (id, state->high_shift);

	while (state->high[idx].entry.stamp != P_UINT64_C (0)) {
		if (state->high[idx].id == id)
			return &state->high[idx];

		idx = (idx + 1) & mask;
	}

	return NULL;
}

static pboolean
pp_uthread_tls_high_rehash (PUThreadTlsState *state)
{
	PUThreadTlsHashSlot *old_table;
	PUThreadTlsHashSlot *new_table;
	puint32		     old_cap;
	puint32		     new_cap;
	puint32		     new_mask;
	puint32		     live_count;
	puint32		     i;
	puint8		     old_shift;
	puint8		     new_shift;

	if (state->high == NULL) {
		new_cap	  = ((puint32) 1U << PP_UTHREAD_TLS_HIGH_INIT_SHIFT);
		new_table = p_malloc0 ((psize) new_cap * sizeof (PUThreadTlsHashSlot));

		if (P_UNLIKELY (new_table == NULL)) {
			P_ERROR ("PUThread::pp_uthread_tls_high_rehash: failed to allocate memory");
			return FALSE;
		}

		state->high	  = new_table;
		state->high_shift = PP_UTHREAD_TLS_HIGH_INIT_SHIFT;
		state->high_used  = 0;

		return TRUE;
	}

	old_table  = state->high;
	old_shift  = state->high_shift;
	old_cap	   = ((puint32) 1U << old_shift);
	live_count = 0;

	for (i = 0; i < old_cap; ++i) {
		if (old_table[i].entry.stamp != P_UINT64_C (0) && old_table[i].entry.value != NULL)
			++live_count;
	}

	if (live_count == 0 && (state->flags & PP_UTHREAD_TLS_FLAG_CLEANING) == 0) {
		memset (old_table, 0, (psize) old_cap * sizeof (PUThreadTlsHashSlot));
		state->high_used = 0;
		return TRUE;
	}

	if ((state->flags & PP_UTHREAD_TLS_FLAG_CLEANING) == 0 && (live_count + 1) * 2 <= old_cap) {
		new_shift = old_shift;
	} else {
		if (P_UNLIKELY (old_shift >= PP_UTHREAD_TLS_HIGH_MAX_SHIFT ||
				((psize) 1U << (old_shift + 1)) > P_MAXSIZE / sizeof (PUThreadTlsHashSlot))) {
			P_ERROR ("PUThread::pp_uthread_tls_high_rehash: hash table capacity limit reached");
			return FALSE;
		}

		new_shift = (puint8) (old_shift + 1);
	}

	new_cap	  = ((puint32) 1U << new_shift);
	new_table = p_malloc0 ((psize) new_cap * sizeof (PUThreadTlsHashSlot));

	if (P_UNLIKELY (new_table == NULL)) {
		P_ERROR ("PUThread::pp_uthread_tls_high_rehash: failed to allocate memory");
		return FALSE;
	}

	new_mask = new_cap - 1;

	for (i = 0; i < old_cap; ++i) {
		if (old_table[i].entry.stamp != P_UINT64_C (0) && old_table[i].entry.value != NULL) {
			puint32 idx = pp_uthread_tls_high_hash (old_table[i].id, new_shift);

			while (new_table[idx].entry.stamp != P_UINT64_C (0))
				idx = (idx + 1) & new_mask;

			new_table[idx] = old_table[i];
		}
	}

	p_free (old_table);

	state->high	  = new_table;
	state->high_shift = new_shift;
	state->high_used  = live_count;

	return TRUE;
}

static void
pp_uthread_tls_high_insert (PUThreadTlsState *state, puint32 id, puint64 stamp, PDestroyFunc destroy, ppointer value)
{
	puint32		     mask = ((puint32) 1U << state->high_shift) - 1;
	puint32		     idx  = pp_uthread_tls_high_hash (id, state->high_shift);
	PUThreadTlsHashSlot *slot;

	while (state->high[idx].entry.stamp != P_UINT64_C (0))
		idx = (idx + 1) & mask;

	slot		    = &state->high[idx];
	slot->id	    = id;
	slot->clean_gen	    = PP_UTHREAD_TLS_GET_PASS (state->flags);
	slot->entry.stamp   = stamp;
	slot->entry.destroy = destroy;
	slot->entry.value   = value;

	++state->high_used;
}

static pboolean
pp_uthread_tls_entry_is_armed (const PUThreadTlsEntry *entry)
{
	return entry->stamp != P_UINT64_C (0) && entry->value != NULL && entry->destroy != NULL;
}

static PUThreadTlsEntry *
pp_uthread_tls_entry_find (PUThreadTlsState *state, puint32 id)
{
	PUThreadTlsHashSlot *slot;

	if (id < (puint32) state->low_cap)
		return &state->low[id];

	if (id < PP_UTHREAD_TLS_LOW_MAX)
		return NULL;

	slot = pp_uthread_tls_high_find (state, id);

	return (slot != NULL) ? &slot->entry : NULL;
}

static pboolean
pp_uthread_tls_entry_retire (PUThreadTlsState *state, PDestroyFunc destroy, ppointer value)
{
	PUThreadTlsRetired *node;

	node = p_malloc (sizeof (PUThreadTlsRetired));

	if (P_UNLIKELY (node == NULL)) {
		P_ERROR ("PUThread::pp_uthread_tls_entry_retire: failed to allocate memory");
		return FALSE;
	}

	node->destroy  = destroy;
	node->value    = value;
	node->next     = state->retired;
	state->retired = node;

	return TRUE;
}

static pboolean
pp_uthread_tls_entry_overwrite (PUThreadTlsState *state,
				PUThreadTlsEntry *entry,
				puint64		  stamp,
				PDestroyFunc	  destroy,
				ppointer	  value,
				pboolean	 *was_same_armed_out)
{
	pboolean armed	    = pp_uthread_tls_entry_is_armed (entry);
	pboolean same_stamp = (entry->stamp == stamp);

	if (armed && !same_stamp) {
		if (P_UNLIKELY (pp_uthread_tls_entry_retire (state, entry->destroy, entry->value) == FALSE))
			return FALSE;
	}

	entry->stamp   = stamp;
	entry->destroy = destroy;
	entry->value   = value;

	if (was_same_armed_out != NULL)
		*was_same_armed_out = (armed && same_stamp);

	return TRUE;
}

static pboolean
pp_uthread_tls_entry_store (PUThreadTlsState *state, puint32 id, puint64 stamp, PDestroyFunc destroy, ppointer value)
{
	if (id < PP_UTHREAD_TLS_LOW_MAX) {
		if (P_UNLIKELY (pp_uthread_tls_low_ensure (state, id) == FALSE))
			return FALSE;

		return pp_uthread_tls_entry_overwrite (state, &state->low[id], stamp, destroy, value, NULL);
	} else {
		PUThreadTlsHashSlot *slot;

		slot = pp_uthread_tls_high_find (state, id);

		if (slot != NULL) {
			pboolean already_armed = FALSE;

			if (P_UNLIKELY (pp_uthread_tls_entry_overwrite (state,
									&slot->entry,
									stamp,
									destroy,
									value,
									&already_armed) == FALSE))
				return FALSE;

			if (already_armed == FALSE)
				slot->clean_gen = PP_UTHREAD_TLS_GET_PASS (state->flags);

			return TRUE;
		}

		if (state->high == NULL || (state->high_used + 1) * 4 > ((puint32) 1U << state->high_shift) * 3) {
			if (P_UNLIKELY (pp_uthread_tls_high_rehash (state) == FALSE))
				return FALSE;
		}

		pp_uthread_tls_high_insert (state, id, stamp, destroy, value);

		return TRUE;
	}
}

static void
pp_uthread_tls_entry_write (PUThreadTlsState *state, PUThreadTlsEntry *entry, PUThreadKey *key, ppointer value)
{
	if (value == NULL) {
		if (entry != NULL && entry->stamp == key->stamp) {
			entry->value   = NULL;
			entry->destroy = NULL;
		}

		return;
	}

	pp_uthread_tls_entry_store (state, key->id, key->stamp, key->free_func, value);
}

static void
pp_uthread_tls_state_create (puint32 id, puint64 stamp, PDestroyFunc destroy, ppointer value)
{
	PUThreadTlsState *state;

	state = p_malloc0 (sizeof (PUThreadTlsState));

	if (P_UNLIKELY (state == NULL)) {
		P_ERROR ("PUThread::pp_uthread_tls_state_create: failed to allocate memory");
		return;
	}

	if (P_UNLIKELY (pp_uthread_tls_entry_store (state, id, stamp, destroy, value) == FALSE)) {
		pp_uthread_tls_state_free (state);
		return;
	}

	if (P_UNLIKELY (p_uthread_tls_root_set (state) == FALSE)) {
		P_ERROR ("PUThread::pp_uthread_tls_state_create: failed to install TLS root");
		pp_uthread_tls_state_free (state);
	}
}

static void
pp_uthread_tls_state_free_retired (PUThreadTlsState *state)
{
	PUThreadTlsRetired *node = state->retired;

	state->retired = NULL;

	while (node != NULL) {
		PUThreadTlsRetired *next = node->next;

		p_free (node);
		node = next;
	}
}

static void
pp_uthread_tls_state_free_inner (PUThreadTlsState *state)
{
	pp_uthread_tls_state_free_retired (state);

	p_free (state->low);
	state->low     = NULL;
	state->low_cap = 0;

	p_free (state->high);
	state->high	  = NULL;
	state->high_shift = 0;
	state->high_used  = 0;
}

static void
pp_uthread_tls_state_free (PUThreadTlsState *state)
{
	pp_uthread_tls_state_free_inner (state);
	p_free (state);
}

static void
pp_uthread_tls_state_drain (PUThreadTlsState *state)
{
	puint pass;

	state->flags |= PP_UTHREAD_TLS_FLAG_CLEANING;

	for (pass = 0; pass < PP_UTHREAD_TLS_MAX_CLEANS; ++pass) {
		pboolean	    ran_any = FALSE;
		PUThreadTlsRetired *retired_list;
		puint64		    low_mask;
		puint32		    i;
		puint8		    pass_tag = (puint8) (pass + 1);

		state->flags = PP_UTHREAD_TLS_SET_PASS (state->flags, pass_tag);

		/* 1. Snapshot dense low array BEFORE draining retired callbacks so keys
		 *    armed by retired destructors defer to pass p+1 symmetrically with
		 *    high keys. low_cap is monotonically non-decreasing during CLEANING,
		 *    and step 3 re-checks value/destroy before invoking each callback. */
		low_mask = P_UINT64_C (0);
		for (i = 0; i < (puint32) state->low_cap; ++i) {
			if (pp_uthread_tls_entry_is_armed (&state->low[i]))
				low_mask |= (P_UINT64_C (1) << i);
		}

		/* 2. Drain retired old-generation callbacks captured before this pass. */
		retired_list   = state->retired;
		state->retired = NULL;

		while (retired_list != NULL) {
			PUThreadTlsRetired *next    = retired_list->next;
			PDestroyFunc	    destroy = retired_list->destroy;
			ppointer	    value   = retired_list->value;

			p_free (retired_list);
			retired_list = next;

			if (destroy != NULL && value != NULL) {
				++state->cb_depth;
				destroy (value);
				--state->cb_depth;
				ran_any = TRUE;
			}
		}

		/* 3. Drain dense low array using the pre-pass 64-bit snapshot bitmask.
		 *    Guarantees pass-barrier semantics (keys re-armed during pass p
		 *    wait for pass p+1 regardless of key ID order) with 0 allocations.
		 *    Every set bit in low_mask is < low_cap snapshotted in step 1,
		 *    and low_cap is monotonically non-decreasing while CLEANING is set,
		 *    so i < state->low_cap holds without re-checking; &state->low[i]
		 *    is re-indexed each iteration in case a destructor p_realloc()s
		 *    state->low. */
		for (i = 0; low_mask != P_UINT64_C (0) && i < PP_UTHREAD_TLS_LOW_MAX; ++i) {
			PUThreadTlsEntry *entry;
			PDestroyFunc	  destroy;
			ppointer	  value;

			if ((low_mask & (P_UINT64_C (1) << i)) == P_UINT64_C (0))
				continue;

			low_mask &= ~(P_UINT64_C (1) << i);

			entry	= &state->low[i];
			destroy = entry->destroy;
			value	= entry->value;

			if (value != NULL && destroy != NULL) {
				entry->value   = NULL;
				entry->destroy = NULL;

				++state->cb_depth;
				destroy (value);
				--state->cb_depth;
				ran_any = TRUE;
			}
		}

		/* 4. Drain high hash table using clean_gen pass tags.
		 *    If a destructor grows state->high, restart i=0; checking BOTH
		 *    table pointer AND high_shift catches multi-doubling allocator
		 *    pointer reuse (high_shift strictly increases on every rehash
		 *    during CLEANING). clean_gen == pass_tag ensures already-run and
		 *    re-armed slots wait for pass p+1 while zero pre-existing siblings
		 *    are ever skipped. */
		if (state->high != NULL) {
			i = 0;
			while (i < ((puint32) 1U << state->high_shift)) {
				PUThreadTlsHashSlot *table = state->high;
				puint8		     shift = state->high_shift;
				PUThreadTlsHashSlot *slot  = &table[i];

				if (pp_uthread_tls_entry_is_armed (&slot->entry) && slot->clean_gen != pass_tag) {
					PDestroyFunc destroy = slot->entry.destroy;
					ppointer     value   = slot->entry.value;

					slot->clean_gen	    = pass_tag;
					slot->entry.value   = NULL;
					slot->entry.destroy = NULL;

					++state->cb_depth;
					destroy (value);
					--state->cb_depth;
					ran_any = TRUE;

					if (state->high != table || state->high_shift != shift) {
						i = 0;
						continue;
					}
				}

				++i;
			}
		}

		if (ran_any == FALSE)
			break;
	}

	state->flags = PP_UTHREAD_TLS_SET_PASS (state->flags, 0);
	pp_uthread_tls_state_free_retired (state);
}

static pboolean
pp_uthread_tls_state_detach (PUThreadTlsState *state, PUThread **current_out)
{
	PUThread *cur;

	pp_uthread_tls_state_drain (state);

	cur	       = state->current;
	state->current = NULL;

	if (current_out != NULL)
		*current_out = cur;

	if (P_LIKELY (p_uthread_tls_root_set (NULL) == TRUE)) {
		pp_uthread_tls_state_free (state);
		return TRUE;
	}

	P_ERROR ("PUThread::pp_uthread_tls_state_detach: failed to detach TLS root");
	pp_uthread_tls_state_free_inner (state);
	state->flags = PP_UTHREAD_TLS_FLAG_RETIRED;

	return FALSE;
}

ppointer
p_uthread_tls_root_error (void)
{
	return (ppointer) &pp_uthread_tls_root_err_state;
}

pboolean
p_uthread_tls_core_is_ready (void)
{
	return pp_uthread_tls_ready;
}

pboolean
p_uthread_tls_core_can_init (void)
{
	if (P_UNLIKELY (pp_uthread_epoch == P_MAXUINT64)) {
		P_ERROR ("PUThread::p_uthread_tls_core_can_init: TLS epoch exhausted");
		return FALSE;
	}

	return TRUE;
}

pboolean
p_uthread_tls_core_init (void)
{
	if (pp_uthread_tls_ready == TRUE)
		return TRUE;

	if (pp_uthread_key_mutex == NULL) {
		pp_uthread_key_mutex = p_mutex_new ();

		if (P_UNLIKELY (pp_uthread_key_mutex == NULL)) {
			P_ERROR ("PUThread::p_uthread_tls_core_init: failed to allocate TLS key mutex");
			return FALSE;
		}
	}

	++pp_uthread_epoch;
	pp_uthread_tls_ready = TRUE;

	return TRUE;
}

void
p_uthread_tls_core_detach (void)
{
	if (pp_uthread_tls_ready == TRUE) {
		PUThreadTlsState *state = (PUThreadTlsState *) p_uthread_tls_root_get ();

		if (state != NULL &&
		    (state->flags & (PP_UTHREAD_TLS_FLAG_RETIRED | PP_UTHREAD_TLS_FLAG_CLEANING)) == 0 &&
		    state->cb_depth == 0) {
			PUThread *cur = NULL;

			pp_uthread_tls_state_detach (state, &cur);

			if (cur != NULL)
				p_uthread_unref (cur);
		}
	}
}

void
p_uthread_tls_core_shutdown (void)
{
	pp_uthread_tls_ready = FALSE;

	if (pp_uthread_key_mutex != NULL) {
		if (P_UNLIKELY (pp_uthread_live_keys > 0))
			P_WARNING ("PUThread::p_uthread_tls_core_shutdown: shutting down with live TLS keys");

		p_free (pp_uthread_free_heap);
		pp_uthread_free_heap  = NULL;
		pp_uthread_free_count = 0;
		pp_uthread_free_cap   = 0;
		pp_uthread_next_id    = 0;
		pp_uthread_live_keys  = 0;

		p_mutex_free (pp_uthread_key_mutex);
		pp_uthread_key_mutex = NULL;
	}
}

PUThread *
p_uthread_tls_core_exit_get (void)
{
	PUThreadTlsState *state;

	if (P_UNLIKELY (pp_uthread_tls_ready == FALSE))
		return NULL;

	state = (PUThreadTlsState *) p_uthread_tls_root_get ();

	if (P_UNLIKELY (state == NULL || (state->flags & PP_UTHREAD_TLS_FLAG_RETIRED) != 0 || state->current == NULL ||
			((PUThreadBase *) state->current)->ours == FALSE)) {
		P_WARNING (
			"PUThread::p_uthread_tls_core_exit_get: p_uthread_exit() cannot be called from an unknown thread");
		return NULL;
	}

	if (P_UNLIKELY (state->cb_depth > 0 || (state->flags & PP_UTHREAD_TLS_FLAG_CLEANING) != 0)) {
		P_ERROR (
			"PUThread::p_uthread_tls_core_exit_get: p_uthread_exit() cannot be called from a TLS destructor");
		return NULL;
	}

	return state->current;
}

pboolean
p_uthread_tls_core_current_get (PUThread **current_out)
{
	PUThreadTlsState *state;

	*current_out = NULL;

	if (P_UNLIKELY (pp_uthread_tls_ready == FALSE))
		return FALSE;

	state = (PUThreadTlsState *) p_uthread_tls_root_get ();

	if (P_LIKELY (state != NULL)) {
		if (P_UNLIKELY ((state->flags & PP_UTHREAD_TLS_FLAG_RETIRED) != 0))
			return FALSE;

		*current_out = state->current;
	}

	return TRUE;
}

pboolean
p_uthread_tls_core_current_set (PUThread *thread)
{
	PUThreadTlsState *state;

	if (P_UNLIKELY (pp_uthread_tls_ready == FALSE))
		return FALSE;

	state = (PUThreadTlsState *) p_uthread_tls_root_get ();

	if (state != NULL) {
		if (P_UNLIKELY ((state->flags & PP_UTHREAD_TLS_FLAG_RETIRED) != 0))
			return FALSE;

		state->current = thread;
		return TRUE;
	}

	state = p_malloc0 (sizeof (PUThreadTlsState));

	if (P_UNLIKELY (state == NULL)) {
		P_ERROR ("PUThread::p_uthread_tls_core_current_set: failed to allocate memory");
		return FALSE;
	}

	state->current = thread;

	if (P_UNLIKELY (p_uthread_tls_root_set (state) == FALSE)) {
		P_ERROR ("PUThread::p_uthread_tls_core_current_set: failed to install TLS root");
		p_free (state);
		return FALSE;
	}

	return TRUE;
}

void
p_uthread_tls_cb_native_dtor (ppointer state_ptr)
{
	PUThreadTlsState *state;
	PUThread	 *cur = NULL;
	pboolean	  is_managed;

	if (P_UNLIKELY (state_ptr == NULL))
		return;

	if (P_UNLIKELY (pp_uthread_tls_ready == FALSE))
		return;

	state = (PUThreadTlsState *) state_ptr;

	if (P_UNLIKELY ((state->flags & PP_UTHREAD_TLS_FLAG_RETIRED) != 0))
		return;

	if (P_UNLIKELY (p_uthread_tls_root_set (state) == FALSE)) {
		P_ERROR ("PUThread::p_uthread_tls_cb_native_dtor: failed to restore TLS root");
		cur	       = state->current;
		state->current = NULL;
		pp_uthread_tls_state_free (state);
	} else {
		pp_uthread_tls_state_detach (state, &cur);
	}

	is_managed = (cur != NULL && ((PUThreadBase *) cur)->ours == TRUE) ? TRUE : FALSE;

	if (is_managed == TRUE)
		p_uthread_worker_finish (cur);
	else if (cur != NULL)
		p_uthread_unref (cur);
}

PUThread *
p_uthread_tls_cb_managed_exit (void)
{
	PUThreadTlsState *state;
	PUThread	 *cur = NULL;

	if (P_UNLIKELY (pp_uthread_tls_ready == FALSE))
		return NULL;

	state = (PUThreadTlsState *) p_uthread_tls_root_get ();

	if (P_UNLIKELY (state == NULL ||
			(state->flags & (PP_UTHREAD_TLS_FLAG_RETIRED | PP_UTHREAD_TLS_FLAG_CLEANING)) != 0 ||
			state->cb_depth > 0))
		return NULL;

	if (P_UNLIKELY (state->current == NULL || ((PUThreadBase *) state->current)->ours == FALSE))
		return NULL;

	pp_uthread_tls_state_detach (state, &cur);

	return cur;
}

P_LIB_API PUThreadKey *
p_uthread_local_new (PDestroyFunc free_func)
{
	PUThreadKey *key;
	puint32	     id;
	puint64	     stamp;

	if (P_UNLIKELY (pp_uthread_tls_ready == FALSE))
		return NULL;

	key = p_malloc0 (sizeof (PUThreadKey));

	if (P_UNLIKELY (key == NULL)) {
		P_ERROR ("PUThread::p_uthread_local_new: failed to allocate memory");
		return NULL;
	}

	p_mutex_lock (pp_uthread_key_mutex);

	if (P_UNLIKELY (pp_uthread_last_stamp == P_MAXUINT64 ||
			(pp_uthread_free_count == 0 && pp_uthread_next_id == P_MAXUINT32))) {
		p_mutex_unlock (pp_uthread_key_mutex);
		p_free (key);
		P_ERROR ("PUThread::p_uthread_local_new: TLS key space exhausted");
		return NULL;
	}

	if (pp_uthread_free_count > 0) {
		psize idx = --pp_uthread_free_count;

		id = (idx < PP_UTHREAD_TLS_FREE_INLINE_CAP) ?
			     pp_uthread_free_inline[idx] :
			     pp_uthread_free_heap[idx - PP_UTHREAD_TLS_FREE_INLINE_CAP];
	} else {
		id = pp_uthread_next_id++;
	}

	stamp = ++pp_uthread_last_stamp;
	++pp_uthread_live_keys;

	key->stamp     = stamp;
	key->epoch     = pp_uthread_epoch;
	key->free_func = free_func;
	key->id	       = id;

	p_mutex_unlock (pp_uthread_key_mutex);

	return key;
}

P_LIB_API void
p_uthread_local_free (PUThreadKey *key)
{
	puint32 *heap_to_free = NULL;

	if (P_UNLIKELY (key == NULL || pp_uthread_tls_ready == FALSE))
		return;

	p_mutex_lock (pp_uthread_key_mutex);

	if (P_UNLIKELY (key->epoch != pp_uthread_epoch)) {
		p_mutex_unlock (pp_uthread_key_mutex);
		P_WARNING ("PUThread::p_uthread_local_free: ignoring stale TLS key handle");
		return;
	}

	--pp_uthread_live_keys;

	if (pp_uthread_live_keys == 0) {
		pp_uthread_next_id    = 0;
		pp_uthread_free_count = 0;
		heap_to_free	      = pp_uthread_free_heap;
		pp_uthread_free_heap  = NULL;
		pp_uthread_free_cap   = 0;
	} else if (key->id + 1 == pp_uthread_next_id) {
		--pp_uthread_next_id;
	} else if (pp_uthread_free_count < PP_UTHREAD_TLS_FREE_INLINE_CAP) {
		pp_uthread_free_inline[pp_uthread_free_count++] = key->id;
	} else {
		psize h_idx = pp_uthread_free_count - PP_UTHREAD_TLS_FREE_INLINE_CAP;

		if (h_idx == pp_uthread_free_cap && pp_uthread_free_cap <= (P_MAXSIZE / sizeof (puint32)) / 2) {
			psize	 new_cap = (pp_uthread_free_cap == 0) ? PP_UTHREAD_TLS_FREE_HEAP_INIT_CAP :
									(pp_uthread_free_cap * 2);
			puint32 *new_heap;

			new_heap = (pp_uthread_free_heap == NULL) ?
					   p_malloc (new_cap * sizeof (puint32)) :
					   p_realloc (pp_uthread_free_heap, new_cap * sizeof (puint32));

			if (new_heap != NULL) {
				pp_uthread_free_heap = new_heap;
				pp_uthread_free_cap  = new_cap;
			}
		}

		if (h_idx < pp_uthread_free_cap) {
			pp_uthread_free_heap[h_idx] = key->id;
			++pp_uthread_free_count;
		}
	}

	p_mutex_unlock (pp_uthread_key_mutex);

	p_free (heap_to_free);
	p_free (key);
}

P_LIB_API ppointer
p_uthread_get_local (PUThreadKey *key)
{
	PUThreadTlsState    *state;
	puint32		     id;
	puint64		     stamp;
	PUThreadTlsHashSlot *slot;

	if (P_UNLIKELY (key == NULL || pp_uthread_tls_ready == FALSE || key->epoch != pp_uthread_epoch))
		return NULL;

	state = (PUThreadTlsState *) p_uthread_tls_root_get ();

	if (P_UNLIKELY (state == NULL || (state->flags & PP_UTHREAD_TLS_FLAG_RETIRED) != 0))
		return NULL;

	id    = key->id;
	stamp = key->stamp;

	if (P_LIKELY (id < (puint32) state->low_cap)) {
		PUThreadTlsEntry *entry = &state->low[id];

		return (entry->stamp == stamp) ? entry->value : NULL;
	}

	if (P_LIKELY (id < PP_UTHREAD_TLS_LOW_MAX))
		return NULL;

	slot = pp_uthread_tls_high_find (state, id);

	return (slot != NULL && slot->entry.stamp == stamp) ? slot->entry.value : NULL;
}

P_LIB_API void
p_uthread_set_local (PUThreadKey *key, ppointer value)
{
	PUThreadTlsState *state;

	if (P_UNLIKELY (key == NULL || pp_uthread_tls_ready == FALSE || key->epoch != pp_uthread_epoch))
		return;

	state = (PUThreadTlsState *) p_uthread_tls_root_get ();

	if (state == NULL) {
		if (value == NULL)
			return;

		pp_uthread_tls_state_create (key->id, key->stamp, key->free_func, value);
		return;
	}

	if (P_UNLIKELY ((state->flags & PP_UTHREAD_TLS_FLAG_RETIRED) != 0))
		return;

	pp_uthread_tls_entry_write (state,
				    (value == NULL) ? pp_uthread_tls_entry_find (state, key->id) : NULL,
				    key,
				    value);
}

P_LIB_API void
p_uthread_replace_local (PUThreadKey *key, ppointer value)
{
	PUThreadTlsState    *state;
	PUThreadTlsEntry    *entry;
	PUThreadTlsHashSlot *slot;
	puint32		     id;
	puint64		     stamp;
	PDestroyFunc	     free_func;
	ppointer	     old_value;

	if (P_UNLIKELY (key == NULL || pp_uthread_tls_ready == FALSE || key->epoch != pp_uthread_epoch))
		return;

	state = (PUThreadTlsState *) p_uthread_tls_root_get ();

	if (state == NULL) {
		if (value == NULL)
			return;

		pp_uthread_tls_state_create (key->id, key->stamp, key->free_func, value);
		return;
	}

	if (P_UNLIKELY ((state->flags & PP_UTHREAD_TLS_FLAG_RETIRED) != 0))
		return;

	entry = pp_uthread_tls_entry_find (state, key->id);

	if (entry == NULL || entry->stamp != key->stamp || entry->value == NULL || key->free_func == NULL) {
		pp_uthread_tls_entry_write (state, entry, key, value);
		return;
	}

	if (P_UNLIKELY (state->cb_depth >= PP_UTHREAD_TLS_MAX_CB_DEPTH)) {
		P_ERROR ("PUThread::p_uthread_replace_local: destroy callback nesting limit reached");
		return;
	}

	id	  = key->id;
	stamp	  = key->stamp;
	free_func = key->free_func;
	old_value = entry->value;

	++state->cb_depth;
	free_func (old_value);
	--state->cb_depth;

	if (id < PP_UTHREAD_TLS_LOW_MAX) {
		entry = &state->low[id];

		if (P_LIKELY (entry->stamp == stamp)) {
			entry->value   = value;
			entry->destroy = (value != NULL) ? free_func : NULL;
		}

		return;
	}

	slot = pp_uthread_tls_high_find (state, id);

	if (P_LIKELY (slot != NULL && slot->entry.stamp == stamp)) {
		slot->entry.value   = value;
		slot->entry.destroy = (value != NULL) ? free_func : NULL;
		slot->clean_gen	    = PP_UTHREAD_TLS_GET_PASS (state->flags);
	} else if (slot == NULL && value != NULL) {
		if (P_LIKELY (state->high != NULL)) {
			puint32 cap = ((puint32) 1U << state->high_shift);

			if ((state->high_used + 1) * 4 > cap * 3) {
				if (pp_uthread_tls_high_rehash (state) == TRUE)
					cap = ((puint32) 1U << state->high_shift);
			}

			if (P_LIKELY (state->high != NULL && state->high_used + 1 < cap))
				pp_uthread_tls_high_insert (state, id, stamp, free_func, value);
			else
				P_ERROR ("PUThread::p_uthread_replace_local: hash table full after callback");
		} else {
			P_ERROR ("PUThread::p_uthread_replace_local: hash table unavailable after callback");
		}
	}
}

P_LIB_API pboolean
p_uthread_clear_local (void)
{
	PUThreadTlsState *state;
	PUThread	 *cur = NULL;
	pboolean	  detached;

	if (P_UNLIKELY (pp_uthread_tls_ready == FALSE))
		return FALSE;

	state = (PUThreadTlsState *) p_uthread_tls_root_get ();

	if (state == NULL)
		return TRUE;

	if (P_UNLIKELY ((state->flags & (PP_UTHREAD_TLS_FLAG_RETIRED | PP_UTHREAD_TLS_FLAG_CLEANING)) != 0 ||
			state->cb_depth > 0))
		return FALSE;

	if (P_UNLIKELY (state->current != NULL && ((PUThreadBase *) state->current)->ours == TRUE))
		return FALSE;

	detached = pp_uthread_tls_state_detach (state, &cur);

	if (cur != NULL)
		p_uthread_unref (cur);

	return detached;
}
