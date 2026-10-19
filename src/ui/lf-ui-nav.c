/*
 * lf-ui-nav.c - gamepad navigation of the windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-ui-nav.h and docs/ui/gamepad-navigation.org.
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"

#include <math.h>
#include <string.h>

#define NAV_DATA_KEY "lf-ui-nav-state"
#define NAV_TAB_KEY  "lf-ui-nav-tab"

/* a stop's centre must move this far (canvas units) to count as a step */
#define NAV_EPSILON (0.5f)
/* how much a gap across the direction costs against distance along it */
#define NAV_CROSS_WEIGHT (3.0f)
/* a stop that shares no row or column with the focus loses to any that does */
#define NAV_OFF_BAND_PENALTY (10000.0f)

typedef struct {
	GWeakRef focus;       /* LfUiFrame */
	GWeakRef last_tab;    /* LfUiFrame: the tab last cycled to */
	gfloat   mouse[2];
	gboolean mouse_seen;
} NavState;

static void
nav_state_free(gpointer data)
{
	NavState *st;

	st = (NavState *)data;
	g_weak_ref_clear(&st->focus);
	g_weak_ref_clear(&st->last_tab);
	g_free(st);
}

static NavState *
nav_state(LfUiManager *ui)
{
	NavState *st;

	st = (NavState *)g_object_get_data(G_OBJECT(ui), NAV_DATA_KEY);
	if (st != NULL)
		return st;
	st = g_new0(NavState, 1);
	g_weak_ref_init(&st->focus, NULL);
	g_weak_ref_init(&st->last_tab, NULL);
	g_object_set_data_full(G_OBJECT(ui), NAV_DATA_KEY, st, nav_state_free);
	return st;
}

/* whether @frame can be a stop (not yet looking at the window it is in) */
static gboolean
is_stop(
	LfUiManager *ui,
	LfUiFrame   *frame,
	LfUiRect    *rect
){
	gfloat canvas_w;
	gfloat canvas_h;

	if (!lf_ui_frame_is_visible(frame) || !lf_ui_frame_get_mouse_enabled(frame))
		return FALSE;
	if (!LF_IS_UI_BUTTON(frame) && !lf_ui_frame_has_script(frame, LF_UI_SCRIPT_ON_CLICK))
		return FALSE;
	if (lf_ui_frame_get_alpha(frame) <= 0.0f || !lf_ui_frame_get_rect(frame, rect))
		return FALSE;
	if (rect->width <= 0.0f || rect->height <= 0.0f)
		return FALSE;
	/* the centre must be on the canvas */
	lf_ui_manager_get_canvas_size(ui, &canvas_w, &canvas_h);
	return rect->x + rect->width / 2.0f >= 0.0f && rect->x + rect->width / 2.0f <= canvas_w &&
	       rect->y + rect->height / 2.0f >= 0.0f && rect->y + rect->height / 2.0f <= canvas_h;
}

/* the child of the root that holds @frame */
static LfUiFrame *
top_level(
	LfUiManager *ui,
	LfUiFrame   *frame
){
	LfUiFrame *root;
	LfUiFrame *parent;

	root = lf_ui_manager_get_root(ui);
	while (frame != NULL) {
		parent = lf_ui_frame_get_parent(frame);
		if (parent == root || parent == NULL)
			return frame;
		frame = parent;
	}
	return NULL;
}

/* reading order: top to bottom (rows of 4 units), then left to right */
static gint
compare_reading(
	gconstpointer a,
	gconstpointer b
){
	LfUiRect ra;
	LfUiRect rb;
	gfloat ya;
	gfloat yb;

	lf_ui_frame_get_rect(*(LfUiFrame * const *)a, &ra);
	lf_ui_frame_get_rect(*(LfUiFrame * const *)b, &rb);
	ya = floorf(ra.y / 4.0f);
	yb = floorf(rb.y / 4.0f);
	if (ya != yb)
		return ya < yb ? -1 : 1;
	if (ra.x != rb.x)
		return ra.x < rb.x ? -1 : 1;
	return 0;
}

