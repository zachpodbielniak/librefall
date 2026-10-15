/*
 * lf-save-game.h - save slots: quicksave, quickload, autosave, manual
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.6 (save).  Built on libregnum's
 * LrgSaveManager / LrgSaveable (one saveable section per subsystem);
 * what is saved follows Daggerfall Unity's SaveLoadManager and the
 * API/Save records (MIT).  See docs/save/save-games.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SAVE_GAME_H
#define LF_SAVE_GAME_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_SAVE_FORMAT_VERSION:
 *
 * Version of the save format; a load of a newer version fails with
 * %LF_ERROR_INCOMPATIBLE, older versions are migrated per section.
 */
#define LF_SAVE_FORMAT_VERSION (1)

/**
 * LF_SAVE_QUICK_SLOT:
 *
 * Slot name of the quicksave.
 */
#define LF_SAVE_QUICK_SLOT "quicksave"

/**
 * LF_SAVE_AUTO_SLOT:
 *
 * Slot name of the autosave.
 */
#define LF_SAVE_AUTO_SLOT "autosave"

/**
 * LfSaveSlotInfo:
 * @slot: the slot name (file stem)
 * @kind: why it was written
 * @description: the player-visible name ("Quicksave", a typed name)
 * @character_name: the player's name
 * @location_name: (nullable): location at save time
 * @space: the space at save time
 * @level: the player's level
 * @game_time: classic game seconds (lf_world_time_to_seconds())
 * @real_time: wall clock, microseconds since the epoch (UTC)
 * @format_version: %LF_SAVE_FORMAT_VERSION it was written with
 * @path: the file
 *
 * What the save window lists for one slot, read from the save's header
 * without loading it.
 */
typedef struct {
	gchar     *slot;
	LfSaveKind kind;
	gchar     *description;
	gchar     *character_name;
	gchar     *location_name;
	LfSpace    space;
	gint       level;
	gint64     game_time;
	gint64     real_time;
	guint      format_version;
	gchar     *path;
} LfSaveSlotInfo;

GType lf_save_slot_info_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SAVE_SLOT_INFO (lf_save_slot_info_get_type())

/**
 * lf_save_slot_info_copy:
 * @self: slot information
 *
 * Returns: (transfer full): a copy
 */
LfSaveSlotInfo *
lf_save_slot_info_copy(const LfSaveSlotInfo *self);

/**
 * lf_save_slot_info_free:
 * @self: (transfer full): slot information
 */
void
lf_save_slot_info_free(LfSaveSlotInfo *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSaveSlotInfo, lf_save_slot_info_free)

/**
 * LfSaveSectionSave:
 * @user_data: the data given to lf_save_game_register_section()
 * @error: return location for a #GError
 *
 * Produces a section's state.
 *
 * Returns: (transfer full) (nullable): the state, %NULL with @error set
 */
typedef GVariant *(*LfSaveSectionSave) (gpointer   user_data,
                                        GError   **error);

/**
 * LfSaveSectionLoad:
 * @state: the state the save function produced
 * @user_data: the data given to lf_save_game_register_section()
 * @error: return location for a #GError
 *
 * Restores a section.
 *
 * Returns: %TRUE on success
 */
typedef gboolean (*LfSaveSectionLoad) (GVariant  *state,
                                       gpointer   user_data,
                                       GError   **error);

#define LF_TYPE_SAVE_GAME (lf_save_game_get_type())

G_DECLARE_FINAL_TYPE(LfSaveGame, lf_save_game, LF, SAVE_GAME, GObject)

