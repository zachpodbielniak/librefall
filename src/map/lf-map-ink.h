/*
 * lf-map-ink.h - the hand-inked map sheets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAP_INK_H
#define LF_MAP_INK_H

#include <glib-object.h>

#include "automap/lf-automap.h"
#include "automap/lf-automap-geometry.h"
#include "map/lf-map-canvas.h"
#include "map/lf-map-floors.h"
#include "map/lf-map-model.h"
#include "world/lf-atmosphere.h"
#include "map/lf-map-transform.h"
#include "travel/lf-roads.h"

G_BEGIN_DECLS

/**
 * LfMapInk:
 * @LF_MAP_INK_PAPER: the parchment's base colour
 * @LF_MAP_INK_LINE: the pen: coasts, walls, outlines
 * @LF_MAP_INK_FADED: a faded pen: borders, other storeys
 * @LF_MAP_INK_SEA: the sea's wash
 * @LF_MAP_INK_LAND: the land's wash
 * @LF_MAP_INK_FLOOR: a floor plan's wash
 * @LF_MAP_INK_WATER: water inside a dungeon
 * @LF_MAP_INK_DOOR: a door
 * @LF_MAP_INK_PLAYER: the player's arrow
 * @LF_MAP_INK_QUEST: a quest marker
 * @LF_MAP_INK_PIN: a map pin
 * @LF_MAP_INK_NOTE: an automap note
 * @LF_MAP_INK_ENTRANCE: the entrance
 * @LF_MAP_INK_PLACE: a discovered place
 * @LF_MAP_INK_SELECTION: the selected place's ring
 * @LF_MAP_INK_ROAD: a road on the world and region sheets (M10 U10.5)
 * @LF_MAP_INK_TRACK: a track, drawn dashed (M10 U10.5)
 * @LF_MAP_INK_SEA_LANE: a sea lane between two port towns, drawn
 *   dashed over the sea (M15 U15.2)
 *
 * The inks of the map sheets (lf_map_ink_get_color()).
 */
typedef enum {
	LF_MAP_INK_PAPER,
	LF_MAP_INK_LINE,
	LF_MAP_INK_FADED,
	LF_MAP_INK_SEA,
	LF_MAP_INK_LAND,
	LF_MAP_INK_FLOOR,
	LF_MAP_INK_WATER,
	LF_MAP_INK_DOOR,
	LF_MAP_INK_PLAYER,
	LF_MAP_INK_QUEST,
	LF_MAP_INK_PIN,
	LF_MAP_INK_NOTE,
	LF_MAP_INK_ENTRANCE,
	LF_MAP_INK_PLACE,
	LF_MAP_INK_SELECTION,
	LF_MAP_INK_ROAD,
	LF_MAP_INK_TRACK,
	LF_MAP_INK_SEA_LANE
} LfMapInk;

GType lf_map_ink_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_INK (lf_map_ink_get_type())

/**
 * lf_map_ink_get_color:
 * @ink: an ink
 * @out_rgba: (out caller-allocates) (array fixed-size=4): its colour
 */
void
lf_map_ink_get_color(
	LfMapInk  ink,
	guint8   *out_rgba
);

/**
 * LfMapInkCamera:
 * @yaw: degrees the dungeon is turned about the vertical (0: north up)
 * @pitch: degrees the view is tilted down from the horizon (90: plan)
 * @pivot: the engine point at the sheet's centre
 * @scale: sheet pixels per metre
 * @slice_y: geometry above this height is cut away (the classic
 *   automap's slice above the player's head)
 *
 * The inked 3D map's view: an orthographic projection, as a draughtsman
 * draws a cutaway.  A plain value type.
 */
typedef struct {
	gfloat yaw;
	gfloat pitch;
	gfloat pivot[3];
	gfloat scale;
	gfloat slice_y;
} LfMapInkCamera;

/**
 * lf_map_ink_camera_project:
 * @camera: the view
 * @sheet_width: the sheet's width
 * @sheet_height: its height
 * @position: (array fixed-size=3): an engine point
 * @out_x: (out) (optional): its sheet X
 * @out_y: (out) (optional): its sheet Y
 * @out_depth: (out) (optional): its depth (smaller is nearer the eye)
 */
void
lf_map_ink_camera_project(
	const LfMapInkCamera *camera,
	gdouble               sheet_width,
	gdouble               sheet_height,
	const gfloat         *position,
	gdouble              *out_x,
	gdouble              *out_y,
	gdouble              *out_depth
);

