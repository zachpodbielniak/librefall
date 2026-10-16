/*
 * lf-ui-addon-host.h - WoW-style UI addons: discovery, loading, saved
 *                      variables, frame replacement and bindings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 U10.1.  An addon is a mod (mod.yaml, LrgModManifest) with a `ui:`
 * section: declarative frame files, scripts in any LrgScripting
 * language, saved variables, dependencies and load-on-demand.  See
 * docs/ui/addons.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ADDON_HOST_H
#define LF_UI_ADDON_HOST_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "ui/lf-ui-manager.h"
#include "save/lf-save-game.h"

G_BEGIN_DECLS

/**
 * LF_UI_ADDON_INTERFACE_VERSION:
 *
 * The addon interface this build implements.  An addon whose
 * `ui.interface` is greater is refused (it needs a newer librefall).
 */
#define LF_UI_ADDON_INTERFACE_VERSION (1)

/**
 * LF_UI_ADDON_SAVE_SECTION:
 *
 * The #LfSaveGame section holding the character scope saved variables
 * (`a{sv}`: addon id to an `a{sv}` of variables).
 */
#define LF_UI_ADDON_SAVE_SECTION "ui-addons"

/**
 * LF_UI_ADDON_HIDDEN_NAME:
 *
 * Global name of the hidden frame replaced built-in frames are parked
 * under (a frame under a hidden parent is never visible, whatever its
 * own code shows).
 */
#define LF_UI_ADDON_HIDDEN_NAME "LfAddonHiddenFrames"

/**
 * LF_UI_ADDON_DRIVER_NAME:
 *
 * Global name of the host's invisible, always shown frame whose OnUpdate
 * keeps replacements in step with the frames they replace.
 */
#define LF_UI_ADDON_DRIVER_NAME "LfAddonDriver"

/**
 * LF_UI_ADDON_KEY_PREFIX:
 *
 * Bindings whose name starts with this prefix ("key:F5") bind a raw key
 * name, handled by lf_ui_addon_host_handle_key(); any other binding
 * name is an input action (%LF_HOOK_INPUT_ACTION's "action").
 */
#define LF_UI_ADDON_KEY_PREFIX "key:"

/**
 * LfUiAddonState:
 * @LF_UI_ADDON_STATE_DISCOVERED: known and enabled, not loaded (a
 *   load-on-demand addon stays here until something loads it)
 * @LF_UI_ADDON_STATE_DISABLED: switched off (`ui.addons.disabled`,
 *   lf_ui_addon_host_set_addon_enabled() or every addon off)
 * @LF_UI_ADDON_STATE_LOADED: its scripts ran and its frames exist
 * @LF_UI_ADDON_STATE_FAILED: its manifest, a dependency, a frame file or
 *   a script failed; lf_ui_addon_host_get_addon_info() has the reason
 *
 * Lifecycle state of one addon.
 */
typedef enum {
	LF_UI_ADDON_STATE_DISCOVERED,
	LF_UI_ADDON_STATE_DISABLED,
	LF_UI_ADDON_STATE_LOADED,
	LF_UI_ADDON_STATE_FAILED
} LfUiAddonState;

GType lf_ui_addon_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_ADDON_STATE (lf_ui_addon_state_get_type())

/**
 * LfUiAddonScope:
 * @LF_UI_ADDON_SCOPE_ACCOUNT: shared by every character, stored as YAML
 *   under the account directory (`$XDG_CONFIG_HOME/librefall/addons`)
 * @LF_UI_ADDON_SCOPE_CHARACTER: stored in the save game
 *   (%LF_UI_ADDON_SAVE_SECTION)
 *
 * Where a saved variable lives.
 */
typedef enum {
	LF_UI_ADDON_SCOPE_ACCOUNT,
	LF_UI_ADDON_SCOPE_CHARACTER
} LfUiAddonScope;

GType lf_ui_addon_scope_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_ADDON_SCOPE (lf_ui_addon_scope_get_type())

#define LF_TYPE_UI_ADDON_HOST (lf_ui_addon_host_get_type())

G_DECLARE_FINAL_TYPE(LfUiAddonHost, lf_ui_addon_host, LF, UI_ADDON_HOST, GObject)

