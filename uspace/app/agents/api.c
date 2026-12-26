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
 * OpenAI is used by the Responses API and Claude by the Messages API, both
 * stream their answers as server-sent events. Nothing is stored on servers
 * of OpenAI, the whole conversation is sent each time.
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
#include "json.h"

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

/** Part of an answer of Claude */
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
} block_t;

/** Answer being received */
typedef struct {
	turn_t *turn;
	text_cb_t text_cb;
	void *arg;
	bool claude;
	bool completed;
	bool failed;
	block_t blocks[max_blocks];
	int nblocks;
	char stop_reason[32];
} stream_t;

bool api_is_claude(acct_id_t id)
{
	return id == acct_claude;
}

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
void api_add_user(acct_id_t id, strbuf_t *history, const char *text)
{
	next_item(history);
	if (api_is_claude(id)) {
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
 * @param id Account
 * @param history History
 * @param calls Calls of tools
 * @param results Texts returned by them
 * @param failed Which of them have failed
 * @param n Number of calls
 */
void api_add_results(acct_id_t id, strbuf_t *history, const call_t *calls,
    char *const *results, const bool *failed, int n)
{
	bool claude = api_is_claude(id);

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
	if (*line != '{')
		return;

	event = json_parse(line);
	if (event == NULL)
		return;
	if (s->claude)
		claude_event(s, event);
	else
		openai_event(s, event);
	json_free(event);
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

static errno_t connect_to(const char *host, unsigned port, const char *ca,
    const bool *cancel, https_t **rhttps, char *error, size_t size)
{
	https_params_t params;

	https_params_init(&params);
	params.host = host;
	params.port = port;
	params.ca_file = ca;
	params.cancel = cancel;
	/* Models may think for a long time without sending anything */
	params.timeout = 300;
	return https_connect(&params, rhttps, error, size);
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

/** Get message from an error response. */
static void describe_error(int status, const char *text, turn_t *turn)
{
	json_t *root = json_parse(text);
	json_t *error = json_get(root, "error");
	const char *message = json_str(error, "message");
	char what[64];

	if (message[0] == '\0')
		message = json_str(root, "error_description");
	if (message[0] == '\0')
		message = json_str(root, "error");

	(void) snprintf(what, sizeof(what), status == 401 ?
	    "The account was not accepted" : status == 429 ?
	    "Limit of the account was reached" : "Error %d", status);
	turn_error(turn, what, message);
	turn->temporary = status == 408 || status == 429 || status == 529 ||
	    (status >= 500 && status < 600);
	json_free(root);
}

static void add_auth(acct_id_t id, strbuf_t *headers)
{
	account_t *acct = &accounts[id];

	strbuf_printf(headers, "Host: %s\r\nUser-Agent: HelenOS-agents/0.1\r\n",
	    acct->host);
	if (api_is_claude(id)) {
		strbuf_printf(headers, "x-api-key: %s\r\n"
		    "anthropic-version: 2023-06-01\r\n", acct->key);
	} else {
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
 * @param instructions Instructions for the model
 * @param tools Descriptions of tools, JSON array
 * @param history Items of the conversation
 * @param text_cb Function called with pieces of text
 * @param arg Argument to @a text_cb
 * @param cancel Set to true to stop it
 * @param turn Answer, has to be freed by turn_free()
 * @return EOK on success or an error code
 */
errno_t api_turn(acct_id_t id, const char *instructions, const char *tools,
    const char *history, text_cb_t text_cb, void *arg, const bool *cancel,
    turn_t *turn)
{
	account_t *acct = &accounts[id];
	bool claude = api_is_claude(id);
	strbuf_t headers = { 0 };
	strbuf_t body = { 0 };
	strbuf_t line = { 0 };
	https_t *https = NULL;
	stream_t *s = NULL;
	char buf[2048];
	int status;
	size_t n;
	errno_t rc;

	memset(turn, 0, sizeof(*turn));
	if (acct->key == NULL || acct->model == NULL) {
		turn_error(turn, "The account is not connected", "");
		return EINVAL;
	}

	rc = account_refresh(id, turn->error, sizeof(turn->error));
	if (rc != EOK)
		return rc;

	strbuf_add(&body, "{\"model\":");
	strbuf_json(&body, acct->model);
	if (claude) {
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

	add_auth(id, &headers);
	strbuf_add(&headers, "Content-Type: application/json\r\n"
	    "Accept: text/event-stream\r\n");
	s = calloc(1, sizeof(stream_t));
	if (s == NULL || body.failed || headers.failed) {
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
		rc = https_request(https, "POST", claude ? "/v1/messages" :
		    "/v1/responses", headers.str, body.str, body.len, &status);
	}
	if (rc != EOK && !*cancel) {
		https_close(https);
		https = NULL;
		rc = connect_to(acct->host, acct->port, acct->ca_file, cancel,
		    &https, turn->error, sizeof(turn->error));
		if (rc != EOK) {
			turn->temporary = rc == ETIMEOUT || rc == ECONNRESET;
			goto finish;
		}
		rc = https_request(https, "POST", claude ? "/v1/messages" :
		    "/v1/responses", headers.str, body.str, body.len, &status);
	}
	if (rc != EOK) {
		turn_error(turn, https_error(https), "");
		turn->temporary = rc != EINTR;
		goto finish;
	}

	if (status != 200) {
		(void) read_all(https, &line);
		describe_error(status, strbuf_get(&line), turn);
		rc = EIO;
		goto finish;
	}

	s->turn = turn;
	s->text_cb = text_cb;
	s->arg = arg;
	s->claude = claude;

	while (!s->completed && !s->failed) {
		rc = https_read(https, buf, sizeof(buf), &n);
		if (rc != EOK) {
			turn_error(turn, https_error(https), "");
			turn->temporary = rc != EINTR;
			goto finish;
		}
		if (n == 0)
			break;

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
	strbuf_free(&body);
	strbuf_free(&line);
	if (s != NULL) {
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

static char **models[acct_count];
static char models_message[160];
static bool models_busy[acct_count];

static void models_free(char **list)
{
	for (int i = 0; list != NULL && list[i] != NULL; i++)
		free(list[i]);
	free(list);
}

char **models_get(acct_id_t id)
{
	return models[id];
}

const char *models_error(void)
{
	return models_message;
}

void model_select(acct_id_t id, const char *name)
{
	set_str(&accounts[id].model, name);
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
	if (id == acct_openai) {
		for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
			if (str_str(name, others[i]) != NULL)
				return false;
		}
	}
	return true;
}

/** Choose a model if none was selected.
 *
 * The first one is the newest. Claude is paid by use, so prefer the one in
 * the middle, user can choose another.
 */
static void choose_model(acct_id_t id)
{
	const char *best = models[id][0];

	if (accounts[id].model != NULL || best == NULL)
		return;
	for (int i = 0; id == acct_claude && models[id][i] != NULL; i++) {
		if (str_str(models[id][i], "sonnet") != NULL) {
			best = models[id][i];
			break;
		}
	}
	model_select(id, best);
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
	char **result = NULL;
	int count = 0;
	int status;
	errno_t rc;

	rc = account_refresh(id, turn.error, sizeof(turn.error));
	if (rc != EOK)
		goto finish;

	add_auth(id, &headers);
	rc = connect_to(acct->host, acct->port, acct->ca_file, NULL, &https,
	    turn.error, sizeof(turn.error));
	if (rc != EOK)
		goto finish;
	rc = https_request(https, "GET", api_is_claude(id) ?
	    "/v1/models?limit=100" : "/v1/models", headers.str, NULL, 0,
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
		describe_error(status, strbuf_get(&text), &turn);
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
	result = calloc(count + 1, sizeof(char *));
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
		int pos;

		if (name[0] == '\0')
			name = json_str(item, "id");
		if (!model_usable(id, item, name))
			continue;

		/* From the newest one, if the service does not sort them */
		for (pos = count; pos > 0 && created[pos - 1] < when; pos--) {
			created[pos] = created[pos - 1];
			result[pos] = result[pos - 1];
		}
		created[pos] = when;
		result[pos] = text_dup(name);
		count++;
	}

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
		str_cpy(models_message, sizeof(models_message),
		    turn.error[0] != '\0' ? turn.error : "Out of memory");
	} else {
		models_message[0] = '\0';
	}
	https_close(https);
	free_secret(&headers);
	strbuf_free(&text);
	json_free(root);
	free(created);
	models_free(result);
	return rc;
}

static errno_t models_fibril(void *arg)
{
	acct_id_t id = (acct_id_t) (uintptr_t) arg;

	(void) models_load(id);
	models_busy[id] = false;
	agent_changes++;
	return EOK;
}

void models_request(acct_id_t id)
{
	fid_t fid;

	if (models_busy[id] || accounts[id].key == NULL)
		return;
	models_message[0] = '\0';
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

	rc = connect_to(host, test ? acct->port : 443, acct->ca_file, NULL,
	    &https, error, size);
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
		describe_error(status, strbuf_get(&text), &turn);
		(void) snprintf(error, size, "%s", turn.error);
		rc = EIO;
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
		if (str_cmp(json_str(claims, "nonce"), nonce) != 0 ||
		    str_cmp(json_str(claims, "aud"), acct->client_id) != 0 ||
		    str_cmp(json_str(claims, "iss"), AUTH_ISSUER) != 0) {
			(void) snprintf(error, size, "The identity returned "
			    "by the server is not valid");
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
