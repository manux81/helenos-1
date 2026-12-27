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

/** @addtogroup libpdf
 * @{
 */
/**
 * @file Functions and color spaces
 */

#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/font.h"

enum {
	max_stack = 100,
	max_code = 4000,
	max_nested = 8
};

typedef enum {
	func_sampled = 0,
	func_exponential = 2,
	func_stitching = 3,
	func_program = 4,
	/** More functions with one output */
	func_array = 100
} func_type_t;

typedef enum {
	op_push,
	op_abs,
	op_add,
	op_and,
	op_atan,
	op_bitshift,
	op_ceiling,
	op_copy,
	op_cos,
	op_cvi,
	op_cvr,
	op_div,
	op_dup,
	op_eq,
	op_exch,
	op_exp,
	op_floor,
	op_ge,
	op_gt,
	op_idiv,
	op_index,
	op_le,
	op_ln,
	op_log,
	op_lt,
	op_mod,
	op_mul,
	op_ne,
	op_neg,
	op_not,
	op_or,
	op_pop,
	op_roll,
	op_round,
	op_sin,
	op_sqrt,
	op_sub,
	op_truncate,
	op_xor,
	/** Jump if the condition is not true */
	op_jump_false,
	op_jump
} op_t;

static const char *op_names[] = {
	"", "abs", "add", "and", "atan", "bitshift", "ceiling", "copy", "cos",
	"cvi", "cvr", "div", "dup", "eq", "exch", "exp", "floor", "ge", "gt",
	"idiv", "index", "le", "ln", "log", "lt", "mod", "mul", "ne", "neg",
	"not", "or", "pop", "roll", "round", "sin", "sqrt", "sub", "truncate",
	"xor"
};

typedef struct {
	op_t op;
	/** Number or target of a jump */
	double value;
} instr_t;

struct func {
	func_type_t type;
	size_t in;
	size_t out;
	double domain[max_comps * 2];
	double range[max_comps * 2];
	bool has_range;
	/* Samples */
	double *samples;
	int size[max_comps];
	double encode[max_comps * 2];
	/* Exponential */
	double c0[max_comps];
	double c1[max_comps];
	double n;
	/* Parts */
	func_t **funcs;
	size_t nfuncs;
	double *bounds;
	/* Program */
	instr_t *code;
	size_t ncode;
};

/** Translate a program in braces. */
static bool compile(lexer_t *lex, func_t *func, int nested)
{
	/* Start and end of the last two blocks */
	size_t blocks[2] = { 0, 0 };
	int nblocks = 0;

	if (nested > max_nested)
		return false;
	while (true) {
		obj_t *obj;

		lexer_skip_space(lex);
		if (lex->pos >= lex->size)
			return false;
		if (func->ncode + 2 >= max_code)
			return false;
		if (lex->data[lex->pos] == '}') {
			lex->pos++;
			return true;
		}
		if (lex->data[lex->pos] == '{') {
			lex->pos++;
			if (nblocks == 2)
				return false;
			/* Place for a jump before and after the block */
			blocks[nblocks++] = func->ncode;
			func->code[func->ncode++].op = op_jump_false;
			if (!compile(lex, func, nested + 1))
				return false;
			func->code[func->ncode++].op = op_jump;
			continue;
		}
		obj = obj_parse(lex);
		if (obj == NULL)
			return false;
		if (is_num(obj) || obj->type == obj_bool) {
			func->code[func->ncode++] = (instr_t) { op_push,
			    obj->type == obj_bool ? (double) obj->num :
			    obj_num(obj) };
			continue;
		}
		if (obj->type != obj_word)
			return false;
		if (str_cmp(obj->str, "if") == 0 && nblocks >= 1) {
			size_t b = blocks[nblocks - 1];

			func->code[b].value = func->ncode;
			func->code[func->ncode - 1].value = func->ncode;
			nblocks = 0;
		} else if (str_cmp(obj->str, "ifelse") == 0 && nblocks == 2) {
			/* The second block continues after the first one */
			func->code[blocks[0]].value = blocks[1] + 1;
			func->code[blocks[1] - 1].value = func->ncode;
			func->code[blocks[1]].op = op_jump;
			func->code[blocks[1]].value = blocks[1] + 1;
			func->code[func->ncode - 1].value = func->ncode;
			nblocks = 0;
		} else {
			int op = op_abs;

			while (op <= op_xor &&
			    str_cmp(obj->str, op_names[op]) != 0)
				++op;
			if (op > op_xor)
				return false;
			func->code[func->ncode++].op = op;
		}
	}
}

