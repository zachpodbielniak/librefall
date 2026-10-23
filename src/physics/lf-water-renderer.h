/*
 * lf-water-renderer.h - dungeon water surfaces and the underwater tint
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  The look of Daggerfall Unity's dungeon water prefab
 * (FXDungeonWaterBasic: translucent, horizon colour .172 .463 .435,
 * transparency 0.6, double sided) and UnderwaterFog (colour 14 25 21,
 * density up to 0.25) drawn with the dungeon climate's own animated
 * water tile (record 0 of the ground archive) instead of Unity's
 * standard asset textures (Daggerfall Unity, Copyright (c) Daggerfall
 * Workshop, MIT License; see docs/licenses.org and
 * docs/physics/water.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WATER_RENDERER_H
#define LF_WATER_RENDERER_H

#include <glib-object.h>
#include <libregnum.h>
#include "lf-types.h"
#include "world/lf-coords.h"
#include "assets/lf-assets.h"
#include "physics/lf-water.h"

G_BEGIN_DECLS

/**
 * LF_WATER_RENDERER_FPS:
 *
 * Frames per second of the animated water tile (DaggerfallBillboard's
 * general animation rate).
 */
#define LF_WATER_RENDERER_FPS (5.0f)

/**
 * LF_WATER_RENDERER_TILE_SIDE:
 *
 * Engine units one repetition of the water texture covers (a terrain
 * tile, 256 classic units).
 */
#define LF_WATER_RENDERER_TILE_SIDE (256.0f * LF_WORLD_SCALE)

/**
 * LF_WATER_RENDERER_DEFAULT_ARCHIVE:
 *
 * Ground archive used when the space has no location (temperate, 302).
 */
#define LF_WATER_RENDERER_DEFAULT_ARCHIVE (302)

#define LF_TYPE_WATER_RENDERER (lf_water_renderer_get_type())

G_DECLARE_FINAL_TYPE(LfWaterRenderer, lf_water_renderer, LF, WATER_RENDERER, GObject)

/**
 * LfWaterRenderer:
 *
 * Draws the surfaces of an #LfWater: one double-sided translucent quad
 * per region at its surface height, textured with record 0 (the water
 * tile) of the climate's ground archive, its frames cycling at
 * %LF_WATER_RENDERER_FPS, tinted with DFU's horizon colour at DFU's
 * transparency; and, when the eye is under water, a full screen tint in
 * UnderwaterFog's colour whose strength follows
 * lf_water_get_fog_factor().
 *
 * The CPU side (lf_water_renderer_build(), the quad count) works
 * headless; drawing needs a graphics context.
 */

/**
 * lf_water_renderer_new:
 *
 * Returns: (transfer full): a renderer without surfaces
 */
LfWaterRenderer *
lf_water_renderer_new(void);

/**
 * lf_water_renderer_build:
 * @self: an #LfWaterRenderer
 * @water: (nullable): the water to draw
 * @ground_archive: the TEXTURE archive whose record 0 is the water tile
 *   (#LfClimateSettings.ground_archive), < 0 for
 *   %LF_WATER_RENDERER_DEFAULT_ARCHIVE
 * @error: return location for a #GError
 *
 * Rebuilds the surface mesh (CPU).  Drawing rebuilds by itself when the
 * water's regions change; this is for callers that want the error.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_water_renderer_build(
	LfWaterRenderer  *self,
	LfWater          *water,
	gint              ground_archive,
	GError          **error
);

/**
 * lf_water_renderer_get_inland_corner:
 * @self: an #LfWaterRenderer
 * @x: engine X of a corner of the inland water's cells
 * @z: engine Z of it
 * @out_y: (out) (optional): the surface's engine Y there
 *
 * pack-close: the streamed inland water (regions of
 * %LF_WATER_INLAND_LEVEL) is built as one heightfield on the terrain
 * cells' grid, each corner at the mean level of the wet cells round it
 * (lf_water_renderer_build()); this is the height of the corner nearest
 * (@x, @z).
 *
 * Returns: %TRUE when the last build had inland water with that corner
 */
gboolean
lf_water_renderer_get_inland_corner(
	LfWaterRenderer *self,
	gfloat           x,
	gfloat           z,
	gfloat          *out_y
);

/**
 * lf_water_renderer_get_inland_cell_count:
 * @self: an #LfWaterRenderer
 *
 * Returns: the inland water cells of the last build (each one quad of
 *   the heightfield; not counted by lf_water_renderer_get_quad_count()'s
 *   regions but added to it)
 */
guint
lf_water_renderer_get_inland_cell_count(LfWaterRenderer *self);

/**
 * lf_water_renderer_get_quad_count:
 * @self: an #LfWaterRenderer
 *
 * Returns: surfaces in the built mesh
 */
guint
lf_water_renderer_get_quad_count(LfWaterRenderer *self);

/**
 * lf_water_renderer_get_ground_archive:
 * @self: an #LfWaterRenderer
 *
 * Returns: the archive of the built mesh's texture
 */
gint
lf_water_renderer_get_ground_archive(LfWaterRenderer *self);

/**
 * lf_water_renderer_draw:
 * @self: an #LfWaterRenderer
 * @water: (nullable): the water to draw (rebuilt when it changed)
 * @assets: textures
 * @ground_archive: as for lf_water_renderer_build()
 * @time: seconds, for the animation
 *
 * Draws the surfaces.  Call inside the 3D mode after opaque geometry
 * (translucent; depth writes off, both faces).
 */
