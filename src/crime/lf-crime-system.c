/*
 * lf-crime-system.c - crimes, witnesses, guards and the legal reputation of regions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.6 (m6-crime).  Ports Daggerfall Unity's crime handling (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop):
 *
 *  - PlayerEntity: CrimeCommitted, reputationLossPerCrime and
 *    LowerRepForCrime (the region's legal reputation and its people
 *    faction), RegionData.LegalRep, SeverePunishmentFlags (banishment),
 *    SpawnCityGuards (the guards' count and cap, the witnesses), the
 *    per-minute guards of a low reputation or a banishment,
 *    SurrenderToCityGuards and CourtWindow (the arrest),
 *    PlayerGPS_OnExitLocationRect and fast travel (the pursuit ends);
 *  - PlayerActivate: the locked building doors (ActivateStaticDoor:
 *    lockedExteriorDoor, LookAtInteriorLock, the exterior lock pick with
 *    its one try per skill level), Pickpocket;
 *  - DaggerfallActionDoor.AttemptLockpicking (interior doors);
 *  - DaggerfallEntityBehaviour.HandleAttackFromSource and WeaponManager
 *    (assault and murder of people and guards);
 *  - DaggerfallInventoryWindow.AttemptPrivatePropertyTheft and
 *    DaggerfallTradeWindow.DoSteal (theft);
 *  - DaggerfallRestWindow.CanRest (vagrancy) with IllegalRestWarning.
 *
 * Differences from DFU (docs/crime/crime.org): the reputation loss is
 * taken when a witnessed crime is committed (once per pursuit, a worse
 * crime adds the difference) instead of at the first guard's hit; a
 * guard reaching the player asks "do you surrender?" (EnemyAttack's
 * TEXT.RSC 15 prompt at the first guard's hit) when a presenter (the
 * windowed game) listens, else applies the forced surrender rule at
 * once; after a refusal the rule decides at the guard's fatal hit (M7
 * parity); breaking into a building is a crime when
 * a person sees the pick (DFU never punishes exterior lock picks) or
 * finds the player inside afterwards (trespassing); theft from house
 * furniture is rolled per item taken instead of per window close.
 */

#include "librefall.h"
#include "economy/lf-economy-private.h"
#include "crime/lf-crime-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* object data on the session's LfWorld: a GWeakRef to the crime system */
#define WORLD_DATA_KEY "lf-crime-system"

/* player-facing texts (librefall's own wording) */
#define TEXT_LOCKED_BUILDING   "This building is locked."
#define TEXT_PICK_SUCCESS      "You pick the lock."
#define TEXT_PICK_FAILURE      "You fail to pick the lock."
#define TEXT_TOO_FAR           "You are too far away."
#define TEXT_NOT_SUCCESSFUL    "You are not successful."
#define TEXT_NOTHING_VALUABLE  "You find nothing of value."
#define TEXT_REST_WARNING      "Resting in town is against the law; rest again to camp anyway."
#define TEXT_REST_ILLEGAL      "Camping inside the town walls is against the law."

/* game seconds in a minute and an hour */
#define SECONDS_PER_MINUTE (60u)
#define SECONDS_PER_HOUR   (3600u)

/* catch-up minutes of the per-minute guards; longer jumps (rest, travel,
 * prison) are skipped as PreventEnemySpawns does */
#define MAX_CATCH_UP_MINUTES (60u)

/* eye heights for the witnesses' line of sight (metres above the feet) */
#define WITNESS_EYE_HEIGHT (1.6f)
#define PLAYER_EYE_HEIGHT  (1.0f)

struct _LfCrimeSystem {
	GObject     parent_instance;

	LfConfig   *config;   /* owned */
	LfHookBus  *hooks;    /* owned */
	LfSession  *session;  /* weak pointer (lf_crime_system_attach()) */
	LfWorld    *world;    /* weak pointer: the world carrying our object data */

	/* the pursuit */
	LfCrime     crime;
	gint        region;            /* the pursuit's region, -1 */
	gint        pursuit_x;
	gint        pursuit_y;
	gboolean    has_pursuit_pixel;
	gboolean    pursuit_in_town;   /* committed inside a town's area */
	gint        loss_applied;      /* reputation the pursuit took */
	gboolean    arrested;
	gint        half_lost;         /* given back after the sentence */
	gboolean    surrender_rolled;  /* the guards decided to fight on */
	gboolean    surrender_asked;   /* "do you surrender?" was put (DFU
	                                * HaveShownSurrenderToGuardsDialogue) */
	gboolean    arrest_pending;    /* a fatal hit became a surrender */

	/* the regions */
	gint        legal[LF_REGION_COUNT];
	gboolean    banished[LF_REGION_COUNT];

	/* lock picking: "<map id>:<key>" -> skill of the last failed exterior
	 * pick (saved); "<space key>:<load id>" -> the same for interior
	 * doors (DFU keeps it on the door; not saved) */
	GHashTable *lockpicks;
	GHashTable *door_failures;

	/* the people the player tried to pickpocket (load ids; per space) */
	GHashTable *pickpocketed;

	/* the per-minute guards */
	guint64     last_minute;
	gboolean    have_minute;

	/* the building the player broke into (packed key, location map id) */
	gint        broken_key;
	gint        broken_map_id;
	gboolean    broken_in;
	gboolean    trespass_reported;

	/* the illegal rest warning (ui.illegal-rest-warning) */
	gboolean    rest_warned;
	guint64     rest_warned_hour;

	/* hook handlers */
	guint       damage_id;
	guint       died_id;
	guint       picked_id;
};

G_DEFINE_FINAL_TYPE(LfCrimeSystem, lf_crime_system, G_TYPE_OBJECT)

enum {
	SIGNAL_COURT,
	SIGNAL_SURRENDER_ASKED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ------------------------------------------------------------------ */
/* object                                                              */
/* ------------------------------------------------------------------ */

/* drops the world's object data when it still points at us */
static void
detach_world(LfCrimeSystem *self)
{
	GWeakRef *ref;
	GObject *owner;

	if (self->world == NULL)
		return;
	ref = (GWeakRef *)g_object_get_data(G_OBJECT(self->world), WORLD_DATA_KEY);
	if (ref != NULL) {
		owner = (GObject *)g_weak_ref_get(ref);
		if (owner == G_OBJECT(self) || owner == NULL)
			g_object_set_data(G_OBJECT(self->world), WORLD_DATA_KEY, NULL);
		if (owner != NULL)
			g_object_unref(owner);
	}
	g_clear_weak_pointer(&self->world);
}

static void
lf_crime_system_dispose(GObject *object)
{
	LfCrimeSystem *self;

	self = LF_CRIME_SYSTEM(object);
	if (self->hooks != NULL) {
		if (self->damage_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->damage_id);
		if (self->died_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->died_id);
		if (self->picked_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->picked_id);
		self->damage_id = 0;
		self->died_id = 0;
		self->picked_id = 0;
	}
	detach_world(self);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_crime_system_parent_class)->dispose(object);
}

static void
lf_crime_system_finalize(GObject *object)
{
	LfCrimeSystem *self;

	self = LF_CRIME_SYSTEM(object);
	g_clear_pointer(&self->lockpicks, g_hash_table_unref);
	g_clear_pointer(&self->door_failures, g_hash_table_unref);
	g_clear_pointer(&self->pickpocketed, g_hash_table_unref);
	G_OBJECT_CLASS(lf_crime_system_parent_class)->finalize(object);
}

static void
lf_crime_system_class_init(LfCrimeSystemClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_crime_system_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_crime_system_finalize;

	/* documented in lf-crime-system.h */
	signals[SIGNAL_COURT] = g_signal_new("court", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_CRIME);
	signals[SIGNAL_SURRENDER_ASKED] = g_signal_new("surrender-asked", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_CRIME);
}

/* the pursuit ends: nothing pursued, no arrest */
static void
clear_pursuit(LfCrimeSystem *self)
{
	self->crime = LF_CRIME_NONE;
	self->region = -1;
	self->has_pursuit_pixel = FALSE;
	self->pursuit_in_town = FALSE;
	self->loss_applied = 0;
	self->arrested = FALSE;
	self->surrender_rolled = FALSE;
	self->surrender_asked = FALSE;
	self->arrest_pending = FALSE;
}

