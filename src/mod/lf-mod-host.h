/*
 * lf-mod-host.h - discovers, loads and unloads librefall mods
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MOD_HOST_H
#define LF_MOD_HOST_H

#include <glib-object.h>
#include "lf-types.h"
#include "hooks/lf-hook-bus.h"
#include "config/lf-config.h"
#include "vfs/lf-vfs.h"
#include "game/lf-game.h"
#include "mod/lf-mod-settings.h"

G_BEGIN_DECLS

#define LF_TYPE_MOD_HOST (lf_mod_host_get_type())

G_DECLARE_FINAL_TYPE(LfModHost, lf_mod_host, LF, MOD_HOST, GObject)

/**
 * LfModHost:
 *
 * Runs librefall mods on top of libregnum's `LrgModManager`: `mod.yaml`
 * manifests, dependency ordering and the scripting backends all come from
 * libregnum; the host adds what makes them librefall mods.
 *
 * - Search paths: `$XDG_DATA_HOME/librefall/mods`, then
 *   `mods.search-paths`, then paths added with
 *   lf_mod_host_add_search_path().  The first mod with a given id wins.
 * - `mods.enabled` = false loads nothing; ids in `mods.disabled` are never
 *   loaded.
 * - Each mod's data directory (the manifest's `data_path`, or `data/`) is
 *   mounted into the #LfVfs as an overlay owned by the mod id, in load
 *   order, so later mods win.
 * - While a mod's entry point runs, the hook bus's default owner is the
 *   mod id, so even handlers connected through the C API are owned by it.
 * - Script mods get the `lf.*` API (#LfScriptApi) before their entry
 *   point runs; crispy C mods also get librefall's include flags.
 * - Unloading a mod removes its hook handlers and overlays.
 * - A failing mod is reported (lf_mod_host_get_failures(), a message on
 *   the log) and never stops the others.
 *
 * After every lf_mod_host_load_all() %LF_HOOK_MODS_LOADED is emitted with
 * the field "count" (the number of loaded mods).
 */

/**
 * lf_mod_host_new:
 * @config: the configuration (mods.* options, and the `lf.config_*` target)
 * @hooks: the hook bus mods connect to
 * @vfs: (nullable): the VFS that receives mod overlays, or %NULL to skip
 *   overlays (e.g. when only listing mods)
 *
 * Returns: (transfer full): a new mod host with no mods discovered
 */
LfModHost *
lf_mod_host_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfVfs     *vfs
);

/**
 * lf_mod_host_add_search_path:
 * @self: an #LfModHost
 * @path: a directory whose sub-directories are mods
 *
 * Adds a directory searched after the configured ones.  Takes effect at
 * the next lf_mod_host_discover().
 */
void
lf_mod_host_add_search_path(
	LfModHost   *self,
	const gchar *path
);

/**
 * lf_mod_host_get_search_paths:
 * @self: an #LfModHost
 *
 * Returns: (transfer full) (array zero-terminated=1): the directories
 *   searched, in order.  Free with g_strfreev().
 */
gchar **
lf_mod_host_get_search_paths(LfModHost *self);

/**
 * lf_mod_host_discover:
 * @self: an #LfModHost
 * @error: return location for a #GError
 *
 * Unloads every loaded mod, then scans the search paths and computes the
 * load order.  Invalid manifests yield mods in the "failed" state (id =
 * folder name) rather than errors.
 *
 * Returns: the number of mods discovered
 */
guint
lf_mod_host_discover(
	LfModHost  *self,
	GError    **error
);

/**
 * lf_mod_host_load_all:
 * @self: an #LfModHost
 * @error: return location for a #GError
 *
 * Loads every discovered, enabled mod in dependency order, then emits
 * %LF_HOOK_MODS_LOADED.  Mods that fail are recorded and skipped; mods
 * that require them fail too, everything else loads.  Does nothing but
 * emit the hook (count 0) when `mods.enabled` is false.
 *
 * Returns: %TRUE when no mod failed; otherwise %FALSE with @error
 *   summarizing every failure
 */
gboolean
lf_mod_host_load_all(
	LfModHost  *self,
	GError    **error
);

/**
 * lf_mod_host_unload_mod:
 * @self: an #LfModHost
 * @mod_id: a mod id
 *
 * Unloads one mod (its optional `lrg_mod_shutdown` runs first) and
 * removes its hook handlers and VFS overlays.  Never call this from a
 * handler of the mod being unloaded.
 *
 * Returns: %TRUE when the mod was loaded
 */
gboolean
lf_mod_host_unload_mod(
	LfModHost   *self,
	const gchar *mod_id
);

/**
 * lf_mod_host_unload_all:
 * @self: an #LfModHost
 *
 * Unloads every mod in reverse load order.
 */
void
lf_mod_host_unload_all(LfModHost *self);

/**
 * lf_mod_host_list_mods:
 * @self: an #LfModHost
 *
 * Returns: (transfer full) (array zero-terminated=1): the ids of every
 *   discovered mod in load order.  Free with g_strfreev().
 */
