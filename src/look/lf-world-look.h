/*
 * lf-world-look.h - the world look of M14 (U14.3): the water shader,
 * real windows, heat haze, the horizon ring, landforms, grass and
 * low-poly trees
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_LOOK_H
#define LF_WORLD_LOOK_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "world/lf-terrain-sampler.h"
#include "world/lf-world-nature.h"
#include "world/lf-weather.h"
#include "world/lf-world-time.h"
#include "world/lf-overworld.h"
#include "world/lf-scene.h"
#include "assets/lf-assets.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_LOOK_LANDFORM_SEED:
 *
 * The seed of the landform detail: the same everywhere, so detail
 * continues across map pixels and every player gets the same hills.
 */
#define LF_WORLD_LOOK_LANDFORM_SEED (0x4c616e64u)

/**
 * LF_WORLD_LOOK_LANDFORM_WAVELENGTH:
 *
 * The size of the largest landform features in engine units (metres).
 */
#define LF_WORLD_LOOK_LANDFORM_WAVELENGTH (160.0)

/**
 * LF_WORLD_LOOK_LANDFORM_FADE:
 *
 * Unscaled height above the ocean elevation over which the landform
 * detail fades in (none at the shore, so water and beach tiles and the
 * coastline never move).
 */
#define LF_WORLD_LOOK_LANDFORM_FADE (24.0f)

/**
 * LF_WORLD_LOOK_HAZE_TEMPERATURE:
 *
 * Air temperature (degrees Celsius) where heat haze begins; it is full
 * 10 degrees higher.
 */
#define LF_WORLD_LOOK_HAZE_TEMPERATURE (28.0)

/**
 * LF_WORLD_LOOK_HAZE_FELT:
 *
 * The felt temperature (survival, degrees from comfortable) where heat
 * haze begins, the "warm" stage; it is full 20 degrees higher, at the
 * "hot" stage.
 */
#define LF_WORLD_LOOK_HAZE_FELT (10.0)

/**
 * LfWaterLook:
 * @LF_WATER_LOOK_CLASSIC: the classic animated water tiles (and M7's
 *   translucent dungeon planes)
 * @LF_WATER_LOOK_SHADER: the water shader: waves, reflections,
 *   refraction and shoreline foam
 *
 * The look of water (video.water).
 */
typedef enum {
	LF_WATER_LOOK_CLASSIC,
	LF_WATER_LOOK_SHADER
} LfWaterLook;

GType lf_water_look_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WATER_LOOK (lf_water_look_get_type())

/**
 * LfWindowLook:
 * @LF_WINDOW_LOOK_CLASSIC: the M7 lit windows (an even glow at night)
 * @LF_WINDOW_LOOK_REAL: glass: rooms glowing behind the windows at
 *   night, each window its own, and the sky reflected by day
 *
 * The look of building windows (video.windows).
 */
typedef enum {
	LF_WINDOW_LOOK_CLASSIC,
	LF_WINDOW_LOOK_REAL
} LfWindowLook;

GType lf_window_look_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WINDOW_LOOK (lf_window_look_get_type())

/**
 * LfTreeLook:
 * @LF_TREE_LOOK_CLASSIC: the nature billboards
 * @LF_TREE_LOOK_LOW_POLY: tree billboards replaced by librefall's own
 *   procedural low-poly trees, by climate (bushes and rocks stay
 *   billboards)
 *
 * The look of trees (video.trees).
 */
typedef enum {
	LF_TREE_LOOK_CLASSIC,
	LF_TREE_LOOK_LOW_POLY
} LfTreeLook;

GType lf_tree_look_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TREE_LOOK (lf_tree_look_get_type())

/**
 * LfWorldLookSettings:
 * @water: video.water
 * @windows: video.windows
 * @trees: video.trees
 * @heat_haze: video.heat-haze
 * @horizon_ring: video.horizon-ring (also on when @distant_terrain is)
 * @horizon_distance: video.horizon-distance (map pixels beyond the
 *   streamed terrain)
 * @distant_terrain: video.distant-terrain (the ring, with a location
 *   drawn brighter)
 * @landforms: video.landforms
 * @landform_relief: video.landform-relief (metres)
 * @grass: video.grass
 * @grass_density: video.grass-density (0 .. 1)
 * @grass_distance: video.grass-distance (metres)
 *
 * The world look options, read together.
 */
