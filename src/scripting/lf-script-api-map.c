/*
 * lf-script-api-map.c - lf.map.*: the one map, its tabs and the held map
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M10, U10.1).  The session's
 * #LfMapModel (headless) and, windowed, the map window and held map:
 *
 *   refresh() -> bool                 reads where the player is, the markers
 *   context() -> string               "wilderness", "town", "building", "dungeon"
 *   tabs() -> string                  the tabs offered, "region,world" ...
 *   tab() -> string, set_tab(name) -> bool
 *   filter() -> string                the place kinds shown, "towns,taverns,..."
 *   set_filter(kinds) -> bool         comma-separated nicks, "all" or "none"
 *   toggle_filter(kind) -> bool       the kind is shown afterwards
 *   places([tab]) -> int              places the tab shows (the current tab)
 *   select(name) -> bool, selected() -> string | nil
 *   markers([kind[, tab]]) -> int     markers (of a kind, a tab can place)
 *   add_marker(label, map_x, map_y) -> int
 *                                     a script marker on the world (kept across
 *                                     refreshes); the number of script markers
 *   clear_markers() -> int            removes the script markers; how many
 *   floors() -> int, floor() -> int, set_floor(n) -> bool
 *                                     the dungeon's storeys (0 the lowest, -1
 *                                     follows the player)
 *   style() -> string, set_style(name) -> bool
 *                                     "classic", "floor", "inked"
 *   zoom([factor]) -> number          the current tab's zoom, after @factor
 *   pan(dx, dy) -> true               shares of the visible sheet
 *   convert(from, x, y, to) -> string | nil
 *                                     "x,y": a point of one tab's plane on another
 *   open([tab]) -> bool, close() -> bool, is_open() -> bool
 *   click(button) -> bool, click_sheet(u, v) -> bool, status() -> string
 *   held() -> bool, hold(flag) -> bool, held_zoom(factor) -> number
 *                                     windowed only (an error headless)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

#define SCRIPT_MARKERS_KEY "lf-script-map-markers"

/* the session's map model (after an arity check), or an error */
static LfMapModel *
require_model(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	return lf_map_model_attach(session);
}

/* the windowed game's UI manager, or an error (headless) */
static LfUiManager *
require_ui(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfGame *game;
	LfUiManager *ui;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	if (ui == NULL || lf_ui_map_window_get_model(ui) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the game has no map window", name);
		return NULL;
	}
	return ui;
}

/* an enum nick argument, or an error naming the function */
static gboolean
require_nick(
	const gchar   *name,
	GType          type,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	g_autoptr(GEnumClass) klass = NULL;
	const gchar *nick;
	GEnumValue *value;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	klass = (GEnumClass *)g_type_class_ref(type);
	value = g_enum_get_value_by_nick(klass, nick);
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown name \"%s\"", name, nick);
		return FALSE;
	}
	*out = value->value;
	return TRUE;
}

static const gchar *
nick_of(
	GType type,
	gint  value
){
	g_autoptr(GEnumClass) klass = NULL;
	GEnumValue *v;

	klass = (GEnumClass *)g_type_class_ref(type);
	v = g_enum_get_value(klass, value);
	return v != NULL ? v->value_nick : NULL;
}

/* the tabs or filter flags as comma-separated nicks */
static gchar *
join_flags(LfMapPlaceFilter filter)
{
	g_autoptr(GFlagsClass) klass = NULL;
	GString *out;
	guint i;

	klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_MAP_PLACE_FILTER);
	out = g_string_new(NULL);
	for (i = 0; i < klass->n_values; i++) {
		const GFlagsValue *v = &klass->values[i];

		if (v->value == 0 || v->value == LF_MAP_PLACE_ALL || (filter & v->value) != v->value)
			continue;
		if (out->len > 0)
			g_string_append_c(out, ',');
		g_string_append(out, v->value_nick);
	}
	return g_string_free(out, FALSE);
}

#define HOST(fn) \
	static gboolean \
	fn(LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value, \
	   gpointer user_data, GError **error)

/* --- the model --- */

HOST(host_map_refresh)
{
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.map.refresh", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.map.refresh", error);
	if (session == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_map_model_refresh(lf_map_model_attach(session), session));
	return TRUE;
}

