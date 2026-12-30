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
 *
 * OpenAI is used by the Responses API, Claude by the Messages API and most
 * other models by the Chat Completions API. All of them stream their answers
 * as server-sent events. Nothing is stored on servers of OpenAI, the whole
 * conversation is sent each time.
 */

#include <errno.h>
#include <fibril.h>
#include <https/https.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <time.h>
#include "accounts.h"
#include "api.h"
#include <json.h>

#define AUTH_HOST "auth.openai.com"
#define AUTH_PATH "/api/accounts/oauth/token"
#define AUTH_ISSUER "https://auth.openai.com"
#define AUTH_RESOURCE "https://api.openai.com/v1"
#define AUTH_SCOPE "chatgpt.tokens.use.direct"

enum {
	max_event = 4 * 1024 * 1024,
	max_blocks = 64,
	max_reply = 64 * 1024,
	/** Limit of one answer, required by the Messages API */
	max_tokens = 16000
};

/** Service */
typedef struct {
	/** Path of the list of models */
	const char *models;
	/** Path before names of requests if the list does not contain it */
	const char *path;
	proto_t proto;
} service_t;

static const service_t services[acct_count] = {
	[acct_chatgpt] = { "/v1/models", "/v1", proto_responses },
	[acct_openai] = { "/v1/models", "/v1", proto_responses },
	[acct_claude] = { "/v1/models?limit=100", "/v1", proto_messages },
	[acct_zen] = { "/inference/v1/models", "/inference/openai/v1",
	    proto_chat },
	[acct_go] = { "/inference/go/v1/models", "/inference/go/openai/v1",
	    proto_chat },
	[acct_openrouter] = { "/api/v1/models?supported_parameters=tools",
	    "/api/v1", proto_chat },
	[acct_orcarouter] = { "/v1/models", "/v1", proto_chat },
	[acct_other] = { NULL, NULL, proto_chat }
};

/** Part of an answer of Claude, or a call in Chat Completions */
typedef struct {
	enum {
		block_other,
		block_text,
		block_thinking,
		block_tool
	} type;
	strbuf_t text;
	strbuf_t signature;
	/** Start of the block for types we do not know */
	strbuf_t raw;
	char *id;
	char *name;
	/** Number of the call given by the service */
	long index;
} block_t;

/** Answer being received */
typedef struct {
	turn_t *turn;
	text_cb_t text_cb;
	void *arg;
	proto_t proto;
	bool completed;
	bool failed;
	block_t blocks[max_blocks];
	int nblocks;
	char stop_reason[32];
	/* Only for Chat Completions */
	strbuf_t content;
	strbuf_t reasoning;
	/** Other form of the reasoning, items separated by commas */
	strbuf_t details;
	/** The service calls the reasoning reasoning_content */
	bool long_name;
} stream_t;

/** Number of the last call without an identifier */
static unsigned call_number;

static void turn_error(turn_t *turn, const char *what, const char *message)
{
	(void) snprintf(turn->error, sizeof(turn->error), "%s%s%s", what,
	    message[0] != '\0' ? ": " : "", message);
}

/** Start an item of the history. */
static void next_item(strbuf_t *sb)
{
	if (sb->len > 0)
		strbuf_add(sb, ",");
}

/** Add a message of the user to the history. */
void api_add_user(proto_t proto, strbuf_t *history, const char *text)
{
	next_item(history);
	if (proto == proto_chat) {
		strbuf_add(history, "{\"role\":\"user\",\"content\":");
		strbuf_json(history, text);
		strbuf_add(history, "}");
		return;
	}
	if (proto == proto_messages) {
		strbuf_add(history, "{\"role\":\"user\",\"content\":"
		    "[{\"type\":\"text\",\"text\":");
	} else {
		strbuf_add(history, "{\"type\":\"message\",\"role\":\"user\","
		    "\"content\":[{\"type\":\"input_text\",\"text\":");
	}
	strbuf_json(history, text);
	strbuf_add(history, "}]}");
}

/** Add results of tools to the history.
 *
 * @param proto Protocol
 * @param history History
 * @param calls Calls of tools
 * @param results Texts returned by them
 * @param failed Which of them have failed
 * @param n Number of calls
 */
void api_add_results(proto_t proto, strbuf_t *history, const call_t *calls,
    char *const *results, const bool *failed, int n)
{
	bool claude = proto == proto_messages;

	if (claude) {
		next_item(history);
		strbuf_add(history, "{\"role\":\"user\",\"content\":[");
	}

	for (int i = 0; i < n; i++) {
		if (claude) {
			if (i > 0)
				strbuf_add(history, ",");
			strbuf_add(history, "{\"type\":\"tool_result\","
			    "\"tool_use_id\":");
			strbuf_json(history, calls[i].id);
			if (failed[i])
				strbuf_add(history, ",\"is_error\":true");
			strbuf_add(history, ",\"content\":");
		} else if (proto == proto_chat) {
			next_item(history);
			strbuf_add(history, "{\"role\":\"tool\","
			    "\"tool_call_id\":");
			strbuf_json(history, calls[i].id);
			strbuf_add(history, ",\"content\":");
		} else {
			next_item(history);
			strbuf_add(history, "{\"type\":\"function_call_output\","
			    "\"call_id\":");
			strbuf_json(history, calls[i].id);
			strbuf_add(history, ",\"output\":");
		}
		strbuf_json(history, results[i] != NULL && results[i][0] !=
		    '\0' ? results[i] : "(no output)");
		strbuf_add(history, "}");
	}

	if (claude)
		strbuf_add(history, "]}");
}

static void add_call(turn_t *turn, const char *id, const char *name,
    const char *args)
{
	call_t *call;

	if (turn->ncalls >= max_calls)
		return;
	call = &turn->calls[turn->ncalls++];
	call->id = text_dup(id);
	call->name = text_dup(name);
	call->args = text_dup(args[0] != '\0' ? args : "{}");
}

/** Free data of an answer. */
void turn_free(turn_t *turn)
{
	for (int i = 0; i < turn->ncalls; i++) {
		free(turn->calls[i].id);
		free(turn->calls[i].name);
		free(turn->calls[i].args);
	}
	strbuf_free(&turn->items);
	memset(turn, 0, sizeof(*turn));
}

