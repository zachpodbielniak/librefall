/*
 * lf-map-model.c - the one map: tabs, places, markers and views
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Online's map system (MIT License, Copyright (c) 2026
 * Lattymoy, https://github.com/Lattymoy/daggerfall-js) put the travel
 * map, the town map and the automap into one window whose tabs follow
 * where the player stands ("inside is inside": a crypt offers its own
 * plan and nothing else; a town its streets and the bay), with
 * waypoints on every sheet and the places filtered by kind.  This is a
 * native re-implementation of that behaviour over librefall's own
 * travel, automap and quest guidance models; no code was taken.
 *
 * Planes: the world and region tabs work in world map pixels (1000 x
 * 500, Y south), the town tab in its layout's pixels (64 a block, Y
 * south), the dungeon tab in engine X / Z metres (Z south).  A view per
 * tab is a centre in its plane and a zoom over the fit of its extent.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* the town layout's pixels per map pixel (8 blocks of 64) */
#define TOWN_PIXELS_PER_MAP_PIXEL (512.0)

/* region extents are padded so a coast is not cut at the sheet's edge */
#define REGION_PAD     (6.0)
#define REGION_MIN     (24.0)

/* the sheet's margin when fitting an extent */
#define FIT_MARGIN     (6.0)

#define MODEL_DATA_KEY "lf-map-model"

G_DEFINE_ENUM_TYPE(LfMapTab, lf_map_tab,
	G_DEFINE_ENUM_VALUE(LF_MAP_TAB_WORLD, "world"),
	G_DEFINE_ENUM_VALUE(LF_MAP_TAB_REGION, "region"),
	G_DEFINE_ENUM_VALUE(LF_MAP_TAB_TOWN, "town"),
	G_DEFINE_ENUM_VALUE(LF_MAP_TAB_DUNGEON, "dungeon"))

G_DEFINE_ENUM_TYPE(LfMapContext, lf_map_context,
	G_DEFINE_ENUM_VALUE(LF_MAP_CONTEXT_WILDERNESS, "wilderness"),
	G_DEFINE_ENUM_VALUE(LF_MAP_CONTEXT_TOWN, "town"),
	G_DEFINE_ENUM_VALUE(LF_MAP_CONTEXT_BUILDING, "building"),
	G_DEFINE_ENUM_VALUE(LF_MAP_CONTEXT_DUNGEON, "dungeon"))

G_DEFINE_ENUM_TYPE(LfMapWindowStyle, lf_map_window_style,
	G_DEFINE_ENUM_VALUE(LF_MAP_WINDOW_STYLE_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_MAP_WINDOW_STYLE_UNIFIED, "unified"))

G_DEFINE_ENUM_TYPE(LfDungeonMapStyle, lf_dungeon_map_style,
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_MAP_STYLE_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_MAP_STYLE_FLOOR, "floor"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_MAP_STYLE_INKED, "inked"))

G_DEFINE_FLAGS_TYPE(LfMapPlaceFilter, lf_map_place_filter,
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_TOWNS, "towns"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_TAVERNS, "taverns"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_TEMPLES, "temples"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_HOMES, "homes"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_DUNGEONS, "dungeons"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_GRAVEYARDS, "graveyards"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_COVENS, "covens"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_ALL, "all"),
	G_DEFINE_ENUM_VALUE(LF_MAP_PLACE_PORTS, "ports"))

G_DEFINE_ENUM_TYPE(LfMapMarkerKind, lf_map_marker_kind,
	G_DEFINE_ENUM_VALUE(LF_MAP_MARKER_PLAYER, "player"),
	G_DEFINE_ENUM_VALUE(LF_MAP_MARKER_QUEST, "quest"),
	G_DEFINE_ENUM_VALUE(LF_MAP_MARKER_PIN, "pin"),
	G_DEFINE_ENUM_VALUE(LF_MAP_MARKER_NOTE, "note"),
	G_DEFINE_ENUM_VALUE(LF_MAP_MARKER_ENTRANCE, "entrance"),
	G_DEFINE_ENUM_VALUE(LF_MAP_MARKER_CUSTOM, "custom"),
	G_DEFINE_ENUM_VALUE(LF_MAP_MARKER_PARTY, "party"))

G_DEFINE_BOXED_TYPE(LfMapMarker, lf_map_marker, lf_map_marker_ref, lf_map_marker_unref)

/* a tab's view: its centre in the tab's plane and the zoom over the fit */
typedef struct {
	gdouble  x;
	gdouble  y;
	gdouble  zoom;
	gboolean centred;
} View;

typedef struct {
	gchar                 *name;
	LfMapMarkerSourceFunc  func;
	gpointer               user_data;
	GDestroyNotify         destroy;
} Source;

struct _LfMapModel {
	GObject             parent_instance;

	guint               serial;
	LfMapContext        context;
	LfMapTab            tab;
	LfMapPlaceFilter    filter;

	/* the world */
	GArray             *places;        /* LfMapPlace */
	GPtrArray          *summaries;     /* const LfLocationSummary *, per place */
	GPtrArray          *region_refs;   /* LfRegion, keeps the summaries alive */
	gpointer            places_source; /* the maps they were read from (identity) */
	LfMapsFile         *places_maps;   /* G7: ref of those maps, for the port flags */
	GArray             *port_known;    /* G7: guint8 per place, the port flag was read */
	guint8             *regions;       /* region per map pixel, 255 water */
	guint               regions_w;
	guint               regions_h;
	gpointer            regions_source;
	gint                region;        /* the chosen region, -1 the player's */
	gint                selected;
	LfRoadNetwork      *roads;         /* M10 U10.2's network, inked on the world tabs */
	LfAtmosphere       *weather;       /* M14 U14.2's fronts, painted on the world tabs */
	guint64             weather_steps; /* the field's step count painted */
	LfWorldSeason       weather_season;
	gint64              weather_day;
	GArray             *sea_lanes;     /* M15 U15.2: gdouble x0, y0, x1, y1 a lane */

	/* the player */
	gboolean            has_player;
	gint                player_x;
	gint                player_y;
	gchar              *space;
	gboolean            has_position;
	gfloat              position[3];
	gfloat              heading;

	/* the town */
	LfExteriorAutomap  *town;
	gfloat              town_origin[3];
	gint                town_x;
	gint                town_y;
	gint                town_region;   /* the location the layout is of */
	gint                town_index;

	/* the dungeon */
	LfAutomapGeometry  *geometry;
	LfAutomap          *automap;
	gint                dungeon_x;
	gint                dungeon_y;
	LfMapFloorPlan     *plan;
	gpointer            plan_geometry;
	guint               plan_revealed;
	LfDungeonMapStyle   style;
	gint                floor;
	gfloat              ink_yaw;
	gfloat              ink_pitch;

	GPtrArray          *markers;       /* LfMapMarker */
	GArray             *sources;       /* Source */
	View                views[LF_MAP_N_TABS];
};

