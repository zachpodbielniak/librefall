/*
 * lf-ui-gear.c - gear tiers on screen: borders, the info box, the banner,
 * the loot codex
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1 (docs/items/tiers.org, "On screen").  Frames:
 *
 *   <slot>Edge0 .. 3          a list slot's border in the tier's colour
 *   <window>InfoName          the info box's name line in that colour
 *   <window>InfoGear0 ..      the item services' buttons of the box
 *   HudLootBanner             the pickup banner (backdrop + text)
 *   LootCodexWindow           the loot codex (rows, Close)
 *
 * Everything hides with loot.tiers off, so the classic windows stay
 * Daggerfall's.
 */

#include "librefall.h"
#include "ui/windows/gear/lf-ui-gear-private.h"

#include <string.h>

#define GEAR_UI_STATE_KEY  "lf-ui-gear"
#define EDGE               (1.0f)
#define INFO_LINE_H        (8.0f)
#define INFO_BUTTON_W      (38.0f)
#define INFO_BUTTON_H      (10.0f)
#define INFO_BUTTONS_ROW   (5u)
#define INFO_BOX_W         (200.0f)
#define CLASSIC_BOX_W      (180.0f)   /* the inventory window's own size */
#define BANNER_W           (200.0f)
#define BANNER_H           (14.0f)
#define CODEX_ROW_H        (9.0f)
#define CODEX_TOP          (22.0f)

/* the services of the info box's buttons */
typedef enum {
	SERVICE_NONE = 0,
	SERVICE_LOCK,
	SERVICE_JUNK,
	SERVICE_SCRY,
	SERVICE_HONE,
	SERVICE_LIFT,
	SERVICE_SOCKET,
	SERVICE_REFORGE,
	SERVICE_SALVAGE,
	SERVICE_DISENCHANT
} Service;

typedef struct {
	GWeakRef  session;
	gulong    banner_handler;
	LfGear   *gear;              /* weak pointer while connected */
	guint     update_id;
	LfHookBus *hooks;            /* owned, nullable */
	gchar    *banner;            /* the banner's text while it shows */
	gdouble   banner_left;
	Service   services[2][LF_UI_GEAR_SERVICE_BUTTONS];   /* inventory, loot */
	gchar    *codex_lines[LF_UI_LOOT_CODEX_ROWS];
} GearUiState;

static void
gear_ui_state_free(gpointer data)
{
	GearUiState *state;
	guint i;

	state = (GearUiState *)data;
	if (state->gear != NULL) {
		if (state->banner_handler != 0)
			g_signal_handler_disconnect(state->gear, state->banner_handler);
		g_object_remove_weak_pointer(G_OBJECT(state->gear), (gpointer *)&state->gear);
	}
	if (state->hooks != NULL && state->update_id != 0)
		lf_hook_bus_disconnect(state->hooks, state->update_id);
	g_clear_object(&state->hooks);
	g_weak_ref_clear(&state->session);
	g_free(state->banner);
	for (i = 0; i < LF_UI_LOOT_CODEX_ROWS; i++)
		g_free(state->codex_lines[i]);
	g_free(state);
}

static GearUiState *
gear_ui_state(LfUiManager *ui)
{
	return (GearUiState *)g_object_get_data(G_OBJECT(ui), GEAR_UI_STATE_KEY);
}

/* the session's gear state, or NULL */
static LfGear *
gear_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	return session != NULL ? lf_gear_get_for_session(session) : NULL;
}

