/*
 * lf-script-api-overhauls.c - lf.overhauls.*: the replacement packs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (gaps unit G7, M9 U9.1).  It
 * drives the windowed game's #LfOverhauls store, the one the Overhauls
 * picker shows (lf.ui.open("overhauls") opens that window):
 *
 *   list() -> string            one pack a line, "id\ton|off\tfiles\tcontents"
 *   count() -> int              packs found
 *   enabled(id) -> bool
 *   set_enabled(id, on) -> bool true when the state changed
 *   move(id, delta) -> bool     -1 up, 1 down; true when it moved
 *   apply() -> int              saves the choice and remounts the pack
 *                               layer now, returns the packs mounted
 *
 * Every function raises LF_ERROR_UNSUPPORTED without the windowed game.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the store behind the picker, or an error */
static LfOverhauls *
require_store(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfGame      **out_game,
	GError      **error
){
	LfGame *game;
	LfUiManager *ui;
	LfOverhauls *store;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	store = ui != NULL ? lf_ui_overhauls_window_get_store(ui) : NULL;
	if (store == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this game has no replacement packs", name);
	if (out_game != NULL)
		*out_game = game;
	return store;
}

/* lf.overhauls.list() -> string */
static gboolean
host_overhauls_list(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GString) out = NULL;
	LfOverhauls *store;
	GPtrArray *packs;
	guint i;

	(void)scripting;
	(void)args;
	store = require_store(user_data, "lf.overhauls.list", n_args, 0, 0, NULL, error);
	if (store == NULL)
		return FALSE;
	out = g_string_new(NULL);
	packs = lf_overhauls_get_packs(store);
	for (i = 0; i < packs->len; i++) {
		g_autofree gchar *what = NULL;
		LfOverhaulPack *pack;

		pack = (LfOverhaulPack *)g_ptr_array_index(packs, i);
		what = lf_pack_contents_describe(lf_overhaul_pack_get_contents(pack));
		g_string_append_printf(out, "%s%s\t%s\t%s", i > 0 ? "\n" : "", lf_overhaul_pack_get_id(pack),
		                       lf_overhauls_is_enabled(store, lf_overhaul_pack_get_id(pack)) ? "on" : "off", what);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

/* lf.overhauls.count() -> int */
static gboolean
host_overhauls_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOverhauls *store;

	(void)scripting;
	(void)args;
	store = require_store(user_data, "lf.overhauls.count", n_args, 0, 0, NULL, error);
	if (store == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_overhauls_get_packs(store)->len);
	return TRUE;
}

/* lf.overhauls.enabled(id) -> bool */
static gboolean
host_overhauls_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOverhauls *store;
	const gchar *id;

	(void)scripting;
	store = require_store(user_data, "lf.overhauls.enabled", n_args, 1, 1, NULL, error);
	if (store == NULL)
		return FALSE;
	id = lf_script_require_string("lf.overhauls.enabled", args, 0, error);
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_overhauls_is_enabled(store, id));
	return TRUE;
}

/* lf.overhauls.set_enabled(id, on) -> bool */
static gboolean
host_overhauls_set_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOverhauls *store;
	const gchar *id;

	(void)scripting;
	store = require_store(user_data, "lf.overhauls.set_enabled", n_args, 2, 2, NULL, error);
	if (store == NULL)
		return FALSE;
	id = lf_script_require_string("lf.overhauls.set_enabled", args, 0, error);
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_overhauls_set_enabled(store, id, lf_script_value_is_truthy(&args[1])));
	return TRUE;
}

/* lf.overhauls.move(id, delta) -> bool */
static gboolean
host_overhauls_move(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOverhauls *store;
	const gchar *id;
	gdouble delta;

	(void)scripting;
	store = require_store(user_data, "lf.overhauls.move", n_args, 2, 2, NULL, error);
	if (store == NULL)
		return FALSE;
	id = lf_script_require_string("lf.overhauls.move", args, 0, error);
	if (id == NULL || !lf_script_require_number("lf.overhauls.move", args, 1, &delta, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_overhauls_move(store, id, delta < 0.0 ? -1 : 1));
	return TRUE;
}

/* lf.overhauls.apply() -> int: saved, remounted, the packs mounted */
static gboolean
host_overhauls_apply(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOverhauls *store;
	LfGame *game;
	LfSession *session;
	LfVfs *vfs;

	(void)scripting;
	(void)args;
	store = require_store(user_data, "lf.overhauls.apply", n_args, 0, 0, &game, error);
	if (store == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.overhauls.apply", error);
	if (session == NULL)
		return FALSE;
	vfs = lf_session_get_vfs(session);
	if (vfs == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.overhauls.apply: the session has no filesystem");
		return FALSE;
	}
	if (!lf_overhauls_save(store, NULL, error))
		return FALSE;
	{
		guint mounted;

		mounted = lf_overhauls_apply(store, vfs);
		/* G7: the art already on screen takes the new pixels at once */
		if (lf_session_get_assets(session) != NULL)
			lf_assets_reload_textures(lf_session_get_assets(session));
		lf_script_return_int(return_value, (gint64)mounted);
	}
	return TRUE;
}

const LfHostFunction lf_script_api_overhauls_functions[] = {
	{ "lf_overhauls_list", host_overhauls_list },
	{ "lf_overhauls_count", host_overhauls_count },
	{ "lf_overhauls_enabled", host_overhauls_enabled },
	{ "lf_overhauls_set_enabled", host_overhauls_set_enabled },
	{ "lf_overhauls_move", host_overhauls_move },
	{ "lf_overhauls_apply", host_overhauls_apply },
	{ NULL, NULL }
};
