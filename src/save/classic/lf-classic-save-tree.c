/*
 * lf-classic-save-tree.c - classic Daggerfall SAVETREE.DAT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's API/Save/SaveTree.cs, SaveTreeHeader.cs,
 * SaveTreeBuildingRecords.cs and SaveTreeBaseRecord.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).
 *
 * Layout: a 19-byte header, a length-prefixed block of 26-byte building
 * records, then length-prefixed records to the end of the file.  Every
 * read is bounds checked; the DFU quirks that matter for real saves
 * (skipped empty records, the stop on a record that would end at or
 * past the end, light lengths times 39, dropped duplicate ids) are kept.
 * Unlike DFU, parent links that would form a cycle are cut so walking
 * the tree always terminates, and a failed record (too short for its
 * root, so its id reads as 0) is never a parent.
 */

#include "librefall.h"
#include "save/classic/lf-classic-save-tree.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfClassicRecordType, lf_classic_record_type,
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_NULL, "null"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_WORLD, "world"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_CHARACTER, "character"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_CHARACTER_POSITION, "character-position"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_CHARACTER_CAMERA, "character-camera"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_INTERACTABLE_3D_OBJECT, "interactable-3d-object"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_LIGHT, "light"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_NPC_FLAT, "npc-flat"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_SPELL, "spell"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_GUILD_MEMBERSHIP, "guild-membership"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_DISEASE_OR_POISON, "disease-or-poison"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_CLASS, "unused-class"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_KEYWORD, "unused-keyword"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_QBN_DATA, "qbn-data"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_KEY_HOLDER, "unused-key-holder"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_QUEST_HOLDER, "quest-holder"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_NPC, "unused-npc"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_ENEMY_MOBILE, "enemy-mobile"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_TRAP, "trap"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_TRAPPED_SOUL, "trapped-soul"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_SPELLCASTING_CREATURE_LIST_HEAD,
	                    "spellcasting-creature-list-head"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_OPTIONS, "options"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_LOGBOOK, "logbook"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_BANK_ACCOUNT, "bank-account"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_BANK_INFO, "unused-bank-info"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_SAFETY_BOX, "unused-safety-box"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_OLD_CLASS, "old-class"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_OLD_GUILD, "old-guild"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_BLESS, "unused-bless"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_POTION, "potion"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_TREASURE, "treasure"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_MARKER, "marker"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_RUMOR, "unused-rumor"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_GOODS, "goods"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_UNUSED_DEED, "unused-deed"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_HOUSE, "house"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_NON_WORLD, "non-world"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_REGION_MARK, "region-mark"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_NPC_MARK, "npc-mark"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_ONE_SHOT, "one-shot"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_MYSTERY_RECORD_2, "mystery-record-2"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_CORPSE, "corpse"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_NPC, "npc"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_GENERIC_NPC, "generic-npc"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_DUNGEON_AUTOMAP_DATA, "dungeon-automap-data"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_CONTAINER, "container"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_NPC_MOBILE, "npc-mobile"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_ITEM_LEFT_FOR_REPAIR, "item-left-for-repair"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_TAVERN_ROOM, "tavern-room"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_RECORD_QUEST_NPC, "quest-npc"))

G_DEFINE_ENUM_TYPE(LfClassicEnvironment, lf_classic_environment,
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_ENVIRONMENT_UNKNOWN, "unknown"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_ENVIRONMENT_OUTSIDE, "outside"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_ENVIRONMENT_BUILDING, "building"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_ENVIRONMENT_DUNGEON, "dungeon"))

/* =========================================================================
 * LfClassicRecord
 * ========================================================================= */

struct _LfClassicRecord {
	gint              ref_count;
	GBytes           *stream;       /* whole record */
	gboolean          failed;
	guint             type_id;
	gint16            pitch;
	gint16            yaw;
	gint16            roll;
	gint32            position[3];
	guint16           sprite_index;
	guint16           picture2;
	guint32           record_id;
	guint8            quest_id;
	guint32           parent_id;
	guint32           time;
	guint32           parent_type;
	LfClassicRecord  *parent;       /* not referenced; cleared by the parent */
	GPtrArray        *children;     /* LfClassicRecord*, referenced */
};

G_DEFINE_BOXED_TYPE(LfClassicRecord, lf_classic_record, lf_classic_record_ref,
                    lf_classic_record_unref)

