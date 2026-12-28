/*
 * Copyright (c) 2001-2004 Jakub Jermar
 * Copyright (c) 2025 Jiří Zárevúcky
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * - Redistributions of source code must retain the above copyright
 *   notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 *   notice, this list of conditions and the following disclaimer in the
 *   documentation and/or other materials provided with the distribution.
 * - The name of the author may not be used to endorse or promote products
 *   derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/** @addtogroup kernel_sync
 * @{
 */

/**
 * @file
 * @brief Mutexes.
 */

#include <assert.h>
#include <errno.h>
#include <preemption.h>
#include <proc/thread.h>
#include <stdatomic.h>
#include <synch/mutex.h>
#include <synch/semaphore.h>
#include <synch/waitq.h>

/** Initialize mutex.
 *
 * @param mtx   Mutex.
 * @param type  Type of the mutex.
 */
void mutex_initialize(mutex_t *mtx, mutex_type_t type)
{
	*mtx = MUTEX_INITIALIZER(*mtx, type);
}

/** A race in mtx->owner access is unavoidable, so we have to make
 * access to it formally atomic. These are convenience functions to
 * read/write the variable without memory barriers, since we don't need
 * them and C11 atomics default to the strongest possible memory ordering
 * by default, which is utterly ridiculous.
 */
static inline thread_t *_get_owner(mutex_t *mtx)
{
	return atomic_load_explicit(&mtx->owner, memory_order_relaxed);
}

/** Counterpart to _get_owner(). */
static inline void _set_owner(mutex_t *mtx, thread_t *owner)
{
	atomic_store_explicit(&mtx->owner, owner, memory_order_relaxed);
}

/** Take the token of a mutex, wait for it if there is none.
 *
 * Nothing but one atomic operation is needed if the mutex is free, which is
 * the usual case. Threads get the mutex in the order in which they came.
 */
static inline void _take_token(mutex_t *mtx)
{
	if (atomic_fetch_sub_explicit(&mtx->tokens, 1,
	    memory_order_acquire) <= 0)
		semaphore_down(&mtx->sem);
}

/** Return the token of a mutex, give it to the first waiting thread. */
static inline void _return_token(mutex_t *mtx)
{
	if (atomic_fetch_add_explicit(&mtx->tokens, 1,
	    memory_order_release) < 0)
		semaphore_up(&mtx->sem);
}

/** Find out whether the mutex is currently locked.
 *
 * @param mtx  Mutex.
 *
 * @return  True if the mutex is locked, false otherwise.
 */
bool mutex_locked(mutex_t *mtx)
{
	if (!THREAD)
		return mtx->nesting > 0;

	return _get_owner(mtx) == THREAD;
}

/** Acquire mutex.
 *
 * This operation is uninterruptible and cannot fail.
 */
void mutex_lock(mutex_t *mtx)
{
	if (!THREAD) {
		assert(mtx->type == MUTEX_RECURSIVE || mtx->nesting == 0);
		mtx->nesting++;
		return;
	}

	if (_get_owner(mtx) == THREAD) {
		/* This will also detect nested locks on a non-recursive mutex. */
		assert(mtx->type == MUTEX_RECURSIVE);
		assert(mtx->nesting > 0);
		mtx->nesting++;
		return;
	}

	assert(!PREEMPTION_DISABLED);
	_take_token(mtx);

	_set_owner(mtx, THREAD);
	assert(mtx->nesting == 0);
	mtx->nesting = 1;
}

/** Acquire mutex with timeout.
 *
 * @param mtx    Mutex.
 * @param usec   Timeout in microseconds.
 *
 * @return EOK if lock was successfully acquired, something else otherwise.
 */
errno_t mutex_lock_timeout(mutex_t *mtx, uint32_t usec)
{
	if (!THREAD) {
		assert(mtx->type == MUTEX_RECURSIVE || mtx->nesting == 0);
		mtx->nesting++;
		return EOK;
	}

	if (_get_owner(mtx) == THREAD) {
		assert(mtx->type == MUTEX_RECURSIVE);
		assert(mtx->nesting > 0);
		mtx->nesting++;
		return EOK;
	}

	if (usec == 0) {
		int expected = 1;

		if (!atomic_compare_exchange_strong_explicit(&mtx->tokens,
		    &expected, 0, memory_order_acquire, memory_order_relaxed))
			return ETIMEOUT;
	} else if (atomic_fetch_sub_explicit(&mtx->tokens, 1,
	    memory_order_acquire) <= 0) {
		/*
		 * If the time runs out, the wait queue ignores one wakeup.
		 * It is the one which we may cause by returning the token,
		 * or the one from a thread which has already counted with us.
		 */
		errno_t rc = _waitq_sleep_timeout(&mtx->sem.wq, usec,
		    SYNCH_FLAGS_NON_BLOCKING | SYNCH_FLAGS_FUTEX);
		if (rc != EOK) {
			_return_token(mtx);
			return rc;
		}
	}

	_set_owner(mtx, THREAD);
	assert(mtx->nesting == 0);
	mtx->nesting = 1;
	return EOK;
}

/** Attempt to acquire mutex without blocking.
 *
 * @return EOK if lock was successfully acquired, something else otherwise.
 */
errno_t mutex_trylock(mutex_t *mtx)
{
	return mutex_lock_timeout(mtx, 0);
}

/** Release mutex.
 *
 * @param mtx  Mutex.
 */
void mutex_unlock(mutex_t *mtx)
{
	if (--mtx->nesting > 0) {
		assert(mtx->type == MUTEX_RECURSIVE);
		return;
	}

	assert(mtx->nesting == 0);

	if (!THREAD)
		return;

	assert(_get_owner(mtx) == THREAD);
	_set_owner(mtx, NULL);

	_return_token(mtx);
}

/** @}
 */
