/*
 * lf-travel.c - fast travel: plan, pay, pass the time, arrive
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * DaggerfallTravelPopUp (OnPush's transport, enoughGoldCheck,
 * DeductFastTravelGold, performFastTravel), DaggerfallUI's travel map
 * opening rules, GameManager.AreEnemiesNearby's distance, PlayerGPS's
 * discovered locations and StreamingWorld.PositionPlayerToLocation
 * (DirectionFromStartMarker), and the guild benefits of OnPush and
 * UpdateLabels (GuildManager.FreeShipTravel, FastTravel,
 * KnightlyOrder.FreeTavernRooms; M6 integration).  The arrival side is drawn from the
 * session's random source instead of DFU's clock-seeded one.  See
 * docs/travel/fast-travel.org and docs/licenses.org.
 */

#include "librefall.h"
#include "travel/lf-travel.h"
#include "travel/lf-encounters.h"
#include "entity/lf-progression-private.h"

#include <errno.h>
#include <string.h>

/* DaggerfallDateTime.DuskHour */
#define DUSK_HOUR (18)

/* DFU Transportation: Small_cart 0, Horse 1 */
#define TRANSPORT_CART  (0)
#define TRANSPORT_HORSE (1)

/* buildings can touch a block's edge: a tenth of a block outside */
#define EDGE_EXTRA (LF_RMB_SIDE * 0.1f)

struct _LfTravel {
	GObject          parent_instance;

	gboolean         encounters;     /* trips can be interrupted */
	gboolean         owns_ship;
	gboolean         ship_passage;
	gboolean         reveal_all;
	GHashTable      *discovered;     /* GUINT_TO_POINTER(pixel id + 1) set */
	LfTravelOptions  choices;        /* the popup's last toggles */
};

enum {
	SIGNAL_TRAVELLED,
	SIGNAL_DISCOVERED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfTravel, lf_travel, G_TYPE_OBJECT)

static void
lf_travel_finalize(GObject *object)
{
	LfTravel *self;

	self = LF_TRAVEL(object);
	g_hash_table_unref(self->discovered);
	G_OBJECT_CLASS(lf_travel_parent_class)->finalize(object);
}

static void
lf_travel_class_init(LfTravelClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->finalize = lf_travel_finalize;

	signals[SIGNAL_TRAVELLED] = g_signal_new("travelled", G_TYPE_FROM_CLASS(klass),
	                                         G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 1, G_TYPE_POINTER);
	signals[SIGNAL_DISCOVERED] = g_signal_new("discovered", G_TYPE_FROM_CLASS(klass),
	                                          G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                          G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
}

static void
lf_travel_init(LfTravel *self)
{
	self->ship_passage = TRUE;
	self->discovered = g_hash_table_new(g_direct_hash, g_direct_equal);
	lf_travel_options_init(&self->choices);
}

LfTravel *
lf_travel_new(void)
{
	return (LfTravel *)g_object_new(LF_TYPE_TRAVEL, NULL);
}

/* the session owns its fast travel (lf_session_get_travel()) */
LfTravel *
lf_travel_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return lf_session_get_travel(session);
}

/* --- flags --- */

void
lf_travel_set_encounters(
	LfTravel *self,
	gboolean  enabled
){
	g_return_if_fail(LF_IS_TRAVEL(self));

	self->encounters = enabled;
}

gboolean
lf_travel_get_encounters(LfTravel *self)
{
	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);

	return self->encounters;
}

void
lf_travel_set_owns_ship(
	LfTravel *self,
	gboolean  owns
){
	g_return_if_fail(LF_IS_TRAVEL(self));

	self->owns_ship = owns;
}

gboolean
lf_travel_get_owns_ship(LfTravel *self)
{
	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);

	return self->owns_ship;
}

void
lf_travel_set_ship_passage(
	LfTravel *self,
	gboolean  allowed
){
	g_return_if_fail(LF_IS_TRAVEL(self));

	self->ship_passage = allowed;
}

gboolean
lf_travel_get_ship_passage(LfTravel *self)
{
	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);

	return self->ship_passage;
}

void
lf_travel_set_reveal_all(
	LfTravel *self,
	gboolean  reveal
){
	g_return_if_fail(LF_IS_TRAVEL(self));

	self->reveal_all = reveal;
}

gboolean
lf_travel_get_reveal_all(LfTravel *self)
{
	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);

	return self->reveal_all;
}

void
lf_travel_get_choices(
	LfTravel        *self,
	LfTravelOptions *out_choices
){
	g_return_if_fail(LF_IS_TRAVEL(self));
	g_return_if_fail(out_choices != NULL);

	*out_choices = self->choices;
}

void
lf_travel_set_choices(
	LfTravel              *self,
	const LfTravelOptions *choices
){
	g_return_if_fail(LF_IS_TRAVEL(self));
	g_return_if_fail(choices != NULL);

	self->choices.speed_cautious = choices->speed_cautious;
	self->choices.sleep_inn = choices->sleep_inn;
	self->choices.travel_ship = choices->travel_ship;
}

/* --- discovery --- */

