/*
 * lf-classic-save-vars.h - classic Daggerfall SAVEVARS.DAT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 U11.1.  The fixed-offset variables of a classic save: biography
 * modifiers, travel options, global quest variables, world time,
 * weather, cheats, region and faction data.  Ported from Daggerfall
 * Unity's API/Save/SaveVars.cs (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop); see docs/save/classic.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CLASSIC_SAVE_VARS_H
#define LF_CLASSIC_SAVE_VARS_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_CLASSIC_SAVE_VARS_MIN_SIZE:
 *
 * The smallest SAVEVARS.DAT the reader accepts: everything up to the
 * faction records (offset 0x17d0).
 */
#define LF_CLASSIC_SAVE_VARS_MIN_SIZE (0x17d0)

/**
 * LF_CLASSIC_GLOBAL_VAR_COUNT:
 *
 * Global quest variables (one byte each).
 */
#define LF_CLASSIC_GLOBAL_VAR_COUNT (64)

/**
 * LF_CLASSIC_REGION_COUNT:
 *
 * Regions with a region data record.
 */
#define LF_CLASSIC_REGION_COUNT (62)

/**
 * LF_CLASSIC_REGION_RECORD_SIZE:
 *
 * Bytes of one region data record.
 */
#define LF_CLASSIC_REGION_RECORD_SIZE (80)

/**
 * LF_CLASSIC_FACTION_RECORD_SIZE:
 *
 * Bytes of one faction record.
 */
#define LF_CLASSIC_FACTION_RECORD_SIZE (92)

/**
 * LfClassicShip:
 * @LF_CLASSIC_SHIP_NONE: no ship
 * @LF_CLASSIC_SHIP_SMALL: the small ship
 * @LF_CLASSIC_SHIP_LARGE: the large galleon
 *
 * The ship the player owns.
 */
typedef enum {
	LF_CLASSIC_SHIP_NONE,
	LF_CLASSIC_SHIP_SMALL,
	LF_CLASSIC_SHIP_LARGE
} LfClassicShip;

GType lf_classic_ship_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLASSIC_SHIP (lf_classic_ship_get_type())

#define LF_TYPE_CLASSIC_SAVE_VARS (lf_classic_save_vars_get_type())

G_DECLARE_FINAL_TYPE(LfClassicSaveVars, lf_classic_save_vars, LF, CLASSIC_SAVE_VARS, GObject)

/**
 * LfClassicSaveVars:
 *
 * A parsed SAVEVARS.DAT.  Everything is read at fixed offsets; a file
 * shorter than %LF_CLASSIC_SAVE_VARS_MIN_SIZE is refused.
 */

/**
 * lf_classic_save_vars_new_from_bytes:
 * @bytes: SAVEVARS.DAT contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the variables, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfClassicSaveVars *
lf_classic_save_vars_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_classic_save_vars_new_from_file:
 * @path: a SAVEVARS.DAT
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the variables
 */
LfClassicSaveVars *
lf_classic_save_vars_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_classic_save_vars_get_game_time:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the world time in classic minutes (see
 *   lf_world_time_from_classic())
 */
