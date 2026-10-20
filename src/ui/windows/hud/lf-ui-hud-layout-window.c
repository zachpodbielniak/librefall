/*
 * lf-ui-hud-layout-window.c - the HUD layout editor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  A full-screen window over a lightly dimmed HUD: one box
 * per piece at the rectangle lf_ui_hud_pieces_get_piece_rect() reports
 * (pieces never laid out have none and no box), a toolbar in the top
 * middle.  A box is a button: a click selects its piece, a drag moves
 * the box with the pointer and drops the piece where it was let go
 * (lf_hud_layout_place_rect(), written to the layout file at once).
 * Locked pieces are red and do not move, hidden ones grey, the selection
 * gold.  The arrow keys nudge the selection a unit at a time.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/lf-ui-private.h"

#include <libregnum.h>

#include <string.h>

#define HLW_STATE_KEY  "lf-ui-hud-layout-window"
#define BAR_W          (300.0f)
#define BAR_H          (36.0f)
#define BUTTON_H       (10.0f)
#define BAR_MARGIN     (40.0f)

enum {
	ACT_LOCK,
	ACT_HIDE,
	ACT_RESET,
	ACT_RESET_ALL,
	ACT_TEXT_SMALLER,
	ACT_TEXT_LARGER,
	ACT_DONE,
	ACT_BOX
};

typedef struct {
	gchar    *selected;
	gchar    *ids[LF_UI_HUD_LAYOUT_WINDOW_BOXES];   /* the piece of each box */
	gint      dragging;                              /* a box, -1 none */
	gfloat    drag_start[2];                         /* the pointer at the start */
	LfUiRect  drag_rect;                             /* the piece then */
	gfloat    pointer[2];
	gchar    *status;
} HlwState;

static void
hlw_state_free(gpointer data)
{
	HlwState *state;
	guint i;

	state = (HlwState *)data;
	g_free(state->selected);
	for (i = 0; i < LF_UI_HUD_LAYOUT_WINDOW_BOXES; i++)
		g_free(state->ids[i]);
	g_free(state->status);
	g_free(state);
}

static HlwState *
hlw_state(LfUiManager *ui)
{
	return (HlwState *)g_object_get_data(G_OBJECT(ui), HLW_STATE_KEY);
}

static LfHudLayout *
session_layout(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfHud *hud;

	session = lf_ui_windows_get_session(w);
	hud = session != NULL ? lf_hud_get_for_session(session) : NULL;
	return hud != NULL ? lf_hud_get_layout(hud) : NULL;
}

static void
set_status(
	HlwState    *state,
	const gchar *text
){
	g_free(state->status);
	state->status = g_strdup(text);
}

/* --- refresh --- */

/*
 * label_size:
 * A box label's text size: measured through the skin, or (no skin, the
 * tests' bare canvas) estimated at 6 x 8 units a character.
 */
static void
label_size(
	LfUiFrame *label,
	gfloat    *width,
	gfloat    *height
){
	const gchar *text;

	if (lf_ui_font_string_measure(LF_UI_FONT_STRING(label), width, height) &&
	    *width > 0.0f && *height > 0.0f)
		return;
	text = lf_ui_font_string_get_text(LF_UI_FONT_STRING(label));
	*width = 6.0f * (gfloat)(text != NULL ? g_utf8_strlen(text, -1) : 0);
	*height = 8.0f;
}

/*
 * label_offset:
 * How far below its box's centre a label goes so that it clears the
 * labels already placed this refresh (@placed: x, y, width, height of
 * each, @n of them).  Pieces that share a place (G7's three character
 * windows are all centred overlay pieces) would otherwise print their
 * names over each other; each is stepped one line further down.
 */
static gfloat
label_offset(
	const gfloat (*placed)[4],
	guint         n,
	gfloat        cx,
	gfloat        cy,
	gfloat        width,
	gfloat        height
){
	gfloat dy;
	gboolean clear;
	guint tries;
	guint j;

	dy = 0.0f;
	for (tries = 0; tries < LF_UI_HUD_LAYOUT_WINDOW_BOXES; tries++) {
		gfloat x0 = cx - width / 2.0f;
		gfloat y0 = cy + dy - height / 2.0f;

		clear = TRUE;
		for (j = 0; j < n && clear; j++)
			if (x0 < placed[j][0] + placed[j][2] && placed[j][0] < x0 + width &&
			    y0 < placed[j][1] + placed[j][3] && placed[j][1] < y0 + height)
				clear = FALSE;
		if (clear)
			break;
		dy += height + 1.0f;
	}
	return dy;
}

