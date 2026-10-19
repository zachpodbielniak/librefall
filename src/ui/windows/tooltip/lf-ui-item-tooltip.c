/*
 * lf-ui-item-tooltip.c - the hover tooltip of items in the windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The update runs every frame from the overlay's OnUpdate script: it
 * finds the hovered frame's binding, rebuilds the tooltips only when the
 * item, its source, the compare key or half a second changed (the hook
 * runs script handlers, so it must not run every frame), places them
 * with the generic LrgTooltipLayout helpers, and hands the layouts to
 * the overlay frame, which draws them through the skin.
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"

#include <math.h>
#include <string.h>

#define STATE_KEY "lf-ui-item-tooltip-state"
#define BINDING_KEY "lf-ui-item-tooltip-binding"

/* the tooltips rebuild this often while one item stays under the pointer */
#define REFRESH_SECONDS (0.5)

/* at most the item and two worn items */
#define MAX_TOOLTIPS (3)

/* the gap kept between the pointer and the tooltips */
#define POINTER_GAP (4.0f)

/* --- the overlay frame --- */

struct _LfUiItemTooltipFrame {
	LfUiFrame          parent_instance;

	LrgTooltipLayout  *layouts[MAX_TOOLTIPS];
	gfloat             xs[MAX_TOOLTIPS];
	gfloat             ys[MAX_TOOLTIPS];
	guint              count;
};

G_DEFINE_FINAL_TYPE(LfUiItemTooltipFrame, lf_ui_item_tooltip_frame, LF_TYPE_UI_FRAME)

/* what the layout's callbacks draw into */
typedef struct {
	LfUiSkin *skin;
	gfloat    alpha;
} DrawTarget;

static void
color_floats(
	guint32  rgba,
	gfloat   alpha,
	gfloat  *out
){
	out[0] = (gfloat)((rgba >> 24) & 0xFFu) / 255.0f;
	out[1] = (gfloat)((rgba >> 16) & 0xFFu) / 255.0f;
	out[2] = (gfloat)((rgba >> 8) & 0xFFu) / 255.0f;
	out[3] = (gfloat)(rgba & 0xFFu) / 255.0f * alpha;
}

static void
draw_fill(
	gfloat   x,
	gfloat   y,
	gfloat   width,
	gfloat   height,
	guint32  color,
	gpointer user_data
){
	DrawTarget *target;
	LfUiRect rect;
	gfloat rgba[4];

	target = (DrawTarget *)user_data;
	rect.x = x;
	rect.y = y;
	rect.width = width;
	rect.height = height;
	color_floats(color, target->alpha, rgba);
	lf_ui_skin_draw_fill(target->skin, &rect, rgba);
}

static void
draw_text(
	const gchar *text,
	gfloat       x,
	gfloat       y,
	guint32      color,
	gpointer     user_data
){
	DrawTarget *target;
	LfUiRect rect;
	gfloat rgba[4];

	target = (DrawTarget *)user_data;
	rect.x = x;
	rect.y = y;
	rect.width = 400.0f;
	rect.height = 12.0f;
	color_floats(color, target->alpha, rgba);
	lf_ui_skin_draw_text(target->skin, NULL, text, &rect, LF_UI_JUSTIFY_LEFT, rgba);
}

/* a disc of @radius round (@cx, @cy) as one fill per pixel row */
static void
draw_disc(
	gfloat   cx,
	gfloat   cy,
	gfloat   radius,
	guint32  color,
	gpointer user_data
){
	gfloat dy;

	for (dy = -radius + 0.5f; dy < radius; dy += 1.0f) {
		gfloat half;

		half = sqrtf(MAX(radius * radius - dy * dy, 0.0f));
		draw_fill(cx - half, cy + dy - 0.5f, half * 2.0f, 1.0f, color, user_data);
	}
}

/* the "coin" icon: a small gold disc with a dark rim (the M21
 * integration's window check found the two square fills read as a
 * yellow box); other icons are left out */
static void
draw_icon(
	const gchar *icon,
	gfloat       x,
	gfloat       y,
	gfloat       size,
	gpointer     user_data
){
	gfloat radius;

	if (g_strcmp0(icon, "coin") != 0)
		return;
	radius = MAX(size * 0.5f - 1.0f, 1.0f);
	draw_disc(x + size * 0.5f, y + size * 0.5f, radius, 0xB8860BFFu, user_data);
	draw_disc(x + size * 0.5f, y + size * 0.5f, MAX(radius - 1.0f, 0.5f), 0xFFD700FFu, user_data);
}