/* the set stores pixel id + 1 so pixel (0, 0) is not NULL */
static gpointer
pixel_key(
	gint map_x,
	gint map_y
){
	return GUINT_TO_POINTER((guint)lf_map_coords_get_map_pixel_id(map_x, map_y) + 1u);
}

void
lf_travel_discover(
	LfTravel *self,
	gint      map_x,
	gint      map_y
){
	g_return_if_fail(LF_IS_TRAVEL(self));

	if (map_x < 0 || map_x >= LF_MAP_PIXEL_WIDTH || map_y < 0 || map_y >= LF_MAP_PIXEL_HEIGHT)
		return;
	/* only a first discovery is news */
	if (g_hash_table_add(self->discovered, pixel_key(map_x, map_y)))
		g_signal_emit(self, signals[SIGNAL_DISCOVERED], 0, map_x, map_y);
}

gboolean
lf_travel_is_discovered(
	LfTravel                *self,
	const LfLocationSummary *summary
){
	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);
	g_return_val_if_fail(summary != NULL, FALSE);

	return self->reveal_all || summary->discovered ||
	       g_hash_table_contains(self->discovered,
	                             pixel_key(summary->map_pixel_x, summary->map_pixel_y));
}

guint
lf_travel_get_discovered_count(LfTravel *self)
{
	g_return_val_if_fail(LF_IS_TRAVEL(self), 0);

	return g_hash_table_size(self->discovered);
}

/* --- the player --- */

gboolean
lf_travel_get_player_pixel(
	LfSession *session,
	gint      *out_x,
	gint      *out_y
){
	LfWorld *world;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	world = lf_session_get_world(session);
	return world != NULL && lf_world_get_map_pixel(world, out_x, out_y);
}

/*
 * guild_benefits:
 * M6 integration, the guild memberships' travel benefits
 * (DaggerfallTravelPopUp.OnPush and TravelTimeCalculator): free passage
 * on ships (GuildManager.FreeShipTravel), free inns for a knightly
 * order's members (KnightlyOrder.FreeTavernRooms, by the region the
 * player is in), and, with @minutes, the trip shortened by every
 * membership in turn (GuildManager.FastTravel).
 */
static gint
guild_benefits(
	LfSession       *session,
	LfTravelOptions *options,
	gint             minutes
){
	g_autoptr(GArray) memberships = NULL;
	LfGuildManager *guilds;
	LfGuild *knight;
	guint i;

	guilds = lf_session_get_guilds(session);
	if (guilds == NULL)
		return minutes;
	memberships = lf_guild_manager_get_memberships(guilds);
	for (i = 0; memberships != NULL && i < memberships->len; i++) {
		LfGuild *guild;

		guild = lf_guild_manager_get_guild(guilds, g_array_index(memberships, gint, i));
		if (guild == NULL)
			continue;
		if (options != NULL && lf_guild_free_ship_travel(guild))
			options->has_ship = TRUE;
		if (minutes >= 0)
			minutes = lf_guild_fast_travel(guild, minutes);
	}
	knight = lf_guild_manager_get_membership(guilds, LF_GUILD_KIND_KNIGHTLY_ORDER);
	if (options != NULL && knight != NULL &&
	    lf_guild_free_tavern_rooms(knight, lf_crime_get_player_region(session)))
		options->free_tavern_rooms = TRUE;
	return minutes;
}

void
lf_travel_fill_player_options(
	LfTravel        *self,
	LfSession       *session,
	LfTravelOptions *options
){
	LfPlayer *player;
	LfItemCollection *items;
	guint i;

	g_return_if_fail(LF_IS_TRAVEL(self));
	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(options != NULL);

	options->has_horse = FALSE;
	options->has_cart = FALSE;
	options->has_ship = self->owns_ship;
	(void)guild_benefits(session, options, -1);

	player = lf_session_get_player(session);
	items = player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
	if (items == NULL)
		return;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (item == NULL || lf_item_get_group(item) != LF_ITEM_GROUP_TRANSPORTATION)
			continue;
		if (lf_item_get_group_index(item) == TRANSPORT_HORSE)
			options->has_horse = TRUE;
		else if (lf_item_get_group_index(item) == TRANSPORT_CART)
			options->has_cart = TRUE;
	}
}

/* the player's career, or NULL */
static LfCareer *
player_career(LfSession *session)
{
	LfPlayer *player;

	player = lf_session_get_player(session);
	return player != NULL ? lf_entity_get_career(LF_ENTITY(player)) : NULL;
}

