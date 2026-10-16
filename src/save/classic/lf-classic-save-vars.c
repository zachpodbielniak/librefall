/*
 * lf-classic-save-vars.c - classic Daggerfall SAVEVARS.DAT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Offsets ported from Daggerfall Unity's API/Save/SaveVars.cs (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).  The file is kept
 * whole; getters read their field at its offset, so the reader never
 * goes out of range once the minimum size is checked.
 */

#include "librefall.h"
#include "save/classic/lf-classic-save-vars.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfClassicShip, lf_classic_ship,
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_SHIP_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_SHIP_SMALL, "small"),
	G_DEFINE_ENUM_VALUE(LF_CLASSIC_SHIP_LARGE, "large"))

/* SaveVars.cs offsets */
#define OFFSET_BIOGRAPHY_MODIFIERS  (0x30)
#define OFFSET_EMPEROR_SON_NAME     (0x7c)
#define OFFSET_TRAVEL_FLAGS         (0xf5)
#define OFFSET_GLOBAL_VARS          (0x34f)
#define OFFSET_LAST_SPELL_COST      (0x38f)
#define OFFSET_IS_DAY               (0x391)
#define OFFSET_CRIME_COMMITTED      (0x3a3)
#define OFFSET_IN_DUNGEON_WATER     (0x3a6)
#define OFFSET_BREATH_REMAINING     (0x3ab)
#define OFFSET_WEAPON_DRAWN         (0x3bf)
#define OFFSET_GAME_TIME            (0x3c9)
#define OFFSET_LEFT_HAND_WEAPON     (0x3d9)
#define OFFSET_REGION_DATA          (0x3da)
#define OFFSET_CHEAT_FLAGS          (0x173b)
#define OFFSET_SHIP_OWNERSHIP       (0x1750)
#define OFFSET_LAST_SKILL_CHECK     (0x179a)
#define OFFSET_CLIMATE_WEATHERS     (0x17a2)
#define OFFSET_FACTIONS             (0x17d0)

/* bits and magic values */
#define CHEAT_ALL_MAPS_REVEALED     (0x08)
#define CHEAT_GOD_MODE              (0x40)
#define WEAPON_DRAWN_FLAG           (0x40)
#define SHIP_SMALL_VALUE            (25600000)
#define SHIP_LARGE_VALUE            (51200000)
#define EMPEROR_SON_NAMES           (6)

/* region record layout: values, flags, flags2, then these */
#define REGION_LEGAL_REP_OFFSET     (74)

struct _LfClassicSaveVars {
	GObject       parent_instance;

	GBytes       *bytes;
	const guint8 *data;
	gsize         length;
};

G_DEFINE_FINAL_TYPE(LfClassicSaveVars, lf_classic_save_vars, G_TYPE_OBJECT)

static void
lf_classic_save_vars_finalize(GObject *object)
{
	g_clear_pointer(&LF_CLASSIC_SAVE_VARS(object)->bytes, g_bytes_unref);

	G_OBJECT_CLASS(lf_classic_save_vars_parent_class)->finalize(object);
}

static void
lf_classic_save_vars_class_init(LfClassicSaveVarsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_classic_save_vars_finalize;
}

static void
lf_classic_save_vars_init(LfClassicSaveVars *self)
{
	(void)self;
}

/* little-endian readers at fixed offsets (callers stay inside the minimum size) */
static guint32
u32_at(
	LfClassicSaveVars *self,
	gsize              offset
){
	const guint8 *p;

	p = self->data + offset;
	return (guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) | ((guint32)p[3] << 24);
}

static gint16
i16_at(
	LfClassicSaveVars *self,
	gsize              offset
){
	const guint8 *p;

	p = self->data + offset;
	return (gint16)((guint16)p[0] | ((guint16)p[1] << 8));
}

