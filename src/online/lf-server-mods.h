/*
 * lf-server-mods.h - server-side mods: the mod host inside the realm
 * server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.5.  An #LfServerMods runs the mods of a realm server
 * (`mods-dir`, only those `mods-allow` names) through librefall's own
 * #LfModHost on a hook bus of the server's: any LrgScripting runtime
 * (Lua, Python, PyGObject, Gjs, crispy C, native).  Server mods add
 *
 *   - rules: their handlers of the formula hooks (formula-gold, ...)
 *     decide those formulas for every client online (the client asks
 *     the server, lf_online_client_evaluate_rule());
 *   - events: the server hook points (server-player-joined / -left,
 *     server-room-opened / -closed, server-chat, server-command) and a
 *     tick function run under a per-mod time budget;
 *   - commands: player slash commands and server console commands;
 *   - content requirements: the client mods a player must have, sent
 *     in the server's mod manifest before the welcome;
 *   - state: text kept per mod in the server store, versioned, with the
 *     mod's own conversion steps.
 *
 * A mod error never takes the server down: a failing tick, a tick over
 * its budget for `mod-budget-strikes` ticks in a row, or repeated
 * failing commands suspend (unload) the mod and log why.  Server mods
 * run with the server's privileges; see docs/online/server-mods.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_MODS_H
#define LF_SERVER_MODS_H

#include <glib-object.h>

#include "lf-types.h"
#include "hooks/lf-hook-bus.h"
#include "mod/lf-mod-host.h"
#include "online/lf-server.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_MODS_COMMAND_FAILURES:
 *
 * Failing calls of one mod's commands in a row after which the mod is
 * suspended.
 */
#define LF_SERVER_MODS_COMMAND_FAILURES (5)

/**
 * LfServerModState:
 * @LF_SERVER_MOD_STATE_LOADED: running (nick "loaded")
 * @LF_SERVER_MOD_STATE_SUSPENDED: unloaded after an error or over its
 *   budget; the reason says which (nick "suspended")
 * @LF_SERVER_MOD_STATE_FAILED: did not load (nick "failed")
 *
 * What became of an allowed server mod.
 */
typedef enum {
	LF_SERVER_MOD_STATE_LOADED,
	LF_SERVER_MOD_STATE_SUSPENDED,
	LF_SERVER_MOD_STATE_FAILED
} LfServerModState;

GType lf_server_mod_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SERVER_MOD_STATE (lf_server_mod_state_get_type())

#define LF_TYPE_SERVER_MODS (lf_server_mods_get_type())
G_DECLARE_FINAL_TYPE(LfServerMods, lf_server_mods, LF, SERVER_MODS, GObject)

/**
 * LfServerCommandFunc:
 * @mods: the server's mods
 * @account: (nullable): the player's account, %NULL on the console
 * @argument: what followed the command's name ("" for nothing)
 * @output: (out) (transfer full) (nullable): the answer shown to the
 *   player or printed on the console
 * @user_data: (closure): the data given at registration
 * @error: return location for a #GError
 *
 * A server command.
 *
 * Returns: %FALSE with @error set when it failed
 */
typedef gboolean (*LfServerCommandFunc)(LfServerMods  *mods,
                                        const gchar   *account,
                                        const gchar   *argument,
                                        gchar        **output,
                                        gpointer       user_data,
                                        GError       **error);

/**
 * LfServerStateStepFunc:
 * @text: the mod's state at version @from
 * @from: the version @text has
 * @user_data: (closure): the data given at registration
 * @error: return location for a #GError
 *
 * Converts a server mod's state from version @from to @from + 1 (the
 * server-side mirror of lf.save.register_step()).
 *
 * Returns: (transfer full) (nullable): the converted text, %NULL with
 *   @error set
 */
typedef gchar *(*LfServerStateStepFunc)(const gchar  *text,
                                        guint         from,
                                        gpointer      user_data,
                                        GError      **error);

