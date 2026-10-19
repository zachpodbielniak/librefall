/*
 * lf-map-model.h - the one map: tabs, places, markers and views
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAP_MODEL_H
#define LF_MAP_MODEL_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-maps-file.h"
#include "travel/lf-travel.h"
#include "travel/lf-roads.h"
#include "automap/lf-automap.h"
#include "automap/lf-exterior-automap.h"
#include "map/lf-map-transform.h"
#include "world/lf-atmosphere.h"
#include "map/lf-map-floors.h"

G_BEGIN_DECLS

/**
 * LF_MAP_ZOOM_MAX:
 *
 * The closest a tab zooms in, as a multiple of the zoom that shows its
 * whole extent.
 */
#define LF_MAP_ZOOM_MAX (16.0)

/**
 * LF_MAP_N_TABS:
 *
 * The number of #LfMapTab values.
 */
#define LF_MAP_N_TABS (4)

/**
 * LfMapTab:
 * @LF_MAP_TAB_WORLD: the whole Iliac Bay, every region
 * @LF_MAP_TAB_REGION: one region, its discovered places
 * @LF_MAP_TAB_TOWN: the streets and buildings of the town the player
 *   stands in
 * @LF_MAP_TAB_DUNGEON: the plan of the dungeon or building the player is
 *   in (classic 3D, 2D floors or the inked 3D map)
 *
 * The tabs of the one map window and the held map.  Value nicks
 * ("world", "region", "town", "dungeon") are the names scripts use.
 */
typedef enum {
	LF_MAP_TAB_WORLD,
	LF_MAP_TAB_REGION,
	LF_MAP_TAB_TOWN,
	LF_MAP_TAB_DUNGEON
} LfMapTab;

GType lf_map_tab_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_TAB (lf_map_tab_get_type())

/**
 * LfMapContext:
 * @LF_MAP_CONTEXT_WILDERNESS: outside, away from any town
 * @LF_MAP_CONTEXT_TOWN: outside, in a location's map pixel
 * @LF_MAP_CONTEXT_BUILDING: inside a building
 * @LF_MAP_CONTEXT_DUNGEON: inside a dungeon
 *
 * Where the map is opened from; it decides the tabs offered
 * (lf_map_context_get_tabs()).  Derived from the world's space, never
 * declared by a caller.
 */
typedef enum {
	LF_MAP_CONTEXT_WILDERNESS,
	LF_MAP_CONTEXT_TOWN,
	LF_MAP_CONTEXT_BUILDING,
	LF_MAP_CONTEXT_DUNGEON
} LfMapContext;

GType lf_map_context_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_CONTEXT (lf_map_context_get_type())

/**
 * LfMapWindowStyle:
 * @LF_MAP_WINDOW_STYLE_CLASSIC: the classic travel map, town map and
 *   automap windows on their own keys (the default)
 * @LF_MAP_WINDOW_STYLE_UNIFIED: one map window with world, region, town
 *   and dungeon tabs on both keys
 *
 * The `ui.map-window` option.
 */
typedef enum {
	LF_MAP_WINDOW_STYLE_CLASSIC,
	LF_MAP_WINDOW_STYLE_UNIFIED
} LfMapWindowStyle;

GType lf_map_window_style_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_WINDOW_STYLE (lf_map_window_style_get_type())

/**
 * LfDungeonMapStyle:
 * @LF_DUNGEON_MAP_STYLE_CLASSIC: the classic automap's 3D render
 * @LF_DUNGEON_MAP_STYLE_FLOOR: the 2D floor plan, one storey at a time
 * @LF_DUNGEON_MAP_STYLE_INKED: the 3D geometry inked by hand on
 *   parchment
 *
 * How the dungeon tab draws (`ui.dungeon-map`).
 */
typedef enum {
	LF_DUNGEON_MAP_STYLE_CLASSIC,
	LF_DUNGEON_MAP_STYLE_FLOOR,
	LF_DUNGEON_MAP_STYLE_INKED
} LfDungeonMapStyle;

GType lf_dungeon_map_style_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DUNGEON_MAP_STYLE (lf_dungeon_map_style_get_type())

/**
 * LfMapPlaceFilter:
 * @LF_MAP_PLACE_NONE: no place
 * @LF_MAP_PLACE_TOWNS: cities, towns, villages and hamlets
 * @LF_MAP_PLACE_TAVERNS: lone taverns
 * @LF_MAP_PLACE_TEMPLES: temples and cult shrines
 * @LF_MAP_PLACE_HOMES: farms and homes
 * @LF_MAP_PLACE_DUNGEONS: labyrinths, keeps and ruins
 * @LF_MAP_PLACE_GRAVEYARDS: graveyards
 * @LF_MAP_PLACE_COVENS: covens
 * @LF_MAP_PLACE_ALL: every kind
 * @LF_MAP_PLACE_PORTS: G7: not a kind but a narrowing: with it only port
 *   towns (MAPS.BSA's port flag, lf_location_is_port_town()) show, the
 *   classic travel map's ports filter
 *
 * The kinds of discovered places the world and region tabs show.  Flag
 * nicks ("towns", "taverns", ...) are the names scripts use.
 */
