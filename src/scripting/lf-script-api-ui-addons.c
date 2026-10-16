/*
 * lf-script-api-ui-addons.c - lf.ui.*: frames, events, addons, saved
 *                             variables and game queries for UI addons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The M10 half of the `ui` area (the M3 window functions stay in
 * lf-script-api-ui.c, whose table splices these rows in).  Scripts
 * address frames by global name, as WoW addons address them through
 * _G; every frame a script creates is owned by the script's owner (its
 * addon id), so unloading the addon removes it.
 *
 *   frames      create_frame(type, [name], [parent], [templates]) -> name
 *               get(name) -> type | nil      destroy(name) -> bool
 *               show/hide(name)  is_shown/is_visible(name) -> bool
 *               set_point(name, point, [relative_to], [relative_point], [x], [y])
 *               clear_points(name)  set_all_points(name, [relative_to])
 *               set_size(name, w, h)  width/height(name)
 *               set_alpha/set_scale(name, v)  set_strata(name, nick)
 *               set_level(name, n)  set_parent(name, parent)
 *               set_text(name, text)  get_text(name)  set_texture(name, src)
 *               set_color(name, r, g, b, [a])  set_mouse/set_keyboard(name, on)
 *               set_script(name, slot, [function])
 *               register_event/unregister_event(name, event)
 *               load_frames(file) -> true (a ui/NAME.yaml of the addon)
 *   events      fire_event(event, [field, value]...) -> frames run
 *               arg(field) -> the running frame script's argument
 *               events() -> catalogue names, comma separated
 *   built-ins   replace(name, [replacement])  restore(name) -> bool
 *               replaced(name) -> replacement | true | nil
 *   bindings    set_binding(action | "key:K", [function])  binding(name)
 *   addons      addons() -> "a,b"  addon_state(id) -> nick
 *               load_addon(id) -> true  enable_addon(id, on) -> true
 *   saved vars  saved_get(key, [scope])  saved_set(key, value, [scope])
 *               saved_keys([scope]) -> "a,b"   (scope: account | character)
 *   game        player(field)  inventory() -> stacks
 *               inventory_item(index, field)  quests() -> 0 (M7)
 *               use_item(uid)  equip(uid)  unequip(uid)  cast(spell) (M5)
 *
 * Frame functions need an addon host (lf_ui_addon_host_new() on the
 * game's UI manager, or the host that loaded the addon); without one
 * they raise LF_ERROR_UNSUPPORTED.  Game queries need the session.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "scripting/lf-script-api-ui-addons-private.h"
#include "ui/addons/lf-ui-addon-host.h"
#include "ui/addons/lf-ui-addon-host-private.h"
#include "ui/lf-ui-events.h"
#include "ui/lf-ui-private.h"
#include "hooks/lf-hook-event-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#include <string.h>

/* =========================================================================
 * Helpers
 * ========================================================================= */

/*
 * require_host:
 * The addon's own host, else the host of the game's UI manager (mods
 * and --script files); in the latter case the caller's context is
 * registered so its frame scripts and bindings can run.
 */
static LfUiAddonHost *
require_host(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfScriptApi *api;
	LfUiAddonHost *host;
	LfUiManager *ui;

	api = LF_SCRIPT_API(user_data);
	host = (LfUiAddonHost *)g_object_get_data(G_OBJECT(api), LF_UI_ADDON_HOST_API_KEY);
	if (host != NULL)
		return host;
	ui = api->game != NULL ? lf_game_get_ui(api->game) : NULL;
	host = ui != NULL ? lf_ui_addon_host_from_manager(ui) : NULL;
	if (host == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s needs the UI addon host (a windowed game or a loaded addon)", name);
		return NULL;
	}
	if (api->scripting != NULL)
		lf_ui_addon_host_register_script_owner(host, api->owner, api->scripting);
	return host;
}

/* the host's manager, or LF_ERROR_UNSUPPORTED once it is gone */
static LfUiManager *
require_ui(
	LfUiAddonHost  *host,
	const gchar    *name,
	GError        **error
){
	LfUiManager *ui;

	ui = lf_ui_addon_host_get_manager(host);
	if (ui == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the UI is gone", name);
	return ui;
}

/* TRUE when argument @index is absent or nil */
static gboolean
arg_missing(
	guint         n_args,
	const GValue *args,
	guint         index
){
	return index >= n_args || !G_IS_VALUE(&args[index]) ||
	       (G_VALUE_HOLDS_POINTER(&args[index]) && g_value_get_pointer(&args[index]) == NULL);
}

/* an optional string argument; absent or nil gives NULL, other types fail */
static gboolean
optional_string(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          index,
	const gchar  **out,
	GError       **error
){
	*out = NULL;
	if (arg_missing(n_args, args, index))
		return TRUE;
	*out = lf_script_value_get_string(&args[index]);
	if (*out == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u must be a string",
		            name, index + 1);
		return FALSE;
	}
	return TRUE;
}

/*
 * frame_arg:
 * Arity check, the host and the frame named by argument 0.  Every frame
 * function starts here.
 */
static LfUiFrame *
frame_arg(
	gpointer        user_data,
	const gchar    *name,
	guint           n_args,
	const GValue   *args,
	guint           min_args,
	guint           max_args,
	LfUiAddonHost **out_host,
	GError        **error
){
	LfUiAddonHost *host;
	LfUiManager *ui;
	LfUiFrame *frame;
	const gchar *frame_name;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	frame_name = lf_script_require_string(name, args, 0, error);
	if (frame_name == NULL)
		return NULL;
	host = require_host(user_data, name, error);
	if (host == NULL)
		return NULL;
	ui = require_ui(host, name, error);
	if (ui == NULL)
		return NULL;
	frame = lf_ui_manager_get_frame(ui, frame_name);
	if (frame == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no frame named '%s'", name,
		            frame_name);
		return NULL;
	}
	if (out_host != NULL)
		*out_host = host;
	return frame;
}

/* reads argument @index as a boolean (any truthy script value) */
static gboolean
bool_arg(
	const GValue *args,
	guint         index
){
	return lf_script_value_is_truthy(&args[index]);
}

/*
 * a script value as a saved variable (s, x, d or b; whole numbers are
 * integers); NULL for others
 */