G_DEFINE_FINAL_TYPE(LfMapModel, lf_map_model, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* --- markers --- */

LfMapMarker *
lf_map_marker_new(
	LfMapMarkerKind  kind,
	const gchar     *label
){
	LfMapMarker *self;

	self = g_new0(LfMapMarker, 1);
	self->ref_count = 1;
	self->kind = kind;
	self->label = g_strdup(label);
	return self;
}

void
lf_map_marker_set_map_point(
	LfMapMarker *self,
	gdouble      map_x,
	gdouble      map_y
){
	g_return_if_fail(self != NULL);

	if (!isfinite(map_x) || !isfinite(map_y)) {
		self->has_map_point = FALSE;
		return;
	}
	self->has_map_point = TRUE;
	self->map_x = map_x;
	self->map_y = map_y;
}

void
lf_map_marker_set_position(
	LfMapMarker  *self,
	const gchar  *space,
	const gfloat *position
){
	g_return_if_fail(self != NULL);
	g_return_if_fail(position != NULL);

	g_free(self->space);
	self->space = g_strdup(space);
	memcpy(self->position, position, sizeof(self->position));
	self->has_position = isfinite(position[0]) && isfinite(position[1]) && isfinite(position[2]);
}

LfMapMarker *
lf_map_marker_ref(LfMapMarker *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_map_marker_unref(LfMapMarker *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->label);
	g_free(self->space);
	g_free(self);
}

/* --- contexts --- */

LfMapContext
lf_map_context_from_space(
	LfSpace  space,
	gboolean in_location
){
	if (space == LF_SPACE_DUNGEON)
		return LF_MAP_CONTEXT_DUNGEON;
	if (space == LF_SPACE_INTERIOR)
		return LF_MAP_CONTEXT_BUILDING;
	return in_location ? LF_MAP_CONTEXT_TOWN : LF_MAP_CONTEXT_WILDERNESS;
}

guint
lf_map_context_get_tabs(LfMapContext context)
{
	switch (context) {
	case LF_MAP_CONTEXT_DUNGEON:
	case LF_MAP_CONTEXT_BUILDING:
		return 1u << LF_MAP_TAB_DUNGEON;
	case LF_MAP_CONTEXT_TOWN:
		return (1u << LF_MAP_TAB_TOWN) | (1u << LF_MAP_TAB_REGION) | (1u << LF_MAP_TAB_WORLD);
	case LF_MAP_CONTEXT_WILDERNESS:
	default:
		return (1u << LF_MAP_TAB_REGION) | (1u << LF_MAP_TAB_WORLD);
	}
}

gboolean
lf_map_context_offers_tab(
	LfMapContext context,
	LfMapTab     tab
){
	if ((guint)tab >= LF_MAP_N_TABS)
		return FALSE;
	return (lf_map_context_get_tabs(context) & (1u << tab)) != 0;
}

LfMapTab
lf_map_context_default_tab(LfMapContext context)
{
	if (lf_map_context_offers_tab(context, LF_MAP_TAB_DUNGEON))
		return LF_MAP_TAB_DUNGEON;
	if (lf_map_context_offers_tab(context, LF_MAP_TAB_TOWN))
		return LF_MAP_TAB_TOWN;
	return LF_MAP_TAB_REGION;
}

LfMapTab
lf_map_context_open_on(
	LfMapContext context,
	gint         wanted
){
	if (wanted >= 0 && wanted < LF_MAP_N_TABS && lf_map_context_offers_tab(context, (LfMapTab)wanted))
		return (LfMapTab)wanted;
	return lf_map_context_default_tab(context);
}

/* --- filters --- */

LfMapPlaceFilter
lf_map_place_filter_for_type(LfLocationType location_type)
{
	switch (location_type) {
	case LF_LOCATION_TYPE_TOWN_CITY:
	case LF_LOCATION_TYPE_TOWN_HAMLET:
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
		return LF_MAP_PLACE_TOWNS;
	case LF_LOCATION_TYPE_TAVERN:
		return LF_MAP_PLACE_TAVERNS;
	case LF_LOCATION_TYPE_RELIGION_TEMPLE:
	case LF_LOCATION_TYPE_RELIGION_CULT:
		return LF_MAP_PLACE_TEMPLES;
	case LF_LOCATION_TYPE_HOME_FARMS:
	case LF_LOCATION_TYPE_HOME_WEALTHY:
	case LF_LOCATION_TYPE_HOME_POOR:
		return LF_MAP_PLACE_HOMES;
	case LF_LOCATION_TYPE_DUNGEON_LABYRINTH:
	case LF_LOCATION_TYPE_DUNGEON_KEEP:
	case LF_LOCATION_TYPE_DUNGEON_RUIN:
		return LF_MAP_PLACE_DUNGEONS;
	case LF_LOCATION_TYPE_GRAVEYARD:
		return LF_MAP_PLACE_GRAVEYARDS;
	case LF_LOCATION_TYPE_COVEN:
		return LF_MAP_PLACE_COVENS;
	case LF_LOCATION_TYPE_HOME_YOUR_SHIPS:
	case LF_LOCATION_TYPE_NONE:
	default:
		return LF_MAP_PLACE_NONE;
	}
}

gboolean
lf_map_place_filter_accepts(
	LfMapPlaceFilter filter,
	LfLocationType   location_type
){
	return (filter & lf_map_place_filter_for_type(location_type)) != 0;
}

/* --- object --- */

/*
 * place_is_port:
 * G7: whether place @index is a port town.  MAPS.BSA's summaries do not
 * say; the location's own record does (lf_location_is_port_town()), read
 * once per place the first time the ports filter asks, towns only (only
 * they have docks).  A place whose record does not read is no port.
 */
static gboolean
place_is_port(
	LfMapModel *self,
	guint       index
){
	LfMapPlace *place;
	guint8 *known;

	place = &g_array_index(self->places, LfMapPlace, index);
	if (index >= self->port_known->len)
		return place->port;
	known = &g_array_index(self->port_known, guint8, index);
	if (*known == 0) {
		*known = 1;
		place->port = FALSE;
		if (self->places_maps != NULL &&
		    lf_map_place_filter_for_type(place->location_type) == LF_MAP_PLACE_TOWNS) {
			g_autoptr(LfLocation) location = NULL;

			location = lf_maps_file_get_location(self->places_maps, (guint)place->region,
			                                     (guint)place->index, NULL);
			place->port = location != NULL && lf_location_is_port_town(location);
		}
	}
	return place->port;
}

static void
place_clear(gpointer data)
{
	g_free(((LfMapPlace *)data)->name);
}

static void
source_clear(gpointer data)
{
	Source *source;

	source = (Source *)data;
	if (source->destroy != NULL)
		source->destroy(source->user_data);
	g_free(source->name);
}

static void
lf_map_model_dispose(GObject *object)
{
	LfMapModel *self;

	self = LF_MAP_MODEL(object);
	g_clear_object(&self->town);
	g_clear_object(&self->roads);
	g_clear_object(&self->weather);
	g_clear_pointer(&self->sea_lanes, g_array_unref);
	g_clear_object(&self->geometry);
	g_clear_object(&self->automap);
	g_clear_object(&self->plan);
	g_clear_object(&self->places_maps);
	if (self->sources != NULL)
		g_array_set_size(self->sources, 0);

	G_OBJECT_CLASS(lf_map_model_parent_class)->dispose(object);
}

static void
lf_map_model_finalize(GObject *object)
{
	LfMapModel *self;

	self = LF_MAP_MODEL(object);
	g_array_unref(self->places);
	g_array_unref(self->port_known);
	g_ptr_array_unref(self->summaries);
	g_ptr_array_unref(self->region_refs);
	g_free(self->regions);
	g_free(self->space);
	g_ptr_array_unref(self->markers);
	g_array_unref(self->sources);

	G_OBJECT_CLASS(lf_map_model_parent_class)->finalize(object);
}

static void
lf_map_model_class_init(LfMapModelClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_map_model_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_map_model_finalize;

	/**
	 * LfMapModel::changed:
	 * @self: the model
	 *
	 * Something shown changed (a refresh, a tab, a filter, a view).
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_map_model_init(LfMapModel *self)
{
	guint i;

	self->context = LF_MAP_CONTEXT_WILDERNESS;
	self->tab = LF_MAP_TAB_REGION;
	self->filter = LF_MAP_PLACE_ALL;
	self->places = g_array_new(FALSE, TRUE, sizeof(LfMapPlace));
	g_array_set_clear_func(self->places, place_clear);
	self->port_known = g_array_new(FALSE, TRUE, sizeof(guint8));
	self->summaries = g_ptr_array_new();
	self->region_refs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_region_unref);
	self->region = -1;
	self->selected = -1;
	self->player_x = -1;
	self->player_y = -1;
	self->town_x = -1;
	self->town_y = -1;
	self->town_region = -1;
	self->town_index = -1;
	self->dungeon_x = -1;
	self->dungeon_y = -1;
	self->style = LF_DUNGEON_MAP_STYLE_CLASSIC;
	self->floor = -1;
	self->ink_yaw = 0.0f;
	self->ink_pitch = 55.0f;
	self->markers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_map_marker_unref);
	self->sources = g_array_new(FALSE, TRUE, sizeof(Source));
	g_array_set_clear_func(self->sources, source_clear);
	for (i = 0; i < LF_MAP_N_TABS; i++)
		self->views[i].zoom = 1.0;
}

static void
changed(LfMapModel *self)
{
	self->serial++;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

LfMapModel *
lf_map_model_new(void)
{
	return (LfMapModel *)g_object_new(LF_TYPE_MAP_MODEL, NULL);
}

LfMapModel *
lf_map_model_attach(LfSession *session)
{
	LfMapModel *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_map_model_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_map_model_new();
	g_object_set_data_full(G_OBJECT(session), MODEL_DATA_KEY, self, g_object_unref);
	return self;
}

LfMapModel *
lf_map_model_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfMapModel *)g_object_get_data(G_OBJECT(session), MODEL_DATA_KEY);
}

guint
lf_map_model_get_serial(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), 0);

	return self->serial;
}

/* --- tabs --- */

void
lf_map_model_set_context(
	LfMapModel   *self,
	LfMapContext  context
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if ((guint)context > LF_MAP_CONTEXT_DUNGEON)
		context = LF_MAP_CONTEXT_WILDERNESS;
	self->context = context;
	if (!lf_map_context_offers_tab(context, self->tab))
		self->tab = lf_map_context_default_tab(context);
	changed(self);
}

LfMapContext
lf_map_model_get_context(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), LF_MAP_CONTEXT_WILDERNESS);

	return self->context;
}

