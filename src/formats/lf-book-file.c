/*
 * lf-book-file.c - Daggerfall BOOKS/BOK*.TXT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/BookFile.cs and the
 * generator of Assets/Scripts/API/DFRandom.cs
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
