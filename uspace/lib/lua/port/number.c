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
 * @file Exact conversion between numbers and texts
 *
 * Numbers are converted to all of their decimal digits, which are then
 * rounded. That is slower than what libc does, but Lua needs a text which gives
 * the same number when it is read again.
 */

#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port.h"

enum {
	/** More than any number or a middle of two numbers has */
	max_digits = 1100,
	/** Digits of an input which can matter */
	max_input = 800,
	group = 1000000000
};

/** Decimal number 0.d1d2d3... * 10^point */
typedef struct {
	char digits[max_digits + 1];
	int count;
	int point;
} decimal_t;

/** Convert mant * 2^exp to decimal digits. */
static void to_decimal(uint64_t mant, int exp, decimal_t *dec)
{
	/* Groups of nine digits, the lowest is the first */
	uint32_t num[max_digits / 9 + 1];
	int count = 0;
	int zeros = 0;

	dec->count = 0;
	dec->point = 0;
	if (mant == 0)
		return;

	for (; mant % 2 == 0; exp++)
		mant /= 2;
	for (; mant != 0; mant /= group)
		num[count++] = mant % group;

	/* 2^-n = 5^n / 10^n */
	for (int left = abs(exp); left > 0; ) {
		int step = left < 13 ? left : 13;
		uint32_t mul = 1;
		uint64_t carry = 0;

		for (int i = 0; i < step; i++)
			mul *= exp < 0 ? 5 : 2;
		for (int i = 0; i < count; i++) {
			carry += (uint64_t) num[i] * mul;
			num[i] = carry % group;
			carry /= group;
		}
		for (; carry != 0; carry /= group)
			num[count++] = carry % group;
		left -= step;
	}

	/* All digits, the highest group without zeros at its start */
	for (int i = count - 1; i >= 0; i--) {
		for (uint32_t div = group / 10; div > 0; div /= 10) {
			int digit = num[i] / div % 10;

			if (dec->count > 0 || digit != 0)
				dec->digits[dec->count++] = '0' + digit;
		}
	}
	dec->point = dec->count - (exp < 0 ? -exp : 0);

	while (dec->digits[dec->count - 1 - zeros] == '0')
		zeros++;
	dec->count -= zeros;
}

/** Round to a number of digits, a tie is rounded to an even digit. */
static void round_decimal(decimal_t *dec, int count)
{
	bool up;

	if (count >= dec->count)
		return;
	if (count < 0) {
		dec->count = 0;
		return;
	}

	up = dec->digits[count] > '5' || (dec->digits[count] == '5' &&
	    (dec->count > count + 1 ||
	    (count > 0 && (dec->digits[count - 1] - '0') % 2 != 0)));
	dec->count = count;
	if (up) {
		while (dec->count > 0 && dec->digits[dec->count - 1] == '9')
			dec->count--;
		if (dec->count == 0) {
			dec->digits[dec->count++] = '1';
			dec->point++;
		} else {
			dec->digits[dec->count - 1]++;
		}
	}
	while (dec->count > 0 && dec->digits[dec->count - 1] == '0')
		dec->count--;
}

static int compare(const decimal_t *a, const decimal_t *b)
{
	int count = a->count < b->count ? a->count : b->count;
	int res;

	if (a->count == 0 || b->count == 0)
		return a->count - b->count;
	if (a->point != b->point)
		return a->point - b->point;
	res = memcmp(a->digits, b->digits, count);
	return res != 0 ? res : a->count - b->count;
}

/*
 * Reading
 */

typedef union {
	double f;
	uint64_t i;
} bits_t;

/** Compare a number with the middle of a double and the next one.
 *
 * @param dec Number
 * @param bits The double, not negative
 * @return Positive if the next one is the right result
 */
static int above_middle(const decimal_t *dec, uint64_t bits)
{
	const uint64_t hidden = UINT64_C(1) << (DBL_MANT_DIG - 1);
	uint64_t mant = bits & (hidden - 1);
	int exp = bits >> (DBL_MANT_DIG - 1);
	decimal_t middle;
	int res;

	if (exp > 0)
		mant |= hidden;
	else
		exp = 1;
	to_decimal(2 * mant + 1, exp + DBL_MIN_EXP - DBL_MANT_DIG - 2, &middle);
	res = compare(dec, &middle);
	return res != 0 ? res : (bits % 2 != 0 ? 1 : -1);
}

