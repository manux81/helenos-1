/*
 * Copyright (c) 2026 Jiri Svoboda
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

/** @file Directory model and navigation for file views. */

#include <clipboard.h>
#include <dirent.h>
#include <io/keycode.h>
#include <macros.h>
#include <mem.h>
#include <qsort.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <ui/fileview.h>
#include <vfs/vfs.h>

/** Resolve against the view, without changing the application's cwd. */
char *ui_file_view_path(const char *dir, const char *name)
{
	char *joined;
	char *path;

	if (dir == NULL || name[0] == '/')
		return vfs_absolutize(name, NULL);
	if (asprintf(&joined, "%s/%s", dir, name) < 0)
		return NULL;
	path = vfs_absolutize(joined, NULL);
	free(joined);
	return path;
}

/** Match a comma-separated list of extensions. */
static bool matches(const char *types, const char *ext)
{
	size_t len = str_size(ext);

	while (types != NULL && *types != '\0') {
		const char *end = str_chr(types, ',');
		size_t size = end ? (size_t) (end - types) : str_size(types);

		if (size == len && str_lcasecmp(types, ext, str_length(ext)) == 0)
			return true;
		types = end ? end + 1 : NULL;
	}
	return false;
}

bool ui_file_view_allowed(ui_file_view_t *v, const char *name)
{
	const char *dot = str_rchr(name, '.');

	return v->extensions == NULL || (dot && matches(v->extensions, dot + 1));
}

static void describe(ui_file_item_t *item)
{
	static const struct {
		const char *extensions, *icon, *kind;
	} types[] = {
		{ "png,jpg,jpeg,bmp,gif,tif,tiff,tga", "image", "Image" },
		{ "pdf", "pdf", "PDF document" },
		{ "mp3,wav,xm,mod", "music", "Sound" },
		{ "txt,md,log,trt", "file", "Text document" },
		{ "lua", "code", "Lua program" },
		{ "c", "c", "C source" },
		{ "h", "h", "C header" },
		{ "py,sh,krk,js,s,ld", "code", "Source code" },
		{ "so,o,ko", "so", "Library" },
		{ "json,conf,sif,xml", "config", "Configuration" },
		{ "tar,tgz,gz,zip,a", "package", "Archive" },
		{ "ttf,sdf", "font", "Font" },
		{ "wav,xm", "sound", "Audio" },
		{ "launcher", "applications-generic", "Launcher" }
	};
	const char *dot = str_rchr(item->name, '.');

	item->icon = item->directory ? "folder" : "file";
	item->kind = item->directory ? "Folder" : "File";
	if (item->directory || !dot)
		return;
	for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
		if (matches(types[i].extensions, dot + 1)) {
			item->icon = types[i].icon;
			item->kind = types[i].kind;
			return;
		}
	}
}

static bool hidden(const char *dir, const char *name)
{
	static const char *const system[] = {
		"AppData", "Preview", "Print", "agents", "lost+found",
		"System Volume Information", NULL
	};

	if (name[0] == '.')
		return true;
	if (!str_test_prefix(dir, "/vol/") || str_chr(dir + 5, '/'))
		return false;
	for (int i = 0; system[i]; i++) {
		if (str_casecmp(system[i], name) == 0)
			return true;
	}
	return false;
}

static int compare(const void *pa, const void *pb)
{
	const ui_file_item_t *a = pa;
	const ui_file_item_t *b = pb;

	if (a->directory != b->directory)
		return b->directory - a->directory;
	return str_casecmp(a->name, b->name);
}

static bool contains(const char *name, const char *query)
{
	size_t len = str_length(query);
	size_t pos = 0;

	do {
		if (str_lcasecmp(name + pos, query, len) == 0)
			return true;
	} while (str_decode(name, &pos, STR_NO_LIMIT) != 0);
	return false;
}

/** Filtering never re-reads the disk or leaves invisible items selected. */
void ui_file_view_filter(ui_file_view_t *v)
{
	v->visible = 0;
	v->hover = ui_fv_none;
	v->scroll = 0;
	v->cursor = -1;
	for (int i = 0; i < v->count; i++) {
		ui_file_item_t *item = &v->files[i];

		item->selected = false;
		if (item->hidden && !v->hidden)
			continue;
		if (v->editing == ui_fv_search && !contains(item->name, v->input))
			continue;
		v->items[v->visible++] = item;
	}
}

