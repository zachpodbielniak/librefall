/*
 * lf-mw-esm.c - Morrowind (TES3) plugin files: .esm / .esp records
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from the public description of the TES3 plugin layout (UESP,
 * "Morrowind Mod:Mod File Format").  A record is a 16-byte header
 * (type, data size, an unused word, flags) followed by subrecords, each
 * an 8-byte header (type, size) and its data.  The loader walks every
 * record and subrecord once, checking each size against what is left,
 * and keeps an index (offset, size, type, id); records are materialised
 * on request from that index.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define RECORD_HEADER (16u)
#define SUB_HEADER (8u)
#define HEDR_SIZE (300u)

typedef struct {
	gchar   type[5];
	gsize   offset;   /* of the subrecord's data */
	guint32 size;
} SubEntry;

typedef struct {
	gchar   type[5];
	gsize   offset;   /* of the record header */
	guint32 size;     /* of the record's subrecords */
	guint32 flags;
	gchar  *id;       /* UTF-8, nullable */
} RecordEntry;

struct _LfMwRecord {
	gint     ref_count;
	GBytes  *bytes;
	gchar    type[5];
	gsize    offset;
	guint32  flags;
	gchar   *id;
	GArray  *subs;    /* SubEntry */
};

struct _LfMwEsm {
	GObject     parent_instance;

	GBytes     *bytes;
	gchar      *label;
	gfloat      version;
	guint32     file_type;
	gchar      *author;
	gchar      *description;
	GStrv       masters;
	GArray     *records;   /* RecordEntry */
	GHashTable *by_id;     /* "TYPE:lower id" -> index + 1 */
};

G_DEFINE_BOXED_TYPE(LfMwRecord, lf_mw_record, lf_mw_record_ref, lf_mw_record_unref)
G_DEFINE_FINAL_TYPE(LfMwEsm, lf_mw_esm, G_TYPE_OBJECT)

/* --- helpers --- */

/* plugin text is Windows-1252: convert, never failing */
static gchar *
text_to_utf8(
	const guint8 *data,
	gsize         size
){
	g_autofree gchar *raw = NULL;
	gchar *converted;
	const guint8 *nul;

	nul = memchr(data, '\0', size);
	if (nul != NULL)
		size = (gsize)(nul - data);
	raw = g_strndup((const gchar *)data, size);

	/* almost every id is plain ASCII: no conversion needed */
	{
		gsize i;

		for (i = 0; i < size && (guint8)raw[i] < 0x80; i++)
			;
		if (i == size)
			return g_steal_pointer(&raw);
	}
	converted = g_convert(raw, -1, "UTF-8", "WINDOWS-1252", NULL, NULL, NULL);
	if (converted != NULL)
		return converted;
	return g_utf8_make_valid(raw, -1);
}

static void
copy_type(
	gchar        *dest,
	const guint8 *src
){
	memcpy(dest, src, 4);
	dest[4] = '\0';
}

/*
 * walk_subrecords:
 * Validates the subrecord chain of the record whose data spans
 * [@start, @start + @size) and optionally collects it.
 */
static gboolean
walk_subrecords(
	const guint8  *data,
	gsize          start,
	guint32        size,
	GArray        *out,
	const gchar   *label,
	const gchar   *record_type,
	GError       **error
){
	gsize pos;
	gsize end;

	pos = start;
	end = start + size;
	while (pos < end) {
		LfBinReader r;
		SubEntry sub;

		if (end - pos < SUB_HEADER) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: %s record at %" G_GSIZE_FORMAT " ends inside a subrecord header",
			            label, record_type, start - RECORD_HEADER);
			return FALSE;
		}
		lf_bin_reader_init(&r, data + pos, end - pos);
		copy_type(sub.type, lf_bin_reader_bytes(&r, 4));
		sub.size = lf_bin_reader_u32(&r);
		sub.offset = pos + SUB_HEADER;
		if ((guint64)sub.size > (guint64)(end - sub.offset)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: %s subrecord %s (%u bytes) runs past its record at %"
			            G_GSIZE_FORMAT, label, record_type, sub.type, sub.size,
			            start - RECORD_HEADER);
			return FALSE;
		}
		if (out != NULL)
			g_array_append_val(out, sub);
		pos = sub.offset + sub.size;
	}
	return TRUE;
}