static void
refresh(LfUiWindows *w)
{
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *selected = NULL;
	g_autofree gchar *status = NULL;
	LfHudLayout *layout;
	HlwState *state;
	gdouble text_scale;
	gfloat placed[LF_UI_HUD_LAYOUT_WINDOW_BOXES][4];   /* the labels placed so far */
	guint box;
	guint i;

	state = hlw_state(w->ui);
	layout = session_layout(w);
	if (state == NULL || layout == NULL)
		return;

	/* --- one box per piece with a place --- */
	ids = lf_hud_layout_get_pieces(layout);
	box = 0;
	for (i = 0; ids[i] != NULL && box < LF_UI_HUD_LAYOUT_WINDOW_BOXES; i++) {
		g_autofree gchar *name = g_strdup_printf("%sBox%u", LF_UI_HUD_LAYOUT_WINDOW_NAME, box);
		g_autofree gchar *back = g_strdup_printf("%sBox%uBack", LF_UI_HUD_LAYOUT_WINDOW_NAME, box);
		g_autofree gchar *text = g_strdup_printf("%sBox%uText", LF_UI_HUD_LAYOUT_WINDOW_NAME, box);
		LfUiFrame *frame;
		LfUiFrame *fill;
		LfUiFrame *label;
		LfUiRect rect;
		gboolean is_selected;

		if (!lf_ui_hud_pieces_get_piece_rect(w->ui, ids[i], &rect))
			continue;
		frame = lf_ui_manager_get_frame(w->ui, name);
		if (frame == NULL)
			break;
		g_free(state->ids[box]);
		state->ids[box] = g_strdup(ids[i]);
		/* the box being dragged follows the pointer */
		if (state->dragging == (gint)box) {
			rect.x = state->drag_rect.x + state->pointer[0] - state->drag_start[0];
			rect.y = state->drag_rect.y + state->pointer[1] - state->drag_start[1];
		}
		lf_ui_win_place(frame, rect.x, rect.y, MAX(rect.width, 8.0f), MAX(rect.height, 6.0f));
		lf_ui_frame_show(frame);
		is_selected = g_strcmp0(state->selected, ids[i]) == 0;
		fill = lf_ui_manager_get_frame(w->ui, back);
		if (fill != NULL) {
			lf_ui_win_place(fill, 0.0f, 0.0f, MAX(rect.width, 8.0f), MAX(rect.height, 6.0f));
			if (is_selected)
				lf_ui_texture_set_color(LF_UI_TEXTURE(fill), 0.95f, 0.75f, 0.2f, 0.45f);
			else if (lf_hud_layout_get_locked(layout, ids[i]))
				lf_ui_texture_set_color(LF_UI_TEXTURE(fill), 0.75f, 0.15f, 0.12f, 0.4f);
			else if (lf_hud_layout_get_hidden(layout, ids[i]))
				lf_ui_texture_set_color(LF_UI_TEXTURE(fill), 0.4f, 0.4f, 0.4f, 0.35f);
			else
				lf_ui_texture_set_color(LF_UI_TEXTURE(fill), 0.2f, 0.45f, 0.85f, 0.35f);
		}
		label = lf_ui_manager_get_frame(w->ui, text);
		if (label != NULL) {
			gfloat lw;
			gfloat lh;
			gfloat cx;
			gfloat cy;
			gfloat dy;

			lf_ui_font_string_set_text(LF_UI_FONT_STRING(label),
			                           lrg_hud_layout_get_label(LRG_HUD_LAYOUT(lf_hud_layout_get_model(layout)), ids[i]));
			/* centred on its box, stepped down past the labels already
			 * placed (boxes sharing a place keep their names apart) */
			label_size(label, &lw, &lh);
			cx = rect.x + MAX(rect.width, 8.0f) / 2.0f;
			cy = rect.y + MAX(rect.height, 6.0f) / 2.0f;
			dy = label_offset((const gfloat (*)[4])placed, box, cx, cy, lw, lh);
			placed[box][0] = cx - lw / 2.0f;
			placed[box][1] = cy + dy - lh / 2.0f;
			placed[box][2] = lw;
			placed[box][3] = lh;
			lf_ui_frame_clear_all_points(label);
			lf_ui_frame_set_point(label, LF_UI_POINT_CENTER, frame, LF_UI_POINT_CENTER, 0.0f, dy);
			lf_ui_frame_show(label);
		} else {
			memset(placed[box], 0, sizeof(placed[box]));
		}
		box++;
	}
	for (; box < LF_UI_HUD_LAYOUT_WINDOW_BOXES; box++) {
		LfUiFrame *frame;

		g_free(state->ids[box]);
		state->ids[box] = NULL;
		frame = lf_ui_win_getf(w, LF_TYPE_UI_FRAME, "%sBox%u", LF_UI_HUD_LAYOUT_WINDOW_NAME, box);
		if (frame != NULL)
			lf_ui_frame_hide(frame);
		frame = lf_ui_win_getf(w, LF_TYPE_UI_FRAME, "%sBox%uText", LF_UI_HUD_LAYOUT_WINDOW_NAME, box);
		if (frame != NULL)
			lf_ui_frame_hide(frame);
	}

	/* --- the toolbar: at the top, or at the bottom while the selected
	 * piece is in the upper half (it never covers the piece placed) --- */
	{
		LfUiFrame *bar;
		LfUiRect rect;
		gfloat canvas_w;
		gfloat canvas_h;

		bar = lf_ui_manager_get_frame(w->ui, LF_UI_HUD_LAYOUT_WINDOW_NAME "Bar");
		lf_ui_manager_get_canvas_size(w->ui, &canvas_w, &canvas_h);
		if (bar != NULL) {
			lf_ui_frame_clear_all_points(bar);
			if (state->selected != NULL && lf_ui_hud_pieces_get_piece_rect(w->ui, state->selected, &rect) &&
			    rect.y + rect.height * 0.5f < canvas_h * 0.5f)
				lf_ui_frame_set_point(bar, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f, -BAR_MARGIN);
			else
				lf_ui_frame_set_point(bar, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, BAR_MARGIN);
		}
	}
	if (state->selected != NULL) {
		selected = g_strdup_printf("%s%s%s%s",
		                           lrg_hud_layout_get_label(LRG_HUD_LAYOUT(lf_hud_layout_get_model(layout)), state->selected),
		                           lf_hud_layout_get_locked(layout, state->selected) ? " (locked)" : "",
		                           lf_hud_layout_get_hidden(layout, state->selected) ? " (hidden)" : "",
		                           lf_hud_layout_is_modified(layout, state->selected) ? " (moved)" : "");
	}
	lf_ui_win_set_text(w, LF_UI_HUD_LAYOUT_WINDOW_NAME LF_N("Selected"),
	                   selected != NULL ? selected : LF_N("Click a piece to select it, drag it to move it"));
	text_scale = 1.0;
	g_object_get(lf_ui_manager_get_config(w->ui), "ui-hud-text-scale", &text_scale, NULL);
	status = g_strdup_printf("Text size %.2f%s%s", text_scale, state->status != NULL ? "   " : "",
	                         state->status != NULL ? state->status : "");
	lf_ui_win_set_text(w, LF_UI_HUD_LAYOUT_WINDOW_NAME LF_N("Status"), status);
	{
		LfUiFrame *lock;
		LfUiFrame *hide;

		lock = lf_ui_win_get(w, LF_UI_HUD_LAYOUT_WINDOW_NAME "Lock", LF_TYPE_UI_BUTTON);
		hide = lf_ui_win_get(w, LF_UI_HUD_LAYOUT_WINDOW_NAME "Hide", LF_TYPE_UI_BUTTON);
		if (lock != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(lock), state->selected != NULL &&
			                      lf_hud_layout_get_locked(layout, state->selected) ? LF_N("Unlock") : LF_N("Lock"));
		if (hide != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(hide), state->selected != NULL &&
			                      lf_hud_layout_get_hidden(layout, state->selected) ? LF_N("Show") : LF_N("Hide"));
	}
}

