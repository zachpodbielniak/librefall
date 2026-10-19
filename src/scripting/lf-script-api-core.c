/*
 * lf-script-api-core.c - lf.on/off/log/config/version/mod_id/hooks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API.  Host functions receive the
 * LfScriptApi as user data; shared helpers and the module table live in
 * lf-script-api-private.h.  Moved out of lf-script-api.c in M2 (U2.0)
 * without behaviour change.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* lf.on(hook_name, function_name [, priority]) -> handler id */
static gboolean
host_on(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *hook_name;
	const gchar *function;
	gint64 priority;
	guint id;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.on", n_args, 2, 3, error))
		return FALSE;
	hook_name = lf_script_require_string("lf.on", args, 0, error);
	if (hook_name == NULL)
		return FALSE;
	function = lf_script_require_string("lf.on", args, 1, error);
	if (function == NULL)
		return FALSE;

	priority = LF_HOOK_PRIORITY_DEFAULT;
	if (n_args == 3 && !lf_script_value_get_int64(&args[2], &priority)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.on: argument 3 (priority) must be a number");
		return FALSE;
	}

	id = lf_script_api_connect_script_handler(self, hook_name, function,
		(gint)CLAMP(priority, (gint64)G_MININT, (gint64)G_MAXINT), error);
	if (id == 0)
		return FALSE;

	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, (gint64)id);
	return TRUE;
}

/*
 * lf.off(id) -> true when a handler was removed.  Only ids this API's
 * lf.on() returned are accepted, so a mod cannot remove other mods' or
 * the engine's handlers by guessing ids.
 */
static gboolean
host_off(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	gint64 id;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.off", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.off: argument 1 must be a handler id");
		return FALSE;
	}

	g_value_init(return_value, G_TYPE_BOOLEAN);
	if (id <= 0 || id > (gint64)G_MAXUINT ||
	    !g_hash_table_remove(self->handler_ids, GUINT_TO_POINTER((guint)id))) {
		g_value_set_boolean(return_value, FALSE);
		return TRUE;
	}
	g_value_set_boolean(return_value, lf_hook_bus_disconnect(self->hooks, (guint)id));
	return TRUE;
}

/* lf.log(message): one message line tagged with the mod id */
static gboolean
host_log(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	g_autoptr(GString) line = NULL;
	guint i;

	(void)scripting;
	(void)return_value;
	(void)error;
	self = LF_SCRIPT_API(user_data);

	/* several arguments are joined with spaces, like print() */
	line = g_string_new(NULL);
	for (i = 0; i < n_args; i++) {
		g_autofree gchar *text = NULL;

		text = lf_script_value_to_text(&args[i]);
		if (i > 0)
			g_string_append_c(line, ' ');
		g_string_append(line, text != NULL ? text : "nil");
	}
	g_message("[%s] %s", self->owner, line->str);
	return TRUE;
}

/* lf.config_get(key) -> the value as YAML scalar text */
static gboolean
host_config_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *key;
	gchar *value;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.config_get", n_args, 1, 1, error))
		return FALSE;
	key = lf_script_require_string("lf.config_get", args, 0, error);
	if (key == NULL)
		return FALSE;

	value = lf_config_get_value_string(self->config, key);
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "unknown option '%s'", key);
		return FALSE;
	}
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, value);
	return TRUE;
}

/* lf.config_set(key, value) -> true; errors on unknown keys / bad values */
static gboolean
host_config_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *key;
	g_autofree gchar *text = NULL;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.config_set", n_args, 2, 2, error))
		return FALSE;
	key = lf_script_require_string("lf.config_set", args, 0, error);
	if (key == NULL)
		return FALSE;

	/* numbers and booleans are accepted and spelled as YAML would */
	text = lf_script_value_to_text(&args[1]);
	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "lf.config_set: value for '%s' must be a string, number or boolean", key);
		return FALSE;
	}
	if (!lf_config_set_from_string(self->config, key, text, error))
		return FALSE;

	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, TRUE);
	return TRUE;
}

/*
 * lf.config_set_scoped(key, value) -> true
 * lf.config_set() that is undone when the script unloads (its mod is
 * switched off): the option's value before the first scoped set is put
 * back at once, not at the next start.  G7, for the built-in mods that
 * only adjust options.
 */
static gboolean
host_config_set_scoped(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *key;
	g_autofree gchar *text = NULL;
	g_autofree gchar *before = NULL;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.config_set_scoped", n_args, 2, 2, error))
		return FALSE;
	key = lf_script_require_string("lf.config_set_scoped", args, 0, error);
	if (key == NULL)
		return FALSE;
	text = lf_script_value_to_text(&args[1]);
	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "lf.config_set_scoped: value for '%s' must be a string, number or boolean", key);
		return FALSE;
	}
	before = lf_config_get_value_string(self->config, key);
	if (!lf_config_set_from_string(self->config, key, text, error))
		return FALSE;
	if (before != NULL) {
		if (self->scoped_config == NULL)
			self->scoped_config = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
		/* the first value stays: later sets are still the same scope */
		if (!g_hash_table_contains(self->scoped_config, key))
			g_hash_table_insert(self->scoped_config, g_strdup(key), g_steal_pointer(&before));
	}
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.version() -> "0.1.0" */
static gboolean
host_version(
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
	if (!lf_script_check_arity("lf.version", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_static_string(return_value, lf_get_version());
	return TRUE;
}

/* lf.mod_id() -> the owner tag (mod id) */
static gboolean
host_mod_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;

	(void)scripting;
	(void)args;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.mod_id", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, self->owner);
	return TRUE;
}

/* lf.hooks() -> the LfHookBus (objects do not cross the Gjs bridge) */
static gboolean
host_hooks(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hooks", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, LF_TYPE_HOOK_BUS);
	g_value_set_object(return_value, LF_SCRIPT_API(user_data)->hooks);
	return TRUE;
}

/* lf.config() -> the LfConfig (properties readable from Lua/Python) */
static gboolean
host_config(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.config", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, LF_TYPE_CONFIG);
	g_value_set_object(return_value, LF_SCRIPT_API(user_data)->config);
	return TRUE;
}

const LfHostFunction lf_script_api_core_functions[] = {
	{ "lf_on", host_on },
	{ "lf_off", host_off },
	{ "lf_log", host_log },
	{ "lf_config_get", host_config_get },
	{ "lf_config_set", host_config_set },
	{ "lf_config_set_scoped", host_config_set_scoped },
	{ "lf_version", host_version },
	{ "lf_mod_id", host_mod_id },
	{ "lf_hooks", host_hooks },
	{ "lf_config", host_config },
	{ NULL, NULL }
};
