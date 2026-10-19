/*
 * lf-living.h - the living world: day plans in towns, travellers,
 * caravans and raiding parties on the roads
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.6.  Parties walk the M10 road network (lf-roads.h) from
 * town to town: travellers, guarded merchant caravans the player can
 * trade with, bandits who beset them and raiding parties that come
 * down a road on a town, announced.  Far from the player a party is a
 * point advancing along its route over game time; near the player it
 * has bodies on the streamed overworld that walk the same route in
 * real time (hostile bands become real enemies).  The shape follows
 * Daggerfall Online's living roads (systems/livingWorld/trips.js,
 * trouble.js, scenes/livingWorld/livingRoads.js, MIT License,
 * Copyright (c) 2026 Lattymoy), re-derived: our parties keep state
 * (saved in section "living") instead of being a pure function of the
 * clock, and the raids are our own.  See docs/living/roads.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LIVING_H
#define LF_LIVING_H

#include <glib-object.h>

#include "lf-types.h"
#include "travel/lf-roads.h"
#include "living/lf-day-plan.h"

G_BEGIN_DECLS

/**
 * LF_LIVING_SAVE_SECTION:
 * The save game section of the parties on the roads, the raids and the
 * plundered towns.
 */
#define LF_LIVING_SAVE_SECTION "living"

/**
 * LF_LIVING_WALK_SPEED:
 * Metres a game second a party on foot walks (a caravan's pace: about
 * 4.3 km an hour).
 */
#define LF_LIVING_WALK_SPEED (1.2)

/**
 * LF_LIVING_WALK_FROM_HOUR:
 * The hour parties set out (they camp from %LF_LIVING_WALK_TO_HOUR).
 */
#define LF_LIVING_WALK_FROM_HOUR (7)

/**
 * LF_LIVING_WALK_TO_HOUR:
 * The hour parties make camp; raiders march through the night.
 */
#define LF_LIVING_WALK_TO_HOUR (19)

/**
 * LF_LIVING_STAY_SECONDS:
 * Game seconds an arrived party stays in its town before it leaves the
 * roads (a day).
 */
#define LF_LIVING_STAY_SECONDS (86400.0)

/**
 * LF_LIVING_FIGHT_SECONDS:
 * Game seconds a fight on the road holds a party (abstract fights).
 */
#define LF_LIVING_FIGHT_SECONDS (1800.0)

/**
 * LF_LIVING_REPAIR_COST:
 * Gold the repair of one wrecked building costs the player
 * (lf_living_repair_building()).
 */
#define LF_LIVING_REPAIR_COST (150)

/**
 * LF_LIVING_PLUNDER_DAYS:
 * Days a plundered town stays plundered.
 */
#define LF_LIVING_PLUNDER_DAYS (7)

/**
 * LF_LIVING_FILE_GAP:
 * Metres between members walking in file.
 */
#define LF_LIVING_FILE_GAP (2.2)

/**
 * LF_LIVING_CARAVAN_KEY_BASE:
 * Building keys of caravans' shops are this plus the party id (far
 * above any packed building key).
 */
#define LF_LIVING_CARAVAN_KEY_BASE (0x70000000)

/**
 * LF_LIVING_REACH:
 * Metres within which the player trades with a caravan's people.
 */
#define LF_LIVING_REACH (3.0)

/**
 * LfLivingGroupKind:
 * @LF_LIVING_GROUP_TRAVELLER: travellers on foot (nick "traveller")
 * @LF_LIVING_GROUP_CARAVAN: a guarded merchant wagon ("caravan")
 * @LF_LIVING_GROUP_RAIDERS: a raiding party bound for a town ("raiders")
 * @LF_LIVING_GROUP_BANDITS: bandits on the road ("bandits")
 *
 * What a party on the roads is.
 */
typedef enum {
	LF_LIVING_GROUP_TRAVELLER,
	LF_LIVING_GROUP_CARAVAN,
	LF_LIVING_GROUP_RAIDERS,
	LF_LIVING_GROUP_BANDITS
} LfLivingGroupKind;