HOST(host_map_context)
{
	LfMapModel *model;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.context", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	lf_script_return_string(return_value, nick_of(LF_TYPE_MAP_CONTEXT, (gint)lf_map_model_get_context(model)));
	return TRUE;
}

HOST(host_map_tabs)
{
	LfMapModel *model;
	GString *out;
	guint tabs;
	gint t;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.tabs", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	tabs = lf_map_model_get_tabs(model);
	out = g_string_new(NULL);
	for (t = 0; t < LF_MAP_N_TABS; t++) {
		if ((tabs & (1u << t)) == 0)
			continue;
		if (out->len > 0)
			g_string_append_c(out, ',');
		g_string_append(out, nick_of(LF_TYPE_MAP_TAB, t));
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

HOST(host_map_tab)
{
	LfMapModel *model;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.tab", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	lf_script_return_string(return_value, nick_of(LF_TYPE_MAP_TAB, (gint)lf_map_model_get_tab(model)));
	return TRUE;
}

HOST(host_map_set_tab)
{
	LfMapModel *model;
	gint tab;

	(void)scripting;
	model = require_model(user_data, "lf.map.set_tab", n_args, 1, 1, error);
	if (model == NULL || !require_nick("lf.map.set_tab", LF_TYPE_MAP_TAB, args, 0, &tab, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_map_model_set_tab(model, (LfMapTab)tab));
	return TRUE;
}

HOST(host_map_filter)
{
	g_autofree gchar *text = NULL;
	LfMapModel *model;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.filter", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	text = join_flags(lf_map_model_get_filter(model));
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_map_set_filter)
{
	g_autoptr(GFlagsClass) klass = NULL;
	g_auto(GStrv) parts = NULL;
	LfMapModel *model;
	const gchar *text;
	guint filter;
	guint i;

	(void)scripting;
	model = require_model(user_data, "lf.map.set_filter", n_args, 1, 1, error);
	if (model == NULL)
		return FALSE;
	text = lf_script_require_string("lf.map.set_filter", args, 0, error);
	if (text == NULL)
		return FALSE;
	klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_MAP_PLACE_FILTER);
	parts = g_strsplit(text, ",", -1);
	filter = 0;
	for (i = 0; parts[i] != NULL; i++) {
		GFlagsValue *v;
		gchar *part;

		part = g_strstrip(parts[i]);
		if (*part == '\0')
			continue;
		v = g_flags_get_value_by_nick(klass, part);
		if (v == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "lf.map.set_filter: unknown place kind \"%s\"", part);
			return FALSE;
		}
		filter |= v->value;
	}
	lf_map_model_set_filter(model, (LfMapPlaceFilter)filter);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_map_toggle_filter)
{
	g_autoptr(GFlagsClass) klass = NULL;
	LfMapModel *model;
	GFlagsValue *v;
	const gchar *kind;

	(void)scripting;
	model = require_model(user_data, "lf.map.toggle_filter", n_args, 1, 1, error);
	if (model == NULL)
		return FALSE;
	kind = lf_script_require_string("lf.map.toggle_filter", args, 0, error);
	if (kind == NULL)
		return FALSE;
	klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_MAP_PLACE_FILTER);
	v = g_flags_get_value_by_nick(klass, kind);
	if (v == NULL || v->value == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.map.toggle_filter: unknown place kind \"%s\"", kind);
		return FALSE;
	}
	lf_script_return_boolean(return_value,
	                         (lf_map_model_toggle_filter(model, (LfMapPlaceFilter)v->value) & v->value) != 0);
	return TRUE;
}

HOST(host_map_places)
{
	LfMapModel *model;
	gint tab;

	(void)scripting;
	model = require_model(user_data, "lf.map.places", n_args, 0, 1, error);
	if (model == NULL)
		return FALSE;
	tab = (gint)lf_map_model_get_tab(model);
	if (!lf_script_optional_nick("lf.map.places", LF_TYPE_MAP_TAB, args, n_args, 0, tab, &tab, error))
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_map_model_count_shown(model, (LfMapTab)tab));
	return TRUE;
}

