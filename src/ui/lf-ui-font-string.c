/*
 * lf-ui-font-string.c - a text region of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Text drawn through the skin with a font id, justification and colour.
 * Without an explicit size the layout uses the measured text size.
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"

#include <string.h>

struct _LfUiFontString {
	LfUiFrame    parent_instance;

	gchar       *text;
	gchar       *font;
	LfUiJustify  justify;
	gfloat       color[4];
	gboolean     color_set;
	gfloat       text_scale;   /* M8 (U8.4): 1 = the font's size */
};

G_DEFINE_FINAL_TYPE(LfUiFontString, lf_ui_font_string, LF_TYPE_UI_FRAME)

/*
 * lf_ui_font_string_draw:
 * An explicit colour is multiplied by the effective alpha; without one
 * the skin's default colour is used (an invisible frame draws nothing,
 * a partly transparent one draws the default colour opaque).
 */
static void
lf_ui_font_string_draw(
	LfUiFrame      *frame,
	LfUiSkin       *skin,
	const LfUiRect *rect
){
	LfUiFontString *self;
	gfloat rgba[4];
	gfloat alpha;

	self = LF_UI_FONT_STRING(frame);
	if (self->text == NULL || *self->text == '\0')
		return;
	alpha = lf_ui_frame_get_effective_alpha(frame);
	if (alpha <= 0.0f)
		return;
	lf_ui_skin_set_text_scale(skin, self->text_scale);
	if (!self->color_set) {
		lf_ui_skin_draw_text(skin, self->font, self->text, rect, self->justify, NULL);
	} else {
		memcpy(rgba, self->color, sizeof(rgba));
		rgba[3] *= alpha;
		lf_ui_skin_draw_text(skin, self->font, self->text, rect, self->justify, rgba);
	}
	lf_ui_skin_set_text_scale(skin, 1.0f);
}

static void
lf_ui_font_string_finalize(GObject *object)
{
	LfUiFontString *self;

	self = LF_UI_FONT_STRING(object);
	g_free(self->text);
	g_free(self->font);

	G_OBJECT_CLASS(lf_ui_font_string_parent_class)->finalize(object);
}

static void
lf_ui_font_string_class_init(LfUiFontStringClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_ui_font_string_finalize;
	LF_UI_FRAME_CLASS(klass)->draw = lf_ui_font_string_draw;
}

static void
lf_ui_font_string_init(LfUiFontString *self)
{
	guint i;

	self->justify = LF_UI_JUSTIFY_LEFT;
	self->text_scale = 1.0f;
	for (i = 0; i < 4; i++)
		self->color[i] = 1.0f;
}

/* internal: the text size through the manager's skin */
gboolean
lf_ui_font_string_measure(
	LfUiFontString *self,
	gfloat         *width,
	gfloat         *height
){
	LfUiManager *manager;
	LfUiSkin *skin;

	*width = 0.0f;
	*height = 0.0f;
	if (self->text == NULL || *self->text == '\0')
		return FALSE;
	manager = lf_ui_frame_get_manager(LF_UI_FRAME(self));
	skin = manager != NULL ? lf_ui_manager_get_skin(manager) : NULL;
	if (skin == NULL)
		return FALSE;
	{
		gboolean ok;

		lf_ui_skin_set_text_scale(skin, self->text_scale);
		ok = lf_ui_skin_measure_text(skin, self->font, self->text, width, height);
		lf_ui_skin_set_text_scale(skin, 1.0f);
		return ok;
	}
}

/*
 * lf_ui_font_string_set_text_scale:
 * Clamped like the skin's; the layout measures again.
 */
void
lf_ui_font_string_set_text_scale(
	LfUiFontString *self,
	gfloat          scale
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));

	if (!(scale > 0.0f))
		scale = 1.0f;
	scale = CLAMP(scale, 0.25f, 4.0f);
	if (scale == self->text_scale)
		return;
	self->text_scale = scale;
	lf_ui_frame_invalidate_layout(LF_UI_FRAME(self));
}

gfloat
lf_ui_font_string_get_text_scale(LfUiFontString *self)
{
	g_return_val_if_fail(LF_IS_UI_FONT_STRING(self), 1.0f);
	return self->text_scale;
}

void
lf_ui_font_string_set_text(
	LfUiFontString *self,
	const gchar    *text
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));

	if (g_strcmp0(self->text, text) == 0)
		return;
	g_free(self->text);
	self->text = g_strdup(text);
}

const gchar *
lf_ui_font_string_get_text(LfUiFontString *self)
{
	g_return_val_if_fail(LF_IS_UI_FONT_STRING(self), NULL);

	return self->text;
}

void
lf_ui_font_string_set_font(
	LfUiFontString *self,
	const gchar    *font
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));

	if (g_strcmp0(self->font, font) == 0)
		return;
	g_free(self->font);
	self->font = g_strdup(font);
}

const gchar *
lf_ui_font_string_get_font(LfUiFontString *self)
{
	g_return_val_if_fail(LF_IS_UI_FONT_STRING(self), NULL);

	return self->font;
}

void
lf_ui_font_string_set_justify(
	LfUiFontString *self,
	LfUiJustify     justify
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));
	g_return_if_fail((gint)justify >= (gint)LF_UI_JUSTIFY_LEFT &&
	                 (gint)justify <= (gint)LF_UI_JUSTIFY_RIGHT);

	self->justify = justify;
}

LfUiJustify
lf_ui_font_string_get_justify(LfUiFontString *self)
{
	g_return_val_if_fail(LF_IS_UI_FONT_STRING(self), LF_UI_JUSTIFY_LEFT);

	return self->justify;
}

void
lf_ui_font_string_set_color(
	LfUiFontString *self,
	gfloat          red,
	gfloat          green,
	gfloat          blue,
	gfloat          alpha
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));

	self->color[0] = CLAMP(red, 0.0f, 1.0f);
	self->color[1] = CLAMP(green, 0.0f, 1.0f);
	self->color[2] = CLAMP(blue, 0.0f, 1.0f);
	self->color[3] = CLAMP(alpha, 0.0f, 1.0f);
	self->color_set = TRUE;
}

void
lf_ui_font_string_get_color(
	LfUiFontString *self,
	gfloat         *rgba
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));
	g_return_if_fail(rgba != NULL);

	memcpy(rgba, self->color, 4 * sizeof(gfloat));
}