/* the editor id of a record from its subrecords, or NULL */
static gchar *
record_id(
	const guint8 *data,
	const gchar  *type,
	GArray       *subs
){
	guint i;

	for (i = 0; i < subs->len; i++) {
		const SubEntry *sub;

		sub = &g_array_index(subs, SubEntry, i);
		if (strcmp(sub->type, "NAME") == 0 ||
		    (strcmp(type, "INFO") == 0 && strcmp(sub->type, "INAM") == 0))
			return text_to_utf8(data + sub->offset, sub->size);
		if ((strcmp(type, "SKIL") == 0 || strcmp(type, "MGEF") == 0) &&
		    strcmp(sub->type, "INDX") == 0 && sub->size >= 4) {
			LfBinReader r;

			lf_bin_reader_init(&r, data + sub->offset, sub->size);
			return g_strdup_printf("%d", lf_bin_reader_i32(&r));
		}
	}
	return NULL;
}

static gchar *
id_key(
	const gchar *type,
	const gchar *id
){
	g_autofree gchar *lower = NULL;

	lower = g_utf8_strdown(id, -1);
	return g_strdup_printf("%s:%s", type, lower);
}

/* --- LfMwRecord --- */

LfMwRecord *
lf_mw_record_ref(LfMwRecord *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_mw_record_unref(LfMwRecord *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_bytes_unref(self->bytes);
	g_free(self->id);
	g_array_unref(self->subs);
	g_free(self);
}

const gchar *
lf_mw_record_get_type_name(LfMwRecord *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->type;
}

guint32
lf_mw_record_get_flags(LfMwRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->flags;
}

gsize
lf_mw_record_get_offset(LfMwRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->offset;
}

const gchar *
lf_mw_record_get_id(LfMwRecord *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->id;
}

gboolean
lf_mw_record_is_deleted(LfMwRecord *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return (self->flags & LF_MW_RECORD_FLAG_DELETED) != 0 ||
	       lf_mw_record_find_subrecord(self, "DELE") >= 0;
}

guint
lf_mw_record_get_subrecord_count(LfMwRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->subs->len;
}

const gchar *
lf_mw_record_get_subrecord_type(
	LfMwRecord *self,
	guint       index
){
	g_return_val_if_fail(self != NULL, NULL);

	if (index >= self->subs->len)
		return NULL;
	return g_array_index(self->subs, SubEntry, index).type;
}

GBytes *
lf_mw_record_get_subrecord_data(
	LfMwRecord *self,
	guint       index
){
	const SubEntry *sub;

	g_return_val_if_fail(self != NULL, NULL);

	if (index >= self->subs->len)
		return NULL;
	sub = &g_array_index(self->subs, SubEntry, index);
	return g_bytes_new_from_bytes(self->bytes, sub->offset, sub->size);
}

gint
lf_mw_record_find_subrecord(
	LfMwRecord  *self,
	const gchar *type
){
	guint i;

	g_return_val_if_fail(self != NULL, -1);
	g_return_val_if_fail(type != NULL, -1);

	for (i = 0; i < self->subs->len; i++) {
		if (strncmp(g_array_index(self->subs, SubEntry, i).type, type, 4) == 0)
			return (gint)i;
	}
	return -1;
}

GBytes *
lf_mw_record_get_data(
	LfMwRecord  *self,
	const gchar *type
){
	gint index;

	g_return_val_if_fail(self != NULL, NULL);

	index = lf_mw_record_find_subrecord(self, type);
	if (index < 0)
		return NULL;
	return lf_mw_record_get_subrecord_data(self, (guint)index);
}

gchar *
lf_mw_record_dup_string(
	LfMwRecord  *self,
	const gchar *type
){
	gint index;
	const SubEntry *sub;

	g_return_val_if_fail(self != NULL, NULL);

	index = lf_mw_record_find_subrecord(self, type);
	if (index < 0)
		return NULL;
	sub = &g_array_index(self->subs, SubEntry, (guint)index);
	return text_to_utf8((const guint8 *)g_bytes_get_data(self->bytes, NULL) + sub->offset,
	                    sub->size);
}

/* --- LfMwEsm --- */

static void
record_entry_clear(gpointer data)
{
	g_free(((RecordEntry *)data)->id);
}

static void
lf_mw_esm_finalize(GObject *object)
{
	LfMwEsm *self;

	self = LF_MW_ESM(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->records, g_array_unref);
	g_clear_pointer(&self->by_id, g_hash_table_unref);
	g_free(self->label);
	g_free(self->author);
	g_free(self->description);
	g_strfreev(self->masters);

	G_OBJECT_CLASS(lf_mw_esm_parent_class)->finalize(object);
}

static void
lf_mw_esm_class_init(LfMwEsmClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_esm_finalize;
}

static void
lf_mw_esm_init(LfMwEsm *self)
{
	self->records = g_array_new(FALSE, TRUE, sizeof(RecordEntry));
	g_array_set_clear_func(self->records, record_entry_clear);
	self->by_id = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

/* the TES3 header record: HEDR, then MAST/DATA pairs */
static gboolean
parse_header(
	LfMwEsm  *self,
	GArray   *subs,
	GError  **error
){
	const guint8 *data;
	g_autoptr(GStrvBuilder) masters = NULL;
	gboolean have_hedr;
	guint i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, NULL);
	masters = g_strv_builder_new();
	have_hedr = FALSE;
	for (i = 0; i < subs->len; i++) {
		const SubEntry *sub;

		sub = &g_array_index(subs, SubEntry, i);
		if (strcmp(sub->type, "HEDR") == 0) {
			LfBinReader r;

			if (sub->size < HEDR_SIZE) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: HEDR is %u bytes, expected %u", self->label,
				            sub->size, HEDR_SIZE);
				return FALSE;
			}
			lf_bin_reader_init(&r, data + sub->offset, sub->size);
			self->version = lf_bin_reader_f32(&r);
			self->file_type = lf_bin_reader_u32(&r);
			self->author = text_to_utf8(lf_bin_reader_bytes(&r, 32), 32);
			self->description = text_to_utf8(lf_bin_reader_bytes(&r, 256), 256);
			have_hedr = TRUE;
		} else if (strcmp(sub->type, "MAST") == 0) {
			g_autofree gchar *master = NULL;

			master = text_to_utf8(data + sub->offset, sub->size);
			g_strv_builder_add(masters, master);
		}
	}
	if (!have_hedr) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: the TES3 record has no HEDR", self->label);
		return FALSE;
	}
	self->masters = g_strv_builder_end(masters);
	return TRUE;
}