static GVariant *
value_to_variant(const GValue *value)
{
	gint64 number;

	if (G_VALUE_HOLDS_STRING(value))
		return g_variant_new_string(g_value_get_string(value) != NULL
		                            ? g_value_get_string(value) : "");
	if (G_VALUE_HOLDS_BOOLEAN(value))
		return g_variant_new_boolean(g_value_get_boolean(value));
	if (G_VALUE_HOLDS_DOUBLE(value) || G_VALUE_HOLDS_FLOAT(value)) {
		gdouble real;

		/* Lua has one number type: whole numbers are kept as integers */
		real = G_VALUE_HOLDS_DOUBLE(value) ? g_value_get_double(value)
		                                   : (gdouble)g_value_get_float(value);
		if (real >= -9007199254740992.0 && real <= 9007199254740992.0 &&
		    real == (gdouble)(gint64)real)
			return g_variant_new_int64((gint64)real);
		return g_variant_new_double(real);
	}
	if (lf_script_value_get_int64(value, &number))
		return g_variant_new_int64(number);
	return NULL;
}

/* a saved variable back as a script value */
static void
return_variant(
	GValue   *out,
	GVariant *value
){
	if (value == NULL)
		return;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
		lf_script_return_string(out, g_variant_get_string(value, NULL));
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		lf_script_return_int(out, g_variant_get_int64(value));
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		lf_script_return_double(out, g_variant_get_double(value));
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
		lf_script_return_boolean(out, g_variant_get_boolean(value));
}

/* copies a stored GValue field into a script return value */
static void
return_field(
	GValue       *out,
	const GValue *value
){
	if (value == NULL)
		return;
	if (G_VALUE_HOLDS_STRING(value))
		lf_script_return_string(out, g_value_get_string(value));
	else if (G_VALUE_HOLDS_INT64(value))
		lf_script_return_int(out, g_value_get_int64(value));
	else if (G_VALUE_HOLDS_DOUBLE(value))
		lf_script_return_double(out, g_value_get_double(value));
	else if (G_VALUE_HOLDS_BOOLEAN(value))
		lf_script_return_boolean(out, g_value_get_boolean(value));
}

/* a comma-separated list of @items */
static void
return_joined(
	GValue        *out,
	gchar * const *items
){
	g_value_init(out, G_TYPE_STRING);
	g_value_take_string(out, g_strjoinv(",", (gchar **)items));
}

/* the scope argument at @index: "account" (default) or "character" */
static gboolean
scope_arg(
	const gchar     *name,
	guint            n_args,
	const GValue    *args,
	guint            index,
	LfUiAddonScope  *out,
	GError         **error
){
	gint value;

	if (!lf_script_optional_nick(name, LF_TYPE_UI_ADDON_SCOPE, args, n_args, index,
	                             LF_UI_ADDON_SCOPE_ACCOUNT, &value, error))
		return FALSE;
	*out = (LfUiAddonScope)value;
	return TRUE;
}

/* =========================================================================
 * Frames
 * ========================================================================= */

/* lf.ui.create_frame(type, [name], [parent], [templates]) -> name */
gboolean
lf_script_ui_create_frame(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiManager *ui;
	LfUiFrame *parent;
	LfUiFrame *frame;
	const gchar *type_name;
	const gchar *name;
	const gchar *parent_name;
	const gchar *templates;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.create_frame", n_args, 1, 4, error) ||
	    !optional_string("lf.ui.create_frame", n_args, args, 0, &type_name, error) ||
	    !optional_string("lf.ui.create_frame", n_args, args, 1, &name, error) ||
	    !optional_string("lf.ui.create_frame", n_args, args, 2, &parent_name, error) ||
	    !optional_string("lf.ui.create_frame", n_args, args, 3, &templates, error))
		return FALSE;
	host = require_host(user_data, "lf.ui.create_frame", error);
	if (host == NULL)
		return FALSE;
	ui = require_ui(host, "lf.ui.create_frame", error);
	if (ui == NULL)
		return FALSE;
	parent = NULL;
	if (parent_name != NULL) {
		parent = lf_ui_manager_get_frame(ui, parent_name);
		if (parent == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "lf.ui.create_frame: no parent frame named '%s'", parent_name);
			return FALSE;
		}
	}
	frame = lf_ui_addon_host_create_frame(host, type_name, name, parent, templates,
	                                      LF_SCRIPT_API(user_data)->owner, error);
	if (frame == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_ui_frame_get_name(frame));
	return TRUE;
}

/* lf.ui.get(name) -> the widget type, nil when no such frame */
gboolean
lf_script_ui_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiManager *ui;
	LfUiFrame *frame;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.get", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.ui.get", args, 0, error);
	if (name == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.get", error);
	if (host == NULL)
		return FALSE;
	ui = require_ui(host, "lf.ui.get", error);
	if (ui == NULL)
		return FALSE;
	frame = lf_ui_manager_get_frame(ui, name);
	if (frame != NULL)
		lf_script_return_string(return_value, lf_ui_frame_get_type_name(frame));
	return TRUE;
}

/* lf.ui.destroy(name) -> true; only the caller's own frames */
gboolean
lf_script_ui_destroy(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiFrame *frame;

	(void)scripting;
	frame = frame_arg(user_data, "lf.ui.destroy", n_args, args, 1, 1, &host, error);
	if (frame == NULL)
		return FALSE;
	if (g_strcmp0(lf_ui_frame_get_owner(frame), LF_SCRIPT_API(user_data)->owner) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "lf.ui.destroy: '%s' belongs to %s; hide or replace it instead",
		            lf_ui_frame_get_name(frame),
		            lf_ui_frame_get_owner(frame) != NULL ? lf_ui_frame_get_owner(frame)
		                                                 : "the game");
		return FALSE;
	}
	lf_ui_manager_destroy_frame(lf_ui_addon_host_get_manager(host), frame);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.ui.show(name) */
gboolean
lf_script_ui_show(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.show", n_args, args, 1, 1, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_ui_frame_show(frame);
	return TRUE;
}

/* lf.ui.hide(name) */
gboolean
lf_script_ui_hide(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.hide", n_args, args, 1, 1, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_ui_frame_hide(frame);
	return TRUE;
}

/* lf.ui.is_shown(name) -> its own shown flag */
gboolean
lf_script_ui_is_shown(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;

	(void)scripting;
	frame = frame_arg(user_data, "lf.ui.is_shown", n_args, args, 1, 1, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_frame_is_shown(frame));
	return TRUE;
}

/* lf.ui.is_visible(name) -> shown with every ancestor shown */
gboolean
lf_script_ui_is_visible(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;

	(void)scripting;
	frame = frame_arg(user_data, "lf.ui.is_visible", n_args, args, 1, 1, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_frame_is_visible(frame));
	return TRUE;
}

