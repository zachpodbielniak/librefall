/*
 * lf-rumor-file.c - Daggerfall RUMOR.DAT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/RumorFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Record layout (repeated to the end of the file):
 *   0   u16 faction1        2   u16 faction2       4  u32 type
 *   8   u8  region          9   u8  flags         10  u8  quest id
 *   11  char[9] quest name  20  u16 unknown       22  u32 NPC id
 *   26  u32 text length     30  u32 time limit    34  u8[length] text
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#define QUEST_NAME_SIZE (9)

G_DEFINE_ENUM_TYPE(LfRumorType, lf_rumor_type,
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_PLAGUE, "plague"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_FAMINE, "famine"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_WITCH_BURNINGS, "witch-burnings"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_CRIME_WAVE, "crime-wave"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_NEW_RULER, "new-ruler"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_PERSECUTED_TEMPLE, "persecuted-temple"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_ALLIANCE_SIGN, "alliance-sign"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_ENEMY_SIGN, "enemy-sign"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_WAR_SIGN, "war-sign"),
	G_DEFINE_ENUM_VALUE(LF_RUMOR_TYPE_FACTION, "faction"))

G_DEFINE_BOXED_TYPE(LfRumorRecord, lf_rumor_record, lf_rumor_record_copy, lf_rumor_record_free)

LfRumorRecord *
lf_rumor_record_copy(const LfRumorRecord *record)
{
	LfRumorRecord *copy;

	g_return_val_if_fail(record != NULL, NULL);

	copy = g_new0(LfRumorRecord, 1);
	*copy = *record;
	copy->quest_name = g_strdup(record->quest_name);
	copy->text = record->text != NULL ? g_bytes_ref(record->text) : NULL;
	return copy;
}

void
lf_rumor_record_free(LfRumorRecord *record)
{
	if (record == NULL)
		return;
	g_free(record->quest_name);
	g_clear_pointer(&record->text, g_bytes_unref);
	g_free(record);
}

GPtrArray *
lf_rumor_record_get_tokens(
	const LfRumorRecord  *record,
	GError              **error
){
	g_return_val_if_fail(record != NULL, NULL);
	g_return_val_if_fail(record->text != NULL, NULL);
	return lf_text_rsc_parse_tokens(record->text, -1, error);
}

struct _LfRumorFile {
	GObject    parent_instance;

	GPtrArray *records;   /* LfRumorRecord */
};

G_DEFINE_FINAL_TYPE(LfRumorFile, lf_rumor_file, G_TYPE_OBJECT)

static void
lf_rumor_file_finalize(GObject *object)
{
	LfRumorFile *self;

	self = LF_RUMOR_FILE(object);
	g_clear_pointer(&self->records, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_rumor_file_parent_class)->finalize(object);
}

static void
lf_rumor_file_class_init(LfRumorFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_rumor_file_finalize;
}

static void
lf_rumor_file_init(LfRumorFile *self)
{
	self->records = g_ptr_array_new_with_free_func((GDestroyNotify)lf_rumor_record_free);
}

/*
 * parse:
 * ReadRumors().  DFU's BinaryReader throws on a truncated record; the
 * same is an error here.  The text bytes are a slice of @bytes.
 */
static gboolean
parse(
	LfRumorFile  *self,
	GBytes       *bytes,
	GError      **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	while (lf_bin_reader_remaining(&r) > 0) {
		g_autoptr(LfRumorRecord) rec = NULL;
		g_autofree gchar *name = NULL;
		guint32 text_length;

		rec = g_new0(LfRumorRecord, 1);
		rec->faction1 = lf_bin_reader_u16(&r);
		rec->faction2 = lf_bin_reader_u16(&r);
		rec->type = lf_bin_reader_u32(&r);
		rec->region = lf_bin_reader_u8(&r);
		rec->flags = lf_bin_reader_u8(&r);
		rec->quest_id = lf_bin_reader_u8(&r);
		name = lf_bin_reader_fixed_string(&r, QUEST_NAME_SIZE);
		rec->unknown = lf_bin_reader_u16(&r);
		rec->npc_id = lf_bin_reader_u32(&r);
		text_length = lf_bin_reader_u32(&r);
		rec->time_limit = lf_bin_reader_u32(&r);
		if (!lf_bin_reader_check(&r, "RUMOR.DAT record header", error))
			return FALSE;

		if ((gsize)text_length > lf_bin_reader_remaining(&r)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "RUMOR.DAT record %u: text of %u bytes runs past the end of the file",
			            self->records->len, text_length);
			return FALSE;
		}
		rec->quest_name = g_utf8_make_valid(name != NULL ? name : "", -1);
		rec->text = g_bytes_new_from_bytes(bytes, lf_bin_reader_tell(&r), text_length);
		lf_bin_reader_skip(&r, text_length);
		g_ptr_array_add(self->records, g_steal_pointer(&rec));
	}
	return TRUE;
}

LfRumorFile *
lf_rumor_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfRumorFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfRumorFile *)g_object_new(LF_TYPE_RUMOR_FILE, NULL);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfRumorFile *)g_steal_pointer(&self);
}

LfRumorFile *
lf_rumor_file_new_from_file(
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
	return lf_rumor_file_new_from_bytes(bytes, error);
}

guint
lf_rumor_file_get_count(LfRumorFile *self)
{
	g_return_val_if_fail(LF_IS_RUMOR_FILE(self), 0);
	return self->records->len;
}

const LfRumorRecord *
lf_rumor_file_get_record(
	LfRumorFile *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_RUMOR_FILE(self), NULL);
	if (index >= self->records->len)
		return NULL;
	return (const LfRumorRecord *)g_ptr_array_index(self->records, index);
}