LfClassicSaveVars *
lf_classic_save_vars_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	LfClassicSaveVars *self;
	gsize length;

	g_return_val_if_fail(bytes != NULL, NULL);

	length = g_bytes_get_size(bytes);
	if (length < LF_CLASSIC_SAVE_VARS_MIN_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "SAVEVARS.DAT has %" G_GSIZE_FORMAT " bytes, classic files have at least %d",
		            length, LF_CLASSIC_SAVE_VARS_MIN_SIZE);
		return NULL;
	}
	self = (LfClassicSaveVars *)g_object_new(LF_TYPE_CLASSIC_SAVE_VARS, NULL);
	self->bytes = g_bytes_ref(bytes);
	self->data = (const guint8 *)g_bytes_get_data(bytes, &self->length);
	return self;
}

LfClassicSaveVars *
lf_classic_save_vars_new_from_file(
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
	return lf_classic_save_vars_new_from_bytes(bytes, error);
}

guint32
lf_classic_save_vars_get_game_time(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	return u32_at(self, OFFSET_GAME_TIME);
}

void
lf_classic_save_vars_get_biography_modifiers(
	LfClassicSaveVars *self,
	gint              *resist_disease,
	gint              *resist_magic,
	gint              *avoid_hit,
	gint              *resist_poison,
	gint              *fatigue
){
	g_return_if_fail(LF_IS_CLASSIC_SAVE_VARS(self));

	if (resist_disease != NULL)
		*resist_disease = (gint32)u32_at(self, OFFSET_BIOGRAPHY_MODIFIERS);
	if (resist_magic != NULL)
		*resist_magic = (gint32)u32_at(self, OFFSET_BIOGRAPHY_MODIFIERS + 4);
	if (avoid_hit != NULL)
		*avoid_hit = (gint32)u32_at(self, OFFSET_BIOGRAPHY_MODIFIERS + 8);
	if (resist_poison != NULL)
		*resist_poison = (gint32)u32_at(self, OFFSET_BIOGRAPHY_MODIFIERS + 12);
	if (fatigue != NULL)
		*fatigue = (gint32)u32_at(self, OFFSET_BIOGRAPHY_MODIFIERS + 16);
}

guint
lf_classic_save_vars_get_emperor_son_index(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	/* DFU indexes six names with this byte; clamp what it cannot index */
	return MIN((guint)self->data[OFFSET_EMPEROR_SON_NAME], (guint)(EMPEROR_SON_NAMES - 1));
}

guint
lf_classic_save_vars_get_travel_flags(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	return (guint16)i16_at(self, OFFSET_TRAVEL_FLAGS);
}

GBytes *
lf_classic_save_vars_get_global_vars(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), NULL);

	return g_bytes_new_from_bytes(self->bytes, OFFSET_GLOBAL_VARS, LF_CLASSIC_GLOBAL_VAR_COUNT);
}

guint8
lf_classic_save_vars_get_global_var(
	LfClassicSaveVars *self,
	guint              index
){
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	if (index >= LF_CLASSIC_GLOBAL_VAR_COUNT)
		return 0;
	return self->data[OFFSET_GLOBAL_VARS + index];
}

gint
lf_classic_save_vars_get_last_spell_cost(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	return i16_at(self, OFFSET_LAST_SPELL_COST);
}

gboolean
lf_classic_save_vars_is_day(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), FALSE);

	return self->data[OFFSET_IS_DAY] == 1;
}

guint
lf_classic_save_vars_get_crime_committed(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	return self->data[OFFSET_CRIME_COMMITTED];
}

gboolean
lf_classic_save_vars_is_in_dungeon_water(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), FALSE);

	return self->data[OFFSET_IN_DUNGEON_WATER] == 1;
}

gint
lf_classic_save_vars_get_breath_remaining(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	return (gint32)u32_at(self, OFFSET_BREATH_REMAINING);
}

GBytes *
lf_classic_save_vars_get_climate_weathers(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), NULL);

	return g_bytes_new_from_bytes(self->bytes, OFFSET_CLIMATE_WEATHERS, 6);
}