typedef enum {
	LF_MAP_PLACE_NONE = 0,
	LF_MAP_PLACE_TOWNS = 1 << 0,
	LF_MAP_PLACE_TAVERNS = 1 << 1,
	LF_MAP_PLACE_TEMPLES = 1 << 2,
	LF_MAP_PLACE_HOMES = 1 << 3,
	LF_MAP_PLACE_DUNGEONS = 1 << 4,
	LF_MAP_PLACE_GRAVEYARDS = 1 << 5,
	LF_MAP_PLACE_COVENS = 1 << 6,
	LF_MAP_PLACE_ALL = 0x7f,
	LF_MAP_PLACE_PORTS = 1 << 7
} LfMapPlaceFilter;

GType lf_map_place_filter_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_PLACE_FILTER (lf_map_place_filter_get_type())

/**
 * LfMapMarkerKind:
 * @LF_MAP_MARKER_PLAYER: the player
 * @LF_MAP_MARKER_QUEST: a tracked quest's site or target (M8 guidance)
 * @LF_MAP_MARKER_PIN: a personal map waypoint (M8 map pins)
 * @LF_MAP_MARKER_NOTE: an automap note
 * @LF_MAP_MARKER_ENTRANCE: the dungeon's entrance
 * @LF_MAP_MARKER_CUSTOM: a marker a mod or script added
 * @LF_MAP_MARKER_PARTY: a member of the player's online party or raid
 *   group (M16, U16.3)
 *
 * What a #LfMapMarker marks; picks its glyph.  Value nicks ("player",
 * "quest", ...) are the names scripts use.
 */
typedef enum {
	LF_MAP_MARKER_PLAYER,
	LF_MAP_MARKER_QUEST,
	LF_MAP_MARKER_PIN,
	LF_MAP_MARKER_NOTE,
	LF_MAP_MARKER_ENTRANCE,
	LF_MAP_MARKER_CUSTOM,
	LF_MAP_MARKER_PARTY
} LfMapMarkerKind;

GType lf_map_marker_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_MARKER_KIND (lf_map_marker_kind_get_type())

/**
 * LfMapPlace:
 * @name: the location's name
 * @region: its region
 * @index: its index in the region
 * @map_x: its map pixel X
 * @map_y: its map pixel Y
 * @location_type: what it is
 * @discovered: the player knows it (lf_travel_is_discovered())
 * @port: a port town; read from the location's record the first time the
 *   ports filter needs it (lf_map_model_load_places()), as given by
 *   lf_map_model_set_places()
 *
 * One location of the world as the world and region tabs list it.  A
 * plain value type held by the model.
 */
typedef struct {
	gchar          *name;
	gint            region;
	gint            index;
	gint            map_x;
	gint            map_y;
	LfLocationType  location_type;
	gboolean        discovered;
	gboolean        port;
} LfMapPlace;

/**
 * LfMapMarker:
 * @kind: what it marks
 * @id: the id its source gives it (pin id, note id, quest uid), 0 for none
 * @label: (nullable): its words
 * @has_map_point: @map_x / @map_y are set (the world and region tabs)
 * @map_x: world map X, fractional map pixels (a pixel's centre is +0.5)
 * @map_y: world map Y
 * @space: (nullable): the space key (lf_world_get_space_key()) of
 *   @position; "exterior" for the overworld
 * @has_position: @position is set (the town and dungeon tabs)
 * @position: engine position in @space
 * @heading: degrees clockwise from north (the player's arrow), else 0
 *
 * One thing marked on every tab that can place it.  A reference-counted
 * boxed type.
 */
typedef struct {
	/*< private >*/
	gint             ref_count;
	/*< public >*/
	LfMapMarkerKind  kind;
	guint64          id;
	gchar           *label;
	gboolean         has_map_point;
	gdouble          map_x;
	gdouble          map_y;
	gchar           *space;
	gboolean         has_position;
	gfloat           position[3];
	gfloat           heading;
} LfMapMarker;

GType lf_map_marker_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_MARKER (lf_map_marker_get_type())

/**
 * lf_map_marker_new:
 * @kind: what it marks
 * @label: (nullable): its words
 *
 * Returns: (transfer full): a marker placed nowhere yet
 */
LfMapMarker *
lf_map_marker_new(
	LfMapMarkerKind  kind,
	const gchar     *label
);

