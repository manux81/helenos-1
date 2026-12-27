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

/** @addtogroup lua
 * @{
 */
/**
 * @file Documents and the Preview application for programs in Lua
 */

#include <errno.h>
#include <macros.h>
#include <pdf/pdf.h>
#include <preview/control.h>
#include <preview/document.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <lauxlib.h>
#include "core.h"

#define DOCUMENT "helenos.preview.document"

enum {
	max_paths = 64,
	max_size = 4096,
	/** Characters around the found text */
	around = 40
};

typedef struct {
	/** Document or @c NULL if it was closed */
	preview_doc_t *doc;
} document_t;

static int push_error(lua_State *L, errno_t rc)
{
	luaL_pushfail(L);
	switch (rc) {
	case ENOENT:
		lua_pushstring(L, "it was not found");
		break;
	case EPERM:
		lua_pushstring(L, "the document needs a password");
		break;
	case ENOTSUP:
		lua_pushstring(L, "this format is not supported");
		break;
	case EINVAL:
		lua_pushstring(L, "the file is damaged or nothing is open");
		break;
	default:
		lua_pushstring(L, str_error(rc));
	}
	return 2;
}

static int push_result(lua_State *L, errno_t rc)
{
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushboolean(L, true);
	return 1;
}

/** Get number of a page from an argument, pages in Lua are from one. */
static size_t get_page(lua_State *L, int arg)
{
	lua_Integer page = luaL_checkinteger(L, arg);

	luaL_argcheck(L, page > 0, arg, "pages are numbered from 1");
	return page - 1;
}

/*
 * Application
 */

/** open(path or table of paths, page): show files */
static int module_open(lua_State *L)
{
	const char *paths[max_paths];
	size_t count = 0;
	size_t page = lua_isnoneornil(L, 2) ? SIZE_MAX : get_page(L, 2);
	preview_t *preview;
	errno_t rc;

	if (lua_istable(L, 1)) {
		lua_Integer n = luaL_len(L, 1);

		luaL_argcheck(L, n > 0 && n <= max_paths, 1,
		    "wrong number of files");
		luaL_checkstack(L, n, NULL);
		for (lua_Integer i = 1; i <= n; i++) {
			lua_geti(L, 1, i);
			/* It stays on the stack while it is used */
			paths[count++] = luaL_checkstring(L, -1);
		}
	} else {
		paths[count++] = luaL_checkstring(L, 1);
	}
	rc = preview_connect(true, &preview);
	if (rc == EOK) {
		rc = preview_open_files(preview, paths, count, page);
		preview_disconnect(preview);
	}
	return push_result(L, rc);
}

/** go(page): show a page of the current document */
static int module_go(lua_State *L)
{
	size_t page = get_page(L, 1);
	preview_t *preview;
	errno_t rc = preview_connect(false, &preview);

	if (rc == EOK) {
		rc = preview_go(preview, page);
		preview_disconnect(preview);
	}
	return push_result(L, rc);
}

/** find(text, next): show an occurrence, returns its page */
static int module_find(lua_State *L)
{
	const char *text = luaL_checkstring(L, 1);
	preview_t *preview;
	size_t page = 0;
	errno_t rc = preview_connect(false, &preview);

	if (rc == EOK) {
		rc = preview_find(preview, text, lua_toboolean(L, 2), &page);
		preview_disconnect(preview);
	}
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushinteger(L, page + 1);
	return 1;
}

/** print(): show the dialog for printing of the current document */
static int module_print(lua_State *L)
{
	preview_t *preview;
	errno_t rc = preview_connect(false, &preview);

	if (rc == EOK) {
		rc = preview_print(preview);
		preview_disconnect(preview);
	}
	return push_result(L, rc);
}

