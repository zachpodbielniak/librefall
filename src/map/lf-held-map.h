/*
 * lf-held-map.h - the map held in the hands in first person
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HELD_MAP_H
#define LF_HELD_MAP_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LF_HELD_MAP_RAISE_SECONDS:
 *
 * How long the sheet takes to come up into view (and to go down).
 */
#define LF_HELD_MAP_RAISE_SECONDS (0.3)

/**
 * LF_HELD_MAP_ZOOM_MAX:
 *
 * The closest the held map zooms into its sheet.
 */
#define LF_HELD_MAP_ZOOM_MAX (8.0)

/**
 * LF_HELD_MAP_TILT:
 *
 * The far edge's width as a share of the near edge's: the sheet is held
 * tilted away from the eye.
 */
#define LF_HELD_MAP_TILT (0.86)

#define LF_TYPE_HELD_MAP (lf_held_map_get_type())

G_DECLARE_FINAL_TYPE(LfHeldMap, lf_held_map, LF, HELD_MAP, GObject)

/**
 * LfHeldMap:
 *
 * The hand-drawn map held up in first person (Daggerfall Online's held
 * map, re-derived): a parchment sheet raised from below the view over
 * %LF_HELD_MAP_RAISE_SECONDS, held tilted away (a trapezoid, the far
 * edge %LF_HELD_MAP_TILT of the near one) and swaying a little with the
 * breath; the map sheet (the current tab, painted by
 * lf_map_ink_paint_sheet()) is zoomed and panned under the hands, kept
 * on the paper.  This is the geometry and its inverse (picking a point
 * on the sheet from the screen); drawing is the UI's.  Headless.
 */

/**
 * lf_held_map_new:
 *
 * Returns: (transfer full): a lowered map at zoom 1, centred
 */
LfHeldMap *
lf_held_map_new(void);

/**
 * lf_held_map_set_held:
 * @self: an #LfHeldMap
 * @held: raise (%TRUE) or lower the sheet
 */
void
lf_held_map_set_held(
	LfHeldMap *self,
	gboolean   held
);

/**
 * lf_held_map_get_held:
 * @self: an #LfHeldMap
 *
 * Returns: %TRUE while raised or being raised
 */
gboolean
lf_held_map_get_held(LfHeldMap *self);

/**
 * lf_held_map_toggle:
 * @self: an #LfHeldMap
 *
 * Returns: the new held state
 */
gboolean
lf_held_map_toggle(LfHeldMap *self);

/**
 * lf_held_map_update:
 * @self: an #LfHeldMap
 * @delta: seconds since the last update (non-finite or negative: 0)
 *
 * Moves the raise towards the held state and advances the sway.
 */
void
lf_held_map_update(
	LfHeldMap *self,
	gdouble    delta
);

/**
 * lf_held_map_get_raise:
 * @self: an #LfHeldMap
 *
 * Returns: 0 (lowered, out of view) .. 1 (fully raised)
 */
gdouble
lf_held_map_get_raise(LfHeldMap *self);

/**
 * lf_held_map_is_visible:
 * @self: an #LfHeldMap
 *
 * Returns: %TRUE while any of the sheet is in view
 */
gboolean
lf_held_map_is_visible(LfHeldMap *self);

/**
 * lf_held_map_get_zoom:
 * @self: an #LfHeldMap
 *
 * Returns: the zoom into the sheet, 1 .. %LF_HELD_MAP_ZOOM_MAX
 */
gdouble
lf_held_map_get_zoom(LfHeldMap *self);

/**
 * lf_held_map_zoom:
 * @self: an #LfHeldMap
 * @factor: the multiplier (> 0); the centre is kept on the paper
 */
void
lf_held_map_zoom(
	LfHeldMap *self,
	gdouble    factor
);

/**
 * lf_held_map_pan:
 * @self: an #LfHeldMap
 * @du: the share of the visible sheet to move right
 * @dv: the share to move down
 */