GType lf_living_group_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LIVING_GROUP_KIND (lf_living_group_kind_get_type())

/**
 * LfLivingGroupState:
 * @LF_LIVING_STATE_TRAVELLING: on the way (nick "travelling")
 * @LF_LIVING_STATE_CAMPED: camped for the night ("camped")
 * @LF_LIVING_STATE_FIGHTING: in a fight ("fighting")
 * @LF_LIVING_STATE_ARRIVED: in its destination ("arrived")
 * @LF_LIVING_STATE_ROUTED: beaten or scattered ("routed")
 *
 * Where a party is in its journey.
 */
typedef enum {
	LF_LIVING_STATE_TRAVELLING,
	LF_LIVING_STATE_CAMPED,
	LF_LIVING_STATE_FIGHTING,
	LF_LIVING_STATE_ARRIVED,
	LF_LIVING_STATE_ROUTED
} LfLivingGroupState;

GType lf_living_group_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LIVING_GROUP_STATE (lf_living_group_state_get_type())

/**
 * LfRaidOutcome:
 * @LF_RAID_OUTCOME_PENDING: not yet at the town (nick "pending")
 * @LF_RAID_OUTCOME_REPELLED: the defenders drove it off ("repelled")
 * @LF_RAID_OUTCOME_PLUNDERED: the town was plundered ("plundered")
 *
 * How a raid ended (field "outcome" of %LF_HOOK_RAID_ENDED).
 */
typedef enum {
	LF_RAID_OUTCOME_PENDING,
	LF_RAID_OUTCOME_REPELLED,
	LF_RAID_OUTCOME_PLUNDERED
} LfRaidOutcome;

GType lf_raid_outcome_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RAID_OUTCOME (lf_raid_outcome_get_type())

/* ======================================================================
 * LfLivingGroup
 * ====================================================================== */

#define LF_TYPE_LIVING_GROUP (lf_living_group_get_type())

G_DECLARE_FINAL_TYPE(LfLivingGroup, lf_living_group, LF, LIVING_GROUP, GObject)

/**
 * LfLivingGroup:
 *
 * One party on the roads: its kind, where it set out from and is bound
 * for, its route (map pixels) and how far along it has come, its
 * people (members, of them guards) and, for a caravan, its purse.
 * #LfLiving owns and changes it; scripts and the game read it.
 */

/**
 * lf_living_group_get_id:
 * @self: a party
 *
 * Returns: its id, unique in the session (saved)
 */
guint
lf_living_group_get_id(LfLivingGroup *self);

/**
 * lf_living_group_get_kind:
 * @self: a party
 *
 * Returns: what it is
 */
LfLivingGroupKind
lf_living_group_get_kind(LfLivingGroup *self);

/**
 * lf_living_group_get_state:
 * @self: a party
 *
 * Returns: where it is in its journey
 */
LfLivingGroupState
lf_living_group_get_state(LfLivingGroup *self);

/**
 * lf_living_group_get_origin:
 * @self: a party
 *
 * Returns: (transfer none): the town it set out from
 */
const gchar *
lf_living_group_get_origin(LfLivingGroup *self);

/**
 * lf_living_group_get_destination:
 * @self: a party
 *
 * Returns: (transfer none): the town it is bound for
 */
const gchar *
lf_living_group_get_destination(LfLivingGroup *self);

/**
 * lf_living_group_get_route:
 * @self: a party
 *
 * Returns: (transfer none): its route, origin to destination
 */
LfRoadRoute *
lf_living_group_get_route(LfLivingGroup *self);

/**
 * lf_living_group_get_travelled:
 * @self: a party
 *
 * Returns: metres come along the route
 */
gdouble
lf_living_group_get_travelled(LfLivingGroup *self);

/**
 * lf_living_group_get_length:
 * @self: a party
 *
 * Returns: the route's length in metres (pixel centre to pixel centre)
 */
