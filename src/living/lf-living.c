/*
 * lf-living.c - the living world: parties on the roads, raids, and the
 * session glue of the town schedules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.6.  Re-derived from the behaviour of Daggerfall Online's
 * living roads (systems/livingWorld/trips.js, trouble.js, outlaws.js and
 * scenes/livingWorld/livingRoads.js, MIT License, Copyright (c) 2026
 * Lattymoy): parties walk the roads by day in file and camp by night,
 * caravans hire guards, trouble on the road is the party's strength
 * against the foes' with a seeded end, near parties stand in the world.
 * Ours: the parties keep state and are saved (section "living"), the
 * simulation steps the clock in slices, hostile bands become the
 * engine's own enemies when near, and the raids on towns are new.
 *
 * Hooks:
 *   pre-update      the clock's advance: lf_living_advance(), then
 *                   lf_living_update_near()
 *   activate        a caravan's people trade, a traveller greets
 *   npc-clicked     a sleeper is asleep (grab and talk)
 *   item-sold,
 *   item-bought     a caravan's purse follows its trade
 *   new-game        the roads empty
 *
 * See docs/living/roads.org and docs/living/day-plans.org.
 */

#include "librefall.h"
#include "living/lf-living-private.h"
#include "entity/lf-npc-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include "living/lf-town-damage-private.h"

#include <string.h>

#define LIVING_DATA_KEY     "lf-living"
#define LIVING_OWNER        "living"
#define ASLEEP_KEY          "lf-living-asleep"
#define RANDOM_STREAM       (0x4c6976696e67ull)   /* "Living" */
#define SLICE_SECONDS       (600.0)               /* the simulation's step */
#define PEDLAR_PURSE_MIN    (20)                  /* G2: a traveller's purse */
#define PEDLAR_PURSE_MAX    (100)
#define SPAWN_CHANCE        (25)                  /* percent an hour */
#define SPAWN_RANGE         (12)                  /* map pixels about the player */
#define TRIP_MIN            (3)                   /* map pixels between two towns */
#define TRIP_MAX            (20)
#define RAID_MIN            (4)
#define RAID_MAX            (30)
#define RAID_TARGET_RANGE   (10)                  /* map pixels about the player */
#define NEWS_RANGE          (3)                   /* map pixels: the player hears of a fight */
#define ROUTED_SECONDS      (3600.0)
#define CAMP_RADIUS         (2.5)                 /* metres */
#define FIGHT_RADIUS        (1.6)
#define FILE_SIDE           (0.6)
#define BODY_RADIUS         (0.45f)
#define BODY_HEIGHT         (1.9f)
#define HORSE_ARCHIVE       (201)
#define HORSE_RECORD        (0)
#define STATE_TYPE          "(tt(ttu)dua(uuussddiiiiuiiiba(nny))a(st)a" LF_TOWN_DAMAGE_TYPE ")"
#define GROUP_TYPE          "(uuussddiiiiuiiiba(nny))"
#define GROUP_READ          "(uuu&s&sddiiiiuiiiba(nny))"

G_DEFINE_ENUM_TYPE(LfLivingGroupKind, lf_living_group_kind,
	G_DEFINE_ENUM_VALUE(LF_LIVING_GROUP_TRAVELLER, "traveller"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_GROUP_CARAVAN, "caravan"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_GROUP_RAIDERS, "raiders"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_GROUP_BANDITS, "bandits"))

G_DEFINE_ENUM_TYPE(LfLivingGroupState, lf_living_group_state,
	G_DEFINE_ENUM_VALUE(LF_LIVING_STATE_TRAVELLING, "travelling"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_STATE_CAMPED, "camped"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_STATE_FIGHTING, "fighting"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_STATE_ARRIVED, "arrived"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_STATE_ROUTED, "routed"))

G_DEFINE_ENUM_TYPE(LfRaidOutcome, lf_raid_outcome,
	G_DEFINE_ENUM_VALUE(LF_RAID_OUTCOME_PENDING, "pending"),
	G_DEFINE_ENUM_VALUE(LF_RAID_OUTCOME_REPELLED, "repelled"),
	G_DEFINE_ENUM_VALUE(LF_RAID_OUTCOME_PLUNDERED, "plundered"))

/* the enemies hostile bands stand as (Daggerfall's class and orc mobiles) */
static const gint RAIDER_MOBILES[] = { 143, 144, 7, 12 };   /* barbarian, warrior, orc, orc sergeant */
static const gint BANDIT_MOBILES[] = { 136, 138, 141 };     /* rogue, thief, archer */

typedef struct {
	gchar          *name;
	gint            x;
	gint            y;
	LfLocationType  type;
} Town;

struct _LfLiving {
	GObject        parent_instance;

	LfSession     *session;       /* weak */
	LfHookBus     *hooks;         /* owned */
	gchar         *owner;
	gulong         tick_id;
	gulong         activate_id;
	gulong         click_id;
	gulong         sold_id;
	gulong         bought_id;
	gulong         new_game_id;

	LfRoadNetwork *roads;         /* owned override, NULL: the journey's */
	GPtrArray     *towns;         /* Town* */
	gboolean       towns_given;   /* lf_living_add_town() was used */
	gboolean       towns_read;
	GPtrArray     *groups;        /* LfLivingGroup* */
	GHashTable    *plundered;     /* town name -> guint64* world second it ends */
	LfTownDamageBook *damage;     /* the wrecked buildings and the lost people of plundered towns */
	gulong         locked_id;
	gulong         door_id;
	gint           pay_key;       /* the wrecked building the player was offered repairs of */
	gint64         pay_until;     /* monotonic microseconds the offer stands */
	LfRandom      *random;
	guint          next_id;
	guint64        clock;         /* world seconds simulated up to */
	gboolean       clock_set;
	guint64        next_raid;
	gdouble        spawn_timer;
};

enum {
	SIGNAL_GROUP_ADDED,
	SIGNAL_GROUP_REMOVED,
	SIGNAL_RAID_ANNOUNCED,
	SIGNAL_TRADE_REQUESTED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfLiving, lf_living, G_TYPE_OBJECT)

static void
town_free(gpointer data)
{
	Town *town;

	town = (Town *)data;
	g_free(town->name);
	g_free(town);
}

static void
lf_living_dispose(GObject *object)
{
	LfLiving *self;

	self = LF_LIVING(object);
	/* gaps (G10): the world no longer asks this object for burnt buildings */
	if (self->session != NULL && lf_session_get_world(self->session) != NULL)
		lf_world_set_building_tint(lf_session_get_world(self->session), NULL, NULL);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_living_parent_class)->dispose(object);
}

/* gaps (G10): the burnt look.  A wrecked building's models are drawn
 * charred (a dark brown multiply) when the town's scene is built; with
 * living.burnt-look off, or for a standing building, nothing changes.  The
 * scene is built when the player comes near, so a raid's wreck shows the
 * next time the town streams in; a repair shows the same way. */
static gboolean
wrecked_tint(
	const gchar *location,
	guint        block_x,
	guint        block_y,
	guint        record,
	guint8      *rgb,
	gpointer     user_data
){
	LfLiving *self;
	gboolean enabled;

	self = LF_LIVING(user_data);
	enabled = TRUE;
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), "living-burnt-look", &enabled, NULL);
	if (!enabled || !lf_town_damage_book_is_wrecked(self->damage, location,
	                                                lf_building_directory_make_key(block_x, block_y, record)))
		return FALSE;
	rgb[0] = 70;
	rgb[1] = 58;
	rgb[2] = 52;
	return TRUE;
}

static void
lf_living_finalize(GObject *object)
{
	LfLiving *self;

	self = LF_LIVING(object);
	g_free(self->owner);
	g_clear_object(&self->roads);
	g_ptr_array_unref(self->towns);
	g_ptr_array_unref(self->groups);
	g_hash_table_unref(self->plundered);
	lf_town_damage_book_free(self->damage);
	g_clear_object(&self->random);
	G_OBJECT_CLASS(lf_living_parent_class)->finalize(object);
}

static void
lf_living_class_init(LfLivingClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_living_dispose;
	object_class->finalize = lf_living_finalize;

	signals[SIGNAL_GROUP_ADDED] = g_signal_new("group-added", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                           0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_LIVING_GROUP);
	signals[SIGNAL_GROUP_REMOVED] = g_signal_new("group-removed", G_TYPE_FROM_CLASS(klass),
	                                             G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1,
	                                             LF_TYPE_LIVING_GROUP);
	signals[SIGNAL_RAID_ANNOUNCED] = g_signal_new("raid-announced", G_TYPE_FROM_CLASS(klass),
	                                              G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2,
	                                              LF_TYPE_LIVING_GROUP, G_TYPE_STRING);
	signals[SIGNAL_TRADE_REQUESTED] = g_signal_new("trade-requested", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
	                                               LF_TYPE_LIVING_GROUP, G_TYPE_INT, G_TYPE_BOOLEAN);
}

static void
lf_living_init(LfLiving *self)
{
	self->towns = g_ptr_array_new_with_free_func(town_free);
	self->groups = g_ptr_array_new_with_free_func(g_object_unref);
	self->plundered = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->damage = lf_town_damage_book_new();
	self->pay_key = -1;
	self->random = lf_random_new(RANDOM_STREAM);
	self->next_id = 1;
}

/* =========================================================================
 * Small helpers
 * ========================================================================= */

static LfConfig *
config_of(LfLiving *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gboolean
config_bool(
	LfLiving    *self,
	const gchar *name
){
	gboolean value;

	if (config_of(self) == NULL)
		return FALSE;
	g_object_get(config_of(self), name, &value, NULL);
	return value;
}

static gint
config_int(
	LfLiving    *self,
	const gchar *name,
	gint         fallback
){
	gint value;

	if (config_of(self) == NULL)
		return fallback;
	g_object_get(config_of(self), name, &value, NULL);
	return value;
}

static void
post(
	LfLiving    *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* the hour of a world second */
static gint
hour_of(guint64 seconds)
{
	return (gint)((seconds / 3600u) % 24u);
}

static gboolean
is_hostile(LfLivingGroup *group)
{
	return group->kind == LF_LIVING_GROUP_RAIDERS || group->kind == LF_LIVING_GROUP_BANDITS;
}

/* metres a second in world units */
static gdouble
speed_of(LfLivingGroup *group)
{
	gdouble metres;

	switch (group->kind) {
	case LF_LIVING_GROUP_CARAVAN:
		metres = LF_LIVING_WALK_SPEED * 0.85;
		break;
	case LF_LIVING_GROUP_RAIDERS:
		metres = LF_LIVING_WALK_SPEED * 1.2;
		break;
	default:
		metres = LF_LIVING_WALK_SPEED;
		break;
	}
	return metres / (gdouble)LF_WORLD_SCALE;
}

static const gchar *
nick_of(
	GType type,
	gint  value
){
	const gchar *nick;

	nick = lf_enum_to_nick(type, value);
	return nick != NULL ? nick : "";
}

/* the player's map pixel when outside or inside a town */
static gboolean
player_pixel(
	LfLiving *self,
	gint     *x,
	gint     *y
){
	return self->session != NULL && lf_travel_get_player_pixel(self->session, x, y);
}

static LfOverworld *
overworld_of(LfLiving *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return NULL;
	return lf_world_get_overworld(world);
}

/* whether a group is within @range map pixels of the player */
static gboolean
within_of_player(
	LfLiving      *self,
	LfLivingGroup *group,
	gint           range
){
	gint px;
	gint py;
	gint gx;
	gint gy;

	if (!player_pixel(self, &px, &py))
		return FALSE;
	lf_living_group_get_map_pixel(group, &gx, &gy);
	return ABS(gx - px) <= range && ABS(gy - py) <= range;
}

/* =========================================================================
 * Towns and roads
 * ========================================================================= */

static gboolean
is_town_type(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_TOWN_CITY || type == LF_LOCATION_TYPE_TOWN_HAMLET ||
	       type == LF_LOCATION_TYPE_TOWN_VILLAGE;
}

/* the towns: the given ones, else every city, hamlet and village of MAPS.BSA */
static GPtrArray *
towns_of(LfLiving *self)
{
	LfWorld *world;
	LfMapsFile *maps;
	guint r;

	if (self->towns_given || self->towns_read)
		return self->towns;
	self->towns_read = TRUE;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL)
		return self->towns;
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *list;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, NULL);
		if (region == NULL)
			continue;
		list = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			Town *town;

			if (!is_town_type(list[i].location_type) || list[i].name == NULL)
				continue;
			town = g_new0(Town, 1);
			town->name = g_strdup(list[i].name);
			town->x = list[i].map_pixel_x;
			town->y = list[i].map_pixel_y;
			town->type = list[i].location_type;
			g_ptr_array_add(self->towns, town);
		}
	}
	return self->towns;
}

