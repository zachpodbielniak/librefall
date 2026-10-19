/*
 * lf-ui-transmog.c - the appearance collection window and the transmog window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.2 (docs/items/transmog.org, "On screen").  Frames:
 *
 *   CollectionsWindow   the slot's appearances (ten rows), the slot and
 *                       filter buttons, the counters, favourites and a
 *                       paper doll that previews the picked row
 *   TransmogWindow      the equipped items with an appearance, the looks
 *                       each can take with the cost, Apply and Reset,
 *                       outfits (save, wear, delete), the gold
 *
 * #LfTransmog decides; this file shows and asks.  Both windows are built
 * at install (hidden), so lf.ui.open("collections") works too; the keys,
 * the shopkeepers' button and lf_ui_transmog_open() also check the place.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "transmog/lf-transmog-private.h"

#include <string.h>

#define TRANSMOG_UI_STATE_KEY "lf-ui-transmog"
#define ROW_H                 (12.0f)
#define LINE_H                (9.0f)
#define COLLECTION_ROWS_TOP   (46.0f)
#define COLLECTION_ROW_W      (186.0f)
#define ITEM_ROWS_TOP         (22.0f)
#define ITEM_ROW_H            (11.0f)
#define LOOK_ROWS_TOP         (32.0f)
#define LOOK_ROW_H            (11.0f)
#define DOLL_X                (205.0f)
#define DOLL_Y                (3.0f)

/* the click ids */
enum {
	ID_CLOSE = 0,
	/* collections */
	ID_C_SLOT_PREV = 10,
	ID_C_SLOT_NEXT,
	ID_C_FILTER,
	ID_C_UP,
	ID_C_DOWN,
	ID_C_FAVORITE,
	ID_C_ROW = 100,         /* + row */
	/* transmog */
	ID_T_UP = 20,
	ID_T_DOWN,
	ID_T_APPLY,
	ID_T_RESET,
	ID_T_OUTFIT_PREV,
	ID_T_OUTFIT_NEXT,
	ID_T_OUTFIT_SAVE,
	ID_T_OUTFIT_WEAR,
	ID_T_OUTFIT_DELETE,
	ID_T_ITEM = 200,        /* + row */
	ID_T_LOOK = 300         /* + row */
};

/* the slots the collections window pages through, with their labels */
static const struct {
	LfEquipSlot  slot;
	const gchar *label;
} browse_slots[] = {
	{ LF_EQUIP_SLOT_HEAD, LF_N("Helms and hats") },
	{ LF_EQUIP_SLOT_RIGHT_ARM, LF_N("Right pauldrons") },
	{ LF_EQUIP_SLOT_LEFT_ARM, LF_N("Left pauldrons") },
	{ LF_EQUIP_SLOT_CHEST_ARMOR, LF_N("Cuirasses") },
	{ LF_EQUIP_SLOT_CHEST_CLOTHES, LF_N("Shirts and robes") },
	{ LF_EQUIP_SLOT_GLOVES, LF_N("Gauntlets") },
	{ LF_EQUIP_SLOT_LEGS_ARMOR, LF_N("Greaves") },
	{ LF_EQUIP_SLOT_LEGS_CLOTHES, LF_N("Trousers and skirts") },
	{ LF_EQUIP_SLOT_FEET, LF_N("Boots and shoes") },
	{ LF_EQUIP_SLOT_CLOAK1, LF_N("Cloaks") },
	{ LF_EQUIP_SLOT_CLOAK2, LF_N("Second cloaks") },
	{ LF_EQUIP_SLOT_RIGHT_HAND, LF_N("Weapons") },
	{ LF_EQUIP_SLOT_LEFT_HAND, LF_N("Shields and off-hands") }
};

#define N_BROWSE_SLOTS G_N_ELEMENTS(browse_slots)

static const gchar *
slot_label(LfEquipSlot slot)
{
	guint i;

	for (i = 0; i < N_BROWSE_SLOTS; i++) {
		if (browse_slots[i].slot == slot)
			return lf_tr(browse_slots[i].label);
	}
	return lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)slot);
}

typedef struct {
	GWeakRef            session;

	/* the collections window */
	guint               c_slot;                 /* index into browse_slots */
	LfAppearanceFilter  c_filter;
	guint               c_scroll;
	gint                c_selected;             /* row of the whole list, -1 none */
	GPtrArray          *c_rows;                 /* LfAppearance of the whole list */
	LfItem             *c_preview;              /* owned stand-in, nullable */
	gchar              *c_row_text[LF_UI_COLLECTIONS_ROWS];
	gchar              *c_count;
	gchar              *c_slot_text;
	gchar              *c_info;

	/* the transmog window */
	GPtrArray          *t_items;                /* LfItem (owned refs): the equipped ones with a look */
	gint                t_item;                 /* -1 none */
	GPtrArray          *t_looks;                /* LfAppearance for the picked item */
	guint               t_scroll;
	gint                t_look;                 /* row of the whole list, -1 none */
	guint               t_outfit;               /* index; == count: a new one */
	gchar              *t_item_text[LF_UI_TRANSMOG_ITEM_ROWS];
	gchar              *t_look_text[LF_UI_TRANSMOG_LOOK_ROWS];
	gchar              *t_cost;
	gchar              *t_message;
} TransmogUiState;

