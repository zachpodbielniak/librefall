/*
 * lf-pak-file.c - CLIMATE.PAK / POLITIC.PAK world map reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/PakFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define PAK_BUFFER_LENGTH (LF_PAK_WIDTH * LF_PAK_HEIGHT)

struct _LfPakFile {
	GObject  parent_instance;

	guint8  *grid;   /* PAK_BUFFER_LENGTH bytes, owned */
};

G_DEFINE_FINAL_TYPE(LfPakFile, lf_pak_file, G_TYPE_OBJECT)

static void
lf_pak_file_finalize(GObject *object)
{
	LfPakFile *self;

	self = LF_PAK_FILE(object);
	g_free(self->grid);

	G_OBJECT_CLASS(lf_pak_file_parent_class)->finalize(object);
}

static void
lf_pak_file_class_init(LfPakFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_pak_file_finalize;
}

static void
lf_pak_file_init(LfPakFile *self)
{
	self->grid = g_new0(guint8, PAK_BUFFER_LENGTH);
}

/*
 * unpack:
 * Expands every row.  Row r's runs start at the offset stored in the
 * r-th entry of the table at the start of the file and are read until
 * the row holds LF_PAK_WIDTH bytes.
 *
 * DFU writes a run that overshoots the row end into the following row,
 * where the next row's decode overwrites it again; only the last row's
 * overshoot throws.  Dropping the overshoot gives the same grid for
 * every row and keeps a hostile last row from failing.  Zero-length
 * runs still consume their three bytes, so a row without enough data
 * runs off the end of the file and fails instead of looping.
 */
static gboolean
unpack(
	LfPakFile     *self,
	const guint8  *data,
	gsize          length,
	const gchar   *name,
	GError       **error
){
	LfBinReader table;
	LfBinReader row_reader;
	guint row;

	lf_bin_reader_init(&table, data, length);
	lf_bin_reader_init(&row_reader, data, length);

	for (row = 0; row < LF_PAK_HEIGHT; row++) {
		guint32 offset;
		guint8 *dst;
		guint row_pos;

		offset = lf_bin_reader_u32(&table);
		if (!lf_bin_reader_check(&table, name, error))
			return FALSE;

		if (!lf_bin_reader_seek(&row_reader, (gsize)offset)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: row %u offset %u is past the end of the file",
			            name, row, offset);
			return FALSE;
		}

		dst = self->grid + (gsize)row * LF_PAK_WIDTH;
		row_pos = 0;
		while (row_pos < LF_PAK_WIDTH) {
			guint16 count;
			guint8 value;
			guint n;

			count = lf_bin_reader_u16(&row_reader);
			value = lf_bin_reader_u8(&row_reader);
			if (!lf_bin_reader_check(&row_reader, name, error))
				return FALSE;

			n = MIN((guint)count, LF_PAK_WIDTH - row_pos);
			memset(dst + row_pos, value, n);
			row_pos += count;
		}
	}
	return TRUE;
}

LfPakFile *
lf_pak_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfPakFile) self = NULL;
	const guint8 *data;
	gsize length;

	g_return_val_if_fail(bytes != NULL, NULL);

	if (name == NULL)
		name = "PAK";

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	self = (LfPakFile *)g_object_new(LF_TYPE_PAK_FILE, NULL);
	if (!unpack(self, data, length, name, error))
		return NULL;
	return (LfPakFile *)g_steal_pointer(&self);
}

LfPakFile *
lf_pak_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *base = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;

	bytes = g_mapped_file_get_bytes(mapped);
	base = g_path_get_basename(path);
	return lf_pak_file_new_from_bytes(bytes, base, error);
}

gint
lf_pak_file_get_value(
	LfPakFile *self,
	gint       x,
	gint       y
){
	g_return_val_if_fail(LF_IS_PAK_FILE(self), -1);

	if (x < 0 || x >= LF_PAK_WIDTH || y < 0 || y >= LF_PAK_HEIGHT)
		return -1;
	return (gint)self->grid[(gsize)y * LF_PAK_WIDTH + (gsize)x];
}

gboolean
lf_pak_file_set_value(
	LfPakFile *self,
	gint       x,
	gint       y,
	guint8     value
){
	g_return_val_if_fail(LF_IS_PAK_FILE(self), FALSE);

	if (x < 0 || x >= LF_PAK_WIDTH || y < 0 || y >= LF_PAK_HEIGHT)
		return FALSE;
	self->grid[(gsize)y * LF_PAK_WIDTH + (gsize)x] = value;
	return TRUE;
}

const guint8 *
lf_pak_file_get_data(
	LfPakFile *self,
	gsize     *n_bytes
){
	g_return_val_if_fail(LF_IS_PAK_FILE(self), NULL);

	if (n_bytes != NULL)
		*n_bytes = PAK_BUFFER_LENGTH;
	return self->grid;
}