gboolean
lf_travel_check_can_travel(
	LfSession  *session,
	GError    **error
){
	LfWorld *world;
	LfWorldTime *clock;
	LfCareer *career;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "travel: the world is not ready");
		return FALSE;
	}
	if (lf_session_is_player_dead(session) || lf_spirit_session_is_ghost(session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "travel: the player is dead");
		return FALSE;
	}
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "travel: you cannot travel indoors");
		return FALSE;
	}
	if (lf_progression_enemy_near(session, LF_TRAVEL_ENEMY_RANGE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "travel: you cannot travel with enemies nearby");
		return FALSE;
	}
	career = player_career(session);
	clock = lf_session_get_world_time(session);
	/* M7 (special lane request 7): a vampire may not travel by day (DFU
	 * VampirismEffect.CheckFastTravel) */
	if (lf_session_get_player(session) != NULL &&
	    lf_entity_get_effects(LF_ENTITY(lf_session_get_player(session))) != NULL) {
		LfCurseRefusal refusal;

		refusal = lf_curses_check_fast_travel(lf_entity_get_effects(LF_ENTITY(lf_session_get_player(session))),
		                                      clock);
		if (refusal != LF_CURSE_REFUSAL_NONE) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "travel: %s",
			            lf_curses_refusal_message(refusal) != NULL ? lf_curses_refusal_message(refusal)
			                                                      : "the sunlight would burn you");
			return FALSE;
		}
	}
	if (career != NULL && career->damage_from_sunlight && clock != NULL &&
	    lf_world_time_is_day(clock)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "travel: the sunlight would burn you; wait for the night");
		return FALSE;
	}
	return TRUE;
}

/* --- planning --- */

/* G9: is the location at a map pixel a port town (none: not) */
static gboolean
pixel_is_port(
	LfMapsFile *maps,
	gint        x,
	gint        y
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	gboolean port;
	guint region;
	guint index;

	if (maps == NULL || !lf_maps_file_find_location_at_map_pixel(maps, x, y, &region, &index, &error))
		return FALSE;
	location = lf_maps_file_get_location(maps, region, index, NULL);
	if (location == NULL)
		return FALSE;
	port = lf_location_is_port_town(location);
	lf_location_unref(location);
	return port;
}

gboolean
lf_travel_plan(
	LfTravel               *self,
	LfSession              *session,
	gint                    to_x,
	gint                    to_y,
	const LfTravelOptions  *choices,
	LfTravelPlan           *out_plan,
	GError                **error
){
	LfTravelOptions options;
	LfWorld *world;
	gint from_x;
	gint from_y;

	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(out_plan != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (to_x < 0 || to_x >= LF_MAP_PIXEL_WIDTH || to_y < 0 || to_y >= LF_MAP_PIXEL_HEIGHT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "travel: map pixel (%d, %d) is off the map", to_x, to_y);
		return FALSE;
	}
	world = lf_session_get_world(session);
	if (!lf_travel_get_player_pixel(session, &from_x, &from_y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "travel: the world is not ready");
		return FALSE;
	}

	if (choices != NULL)
		options = *choices;
	else
		options = self->choices;
	lf_travel_fill_player_options(self, session, &options);
	if (options.travel_ship && !options.has_ship && !self->ship_passage) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "travel: you have no ship to sail");
		return FALSE;
	}
	/* G9: Roleplay and Realism's ship ports (travel.ship-ports): a ship,
	 * hired or owned, sails only from a port town to a port town */
	if (options.travel_ship && lf_session_get_config(session) != NULL) {
		gboolean ports;

		ports = FALSE;
		g_object_get(lf_session_get_config(session), "travel-ship-ports", &ports, NULL);
		if (ports && !pixel_is_port(lf_world_get_maps(world), from_x, from_y)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "travel: ships sail only from a port town; there is no harbour here");
			return FALSE;
		}
		if (ports && !pixel_is_port(lf_world_get_maps(world), to_x, to_y)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "travel: ships sail only to a port town; travel there by land");
			return FALSE;
		}
	}

	lf_travel_plan_compute(lf_world_get_maps(world), from_x, from_y, to_x, to_y, &options,
	                       out_plan);
	/* the guilds' fast travel shortens the trip before it is priced */
	{
		gint minutes;

		minutes = guild_benefits(session, NULL, out_plan->minutes);
		if (minutes != out_plan->minutes) {
			out_plan->minutes = minutes;
			out_plan->days = lf_travel_time_days(minutes);
			lf_travel_time_calculate_cost(minutes, out_plan->ocean_pixels, &options,
			                              &out_plan->pieces_cost, &out_plan->total_cost);
		}
	}
	return TRUE;
}

gboolean
lf_travel_can_afford(
	LfSession          *session,
	const LfTravelPlan *plan
){
	LfPlayer *player;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(plan != NULL, FALSE);

	if (plan->total_cost <= 0)
		return TRUE;
	player = lf_session_get_player(session);
	return player != NULL && lf_entity_get_gold(LF_ENTITY(player)) >= plan->total_cost &&
	       lf_entity_get_gold(LF_ENTITY(player)) >= plan->pieces_cost;
}

/* --- arrival --- */

/*
 * choose_side:
 * PositionPlayerToLocation's side: random without a travel origin, else
 * the travel direction picks the side facing the traveller, the
 * squarer side with probability proportional to its share of the
 * distance.  World X grows east like map X; world Z grows north, map Y
 * south.
 */