gdouble
lf_living_group_get_length(LfLivingGroup *self);

/**
 * lf_living_group_get_world_position:
 * @self: a party
 * @out_x: (out) (optional): Daggerfall world X of its leader
 * @out_z: (out) (optional): Daggerfall world Z
 *
 * Where along its route the party is.
 */
void
lf_living_group_get_world_position(
	LfLivingGroup *self,
	gdouble       *out_x,
	gdouble       *out_z
);

/**
 * lf_living_group_get_map_pixel:
 * @self: a party
 * @out_x: (out) (optional): map pixel X
 * @out_y: (out) (optional): map pixel Y
 */
void
lf_living_group_get_map_pixel(
	LfLivingGroup *self,
	gint          *out_x,
	gint          *out_y
);

/**
 * lf_living_group_get_members:
 * @self: a party
 *
 * Returns: its people (guards included; a caravan's wagon not)
 */
gint
lf_living_group_get_members(LfLivingGroup *self);

/**
 * lf_living_group_get_guards:
 * @self: a party
 *
 * Returns: how many of its people are guards
 */
gint
lf_living_group_get_guards(LfLivingGroup *self);

/**
 * lf_living_group_get_strength:
 * @self: a party
 *
 * Returns: its fighting strength (guards count three, others one)
 */
gint
lf_living_group_get_strength(LfLivingGroup *self);

/**
 * lf_living_group_get_gold:
 * @self: a party
 *
 * Returns: a caravan's purse (gold its merchant pays for goods)
 */
gint
lf_living_group_get_gold(LfLivingGroup *self);

/**
 * lf_living_group_is_near:
 * @self: a party
 *
 * Returns: %TRUE while it has bodies near the player
 */
gboolean
lf_living_group_is_near(LfLivingGroup *self);

/**
 * lf_living_group_get_body_count:
 * @self: a party
 *
 * Returns: the bodies it stands in the world now (members and, for a
 *   caravan, the wagon last), 0 while far
 */
guint
lf_living_group_get_body_count(LfLivingGroup *self);

/**
 * lf_living_group_get_body:
 * @self: a party
 * @index: a body below lf_living_group_get_body_count()
 * @out_position: (out caller-allocates) (array fixed-size=3): its feet
 *   in engine coordinates
 * @out_yaw: (out) (optional): its heading in degrees
 * @out_archive: (out) (optional): its billboard's TEXTURE archive
 * @out_record: (out) (optional): its billboard's record (standing)
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_living_group_get_body(
	LfLivingGroup *self,
	guint          index,
	gfloat        *out_position,
	gfloat        *out_yaw,
	gint          *out_archive,
	gint          *out_record
);

/**
 * lf_living_group_get_raid_outcome:
 * @self: a raiding party
 *
 * Returns: how its raid ended, %LF_RAID_OUTCOME_PENDING on the way (and
 *   for other kinds)
 */
LfRaidOutcome
lf_living_group_get_raid_outcome(LfLivingGroup *self);

/**
 * lf_living_group_get_defenders:
 * @self: a raiding party
 *
 * Returns: the defenders' strength added to its town so far
 *   (lf_living_raid_add_defenders())
 */
gint
lf_living_group_get_defenders(LfLivingGroup *self);

/* ======================================================================
 * LfLiving
 * ====================================================================== */

#define LF_TYPE_LIVING (lf_living_get_type())

G_DECLARE_FINAL_TYPE(LfLiving, lf_living, LF, LIVING, GObject)

/**
 * LfLiving:
 *
 * The session's living world (object data of the session, like the
 * journey): the parties on the roads, their spawning, travel, fights
 * and arrivals over game time, the raids, the town schedules' tavern
 * patrons and sleepers, and the save section %LF_LIVING_SAVE_SECTION.
 * Every feature is off by default (`living.*`).
 */

