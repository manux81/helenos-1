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

/** @addtogroup ask
 * @{
 */
/**
 * @file Ask an agent from the terminal
 */

#include <async.h>
#include <errno.h>
#include <fibril.h>
#include <io/console.h>
#include <io/keycode.h>
#include <io/style.h>
#include <loc.h>
#include <settings_agents.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <tinput.h>
#include <vfs/vfs.h>

#define NAME "ask"

enum {
	/** Time between questions about news, us */
	wait_time = 100000,
	max_text = 4000
};

static async_sess_t *sess;
/** The terminal or @c NULL if there is none */
static console_ctrl_t *console;
/** The cursor is not at the beginning of a line */
static bool in_line;
/** The last part was a text of the agent */
static bool after_text;

static void print_syntax(void)
{
	printf("Ask an agent and print its answer.\n"
	    "Syntax: %s [-c] [<text>]\n"
	    "  -c  Continue the last conversation\n"
	    "Without a text it is a conversation, an empty line ends it. "
	    "There the text\ncan contain also quotes and other special "
	    "characters.\n"
	    "Ctrl-C stops the agent.\n", NAME);
}

static void set_style(console_style_t style)
{
	if (console == NULL)
		return;
	console_flush(console);
	console_set_style(console, style);
}

/** Print a text without control characters. */
static void print_text(const char *text)
{
	size_t offset = 0;
	char32_t c;

	while ((c = str_decode(text, &offset, STR_NO_LIMIT)) != 0) {
		if ((c < ' ' && c != '\n' && c != '\t') ||
		    (c >= 0x7f && c < 0xa0))
			continue;
		(void) putuchar(c);
		in_line = c != '\n';
	}
}

static void end_line(void)
{
	if (in_line)
		(void) putuchar('\n');
	in_line = false;
}

/** Connect arguments to one text. */
static char *join_args(int argc, char **argv)
{
	char *text = calloc(1, max_text + 1);
	char *cwd;

	if (text == NULL)
		return NULL;
	for (int i = 0; i < argc; i++) {
		if (str_size(text) + str_size(argv[i]) + 1 > max_text) {
			free(text);
			return NULL;
		}
		if (i > 0)
			str_append(text, max_text + 1, " ");
		str_append(text, max_text + 1, argv[i]);
	}

	/* Names of files are usually relative */
	cwd = calloc(1, MAX_PATH_LEN);
	if (cwd != NULL && vfs_cwd_get(cwd, MAX_PATH_LEN) == EOK &&
	    str_cmp(cwd, "/") != 0 &&
	    str_size(text) + str_size(cwd) + 40 < max_text) {
		size_t used = str_size(text);

		(void) snprintf(text + used, max_text + 1 - used,
		    "\n(Current directory: %s)", cwd);
	}
	free(cwd);
	return text;
}

static errno_t connect_agents(void)
{
	service_id_t sid;
	errno_t rc = loc_service_get_id(AGENTS_SERVICE, &sid, 0);

	if (rc != EOK)
		return rc;
	sess = loc_service_connect(sid, INTERFACE_ANY, 0);
	return sess != NULL ? EOK : EIO;
}

static errno_t start_talk(const char *text, bool next)
{
	async_exch_t *exch = async_exchange_begin(sess);
	ipc_call_t answer;
	aid_t req = async_send_1(exch, AGENTS_TALK, next, &answer);
	errno_t rc = async_data_write_start(exch, text, str_size(text));
	errno_t result;

	async_exchange_end(exch);
	async_wait_for(req, &result);
	return rc != EOK ? rc : result;
}

static errno_t get_part(agents_part_t *part)
{
	async_exch_t *exch = async_exchange_begin(sess);
	ipc_call_t answer;
	aid_t req = async_send_0(exch, AGENTS_FOLLOW, &answer);
	errno_t rc = async_data_read_start(exch, part, sizeof(agents_part_t));
	errno_t result;

	async_exchange_end(exch);
	async_wait_for(req, &result);
	return rc != EOK ? rc : result;
}

static void send_answer(agents_answer_t answer)
{
	async_exch_t *exch = async_exchange_begin(sess);

	/* If somebody was faster, the next part says so */
	(void) async_req_1_0(exch, AGENTS_ANSWER, answer);
	async_exchange_end(exch);
}

/** Wait for a key for a while.
 *
 * @param stop Set if the user wants to stop the agent
 * @return Character or zero
 */
static char32_t get_key(bool *stop)
{
	usec_t timeout = wait_time;
	cons_event_t event;
	errno_t rc;

	if (console == NULL) {
		fibril_usleep(wait_time);
		return 0;
	}
	while (true) {
		rc = console_get_event_timeout(console, &event, &timeout);
		if (rc == ETIMEOUT)
			return 0;
		if (rc != EOK) {
			/* There will be no more keys */
			console = NULL;
			return 0;
		}
		if (event.type != CEV_KEY || event.ev.key.type != KEY_PRESS)
			continue;
		if ((event.ev.key.mods & KM_CTRL) != 0 &&
		    (event.ev.key.key == KC_C || event.ev.key.key == KC_Q)) {
			*stop = true;
			return 0;
		}
		if (event.ev.key.c != 0)
			return event.ev.key.c;
	}
}

