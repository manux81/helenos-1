/*
 * Copyright 2026 Manuele Conti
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
 * Texts of computed styles for scripts.
 */

#include <math.h>
#include <netsurf_port.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dom/dom.h>
#include <libcss/libcss.h>

#include "utils/nsurl.h"
#include "netsurf/types.h"
#include "css/utils.h"
#include "html/html.h"
#include "html/box.h"
#include "html/private.h"
#include "html/layout_internal.h"
#include "javascript/quickjs/binding.h"

static const char *const align_content_texts[] = {
	[CSS_ALIGN_CONTENT_STRETCH] = "stretch",
	[CSS_ALIGN_CONTENT_FLEX_START] = "flex-start",
	[CSS_ALIGN_CONTENT_FLEX_END] = "flex-end",
	[CSS_ALIGN_CONTENT_CENTER] = "center",
	[CSS_ALIGN_CONTENT_SPACE_BETWEEN] = "space-between",
	[CSS_ALIGN_CONTENT_SPACE_AROUND] = "space-around",
	[CSS_ALIGN_CONTENT_SPACE_EVENLY] = "space-evenly"
};

static const char *const align_items_texts[] = {
	[CSS_ALIGN_ITEMS_STRETCH] = "stretch",
	[CSS_ALIGN_ITEMS_FLEX_START] = "flex-start",
	[CSS_ALIGN_ITEMS_FLEX_END] = "flex-end",
	[CSS_ALIGN_ITEMS_CENTER] = "center",
	[CSS_ALIGN_ITEMS_BASELINE] = "baseline"
};

static const char *const align_self_texts[] = {
	[CSS_ALIGN_ITEMS_STRETCH] = "stretch",
	[CSS_ALIGN_ITEMS_FLEX_START] = "flex-start",
	[CSS_ALIGN_ITEMS_FLEX_END] = "flex-end",
	[CSS_ALIGN_ITEMS_CENTER] = "center",
	[CSS_ALIGN_ITEMS_BASELINE] = "baseline",
	[CSS_ALIGN_SELF_AUTO] = "auto"
};

static const char *const justify_content_texts[] = {
	[CSS_JUSTIFY_CONTENT_FLEX_START] = "flex-start",
	[CSS_JUSTIFY_CONTENT_FLEX_END] = "flex-end",
	[CSS_JUSTIFY_CONTENT_CENTER] = "center",
	[CSS_JUSTIFY_CONTENT_SPACE_BETWEEN] = "space-between",
	[CSS_JUSTIFY_CONTENT_SPACE_AROUND] = "space-around",
	[CSS_JUSTIFY_CONTENT_SPACE_EVENLY] = "space-evenly"
};

static const char *const background_attachment_texts[] = {
	[CSS_BACKGROUND_ATTACHMENT_FIXED] = "fixed",
	[CSS_BACKGROUND_ATTACHMENT_SCROLL] = "scroll"
};

static const char *const background_repeat_texts[] = {
	[CSS_BACKGROUND_REPEAT_REPEAT_X] = "repeat-x",
	[CSS_BACKGROUND_REPEAT_REPEAT_Y] = "repeat-y",
	[CSS_BACKGROUND_REPEAT_REPEAT] = "repeat",
	[CSS_BACKGROUND_REPEAT_NO_REPEAT] = "no-repeat"
};

static const char *const border_collapse_texts[] = {
	[CSS_BORDER_COLLAPSE_SEPARATE] = "separate",
	[CSS_BORDER_COLLAPSE_COLLAPSE] = "collapse"
};

static const char *const border_style_texts[] = {
	[CSS_BORDER_STYLE_NONE] = "none",
	[CSS_BORDER_STYLE_HIDDEN] = "hidden",
	[CSS_BORDER_STYLE_DOTTED] = "dotted",
	[CSS_BORDER_STYLE_DASHED] = "dashed",
	[CSS_BORDER_STYLE_SOLID] = "solid",
	[CSS_BORDER_STYLE_DOUBLE] = "double",
	[CSS_BORDER_STYLE_GROOVE] = "groove",
	[CSS_BORDER_STYLE_RIDGE] = "ridge",
	[CSS_BORDER_STYLE_INSET] = "inset",
	[CSS_BORDER_STYLE_OUTSET] = "outset"
};

static const char *const box_sizing_texts[] = {
	[CSS_BOX_SIZING_CONTENT_BOX] = "content-box",
	[CSS_BOX_SIZING_BORDER_BOX] = "border-box"
};

static const char *const break_after_texts[] = {
	[CSS_BREAK_AFTER_AUTO] = "auto",
	[CSS_BREAK_AFTER_AVOID] = "avoid",
	[CSS_BREAK_AFTER_ALWAYS] = "always",
	[CSS_BREAK_AFTER_LEFT] = "left",
	[CSS_BREAK_AFTER_RIGHT] = "right",
	[CSS_BREAK_AFTER_PAGE] = "page",
	[CSS_BREAK_AFTER_COLUMN] = "column",
	[CSS_BREAK_AFTER_AVOID_PAGE] = "avoid-page",
	[CSS_BREAK_AFTER_AVOID_COLUMN] = "avoid-column"
};

static const char *const caption_side_texts[] = {
	[CSS_CAPTION_SIDE_TOP] = "top",
	[CSS_CAPTION_SIDE_BOTTOM] = "bottom"
};

static const char *const clear_texts[] = {
	[CSS_CLEAR_NONE] = "none",
	[CSS_CLEAR_LEFT] = "left",
	[CSS_CLEAR_RIGHT] = "right",
	[CSS_CLEAR_BOTH] = "both"
};

static const char *const column_fill_texts[] = {
	[CSS_COLUMN_FILL_BALANCE] = "balance",
	[CSS_COLUMN_FILL_AUTO] = "auto"
};

static const char *const column_span_texts[] = {
	[CSS_COLUMN_SPAN_NONE] = "none",
	[CSS_COLUMN_SPAN_ALL] = "all"
};

static const char *const direction_texts[] = {
	[CSS_DIRECTION_LTR] = "ltr",
	[CSS_DIRECTION_RTL] = "rtl"
};