static Town *
find_town(
	LfLiving    *self,
	const gchar *name
){
	GPtrArray *towns;
	guint i;

	if (name == NULL)
		return NULL;
	towns = towns_of(self);
	for (i = 0; i < towns->len; i++) {
		Town *town;

		town = (Town *)g_ptr_array_index(towns, i);
		if (g_ascii_strcasecmp(town->name, name) == 0)
			return town;
	}
	return NULL;
}

/* a random town whose distance (the larger axis) from (x, y) is in [lo, hi]; NULL for none */
static Town *
pick_town_near(
	LfLiving    *self,
	gint         x,
	gint         y,
	gint         lo,
	gint         hi,
	const gchar *not_this
){
	g_autoptr(GPtrArray) candidates = NULL;
	GPtrArray *towns;
	guint i;

	towns = towns_of(self);
	candidates = g_ptr_array_new();
	for (i = 0; i < towns->len; i++) {
		Town *town;
		gint d;

		town = (Town *)g_ptr_array_index(towns, i);
		d = MAX(ABS(town->x - x), ABS(town->y - y));
		if (d < lo || d > hi || (not_this != NULL && g_ascii_strcasecmp(town->name, not_this) == 0))
			continue;
		g_ptr_array_add(candidates, town);
	}
	if (candidates->len == 0)
		return NULL;
	return (Town *)g_ptr_array_index(candidates, lf_random_range(self->random, 0, (gint)candidates->len));
}

/* =========================================================================
 * Hooks and messages
 * ========================================================================= */

static void
emit_spawned(
	LfLiving      *self,
	LfLivingGroup *group
){
	g_autoptr(LfHookEvent) event = NULL;

	g_signal_emit(self, signals[SIGNAL_GROUP_ADDED], 0, group);
	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_LIVING_GROUP_SPAWNED);
	lf_hook_event_set_int(event, "id", (gint64)group->id);
	lf_hook_event_set_string(event, "kind", nick_of(LF_TYPE_LIVING_GROUP_KIND, (gint)group->kind));
	lf_hook_event_set_string(event, "origin", group->origin);
	lf_hook_event_set_string(event, "destination", group->destination);
	lf_hook_event_set_int(event, "members", group->members);
	lf_hook_event_set_int(event, "guards", group->guards);
	lf_hook_event_set_subject(event, G_OBJECT(group));
	(void)lf_hook_bus_emit(self->hooks, event);
}

static void
announce_raid(
	LfLiving      *self,
	LfLivingGroup *group
){
	g_autofree gchar *text = NULL;
	gdouble hours;

	group->announced = TRUE;
	hours = (group->length - group->travelled) / speed_of(group) / 3600.0;
	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_RAID_ANNOUNCED);
		lf_hook_event_set_int(event, "id", (gint64)group->id);
		lf_hook_event_set_string(event, "town", group->destination);
		lf_hook_event_set_string(event, "origin", group->origin);
		lf_hook_event_set_int(event, "raiders", group->members);
		lf_hook_event_set_double(event, "hours", hours);
		lf_hook_event_set_subject(event, G_OBJECT(group));
		(void)lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_RAID_ANNOUNCED], 0, group, group->destination);
	text = g_strdup_printf(LF_TR("Raiders out of %s are marching on %s; they will be there in about %d hours."),
	                       group->origin, group->destination, MAX((gint)ceil(hours), 1));
	post(self, text);
}

/* =========================================================================
 * Groups
 * ========================================================================= */

static void
remove_enemies(
	LfLiving      *self,
	LfLivingGroup *group
){
	LfEntityManager *entities;
	guint i;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	for (i = 0; entities != NULL && i < group->foe_ids->len; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, g_array_index(group->foe_ids, guint64, i));
		if (entity != NULL)
			(void)lf_entity_manager_remove(entities, entity);
	}
	g_array_set_size(group->foe_ids, 0);
}

/* the alive (and out of sight: unknown, counted alive) of a group's enemies */
static guint
count_foes(
	LfLiving      *self,
	LfLivingGroup *group
){
	LfEntityManager *entities;
	guint alive;
	guint i;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	alive = 0;
	for (i = 0; i < group->foe_ids->len; i++) {
		LfEntity *entity;

		entity = entities != NULL ? lf_entity_manager_find(entities, g_array_index(group->foe_ids, guint64, i))
		                          : NULL;
		if (entity == NULL || !lf_entity_is_dead(entity))
			alive++;
	}
	return alive;
}

gboolean
lf_living_remove_group(
	LfLiving      *self,
	LfLivingGroup *group
){
	g_autoptr(LfLivingGroup) keep = NULL;

	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	g_return_val_if_fail(LF_IS_LIVING_GROUP(group), FALSE);

	if (!g_ptr_array_find(self->groups, group, NULL))
		return FALSE;
	keep = (LfLivingGroup *)g_object_ref(group);
	remove_enemies(self, group);
	group->near = FALSE;
	g_array_set_size(group->bodies, 0);
	g_ptr_array_remove(self->groups, group);
	g_signal_emit(self, signals[SIGNAL_GROUP_REMOVED], 0, group);
	return TRUE;
}

/* the size, guards, purse and quality of a new party */
static void
roll_party(
	LfLiving      *self,
	LfLivingGroup *group
){
	switch (group->kind) {
	case LF_LIVING_GROUP_CARAVAN:
		group->guards = lf_random_range_inclusive(self->random, 2, 4);
		group->members = group->guards + lf_random_range_inclusive(self->random, 1, 2);
		group->gold = lf_random_range_inclusive(self->random, 200, 1200);
		group->quality = lf_random_range_inclusive(self->random, 5, 15);
		break;
	case LF_LIVING_GROUP_RAIDERS:
		group->members = lf_random_range_inclusive(self->random, 6, 12);
		break;
	case LF_LIVING_GROUP_BANDITS:
		group->members = lf_random_range_inclusive(self->random, 3, 6);
		break;
	case LF_LIVING_GROUP_TRAVELLER:
	default:
		group->members = lf_random_range_inclusive(self->random, 1, 3);
		group->guards = lf_random_range_inclusive(self->random, 0, 1);
		break;
	}
}

LfLivingGroup *
lf_living_spawn(
	LfLiving           *self,
	LfLivingGroupKind   kind,
	const gchar        *origin,
	const gchar        *destination,
	GError            **error
){
	g_autoptr(LfRoadRoute) route = NULL;
	g_autoptr(GError) local = NULL;
	LfLivingGroup *group;
	LfRoadNetwork *roads;
	Town *from;
	Town *to;

	g_return_val_if_fail(LF_IS_LIVING(self), NULL);
	g_return_val_if_fail(origin != NULL && destination != NULL, NULL);

	/* --- the towns and the way --- */
	from = find_town(self, origin);
	to = find_town(self, destination);
	if (from == NULL || to == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "living: no town named %s",
		            from == NULL ? origin : destination);
		return NULL;
	}
	if (from == to) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "living: %s to itself is no journey", origin);
		return NULL;
	}
	roads = lf_living_get_roads(self);
	if (roads == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "living: no road network");
		return NULL;
	}
	route = lf_road_network_find_route(roads, from->x, from->y, to->x, to->y, &local);
	if (route == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "living: no way from %s to %s: %s", from->name,
		            to->name, local != NULL ? local->message : "unrouted");
		return NULL;
	}

	/* --- the party --- */
	group = lf_living_group_new_internal();
	group->id = self->next_id++;
	group->kind = kind;
	group->state = LF_LIVING_STATE_TRAVELLING;
	group->origin = g_strdup(from->name);
	group->destination = g_strdup(to->name);
	group->seed = lf_random_next_u32(self->random);
	/* G2: along the painted road's bends, not across their corners */
	{
		g_autoptr(LfRoadRoute) painted = lf_living_painted_route(roads, route);

		lf_living_group_set_route(group, painted != NULL ? painted : route);
	}
	roll_party(self, group);
	g_ptr_array_add(self->groups, group);
	emit_spawned(self, group);
	if (kind == LF_LIVING_GROUP_RAIDERS)
		announce_raid(self, group);
	return group;
}

GPtrArray *
lf_living_get_groups(LfLiving *self)
{
	g_return_val_if_fail(LF_IS_LIVING(self), NULL);
	return self->groups;
}

LfLivingGroup *
lf_living_find_group(
	LfLiving *self,
	guint     id
){
	guint i;

	g_return_val_if_fail(LF_IS_LIVING(self), NULL);
	for (i = 0; i < self->groups->len; i++) {
		LfLivingGroup *group;

		group = (LfLivingGroup *)g_ptr_array_index(self->groups, i);
		if (group->id == id)
			return group;
	}
	return NULL;
}

/* =========================================================================
 * Fights and raids
 * ========================================================================= */

/* a seeded contest: TRUE when @a beats @b */
static gboolean
contest(
	LfLiving *self,
	gint      a,
	gint      b
){
	gdouble ra;
	gdouble rb;

	ra = (gdouble)a * (0.5 + lf_random_double(self->random));
	rb = (gdouble)b * (0.5 + lf_random_double(self->random));
	return ra >= rb;
}

/* the party's side of a fight decided: it walks on, or is routed */
static void
end_fight(
	LfLiving      *self,
	LfLivingGroup *group,
	gboolean       won
){
	g_autofree gchar *text = NULL;
	const gchar *what;

	group->foes = 0;
	group->real_fight = FALSE;
	remove_enemies(self, group);
	what = group->kind == LF_LIVING_GROUP_CARAVAN ? LF_TR("caravan") : LF_TR("travellers");
	if (won) {
		/* a hard win costs a guard now and then */
		if (group->guards > 0 && lf_random_range(self->random, 0, 2) == 0) {
			group->guards--;
			group->members--;
		}
		group->state = LF_LIVING_STATE_TRAVELLING;
		text = g_strdup_printf(LF_TR("The %s bound for %s drove off the bandits."), what, group->destination);
	} else {
		group->gold = 0;
		group->guards = 0;
		group->members = MAX(group->members / 2, 0);
		group->state = LF_LIVING_STATE_ROUTED;
		group->timer = ROUTED_SECONDS;
		text = g_strdup_printf(LF_TR("Bandits overcame the %s bound for %s."), what, group->destination);
	}
	if (within_of_player(self, group, NEWS_RANGE))
		post(self, text);
}