static void
lf_crime_system_init(LfCrimeSystem *self)
{
	self->lockpicks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->door_failures = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->pickpocketed = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	clear_pursuit(self);
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

/* a region index inside the table, else -1 */
static gint
valid_region(gint region)
{
	return region >= 0 && region < LF_REGION_COUNT ? region : -1;
}

/* the session's player, or NULL */
static LfEntity *
session_player(LfSession *session)
{
	LfPlayer *player;

	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/* M7: PlayerEntity.TallyCrimeGuildRequirements (the guilds' invitations) */
static void
tally_crime_guild(
	LfSession *session,
	gboolean   thieving,
	guint      amount
){
	if (lf_session_get_guilds(session) != NULL)
		lf_guild_manager_tally_crime(lf_session_get_guilds(session), session, thieving, amount);
}

/* tallies a skill use of the player (DFU TallySkill) */
static void
tally(
	LfSession *session,
	LfSkill    skill
){
	LfPlayer *player;

	player = lf_session_get_player(session);
	if (player != NULL)
		lf_player_tally_skill(player, skill, 1);
}

/* the current game minute of the session's clock */
static gboolean
current_seconds(
	LfSession *session,
	guint64   *out
){
	LfWorldTime *clock;

	clock = lf_session_get_world_time(session);
	if (clock == NULL)
		return FALSE;
	*out = lf_world_time_to_seconds(clock);
	return TRUE;
}

/* the map id of the player's location, -1 without */
static gint
location_map_id(LfSession *session)
{
	LfWorld *world;
	LfLocation *location;

	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	return location != NULL ? (gint)lf_location_get_summary(location)->map_id : -1;
}

/* the distance between two points */
static gfloat
distance3(
	const gfloat *a,
	const gfloat *b
){
	gfloat dx;
	gfloat dy;
	gfloat dz;

	dx = a[0] - b[0];
	dy = a[1] - b[1];
	dz = a[2] - b[2];
	return sqrtf(dx * dx + dy * dy + dz * dz);
}

/*
 * sees_player:
 * PlayerEntity.SpawnCityGuards' witness: within the witness distance
 * and with a clear line from the person's eyes to the player's (DFU
 * also wants the player within 95 degrees of the person's facing; a
 * person here has no facing, so anyone near with a line of sight sees).
 */
static gboolean
sees_player(
	LfSession    *session,
	const gfloat *person_feet,
	const gfloat *player_feet
){
	LfWorld *world;
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gfloat from[3];
	gfloat to[3];
	gfloat dir[3];
	gfloat length;
	gdouble reach;

	reach = lf_crime_table_double("guards/witness-distance", 77.5);
	if ((gdouble)distance3(person_feet, player_feet) > reach)
		return FALSE;
	from[0] = person_feet[0];
	from[1] = person_feet[1] + WITNESS_EYE_HEIGHT;
	from[2] = person_feet[2];
	to[0] = player_feet[0];
	to[1] = player_feet[1] + PLAYER_EYE_HEIGHT;
	to[2] = player_feet[2];
	dir[0] = to[0] - from[0];
	dir[1] = to[1] - from[1];
	dir[2] = to[2] - from[2];
	length = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (length < 1e-4f)
		return TRUE;
	dir[0] /= length;
	dir[1] /= length;
	dir[2] /= length;
	world = lf_session_get_world(session);
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (collision == NULL)
		return TRUE;
	return !lf_collision_world_raycast(collision, from, dir, length, &hit) ||
	       hit.distance >= length - 0.05f;
}

/*
 * seen_by_person:
 * Whether any living person of the active space sees the player; with
 * @building_key >= 0 only the people of that building count.
 */
static gboolean
seen_by_person(
	LfSession *session,
	gint       building_key
){
	LfNpcManager *npcs;
	LfNpc *npc;
	gfloat feet[3];
	gfloat at[3];
	guint count;
	guint i;

	npcs = lf_session_get_npcs(session);
	if (npcs == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	count = lf_npc_manager_get_count(npcs);
	for (i = 0; i < count; i++) {
		npc = lf_npc_manager_get_npc(npcs, i);
		if (npc == NULL || lf_npc_is_dead(npc))
			continue;
		if (building_key >= 0 && lf_npc_get_building_key(npc) != building_key)
			continue;
		lf_npc_get_position(npc, at);
		if (sees_player(session, at, feet))
			return TRUE;
	}
	return FALSE;
}

/* living city watch entities of the active space */
static guint
count_guards(LfSession *session)
{
	LfEntityManager *entities;
	LfEntity *entity;
	guint count;
	guint guards;
	guint i;

	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return 0;
	guards = 0;
	count = lf_entity_manager_get_count(entities);
	for (i = 0; i < count; i++) {
		entity = lf_entity_manager_get_entity(entities, i);
		if (entity != NULL && !lf_entity_is_dead(entity) &&
		    lf_entity_get_team(entity) == LF_MOBILE_TEAM_CITY_WATCH)
			guards++;
	}
	return guards;
}

/* the nearest living guard within @reach of the player, NULL without */
static LfEntity *
guard_within(
	LfSession *session,
	gfloat     reach
){
	LfEntityManager *entities;
	LfEntity *entity;
	LfEntity *best;
	gfloat feet[3];
	gfloat at[3];
	gfloat best_d;
	gfloat d;
	guint count;
	guint i;

	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return NULL;
	lf_session_get_player_position(session, feet);
	best = NULL;
	best_d = reach;
	count = lf_entity_manager_get_count(entities);
	for (i = 0; i < count; i++) {
		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || lf_entity_is_dead(entity) ||
		    lf_entity_get_team(entity) != LF_MOBILE_TEAM_CITY_WATCH)
			continue;
		lf_entity_get_position(entity, at);
		d = distance3(at, feet);
		if (d <= best_d) {
			best_d = d;
			best = entity;
		}
	}
	return best;
}

/*
 * call_guards:
 * SpawnCityGuards(true) through the people's manager: 2 .. 5 guards
 * while no more than the cap are about; never in a dungeon or outside
 * a town.
 */
static void
call_guards(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	LfNpcManager *npcs;
	LfRandom *random;
	gint min_count;
	gint max_count;
	gint count;

	if (!lf_crime_is_player_in_town(session, FALSE, FALSE))
		return;
	if ((gint)count_guards(session) > lf_crime_table_int("guards/max-active", 5))
		return;
	npcs = lf_session_get_npcs(session);
	random = lf_session_get_random(session);
	if (npcs == NULL)
		return;
	min_count = lf_crime_table_int("guards/spawn-min", 2);
	max_count = lf_crime_table_int("guards/spawn-max", 5);
	count = random != NULL ? lf_random_range_inclusive(random, min_count, MAX(min_count, max_count))
	                       : min_count;
	if (lf_npc_manager_spawn_guards(npcs, session, (guint)MAX(count, 1), &error) == 0 && error != NULL)
		g_debug("crime: no guards: %s", error->message);
}

/*
 * change_people_faction:
 * LowerRepForCrime's second half: the region's people faction
 * (FindFactionByTypeAndRegion(15, region)) by @delta, with propagation.
 */
static void
change_people_faction(
	LfSession   *session,
	gint         region,
	gint         delta,
	const gchar *reason
){
	g_autoptr(GArray) ids = NULL;
	LfFactionTable *factions;
	const LfFactionData *data;
	guint i;

	if (delta == 0 || region < 0)
		return;
	factions = lf_session_get_factions(session);
	if (factions == NULL)
		return;
	ids = lf_faction_table_get_ids(factions);
	if (ids == NULL)
		return;
	for (i = 0; i < ids->len; i++) {
		data = lf_faction_table_get_faction(factions, g_array_index(ids, gint, i));
		if (data != NULL && data->type == (gint)LF_FACTION_TYPE_PEOPLE && data->region == region) {
			lf_faction_table_change_reputation(factions, data->id, delta, TRUE, reason);
			return;
		}
	}
}

/* posts a message to the player when there is a session */
static void
post(
	LfSession   *session,
	const gchar *text
){
	if (session != NULL && text != NULL)
		lf_session_post_message(session, text);
}

/* ------------------------------------------------------------------ */
/* public                                                              */
/* ------------------------------------------------------------------ */

/* the hook handlers (below) */
static gboolean on_damage(LfHookEvent *event, gpointer user_data);
static gboolean on_entity_died(LfHookEvent *event, gpointer user_data);
static gboolean on_item_picked_up(LfHookEvent *event, gpointer user_data);

/*
 * lf_crime_system_new:
 * The guards' damage and deaths and the items taken are followed
 * through the bus; the handlers do nothing until a session is attached.
 */
LfCrimeSystem *
lf_crime_system_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfCrimeSystem *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfCrimeSystem *)g_object_new(LF_TYPE_CRIME_SYSTEM, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	lf_crime_system_reset(self);
	self->damage_id = lf_hook_bus_connect(hooks, LF_HOOK_DAMAGE, on_damage, self, NULL,
	                                      LF_HOOK_PRIORITY_LATE);
	self->died_id = lf_hook_bus_connect(hooks, LF_HOOK_ENTITY_DIED, on_entity_died, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->picked_id = lf_hook_bus_connect(hooks, LF_HOOK_ITEM_PICKED_UP, on_item_picked_up, self,
	                                      NULL, LF_HOOK_PRIORITY_DEFAULT);
	return self;
}

/*
 * lf_crime_system_attach:
 * The weak session, and a weak reference to us on its world so the
 * activation's door block finds us.
 */
void
lf_crime_system_attach(
	LfCrimeSystem *self,
	LfSession     *session
){
	LfWorld *world;
	GWeakRef *ref;

	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (session != self->session)
		g_set_weak_pointer(&self->session, session);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world == self->world)
		return;
	detach_world(self);
	if (world == NULL)
		return;
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, self);
	g_object_set_data_full(G_OBJECT(world), WORLD_DATA_KEY, ref, (GDestroyNotify)lf_crime_weak_ref_free);
	g_set_weak_pointer(&self->world, world);
}