static void
lf_ui_item_tooltip_frame_draw(
	LfUiFrame      *frame,
	LfUiSkin       *skin,
	const LfUiRect *rect
){
	LfUiItemTooltipFrame *self;
	LrgTooltipDrawFuncs funcs;
	DrawTarget target;
	guint i;

	(void)rect;
	self = LF_UI_ITEM_TOOLTIP_FRAME(frame);
	funcs.fill_rect = draw_fill;
	funcs.draw_text = draw_text;
	funcs.draw_icon = draw_icon;
	target.skin = skin;
	target.alpha = lf_ui_frame_get_effective_alpha(frame);
	for (i = 0; i < self->count; i++)
		lrg_tooltip_layout_draw(self->layouts[i], self->xs[i], self->ys[i], &funcs, &target);
}

static void
frame_clear(LfUiItemTooltipFrame *self)
{
	guint i;

	for (i = 0; i < MAX_TOOLTIPS; i++)
		g_clear_pointer(&self->layouts[i], lrg_tooltip_layout_unref);
	self->count = 0;
}

static void
lf_ui_item_tooltip_frame_finalize(GObject *object)
{
	frame_clear(LF_UI_ITEM_TOOLTIP_FRAME(object));
	G_OBJECT_CLASS(lf_ui_item_tooltip_frame_parent_class)->finalize(object);
}

static void
lf_ui_item_tooltip_frame_class_init(LfUiItemTooltipFrameClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_ui_item_tooltip_frame_finalize;
	LF_UI_FRAME_CLASS(klass)->draw = lf_ui_item_tooltip_frame_draw;
}

static void
lf_ui_item_tooltip_frame_init(LfUiItemTooltipFrame *self)
{
	(void)self;
}

/* --- bindings --- */

typedef struct {
	LfItem           *item;          /* owned, or NULL with a resolver */
	LfTooltipSource   source;
	gchar            *label;
	gint              price;
	LfUiItemResolver  resolver;
	gpointer          user_data;
	GDestroyNotify    notify;
} Binding;

static void
binding_free(gpointer data)
{
	Binding *binding;

	binding = (Binding *)data;
	g_clear_object(&binding->item);
	g_free(binding->label);
	if (binding->notify != NULL)
		binding->notify(binding->user_data);
	g_free(binding);
}

void
lf_ui_item_tooltip_bind(
	LfUiFrame       *frame,
	LfItem          *item,
	LfTooltipSource  source,
	const gchar     *price_label,
	gint             price
){
	Binding *binding;

	g_return_if_fail(LF_IS_UI_FRAME(frame));
	g_return_if_fail(LF_IS_ITEM(item));

	binding = g_new0(Binding, 1);
	binding->item = (LfItem *)g_object_ref(item);
	binding->source = source;
	binding->label = g_strdup(price_label);
	binding->price = price;
	g_object_set_data_full(G_OBJECT(frame), BINDING_KEY, binding, binding_free);
}

void
lf_ui_item_tooltip_bind_resolver(
	LfUiFrame        *frame,
	LfUiItemResolver  resolver,
	gpointer          user_data,
	GDestroyNotify    notify
){
	Binding *binding;

	g_return_if_fail(LF_IS_UI_FRAME(frame));
	g_return_if_fail(resolver != NULL);

	binding = g_new0(Binding, 1);
	binding->price = -1;
	binding->resolver = resolver;
	binding->user_data = user_data;
	binding->notify = notify;
	g_object_set_data_full(G_OBJECT(frame), BINDING_KEY, binding, binding_free);
}

void
lf_ui_item_tooltip_unbind(LfUiFrame *frame)
{
	g_return_if_fail(LF_IS_UI_FRAME(frame));

	g_object_set_data(G_OBJECT(frame), BINDING_KEY, NULL);
}

/* --- the state --- */

typedef struct {
	LfUiManager    *ui;                  /* borrowed: owns the state */
	GWeakRef        session;
	gfloat          pointer_x;
	gfloat          pointer_y;
	gboolean        pointer_known;

	/* what is shown */
	LfItem         *shown;               /* owned */
	LfTooltipSource shown_source;
	gboolean        shown_compare;
	gint            shown_price;
	gdouble         age;
	LrgTooltip     *tooltips[MAX_TOOLTIPS];
	LrgTooltipLayout *layouts[MAX_TOOLTIPS];
	LfUiRect        rects[MAX_TOOLTIPS];
	guint           count;
} State;

