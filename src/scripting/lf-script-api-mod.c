/*
 * lf-script-api-mod.c - lf.mod.*: a mod's own settings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.7), bound as the
 * nested table lf.mod and the flat names lf_mod_* (the M1 flat
 * lf.mod_id stays).  Settings are declared in mod.yaml
 * (docs/mods/settings.org) and kept by the mod host's #LfModSettings:
 *
 *   setting(name[, mod]) -> value|nil      the current value (bool,
 *                                          number or string); nil for an
 *                                          unknown setting
 *   set_setting(name, value[, mod]) -> true
 *                                          raises for an unknown setting,
 *                                          a wrong type, out of range or
 *                                          not one of the choices
 *   reset_setting([name[, mod]]) -> true   back to the default (nil: all)
 *   settings([mod]) -> "a,b,c"             the declared names, in order
 *   setting_type(name[, mod]) -> nick      bool, int, float, string, enum
 *   setting_default(name[, mod]) -> value
 *   on_setting(function[, priority]) -> id calls function(event) on every
 *                                          mod-setting-changed of this mod
 *                                          (lf.off(id) removes it)
 *   open_settings([mod]) -> bool           opens the settings window
 *                                          (windowed game)
 *   saved_variables_dir() -> path          tooling lane: the calling mod's own
 *                                          writable directory (created)
 *   sandboxed() -> bool                    tooling lane: running with --sandbox
 *
 * mod defaults to the calling mod (its id, lf.mod_id()).
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>

#define MOD_HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the store, or LF_ERROR_UNSUPPORTED for a script the mod host did not load */
static LfModSettings *
require_settings(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfScriptApi *self;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	self = LF_SCRIPT_API(user_data);
	if (self->mod_settings == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: no mod settings (the script was not loaded by the mod host)", name);
		return NULL;
	}
	return self->mod_settings;
}

/* argument @index as the mod id, the caller's own when absent or nil */
static const gchar *
mod_arg(
	gpointer      user_data,
	const GValue *args,
	guint         n_args,
	guint         index
){
	const gchar *text;

	text = index < n_args ? lf_script_value_get_string(&args[index]) : NULL;
	return text != NULL ? text : lf_script_api_get_owner(LF_SCRIPT_API(user_data));
}

/* a setting's value as the script's value */
static void
return_variant(
	GValue   *out,
	GVariant *value
){
	if (value == NULL)
		return;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
		lf_script_return_boolean(out, g_variant_get_boolean(value));
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		lf_script_return_int(out, g_variant_get_int64(value));
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		lf_script_return_double(out, g_variant_get_double(value));
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
		lf_script_return_string(out, g_variant_get_string(value, NULL));
}

/* a script value as a variant (numbers: whole ones as int64) */
static GVariant *
value_to_variant(
	const gchar   *name,
	const GValue  *value,
	GError       **error
){
	gint64 number;

	if (G_VALUE_HOLDS_BOOLEAN(value))
		return g_variant_ref_sink(g_variant_new_boolean(g_value_get_boolean(value)));
	if (G_VALUE_HOLDS_STRING(value) && g_value_get_string(value) != NULL)
		return g_variant_ref_sink(g_variant_new_string(g_value_get_string(value)));
	if (G_VALUE_HOLDS_DOUBLE(value) || G_VALUE_HOLDS_FLOAT(value)) {
		gdouble d;

		d = G_VALUE_HOLDS_DOUBLE(value) ? g_value_get_double(value) : (gdouble)g_value_get_float(value);
		if (isfinite(d) && d == floor(d) && fabs(d) < 9007199254740992.0)
			return g_variant_ref_sink(g_variant_new_int64((gint64)d));
		return g_variant_ref_sink(g_variant_new_double(d));
	}
	if (lf_script_value_get_int64(value, &number))
		return g_variant_ref_sink(g_variant_new_int64(number));
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s: a setting is a boolean, a number or a string", name);
	return NULL;
}

MOD_HOST(host_mod_setting)
{
	LfModSettings *settings;
	const gchar *setting;

	(void)scripting;
	settings = require_settings(user_data, "lf.mod.setting", n_args, 1, 2, error);
	if (settings == NULL)
		return FALSE;
	setting = lf_script_require_string("lf.mod.setting", args, 0, error);
	if (setting == NULL)
		return FALSE;
	return_variant(return_value, lf_mod_settings_get_value(settings, mod_arg(user_data, args, n_args, 1),
	                                                       setting));
	return TRUE;
}

