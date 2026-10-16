/*
 * lf-automap-camera.h - the automap's view: top or 3D, rotation, zoom, pan, slice
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3), after Daggerfall Unity's
 * DaggerfallAutomapWindow camera handling (MIT): a view from the top
 * (DFU: 150 m up, 15 degree field of view) or a 3D view (8 m up, 20 m
 * back, 45 degrees) around a pivot that starts at the player, rotation
 * about the vertical axis, zoom, pan, and the slice plane (geometry
 * above the player's eye plus a bias, DFU `SlicingBiasY` 0.2 m, is cut
 * away).  Also the colouring and slicing helpers the renderer uses.
 * GPU-free.  See docs/automap/automap.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_AUTOMAP_CAMERA_H
#define LF_AUTOMAP_CAMERA_H

#include <glib-object.h>

#include "lf-types.h"
#include "automap/lf-automap-geometry.h"

G_BEGIN_DECLS

/**
 * LF_AUTOMAP_TOP_HEIGHT:
 *
 * Camera height above the pivot in the top view at zoom 1 (DFU
 * `cameraHeightViewFromTop`), m.
 */
#define LF_AUTOMAP_TOP_HEIGHT (150.0f)

/**
 * LF_AUTOMAP_TOP_FOV:
 *
 * Vertical field of view of the top view (DFU
 * `fieldOfViewCameraMode2D`), degrees.
 */
#define LF_AUTOMAP_TOP_FOV (15.0f)

/**
 * LF_AUTOMAP_3D_HEIGHT:
 *
 * Camera height above the pivot in the 3D view at zoom 1 (DFU
 * `cameraHeightView3D`), m.
 */
#define LF_AUTOMAP_3D_HEIGHT (8.0f)

/**
 * LF_AUTOMAP_3D_BACK:
 *
 * Camera distance behind the pivot in the 3D view at zoom 1 (DFU
 * `cameraBackwardDistance`), m.
 */
#define LF_AUTOMAP_3D_BACK (20.0f)

/**
 * LF_AUTOMAP_3D_FOV:
 *
 * Vertical field of view of the 3D view (DFU
 * `defaultFieldOfViewCameraMode3D`), degrees.
 */
#define LF_AUTOMAP_3D_FOV (45.0f)

/**
 * LF_AUTOMAP_SLICE_BIAS:
 *
 * Default height of the slice plane above the player's eye (DFU
 * `defaultSlicingBiasY`), m.
 */
#define LF_AUTOMAP_SLICE_BIAS (0.2f)

/**
 * LF_AUTOMAP_ZOOM_MIN:
 *
 * Smallest zoom factor (closest view).
 */
#define LF_AUTOMAP_ZOOM_MIN (0.05f)

/**
 * LF_AUTOMAP_ZOOM_MAX:
 *
 * Largest zoom factor (farthest view).
 */
#define LF_AUTOMAP_ZOOM_MAX (20.0f)

/**
 * LfAutomapViewMode:
 * @LF_AUTOMAP_VIEW_TOP: from the top, north up at rotation 0 (DFU
 *   View2D)
 * @LF_AUTOMAP_VIEW_3D: from behind and above (DFU View3D)
 *
 * The automap's camera mode (the grid button switches).
 */
typedef enum {
	LF_AUTOMAP_VIEW_TOP,
	LF_AUTOMAP_VIEW_3D
} LfAutomapViewMode;

GType lf_automap_view_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AUTOMAP_VIEW_MODE (lf_automap_view_mode_get_type())

#define LF_TYPE_AUTOMAP_CAMERA (lf_automap_camera_get_type())

G_DECLARE_FINAL_TYPE(LfAutomapCamera, lf_automap_camera, LF, AUTOMAP_CAMERA, GObject)

/**
 * LfAutomapCamera:
 *
 * The automap's view state.  Rotation 0 shows north (engine -Z) up;
 * positive rotation turns the map clockwise on screen (at 90 degrees
 * west is up and north points right).  Zoom multiplies the camera's distance.  The
 * pivot is the point the view turns around and looks at.
 */