static void
state_free(gpointer data)
{
	TransmogUiState *state;
	guint i;

	state = (TransmogUiState *)data;
	lf_ui_win_doll_set_preview(LF_EQUIP_SLOT_NONE, NULL);
	lf_transmog_preview_set(LF_EQUIP_SLOT_NONE, NULL);
	g_weak_ref_clear(&state->session);
	g_clear_pointer(&state->c_rows, g_ptr_array_unref);
	g_clear_object(&state->c_preview);
	for (i = 0; i < LF_UI_COLLECTIONS_ROWS; i++)
		g_free(state->c_row_text[i]);
	g_free(state->c_count);
	g_free(state->c_slot_text);
	g_free(state->c_info);
	g_clear_pointer(&state->t_items, g_ptr_array_unref);
	g_clear_pointer(&state->t_looks, g_ptr_array_unref);
	for (i = 0; i < LF_UI_TRANSMOG_ITEM_ROWS; i++)
		g_free(state->t_item_text[i]);
	for (i = 0; i < LF_UI_TRANSMOG_LOOK_ROWS; i++)
		g_free(state->t_look_text[i]);
	g_free(state->t_cost);
	g_free(state->t_message);
	g_free(state);
}

static TransmogUiState *
ui_state(LfUiManager *ui)
{
	return (TransmogUiState *)g_object_get_data(G_OBJECT(ui), TRANSMOG_UI_STATE_KEY);
}

static LfSession *
session_of(LfUiManager *ui)
{
	TransmogUiState *state;
	LfSession *session;

	state = ui_state(ui);
	if (state == NULL)
		return NULL;
	session = (LfSession *)g_weak_ref_get(&state->session);
	/* the weak ref hands a strong one: the session outlives this call */
	if (session != NULL)
		g_object_unref(session);
	return session;
}

static LfTransmog *
transmog_of(LfUiManager *ui)
{
	LfSession *session;

	session = session_of(ui);
	return session != NULL ? lf_transmog_get_for_session(session) : NULL;
}

/* =========================================================================
 * Frame helpers
 * ========================================================================= */

static LfUiFrame *
text_at(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *child;

	child = lf_ui_win_make(w, "FontString", name, panel, error);
	if (child == NULL)
		return NULL;
	lf_ui_win_place(child, x, y, width, LINE_H);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(child, FALSE);
	lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
	return child;
}

static LfUiFrame *
button_at(
	LfUiWindows   *w,
	LfUiFrame     *panel,
	const gchar   *name,
	const gchar   *text,
	gfloat         x,
	gfloat         y,
	gfloat         width,
	gfloat         height,
	LfUiWinAction  action,
	gint           id,
	GError       **error
){
	LfUiFrame *child;

	child = lf_ui_win_make(w, "Button", name, panel, error);
	if (child == NULL)
		return NULL;
	lf_ui_win_place(child, x, y, width, height);
	lf_ui_button_set_text(LF_UI_BUTTON(child), text);
	lf_ui_win_on_click(child, w, action, id);
	return child;
}

static void
set_button(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text,
	gboolean     shown
){
	LfUiFrame *button;

	button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (button == NULL)
		return;
	if (text != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), text);
	if (shown)
		lf_ui_frame_show(button);
	else
		lf_ui_frame_hide(button);
}

/* a window root with its panel and the dark back */
static LfUiFrame *
window_root(
	LfUiWindows  *w,
	const gchar  *name,
	LfUiFrame   **out_panel,
	GError      **error
){
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *back;
	g_autofree gchar *back_name = NULL;

	panel = NULL;
	root = lf_ui_win_make_root(w, name, 0.5f, &panel, error);
	if (root == NULL || panel == NULL)
		return NULL;
	back_name = g_strdup_printf("%sBack", name);
	back = lf_ui_win_make(w, "Texture", back_name, panel, error);
	if (back == NULL)
		return NULL;
	lf_ui_frame_set_all_points(back, NULL);
	lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.07f, 0.05f, 0.03f, 0.95f);
	lf_ui_frame_set_mouse_enabled(back, FALSE);
	*out_panel = panel;
	return root;
}

/* clears a text cache entry and stores @text (taken) */
static void
store(
	gchar **slot,
	gchar  *text
){
	g_free(*slot);
	*slot = text;
}

/* =========================================================================
 * The collections window
 * ========================================================================= */

static const gchar *
filter_label(LfAppearanceFilter filter)
{
	switch (filter) {
	case LF_APPEARANCE_FILTER_COLLECTED:
		return LF_N("Collected");
	case LF_APPEARANCE_FILTER_UNCOLLECTED:
		return LF_N("Missing");
	default:
		return LF_N("All");
	}
}

/* one row's text */
static gchar *
collection_row_text(
	LfAppearance *row,
	gboolean      selected
){
	g_autofree gchar *suffix = NULL;
	LfItemTier tier;

	tier = lf_appearance_get_tier(row);
	suffix = tier != LF_ITEM_TIER_NONE && lf_appearance_is_collected(row) ?
	         g_strdup_printf(" (%s)", lf_tr(lf_item_tier_get_label(tier))) : g_strdup("");
	return g_strdup_printf("%s%s %s%s%s", selected ? ">" : " ",
	                       lf_appearance_is_collected(row) ? "[x]" : "[ ]", lf_appearance_get_name(row),
	                       lf_appearance_is_favorite(row) ? " *" : "", suffix);
}