static const char *const empty_cells_texts[] = {
	[CSS_EMPTY_CELLS_SHOW] = "show",
	[CSS_EMPTY_CELLS_HIDE] = "hide"
};

static const char *const flex_direction_texts[] = {
	[CSS_FLEX_DIRECTION_ROW] = "row",
	[CSS_FLEX_DIRECTION_ROW_REVERSE] = "row-reverse",
	[CSS_FLEX_DIRECTION_COLUMN] = "column",
	[CSS_FLEX_DIRECTION_COLUMN_REVERSE] = "column-reverse"
};

static const char *const flex_wrap_texts[] = {
	[CSS_FLEX_WRAP_NOWRAP] = "nowrap",
	[CSS_FLEX_WRAP_WRAP] = "wrap",
	[CSS_FLEX_WRAP_WRAP_REVERSE] = "wrap-reverse"
};

static const char *const float_texts[] = {
	[CSS_FLOAT_LEFT] = "left",
	[CSS_FLOAT_RIGHT] = "right",
	[CSS_FLOAT_NONE] = "none"
};

static const char *const font_style_texts[] = {
	[CSS_FONT_STYLE_NORMAL] = "normal",
	[CSS_FONT_STYLE_ITALIC] = "italic",
	[CSS_FONT_STYLE_OBLIQUE] = "oblique"
};

static const char *const font_variant_texts[] = {
	[CSS_FONT_VARIANT_NORMAL] = "normal",
	[CSS_FONT_VARIANT_SMALL_CAPS] = "small-caps"
};

static const char *const font_weight_texts[] = {
	[CSS_FONT_WEIGHT_NORMAL] = "400",
	[CSS_FONT_WEIGHT_BOLD] = "700",
	[CSS_FONT_WEIGHT_BOLDER] = "700",
	[CSS_FONT_WEIGHT_LIGHTER] = "300",
	[CSS_FONT_WEIGHT_100] = "100",
	[CSS_FONT_WEIGHT_200] = "200",
	[CSS_FONT_WEIGHT_300] = "300",
	[CSS_FONT_WEIGHT_400] = "400",
	[CSS_FONT_WEIGHT_500] = "500",
	[CSS_FONT_WEIGHT_600] = "600",
	[CSS_FONT_WEIGHT_700] = "700",
	[CSS_FONT_WEIGHT_800] = "800",
	[CSS_FONT_WEIGHT_900] = "900"
};

static const char *const list_style_position_texts[] = {
	[CSS_LIST_STYLE_POSITION_INSIDE] = "inside",
	[CSS_LIST_STYLE_POSITION_OUTSIDE] = "outside"
};

static const char *const list_style_type_texts[] = {
	[CSS_LIST_STYLE_TYPE_DISC] = "disc",
	[CSS_LIST_STYLE_TYPE_CIRCLE] = "circle",
	[CSS_LIST_STYLE_TYPE_SQUARE] = "square",
	[CSS_LIST_STYLE_TYPE_DECIMAL] = "decimal",
	[CSS_LIST_STYLE_TYPE_DECIMAL_LEADING_ZERO] = "decimal-leading-zero",
	[CSS_LIST_STYLE_TYPE_LOWER_ROMAN] = "lower-roman",
	[CSS_LIST_STYLE_TYPE_UPPER_ROMAN] = "upper-roman",
	[CSS_LIST_STYLE_TYPE_LOWER_GREEK] = "lower-greek",
	[CSS_LIST_STYLE_TYPE_LOWER_LATIN] = "lower-latin",
	[CSS_LIST_STYLE_TYPE_UPPER_LATIN] = "upper-latin",
	[CSS_LIST_STYLE_TYPE_ARMENIAN] = "armenian",
	[CSS_LIST_STYLE_TYPE_GEORGIAN] = "georgian",
	[CSS_LIST_STYLE_TYPE_LOWER_ALPHA] = "lower-alpha",
	[CSS_LIST_STYLE_TYPE_UPPER_ALPHA] = "upper-alpha",
	[CSS_LIST_STYLE_TYPE_NONE] = "none",
	[CSS_LIST_STYLE_TYPE_BINARY] = "binary",
	[CSS_LIST_STYLE_TYPE_OCTAL] = "octal",
	[CSS_LIST_STYLE_TYPE_LOWER_HEXADECIMAL] = "lower-hexadecimal",
	[CSS_LIST_STYLE_TYPE_UPPER_HEXADECIMAL] = "upper-hexadecimal",
	[CSS_LIST_STYLE_TYPE_ARABIC_INDIC] = "arabic-indic",
	[CSS_LIST_STYLE_TYPE_LOWER_ARMENIAN] = "lower-armenian",
	[CSS_LIST_STYLE_TYPE_UPPER_ARMENIAN] = "upper-armenian",
	[CSS_LIST_STYLE_TYPE_BENGALI] = "bengali",
	[CSS_LIST_STYLE_TYPE_CAMBODIAN] = "cambodian",
	[CSS_LIST_STYLE_TYPE_KHMER] = "khmer",
	[CSS_LIST_STYLE_TYPE_CJK_DECIMAL] = "cjk-decimal",
	[CSS_LIST_STYLE_TYPE_DEVANAGARI] = "devanagari",
	[CSS_LIST_STYLE_TYPE_GUJARATI] = "gujarati",
	[CSS_LIST_STYLE_TYPE_GURMUKHI] = "gurmukhi",
	[CSS_LIST_STYLE_TYPE_HEBREW] = "hebrew",
	[CSS_LIST_STYLE_TYPE_KANNADA] = "kannada",
	[CSS_LIST_STYLE_TYPE_LAO] = "lao",
	[CSS_LIST_STYLE_TYPE_MALAYALAM] = "malayalam",
	[CSS_LIST_STYLE_TYPE_MONGOLIAN] = "mongolian",
	[CSS_LIST_STYLE_TYPE_MYANMAR] = "myanmar",
	[CSS_LIST_STYLE_TYPE_ORIYA] = "oriya",
	[CSS_LIST_STYLE_TYPE_PERSIAN] = "persian",
	[CSS_LIST_STYLE_TYPE_TAMIL] = "tamil",
	[CSS_LIST_STYLE_TYPE_TELUGU] = "telugu",
	[CSS_LIST_STYLE_TYPE_THAI] = "thai",
	[CSS_LIST_STYLE_TYPE_TIBETAN] = "tibetan",
	[CSS_LIST_STYLE_TYPE_CJK_EARTHLY_BRANCH] = "cjk-earthly-branch",
	[CSS_LIST_STYLE_TYPE_CJK_HEAVENLY_STEM] = "cjk-heavenly-stem",
	[CSS_LIST_STYLE_TYPE_HIAGANA] = "hiagana",
	[CSS_LIST_STYLE_TYPE_HIAGANA_IROHA] = "hiagana-iroha",
	[CSS_LIST_STYLE_TYPE_KATAKANA] = "katakana",
	[CSS_LIST_STYLE_TYPE_KATAKANA_IROHA] = "katakana-iroha",
	[CSS_LIST_STYLE_TYPE_JAPANESE_INFORMAL] = "japanese-informal",
	[CSS_LIST_STYLE_TYPE_JAPANESE_FORMAL] = "japanese-formal",
	[CSS_LIST_STYLE_TYPE_KOREAN_HANGUL_FORMAL] = "korean-hangul-formal",
	[CSS_LIST_STYLE_TYPE_KOREAN_HANJA_INFORMAL] = "korean-hanja-informal",
	[CSS_LIST_STYLE_TYPE_KOREAN_HANJA_FORMAL] = "korean-hanja-formal"
};

