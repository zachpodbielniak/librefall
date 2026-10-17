/*
 * lf-text-rsc.c - Daggerfall TEXT.RSC reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/TextFile.cs, and
 * (M9) the markup conversion of
 * Assets/Scripts/Localization/DaggerfallStringTableImporter.cs
 * (ConvertStringToRSCTokens), Copyright (C) 2009-2023 Daggerfall
 * Workshop, MIT License.
 *
 * File layout:
 *   0   u16 header length in bytes; record count = length / 6 - 1
 *   2   per record: u16 id, u32 offset (from file start)
 *   records are byte streams terminated by 0xfe
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define TEXT_ENTRY_SIZE      (6)
#define TEXT_FIRST_CHARACTER (0x20)
#define TEXT_LAST_CHARACTER  (0x7f)

G_DEFINE_ENUM_TYPE(LfTextTokenType, lf_text_token_type,
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_TEXT, "text"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_NEW_LINE, "new-line"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_SAME_LINE_OFFSET, "same-line-offset"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_PULL_PRECEDING, "pull-preceding"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_END_OF_PAGE, "end-of-page"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_INPUT_CURSOR, "input-cursor"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_FONT, "font"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_POSITION, "position"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_JUSTIFY_LEFT, "justify-left"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_JUSTIFY_CENTER, "justify-center"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_END_OF_RECORD, "end-of-record"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_SUBRECORD_SEPARATOR, "subrecord-separator"),
	G_DEFINE_ENUM_VALUE(LF_TEXT_TOKEN_OTHER, "other"))

G_DEFINE_BOXED_TYPE(LfTextToken, lf_text_token, lf_text_token_copy, lf_text_token_free)

LfTextToken *
lf_text_token_copy(const LfTextToken *token)
{
	LfTextToken *copy;

	g_return_val_if_fail(token != NULL, NULL);

	copy = g_new0(LfTextToken, 1);
	*copy = *token;
	copy->text = g_strdup(token->text);
	return copy;
}

void
lf_text_token_free(LfTextToken *token)
{
	if (token == NULL)
		return;
	g_free(token->text);
	g_free(token);
}

typedef struct {
	guint16 id;
	guint32 offset;
} TextEntry;

struct _LfTextRsc {
	GObject     parent_instance;

	GBytes     *bytes;
	GArray     *entries;    /* TextEntry */
	GHashTable *id_index;   /* id -> index + 1 */
};

G_DEFINE_FINAL_TYPE(LfTextRsc, lf_text_rsc, G_TYPE_OBJECT)

static void
lf_text_rsc_finalize(GObject *object)
{
	LfTextRsc *self;

	self = LF_TEXT_RSC(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->entries, g_array_unref);
	g_clear_pointer(&self->id_index, g_hash_table_unref);

	G_OBJECT_CLASS(lf_text_rsc_parent_class)->finalize(object);
}

static void
lf_text_rsc_class_init(LfTextRscClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_text_rsc_finalize;
}

static void
lf_text_rsc_init(LfTextRsc *self)
{
	self->entries = g_array_new(FALSE, TRUE, sizeof(TextEntry));
	self->id_index = g_hash_table_new(g_direct_hash, g_direct_equal);
}

/*
 * parse:
 * Reads the record index.  A duplicate id makes DFU's dictionary throw
 * and the load fail; the same is an error here.
 */
static gboolean
parse(
	LfTextRsc  *self,
	GError    **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint16 header_length;
	guint count;
	guint i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	header_length = lf_bin_reader_u16(&r);
	if (!lf_bin_reader_check(&r, "TEXT.RSC header", error))
		return FALSE;
	if (header_length < TEXT_ENTRY_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "TEXT.RSC header length %u is too small", header_length);
		return FALSE;
	}

	count = header_length / TEXT_ENTRY_SIZE - 1;
	for (i = 0; i < count; i++) {
		TextEntry entry;
		gpointer key;

		entry.id = lf_bin_reader_u16(&r);
		entry.offset = lf_bin_reader_u32(&r);
		if (!lf_bin_reader_check(&r, "TEXT.RSC record index", error))
			return FALSE;

		key = GUINT_TO_POINTER((guint)entry.id);
		if (g_hash_table_contains(self->id_index, key)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "TEXT.RSC: duplicate record id %u", entry.id);
			return FALSE;
		}
		g_hash_table_insert(self->id_index, key, GUINT_TO_POINTER(i + 1));
		g_array_append_val(self->entries, entry);
	}
	return TRUE;
}