static void
collections_refresh(LfUiWindows *w)
{
	TransmogUiState *state;
	LfSession *session;
	LfTransmog *transmog;
	LfPlayer *player;
	LfEquipSlot slot;
	guint slot_total;
	guint slot_have;
	guint i;

	state = ui_state(w->ui);
	transmog = transmog_of(w->ui);
	session = session_of(w->ui);
	if (state == NULL || transmog == NULL)
		return;
	slot = browse_slots[state->c_slot].slot;

	/* --- the list and the counters --- */
	g_clear_pointer(&state->c_rows, g_ptr_array_unref);
	state->c_rows = lf_transmog_list(transmog, slot, state->c_filter);
	if (state->c_scroll + LF_UI_COLLECTIONS_ROWS > state->c_rows->len)
		state->c_scroll = state->c_rows->len > LF_UI_COLLECTIONS_ROWS ?
		                  state->c_rows->len - LF_UI_COLLECTIONS_ROWS : 0;
	if (state->c_selected >= (gint)state->c_rows->len)
		state->c_selected = -1;
	slot_have = lf_transmog_get_slot_count(transmog, slot, &slot_total);
	store(&state->c_count, g_strdup_printf(LF_TR("Collected %u of %u"), lf_transmog_get_count(transmog),
	                                       lf_transmog_get_total(transmog)));
	store(&state->c_slot_text, g_strdup_printf("%s: %u / %u", slot_label(slot), slot_have, slot_total));
	lf_ui_win_set_text(w, LF_UI_COLLECTIONS_WINDOW_NAME "Count", state->c_count);
	lf_ui_win_set_text(w, LF_UI_COLLECTIONS_WINDOW_NAME "SlotCount", state->c_slot_text);
	lf_ui_win_set_text(w, LF_UI_COLLECTIONS_WINDOW_NAME "SlotName", slot_label(slot));
	set_button(w, LF_UI_COLLECTIONS_WINDOW_NAME "Filter", lf_tr(filter_label(state->c_filter)), TRUE);
	for (i = 0; i < LF_UI_COLLECTIONS_ROWS; i++) {
		g_autofree gchar *name = NULL;
		guint index;

		index = state->c_scroll + i;
		name = g_strdup_printf("%sRow%u", LF_UI_COLLECTIONS_WINDOW_NAME, i);
		if (index < state->c_rows->len) {
			store(&state->c_row_text[i], collection_row_text((LfAppearance *)g_ptr_array_index(state->c_rows, index),
			                                                 (gint)index == state->c_selected));
			set_button(w, name, state->c_row_text[i], TRUE);
		} else {
			store(&state->c_row_text[i], NULL);
			set_button(w, name, NULL, FALSE);
		}
	}
	set_button(w, LF_UI_COLLECTIONS_WINDOW_NAME "Up", NULL, state->c_scroll > 0);
	set_button(w, LF_UI_COLLECTIONS_WINDOW_NAME "Down", NULL,
	           state->c_scroll + LF_UI_COLLECTIONS_ROWS < state->c_rows->len);

	/* --- the picked row --- */
	if (state->c_selected >= 0) {
		LfAppearance *row;

		row = (LfAppearance *)g_ptr_array_index(state->c_rows, state->c_selected);
		store(&state->c_info, g_strdup_printf("%s (%s)", lf_appearance_get_name(row),
		                                      lf_appearance_is_collected(row) ? LF_N("collected") : LF_N("not collected")));
		set_button(w, LF_UI_COLLECTIONS_WINDOW_NAME "Favorite",
		           lf_appearance_is_favorite(row) ? LF_N("Unfavourite") : LF_N("Favourite"),
		           lf_appearance_is_collected(row));
	} else {
		store(&state->c_info, NULL);
		set_button(w, LF_UI_COLLECTIONS_WINDOW_NAME "Favorite", NULL, FALSE);
	}
	lf_ui_win_set_text(w, LF_UI_COLLECTIONS_WINDOW_NAME "Info", state->c_info != NULL ? state->c_info : "");

	/* --- the doll: what is worn, or the preview of the picked look --- */
	player = session != NULL ? lf_session_get_player(session) : NULL;
	lf_ui_win_doll_refresh(w, LF_UI_COLLECTIONS_WINDOW_NAME "Doll", session, player,
	                       player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL, NULL, NULL);
}

/* the preview of the picked row on the doll (cleared without one) */
static void
collections_preview(
	LfUiWindows *w,
	LfAppearance *row
){
	g_autoptr(GError) error = NULL;
	TransmogUiState *state;
	LfSession *session;

	state = ui_state(w->ui);
	session = session_of(w->ui);
	g_clear_object(&state->c_preview);
	lf_ui_win_doll_set_preview(LF_EQUIP_SLOT_NONE, NULL);
	lf_transmog_preview_set(LF_EQUIP_SLOT_NONE, NULL);
	if (row == NULL || session == NULL || lf_transmog_is_hidden_id(lf_appearance_get_id(row)))
		return;
	state->c_preview = lf_transmog_new_look_item(lf_session_get_item_templates(session),
	                                             lf_appearance_get_id(row), &error);
	if (state->c_preview != NULL) {
		lf_ui_win_doll_set_preview(lf_appearance_get_slot(row), state->c_preview);
		/* gaps (G10): the first-person weapon and the Morrowind body show it too */
		lf_transmog_preview_set(lf_appearance_get_slot(row), state->c_preview);
	}
}

