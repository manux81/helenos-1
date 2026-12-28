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
 * @file Connecting of accounts using a browser
 *
 * HelenOS has no browser, but keys and passwords should not be typed to
 * a terminal either. The application therefore serves a small page while the
 * user connects an account. The address contains a random code, so other
 * pages opened in the browser cannot use it.
 *
 * The page is not encrypted. It is meant for a browser on the computer where
 * the virtual machine runs, which forwards the port from its loopback.
 */

#include <errno.h>
#include <fibril.h>
#include <https/https.h>
#include <inet/endpoint.h>
#include <inet/tcp.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <time.h>
#include "accounts.h"
#include "api.h"

#define AUTHORIZE "https://auth.openai.com/api/accounts/authorize"
#define SCOPES "openid profile email offline_access resource.invoke " \
    "chatgpt.tokens.use.direct"
#define RESOURCE "https://api.openai.com/v1"

enum {
	/** Registered for signing in, cannot be changed */
	login_port = 1455,
	max_request = 32 * 1024,
	/** Seconds after which the page is closed */
	login_time = 15 * 60
};

login_t login;

static tcp_t *tcp;
static tcp_listener_t *listener;
static char code[12];
static char state[48];
static char nonce[48];
static char verifier[64];
static unsigned session;

static void new_conn(tcp_listener_t *, tcp_conn_t *);

static tcp_listen_cb_t listen_cb = {
	.new_conn = new_conn
};

static tcp_cb_t conn_cb;

static const char page_head[] =
    "<!doctype html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width\">"
    "<title>HelenOS</title><style>"
    "body{background:#0f1926;color:#dfe6f0;font:16px system-ui,sans-serif;"
    "max-width:30rem;margin:4rem auto;padding:0 1rem;line-height:1.5}"
    "h1{color:#f0b95a;font-size:1.4rem}h2{font-size:1rem;margin-top:2rem}"
    "a.b,button{background:#22334a;color:#dfe6f0;border:1px solid #f0b95a;"
    "border-radius:6px;padding:.6rem 1rem;font:inherit;display:inline-block;"
    "text-decoration:none;cursor:pointer}"
    "input{box-sizing:border-box;width:100%;background:#0b131e;color:#dfe6f0;"
    "border:1px solid #3d4f69;border-radius:6px;padding:.6rem;font:inherit;"
    "margin:.3rem 0 .8rem}p{color:#93a1b5}</style></head><body>"
    "<h1>HelenOS</h1>";

static void set_message(bool failed, const char *text)
{
	str_cpy(login.message, sizeof(login.message), text);
	login.failed = failed;
	agent_changes++;
}

/** Compare strings in time which does not depend on their contents. */
static bool same_secret(const char *a, const char *b)
{
	size_t len = str_size(b);
	unsigned diff = 0;

	if (len == 0 || str_size(a) != len)
		return false;
	for (size_t i = 0; i < len; i++)
		diff |= a[i] ^ b[i];
	return diff == 0;
}

static bool random_string(char *str, size_t size, size_t bytes)
{
	uint8_t data[40];

	return bytes <= sizeof(data) && https_random(data, bytes) == EOK &&
	    https_base64url(data, bytes, str, size) > 0;
}

static void respond(tcp_conn_t *conn, const char *status, const char *headers,
    const char *body)
{
	strbuf_t sb = { 0 };
	size_t pos = 0;

	strbuf_printf(&sb, "HTTP/1.1 %s\r\nContent-Type: text/html; "
	    "charset=utf-8\r\nContent-Length: %zu\r\nCache-Control: no-store"
	    "\r\nReferrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\n"
	    "Connection: close\r\n%s\r\n", status, str_size(body), headers);
	strbuf_add(&sb, body);
	while (!sb.failed && pos < sb.len) {
		size_t n = sb.len - pos < 4096 ? sb.len - pos : 4096;

		if (tcp_conn_send(conn, sb.str + pos, n) != EOK)
			break;
		pos += n;
	}
	(void) tcp_conn_send_fin(conn);
	strbuf_free(&sb);
}

