/*
 * lf-ui-map-view.h - the UI widgets that show the map sheets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_MAP_VIEW_H
#define LF_UI_MAP_VIEW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-frame.h"
#include "map/lf-map-model.h"
#include "map/lf-map-canvas.h"
#include "map/lf-held-map.h"
#include "automap/lf-automap-camera.h"

G_BEGIN_DECLS

/**
 * LF_UI_MAP_VIEW_TYPE_NAME:
 *
 * The widget type name of #LfUiMapView for lf_ui_manager_create_frame().
 */
#define LF_UI_MAP_VIEW_TYPE_NAME "MapView"

/**
 * LF_UI_HELD_MAP_VIEW_TYPE_NAME:
 *
 * The widget type name of #LfUiHeldMapView.
 */
#define LF_UI_HELD_MAP_VIEW_TYPE_NAME "HeldMapView"

/**
 * LF_UI_MAP_VIEW_DENSITY:
 *
 * Sheet pixels per virtual unit at most: the sheet is painted on the CPU
 * at up to this density and drawn scaled.
 */
#define LF_UI_MAP_VIEW_DENSITY (2.0f)

/**
 * LF_UI_HELD_MAP_SHEET_WIDTH:
 *
 * The held map's sheet width in pixels (4:3).
 */
#define LF_UI_HELD_MAP_SHEET_WIDTH (512u)

#define LF_TYPE_UI_MAP_VIEW (lf_ui_map_view_get_type())

G_DECLARE_FINAL_TYPE(LfUiMapView, lf_ui_map_view, LF, UI_MAP_VIEW, LfUiFrame)

/**
 * LfUiMapView:
 *
 * The frame that shows a #LfMapModel's current tab: the inked sheet
 * (lf_map_ink_paint_sheet()) painted on an #LfMapCanvas whenever the
 * model or the size changed, uploaded as a texture and drawn over the
 * frame's rectangle, with the selected place's name beside it.  The
 * classic dungeon style draws the classic automap's 3D render instead.
 * Headless managers never draw; lf_ui_map_view_paint() paints the
 * canvas without a GPU.
 */

/**
 * lf_ui_map_view_set_model:
 * @self: an #LfUiMapView
 * @model: (nullable): the map to show
 */
void
lf_ui_map_view_set_model(
	LfUiMapView *self,
	LfMapModel  *model
);

/**
 * lf_ui_map_view_get_model:
 * @self: an #LfUiMapView
 *
 * Returns: (transfer none) (nullable): the map shown
 */
LfMapModel *
lf_ui_map_view_get_model(LfUiMapView *self);

/**
 * lf_ui_map_view_set_session:
 * @self: an #LfUiMapView
 * @session: (nullable): the session (for the classic 3D render's player)
 */
void
lf_ui_map_view_set_session(
	LfUiMapView *self,
	LfSession   *session
);

/**
 * lf_ui_map_view_paint:
 * @self: an #LfUiMapView
 *
 * Paints the sheet when the model or the frame's size changed since the
 * last paint (the sheet is the frame's size times
 * %LF_UI_MAP_VIEW_DENSITY, at least 32 x 32).
 *
 * Returns: (transfer none) (nullable): the canvas, %NULL without a model
 */
LfMapCanvas *
lf_ui_map_view_paint(LfUiMapView *self);

/**
 * lf_ui_map_view_get_transform:
 * @self: an #LfUiMapView
 * @out_transform: (out caller-allocates): the current tab's plane to the
 *   sheet's pixels
 *
 * Returns: %FALSE without a model
 */
gboolean
lf_ui_map_view_get_transform(
	LfUiMapView    *self,
	LfMapTransform *out_transform
);

/**
 * lf_ui_map_view_frame_to_sheet:
 * @self: an #LfUiMapView
 * @x: a virtual canvas point (a click's "x")
 * @y: its Y
 * @out_x: (out) (optional): the sheet pixel under it
 * @out_y: (out) (optional): its Y
 *
 * Returns: %FALSE when the point is outside the frame
 */
gboolean
lf_ui_map_view_frame_to_sheet(
	LfUiMapView *self,
	gdouble      x,
	gdouble      y,
	gdouble     *out_x,
	gdouble     *out_y
);

/**
 * lf_ui_map_view_get_automap_camera:
 * @self: an #LfUiMapView
 *
 * The camera of the classic dungeon style's 3D render (reset to the
 * player whenever the dungeon changes).
 *
 * Returns: (transfer none): the camera
 */
LfAutomapCamera *
lf_ui_map_view_get_automap_camera(LfUiMapView *self);

/**
 * lf_ui_map_view_set_identify:
 * @self: an #LfUiMapView
 * @shown: whether the identify crosshair is drawn now
 * @map_x: the map pixel it crosses (world and region tabs)
 * @map_y: its Y
 *
 * G7 (U10.1): the classic travel map's identify crosshair (Daggerfall
 * Unity's AnimateIdentify): two lines through @map_x, @map_y across the
 * sheet in the identify colour.  The map window flashes it.
 */
void
lf_ui_map_view_set_identify(
	LfUiMapView *self,
	gboolean     shown,
	gint         map_x,
	gint         map_y
);

/**
 * lf_ui_map_view_get_identify:
 * @self: an #LfUiMapView
 * @out_x: (out) (optional): the map pixel X
 * @out_y: (out) (optional): its Y
 *
 * Returns: whether the identify crosshair is drawn now
 */
gboolean
lf_ui_map_view_get_identify(
	LfUiMapView *self,
	gint        *out_x,
	gint        *out_y
);

#define LF_TYPE_UI_HELD_MAP_VIEW (lf_ui_held_map_view_get_type())

G_DECLARE_FINAL_TYPE(LfUiHeldMapView, lf_ui_held_map_view, LF, UI_HELD_MAP_VIEW, LfUiFrame)

/**
 * LfUiHeldMapView:
 *
 * The full-screen frame that draws the held map in first person: the
 * sheet of the model's tab painted on its own canvas, drawn on the
 * #LfHeldMap's tilted paper in rows (each row a straight strip, the
 * inverse lf_held_map_screen_to_sheet()), with a pair of gloved thumbs
 * (our own shapes) holding the near edge.  Nothing is drawn while the
 * map is lowered.
 */

/**
 * lf_ui_held_map_view_set_model:
 * @self: an #LfUiHeldMapView
 * @model: (nullable): the map
 * @held: (nullable): the held sheet's geometry
 */
void
lf_ui_held_map_view_set_model(
	LfUiHeldMapView *self,
	LfMapModel      *model,
	LfHeldMap       *held
);

/**
 * lf_ui_held_map_view_paint:
 * @self: an #LfUiHeldMapView
 *
 * Paints the held sheet when the model changed.
 *
 * Returns: (transfer none) (nullable): the canvas, %NULL without a model
 */
LfMapCanvas *
lf_ui_held_map_view_paint(LfUiHeldMapView *self);

G_END_DECLS

#endif /* LF_UI_MAP_VIEW_H */