HOST(host_map_select)
{
	LfMapModel *model;
	const gchar *name;
	gint index;

	(void)scripting;
	model = require_model(user_data, "lf.map.select", n_args, 1, 1, error);
	if (model == NULL)
		return FALSE;
	name = lf_script_require_string("lf.map.select", args, 0, error);
	if (name == NULL)
		return FALSE;
	index = lf_map_model_find_place(model, name);
	if (index >= 0)
		lf_map_model_set_selected(model, index);
	lf_script_return_boolean(return_value, index >= 0);
	return TRUE;
}

HOST(host_map_selected)
{
	const LfMapPlace *places;
	LfMapModel *model;
	gint index;
	guint n;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.selected", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	index = lf_map_model_get_selected(model);
	places = lf_map_model_get_places(model, &n);
	if (index >= 0 && places != NULL && (guint)index < n)
		lf_script_return_string(return_value, places[index].name);
	return TRUE;
}

HOST(host_map_markers)
{
	LfMapModel *model;
	gint kind;
	gint tab;

	(void)scripting;
	model = require_model(user_data, "lf.map.markers", n_args, 0, 2, error);
	if (model == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.map.markers", LF_TYPE_MAP_MARKER_KIND, args, n_args, 0, -1, &kind, error) ||
	    !lf_script_optional_nick("lf.map.markers", LF_TYPE_MAP_TAB, args, n_args, 1, -1, &tab, error))
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_map_model_count_markers(model, kind, tab));
	return TRUE;
}

/* the script markers' source: adds them back on every refresh */
static void
script_markers_source(
	LfMapModel *model,
	LfSession  *session,
	gpointer    user_data
){
	GPtrArray *markers;
	guint i;

	(void)session;
	(void)user_data;
	markers = (GPtrArray *)g_object_get_data(G_OBJECT(model), SCRIPT_MARKERS_KEY);
	for (i = 0; markers != NULL && i < markers->len; i++)
		lf_map_model_add_marker(model, (LfMapMarker *)g_ptr_array_index(markers, i));
}

HOST(host_map_add_marker)
{
	g_autoptr(LfMapMarker) marker = NULL;
	LfMapModel *model;
	GPtrArray *markers;
	const gchar *label;
	gdouble x;
	gdouble y;

	(void)scripting;
	model = require_model(user_data, "lf.map.add_marker", n_args, 3, 3, error);
	if (model == NULL)
		return FALSE;
	label = lf_script_require_string("lf.map.add_marker", args, 0, error);
	if (label == NULL || !lf_script_require_number("lf.map.add_marker", args, 1, &x, error) ||
	    !lf_script_require_number("lf.map.add_marker", args, 2, &y, error))
		return FALSE;
	if (x < 0.0 || y < 0.0 || x >= (gdouble)LF_MAP_WORLD_WIDTH || y >= (gdouble)LF_MAP_WORLD_HEIGHT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.map.add_marker: (%g, %g) is off the world map", x, y);
		return FALSE;
	}
	markers = (GPtrArray *)g_object_get_data(G_OBJECT(model), SCRIPT_MARKERS_KEY);
	if (markers == NULL) {
		markers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_map_marker_unref);
		g_object_set_data_full(G_OBJECT(model), SCRIPT_MARKERS_KEY, markers, (GDestroyNotify)g_ptr_array_unref);
		lf_map_model_add_source(model, "lf.map", script_markers_source, NULL, NULL);
	}
	marker = lf_map_marker_new(LF_MAP_MARKER_CUSTOM, label);
	lf_map_marker_set_map_point(marker, x, y);
	g_ptr_array_add(markers, lf_map_marker_ref(marker));
	lf_map_model_add_marker(model, marker);
	lf_script_return_int(return_value, (gint64)markers->len);
	return TRUE;
}

HOST(host_map_clear_markers)
{
	LfMapModel *model;
	GPtrArray *markers;
	GPtrArray *all;
	guint removed;
	guint i;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.clear_markers", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	markers = (GPtrArray *)g_object_get_data(G_OBJECT(model), SCRIPT_MARKERS_KEY);
	removed = markers != NULL ? markers->len : 0;
	all = lf_map_model_get_markers(model);
	/* the script's markers leave the model's list too */
	for (i = 0; markers != NULL && i < markers->len; i++)
		g_ptr_array_remove(all, g_ptr_array_index(markers, i));
	if (markers != NULL)
		g_ptr_array_set_size(markers, 0);
	lf_script_return_int(return_value, (gint64)removed);
	return TRUE;
}