/* lf.ui.set_point(name, point, [relative_to], [relative_point], [x], [y]) */
gboolean
lf_script_ui_set_point(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiFrame *frame;
	LfUiFrame *relative;
	const gchar *relative_name;
	gint point;
	gint relative_point;
	gdouble x;
	gdouble y;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_point", n_args, args, 2, 6, &host, error);
	if (frame == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.ui.set_point", LF_TYPE_UI_POINT, args, n_args, 1,
	                             LF_UI_POINT_CENTER, &point, error) ||
	    !optional_string("lf.ui.set_point", n_args, args, 2, &relative_name, error) ||
	    !lf_script_optional_nick("lf.ui.set_point", LF_TYPE_UI_POINT, args, n_args, 3, point,
	                             &relative_point, error))
		return FALSE;
	x = 0.0;
	y = 0.0;
	if ((!arg_missing(n_args, args, 4) &&
	     !lf_script_require_number("lf.ui.set_point", args, 4, &x, error)) ||
	    (!arg_missing(n_args, args, 5) &&
	     !lf_script_require_number("lf.ui.set_point", args, 5, &y, error)))
		return FALSE;
	relative = NULL;
	if (relative_name != NULL) {
		relative = lf_ui_manager_get_frame(lf_ui_addon_host_get_manager(host), relative_name);
		if (relative == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "lf.ui.set_point: no frame named '%s'", relative_name);
			return FALSE;
		}
	}
	lf_ui_frame_set_point(frame, (LfUiPoint)point, relative, (LfUiPoint)relative_point,
	                      (gfloat)x, (gfloat)y);
	return TRUE;
}

/* lf.ui.clear_points(name) */
gboolean
lf_script_ui_clear_points(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.clear_points", n_args, args, 1, 1, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_ui_frame_clear_all_points(frame);
	return TRUE;
}

/* lf.ui.set_all_points(name, [relative_to]) */
gboolean
lf_script_ui_set_all_points(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiFrame *frame;
	LfUiFrame *relative;
	const gchar *relative_name;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_all_points", n_args, args, 1, 2, &host, error);
	if (frame == NULL)
		return FALSE;
	if (!optional_string("lf.ui.set_all_points", n_args, args, 1, &relative_name, error))
		return FALSE;
	relative = NULL;
	if (relative_name != NULL) {
		relative = lf_ui_manager_get_frame(lf_ui_addon_host_get_manager(host), relative_name);
		if (relative == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "lf.ui.set_all_points: no frame named '%s'", relative_name);
			return FALSE;
		}
	}
	lf_ui_frame_set_all_points(frame, relative);
	return TRUE;
}

/* lf.ui.set_size(name, width, height) */
gboolean
lf_script_ui_set_size(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	gdouble width;
	gdouble height;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_size", n_args, args, 3, 3, NULL, error);
	if (frame == NULL)
		return FALSE;
	if (!lf_script_require_number("lf.ui.set_size", args, 1, &width, error) ||
	    !lf_script_require_number("lf.ui.set_size", args, 2, &height, error))
		return FALSE;
	lf_ui_frame_set_size(frame, (gfloat)width, (gfloat)height);
	return TRUE;
}

/* lf.ui.width(name) -> the set width */
gboolean
lf_script_ui_width(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	gfloat width;

	(void)scripting;
	frame = frame_arg(user_data, "lf.ui.width", n_args, args, 1, 1, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_ui_frame_get_size(frame, &width, NULL);
	lf_script_return_double(return_value, (gdouble)width);
	return TRUE;
}

/* lf.ui.height(name) -> the set height */
gboolean
lf_script_ui_height(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	gfloat height;

	(void)scripting;
	frame = frame_arg(user_data, "lf.ui.height", n_args, args, 1, 1, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_ui_frame_get_size(frame, NULL, &height);
	lf_script_return_double(return_value, (gdouble)height);
	return TRUE;
}

/* lf.ui.set_alpha(name, alpha) */
gboolean
lf_script_ui_set_alpha(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	gdouble value;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_alpha", n_args, args, 2, 2, NULL, error);
	if (frame == NULL || !lf_script_require_number("lf.ui.set_alpha", args, 1, &value, error))
		return FALSE;
	lf_ui_frame_set_alpha(frame, (gfloat)value);
	return TRUE;
}

/* lf.ui.set_scale(name, scale) */
gboolean
lf_script_ui_set_scale(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	gdouble value;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_scale", n_args, args, 2, 2, NULL, error);
	if (frame == NULL || !lf_script_require_number("lf.ui.set_scale", args, 1, &value, error))
		return FALSE;
	if (value <= 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.ui.set_scale: the scale must be > 0");
		return FALSE;
	}
	lf_ui_frame_set_scale(frame, (gfloat)value);
	return TRUE;
}

/* lf.ui.set_strata(name, nick) */
gboolean
lf_script_ui_set_strata(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	gint strata;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_strata", n_args, args, 2, 2, NULL, error);
	if (frame == NULL ||
	    !lf_script_optional_nick("lf.ui.set_strata", LF_TYPE_UI_STRATA, args, n_args, 1,
	                             (gint)lf_ui_frame_get_strata(frame), &strata, error))
		return FALSE;
	lf_ui_frame_set_strata(frame, (LfUiStrata)strata);
	return TRUE;
}

/* lf.ui.set_level(name, level) */
gboolean
lf_script_ui_set_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	gint64 level;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_level", n_args, args, 2, 2, NULL, error);
	if (frame == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &level) || level < -10000 || level > 10000) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.set_level: the level must be an integer in -10000..10000");
		return FALSE;
	}
	lf_ui_frame_set_level(frame, (gint)level);
	return TRUE;
}

/* lf.ui.set_parent(name, parent) */
gboolean
lf_script_ui_set_parent(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiFrame *frame;
	LfUiFrame *parent;
	const gchar *parent_name;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_parent", n_args, args, 2, 2, &host, error);
	if (frame == NULL)
		return FALSE;
	parent_name = lf_script_require_string("lf.ui.set_parent", args, 1, error);
	if (parent_name == NULL)
		return FALSE;
	parent = lf_ui_manager_get_frame(lf_ui_addon_host_get_manager(host), parent_name);
	if (parent == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.ui.set_parent: no frame named '%s'",
		            parent_name);
		return FALSE;
	}
	if (lf_ui_frame_get_parent(frame) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.ui.set_parent: %s has no parent",
		            lf_ui_frame_get_name(frame));
		return FALSE;
	}
	lf_ui_frame_set_parent(frame, parent);
	return TRUE;
}

