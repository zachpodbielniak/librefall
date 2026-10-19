/*
 * lf-script-api-server.c - lf.server: what a server-side mod reaches
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.5.  Mods loaded by a realm server (LfServerMods) find
 * their server through the hook bus their API connects to; in the game
 * (any other bus) every function but lf.server.is_server() raises
 * LF_ERROR_UNSUPPORTED.  The functions:
 *
 *   is_server() -> bool
 *   command(name, fn [, help]) -> true       a player slash command;
 *                                           fn(account, argument)
 *                                           returns the answer
 *   console(name, fn [, help]) -> true       a server console command;
 *                                           fn("", argument)
 *   tick(fn) -> true                         fn() every server tick,
 *                                           under the mod's budget
 *   ticks() -> number                        the server tick now
 *   realm() -> name
 *   players() -> "a,b,c"                     the logged-in accounts
 *   player_room(account) -> key or ""
 *   notify(account, text) -> reached         a notice to one player
 *   broadcast(text) -> reached               a notice to everyone
 *   kick(account [, reason]) -> bool
 *   publish(room, id, kind, name, x, y, z, yaw, flags) -> entity id
 *   remove(room, id) -> bool                 a room object of the mod's
 *   state_version(n) -> true                 the layout of the state
 *   state_step(from, fn) -> true             fn(text) converts from ->
 *                                           from + 1
 *   state_get() -> text or nil
 *   state_set(text) -> true
 *
 * See docs/online/server-mods.org and docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* the server's mods, when this API runs on a realm server's bus */
static LfServerMods *
server_mods(LfScriptApi *self)
{
	return (LfServerMods *)g_object_get_data(G_OBJECT(self->hooks), "lf-server-mods");
}

static LfServerMods *
require_mods(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfServerMods *mods;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	mods = server_mods(LF_SCRIPT_API(user_data));
	if (mods == NULL || lf_server_mods_get_server(mods) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: only server-side mods (librefall-server) have a server", name);
		return NULL;
	}
	return mods;
}

/* ------------------------------------------------------------------ */
/* Script callbacks                                                   */

/* a script function of a mod's context (weak: the context may close) */
typedef struct {
	GWeakRef  scripting;
	gchar    *function;
} ScriptFunction;

static ScriptFunction *
script_function_new(
	LrgScripting *scripting,
	const gchar  *function
){
	ScriptFunction *fn;

	fn = g_new0(ScriptFunction, 1);
	g_weak_ref_init(&fn->scripting, scripting);
	fn->function = g_strdup(function);
	return fn;
}

static void
script_function_free(gpointer data)
{
	ScriptFunction *fn;

	fn = (ScriptFunction *)data;
	g_weak_ref_clear(&fn->scripting);
	g_free(fn->function);
	g_free(fn);
}

/* calls fn(a, b) and returns its result as text (NULL for nil) */
static gboolean
call_text(
	ScriptFunction  *fn,
	guint            n_args,
	const gchar     *a,
	const gchar     *b,
	gchar          **out,
	GError         **error
){
	g_autoptr(LrgScripting) scripting = NULL;
	GValue args[2] = { G_VALUE_INIT, G_VALUE_INIT };
	GValue ret = G_VALUE_INIT;
	gboolean ok;
	guint i;

	*out = NULL;
	scripting = (LrgScripting *)g_weak_ref_get(&fn->scripting);
	if (scripting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: its mod is gone", fn->function);
		return FALSE;
	}
	g_value_init(&args[0], G_TYPE_STRING);
	g_value_set_string(&args[0], a);
	g_value_init(&args[1], G_TYPE_STRING);
	g_value_set_string(&args[1], b);
	ok = lrg_scripting_call_function(scripting, fn->function, &ret, n_args, args, error);
	for (i = 0; i < 2; i++)
		g_value_unset(&args[i]);
	if (ok && G_IS_VALUE(&ret)) {
		*out = lf_script_value_to_text(&ret);
		g_value_unset(&ret);
	}
	return ok;
}

/* LfServerCommandFunc of a script command */
static gboolean
run_script_command(
	LfServerMods  *mods,
	const gchar   *account,
	const gchar   *argument,
	gchar        **output,
	gpointer       user_data,
	GError       **error
){
	(void)mods;
	return call_text((ScriptFunction *)user_data, 2, account != NULL ? account : "", argument,
	                 output, error);
}

/* LfServerStateStepFunc of a script step */
static gchar *
run_script_step(
	const gchar  *text,
	guint         from,
	gpointer      user_data,
	GError      **error
){
	gchar *out;

	(void)from;
	if (!call_text((ScriptFunction *)user_data, 1, text, NULL, &out, error))
		return NULL;
	if (out == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s returned nothing",
		            ((ScriptFunction *)user_data)->function);
	return out;
}