/** Append a text which may contain special characters of HTML. */
static void add_html(strbuf_t *sb, const char *text)
{
	for (; *text != '\0'; text++) {
		if (*text == '<')
			strbuf_add(sb, "&lt;");
		else if (*text == '&')
			strbuf_add(sb, "&amp;");
		else
			strbuf_add_bytes(sb, text, 1);
	}
}

static void respond_text(tcp_conn_t *conn, const char *status,
    const char *title, const char *text)
{
	strbuf_t sb = { 0 };

	strbuf_printf(&sb, "%s<h2>%s</h2><p>", page_head, title);
	add_html(&sb, text);
	strbuf_add(&sb, "</p></body></html>");
	respond(conn, status, "", strbuf_get(&sb));
	strbuf_free(&sb);
}

/** Get value from a query or a form.
 *
 * @return New string or @c NULL if it is not there
 */
static char *form_get(const char *form, const char *name)
{
	size_t len = str_size(name);
	strbuf_t sb = { 0 };

	while (*form != '\0') {
		if (str_lcmp(form, name, len) == 0 && form[len] == '=')
			break;
		while (*form != '\0' && *form != '&')
			form++;
		if (*form == '&')
			form++;
	}
	if (*form == '\0')
		return NULL;

	strbuf_add(&sb, "");
	for (form += len + 1; *form != '\0' && *form != '&'; form++) {
		char c = *form;

		if (c == '+') {
			c = ' ';
		} else if (c == '%') {
			int value = 0;

			for (int i = 1; i <= 2; i++) {
				char d = form[i];

				if (d >= '0' && d <= '9')
					d -= '0';
				else if (d >= 'a' && d <= 'f')
					d -= 'a' - 10;
				else if (d >= 'A' && d <= 'F')
					d -= 'A' - 10;
				else
					goto error;
				value = value * 16 + d;
			}
			form += 2;
			c = (char) value;
		}
		/* None of our values can contain these */
		if (c >= 0 && (c < 0x20 || c == 0x7f))
			goto error;
		strbuf_add_bytes(&sb, &c, 1);
	}
	return sb.str;
error:
	strbuf_free(&sb);
	return NULL;
}

/** Page with accounts. */
static void show_page(tcp_conn_t *conn)
{
	const char *server = accounts[acct_other].host;
	strbuf_t sb = { 0 };

	strbuf_add(&sb, page_head);
	strbuf_printf(&sb, "<h2>ChatGPT</h2><p>Uses your subscription. You "
	    "sign in on the page of OpenAI, HelenOS will not see your "
	    "password.</p><a class=\"b\" href=\"/%s/chatgpt\">Continue with "
	    "ChatGPT</a>"
	    "<form method=\"post\" action=\"/%s/keys\" autocomplete=\"off\">"
	    "<h2>API keys</h2><p>Fill in only those you have. Keys "
	    "are kept only in HelenOS.</p>"
	    "<label>Claude API key<input type=\"password\" name=\"claude\" "
	    "placeholder=\"sk-ant-...\"></label>"
	    "<label>OpenAI API key<input type=\"password\" name=\"openai\" "
	    "placeholder=\"sk-...\"></label>"
	    "<label>OpenCode Zen key<input type=\"password\" "
	    "name=\"opencode\"></label>"
	    "<label>OpenCode Go key<input type=\"password\" "
	    "name=\"opencode-go\"></label>"
	    "<label>OpenRouter key<input type=\"password\" "
	    "name=\"openrouter\" placeholder=\"sk-or-...\"></label>"
	    "<label>OrcaRouter key<input type=\"password\" "
	    "name=\"orcarouter\" placeholder=\"sk-orca-...\"></label>",
	    code, code);
	/* The key of a server is useless without its address */
	if (server != NULL) {
		strbuf_add(&sb, "<label>Key of the server ");
		add_html(&sb, server);
		strbuf_add(&sb, "<input type=\"password\" "
		    "name=\"other\"></label>");
	}
	strbuf_add(&sb, "<button>Save keys</button></form></body></html>");
	respond(conn, "200 OK", "", strbuf_get(&sb));
	strbuf_free(&sb);
}

