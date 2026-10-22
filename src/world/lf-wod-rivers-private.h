/*
 * lf-wod-rivers-private.h - World of Daggerfall's rivers and the bridges over them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The wod-bridges unit.  Not installed and not introspected.  World of
 * Daggerfall - Biomes' climate map marks its rivers as one-pixel lines
 * of white map pixels; World of Daggerfall's Bridges lists lay 1.2 km
 * wooden trestles across them.  LfWodRivers turns the white pixels into
 * one river network for the whole map (polylines through the pixels'
 * middles, smoothed by corner cutting so the courses curve instead of
 * stepping at right angles), routes each river under the bridge that
 * crosses it (the bridge's middle is where the pack's river runs, the
 * channel square to the span), and answers what the terrain sampler
 * needs on its workers: the water painted into a map pixel, the river
 * lines and bridge corridors near it (the relief keeps valleys there),
 * and the ground under each bridge levelled to its deck's foot.  The
 * network is a pure function of the river masks and the bridge
 * placements, laid out in world samples, so every pixel that touches a
 * river or a bridge sees the same one.  Read-only once built; any thread
 * may read it.  See docs/world/wod-terrain.org ("Rivers") and
 * docs/world/wod-locations.org ("Bridges over the rivers").
 */

#ifndef LF_WOD_RIVERS_PRIVATE_H
#define LF_WOD_RIVERS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* rounds of corner cutting (Chaikin) the river lines get: a right angle
 * between two pixels becomes a curve, a staircase a diagonal */
#define LF_WOD_RIVERS_SMOOTHING      (3)

/* height samples a bridge's corridor (where the ground is levelled to its
 * deck's foot) slopes back to the ground around over */
#define LF_WOD_RIVERS_BRIDGE_BAND    (16)

/* samples past a bridge's ends its axis is followed to find the river
 * the data implies under it (the chain stops short of the white line) */
#define LF_WOD_RIVERS_BRIDGE_REACH   (192)

/* samples a reroute bends the river over on each side of the crossing,
 * at least (more when the river is moved farther) */
#define LF_WOD_RIVERS_REROUTE_MIN    (48)

/* how far (samples) around a map pixel the segments and bridges kept for
 * it reach: the widest question asked (the relief's river valley) */
#define LF_WOD_RIVERS_BIN_MARGIN     (40)

/*
 * LfWodBridgeKind:
 * @LF_WOD_BRIDGE_CROSSING: a river line crosses under the span
 * @LF_WOD_BRIDGE_ALONG: a river runs under the span along its course
 * @LF_WOD_BRIDGE_IMPLIED: no river crosses the span, but the nearest one
 *   crosses its axis past its end: routed under it
 * @LF_WOD_BRIDGE_DRY: no river within reach: left on dry ground
 */
typedef enum {
	LF_WOD_BRIDGE_CROSSING,
	LF_WOD_BRIDGE_ALONG,
	LF_WOD_BRIDGE_IMPLIED,
	LF_WOD_BRIDGE_DRY
} LfWodBridgeKind;

#define LF_WOD_BRIDGE_KIND_COUNT (4)

/* the most parts (spans placed one after another) a bridge is made of */
#define LF_WOD_BRIDGE_MAX_PARTS (8)

/*
 * LfWodBridge:
 * @placement: its index in lf_wod_locations_get_all_placements()
 * @map_x: its map pixel
 * @map_y: the same
 * @kind: what runs under it
 * @rerouted: whether the river was moved to pass under its middle
 * @cx: its centre in world samples (x east: map_x * 128 + terrain_x)
 * @cy: the same, y north ((500 - map_y) * 128 + terrain_y)
 * @ux: the unit direction of its span (Unity's Ry(rotYaxis) of local +Z)
 * @uy: the same, north
 * @a0: the span from @a0 to @a1 samples along (@ux, @uy) from the centre
 * @a1: the same
 * @c0: the deck from @c0 to @c1 samples across (to the right of the span)
 * @c1: the same
 * @cross_x: where the river passes under it (world samples); the centre
 *   for a dry bridge
 * @cross_y: the same
 * @moved: samples the river's crossing was moved to pass under the middle
 * @n_parts: the parts its span is made of (at least one)
 * @part_a0: where each part starts along the span (samples from the centre)
 * @part_a1: where each ends
 * @part_index: each part's object in the bridge's prefab (G_MAXUINT: the
 *   whole prefab, which cannot be left out in parts)
 *
 * One bridge of the network, the river routed already.  Its parts are
 * WOD_WoodenBridge_04's six WOD_WoodenBridge_01 spans
 * (lf_wod_locations_get_span_parts()); a part that would run into a
 * town is left out (lf_wod_rivers_bridge_kept()).
 */