/**
 * lf_automap_camera_new:
 *
 * Returns: (transfer full): a top view at the origin, zoom 1, the
 *   default slice bias
 */
LfAutomapCamera *
lf_automap_camera_new(void);

/**
 * lf_automap_camera_reset:
 * @self: an #LfAutomapCamera
 * @pivot: (array fixed-size=3): the new pivot (the player's eye)
 *
 * DFU ResetView: pivot at @pivot, rotation 0, zoom 1, the 3D pitch and
 * the slice bias at their defaults; the mode is kept.
 */
void
lf_automap_camera_reset(
	LfAutomapCamera *self,
	const gfloat    *pivot
);

/**
 * lf_automap_camera_get_mode:
 * @self: an #LfAutomapCamera
 *
 * Returns: the view mode
 */
LfAutomapViewMode
lf_automap_camera_get_mode(LfAutomapCamera *self);

/**
 * lf_automap_camera_set_mode:
 * @self: an #LfAutomapCamera
 * @mode: the view mode
 */
void
lf_automap_camera_set_mode(
	LfAutomapCamera   *self,
	LfAutomapViewMode  mode
);

/**
 * lf_automap_camera_toggle_mode:
 * @self: an #LfAutomapCamera
 *
 * Returns: the new mode
 */
LfAutomapViewMode
lf_automap_camera_toggle_mode(LfAutomapCamera *self);

/**
 * lf_automap_camera_get_pivot:
 * @self: an #LfAutomapCamera
 * @out: (out caller-allocates) (array fixed-size=3): the pivot
 */
void
lf_automap_camera_get_pivot(
	LfAutomapCamera *self,
	gfloat          *out
);

/**
 * lf_automap_camera_get_rotation:
 * @self: an #LfAutomapCamera
 *
 * Returns: the rotation in degrees, 0 .. 360
 */
gfloat
lf_automap_camera_get_rotation(LfAutomapCamera *self);

/**
 * lf_automap_camera_rotate:
 * @self: an #LfAutomapCamera
 * @degrees: added to the rotation (wrapped to 0 .. 360)
 */
void
lf_automap_camera_rotate(
	LfAutomapCamera *self,
	gfloat           degrees
);

/**
 * lf_automap_camera_get_pitch:
 * @self: an #LfAutomapCamera
 *
 * Returns: the 3D view's elevation in degrees (5 .. 85)
 */
gfloat
lf_automap_camera_get_pitch(LfAutomapCamera *self);

/**
 * lf_automap_camera_tilt:
 * @self: an #LfAutomapCamera
 * @degrees: added to the 3D elevation (clamped)
 */
void
lf_automap_camera_tilt(
	LfAutomapCamera *self,
	gfloat           degrees
);

/**
 * lf_automap_camera_get_zoom:
 * @self: an #LfAutomapCamera
 *
 * Returns: the zoom factor
 */
gfloat
lf_automap_camera_get_zoom(LfAutomapCamera *self);

/**
 * lf_automap_camera_zoom:
 * @self: an #LfAutomapCamera
 * @factor: multiplies the zoom (> 1 shows more); clamped to
 *   %LF_AUTOMAP_ZOOM_MIN .. %LF_AUTOMAP_ZOOM_MAX
 */
void
lf_automap_camera_zoom(
	LfAutomapCamera *self,
	gfloat           factor
);

/**
 * lf_automap_camera_pan:
 * @self: an #LfAutomapCamera
 * @up: metres along the screen's up direction (on the ground)
 * @right: metres along the screen's right direction
 *
 * Moves the pivot on the horizontal plane.
 */
void
lf_automap_camera_pan(
	LfAutomapCamera *self,
	gfloat           up,
	gfloat           right
);

/**
 * lf_automap_camera_get_slice_bias:
 * @self: an #LfAutomapCamera
 *
 * Returns: the slice plane's height above the player's eye, m
 */
gfloat
lf_automap_camera_get_slice_bias(LfAutomapCamera *self);