LfTextRsc *
lf_text_rsc_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfTextRsc) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfTextRsc *)g_object_new(LF_TYPE_TEXT_RSC, NULL);
	self->bytes = g_bytes_ref(bytes);
	if (!parse(self, error))
		return NULL;
	return (LfTextRsc *)g_steal_pointer(&self);
}

LfTextRsc *
lf_text_rsc_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	return lf_text_rsc_new_from_bytes(bytes, error);
}

guint
lf_text_rsc_get_record_count(LfTextRsc *self)
{
	g_return_val_if_fail(LF_IS_TEXT_RSC(self), 0);
	return self->entries->len;
}

gint
lf_text_rsc_index_to_id(
	LfTextRsc *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_TEXT_RSC(self), -1);
	if (index >= self->entries->len)
		return -1;
	return g_array_index(self->entries, TextEntry, index).id;
}

gint
lf_text_rsc_id_to_index(
	LfTextRsc *self,
	guint      id
){
	gpointer value;

	g_return_val_if_fail(LF_IS_TEXT_RSC(self), -1);
	value = g_hash_table_lookup(self->id_index, GUINT_TO_POINTER(id));
	if (value == NULL)
		return -1;
	return (gint)GPOINTER_TO_UINT(value) - 1;
}

/*
 * The record runs from its offset up to and including the first 0xfe
 * (DFU's GetRecordLength()); a missing terminator would make DFU read
 * past the end, so it is an error.
 */
GBytes *
lf_text_rsc_get_record_bytes(
	LfTextRsc  *self,
	guint       index,
	GError    **error
){
	TextEntry *entry;
	const guint8 *data;
	const guint8 *end;
	gsize length;

	g_return_val_if_fail(LF_IS_TEXT_RSC(self), NULL);

	if (index >= self->entries->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "TEXT.RSC has no record %u", index);
		return NULL;
	}

	entry = &g_array_index(self->entries, TextEntry, index);
	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	if ((gsize)entry->offset >= length) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "TEXT.RSC record %u offset %u lies outside the file", entry->id, entry->offset);
		return NULL;
	}

	end = (const guint8 *)memchr(data + entry->offset, LF_TEXT_RSC_END_OF_RECORD,
	                             length - entry->offset);
	if (end == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "TEXT.RSC record %u has no end-of-record marker", entry->id);
		return NULL;
	}
	return g_bytes_new_from_bytes(self->bytes, entry->offset,
	                              (gsize)(end - (data + entry->offset)) + 1);
}

GBytes *
lf_text_rsc_get_record_bytes_by_id(
	LfTextRsc  *self,
	guint       id,
	GError    **error
){
	gint index;

	g_return_val_if_fail(LF_IS_TEXT_RSC(self), NULL);

	index = lf_text_rsc_id_to_index(self, id);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "TEXT.RSC has no record id %u", id);
		return NULL;
	}
	return lf_text_rsc_get_record_bytes(self, (guint)index, error);
}