/**
 * lf_map_marker_set_map_point:
 * @self: a marker
 * @map_x: world map X
 * @map_y: world map Y
 */
void
lf_map_marker_set_map_point(
	LfMapMarker *self,
	gdouble      map_x,
	gdouble      map_y
);

/**
 * lf_map_marker_set_position:
 * @self: a marker
 * @space: (nullable): the space key
 * @position: (array fixed-size=3): engine position
 */
void
lf_map_marker_set_position(
	LfMapMarker  *self,
	const gchar  *space,
	const gfloat *position
);

/**
 * lf_map_marker_ref:
 * @self: a marker
 *
 * Returns: (transfer full): @self
 */
LfMapMarker *
lf_map_marker_ref(LfMapMarker *self);

/**
 * lf_map_marker_unref:
 * @self: (transfer full): a marker
 */
void
lf_map_marker_unref(LfMapMarker *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMapMarker, lf_map_marker_unref)

/* --- contexts and tabs --- */

/**
 * lf_map_context_from_space:
 * @space: the world's space
 * @in_location: outside, whether the player's map pixel has a location
 *
 * Inside is inside: a dungeon is the dungeon's, a building the
 * building's; outside, a location's pixel is a town, the rest
 * wilderness.
 *
 * Returns: the context
 */
LfMapContext
lf_map_context_from_space(
	LfSpace  space,
	gboolean in_location
);

/**
 * lf_map_context_get_tabs:
 * @context: a context
 *
 * The tabs a context offers, as bits `1 << LfMapTab`: a dungeon and a
 * building offer their own plan only, a town its streets, its region
 * and the world, the wilderness the region and the world.
 *
 * Returns: the tab bits
 */
guint
lf_map_context_get_tabs(LfMapContext context);

/**
 * lf_map_context_offers_tab:
 * @context: a context
 * @tab: a tab
 *
 * Returns: %TRUE when @tab can be shown from @context
 */
gboolean
lf_map_context_offers_tab(
	LfMapContext context,
	LfMapTab     tab
);

/**
 * lf_map_context_default_tab:
 * @context: a context
 *
 * Returns: the tab the map opens on: the closest one offered (dungeon,
 *   else town, else region)
 */
LfMapTab
lf_map_context_default_tab(LfMapContext context);

/**
 * lf_map_context_open_on:
 * @context: a context
 * @wanted: the tab asked for, or -1
 *
 * The travel key asks for the world, a quest for the town: honoured
 * when the context offers it, else the default tab.
 *
 * Returns: the tab to open on
 */
LfMapTab
lf_map_context_open_on(
	LfMapContext context,
	gint         wanted
);

/* --- place filters --- */

/**
 * lf_map_place_filter_for_type:
 * @location_type: a location type
 *
 * Returns: the filter flag a location of that type belongs to,
 *   %LF_MAP_PLACE_NONE for none (the player's ships)
 */
LfMapPlaceFilter
lf_map_place_filter_for_type(LfLocationType location_type);

/**
 * lf_map_place_filter_accepts:
 * @filter: the shown kinds
 * @location_type: a location type
 *
 * Returns: %TRUE when a place of that type shows under @filter
 */
gboolean
lf_map_place_filter_accepts(
	LfMapPlaceFilter filter,
	LfLocationType   location_type
);

/* --- the model --- */

#define LF_TYPE_MAP_MODEL (lf_map_model_get_type())

G_DECLARE_FINAL_TYPE(LfMapModel, lf_map_model, LF, MAP_MODEL, GObject)

/**
 * LfMapMarkerSourceFunc:
 * @model: the model being refreshed
 * @session: the session it reads
 * @user_data: the source's data
 *
 * A source of markers (lf_map_model_add_source()): called on every
 * refresh after the built-in sources, it adds its markers with
 * lf_map_model_add_marker().
 */
typedef void (*LfMapMarkerSourceFunc) (LfMapModel *model,
                                       LfSession *session,
                                       gpointer   user_data);

/**
 * LfMapModel:
 *
 * What every tab of the one map shows, independent of drawing: the
 * context and its tabs, the current tab, the place filter, the world's
 * places and regions (world map pixels), the town (its layout) and the
 * dungeon (its automap geometry and floor plan), the player, the
 * markers of every source (the player, the M8 quest marks, automap
 * notes and the entrance, the M8 map pins and any source added with
 * lf_map_model_add_source()), and one view (centre and zoom) per tab.
 *
 * The session's model (lf_map_model_attach()) is shared by the map
 * window, the held map and `lf.map.*`; lf_map_model_refresh() reads the
 * session.  Painting is lf_map_ink_paint_sheet().  Headless: no GPU.
 *
 * Signals: #LfMapModel::changed.
 */