gboolean
lf_ui_gear_tiers_on(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	gboolean on;

	session = lf_ui_windows_get_session(w);
	if (session == NULL || lf_session_get_config(session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(session), "loot-tiers", &on, NULL);
	return on;
}

/* =========================================================================
 * Borders
 * ========================================================================= */

void
lf_ui_gear_border_build(
	LfUiWindows  *w,
	const gchar  *name,
	LfUiFrame    *parent,
	gint          level,
	GError      **error
){
	guint i;

	for (i = 0; i < 4 && (error == NULL || *error == NULL); i++) {
		g_autofree gchar *edge_name = NULL;
		LfUiFrame *edge;

		edge_name = g_strdup_printf("%sEdge%u", name, i);
		edge = lf_ui_win_make(w, "Texture", edge_name, parent, error);
		if (edge == NULL)
			return;
		/* top, bottom: the full width; left, right: the full height */
		switch (i) {
		case 0:
			lf_ui_frame_set_point(edge, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
			lf_ui_frame_set_point(edge, LF_UI_POINT_TOP_RIGHT, NULL, LF_UI_POINT_TOP_RIGHT, 0.0f, 0.0f);
			lf_ui_frame_set_size(edge, 0.0f, EDGE);
			break;
		case 1:
			lf_ui_frame_set_point(edge, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT, 0.0f, 0.0f);
			lf_ui_frame_set_point(edge, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, 0.0f, 0.0f);
			lf_ui_frame_set_size(edge, 0.0f, EDGE);
			break;
		case 2:
			lf_ui_frame_set_point(edge, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
			lf_ui_frame_set_point(edge, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT, 0.0f, 0.0f);
			lf_ui_frame_set_size(edge, EDGE, 0.0f);
			break;
		default:
			lf_ui_frame_set_point(edge, LF_UI_POINT_TOP_RIGHT, NULL, LF_UI_POINT_TOP_RIGHT, 0.0f, 0.0f);
			lf_ui_frame_set_point(edge, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, 0.0f, 0.0f);
			lf_ui_frame_set_size(edge, EDGE, 0.0f);
			break;
		}
		lf_ui_frame_set_mouse_enabled(edge, FALSE);
		lf_ui_frame_set_level(edge, level);
		lf_ui_frame_hide(edge);
	}
}

void
lf_ui_gear_border_show(
	LfUiWindows *w,
	const gchar *name,
	LfItem      *item
){
	LfItemTier tier;
	gboolean shown;
	gfloat r;
	gfloat g;
	gfloat b;
	guint i;

	tier = item != NULL ? lf_item_get_tier(item) : LF_ITEM_TIER_NONE;
	shown = tier != LF_ITEM_TIER_NONE && lf_ui_gear_tiers_on(w);
	lf_item_tier_get_color(tier, &r, &g, &b);
	for (i = 0; i < 4; i++) {
		LfUiFrame *edge;

		edge = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, "%sEdge%u", name, i);
		if (edge == NULL)
			continue;
		if (shown) {
			lf_ui_texture_set_color(LF_UI_TEXTURE(edge), r, g, b, 1.0f);
			if (!lf_ui_frame_is_shown(edge))
				lf_ui_frame_show(edge);
		} else if (lf_ui_frame_is_shown(edge)) {
			lf_ui_frame_hide(edge);
		}
	}
}

/* =========================================================================
 * The info box
 * ========================================================================= */

void
lf_ui_gear_info_build(
	LfUiWindows    *w,
	const gchar    *prefix,
	LfUiFrame      *box,
	LfUiWinAction   action,
	gint            action_base,
	GError        **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;
	guint i;

	name = g_strconcat(prefix, "InfoName", NULL);
	frame = lf_ui_win_make(w, "FontString", name, box, error);
	if (frame == NULL)
		return;
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 3.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_CENTER);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_hide(frame);
	for (i = 0; i < LF_UI_GEAR_SERVICE_BUTTONS; i++) {
		g_autofree gchar *button_name = NULL;

		button_name = g_strdup_printf("%sInfoGear%u", prefix, i);
		frame = lf_ui_win_make(w, "Button", button_name, box, error);
		if (frame == NULL)
			return;
		lf_ui_frame_set_size(frame, INFO_BUTTON_W, INFO_BUTTON_H);
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(box) + 5);
		lf_ui_win_on_click(frame, w, action, action_base + (gint)i);
		lf_ui_frame_hide(frame);
	}
}

/* the label of a service for @item */
static const gchar *
service_label(
	Service  service,
	LfItem  *item
){
	switch (service) {
	case SERVICE_LOCK:
		return lf_item_is_locked(item) ? "Unlock" : "Lock";
	case SERVICE_JUNK:
		return lf_item_is_junk(item) && lf_item_get_tier(item) != LF_ITEM_TIER_POOR ? "Keep" : "Junk";
	case SERVICE_SCRY:
		return "Scry";
	case SERVICE_HONE:
		return "Hone";
	case SERVICE_LIFT:
		return "Lift";
	case SERVICE_SOCKET:
		return "Gem";
	case SERVICE_REFORGE:
		return "Reforge";
	case SERVICE_SALVAGE:
		return "Salvage";
	case SERVICE_DISENCHANT:
		return "Unmake";
	case SERVICE_NONE:
	default:
		return "";
	}
}