static void show_text(stream_t *s, const char *text)
{
	if (text[0] != '\0') {
		s->turn->started = true;
		s->text_cb(s->arg, text);
	}
}

/** Process event of the Responses API. */
static void openai_event(stream_t *s, json_t *event)
{
	const char *type = json_str(event, "type");
	json_t *response = json_get(event, "response");
	json_t *error;

	if (str_cmp(type, "response.output_text.delta") == 0 ||
	    str_cmp(type, "response.refusal.delta") == 0) {
		show_text(s, json_str(event, "delta"));
	} else if (str_cmp(type, "response.output_item.done") == 0) {
		json_t *item = json_get(event, "item");
		bool first = true;

		if (item == NULL || item->type != json_object)
			return;
		if (str_cmp(json_str(item, "type"), "function_call") == 0) {
			if (s->turn->ncalls >= max_calls)
				return;
			add_call(s->turn, json_str(item, "call_id"),
			    json_str(item, "name"),
			    json_str(item, "arguments"));
		}

		/* Items are not stored by the server, so they have no name */
		next_item(&s->turn->items);
		strbuf_add(&s->turn->items, "{");
		for (json_t *m = item->child; m != NULL; m = m->next) {
			if (str_cmp(m->name, "id") == 0 ||
			    str_cmp(m->name, "status") == 0)
				continue;
			if (!first)
				strbuf_add(&s->turn->items, ",");
			first = false;
			strbuf_json(&s->turn->items, m->name);
			strbuf_add(&s->turn->items, ":");
			json_write(m, &s->turn->items);
		}
		strbuf_add(&s->turn->items, "}");
	} else if (str_cmp(type, "response.completed") == 0) {
		s->completed = true;
	} else if (str_cmp(type, "response.failed") == 0) {
		error = json_get(response, "error");
		turn_error(s->turn, "The service has failed",
		    json_str(error, "message"));
		s->failed = true;
	} else if (str_cmp(type, "response.incomplete") == 0) {
		turn_error(s->turn, "The answer is not complete",
		    json_str(json_get(response, "incomplete_details"),
		    "reason"));
		s->failed = true;
	} else if (str_cmp(type, "error") == 0) {
		error = json_get(event, "error");
		turn_error(s->turn, "The service has failed",
		    json_str(error != NULL ? error : event, "message"));
		s->failed = true;
	}
}

/** Add the whole answer of Claude to the history. */
static void claude_finish(stream_t *s)
{
	strbuf_t *sb = &s->turn->items;
	bool first = true;

	strbuf_add(sb, "{\"role\":\"assistant\",\"content\":[");
	for (int i = 0; i < s->nblocks; i++) {
		block_t *b = &s->blocks[i];

		/* Empty texts are refused */
		if (b->type == block_text && b->text.len == 0)
			continue;
		if (!first)
			strbuf_add(sb, ",");
		first = false;

		switch (b->type) {
		case block_text:
			strbuf_add(sb, "{\"type\":\"text\",\"text\":");
			strbuf_json(sb, strbuf_get(&b->text));
			strbuf_add(sb, "}");
			break;
		case block_thinking:
			strbuf_add(sb, "{\"type\":\"thinking\",\"thinking\":");
			strbuf_json(sb, strbuf_get(&b->text));
			strbuf_add(sb, ",\"signature\":");
			strbuf_json(sb, strbuf_get(&b->signature));
			strbuf_add(sb, "}");
			break;
		case block_tool:
			strbuf_add(sb, "{\"type\":\"tool_use\",\"id\":");
			strbuf_json(sb, b->id);
			strbuf_add(sb, ",\"name\":");
			strbuf_json(sb, b->name);
			strbuf_printf(sb, ",\"input\":%s}", b->text.len > 0 ?
			    b->text.str : "{}");
			break;
		default:
			strbuf_add(sb, strbuf_get(&b->raw));
			break;
		}
	}
	strbuf_add(sb, "]}");
	/* An answer without any content cannot be a part of the history */
	if (first)
		strbuf_clear(sb);
}

/** Process event of the Messages API. */
static void claude_event(stream_t *s, json_t *event)
{
	const char *type = json_str(event, "type");
	long index = json_int(event, "index", -1);
	block_t *b;

	if (str_cmp(type, "content_block_start") == 0) {
		json_t *block = json_get(event, "content_block");
		const char *kind = json_str(block, "type");

		if (index != s->nblocks || index >= max_blocks ||
		    block == NULL) {
			turn_error(s->turn, "The answer is not valid", "");
			s->failed = true;
			return;
		}
		b = &s->blocks[s->nblocks++];
		if (str_cmp(kind, "text") == 0) {
			b->type = block_text;
			strbuf_add(&b->text, json_str(block, "text"));
			show_text(s, json_str(block, "text"));
		} else if (str_cmp(kind, "thinking") == 0) {
			b->type = block_thinking;
		} else if (str_cmp(kind, "tool_use") == 0) {
			b->type = block_tool;
			b->id = text_dup(json_str(block, "id"));
			b->name = text_dup(json_str(block, "name"));
		} else {
			json_write(block, &b->raw);
		}
	} else if (str_cmp(type, "content_block_delta") == 0) {
		json_t *delta = json_get(event, "delta");
		const char *kind = json_str(delta, "type");

		if (index < 0 || index >= s->nblocks)
			return;
		b = &s->blocks[index];
		if (str_cmp(kind, "text_delta") == 0) {
			strbuf_add(&b->text, json_str(delta, "text"));
			show_text(s, json_str(delta, "text"));
		} else if (str_cmp(kind, "thinking_delta") == 0) {
			strbuf_add(&b->text, json_str(delta, "thinking"));
		} else if (str_cmp(kind, "signature_delta") == 0) {
			strbuf_add(&b->signature, json_str(delta, "signature"));
		} else if (str_cmp(kind, "input_json_delta") == 0) {
			strbuf_add(&b->text, json_str(delta, "partial_json"));
		}
	} else if (str_cmp(type, "message_delta") == 0) {
		str_cpy(s->stop_reason, sizeof(s->stop_reason),
		    json_str(json_get(event, "delta"), "stop_reason"));
	} else if (str_cmp(type, "message_stop") == 0) {
		if (str_cmp(s->stop_reason, "max_tokens") == 0) {
			turn_error(s->turn, "The answer is too long", "");
			s->failed = true;
			return;
		}
		for (int i = 0; i < s->nblocks; i++) {
			b = &s->blocks[i];
			if (b->type != block_tool)
				continue;
			/* It goes to the history as it is, so check it */
			json_t *args = b->text.len > 0 ?
			    json_parse(b->text.str) : NULL;
			if (args == NULL)
				strbuf_clear(&b->text);
			json_free(args);
			if (s->turn->ncalls >= max_calls) {
				turn_error(s->turn, "Too many tools at once",
				    "");
				s->failed = true;
				return;
			}
			add_call(s->turn, b->id, b->name, strbuf_get(&b->text));
		}
		claude_finish(s);
		if (str_cmp(s->stop_reason, "refusal") == 0)
			show_text(s, "\n(The model declined to answer.)");
		s->completed = true;
	} else if (str_cmp(type, "error") == 0) {
		json_t *error = json_get(event, "error");

		turn_error(s->turn, "The service has failed",
		    json_str(error, "message"));
		s->turn->temporary = str_cmp(json_str(error, "type"),
		    "overloaded_error") == 0;
		s->failed = true;
	}
}