/** Replace the snapshot only after the new directory has been read. */
static errno_t read_directory(ui_file_view_t *v, const char *path)
{
	ui_file_item_t *files = NULL;
	ui_file_item_t **items;
	int count = 0, capacity = 0;
	struct dirent *entry;
	DIR *dir = opendir(path);

	if (dir == NULL)
		return errno;
	while ((entry = readdir(dir)) != NULL) {
		const char *name = entry->d_name;
		vfs_stat_t st;
		char *full;

		if (str_cmp(name, ".") == 0 || str_cmp(name, "..") == 0)
			continue;
		full = ui_file_view_path(path, name);
		if (!full)
			goto nomem;
		errno_t rc = vfs_stat_path(full, &st);
		free(full);
		if (rc != EOK || (!st.is_directory &&
		    !ui_file_view_allowed(v, name)))
			continue;
		if (count == capacity) {
			capacity = capacity ? 2 * capacity : 32;
			ui_file_item_t *more = realloc(files, capacity * sizeof(*files));
			if (!more)
				goto nomem;
			files = more;
		}

		ui_file_item_t *item = &files[count++];
		str_cpy(item->name, sizeof(item->name), name);
		item->directory = st.is_directory;
		item->size = st.size;
		item->hidden = hidden(path, name);
		describe(item);
	}
	items = calloc(max(1, count), sizeof(*items));
	if (!items)
		goto nomem;
	closedir(dir);
	if (count > 1)
		qsort(files, count, sizeof(*files), compare);

	free(v->files);
	free(v->items);
	v->files = files;
	v->items = items;
	v->count = count;
	v->editing = ui_fv_none;
	v->error = NULL;
	ui_file_view_filter(v);
	return EOK;
nomem:
	closedir(dir);
	free(files);
	return ENOMEM;
}

errno_t ui_file_view_go(ui_file_view_t *v, const char *name)
{
	char *path = ui_file_view_path(v->dir, name);
	errno_t rc = path == NULL ? ENOMEM : read_directory(v, path);

	if (rc != EOK) {
		free(path);
		v->error = "Cannot open this folder";
		return rc;
	}

	if (v->dir && str_cmp(v->dir, path) == 0) {
		free(path);
		return EOK;
	}
	while (v->last > v->current)
		free(v->history[v->last--]);
	if (v->current == ui_fv_history - 1) {
		free(v->history[0]);
		memmove(v->history, v->history + 1,
		    (ui_fv_history - 1) * sizeof(char *));
		v->current--;
	}
	v->history[++v->current] = path;
	v->last = v->current;
	v->dir = path;
	return EOK;
}

static void place(ui_file_view_t *v, const char *dir, const char *title,
    const char *icon)
{
	vfs_stat_t st;
	char *path;

	if (v->nplaces >= ui_fv_max_places ||
	    vfs_stat_path(dir, &st) != EOK || !st.is_directory)
		return;
	path = str_dup(dir);
	if (path == NULL)
		return;
	v->places[v->nplaces++] = (ui_file_place_t) {
		.path = path, .title = title ? title : str_rchr(path, '/') + 1,
		.icon = icon
	};
}

/** Show only real places, including personal folders on mounted volumes. */
static void places(ui_file_view_t *v)
{
	DIR *volumes;
	struct dirent *entry;
	int personal;

	place(v, "/", "Home", "home");
	personal = v->nplaces;
	volumes = opendir("/vol");
	if (volumes != NULL) {
		while ((entry = readdir(volumes)) != NULL && v->nplaces == personal) {
			char path[300];

			snprintf(path, sizeof(path), "/vol/%s/Documents", entry->d_name);
			place(v, path, "Documents", "file");
			snprintf(path, sizeof(path), "/vol/%s/My Pictures", entry->d_name);
			place(v, path, "Pictures", "image");
			snprintf(path, sizeof(path), "/vol/%s/Downloads", entry->d_name);
			place(v, path, "Downloads", "download");
		}
		rewinddir(volumes);
	}
	place(v, "/app", "Applications", "applications-generic");
	place(v, "/usr/share", "Shared", "folder");
	place(v, "/tmp", "Temporary", "clock");
	v->storage = v->nplaces;
	place(v, "/vol", "Volumes", "drive-harddisk");
	if (volumes != NULL) {
		while (v->nplaces < ui_fv_max_places && (entry = readdir(volumes)) != NULL) {
			char path[300];

			snprintf(path, sizeof(path), "/vol/%s", entry->d_name);
			place(v, path, NULL, "drive-harddisk");
		}
		closedir(volumes);
	}
}