/**
 * lf_map_model_new:
 *
 * Returns: (transfer full): a model in the wilderness on the region tab,
 *   every place kind shown, nothing loaded
 */
LfMapModel *
lf_map_model_new(void);

/**
 * lf_map_model_attach:
 * @session: a session
 *
 * The session's model, created on first use and kept as its object
 * data.
 *
 * Returns: (transfer none): the model
 */
LfMapModel *
lf_map_model_attach(LfSession *session);

/**
 * lf_map_model_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the model lf_map_model_attach()
 *   made, or %NULL
 */
LfMapModel *
lf_map_model_get_for_session(LfSession *session);

/**
 * lf_map_model_get_serial:
 * @self: an #LfMapModel
 *
 * Returns: a number that changes whenever anything shown changes
 */
guint
lf_map_model_get_serial(LfMapModel *self);

/* tabs */

/**
 * lf_map_model_set_context:
 * @self: an #LfMapModel
 * @context: where the map is opened from
 *
 * A tab the new context does not offer gives way to its default tab.
 */
void
lf_map_model_set_context(
	LfMapModel   *self,
	LfMapContext  context
);

/**
 * lf_map_model_get_context:
 * @self: an #LfMapModel
 *
 * Returns: the context
 */
LfMapContext
lf_map_model_get_context(LfMapModel *self);

/**
 * lf_map_model_get_tab:
 * @self: an #LfMapModel
 *
 * Returns: the tab shown
 */
LfMapTab
lf_map_model_get_tab(LfMapModel *self);

/**
 * lf_map_model_set_tab:
 * @self: an #LfMapModel
 * @tab: a tab
 *
 * Returns: %FALSE (nothing changed) when the context does not offer @tab
 */
gboolean
lf_map_model_set_tab(
	LfMapModel *self,
	LfMapTab    tab
);

/**
 * lf_map_model_cycle_tab:
 * @self: an #LfMapModel
 * @step: 1 for the next offered tab, -1 for the previous one
 *
 * Returns: the tab now shown
 */
LfMapTab
lf_map_model_cycle_tab(
	LfMapModel *self,
	gint        step
);

/**
 * lf_map_model_get_tabs:
 * @self: an #LfMapModel
 *
 * Returns: the tabs offered, as lf_map_context_get_tabs() bits
 */
guint
lf_map_model_get_tabs(LfMapModel *self);

/* filters and places */

/**
 * lf_map_model_get_filter:
 * @self: an #LfMapModel
 *
 * Returns: the place kinds shown
 */
LfMapPlaceFilter
lf_map_model_get_filter(LfMapModel *self);

/**
 * lf_map_model_set_filter:
 * @self: an #LfMapModel
 * @filter: the place kinds to show and %LF_MAP_PLACE_PORTS (other bits
 *   dropped)
 */
void
lf_map_model_set_filter(
	LfMapModel       *self,
	LfMapPlaceFilter  filter
);

/**
 * lf_map_model_toggle_filter:
 * @self: an #LfMapModel
 * @kinds: the kinds to flip
 *
 * Returns: the filter now
 */
LfMapPlaceFilter
lf_map_model_toggle_filter(
	LfMapModel       *self,
	LfMapPlaceFilter  kinds
);

/**
 * lf_map_model_set_places:
 * @self: an #LfMapModel
 * @places: (array length=n_places) (nullable): the places (copied)
 * @n_places: how many
 *
 * Replaces the place list (tests, tools; lf_map_model_load_places() reads
 * MAPS.BSA).
 */
void
lf_map_model_set_places(
	LfMapModel       *self,
	const LfMapPlace *places,
	guint             n_places
);

/**
 * lf_map_model_load_places:
 * @self: an #LfMapModel
 * @maps: the world's maps
 * @travel: (nullable): the discovered set; %NULL shows only places MAPS.BSA
 *   marks discovered
 *
 * Every location of every region (read once per @maps); the discovered
 * flags are reread on every call.
 *
 * Returns: the number of places
 */
guint
lf_map_model_load_places(
	LfMapModel *self,
	LfMapsFile *maps,
	LfTravel   *travel
);

/**
 * lf_map_model_get_places:
 * @self: an #LfMapModel
 * @n_places: (out): how many
 *
 * Returns: (transfer none) (array length=n_places) (nullable): the places
 */
const LfMapPlace *
lf_map_model_get_places(
	LfMapModel *self,
	guint      *n_places
);

/**
 * lf_map_model_place_shown:
 * @self: an #LfMapModel
 * @index: a place index
 * @region: the region tab's region, or -1 for the world
 *
 * Returns: %TRUE when the place is discovered, passes the filter and
 *   (with @region) lies in that region
 */
gboolean
lf_map_model_place_shown(
	LfMapModel *self,
	guint       index,
	gint        region
);