/** Add a piece of a call to the answer.
 *
 * The index tells which call it is, but some servers do not send it or send
 * always the same one with different identifiers.
 */
static void chat_call(stream_t *s, const json_t *piece)
{
	const json_t *function = json_get(piece, "function");
	const char *id = json_str(piece, "id");
	const char *name = json_str(function, "name");
	long index = json_int(piece, "index", -1);
	block_t *b = NULL;

	if (index < 0 && id[0] == '\0' && name[0] == '\0')
		index = s->nblocks > 0 ? s->blocks[s->nblocks - 1].index : -1;
	for (int i = s->nblocks - 1; i >= 0 && index >= 0; i--) {
		if (s->blocks[i].index == index) {
			b = &s->blocks[i];
			break;
		}
	}
	if (b != NULL && id[0] != '\0' && b->id != NULL &&
	    str_cmp(b->id, id) != 0)
		b = NULL;

	if (b == NULL) {
		if (s->nblocks >= max_calls) {
			turn_error(s->turn, "Too many tools at once", "");
			s->failed = true;
			return;
		}
		b = &s->blocks[s->nblocks];
		b->type = block_tool;
		b->index = index >= 0 ? index : s->nblocks;
		s->nblocks++;
	}
	if (b->id == NULL && id[0] != '\0')
		b->id = text_dup(id);
	if (b->name == NULL && name[0] != '\0')
		b->name = text_dup(name);
	strbuf_add(&b->text, json_str(function, "arguments"));
}

/** Add the whole answer of a Chat Completions model to the history. */
static void chat_finish(stream_t *s)
{
	strbuf_t *sb = &s->turn->items;

	if (s->failed || s->completed)
		return;
	s->completed = true;
	if (str_cmp(s->stop_reason, "length") == 0) {
		turn_error(s->turn, "The answer is too long", "");
		s->failed = true;
		return;
	}
	if (str_cmp(s->stop_reason, "content_filter") == 0)
		show_text(s, "\n(The service stopped the answer.)");
	if (s->content.len == 0 && s->nblocks == 0)
		return;

	strbuf_add(sb, "{\"role\":\"assistant\",\"content\":");
	if (s->content.len > 0)
		strbuf_json(sb, s->content.str);
	else
		strbuf_add(sb, "null");

	/* Models which think need it back in the way they have sent it */
	if (s->details.len > 0) {
		strbuf_printf(sb, ",\"reasoning_details\":[%s]",
		    s->details.str);
	} else if (s->reasoning.len > 0) {
		strbuf_add(sb, s->long_name ? ",\"reasoning_content\":" :
		    ",\"reasoning\":");
		strbuf_json(sb, s->reasoning.str);
	}

	for (int i = 0; i < s->nblocks; i++) {
		block_t *b = &s->blocks[i];
		json_t *args = json_parse(strbuf_get(&b->text));
		char id[24];

		/* It goes to the history, so it must be valid */
		if (args == NULL) {
			strbuf_clear(&b->text);
			strbuf_add(&b->text, "{}");
		}
		json_free(args);
		if (b->id == NULL) {
			(void) snprintf(id, sizeof(id), "call_%u",
			    ++call_number);
			b->id = text_dup(id);
		}
		if (b->id == NULL || b->name == NULL) {
			turn_error(s->turn, "The answer is not valid", "");
			s->failed = true;
			return;
		}

		strbuf_add(sb, i == 0 ? ",\"tool_calls\":[" : ",");
		strbuf_add(sb, "{\"type\":\"function\",\"id\":");
		strbuf_json(sb, b->id);
		strbuf_add(sb, ",\"function\":{\"name\":");
		strbuf_json(sb, b->name);
		strbuf_add(sb, ",\"arguments\":");
		strbuf_json(sb, strbuf_get(&b->text));
		strbuf_add(sb, "}}");
		add_call(s->turn, b->id, b->name, strbuf_get(&b->text));
	}
	strbuf_add(sb, s->nblocks > 0 ? "]}" : "}");
}