/**
 * LfSaveGame:
 *
 * Writes and reads save slots for one #LfSession.  A save is one file
 * per slot in the save directory (`saves.dir`, default
 * `$XDG_DATA_HOME/librefall/saves`) written through libregnum's
 * `LrgSaveManager`; every subsystem is one `LrgSaveable` section whose
 * state is a #GVariant:
 *
 * | section     | state from                                          |
 * |-------------+-----------------------------------------------------|
 * | header      | #LfSaveSlotInfo fields                              |
 * | session     | seed, tick, #LfRandom state, look, quests, character |
 * | time        | lf_world_time_to_seconds()                          |
 * | world       | lf_world_save_state() (space, location, return point) |
 * | player      | lf_entity_save_state() of the #LfPlayer, motor feet |
 * | entities    | lf_entity_manager_save_state()                      |
 * | loot        | lf_loot_system_save_state()                         |
 * | actions     | lf_action_system_save_state() (doors, platforms, locks per space) |
 * | hooks       | fields %LF_HOOK_SAVE handlers added                 |
 * | sections    | lf_save_game_register_section() sections (mods)     |
 *
 * Saving: %LF_HOOK_SAVE ("slot", "kind"; handlers add fields), every
 * section, the file is written atomically, then
 * %LF_HOOK_SAVE_SLOT_WRITTEN ("slot", "kind", "path", "description").
 * Loading: the file is read and validated completely first (format
 * version, every section parses, the header's version, the saved
 * space's location); then the session is reset, the clock is set (before
 * the space: dungeon textures follow the season), the world restores the
 * space, entities, loot and actions follow, the player is placed, and
 * %LF_HOOK_LOAD fires ("slot", "kind" plus the stored hook fields).  A
 * failed load leaves the running game untouched: a failure after the
 * reset restores a snapshot of the game taken before it.  Seed, tick
 * and simulated time are stored for reference only (a session cannot
 * be rewound).
 *
 * Files: `<directory>/<slot>.yaml`, written atomically.  A presentation
 * may keep a screenshot beside a slot as `<slot>.png`;
 * lf_save_game_delete_slot() removes it with the slot.
 *
 * Autosave (`saves.autosave`): lf_save_game_autosave(); with
 * `saves.autosave-on-transition` it runs after every
 * #LfWorld::space-changed that the player caused (not during a load).
 *
 * Signals: #LfSaveGame::saved (slot), #LfSaveGame::loaded (slot).
 */

/**
 * lf_save_game_new:
 * @session: the session to save (weak reference: the session owns it)
 *
 * Reads `saves.dir`; connects the autosave to the session's world.
 *
 * Returns: (transfer full): the save game
 */
LfSaveGame *
lf_save_game_new(LfSession *session);

/**
 * lf_save_game_default_directory:
 *
 * Returns: (transfer full): `$XDG_DATA_HOME/librefall/saves`
 */
gchar *
lf_save_game_default_directory(void);

/**
 * lf_save_game_get_directory:
 * @self: an #LfSaveGame
 *
 * Returns: (transfer none): the save directory
 */
const gchar *
lf_save_game_get_directory(LfSaveGame *self);

/**
 * lf_save_game_set_directory:
 * @self: an #LfSaveGame
 * @directory: (nullable): a directory, %NULL for `saves.dir`
 */
void
lf_save_game_set_directory(
	LfSaveGame  *self,
	const gchar *directory
);

/**
 * lf_save_game_is_valid_slot_name:
 * @slot: a slot name
 *
 * Returns: %TRUE for 1..64 characters of letters, digits, '-' and '_'
 */
gboolean
lf_save_game_is_valid_slot_name(const gchar *slot);

/**
 * lf_save_game_save:
 * @self: an #LfSaveGame
 * @slot: a slot name
 * @kind: why
 * @description: (nullable): a player-visible name, %NULL for the slot
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_CONFIG for a bad slot name,
 *   %LF_ERROR_IO, %LF_ERROR_FAILED while dead or with no space loaded
 */
gboolean
lf_save_game_save(
	LfSaveGame   *self,
	const gchar  *slot,
	LfSaveKind    kind,
	const gchar  *description,
	GError      **error
);

/**
 * lf_save_game_load:
 * @self: an #LfSaveGame
 * @slot: a slot name
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND, %LF_ERROR_INVALID_DATA,
 *   %LF_ERROR_INCOMPATIBLE (nothing changed)
 */