/* =========================================================================
 * The damage of plundered towns
 * ========================================================================= */

/* whether a building type can be wrecked: shops, taverns and houses; the
 * sanctuaries (temples, guild halls), the palace, the bank and the
 * specials stand, and so does a house for sale (the market's) */
static gboolean
wreckable(LfBuildingType type)
{
	switch (type) {
	case LF_BUILDING_TYPE_ALCHEMIST:
	case LF_BUILDING_TYPE_ARMORER:
	case LF_BUILDING_TYPE_BOOKSELLER:
	case LF_BUILDING_TYPE_CLOTHING_STORE:
	case LF_BUILDING_TYPE_FURNITURE_STORE:
	case LF_BUILDING_TYPE_GEM_STORE:
	case LF_BUILDING_TYPE_GENERAL_STORE:
	case LF_BUILDING_TYPE_LIBRARY:
	case LF_BUILDING_TYPE_PAWN_SHOP:
	case LF_BUILDING_TYPE_WEAPON_SMITH:
	case LF_BUILDING_TYPE_TAVERN:
	case LF_BUILDING_TYPE_HOUSE1:
	case LF_BUILDING_TYPE_HOUSE2:
	case LF_BUILDING_TYPE_HOUSE3:
	case LF_BUILDING_TYPE_HOUSE4:
	case LF_BUILDING_TYPE_HOUSE5:
	case LF_BUILDING_TYPE_HOUSE6:
		return TRUE;
	default:
		return FALSE;
	}
}

/* the name of the town the player stands in (outside or in a building), NULL elsewhere */
static const gchar *
current_town_name(LfLiving *self)
{
	LfWorld *world;
	LfLocation *location;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	location = world != NULL ? lf_world_get_location(world) : NULL;
	return location != NULL ? lf_location_get_name(location) : NULL;
}

/* whether the player's estate holds the building (a home, a business, a rental): it is spared */
static gboolean
owned_by_player(
	LfLiving *self,
	Town     *town,
	gint      key
){
	LfEstate *estate;
	GPtrArray *properties;
	guint i;

	estate = self->session != NULL ? lf_estate_get_for_session(self->session) : NULL;
	if (estate == NULL)
		return FALSE;
	/* the estate's own array, borrowed */
	properties = lf_estate_get_properties(estate);
	for (i = 0; i < properties->len; i++) {
		LfProperty *p;

		p = (LfProperty *)g_ptr_array_index(properties, i);
		if (p->building_key == key && p->map_x == town->x && p->map_y == town->y)
			return TRUE;
	}
	return FALSE;
}

/*
 * town_building_keys:
 * The keys of the town's buildings a raid may wreck (LfBuildingDirectory's
 * packed keys: block, record), in the directory's order.  The directory of
 * the town the player stands in is used as it is; any other town's is
 * read from the maps and BLOCKS.BSA into a directory of its own.  The
 * player's own properties are left out.  NULL when the town's buildings
 * cannot be read (no data, a hermetic session).
 */
static GArray *
town_building_keys(
	LfLiving *self,
	Town     *town
){
	g_autoptr(LfBuildingDirectory) own = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildingDirectory *directory;
	LfWorld *world;
	GArray *keys;
	guint region;
	guint index;
	guint i;

	if (self->session == NULL)
		return NULL;
	world = lf_session_get_world(self->session);
	directory = lf_session_get_buildings(self->session);
	if (directory != NULL && lf_building_directory_get_location(directory) != NULL &&
	    g_ascii_strcasecmp(lf_location_get_name(lf_building_directory_get_location(directory)), town->name) == 0) {
		/* the town the player is in */
	} else {
		directory = NULL;
		if (world != NULL && lf_world_get_maps(world) != NULL && lf_world_get_blocks(world) != NULL &&
		    lf_maps_file_find_location_at_map_pixel(lf_world_get_maps(world), town->x, town->y, &region, &index,
		                                            NULL)) {
			location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, NULL);
			if (location != NULL) {
				own = lf_building_directory_new();
				if (lf_building_directory_set_location(own, location, lf_world_get_blocks(world),
				                                       lf_session_get_factions(self->session), &error))
					directory = own;
				else
					g_debug("living: %s's buildings: %s", town->name, error->message);
			}
		}
	}
	if (directory == NULL)
		return NULL;
	keys = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < lf_building_directory_get_count(directory); i++) {
		const LfBuildingInfo *info;

		info = lf_building_directory_get_building(directory, i);
		if (info != NULL && wreckable(info->building_type) && !owned_by_player(self, town, info->key))
			g_array_append_val(keys, info->key);
	}
	return keys;
}

guint
lf_living_damage_town(
	LfLiving    *self,
	const gchar *town_name,
	guint        buildings,
	guint        casualties
){
	g_autoptr(GArray) keys = NULL;
	g_autoptr(GArray) chosen = NULL;
	Town *town;
	guint64 period;
	guint added;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_LIVING(self), 0);
	g_return_val_if_fail(town_name != NULL, 0);

	town = find_town(self, town_name);
	if (town == NULL)
		return 0;
	period = (guint64)MAX(config_int(self, "living-repair-days", 3), 1) * 86400u;
	keys = town_building_keys(self, town);
	/* the raiders spare a town its bigger half: at most 40 % of what stands, at least one */
	count = keys != NULL ? MIN(buildings, MAX(1u, keys->len * 2u / 5u)) : 0u;
	chosen = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; keys != NULL && i < count && keys->len > 0; i++) {
		guint pick;

		pick = (guint)lf_random_range(self->random, 0, (gint)keys->len);
		g_array_append_val(chosen, g_array_index(keys, gint, pick));
		g_array_remove_index(keys, pick);
	}
	added = lf_town_damage_book_add(self->damage, town->name, (const gint *)chosen->data, chosen->len, casualties,
	                                self->clock + period);
	return added;
}

/* a plundered town's losses scale with the raiders: a building for every two, a body for every raider */
static void
inflict_raid_damage(
	LfLiving *self,
	Town     *town,
	gint      attackers
){
	g_autofree gchar *text = NULL;
	guint wrecked;
	guint lost;

	if (town == NULL || attackers <= 0 || !config_bool(self, "living-raid-damage"))
		return;
	lost = (guint)CLAMP(attackers, 1, 20);
	wrecked = lf_living_damage_town(self, town->name, (guint)(attackers + 1) / 2u, lost);
	if (wrecked == 0)
		return;
	text = g_strdup_printf(LF_TR("%s lies wrecked: %u buildings burnt and %u dead."), town->name, wrecked, lost);
	post(self, text);
}

guint
lf_living_fold_town_damage(
	LfLiving    *self,
	const gchar *town,
	const gint  *keys,
	guint        n_keys,
	guint        casualties
){
	guint64 period;
	guint known;
	guint missing;
	guint i;

	g_return_val_if_fail(LF_IS_LIVING(self), 0);
	g_return_val_if_fail(town != NULL, 0);
	g_return_val_if_fail(keys != NULL || n_keys == 0, 0);

	period = (guint64)MAX(config_int(self, "living-repair-days", 3), 1) * 86400u;
	known = lf_town_damage_book_get_casualties(self->damage, town);
	/* nothing new: the book (and its repair clock) is left alone */
	for (i = 0, missing = 0; i < n_keys; i++)
		if (!lf_town_damage_book_is_wrecked(self->damage, town, keys[i]))
			missing++;
	if (missing == 0 && casualties <= known)
		return 0;
	/* the book skips keys already wrecked; only the missing dead are added */
	return lf_town_damage_book_add(self->damage, town, keys, n_keys, casualties > known ? casualties - known : 0u,
	                               self->clock + period);
}

gint *
lf_living_get_wrecked_buildings(
	LfLiving    *self,
	const gchar *town,
	guint       *n_keys
){
	g_autoptr(GArray) keys = NULL;
	gint *out;

	g_return_val_if_fail(LF_IS_LIVING(self), NULL);
	g_return_val_if_fail(n_keys != NULL, NULL);

	keys = lf_town_damage_book_get_wrecked(self->damage, town);
	*n_keys = keys != NULL ? keys->len : 0u;
	if (keys == NULL)
		return NULL;
	out = g_new(gint, keys->len);
	memcpy(out, keys->data, sizeof(gint) * keys->len);
	return out;
}

gboolean
lf_living_is_building_wrecked(
	LfLiving    *self,
	const gchar *town,
	gint         key
){
	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	return town != NULL && lf_town_damage_book_is_wrecked(self->damage, town, key);
}

guint
lf_living_get_casualties(
	LfLiving    *self,
	const gchar *town
){
	g_return_val_if_fail(LF_IS_LIVING(self), 0);
	return town != NULL ? lf_town_damage_book_get_casualties(self->damage, town) : 0u;
}

gint
lf_living_get_repair_cost(
	LfLiving    *self,
	const gchar *town
){
	g_return_val_if_fail(LF_IS_LIVING(self), 0);
	return town != NULL ? (gint)lf_town_damage_book_get_wrecked_count(self->damage, town) * LF_LIVING_REPAIR_COST : 0;
}

gboolean
lf_living_repair_building(
	LfLiving     *self,
	const gchar  *town,
	gint          key,
	GError      **error
){
	LfPlayer *player;
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	g_return_val_if_fail(town != NULL, FALSE);

	if (!lf_town_damage_book_is_wrecked(self->damage, town, key)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "That building stands whole.");
		return FALSE;
	}
	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no one to pay for it.");
		return FALSE;
	}
	entity = LF_ENTITY(player);
	if (lf_entity_get_gold(entity) < LF_LIVING_REPAIR_COST) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The repairs cost %d gold.", LF_LIVING_REPAIR_COST);
		return FALSE;
	}
	lf_entity_set_gold(entity, lf_entity_get_gold(entity) - LF_LIVING_REPAIR_COST);
	(void)lf_town_damage_book_repair(self->damage, town, key);
	return TRUE;
}

guint
lf_living_repair_town(
	LfLiving     *self,
	const gchar  *town,
	GError      **error
){
	g_autoptr(GArray) keys = NULL;
	guint repaired;
	guint i;

	g_return_val_if_fail(LF_IS_LIVING(self), 0);
	g_return_val_if_fail(town != NULL, 0);

	keys = lf_town_damage_book_get_wrecked(self->damage, town);
	if (keys == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "Nothing in %s is wrecked.", town);
		return 0;
	}
	repaired = 0;
	for (i = 0; i < keys->len; i++) {
		g_autoptr(GError) local = NULL;

		if (!lf_living_repair_building(self, town, g_array_index(keys, gint, i), &local)) {
			if (repaired == 0)
				g_propagate_error(error, g_steal_pointer(&local));
			break;
		}
		repaired++;
	}
	return repaired;
}

/* LF_HOOK_BUILDING_LOCKED: a wrecked building's doors are shut (no side effect: the tooltip asks too) */
static gboolean
on_building_locked(
	LfHookEvent *event,
	gpointer     user_data
){
	LfLiving *self;
	const gchar *town;

	self = LF_LIVING(user_data);
	if (lf_town_damage_book_get_town_count(self->damage) == 0)
		return FALSE;
	town = current_town_name(self);
	if (town != NULL && lf_town_damage_book_is_wrecked(self->damage, town,
	                                                   (gint)lf_hook_event_get_int(event, "building-key", -1))) {
		lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	}
	return FALSE;
}