static void
state_clear_shown(State *state)
{
	guint i;

	g_clear_object(&state->shown);
	for (i = 0; i < MAX_TOOLTIPS; i++) {
		g_clear_object(&state->tooltips[i]);
		g_clear_pointer(&state->layouts[i], lrg_tooltip_layout_unref);
	}
	state->count = 0;
}

static void
state_free(gpointer data)
{
	State *state;

	state = (State *)data;
	state_clear_shown(state);
	g_weak_ref_clear(&state->session);
	g_free(state);
}

static State *
state_of(LfUiManager *ui)
{
	return (State *)g_object_get_data(G_OBJECT(ui), STATE_KEY);
}

void
lf_ui_item_tooltip_set_pointer(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
){
	State *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = state_of(ui);
	if (state == NULL)
		return;
	state->pointer_x = x;
	state->pointer_y = y;
	state->pointer_known = TRUE;
}

/* the binding of a frame or its nearest bound ancestor */
static Binding *
find_binding(
	LfUiFrame  *frame,
	LfUiFrame **out_owner
){
	guint depth;

	for (depth = 0; frame != NULL && depth < 6; depth++) {
		Binding *binding;

		binding = (Binding *)g_object_get_data(G_OBJECT(frame), BINDING_KEY);
		if (binding != NULL) {
			*out_owner = frame;
			return binding;
		}
		frame = lf_ui_frame_get_parent(frame);
	}
	return NULL;
}

/* the text measure of the layouts: the skin's, 6 x 8 per character without one */
static void
measure_text(
	const gchar *text,
	gfloat      *width,
	gfloat      *height,
	gpointer     user_data
){
	LfUiSkin *skin;
	gfloat w;
	gfloat h;

	skin = (LfUiSkin *)user_data;
	w = 6.0f * (gfloat)g_utf8_strlen(text, -1);
	h = 8.0f;
	if (skin != NULL)
		lf_ui_skin_measure_text(skin, NULL, text, &w, &h);
	*width = w;
	*height = h;
}

/* builds one tooltip and its layout into slot @slot of the state */
static gboolean
build_one(
	State            *state,
	LfItemTooltips   *service,
	LfSession        *session,
	LfItem           *item,
	LfTooltipSource   source,
	gboolean          comparison,
	LfItem           *compare_item,
	const gchar      *label,
	gint              price,
	LfUiSkin         *skin,
	guint             slot
){
	g_autoptr(LfTooltipContext) context = NULL;
	g_autoptr(GError) error = NULL;
	LrgTooltip *tooltip;

	context = lf_tooltip_context_new(session, item, source);
	lf_tooltip_context_set_comparison(context, comparison);
	lf_tooltip_context_set_compare_item(context, compare_item);
	if (price >= 0)
		lf_tooltip_context_set_price(context, label, price);
	tooltip = lf_item_tooltips_build(service, context, &error);
	if (tooltip == NULL) {
		g_debug("item tooltip: %s", error->message);
		return FALSE;
	}
	state->layouts[slot] = lrg_tooltip_layout_new(tooltip, NULL, measure_text, skin, &error);
	if (state->layouts[slot] == NULL) {
		g_debug("item tooltip layout: %s", error->message);
		g_object_unref(tooltip);
		return FALSE;
	}
	state->tooltips[slot] = tooltip;
	return TRUE;
}

/* builds the item's tooltip and, with the compare key, the worn items' */
static void
rebuild(
	State           *state,
	LfSession       *session,
	LfItem          *item,
	LfTooltipSource  source,
	gboolean         compare,
	const gchar     *label,
	gint             price
){
	g_autoptr(GPtrArray) worn = NULL;
	LfItemTooltips *service;
	LfUiSkin *skin;
	guint i;

	state_clear_shown(state);
	service = lf_item_tooltips_get_for_session(session);
	if (service == NULL)
		return;
	skin = lf_ui_manager_get_skin(state->ui);
	worn = compare ? lf_item_tooltips_get_equipped_for(session, item)
	               : g_ptr_array_new_with_free_func(g_object_unref);
	if (!build_one(state, service, session, item, source, FALSE,
	               worn->len > 0 ? (LfItem *)g_ptr_array_index(worn, 0) : NULL, label, price, skin, 0))
		return;
	state->count = 1;
	state->shown = (LfItem *)g_object_ref(item);
	for (i = 0; i < worn->len && i < MAX_TOOLTIPS - 1; i++) {
		if (!build_one(state, service, session, (LfItem *)g_ptr_array_index(worn, i),
		               LF_TOOLTIP_SOURCE_PAPER_DOLL, TRUE, NULL, NULL, -1, skin, state->count))
			break;
		state->count++;
	}
}

