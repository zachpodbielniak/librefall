/*
 * lf-autoplay.c - the game plays itself: built-in and scripted behaviours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  One behaviour runs at a time.  A built-in behaviour
 * thinks twice a game second on %LF_HOOK_PRE_UPDATE (before the agent
 * walks) and hands the agent one goal at a time: fight the foes near,
 * loot the bodies, rest when hurt and safe, wander, follow a leader,
 * walk a quest's waypoint, go to town and sell.  The agent's "play
 * itself" is held with the owner "autoplay", so a key the player presses
 * in a window gives the game back.  A script behaviour is a file loaded
 * through the mod host that calls lf.player.play_itself(); autoplay
 * watches the agent to know when it ends.
 */

#include "librefall.h"
#include "control/lf-control-private.h"
#include "scripting/lf-script-api-private.h"
#include "economy/lf-economy-private.h"

#include <math.h>
#include <string.h>

#define SESSION_KEY "lf-autoplay"

/* how often a behaviour thinks, game seconds */
#define THINK_SECONDS (0.5)

/* metres within which foes keep the player from resting */
#define SAFE_RADIUS (20.0f)

/* how long a dead player lies before autoplay brings it back */
#define DEATH_WAIT_SECONDS (3.0)

/* metres the follower keeps from its leader */
#define FOLLOW_DISTANCE (4.0f)

/* metres around the leader whose foes the follower fights */
#define FOLLOW_FIGHT_RADIUS (12.0f)

/* a worn piece below this share of its condition goes for repair */
#define REPAIR_BELOW (0.75)

typedef enum {
	BEHAVIOUR_NONE,
	BEHAVIOUR_GRIND,
	BEHAVIOUR_HUNT,
	BEHAVIOUR_FOLLOW,
	BEHAVIOUR_TOWN,
	BEHAVIOUR_QUEST,
	BEHAVIOUR_REST,
	BEHAVIOUR_SCRIPT
} Behaviour;

static const struct {
	Behaviour    kind;
	const gchar *name;
	const gchar *summary;
} builtin[] = {
	{ BEHAVIOUR_GRIND, "grind", "hunt the foes around, loot them, rest when hurt, wander on and repeat" },
	{ BEHAVIOUR_HUNT, "hunt", "fight and loot what is near, rest when hurt, then stop" },
	{ BEHAVIOUR_FOLLOW, "follow", "stay by a leader (leader=NAME, 'party1', 'target') and fight its foes" },
	{ BEHAVIOUR_TOWN, "town", "go to town, sell the unworn weapons and armour, leave worn pieces for repair" },
	{ BEHAVIOUR_QUEST, "quest", "follow the focused quest's waypoint, fast travelling where it says, "
	                            "fighting what attacks" },
	{ BEHAVIOUR_REST, "rest", "rest until healed whenever hurt and no foe is near" }
};

static const gchar *builtin_names[] = { "grind", "hunt", "follow", "town", "quest", "rest", NULL };

/* the town behaviour's steps */
typedef enum {
	TOWN_START,
	TOWN_LEAVING,
	TOWN_TO_SHOP,
	TOWN_ENTERING,
	TOWN_TRADING,
	TOWN_WAITING,
	TOWN_DONE
} TownStep;

/* quests the quest behaviour takes from questors in one run */
#define QUEST_MAX_TAKEN (3)

/* shops the town behaviour tries for a smith in one visit */
#define TOWN_MAX_SHOPS (4)

struct _LfAutoplay {
	GObject          parent_instance;

	LfSession       *session;         /* weak */
	LfHookBus       *hooks;           /* owned */
	LfModHost       *mods;            /* owned, nullable */
	guint            tick_handler;
	guint            died_handler;
	gulong           agent_handler;
	LfAgent         *agent;           /* weak while connected */

	LfAutoplayState  state;
	Behaviour        kind;
	gchar           *behaviour;
	gchar           *script_owner;    /* the loaded script behaviour */
	const gchar     *activity;        /* static strings */
	gchar           *reason;

	/* options */
	gchar           *leader;
	gfloat           radius;
	gint             rest_below;
	gint             max_minutes;
	gint             max_deaths;

	/* the run */
	gdouble          started;
	gdouble          next_think;
	gdouble          dead_since;
	gboolean         was_dead;
	gfloat           home[3];
	guint            kills;
	guint            looted;
	guint            sold;
	guint            deaths;
	guint            agent_kills;     /* the agent's counters at the goal's start */
	guint            agent_looted;
	LfAgentGoal      goal;            /* the agent goal autoplay gave */
	gboolean         resting;
	GRand           *rand;
	TownStep         town;
	guint64          shop_door;
	GHashTable      *visited;         /* door load ids of shops entered this run */
	GPtrArray       *repairing;       /* LfItem left for repair (owned refs) */
	LfShop          *repair_shop;     /* borrowed: the economy's */
	guint            repaired;
	guint64          talked_to;       /* the last quest person clicked */
	gdouble          talked_at;
	guint            quests_taken;
	/* online: a realm foe (a puppet the agent does not fight) engaged by
	 * the player actor; its body is the realm's, looted with /loot, /take */
	LfPlayerActor   *actor;
	guint64          engaged;
	gdouble          engaged_until;
	gboolean         realm_loot_due;
	gdouble          realm_loot_sent;
	guint64          realm_looted;
	gboolean         stopping;
};

G_DEFINE_FINAL_TYPE(LfAutoplay, lf_autoplay, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfAutoplayState, lf_autoplay_state,
	G_DEFINE_ENUM_VALUE(LF_AUTOPLAY_STATE_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_AUTOPLAY_STATE_RUNNING, "running"),
	G_DEFINE_ENUM_VALUE(LF_AUTOPLAY_STATE_STOPPED, "stopped"))

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ------------------------------------------------------------------ */
/* reporting                                                             */

static void
publish(LfAutoplay *self)
{
	LfControl *control;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(JsonNode) node = NULL;

	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	control = self->session != NULL ? lf_control_get_for_session(self->session) : NULL;
	if (control == NULL)
		return;
	state = lf_autoplay_describe(self);
	node = json_gvariant_serialize(state);
	lf_control_publish(control, "autoplay", node);
}

/* a new activity: published when it changes */
static void
set_activity(
	LfAutoplay  *self,
	const gchar *activity
){
	if (g_strcmp0(self->activity, activity) == 0)
		return;
	self->activity = activity;
	publish(self);
}

/* ------------------------------------------------------------------ */
/* looking around                                                        */

