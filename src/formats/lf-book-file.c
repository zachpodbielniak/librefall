/*
 * lf-book-file.c - Daggerfall BOOKS/BOK*.TXT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/BookFile.cs, the
 * generator of Assets/Scripts/API/DFRandom.cs and (M9) the localized
 * book reader of Assets/Scripts/Game/LocalizedBook.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout:
 *   0    char[64]  title
 *   64   char[64]  author
 *   128  char[8]   "naughty" or NULs
 *   136  u8[88]    zero
 *   224  u32       price (ignored by classic, see lf_book_file_get_price)
 *   228  u16[3]    unknown
 *   234  u16       page count
 *   236  u32[n]    page offsets from file start
 *   pages: token streams ending at 0xf6
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define TITLE_SIZE        (64)
#define AUTHOR_SIZE       (64)
#define NAUGHTY_SIZE      (8)
#define NULL_VALUES_SIZE  (88)
#define END_OF_PAGE       (0xf6)
#define PRICE_MIN         (300)
#define PRICE_MAX         (800)

struct _LfBookFile {
	GObject   parent_instance;

	GBytes   *bytes;
	gchar    *title;
	gchar    *author;
	gboolean  naughty;
	guint32   raw_price;
	guint     price;
	GArray   *pages;   /* guint32 offsets */
	GPtrArray *localized; /* M9: the tokens of a -LOC book, nullable */
};

G_DEFINE_FINAL_TYPE(LfBookFile, lf_book_file, G_TYPE_OBJECT)

static void
lf_book_file_finalize(GObject *object)
{
	LfBookFile *self;

	self = LF_BOOK_FILE(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->title, g_free);
	g_clear_pointer(&self->author, g_free);
	g_clear_pointer(&self->pages, g_array_unref);
	g_clear_pointer(&self->localized, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_book_file_parent_class)->finalize(object);
}

static void
lf_book_file_class_init(LfBookFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_book_file_finalize;
}

static void
lf_book_file_init(LfBookFile *self)
{
	self->pages = g_array_new(FALSE, FALSE, sizeof(guint32));
}

/*
 * classic_price:
 * DFRandom: next = next * 1103515245 + 12345, rand() is bits 16..30.
 * DFU keeps next in 64 bits, but those bits only depend on the low 31,
 * so 32-bit arithmetic gives the same sequence.  The price is
 * random_range_inclusive(300, 800) after seeding with the first u32.
 */
static guint
classic_price(guint32 seed)
{
	guint32 next;
	guint32 value;

	next = seed * 1103515245u + 12345u;
	value = (next >> 16) & 0x7fff;
	return value % (PRICE_MAX - PRICE_MIN + 1) + PRICE_MIN;
}

/* a fixed string field as valid UTF-8 */
static gchar *
read_text(
	LfBinReader *r,
	gsize        size
){
	g_autofree gchar *raw = NULL;

	raw = lf_bin_reader_fixed_string(r, size);
	return g_utf8_make_valid(raw != NULL ? raw : "", -1);
}

/*
 * parse:
 * ReadHeader().  DFU reports EndOfStream for a truncated header; page
 * offsets outside the file would make its tokenizer read nothing (or
 * throw), so they are rejected at load.
 */
static gboolean
parse(
	LfBookFile  *self,
	GError     **error
){
	LfBinReader r;
	g_autofree gchar *flag = NULL;
	const guint8 *data;
	gsize length;
	guint16 page_count;
	guint i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	self->title = read_text(&r, TITLE_SIZE);
	self->author = read_text(&r, AUTHOR_SIZE);
	flag = lf_bin_reader_fixed_string(&r, NAUGHTY_SIZE);
	lf_bin_reader_skip(&r, NULL_VALUES_SIZE);
	self->raw_price = lf_bin_reader_u32(&r);
	lf_bin_reader_skip(&r, 3 * sizeof(guint16));
	page_count = lf_bin_reader_u16(&r);
	if (!lf_bin_reader_check(&r, "book header", error))
		return FALSE;
	self->naughty = g_strcmp0(flag, "naughty") == 0;

	for (i = 0; i < page_count; i++) {
		guint32 offset;

		offset = lf_bin_reader_u32(&r);
		if (!lf_bin_reader_check(&r, "book page table", error))
			return FALSE;
		if ((gsize)offset >= length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "book page %u offset %u lies outside the file", i, offset);
			return FALSE;
		}
		g_array_append_val(self->pages, offset);
	}

	self->price = classic_price((guint32)data[0] | ((guint32)data[1] << 8) |
	                            ((guint32)data[2] << 16) | ((guint32)data[3] << 24));
	return TRUE;
}