void
lf_held_map_pan(
	LfHeldMap *self,
	gdouble    du,
	gdouble    dv
);

/**
 * lf_held_map_centre_on:
 * @self: an #LfHeldMap
 * @u: a sheet point, 0 .. 1 across
 * @v: 0 .. 1 down
 *
 * Moves the window's centre there (kept on the paper).
 */
void
lf_held_map_centre_on(
	LfHeldMap *self,
	gdouble    u,
	gdouble    v
);

/**
 * lf_held_map_get_window:
 * @self: an #LfHeldMap
 * @out_u0: (out) (optional): the visible window's left, 0 .. 1 of the sheet
 * @out_v0: (out) (optional): its top
 * @out_u1: (out) (optional): its right
 * @out_v1: (out) (optional): its bottom
 *
 * The part of the sheet shown on the paper (the whole sheet at zoom 1).
 */
void
lf_held_map_get_window(
	LfHeldMap *self,
	gdouble   *out_u0,
	gdouble   *out_v0,
	gdouble   *out_u1,
	gdouble   *out_v1
);

/**
 * lf_held_map_reset:
 * @self: an #LfHeldMap
 *
 * Zoom 1, centred.
 */
void
lf_held_map_reset(LfHeldMap *self);

/**
 * lf_held_map_get_quad:
 * @self: an #LfHeldMap
 * @screen_width: the view's width in pixels
 * @screen_height: its height
 * @out_corners: (out caller-allocates) (array fixed-size=8): the paper's
 *   corners on the screen: far left, far right, near right, near left
 *   (x, y each)
 *
 * The paper is 60% of the shorter side tall, 4:3, its near edge at the
 * bottom of the view when raised and a sheet height below it when
 * lowered, swaying by under 1% of the height.
 */
void
lf_held_map_get_quad(
	LfHeldMap *self,
	gdouble    screen_width,
	gdouble    screen_height,
	gdouble   *out_corners
);

/**
 * lf_held_map_screen_to_sheet:
 * @self: an #LfHeldMap
 * @screen_width: the view's width
 * @screen_height: its height
 * @x: a screen point
 * @y: its Y
 * @out_u: (out) (optional): the sheet point under it, 0 .. 1 across
 * @out_v: (out) (optional): 0 .. 1 down
 *
 * The inverse of the drawing: rows of the paper are straight, each row
 * spans the trapezoid at its height, and the paper shows the zoom
 * window of the sheet.
 *
 * Returns: %FALSE when the point is off the paper
 */
gboolean
lf_held_map_screen_to_sheet(
	LfHeldMap *self,
	gdouble    screen_width,
	gdouble    screen_height,
	gdouble    x,
	gdouble    y,
	gdouble   *out_u,
	gdouble   *out_v
);

/**
 * lf_held_map_sheet_to_screen:
 * @self: an #LfHeldMap
 * @screen_width: the view's width
 * @screen_height: its height
 * @u: a sheet point, 0 .. 1 across
 * @v: 0 .. 1 down
 * @out_x: (out) (optional): its screen X
 * @out_y: (out) (optional): its screen Y
 *
 * Returns: %FALSE when the point is outside the zoom window (not drawn)
 */
gboolean
lf_held_map_sheet_to_screen(
	LfHeldMap *self,
	gdouble    screen_width,
	gdouble    screen_height,
	gdouble    u,
	gdouble    v,
	gdouble   *out_x,
	gdouble   *out_y
);

/**
 * lf_held_map_set_sway:
 * @self: an #LfHeldMap
 * @scale: 0 .. 1 of the paper's slow sway (1 by default)
 *
 * M14 (U14.8): a11y.reduced-motion holds the paper still (0).
 */
void
lf_held_map_set_sway(
	LfHeldMap *self,
	gdouble    scale
);

G_END_DECLS

#endif /* LF_HELD_MAP_H */