static double to_int(double v)
{
	return v > 2147483647.0 ? 2147483647.0 : v < -2147483648.0 ?
	    -2147483648.0 : v;
}

static void run(const func_t *func, const double *in, double *out)
{
	double s[max_stack + 2] = { 0 };
	int n = 0;
	int steps = 0;

	for (size_t i = 0; i < func->in; i++)
		s[n++] = in[i];
	for (size_t pc = 0; pc < func->ncode && steps < 100000; pc++, steps++) {
		const instr_t *ins = &func->code[pc];
		double a = n > 0 ? s[n - 1] : 0;
		double b = n > 1 ? s[n - 2] : 0;
		int need = 1;

		switch (ins->op) {
		case op_push:
		case op_jump:
		case op_jump_false:
			need = 0;
			break;
		case op_add: case op_and: case op_atan: case op_bitshift:
		case op_div: case op_eq: case op_exch: case op_exp: case op_ge:
		case op_gt: case op_idiv: case op_le: case op_lt: case op_mod:
		case op_mul: case op_ne: case op_or: case op_roll: case op_sub:
		case op_xor:
			need = 2;
			break;
		default:
			break;
		}
		if (n < need)
			break;

#define BINARY(v)	do { s[n - 2] = (v); --n; } while (0)
		switch (ins->op) {
		case op_push:
			if (n < max_stack)
				s[n++] = ins->value;
			break;
		case op_jump:
			pc = (size_t) ins->value - 1;
			break;
		case op_jump_false:
			if (n > 0)
				--n;
			if (a == 0)
				pc = (size_t) ins->value - 1;
			break;
		case op_abs:
			s[n - 1] = fabs(a);
			break;
		case op_add:
			BINARY(b + a);
			break;
		case op_sub:
			BINARY(b - a);
			break;
		case op_mul:
			BINARY(b * a);
			break;
		case op_div:
			BINARY(a != 0 ? b / a : 0);
			break;
		case op_idiv:
			BINARY((int64_t) to_int(a) != 0 ? (double) ((int64_t)
			    to_int(b) / (int64_t) to_int(a)) : 0);
			break;
		case op_mod:
			BINARY((int64_t) to_int(a) != 0 ? (double) ((int64_t)
			    to_int(b) % (int64_t) to_int(a)) : 0);
			break;
		case op_and:
			BINARY((int64_t) to_int(b) & (int64_t) to_int(a));
			break;
		case op_or:
			BINARY((int64_t) to_int(b) | (int64_t) to_int(a));
			break;
		case op_xor:
			BINARY((int64_t) to_int(b) ^ (int64_t) to_int(a));
			break;
		case op_not:
			s[n - 1] = a == 0 ? 1 : a == 1 ? 0 :
			    (double) ~(int64_t) to_int(a);
			break;
		case op_bitshift:
			if (a >= 0 && a < 32)
				BINARY((double) ((int64_t) to_int(b) *
				    ((int64_t) 1 << (int) a)));
			else if (a < 0 && a > -32)
				BINARY((double) ((int64_t) to_int(b) >>
				    (int) -a));
			else
				BINARY(0);
			break;
		case op_atan:
			a = atan2(b, a) * 180 / M_PI;
			BINARY(a < 0 ? a + 360 : a);
			break;
		case op_sin:
			s[n - 1] = sin(a * M_PI / 180);
			break;
		case op_cos:
			s[n - 1] = cos(a * M_PI / 180);
			break;
		case op_exp:
			BINARY(b < 0 && a != floor(a) ? 0 : pow(b, a));
			break;
		case op_ln:
			s[n - 1] = a > 0 ? log(a) : 0;
			break;
		case op_log:
			s[n - 1] = a > 0 ? log(a) / 2.302585092994046 : 0;
			break;
		case op_sqrt:
			s[n - 1] = a > 0 ? sqrt(a) : 0;
			break;
		case op_ceiling:
			s[n - 1] = ceil(a);
			break;
		case op_floor:
			s[n - 1] = floor(a);
			break;
		case op_round:
			s[n - 1] = floor(a + 0.5);
			break;
		case op_truncate:
		case op_cvi:
			s[n - 1] = a < 0 ? ceil(a) : floor(a);
			break;
		case op_cvr:
			break;
		case op_neg:
			s[n - 1] = -a;
			break;
		case op_eq:
			BINARY(b == a);
			break;
		case op_ne:
			BINARY(b != a);
			break;
		case op_lt:
			BINARY(b < a);
			break;
		case op_le:
			BINARY(b <= a);
			break;
		case op_gt:
			BINARY(b > a);
			break;
		case op_ge:
			BINARY(b >= a);
			break;
		case op_pop:
			--n;
			break;
		case op_dup:
			if (n < max_stack)
				s[n++] = a;
			break;
		case op_exch:
			s[n - 1] = b;
			s[n - 2] = a;
			break;
		case op_copy:
			--n;
			if (a > 0 && a <= n && n + a <= max_stack) {
				for (int i = 0; i < (int) a; i++, n++)
					s[n] = s[n - (int) a];
			}
			break;
		case op_index:
			if (a >= 0 && a < n - 1)
				s[n - 1] = s[n - 2 - (int) a];
			break;
		case op_roll:
			n -= 2;
			if (b > 0 && b <= n) {
				int count = b;
				int by = ((int) to_int(a) % count + count) %
				    count;
				double t[max_stack];

				for (int i = 0; i < count; i++)
					t[(i + by) % count] =
					    s[n - count + i];
				for (int i = 0; i < count; i++)
					s[n - count + i] = t[i];
			}
			break;
		}
#undef BINARY
	}
	for (size_t i = 0; i < func->out; i++) {
		int j = n - (int) func->out + (int) i;

		out[i] = j >= 0 ? s[j] : 0;
	}
}