static gfloat
flat_distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* a living hostile foe within @radius of @around (NULL: the player) */
static LfEntity *
hostile_near(
	LfAutoplay   *self,
	const gfloat *around,
	gfloat        radius
){
	LfEntityManager *entities;
	LfEntity *best = NULL;
	gfloat centre[3];
	gfloat best_distance;
	guint i;

	entities = lf_session_get_entities(self->session);
	if (entities == NULL)
		return NULL;
	if (around != NULL)
		memcpy(centre, around, sizeof(centre));
	else
		lf_session_get_player_position(self->session, centre);
	best_distance = radius;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity = lf_entity_manager_get_entity(entities, i);
		gfloat position[3];
		gfloat distance;

		if (entity == NULL || !lf_control_is_foe(self->session, entity))
			continue;
		lf_entity_get_position(entity, position);
		/* not far above or below: a foe on another floor is not here */
		if (fabsf(position[1] - centre[1]) > 4.0f)
			continue;
		distance = flat_distance(position, centre);
		if (distance <= best_distance) {
			best_distance = distance;
			best = entity;
		}
	}
	return best;
}

/* a body or treasure pile with something in it within @radius */
static gboolean
loot_near(
	LfAutoplay *self,
	gfloat      radius
){
	LfLootSystem *loot;
	gfloat feet[3];
	guint i;

	loot = lf_session_get_loot(self->session);
	if (loot == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container = lf_loot_system_get_container(loot, i);
		LfContainerKind kind;
		LfItemCollection *items;
		gfloat position[3];

		if (container == NULL)
			continue;
		kind = lf_container_get_kind(container);
		if (kind != LF_CONTAINER_KIND_CORPSE && kind != LF_CONTAINER_KIND_RANDOM_TREASURE)
			continue;
		items = lf_container_get_items(container);
		if (items == NULL || lf_item_collection_get_count(items) == 0)
			continue;
		lf_container_get_position(container, position);
		if (fabsf(position[1] - feet[1]) > 4.0f)
			continue;
		if (flat_distance(position, feet) <= radius)
			return TRUE;
	}
	return FALSE;
}

static gint
health_percent(LfAutoplay *self)
{
	LfPlayer *player = lf_session_get_player(self->session);
	gint max;

	if (player == NULL)
		return 100;
	max = lf_entity_get_max_health(LF_ENTITY(player));
	return max > 0 ? (lf_entity_get_health(LF_ENTITY(player)) * 100) / max : 100;
}

/* ------------------------------------------------------------------ */
/* the agent                                                             */

static LfAgent *
agent_of(LfAutoplay *self)
{
	return lf_agent_ensure_for_session(self->session);
}

/* whether the goal autoplay gave still runs */
static gboolean
goal_running(LfAutoplay *self)
{
	LfAgent *agent = lf_agent_get_for_session(self->session);

	if (agent == NULL || self->goal == LF_AGENT_GOAL_NONE)
		return FALSE;
	if (lf_agent_get_goal(agent) == self->goal && lf_agent_get_status(agent) == LF_AGENT_STATUS_RUNNING)
		return TRUE;
	/* it ended: count what it did */
	self->looted += lf_agent_get_looted(agent) - MIN(self->agent_looted, lf_agent_get_looted(agent));
	self->goal = LF_AGENT_GOAL_NONE;
	return FALSE;
}

/* remembers the goal just given */
static void
gave_goal(LfAutoplay *self)
{
	LfAgent *agent = agent_of(self);

	self->goal = lf_agent_get_goal(agent);
	self->agent_kills = lf_agent_get_kills(agent);
	self->agent_looted = lf_agent_get_looted(agent);
}

static gboolean
start_fight(
	LfAutoplay *self,
	gfloat      radius
){
	LfEntity *foe = hostile_near(self, NULL, radius);

	/* a realm foe online: the player actor walks up and swings (each blow
	 * goes to the realm, which judges it) */
	if (foe != NULL && !lf_enemy_is_hostile(LF_ENEMY(foe))) {
		if (self->actor == NULL)
			self->actor = lf_player_actor_new(self->session);
		self->engaged = lf_entity_get_load_id(foe);
		self->engaged_until = lf_session_get_time(self->session) + 120.0;
		lf_actor_engage(LF_ACTOR(self->actor), foe, 0.0f);
		set_activity(self, "fighting");
		return TRUE;
	}
	if (!lf_agent_fight(agent_of(self), radius, NULL))
		return FALSE;
	gave_goal(self);
	set_activity(self, "fighting");
	return TRUE;
}

static gboolean
start_loot(
	LfAutoplay *self,
	gfloat      radius
){
	if (!lf_agent_loot(agent_of(self), radius, NULL))
		return FALSE;
	gave_goal(self);
	set_activity(self, "looting");
	return TRUE;
}

static gboolean
start_goto(
	LfAutoplay   *self,
	const gfloat *point,
	gfloat        tolerance,
	const gchar  *activity
){
	if (!lf_agent_goto(agent_of(self), point, tolerance, NULL))
		return FALSE;
	gave_goal(self);
	set_activity(self, activity);
	return TRUE;
}

