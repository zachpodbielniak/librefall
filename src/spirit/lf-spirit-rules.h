/*
 * lf-spirit-rules.h - the rules of the WoW style death: spirit healers,
 * resurrection stones, the ghost's look and speed
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.6.  The pure part of #LfSpirit (no session): where the
 * spirit healers of the world stand (derived from the map's own
 * locations, deterministically), which one is the closest by travel
 * distance (the road network's route cost, else the documented
 * straight-line fallback), which resurrection stone of a dungeon is the
 * closest by walking path (the navigation mesh's path length, never the
 * straight line), and the ghost's grade and run speed.  See
 * docs/combat/death.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SPIRIT_RULES_H
#define LF_SPIRIT_RULES_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"
#include "look/lf-colour-grade.h"
#include "travel/lf-roads.h"

G_BEGIN_DECLS

/**
 * LF_SPIRIT_ROAD_CANDIDATES:
 *
 * How many of the healers nearest by straight line are routed over the
 * road network when the closest by travel is chosen (a route is an A*
 * over the world map; the nearest few decide it).
 */
#define LF_SPIRIT_ROAD_CANDIDATES (6)

/**
 * LF_SPIRIT_GHOST_SPEED_MULTIPLIER:
 *
 * The ghost's movement speed against the living's (WoW's ghost runs half
 * again as fast): every speed the motor works out (walk, run, sneak,
 * swim) is multiplied by it while the player is a ghost.
 */
#define LF_SPIRIT_GHOST_SPEED_MULTIPLIER (1.5)

/**
 * LF_SPIRIT_TOWN_REACH:
 *
 * The farthest (straight-line map pixels, a pixel is 819.2 m) a city,
 * hamlet or village lies from its nearest spirit healer: a settlement
 * farther from every healer gets one of its own (lf_spirit_healers_collect()).
 */
#define LF_SPIRIT_TOWN_REACH (2.0)

/**
 * LF_SPIRIT_WILD_REACH:
 *
 * The farthest (straight-line map pixels) any other location (a
 * dungeon, a farm, a tavern, a coven) lies from its nearest spirit
 * healer: a wayside healer stands at a location farther from every one.
 */
#define LF_SPIRIT_WILD_REACH (3.0)

/**
 * LF_SPIRIT_STONE_SPACING:
 *
 * The straight-line metres a checkpoint stone lies at least from every
 * stone of its space (a walk in a dungeon lights a new one that far on).
 */
#define LF_SPIRIT_STONE_SPACING (60.0)

/**
 * LfSpiritSiteKind:
 * @LF_SPIRIT_SITE_TEMPLE: a temple location of the map
 * @LF_SPIRIT_SITE_GRAVEYARD: a graveyard location of the map
 * @LF_SPIRIT_SITE_TOWN: the graveyard of a settlement (a city, hamlet or
 *   village) farther than %LF_SPIRIT_TOWN_REACH from every other healer
 * @LF_SPIRIT_SITE_WAYSIDE: a wayside graveyard at another location
 *   (a dungeon, a farm, a tavern) farther than %LF_SPIRIT_WILD_REACH from
 *   every other healer
 *
 * What a spirit healer stands at.  The nicks are scripted.
 */
typedef enum {
	LF_SPIRIT_SITE_TEMPLE = 0,
	LF_SPIRIT_SITE_GRAVEYARD,
	LF_SPIRIT_SITE_TOWN,
	LF_SPIRIT_SITE_WAYSIDE
} LfSpiritSiteKind;

GType lf_spirit_site_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPIRIT_SITE_KIND (lf_spirit_site_kind_get_type())

/**
 * LfSpiritHealer:
 * @region: the region index
 * @location: the location index in its region
 * @map_x: the world map pixel X
 * @map_y: the world map pixel Y
 * @name: (not nullable): the location's name
 * @kind: what it stands at
 *
 * One spirit healer.  Copy it with lf_spirit_healer_copy().
 */
typedef struct {
	gint             region;
	gint             location;
	gint             map_x;
	gint             map_y;
	gchar           *name;
	LfSpiritSiteKind kind;
} LfSpiritHealer;

