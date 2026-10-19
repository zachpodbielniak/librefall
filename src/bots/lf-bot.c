/*
 * lf-bot.c - a bot brain: roles, difficulty, personality, behaviours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  One think, in order of need:
 *
 *   perceive   the living hostile enemies within LF_BOT_SENSE_RADIUS of
 *              the bot or its leader (and passive ones that attack the
 *              party); a foe counts as noticed once it was perceived for
 *              the reaction time (the difficulty's)
 *   flee       below the flee threshold with a foe near: a healing
 *              potion when it carries one, else run away (towards the
 *              leader when the leader is farther from the foe)
 *   heal       the healer: the member lowest below the heal threshold,
 *              walked to within reach, then the heal spell
 *   fight      a target by role and command (kept a second, then
 *              re-picked: the decision quality may pick another foe),
 *              engaged with the aim error; the tank taunts, a ranged
 *              damage bot kites, the healer stays back
 *   loot       piles and bodies near, items by the loot rule
 *   rest       hurt (or short of spell points) with nothing near
 *   return     a player actor leaves for town through the agent
 *   follow     its place beside the leader (tank in front, healer and
 *              damage behind), or the hold point
 *
 * The random source draws only when a target is re-picked among
 * several, or a line is said, so a seeded session plays the same.
 */

#include "librefall.h"
#include "bots/lf-bot.h"

#include <math.h>
#include <string.h>

/* G2: a foe this close is heard: noticed without a line of sight */
#define HEAR_RADIUS (8.0f)

/* a foe within this many metres counts as near (flee, rest, loot) */
#define THREAT_RADIUS (10.0f)

/* a target is kept this long before it is picked again */
#define RETARGET_SECONDS (1.0)

/* the tank taunts a foe that turned away at most this often */
#define TAUNT_SECONDS (3.0)

/* the healer casts at most this often (plus its reaction time) */
#define HEAL_SECONDS (1.5)

/* a potion at most this often */
#define POTION_SECONDS (5.0)

/* one line at most this often (unless forced) */
#define CHAT_SECONDS (6.0)

/* a ranged bot steps back from a foe closer than this */
#define KITE_DISTANCE (3.5f)

/* the healer steps back from a foe closer than this */
#define HEALER_BACK_DISTANCE (3.0f)

/* how far a kite or a flight goes at a time */
#define RETREAT_DISTANCE (5.0f)

/* foes within this many metres of the leader are fought (following) */
#define ENGAGE_RADIUS (12.0f)
#define ENGAGE_RADIUS_AGGRESSIVE (20.0f)
#define ENGAGE_RADIUS_CAUTIOUS (8.0f)

/* a bot holding fights foes within this many metres of its hold point */
#define HOLD_RADIUS (10.0f)

/* piles farther than this from the leader are left alone */
#define LOOT_LEASH (15.0f)

/* within this flat distance a pile is emptied */
#define LOOT_REACH (1.4f)

/* rest: below this health fraction (cautious: higher), the healer below
 * this spell point fraction */
#define REST_HEALTH (0.5)
#define REST_HEALTH_CAUTIOUS (0.7)
#define REST_MAGICKA (0.3)

/* a resting companion body regains these fractions per second */
#define REST_HEALTH_RATE (0.04)
#define REST_MAGICKA_RATE (0.05)

/* the follow places: metres ahead (negative: behind) and aside */
#define SLOT_TANK_AHEAD (2.0f)
#define SLOT_HEALER_BEHIND (-3.0f)
#define SLOT_DAMAGE_BEHIND (-2.0f)
#define SLOT_SIDE (1.5f)

/* a follower walks to its place beyond this, runs beyond FOLLOW_RUN */
#define FOLLOW_SLACK (1.5f)
#define FOLLOW_RUN (6.0f)

G_DEFINE_ENUM_TYPE(LfBotRole, lf_bot_role,
	G_DEFINE_ENUM_VALUE(LF_BOT_ROLE_TANK, "tank"),
	G_DEFINE_ENUM_VALUE(LF_BOT_ROLE_HEALER, "healer"),
	G_DEFINE_ENUM_VALUE(LF_BOT_ROLE_DAMAGE, "damage"))

G_DEFINE_ENUM_TYPE(LfBotDifficulty, lf_bot_difficulty,
	G_DEFINE_ENUM_VALUE(LF_BOT_DIFFICULTY_EASY, "easy"),
	G_DEFINE_ENUM_VALUE(LF_BOT_DIFFICULTY_NORMAL, "normal"),
	G_DEFINE_ENUM_VALUE(LF_BOT_DIFFICULTY_HARD, "hard"),
	G_DEFINE_ENUM_VALUE(LF_BOT_DIFFICULTY_EXPERT, "expert"))

G_DEFINE_FLAGS_TYPE(LfBotPersonality, lf_bot_personality,
	G_DEFINE_ENUM_VALUE(LF_BOT_PERSONALITY_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_BOT_PERSONALITY_AGGRESSIVE, "aggressive"),
	G_DEFINE_ENUM_VALUE(LF_BOT_PERSONALITY_CAUTIOUS, "cautious"),
	G_DEFINE_ENUM_VALUE(LF_BOT_PERSONALITY_LOOT_GREEDY, "loot-greedy"),
	G_DEFINE_ENUM_VALUE(LF_BOT_PERSONALITY_CHATTY, "chatty"))

G_DEFINE_ENUM_TYPE(LfBotCommand, lf_bot_command,
	G_DEFINE_ENUM_VALUE(LF_BOT_COMMAND_FOLLOW, "follow"),
	G_DEFINE_ENUM_VALUE(LF_BOT_COMMAND_ASSIST, "assist"),
	G_DEFINE_ENUM_VALUE(LF_BOT_COMMAND_HOLD, "hold"),
	G_DEFINE_ENUM_VALUE(LF_BOT_COMMAND_ATTACK, "attack"),
	G_DEFINE_ENUM_VALUE(LF_BOT_COMMAND_REST, "rest"),
	G_DEFINE_ENUM_VALUE(LF_BOT_COMMAND_RETURN, "return"))

G_DEFINE_ENUM_TYPE(LfBotBehaviour, lf_bot_behaviour,
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_FOLLOW, "follow"),
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_FIGHT, "fight"),
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_HEAL, "heal"),
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_LOOT, "loot"),
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_REST, "rest"),
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_FLEE, "flee"),
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_RETURN, "return"),
	G_DEFINE_ENUM_VALUE(LF_BOT_BEHAVIOUR_DEAD, "dead"))

G_DEFINE_ENUM_TYPE(LfBotLootRule, lf_bot_loot_rule,
	G_DEFINE_ENUM_VALUE(LF_BOT_LOOT_RULE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_BOT_LOOT_RULE_GOLD, "gold"),
	G_DEFINE_ENUM_VALUE(LF_BOT_LOOT_RULE_VALUABLES, "valuables"),
	G_DEFINE_ENUM_VALUE(LF_BOT_LOOT_RULE_ALL, "all"))

G_DEFINE_ENUM_TYPE(LfBotChatReason, lf_bot_chat_reason,
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_GREETING, "greeting"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_ENGAGE, "engage"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_TAUNT, "taunt"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_KILL, "kill"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_HEAL, "heal"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_HURT, "hurt"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_FLEE, "flee"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_LOOT, "loot"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_REST, "rest"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_COMMAND, "command"),
	G_DEFINE_ENUM_VALUE(LF_BOT_CHAT_REASON_FAREWELL, "farewell"))