static gboolean
parse(
	LfMwEsm  *self,
	GError  **error
){
	const guint8 *data;
	gsize length;
	gsize pos;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	if (length < RECORD_HEADER || memcmp(data, "TES3", 4) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: not a TES3 plugin (no TES3 header record)", self->label);
		return FALSE;
	}

	pos = 0;
	while (pos < length) {
		LfBinReader r;
		RecordEntry entry;
		g_autoptr(GArray) subs = NULL;
		guint index;

		if (length - pos < RECORD_HEADER) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: %" G_GSIZE_FORMAT " stray bytes after the last record",
			            self->label, length - pos);
			return FALSE;
		}
		lf_bin_reader_init(&r, data + pos, length - pos);
		copy_type(entry.type, lf_bin_reader_bytes(&r, 4));
		entry.size = lf_bin_reader_u32(&r);
		lf_bin_reader_u32(&r);
		entry.flags = lf_bin_reader_u32(&r);
		entry.offset = pos;
		entry.id = NULL;
		if ((guint64)entry.size > (guint64)(length - pos - RECORD_HEADER)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: %s record at %" G_GSIZE_FORMAT " (%u bytes) runs past the end",
			            self->label, entry.type, pos, entry.size);
			return FALSE;
		}

		subs = g_array_new(FALSE, FALSE, sizeof(SubEntry));
		if (!walk_subrecords(data, pos + RECORD_HEADER, entry.size, subs,
		                     self->label, entry.type, error))
			return FALSE;

		if (pos == 0 && !parse_header(self, subs, error))
			return FALSE;

		entry.id = record_id(data, entry.type, subs);
		index = self->records->len;
		g_array_append_val(self->records, entry);
		if (entry.id != NULL) {
			/* a later definition of the same id replaces the earlier */
			g_hash_table_replace(self->by_id, id_key(entry.type, entry.id),
			                     GUINT_TO_POINTER(index + 1));
		}
		pos += RECORD_HEADER + entry.size;
	}
	return TRUE;
}

LfMwEsm *
lf_mw_esm_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfMwEsm) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfMwEsm *)g_object_new(LF_TYPE_MW_ESM, NULL);
	self->bytes = g_bytes_ref(bytes);
	self->label = g_strdup(name != NULL ? name : "plugin");
	if (!parse(self, error))
		return NULL;
	return g_steal_pointer(&self);
}

