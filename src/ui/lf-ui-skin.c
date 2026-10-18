/*
 * lf-ui-skin.c - how UI frames look: the skin interface
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The interface dispatch is complete in the M2 contract (U2.0); missing
 * vfuncs are no-ops so a partial skin still works.  lf_ui_skin_new()
 * creates the classic skin (U2.7, lf-ui-skin-classic.c) or the modern
 * skin (lf-ui-skin-modern.c).
 */

#include "librefall.h"


G_DEFINE_INTERFACE(LfUiSkin, lf_ui_skin, G_TYPE_OBJECT)

static void
lf_ui_skin_default_init(LfUiSkinInterface *iface)
{
	(void)iface;
}

/* every LfUiSkinKind has a built-in skin; anything else is invalid */
LfUiSkin *
lf_ui_skin_new(
	LfUiSkinKind   kind,
	GError       **error
){
	switch (kind) {
	case LF_UI_SKIN_KIND_CLASSIC:
		return LF_UI_SKIN(lf_ui_skin_classic_new());
	case LF_UI_SKIN_KIND_MODERN:
		return LF_UI_SKIN(lf_ui_skin_modern_new());
	case LF_UI_SKIN_KIND_PLUS:
		/* M14 (U14.5) */
		return LF_UI_SKIN(lf_ui_skin_plus_new());
	default:
		break;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	            "unknown UI skin kind %d", (gint)kind);
	return NULL;
}

LfUiSkinKind
lf_ui_skin_get_kind(LfUiSkin *self)
{
	LfUiSkinInterface *iface;

	g_return_val_if_fail(LF_IS_UI_SKIN(self), LF_UI_SKIN_KIND_CLASSIC);

	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->get_kind == NULL)
		return LF_UI_SKIN_KIND_CLASSIC;
	return iface->get_kind(self);
}

gboolean
lf_ui_skin_load(
	LfUiSkin  *self,
	LfAssets  *assets,
	GError   **error
){
	LfUiSkinInterface *iface;

	g_return_val_if_fail(LF_IS_UI_SKIN(self), FALSE);
	g_return_val_if_fail(LF_IS_ASSETS(assets), FALSE);

	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->load == NULL)
		return TRUE;
	return iface->load(self, assets, error);
}

void
lf_ui_skin_release_gpu(LfUiSkin *self)
{
	LfUiSkinInterface *iface;

	g_return_if_fail(LF_IS_UI_SKIN(self));

	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->release_gpu != NULL)
		iface->release_gpu(self);
}

/*
 * lf_ui_skin_get_canvas:
 * Without a get_canvas vfunc: the classic 320x200 canvas scaled by the
 * largest integer that fits the screen (at least 1).
 */
void
lf_ui_skin_get_canvas(
	LfUiSkin *self,
	gint      screen_width,
	gint      screen_height,
	gfloat   *out_width,
	gfloat   *out_height,
	gfloat   *out_scale
){
	LfUiSkinInterface *iface;
	gint scale_x;
	gint scale_y;

	g_return_if_fail(LF_IS_UI_SKIN(self));
	g_return_if_fail(out_width != NULL && out_height != NULL && out_scale != NULL);

	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->get_canvas != NULL) {
		iface->get_canvas(self, screen_width, screen_height,
		                  out_width, out_height, out_scale);
		return;
	}

	scale_x = (gint)((gfloat)screen_width / (gfloat)LF_UI_SKIN_CLASSIC_WIDTH);
	scale_y = (gint)((gfloat)screen_height / (gfloat)LF_UI_SKIN_CLASSIC_HEIGHT);
	*out_width = (gfloat)LF_UI_SKIN_CLASSIC_WIDTH;
	*out_height = (gfloat)LF_UI_SKIN_CLASSIC_HEIGHT;
	*out_scale = (gfloat)MAX(1, MIN(scale_x, scale_y));
}

void
lf_ui_skin_begin(
	LfUiSkin *self,
	gint      screen_width,
	gint      screen_height
){
	LfUiSkinInterface *iface;

	g_return_if_fail(LF_IS_UI_SKIN(self));

	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->begin != NULL)
		iface->begin(self, screen_width, screen_height);
}

void
lf_ui_skin_end(LfUiSkin *self)
{
	LfUiSkinInterface *iface;

	g_return_if_fail(LF_IS_UI_SKIN(self));

	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->end != NULL)
		iface->end(self);
}

