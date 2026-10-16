/*
 * lf-classic-import.h - turn a classic Daggerfall save into librefall state
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 U11.1.  Converts an opened classic save (LfClassicSave) into the
 * state an LfSaveGame stores: the player entity (name, race, class,
 * attributes, skills, level, vitals, gold, inventory and equipment),
 * where the player was (map pixel, world position, space, look), the
 * world time, and the raw classic state later milestones read (global
 * variables, quest records for M7, region and faction standing).
 * Follows Daggerfall Unity's StartGameBehaviour.StartFromClassicSave
 * and PlayerEntity.AssignItemsAndSpells (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop); see docs/save/classic.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CLASSIC_IMPORT_H
#define LF_CLASSIC_IMPORT_H

#include <glib-object.h>
#include "lf-types.h"
#include "entity/lf-player.h"
#include "items/lf-item-template-table.h"
#include "session/lf-session.h"
#include "save/classic/lf-classic-saves.h"
#include "save/classic/lf-classic-records.h"

G_BEGIN_DECLS

/**
 * LF_CLASSIC_IMPORT_FORMAT_VERSION:
 *
 * Version of the variant lf_classic_import_to_variant() returns.
 */
#define LF_CLASSIC_IMPORT_FORMAT_VERSION (1)

/**
 * LF_CLASSIC_IMPORT_SAVE_SECTION:
 *
 * The #LfSaveGame section lf_classic_import_apply() registers on the
 * session's save game: the raw classic state travels with every save
 * made after an import, for the systems that read it later.
 */
#define LF_CLASSIC_IMPORT_SAVE_SECTION "classic-import"

#define LF_TYPE_CLASSIC_IMPORT (lf_classic_import_get_type())

G_DECLARE_FINAL_TYPE(LfClassicImport, lf_classic_import, LF, CLASSIC_IMPORT, GObject)

/**
 * LfClassicImport:
 *
 * The converted contents of one classic save.  Creating it reads and
 * checks everything; applying it changes a session.
 */

/**
 * lf_classic_import_new:
 * @save: an opened classic save
 * @error: return location for a #GError
 *
 * Reads the character record (required), strips a vampire or
 * werebeast transformation back to the original race (DFU does the
 * same; transformations return as effects in M11 U11.2), collects the
 * inventory and wagon, the position record (falling back to the
 * header position), the world time and the raw state.
 *
 * Returns: (transfer full) (nullable): the import, or %NULL with
 *   %LF_ERROR_INVALID_DATA (no or a broken character record)
 */
LfClassicImport *
lf_classic_import_new(
	LfClassicSave  *save,
	GError        **error
);

/**
 * lf_classic_import_get_save:
 * @self: an #LfClassicImport
 *
 * Returns: (transfer none): the save it came from
 */
LfClassicSave *
lf_classic_import_get_save(LfClassicImport *self);

/**
 * lf_classic_import_get_character:
 * @self: an #LfClassicImport
 *
 * Returns: (transfer none): the character, transformation stripped
 */
const LfClassicCharacter *
lf_classic_import_get_character(LfClassicImport *self);

/**
 * lf_classic_import_get_transformed_race:
 * @self: an #LfClassicImport
 *
 * Returns: the DFU race of the transformation stripped (9 vampire, 10
 *   werewolf, 11 wereboar), 0 when the character was not transformed
 */
gint
lf_classic_import_get_transformed_race(LfClassicImport *self);

/**
 * lf_classic_import_get_item_count:
 * @self: an #LfClassicImport
 *
 * Returns: inventory and wagon items found
 */
guint
lf_classic_import_get_item_count(LfClassicImport *self);

/**
 * lf_classic_import_get_item:
 * @self: an #LfClassicImport
 * @index: an item index
 *
 * Returns: (transfer none) (nullable): the item
 */
const LfClassicItem *
lf_classic_import_get_item(
	LfClassicImport *self,
	guint            index
);

/**
 * lf_classic_import_is_equipped:
 * @self: an #LfClassicImport
 * @item: one of the import's items
 *
 * Returns: %TRUE when the character record lists @item as equipped
 */
gboolean
lf_classic_import_is_equipped(
	LfClassicImport     *self,
	const LfClassicItem *item
);

/**
 * lf_classic_import_get_world_position:
 * @self: an #LfClassicImport
 * @world_x: (out) (optional): Daggerfall world X
 * @world_y: (out) (optional): Daggerfall world Y (height)
 * @world_z: (out) (optional): Daggerfall world Z
 */
void
lf_classic_import_get_world_position(
	LfClassicImport *self,
	gint32          *world_x,
	gint32          *world_y,
	gint32          *world_z
);