GPtrArray *
lf_ui_nav_get_stops(LfUiManager *ui)
{
	g_autoptr(GPtrArray) order = NULL;
	GPtrArray *stops;
	LfUiFrame *window;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	stops = g_ptr_array_new();
	order = lf_ui_manager_get_draw_order(ui);

	/* chunk 1: the topmost window: the top-level frame of the topmost stop
	 * in the window strata */
	window = NULL;
	for (i = order->len; i > 0 && window == NULL; i--) {
		LfUiFrame *frame;
		LfUiFrame *top;
		LfUiRect rect;

		frame = (LfUiFrame *)g_ptr_array_index(order, i - 1);
		top = top_level(ui, frame);
		if (top == NULL || lf_ui_frame_get_strata(top) < LF_UI_STRATA_HIGH ||
		    lf_ui_frame_get_strata(top) >= LF_UI_STRATA_TOOLTIP)
			continue;
		if (is_stop(ui, frame, &rect))
			window = top;
	}
	if (window == NULL)
		return stops;

	/* chunk 2: every stop inside it, in reading order */
	for (i = 0; i < order->len; i++) {
		LfUiFrame *frame;
		LfUiRect rect;

		frame = (LfUiFrame *)g_ptr_array_index(order, i);
		if (top_level(ui, frame) == window && is_stop(ui, frame, &rect))
			g_ptr_array_add(stops, frame);
	}
	g_ptr_array_sort(stops, compare_reading);
	return stops;
}

gboolean
lf_ui_nav_is_active(LfUiManager *ui)
{
	g_autoptr(GPtrArray) stops = NULL;

	stops = lf_ui_nav_get_stops(ui);
	return stops->len > 0;
}

LfUiFrame *
lf_ui_nav_get_focus(LfUiManager *ui)
{
	g_autoptr(LfUiFrame) frame = NULL;
	NavState *st;
	LfUiRect rect;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	st = nav_state(ui);
	frame = (LfUiFrame *)g_weak_ref_get(&st->focus);
	/* the weak ref is dropped before returning: the frame stays alive in
	 * its manager, which owns it */
	if (frame == NULL || lf_ui_frame_get_manager(frame) != ui ||
	    !lf_ui_frame_is_visible(frame) || !lf_ui_frame_get_rect(frame, &rect))
		return NULL;
	return frame;
}

void
lf_ui_nav_set_focus(
	LfUiManager *ui,
	LfUiFrame   *frame
){
	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(frame == NULL || LF_IS_UI_FRAME(frame));

	g_weak_ref_set(&nav_state(ui)->focus, frame);
}

void
lf_ui_nav_clear(LfUiManager *ui)
{
	lf_ui_nav_set_focus(ui, NULL);
}

/* the centre of a frame's rectangle, canvas units */
static void
centre_of(
	LfUiFrame *frame,
	gfloat    *x,
	gfloat    *y
){
	LfUiRect rect;

	lf_ui_frame_get_rect(frame, &rect);
	*x = rect.x + rect.width / 2.0f;
	*y = rect.y + rect.height / 2.0f;
}

/* the gap between two intervals (0 when they overlap) */
static gfloat
gap(
	gfloat a0,
	gfloat a1,
	gfloat b0,
	gfloat b1
){
	if (a1 < b0)
		return b0 - a1;
	if (b1 < a0)
		return a0 - b1;
	return 0.0f;
}

/*
 * pick_step:
 * The best stop from @from in @direction: it must lie past @from's
 * centre that way; stops in the focus's own row or column (the rectangles
 * share it) come first, nearest wins; with none, the score is the distance
 * along plus three times the gap across.
 */
static LfUiFrame *
pick_step(
	GPtrArray        *stops,
	LfUiFrame        *from,
	LfUiNavDirection  direction
){
	LfUiRect from_rect;
	gfloat fx;
	gfloat fy;
	LfUiFrame *best;
	gfloat best_score;
	guint i;

	lf_ui_frame_get_rect(from, &from_rect);
	centre_of(from, &fx, &fy);
	best = NULL;
	best_score = G_MAXFLOAT;
	for (i = 0; i < stops->len; i++) {
		LfUiFrame *candidate;
		LfUiRect rect;
		gfloat cx;
		gfloat cy;
		gfloat along;
		gfloat across;
		gfloat score;

		candidate = (LfUiFrame *)g_ptr_array_index(stops, i);
		if (candidate == from)
			continue;
		lf_ui_frame_get_rect(candidate, &rect);
		centre_of(candidate, &cx, &cy);
		switch (direction) {
		case LF_UI_NAV_UP:
			along = fy - cy;
			across = gap(from_rect.x, from_rect.x + from_rect.width, rect.x, rect.x + rect.width);
			break;
		case LF_UI_NAV_DOWN:
			along = cy - fy;
			across = gap(from_rect.x, from_rect.x + from_rect.width, rect.x, rect.x + rect.width);
			break;
		case LF_UI_NAV_LEFT:
			along = fx - cx;
			across = gap(from_rect.y, from_rect.y + from_rect.height, rect.y, rect.y + rect.height);
			break;
		default:
			along = cx - fx;
			across = gap(from_rect.y, from_rect.y + from_rect.height, rect.y, rect.y + rect.height);
			break;
		}
		if (along < NAV_EPSILON)
			continue;
		score = along + NAV_CROSS_WEIGHT * across + (across > 0.0f ? NAV_OFF_BAND_PENALTY : 0.0f);
		if (score < best_score) {
			best_score = score;
			best = candidate;
		}
	}
	return best;
}