gchar *
lf_book_file_message_to_filename(gint message)
{
	return g_strdup_printf("BOK%05d.TXT", message & 0xff);
}

LfBookFile *
lf_book_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfBookFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfBookFile *)g_object_new(LF_TYPE_BOOK_FILE, NULL);
	self->bytes = g_bytes_ref(bytes);
	if (!parse(self, error))
		return NULL;
	return (LfBookFile *)g_steal_pointer(&self);
}

LfBookFile *
lf_book_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GBytes) bytes = NULL;
	gsize length;

	g_return_val_if_fail(path != NULL, NULL);

	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	return lf_book_file_new_from_bytes(bytes, error);
}

const gchar *
lf_book_file_get_title(LfBookFile *self)
{
	g_return_val_if_fail(LF_IS_BOOK_FILE(self), NULL);
	return self->title;
}

const gchar *
lf_book_file_get_author(LfBookFile *self)
{
	g_return_val_if_fail(LF_IS_BOOK_FILE(self), NULL);
	return self->author;
}

gboolean
lf_book_file_is_naughty(LfBookFile *self)
{
	g_return_val_if_fail(LF_IS_BOOK_FILE(self), FALSE);
	return self->naughty;
}

guint32
lf_book_file_get_raw_price(LfBookFile *self)
{
	g_return_val_if_fail(LF_IS_BOOK_FILE(self), 0);
	return self->raw_price;
}

guint
lf_book_file_get_price(LfBookFile *self)
{
	g_return_val_if_fail(LF_IS_BOOK_FILE(self), 0);
	return self->price;
}

guint
lf_book_file_get_page_count(LfBookFile *self)
{
	g_return_val_if_fail(LF_IS_BOOK_FILE(self), 0);
	return self->pages->len;
}

guint32
lf_book_file_get_page_offset(
	LfBookFile *self,
	guint       page
){
	g_return_val_if_fail(LF_IS_BOOK_FILE(self), 0);
	if (page >= self->pages->len)
		return 0;
	return g_array_index(self->pages, guint32, page);
}

GPtrArray *
lf_book_file_get_page_tokens(
	LfBookFile  *self,
	guint        page,
	GError     **error
){
	g_autoptr(GBytes) tail = NULL;
	guint32 offset;
	gsize length;

	g_return_val_if_fail(LF_IS_BOOK_FILE(self), NULL);

	if (self->localized != NULL && page == 0) {
		GPtrArray *copy;
		guint i;

		copy = g_ptr_array_new_full(self->localized->len, (GDestroyNotify)lf_text_token_free);
		for (i = 0; i < self->localized->len; i++)
			g_ptr_array_add(copy, lf_text_token_copy(
				(const LfTextToken *)g_ptr_array_index(self->localized, i)));
		return copy;
	}
	if (page >= self->pages->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "book has no page %u (%u pages)", page, self->pages->len);
		return NULL;
	}
	offset = g_array_index(self->pages, guint32, page);
	length = g_bytes_get_size(self->bytes);
	tail = g_bytes_new_from_bytes(self->bytes, offset, length - offset);
	return lf_text_rsc_parse_tokens(tail, END_OF_PAGE, error);
}

/* --- Daggerfall Unity's localized books (M9) --- */

/* the value after "Keyword:" when @line starts with it (any case) */
static const gchar *
keyword_value(
	const gchar *line,
	const gchar *keyword
){
	gsize n;

	n = strlen(keyword);
	if (g_ascii_strncasecmp(line, keyword, n) != 0)
		return NULL;
	return line + n;
}