LfClassicRecord *
lf_classic_record_ref(LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_classic_record_unref(LfClassicRecord *self)
{
	guint i;

	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	/* children outliving their parent forget it */
	for (i = 0; i < self->children->len; i++) {
		LfClassicRecord *child;

		child = (LfClassicRecord *)g_ptr_array_index(self->children, i);
		if (child->parent == self)
			child->parent = NULL;
	}
	g_ptr_array_unref(self->children);
	g_bytes_unref(self->stream);
	g_free(self);
}

/*
 * record_new:
 * DFU SaveTreeBaseRecord.ReadRecordRoot: the fields of the 71-byte root
 * at their fixed offsets; a shorter stream is a failed record.
 */
static LfClassicRecord *
record_new(GBytes *stream)
{
	LfClassicRecord *self;
	LfBinReader reader;
	const guint8 *data;
	gsize length;

	self = g_new0(LfClassicRecord, 1);
	self->ref_count = 1;
	self->stream = g_bytes_ref(stream);
	self->children = g_ptr_array_new_with_free_func((GDestroyNotify)lf_classic_record_unref);
	data = (const guint8 *)g_bytes_get_data(stream, &length);
	if (length > 0)
		self->type_id = data[0];
	if (length < LF_CLASSIC_RECORD_ROOT_SIZE) {
		self->failed = TRUE;
		return self;
	}

	lf_bin_reader_init(&reader, data, length);
	lf_bin_reader_seek(&reader, 1);
	self->pitch = lf_bin_reader_i16(&reader);
	self->yaw = lf_bin_reader_i16(&reader);
	self->roll = lf_bin_reader_i16(&reader);
	self->position[0] = lf_bin_reader_i32(&reader);
	self->position[1] = lf_bin_reader_i32(&reader);
	self->position[2] = lf_bin_reader_i32(&reader);
	lf_bin_reader_seek(&reader, 27);
	self->sprite_index = lf_bin_reader_u16(&reader);
	self->picture2 = lf_bin_reader_u16(&reader);
	self->record_id = lf_bin_reader_u32(&reader);
	lf_bin_reader_seek(&reader, 38);
	self->quest_id = lf_bin_reader_u8(&reader);
	self->parent_id = lf_bin_reader_u32(&reader);
	lf_bin_reader_seek(&reader, 43);
	self->time = lf_bin_reader_u32(&reader);
	lf_bin_reader_seek(&reader, 67);
	self->parent_type = lf_bin_reader_u32(&reader);
	return self;
}

guint
lf_classic_record_get_type_id(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);

	return self->type_id;
}

LfClassicRecordType
lf_classic_record_get_record_type(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, LF_CLASSIC_RECORD_NULL);

	return (LfClassicRecordType)self->type_id;
}

guint32
lf_classic_record_get_id(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);

	return self->record_id;
}

guint32
lf_classic_record_get_parent_id(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);

	return self->parent_id;
}

guint32
lf_classic_record_get_parent_type_id(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);

	return self->parent_type;
}

void
lf_classic_record_get_position(
	const LfClassicRecord *self,
	gint32                *world_x,
	gint32                *world_y,
	gint32                *world_z
){
	g_return_if_fail(self != NULL);

	if (world_x != NULL)
		*world_x = self->position[0];
	if (world_y != NULL)
		*world_y = self->position[1];
	if (world_z != NULL)
		*world_z = self->position[2];
}

void
lf_classic_record_get_orientation(
	const LfClassicRecord *self,
	gint16                *pitch,
	gint16                *yaw,
	gint16                *roll
){
	g_return_if_fail(self != NULL);

	if (pitch != NULL)
		*pitch = self->pitch;
	if (yaw != NULL)
		*yaw = self->yaw;
	if (roll != NULL)
		*roll = self->roll;
}

guint16
lf_classic_record_get_sprite_index(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);

	return self->sprite_index;
}

guint8
lf_classic_record_get_quest_id(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);

	return self->quest_id;
}

guint32
lf_classic_record_get_time(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);

	return self->time;
}

gboolean
lf_classic_record_is_failed(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, TRUE);

	return self->failed;
}

GBytes *
lf_classic_record_get_data(const LfClassicRecord *self)
{
	gsize length;

	g_return_val_if_fail(self != NULL, NULL);

	length = g_bytes_get_size(self->stream);
	if (self->failed || length <= LF_CLASSIC_RECORD_ROOT_SIZE)
		return g_bytes_new(NULL, 0);
	return g_bytes_new_from_bytes(self->stream, LF_CLASSIC_RECORD_ROOT_SIZE,
	                              length - LF_CLASSIC_RECORD_ROOT_SIZE);
}

GBytes *
lf_classic_record_get_stream(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return g_bytes_ref(self->stream);
}

LfClassicRecord *
lf_classic_record_get_parent(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return self->parent;
}