/* positions the tooltips about the anchor and hands them to the overlay frame */
static void
place(
	State                *state,
	LfUiItemTooltipFrame *frame,
	gfloat                ax,
	gfloat                ay
){
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat xs[MAX_TOOLTIPS];
	gfloat ys[MAX_TOOLTIPS];
	guint i;

	canvas_w = 320.0f;
	canvas_h = 200.0f;
	lf_ui_manager_get_canvas_size(state->ui, &canvas_w, &canvas_h);
	memset(xs, 0, sizeof(xs));
	memset(ys, 0, sizeof(ys));
	if (state->count == 1) {
		lrg_tooltip_place(lrg_tooltip_layout_get_width(state->layouts[0]),
		                  lrg_tooltip_layout_get_height(state->layouts[0]), ax, ay, POINTER_GAP,
		                  canvas_w, canvas_h, &xs[0], &ys[0]);
	} else {
		gfloat w1;
		gfloat w2;

		w1 = lrg_tooltip_layout_get_width(state->layouts[0]);
		w2 = lrg_tooltip_layout_get_width(state->layouts[1]);
		if (lrg_tooltip_place_pair(w1, lrg_tooltip_layout_get_height(state->layouts[0]), w2,
		                           lrg_tooltip_layout_get_height(state->layouts[1]), ax, ay,
		                           POINTER_GAP, canvas_w, canvas_h, &xs[0], &ys[0], &xs[1], &ys[1])) {
			/* a second worn item goes beside the first, or under it without room */
			if (state->count > 2) {
				gfloat w3;

				w3 = lrg_tooltip_layout_get_width(state->layouts[2]);
				if (xs[1] + w2 + POINTER_GAP + w3 <= canvas_w) {
					xs[2] = xs[1] + w2 + POINTER_GAP;
					ys[2] = ys[1];
				} else {
					xs[2] = xs[1];
					ys[2] = MIN(ys[1] + lrg_tooltip_layout_get_height(state->layouts[1]) + POINTER_GAP,
					            MAX(canvas_h - lrg_tooltip_layout_get_height(state->layouts[2]), 0.0f));
				}
			}
		} else if (state->count > 2) {
			xs[2] = xs[1];
			ys[2] = MIN(ys[1] + lrg_tooltip_layout_get_height(state->layouts[1]) + POINTER_GAP,
			            MAX(canvas_h - lrg_tooltip_layout_get_height(state->layouts[2]), 0.0f));
		}
	}
	frame_clear(frame);
	for (i = 0; i < state->count; i++) {
		frame->layouts[i] = lrg_tooltip_layout_ref(state->layouts[i]);
		frame->xs[i] = xs[i];
		frame->ys[i] = ys[i];
		state->rects[i].x = xs[i];
		state->rects[i].y = ys[i];
		state->rects[i].width = lrg_tooltip_layout_get_width(state->layouts[i]);
		state->rects[i].height = lrg_tooltip_layout_get_height(state->layouts[i]);
	}
	frame->count = state->count;
}

static void
hide_overlay(
	State                *state,
	LfUiItemTooltipFrame *frame
){
	/* the overlay stays shown (a hidden frame's OnUpdate would not run): it draws nothing without layouts */
	state_clear_shown(state);
	frame_clear(frame);
}