static void query_add(strbuf_t *sb, const char *name, const char *value)
{
	strbuf_printf(sb, "&%s=", name);
	url_encode(sb, value);
}

static void redirect_uri(char *str, size_t size)
{
	(void) snprintf(str, size, "http://127.0.0.1:%d/auth/callback",
	    login_port);
}

/** Send the browser to the page where the user signs in. */
static void start_chatgpt(tcp_conn_t *conn)
{
	account_t *acct = &accounts[acct_chatgpt];
	uint8_t hash[https_sha256_size];
	char challenge[64];
	char uri[64];
	strbuf_t sb = { 0 };

	/* New values for each attempt */
	if (!random_string(state, sizeof(state), 24) ||
	    !random_string(nonce, sizeof(nonce), 24) ||
	    !random_string(verifier, sizeof(verifier), 32) ||
	    https_sha256(verifier, str_size(verifier), hash) != EOK ||
	    https_base64url(hash, sizeof(hash), challenge,
	    sizeof(challenge)) == 0) {
		respond_text(conn, "500 Error", "Cannot sign in",
		    "The computer has no generator of random numbers.");
		return;
	}

	redirect_uri(uri, sizeof(uri));
	strbuf_add(&sb, "Location: " AUTHORIZE "?response_type=code");
	if (acct->client_id != NULL) {
		query_add(&sb, "client_id", acct->client_id);
	} else {
		query_add(&sb, "client_id", "dynamic_agent_client");
		query_add(&sb, "agent_name_hint", "HelenOS");
	}
	query_add(&sb, "ext_agent_host_id", accounts_host_id());
	query_add(&sb, "redirect_uri", uri);
	query_add(&sb, "scope", SCOPES);
	query_add(&sb, "resource", RESOURCE);
	query_add(&sb, "state", state);
	query_add(&sb, "nonce", nonce);
	query_add(&sb, "code_challenge_method", "S256");
	query_add(&sb, "code_challenge", challenge);
	strbuf_add(&sb, "\r\n");
	respond(conn, "302 Found", strbuf_get(&sb), "");
	strbuf_free(&sb);
	set_message(false, "Continue in the browser");
}

/** The browser came back from the page where the user signs in. */
static void finish_chatgpt(tcp_conn_t *conn, const char *query)
{
	account_t *acct = &accounts[acct_chatgpt];
	char *got_state = form_get(query, "state");
	char *got_code = form_get(query, "code");
	char *client_id = form_get(query, "client_id");
	char *problem = form_get(query, "error_description");
	char error[1024];
	char uri[64];
	errno_t rc;

	if (problem == NULL)
		problem = form_get(query, "error");

	if (got_state == NULL || !same_secret(got_state, state)) {
		respond_text(conn, "403 Forbidden", "Cannot sign in",
		    "This attempt is not valid, start again.");
		goto finish;
	}
	/* It can be used only once */
	state[0] = '\0';

	if (problem != NULL || got_code == NULL) {
		(void) snprintf(error, sizeof(error), "%s", problem != NULL ?
		    problem : "The code is missing");
		rc = EPERM;
	} else if (acct->client_id == NULL && client_id == NULL) {
		(void) snprintf(error, sizeof(error), "Identifier of the "
		    "application is missing");
		rc = EINVAL;
	} else if (acct->client_id != NULL && client_id != NULL &&
	    str_cmp(acct->client_id, client_id) != 0) {
		(void) snprintf(error, sizeof(error), "Identifier of the "
		    "application has changed");
		rc = EINVAL;
	} else {
		if (acct->client_id == NULL)
			set_str(&acct->client_id, client_id);
		set_message(false, "Finishing");
		redirect_uri(uri, sizeof(uri));
		rc = oauth_exchange(acct, got_code, verifier, uri, nonce,
		    error, sizeof(error));
	}
	memset(verifier, 0, sizeof(verifier));

	if (rc != EOK) {
		/* Let the next attempt register the application again */
		if (acct->key == NULL)
			set_str(&acct->client_id, NULL);
		set_message(true, error);
		respond_text(conn, "200 OK", "Cannot sign in", error);
		goto finish;
	}

	account_current = acct_chatgpt;
	(void) accounts_save();
	models_request(acct_chatgpt);
	set_message(false, "ChatGPT is connected");
	respond_text(conn, "200 OK", "ChatGPT is connected",
	    "You can close this page and return to HelenOS.");
	login.active = false;
finish:
	free(got_state);
	free(got_code);
	free(client_id);
	free(problem);
}