/*
 * on_door_activate:
 * The player grabs a wrecked building's door: the first time the town's
 * cost of the repairs is told, and a second grab within 10 seconds pays
 * it (LF_LIVING_REPAIR_COST gold) and the workmen rebuild the building.
 * Any other activation goes on as usual.
 */
static gboolean
on_door_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	LfLiving *self;
	const gchar *town;
	gint64 now;
	gint key;

	self = LF_LIVING(user_data);
	if (lf_town_damage_book_get_town_count(self->damage) == 0 ||
	    g_strcmp0(lf_hook_event_get_string(event, "object-kind"), "static-door") != 0 ||
	    g_strcmp0(lf_hook_event_get_string(event, "mode"), "grab") != 0 ||
	    !lf_hook_event_has_field(event, "block-x"))
		return FALSE;
	town = current_town_name(self);
	key = lf_building_directory_make_key((guint)lf_hook_event_get_int(event, "block-x", 0),
	                                     (guint)lf_hook_event_get_int(event, "block-y", 0),
	                                     (guint)lf_hook_event_get_int(event, "record", 0));
	if (town == NULL || !lf_town_damage_book_is_wrecked(self->damage, town, key))
		return FALSE;
	now = g_get_monotonic_time();
	if (self->pay_key == key && now <= self->pay_until) {
		self->pay_key = -1;
		if (lf_living_repair_building(self, town, key, &error))
			text = g_strdup_printf(LF_TR("You pay %d gold and the workmen set to rebuilding."),
			                       LF_LIVING_REPAIR_COST);
		else
			text = g_strdup(error->message);
	} else {
		self->pay_key = key;
		self->pay_until = now + 10 * G_USEC_PER_SEC;
		text = g_strdup_printf(LF_TR("This building was wrecked by raiders. The repairs cost %d gold: "
		                             "activate the door again to pay."), LF_LIVING_REPAIR_COST);
	}
	post(self, text);
	return TRUE;
}

/* the raid decided at its town */
static void
resolve_raid(
	LfLiving      *self,
	LfLivingGroup *group,
	gint           attackers
){
	g_autofree gchar *text = NULL;
	g_autoptr(LfHookEvent) defend = NULL;
	Town *town;
	gint defenders;

	town = find_town(self, group->destination);
	defenders = lf_living_get_town_defence(town != NULL ? town->type : LF_LOCATION_TYPE_NONE) + group->defenders;

	/* --- the defenders: the town's, the seam's, the hook's --- */
	if (self->hooks != NULL) {
		defend = lf_hook_event_new(LF_HOOK_RAID_DEFEND);
		lf_hook_event_set_int(defend, "id", (gint64)group->id);
		lf_hook_event_set_string(defend, "town", group->destination);
		lf_hook_event_set_int(defend, "attackers", attackers);
		lf_hook_event_set_int(defend, "defenders", defenders);
		lf_hook_event_set_subject(defend, G_OBJECT(group));
		(void)lf_hook_bus_emit(self->hooks, defend);
		defenders = (gint)MAX(lf_hook_event_get_int(defend, "defenders", defenders), 0);
	}
	group->outcome = attackers > 0 && contest(self, attackers, defenders) ? LF_RAID_OUTCOME_PLUNDERED
	                                                                      : LF_RAID_OUTCOME_REPELLED;
	if (group->outcome == LF_RAID_OUTCOME_PLUNDERED) {
		guint64 *until;

		until = g_new(guint64, 1);
		*until = self->clock + (guint64)LF_LIVING_PLUNDER_DAYS * 86400u;
		g_hash_table_replace(self->plundered, g_strdup(group->destination), until);
		text = g_strdup_printf(LF_TR("Raiders have plundered %s."), group->destination);
		inflict_raid_damage(self, town, attackers);
	} else {
		text = g_strdup_printf(LF_TR("The raiders were driven off from %s."), group->destination);
	}
	group->state = LF_LIVING_STATE_ROUTED;
	group->timer = ROUTED_SECONDS;
	group->real_fight = FALSE;
	remove_enemies(self, group);

	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) ended = NULL;

		ended = lf_hook_event_new(LF_HOOK_RAID_ENDED);
		lf_hook_event_set_int(ended, "id", (gint64)group->id);
		lf_hook_event_set_string(ended, "town", group->destination);
		lf_hook_event_set_string(ended, "outcome", nick_of(LF_TYPE_RAID_OUTCOME, (gint)group->outcome));
		lf_hook_event_set_int(ended, "attackers", attackers);
		lf_hook_event_set_int(ended, "defenders", defenders);
		lf_hook_event_set_subject(ended, G_OBJECT(group));
		(void)lf_hook_bus_emit(self->hooks, ended);
	}
	post(self, text);
}

/* a party at the end of its route */
static void
arrive(
	LfLiving      *self,
	LfLivingGroup *group
){
	group->travelled = group->length;
	if (group->kind == LF_LIVING_GROUP_RAIDERS) {
		/* raiders standing as enemies near the player fight it out for real */
		if (group->near && group->foe_ids->len > 0 && count_foes(self, group) > 0) {
			group->state = LF_LIVING_STATE_FIGHTING;
			group->real_fight = TRUE;
			group->timer = LF_LIVING_FIGHT_SECONDS;
			return;
		}
		resolve_raid(self, group, lf_living_group_get_strength(group));
		return;
	}
	group->state = LF_LIVING_STATE_ARRIVED;
	group->timer = LF_LIVING_STAY_SECONDS;
}

/* bandits standing as enemies about a near party */
static void
stand_bandits(
	LfLiving      *self,
	LfLivingGroup *group,
	guint          count
){
	LfEntityManager *entities;
	LfOverworld *ov;
	gdouble wx;
	gdouble wz;
	guint i;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	ov = overworld_of(self);
	if (entities == NULL || ov == NULL)
		return;
	lf_living_group_position_at(group, group->travelled, &wx, &wz, NULL);
	for (i = 0; i < count; i++) {
		g_autoptr(GError) error = NULL;
		LfEnemy *enemy;
		gfloat feet[3];
		gdouble angle;
		gfloat ground;

		angle = (gdouble)i * 2.0 * G_PI / (gdouble)MAX(count, 1u);
		lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(ov),
		                                  wx + cos(angle) * 6.0 / (gdouble)LF_WORLD_SCALE,
		                                  wz + sin(angle) * 6.0 / (gdouble)LF_WORLD_SCALE, feet);
		if (lf_overworld_get_ground_height(ov, feet[0], feet[2], &ground))
			feet[1] = ground;
		enemy = lf_entity_manager_spawn_enemy(entities,
		                                      BANDIT_MOBILES[(group->seed + i) % G_N_ELEMENTS(BANDIT_MOBILES)],
		                                      feet, &error);
		if (enemy == NULL) {
			g_debug("living: no bandit: %s", error->message);
			continue;
		}
		{
			guint64 id;

			id = lf_entity_get_load_id(LF_ENTITY(enemy));
			g_array_append_val(group->foe_ids, id);
		}
	}
}

gboolean
lf_living_attack(
	LfLiving       *self,
	LfLivingGroup  *group,
	GError        **error
){
	gint bandits;

	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	g_return_val_if_fail(LF_IS_LIVING_GROUP(group), FALSE);

	if (is_hostile(group) ||
	    (group->state != LF_LIVING_STATE_TRAVELLING && group->state != LF_LIVING_STATE_CAMPED)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "living: party %u cannot be attacked while %s",
		            group->id, nick_of(LF_TYPE_LIVING_GROUP_STATE, (gint)group->state));
		return FALSE;
	}
	bandits = 2 * lf_random_range_inclusive(self->random, 3, 6);

	/* --- a mod may call it off --- */
	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_CARAVAN_ATTACKED);
		lf_hook_event_set_int(event, "id", (gint64)group->id);
		lf_hook_event_set_string(event, "kind", nick_of(LF_TYPE_LIVING_GROUP_KIND, (gint)group->kind));
		lf_hook_event_set_string(event, "origin", group->origin);
		lf_hook_event_set_string(event, "destination", group->destination);
		lf_hook_event_set_int(event, "bandits", bandits);
		lf_hook_event_set_boolean(event, "near", group->near);
		lf_hook_event_set_subject(event, G_OBJECT(group));
		if (lf_hook_bus_emit(self->hooks, event)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "living: the attack on party %u was called off",
			            group->id);
			return FALSE;
		}
	}

	group->state = LF_LIVING_STATE_FIGHTING;
	group->timer = LF_LIVING_FIGHT_SECONDS;
	group->foes = bandits;
	if (group->near) {
		stand_bandits(self, group, (guint)bandits / 2u);
		group->real_fight = group->foe_ids->len > 0;
		if (group->real_fight)
			post(self, group->kind == LF_LIVING_GROUP_CARAVAN ? LF_TR("Bandits are attacking the caravan!")
			                                                  : LF_TR("Bandits are attacking the travellers!"));
	}
	return TRUE;
}

/*
 * lf_living_watch_on_patrol:
 * G2: the town's watch is a fifth of its defence (a city 8, a hamlet 4,
 * a village 2, else 1), each member a seeded day plan of the watch role:
 * those whose plan says patrol this hour walk the streets.
 */
guint
lf_living_watch_on_patrol(LfSession *session)
{
	LfLiving *self;
	LfLocation *location;
	LfWorld *world;
	const LfLocationSummary *summary;
	const gchar *name;
	guint32 town_seed;
	gint total;
	gint hour;
	gint i;
	guint on;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), 0);

	self = session != NULL ? lf_living_get_for_session(session) : NULL;
	if (self == NULL || !lf_living_schedules_enabled(self))
		return 0;
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location == NULL)
		return 0;
	summary = lf_location_get_summary(location);
	total = MAX(1, lf_living_get_town_defence(summary != NULL ? summary->location_type : LF_LOCATION_TYPE_NONE) / 5);
	name = lf_location_get_name(location);
	town_seed = g_str_hash(name != NULL ? name : "");
	hour = lf_living_session_hour(session);
	on = 0;
	for (i = 0; i < total; i++)
		if (lf_day_plan_get_activity(LF_LIVING_ROLE_WATCH, hour, -1, 25, town_seed * 31u + (guint32)i) ==
		    LF_LIVING_ACTIVITY_PATROL)
			on++;
	return on;
}

gint
lf_living_get_town_defence(LfLocationType type)
{
	switch (type) {
	case LF_LOCATION_TYPE_TOWN_CITY:
		return 40;
	case LF_LOCATION_TYPE_TOWN_HAMLET:
		return 20;
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
		return 10;
	default:
		return 5;
	}
}

LfLivingGroup *
lf_living_schedule_raid(
	LfLiving     *self,
	const gchar  *town,
	GError      **error
){
	Town *target;
	Town *from;
	gint i;

	g_return_val_if_fail(LF_IS_LIVING(self), NULL);

	/* --- the target: named, or a town near the player --- */
	if (town != NULL) {
		target = find_town(self, town);
		if (target == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "living: no town named %s", town);
			return NULL;
		}
	} else {
		gint px;
		gint py;

		if (!player_pixel(self, &px, &py) ||
		    (target = pick_town_near(self, px, py, 0, RAID_TARGET_RANGE, NULL)) == NULL) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "living: no town near the player to raid");
			return NULL;
		}
	}

	/* --- the band's start: a town some way off that has a road to it --- */
	for (i = 0; i < 6; i++) {
		LfLivingGroup *group;

		from = pick_town_near(self, target->x, target->y, RAID_MIN, RAID_MAX, target->name);
		if (from == NULL)
			break;
		group = lf_living_spawn(self, LF_LIVING_GROUP_RAIDERS, from->name, target->name, NULL);
		if (group != NULL)
			return group;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "living: no road leads raiders to %s", target->name);
	return NULL;
}

