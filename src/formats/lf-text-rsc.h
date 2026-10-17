/*
 * lf-text-rsc.h - Daggerfall TEXT.RSC reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TEXT_RSC_H
#define LF_TEXT_RSC_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_TEXT_RSC_END_OF_RECORD:
 *
 * The byte (0xfe) that terminates every TEXT.RSC record.
 */
#define LF_TEXT_RSC_END_OF_RECORD (0xfe)

/**
 * LF_TEXT_RSC_SUBRECORD_SEPARATOR:
 *
 * The byte (0xff) separating alternative subrecords inside a record.
 */
#define LF_TEXT_RSC_SUBRECORD_SEPARATOR (0xff)

/**
 * LfTextTokenType:
 * @LF_TEXT_TOKEN_TEXT: a run of printable characters (0x20-0x7f)
 * @LF_TEXT_TOKEN_NEW_LINE: 0x00, line break
 * @LF_TEXT_TOKEN_SAME_LINE_OFFSET: 0x01
 * @LF_TEXT_TOKEN_PULL_PRECEDING: 0x02
 * @LF_TEXT_TOKEN_END_OF_PAGE: 0xf6, page break in books and multi-page
 *   messages
 * @LF_TEXT_TOKEN_INPUT_CURSOR: 0xf8, input cursor positioner
 * @LF_TEXT_TOKEN_FONT: 0xf9, font prefix; the font number is in x
 * @LF_TEXT_TOKEN_POSITION: 0xfb, position prefix (tab); the column is
 *   in x
 * @LF_TEXT_TOKEN_JUSTIFY_LEFT: 0xfc
 * @LF_TEXT_TOKEN_JUSTIFY_CENTER: 0xfd, centre the following line
 * @LF_TEXT_TOKEN_END_OF_RECORD: 0xfe (only when it is not the end code)
 * @LF_TEXT_TOKEN_SUBRECORD_SEPARATOR: 0xff, separates alternatives
 * @LF_TEXT_TOKEN_OTHER: any other control or non-ASCII byte; see the
 *   token's code
 *
 * Token kinds of the TEXT.RSC token stream (DFU's
 * TextFile.Formatting).  The nicks are stable script names.
 */
typedef enum {
	LF_TEXT_TOKEN_TEXT,
	LF_TEXT_TOKEN_NEW_LINE,
	LF_TEXT_TOKEN_SAME_LINE_OFFSET,
	LF_TEXT_TOKEN_PULL_PRECEDING,
	LF_TEXT_TOKEN_END_OF_PAGE,
	LF_TEXT_TOKEN_INPUT_CURSOR,
	LF_TEXT_TOKEN_FONT,
	LF_TEXT_TOKEN_POSITION,
	LF_TEXT_TOKEN_JUSTIFY_LEFT,
	LF_TEXT_TOKEN_JUSTIFY_CENTER,
	LF_TEXT_TOKEN_END_OF_RECORD,
	LF_TEXT_TOKEN_SUBRECORD_SEPARATOR,
	LF_TEXT_TOKEN_OTHER
} LfTextTokenType;

GType lf_text_token_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TEXT_TOKEN_TYPE (lf_text_token_type_get_type())

#define LF_TYPE_TEXT_TOKEN (lf_text_token_get_type())

/**
 * LfTextToken:
 * @type: the token kind
 * @code: the source byte (0 for %LF_TEXT_TOKEN_TEXT)
 * @text: (nullable): the characters of a %LF_TEXT_TOKEN_TEXT token,
 *   %NULL otherwise
 * @x: the argument of %LF_TEXT_TOKEN_FONT and %LF_TEXT_TOKEN_POSITION
 * @y: unused by the classic data, always 0
 *
 * One token of a TEXT.RSC record.  A boxed type; copy with
 * lf_text_token_copy().
 */
typedef struct {
	LfTextTokenType  type;
	guint8           code;
	gchar           *text;
	gint             x;
	gint             y;
} LfTextToken;

GType
lf_text_token_get_type(void) G_GNUC_CONST;

/**
 * lf_text_token_copy:
 * @token: an #LfTextToken
 *
 * Returns: (transfer full): a deep copy
 */
LfTextToken *
lf_text_token_copy(const LfTextToken *token);

/**
 * lf_text_token_free:
 * @token: (nullable): an #LfTextToken
 */
void
lf_text_token_free(LfTextToken *token);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfTextToken, lf_text_token_free)

#define LF_TYPE_TEXT_RSC (lf_text_rsc_get_type())

G_DECLARE_FINAL_TYPE(LfTextRsc, lf_text_rsc, LF, TEXT_RSC, GObject)

/**
 * LfTextRsc:
 *
 * TEXT.RSC: the game's message database.  A header indexes records by
 * a 16-bit id; each record is a byte stream of printable text and
 * formatting codes ending at 0xfe.
 *
 * Ported from Daggerfall Unity's TextFile (MIT).
 */