LfCrime
lf_crime_system_get_crime(LfCrimeSystem *self)
{
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), LF_CRIME_NONE);

	return self->crime;
}

gint
lf_crime_system_get_region(LfCrimeSystem *self)
{
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), -1);

	return self->crime != LF_CRIME_NONE ? self->region : -1;
}

gboolean
lf_crime_system_is_arrested(LfCrimeSystem *self)
{
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);

	return self->arrested;
}

/*
 * lf_crime_system_commit:
 * The hook first (with the reputation the region will have), then the
 * loss (reputation-changed), then the guards: the documented order.
 */
void
lf_crime_system_commit(
	LfCrimeSystem *self,
	LfSession     *session,
	LfCrime        crime,
	gboolean       witnessed
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *nick;
	LfCrime pursued;
	gint region;
	gint loss;
	gint delta;
	gint after;
	gint map_x;
	gint map_y;

	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	nick = lf_enum_to_nick(LF_TYPE_CRIME, (gint)crime);
	if (crime == LF_CRIME_NONE || nick == NULL)
		return;
	/* M7 (special lane request 7): nobody records the crimes of a beast
	 * (DFU LycanthropyEffect.SuppressCrime) */
	if (session != NULL && lf_session_get_player(session) != NULL &&
	    lf_entity_get_effects(LF_ENTITY(lf_session_get_player(session))) != NULL &&
	    lf_curses_suppresses_crime(lf_entity_get_effects(LF_ENTITY(lf_session_get_player(session)))))
		return;
	if (session != NULL)
		lf_crime_system_attach(self, session);
	region = session != NULL ? valid_region(lf_crime_get_player_region(session)) : -1;

	/* --- what the crime will cost --- */
	delta = 0;
	pursued = self->crime;
	if (crime == LF_CRIME_LOAN_DEFAULT) {
		/* LoanChecker: the reputation only, nobody pursues a debtor */
		delta = witnessed ? lf_crime_get_reputation_loss(crime) : 0;
	} else if (witnessed) {
		/* the worse crime is pursued; the loss is the pursuit's once */
		if (pursued == LF_CRIME_NONE || self->arrested ||
		    lf_crime_get_reputation_loss(crime) >= lf_crime_get_reputation_loss(pursued))
			pursued = crime;
		loss = lf_crime_get_reputation_loss(pursued);
		if (self->crime == LF_CRIME_NONE || self->region != region || self->arrested)
			delta = loss;
		else
			delta = MAX(loss - self->loss_applied, 0);
	}
	after = region >= 0 ? CLAMP(self->legal[region] - delta, LF_REPUTATION_MIN, LF_REPUTATION_MAX) : 0;

	/* --- announce --- */
	event = lf_hook_event_new(LF_HOOK_CRIME_COMMITTED);
	lf_hook_event_set_string(event, "crime", nick);
	lf_hook_event_set_int(event, "region", region);
	lf_hook_event_set_boolean(event, "witnessed", witnessed);
	lf_hook_event_set_int(event, "legal-reputation", after);
	lf_hook_bus_emit(self->hooks, event);
	g_debug("crime: %s in region %d (%s)", nick, region, witnessed ? "witnessed" : "unseen");

	if (!witnessed)
		return;

	/* --- the reputation --- */
	if (region >= 0 && delta > 0) {
		lf_crime_system_change_legal_reputation(self, region, -delta, "crime");
		if (session != NULL)
			change_people_faction(session, region, -(delta / 2), "crime");
	}
	if (crime == LF_CRIME_LOAN_DEFAULT)
		return;

	/* --- the pursuit --- */
	if (self->crime == LF_CRIME_NONE || self->region != region || self->arrested) {
		self->loss_applied = 0;
		self->surrender_rolled = FALSE;
		self->surrender_asked = FALSE;
		self->arrest_pending = FALSE;
		self->arrested = FALSE;
	}
	self->loss_applied += delta;
	self->crime = pursued;
	self->region = region;
	self->has_pursuit_pixel = FALSE;
	self->pursuit_in_town = FALSE;
	if (session != NULL) {
		LfWorld *world;

		world = lf_session_get_world(session);
		if (world != NULL && lf_world_get_map_pixel(world, &map_x, &map_y)) {
			self->pursuit_x = map_x;
			self->pursuit_y = map_y;
			self->has_pursuit_pixel = TRUE;
		}
		self->pursuit_in_town = lf_crime_is_player_in_town(session, TRUE, FALSE);
		call_guards(session);
	}
}

void
lf_crime_system_clear_crime(LfCrimeSystem *self)
{
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));

	clear_pursuit(self);
}

gint
lf_crime_system_get_legal_reputation(
	LfCrimeSystem *self,
	gint           region
){
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), 0);

	if (valid_region(region) < 0)
		return 0;
	return self->legal[region];
}

gint
lf_crime_system_change_legal_reputation(
	LfCrimeSystem *self,
	gint           region,
	gint           delta,
	const gchar   *reason
){
	g_autoptr(LfHookEvent) event = NULL;
	gint previous;
	gint value;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), 0);

	if (valid_region(region) < 0)
		return 0;
	previous = self->legal[region];
	value = CLAMP(previous + delta, LF_REPUTATION_MIN, LF_REPUTATION_MAX);
	self->legal[region] = value;
	if (value == previous)
		return value;

	event = lf_hook_event_new(LF_HOOK_REPUTATION_CHANGED);
	lf_hook_event_set_string(event, "kind", "legal");
	lf_hook_event_set_int(event, "region", region);
	lf_hook_event_set_int(event, "previous", previous);
	lf_hook_event_set_int(event, "reputation", value);
	lf_hook_event_set_int(event, "delta", value - previous);
	if (reason != NULL)
		lf_hook_event_set_string(event, "reason", reason);
	lf_hook_bus_emit(self->hooks, event);
	return value;
}

gboolean
lf_crime_system_is_banished(
	LfCrimeSystem *self,
	gint           region
){
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);

	if (valid_region(region) < 0)
		return FALSE;
	return self->banished[region];
}

void
lf_crime_system_set_banished(
	LfCrimeSystem *self,
	gint           region,
	gboolean       banished
){
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));

	if (valid_region(region) < 0)
		return;
	self->banished[region] = banished ? TRUE : FALSE;
}

/*
 * lf_crime_system_arrest:
 * PlayerEntity.CourtWindow: out of any interior first, then the court.
 */
