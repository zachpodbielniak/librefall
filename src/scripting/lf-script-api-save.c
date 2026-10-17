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
 *   register_section(name, version, save_fn, load_fn) -> true
 *                                          a save section of the script
 *                                          (U8.1): save_fn() returns a
 *                                          string, load_fn(text) gets it
 *   register_step(name, from, fn) -> true  a conversion step of that
 *                                          section: fn(text) returns the
 *                                          text of version from + 1
 *   format_version() -> n                  LF_SAVE_FORMAT_VERSION
 *
 * Script sections hold a string (state type "s"): the script encodes its
 * data as it likes.  They belong to the script: they go when its API is
 * disposed (the mod unloaded), with their steps.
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

/* --- script save sections and steps (U8.1) --- */

/* one script function a section or step calls back */
typedef struct {
	LfScriptApi *api;       /* weak pointer: the API outlives its sections */
	gchar       *section;
	gchar       *function;  /* save function, or the step's */
	gchar       *load;      /* load function (sections only) */
} ScriptCall;

static void
script_call_free(gpointer data)
{
	ScriptCall *call;

	call = (ScriptCall *)data;
	g_clear_weak_pointer(&call->api);
	g_free(call->section);
	g_free(call->function);
	g_free(call->load);
	g_free(call);
}

static ScriptCall *
script_call_new(
	LfScriptApi *api,
	const gchar *section,
	const gchar *function,
	const gchar *load
){
	ScriptCall *call;

	call = g_new0(ScriptCall, 1);
	g_set_weak_pointer(&call->api, api);
	call->section = g_strdup(section);
	call->function = g_strdup(function);
	call->load = g_strdup(load);
	return call;
}

/*
 * call_script:
 * Calls @function with @text (NULL: no argument).  With @result, the
 * function must return a string, which is handed back.
 */
static gboolean
call_script(
	ScriptCall   *call,
	const gchar  *function,
	const gchar  *text,
	gchar       **result,
	GError      **error
){
	GValue arg = G_VALUE_INIT;
	GValue ret = G_VALUE_INIT;
	const gchar *returned;
	gboolean ok;

	if (call->api == NULL || call->api->scripting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "save section \"%s\": the script that registered it is gone", call->section);
		return FALSE;
	}
	if (text != NULL) {
		g_value_init(&arg, G_TYPE_STRING);
		g_value_set_string(&arg, text);
	}
	ok = lrg_scripting_call_function(call->api->scripting, function, &ret, text != NULL ? 1 : 0,
	                                 text != NULL ? &arg : NULL, error);
	if (text != NULL)
		g_value_unset(&arg);
	if (!ok) {
		g_prefix_error(error, "save section \"%s\": %s: ", call->section, function);
		return FALSE;
	}
	if (result != NULL) {
		returned = G_IS_VALUE(&ret) ? lf_script_value_get_string(&ret) : NULL;
		if (returned == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "save section \"%s\": %s returned no string", call->section, function);
			if (G_IS_VALUE(&ret))
				g_value_unset(&ret);
			return FALSE;
		}
		*result = g_strdup(returned);
	}
	if (G_IS_VALUE(&ret))
		g_value_unset(&ret);
	return TRUE;
}

/* LfSaveSectionSave of a script section: the save function's string */
static GVariant *
script_section_save(
	gpointer   user_data,
	GError   **error
){
	g_autofree gchar *text = NULL;
	ScriptCall *call;

	call = (ScriptCall *)user_data;
	if (!call_script(call, call->function, NULL, &text, error))
		return NULL;
	return g_variant_new_string(text);
}

/* LfSaveSectionLoad of a script section */
static gboolean
script_section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	ScriptCall *call;

	call = (ScriptCall *)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_STRING)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "save section \"%s\" holds a %s, not a script's string", call->section,
		            g_variant_get_type_string(state));
		return FALSE;
	}
	return call_script(call, call->load, g_variant_get_string(state, NULL), NULL, error);
}

/* LfSaveSectionStep of a script step: text in, text out */
static GVariant *
script_section_step(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autofree gchar *text = NULL;
	ScriptCall *call;

	call = (ScriptCall *)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_STRING)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "save section \"%s\" holds a %s, not a script's string", call->section,
		            g_variant_get_type_string(state));
		return NULL;
	}
	if (!call_script(call, call->function, g_variant_get_string(state, NULL), &text, error))
		return NULL;
	return g_variant_new_string(text);
}