void
lf_water_renderer_draw(
	LfWaterRenderer *self,
	LfWater         *water,
	LfAssets        *assets,
	gint             ground_archive,
	gdouble          time
);

/**
 * LF_WATER_RENDERER_FOAM_WIDTH:
 *
 * M14 (U14.3): how far from a region's edge the shaded water foams.
 */
#define LF_WATER_RENDERER_FOAM_WIDTH (1.2f)

/**
 * LF_WATER_RENDERER_SHADED_SPACING:
 *
 * M14 (U14.3): the shaded water's grid spacing in engine units.
 */
#define LF_WATER_RENDERER_SHADED_SPACING (0.75f)

/**
 * LF_WATER_RENDERER_DUNGEON_WAVES:
 *
 * M14 (U14.3): the shaded dungeon water's wave height, a share of
 * #LrgWaterSurface's default waves.
 */
#define LF_WATER_RENDERER_DUNGEON_WAVES (0.35f)

/**
 * lf_water_renderer_build_shaded:
 * @self: an #LfWaterRenderer
 * @water: (nullable): the water regions
 * @error: return location for a #GError
 *
 * M14 (U14.3, video.water shader): one #LrgWaterSurface patch per
 * region at its surface, a vertex every
 * %LF_WATER_RENDERER_SHADED_SPACING (at most 200 cells a side), with a
 * shore factor rising to 1 within %LF_WATER_RENDERER_FOAM_WIDTH of the
 * region's edge (foam where the water meets the walls).  The sea's
 * surface region (level %LF_SEA_SURFACE_LEVEL, M15's deep water) is left
 * out: with the shader the world look draws the open sea
 * (lf_world_look_draw()), with its waves and the shore's foam.
 *
 * Returns: %TRUE when every region became a patch (the sea's is none)
 */
gboolean
lf_water_renderer_build_shaded(
	LfWaterRenderer  *self,
	LfWater          *water,
	GError          **error
);

/**
 * lf_water_renderer_get_shaded: (skip)
 * @self: an #LfWaterRenderer
 *
 * Returns: (transfer none) (nullable): the shaded surface of the last
 *   lf_water_renderer_build_shaded(), or %NULL before one
 */
LrgWaterSurface *
lf_water_renderer_get_shaded(LfWaterRenderer *self);

/**
 * lf_water_renderer_draw_session_from:
 * @self: an #LfWaterRenderer
 * @session: the session
 * @eye: (array fixed-size=3) (nullable): the camera
 *
 * M14 (U14.3): with video.water shader (and an eye) the session's water
 * through the water shader, the frame drawn so far captured for its
 * reflection and refraction; otherwise, or when the shader is
 * unavailable, lf_water_renderer_draw_session().
 */
void
lf_water_renderer_draw_session_from(
	LfWaterRenderer *self,
	LfSession       *session,
	const gfloat    *eye
);

/**
 * lf_water_renderer_draw_session:
 * @self: an #LfWaterRenderer
 * @session: the session: its player motor's water (or the water planes
 *   of the motor's collision world), its world's location climate, its
 *   clock
 *
 * lf_water_renderer_draw() with everything taken from @session.
 */
void
lf_water_renderer_draw_session(
	LfWaterRenderer *self,
	LfSession       *session
);

/**
 * lf_water_renderer_draw_underwater:
 * @self: an #LfWaterRenderer
 * @water: (nullable): the water
 * @eye: (array fixed-size=3): camera position
 * @width: screen width in pixels
 * @height: screen height in pixels
 *
 * The underwater tint, in 2D after the world.  Nothing when the eye is
 * above water.
 */
void
lf_water_renderer_draw_underwater(
	LfWaterRenderer *self,
	LfWater         *water,
	const gfloat    *eye,
	gint             width,
	gint             height
);

/**
 * lf_water_renderer_draw_underwater_3d:
 * @self: an #LfWaterRenderer
 * @water: (nullable): the water
 * @eye: (array fixed-size=3): camera position
 *
 * The same tint drawn inside the 3D mode, as a box around the eye with
 * depth testing off (for callers that have no 2D pass of their own
 * under the HUD).  Nothing when the eye is above water.
 */
void
lf_water_renderer_draw_underwater_3d(
	LfWaterRenderer *self,
	LfWater         *water,
	const gfloat    *eye
);

/**
 * lf_water_renderer_get_underwater_alpha:
 * @self: an #LfWaterRenderer
 * @water: (nullable): the water
 * @eye: (array fixed-size=3): camera position
 *
 * Returns: the opacity, 0..1, of the underwater tint at @eye (the fog
 *   factor times the tint's full opacity)
 */
gfloat
lf_water_renderer_get_underwater_alpha(
	LfWaterRenderer *self,
	LfWater         *water,
	const gfloat    *eye
);

/**
 * lf_water_renderer_release_gpu:
 * @self: an #LfWaterRenderer
 *
 * Drops GPU buffers (before the graphics context goes away); the next
 * draw uploads again.
 */
void
lf_water_renderer_release_gpu(LfWaterRenderer *self);

G_END_DECLS

#endif /* LF_WATER_RENDERER_H */