/* rests until healed when hurt and safe; TRUE while resting */
static gboolean
rest_if_hurt(LfAutoplay *self)
{
	LfRest *rest = lf_session_get_rest(self->session);

	if (rest == NULL)
		return FALSE;
	if (self->resting) {
		if (lf_rest_is_resting(rest))
			return TRUE;
		self->resting = FALSE;
	}
	if (health_percent(self) >= self->rest_below || hostile_near(self, NULL, SAFE_RADIUS) != NULL)
		return FALSE;
	if (!lf_rest_start(rest, self->session, LF_REST_MODE_UNTIL_HEALED, 0, NULL))
		return FALSE;
	self->resting = TRUE;
	set_activity(self, "resting");
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the behaviours                                                        */

/* one tick of a realm foe's fight; TRUE while it goes on */
static gboolean
drive_engaged(
	LfAutoplay *self,
	gdouble     now
){
	LfEntityManager *entities = lf_session_get_entities(self->session);
	LfEntity *foe = entities != NULL ? lf_entity_manager_find(entities, self->engaged) : NULL;
	LfActor *actor = LF_ACTOR(self->actor);

	if (foe == NULL || lf_entity_is_dead(foe) || now >= self->engaged_until) {
		/* the realm's foe left the session: dead (its body is the realm's) */
		if (foe == NULL || lf_entity_is_dead(foe)) {
			self->kills++;
			self->realm_loot_due = TRUE;
		}
		lf_actor_engage(actor, NULL, 0.0f);
		lf_actor_move_to(actor, NULL, 1.0f, FALSE);
		self->engaged = 0;
		return FALSE;
	}
	if (!lf_actor_closes_in(actor)) {
		gfloat position[3];

		lf_entity_get_position(foe, position);
		lf_actor_move_to(actor, position, 1.2f, TRUE);
	}
	lf_actor_tick(actor, lf_session_get_fixed_dt(self->session) > 0.0 ? lf_session_get_fixed_dt(self->session)
	                                                                   : 1.0 / 60.0);
	return TRUE;
}

/* online: after a realm kill, /loot the body and /take what it holds */
static gboolean
realm_loot(LfAutoplay *self)
{
	LfOnlineWorld *world = lf_online_world_get_for_session(self->session);
	LfMacroRunner *runner = lf_macro_runner_attach(self->session);
	g_autoptr(GVariant) contents = NULL;
	gdouble now = lf_session_get_time(self->session);
	guint64 container = 0;

	if (!self->realm_loot_due || world == NULL)
		return FALSE;
	contents = lf_online_world_get_contents(world, &container);
	if (contents != NULL && container != 0 && container != self->realm_looted) {
		g_autoptr(GVariantIter) items = NULL;
		guint64 box;
		guint32 gold;
		guint64 id;
		GVariant *rest;

		g_variant_get(contents, "(tua(tsyuay))", &box, &gold, &items);
		while (g_variant_iter_next(items, "(t@s@y@u@ay)", &id, &rest, NULL, NULL, NULL)) {
			g_autofree gchar *line = g_strdup_printf("/take %" G_GUINT64_FORMAT, id);

			g_variant_unref(rest);
			if (lf_macro_runner_execute(runner, line, NULL))
				self->looted++;
		}
		if (gold > 0)
			lf_macro_runner_execute(runner, "/take gold", NULL);
		self->realm_looted = container;
		self->realm_loot_due = FALSE;
		set_activity(self, "looting");
		return TRUE;
	}
	/* ask once, give it five seconds */
	if (self->realm_loot_sent == 0.0) {
		self->realm_loot_sent = now;
		lf_macro_runner_execute(runner, "/loot", NULL);
		set_activity(self, "looting");
		return TRUE;
	}
	if (now - self->realm_loot_sent < 5.0)
		return TRUE;
	self->realm_loot_sent = 0.0;
	self->realm_loot_due = FALSE;
	return FALSE;
}

static void
think_combat(
	LfAutoplay *self,
	gboolean    wander
){
	gfloat feet[3];
	gfloat point[3];
	gdouble angle;
	gdouble distance;

	if (rest_if_hurt(self))
		return;
	if (hostile_near(self, NULL, self->radius) != NULL && start_fight(self, self->radius))
		return;
	if (realm_loot(self))
		return;
	if (loot_near(self, MIN(self->radius, 30.0f)) && start_loot(self, MIN(self->radius, 30.0f)))
		return;
	if (!wander) {
		lf_autoplay_stop(self, "done");
		return;
	}
	/* on around home: a point within three quarters of the radius */
	lf_session_get_player_position(self->session, feet);
	angle = g_rand_double_range(self->rand, 0.0, 2.0 * G_PI);
	distance = g_rand_double_range(self->rand, 4.0, MAX(5.0, (gdouble)self->radius * 0.75));
	point[0] = self->home[0] + (gfloat)(sin(angle) * distance);
	point[1] = feet[1];
	point[2] = self->home[2] + (gfloat)(cos(angle) * distance);
	if (!start_goto(self, point, 2.0f, "wandering"))
		set_activity(self, "looking for a way");
}

static void
think_follow(LfAutoplay *self)
{
	g_autoptr(LfTargetUnit) leader = NULL;
	LfTargeting *targeting;
	gfloat feet[3];

	gfloat position[3];
	gboolean found = FALSE;

	/* a macro unit ("party1", "target", a player's name) through the
	 * targeting, else an entity of the session by name or id */
	targeting = lf_targeting_attach(self->session);
	leader = lf_targeting_resolve(targeting, self->leader != NULL ? self->leader : "party1");
	if (leader != NULL && !leader->dead) {
		memcpy(position, leader->position, sizeof(position));
		found = TRUE;
	} else if (self->leader != NULL) {
		LfEntity *entity = lf_control_find_entity(self->session, self->leader, FALSE, NULL);

		if (entity != NULL && !lf_entity_is_dead(entity)) {
			lf_entity_get_position(entity, position);
			found = TRUE;
		}
	}
	if (!found) {
		set_activity(self, "waiting for the leader");
		return;
	}
	if (rest_if_hurt(self))
		return;
	/* the leader's foes first */
	if (hostile_near(self, position, FOLLOW_FIGHT_RADIUS) != NULL &&
	    start_fight(self, FOLLOW_FIGHT_RADIUS))
		return;
	lf_session_get_player_position(self->session, feet);
	if (flat_distance(feet, position) > FOLLOW_DISTANCE)
		start_goto(self, position, FOLLOW_DISTANCE - 1.0f, "following");
	else
		set_activity(self, "by the leader");
}

/* the nearest person within @radius of @point (the player's feet for NULL) */
static LfNpc *
person_near(
	LfAutoplay   *self,
	const gfloat *point,
	gfloat        radius
){
	LfNpcManager *npcs = lf_session_get_npcs(self->session);
	LfNpc *best = NULL;
	gfloat centre[3];
	gfloat best_distance = radius;
	guint i;

	if (npcs == NULL)
		return NULL;
	if (point != NULL)
		memcpy(centre, point, sizeof(centre));
	else
		lf_session_get_player_position(self->session, centre);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc = lf_npc_manager_get_npc(npcs, i);
		gfloat position[3];
		gfloat distance;

		if (npc == NULL)
			continue;
		lf_npc_get_position(npc, position);
		distance = flat_distance(position, centre);
		if (distance <= best_distance) {
			best_distance = distance;
			best = npc;
		}
	}
	return best;
}

/* clicks (talks to) the quest's person when the player stands by it */
static gboolean
talk_to_quest_person(
	LfAutoplay      *self,
	LfQuestWaypoint *waypoint
){
	gfloat feet[3];
	gfloat *at = waypoint->has_target ? waypoint->target : waypoint->position;
	gdouble now = lf_session_get_time(self->session);
	LfNpc *npc;

	if (!waypoint->has_target && !waypoint->has_position)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	if (flat_distance(feet, at) > 2.5f)
		return FALSE;
	npc = person_near(self, at, 2.0f);
	if (npc == NULL)
		return FALSE;
	/* once per person every half minute: the quest moves on, or not */
	if (lf_npc_get_load_id(npc) == self->talked_to && now - self->talked_at < 30.0)
		return FALSE;
	self->talked_to = lf_npc_get_load_id(npc);
	self->talked_at = now;
	set_activity(self, "talking");
	lf_npc_manager_click(lf_session_get_npcs(self->session), self->session, npc, LF_ACTIVATION_MODE_TALK, NULL);
	return TRUE;
}

/* walks to the nearest questor with work and takes it; TRUE while doing so */
static gboolean
take_work(LfAutoplay *self)
{
	LfQuestSessionWorld *world = lf_session_get_quest_world(self->session);
	LfNpcManager *npcs = lf_session_get_npcs(self->session);
	LfNpc *best = NULL;
	gchar *best_offer = NULL;
	gfloat feet[3];
	gfloat best_distance = 60.0f;
	guint i;

	if (world == NULL || npcs == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc = lf_npc_manager_get_npc(npcs, i);
		g_autofree gchar *offer = NULL;
		gfloat position[3];
		gfloat distance;

		if (npc == NULL)
			continue;
		lf_npc_get_position(npc, position);
		distance = flat_distance(position, feet);
		if (distance > best_distance)
			continue;
		offer = lf_quest_session_world_get_offer(world, npc, NULL);
		if (offer == NULL)
			continue;
		best_distance = distance;
		best = npc;
		g_free(best_offer);
		best_offer = g_steal_pointer(&offer);
	}
	if (best == NULL)
		return FALSE;
	if (best_distance > 2.0f) {
		gfloat position[3];

		g_free(best_offer);
		lf_npc_get_position(best, position);
		return start_goto(self, position, 1.6f, "walking to a questor");
	}
	if (lf_quest_session_world_accept_offer(world, best_offer, best, NULL) != 0) {
		self->quests_taken++;
		set_activity(self, "taking a quest");
	} else {
		/* refused: do not ask this one again in this run */
		self->quests_taken = QUEST_MAX_TAKEN;
	}
	g_free(best_offer);
	return TRUE;
}