/**
 * lf_map_model_count_shown:
 * @self: an #LfMapModel
 * @tab: the world or region tab
 *
 * Returns: the places that tab shows
 */
guint
lf_map_model_count_shown(
	LfMapModel *self,
	LfMapTab    tab
);

/**
 * lf_map_model_place_at:
 * @self: an #LfMapModel
 * @tab: the world or region tab
 * @transform: that tab's transform
 * @sheet_x: a sheet point
 * @sheet_y: its Y
 * @radius: sheet pixels a place may lie from the point
 *
 * Returns: the nearest shown place within @radius, or -1
 */
gint
lf_map_model_place_at(
	LfMapModel           *self,
	LfMapTab              tab,
	const LfMapTransform *transform,
	gdouble               sheet_x,
	gdouble               sheet_y,
	gdouble               radius
);

/**
 * lf_map_model_find_place:
 * @self: an #LfMapModel
 * @name: a location name (case-insensitive)
 *
 * Returns: the first place of that name, or -1
 */
gint
lf_map_model_find_place(
	LfMapModel  *self,
	const gchar *name
);

/**
 * lf_map_model_set_selected:
 * @self: an #LfMapModel
 * @index: a place, or -1 for none (an index out of range is none)
 */
void
lf_map_model_set_selected(
	LfMapModel *self,
	gint        index
);

/**
 * lf_map_model_get_selected:
 * @self: an #LfMapModel
 *
 * Returns: the selected place, or -1
 */
gint
lf_map_model_get_selected(LfMapModel *self);

/* regions */

/**
 * lf_map_model_set_regions:
 * @self: an #LfMapModel
 * @regions: (array length=n_pixels) (nullable): region per map pixel,
 *   row-major, 255 for water; %NULL forgets them
 * @width: grid width
 * @height: grid height
 * @n_pixels: @width x @height
 */
void
lf_map_model_set_regions(
	LfMapModel   *self,
	const guint8 *regions,
	guint         width,
	guint         height,
	gsize         n_pixels
);

/**
 * lf_map_model_load_regions:
 * @self: an #LfMapModel
 * @maps: the world's maps (POLITIC.PAK attached)
 *
 * The region of every world map pixel (once per @maps).
 *
 * Returns: %FALSE without POLITIC.PAK (every pixel water)
 */
gboolean
lf_map_model_load_regions(
	LfMapModel *self,
	LfMapsFile *maps
);

/**
 * lf_map_model_get_regions:
 * @self: an #LfMapModel
 * @out_width: (out): the grid's width, 0 without regions
 * @out_height: (out): its height
 *
 * Returns: (transfer none) (nullable): the region per map pixel,
 *   row-major, 255 for water
 */
const guint8 *
lf_map_model_get_regions(
	LfMapModel *self,
	guint      *out_width,
	guint      *out_height
);

/**
 * lf_map_model_set_roads:
 * @self: an #LfMapModel
 * @roads: (nullable): the road and track network (M10 U10.2), %NULL for none
 *
 * The network the world and region tabs ink over the land
 * (lf_map_ink_paint_roads()).  lf_map_model_refresh() takes the
 * session's (lf_journey_get_roads()) when one has been built, so the
 * roads show while =travel.roads= is on.  Emits #LfMapModel::changed
 * when the network changes.
 */
void
lf_map_model_set_roads(
	LfMapModel    *self,
	LfRoadNetwork *roads
);

/**
 * lf_map_model_get_roads:
 * @self: an #LfMapModel
 *
 * Returns: (transfer none) (nullable): the network the world and region
 *   tabs draw
 */
LfRoadNetwork *
lf_map_model_get_roads(LfMapModel *self);

/**
 * lf_map_model_set_weather:
 * @self: an #LfMapModel
 * @atmosphere: (nullable): the weather fronts (M14 U14.2), %NULL for none
 * @season: the season the map reads them in
 * @day: the game day (its wind)
 *
 * The world and region tabs paint the fronts over the land
 * (lf_map_ink_paint_weather()).  lf_map_model_refresh() takes the
 * session's while `weather.fronts` is on.  Emits #LfMapModel::changed
 * when the atmosphere or its field changed (the field steps every game
 * hour).
 */
void
lf_map_model_set_weather(
	LfMapModel    *self,
	LfAtmosphere  *atmosphere,
	LfWorldSeason  season,
	gint64         day
);

/**
 * lf_map_model_get_weather:
 * @self: an #LfMapModel
 * @out_season: (out) (optional): the season it was set with
 * @out_day: (out) (optional): the day it was set with
 *
 * Returns: (transfer none) (nullable): the fronts the world tabs paint
 */
LfAtmosphere *
lf_map_model_get_weather(
	LfMapModel    *self,
	LfWorldSeason *out_season,
	gint64        *out_day
);