static bool load_samples(pdf_doc_t *doc, const obj_t *obj, func_t *func,
    pool_t *pool)
{
	int bits = dict_int(doc, obj, "BitsPerSample", 8);
	double nums[max_comps];
	double decode[max_comps * 2];
	size_t count = func->out;
	uint8_t *data;
	size_t size;
	size_t pos = 0;

	if (bits < 1 || bits > 32 || !func->has_range ||
	    get_nums(doc, dict_get(doc, obj, "Size"), nums, max_comps) <
	    func->in || func->in > 4)
		return false;
	for (size_t i = 0; i < func->in; i++) {
		if (nums[i] < 1 || nums[i] > 65536)
			return false;
		func->size[i] = nums[i];
		count *= func->size[i];
		if (count > 16 * 1024 * 1024)
			return false;
	}
	if (get_nums(doc, dict_get(doc, obj, "Encode"), func->encode,
	    max_comps * 2) < func->in * 2) {
		for (size_t i = 0; i < func->in; i++) {
			func->encode[i * 2] = 0;
			func->encode[i * 2 + 1] = func->size[i] - 1;
		}
	}
	if (get_nums(doc, dict_get(doc, obj, "Decode"), decode,
	    max_comps * 2) < func->out * 2)
		memcpy(decode, func->range, sizeof(decode));
	func->samples = pool_alloc(pool, count * sizeof(double));
	if (func->samples == NULL || stream_data(doc, obj, &data, &size) != EOK)
		return false;
	for (size_t i = 0; i < count; i++) {
		size_t c = i % func->out;
		uint64_t v = 0;

		for (int b = 0; b < bits; b++, pos++) {
			v <<= 1;
			if (pos / 8 < size)
				v |= data[pos / 8] >> (7 - pos % 8) & 1;
		}
		func->samples[i] = decode[c * 2] + (double) v *
		    (decode[c * 2 + 1] - decode[c * 2]) /
		    (double) (((uint64_t) 1 << bits) - 1);
	}
	free(data);
	return true;
}