static void
collections_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	TransmogUiState *state;
	LfTransmog *transmog;

	(void)args;
	state = ui_state(w->ui);
	transmog = transmog_of(w->ui);
	if (state == NULL)
		return;
	if (id == ID_CLOSE) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_COLLECTIONS);
		return;
	}
	if (transmog == NULL)
		return;
	if (id == ID_C_SLOT_PREV || id == ID_C_SLOT_NEXT) {
		state->c_slot = (state->c_slot + (id == ID_C_SLOT_NEXT ? 1 : N_BROWSE_SLOTS - 1)) % N_BROWSE_SLOTS;
		state->c_scroll = 0;
		state->c_selected = -1;
		collections_preview(w, NULL);
	} else if (id == ID_C_FILTER) {
		state->c_filter = (LfAppearanceFilter)(((gint)state->c_filter + 1) % 3);
		state->c_scroll = 0;
		state->c_selected = -1;
		collections_preview(w, NULL);
	} else if (id == ID_C_UP) {
		state->c_scroll = state->c_scroll > LF_UI_COLLECTIONS_ROWS ? state->c_scroll - LF_UI_COLLECTIONS_ROWS : 0;
	} else if (id == ID_C_DOWN) {
		state->c_scroll += LF_UI_COLLECTIONS_ROWS;
	} else if (id == ID_C_FAVORITE) {
		if (state->c_selected >= 0 && state->c_rows != NULL && (guint)state->c_selected < state->c_rows->len) {
			LfAppearance *row;

			row = (LfAppearance *)g_ptr_array_index(state->c_rows, state->c_selected);
			lf_transmog_set_favorite(transmog, lf_appearance_get_id(row), !lf_appearance_is_favorite(row));
		}
	} else if (id >= ID_C_ROW && id < ID_C_ROW + (gint)LF_UI_COLLECTIONS_ROWS) {
		guint index;

		index = state->c_scroll + (guint)(id - ID_C_ROW);
		if (state->c_rows != NULL && index < state->c_rows->len) {
			state->c_selected = (gint)index;
			collections_preview(w, (LfAppearance *)g_ptr_array_index(state->c_rows, index));
		}
	}
	collections_refresh(w);
}

static void
collections_on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	TransmogUiState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w->ui);
	if (state != NULL) {
		state->c_selected = -1;
		state->c_scroll = 0;
	}
	collections_preview(w, NULL);
	collections_refresh(w);
	lf_ui_windows_state_unref(w);
}

/* closing drops the preview so no other doll shows it */
static void
collections_on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	TransmogUiState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w->ui);
	lf_ui_win_doll_set_preview(LF_EQUIP_SLOT_NONE, NULL);
	lf_transmog_preview_set(LF_EQUIP_SLOT_NONE, NULL);
	if (state != NULL)
		g_clear_object(&state->c_preview);
	lf_ui_windows_state_unref(w);
}

static gboolean
collections_build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = window_root(w, LF_UI_COLLECTIONS_WINDOW_NAME, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = text_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "Title", 8.0f, 6.0f, 120.0f, &local);
		if (child != NULL) {
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_N("Appearance Collection"));
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		}
		child = text_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "Count", 8.0f, 16.0f, 190.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.85f, 0.75f, 0.55f, 1.0f);
		child = text_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "SlotCount", 8.0f, 25.0f, 190.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.85f, 0.75f, 0.55f, 1.0f);
		button_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "SlotPrev", "<", 8.0f, 34.0f, 12.0f, 10.0f,
		          collections_action, ID_C_SLOT_PREV, &local);
		text_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "SlotName", 24.0f, 35.0f, 100.0f, &local);
		button_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "SlotNext", ">", 128.0f, 34.0f, 12.0f, 10.0f,
		          collections_action, ID_C_SLOT_NEXT, &local);
		button_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "Filter", LF_N("All"), 146.0f, 34.0f, 48.0f, 10.0f,
		          collections_action, ID_C_FILTER, &local);
		for (i = 0; i < LF_UI_COLLECTIONS_ROWS && local == NULL; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("%sRow%u", LF_UI_COLLECTIONS_WINDOW_NAME, i);
			button_at(w, panel, name, "", 8.0f, COLLECTION_ROWS_TOP + ROW_H * (gfloat)i, COLLECTION_ROW_W, 10.0f,
			          collections_action, ID_C_ROW + (gint)i, &local);
		}
		button_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "Up", LF_N("Up"), 8.0f, 168.0f, 30.0f, 10.0f,
		          collections_action, ID_C_UP, &local);
		button_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "Down", LF_N("Down"), 42.0f, 168.0f, 30.0f, 10.0f,
		          collections_action, ID_C_DOWN, &local);
		button_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "Favorite", LF_N("Favourite"), 76.0f, 168.0f, 60.0f, 10.0f,
		          collections_action, ID_C_FAVORITE, &local);
		child = text_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "Info", 8.0f, 182.0f, 190.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.8f, 0.85f, 1.0f, 1.0f);
		button_at(w, panel, LF_UI_COLLECTIONS_WINDOW_NAME "Close", LF_N("Close"), 260.0f, 190.0f, 52.0f, 9.0f,
		          collections_action, ID_CLOSE, &local);
		child = lf_ui_win_make(w, "Frame", LF_UI_COLLECTIONS_WINDOW_NAME "PaperDoll", panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, DOLL_X - 4.0f, DOLL_Y, 110.0f, 184.0f);
			lf_ui_win_doll_build(w, LF_UI_COLLECTIONS_WINDOW_NAME "Doll", child, &local);
		}
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_COLLECTIONS_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the collections window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, collections_on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, collections_on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