LfMapTab
lf_map_model_get_tab(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), LF_MAP_TAB_REGION);

	return self->tab;
}

gboolean
lf_map_model_set_tab(
	LfMapModel *self,
	LfMapTab    tab
){
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);

	if (!lf_map_context_offers_tab(self->context, tab))
		return FALSE;
	self->tab = tab;
	changed(self);
	return TRUE;
}

LfMapTab
lf_map_model_cycle_tab(
	LfMapModel *self,
	gint        step
){
	gint tab;
	gint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), LF_MAP_TAB_REGION);

	step = step < 0 ? -1 : 1;
	tab = (gint)self->tab;
	for (i = 0; i < LF_MAP_N_TABS; i++) {
		tab = (tab + step + LF_MAP_N_TABS) % LF_MAP_N_TABS;
		if (lf_map_context_offers_tab(self->context, (LfMapTab)tab)) {
			self->tab = (LfMapTab)tab;
			changed(self);
			break;
		}
	}
	return self->tab;
}

guint
lf_map_model_get_tabs(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), 0);

	return lf_map_context_get_tabs(self->context);
}

/* --- filters and places --- */

LfMapPlaceFilter
lf_map_model_get_filter(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), LF_MAP_PLACE_ALL);

	return self->filter;
}

void
lf_map_model_set_filter(
	LfMapModel       *self,
	LfMapPlaceFilter  filter
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	self->filter = (LfMapPlaceFilter)(filter & (LF_MAP_PLACE_ALL | LF_MAP_PLACE_PORTS));
	if (self->selected >= 0 && !lf_map_model_place_shown(self, (guint)self->selected, -1))
		self->selected = -1;
	changed(self);
}

LfMapPlaceFilter
lf_map_model_toggle_filter(
	LfMapModel       *self,
	LfMapPlaceFilter  kinds
){
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), LF_MAP_PLACE_ALL);

	lf_map_model_set_filter(self, (LfMapPlaceFilter)(self->filter ^
	                                                 (kinds & (LF_MAP_PLACE_ALL | LF_MAP_PLACE_PORTS))));
	return self->filter;
}

void
lf_map_model_set_places(
	LfMapModel       *self,
	const LfMapPlace *places,
	guint             n_places
){
	guint i;

	g_return_if_fail(LF_IS_MAP_MODEL(self));
	g_return_if_fail(places != NULL || n_places == 0);

	g_array_set_size(self->places, 0);
	g_ptr_array_set_size(self->summaries, 0);
	g_ptr_array_set_size(self->region_refs, 0);
	self->places_source = NULL;
	g_clear_object(&self->places_maps);
	g_array_set_size(self->port_known, 0);
	for (i = 0; i < n_places; i++) {
		LfMapPlace place;
		guint8 known;

		place = places[i];
		place.name = g_strdup(places[i].name != NULL ? places[i].name : "");
		g_array_append_val(self->places, place);
		g_ptr_array_add(self->summaries, NULL);
		/* given places carry their port flag */
		known = 1;
		g_array_append_val(self->port_known, known);
	}
	self->selected = -1;
	changed(self);
}

guint
lf_map_model_load_places(
	LfMapModel *self,
	LfMapsFile *maps,
	LfTravel   *travel
){
	guint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), 0);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), 0);
	g_return_val_if_fail(travel == NULL || LF_IS_TRAVEL(travel), 0);

	/* the list once per maps file: every location of every region */
	if (self->places_source != (gpointer)maps) {
		guint regions;
		guint r;

		g_array_set_size(self->places, 0);
		g_ptr_array_set_size(self->summaries, 0);
		g_ptr_array_set_size(self->region_refs, 0);
		g_array_set_size(self->port_known, 0);
		g_set_object(&self->places_maps, maps);
		self->selected = -1;
		regions = lf_maps_file_get_region_count(maps);
		for (r = 0; r < regions; r++) {
			g_autoptr(GError) error = NULL;
			const LfLocationSummary *summaries;
			LfRegion *region;
			guint n;
			guint k;

			region = lf_maps_file_get_region(maps, r, &error);
			if (region == NULL)
				continue;
			g_ptr_array_add(self->region_refs, region);
			summaries = lf_region_get_locations(region, &n);
			for (k = 0; k < n; k++) {
				LfMapPlace place;

				place.name = g_strdup(summaries[k].name != NULL ? summaries[k].name : "");
				place.region = (gint)r;
				place.index = (gint)k;
				place.map_x = summaries[k].map_pixel_x;
				place.map_y = summaries[k].map_pixel_y;
				place.location_type = summaries[k].location_type;
				place.discovered = summaries[k].discovered;
				place.port = FALSE;
				g_array_append_val(self->places, place);
				g_array_set_size(self->port_known, self->places->len);
				g_ptr_array_add(self->summaries, (gpointer)&summaries[k]);
			}
		}
		self->places_source = maps;
	}

	/* the discovered flags, on every call */
	for (i = 0; i < self->places->len; i++) {
		const LfLocationSummary *s;
		LfMapPlace *place;

		place = &g_array_index(self->places, LfMapPlace, i);
		s = (const LfLocationSummary *)g_ptr_array_index(self->summaries, i);
		if (s == NULL)
			continue;
		place->discovered = travel != NULL ? lf_travel_is_discovered(travel, s) : s->discovered;
	}
	return self->places->len;
}

const LfMapPlace *
lf_map_model_get_places(
	LfMapModel *self,
	guint      *n_places
){
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);
	g_return_val_if_fail(n_places != NULL, NULL);

	*n_places = self->places->len;
	return self->places->len > 0 ? (const LfMapPlace *)(gconstpointer)self->places->data : NULL;
}

gboolean
lf_map_model_place_shown(
	LfMapModel *self,
	guint       index,
	gint        region
){
	const LfMapPlace *place;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);

	if (index >= self->places->len)
		return FALSE;
	place = &g_array_index(self->places, LfMapPlace, index);
	if (!place->discovered || !lf_map_place_filter_accepts(self->filter, place->location_type))
		return FALSE;
	if (region >= 0 && place->region != region)
		return FALSE;
	/* G7: the ports filter: only port towns */
	if ((self->filter & LF_MAP_PLACE_PORTS) != 0 && !place_is_port(self, index))
		return FALSE;
	return TRUE;
}

guint
lf_map_model_count_shown(
	LfMapModel *self,
	LfMapTab    tab
){
	gint region;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), 0);

	if (tab != LF_MAP_TAB_WORLD && tab != LF_MAP_TAB_REGION)
		return 0;
	region = tab == LF_MAP_TAB_REGION ? lf_map_model_get_region(self) : -1;
	if (tab == LF_MAP_TAB_REGION && region < 0)
		return 0;
	count = 0;
	for (i = 0; i < self->places->len; i++) {
		if (lf_map_model_place_shown(self, i, region))
			count++;
	}
	return count;
}

gint
lf_map_model_place_at(
	LfMapModel           *self,
	LfMapTab              tab,
	const LfMapTransform *transform,
	gdouble               sheet_x,
	gdouble               sheet_y,
	gdouble               radius
){
	gdouble best;
	gint region;
	gint found;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), -1);
	g_return_val_if_fail(transform != NULL, -1);

	if (tab != LF_MAP_TAB_WORLD && tab != LF_MAP_TAB_REGION)
		return -1;
	region = tab == LF_MAP_TAB_REGION ? lf_map_model_get_region(self) : -1;
	best = radius * radius;
	found = -1;
	for (i = 0; i < self->places->len; i++) {
		const LfMapPlace *place;
		gdouble x;
		gdouble y;
		gdouble d;

		if (!lf_map_model_place_shown(self, i, region))
			continue;
		place = &g_array_index(self->places, LfMapPlace, i);
		lf_map_transform_apply(transform, (gdouble)place->map_x + 0.5, (gdouble)place->map_y + 0.5,
		                       &x, &y);
		d = (x - sheet_x) * (x - sheet_x) + (y - sheet_y) * (y - sheet_y);
		if (d <= best) {
			best = d;
			found = (gint)i;
		}
	}
	return found;
}

