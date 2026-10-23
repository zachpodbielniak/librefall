/*
 * lf-wod-terrain.h - World of Daggerfall - Terrain's generated relief
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * World of Daggerfall - Terrain (monobelisk, Freak2121, carademono and
 * Ninelan) replaces Daggerfall Unity's terrain sampler with one that adds
 * generated mountains, hills, cliffs and dunes to the classic heights,
 * driven by an ini of noise generators ("interesting_terrains") and
 * world-sized raster maps.  The mod has no licence: nothing of its code
 * is read or ported.  The relief here is re-derived from the data in the
 * player's installed bundle (the ini's sections and comments, the maps'
 * contents), the bundle's description and published algorithms (Perlin
 * noise, Giliam de Carpentier's Swiss and Jordan turbulence, Inigo
 * Quilez's derivative-damped fractal noise).  See docs/world/wod-terrain.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WOD_TERRAIN_H
#define LF_WOD_TERRAIN_H

#include <glib-object.h>
#include "lf-types.h"
#include "vfs/lf-vfs.h"
#include "mod/lf-dfmod.h"
#include "world/lf-terrain-sampler.h"

G_BEGIN_DECLS

/**
 * LF_WOD_TERRAIN_MAX_GENERATORS:
 *
 * The most generator sections an ini may hold; more is malformed.
 */
#define LF_WOD_TERRAIN_MAX_GENERATORS (64)

/**
 * LF_WOD_TERRAIN_MAX_OCTAVES:
 *
 * The most octaves a generator may ask for; more is malformed.
 */
#define LF_WOD_TERRAIN_MAX_OCTAVES (32)

/**
 * LfWodTerrainMap:
 * @LF_WOD_TERRAIN_MAP_HEIGHT: "daggerfall_heightmap", the world's base
 *   heights (blank in the published pack; recorded, see the docs)
 * @LF_WOD_TERRAIN_MAP_ROAD: "daggerfall_road_map", white where the
 *   generated relief applies in full, dark where it is held back
 * @LF_WOD_TERRAIN_MAP_PORT: "daggerfall_port_map", red spots at the
 *   harbours (and a green area) where the coast keeps its classic shape
 * @LF_WOD_TERRAIN_MAP_DERIV: "daggerfall_deriv_map", the slope the mod
 *   gives the land (bright: steep), dark along its roads and at sea
 * @LF_WOD_TERRAIN_MAP_NOISE: "tileable_noise", a small tiling noise
 *   image (the "colorVar" variation)
 *
 * The raster maps of the pack.  The world maps cover the 1000 x 500 map
 * pixels from the north-west corner, at any size with that 2 : 1 aspect
 * (the pack's are 2048 x 1024).  The nicks are stable names.
 */
typedef enum {
	LF_WOD_TERRAIN_MAP_HEIGHT,
	LF_WOD_TERRAIN_MAP_ROAD,
	LF_WOD_TERRAIN_MAP_PORT,
	LF_WOD_TERRAIN_MAP_DERIV,
	LF_WOD_TERRAIN_MAP_NOISE
} LfWodTerrainMap;

GType lf_wod_terrain_map_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WOD_TERRAIN_MAP (lf_wod_terrain_map_get_type())

/**
 * LF_WOD_TERRAIN_MAP_COUNT:
 *
 * The number of #LfWodTerrainMap values.
 */
#define LF_WOD_TERRAIN_MAP_COUNT (5)

