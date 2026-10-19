/*
 * lf-ui-action-bars.c - the action bars on the HUD
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  The frame tree HudActionBars (stratum low; raised to
 * the full-screen dialog stratum while content is carried or a window
 * of the bars is open, so the buttons are drop targets above every
 * window):
 *
 *   HudActionBar<B>               the bar's strip, centred at the bottom,
 *                                 the first lowest, the others above it
 *     HudActionBar<B>Slot<S>      a button: OnClick uses it (or drops the
 *                                 carried content on it), OnDragStart
 *                                 picks its content up, OnDragStop drops
 *                                 it, OnEnter / OnLeave track the hover
 *       ...Back                   the button's face (per skin)
 *       ...Icon                   the content's icon
 *       ...Text                   the name's first letters without an icon
 *       ...Shade                  grey: cannot be used, or content gone
 *       ...Cooldown               the part of the cooldown left (from the
 *                                 top, shrinking)
 *       ...Glow                   gold: on (a set worn, a macro running)
 *       ...Glyph, ...Key          the bound key (a gamepad glyph's disc)
 *       ...Count                  items carried, charges
 *   HudActionBar1Page             the first bar's page ("2")
 *   HudActionBarsCursor(+Text)    the carried content at the pointer
 *   HudActionBarsHint             the quick-keybind hint
 *
 * The spellbook's rows and the inventory's own item rows get OnDragStart
 * and OnDragStop scripts here, so spells and items drag onto the bars.
 * The state lives on the manager as object data.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "ui/windows/actionbar/lf-ui-actionbar-private.h"
#include "ui/windows/gear/lf-ui-gear-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define BARS_STATE_KEY   "lf-ui-action-bars"
#define SLOT_GAP         (1.0f)
#define BAR_BOTTOM       (2.0f)
#define BAR_ROW_GAP      (2.0f)
#define ICON_INSET       (1.0f)

/* what is on the pointer */
typedef enum {
	CARRY_NONE,
	CARRY_CONTENT,   /* a spell, an item, a macro ... (kind, id) */
	CARRY_SLOT       /* a button's content (from_bar, from_index) */
} CarryKind;

typedef struct {
	GWeakRef          session;
	GWeakRef          input;
	gboolean          raised;
	gfloat            pointer[2];
	gboolean          hover;
	guint             hover_bar;
	guint             hover_index;
	CarryKind         carry;
	LfActionSlotKind  carry_kind;
	gchar            *carry_id;
	guint             from_bar;
	guint             from_index;
	gchar            *hint;
	/* M8 (U8.4): the HUD layout's move of the bars (canvas units) */
	gfloat            offset[2];
} BarsState;

static void
bars_state_free(gpointer data)
{
	BarsState *state;

	state = (BarsState *)data;
	g_weak_ref_clear(&state->session);
	g_weak_ref_clear(&state->input);
	g_free(state->carry_id);
	g_free(state->hint);
	g_free(state);
}

static BarsState *
bars_state(LfUiManager *ui)
{
	return (BarsState *)g_object_get_data(G_OBJECT(ui), BARS_STATE_KEY);
}

static LfActionBars *
session_bars(LfSession *session)
{
	return session != NULL ? lf_action_bars_get_for_session(session) : NULL;
}

static gchar *
slot_name(
	guint        bar,
	guint        index,
	const gchar *part
){
	return g_strdup_printf("HudActionBar%uSlot%u%s", bar + 1, index + 1, part != NULL ? part : "");
}

static LfUiFrame *
slot_part(
	LfUiManager *ui,
	guint        bar,
	guint        index,
	const gchar *part
){
	g_autofree gchar *name = slot_name(bar, index, part);

	return lf_ui_manager_get_frame(ui, name);
}

static gboolean
is_classic(LfUiManager *ui)
{
	LfUiSkin *skin;

	skin = lf_ui_manager_get_skin(ui);
	return skin == NULL || lf_ui_skin_get_kind(skin) == LF_UI_SKIN_KIND_CLASSIC;
}

/* --- the carried content --- */

static void
clear_carry(BarsState *state)
{
	state->carry = CARRY_NONE;
	g_clear_pointer(&state->carry_id, g_free);
}

gboolean
lf_ui_action_bars_pick_up(
	LfUiManager      *ui,
	LfActionSlotKind  kind,
	const gchar      *id
){
	BarsState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = bars_state(ui);
	if (state == NULL || id == NULL || *id == '\0')
		return FALSE;
	clear_carry(state);
	state->carry = CARRY_CONTENT;
	state->carry_kind = kind;
	state->carry_id = g_strdup(id);
	return TRUE;
}

gboolean
lf_ui_action_bars_pick_up_slot(
	LfUiManager *ui,
	guint        bar,
	guint        index
){
	g_autoptr(LfSession) session = NULL;
	BarsState *state;
	LfActionBars *bars;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = bars_state(ui);
	if (state == NULL)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&state->session);
	bars = session_bars(session);
	if (bars == NULL || lf_action_bars_get_kind(bars, bar, index, NULL) == NULL)
		return FALSE;
	clear_carry(state);
	state->carry = CARRY_SLOT;
	state->from_bar = bar;
	state->from_index = index;
	return TRUE;
}

gboolean
lf_ui_action_bars_is_carrying(LfUiManager *ui)
{
	BarsState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	state = bars_state(ui);
	return state != NULL && state->carry != CARRY_NONE;
}

void
lf_ui_action_bars_cancel_carry(LfUiManager *ui)
{
	BarsState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	state = bars_state(ui);
	if (state != NULL)
		clear_carry(state);
}