/**
 * lf_server_mods_new:
 * @server: the realm server (a weak reference: the server owns its mods)
 *
 * Creates the server's mod host: a hook bus of its own, an #LfModHost on
 * the server side (lf_mod_host_set_server_side(): `mods-dir` searched,
 * only `mods-allow` loads).  Nothing loads yet.
 *
 * Returns: (transfer full): the mods
 */
LfServerMods *
lf_server_mods_new(LfServer *server);

/**
 * lf_server_mods_load:
 * @self: an #LfServerMods
 * @error: return location for a #GError
 *
 * Discovers `mods-dir` and loads the allowed mods.  A mod that fails is
 * logged and listed as failed; the others run.
 *
 * Returns: %TRUE when every allowed mod loaded; %FALSE with @error
 *   naming the failures (the server still runs)
 */
gboolean
lf_server_mods_load(
	LfServerMods  *self,
	GError       **error
);

/**
 * lf_server_mods_unload_all:
 * @self: an #LfServerMods
 *
 * Saves every mod's state and unloads every mod (the server stops).
 */
void
lf_server_mods_unload_all(LfServerMods *self);

/**
 * lf_server_mods_get_hooks:
 * @self: an #LfServerMods
 *
 * Returns: (transfer none): the server's hook bus (the server hook
 *   points and the formula rules)
 */
LfHookBus *
lf_server_mods_get_hooks(LfServerMods *self);

/**
 * lf_server_mods_get_host:
 * @self: an #LfServerMods
 *
 * Returns: (transfer none): the mod host
 */
LfModHost *
lf_server_mods_get_host(LfServerMods *self);

/**
 * lf_server_mods_find_data_files:
 * @self: an #LfServerMods
 * @relative: a '/'-separated path inside a mod's data folder
 *
 * M19 integration: every loaded server mod's data folder that holds
 * @relative, the first mod loaded first (lf_vfs_find_override_all()):
 * the realm's mods overlay its big content catalogue this way.
 *
 * Returns: (transfer container) (element-type filename): the full paths,
 *   empty when no mod has the file
 */
GPtrArray *
lf_server_mods_find_data_files(
	LfServerMods *self,
	const gchar  *relative
);

/**
 * lf_server_mods_get_server:
 * @self: an #LfServerMods
 *
 * Returns: (transfer none) (nullable): the server, %NULL once it is gone
 */
LfServer *
lf_server_mods_get_server(LfServerMods *self);

/**
 * lf_server_mods_list:
 * @self: an #LfServerMods
 *
 * Returns: (transfer full): the allowed mods that were discovered, in
 *   load order (loaded, suspended or failed)
 */
gchar **
lf_server_mods_list(LfServerMods *self);

/**
 * lf_server_mods_get_state:
 * @self: an #LfServerMods
 * @mod_id: a mod id
 * @reason: (out) (optional) (transfer none) (nullable): why it is
 *   suspended or failed
 *
 * Returns: the mod's state; %LF_SERVER_MOD_STATE_FAILED for an unknown id
 */
LfServerModState
lf_server_mods_get_state(
	LfServerMods  *self,
	const gchar   *mod_id,
	const gchar  **reason
);

/**
 * lf_server_mods_suspend:
 * @self: an #LfServerMods
 * @mod_id: a loaded mod
 * @reason: why (logged, and the mod's state reason)
 *
 * Saves the mod's state, removes its commands, tick and handlers and
 * unloads it; the server goes on.  Emits #LfServerMods::mod-suspended.
 * Safe from inside the mod's own code: the unload happens after the
 * current tick or command.
 *
 * Returns: %TRUE when the mod was loaded
 */
gboolean
lf_server_mods_suspend(
	LfServerMods *self,
	const gchar  *mod_id,
	const gchar  *reason
);

/**
 * lf_server_mods_build_manifest:
 * @self: an #LfServerMods
 *
 * The mods message's payload: the loaded mods (id, version,
 * description, required client mods), the rules the server decides
 * (every formula hook point but formula-move-speed with a handler on
 * the server's bus) and the player commands (name, help).
 *
 * Returns: (transfer full): the "(a(sssas)asa(ss))" variant
 */
GVariant *
lf_server_mods_build_manifest(LfServerMods *self);

