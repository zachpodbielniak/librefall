/*
 * lf-classic-records.c - the character and item records of a classic save
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Field offsets ported from Daggerfall Unity's API/Save/CharacterRecord.cs
 * and ItemRecord.cs, the inventory walk from Game/Entities/PlayerEntity.cs
 * (AssignItemsAndSpells) (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity).
 *
 * Offsets are relative to the record data after the 71-byte root.  The
 * whole fixed layout is checked for length up front, so a short record
 * is one error instead of a half-read character.
 */

#include "librefall.h"
#include "save/classic/lf-classic-records.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

/* DFU VampireClans.Anthotis: the clan whose bonus includes intelligence */
#define VAMPIRE_CLAN_ANTHOTIS (157)

/* DFU Races values of the transformations */
#define RACE_WEREWOLF (10)
#define RACE_WEREBOAR (11)

/* a container whose sprite index is 4 is the wagon */
#define WAGON_SPRITE_INDEX (4)

/* =========================================================================
 * Strings
 * ========================================================================= */

/*
 * fixed_name:
 * A NUL-terminated name in a fixed field of @size bytes (FileProxy
 * ReadCString), as valid UTF-8: classic text is code page 437/Latin-1,
 * so bytes above 0x7f are read as Latin-1.
 */
static gchar *
fixed_name(
	const guint8 *data,
	gsize         size
){
	gsize length;

	for (length = 0; length < size && data[length] != 0; length++)
		;
	return g_convert((const gchar *)data, (gssize)length, "UTF-8", "ISO-8859-1", NULL, NULL,
	                 NULL);
}

/* =========================================================================
 * LfClassicCharacter
 * ========================================================================= */

G_DEFINE_BOXED_TYPE(LfClassicCharacter, lf_classic_character, lf_classic_character_copy,
                    lf_classic_character_free)

LfClassicCharacter *
lf_classic_character_copy(const LfClassicCharacter *self)
{
	LfClassicCharacter *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new(LfClassicCharacter, 1);
	*copy = *self;
	copy->name = g_strdup(self->name);
	copy->career = self->career != NULL ? lf_career_ref(self->career) : NULL;
	return copy;
}

void
lf_classic_character_free(LfClassicCharacter *self)
{
	if (self == NULL)
		return;
	g_free(self->name);
	if (self->career != NULL)
		lf_career_unref(self->career);
	g_free(self);
}

/*
 * lf_classic_character_new_from_record:
 * DFU CharacterRecord.ReadCharacterData, field by field at its offsets.
 */