/** Process event of the Chat Completions API. */
static void chat_event(stream_t *s, json_t *event)
{
	json_t *error = json_get(event, "error");
	json_t *choices = json_get(event, "choices");
	json_t *choice = choices != NULL ? choices->child : NULL;
	json_t *delta = json_get(choice, "delta");
	json_t *list;
	const char *text;

	if (error == NULL || error->type == json_null)
		error = json_get(choice, "error");
	if (error != NULL && error->type != json_null) {
		text = json_str(error, "message");
		turn_error(s->turn, "The service has failed", text[0] != '\0' ?
		    text : json_str(event, "error"));
		s->failed = true;
		return;
	}

	text = json_str(delta, "content");
	strbuf_add(&s->content, text);
	show_text(s, text);

	text = json_str(delta, "reasoning_content");
	if (text[0] != '\0')
		s->long_name = true;
	else
		text = json_str(delta, "reasoning");
	strbuf_add(&s->reasoning, text);

	list = json_get(delta, "reasoning_details");
	for (json_t *i = list != NULL ? list->child : NULL; i != NULL;
	    i = i->next) {
		next_item(&s->details);
		json_write(i, &s->details);
	}

	list = json_get(delta, "tool_calls");
	for (json_t *i = list != NULL ? list->child : NULL; i != NULL &&
	    !s->failed; i = i->next)
		chat_call(s, i);

	text = json_str(choice, "finish_reason");
	if (text[0] != '\0')
		str_cpy(s->stop_reason, sizeof(s->stop_reason), text);
}

/** Process a line of the stream of events. */
static void stream_line(stream_t *s, const char *line)
{
	json_t *event;

	/* The type of the event is also in its data */
	if (str_lcmp(line, "data:", 5) != 0)
		return;
	line += 5;
	while (*line == ' ')
		line++;
	if (s->proto == proto_chat && str_cmp(line, "[DONE]") == 0)
		chat_finish(s);
	if (*line != '{')
		return;

	event = json_parse(line);
	if (event == NULL)
		return;
	if (s->proto == proto_messages)
		claude_event(s, event);
	else if (s->proto == proto_chat)
		chat_event(s, event);
	else
		openai_event(s, event);
	json_free(event);
}

/** Lists of models, ended by an empty name */
static model_t *models[acct_count];
static char models_message[acct_count][160];
static bool models_busy[acct_count];
/** Changes when the account does */
static unsigned models_version[acct_count];

static void models_free(model_t *list)
{
	for (int i = 0; list != NULL && list[i].name != NULL; i++)
		set_model(&list[i], NULL);
	free(list);
}

/** Connections which can be used again. Making a new one is slow. */
static https_t *idle[acct_count];

/** Keep the connection for the next request or close it. */
static void finish_with(acct_id_t id, https_t *https)
{
	char buf[64];
	size_t n;

	if (https == NULL)
		return;
	/* Only the end mark of the response is usually left */
	for (int i = 0; i < 4 && !https_reusable(https); i++) {
		if (https_read(https, buf, sizeof(buf), &n) != EOK || n == 0)
			break;
	}
	if (idle[id] == NULL && https_reusable(https)) {
		https_set_cancel(https, NULL);
		idle[id] = https;
	} else {
		https_close(https);
	}
}

/** Do not use the old connection, the server or the key is different. */
void api_forget(acct_id_t id)
{
	https_close(idle[id]);
	idle[id] = NULL;
	models_free(models[id]);
	models[id] = NULL;
	models_version[id]++;
	models_message[id][0] = '\0';
}

static errno_t connect_to(const char *host, unsigned port, bool plain,
    const char *ca, const bool *cancel, https_t **rhttps, char *error,
    size_t size)
{
	https_params_t params;
	char *name = text_dup(host);
	char *file = ca != NULL ? text_dup(ca) : NULL;
	errno_t rc;

	/* The account may be changed while we are connecting */
	https_params_init(&params);
	params.host = name;
	params.port = port;
	params.plain = plain;
	params.ca_file = file;
	params.cancel = cancel;
	/* Models may think for a long time without sending anything */
	params.timeout = 300;
	rc = name != NULL && (ca == NULL || file != NULL) ?
	    https_connect(&params, rhttps, error, size) : ENOMEM;
	free(name);
	free(file);
	return rc;
}

/** Read a short response. */
static errno_t read_all(https_t *https, strbuf_t *sb)
{
	char buf[1024];
	size_t n;
	errno_t rc;

	while (sb->len < max_reply) {
		rc = https_read(https, buf, sizeof(buf), &n);
		if (rc != EOK || n == 0)
			return rc;
		strbuf_add_bytes(sb, buf, n);
	}
	return ELIMIT;
}

/** Get message from an error response.
 *
 * @param status Status code
 * @param text Body of the response
 * @param size Size of the request or zero if it is not interesting
 * @param turn Place to store the message
 */
static void describe_error(int status, const char *text, size_t size,
    turn_t *turn)
{
	static const char *const details[] = { "type", "code", "param" };
	json_t *root = json_parse(text);
	json_t *error = json_get(root, "error");
	const char *message = json_str(error, "message");
	char what[64];

	if (message[0] == '\0')
		message = json_str(root, "error_description");
	if (message[0] == '\0')
		message = json_str(root, "error");

	if (message[0] == '\0')
		message = json_str(root, "message");

	(void) snprintf(what, sizeof(what), status == 401 ?
	    "The account was not accepted" : status == 429 ?
	    "Limit of the account was reached" : "Error %d", status);
	turn_error(turn, what, message);

	/* The message alone can be just the name of the status */
	if (status != 401 && status >= 400 && status < 429) {
		bool plain = error == NULL || error->type != json_object;
		size_t len;

		for (size_t i = 0; i < sizeof(details) / sizeof(details[0]);
		    i++) {
			const char *value = json_str(error, details[i]);

			len = str_size(turn->error);
			if (value[0] != '\0') {
				turn->explained = true;
				(void) snprintf(turn->error + len,
				    sizeof(turn->error) - len, "\n%s: %s",
				    details[i], value);
			}
		}
		len = str_size(turn->error);
		if (size > 0) {
			(void) snprintf(turn->error + len,
			    sizeof(turn->error) - len,
			    "\nsize of the request: %zu KB%s%.300s",
			    size / 1024, plain ? "\n" : "", plain ? text : "");
		}
	}
	turn->temporary = status == 408 || status == 429 || status == 529 ||
	    (status >= 500 && status < 600);
	json_free(root);
}