/* places what is carried on (bar, index); refusals to the message line */
static gboolean
drop_on(
	LfUiManager *ui,
	BarsState   *state,
	guint        bar,
	guint        index
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfActionBars *bars;
	gboolean ok;

	session = (LfSession *)g_weak_ref_get(&state->session);
	bars = session_bars(session);
	ok = FALSE;
	if (bars != NULL && state->carry == CARRY_SLOT)
		ok = lf_action_bars_move(bars, state->from_bar, state->from_index, bar, index);
	else if (bars != NULL && state->carry == CARRY_CONTENT) {
		ok = lf_action_bars_place(bars, bar, index, state->carry_kind, state->carry_id, &error);
		if (!ok && session != NULL)
			lf_session_post_message(session, error->message);
	}
	clear_carry(state);
	(void)ui;
	return ok;
}

gboolean
lf_ui_action_bars_drop_at(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
){
	BarsState *state;
	guint bar;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = bars_state(ui);
	if (state == NULL || state->carry == CARRY_NONE)
		return FALSE;
	if (lf_ui_action_bars_slot_at(ui, x, y, &bar, &index))
		return drop_on(ui, state, bar, index);
	/* dragged off the bars: a button's content is taken off */
	if (state->carry == CARRY_SLOT) {
		g_autoptr(LfSession) session = NULL;

		session = (LfSession *)g_weak_ref_get(&state->session);
		if (session_bars(session) != NULL)
			lf_action_bars_clear_slot(session_bars(session), state->from_bar, state->from_index);
	}
	clear_carry(state);
	return FALSE;
}

/* --- geometry --- */

gboolean
lf_ui_action_bars_get_slot_rect(
	LfUiManager *ui,
	guint        bar,
	guint        index,
	LfUiRect    *out
){
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (bar >= LF_ACTION_BARS_MAX || index >= LF_ACTION_BAR_SLOTS)
		return FALSE;
	frame = slot_part(ui, bar, index, NULL);
	return frame != NULL && lf_ui_frame_is_visible(frame) && lf_ui_frame_get_rect(frame, out);
}

gboolean
lf_ui_action_bars_slot_at(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y,
	guint       *out_bar,
	guint       *out_index
){
	guint bar;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	for (bar = 0; bar < LF_ACTION_BARS_MAX; bar++) {
		for (index = 0; index < LF_ACTION_BAR_SLOTS; index++) {
			LfUiRect rect;

			if (!lf_ui_action_bars_get_slot_rect(ui, bar, index, &rect))
				continue;
			if (x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height) {
				if (out_bar != NULL)
					*out_bar = bar;
				if (out_index != NULL)
					*out_index = index;
				return TRUE;
			}
		}
	}
	return FALSE;
}

gboolean
lf_ui_action_bars_wheel(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y,
	gfloat       delta
){
	g_autoptr(LfSession) session = NULL;
	BarsState *state;
	guint bar;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = bars_state(ui);
	if (state == NULL || delta == 0.0f || !lf_ui_action_bars_slot_at(ui, x, y, &bar, NULL))
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session_bars(session) == NULL)
		return FALSE;
	lf_action_bars_turn_page(session_bars(session), bar, delta < 0.0f);
	return TRUE;
}

gboolean
lf_ui_action_bars_assist_pointer(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y,
	gfloat      *out_x,
	gfloat      *out_y
){
	gfloat best;
	gboolean found;
	guint bar;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(out_x != NULL && out_y != NULL, FALSE);

	*out_x = x;
	*out_y = y;
	best = LF_UI_ACTION_BARS_ASSIST_RADIUS;
	found = FALSE;
	for (bar = 0; bar < LF_ACTION_BARS_MAX; bar++) {
		for (index = 0; index < LF_ACTION_BAR_SLOTS; index++) {
			LfUiRect rect;
			gfloat cx;
			gfloat cy;
			gfloat d;

			if (!lf_ui_action_bars_get_slot_rect(ui, bar, index, &rect))
				continue;
			cx = rect.x + rect.width * 0.5f;
			cy = rect.y + rect.height * 0.5f;
			d = sqrtf((cx - x) * (cx - x) + (cy - y) * (cy - y));
			if (d < best) {
				best = d;
				*out_x = cx;
				*out_y = cy;
				found = TRUE;
			}
		}
	}
	return found;
}

/* --- scripts of the buttons --- */

typedef struct {
	LfUiManager *ui;   /* borrowed: frames never outlive their manager */
	guint        bar;
	guint        index;
} SlotRef;

static gfloat
arg_float(
	LfHookEvent *args,
	const gchar *field
){
	return args != NULL ? (gfloat)lf_hook_event_get_double(args, field, 0.0) : 0.0f;
}

static void
on_slot_click(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	SlotRef *ref;
	BarsState *state;
	LfActionBars *bars;

	(void)frame;
	(void)slot;
	(void)args;
	ref = (SlotRef *)user_data;
	state = bars_state(ref->ui);
	if (state == NULL)
		return;
	if (state->carry != CARRY_NONE) {
		drop_on(ref->ui, state, ref->bar, ref->index);
		return;
	}
	/* the bars' windows edit the bars; the buttons act only in play */
	if (lf_ui_windows_any_open(ref->ui))
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	bars = session_bars(session);
	if (bars == NULL || lf_action_bars_get_kind(bars, ref->bar, ref->index, NULL) == NULL)
		return;
	if (!lf_action_bars_use(bars, ref->bar, ref->index, &error))
		lf_session_post_message(session, error->message);
}

static void
on_slot_drag_start(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	SlotRef *ref;

	(void)frame;
	(void)slot;
	(void)args;
	ref = (SlotRef *)user_data;
	lf_ui_action_bars_pick_up_slot(ref->ui, ref->bar, ref->index);
}

static void
on_drag_stop(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	lf_ui_action_bars_drop_at(LF_UI_MANAGER(user_data), arg_float(args, "x"), arg_float(args, "y"));
}