static func_t *load_func(pdf_doc_t *doc, const obj_t *obj, pool_t *pool,
    int level)
{
	func_t *func = pool_alloc(pool, sizeof(func_t));
	size_t n;

	if (func == NULL || level > max_nested)
		return NULL;
	if (obj->type == obj_array) {
		if (obj->count == 0 || obj->count > max_comps)
			return NULL;
		func->type = func_array;
		func->nfuncs = obj->count;
		func->out = obj->count;
		func->funcs = pool_alloc(pool, obj->count * sizeof(func_t *));
		if (func->funcs == NULL)
			return NULL;
		for (size_t i = 0; i < obj->count; i++) {
			func->funcs[i] = load_func(doc, array_get(doc, obj, i),
			    pool, level + 1);
			if (func->funcs[i] == NULL)
				return NULL;
		}
		func->in = func->funcs[0]->in;
		return func;
	}
	if (!is_dict(obj))
		return NULL;

	func->type = dict_int(doc, obj, "FunctionType", -1);
	func->in = get_nums(doc, dict_get(doc, obj, "Domain"), func->domain,
	    max_comps * 2) / 2;
	n = get_nums(doc, dict_get(doc, obj, "Range"), func->range,
	    max_comps * 2) / 2;
	func->has_range = n > 0;
	func->out = n;
	if (func->in == 0)
		return NULL;

	switch (func->type) {
	case func_sampled:
		return load_samples(doc, obj, func, pool) ? func : NULL;
	case func_exponential:
		func->c1[0] = 1;
		n = get_nums(doc, dict_get(doc, obj, "C0"), func->c0,
		    max_comps);
		func->out = get_nums(doc, dict_get(doc, obj, "C1"), func->c1,
		    max_comps);
		if (func->out == 0)
			func->out = n > 0 ? n : 1;
		func->n = dict_num(doc, obj, "N", 1);
		return func;
	case func_stitching:
	{
		obj_t *list = dict_get(doc, obj, "Functions");

		n = list->type == obj_array ? list->count : 0;
		if (n == 0 || n > 4096)
			return NULL;
		func->nfuncs = n;
		func->funcs = pool_alloc(pool, n * sizeof(func_t *));
		/* Also the borders of the domain and encoding */
		func->bounds = pool_alloc(pool, (3 * n + 1) * sizeof(double));
		if (func->funcs == NULL || func->bounds == NULL)
			return NULL;
		for (size_t i = 0; i < n; i++) {
			func->funcs[i] = load_func(doc, array_get(doc, list,
			    i), pool, level + 1);
			if (func->funcs[i] == NULL)
				return NULL;
		}
		func->out = func->funcs[0]->out;
		func->bounds[0] = func->domain[0];
		if (get_nums(doc, dict_get(doc, obj, "Bounds"), func->bounds +
		    1, n - 1) < n - 1)
			return NULL;
		func->bounds[n] = func->domain[1];
		if (get_nums(doc, dict_get(doc, obj, "Encode"), func->bounds +
		    n + 1, n * 2) < n * 2)
			return NULL;
		return func;
	}
	case func_program:
	{
		uint8_t *data;
		size_t size;
		lexer_t lex = { .pool = pool };
		bool ok;

		func->code = pool_alloc(pool, max_code * sizeof(instr_t));
		if (func->code == NULL || !func->has_range ||
		    stream_data(doc, obj, &data, &size) != EOK)
			return NULL;
		lex.data = data;
		lex.size = size;
		ok = lexer_next_is(&lex, "{") && compile(&lex, func, 0);
		free(data);
		return ok ? func : NULL;
	}
	default:
		return NULL;
	}
}

/** Load function or array of functions.
 *
 * @return Function or @c NULL if it is not valid
 */
func_t *func_load(pdf_doc_t *doc, const obj_t *obj, pool_t *pool)
{
	return load_func(doc, obj, pool, 0);
}

size_t func_outputs(const func_t *func)
{
	return func->out;
}

static double limit(double v, double low, double high)
{
	return v < low ? low : v > high ? high : v;
}

