/*
 * lf-ui-font-string.h - a text region of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.7 (UI core + classic HUD).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_FONT_STRING_H
#define LF_UI_FONT_STRING_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "ui/lf-ui-frame.h"

G_BEGIN_DECLS

#define LF_TYPE_UI_FONT_STRING (lf_ui_font_string_get_type())

G_DECLARE_FINAL_TYPE(LfUiFontString, lf_ui_font_string, LF, UI_FONT_STRING, LfUiFrame)

/**
 * LfUiFontString:
 *
 * A frame that draws text (widget type name "FontString").  The font
 * id is skin specific: the classic skin uses ARENA2 font files
 * ("FONT0000.FNT" .. "FONT0004.FNT"), the modern skin theme font names;
 * %NULL picks the skin's default.  A font string without an explicit
 * size sizes itself to its text (lf_ui_skin_measure_text()); lines are
 * separated by "\n".  Until lf_ui_font_string_set_color() is called the
 * skin's default text colour is used (the classic skin: Daggerfall's
 * yellow with its brown drop shadow) and lf_ui_font_string_get_color()
 * reports white.
 *
 * Created with lf_ui_manager_create_frame(manager, "FontString", ...).
 */

/**
 * lf_ui_font_string_set_text:
 * @self: an #LfUiFontString
 * @text: (nullable): UTF-8 text, %NULL for none
 */
void
lf_ui_font_string_set_text(
	LfUiFontString *self,
	const gchar    *text
);

/**
 * lf_ui_font_string_get_text:
 * @self: an #LfUiFontString
 *
 * Returns: (transfer none) (nullable): the text
 */
const gchar *
lf_ui_font_string_get_text(LfUiFontString *self);

/**
 * lf_ui_font_string_set_font:
 * @self: an #LfUiFontString
 * @font: (nullable): font id, %NULL for the skin's default
 */
void
lf_ui_font_string_set_font(
	LfUiFontString *self,
	const gchar    *font
);

/**
 * lf_ui_font_string_get_font:
 * @self: an #LfUiFontString
 *
 * Returns: (transfer none) (nullable): the font id
 */
const gchar *
lf_ui_font_string_get_font(LfUiFontString *self);

/**
 * lf_ui_font_string_set_text_scale:
 * @self: an #LfUiFontString
 * @scale: the text's size factor (1 the font's own size; clamped to
 *   0.25 .. 4)
 *
 * M8 (U8.4): the HUD's pieces set `ui.hud-text-scale` here, apart from
 * the UI's scale; the measured size follows (lf_ui_skin_set_text_scale()).
 */
void
lf_ui_font_string_set_text_scale(
	LfUiFontString *self,
	gfloat          scale
);

/**
 * lf_ui_font_string_get_text_scale:
 * @self: an #LfUiFontString
 *
 * Returns: the text's size factor
 */
gfloat
lf_ui_font_string_get_text_scale(LfUiFontString *self);

/**
 * lf_ui_font_string_set_justify:
 * @self: an #LfUiFontString
 * @justify: horizontal alignment
 */
void
lf_ui_font_string_set_justify(
	LfUiFontString *self,
	LfUiJustify     justify
);

/**
 * lf_ui_font_string_get_justify:
 * @self: an #LfUiFontString
 *
 * Returns: the horizontal alignment (default %LF_UI_JUSTIFY_LEFT)
 */
LfUiJustify
lf_ui_font_string_get_justify(LfUiFontString *self);

/**
 * lf_ui_font_string_set_color:
 * @self: an #LfUiFontString
 * @red: 0..1
 * @green: 0..1
 * @blue: 0..1
 * @alpha: 0..1
 */
void
lf_ui_font_string_set_color(
	LfUiFontString *self,
	gfloat          red,
	gfloat          green,
	gfloat          blue,
	gfloat          alpha
);

/**
 * lf_ui_font_string_get_color:
 * @self: an #LfUiFontString
 * @rgba: (out caller-allocates) (array fixed-size=4): the colour
 */
void
lf_ui_font_string_get_color(
	LfUiFontString *self,
	gfloat         *rgba
);

G_END_DECLS

#endif /* LF_UI_FONT_STRING_H */