void
lf_ui_skin_draw_texture(
	LfUiSkin       *self,
	const gchar    *source,
	const LfUiRect *rect,
	const gfloat   *tint
){
	LfUiSkinInterface *iface;

	g_return_if_fail(LF_IS_UI_SKIN(self));
	g_return_if_fail(source != NULL && rect != NULL);

	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->draw_texture != NULL)
		iface->draw_texture(self, source, rect, tint);
}

void
lf_ui_skin_draw_text(
	LfUiSkin       *self,
	const gchar    *font,
	const gchar    *text,
	const LfUiRect *rect,
	LfUiJustify     justify,
	const gfloat   *color
){
	LfUiSkinInterface *iface;

	g_return_if_fail(LF_IS_UI_SKIN(self));
	g_return_if_fail(text != NULL && rect != NULL);

	/* M9: whole engine strings are translated as they are drawn */
	text = lf_l10n_translate(lf_l10n_get_default(), text);
	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->draw_text != NULL)
		iface->draw_text(self, font, text, rect, justify, color);
}

/* M8 (U8.4): the text scale lives on the skin object as qdata
 * (thousandths; 0 means 1) so the skin interface needs no new slot */
static GQuark
text_scale_quark(void)
{
	return g_quark_from_static_string("lf-ui-skin-text-scale");
}

void
lf_ui_skin_set_text_scale(
	LfUiSkin *self,
	gfloat    scale
){
	g_return_if_fail(LF_IS_UI_SKIN(self));

	if (!(scale > 0.0f))
		scale = 1.0f;
	scale = CLAMP(scale, 0.25f, 4.0f);
	g_object_set_qdata(G_OBJECT(self), text_scale_quark(),
	                   GINT_TO_POINTER((gint)(scale * 1000.0f + 0.5f)));
}

gfloat
lf_ui_skin_get_text_scale(LfUiSkin *self)
{
	gint thousandths;

	g_return_val_if_fail(LF_IS_UI_SKIN(self), 1.0f);

	thousandths = GPOINTER_TO_INT(g_object_get_qdata(G_OBJECT(self), text_scale_quark()));
	return thousandths > 0 ? (gfloat)thousandths / 1000.0f : 1.0f;
}

gboolean
lf_ui_skin_measure_text(
	LfUiSkin    *self,
	const gchar *font,
	const gchar *text,
	gfloat      *out_width,
	gfloat      *out_height
){
	LfUiSkinInterface *iface;
	gfloat width;
	gfloat height;

	g_return_val_if_fail(LF_IS_UI_SKIN(self), FALSE);
	g_return_val_if_fail(text != NULL, FALSE);

	width = 0.0f;
	height = 0.0f;
	/* measured as drawn: translated (lf_ui_skin_draw_text()) */
	text = lf_l10n_translate(lf_l10n_get_default(), text);
	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->measure_text == NULL ||
	    !iface->measure_text(self, font, text, &width, &height)) {
		width = 0.0f;
		height = 0.0f;
		if (out_width != NULL)
			*out_width = width;
		if (out_height != NULL)
			*out_height = height;
		return FALSE;
	}
	/* M8: the skins measure at the font's own size; the scale is linear */
	width *= lf_ui_skin_get_text_scale(self);
	height *= lf_ui_skin_get_text_scale(self);
	if (out_width != NULL)
		*out_width = width;
	if (out_height != NULL)
		*out_height = height;
	return TRUE;
}

void
lf_ui_skin_draw_fill(
	LfUiSkin       *self,
	const LfUiRect *rect,
	const gfloat   *color
){
	LfUiSkinInterface *iface;

	g_return_if_fail(LF_IS_UI_SKIN(self));
	g_return_if_fail(rect != NULL && color != NULL);

	iface = LF_UI_SKIN_GET_IFACE(self);
	if (iface->draw_fill != NULL)
		iface->draw_fill(self, rect, color);
}

/*
 * lf_ui_skin_get_art_skin:
 * M14 (U14.5): the classic skin itself, the modern skin's embedded one,
 * or the Plus skin's modern skin's.
 */
LfUiSkinClassic *
lf_ui_skin_get_art_skin(LfUiSkin *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN(self), NULL);

	if (LF_IS_UI_SKIN_CLASSIC(self))
		return LF_UI_SKIN_CLASSIC(self);
	if (LF_IS_UI_SKIN_MODERN(self))
		return lf_ui_skin_modern_get_classic(LF_UI_SKIN_MODERN(self));
	if (LF_IS_UI_SKIN_PLUS(self))
		return lf_ui_skin_modern_get_classic(lf_ui_skin_plus_get_modern(LF_UI_SKIN_PLUS(self)));
	return NULL;
}