gint
lf_map_model_find_place(
	LfMapModel  *self,
	const gchar *name
){
	guint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	for (i = 0; i < self->places->len; i++) {
		if (g_ascii_strcasecmp(g_array_index(self->places, LfMapPlace, i).name, name) == 0)
			return (gint)i;
	}
	return -1;
}

void
lf_map_model_set_selected(
	LfMapModel *self,
	gint        index
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	self->selected = index >= 0 && (guint)index < self->places->len ? index : -1;
	changed(self);
}

gint
lf_map_model_get_selected(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), -1);

	return self->selected;
}

/* --- regions --- */

void
lf_map_model_set_regions(
	LfMapModel   *self,
	const guint8 *regions,
	guint         width,
	guint         height,
	gsize         n_pixels
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	g_clear_pointer(&self->regions, g_free);
	self->regions_w = 0;
	self->regions_h = 0;
	self->regions_source = NULL;
	if (regions != NULL && width > 0 && height > 0 && n_pixels == (gsize)width * height) {
		self->regions = (guint8 *)g_memdup2(regions, n_pixels);
		self->regions_w = width;
		self->regions_h = height;
	}
	changed(self);
}

gboolean
lf_map_model_load_regions(
	LfMapModel *self,
	LfMapsFile *maps
){
	gboolean any;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), FALSE);

	if (self->regions_source == (gpointer)maps)
		return self->regions != NULL;
	g_clear_pointer(&self->regions, g_free);
	self->regions = (guint8 *)g_malloc((gsize)LF_MAP_WORLD_WIDTH * LF_MAP_WORLD_HEIGHT);
	self->regions_w = LF_MAP_WORLD_WIDTH;
	self->regions_h = LF_MAP_WORLD_HEIGHT;
	any = FALSE;
	for (y = 0; y < LF_MAP_WORLD_HEIGHT; y++) {
		for (x = 0; x < LF_MAP_WORLD_WIDTH; x++) {
			gint region;

			region = lf_maps_file_get_region_for_map_pixel(maps, x, y);
			self->regions[y * LF_MAP_WORLD_WIDTH + x] = region >= 0 && region < 255 ? (guint8)region : 255;
			any |= region >= 0;
		}
	}
	self->regions_source = maps;
	return any;
}

const guint8 *
lf_map_model_get_regions(
	LfMapModel *self,
	guint      *out_width,
	guint      *out_height
){
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);
	g_return_val_if_fail(out_width != NULL && out_height != NULL, NULL);

	*out_width = self->regions != NULL ? self->regions_w : 0;
	*out_height = self->regions != NULL ? self->regions_h : 0;
	return self->regions;
}

/* the model keeps its own reference; the same network again is no change */
void
lf_map_model_set_roads(
	LfMapModel    *self,
	LfRoadNetwork *roads
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));
	g_return_if_fail(roads == NULL || LF_IS_ROAD_NETWORK(roads));

	if (g_set_object(&self->roads, roads))
		changed(self);
}

/* documented in lf-map-model.h */
void
lf_map_model_set_weather(
	LfMapModel    *self,
	LfAtmosphere  *atmosphere,
	LfWorldSeason  season,
	gint64         day
){
	gboolean differs;
	guint64 steps;

	g_return_if_fail(LF_IS_MAP_MODEL(self));
	g_return_if_fail(atmosphere == NULL || LF_IS_ATMOSPHERE(atmosphere));

	steps = atmosphere != NULL ?
	        lrg_weather_field_get_step_count(lf_atmosphere_get_field(atmosphere)) : 0;
	differs = g_set_object(&self->weather, atmosphere) || steps != self->weather_steps ||
	          season != self->weather_season || day != self->weather_day;
	self->weather_steps = steps;
	self->weather_season = season;
	self->weather_day = day;
	if (differs)
		changed(self);
}

/* documented in lf-map-model.h */
LfAtmosphere *
lf_map_model_get_weather(
	LfMapModel    *self,
	LfWorldSeason *out_season,
	gint64        *out_day
){
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	if (out_season != NULL)
		*out_season = self->weather_season;
	if (out_day != NULL)
		*out_day = self->weather_day;
	return self->weather;
}

LfRoadNetwork *
lf_map_model_get_roads(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	return self->roads;
}

/* the same lanes again is no change */
void
lf_map_model_set_sea_lanes(
	LfMapModel *self,
	GArray     *segments
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if (segments != NULL && segments->len == 0)
		segments = NULL;
	if (segments == NULL && self->sea_lanes == NULL)
		return;
	if (segments != NULL && self->sea_lanes != NULL && segments->len == self->sea_lanes->len &&
	    memcmp(segments->data, self->sea_lanes->data, segments->len * sizeof(gdouble)) == 0)
		return;
	g_clear_pointer(&self->sea_lanes, g_array_unref);
	if (segments != NULL)
		self->sea_lanes = g_array_ref(segments);
	changed(self);
}

GArray *
lf_map_model_get_sea_lanes(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	return self->sea_lanes;
}

gint
lf_map_model_region_at(
	LfMapModel *self,
	gint        map_x,
	gint        map_y
){
	guint8 value;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), -1);

	if (self->regions == NULL || map_x < 0 || map_y < 0 || (guint)map_x >= self->regions_w ||
	    (guint)map_y >= self->regions_h)
		return -1;
	value = self->regions[(guint)map_y * self->regions_w + (guint)map_x];
	return value == 255 ? -1 : (gint)value;
}

gboolean
lf_map_model_get_region_bounds(
	LfMapModel *self,
	gint        region,
	gdouble    *out_rect
){
	guint x0;
	guint y0;
	guint x1;
	guint y1;
	gboolean any;
	guint x;
	guint y;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);
	g_return_val_if_fail(out_rect != NULL, FALSE);

	if (self->regions == NULL || region < 0 || region >= 255)
		return FALSE;
	any = FALSE;
	x0 = y0 = x1 = y1 = 0;
	for (y = 0; y < self->regions_h; y++) {
		for (x = 0; x < self->regions_w; x++) {
			if (self->regions[y * self->regions_w + x] != (guint8)region)
				continue;
			if (!any) {
				x0 = x1 = x;
				y0 = y1 = y;
				any = TRUE;
			}
			x0 = MIN(x0, x);
			y0 = MIN(y0, y);
			x1 = MAX(x1, x);
			y1 = MAX(y1, y);
		}
	}
	if (!any)
		return FALSE;
	out_rect[0] = (gdouble)x0;
	out_rect[1] = (gdouble)y0;
	out_rect[2] = (gdouble)(x1 - x0 + 1);
	out_rect[3] = (gdouble)(y1 - y0 + 1);
	return TRUE;
}

void
lf_map_model_set_region(
	LfMapModel *self,
	gint        region
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	self->region = region >= 0 ? region : -1;
	self->views[LF_MAP_TAB_REGION].centred = FALSE;
	self->views[LF_MAP_TAB_REGION].zoom = 1.0;
	changed(self);
}

gint
lf_map_model_get_region(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), -1);

	if (self->region >= 0)
		return self->region;
	if (!self->has_player)
		return -1;
	return lf_map_model_region_at(self, self->player_x, self->player_y);
}

/* --- the player, the town and the dungeon --- */

void
lf_map_model_set_player(
	LfMapModel   *self,
	gint          map_x,
	gint          map_y,
	const gchar  *space,
	const gfloat *position,
	gfloat        heading
){
	LfMapMarker *marker;
	guint i;

	g_return_if_fail(LF_IS_MAP_MODEL(self));

	self->has_player = map_x >= 0 && map_y >= 0;
	self->player_x = map_x;
	self->player_y = map_y;
	g_free(self->space);
	self->space = g_strdup(space);
	self->has_position = position != NULL;
	if (position != NULL)
		memcpy(self->position, position, sizeof(self->position));
	self->heading = isfinite(heading) ? heading : 0.0f;

	/* the player's marker leads the list */
	for (i = 0; i < self->markers->len; i++) {
		if (((LfMapMarker *)g_ptr_array_index(self->markers, i))->kind == LF_MAP_MARKER_PLAYER) {
			g_ptr_array_remove_index(self->markers, i);
			break;
		}
	}
	if (self->has_player) {
		marker = lf_map_marker_new(LF_MAP_MARKER_PLAYER, "You");
		lf_map_marker_set_map_point(marker, (gdouble)map_x + 0.5, (gdouble)map_y + 0.5);
		if (position != NULL)
			lf_map_marker_set_position(marker, space, position);
		marker->heading = self->heading;
		g_ptr_array_insert(self->markers, 0, marker);
	}
	changed(self);
}