/**
 * lf_classic_import_get_map_pixel:
 * @self: an #LfClassicImport
 * @map_x: (out) (optional): map pixel X (MapsFile.WorldCoordToMapPixel)
 * @map_y: (out) (optional): map pixel Y
 */
void
lf_classic_import_get_map_pixel(
	LfClassicImport *self,
	gint            *map_x,
	gint            *map_y
);

/**
 * lf_classic_import_get_look:
 * @self: an #LfClassicImport
 * @yaw: (out) (optional): degrees, #LfCameraRig convention (classic's
 *   2048 units per turn, 0 north, converted)
 * @pitch: (out) (optional): degrees, positive up (classic's 256 units
 *   are 45 degrees, positive down)
 */
void
lf_classic_import_get_look(
	LfClassicImport *self,
	gfloat          *yaw,
	gfloat          *pitch
);

/**
 * lf_classic_import_get_environment:
 * @self: an #LfClassicImport
 *
 * Returns: where the player was
 */
LfClassicEnvironment
lf_classic_import_get_environment(LfClassicImport *self);

/**
 * lf_classic_import_get_game_time:
 * @self: an #LfClassicImport
 *
 * Returns: the world time in classic minutes
 */
guint32
lf_classic_import_get_game_time(LfClassicImport *self);

/**
 * lf_classic_import_get_quest_record_count:
 * @self: an #LfClassicImport
 *
 * Returns: quest records kept raw for the quest machine (QBN data,
 *   quest holders, quest NPCs)
 */
guint
lf_classic_import_get_quest_record_count(LfClassicImport *self);

/**
 * lf_classic_import_to_variant:
 * @self: an #LfClassicImport
 *
 * The whole import as one dictionary: "format" (u), "save-name" (s),
 * "slot" (i), "character" (a{sv}: name, race, transformed-race, female,
 * level, health, max-health, fatigue, magicka, max-magicka, gold,
 * class, reflexes, face, attributes, skills, skill-uses, reputation),
 * "items" (aa{sv}: record-id, name, group, group-index, material,
 * condition, max-condition, stack, weight, value, dye, wagon, equipped,
 * enchantments), "position" (a{sv}: world-x/y/z, map-x, map-y, yaw,
 * pitch, environment, map-id), "time" (u, classic minutes), "globals"
 * (ay), "quests" (a(uuay): record id, type, record bytes), "biography"
 * (ai), "region-legal-reputation" (ai), "factions" (a(ii): id,
 * reputation), "god-mode", "weapon-drawn" (b), "last-skill-check" (u).
 *
 * Returns: (transfer full): the `a{sv}` state
 */
GVariant *
lf_classic_import_to_variant(LfClassicImport *self);

/**
 * lf_classic_import_create_player:
 * @self: an #LfClassicImport
 * @templates: (nullable): item templates; %NULL imports no items
 * @out_skipped: (out) (optional): items whose template is unknown
 * @error: return location for a #GError
 *
 * The player entity: gender, name, career (the record's own, else a
 * default one), level, attributes, skills and skill use counters,
 * health (at least 1), fatigue, magicka, gold, race, face, reflexes,
 * reputation, biography modifiers and the inventory with its
 * equipment.  Wagon items are not carried (librefall has no wagon yet;
 * they stay in the raw state).
 *
 * Returns: (transfer full) (nullable): the player
 */
LfPlayer *
lf_classic_import_create_player(
	LfClassicImport      *self,
	LfItemTemplateTable  *templates,
	guint                *out_skipped,
	GError              **error
);

/**
 * lf_classic_import_apply:
 * @self: an #LfClassicImport
 * @session: a session with a world (a started game)
 * @error: return location for a #GError
 *
 * Makes @session the classic game: the player
 * (lf_classic_import_create_player() with the session's templates),
 * the world time, the place (the map pixel in the exterior at the
 * saved world position; a dungeon save enters the location's dungeon
 * at its entrance; a building save stays outside its door) and the
 * look.  Registers %LF_CLASSIC_IMPORT_SAVE_SECTION so the next save
 * carries the raw state.  On failure the session may be partly changed
 * (the player and time are set before the place).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_classic_import_apply(
	LfClassicImport  *self,
	LfSession        *session,
	GError          **error
);

/**
 * lf_classic_import_get_session_state:
 * @session: an #LfSession
 *
 * The raw classic state of the last import into @session (or of the
 * save that was loaded since, when it carried one).
 *
 * Returns: (transfer none) (nullable): the lf_classic_import_to_variant()
 *   dictionary, %NULL when nothing was imported
 */
GVariant *
lf_classic_import_get_session_state(LfSession *session);

G_END_DECLS

#endif /* LF_CLASSIC_IMPORT_H */