/**
 * LfWodGenerator:
 * @octaves: octaves of noise summed
 * @frequency: frequency of the first octave, cycles per heightmap
 *   vertex (one vertex is 6.4 m)
 * @amplitude: amplitude of the first octave
 * @lacunarity: frequency factor from one octave to the next
 * @persistence: amplitude factor from one octave to the next
 * @persistence1: Jordan turbulence's second-octave gain (the ini's
 *   "persistence1"; 0 when absent, then @persistence is used)
 * @offset: added in noise space (the vertex position times
 *   @frequency; x east, y north)
 * @ridge_offset: Swiss turbulence's ridge offset ("ridgeOffset")
 * @warp: domain warp by the summed derivatives, in vertices
 * @warp0: Jordan turbulence's first-octave warp ("warp0")
 * @damp0: Jordan turbulence's first-octave damping ("damp0")
 * @damp: Jordan turbulence's damping ("damp")
 * @damp_scale: Jordan turbulence's damping scale ("damp_scale")
 * @max_height: the generator's full height in metres ("maxHeight")
 *
 * One section of the generator ini.  Absent keys are 0 (octaves 1,
 * lacunarity 2, persistence 0.5).
 */
typedef struct {
	gint    octaves;
	gdouble frequency;
	gdouble amplitude;
	gdouble lacunarity;
	gdouble persistence;
	gdouble persistence1;
	gdouble offset[2];
	gdouble ridge_offset;
	gdouble warp;
	gdouble warp0;
	gdouble damp0;
	gdouble damp;
	gdouble damp_scale;
	gdouble max_height;
} LfWodGenerator;

#define LF_TYPE_WOD_TERRAIN (lf_wod_terrain_get_type())

G_DECLARE_FINAL_TYPE(LfWodTerrain, lf_wod_terrain, LF, WOD_TERRAIN, GObject)

/**
 * LfWodTerrain:
 *
 * The generators and maps of World of Daggerfall - Terrain, and the
 * relief they add to a map pixel's heights (through the terrain sampler,
 * lf_terrain_sampler_set_wod_terrain()).  Read-only once complete, so
 * the terrain workers share it without a lock.
 */

/**
 * lf_wod_terrain_new:
 *
 * Returns: (transfer full): an empty set (not complete: no relief)
 */
LfWodTerrain *
lf_wod_terrain_new(void);

/**
 * lf_wod_terrain_load_generators:
 * @self: an #LfWodTerrain
 * @text: (array length=length) (element-type guint8): the ini
 * @length: bytes of @text, or -1 when NUL-terminated
 * @error: return location for a #GError
 *
 * Reads the generator ini: "[name]" sections of "key=value" lines,
 * "; comments", a two-number "offset=x,y".  Everything is staged and
 * checked first: a line that is neither, a key outside a section, a
 * value that does not read, an octave count outside 1 ..
 * %LF_WOD_TERRAIN_MAX_OCTAVES, a negative frequency or height, a
 * duplicate section or no section at all fails with
 * %LF_ERROR_INVALID_DATA and keeps the generators as they were.
 *
 * Returns: %TRUE when read
 */
gboolean
lf_wod_terrain_load_generators(
	LfWodTerrain  *self,
	const gchar   *text,
	gssize         length,
	GError       **error
);

/**
 * lf_wod_terrain_set_map:
 * @self: an #LfWodTerrain
 * @map: which map
 * @width: pixels across
 * @height: pixels down
 * @rgba: RGBA8 pixels, top row first (lf_dfmod_decode_texture())
 * @error: return location for a #GError
 *
 * Keeps the channels of @map the relief reads (the red channel; the
 * deriv map's blue, the land height; the port map's red, green and
 * blue).  A world map whose size is not 2 : 1 or
 * under 100 x 50, a noise image that is empty, or pixels that do not
 * fill @width x @height fail with %LF_ERROR_INVALID_DATA and keep the
 * map as it was.
 *
 * Returns: %TRUE when kept
 */
gboolean
lf_wod_terrain_set_map(
	LfWodTerrain     *self,
	LfWodTerrainMap   map,
	guint             width,
	guint             height,
	GBytes           *rgba,
	GError          **error
);

/**
 * lf_wod_terrain_has_map:
 * @self: an #LfWodTerrain
 * @map: which map
 *
 * Returns: %TRUE when @map was set
 */
gboolean
lf_wod_terrain_has_map(
	LfWodTerrain    *self,
	LfWodTerrainMap  map
);

