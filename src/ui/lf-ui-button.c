/*
 * lf-ui-button.c - a clickable frame of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0); U2.7 implements states, label and clicks.
 */

#include "librefall.h"

struct _LfUiButton {
	LfUiFrame parent_instance;
};

G_DEFINE_FINAL_TYPE(LfUiButton, lf_ui_button, LF_TYPE_UI_FRAME)

static void
lf_ui_button_class_init(LfUiButtonClass *klass)
{
	(void)klass;
}

static void
lf_ui_button_init(LfUiButton *self)
{
	(void)self;
}

void
lf_ui_button_set_text(
	LfUiButton  *self,
	const gchar *text
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	(void)text;
}

const gchar *
lf_ui_button_get_text(LfUiButton *self)
{
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), NULL);

	return NULL;
}

LfUiFontString *
lf_ui_button_get_font_string(LfUiButton *self)
{
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), NULL);

	return NULL;
}

void
lf_ui_button_set_normal_texture(
	LfUiButton  *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	(void)source;
}

void
lf_ui_button_set_pushed_texture(
	LfUiButton  *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	(void)source;
}

void
lf_ui_button_set_highlight_texture(
	LfUiButton  *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	(void)source;
}

void
lf_ui_button_set_disabled_texture(
	LfUiButton  *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	(void)source;
}

void
lf_ui_button_set_enabled(
	LfUiButton *self,
	gboolean    enabled
){
	g_return_if_fail(LF_IS_UI_BUTTON(self));

	(void)enabled;
}

gboolean
lf_ui_button_get_enabled(LfUiButton *self)
{
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), FALSE);

	return TRUE;
}

gboolean
lf_ui_button_is_pressed(LfUiButton *self)
{
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), FALSE);

	return FALSE;
}

gboolean
lf_ui_button_click(
	LfUiButton *self,
	gint        button
){
	g_return_val_if_fail(LF_IS_UI_BUTTON(self), FALSE);

	(void)button;
	return FALSE;
}