/* --- actions --- */

static void
change_text_scale(
	LfUiWindows *w,
	gdouble      step
){
	GParamSpec *pspec;
	gdouble value;

	value = 1.0;
	g_object_get(lf_ui_manager_get_config(w->ui), "ui-hud-text-scale", &value, NULL);
	pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(lf_ui_manager_get_config(w->ui)),
	                                     "ui-hud-text-scale");
	value = CLAMP(value + step, G_PARAM_SPEC_DOUBLE(pspec)->minimum, G_PARAM_SPEC_DOUBLE(pspec)->maximum);
	g_object_set(lf_ui_manager_get_config(w->ui), "ui-hud-text-scale", value, NULL);
}

static void
hlw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	LfHudLayout *layout;
	HlwState *state;

	(void)args;
	state = hlw_state(w->ui);
	layout = session_layout(w);
	if (state == NULL || layout == NULL)
		return;
	set_status(state, NULL);
	switch (id) {
	case ACT_LOCK:
		if (state->selected != NULL)
			lf_hud_layout_set_locked(layout, state->selected, !lf_hud_layout_get_locked(layout, state->selected));
		break;
	case ACT_HIDE:
		if (state->selected != NULL)
			lf_hud_layout_set_hidden(layout, state->selected, !lf_hud_layout_get_hidden(layout, state->selected));
		break;
	case ACT_RESET:
		if (state->selected != NULL)
			lf_hud_layout_reset(layout, state->selected);
		break;
	case ACT_RESET_ALL:
		lf_hud_layout_reset(layout, NULL);
		set_status(state, LF_N("every piece reset"));
		break;
	case ACT_TEXT_SMALLER:
		change_text_scale(w, -LF_UI_HUD_LAYOUT_WINDOW_TEXT_STEP);
		break;
	case ACT_TEXT_LARGER:
		change_text_scale(w, LF_UI_HUD_LAYOUT_WINDOW_TEXT_STEP);
		break;
	case ACT_DONE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_HUD_LAYOUT);
		return;
	default:
		if (id >= ACT_BOX && id < ACT_BOX + LF_UI_HUD_LAYOUT_WINDOW_BOXES &&
		    state->ids[id - ACT_BOX] != NULL) {
			g_free(state->selected);
			state->selected = g_strdup(state->ids[id - ACT_BOX]);
		}
		break;
	}
	refresh(w);
}