gboolean
lf_crime_system_arrest(
	LfCrimeSystem  *self,
	LfSession      *session,
	GError        **error
){
	g_autoptr(LfHookEvent) event = NULL;
	LfCrime crime;
	LfEntity *player;
	LfWorld *world;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (session != NULL)
		lf_crime_system_attach(self, session);
	if (self->crime == LF_CRIME_NONE)
		return FALSE;

	/* --- out of the building, alive --- */
	if (session != NULL) {
		world = lf_session_get_world(session);
		if (world != NULL && lf_world_get_space(world) == LF_SPACE_INTERIOR) {
			g_autoptr(GError) local = NULL;

			if (!lf_world_exit_interior(world, &local))
				g_debug("crime: arrest: staying inside: %s", local->message);
		}
		player = session_player(session);
		if (player != NULL && !lf_entity_is_dead(player) && lf_entity_get_health(player) < 1)
			lf_entity_set_health(player, 1);
	}

	/* --- the arrest, then the court --- */
	crime = self->crime;
	self->arrested = TRUE;
	self->half_lost = lf_crime_get_reputation_loss(crime) / 2;
	event = lf_hook_event_new(LF_HOOK_ARRESTED);
	lf_hook_event_set_string(event, "crime", lf_enum_to_nick(LF_TYPE_CRIME, (gint)crime));
	lf_hook_event_set_int(event, "region", self->region);
	lf_hook_bus_emit(self->hooks, event);
	g_signal_emit(self, signals[SIGNAL_COURT], 0, crime);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* update                                                              */
/* ------------------------------------------------------------------ */

/* leaving the pursuit's town ends it (OnExitLocationRect, fast travel) */
static void
follow_pursuit(
	LfCrimeSystem *self,
	LfSession     *session
){
	LfWorld *world;
	gint map_x;
	gint map_y;

	if (self->crime == LF_CRIME_NONE || self->arrested)
		return;
	world = lf_session_get_world(session);
	if (world == NULL)
		return;
	if (self->has_pursuit_pixel && lf_world_get_map_pixel(world, &map_x, &map_y) &&
	    (map_x != self->pursuit_x || map_y != self->pursuit_y)) {
		g_debug("crime: the pursuit ends (another map pixel)");
		clear_pursuit(self);
		return;
	}
	if (self->pursuit_in_town && lf_world_get_space(world) == LF_SPACE_EXTERIOR &&
	    !lf_crime_is_player_in_town(session, TRUE, FALSE)) {
		g_debug("crime: the pursuit ends (out of town)");
		clear_pursuit(self);
	}
}

/*
 * forced_surrender:
 * SurrenderToCityGuards(false): a legal reputation above 0 always
 * goes to court, below -20 never (the guards fight on), else on a coin
 * flip.
 */
static gboolean
forced_surrender(
	LfCrimeSystem *self,
	LfSession     *session
){
	LfRandom *random;
	gint legal;

	legal = lf_crime_system_get_legal_reputation(self, self->region);
	if (legal > 0)
		return TRUE;
	if (legal < -20)
		return FALSE;
	random = lf_session_get_random(session);
	return random == NULL || lf_random_range(random, 0, 2) != 0;
}

/* the pending arrest (a fatal hit or a "yes") goes to court */
static void
arrest_now(
	LfCrimeSystem *self,
	LfSession     *session
){
	g_autoptr(GError) error = NULL;

	self->arrest_pending = FALSE;
	if (!lf_crime_system_arrest(self, session, &error) && error != NULL)
		g_debug("crime: arrest: %s", error->message);
}

/*
 * guards_reach:
 * A guard next to the player.  With a presenter connected to
 * #LfCrimeSystem::surrender-asked (the windowed game's yes / no box)
 * the first reach of a pursuit asks; the answer comes through
 * lf_crime_system_answer_surrender(), a refusal leaves the decision to
 * the guards' fatal hit (on_damage()).  Without one the forced rule is
 * rolled at once, once per pursuit.
 */
static void
guards_reach(
	LfCrimeSystem *self,
	LfSession     *session
){
	if (self->crime == LF_CRIME_NONE || self->arrested)
		return;
	if (self->arrest_pending) {
		arrest_now(self, session);
		return;
	}
	if (self->surrender_rolled || self->surrender_asked)
		return;
	if (guard_within(session, (gfloat)lf_crime_table_double("guards/arrest-distance", 2.5)) == NULL)
		return;
	if (g_signal_has_handler_pending(self, signals[SIGNAL_SURRENDER_ASKED], 0, FALSE)) {
		self->surrender_asked = TRUE;
		g_signal_emit(self, signals[SIGNAL_SURRENDER_ASKED], 0, self->crime);
		return;
	}
	if (!forced_surrender(self, session)) {
		self->surrender_rolled = TRUE;
		g_debug("crime: the guards fight on");
		return;
	}
	arrest_now(self, session);
}

/*
 * lf_crime_system_answer_surrender:
 * SurrenderToGuardsDialogue_OnButtonClick: yes is
 * SurrenderToCityGuards(true) (always the court), no lets the guards
 * fight on.
 */
gboolean
lf_crime_system_answer_surrender(
	LfCrimeSystem  *self,
	LfSession      *session,
	gboolean        surrender,
	GError        **error
){
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->crime == LF_CRIME_NONE || self->arrested) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "crime: nobody asks for a surrender");
		return FALSE;
	}
	self->surrender_asked = TRUE;
	if (!surrender) {
		g_debug("crime: the player refuses to surrender");
		return FALSE;
	}
	return lf_crime_system_arrest(self, session, error);
}

gboolean
lf_crime_system_is_surrender_asked(LfCrimeSystem *self)
{
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);

	return self->surrender_asked;
}

/* law.enabled and law.challenge: the law's challenge replaces the roll */
static gboolean
law_challenges(LfCrimeSystem *self)
{
	gboolean enabled;
	gboolean challenge;

	if (self->config == NULL)
		return FALSE;
	g_object_get(self->config, "law-enabled", &enabled, "law-challenge", &challenge, NULL);
	return enabled && challenge;
}

/*
 * minute_guards:
 * PlayerEntity.Update's per-minute loop: a reputation below -10 (5%)
 * or a banishment (10%) is a criminal conspiracy when a person sees the
 * player.  Rolls are made only in those cases, so a law-abiding game's
 * random stream never moves.
 */
static void
minute_guards(
	LfCrimeSystem *self,
	LfSession     *session
){
	LfRandom *random;
	guint64 seconds;
	guint64 minute;
	guint64 passed;
	guint64 i;
	gint region;

	if (!current_seconds(session, &seconds))
		return;
	minute = seconds / SECONDS_PER_MINUTE;
	if (!self->have_minute || minute < self->last_minute) {
		self->have_minute = TRUE;
		self->last_minute = minute;
		return;
	}
	passed = minute - self->last_minute;
	self->last_minute = minute;
	if (passed == 0 || passed > MAX_CATCH_UP_MINUTES)
		return;

	region = valid_region(lf_crime_get_player_region(session));
	if (region < 0 || (self->legal[region] >= -10 && !self->banished[region]))
		return;
	if (self->arrested || !lf_crime_is_player_in_town(session, FALSE, FALSE))
		return;
	/* M13 (U13.8): with law.challenge the watch challenges the player
	 * instead (lf-law.c rolls the same odds) */
	if (law_challenges(self))
		return;
	random = lf_session_get_random(session);
	if (random == NULL)
		return;
	for (i = 0; i < passed; i++) {
		gboolean called;

		called = FALSE;
		if (self->legal[region] < -10 && lf_random_success_roll(random, 5))
			called = TRUE;
		if (self->banished[region] && lf_random_success_roll(random, 10))
			called = TRUE;
		if (called && seen_by_person(session, -1)) {
			lf_crime_system_commit(self, session, LF_CRIME_CRIMINAL_CONSPIRACY, TRUE);
			return;
		}
	}
}

/*
 * trespassing:
 * The people of a building the player broke into find them inside.
 */
static void
trespassing(
	LfCrimeSystem *self,
	LfSession     *session
){
	LfWorld *world;
	LfBuildingKey key;
	gint packed;

	if (!self->broken_in)
		return;
	world = lf_session_get_world(session);
	if (world == NULL)
		return;
	switch (lf_world_get_space(world)) {
	case LF_SPACE_INTERIOR:
		break;
	case LF_SPACE_EXTERIOR:
	default:
		/* outside again (or never got in): the break-in is over */
		self->broken_in = FALSE;
		return;
	}
	if (self->trespass_reported || !lf_world_get_interior(world, &key, NULL))
		return;
	packed = lf_building_directory_make_key(key.block_x, key.block_y, key.record);
	if (packed != self->broken_key || location_map_id(session) != self->broken_map_id)
		return;
	if (!seen_by_person(session, packed))
		return;
	self->trespass_reported = TRUE;
	lf_crime_system_commit(self, session, LF_CRIME_TRESPASSING, TRUE);
}