static double from_decimal(const decimal_t *dec)
{
	uint64_t mant = 0;
	int count = dec->count < 17 ? dec->count : 17;
	int exp = dec->point - count;
	bits_t res;

	if (dec->count == 0 || dec->point < -330)
		return 0.0;
	if (dec->point > 310)
		return HUGE_VAL;

	bool simple = dec->count <= 15 && abs(exp) <= 22;

	/* The first digits give nearly the right number */
	for (int i = 0; i < count; i++)
		mant = mant * 10 + (dec->digits[i] - '0');
	res.f = mant;
	if (exp < -300) {
		res.f /= 1e300;
		exp += 300;
	}

	double power = 1.0;
	double base = 10.0;

	for (int i = abs(exp); i > 0; i /= 2) {
		if (i % 2 != 0)
			power *= base;
		if (i > 1)
			base *= base;
	}
	res.f = exp < 0 ? res.f / power : res.f * power;

	/* Up to 15 digits and an exact power are rounded only once */
	if (simple)
		return res.f;
	if (res.f > DBL_MAX)
		res.f = DBL_MAX;

	while (res.f <= DBL_MAX && above_middle(dec, res.i) > 0)
		res.i++;
	while (res.i > 0 && above_middle(dec, res.i - 1) < 0)
		res.i--;
	return res.f;
}