static gint
choose_side(
	const LfTravelPlan *plan,
	LfRandom           *random
){
	gint delta_x;
	gint delta_z;
	gint px;
	gint pz;
	gint roll;

	delta_x = plan->to_x - plan->from_x;
	delta_z = plan->from_y - plan->to_y;
	if (delta_x == 0 && delta_z == 0)
		return lf_random_range(random, 0, 4);

	px = ABS(delta_x);
	pz = ABS(delta_z);
	roll = lf_random_range(random, 0, px + pz);
	if (px > pz) {
		if (roll < px)
			return delta_x > 0 ? 3 : 2;
		return delta_z > 0 ? 1 : 0;
	}
	if (roll < pz)
		return delta_z > 0 ? 1 : 0;
	return delta_x > 0 ? 3 : 2;
}

/*
 * position_at_location:
 * StreamingWorld.PositionPlayerToLocation in engine space: the scene's
 * origin is the location's south-west corner, its blocks run east (+X)
 * and north (-Z).  The player stands a tenth of a block outside the
 * chosen side's middle, facing the location (yaw 0 looks south, +Z), or
 * for towns (and the player's ships) on the start marker nearest to
 * that spot.  Returns the side, or -1 when the pixel has no location
 * scene (the world's own arrival stands).
 */
static gint
position_at_location(
	LfSession          *session,
	const LfTravelPlan *plan
){
	LfWorld *world;
	LfOverworld *overworld;
	LfLocation *location;
	LfScene *scene;
	const LfLocationSummary *summary;
	gfloat origin[3];
	gfloat centre[3];
	gfloat spot[3];
	gfloat half_w;
	gfloat half_h;
	gfloat yaw;
	gfloat ground;
	gint side;

	world = lf_session_get_world(session);
	overworld = lf_world_get_overworld(world);
	location = lf_world_get_location(world);
	if (overworld == NULL || location == NULL)
		return -1;
	summary = lf_location_get_summary(location);
	if (summary->map_pixel_x != plan->to_x || summary->map_pixel_y != plan->to_y)
		return -1;
	scene = lf_overworld_get_pixel_scene(overworld, plan->to_x, plan->to_y);
	if (scene == NULL ||
	    !lf_overworld_get_pixel_scene_origin(overworld, plan->to_x, plan->to_y, origin))
		return -1;

	/* --- 1. the side and its middle --- */
	half_w = (gfloat)lf_location_get_width(location) * 0.5f * LF_RMB_SIDE;
	half_h = (gfloat)lf_location_get_height(location) * 0.5f * LF_RMB_SIDE;
	centre[0] = origin[0] + half_w;
	centre[1] = origin[1];
	centre[2] = origin[2] - half_h;
	memcpy(spot, centre, sizeof(spot));

	side = choose_side(plan, lf_session_get_random(session));
	switch (side) {
	case 0:   /* north, facing south */
		spot[2] -= half_h + EDGE_EXTRA;
		yaw = 0.0f;
		break;
	case 1:   /* south, facing north */
		spot[2] += half_h + EDGE_EXTRA;
		yaw = 180.0f;
		break;
	case 2:   /* east, facing west */
		spot[0] += half_w + EDGE_EXTRA;
		yaw = 270.0f;
		break;
	case 3:   /* west, facing east */
	default:
		spot[0] -= half_w + EDGE_EXTRA;
		yaw = 90.0f;
		break;
	}
	if (lf_overworld_get_ground_height(overworld, spot[0], spot[2], &ground))
		spot[1] = ground;

	/* --- 2. towns: the nearest start marker (markers are at eye level) --- */
	if (summary->location_type == LF_LOCATION_TYPE_TOWN_CITY ||
	    summary->location_type == LF_LOCATION_TYPE_HOME_YOUR_SHIPS) {
		guint n;
		guint i;
		gfloat best;
		gfloat marker_feet[3];
		gboolean found;

		n = lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START);
		best = G_MAXFLOAT;
		found = FALSE;
		for (i = 0; i < n; i++) {
			gfloat marker[3];
			gfloat dx;
			gfloat dz;
			gfloat d;

			lf_scene_get_marker(scene, LF_SCENE_MARKER_START, i, marker);
			marker[0] += origin[0];
			marker[1] += origin[1] - LF_CAMERA_RIG_EYE_HEIGHT;
			marker[2] += origin[2];
			dx = marker[0] - spot[0];
			dz = marker[2] - spot[2];
			d = dx * dx + dz * dz;
			if (d < best) {
				best = d;
				memcpy(marker_feet, marker, sizeof(marker_feet));
				found = TRUE;
			}
		}
		if (found)
			memcpy(spot, marker_feet, sizeof(spot));
	}

	lf_session_teleport_player(session, spot);
	lf_session_set_player_look(session, yaw, 0.0f);
	return side;
}

/* --- the trip --- */

/* the location at a map pixel: its name and region name, or FALSE */
static gboolean
describe_pixel(
	LfMapsFile  *maps,
	gint         map_x,
	gint         map_y,
	gchar      **out_name,
	const gchar **out_region
){
	g_autoptr(LfRegion) region = NULL;
	const LfLocationSummary *summary;
	guint region_index;
	guint location_index;

	*out_name = NULL;
	*out_region = NULL;
	if (maps == NULL ||
	    !lf_maps_file_find_location_at_map_pixel(maps, map_x, map_y, &region_index,
	                                             &location_index, NULL))
		return FALSE;
	region = lf_maps_file_get_region(maps, region_index, NULL);
	summary = region != NULL ? lf_region_get_location(region, location_index) : NULL;
	if (summary == NULL)
		return FALSE;
	*out_name = g_strdup(summary->name);
	*out_region = lf_maps_file_get_region_name(region_index);
	return TRUE;
}

