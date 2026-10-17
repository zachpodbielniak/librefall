/*
 * lf-mw-bsa.c - Morrowind (TES3) BSA archives
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from the public description of the TES3 BSA layout (UESP,
 * "Morrowind Mod:BSA File Format").  All offsets are validated while
 * the directory is read, so lookups and extraction afterwards cannot
 * leave the mapped file.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define BSA_HEADER_SIZE (12u)

typedef struct {
	gchar   *name;     /* forward slashes, lower case */
	guint32  size;
	guint32  offset;   /* from the start of the data section */
	guint32  hash_low;
	guint32  hash_high;
} BsaEntry;

struct _LfMwBsa {
	GObject     parent_instance;

	GBytes     *bytes;
	gchar      *label;
	gsize       data_start;
	GArray     *entries;  /* BsaEntry */
	GHashTable *by_name;  /* normalized name -> index + 1 */
};

G_DEFINE_FINAL_TYPE(LfMwBsa, lf_mw_bsa, G_TYPE_OBJECT)

static void
entry_clear(gpointer data)
{
	BsaEntry *entry;

	entry = (BsaEntry *)data;
	g_free(entry->name);
}

static void
lf_mw_bsa_finalize(GObject *object)
{
	LfMwBsa *self;

	self = LF_MW_BSA(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->entries, g_array_unref);
	g_clear_pointer(&self->by_name, g_hash_table_unref);
	g_free(self->label);

	G_OBJECT_CLASS(lf_mw_bsa_parent_class)->finalize(object);
}

static void
lf_mw_bsa_class_init(LfMwBsaClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_bsa_finalize;
}

static void
lf_mw_bsa_init(LfMwBsa *self)
{
	self->entries = g_array_new(FALSE, TRUE, sizeof(BsaEntry));
	g_array_set_clear_func(self->entries, entry_clear);
	self->by_name = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

gchar *
lf_mw_bsa_normalize_name(const gchar *name)
{
	gchar *out;
	gchar *p;
	const gchar *start;

	g_return_val_if_fail(name != NULL, NULL);

	start = name;
	while (*start == '/' || *start == '\\')
		start++;
	out = g_ascii_strdown(start, -1);
	for (p = out; *p != '\0'; p++) {
		if (*p == '\\')
			*p = '/';
	}
	return out;
}

void
lf_mw_bsa_hash_name(
	const gchar *name,
	guint32     *out_low,
	guint32     *out_high
){
	g_autofree gchar *norm = NULL;
	gsize len;
	gsize half;
	gsize i;
	guint32 sum;
	guint off;

	g_return_if_fail(name != NULL);
	g_return_if_fail(out_low != NULL && out_high != NULL);

	/* the archive hashes the stored form: lower case, backslashes */
	norm = lf_mw_bsa_normalize_name(name);
	for (i = 0; norm[i] != '\0'; i++) {
		if (norm[i] == '/')
			norm[i] = '\\';
	}

	len = strlen(norm);
	half = len / 2;

	sum = 0;
	off = 0;
	for (i = 0; i < half; i++) {
		sum ^= (guint32)(guint8)norm[i] << (off & 0x1f);
		off += 8;
	}
	*out_low = sum;

	sum = 0;
	off = 0;
	for (i = half; i < len; i++) {
		guint32 temp;
		guint n;

		temp = (guint32)(guint8)norm[i] << (off & 0x1f);
		sum ^= temp;
		n = temp & 0x1f;
		if (n != 0)
			sum = (sum >> n) | (sum << (32 - n));
		off += 8;
	}
	*out_high = sum;
}

/*
 * parse:
 * Header, then the three per-file tables.  The hash table offset is
 * relative to the end of the 12-byte header; the name block sits
 * between the name offsets and the hash table; data follows the hashes.
 */
static gboolean
parse(
	LfMwBsa  *self,
	GError  **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint32 version;
	guint32 hash_offset;
	guint32 count;
	gsize names_start;
	gsize names_end;
	gsize hashes_start;
	guint32 i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	version = lf_bin_reader_u32(&r);
	hash_offset = lf_bin_reader_u32(&r);
	count = lf_bin_reader_u32(&r);
	if (!lf_bin_reader_check(&r, self->label, error))
		return FALSE;

	if (version != LF_MW_BSA_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: not a TES3 BSA (version 0x%x, expected 0x100)", self->label, version);
		return FALSE;
	}

	/* each file needs 8 (record) + 4 (name offset) + 1 (name) + 8 (hash) */
	if ((guint64)count * 21 > length || (guint64)BSA_HEADER_SIZE + hash_offset > length ||
	    (guint64)hash_offset < (guint64)count * 12) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: %u files with hash table at %u do not fit %" G_GSIZE_FORMAT " bytes",
		            self->label, count, hash_offset, length);
		return FALSE;
	}

	names_start = BSA_HEADER_SIZE + (gsize)count * 12;
	names_end = BSA_HEADER_SIZE + (gsize)hash_offset;
	hashes_start = names_end;
	self->data_start = hashes_start + (gsize)count * 8;
	if (self->data_start > length) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: hash table runs past the end of the archive", self->label);
		return FALSE;
	}

	g_array_set_size(self->entries, count);
	for (i = 0; i < count; i++) {
		BsaEntry *entry;
		guint32 name_offset;
		gsize name_pos;
		const guint8 *name_bytes;
		const guint8 *nul;
		g_autofree gchar *raw = NULL;

		entry = &g_array_index(self->entries, BsaEntry, i);

		lf_bin_reader_seek(&r, BSA_HEADER_SIZE + (gsize)i * 8);
		entry->size = lf_bin_reader_u32(&r);
		entry->offset = lf_bin_reader_u32(&r);
		lf_bin_reader_seek(&r, BSA_HEADER_SIZE + (gsize)count * 8 + (gsize)i * 4);
		name_offset = lf_bin_reader_u32(&r);
		lf_bin_reader_seek(&r, hashes_start + (gsize)i * 8);
		entry->hash_low = lf_bin_reader_u32(&r);
		entry->hash_high = lf_bin_reader_u32(&r);
		if (!lf_bin_reader_check(&r, self->label, error))
			return FALSE;

		if ((guint64)self->data_start + entry->offset + entry->size > length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: file %u (%u bytes at %u) runs past the end of the archive",
			            self->label, i, entry->size, entry->offset);
			return FALSE;
		}

		name_pos = names_start + name_offset;
		if (name_offset >= names_end - names_start) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: file %u has its name outside the name block", self->label, i);
			return FALSE;
		}
		name_bytes = data + name_pos;
		nul = memchr(name_bytes, '\0', names_end - name_pos);
		if (nul == NULL || nul == name_bytes) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: file %u has an empty or unterminated name", self->label, i);
			return FALSE;
		}

		raw = g_strndup((const gchar *)name_bytes, (gsize)(nul - name_bytes));
		entry->name = lf_mw_bsa_normalize_name(raw);
		/* the first occurrence of a duplicated name wins */
		if (!g_hash_table_contains(self->by_name, entry->name))
			g_hash_table_insert(self->by_name, g_strdup(entry->name), GUINT_TO_POINTER(i + 1));
	}
	return TRUE;
}