/* the first gem of the player's that a socket takes, or NULL */
static LfItem *
first_gem(
	LfGear   *gear,
	LfEntity *player
){
	LfItemCollection *items;
	guint i;

	items = lf_entity_get_items(player);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_GEMS &&
		    lf_gear_table_get_gem_id(lf_gear_get_table(gear), lf_item_get_group_index(item)) != NULL)
			return item;
	}
	return NULL;
}

/* the first empty socket, or -1 */
static gint
free_socket(LfItem *item)
{
	guint i;

	for (i = 0; i < lf_item_get_socket_count(item); i++) {
		if (lf_item_get_socket(item, i) == NULL)
			return (gint)i;
	}
	return -1;
}

/* the services @item offers here, in button order */
static guint
services_for(
	LfGear   *gear,
	LfEntity *player,
	LfItem   *item,
	Service  *out
){
	LfItemTier tier;
	guint n;

	n = 0;
	tier = lf_item_get_tier(item);
	if (lf_item_get_quest_uid(item) != 0)
		return 0;
	out[n++] = SERVICE_LOCK;
	if (lf_item_get_group(item) != LF_ITEM_GROUP_CURRENCY)
		out[n++] = SERVICE_JUNK;
	if (lf_gear_get_scry_cost(gear, item) >= 0 && lf_gear_service_available(gear, "scry"))
		out[n++] = SERVICE_SCRY;
	if (lf_gear_get_hone_cost(gear, item) >= 0 && lf_gear_service_available(gear, "hone"))
		out[n++] = SERVICE_HONE;
	if (lf_gear_get_lift_curse_cost(gear, item) >= 0 && lf_gear_service_available(gear, "lift-curse"))
		out[n++] = SERVICE_LIFT;
	if (free_socket(item) >= 0 && player != NULL && first_gem(gear, player) != NULL)
		out[n++] = SERVICE_SOCKET;
	if (tier >= LF_ITEM_TIER_UNCOMMON && tier <= LF_ITEM_TIER_EPIC)
		out[n++] = SERVICE_REFORGE;
	if (tier != LF_ITEM_TIER_NONE && tier != LF_ITEM_TIER_ARTIFACT && !lf_item_is_locked(item)) {
		out[n++] = SERVICE_SALVAGE;
		if (tier >= LF_ITEM_TIER_COMMON)
			out[n++] = SERVICE_DISENCHANT;
	}
	return n;
}

/* the player of the windows' session (no reference), or NULL */
static LfEntity *
player_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfPlayer *player;

	session = lf_ui_windows_get_session(w);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/* 0 for the inventory's buttons, 1 for the loot window's */
static guint
side_of(const gchar *prefix)
{
	return g_strcmp0(prefix, LF_UI_LOOT_WINDOW_NAME) == 0 ? 1u : 0u;
}