gboolean
lf_map_model_get_player(
	LfMapModel *self,
	gint       *out_map_x,
	gint       *out_map_y,
	gfloat     *out_position
){
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);

	if (out_map_x != NULL)
		*out_map_x = self->player_x;
	if (out_map_y != NULL)
		*out_map_y = self->player_y;
	if (out_position != NULL)
		memcpy(out_position, self->position, sizeof(self->position));
	return self->has_player;
}

const gchar *
lf_map_model_get_space(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	return self->space;
}

void
lf_map_model_set_town(
	LfMapModel        *self,
	LfExteriorAutomap *town,
	const gfloat      *origin,
	gint               map_x,
	gint               map_y
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));
	g_return_if_fail(town == NULL || LF_IS_EXTERIOR_AUTOMAP(town));
	g_return_if_fail(town == NULL || origin != NULL);

	if (town != self->town)
		self->views[LF_MAP_TAB_TOWN].centred = FALSE;
	g_set_object(&self->town, town);
	if (origin != NULL)
		memcpy(self->town_origin, origin, sizeof(self->town_origin));
	self->town_x = town != NULL ? map_x : -1;
	self->town_y = town != NULL ? map_y : -1;
	changed(self);
}

LfExteriorAutomap *
lf_map_model_get_town(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	return self->town;
}

void
lf_map_model_set_dungeon(
	LfMapModel        *self,
	LfAutomapGeometry *geometry,
	LfAutomap         *automap,
	gint               map_x,
	gint               map_y
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));
	g_return_if_fail(geometry == NULL || LF_IS_AUTOMAP_GEOMETRY(geometry));
	g_return_if_fail(automap == NULL || LF_IS_AUTOMAP(automap));

	if (geometry != self->geometry) {
		self->views[LF_MAP_TAB_DUNGEON].centred = FALSE;
		self->views[LF_MAP_TAB_DUNGEON].zoom = 1.0;
		self->floor = -1;
	}
	g_set_object(&self->geometry, geometry);
	g_set_object(&self->automap, automap);
	self->dungeon_x = geometry != NULL ? map_x : -1;
	self->dungeon_y = geometry != NULL ? map_y : -1;
	changed(self);
}

LfAutomapGeometry *
lf_map_model_get_geometry(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	return self->geometry;
}

LfAutomap *
lf_map_model_get_automap(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	return self->automap;
}

/* what the plan was built from: the revealed count, or every face */
static guint
plan_key(LfMapModel *self)
{
	if (self->automap != NULL && lf_automap_get_geometry(self->automap) == self->geometry)
		return lf_automap_get_revealed_count(self->automap);
	return lf_automap_geometry_get_triangle_count(self->geometry) + G_MAXUINT / 2u;
}

LfMapFloorPlan *
lf_map_model_get_floor_plan(LfMapModel *self)
{
	guint key;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	if (self->geometry == NULL) {
		g_clear_object(&self->plan);
		return NULL;
	}
	key = plan_key(self);
	if (self->plan == NULL || self->plan_geometry != (gpointer)self->geometry ||
	    self->plan_revealed != key) {
		g_clear_object(&self->plan);
		self->plan = lf_map_floor_plan_new(self->geometry, self->automap, LF_MAP_FLOOR_CELL_SIZE);
		self->plan_geometry = self->geometry;
		self->plan_revealed = key;
	}
	return self->plan;
}

LfDungeonMapStyle
lf_map_model_get_dungeon_style(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), LF_DUNGEON_MAP_STYLE_CLASSIC);

	return self->style;
}

void
lf_map_model_set_dungeon_style(
	LfMapModel        *self,
	LfDungeonMapStyle  style
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if ((guint)style > LF_DUNGEON_MAP_STYLE_INKED)
		style = LF_DUNGEON_MAP_STYLE_CLASSIC;
	self->style = style;
	self->views[LF_MAP_TAB_DUNGEON].centred = FALSE;
	changed(self);
}

gint
lf_map_model_get_floor(LfMapModel *self)
{
	LfMapFloorPlan *plan;
	guint count;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), -1);

	plan = lf_map_model_get_floor_plan(self);
	count = plan != NULL ? lf_map_floor_plan_get_floor_count(plan) : 0;
	if (count == 0)
		return -1;
	if (self->floor >= 0)
		return MIN(self->floor, (gint)count - 1);
	if (self->has_position)
		return lf_map_floor_plan_floor_for_height(plan, self->position[1]);
	return 0;
}

void
lf_map_model_set_floor(
	LfMapModel *self,
	gint        floor
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	self->floor = floor >= 0 ? floor : -1;
	changed(self);
}

gint
lf_map_model_step_floor(
	LfMapModel *self,
	gint        step
){
	LfMapFloorPlan *plan;
	gint count;
	gint floor;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), -1);

	plan = lf_map_model_get_floor_plan(self);
	count = plan != NULL ? (gint)lf_map_floor_plan_get_floor_count(plan) : 0;
	floor = lf_map_model_get_floor(self);
	if (count == 0 || floor < 0)
		return -1;
	floor = CLAMP(floor + (step < 0 ? -1 : 1), 0, count - 1);
	lf_map_model_set_floor(self, floor);
	return floor;
}

void
lf_map_model_get_ink_angles(
	LfMapModel *self,
	gfloat     *out_yaw,
	gfloat     *out_pitch
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if (out_yaw != NULL)
		*out_yaw = self->ink_yaw;
	if (out_pitch != NULL)
		*out_pitch = self->ink_pitch;
}

void
lf_map_model_turn_ink(
	LfMapModel *self,
	gfloat      yaw,
	gfloat      pitch
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if (isfinite(yaw)) {
		self->ink_yaw = fmodf(self->ink_yaw + yaw, 360.0f);
		if (self->ink_yaw < 0.0f)
			self->ink_yaw += 360.0f;
	}
	if (isfinite(pitch))
		self->ink_pitch = CLAMP(self->ink_pitch + pitch, 10.0f, 90.0f);
	changed(self);
}

/* --- markers --- */

void
lf_map_model_clear_markers(LfMapModel *self)
{
	guint i;

	g_return_if_fail(LF_IS_MAP_MODEL(self));

	i = 0;
	while (i < self->markers->len) {
		if (((LfMapMarker *)g_ptr_array_index(self->markers, i))->kind == LF_MAP_MARKER_PLAYER)
			i++;
		else
			g_ptr_array_remove_index(self->markers, i);
	}
	changed(self);
}

void
lf_map_model_add_marker(
	LfMapModel  *self,
	LfMapMarker *marker
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));
	g_return_if_fail(marker != NULL);

	g_ptr_array_add(self->markers, lf_map_marker_ref(marker));
	changed(self);
}

GPtrArray *
lf_map_model_get_markers(LfMapModel *self)
{
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), NULL);

	return self->markers;
}

guint
lf_map_model_count_markers(
	LfMapModel *self,
	gint        kind,
	gint        tab
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), 0);

	count = 0;
	for (i = 0; i < self->markers->len; i++) {
		const LfMapMarker *m = (const LfMapMarker *)g_ptr_array_index(self->markers, i);

		if (kind >= 0 && (gint)m->kind != kind)
			continue;
		if (tab >= 0 && !lf_map_model_marker_point(self, m, (LfMapTab)tab, NULL, NULL))
			continue;
		count++;
	}
	return count;
}

void
lf_map_model_add_source(
	LfMapModel            *self,
	const gchar           *name,
	LfMapMarkerSourceFunc  func,
	gpointer               user_data,
	GDestroyNotify         destroy
){
	Source source;

	g_return_if_fail(LF_IS_MAP_MODEL(self));
	g_return_if_fail(name != NULL);
	g_return_if_fail(func != NULL);

	lf_map_model_remove_source(self, name);
	source.name = g_strdup(name);
	source.func = func;
	source.user_data = user_data;
	source.destroy = destroy;
	g_array_append_val(self->sources, source);
}

gboolean
lf_map_model_remove_source(
	LfMapModel  *self,
	const gchar *name
){
	guint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	for (i = 0; i < self->sources->len; i++) {
		if (g_strcmp0(g_array_index(self->sources, Source, i).name, name) == 0) {
			g_array_remove_index(self->sources, i);
			return TRUE;
		}
	}
	return FALSE;
}