LfMwEsm *
lf_mw_esm_new_from_file(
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
	return lf_mw_esm_new_from_bytes(bytes, base, error);
}

gfloat
lf_mw_esm_get_version(LfMwEsm *self)
{
	g_return_val_if_fail(LF_IS_MW_ESM(self), 0.0f);
	return self->version;
}

guint32
lf_mw_esm_get_file_type(LfMwEsm *self)
{
	g_return_val_if_fail(LF_IS_MW_ESM(self), 0);
	return self->file_type;
}

const gchar *
lf_mw_esm_get_author(LfMwEsm *self)
{
	g_return_val_if_fail(LF_IS_MW_ESM(self), NULL);
	return self->author;
}

const gchar *
lf_mw_esm_get_description(LfMwEsm *self)
{
	g_return_val_if_fail(LF_IS_MW_ESM(self), NULL);
	return self->description;
}

const gchar * const *
lf_mw_esm_get_masters(LfMwEsm *self)
{
	g_return_val_if_fail(LF_IS_MW_ESM(self), NULL);
	return (const gchar * const *)self->masters;
}

guint
lf_mw_esm_get_record_count(LfMwEsm *self)
{
	g_return_val_if_fail(LF_IS_MW_ESM(self), 0);
	return self->records->len;
}

LfMwRecord *
lf_mw_esm_get_record(
	LfMwEsm *self,
	guint    index
){
	const RecordEntry *entry;
	LfMwRecord *record;
	const guint8 *data;

	g_return_val_if_fail(LF_IS_MW_ESM(self), NULL);

	if (index >= self->records->len)
		return NULL;
	entry = &g_array_index(self->records, RecordEntry, index);
	data = (const guint8 *)g_bytes_get_data(self->bytes, NULL);

	record = g_new0(LfMwRecord, 1);
	record->ref_count = 1;
	record->bytes = g_bytes_ref(self->bytes);
	memcpy(record->type, entry->type, 5);
	record->offset = entry->offset;
	record->flags = entry->flags;
	record->id = g_strdup(entry->id);
	record->subs = g_array_new(FALSE, FALSE, sizeof(SubEntry));
	/* validated at load; cannot fail now */
	walk_subrecords(data, entry->offset + RECORD_HEADER, entry->size, record->subs,
	                self->label, entry->type, NULL);
	return record;
}

GStrv
lf_mw_esm_get_type_names(LfMwEsm *self)
{
	g_autoptr(GStrvBuilder) builder = NULL;
	g_autoptr(GHashTable) seen = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_MW_ESM(self), NULL);

	builder = g_strv_builder_new();
	seen = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < self->records->len; i++) {
		RecordEntry *entry;

		entry = &g_array_index(self->records, RecordEntry, i);
		if (g_hash_table_contains(seen, entry->type))
			continue;
		g_hash_table_add(seen, entry->type);
		g_strv_builder_add(builder, entry->type);
	}
	return g_strv_builder_end(builder);
}

guint
lf_mw_esm_count_type(
	LfMwEsm     *self,
	const gchar *type
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_MW_ESM(self), 0);
	g_return_val_if_fail(type != NULL, 0);

	count = 0;
	for (i = 0; i < self->records->len; i++) {
		if (strncmp(g_array_index(self->records, RecordEntry, i).type, type, 4) == 0)
			count++;
	}
	return count;
}

GPtrArray *
lf_mw_esm_get_records_of_type(
	LfMwEsm     *self,
	const gchar *type
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_MW_ESM(self), NULL);
	g_return_val_if_fail(type != NULL, NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_mw_record_unref);
	for (i = 0; i < self->records->len; i++) {
		if (strncmp(g_array_index(self->records, RecordEntry, i).type, type, 4) == 0)
			g_ptr_array_add(out, lf_mw_esm_get_record(self, i));
	}
	return out;
}

LfMwRecord *
lf_mw_esm_find(
	LfMwEsm     *self,
	const gchar *type,
	const gchar *id
){
	g_autofree gchar *key = NULL;
	gpointer value;

	g_return_val_if_fail(LF_IS_MW_ESM(self), NULL);
	g_return_val_if_fail(type != NULL && id != NULL, NULL);

	key = id_key(type, id);
	value = g_hash_table_lookup(self->by_id, key);
	if (value == NULL)
		return NULL;
	return lf_mw_esm_get_record(self, GPOINTER_TO_UINT(value) - 1);
}
