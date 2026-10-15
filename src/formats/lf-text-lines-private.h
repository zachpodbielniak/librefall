/*
 * lf-text-lines-private.h - line splitting and number parsing for the
 * classic plain-text data files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * BIOG??T0.TXT and FACTION.TXT are DOS text files that Daggerfall Unity
 * reads with .NET's StringReader.ReadLine() and int.Parse().  These
 * helpers reproduce exactly those rules so the ported parsers behave
 * the same.  Not installed and not introspected.
 */

#ifndef LF_TEXT_LINES_PRIVATE_H
#define LF_TEXT_LINES_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/*
 * lf_text_lines_split:
 * Splits @bytes into lines the way StringReader.ReadLine() does: a line
 * ends at "\r\n", "\n" or "\r"; a final terminator does not produce an
 * extra empty line.  Input stops at the first 0x1a (the DOS end-of-file
 * marker some files carry).  Invalid UTF-8 becomes U+FFFD, as with
 * DFU's Encoding.UTF8.GetString().
 *
 * Returns: (transfer full) (element-type utf8): the lines
 */
GPtrArray *
lf_text_lines_split(GBytes *bytes);

/*
 * lf_text_parse_int:
 * int.Parse(): optional surrounding whitespace, an optional sign and at
 * least one decimal digit, within gint32 range.
 *
 * Returns: TRUE and stores the value in @out on success
 */
gboolean
lf_text_parse_int(
	const gchar *text,
	gint        *out
);

/*
 * lf_text_split_whitespace:
 * String.Split(null): splits at every whitespace character and keeps
 * empty fields ("a  b" gives three fields).
 *
 * Returns: (transfer full): a NULL-terminated vector
 */
gchar **
lf_text_split_whitespace(const gchar *text);

/*
 * lf_text_trim:
 * String.Trim(): a newly allocated copy without leading and trailing
 * whitespace.
 */
gchar *
lf_text_trim(const gchar *text);

G_END_DECLS

#endif /* LF_TEXT_LINES_PRIVATE_H */