gboolean
lf_ui_gear_info_refresh(
	LfUiWindows *w,
	const gchar *prefix,
	LfItem      *item,
	const gchar *text
){
	g_autofree gchar *name_part = NULL;
	g_autofree gchar *text_part = NULL;
	g_autofree gchar *box_part = NULL;
	g_autofree gchar *lines = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *body = NULL;
	GearUiState *state;
	LfUiFrame *name_frame;
	LfUiFrame *text_frame;
	LfUiFrame *box;
	LfGear *gear;
	Service services[LF_UI_GEAR_SERVICE_BUTTONS];
	const gchar *newline;
	guint n_services;
	guint n_lines;
	guint rows;
	guint side;
	guint i;
	gfloat r;
	gfloat g;
	gfloat b;
	gfloat height;
	gboolean gear_box;

	name_part = g_strconcat(prefix, "InfoName", NULL);
	text_part = g_strconcat(prefix, "InfoText", NULL);
	box_part = g_strconcat(prefix, "InfoBox", NULL);
	name_frame = lf_ui_win_get(w, name_part, LF_TYPE_UI_FONT_STRING);
	text_frame = lf_ui_win_get(w, text_part, LF_TYPE_UI_FONT_STRING);
	box = lf_ui_win_get(w, box_part, LF_TYPE_UI_FRAME);
	gear = gear_of(w);
	state = gear_ui_state(w->ui);
	side = side_of(prefix);
	gear_box = item != NULL && text != NULL && gear != NULL && name_frame != NULL && text_frame != NULL &&
	           box != NULL && lf_ui_gear_tiers_on(w);

	/* --- the classic box: our parts hidden, the classic size --- */
	if (!gear_box) {
		if (name_frame != NULL)
			lf_ui_frame_hide(name_frame);
		for (i = 0; i < LF_UI_GEAR_SERVICE_BUTTONS; i++) {
			LfUiFrame *button;

			button = lf_ui_win_getf(w, LF_TYPE_UI_BUTTON, "%sInfoGear%u", prefix, i);
			if (button != NULL)
				lf_ui_frame_hide(button);
			if (state != NULL)
				state->services[side][i] = SERVICE_NONE;
		}
		if (text_frame != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(text_frame), 1.0f, 1.0f, 1.0f, 1.0f);
		if (box != NULL)
			lf_ui_frame_set_size(box, CLASSIC_BOX_W, 60.0f);
		return FALSE;
	}

	/* --- the name in the tier's colour, the rest below --- */
	newline = strchr(text, '\n');
	name = newline != NULL ? g_strndup(text, (gsize)(newline - text)) : g_strdup(text);
	lines = lf_gear_describe_item(gear, item);
	if (lines[0] != '\0')
		body = g_strconcat(lines, newline != NULL ? newline : "", NULL);
	else
		body = g_strdup(newline != NULL ? newline + 1 : "");
	lf_item_tier_get_color(lf_item_get_tier(item), &r, &g, &b);
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(name_frame), name);
	lf_ui_font_string_set_color(LF_UI_FONT_STRING(name_frame), r, g, b, 1.0f);
	lf_ui_frame_show(name_frame);
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(text_frame), body);
	lf_ui_font_string_set_color(LF_UI_FONT_STRING(text_frame), 0.92f, 0.9f, 0.84f, 1.0f);

	/* --- the services' buttons, rows of five along the bottom --- */
	n_services = services_for(gear, player_of(w), item, services);
	rows = (n_services + INFO_BUTTONS_ROW - 1u) / INFO_BUTTONS_ROW;
	n_lines = 2;
	for (i = 0; body[i] != '\0'; i++)
		if (body[i] == '\n')
			n_lines++;
	height = 6.0f + INFO_LINE_H * (gfloat)n_lines + (INFO_BUTTON_H + 2.0f) * (gfloat)rows + 4.0f;
	height = MAX(60.0f, MIN(190.0f, height));
	lf_ui_frame_set_size(box, INFO_BOX_W, height);
	lf_ui_frame_clear_all_points(text_frame);
	lf_ui_frame_set_point(text_frame, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 3.0f + INFO_LINE_H);
	for (i = 0; i < LF_UI_GEAR_SERVICE_BUTTONS; i++) {
		LfUiFrame *button;
		guint row;
		guint column;
		guint in_row;

		button = lf_ui_win_getf(w, LF_TYPE_UI_BUTTON, "%sInfoGear%u", prefix, i);
		if (state != NULL)
			state->services[side][i] = i < n_services ? services[i] : SERVICE_NONE;
		if (button == NULL)
			continue;
		if (i >= n_services) {
			lf_ui_frame_hide(button);
			continue;
		}
		row = i / INFO_BUTTONS_ROW;
		column = i % INFO_BUTTONS_ROW;
		in_row = MIN(INFO_BUTTONS_ROW, n_services - row * INFO_BUTTONS_ROW);
		lf_ui_frame_clear_all_points(button);
		lf_ui_frame_set_point(button, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT,
		                      (INFO_BOX_W - (gfloat)in_row * (INFO_BUTTON_W + 1.0f)) / 2.0f +
		                      (gfloat)column * (INFO_BUTTON_W + 1.0f),
		                      -3.0f - (gfloat)(rows - 1u - row) * (INFO_BUTTON_H + 2.0f));
		lf_ui_frame_set_size(button, INFO_BUTTON_W, INFO_BUTTON_H);
		lf_ui_button_set_text(LF_UI_BUTTON(button), service_label(services[i], item));
		lf_ui_frame_show(button);
	}
	return TRUE;
}

