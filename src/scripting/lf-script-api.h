/*
 * lf-script-api.h - the lf.* host functions published to script mods
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SCRIPT_API_H
#define LF_SCRIPT_API_H

#include <glib-object.h>
#include "lf-types.h"
#include "hooks/lf-hook-bus.h"
#include "config/lf-config.h"

G_BEGIN_DECLS

#define LF_TYPE_SCRIPT_API (lf_script_api_get_type())

G_DECLARE_FINAL_TYPE(LfScriptApi, lf_script_api, LF, SCRIPT_API, GObject)

/**
 * LfScriptApi:
 *
 * Publishes librefall's script API into one libregnum `LrgScripting`
 * context: the flat host functions `lf_on`, `lf_off`, `lf_log`,
 * `lf_config_get`, `lf_config_set`, `lf_version`, `lf_mod_id`,
 * `lf_event_*`, `lf_location_info`, `lf_hooks`, `lf_config` and, once
 * world-ready has fired, `lf_teleport`, `lf_spawn_flat` and
 * `lf_set_camera_mode`.  M2 adds the areas `lf_player_*`, `lf_world_*`
 * and `lf_test_*`, which act on the #LfSession learnt from world-ready
 * (or handed over by lf_mod_host_set_session()); see
 * docs/mods/scripting-api.org.
 *
 * Lua, Python, PyGObject and Gjs contexts additionally get an `lf`
 * namespace (`lf.on(...)`, `lf.log(...)`, nested `lf.player.x()`); crispy C and native modules
 * call the flat names through lrg_scripting_native_call_host().
 * PyGObject and Gjs contexts also get the `Librefall-1` typelib and the
 * globals `hooks` (#LfHookBus) and `config` (#LfConfig).
 *
 * Every handler connected through `lf.on()` is owned by the API's owner
 * tag (the mod id), so lf_hook_bus_disconnect_owner() removes them all.
 *
 * How a hook event reaches a script function depends on what the
 * backend can convert; see docs/mods/scripting-api.org:
 *
 * - Lua, Python, PyGObject: a scriptable event object with `get`, `set`,
 *   `has`, `fields`, `hook`, `vote`, `subject` and `set_subject` methods.
 * - crispy C and native modules: the #LfHookEvent itself.
 * - Gjs and any other scalar-only backend: the hook name; the event is
 *   read through `lf.event_get()` and friends, or
 *   lf_script_api_get_current_event() via the typelib.
 *
 * The context owns the API once installed: the API lives exactly as long
 * as the context and holds only a weak pointer back to it.
 */

/**
 * lf_script_api_new:
 * @hooks: the bus `lf.on()` connects to
 * @config: the configuration `lf.config_get()` / `lf.config_set()` use
 * @owner: the owner tag for every handler, normally the mod id
 *
 * Returns: (transfer full): a new, not yet installed #LfScriptApi
 */
LfScriptApi *
lf_script_api_new(
	LfHookBus   *hooks,
	LfConfig    *config,
	const gchar *owner
);

/**
 * lf_script_api_install:
 * @self: an #LfScriptApi
 * @scripting: (type GObject.Object): an `LrgScripting` context
 * @error: return location for a #GError
 *
 * Registers the host functions, builds the `lf` namespace where the
 * backend has one and, for GI backends, loads the `Librefall-1` typelib
 * and exposes `hooks` and `config`.  An API can be installed once.
 *
 * A missing `Librefall-1` typelib is logged, not fatal: the `lf.*`
 * functions work without it.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_script_api_install(
	LfScriptApi  *self,
	gpointer      scripting,
	GError      **error
);

/**
 * lf_script_api_get_owner:
 * @self: an #LfScriptApi
 *
 * Returns: (transfer none): the owner tag of the API's handlers
 */
const gchar *
lf_script_api_get_owner(LfScriptApi *self);

/**
 * lf_script_api_get_scripting:
 * @self: an #LfScriptApi
 *
 * Returns: (transfer none) (nullable) (type GObject.Object): the context
 *   the API is installed in, or %NULL before installation or once the
 *   context is gone
 */
gpointer
lf_script_api_get_scripting(LfScriptApi *self);

/**
 * lf_script_api_get_current_event:
 *
 * The event whose script handler is running right now.  Script bridges
 * that cannot pass objects (Gjs) reach the full event through this.
 *
 * Returns: (transfer none) (nullable): the event, or %NULL outside a
 *   script hook handler
 */
LfHookEvent *
lf_script_api_get_current_event(void);

/**
 * lf_script_api_list_function_names:
 *
 * Every function of the `lf` namespace as scripts spell it, read from
 * the area modules' tables: the flat names (`lf.config_get`,
 * `lf.player_position`) and, for the nested areas, the members of their
 * tables (`lf.player.position`); sorted, without repeats.  What the
 * developer console completes (M8 U8.6).
 *
 * Returns: (transfer full): the names
 */
gchar **
lf_script_api_list_function_names(void);

G_END_DECLS

#endif /* LF_SCRIPT_API_H */