typedef struct {
	LfWaterLook  water;
	LfWindowLook windows;
	LfTreeLook   trees;
	gboolean     heat_haze;
	gboolean     horizon_ring;
	gint         horizon_distance;
	gboolean     distant_terrain;
	gboolean     landforms;
	gdouble      landform_relief;
	gboolean     grass;
	gdouble      grass_density;
	gdouble      grass_distance;
} LfWorldLookSettings;

/**
 * lf_world_look_settings_from_config:
 * @config: an #LfConfig
 * @out: (out caller-allocates): the settings
 */
void
lf_world_look_settings_from_config(
	LfConfig            *config,
	LfWorldLookSettings *out
);

/**
 * lf_world_look_settings_is_classic:
 * @settings: settings
 *
 * Returns: %TRUE when every world look option keeps the base game's
 *   look (the defaults)
 */
gboolean
lf_world_look_settings_is_classic(const LfWorldLookSettings *settings);

/**
 * lf_world_look_brighten_place:
 * @rgba: (array fixed-size=4): a ground colour, changed in place
 *
 * Lifts the red, green and blue of a distant-land sample by 48, clamped
 * at 255, so a map pixel that holds a location reads as a brighter spot.
 * Alpha is left alone.
 */
void
lf_world_look_brighten_place(guint8 rgba[4]);

/**
 * lf_world_look_get_landform_relief:
 * @config: an #LfConfig
 *
 * Returns: video.landform-relief when video.landforms is on, else 0
 *   (what lf_terrain_sampler_set_landform_relief() takes)
 */
gdouble
lf_world_look_get_landform_relief(LfConfig *config);

/**
 * lf_world_look_air_temperature:
 * @world_climate: the CLIMATE.PAK value (223 ocean .. 232 haunted woodlands)
 * @hour: the hour, 0 .. 23
 * @minute: the minute, 0 .. 59
 * @season: the calendar season
 * @weather: the weather
 *
 * librefall's own model of the air temperature for the heat haze: a
 * base by climate (hot deserts 36, deserts 33, subtropical 29,
 * rainforest 27, swamps 24, woodlands 17, mountain woods 13, mountains
 * 9, the sea 18), a day swing of +-7 peaking at 14:00, +4 in summer
 * and -9 in winter, and the weather (clouds -2 .. snow -12).
 *
 * Returns: degrees Celsius
 */
gdouble
lf_world_look_air_temperature(
	gint           world_climate,
	gint           hour,
	gint           minute,
	LfWorldSeason  season,
	LfWeatherType  weather
);

/**
 * lf_world_look_felt_haze_amount:
 * @felt: the survival's felt temperature, degrees from comfortable
 * @daylight: 0 (night) .. 1 (the sun high)
 *
 * Returns: the haze, 0 below %LF_WORLD_LOOK_HAZE_FELT, rising smoothly
 *   to 1 twenty degrees higher, times the daylight
 */
gdouble
lf_world_look_felt_haze_amount(
	gdouble felt,
	gdouble daylight
);

/**
 * lf_world_look_heat_haze_amount:
 * @temperature: degrees Celsius
 * @daylight: 0 (night) .. 1 (the sun high)
 *
 * Returns: the haze, 0 below %LF_WORLD_LOOK_HAZE_TEMPERATURE, rising
 *   smoothly to 1 ten degrees higher, times the daylight
 */
gdouble
lf_world_look_heat_haze_amount(
	gdouble temperature,
	gdouble daylight
);

/**
 * lf_world_look_is_tree:
 * @width: the billboard's width in engine units
 * @height: its height in engine units
 *
 * Nature billboards are told apart by their size: a tree is at least
 * 2.5 metres high and at least 0.75 times as high as it is wide (broad
 * crowns included); bushes, rocks and plants are lower and stay
 * billboards.
 *
 * Returns: %TRUE for a tree
 */
gboolean
lf_world_look_is_tree(
	gfloat width,
	gfloat height
);

/**
 * lf_world_look_tree_shape: (skip)
 * @world_climate: the CLIMATE.PAK value
 * @winter: %TRUE in the winter season
 * @seed: a per-tree value
 *
 * The low-poly tree for a tree billboard: palms (and some dead trees)
 * in deserts, palms and broadleaf trees in the subtropics and the
 * rainforest, dead and broadleaf trees in swamps, conifers in the
 * mountains, conifers and broadleaf trees in the mountain woods and
 * woodlands, dead trees and conifers in the haunted woodlands; in
 * winter the broadleaf trees are bare.
 *
 * Returns: the shape
 */