/**
 * lf_map_model_set_sea_lanes:
 * @self: an #LfMapModel
 * @segments: (nullable) (element-type gdouble): four numbers a lane in
 *   map pixel coordinates (x0, y0, x1, y1), %NULL for none
 *
 * The sea lanes (M15 U15.2) the world and region tabs ink.
 * lf_map_model_refresh() takes the session's (lf_naval_get_lane_segments())
 * while =sea.lanes= is on.  Emits #LfMapModel::changed when they change.
 */
void
lf_map_model_set_sea_lanes(
	LfMapModel *self,
	GArray     *segments
);

/**
 * lf_map_model_get_sea_lanes:
 * @self: an #LfMapModel
 *
 * Returns: (transfer none) (nullable) (element-type gdouble): the lanes'
 *   segments the sheets draw
 */
GArray *
lf_map_model_get_sea_lanes(LfMapModel *self);

/**
 * lf_map_model_region_at:
 * @self: an #LfMapModel
 * @map_x: map pixel X
 * @map_y: map pixel Y
 *
 * Returns: the region of the pixel, -1 for water, off the map or without
 *   regions
 */
gint
lf_map_model_region_at(
	LfMapModel *self,
	gint        map_x,
	gint        map_y
);

/**
 * lf_map_model_get_region_bounds:
 * @self: an #LfMapModel
 * @region: a region
 * @out_rect: (out caller-allocates) (array fixed-size=4): x, y, width,
 *   height in map pixels
 *
 * Returns: %FALSE when no pixel is of @region
 */
gboolean
lf_map_model_get_region_bounds(
	LfMapModel *self,
	gint        region,
	gdouble    *out_rect
);

/**
 * lf_map_model_set_region:
 * @self: an #LfMapModel
 * @region: the region tab's region, -1 for the player's
 */
void
lf_map_model_set_region(
	LfMapModel *self,
	gint        region
);

/**
 * lf_map_model_get_region:
 * @self: an #LfMapModel
 *
 * Returns: the region the region tab shows (the chosen one, else the
 *   player's), -1 without
 */
gint
lf_map_model_get_region(LfMapModel *self);

/* the player, the town and the dungeon */

/**
 * lf_map_model_set_player:
 * @self: an #LfMapModel
 * @map_x: the player's map pixel X, -1 when unknown
 * @map_y: its Y
 * @space: (nullable): the space key
 * @position: (array fixed-size=3) (nullable): engine feet position
 * @heading: degrees clockwise from north
 *
 * Also replaces the player marker.
 */
void
lf_map_model_set_player(
	LfMapModel   *self,
	gint          map_x,
	gint          map_y,
	const gchar  *space,
	const gfloat *position,
	gfloat        heading
);

/**
 * lf_map_model_get_player:
 * @self: an #LfMapModel
 * @out_map_x: (out) (optional): map pixel X
 * @out_map_y: (out) (optional): map pixel Y
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   engine feet position
 *
 * Returns: %TRUE when the player's map pixel is known
 */
gboolean
lf_map_model_get_player(
	LfMapModel *self,
	gint       *out_map_x,
	gint       *out_map_y,
	gfloat     *out_position
);

/**
 * lf_map_model_get_space:
 * @self: an #LfMapModel
 *
 * Returns: (nullable): the player's space key
 */
const gchar *
lf_map_model_get_space(LfMapModel *self);

/**
 * lf_map_model_set_town:
 * @self: an #LfMapModel
 * @town: (nullable): the town's layout, %NULL for none
 * @origin: (array fixed-size=3) (nullable): engine position of its origin
 * @map_x: its map pixel X
 * @map_y: its map pixel Y
 */
void
lf_map_model_set_town(
	LfMapModel        *self,
	LfExteriorAutomap *town,
	const gfloat      *origin,
	gint               map_x,
	gint               map_y
);

/**
 * lf_map_model_get_town:
 * @self: an #LfMapModel
 *
 * Returns: (transfer none) (nullable): the town's layout
 */
LfExteriorAutomap *
lf_map_model_get_town(LfMapModel *self);

/**
 * lf_map_model_set_dungeon:
 * @self: an #LfMapModel
 * @geometry: (nullable): the space's automap geometry, %NULL for none
 * @automap: (nullable): its discovery (only revealed segments drawn)
 * @map_x: the space's map pixel X
 * @map_y: its Y
 */
void
lf_map_model_set_dungeon(
	LfMapModel        *self,
	LfAutomapGeometry *geometry,
	LfAutomap         *automap,
	gint               map_x,
	gint               map_y
);

/**
 * lf_map_model_get_geometry:
 * @self: an #LfMapModel
 *
 * Returns: (transfer none) (nullable): the dungeon's geometry
 */