/** Save keys from the form. */
static void save_keys(tcp_conn_t *conn, const char *form)
{
	static const struct {
		const char *name;
		acct_id_t id;
	} fields[] = {
		{ "claude", acct_claude },
		{ "openai", acct_openai },
		{ "opencode", acct_zen },
		{ "opencode-go", acct_go },
		{ "openrouter", acct_openrouter },
		{ "orcarouter", acct_orcarouter },
		{ "other", acct_other }
	};
	bool any = false;

	for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		char *key = form_get(form, fields[i].name);
		char *p = key;
		char *end;

		if (key == NULL)
			continue;
		while (*p == ' ')
			p++;
		end = p + str_size(p);
		while (end > p && end[-1] == ' ')
			*--end = '\0';
		if (*p != '\0' && accounts[fields[i].id].host != NULL) {
			account_set_key(fields[i].id, p);
			any = true;
		}
		memset(key, 0, str_size(key));
		free(key);
	}

	if (!any) {
		show_page(conn);
		return;
	}
	set_message(false, "The key was saved");
	respond_text(conn, "200 OK", "The key was saved",
	    "You can close this page and return to HelenOS, which will check "
	    "it.");
	login.active = false;
}

/** Receive a request.
 *
 * @param conn Connection
 * @param sb Whole request
 * @param rbody Place to store pointer to the body
 * @return @c true on success
 */
static bool receive(tcp_conn_t *conn, strbuf_t *sb, const char **rbody)
{
	time_t start = time(NULL);
	size_t length = 0;
	size_t head = 0;
	char buf[1024];
	size_t n;
	errno_t rc;

	while (time(NULL) - start < 10 && sb->len < max_request) {
		rc = tcp_conn_recv(conn, buf, sizeof(buf), &n);
		if (rc == EAGAIN) {
			fibril_usleep(10000);
			continue;
		}
		if (rc != EOK || n == 0)
			return false;
		strbuf_add_bytes(sb, buf, n);
		memset(buf, 0, sizeof(buf));

		if (head == 0) {
			const char *end = str_str(strbuf_get(sb), "\r\n\r\n");
			const char *line = strbuf_get(sb);

			if (end == NULL)
				continue;
			head = end - sb->str + 4;
			while (line != NULL && line < end) {
				if (str_lcasecmp(line, "Content-Length:",
				    15) == 0)
					length = strtoul(line + 15, NULL, 10);
				line = str_str(line, "\r\n");
				if (line != NULL)
					line += 2;
			}
			if (length > max_request)
				return false;
		}
		if (sb->len >= head + length) {
			*rbody = sb->str + head;
			return true;
		}
	}
	return false;
}