LfClassicCharacter *
lf_classic_character_new_from_record(
	LfClassicRecord  *record,
	GError          **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfClassicCharacter) self = NULL;
	g_autoptr(GError) career_error = NULL;
	LfBinReader reader;
	const guint8 *data;
	gsize length;
	guint i;

	g_return_val_if_fail(record != NULL, NULL);

	if (lf_classic_record_get_record_type(record) != LF_CLASSIC_RECORD_CHARACTER) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "record %u is not a character record (type %u)",
		            lf_classic_record_get_id(record), lf_classic_record_get_type_id(record));
		return NULL;
	}
	bytes = lf_classic_record_get_data(record);
	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	if (length < LF_CLASSIC_CHARACTER_DATA_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "character record %u has %" G_GSIZE_FORMAT " data bytes, needs %d",
		            lf_classic_record_get_id(record), length, LF_CLASSIC_CHARACTER_DATA_SIZE);
		return NULL;
	}

	self = g_new0(LfClassicCharacter, 1);
	lf_bin_reader_init(&reader, data, length);

	/* --- name, attributes, gender, race, armour --- */
	self->name = fixed_name(data, 32);
	if (self->name == NULL)
		self->name = g_strdup("");
	lf_bin_reader_seek(&reader, 32);
	for (i = 0; i < 8; i++)
		self->current_stats[i] = lf_bin_reader_i16(&reader);
	for (i = 0; i < 8; i++)
		self->base_stats[i] = lf_bin_reader_i16(&reader);
	self->female = (lf_bin_reader_u8(&reader) & 1) != 0;
	self->transportation_flags = lf_bin_reader_u8(&reader);
	self->min_metal_to_hit = lf_bin_reader_u8(&reader);
	self->race = (gint)lf_bin_reader_u8(&reader) + 1;
	for (i = 0; i < 7; i++)
		self->armor_values[i] = lf_bin_reader_i8(&reader);

	/* --- level-up bookkeeping and health --- */
	lf_bin_reader_seek(&reader, 0x50);
	self->skills_raised = lf_bin_reader_u32(&reader);
	self->skills_raised |= (guint64)lf_bin_reader_u32(&reader) << 32;
	self->starting_level_up_skill_sum = lf_bin_reader_i32(&reader);
	self->base_health = lf_bin_reader_i16(&reader);
	lf_bin_reader_seek(&reader, 0x74);
	self->player_house = lf_bin_reader_u32(&reader);
	self->player_ship = lf_bin_reader_u32(&reader);
	self->current_health = lf_bin_reader_i16(&reader);
	self->max_health = lf_bin_reader_i16(&reader);
	self->face_index = lf_bin_reader_u8(&reader);
	self->level = lf_bin_reader_u8(&reader);
	lf_bin_reader_seek(&reader, 0x83);
	self->reflexes = lf_bin_reader_u8(&reader);

	/* --- gold, magicka, reputation, fatigue --- */
	lf_bin_reader_seek(&reader, 0x85);
	self->gold = lf_bin_reader_u32(&reader);
	lf_bin_reader_skip(&reader, 4);                 /* magic effect flags */
	self->current_spell_points = lf_bin_reader_i16(&reader);
	self->max_spell_points = lf_bin_reader_i16(&reader);
	for (i = 0; i < 5; i++)
		self->reputation[i] = lf_bin_reader_i16(&reader);
	self->current_fatigue = lf_bin_reader_u16(&reader);

	/* --- skills (value, counter, always zero), equipment --- */
	for (i = 0; i < 35; i++) {
		self->skills[i] = lf_bin_reader_i16(&reader);
		self->skill_uses[i] = lf_bin_reader_i16(&reader);
		lf_bin_reader_skip(&reader, 2);
	}
	for (i = 0; i < LF_CLASSIC_EQUIPPED_COUNT; i++)
		self->equipped[i] = lf_bin_reader_u32(&reader);

	/* --- transformations, guild letters, resistances --- */
	lf_bin_reader_seek(&reader, 0x1f2);
	self->race2 = (gint)lf_bin_reader_u8(&reader) + 1;
	lf_bin_reader_seek(&reader, 0x21d);
	self->vampire_clan = lf_bin_reader_u8(&reader);
	lf_bin_reader_seek(&reader, 0x224);
	self->biography_reaction_mod = lf_bin_reader_i8(&reader);
	for (i = 0; i < 5; i++)
		self->resistances[i] = lf_bin_reader_u8(&reader);

	/* --- the career (CLASS*.CFG layout) --- */
	lf_bin_reader_seek(&reader, 0x230);
	{
		const guint8 *career;

		career = lf_bin_reader_bytes(&reader, sizeof(self->career_data));
		if (career != NULL)
			memcpy(self->career_data, career, sizeof(self->career_data));
	}
	if (!lf_bin_reader_check(&reader, "character record", error))
		return NULL;
	self->career = lf_career_new_from_data(self->career_data, sizeof(self->career_data),
	                                       &career_error);
	if (self->career == NULL)
		g_debug("classic character %s: career not parsed: %s", self->name,
		        career_error->message);
	return (LfClassicCharacter *)g_steal_pointer(&self);
}

gboolean
lf_classic_character_is_transformed(const LfClassicCharacter *self)
{
	g_return_val_if_fail(self != NULL, FALSE);

	return self->race >= LF_CLASSIC_RACE_VAMPIRE && self->race <= RACE_WEREBOAR;
}

/* lowers a value, never below 0 */
static void
lower(
	gint *value,
	gint  amount
){
	*value = MAX(0, *value - amount);
}

gint
lf_classic_character_strip_transformation(LfClassicCharacter *self)
{
	static const LfSkill vampire_skills[] = {
		LF_SKILL_JUMPING, LF_SKILL_RUNNING, LF_SKILL_STEALTH, LF_SKILL_CRITICAL_STRIKE,
		LF_SKILL_CLIMBING, LF_SKILL_HAND_TO_HAND
	};
	static const LfSkill were_skills[] = {
		LF_SKILL_SWIMMING, LF_SKILL_RUNNING, LF_SKILL_STEALTH, LF_SKILL_CRITICAL_STRIKE,
		LF_SKILL_CLIMBING, LF_SKILL_HAND_TO_HAND, LF_SKILL_JUMPING
	};
	static const LfAttribute were_attributes[] = {
		LF_ATTRIBUTE_STRENGTH, LF_ATTRIBUTE_SPEED, LF_ATTRIBUTE_AGILITY, LF_ATTRIBUTE_ENDURANCE
	};
	gint transformed;
	guint i;

	g_return_val_if_fail(self != NULL, 0);

	if (!lf_classic_character_is_transformed(self))
		return 0;
	transformed = self->race;
	self->race = self->race2;

	if (transformed == LF_CLASSIC_RACE_VAMPIRE) {
		for (i = 0; i < 8; i++) {
			if (i != LF_ATTRIBUTE_INTELLIGENCE || self->vampire_clan == VAMPIRE_CLAN_ANTHOTIS)
				lower(&self->current_stats[i], 20);
		}
		for (i = 0; i < G_N_ELEMENTS(vampire_skills); i++)
			lower(&self->skills[vampire_skills[i]], 30);
	} else {
		for (i = 0; i < G_N_ELEMENTS(were_attributes); i++)
			lower(&self->current_stats[were_attributes[i]], 40);
		for (i = 0; i < G_N_ELEMENTS(were_skills); i++)
			lower(&self->skills[were_skills[i]], 30);
	}
	return transformed;
}