/*
 * outlasting_trip:
 * The focused world quest runs out before a fast trip to its spot ends
 * (built-in ones last 4 to 12 game hours): the trip would cost days and
 * gold and lose the quest.  Only world quests: a classic quest's clock
 * need not end it.  Returns (transfer full) why the trip is not made,
 * NULL to go; a trip that cannot be planned is left to the travel call,
 * which says why.
 */
static gchar *
outlasting_trip(
	LfAutoplay            *self,
	const LfTravelOptions *options
){
	LfQuestGuidance *guidance = lf_quest_guidance_get_for_session(self->session);
	LfWorldQuests *quests = lf_world_quests_get_for_session(self->session);
	LfWorldTime *clock = lf_session_get_world_time(self->session);
	g_autoptr(LfQuestWaypoint) waypoint = NULL;
	LfWorldQuest *quest;
	LfTravelPlan plan;
	guint64 left;
	guint64 trip;

	if (guidance == NULL || quests == NULL || clock == NULL)
		return NULL;
	waypoint = lf_quest_guidance_get_waypoint(guidance, 0);
	if (waypoint == NULL || waypoint->map_x < 0 || waypoint->map_y < 0)
		return NULL;
	quest = lf_world_quests_find(quests, waypoint->uid);
	if (quest == NULL ||
	    !lf_travel_plan(lf_travel_get_for_session(self->session), self->session, waypoint->map_x,
	                    waypoint->map_y, options, &plan, NULL))
		return NULL;
	left = lf_world_quest_get_time_left(quest, lf_world_time_to_seconds(clock));
	trip = lf_travel_get_trip_seconds(self->session, &plan);
	if (trip < left)
		return NULL;
	return g_strdup_printf("failed: travel: %s ends in %.1f hours, the trip takes %.1f",
	                       waypoint->label != NULL ? waypoint->label : "the quest", (gdouble)left / 3600.0,
	                       (gdouble)trip / 3600.0);
}

static void
think_quest(LfAutoplay *self)
{
	LfQuestGuidance *guidance;
	g_autoptr(LfQuestWaypoint) waypoint = NULL;
	LfAgent *agent;
	const gchar *message;

	if (rest_if_hurt(self))
		return;
	if (hostile_near(self, NULL, 10.0f) != NULL && start_fight(self, 10.0f))
		return;

	/* the last waypoint goal asked for fast travel: do it */
	agent = agent_of(self);
	message = lf_agent_get_message(agent);
	if (lf_agent_get_goal(agent) == LF_AGENT_GOAL_WAYPOINT && message != NULL &&
	    g_str_has_prefix(message, "travel: ") && lf_agent_get_status(agent) == LF_AGENT_STATUS_DONE) {
		LfTravelOptions options;
		LfTravelResult result;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *too_long = NULL;

		lf_travel_options_init(&options);
		lf_travel_fill_player_options(lf_travel_get_for_session(self->session), self->session, &options);
		too_long = outlasting_trip(self, &options);
		if (too_long != NULL) {
			lf_autoplay_stop(self, too_long);
			return;
		}
		memset(&result, 0, sizeof(result));
		set_activity(self, "travelling");
		if (!lf_travel_to_place(lf_travel_get_for_session(self->session), self->session, NULL,
		                        message + strlen("travel: "), &options, &result, &error)) {
			g_autofree gchar *why = g_strdup_printf("failed: travel: %s", error->message);

			lf_autoplay_stop(self, why);
			return;
		}
		/* the next goal starts from the new place */
		lf_agent_stop(agent);
	}

	guidance = lf_quest_guidance_get_for_session(self->session);
	waypoint = guidance != NULL ? lf_quest_guidance_get_waypoint(guidance, 0) : NULL;
	if (waypoint == NULL) {
		/* no quest to follow: take work from a questor nearby, once */
		if (self->quests_taken < QUEST_MAX_TAKEN && take_work(self))
			return;
		lf_autoplay_stop(self, "done: no quest waypoint to follow");
		return;
	}
	/* at a person of the quest (a target, or the site's): talk to them,
	 * which is how a quest hears of the player (turn in, the next step) */
	if ((waypoint->step == LF_QUEST_WAYPOINT_STEP_TARGET || waypoint->step == LF_QUEST_WAYPOINT_STEP_HERE) &&
	    talk_to_quest_person(self, waypoint))
		return;
	if (waypoint->step == LF_QUEST_WAYPOINT_STEP_HERE) {
		lf_autoplay_stop(self, "done: at the objective");
		return;
	}
	if (!lf_agent_goto_waypoint(agent, 0, NULL)) {
		lf_autoplay_stop(self, "failed: the waypoint cannot be walked to");
		return;
	}
	gave_goal(self);
	set_activity(self, "following the quest");
}

static void
think_rest(LfAutoplay *self)
{
	if (!rest_if_hurt(self))
		set_activity(self, "watching");
}

/* the junk: unworn weapons and armour that are nothing special */
static gboolean
is_junk(
	LfItem       *item,
	LfEquipTable *equipment
){
	if (equipment != NULL && lf_equip_table_get_slot(equipment, item) != LF_EQUIP_SLOT_NONE)
		return FALSE;
	if (lf_item_get_quest_uid(item) != 0 || lf_item_is_artifact(item) || lf_item_is_enchanted(item))
		return FALSE;
	if (lf_item_get_value(item) <= 0)
		return FALSE;
	return lf_item_is_weapon(item) || lf_item_is_shield(item) || lf_item_get_armor_value(item) > 0;
}

/* the worn pieces below three quarters of their condition */
static GPtrArray *
worn_needing_repair(LfAutoplay *self)
{
	LfPlayer *player = lf_session_get_player(self->session);
	LfItemCollection *items = player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
	LfEquipTable *equipment = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	GPtrArray *worn = g_ptr_array_new();
	guint i;

	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item = lf_item_collection_get_item(items, i);
		gint max = lf_item_get_max_condition(item);

		if (equipment == NULL || lf_equip_table_get_slot(equipment, item) == LF_EQUIP_SLOT_NONE || max <= 0)
			continue;
		if ((gdouble)lf_item_get_condition(item) < (gdouble)max * REPAIR_BELOW)
			g_ptr_array_add(worn, item);
	}
	return worn;
}