static void print_question(const char *text)
{
	end_line();
	set_style(STYLE_EMPHASIS);
	print_text(text);
	end_line();
	if (console != NULL) {
		print_text("Allow it? [y]es, [n]o, [a]lways in this "
		    "conversation: ");
	} else {
		print_text("Allow it in the window of agents.");
		end_line();
	}
	set_style(STYLE_NORMAL);
	(void) fflush(stdout);
}

/** Answer the question by a key, others are ignored. */
static bool answer_key(char32_t c)
{
	switch (c) {
	case 'y':
	case 'Y':
		print_text("yes\n");
		send_answer(AGENTS_ALLOW);
		return true;
	case 'a':
	case 'A':
		print_text("always\n");
		send_answer(AGENTS_ALLOW_ALL);
		return true;
	case 'n':
	case 'N':
		print_text("no\n");
		send_answer(AGENTS_DENY);
		return true;
	default:
		return false;
	}
}

/** Print the conversation until the agent finishes.
 *
 * @return Exit code of this program
 */
static int follow(void)
{
	static agents_part_t part;
	bool asking = false;
	bool answered = false;
	bool failed = false;
	bool stop = false;
	errno_t rc;
	char32_t c;

	while (true) {
		rc = get_part(&part);
		if (rc != EOK) {
			end_line();
			fprintf(stderr, "%s: connection with agents is lost "
			    "(%s)\n", NAME, str_error(rc));
			return 1;
		}

		switch (part.type) {
		case AGENTS_PART_TEXT:
			if (part.start || !after_text)
				end_line();
			print_text(part.text);
			after_text = true;
			(void) fflush(stdout);
			continue;
		case AGENTS_PART_ACTION:
			/* It was in the question */
			if (answered) {
				answered = false;
				continue;
			}
			/* Fallthrough */
		case AGENTS_PART_NOTE:
			end_line();
			set_style(STYLE_SELECTED);
			print_text(part.text);
			end_line();
			set_style(STYLE_NORMAL);
			after_text = false;
			continue;
		case AGENTS_PART_ERROR:
			end_line();
			set_style(STYLE_EMPHASIS);
			print_text(part.text);
			end_line();
			set_style(STYLE_NORMAL);
			failed = true;
			continue;
		case AGENTS_PART_QUESTION:
			print_question(part.text);
			after_text = false;
			asking = true;
			continue;
		case AGENTS_PART_ANSWERED:
			end_line();
			asking = false;
			continue;
		case AGENTS_PART_END:
			end_line();
			return failed ? 1 : 0;
		default:
			break;
		}

		c = get_key(&stop);
		if (stop) {
			/* The agent stops when the connection is closed */
			end_line();
			printf("Stopped\n");
			return 1;
		}
		if (asking && answer_key(c)) {
			asking = false;
			answered = true;
		}
	}
}

/** Send a text and print the answer.
 *
 * @return Exit code of this program
 */
static int ask(int argc, char **argv, bool next)
{
	char *text = join_args(argc, argv);
	errno_t rc;

	if (text == NULL) {
		fprintf(stderr, "%s: the text is too long\n", NAME);
		return 1;
	}
	rc = start_talk(text, next);
	free(text);
	switch (rc) {
	case EOK:
		after_text = false;
		return follow();
	case ENOENT:
		fprintf(stderr, "%s: connect an AI account first, in Settings, "
		    "Online Accounts\n", NAME);
		return 1;
	case EBUSY:
		fprintf(stderr, "%s: the agent is still working on the last "
		    "conversation\n", NAME);
		return 1;
	default:
		fprintf(stderr, "%s: cannot ask the agent: %s\n", NAME,
		    str_error(rc));
		return 1;
	}
}

/** Ask what the user writes until an empty line. */
static int talk(bool next)
{
	tinput_t *input = tinput_new();
	int result = 0;
	char *line;

	if (input == NULL || tinput_set_prompt(input, "ask> ") != EOK) {
		fprintf(stderr, "%s: a terminal is needed\n", NAME);
		return 1;
	}
	console = tinput_console(input);
	while (result == 0 && console != NULL &&
	    tinput_read(input, &line) == EOK) {
		if (line[0] == '\0') {
			free(line);
			break;
		}
		result = ask(1, &line, next);
		free(line);
		next = true;
	}
	tinput_destroy(input);
	return result;
}

int main(int argc, char *argv[])
{
	bool next = false;
	int first = 1;
	errno_t rc;
	int result;

	if (argc > 1 && str_cmp(argv[1], "-c") == 0) {
		next = true;
		first = 2;
	}
	if (argc > first && str_cmp(argv[first], "--help") == 0) {
		print_syntax();
		return 0;
	}

	rc = connect_agents();
	if (rc != EOK) {
		fprintf(stderr, "%s: agents are not running: %s\n", NAME,
		    str_error(rc));
		return 1;
	}
	if (argc > first) {
		console = console_init(stdin, stdout);
		result = ask(argc - first, argv + first, next);
	} else {
		result = talk(next);
	}
	(void) async_hangup(sess);
	return result;
}

/** @}
 */