/* drops a dragged piece at its rectangle moved by (@dx, @dy) */
static gboolean
drop_piece(
	LfUiWindows *w,
	const gchar *piece_id,
	gfloat       dx,
	gfloat       dy
){
	LfHudLayout *layout;
	HlwState *state;
	LfUiRect rect;
	gfloat canvas_w;
	gfloat canvas_h;
	gboolean moved;

	state = hlw_state(w->ui);
	layout = session_layout(w);
	if (state == NULL || layout == NULL || !lf_ui_hud_pieces_get_piece_rect(w->ui, piece_id, &rect))
		return FALSE;
	g_free(state->selected);
	state->selected = g_strdup(piece_id);
	lf_ui_manager_get_canvas_size(w->ui, &canvas_w, &canvas_h);
	moved = lf_hud_layout_place_rect(layout, piece_id, rect.x + dx, rect.y + dy, rect.width, rect.height,
	                                 canvas_w, canvas_h);
	set_status(state, moved ? NULL : LF_N("that piece is locked"));
	/* the pieces follow at once: the next layout shows them there */
	lf_ui_hud_pieces_update(w->ui, 0.0);
	refresh(w);
	return moved;
}

/* the box a script runs for (user data: the box index) */
typedef struct {
	LfUiManager *ui;
	guint        box;
} BoxRef;

static void
on_box_drag_start(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	BoxRef *ref;
	HlwState *state;

	(void)frame;
	(void)slot;
	ref = (BoxRef *)user_data;
	state = hlw_state(ref->ui);
	if (state == NULL || state->ids[ref->box] == NULL ||
	    !lf_ui_hud_pieces_get_piece_rect(ref->ui, state->ids[ref->box], &state->drag_rect))
		return;
	state->dragging = (gint)ref->box;
	state->drag_start[0] = args != NULL ? (gfloat)lf_hook_event_get_double(args, "x", 0.0) : 0.0f;
	state->drag_start[1] = args != NULL ? (gfloat)lf_hook_event_get_double(args, "y", 0.0) : 0.0f;
	state->pointer[0] = state->drag_start[0];
	state->pointer[1] = state->drag_start[1];
}

static void
on_box_drag_stop(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autofree gchar *id = NULL;
	BoxRef *ref;
	HlwState *state;
	LfUiWindows *w;
	gfloat x;
	gfloat y;

	(void)frame;
	(void)slot;
	ref = (BoxRef *)user_data;
	state = hlw_state(ref->ui);
	w = lf_ui_windows_state_peek(ref->ui);
	if (state == NULL || w == NULL || state->dragging != (gint)ref->box || state->ids[ref->box] == NULL)
		return;
	x = args != NULL ? (gfloat)lf_hook_event_get_double(args, "x", state->pointer[0]) : state->pointer[0];
	y = args != NULL ? (gfloat)lf_hook_event_get_double(args, "y", state->pointer[1]) : state->pointer[1];
	state->dragging = -1;
	id = g_strdup(state->ids[ref->box]);
	drop_piece(w, id, x - state->drag_start[0], y - state->drag_start[1]);
}