/* librefall's own lines, by reason (index LfBotChatReason) */
static const gchar * const chat_greeting[] = {
	"At your side.", "Lead on, I will keep up.", "Another pair of hands. Good."
};
static const gchar * const chat_engage[] = {
	"I see one!", "That one is mine.", "Here they come."
};
static const gchar * const chat_taunt[] = {
	"Over here, you brute!", "Face me instead.", "Your quarrel is with me."
};
static const gchar * const chat_kill[] = {
	"It is down.", "One less.", "That settles that."
};
static const gchar * const chat_heal[] = {
	"Hold still, this will mend you.", "Breathe. You are whole again.", "Healing you."
};
static const gchar * const chat_hurt[] = {
	"I am bleeding here!", "I could use some help.", "That one hurt."
};
static const gchar * const chat_flee[] = {
	"Too much for me, falling back!", "I need to get clear!", "Back, back!"
};
static const gchar * const chat_loot[] = {
	"Something worth taking.", "I will carry this for you.", "Coin is coin."
};
static const gchar * const chat_rest[] = {
	"A moment to catch my breath.", "Let me rest a little.", "Give me a minute."
};
static const gchar * const chat_command[] = {
	"As you say.", "Understood.", "Right away."
};
static const gchar * const chat_farewell[] = {
	"Farewell, then.", "Our roads part here.", "Until we meet again."
};

static const struct {
	const gchar * const *lines;
	guint                count;
} chat_lines[] = {
	{ chat_greeting, G_N_ELEMENTS(chat_greeting) },
	{ chat_engage, G_N_ELEMENTS(chat_engage) },
	{ chat_taunt, G_N_ELEMENTS(chat_taunt) },
	{ chat_kill, G_N_ELEMENTS(chat_kill) },
	{ chat_heal, G_N_ELEMENTS(chat_heal) },
	{ chat_hurt, G_N_ELEMENTS(chat_hurt) },
	{ chat_flee, G_N_ELEMENTS(chat_flee) },
	{ chat_loot, G_N_ELEMENTS(chat_loot) },
	{ chat_rest, G_N_ELEMENTS(chat_rest) },
	{ chat_command, G_N_ELEMENTS(chat_command) },
	{ chat_farewell, G_N_ELEMENTS(chat_farewell) }
};

struct _LfBot {
	GObject           parent_instance;

	LfActor          *actor;          /* owned */
	LfBotParty       *party;          /* owned, nullable */
	guint             id;
	LfBotRole         role;
	LfBotDifficulty   difficulty;
	LfBotSkill        skill;
	LfBotPersonality  personality;
	LfBotCommand      command;
	LfBotLootRule     loot_rule;
	LfRandom         *random;         /* owned */

	/* --- the clock --- */
	gdouble           clock;
	gdouble           last_think;
	gboolean          thought;

	/* --- perception: load id -> first seen (gdouble*) --- */
	GHashTable       *seen;

	/* --- the last think's choice --- */
	LfBotBehaviour    behaviour;
	LfEntity         *target;         /* owned, nullable */
	gdouble           retarget_at;
	gfloat            destination[3];
	gboolean          has_destination;
	gfloat            hold_point[3];
	gboolean          has_hold;
	gboolean          returning;

	/* --- pauses --- */
	gdouble           taunt_ready;
	gdouble           heal_ready;
	gdouble           potion_ready;
	gdouble           chat_ready;
	gboolean          hurt_said;

	/* --- rest: fractions not yet whole points --- */
	gdouble           rest_health;
	gdouble           rest_magicka;

	/* --- counters --- */
	guint             kills;
	guint             heals;
	guint             taunts;
	guint             looted;
	guint             lines;
	guint             thinks;
};

enum {
	SIGNAL_BEHAVIOUR_CHANGED,
	SIGNAL_CHAT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfBot, lf_bot, G_TYPE_OBJECT)

/* =========================================================================
 * Small helpers
 * ========================================================================= */

static gfloat
flat_distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static gfloat
entity_flat_distance(
	LfEntity     *entity,
	const gfloat *point
){
	gfloat feet[3];

	lf_entity_get_position(entity, feet);
	return flat_distance(feet, point);
}

/* how far a hold point is: flat, unless it lies on another storey (M17
 * U17.5: a server room's hold point may be under the bot's floor) */
static gfloat
hold_distance(
	const gfloat *a,
	const gfloat *b
){
	gfloat dy;

	dy = fabsf(a[1] - b[1]);
	return flat_distance(a, b) + (dy > 2.0f ? dy : 0.0f);
}

void
lf_bot_difficulty_get_skill(
	LfBotDifficulty  difficulty,
	LfBotSkill      *out_skill
){
	g_return_if_fail(out_skill != NULL);

	switch (difficulty) {
	case LF_BOT_DIFFICULTY_EASY:
		out_skill->reaction = 0.9;
		out_skill->aim_error = 25.0f;
		out_skill->decision = 0.5;
		break;
	case LF_BOT_DIFFICULTY_HARD:
		out_skill->reaction = 0.25;
		out_skill->aim_error = 5.0f;
		out_skill->decision = 0.9;
		break;
	case LF_BOT_DIFFICULTY_EXPERT:
		out_skill->reaction = 0.1;
		out_skill->aim_error = 1.0f;
		out_skill->decision = 1.0;
		break;
	case LF_BOT_DIFFICULTY_NORMAL:
	default:
		out_skill->reaction = 0.5;
		out_skill->aim_error = 12.0f;
		out_skill->decision = 0.75;
		break;
	}
}

/* aggressive and cautious together cancel out */
static gboolean
is_aggressive(LfBot *self)
{
	return (self->personality & LF_BOT_PERSONALITY_AGGRESSIVE) != 0 &&
	       (self->personality & LF_BOT_PERSONALITY_CAUTIOUS) == 0;
}

static gboolean
is_cautious(LfBot *self)
{
	return (self->personality & LF_BOT_PERSONALITY_CAUTIOUS) != 0 &&
	       (self->personality & LF_BOT_PERSONALITY_AGGRESSIVE) == 0;
}

static LfEntity *
my_body(LfBot *self)
{
	return lf_actor_get_entity(self->actor);
}

/* the leader's actor when it is someone else */
static LfActor *
other_leader(LfBot *self)
{
	LfActor *leader;

	leader = self->party != NULL ? lf_bot_party_get_leader(self->party) : NULL;
	return leader != self->actor ? leader : NULL;
}

/* @entity is the bot's own body or a party member's */
static gboolean
is_friend(
	LfBot    *self,
	LfEntity *entity
){
	return entity == my_body(self) ||
	       (self->party != NULL && lf_bot_party_has_entity(self->party, entity));
}

/* whom @foe fights (its AI's target), NULL when it fights nobody */
static LfEntity *
foe_target(
	LfBot    *self,
	LfEntity *foe
){
	return lf_actor_get_foe_target(self->actor, foe);
}

/* a body that fights at range (bows; G2: the player with a bow or a spell) */
static gboolean
is_ranged(LfBot *self)
{
	LfEntity *body;
	const LfMobileEnemy *definition;

	/* G2: the driven player with a bow or a spell at range */
	if (LF_IS_PLAYER_ACTOR(self->actor))
		return lf_player_actor_get_range(LF_PLAYER_ACTOR(self->actor)) > 0.0f;
	body = my_body(self);
	if (body == NULL || !LF_IS_ENEMY(body))
		return FALSE;
	definition = lf_enemy_get_definition(LF_ENEMY(body));
	return definition != NULL && definition->has_ranged_combat;
}