void
lf_crime_system_update(
	LfCrimeSystem *self,
	LfSession     *session,
	gdouble        delta
){
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));
	g_return_if_fail(LF_IS_SESSION(session));

	(void)delta;
	lf_crime_system_attach(self, session);
	if (lf_session_is_player_dead(session))
		return;
	follow_pursuit(self, session);
	trespassing(self, session);
	guards_reach(self, session);
	minute_guards(self, session);
}

/* ------------------------------------------------------------------ */
/* pickpocketing, assault, theft                                       */
/* ------------------------------------------------------------------ */

gboolean
lf_crime_system_pickpocket(
	LfCrimeSystem  *self,
	LfSession      *session,
	LfNpc          *npc,
	GError        **error
){
	LfEntity *player;
	LfRandom *random;
	gfloat feet[3];
	gfloat at[3];
	LfCrimeSkillContext ctx;
	gint64 *id;
	gint64 load_id;
	gint chance;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	lf_crime_system_attach(self, session);
	player = session_player(session);
	random = lf_session_get_random(session);
	if (player == NULL || random == NULL || lf_entity_is_dead(player)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "pickpocket: there is no player");
		return FALSE;
	}
	if (lf_npc_is_dead(npc)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "pickpocket: the person is dead");
		return FALSE;
	}
	load_id = (gint64)lf_npc_get_load_id(npc);
	if (g_hash_table_contains(self->pickpocketed, &load_id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "pickpocket: you already tried this person");
		return FALSE;
	}

	/* --- within reach --- */
	lf_session_get_player_position(session, feet);
	lf_npc_get_position(npc, at);
	if ((gdouble)distance3(feet, at) > lf_crime_table_double("guards/pickpocket-distance", 3.2)) {
		post(session, TEXT_TOO_FAR);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "pickpocket: too far away");
		return FALSE;
	}
	id = g_new(gint64, 1);
	*id = load_id;
	g_hash_table_add(self->pickpocketed, id);

	/* --- the attempt --- */
	tally(session, LF_SKILL_PICKPOCKET);
	lf_thief_gear_fill_context(session, player, &ctx);
	chance = lf_crime_pickpocket_resolved(lf_entity_get_skill(player, LF_SKILL_PICKPOCKET), &ctx);
	/* G9: the Pickpocket master's Light Fingers */
	if (lf_mastery_get_for_session(session) != NULL)
		chance = CLAMP(chance + lf_mastery_get_perk_bonus(lf_mastery_get_for_session(session),
		                                                  LF_SKILL_PICKPOCKET), 0, 100);
	if (lf_random_success_roll(random, chance)) {
		if (!lf_random_success_roll(random, 33)) {
			g_autofree gchar *text = NULL;
			gint gold;

			gold = lf_random_range_inclusive(random, 1, 6);
			lf_entity_set_gold(player, lf_entity_get_gold(player) + gold);
			text = gold == 1 ? g_strdup("You pinched a gold piece.")
			                 : g_strdup_printf("You pinched %d gold pieces.", gold);
			post(session, text);
			tally_crime_guild(session, TRUE, 1);
		} else {
			post(session, TEXT_NOTHING_VALUABLE);
		}
		return TRUE;
	}
	post(session, TEXT_NOT_SUCCESSFUL);
	lf_crime_system_commit(self, session, LF_CRIME_PICKPOCKETING, TRUE);
	return TRUE;
}

void
lf_crime_system_person_attacked(
	LfCrimeSystem *self,
	LfSession     *session,
	LfNpc         *npc,
	gboolean       killed
){
	LfCrime crime;

	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));
	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(LF_IS_NPC(npc));

	if (killed && lf_npc_get_kind(npc) != LF_NPC_KIND_GUARD) {
		crime = LF_CRIME_MURDER;
		/* WeaponManager: a townsperson killed counts 5 to the Brotherhood */
		tally_crime_guild(session, FALSE, 5);
	} else {
		crime = LF_CRIME_ASSAULT;
	}
	lf_crime_system_commit(self, session, crime, TRUE);
}

gboolean
lf_crime_system_attempt_theft(
	LfCrimeSystem *self,
	LfSession     *session,
	gint           quality,
	gint           weight_and_count
){
	LfEntity *player;
	LfRandom *random;
	gint chance;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	lf_crime_system_attach(self, session);
	player = session_player(session);
	random = lf_session_get_random(session);
	if (player == NULL || random == NULL)
		return FALSE;
	tally(session, LF_SKILL_PICKPOCKET);
	chance = lf_crime_shoplifting_chance(lf_entity_get_skill(player, LF_SKILL_PICKPOCKET), quality,
	                                     weight_and_count);
	if (!lf_random_success_roll(random, chance))
		return FALSE;
	post(session, "You have been seen stealing!");
	lf_crime_system_commit(self, session, LF_CRIME_THEFT, TRUE);
	return TRUE;
}

/* --- hook handlers --- */

/*
 * guard_fatal_hit:
 * EnemyAttack.ApplyDamageToPlayer after a refused surrender: a guard's
 * hit the player would not survive is SurrenderToCityGuards(false);
 * when the guards take the player the hit leaves 1 health and the
 * arrest follows on the next update (not inside the hit).  TRUE when
 * the event was the player's.
 */
static gboolean
guard_fatal_hit(
	LfCrimeSystem *self,
	LfHookEvent   *event
){
	LfEntityManager *entities;
	LfEntity *attacker;
	LfEntity *player;
	GObject *subject;
	gint64 amount;

	player = session_player(self->session);
	subject = lf_hook_event_get_subject(event);
	if (player == NULL || subject != G_OBJECT(player))
		return FALSE;
	amount = lf_hook_event_get_int(event, "amount", 0);
	if (!self->surrender_asked || self->crime == LF_CRIME_NONE || self->arrested ||
	    self->arrest_pending || amount < (gint64)lf_entity_get_health(player))
		return TRUE;
	entities = lf_session_get_entities(self->session);
	attacker = entities != NULL
	           ? lf_entity_manager_find(entities,
	                                    (guint64)lf_hook_event_get_int(event, "attacker-load-id", -1))
	           : NULL;
	if (attacker == NULL || lf_entity_get_team(attacker) != LF_MOBILE_TEAM_CITY_WATCH)
		return TRUE;
	if (!forced_surrender(self, self->session))
		return TRUE;
	lf_hook_event_set_int(event, "amount", MAX(lf_entity_get_health(player) - 1, 0));
	self->arrest_pending = TRUE;
	g_debug("crime: the guards take the beaten player");
	return TRUE;
}

/* HandleAttackFromSource for guards: the player hurting the city watch */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCrimeSystem *self;
	GObject *subject;

	self = LF_CRIME_SYSTEM(user_data);
	if (self->session == NULL)
		return FALSE;
	if (guard_fatal_hit(self, event))
		return FALSE;
	if (lf_hook_event_get_int(event, "attacker-load-id", 0) != (gint64)LF_ENTITY_PLAYER_LOAD_ID ||
	    lf_hook_event_get_int(event, "amount", 0) <= 0)
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENTITY(subject) ||
	    lf_entity_get_team(LF_ENTITY(subject)) != LF_MOBILE_TEAM_CITY_WATCH)
		return FALSE;
	/* the worse crime is already pursued: nothing new to say */
	if (self->crime != LF_CRIME_NONE && !self->arrested &&
	    lf_crime_get_reputation_loss(self->crime) >= lf_crime_get_reputation_loss(LF_CRIME_ASSAULT))
		return FALSE;
	lf_crime_system_commit(self, self->session, LF_CRIME_ASSAULT, TRUE);
	return FALSE;
}

/* killing a guard is murder */
static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCrimeSystem *self;
	GObject *subject;

	self = LF_CRIME_SYSTEM(user_data);
	if (self->session == NULL)
		return FALSE;
	if (lf_hook_event_get_int(event, "killer-load-id", 0) != (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENTITY(subject) ||
	    lf_entity_get_team(LF_ENTITY(subject)) != LF_MOBILE_TEAM_CITY_WATCH)
		return FALSE;
	lf_crime_system_commit(self, self->session, LF_CRIME_MURDER, TRUE);
	return FALSE;
}