static const char *const overflow_texts[] = {
	[CSS_OVERFLOW_VISIBLE] = "visible",
	[CSS_OVERFLOW_HIDDEN] = "hidden",
	[CSS_OVERFLOW_SCROLL] = "scroll",
	[CSS_OVERFLOW_AUTO] = "auto"
};

static const char *const pointer_events_texts[] = {
	[CSS_POINTER_EVENTS_AUTO] = "auto",
	[CSS_POINTER_EVENTS_NONE] = "none"
};

static const char *const position_texts[] = {
	[CSS_POSITION_STATIC] = "static",
	[CSS_POSITION_RELATIVE] = "relative",
	[CSS_POSITION_ABSOLUTE] = "absolute",
	[CSS_POSITION_FIXED] = "fixed",
	[CSS_POSITION_STICKY] = "sticky"
};

static const char *const table_layout_texts[] = {
	[CSS_TABLE_LAYOUT_AUTO] = "auto",
	[CSS_TABLE_LAYOUT_FIXED] = "fixed"
};

static const char *const text_align_texts[] = {
	[CSS_TEXT_ALIGN_LEFT] = "left",
	[CSS_TEXT_ALIGN_RIGHT] = "right",
	[CSS_TEXT_ALIGN_CENTER] = "center",
	[CSS_TEXT_ALIGN_JUSTIFY] = "justify",
	[CSS_TEXT_ALIGN_DEFAULT] = "start",
	[CSS_TEXT_ALIGN_LIBCSS_LEFT] = "-webkit-left",
	[CSS_TEXT_ALIGN_LIBCSS_CENTER] = "-webkit-center",
	[CSS_TEXT_ALIGN_LIBCSS_RIGHT] = "-webkit-right"
};

static const char *const text_transform_texts[] = {
	[CSS_TEXT_TRANSFORM_CAPITALIZE] = "capitalize",
	[CSS_TEXT_TRANSFORM_UPPERCASE] = "uppercase",
	[CSS_TEXT_TRANSFORM_LOWERCASE] = "lowercase",
	[CSS_TEXT_TRANSFORM_NONE] = "none"
};

static const char *const unicode_bidi_texts[] = {
	[CSS_UNICODE_BIDI_NORMAL] = "normal",
	[CSS_UNICODE_BIDI_EMBED] = "embed",
	[CSS_UNICODE_BIDI_BIDI_OVERRIDE] = "bidi-override"
};

static const char *const visibility_texts[] = {
	[CSS_VISIBILITY_VISIBLE] = "visible",
	[CSS_VISIBILITY_HIDDEN] = "hidden",
	[CSS_VISIBILITY_COLLAPSE] = "collapse"
};

static const char *const white_space_texts[] = {
	[CSS_WHITE_SPACE_NORMAL] = "normal",
	[CSS_WHITE_SPACE_PRE] = "pre",
	[CSS_WHITE_SPACE_NOWRAP] = "nowrap",
	[CSS_WHITE_SPACE_PRE_WRAP] = "pre-wrap",
	[CSS_WHITE_SPACE_PRE_LINE] = "pre-line"
};

static const char *const writing_mode_texts[] = {
	[CSS_WRITING_MODE_HORIZONTAL_TB] = "horizontal-tb",
	[CSS_WRITING_MODE_VERTICAL_RL] = "vertical-rl",
	[CSS_WRITING_MODE_VERTICAL_LR] = "vertical-lr"
};

static const char *const display_texts[] = {
	[CSS_DISPLAY_INLINE] = "inline",
	[CSS_DISPLAY_BLOCK] = "block",
	[CSS_DISPLAY_LIST_ITEM] = "list-item",
	[CSS_DISPLAY_RUN_IN] = "run-in",
	[CSS_DISPLAY_INLINE_BLOCK] = "inline-block",
	[CSS_DISPLAY_TABLE] = "table",
	[CSS_DISPLAY_INLINE_TABLE] = "inline-table",
	[CSS_DISPLAY_TABLE_ROW_GROUP] = "table-row-group",
	[CSS_DISPLAY_TABLE_HEADER_GROUP] = "table-header-group",
	[CSS_DISPLAY_TABLE_FOOTER_GROUP] = "table-footer-group",
	[CSS_DISPLAY_TABLE_ROW] = "table-row",
	[CSS_DISPLAY_TABLE_COLUMN_GROUP] = "table-column-group",
	[CSS_DISPLAY_TABLE_COLUMN] = "table-column",
	[CSS_DISPLAY_TABLE_CELL] = "table-cell",
	[CSS_DISPLAY_TABLE_CAPTION] = "table-caption",
	[CSS_DISPLAY_NONE] = "none",
	[CSS_DISPLAY_FLEX] = "flex",
	[CSS_DISPLAY_INLINE_FLEX] = "inline-flex",
	[CSS_DISPLAY_GRID] = "grid",
	[CSS_DISPLAY_INLINE_GRID] = "inline-grid"
};

