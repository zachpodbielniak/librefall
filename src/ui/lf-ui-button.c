/*
 * lf-ui-button.c - a clickable frame of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * State textures (normal, pushed, highlight, disabled), an optional
 * label (a FontString child covering the button) and clicks that run
 * OnClick.  The manager drives the pressed state from pointer input.
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"

#include <string.h>

struct _LfUiButton {
	LfUiFrame       parent_instance;

	gchar          *text;
	LfUiFontString *label;       /* weak: a child owned by the manager */
	gchar          *normal;
	gchar          *pushed;
	gchar          *highlight;
	gchar          *disabled;
	gboolean        enabled;
	gboolean        is_pressed;
};

G_DEFINE_FINAL_TYPE(LfUiButton, lf_ui_button, LF_TYPE_UI_FRAME)

/* the state texture, then the hover highlight on top */
static void
lf_ui_button_draw(
	LfUiFrame      *frame,
	LfUiSkin       *skin,
	const LfUiRect *rect
){
	LfUiButton *self;
	LfUiManager *manager;
	const gchar *source;
	gfloat tint[4];

	self = LF_UI_BUTTON(frame);
	tint[0] = 1.0f;
	tint[1] = 1.0f;
	tint[2] = 1.0f;
	tint[3] = lf_ui_frame_get_effective_alpha(frame);
	if (tint[3] <= 0.0f)
		return;

	source = self->normal;
	if (!self->enabled && self->disabled != NULL)
		source = self->disabled;
	else if (self->enabled && self->is_pressed && self->pushed != NULL)
		source = self->pushed;
	if (source != NULL)
		lf_ui_skin_draw_texture(skin, source, rect, tint);

	manager = lf_ui_frame_get_manager(frame);
	if (self->enabled && self->highlight != NULL && manager != NULL &&
	    lf_ui_manager_get_hover(manager) == frame)
		lf_ui_skin_draw_texture(skin, self->highlight, rect, tint);
	/* M14 (U14.5): the Plus skin glows around a hovered button that has
	 * no highlight art of its own (most classic buttons are invisible
	 * spots on a window's art) */
	else if (self->enabled && self->highlight == NULL && manager != NULL &&
	         LF_IS_UI_SKIN_PLUS(skin) && lf_ui_manager_get_hover(manager) == frame)
		lf_ui_skin_plus_draw_highlight(LF_UI_SKIN_PLUS(skin), rect, self->is_pressed);
}

static void
lf_ui_button_dispose(GObject *object)
{
	LfUiButton *self;

	self = LF_UI_BUTTON(object);
	if (self->label != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->label), (gpointer *)&self->label);
		self->label = NULL;
	}

	G_OBJECT_CLASS(lf_ui_button_parent_class)->dispose(object);
}

static void
lf_ui_button_finalize(GObject *object)
{
	LfUiButton *self;

	self = LF_UI_BUTTON(object);
	g_free(self->text);
	g_free(self->normal);
	g_free(self->pushed);
	g_free(self->highlight);
	g_free(self->disabled);

	G_OBJECT_CLASS(lf_ui_button_parent_class)->finalize(object);
}

static void
lf_ui_button_class_init(LfUiButtonClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ui_button_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_ui_button_finalize;
	LF_UI_FRAME_CLASS(klass)->draw = lf_ui_button_draw;
}

static void
lf_ui_button_init(LfUiButton *self)
{
	self->enabled = TRUE;
}