/*
 * sells the junk at @shop, then leaves the worn pieces it can afford
 * for repair (taken off first: the shop refuses worn items); returns
 * how many still need a smith (this shop does not repair, or gold ran
 * out)
 */
static guint
trade(
	LfAutoplay *self,
	LfShop     *shop
){
	LfPlayer *player = lf_session_get_player(self->session);
	LfItemCollection *items;
	LfEquipTable *equipment;
	g_autoptr(GPtrArray) junk = NULL;
	g_autoptr(GPtrArray) worn = NULL;
	guint unrepaired = 0;
	guint i;

	if (player == NULL)
		return 0;
	items = lf_entity_get_items(LF_ENTITY(player));
	equipment = lf_entity_get_equipment(LF_ENTITY(player));
	lf_shop_collect_repairs(shop, self->session);
	junk = g_ptr_array_new();
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item = lf_item_collection_get_item(items, i);

		if (is_junk(item, equipment))
			g_ptr_array_add(junk, item);
	}
	/* one at a time: a shop that does not take one still takes the rest */
	for (i = 0; i < junk->len; i++) {
		g_autoptr(GPtrArray) basket = g_ptr_array_new();

		g_ptr_array_add(basket, g_ptr_array_index(junk, i));
		if (lf_shop_sell(shop, self->session, basket, NULL))
			self->sold++;
	}

	/* --- repairs: what the purse allows, the piece taken off first --- */
	worn = worn_needing_repair(self);
	for (i = 0; i < worn->len; i++) {
		LfItem *item = g_ptr_array_index(worn, i);
		gint cost = lf_trade_get_repair_cost(self->session, item, lf_shop_get_quality(shop), 0);

		if (cost <= 0)
			continue;
		if (cost > lf_entity_get_gold(LF_ENTITY(player))) {
			unrepaired++;
			continue;
		}
		lf_equip_table_unequip(equipment, item);
		if (lf_shop_repair(shop, self->session, item, NULL)) {
			g_ptr_array_add(self->repairing, g_object_ref(item));
			self->repaired++;
		} else {
			/* this shop does not repair it: wear it again, find a smith */
			g_autoptr(GPtrArray) off = NULL;

			lf_equip_table_equip(equipment, item, &off);
			unrepaired++;
		}
	}
	if (self->repairing->len > 0)
		self->repair_shop = shop;
	return unrepaired;
}

/* the repairs left at the shop are back: collected and worn again */
static gboolean
collect_repairs(LfAutoplay *self)
{
	LfPlayer *player = lf_session_get_player(self->session);
	LfEquipTable *equipment = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	guint i;

	if (self->repair_shop == NULL || self->repairing->len == 0)
		return TRUE;
	lf_shop_collect_repairs(self->repair_shop, self->session);
	for (i = 0; i < self->repairing->len; i++)
		if (lf_shop_get_repair_due(self->repair_shop, g_ptr_array_index(self->repairing, i)) != 0)
			return FALSE;
	for (i = 0; equipment != NULL && i < self->repairing->len; i++) {
		g_autoptr(GPtrArray) off = NULL;

		lf_equip_table_equip(equipment, g_ptr_array_index(self->repairing, i), &off);
	}
	g_ptr_array_set_size(self->repairing, 0);
	self->repair_shop = NULL;
	return TRUE;
}

/* the game minutes until the last repair is done (0: none waits) */
static guint32
repair_wait_minutes(LfAutoplay *self)
{
	LfWorldTime *clock = lf_session_get_world_time(self->session);
	guint32 now = clock != NULL ? lf_world_time_to_classic(clock) : 0;
	guint32 latest = 0;
	guint i;

	for (i = 0; self->repair_shop != NULL && i < self->repairing->len; i++) {
		guint32 due = lf_shop_get_repair_due(self->repair_shop, g_ptr_array_index(self->repairing, i));

		latest = MAX(latest, due);
	}
	return latest > now ? latest - now : 0;
}