/* the yaw (degrees) the leader faces */
static gfloat
leader_yaw(LfActor *leader)
{
	LfEntity *entity;
	LfSession *session;
	gfloat yaw;

	entity = lf_actor_get_entity(leader);
	session = lf_actor_get_session(leader);
	if (entity != NULL && LF_IS_PLAYER(entity) && session != NULL) {
		lf_session_get_player_look(session, &yaw, NULL);
		return yaw;
	}
	return entity != NULL ? lf_entity_get_yaw(entity) : 0.0f;
}

/* a point @distance metres from @from, away from @away */
static void
point_away(
	const gfloat *from,
	const gfloat *away,
	gfloat        distance,
	gfloat       *out
){
	gfloat dx;
	gfloat dz;
	gfloat length;

	dx = from[0] - away[0];
	dz = from[2] - away[2];
	length = sqrtf(dx * dx + dz * dz);
	if (length < 1e-3f) {
		dx = 1.0f;
		dz = 0.0f;
		length = 1.0f;
	}
	out[0] = from[0] + dx / length * distance;
	out[1] = from[1];
	out[2] = from[2] + dz / length * distance;
}

static void
set_behaviour(
	LfBot          *self,
	LfBotBehaviour  behaviour
){
	LfBotBehaviour previous;

	if (self->behaviour == behaviour)
		return;
	previous = self->behaviour;
	self->behaviour = behaviour;
	/* an actor that rests by itself is told (U17.3: the realm's rest) */
	if (behaviour == LF_BOT_BEHAVIOUR_REST || previous == LF_BOT_BEHAVIOUR_REST)
		lf_actor_set_resting(self->actor, behaviour == LF_BOT_BEHAVIOUR_REST);
	if (behaviour == LF_BOT_BEHAVIOUR_REST)
		lf_bot_chat(self, LF_BOT_CHAT_REASON_REST, FALSE);
	g_signal_emit(self, signals[SIGNAL_BEHAVIOUR_CHANGED], 0, (gint)behaviour, (gint)previous);
}

/* the actor walks to @point (NULL: stands) */
static void
walk(
	LfBot        *self,
	const gfloat *point,
	gfloat        tolerance,
	gboolean      run
){
	if (point != NULL) {
		memcpy(self->destination, point, sizeof(self->destination));
		self->has_destination = TRUE;
	} else {
		self->has_destination = FALSE;
	}
	lf_actor_move_to(self->actor, point, tolerance, run);
}

/* the fight target (a strong reference, so its death is seen) */
static void
set_target(
	LfBot    *self,
	LfEntity *target
){
	if (self->target == target)
		return;
	g_set_object(&self->target, target);
}

/* =========================================================================
 * Perception
 * ========================================================================= */

/* a foe of the bot's side */
static gboolean
is_foe(
	LfBot    *self,
	LfEntity *entity
){
	LfEntity *target;

	if (lf_entity_is_dead(entity) || is_friend(self, entity))
		return FALSE;
	/* a player's body is a foe when the actor says so (U19.2: PvP on the
	 * server); otherwise the player's side is never a foe */
	if (lf_entity_get_kind(entity) == LF_ENTITY_KIND_PLAYER && lf_actor_is_hostile(self->actor, entity))
		return TRUE;
	if (lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return FALSE;
	if (lf_actor_is_hostile(self->actor, entity))
		return TRUE;
	/* in a session only enemies are foes (never the player or a townsperson) */
	if (lf_actor_get_session(self->actor) != NULL && !LF_IS_ENEMY(entity))
		return FALSE;
	/* a passive one that fights the party is a foe too */
	target = foe_target(self, entity);
	return target != NULL && is_friend(self, target);
}

/*
 * in_sight:
 * The gaps unit (G2): in a session a foe is perceived only when a line
 * from an eye at @from (feet) to its chest is clear of the space's walls
 * (the collision world): a foe behind a wall is not noticed until it
 * shows itself or fights the party.  A server body's senses are its
 * actor's (lf_actor_list_bodies() lists only what it sees), and without
 * a collision world everything is in sight.
 */
static gboolean
in_sight(
	LfBot        *self,
	const gfloat *from,
	LfEntity     *entity
){
	LfSession *session;
	LfWorld *world;
	LfCollisionWorld *collision;
	gfloat eye[3];
	gfloat chest[3];
	gfloat direction[3];
	gfloat length;
	guint k;

	session = lf_actor_get_session(self->actor);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (collision == NULL)
		return TRUE;
	memcpy(eye, from, sizeof(eye));
	eye[1] += 1.5f;
	lf_entity_get_position(entity, chest);
	chest[1] += 1.0f;
	for (k = 0; k < 3; k++)
		direction[k] = chest[k] - eye[k];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (length < 1e-3f)
		return TRUE;
	for (k = 0; k < 3; k++)
		direction[k] /= length;
	/* the foe's own body is no wall: stop a little short of its chest */
	return !lf_collision_world_raycast(collision, eye, direction, MAX(length - 0.5f, 0.0f), NULL);
}

/*
 * perceive:
 * The foes noticed: perceived (within the sense radius of the bot or
 * its leader, at most 6 m above or below, and in sight of the one that
 * is near it unless it fights the party: G2) for at least the reaction
 * time.  Foes no longer perceived are forgotten, so one that comes back
 * takes the reaction time again.
 */
static GPtrArray *
perceive(
	LfBot        *self,
	const gfloat *feet,
	const gfloat *leader_feet
){
	g_autoptr(GHashTable) still = NULL;
	g_autoptr(GPtrArray) bodies = NULL;
	GPtrArray *noticed;
	GHashTableIter iter;
	gpointer key;
	guint i;

	noticed = g_ptr_array_new();
	/* the session's entities, or what a server body senses in its room */
	bodies = lf_actor_list_bodies(self->actor);
	if (bodies == NULL || bodies->len == 0) {
		g_hash_table_remove_all(self->seen);
		return noticed;
	}
	still = g_hash_table_new(g_int64_hash, g_int64_equal);
	for (i = 0; i < bodies->len; i++) {
		LfEntity *entity;
		gfloat position[3];
		gboolean near;
		gboolean known;
		gint64 load_id;
		gdouble *first;

		entity = (LfEntity *)g_ptr_array_index(bodies, i);
		if (entity == NULL || !is_foe(self, entity))
			continue;
		lf_entity_get_position(entity, position);
		/* G2: a foe already perceived stays so while in the radius (a
		 * corner does not make the brain forget it); a new one must be
		 * heard (near) or seen */
		load_id = (gint64)lf_entity_get_load_id(entity);
		known = g_hash_table_contains(self->seen, &load_id);
		near = flat_distance(position, feet) <= LF_BOT_SENSE_RADIUS && fabsf(position[1] - feet[1]) <= 6.0f &&
		       (known || flat_distance(position, feet) <= HEAR_RADIUS || in_sight(self, feet, entity));
		if (!near && leader_feet != NULL)
			near = flat_distance(position, leader_feet) <= LF_BOT_SENSE_RADIUS &&
			       fabsf(position[1] - leader_feet[1]) <= 6.0f &&
			       (known || flat_distance(position, leader_feet) <= HEAR_RADIUS ||
			        in_sight(self, leader_feet, entity));
		/* one that fights the party is noticed wherever it stands in reach of the senses */
		if (!near) {
			LfEntity *target;

			target = foe_target(self, entity);
			near = target != NULL && is_friend(self, target) &&
			       (flat_distance(position, feet) <= LF_BOT_SENSE_RADIUS ||
			        (leader_feet != NULL && flat_distance(position, leader_feet) <= LF_BOT_SENSE_RADIUS));
		}
		if (!near)
			continue;
		load_id = (gint64)lf_entity_get_load_id(entity);
		first = (gdouble *)g_hash_table_lookup(self->seen, &load_id);
		if (first == NULL) {
			gint64 *stored;

			stored = g_new(gint64, 1);
			*stored = load_id;
			first = g_new(gdouble, 1);
			*first = self->clock;
			g_hash_table_insert(self->seen, stored, first);
		}
		if (g_hash_table_lookup_extended(self->seen, &load_id, &key, NULL))
			g_hash_table_add(still, key);
		if (self->clock - *first >= self->skill.reaction - 1e-9)
			g_ptr_array_add(noticed, entity);
	}

	/* --- the ones gone are forgotten --- */
	g_hash_table_iter_init(&iter, self->seen);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		if (!g_hash_table_contains(still, key))
			g_hash_table_iter_remove(&iter);
	}
	return noticed;
}