static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	LfHudLayout *layout;
	HlwState *state;
	const gchar *key;
	gfloat dx;
	gfloat dy;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = hlw_state(w->ui);
	layout = session_layout(w);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	dx = 0.0f;
	dy = 0.0f;
	if (key != NULL && g_ascii_strcasecmp(key, "Left") == 0)
		dx = -1.0f;
	else if (key != NULL && g_ascii_strcasecmp(key, "Right") == 0)
		dx = 1.0f;
	else if (key != NULL && g_ascii_strcasecmp(key, "Up") == 0)
		dy = -1.0f;
	else if (key != NULL && g_ascii_strcasecmp(key, "Down") == 0)
		dy = 1.0f;
	if (state != NULL && layout != NULL && state->selected != NULL && (dx != 0.0f || dy != 0.0f)) {
		lf_hud_layout_move_by(layout, state->selected, dx, dy);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

static void
on_update(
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
	refresh(w);
	lf_ui_windows_state_unref(w);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	HlwState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = hlw_state(w->ui);
	if (state != NULL) {
		state->dragging = -1;
		set_status(state, NULL);
	}
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *label,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), label);
	lf_ui_win_on_click(frame, w, hlw_action, id);
	return frame;
}

static LfUiFrame *
fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	gfloat        a,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, a);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	LfUiJustify   justify,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), justify);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	return frame;
}