/* --- planes --- */

/* an engine position to the town's layout pixels */
static void
town_layout(
	LfMapModel   *self,
	const gfloat *position,
	gdouble      *out_x,
	gdouble      *out_y
){
	gfloat x;
	gfloat y;

	lf_exterior_automap_engine_to_layout(self->town, self->town_origin, position, &x, &y);
	*out_x = (gdouble)x;
	*out_y = (gdouble)y;
}

gboolean
lf_map_model_marker_point(
	LfMapModel        *self,
	const LfMapMarker *marker,
	LfMapTab           tab,
	gdouble           *out_x,
	gdouble           *out_y
){
	gdouble x;
	gdouble y;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);
	g_return_val_if_fail(marker != NULL, FALSE);

	switch (tab) {
	case LF_MAP_TAB_WORLD:
	case LF_MAP_TAB_REGION:
		if (!marker->has_map_point)
			return FALSE;
		x = marker->map_x;
		y = marker->map_y;
		break;
	case LF_MAP_TAB_TOWN:
		if (self->town == NULL || !marker->has_position || g_strcmp0(marker->space, "exterior") != 0)
			return FALSE;
		town_layout(self, marker->position, &x, &y);
		break;
	case LF_MAP_TAB_DUNGEON:
		if (self->geometry == NULL || !marker->has_position || marker->space == NULL ||
		    g_strcmp0(marker->space, self->space) != 0)
			return FALSE;
		x = (gdouble)marker->position[0];
		y = (gdouble)marker->position[2];
		break;
	default:
		return FALSE;
	}
	if (out_x != NULL)
		*out_x = x;
	if (out_y != NULL)
		*out_y = y;
	return TRUE;
}

/* the town's layout size in pixels (0 without a town) */
static void
town_size(
	LfMapModel *self,
	gdouble    *w,
	gdouble    *h
){
	guint width;
	guint height;

	width = 0;
	height = 0;
	if (self->town != NULL)
		lf_exterior_automap_get_image_size(self->town, &width, &height);
	*w = (gdouble)width;
	*h = (gdouble)height;
}

gboolean
lf_map_model_convert(
	LfMapModel *self,
	LfMapTab    from,
	gdouble     x,
	gdouble     y,
	LfMapTab    to,
	gdouble    *out_x,
	gdouble    *out_y
){
	gdouble mx;
	gdouble my;
	gdouble w;
	gdouble h;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);

	if (!isfinite(x) || !isfinite(y))
		return FALSE;
	if (from == to) {
		mx = x;
		my = y;
		goto done;
	}

	/* first to the world map: the planes all have a place on it */
	switch (from) {
	case LF_MAP_TAB_WORLD:
	case LF_MAP_TAB_REGION:
		mx = x;
		my = y;
		break;
	case LF_MAP_TAB_TOWN:
		if (self->town == NULL)
			return FALSE;
		/* the town sits in the middle of its pixel, 512 layout pixels a pixel */
		town_size(self, &w, &h);
		mx = (gdouble)self->town_x + 0.5 + (x - w * 0.5) / TOWN_PIXELS_PER_MAP_PIXEL;
		my = (gdouble)self->town_y + 0.5 + (y - h * 0.5) / TOWN_PIXELS_PER_MAP_PIXEL;
		break;
	case LF_MAP_TAB_DUNGEON:
		if (self->geometry == NULL)
			return FALSE;
		mx = (gdouble)self->dungeon_x + 0.5;
		my = (gdouble)self->dungeon_y + 0.5;
		break;
	default:
		return FALSE;
	}

	/* then from the world map to the tab wanted */
	switch (to) {
	case LF_MAP_TAB_WORLD:
	case LF_MAP_TAB_REGION:
		break;
	case LF_MAP_TAB_TOWN:
		if (self->town == NULL || floor(mx) != (gdouble)self->town_x || floor(my) != (gdouble)self->town_y)
			return FALSE;
		town_size(self, &w, &h);
		mx = (mx - (gdouble)self->town_x - 0.5) * TOWN_PIXELS_PER_MAP_PIXEL + w * 0.5;
		my = (my - (gdouble)self->town_y - 0.5) * TOWN_PIXELS_PER_MAP_PIXEL + h * 0.5;
		break;
	case LF_MAP_TAB_DUNGEON:
	default:
		/* a map point says nothing about where inside a dungeon it is */
		return FALSE;
	}

done:
	if (out_x != NULL)
		*out_x = mx;
	if (out_y != NULL)
		*out_y = my;
	return TRUE;
}

gboolean
lf_map_model_get_extent(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble    *out_rect
){
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);
	g_return_val_if_fail(out_rect != NULL, FALSE);

	switch (tab) {
	case LF_MAP_TAB_WORLD:
		out_rect[0] = 0.0;
		out_rect[1] = 0.0;
		out_rect[2] = (gdouble)LF_MAP_WORLD_WIDTH;
		out_rect[3] = (gdouble)LF_MAP_WORLD_HEIGHT;
		return TRUE;
	case LF_MAP_TAB_REGION: {
		gdouble grow;

		if (!lf_map_model_get_region_bounds(self, lf_map_model_get_region(self), out_rect)) {
			/* no region: the world */
			out_rect[0] = 0.0;
			out_rect[1] = 0.0;
			out_rect[2] = (gdouble)LF_MAP_WORLD_WIDTH;
			out_rect[3] = (gdouble)LF_MAP_WORLD_HEIGHT;
			return FALSE;
		}
		out_rect[0] -= REGION_PAD;
		out_rect[1] -= REGION_PAD;
		out_rect[2] += 2.0 * REGION_PAD;
		out_rect[3] += 2.0 * REGION_PAD;
		grow = MAX(0.0, REGION_MIN - out_rect[2]);
		out_rect[0] -= grow * 0.5;
		out_rect[2] += grow;
		grow = MAX(0.0, REGION_MIN - out_rect[3]);
		out_rect[1] -= grow * 0.5;
		out_rect[3] += grow;
		return TRUE;
	}
	case LF_MAP_TAB_TOWN:
		out_rect[0] = 0.0;
		out_rect[1] = 0.0;
		town_size(self, &out_rect[2], &out_rect[3]);
		return out_rect[2] > 0.0 && out_rect[3] > 0.0;
	case LF_MAP_TAB_DUNGEON: {
		LfMapFloorPlan *plan;
		gfloat bounds[4];
		gfloat min[3];
		gfloat max[3];

		plan = self->style == LF_DUNGEON_MAP_STYLE_FLOOR ? lf_map_model_get_floor_plan(self) : NULL;
		if (plan != NULL && lf_map_floor_plan_get_bounds(plan, bounds)) {
			out_rect[0] = (gdouble)bounds[0];
			out_rect[1] = (gdouble)bounds[1];
			out_rect[2] = (gdouble)(bounds[2] - bounds[0]);
			out_rect[3] = (gdouble)(bounds[3] - bounds[1]);
			return TRUE;
		}
		if (self->geometry != NULL && lf_automap_geometry_get_bounds(self->geometry, min, max)) {
			out_rect[0] = (gdouble)min[0];
			out_rect[1] = (gdouble)min[2];
			out_rect[2] = MAX((gdouble)(max[0] - min[0]), 1.0);
			out_rect[3] = MAX((gdouble)(max[2] - min[2]), 1.0);
			return TRUE;
		}
		out_rect[0] = out_rect[1] = 0.0;
		out_rect[2] = out_rect[3] = 1.0;
		return FALSE;
	}
	default:
		out_rect[0] = out_rect[1] = 0.0;
		out_rect[2] = out_rect[3] = 1.0;
		return FALSE;
	}
}

/*
 * clamp_centre:
 * The view's centre is kept where the visible span (the extent over the
 * zoom) stays inside the extent: at zoom 1 it is the extent's middle,
 * zoomed in it may go as far as half a visible span from an edge.
 */
static void
clamp_centre(
	LfMapModel *self,
	LfMapTab    tab
){
	View *view;
	gdouble rect[4];
	gdouble half_w;
	gdouble half_h;

	view = &self->views[tab];
	lf_map_model_get_extent(self, tab, rect);
	if (!view->centred) {
		view->x = rect[0] + rect[2] * 0.5;
		view->y = rect[1] + rect[3] * 0.5;
		view->centred = TRUE;
	}
	half_w = rect[2] * 0.5 / view->zoom;
	half_h = rect[3] * 0.5 / view->zoom;
	view->x = CLAMP(view->x, rect[0] + half_w, rect[0] + rect[2] - half_w);
	view->y = CLAMP(view->y, rect[1] + half_h, rect[1] + rect[3] - half_h);
}