/**
 * LfLiving::group-added:
 * @living: the #LfLiving
 * @group: the new party
 *
 * A party took to the roads.
 */

/**
 * LfLiving::group-removed:
 * @living: the #LfLiving
 * @group: the party
 *
 * A party left the roads (it stayed its day, or was routed).
 */

/**
 * LfLiving::raid-announced:
 * @living: the #LfLiving
 * @group: the raiding party
 * @town: the town it is bound for
 *
 * A raid was announced (also %LF_HOOK_RAID_ANNOUNCED and a message).
 */

/**
 * LfLiving::trade-requested:
 * @living: the #LfLiving
 * @group: the caravan
 * @building_key: the key of its shop (lf_living_get_caravan_shop())
 * @goods: %TRUE for the wagon's goods (buying, as a shop's shelves),
 *   %FALSE for its merchant (talk and sell)
 *
 * The player activated a caravan's wagon or one of its people; the
 * windowed game opens the trade window on the goods or the merchant's
 * services.
 */

/**
 * lf_living_attach:
 * @session: a session
 *
 * Creates the session's living world (once; later calls return it),
 * with its save section and its hooks (the tick, activation, the
 * townsfolk's clicks).
 *
 * Returns: (transfer none): the living world
 */
LfLiving *
lf_living_attach(LfSession *session);

/**
 * lf_living_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's living world
 */
LfLiving *
lf_living_get_for_session(LfSession *session);

/**
 * lf_living_schedules_enabled:
 * @self: the living world
 *
 * Returns: `living.schedules`
 */
gboolean
lf_living_schedules_enabled(LfLiving *self);

/**
 * lf_living_set_roads:
 * @self: the living world
 * @roads: (nullable): a network (tests, tools); %NULL uses the
 *   journey's (lf_journey_ensure_roads())
 */
void
lf_living_set_roads(
	LfLiving      *self,
	LfRoadNetwork *roads
);

/**
 * lf_living_get_roads:
 * @self: the living world
 *
 * Returns: (transfer none) (nullable): the network parties walk, %NULL
 *   without one
 */
LfRoadNetwork *
lf_living_get_roads(LfLiving *self);

/**
 * lf_living_clear_towns:
 * @self: the living world
 *
 * Forgets the towns (the next call to lf_living_add_town() starts a
 * new list; without any the towns of MAPS.BSA are read).
 */
void
lf_living_clear_towns(LfLiving *self);

/**
 * lf_living_add_town:
 * @self: the living world
 * @name: the town's name
 * @map_x: its map pixel X
 * @map_y: its map pixel Y
 * @type: its #LfLocationType (cities, hamlets and villages)
 *
 * Adds a town parties travel between (tests, mods).
 */
void
lf_living_add_town(
	LfLiving       *self,
	const gchar    *name,
	gint            map_x,
	gint            map_y,
	LfLocationType  type
);

/**
 * lf_living_get_town_count:
 * @self: the living world
 *
 * Returns: the towns known (reading MAPS.BSA on first use)
 */
guint
lf_living_get_town_count(LfLiving *self);

/**
 * lf_living_spawn:
 * @self: the living world
 * @kind: the kind of party
 * @origin: the town it sets out from
 * @destination: the town it is bound for (for raiders, the target)
 * @error: return location for a #GError
 *
 * Puts a party on the roads at @origin, its route planned on the road
 * network; emits #LfLiving::group-added and %LF_HOOK_LIVING_GROUP_SPAWNED,
 * and for raiders announces the raid.
 *
 * Returns: (transfer none) (nullable): the party; %NULL with
 *   %LF_ERROR_NOT_FOUND (unknown town, no network) or
 *   %LF_ERROR_NOT_ALLOWED (no route, the same town twice)
 */
LfLivingGroup *
lf_living_spawn(
	LfLiving           *self,
	LfLivingGroupKind   kind,
	const gchar        *origin,
	const gchar        *destination,
	GError            **error
);