/**
 * lf_automap_camera_move_slice:
 * @self: an #LfAutomapCamera
 * @metres: added to the slice bias (DFU upstairs / downstairs)
 */
void
lf_automap_camera_move_slice(
	LfAutomapCamera *self,
	gfloat           metres
);

/**
 * lf_automap_camera_get_slice_y:
 * @self: an #LfAutomapCamera
 * @eye_y: the player's eye height, engine space
 *
 * Returns: the height of the slice plane
 */
gfloat
lf_automap_camera_get_slice_y(
	LfAutomapCamera *self,
	gfloat           eye_y
);

/**
 * lf_automap_camera_get_axes:
 * @self: an #LfAutomapCamera
 * @out_up: (out caller-allocates) (array fixed-size=3): the horizontal
 *   direction shown up on screen (north at rotation 0)
 * @out_right: (out caller-allocates) (array fixed-size=3): the
 *   horizontal direction shown right (east at rotation 0)
 */
void
lf_automap_camera_get_axes(
	LfAutomapCamera *self,
	gfloat          *out_up,
	gfloat          *out_right
);

/**
 * lf_automap_camera_compute:
 * @self: an #LfAutomapCamera
 * @out_position: (out caller-allocates) (array fixed-size=3): camera
 * @out_target: (out caller-allocates) (array fixed-size=3): look-at
 *   point (the pivot)
 * @out_up: (out caller-allocates) (array fixed-size=3): camera up
 * @out_fovy: (out) (optional): vertical field of view, degrees
 */
void
lf_automap_camera_compute(
	LfAutomapCamera *self,
	gfloat          *out_position,
	gfloat          *out_target,
	gfloat          *out_up,
	gfloat          *out_fovy
);

/**
 * lf_automap_surface_color:
 * @surface: what the triangle shows
 * @height: the height of the point coloured, engine space
 * @slice_y: the slice plane's height
 * @visited: seen since the space was entered (else grey, DFU
 *   RENDER_IN_GRAYSCALE)
 * @out_rgba: (out caller-allocates) (array fixed-size=4): the colour,
 *   0 .. 1
 *
 * The automap palette (floors, walls, doors, water, ladders) darkened
 * with the distance below the slice plane as DFU's automap shader does
 * (1 - min(0.6, distance / 20)).
 */
void
lf_automap_surface_color(
	LfAutomapSurface  surface,
	gfloat            height,
	gfloat            slice_y,
	gboolean          visited,
	gfloat           *out_rgba
);

/**
 * lf_automap_clip_below:
 * @triangle: (array fixed-size=9): three corners
 * @plane_y: the slice plane's height
 * @out_triangles: (out caller-allocates) (array fixed-size=18): up to two
 *   triangles: the part of @triangle at or below @plane_y
 *
 * Returns: the number of triangles written (0, 1 or 2)
 */
guint
lf_automap_clip_below(
	const gfloat *triangle,
	gfloat        plane_y,
	gfloat       *out_triangles
);

/**
 * lf_automap_wall_footprint:
 * @triangle: (array fixed-size=9): a wall triangle, already cut at the
 *   slice plane (lf_automap_clip_below())
 * @width: the band's width, metres (> 0)
 * @out_quad: (out caller-allocates) (array fixed-size=12): four corners
 *   of a horizontal band, in order around it
 *
 * The outline Daggerfall Unity's automap shows where a wall stands
 * (its textured wall tops and wireframe edges): the band follows the
 * triangle's longest horizontal extent, centred on it, at the height
 * of the triangle's highest corner (the wall's top below the slice
 * plane, so it is drawn over the floors it borders).  Seen from the
 * top a vertical wall has no area; the band gives it @width.
 *
 * Returns: %FALSE when the triangle has no horizontal extent (1 cm or
 *   less) or @width is not positive
 */
gboolean
lf_automap_wall_footprint(
	const gfloat *triangle,
	gfloat        width,
	gfloat       *out_quad
);

G_END_DECLS

#endif /* LF_AUTOMAP_CAMERA_H */
