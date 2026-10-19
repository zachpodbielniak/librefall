/*
 * lf-travel-view.h - the travel view: a lifted camera, click-to-route, far places
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.2.  Daggerfall Online's Overworld travel view (MIT
 * License, Copyright (c) 2026 Lattymoy; travelView.js,
 * travelViewMarks.js), re-derived for librefall's streamed world: the
 * camera is lifted high over the player, a click on the ground sets
 * out on a real-time journey to that spot, and the places past the
 * streamed grid are marked where they lie (markers rather than
 * libregnum LOD meshes).  The game window draws it
 * (src/game/lf-game-travel.c); the geometry here is GPU-free and
 * tested.  See docs/travel/travel-view.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TRAVEL_VIEW_H
#define LF_TRAVEL_VIEW_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LF_TRAVEL_VIEW_HEIGHT:
 * Metres the travel view's camera rises over the player.
 */
#define LF_TRAVEL_VIEW_HEIGHT (220.0f)

/**
 * LF_TRAVEL_VIEW_BACK:
 * Metres the camera stands behind the player, along the heading.
 */
#define LF_TRAVEL_VIEW_BACK (160.0f)

/**
 * LF_TRAVEL_VIEW_AHEAD:
 * Metres ahead of the player the camera looks at, so the horizon and
 * the far places stand in the upper part of the view.
 */
#define LF_TRAVEL_VIEW_AHEAD (300.0f)

/**
 * LF_TRAVEL_VIEW_PICK_DISTANCE:
 * The farthest a click on the ground reaches, metres.
 */
#define LF_TRAVEL_VIEW_PICK_DISTANCE (6000.0f)

/**
 * LF_TRAVEL_VIEW_FAR_RADIUS:
 * Map pixels around the player within which far places are marked.
 */
#define LF_TRAVEL_VIEW_FAR_RADIUS (48)

/**
 * LfTravelViewPlace:
 * @name: (not nullable): the place
 * @type: its location type
 * @map_x: its map pixel X
 * @map_y: its map pixel Y
 * @position: (array fixed-size=3): its engine position, on the far ground
 *   as the horizon ring builds it from WOODS.WLD (gaps G8; the player's
 *   height before)
 * @distance: metres from the player
 * A far place the view marks.  Reference-counted.
 */
typedef struct {
	gchar          *name;
	LfLocationType  type;
	gint            map_x;
	gint            map_y;
	gfloat          position[3];
	gdouble         distance;
} LfTravelViewPlace;

GType lf_travel_view_place_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TRAVEL_VIEW_PLACE (lf_travel_view_place_get_type())

/**
 * lf_travel_view_place_copy:
 * @place: a place
 * Returns: (transfer full): a copy
 */
LfTravelViewPlace *
lf_travel_view_place_copy(const LfTravelViewPlace *place);

/**
 * lf_travel_view_place_free:
 * @place: (nullable): a place
 */
void
lf_travel_view_place_free(LfTravelViewPlace *place);

/**
 * lf_travel_view_camera:
 * @feet: (array fixed-size=3): the player's feet (engine)
 * @yaw: the player's heading, degrees (0 = +Z, 90 = +X)
 * @out_eye: (out caller-allocates) (array fixed-size=3): the camera
 * @out_target: (out caller-allocates) (array fixed-size=3): what it
 *   looks at, %LF_TRAVEL_VIEW_AHEAD ahead of the feet
 * The lifted camera: %LF_TRAVEL_VIEW_HEIGHT over the feet and
 * %LF_TRAVEL_VIEW_BACK behind them, looking down ahead of the player.
 */
void
lf_travel_view_camera(
	const gfloat *feet,
	gfloat        yaw,
	gfloat       *out_eye,
	gfloat       *out_target
);

/**
 * lf_travel_view_pick_ray:
 * @eye: (array fixed-size=3): the camera
 * @target: (array fixed-size=3): the point it looks at
 * @fovy: vertical field of view, degrees
 * @width: the screen's width, pixels
 * @height: the screen's height
 * @mouse_x: the pointer's X, pixels from the left
 * @mouse_y: the pointer's Y, pixels from the top
 * @out_dir: (out caller-allocates) (array fixed-size=3): the unit ray
 *   through the pointer (raylib's perspective, up +Y)
 * Returns: %FALSE for a degenerate view or size
 */