GPtrArray *
lf_text_rsc_get_tokens(
	LfTextRsc  *self,
	guint       id,
	GError    **error
){
	g_autoptr(GBytes) record = NULL;

	g_return_val_if_fail(LF_IS_TEXT_RSC(self), NULL);

	/* M9: a translation pack's record wins (peek: readers never create
	 * localization state) */
	if (lf_l10n_peek_default() != NULL) {
		GPtrArray *translated;

		translated = lf_l10n_get_rsc_tokens(lf_l10n_peek_default(), id);
		if (translated != NULL)
			return translated;
	}

	record = lf_text_rsc_get_record_bytes_by_id(self, id, error);
	if (record == NULL)
		return NULL;
	return lf_text_rsc_parse_tokens(record, LF_TEXT_RSC_END_OF_RECORD, error);
}

/* --- tokenizer --- */

static LfTextTokenType
type_for_code(guint8 code)
{
	switch (code) {
	case 0x00: return LF_TEXT_TOKEN_NEW_LINE;
	case 0x01: return LF_TEXT_TOKEN_SAME_LINE_OFFSET;
	case 0x02: return LF_TEXT_TOKEN_PULL_PRECEDING;
	case 0xf6: return LF_TEXT_TOKEN_END_OF_PAGE;
	case 0xf8: return LF_TEXT_TOKEN_INPUT_CURSOR;
	case 0xf9: return LF_TEXT_TOKEN_FONT;
	case 0xfb: return LF_TEXT_TOKEN_POSITION;
	case 0xfc: return LF_TEXT_TOKEN_JUSTIFY_LEFT;
	case 0xfd: return LF_TEXT_TOKEN_JUSTIFY_CENTER;
	case 0xfe: return LF_TEXT_TOKEN_END_OF_RECORD;
	case 0xff: return LF_TEXT_TOKEN_SUBRECORD_SEPARATOR;
	default:   return LF_TEXT_TOKEN_OTHER;
	}
}

static gboolean
is_character(guint8 b)
{
	return b >= TEXT_FIRST_CHARACTER && b <= TEXT_LAST_CHARACTER;
}

/*
 * lf_text_rsc_parse_tokens:
 * ReadTokens() / ReadFormattingToken() / ReadTextToken().  The font
 * prefix reads its argument unconditionally (DFU indexes past the end
 * of the buffer when it is last; here that is an error), the position
 * prefix only when a byte follows.
 */
GPtrArray *
lf_text_rsc_parse_tokens(
	GBytes  *bytes,
	gint     end_code,
	GError **error
){
	g_autoptr(GPtrArray) tokens = NULL;
	const guint8 *data;
	gsize length;
	gsize pos;

	g_return_val_if_fail(bytes != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	tokens = g_ptr_array_new_with_free_func((GDestroyNotify)lf_text_token_free);

	pos = 0;
	while (pos < length) {
		LfTextToken *token;
		guint8 b;

		b = data[pos];
		if (end_code >= 0 && (gint)b == end_code)
			break;

		token = g_new0(LfTextToken, 1);
		if (is_character(b)) {
			gsize start;

			start = pos;
			while (pos < length && is_character(data[pos]))
				pos++;
			token->type = LF_TEXT_TOKEN_TEXT;
			token->text = g_strndup((const gchar *)data + start, pos - start);
		} else {
			pos++;
			token->type = type_for_code(b);
			token->code = b;
			if (token->type == LF_TEXT_TOKEN_FONT) {
				if (pos >= length) {
					lf_text_token_free(token);
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "text: font prefix without a font number");
					return NULL;
				}
				token->x = data[pos++];
			} else if (token->type == LF_TEXT_TOKEN_POSITION && pos < length) {
				token->x = data[pos++];
			}
		}
		g_ptr_array_add(tokens, token);
	}
	return (GPtrArray *)g_steal_pointer(&tokens);
}

/* --- Daggerfall Unity's RSC markup (M9) --- */

static LfTextToken *
format_token(
	LfTextTokenType type,
	guint8          code
){
	LfTextToken *token;

	token = g_new0(LfTextToken, 1);
	token->type = type;
	token->code = code;
	return token;
}