static void
on_slot_enter(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	SlotRef *ref;
	BarsState *state;

	(void)frame;
	(void)slot;
	(void)args;
	ref = (SlotRef *)user_data;
	state = bars_state(ref->ui);
	if (state == NULL)
		return;
	state->hover = TRUE;
	state->hover_bar = ref->bar;
	state->hover_index = ref->index;
}

static void
on_slot_leave(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	SlotRef *ref;
	BarsState *state;

	(void)frame;
	(void)slot;
	(void)args;
	ref = (SlotRef *)user_data;
	state = bars_state(ref->ui);
	if (state != NULL && state->hover && state->hover_bar == ref->bar && state->hover_index == ref->index)
		state->hover = FALSE;
}

/* a spellbook row drags its spell */
static void
on_spell_drag_start(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiManager *ui;
	LfUiWindows *w;
	LfSpellbook *book;
	LfEffectBundleSettings *spell;
	BarsState *state;
	const gchar *name;
	guint row;
	gint index;

	(void)slot;
	(void)args;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	state = bars_state(ui);
	name = lf_ui_frame_get_name(frame);
	if (w == NULL || state == NULL || name == NULL || !g_str_has_prefix(name, "SpellbookWindowSpell") ||
	    !g_ascii_isdigit(name[strlen("SpellbookWindowSpell")]))
		return;
	row = (guint)g_ascii_strtoull(name + strlen("SpellbookWindowSpell"), NULL, 10);
	index = lf_ui_spellbook_window_get_row_spell(w, row);
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (index < 0 || session == NULL || lf_session_get_player(session) == NULL)
		return;
	book = lf_entity_get_spellbook(LF_ENTITY(lf_session_get_player(session)));
	spell = book != NULL ? lf_spellbook_get_spell(book, (guint)index) : NULL;
	if (spell != NULL && spell->name != NULL)
		lf_ui_action_bars_pick_up(ui, LF_ACTION_SLOT_KIND_SPELL, spell->name);
}

/* an inventory row drags its item */
static void
on_item_drag_start(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autofree gchar *uid = NULL;
	LfUiWinInventory *view;
	LfUiManager *ui;
	LfUiWindows *w;
	const gchar *name;
	const gchar *digits;
	guint row;

	(void)slot;
	(void)args;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	name = lf_ui_frame_get_name(frame);
	if (w == NULL || name == NULL)
		return;
	digits = name + strlen(LF_UI_INVENTORY_WINDOW_NAME "LocalItem");
	if (!g_ascii_isdigit(*digits))
		return;
	row = (guint)g_ascii_strtoull(digits, NULL, 10);
	view = &w->inv[0];
	if (view->local == NULL || view->local_scroll + row >= view->local->len)
		return;
	uid = g_strdup_printf("%" G_GUINT64_FORMAT,
	                      lf_item_get_uid((LfItem *)g_ptr_array_index(view->local, view->local_scroll + row)));
	lf_ui_action_bars_pick_up(ui, LF_ACTION_SLOT_KIND_ITEM, uid);
}

/* --- the update --- */

/* the icon source of an icon name ("spell:N" or a texture source) */
static gchar *
icon_source(
	LfUiWindows *w,
	const gchar *icon
){
	if (icon == NULL || *icon == '\0')
		return NULL;
	if (g_str_has_prefix(icon, "spell:"))
		return lf_ui_magic_icon_source(w, (gint)g_ascii_strtoll(icon + strlen("spell:"), NULL, 10));
	return g_strdup(icon);
}

/*
 * the gamepad glyph's colour: Xbox style (A green, B red, X blue, Y
 * yellow), or PlayStation's (Cross blue, Circle red, Square pink,
 * Triangle green) while a PlayStation pad is connected; grey otherwise.
 * A chord takes its button's colour.
 */
static void
glyph_colour(
	LfUiManager *ui,
	const gchar *key,
	gfloat      *rgb
){
	LfController *controller;
	const gchar *plus;

	controller = lf_controller_get_for_ui(ui);
	plus = key != NULL ? strchr(key, '+') : NULL;
	if (plus != NULL)
		key = plus + 1;
	rgb[0] = rgb[1] = rgb[2] = 0.45f;
	if (controller != NULL && lf_controller_family_is_playstation(lf_controller_get_family(controller))) {
		if (g_strcmp0(key, "PadA") == 0) {
			rgb[0] = 0.25f; rgb[1] = 0.5f; rgb[2] = 0.9f;
		} else if (g_strcmp0(key, "PadB") == 0) {
			rgb[0] = 0.85f; rgb[1] = 0.25f; rgb[2] = 0.3f;
		} else if (g_strcmp0(key, "PadX") == 0) {
			rgb[0] = 0.85f; rgb[1] = 0.45f; rgb[2] = 0.7f;
		} else if (g_strcmp0(key, "PadY") == 0) {
			rgb[0] = 0.2f; rgb[1] = 0.75f; rgb[2] = 0.55f;
		}
		return;
	}
	if (g_strcmp0(key, "PadA") == 0) {
		rgb[0] = 0.2f; rgb[1] = 0.7f; rgb[2] = 0.25f;
	} else if (g_strcmp0(key, "PadB") == 0) {
		rgb[0] = 0.8f; rgb[1] = 0.2f; rgb[2] = 0.2f;
	} else if (g_strcmp0(key, "PadX") == 0) {
		rgb[0] = 0.2f; rgb[1] = 0.4f; rgb[2] = 0.85f;
	} else if (g_strcmp0(key, "PadY") == 0) {
		rgb[0] = 0.85f; rgb[1] = 0.75f; rgb[2] = 0.15f;
	}
}