errno_t ui_file_view_init(ui_file_view_t *v, const char *dir,
    const char *extensions)
{
	*v = (ui_file_view_t) { .current = -1, .last = -1 };
	if (extensions && !(v->extensions = str_dup(extensions)))
		return ENOMEM;
	errno_t rc = ui_file_view_go(v, dir ? dir : ".");
	if (rc != EOK) {
		ui_file_view_fini(v);
		return rc;
	}
	places(v);
	return EOK;
}

void ui_file_view_fini(ui_file_view_t *v)
{
	for (int i = 0; i <= v->last; ++i)
		free(v->history[i]);
	for (int i = 0; i < v->nplaces; ++i)
		free(v->places[i].path);
	free(v->files);
	free(v->items);
	free(v->extensions);
	*v = (ui_file_view_t) { .last = -1 };
}

void ui_file_view_action(ui_file_view_t *v, int action)
{
	v->error = NULL;
	if (action == ui_fv_forward || action == ui_fv_back) {
		int next = v->current + (action == ui_fv_back ? -1 : 1);

		if (next < 0 || next > v->last)
			return;
		if (read_directory(v, v->history[next]) == EOK) {
			v->current = next;
			v->dir = v->history[next];
		} else {
			v->error = "Cannot open this folder";
		}
	} else if (action == ui_fv_up) {
		if (str_cmp(v->dir, "/") != 0)
			(void) ui_file_view_go(v, "..");
	} else if (action >= ui_fv_place && action < ui_fv_place + v->nplaces) {
		(void) ui_file_view_go(v, v->places[action - ui_fv_place].path);
	} else if (action >= ui_fv_crumb && action < ui_fv_crumb + v->ncrumbs) {
		char *path = str_ndup(v->dir, v->crumbs[action - ui_fv_crumb].end);

		if (path) {
			(void) ui_file_view_go(v, path);
			free(path);
		}
	} else if (action == ui_fv_details || action == ui_fv_icons) {
		v->mode = action == ui_fv_icons ? ui_fv_grid : ui_fv_list;
		v->scroll = 0;
	} else if (action == ui_fv_location || action == ui_fv_search ||
	    action == ui_fv_none) {
		bool filtered = v->editing == ui_fv_search;
		v->editing = action;
		str_cpy(v->input, sizeof(v->input), action == ui_fv_location ?
		    v->dir : "");
		v->caret = str_size(v->input);
		v->select_all = action == ui_fv_location;
		if (filtered)
			ui_file_view_filter(v);
	}
}

void ui_file_view_select(ui_file_view_t *v, int index, bool extend)
{
	if (!extend) {
		for (int i = 0; i < v->visible; i++)
			v->items[i]->selected = false;
	}
	v->cursor = index >= 0 && index < v->visible ? index : -1;
	if (v->cursor >= 0)
		v->items[index]->selected = !v->items[index]->selected;
}

void ui_file_view_move(ui_file_view_t *v, int delta)
{
	if (!v->visible || !v->columns)
		return;
	int i = v->cursor < 0 ? 0 :
	    min(v->visible - 1, max(0, v->cursor + delta));
	int y = i / v->columns * v->row;

	ui_file_view_select(v, i, false);
	v->scroll = min(v->scroll, y);
	v->scroll = max(v->scroll, y + v->row - (v->height - v->top));
	v->scroll = min(v->scroll, v->maximum);
}

/** Change the UTF-8 editor without splitting a character or silently
 * accepting a truncated path from the clipboard.
 */
static void replace(ui_file_view_t *v, size_t start, size_t end,
    const char *text)
{
	size_t len = str_size(v->input);
	size_t n = str_size(text);

	if (v->select_all) {
		start = 0;
		end = len;
	}
	if (n >= sizeof(v->input) - (len - (end - start))) {
		v->error = "Path too long";
		return;
	}
	memmove(v->input + start + n, v->input + end, len - end + 1);
	memcpy(v->input + start, text, n);
	v->caret = start + n;
	v->select_all = false;
	v->error = NULL;
	if (v->editing == ui_fv_search)
		ui_file_view_filter(v);
}