/**
 * lf_server_mods_list_rules:
 * @self: an #LfServerMods
 *
 * Returns: (transfer full): the formula hook nicks the server decides
 */
gchar **
lf_server_mods_list_rules(LfServerMods *self);

/**
 * lf_server_mods_evaluate_rule:
 * @self: an #LfServerMods
 * @hook: a rule's hook nick (lf_online_rule_is_valid())
 * @fields: the formula's scalar fields (a{sv}: x, d, b, s), "value"
 *   among them
 * @value: (out) (transfer full): the value after the server's handlers
 *   (the type of the given "value")
 * @error: return location for a #GError
 *
 * Runs the server's handlers of @hook on an event with @fields.
 *
 * Returns: %FALSE with %LF_ERROR_NOT_FOUND when the server does not
 *   decide @hook, %LF_ERROR_INVALID_DATA without a numeric "value"
 */
gboolean
lf_server_mods_evaluate_rule(
	LfServerMods  *self,
	const gchar   *hook,
	GVariant      *fields,
	GVariant     **value,
	GError       **error
);

/**
 * lf_server_mods_register_command:
 * @self: an #LfServerMods
 * @owner: the mod id that registers it
 * @name: the command (lf_online_command_name_is_valid())
 * @help: (nullable): one line for the help
 * @console: %TRUE for a server console command, %FALSE for a player
 *   slash command
 * @func: (scope notified) (closure user_data) (destroy destroy): the command
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for a bad name,
 *   %LF_ERROR_NOT_ALLOWED for a built-in or taken one
 */
gboolean
lf_server_mods_register_command(
	LfServerMods         *self,
	const gchar          *owner,
	const gchar          *name,
	const gchar          *help,
	gboolean              console,
	LfServerCommandFunc   func,
	gpointer              user_data,
	GDestroyNotify        destroy,
	GError              **error
);

/**
 * lf_server_mods_run_command:
 * @self: an #LfServerMods
 * @account: (nullable): the player, %NULL for the server console
 * @line: the line without its slash ("roll 2d6")
 * @output: (out) (transfer full) (optional): the answer
 * @error: return location for a #GError
 *
 * Runs a registered command of the line's first word (player commands
 * for a player, console commands and the built-in `mods` and `help` on
 * the console), else offers the line to server-command handlers.
 *
 * Returns: %FALSE with %LF_ERROR_NOT_FOUND for an unknown command, or
 *   the command's error
 */
gboolean
lf_server_mods_run_command(
	LfServerMods  *self,
	const gchar   *account,
	const gchar   *line,
	gchar        **output,
	GError       **error
);

/**
 * lf_server_mods_filter_chat:
 * @self: an #LfServerMods
 * @account: the speaker's account
 * @channel: the channel ("say", "world", ...)
 * @text: the line
 * @reason: (out) (optional) (transfer full) (nullable): why it was
 *   blocked
 *
 * Runs server-chat: handlers may rewrite "text" or set "blocked".  The
 * presence unit's chat path calls this for every line before it is
 * sent on.
 *
 * Returns: (transfer full) (nullable): the line to send, %NULL when a
 *   handler blocked it
 */
gchar *
lf_server_mods_filter_chat(
	LfServerMods  *self,
	const gchar   *account,
	const gchar   *channel,
	const gchar   *text,
	gchar        **reason
);

/**
 * lf_server_mods_set_tick:
 * @self: an #LfServerMods
 * @owner: a loaded mod
 * @function: a function of the mod's script, called once per server tick
 *   (the tick number, the step in seconds)
 * @error: return location for a #GError
 *
 * The mod's tick runs as a task of the mod's own LrgScriptScheduler
 * whose frame budget is `mod-tick-budget`: a Lua tick is cut short when
 * it runs out and continues at the next tick (a strike); other
 * runtimes fail when one call runs past the watchdog.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_server_mods_set_tick(
	LfServerMods  *self,
	const gchar   *owner,
	const gchar   *function,
	GError       **error
);

/**
 * lf_server_mods_tick:
 * @self: an #LfServerMods
 * @number: the server tick
 * @step: seconds per tick
 *
 * Runs every mod's tick under its budget and suspends the mods that
 * failed or overran (the server's fixed tick calls it).
 */
