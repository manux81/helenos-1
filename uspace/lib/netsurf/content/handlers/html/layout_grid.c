/*
 * Copyright 2026 Manuele Conti <conti.manuele@gmail.com>
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Layout of grids.
 *
 * Items are placed to cells first, then sizes of columns are found, items are
 * laid out with the width of their columns, and their heights say how high rows
 * are. Named lines, areas and subgrids are not supported.
 *
 * Boxes of grids have the type of flex boxes, because their children are made
 * in the same way.
 */

#include <stdlib.h>
#include <string.h>

#include "utils/utils.h"
#include "utils/log.h"

#include "html/box.h"
#include "html/html.h"
#include "html/private.h"
#include "html/box_inspect.h"
#include "html/layout_internal.h"

/** Most columns, a row is a bit mask of them */
#define MAX_COLUMNS 64
/** Most rows, wrong pages could need all the memory otherwise */
#define MAX_ROWS 2000

/** Row or column */
struct track {
	/** The smallest size, it depends on contents if min_auto */
	int min;
	bool min_auto;
	/** The largest size, it depends on contents if max_auto */
	int max;
	bool max_auto;
	/** Share of the space which is left, or 0 */
	float fr;

	/** Size which contents need, and which they would like to have */
	int base;
	int limit;
	/** The final size and position */
	int size;
	int pos;
};

struct item {
	struct box *box;
	/** Position from 0, or -1 if it is found automatically */
	int column, row;
	int columns, rows;
	int max_width, min_width, max_height, min_height;
};

struct grid {
	html_content *content;
	struct box *box;
	struct track columns[MAX_COLUMNS];
	int ncolumns;
	/** Empty columns at the end are removed */
	bool fit;
	struct track *rows;
	int nrows;
	/** Columns which are used, for each row */
	uint64_t *used;
	struct item *items;
	int nitems;
	int column_gap;
	int row_gap;
};

static const struct track auto_track = {
	.min_auto = true, .max_auto = true
};

static const char *get_text(const struct box *box, enum css_grid_e what)
{
	lwc_string *text;

	if (box->style == NULL || css_computed_grid(box->style, what, &text) !=
			CSS_PAINT_SET || text == NULL)
		return NULL;

	return lwc_string_data(text);
}

/** Read a size of a track, false if it depends on contents */
static bool read_size(const char **text, const struct box *box,
		const html_content *content, int available, int *size,
		float *fr)
{
	char *end;
	float value;
	char unit;

	*fr = 0;
	if (**text == 'a' || **text == 'm' || **text == 'M') {
		(*text)++;
		return false;
	}
	value = strtod(*text, &end);
	unit = *end;
	*text = unit != '\0' ? end + 1 : end;
	switch (unit) {
	case 'f':
		*fr = value;
		return false;
	case '%':
		if (available == AUTO)
			return false;
		*size = value * available / 100;
		return true;
	case 'e':
	case 'r':
		value *= FIXTOFLT(css_unit_len2device_px(box->style,
				&content->unit_len_ctx, INTTOFIX(1),
				unit == 'e' ? CSS_UNIT_EM : CSS_UNIT_REM));
		break;
	default:
		break;
	}
	*size = value + 0.5f;

	return true;
}

/** Read one track and move behind the space after it */
static struct track read_track(const char **text, const struct box *box,
		const html_content *content, int available)
{
	struct track track = { .min = 0 };
	const char *t = *text;
	float ignored;

	track.min_auto = !read_size(&t, box, content, available, &track.min,
			&ignored);
	if (*t == '/')
		t++;
	track.max_auto = !read_size(&t, box, content, available, &track.max,
			&track.fr);
	if (available != AUTO && !track.min_auto)
		track.min = min(track.min, available);
	while (*t == ' ')
		t++;
	*text = t;

	return track;
}

/**
 * Read a template.
 *
 * \param box        Container
 * \param content    Its content
 * \param text       Template or NULL
 * \param available  Size of the container or AUTO
 * \param gap        Space between tracks
 * \param tracks     Place for tracks
 * \param most       Size of the array
 * \param fit        Set to true if empty tracks are removed
 * \return Number of tracks
 */
