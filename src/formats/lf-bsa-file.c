/*
 * lf-bsa-file.c - Daggerfall BSA archive reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/BsaFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#define BSA_HEADER_SIZE      (4)
#define BSA_NAME_ENTRY_SIZE  (18)   /* 14-byte name + 32-bit size */
#define BSA_NAME_FIELD_SIZE  (14)
#define BSA_NUMBER_ENTRY_SIZE (8)   /* 32-bit id + 32-bit size */

G_DEFINE_ENUM_TYPE(LfBsaDirectoryType, lf_bsa_directory_type,
	G_DEFINE_ENUM_VALUE(LF_BSA_DIRECTORY_NAME, "name"),
	G_DEFINE_ENUM_VALUE(LF_BSA_DIRECTORY_NUMBER, "number"))

typedef struct {
	gchar   *name;
	guint32  id;
	gsize    offset;
	gsize    size;
} BsaRecord;

struct _LfBsaFile {
	GObject             parent_instance;

	gchar              *name;
	GBytes             *bytes;
	LfBsaDirectoryType  type;
	GArray             *records;   /* BsaRecord */
};

G_DEFINE_FINAL_TYPE(LfBsaFile, lf_bsa_file, G_TYPE_OBJECT)

static void
bsa_record_clear(gpointer data)
{
	g_free(((BsaRecord *)data)->name);
}

static void
lf_bsa_file_finalize(GObject *object)
{
	LfBsaFile *self;

	self = LF_BSA_FILE(object);
	g_free(self->name);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->records, g_array_unref);

	G_OBJECT_CLASS(lf_bsa_file_parent_class)->finalize(object);
}

static void
lf_bsa_file_class_init(LfBsaFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_bsa_file_finalize;
}

static void
lf_bsa_file_init(LfBsaFile *self)
{
	self->records = g_array_new(FALSE, TRUE, sizeof(BsaRecord));
	g_array_set_clear_func(self->records, bsa_record_clear);
}

/*
 * parse:
 * Reads the header and the trailing directory, then lays the records
 * out back to back after the header, checking that every record lies
 * inside the data region (between header and directory).
 */
static gboolean
parse(
	LfBsaFile  *self,
	GError    **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	gint16 count;
	guint16 type;
	gsize entry_size;
	gsize directory_size;
	gsize data_end;
	gsize offset;
	gint i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	count = lf_bin_reader_i16(&r);
	type = lf_bin_reader_u16(&r);
	if (!lf_bin_reader_check(&r, self->name, error))
		return FALSE;

	if (count < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: negative record count %d", self->name, count);
		return FALSE;
	}

	if (type == LF_BSA_DIRECTORY_NAME)
		entry_size = BSA_NAME_ENTRY_SIZE;
	else if (type == LF_BSA_DIRECTORY_NUMBER)
		entry_size = BSA_NUMBER_ENTRY_SIZE;
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: unknown directory type 0x%04x", self->name, type);
		return FALSE;
	}
	self->type = (LfBsaDirectoryType)type;

	directory_size = entry_size * (gsize)count;
	if (directory_size > length - BSA_HEADER_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: directory of %d records does not fit in %" G_GSIZE_FORMAT " bytes",
		            self->name, count, length);
		return FALSE;
	}
	data_end = length - directory_size;

	lf_bin_reader_seek(&r, data_end);
	offset = BSA_HEADER_SIZE;
	for (i = 0; i < count; i++) {
		BsaRecord rec;
		gint32 size;

		rec.name = NULL;
		rec.id = 0;

		if (self->type == LF_BSA_DIRECTORY_NAME) {
			rec.name = lf_bin_reader_fixed_string(&r, BSA_NAME_FIELD_SIZE);
			size = lf_bin_reader_i32(&r);
		} else {
			rec.id = lf_bin_reader_u32(&r);
			size = lf_bin_reader_i32(&r);
			rec.name = g_strdup_printf("%u", rec.id);
		}

		if (!lf_bin_reader_check(&r, self->name, error)) {
			g_free(rec.name);
			return FALSE;
		}
		if (size < 0 || (gsize)size > data_end - offset) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: record %d (%s) of %d bytes overruns the data region",
			            self->name, i, rec.name, size);
			g_free(rec.name);
			return FALSE;
		}

		rec.offset = offset;
		rec.size = (gsize)size;
		offset += (gsize)size;
		g_array_append_val(self->records, rec);
	}

	return TRUE;
}