/* the quality of the building the player is in (10 when unknown) */
static gint
interior_quality(
	LfSession *session,
	gint      *out_key
){
	LfBuildingDirectory *buildings;
	const LfBuildingInfo *info;
	LfWorld *world;
	LfBuildingKey key;
	gint packed;

	*out_key = -1;
	world = lf_session_get_world(session);
	if (world == NULL || !lf_world_get_interior(world, &key, NULL))
		return 10;
	packed = lf_building_directory_make_key(key.block_x, key.block_y, key.record);
	*out_key = packed;
	buildings = lf_session_get_buildings(session);
	info = buildings != NULL ? lf_building_directory_lookup(buildings, packed) : NULL;
	return info != NULL && info->quality > 0 ? info->quality : 10;
}

/*
 * on_item_picked_up:
 * Private property: an item taken from the furniture of a house the
 * player does not own is AttemptPrivatePropertyTheft (rolled per item).
 * Shelves of a closed shop are taken without a roll, as Daggerfall
 * Unity (DFU only counts it for the Thieves Guild); a trade window's
 * steal calls lf_crime_system_attempt_theft() itself.
 */
static gboolean
on_item_picked_up(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCrimeSystem *self;
	LfLootSystem *loot;
	LfContainer *container;
	LfEconomy *economy;
	GObject *subject;
	gint quality;
	gint key;
	gint weight;
	gint region;

	self = LF_CRIME_SYSTEM(user_data);
	if (self->session == NULL)
		return FALSE;
	loot = lf_session_get_loot(self->session);
	container = loot != NULL ? lf_loot_system_find(loot,
		(guint64)lf_hook_event_get_int(event, "container-load-id", 0)) : NULL;
	if (container == NULL || lf_container_get_kind(container) != LF_CONTAINER_KIND_HOUSE_CONTAINER)
		return FALSE;

	/* the player's own house */
	economy = lf_session_get_economy(self->session);
	region = lf_crime_get_player_region(self->session);
	if (economy != NULL && region >= 0 &&
	    lf_bank_owns_house(lf_economy_get_bank(economy), region))
		return FALSE;
	/* M13 (U13.5): the player's own property, and its chests */
	if (lf_estate_get_for_session(self->session) != NULL &&
	    lf_estate_player_may_use(lf_estate_get_for_session(self->session),
	                             lf_economy_current_building_key(self->session)))
		return FALSE;

	quality = interior_quality(self->session, &key);
	subject = lf_hook_event_get_subject(event);
	weight = subject != NULL && LF_IS_ITEM(subject) ? (gint)lf_item_get_weight(LF_ITEM(subject)) : 0;
	lf_crime_system_attempt_theft(self, self->session, quality, weight + 1);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* towns and regions                                                   */
/* ------------------------------------------------------------------ */

gboolean
lf_crime_is_player_in_town(
	LfSession *session,
	gboolean   in_location_rect,
	gboolean   outside
){
	LfEncounterContext context;
	LfWorld *world;
	LfLocation *location;
	LfSpace space;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	world = lf_session_get_world(session);
	if (world == NULL)
		return FALSE;
	space = lf_world_get_space(world);
	if (space == LF_SPACE_NONE || space == LF_SPACE_DUNGEON)
		return FALSE;
	location = lf_world_get_location(world);
	if (location == NULL)
		return FALSE;
	switch (lf_location_get_summary(location)->location_type) {
	case LF_LOCATION_TYPE_TOWN_CITY:
	case LF_LOCATION_TYPE_TOWN_HAMLET:
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
	case LF_LOCATION_TYPE_HOME_FARMS:
	case LF_LOCATION_TYPE_HOME_WEALTHY:
	case LF_LOCATION_TYPE_TAVERN:
	case LF_LOCATION_TYPE_RELIGION_TEMPLE:
		break;
	default:
		return FALSE;
	}
	if (outside && space != LF_SPACE_EXTERIOR)
		return FALSE;
	if (in_location_rect && space == LF_SPACE_EXTERIOR) {
		if (!lf_encounters_get_context(session, &context) || !context.in_location_rect)
			return FALSE;
	}
	return TRUE;
}

gint
lf_crime_get_player_region(LfSession *session)
{
	LfWorld *world;
	LfLocation *location;
	LfMapsFile *maps;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_SESSION(session), -1);

	world = lf_session_get_world(session);
	if (world == NULL)
		return -1;
	location = lf_world_get_location(world);
	if (location != NULL)
		return (gint)lf_location_get_region_index(location);
	maps = lf_world_get_maps(world);
	if (maps == NULL || !lf_world_get_map_pixel(world, &map_x, &map_y))
		return -1;
	return lf_maps_file_get_region_for_map_pixel(maps, map_x, map_y);
}

/* ------------------------------------------------------------------ */
/* private: doors, rest, court                                         */
/* ------------------------------------------------------------------ */

void
lf_crime_weak_ref_free(gpointer data)
{
	GWeakRef *ref;

	ref = (GWeakRef *)data;
	g_weak_ref_clear(ref);
	g_free(ref);
}

LfCrimeSystem *
lf_crime_system_find_for_world(LfWorld *world)
{
	GWeakRef *ref;
	GObject *object;

	if (world == NULL)
		return NULL;
	ref = (GWeakRef *)g_object_get_data(G_OBJECT(world), WORLD_DATA_KEY);
	if (ref == NULL)
		return NULL;
	object = (GObject *)g_weak_ref_get(ref);
	if (object == NULL)
		return NULL;
	/* the session owns the crime system: a borrowed pointer stays valid */
	g_object_unref(object);
	return LF_CRIME_SYSTEM(object);
}

LfSession *
lf_crime_system_peek_session(LfCrimeSystem *self)
{
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), NULL);

	return self->session;
}

gint
lf_crime_system_get_half_lost(LfCrimeSystem *self)
{
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), 0);

	return self->half_lost;
}

void
lf_crime_system_finish_sentence(
	LfCrimeSystem *self,
	LfSession     *session
){
	g_autoptr(GPtrArray) guards = NULL;
	LfEntityManager *entities;
	LfEntity *entity;
	guint count;
	guint i;

	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));

	clear_pursuit(self);
	self->half_lost = 0;
	if (session == NULL)
		return;
	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return;
	/* collect first: removing changes the indices */
	guards = g_ptr_array_new_with_free_func(g_object_unref);
	count = lf_entity_manager_get_count(entities);
	for (i = 0; i < count; i++) {
		entity = lf_entity_manager_get_entity(entities, i);
		if (entity != NULL && lf_entity_get_team(entity) == LF_MOBILE_TEAM_CITY_WATCH)
			g_ptr_array_add(guards, g_object_ref(entity));
	}
	for (i = 0; i < guards->len; i++)
		lf_entity_manager_remove(entities, LF_ENTITY(g_ptr_array_index(guards, i)));
}

/* M13 (U13.8): the law's private needs (lf-crime-private.h) */

void
lf_crime_system_charge(
	LfCrimeSystem *self,
	LfSession     *session,
	LfCrime        crime,
	gint           region
){
	LfWorld *world;
	gint map_x;
	gint map_y;

	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));

	if (crime == LF_CRIME_NONE || lf_enum_to_nick(LF_TYPE_CRIME, (gint)crime) == NULL)
		return;
	clear_pursuit(self);
	self->crime = crime;
	self->region = valid_region(region);
	if (session == NULL)
		return;
	lf_crime_system_attach(self, session);
	world = lf_session_get_world(session);
	if (world != NULL && lf_world_get_map_pixel(world, &map_x, &map_y)) {
		self->pursuit_x = map_x;
		self->pursuit_y = map_y;
		self->has_pursuit_pixel = TRUE;
	}
	self->pursuit_in_town = lf_crime_is_player_in_town(session, TRUE, FALSE);
}

gboolean
lf_crime_system_seen_by_person(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	return seen_by_person(session, -1);
}

LfEntity *
lf_crime_system_guard_within(
	LfSession *session,
	gfloat     reach
){
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return guard_within(session, reach);
}

/* the key of a building's failed lock picks */
static gchar *
lockpick_key(
	gint map_id,
	gint key
){
	return g_strdup_printf("%d:%d", map_id, key);
}