static int read_template(const struct box *box, const html_content *content,
		const char *text, int available, int gap, struct track *tracks,
		int most, bool *fit)
{
	int count = 0;

	while (text != NULL && *text != '\0' && count < most) {
		int first = count;
		int size = 0;
		int times;

		if (*text != 'F' && *text != 'f') {
			tracks[count++] = read_track(&text, box, content,
					available);
			continue;
		}

		/* As many times as it fits there */
		*fit = *text == 'f';
		text += 2;
		while (*text != '.' && *text != '\0' && count < most) {
			struct track *track = &tracks[count++];

			*track = read_track(&text, box, content, available);
			size += max(track->min_auto ? 0 : track->min,
					track->max_auto ? 0 : track->max) +
					gap;
		}
		while (*text != '\0' && *text != ' ')
			text++;
		while (*text == ' ')
			text++;
		times = available == AUTO || size <= 0 ? 1 :
				max((available + gap) / size, 1);
		size = count - first;
		for (int i = size; i < times * size && count < most; i++)
			tracks[count++] = tracks[first + i % size];
	}

	return count;
}

/** Read a line, a number of tracks is negative, 0 is not given */
static int read_line(const char **text, int tracks, int *span)
{
	char *end;
	int line = 0;

	while (**text == ' ')
		(*text)++;
	if (**text == 's') {
		*span = max((int) strtol(*text + 1, &end, 10), 1);
		*text = end;
	} else if (**text == 'a') {
		(*text)++;
	} else {
		line = strtol(*text, &end, 10);
		*text = end;
		/* Negative ones are from the end */
		if (line < 0)
			line = max(tracks + 2 + line, 1);
	}

	return line;
}

/** Read a position, -1 is found automatically */
static int read_position(const char *text, int tracks, int *span)
{
	int start, end;

	*span = 1;
	if (text == NULL)
		return -1;
	start = read_line(&text, tracks, span);
	end = read_line(&text, tracks, span);
	if (start != 0 && end != 0) {
		if (end < start) {
			int line = start;

			start = end;
			end = line;
		}
		*span = max(end - start, 1);
	} else if (end != 0) {
		start = max(end - *span, 1);
	}

	return start - 1;
}

/** Make place for more rows, false if there is no memory */
static bool need_rows(struct grid *g, int count)
{
	struct track *rows;
	uint64_t *used;

	if (count <= g->nrows)
		return true;
	if (count > MAX_ROWS)
		return false;
	rows = realloc(g->rows, count * sizeof(*rows));
	if (rows == NULL)
		return false;
	g->rows = rows;
	used = realloc(g->used, count * sizeof(*used));
	if (used == NULL)
		return false;
	g->used = used;
	for (int i = g->nrows; i < count; i++) {
		rows[i] = auto_track;
		used[i] = 0;
	}
	g->nrows = count;

	return true;
}

static uint64_t column_mask(int column, int span)
{
	return (span >= 64 ? ~(uint64_t) 0 : ((uint64_t) 1 << span) - 1) <<
			column;
}

/** Is the place for an item empty? Rows which do not exist yet are. */
static bool is_empty(const struct grid *g, const struct item *item, int column,
		int row)
{
	uint64_t mask = column_mask(column, item->columns);

	for (int i = row; i < row + item->rows && i < g->nrows; i++) {
		if ((g->used[i] & mask) != 0)
			return false;
	}

	return true;
}

static bool put_item(struct grid *g, struct item *item, int column, int row)
{
	if (!need_rows(g, row + item->rows))
		return false;
	item->column = column;
	item->row = row;
	for (int i = row; i < row + item->rows; i++)
		g->used[i] |= column_mask(column, item->columns);

	return true;
}

/** Find cells for all items */
static bool place_items(struct grid *g)
{
	int column = 0;
	int row = 0;

	/* Those which know their row do not wait for others */
	for (int i = 0; i < g->nitems; i++) {
		struct item *item = &g->items[i];
		int c = item->column;

		if (item->row < 0)
			continue;
		if (c < 0) {
			c = 0;
			while (c + item->columns < g->ncolumns &&
					!is_empty(g, item, c, item->row))
				c++;
		}
		if (!put_item(g, item, c, item->row))
			return false;
	}

	for (int i = 0; i < g->nitems; i++) {
		struct item *item = &g->items[i];

		if (item->row >= 0)
			continue;
		if (item->column >= 0) {
			if (item->column < column)
				row++;
			column = item->column;
			while (!is_empty(g, item, column, row))
				row++;
		} else {
			while (column + item->columns > g->ncolumns ||
					!is_empty(g, item, column, row)) {
				column++;
				if (column + item->columns > g->ncolumns) {
					column = 0;
					row++;
				}
			}
		}
		if (!put_item(g, item, column, row))
			return false;
		column += item->columns;
	}

	return true;
}