guint
lf_classic_record_get_child_count(const LfClassicRecord *self)
{
	g_return_val_if_fail(self != NULL, 0);

	return self->children->len;
}

LfClassicRecord *
lf_classic_record_get_child(
	const LfClassicRecord *self,
	guint                  index
){
	g_return_val_if_fail(self != NULL, NULL);

	if (index >= self->children->len)
		return NULL;
	return (LfClassicRecord *)g_ptr_array_index(self->children, index);
}

/* =========================================================================
 * LfClassicSaveTree
 * ========================================================================= */

/* one building record (DFLocation.BuildingData as SaveTree stores it) */
typedef struct {
	guint16 name_seed;
	guint16 faction_id;
	gint16  sector;
	guint16 location_id;
	guint8  building_type;
	guint8  quality;
} Building;

struct _LfClassicSaveTree {
	GObject      parent_instance;

	gint32       header_position[3];
	guint16      map_id;
	guint8       environment;
	GArray      *buildings;   /* Building */
	GPtrArray   *records;     /* LfClassicRecord*, file order */
	GPtrArray   *roots;       /* LfClassicRecord*, top level */
	GHashTable  *by_id;       /* record id -> LfClassicRecord* (borrowed) */
	guint        duplicates;
};

G_DEFINE_FINAL_TYPE(LfClassicSaveTree, lf_classic_save_tree, G_TYPE_OBJECT)

static void
lf_classic_save_tree_finalize(GObject *object)
{
	LfClassicSaveTree *self;

	self = LF_CLASSIC_SAVE_TREE(object);
	g_hash_table_unref(self->by_id);
	g_ptr_array_unref(self->roots);
	g_ptr_array_unref(self->records);
	g_array_unref(self->buildings);

	G_OBJECT_CLASS(lf_classic_save_tree_parent_class)->finalize(object);
}

static void
lf_classic_save_tree_class_init(LfClassicSaveTreeClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_classic_save_tree_finalize;
}

static void
lf_classic_save_tree_init(LfClassicSaveTree *self)
{
	self->buildings = g_array_new(FALSE, TRUE, sizeof(Building));
	self->records = g_ptr_array_new_with_free_func((GDestroyNotify)lf_classic_record_unref);
	self->roots = g_ptr_array_new_with_free_func((GDestroyNotify)lf_classic_record_unref);
	self->by_id = g_hash_table_new(g_direct_hash, g_direct_equal);
}

/* DFU SaveTreeHeader.ReadRawData */
static gboolean
read_header(
	LfClassicSaveTree  *self,
	LfBinReader        *reader,
	GError            **error
){
	gint32 version;

	version = lf_bin_reader_i32(reader);
	self->header_position[0] = lf_bin_reader_i32(reader);
	self->header_position[1] = lf_bin_reader_i32(reader);
	self->header_position[2] = lf_bin_reader_i32(reader);
	self->map_id = lf_bin_reader_u16(reader);
	self->environment = lf_bin_reader_u8(reader);
	if (!lf_bin_reader_check(reader, "SAVETREE.DAT header", error))
		return FALSE;
	if (version != LF_CLASSIC_SAVE_TREE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "SAVETREE.DAT has version 0x%x, classic saves have 0x%x", (guint)version,
		            (guint)LF_CLASSIC_SAVE_TREE_VERSION);
		return FALSE;
	}
	return TRUE;
}

/*
 * read_buildings:
 * DFU SaveTreeBuildingRecords.Open: a length, then length / 26 records
 * (a remainder is not skipped, exactly as classic data is read by DFU).
 */
static gboolean
read_buildings(
	LfClassicSaveTree  *self,
	LfBinReader        *reader,
	GError            **error
){
	gint32 length;
	guint count;
	guint i;

	length = lf_bin_reader_i32(reader);
	if (!lf_bin_reader_check(reader, "SAVETREE.DAT building block", error))
		return FALSE;
	count = length > 0 ? (guint)length / LF_CLASSIC_BUILDING_RECORD_SIZE : 0;
	if ((gsize)count * LF_CLASSIC_BUILDING_RECORD_SIZE > lf_bin_reader_remaining(reader)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "SAVETREE.DAT: %u building records do not fit the file", count);
		return FALSE;
	}
	for (i = 0; i < count; i++) {
		Building b;

		b.name_seed = lf_bin_reader_u16(reader);
		lf_bin_reader_skip(reader, 4 + 2 + 2 + 4 + 4);  /* service time, unknowns */
		b.faction_id = lf_bin_reader_u16(reader);
		b.sector = lf_bin_reader_i16(reader);
		b.location_id = lf_bin_reader_u16(reader);
		b.building_type = lf_bin_reader_u8(reader);
		b.quality = lf_bin_reader_u8(reader);
		g_array_append_val(self->buildings, b);
	}
	return lf_bin_reader_check(reader, "SAVETREE.DAT building records", error);
}