gboolean
lf_classic_save_vars_is_weapon_drawn(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), FALSE);

	return (self->data[OFFSET_WEAPON_DRAWN] & WEAPON_DRAWN_FLAG) != 0;
}

gboolean
lf_classic_save_vars_is_using_left_hand_weapon(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), FALSE);

	return self->data[OFFSET_LEFT_HAND_WEAPON] == 1;
}

LfClassicShip
lf_classic_save_vars_get_ship(LfClassicSaveVars *self)
{
	guint32 value;

	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), LF_CLASSIC_SHIP_NONE);

	value = u32_at(self, OFFSET_SHIP_OWNERSHIP);
	if (value == SHIP_SMALL_VALUE)
		return LF_CLASSIC_SHIP_SMALL;
	if (value == SHIP_LARGE_VALUE)
		return LF_CLASSIC_SHIP_LARGE;
	return LF_CLASSIC_SHIP_NONE;
}

gboolean
lf_classic_save_vars_get_god_mode(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), FALSE);

	return (self->data[OFFSET_CHEAT_FLAGS] & CHEAT_GOD_MODE) != 0;
}

gboolean
lf_classic_save_vars_get_all_maps_revealed(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), FALSE);

	return (self->data[OFFSET_CHEAT_FLAGS] & CHEAT_ALL_MAPS_REVEALED) != 0;
}

guint32
lf_classic_save_vars_get_last_skill_check_time(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	return u32_at(self, OFFSET_LAST_SKILL_CHECK);
}

GBytes *
lf_classic_save_vars_get_region_data(
	LfClassicSaveVars *self,
	guint              region
){
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), NULL);

	if (region >= LF_CLASSIC_REGION_COUNT)
		return NULL;
	return g_bytes_new_from_bytes(self->bytes,
	                              OFFSET_REGION_DATA + (gsize)region * LF_CLASSIC_REGION_RECORD_SIZE,
	                              LF_CLASSIC_REGION_RECORD_SIZE);
}

gint
lf_classic_save_vars_get_region_legal_reputation(
	LfClassicSaveVars *self,
	guint              region
){
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	if (region >= LF_CLASSIC_REGION_COUNT)
		return 0;
	return i16_at(self, OFFSET_REGION_DATA + (gsize)region * LF_CLASSIC_REGION_RECORD_SIZE +
	                    REGION_LEGAL_REP_OFFSET);
}

guint
lf_classic_save_vars_get_faction_count(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), 0);

	return (guint)((self->length - OFFSET_FACTIONS) / LF_CLASSIC_FACTION_RECORD_SIZE);
}

/* DFU SaveVars.ReadFactionData: type, region, ruler, name[26], rep, power, id */
gboolean
lf_classic_save_vars_get_faction(
	LfClassicSaveVars  *self,
	guint               index,
	gint               *out_id,
	gint               *out_reputation,
	gint               *out_type,
	gchar             **out_name
){
	gsize base;

	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), FALSE);

	if (index >= lf_classic_save_vars_get_faction_count(self))
		return FALSE;
	base = OFFSET_FACTIONS + (gsize)index * LF_CLASSIC_FACTION_RECORD_SIZE;
	if (out_type != NULL)
		*out_type = self->data[base];
	if (out_reputation != NULL)
		*out_reputation = i16_at(self, base + 29);
	if (out_id != NULL)
		*out_id = i16_at(self, base + 33);
	if (out_name != NULL) {
		gsize length;

		for (length = 0; length < 26 && self->data[base + 3 + length] != 0; length++)
			;
		*out_name = g_convert((const gchar *)self->data + base + 3, (gssize)length, "UTF-8",
		                      "ISO-8859-1", NULL, NULL, NULL);
	}
	return TRUE;
}

GBytes *
lf_classic_save_vars_get_bytes(LfClassicSaveVars *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE_VARS(self), NULL);

	return g_bytes_ref(self->bytes);
}