static void edit(ui_file_view_t *v, int key, uint32_t c, bool ctrl)
{
	size_t prev = v->caret, next = v->caret;
	size_t len = str_size(v->input);

	if (prev)
		(void) str_decode_reverse(v->input, &prev, len);
	if (next < len)
		(void) str_decode(v->input, &next, len);
	if (ctrl) {
		while (prev && v->input[prev - 1] != '/')
			--prev;
		while (next < len && v->input[next] != '/')
			++next;
	}
	if (ctrl && key == KC_A) {
		v->select_all = true;
		v->caret = len;
	} else if (ctrl && (key == KC_C || key == KC_X)) {
		if (clipboard_put_str(v->input) == EOK && key == KC_X)
			replace(v, 0, len, "");
	} else if (ctrl && key == KC_V) {
		char *text = NULL;
		if (clipboard_get_str(&text) == EOK && text) {
			char *end = str_chr(text, '\n');
			if (end)
				*end = '\0';
			replace(v, v->caret, v->caret, text);
			free(text);
		}
	} else if (key == KC_LEFT || key == KC_RIGHT ||
	    key == KC_HOME || key == KC_END) {
		if (key == KC_LEFT || key == KC_HOME)
			v->caret = v->select_all || key == KC_HOME ? 0 : prev;
		else
			v->caret = v->select_all || key == KC_END ? len : next;
		v->select_all = false;
	} else if (key == KC_BACKSPACE || (ctrl && key == KC_W)) {
		replace(v, prev, v->caret, "");
	} else if (key == KC_DELETE) {
		replace(v, v->caret, next, "");
	} else if (!ctrl && c >= ' ') {
		char buf[STR_BOUNDS(1) + 1];
		size_t pos = 0;
		if (chr_encode(c, buf, &pos, sizeof(buf) - 1) == EOK) {
			buf[pos] = '\0';
			replace(v, v->caret, v->caret, buf);
		}
	}
}

/** Shared keyboard handling. Enter on a file is left to the host. */
bool ui_file_view_key(ui_file_view_t *v, int key, uint32_t c, bool ctrl,
    bool alt)
{
	if (alt && (key == KC_LEFT || key == KC_RIGHT || key == KC_UP)) {
		ui_file_view_action(v, key == KC_LEFT ? ui_fv_back :
		    key == KC_RIGHT ? ui_fv_forward : ui_fv_up);
	} else if (ctrl && (key == KC_F || key == KC_L)) {
		ui_file_view_action(v, key == KC_F ? ui_fv_search : ui_fv_location);
	} else if (ctrl && key == KC_H) {
		v->hidden = !v->hidden;
		ui_file_view_filter(v);
	} else if (key == KC_F5) {
		(void) ui_file_view_go(v, v->dir);
	} else if (v->editing != ui_fv_none && key == KC_ESCAPE) {
		ui_file_view_action(v, ui_fv_none);
	} else if (v->editing == ui_fv_location && key == KC_ENTER) {
		(void) ui_file_view_go(v, v->input);
	} else if (v->editing == ui_fv_search && key == KC_ENTER) {
		if (v->cursor < 0)
			ui_file_view_move(v, 0);
		return v->cursor < 0;
	} else if (v->editing != ui_fv_none && key != KC_DOWN && key != KC_UP) {
		edit(v, key, c, ctrl);
	} else if (key == KC_BACKSPACE) {
		ui_file_view_action(v, ui_fv_up);
	} else if (key == KC_UP || key == KC_DOWN) {
		ui_file_view_move(v, key == KC_DOWN ? v->columns : -v->columns);
	} else if (key == KC_LEFT || key == KC_RIGHT) {
		ui_file_view_move(v, key == KC_RIGHT ? 1 : -1);
	} else if (key == KC_PAGE_UP || key == KC_PAGE_DOWN) {
		v->scroll += (key == KC_PAGE_DOWN ? 1 : -1) * (v->height - v->top);
	} else {
		return false;
	}
	return true;
}