gboolean
lf_save_game_load(
	LfSaveGame   *self,
	const gchar  *slot,
	GError      **error
);

/**
 * lf_save_game_quicksave:
 * @self: an #LfSaveGame
 * @error: return location for a #GError
 *
 * The `quicksave` action: %LF_SAVE_QUICK_SLOT, kind quick.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_save_game_quicksave(
	LfSaveGame  *self,
	GError     **error
);

/**
 * lf_save_game_quickload:
 * @self: an #LfSaveGame
 * @error: return location for a #GError
 *
 * The `quickload` action.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND without a quicksave
 */
gboolean
lf_save_game_quickload(
	LfSaveGame  *self,
	GError     **error
);

/**
 * lf_save_game_autosave:
 * @self: an #LfSaveGame
 * @error: return location for a #GError
 *
 * Writes %LF_SAVE_AUTO_SLOT when `saves.autosave` is on.
 *
 * Returns: %TRUE when written or disabled
 */
gboolean
lf_save_game_autosave(
	LfSaveGame  *self,
	GError     **error
);

/**
 * lf_save_game_list_slots:
 * @self: an #LfSaveGame
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (element-type LfSaveSlotInfo) (nullable): the
 *   slots, newest first (unreadable files are skipped with a warning),
 *   or %NULL with %LF_ERROR_IO
 */
GPtrArray *
lf_save_game_list_slots(
	LfSaveGame  *self,
	GError     **error
);

/**
 * lf_save_game_list_directory:
 * @directory: a save directory
 * @error: return location for a #GError
 *
 * As lf_save_game_list_slots() without a session (`--list-saves`).  A
 * missing directory is an empty list.
 *
 * Returns: (transfer full) (element-type LfSaveSlotInfo) (nullable): the
 *   slots, newest first
 */
GPtrArray *
lf_save_game_list_directory(
	const gchar  *directory,
	GError      **error
);

/**
 * lf_save_game_slot_exists:
 * @self: an #LfSaveGame
 * @slot: a slot name
 *
 * Returns: %TRUE when the slot's file exists
 */
gboolean
lf_save_game_slot_exists(
	LfSaveGame  *self,
	const gchar *slot
);

/**
 * lf_save_game_delete_slot:
 * @self: an #LfSaveGame
 * @slot: a slot name
 * @error: return location for a #GError
 *
 * Returns: %TRUE when deleted; %LF_ERROR_NOT_FOUND
 */
gboolean
lf_save_game_delete_slot(
	LfSaveGame   *self,
	const gchar  *slot,
	GError      **error
);

/**
 * lf_save_game_register_section:
 * @self: an #LfSaveGame
 * @name: a section name (letters, digits, '-'); not a built-in one
 * @save_func: (scope notified) (closure user_data) (destroy destroy): produces the state
 * @load_func: (scope notified) (closure user_data) (destroy destroy): restores it
 * @user_data: data for both
 * @destroy: (nullable): frees @user_data when the section is unregistered
 *
 * Adds a section saved after the built-in ones and loaded after them
 * (mods, later milestones' systems such as quests).  A save that lacks
 * the section loads without calling @load_func.
 *
 * Returns: %FALSE when @name is taken
 */
gboolean
lf_save_game_register_section(
	LfSaveGame        *self,
	const gchar       *name,
	LfSaveSectionSave  save_func,
	LfSaveSectionLoad  load_func,
	gpointer           user_data,
	GDestroyNotify     destroy
);

/**
 * lf_save_game_unregister_section:
 * @self: an #LfSaveGame
 * @name: a section name
 *
 * Returns: %TRUE when it was registered
 */
gboolean
lf_save_game_unregister_section(
	LfSaveGame  *self,
	const gchar *name
);

/**
 * lf_save_game_is_loading:
 * @self: an #LfSaveGame
 *
 * Returns: %TRUE while lf_save_game_load() restores (transitions then
 *   do not autosave)
 */
gboolean
lf_save_game_is_loading(LfSaveGame *self);

G_END_DECLS

#endif /* LF_SAVE_GAME_H */
