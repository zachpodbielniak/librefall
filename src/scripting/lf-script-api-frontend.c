/*
 * lf-script-api-frontend.c - lf.frontend.*: the windowed front end
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4, U4.7), bound as the nested
 * table lf.frontend and as the flat names lf_frontend_*.  Everything acts
 * on the LfFrontEnd of the running LfGame (lf_game_get_front_end()):
 *
 *   stage() -> "intro" | "title" | "chargen" | "game"
 *   new_game() -> true            the title menu's New Game
 *   load(slot) -> true            the title menu's Load
 *   title() -> true               back to the title (not once the game runs)
 *   skip_video() -> bool          ends the intro (the title follows);
 *                                 true when the intro was playing
 *
 * A run without a front end (headless --no-window, --load, a viewer)
 * raises a script error from every function, so scripts can pcall()
 * them to find out.
 *
 * M8 (U8.6) adds the full main menu (these need the front end too):
 *
 *   menu_style() -> "full" | "classic";  set_menu_style(nick) -> true
 *   activate(item) -> true        an entry of the menu (LfMainMenuItem nick)
 *   available(item) -> bool
 *   continue_slot() -> string|nil the slot Continue loads
 *   continue_game() -> true       Continue
 *
 * and, without a front end, profiles, tutorials, graphics presets, the
 * features pane, screenshots and the front-end pages:
 *
 *   profile() -> name             the active profile
 *   profiles() -> "a,b"           lf_profile_list()
 *   profile_valid(name) -> bool;  profile_create(name) -> true;
 *   profile_delete(name) -> true; profile_switch(name) -> true (restart)
 *   profile_dir("config"|"data"|"saves"|"screenshots") -> path
 *   tutorials() -> "a,b";  tutorial_seen(id) -> bool;  tutorial_trigger(id),
 *   tutorial_show(id) -> bool;  tutorial_pending() -> id|nil;
 *   tutorial_page() -> text|nil;  tutorial_next() -> bool;
 *   tutorial_close() -> true;  tutorial_reset() -> true;
 *   tutorials_enabled() -> bool
 *   graphics_preset() -> nick;  set_graphics_preset(nick) -> true
 *   features() -> "key,key";  feature(key) -> bool;
 *   set_feature(key, bool [, save]) -> true
 *   screenshots() -> "path,path" (newest first);  screenshot() -> path
 *   thumbnail(slot) -> path|nil   the slot's thumbnail when it was written
 *   page_rows(kind) -> int;  page_row(kind, i) -> "text\tvalue";
 *   page_select(kind, key) -> bool;  page_selected(kind) -> key|nil;
 *   page_details(kind) -> text|nil;  page_status(kind) -> text|nil;
 *   page_action(kind, n) -> label|nil;  page_press(kind, n) -> bool
 *   (kind: "profiles", "mods", "tutorials", "gallery", "features")
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the game's front end, or LF_ERROR_UNSUPPORTED without one */
static LfFrontEnd *
require_front_end(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfFrontEnd *front_end;
	LfGame *game;

	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	front_end = lf_game_get_front_end(game);
	if (front_end == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: this run has no front end (headless, --load or a viewer)", name);
	return front_end;
}

/* lf.frontend.stage() -> nick */
static gboolean
host_frontend_stage(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.stage", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.stage", error);
	if (front_end == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_FRONT_END_STAGE,
	                                        (gint)lf_front_end_get_stage(front_end)));
	return TRUE;
}