/** Add what an item needs to its tracks */
static void add_need(struct track *tracks, int first, int count, int gap,
		int least, int wanted)
{
	int flexible = 0;

	if (count == 1) {
		tracks[first].base = max(tracks[first].base, least);
		tracks[first].limit = max(tracks[first].limit, wanted);
		return;
	}

	/* Tracks which depend on contents share the rest */
	for (int i = first; i < first + count; i++) {
		const struct track *t = &tracks[i];

		least -= t->min_auto ? t->base : t->min;
		wanted -= t->max_auto ? t->limit : t->max;
		flexible += t->min_auto || t->max_auto;
	}
	least -= gap * (count - 1);
	wanted -= gap * (count - 1);
	for (int i = first; i < first + count && flexible > 0; i++) {
		struct track *t = &tracks[i];

		if (!t->min_auto && !t->max_auto)
			continue;
		if (least > 0 && t->min_auto)
			t->base += (least + flexible - 1) / flexible;
		if (wanted > 0)
			t->limit += (wanted + flexible - 1) / flexible;
	}
}

/**
 * Find sizes and positions of tracks.
 *
 * \param tracks     Tracks, contents are in their base and limit
 * \param count      Number of them
 * \param gap        Space between them
 * \param available  Space for all of them or AUTO
 * \param stretch    Tracks without a size use all the space
 * \return Size of all tracks with gaps
 */
static int size_tracks(struct track *tracks, int count, int gap, int available,
		bool stretch)
{
	int gaps = gap * max(count - 1, 0);
	int autos = 0;
	float frs = 0;
	int left;
	int pos = 0;

	for (int i = 0; i < count; i++) {
		struct track *t = &tracks[i];

		t->size = t->min_auto ? t->base : t->min;
		t->limit = max(t->max_auto ? t->limit : t->max, t->size);
		frs += t->fr;
		autos += t->max_auto && t->fr == 0;
	}

	if (available == AUTO) {
		/* Everything gets what it wants, shares are kept */
		float share = 0;

		for (int i = 0; i < count; i++) {
			if (tracks[i].fr > 0)
				share = max(share, tracks[i].limit /
						max(tracks[i].fr, 1));
			else
				tracks[i].size = tracks[i].limit;
		}
		for (int i = 0; i < count; i++) {
			if (tracks[i].fr > 0)
				tracks[i].size = max(tracks[i].size, (int)
						(share * tracks[i].fr));
		}
	} else {
		left = available - gaps;
		for (int i = 0; i < count; i++)
			left -= tracks[i].size;

		/* Grow up to the limits, all of them at the same speed */
		while (left > 0) {
			int growing = 0;
			int step = left;

			for (int i = 0; i < count; i++) {
				struct track *t = &tracks[i];

				if (t->fr == 0 && t->size < t->limit) {
					growing++;
					step = min(step, t->limit - t->size);
				}
			}
			if (growing == 0)
				break;
			step = max(min(step, left / growing), 1);
			for (int i = 0; i < count && left > 0; i++) {
				struct track *t = &tracks[i];

				if (t->fr == 0 && t->size < t->limit) {
					t->size += step;
					left -= step;
				}
			}
		}

		if (frs > 0) {
			/* Those which need more than their share get it */
			bool fixed[MAX_COLUMNS] = { false };
			bool again = true;
			float share = 0;

			left = available - gaps;
			for (int i = 0; i < count; i++)
				left -= tracks[i].fr > 0 ? 0 : tracks[i].size;
			while (again) {
				again = false;
				share = max(left, 0) / max(frs, 1);
				for (int i = 0; i < count && i < MAX_COLUMNS &&
						!again; i++) {
					struct track *t = &tracks[i];

					if (t->fr == 0 || fixed[i] || t->size <=
							share * t->fr)
						continue;
					fixed[i] = true;
					left -= t->size;
					frs -= t->fr;
					again = true;
				}
			}
			for (int i = 0; i < count; i++) {
				if (tracks[i].fr > 0 && (i >= MAX_COLUMNS ||
						!fixed[i]))
					tracks[i].size = share * tracks[i].fr;
			}
		} else if (stretch && autos > 0 && left > 0) {
			for (int i = 0; i < count; i++) {
				struct track *t = &tracks[i];

				if (t->max_auto) {
					int more = left / autos;

					t->size += more;
					left -= more;
					autos--;
				}
			}
		}
	}

	for (int i = 0; i < count; i++) {
		tracks[i].pos = pos;
		pos += tracks[i].size + gap;
	}

	return max(pos - gap, 0);
}