/* the label child, created on first use; NULL without a manager */
static LfUiFontString *
ensure_label(LfUiButton *self)
{
	LfUiManager *manager;
	LfUiFrame *label;
	g_autoptr(GError) error = NULL;

	if (self->label != NULL && !lf_ui_frame_is_destroyed(LF_UI_FRAME(self->label)))
		return self->label;
	if (self->label != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->label), (gpointer *)&self->label);
	self->label = NULL;
	manager = lf_ui_frame_get_manager(LF_UI_FRAME(self));
	if (manager == NULL)
		return NULL;

	label = lf_ui_manager_create_frame(manager, "FontString", NULL, LF_UI_FRAME(self),
	                                   lf_ui_frame_get_owner(LF_UI_FRAME(self)), &error);
	if (label == NULL) {
		g_message("button label: %s", error->message);
		return NULL;
	}
	lf_ui_frame_set_all_points(label, NULL);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(label), LF_UI_JUSTIFY_CENTER);
	self->label = LF_UI_FONT_STRING(label);
	g_object_add_weak_pointer(G_OBJECT(label), (gpointer *)&self->label);
	return self->label;
}

void
lf_ui_button_set_text(
	LfUiButton  *self,
	const gchar *text
){
	LfUiFontString *label;

	g_return_if_fail(LF_IS_UI_BUTTON(self));

	g_free(self->text);
	self->text = g_strdup(text);
	if (text == NULL && self->label == NULL)
		return;
	label = ensure_label(self);
	if (label != NULL)
		lf_ui_font_string_set_text(label, text);
}

const gchar *
lf_ui_button_get_text(LfUiButton *self)
{
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), NULL);

	return self->text;
}

LfUiFontString *
lf_ui_button_get_font_string(LfUiButton *self)
{
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), NULL);

	if (self->label != NULL && lf_ui_frame_is_destroyed(LF_UI_FRAME(self->label)))
		return NULL;
	return self->label;
}

/* replaces one of the state texture strings */
static void
set_string(
	gchar       **slot,
	const gchar  *value
){
	g_free(*slot);
	*slot = g_strdup(value);
}

void
lf_ui_button_set_normal_texture(
	LfUiButton  *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	set_string(&self->normal, source);
}

void
lf_ui_button_set_pushed_texture(
	LfUiButton  *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	set_string(&self->pushed, source);
}

void
lf_ui_button_set_highlight_texture(
	LfUiButton  *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	set_string(&self->highlight, source);
}

void
lf_ui_button_set_disabled_texture(
	LfUiButton  *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	set_string(&self->disabled, source);
}

void
lf_ui_button_set_enabled(
	LfUiButton *self,
	gboolean    enabled
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	self->enabled = enabled ? TRUE : FALSE;
	if (!self->enabled)
		self->is_pressed = FALSE;
}

gboolean
lf_ui_button_get_enabled(LfUiButton *self)
{
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), FALSE);

	return self->enabled;
}

gboolean
lf_ui_button_is_pressed(LfUiButton *self)
{
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), FALSE);

	return self->is_pressed;
}

void
lf_ui_button_set_pressed(
	LfUiButton *self,
	gboolean    pressed
){
	self->is_pressed = (pressed && self->enabled) ? TRUE : FALSE;
}

/* internal: OnClick with "button", "x", "y" when enabled */
gboolean
lf_ui_button_click_at(
	LfUiButton *self,
	gint        button,
	gdouble     x,
	gdouble     y
){
	g_autoptr(LfHookEvent) args = NULL;

	if (!self->enabled)
		return FALSE;
	args = lf_ui_args_new();
	lf_hook_event_set_int(args, "button", button);
	lf_hook_event_set_double(args, "x", x);
	lf_hook_event_set_double(args, "y", y);
	lf_ui_frame_run_script(LF_UI_FRAME(self), LF_UI_SCRIPT_ON_CLICK, args);
	return TRUE;
}

/* a programmatic click happens at the centre of the last layout */
gboolean
lf_ui_button_click(
	LfUiButton *self,
	gint        button
){
	LfUiRect rect;

	g_return_val_if_fail(LF_IS_UI_BUTTON(self), FALSE);

	if (!lf_ui_frame_get_rect(LF_UI_FRAME(self), &rect))
		memset(&rect, 0, sizeof(rect));
	return lf_ui_button_click_at(self, button,
	                             (gdouble)(rect.x + rect.width * 0.5f),
	                             (gdouble)(rect.y + rect.height * 0.5f));
}