LfAutomapGeometry *
lf_map_model_get_geometry(LfMapModel *self);

/**
 * lf_map_model_get_automap:
 * @self: an #LfMapModel
 *
 * Returns: (transfer none) (nullable): the dungeon's discovery
 */
LfAutomap *
lf_map_model_get_automap(LfMapModel *self);

/**
 * lf_map_model_get_floor_plan:
 * @self: an #LfMapModel
 *
 * The dungeon's floor plan, rebuilt when the revealed faces changed.
 *
 * Returns: (transfer none) (nullable): the plan, %NULL without a dungeon
 */
LfMapFloorPlan *
lf_map_model_get_floor_plan(LfMapModel *self);

/**
 * lf_map_model_get_dungeon_style:
 * @self: an #LfMapModel
 *
 * Returns: how the dungeon tab draws
 */
LfDungeonMapStyle
lf_map_model_get_dungeon_style(LfMapModel *self);

/**
 * lf_map_model_set_dungeon_style:
 * @self: an #LfMapModel
 * @style: how the dungeon tab draws
 */
void
lf_map_model_set_dungeon_style(
	LfMapModel        *self,
	LfDungeonMapStyle  style
);

/**
 * lf_map_model_get_floor:
 * @self: an #LfMapModel
 *
 * Returns: the storey the floor plan shows: the chosen one, else the
 *   player's; -1 without storeys
 */
gint
lf_map_model_get_floor(LfMapModel *self);

/**
 * lf_map_model_set_floor:
 * @self: an #LfMapModel
 * @floor: a storey, or -1 to follow the player (clamped to the storeys)
 */
void
lf_map_model_set_floor(
	LfMapModel *self,
	gint        floor
);

/**
 * lf_map_model_step_floor:
 * @self: an #LfMapModel
 * @step: +1 up a storey, -1 down
 *
 * Returns: the storey now shown, -1 without storeys
 */
gint
lf_map_model_step_floor(
	LfMapModel *self,
	gint        step
);

/**
 * lf_map_model_get_ink_angles:
 * @self: an #LfMapModel
 * @out_yaw: (out) (optional): degrees the inked map is turned
 * @out_pitch: (out) (optional): degrees it is tilted from the plan view
 */
void
lf_map_model_get_ink_angles(
	LfMapModel *self,
	gfloat     *out_yaw,
	gfloat     *out_pitch
);

/**
 * lf_map_model_turn_ink:
 * @self: an #LfMapModel
 * @yaw: degrees to turn
 * @pitch: degrees to tilt (kept between 10 and 90)
 */
void
lf_map_model_turn_ink(
	LfMapModel *self,
	gfloat      yaw,
	gfloat      pitch
);

/* markers */

/**
 * lf_map_model_clear_markers:
 * @self: an #LfMapModel
 *
 * Drops every marker but the player's.
 */
void
lf_map_model_clear_markers(LfMapModel *self);

/**
 * lf_map_model_add_marker:
 * @self: an #LfMapModel
 * @marker: a marker (a reference is taken)
 */
void
lf_map_model_add_marker(
	LfMapModel  *self,
	LfMapMarker *marker
);

/**
 * lf_map_model_get_markers:
 * @self: an #LfMapModel
 *
 * Returns: (transfer none) (element-type LfMapMarker): every marker, the
 *   player's first when known
 */
GPtrArray *
lf_map_model_get_markers(LfMapModel *self);

/**
 * lf_map_model_count_markers:
 * @self: an #LfMapModel
 * @kind: a kind, or -1 for all
 * @tab: a tab, or -1 for anywhere
 *
 * Returns: the markers of @kind that @tab can place
 */
guint
lf_map_model_count_markers(
	LfMapModel *self,
	gint        kind,
	gint        tab
);

/**
 * lf_map_model_add_source:
 * @self: an #LfMapModel
 * @name: the source's name (a source of the same name is replaced)
 * @func: the source
 * @user_data: its data
 * @destroy: (nullable): frees @user_data
 */
void
lf_map_model_add_source(
	LfMapModel            *self,
	const gchar           *name,
	LfMapMarkerSourceFunc  func,
	gpointer               user_data,
	GDestroyNotify         destroy
);

/**
 * lf_map_model_remove_source:
 * @self: an #LfMapModel
 * @name: a source's name
 *
 * Returns: %TRUE when it was there
 */
gboolean
lf_map_model_remove_source(
	LfMapModel  *self,
	const gchar *name
);

/* planes and views */