/**
 * lf_map_ink_paint_world:
 * @canvas: the sheet
 * @transform: world map pixels to sheet pixels
 * @regions: (array length=n_pixels): region per map pixel, row-major,
 *   255 for water
 * @width: the grid's width
 * @height: the grid's height
 * @n_pixels: @width x @height
 * @highlight: a region drawn in full while the rest is faded, -1 for none
 *
 * The bay as a draughtsman would ink it from the political map: the sea
 * washed and rippled, the land washed, the coast a firm line where land
 * meets sea, the borders dashed where two regions meet.  The parchment
 * under it is left alone.
 */
void
lf_map_ink_paint_world(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	const guint8         *regions,
	guint                 width,
	guint                 height,
	gsize                 n_pixels,
	gint                  highlight
);

/**
 * lf_map_ink_paint_region_names: (skip)
 * @canvas: the sheet
 * @transform: world map pixels to sheet pixels
 * @regions: region per map pixel, @width x @height bytes (as
 *   lf_map_ink_paint_world())
 * @width: the grid's width
 * @height: the grid's height
 * @highlight: the only region lettered, -1 for every region
 *
 * G7: each region's name lettered in faded ink over its middle with a
 * stroke font of our own (A to Z, the apostrophe and the hyphen): about
 * four fifths of the region's width, so the names grow with the zoom and
 * the small regions' stay out until they are big enough to read.
 */
void
lf_map_ink_paint_region_names(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	const guint8         *regions,
	guint                 width,
	guint                 height,
	gint                  highlight
);

/**
 * lf_map_ink_place_glyph:
 * @location_type: a location type
 *
 * Returns: the glyph a place of that type is marked with
 */
LfMapGlyph
lf_map_ink_place_glyph(LfLocationType location_type);

/**
 * LF_MAP_INK_BAND_TOWNS:
 *
 * Sheet pixels per map pixel from which the towns, temples and great
 * dungeons are drawn as well as the cities.
 */
#define LF_MAP_INK_BAND_TOWNS (1.5)

/**
 * LF_MAP_INK_BAND_ALL:
 *
 * Sheet pixels per map pixel from which every place is drawn.
 */
#define LF_MAP_INK_BAND_ALL (3.0)

/**
 * lf_map_ink_place_band:
 * @location_type: a location type
 *
 * The zoom band a place appears from: 0 cities, 1 towns, villages,
 * hamlets, temples, labyrinths and keeps, 2 the rest.
 *
 * Returns: the band
 */
guint
lf_map_ink_place_band(LfLocationType location_type);

/**
 * lf_map_ink_band_for_scale:
 * @scale: sheet pixels per map pixel
 *
 * Returns: the highest band drawn at that scale (%LF_MAP_INK_BAND_TOWNS,
 *   %LF_MAP_INK_BAND_ALL)
 */
guint
lf_map_ink_band_for_scale(gdouble scale);

/**
 * lf_map_ink_paint_floor:
 * @canvas: the sheet
 * @transform: engine X / Z to sheet pixels
 * @plan: the floor plan
 * @floor: the storey to draw in full
 * @others: also draw the storey below faintly
 *
 * The 2D floor automap: the storey's cells washed, doors and water in
 * their inks, its walls (the outline) inked; with @others the storey
 * below shows through as a faded outline.
 */
void
lf_map_ink_paint_floor(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	LfMapFloorPlan       *plan,
	guint                 floor,
	gboolean              others
);

/**
 * lf_map_ink_paint_dungeon:
 * @canvas: the sheet
 * @geometry: the automap geometry
 * @automap: (nullable): only its revealed segments (when its current
 *   geometry is @geometry)
 * @camera: the view
 *
 * The inked 3D dungeon map: every revealed face below the slice, cut at
 * it, projected orthographically and depth-sorted per pixel; faces are
 * washed in paper tones by how they face the light (floors pale, walls
 * hatched), water and doors in their inks, and a second pass inks every
 * outline and crease where the depth or the face changes sharply, so the
 * level reads like a pen drawing of the classic 3D automap.
 *
 * Returns: the faces drawn
 */
guint
lf_map_ink_paint_dungeon(
	LfMapCanvas          *canvas,
	LfAutomapGeometry    *geometry,
	LfAutomap            *automap,
	const LfMapInkCamera *camera
);

/**
 * lf_map_ink_paint_town:
 * @canvas: the sheet
 * @transform: layout pixels to sheet pixels
 * @layout: (array length=n_bytes): the town's layout image
 *   (lf_exterior_automap_render(): RGBA, transparent where nothing is
 *   built)
 * @width: layout width
 * @height: layout height
 * @n_bytes: @width x @height x 4
 *
 * The town map inked: the streets left as paper, every building washed
 * in a sepia of its classic colour and outlined in ink.
 */