/* the nearest door into a trading building; FALSE when none is loaded */
static gboolean
nearest_shop_door(
	LfAutoplay *self,
	guint64    *out_id,
	gfloat     *out_point
){
	g_autoptr(GArray) refs = NULL;
	LfEconomy *economy;
	gfloat feet[3];
	gfloat best = G_MAXFLOAT;
	gboolean found = FALSE;
	guint i;

	economy = lf_session_get_economy(self->session);
	if (economy == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	refs = lf_script_world_collect_objects(lf_session_get_world(self->session),
	                                       (gint)LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	for (i = 0; i < refs->len; i++) {
		LfScriptObjectRef *ref = &g_array_index(refs, LfScriptObjectRef, i);
		const LfBuildingKey *key = lf_scene_object_get_building(ref->object);
		gfloat position[3];
		gfloat distance;

		if (key == NULL ||
		    lf_economy_get_shop(economy, lf_building_directory_make_key(key->block_x, key->block_y,
		                                                                 key->record)) == NULL)
			continue;
		/* a shop visited this run (for the smith: the next one) */
		{
			guint64 load_id = lf_scene_object_get_load_id(ref->object);

			if (g_hash_table_contains(self->visited, &load_id))
				continue;
		}
		lf_script_object_center(ref, position);
		distance = flat_distance(position, feet);
		if (distance < best) {
			best = distance;
			*out_id = lf_scene_object_get_load_id(ref->object);
			memcpy(out_point, position, sizeof(gfloat) * 3);
			found = TRUE;
		}
	}
	return found;
}

static void
think_town(LfAutoplay *self)
{
	LfWorld *world = lf_session_get_world(self->session);
	LfSpace space = lf_world_get_space(world);
	gint key = lf_economy_current_building_key(self->session);
	LfShop *shop = NULL;

	if (key != LF_BUILDING_KEY_NONE && lf_session_get_economy(self->session) != NULL)
		shop = lf_economy_get_shop(lf_session_get_economy(self->session), key);

	switch (self->town) {
	case TOWN_START:
	case TOWN_ENTERING:
		if (shop != NULL) {
			guint unrepaired;
			guint32 minutes;

			self->town = TOWN_TRADING;
			set_activity(self, "selling");
			unrepaired = trade(self, shop);
			minutes = repair_wait_minutes(self);
			if (self->repairing->len > 0 && minutes > 0) {
				/* the smith needs time: wait for it in the shop (loiter) */
				LfRest *rest = lf_session_get_rest(self->session);

				if (rest != NULL && lf_rest_start(rest, self->session, LF_REST_MODE_LOITER,
				                                  (gint)MAX(1, (minutes + 59) / 60), NULL)) {
					self->town = TOWN_WAITING;
					set_activity(self, "waiting for repairs");
					return;
				}
			}
			collect_repairs(self);
			if (unrepaired > 0 && g_hash_table_size(self->visited) < TOWN_MAX_SHOPS) {
				/* this one did not repair everything: the next shop (a smith) */
				self->town = TOWN_LEAVING;
				if (lf_agent_exit(agent_of(self), FALSE, NULL))
					gave_goal(self);
				set_activity(self, "looking for a smith");
				return;
			}
			self->town = TOWN_DONE;
			/* back out of the shop */
			if (lf_agent_exit(agent_of(self), FALSE, NULL))
				gave_goal(self);
			set_activity(self, "leaving the shop");
			return;
		}
		if (self->town == TOWN_ENTERING) {
			/* the door did not lead into a shop: try another walk */
			self->town = TOWN_TO_SHOP;
		} else if (space != LF_SPACE_EXTERIOR) {
			self->town = TOWN_LEAVING;
			if (!lf_agent_exit(agent_of(self), TRUE, NULL)) {
				lf_autoplay_stop(self, "failed: cannot leave this place");
				return;
			}
			gave_goal(self);
			set_activity(self, "going to town");
			return;
		} else {
			self->town = TOWN_TO_SHOP;
		}
		/* fall through */
	case TOWN_LEAVING:
	case TOWN_TO_SHOP: {
		gfloat door[3];
		gfloat feet[3];
		guint64 id = 0;

		if (space != LF_SPACE_EXTERIOR) {
			if (lf_agent_exit(agent_of(self), TRUE, NULL))
				gave_goal(self);
			return;
		}
		if (!nearest_shop_door(self, &id, door)) {
			lf_autoplay_stop(self, "done: no shop in this place");
			return;
		}
		lf_session_get_player_position(self->session, feet);
		if (flat_distance(feet, door) > 2.0f) {
			self->town = TOWN_TO_SHOP;
			if (!start_goto(self, door, 1.5f, "walking to a shop"))
				lf_autoplay_stop(self, "failed: the shop cannot be reached");
			return;
		}
		/* at the door: open it as a player does */
		{
			LfScriptObjectRef ref;
			LfActivationResult result;

			if (lf_script_world_find_object(world, id, &ref) && lf_session_get_activation(self->session) != NULL) {
				memset(&result, 0, sizeof(result));
				lf_activation_activate_object(lf_session_get_activation(self->session), ref.object, &result, NULL);
			}
			g_hash_table_add(self->visited, g_memdup2(&id, sizeof(id)));
			self->town = TOWN_ENTERING;
			set_activity(self, "entering a shop");
		}
		return;
	}
	case TOWN_WAITING: {
		LfRest *rest = lf_session_get_rest(self->session);

		if (rest != NULL && lf_rest_is_resting(rest))
			return;
		collect_repairs(self);
		self->town = TOWN_DONE;
		if (lf_agent_exit(agent_of(self), FALSE, NULL))
			gave_goal(self);
		set_activity(self, "leaving the shop");
		return;
	}
	case TOWN_TRADING:
		return;
	case TOWN_DONE:
	default:
		lf_autoplay_stop(self, "done");
		return;
	}
}

/* ------------------------------------------------------------------ */
/* death and limits                                                      */

/* the player is dead: come back (death.mode) or stop; TRUE: handled */
static gboolean
handle_death(
	LfAutoplay *self,
	gdouble     now
){
	LfDeathMode mode = LF_DEATH_MODE_CLASSIC;
	g_autoptr(GError) error = NULL;
	gboolean back = FALSE;

	if (!lf_session_is_player_dead(self->session)) {
		self->was_dead = FALSE;
		return FALSE;
	}
	if (!self->was_dead) {
		self->was_dead = TRUE;
		self->dead_since = now;
		self->deaths++;
		self->goal = LF_AGENT_GOAL_NONE;
		self->resting = FALSE;
		set_activity(self, "dead");
	}
	g_object_get(lf_session_get_config(self->session), "death-mode", &mode, NULL);
	if (mode == LF_DEATH_MODE_CLASSIC) {
		lf_autoplay_stop(self, "died");
		return TRUE;
	}
	if ((gint)self->deaths > self->max_deaths) {
		lf_autoplay_stop(self, "died (autoplay.max-deaths reached)");
		return TRUE;
	}
	if (now - self->dead_since < DEATH_WAIT_SECONDS)
		return TRUE;

	/* death.mode: respawn at the respawn point, or release and rise at the healer */
	if (mode == LF_DEATH_MODE_RESPAWN) {
		back = lf_combat_feel_respawn(lf_combat_feel_get_for_session(self->session), &error);
	} else {
		LfSpirit *spirit = lf_spirit_get_for_session(self->session);

		back = spirit != NULL && lf_spirit_release(spirit, &error) &&
		       lf_spirit_resurrect_at_healer(spirit, &error);
	}
	if (!back) {
		g_autofree gchar *why = g_strdup_printf("died (no way back: %s)",
		                                        error != NULL ? error->message : "unknown");

		lf_autoplay_stop(self, why);
		return TRUE;
	}
	self->was_dead = FALSE;
	lf_session_get_player_position(self->session, self->home);
	set_activity(self, "back on its feet");
	return TRUE;
}

static gboolean
on_tick(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAutoplay *self = LF_AUTOPLAY(user_data);
	gdouble now;

	(void)event;
	if (self->state != LF_AUTOPLAY_STATE_RUNNING || self->session == NULL || self->kind == BEHAVIOUR_SCRIPT)
		return FALSE;
	now = lf_session_get_time(self->session);

	/* --- limits --- */
	if (self->max_minutes > 0 && now - self->started >= (gdouble)self->max_minutes * 60.0) {
		lf_autoplay_stop(self, "time limit");
		return FALSE;
	}
	if (handle_death(self, now))
		return FALSE;
	if (self->engaged != 0 && drive_engaged(self, now))
		return FALSE;
	if (now < self->next_think)
		return FALSE;
	self->next_think = now + THINK_SECONDS;

	/* --- one goal at a time --- */
	if (goal_running(self))
		return FALSE;
	switch (self->kind) {
	case BEHAVIOUR_GRIND:
		think_combat(self, TRUE);
		break;
	case BEHAVIOUR_HUNT:
		think_combat(self, FALSE);
		break;
	case BEHAVIOUR_FOLLOW:
		think_follow(self);
		break;
	case BEHAVIOUR_TOWN:
		think_town(self);
		break;
	case BEHAVIOUR_QUEST:
		think_quest(self);
		break;
	case BEHAVIOUR_REST:
		think_rest(self);
		break;
	default:
		break;
	}
	return FALSE;
}

/* a foe the player killed while autoplay ran */
static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAutoplay *self = LF_AUTOPLAY(user_data);

	if (self->state == LF_AUTOPLAY_STATE_RUNNING &&
	    (guint64)lf_hook_event_get_int(event, "killer-load-id", 0) == LF_ENTITY_PLAYER_LOAD_ID &&
	    (guint64)lf_hook_event_get_int(event, "load-id", 0) != LF_ENTITY_PLAYER_LOAD_ID)
		self->kills++;
	return FALSE;
}

/* "play itself" changed: a key gave the game back, or a script ended */
static void
on_agent_autoplay(
	LfAgent     *agent,
	gboolean     active,
	const gchar *reason,
	gpointer     user_data
){
	LfAutoplay *self = LF_AUTOPLAY(user_data);
	const gchar *owner;

	if (active || self->state != LF_AUTOPLAY_STATE_RUNNING || self->stopping)
		return;
	owner = lf_agent_get_autoplay_owner(agent);
	if (self->kind == BEHAVIOUR_SCRIPT) {
		if (owner != NULL && self->script_owner != NULL && g_strcmp0(owner, self->script_owner) != 0)
			return;
		lf_autoplay_stop(self, reason != NULL ? reason : "finished");
		return;
	}
	if (g_strcmp0(reason, "input") == 0)
		lf_autoplay_stop(self, "input");
}

/* ------------------------------------------------------------------ */
/* the object                                                            */

static void
disconnect_agent(LfAutoplay *self)
{
	if (self->agent != NULL) {
		if (self->agent_handler != 0)
			g_signal_handler_disconnect(self->agent, self->agent_handler);
		g_object_remove_weak_pointer(G_OBJECT(self->agent), (gpointer *)&self->agent);
	}
	self->agent = NULL;
	self->agent_handler = 0;
}

static void
lf_autoplay_dispose(GObject *object)
{
	LfAutoplay *self = LF_AUTOPLAY(object);

	disconnect_agent(self);
	if (self->hooks != NULL && self->tick_handler != 0)
		lf_hook_bus_disconnect(self->hooks, self->tick_handler);
	if (self->hooks != NULL && self->died_handler != 0)
		lf_hook_bus_disconnect(self->hooks, self->died_handler);
	self->tick_handler = 0;
	self->died_handler = 0;
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->hooks);
	g_clear_object(&self->mods);
	g_clear_object(&self->actor);

	G_OBJECT_CLASS(lf_autoplay_parent_class)->dispose(object);
}