/*
 * pick_wrap:
 * Nothing lies that way: the far side of the same row or column, the
 * stop sharing the most with @from across, farthest back along.
 */
static LfUiFrame *
pick_wrap(
	GPtrArray        *stops,
	LfUiFrame        *from,
	LfUiNavDirection  direction
){
	LfUiRect from_rect;
	LfUiFrame *best;
	gfloat best_across;
	gfloat best_along;
	guint i;

	lf_ui_frame_get_rect(from, &from_rect);
	best = NULL;
	best_across = G_MAXFLOAT;
	best_along = 0.0f;
	for (i = 0; i < stops->len; i++) {
		LfUiFrame *candidate;
		LfUiRect rect;
		gfloat cx;
		gfloat cy;
		gfloat across;
		gfloat along;

		candidate = (LfUiFrame *)g_ptr_array_index(stops, i);
		if (candidate == from)
			continue;
		lf_ui_frame_get_rect(candidate, &rect);
		centre_of(candidate, &cx, &cy);
		/* "along" grows towards where the ring comes back in from */
		if (direction == LF_UI_NAV_UP || direction == LF_UI_NAV_DOWN) {
			across = gap(from_rect.x, from_rect.x + from_rect.width, rect.x, rect.x + rect.width);
			along = direction == LF_UI_NAV_UP ? cy : -cy;
		} else {
			across = gap(from_rect.y, from_rect.y + from_rect.height, rect.y, rect.y + rect.height);
			along = direction == LF_UI_NAV_LEFT ? cx : -cx;
		}
		if (across < best_across - 0.01f || (fabsf(across - best_across) <= 0.01f && along > best_along)) {
			best_across = across;
			best_along = along;
			best = candidate;
		}
	}
	/* a wrap that stays within no shared row or column is a jump across
	 * the window: refuse it */
	return best_across > 0.0f ? NULL : best;
}