typedef struct {
	guint           placement;
	gint            map_x;
	gint            map_y;
	LfWodBridgeKind kind;
	gboolean        rerouted;
	gdouble         cx;
	gdouble         cy;
	gdouble         ux;
	gdouble         uy;
	gdouble         a0;
	gdouble         a1;
	gdouble         c0;
	gdouble         c1;
	gdouble         cross_x;
	gdouble         cross_y;
	gdouble         moved;
	guint           n_parts;
	gdouble         part_a0[LF_WOD_BRIDGE_MAX_PARTS];
	gdouble         part_a1[LF_WOD_BRIDGE_MAX_PARTS];
	guint           part_index[LF_WOD_BRIDGE_MAX_PARTS];
} LfWodBridge;

/*
 * LfWodBridgePlan:
 * @level: the level (normalized) its deck's foot stands on
 * @kept: bit p set for each part p kept (all its parts but those that
 *   would run into a town)
 *
 * What the terrain does for one bridge, the same in every pixel it
 * reaches.
 */
typedef struct {
	gfloat  level;
	guint32 kept;
} LfWodBridgePlan;

typedef struct _LfWodRivers LfWodRivers;

/*
 * lf_wod_rivers_new:
 * Builds the network: the lines of @masks (LF_MAP_PIXEL_WIDTH x
 * LF_MAP_PIXEL_HEIGHT compass bytes, lf_wod_biomes_get_river_masks();
 * nullable: no rivers), smoothed, then each bridge placement of
 * @locations (nullable; sorted; a placement of kind bridge whose span,
 * the measured extent or else the footprint, is at least four times as
 * long as it is wide) classified and its river routed under it, in the
 * placements' order.  Deterministic.  Returns a new reference.
 */
LfWodRivers *
lf_wod_rivers_new(
	const guint8   *masks,
	LfWodLocations *locations
);

LfWodRivers *
lf_wod_rivers_ref(LfWodRivers *self);

void
lf_wod_rivers_unref(LfWodRivers *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWodRivers, lf_wod_rivers_unref)

/* the river lines (polylines) and their segments after routing */
guint
lf_wod_rivers_get_line_count(LfWodRivers *self);

guint
lf_wod_rivers_get_segment_count(LfWodRivers *self);

/* the bridges, in the placements' order; NULL past the end */
guint
lf_wod_rivers_get_bridge_count(LfWodRivers *self);

const LfWodBridge *
lf_wod_rivers_get_bridge(
	LfWodRivers *self,
	guint        index
);

/* the bridge of placement @placement (its index in the whole list), or NULL */
const LfWodBridge *
lf_wod_rivers_find_bridge(
	LfWodRivers *self,
	guint        placement
);

/*
 * lf_wod_rivers_distance:
 * The distance (world samples) from world point (@x, @y) to the nearest
 * river line within LF_WOD_RIVERS_BIN_MARGIN of its map pixel, else
 * G_MAXDOUBLE.
 */
gdouble
lf_wod_rivers_distance(
	LfWodRivers *self,
	gdouble      x,
	gdouble      y
);

/*
 * lf_wod_rivers_collect_segments:
 * Copies the river segments within @margin (at most
 * LF_WOD_RIVERS_BIN_MARGIN) samples of map pixel (@map_x, @map_y) into
 * @out as x0, y0, x1, y1 in world samples (four doubles each), at most
 * @max of them.  Returns the count copied.
 */
guint
lf_wod_rivers_collect_segments(
	LfWodRivers *self,
	gint         map_x,
	gint         map_y,
	gdouble      margin,
	gdouble     *out,
	guint        max
);

/*
 * lf_wod_rivers_collect_bridges:
 * The bridges whose span with LF_WOD_RIVERS_BIN_MARGIN samples around it
 * reaches map pixel (@map_x, @map_y), in their order, at most @max into
 * @out.  Returns the count.
 */
guint
lf_wod_rivers_collect_bridges(
	LfWodRivers        *self,
	gint                map_x,
	gint                map_y,
	const LfWodBridge **out,
	guint               max
);

/*
 * lf_wod_rivers_corridor_distance:
 * The distance (world samples) from world point (@x, @y) to @bridge's
 * corridor: its kept parts (@kept, bit p for part p) and deck as
 * rectangles; 0 inside.  G_MAXDOUBLE when no part is kept.
 */
gdouble
lf_wod_rivers_corridor_distance(
	const LfWodBridge *bridge,
	guint32            kept,
	gdouble            x,
	gdouble            y
);

/* every part of @bridge (the kept mask of a bridge nothing was left out of) */
guint32
lf_wod_rivers_all_parts(const LfWodBridge *bridge);