/* the nearest of @foes to @point, NULL for none */
static LfEntity *
nearest(
	GPtrArray    *foes,
	const gfloat *point,
	gfloat       *out_distance
){
	LfEntity *best;
	gfloat best_distance;
	guint i;

	best = NULL;
	best_distance = G_MAXFLOAT;
	for (i = 0; i < foes->len; i++) {
		LfEntity *foe;
		gfloat distance;

		foe = (LfEntity *)g_ptr_array_index(foes, i);
		distance = entity_flat_distance(foe, point);
		if (distance < best_distance) {
			best = foe;
			best_distance = distance;
		}
	}
	if (out_distance != NULL)
		*out_distance = best_distance;
	return best;
}

/* =========================================================================
 * Choices
 * ========================================================================= */

/* the foes the command lets the bot fight */
static GPtrArray *
allowed_foes(
	LfBot        *self,
	GPtrArray    *noticed,
	const gfloat *feet,
	const gfloat *leader_feet
){
	GPtrArray *allowed;
	LfEntity *focus;
	gfloat radius;
	guint i;

	allowed = g_ptr_array_new();
	focus = self->party != NULL ? lf_bot_party_get_focus(self->party) : NULL;
	radius = is_aggressive(self) ? ENGAGE_RADIUS_AGGRESSIVE :
	         (is_cautious(self) ? ENGAGE_RADIUS_CAUTIOUS : ENGAGE_RADIUS);
	for (i = 0; i < noticed->len; i++) {
		LfEntity *foe;
		LfEntity *fights;
		gboolean ok;

		foe = (LfEntity *)g_ptr_array_index(noticed, i);
		fights = foe_target(self, foe);
		/* a foe that fights the bot is always fought back */
		if (fights != NULL && fights == my_body(self)) {
			g_ptr_array_add(allowed, foe);
			continue;
		}
		switch (self->command) {
		case LF_BOT_COMMAND_ATTACK:
			ok = TRUE;
			break;
		case LF_BOT_COMMAND_ASSIST:
			ok = foe == focus || (fights != NULL && is_friend(self, fights));
			break;
		case LF_BOT_COMMAND_HOLD:
		case LF_BOT_COMMAND_REST: {
			gfloat at[3];

			lf_entity_get_position(foe, at);
			ok = self->has_hold && hold_distance(at, self->hold_point) <= HOLD_RADIUS;
			break;
		}
		case LF_BOT_COMMAND_RETURN:
			ok = FALSE;
			break;
		case LF_BOT_COMMAND_FOLLOW:
		default:
			ok = foe == focus || (fights != NULL && is_friend(self, fights)) ||
			     entity_flat_distance(foe, leader_feet != NULL ? leader_feet : feet) <= radius;
			break;
		}
		if (ok)
			g_ptr_array_add(allowed, foe);
	}
	return allowed;
}

/* the role's best target among @foes */
static LfEntity *
best_target(
	LfBot        *self,
	GPtrArray    *foes,
	const gfloat *feet,
	const gfloat *leader_feet
){
	LfEntity *focus;
	LfEntity *best;
	guint i;

	focus = self->party != NULL ? lf_bot_party_get_focus(self->party) : NULL;
	switch (self->role) {
	case LF_BOT_ROLE_TANK: {
		gfloat best_distance;
		const gfloat *guard;

		/* peel: the foe that fights another member, nearest the leader */
		guard = leader_feet != NULL ? leader_feet : feet;
		best = NULL;
		best_distance = G_MAXFLOAT;
		for (i = 0; i < foes->len; i++) {
			LfEntity *foe;
			LfEntity *fights;
			gfloat distance;

			foe = (LfEntity *)g_ptr_array_index(foes, i);
			fights = foe_target(self, foe);
			if (fights == NULL || fights == my_body(self) || !is_friend(self, fights))
				continue;
			distance = entity_flat_distance(foe, guard);
			if (distance < best_distance) {
				best = foe;
				best_distance = distance;
			}
		}
		return best != NULL ? best : nearest(foes, guard, NULL);
	}
	case LF_BOT_ROLE_DAMAGE: {
		gint lowest;

		/* focus fire: the party's target, else the weakest */
		if (focus != NULL && g_ptr_array_find(foes, focus, NULL))
			return focus;
		best = NULL;
		lowest = G_MAXINT;
		for (i = 0; i < foes->len; i++) {
			LfEntity *foe;

			foe = (LfEntity *)g_ptr_array_index(foes, i);
			if (lf_entity_get_health(foe) < lowest) {
				best = foe;
				lowest = lf_entity_get_health(foe);
			}
		}
		return best;
	}
	case LF_BOT_ROLE_HEALER:
	default:
		if (focus != NULL && g_ptr_array_find(foes, focus, NULL))
			return focus;
		return nearest(foes, feet, NULL);
	}
}

/*
 * choose_target:
 * The target is kept while it is allowed, until RETARGET_SECONDS pass;
 * then the role's best, or with the chance 1 - decision another of the
 * allowed foes (one draw, only when there is a choice).
 */
static LfEntity *
choose_target(
	LfBot        *self,
	GPtrArray    *allowed,
	const gfloat *feet,
	const gfloat *leader_feet
){
	LfEntity *choice;

	if (allowed->len == 0)
		return NULL;
	if (self->target != NULL && self->clock < self->retarget_at &&
	    g_ptr_array_find(allowed, self->target, NULL))
		return self->target;
	choice = best_target(self, allowed, feet, leader_feet);
	if (allowed->len > 1 && lf_random_double(self->random) >= self->skill.decision)
		choice = (LfEntity *)g_ptr_array_index(allowed,
		                                       (guint)lf_random_range(self->random, 0, (gint)allowed->len));
	self->retarget_at = self->clock + RETARGET_SECONDS;
	return choice;
}

/* the member (actor) lowest below the heal threshold, NULL for none */
static LfActor *
wounded_member(LfBot *self)
{
	LfActor *best;
	gdouble lowest;
	guint i;

	best = NULL;
	lowest = lf_bot_get_heal_threshold(self);
	if (self->party == NULL) {
		gdouble own;

		own = lf_actor_get_health_fraction(self->actor);
		return own > 0.0 && own < lowest ? self->actor : NULL;
	}
	for (i = 0; i < lf_bot_party_get_size(self->party); i++) {
		LfActor *member;
		gdouble fraction;

		member = lf_bot_party_get_member(self->party, i);
		if (member == NULL || !lf_actor_is_alive(member))
			continue;
		fraction = lf_actor_get_health_fraction(member);
		if (fraction < lowest) {
			best = member;
			lowest = fraction;
		}
	}
	/* the bot itself even when the party does not list it */
	if (lf_actor_get_health_fraction(self->actor) < lowest && lf_actor_is_alive(self->actor))
		best = self->actor;
	return best;
}