static const char *const cursor_texts[] = {
	[CSS_CURSOR_AUTO] = "auto",
	[CSS_CURSOR_CROSSHAIR] = "crosshair",
	[CSS_CURSOR_DEFAULT] = "default",
	[CSS_CURSOR_POINTER] = "pointer",
	[CSS_CURSOR_MOVE] = "move",
	[CSS_CURSOR_E_RESIZE] = "e-resize",
	[CSS_CURSOR_NE_RESIZE] = "ne-resize",
	[CSS_CURSOR_NW_RESIZE] = "nw-resize",
	[CSS_CURSOR_N_RESIZE] = "n-resize",
	[CSS_CURSOR_SE_RESIZE] = "se-resize",
	[CSS_CURSOR_SW_RESIZE] = "sw-resize",
	[CSS_CURSOR_S_RESIZE] = "s-resize",
	[CSS_CURSOR_W_RESIZE] = "w-resize",
	[CSS_CURSOR_TEXT] = "text",
	[CSS_CURSOR_WAIT] = "wait",
	[CSS_CURSOR_HELP] = "help",
	[CSS_CURSOR_PROGRESS] = "progress"
};

static const char *const align_texts[] = {
	[CSS_VERTICAL_ALIGN_BASELINE] = "baseline",
	[CSS_VERTICAL_ALIGN_SUB] = "sub",
	[CSS_VERTICAL_ALIGN_SUPER] = "super",
	[CSS_VERTICAL_ALIGN_TOP] = "top",
	[CSS_VERTICAL_ALIGN_TEXT_TOP] = "text-top",
	[CSS_VERTICAL_ALIGN_MIDDLE] = "middle",
	[CSS_VERTICAL_ALIGN_BOTTOM] = "bottom",
	[CSS_VERTICAL_ALIGN_TEXT_BOTTOM] = "text-bottom"
};

/** Property whose value is one of some words */
typedef struct {
	const char *name;
	uint8_t (*get)(const css_computed_style *);
	const char *const *texts;
	size_t count;
} words_t;