/* the key bound to a button, NULL for none; a gamepad key while it is in use */
static const gchar *
slot_key(
	LfSession *session,
	LfInput   *input,
	guint      bar,
	guint      index
){
	g_autofree gchar *action = NULL;
	LfKeyBindings *bindings;
	const gchar *key;
	gboolean pad;

	bindings = session != NULL ? lf_key_bindings_get_for_session(session) : NULL;
	if (bindings == NULL)
		return NULL;
	action = lf_action_bars_get_action_name(bar, index);
	pad = input != NULL && lf_input_get_last_device(input) == LF_INPUT_DEVICE_GAMEPAD;
	key = lf_key_bindings_get_key_for_device(bindings, action, pad);
	if (key == NULL)
		key = lf_key_bindings_get_key_for_device(bindings, action, !pad);
	return key;
}

static void
set_text(
	LfUiFrame   *frame,
	const gchar *text
){
	if (frame != NULL && LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
}

static void
show(
	LfUiFrame *frame,
	gboolean   shown
){
	if (frame == NULL)
		return;
	if (shown)
		lf_ui_frame_show(frame);
	else
		lf_ui_frame_hide(frame);
}

/* one button from the model */
static void
update_slot(
	LfUiManager  *ui,
	LfUiWindows  *w,
	LfSession    *session,
	LfActionBars *bars,
	LfInput      *input,
	guint         bar,
	guint         index
){
	g_autofree gchar *label = NULL;
	g_autofree gchar *icon = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *key_label = NULL;
	LrgActionSlotState state;
	LfUiFrame *part;
	const gchar *key;
	gboolean filled;
	gdouble fraction;

	label = lf_action_bars_describe(bars, bar, index, &icon);
	filled = label != NULL;
	if (filled)
		lf_action_bars_query(bars, bar, index, &state);
	else
		lrg_action_slot_state_init(&state);

	/* --- the face and the content --- */
	source = filled ? icon_source(w, icon) : NULL;
	part = slot_part(ui, bar, index, LF_N("Icon"));
	if (part != NULL && LF_IS_UI_TEXTURE(part)) {
		lf_ui_texture_set_source(LF_UI_TEXTURE(part), source);
		show(part, source != NULL);
	}
	part = slot_part(ui, bar, index, LF_N("Text"));
	if (part != NULL) {
		g_autofree gchar *initials = NULL;

		/* without an icon: the name's first letters */
		initials = filled && source == NULL ? g_utf8_substring(label, 0, MIN(g_utf8_strlen(label, -1), 3)) : NULL;
		set_text(part, initials);
		show(part, initials != NULL);
	}

	/* --- M11: an item's tier border --- */
	{
		g_autofree gchar *button_name = NULL;
		LfActionSlotKind kind;
		const gchar *id;
		LfItem *item;

		item = NULL;
		id = filled ? lf_action_bars_get_kind(bars, bar, index, &kind) : NULL;
		if (id != NULL && kind == LF_ACTION_SLOT_KIND_ITEM && lf_session_get_player(session) != NULL)
			item = lf_item_collection_find(lf_entity_get_items(LF_ENTITY(lf_session_get_player(session))),
			                               g_ascii_strtoull(id, NULL, 10));
		button_name = slot_name(bar, index, NULL);
		lf_ui_gear_border_show(w, button_name, item);
		/* M21 (U21.3): an item on the bar shows its tooltip */
		{
			LfUiFrame *slot_button;

			slot_button = lf_ui_manager_get_frame(ui, button_name);
			if (slot_button != NULL) {
				if (item != NULL)
					lf_ui_item_tooltip_bind(slot_button, item, LF_TOOLTIP_SOURCE_ACTION_BAR, NULL, -1);
				else
					lf_ui_item_tooltip_unbind(slot_button);
			}
		}
	}

	/* --- the shades --- */
	show(slot_part(ui, bar, index, LF_N("Shade")), filled && (!state.available || !state.usable));
	fraction = filled ? lrg_action_slot_state_get_cooldown_fraction(&state) : 0.0;
	part = slot_part(ui, bar, index, LF_N("Cooldown"));
	if (part != NULL) {
		gfloat height;

		height = (LF_UI_ACTION_BARS_SLOT_SIZE - 2.0f * ICON_INSET) * (gfloat)fraction;
		lf_ui_frame_set_size(part, LF_UI_ACTION_BARS_SLOT_SIZE - 2.0f * ICON_INSET, MAX(height, 0.5f));
		show(part, fraction > 0.0);
	}
	show(slot_part(ui, bar, index, LF_N("Glow")), filled && state.active);

	/* --- the key (a glyph's disc for a gamepad key) --- */
	key = slot_key(session, input, bar, index);
	key_label = key != NULL ? lf_controller_ui_key_label(ui, key, TRUE) : NULL;
	set_text(slot_part(ui, bar, index, LF_N("Key")), key_label);
	part = slot_part(ui, bar, index, LF_N("Glyph"));
	if (part != NULL && LF_IS_UI_TEXTURE(part)) {
		gboolean glyph;

		glyph = key != NULL && lf_key_bindings_key_is_gamepad(key);
		if (glyph) {
			gfloat rgb[3];

			glyph_colour(ui, key, rgb);
			lf_ui_texture_set_color(LF_UI_TEXTURE(part), rgb[0], rgb[1], rgb[2], 0.9f);
		}
		show(part, glyph);
	}

	/* --- the count --- */
	part = slot_part(ui, bar, index, LF_N("Count"));
	if (part != NULL) {
		g_autofree gchar *count = NULL;

		if (filled && state.count >= 0 && (state.count != 1 || !state.available))
			count = g_strdup_printf("%d", state.count);
		set_text(part, count);
		show(part, count != NULL);
	}
}

static void
update_cursor(
	LfUiManager  *ui,
	LfUiWindows  *w,
	BarsState    *state,
	LfActionBars *bars
){
	g_autofree gchar *label = NULL;
	g_autofree gchar *icon = NULL;
	g_autofree gchar *source = NULL;
	LfUiFrame *cursor;
	LfUiFrame *text;

	cursor = lf_ui_manager_get_frame(ui, "HudActionBarsCursor");
	text = lf_ui_manager_get_frame(ui, "HudActionBarsCursorText");
	if (cursor == NULL || text == NULL)
		return;
	if (state->carry == CARRY_NONE || bars == NULL) {
		lf_ui_frame_hide(cursor);
		lf_ui_frame_hide(text);
		return;
	}
	if (state->carry == CARRY_SLOT) {
		label = lf_action_bars_describe(bars, state->from_bar, state->from_index, &icon);
	} else if (state->carry_kind == LF_ACTION_SLOT_KIND_SPELL) {
		g_autoptr(LfSession) session = (LfSession *)g_weak_ref_get(&state->session);
		LfEffectBundleSettings *spell;

		spell = session != NULL ? lf_player_actions_find_spell(session, state->carry_id) : NULL;
		label = g_strdup(state->carry_id);
		icon = spell != NULL ? g_strdup_printf("spell:%d", spell->icon_index) : NULL;
	} else {
		label = g_strdup(state->carry_id);
	}
	source = icon_source(w, icon);
	lf_ui_frame_set_point(cursor, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_TOP_LEFT,
	                      state->pointer[0], state->pointer[1]);
	lf_ui_frame_set_point(text, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP_LEFT,
	                      state->pointer[0], state->pointer[1] + 8.0f);
	if (source != NULL)
		lf_ui_texture_set_source(LF_UI_TEXTURE(cursor), source);
	else
		lf_ui_texture_set_color(LF_UI_TEXTURE(cursor), 0.85f, 0.7f, 0.3f, 0.8f);
	set_text(text, label);
	lf_ui_frame_show(cursor);
	lf_ui_frame_show(text);
}

gboolean
lf_ui_action_bars_update(
	LfUiManager *ui,
	gdouble      delta
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfInput) input = NULL;
	LfActionBars *bars;
	LfUiWindows *w;
	BarsState *state;
	LfUiFrame *root;
	gboolean windows;
	gboolean raised;
	gfloat y;
	guint bar;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	(void)delta;

	state = bars_state(ui);
	w = lf_ui_windows_state_peek(ui);
	root = lf_ui_manager_get_frame(ui, LF_UI_ACTION_BARS_HUD_NAME);
	if (state == NULL || w == NULL || root == NULL)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&state->session);
	input = (LfInput *)g_weak_ref_get(&state->input);
	bars = session_bars(session);

	/* --- above the windows while they edit the bars or content is carried --- */
	windows = lf_ui_windows_any_open(ui);
	raised = state->raised || state->carry != CARRY_NONE;
	lf_ui_frame_set_strata(root, raised ? LF_UI_STRATA_FULLSCREEN_DIALOG : LF_UI_STRATA_LOW);
	if (bars == NULL || !lf_action_bars_get_enabled(bars) || (windows && !raised)) {
		for (bar = 0; bar < LF_ACTION_BARS_MAX; bar++) {
			g_autofree gchar *name = g_strdup_printf("HudActionBar%u", bar + 1);

			show(lf_ui_manager_get_frame(ui, name), FALSE);
		}
		state->hover = FALSE;
		update_cursor(ui, w, state, bars);
		return TRUE;
	}

	/* --- the shown bars, stacked from the bottom --- */
	y = -BAR_BOTTOM;
	for (bar = 0; bar < LF_ACTION_BARS_MAX; bar++) {
		g_autofree gchar *name = g_strdup_printf("HudActionBar%u", bar + 1);
		LfUiFrame *strip;
		guint index;

		strip = lf_ui_manager_get_frame(ui, name);
		if (strip == NULL)
			continue;
		if (!lf_action_bars_is_shown(bars, bar)) {
			lf_ui_frame_hide(strip);
			continue;
		}
		lf_ui_frame_set_point(strip, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, state->offset[0],
		                      y + state->offset[1]);
		lf_ui_frame_show(strip);
		y -= LF_UI_ACTION_BARS_SLOT_SIZE + BAR_ROW_GAP;
		for (index = 0; index < LF_ACTION_BAR_SLOTS; index++)
			update_slot(ui, w, session, bars, input, bar, index);
	}

	/* --- the first bar's page --- */
	{
		g_autofree gchar *page = NULL;
		LrgActionBar *main_bar;
		gint pages;

		main_bar = (LrgActionBar *)lf_action_bars_get_bar(bars, 0);
		g_object_get(lf_session_get_config(session), "ui-action-bar-pages", &pages, NULL);
		page = pages > 1 ? g_strdup_printf("%u", lrg_action_bar_get_page(main_bar) + 1) : NULL;
		set_text(lf_ui_manager_get_frame(ui, "HudActionBar1Page"), page);
		show(lf_ui_manager_get_frame(ui, "HudActionBar1Page"), page != NULL);
	}

	/* --- the hint and the carried content --- */
	set_text(lf_ui_manager_get_frame(ui, "HudActionBarsHint"), state->hint);
	show(lf_ui_manager_get_frame(ui, "HudActionBarsHint"), state->hint != NULL);
	if (lf_ui_manager_get_frame(ui, "HudActionBarsHint") != NULL)
		lf_ui_frame_set_point(lf_ui_manager_get_frame(ui, "HudActionBarsHint"), LF_UI_POINT_BOTTOM, NULL,
		                      LF_UI_POINT_BOTTOM, state->offset[0], y - 2.0f + state->offset[1]);
	update_cursor(ui, w, state, bars);
	return TRUE;
}