static void
lf_autoplay_finalize(GObject *object)
{
	LfAutoplay *self = LF_AUTOPLAY(object);

	g_free(self->behaviour);
	g_free(self->script_owner);
	g_free(self->reason);
	g_free(self->leader);
	g_rand_free(self->rand);
	g_hash_table_unref(self->visited);
	g_ptr_array_unref(self->repairing);

	G_OBJECT_CLASS(lf_autoplay_parent_class)->finalize(object);
}

static void
lf_autoplay_class_init(LfAutoplayClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->dispose = lf_autoplay_dispose;
	object_class->finalize = lf_autoplay_finalize;

	/**
	 * LfAutoplay::changed:
	 * @self: the autoplay
	 *
	 * It started, stopped or does something else now.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_autoplay_init(LfAutoplay *self)
{
	self->activity = "idle";
	self->rand = g_rand_new_with_seed(1);
	self->visited = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->repairing = g_ptr_array_new_with_free_func(g_object_unref);
}

LfAutoplay *
lf_autoplay_ensure_for_session(LfSession *session)
{
	LfAutoplay *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = g_object_get_data(G_OBJECT(session), SESSION_KEY);
	if (self != NULL)
		return self;
	self = g_object_new(LF_TYPE_AUTOPLAY, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_rand_set_seed(self->rand, lf_session_get_seed(session) ^ 0x5eedu);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = g_object_ref(lf_session_get_hooks(session));
		/* before the agent (late + 10) walks with the goal given here */
		self->tick_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, LF_AUTOPLAY_OWNER, on_tick,
		                                              self, NULL, LF_HOOK_PRIORITY_LATE + 5);
		self->died_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_DIED, LF_AUTOPLAY_OWNER,
		                                              on_entity_died, self, NULL, LF_HOOK_PRIORITY_LATE);
	}
	g_object_set_data_full(G_OBJECT(session), SESSION_KEY, self, g_object_unref);
	return self;
}

LfAutoplay *
lf_autoplay_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return g_object_get_data(G_OBJECT(session), SESSION_KEY);
}

const gchar * const *
lf_autoplay_list_builtin(void)
{
	return builtin_names;
}

const gchar *
lf_autoplay_describe_builtin(const gchar *name)
{
	guint i;

	g_return_val_if_fail(name != NULL, NULL);

	for (i = 0; i < G_N_ELEMENTS(builtin); i++)
		if (strcmp(builtin[i].name, name) == 0)
			return builtin[i].summary;
	return NULL;
}

void
lf_autoplay_set_mod_host(
	LfAutoplay *self,
	LfModHost  *mods
){
	g_return_if_fail(LF_IS_AUTOPLAY(self));
	g_return_if_fail(mods == NULL || LF_IS_MOD_HOST(mods));

	g_set_object(&self->mods, mods);
}

/* is @name a script's path? */
static gboolean
is_script(const gchar *name)
{
	return g_str_has_suffix(name, ".lua") || g_str_has_suffix(name, ".py") || g_str_has_suffix(name, ".js") ||
	       g_str_has_suffix(name, ".c") || strchr(name, '/') != NULL;
}

