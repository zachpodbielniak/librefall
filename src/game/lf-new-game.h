/*
 * lf-new-game.h - start a new game (Daggerfall Unity's StartNewCharacter)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.6 (session + new game), porting
 * StartGameBehaviour.StartNewCharacter of Daggerfall Unity (MIT).  See
 * docs/design/m2-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NEW_GAME_H
#define LF_NEW_GAME_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "formats/lf-maps-file.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_NEW_GAME_DEFAULT_CELL_X:
 *
 * Default start map pixel X: Privateer's Hold (Daggerfall Unity's
 * `StartCellX`).
 */
#define LF_NEW_GAME_DEFAULT_CELL_X (109)

/**
 * LF_NEW_GAME_DEFAULT_CELL_Y:
 *
 * Default start map pixel Y (`StartCellY`).
 */
#define LF_NEW_GAME_DEFAULT_CELL_Y (158)

/**
 * LF_NEW_GAME_QUICK_NAME:
 *
 * Name of the quick-start character.
 */
#define LF_NEW_GAME_QUICK_NAME "Nameless"

/**
 * LfNewGameOptions:
 * @cell_x: start map pixel X (`start.cell-x`)
 * @cell_y: start map pixel Y (`start.cell-y`)
 * @in_dungeon: start inside the location's dungeon when it has one
 *   (`start.in-dungeon`)
 * @location: (nullable): start location name; overrides the cell when
 *   set (`start.location`)
 * @region: (nullable): region disambiguating @location
 *   (`world.start-region`)
 * @quick_character: skip character creation with a quick-start
 *   character (`start.quick-character`)
 * @quick_class: class of the quick-start character (`start.quick-class`)
 * @character_name: (nullable): name of the character, %NULL for
 *   %LF_NEW_GAME_QUICK_NAME
 * @tutorial: start the tutorial quest when quests exist (`start.tutorial`;
 *   recorded in M2, used from M7)
 * @character: (nullable): the character character creation finished
 *   (M4); when set it replaces the quick-start character and
 *   @quick_character, @quick_class and @character_name are ignored.
 *   Owned (a reference); set with lf_new_game_options_set_character()
 *
 * Everything lf_new_game_start() needs.  A boxed type: copy with
 * lf_new_game_options_copy(), free with lf_new_game_options_free(); the
 * strings are owned by the options.
 */
typedef struct {
	gint      cell_x;
	gint      cell_y;
	gboolean  in_dungeon;
	gchar    *location;
	gchar    *region;
	gboolean  quick_character;
	gchar    *quick_class;
	gchar    *character_name;
	gboolean  tutorial;
	LfCharacterDocument *character;
} LfNewGameOptions;

GType lf_new_game_options_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NEW_GAME_OPTIONS (lf_new_game_options_get_type())

/**
 * lf_new_game_options_new:
 *
 * Options with the built-in defaults (Privateer's Hold, in the dungeon,
 * quick-start Spellsword, tutorial on).
 *
 * Returns: (transfer full): new options
 */
LfNewGameOptions *
lf_new_game_options_new(void);

/**
 * lf_new_game_options_new_from_config:
 * @config: the configuration (`start.*`, `world.start-region`)
 *
 * Returns: (transfer full): options read from @config
 */
LfNewGameOptions *
lf_new_game_options_new_from_config(LfConfig *config);

/**
 * lf_new_game_options_copy:
 * @options: options
 *
 * Returns: (transfer full): a deep copy
 */
LfNewGameOptions *
lf_new_game_options_copy(const LfNewGameOptions *options);

/**
 * lf_new_game_options_free:
 * @options: (nullable): options to free
 */
void
lf_new_game_options_free(LfNewGameOptions *options);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfNewGameOptions, lf_new_game_options_free)

/**
 * lf_new_game_options_set_character:
 * @options: options
 * @character: (nullable): a finished character (a reference is taken),
 *   %NULL for the quick-start character
 *
 * M4: the character lf_new_game_start() builds the player from
 * (lf_character_document_create_player()).
 */
void
lf_new_game_options_set_character(
	LfNewGameOptions    *options,
	LfCharacterDocument *character
);

/**
 * lf_new_game_get_start_space:
 * @location: (nullable): the location at the start cell, %NULL when the
 *   cell has none
 * @in_dungeon: the `start.in-dungeon` option
 *
 * Daggerfall Unity's start rule: the game starts in the dungeon only
 * when the cell has a location, the option asks for it and the
 * location has a dungeon; otherwise outside.
 *
 * Returns: %LF_SPACE_DUNGEON or %LF_SPACE_EXTERIOR
 */
LfSpace
lf_new_game_get_start_space(
	LfLocation *location,
	gboolean    in_dungeon
);

/**
 * lf_new_game_resolve_start:
 * @maps: MAPS.BSA
 * @options: the options
 * @out_map_x: (out) (optional): the start map pixel X
 * @out_map_y: (out) (optional): the start map pixel Y
 * @out_location: (out) (transfer full) (optional) (nullable): the
 *   location at the start, %NULL when the cell has none
 * @error: return location for a #GError
 *
 * The start map pixel: @options's location's pixel when named
 * (%LF_ERROR_NOT_FOUND when it does not exist), otherwise the cell,
 * clamped to the map.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_new_game_resolve_start(
	LfMapsFile              *maps,
	const LfNewGameOptions  *options,
	gint                    *out_map_x,
	gint                    *out_map_y,
	LfLocation             **out_location,
	GError                 **error
);

/**
 * lf_new_game_start:
 * @session: a session (any space; it is reset)
 * @options: the options
 * @error: return location for a #GError
 *
 * Starts a new game, as `StartNewCharacter`:
 *
 * 1. sets the classic start time on the session clock
 *    (lf_world_time_set_classic_start());
 * 2. records the character: quick start (name, `quick_class`); full
 *    character creation is M4;
 * 3. resolves the start (lf_new_game_resolve_start()) and applies the
 *    start rule (lf_new_game_get_start_space()): the dungeon at its
 *    start marker (lf_world_enter_dungeon() without the enter marker)
 *    or the exterior (lf_world_teleport_map_pixel() with
 *    %LF_ARRIVAL_ORIGIN);
 * 4. puts the player at the arrival point, facing its heading;
 * 5. emits %LF_HOOK_NEW_GAME with "map-x", "map-y" (ints), "space"
 *    (#LfSpace nick), "location-name", "region-name" (when there is a
 *    location), "character-name", "character-class" (strings),
 *    "quick-character", "tutorial" (bools).
 *
 * Quests (`_TUTOR__`, `_BRISIEN`) start from M7.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_new_game_start(
	LfSession               *session,
	const LfNewGameOptions  *options,
	GError                 **error
);

G_END_DECLS

#endif /* LF_NEW_GAME_H */
