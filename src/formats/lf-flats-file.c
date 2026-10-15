/*
 * lf-flats-file.c - Daggerfall FLATS.CFG reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/FlatsFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License
 * (original author Michael Rauter, "Nystul").
 *
 * Format: text blocks separated by empty lines, six lines each:
 *   <archive> <record>      exactly one space between them
 *   <caption>
 *   <gender>
 *   <unknown2>
 *   <unknown3>
 *   <face index>
 * Every line is trimmed, but only a truly empty line separates blocks:
 * a line of spaces becomes an empty field inside the block (DFU tests
 * IsNullOrEmpty before trimming).  Lines after the sixth are ignored.
 */

#include "librefall.h"

#include <string.h>

#define FLAT_BLOCK_LINES (6)

G_DEFINE_BOXED_TYPE(LfFlatData, lf_flat_data, lf_flat_data_copy, lf_flat_data_free)

LfFlatData *
lf_flat_data_copy(const LfFlatData *data)
{
	LfFlatData *copy;

	g_return_val_if_fail(data != NULL, NULL);

	copy = g_new0(LfFlatData, 1);
	*copy = *data;
	copy->caption = g_strdup(data->caption);
	copy->gender = g_strdup(data->gender);
	return copy;
}

void
lf_flat_data_free(LfFlatData *data)
{
	if (data == NULL)
		return;
	g_free(data->caption);
	g_free(data->gender);
	g_free(data);
}

struct _LfFlatsFile {
	GObject     parent_instance;

	GPtrArray  *flats;    /* LfFlatData, file order of first definition */
	GHashTable *by_id;    /* flat id -> LfFlatData (borrowed) */
};

G_DEFINE_FINAL_TYPE(LfFlatsFile, lf_flats_file, G_TYPE_OBJECT)

static void
lf_flats_file_finalize(GObject *object)
{
	LfFlatsFile *self;

	self = LF_FLATS_FILE(object);
	g_clear_pointer(&self->by_id, g_hash_table_unref);
	g_clear_pointer(&self->flats, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_flats_file_parent_class)->finalize(object);
}

static void
lf_flats_file_class_init(LfFlatsFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_flats_file_finalize;
}

static void
lf_flats_file_init(LfFlatsFile *self)
{
	self->flats = g_ptr_array_new_with_free_func((GDestroyNotify)lf_flat_data_free);
	self->by_id = g_hash_table_new(g_direct_hash, g_direct_equal);
}

gint
lf_flats_file_flat_id(
	gint archive,
	gint record
){
	return (gint)((guint)archive << 7) + record;
}

void
lf_flats_file_reverse_flat_id(
	gint  flat_id,
	gint *archive,
	gint *record
){
	if (archive != NULL)
		*archive = flat_id >> 7;
	if (record != NULL)
		*record = flat_id & 0x7f;
}