gboolean
lf_living_raid_add_defenders(
	LfLiving      *self,
	LfLivingGroup *group,
	gint           strength
){
	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	g_return_val_if_fail(LF_IS_LIVING_GROUP(group), FALSE);

	if (group->kind != LF_LIVING_GROUP_RAIDERS || group->outcome != LF_RAID_OUTCOME_PENDING ||
	    group->state == LF_LIVING_STATE_ROUTED)
		return FALSE;
	group->defenders = MAX(group->defenders + strength, 0);
	return TRUE;
}

gboolean
lf_living_is_town_plundered(
	LfLiving    *self,
	const gchar *town
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	if (town == NULL)
		return FALSE;
	g_hash_table_iter_init(&iter, self->plundered);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_ascii_strcasecmp((const gchar *)key, town) == 0)
			return *(guint64 *)value > self->clock;
	}
	return FALSE;
}

guint64
lf_living_get_next_raid(LfLiving *self)
{
	g_return_val_if_fail(LF_IS_LIVING(self), 0);
	return self->next_raid;
}

/* =========================================================================
 * The simulation
 * ========================================================================= */

static gboolean
walking_hour(gint hour)
{
	return hour >= LF_LIVING_WALK_FROM_HOUR && hour < LF_LIVING_WALK_TO_HOUR;
}

/* the ground under the party now: the leg it walks */
static LfRoadKind
ground_of(LfLivingGroup *group)
{
	guint i;
	guint n;

	n = lf_road_route_get_length(group->route);
	i = 0;
	while (i + 1 < n && group->cumulative[i + 1] < group->travelled)
		i++;
	return lf_road_route_get_point(group->route, MIN(i + 1, n - 1), NULL, NULL);
}

/* one slice of @dt game seconds for one party; FALSE when it left the roads */
static gboolean
step_group(
	LfLiving      *self,
	LfLivingGroup *group,
	gdouble        dt,
	gint           hour
){
	switch (group->state) {
	case LF_LIVING_STATE_CAMPED:
		if (!walking_hour(hour))
			return TRUE;
		group->state = LF_LIVING_STATE_TRAVELLING;
		/* they set out this slice */
		G_GNUC_FALLTHROUGH;
	case LF_LIVING_STATE_TRAVELLING:
		/* raiders march through the night; the others camp */
		if (group->kind != LF_LIVING_GROUP_RAIDERS && !walking_hour(hour)) {
			group->state = LF_LIVING_STATE_CAMPED;
			return TRUE;
		}
		group->travelled += speed_of(group) * dt;
		if (group->travelled >= group->length) {
			arrive(self, group);
			return TRUE;
		}
		/* --- trouble on the road: a day's chance spread over the walk --- */
		if (!is_hostile(group)) {
			gdouble chance;

			chance = (gdouble)config_int(self, "living-bandit-chance", 10) / 100.0 * dt /
			         ((gdouble)(LF_LIVING_WALK_TO_HOUR - LF_LIVING_WALK_FROM_HOUR) * 3600.0);
			if (ground_of(group) == LF_ROAD_KIND_ROAD)
				chance *= 0.5;
			if (lf_random_double(self->random) < chance)
				(void)lf_living_attack(self, group, NULL);
		}
		return TRUE;
	case LF_LIVING_STATE_FIGHTING:
		/* a fight fought for real waits for its enemies (lf_living_update_near()) */
		if (group->real_fight && group->near)
			return TRUE;
		group->timer -= dt;
		if (group->timer > 0.0)
			return TRUE;
		if (group->kind == LF_LIVING_GROUP_RAIDERS)
			resolve_raid(self, group, lf_living_group_get_strength(group));
		else
			end_fight(self, group, contest(self, lf_living_group_get_strength(group), group->foes));
		return TRUE;
	case LF_LIVING_STATE_ARRIVED:
	case LF_LIVING_STATE_ROUTED:
	default:
		group->timer -= dt;
		return group->timer > 0.0;
	}
}

static guint
count_peaceful(LfLiving *self)
{
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < self->groups->len; i++) {
		if (!is_hostile((LfLivingGroup *)g_ptr_array_index(self->groups, i)))
			n++;
	}
	return n;
}

/* an hour's chance of a new traveller party or caravan near the player */
static void
maybe_spawn(LfLiving *self)
{
	gboolean travellers;
	gboolean caravans;
	LfLivingGroupKind kind;
	Town *from;
	Town *to;
	gint px;
	gint py;

	travellers = config_bool(self, "living-travellers");
	caravans = config_bool(self, "living-caravans");
	if ((!travellers && !caravans) || count_peaceful(self) >= (guint)config_int(self, "living-max-groups", 12))
		return;
	if (lf_random_range(self->random, 0, 100) >= SPAWN_CHANCE)
		return;
	if (travellers && caravans)
		kind = lf_random_range(self->random, 0, 2) == 0 ? LF_LIVING_GROUP_CARAVAN : LF_LIVING_GROUP_TRAVELLER;
	else
		kind = caravans ? LF_LIVING_GROUP_CARAVAN : LF_LIVING_GROUP_TRAVELLER;
	if (!player_pixel(self, &px, &py))
		return;
	from = pick_town_near(self, px, py, 0, SPAWN_RANGE, NULL);
	to = from != NULL ? pick_town_near(self, from->x, from->y, TRIP_MIN, TRIP_MAX, from->name) : NULL;
	if (to != NULL)
		(void)lf_living_spawn(self, kind, from->name, to->name, NULL);
}

/* the next raid's world second: the interval, half to one and a half */
static void
draw_next_raid(LfLiving *self)
{
	gdouble days;

	days = (gdouble)config_int(self, "living-raid-interval", 14) * (0.5 + lf_random_double(self->random));
	self->next_raid = self->clock + (guint64)(days * 86400.0);
}

void
lf_living_advance(
	LfLiving *self,
	gdouble   seconds
){
	gdouble left;

	g_return_if_fail(LF_IS_LIVING(self));

	left = seconds;
	while (left > 0.0) {
		gdouble dt;
		gint hour;
		guint i;

		dt = MIN(left, SLICE_SECONDS);
		left -= dt;
		hour = hour_of(self->clock + (guint64)(dt / 2.0));

		/* --- the parties --- */
		for (i = self->groups->len; i > 0; i--) {
			LfLivingGroup *group;

			if (i > self->groups->len)
				continue;
			group = (LfLivingGroup *)g_ptr_array_index(self->groups, i - 1);
			if (!step_group(self, group, dt, hour))
				(void)lf_living_remove_group(self, group);
		}
		self->clock += (guint64)dt;

		/* --- new parties, an hour at a time --- */
		self->spawn_timer += dt;
		while (self->spawn_timer >= 3600.0) {
			self->spawn_timer -= 3600.0;
			maybe_spawn(self);
		}

		/* --- the towns mend: a wrecked building every living.repair-days --- */
		if (lf_town_damage_book_get_town_count(self->damage) > 0)
			(void)lf_town_damage_book_advance(self->damage, self->clock,
			                                  (guint64)MAX(config_int(self, "living-repair-days", 3), 1) * 86400u);

		/* --- the raids --- */
		if (config_bool(self, "living-raids")) {
			if (self->next_raid == 0)
				draw_next_raid(self);
			else if (self->clock >= self->next_raid) {
				g_autoptr(GError) error = NULL;

				if (lf_living_schedule_raid(self, NULL, &error) == NULL)
					g_debug("living: no raid: %s", error->message);
				draw_next_raid(self);
			}
		}
	}
}

/* =========================================================================
 * Near and far
 * ========================================================================= */

/* a body's billboard: townsfolk, a guard, the caravan's horse */
static void
body_look(
	LfLivingGroup *group,
	guint          index,
	gboolean       guard,
	LfLivingBody  *body
){
	guint32 seed;

	seed = group->seed + index * 2654435761u;
	if (guard) {
		body->archive = LF_NPC_GUARD_ARCHIVE;
		body->record = body->walking ? 0 : LF_NPC_MOBILE_GUARD_IDLE_RECORD;
		return;
	}
	body->archive = lf_npc_mobile_archive(LF_RACE_BRETON, (seed & 1u) ? LF_MOBILE_GENDER_FEMALE
	                                                                  : LF_MOBILE_GENDER_MALE,
	                                      (gint)((seed >> 1) % LF_NPC_OUTFIT_VARIANTS), FALSE);
	body->record = body->walking ? 0 : LF_NPC_MOBILE_IDLE_RECORD;
}

/* the engine feet of a world point, on the loaded ground when it is */
static void
place_body(
	LfOverworld  *ov,
	gdouble       wx,
	gdouble       wz,
	const gfloat *fallback,
	gfloat       *out
){
	gfloat ground;

	lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(ov), wx, wz, out);
	if (lf_overworld_get_ground_height(ov, out[0], out[2], &ground))
		out[1] = ground;
	else
		out[1] = fallback != NULL ? fallback[1] : out[1];
}

/*
 * keep_clear:
 * G2: a body never stands inside a house or behind a wall from its party:
 * the chest-high line from the first body (the leader, on the route) to
 * @out is cast against the space's collision; a hit pulls the body back
 * along it to half a unit short of what it met, onto the ground there.
 */
static void
keep_clear(
	LfCollisionWorld *collision,
	LfOverworld      *ov,
	const gfloat     *leader,
	gfloat           *out
){
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat direction[3];
	gfloat length;
	gfloat keep;
	gfloat ground;
	guint k;

	if (collision == NULL)
		return;
	for (k = 0; k < 3; k++) {
		origin[k] = leader[k];
		direction[k] = out[k] - leader[k];
	}
	origin[1] += 1.0f;
	direction[1] = 0.0f;
	length = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
	if (length < 1e-3f)
		return;
	direction[0] /= length;
	direction[2] /= length;
	if (!lf_collision_world_raycast(collision, origin, direction, length + 0.4f, &hit))
		return;
	keep = MAX(hit.distance - 0.5f, 0.0f);
	out[0] = leader[0] + direction[0] * keep;
	out[2] = leader[2] + direction[2] * keep;
	out[1] = leader[1];
	if (lf_overworld_get_ground_height(ov, out[0], out[2], &ground))
		out[1] = ground;
}