#define WORDS(name, get, texts) \
	{ name, css_computed_##get, texts, sizeof(texts) / sizeof(texts[0]) }

static const words_t words[] = {
	WORDS("align-content", align_content,
			align_content_texts),
	WORDS("align-items", align_items,
			align_items_texts),
	WORDS("align-self", align_self,
			align_self_texts),
	WORDS("justify-content", justify_content,
			justify_content_texts),
	WORDS("background-attachment", background_attachment,
			background_attachment_texts),
	WORDS("background-repeat", background_repeat,
			background_repeat_texts),
	WORDS("border-collapse", border_collapse,
			border_collapse_texts),
	WORDS("border-top-style", border_top_style,
			border_style_texts),
	WORDS("border-right-style", border_right_style,
			border_style_texts),
	WORDS("border-bottom-style", border_bottom_style,
			border_style_texts),
	WORDS("border-left-style", border_left_style,
			border_style_texts),
	WORDS("outline-style", outline_style,
			border_style_texts),
	WORDS("column-rule-style", column_rule_style,
			border_style_texts),
	WORDS("box-sizing", box_sizing,
			box_sizing_texts),
	WORDS("break-after", break_after,
			break_after_texts),
	WORDS("break-before", break_before,
			break_after_texts),
	WORDS("break-inside", break_inside,
			break_after_texts),
	WORDS("page-break-after", page_break_after,
			break_after_texts),
	WORDS("page-break-before", page_break_before,
			break_after_texts),
	WORDS("page-break-inside", page_break_inside,
			break_after_texts),
	WORDS("caption-side", caption_side,
			caption_side_texts),
	WORDS("clear", clear,
			clear_texts),
	WORDS("column-fill", column_fill,
			column_fill_texts),
	WORDS("column-span", column_span,
			column_span_texts),
	WORDS("direction", direction,
			direction_texts),
	WORDS("empty-cells", empty_cells,
			empty_cells_texts),
	WORDS("flex-direction", flex_direction,
			flex_direction_texts),
	WORDS("flex-wrap", flex_wrap,
			flex_wrap_texts),
	WORDS("float", float,
			float_texts),
	WORDS("font-style", font_style,
			font_style_texts),
	WORDS("font-variant", font_variant,
			font_variant_texts),
	WORDS("font-weight", font_weight,
			font_weight_texts),
	WORDS("list-style-position", list_style_position,
			list_style_position_texts),
	WORDS("list-style-type", list_style_type,
			list_style_type_texts),
	WORDS("overflow-x", overflow_x,
			overflow_texts),
	WORDS("overflow-y", overflow_y,
			overflow_texts),
	WORDS("pointer-events", pointer_events,
			pointer_events_texts),
	WORDS("position", position,
			position_texts),
	WORDS("table-layout", table_layout,
			table_layout_texts),
	WORDS("text-align", text_align,
			text_align_texts),
	WORDS("text-transform", text_transform,
			text_transform_texts),
	WORDS("unicode-bidi", unicode_bidi,
			unicode_bidi_texts),
	WORDS("visibility", visibility,
			visibility_texts),
	WORDS("white-space", white_space,
			white_space_texts),
	WORDS("writing-mode", writing_mode,
			writing_mode_texts)
};

/** What is needed to write lengths */
typedef struct {
	html_content *html;
	const css_computed_style *style;
} context_t;


/** Write a number with as many digits as it needs. */
static void number_text(char *text, size_t size, css_fixed value)
{
	double n = value / 1024.0;

	for (int digits = 0; digits <= 4; digits++) {
		snprintf(text, size, "%.*f", digits, n);
		if (fabs(strtod(text, NULL) - n) <= 0.5 / 1024) {
			break;
		}
	}
	if (strcmp(text, "-0") == 0) {
		strcpy(text, "0");
	}
}


static char *number(css_fixed value)
{
	char text[32];

	number_text(text, sizeof(text), value);

	return strdup(text);
}


static char *integer(int value)
{
	char text[24];

	snprintf(text, sizeof(text), "%d", value);

	return strdup(text);
}


static char *pixels(int value)
{
	char text[24];

	snprintf(text, sizeof(text), "%dpx", value);

	return strdup(text);
}


/** Write a length in pixels, percents stay as they are. */
static void length_text(const context_t *c, char *text, size_t size,
		css_fixed length, css_unit unit)
{
	size_t used;

	if (unit != CSS_UNIT_PCT) {
		length = css_unit_len2css_px(c->style, &c->html->unit_len_ctx,
				length, unit);
	}
	number_text(text, size, length);
	used = strlen(text);
	snprintf(text + used, size - used, "%s",
			unit == CSS_UNIT_PCT ? "%" : "px");
}


static char *length(const context_t *c, css_fixed value, css_unit unit)
{
	char text[40];

	if (unit == CSS_UNIT_CALC) {
		return NULL;
	}
	length_text(c, text, sizeof(text), value, unit);

	return strdup(text);
}


static char *color_text(css_color color)
{
	unsigned a = color >> 24;
	char text[48];
	double alpha;

	if (a == 0xff) {
		snprintf(text, sizeof(text), "rgb(%u, %u, %u)",
				(unsigned) (color >> 16 & 0xff),
				(unsigned) (color >> 8 & 0xff),
				(unsigned) (color & 0xff));
	} else {
		/* Two digits, or three if they are not exact enough */
		alpha = round(a / 2.55) / 100;
		if ((unsigned) round(alpha * 255) != a) {
			alpha = round(a / 0.255) / 1000;
		}
		snprintf(text, sizeof(text), "rgba(%u, %u, %u, %g)",
				(unsigned) (color >> 16 & 0xff),
				(unsigned) (color >> 8 & 0xff),
				(unsigned) (color & 0xff), alpha);
	}

	return strdup(text);
}


/** Get a side from the end of a name. */
static int side_of(const char *name)
{
	if (strstr(name, "top") != NULL) {
		return TOP;
	} else if (strstr(name, "right") != NULL) {
		return RIGHT;
	} else if (strstr(name, "bottom") != NULL) {
		return BOTTOM;
	}

	return LEFT;
}


typedef uint8_t (*length_get_t)(const css_computed_style *, css_fixed *,
		css_unit *);

/** Property with a length, or a word if it has none */
typedef struct {
	const char *name;
	length_get_t get;
	uint8_t set;
	const char *other;
} length_t;

static const length_t lengths[] = {
	{ "width", css_computed_width, CSS_WIDTH_SET, "auto" },
	{ "height", css_computed_height, CSS_HEIGHT_SET, "auto" },
	{ "min-width", css_computed_min_width, CSS_MIN_WIDTH_SET, "auto" },
	{ "min-height", css_computed_min_height, CSS_MIN_HEIGHT_SET, "auto" },
	{ "max-width", css_computed_max_width, CSS_MAX_WIDTH_SET, "none" },
	{ "max-height", css_computed_max_height, CSS_MAX_HEIGHT_SET, "none" },
	{ "top", css_computed_top, CSS_TOP_SET, "auto" },
	{ "right", css_computed_right, CSS_RIGHT_SET, "auto" },
	{ "bottom", css_computed_bottom, CSS_BOTTOM_SET, "auto" },
	{ "left", css_computed_left, CSS_LEFT_SET, "auto" },
	{ "margin-top", css_computed_margin_top, CSS_MARGIN_SET, "auto" },
	{ "margin-right", css_computed_margin_right, CSS_MARGIN_SET, "auto" },
	{ "margin-bottom", css_computed_margin_bottom, CSS_MARGIN_SET,
			"auto" },
	{ "margin-left", css_computed_margin_left, CSS_MARGIN_SET, "auto" },
	{ "padding-top", css_computed_padding_top, CSS_PADDING_SET, "0px" },
	{ "padding-right", css_computed_padding_right, CSS_PADDING_SET,
			"0px" },
	{ "padding-bottom", css_computed_padding_bottom, CSS_PADDING_SET,
			"0px" },
	{ "padding-left", css_computed_padding_left, CSS_PADDING_SET, "0px" },
	{ "flex-basis", css_computed_flex_basis, CSS_FLEX_BASIS_SET, "auto" },
	{ "text-indent", css_computed_text_indent, CSS_TEXT_INDENT_SET,
			"0px" },
	{ "letter-spacing", css_computed_letter_spacing,
			CSS_LETTER_SPACING_SET, "normal" },
	{ "word-spacing", css_computed_word_spacing, CSS_WORD_SPACING_SET,
			"0px" },
	{ "column-gap", css_computed_column_gap, CSS_COLUMN_GAP_SET,
			"normal" },
	{ "row-gap", css_computed_row_gap, CSS_COLUMN_GAP_SET, "normal" },
	{ "column-width", css_computed_column_width, CSS_COLUMN_WIDTH_SET,
			"auto" }
};


/** Get a size which the layout has given to a box. */
static char *used_length(const css_computed_style *style, struct box *box,
		const char *name)
{
	bool outside = css_computed_box_sizing(style) ==
			CSS_BOX_SIZING_BORDER_BOX;
	int z;

	/* Texts in lines have no size of their own */
	if (box->type == BOX_INLINE) {
		return NULL;
	}
	if (strcmp(name, "width") == 0 && box->width != UNKNOWN_WIDTH) {
		z = box->width;
		if (outside) {
			z += box->padding[LEFT] + box->padding[RIGHT] +
					box->border[LEFT].width +
					box->border[RIGHT].width;
		}
		return pixels(z);
	}
	if (strcmp(name, "height") == 0 && box->height != AUTO) {
		z = box->height;
		if (outside) {
			z += box->padding[TOP] + box->padding[BOTTOM] +
					box->border[TOP].width +
					box->border[BOTTOM].width;
		}
		return pixels(z);
	}
	if (strncmp(name, "margin-", 7) == 0) {
		z = box->margin[side_of(name)];
		return z == AUTO ? NULL : pixels(z);
	}
	if (strncmp(name, "padding-", 8) == 0) {
		return pixels(box->padding[side_of(name)]);
	}

	return NULL;
}


static char *font_family(const css_computed_style *style)
{
	static const char *const families[] = {
		[CSS_FONT_FAMILY_SERIF] = "serif",
		[CSS_FONT_FAMILY_SANS_SERIF] = "sans-serif",
		[CSS_FONT_FAMILY_CURSIVE] = "cursive",
		[CSS_FONT_FAMILY_FANTASY] = "fantasy",
		[CSS_FONT_FAMILY_MONOSPACE] = "monospace"
	};
	lwc_string **names = NULL;
	uint8_t type = css_computed_font_family(style, &names);
	const char *last = type < sizeof(families) / sizeof(families[0]) ?
			families[type] : NULL;
	size_t size = 32;
	char *text;

	for (lwc_string **n = names; n != NULL && *n != NULL; n++) {
		size += lwc_string_length(*n) + 4;
	}
	text = calloc(1, size);
	if (text == NULL) {
		return NULL;
	}
	for (lwc_string **n = names; n != NULL && *n != NULL; n++) {
		const char *s = lwc_string_data(*n);
		/* Names with other characters need quotes */
		bool simple = strspn(s, "abcdefghijklmnopqrstuvwxyz"
				"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") ==
				strlen(s) && (*s < '0' || *s > '9');

		snprintf(text + strlen(text), size - strlen(text),
				simple ? "%s%s" : "%s\"%s\"",
				n == names ? "" : ", ", s);
	}
	if (last != NULL) {
		snprintf(text + strlen(text), size - strlen(text), "%s%s",
				*text == '\0' ? "" : ", ", last);
	}

	return text;
}


/** Write two lengths, or one if they are equal and both is false. */
static char *two_lengths(const context_t *c, css_fixed a, css_unit ua,
		css_fixed b, css_unit ub, bool both)
{
	char first[40], second[40], text[84];

	if (ua == CSS_UNIT_CALC || ub == CSS_UNIT_CALC) {
		return NULL;
	}
	length_text(c, first, sizeof(first), a, ua);
	length_text(c, second, sizeof(second), b, ub);
	if (!both && strcmp(first, second) == 0) {
		return strdup(first);
	}
	snprintf(text, sizeof(text), "%s %s", first, second);

	return strdup(text);
}


/** Write the address of a picture. */
static char *picture(lwc_string *url)
{
	size_t size;
	char *text;

	if (url == NULL) {
		return strdup("none");
	}
	if (strncmp(lwc_string_data(url), "gradient:", 9) == 0) {
		/* It is not kept in the form of the style sheet */
		return NULL;
	}
	size = lwc_string_length(url) + 8;
	text = malloc(size);
	if (text != NULL) {
		snprintf(text, size, "url(\"%s\")", lwc_string_data(url));
	}

	return text;
}


static char *clip(const context_t *c)
{
	css_computed_clip_rect r;
	char part[4][40], text[180];

	if (css_computed_clip(c->style, &r) != CSS_CLIP_RECT) {
		return strdup("auto");
	}
	for (int i = 0; i < 4; i++) {
		css_fixed v = i == 0 ? r.top : i == 1 ? r.right : i == 2 ?
				r.bottom : r.left;
		css_unit u = i == 0 ? r.tunit : i == 1 ? r.runit : i == 2 ?
				r.bunit : r.lunit;
		bool is_auto = i == 0 ? r.top_auto : i == 1 ? r.right_auto :
				i == 2 ? r.bottom_auto : r.left_auto;

		if (is_auto) {
			strcpy(part[i], "auto");
		} else {
			length_text(c, part[i], sizeof(part[i]), v, u);
		}
	}
	snprintf(text, sizeof(text), "rect(%s, %s, %s, %s)", part[0], part[1],
			part[2], part[3]);

	return strdup(text);
}


static char *background_size(const context_t *c)
{
	css_fixed w = 0, h = 0;
	css_unit wu = CSS_UNIT_PX, hu = CSS_UNIT_PX;
	char first[40] = "auto", second[40] = "auto", text[84];
	uint8_t type = css_computed_background_size(c->style, &w, &wu, &h,
			&hu);

	switch (type) {
	case CSS_BACKGROUND_SIZE_COVER:
		return strdup("cover");
	case CSS_BACKGROUND_SIZE_CONTAIN:
		return strdup("contain");
	case CSS_BACKGROUND_SIZE_SET_W:
	case CSS_BACKGROUND_SIZE_SET_H:
	case CSS_BACKGROUND_SIZE_SET_WH:
		break;
	default:
		return strdup("auto");
	}
	if (wu == CSS_UNIT_CALC || hu == CSS_UNIT_CALC) {
		return NULL;
	}
	if (type != CSS_BACKGROUND_SIZE_SET_H) {
		length_text(c, first, sizeof(first), w, wu);
	}
	if (type == CSS_BACKGROUND_SIZE_SET_W) {
		return strdup(first);
	}
	length_text(c, second, sizeof(second), h, hu);
	snprintf(text, sizeof(text), "%s %s", first, second);

	return strdup(text);
}


static char *transform(const context_t *c, struct box *box)
{
	css_fixed v[2] = { 0, 0 }, scale[2] = { INTTOFIX(1), INTTOFIX(1) };
	css_unit u[2] = { CSS_UNIT_PX, CSS_UNIT_PX };
	char part[4][32], text[150];

	if (css_computed_transform(c->style, &v[0], &u[0], &v[1], &u[1],
			&scale[0], &scale[1]) != CSS_TRANSFORM_SET) {
		return strdup("none");
	}
	for (int i = 0; i < 2; i++) {
		if (u[i] == CSS_UNIT_CALC) {
			return NULL;
		}
		if (u[i] == CSS_UNIT_PCT) {
			int size = box == NULL ? 0 : i == 0 ? box->width +
					box->padding[LEFT] +
					box->padding[RIGHT] : box->height +
					box->padding[TOP] +
					box->padding[BOTTOM];

			v[i] = (int64_t) v[i] * size / 100;
		} else {
			v[i] = css_unit_len2css_px(c->style,
					&c->html->unit_len_ctx, v[i], u[i]);
		}
		number_text(part[i], sizeof(part[i]), scale[i]);
		number_text(part[i + 2], sizeof(part[i + 2]), v[i]);
	}
	snprintf(text, sizeof(text), "matrix(%s, 0, 0, %s, %s, %s)", part[0],
			part[1], part[2], part[3]);

	return strdup(text);
}


/** Write lines under, over and through a text. */
static char *decoration(const css_computed_style *style)
{
	uint8_t lines = css_computed_text_decoration(style);
	char text[60] = "";

	if (lines == CSS_TEXT_DECORATION_NONE || lines == 0) {
		return strdup("none");
	}
	if ((lines & CSS_TEXT_DECORATION_UNDERLINE) != 0) {
		strcat(text, " underline");
	}
	if ((lines & CSS_TEXT_DECORATION_OVERLINE) != 0) {
		strcat(text, " overline");
	}
	if ((lines & CSS_TEXT_DECORATION_LINE_THROUGH) != 0) {
		strcat(text, " line-through");
	}

	return strdup(text[0] == ' ' ? text + 1 : "none");
}


/** Write widths, styles and colors of borders and of the outline. */
static char *border(const context_t *c, struct box *box, const char *name)
{
	const css_computed_style *style = c->style;
	css_color color = 0;
	css_fixed w = 0;
	css_unit u = CSS_UNIT_PX;
	int side = side_of(name);

	if (strstr(name, "-color") != NULL) {
		uint8_t type;

		if (strncmp(name, "outline", 7) == 0) {
			type = css_computed_outline_color(style, &color);
			if (type != CSS_OUTLINE_COLOR_COLOR) {
				(void) css_computed_color(style, &color);
			}
			return color_text(color);
		}
		if (strncmp(name, "column", 6) == 0) {
			type = css_computed_column_rule_color(style, &color);
		} else {
			type = side == TOP ?
				css_computed_border_top_color(style, &color) :
				side == RIGHT ? css_computed_border_right_color(
				style, &color) : side == BOTTOM ?
				css_computed_border_bottom_color(style,
				&color) : css_computed_border_left_color(style,
				&color);
		}
		if (type != CSS_BORDER_COLOR_COLOR) {
			(void) css_computed_color(style, &color);
		}
		return color_text(color);
	}
	if (strstr(name, "-radius") != NULL) {
		lwc_string *text = NULL;
		int corner = strstr(name, "top-left") != NULL ? 0 :
				strstr(name, "top-right") != NULL ? 1 :
				strstr(name, "bottom-right") != NULL ? 2 : 3;
		double v[2];
		char unit[2], part[2][40], out[84];
		int i = 0;
		const char *s;

		(void) css_computed_corner(style, corner, &text);
		if (text == NULL) {
			return strdup("0px");
		}
		for (s = lwc_string_data(text); i < 2; i++) {
			char *end;

			v[i] = strtod(s, &end);
			if (end == s || *end == '\0') {
				break;
			}
			unit[i] = *end;
			s = end + 1;
			length_text(c, part[i], sizeof(part[i]),
				FLTTOFIX(v[i]), unit[i] == '%' ? CSS_UNIT_PCT :
				unit[i] == 'e' ? CSS_UNIT_EM : unit[i] == 'r' ?
				CSS_UNIT_REM : CSS_UNIT_PX);
		}
		if (i < 2) {
			return NULL;
		}
		if (strcmp(part[0], part[1]) == 0) {
			return strdup(part[0]);
		}
		snprintf(out, sizeof(out), "%s %s", part[0], part[1]);
		return strdup(out);
	}
	if (strstr(name, "-width") == NULL) {
		return NULL;
	}
	if (strncmp(name, "outline", 7) == 0) {
		uint8_t line = css_computed_outline_style(style);

		if (line == CSS_OUTLINE_STYLE_NONE) {
			return strdup("0px");
		}
		(void) css_computed_outline_width(style, &w, &u);
		return length(c, w, u);
	}
	if (strncmp(name, "column", 6) == 0) {
		if (css_computed_column_rule_style(style) <=
				CSS_BORDER_STYLE_HIDDEN) {
			return strdup("0px");
		}
		(void) css_computed_column_rule_width(style, &w, &u);
		return length(c, w, u);
	}
	if (box != NULL && box->type != BOX_INLINE) {
		return pixels(box->border[side].width);
	}
	switch (side) {
	case TOP:
		u = css_computed_border_top_style(style);
		break;
	case RIGHT:
		u = css_computed_border_right_style(style);
		break;
	case BOTTOM:
		u = css_computed_border_bottom_style(style);
		break;
	default:
		u = css_computed_border_left_style(style);
		break;
	}
	if ((uint8_t) u <= CSS_BORDER_STYLE_HIDDEN) {
		return strdup("0px");
	}
	u = CSS_UNIT_PX;
	(void) (side == TOP ? css_computed_border_top_width(style, &w, &u) :
		side == RIGHT ? css_computed_border_right_width(style, &w, &u) :
		side == BOTTOM ? css_computed_border_bottom_width(style, &w,
		&u) : css_computed_border_left_width(style, &w, &u));

	return length(c, w, u);
}


/* exported function documented in binding.h */
char *js_style_text(html_content *html, const css_computed_style *style,
		struct box *box, bool root, const char *name)
{
	const context_t c = { html, style };
	css_color color = 0;
	css_fixed v = 0, v2 = 0;
	css_unit u = CSS_UNIT_PX, u2 = CSS_UNIT_PX;
	lwc_string *string = NULL;
	lwc_string **strings = NULL;
	int32_t n = 0;
	uint8_t type;

	/* Changes of styles happen at once */
	if (strcmp(name, "transition-duration") == 0 ||
	    strcmp(name, "transition-delay") == 0 ||
	    strcmp(name, "animation-duration") == 0 ||
	    strcmp(name, "animation-delay") == 0) {
		return strdup("0s");
	}
	if (strcmp(name, "animation-name") == 0) {
		return strdup("none");
	}

	for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
		if (strcmp(name, words[i].name) == 0) {
			type = words[i].get(style);
			if (type >= words[i].count ||
					words[i].texts[type] == NULL) {
				return NULL;
			}
			return strdup(words[i].texts[type]);
		}
	}
	for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
		char *text = NULL;

		if (strcmp(name, lengths[i].name) != 0) {
			continue;
		}
		if (box != NULL) {
			text = used_length(style, box, name);
		}
		if (text != NULL) {
			return text;
		}
		if (lengths[i].get(style, &v, &u) != lengths[i].set) {
			return strdup(lengths[i].other);
		}
		return length(&c, v, u);
	}
	if (strncmp(name, "border-", 7) == 0 ||
			strncmp(name, "outline-", 8) == 0 ||
			strncmp(name, "column-rule-", 12) == 0) {
		char *text = border(&c, box, name);

		if (text != NULL) {
			return text;
		}
	}

	if (strcmp(name, "display") == 0) {
		type = css_computed_display(style, root);
		return type < sizeof(display_texts) / sizeof(display_texts[0])
				&& display_texts[type] != NULL ?
				strdup(display_texts[type]) : NULL;
	} else if (strcmp(name, "color") == 0) {
		(void) css_computed_color(style, &color);
		return color_text(color);
	} else if (strcmp(name, "background-color") == 0) {
		if (css_computed_background_color(style, &color) ==
				CSS_BACKGROUND_COLOR_CURRENT_COLOR) {
			(void) css_computed_color(style, &color);
		}
		return color_text(color);
	} else if (strcmp(name, "background-image") == 0) {
		(void) css_computed_background_image(style, &string);
		return picture(string);
	} else if (strcmp(name, "list-style-image") == 0) {
		(void) css_computed_list_style_image(style, &string);
		return picture(string);
	} else if (strcmp(name, "background-position") == 0) {
		(void) css_computed_background_position(style, &v, &u, &v2,
				&u2);
		return two_lengths(&c, v, u, v2, u2, true);
	} else if (strcmp(name, "background-size") == 0) {
		return background_size(&c);
	} else if (strcmp(name, "border-spacing") == 0) {
		(void) css_computed_border_spacing(style, &v, &u, &v2, &u2);
		return two_lengths(&c, v, u, v2, u2, false);
	} else if (strcmp(name, "opacity") == 0) {
		if (css_computed_opacity(style, &v) != CSS_OPACITY_SET) {
			v = INTTOFIX(1);
		}
		return number(v < 0 ? 0 : v > INTTOFIX(1) ? INTTOFIX(1) : v);
	} else if (strcmp(name, "fill-opacity") == 0) {
		return number(css_computed_fill_opacity(style, &v) ==
				CSS_FILL_OPACITY_SET ? v : INTTOFIX(1));
	} else if (strcmp(name, "stroke-opacity") == 0) {
		return number(css_computed_stroke_opacity(style, &v) ==
				CSS_STROKE_OPACITY_SET ? v : INTTOFIX(1));
	} else if (strcmp(name, "flex-grow") == 0) {
		return number(css_computed_flex_grow(style, &v) ==
				CSS_FLEX_GROW_SET ? v : 0);
	} else if (strcmp(name, "flex-shrink") == 0) {
		return number(css_computed_flex_shrink(style, &v) ==
				CSS_FLEX_SHRINK_SET ? v : INTTOFIX(1));
	} else if (strcmp(name, "order") == 0) {
		(void) css_computed_order(style, &n);
		return integer(n);
	} else if (strcmp(name, "orphans") == 0) {
		(void) css_computed_orphans(style, &n);
		return integer(n);
	} else if (strcmp(name, "widows") == 0) {
		(void) css_computed_widows(style, &n);
		return integer(n);
	} else if (strcmp(name, "column-count") == 0) {
		return css_computed_column_count(style, &n) ==
				CSS_COLUMN_COUNT_SET ? integer(n) :
				strdup("auto");
	} else if (strcmp(name, "z-index") == 0) {
		return css_computed_z_index(style, &n) == CSS_Z_INDEX_SET ?
				integer(n) : strdup("auto");
	} else if (strcmp(name, "font-size") == 0) {
		(void) css_computed_font_size(style, &v, &u);
		return length(&c, v, u);
	} else if (strcmp(name, "font-family") == 0) {
		return font_family(style);
	} else if (strcmp(name, "line-height") == 0) {
		type = css_computed_line_height(style, &v, &u);
		if (type == CSS_LINE_HEIGHT_NORMAL) {
			return strdup("normal");
		}
		if (type == CSS_LINE_HEIGHT_NUMBER) {
			u = CSS_UNIT_EM;
		} else if (u == CSS_UNIT_PCT) {
			v /= 100;
			u = CSS_UNIT_EM;
		}
		return length(&c, v, u);
	} else if (strcmp(name, "vertical-align") == 0) {
		type = css_computed_vertical_align(style, &v, &u);
		if (type == CSS_VERTICAL_ALIGN_SET) {
			return length(&c, v, u);
		}
		return type < sizeof(align_texts) / sizeof(align_texts[0]) &&
				align_texts[type] != NULL ?
				strdup(align_texts[type]) : NULL;
	} else if (strcmp(name, "cursor") == 0) {
		type = css_computed_cursor(style, &strings);
		return type < sizeof(cursor_texts) / sizeof(cursor_texts[0])
				&& cursor_texts[type] != NULL ?
				strdup(cursor_texts[type]) : NULL;
	} else if (strcmp(name, "object-fit") == 0) {
		(void) css_computed_object_fit(style, &string);
		return strdup(string == NULL ? "fill" :
				lwc_string_data(string));
	} else if (strcmp(name, "clip") == 0) {
		return clip(&c);
	} else if (strcmp(name, "transform") == 0) {
		return transform(&c, box);
	} else if (strcmp(name, "text-decoration") == 0) {
		return decoration(style);
	} else if (strcmp(name, "box-shadow") == 0) {
		(void) css_computed_box_shadow(style, &string);
		return string == NULL ? strdup("none") : NULL;
	}

	return NULL;
}