/* the item passes the loot rule */
static gboolean
loot_wanted(
	LfBotLootRule  rule,
	gint           value,
	gboolean       currency
){
	switch (rule) {
	case LF_BOT_LOOT_RULE_ALL:
		return TRUE;
	case LF_BOT_LOOT_RULE_VALUABLES:
		return currency || value >= LF_BOT_VALUABLE_VALUE;
	case LF_BOT_LOOT_RULE_GOLD:
		return currency;
	case LF_BOT_LOOT_RULE_NONE:
	default:
		return FALSE;
	}
}

static LfBotLootRule
effective_loot_rule(LfBot *self)
{
	if ((self->personality & LF_BOT_PERSONALITY_LOOT_GREEDY) != 0 && self->loot_rule != LF_BOT_LOOT_RULE_NONE)
		return LF_BOT_LOOT_RULE_ALL;
	return self->loot_rule;
}

/* the nearest pile or body with something the rule takes (a new reference) */
static LfBotPile *
pile_to_loot(
	LfBot        *self,
	const gfloat *feet,
	const gfloat *leader_feet
){
	g_autoptr(GPtrArray) piles = NULL;
	LfBotPile *best;
	LfBotLootRule rule;
	gfloat radius;
	gfloat best_distance;
	guint i;

	rule = effective_loot_rule(self);
	if (rule == LF_BOT_LOOT_RULE_NONE)
		return NULL;
	/* the session's containers, or the room's on the server (U17.3) */
	piles = lf_actor_list_piles(self->actor);
	if (piles == NULL)
		return NULL;
	radius = (self->personality & LF_BOT_PERSONALITY_LOOT_GREEDY) != 0 ? LF_BOT_LOOT_RADIUS * 2.0f :
	         LF_BOT_LOOT_RADIUS;
	best = NULL;
	best_distance = radius;
	for (i = 0; i < piles->len; i++) {
		LfBotPile *pile;
		LfEntity *owner;
		gfloat position[3];
		gfloat distance;
		gboolean wanted;
		guint j;

		pile = (LfBotPile *)g_ptr_array_index(piles, i);
		owner = lf_bot_pile_get_owner(pile);
		/* never a member's body (a fallen companion, the player) */
		if (owner != NULL && is_friend(self, owner))
			continue;
		lf_bot_pile_get_position(pile, position);
		distance = flat_distance(position, feet);
		if (distance > best_distance || fabsf(position[1] - feet[1]) > 3.0f)
			continue;
		if (leader_feet != NULL && flat_distance(position, leader_feet) > LOOT_LEASH)
			continue;
		wanted = FALSE;
		for (j = 0; j < lf_bot_pile_get_count(pile) && !wanted; j++) {
			gint value;
			gboolean currency;

			lf_bot_pile_get_item(pile, j, &value, &currency);
			wanted = loot_wanted(rule, value, currency);
		}
		if (!wanted)
			continue;
		best = pile;
		best_distance = distance;
	}
	return best != NULL ? lf_bot_pile_ref(best) : NULL;
}

/* takes what the rule wants from @pile; the stacks taken */
static guint
take_from(
	LfBot     *self,
	LfBotPile *pile
){
	g_autoptr(GArray) wanted = NULL;
	LfBotLootRule rule;
	guint taken;
	guint i;

	rule = effective_loot_rule(self);
	wanted = g_array_new(FALSE, FALSE, sizeof(guint64));
	for (i = 0; i < lf_bot_pile_get_count(pile); i++) {
		guint64 id;
		gint value;
		gboolean currency;

		id = lf_bot_pile_get_item(pile, i, &value, &currency);
		if (loot_wanted(rule, value, currency))
			g_array_append_val(wanted, id);
	}
	taken = 0;
	for (i = 0; i < wanted->len; i++) {
		if (lf_actor_take_from_pile(self->actor, pile, g_array_index(wanted, guint64, i)))
			taken++;
	}
	return taken;
}

/* the bot's place beside the leader */
static void
follow_slot(
	LfBot        *self,
	LfActor      *leader,
	const gfloat *leader_feet,
	gfloat       *out
){
	gfloat yaw;
	gfloat fx;
	gfloat fz;
	gfloat ahead;
	gfloat side;

	yaw = leader_yaw(leader) * (gfloat)G_PI / 180.0f;
	fx = sinf(yaw);
	fz = cosf(yaw);
	switch (self->role) {
	case LF_BOT_ROLE_TANK:
		ahead = SLOT_TANK_AHEAD;
		side = 0.0f;
		break;
	case LF_BOT_ROLE_HEALER:
		ahead = SLOT_HEALER_BEHIND;
		side = 0.0f;
		break;
	case LF_BOT_ROLE_DAMAGE:
	default:
		ahead = SLOT_DAMAGE_BEHIND;
		side = (self->id % 2u) == 0 ? SLOT_SIDE : -SLOT_SIDE;
		break;
	}
	/* several of one role spread out */
	side += (gfloat)((self->id / 2u) % 3u) * 0.75f * (side >= 0.0f ? 1.0f : -1.0f);
	/* right of the facing is (fz, -fx) */
	out[0] = leader_feet[0] + fx * ahead + fz * side;
	out[1] = leader_feet[1];
	out[2] = leader_feet[2] + fz * ahead - fx * side;
}

/* =========================================================================
 * The think
 * ========================================================================= */

/* flee or drink: TRUE when the think is spent */
static gboolean
think_flee(
	LfBot        *self,
	GPtrArray    *noticed,
	const gfloat *feet,
	const gfloat *leader_feet
){
	LfEntity *threat;
	gfloat threat_distance;
	gfloat threat_feet[3];
	gfloat point[3];
	gdouble fraction;
	gdouble threshold;

	fraction = lf_actor_get_health_fraction(self->actor);
	threshold = lf_bot_get_flee_threshold(self);
	/* a flight goes on until a margin above the threshold */
	if (self->behaviour == LF_BOT_BEHAVIOUR_FLEE)
		threshold += 0.15;
	if (fraction >= threshold)
		return FALSE;
	threat = nearest(noticed, feet, &threat_distance);
	if (threat == NULL || threat_distance > THREAT_RADIUS)
		return FALSE;

	/* --- a healing potion first --- */
	if (self->clock >= self->potion_ready) {
		g_autoptr(GError) error = NULL;
		LfItem *potion;

		potion = lf_actor_find_healing_potion(self->actor);
		if (potion != NULL) {
			self->potion_ready = self->clock + POTION_SECONDS;
			if (lf_actor_drink_potion(self->actor, potion, &error)) {
				self->heals++;
				set_target(self, NULL);
				set_behaviour(self, LF_BOT_BEHAVIOUR_HEAL);
				return TRUE;
			}
			g_debug("bot %u: no drink: %s", self->id, error->message);
		}
	}

	/* --- run: towards a leader farther from the foe, else straight away --- */
	lf_entity_get_position(threat, threat_feet);
	if (leader_feet != NULL && flat_distance(leader_feet, threat_feet) > threat_distance + 2.0f &&
	    flat_distance(leader_feet, feet) > 2.0f)
		memcpy(point, leader_feet, sizeof(point));
	else
		point_away(feet, threat_feet, RETREAT_DISTANCE, point);
	set_target(self, NULL);
	lf_actor_engage(self->actor, NULL, 0.0f);
	walk(self, point, 0.75f, TRUE);
	if (self->behaviour != LF_BOT_BEHAVIOUR_FLEE)
		lf_bot_chat(self, LF_BOT_CHAT_REASON_FLEE, FALSE);
	set_behaviour(self, LF_BOT_BEHAVIOUR_FLEE);
	return TRUE;
}

