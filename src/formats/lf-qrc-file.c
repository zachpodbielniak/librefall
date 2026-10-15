/*
 * lf-qrc-file.c - Daggerfall compiled quest text (*.QRC) reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Layout (docs/formats/qrc.org):
 *   0  u16           index length in bytes (6 per entry, terminator
 *                    included)
 *   2  {u16 id, u32 offset}[]   the last entry has id 0xffff and the
 *                    file length as its offset
 *   .. messages: TEXT.RSC token streams, each ending at its first 0xfe
 *
 * The message tokenizer is TEXT.RSC's (lf_text_rsc_parse_tokens()); this
 * file only owns the index, which differs from TEXT.RSC in allowing
 * duplicate ids.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define QRC_ENTRY_SIZE   (6)
#define QRC_END_ID       (0xffff)

typedef struct {
	guint  id;
	gsize  offset;
	gsize  length;   /* through the 0xfe terminator */
} QrcEntry;

struct _LfQrcFile {
	GObject  parent_instance;

	GBytes  *bytes;
	GArray  *entries;      /* QrcEntry, file order */
	guint    duplicates;
	gsize    slack;
};

G_DEFINE_FINAL_TYPE(LfQrcFile, lf_qrc_file, G_TYPE_OBJECT)

static void
lf_qrc_file_finalize(GObject *object)
{
	LfQrcFile *self;

	self = LF_QRC_FILE(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_array_unref(self->entries);

	G_OBJECT_CLASS(lf_qrc_file_parent_class)->finalize(object);
}

static void
lf_qrc_file_class_init(LfQrcFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_qrc_file_finalize;
}

static void
lf_qrc_file_init(LfQrcFile *self)
{
	self->entries = g_array_new(FALSE, TRUE, sizeof(QrcEntry));
}

/* ascending offset, for the slack computation */
static gint
compare_offsets(
	gconstpointer a,
	gconstpointer b
){
	const QrcEntry *ea;
	const QrcEntry *eb;

	ea = (const QrcEntry *)a;
	eb = (const QrcEntry *)b;
	if (ea->offset != eb->offset)
		return ea->offset < eb->offset ? -1 : 1;
	return 0;
}

/*
 * count_slack:
 * Bytes between the index and the end of the file that no message
 * span covers.  Several entries may share one message.
 */
static gsize
count_slack(
	const GArray *entries,
	gsize         data_start,
	gsize         length
){
	g_autoptr(GArray) sorted = NULL;
	gsize pos;
	gsize slack;
	guint i;

	sorted = g_array_sized_new(FALSE, FALSE, sizeof(QrcEntry), entries->len);
	g_array_append_vals(sorted, entries->data, entries->len);
	g_array_sort(sorted, compare_offsets);

	pos = data_start;
	slack = 0;
	for (i = 0; i < sorted->len; i++) {
		const QrcEntry *entry;
		gsize end;

		entry = &g_array_index(sorted, QrcEntry, i);
		if (entry->offset > pos)
			slack += entry->offset - pos;
		end = entry->offset + entry->length;
		if (end > pos)
			pos = end;
	}
	if (length > pos)
		slack += length - pos;
	return slack;
}

/*
 * parse:
 * Reads the index up to its 0xffff terminator and locates each
 * message's 0xfe terminator, failing on anything that would make a
 * message unreadable.
 */
static gboolean
parse(
	LfQrcFile  *self,
	GError    **error
){
	g_autoptr(GHashTable) seen = NULL;
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint16 index_length;
	guint count;
	guint i;
	gboolean terminated;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	index_length = lf_bin_reader_u16(&r);
	if (!lf_bin_reader_check(&r, "QRC header", error))
		return FALSE;
	if (index_length < QRC_ENTRY_SIZE || index_length % QRC_ENTRY_SIZE != 0 ||
	    (gsize)index_length + 2 > length) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "QRC index length %u does not fit the %" G_GSIZE_FORMAT "-byte file",
		            index_length, length);
		return FALSE;
	}

	seen = g_hash_table_new(g_direct_hash, g_direct_equal);
	count = index_length / QRC_ENTRY_SIZE;
	terminated = FALSE;
	for (i = 0; i < count; i++) {
		QrcEntry entry;
		const guint8 *end;
		guint32 offset;

		entry.id = lf_bin_reader_u16(&r);
		offset = lf_bin_reader_u32(&r);
		if (entry.id == QRC_END_ID) {
			terminated = TRUE;
			break;
		}
		if (offset < (guint32)index_length + 2 || offset >= length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "QRC message %u offset %u lies outside the text area",
			            entry.id, offset);
			return FALSE;
		}
		entry.offset = offset;
		end = (const guint8 *)memchr(data + offset, LF_TEXT_RSC_END_OF_RECORD,
		                             length - offset);
		if (end == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "QRC message %u has no 0xfe terminator", entry.id);
			return FALSE;
		}
		entry.length = (gsize)(end - (data + offset)) + 1;

		if (g_hash_table_contains(seen, GUINT_TO_POINTER(entry.id)))
			self->duplicates++;
		else
			g_hash_table_add(seen, GUINT_TO_POINTER(entry.id));
		g_array_append_val(self->entries, entry);
	}
	if (!terminated) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "QRC index has no 0xffff terminator");
		return FALSE;
	}

	self->slack = count_slack(self->entries, (gsize)index_length + 2, length);
	return TRUE;
}