/* "[/pos:x=20,y=0]" -> 20, 0; FALSE when the pattern does not match */
static gboolean
parse_position(
	const gchar *markup,
	gint        *x,
	gint        *y
){
	const gchar *p;
	gchar *end;

	p = strstr(markup, "x=");
	if (p == NULL || !g_ascii_isdigit(p[2]))
		return FALSE;
	*x = (gint)g_ascii_strtoll(p + 2, &end, 10);
	p = strstr(end, "y=");
	if (p == NULL || !g_ascii_isdigit(p[2]))
		return FALSE;
	*y = (gint)g_ascii_strtoll(p + 2, NULL, 10);
	return TRUE;
}

GPtrArray *
lf_text_rsc_tokens_from_markup(const gchar *markup)
{
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GString) text = NULL;
	const gchar *p;

	g_return_val_if_fail(markup != NULL, NULL);

	tokens = g_ptr_array_new_with_free_func((GDestroyNotify)lf_text_token_free);
	text = g_string_new(NULL);
	p = markup;
	while (*p != '\0') {
		const gchar *close;
		g_autofree gchar *tag = NULL;
		LfTextToken *token;
		gint x;
		gint y;

		/* newlines only exist for editing */
		if (*p == '\n' || *p == '\r') {
			p++;
			continue;
		}
		close = (p[0] == '[' && p[1] == '/') ? strchr(p + 2, ']') : NULL;
		if (close == NULL) {
			g_string_append_c(text, *p++);
			continue;
		}
		tag = g_strndup(p, (gsize)(close - p + 1));

		/* text so far */
		if (text->len > 0) {
			token = format_token(LF_TEXT_TOKEN_TEXT, 0);
			token->text = g_strndup(text->str, text->len);
			g_ptr_array_add(tokens, token);
			g_string_truncate(text, 0);
		}

		token = NULL;
		if (strcmp(tag, "[/end]") == 0)
			break;
		if (strcmp(tag, "[/left]") == 0) {
			token = format_token(LF_TEXT_TOKEN_JUSTIFY_LEFT, 0xfc);
		} else if (strcmp(tag, "[/center]") == 0) {
			token = format_token(LF_TEXT_TOKEN_JUSTIFY_CENTER, 0xfd);
		} else if (strcmp(tag, "[/newline]") == 0) {
			token = format_token(LF_TEXT_TOKEN_NEW_LINE, 0x00);
		} else if (strcmp(tag, "[/record]") == 0) {
			token = format_token(LF_TEXT_TOKEN_SUBRECORD_SEPARATOR, 0xff);
		} else if (strcmp(tag, "[/input]") == 0) {
			token = format_token(LF_TEXT_TOKEN_INPUT_CURSOR, 0xf8);
		} else if (g_str_has_prefix(tag, "[/pos") && parse_position(tag, &x, &y)) {
			token = format_token(LF_TEXT_TOKEN_POSITION, 0xfb);
			token->x = x;
			token->y = y;
		} else if (g_str_has_prefix(tag, "[/font=") && g_ascii_isdigit(tag[7])) {
			token = format_token(LF_TEXT_TOKEN_FONT, 0xf9);
			token->x = (gint)g_ascii_strtoll(tag + 7, NULL, 10);
		} else if (g_str_has_prefix(tag, "[/color") || g_str_has_prefix(tag, "[/scale") ||
		           g_str_has_prefix(tag, "[/image")) {
			token = format_token(LF_TEXT_TOKEN_OTHER, 0);
			token->text = g_strdup(tag);
		} else {
			/* unknown markup stays text, as the importer keeps it */
			token = format_token(LF_TEXT_TOKEN_TEXT, 0);
			token->text = g_strdup(tag);
		}
		g_ptr_array_add(tokens, token);
		p = close + 1;
	}
	if (text->len > 0) {
		LfTextToken *token;

		token = format_token(LF_TEXT_TOKEN_TEXT, 0);
		token->text = g_strndup(text->str, text->len);
		g_ptr_array_add(tokens, token);
	}
	return (GPtrArray *)g_steal_pointer(&tokens);
}
