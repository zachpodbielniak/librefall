/*
 * lf-spells-std.c - Daggerfall SPELLS.STD standard spell list reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity,
 * Assets/Scripts/Utility/DaggerfallSpellReader.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Record layout (89 bytes):
 *   0   (i8 type, i8 subtype)[3]
 *   6   u8 element     7  u8 range type     8  u16 cost
 *   10  u8[4] unused
 *   14  (u8 base, mod, per level)[3]          durations
 *   23  (u8 base, mod, per level)[3]          chances
 *   32  (u8 base low, base high, level low, level high, per level)[3]
 *   47  char[25] name  72 u8 icon  73 u8 index  74 u8[15] unused
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#define SPELLS_STD_NAME     "SPELLS.STD"
#define SPELL_NAME_SIZE     (25)
#define SPELL_GAP1          (4)
#define SPELL_GAP2          (15)

G_DEFINE_BOXED_TYPE(LfSpellRecord, lf_spell_record, lf_spell_record_copy, lf_spell_record_free)

LfSpellRecord *
lf_spell_record_copy(const LfSpellRecord *record)
{
	LfSpellRecord *copy;

	g_return_val_if_fail(record != NULL, NULL);

	copy = g_new0(LfSpellRecord, 1);
	*copy = *record;
	copy->name = g_strdup(record->name);
	return copy;
}

void
lf_spell_record_free(LfSpellRecord *record)
{
	if (record == NULL)
		return;
	g_free(record->name);
	g_free(record);
}

const LfSpellEffect *
lf_spell_record_get_effect(
	const LfSpellRecord *record,
	guint                slot
){
	g_return_val_if_fail(record != NULL, NULL);
	if (slot >= LF_SPELL_EFFECT_COUNT)
		return NULL;
	return &record->effects[slot];
}

gboolean
lf_spell_record_has_effects(const LfSpellRecord *record)
{
	guint i;

	g_return_val_if_fail(record != NULL, FALSE);
	for (i = 0; i < LF_SPELL_EFFECT_COUNT; i++) {
		if (record->effects[i].type > -1)
			return TRUE;
	}
	return FALSE;
}

struct _LfSpellsStd {
	GObject    parent_instance;

	GPtrArray *records;   /* LfSpellRecord */
};

G_DEFINE_FINAL_TYPE(LfSpellsStd, lf_spells_std, G_TYPE_OBJECT)

static void
lf_spells_std_finalize(GObject *object)
{
	LfSpellsStd *self;

	self = LF_SPELLS_STD(object);
	g_clear_pointer(&self->records, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_spells_std_parent_class)->finalize(object);
}

static void
lf_spells_std_class_init(LfSpellsStdClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_spells_std_finalize;
}

static void
lf_spells_std_init(LfSpellsStd *self)
{
	self->records = g_ptr_array_new_with_free_func((GDestroyNotify)lf_spell_record_free);
}

/*
 * read_record:
 * ReadSpellData().  DFU compares the signed type with 0xff to decide
 * whether a subtype byte follows, which is never true, so every record
 * carries all six type bytes; that is what is read here.
 */