/*
 * LfWodTownFunc:
 * Fills the classic location's rectangle (tiles) of map pixel (@map_x,
 * @map_y); FALSE when it has none (LfWodDockNeighbours.rect's shape).
 */
typedef gboolean (*LfWodTownFunc)(gpointer user_data, gint map_x, gint map_y, LfTerrainRect *out);

/*
 * lf_wod_rivers_bridge_kept:
 * The parts of @bridge kept: those whose corridor (the part and its deck,
 * a sample around) touches no town's rectangle in whichever pixel (@town
 * answers, nullable: every part kept).  A pure function of its inputs.
 */
guint32
lf_wod_rivers_bridge_kept(
	const LfWodBridge *bridge,
	LfWodTownFunc      town,
	gpointer           user_data
);

/*
 * lf_wod_rivers_bridge_skip:
 * The objects of the bridge's prefab to leave out for @kept: bit k for
 * object k of each part not kept.
 */
guint32
lf_wod_rivers_bridge_skip(
	const LfWodBridge *bridge,
	guint32            kept
);

/*
 * lf_wod_rivers_paint:
 * Lays the rivers through map pixel (@map_x, @map_y) into its tile
 * corner types (@tile_data, LF_TERRAIN_TILE_DATA_DIM squared, rows
 * north), as lf_terrain_streams_paint() lays the streams: every corner
 * within LF_TERRAIN_STREAM_HALF_WIDTH of a river line becomes water and
 * @heights (nullable, normalized, rows north) are lowered by up to @dip
 * along the line and its banks.  Corners inside the location rectangle
 * (tile units, when @has_rect) are left alone.  Returns the corners
 * turned to water.
 */
guint
lf_wod_rivers_paint(
	LfWodRivers *self,
	gint         map_x,
	gint         map_y,
	guint8      *tile_data,
	gfloat      *heights,
	gfloat       dip,
	gboolean     has_rect,
	gfloat       rect_x_min,
	gfloat       rect_x_max,
	gfloat       rect_y_min,
	gfloat       rect_y_max
);

/*
 * lf_wod_rivers_bridge_level:
 * The level (normalized) @bridge's deck stands on: the median of
 * @heights (its own map pixel's heights before any bridge is levelled,
 * LF_TERRAIN_HEIGHTMAP_DIM squared, rows north) along its kept parts
 * (@kept) inside that pixel.  A pure function of its inputs.
 */
gfloat
lf_wod_rivers_bridge_level(
	const LfWodBridge *bridge,
	guint32            kept,
	const gfloat      *heights
);

/*
 * LfWodBridgePlanFunc:
 * Fills the plan of @bridge (its kept parts, lf_wod_rivers_bridge_kept(),
 * and its level, lf_wod_rivers_bridge_level() over its own pixel's
 * heights before bridges are levelled); FALSE when it cannot be had (the
 * bridge is then left alone).
 */
typedef gboolean (*LfWodBridgePlanFunc)(gpointer user_data, const LfWodBridge *bridge, LfWodBridgePlan *plan);

/*
 * lf_wod_rivers_shape_bridges:
 * Levels the ground of map pixel (@map_x, @map_y) under every bridge
 * that reaches it, in the bridges' order (@plan gives each one's plan):
 * inside the corridor (its kept parts and its deck) the heights take the
 * bridge's level, except where a river line runs within
 * LF_TERRAIN_STREAM_HALF_WIDTH + 2 samples and the ground is lower (the
 * river keeps its bed under the span); LF_WOD_RIVERS_BRIDGE_BAND
 * samples around it blend back with a smoothstep.  Where two corridors
 * meet the lower level wins, so no bridge's foot is buried under the
 * other's.  @heights and @classic (nullable) are normalized,
 * LF_TERRAIN_HEIGHTMAP_DIM squared, rows north, and get the same target;
 * samples in @rect (nullable, tiles) are left alone.  @sample (nullable)
 * records each of this pixel's own bridges at its tile (its level and
 * the objects left out, lf_terrain_sample_add_bridge()), which
 * lf_wod_locations_get_ground() and the scene build read.  Returns the
 * bridges that changed a sample.
 */
guint
lf_wod_rivers_shape_bridges(
	LfWodRivers          *self,
	gint                  map_x,
	gint                  map_y,
	gfloat               *heights,
	gfloat               *classic,
	const LfTerrainRect  *rect,
	LfWodBridgePlanFunc   plan,
	gpointer              user_data,
	LfTerrainSample      *sample,
	LfWodLocations       *locations
);

G_END_DECLS

#endif /* LF_WOD_RIVERS_PRIVATE_H */