/** Get size of tracks from the first one with gaps between them */
static int span_size(const struct track *tracks, int first, int count)
{
	const struct track *last = &tracks[first + count - 1];

	return last->pos + last->size - tracks[first].pos;
}

/** Find how an item is placed in its columns: c, s, e or t */
static char get_justify(const struct box *grid, const struct box *b)
{
	const char *text = get_text(b, CSS_GRID_JUSTIFY_SELF);

	if (text == NULL)
		text = get_text(grid, CSS_GRID_JUSTIFY_ITEMS);

	return text != NULL ? *text : 't';
}

static bool layout_item(struct box *b, html_content *content)
{
	bool ok;

	switch (b->type) {
	case BOX_TABLE:
		b->float_container = b->parent;
		ok = layout_table(b, b->width, content);
		b->float_container = NULL;
		return ok;
	case BOX_FLEX:
		b->float_container = b->parent;
		ok = layout_flex(b, b->width, content);
		b->float_container = NULL;
		return ok;
	default:
		return layout_block_context(b, -1, content);
	}
}

/** Lay out an item in a width */
static bool measure_item(struct grid *g, struct item *item, int width)
{
	struct box *b = item->box;

	b->float_container = b->parent;
	layout_find_dimensions(&g->content->unit_len_ctx, width, -1, b,
			b->style, &b->width, &b->height, &item->max_width,
			&item->min_width, &item->max_height, &item->min_height,
			b->margin, b->padding, b->border);
	b->float_container = NULL;

	if (b->width == AUTO) {
		bool whole = get_justify(g->box, b) == 't' &&
				b->margin[LEFT] != AUTO &&
				b->margin[RIGHT] != AUTO;

		b->width = (whole ? width : min(b->max_width, width)) -
				lh__delta_outer_width(b);
	}
	if (item->max_width >= 0 && b->width > item->max_width)
		b->width = item->max_width;
	if (item->min_width > 0 && b->width < item->min_width)
		b->width = item->min_width;
	b->width = max(b->width, 0);

	if (!layout_item(b, g->content))
		return false;
	if (b->height == AUTO)
		b->height = 0;
	if (item->max_height >= 0 && b->height > item->max_height)
		b->height = item->max_height;
	if (item->min_height > 0 && b->height < item->min_height) {
		b->flex_height = item->min_height;
		b->height = item->min_height;
		if (!layout_item(b, g->content))
			return false;
		b->flex_height = 0;
	}

	return true;
}

/** Put an item to its place in the grid */
static bool finish_item(struct grid *g, struct item *item)
{
	struct box *b = item->box;
	int width = span_size(g->columns, item->column, item->columns);
	int height = span_size(g->rows, item->row, item->rows);
	int spare;
	int x = g->box->padding[LEFT] + g->columns[item->column].pos;
	int y = g->box->padding[TOP] + g->rows[item->row].pos;
	char justify = get_justify(g->box, b);

	spare = height - b->height - lh__delta_outer_height(b);
	if (b->margin[TOP] == AUTO || b->margin[BOTTOM] == AUTO) {
		if (b->margin[TOP] == AUTO)
			y += b->margin[BOTTOM] == AUTO ? spare / 2 : spare;
	} else {
		switch (lh__box_align_self(g->box, b)) {
		case CSS_ALIGN_SELF_CENTER:
			y += spare / 2;
			break;
		case CSS_ALIGN_SELF_FLEX_END:
			y += spare;
			break;
		case CSS_ALIGN_SELF_FLEX_START:
		case CSS_ALIGN_SELF_BASELINE:
			break;
		default:
			if (spare <= 0 || !lh__box_size_cross_is_auto(true, b))
				break;
			if (item->max_height >= 0)
				spare = min(spare, max(item->max_height -
						b->height, 0));
			b->height += spare;
			b->flex_height = b->height;
			if (!layout_item(b, g->content))
				return false;
			b->flex_height = 0;
			break;
		}
	}

	spare = width - b->width - lh__delta_outer_width(b);
	if (b->margin[LEFT] == AUTO)
		x += b->margin[RIGHT] == AUTO ? spare / 2 : spare;
	else if (b->margin[RIGHT] != AUTO && justify == 'c')
		x += spare / 2;
	else if (b->margin[RIGHT] != AUTO && justify == 'e')
		x += spare;

	b->x = x + lh__non_auto_margin(b, LEFT) + b->border[LEFT].width;
	b->y = y + lh__non_auto_margin(b, TOP) + b->border[TOP].width;

	return true;
}