static double interpolate(double v, double x0, double x1, double y0,
    double y1)
{
	return x1 == x0 ? y0 : y0 + (v - x0) * (y1 - y0) / (x1 - x0);
}

/** Compute function.
 *
 * @param inputs Arguments
 * @param count Number of the arguments, missing ones are zero
 * @param out Place for max_comps numbers
 */
void func_eval(const func_t *func, const double *inputs, size_t count,
    double *out)
{
	double in[max_comps];
	double tmp[max_comps];

	for (size_t i = 0; i < max_comps; i++)
		out[i] = 0;
	if (func->type == func_array) {
		for (size_t i = 0; i < func->nfuncs; i++) {
			func_eval(func->funcs[i], inputs, count, tmp);
			out[i] = tmp[0];
		}
		return;
	}
	for (size_t i = 0; i < func->in; i++)
		in[i] = limit(i < count ? inputs[i] : 0,
		    func->domain[i * 2], func->domain[i * 2 + 1]);

	switch (func->type) {
	case func_sampled:
	{
		int index[4];
		double part[4];

		for (size_t i = 0; i < func->in; i++) {
			double e = interpolate(in[i], func->domain[i * 2],
			    func->domain[i * 2 + 1], func->encode[i * 2],
			    func->encode[i * 2 + 1]);

			e = limit(e, 0, func->size[i] - 1);
			index[i] = e;
			part[i] = e - index[i];
		}
		for (unsigned corner = 0; corner < 1u << func->in; corner++) {
			double weight = 1;
			size_t pos = 0;
			size_t step = 1;

			for (size_t i = 0; i < func->in; i++) {
				bool upper = (corner >> i & 1) != 0;
				int j = index[i] + (upper ? 1 : 0);

				weight *= upper ? part[i] : 1 - part[i];
				if (j >= func->size[i])
					j = func->size[i] - 1;
				pos += j * step;
				step *= func->size[i];
			}
			if (weight == 0)
				continue;
			for (size_t i = 0; i < func->out; i++)
				out[i] += weight *
				    func->samples[pos * func->out + i];
		}
		break;
	}
	case func_exponential:
	{
		double p = func->n == 1 ? in[0] : in[0] <= 0 ?
		    (func->n == 0 ? 1 : 0) : pow(in[0], func->n);

		for (size_t i = 0; i < func->out; i++)
			out[i] = func->c0[i] + p * (func->c1[i] - func->c0[i]);
		break;
	}
	case func_stitching:
	{
		const double *b = func->bounds;
		const double *e = b + func->nfuncs + 1;
		size_t i = 0;

		while (i + 1 < func->nfuncs && in[0] >= b[i + 1])
			++i;
		tmp[0] = interpolate(in[0], b[i], b[i + 1], e[i * 2],
		    e[i * 2 + 1]);
		func_eval(func->funcs[i], tmp, 1, out);
		break;
	}
	case func_program:
		run(func, in, out);
		break;
	default:
		break;
	}
	for (size_t i = 0; func->has_range && i < func->out; i++)
		out[i] = limit(out[i], func->range[i * 2],
		    func->range[i * 2 + 1]);
}

static space_t device_gray = { .kind = space_gray, .comps = 1 };
static space_t device_rgb = { .kind = space_rgb, .comps = 3 };
static space_t device_cmyk = { .kind = space_cmyk, .comps = 4 };
static space_t pattern_only = { .kind = space_pattern, .comps = 0 };

/** Get device space with a number of components. */
space_t *space_device(unsigned comps)
{
	return comps == 1 ? &device_gray : comps == 4 ? &device_cmyk :
	    &device_rgb;
}