LfQrcFile *
lf_qrc_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfQrcFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfQrcFile *)g_object_new(LF_TYPE_QRC_FILE, NULL);
	self->bytes = g_bytes_ref(bytes);
	if (!parse(self, error))
		return NULL;
	return (LfQrcFile *)g_steal_pointer(&self);
}

LfQrcFile *
lf_qrc_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;
	LfQrcFile *self;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	self = lf_qrc_file_new_from_bytes(bytes, &local);
	if (self == NULL) {
		g_set_error(error, local->domain, local->code, "%s: %s", path, local->message);
		return NULL;
	}
	return self;
}

guint
lf_qrc_file_get_record_count(LfQrcFile *self)
{
	g_return_val_if_fail(LF_IS_QRC_FILE(self), 0);
	return self->entries->len;
}

gint
lf_qrc_file_get_record_id(
	LfQrcFile *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_QRC_FILE(self), -1);
	if (index >= self->entries->len)
		return -1;
	return (gint)g_array_index(self->entries, QrcEntry, index).id;
}

gint
lf_qrc_file_find_record(
	LfQrcFile *self,
	guint      id
){
	guint i;

	g_return_val_if_fail(LF_IS_QRC_FILE(self), -1);

	for (i = 0; i < self->entries->len; i++) {
		if (g_array_index(self->entries, QrcEntry, i).id == id)
			return (gint)i;
	}
	return -1;
}

guint
lf_qrc_file_get_duplicate_count(LfQrcFile *self)
{
	g_return_val_if_fail(LF_IS_QRC_FILE(self), 0);
	return self->duplicates;
}

gsize
lf_qrc_file_get_slack_bytes(LfQrcFile *self)
{
	g_return_val_if_fail(LF_IS_QRC_FILE(self), 0);
	return self->slack;
}

GBytes *
lf_qrc_file_get_record_bytes(
	LfQrcFile *self,
	guint      index
){
	const QrcEntry *entry;

	g_return_val_if_fail(LF_IS_QRC_FILE(self), NULL);

	if (index >= self->entries->len)
		return NULL;
	entry = &g_array_index(self->entries, QrcEntry, index);
	return g_bytes_new_from_bytes(self->bytes, entry->offset, entry->length);
}

GPtrArray *
lf_qrc_file_get_tokens(
	LfQrcFile  *self,
	guint       index,
	GError    **error
){
	g_autoptr(GBytes) record = NULL;

	g_return_val_if_fail(LF_IS_QRC_FILE(self), NULL);

	record = lf_qrc_file_get_record_bytes(self, index);
	if (record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "QRC has no entry %u", index);
		return NULL;
	}
	return lf_text_rsc_parse_tokens(record, LF_TEXT_RSC_END_OF_RECORD, error);
}

GPtrArray *
lf_qrc_file_get_tokens_by_id(
	LfQrcFile  *self,
	guint       id,
	GError    **error
){
	gint index;

	g_return_val_if_fail(LF_IS_QRC_FILE(self), NULL);

	index = lf_qrc_file_find_record(self, id);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "QRC has no message %u", id);
		return NULL;
	}
	return lf_qrc_file_get_tokens(self, (guint)index, error);
}

/* characters a quest symbol name may contain */
static gboolean
is_symbol_char(guint8 c)
{
	return g_ascii_isalnum((gchar)c) || c == '.';
}

/*
 * lf_qrc_file_get_variables:
 * Scans the raw message bytes (macros never span formatting codes):
 * a run of '_' or '=' starts a macro, symbol characters follow, and a
 * single '_' closes it.  Anything else restarts the scan.
 */
gchar **
lf_qrc_file_get_variables(
	LfQrcFile *self,
	guint      index
){
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GPtrArray) names = NULL;
	const guint8 *data;
	gsize length;
	gsize i;

	g_return_val_if_fail(LF_IS_QRC_FILE(self), NULL);

	record = lf_qrc_file_get_record_bytes(self, index);
	if (record == NULL)
		return NULL;
	data = (const guint8 *)g_bytes_get_data(record, &length);
	names = g_ptr_array_new_with_free_func(g_free);

	i = 0;
	while (i < length) {
		gsize start;
		gsize end;

		if (data[i] != '_' && data[i] != '=') {
			i++;
			continue;
		}
		/* the leading decoration */
		while (i < length && (data[i] == '_' || data[i] == '='))
			i++;
		start = i;
		while (i < length && is_symbol_char(data[i]))
			i++;
		end = i;
		if (end > start && i < length && data[i] == '_') {
			g_autofree gchar *name = NULL;
			guint k;
			gboolean dup;

			name = g_strndup((const gchar *)data + start, end - start);
			dup = FALSE;
			for (k = 0; k < names->len && !dup; k++)
				dup = g_strcmp0((const gchar *)g_ptr_array_index(names, k), name) == 0;
			if (!dup)
				g_ptr_array_add(names, g_steal_pointer(&name));
			i++;
		}
	}
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&names), FALSE);
}