LrgTreeShape
lf_world_look_tree_shape(
	gint     world_climate,
	gboolean winter,
	guint32  seed
);

/**
 * lf_world_look_grass_density:
 * @world_climate: the CLIMATE.PAK value
 * @winter: %TRUE in the winter season (the ground is snow: no grass)
 * @tile_record: the ground tile's record (0-55)
 *
 * Returns: the grass density of a tile, 0 .. 1: full on grass tiles
 *   (record 2) in the woodlands and rainforest, thinner in swamps,
 *   mountains and the subtropics, sparse in deserts; none elsewhere
 */
gfloat
lf_world_look_grass_density(
	gint     world_climate,
	gboolean winter,
	guint    tile_record
);

/**
 * lf_world_look_shore_factor:
 * @tiles: (array fixed-size=16384): a map pixel's tilemap (128 x 128,
 *   rows counted northward)
 * @column: a tile column (may be outside 0 .. 127: clamped)
 * @row: a tile row
 *
 * Returns: 1 on a water tile beside land, falling to 0 three tiles out
 *   to sea; 0 on land
 */
gfloat
lf_world_look_shore_factor(
	const guint8 *tiles,
	gint          column,
	gint          row
);

#define LF_TYPE_WORLD_LOOK (lf_world_look_get_type())

G_DECLARE_FINAL_TYPE(LfWorldLook, lf_world_look, LF, WORLD_LOOK, GObject)

/**
 * lf_world_look_new:
 * @config: the configuration (read every frame, so option changes apply
 *   at once, except landforms and trees: at the next pixels streamed)
 *
 * The world look of one overworld (LfOverworld makes and owns it).
 *
 * Returns: (transfer full): a new #LfWorldLook
 */
LfWorldLook *
lf_world_look_new(LfConfig *config);

/**
 * lf_world_look_get_settings:
 * @self: an #LfWorldLook
 * @out: (out caller-allocates): the settings in use this frame
 */
void
lf_world_look_get_settings(
	LfWorldLook         *self,
	LfWorldLookSettings *out
);

/**
 * lf_world_look_prepare:
 * @self: an #LfWorldLook
 * @session: (nullable): the session being drawn
 *
 * Takes the frame's inputs from @session (time, sun, sky colour,
 * weather, the season and the climate under the player) and works out
 * the heat haze.  Called by the game window before the world draws.
 */
void
lf_world_look_prepare(
	LfWorldLook *self,
	LfSession   *session
);

/**
 * lf_world_look_get_heat_haze:
 * @self: an #LfWorldLook
 *
 * Returns: this frame's heat haze, 0 (none, always with video.heat-haze
 *   off or outside) .. 1
 */
gdouble
lf_world_look_get_heat_haze(LfWorldLook *self);

/**
 * lf_world_look_get_air_temperature:
 * @self: an #LfWorldLook
 *
 * Returns: the air model's temperature of the last prepare (degrees
 *   Celsius; the model runs even when survival's felt temperature drives
 *   the haze)
 */
gdouble
lf_world_look_get_air_temperature(LfWorldLook *self);

/**
 * lf_world_look_uses_felt_temperature:
 * @self: an #LfWorldLook
 *
 * Returns: %TRUE when the last prepare took the haze from survival's
 *   felt temperature (survival.enabled and a session with survival),
 *   %FALSE when it used librefall's air model
 */
gboolean
lf_world_look_uses_felt_temperature(LfWorldLook *self);

/**
 * lf_world_look_get_felt_temperature:
 * @self: an #LfWorldLook
 *
 * Returns: the felt temperature the last prepare read (degrees from
 *   comfortable), 0 when it did not use it
 */
gdouble
lf_world_look_get_felt_temperature(LfWorldLook *self);

/**
 * lf_world_look_get_heat_haze_effect: (skip)
 * @self: an #LfWorldLook
 *
 * Returns: (transfer none): the haze post effect, set up for this frame
 */
LrgHeatHaze *
lf_world_look_get_heat_haze_effect(LfWorldLook *self);

/**
 * lf_world_look_take_trees:
 * @self: an #LfWorldLook
 * @assets: the overworld's assets (billboard sizes)
 * @map_pixel_x: the pixel
 * @map_pixel_y: the pixel
 * @sample: the pixel's terrain sample
 * @flats: (array length=n_flats): the pixel's nature layout
 * @n_flats: the number of flats
 * @taken: (array length=n_flats) (out caller-allocates): %TRUE for
 *   every flat that became a low-poly tree (leave its billboard out)
 *
 * With video.trees low-poly, builds the pixel's trees from the tree
 * billboards of @flats (lf_world_look_is_tree()); otherwise takes none.
 *
 * Returns: the number of flats taken
 */