MOD_HOST(host_mod_set_setting)
{
	g_autoptr(GVariant) value = NULL;
	LfModSettings *settings;
	const gchar *setting;

	(void)scripting;
	settings = require_settings(user_data, "lf.mod.set_setting", n_args, 2, 3, error);
	if (settings == NULL)
		return FALSE;
	setting = lf_script_require_string("lf.mod.set_setting", args, 0, error);
	if (setting == NULL)
		return FALSE;
	value = value_to_variant("lf.mod.set_setting", &args[1], error);
	if (value == NULL ||
	    !lf_mod_settings_set_value(settings, mod_arg(user_data, args, n_args, 2), setting, value, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

MOD_HOST(host_mod_reset_setting)
{
	LfModSettings *settings;
	const gchar *mod;

	(void)scripting;
	settings = require_settings(user_data, "lf.mod.reset_setting", n_args, 0, 2, error);
	if (settings == NULL)
		return FALSE;
	mod = mod_arg(user_data, args, n_args, 1);
	if (!lf_mod_settings_has_mod(settings, mod)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.mod.reset_setting: %s has no settings", mod);
		return FALSE;
	}
	lf_mod_settings_reset(settings, mod, n_args > 0 ? lf_script_value_get_string(&args[0]) : NULL);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

MOD_HOST(host_mod_settings)
{
	g_autoptr(GString) names = NULL;
	LfModSettings *settings;
	GPtrArray *schema;
	guint i;

	(void)scripting;
	settings = require_settings(user_data, "lf.mod.settings", n_args, 0, 1, error);
	if (settings == NULL)
		return FALSE;
	names = g_string_new(NULL);
	schema = lf_mod_settings_get_schema(settings, mod_arg(user_data, args, n_args, 0));
	for (i = 0; schema != NULL && i < schema->len; i++) {
		if (i > 0)
			g_string_append_c(names, ',');
		g_string_append(names, lf_mod_setting_get_name((LfModSetting *)g_ptr_array_index(schema, i)));
	}
	lf_script_return_string(return_value, names->str);
	return TRUE;
}

/* the declared setting @name of the mod in argument @index */
static LfModSetting *
find_setting(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	GError       **error
){
	LfModSettings *settings;
	LfModSetting *setting;
	const gchar *setting_name;
	const gchar *mod;

	settings = require_settings(user_data, name, n_args, 1, 2, error);
	if (settings == NULL)
		return NULL;
	setting_name = lf_script_require_string(name, args, 0, error);
	if (setting_name == NULL)
		return NULL;
	mod = mod_arg(user_data, args, n_args, 1);
	setting = lf_mod_settings_find(settings, mod, setting_name);
	if (setting == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: %s has no setting '%s'", name, mod,
		            setting_name);
	return setting;
}

MOD_HOST(host_mod_setting_type)
{
	LfModSetting *setting;

	(void)scripting;
	setting = find_setting(user_data, "lf.mod.setting_type", args, n_args, error);
	if (setting == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_MOD_SETTING_KIND,
	                                                      (gint)lf_mod_setting_get_kind(setting)));
	return TRUE;
}

MOD_HOST(host_mod_setting_default)
{
	LfModSetting *setting;

	(void)scripting;
	setting = find_setting(user_data, "lf.mod.setting_default", args, n_args, error);
	if (setting == NULL)
		return FALSE;
	return_variant(return_value, lf_mod_setting_get_default(setting));
	return TRUE;
}

/* the on_setting() filter: only this mod's changes reach the script */
typedef struct {
	GWeakRef  api;
	gchar    *mod;
	gchar    *function;
} SettingWatch;

static void
setting_watch_free(gpointer data)
{
	SettingWatch *watch;

	watch = (SettingWatch *)data;
	g_weak_ref_clear(&watch->api);
	g_free(watch->mod);
	g_free(watch->function);
	g_free(watch);
}

static gboolean
on_setting_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfScriptApi) api = NULL;
	g_autoptr(GError) error = NULL;
	SettingWatch *watch;
	LrgScripting *scripting;
	GValue arg = G_VALUE_INIT;

	watch = (SettingWatch *)user_data;
	if (g_strcmp0(lf_hook_event_get_string(event, "mod"), watch->mod) != 0)
		return FALSE;
	api = (LfScriptApi *)g_weak_ref_get(&watch->api);
	scripting = api != NULL ? LRG_SCRIPTING(lf_script_api_get_scripting(api)) : NULL;
	if (scripting == NULL)
		return FALSE;
	g_value_init(&arg, G_TYPE_STRING);
	g_value_set_string(&arg, lf_hook_event_get_string(event, "name"));
	if (!lrg_scripting_call_function(scripting, watch->function, NULL, 1, &arg, &error))
		g_warning("lf.mod.on_setting: %s: %s", watch->function, error->message);
	g_value_unset(&arg);
	return FALSE;
}

MOD_HOST(host_mod_on_setting)
{
	LfScriptApi *self;
	SettingWatch *watch;
	const gchar *function;
	gdouble priority;
	guint id;

	(void)scripting;
	if (!lf_script_check_arity("lf.mod.on_setting", n_args, 1, 2, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	function = lf_script_require_string("lf.mod.on_setting", args, 0, error);
	if (function == NULL)
		return FALSE;
	priority = 0.0;
	if (n_args == 2 && !lf_script_require_number("lf.mod.on_setting", args, 1, &priority, error))
		return FALSE;

	watch = g_new0(SettingWatch, 1);
	g_weak_ref_init(&watch->api, self);
	watch->mod = g_strdup(lf_script_api_get_owner(self));
	watch->function = g_strdup(function);
	id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_MOD_SETTING_CHANGED, self->owner,
	                              on_setting_changed, watch, setting_watch_free, (gint)priority);
	g_hash_table_add(self->handler_ids, GUINT_TO_POINTER(id));
	lf_script_return_int(return_value, (gint64)id);
	return TRUE;
}

MOD_HOST(host_mod_open_settings)
{
	LfScriptApi *self;
	LfGame *game;

	(void)scripting;
	if (!lf_script_check_arity("lf.mod.open_settings", n_args, 0, 1, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	game = lf_script_api_require_game(self, "lf.mod.open_settings", error);
	if (game == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_ui_mod_settings_window_open(lf_game_get_ui(game),
	                                                        mod_arg(user_data, args, n_args, 0)));
	return TRUE;
}

/*
 * tooling lane: the calling mod's own directory under the saved variables, the one
 * place besides the saves a sandboxed game lets it write.  Only the
 * caller's own: a mod cannot be handed another mod's directory.
 */
MOD_HOST(host_mod_saved_variables_dir)
{
	const gchar *owner;
	g_autofree gchar *dir = NULL;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.mod.saved_variables_dir", n_args, 0, 0, error))
		return FALSE;
	owner = lf_script_api_get_owner(LF_SCRIPT_API(user_data));
	if (owner == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "lf.mod.saved_variables_dir: the script belongs to no mod");
		return FALSE;
	}
	dir = lf_sandbox_get_mod_saved_variables_dir(owner, error);
	if (dir == NULL)
		return FALSE;
	lf_script_return_string(return_value, dir);
	return TRUE;
}

/* tooling lane: whether the game runs with --sandbox */
MOD_HOST(host_mod_sandboxed)
{
	(void)scripting;
	(void)user_data;
	(void)args;
	if (!lf_script_check_arity("lf.mod.sandboxed", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_sandbox_is_active());
	return TRUE;
}

const LfHostFunction lf_script_api_mod_functions[] = {
	{ "lf_mod_setting", host_mod_setting },
	{ "lf_mod_set_setting", host_mod_set_setting },
	{ "lf_mod_reset_setting", host_mod_reset_setting },
	{ "lf_mod_settings", host_mod_settings },
	{ "lf_mod_setting_type", host_mod_setting_type },
	{ "lf_mod_setting_default", host_mod_setting_default },
	{ "lf_mod_on_setting", host_mod_on_setting },
	{ "lf_mod_open_settings", host_mod_open_settings },
	{ "lf_mod_saved_variables_dir", host_mod_saved_variables_dir },
	{ "lf_mod_sandboxed", host_mod_sandboxed },
	{ NULL, NULL }
};