/* lf.ui.set_text(name, text): FontString or Button */
gboolean
lf_script_ui_set_text(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	g_autofree gchar *text = NULL;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_text", n_args, args, 2, 2, NULL, error);
	if (frame == NULL)
		return FALSE;
	text = arg_missing(n_args, args, 1) ? NULL : lf_script_value_to_text(&args[1]);
	if (LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
	else if (LF_IS_UI_BUTTON(frame))
		lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.set_text: '%s' is a %s, not a FontString or Button",
		            lf_ui_frame_get_name(frame), lf_ui_frame_get_type_name(frame));
		return FALSE;
	}
	return TRUE;
}

/* lf.ui.get_text(name) -> text or nil */
gboolean
lf_script_ui_get_text(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;

	(void)scripting;
	frame = frame_arg(user_data, "lf.ui.get_text", n_args, args, 1, 1, NULL, error);
	if (frame == NULL)
		return FALSE;
	if (LF_IS_UI_FONT_STRING(frame))
		lf_script_return_string(return_value,
		                        lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame)));
	else if (LF_IS_UI_BUTTON(frame))
		lf_script_return_string(return_value, lf_ui_button_get_text(LF_UI_BUTTON(frame)));
	return TRUE;
}

/* lf.ui.set_texture(name, source): Texture source or Button normal texture */
gboolean
lf_script_ui_set_texture(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	const gchar *source;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_texture", n_args, args, 1, 2, NULL, error);
	if (frame == NULL ||
	    !optional_string("lf.ui.set_texture", n_args, args, 1, &source, error))
		return FALSE;
	if (source != NULL) {
		g_autoptr(LfUiTextureSource) parsed = NULL;

		/* refuse bad specs here, where the script can see the error */
		parsed = lf_ui_texture_source_parse(source, error);
		if (parsed == NULL)
			return FALSE;
	}
	if (LF_IS_UI_TEXTURE(frame))
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), source);
	else if (LF_IS_UI_BUTTON(frame))
		lf_ui_button_set_normal_texture(LF_UI_BUTTON(frame), source);
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.set_texture: '%s' is a %s, not a Texture or Button",
		            lf_ui_frame_get_name(frame), lf_ui_frame_get_type_name(frame));
		return FALSE;
	}
	return TRUE;
}

/* lf.ui.set_color(name, r, g, b, [a]): Texture fill or FontString colour */
gboolean
lf_script_ui_set_color(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	gdouble rgba[4];
	guint i;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_color", n_args, args, 4, 5, NULL, error);
	if (frame == NULL)
		return FALSE;
	rgba[3] = 1.0;
	for (i = 0; i + 1 < n_args; i++) {
		if (!lf_script_require_number("lf.ui.set_color", args, i + 1, &rgba[i], error))
			return FALSE;
		rgba[i] = CLAMP(rgba[i], 0.0, 1.0);
	}
	if (LF_IS_UI_TEXTURE(frame))
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), (gfloat)rgba[0], (gfloat)rgba[1],
		                        (gfloat)rgba[2], (gfloat)rgba[3]);
	else if (LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), (gfloat)rgba[0], (gfloat)rgba[1],
		                            (gfloat)rgba[2], (gfloat)rgba[3]);
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.set_color: '%s' is a %s, not a Texture or FontString",
		            lf_ui_frame_get_name(frame), lf_ui_frame_get_type_name(frame));
		return FALSE;
	}
	return TRUE;
}

/* lf.ui.set_mouse(name, enabled) */
gboolean
lf_script_ui_set_mouse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_mouse", n_args, args, 2, 2, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_ui_frame_set_mouse_enabled(frame, bool_arg(args, 1));
	return TRUE;
}

/* lf.ui.set_keyboard(name, enabled) */
gboolean
lf_script_ui_set_keyboard(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_keyboard", n_args, args, 2, 2, NULL, error);
	if (frame == NULL)
		return FALSE;
	lf_ui_frame_set_keyboard_enabled(frame, bool_arg(args, 1));
	return TRUE;
}

/* lf.ui.set_script(name, slot, [function]) */
gboolean
lf_script_ui_set_script(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiFrame *frame;
	const gchar *slot_name;
	const gchar *function;
	gint slot;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.set_script", n_args, args, 2, 3, &host, error);
	if (frame == NULL)
		return FALSE;
	slot_name = lf_script_require_string("lf.ui.set_script", args, 1, error);
	if (slot_name == NULL ||
	    !optional_string("lf.ui.set_script", n_args, args, 2, &function, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_UI_SCRIPT, slot_name, &slot)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.set_script: unknown slot '%s' (on-load, on-update, on-event, ...)",
		            slot_name);
		return FALSE;
	}
	return lf_ui_addon_host_bind_script(host, frame, (LfUiScript)slot,
	                                    LF_SCRIPT_API(user_data)->owner, function, error);
}

/* lf.ui.register_event(name, event) */
gboolean
lf_script_ui_register_event(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	const gchar *event;

	(void)scripting;
	(void)return_value;
	frame = frame_arg(user_data, "lf.ui.register_event", n_args, args, 2, 2, NULL, error);
	if (frame == NULL)
		return FALSE;
	event = lf_script_require_string("lf.ui.register_event", args, 1, error);
	if (event == NULL)
		return FALSE;
	lf_ui_frame_register_event(frame, event);
	return TRUE;
}

/* lf.ui.unregister_event(name, event) -> whether it was registered */
gboolean
lf_script_ui_unregister_event(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiFrame *frame;
	const gchar *event;

	(void)scripting;
	frame = frame_arg(user_data, "lf.ui.unregister_event", n_args, args, 2, 2, NULL, error);
	if (frame == NULL)
		return FALSE;
	event = lf_script_require_string("lf.ui.unregister_event", args, 1, error);
	if (event == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_frame_unregister_event(frame, event));
	return TRUE;
}

/*
 * lf.ui.fire_event(event, [field, value]...) -> frames run
 * The pairs become the argument bag; a catalogued event is checked
 * against its typed fields (lf_ui_events_validate()), whole numbers
 * declared as double are stored as doubles.
 */