/** documents(): table of open documents, empty if it is not running */
static int module_documents(lua_State *L)
{
	preview_t *preview;
	char *text = NULL;
	char *next, *line;
	lua_Integer n = 0;
	errno_t rc = preview_connect(false, &preview);

	lua_newtable(L);
	if (rc == ENOENT)
		return 1;
	if (rc == EOK) {
		rc = preview_state(preview, &text);
		preview_disconnect(preview);
	}
	if (rc != EOK)
		return push_error(L, rc);
	for (line = str_tok(text, "\n", &next); line != NULL;
	    line = str_tok(next, "\n", &next)) {
		char *field = str_chr(line, '\t');
		char *rest;

		if (field == NULL)
			continue;
		lua_newtable(L);
		lua_pushboolean(L, line[0] == '*');
		lua_setfield(L, -2, "current");
		field = str_tok(field + 1, "\t", &rest);
		lua_pushstring(L, field);
		lua_setfield(L, -2, "path");
		field = str_tok(rest, "\t", &rest);
		lua_pushinteger(L, field != NULL ? strtol(field, NULL, 10) :
		    0);
		lua_setfield(L, -2, "page");
		field = str_tok(rest, "\t", &rest);
		lua_pushinteger(L, field != NULL ? strtol(field, NULL, 10) :
		    0);
		lua_setfield(L, -2, "pages");
		lua_pushstring(L, rest);
		lua_setfield(L, -2, "kind");
		lua_rawseti(L, -2, ++n);
	}
	free(text);
	return 1;
}

/*
 * Documents without a window
 */

static preview_doc_t *get_doc(lua_State *L)
{
	document_t *document = luaL_checkudata(L, 1, DOCUMENT);

	if (document->doc == NULL)
		luaL_error(L, "the document is closed");
	return document->doc;
}

/** Get existing page of the document from the second argument. */
static size_t get_doc_page(lua_State *L, preview_doc_t *doc)
{
	size_t page = get_page(L, 2);

	luaL_argcheck(L, page < preview_doc_page_count(doc), 2,
	    "there is no such page");
	return page;
}

/** read(path, password): returns a document or nil and a message */
static int module_read(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	const char *password = luaL_optstring(L, 2, NULL);
	document_t *document = lua_newuserdatauv(L, sizeof(document_t), 0);
	errno_t rc;

	document->doc = NULL;
	luaL_setmetatable(L, DOCUMENT);
	rc = preview_doc_open(path, password, &document->doc);
	return rc == EOK ? 1 : push_error(L, rc);
}

static int document_close(lua_State *L)
{
	document_t *document = luaL_checkudata(L, 1, DOCUMENT);

	preview_doc_close(document->doc);
	document->doc = NULL;
	return 0;
}

/** kind(): "pdf" or "picture" */
static int document_kind(lua_State *L)
{
	lua_pushstring(L, preview_doc_kind(get_doc(L)) == preview_kind_pdf ?
	    "pdf" : "picture");
	return 1;
}

static int document_pages(lua_State *L)
{
	lua_pushinteger(L, preview_doc_page_count(get_doc(L)));
	return 1;
}

/** size(page): width and height in points or pixels */
static int document_size(lua_State *L)
{
	preview_doc_t *doc = get_doc(L);
	const preview_page_t *page = preview_doc_page(doc, get_doc_page(L,
	    doc));

	lua_pushnumber(L, page->width);
	lua_pushnumber(L, page->height);
	return 2;
}

/** text(page): text of a page or nil and a message */
static int document_text(lua_State *L)
{
	preview_doc_t *doc = get_doc(L);
	size_t page = get_doc_page(L, doc);
	pdf_text_t text;
	char *str;
	errno_t rc = preview_doc_text(doc, page, &text);

	if (rc != EOK)
		return push_error(L, rc);
	str = pdf_text_str(&text, 0, text.count);
	pdf_text_fini(&text);
	if (str == NULL)
		return push_error(L, ENOMEM);
	lua_pushstring(L, str);
	free(str);
	return 1;
}