/* int.Parse() on an already trimmed field */
static gboolean
parse_int(
	const gchar  *text,
	guint         block,
	const gchar  *what,
	gint         *out,
	GError      **error
){
	gint64 value;

	if (!g_ascii_string_to_signed(text, 10, G_MININT32, G_MAXINT32, &value, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FLATS.CFG block %u: bad %s \"%s\"", block, what, text);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

/*
 * parse_block:
 * DFU's ParseFlatData(); a short block makes DFU index past the end of
 * its line array, here it is an error.
 */
static gboolean
parse_block(
	LfFlatsFile  *self,
	GPtrArray    *lines,
	guint         block,
	GError      **error
){
	g_autoptr(LfFlatData) flat = NULL;
	g_auto(GStrv) parts = NULL;
	gint id;

	if (lines->len < FLAT_BLOCK_LINES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FLATS.CFG block %u has %u lines, expected %d",
		            block, lines->len, FLAT_BLOCK_LINES);
		return FALSE;
	}

	parts = g_strsplit((const gchar *)g_ptr_array_index(lines, 0), " ", -1);
	if (g_strv_length(parts) != 2) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FLATS.CFG block %u: expected \"archive record\", got \"%s\"",
		            block, (const gchar *)g_ptr_array_index(lines, 0));
		return FALSE;
	}

	flat = g_new0(LfFlatData, 1);
	if (!parse_int(parts[0], block, "archive", &flat->archive, error) ||
	    !parse_int(parts[1], block, "record", &flat->record, error))
		return FALSE;
	flat->caption = g_strdup((const gchar *)g_ptr_array_index(lines, 1));
	flat->gender = g_strdup((const gchar *)g_ptr_array_index(lines, 2));
	if (!parse_int((const gchar *)g_ptr_array_index(lines, 3), block, "unknown2",
	               &flat->unknown2, error) ||
	    !parse_int((const gchar *)g_ptr_array_index(lines, 4), block, "unknown3",
	               &flat->unknown3, error) ||
	    !parse_int((const gchar *)g_ptr_array_index(lines, 5), block, "face index",
	               &flat->face_index, error))
		return FALSE;

	/* the first definition of an archive/record wins */
	id = lf_flats_file_flat_id(flat->archive, flat->record);
	if (g_hash_table_contains(self->by_id, GINT_TO_POINTER(id)))
		return TRUE;
	g_hash_table_insert(self->by_id, GINT_TO_POINTER(id), flat);
	g_ptr_array_add(self->flats, g_steal_pointer(&flat));
	return TRUE;
}

/*
 * parse:
 * StringReader.ReadLine() semantics: lines end at "\r\n", "\r" or "\n".
 * Invalid UTF-8 is replaced, as Encoding.UTF8.GetString() does.
 */
static gboolean
parse(
	LfFlatsFile  *self,
	GBytes       *bytes,
	GError      **error
){
	g_autofree gchar *text = NULL;
	g_autoptr(GPtrArray) block = NULL;
	const gchar *p;
	gsize length;
	guint block_number;

	p = (const gchar *)g_bytes_get_data(bytes, &length);
	text = g_utf8_make_valid(p != NULL ? p : "", (gssize)length);
	block = g_ptr_array_new_with_free_func(g_free);
	block_number = 0;

	p = text;
	while (*p != '\0') {
		const gchar *end;
		gchar *line;

		end = p + strcspn(p, "\r\n");
		line = g_strndup(p, (gsize)(end - p));

		/* advance past the line terminator */
		if (end[0] == '\r' && end[1] == '\n')
			p = end + 2;
		else if (end[0] != '\0')
			p = end + 1;
		else
			p = end;

		if (line[0] == '\0') {
			g_free(line);
			if (block->len > 0) {
				if (!parse_block(self, block, block_number++, error))
					return FALSE;
				g_ptr_array_set_size(block, 0);
			}
			continue;
		}
		g_ptr_array_add(block, g_strstrip(line));
	}

	if (block->len > 0 && !parse_block(self, block, block_number, error))
		return FALSE;
	return TRUE;
}

LfFlatsFile *
lf_flats_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfFlatsFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfFlatsFile *)g_object_new(LF_TYPE_FLATS_FILE, NULL);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfFlatsFile *)g_steal_pointer(&self);
}

LfFlatsFile *
lf_flats_file_new_from_file(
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
	return lf_flats_file_new_from_bytes(bytes, error);
}

guint
lf_flats_file_get_count(LfFlatsFile *self)
{
	g_return_val_if_fail(LF_IS_FLATS_FILE(self), 0);
	return self->flats->len;
}

const LfFlatData *
lf_flats_file_get_flat(
	LfFlatsFile *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_FLATS_FILE(self), NULL);
	if (index >= self->flats->len)
		return NULL;
	return (const LfFlatData *)g_ptr_array_index(self->flats, index);
}

const LfFlatData *
lf_flats_file_lookup(
	LfFlatsFile *self,
	gint         archive,
	gint         record
){
	g_return_val_if_fail(LF_IS_FLATS_FILE(self), NULL);
	return (const LfFlatData *)g_hash_table_lookup(self->by_id,
	                                               GINT_TO_POINTER(lf_flats_file_flat_id(archive, record)));
}