/**
 * lf_living_get_groups:
 * @self: the living world
 *
 * Returns: (transfer none) (element-type LfLivingGroup): the parties
 */
GPtrArray *
lf_living_get_groups(LfLiving *self);

/**
 * lf_living_find_group:
 * @self: the living world
 * @id: a party id
 *
 * Returns: (transfer none) (nullable): the party
 */
LfLivingGroup *
lf_living_find_group(
	LfLiving *self,
	guint     id
);

/**
 * lf_living_remove_group:
 * @self: the living world
 * @group: a party
 *
 * Takes the party off the roads (its bodies and enemies go).
 *
 * Returns: %TRUE when it was there
 */
gboolean
lf_living_remove_group(
	LfLiving      *self,
	LfLivingGroup *group
);

/**
 * lf_living_advance:
 * @self: the living world
 * @seconds: game seconds that passed
 *
 * The abstract simulation: parties walk by day and camp by night (the
 * raiders march on), fights end, the arrived leave after their stay,
 * bandits beset parties on the open road (`living.bandit-chance`),
 * new travellers and caravans set out near the player and raids are
 * scheduled (`living.raid-interval`).  The session calls it every tick
 * with the clock's advance; scripts and tests call it directly.
 */
void
lf_living_advance(
	LfLiving *self,
	gdouble   seconds
);

/**
 * lf_living_update_near:
 * @self: the living world
 *
 * Near and far: a party within `living.near-distance` map pixels of the
 * player outside gets bodies on the streamed ground (hostile ones turn
 * into enemies); one that falls behind loses them (the survivors of its
 * enemies are counted back).  The tick calls it after lf_living_advance().
 */
void
lf_living_update_near(LfLiving *self);

/**
 * lf_living_attack:
 * @self: the living world
 * @group: a traveller party or a caravan
 * @error: return location for a #GError
 *
 * Bandits beset @group now (%LF_HOOK_CARAVAN_ATTACKED first; a handler
 * that consumes it calls the attack off).  Near the player the bandits
 * stand as enemies and the party fights; far away the fight is the
 * party's strength against the bandits', seeded: it costs the loser
 * people, a beaten caravan its goods and gold.
 *
 * Returns: %TRUE when the attack happened; %FALSE with
 *   %LF_ERROR_NOT_ALLOWED (a hostile party, already fighting, routed,
 *   arrived, or called off)
 */
gboolean
lf_living_attack(
	LfLiving       *self,
	LfLivingGroup  *group,
	GError        **error
);

/**
 * lf_living_get_caravan_shop:
 * @self: the living world
 * @group: a caravan
 * @error: return location for a #GError
 *
 * The caravan's shop (a general store of the caravan's quality, key
 * %LF_LIVING_CARAVAN_KEY_BASE + its id) in the session's economy; its
 * merchant buys with the caravan's purse.
 *
 * Returns: (transfer none) (nullable): the shop; %NULL with
 *   %LF_ERROR_NOT_ALLOWED (not a caravan, routed, fighting) or
 *   %LF_ERROR_NOT_FOUND (no economy)
 */
LfShop *
lf_living_get_caravan_shop(
	LfLiving       *self,
	LfLivingGroup  *group,
	GError        **error
);

/**
 * lf_living_request_trade:
 * @self: the living world
 * @group: a caravan
 * @goods: %TRUE for the wagon's goods, %FALSE for the merchant
 * @error: return location for a #GError
 *
 * Readies the caravan's shop and emits #LfLiving::trade-requested.
 *
 * Returns: %TRUE when the trade was offered
 */
gboolean
lf_living_request_trade(
	LfLiving       *self,
	LfLivingGroup  *group,
	gboolean        goods,
	GError        **error
);

/**
 * lf_living_pick:
 * @self: the living world
 * @origin: (array fixed-size=3): the ray's start (the player's eye)
 * @direction: (array fixed-size=3): the unit direction
 * @reach: the longest distance
 * @out_body: (out) (optional): the index of the body met
 *
 * Returns: (transfer none) (nullable): the party whose body the ray
 *   meets nearest within @reach
 */
