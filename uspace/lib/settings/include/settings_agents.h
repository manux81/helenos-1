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

/** @addtogroup libsettings
 * @{
 */
/**
 * @file Requests to the service of agents
 */

#ifndef LIBSETTINGS_SETTINGS_AGENTS_H
#define LIBSETTINGS_SETTINGS_AGENTS_H

#include <ipc/common.h>
#include <stdbool.h>

#define AGENTS_SERVICE "desktop/agents"

typedef enum {
	/** A text for an agent follows */
	AGENTS_ASK = IPC_FIRST_USER_METHOD,
	/** Get accounts, an array of agents_account_t */
	AGENTS_GET_ACCOUNTS,
	/** Use the account in the first argument for new conversations */
	AGENTS_SELECT,
	/** Sign out */
	AGENTS_FORGET,
	/** Show the window with accounts */
	AGENTS_SHOW_ACCOUNTS,
	/** Start a conversation, or continue the last one if the first
	 * argument is not zero. Its text follows. The conversation belongs
	 * to the connection and stops when the connection is closed.
	 */
	AGENTS_TALK,
	/** Get what is new in the conversation, one agents_part_t */
	AGENTS_FOLLOW,
	/** Answer the question of the agent by agents_answer_t */
	AGENTS_ANSWER
} agents_request_t;

typedef enum {
	/** Nothing is new */
	AGENTS_PART_NONE,
	/** Text of the agent, more parts can belong together */
	AGENTS_PART_TEXT,
	/** What the agent has done */
	AGENTS_PART_ACTION,
	/** Plan or another information */
	AGENTS_PART_NOTE,
	/** The conversation has failed */
	AGENTS_PART_ERROR,
	/** The agent waits until the user allows something */
	AGENTS_PART_QUESTION,
	/** The question was answered elsewhere */
	AGENTS_PART_ANSWERED,
	/** The agent has finished */
	AGENTS_PART_END
} agents_part_type_t;

/** Part of a conversation */
typedef struct {
	agents_part_type_t type;
	/** The text does not continue the previous part */
	bool start;
	char text[2048];
} agents_part_t;

typedef enum {
	AGENTS_DENY,
	AGENTS_ALLOW,
	/** Do not ask in this conversation again */
	AGENTS_ALLOW_ALL
} agents_answer_t;

#endif

/** @}
 */