gboolean
lf_ui_transmog_open_collections(LfUiManager *ui)
{
	LfUiWindows *w;
	LfTransmog *transmog;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	transmog = transmog_of(ui);
	if (w == NULL || transmog == NULL || !lf_transmog_is_enabled(transmog))
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS)) {
		collections_refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS);
}

void
lf_ui_transmog_collections_set(
	LfUiManager         *ui,
	LfEquipSlot          slot,
	LfAppearanceFilter   filter
){
	TransmogUiState *state;
	LfUiWindows *w;
	guint i;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = ui_state(ui);
	if (state == NULL)
		return;
	for (i = 0; i < N_BROWSE_SLOTS; i++) {
		if (browse_slots[i].slot == slot)
			state->c_slot = i;
	}
	state->c_filter = CLAMP(filter, LF_APPEARANCE_FILTER_ALL, LF_APPEARANCE_FILTER_UNCOLLECTED);
	state->c_scroll = 0;
	state->c_selected = -1;
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS)) {
		collections_preview(w, NULL);
		collections_refresh(w);
	}
}

gboolean
lf_ui_transmog_collections_select(
	LfUiManager *ui,
	guint        row
){
	TransmogUiState *state;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = ui_state(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS) ||
	    state->c_rows == NULL || state->c_scroll + row >= state->c_rows->len)
		return FALSE;
	collections_action(w, ID_C_ROW + (gint)row, NULL);
	return TRUE;
}

/* =========================================================================
 * The transmog window
 * ========================================================================= */

static void
say(
	TransmogUiState *state,
	const gchar     *text
){
	g_free(state->t_message);
	state->t_message = g_strdup(text);
}

/* the picked item, NULL without one */
static LfItem *
picked_item(TransmogUiState *state)
{
	if (state->t_items == NULL || state->t_item < 0 || (guint)state->t_item >= state->t_items->len)
		return NULL;
	return (LfItem *)g_ptr_array_index(state->t_items, state->t_item);
}

/* the picked look, NULL without one */
static LfAppearance *
picked_look(TransmogUiState *state)
{
	if (state->t_looks == NULL || state->t_look < 0 || (guint)state->t_look >= state->t_looks->len)
		return NULL;
	return (LfAppearance *)g_ptr_array_index(state->t_looks, state->t_look);
}

/* the equipped items that have an appearance (a pair slot's one item once) */
static void
collect_items(
	TransmogUiState *state,
	LfSession       *session
){
	LfPlayer *player;
	LfEquipTable *equipment;
	guint slot;

	g_clear_pointer(&state->t_items, g_ptr_array_unref);
	state->t_items = g_ptr_array_new_with_free_func(g_object_unref);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	equipment = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	for (slot = 0; equipment != NULL && slot < LF_EQUIP_SLOT_COUNT; slot++) {
		g_autofree gchar *kind = NULL;
		LfItem *item;

		item = lf_equip_table_get_item(equipment, (LfEquipSlot)slot);
		if (item == NULL || g_ptr_array_find(state->t_items, item, NULL))
			continue;
		kind = lf_transmog_get_kind(item);
		if (kind != NULL)
			g_ptr_array_add(state->t_items, g_object_ref(item));
	}
}