/* a peaceful party's bodies: in file by day, a ring at camp or in a fight */
static void
stand_bodies(
	LfLiving      *self,
	LfLivingGroup *group,
	LfOverworld   *ov
){
	LfCollisionWorld *collision;
	gfloat player[3];
	gdouble lx;
	gdouble lz;
	gdouble heading;
	gboolean walking;
	gint count;
	gint i;

	lf_session_get_player_position(self->session, player);
	collision = lf_session_get_world(self->session) != NULL
	            ? lf_world_get_collision(lf_session_get_world(self->session)) : NULL;
	g_array_set_size(group->bodies, 0);
	walking = group->state == LF_LIVING_STATE_TRAVELLING;
	count = MAX(group->members, 0);
	lf_living_group_position_at(group, group->travelled, &lx, &lz, &heading);
	for (i = 0; i < count; i++) {
		LfLivingBody body;
		gdouble wx;
		gdouble wz;

		memset(&body, 0, sizeof(body));
		body.walking = walking;
		if (walking) {
			gdouble h;
			gdouble side;
			gdouble yaw;

			/* in file behind the leader, a little to either side */
			lf_living_group_position_at(group, group->travelled - (gdouble)i * LF_LIVING_FILE_GAP /
			                            (gdouble)LF_WORLD_SCALE, &wx, &wz, &h);
			side = (i % 2 == 0 ? 1.0 : -1.0) * FILE_SIDE * (i > 0 ? 1.0 : 0.0) / (gdouble)LF_WORLD_SCALE;
			yaw = h * G_PI / 180.0;
			/* engine yaw 0 faces world -Z; the right hand is world +X */
			wx += cos(yaw) * side;
			wz += sin(yaw) * side;
			body.yaw = (gfloat)h;
		} else {
			gdouble angle;
			gdouble radius;

			/* a ring about the camp facing in, or about the fight facing out */
			radius = (group->state == LF_LIVING_STATE_FIGHTING ? FIGHT_RADIUS : CAMP_RADIUS) /
			         (gdouble)LF_WORLD_SCALE;
			angle = (gdouble)i * 2.0 * G_PI / (gdouble)MAX(count, 1);
			wx = lx + cos(angle) * radius;
			wz = lz + sin(angle) * radius;
			body.yaw = (gfloat)fmod(atan2(cos(angle), sin(angle)) * 180.0 / G_PI + 360.0, 360.0);
		}
		place_body(ov, wx, wz, player, body.position);
		/* G2: round a corner of the route, not through the house on it */
		if (i > 0)
			keep_clear(collision, ov, g_array_index(group->bodies, LfLivingBody, 0).position, body.position);
		body_look(group, (guint)i, i < group->guards, &body);
		g_array_append_val(group->bodies, body);
	}

	/* --- the caravan's wagon horse, ahead of the file --- */
	if (group->kind == LF_LIVING_GROUP_CARAVAN && group->state != LF_LIVING_STATE_ROUTED) {
		LfLivingBody wagon;
		gdouble wx;
		gdouble wz;

		memset(&wagon, 0, sizeof(wagon));
		lf_living_group_position_at(group, group->travelled + 3.0 / (gdouble)LF_WORLD_SCALE, &wx, &wz, NULL);
		place_body(ov, wx, wz, player, wagon.position);
		wagon.yaw = (gfloat)heading;
		wagon.archive = HORSE_ARCHIVE;
		wagon.record = HORSE_RECORD;
		wagon.walking = walking;
		g_array_append_val(group->bodies, wagon);
	}
}

/* a hostile band near: its members stand as enemies */
static void
stand_hostile(
	LfLiving      *self,
	LfLivingGroup *group,
	LfOverworld   *ov
){
	LfEntityManager *entities;
	gdouble heading;
	gint i;

	entities = lf_session_get_entities(self->session);
	if (entities == NULL || group->foe_ids->len > 0 || group->members <= 0)
		return;
	for (i = 0; i < group->members; i++) {
		g_autoptr(GError) error = NULL;
		const gint *mobiles;
		LfEnemy *enemy;
		gfloat feet[3];
		gdouble wx;
		gdouble wz;
		guint n;
		guint64 id;

		lf_living_group_position_at(group, group->travelled - (gdouble)i * LF_LIVING_FILE_GAP /
		                            (gdouble)LF_WORLD_SCALE, &wx, &wz, &heading);
		place_body(ov, wx, wz, NULL, feet);
		mobiles = group->kind == LF_LIVING_GROUP_RAIDERS ? RAIDER_MOBILES : BANDIT_MOBILES;
		n = group->kind == LF_LIVING_GROUP_RAIDERS ? G_N_ELEMENTS(RAIDER_MOBILES) : G_N_ELEMENTS(BANDIT_MOBILES);
		enemy = lf_entity_manager_spawn_enemy(entities, mobiles[(group->seed + (guint)i) % n], feet, &error);
		if (enemy == NULL) {
			g_debug("living: no enemy for party %u: %s", group->id, error->message);
			continue;
		}
		id = lf_entity_get_load_id(LF_ENTITY(enemy));
		g_array_append_val(group->foe_ids, id);
	}
}

/* a party out of reach again: its bodies go, its enemies' living are counted back */
static void
fall_far(
	LfLiving      *self,
	LfLivingGroup *group
){
	if (group->foe_ids->len > 0) {
		guint alive;

		alive = count_foes(self, group);
		if (is_hostile(group))
			group->members = (gint)alive;
		else
			group->foes = (gint)alive * 2;
		remove_enemies(self, group);
	}
	group->real_fight = FALSE;
	group->near = FALSE;
	g_array_set_size(group->bodies, 0);
}

/* a real fight near the player: decided when one side has no one left */
static void
check_real_fight(
	LfLiving      *self,
	LfLivingGroup *group
){
	guint alive;

	if (group->foe_ids->len == 0)
		return;
	alive = count_foes(self, group);
	if (is_hostile(group)) {
		group->members = (gint)alive;
		if (alive > 0)
			return;
		/* the player cut the band down */
		if (group->kind == LF_LIVING_GROUP_RAIDERS) {
			resolve_raid(self, group, 0);
		} else {
			group->state = LF_LIVING_STATE_ROUTED;
			group->timer = ROUTED_SECONDS;
			remove_enemies(self, group);
		}
		return;
	}
	if (group->real_fight && alive == 0)
		end_fight(self, group, TRUE);
}

void
lf_living_update_near(LfLiving *self)
{
	LfOverworld *ov;
	gint range;
	gint px;
	gint py;
	guint i;

	g_return_if_fail(LF_IS_LIVING(self));

	ov = overworld_of(self);
	range = config_int(self, "living-near-distance", 1);
	if (ov == NULL || !player_pixel(self, &px, &py)) {
		for (i = 0; i < self->groups->len; i++) {
			LfLivingGroup *group;

			group = (LfLivingGroup *)g_ptr_array_index(self->groups, i);
			if (group->near)
				fall_far(self, group);
		}
		return;
	}
	for (i = 0; i < self->groups->len; i++) {
		LfLivingGroup *group;
		gboolean near;
		gint gx;
		gint gy;

		group = (LfLivingGroup *)g_ptr_array_index(self->groups, i);
		lf_living_group_get_map_pixel(group, &gx, &gy);
		near = ABS(gx - px) <= range && ABS(gy - py) <= range && group->state != LF_LIVING_STATE_ARRIVED &&
		       group->state != LF_LIVING_STATE_ROUTED;
		if (!near) {
			if (group->near)
				fall_far(self, group);
			continue;
		}
		group->near = TRUE;
		if (is_hostile(group)) {
			stand_hostile(self, group, ov);
			check_real_fight(self, group);
		} else {
			stand_bodies(self, group, ov);
			check_real_fight(self, group);
		}
	}
}

/* =========================================================================
 * Picking and trade
 * ========================================================================= */

/* the ray's distance to an upright cylinder of @radius and @height on @feet, or -1 */
static gfloat
ray_upright(
	const gfloat *origin,
	const gfloat *dir,
	const gfloat *feet,
	gfloat        radius,
	gfloat        height
){
	gfloat dx;
	gfloat dz;
	gfloat a;
	gfloat b;
	gfloat c;
	gfloat disc;
	gfloat t;
	gfloat y;

	dx = origin[0] - feet[0];
	dz = origin[2] - feet[2];
	a = dir[0] * dir[0] + dir[2] * dir[2];
	if (a < 1e-6f)
		return -1.0f;
	b = 2.0f * (dx * dir[0] + dz * dir[2]);
	c = dx * dx + dz * dz - radius * radius;
	disc = b * b - 4.0f * a * c;
	if (disc < 0.0f)
		return -1.0f;
	t = (-b - sqrtf(disc)) / (2.0f * a);
	if (t < 0.0f)
		t = (-b + sqrtf(disc)) / (2.0f * a);
	if (t < 0.0f)
		return -1.0f;
	y = origin[1] + dir[1] * t;
	if (y < feet[1] || y > feet[1] + height)
		return -1.0f;
	return t;
}

LfLivingGroup *
lf_living_pick(
	LfLiving     *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        reach,
	guint        *out_body
){
	LfLivingGroup *found;
	gfloat best;
	guint body_index;
	guint i;

	g_return_val_if_fail(LF_IS_LIVING(self), NULL);
	g_return_val_if_fail(origin != NULL && direction != NULL, NULL);

	found = NULL;
	best = reach;
	body_index = 0;
	for (i = 0; i < self->groups->len; i++) {
		LfLivingGroup *group;
		guint b;

		group = (LfLivingGroup *)g_ptr_array_index(self->groups, i);
		if (!group->near)
			continue;
		for (b = 0; b < group->bodies->len; b++) {
			const LfLivingBody *body;
			gfloat t;

			body = &g_array_index(group->bodies, LfLivingBody, b);
			t = ray_upright(origin, direction, body->position, BODY_RADIUS, BODY_HEIGHT);
			if (t >= 0.0f && t <= best) {
				best = t;
				found = group;
				body_index = b;
			}
		}
	}
	if (out_body != NULL)
		*out_body = body_index;
	return found;
}

LfShop *
lf_living_get_caravan_shop(
	LfLiving       *self,
	LfLivingGroup  *group,
	GError        **error
){
	LfBuildingInfo info;
	LfEconomy *economy;
	LfShop *shop;
	gint key;

	g_return_val_if_fail(LF_IS_LIVING(self), NULL);
	g_return_val_if_fail(LF_IS_LIVING_GROUP(group), NULL);

	/* G2: travellers peddle too (a pedlar's pack, a small purse) */
	if ((group->kind != LF_LIVING_GROUP_CARAVAN && group->kind != LF_LIVING_GROUP_TRAVELLER) ||
	    group->state == LF_LIVING_STATE_ROUTED || group->state == LF_LIVING_STATE_FIGHTING) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "living: party %u does not trade now", group->id);
		return NULL;
	}
	economy = self->session != NULL ? lf_session_get_economy(self->session) : NULL;
	if (economy == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "living: no economy");
		return NULL;
	}
	key = LF_LIVING_CARAVAN_KEY_BASE + (gint)group->id;
	/* G2: a pedlar's purse, from its seed (no draw: the roads' stream
	 * stays as it was), the first time it trades */
	if (group->kind == LF_LIVING_GROUP_TRAVELLER && group->gold <= 0 && !group->peddled) {
		group->gold = PEDLAR_PURSE_MIN + (gint)(group->seed % (guint32)(PEDLAR_PURSE_MAX - PEDLAR_PURSE_MIN + 1));
		group->peddled = TRUE;
	}
	shop = lf_economy_get_shop(economy, key);
	if (shop == NULL) {
		/* --- a general store of the caravan's quality (a pedlar's: the lowest) --- */
		memset(&info, 0, sizeof(info));
		info.key = key;
		info.building_type = LF_BUILDING_TYPE_GENERAL_STORE;
		info.quality = group->kind == LF_LIVING_GROUP_TRAVELLER ? 1 : MAX(group->quality, 1);
		info.name_seed = group->seed;
		shop = lf_economy_add_shop(economy, &info);
	}
	if (shop == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "living: the economy made no shop");
		return NULL;
	}
	/* G2: the party's gold is the merchant's purse: it buys no more */
	lf_shop_set_purse(shop, MAX(group->gold, 0));
	return shop;
}