/* a shop whose night door is a stealth roll when the thief rules are on */
static gboolean
building_is_shop(gint building_type)
{
	switch (building_type) {
	case LF_BUILDING_TYPE_ALCHEMIST:
	case LF_BUILDING_TYPE_ARMORER:
	case LF_BUILDING_TYPE_BOOKSELLER:
	case LF_BUILDING_TYPE_CLOTHING_STORE:
	case LF_BUILDING_TYPE_FURNITURE_STORE:
	case LF_BUILDING_TYPE_GEM_STORE:
	case LF_BUILDING_TYPE_GENERAL_STORE:
	case LF_BUILDING_TYPE_PAWN_SHOP:
	case LF_BUILDING_TYPE_WEAPON_SMITH:
		return TRUE;
	default:
		return FALSE;
	}
}

/* the lock's description (LookAtInteriorLock: the interior formula) */
static void
describe_lock(
	LfSession *session,
	gint       lock_value
){
	LfCrimeSkillContext ctx;
	LfEntity *player;
	gint chance;

	player = session_player(session);
	if (player == NULL)
		return;
	lf_thief_gear_fill_context(session, player, &ctx);
	chance = lf_crime_interior_lockpick_resolved(lf_entity_get_level(player), lock_value,
	                                             lf_entity_get_skill(player, LF_SKILL_LOCKPICKING),
	                                             &ctx);
	post(session, lf_crime_lock_description(lf_crime_lock_tier(chance, lock_value)));
}

LfCrimeDoorVerdict
lf_crime_building_door(
	LfCrimeSystem       *self,
	LfActivationMode     mode,
	const LfBuildingKey *key,
	gint                 building_type,
	gchar              **out_name
){
	g_autofree gchar *pick_key = NULL;
	LfBuildingDirectory *buildings;
	const LfBuildingInfo *info;
	LfSession *session;
	LfWorldTime *clock;
	LfEntity *player;
	LfRandom *random;
	LfCrimeSkillContext ctx;
	gpointer stored;
	gint packed;
	gint lock_value;
	gint skill;
	gint chance;
	gint map_id;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), LF_CRIME_DOOR_ENTER);
	g_return_val_if_fail(key != NULL && out_name != NULL, LF_CRIME_DOOR_ENTER);

	*out_name = NULL;
	session = self->session;
	if (session == NULL) {
		*out_name = g_strdup("");
		return LF_CRIME_DOOR_ENTER;
	}

	/* --- the building: its name, discovered by the click --- */
	packed = lf_building_directory_make_key(key->block_x, key->block_y, key->record);
	buildings = lf_session_get_buildings(session);
	info = buildings != NULL ? lf_building_directory_lookup(buildings, packed) : NULL;
	*out_name = g_strdup(info != NULL && info->name != NULL ? info->name : "");
	if (buildings != NULL)
		lf_building_directory_mark_discovered(buildings, packed);

	/* --- the lock --- */
	clock = lf_session_get_world_time(session);
	if (buildings == NULL || clock == NULL ||
	    !lf_building_directory_is_door_locked(buildings, self->hooks, packed, clock)) {
		self->broken_in = FALSE;
		return LF_CRIME_DOOR_ENTER;
	}
	lock_value = lf_crime_building_lock_value(info != NULL ? info->quality : 10);
	if (mode != LF_ACTIVATION_MODE_STEAL) {
		post(session, TEXT_LOCKED_BUILDING);
		describe_lock(session, lock_value);
		return LF_CRIME_DOOR_LOCKED;
	}

	/* --- picking it: one try per Lockpicking level --- */
	player = session_player(session);
	random = lf_session_get_random(session);
	if (player == NULL || random == NULL)
		return LF_CRIME_DOOR_LOCKED;
	skill = lf_entity_get_skill(player, LF_SKILL_LOCKPICKING);
	map_id = location_map_id(session);
	pick_key = lockpick_key(map_id, packed);
	if (g_hash_table_lookup_extended(self->lockpicks, pick_key, NULL, &stored) &&
	    skill <= GPOINTER_TO_INT(stored)) {
		describe_lock(session, lock_value);
		return LF_CRIME_DOOR_LOCKED;
	}
	tally(session, LF_SKILL_LOCKPICKING);
	lf_thief_gear_fill_context(session, player, &ctx);
	/* a locked shop at night uses the stealth chance as this percent */
	if (ctx.on && lf_world_time_is_night(clock) && building_is_shop(building_type))
		chance = lf_crime_stealth_resolved(lf_crime_night_shop_distance(),
		                                   lf_entity_get_skill(player, LF_SKILL_STEALTH), &ctx);
	else
		chance = lf_crime_exterior_lockpick_resolved(lock_value, skill, &ctx);
	if (chance > lf_random_dice100(random)) {
		post(session, TEXT_PICK_SUCCESS);
		tally_crime_guild(session, TRUE, 1);
		self->broken_in = TRUE;
		self->broken_key = packed;
		self->broken_map_id = map_id;
		self->trespass_reported = FALSE;
		if (seen_by_person(session, -1))
			lf_crime_system_commit(self, session, LF_CRIME_BREAKING_AND_ENTERING, TRUE);
		return LF_CRIME_DOOR_ENTER;
	}
	post(session, TEXT_PICK_FAILURE);
	g_hash_table_replace(self->lockpicks, g_steal_pointer(&pick_key), GINT_TO_POINTER(skill));
	if (seen_by_person(session, -1))
		lf_crime_system_commit(self, session, LF_CRIME_ATTEMPTED_BREAKING_AND_ENTERING, TRUE);
	return LF_CRIME_DOOR_LOCKED;
}

gboolean
lf_crime_pick_action_door(
	LfCrimeSystem  *self,
	LfActionSystem *actions,
	LfSceneObject  *door
){
	g_autofree gchar *door_key = NULL;
	g_autofree gchar *space_key = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;
	LfEntity *player;
	LfRandom *random;
	LfCrimeSkillContext ctx;
	LfWorld *world;
	gpointer stored;
	gint lock_value;
	gint skill;
	gint chance;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);

	session = self->session;
	player = session_player(session);
	random = session != NULL ? lf_session_get_random(session) : NULL;
	if (player == NULL || random == NULL)
		return FALSE;
	world = lf_session_get_world(session);
	skill = lf_entity_get_skill(player, LF_SKILL_LOCKPICKING);
	space_key = world != NULL ? lf_world_get_space_key(world) : NULL;
	door_key = g_strdup_printf("%s:%" G_GUINT64_FORMAT, space_key != NULL ? space_key : "",
	                           (guint64)lf_scene_object_get_load_id(door));
	if (g_hash_table_lookup_extended(self->door_failures, door_key, NULL, &stored) &&
	    skill == GPOINTER_TO_INT(stored))
		return FALSE;

	lock_value = lf_action_system_get_door_lock(actions, door);
	if (lock_value >= LF_ACTION_DOOR_MAGIC_LOCK) {
		post(session, TEXT_PICK_FAILURE);
		return FALSE;
	}
	tally(session, LF_SKILL_LOCKPICKING);
	lf_thief_gear_fill_context(session, player, &ctx);
	chance = lf_crime_interior_lockpick_resolved(lf_entity_get_level(player), lock_value, skill, &ctx);
	if (!lf_random_success_roll(random, chance)) {
		post(session, TEXT_PICK_FAILURE);
		g_hash_table_replace(self->door_failures, g_steal_pointer(&door_key), GINT_TO_POINTER(skill));
		return FALSE;
	}
	post(session, TEXT_PICK_SUCCESS);
	lf_action_system_set_door_lock(actions, door, 0);
	if (!lf_action_system_toggle_door(actions, door, &error)) {
		g_debug("crime: the picked door does not open: %s", error != NULL ? error->message : "?");
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_crime_system_check_rest(
	LfCrimeSystem  *self,
	LfSession      *session,
	LfRestMode      mode,
	GError        **error
){
	gboolean warning;
	guint64 seconds;
	guint64 hour;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), TRUE);
	g_return_val_if_fail(LF_IS_SESSION(session), TRUE);

	if (mode == LF_REST_MODE_LOITER)
		return TRUE;
	if (!lf_crime_is_player_in_town(session, TRUE, TRUE))
		return TRUE;
	lf_crime_system_attach(self, session);

	warning = TRUE;
	g_object_get(self->config, "ui-illegal-rest-warning", &warning, NULL);
	hour = current_seconds(session, &seconds) ? seconds / SECONDS_PER_HOUR : 0;
	if (warning && !(self->rest_warned && self->rest_warned_hour == hour)) {
		/* the warning; a second try within the hour is the "yes" */
		self->rest_warned = TRUE;
		self->rest_warned_hour = hour;
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: %s", TEXT_REST_WARNING);
		return FALSE;
	}
	self->rest_warned = FALSE;
	lf_crime_system_commit(self, session, LF_CRIME_VAGRANCY, TRUE);
	if (warning)
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: %s", TEXT_REST_ILLEGAL);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* reset and saves                                                     */
/* ------------------------------------------------------------------ */