GType lf_spirit_healer_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPIRIT_HEALER (lf_spirit_healer_get_type())

/**
 * lf_spirit_healer_copy:
 * @self: a healer
 *
 * Returns: (transfer full): a copy
 */
LfSpiritHealer *
lf_spirit_healer_copy(const LfSpiritHealer *self);

/**
 * lf_spirit_healer_free:
 * @self: (transfer full): a healer
 */
void
lf_spirit_healer_free(LfSpiritHealer *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSpiritHealer, lf_spirit_healer_free)

/**
 * lf_spirit_healers_place:
 * @locations: (array length=n): every location of the map, grouped by
 *   region in file order
 * @regions: (array length=n): the region index of each
 * @n: locations
 *
 * The placement of lf_spirit_healers_collect() over plain summaries
 * (the passes are described there).
 *
 * Returns: (transfer full) (element-type LfSpiritHealer): the healers
 */
GPtrArray *
lf_spirit_healers_place(
	const LfLocationSummary *locations,
	const gint              *regions,
	guint                    n
);

/**
 * lf_spirit_healers_collect:
 * @maps: the maps file
 * @error: return location for a #GError
 *
 * Places the spirit healers of the world.  Placement is data derived and
 * deterministic, in four passes over the regions and their locations in
 * file order:
 *
 * 1. every temple and every graveyard location holds a healer;
 * 2. every city, then every hamlet, then every village (the larger
 *    settlement first, so a cluster's healer stands in its largest
 *    town) farther than %LF_SPIRIT_TOWN_REACH map pixels from every
 *    healer placed so far gets one of its own (%LF_SPIRIT_SITE_TOWN);
 * 3. every other location farther than %LF_SPIRIT_WILD_REACH from every
 *    healer gets a wayside one (%LF_SPIRIT_SITE_WAYSIDE).
 *
 * So every settlement has a healer within %LF_SPIRIT_TOWN_REACH and
 * every location one within %LF_SPIRIT_WILD_REACH (test-arena2-spirit
 * measures it on the real map).  A world without locations has no
 * healer.  The same maps give the same healers in the same order.
 *
 * Returns: (transfer full) (element-type LfSpiritHealer) (nullable): the
 *   healers (an empty array for a world without locations), %NULL on a
 *   read error
 */
GPtrArray *
lf_spirit_healers_collect(
	LfMapsFile  *maps,
	GError     **error
);

/**
 * lf_spirit_healer_choose:
 * @healers: (element-type LfSpiritHealer): the healers
 * @roads: (nullable): the road network, %NULL for none
 * @map_x: the world map pixel the dead died at (or its location's)
 * @map_y: its Y
 * @out_distance: (out) (optional): the travel distance of the choice
 *   (the route's cost with roads, map pixels otherwise)
 * @out_by_road: (out) (optional): whether it was chosen by route
 *
 * The closest healer by travel distance.  With a road network, the
 * %LF_SPIRIT_ROAD_CANDIDATES healers nearest by straight line are routed
 * (lf_road_network_find_route(): roads and tracks are cheap, open ground
 * dear, water never crossed) and the cheapest route wins; a healer no
 * route reaches (water between) is passed over.  Without roads, or when
 * no candidate has a route, the straight-line map pixel distance decides
 * (the documented fallback).  Ties go to the earlier healer.
 *
 * Returns: (transfer none) (nullable): the healer, %NULL for none
 */
const LfSpiritHealer *
lf_spirit_healer_choose(
	GPtrArray     *healers,
	LfRoadNetwork *roads,
	gint           map_x,
	gint           map_y,
	gdouble       *out_distance,
	gboolean      *out_by_road
);

/**
 * LfSpiritPathFunc: (skip)
 * @from: (array fixed-size=3): where the ghost would walk from
 * @to: (array fixed-size=3): the stone
 * @user_data: the closure's data
 *
 * The walking distance between two points of a space.
 *
 * Returns: the length in metres, negative when @to cannot be reached
 */