static void add_auth(acct_id_t id, proto_t proto, strbuf_t *headers)
{
	account_t *acct = &accounts[id];

	strbuf_printf(headers, "Host: %s", acct->host);
	if (acct->port != (acct->plain ? 80 : 443))
		strbuf_printf(headers, ":%u", acct->port);
	strbuf_add(headers, "\r\nUser-Agent: HelenOS-agents/0.1\r\n");
	if (proto == proto_messages)
		strbuf_add(headers, "anthropic-version: 2023-06-01\r\n");
	if (acct->key == NULL)
		return;
	if (proto == proto_messages)
		strbuf_printf(headers, "x-api-key: %s\r\n", acct->key);
	if (id != acct_claude) {
		strbuf_printf(headers, "Authorization: Bearer %s\r\n",
		    acct->key);
	}
}

/** Free a string which contains a key. */
static void free_secret(strbuf_t *sb)
{
	if (sb->str != NULL)
		memset(sb->str, 0, sb->size);
	strbuf_free(sb);
}

/** Let the model answer.
 *
 * @param id Account
 * @param model Model
 * @param session Random name of the conversation
 * @param instructions Instructions for the model
 * @param tools Descriptions of tools, JSON array
 * @param history Items of the conversation
 * @param text_cb Function called with pieces of text
 * @param arg Argument to @a text_cb
 * @param cancel Set to true to stop it
 * @param turn Answer, has to be freed by turn_free()
 * @return EOK on success or an error code
 */
errno_t api_turn(acct_id_t id, const model_t *model, const char *session,
    const char *instructions, const char *tools, const char *history,
    text_cb_t text_cb, void *arg, const bool *cancel, turn_t *turn)
{
	account_t *acct = &accounts[id];
	static const char *const names[] = {
		[proto_responses] = "responses",
		[proto_messages] = "messages",
		[proto_chat] = "chat/completions"
	};
	strbuf_t target = { 0 };
	strbuf_t headers = { 0 };
	strbuf_t body = { 0 };
	strbuf_t line = { 0 };
	https_t *https = NULL;
	stream_t *s = NULL;
	char buf[2048];
	int status = 0;
	size_t n;
	errno_t rc;

	memset(turn, 0, sizeof(*turn));
	if (!account_ready(id) || model->name == NULL) {
		turn_error(turn, "The account is not connected", "");
		return EINVAL;
	}

	rc = account_refresh(id, turn->error, sizeof(turn->error));
	if (rc != EOK) {
		/* The network may need a while after the computer has slept */
		turn->temporary = rc != EPERM && rc != EINVAL;
		return rc;
	}

	strbuf_add(&body, "{\"model\":");
	strbuf_json(&body, model->name);
	if (model->proto == proto_chat) {
		strbuf_add(&body, ",\"stream\":true,\"messages\":["
		    "{\"role\":\"system\",\"content\":");
		strbuf_json(&body, instructions);
		strbuf_add(&body, "},");
	} else if (model->proto == proto_messages) {
		strbuf_printf(&body, ",\"max_tokens\":%d,\"stream\":true,"
		    "\"system\":[{\"type\":\"text\",\"text\":", max_tokens);
		strbuf_json(&body, instructions);
		strbuf_add(&body, ",\"cache_control\":{\"type\":"
		    "\"ephemeral\"}}],\"messages\":[");
	} else {
		strbuf_add(&body, ",\"store\":false,\"stream\":true,"
		    "\"include\":[\"reasoning.encrypted_content\"],"
		    "\"instructions\":");
		strbuf_json(&body, instructions);
		strbuf_add(&body, ",\"input\":[");
	}
	strbuf_add(&body, history);
	strbuf_add(&body, "],\"tools\":");
	strbuf_add(&body, tools);
	strbuf_add(&body, "}");

	strbuf_printf(&target, "%s/%s", model->path, names[model->proto]);
	add_auth(id, model->proto, &headers);
	if ((id == acct_zen || id == acct_go) && session[0] != '\0')
		strbuf_printf(&headers, "x-opencode-session: %s\r\n", session);
	strbuf_add(&headers, "Content-Type: application/json\r\n"
	    "Accept: text/event-stream\r\n");
	s = calloc(1, sizeof(stream_t));
	if (s == NULL || body.failed || headers.failed ||
	    target.failed) {
		turn_error(turn, "Out of memory", "");
		rc = ENOMEM;
		goto finish;
	}

	/* The server may have closed the old connection, then make a new one */
	https = idle[id];
	idle[id] = NULL;
	rc = EIO;
	if (https != NULL && https_reusable(https)) {
		https_set_cancel(https, cancel);
		rc = https_request(https, "POST", target.str,
		    headers.str, body.str, body.len, &status);
	}
	/* An old connection could also be the reason of a refusal */
	if ((rc != EOK || status == 400) && !*cancel) {
		https_close(https);
		https = NULL;
		rc = connect_to(acct->host, acct->port, acct->plain,
		    acct->ca_file, cancel, &https, turn->error, sizeof(turn->error));
		if (rc != EOK) {
			/* The network can be down after the computer slept */
			turn->temporary = rc != EINTR && rc != EPERM &&
			    rc != ENOMEM;
			goto finish;
		}
		rc = https_request(https, "POST", target.str,
		    headers.str, body.str, body.len, &status);
	}
	if (rc != EOK) {
		turn_error(turn, https_error(https), "");
		turn->temporary = rc != EINTR;
		goto finish;
	}

	if (status != 200) {
		(void) read_all(https, &line);
		describe_error(status, strbuf_get(&line), body.len, turn);
		/*
		 * It can be valid only according to our clock. Some servers
		 * say just Bad Request without a reason then.
		 */
		if ((status == 401 || (status == 400 && !turn->explained)) &&
		    account_expire(id))
			turn->temporary = true;
		rc = EIO;
		goto finish;
	}

	s->turn = turn;
	s->text_cb = text_cb;
	s->arg = arg;
	s->proto = model->proto;

	while (!s->completed && !s->failed) {
		rc = https_read(https, buf, sizeof(buf), &n);
		if (rc != EOK) {
			turn_error(turn, https_error(https), "");
			turn->temporary = rc != EINTR;
			goto finish;
		}
		if (n == 0) {
			/* Not all servers send the mark of the end */
			if (s->stop_reason[0] != '\0' &&
			    s->proto == proto_chat)
				chat_finish(s);
			break;
		}

		for (size_t i = 0, start = 0; i < n; i++) {
			if (buf[i] != '\n') {
				if (i == n - 1) {
					strbuf_add_bytes(&line, buf + start,
					    n - start);
				}
				continue;
			}
			strbuf_add_bytes(&line, buf + start, i - start);
			start = i + 1;
			if (line.len > 0 && line.str[line.len - 1] == '\r')
				line.str[--line.len] = '\0';
			stream_line(s, strbuf_get(&line));
			strbuf_clear(&line);
			if (s->completed || s->failed)
				break;
		}

		if (line.len > max_event || line.failed) {
			turn_error(turn, "The answer is too long", "");
			rc = ELIMIT;
			goto finish;
		}
	}

	if (s->failed) {
		rc = EIO;
	} else if (!s->completed) {
		turn_error(turn, "The connection was lost", "");
		turn->temporary = true;
		rc = EIO;
	} else if (turn->items.failed) {
		turn_error(turn, "Out of memory", "");
		rc = ENOMEM;
	}
finish:
	if (rc == EOK)
		finish_with(id, https);
	else
		https_close(https);
	free_secret(&headers);
	strbuf_free(&target);
	strbuf_free(&body);
	strbuf_free(&line);
	if (s != NULL) {
		strbuf_free(&s->content);
		strbuf_free(&s->reasoning);
		strbuf_free(&s->details);
		for (int i = 0; i < s->nblocks; i++) {
			strbuf_free(&s->blocks[i].text);
			strbuf_free(&s->blocks[i].signature);
			strbuf_free(&s->blocks[i].raw);
			free(s->blocks[i].id);
			free(s->blocks[i].name);
		}
		free(s);
	}
	return rc;
}

