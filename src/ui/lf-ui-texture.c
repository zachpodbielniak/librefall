/*
 * lf-ui-texture.c - an image region of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0); U2.7 implements drawing through the skin.
 */

#include "librefall.h"

struct _LfUiTexture {
	LfUiFrame parent_instance;
};

G_DEFINE_FINAL_TYPE(LfUiTexture, lf_ui_texture, LF_TYPE_UI_FRAME)

static void
lf_ui_texture_class_init(LfUiTextureClass *klass)
{
	(void)klass;
}

static void
lf_ui_texture_init(LfUiTexture *self)
{
	(void)self;
}

void
lf_ui_texture_set_source(
	LfUiTexture *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_TEXTURE(self));

	(void)source;
}

const gchar *
lf_ui_texture_get_source(LfUiTexture *self)
{
	g_return_val_if_fail(LF_IS_UI_TEXTURE(self), NULL);

	return NULL;
}

void
lf_ui_texture_set_tint(
	LfUiTexture *self,
	gfloat       red,
	gfloat       green,
	gfloat       blue,
	gfloat       alpha
){
	g_return_if_fail(LF_IS_UI_TEXTURE(self));

	(void)red;
	(void)green;
	(void)blue;
	(void)alpha;
}

void
lf_ui_texture_get_tint(
	LfUiTexture *self,
	gfloat      *rgba
){
	guint i;

	g_return_if_fail(LF_IS_UI_TEXTURE(self));
	g_return_if_fail(rgba != NULL);

	for (i = 0; i < 4; i++)
		rgba[i] = 1.0f;
}