static void
on_hud_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	lf_ui_action_bars_update(LF_UI_MANAGER(user_data),
	                         args != NULL ? lf_hook_event_get_double(args, "delta",
	                                            lf_hook_event_get_double(args, "elapsed", 0.0)) : 0.0);
}

/* --- actions --- */

gboolean
lf_ui_action_bars_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	LfUiWindowKind kind;
	BarsState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	state = bars_state(ui);
	if (state == NULL)
		return FALSE;
	if (strcmp(action, "pause") == 0 && state->carry != CARRY_NONE) {
		clear_carry(state);
		return TRUE;
	}
	if (strcmp(action, "macros") == 0)
		kind = LF_UI_WINDOW_KIND_MACROS;
	else if (strcmp(action, "keybindings") == 0)
		kind = LF_UI_WINDOW_KIND_KEYBINDINGS;
	else
		return FALSE;
	if (lf_ui_windows_is_open(ui, kind))
		return lf_ui_windows_close(ui, kind);
	/* like the other windows of their key: the open ones close first */
	lf_ui_windows_close(ui, kind == LF_UI_WINDOW_KIND_MACROS ? LF_UI_WINDOW_KIND_KEYBINDINGS
	                                                          : LF_UI_WINDOW_KIND_MACROS);
	return lf_ui_windows_open(ui, kind);
}