typedef gdouble (*LfSpiritPathFunc)(
	const gfloat *from,
	const gfloat *to,
	gpointer      user_data
);

/**
 * lf_spirit_path_points_length:
 * @points: (array length=n_floats): path points, three floats each
 * @n_floats: the number of floats
 *
 * Returns: the length of the polyline through the points, in metres
 */
gdouble
lf_spirit_path_points_length(
	const gfloat *points,
	guint         n_floats
);

/**
 * lf_spirit_poly_mesh_path_length: (skip)
 * @mesh: a baked #LrgNavPolyMesh
 * @from: (array fixed-size=3): the start (feet)
 * @to: (array fixed-size=3): the goal
 *
 * The walking distance over the mesh: lrg_nav_poly_mesh_find_path()
 * with generous snapping extents, then the length of the straightened
 * path (an off-mesh link counts its own length).
 *
 * Returns: the length in metres, negative when there is no path
 */
gdouble
lf_spirit_poly_mesh_path_length(
	LrgNavPolyMesh *mesh,
	const gfloat   *from,
	const gfloat   *to
);

/**
 * lf_spirit_navigator_path_length:
 * @navigator: an #LfNavigator (the grid or the mesh of the space)
 * @from: (array fixed-size=3): the start
 * @to: (array fixed-size=3): the goal
 *
 * The same through the space's navigator, so a game run with
 * `ai.navigation` grid measures over the grid.
 *
 * Returns: the length in metres, negative when there is no path
 */
gdouble
lf_spirit_navigator_path_length(
	LfNavigator  *navigator,
	const gfloat *from,
	const gfloat *to
);

/**
 * lf_spirit_stone_choose:
 * @func: (scope call): the walking distance
 * @user_data: data for @func
 * @from: (array fixed-size=3): where the dead died
 * @stones: (array length=n_stones): stone positions, three floats each
 * @n_stones: how many stones
 * @out_length: (out) (optional): the walking distance of the choice
 *
 * The stone with the shortest walking path from @from, by @func, never
 * the straight line: a stone behind a wall is as far as the way round.
 * Stones @func cannot reach are passed over; when none can be reached
 * the straight-line nearest is returned as the documented fallback
 * (@out_length then negative).  Ties go to the earlier stone.
 *
 * Returns: the index of the stone, -1 without stones
 */
gint
lf_spirit_stone_choose(
	LfSpiritPathFunc  func,
	gpointer          user_data,
	const gfloat     *from,
	const gfloat     *stones,
	guint             n_stones,
	gdouble          *out_length
);

/**
 * lf_spirit_ghost_speed:
 * @speed: a living player's movement speed (engine units a second)
 *
 * Returns: the ghost's: @speed times %LF_SPIRIT_GHOST_SPEED_MULTIPLIER
 *   (0 for a negative or non-finite @speed)
 */
gdouble
lf_spirit_ghost_speed(gdouble speed);

/**
 * lf_spirit_ghostly_pixels:
 * @rgba: (array length=n_bytes): RGBA8 pixels, rewritten in place
 * @n_bytes: the buffer's size (4 a pixel)
 * @amount: how far, 0 (unchanged) .. 1 (wholly the spirit's light)
 *
 * The spirit healer's look from a figure of the player's own data: every
 * visible pixel becomes a pale, luminous blue-white of the same shape
 * (its lightness kept as the shading, lifted so even a dark robe glows),
 * mixed in by @amount (1 for the healer, less for a stone's glow);
 * transparent pixels stay transparent.  Pure: the presentation uploads
 * the result (lf_spirit_draw()).
 */
void
lf_spirit_ghostly_pixels(
	guint8  *rgba,
	gsize    n_bytes,
	gdouble  amount
);

/**
 * lf_spirit_apply_ghost_look:
 * @look: (inout): the grade of the 3D view
 *
 * The ghost's grade, layered on the player's own colour options (the M14
 * grading): nearly grey, a little darker and cooler.
 */
void
lf_spirit_apply_ghost_look(LfColourGrade *look);

G_END_DECLS

#endif /* LF_SPIRIT_RULES_H */