/**
 * LfUiAddonHost:
 *
 * Loads UI addons into one #LfUiManager.  Discovery reads every
 * `<search path>/<dir>/mod.yaml` with a `ui:` mapping; loading an addon
 * loads its required dependencies first (load-on-demand ones too),
 * registers the templates of its frame files, runs its scripts in one
 * scripting context with the `lf.*` API (owner = addon id) and then
 * builds its frames.  Everything an addon creates is owned by its id:
 * unloading destroys its frames, hook handlers, bindings, templates and
 * replacements and writes its account variables.
 *
 * The host is reachable from its manager (lf_ui_addon_host_from_manager())
 * so `lf.ui.*` calls from ordinary mods and `--script` files use it too.
 */

/**
 * lf_ui_addon_host_new:
 * @ui: the UI manager addons build into
 * @config: the configuration (`ui.addons.*` keys, when this build has them)
 * @hooks: the hook bus scripts and bindings use
 *
 * Creates the host, its hidden and driver frames and the input-action
 * handler for bindings.  The account directory defaults to
 * `$XDG_CONFIG_HOME/librefall/addons`.
 *
 * Returns: (transfer full): a new #LfUiAddonHost
 */
LfUiAddonHost *
lf_ui_addon_host_new(
	LfUiManager *ui,
	LfConfig    *config,
	LfHookBus   *hooks
);

/**
 * lf_ui_addon_host_from_manager:
 * @ui: a UI manager
 *
 * Returns: (transfer none) (nullable): the host created on @ui, if any
 */
LfUiAddonHost *
lf_ui_addon_host_from_manager(LfUiManager *ui);

/**
 * lf_ui_addon_host_get_manager:
 * @self: an #LfUiAddonHost
 *
 * Returns: (transfer none) (nullable): the UI manager, %NULL once it is gone
 */