/**
 * lf_map_model_marker_point:
 * @self: an #LfMapModel
 * @marker: a marker
 * @tab: a tab
 * @out_x: (out) (optional): the point in the tab's plane
 * @out_y: (out) (optional): its Y
 *
 * The world and region tabs place a marker with a map point; the town
 * tab one in the overworld ("exterior") through its layout; the dungeon
 * tab one in the player's own space (engine X and Z).
 *
 * Returns: %FALSE when @tab cannot place @marker
 */
gboolean
lf_map_model_marker_point(
	LfMapModel        *self,
	const LfMapMarker *marker,
	LfMapTab           tab,
	gdouble           *out_x,
	gdouble           *out_y
);

/**
 * lf_map_model_convert:
 * @self: an #LfMapModel
 * @from: the tab of the point
 * @x: a point in @from's plane
 * @y: its Y
 * @to: the tab wanted
 * @out_x: (out) (optional): the point in @to's plane
 * @out_y: (out) (optional): its Y
 *
 * The same place on another tab: the world and region tabs share map
 * pixels; a town layout point is its fraction of the town's map pixel
 * (512 layout pixels a map pixel); a dungeon point is its space's map
 * pixel centre; a map point inside the town's pixel is a layout point.
 *
 * Returns: %FALSE when @to cannot show that place
 */
gboolean
lf_map_model_convert(
	LfMapModel *self,
	LfMapTab    from,
	gdouble     x,
	gdouble     y,
	LfMapTab    to,
	gdouble    *out_x,
	gdouble    *out_y
);

/**
 * lf_map_model_get_extent:
 * @self: an #LfMapModel
 * @tab: a tab
 * @out_rect: (out caller-allocates) (array fixed-size=4): x, y, width,
 *   height of what the tab shows, in its plane
 *
 * Returns: %FALSE when the tab has nothing to show
 */
gboolean
lf_map_model_get_extent(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble    *out_rect
);

/**
 * lf_map_model_get_transform:
 * @self: an #LfMapModel
 * @tab: a tab
 * @sheet_width: the sheet's width in pixels
 * @sheet_height: its height
 * @out_transform: (out caller-allocates): the tab's plane to the sheet
 *
 * The whole extent fitted on the sheet ("contain"), times the tab's
 * zoom, about the tab's centre.
 */
void
lf_map_model_get_transform(
	LfMapModel     *self,
	LfMapTab        tab,
	gdouble         sheet_width,
	gdouble         sheet_height,
	LfMapTransform *out_transform
);

/**
 * lf_map_model_get_zoom:
 * @self: an #LfMapModel
 * @tab: a tab
 *
 * Returns: the tab's zoom (1 shows the whole extent)
 */
gdouble
lf_map_model_get_zoom(
	LfMapModel *self,
	LfMapTab    tab
);

/**
 * lf_map_model_zoom:
 * @self: an #LfMapModel
 * @tab: a tab
 * @factor: the zoom multiplier (> 0), kept between 1 and %LF_MAP_ZOOM_MAX
 */
void
lf_map_model_zoom(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble     factor
);

/**
 * lf_map_model_pan:
 * @self: an #LfMapModel
 * @tab: a tab
 * @dx: the share of the visible width to move east
 * @dy: the share of the visible height to move south
 *
 * The centre is kept so the visible span (the extent over the zoom)
 * stays inside the extent: at zoom 1 nothing moves.
 */
void
lf_map_model_pan(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble     dx,
	gdouble     dy
);

/**
 * lf_map_model_centre_on:
 * @self: an #LfMapModel
 * @tab: a tab
 * @x: a point in its plane
 * @y: its Y
 */
void
lf_map_model_centre_on(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble     x,
	gdouble     y
);

/**
 * lf_map_model_get_centre:
 * @self: an #LfMapModel
 * @tab: a tab
 * @out_x: (out) (optional): the centre of its view, in its plane
 * @out_y: (out) (optional): its Y
 */
void
lf_map_model_get_centre(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble    *out_x,
	gdouble    *out_y
);

/**
 * lf_map_model_reset_view:
 * @self: an #LfMapModel
 * @tab: a tab
 *
 * Zoom 1, the whole extent; the dungeon tab instead zooms to about 64 m
 * of the level and centres on the player when it can place the player.
 */
void
lf_map_model_reset_view(
	LfMapModel *self,
	LfMapTab    tab
);

/* the session */

/**
 * lf_map_model_refresh:
 * @self: an #LfMapModel
 * @session: the session to read
 *
 * Reads where the player is (context, map pixel, space, position,
 * heading), the world's places and regions, the town's layout, the
 * dungeon's geometry and discovery, and every marker source.  Emits
 * #LfMapModel::changed.
 *
 * Returns: %FALSE when the session has no world yet (nothing changed)
 */
gboolean
lf_map_model_refresh(
	LfMapModel *self,
	LfSession  *session
);

G_END_DECLS

#endif /* LF_MAP_MODEL_H */