gboolean
lf_autoplay_start(
	LfAutoplay   *self,
	const gchar  *name,
	GVariant     *options,
	GError      **error
){
	Behaviour kind = BEHAVIOUR_NONE;
	LfConfig *config;
	LfAgent *agent;
	guint i;
	g_autofree gchar *expanded = NULL;

	g_return_val_if_fail(LF_IS_AUTOPLAY(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a leading ~/ is the home directory; a built-in name has none */
	expanded = lf_fs_expand_user_path(name);
	name = expanded;

	if (self->session == NULL || lf_session_get_world(self->session) == NULL ||
	    lf_world_get_space(lf_session_get_world(self->session)) == LF_SPACE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "autoplay: no game is running");
		return FALSE;
	}
	if (lf_session_is_player_dead(self->session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "autoplay: the player is dead");
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS(builtin); i++)
		if (strcmp(builtin[i].name, name) == 0)
			kind = builtin[i].kind;
	if (kind == BEHAVIOUR_NONE && is_script(name))
		kind = BEHAVIOUR_SCRIPT;
	if (kind == BEHAVIOUR_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "autoplay: no behaviour '%s' (grind, hunt, follow, town, quest, rest, or a script's path)", name);
		return FALSE;
	}

	/* --- a running behaviour gives way --- */
	if (self->state == LF_AUTOPLAY_STATE_RUNNING)
		lf_autoplay_stop(self, "replaced");

	/* --- the options: the configuration, then the call's --- */
	config = lf_session_get_config(self->session);
	{
		gdouble radius = 40.0;

		g_object_get(config, "autoplay-radius", &radius, "autoplay-rest-below", &self->rest_below,
		             "autoplay-max-minutes", &self->max_minutes, "autoplay-max-deaths", &self->max_deaths, NULL);
		self->radius = (gfloat)radius;
	}
	g_clear_pointer(&self->leader, g_free);
	if (options != NULL) {
		const gchar *leader = NULL;
		gdouble radius;
		gint32 value;

		if (g_variant_lookup(options, "leader", "&s", &leader))
			self->leader = g_strdup(leader);
		if (g_variant_lookup(options, "radius", "d", &radius))
			self->radius = (gfloat)CLAMP(radius, 4.0, 500.0);
		if (g_variant_lookup(options, "rest-below", "i", &value))
			self->rest_below = CLAMP(value, 0, 100);
		if (g_variant_lookup(options, "max-minutes", "i", &value))
			self->max_minutes = MAX(value, 0);
	}

	/* --- a script: loaded, it plays with lf.player.play_itself() --- */
	agent = agent_of(self);
	disconnect_agent(self);
	self->agent = agent;
	g_object_add_weak_pointer(G_OBJECT(agent), (gpointer *)&self->agent);
	self->agent_handler = g_signal_connect(agent, "autoplay-changed", G_CALLBACK(on_agent_autoplay), self);
	g_clear_pointer(&self->script_owner, g_free);
	if (kind == BEHAVIOUR_SCRIPT) {
		g_autofree gchar *base = g_path_get_basename(name);
		g_autofree gchar *old = g_strdup_printf("script:%s", base);

		if (self->mods == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "autoplay: no mod host to run %s", name);
			return FALSE;
		}
		lf_mod_host_set_session(self->mods, self->session);
		lf_mod_host_unload_mod(self->mods, old);
		/* running before the load: the script's play_itself() starts in its top level */
		self->state = LF_AUTOPLAY_STATE_RUNNING;
		self->kind = BEHAVIOUR_SCRIPT;
		self->script_owner = lf_mod_host_load_script_file(self->mods, name, error);
		if (self->script_owner == NULL) {
			self->state = LF_AUTOPLAY_STATE_STOPPED;
			return FALSE;
		}
	}

	/* --- the run --- */
	g_free(self->behaviour);
	self->behaviour = g_strdup(name);
	g_clear_pointer(&self->reason, g_free);
	self->kind = kind;
	self->state = LF_AUTOPLAY_STATE_RUNNING;
	self->started = lf_session_get_time(self->session);
	self->next_think = self->started;
	self->kills = 0;
	self->looted = 0;
	self->sold = 0;
	self->deaths = 0;
	self->was_dead = FALSE;
	self->resting = FALSE;
	self->goal = LF_AGENT_GOAL_NONE;
	self->town = TOWN_START;
	g_hash_table_remove_all(self->visited);
	self->repaired = 0;
	self->talked_to = 0;
	self->talked_at = 0.0;
	self->quests_taken = 0;
	lf_session_get_player_position(self->session, self->home);
	if (kind != BEHAVIOUR_SCRIPT)
		lf_agent_begin_autoplay(agent, LF_AUTOPLAY_OWNER, 0);
	self->activity = "starting";
	publish(self);
	return TRUE;
}

void
lf_autoplay_stop(
	LfAutoplay  *self,
	const gchar *reason
){
	LfAgent *agent;

	g_return_if_fail(LF_IS_AUTOPLAY(self));

	if (self->state != LF_AUTOPLAY_STATE_RUNNING || self->stopping)
		return;
	self->stopping = TRUE;
	g_free(self->reason);
	self->reason = g_strdup(reason != NULL ? reason : "stopped");
	self->state = LF_AUTOPLAY_STATE_STOPPED;
	agent = self->session != NULL ? lf_agent_get_for_session(self->session) : NULL;
	if (agent != NULL) {
		goal_running(self);
		if (lf_agent_is_busy(agent))
			lf_agent_stop(agent);
		if (lf_agent_is_autoplay(agent))
			lf_agent_end_autoplay(agent, "stopped");
	}
	if (self->resting && self->session != NULL && lf_session_get_rest(self->session) != NULL &&
	    lf_rest_is_resting(lf_session_get_rest(self->session)))
		lf_rest_cancel(lf_session_get_rest(self->session));
	self->resting = FALSE;
	if (self->engaged != 0 && self->actor != NULL) {
		lf_actor_engage(LF_ACTOR(self->actor), NULL, 0.0f);
		lf_actor_move_to(LF_ACTOR(self->actor), NULL, 1.0f, FALSE);
	}
	self->engaged = 0;
	self->realm_loot_due = FALSE;
	if (self->script_owner != NULL && self->mods != NULL)
		lf_mod_host_unload_mod(self->mods, self->script_owner);
	g_clear_pointer(&self->script_owner, g_free);
	disconnect_agent(self);
	self->activity = "stopped";
	self->stopping = FALSE;
	g_message("autoplay %s stopped: %s", self->behaviour != NULL ? self->behaviour : "", self->reason);
	publish(self);
}

LfAutoplayState
lf_autoplay_get_state(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), LF_AUTOPLAY_STATE_IDLE);

	return self->state;
}

gboolean
lf_autoplay_is_running(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), FALSE);

	return self->state == LF_AUTOPLAY_STATE_RUNNING;
}

const gchar *
lf_autoplay_get_behaviour(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), NULL);

	return self->behaviour;
}

const gchar *
lf_autoplay_get_activity(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), NULL);

	return self->activity;
}

const gchar *
lf_autoplay_get_reason(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), NULL);

	return self->reason;
}

guint
lf_autoplay_get_kills(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), 0);

	return self->kills;
}

guint
lf_autoplay_get_looted(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), 0);

	return self->looted;
}

guint
lf_autoplay_get_deaths(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), 0);

	return self->deaths;
}

guint
lf_autoplay_get_sold(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), 0);

	return self->sold;
}

gdouble
lf_autoplay_get_runtime(LfAutoplay *self)
{
	g_return_val_if_fail(LF_IS_AUTOPLAY(self), 0.0);

	if (self->session == NULL || self->state == LF_AUTOPLAY_STATE_IDLE)
		return 0.0;
	return lf_session_get_time(self->session) - self->started;
}

GVariant *
lf_autoplay_describe(LfAutoplay *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_AUTOPLAY(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "state",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_AUTOPLAY_STATE, (gint)self->state)));
	g_variant_builder_add(&builder, "{sv}", "behaviour",
	                      g_variant_new_string(self->behaviour != NULL ? self->behaviour : ""));
	g_variant_builder_add(&builder, "{sv}", "activity", g_variant_new_string(self->activity));
	g_variant_builder_add(&builder, "{sv}", "reason", g_variant_new_string(self->reason != NULL ? self->reason : ""));
	g_variant_builder_add(&builder, "{sv}", "kills", g_variant_new_uint32(self->kills));
	g_variant_builder_add(&builder, "{sv}", "looted", g_variant_new_uint32(self->looted));
	g_variant_builder_add(&builder, "{sv}", "sold", g_variant_new_uint32(self->sold));
	g_variant_builder_add(&builder, "{sv}", "deaths", g_variant_new_uint32(self->deaths));
	g_variant_builder_add(&builder, "{sv}", "repaired", g_variant_new_uint32(self->repaired));
	g_variant_builder_add(&builder, "{sv}", "runtime", g_variant_new_double(lf_autoplay_get_runtime(self)));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}
