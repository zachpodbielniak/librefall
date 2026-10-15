/*
 * lf-ui-button.h - a clickable frame of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.7 (UI core + classic HUD).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_BUTTON_H
#define LF_UI_BUTTON_H

#include <glib-object.h>
#include "lf-types.h"
#include "ui/lf-ui-frame.h"
#include "ui/lf-ui-font-string.h"

G_BEGIN_DECLS

#define LF_TYPE_UI_BUTTON (lf_ui_button_get_type())

G_DECLARE_FINAL_TYPE(LfUiButton, lf_ui_button, LF, UI_BUTTON, LfUiFrame)

/**
 * LfUiButton:
 *
 * A frame that reacts to clicks (widget type name "Button"): mouse
 * enabled from creation, normal/pushed/highlight/disabled texture
 * sources, an optional label (an #LfUiFontString child created on
 * first use).  A click on an enabled button runs
 * %LF_UI_SCRIPT_ON_CLICK with "button" (int), "x", "y" (doubles).
 * Classic Daggerfall windows are mostly one background image with
 * invisible buttons over it, so every texture is optional.
 *
 * Created with lf_ui_manager_create_frame(manager, "Button", ...).
 */

/**
 * lf_ui_button_set_text:
 * @self: an #LfUiButton
 * @text: (nullable): label text, %NULL for none
 */
void
lf_ui_button_set_text(
	LfUiButton  *self,
	const gchar *text
);

/**
 * lf_ui_button_get_text:
 * @self: an #LfUiButton
 *
 * Returns: (transfer none) (nullable): the label text
 */
const gchar *
lf_ui_button_get_text(LfUiButton *self);

/**
 * lf_ui_button_get_font_string:
 * @self: an #LfUiButton
 *
 * Returns: (transfer none) (nullable): the label, %NULL before
 *   lf_ui_button_set_text()
 */
LfUiFontString *
lf_ui_button_get_font_string(LfUiButton *self);

/**
 * lf_ui_button_set_normal_texture:
 * @self: an #LfUiButton
 * @source: (nullable): texture source (see #LfUiTexture)
 */
void
lf_ui_button_set_normal_texture(
	LfUiButton  *self,
	const gchar *source
);

/**
 * lf_ui_button_set_pushed_texture:
 * @self: an #LfUiButton
 * @source: (nullable): texture source while pressed
 */
void
lf_ui_button_set_pushed_texture(
	LfUiButton  *self,
	const gchar *source
);

/**
 * lf_ui_button_set_highlight_texture:
 * @self: an #LfUiButton
 * @source: (nullable): texture source drawn over the button while hovered
 */
void
lf_ui_button_set_highlight_texture(
	LfUiButton  *self,
	const gchar *source
);

/**
 * lf_ui_button_set_disabled_texture:
 * @self: an #LfUiButton
 * @source: (nullable): texture source while disabled
 */
void
lf_ui_button_set_disabled_texture(
	LfUiButton  *self,
	const gchar *source
);

/**
 * lf_ui_button_set_enabled:
 * @self: an #LfUiButton
 * @enabled: whether clicks are accepted (default %TRUE)
 */
void
lf_ui_button_set_enabled(
	LfUiButton *self,
	gboolean    enabled
);

/**
 * lf_ui_button_get_enabled:
 * @self: an #LfUiButton
 *
 * Returns: whether clicks are accepted
 */
gboolean
lf_ui_button_get_enabled(LfUiButton *self);

/**
 * lf_ui_button_is_pressed:
 * @self: an #LfUiButton
 *
 * Returns: %TRUE while a pointer button is held on it
 */
gboolean
lf_ui_button_is_pressed(LfUiButton *self);

/**
 * lf_ui_button_click:
 * @self: an #LfUiButton
 * @button: pointer button number (0 = left)
 *
 * Clicks programmatically (scripts, keyboard shortcuts, tests).
 *
 * Returns: %TRUE when the button is enabled and its OnClick ran or
 *   there was none
 */
gboolean
lf_ui_button_click(
	LfUiButton *self,
	gint        button
);

G_END_DECLS

#endif /* LF_UI_BUTTON_H */