guint
lf_world_look_take_trees(
	LfWorldLook        *self,
	LfAssets           *assets,
	gint                map_pixel_x,
	gint                map_pixel_y,
	LfTerrainSample    *sample,
	const LfNatureFlat *flats,
	guint               n_flats,
	gboolean           *taken
);

/**
 * lf_world_look_pixel_loaded:
 * @self: an #LfWorldLook
 * @map_pixel_x: the pixel
 * @map_pixel_y: the pixel
 * @sample: the pixel's terrain sample
 *
 * Keeps what the water, grass and horizon need of a streamed pixel
 * (its tiles and climate).
 */
void
lf_world_look_pixel_loaded(
	LfWorldLook     *self,
	gint             map_pixel_x,
	gint             map_pixel_y,
	LfTerrainSample *sample
);

/**
 * LF_INLAND_WATER_MAX_DEPTH:
 *
 * pack-behaviours: a wet cell whose lowest ground lies more than this
 * many metres under its water is a cliff's face under a raised tile, not
 * a water volume (lf_world_look_volume_cells()).
 */
#define LF_INLAND_WATER_MAX_DEPTH (12.0f)

/**
 * lf_world_look_volume_cells:
 * @sample: a terrain sample
 * @river_y: (array): the levels of lf_world_look_river_water() and
 *   lf_world_look_raised_water() (height samples, draw order)
 * @cells: (array): their wet cells
 *
 * pack-behaviours: the wet cells that are water volumes: all but those
 * whose lowest corner's ground lies more than %LF_INLAND_WATER_MAX_DEPTH
 * under their water.
 *
 * Returns: (transfer full) (nullable): %LF_TERRAIN_TILEMAP_DIM squared
 *   bytes, 1 for a volume, in the order of @cells; %NULL without data
 */
guint8 *
lf_world_look_volume_cells(
	LfTerrainSample *sample,
	const gfloat    *river_y,
	const guint8    *cells
);

/**
 * LF_INLAND_SHORE_DEPTH:
 *
 * pack-close: the deepest a dry cell beside the inland water may lie
 * under it and still be flooded (lf_world_look_volume_levels()): a little
 * more than World of Daggerfall's river beds (2.5 m).
 */
#define LF_INLAND_SHORE_DEPTH (3.0f)

/**
 * lf_world_look_volume_levels:
 * @sample: a terrain sample
 * @river_y: (array): the levels of lf_world_look_river_water() and
 *   lf_world_look_raised_water() (height samples, draw order)
 * @cells: (array): their wet cells
 * @grow: (array) (nullable): the wet cells whose banks the water reaches
 *   into (the world look passes @cells), %NULL for none
 *
 * pack-close: the surface of each cell's water volume: a wet cell's (its
 * corners' mean level and the drawn lift; none over a cliff's face,
 * lf_world_look_volume_cells()), and a dry cell beside @grow cells whose
 * ground dips under their water by no more than %LF_INLAND_SHORE_DEPTH
 * (the drowned foot of a bank, a cell of the valley the paint left dry)
 * the highest of theirs, so the volume and its surface reach the bank.
 *
 * Returns: (transfer full) (nullable): %LF_TERRAIN_TILEMAP_DIM squared
 *   engine Y levels (absolute), NaN where there is no volume, in the
 *   order of @cells; %NULL without data
 */
gfloat *
lf_world_look_volume_levels(
	LfTerrainSample *sample,
	const gfloat    *river_y,
	const guint8    *cells,
	const guint8    *grow
);

/**
 * lf_world_look_fill_inland_water:
 * @self: an #LfWorldLook
 * @water: the water to add to
 * @origin: (array fixed-size=3): the engine origin's absolute position
 *   (lf_streaming_plan_get_absolute_origin())
 * @ax0: smallest absolute X of the area
 * @az0: smallest absolute Z
 * @ax1: largest absolute X
 * @az1: largest absolute Z
 * @level: the level the regions carry (%LF_WATER_INLAND_LEVEL)
 *
 * pack-behaviours: the water volumes of the streamed pixels' inland
 * water in the area: every wet cell of the river and raised water
 * (World of Daggerfall's rivers and ponds, a harbour's or a stream's
 * tiles above the sea; lf_world_look_river_water(),
 * lf_world_look_raised_water(); a cliff's face excepted,
 * lf_world_look_volume_cells()) becomes a region of @water at the
 * surface drawn there (its corners' level and the drawn lift), a row's
 * cells of one level merged.  Neighbouring pixels' cells meet edge to
 * edge.  See docs/world/wod-terrain.org, "Water volumes".
 *
 * Returns: the regions added
 */