/*
 * Names of models
 */

model_t *models_get(acct_id_t id)
{
	return models[id];
}

const char *models_error(acct_id_t id)
{
	return models_message[id];
}

void model_select(acct_id_t id, const model_t *model)
{
	set_model(&accounts[id].model, model);
	(void) accounts_save();
}

/** Determine if the model is meant for conversations with tools. */
static bool model_usable(acct_id_t id, json_t *item, const char *name)
{
	static const char *const others[] = {
		"audio", "image", "realtime", "transcribe", "tts", "search",
		"embedding", "moderation", "instruct", "sora", "whisper",
		"dall-e", "babbage", "davinci"
	};

	if (name[0] == '\0')
		return false;
	if (id == acct_chatgpt) {
		const char *visibility = json_str(item, "visibility");

		return visibility[0] == '\0' ||
		    str_cmp(visibility, "list") == 0;
	}
	if (id == acct_zen || id == acct_go) {
		size_t len = str_size(name);

		/* Free models may be used only by OpenCode itself */
		if (str_cmp(name, "big-pickle") == 0 || (len > 5 &&
		    str_cmp(name + len - 5, "-free") == 0))
			return false;
	}
	if (id == acct_openai) {
		for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
			if (str_str(name, others[i]) != NULL)
				return false;
		}
	}
	return true;
}

/** Find out how to use a model of OpenCode.
 *
 * The list says which protocols the model understands and their addresses.
 *
 * @param id Account
 * @param item Model from the list
 * @param rproto Place to store the protocol
 * @return Path, or @c NULL if we cannot use the model
 */
static const char *model_path(acct_id_t id, const json_t *item, proto_t *rproto)
{
	static const struct {
		const char *name;
		proto_t proto;
	} known[] = {
		{ "chat-completions", proto_chat },
		{ "messages", proto_messages },
		{ "responses", proto_responses }
	};
	const char *best = json_str(item, "recommended_api");
	const char *type = json_str(item, "type");
	const json_t *api = json_get(item, "api");
	const json_t *tools = json_get(json_get(item, "capabilities"), "tools");
	const char *path = NULL;

	*rproto = services[id].proto;
	if (api == NULL || api->type != json_object)
		return services[id].path;
	if ((type[0] != '\0' && str_cmp(type, "chat") != 0) ||
	    (tools != NULL && !json_true(tools, "supported")))
		return NULL;

	for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
		const char *url = json_str(json_get(api, known[i].name),
		    "base_url");
		size_t len = str_size(accounts[id].host);

		/* The key must not go anywhere else */
		if (str_lcmp(url, "https://", 8) != 0 ||
		    str_lcmp(url + 8, accounts[id].host, len) != 0 ||
		    url[8 + len] != '/')
			continue;
		if (path == NULL || str_cmp(best, known[i].name) == 0) {
			path = url + 8 + len;
			*rproto = known[i].proto;
		}
	}
	for (const char *p = path; p != NULL && *p != '\0'; p++) {
		if (*p <= ' ' || *p > '~')
			return NULL;
	}
	return path;
}

/** Choose a model if none was selected.
 *
 * The first one is the newest. Claude is paid by use, so prefer the one in
 * the middle, user can choose another. Services with models of many companies
 * have no obvious choice, so the user has to do it.
 */
static void choose_model(acct_id_t id)
{
	const model_t *list = models[id];
	const model_t *best = &list[0];

	if (accounts[id].model.name != NULL || best->name == NULL)
		return;
	if (id == acct_zen || id == acct_go || id == acct_openrouter ||
	    id == acct_orcarouter || (id == acct_other && list[1].name != NULL))
		return;
	for (int i = 0; id == acct_claude && list[i].name != NULL; i++) {
		if (str_str(list[i].name, "sonnet") != NULL) {
			best = &list[i];
			break;
		}
	}
	model_select(id, best);
}

/** Sort a list which mixes models of many companies by names. */
static void sort_models(model_t *list, int count)
{
	for (int i = 1; i < count; i++) {
		model_t model = list[i];
		int pos = i;

		for (; pos > 0 && str_cmp(list[pos - 1].name, model.name) > 0;
		    pos--)
			list[pos] = list[pos - 1];
		list[pos] = model;
	}
}

