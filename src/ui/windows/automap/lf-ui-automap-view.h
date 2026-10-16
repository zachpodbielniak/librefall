/*
 * lf-ui-automap-view.h - the UI widget that shows an automap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3).  A #LfUiFrame subclass (widget type name
 * "AutomapView") whose draw is the automap: the 3D pass of an
 * #LfAutomap through an #LfAutomapCamera, or an #LfExteriorAutomap town
 * layout with its name plates.  It plays the part of DFU's
 * panelRenderAutomap.  See docs/automap/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_AUTOMAP_VIEW_H
#define LF_UI_AUTOMAP_VIEW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-frame.h"
#include "automap/lf-automap.h"
#include "automap/lf-automap-camera.h"
#include "automap/lf-automap-renderer.h"
#include "automap/lf-exterior-automap.h"

G_BEGIN_DECLS

/**
 * LF_UI_AUTOMAP_VIEW_TYPE_NAME:
 *
 * The widget type name lf_ui_manager_create_frame() knows the view by
 * (once registered in the manager's widget table).
 */
#define LF_UI_AUTOMAP_VIEW_TYPE_NAME "AutomapView"

/**
 * LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MIN:
 *
 * Smallest town map scale, virtual units per layout pixel.
 */
#define LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MIN (0.25f)

/**
 * LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MAX:
 *
 * Largest town map scale, virtual units per layout pixel.
 */
#define LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MAX (8.0f)

/**
 * LF_UI_AUTOMAP_VIEW_EXTERIOR_FIT_MAX:
 *
 * The highest scale lf_ui_automap_view_reset_exterior() picks to fit a
 * small town in the view.
 */
#define LF_UI_AUTOMAP_VIEW_EXTERIOR_FIT_MAX (4.0f)

#define LF_TYPE_UI_AUTOMAP_VIEW (lf_ui_automap_view_get_type())

G_DECLARE_FINAL_TYPE(LfUiAutomapView, lf_ui_automap_view, LF, UI_AUTOMAP_VIEW, LfUiFrame)

/**
 * LfUiAutomapView:
 *
 * Shows either the dungeon/interior automap (lf_ui_automap_view_show_dungeon())
 * or a town map (lf_ui_automap_view_show_exterior()); nothing until one
 * is set.  The player's position and heading come from the session
 * (lf_ui_automap_view_set_session()).  The town map's own view state
 * (pivot, scale, rotation) lives here; the dungeon view's lives in the
 * #LfAutomapCamera.  Drawing needs a graphics context; everything else
 * is headless.
 */

/**
 * lf_ui_automap_view_set_session:
 * @self: an #LfUiAutomapView
 * @session: (nullable): where the player is (weak)
 */
void
lf_ui_automap_view_set_session(
	LfUiAutomapView *self,
	LfSession       *session
);

/**
 * lf_ui_automap_view_show_dungeon:
 * @self: an #LfUiAutomapView
 * @automap: the automap
 * @camera: its view
 */
void
lf_ui_automap_view_show_dungeon(
	LfUiAutomapView *self,
	LfAutomap       *automap,
	LfAutomapCamera *camera
);

/**
 * lf_ui_automap_view_show_exterior:
 * @self: an #LfUiAutomapView
 * @automap: the town layout
 * @origin: (array fixed-size=3): engine position of the location's
 *   origin (where the player is placed from)
 *
 * Shows the town and resets its view on the player
 * (lf_ui_automap_view_reset_exterior()).
 */
void
lf_ui_automap_view_show_exterior(
	LfUiAutomapView   *self,
	LfExteriorAutomap *automap,
	const gfloat      *origin
);

/**
 * lf_ui_automap_view_clear:
 * @self: an #LfUiAutomapView
 *
 * Shows nothing.
 */
void
lf_ui_automap_view_clear(LfUiAutomapView *self);

/**
 * lf_ui_automap_view_get_exterior:
 * @self: an #LfUiAutomapView
 *
 * Returns: (transfer none) (nullable): the town shown
 */
LfExteriorAutomap *
lf_ui_automap_view_get_exterior(LfUiAutomapView *self);