gchar **
lf_mod_host_list_mods(LfModHost *self);

/**
 * lf_mod_host_get_loaded_count:
 * @self: an #LfModHost
 *
 * Returns: the number of loaded mods
 */
guint
lf_mod_host_get_loaded_count(LfModHost *self);

/**
 * lf_mod_host_is_loaded:
 * @self: an #LfModHost
 * @mod_id: a mod id
 *
 * Returns: %TRUE when @mod_id is loaded
 */
gboolean
lf_mod_host_is_loaded(
	LfModHost   *self,
	const gchar *mod_id
);

/**
 * lf_mod_host_get_mod_info:
 * @self: an #LfModHost
 * @mod_id: a mod id
 * @out_version: (out) (optional) (transfer none) (nullable): the manifest
 *   version
 * @out_type: (out) (optional) (transfer none): "data", "script",
 *   "native" or "game"
 * @out_state: (out) (optional) (transfer none): "discovered", "loaded",
 *   "failed", "disabled" or "unloaded"
 * @out_error: (out) (optional) (transfer none) (nullable): why the mod
 *   failed, if it did
 *
 * Describes one discovered mod, as `--list-mods` prints it.  The strings
 * stay valid until the next discovery.
 *
 * Returns: %TRUE when @mod_id was discovered
 */
gboolean
lf_mod_host_get_mod_info(
	LfModHost    *self,
	const gchar  *mod_id,
	const gchar **out_version,
	const gchar **out_type,
	const gchar **out_state,
	const gchar **out_error
);

/**
 * lf_mod_host_get_scripting:
 * @self: an #LfModHost
 * @mod_id: a mod id
 *
 * Returns: (transfer none) (nullable) (type GObject.Object): the
 *   `LrgScripting` context of a loaded script mod
 */
gpointer
lf_mod_host_get_scripting(
	LfModHost   *self,
	const gchar *mod_id
);

/**
 * lf_mod_host_get_failures:
 * @self: an #LfModHost
 *
 * The mods that failed in the last lf_mod_host_load_all(), one error each
 * in the %LF_ERROR domain; the message starts with the mod id.
 *
 * Returns: (transfer none) (element-type GLib.Error): the failures
 */
GPtrArray *
lf_mod_host_get_failures(LfModHost *self);

/**
 * lf_mod_host_set_session:
 * @self: an #LfModHost
 * @session: (nullable): the running session, or %NULL to forget it
 *
 * M2 (U2.8): the session `lf.player`, `lf.world` and `lf.test` act on.
 * Script APIs learn the session by themselves from
 * %LF_HOOK_WORLD_READY ("session") when they exist before it fires; a
 * script loaded during or after that emission (`librefall --script
 * FILE` loads at world-ready) cannot see it any more, so whoever loads
 * it hands the session over here first.  Scripts and script mods loaded
 * later start with @session; already loaded scripts switch to it.  The
 * host keeps a weak pointer.
 */
void
lf_mod_host_set_session(
	LfModHost *self,
	LfSession *session
);

/**
 * lf_mod_host_set_game:
 * @self: an #LfModHost
 * @game: (nullable): the running game (its window), or %NULL to forget it
 *
 * The windowed counterpart of lf_mod_host_set_session(): `lf.ui` and
 * `lf.test.screenshot()` act on the game's window, which script APIs
 * learn from %LF_HOOK_WORLD_READY ("game").  A script loaded during that
 * emission (`librefall --script FILE` without `--no-window`) cannot see
 * it, so whoever loads it hands the game over here first.  Scripts
 * loaded later start with @game; already loaded scripts switch to it.
 * The host keeps a weak pointer.
 */
void
lf_mod_host_set_game(
	LfModHost *self,
	LfGame    *game
);

/**
 * lf_mod_host_load_script_file:
 * @self: an #LfModHost
 * @path: a script file: `.lua`, `.py` (Python), `.js` (Gjs) or `.c`
 *   (crispy C), chosen by extension
 * @error: return location for a #GError
 *
 * M2 (U2.8): loads one script outside the mod directories, as
 * `librefall --script FILE` does after world-ready: a scripting context
 * of the backend the extension names, the full `lf.*` API (including
 * `lf.player`, `lf.world` and `lf.test`) with owner tag
 * `script:<basename>`, then the file's top level runs (and its
 * `lrg_mod_init` function when it defines one, which is how crispy C
 * files run code at load).  The script's search path is the file's
 * directory.  lf_mod_host_get_scripting() and lf_mod_host_unload_mod()
 * accept the owner tag; disposing the host unloads the script and
 * removes its handlers like a mod's.  Loading the same basename twice
 * fails until the first one is unloaded.
 *
 * Returns: the owner tag (transfer full) on success, %NULL with
 *   %LF_ERROR_NOT_FOUND (missing file), %LF_ERROR_UNSUPPORTED (unknown
 *   extension or backend not built) or the backend's error
 */