/* =========================================================================
 * LfClassicItem
 * ========================================================================= */

G_DEFINE_BOXED_TYPE(LfClassicItem, lf_classic_item, lf_classic_item_copy, lf_classic_item_free)

LfClassicItem *
lf_classic_item_copy(const LfClassicItem *self)
{
	LfClassicItem *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new(LfClassicItem, 1);
	*copy = *self;
	copy->name = g_strdup(self->name);
	return copy;
}

void
lf_classic_item_free(LfClassicItem *self)
{
	if (self == NULL)
		return;
	g_free(self->name);
	g_free(self);
}

/* DFU ItemRecord.ReadNativeItemData */
LfClassicItem *
lf_classic_item_new_from_record(
	LfClassicRecord  *record,
	GError          **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfClassicItem) self = NULL;
	LfBinReader reader;
	const guint8 *data;
	gsize length;
	guint i;

	g_return_val_if_fail(record != NULL, NULL);

	if (lf_classic_record_get_record_type(record) != LF_CLASSIC_RECORD_ITEM) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "record %u is not an item record (type %u)", lf_classic_record_get_id(record),
		            lf_classic_record_get_type_id(record));
		return NULL;
	}
	bytes = lf_classic_record_get_data(record);
	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	if (length < LF_CLASSIC_ITEM_DATA_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item record %u has %" G_GSIZE_FORMAT " data bytes, needs %d",
		            lf_classic_record_get_id(record), length, LF_CLASSIC_ITEM_DATA_SIZE);
		return NULL;
	}

	self = g_new0(LfClassicItem, 1);
	self->record_id = lf_classic_record_get_id(record);
	self->time = lf_classic_record_get_time(record);
	self->name = fixed_name(data, 32);
	if (self->name == NULL)
		self->name = g_strdup("");
	lf_bin_reader_init(&reader, data, length);
	lf_bin_reader_seek(&reader, 32);
	self->group = lf_bin_reader_u16(&reader);
	self->group_index = lf_bin_reader_u16(&reader);
	self->value = lf_bin_reader_u32(&reader);
	lf_bin_reader_skip(&reader, 2);                  /* unknown */
	self->flags = lf_bin_reader_u16(&reader);
	self->condition = lf_bin_reader_u16(&reader);
	self->max_condition = lf_bin_reader_u16(&reader);
	lf_bin_reader_skip(&reader, 1);                  /* unknown2 */
	self->type_dependent = lf_bin_reader_u8(&reader);
	self->image1 = lf_bin_reader_u16(&reader);
	self->image2 = lf_bin_reader_u16(&reader);
	self->material = lf_bin_reader_u16(&reader);
	self->color = lf_bin_reader_u8(&reader);
	self->weight = lf_bin_reader_u32(&reader);
	self->enchantment_points = lf_bin_reader_u16(&reader);
	self->message = lf_bin_reader_u16(&reader);
	self->variants = lf_bin_reader_u8(&reader);
	lf_bin_reader_skip(&reader, 1);                  /* draw order or effect */
	for (i = 0; i < 10; i++) {
		self->magic_types[i] = lf_bin_reader_i16(&reader);
		self->magic_params[i] = lf_bin_reader_i16(&reader);
	}
	if (!lf_bin_reader_check(&reader, "item record", error))
		return NULL;
	return (LfClassicItem *)g_steal_pointer(&self);
}

/*
 * lf_classic_save_tree_get_inventory:
 * Items under the character record whose parent is a container; the
 * container's sprite index tells the wagon from the inventory.
 */
GPtrArray *
lf_classic_save_tree_get_inventory(LfClassicSaveTree *tree)
{
	g_autoptr(GPtrArray) records = NULL;
	GPtrArray *items;
	LfClassicRecord *character;
	guint i;

	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_TREE(tree), NULL);

	items = g_ptr_array_new_with_free_func((GDestroyNotify)lf_classic_item_free);
	character = lf_classic_save_tree_find_record(tree, LF_CLASSIC_RECORD_CHARACTER, NULL);
	if (character == NULL)
		return items;
	records = lf_classic_save_tree_find_records(tree, LF_CLASSIC_RECORD_ITEM, character);
	for (i = 0; i < records->len; i++) {
		LfClassicRecord *record;
		LfClassicRecord *parent;
		LfClassicItem *item;
		g_autoptr(GError) error = NULL;

		record = (LfClassicRecord *)g_ptr_array_index(records, i);
		parent = lf_classic_record_get_parent(record);
		if (parent == NULL ||
		    lf_classic_record_get_record_type(parent) != LF_CLASSIC_RECORD_CONTAINER)
			continue;
		item = lf_classic_item_new_from_record(record, &error);
		if (item == NULL) {
			g_debug("classic save: item skipped: %s", error->message);
			continue;
		}
		if (item->image1 == 0 || item->image1 == 0xffff) {
			lf_classic_item_free(item);
			continue;
		}
		item->wagon = lf_classic_record_get_sprite_index(parent) == WAGON_SPRITE_INDEX;
		g_ptr_array_add(items, item);
	}
	return items;
}