static void new_conn(tcp_listener_t *lst, tcp_conn_t *conn)
{
	strbuf_t sb = { 0 };
	const char *body = "";
	char *target;
	char *end;
	char *query;
	bool post;

	(void) lst;

	if (!receive(conn, &sb, &body) || !login.active) {
		(void) tcp_conn_reset(conn);
		goto finish;
	}

	post = str_lcmp(sb.str, "POST ", 5) == 0;
	if (!post && str_lcmp(sb.str, "GET ", 4) != 0) {
		respond_text(conn, "405 Not allowed", "Error", "");
		goto finish;
	}
	target = sb.str + (post ? 5 : 4);
	end = str_chr(target, ' ');
	if (end == NULL) {
		(void) tcp_conn_reset(conn);
		goto finish;
	}
	*end = '\0';
	query = str_chr(target, '?');
	if (query != NULL)
		*query++ = '\0';

	if (!post && str_cmp(target, "/auth/callback") == 0) {
		finish_chatgpt(conn, query != NULL ? query : "");
		goto finish;
	}

	/* Everything else needs the code */
	if (target[0] == '/') {
		char *rest = str_chr(target + 1, '/');

		if (rest != NULL)
			*rest++ = '\0';
		if (same_secret(target + 1, code)) {
			if (rest == NULL || *rest == '\0')
				show_page(conn);
			else if (!post && str_cmp(rest, "chatgpt") == 0)
				start_chatgpt(conn);
			else if (post && str_cmp(rest, "keys") == 0)
				save_keys(conn, body);
			else
				respond_text(conn, "404 Not found",
				    "Error", "There is no such page.");
			goto finish;
		}
	}

	/* The code is short, do not let anybody to try all of them */
	fibril_usleep(1000000);
	respond_text(conn, "403 Forbidden", "The address is not complete",
	    "Copy the whole address shown in the window Agents.");
finish:
	if (sb.str != NULL)
		memset(sb.str, 0, sb.size);
	strbuf_free(&sb);
}

/** Close the page when it is not used for a long time. */
static errno_t login_timer(void *arg)
{
	unsigned mine = (unsigned) (uintptr_t) arg;

	for (int i = 0; i < login_time; i++) {
		fibril_usleep(1000000);
		if (session != mine)
			return EOK;
	}
	login_stop();
	return EOK;
}

/** Start to serve the page.
 *
 * @return @c true on success, otherwise a message is in @c login
 */
bool login_start(void)
{
	static const char letters[] = "abcdefghjkmnpqrstuvwxyz23456789";
	uint8_t data[8];
	inet_ep_t ep;
	errno_t rc;
	fid_t fid;

	if (https_random(data, sizeof(data)) != EOK) {
		set_message(true, "The processor has no generator of random "
		    "numbers (RDRAND), which is needed to connect safely");
		return false;
	}
	/* 31 letters, the bias is negligible for this use */
	for (size_t i = 0; i < sizeof(data); i++)
		code[i] = letters[data[i] % (sizeof(letters) - 1)];
	code[sizeof(data)] = '\0';
	state[0] = '\0';

	if (listener == NULL) {
		rc = tcp_create(&tcp);
		if (rc == EOK) {
			inet_ep_init(&ep);
			ep.port = login_port;
			rc = tcp_listener_create(tcp, &ep, &listen_cb, NULL,
			    &conn_cb, NULL, &listener);
		}
		if (rc != EOK) {
			if (tcp != NULL)
				tcp_destroy(tcp);
			tcp = NULL;
			listener = NULL;
			set_message(true, "The network is not ready");
			return false;
		}
	}

	(void) snprintf(login.url, sizeof(login.url), "http://127.0.0.1:%d/%s",
	    login_port, code);
	login.active = true;
	set_message(false, "");

	session++;
	fid = fibril_create(login_timer, (void *) (uintptr_t) session);
	if (fid != 0)
		fibril_add_ready(fid);
	return true;
}

/** Stop to serve the page. */
void login_stop(void)
{
	session++;
	login.active = false;
	state[0] = '\0';
	code[0] = '\0';
	agent_changes++;
}

/** @}
 */
