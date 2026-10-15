/*
 * lf-script-api-save.c - lf.save.*: save slots, quicksave and quickload
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M3, U3.6), bound as the nested
 * table lf.save and as the flat names lf_save_*.  Everything acts on the
 * LfSaveGame of the session the API learnt from world-ready:
 *
 *   save(slot[, description]) -> true      a manual save
 *   load(slot) -> true                     restore a slot
 *   quicksave() -> true, quickload() -> true
 *   exists(slot) -> bool                   the slot's file exists
 *   delete(slot) -> true                   remove a slot
 *   list() -> "a,b,c"                      slots of the save directory,
 *                                          newest first
 *
 * Failures (bad slot names, a missing slot, a dead player, unreadable
 * files) raise script errors carrying the GError message, so pcall()
 * sees them.  A load from a script handler restores the game at once;
 * the rest of the handler runs in the loaded game.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's save game, or LF_ERROR_UNSUPPORTED without one */
static LfSaveGame *
require_save(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfSaveGame *save;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	save = lf_session_get_save_game(session);
	if (save == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this session has no save games",
		            name);
	return save;
}

/* lf.save.save(slot[, description]) -> true */
static gboolean
host_save_save(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSaveGame *save;
	const gchar *slot;
	const gchar *description;

	(void)scripting;
	if (!lf_script_check_arity("lf.save.save", n_args, 1, 2, error))
		return FALSE;
	slot = lf_script_require_string("lf.save.save", args, 0, error);
	if (slot == NULL)
		return FALSE;
	description = NULL;
	if (n_args > 1) {
		description = lf_script_require_string("lf.save.save", args, 1, error);
		if (description == NULL)
			return FALSE;
	}
	save = require_save(user_data, "lf.save.save", error);
	if (save == NULL ||
	    !lf_save_game_save(save, slot, LF_SAVE_KIND_MANUAL, description, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.save.load(slot) -> true */
static gboolean
host_save_load(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSaveGame *save;
	const gchar *slot;

	(void)scripting;
	if (!lf_script_check_arity("lf.save.load", n_args, 1, 1, error))
		return FALSE;
	slot = lf_script_require_string("lf.save.load", args, 0, error);
	if (slot == NULL)
		return FALSE;
	save = require_save(user_data, "lf.save.load", error);
	if (save == NULL || !lf_save_game_load(save, slot, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.save.quicksave() -> true */
static gboolean
host_save_quicksave(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSaveGame *save;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.save.quicksave", n_args, 0, 0, error))
		return FALSE;
	save = require_save(user_data, "lf.save.quicksave", error);
	if (save == NULL || !lf_save_game_quicksave(save, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.save.quickload() -> true */
static gboolean
host_save_quickload(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSaveGame *save;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.save.quickload", n_args, 0, 0, error))
		return FALSE;
	save = require_save(user_data, "lf.save.quickload", error);
	if (save == NULL || !lf_save_game_quickload(save, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.save.exists(slot) -> bool (false for a bad slot name) */
static gboolean
host_save_exists(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSaveGame *save;
	const gchar *slot;

	(void)scripting;
	if (!lf_script_check_arity("lf.save.exists", n_args, 1, 1, error))
		return FALSE;
	slot = lf_script_require_string("lf.save.exists", args, 0, error);
	if (slot == NULL)
		return FALSE;
	save = require_save(user_data, "lf.save.exists", error);
	if (save == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_save_game_slot_exists(save, slot));
	return TRUE;
}

/* lf.save.delete(slot) -> true */
static gboolean
host_save_delete(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSaveGame *save;
	const gchar *slot;

	(void)scripting;
	if (!lf_script_check_arity("lf.save.delete", n_args, 1, 1, error))
		return FALSE;
	slot = lf_script_require_string("lf.save.delete", args, 0, error);
	if (slot == NULL)
		return FALSE;
	save = require_save(user_data, "lf.save.delete", error);
	if (save == NULL || !lf_save_game_delete_slot(save, slot, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.save.list() -> "newest,older,..." ("" without saves) */
static gboolean
host_save_list(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GString) joined = NULL;
	LfSaveGame *save;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.save.list", n_args, 0, 0, error))
		return FALSE;
	save = require_save(user_data, "lf.save.list", error);
	if (save == NULL)
		return FALSE;
	slots = lf_save_game_list_slots(save, error);
	if (slots == NULL)
		return FALSE;

	joined = g_string_new(NULL);
	for (i = 0; i < slots->len; i++) {
		if (i > 0)
			g_string_append_c(joined, ',');
		g_string_append(joined, ((LfSaveSlotInfo *)g_ptr_array_index(slots, i))->slot);
	}
	lf_script_return_string(return_value, joined->str);
	return TRUE;
}

const LfHostFunction lf_script_api_save_functions[] = {
	{ "lf_save_save", host_save_save },
	{ "lf_save_load", host_save_load },
	{ "lf_save_quicksave", host_save_quicksave },
	{ "lf_save_quickload", host_save_quickload },
	{ "lf_save_exists", host_save_exists },
	{ "lf_save_delete", host_save_delete },
	{ "lf_save_list", host_save_list },
	{ NULL, NULL }
};