gboolean
lf_script_ui_fire_event(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiManager *ui;
	g_autoptr(LfHookEvent) bag = NULL;
	const gchar *event;
	const gchar *fields;
	guint i;

	(void)scripting;
	if (n_args < 1 || n_args % 2 != 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.fire_event: expected the event name and field/value pairs");
		return FALSE;
	}
	event = lf_script_require_string("lf.ui.fire_event", args, 0, error);
	if (event == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.fire_event", error);
	if (host == NULL)
		return FALSE;
	ui = require_ui(host, "lf.ui.fire_event", error);
	if (ui == NULL)
		return FALSE;

	bag = lf_ui_args_new();
	fields = lf_ui_events_get_fields(event);
	for (i = 1; i + 1 < n_args; i += 2) {
		const gchar *field;
		g_autofree gchar *wanted = NULL;

		field = lf_script_require_string("lf.ui.fire_event", args, i, error);
		if (field == NULL)
			return FALSE;
		/* a declared double gets a double, even from a whole number */
		wanted = fields != NULL ? g_strdup_printf("%s:double", field) : NULL;
		if (wanted != NULL && strstr(fields, wanted) != NULL &&
		    !G_VALUE_HOLDS_STRING(&args[i + 1]) && !G_VALUE_HOLDS_BOOLEAN(&args[i + 1])) {
			gdouble number;

			if (!lf_script_require_number("lf.ui.fire_event", args, i + 1, &number, error))
				return FALSE;
			lf_hook_event_set_double(bag, field, number);
			continue;
		}
		if (G_VALUE_HOLDS_DOUBLE(&args[i + 1]) &&
		    g_value_get_double(&args[i + 1]) == (gdouble)(gint64)g_value_get_double(&args[i + 1])) {
			/* Lua numbers arrive as doubles; whole ones are ints */
			lf_hook_event_set_int(bag, field, (gint64)g_value_get_double(&args[i + 1]));
			continue;
		}
		if (!lf_script_field_set(bag, field, &args[i + 1], error))
			return FALSE;
	}
	if (!lf_ui_events_validate(event, bag, error))
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_ui_manager_fire_event(ui, event, bag));
	return TRUE;
}

/* lf.ui.arg(field) -> a field of the running frame script's arguments */
gboolean
lf_script_ui_arg(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *current;
	const gchar *field;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.ui.arg", n_args, 1, 1, error))
		return FALSE;
	field = lf_script_require_string("lf.ui.arg", args, 0, error);
	if (field == NULL)
		return FALSE;
	current = lf_ui_addon_host_get_current_args();
	if (current == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.arg: only inside a frame script or binding");
		return FALSE;
	}
	return_field(return_value, lf_hook_event_peek_field(current, field));
	return TRUE;
}

/* lf.ui.events() -> the catalogue, comma separated */
gboolean
lf_script_ui_events(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) names = NULL;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.ui.events", n_args, 0, 0, error))
		return FALSE;
	names = lf_ui_events_list();
	return_joined(return_value, names);
	return TRUE;
}

/* =========================================================================
 * Built-in frames
 * ========================================================================= */