void
lf_server_mods_tick(
	LfServerMods *self,
	guint64       number,
	gdouble       step
);

/**
 * lf_server_mods_get_strikes:
 * @self: an #LfServerMods
 * @mod_id: a mod id
 *
 * Returns: the ticks in a row the mod ran over its budget
 */
guint
lf_server_mods_get_strikes(
	LfServerMods *self,
	const gchar  *mod_id
);

/**
 * lf_server_mods_state_declare:
 * @self: an #LfServerMods
 * @owner: a mod id
 * @version: the version of the mod's state layout (at least 1)
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED once the state was read
 */
gboolean
lf_server_mods_state_declare(
	LfServerMods  *self,
	const gchar   *owner,
	guint          version,
	GError       **error
);

/**
 * lf_server_mods_state_add_step:
 * @self: an #LfServerMods
 * @owner: a mod id
 * @from: the version the step converts from (to @from + 1)
 * @func: (scope notified) (closure user_data) (destroy destroy): the step
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED for a step that exists
 */
gboolean
lf_server_mods_state_add_step(
	LfServerMods           *self,
	const gchar            *owner,
	guint                   from,
	LfServerStateStepFunc   func,
	gpointer                user_data,
	GDestroyNotify          destroy,
	GError                **error
);

/**
 * lf_server_mods_state_get:
 * @self: an #LfServerMods
 * @owner: a mod id
 * @error: return location for a #GError
 *
 * The mod's stored state, converted step by step to its declared
 * version on the first read (the converted record is written back at
 * once, the old one kept under "librefall/mod/<id>.state-v<N>").
 *
 * Returns: (transfer full) (nullable): the text, %NULL with
 *   %LF_ERROR_NOT_FOUND when nothing is stored, %LF_ERROR_INCOMPATIBLE
 *   for a newer stored version or a missing step (nothing is changed)
 */
gchar *
lf_server_mods_state_get(
	LfServerMods  *self,
	const gchar   *owner,
	GError       **error
);

/**
 * lf_server_mods_state_set:
 * @self: an #LfServerMods
 * @owner: a mod id
 * @text: the new state
 * @error: return location for a #GError
 *
 * Keeps @text as the mod's state at its declared version; it is written
 * at the next save (every minute, at a suspension, at the stop).
 *
 * Returns: %FALSE with %LF_ERROR_INCOMPATIBLE when the stored state is
 *   newer than the mod (it is never overwritten)
 */
gboolean
lf_server_mods_state_set(
	LfServerMods  *self,
	const gchar   *owner,
	const gchar   *text,
	GError       **error
);

/**
 * lf_server_mods_save:
 * @self: an #LfServerMods
 * @error: return location for a #GError
 *
 * Writes every changed mod state.
 *
 * Returns: %TRUE when everything was written
 */
gboolean
lf_server_mods_save(
	LfServerMods  *self,
	GError       **error
);

/* --- the server's side (lf-server.c) --- */

/**
 * lf_server_get_mods:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the server's mods (none load without
 *   `mods-dir` and `mods-allow`)
 */
LfServerMods *
lf_server_get_mods(LfServer *self);

/**
 * lf_server_get_tick:
 * @self: an #LfServer
 *
 * Returns: the number of the realm's last fixed tick (20 a second)
 */
guint64
lf_server_get_tick(LfServer *self);

/**
 * LfServerMods::mod-suspended:
 * @mods: the #LfServerMods
 * @mod_id: the mod
 * @reason: why
 *
 * Emitted after a mod was suspended.
 */

/**
 * lf_server_mods_get_hook_overruns:
 * @self: an #LfServerMods
 *
 * The gaps unit: how many times a mod's hook handler ran longer than
 * mod-tick-budget (each a strike; mod-budget-strikes in a row suspend
 * the mod).
 *
 * Returns: the overruns since the server started
 */
guint64
lf_server_mods_get_hook_overruns(LfServerMods *self);

G_END_DECLS

#endif /* LF_SERVER_MODS_H */