/** Read positions of items and find their cells */
static bool prepare(struct grid *g, struct box *box, html_content *content,
		int width, int height)
{
	bool ignored;

	g->content = content;
	g->box = box;
	g->column_gap = layout_flex_gap(content, box, css_computed_column_gap,
			width);
	g->row_gap = layout_flex_gap(content, box, css_computed_row_gap,
			height);
	g->ncolumns = read_template(box, content, get_text(box,
			CSS_GRID_TEMPLATE_COLUMNS), width, g->column_gap,
			g->columns, MAX_COLUMNS, &g->fit);
	if (g->ncolumns == 0)
		g->columns[g->ncolumns++] = auto_track;

	if (get_text(box, CSS_GRID_TEMPLATE_ROWS) != NULL) {
		struct track *rows = calloc(MAX_COLUMNS, sizeof(*rows));
		int count;

		if (rows == NULL)
			return false;
		count = read_template(box, content, get_text(box,
				CSS_GRID_TEMPLATE_ROWS), height, g->row_gap,
				rows, MAX_COLUMNS, &ignored);
		if (!need_rows(g, count)) {
			free(rows);
			return false;
		}
		memcpy(g->rows, rows, count * sizeof(*rows));
		free(rows);
	}

	g->items = calloc(box_count_children(box) + 1, sizeof(*g->items));
	if (g->items == NULL)
		return false;
	for (struct box *b = box->children; b != NULL; b = b->next) {
		struct item *item = &g->items[g->nitems];

		if (b->style != NULL && lh__box_is_absolute(b))
			continue;
		item->box = b;
		item->column = read_position(get_text(b, CSS_GRID_COLUMN),
				g->ncolumns, &item->columns);
		item->row = read_position(get_text(b, CSS_GRID_ROW),
				g->nrows, &item->rows);
		item->columns = min(item->columns, MAX_COLUMNS);
		item->column = min(item->column, MAX_COLUMNS - item->columns);
		/* Columns which are not in the template */
		while (g->ncolumns < max(item->column, 0) + item->columns)
			g->columns[g->ncolumns++] = auto_track;
		g->nitems++;
	}
	if (!place_items(g))
		return false;

	if (g->fit) {
		uint64_t all = 0;

		for (int i = 0; i < g->nrows; i++)
			all |= g->used[i];
		while (g->ncolumns > 1 && (all >> (g->ncolumns - 1) & 1) == 0)
			g->ncolumns--;
	}

	return true;
}

static void release(struct grid *g)
{
	if (g == NULL)
		return;
	free(g->rows);
	free(g->used);
	free(g->items);
	free(g);
}

/** Tell columns what contents need. Items which span more are the last. */
static void need_columns(struct grid *g)
{
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < g->nitems; i++) {
			const struct item *item = &g->items[i];
			const struct box *b = item->box;
			bool scrolls = b->style != NULL &&
					css_computed_overflow_x(b->style) !=
					CSS_OVERFLOW_VISIBLE;

			if ((item->columns > 1) != (pass == 1))
				continue;
			add_need(g->columns, item->column, item->columns,
					g->column_gap, scrolls ? 0 :
					b->min_width, b->max_width);
		}
	}
}