/* --- small setters --- */

/* M8 (U8.4): the HUD layout moves the bars as one piece */
void
lf_ui_action_bars_set_offset(
	LfUiManager *ui,
	gfloat       dx,
	gfloat       dy
){
	BarsState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = bars_state(ui);
	if (state == NULL || !isfinite(dx) || !isfinite(dy))
		return;
	state->offset[0] = dx;
	state->offset[1] = dy;
}

void
lf_ui_action_bars_get_offset(
	LfUiManager *ui,
	gfloat      *dx,
	gfloat      *dy
){
	BarsState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = bars_state(ui);
	if (dx != NULL)
		*dx = state != NULL ? state->offset[0] : 0.0f;
	if (dy != NULL)
		*dy = state != NULL ? state->offset[1] : 0.0f;
}

/* the union of the bars shown (their last layout) */
gboolean
lf_ui_action_bars_get_bounds(
	LfUiManager *ui,
	LfUiRect    *out
){
	gboolean any;
	guint bar;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	any = FALSE;
	memset(out, 0, sizeof(*out));
	for (bar = 0; bar < LF_ACTION_BARS_MAX; bar++) {
		g_autofree gchar *name = g_strdup_printf("HudActionBar%u", bar + 1);
		LfUiFrame *strip;
		LfUiRect rect;
		gfloat right;
		gfloat bottom;

		strip = lf_ui_manager_get_frame(ui, name);
		if (strip == NULL || !lf_ui_frame_is_shown(strip) || !lf_ui_frame_get_rect(strip, &rect))
			continue;
		if (!any) {
			*out = rect;
			any = TRUE;
			continue;
		}
		right = MAX(out->x + out->width, rect.x + rect.width);
		bottom = MAX(out->y + out->height, rect.y + rect.height);
		out->x = MIN(out->x, rect.x);
		out->y = MIN(out->y, rect.y);
		out->width = right - out->x;
		out->height = bottom - out->y;
	}
	return any;
}

void
lf_ui_action_bars_set_input(
	LfUiManager *ui,
	LfInput     *input
){
	BarsState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	state = bars_state(ui);
	if (state != NULL)
		g_weak_ref_set(&state->input, input);
}

void
lf_ui_action_bars_set_pointer(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
){
	BarsState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	state = bars_state(ui);
	if (state == NULL)
		return;
	state->pointer[0] = x;
	state->pointer[1] = y;
}

void
lf_ui_action_bars_set_raised(
	LfUiManager *ui,
	gboolean     raised
){
	BarsState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	state = bars_state(ui);
	if (state != NULL)
		state->raised = raised;
}

gboolean
lf_ui_action_bars_get_hover(
	LfUiManager *ui,
	guint       *out_bar,
	guint       *out_index
){
	BarsState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	state = bars_state(ui);
	if (state == NULL || !state->hover)
		return FALSE;
	if (out_bar != NULL)
		*out_bar = state->hover_bar;
	if (out_index != NULL)
		*out_index = state->hover_index;
	return TRUE;
}

void
lf_ui_action_bars_set_hint(
	LfUiManager *ui,
	const gchar *text
){
	BarsState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	state = bars_state(ui);
	if (state == NULL)
		return;
	g_free(state->hint);
	state->hint = g_strdup(text);
}

gchar *
lf_ui_action_bars_describe_slot(
	LfUiManager *ui,
	guint        bar,
	guint        index
){
	LfUiFrame *slot;
	LfUiFrame *part;
	const gchar *label;
	const gchar *key;
	const gchar *count;
	const gchar *what;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	slot = slot_part(ui, bar, index, NULL);
	if (slot == NULL || !lf_ui_frame_is_visible(slot))
		return NULL;
	{
		g_autoptr(LfSession) session = NULL;
		BarsState *state;

		state = bars_state(ui);
		session = state != NULL ? (LfSession *)g_weak_ref_get(&state->session) : NULL;
		if (session_bars(session) != NULL) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *text = NULL;

			name = lf_action_bars_describe(session_bars(session), bar, index, NULL);
			part = slot_part(ui, bar, index, LF_N("Key"));
			key = part != NULL ? lf_ui_font_string_get_text(LF_UI_FONT_STRING(part)) : NULL;
			part = slot_part(ui, bar, index, LF_N("Count"));
			count = part != NULL && lf_ui_frame_is_shown(part)
			            ? lf_ui_font_string_get_text(LF_UI_FONT_STRING(part)) : NULL;
			label = name;
			if (name == NULL)
				what = "empty";
			else if (lf_ui_frame_is_shown(slot_part(ui, bar, index, LF_N("Glow"))))
				what = "on";
			else if (lf_ui_frame_is_shown(slot_part(ui, bar, index, LF_N("Cooldown"))))
				what = "cooldown";
			else if (lf_ui_frame_is_shown(slot_part(ui, bar, index, LF_N("Shade")))) {
				LrgActionSlotState slot_state;

				lf_action_bars_query(session_bars(session), bar, index, &slot_state);
				what = slot_state.available ? "grey" : "missing";
			} else
				what = "ready";
			text = g_strdup_printf("%s|%s|%s|%s", label != NULL ? label : "", key != NULL ? key : "",
			                       count != NULL ? count : "", what);
			return g_steal_pointer(&text);
		}
	}
	return NULL;
}