/**
 * lf_wod_terrain_sample_map:
 * @self: an #LfWodTerrain
 * @map: a world map
 * @map_x: map pixel X, continuous (the pixel's west edge is its index)
 * @map_y: map pixel Y, continuous, growing south
 *
 * The map's value at a world position, bilinear between its texels'
 * centres (the port map's red channel; 1 for a map that is not set,
 * except the port map: 0).
 *
 * Returns: the value, 0 .. 1
 */
gfloat
lf_wod_terrain_sample_map(
	LfWodTerrain    *self,
	LfWodTerrainMap  map,
	gdouble          map_x,
	gdouble          map_y
);

/**
 * lf_wod_terrain_get_generator:
 * @self: an #LfWodTerrain
 * @name: the section name ("swissFolded")
 * @out_generator: (out caller-allocates) (optional): the section
 *
 * Returns: %TRUE when the ini has the section
 */
gboolean
lf_wod_terrain_get_generator(
	LfWodTerrain   *self,
	const gchar    *name,
	LfWodGenerator *out_generator
);

/**
 * lf_wod_terrain_get_generator_count:
 * @self: an #LfWodTerrain
 *
 * Returns: the sections read
 */
guint
lf_wod_terrain_get_generator_count(LfWodTerrain *self);

/**
 * lf_wod_terrain_is_complete:
 * @self: an #LfWodTerrain
 *
 * The relief applies when the ini has "swissFolded", "jordanFolded"
 * and "perlinBump" and the deriv map is set.  swissFolded is required
 * so a partial bundle stays classic; the installed biome heightmap is
 * blank, so that generator is not added to the height.  The other maps
 * are optional.
 *
 * Returns: %TRUE when the relief applies
 */
gboolean
lf_wod_terrain_is_complete(LfWodTerrain *self);

/**
 * lf_wod_terrain_load_dfmod:
 * @self: an #LfWodTerrain
 * @mod: a mounted bundle
 * @error: return location for a #GError
 *
 * Reads the bundle's "interesting_terrains" text asset and its map
 * textures by name.  A bundle without them reads nothing; one whose ini
 * or map does not read fails with that error (what was read before it
 * is kept).
 *
 * Returns: the number of assets read, or -1 with @error set
 */
gint
lf_wod_terrain_load_dfmod(
	LfWodTerrain  *self,
	LfDfmod       *mod,
	GError       **error
);

/**
 * lf_wod_terrain_get_for_vfs:
 * @vfs: the virtual file system with the mounted bundles
 *
 * The relief of the mounted bundles (the bundle that wins last read
 * last, so it wins), cached on @vfs until a bundle is mounted or
 * unmounted.  A pack whose data does not read is logged once and gives
 * no relief.
 *
 * Returns: (transfer none) (nullable): the complete relief, or %NULL
 *   when no mounted bundle has one (the classic terrain)
 */
LfWodTerrain *
lf_wod_terrain_get_for_vfs(LfVfs *vfs);

/**
 * lf_terrain_sampler_set_wod_terrain:
 * @self: an #LfTerrainSampler
 * @terrain: (nullable): a complete relief, or %NULL for the classic
 *   heights
 *
 * Samples taken from now on get World of Daggerfall - Terrain's relief
 * on top of the classic heights (before the location flattening, the
 * World of Daggerfall locations' own flattening and the roads).  Safe
 * while worker threads sample.
 */
void
lf_terrain_sampler_set_wod_terrain(
	LfTerrainSampler *self,
	LfWodTerrain     *terrain
);

/**
 * lf_terrain_sampler_get_wod_terrain:
 * @self: an #LfTerrainSampler
 *
 * Returns: (transfer full) (nullable): the relief applied, or %NULL
 */
LfWodTerrain *
lf_terrain_sampler_get_wod_terrain(LfTerrainSampler *self);

G_END_DECLS

#endif /* LF_WOD_TERRAIN_H */