/* lf.ui.replace(name, [replacement]) -> true */
gboolean
lf_script_ui_replace(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *name;
	const gchar *replacement;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.replace", n_args, 1, 2, error))
		return FALSE;
	name = lf_script_require_string("lf.ui.replace", args, 0, error);
	if (name == NULL || !optional_string("lf.ui.replace", n_args, args, 1, &replacement, error))
		return FALSE;
	host = require_host(user_data, "lf.ui.replace", error);
	if (host == NULL ||
	    !lf_ui_addon_host_replace_frame(host, name, replacement, LF_SCRIPT_API(user_data)->owner,
	                                    error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.ui.restore(name) -> whether it was replaced */
gboolean
lf_script_ui_restore(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.restore", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.ui.restore", args, 0, error);
	if (name == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.restore", error);
	if (host == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_addon_host_restore_frame(host, name));
	return TRUE;
}

/* lf.ui.replaced(name) -> the replacement's name, true when only hidden, nil */
gboolean
lf_script_ui_replaced(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *name;
	const gchar *replacement;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.replaced", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.ui.replaced", args, 0, error);
	if (name == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.replaced", error);
	if (host == NULL)
		return FALSE;
	if (!lf_ui_addon_host_get_replacement(host, name, &replacement))
		return TRUE;
	if (replacement != NULL)
		lf_script_return_string(return_value, replacement);
	else
		lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* =========================================================================
 * Bindings and frame files
 * ========================================================================= */

/* lf.ui.set_binding(action | "key:K", [function]) */
gboolean
lf_script_ui_set_binding(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *binding;
	const gchar *function;

	(void)scripting;
	(void)return_value;
	if (!lf_script_check_arity("lf.ui.set_binding", n_args, 1, 2, error))
		return FALSE;
	binding = lf_script_require_string("lf.ui.set_binding", args, 0, error);
	if (binding == NULL ||
	    !optional_string("lf.ui.set_binding", n_args, args, 1, &function, error))
		return FALSE;
	host = require_host(user_data, "lf.ui.set_binding", error);
	if (host == NULL)
		return FALSE;
	return lf_ui_addon_host_set_binding(host, binding, LF_SCRIPT_API(user_data)->owner, function,
	                                    error);
}

/* lf.ui.binding(name) -> the bound function or nil */
gboolean
lf_script_ui_binding(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *binding;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.binding", n_args, 1, 1, error))
		return FALSE;
	binding = lf_script_require_string("lf.ui.binding", args, 0, error);
	if (binding == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.binding", error);
	if (host == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_ui_addon_host_get_binding(host, binding, NULL));
	return TRUE;
}

/*
 * lf.ui.load_frames(file) -> true
 * An addon loads one of its own files (relative to its directory, no
 * ".."); other scripts give a path.
 */
gboolean
lf_script_ui_load_frames(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *file;
	const gchar *dir;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	const gchar *owner;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.load_frames", n_args, 1, 1, error))
		return FALSE;
	file = lf_script_require_string("lf.ui.load_frames", args, 0, error);
	if (file == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.load_frames", error);
	if (host == NULL)
		return FALSE;
	owner = LF_SCRIPT_API(user_data)->owner;
	dir = lf_ui_addon_host_get_addon_dir(host, owner);
	if (dir != NULL) {
		if (g_path_is_absolute(file) || strstr(file, "..") != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "lf.ui.load_frames: '%s' must be a path inside the addon", file);
			return FALSE;
		}
		path = g_build_filename(dir, file, NULL);
	} else {
		path = g_strdup(file);
	}
	if (!g_file_get_contents(path, &text, NULL, error) ||
	    !lf_ui_addon_host_load_frames(host, owner, text, file, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* =========================================================================
 * Addons
 * ========================================================================= */

/* lf.ui.addons() -> discovered ids, comma separated */
gboolean
lf_script_ui_addons(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	g_auto(GStrv) ids = NULL;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.ui.addons", n_args, 0, 0, error))
		return FALSE;
	host = require_host(user_data, "lf.ui.addons", error);
	if (host == NULL)
		return FALSE;
	ids = lf_ui_addon_host_list_addons(host);
	return_joined(return_value, ids);
	return TRUE;
}

/* lf.ui.addon_state(id) -> discovered | disabled | loaded | failed */
gboolean
lf_script_ui_addon_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.addon_state", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.ui.addon_state", args, 0, error);
	if (id == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.addon_state", error);
	if (host == NULL)
		return FALSE;
	if (!lf_ui_addon_host_get_addon_info(host, id, NULL, NULL, NULL, NULL))
		return TRUE;
	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_UI_ADDON_STATE, (gint)lf_ui_addon_host_get_state(host, id)));
	return TRUE;
}

/* lf.ui.load_addon(id) -> true (load-on-demand) */
gboolean
lf_script_ui_load_addon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.load_addon", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.ui.load_addon", args, 0, error);
	if (id == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.load_addon", error);
	if (host == NULL || !lf_ui_addon_host_load_addon(host, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.ui.enable_addon(id, enabled) -> true */
gboolean
lf_script_ui_enable_addon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.enable_addon", n_args, 2, 2, error))
		return FALSE;
	id = lf_script_require_string("lf.ui.enable_addon", args, 0, error);
	if (id == NULL)
		return FALSE;
	host = require_host(user_data, "lf.ui.enable_addon", error);
	if (host == NULL ||
	    !lf_ui_addon_host_set_addon_enabled(host, id, bool_arg(args, 1), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* =========================================================================
 * Saved variables
 * ========================================================================= */

/* lf.ui.saved_get(key, [scope]) -> value or nil */
gboolean
lf_script_ui_saved_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	g_autoptr(GVariant) value = NULL;
	LfUiAddonScope scope;
	const gchar *key;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.saved_get", n_args, 1, 2, error))
		return FALSE;
	key = lf_script_require_string("lf.ui.saved_get", args, 0, error);
	if (key == NULL || !scope_arg("lf.ui.saved_get", n_args, args, 1, &scope, error))
		return FALSE;
	host = require_host(user_data, "lf.ui.saved_get", error);
	if (host == NULL)
		return FALSE;
	value = lf_ui_addon_host_get_saved_variable(host, LF_SCRIPT_API(user_data)->owner, scope,
	                                            key);
	return_variant(return_value, value);
	return TRUE;
}

/* lf.ui.saved_set(key, value, [scope]); nil removes */
gboolean
lf_script_ui_saved_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiAddonScope scope;
	GVariant *value;
	const gchar *key;

	(void)scripting;
	(void)return_value;
	if (!lf_script_check_arity("lf.ui.saved_set", n_args, 2, 3, error))
		return FALSE;
	key = lf_script_require_string("lf.ui.saved_set", args, 0, error);
	if (key == NULL || !scope_arg("lf.ui.saved_set", n_args, args, 2, &scope, error))
		return FALSE;
	host = require_host(user_data, "lf.ui.saved_set", error);
	if (host == NULL)
		return FALSE;
	value = NULL;
	if (!arg_missing(n_args, args, 1)) {
		value = value_to_variant(&args[1]);
		if (value == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "lf.ui.saved_set: only strings, numbers and booleans are saved");
			return FALSE;
		}
	}
	return lf_ui_addon_host_set_saved_variable(host, LF_SCRIPT_API(user_data)->owner, scope, key,
	                                           value, error);
}

/* lf.ui.saved_keys([scope]) -> names, comma separated */
gboolean
lf_script_ui_saved_keys(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiAddonHost *host;
	LfUiAddonScope scope;
	g_auto(GStrv) keys = NULL;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.saved_keys", n_args, 0, 1, error) ||
	    !scope_arg("lf.ui.saved_keys", n_args, args, 0, &scope, error))
		return FALSE;
	host = require_host(user_data, "lf.ui.saved_keys", error);
	if (host == NULL)
		return FALSE;
	keys = lf_ui_addon_host_list_saved_variables(host, LF_SCRIPT_API(user_data)->owner, scope);
	return_joined(return_value, keys);
	return TRUE;
}

/* =========================================================================
 * Game queries
 * ========================================================================= */

/* the session's player entity */
static LfEntity *
require_player(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no player", name);
		return NULL;
	}
	return LF_ENTITY(player);
}

/* the player's item with uid argument @index */
static LfItem *
require_item(
	LfEntity      *player,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfItem *item;
	guint64 uid;

	if (!lf_script_require_load_id(name, args, index, &uid, error))
		return NULL;
	item = lf_item_collection_find(lf_entity_get_items(player), uid);
	if (item == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: the player carries no item %" G_GUINT64_FORMAT, name, uid);
	return item;
}

/* inventory-changed for an equip change made by an addon */
static void
emit_changed(
	gpointer     user_data,
	LfEntity    *player,
	const gchar *reason,
	LfItem      *item
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_subject(event, G_OBJECT(player));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(player));
	lf_hook_event_set_string(event, "reason", reason);
	lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_bus_emit(LF_SCRIPT_API(user_data)->hooks, event);
}

/*
 * lf.ui.player(field) -> value
 * Fields: name, race, class, level, health, max-health, fatigue,
 * max-fatigue, magicka, max-magicka, gold, dead, weapon-ready, space,
 * location, region, map-x, map-y.
 */
gboolean
lf_script_ui_player(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfEntity *player;
	LfWorld *world;
	LfLocation *location;
	const gchar *field;
	LfCareer *career;
	gint map_x;
	gint map_y;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.player", n_args, 1, 1, error))
		return FALSE;
	field = lf_script_require_string("lf.ui.player", args, 0, error);
	if (field == NULL)
		return FALSE;
	player = require_player(user_data, "lf.ui.player", error);
	if (player == NULL)
		return FALSE;
	session = LF_SCRIPT_API(user_data)->session;
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;

	if (g_strcmp0(field, "name") == 0)
		lf_script_return_string(return_value, lf_entity_get_name(player));
	else if (g_strcmp0(field, "race") == 0)
		lf_script_return_string(return_value,
			lf_enum_to_nick(LF_TYPE_RACE, (gint)lf_player_get_race(LF_PLAYER(player))));
	else if (g_strcmp0(field, "class") == 0) {
		career = lf_entity_get_career(player);
		lf_script_return_string(return_value, career != NULL ? career->name : NULL);
	} else if (g_strcmp0(field, "level") == 0)
		lf_script_return_int(return_value, lf_entity_get_level(player));
	else if (g_strcmp0(field, "health") == 0)
		lf_script_return_int(return_value, lf_entity_get_health(player));
	else if (g_strcmp0(field, "max-health") == 0)
		lf_script_return_int(return_value, lf_entity_get_max_health(player));
	else if (g_strcmp0(field, "fatigue") == 0)
		lf_script_return_int(return_value, lf_entity_get_fatigue(player));
	else if (g_strcmp0(field, "max-fatigue") == 0)
		lf_script_return_int(return_value, lf_entity_get_max_fatigue(player));
	else if (g_strcmp0(field, "magicka") == 0)
		lf_script_return_int(return_value, lf_entity_get_magicka(player));
	else if (g_strcmp0(field, "max-magicka") == 0)
		lf_script_return_int(return_value, lf_entity_get_max_magicka(player));
	else if (g_strcmp0(field, "gold") == 0)
		lf_script_return_int(return_value, lf_entity_get_gold(player));
	else if (g_strcmp0(field, "dead") == 0)
		lf_script_return_boolean(return_value, lf_entity_is_dead(player));
	else if (g_strcmp0(field, "weapon-ready") == 0)
		lf_script_return_boolean(return_value, lf_player_is_weapon_ready(LF_PLAYER(player)));
	else if (g_strcmp0(field, "space") == 0)
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_SPACE,
			(gint)(world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE)));
	else if (g_strcmp0(field, "location") == 0)
		lf_script_return_string(return_value,
		                        location != NULL ? lf_location_get_name(location) : NULL);
	else if (g_strcmp0(field, "region") == 0)
		lf_script_return_string(return_value,
		                        location != NULL ? lf_location_get_region_name(location) : NULL);
	else if (g_strcmp0(field, "map-x") == 0 || g_strcmp0(field, "map-y") == 0) {
		map_x = 0;
		map_y = 0;
		if (world != NULL)
			lf_world_get_map_pixel(world, &map_x, &map_y);
		lf_script_return_int(return_value, g_strcmp0(field, "map-x") == 0 ? map_x : map_y);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.player: unknown field '%s' (name, race, class, level, health, "
		            "max-health, fatigue, max-fatigue, magicka, max-magicka, gold, dead, "
		            "weapon-ready, space, location, region, map-x, map-y)", field);
		return FALSE;
	}
	return TRUE;
}

/* lf.ui.inventory() -> stacks the player carries */
gboolean
lf_script_ui_inventory(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.ui.inventory", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.ui.inventory", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     (gint64)lf_item_collection_get_count(lf_entity_get_items(player)));
	return TRUE;
}

/*
 * lf.ui.inventory_item(index, field) -> value
 * Fields: uid, name, group, group-index, condition, max-condition,
 * stack, weight, value, equipped, slot.
 */
gboolean
lf_script_ui_inventory_item(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItemCollection *items;
	LfItem *item;
	LfEquipSlot slot;
	const gchar *field;
	gint64 index;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.inventory_item", n_args, 2, 2, error))
		return FALSE;
	field = lf_script_require_string("lf.ui.inventory_item", args, 1, error);
	if (field == NULL)
		return FALSE;
	player = require_player(user_data, "lf.ui.inventory_item", error);
	if (player == NULL)
		return FALSE;
	items = lf_entity_get_items(player);
	if (!lf_script_value_get_int64(&args[0], &index) || index < 0 ||
	    index >= (gint64)lf_item_collection_get_count(items)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.inventory_item: index must be 0..%u",
		            lf_item_collection_get_count(items) > 0
		            ? lf_item_collection_get_count(items) - 1 : 0);
		return FALSE;
	}
	item = lf_item_collection_get_item(items, (guint)index);
	slot = lf_equip_table_get_slot(lf_entity_get_equipment(player), item);

	if (g_strcmp0(field, "uid") == 0)
		lf_script_return_load_id(return_value, lf_item_get_uid(item));
	else if (g_strcmp0(field, "name") == 0)
		g_value_take_string(g_value_init(return_value, G_TYPE_STRING), lf_item_get_name(item));
	else if (g_strcmp0(field, "group") == 0)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_ITEM_GROUP, (gint)lf_item_get_group(item)));
	else if (g_strcmp0(field, "group-index") == 0)
		lf_script_return_int(return_value, lf_item_get_group_index(item));
	else if (g_strcmp0(field, "condition") == 0)
		lf_script_return_int(return_value, lf_item_get_condition(item));
	else if (g_strcmp0(field, "max-condition") == 0)
		lf_script_return_int(return_value, lf_item_get_max_condition(item));
	else if (g_strcmp0(field, "stack") == 0)
		lf_script_return_int(return_value, lf_item_get_stack_count(item));
	else if (g_strcmp0(field, "weight") == 0)
		lf_script_return_double(return_value, (gdouble)lf_item_get_weight(item));
	else if (g_strcmp0(field, "value") == 0)
		lf_script_return_int(return_value, lf_item_get_value(item));
	else if (g_strcmp0(field, "equipped") == 0)
		lf_script_return_boolean(return_value, slot != LF_EQUIP_SLOT_NONE);
	else if (g_strcmp0(field, "slot") == 0) {
		if (slot != LF_EQUIP_SLOT_NONE)
			lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)slot));
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.inventory_item: unknown field '%s' (uid, name, group, group-index, "
		            "condition, max-condition, stack, weight, value, equipped, slot)", field);
		return FALSE;
	}
	return TRUE;
}