static const gchar *
transport_nick(const LfTravelOptions *options)
{
	if (options->travel_ship)
		return "ship";
	if (options->has_horse)
		return "horse";
	if (options->has_cart)
		return "cart";
	return "foot";
}

/*
 * TRAVEL_REQUEST: FALSE when a handler denied.  The gaps unit: a handler
 * may also cut the journey short at a minute of it ("interrupt-minutes",
 * 0 .. the trip's minutes; -1 or absent: no), as the sea's ambushes on a
 * ship's passage do; @out_interrupt receives it.
 */
static gboolean
ask_hook(
	LfSession          *session,
	const LfTravelPlan *plan,
	const gchar        *destination,
	const gchar        *region,
	gint               *out_interrupt
){
	g_autoptr(LfHookEvent) event = NULL;
	LfHookBus *hooks;
	LfWorldTime *clock;

	*out_interrupt = -1;
	hooks = lf_session_get_hooks(session);
	if (hooks == NULL)
		return TRUE;
	clock = lf_session_get_world_time(session);

	event = lf_hook_event_new(LF_HOOK_TRAVEL_REQUEST);
	lf_hook_event_set_string(event, "destination", destination != NULL ? destination : "");
	lf_hook_event_set_string(event, "region", region != NULL ? region : "");
	lf_hook_event_set_int(event, "map-x", plan->to_x);
	lf_hook_event_set_int(event, "map-y", plan->to_y);
	lf_hook_event_set_int(event, "from-x", plan->from_x);
	lf_hook_event_set_int(event, "from-y", plan->from_y);
	lf_hook_event_set_int(event, "hour", clock != NULL ? lf_world_time_get_hour(clock) : 0);
	lf_hook_event_set_string(event, "mode", "fast");
	lf_hook_event_set_int(event, "minutes", plan->minutes);
	lf_hook_event_set_int(event, "days", plan->days);
	lf_hook_event_set_int(event, "cost", plan->total_cost);
	lf_hook_event_set_string(event, "speed",
	                         plan->options.speed_cautious ? "cautious" : "reckless");
	lf_hook_event_set_string(event, "sleep", plan->options.sleep_inn ? "inn" : "camp");
	lf_hook_event_set_string(event, "transport", transport_nick(&plan->options));
	lf_hook_event_set_int(event, "interrupt-minutes", -1);
	if (!lf_hook_bus_emit(hooks, event))
		return FALSE;
	*out_interrupt = (gint)CLAMP(lf_hook_event_get_int(event, "interrupt-minutes", -1), -1,
	                             (gint64)G_MAXINT);
	return TRUE;
}

/*
 * pass_time:
 * performFastTravel's clock: the trip, then the arrival hour rules
 * (sunlight-harmed characters after dusk, cautious travellers after
 * 07:10 instead of at night).  @clock is the session's own, or a copy
 * when a trip is only measured.
 */
static void
pass_time(
	LfSession          *session,
	LfWorldTime        *clock,
	const LfTravelPlan *plan,
	gint                minutes
){
	LfCareer *career;
	gint hour;
	gint minute;
	gdouble second;

	lf_world_time_raise_time(clock, (gdouble)minutes * 60.0);

	hour = lf_world_time_get_hour(clock);
	minute = lf_world_time_get_minute(clock);
	second = lf_world_time_get_second(clock);
	career = player_career(session);
	if (career != NULL && career->damage_from_sunlight) {
		if (lf_world_time_is_day(clock))
			lf_world_time_raise_time(clock, (gdouble)((DUSK_HOUR - hour) * 3600));
	} else if (plan->options.speed_cautious) {
		if (hour < 7 || (hour == 7 && minute < 10))
			lf_world_time_raise_time(clock, (gdouble)((7 - hour) * 3600 + (10 - minute) * 60) -
			                                second);
		else if (hour > 17)
			lf_world_time_raise_time(clock, (gdouble)((31 - hour) * 3600 + (10 - minute) * 60) -
			                                second);
	}
}

guint64
lf_travel_get_trip_seconds(
	LfSession          *session,
	const LfTravelPlan *plan
){
	g_autoptr(LfWorldTime) scratch = NULL;
	LfWorldTime *clock;
	guint64 now;

	g_return_val_if_fail(LF_IS_SESSION(session), 0);
	g_return_val_if_fail(plan != NULL, 0);

	clock = lf_session_get_world_time(session);
	if (clock == NULL)
		return (guint64)MAX(plan->minutes, 0) * 60;
	now = lf_world_time_to_seconds(clock);
	scratch = lf_world_time_new();
	lf_world_time_from_seconds(scratch, now);
	pass_time(session, scratch, plan, plan->minutes);
	return lf_world_time_to_seconds(scratch) - now;
}