gboolean
lf_living_request_trade(
	LfLiving       *self,
	LfLivingGroup  *group,
	gboolean        goods,
	GError        **error
){
	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	g_return_val_if_fail(LF_IS_LIVING_GROUP(group), FALSE);

	if (lf_living_get_caravan_shop(self, group, error) == NULL)
		return FALSE;
	g_signal_emit(self, signals[SIGNAL_TRADE_REQUESTED], 0, group, LF_LIVING_CARAVAN_KEY_BASE + (gint)group->id,
	              goods);
	return TRUE;
}

/* =========================================================================
 * Roads and towns (public)
 * ========================================================================= */

void
lf_living_set_roads(
	LfLiving      *self,
	LfRoadNetwork *roads
){
	g_return_if_fail(LF_IS_LIVING(self));
	g_return_if_fail(roads == NULL || LF_IS_ROAD_NETWORK(roads));

	g_set_object(&self->roads, roads);
}

LfRoadNetwork *
lf_living_get_roads(LfLiving *self)
{
	LfJourney *journey;

	g_return_val_if_fail(LF_IS_LIVING(self), NULL);

	if (self->roads != NULL)
		return self->roads;
	journey = self->session != NULL ? lf_journey_get_for_session(self->session) : NULL;
	if (journey == NULL)
		return NULL;
	if (lf_journey_get_roads(journey) == NULL) {
		g_autoptr(GError) error = NULL;

		if (lf_journey_ensure_roads(journey, &error) == NULL) {
			g_debug("living: no roads: %s", error->message);
			return NULL;
		}
	}
	return lf_journey_get_roads(journey);
}

void
lf_living_clear_towns(LfLiving *self)
{
	g_return_if_fail(LF_IS_LIVING(self));

	g_ptr_array_set_size(self->towns, 0);
	self->towns_given = FALSE;
	self->towns_read = FALSE;
}

void
lf_living_add_town(
	LfLiving       *self,
	const gchar    *name,
	gint            map_x,
	gint            map_y,
	LfLocationType  type
){
	Town *town;

	g_return_if_fail(LF_IS_LIVING(self));
	g_return_if_fail(name != NULL);

	if (!self->towns_given) {
		g_ptr_array_set_size(self->towns, 0);
		self->towns_given = TRUE;
	}
	town = g_new0(Town, 1);
	town->name = g_strdup(name);
	town->x = map_x;
	town->y = map_y;
	town->type = type;
	g_ptr_array_add(self->towns, town);
}

guint
lf_living_get_town_count(LfLiving *self)
{
	g_return_val_if_fail(LF_IS_LIVING(self), 0);
	return towns_of(self)->len;
}

gboolean
lf_living_schedules_enabled(LfLiving *self)
{
	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	return config_bool(self, "living-schedules");
}

/* =========================================================================
 * The town schedules (lf-living-private.h)
 * ========================================================================= */

gint
lf_living_session_hour(LfSession *session)
{
	LfWorldTime *clock;

	clock = session != NULL ? lf_session_get_world_time(session) : NULL;
	return clock != NULL ? (gint)lf_world_time_get_hour(clock) : 12;
}

LfLivingPresence
lf_living_presence_of(
	LfLiving *self,
	LfNpc    *npc,
	gint      building_type,
	gboolean  open_now
){
	LfLivingActivity activity;
	LfLivingActivity planned;
	LfLivingPresence presence;
	LfLivingRole role;
	guint64 load_id;
	guint32 seed;
	gint hour;

	g_return_val_if_fail(LF_IS_LIVING(self), LF_LIVING_PRESENCE_PRESENT);
	g_return_val_if_fail(LF_IS_NPC(npc), LF_LIVING_PRESENCE_PRESENT);

	hour = lf_living_session_hour(self->session);
	load_id = lf_npc_get_load_id(npc);
	seed = (guint32)(load_id ^ (load_id >> 32));
	role = lf_day_plan_role_for(lf_npc_get_service(npc), building_type);
	/* the doors decide the keeper's hours: open now is the hour, closed is none */
	activity = lf_day_plan_get_activity(role, hour, open_now ? hour : 0, open_now ? hour + 1 : 0, seed);
	planned = activity;

	/* --- a mod may change the hour's activity --- */
	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;
		const gchar *nick;
		gint value;

		event = lf_hook_event_new(LF_HOOK_LIVING_ACTIVITY);
		lf_hook_event_set_string(event, "role", nick_of(LF_TYPE_LIVING_ROLE, (gint)role));
		lf_hook_event_set_string(event, "activity", nick_of(LF_TYPE_LIVING_ACTIVITY, (gint)activity));
		lf_hook_event_set_int(event, "hour", hour);
		lf_hook_event_set_int(event, "building-type", building_type);
		lf_hook_event_set_boolean(event, "open", open_now);
		lf_hook_event_set_string(event, "name", lf_npc_get_name(npc) != NULL ? lf_npc_get_name(npc) : "");
		lf_hook_event_set_subject(event, G_OBJECT(npc));
		(void)lf_hook_bus_emit(self->hooks, event);
		nick = lf_hook_event_get_string(event, "activity");
		if (nick != NULL && lf_enum_from_nick(LF_TYPE_LIVING_ACTIVITY, nick, &value))
			activity = (LfLivingActivity)value;
	}
	presence = lf_day_plan_get_presence(activity, role, building_type);
	/* an open shop keeps its customers as Daggerfall places them (an
	 * errand there is shopping there) */
	if (open_now && lf_npc_building_is_shop(building_type) && activity != LF_LIVING_ACTIVITY_SLEEP &&
	    activity == planned)
		presence = LF_LIVING_PRESENCE_PRESENT;
	g_object_set_data(G_OBJECT(npc), ASLEEP_KEY,
	                  GINT_TO_POINTER(presence == LF_LIVING_PRESENCE_ASLEEP ? 1 : 0));
	return presence;
}

gboolean
lf_living_npc_is_asleep(LfNpc *npc)
{
	return npc != NULL && GPOINTER_TO_INT(g_object_get_data(G_OBJECT(npc), ASLEEP_KEY)) != 0;
}

GArray *
lf_living_collect_beds(
	LfRmbBlock *block,
	guint       record
){
	const LfRmbModelRecord *models;
	GArray *beds;
	guint n;
	guint i;

	beds = g_array_new(FALSE, TRUE, sizeof(gfloat) * 3);
	if (block == NULL)
		return beds;
	models = lf_rmb_block_get_models(block, record, LF_RMB_BLOCK_PART_INTERIOR, &n);
	for (i = 0; models != NULL && i < n; i++) {
		gfloat at[3];

		if (!lf_day_plan_is_bed_model(models[i].model_id_num))
			continue;
		at[0] = (gfloat)models[i].x_pos * LF_WORLD_SCALE;
		at[1] = 0.0f;
		at[2] = -(gfloat)models[i].z_pos * LF_WORLD_SCALE;
		g_array_append_vals(beds, at, 1);
	}
	return beds;
}

guint
lf_living_street_allowance(
	LfSession *session,
	guint      max_population,
	gboolean   day
){
	LfLiving *self;

	guint allowance;
	guint lost;

	self = session != NULL ? lf_living_get_for_session(session) : NULL;
	if (self == NULL)
		return day ? max_population : 0u;
	allowance = lf_living_schedules_enabled(self)
	            ? (guint)ceil((gdouble)max_population * lf_day_plan_street_share(lf_living_session_hour(session)))
	            : (day ? max_population : 0u);
	/* a plundered town's dead leave its streets emptier (a quarter stays at least) */
	lost = current_town_name(self) != NULL ? lf_town_damage_book_get_casualties(self->damage, current_town_name(self))
	                                       : 0u;
	if (lost > 0 && allowance > 0)
		allowance = MAX(allowance - MIN(allowance, lost), (allowance + 3u) / 4u);
	return allowance;
}

/* =========================================================================
 * Saving
 * ========================================================================= */

GVariant *
lf_living_save_state(LfLiving *self)
{
	g_autoptr(GVariant) random_state = NULL;
	GVariantBuilder groups;
	GVariantBuilder plundered;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_LIVING(self), NULL);

	g_variant_builder_init(&groups, G_VARIANT_TYPE("a" GROUP_TYPE));
	for (i = 0; i < self->groups->len; i++) {
		GVariantBuilder route;
		LfLivingGroup *group;
		guint n;
		guint p;

		group = (LfLivingGroup *)g_ptr_array_index(self->groups, i);
		g_variant_builder_init(&route, G_VARIANT_TYPE("a(nny)"));
		n = lf_road_route_get_length(group->route);
		for (p = 0; p < n; p++) {
			LfRoadKind kind;
			gint x;
			gint y;

			kind = lf_road_route_get_point(group->route, p, &x, &y);
			g_variant_builder_add(&route, "(nny)", (gint16)x, (gint16)y, (guint8)kind);
		}
		g_variant_builder_add(&groups, GROUP_TYPE, group->id, (guint32)group->kind, (guint32)group->state,
		                      group->origin, group->destination, group->travelled, group->timer,
		                      group->members, group->guards, group->gold, group->quality, group->seed,
		                      (gint32)group->outcome, group->defenders, group->foes, group->announced, &route);
	}
	g_variant_builder_init(&plundered, G_VARIANT_TYPE("a(st)"));
	g_hash_table_iter_init(&iter, self->plundered);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&plundered, "(st)", (const gchar *)key, *(guint64 *)value);
	/* lf_random_get_state() is (transfer full); "@" takes its own reference */
	random_state = lf_random_get_state(self->random);
	return g_variant_new("(tt@(ttu)dua" GROUP_TYPE "a(st)@a" LF_TOWN_DAMAGE_TYPE ")", self->clock, self->next_raid,
	                     random_state, self->spawn_timer, self->next_id, &groups, &plundered,
	                     lf_town_damage_book_save(self->damage));
}