static void
transmog_refresh(LfUiWindows *w)
{
	g_autofree gchar *gold = NULL;
	g_auto(GStrv) outfits = NULL;
	TransmogUiState *state;
	LfSession *session;
	LfTransmog *transmog;
	LfPlayer *player;
	LfItem *item;
	guint n_outfits;
	guint i;

	state = ui_state(w->ui);
	transmog = transmog_of(w->ui);
	session = session_of(w->ui);
	if (state == NULL || transmog == NULL)
		return;
	player = session != NULL ? lf_session_get_player(session) : NULL;

	/* --- the items --- */
	collect_items(state, session);
	if (state->t_item >= (gint)state->t_items->len)
		state->t_item = -1;
	if (state->t_item < 0 && state->t_items->len > 0)
		state->t_item = 0;
	item = picked_item(state);
	for (i = 0; i < LF_UI_TRANSMOG_ITEM_ROWS; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("%sItem%u", LF_UI_TRANSMOG_WINDOW_NAME, i);
		if (i < state->t_items->len) {
			LfItem *row_item;
			g_autofree gchar *item_name = NULL;

			row_item = (LfItem *)g_ptr_array_index(state->t_items, i);
			item_name = lf_item_get_name(row_item);
			store(&state->t_item_text[i], g_strdup_printf("%s%s%s", (gint)i == state->t_item ? ">" : " ", item_name,
			                                              lf_item_get_look(row_item) != NULL ? " *" : ""));
			set_button(w, name, state->t_item_text[i], TRUE);
		} else {
			store(&state->t_item_text[i], NULL);
			set_button(w, name, NULL, FALSE);
		}
	}

	/* --- the looks the picked item can take --- */
	g_clear_pointer(&state->t_looks, g_ptr_array_unref);
	state->t_looks = item != NULL ? lf_transmog_list_for_item(transmog, item) :
	                 g_ptr_array_new_with_free_func((GDestroyNotify)lf_appearance_unref);
	if (state->t_look >= (gint)state->t_looks->len)
		state->t_look = -1;
	if (state->t_scroll + LF_UI_TRANSMOG_LOOK_ROWS > state->t_looks->len)
		state->t_scroll = state->t_looks->len > LF_UI_TRANSMOG_LOOK_ROWS ?
		                  state->t_looks->len - LF_UI_TRANSMOG_LOOK_ROWS : 0;
	for (i = 0; i < LF_UI_TRANSMOG_LOOK_ROWS; i++) {
		g_autofree gchar *name = NULL;
		guint index;

		index = state->t_scroll + i;
		name = g_strdup_printf("%sLook%u", LF_UI_TRANSMOG_WINDOW_NAME, i);
		if (index < state->t_looks->len) {
			LfAppearance *look;

			look = (LfAppearance *)g_ptr_array_index(state->t_looks, index);
			store(&state->t_look_text[i], g_strdup_printf("%s%s", (gint)index == state->t_look ? ">" : " ",
			                                              lf_appearance_get_name(look)));
			set_button(w, name, state->t_look_text[i], TRUE);
		} else {
			store(&state->t_look_text[i], NULL);
			set_button(w, name, NULL, FALSE);
		}
	}
	set_button(w, LF_UI_TRANSMOG_WINDOW_NAME "Up", NULL, state->t_scroll > 0);
	set_button(w, LF_UI_TRANSMOG_WINDOW_NAME "Down", NULL,
	           state->t_scroll + LF_UI_TRANSMOG_LOOK_ROWS < state->t_looks->len);

	/* --- the cost and the buttons --- */
	if (item != NULL && picked_look(state) != NULL) {
		gint cost;

		cost = lf_transmog_get_cost(transmog, item, lf_appearance_get_id(picked_look(state)));
		store(&state->t_cost, cost > 0 ? g_strdup_printf(LF_TR("Cost: %d gold"), cost) : g_strdup(LF_TR("Free")));
	} else if (item != NULL && state->t_looks->len == 0) {
		store(&state->t_cost, g_strdup(LF_N("No collected look fits this.")));
	} else {
		store(&state->t_cost, NULL);
	}
	lf_ui_win_set_text(w, LF_UI_TRANSMOG_WINDOW_NAME "Cost", state->t_cost != NULL ? state->t_cost : "");
	set_button(w, LF_UI_TRANSMOG_WINDOW_NAME "Apply", NULL, item != NULL && picked_look(state) != NULL);
	set_button(w, LF_UI_TRANSMOG_WINDOW_NAME "Reset", NULL, item != NULL && lf_item_get_look(item) != NULL);
	gold = g_strdup_printf(LF_TR("Gold: %d"), player != NULL ? lf_entity_get_gold(LF_ENTITY(player)) : 0);
	lf_ui_win_set_text(w, LF_UI_TRANSMOG_WINDOW_NAME "Gold", gold);

	/* --- outfits: the saved ones, then a new one --- */
	outfits = lf_transmog_list_outfits(transmog);
	n_outfits = g_strv_length(outfits);
	if (state->t_outfit > n_outfits)
		state->t_outfit = n_outfits;
	lf_ui_win_set_text(w, LF_UI_TRANSMOG_WINDOW_NAME "OutfitName",
	                   state->t_outfit < n_outfits ? outfits[state->t_outfit] : LF_N("(new outfit)"));
	set_button(w, LF_UI_TRANSMOG_WINDOW_NAME "OutfitWear", NULL, state->t_outfit < n_outfits);
	set_button(w, LF_UI_TRANSMOG_WINDOW_NAME "OutfitDelete", NULL, state->t_outfit < n_outfits);
	lf_ui_win_set_text(w, LF_UI_TRANSMOG_WINDOW_NAME "Message", state->t_message != NULL ? state->t_message : "");
}