/* a cautious arrival is rested */
static void
rest_player(LfSession *session)
{
	LfPlayer *player;
	LfEntity *entity;
	LfCareer *career;

	player = lf_session_get_player(session);
	if (player == NULL)
		return;
	entity = LF_ENTITY(player);
	lf_entity_set_health(entity, lf_entity_get_max_health(entity));
	lf_entity_set_fatigue(entity, lf_entity_get_max_fatigue(entity));
	career = lf_entity_get_career(entity);
	if (career == NULL || !career->no_regen_spell_points)
		lf_entity_set_magicka(entity, lf_entity_get_max_magicka(entity));
}

/*
 * execute:
 * lf_travel_execute() and, with @decided (M17: the realm planned,
 * priced and rolled the trip), lf_travel_execute_decided(): the gold
 * check, the price and the ambush roll are then @decided's.
 */
static gboolean
execute(
	LfTravel              *self,
	LfSession             *session,
	const LfTravelPlan    *plan,
	const LfTravelResult  *decided,
	LfTravelResult        *out_result,
	GError               **error
){
	g_autofree gchar *destination = NULL;
	LfTravelResult result;
	LfWorld *world;
	LfMapsFile *maps;
	LfRandom *random;
	LfPlayer *player;
	LfEncounters *encounters;
	const gchar *region;
	gint from_x;
	gint from_y;
	gint minutes;
	gint cut;

	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(plan != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- 1. the rules and a current plan --- */
	if (!lf_travel_check_can_travel(session, error))
		return FALSE;
	if (!lf_travel_get_player_pixel(session, &from_x, &from_y) || from_x != plan->from_x ||
	    from_y != plan->from_y) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "travel: the plan starts at (%d, %d), the player is elsewhere",
		            plan->from_x, plan->from_y);
		return FALSE;
	}
	world = lf_session_get_world(session);
	maps = lf_world_get_maps(world);
	random = lf_session_get_random(session);
	player = lf_session_get_player(session);
	describe_pixel(maps, plan->to_x, plan->to_y, &destination, &region);

	/* --- 2. the hook --- */
	if (!ask_hook(session, plan, destination, region, &cut)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "travel: a handler refused the trip");
		return FALSE;
	}

	/* --- 3. the gold (the realm's price was charged already) --- */
	if (decided == NULL && !lf_travel_can_afford(session, plan)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "travel: you do not have enough gold (%d needed)", plan->total_cost);
		return FALSE;
	}

	/* --- 4. an ambush on the way? --- */
	memset(&result, 0, sizeof(result));
	result.to_x = plan->to_x;
	result.to_y = plan->to_y;
	result.minutes = plan->minutes;
	result.side = -1;
	if (decided != NULL) {
		result.to_x = decided->to_x;
		result.to_y = decided->to_y;
		result.minutes = decided->minutes;
		result.interrupted = decided->interrupted;
	} else if (cut >= 0 && cut < plan->minutes) {
		/* the gaps unit: a handler cut the journey there (a sea ambush on
		 * the passage); it meets what interrupted it itself */
		result.interrupted = TRUE;
		result.minutes = lf_travel_plan_get_point(plan, maps, cut, &result.to_x, &result.to_y);
	} else if (self->encounters && random != NULL &&
	           lf_encounters_roll_travel_interruption(plan, maps, random, &minutes)) {
		result.interrupted = TRUE;
		result.minutes = lf_travel_plan_get_point(plan, maps, minutes, &result.to_x,
		                                          &result.to_y);
	}

	/* --- 5. the journey: the world first, it may fail --- */
	if (!lf_world_teleport_map_pixel(world, result.to_x, result.to_y, LF_ARRIVAL_ORIGIN, error))
		return FALSE;
	result.gold_paid = decided != NULL ? decided->gold_paid : plan->total_cost;
	if (player != NULL && result.gold_paid > 0)
		lf_entity_set_gold(LF_ENTITY(player),
		                   MAX(lf_entity_get_gold(LF_ENTITY(player)) - result.gold_paid, 0));
	if (!result.interrupted) {
		result.side = position_at_location(session, plan);
		result.at_location = result.side >= 0;
		lf_travel_discover(self, plan->to_x, plan->to_y);
	}

	/* --- 6. rest, 7. time --- */
	if (plan->options.speed_cautious)
		rest_player(session);
	if (lf_session_get_world_time(session) != NULL)
		pass_time(session, lf_session_get_world_time(session), plan, result.minutes);

	/* --- 8. no crowd on arrival, skills, the ambush --- */
	encounters = lf_encounters_get_for_session(session);
	lf_encounters_prevent_spawns(encounters, session);
	if (player != NULL && random != NULL)
		lf_player_raise_skills(player, random);
	lf_travel_set_choices(self, &plan->options);

	if (result.interrupted && decided == NULL && cut >= 0 && cut < plan->minutes) {
		/* the handler's interruption: no land encounter */
	} else if (result.interrupted) {
		g_autoptr(GError) spawn_error = NULL;

		lf_session_post_message(session, "Your journey has been interrupted.");
		if (lf_encounters_spawn(encounters, session, -1, &spawn_error) == NULL)
			g_debug("travel: no ambush after all: %s", spawn_error->message);
	}

	g_debug("travel: (%d, %d) -> (%d, %d), %d minutes, %d gold%s", plan->from_x,
	        plan->from_y, result.to_x, result.to_y, result.minutes, result.gold_paid,
	        result.interrupted ? ", interrupted" : "");
	g_signal_emit(self, signals[SIGNAL_TRAVELLED], 0, &result);
	if (out_result != NULL)
		*out_result = result;
	return TRUE;
}