/* DFU SaveTree.ReadRecords: length-prefixed records to the end */
static void
read_records(
	LfClassicSaveTree *self,
	const guint8      *data,
	gsize              total,
	gsize              pos
){
	while (pos + 4 <= total) {
		g_autoptr(GBytes) stream = NULL;
		LfClassicRecord *record;
		gint32 length;
		gsize stream_length;

		length = (gint32)((guint32)data[pos] | ((guint32)data[pos + 1] << 8) |
		                  ((guint32)data[pos + 2] << 16) | ((guint32)data[pos + 3] << 24));
		pos += 4;
		if (length <= 0)
			continue;
		/* a record ending at or past the end stops reading (damaged saves) */
		if (pos + (gsize)length >= total)
			break;
		stream_length = (gsize)length;
		if (data[pos] == LF_CLASSIC_RECORD_LIGHT)
			stream_length *= LF_CLASSIC_LIGHT_LENGTH_MULTIPLIER;
		stream_length = MIN(stream_length, total - pos);
		stream = g_bytes_new(data + pos, stream_length);
		pos += stream_length;

		record = record_new(stream);
		if (g_hash_table_contains(self->by_id, GUINT_TO_POINTER(record->record_id))) {
			self->duplicates++;
			lf_classic_record_unref(record);
			continue;
		}
		g_hash_table_insert(self->by_id, GUINT_TO_POINTER(record->record_id), record);
		g_ptr_array_add(self->records, record);
	}
}

/* TRUE when following @record's parents comes back to it */
static gboolean
parent_loops(
	LfClassicRecord *record,
	guint            limit
){
	LfClassicRecord *at;
	guint steps;

	for (at = record->parent, steps = 0; at != NULL && steps <= limit; at = at->parent, steps++) {
		if (at == record)
			return TRUE;
	}
	return at != NULL;
}

/*
 * link_children:
 * DFU SaveTree.LinkChildren in file order, then any link that closes a
 * cycle is cut (the record moves to the top level).
 */
static void
link_children(LfClassicSaveTree *self)
{
	guint i;

	for (i = 0; i < self->records->len; i++) {
		LfClassicRecord *record;
		LfClassicRecord *parent;

		record = (LfClassicRecord *)g_ptr_array_index(self->records, i);
		parent = (LfClassicRecord *)g_hash_table_lookup(self->by_id,
		                                                GUINT_TO_POINTER(record->parent_id));
		/* a failed record has no real id (0) and adopts nobody */
		if (parent != NULL && parent != record && !parent->failed)
			record->parent = parent;
	}
	for (i = 0; i < self->records->len; i++) {
		LfClassicRecord *record;

		record = (LfClassicRecord *)g_ptr_array_index(self->records, i);
		if (record->parent != NULL && parent_loops(record, self->records->len))
			record->parent = NULL;
	}
	for (i = 0; i < self->records->len; i++) {
		LfClassicRecord *record;

		record = (LfClassicRecord *)g_ptr_array_index(self->records, i);
		if (record->parent != NULL)
			g_ptr_array_add(record->parent->children, lf_classic_record_ref(record));
		else
			g_ptr_array_add(self->roots, lf_classic_record_ref(record));
	}
}

LfClassicSaveTree *
lf_classic_save_tree_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfClassicSaveTree) self = NULL;
	LfBinReader reader;
	const guint8 *data;
	gsize length;

	g_return_val_if_fail(bytes != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&reader, data, length);
	self = (LfClassicSaveTree *)g_object_new(LF_TYPE_CLASSIC_SAVE_TREE, NULL);
	if (!read_header(self, &reader, error) || !read_buildings(self, &reader, error))
		return NULL;
	read_records(self, data, length, lf_bin_reader_tell(&reader));
	link_children(self);
	return (LfClassicSaveTree *)g_steal_pointer(&self);
}

LfClassicSaveTree *
lf_classic_save_tree_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *contents = NULL;
	gsize length;
	GError *local;

	g_return_val_if_fail(path != NULL, NULL);

	local = NULL;
	if (!g_file_get_contents(path, &contents, &length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s", local->message);
		g_error_free(local);
		return NULL;
	}
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	return lf_classic_save_tree_new_from_bytes(bytes, error);
}