/* the name of a function the calling context defines */
static const gchar *
require_function(
	LrgScripting  *scripting,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	const gchar *function;

	function = lf_script_require_string(name, args, index, error);
	if (function == NULL)
		return NULL;
	if (!lrg_scripting_has_function(scripting, function)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: there is no function '%s'", name,
		            function);
		return NULL;
	}
	return function;
}

/* ------------------------------------------------------------------ */
/* Host functions                                                     */

/* lf.server.is_server() -> whether the mod runs on a realm server */
static gboolean
host_is_server(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.server.is_server", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_boolean(return_value, server_mods(LF_SCRIPT_API(user_data)) != NULL);
	return TRUE;
}

static gboolean
register_command(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	gboolean       console,
	GError       **error
){
	const gchar *what;
	const gchar *name;
	const gchar *function;
	LfServerMods *mods;

	what = console ? "lf.server.console" : "lf.server.command";
	mods = require_mods(user_data, what, n_args, 2, 3, error);
	if (mods == NULL)
		return FALSE;
	name = lf_script_require_string(what, args, 0, error);
	function = name != NULL ? require_function(scripting, what, args, 1, error) : NULL;
	if (function == NULL)
		return FALSE;
	if (!lf_server_mods_register_command(mods, lf_script_api_get_owner(LF_SCRIPT_API(user_data)),
	                                     name, n_args > 2 ? lf_script_value_get_string(&args[2]) : NULL,
	                                     console, run_script_command,
	                                     script_function_new(scripting, function),
	                                     script_function_free, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.server.command(name, fn [, help]) -> true */
static gboolean
host_command(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	return register_command(scripting, n_args, args, return_value, user_data, FALSE, error);
}

/* lf.server.console(name, fn [, help]) -> true */
static gboolean
host_console(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	return register_command(scripting, n_args, args, return_value, user_data, TRUE, error);
}

/* lf.server.tick(fn) -> true */
static gboolean
host_tick(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *function;
	LfServerMods *mods;

	mods = require_mods(user_data, "lf.server.tick", n_args, 1, 1, error);
	if (mods == NULL)
		return FALSE;
	function = require_function(scripting, "lf.server.tick", args, 0, error);
	if (function == NULL ||
	    !lf_server_mods_set_tick(mods, lf_script_api_get_owner(LF_SCRIPT_API(user_data)), function,
	                             error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.server.ticks() -> the server's tick number */
static gboolean
host_ticks(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	LfServer *server;

	(void)scripting;
	(void)args;
	mods = require_mods(user_data, "lf.server.ticks", n_args, 0, 0, error);
	if (mods == NULL)
		return FALSE;
	server = lf_server_mods_get_server(mods);
	lf_script_return_int(return_value, (gint64)lf_server_get_tick(server));
	return TRUE;
}

/* lf.server.realm() -> the realm's name */
static gboolean
host_realm(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;

	(void)scripting;
	(void)args;
	mods = require_mods(user_data, "lf.server.realm", n_args, 0, 0, error);
	if (mods == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_server_get_realm_name(lf_server_mods_get_server(mods)));
	return TRUE;
}

/* lf.server.players() -> "a,b,c" */
static gboolean
host_players(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) players = NULL;
	g_autofree gchar *joined = NULL;
	LfServerMods *mods;

	(void)scripting;
	(void)args;
	mods = require_mods(user_data, "lf.server.players", n_args, 0, 0, error);
	if (mods == NULL)
		return FALSE;
	players = lf_server_list_players(lf_server_mods_get_server(mods));
	joined = g_strjoinv(",", players);
	lf_script_return_string(return_value, joined);
	return TRUE;
}

/* lf.server.player_room(account) -> the room key, "" when not in one */
static gboolean
host_player_room(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	const gchar *account;
	const gchar *room;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.player_room", n_args, 1, 1, error);
	if (mods == NULL)
		return FALSE;
	account = lf_script_require_string("lf.server.player_room", args, 0, error);
	if (account == NULL)
		return FALSE;
	room = lf_server_get_player_room(lf_server_mods_get_server(mods), account);
	lf_script_return_string(return_value, room != NULL ? room : "");
	return TRUE;
}

/* lf.server.notify(account, text) -> players reached */
static gboolean
host_notify(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	const gchar *account;
	const gchar *text;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.notify", n_args, 2, 2, error);
	if (mods == NULL)
		return FALSE;
	account = lf_script_require_string("lf.server.notify", args, 0, error);
	text = account != NULL ? lf_script_require_string("lf.server.notify", args, 1, error) : NULL;
	if (text == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_server_notify(lf_server_mods_get_server(mods),
	                                                            account, LF_ONLINE_NOTICE_INFO, text));
	return TRUE;
}

/* lf.server.broadcast(text) -> players reached */
static gboolean
host_broadcast(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	const gchar *text;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.broadcast", n_args, 1, 1, error);
	if (mods == NULL)
		return FALSE;
	text = lf_script_require_string("lf.server.broadcast", args, 0, error);
	if (text == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_server_notify(lf_server_mods_get_server(mods),
	                                                            NULL, LF_ONLINE_NOTICE_INFO, text));
	return TRUE;
}

/* lf.server.kick(account [, reason]) -> whether the player was online */
static gboolean
host_kick(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	const gchar *account;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.kick", n_args, 1, 2, error);
	if (mods == NULL)
		return FALSE;
	account = lf_script_require_string("lf.server.kick", args, 0, error);
	if (account == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_server_kick(lf_server_mods_get_server(mods), account,
	                                        n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL));
	return TRUE;
}

/* lf.server.publish(room, id, kind, name, x, y, z, yaw, flags) -> entity id */
/* the gaps unit: lf.server.place_station(room, station, x, y, z) -> true
 * (a crafting station standing in the room on the realm) */
static gboolean
host_place_station(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	LfServerCrafting *crafting;
	const gchar *room;
	const gchar *station;
	gdouble at[3];
	guint i;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.place_station", n_args, 5, 5, error);
	if (mods == NULL)
		return FALSE;
	room = lf_script_require_string("lf.server.place_station", args, 0, error);
	station = room != NULL ? lf_script_require_string("lf.server.place_station", args, 1, error) : NULL;
	if (station == NULL)
		return FALSE;
	for (i = 0; i < 3; i++) {
		if (!lf_script_require_number("lf.server.place_station", args, 2 + i, &at[i], error))
			return FALSE;
	}
	crafting = lf_server_get_crafting(lf_server_mods_get_server(mods));
	if (crafting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.server.place_station: the realm has no crafting");
		return FALSE;
	}
	if (!lf_server_crafting_place_station(crafting, room, station, at, error))
		return FALSE;
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, TRUE);
	return TRUE;
}

/* the gaps unit: lf.server.clear_stations(room) -> how many were there */
static gboolean
host_clear_stations(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	LfServerCrafting *crafting;
	const gchar *room;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.clear_stations", n_args, 1, 1, error);
	if (mods == NULL)
		return FALSE;
	room = lf_script_require_string("lf.server.clear_stations", args, 0, error);
	if (room == NULL)
		return FALSE;
	crafting = lf_server_get_crafting(lf_server_mods_get_server(mods));
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, crafting != NULL ? (gint64)lf_server_crafting_clear_stations(crafting, room) : 0);
	return TRUE;
}

static gboolean
host_publish(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	LfServerRoom *room;
	const gchar *key;
	const gchar *kind_nick;
	const gchar *name;
	gdouble numbers[6];
	gint kind;
	guint i;
	guint64 entity;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.publish", n_args, 9, 9, error);
	if (mods == NULL)
		return FALSE;
	key = lf_script_require_string("lf.server.publish", args, 0, error);
	if (key == NULL || !lf_script_require_number("lf.server.publish", args, 1, &numbers[0], error))
		return FALSE;
	kind_nick = lf_script_require_string("lf.server.publish", args, 2, error);
	name = kind_nick != NULL ? lf_script_require_string("lf.server.publish", args, 3, error) : NULL;
	if (name == NULL)
		return FALSE;
	for (i = 1; i < 6; i++) {
		if (!lf_script_require_number("lf.server.publish", args, 3 + i, &numbers[i], error))
			return FALSE;
	}
	if (!lf_enum_from_nick(LF_TYPE_ONLINE_ENTITY_KIND, kind_nick, &kind) ||
	    kind == LF_ONLINE_ENTITY_PLAYER) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.server.publish: kind is foe, door, loot, object, npc or prop");
		return FALSE;
	}
	if (numbers[0] < 1.0 || numbers[0] > (gdouble)G_MAXUINT32 || numbers[0] != floor(numbers[0]) ||
	    numbers[5] < 0.0 || numbers[5] > (gdouble)G_MAXUINT32) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.server.publish: the id is 1 .. 2^32 - 1 and the flags 0 .. 2^32 - 1");
		return FALSE;
	}
	room = lf_server_open_room(lf_server_mods_get_server(mods), key, error);
	if (room == NULL)
		return FALSE;
	entity = lf_server_room_publish(room, (guint32)numbers[0], (LfOnlineEntityKind)kind, name,
	                                numbers[1], numbers[2], numbers[3], numbers[4],
	                                (guint32)numbers[5], error);
	if (entity == 0)
		return FALSE;
	lf_script_return_int(return_value, (gint64)entity);
	return TRUE;
}

/* lf.server.remove(room, id) -> whether the object existed */
static gboolean
host_remove(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	LfServerRoom *room;
	const gchar *key;
	gdouble id;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.remove", n_args, 2, 2, error);
	if (mods == NULL)
		return FALSE;
	key = lf_script_require_string("lf.server.remove", args, 0, error);
	if (key == NULL || !lf_script_require_number("lf.server.remove", args, 1, &id, error))
		return FALSE;
	room = lf_server_get_room(lf_server_mods_get_server(mods), key);
	lf_script_return_boolean(return_value, room != NULL && id >= 1.0 && id <= (gdouble)G_MAXUINT32 &&
	                         lf_server_room_remove(room, (guint32)id));
	return TRUE;
}

/* lf.server.state_version(n) -> true */
static gboolean
host_state_version(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	gdouble version;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.state_version", n_args, 1, 1, error);
	if (mods == NULL ||
	    !lf_script_require_number("lf.server.state_version", args, 0, &version, error))
		return FALSE;
	if (version < 1.0 || version > 100000.0 || version != floor(version)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.server.state_version: a whole number from 1");
		return FALSE;
	}
	if (!lf_server_mods_state_declare(mods, lf_script_api_get_owner(LF_SCRIPT_API(user_data)),
	                                  (guint)version, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.server.state_step(from, fn) -> true */
static gboolean
host_state_step(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	const gchar *function;
	gdouble from;

	mods = require_mods(user_data, "lf.server.state_step", n_args, 2, 2, error);
	if (mods == NULL || !lf_script_require_number("lf.server.state_step", args, 0, &from, error))
		return FALSE;
	function = require_function(scripting, "lf.server.state_step", args, 1, error);
	if (function == NULL)
		return FALSE;
	if (from < 1.0 || from > 100000.0 || from != floor(from)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.server.state_step: from is a whole number from 1");
		return FALSE;
	}
	if (!lf_server_mods_state_add_step(mods, lf_script_api_get_owner(LF_SCRIPT_API(user_data)),
	                                   (guint)from, run_script_step,
	                                   script_function_new(scripting, function),
	                                   script_function_free, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.server.state_get() -> the stored text, nil when none */
static gboolean
host_state_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) local = NULL;
	g_autofree gchar *text = NULL;
	LfServerMods *mods;

	(void)scripting;
	(void)args;
	mods = require_mods(user_data, "lf.server.state_get", n_args, 0, 0, error);
	if (mods == NULL)
		return FALSE;
	text = lf_server_mods_state_get(mods, lf_script_api_get_owner(LF_SCRIPT_API(user_data)), &local);
	if (text == NULL) {
		/* nothing stored yet is nil, everything else an error */
		if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
			return TRUE;
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.server.state_set(text) -> true */
static gboolean
host_state_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfServerMods *mods;
	const gchar *text;

	(void)scripting;
	mods = require_mods(user_data, "lf.server.state_set", n_args, 1, 1, error);
	if (mods == NULL)
		return FALSE;
	text = lf_script_require_string("lf.server.state_set", args, 0, error);
	if (text == NULL ||
	    !lf_server_mods_state_set(mods, lf_script_api_get_owner(LF_SCRIPT_API(user_data)), text,
	                              error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_server_functions[] = {
	{ "lf_server_is_server", host_is_server },
	{ "lf_server_command", host_command },
	{ "lf_server_console", host_console },
	{ "lf_server_tick", host_tick },
	{ "lf_server_ticks", host_ticks },
	{ "lf_server_realm", host_realm },
	{ "lf_server_players", host_players },
	{ "lf_server_player_room", host_player_room },
	{ "lf_server_notify", host_notify },
	{ "lf_server_broadcast", host_broadcast },
	{ "lf_server_kick", host_kick },
	{ "lf_server_publish", host_publish },
	{ "lf_server_remove", host_remove },
	{ "lf_server_state_version", host_state_version },
	{ "lf_server_state_step", host_state_step },
	{ "lf_server_state_get", host_state_get },
	{ "lf_server_state_set", host_state_set },
	{ "lf_server_place_station", host_place_station },
	{ "lf_server_clear_stations", host_clear_stations },
	{ NULL, NULL }
};
