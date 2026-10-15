/*
 * lf-ui-texture.h - an image region of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.7 (UI core + classic HUD).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_TEXTURE_H
#define LF_UI_TEXTURE_H

#include <glib-object.h>
#include "lf-types.h"
#include "ui/lf-ui-frame.h"

G_BEGIN_DECLS

#define LF_TYPE_UI_TEXTURE (lf_ui_texture_get_type())

G_DECLARE_FINAL_TYPE(LfUiTexture, lf_ui_texture, LF, UI_TEXTURE, LfUiFrame)

/**
 * LfUiTexture:
 *
 * A frame that draws one image (widget type name "Texture").  Sources
 * are strings the skin resolves:
 *
 * - `classic:INVE00I0.IMG` or `classic:INVE00I0.IMG#x,y,w,h` (a
 *   sub-rectangle in source pixels): an ARENA2 IMG through the VFS;
 * - `cif:WEAPON04.CIF/record/frame`: a CIF/RCI frame;
 * - `texture:archive/record/frame`: a TEXTURE.nnn frame;
 * - `mod:<mod-id>/path.png`: an image shipped by a mod.
 *
 * Created with lf_ui_manager_create_frame(manager, "Texture", ...).
 */

/**
 * lf_ui_texture_set_source:
 * @self: an #LfUiTexture
 * @source: (nullable): the source specification, %NULL for none
 */
void
lf_ui_texture_set_source(
	LfUiTexture *self,
	const gchar *source
);

/**
 * lf_ui_texture_get_source:
 * @self: an #LfUiTexture
 *
 * Returns: (transfer none) (nullable): the source specification
 */
const gchar *
lf_ui_texture_get_source(LfUiTexture *self);

/**
 * lf_ui_texture_set_tint:
 * @self: an #LfUiTexture
 * @red: 0..1
 * @green: 0..1
 * @blue: 0..1
 * @alpha: 0..1
 */
void
lf_ui_texture_set_tint(
	LfUiTexture *self,
	gfloat       red,
	gfloat       green,
	gfloat       blue,
	gfloat       alpha
);

/**
 * lf_ui_texture_get_tint:
 * @self: an #LfUiTexture
 * @rgba: (out caller-allocates) (array fixed-size=4): the tint
 */
void
lf_ui_texture_get_tint(
	LfUiTexture *self,
	gfloat      *rgba
);

G_END_DECLS

#endif /* LF_UI_TEXTURE_H */