LfUiManager *
lf_ui_addon_host_get_manager(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_set_session:
 * @self: an #LfUiAddonHost
 * @session: (nullable): the running session (weak)
 *
 * Remembered for addons loaded later and handed to the `lf.*` API of
 * the loaded ones (game queries need it).
 */
void
lf_ui_addon_host_set_session(
	LfUiAddonHost *self,
	LfSession     *session
);

/**
 * lf_ui_addon_host_set_game:
 * @self: an #LfUiAddonHost
 * @game: (nullable): the windowed game (weak)
 *
 * The game counterpart of lf_ui_addon_host_set_session().
 */
void
lf_ui_addon_host_set_game(
	LfUiAddonHost *self,
	LfGame        *game
);

/**
 * lf_ui_addon_host_add_search_path:
 * @self: an #LfUiAddonHost
 * @path: a directory holding addon (mod) directories
 *
 * Adds a directory searched by lf_ui_addon_host_discover(), after the
 * ones added before (the first addon of an id wins).
 */
void
lf_ui_addon_host_add_search_path(
	LfUiAddonHost *self,
	const gchar   *path
);

/**
 * lf_ui_addon_host_add_bundled_search_paths:
 * @self: an #LfUiAddonHost
 *
 * Adds the directories of the addons that ship with librefall, after
 * the paths added before (so the user's addons of the same id win): the
 * installed `$(datadir)/librefall/mods`, then, in a build run from its
 * source tree, the tree's `data/mods`.  Only mods with a `ui:` section
 * are addons, so the example script mods beside the example addon are
 * not loaded by the addon host.  Missing directories are skipped.
 */
void
lf_ui_addon_host_add_bundled_search_paths(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_get_search_paths:
 * @self: an #LfUiAddonHost
 *
 * Returns: (transfer full) (array zero-terminated=1): the search paths
 */
gchar **
lf_ui_addon_host_get_search_paths(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_get_account_dir:
 * @self: an #LfUiAddonHost
 *
 * Returns: (transfer none): where account variables and the addon
 *   enable list are stored
 */
const gchar *
lf_ui_addon_host_get_account_dir(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_set_account_dir:
 * @self: an #LfUiAddonHost
 * @dir: the account directory
 *
 * Changes where account variables live; only before any addon loaded.
 */
void
lf_ui_addon_host_set_account_dir(
	LfUiAddonHost *self,
	const gchar   *dir
);

/**
 * lf_ui_addon_host_set_enabled:
 * @self: an #LfUiAddonHost
 * @enabled: whether addons load at all (`ui.addons.enabled`)
 *
 * With addons off, lf_ui_addon_host_load_all() and
 * lf_ui_addon_host_load_addon() load nothing.  Turning them off does
 * not unload the loaded ones.
 */
void
lf_ui_addon_host_set_enabled(
	LfUiAddonHost *self,
	gboolean       enabled
);

/**
 * lf_ui_addon_host_get_enabled:
 * @self: an #LfUiAddonHost
 *
 * Returns: whether addons load at all
 */
gboolean
lf_ui_addon_host_get_enabled(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_set_disabled:
 * @self: an #LfUiAddonHost
 * @ids: (nullable) (array zero-terminated=1): addon ids switched off by
 *   configuration (`ui.addons.disabled`)
 *
 * Replaces the configured list; ids switched off at run time
 * (lf_ui_addon_host_set_addon_enabled(), stored in the account
 * directory) stay off too.
 */
void
lf_ui_addon_host_set_disabled(
	LfUiAddonHost       *self,
	const gchar * const *ids
);

/**
 * lf_ui_addon_host_discover:
 * @self: an #LfUiAddonHost
 * @error: return location for a #GError
 *
 * Unloads every addon, then scans the search paths.  A directory whose
 * mod.yaml has no `ui:` mapping is not an addon; a broken manifest or
 * `ui:` section becomes a failed addon (named after its directory) so
 * it is reported, never skipped silently.
 *
 * Returns: the number of addons found (failed ones included), 0 with
 *   @error set only when no search path could be read
 */
guint
lf_ui_addon_host_discover(
	LfUiAddonHost  *self,
	GError        **error
);

/**
 * lf_ui_addon_host_load_all:
 * @self: an #LfUiAddonHost
 * @error: return location for a #GError
 *
 * Loads every enabled addon that is not load-on-demand, in discovery
 * order (dependencies first).  A failure never stops the others.
 *
 * Returns: %TRUE when nothing failed; otherwise %FALSE with @error
 *   summarising every failure
 */
gboolean
lf_ui_addon_host_load_all(
	LfUiAddonHost  *self,
	GError        **error
);

/**
 * lf_ui_addon_host_load_addon:
 * @self: an #LfUiAddonHost
 * @id: an addon id
 * @error: return location for a #GError
 *
 * Loads one addon (load-on-demand or not) after its required
 * dependencies; optional dependencies that exist load first too.
 * Loading a loaded addon succeeds without doing anything.
 *
 * Returns: %TRUE when @id is loaded
 */
gboolean
lf_ui_addon_host_load_addon(
	LfUiAddonHost  *self,
	const gchar    *id,
	GError        **error
);

/**
 * lf_ui_addon_host_unload_addon:
 * @self: an #LfUiAddonHost
 * @id: an addon id
 *
 * Unloads @id and every loaded addon that requires it (dependents
 * first): %LF_UI_EVENT_ADDON_UNLOADED, account variables written,
 * replacements restored, frames, bindings, templates and hook handlers
 * removed, the scripting context dropped.
 *
 * Returns: %TRUE when @id was loaded
 */
gboolean
lf_ui_addon_host_unload_addon(
	LfUiAddonHost *self,
	const gchar   *id
);

/**
 * lf_ui_addon_host_unload_all:
 * @self: an #LfUiAddonHost
 *
 * Unloads every addon, reverse load order.
 */
void
lf_ui_addon_host_unload_all(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_list_addons:
 * @self: an #LfUiAddonHost
 *
 * Returns: (transfer full) (array zero-terminated=1): every discovered
 *   addon id, in discovery order
 */
gchar **
lf_ui_addon_host_list_addons(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_get_state:
 * @self: an #LfUiAddonHost
 * @id: an addon id
 *
 * Returns: the addon's state (%LF_UI_ADDON_STATE_FAILED for an unknown id)
 */
LfUiAddonState
lf_ui_addon_host_get_state(
	LfUiAddonHost *self,
	const gchar   *id
);

/**
 * lf_ui_addon_host_get_addon_info:
 * @self: an #LfUiAddonHost
 * @id: an addon id
 * @out_title: (out) (optional) (transfer none) (nullable): `ui.title`,
 *   else the manifest name
 * @out_version: (out) (optional) (transfer none) (nullable): the version
 * @out_error: (out) (optional) (transfer none) (nullable): why it failed
 * @out_load_on_demand: (out) (optional): `ui.load-on-demand`
 *
 * Returns: %TRUE when @id was discovered
 */
gboolean
lf_ui_addon_host_get_addon_info(
	LfUiAddonHost  *self,
	const gchar    *id,
	const gchar   **out_title,
	const gchar   **out_version,
	const gchar   **out_error,
	gboolean       *out_load_on_demand
);

/**
 * lf_ui_addon_host_get_dependencies:
 * @self: an #LfUiAddonHost
 * @id: an addon id
 * @optional: %TRUE for the optional dependencies
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   required (or optional) dependency ids, %NULL for an unknown addon
 */
gchar **
lf_ui_addon_host_get_dependencies(
	LfUiAddonHost *self,
	const gchar   *id,
	gboolean       optional
);

/**
 * lf_ui_addon_host_set_addon_enabled:
 * @self: an #LfUiAddonHost
 * @id: an addon id
 * @enabled: %FALSE switches it off (unloading it and its dependents)
 * @error: return location for a #GError
 *
 * The choice is stored in the account directory (`addons.yaml`) and
 * survives restarts.  Enabling does not load; addons configured off
 * (lf_ui_addon_host_set_disabled()) cannot be enabled here.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_addon_host_set_addon_enabled(
	LfUiAddonHost  *self,
	const gchar    *id,
	gboolean        enabled,
	GError        **error
);

/**
 * lf_ui_addon_host_is_addon_enabled:
 * @self: an #LfUiAddonHost
 * @id: an addon id
 *
 * Returns: %TRUE when @id would load (discovered, not switched off)
 */
gboolean
lf_ui_addon_host_is_addon_enabled(
	LfUiAddonHost *self,
	const gchar   *id
);

/**
 * lf_ui_addon_host_get_scripting:
 * @self: an #LfUiAddonHost
 * @id: an addon id
 *
 * Returns: (transfer none) (nullable) (type GObject): the addon's
 *   #LrgScripting context while it is loaded and has scripts
 */
gpointer
lf_ui_addon_host_get_scripting(
	LfUiAddonHost *self,
	const gchar   *id
);

/* --- saved variables --- */

/**
 * lf_ui_addon_host_set_saved_variable:
 * @self: an #LfUiAddonHost
 * @id: the addon (or any owner tag: scripts outside addons get their
 *   own namespace)
 * @scope: account or character
 * @key: the variable name (non-empty, at most 128 bytes)
 * @value: (nullable): a string, int64, double or boolean #GVariant
 *   (`s`, `x`, `d`, `b`; a floating reference is consumed, also when
 *   the value is refused); %NULL removes the variable
 * @error: return location for a #GError
 *
 * An addon that lists `saved-variables` (account) or
 * `saved-variables-per-character` in its `ui:` section may only set the
 * names it lists for that scope.  Account variables are written when
 * the addon unloads, at shutdown and by
 * lf_ui_addon_host_write_account_variables().
 *
 * Returns: %TRUE on success, %FALSE with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_ui_addon_host_set_saved_variable(
	LfUiAddonHost   *self,
	const gchar     *id,
	LfUiAddonScope   scope,
	const gchar     *key,
	GVariant        *value,
	GError         **error
);

/**
 * lf_ui_addon_host_get_saved_variable:
 * @self: an #LfUiAddonHost
 * @id: the owner
 * @scope: account or character
 * @key: the variable name
 *
 * Account variables of an addon not loaded yet are read from its file
 * on first use.
 *
 * Returns: (transfer full) (nullable): the value, %NULL when unset
 */
GVariant *
lf_ui_addon_host_get_saved_variable(
	LfUiAddonHost  *self,
	const gchar    *id,
	LfUiAddonScope  scope,
	const gchar    *key
);

/**
 * lf_ui_addon_host_list_saved_variables:
 * @self: an #LfUiAddonHost
 * @id: the owner
 * @scope: account or character
 *
 * Returns: (transfer full) (array zero-terminated=1): the set variable
 *   names, sorted
 */
gchar **
lf_ui_addon_host_list_saved_variables(
	LfUiAddonHost  *self,
	const gchar    *id,
	LfUiAddonScope  scope
);

/**
 * lf_ui_addon_host_save_character_variables:
 * @self: an #LfUiAddonHost
 *
 * The character scope of every owner, for a save game.
 *
 * Returns: (transfer full): `a{sv}` mapping owner ids to `a{sv}`
 *   dictionaries of variables
 */
GVariant *
lf_ui_addon_host_save_character_variables(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_restore_character_variables:
 * @self: an #LfUiAddonHost
 * @state: a state from lf_ui_addon_host_save_character_variables()
 * @error: return location for a #GError
 *
 * Validates all of @state first (types and names), then replaces the
 * character scope and fires %LF_UI_EVENT_SAVED_VARIABLES_LOADED.  A bad
 * state leaves the variables untouched.
 *
 * Returns: %TRUE on success, %FALSE with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_ui_addon_host_restore_character_variables(
	LfUiAddonHost  *self,
	GVariant       *state,
	GError        **error
);

/**
 * lf_ui_addon_host_clear_character_variables:
 * @self: an #LfUiAddonHost
 *
 * Forgets every character variable (a new character starts empty).
 */
void
lf_ui_addon_host_clear_character_variables(LfUiAddonHost *self);

/**
 * lf_ui_addon_host_write_account_variables:
 * @self: an #LfUiAddonHost
 * @id: (nullable): one owner, %NULL for every owner with changes
 * @error: return location for a #GError
 *
 * Writes `<account dir>/<id>.yaml` atomically for owners whose account
 * variables changed since they were read or written.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_addon_host_write_account_variables(
	LfUiAddonHost  *self,
	const gchar    *id,
	GError        **error
);

/**
 * lf_ui_addon_host_attach_save_game:
 * @self: an #LfUiAddonHost
 * @save_game: the save game of the session
 *
 * Registers %LF_UI_ADDON_SAVE_SECTION on @save_game, so saves carry the
 * character variables and loads restore them.  The section holds a weak
 * reference to the host: a save after the host is gone stores nothing.
 *
 * Returns: %TRUE when the section was registered (%FALSE when it exists)
 */
gboolean
lf_ui_addon_host_attach_save_game(
	LfUiAddonHost *self,
	LfSaveGame    *save_game
);

/* --- templates and frames --- */

/**
 * lf_ui_addon_host_load_frames:
 * @self: an #LfUiAddonHost
 * @owner: owner tag of the templates and frames (an addon id)
 * @text: a frame file (YAML, see docs/ui/addons.org)
 * @origin: the file name used in errors
 * @error: return location for a #GError
 *
 * Registers the file's templates under @owner, then builds its frames.
 * Scripts named in the file run in @owner's scripting context (a loaded
 * addon or a script the host knows); without one, a frame with scripts
 * fails.  Template names are global: a name another owner registered
 * is an error.  On failure the file's templates and frames are removed.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_addon_host_load_frames(
	LfUiAddonHost  *self,
	const gchar    *owner,
	const gchar    *text,
	const gchar    *origin,
	GError        **error
);

/**
 * lf_ui_addon_host_has_template:
 * @self: an #LfUiAddonHost
 * @name: a template name
 *
 * Returns: %TRUE when a loaded addon registered @name
 */
gboolean
lf_ui_addon_host_has_template(
	LfUiAddonHost *self,
	const gchar   *name
);

/**
 * lf_ui_addon_host_create_frame:
 * @self: an #LfUiAddonHost
 * @type_name: (nullable): a widget type ("Frame", "Texture",
 *   "FontString", "Button"); %NULL takes the template's
 * @name: (nullable): global name
 * @parent: (nullable): the parent, %NULL for UIParent
 * @templates: (nullable): comma-separated template names to inherit
 * @owner: (nullable): owner tag
 * @error: return location for a #GError
 *
 * WoW's `CreateFrame(type, name, parent, template)`: the frame with the
 * templates folded in (and their children), scripts bound in @owner's
 * context.
 *
 * Returns: (transfer none) (nullable): the frame, owned by the manager
 */
LfUiFrame *
lf_ui_addon_host_create_frame(
	LfUiAddonHost  *self,
	const gchar    *type_name,
	const gchar    *name,
	LfUiFrame      *parent,
	const gchar    *templates,
	const gchar    *owner,
	GError        **error
);

/**
 * lf_ui_addon_host_bind_script:
 * @self: an #LfUiAddonHost
 * @frame: a frame
 * @slot: the script slot
 * @owner: the owner whose scripting context holds @function
 * @function: (nullable): a global script function, %NULL clears the slot
 * @error: return location for a #GError
 *
 * Makes @slot of @frame call @function(frame_name, detail) in the
 * owner's context; detail is the event name for %LF_UI_SCRIPT_ON_EVENT
 * and the slot nick otherwise.  While it runs, `lf.ui.arg(field)` reads
 * the slot's argument bag (OnEvent fields, "delta", "button", ...).
 * Three failures in a row clear the slot.
 *
 * Returns: %TRUE on success, %FALSE when @owner has no scripting context
 */
gboolean
lf_ui_addon_host_bind_script(
	LfUiAddonHost  *self,
	LfUiFrame      *frame,
	LfUiScript      slot,
	const gchar    *owner,
	const gchar    *function,
	GError        **error
);

/**
 * lf_ui_addon_host_replace_frame:
 * @self: an #LfUiAddonHost
 * @name: the frame to replace (built-in or not; it may not exist yet)
 * @replacement: (nullable): the frame shown instead, %NULL only hides
 * @owner: (nullable): owner tag; unloading the owner restores @name
 * @error: return location for a #GError
 *
 * Parks @name under %LF_UI_ADDON_HIDDEN_NAME so it is never visible
 * whatever its own code shows, and mirrors its shown state onto
 * @replacement (opening a replaced built-in window shows the
 * replacement).  A frame created later under @name is parked as soon as
 * it appears.  One replacement per name: replacing again swaps it.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_addon_host_replace_frame(
	LfUiAddonHost  *self,
	const gchar    *name,
	const gchar    *replacement,
	const gchar    *owner,
	GError        **error
);

/**
 * lf_ui_addon_host_restore_frame:
 * @self: an #LfUiAddonHost
 * @name: a replaced frame
 *
 * Moves @name back under its parent and hides its replacement.
 *
 * Returns: %TRUE when @name was replaced
 */
gboolean
lf_ui_addon_host_restore_frame(
	LfUiAddonHost *self,
	const gchar   *name
);

/**
 * lf_ui_addon_host_get_replacement:
 * @self: an #LfUiAddonHost
 * @name: a frame name
 * @out_replacement: (out) (optional) (transfer none) (nullable): the
 *   replacement's name, %NULL when @name is only hidden
 *
 * Returns: %TRUE when @name is replaced or hidden by an addon
 */
gboolean
lf_ui_addon_host_get_replacement(
	LfUiAddonHost  *self,
	const gchar    *name,
	const gchar   **out_replacement
);

/**
 * lf_ui_addon_host_sync:
 * @self: an #LfUiAddonHost
 *
 * Applies the replacements now (parks frames that appeared or were
 * moved back, mirrors shown states).  The driver frame does this every
 * UI update and on the WINDOW_OPENED and WINDOW_CLOSED UI events.
 */
void
lf_ui_addon_host_sync(LfUiAddonHost *self);

/* --- bindings --- */

/**
 * lf_ui_addon_host_set_binding:
 * @self: an #LfUiAddonHost
 * @binding: an input action name ("inventory") or a key
 *   (%LF_UI_ADDON_KEY_PREFIX + key name, "key:F5")
 * @owner: the owner whose context holds @function
 * @function: (nullable): global script function called as
 *   function(binding); %NULL removes the binding
 * @error: return location for a #GError
 *
 * A bound input action is consumed on press (the game's own action does
 * not run); releases are passed on.  Binding a name bound by another
 * owner takes it over.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_addon_host_set_binding(
	LfUiAddonHost  *self,
	const gchar    *binding,
	const gchar    *owner,
	const gchar    *function,
	GError        **error
);

/**
 * lf_ui_addon_host_get_binding:
 * @self: an #LfUiAddonHost
 * @binding: a binding name
 * @out_owner: (out) (optional) (transfer none) (nullable): its owner
 *
 * Returns: (transfer none) (nullable): the bound function
 */
const gchar *
lf_ui_addon_host_get_binding(
	LfUiAddonHost  *self,
	const gchar    *binding,
	const gchar   **out_owner
);

/**
 * lf_ui_addon_host_handle_key:
 * @self: an #LfUiAddonHost
 * @key: a key name (as #LfUiManager key routing names keys)
 * @pressed: press or release
 *
 * Runs the "key:@key" binding on press.  The game calls this before its
 * own key handling.
 *
 * Returns: %TRUE when a binding took the key
 */
gboolean
lf_ui_addon_host_handle_key(
	LfUiAddonHost *self,
	const gchar   *key,
	gboolean       pressed
);

G_END_DECLS

#endif /* LF_UI_ADDON_HOST_H */