void
lf_map_ink_paint_town(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	const guint8         *layout,
	guint                 width,
	guint                 height,
	gsize                 n_bytes
);

/**
 * lf_map_ink_paint_marker:
 * @canvas: the sheet
 * @kind: what it marks
 * @x: sheet X
 * @y: sheet Y
 * @size: its height in pixels
 * @heading: the player's heading, degrees clockwise from up
 */
void
lf_map_ink_paint_marker(
	LfMapCanvas     *canvas,
	LfMapMarkerKind  kind,
	gdouble          x,
	gdouble          y,
	gdouble          size,
	gdouble          heading
);

/**
 * lf_map_ink_get_camera:
 * @model: the map
 * @sheet_width: the sheet's width
 * @sheet_height: its height
 * @out_camera: (out caller-allocates): the inked map's view
 *
 * The dungeon tab's inked view: the model's angles, the player (else the
 * level's middle) as pivot, the level's size fitted and times the tab's
 * zoom, cut 2 m above the player's feet.
 *
 * Returns: %FALSE without a dungeon
 */
gboolean
lf_map_ink_get_camera(
	LfMapModel     *model,
	gdouble         sheet_width,
	gdouble         sheet_height,
	LfMapInkCamera *out_camera
);

/**
 * lf_map_ink_paint_sea_lanes:
 * @canvas: the sheet
 * @transform: map pixels to the sheet
 * @segments: (element-type gdouble): four numbers a lane in map pixel
 *   coordinates (x0, y0, x1, y1), as lf_naval_get_lane_segments() gives
 *
 * The sea lanes (M15 U15.2) inked as dashed blue strokes; the world and
 * region tabs of lf_map_ink_paint_sheet() call it when their model has
 * lanes (lf_map_model_set_sea_lanes()).
 *
 * Returns: the lanes drawn
 */
guint
lf_map_ink_paint_sea_lanes(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	GArray               *segments
);

/**
 * lf_map_ink_paint_roads:
 * @canvas: the sheet
 * @transform: world map pixels to sheet pixels
 * @roads: the road and track network (M10 U10.2)
 *
 * The roads and tracks of @roads inked over the land: every edge between
 * two map pixels in view is a pen stroke from centre to centre, roads
 * solid and tracks dashed and thinner, both a little wider as the sheet
 * zooms in.  Tracks are left out below 1.5 sheet pixels a map pixel
 * (the whole bay), where only the roads read.  The world and region tabs of lf_map_ink_paint_sheet() call
 * it when their model has a network (lf_map_model_set_roads()).
 *
 * Returns: the edges drawn
 */
guint
lf_map_ink_paint_roads(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	LfRoadNetwork        *roads
);

/**
 * lf_map_ink_paint_weather:
 * @canvas: the sheet
 * @transform: the tab's map-pixel-to-sheet transform
 * @atmosphere: the weather fronts (M14 U14.2)
 * @season: the season
 * @day: the game day
 *
 * The weather map over the land: every sheet pixel samples the field
 * at its map pixel (lf_atmosphere_weather_from()) and blends a white
 * haze for cloud, blue for rain, violet for storms and pale cyan for
 * snow, clear sky untouched.  The world and region tabs of
 * lf_map_ink_paint_sheet() call it when their model has fronts
 * (lf_map_model_set_weather()).
 *
 * Returns: the sheet pixels painted
 */
guint
lf_map_ink_paint_weather(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	LfAtmosphere         *atmosphere,
	LfWorldSeason         season,
	gint64                day
);

/**
 * lf_map_ink_paint_sheet:
 * @model: the map
 * @tab: the tab to paint
 * @canvas: the sheet (its size is the sheet's)
 *
 * The whole sheet of a tab: the parchment, the tab's ink (the world or
 * the region from the regions, the discovered places that pass the
 * filter, the town's layout, the dungeon's floor plan or inked 3D map),
 * every marker the tab can place, the selection ring and a ruled frame.
 * The classic dungeon style paints the parchment and markers only (the
 * classic 3D render is the GPU's).
 *
 * Returns: the markers drawn
 */
guint
lf_map_ink_paint_sheet(
	LfMapModel  *model,
	LfMapTab     tab,
	LfMapCanvas *canvas
);

G_END_DECLS

#endif /* LF_MAP_INK_H */