/**
 * lf_ui_automap_view_get_player_layout:
 * @self: an #LfUiAutomapView
 * @out_x: (out) (optional): the player's layout X
 * @out_y: (out) (optional): the player's layout Y
 * @out_heading: (out) (optional): heading, degrees clockwise from north
 *
 * Returns: %FALSE without a town or a session
 */
gboolean
lf_ui_automap_view_get_player_layout(
	LfUiAutomapView *self,
	gfloat          *out_x,
	gfloat          *out_y,
	gfloat          *out_heading
);

/**
 * lf_ui_automap_view_reset_exterior:
 * @self: an #LfUiAutomapView
 *
 * Centres the town map on the town (the layout's centre; classic and
 * the M6 verifier: the town, not the player), rotation 0 (north up),
 * at the scale that fits the whole layout in the view's size, between
 * %LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MIN and
 * %LF_UI_AUTOMAP_VIEW_EXTERIOR_FIT_MAX (scale 1 while the view has no
 * size).  lf_ui_automap_view_focus_player() centres on the player.
 */
void
lf_ui_automap_view_reset_exterior(LfUiAutomapView *self);

/**
 * lf_ui_automap_view_focus_player:
 * @self: an #LfUiAutomapView
 *
 * Centres the town map on the player (DFU's "focus player position"),
 * keeping the zoom and the rotation.
 *
 * Returns: %FALSE without a town or a session
 */
gboolean
lf_ui_automap_view_focus_player(LfUiAutomapView *self);

/**
 * lf_ui_automap_view_pan_exterior:
 * @self: an #LfUiAutomapView
 * @up: virtual units towards the screen's top
 * @right: virtual units towards the screen's right
 */
void
lf_ui_automap_view_pan_exterior(
	LfUiAutomapView *self,
	gfloat           up,
	gfloat           right
);

/**
 * lf_ui_automap_view_rotate_exterior:
 * @self: an #LfUiAutomapView
 * @degrees: clockwise
 */
void
lf_ui_automap_view_rotate_exterior(
	LfUiAutomapView *self,
	gfloat           degrees
);

/**
 * lf_ui_automap_view_zoom_exterior:
 * @self: an #LfUiAutomapView
 * @factor: multiplies the scale (clamped to
 *   %LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MIN ..
 *   %LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MAX)
 */
void
lf_ui_automap_view_zoom_exterior(
	LfUiAutomapView *self,
	gfloat           factor
);

/**
 * lf_ui_automap_view_get_exterior_view:
 * @self: an #LfUiAutomapView
 * @pivot_x: (out) (optional): layout X at the centre
 * @pivot_y: (out) (optional): layout Y at the centre
 * @scale: (out) (optional): virtual units per layout pixel
 * @rotation: (out) (optional): degrees clockwise
 */
void
lf_ui_automap_view_get_exterior_view(
	LfUiAutomapView *self,
	gfloat          *pivot_x,
	gfloat          *pivot_y,
	gfloat          *scale,
	gfloat          *rotation
);

/**
 * lf_ui_automap_view_set_show_all:
 * @self: an #LfUiAutomapView
 * @show_all: colour ships and special buildings on the town map
 */
void
lf_ui_automap_view_set_show_all(
	LfUiAutomapView *self,
	gboolean         show_all
);

/**
 * lf_ui_automap_view_get_show_all:
 * @self: an #LfUiAutomapView
 *
 * Returns: whether every building is coloured
 */
gboolean
lf_ui_automap_view_get_show_all(LfUiAutomapView *self);

/**
 * lf_ui_automap_view_refresh_labels:
 * @self: an #LfUiAutomapView
 *
 * Asks the town's name provider again (a building was discovered, the
 * provider changed).
 */
void
lf_ui_automap_view_refresh_labels(LfUiAutomapView *self);

/**
 * lf_ui_automap_view_get_label_count:
 * @self: an #LfUiAutomapView
 *
 * Returns: name plates of the town shown
 */
guint
lf_ui_automap_view_get_label_count(LfUiAutomapView *self);

/**
 * lf_ui_automap_view_get_renderer:
 * @self: an #LfUiAutomapView
 *
 * Returns: (transfer none): the view's renderer
 */
LfAutomapRenderer *
lf_ui_automap_view_get_renderer(LfUiAutomapView *self);

G_END_DECLS

#endif /* LF_UI_AUTOMAP_VIEW_H */