gchar *
lf_ui_gear_info_run(
	LfUiWindows *w,
	const gchar *prefix,
	LfItem      *item,
	guint        index
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	GearUiState *state;
	LfEntity *player;
	LfGear *gear;
	Service service;
	gint result;

	state = gear_ui_state(w->ui);
	if (state == NULL || item == NULL || index >= LF_UI_GEAR_SERVICE_BUTTONS)
		return NULL;
	service = state->services[side_of(prefix)][index];
	gear = gear_of(w);
	player = player_of(w);
	session = lf_ui_windows_get_session(w);
	if (service == SERVICE_NONE || gear == NULL || player == NULL || session == NULL)
		return NULL;

	switch (service) {
	case SERVICE_LOCK:
		lf_item_set_locked(item, !lf_item_is_locked(item));
		return g_strdup(lf_item_is_locked(item) ? "Locked: it is never sold, dropped or broken down."
		                                        : "Unlocked.");
	case SERVICE_JUNK:
		lf_item_set_junk(item, !(lf_item_is_junk(item) && lf_item_get_tier(item) != LF_ITEM_TIER_POOR));
		return g_strdup(lf_item_is_junk(item) ? "Marked as junk." : "No longer junk.");
	case SERVICE_SCRY:
		if (!lf_gear_scry(gear, player, item, &error))
			return g_strdup(error->message);
		return g_strdup("The scrying reveals its nature.");
	case SERVICE_HONE:
		if (!lf_gear_hone(gear, player, item, &error))
			return g_strdup(error->message);
		return g_strdup_printf("Honed to +%d.", lf_item_get_hone(item));
	case SERVICE_LIFT:
		if (!lf_gear_lift_curse(gear, player, item, &error))
			return g_strdup(error->message);
		return g_strdup("The priests lift the curse.");
	case SERVICE_SOCKET:
		if (!lf_gear_socket_gem(gear, player, item, (guint)MAX(0, free_socket(item)), first_gem(gear, player),
		                        &error))
			return g_strdup(error->message);
		return g_strdup("The gem is set.");
	case SERVICE_REFORGE:
		if (!lf_gear_reforge(gear, player, item, lf_session_get_random(session), &error))
			return g_strdup(error->message);
		return g_strdup("Reforged.");
	case SERVICE_SALVAGE:
		result = lf_gear_salvage(gear, player, item, &error);
		if (result < 0)
			return g_strdup(error->message);
		return g_strdup_printf("Salvaged %d pieces of material.", result);
	case SERVICE_DISENCHANT:
		result = lf_gear_disenchant(gear, player, item, &error);
		if (result < 0)
			return g_strdup(error->message);
		return g_strdup_printf("Drew out %d magicka essence.", result);
	case SERVICE_NONE:
	default:
		return NULL;
	}
}

/* =========================================================================
 * The banner
 * ========================================================================= */

void
lf_ui_gear_show_banner(
	LfUiManager *ui,
	LfItem      *item
){
	g_autofree gchar *name = NULL;
	GearUiState *state;
	LfUiFrame *text;
	LfUiFrame *banner;
	gfloat r;
	gfloat g;
	gfloat b;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(LF_IS_ITEM(item));

	state = gear_ui_state(ui);
	banner = lf_ui_manager_get_frame(ui, LF_UI_LOOT_BANNER_NAME);
	text = lf_ui_manager_get_frame(ui, LF_UI_LOOT_BANNER_NAME "Text");
	if (state == NULL || banner == NULL || text == NULL)
		return;
	name = lf_item_get_name(item);
	g_free(state->banner);
	state->banner = g_strdup_printf("%s: %s", lf_item_tier_get_label(lf_item_get_tier(item)), name);
	state->banner_left = LF_UI_LOOT_BANNER_SECONDS;
	lf_item_tier_get_color(lf_item_get_tier(item), &r, &g, &b);
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(text), state->banner);
	lf_ui_font_string_set_color(LF_UI_FONT_STRING(text), r, g, b, 1.0f);
	lf_ui_frame_set_alpha(banner, 1.0f);
	lf_ui_frame_show(banner);
}

void
lf_ui_gear_update(
	LfUiManager *ui,
	gdouble      delta
){
	GearUiState *state;
	LfUiFrame *banner;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = gear_ui_state(ui);
	if (state == NULL || state->banner == NULL)
		return;
	state->banner_left -= MAX(delta, 0.0);
	banner = lf_ui_manager_get_frame(ui, LF_UI_LOOT_BANNER_NAME);
	if (state->banner_left <= 0.0) {
		g_clear_pointer(&state->banner, g_free);
		if (banner != NULL)
			lf_ui_frame_hide(banner);
		return;
	}
	if (banner != NULL)
		lf_ui_frame_set_alpha(banner, (gfloat)MIN(1.0, state->banner_left));
}