static errno_t models_load(acct_id_t id)
{
	account_t *acct = &accounts[id];
	strbuf_t headers = { 0 };
	strbuf_t text = { 0 };
	turn_t turn = { 0 };
	https_t *https = NULL;
	json_t *root = NULL;
	json_t *list;
	long *created = NULL;
	model_t *result = NULL;
	strbuf_t target = { 0 };
	int count = 0;
	int status;
	errno_t rc;

	rc = account_refresh(id, turn.error, sizeof(turn.error));
	if (rc != EOK)
		goto finish;

	if (services[id].models != NULL)
		strbuf_add(&target, services[id].models);
	else
		strbuf_printf(&target, "%s/models", acct->base);
	add_auth(id, services[id].proto, &headers);
	if (target.failed || headers.failed) {
		rc = ENOMEM;
		goto finish;
	}
	rc = connect_to(acct->host, acct->port, acct->plain, acct->ca_file,
	    NULL, &https, turn.error, sizeof(turn.error));
	if (rc != EOK)
		goto finish;
	rc = https_request(https, "GET", target.str, headers.str, NULL, 0,
	    &status);
	if (rc == EOK) {
		do {
			char buf[1024];
			size_t n;

			rc = https_read(https, buf, sizeof(buf), &n);
			if (rc != EOK || n == 0)
				break;
			strbuf_add_bytes(&text, buf, n);
		} while (text.len < max_event);
	}
	if (rc != EOK) {
		turn_error(&turn, https_error(https), "");
		goto finish;
	}
	if (status != 200) {
		describe_error(status, strbuf_get(&text), 0, &turn);
		rc = EIO;
		goto finish;
	}

	root = json_parse(strbuf_get(&text));
	list = json_get(root, "models");
	if (list == NULL)
		list = json_get(root, "data");
	for (json_t *item = list != NULL ? list->child : NULL; item != NULL;
	    item = item->next)
		count++;
	result = calloc(count + 1, sizeof(model_t));
	created = calloc(count + 1, sizeof(long));
	if (result == NULL || created == NULL) {
		rc = ENOMEM;
		goto finish;
	}

	count = 0;
	for (json_t *item = list != NULL ? list->child : NULL; item != NULL;
	    item = item->next) {
		const char *name = json_str(item, "slug");
		long when = json_int(item, "created", 0);
		const char *path;
		model_t model = { 0 };
		int pos;

		if (name[0] == '\0')
			name = json_str(item, "id");
		if (!model_usable(id, item, name))
			continue;
		if (id == acct_other) {
			path = acct->base;
			model.proto = services[id].proto;
		} else {
			path = model_path(id, item, &model.proto);
		}
		if (path == NULL)
			continue;
		model.name = text_dup(name);
		model.path = text_dup(path);
		if (model.name == NULL || model.path == NULL) {
			set_model(&model, NULL);
			rc = ENOMEM;
			goto finish;
		}

		/* From the newest one, if the service does not sort them */
		for (pos = count; pos > 0 && created[pos - 1] < when; pos--) {
			created[pos] = created[pos - 1];
			result[pos] = result[pos - 1];
		}
		created[pos] = when;
		result[pos] = model;
		count++;
	}

	if (id == acct_openrouter || id == acct_orcarouter ||
	    id == acct_zen || id == acct_go)
		sort_models(result, count);
	if (count == 0) {
		turn_error(&turn, "The account has no models", "");
		rc = ENOENT;
		goto finish;
	}

	models_free(models[id]);
	models[id] = result;
	result = NULL;
	choose_model(id);
finish:
	if (rc != EOK) {
		str_cpy(models_message[id], sizeof(models_message[id]),
		    turn.error[0] != '\0' ? turn.error : "Out of memory");
	} else {
		models_message[id][0] = '\0';
	}
	https_close(https);
	free_secret(&headers);
	strbuf_free(&target);
	strbuf_free(&text);
	json_free(root);
	free(created);
	models_free(result);
	return rc;
}

static errno_t models_fibril(void *arg)
{
	acct_id_t id = (acct_id_t) (uintptr_t) arg;

	unsigned version;

	do {
		version = models_version[id];
		(void) models_load(id);
	} while (version != models_version[id] && account_ready(id));
	models_busy[id] = false;
	agent_changes++;
	return EOK;
}

void models_request(acct_id_t id)
{
	fid_t fid;

	if (models_busy[id] || !account_ready(id))
		return;
	models_message[id][0] = '\0';
	fid = fibril_create(models_fibril, (void *) (uintptr_t) id);
	if (fid != 0) {
		models_busy[id] = true;
		fibril_add_ready(fid);
	}
}

/*
 * Signing in
 */

/** Append a string encoded for a URL or a form. */
void url_encode(strbuf_t *sb, const char *str)
{
	for (; *str != '\0'; str++) {
		unsigned char c = *str;

		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9') || c == '-' || c == '.' ||
		    c == '_' || c == '~')
			strbuf_add_bytes(sb, str, 1);
		else
			strbuf_printf(sb, "%%%02X", c);
	}
}

static void form_add(strbuf_t *sb, const char *name, const char *value)
{
	if (sb->len > 0)
		strbuf_add(sb, "&");
	strbuf_printf(sb, "%s=", name);
	url_encode(sb, value);
}

static int base64_digit(char c)
{
	if (c >= 'A' && c <= 'Z')
		return c - 'A';
	if (c >= 'a' && c <= 'z')
		return c - 'a' + 26;
	if (c >= '0' && c <= '9')
		return c - '0' + 52;
	return c == '-' || c == '+' ? 62 : c == '_' || c == '/' ? 63 : -1;
}

/** Get claims from an ID token.
 *
 * The token comes directly from its issuer over a verified connection, which
 * OpenID Connect allows to use instead of verification of the signature
 * (OpenID Connect Core 1.0, section 3.1.3.7).
 */
static json_t *token_claims(const char *token)
{
	strbuf_t sb = { 0 };
	const char *p = str_chr(token, '.');
	unsigned bits = 0;
	int nbits = 0;
	json_t *claims;

	if (p == NULL)
		return NULL;
	for (p++; *p != '\0' && *p != '.'; p++) {
		int digit = base64_digit(*p);

		if (digit < 0)
			break;
		bits = (bits << 6) | digit;
		nbits += 6;
		if (nbits >= 8) {
			char c = (bits >> (nbits - 8)) & 0xff;

			nbits -= 8;
			strbuf_add_bytes(&sb, &c, 1);
		}
	}
	claims = json_parse(strbuf_get(&sb));
	strbuf_free(&sb);
	return claims;
}

