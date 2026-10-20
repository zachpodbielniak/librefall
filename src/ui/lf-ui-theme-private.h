/*
 * lf-ui-theme-private.h - colour sets for the modern and Plus skins
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `ui.theme` picks one of these palettes.  The modern skin uses it for
 * text that has no colour of its own; the Plus skin generates its
 * panels from it; the modern HUD pieces tint their chrome from it.
 * The colours are librefall's own.  See docs/ui/skins.org.
 *
 * Not installed and not scanned.  Tests include it after <librefall.h>.
 */

#ifndef LF_UI_THEME_PRIVATE_H
#define LF_UI_THEME_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/**
 * LfUiThemePalette:
 * @text: default text, RGBA 0..1
 * @text_muted: secondary text
 * @accent: the theme's accent (rims, selection, neutral names)
 * @accent_dim: a darker accent (lower rim, dim bars)
 * @body_top: panel body at the top
 * @body_bottom: panel body at the bottom
 * @rim_top: outer rim at the top
 * @rim_bottom: outer rim at the bottom
 * @keyline: the dark line inside the rim
 * @highlight: the inner edge highlight
 * @stud: the corner stud
 * @plate_top: untinted plate at the top (a fill's colour tints it)
 * @plate_bottom: untinted plate at the bottom
 * @plate_rim: the plate's bright inner rim
 * @plate_edge: the plate's outer edge
 * @glow: hover glow RGB (alpha is computed from the distance)
 * @health: health bars
 * @fatigue: fatigue bars
 * @magicka: magicka bars
 * @hostile: a hostile unit's name
 * @friendly: a friendly unit's name
 * @neutral: a neutral unit's name
 *
 * One theme's colours.  Every channel is 0..1.  The pointer from
 * lf_ui_theme_get_palette() is stable and not to be freed.
 */
typedef struct {
	gfloat text[4];
	gfloat text_muted[4];
	gfloat accent[4];
	gfloat accent_dim[4];
	gfloat body_top[4];
	gfloat body_bottom[4];
	gfloat rim_top[4];
	gfloat rim_bottom[4];
	gfloat keyline[4];
	gfloat highlight[4];
	gfloat stud[4];
	gfloat plate_top[4];
	gfloat plate_bottom[4];
	gfloat plate_rim[4];
	gfloat plate_edge[4];
	gfloat glow[3];
	gfloat health[3];
	gfloat fatigue[3];
	gfloat magicka[3];
	gfloat hostile[3];
	gfloat friendly[3];
	gfloat neutral[3];
} LfUiThemePalette;

/**
 * lf_ui_theme_get_palette:
 * @theme: a #LfUiTheme
 *
 * Returns: (transfer none): that theme's colours; an unknown value
 *   returns the ellesmere palette
 */
const LfUiThemePalette *
lf_ui_theme_get_palette(LfUiTheme theme);

/**
 * lf_ui_theme_get_active:
 *
 * The palette the skins and the HUD read.  One process-wide value,
 * set from `ui.theme` by the UI manager.
 *
 * Returns: the active theme
 */
LfUiTheme
lf_ui_theme_get_active(void);

/**
 * lf_ui_theme_set_active:
 * @theme: a #LfUiTheme; an unknown value becomes ellesmere
 *
 * The next Plus drawing pass rebuilds its panels from the new colours.
 */
void
lf_ui_theme_set_active(LfUiTheme theme);

G_END_DECLS

#endif /* LF_UI_THEME_PRIVATE_H */