LfUiFrame *
lf_ui_hud_layout_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	static const struct {
		const gchar *part;
		const gchar *text;
		gfloat       x;
		gfloat       width;
		gint         id;
	} buttons[] = {
		{ LF_N("Lock"), LF_N("Lock"), 4.0f, 38.0f, ACT_LOCK },
		{ LF_N("Hide"), LF_N("Hide"), 46.0f, 36.0f, ACT_HIDE },
		{ LF_N("Reset"), LF_N("Reset"), 86.0f, 36.0f, ACT_RESET },
		{ "ResetAll", LF_N("Reset all"), 126.0f, 50.0f, ACT_RESET_ALL },
		{ "TextSmaller", LF_N("Text -"), 180.0f, 36.0f, ACT_TEXT_SMALLER },
		{ "TextLarger", LF_N("Text +"), 220.0f, 36.0f, ACT_TEXT_LARGER },
		{ LF_N("Done"), LF_N("Done"), 260.0f, 36.0f, ACT_DONE }
	};
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *bar;
	LfUiFrame *child;
	HlwState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_HUD_LAYOUT_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_HUD_LAYOUT_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(HlwState, 1);
	state->dragging = -1;
	g_object_set_data_full(G_OBJECT(ui), HLW_STATE_KEY, state, hlw_state_free);

	root = lf_ui_win_make_root(w, LF_UI_HUD_LAYOUT_WINDOW_NAME, 0.15f, NULL, &local);
	if (root != NULL)
		lf_ui_frame_set_keyboard_enabled(root, TRUE);

	/* --- the boxes (under the toolbar) --- */
	for (i = 0; i < LF_UI_HUD_LAYOUT_WINDOW_BOXES && local == NULL; i++) {
		g_autofree gchar *name = g_strdup_printf("%sBox%u", LF_UI_HUD_LAYOUT_WINDOW_NAME, i);
		g_autofree gchar *back = g_strdup_printf("%sBox%uBack", LF_UI_HUD_LAYOUT_WINDOW_NAME, i);
		g_autofree gchar *text = g_strdup_printf("%sBox%uText", LF_UI_HUD_LAYOUT_WINDOW_NAME, i);
		LfUiFrame *box;
		BoxRef *ref;

		box = lf_ui_win_make(w, "Button", name, root, &local);
		if (box == NULL)
			break;
		lf_ui_win_place(box, 0.0f, 0.0f, 10.0f, 10.0f);
		lf_ui_frame_hide(box);
		lf_ui_win_on_click(box, w, hlw_action, ACT_BOX + (gint)i);
		ref = g_new0(BoxRef, 1);
		ref->ui = ui;
		ref->box = i;
		lf_ui_frame_set_script(box, LF_UI_SCRIPT_ON_DRAG_START, on_box_drag_start, ref, g_free);
		lf_ui_frame_set_script(box, LF_UI_SCRIPT_ON_DRAG_STOP, on_box_drag_stop,
		                       g_memdup2(ref, sizeof(*ref)), g_free);
		child = fill(w, box, back, 0.2f, 0.45f, 0.85f, 0.35f, &local);
		if (child != NULL)
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(box) + 1);
		child = label(w, root, text, LF_UI_JUSTIFY_CENTER, &local);
		if (child != NULL) {
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(box) + 3);
			lf_ui_frame_hide(child);
		}
	}

	/* --- the toolbar --- */
	bar = lf_ui_win_make(w, "Frame", LF_UI_HUD_LAYOUT_WINDOW_NAME "Bar", root, &local);
	if (bar != NULL) {
		lf_ui_frame_set_size(bar, BAR_W, BAR_H);
		lf_ui_frame_set_point(bar, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, BAR_MARGIN);
		lf_ui_frame_set_level(bar, lf_ui_frame_get_level(root) + 40);
		child = fill(w, bar, LF_UI_HUD_LAYOUT_WINDOW_NAME "BarBack", 0.08f, 0.06f, 0.05f, 0.92f, &local);
		if (child != NULL)
			lf_ui_frame_set_all_points(child, NULL);
		child = label(w, bar, LF_UI_HUD_LAYOUT_WINDOW_NAME LF_N("Title"), LF_UI_JUSTIFY_LEFT, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 4.0f, 2.0f, 70.0f, 9.0f);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_N("HUD layout"));
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		}
		child = label(w, bar, LF_UI_HUD_LAYOUT_WINDOW_NAME LF_N("Selected"), LF_UI_JUSTIFY_LEFT, &local);
		if (child != NULL)
			lf_ui_win_place(child, 72.0f, 2.0f, BAR_W - 76.0f, 9.0f);
		for (i = 0; i < G_N_ELEMENTS(buttons) && local == NULL; i++) {
			g_autofree gchar *name = g_strconcat(LF_UI_HUD_LAYOUT_WINDOW_NAME, buttons[i].part, NULL);

			button(w, bar, name, buttons[i].text, buttons[i].x, 13.0f, buttons[i].width, buttons[i].id, &local);
		}
		child = label(w, bar, LF_UI_HUD_LAYOUT_WINDOW_NAME LF_N("Status"), LF_UI_JUSTIFY_LEFT, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 4.0f, 25.0f, BAR_W - 8.0f, 9.0f);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.7f, 0.68f, 0.6f, 1.0f);
		}
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_HUD_LAYOUT_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), HLW_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_update, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

/* --- entry points --- */

gboolean
lf_ui_hud_layout_window_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (hlw_state(ui) == NULL || strcmp(action, "hud-layout") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT))
		return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT);
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT);
}

gboolean
lf_ui_hud_layout_window_select(
	LfUiManager *ui,
	const gchar *piece_id
){
	LfUiWindows *w;
	LfHudLayout *layout;
	HlwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = hlw_state(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT))
		return FALSE;
	layout = session_layout(w);
	if (piece_id != NULL && (layout == NULL || !lrg_hud_layout_has_piece(LRG_HUD_LAYOUT(lf_hud_layout_get_model(layout)),
	                                                                    piece_id)))
		return FALSE;
	g_free(state->selected);
	state->selected = g_strdup(piece_id);
	refresh(w);
	return TRUE;
}

const gchar *
lf_ui_hud_layout_window_get_selected(LfUiManager *ui)
{
	HlwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	state = hlw_state(ui);
	return state != NULL ? state->selected : NULL;
}

gboolean
lf_ui_hud_layout_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	full = g_strconcat(LF_UI_HUD_LAYOUT_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gboolean
lf_ui_hud_layout_window_drag(
	LfUiManager *ui,
	const gchar *piece_id,
	gfloat       dx,
	gfloat       dy
){
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(piece_id != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || hlw_state(ui) == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT))
		return FALSE;
	return drop_piece(w, piece_id, dx, dy);
}

void
lf_ui_hud_layout_window_set_pointer(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
){
	HlwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = hlw_state(ui);
	if (state == NULL)
		return;
	state->pointer[0] = x;
	state->pointer[1] = y;
}