void
lf_ui_item_tooltip_update(
	LfUiManager *ui,
	gdouble      elapsed
){
	g_autoptr(LfSession) session = NULL;
	LfUiItemTooltipFrame *frame;
	LfItemTooltips *service;
	LfUiFrame *hover;
	LfUiFrame *owner;
	LfConfig *config;
	Binding *binding;
	LfTooltipSource source;
	LfItem *item;
	State *state;
	gboolean enabled;
	gboolean compare;
	gboolean changed;
	LfUiRect rect;
	gfloat ax;
	gfloat ay;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = state_of(ui);
	frame = (LfUiItemTooltipFrame *)lf_ui_manager_get_frame(ui, LF_UI_ITEM_TOOLTIP_NAME);
	if (state == NULL || frame == NULL)
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	config = lf_ui_manager_get_config(ui);
	enabled = FALSE;
	if (config != NULL)
		g_object_get(config, "ui-item-tooltips", &enabled, NULL);
	if (!(elapsed >= 0.0) || !isfinite(elapsed))
		elapsed = 0.0;
	if (!enabled || session == NULL) {
		hide_overlay(state, frame);
		return;
	}

	/* the hovered frame's item (a resolver names it by the pointer) */
	hover = lf_ui_manager_get_hover(ui);
	owner = NULL;
	binding = hover != NULL && lf_ui_frame_is_visible(hover) ? find_binding(hover, &owner) : NULL;
	item = NULL;
	source = LF_TOOLTIP_SOURCE_OTHER;
	if (binding != NULL) {
		if (binding->resolver != NULL)
			item = binding->resolver(owner, state->pointer_x, state->pointer_y, &source, binding->user_data);
		else {
			item = binding->item;
			source = binding->source;
		}
	}
	if (item == NULL) {
		hide_overlay(state, frame);
		return;
	}

	/* rebuild only when something it shows changed */
	service = lf_item_tooltips_get_for_session(session);
	compare = service != NULL && lf_item_tooltips_get_compare_held(service);
	state->age += elapsed;
	changed = state->shown != item || state->shown_source != source || state->shown_compare != compare ||
	          state->shown_price != (binding->resolver != NULL ? -1 : binding->price) ||
	          state->age >= REFRESH_SECONDS || state->count == 0;
	if (changed) {
		g_autoptr(LfItem) keep = NULL;

		keep = (LfItem *)g_object_ref(item);
		rebuild(state, session, keep, source, compare,
		        binding->resolver != NULL ? NULL : binding->label,
		        binding->resolver != NULL ? -1 : binding->price);
		state->shown_source = source;
		state->shown_compare = compare;
		state->shown_price = binding->resolver != NULL ? -1 : binding->price;
		state->age = 0.0;
	}
	if (state->count == 0) {
		hide_overlay(state, frame);
		return;
	}

	/* about the pointer; without one (no input yet) under the hovered frame */
	if (state->pointer_known) {
		ax = state->pointer_x;
		ay = state->pointer_y;
	} else if (lf_ui_frame_get_rect(owner, &rect)) {
		ax = rect.x + rect.width;
		ay = rect.y;
	} else {
		ax = 0.0f;
		ay = 0.0f;
	}
	place(state, frame, ax, ay);
}

LfItem *
lf_ui_item_tooltip_get_shown(
	LfUiManager *ui,
	guint       *out_count
){
	State *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = state_of(ui);
	if (out_count != NULL)
		*out_count = state != NULL ? state->count : 0;
	return state != NULL && state->count > 0 ? state->shown : NULL;
}

gchar *
lf_ui_item_tooltip_get_text(
	LfUiManager *ui,
	guint        index
){
	State *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = state_of(ui);
	if (state == NULL || index >= state->count || state->tooltips[index] == NULL)
		return NULL;
	return lrg_tooltip_to_string(state->tooltips[index]);
}

gboolean
lf_ui_item_tooltip_get_rect(
	LfUiManager *ui,
	guint        index,
	LfUiRect    *out_rect
){
	State *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(out_rect != NULL, FALSE);

	state = state_of(ui);
	if (state == NULL || index >= state->count)
		return FALSE;
	*out_rect = state->rects[index];
	return TRUE;
}

/* --- install --- */

static void
on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	/* lf_ui_manager_update() passes "delta" */
	lf_ui_item_tooltip_update(LF_UI_MANAGER(user_data),
	                          args != NULL ? lf_hook_event_get_double(args, "delta", 0.0) : 0.0);
}

gboolean
lf_ui_item_tooltip_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	LfUiFrame *frame;
	State *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (state_of(ui) != NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_FAILED, "the item tooltip is installed already");
		return FALSE;
	}
	frame = lf_ui_manager_create_frame(ui, "ItemTooltip", LF_UI_ITEM_TOOLTIP_NAME, NULL, NULL, error);
	if (frame == NULL)
		return FALSE;
	/* the whole canvas, above everything, never taking the pointer */
	lf_ui_frame_set_all_points(frame, NULL);
	lf_ui_frame_set_strata(frame, LF_UI_STRATA_TOOLTIP);
	lf_ui_frame_set_level(frame, 200);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);

	state = g_new0(State, 1);
	state->ui = ui;
	g_weak_ref_init(&state->session, session);
	g_object_set_data_full(G_OBJECT(ui), STATE_KEY, state, state_free);
	lf_ui_frame_set_script(frame, LF_UI_SCRIPT_ON_UPDATE, on_update, ui, NULL);
	return TRUE;
}