LfBsaFile *
lf_bsa_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfBsaFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfBsaFile *)g_object_new(LF_TYPE_BSA_FILE, NULL);
	self->name = g_strdup(name != NULL ? name : "BSA");
	self->bytes = g_bytes_ref(bytes);

	if (!parse(self, error))
		return NULL;
	return (LfBsaFile *)g_steal_pointer(&self);
}

LfBsaFile *
lf_bsa_file_new_from_file(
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
	return lf_bsa_file_new_from_bytes(bytes, base, error);
}

const gchar *
lf_bsa_file_get_name(LfBsaFile *self)
{
	g_return_val_if_fail(LF_IS_BSA_FILE(self), NULL);
	return self->name;
}

LfBsaDirectoryType
lf_bsa_file_get_directory_type(LfBsaFile *self)
{
	g_return_val_if_fail(LF_IS_BSA_FILE(self), LF_BSA_DIRECTORY_NAME);
	return self->type;
}

guint
lf_bsa_file_get_count(LfBsaFile *self)
{
	g_return_val_if_fail(LF_IS_BSA_FILE(self), 0);
	return self->records->len;
}

static BsaRecord *
record_at(
	LfBsaFile *self,
	guint      index
){
	if (index >= self->records->len)
		return NULL;
	return &g_array_index(self->records, BsaRecord, index);
}

const gchar *
lf_bsa_file_get_record_name(
	LfBsaFile *self,
	guint      index
){
	BsaRecord *rec;

	g_return_val_if_fail(LF_IS_BSA_FILE(self), NULL);
	rec = record_at(self, index);
	return rec != NULL ? rec->name : NULL;
}

guint32
lf_bsa_file_get_record_id(
	LfBsaFile *self,
	guint      index
){
	BsaRecord *rec;

	g_return_val_if_fail(LF_IS_BSA_FILE(self), 0);
	rec = record_at(self, index);
	return rec != NULL ? rec->id : 0;
}

gsize
lf_bsa_file_get_record_size(
	LfBsaFile *self,
	guint      index
){
	BsaRecord *rec;

	g_return_val_if_fail(LF_IS_BSA_FILE(self), 0);
	rec = record_at(self, index);
	return rec != NULL ? rec->size : 0;
}

GBytes *
lf_bsa_file_get_record(
	LfBsaFile *self,
	guint      index
){
	BsaRecord *rec;

	g_return_val_if_fail(LF_IS_BSA_FILE(self), NULL);
	rec = record_at(self, index);
	if (rec == NULL)
		return NULL;

	/* a slice shares the archive's storage (and its mapping) */
	return g_bytes_new_from_bytes(self->bytes, rec->offset, rec->size);
}

gboolean
lf_bsa_file_find_by_name(
	LfBsaFile   *self,
	const gchar *name,
	guint       *out_index
){
	guint i;

	g_return_val_if_fail(LF_IS_BSA_FILE(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	for (i = 0; i < self->records->len; i++) {
		if (g_ascii_strcasecmp(g_array_index(self->records, BsaRecord, i).name, name) == 0) {
			if (out_index != NULL)
				*out_index = i;
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_bsa_file_find_by_id(
	LfBsaFile *self,
	guint32    id,
	guint     *out_index
){
	guint i;

	g_return_val_if_fail(LF_IS_BSA_FILE(self), FALSE);

	if (self->type != LF_BSA_DIRECTORY_NUMBER)
		return FALSE;

	for (i = 0; i < self->records->len; i++) {
		if (g_array_index(self->records, BsaRecord, i).id == id) {
			if (out_index != NULL)
				*out_index = i;
			return TRUE;
		}
	}
	return FALSE;
}