/* --- install --- */

static LfUiFrame *
fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	const gfloat *rgba,
	gint          level,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), rgba[0], rgba[1], rgba[2], rgba[3]);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, level);
	return frame;
}

static LfUiFrame *
text(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	LfUiJustify   justify,
	gint          level,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), justify);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, level);
	return frame;
}

/* one button and its parts; @classic picks the face's colours */
static void
build_slot(
	LfUiManager  *ui,
	LfUiWindows  *w,
	LfUiFrame    *strip,
	guint         bar,
	guint         index,
	gboolean      classic,
	GError      **error
){
	static const gfloat classic_back[] = { 0.42f, 0.32f, 0.14f, 1.0f };
	static const gfloat classic_face[] = { 0.12f, 0.09f, 0.06f, 1.0f };
	static const gfloat modern_back[] = { 0.55f, 0.55f, 0.6f, 0.7f };
	static const gfloat modern_face[] = { 0.05f, 0.05f, 0.08f, 0.65f };
	static const gfloat shade[] = { 0.05f, 0.05f, 0.05f, 0.62f };
	static const gfloat cooldown[] = { 0.0f, 0.0f, 0.0f, 0.55f };
	static const gfloat glow[] = { 0.95f, 0.78f, 0.25f, 0.35f };
	static const gfloat glyph[] = { 0.45f, 0.45f, 0.45f, 0.9f };
	g_autofree gchar *name = NULL;
	g_autofree gchar *part = NULL;
	LfUiFrame *button;
	LfUiFrame *child;
	SlotRef *ref;
	gfloat inner;

	name = slot_name(bar, index, NULL);
	button = lf_ui_win_make(w, "Button", name, strip, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, (LF_UI_ACTION_BARS_SLOT_SIZE + SLOT_GAP) * (gfloat)index, 0.0f,
	                LF_UI_ACTION_BARS_SLOT_SIZE, LF_UI_ACTION_BARS_SLOT_SIZE);
	inner = LF_UI_ACTION_BARS_SLOT_SIZE - 2.0f * ICON_INSET;

#define PART(suffix) (g_free(part), part = slot_name(bar, index, suffix), part)
	fill(w, button, PART(LF_N("Back")), 0.0f, 0.0f, LF_UI_ACTION_BARS_SLOT_SIZE, LF_UI_ACTION_BARS_SLOT_SIZE,
	     classic ? classic_back : modern_back, 2, error);
	fill(w, button, PART(LF_N("Face")), ICON_INSET, ICON_INSET, inner, inner, classic ? classic_face : modern_face,
	     3, error);
	child = lf_ui_win_make(w, "Texture", PART("Icon"), button, error);
	if (child != NULL) {
		lf_ui_win_place(child, ICON_INSET, ICON_INSET, inner, inner);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
		lf_ui_frame_set_level(child, 4);
		lf_ui_frame_hide(child);
	}
	child = text(w, button, PART(LF_N("Text")), LF_UI_JUSTIFY_CENTER, 5, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.85f, 0.6f, 1.0f);
	}
	child = fill(w, button, PART(LF_N("Shade")), ICON_INSET, ICON_INSET, inner, inner, shade, 6, error);
	if (child != NULL)
		lf_ui_frame_hide(child);
	child = fill(w, button, PART(LF_N("Cooldown")), ICON_INSET, ICON_INSET, inner, inner, cooldown, 7, error);
	if (child != NULL)
		lf_ui_frame_hide(child);
	child = fill(w, button, PART(LF_N("Glow")), 0.0f, 0.0f, LF_UI_ACTION_BARS_SLOT_SIZE, LF_UI_ACTION_BARS_SLOT_SIZE,
	             glow, 8, error);
	if (child != NULL)
		lf_ui_frame_hide(child);
	child = fill(w, button, PART(LF_N("Glyph")), 0.0f, 0.0f, 7.0f, 6.0f, glyph, 9, error);
	if (child != NULL)
		lf_ui_frame_hide(child);
	/* M11: an item's border in its tier's colour */
	lf_ui_gear_border_build(w, name, button, 9, error);
	child = text(w, button, PART(LF_N("Key")), LF_UI_JUSTIFY_LEFT, 10, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 1.0f, 0.0f);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.9f, 0.9f, 0.9f, 1.0f);
	}
	child = text(w, button, PART(LF_N("Count")), LF_UI_JUSTIFY_RIGHT, 10, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, -1.0f, 0.0f);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 1.0f, 1.0f, 1.0f, 1.0f);
		lf_ui_frame_hide(child);
	}
#undef PART

	/* --- the button's scripts (one reference record per script) --- */
	ref = g_new0(SlotRef, 1);
	ref->ui = ui;
	ref->bar = bar;
	ref->index = index;
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_CLICK, on_slot_click, ref, g_free);
	ref = g_memdup2(ref, sizeof(SlotRef));
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_DRAG_START, on_slot_drag_start, ref, g_free);
	ref = g_memdup2(ref, sizeof(SlotRef));
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_ENTER, on_slot_enter, ref, g_free);
	ref = g_memdup2(ref, sizeof(SlotRef));
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_LEAVE, on_slot_leave, ref, g_free);
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_DRAG_STOP, on_drag_stop, ui, NULL);
}