gchar *
lf_mod_host_load_script_file(
	LfModHost    *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_mod_host_add_bundled_search_paths:
 * @self: an #LfModHost
 *
 * Adds the directories of the mods shipped with librefall (U8.7, the
 * built-in mods of data/mods: `$(datadir)/librefall/mods`, and a
 * development build's source tree), searched after every other path.
 * Their mods are built in: discovered but disabled unless
 * `mods.builtin-enabled` lists them.  The executable calls it; tests add
 * their own with lf_mod_host_add_bundled_search_path().
 */
void
lf_mod_host_add_bundled_search_paths(LfModHost *self);

/**
 * lf_mod_host_add_bundled_search_path:
 * @self: an #LfModHost
 * @path: a directory of built-in mods
 *
 * Adds one directory of built-in mods (see
 * lf_mod_host_add_bundled_search_paths()); duplicates are ignored.
 */
void
lf_mod_host_add_bundled_search_path(
	LfModHost   *self,
	const gchar *path
);

/**
 * lf_mod_host_get_settings:
 * @self: an #LfModHost
 *
 * The settings of every discovered mod (their schemas from mod.yaml,
 * checked by lf_mod_host_discover()) and the player's values, kept in
 * lf_mod_settings_get_default_path().
 *
 * Returns: (transfer none): the store
 */
LfModSettings *
lf_mod_host_get_settings(LfModHost *self);

/**
 * lf_mod_host_is_builtin:
 * @self: an #LfModHost
 * @mod_id: a mod id
 *
 * Returns: %TRUE when the last discovery found @mod_id under a bundled path
 */
gboolean
lf_mod_host_is_builtin(
	LfModHost   *self,
	const gchar *mod_id
);

/**
 * lf_mod_host_list_builtin:
 * @self: an #LfModHost
 *
 * Returns: (transfer full): the built-in mods, in load order
 */
gchar **
lf_mod_host_list_builtin(LfModHost *self);

/**
 * lf_mod_host_is_enabled:
 * @self: an #LfModHost
 * @mod_id: a mod id
 *
 * Returns: %TRUE when @mod_id was discovered and is enabled (it loads,
 *   or loaded, with lf_mod_host_load_all())
 */
gboolean
lf_mod_host_is_enabled(
	LfModHost   *self,
	const gchar *mod_id
);

/**
 * lf_mod_host_set_builtin_enabled:
 * @self: an #LfModHost
 * @mod_id: a built-in mod
 * @enabled: switch it on or off
 * @error: return location for a #GError
 *
 * The Mods page's switch for a built-in mod: updates
 * `mods.builtin-enabled` and enables (loading it now when
 * lf_mod_host_load_all() already ran) or disables (unloading) the mod.
 *
 * Returns: %FALSE with %LF_ERROR_NOT_FOUND for a mod that is not built
 *   in, or %LF_ERROR_FAILED when it did not load
 */
gboolean
lf_mod_host_set_builtin_enabled(
	LfModHost    *self,
	const gchar  *mod_id,
	gboolean      enabled,
	GError      **error
);

/* --- M16 (U16.5): the realm server's mod host --- */

/**
 * lf_mod_host_set_server_side:
 * @self: an #LfModHost
 * @allowed: (nullable) (array zero-terminated=1): the mod ids that may
 *   load (the server's `mods-allow`); %NULL or empty for none
 *
 * Makes @self a realm server's host (`librefall-server`, docs/online/
 * server-mods.org): the user's own mod directory is not searched, and
 * discovery disables every mod @allowed does not name.  Call before
 * lf_mod_host_discover().  A game's host (the default) disables the
 * server mods instead (a `server:` mapping in mod.yaml): they never run
 * in the game and are not built-in mods a player can switch on.
 */
void
lf_mod_host_set_server_side(
	LfModHost          *self,
	const gchar *const *allowed
);

/**
 * lf_mod_host_is_server_side:
 * @self: an #LfModHost
 *
 * Returns: %TRUE for a realm server's host
 */
gboolean
lf_mod_host_is_server_side(LfModHost *self);

/**
 * lf_mod_host_is_server_mod:
 * @self: an #LfModHost
 * @mod_id: a mod id
 *
 * Returns: %TRUE when @mod_id was discovered and its manifest has a
 *   `server:` mapping
 */
gboolean
lf_mod_host_is_server_mod(
	LfModHost   *self,
	const gchar *mod_id
);

/**
 * lf_mod_host_get_mod_description:
 * @self: an #LfModHost
 * @mod_id: a mod id
 *
 * Returns: (transfer none) (nullable): the manifest's description
 */
const gchar *
lf_mod_host_get_mod_description(
	LfModHost   *self,
	const gchar *mod_id
);

/**
 * lf_mod_host_get_mod_extra:
 * @self: an #LfModHost
 * @mod_id: a mod id
 *
 * Every top-level key of the mod's manifest (libregnum's
 * lrg_mod_manifest_get_extra(): mappings a{sv}, sequences av, scalars s).
 *
 * Returns: (transfer none) (nullable): the a{sv} fields
 */
GVariant *
lf_mod_host_get_mod_extra(
	LfModHost   *self,
	const gchar *mod_id
);

G_END_DECLS

#endif /* LF_MOD_HOST_H */