static space_t *load_space(pdf_doc_t *doc, const obj_t *obj,
    const obj_t *resources, pool_t *pool, int level)
{
	const obj_t *name = obj;
	const obj_t *param;
	space_t *space;
	const char *s;

	if (level > max_nested)
		return NULL;
	if (obj->type == obj_array)
		name = array_get(doc, obj, 0);
	if (name->type != obj_name)
		return NULL;
	s = name->str;
	if (str_cmp(s, "DeviceGray") == 0 || str_cmp(s, "G") == 0 ||
	    str_cmp(s, "CalGray") == 0)
		return &device_gray;
	if (str_cmp(s, "DeviceRGB") == 0 || str_cmp(s, "RGB") == 0 ||
	    str_cmp(s, "CalRGB") == 0)
		return &device_rgb;
	if (str_cmp(s, "DeviceCMYK") == 0 || str_cmp(s, "CMYK") == 0 ||
	    str_cmp(s, "CalCMYK") == 0)
		return &device_cmyk;
	if (obj->type != obj_array) {
		if (str_cmp(s, "Pattern") == 0)
			return &pattern_only;
		param = dict_get(doc, dict_get(doc, resources, "ColorSpace"),
		    s);
		if (param->type == obj_null || is_name(param, s))
			return NULL;
		return load_space(doc, param, resources, pool, level + 1);
	}

	param = array_get(doc, obj, 1);
	if (str_cmp(s, "ICCBased") == 0) {
		int n = dict_int(doc, param, "N", 0);
		const obj_t *alt = dict_get(doc, param, "Alternate");

		/* Profiles of these devices do not differ much */
		if (n == 3 && alt->type != obj_null) {
			space = load_space(doc, alt, resources, pool,
			    level + 1);
			if (space != NULL && space->kind == space_lab)
				return space;
		}
		return n == 1 || n == 3 || n == 4 ? space_device(n) : NULL;
	}

	space = pool_alloc(pool, sizeof(space_t));
	if (space == NULL)
		return NULL;
	if (str_cmp(s, "Lab") == 0) {
		static const double range[4] = { -100, 100, -100, 100 };

		space->kind = space_lab;
		space->comps = 3;
		if (get_nums(doc, dict_get(doc, param, "Range"), space->range,
		    4) < 4)
			memcpy(space->range, range, sizeof(range));
		if (get_nums(doc, dict_get(doc, param, "WhitePoint"),
		    space->white, 3) < 3) {
			space->white[0] = 0.9505;
			space->white[1] = 1;
			space->white[2] = 1.089;
		}
		return space;
	}
	if (str_cmp(s, "Pattern") == 0) {
		space->kind = space_pattern;
		space->base = load_space(doc, param, resources, pool,
		    level + 1);
		space->comps = space->base != NULL ? space->base->comps : 0;
		return space;
	}
	if (str_cmp(s, "Indexed") == 0 || str_cmp(s, "I") == 0) {
		const obj_t *table = array_get(doc, obj, 3);

		space->kind = space_indexed;
		space->comps = 1;
		space->base = load_space(doc, param, resources, pool,
		    level + 1);
		space->high = obj_int_value(array_get(doc, obj, 2), 0);
		if (space->base == NULL || space->high < 0 ||
		    space->base->kind == space_pattern)
			return NULL;
		if (table->type == obj_string) {
			space->table = (uint8_t *) table->str;
			space->table_size = table->len;
		} else {
			uint8_t *data;
			size_t size;

			if (stream_data(doc, table, &data, &size) != EOK)
				return NULL;
			space->table = pool_alloc(pool, size + 1);
			if (space->table != NULL) {
				memcpy(space->table, data, size);
				space->table_size = size;
			}
			free(data);
		}
		return space;
	}
	if (str_cmp(s, "Separation") == 0 || str_cmp(s, "DeviceN") == 0) {
		space->kind = space_tint;
		space->comps = param->type == obj_array ? param->count : 1;
		space->none = is_name(param, "None");
		space->base = load_space(doc, array_get(doc, obj, 2),
		    resources, pool, level + 1);
		space->tint = func_load(doc, array_get(doc, obj, 3), pool);
		if (space->base == NULL || space->tint == NULL ||
		    space->comps == 0 || space->comps > max_comps ||
		    space->base->kind == space_pattern)
			return NULL;
		return space;
	}
	return NULL;
}

/** Load color space.
 *
 * @param resources Dictionary with names of color spaces
 * @return Space or @c NULL if it is not valid
 */
space_t *space_load(pdf_doc_t *doc, const obj_t *obj, const obj_t *resources,
    pool_t *pool)
{
	return load_space(doc, obj, resources, pool, 0);
}

