/*
 * lf-text-lines.c - line splitting and number parsing for the classic
 * plain-text data files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Reproduces the .NET text primitives Daggerfall Unity's text parsers
 * rely on (StringReader.ReadLine, int.Parse, String.Split(null),
 * String.Trim); see lf-text-lines-private.h.
 */

#include "librefall.h"
#include "formats/lf-text-lines-private.h"

#include <string.h>

#define DOS_EOF (0x1a)

/* the whitespace set String.Trim() and Split(null) use, ASCII part */
static gboolean
is_space(gchar c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

/*
 * Each line is converted separately; g_utf8_make_valid() replaces the
 * bytes of an invalid sequence with U+FFFD like .NET's decoder.
 */
GPtrArray *
lf_text_lines_split(GBytes *bytes)
{
	GPtrArray *lines;
	const gchar *data;
	const gchar *eof;
	gsize length;
	gsize start;
	gsize pos;

	lines = g_ptr_array_new_with_free_func(g_free);
	data = (const gchar *)g_bytes_get_data(bytes, &length);
	if (data == NULL)
		return lines;

	/* everything from the first ^Z on is ignored */
	eof = (const gchar *)memchr(data, DOS_EOF, length);
	if (eof != NULL)
		length = (gsize)(eof - data);

	start = 0;
	pos = 0;
	while (pos < length) {
		if (data[pos] == '\r' || data[pos] == '\n') {
			g_ptr_array_add(lines, g_utf8_make_valid(data + start, (gssize)(pos - start)));
			if (data[pos] == '\r' && pos + 1 < length && data[pos + 1] == '\n')
				pos++;
			pos++;
			start = pos;
			continue;
		}
		pos++;
	}
	if (start < length)
		g_ptr_array_add(lines, g_utf8_make_valid(data + start, (gssize)(length - start)));
	return lines;
}

gboolean
lf_text_parse_int(
	const gchar *text,
	gint        *out
){
	const gchar *p;
	gboolean negative;
	gint64 value;
	guint digits;

	if (text == NULL)
		return FALSE;

	p = text;
	while (is_space(*p))
		p++;

	negative = FALSE;
	if (*p == '+' || *p == '-') {
		negative = (*p == '-');
		p++;
	}

	/* accumulate digits, bailing out as soon as the range is exceeded */
	value = 0;
	digits = 0;
	while (*p >= '0' && *p <= '9') {
		value = value * 10 + (gint64)(*p - '0');
		if (value > (gint64)G_MAXINT32 + 1)
			return FALSE;
		digits++;
		p++;
	}
	if (digits == 0)
		return FALSE;

	while (is_space(*p))
		p++;
	if (*p != '\0')
		return FALSE;

	if (negative)
		value = -value;
	if (value > (gint64)G_MAXINT32 || value < (gint64)G_MININT32)
		return FALSE;
	if (out != NULL)
		*out = (gint)value;
	return TRUE;
}

gchar **
lf_text_split_whitespace(const gchar *text)
{
	GPtrArray *fields;
	const gchar *start;
	const gchar *p;

	fields = g_ptr_array_new();
	start = text;
	for (p = text; ; p++) {
		if (*p == '\0' || is_space(*p)) {
			g_ptr_array_add(fields, g_strndup(start, (gsize)(p - start)));
			if (*p == '\0')
				break;
			start = p + 1;
		}
	}
	g_ptr_array_add(fields, NULL);
	return (gchar **)g_ptr_array_free(fields, FALSE);
}

gchar *
lf_text_trim(const gchar *text)
{
	const gchar *start;
	const gchar *end;

	start = text;
	while (is_space(*start))
		start++;
	end = start + strlen(start);
	while (end > start && is_space(end[-1]))
		end--;
	return g_strndup(start, (gsize)(end - start));
}