const gchar *
lf_ui_gear_get_banner(LfUiManager *ui)
{
	GearUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = gear_ui_state(ui);
	return state != NULL ? state->banner : NULL;
}

static void
on_banner(
	LfGear  *gear,
	LfItem  *item,
	gpointer user_data
){
	(void)gear;
	lf_ui_gear_show_banner(LF_UI_MANAGER(user_data), item);
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_ui_gear_update(LF_UI_MANAGER(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* =========================================================================
 * The loot codex
 * ========================================================================= */

/* fills the codex's rows from the gear state */
static void
codex_refresh(LfUiWindows *w)
{
	GearUiState *state;
	LfGear *gear;
	g_auto(GStrv) legendaries = NULL;
	g_auto(GStrv) materials = NULL;
	GPtrArray *lines;
	GArray *colours;
	LfItemTier tier;
	guint found;
	guint i;

	state = gear_ui_state(w->ui);
	gear = gear_of(w);
	if (state == NULL || gear == NULL)
		return;
	lines = g_ptr_array_new_with_free_func(g_free);
	colours = g_array_new(FALSE, FALSE, sizeof(gint));

	/* the tiers found, each in its colour */
	for (tier = LF_ITEM_TIER_POOR; tier <= LF_ITEM_TIER_ARTIFACT; tier++) {
		gint t;

		t = (gint)tier;
		g_ptr_array_add(lines, g_strdup_printf("%-10s %u", lf_item_tier_get_label(tier),
		                                       lf_gear_codex_get_seen(gear, tier)));
		g_array_append_val(colours, t);
	}
	/* the legendaries: found ones by name, the rest unknown */
	legendaries = lf_gear_table_get_legendary_ids(lf_gear_get_table(gear));
	found = 0;
	for (i = 0; legendaries[i] != NULL; i++)
		if (lf_gear_codex_has_legendary(gear, legendaries[i]))
			found++;
	{
		gint t = (gint)LF_ITEM_TIER_LEGENDARY;

		g_ptr_array_add(lines, g_strdup_printf("Legendaries found: %u of %u", found,
		                                       g_strv_length(legendaries)));
		g_array_append_val(colours, t);
	}
	for (i = 0; legendaries[i] != NULL; i++) {
		gint t;

		if (lf_gear_codex_has_legendary(gear, legendaries[i])) {
			t = (gint)LF_ITEM_TIER_LEGENDARY;
			g_ptr_array_add(lines, g_strdup_printf("  %s",
			                lf_gear_table_get_legendary_name(lf_gear_get_table(gear), legendaries[i])));
		} else {
			t = (gint)LF_ITEM_TIER_POOR;
			g_ptr_array_add(lines, g_strdup("  ???"));
		}
		g_array_append_val(colours, t);
	}
	/* what salvage and disenchanting gathered */
	materials = lf_gear_get_material_names(gear);
	{
		GString *gathered;
		gint t = (gint)LF_ITEM_TIER_COMMON;

		gathered = g_string_new("Materials:");
		for (i = 0; materials[i] != NULL; i++)
			g_string_append_printf(gathered, " %s %d", materials[i], lf_gear_get_material(gear, materials[i]));
		if (materials[0] == NULL)
			g_string_append(gathered, " none");
		g_ptr_array_add(lines, g_string_free(gathered, FALSE));
		g_array_append_val(colours, t);
		g_ptr_array_add(lines, g_strdup_printf("Magicka essence: %d   Drought: %u",
		                                       lf_gear_get_essence(gear), lf_gear_get_drought(gear)));
		g_array_append_val(colours, t);
	}

	for (i = 0; i < LF_UI_LOOT_CODEX_ROWS; i++) {
		LfUiFrame *row;
		gfloat r;
		gfloat g;
		gfloat b;

		g_free(state->codex_lines[i]);
		state->codex_lines[i] = i < lines->len ? g_strdup((const gchar *)g_ptr_array_index(lines, i)) : NULL;
		row = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sRow%u", LF_UI_LOOT_CODEX_WINDOW_NAME, i);
		if (row == NULL)
			continue;
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(row), state->codex_lines[i]);
		if (i < colours->len) {
			lf_item_tier_get_color((LfItemTier)g_array_index(colours, gint, i), &r, &g, &b);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), r, g, b, 1.0f);
		}
	}
	g_ptr_array_unref(lines);
	g_array_unref(colours);
}