gboolean
lf_travel_execute(
	LfTravel            *self,
	LfSession           *session,
	const LfTravelPlan  *plan,
	LfTravelResult      *out_result,
	GError             **error
){
	return execute(self, session, plan, NULL, out_result, error);
}

gboolean
lf_travel_execute_decided(
	LfTravel              *self,
	LfSession             *session,
	const LfTravelPlan    *plan,
	const LfTravelResult  *decided,
	LfTravelResult        *out_result,
	GError               **error
){
	g_return_val_if_fail(decided != NULL, FALSE);
	return execute(self, session, plan, decided, out_result, error);
}

gboolean
lf_travel_to_location(
	LfTravel               *self,
	LfSession              *session,
	const gchar            *region_name,
	const gchar            *location_name,
	const LfTravelOptions  *choices,
	LfTravelResult         *out_result,
	GError                **error
){
	g_autoptr(LfRegion) region = NULL;
	const LfLocationSummary *summary;
	LfTravelPlan plan;
	LfWorld *world;
	LfMapsFile *maps;
	guint region_index;
	guint location_index;

	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(location_name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	world = lf_session_get_world(session);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "travel: the world is not ready");
		return FALSE;
	}
	if (!lf_maps_file_find_location(maps, region_name, location_name, &region_index,
	                                &location_index, error))
		return FALSE;
	region = lf_maps_file_get_region(maps, region_index, error);
	if (region == NULL)
		return FALSE;
	summary = lf_region_get_location(region, location_index);
	if (summary == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "travel: %s not found", location_name);
		return FALSE;
	}
	if (!lf_travel_plan(self, session, summary->map_pixel_x, summary->map_pixel_y, choices,
	                    &plan, error))
		return FALSE;
	return lf_travel_execute(self, session, &plan, out_result, error);
}

/* the whole of @text is "x,y" or "@x,y" */
static gboolean
parse_pixel_text(
	const gchar *text,
	gint        *x,
	gint        *y
){
	const gchar *start;
	gchar *end;
	gint64 vx;
	gint64 vy;

	if (text[0] == '@')
		text++;
	start = text;
	errno = 0;
	vx = g_ascii_strtoll(text, &end, 10);
	if (errno != 0 || end == start || *end != ',')
		return FALSE;
	start = end + 1;
	errno = 0;
	vy = g_ascii_strtoll(start, &end, 10);
	if (errno != 0 || end == start || *end != '\0')
		return FALSE;
	if (vx < G_MININT || vx > G_MAXINT || vy < G_MININT || vy > G_MAXINT)
		return FALSE;
	*x = (gint)vx;
	*y = (gint)vy;
	return TRUE;
}

/* whether the location at map pixel (@x, @y) is called @name */
static gboolean
pixel_is_named(
	LfSession   *session,
	gint         x,
	gint         y,
	const gchar *name
){
	g_autoptr(LfRegion) region = NULL;
	LfWorld *world;
	LfMapsFile *maps;
	const LfLocationSummary *summary;
	guint region_index;
	guint location_index;

	world = lf_session_get_world(session);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL ||
	    !lf_maps_file_find_location_at_map_pixel(maps, x, y, &region_index, &location_index, NULL))
		return FALSE;
	region = lf_maps_file_get_region(maps, region_index, NULL);
	summary = region != NULL ? lf_region_get_location(region, location_index) : NULL;
	return summary != NULL && summary->name != NULL && g_ascii_strcasecmp(summary->name, name) == 0;
}

/* "name", "@x,y" / "x,y", or "name @x,y" */
static void
split_place(
	const gchar *place,
	gchar      **name,
	gboolean    *has_pixel,
	gint        *x,
	gint        *y
){
	const gchar *at;

	*name = NULL;
	*has_pixel = FALSE;
	*x = -1;
	*y = -1;
	if (place == NULL || place[0] == '\0')
		return;
	if (parse_pixel_text(place, x, y)) {
		*has_pixel = TRUE;
		return;
	}
	at = g_strrstr(place, " @");
	if (at != NULL && parse_pixel_text(at + 1, x, y)) {
		gchar *raw;
		gchar *trimmed;

		*has_pixel = TRUE;
		raw = g_strndup(place, (gsize)(at - place));
		trimmed = g_strstrip(raw);
		if (trimmed[0] != '\0')
			*name = g_strdup(trimmed);
		g_free(raw);
		return;
	}
	*name = g_strdup(place);
}

gchar *
lf_travel_format_destination(
	const gchar *label,
	gint         map_x,
	gint         map_y
){
	if (map_x >= 0 && map_y >= 0) {
		if (label != NULL && label[0] != '\0')
			return g_strdup_printf("%s @%d,%d", label, map_x, map_y);
		return g_strdup_printf("@%d,%d", map_x, map_y);
	}
	return g_strdup(label != NULL ? label : "");
}