static void
transmog_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) outfits = NULL;
	TransmogUiState *state;
	LfTransmog *transmog;
	LfItem *item;
	guint n_outfits;

	(void)args;
	state = ui_state(w->ui);
	transmog = transmog_of(w->ui);
	if (state == NULL)
		return;
	if (id == ID_CLOSE) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TRANSMOG);
		return;
	}
	if (transmog == NULL)
		return;
	item = picked_item(state);
	outfits = lf_transmog_list_outfits(transmog);
	n_outfits = g_strv_length(outfits);
	if (id >= ID_T_ITEM && id < ID_T_ITEM + (gint)LF_UI_TRANSMOG_ITEM_ROWS) {
		state->t_item = id - ID_T_ITEM;
		state->t_look = -1;
		state->t_scroll = 0;
		say(state, NULL);
	} else if (id >= ID_T_LOOK && id < ID_T_LOOK + (gint)LF_UI_TRANSMOG_LOOK_ROWS) {
		state->t_look = (gint)state->t_scroll + (id - ID_T_LOOK);
	} else if (id == ID_T_UP) {
		state->t_scroll = state->t_scroll > LF_UI_TRANSMOG_LOOK_ROWS ? state->t_scroll - LF_UI_TRANSMOG_LOOK_ROWS : 0;
	} else if (id == ID_T_DOWN) {
		state->t_scroll += LF_UI_TRANSMOG_LOOK_ROWS;
	} else if ((id == ID_T_APPLY || id == ID_T_RESET) && item != NULL) {
		const gchar *look;

		look = id == ID_T_APPLY && picked_look(state) != NULL ? lf_appearance_get_id(picked_look(state)) : NULL;
		if (lf_transmog_apply(transmog, item, look, &error)) {
			say(state, id == ID_T_APPLY ? LF_N("The look is changed.") : LF_N("The item shows its own look again."));
			state->t_look = -1;
		} else {
			say(state, lf_tr(error->message));
		}
	} else if (id == ID_T_OUTFIT_PREV) {
		state->t_outfit = state->t_outfit > 0 ? state->t_outfit - 1 : n_outfits;
	} else if (id == ID_T_OUTFIT_NEXT) {
		state->t_outfit = state->t_outfit < n_outfits ? state->t_outfit + 1 : 0;
	} else if (id == ID_T_OUTFIT_SAVE) {
		g_autofree gchar *fresh = NULL;
		const gchar *name;
		guint n;

		/* a picked outfit is overwritten, the "new" slot names itself */
		name = state->t_outfit < n_outfits ? outfits[state->t_outfit] : NULL;
		if (name == NULL) {
			for (n = 1; n <= LF_TRANSMOG_MAX_OUTFITS + 1; n++) {
				g_free(fresh);
				fresh = g_strdup_printf("Outfit %u", n);
				if (!g_strv_contains((const gchar *const *)outfits, fresh))
					break;
			}
			name = fresh;
		}
		if (lf_transmog_save_outfit(transmog, name, &error))
			say(state, LF_N("The outfit is saved."));
		else
			say(state, lf_tr(error->message));
	} else if (id == ID_T_OUTFIT_WEAR && state->t_outfit < n_outfits) {
		guint applied;
		guint skipped;

		if (lf_transmog_apply_outfit(transmog, outfits[state->t_outfit], &applied, &skipped, &error)) {
			g_autofree gchar *text = g_strdup_printf(LF_TR("Outfit worn: %u changed, %u skipped."), applied, skipped);

			say(state, text);
		} else {
			say(state, lf_tr(error->message));
		}
	} else if (id == ID_T_OUTFIT_DELETE && state->t_outfit < n_outfits) {
		lf_transmog_remove_outfit(transmog, outfits[state->t_outfit]);
		say(state, LF_N("The outfit is deleted."));
	}
	transmog_refresh(w);
}

static void
transmog_on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	TransmogUiState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w->ui);
	if (state != NULL) {
		state->t_item = -1;
		state->t_look = -1;
		state->t_scroll = 0;
		g_clear_pointer(&state->t_message, g_free);
	}
	transmog_refresh(w);
	lf_ui_windows_state_unref(w);
}

static gboolean
transmog_build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = window_root(w, LF_UI_TRANSMOG_WINDOW_NAME, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = text_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Title", 8.0f, 6.0f, 120.0f, &local);
		if (child != NULL) {
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_N("Transmogrifier"));
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		}
		child = text_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Gold", 200.0f, 6.0f, 110.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.85f, 0.75f, 0.55f, 1.0f);
		for (i = 0; i < LF_UI_TRANSMOG_ITEM_ROWS && local == NULL; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("%sItem%u", LF_UI_TRANSMOG_WINDOW_NAME, i);
			button_at(w, panel, name, "", 8.0f, ITEM_ROWS_TOP + ITEM_ROW_H * (gfloat)i, 146.0f, 10.0f,
			          transmog_action, ID_T_ITEM + (gint)i, &local);
		}
		text_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "LooksTitle", 160.0f, 22.0f, 150.0f, &local);
		for (i = 0; i < LF_UI_TRANSMOG_LOOK_ROWS && local == NULL; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("%sLook%u", LF_UI_TRANSMOG_WINDOW_NAME, i);
			button_at(w, panel, name, "", 160.0f, LOOK_ROWS_TOP + LOOK_ROW_H * (gfloat)i, 152.0f, 10.0f,
			          transmog_action, ID_T_LOOK + (gint)i, &local);
		}
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Up", LF_N("Up"), 160.0f, 111.0f, 26.0f, 10.0f,
		          transmog_action, ID_T_UP, &local);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Down", LF_N("Down"), 190.0f, 111.0f, 30.0f, 10.0f,
		          transmog_action, ID_T_DOWN, &local);
		child = text_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Cost", 160.0f, 124.0f, 152.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.80f, 0.20f, 1.0f);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Apply", LF_N("Apply"), 160.0f, 134.0f, 44.0f, 10.0f,
		          transmog_action, ID_T_APPLY, &local);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Reset", LF_N("Reset"), 208.0f, 134.0f, 44.0f, 10.0f,
		          transmog_action, ID_T_RESET, &local);
		text_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "OutfitsTitle", 160.0f, 148.0f, 150.0f, &local);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "OutfitPrev", "<", 160.0f, 158.0f, 12.0f, 10.0f,
		          transmog_action, ID_T_OUTFIT_PREV, &local);
		text_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "OutfitName", 176.0f, 159.0f, 120.0f, &local);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "OutfitNext", ">", 300.0f, 158.0f, 12.0f, 10.0f,
		          transmog_action, ID_T_OUTFIT_NEXT, &local);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "OutfitSave", LF_N("Save"), 160.0f, 171.0f, 36.0f, 10.0f,
		          transmog_action, ID_T_OUTFIT_SAVE, &local);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "OutfitWear", LF_N("Wear"), 200.0f, 171.0f, 36.0f, 10.0f,
		          transmog_action, ID_T_OUTFIT_WEAR, &local);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "OutfitDelete", LF_N("Delete"), 240.0f, 171.0f, 40.0f, 10.0f,
		          transmog_action, ID_T_OUTFIT_DELETE, &local);
		child = text_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Message", 8.0f, 188.0f, 240.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.8f, 0.85f, 1.0f, 1.0f);
		button_at(w, panel, LF_UI_TRANSMOG_WINDOW_NAME "Close", LF_N("Close"), 260.0f, 188.0f, 52.0f, 10.0f,
		          transmog_action, ID_CLOSE, &local);
	}
	if (local == NULL && panel != NULL) {
		lf_ui_win_set_text(w, LF_UI_TRANSMOG_WINDOW_NAME "LooksTitle", LF_N("Looks it can take"));
		lf_ui_win_set_text(w, LF_UI_TRANSMOG_WINDOW_NAME "OutfitsTitle", LF_N("Outfits"));
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_TRANSMOG_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the transmog window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, transmog_on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

gboolean
lf_ui_transmog_open(
	LfUiManager *ui,
	gboolean     anywhere
){
	LfUiWindows *w;
	LfTransmog *transmog;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	transmog = transmog_of(ui);
	if (w == NULL || transmog == NULL || !lf_transmog_is_enabled(transmog))
		return FALSE;
	if (!anywhere && !lf_transmog_service_available(transmog)) {
		lf_ui_hud_add_message(ui, LF_TR("Only a tailor or an armourer can change how your things look."));
		return FALSE;
	}
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG)) {
		transmog_refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TRANSMOG);
}

