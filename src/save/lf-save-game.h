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
 * Version of the save file format.  A save of an older format is
 * converted on load, step by step (U8.1, docs/save/conversion.org); a
 * newer one fails with %LF_ERROR_INCOMPATIBLE.  Format 1 (v0.1.0) had
 * no section versions; format 2 stores every section's version in the
 * header (`section-versions`).
 */
#define LF_SAVE_FORMAT_VERSION (2)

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

/**
 * LfSaveSectionStep:
 * @state: a registered section's state at the step's from version
 * @user_data: the data given to lf_save_game_register_step()
 * @error: return location for a #GError
 *
 * Converts a registered section's state from one version to the next
 * (U8.1).  Runs while a save is read, before anything is restored; it
 * sees only the state.
 *
 * Returns: (transfer full) (nullable): the converted state (a floating
 *   reference is sunk), %NULL with @error set
 */
typedef GVariant *(*LfSaveSectionStep) (GVariant  *state,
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
 * | sections    | lf_save_game_register_section() sections (subsystems, mods) |
 *
 * Versions (U8.1): the header stores %LF_SAVE_FORMAT_VERSION and every
 * section's version (`section-versions`); a save of an older release is
 * converted on load, document steps first, then every section's steps
 * (docs/save/conversion.org).  Sections of a save that nobody registered
 * (a mod not installed now) are kept and written back by every later
 * save until a new game starts.  When a save of another version is
 * overwritten, the original is kept once beside it as
 * `<slot>.v<N>.yaml` (N its format version), which listings ignore.
 *
 * Saving: %LF_HOOK_SAVE ("slot", "kind"; handlers add fields), every
 * section, the file is written atomically, then
 * %LF_HOOK_SAVE_SLOT_WRITTEN ("slot", "kind", "path", "description").
 * Loading: the file is read, converted and validated completely first
 * (every section parses, the conversion succeeds, the saved space's
 * location); then the session is reset, the clock is set (before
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
 * Returns: (transfer full): the active profile's saves
 *   (lf_profile_get_saves_dir(): `$XDG_DATA_HOME/librefall/saves` for the
 *   default profile)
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
 * @version: the version of the layout @save_func writes (at least 1);
 *   a built-in subsystem's section must pass the version librefall
 *   declares for it
 * @save_func: (scope notified) (closure user_data) (destroy destroy): produces the state
 * @load_func: (scope notified) (closure user_data) (destroy destroy): restores it
 * @user_data: data for both
 * @destroy: (nullable): frees @user_data when the section is unregistered
 *
 * Adds a section saved after the built-in ones and loaded after them
 * (mods, later milestones' systems such as quests).  A save that lacks
 * the section loads without calling @load_func.  A save holding the
 * section at an older version is converted with the steps of
 * lf_save_game_register_step() before @load_func sees it; a newer
 * version fails the load with %LF_ERROR_INCOMPATIBLE.
 *
 * Returns: %FALSE when @name is taken, invalid, @version is 0 or
 *   differs from a built-in section's declared version
 */
gboolean
lf_save_game_register_section(
	LfSaveGame        *self,
	const gchar       *name,
	guint              version,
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
 * lf_save_game_register_step:
 * @self: an #LfSaveGame
 * @section: a registered (or yet to be registered) section's name; not
 *   a built-in one
 * @from_version: the version the step reads; it writes @from_version + 1
 * @description: (nullable): what it changes, for logs and errors
 * @func: (scope notified) (closure user_data) (destroy destroy): the conversion
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data with the step (at once when it
 *   is refused)
 * @error: return location for a #GError
 *
 * Adds a conversion step for a mod's section (U8.1).  A save holding
 * the section at version N loads through every step from N to the
 * version the section is registered with; a missing step fails the
 * load with %LF_ERROR_INCOMPATIBLE naming it.  Unregistering the section
 * removes its steps.
 *
 * Returns: %TRUE on success; %LF_ERROR_CONFIG for a built-in section, a
 *   bad name or version, or a step that exists already
 */
gboolean
lf_save_game_register_step(
	LfSaveGame         *self,
	const gchar        *section,
	guint               from_version,
	const gchar        *description,
	LfSaveSectionStep   func,
	gpointer            user_data,
	GDestroyNotify      destroy,
	GError            **error
);

/**
 * lf_save_game_get_section_version:
 * @self: an #LfSaveGame
 * @name: a section name
 *
 * Returns: the version a save writes @name at: a registered section's
 *   declared version, a built-in section's current one, 0 otherwise
 */
guint
lf_save_game_get_section_version(
	LfSaveGame  *self,
	const gchar *name
);

/**
 * lf_save_game_get_section_names:
 * @self: an #LfSaveGame
 *
 * Returns: (transfer full) (array zero-terminated=1): the registered
 *   sections, in name order
 */
gchar **
lf_save_game_get_section_names(LfSaveGame *self);

/**
 * lf_save_game_get_migrator:
 * @self: an #LfSaveGame
 *
 * The migrator a load converts with: every built-in section's steps and
 * what the mods registered (lf_save_game_register_step()).  The mods'
 * steps live as long as their scripts; `--upgrade-saves` converts the
 * slots that hold a mod's section with it.
 *
 * Returns: (transfer none) (type GObject.Object): the #LrgSaveMigrator
 */
gpointer
lf_save_game_get_migrator(LfSaveGame *self);

/**
 * lf_save_game_get_builtin_version:
 * @name: a section name
 *
 * Returns: the current version of a built-in section (the file's own
 *   ones and those librefall's subsystems register), 0 for any other
 */
guint
lf_save_game_get_builtin_version(const gchar *name);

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