/* lf.ui.quests() -> 0 until the quest machine (M7) */
gboolean
lf_script_ui_quests(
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
	if (!lf_script_check_arity("lf.ui.quests", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_int(return_value, 0);
	return TRUE;
}

/* lf.ui.equip(uid) -> slot nick, nil when it cannot be worn */
gboolean
lf_script_ui_equip(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	LfEquipSlot slot;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.equip", n_args, 1, 1, error))
		return FALSE;
	player = require_player(user_data, "lf.ui.equip", error);
	if (player == NULL)
		return FALSE;
	item = require_item(player, "lf.ui.equip", args, 0, error);
	if (item == NULL)
		return FALSE;
	slot = lf_equip_table_equip(lf_entity_get_equipment(player), item, NULL);
	if (slot == LF_EQUIP_SLOT_NONE)
		return TRUE;
	emit_changed(user_data, player, "equip", item);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)slot));
	return TRUE;
}

/* lf.ui.unequip(uid) -> whether it was worn */
gboolean
lf_script_ui_unequip(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	gboolean done;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.unequip", n_args, 1, 1, error))
		return FALSE;
	player = require_player(user_data, "lf.ui.unequip", error);
	if (player == NULL)
		return FALSE;
	item = require_item(player, "lf.ui.unequip", args, 0, error);
	if (item == NULL)
		return FALSE;
	done = lf_equip_table_unequip(lf_entity_get_equipment(player), item);
	if (done)
		emit_changed(user_data, player, "unequip", item);
	lf_script_return_boolean(return_value, done);
	return TRUE;
}