void
lf_map_model_get_transform(
	LfMapModel     *self,
	LfMapTab        tab,
	gdouble         sheet_width,
	gdouble         sheet_height,
	LfMapTransform *out_transform
){
	gdouble rect[4];
	gdouble scale;

	g_return_if_fail(LF_IS_MAP_MODEL(self));
	g_return_if_fail(out_transform != NULL);

	if ((guint)tab >= LF_MAP_N_TABS) {
		lf_map_transform_init_identity(out_transform);
		return;
	}
	lf_map_model_get_extent(self, tab, rect);
	clamp_centre(self, tab);
	scale = lf_map_transform_fit_scale(rect[2], rect[3], sheet_width, sheet_height, FIT_MARGIN) *
	        self->views[tab].zoom;
	lf_map_transform_init_view(out_transform, self->views[tab].x, self->views[tab].y, scale, 0.0,
	                           sheet_width, sheet_height);
}

gdouble
lf_map_model_get_zoom(
	LfMapModel *self,
	LfMapTab    tab
){
	g_return_val_if_fail(LF_IS_MAP_MODEL(self), 1.0);

	if ((guint)tab >= LF_MAP_N_TABS)
		return 1.0;
	return self->views[tab].zoom;
}

void
lf_map_model_zoom(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble     factor
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if ((guint)tab >= LF_MAP_N_TABS || !isfinite(factor) || factor <= 0.0)
		return;
	self->views[tab].zoom = CLAMP(self->views[tab].zoom * factor, 1.0, LF_MAP_ZOOM_MAX);
	changed(self);
}

void
lf_map_model_pan(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble     dx,
	gdouble     dy
){
	gdouble rect[4];
	View *view;

	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if ((guint)tab >= LF_MAP_N_TABS || !isfinite(dx) || !isfinite(dy))
		return;
	clamp_centre(self, tab);
	lf_map_model_get_extent(self, tab, rect);
	view = &self->views[tab];
	/* a share of what is visible: the extent over the zoom */
	view->x += dx * rect[2] / view->zoom;
	view->y += dy * rect[3] / view->zoom;
	clamp_centre(self, tab);
	changed(self);
}

void
lf_map_model_centre_on(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble     x,
	gdouble     y
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if ((guint)tab >= LF_MAP_N_TABS || !isfinite(x) || !isfinite(y))
		return;
	self->views[tab].x = x;
	self->views[tab].y = y;
	self->views[tab].centred = TRUE;
	clamp_centre(self, tab);
	changed(self);
}

void
lf_map_model_get_centre(
	LfMapModel *self,
	LfMapTab    tab,
	gdouble    *out_x,
	gdouble    *out_y
){
	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if ((guint)tab >= LF_MAP_N_TABS)
		return;
	clamp_centre(self, tab);
	if (out_x != NULL)
		*out_x = self->views[tab].x;
	if (out_y != NULL)
		*out_y = self->views[tab].y;
}

/* a dungeon opens showing about this many metres around the player */
#define DUNGEON_SPAN (64.0)

void
lf_map_model_reset_view(
	LfMapModel *self,
	LfMapTab    tab
){
	const LfMapMarker *player;
	gdouble rect[4];
	gdouble x;
	gdouble y;

	g_return_if_fail(LF_IS_MAP_MODEL(self));

	if ((guint)tab >= LF_MAP_N_TABS)
		return;
	self->views[tab].zoom = 1.0;
	self->views[tab].centred = FALSE;
	/* the dungeon: zoomed to a room's neighbourhood, about the player */
	if (tab == LF_MAP_TAB_DUNGEON && lf_map_model_get_extent(self, tab, rect)) {
		self->views[tab].zoom = CLAMP(MAX(rect[2], rect[3]) / DUNGEON_SPAN, 1.0, LF_MAP_ZOOM_MAX);
		player = self->markers->len > 0 ? (const LfMapMarker *)g_ptr_array_index(self->markers, 0) : NULL;
		if (player != NULL && player->kind == LF_MAP_MARKER_PLAYER &&
		    lf_map_model_marker_point(self, player, tab, &x, &y)) {
			self->views[tab].x = x;
			self->views[tab].y = y;
			self->views[tab].centred = TRUE;
		}
	}
	clamp_centre(self, tab);
	changed(self);
}

/* --- the session --- */

/* the quest guidance's sites, targets and town buildings */
static void
collect_quests(
	LfMapModel *self,
	LfSession  *session
){
	g_autoptr(GPtrArray) marks = NULL;
	g_autofree gfloat *targets = NULL;
	LfQuestGuidance *guidance;
	guint n_floats;
	guint i;

	guidance = lf_quest_guidance_get_for_session(session);
	if (guidance == NULL)
		return;
	marks = lf_quest_guidance_get_map_marks(guidance);
	for (i = 0; marks != NULL && i < marks->len; i++) {
		const LfQuestObjective *o = (const LfQuestObjective *)g_ptr_array_index(marks, i);
		g_autoptr(LfMapMarker) marker = NULL;

		if (o->site.map_x < 0 || o->site.map_y < 0)
			continue;
		marker = lf_map_marker_new(LF_MAP_MARKER_QUEST, o->text);
		marker->id = o->uid;
		lf_map_marker_set_map_point(marker, (gdouble)o->site.map_x + 0.5, (gdouble)o->site.map_y + 0.5);
		g_ptr_array_add(self->markers, g_steal_pointer(&marker));
	}

	targets = lf_quest_guidance_get_space_targets(guidance, &n_floats);
	for (i = 0; targets != NULL && i + 2 < n_floats; i += 3) {
		g_autoptr(LfMapMarker) marker = NULL;

		marker = lf_map_marker_new(LF_MAP_MARKER_QUEST, "Quest");
		lf_map_marker_set_position(marker, self->space, &targets[i]);
		if (self->has_player)
			lf_map_marker_set_map_point(marker, (gdouble)self->player_x + 0.5,
			                            (gdouble)self->player_y + 0.5);
		g_ptr_array_add(self->markers, g_steal_pointer(&marker));
	}

	/* the town's quest buildings, at their name plates' engine positions */
	if (self->town != NULL && self->town_region >= 0) {
		g_autoptr(GArray) keys = NULL;
		guint count;
		guint b;
		guint height;
		guint width;

		keys = lf_quest_guidance_get_building_marks(guidance, self->town_region, self->town_index);
		count = lf_exterior_automap_get_building_count(self->town);
		lf_exterior_automap_get_size(self->town, &width, &height);
		for (b = 0; keys != NULL && keys->len > 0 && b < count; b++) {
			const LfExteriorAutomapBuilding *building;
			gint key;
			guint k;

			building = lf_exterior_automap_get_building(self->town, b);
			if (building == NULL)
				continue;
			key = lf_building_directory_make_key(building->key.block_x, building->key.block_y,
			                                     building->key.record);
			for (k = 0; k < keys->len; k++) {
				g_autoptr(LfMapMarker) marker = NULL;
				gfloat position[3];
				gfloat north;

				if (g_array_index(keys, gint, k) != key)
					continue;
				/* the inverse of lf_exterior_automap_engine_to_layout() */
				north = ((gfloat)(height * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS) - building->y) /
				        (gfloat)LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS * LF_RMB_SIDE;
				position[0] = self->town_origin[0] +
				              building->x / (gfloat)LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS * LF_RMB_SIDE;
				position[1] = self->town_origin[1];
				position[2] = self->town_origin[2] - north;
				marker = lf_map_marker_new(LF_MAP_MARKER_QUEST, "Quest");
				lf_map_marker_set_position(marker, "exterior", position);
				lf_map_marker_set_map_point(marker, (gdouble)self->town_x + 0.5,
				                            (gdouble)self->town_y + 0.5);
				g_ptr_array_add(self->markers, g_steal_pointer(&marker));
				break;
			}
		}
	}
}

