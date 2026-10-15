/*
 * lf-ui-font-string.c - a text region of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0); U2.7 implements text through the skin.
 */

#include "librefall.h"

struct _LfUiFontString {
	LfUiFrame parent_instance;
};

G_DEFINE_FINAL_TYPE(LfUiFontString, lf_ui_font_string, LF_TYPE_UI_FRAME)

static void
lf_ui_font_string_class_init(LfUiFontStringClass *klass)
{
	(void)klass;
}

static void
lf_ui_font_string_init(LfUiFontString *self)
{
	(void)self;
}

void
lf_ui_font_string_set_text(
	LfUiFontString *self,
	const gchar    *text
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));

	(void)text;
}

const gchar *
lf_ui_font_string_get_text(LfUiFontString *self)
{
	g_return_val_if_fail(LF_IS_UI_FONT_STRING(self), NULL);

	return NULL;
}

void
lf_ui_font_string_set_font(
	LfUiFontString *self,
	const gchar    *font
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));

	(void)font;
}

const gchar *
lf_ui_font_string_get_font(LfUiFontString *self)
{
	g_return_val_if_fail(LF_IS_UI_FONT_STRING(self), NULL);

	return NULL;
}

void
lf_ui_font_string_set_justify(
	LfUiFontString *self,
	LfUiJustify     justify
){
	g_return_if_fail(LF_IS_UI_FONT_STRING(self));

	(void)justify;
}

LfUiJustify
lf_ui_font_string_get_justify(LfUiFontString *self)
{
	g_return_val_if_fail(LF_IS_UI_FONT_STRING(self), LF_UI_JUSTIFY_LEFT);

	return LF_UI_JUSTIFY_LEFT;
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

	(void)red;
	(void)green;
	(void)blue;
	(void)alpha;
}

void
lf_ui_font_string_get_color(
	LfUiFontString *self,
	gfloat         *rgba
){
	guint i;

	g_return_if_fail(LF_IS_UI_FONT_STRING(self));
	g_return_if_fail(rgba != NULL);

	for (i = 0; i < 4; i++)
		rgba[i] = 1.0f;
}