LfLivingGroup *
lf_living_pick(
	LfLiving     *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        reach,
	guint        *out_body
);

/**
 * lf_living_schedule_raid:
 * @self: the living world
 * @town: (nullable): the target; %NULL picks a town near the player
 * @error: return location for a #GError
 *
 * A raiding party sets out for @town from a town 4 to 30 map pixels
 * away along the roads, announced at once.
 *
 * Returns: (transfer none) (nullable): the raiders, %NULL with an error
 */
LfLivingGroup *
lf_living_schedule_raid(
	LfLiving     *self,
	const gchar  *town,
	GError      **error
);

/**
 * lf_living_raid_add_defenders:
 * @self: the living world
 * @group: a raiding party on its way
 * @strength: defenders' strength to add to its target town
 *
 * The seam for a town watch or a mod: strength added before the raid
 * arrives counts with the town's own (and with %LF_HOOK_RAID_DEFEND).
 *
 * Returns: %FALSE when @group is no pending raid
 */
gboolean
lf_living_raid_add_defenders(
	LfLiving      *self,
	LfLivingGroup *group,
	gint           strength
);

/**
 * lf_living_get_town_defence:
 * @type: an #LfLocationType
 *
 * Returns: a town's own defenders' strength: a city 40, a hamlet 20, a
 *   village 10, anything else 5
 */
gint
lf_living_get_town_defence(LfLocationType type);

/**
 * lf_living_watch_on_patrol:
 * @session: (nullable): the session
 *
 * The gaps unit (G2): with `living.schedules` the town watch walks the
 * streets of the town the player is in: a fifth of the town's defence
 * (lf_living_get_town_defence(): a city 8, a hamlet 4, a village 2,
 * else 1), each a seeded day plan of the watch role
 * (lf_day_plan_get_activity()), those on patrol this hour out (by day
 * and night alike: the watch keeps its shifts when the townsfolk sleep).
 * The people of the town keep that many guards among the walkers.
 *
 * Returns: the watch on patrol now, 0 without schedules or a town
 */
guint
lf_living_watch_on_patrol(LfSession *session);

/**
 * lf_living_is_town_plundered:
 * @self: the living world
 * @town: a town's name
 *
 * Returns: %TRUE while a raid's plunder lasts
 */
gboolean
lf_living_is_town_plundered(
	LfLiving    *self,
	const gchar *town
);

/**
 * lf_living_damage_town:
 * @self: the living world
 * @town: a town's name
 * @buildings: how many buildings to wreck (at most 40 % of the ones that
 *   stand, at least one when any can)
 * @casualties: townspeople lost
 *
 * What a plundering raid does (living.raid-damage; scripts and mods may
 * call it too): picks the buildings (shops, taverns and houses; never a
 * temple, a guild hall, the palace, the bank, a special building or a
 * property of the player's estate) with the world's seeded random
 * source, records them and the dead, and starts the town's repairs: a
 * building every living.repair-days game days.  A wrecked building's
 * doors stay shut (%LF_HOOK_BUILDING_LOCKED denies), the streets of the
 * town hold fewer people, and both are saved with the living world.
 *
 * Returns: the buildings newly wrecked (0 when the town is unknown, its
 *   buildings cannot be read, or they were all wrecked already)
 */
guint
lf_living_damage_town(
	LfLiving    *self,
	const gchar *town,
	guint        buildings,
	guint        casualties
);

/**
 * lf_living_fold_town_damage:
 * @self: the living world
 * @town: a town's name
 * @keys: (array length=n_keys) (nullable): the building keys wrecked
 * @n_keys: how many
 * @casualties: the townspeople lost
 *
 * Folds damage the town took elsewhere (a realm's raid, the gaps unit
 * G5) into the book the save keeps: every key not yet wrecked is
 * wrecked, and the town's dead rise to @casualties when they were fewer.
 * Folding the same damage again changes nothing; the town repairs it on
 * its own clock (living.repair-days).  A town the living world does not
 * know is recorded under its name all the same.
 *
 * Returns: the buildings newly wrecked
 */