static uint32_t rgb_color(double r, double g, double b)
{
	return 0xff000000 |
	    (uint32_t) (limit(r, 0, 1) * 255 + 0.5) << 16 |
	    (uint32_t) (limit(g, 0, 1) * 255 + 0.5) << 8 |
	    (uint32_t) (limit(b, 0, 1) * 255 + 0.5);
}

/** Convert inks to a color of the screen.
 *
 * Colors of all combinations of inks on paper are known, others are between
 * them.
 */
uint32_t cmyk_color(double c, double m, double y, double k)
{
	/* Without black, bits are cyan, magenta and yellow */
	static const uint8_t inks[8][3] = {
		{ 255, 255, 255 }, { 0, 174, 239 }, { 236, 0, 140 },
		{ 46, 49, 146 }, { 255, 242, 0 }, { 0, 166, 81 },
		{ 237, 28, 36 }, { 54, 54, 57 }
	};
	static const uint8_t black[3] = { 35, 31, 32 };
	double rgb[3] = { 0, 0, 0 };

	c = limit(c, 0, 1);
	m = limit(m, 0, 1);
	y = limit(y, 0, 1);
	k = limit(k, 0, 1);
	for (int i = 0; i < 8; i++) {
		double w = ((i & 1) != 0 ? c : 1 - c) *
		    ((i & 2) != 0 ? m : 1 - m) * ((i & 4) != 0 ? y : 1 - y);

		for (int j = 0; w > 0 && j < 3; j++) {
			/* Black is darker with other inks */
			double b = inks[i][j] * black[j] / 255.0;

			rgb[j] += w * (inks[i][j] * (1 - k) + b * k);
		}
	}
	return rgb_color(rgb[0] / 255, rgb[1] / 255, rgb[2] / 255);
}

static double lab_part(double v)
{
	return v >= 6.0 / 29 ? v * v * v : 108.0 / 841 * (v - 4.0 / 29);
}

static double gamma_part(double v)
{
	return v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1 / 2.4) - 0.055;
}

/** Convert color for the screen.
 *
 * @return Color 0xffRRGGBB
 */
uint32_t space_color(const space_t *space, const double *v)
{
	double out[max_comps];

	switch (space->kind) {
	case space_gray:
		return rgb_color(v[0], v[0], v[0]);
	case space_rgb:
		return rgb_color(v[0], v[1], v[2]);
	case space_cmyk:
		return cmyk_color(v[0], v[1], v[2], v[3]);
	case space_lab:
	{
		double m = (v[0] + 16) / 116;
		/* White of the paper becomes white of the screen */
		double x = lab_part(m + limit(v[1], space->range[0],
		    space->range[1]) / 500) * 0.9505;
		double y = lab_part(m);
		double z = lab_part(m - limit(v[2], space->range[2],
		    space->range[3]) / 200) * 1.089;

		return rgb_color(
		    gamma_part(3.2406 * x - 1.5372 * y - 0.4986 * z),
		    gamma_part(-0.9689 * x + 1.8758 * y + 0.0415 * z),
		    gamma_part(0.0557 * x - 0.2040 * y + 1.0570 * z));
	}
	case space_indexed:
	{
		const space_t *base = space->base;
		size_t index = limit(v[0], 0, space->high);

		for (size_t i = 0; i < base->comps; i++) {
			size_t pos = index * base->comps + i;

			out[i] = pos < space->table_size ?
			    space->table[pos] / 255.0 : 0;
			if (base->kind == space_lab) {
				out[i] = i == 0 ? out[i] * 100 :
				    interpolate(out[i], 0, 1,
				    base->range[i * 2 - 2],
				    base->range[i * 2 - 1]);
			}
		}
		return space_color(base, out);
	}
	case space_tint:
		func_eval(space->tint, v, space->comps, out);
		return space_color(space->base, out);
	default:
		return 0xff000000;
	}
}

/** Get color that is used after a space is selected. */
void space_initial(const space_t *space, double *v)
{
	for (int i = 0; i < max_comps; i++)
		v[i] = space->kind == space_tint ? 1 : 0;
	if (space->kind == space_cmyk)
		v[3] = 1;
}

/** @}
 */