void
lf_crime_system_reset(LfCrimeSystem *self)
{
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));

	clear_pursuit(self);
	memset(self->legal, 0, sizeof(self->legal));
	memset(self->banished, 0, sizeof(self->banished));
	self->half_lost = 0;
	g_hash_table_remove_all(self->lockpicks);
	g_hash_table_remove_all(self->door_failures);
	g_hash_table_remove_all(self->pickpocketed);
	self->have_minute = FALSE;
	self->broken_in = FALSE;
	self->broken_key = -1;
	self->broken_map_id = -1;
	self->trespass_reported = FALSE;
	self->rest_warned = FALSE;
}

GVariant *
lf_crime_system_save_state(LfCrimeSystem *self)
{
	GVariantBuilder builder;
	GVariantBuilder legal;
	GVariantBuilder banished;
	GVariantBuilder picks;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gint i;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), NULL);

	g_variant_builder_init(&legal, G_VARIANT_TYPE("ai"));
	g_variant_builder_init(&banished, G_VARIANT_TYPE("ai"));
	for (i = 0; i < LF_REGION_COUNT; i++) {
		g_variant_builder_add(&legal, "i", self->legal[i]);
		if (self->banished[i])
			g_variant_builder_add(&banished, "i", i);
	}
	g_variant_builder_init(&picks, G_VARIANT_TYPE("a(iii)"));
	g_hash_table_iter_init(&iter, self->lockpicks);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		gint map_id;
		gint building;

		if (sscanf((const gchar *)key, "%d:%d", &map_id, &building) == 2)
			g_variant_builder_add(&picks, "(iii)", map_id, building, GPOINTER_TO_INT(value));
	}

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_CRIME_SYSTEM_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "crime", g_variant_new_int32((gint32)self->crime));
	g_variant_builder_add(&builder, "{sv}", "legal", g_variant_builder_end(&legal));
	g_variant_builder_add(&builder, "{sv}", "banished", g_variant_builder_end(&banished));
	g_variant_builder_add(&builder, "{sv}", "region", g_variant_new_int32(self->region));
	if (self->has_pursuit_pixel)
		g_variant_builder_add(&builder, "{sv}", "pursuit",
		                      g_variant_new("(ii)", self->pursuit_x, self->pursuit_y));
	g_variant_builder_add(&builder, "{sv}", "in-town", g_variant_new_boolean(self->pursuit_in_town));
	g_variant_builder_add(&builder, "{sv}", "loss", g_variant_new_int32(self->loss_applied));
	g_variant_builder_add(&builder, "{sv}", "arrested", g_variant_new_boolean(self->arrested));
	g_variant_builder_add(&builder, "{sv}", "surrender-asked",
	                      g_variant_new_boolean(self->surrender_asked));
	g_variant_builder_add(&builder, "{sv}", "lockpicks", g_variant_builder_end(&picks));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* a vardict entry of @type, or NULL */
static GVariant *
lookup_typed(
	GVariant           *state,
	const gchar        *key,
	const GVariantType *type
){
	return g_variant_lookup_value(state, key, type);
}

/*
 * lf_crime_system_restore_state:
 * Everything is validated before anything is applied; a broken state
 * resets the law.
 */
gboolean
lf_crime_system_restore_state(
	LfCrimeSystem  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) version = NULL;
	g_autoptr(GVariant) crime = NULL;
	g_autoptr(GVariant) legal = NULL;
	g_autoptr(GVariant) banished = NULL;
	g_autoptr(GVariant) region = NULL;
	g_autoptr(GVariant) pursuit = NULL;
	g_autoptr(GVariant) in_town = NULL;
	g_autoptr(GVariant) loss = NULL;
	g_autoptr(GVariant) arrested = NULL;
	g_autoptr(GVariant) asked = NULL;
	g_autoptr(GVariant) picks = NULL;
	GVariantIter iter;
	const gchar *problem;
	gint32 value;
	gint32 map_id;
	gint32 building;
	gint32 skill;
	gsize i;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	problem = NULL;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		problem = "state is not a{sv}";
		goto fail;
	}
	version = lookup_typed(state, "version", G_VARIANT_TYPE_UINT32);
	if (version == NULL || g_variant_get_uint32(version) != LF_CRIME_SYSTEM_STATE_VERSION) {
		problem = "unknown or missing version";
		goto fail;
	}

	/* --- validate --- */
	crime = lookup_typed(state, "crime", G_VARIANT_TYPE_INT32);
	legal = lookup_typed(state, "legal", G_VARIANT_TYPE("ai"));
	banished = lookup_typed(state, "banished", G_VARIANT_TYPE("ai"));
	region = lookup_typed(state, "region", G_VARIANT_TYPE_INT32);
	pursuit = lookup_typed(state, "pursuit", G_VARIANT_TYPE("(ii)"));
	in_town = lookup_typed(state, "in-town", G_VARIANT_TYPE_BOOLEAN);
	loss = lookup_typed(state, "loss", G_VARIANT_TYPE_INT32);
	arrested = lookup_typed(state, "arrested", G_VARIANT_TYPE_BOOLEAN);
	asked = lookup_typed(state, "surrender-asked", G_VARIANT_TYPE_BOOLEAN);
	picks = lookup_typed(state, "lockpicks", G_VARIANT_TYPE("a(iii)"));
	if (crime == NULL || legal == NULL || banished == NULL) {
		problem = "\"crime\", \"legal\" or \"banished\" is missing or of the wrong type";
		goto fail;
	}
	value = g_variant_get_int32(crime);
	if (lf_enum_to_nick(LF_TYPE_CRIME, value) == NULL) {
		problem = "unknown crime";
		goto fail;
	}
	if (g_variant_n_children(legal) != LF_REGION_COUNT) {
		problem = "\"legal\" does not have one value per region";
		goto fail;
	}
	for (i = 0; i < g_variant_n_children(banished); i++) {
		gint32 index;

		g_variant_get_child(banished, i, "i", &index);
		if (valid_region(index) < 0) {
			problem = "a banishment names no region";
			goto fail;
		}
	}

	/* --- apply --- */
	lf_crime_system_reset(self);
	self->crime = (LfCrime)value;
	for (i = 0; i < LF_REGION_COUNT; i++) {
		gint32 rep;

		g_variant_get_child(legal, i, "i", &rep);
		self->legal[i] = CLAMP(rep, LF_REPUTATION_MIN, LF_REPUTATION_MAX);
	}
	for (i = 0; i < g_variant_n_children(banished); i++) {
		gint32 index;

		g_variant_get_child(banished, i, "i", &index);
		self->banished[index] = TRUE;
	}
	self->region = region != NULL ? valid_region(g_variant_get_int32(region)) : -1;
	if (pursuit != NULL) {
		g_variant_get(pursuit, "(ii)", &self->pursuit_x, &self->pursuit_y);
		self->has_pursuit_pixel = TRUE;
	}
	self->pursuit_in_town = in_town != NULL && g_variant_get_boolean(in_town);
	self->loss_applied = loss != NULL ? MAX(g_variant_get_int32(loss), 0) : 0;
	self->arrested = arrested != NULL && g_variant_get_boolean(arrested) && self->crime != LF_CRIME_NONE;
	if (self->arrested)
		self->half_lost = lf_crime_get_reputation_loss(self->crime) / 2;
	/* optional (older saves): the prompt was not shown */
	self->surrender_asked = asked != NULL && g_variant_get_boolean(asked);
	if (self->crime == LF_CRIME_NONE)
		clear_pursuit(self);
	if (picks != NULL) {
		g_variant_iter_init(&iter, picks);
		while (g_variant_iter_next(&iter, "(iii)", &map_id, &building, &skill))
			g_hash_table_replace(self->lockpicks, lockpick_key(map_id, building),
			                     GINT_TO_POINTER(skill));
	}
	return TRUE;

fail:
	lf_crime_system_reset(self);
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "crime: %s", problem);
	return FALSE;
}