gboolean
lf_travel_view_pick_ray(
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy,
	gfloat        width,
	gfloat        height,
	gfloat        mouse_x,
	gfloat        mouse_y,
	gfloat       *out_dir
);

/**
 * LfTravelViewGroundFunc:
 * @x: engine X
 * @z: engine Z
 * @out_height: (out): the ground's engine Y there
 * @user_data: the closure
 * Returns: %TRUE when the ground is known there
 */
typedef gboolean (*LfTravelViewGroundFunc)(gfloat    x,
                                           gfloat    z,
                                           gfloat   *out_height,
                                           gpointer  user_data);

/**
 * lf_travel_view_pick_ground:
 * @eye: (array fixed-size=3): the ray's start
 * @dir: (array fixed-size=3): its unit direction
 * @ground: (scope call): the ground
 * @user_data: the closure
 * @out_point: (out caller-allocates) (array fixed-size=3): where the ray
 *   meets the ground
 * Marches the ray (2 m steps, then halves the last step eight times) up
 * to %LF_TRAVEL_VIEW_PICK_DISTANCE.
 * Returns: %TRUE when it met known ground
 */
gboolean
lf_travel_view_pick_ground(
	const gfloat           *eye,
	const gfloat           *dir,
	LfTravelViewGroundFunc  ground,
	gpointer                user_data,
	gfloat                 *out_point
);

/**
 * lf_travel_view_far_places:
 * @session: the session (outside)
 * @radius: map pixels around the player to look within
 * The places the travel map would show (lf_travel_is_discovered()),
 * cities, hamlets, villages and dungeons, that lie past the streamed
 * grid and within @radius, nearest first.
 * Returns: (transfer full) (element-type LfTravelViewPlace): the places
 *   (empty indoors)
 */
GPtrArray *
lf_travel_view_far_places(
	LfSession *session,
	gint       radius
);

/**
 * lf_travel_view_click:
 * @session: the session
 * @point: (array fixed-size=3): the ground clicked (engine)
 * @error: return location for a #GError
 * Sets out on a real-time journey to the spot (riding when the player
 * has a horse, else walking).
 * Returns: %TRUE when it set out
 */
gboolean
lf_travel_view_click(
	LfSession     *session,
	const gfloat  *point,
	GError       **error
);

/**
 * LF_TRAVEL_VIEW_IMPOSTOR_KINDS:
 * The number of impostor pictures (gaps G8): 0 a walled city, 1 a
 * village or hamlet, 2 a dungeon's keep.
 */
#define LF_TRAVEL_VIEW_IMPOSTOR_KINDS (3)

/**
 * lf_travel_view_impostor_size:
 * @type: a far place's location type
 * @out_width: (out) (optional): the impostor's width, metres
 * @out_height: (out) (optional): its height, metres
 *
 * Gaps G8: the stand-in a far place past the streamed grid is drawn as in
 * the travel view (an upright picture on the far ground): a city 220 m
 * wide, a hamlet 130 m, a village 80 m, a dungeon 60 m.
 *
 * Returns: the picture's kind, below %LF_TRAVEL_VIEW_IMPOSTOR_KINDS
 */
guint
lf_travel_view_impostor_size(
	LfLocationType  type,
	gfloat         *out_width,
	gfloat         *out_height
);

/**
 * lf_travel_view_impostor_image:
 * @kind: a picture kind below %LF_TRAVEL_VIEW_IMPOSTOR_KINDS
 *
 * Gaps G8: the impostor's picture, our own and drawn here (no art is
 * read): a walled city's walls, towers and roofs, a village's houses, a
 * keep's broken tower, as a 64 x 32 RGBA image transparent around the
 * silhouette.  Headless.
 *
 * Returns: (transfer full) (nullable): the image, %NULL for another kind
 */
GrlImage *
lf_travel_view_impostor_image(guint kind);

G_END_DECLS

#endif /* LF_TRAVEL_VIEW_H */