/** Determine if a token is meant for us.
 *
 * The audience is a string or an array of strings (RFC 7519, section 4.1.3).
 * Other parties are not trusted, so there must not be any.
 */
static bool check_audience(const json_t *claims, const char *client_id)
{
	const json_t *aud = json_get(claims, "aud");

	if (aud != NULL && aud->type == json_array) {
		aud = aud->child;
		if (aud != NULL && aud->next != NULL)
			return false;
	}
	return aud != NULL && aud->type == json_string &&
	    str_cmp(aud->str, client_id) == 0;
}

/** Check claims from an ID token.
 *
 * @return Description of the problem or @c NULL
 */
static const char *check_claims(const json_t *claims, const char *client_id,
    const char *nonce)
{
	if (claims == NULL)
		return "it cannot be read";
	if (str_cmp(json_str(claims, "iss"), AUTH_ISSUER) != 0)
		return "wrong issuer";
	if (!check_audience(claims, client_id))
		return "it is for another application";
	if (str_cmp(json_str(claims, "nonce"), nonce) != 0)
		return "it belongs to another attempt";
	return NULL;
}

/** Determine if a word is in a list separated by spaces. */
static bool has_word(const char *list, const char *word)
{
	size_t len = str_size(word);

	while (*list != '\0') {
		if (str_lcmp(list, word, len) == 0 &&
		    (list[len] == ' ' || list[len] == '\0'))
			return true;
		while (*list != '\0' && *list != ' ')
			list++;
		while (*list == ' ')
			list++;
	}
	return false;
}

/** Send a request to the server which issues tokens. */
static errno_t oauth_post(account_t *acct, strbuf_t *form, const char *nonce,
    char *error, size_t size)
{
	strbuf_t text = { 0 };
	https_t *https = NULL;
	turn_t turn = { 0 };
	json_t *root = NULL;
	json_t *claims = NULL;
	const char *scope;
	int status;
	errno_t rc;

	/* The same server is used for everything in tests */
	bool test = acct->ca_file != NULL;
	const char *host = test ? acct->host : AUTH_HOST;

	rc = connect_to(host, test ? acct->port : 443, false, acct->ca_file,
	    NULL, &https, error, size);
	if (rc != EOK)
		goto finish;

	strbuf_printf(&text, "Host: %s\r\nUser-Agent: HelenOS-agents/0.1\r\n"
	    "Content-Type: application/x-www-form-urlencoded\r\n"
	    "Accept: application/json\r\n", host);
	rc = https_request(https, "POST", AUTH_PATH, strbuf_get(&text),
	    form->str, form->len, &status);
	strbuf_clear(&text);
	if (rc == EOK)
		rc = read_all(https, &text);
	if (rc != EOK) {
		(void) snprintf(error, size, "%s", https_error(https));
		goto finish;
	}
	if (status != 200) {
		describe_error(status, strbuf_get(&text), 0, &turn);
		(void) snprintf(error, size, "%s%s", nonce == NULL ?
		    "The access to ChatGPT was not renewed. " : "", turn.error);
		rc = turn.temporary ? EAGAIN : EPERM;
		goto finish;
	}

	root = json_parse(strbuf_get(&text));
	rc = EINVAL;
	if (json_str(root, "access_token")[0] == '\0') {
		(void) snprintf(error, size, "The server returned no token");
		goto finish;
	}

	scope = json_str(root, "scope");
	if (nonce != NULL || scope[0] != '\0') {
		if (!has_word(scope, AUTH_SCOPE)) {
			(void) snprintf(error, size, "The account does not "
			    "allow to use its plan in other applications");
			rc = EPERM;
			goto finish;
		}
	}

	claims = token_claims(json_str(root, "id_token"));
	if (nonce != NULL) {
		const char *problem = check_claims(claims, acct->client_id,
		    nonce);

		if (problem != NULL) {
			(void) snprintf(error, size, "The identity returned "
			    "by the server is not valid: %s", problem);
			goto finish;
		}
	}

	set_str(&acct->key, json_str(root, "access_token"));
	if (json_str(root, "refresh_token")[0] != '\0')
		set_str(&acct->refresh, json_str(root, "refresh_token"));
	if (json_str(claims, "email")[0] != '\0')
		set_str(&acct->user, json_str(claims, "email"));
	acct->expires = time(NULL) + json_int(root, "expires_in", 3600);
	rc = EOK;
finish:
	https_close(https);
	free_secret(&text);
	free_secret(form);
	json_free(claims);
	json_free(root);
	return rc;
}

/** Exchange code from the browser for tokens.
 *
 * @param acct Account with client_id set
 * @param code Code
 * @param verifier Secret whose hash was sent to the browser
 * @param redirect Address to which the browser was redirected
 * @param nonce Random value which has to be in the identity
 * @param error Buffer for description of the error
 * @param size Size of the buffer
 * @return EOK on success or an error code
 */
errno_t oauth_exchange(account_t *acct, const char *code,
    const char *verifier, const char *redirect, const char *nonce,
    char *error, size_t size)
{
	strbuf_t form = { 0 };

	form_add(&form, "grant_type", "authorization_code");
	form_add(&form, "client_id", acct->client_id);
	form_add(&form, "code", code);
	form_add(&form, "code_verifier", verifier);
	form_add(&form, "redirect_uri", redirect);
	form_add(&form, "resource", AUTH_RESOURCE);
	return oauth_post(acct, &form, nonce, error, size);
}

/** Get a new access token. */
errno_t oauth_refresh(account_t *acct, char *error, size_t size)
{
	strbuf_t form = { 0 };

	form_add(&form, "grant_type", "refresh_token");
	form_add(&form, "client_id", acct->client_id != NULL ?
	    acct->client_id : "");
	form_add(&form, "refresh_token", acct->refresh);
	form_add(&form, "resource", AUTH_RESOURCE);
	return oauth_post(acct, &form, NULL, error, size);
}

/** @}
 */