gboolean
lf_living_restore_state(
	LfLiving  *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GPtrArray) groups = NULL;
	g_autoptr(GHashTable) plundered = NULL;
	g_autoptr(GVariant) rng = NULL;
	g_autoptr(GVariant) damage_state = NULL;
	g_autoptr(LfTownDamageBook) damage = NULL;
	g_autoptr(GVariantIter) group_iter = NULL;
	g_autoptr(GVariantIter) plunder_iter = NULL;
	g_autoptr(LfRandom) random = NULL;
	const gchar *name;
	gdouble spawn_timer;
	guint64 clock;
	guint64 next_raid;
	guint64 until;
	guint next_id;
	guint i;

	g_return_val_if_fail(LF_IS_LIVING(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE(STATE_TYPE))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "living: state of type %s, expected %s",
		            g_variant_get_type_string(state), STATE_TYPE);
		return FALSE;
	}
	g_variant_get(state, "(tt@(ttu)dua" GROUP_TYPE "a(st)@a" LF_TOWN_DAMAGE_TYPE ")", &clock, &next_raid, &rng,
	              &spawn_timer, &next_id, &group_iter, &plunder_iter, &damage_state);
	random = lf_random_new(RANDOM_STREAM);
	if (!lf_random_set_state(random, rng, error))
		return FALSE;

	/* --- the parties, each checked before anything changes --- */
	groups = g_ptr_array_new_with_free_func(g_object_unref);
	for (;;) {
		g_autoptr(GVariantIter) route_iter = NULL;
		g_autoptr(LfRoadRoute) route = NULL;
		g_autoptr(GArray) xs = NULL;
		g_autoptr(GArray) ys = NULL;
		g_autoptr(GArray) kinds = NULL;
		LfLivingGroup *group;
		const gchar *origin;
		const gchar *destination;
		guint32 id;
		guint32 kind;
		guint32 group_state;
		gdouble travelled;
		gdouble timer;
		gint32 members;
		gint32 guards;
		gint32 gold;
		gint32 quality;
		guint32 seed;
		gint32 outcome;
		gint32 defenders;
		gint32 foes;
		gboolean announced;
		gint16 x;
		gint16 y;
		guint8 ground;

		if (!g_variant_iter_next(group_iter, GROUP_READ, &id, &kind, &group_state, &origin, &destination,
		                         &travelled, &timer, &members, &guards, &gold, &quality, &seed, &outcome,
		                         &defenders, &foes, &announced, &route_iter))
			break;
		xs = g_array_new(FALSE, FALSE, sizeof(gint));
		ys = g_array_new(FALSE, FALSE, sizeof(gint));
		kinds = g_array_new(FALSE, FALSE, sizeof(LfRoadKind));
		while (g_variant_iter_next(route_iter, "(nny)", &x, &y, &ground)) {
			LfRoadKind kind;
			gint ix;
			gint iy;

			ix = x;
			iy = y;
			kind = ground <= (guint8)LF_ROAD_KIND_TRACK ? (LfRoadKind)ground : LF_ROAD_KIND_NONE;
			g_array_append_val(xs, ix);
			g_array_append_val(ys, iy);
			g_array_append_val(kinds, kind);
		}
		if (kind > (guint32)LF_LIVING_GROUP_BANDITS || group_state > (guint32)LF_LIVING_STATE_ROUTED ||
		    outcome < 0 || outcome > (gint32)LF_RAID_OUTCOME_PLUNDERED || xs->len == 0 || members < 0 ||
		    guards < 0 || !isfinite(travelled) || travelled < 0.0 || !isfinite(timer)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "living: party %u is malformed", id);
			return FALSE;
		}
		route = lf_road_route_new((const gint *)xs->data, (const gint *)ys->data,
		                          (const LfRoadKind *)kinds->data, xs->len);
		if (route == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "living: party %u has a broken route", id);
			return FALSE;
		}
		group = lf_living_group_new_internal();
		group->id = id;
		group->kind = (LfLivingGroupKind)kind;
		group->state = (LfLivingGroupState)group_state;
		group->origin = g_strdup(origin);
		group->destination = g_strdup(destination);
		lf_living_group_set_route(group, route);
		group->travelled = MIN(travelled, group->length);
		group->timer = timer;
		group->members = members;
		group->guards = MIN(guards, members);
		group->gold = MAX(gold, 0);
		group->quality = quality;
		group->seed = seed;
		group->outcome = (LfRaidOutcome)outcome;
		group->defenders = defenders;
		group->foes = MAX(foes, 0);
		group->announced = announced;
		/* a fight saved in the middle goes on abstractly */
		if (group->state == LF_LIVING_STATE_FIGHTING && group->timer <= 0.0)
			group->timer = 1.0;
		g_ptr_array_add(groups, group);
	}
	plundered = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	while (g_variant_iter_next(plunder_iter, "(&st)", &name, &until)) {
		guint64 *copy;

		copy = g_new(guint64, 1);
		*copy = until;
		g_hash_table_replace(plundered, g_strdup(name), copy);
	}

	damage = lf_town_damage_book_new();
	if (!lf_town_damage_book_restore(damage, damage_state, error))
		return FALSE;

	/* --- everything parsed: replace --- */
	for (i = self->groups->len; i > 0; i--)
		(void)lf_living_remove_group(self, (LfLivingGroup *)g_ptr_array_index(self->groups, i - 1));
	for (i = 0; i < groups->len; i++) {
		LfLivingGroup *group;

		group = (LfLivingGroup *)g_ptr_array_index(groups, i);
		g_ptr_array_add(self->groups, g_object_ref(group));
		next_id = MAX(next_id, group->id + 1);
	}
	g_hash_table_unref(self->plundered);
	self->plundered = (GHashTable *)g_steal_pointer(&plundered);
	lf_town_damage_book_free(self->damage);
	self->damage = (LfTownDamageBook *)g_steal_pointer(&damage);
	g_set_object(&self->random, random);
	self->clock = clock;
	self->clock_set = TRUE;
	self->next_raid = next_raid;
	self->spawn_timer = MAX(spawn_timer, 0.0);
	self->next_id = MAX(next_id, 1u);
	return TRUE;
}

void
lf_living_clear(LfLiving *self)
{
	guint i;

	g_return_if_fail(LF_IS_LIVING(self));

	for (i = self->groups->len; i > 0; i--)
		(void)lf_living_remove_group(self, (LfLivingGroup *)g_ptr_array_index(self->groups, i - 1));
	g_hash_table_remove_all(self->plundered);
	lf_town_damage_book_clear(self->damage);
	self->pay_key = -1;
	self->next_raid = 0;
	self->spawn_timer = 0.0;
	self->clock_set = FALSE;
}

/* =========================================================================
 * The session
 * ========================================================================= */

static gboolean
any_feature(LfLiving *self)
{
	return config_bool(self, "living-travellers") || config_bool(self, "living-caravans") ||
	       config_bool(self, "living-raids") || self->groups->len > 0 ||
	       lf_town_damage_book_get_town_count(self->damage) > 0;
}

/* LF_HOOK_PRE_UPDATE: the clock's advance, then near and far */
static gboolean
on_tick(
	LfHookEvent *event,
	gpointer     user_data
){
	LfLiving *self;
	LfWorldTime *clock;
	guint64 now;

	(void)event;
	self = LF_LIVING(user_data);
	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	if (clock == NULL)
		return FALSE;
	now = lf_world_time_to_seconds(clock);
	if (!self->clock_set) {
		self->clock = now;
		self->clock_set = TRUE;
	}
	if (!any_feature(self)) {
		self->clock = now;
		return FALSE;
	}
	/* a clock set back (a load, a script) is followed, not replayed */
	if (now > self->clock)
		lf_living_advance(self, (gdouble)(now - self->clock));
	else if (now + 86400u < self->clock)
		self->clock = now;
	lf_living_update_near(self);
	return FALSE;
}

/* LF_HOOK_ACTIVATE: the player speaks to a party's people */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	LfLivingGroup *group;
	LfLiving *self;
	gfloat eye[3];
	gfloat dir[3];
	guint body;

	(void)event;
	self = LF_LIVING(user_data);
	if (self->session == NULL || !lf_session_get_player_ray(self->session, eye, dir))
		return FALSE;
	group = lf_living_pick(self, eye, dir, LF_LIVING_REACH, &body);
	if (group == NULL || is_hostile(group))
		return FALSE;
	if (group->kind == LF_LIVING_GROUP_CARAVAN || group->kind == LF_LIVING_GROUP_TRAVELLER) {
		/* the wagon (its horse, the last body) holds the goods; its people the
		 * merchant; G2: a traveller's pack is a pedlar's goods */
		if (!lf_living_request_trade(self, group,
		                             group->kind == LF_LIVING_GROUP_TRAVELLER || body + 1 == group->bodies->len,
		                             &error))
			post(self, group->state == LF_LIVING_STATE_FIGHTING ? LF_TR("Not now, we are under attack!")
			                                                    : LF_TR("We have nothing to trade."));
		return TRUE;
	}
	text = g_strdup_printf(LF_TR("A traveller bound for %s greets you."), group->destination);
	post(self, text);
	return TRUE;
}

/* LF_HOOK_NPC_CLICKED: a sleeper does not answer */
static gboolean
on_npc_clicked(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;
	const gchar *mode;
	GObject *subject;

	(void)user_data;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_NPC(subject) || !lf_living_npc_is_asleep(LF_NPC(subject)))
		return FALSE;
	mode = lf_hook_event_get_string(event, "mode");
	/* a pickpocket's or a looker's click goes on as usual */
	if (mode != NULL && strcmp(mode, "steal") == 0)
		return FALSE;
	text = g_strdup_printf(LF_TR("%s is asleep."), lf_npc_get_name(LF_NPC(subject)) != NULL
	                                           ? lf_npc_get_name(LF_NPC(subject)) : LF_TR("Someone"));
	post(LF_LIVING(user_data), text);
	return TRUE;
}

/* LF_HOOK_ITEM_SOLD / _BOUGHT: a caravan's purse follows its trade */
static gboolean
on_trade(
	LfHookEvent *event,
	gpointer     user_data
){
	LfLivingGroup *group;
	LfLiving *self;
	gint64 key;
	gint64 price;

	self = LF_LIVING(user_data);
	key = lf_hook_event_get_int(event, "building-key", 0);
	if (key <= LF_LIVING_CARAVAN_KEY_BASE)
		return FALSE;
	group = lf_living_find_group(self, (guint)(key - LF_LIVING_CARAVAN_KEY_BASE));
	if (group == NULL)
		return FALSE;
	price = lf_hook_event_get_int(event, "price", 0);
	if (lf_hook_event_get_point(event) == LF_HOOK_ITEM_SOLD)
		group->gold = (gint)MAX((gint64)group->gold - price, 0);
	else
		group->gold = (gint)MIN((gint64)group->gold + price, (gint64)G_MAXINT);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_living_clear(LF_LIVING(user_data));
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_living_save_state(LF_LIVING(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the roads' parties, never the character */
	if (!lf_living_restore_state(LF_LIVING(user_data), state, &local))
		g_message("living: save section skipped: %s", local->message);
	return TRUE;
}

LfLiving *
lf_living_attach(LfSession *session)
{
	LfLiving *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_living_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfLiving *)g_object_new(LF_TYPE_LIVING, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), LIVING_DATA_KEY, self, g_object_unref);
	lf_random_reseed(self->random, (guint64)lf_session_get_seed(session) ^ RANDOM_STREAM);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", LIVING_OWNER, (gpointer)self);
		self->tick_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, self->owner, on_tick, self,
		                                         NULL, LF_HOOK_PRIORITY_LATE);
		self->activate_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE, self->owner, on_activate,
		                                             self, NULL, LF_HOOK_PRIORITY_EARLY);
		self->click_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NPC_CLICKED, self->owner,
		                                          on_npc_clicked, self, NULL, LF_HOOK_PRIORITY_LATE);
		self->sold_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ITEM_SOLD, self->owner, on_trade, self,
		                                         NULL, 0);
		self->bought_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ITEM_BOUGHT, self->owner, on_trade,
		                                           self, NULL, 0);
		self->new_game_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner, on_new_game,
		                                             self, NULL, 0);
		self->locked_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_BUILDING_LOCKED, self->owner,
		                                           on_building_locked, self, NULL, 0);
		self->door_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE, self->owner, on_door_activate,
		                                         self, NULL, LF_HOOK_PRIORITY_EARLY);
	}
	if (lf_session_get_world(session) != NULL)
		lf_world_set_building_tint(lf_session_get_world(session), wrecked_tint, self);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_LIVING_SAVE_SECTION, LF_SAVE_VERSION_LIVING, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfLiving *
lf_living_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfLiving *)g_object_get_data(G_OBJECT(session), LIVING_DATA_KEY);
}