/*
 * lf.ui.use_item(uid) -> "drink" | "use" | "read" | "equip" | "unequip"
 * The inventory window's use (DFU DaggerfallInventoryWindow.UseItem):
 * a potion is drunk (lf_potion_drink(), one bottle less), an item with a
 * "used" power runs it (lf_enchant_use_item()), a wearable item toggles
 * (classic's use on armour and weapons), a quest item shows its "used"
 * message (a letter is read).  Anything else cannot be used, as the
 * window says ("You cannot use this item."): LF_ERROR_NOT_ALLOWED.  A
 * refusal of the drink or the power (no charges, silence) raises
 * LF_ERROR_NOT_ALLOWED with the game's reason.
 */
gboolean
lf_script_ui_use_item(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) keep = NULL;
	g_autoptr(GError) refused = NULL;
	LfSession *session;
	LfEntity *player;
	LfItem *item;
	LfEquipTable *equipment;
	LfEffectManager *effects;
	LfItemCollection *items;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.use_item", n_args, 1, 1, error))
		return FALSE;
	player = require_player(user_data, "lf.ui.use_item", error);
	if (player == NULL)
		return FALSE;
	item = require_item(player, "lf.ui.use_item", args, 0, error);
	if (item == NULL)
		return FALSE;
	/* drinking may remove the last bottle: keep it alive for the call */
	keep = (LfItem *)g_object_ref(item);
	effects = lf_entity_get_effects(player);
	items = lf_entity_get_items(player);

	/* --- potions (a recipe sheet is a misc item, read, not drunk) --- */
	if (lf_item_get_potion_recipe(keep) != 0 &&
	    lf_item_get_group(keep) == LF_ITEM_GROUP_USELESS_ITEMS1) {
		if (!lf_potion_drink(effects, keep, items, &refused)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.ui.use_item: %s",
			            refused->message);
			return FALSE;
		}
		emit_changed(user_data, player, "use", keep);
		lf_script_return_string(return_value, "drink");
		return TRUE;
	}

	/* --- magic items with a "used" power --- */
	if (effects != NULL && lf_enchant_is_usable(keep, lf_effect_manager_get_registry(effects))) {
		if (!lf_enchant_use_item(effects, keep, items, &refused)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.ui.use_item: %s",
			            refused->message);
			return FALSE;
		}
		emit_changed(user_data, player, "use", keep);
		lf_script_return_string(return_value, "use");
		return TRUE;
	}

	/* --- wearables toggle --- */
	if (lf_item_get_equip_slot(keep) != LF_EQUIP_SLOT_NONE) {
		equipment = lf_entity_get_equipment(player);
		if (lf_equip_table_get_slot(equipment, keep) != LF_EQUIP_SLOT_NONE) {
			lf_equip_table_unequip(equipment, keep);
			emit_changed(user_data, player, "unequip", keep);
			lf_script_return_string(return_value, "unequip");
			return TRUE;
		}
		if (lf_equip_table_equip(equipment, keep, NULL) == LF_EQUIP_SLOT_NONE) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "lf.ui.use_item: the item cannot be worn");
			return FALSE;
		}
		emit_changed(user_data, player, "equip", keep);
		lf_script_return_string(return_value, "equip");
		return TRUE;
	}

	/* --- quest items: a letter shows its "used" message (U6.7) --- */
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.ui.use_item", NULL);
	if (session != NULL && lf_session_get_quest_world(session) != NULL &&
	    lf_quest_session_world_use_item(lf_session_get_quest_world(session), keep)) {
		emit_changed(user_data, player, "use", keep);
		lf_script_return_string(return_value, "read");
		return TRUE;
	}

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.ui.use_item: %s items cannot be used",
	            lf_enum_to_nick(LF_TYPE_ITEM_GROUP, (gint)lf_item_get_group(keep)));
	return FALSE;
}

/*
 * lf.ui.cast(spell) -> bool
 * The spellbook window's pick and the attack that follows it: the
 * player's spellbook spell (a name, case-insensitive, or a zero-based
 * index) becomes the ready spell (lf_effect_manager_set_ready_spell(); a
 * lycanthrope's shape spell costs nothing, as in the spellbook) and is
 * cast at once (lf_effect_manager_cast_ready_spell(): the hand
 * animation plays and the spell leaves on its release frame).  Returns
 * false when the game refused (spell points, silence, a spell-cast
 * veto, the hand still casting the last spell), the reason logged; an
 * unknown spell raises LF_ERROR_NOT_FOUND.
 */
gboolean
lf_script_ui_cast(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfEffectBundleSettings *spell;
	LfEffectManager *effects;
	LfSpellbook *book;
	LfSession *session;
	LfEntity *player;
	const gchar *name;
	gint64 index;
	gint found;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.cast", n_args, 1, 1, error))
		return FALSE;
	player = require_player(user_data, "lf.ui.cast", error);
	if (player == NULL)
		return FALSE;
	book = lf_entity_get_spellbook(player);
	effects = lf_entity_get_effects(player);

	/* --- the spell: a name or an index of the spellbook --- */
	spell = NULL;
	name = lf_script_value_get_string(&args[0]);
	if (name != NULL) {
		found = book != NULL ? lf_spellbook_find(book, name) : -1;
		spell = found >= 0 ? lf_spellbook_get_spell(book, (guint)found) : NULL;
	} else if (lf_script_value_get_int64(&args[0], &index) && index >= 0) {
		spell = book != NULL ? lf_spellbook_get_spell(book, (guint)index) : NULL;
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.ui.cast: expected a spell name or index");
		return FALSE;
	}
	if (spell == NULL || effects == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.ui.cast: the spellbook has no such spell");
		return FALSE;
	}

	/* --- one cast at a time: the hand's animation must end first --- */
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.ui.cast", error);
	if (session == NULL)
		return FALSE;
	if (lf_session_get_spell_cast(session) != NULL &&
	    lf_spell_cast_is_casting(lf_session_get_spell_cast(session))) {
		g_message("lf.ui.cast: a cast is in progress");
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}

	/* --- ready it, then cast it as the attack would --- */
	if (!lf_effect_manager_set_ready_spell(effects, spell,
	                                       g_strcmp0(spell->tag, LF_UI_MAGIC_TAG_LYCANTHROPE) == 0,
	                                       &refused)) {
		g_message("lf.ui.cast: %s", refused->message);
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	if (!lf_effect_manager_cast_ready_spell(effects, &refused)) {
		/* a refused cast leaves nothing readied behind the addon's back */
		lf_effect_manager_abort_ready_spell(effects);
		g_message("lf.ui.cast: %s", refused->message);
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}