static void
codex_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)args;
	(void)id;
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_LOOT_CODEX);
}

static void
codex_on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	codex_refresh(w);
	lf_ui_windows_state_unref(w);
}

static gboolean
codex_build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_LOOT_CODEX_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_LOOT_CODEX_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.06f, 0.05f, 0.05f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_LOOT_CODEX_WINDOW_NAME "Title", panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 8.0f, 7.0f, 304.0f, 9.0f);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), "Loot Codex");
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		for (i = 0; i < LF_UI_LOOT_CODEX_ROWS && local == NULL; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("%sRow%u", LF_UI_LOOT_CODEX_WINDOW_NAME, i);
			child = lf_ui_win_make(w, "FontString", name, panel, &local);
			if (child == NULL)
				break;
			lf_ui_win_place(child, 12.0f, CODEX_TOP + CODEX_ROW_H * (gfloat)i, 296.0f, 9.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		child = lf_ui_win_make(w, "Button", LF_UI_LOOT_CODEX_WINDOW_NAME "Close", panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 260.0f, 186.0f, 52.0f, 10.0f);
			lf_ui_button_set_text(LF_UI_BUTTON(child), "Close");
			lf_ui_win_on_click(child, w, codex_action, 0);
		}
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_LOOT_CODEX_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the loot codex window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, codex_on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

gboolean
lf_ui_gear_open_codex(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !lf_ui_gear_tiers_on(w))
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_LOOT_CODEX_WINDOW_NAME) == NULL && !codex_build(w, &error)) {
		g_warning("loot codex window: %s", error->message);
		return FALSE;
	}
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT_CODEX)) {
		codex_refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_LOOT_CODEX);
}

const gchar *
lf_ui_gear_get_codex_line(
	LfUiManager *ui,
	guint        row
){
	GearUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = gear_ui_state(ui);
	if (state == NULL || row >= LF_UI_LOOT_CODEX_ROWS || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT_CODEX))
		return NULL;
	return state->codex_lines[row];
}

gboolean
lf_ui_gear_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (action == NULL || strcmp(action, "loot-codex") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT_CODEX)) {
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_LOOT_CODEX);
		return TRUE;
	}
	return lf_ui_gear_open_codex(ui);
}

/* =========================================================================
 * Install
 * ========================================================================= */

gboolean
lf_ui_gear_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	GearUiState *state;
	LfUiWindows *w;
	LfUiFrame *banner;
	LfUiFrame *child;
	LfGear *gear;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (gear_ui_state(ui) != NULL)
		return TRUE;
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "gear: the windows are not installed");
		return FALSE;
	}

	/* --- the banner: top centre, under the compass's row --- */
	banner = lf_ui_win_make(w, "Frame", LF_UI_LOOT_BANNER_NAME, NULL, &local);
	if (banner != NULL) {
		lf_ui_frame_set_point(banner, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 24.0f);
		lf_ui_frame_set_size(banner, BANNER_W, BANNER_H);
		lf_ui_frame_set_mouse_enabled(banner, FALSE);
		child = lf_ui_win_make(w, "Texture", LF_UI_LOOT_BANNER_NAME "Back", banner, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.0f, 0.0f, 0.0f, 0.7f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_LOOT_BANNER_NAME "Text", banner, &local);
		if (child != NULL) {
			lf_ui_frame_set_point(child, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(banner) + 2);
		}
		lf_ui_frame_hide(banner);
	}
	if (local != NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}

	state = g_new0(GearUiState, 1);
	g_weak_ref_init(&state->session, session);
	g_object_set_data_full(G_OBJECT(ui), GEAR_UI_STATE_KEY, state, gear_ui_state_free);
	gear = lf_gear_get_for_session(session);
	if (gear != NULL) {
		state->gear = gear;
		g_object_add_weak_pointer(G_OBJECT(gear), (gpointer *)&state->gear);
		state->banner_handler = g_signal_connect(gear, "banner", G_CALLBACK(on_banner), ui);
	}
	if (lf_session_get_hooks(session) != NULL) {
		state->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		state->update_id = lf_hook_bus_connect_full(state->hooks, LF_HOOK_PRE_UPDATE, "ui-gear", on_pre_update,
		                                            ui, NULL, 0);
	}
	return TRUE;
}