static LfSpellRecord *
read_record(LfBinReader *r)
{
	LfSpellRecord *rec;
	g_autofree gchar *name = NULL;
	guint i;

	rec = g_new0(LfSpellRecord, 1);
	for (i = 0; i < LF_SPELL_EFFECT_COUNT; i++) {
		rec->effects[i].type = lf_bin_reader_i8(r);
		rec->effects[i].subtype = lf_bin_reader_i8(r);
	}
	rec->element = lf_bin_reader_u8(r);
	rec->range_type = lf_bin_reader_u8(r);
	rec->cost = lf_bin_reader_u16(r);
	lf_bin_reader_skip(r, SPELL_GAP1);

	for (i = 0; i < LF_SPELL_EFFECT_COUNT; i++) {
		rec->effects[i].duration_base = lf_bin_reader_u8(r);
		rec->effects[i].duration_mod = lf_bin_reader_u8(r);
		rec->effects[i].duration_per_level = lf_bin_reader_u8(r);
	}
	for (i = 0; i < LF_SPELL_EFFECT_COUNT; i++) {
		rec->effects[i].chance_base = lf_bin_reader_u8(r);
		rec->effects[i].chance_mod = lf_bin_reader_u8(r);
		rec->effects[i].chance_per_level = lf_bin_reader_u8(r);
	}
	for (i = 0; i < LF_SPELL_EFFECT_COUNT; i++) {
		rec->effects[i].magnitude_base_low = lf_bin_reader_u8(r);
		rec->effects[i].magnitude_base_high = lf_bin_reader_u8(r);
		rec->effects[i].magnitude_level_base = lf_bin_reader_u8(r);
		rec->effects[i].magnitude_level_high = lf_bin_reader_u8(r);
		rec->effects[i].magnitude_per_level = lf_bin_reader_u8(r);
	}

	name = lf_bin_reader_fixed_string(r, SPELL_NAME_SIZE);
	rec->name = g_utf8_make_valid(name != NULL ? name : "", -1);
	rec->icon = lf_bin_reader_u8(r);
	rec->index = lf_bin_reader_u8(r);
	lf_bin_reader_skip(r, SPELL_GAP2);
	return rec;
}

/*
 * parse:
 * DFU stops silently before a trailing partial record; a partial
 * record means the file is damaged, so it is an error here.  Records
 * without any effect are kept (lf_spell_record_has_effects() tells);
 * DFU drops them but then reads the rest of the file misaligned.
 */
static gboolean
parse(
	LfSpellsStd  *self,
	GBytes       *bytes,
	GError      **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	gsize count;
	gsize i;

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	if (length % LF_SPELLS_STD_RECORD_SIZE != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "SPELLS.STD is %" G_GSIZE_FORMAT " bytes, not a multiple of %d",
		            length, LF_SPELLS_STD_RECORD_SIZE);
		return FALSE;
	}

	lf_bin_reader_init(&r, data, length);
	count = length / LF_SPELLS_STD_RECORD_SIZE;
	for (i = 0; i < count; i++)
		g_ptr_array_add(self->records, read_record(&r));
	return lf_bin_reader_check(&r, "SPELLS.STD record", error);
}

gchar *
lf_spells_std_find(const gchar *arena2)
{
	g_autofree gchar *parent = NULL;
	gchar *path;

	g_return_val_if_fail(arena2 != NULL, NULL);

	path = lf_fs_find_child_ci(arena2, SPELLS_STD_NAME);
	if (path != NULL)
		return path;
	parent = g_path_get_dirname(arena2);
	return lf_fs_find_child_ci(parent, SPELLS_STD_NAME);
}

LfSpellsStd *
lf_spells_std_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfSpellsStd) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfSpellsStd *)g_object_new(LF_TYPE_SPELLS_STD, NULL);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfSpellsStd *)g_steal_pointer(&self);
}

LfSpellsStd *
lf_spells_std_new_from_file(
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
	return lf_spells_std_new_from_bytes(bytes, error);
}

guint
lf_spells_std_get_count(LfSpellsStd *self)
{
	g_return_val_if_fail(LF_IS_SPELLS_STD(self), 0);
	return self->records->len;
}

const LfSpellRecord *
lf_spells_std_get_record(
	LfSpellsStd *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_SPELLS_STD(self), NULL);
	if (index >= self->records->len)
		return NULL;
	return (const LfSpellRecord *)g_ptr_array_index(self->records, index);
}

const LfSpellRecord *
lf_spells_std_lookup(
	LfSpellsStd *self,
	guint        spell_index
){
	guint i;

	g_return_val_if_fail(LF_IS_SPELLS_STD(self), NULL);
	for (i = 0; i < self->records->len; i++) {
		const LfSpellRecord *rec;

		rec = (const LfSpellRecord *)g_ptr_array_index(self->records, i);
		if (rec->index == spell_index)
			return rec;
	}
	return NULL;
}