/** find(text): table of { page, count, text around the first one } */
static int document_find(lua_State *L)
{
	preview_doc_t *doc = get_doc(L);
	const char *find = luaL_checkstring(L, 2);
	lua_Integer n = 0;

	lua_newtable(L);
	for (size_t i = 0; i < preview_doc_page_count(doc); i++) {
		size_t pos = 0, start, end, first = 0, last = 0;
		lua_Integer count = 0;
		pdf_text_t text;
		char *str;
		errno_t rc = preview_doc_text(doc, i, &text);

		if (rc != EOK)
			return push_error(L, rc);
		while (pdf_text_find(&text, find, pos, &start, &end)) {
			if (count++ == 0) {
				first = start > around ? start - around : 0;
				last = min(end + around, text.count);
			}
			pos = end > start ? end : start + 1;
		}
		str = count > 0 ? pdf_text_str(&text, first, last) : NULL;
		pdf_text_fini(&text);
		if (count == 0)
			continue;
		lua_newtable(L);
		lua_pushinteger(L, i + 1);
		lua_setfield(L, -2, "page");
		lua_pushinteger(L, count);
		lua_setfield(L, -2, "count");
		lua_pushstring(L, str != NULL ? str : "");
		lua_setfield(L, -2, "text");
		free(str);
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}

/** info(): table of { name, value } */
static int document_info(lua_State *L)
{
	preview_item_t *items;
	size_t count;
	errno_t rc = preview_doc_items(get_doc(L), preview_items_info, 0,
	    &items, &count);

	if (rc != EOK)
		return push_error(L, rc);
	lua_newtable(L);
	for (size_t i = 0; i < count; i++) {
		lua_newtable(L);
		lua_pushstring(L, items[i].title);
		lua_setfield(L, -2, "name");
		lua_pushstring(L, items[i].value);
		lua_setfield(L, -2, "value");
		lua_rawseti(L, -2, i + 1);
	}
	preview_items_free(items, count);
	return 1;
}

/** chapters(): table of { title, level, page } */
static int document_chapters(lua_State *L)
{
	preview_item_t *items;
	size_t count;
	errno_t rc = preview_doc_items(get_doc(L), preview_items_outline, 0,
	    &items, &count);

	if (rc != EOK)
		return push_error(L, rc);
	lua_newtable(L);
	for (size_t i = 0; i < count; i++) {
		lua_newtable(L);
		lua_pushstring(L, items[i].title);
		lua_setfield(L, -2, "title");
		lua_pushinteger(L, items[i].level + 1);
		lua_setfield(L, -2, "level");
		if (items[i].page != SIZE_MAX) {
			lua_pushinteger(L, items[i].page + 1);
			lua_setfield(L, -2, "page");
		}
		lua_rawseti(L, -2, i + 1);
	}
	preview_items_free(items, count);
	return 1;
}

/** render(page, width): picture of a page for canvas:image() */
static int document_render(lua_State *L)
{
	preview_doc_t *doc = get_doc(L);
	size_t page = get_doc_page(L, doc);
	const preview_page_t *size = preview_doc_page(doc, page);
	lua_Integer width = luaL_optinteger(L, 3, 0);
	preview_render_t render = { .page = page };
	core_image_t *image;
	errno_t rc;

	if (width == 0)
		width = size->width + 0.5;
	luaL_argcheck(L, width > 0 && width <= max_size, 3, "wrong width");
	render.scale = width / size->width;
	render.width = width;
	render.height = size->height * render.scale + 0.5;
	render.height = max(render.height, 1);
	luaL_argcheck(L, render.height <= max_size, 3, "wrong width");

	image = lua_newuserdatauv(L, sizeof(core_image_t), 0);
	memset(image, 0, sizeof(*image));
	luaL_setmetatable(L, CORE_IMAGE);
	image->sprite.width = render.width;
	image->sprite.height = render.height;
	image->sprite.alpha = ALPHA_OPAQUE;
	image->sprite.bitmap = malloc((size_t) render.width * render.height *
	    sizeof(uint32_t));
	if (image->sprite.bitmap == NULL)
		return push_error(L, ENOMEM);
	rc = preview_doc_render(doc, &render, image->sprite.bitmap, NULL);
	return rc == EOK ? 1 : push_error(L, rc);
}

/** save(path, { pages = { numbers }, rotate, dpi, quality }): new file */
static int document_save(lua_State *L)
{
	preview_doc_t *doc = get_doc(L);
	const char *path = luaL_checkstring(L, 2);
	size_t total = preview_doc_page_count(doc);
	size_t count = total;
	preview_write_t params = {
		.format = preview_format_by_name(path),
		.dpi = 150,
		.quality = 92
	};
	preview_write_page_t *pages;
	int rotate = 0;
	errno_t rc;

	luaL_argcheck(L, params.format != preview_format_same, 2,
	    "the name has to end by .pdf, .png, .jpg, .bmp or .tif");
	if (!lua_isnoneornil(L, 3)) {
		luaL_checktype(L, 3, LUA_TTABLE);
		lua_getfield(L, 3, "dpi");
		params.dpi = luaL_optinteger(L, -1, params.dpi);
		lua_getfield(L, 3, "quality");
		params.quality = luaL_optinteger(L, -1, params.quality);
		lua_getfield(L, 3, "rotate");
		rotate = luaL_optinteger(L, -1, 0);
		if (rotate != 0 && rotate != 90 && rotate != 180 &&
		    rotate != 270)
			luaL_error(L, "rotate has to be 0, 90, 180 or 270");
		lua_getfield(L, 3, "pages");
		if (!lua_isnil(L, -1)) {
			luaL_checktype(L, -1, LUA_TTABLE);
			count = luaL_len(L, -1);
		}
	} else {
		lua_pushnil(L);
	}
	luaL_argcheck(L, count > 0 && count <= 100000, 3, "no pages");

	/* Lua frees it also after an error */
	pages = lua_newuserdatauv(L, count * sizeof(preview_write_page_t), 0);
	for (size_t i = 0; i < count; i++) {
		lua_Integer page = i + 1;

		if (!lua_isnil(L, -2)) {
			lua_geti(L, -2, i + 1);
			page = luaL_checkinteger(L, -1);
			lua_pop(L, 1);
		}
		if (page < 1 || (size_t) page > total)
			luaL_error(L, "there is no page %I", page);
		pages[i].page = page - 1;
		pages[i].rotate = rotate;
	}
	rc = preview_doc_write(doc, &params, pages, count, path);
	return push_result(L, rc);
}

static const luaL_Reg module_functions[] = {
	{ "open", module_open },
	{ "go", module_go },
	{ "find", module_find },
	{ "print", module_print },
	{ "documents", module_documents },
	{ "read", module_read },
	{ NULL, NULL }
};

static const luaL_Reg document_methods[] = {
	{ "kind", document_kind },
	{ "pages", document_pages },
	{ "size", document_size },
	{ "text", document_text },
	{ "find", document_find },
	{ "info", document_info },
	{ "chapters", document_chapters },
	{ "render", document_render },
	{ "save", document_save },
	{ "close", document_close },
	{ NULL, NULL }
};

/** Open module helenos.preview. */
int preview_module_open(lua_State *L)
{
	/* Pictures are defined there */
	lua_getglobal(L, "require");
	lua_pushstring(L, "helenos.core");
	lua_call(L, 1, 0);

	luaL_newmetatable(L, DOCUMENT);
	luaL_newlib(L, document_methods);
	lua_setfield(L, -2, "__index");
	lua_pushcfunction(L, document_close);
	lua_setfield(L, -2, "__gc");
	lua_pushcfunction(L, document_close);
	lua_setfield(L, -2, "__close");
	lua_pop(L, 1);
	luaL_newlib(L, module_functions);
	return 1;
}

/** @}
 */