/* the automap's notes and entrance in the current space */
static void
collect_automap(LfMapModel *self)
{
	gfloat position[3];
	gboolean discovered;
	guint count;
	guint i;

	if (self->automap == NULL || self->geometry == NULL || self->space == NULL)
		return;
	count = lf_automap_get_note_count(self->automap);
	for (i = 0; i < count; i++) {
		g_autoptr(LfMapMarker) marker = NULL;
		const gchar *text;
		guint id;

		text = lf_automap_get_note(self->automap, i, &id, position);
		if (text == NULL)
			continue;
		marker = lf_map_marker_new(LF_MAP_MARKER_NOTE, text);
		marker->id = id;
		lf_map_marker_set_position(marker, self->space, position);
		g_ptr_array_add(self->markers, g_steal_pointer(&marker));
	}
	discovered = FALSE;
	if (lf_automap_get_entrance(self->automap, position, &discovered) && discovered) {
		g_autoptr(LfMapMarker) marker = NULL;

		marker = lf_map_marker_new(LF_MAP_MARKER_ENTRANCE, "Entrance");
		lf_map_marker_set_position(marker, self->space, position);
		g_ptr_array_add(self->markers, g_steal_pointer(&marker));
	}
}

/* the personal map pins (M8, U8.8): on the world at their location, and
 * where they resolve in the player's space */
static void
collect_pins(
	LfMapModel *self,
	LfSession  *session
){
	g_autoptr(GPtrArray) pins = NULL;
	LfMapPins *store;
	guint i;

	store = lf_map_pins_get_for_session(session);
	if (store == NULL)
		return;
	pins = lf_map_pins_list(store);
	for (i = 0; pins != NULL && i < pins->len; i++) {
		const LfMapPin *pin = (const LfMapPin *)g_ptr_array_index(pins, i);
		g_autoptr(LfMapMarker) marker = NULL;
		gfloat position[3];

		marker = lf_map_marker_new(LF_MAP_MARKER_PIN, pin->name);
		marker->id = pin->id;
		if (pin->map_x >= 0 && pin->map_y >= 0)
			lf_map_marker_set_map_point(marker, (gdouble)pin->map_x + 0.5, (gdouble)pin->map_y + 0.5);
		if (lf_map_pins_resolve(store, session, pin->id, position))
			lf_map_marker_set_position(marker, self->space, position);
		if (marker->has_map_point || marker->has_position)
			g_ptr_array_add(self->markers, g_steal_pointer(&marker));
	}
}

/* the town's layout: rebuilt only for another location */
static void
refresh_town(
	LfMapModel *self,
	LfWorld    *world,
	LfLocation *location,
	gint        map_x,
	gint        map_y
){
	LfOverworld *overworld;
	gfloat origin[3];
	gint region;
	gint index;

	overworld = lf_world_get_overworld(world);
	if (location == NULL || overworld == NULL || lf_location_get_width(location) == 0 ||
	    lf_location_get_height(location) == 0 ||
	    !lf_overworld_get_pixel_scene_origin(overworld, map_x, map_y, origin)) {
		self->town_region = -1;
		self->town_index = -1;
		lf_map_model_set_town(self, NULL, NULL, -1, -1);
		return;
	}
	region = (gint)lf_location_get_region_index(location);
	index = (gint)lf_location_get_location_index(location);
	if (self->town == NULL || self->town_region != region || self->town_index != index) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfExteriorAutomap) town = NULL;

		{
			LfClimateSettings settings;
			LfBuildOptions options;
			gboolean from_ship;

			lf_location_get_climate_settings(location, &settings);
			lf_build_options_from_climate(&options, &settings, LF_CLIMATE_SEASON_SUMMER);
			from_ship = lf_overworld_get_from_ship(overworld);
			lf_build_options_apply_exteriors(&options, lf_world_get_config(world), from_ship);
			town = lf_exterior_automap_new_matched(lf_world_get_blocks(world), location,
			                                      options.exterior_mode, options.climate,
			                                      from_ship, &error);
		}
		if (town == NULL) {
			g_debug("map: no town layout: %s", error != NULL ? error->message : "?");
			lf_map_model_set_town(self, NULL, NULL, -1, -1);
			return;
		}
		self->town_region = region;
		self->town_index = index;
		lf_map_model_set_town(self, town, origin, map_x, map_y);
		return;
	}
	lf_map_model_set_town(self, self->town, origin, map_x, map_y);
}

gboolean
lf_map_model_refresh(
	LfMapModel *self,
	LfSession  *session
){
	g_autofree gchar *space = NULL;
	LfWorld *world;
	LfLocation *location;
	LfSpace where;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;
	gint map_x;
	gint map_y;
	gboolean has_pixel;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return FALSE;

	/* where the player is */
	where = lf_world_get_space(world);
	has_pixel = lf_world_get_map_pixel(world, &map_x, &map_y);
	if (!has_pixel)
		map_x = map_y = -1;
	location = lf_world_get_location(world);
	space = lf_world_get_space_key(world);
	lf_session_get_player_position(session, feet);
	yaw = 0.0f;
	pitch = 0.0f;
	lf_session_get_player_look(session, &yaw, &pitch);
	lf_map_model_set_context(self, lf_map_context_from_space(
		where, location != NULL && lf_location_get_width(location) > 0));
	lf_map_model_set_player(self, map_x, map_y, space, feet, lf_exterior_automap_heading(yaw));

	/* the world's places and regions */
	if (lf_world_get_maps(world) != NULL) {
		lf_map_model_load_places(self, lf_world_get_maps(world), lf_travel_get_for_session(session));
		lf_map_model_load_regions(self, lf_world_get_maps(world));
	}

	/* M10 (U10.5): the roads of U10.2, once the session has built them
	 * (travel.roads); the map never builds them itself (seconds of work) */
	{
		LfJourney *journey;

		journey = lf_journey_get_for_session(session);
		if (journey != NULL && lf_journey_get_roads(journey) != NULL)
			lf_map_model_set_roads(self, lf_journey_get_roads(journey));
	}
	/* M15 (U15.2): the sea lanes known, while sea.lanes is on */
	{
		g_autoptr(GArray) lanes = NULL;
		LfNaval *naval;
		gboolean enabled;
		gboolean on;

		naval = lf_naval_get_for_session(session);
		enabled = FALSE;
		on = FALSE;
		if (naval != NULL && lf_session_get_config(session) != NULL)
			g_object_get(lf_session_get_config(session), "sea-enabled", &enabled, "sea-lanes", &on, NULL);
		if (naval != NULL && enabled && on)
			lanes = lf_naval_get_lane_segments(naval);
		lf_map_model_set_sea_lanes(self, lanes);
	}

	/* M14 (U14.2): the weather fronts over the land, with weather.fronts */
	{
		LfAtmosphere *atmosphere;
		LfWorldTime *clock;
		gboolean fronts;

		fronts = FALSE;
		if (lf_session_get_config(session) != NULL)
			g_object_get(lf_session_get_config(session), "weather-fronts", &fronts, NULL);
		atmosphere = lf_atmosphere_get_for_session(session);
		clock = lf_session_get_world_time(session);
		if (fronts && atmosphere != NULL && clock != NULL)
			lf_map_model_set_weather(self, atmosphere, lf_world_time_get_season(clock),
			                         (gint64)(lf_world_time_to_classic(clock) / 1440u));
		else
			lf_map_model_set_weather(self, NULL, LF_WORLD_SEASON_SUMMER, 0);
	}

	/* the town and the dungeon */
	if (self->context == LF_MAP_CONTEXT_TOWN)
		refresh_town(self, world, location, map_x, map_y);
	else if (self->town != NULL)
		lf_map_model_set_town(self, NULL, NULL, -1, -1);
	if (self->context == LF_MAP_CONTEXT_DUNGEON || self->context == LF_MAP_CONTEXT_BUILDING) {
		LfAutomap *automap;

		automap = lf_session_get_automap(session);
		/* one discovery pass from where the player stands, as the classic
		 * automap window does when it opens */
		if (automap != NULL && lf_session_get_player_motor(session) != NULL &&
		    !lf_session_is_player_dead(session)) {
			gfloat eye[3];

			lf_player_motor_get_eye_position(lf_session_get_player_motor(session), eye);
			lf_automap_scan(automap, eye, yaw, pitch, lf_world_get_collision(world));
		}
		lf_map_model_set_dungeon(self, automap != NULL ? lf_automap_get_geometry(automap) : NULL,
		                         automap, map_x, map_y);
	} else if (self->geometry != NULL) {
		lf_map_model_set_dungeon(self, NULL, NULL, -1, -1);
	}

	/* the markers: built-in sources, then the added ones */
	lf_map_model_clear_markers(self);
	collect_quests(self, session);
	collect_automap(self);
	collect_pins(self, session);
	for (i = 0; i < self->sources->len; i++) {
		Source *source = &g_array_index(self->sources, Source, i);

		source->func(self, session, source->user_data);
	}
	changed(self);
	return TRUE;
}