/* the spellbook's and the inventory's rows drag onto the bars */
static void
attach_drag_sources(LfUiManager *ui)
{
	guint i;

	for (i = 0; i < LF_UI_SPELLBOOK_ROWS; i++) {
		g_autofree gchar *name = g_strdup_printf("SpellbookWindowSpell%u", i);
		LfUiFrame *row;

		row = lf_ui_manager_get_frame(ui, name);
		if (row == NULL)
			continue;
		lf_ui_frame_set_script(row, LF_UI_SCRIPT_ON_DRAG_START, on_spell_drag_start, ui, NULL);
		lf_ui_frame_set_script(row, LF_UI_SCRIPT_ON_DRAG_STOP, on_drag_stop, ui, NULL);
	}
	for (i = 0; i < LF_UI_WIN_LIST_SLOTS; i++) {
		g_autofree gchar *name = g_strdup_printf("%sLocalItem%u", LF_UI_INVENTORY_WINDOW_NAME, i);
		LfUiFrame *row;

		row = lf_ui_manager_get_frame(ui, name);
		if (row == NULL)
			continue;
		lf_ui_frame_set_script(row, LF_UI_SCRIPT_ON_DRAG_START, on_item_drag_start, ui, NULL);
		lf_ui_frame_set_script(row, LF_UI_SCRIPT_ON_DRAG_STOP, on_drag_stop, ui, NULL);
	}
}

gboolean
lf_ui_action_bars_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	static const gfloat strip_rgba[] = { 0.0f, 0.0f, 0.0f, 0.25f };
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *child;
	BarsState *state;
	gboolean classic;
	gfloat width;
	guint bar;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (bars_state(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_ACTION_BARS_HUD_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the action bars are installed already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(BarsState, 1);
	g_weak_ref_init(&state->session, session);
	g_weak_ref_init(&state->input, NULL);
	g_object_set_data_full(G_OBJECT(ui), BARS_STATE_KEY, state, bars_state_free);

	classic = is_classic(ui);
	root = lf_ui_win_make(w, "Frame", LF_UI_ACTION_BARS_HUD_NAME, NULL, &local);
	if (root != NULL) {
		lf_ui_frame_set_all_points(root, NULL);
		lf_ui_frame_set_strata(root, LF_UI_STRATA_LOW);
		lf_ui_frame_set_mouse_enabled(root, FALSE);
	}
	width = (LF_UI_ACTION_BARS_SLOT_SIZE + SLOT_GAP) * (gfloat)LF_ACTION_BAR_SLOTS - SLOT_GAP;
	for (bar = 0; bar < LF_ACTION_BARS_MAX && local == NULL; bar++) {
		g_autofree gchar *name = g_strdup_printf("HudActionBar%u", bar + 1);
		g_autofree gchar *back = g_strdup_printf("HudActionBar%uBack", bar + 1);
		LfUiFrame *strip;
		guint index;

		strip = lf_ui_win_make(w, "Frame", name, root, &local);
		if (strip == NULL)
			break;
		lf_ui_frame_set_size(strip, width, LF_UI_ACTION_BARS_SLOT_SIZE);
		lf_ui_frame_set_point(strip, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f, -BAR_BOTTOM);
		lf_ui_frame_set_mouse_enabled(strip, FALSE);
		lf_ui_frame_hide(strip);
		fill(w, strip, back, -1.0f, -1.0f, width + 2.0f, LF_UI_ACTION_BARS_SLOT_SIZE + 2.0f, strip_rgba, 1,
		     &local);
		for (index = 0; index < LF_ACTION_BAR_SLOTS && local == NULL; index++)
			build_slot(ui, w, strip, bar, index, classic, &local);
		if (bar == 0) {
			child = text(w, strip, "HudActionBar1Page", LF_UI_JUSTIFY_RIGHT, 3, &local);
			if (child != NULL) {
				lf_ui_frame_set_point(child, LF_UI_POINT_RIGHT, NULL, LF_UI_POINT_LEFT, -3.0f, 0.0f);
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.8f, 0.3f, 1.0f);
			}
		}
	}

	/* --- the carried content and the hint --- */
	child = lf_ui_win_make(w, "Texture", "HudActionBarsCursor", root, &local);
	if (child != NULL) {
		lf_ui_frame_set_size(child, LF_UI_ACTION_BARS_SLOT_SIZE - 2.0f, LF_UI_ACTION_BARS_SLOT_SIZE - 2.0f);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
		lf_ui_frame_set_level(child, 20);
		lf_ui_frame_hide(child);
	}
	child = text(w, root, "HudActionBarsCursorText", LF_UI_JUSTIFY_CENTER, 20, &local);
	if (child != NULL)
		lf_ui_frame_hide(child);
	child = text(w, root, "HudActionBarsHint", LF_UI_JUSTIFY_CENTER, 12, &local);
	if (child != NULL) {
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.85f, 0.35f, 1.0f);
		lf_ui_frame_hide(child);
	}

	/* --- the windows of the bars --- */
	if (local == NULL)
		lf_ui_macro_window_create(ui, session, &local);
	if (local == NULL)
		lf_ui_keybind_window_create(ui, session, &local);

	if (local != NULL) {
		static const gchar *const roots[] = {
			LF_UI_ACTION_BARS_HUD_NAME, LF_UI_MACRO_WINDOW_NAME, LF_UI_KEYBIND_WINDOW_NAME
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(roots); i++) {
			LfUiFrame *partial;

			partial = lf_ui_manager_get_frame(ui, roots[i]);
			if (partial != NULL)
				lf_ui_manager_destroy_frame(ui, partial);
		}
		g_object_set_data(G_OBJECT(ui), BARS_STATE_KEY, NULL);
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "action bars: ");
		return FALSE;
	}
	attach_drag_sources(ui);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_hud_update, ui, NULL);
	return TRUE;
}
