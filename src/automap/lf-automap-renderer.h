/*
 * lf-automap-renderer.h - draws the automaps (presentation, needs a GPU)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3).  The dungeon and interior automap is a
 * separate 3D pass (Daggerfall Unity renders its automap layer with its
 * own camera into a render texture) of the revealed geometry, sliced
 * and coloured by lf_automap_surface_color(), with the player arrow and
 * beacon, the entrance beacon and the note markers.  The exterior
 * automap is the town layout image, scaled and rotated, with the player
 * arrow.  See docs/automap/automap.org and docs/automap/exterior.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_AUTOMAP_RENDERER_H
#define LF_AUTOMAP_RENDERER_H

#include <glib-object.h>

#include "lf-types.h"
#include "automap/lf-automap.h"
#include "automap/lf-automap-camera.h"
#include "automap/lf-exterior-automap.h"

G_BEGIN_DECLS

#define LF_TYPE_AUTOMAP_RENDERER (lf_automap_renderer_get_type())

G_DECLARE_FINAL_TYPE(LfAutomapRenderer, lf_automap_renderer, LF, AUTOMAP_RENDERER, GObject)

/**
 * LfAutomapRenderer:
 *
 * Holds the GPU resources of the automap views: a render texture for
 * the 3D pass, the uploaded town layout.  Creating one needs no
 * graphics context; rendering and drawing do (call them between the
 * window's begin and end of drawing).  lf_automap_renderer_release_gpu()
 * frees the GPU side (before the window closes).
 */

/**
 * lf_automap_renderer_new:
 *
 * Returns: (transfer full): a renderer without GPU resources
 */
LfAutomapRenderer *
lf_automap_renderer_new(void);

/**
 * lf_automap_renderer_render:
 * @self: an #LfAutomapRenderer
 * @automap: the automap whose current space is drawn
 * @camera: the view
 * @player_feet: (array fixed-size=3): the player's feet, engine space
 * @eye_height: the player's eye above the feet (the slice plane follows
 *   the eye)
 * @player_yaw: the player's heading, degrees (session convention)
 * @width: render width in pixels
 * @height: render height in pixels
 *
 * Draws into the renderer's texture (resized as needed; transparent
 * where nothing is revealed): every revealed triangle cut at the slice
 * plane, a band along the footprint of every cut wall, door and ladder
 * (lf_automap_wall_footprint(), about 1.5 canvas pixels wide at any
 * zoom), the player's arrow (red) and beacon, the discovered entrance's
 * beacon and cube (green), the notes (orange) and, in the 3D view, the
 * pivot (blue).
 *
 * When nothing it depends on changed since the last render (view,
 * slice, player, size, revealed and note counts, entrance) the texture
 * is kept as it is.
 *
 * Returns: %FALSE without a size or a render target
 */
gboolean
lf_automap_renderer_render(
	LfAutomapRenderer *self,
	LfAutomap         *automap,
	LfAutomapCamera   *camera,
	const gfloat      *player_feet,
	gfloat             eye_height,
	gfloat             player_yaw,
	gint               width,
	gint               height
);

/**
 * lf_automap_renderer_draw:
 * @self: an #LfAutomapRenderer
 * @x: left, screen pixels
 * @y: top
 * @width: width
 * @height: height
 *
 * Draws the last lf_automap_renderer_render() result into the
 * rectangle (nothing before the first render).
 */
void
lf_automap_renderer_draw(
	LfAutomapRenderer *self,
	gfloat             x,
	gfloat             y,
	gfloat             width,
	gfloat             height
);

/**
 * lf_automap_renderer_draw_exterior:
 * @self: an #LfAutomapRenderer
 * @automap: the town layout
 * @show_all: colour ships and special buildings
 * @x: view left, screen pixels
 * @y: view top
 * @width: view width
 * @height: view height
 * @pivot_x: layout X at the view's centre
 * @pivot_y: layout Y at the view's centre
 * @scale: screen pixels per layout pixel
 * @rotation: degrees clockwise
 * @player_x: the player's layout X
 * @player_y: the player's layout Y
 * @player_heading: degrees clockwise from north (lf_exterior_automap_heading())
 *
 * Uploads the layout when it (or @show_all) changed, then draws it
 * clipped to the view with the player's arrow.
 */
void
lf_automap_renderer_draw_exterior(
	LfAutomapRenderer *self,
	LfExteriorAutomap *automap,
	gboolean           show_all,
	gfloat             x,
	gfloat             y,
	gfloat             width,
	gfloat             height,
	gfloat             pivot_x,
	gfloat             pivot_y,
	gfloat             scale,
	gfloat             rotation,
	gfloat             player_x,
	gfloat             player_y,
	gfloat             player_heading
);

/**
 * lf_automap_renderer_get_triangle_count:
 * @self: an #LfAutomapRenderer
 *
 * Returns: triangles drawn by the last render (after slicing)
 */
guint
lf_automap_renderer_get_triangle_count(LfAutomapRenderer *self);

/**
 * lf_automap_renderer_get_band_count:
 * @self: an #LfAutomapRenderer
 *
 * Returns: wall outline bands drawn by the last render
 *   (lf_automap_wall_footprint())
 */
guint
lf_automap_renderer_get_band_count(LfAutomapRenderer *self);

/**
 * lf_automap_renderer_set_marks:
 * @self: an #LfAutomapRenderer
 * @points: (array length=n_floats) (nullable): engine positions, three
 *   floats each
 * @n_floats: the number of floats
 *
 * U8.2: the quest targets the 3D pass marks with yellow beacons and a
 * cube (the tracked quests' targets in this space,
 * lf_quest_guidance_get_space_targets()).  The next render redraws when
 * they changed.
 */
void
lf_automap_renderer_set_marks(
	LfAutomapRenderer *self,
	const gfloat      *points,
	guint              n_floats
);

/**
 * lf_automap_renderer_get_mark_count:
 * @self: an #LfAutomapRenderer
 *
 * Returns: the quest marks set
 */
guint
lf_automap_renderer_get_mark_count(LfAutomapRenderer *self);

/**
 * lf_automap_renderer_draw_exterior_marks:
 * @self: an #LfAutomapRenderer
 * @x: view left, screen pixels
 * @y: view top
 * @width: view width
 * @height: view height
 * @pivot_x: layout X at the view's centre
 * @pivot_y: layout Y at the view's centre
 * @scale: screen pixels per layout pixel
 * @rotation: degrees clockwise
 * @points: (array length=n_points): layout positions, two floats each
 * @n_points: the number of positions
 *
 * U8.2: yellow diamonds over quest buildings of the town map, with the
 * transform of lf_automap_renderer_draw_exterior().
 */
void
lf_automap_renderer_draw_exterior_marks(
	LfAutomapRenderer *self,
	gfloat             x,
	gfloat             y,
	gfloat             width,
	gfloat             height,
	gfloat             pivot_x,
	gfloat             pivot_y,
	gfloat             scale,
	gfloat             rotation,
	const gfloat      *points,
	guint              n_points
);

/**
 * lf_automap_renderer_release_gpu:
 * @self: an #LfAutomapRenderer
 *
 * Frees the render texture and the layout texture (needs the graphics
 * context still open).
 */
void
lf_automap_renderer_release_gpu(LfAutomapRenderer *self);

G_END_DECLS

#endif /* LF_AUTOMAP_RENDERER_H */
