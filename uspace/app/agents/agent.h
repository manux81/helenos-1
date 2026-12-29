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
 * @file Interface between the user interface and the rest of the application
 *
 * Uses only basic types, so that it can be included together with headers
 * of ToaruOS libraries.
 */

#ifndef AGENT_H
#define AGENT_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
	/** Subscription of ChatGPT, signs in using a browser */
	acct_chatgpt,
	/** OpenAI API key */
	acct_openai,
	/** Claude API key */
	acct_claude,
	/** OpenCode Zen, paid by use */
	acct_zen,
	/** Subscription OpenCode Go */
	acct_go,
	/** OpenRouter */
	acct_openrouter,
	/** OrcaRouter */
	acct_orcarouter,
	/** Server compatible with OpenAI chosen by the user, may be local */
	acct_other,
	acct_count
} acct_id_t;

/** Protocol for communication with a model */
typedef enum {
	/** Responses API of OpenAI */
	proto_responses,
	/** Messages API of Anthropic */
	proto_messages,
	/** Chat Completions API, supported by most other services */
	proto_chat
} proto_t;

/** Model of a service */
typedef struct {
	char *name;
	/** Path on the server before the name of the request */
	char *path;
	proto_t proto;
} model_t;

/** Account */
typedef struct {
	const char *label;
	/** Key of the API or access token, @c NULL if not signed in */
	char *key;
	/** Selected model, its name is @c NULL if not known yet */
	model_t model;
	/** E-mail address or @c NULL */
	char *user;
	/** Address of the server, @c NULL if not known yet */
	char *host;
	unsigned port;
	/** Path of the API, only for a server chosen by the user */
	char *base;
	/** Do not use TLS, possible only in the local network */
	bool plain;
	/** File with other trusted certificates or @c NULL */
	char *ca_file;
	/* Only for signing in by a browser */
	char *refresh;
	char *client_id;
	long expires;
	/** Uptime when the token was renewed or zero */
	long renewed;
} account_t;

typedef enum {
	role_user,
	role_agent,
	role_tool,
	role_note,
	role_error
} role_t;

/** Part of a conversation */
typedef struct item {
	struct item *next;
	role_t role;
	char *text;
	/** Changes when the text is changed */
	unsigned version;
	/** Belongs to the user interface, freed by free() */
	void *layout;
} item_t;

typedef enum {
	chat_working,
	/** Waiting until the user allows or denies something */
	chat_asking,
	chat_done,
	chat_failed
} chat_state_t;

typedef enum {
	answer_none,
	answer_allow,
	answer_always,
	answer_deny
} answer_t;

/** Conversation with an agent */
typedef struct chat {
	struct chat *next;
	acct_id_t account;
	/** Model in use */
	model_t model;
	/** Random name of the conversation for services which want it */
	char session[40];
	char *title;
	/** What is being done now */
	char status[96];
	chat_state_t state;
	item_t *items;
	item_t *last;
	/** Steps of the plan, zero if there is no plan */
	int steps_done;
	int steps;
	/** Number of questions for the user */
	unsigned questions;
	/** Question for the user in the state chat_asking */
	char *question;
	char *detail;
	answer_t answer;
	/** Changes do not have to be allowed in this conversation */
	bool always;
	bool cancel;
	/** Message of the user which is not in the history yet */
	char *pending;
	/** Private data of the engine */
	void *engine;
} chat_t;

/** Signing in by a browser or entering of keys */
typedef struct {
	bool active;
	/** Address to be opened in the browser */
	char url[80];
	char message[160];
	bool failed;
} login_t;

/** Increases whenever something visible has changed */
extern unsigned agent_changes;

extern account_t accounts[acct_count];
extern acct_id_t account_current;

extern void accounts_load(void);
extern bool accounts_save(void);
/** Keys survive restart of the system */
extern bool accounts_persistent(void);
extern bool account_ready(acct_id_t);
extern void account_select(acct_id_t);
extern void account_select_ready(void);
extern void account_forget(acct_id_t);
extern bool account_any(void);
/** Set key of an API and check it */
extern void account_set_key(acct_id_t, const char *);
/** Set address of the server chosen by the user */
extern bool account_set_server(const char *);

extern chat_t *chat_list(void);
extern chat_t *chat_start(acct_id_t, const char *);
extern bool chat_continue(chat_t *, const char *);
extern void chat_stop(chat_t *);
extern void chat_answer(chat_t *, answer_t);

/** Get names of models of the account in the background */
extern void models_request(acct_id_t);
/** State of the list: ended by an empty name or NULL if it is not known */
extern model_t *models_get(acct_id_t);
extern const char *models_error(acct_id_t);
extern void model_select(acct_id_t, const model_t *);

/** Get text from the clipboard, freed by free(), NULL if there is none */
extern char *clipboard_text(void);

extern login_t login;
extern bool login_start(void);
extern void login_stop(void);

#endif

/** @}
 */