/* "True" / "False" in any case */
static gboolean
parse_bool(
	const gchar  *value,
	const gchar  *field,
	gboolean     *out,
	GError      **error
){
	g_autofree gchar *v = g_strstrip(g_strdup(value));

	if (g_ascii_strcasecmp(v, "true") == 0)
		*out = TRUE;
	else if (g_ascii_strcasecmp(v, "false") == 0)
		*out = FALSE;
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "localized book: %s must be True or False, not '%s'", field, v);
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_book_file_new_from_localized:
 * LocalizedBook.OpenLocalizedBookFile(): header lines up to "Content:",
 * then every line is content; each content line's RSC markup becomes
 * tokens (lf_text_rsc_tokens_from_markup()) followed by a new line.
 */
LfBookFile *
lf_book_file_new_from_localized(
	const gchar  *text,
	gssize        length,
	GError      **error
){
	g_autoptr(LfBookFile) self = NULL;
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *copy = NULL;
	gboolean content;
	guint32 zero;
	guint i;

	g_return_val_if_fail(text != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (length < 0)
		length = (gssize)strlen(text);
	if (!g_utf8_validate(text, length, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "localized book is not UTF-8");
		return NULL;
	}
	copy = g_strndup(text, (gsize)length);
	/* a byte order mark is not part of the title */
	lines = g_strsplit(g_str_has_prefix(copy, "\xEF\xBB\xBF") ? copy + 3 : copy, "\n", -1);

	self = (LfBookFile *)g_object_new(LF_TYPE_BOOK_FILE, NULL);
	self->bytes = g_bytes_new(NULL, 0);
	self->localized = g_ptr_array_new_with_free_func((GDestroyNotify)lf_text_token_free);
	content = FALSE;
	for (i = 0; lines[i] != NULL; i++) {
		gchar *line;
		const gchar *value;

		line = lines[i];
		g_strchomp(line);   /* "\r" of CRLF files */
		if (!content) {
			g_autofree gchar *trimmed = g_strstrip(g_strdup(line));

			if ((value = keyword_value(trimmed, "Title:")) != NULL) {
				g_free(self->title);
				self->title = g_strstrip(g_strdup(value));
			} else if ((value = keyword_value(trimmed, "Author:")) != NULL) {
				g_free(self->author);
				self->author = g_strstrip(g_strdup(value));
			} else if ((value = keyword_value(trimmed, "IsNaughty:")) != NULL) {
				if (!parse_bool(value, "IsNaughty", &self->naughty, error))
					return NULL;
			} else if ((value = keyword_value(trimmed, "Price:")) != NULL) {
				g_autofree gchar *v = g_strstrip(g_strdup(value));
				gchar *end;
				gint64 price;

				price = g_ascii_strtoll(v, &end, 10);
				if (v[0] == '\0' || *end != '\0' || price < 0 || price > G_MAXINT32) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "localized book: Price must be a number, not '%s'", v);
					return NULL;
				}
				self->raw_price = (guint32)price;
				self->price = (guint)price;
			} else if (keyword_value(trimmed, "Content:") != NULL) {
				content = TRUE;
			}
			/* IsUnique and WhenVarSet are accepted; loot rules do not use them yet */
		} else {
			g_autoptr(GPtrArray) tokens = NULL;
			guint t;

			tokens = lf_text_rsc_tokens_from_markup(line);
			for (t = 0; t < tokens->len; t++)
				g_ptr_array_add(self->localized, lf_text_token_copy(
					(const LfTextToken *)g_ptr_array_index(tokens, t)));
			{
				LfTextToken *nl;

				nl = g_new0(LfTextToken, 1);
				nl->type = LF_TEXT_TOKEN_NEW_LINE;
				g_ptr_array_add(self->localized, nl);
			}
		}
	}
	if (!content) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "localized book has no Content: line");
		return NULL;
	}
	if (self->title == NULL)
		self->title = g_strdup("");
	if (self->author == NULL)
		self->author = g_strdup("");
	zero = 0;
	g_array_append_val(self->pages, zero);
	return (LfBookFile *)g_steal_pointer(&self);
}