guint
lf_living_fold_town_damage(
	LfLiving    *self,
	const gchar *town,
	const gint  *keys,
	guint        n_keys,
	guint        casualties
);

/**
 * lf_living_get_wrecked_buildings:
 * @self: the living world
 * @town: a town's name
 * @n_keys: (out): the number of keys
 *
 * Returns: (transfer full) (array length=n_keys) (nullable): the
 *   building keys (lf_building_directory_make_key()) wrecked in @town,
 *   oldest first; %NULL for none
 */
gint *
lf_living_get_wrecked_buildings(
	LfLiving    *self,
	const gchar *town,
	guint       *n_keys
);

/**
 * lf_living_is_building_wrecked:
 * @self: the living world
 * @town: a town's name
 * @key: a building key
 *
 * Returns: %TRUE while the building lies wrecked
 */
gboolean
lf_living_is_building_wrecked(
	LfLiving    *self,
	const gchar *town,
	gint         key
);

/**
 * lf_living_get_casualties:
 * @self: the living world
 * @town: a town's name
 *
 * Returns: the townspeople the town has lost and not yet replaced
 */
guint
lf_living_get_casualties(
	LfLiving    *self,
	const gchar *town
);

/**
 * lf_living_get_repair_cost:
 * @self: the living world
 * @town: a town's name
 *
 * Returns: the gold it costs to repair every wrecked building of @town
 */
gint
lf_living_get_repair_cost(
	LfLiving    *self,
	const gchar *town
);

/**
 * lf_living_repair_building:
 * @self: the living world
 * @town: a town's name
 * @key: a wrecked building's key
 * @error: return location for a #GError
 *
 * The player pays %LF_LIVING_REPAIR_COST gold and the building is whole
 * again (one of the lost townspeople's places is filled).  In the game
 * the player grabs the wrecked building's door twice.
 *
 * Returns: %TRUE when repaired; %LF_ERROR_NOT_FOUND for a building that
 *   is not wrecked, %LF_ERROR_NOT_ALLOWED without the gold
 */
gboolean
lf_living_repair_building(
	LfLiving     *self,
	const gchar  *town,
	gint          key,
	GError      **error
);

/**
 * lf_living_repair_town:
 * @self: the living world
 * @town: a town's name
 * @error: return location for a #GError
 *
 * Repairs the town's wrecked buildings, oldest first, for as long as the
 * player's gold lasts.
 *
 * Returns: the buildings repaired; 0 with an error when nothing is
 *   wrecked or the player cannot pay for the first
 */
guint
lf_living_repair_town(
	LfLiving     *self,
	const gchar  *town,
	GError      **error
);

/**
 * lf_living_get_next_raid:
 * @self: the living world
 *
 * Returns: the world second (lf_world_time_to_seconds()) of the next
 *   scheduled raid, 0 before one is drawn
 */
guint64
lf_living_get_next_raid(LfLiving *self);

/**
 * lf_living_save_state:
 * @self: the living world
 *
 * Returns: (transfer floating): the section's state
 */
GVariant *
lf_living_save_state(LfLiving *self);

/**
 * lf_living_restore_state:
 * @self: the living world
 * @state: a state from lf_living_save_state()
 * @error: return location for a #GError
 *
 * Replaces the parties, raids and plunder with @state; a malformed
 * state leaves everything as it was (%LF_ERROR_PARSE).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_living_restore_state(
	LfLiving  *self,
	GVariant  *state,
	GError   **error
);

/**
 * lf_living_clear:
 * @self: the living world
 *
 * Empties the roads (a new game).
 */
void
lf_living_clear(LfLiving *self);

G_END_DECLS

#endif /* LF_LIVING_H */