/**
 * lf_text_rsc_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the database, or %NULL with
 *   %LF_ERROR_INVALID_DATA (truncated index or duplicate ids)
 */
LfTextRsc *
lf_text_rsc_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_text_rsc_new_from_file:
 * @path: path to TEXT.RSC
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the database, or %NULL
 */
LfTextRsc *
lf_text_rsc_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_text_rsc_get_record_count:
 * @self: an #LfTextRsc
 *
 * Returns: the number of records
 */
guint
lf_text_rsc_get_record_count(LfTextRsc *self);

/**
 * lf_text_rsc_index_to_id:
 * @self: an #LfTextRsc
 * @index: a record index
 *
 * Returns: the record id, or -1 when out of range
 */
gint
lf_text_rsc_index_to_id(
	LfTextRsc *self,
	guint      index
);

/**
 * lf_text_rsc_id_to_index:
 * @self: an #LfTextRsc
 * @id: a record id
 *
 * Returns: the record index, or -1 when there is no such record
 */
gint
lf_text_rsc_id_to_index(
	LfTextRsc *self,
	guint      id
);

/**
 * lf_text_rsc_get_record_bytes:
 * @self: an #LfTextRsc
 * @index: a record index
 * @error: return location for a #GError
 *
 * The raw record, up to and including its 0xfe terminator.
 *
 * Returns: (transfer full) (nullable): the record, or %NULL with
 *   %LF_ERROR_NOT_FOUND or %LF_ERROR_INVALID_DATA (offset outside the
 *   file, missing terminator)
 */
GBytes *
lf_text_rsc_get_record_bytes(
	LfTextRsc  *self,
	guint       index,
	GError    **error
);

/**
 * lf_text_rsc_get_record_bytes_by_id:
 * @self: an #LfTextRsc
 * @id: a record id
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the record, or %NULL
 */
GBytes *
lf_text_rsc_get_record_bytes_by_id(
	LfTextRsc  *self,
	guint       id,
	GError    **error
);

/**
 * lf_text_rsc_get_tokens:
 * @self: an #LfTextRsc
 * @id: a record id
 * @error: return location for a #GError
 *
 * Tokenizes a record up to its 0xfe terminator.  When the default
 * #LfL10n has a translation pack that replaces the record
 * (`Internal_RSC`, lf_l10n_get_rsc_tokens()), its tokens come instead,
 * as Daggerfall Unity reads TEXT.RSC through its string tables; a pack
 * may also add records the file lacks.
 *
 * Returns: (transfer full) (element-type LfTextToken) (nullable): the
 *   tokens, or %NULL
 */
GPtrArray *
lf_text_rsc_get_tokens(
	LfTextRsc  *self,
	guint       id,
	GError    **error
);

/**
 * lf_text_rsc_parse_tokens:
 * @bytes: a token stream (a TEXT.RSC record or similar data)
 * @end_code: the byte that ends parsing, or -1 to read all of @bytes
 * @error: return location for a #GError
 *
 * DFU's TextFile.ReadTokens(): runs of 0x20-0x7f become text tokens,
 * every other byte a formatting token; 0xf9 consumes the next byte as
 * the font number and 0xfb the next byte (if any) as the column.
 *
 * Returns: (transfer full) (element-type LfTextToken) (nullable): the
 *   tokens, or %NULL with %LF_ERROR_INVALID_DATA when a font prefix is
 *   the last byte
 */
GPtrArray *
lf_text_rsc_parse_tokens(
	GBytes  *bytes,
	gint     end_code,
	GError **error
);

/**
 * lf_text_rsc_tokens_from_markup:
 * @markup: a record in Daggerfall Unity's RSC markup (UTF-8)
 *
 * Daggerfall Unity's DaggerfallStringTableImporter.ConvertStringToRSCTokens():
 * `[/left]`, `[/center]`, `[/newline]`, `[/pos:x=X,y=Y]`, `[/font=N]`,
 * `[/input]`, `[/record]` and `[/end]` become the formatting tokens
 * (`[/end]` ends the record: nothing after it is read, matching
 * lf_text_rsc_get_tokens(), which stops at the terminator); line breaks
 * in the text are dropped (the importer adds them for editing);
 * `[/color=...]`, `[/scale=...]` and `[/image=...]` become
 * %LF_TEXT_TOKEN_OTHER tokens holding the markup; any other `[/...]`
 * stays text.  Text tokens are UTF-8.
 *
 * Returns: (transfer full) (element-type LfTextToken): the tokens
 */
GPtrArray *
lf_text_rsc_tokens_from_markup(const gchar *markup);

G_END_DECLS

#endif /* LF_TEXT_RSC_H */