guint
lf_world_look_fill_inland_water(
	LfWorldLook   *self,
	LfWater       *water,
	const gdouble *origin,
	gdouble        ax0,
	gdouble        az0,
	gdouble        ax1,
	gdouble        az1,
	gint           level
);

/**
 * lf_world_look_pixel_unloaded:
 * @self: an #LfWorldLook
 * @map_pixel_x: the pixel
 * @map_pixel_y: the pixel
 */
void
lf_world_look_pixel_unloaded(
	LfWorldLook *self,
	gint         map_pixel_x,
	gint         map_pixel_y
);

/**
 * lf_world_look_draw:
 * @self: an #LfWorldLook
 * @overworld: the overworld being drawn
 * @eye: (array fixed-size=3): the camera
 *
 * The world look's own pass, after the terrain and the pixel scenes of
 * lf_overworld_draw() (while the lighting draws): the horizon ring, the
 * low-poly trees, the grass and the shaded water.  Draws nothing with
 * the classic options.
 */
void
lf_world_look_draw(
	LfWorldLook  *self,
	LfOverworld  *overworld,
	const gfloat *eye
);

/**
 * lf_world_look_draw_scene_windows:
 * @self: an #LfWorldLook
 * @scene: a pixel scene, under its draw translation
 * @eye: (array fixed-size=3): the camera in the scene's space
 *
 * With video.windows real, draws the glass of @scene's window
 * materials again over the lit building: the rooms' glow at night,
 * the reflected sky by day.
 */
void
lf_world_look_draw_scene_windows(
	LfWorldLook  *self,
	LfScene      *scene,
	const gfloat *eye
);

/**
 * lf_world_look_get_tree_count:
 * @self: an #LfWorldLook
 *
 * Returns: the low-poly trees of the loaded pixels
 */
guint
lf_world_look_get_tree_count(LfWorldLook *self);

/**
 * lf_world_look_get_grass_count:
 * @self: an #LfWorldLook
 *
 * Returns: the grass blades placed around the camera at the last draw
 */
guint
lf_world_look_get_grass_count(LfWorldLook *self);

/**
 * lf_world_look_get_water_vertex_count:
 * @self: an #LfWorldLook
 *
 * Returns: the vertices of the shaded water around the camera at the
 *   last draw
 */
guint
lf_world_look_get_water_vertex_count(LfWorldLook *self);

/**
 * lf_world_look_get_horizon_vertex_count:
 * @self: an #LfWorldLook
 *
 * Returns: the vertices of the horizon ring (0 when it is off)
 */
guint
lf_world_look_get_horizon_vertex_count(LfWorldLook *self);

/**
 * lf_world_look_get_horizon_reach:
 * @self: an #LfWorldLook
 * @draw_distance: the overworld's draw distance
 *
 * Returns: how far the world reaches with the horizon ring: its outer
 *   radius when video.horizon-ring is on, else @draw_distance (the far
 *   plane and the fog's end follow it)
 */
gfloat
lf_world_look_get_horizon_reach(
	LfWorldLook *self,
	gfloat       draw_distance
);

/**
 * lf_world_look_release_gpu:
 * @self: an #LfWorldLook
 *
 * Frees every GPU object while the context lives.
 */
void
lf_world_look_release_gpu(LfWorldLook *self);

/**
 * lf_overworld_get_world_look:
 * @self: an #LfOverworld
 *
 * M14 (U14.3).
 *
 * Returns: (transfer none): the overworld's world look
 */
LfWorldLook *
lf_overworld_get_world_look(LfOverworld *self);

/**
 * lf_overworld_get_view_reach:
 * @self: an #LfOverworld
 *
 * M14 (U14.3): how far the outside view reaches: the draw distance, or
 * with video.horizon-ring the horizon ring's outer edge.  The far plane
 * and the distance fog's end (the aerial haze) follow it.
 *
 * Returns: the reach in engine units
 */
gfloat
lf_overworld_get_view_reach(LfOverworld *self);

G_END_DECLS

#endif /* LF_WORLD_LOOK_H */