gboolean
lf_ui_nav_move(
	LfUiManager      *ui,
	LfUiNavDirection  direction
){
	g_autoptr(GPtrArray) stops = NULL;
	LfUiFrame *focus;
	LfUiFrame *next;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	stops = lf_ui_nav_get_stops(ui);
	if (stops->len == 0) {
		lf_ui_nav_clear(ui);
		return FALSE;
	}

	/* a ring that is off (or left its window) comes up on the hover or the first stop */
	focus = lf_ui_nav_get_focus(ui);
	if (focus == NULL || !g_ptr_array_find(stops, focus, NULL)) {
		LfUiFrame *hover;

		hover = lf_ui_manager_get_hover(ui);
		if (hover != NULL && g_ptr_array_find(stops, hover, NULL))
			next = hover;
		else
			next = (LfUiFrame *)g_ptr_array_index(stops, 0);
		lf_ui_nav_set_focus(ui, next);
		return TRUE;
	}

	next = pick_step(stops, focus, direction);
	if (next == NULL)
		next = pick_wrap(stops, focus, direction);
	if (next == NULL)
		return FALSE;
	lf_ui_nav_set_focus(ui, next);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* tabs                                                                */
/* ------------------------------------------------------------------ */

void
lf_ui_nav_mark_tab(
	LfUiFrame *frame,
	gboolean   tab
){
	g_return_if_fail(LF_IS_UI_FRAME(frame));

	g_object_set_data(G_OBJECT(frame), NAV_TAB_KEY, GINT_TO_POINTER(tab ? 1 : 0));
}

/* whether a stop is a tab: marked, or a Button called ...Tab... */
static gboolean
is_tab(LfUiFrame *frame)
{
	gpointer marked;
	const gchar *name;
	const gchar *tab;

	marked = g_object_get_data(G_OBJECT(frame), NAV_TAB_KEY);
	if (marked != NULL)
		return GPOINTER_TO_INT(marked) != 0;
	if (!LF_IS_UI_BUTTON(frame))
		return FALSE;
	name = lf_ui_frame_get_name(frame);
	if (name == NULL)
		return FALSE;
	tab = strstr(name, "Tab");
	if (tab == NULL)
		return FALSE;
	/* the selected-tab art and the tab marker are decorations, and a word
	 * that only contains "tab" (Table, Stable) is not a tab */
	return !g_str_has_suffix(name, "Selected") && !g_str_has_suffix(name, "Mark") &&
	       (g_ascii_isupper(tab[3]) || g_ascii_isdigit(tab[3]));
}

/* left to right, then top to bottom */
static gint
compare_tabs(
	gconstpointer a,
	gconstpointer b
){
	LfUiRect ra;
	LfUiRect rb;

	lf_ui_frame_get_rect(*(LfUiFrame * const *)a, &ra);
	lf_ui_frame_get_rect(*(LfUiFrame * const *)b, &rb);
	if (ra.y != rb.y)
		return ra.y < rb.y ? -1 : 1;
	if (ra.x != rb.x)
		return ra.x < rb.x ? -1 : 1;
	return 0;
}

gboolean
lf_ui_nav_cycle_tab(
	LfUiManager *ui,
	gint         step
){
	g_autoptr(GPtrArray) stops = NULL;
	g_autoptr(GPtrArray) tabs = NULL;
	g_autoptr(LfUiFrame) last = NULL;
	NavState *st;
	LfUiFrame *focus;
	LfUiFrame *target;
	LfUiRect rect;
	guint index;
	guint i;
	gfloat x;
	gfloat y;
	gfloat scale;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	stops = lf_ui_nav_get_stops(ui);
	tabs = g_ptr_array_new();
	for (i = 0; i < stops->len; i++)
		if (is_tab((LfUiFrame *)g_ptr_array_index(stops, i)))
			g_ptr_array_add(tabs, g_ptr_array_index(stops, i));
	if (tabs->len == 0)
		return FALSE;
	g_ptr_array_sort(tabs, compare_tabs);

	/* counted from the focused tab, else the one cycled to last, else the first */
	st = nav_state(ui);
	focus = lf_ui_nav_get_focus(ui);
	last = (LfUiFrame *)g_weak_ref_get(&st->last_tab);
	index = 0;
	if (focus != NULL && g_ptr_array_find(tabs, focus, &index)) {
		/* from the focus */
	} else if (last != NULL && g_ptr_array_find(tabs, last, &index)) {
		/* from the last tab cycled to */
	} else {
		index = step > 0 ? tabs->len - 1u : 0u;
	}
	index = (index + tabs->len + (step > 0 ? 1u : tabs->len - 1u)) % tabs->len;
	target = (LfUiFrame *)g_ptr_array_index(tabs, index);

	/* click it as the mouse would: at its centre, button 0 */
	lf_ui_frame_get_rect(target, &rect);
	scale = lf_ui_manager_get_canvas_scale(ui);
	x = (rect.x + rect.width / 2.0f) * scale;
	y = (rect.y + rect.height / 2.0f) * scale;
	lf_ui_manager_pointer_move(ui, x, y);
	lf_ui_manager_pointer_button(ui, 0, TRUE, x, y);
	lf_ui_manager_pointer_button(ui, 0, FALSE, x, y);
	g_weak_ref_set(&st->last_tab, target);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the pointer and the ring                                            */
/* ------------------------------------------------------------------ */

gboolean
lf_ui_nav_get_pointer(
	LfUiManager *ui,
	gfloat      *x,
	gfloat      *y
){
	LfUiFrame *focus;
	gfloat cx;
	gfloat cy;
	gfloat scale;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(x != NULL && y != NULL, FALSE);

	focus = lf_ui_nav_get_focus(ui);
	if (focus == NULL)
		return FALSE;
	scale = lf_ui_manager_get_canvas_scale(ui);
	centre_of(focus, &cx, &cy);
	*x = cx * scale;
	*y = cy * scale;
	return TRUE;
}

gboolean
lf_ui_nav_get_focus_rect(
	LfUiManager *ui,
	gfloat      *x,
	gfloat      *y,
	gfloat      *width,
	gfloat      *height
){
	LfUiFrame *focus;
	LfUiRect rect;
	gfloat scale;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(x != NULL && y != NULL && width != NULL && height != NULL, FALSE);

	focus = lf_ui_nav_get_focus(ui);
	if (focus == NULL || !lf_ui_frame_get_rect(focus, &rect))
		return FALSE;
	scale = lf_ui_manager_get_canvas_scale(ui);
	*x = rect.x * scale;
	*y = rect.y * scale;
	*width = rect.width * scale;
	*height = rect.height * scale;
	return TRUE;
}

gboolean
lf_ui_nav_note_mouse(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
){
	NavState *st;
	gboolean moved;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	st = nav_state(ui);
	moved = st->mouse_seen && (fabsf(st->mouse[0] - x) > 0.5f || fabsf(st->mouse[1] - y) > 0.5f);
	st->mouse[0] = x;
	st->mouse[1] = y;
	st->mouse_seen = TRUE;
	if (moved)
		lf_ui_nav_clear(ui);
	return moved;
}
