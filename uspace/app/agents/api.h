/*
 * Copyright (c) 2026 Manuele Conti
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

/** @addtogroup agents
 * @{
 */
/**
 * @file Services which run models
 */

#ifndef API_H
#define API_H

#include <errno.h>
#include <stdbool.h>
#include "agent.h"
#include "strbuf.h"

enum {
	max_calls = 16
};

/** Tool the model wants to use */
typedef struct {
	char *id;
	char *name;
	/** Arguments, JSON */
	char *args;
} call_t;

/** One answer of the model */
typedef struct {
	/** Items to be added to the history, separated by commas */
	strbuf_t items;
	call_t calls[max_calls];
	int ncalls;
	/** Something was already shown to the user */
	bool started;
	/** It makes sense to try it again later */
	bool temporary;
	/** The server has said a reason of the error */
	bool explained;
	char error[1024];
} turn_t;

/** Called with pieces of text */
typedef void (*text_cb_t)(void *, const char *);

extern void api_add_user(proto_t, strbuf_t *, const char *);
extern void api_add_results(proto_t, strbuf_t *, const call_t *,
    char *const *, const bool *, int);
extern errno_t api_turn(acct_id_t, const model_t *, const char *, const char *,
    const char *, const char *, text_cb_t, void *, const bool *, turn_t *);
extern void api_forget(acct_id_t);
extern void turn_free(turn_t *);

extern errno_t oauth_exchange(account_t *, const char *, const char *,
    const char *, const char *, char *, size_t);
extern errno_t oauth_refresh(account_t *, char *, size_t);
extern void url_encode(strbuf_t *, const char *);

#endif

/** @}
 */