/* the healer's turn: TRUE when the think is spent */
static gboolean
think_heal(LfBot *self)
{
	g_autoptr(GError) error = NULL;
	LfActor *member;
	LfEntity *body;
	LfEntity *patient;
	gfloat feet[3];
	gfloat patient_feet[3];
	gint cost;
	gint healed;

	if (self->role != LF_BOT_ROLE_HEALER)
		return FALSE;
	member = wounded_member(self);
	body = my_body(self);
	if (member == NULL || body == NULL)
		return FALSE;
	patient = lf_actor_get_entity(member);
	cost = lf_actor_get_heal_cost(self->actor);
	if (cost < 0 || lf_entity_get_magicka(body) < cost) {
		/* out of spell points: a potion for itself, else fight on */
		if (member == self->actor && self->clock >= self->potion_ready) {
			LfItem *potion;

			potion = lf_actor_find_healing_potion(self->actor);
			self->potion_ready = self->clock + POTION_SECONDS;
			if (potion != NULL && lf_actor_drink_potion(self->actor, potion, NULL)) {
				self->heals++;
				set_behaviour(self, LF_BOT_BEHAVIOUR_HEAL);
				return TRUE;
			}
		}
		return FALSE;
	}
	set_target(self, patient);
	lf_entity_get_position(body, feet);
	lf_entity_get_position(patient, patient_feet);
	set_behaviour(self, LF_BOT_BEHAVIOUR_HEAL);
	if (flat_distance(feet, patient_feet) > LF_ACTOR_HEAL_RANGE * 0.9f) {
		lf_actor_engage(self->actor, NULL, 0.0f);
		walk(self, patient_feet, LF_ACTOR_HEAL_RANGE * 0.5f, TRUE);
		return TRUE;
	}
	walk(self, NULL, 0.0f, FALSE);
	if (self->clock < self->heal_ready)
		return TRUE;
	healed = lf_actor_cast_heal(self->actor, patient, &error);
	if (healed < 0) {
		g_debug("bot %u: no heal: %s", self->id, error->message);
		return FALSE;
	}
	self->heals++;
	self->heal_ready = self->clock + HEAL_SECONDS + self->skill.reaction;
	lf_bot_chat(self, LF_BOT_CHAT_REASON_HEAL, FALSE);
	return TRUE;
}

/* the fight: TRUE when there is a target */
static gboolean
think_fight(
	LfBot        *self,
	GPtrArray    *noticed,
	const gfloat *feet,
	const gfloat *leader_feet
){
	g_autoptr(GPtrArray) allowed = NULL;
	LfEntity *target;
	gfloat target_feet[3];
	gfloat point[3];
	gfloat distance;

	allowed = allowed_foes(self, noticed, feet, leader_feet);
	target = choose_target(self, allowed, feet, leader_feet);
	if (target == NULL)
		return FALSE;
	if (target != self->target)
		lf_bot_chat(self, LF_BOT_CHAT_REASON_ENGAGE, FALSE);
	set_target(self, target);
	set_behaviour(self, LF_BOT_BEHAVIOUR_FIGHT);
	lf_actor_engage(self->actor, target, self->skill.aim_error);

	/* --- the tank holds the foe's attention --- */
	if (self->role == LF_BOT_ROLE_TANK && foe_target(self, target) != my_body(self) &&
	    self->clock >= self->taunt_ready) {
		self->taunt_ready = self->clock + TAUNT_SECONDS;
		if (lf_actor_taunt(self->actor, target)) {
			self->taunts++;
			lf_bot_chat(self, LF_BOT_CHAT_REASON_TAUNT, FALSE);
		}
	}

	/* --- where to stand --- */
	lf_entity_get_position(target, target_feet);
	distance = flat_distance(feet, target_feet);
	if (self->role != LF_BOT_ROLE_TANK &&
	    ((is_ranged(self) && distance < KITE_DISTANCE) ||
	     (self->role == LF_BOT_ROLE_HEALER && distance < HEALER_BACK_DISTANCE))) {
		point_away(feet, target_feet, RETREAT_DISTANCE, point);
		walk(self, point, 0.75f, TRUE);
	} else if (lf_actor_closes_in(self->actor)) {
		walk(self, NULL, 0.0f, FALSE);
	} else {
		walk(self, target_feet, LF_MELEE_REACH * 0.7f, TRUE);
	}
	return TRUE;
}

/* rest, return or follow when nothing is fought */
static void
think_calm(
	LfBot        *self,
	GPtrArray    *noticed,
	const gfloat *feet,
	const gfloat *leader_feet
){
	g_autoptr(LfBotPile) pile = NULL;
	LfActor *leader;
	LfEntity *body;
	gfloat threat_distance;
	gfloat slot[3];
	gdouble fraction;
	gdouble rest_at;

	lf_actor_engage(self->actor, NULL, 0.0f);
	set_target(self, NULL);
	body = my_body(self);
	nearest(noticed, feet, &threat_distance);

	/* --- loot, when nothing is near --- */
	if (threat_distance > THREAT_RADIUS && self->command != LF_BOT_COMMAND_HOLD &&
	    self->command != LF_BOT_COMMAND_RETURN) {
		pile = pile_to_loot(self, feet, leader_feet);
		if (pile != NULL) {
			gfloat position[3];

			lf_bot_pile_get_position(pile, position);
			set_behaviour(self, LF_BOT_BEHAVIOUR_LOOT);
			if (flat_distance(position, feet) > LOOT_REACH) {
				walk(self, position, LOOT_REACH * 0.7f, FALSE);
			} else {
				guint taken;

				walk(self, NULL, 0.0f, FALSE);
				taken = take_from(self, pile);
				self->looted += taken;
				if (taken > 0)
					lf_bot_chat(self, LF_BOT_CHAT_REASON_LOOT, FALSE);
			}
			return;
		}
	}

	/* --- rest --- */
	fraction = lf_actor_get_health_fraction(self->actor);
	rest_at = is_cautious(self) ? REST_HEALTH_CAUTIOUS : REST_HEALTH;
	if (threat_distance > THREAT_RADIUS && self->command != LF_BOT_COMMAND_RETURN && body != NULL &&
	    (fraction < rest_at || self->command == LF_BOT_COMMAND_REST ||
	     (self->role == LF_BOT_ROLE_HEALER && lf_entity_get_max_magicka(body) > 0 &&
	      (gdouble)lf_entity_get_magicka(body) / (gdouble)lf_entity_get_max_magicka(body) < REST_MAGICKA)) &&
	    (fraction < 0.999 || lf_entity_get_magicka(body) < lf_entity_get_max_magicka(body))) {
		walk(self, NULL, 0.0f, FALSE);
		set_behaviour(self, LF_BOT_BEHAVIOUR_REST);
		return;
	}

	/* --- return to town --- */
	if (self->command == LF_BOT_COMMAND_RETURN && LF_IS_PLAYER_ACTOR(self->actor)) {
		set_behaviour(self, LF_BOT_BEHAVIOUR_RETURN);
		if (!self->returning) {
			g_autoptr(GError) error = NULL;
			LfSession *session;

			session = lf_actor_get_session(self->actor);
			self->returning = TRUE;
			if (session == NULL || !lf_agent_exit(lf_agent_ensure_for_session(session), TRUE, &error))
				g_debug("bot %u: no way back: %s", self->id, error != NULL ? error->message : "no session");
		}
		return;
	}

	/* --- hold, or follow the leader --- */
	if (self->command == LF_BOT_COMMAND_HOLD || self->command == LF_BOT_COMMAND_REST) {
		if (self->has_hold && hold_distance(feet, self->hold_point) > 1.0f) {
			walk(self, self->hold_point, 0.75f, FALSE);
			set_behaviour(self, LF_BOT_BEHAVIOUR_FOLLOW);
		} else {
			walk(self, NULL, 0.0f, FALSE);
			set_behaviour(self, LF_BOT_BEHAVIOUR_IDLE);
		}
		return;
	}
	leader = other_leader(self);
	if (leader == NULL || leader_feet == NULL || !lf_actor_is_alive(leader)) {
		walk(self, NULL, 0.0f, FALSE);
		set_behaviour(self, LF_BOT_BEHAVIOUR_IDLE);
		return;
	}
	follow_slot(self, leader, leader_feet, slot);
	if (flat_distance(feet, slot) > FOLLOW_SLACK) {
		walk(self, slot, 1.0f, flat_distance(feet, slot) > FOLLOW_RUN);
		set_behaviour(self, self->command == LF_BOT_COMMAND_RETURN ? LF_BOT_BEHAVIOUR_RETURN :
		              LF_BOT_BEHAVIOUR_FOLLOW);
	} else {
		walk(self, NULL, 0.0f, FALSE);
		set_behaviour(self, self->command == LF_BOT_COMMAND_RETURN ? LF_BOT_BEHAVIOUR_RETURN :
		              LF_BOT_BEHAVIOUR_IDLE);
	}
}

