/**
 * @file Glyphs of TrueType fonts for HelenOS libraries and applications
 *
 * Only the interface is new, the rasterizer is in text.c.
 */
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include <toaru/graphics.h>
#include <toaru/text.h>
#include <toaru/frame.h>

#define BUCKETS 256

struct entry {
	struct entry * next;
	uint32_t codepoint;
	float size;
	int found;
	struct toaru_glyph glyph;
};

static const char * paths[toaru_font_count] = {
	[toaru_font_sans] = "/usr/share/fonts/default/sans-serif",
	[toaru_font_mono] = "/usr/share/fonts/default/monospace",
};

static struct TT_Font * fonts[toaru_font_count];
static int tried[toaru_font_count];
static struct entry * cache[toaru_font_count][BUCKETS];

static void rasterize(struct TT_Font * font, unsigned int index, struct entry * e) {
	struct toaru_glyph * g = &e->glyph;
	tt_set_size(font, e->size);
	g->advance = (int)(tt_glyph_width(font, index) + 0.5f);

	sprite_t * s = tt_bake_glyph(font, index, rgb(255,255,255), &g->x, &g->y, 0.0);
	if (!s) return; /* Space */

	uint8_t * cov = malloc(s->width * s->height);
	if (cov) {
		for (int i = 0; i < s->width * s->height; ++i) cov[i] = s->bitmap[i] >> 24;
		g->width = s->width;
		g->height = s->height;
		g->coverage = cov;
	}
	sprite_free(s);
}

const struct toaru_glyph * toaru_glyph_get(int font, float size, uint32_t codepoint) {
	struct entry ** bucket = &cache[font][codepoint % BUCKETS];
	for (struct entry * e = *bucket; e; e = e->next) {
		if (e->codepoint == codepoint && e->size == size) return e->found ? &e->glyph : NULL;
	}

	if (!tried[font]) {
		tried[font] = 1;
		fonts[font] = tt_font_from_file_mem(paths[font]);
	}
	if (!fonts[font]) return NULL;

	struct entry * e = calloc(1, sizeof(struct entry));
	if (!e) return NULL;
	e->codepoint = codepoint;
	e->size = size;

	int index = tt_glyph_for_codepoint(fonts[font], codepoint);
	if (index > 0) {
		e->found = 1;
		rasterize(fonts[font], index, e);
	}

	e->next = *bucket;
	*bucket = e;
	return e->found ? &e->glyph : NULL;
}