/* documented in layout_internal.h */
void layout_grid_minmax(const struct box *box, const html_content *content,
		int *min_width, int *max_width)
{
	struct grid *g = calloc(1, sizeof(*g));

	/* Children are only read here */
	if (g != NULL && prepare(g, (struct box *) box,
			(html_content *) content, AUTO, AUTO)) {
		int gaps = g->column_gap * (g->ncolumns - 1);

		need_columns(g);
		*max_width = max(size_tracks(g->columns, g->ncolumns,
				g->column_gap, AUTO, false), 0);
		*min_width = gaps;
		for (int i = 0; i < g->ncolumns; i++) {
			const struct track *t = &g->columns[i];

			*min_width += t->min_auto ? t->base : t->min;
		}
		*min_width = min(*min_width, *max_width);
	}
	release(g);
}

/* documented in layout_internal.h */
bool layout_grid(struct box *box, int available_width, html_content *content)
{
	int original_width = available_width;
	int max_height, min_height;
	bool height_is_auto = false;
	bool success = false;
	int height;
	struct grid *g = calloc(1, sizeof(*g));

	if (g == NULL)
		return false;

	/* This is the same as for flex boxes */
	layout_find_dimensions(&content->unit_len_ctx,
			lh__box_is_flex_item(box) && box->parent->width >= 0 ?
			box->parent->width : available_width, -1, box,
			box->style, NULL, &box->height, NULL, NULL,
			&max_height, &min_height, box->margin, box->padding,
			box->border);
	if (box->flex_height > 0) {
		box->height = box->flex_height;
		box->flex_height = 0;
	} else {
		height_is_auto = box->height == AUTO;
	}
	available_width = max(min(available_width, box->width), 0);

	if (!prepare(g, box, content, available_width, box->height))
		goto cleanup;
	need_columns(g);
	(void) size_tracks(g->columns, g->ncolumns, g->column_gap,
			available_width, css_computed_justify_content(
			box->style) == CSS_JUSTIFY_CONTENT_FLEX_START);

	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < g->nitems; i++) {
			struct item *item = &g->items[i];
			int outer;

			if ((item->rows > 1) != (pass == 1))
				continue;
			if (!measure_item(g, item, span_size(g->columns,
					item->column, item->columns)))
				goto cleanup;
			outer = item->box->height +
					lh__delta_outer_height(item->box);
			add_need(g->rows, item->row, item->rows, g->row_gap,
					outer, outer);
		}
	}
	height = size_tracks(g->rows, g->nrows, g->row_gap, box->height,
			css_computed_align_content(box->style) ==
			CSS_ALIGN_CONTENT_STRETCH);

	/* Space around all of them */
	if (box->height != AUTO && box->height > height) {
		int spare = box->height - height;

		switch (css_computed_align_content(box->style)) {
		case CSS_ALIGN_CONTENT_CENTER:
			spare /= 2;
			break;
		case CSS_ALIGN_CONTENT_FLEX_END:
			break;
		default:
			spare = 0;
			break;
		}
		for (int i = 0; i < g->nrows; i++)
			g->rows[i].pos += spare;
	}
	if (g->ncolumns > 0) {
		int spare = available_width - span_size(g->columns, 0,
				g->ncolumns);

		switch (css_computed_justify_content(box->style)) {
		case CSS_JUSTIFY_CONTENT_CENTER:
			spare /= 2;
			break;
		case CSS_JUSTIFY_CONTENT_FLEX_END:
			break;
		default:
			spare = 0;
			break;
		}
		for (int i = 0; i < g->ncolumns; i++)
			g->columns[i].pos += max(spare, 0);
	}

	for (int i = 0; i < g->nitems; i++) {
		if (!finish_item(g, &g->items[i]))
			goto cleanup;
	}
	/* Absolute ones are moved later */
	for (struct box *b = box->children; b != NULL; b = b->next) {
		struct item item = { .box = b };

		if (b->style == NULL || !lh__box_is_absolute(b))
			continue;
		if (!measure_item(g, &item, available_width))
			goto cleanup;
		b->x = box->padding[LEFT];
		b->y = box->padding[TOP];
	}

	if (box->height == AUTO)
		box->height = height;
	if (max_height >= 0 && box->height > max_height)
		box->height = max_height;
	if (min_height > 0 && box->height < min_height) {
		box->height = min_height;
		if (height_is_auto) {
			/* Rows have more space than they need */
			release(g);
			box->flex_height = min_height;
			return layout_grid(box, original_width, content);
		}
	}
	success = true;

cleanup:
	release(g);

	return success;
}