void
lf_classic_save_tree_get_header_position(
	LfClassicSaveTree *self,
	gint32            *world_x,
	gint32            *world_y,
	gint32            *world_z
){
	g_return_if_fail(LF_IS_CLASSIC_SAVE_TREE(self));

	if (world_x != NULL)
		*world_x = self->header_position[0];
	if (world_y != NULL)
		*world_y = self->header_position[1];
	if (world_z != NULL)
		*world_z = self->header_position[2];
}

guint16
lf_classic_save_tree_get_map_id(LfClassicSaveTree *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), 0xffff);

	return self->map_id;
}

LfClassicEnvironment
lf_classic_save_tree_get_environment(LfClassicSaveTree *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), LF_CLASSIC_ENVIRONMENT_UNKNOWN);

	if (self->environment < LF_CLASSIC_ENVIRONMENT_OUTSIDE ||
	    self->environment > LF_CLASSIC_ENVIRONMENT_DUNGEON)
		return LF_CLASSIC_ENVIRONMENT_UNKNOWN;
	return (LfClassicEnvironment)self->environment;
}

guint
lf_classic_save_tree_get_building_count(LfClassicSaveTree *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), 0);

	return self->buildings->len;
}

gboolean
lf_classic_save_tree_get_building(
	LfClassicSaveTree *self,
	guint              index,
	guint16           *out_name_seed,
	guint16           *out_faction_id,
	gint16            *out_sector,
	guint16           *out_location_id,
	guint8            *out_building_type,
	guint8            *out_quality
){
	const Building *b;

	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), FALSE);

	if (index >= self->buildings->len)
		return FALSE;
	b = &g_array_index(self->buildings, Building, index);
	if (out_name_seed != NULL)
		*out_name_seed = b->name_seed;
	if (out_faction_id != NULL)
		*out_faction_id = b->faction_id;
	if (out_sector != NULL)
		*out_sector = b->sector;
	if (out_location_id != NULL)
		*out_location_id = b->location_id;
	if (out_building_type != NULL)
		*out_building_type = b->building_type;
	if (out_quality != NULL)
		*out_quality = b->quality;
	return TRUE;
}

guint
lf_classic_save_tree_get_record_count(LfClassicSaveTree *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), 0);

	return self->records->len;
}

guint
lf_classic_save_tree_get_duplicate_count(LfClassicSaveTree *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), 0);

	return self->duplicates;
}

LfClassicRecord *
lf_classic_save_tree_get_record(
	LfClassicSaveTree *self,
	guint              index
){
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), NULL);

	if (index >= self->records->len)
		return NULL;
	return (LfClassicRecord *)g_ptr_array_index(self->records, index);
}

LfClassicRecord *
lf_classic_save_tree_lookup(
	LfClassicSaveTree *self,
	guint32            record_id
){
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), NULL);

	return (LfClassicRecord *)g_hash_table_lookup(self->by_id, GUINT_TO_POINTER(record_id));
}

guint
lf_classic_save_tree_get_root_count(LfClassicSaveTree *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), 0);

	return self->roots->len;
}

LfClassicRecord *
lf_classic_save_tree_get_root_record(
	LfClassicSaveTree *self,
	guint              index
){
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), NULL);

	if (index >= self->roots->len)
		return NULL;
	return (LfClassicRecord *)g_ptr_array_index(self->roots, index);
}

/* DFU FindRecordsByType: the record, then its children depth first */
static void
collect(
	LfClassicRecord     *record,
	LfClassicRecordType  type,
	GPtrArray           *out
){
	guint i;

	if (record->type_id == (guint)type)
		g_ptr_array_add(out, record);
	for (i = 0; i < record->children->len; i++)
		collect((LfClassicRecord *)g_ptr_array_index(record->children, i), type, out);
}

GPtrArray *
lf_classic_save_tree_find_records(
	LfClassicSaveTree   *self,
	LfClassicRecordType  type,
	LfClassicRecord     *root
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), NULL);

	out = g_ptr_array_new();
	if (root != NULL) {
		collect(root, type, out);
		return out;
	}
	for (i = 0; i < self->roots->len; i++)
		collect((LfClassicRecord *)g_ptr_array_index(self->roots, i), type, out);
	return out;
}

LfClassicRecord *
lf_classic_save_tree_find_record(
	LfClassicSaveTree   *self,
	LfClassicRecordType  type,
	LfClassicRecord     *root
){
	g_autoptr(GPtrArray) found = NULL;

	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(self), NULL);

	found = lf_classic_save_tree_find_records(self, type, root);
	return found->len > 0 ? (LfClassicRecord *)g_ptr_array_index(found, 0) : NULL;
}