HOST(host_map_floors)
{
	LfMapFloorPlan *plan;
	LfMapModel *model;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.floors", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	plan = lf_map_model_get_floor_plan(model);
	lf_script_return_int(return_value, plan != NULL ? (gint64)lf_map_floor_plan_get_floor_count(plan) : 0);
	return TRUE;
}

HOST(host_map_floor)
{
	LfMapModel *model;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.floor", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_map_model_get_floor(model));
	return TRUE;
}

HOST(host_map_set_floor)
{
	LfMapFloorPlan *plan;
	LfMapModel *model;
	gdouble floor;

	(void)scripting;
	model = require_model(user_data, "lf.map.set_floor", n_args, 1, 1, error);
	if (model == NULL || !lf_script_require_number("lf.map.set_floor", args, 0, &floor, error))
		return FALSE;
	plan = lf_map_model_get_floor_plan(model);
	if (floor >= 0.0 && (plan == NULL || floor >= (gdouble)lf_map_floor_plan_get_floor_count(plan))) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_map_model_set_floor(model, floor < 0.0 ? -1 : (gint)floor);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_map_style)
{
	LfMapModel *model;

	(void)scripting;
	(void)args;
	model = require_model(user_data, "lf.map.style", n_args, 0, 0, error);
	if (model == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        nick_of(LF_TYPE_DUNGEON_MAP_STYLE, (gint)lf_map_model_get_dungeon_style(model)));
	return TRUE;
}

HOST(host_map_set_style)
{
	LfMapModel *model;
	gint style;

	(void)scripting;
	model = require_model(user_data, "lf.map.set_style", n_args, 1, 1, error);
	if (model == NULL || !require_nick("lf.map.set_style", LF_TYPE_DUNGEON_MAP_STYLE, args, 0, &style, error))
		return FALSE;
	lf_map_model_set_dungeon_style(model, (LfDungeonMapStyle)style);
	lf_map_model_reset_view(model, LF_MAP_TAB_DUNGEON);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_map_zoom)
{
	LfMapModel *model;
	gdouble factor;

	(void)scripting;
	model = require_model(user_data, "lf.map.zoom", n_args, 0, 1, error);
	if (model == NULL)
		return FALSE;
	if (n_args == 1) {
		if (!lf_script_require_number("lf.map.zoom", args, 0, &factor, error))
			return FALSE;
		lf_map_model_zoom(model, lf_map_model_get_tab(model), factor);
	}
	lf_script_return_double(return_value, lf_map_model_get_zoom(model, lf_map_model_get_tab(model)));
	return TRUE;
}