void
lf_bot_think(LfBot *self)
{
	g_autoptr(LfBot) hold = NULL;
	g_autoptr(GPtrArray) noticed = NULL;
	LfActor *leader;
	gfloat feet[3];
	gfloat leader_feet[3];
	gboolean have_leader;

	g_return_if_fail(LF_IS_BOT(self));

	hold = (LfBot *)g_object_ref(self);
	self->thinks++;
	self->last_think = self->clock;
	self->thought = TRUE;

	/* --- a dead body does nothing --- */
	if (!lf_actor_is_alive(self->actor)) {
		set_target(self, NULL);
		self->has_destination = FALSE;
		set_behaviour(self, LF_BOT_BEHAVIOUR_DEAD);
		return;
	}

	/* --- the fight's last target died --- */
	if (self->target != NULL && lf_entity_is_dead(self->target)) {
		if (self->behaviour == LF_BOT_BEHAVIOUR_FIGHT) {
			self->kills++;
			lf_bot_chat(self, LF_BOT_CHAT_REASON_KILL, FALSE);
		}
		set_target(self, NULL);
	}

	lf_actor_get_position(self->actor, feet);
	leader = other_leader(self);
	have_leader = leader != NULL && lf_actor_get_position(leader, leader_feet);
	noticed = perceive(self, feet, have_leader ? leader_feet : NULL);

	/* --- hurt: say so once, until healed --- */
	if (lf_actor_get_health_fraction(self->actor) < lf_bot_get_heal_threshold(self)) {
		if (!self->hurt_said)
			lf_bot_chat(self, LF_BOT_CHAT_REASON_HURT, FALSE);
		self->hurt_said = TRUE;
	} else {
		self->hurt_said = FALSE;
	}

	if (think_flee(self, noticed, feet, have_leader ? leader_feet : NULL))
		return;
	if (think_heal(self))
		return;
	if (think_fight(self, noticed, feet, have_leader ? leader_feet : NULL))
		return;
	think_calm(self, noticed, feet, have_leader ? leader_feet : NULL);
}

/* =========================================================================
 * The step
 * ========================================================================= */

void
lf_bot_step(
	LfBot   *self,
	gdouble  delta
){
	LfEntity *body;

	g_return_if_fail(LF_IS_BOT(self));

	if (!isfinite(delta) || delta <= 0.0)
		return;
	self->clock += delta;
	lf_actor_tick(self->actor, delta);

	/* --- a resting companion body recovers (the player rests the game's way) --- */
	body = my_body(self);
	if (self->behaviour == LF_BOT_BEHAVIOUR_REST && body != NULL && !LF_IS_PLAYER(body) &&
	    !lf_entity_is_dead(body) && !lf_actor_rests_itself(self->actor)) {
		gint whole;

		self->rest_health += (gdouble)lf_entity_get_max_health(body) * REST_HEALTH_RATE * delta;
		self->rest_magicka += (gdouble)lf_entity_get_max_magicka(body) * REST_MAGICKA_RATE * delta;
		whole = (gint)self->rest_health;
		if (whole > 0) {
			self->rest_health -= (gdouble)whole;
			lf_entity_set_health(body, MIN(lf_entity_get_health(body) + whole, lf_entity_get_max_health(body)));
		}
		whole = (gint)self->rest_magicka;
		if (whole > 0) {
			self->rest_magicka -= (gdouble)whole;
			lf_entity_set_magicka(body, MIN(lf_entity_get_magicka(body) + whole,
			                                lf_entity_get_max_magicka(body)));
		}
	}
}

gboolean
lf_bot_wants_think(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), FALSE);

	return !self->thought || self->clock - self->last_think >= LF_BOT_THINK_SECONDS - 1e-9;
}

/* =========================================================================
 * Chat
 * ========================================================================= */

gboolean
lf_bot_chat(
	LfBot           *self,
	LfBotChatReason  reason,
	gboolean         force
){
	LfSession *session;
	LfHookBus *hooks;
	const gchar *line;
	gboolean chatty;
	gboolean consumed;

	g_return_val_if_fail(LF_IS_BOT(self), FALSE);

	if ((guint)reason >= G_N_ELEMENTS(chat_lines))
		return FALSE;
	chatty = (self->personality & LF_BOT_PERSONALITY_CHATTY) != 0;
	if (!force && !chatty && reason != LF_BOT_CHAT_REASON_FLEE)
		return FALSE;
	if (!force && self->clock < self->chat_ready)
		return FALSE;
	line = chat_lines[reason].lines[lf_random_range(self->random, 0, (gint)chat_lines[reason].count)];
	/* forced lines (greetings, commands) do not start the pause */
	if (!force)
		self->chat_ready = self->clock + CHAT_SECONDS;
	self->lines++;

	/* --- a mod may speak instead --- */
	consumed = FALSE;
	session = lf_actor_get_session(self->actor);
	hooks = session != NULL ? lf_session_get_hooks(session) : NULL;
	if (hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_BOT_CHAT);
		lf_hook_event_set_int(event, "bot", (gint64)self->id);
		lf_hook_event_set_string(event, "name", lf_actor_get_name(self->actor));
		lf_hook_event_set_string(event, "reason", lf_enum_to_nick(LF_TYPE_BOT_CHAT_REASON, (gint)reason));
		lf_hook_event_set_string(event, "line", line);
		lf_hook_event_set_subject(event, self);
		consumed = lf_hook_bus_emit(hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_CHAT], 0, (gint)reason, line);
	if (!consumed)
		lf_actor_say(self->actor, line);
	return TRUE;
}

/* =========================================================================
 * GObject
 * ========================================================================= */

static void
lf_bot_dispose(GObject *object)
{
	LfBot *self;

	self = LF_BOT(object);
	g_clear_object(&self->target);
	g_clear_object(&self->party);
	g_clear_object(&self->actor);
	G_OBJECT_CLASS(lf_bot_parent_class)->dispose(object);
}

static void
lf_bot_finalize(GObject *object)
{
	LfBot *self;

	self = LF_BOT(object);
	g_hash_table_unref(self->seen);
	g_clear_object(&self->random);
	G_OBJECT_CLASS(lf_bot_parent_class)->finalize(object);
}