/* lf.frontend.new_game() -> true */
static gboolean
host_frontend_new_game(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.new_game", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.new_game", error);
	if (front_end == NULL || !lf_front_end_new_game(front_end, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.frontend.load(slot) -> true */
static gboolean
host_frontend_load(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;
	const gchar *slot;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.load", n_args, 1, 1, error))
		return FALSE;
	slot = lf_script_require_string("lf.frontend.load", args, 0, error);
	if (slot == NULL)
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.load", error);
	if (front_end == NULL || !lf_front_end_load_game(front_end, slot, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.frontend.title() -> true; an error once the game runs */
static gboolean
host_frontend_title(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.title", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.title", error);
	if (front_end == NULL)
		return FALSE;
	if (lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_GAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "lf.frontend.title: the game runs already");
		return FALSE;
	}
	if (lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_INTRO)
		lf_front_end_intro_finished(front_end);
	else
		lf_front_end_return_to_title(front_end);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.frontend.skip_video() -> true when the intro was playing */
static gboolean
host_frontend_skip_video(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;
	gboolean playing;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.skip_video", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.skip_video", error);
	if (front_end == NULL)
		return FALSE;
	playing = lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_INTRO;
	lf_front_end_intro_finished(front_end);
	lf_script_return_boolean(return_value, playing);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* M8 (U8.6)                                                            */
/* ------------------------------------------------------------------ */

/* the boilerplate every host function of this part shares */
#define FE_HOST(fn) \
static gboolean \
fn( \
	LrgScripting  *scripting, \
	guint          n_args, \
	const GValue  *args, \
	GValue        *return_value, \
	gpointer       user_data, \
	GError       **error \
)

/* a required string argument after the arity check */
static const gchar *
arg_string(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          min_args,
	guint          max_args,
	guint          index,
	GError       **error
){
	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	return lf_script_require_string(name, args, index, error);
}

static void
return_joined(
	GValue      *out,
	gchar      **items,
	const gchar *separator
){
	g_autofree gchar *text = NULL;

	text = g_strjoinv(separator, items);
	lf_script_return_string(out, text);
}

/* the session's tutorials, or an error */
static LfTutorials *
require_tutorials(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfTutorials *tutorials;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	tutorials = lf_tutorials_get_for_session(session);
	if (tutorials == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no tutorials", name);
	return tutorials;
}

/* a page's window kind from its nick, or an error */
static gboolean
require_page(
	gpointer         user_data,
	const gchar     *name,
	const GValue    *args,
	LfUiManager    **out_ui,
	LfUiWindowKind  *out_kind,
	GError         **error
){
	const gchar *nick;
	LfGame *game;
	gint kind;

	nick = lf_script_require_string(name, args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_UI_WINDOW_KIND, nick, &kind) || kind < (gint)LF_UI_WINDOW_KIND_PROFILES ||
	    kind > (gint)LF_UI_WINDOW_KIND_FEATURES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: '%s' is no front-end page (profiles, mods, tutorials, gallery, features)", name, nick);
		return FALSE;
	}
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return FALSE;
	*out_ui = lf_game_get_ui(game);
	if (*out_ui == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the window has no UI", name);
		return FALSE;
	}
	*out_kind = (LfUiWindowKind)kind;
	return TRUE;
}

/* --- the menu --- */

FE_HOST(host_frontend_menu_style)
{
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.menu_style", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.menu_style", error);
	if (front_end == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_MAIN_MENU_STYLE,
	                                                      (gint)lf_front_end_get_menu_style(front_end)));
	return TRUE;
}

FE_HOST(host_frontend_set_menu_style)
{
	LfFrontEnd *front_end;
	const gchar *nick;
	gint style;

	(void)scripting;
	nick = arg_string("lf.frontend.set_menu_style", n_args, args, 1, 1, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_MAIN_MENU_STYLE, nick, &style)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.frontend.set_menu_style: '%s' (full, classic)",
		            nick);
		return FALSE;
	}
	front_end = require_front_end(user_data, "lf.frontend.set_menu_style", error);
	if (front_end == NULL)
		return FALSE;
	lf_front_end_set_menu_style(front_end, (LfMainMenuStyle)style);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* the menu entry named by argument 0 */
static gboolean
require_item(
	const gchar     *name,
	guint            n_args,
	const GValue    *args,
	LfMainMenuItem  *out,
	GError         **error
){
	const gchar *nick;
	gint item;

	nick = arg_string(name, n_args, args, 1, 1, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_MAIN_MENU_ITEM, nick, &item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' is no menu entry", name, nick);
		return FALSE;
	}
	*out = (LfMainMenuItem)item;
	return TRUE;
}

FE_HOST(host_frontend_activate)
{
	LfFrontEnd *front_end;
	LfMainMenuItem item;

	(void)scripting;
	if (!require_item("lf.frontend.activate", n_args, args, &item, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.activate", error);
	if (front_end == NULL || !lf_front_end_activate(front_end, item, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_available)
{
	LfFrontEnd *front_end;
	LfMainMenuItem item;

	(void)scripting;
	if (!require_item("lf.frontend.available", n_args, args, &item, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.available", error);
	if (front_end == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_front_end_item_is_available(front_end, item));
	return TRUE;
}

FE_HOST(host_frontend_continue_slot)
{
	g_autoptr(LfSaveSlotInfo) slot = NULL;
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.continue_slot", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.continue_slot", error);
	if (front_end == NULL)
		return FALSE;
	slot = lf_front_end_get_continue_slot(front_end);
	lf_script_return_string(return_value, slot != NULL ? slot->slot : NULL);
	return TRUE;
}

FE_HOST(host_frontend_continue_game)
{
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.continue_game", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.continue_game", error);
	if (front_end == NULL || !lf_front_end_continue(front_end, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- profiles --- */

FE_HOST(host_frontend_profile)
{
	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.frontend.profile", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_string(return_value, lf_profile_get_name(lf_profile_get_active()));
	return TRUE;
}

FE_HOST(host_frontend_profiles)
{
	g_auto(GStrv) names = NULL;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.frontend.profiles", n_args, 0, 0, error))
		return FALSE;
	names = lf_profile_list();
	return_joined(return_value, names, ",");
	return TRUE;
}

FE_HOST(host_frontend_profile_valid)
{
	const gchar *name;

	(void)scripting;
	(void)user_data;
	name = arg_string("lf.frontend.profile_valid", n_args, args, 1, 1, 0, error);
	if (name == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_profile_name_is_valid(name, NULL));
	return TRUE;
}

FE_HOST(host_frontend_profile_create)
{
	g_autoptr(LfProfile) profile = NULL;
	const gchar *name;

	(void)scripting;
	(void)user_data;
	name = arg_string("lf.frontend.profile_create", n_args, args, 1, 1, 0, error);
	if (name == NULL)
		return FALSE;
	profile = lf_profile_create(name, error);
	if (profile == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_profile_delete)
{
	const gchar *name;

	(void)scripting;
	(void)user_data;
	name = arg_string("lf.frontend.profile_delete", n_args, args, 1, 1, 0, error);
	if (name == NULL || !lf_profile_delete(name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_profile_switch)
{
	const gchar *name;

	(void)scripting;
	(void)user_data;
	name = arg_string("lf.frontend.profile_switch", n_args, args, 1, 1, 0, error);
	if (name == NULL || !lf_profile_request_switch(name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_profile_dir)
{
	g_autofree gchar *path = NULL;
	LfProfile *profile;
	const gchar *which;

	(void)scripting;
	(void)user_data;
	which = arg_string("lf.frontend.profile_dir", n_args, args, 1, 1, 0, error);
	if (which == NULL)
		return FALSE;
	profile = lf_profile_get_active();
	if (g_strcmp0(which, "config") == 0)
		path = g_strdup(lf_profile_get_config_dir(profile));
	else if (g_strcmp0(which, "data") == 0)
		path = g_strdup(lf_profile_get_data_dir(profile));
	else if (g_strcmp0(which, "saves") == 0)
		path = lf_profile_get_saves_dir(profile);
	else if (g_strcmp0(which, "screenshots") == 0)
		path = lf_profile_get_screenshots_dir(profile);
	if (path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.frontend.profile_dir: '%s' (config, data, saves, screenshots)", which);
		return FALSE;
	}
	lf_script_return_string(return_value, path);
	return TRUE;
}

/* --- tutorials --- */

FE_HOST(host_frontend_tutorials)
{
	g_auto(GStrv) ids = NULL;
	LfTutorials *tutorials;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.tutorials", n_args, 0, 0, error))
		return FALSE;
	tutorials = require_tutorials(user_data, "lf.frontend.tutorials", error);
	if (tutorials == NULL)
		return FALSE;
	ids = lf_tutorials_list(tutorials);
	return_joined(return_value, ids, ",");
	return TRUE;
}

FE_HOST(host_frontend_tutorial_seen)
{
	LfTutorials *tutorials;
	const gchar *id;

	(void)scripting;
	id = arg_string("lf.frontend.tutorial_seen", n_args, args, 1, 1, 0, error);
	tutorials = id != NULL ? require_tutorials(user_data, "lf.frontend.tutorial_seen", error) : NULL;
	if (tutorials == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_tutorials_is_seen(tutorials, id));
	return TRUE;
}

FE_HOST(host_frontend_tutorial_trigger)
{
	LfTutorials *tutorials;
	const gchar *id;

	(void)scripting;
	id = arg_string("lf.frontend.tutorial_trigger", n_args, args, 1, 1, 0, error);
	tutorials = id != NULL ? require_tutorials(user_data, "lf.frontend.tutorial_trigger", error) : NULL;
	if (tutorials == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_tutorials_trigger(tutorials, id));
	return TRUE;
}

FE_HOST(host_frontend_tutorial_show)
{
	LfTutorials *tutorials;
	const gchar *id;

	(void)scripting;
	id = arg_string("lf.frontend.tutorial_show", n_args, args, 1, 1, 0, error);
	tutorials = id != NULL ? require_tutorials(user_data, "lf.frontend.tutorial_show", error) : NULL;
	if (tutorials == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_tutorials_show(tutorials, id));
	return TRUE;
}

FE_HOST(host_frontend_tutorial_pending)
{
	LfTutorials *tutorials;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.tutorial_pending", n_args, 0, 0, error))
		return FALSE;
	tutorials = require_tutorials(user_data, "lf.frontend.tutorial_pending", error);
	if (tutorials == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_tutorials_get_pending(tutorials));
	return TRUE;
}

FE_HOST(host_frontend_tutorial_page)
{
	LfTutorials *tutorials;
	const gchar *id;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.tutorial_page", n_args, 0, 0, error))
		return FALSE;
	tutorials = require_tutorials(user_data, "lf.frontend.tutorial_page", error);
	if (tutorials == NULL)
		return FALSE;
	id = lf_tutorials_get_pending(tutorials);
	lf_script_return_string(return_value, id != NULL ?
	                        lf_tutorials_get_page(tutorials, id, lf_tutorials_get_current_page(tutorials)) : NULL);
	return TRUE;
}

FE_HOST(host_frontend_tutorial_next)
{
	LfTutorials *tutorials;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.tutorial_next", n_args, 0, 0, error))
		return FALSE;
	tutorials = require_tutorials(user_data, "lf.frontend.tutorial_next", error);
	if (tutorials == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_tutorials_next_page(tutorials));
	return TRUE;
}

FE_HOST(host_frontend_tutorial_close)
{
	LfTutorials *tutorials;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.tutorial_close", n_args, 0, 0, error))
		return FALSE;
	tutorials = require_tutorials(user_data, "lf.frontend.tutorial_close", error);
	if (tutorials == NULL)
		return FALSE;
	lf_tutorials_close(tutorials);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_tutorial_reset)
{
	LfTutorials *tutorials;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.tutorial_reset", n_args, 0, 0, error))
		return FALSE;
	tutorials = require_tutorials(user_data, "lf.frontend.tutorial_reset", error);
	if (tutorials == NULL)
		return FALSE;
	lf_tutorials_reset(tutorials);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_tutorials_enabled)
{
	LfTutorials *tutorials;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.tutorials_enabled", n_args, 0, 0, error))
		return FALSE;
	tutorials = require_tutorials(user_data, "lf.frontend.tutorials_enabled", error);
	if (tutorials == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_tutorials_is_enabled(tutorials));
	return TRUE;
}

/* --- graphics presets, features, screenshots --- */

FE_HOST(host_frontend_graphics_preset)
{
	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.graphics_preset", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_GRAPHICS_PRESET,
	                                        (gint)lf_graphics_preset_detect(LF_SCRIPT_API(user_data)->config)));
	return TRUE;
}

FE_HOST(host_frontend_set_graphics_preset)
{
	const gchar *nick;
	gint preset;

	(void)scripting;
	nick = arg_string("lf.frontend.set_graphics_preset", n_args, args, 1, 1, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_GRAPHICS_PRESET, nick, &preset) || preset == (gint)LF_GRAPHICS_PRESET_CUSTOM) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.frontend.set_graphics_preset: '%s' (low, medium, high, ultra)", nick);
		return FALSE;
	}
	lf_graphics_preset_apply(LF_SCRIPT_API(user_data)->config, (LfGraphicsPreset)preset);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_features)
{
	g_autoptr(GPtrArray) rows = NULL;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.features", n_args, 0, 0, error))
		return FALSE;
	rows = lf_feature_list_collect(LF_SCRIPT_API(user_data)->config);
	text = g_string_new(NULL);
	for (i = 0; i < rows->len; i++)
		g_string_append_printf(text, "%s%s", i > 0 ? "," : "",
		                       ((const LfFeatureRow *)g_ptr_array_index(rows, i))->key);
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_feature)
{
	const gchar *key;

	(void)scripting;
	key = arg_string("lf.frontend.feature", n_args, args, 1, 1, 0, error);
	if (key == NULL)
		return FALSE;
	if (!lf_feature_list_is_known(key)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.frontend.feature: unknown row '%s'", key);
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_feature_list_get(LF_SCRIPT_API(user_data)->config, key));
	return TRUE;
}

FE_HOST(host_frontend_set_feature)
{
	const gchar *keys[2];
	const gchar *key;
	LfConfig *config;

	(void)scripting;
	key = arg_string("lf.frontend.set_feature", n_args, args, 2, 3, 0, error);
	if (key == NULL)
		return FALSE;
	config = LF_SCRIPT_API(user_data)->config;
	if (!lf_feature_list_set(config, key, lf_script_value_is_truthy(&args[1]))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.frontend.set_feature: unknown row '%s'", key);
		return FALSE;
	}
	keys[0] = key;
	keys[1] = NULL;
	if (n_args > 2 && lf_script_value_is_truthy(&args[2]) && !lf_feature_list_save(config, keys, NULL, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

FE_HOST(host_frontend_screenshots)
{
	g_autoptr(GPtrArray) shots = NULL;
	g_autofree gchar *dir = NULL;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.frontend.screenshots", n_args, 0, 0, error))
		return FALSE;
	dir = lf_screenshots_get_dir();
	shots = lf_screenshots_list(dir);
	g_ptr_array_add(shots, NULL);
	return_joined(return_value, (gchar **)shots->pdata, ",");
	return TRUE;
}

FE_HOST(host_frontend_screenshot)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LfGame *game;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.screenshot", n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.frontend.screenshot", error);
	if (game == NULL)
		return FALSE;
	/* the screenshot action's file name, written by the next drawn frame */
	dir = lf_screenshots_get_dir();
	path = lf_screenshots_new_path(dir, NULL);
	lf_game_request_screenshot(game, path);
	lf_script_return_string(return_value, path);
	return TRUE;
}

FE_HOST(host_frontend_thumbnail)
{
	g_autofree gchar *path = NULL;
	LfSession *session;
	LfSaveGame *save;
	const gchar *slot;

	(void)scripting;
	slot = arg_string("lf.frontend.thumbnail", n_args, args, 1, 1, 0, error);
	if (slot == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.frontend.thumbnail", error);
	if (session == NULL)
		return FALSE;
	save = lf_session_get_save_game(session);
	if (save == NULL || !lf_save_game_is_valid_slot_name(slot)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.frontend.thumbnail: no slot '%s'", slot);
		return FALSE;
	}
	path = lf_save_thumbnail_path(lf_save_game_get_directory(save), slot);
	lf_script_return_string(return_value, g_file_test(path, G_FILE_TEST_IS_REGULAR) ? path : NULL);
	return TRUE;
}

/* --- the pages --- */

FE_HOST(host_frontend_page_rows)
{
	LfUiManager *ui;
	LfUiWindowKind kind;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.page_rows", n_args, 1, 1, error) ||
	    !require_page(user_data, "lf.frontend.page_rows", args, &ui, &kind, error))
		return FALSE;
	lf_ui_frontend_window_refresh(ui, kind);
	lf_script_return_int(return_value, lf_ui_frontend_window_get_row_count(ui, kind));
	return TRUE;
}

FE_HOST(host_frontend_page_row)
{
	LfUiManager *ui;
	LfUiWindowKind kind;
	gdouble index;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.page_row", n_args, 2, 2, error) ||
	    !require_page(user_data, "lf.frontend.page_row", args, &ui, &kind, error) ||
	    !lf_script_require_number("lf.frontend.page_row", args, 1, &index, error))
		return FALSE;
	lf_script_return_string(return_value, index >= 0.0 ? lf_ui_frontend_window_get_row_text(ui, kind, (guint)index) :
	                        NULL);
	return TRUE;
}

FE_HOST(host_frontend_page_select)
{
	LfUiManager *ui;
	LfUiWindowKind kind;
	const gchar *key;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.page_select", n_args, 2, 2, error) ||
	    !require_page(user_data, "lf.frontend.page_select", args, &ui, &kind, error))
		return FALSE;
	key = lf_script_require_string("lf.frontend.page_select", args, 1, error);
	if (key == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_frontend_window_select(ui, kind, key));
	return TRUE;
}

FE_HOST(host_frontend_page_selected)
{
	LfUiManager *ui;
	LfUiWindowKind kind;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.page_selected", n_args, 1, 1, error) ||
	    !require_page(user_data, "lf.frontend.page_selected", args, &ui, &kind, error))
		return FALSE;
	lf_script_return_string(return_value, lf_ui_frontend_window_get_selected(ui, kind));
	return TRUE;
}

FE_HOST(host_frontend_page_details)
{
	LfUiManager *ui;
	LfUiWindowKind kind;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.page_details", n_args, 1, 1, error) ||
	    !require_page(user_data, "lf.frontend.page_details", args, &ui, &kind, error))
		return FALSE;
	lf_script_return_string(return_value, lf_ui_frontend_window_get_details(ui, kind));
	return TRUE;
}

FE_HOST(host_frontend_page_status)
{
	LfUiManager *ui;
	LfUiWindowKind kind;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.page_status", n_args, 1, 1, error) ||
	    !require_page(user_data, "lf.frontend.page_status", args, &ui, &kind, error))
		return FALSE;
	lf_script_return_string(return_value, lf_ui_frontend_window_get_status(ui, kind));
	return TRUE;
}

FE_HOST(host_frontend_page_action)
{
	LfUiManager *ui;
	LfUiWindowKind kind;
	gdouble index;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.page_action", n_args, 2, 2, error) ||
	    !require_page(user_data, "lf.frontend.page_action", args, &ui, &kind, error) ||
	    !lf_script_require_number("lf.frontend.page_action", args, 1, &index, error))
		return FALSE;
	lf_script_return_string(return_value, index >= 0.0 ?
	                        lf_ui_frontend_window_get_action_label(ui, kind, (guint)index) : NULL);
	return TRUE;
}

FE_HOST(host_frontend_page_press)
{
	LfUiManager *ui;
	LfUiWindowKind kind;
	gdouble index;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.page_press", n_args, 2, 2, error) ||
	    !require_page(user_data, "lf.frontend.page_press", args, &ui, &kind, error) ||
	    !lf_script_require_number("lf.frontend.page_press", args, 1, &index, error))
		return FALSE;
	lf_script_return_boolean(return_value, index >= 0.0 && lf_ui_frontend_window_press(ui, kind, (guint)index));
	return TRUE;
}

const LfHostFunction lf_script_api_frontend_functions[] = {
	{ "lf_frontend_stage", host_frontend_stage },
	{ "lf_frontend_new_game", host_frontend_new_game },
	{ "lf_frontend_load", host_frontend_load },
	{ "lf_frontend_title", host_frontend_title },
	{ "lf_frontend_skip_video", host_frontend_skip_video },
	/* M8 (U8.6) */
	{ "lf_frontend_menu_style", host_frontend_menu_style },
	{ "lf_frontend_set_menu_style", host_frontend_set_menu_style },
	{ "lf_frontend_activate", host_frontend_activate },
	{ "lf_frontend_available", host_frontend_available },
	{ "lf_frontend_continue_slot", host_frontend_continue_slot },
	{ "lf_frontend_continue_game", host_frontend_continue_game },
	{ "lf_frontend_profile", host_frontend_profile },
	{ "lf_frontend_profiles", host_frontend_profiles },
	{ "lf_frontend_profile_valid", host_frontend_profile_valid },
	{ "lf_frontend_profile_create", host_frontend_profile_create },
	{ "lf_frontend_profile_delete", host_frontend_profile_delete },
	{ "lf_frontend_profile_switch", host_frontend_profile_switch },
	{ "lf_frontend_profile_dir", host_frontend_profile_dir },
	{ "lf_frontend_tutorials", host_frontend_tutorials },
	{ "lf_frontend_tutorial_seen", host_frontend_tutorial_seen },
	{ "lf_frontend_tutorial_trigger", host_frontend_tutorial_trigger },
	{ "lf_frontend_tutorial_show", host_frontend_tutorial_show },
	{ "lf_frontend_tutorial_pending", host_frontend_tutorial_pending },
	{ "lf_frontend_tutorial_page", host_frontend_tutorial_page },
	{ "lf_frontend_tutorial_next", host_frontend_tutorial_next },
	{ "lf_frontend_tutorial_close", host_frontend_tutorial_close },
	{ "lf_frontend_tutorial_reset", host_frontend_tutorial_reset },
	{ "lf_frontend_tutorials_enabled", host_frontend_tutorials_enabled },
	{ "lf_frontend_graphics_preset", host_frontend_graphics_preset },
	{ "lf_frontend_set_graphics_preset", host_frontend_set_graphics_preset },
	{ "lf_frontend_features", host_frontend_features },
	{ "lf_frontend_feature", host_frontend_feature },
	{ "lf_frontend_set_feature", host_frontend_set_feature },
	{ "lf_frontend_screenshots", host_frontend_screenshots },
	{ "lf_frontend_screenshot", host_frontend_screenshot },
	{ "lf_frontend_thumbnail", host_frontend_thumbnail },
	{ "lf_frontend_page_rows", host_frontend_page_rows },
	{ "lf_frontend_page_row", host_frontend_page_row },
	{ "lf_frontend_page_select", host_frontend_page_select },
	{ "lf_frontend_page_selected", host_frontend_page_selected },
	{ "lf_frontend_page_details", host_frontend_page_details },
	{ "lf_frontend_page_status", host_frontend_page_status },
	{ "lf_frontend_page_action", host_frontend_page_action },
	{ "lf_frontend_page_press", host_frontend_page_press },
	{ NULL, NULL }
};