LfMwBsa *
lf_mw_bsa_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfMwBsa) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfMwBsa *)g_object_new(LF_TYPE_MW_BSA, NULL);
	self->bytes = g_bytes_ref(bytes);
	self->label = g_strdup(name != NULL ? name : "BSA");
	if (!parse(self, error))
		return NULL;
	return g_steal_pointer(&self);
}

LfMwBsa *
lf_mw_bsa_new_from_file(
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
	return lf_mw_bsa_new_from_bytes(bytes, base, error);
}

guint
lf_mw_bsa_get_count(LfMwBsa *self)
{
	g_return_val_if_fail(LF_IS_MW_BSA(self), 0);
	return self->entries->len;
}

const gchar *
lf_mw_bsa_get_name(
	LfMwBsa *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_MW_BSA(self), NULL);

	if (index >= self->entries->len)
		return NULL;
	return g_array_index(self->entries, BsaEntry, index).name;
}

guint32
lf_mw_bsa_get_size(
	LfMwBsa *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_MW_BSA(self), 0);

	if (index >= self->entries->len)
		return 0;
	return g_array_index(self->entries, BsaEntry, index).size;
}

gboolean
lf_mw_bsa_get_hash(
	LfMwBsa *self,
	guint    index,
	guint32 *out_low,
	guint32 *out_high
){
	const BsaEntry *entry;

	g_return_val_if_fail(LF_IS_MW_BSA(self), FALSE);

	if (index >= self->entries->len)
		return FALSE;
	entry = &g_array_index(self->entries, BsaEntry, index);
	if (out_low != NULL)
		*out_low = entry->hash_low;
	if (out_high != NULL)
		*out_high = entry->hash_high;
	return TRUE;
}

gint
lf_mw_bsa_find(
	LfMwBsa     *self,
	const gchar *name
){
	g_autofree gchar *norm = NULL;
	gpointer value;

	g_return_val_if_fail(LF_IS_MW_BSA(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	norm = lf_mw_bsa_normalize_name(name);
	value = g_hash_table_lookup(self->by_name, norm);
	return value != NULL ? (gint)GPOINTER_TO_UINT(value) - 1 : -1;
}

GBytes *
lf_mw_bsa_get_data(
	LfMwBsa *self,
	guint    index
){
	const BsaEntry *entry;

	g_return_val_if_fail(LF_IS_MW_BSA(self), NULL);

	if (index >= self->entries->len)
		return NULL;
	entry = &g_array_index(self->entries, BsaEntry, index);
	return g_bytes_new_from_bytes(self->bytes, self->data_start + entry->offset, entry->size);
}

GBytes *
lf_mw_bsa_extract(
	LfMwBsa      *self,
	const gchar  *name,
	GError      **error
){
	gint index;

	g_return_val_if_fail(LF_IS_MW_BSA(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	index = lf_mw_bsa_find(self, name);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: no file \"%s\"", self->label, name);
		return NULL;
	}
	return lf_mw_bsa_get_data(self, (guint)index);
}