gboolean
lf_travel_to_place(
	LfTravel               *self,
	LfSession              *session,
	const gchar            *region_name,
	const gchar            *place,
	const LfTravelOptions  *choices,
	LfTravelResult         *out_result,
	GError                **error
){
	g_autofree gchar *name = NULL;
	g_autoptr(GError) local = NULL;
	GError **err;
	gboolean has_pixel;
	LfTravelPlan plan;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(place != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a NULL error still has to tell a missing location from a refused
	 * trip, so the pixel is not used in place of a real location */
	err = error != NULL ? error : &local;
	split_place(place, &name, &has_pixel, &x, &y);
	/* a name many locations share (Bleeding Idol of Kynareth stands in
	 * several regions): the one at the pixel written beside it */
	if (name != NULL && has_pixel && pixel_is_named(session, x, y, name))
		g_clear_pointer(&name, g_free);
	if (name != NULL) {
		if (lf_travel_to_location(self, session, region_name, name, choices, out_result, err))
			return TRUE;
		if (!has_pixel || !g_error_matches(*err, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			if (error == NULL)
				g_clear_error(&local);
			return FALSE;
		}
		g_clear_error(err);
	}
	if (!has_pixel) {
		g_set_error(err, LF_ERROR, LF_ERROR_NOT_FOUND, "travel: %s not found",
		            place[0] != '\0' ? place : "nothing");
		if (error == NULL)
			g_clear_error(&local);
		return FALSE;
	}
	if (!lf_travel_plan(self, session, x, y, choices, &plan, err) ||
	    !lf_travel_execute(self, session, &plan, out_result, err)) {
		if (error == NULL)
			g_clear_error(&local);
		return FALSE;
	}
	return TRUE;
}

/* --- saves --- */

/* orders the discovered set's keys */
static gint
compare_keys(
	gconstpointer a,
	gconstpointer b
){
	guint ka;
	guint kb;

	ka = GPOINTER_TO_UINT(a);
	kb = GPOINTER_TO_UINT(b);
	return ka < kb ? -1 : (ka > kb ? 1 : 0);
}

GVariant *
lf_travel_save_state(LfTravel *self)
{
	GVariantBuilder builder;
	GVariantBuilder ids;
	g_autoptr(GList) keys = NULL;
	GList *l;

	g_return_val_if_fail(LF_IS_TRAVEL(self), NULL);

	/* sorted, so equal states save equal bytes */
	keys = g_hash_table_get_keys(self->discovered);
	keys = g_list_sort(keys, compare_keys);
	g_variant_builder_init(&ids, G_VARIANT_TYPE("au"));
	for (l = keys; l != NULL; l = l->next)
		g_variant_builder_add(&ids, "u", GPOINTER_TO_UINT(l->data) - 1u);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "discovered", g_variant_builder_end(&ids));
	g_variant_builder_add(&builder, "{sv}", "owns-ship", g_variant_new_boolean(self->owns_ship));
	g_variant_builder_add(&builder, "{sv}", "speed-cautious",
	                      g_variant_new_boolean(self->choices.speed_cautious));
	g_variant_builder_add(&builder, "{sv}", "sleep-inn",
	                      g_variant_new_boolean(self->choices.sleep_inn));
	g_variant_builder_add(&builder, "{sv}", "travel-ship",
	                      g_variant_new_boolean(self->choices.travel_ship));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_travel_restore_state(
	LfTravel  *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) ids = NULL;
	g_autoptr(GHashTable) discovered = NULL;
	gboolean owns_ship;
	gboolean cautious;
	gboolean inn;
	gboolean ship;
	gsize i;

	g_return_val_if_fail(LF_IS_TRAVEL(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- 1. stage --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "owns-ship", "b", &owns_ship) ||
	    !g_variant_lookup(state, "speed-cautious", "b", &cautious) ||
	    !g_variant_lookup(state, "sleep-inn", "b", &inn) ||
	    !g_variant_lookup(state, "travel-ship", "b", &ship)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "travel state: missing fields");
		return FALSE;
	}
	ids = g_variant_lookup_value(state, "discovered", G_VARIANT_TYPE("au"));
	if (ids == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "travel state: no discoveries");
		return FALSE;
	}
	discovered = g_hash_table_new(g_direct_hash, g_direct_equal);
	for (i = 0; i < g_variant_n_children(ids); i++) {
		guint32 id;

		g_variant_get_child(ids, i, "u", &id);
		if (id >= (guint32)(LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "travel state: map pixel id %u off the map", id);
			return FALSE;
		}
		g_hash_table_add(discovered, GUINT_TO_POINTER(id + 1u));
	}

	/* --- 2. apply --- */
	g_hash_table_unref(self->discovered);
	self->discovered = (GHashTable *)g_steal_pointer(&discovered);
	self->owns_ship = owns_ship;
	self->choices.speed_cautious = cautious;
	self->choices.sleep_inn = inn;
	self->choices.travel_ship = ship;
	return TRUE;
}