guint32
lf_classic_save_vars_get_game_time(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_biography_modifiers:
 * @self: an #LfClassicSaveVars
 * @resist_disease: (out) (optional): resist disease modifier
 * @resist_magic: (out) (optional): resist magic modifier
 * @avoid_hit: (out) (optional): avoid hit modifier
 * @resist_poison: (out) (optional): resist poison modifier
 * @fatigue: (out) (optional): fatigue modifier
 */
void
lf_classic_save_vars_get_biography_modifiers(
	LfClassicSaveVars *self,
	gint              *resist_disease,
	gint              *resist_magic,
	gint              *avoid_hit,
	gint              *resist_poison,
	gint              *fatigue
);

/**
 * lf_classic_save_vars_get_emperor_son_index:
 * @self: an #LfClassicSaveVars
 *
 * Returns: which of the six names the emperor's son has (0..5; the
 *   history text names him with it)
 */
guint
lf_classic_save_vars_get_emperor_son_index(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_travel_flags:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the raw travel flags (0x01 cautiously, 0x02 recklessly, 0x04
 *   foot or horse, 0x08 ship, 0x10 inns, 0x20 camp out)
 */
guint
lf_classic_save_vars_get_travel_flags(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_global_vars:
 * @self: an #LfClassicSaveVars
 *
 * Returns: (transfer full): the %LF_CLASSIC_GLOBAL_VAR_COUNT global
 *   variables
 */
GBytes *
lf_classic_save_vars_get_global_vars(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_global_var:
 * @self: an #LfClassicSaveVars
 * @index: 0..63
 *
 * Returns: the variable, 0 out of range
 */
guint8
lf_classic_save_vars_get_global_var(
	LfClassicSaveVars *self,
	guint              index
);

/**
 * lf_classic_save_vars_get_last_spell_cost:
 * @self: an #LfClassicSaveVars
 *
 * Returns: spell points of the last readied spell
 */
gint
lf_classic_save_vars_get_last_spell_cost(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_is_day:
 * @self: an #LfClassicSaveVars
 *
 * Returns: classic's day flag
 */
gboolean
lf_classic_save_vars_is_day(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_crime_committed:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the crime the player is wanted for (classic value)
 */
guint
lf_classic_save_vars_get_crime_committed(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_is_in_dungeon_water:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the player was under water in a dungeon
 */
gboolean
lf_classic_save_vars_is_in_dungeon_water(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_breath_remaining:
 * @self: an #LfClassicSaveVars
 *
 * Returns: breath left under water
 */
gint
lf_classic_save_vars_get_breath_remaining(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_climate_weathers:
 * @self: an #LfClassicSaveVars
 *
 * Returns: (transfer full): the weather of the six weather climates
 *   (the duplicate copy at 0x17a2, the one classic uses)
 */
GBytes *
lf_classic_save_vars_get_climate_weathers(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_is_weapon_drawn:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the weapon was drawn
 */
gboolean
lf_classic_save_vars_is_weapon_drawn(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_is_using_left_hand_weapon:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the left-hand weapon is in use
 */
gboolean
lf_classic_save_vars_is_using_left_hand_weapon(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_ship:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the ship the player owns
 */
LfClassicShip
lf_classic_save_vars_get_ship(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_god_mode:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the god mode cheat flag
 */
gboolean
lf_classic_save_vars_get_god_mode(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_all_maps_revealed:
 * @self: an #LfClassicSaveVars
 *
 * Returns: the "all map locations revealed" cheat flag
 */
gboolean
lf_classic_save_vars_get_all_maps_revealed(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_last_skill_check_time:
 * @self: an #LfClassicSaveVars
 *
 * Returns: classic minutes of the last skill increase check
 */
guint32
lf_classic_save_vars_get_last_skill_check_time(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_region_data:
 * @self: an #LfClassicSaveVars
 * @region: 0 .. %LF_CLASSIC_REGION_COUNT - 1
 *
 * Returns: (transfer full) (nullable): the region's
 *   %LF_CLASSIC_REGION_RECORD_SIZE byte record
 */
GBytes *
lf_classic_save_vars_get_region_data(
	LfClassicSaveVars *self,
	guint              region
);

/**
 * lf_classic_save_vars_get_region_legal_reputation:
 * @self: an #LfClassicSaveVars
 * @region: a region index
 *
 * Returns: the player's legal reputation there, 0 out of range
 */
gint
lf_classic_save_vars_get_region_legal_reputation(
	LfClassicSaveVars *self,
	guint              region
);

/**
 * lf_classic_save_vars_get_faction_count:
 * @self: an #LfClassicSaveVars
 *
 * Returns: faction records after offset 0x17d0
 */
guint
lf_classic_save_vars_get_faction_count(LfClassicSaveVars *self);

/**
 * lf_classic_save_vars_get_faction:
 * @self: an #LfClassicSaveVars
 * @index: a faction record index
 * @out_id: (out) (optional): the faction id
 * @out_reputation: (out) (optional): the player's reputation with it
 * @out_type: (out) (optional): the faction type
 * @out_name: (out) (optional) (transfer full): its name
 *
 * Returns: %TRUE when @index is in range
 */
gboolean
lf_classic_save_vars_get_faction(
	LfClassicSaveVars  *self,
	guint               index,
	gint               *out_id,
	gint               *out_reputation,
	gint               *out_type,
	gchar             **out_name
);

/**
 * lf_classic_save_vars_get_bytes:
 * @self: an #LfClassicSaveVars
 *
 * Returns: (transfer full): the whole file, for fields not parsed yet
 */
GBytes *
lf_classic_save_vars_get_bytes(LfClassicSaveVars *self);

G_END_DECLS

#endif /* LF_CLASSIC_SAVE_VARS_H */