/* a whole number >= 1 argument (a version) */
static gboolean
require_version(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gdouble number;

	if (!lf_script_require_number(name, args, index, &number, error))
		return FALSE;
	if (number < 1.0 || number >= (gdouble)G_MAXUINT || number != (gdouble)(guint)number) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s: argument %u: %g is not a version",
		            name, index + 1, number);
		return FALSE;
	}
	*out = (guint)number;
	return TRUE;
}

/* lf.save.register_section(name, version, save_fn, load_fn) -> true */
static gboolean
host_save_register_section(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *api;
	LfSaveGame *save;
	ScriptCall *call;
	const gchar *name;
	const gchar *save_fn;
	const gchar *load_fn;
	guint version;

	(void)scripting;
	api = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.save.register_section", n_args, 4, 4, error))
		return FALSE;
	name = lf_script_require_string("lf.save.register_section", args, 0, error);
	if (name == NULL || !require_version("lf.save.register_section", args, 1, &version, error))
		return FALSE;
	save_fn = lf_script_require_string("lf.save.register_section", args, 2, error);
	if (save_fn == NULL)
		return FALSE;
	load_fn = lf_script_require_string("lf.save.register_section", args, 3, error);
	if (load_fn == NULL)
		return FALSE;
	save = require_save(user_data, "lf.save.register_section", error);
	if (save == NULL)
		return FALSE;
	call = script_call_new(api, name, save_fn, load_fn);
	if (!lf_save_game_register_section(save, name, version, script_section_save,
	                                   script_section_load, call, script_call_free)) {
		/* a refused section does not take its data */
		script_call_free(call);
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "lf.save.register_section: \"%s\" is taken, built in or not a section "
		            "name (letters, digits, '-')", name);
		return FALSE;
	}
	if (api->save_sections == NULL)
		api->save_sections = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(api->save_sections, g_strdup(name));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.save.register_step(name, from, fn) -> true */
static gboolean
host_save_register_step(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *description = NULL;
	LfScriptApi *api;
	LfSaveGame *save;
	const gchar *name;
	const gchar *fn;
	guint from;

	(void)scripting;
	api = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.save.register_step", n_args, 3, 3, error))
		return FALSE;
	name = lf_script_require_string("lf.save.register_step", args, 0, error);
	if (name == NULL || !require_version("lf.save.register_step", args, 1, &from, error))
		return FALSE;
	fn = lf_script_require_string("lf.save.register_step", args, 2, error);
	if (fn == NULL)
		return FALSE;
	save = require_save(user_data, "lf.save.register_step", error);
	if (save == NULL)
		return FALSE;
	description = g_strdup_printf("%s (%s)", fn, api->owner);
	if (!lf_save_game_register_step(save, name, from, description, script_section_step,
	                                script_call_new(api, name, fn, NULL), script_call_free,
	                                error)) {
		g_prefix_error(error, "lf.save.register_step: ");
		return FALSE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.save.format_version() -> LF_SAVE_FORMAT_VERSION */
static gboolean
host_save_format_version(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.save.format_version", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_int(return_value, LF_SAVE_FORMAT_VERSION);
	return TRUE;
}

/*
 * lf_script_api_save_forget:
 * The script's sections leave the session's save game (with their
 * steps): called while the API is disposed, before it drops the session.
 */
void
lf_script_api_save_forget(LfScriptApi *self)
{
	LfSaveGame *save;
	guint i;

	if (self->save_sections == NULL)
		return;
	save = self->session != NULL ? lf_session_get_save_game(self->session) : NULL;
	for (i = 0; save != NULL && i < self->save_sections->len; i++)
		lf_save_game_unregister_section(save, (const gchar *)g_ptr_array_index(self->save_sections, i));
	g_clear_pointer(&self->save_sections, g_ptr_array_unref);
}

const LfHostFunction lf_script_api_save_functions[] = {
	{ "lf_save_save", host_save_save },
	{ "lf_save_load", host_save_load },
	{ "lf_save_quicksave", host_save_quicksave },
	{ "lf_save_quickload", host_save_quickload },
	{ "lf_save_exists", host_save_exists },
	{ "lf_save_delete", host_save_delete },
	{ "lf_save_list", host_save_list },
	{ "lf_save_register_section", host_save_register_section },
	{ "lf_save_register_step", host_save_register_step },
	{ "lf_save_format_version", host_save_format_version },
	{ NULL, NULL }
};