HOST(host_map_pan)
{
	LfMapModel *model;
	gdouble dx;
	gdouble dy;

	(void)scripting;
	model = require_model(user_data, "lf.map.pan", n_args, 2, 2, error);
	if (model == NULL || !lf_script_require_number("lf.map.pan", args, 0, &dx, error) ||
	    !lf_script_require_number("lf.map.pan", args, 1, &dy, error))
		return FALSE;
	lf_map_model_pan(model, lf_map_model_get_tab(model), dx, dy);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_map_convert)
{
	g_autofree gchar *text = NULL;
	LfMapModel *model;
	gdouble x;
	gdouble y;
	gdouble ox;
	gdouble oy;
	gint from;
	gint to;

	(void)scripting;
	model = require_model(user_data, "lf.map.convert", n_args, 4, 4, error);
	if (model == NULL || !require_nick("lf.map.convert", LF_TYPE_MAP_TAB, args, 0, &from, error) ||
	    !lf_script_require_number("lf.map.convert", args, 1, &x, error) ||
	    !lf_script_require_number("lf.map.convert", args, 2, &y, error) ||
	    !require_nick("lf.map.convert", LF_TYPE_MAP_TAB, args, 3, &to, error))
		return FALSE;
	if (!lf_map_model_convert(model, (LfMapTab)from, x, y, (LfMapTab)to, &ox, &oy))
		return TRUE;
	text = g_strdup_printf("%.3f,%.3f", ox, oy);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* --- the window and the held map --- */

HOST(host_map_open)
{
	LfUiManager *ui;
	gint tab;

	(void)scripting;
	ui = require_ui(user_data, "lf.map.open", n_args, 0, 1, error);
	if (ui == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.map.open", LF_TYPE_MAP_TAB, args, n_args, 0, -1, &tab, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_map_window_open(ui, tab));
	return TRUE;
}

HOST(host_map_close)
{
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.map.close", n_args, 0, 0, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_map_window_close(ui));
	return TRUE;
}

HOST(host_map_is_open)
{
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.map.is_open", n_args, 0, 0, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_map_window_is_open(ui));
	return TRUE;
}

HOST(host_map_click)
{
	LfUiManager *ui;
	const gchar *button;

	(void)scripting;
	ui = require_ui(user_data, "lf.map.click", n_args, 1, 1, error);
	if (ui == NULL)
		return FALSE;
	button = lf_script_require_string("lf.map.click", args, 0, error);
	if (button == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_map_window_click(ui, button));
	return TRUE;
}

HOST(host_map_click_sheet)
{
	LfUiManager *ui;
	gdouble u;
	gdouble v;

	(void)scripting;
	ui = require_ui(user_data, "lf.map.click_sheet", n_args, 2, 2, error);
	if (ui == NULL || !lf_script_require_number("lf.map.click_sheet", args, 0, &u, error) ||
	    !lf_script_require_number("lf.map.click_sheet", args, 1, &v, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_map_window_click_sheet(ui, u, v));
	return TRUE;
}

HOST(host_map_status)
{
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.map.status", n_args, 0, 0, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_ui_map_window_get_status(ui));
	return TRUE;
}

HOST(host_map_held)
{
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.map.held", n_args, 0, 0, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_held_map_get_held(lf_ui_map_window_get_held_map(ui)));
	return TRUE;
}

HOST(host_map_hold)
{
	LfUiManager *ui;

	(void)scripting;
	ui = require_ui(user_data, "lf.map.hold", n_args, 1, 1, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_map_window_set_held(ui, lf_script_value_is_truthy(&args[0])));
	return TRUE;
}

HOST(host_map_held_zoom)
{
	LfUiManager *ui;
	LfHeldMap *held;
	gdouble factor;

	(void)scripting;
	ui = require_ui(user_data, "lf.map.held_zoom", n_args, 1, 1, error);
	if (ui == NULL || !lf_script_require_number("lf.map.held_zoom", args, 0, &factor, error))
		return FALSE;
	held = lf_ui_map_window_get_held_map(ui);
	lf_held_map_zoom(held, factor);
	lf_script_return_double(return_value, lf_held_map_get_zoom(held));
	return TRUE;
}

const LfHostFunction lf_script_api_map_functions[] = {
	{ "lf_map_refresh", host_map_refresh },
	{ "lf_map_context", host_map_context },
	{ "lf_map_tabs", host_map_tabs },
	{ "lf_map_tab", host_map_tab },
	{ "lf_map_set_tab", host_map_set_tab },
	{ "lf_map_filter", host_map_filter },
	{ "lf_map_set_filter", host_map_set_filter },
	{ "lf_map_toggle_filter", host_map_toggle_filter },
	{ "lf_map_places", host_map_places },
	{ "lf_map_select", host_map_select },
	{ "lf_map_selected", host_map_selected },
	{ "lf_map_markers", host_map_markers },
	{ "lf_map_add_marker", host_map_add_marker },
	{ "lf_map_clear_markers", host_map_clear_markers },
	{ "lf_map_floors", host_map_floors },
	{ "lf_map_floor", host_map_floor },
	{ "lf_map_set_floor", host_map_set_floor },
	{ "lf_map_style", host_map_style },
	{ "lf_map_set_style", host_map_set_style },
	{ "lf_map_zoom", host_map_zoom },
	{ "lf_map_pan", host_map_pan },
	{ "lf_map_convert", host_map_convert },
	{ "lf_map_open", host_map_open },
	{ "lf_map_close", host_map_close },
	{ "lf_map_is_open", host_map_is_open },
	{ "lf_map_click", host_map_click },
	{ "lf_map_click_sheet", host_map_click_sheet },
	{ "lf_map_status", host_map_status },
	{ "lf_map_held", host_map_held },
	{ "lf_map_hold", host_map_hold },
	{ "lf_map_held_zoom", host_map_held_zoom },
	{ NULL, NULL }
};
