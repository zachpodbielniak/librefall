/*
 * lf-ui-theme.c - colour sets for the modern and Plus skins
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two palettes, both authored here.  "ellesmere" is a dark panel set
 * with a teal accent, named for the look it is inspired by (see
 * README.org).  "gilt" is the Plus skin's original slate-and-gold
 * panels.  Nothing from the EllesmereUI addon is included: no code,
 * tables, fonts or art.
 */

#include "librefall.h"
#include "ui/lf-ui-theme-private.h"

/* the process-wide theme the skins read */
static LfUiTheme active_theme = LF_UI_THEME_ELLESMERE;

/*
 * Ellesmere-inspired: near-black panels, a teal rim (the accent people
 * know that UI by), health red, fatigue gold, magicka blue.  The plate
 * stays a neutral grey so a fill's own colour still tints it.
 */
static const LfUiThemePalette ellesmere_palette = {
	/* text, muted */
	{ 0.90f, 0.95f, 0.93f, 1.0f },
	{ 0.62f, 0.72f, 0.68f, 1.0f },
	/* accent, accent dim: teal */
	{ 0.047f, 0.824f, 0.624f, 1.0f },
	{ 0.031f, 0.420f, 0.340f, 1.0f },
	/* body */
	{ 0.07f, 0.09f, 0.11f, 0.96f },
	{ 0.03f, 0.04f, 0.05f, 0.97f },
	/* rim */
	{ 0.047f, 0.824f, 0.624f, 1.0f },
	{ 0.031f, 0.420f, 0.340f, 1.0f },
	/* keyline, highlight, stud */
	{ 0.01f, 0.02f, 0.02f, 1.0f },
	{ 0.55f, 0.95f, 0.85f, 0.14f },
	{ 0.45f, 0.95f, 0.78f, 1.0f },
	/* plate: neutral, tinted by the fill */
	{ 0.95f, 0.95f, 0.95f, 1.0f },
	{ 0.62f, 0.62f, 0.64f, 1.0f },
	{ 1.0f, 1.0f, 1.0f, 1.0f },
	{ 0.30f, 0.30f, 0.32f, 1.0f },
	/* glow */
	{ 0.047f, 0.824f, 0.624f },
	/* health, fatigue, magicka */
	{ 0.86f, 0.22f, 0.22f },
	{ 0.95f, 0.78f, 0.28f },
	{ 0.25f, 0.55f, 0.95f },
	/* hostile, friendly, neutral */
	{ 0.92f, 0.32f, 0.28f },
	{ 0.35f, 0.82f, 0.55f },
	{ 0.047f, 0.824f, 0.624f }
};

/* the Plus skin's original colours, kept so ui.theme=gilt is that look */
static const LfUiThemePalette gilt_palette = {
	{ 0.93f, 0.90f, 0.78f, 1.0f },
	{ 0.75f, 0.72f, 0.65f, 1.0f },
	{ 0.93f, 0.78f, 0.45f, 1.0f },
	{ 0.62f, 0.46f, 0.22f, 1.0f },
	{ 0.13f, 0.15f, 0.20f, 0.97f },
	{ 0.06f, 0.07f, 0.10f, 0.97f },
	{ 0.93f, 0.78f, 0.45f, 1.0f },
	{ 0.62f, 0.46f, 0.22f, 1.0f },
	{ 0.02f, 0.02f, 0.03f, 1.0f },
	{ 1.0f, 1.0f, 1.0f, 0.12f },
	{ 0.98f, 0.88f, 0.60f, 1.0f },
	{ 0.95f, 0.95f, 0.95f, 1.0f },
	{ 0.62f, 0.62f, 0.64f, 1.0f },
	{ 1.0f, 1.0f, 1.0f, 1.0f },
	{ 0.30f, 0.30f, 0.32f, 1.0f },
	{ 1.0f, 0.84f, 0.48f },
	{ 0.82f, 0.10f, 0.08f },
	{ 0.98f, 0.82f, 0.30f },
	{ 0.20f, 0.45f, 0.85f },
	{ 1.0f, 0.55f, 0.45f },
	{ 0.55f, 0.95f, 0.55f },
	{ 0.95f, 0.85f, 0.40f }
};

const LfUiThemePalette *
lf_ui_theme_get_palette(LfUiTheme theme)
{
	if (theme == LF_UI_THEME_GILT)
		return &gilt_palette;
	return &ellesmere_palette;
}

LfUiTheme
lf_ui_theme_get_active(void)
{
	return active_theme;
}

void
lf_ui_theme_set_active(LfUiTheme theme)
{
	if (theme != LF_UI_THEME_ELLESMERE && theme != LF_UI_THEME_GILT)
		theme = LF_UI_THEME_ELLESMERE;
	active_theme = theme;
}