static int hex_digit(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ?
	    c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/** Read an exponent.
 *
 * @param s Text after the letter
 * @param end Place to store the end, it is not changed if there is no number
 */
static int read_exponent(const char *s, const char **end)
{
	bool negative = *s == '-';
	int exp = 0;

	if (*s == '-' || *s == '+')
		s++;
	if (*s < '0' || *s > '9')
		return 0;
	for (; *s >= '0' && *s <= '9'; s++) {
		if (exp < 100000)
			exp = exp * 10 + (*s - '0');
	}
	*end = s;
	return negative ? -exp : exp;
}

static double read_hex(const char *s, const char **end)
{
	uint64_t mant = 0;
	int exp = 0;
	bool point = false;
	bool rest = false;
	bool any = false;

	for (; ; s++) {
		int digit = hex_digit(*s);

		if (*s == '.' && !point) {
			point = true;
			continue;
		}
		if (digit < 0)
			break;
		any = true;
		if (mant >> 60 == 0) {
			mant = mant * 16 + digit;
			exp -= point ? 4 : 0;
		} else {
			rest |= digit != 0;
			exp += point ? 0 : 4;
		}
	}
	if (!any)
		return 0.0;
	*end = s;
	if (*s == 'p' || *s == 'P')
		exp += read_exponent(s + 1, end);
	if (mant == 0)
		return 0.0;

	/* Round here if the result has fewer bits, so that it is done once */
	int size = 64 - __builtin_clzll(mant);
	int drop = size - DBL_MANT_DIG;

	if (exp + size < DBL_MIN_EXP)
		drop += DBL_MIN_EXP - (exp + size);
	if (drop > 0) {
		uint64_t half = drop <= 64 ? UINT64_C(1) << (drop - 1) : 0;
		uint64_t low = drop < 64 ? mant & (2 * half - 1) : mant;

		mant = drop < 64 ? mant >> drop : 0;
		if (half != 0 && (low > half || (low == half &&
		    (rest || mant % 2 != 0))))
			mant++;
		exp += drop;
	}
	return ldexp(mant, exp);
}

/** Read a number, the result is the nearest one.
 *
 * @param s Text
 * @param end Place to store its end
 */
double port_strtod(const char *s, char **end)
{
	const char *pos = s;
	const char *stop = s;
	decimal_t dec = { .count = 0 };
	bool negative;
	bool point = false;
	bool any = false;
	bool rest = false;
	double res;

	while (*pos == ' ' || (*pos >= '\t' && *pos <= '\r'))
		pos++;
	negative = *pos == '-';
	if (*pos == '-' || *pos == '+')
		pos++;

	if (pos[0] == '0' && (pos[1] == 'x' || pos[1] == 'X')) {
		stop = pos + 1;
		res = read_hex(pos + 2, &stop);
		*end = (char *) stop;
		return negative ? -res : res;
	}

	for (; ; pos++) {
		if (*pos == '.' && !point) {
			point = true;
			continue;
		}
		if (*pos < '0' || *pos > '9')
			break;
		any = true;
		if (dec.count == 0 && *pos == '0') {
			dec.point -= point ? 1 : 0;
			continue;
		}
		if (dec.count < max_input)
			dec.digits[dec.count++] = *pos;
		else
			rest |= *pos != '0';
		dec.point += point ? 0 : 1;
	}
	if (!any) {
		*end = (char *) s;
		return 0.0;
	}
	stop = pos;
	if (*pos == 'e' || *pos == 'E')
		dec.point += read_exponent(pos + 1, &stop);
	*end = (char *) stop;

	while (dec.count > 0 && dec.digits[dec.count - 1] == '0')
		dec.count--;
	if (rest) {
		/* Something more than those digits */
		while (dec.count < max_input)
			dec.digits[dec.count++] = '0';
		dec.digits[dec.count++] = '1';
	}
	res = from_decimal(&dec);
	return negative ? -res : res;
}

/*
 * Writing
 */

/** Where the text goes, it is cut if there is not enough place */
typedef struct {
	char *buf;
	size_t size;
	size_t len;
} output_t;

static void put(output_t *out, char c)
{
	if (out->len + 1 < out->size)
		out->buf[out->len] = c;
	out->len++;
}

static void put_many(output_t *out, char c, int count)
{
	for (int i = 0; i < count; i++)
		put(out, c);
}

/** Conversion specification */
typedef struct {
	bool left;
	bool plus;
	bool space;
	bool alternate;
	bool zero;
	int width;
	/** Negative if it was not given */
	int precision;
} spec_t;

/** Write a text with a prefix, padded to the width. */
static void put_padded(output_t *out, const spec_t *spec, const char *prefix,
    const char *text, int len)
{
	int prefix_len = strlen(prefix);
	int pad = spec->width - prefix_len - len;
	bool zero = spec->zero && !spec->left;

	if (!spec->left && !zero)
		put_many(out, ' ', pad);
	for (int i = 0; i < prefix_len; i++)
		put(out, prefix[i]);
	if (zero)
		put_many(out, '0', pad);
	for (int i = 0; i < len; i++)
		put(out, text[i]);
	if (spec->left)
		put_many(out, ' ', pad);
}

static void put_integer(output_t *out, spec_t *spec, uint64_t value,
    unsigned base, bool upper, const char *prefix)
{
	const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	/* Lua allows precision of two digits */
	char text[128];
	int pos = sizeof(text);
	int least = spec->precision < 0 ? 1 : spec->precision;

	if (least > (int) sizeof(text) - 1)
		least = sizeof(text) - 1;
	for (; value != 0; value /= base)
		text[--pos] = digits[value % base];
	if (spec->alternate && base == 8 && least <= (int) sizeof(text) - pos)
		least = sizeof(text) - pos + 1;
	while ((int) sizeof(text) - pos < least)
		text[--pos] = '0';

	/* Zeros are given by the precision */
	if (spec->precision >= 0)
		spec->zero = false;
	put_padded(out, spec, prefix, text + pos, sizeof(text) - pos);
}

static int add_exponent(char *text, char letter, int exp, int least)
{
	return port_snprintf(text, 16, "%c%c%0*d", letter, exp < 0 ? '-' : '+',
	    least, abs(exp));
}

/** Write digits with the decimal point.
 *
 * @param whole Number of digits before the point, may be zero or less
 * @param fraction Number of digits after the point
 */
static int add_digits(char *text, const decimal_t *dec, int whole,
    int fraction, bool alternate)
{
	int len = 0;

	if (whole <= 0)
		text[len++] = '0';
	for (int i = 0; i < whole; i++)
		text[len++] = i < dec->count ? dec->digits[i] : '0';
	if (fraction > 0 || alternate)
		text[len++] = '.';
	for (int i = 0; i < fraction; i++) {
		int pos = whole + i;

		text[len++] = pos >= 0 && pos < dec->count ?
		    dec->digits[pos] : '0';
	}
	return len;
}

/** Write number in the hexadecimal form. */
static int add_hex(char *text, uint64_t mant, int exp, const spec_t *spec,
    bool upper)
{
	const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	int count = (DBL_MANT_DIG - 1) / 4;
	int precision = spec->precision;
	int len = 0;

	if (mant != 0 && precision >= 0 && precision < count) {
		int drop = 4 * (count - precision);
		uint64_t half = UINT64_C(1) << (drop - 1);
		uint64_t low = mant & (2 * half - 1);

		mant >>= drop;
		if (low > half || (low == half && mant % 2 != 0))
			mant++;
		mant <<= drop;
	}
	if (precision < 0) {
		precision = count;
		while (precision > 0 && (mant >> (4 * (count - precision)) &
		    15) == 0)
			precision--;
	}

	text[len++] = digits[mant >> (4 * count)];
	if (precision > 0 || spec->alternate)
		text[len++] = '.';
	for (int i = 1; i <= precision; i++)
		text[len++] = i <= count ? digits[mant >> (4 * (count - i)) &
		    15] : '0';
	return len + add_exponent(text + len, upper ? 'P' : 'p', exp, 1);
}

static void put_number(output_t *out, spec_t *spec, double value, char conv)
{
	const int mant_bits = DBL_MANT_DIG - 1;
	/* The longest are 309 digits before the point and the precision */
	char text[1500];
	char prefix[4] = "";
	bool upper = conv < 'a';
	char kind = upper ? conv - 'A' + 'a' : conv;
	int precision = spec->precision < 0 ? 6 : spec->precision;
	bits_t bits = { .f = fabs(value) };
	uint64_t mant;
	decimal_t dec;
	int exp;
	int len;

	if (signbit(value))
		strcpy(prefix, "-");
	else if (spec->plus || spec->space)
		strcpy(prefix, spec->plus ? "+" : " ");

	if (isnan(value) || bits.f > DBL_MAX) {
		spec->zero = false;
		put_padded(out, spec, prefix, isnan(value) ? (upper ? "NAN" :
		    "nan") : (upper ? "INF" : "inf"), 3);
		return;
	}

	if (precision > 1000)
		precision = 1000;
	mant = bits.i & ((UINT64_C(1) << mant_bits) - 1);
	exp = bits.i >> mant_bits;
	if (exp > 0)
		mant |= UINT64_C(1) << mant_bits;
	else
		exp = 1;

	if (kind == 'a') {
		strcat(prefix, upper ? "0X" : "0x");
		if (spec->precision > 1000)
			spec->precision = 1000;
		len = add_hex(text, mant, mant == 0 ? 0 : exp + DBL_MIN_EXP - 2,
		    spec, upper);
		put_padded(out, spec, prefix, text, len);
		return;
	}

	to_decimal(mant, exp + DBL_MIN_EXP - DBL_MANT_DIG - 1, &dec);
	if (kind == 'g') {
		if (precision == 0)
			precision = 1;
		round_decimal(&dec, precision);
		exp = dec.count > 0 ? dec.point - 1 : 0;
		kind = exp < -4 || exp >= precision ? 'e' : 'f';

		/* Without zeros at the end */
		if (!spec->alternate && precision > dec.count)
			precision = dec.count > 0 ? dec.count : 1;
		precision -= kind == 'e' ? 1 : exp + 1;
		if (precision < 0)
			precision = 0;
	} else {
		round_decimal(&dec, kind == 'e' ? precision + 1 :
		    precision + dec.point);
	}

	if (kind == 'e') {
		exp = dec.count > 0 ? dec.point - 1 : 0;
		len = add_digits(text, &dec, 1, precision, spec->alternate);
		len += add_exponent(text + len, upper ? 'E' : 'e', exp, 2);
	} else {
		if (dec.count == 0)
			dec.point = 0;
		len = add_digits(text, &dec, dec.point, precision,
		    spec->alternate);
	}
	put_padded(out, spec, prefix, text, len);
}

/** Read a number of the specification, may be an argument. */
static int read_count(const char **format, va_list *args)
{
	int count = 0;

	if (**format == '*') {
		(*format)++;
		return va_arg(*args, int);
	}
	for (; **format >= '0' && **format <= '9'; (*format)++)
		count = count * 10 + (**format - '0');
	return count;
}

static void put_formatted(output_t *out, const char **format, va_list *args)
{
	spec_t spec = { .precision = -1 };
	int longs = 0;
	const char *text;
	char c;
	int len;
	int64_t number;
	uint64_t value;

	for (; ; (*format)++) {
		if (**format == '-')
			spec.left = true;
		else if (**format == '+')
			spec.plus = true;
		else if (**format == ' ')
			spec.space = true;
		else if (**format == '#')
			spec.alternate = true;
		else if (**format == '0')
			spec.zero = true;
		else
			break;
	}
	spec.width = read_count(format, args);
	if (**format == '.') {
		(*format)++;
		spec.precision = read_count(format, args);
	}
	for (; **format == 'l' || **format == 'z'; (*format)++)
		longs += **format == 'z' ? 2 : 1;

	c = *(*format)++;
	switch (c) {
	case 'd':
	case 'i':
		number = longs > 1 ? va_arg(*args, long long) : longs == 1 ?
		    va_arg(*args, long) : va_arg(*args, int);
		value = number < 0 ? -(uint64_t) number : (uint64_t) number;
		put_integer(out, &spec, value, 10, false, number < 0 ? "-" :
		    spec.plus ? "+" : spec.space ? " " : "");
		break;
	case 'u':
	case 'o':
	case 'x':
	case 'X':
		value = longs > 1 ? va_arg(*args, unsigned long long) :
		    longs == 1 ? va_arg(*args, unsigned long) :
		    va_arg(*args, unsigned int);
		put_integer(out, &spec, value, c == 'u' ? 10 : c == 'o' ? 8 : 16,
		    c == 'X', spec.alternate && value != 0 && c != 'u' &&
		    c != 'o' ? (c == 'X' ? "0X" : "0x") : "");
		break;
	case 'p':
		put_integer(out, &spec, (uintptr_t) va_arg(*args, void *), 16,
		    false, "0x");
		break;
	case 'c':
		c = va_arg(*args, int);
		spec.zero = false;
		put_padded(out, &spec, "", &c, 1);
		break;
	case 's':
		text = va_arg(*args, const char *);
		for (len = 0; len != spec.precision && text[len] != '\0'; )
			len++;
		spec.zero = false;
		put_padded(out, &spec, "", text, len);
		break;
	case '%':
		put(out, '%');
		break;
	default:
		put_number(out, &spec, va_arg(*args, double), c);
		break;
	}
}

static int format_text(char *buf, size_t size, const char *format,
    va_list *args)
{
	output_t out = { buf, size, 0 };

	while (*format != '\0') {
		if (*format != '%') {
			put(&out, *format++);
			continue;
		}
		format++;
		put_formatted(&out, &format, args);
	}
	if (size > 0)
		buf[out.len < size ? out.len : size - 1] = '\0';
	return out.len;
}

/** Print to a string, only what sources of Lua need is supported. */
int port_snprintf(char *buf, size_t size, const char *format, ...)
{
	va_list args;
	int len;

	va_start(args, format);
	len = format_text(buf, size, format, &args);
	va_end(args);
	return len;
}

/** Print to a file. */
int port_fprintf(FILE *file, const char *format, ...)
{
	char buf[512];
	char *text = buf;
	va_list args;
	int len;

	va_start(args, format);
	len = format_text(buf, sizeof(buf), format, &args);
	va_end(args);

	if (len >= (int) sizeof(buf)) {
		text = malloc(len + 1);
		if (text == NULL)
			return -1;
		va_start(args, format);
		(void) format_text(text, len + 1, format, &args);
		va_end(args);
	}
	if (fwrite(text, 1, len, file) != (size_t) len)
		len = -1;
	if (text != buf)
		free(text);
	return len;
}

/** @}
 */