gboolean
lf_ui_transmog_select_item(
	LfUiManager *ui,
	guint        row
){
	TransmogUiState *state;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = ui_state(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG) ||
	    state->t_items == NULL || row >= state->t_items->len)
		return FALSE;
	transmog_action(w, ID_T_ITEM + (gint)row, NULL);
	return TRUE;
}

gboolean
lf_ui_transmog_select_look(
	LfUiManager *ui,
	guint        row
){
	TransmogUiState *state;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = ui_state(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG) ||
	    state->t_looks == NULL || state->t_scroll + row >= state->t_looks->len)
		return FALSE;
	transmog_action(w, ID_T_LOOK + (gint)row, NULL);
	return TRUE;
}

/* =========================================================================
 * Actions, texts, install
 * ========================================================================= */

gboolean
lf_ui_transmog_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (action == NULL)
		return FALSE;
	if (strcmp(action, "collections") == 0) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_COLLECTIONS);
		else
			lf_ui_transmog_open_collections(ui);
		return TRUE;
	}
	if (strcmp(action, "transmog") == 0) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TRANSMOG);
		else
			lf_ui_transmog_open(ui, FALSE);
		return TRUE;
	}
	return FALSE;
}

const gchar *
lf_ui_transmog_get_line(
	LfUiManager   *ui,
	LfUiWindowKind kind,
	const gchar   *part,
	guint          row
){
	TransmogUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(part != NULL, NULL);

	state = ui_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, kind))
		return NULL;
	if (kind == LF_UI_WINDOW_KIND_COLLECTIONS) {
		if (strcmp(part, "row") == 0 && row < LF_UI_COLLECTIONS_ROWS)
			return state->c_row_text[row];
		if (strcmp(part, "count") == 0)
			return state->c_count;
		if (strcmp(part, "slot") == 0)
			return state->c_slot_text;
		if (strcmp(part, "message") == 0)
			return state->c_info;
	} else if (kind == LF_UI_WINDOW_KIND_TRANSMOG) {
		if (strcmp(part, "item") == 0 && row < LF_UI_TRANSMOG_ITEM_ROWS)
			return state->t_item_text[row];
		if (strcmp(part, "look") == 0 && row < LF_UI_TRANSMOG_LOOK_ROWS)
			return state->t_look_text[row];
		if (strcmp(part, "cost") == 0)
			return state->t_cost;
		if (strcmp(part, "message") == 0)
			return state->t_message;
	}
	return NULL;
}

/* the HUD's words for what is collected (the core posts a session
 * message; the windows refresh) */
static void
on_changed(
	LfTransmog *transmog,
	gpointer    user_data
){
	LfUiManager *ui;
	LfUiWindows *w;

	(void)transmog;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS))
		collections_refresh(w);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG))
		transmog_refresh(w);
}

gboolean
lf_ui_transmog_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	TransmogUiState *state;
	LfUiWindows *w;
	LfTransmog *transmog;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (ui_state(ui) != NULL)
		return TRUE;
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "transmog: the windows are not installed");
		return FALSE;
	}
	state = g_new0(TransmogUiState, 1);
	g_weak_ref_init(&state->session, session);
	state->c_selected = -1;
	state->t_item = -1;
	state->t_look = -1;
	g_object_set_data_full(G_OBJECT(ui), TRANSMOG_UI_STATE_KEY, state, state_free);
	if (!collections_build(w, error) || !transmog_build(w, error))
		return FALSE;
	transmog = lf_transmog_get_for_session(session);
	if (transmog != NULL)
		g_signal_connect_object(transmog, "changed", G_CALLBACK(on_changed), ui, 0);
	return TRUE;
}