static void
lf_bot_class_init(LfBotClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_bot_dispose;
	object_class->finalize = lf_bot_finalize;

	/**
	 * LfBot::behaviour-changed:
	 * @self: the bot
	 * @behaviour: the new #LfBotBehaviour
	 * @previous: the one before
	 */
	signals[SIGNAL_BEHAVIOUR_CHANGED] = g_signal_new("behaviour-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);

	/**
	 * LfBot::chat:
	 * @self: the bot
	 * @reason: the #LfBotChatReason
	 * @line: the line
	 */
	signals[SIGNAL_CHAT] = g_signal_new("chat", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
		NULL, NULL, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_STRING);
}

static void
lf_bot_init(LfBot *self)
{
	self->seen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->difficulty = LF_BOT_DIFFICULTY_NORMAL;
	lf_bot_difficulty_get_skill(LF_BOT_DIFFICULTY_NORMAL, &self->skill);
	self->command = LF_BOT_COMMAND_FOLLOW;
	self->loot_rule = LF_BOT_LOOT_RULE_VALUABLES;
	self->behaviour = LF_BOT_BEHAVIOUR_IDLE;
}

LfBot *
lf_bot_new(
	LfActor    *actor,
	LfBotParty *party,
	LfBotRole   role,
	guint64     seed
){
	LfBot *self;

	g_return_val_if_fail(LF_IS_ACTOR(actor), NULL);
	g_return_val_if_fail(party == NULL || LF_IS_BOT_PARTY(party), NULL);

	self = (LfBot *)g_object_new(LF_TYPE_BOT, NULL);
	self->actor = (LfActor *)g_object_ref(actor);
	self->party = party != NULL ? (LfBotParty *)g_object_ref(party) : NULL;
	self->role = role;
	self->random = lf_random_new(seed);
	return self;
}

/* =========================================================================
 * Accessors
 * ========================================================================= */

LfActor *
lf_bot_get_actor(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), NULL);
	return self->actor;
}

LfBotParty *
lf_bot_get_party(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), NULL);
	return self->party;
}

void
lf_bot_set_party(
	LfBot      *self,
	LfBotParty *party
){
	g_return_if_fail(LF_IS_BOT(self));
	g_return_if_fail(party == NULL || LF_IS_BOT_PARTY(party));
	g_set_object(&self->party, party);
}

guint
lf_bot_get_id(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0);
	return self->id;
}

void
lf_bot_set_id(
	LfBot *self,
	guint  id
){
	g_return_if_fail(LF_IS_BOT(self));
	self->id = id;
}

LfBotRole
lf_bot_get_role(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), LF_BOT_ROLE_DAMAGE);
	return self->role;
}

void
lf_bot_set_role(
	LfBot     *self,
	LfBotRole  role
){
	g_return_if_fail(LF_IS_BOT(self));
	self->role = role;
	self->retarget_at = 0.0;
}

LfBotDifficulty
lf_bot_get_difficulty(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), LF_BOT_DIFFICULTY_NORMAL);
	return self->difficulty;
}

void
lf_bot_set_difficulty(
	LfBot           *self,
	LfBotDifficulty  difficulty
){
	g_return_if_fail(LF_IS_BOT(self));
	self->difficulty = difficulty;
	lf_bot_difficulty_get_skill(difficulty, &self->skill);
}

void
lf_bot_get_skill(
	LfBot      *self,
	LfBotSkill *out_skill
){
	g_return_if_fail(LF_IS_BOT(self));
	g_return_if_fail(out_skill != NULL);
	*out_skill = self->skill;
}

void
lf_bot_set_skill(
	LfBot            *self,
	const LfBotSkill *skill
){
	g_return_if_fail(LF_IS_BOT(self));
	g_return_if_fail(skill != NULL);

	self->skill.reaction = isfinite(skill->reaction) ? CLAMP(skill->reaction, 0.0, 5.0) : 0.5;
	self->skill.aim_error = isfinite(skill->aim_error) ? CLAMP(skill->aim_error, 0.0f, 90.0f) : 0.0f;
	self->skill.decision = isfinite(skill->decision) ? CLAMP(skill->decision, 0.0, 1.0) : 1.0;
}

LfBotPersonality
lf_bot_get_personality(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), LF_BOT_PERSONALITY_NONE);
	return self->personality;
}

void
lf_bot_set_personality(
	LfBot            *self,
	LfBotPersonality  personality
){
	g_return_if_fail(LF_IS_BOT(self));
	self->personality = personality & (LF_BOT_PERSONALITY_AGGRESSIVE | LF_BOT_PERSONALITY_CAUTIOUS |
	                                   LF_BOT_PERSONALITY_LOOT_GREEDY | LF_BOT_PERSONALITY_CHATTY);
}

LfBotCommand
lf_bot_get_command(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), LF_BOT_COMMAND_FOLLOW);
	return self->command;
}

void
lf_bot_set_command(
	LfBot        *self,
	LfBotCommand  command
){
	g_return_if_fail(LF_IS_BOT(self));

	self->command = command;
	self->has_hold = FALSE;
	self->returning = FALSE;
	self->retarget_at = 0.0;
	if (command == LF_BOT_COMMAND_HOLD || command == LF_BOT_COMMAND_REST)
		self->has_hold = lf_actor_get_position(self->actor, self->hold_point);
}

void
lf_bot_set_hold_point(
	LfBot        *self,
	const gfloat *point
){
	g_return_if_fail(LF_IS_BOT(self));

	self->has_hold = point != NULL;
	if (point != NULL)
		memcpy(self->hold_point, point, sizeof(self->hold_point));
}

LfBotLootRule
lf_bot_get_loot_rule(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), LF_BOT_LOOT_RULE_NONE);
	return self->loot_rule;
}

void
lf_bot_set_loot_rule(
	LfBot         *self,
	LfBotLootRule  rule
){
	g_return_if_fail(LF_IS_BOT(self));
	self->loot_rule = rule;
}

gdouble
lf_bot_get_flee_threshold(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0.0);

	if (is_cautious(self))
		return 0.4;
	if (is_aggressive(self))
		return 0.12;
	return 0.25;
}

gdouble
lf_bot_get_heal_threshold(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0.0);

	if (is_cautious(self))
		return 0.75;
	if (is_aggressive(self))
		return 0.5;
	return 0.6;
}

LfBotBehaviour
lf_bot_get_behaviour(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), LF_BOT_BEHAVIOUR_IDLE);
	return self->behaviour;
}

LfEntity *
lf_bot_get_target(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), NULL);
	return self->target;
}

gboolean
lf_bot_get_destination(
	LfBot  *self,
	gfloat *out_point
){
	g_return_val_if_fail(LF_IS_BOT(self), FALSE);

	if (self->has_destination && out_point != NULL)
		memcpy(out_point, self->destination, sizeof(self->destination));
	return self->has_destination;
}

gboolean
lf_bot_has_noticed(
	LfBot    *self,
	LfEntity *foe
){
	gint64 load_id;
	gdouble *first;

	g_return_val_if_fail(LF_IS_BOT(self), FALSE);

	if (foe == NULL)
		return FALSE;
	load_id = (gint64)lf_entity_get_load_id(foe);
	first = (gdouble *)g_hash_table_lookup(self->seen, &load_id);
	return first != NULL && self->clock - *first >= self->skill.reaction - 1e-9;
}

gdouble
lf_bot_get_time(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0.0);
	return self->clock;
}

guint
lf_bot_get_kills(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0);
	return self->kills;
}

guint
lf_bot_get_heals(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0);
	return self->heals;
}

guint
lf_bot_get_taunts(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0);
	return self->taunts;
}

guint
lf_bot_get_looted(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0);
	return self->looted;
}

guint
lf_bot_get_lines(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0);
	return self->lines;
}

guint
lf_bot_get_thinks(LfBot *self)
{
	g_return_val_if_fail(LF_IS_BOT(self), 0);
	return self->thinks;
}
