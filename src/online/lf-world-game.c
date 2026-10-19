/*
 * lf-world-game.c - the game's side of the shared world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  What the player's game does with the server's world:
 *
 *   clock     the realm clock becomes the session's world time (and its
 *             time scale): every player sees the same sky; the day's
 *             climate weathers are rolled from the realm (its name and
 *             the day), so every player of the realm sees the same
 *             weather in the same climate;
 *   defer     inside a server-run room (the server publishes foes, doors
 *             or loot there) the session's own foes and containers leave;
 *             a puppet (an LfEnemy of the server's mobile id, not
 *             hostile) stands where each server foe is; the damage hook
 *             cancels every local blow between the player and a puppet
 *             and sends the player's to the server instead; local doors
 *             follow the server's, and a door the player works is sent
 *             to the server;
 *   vitals    the server's hits, deaths, respawns and healing set the
 *             player's health (the server decides death: the local
 *             player never dies of a server foe);
 *   items     granted items and gold join the inventory;
 *   rest      online, asking to rest never skips time: the rest-start
 *             hook is denied and the server heals over real time;
 *   travel    online, a fast journey never skips the realm's time
 *             either: the travel-request hook is denied, the server
 *             makes the player wait in real time, and when it says
 *             "arrived" the journey runs here (the same plan, the
 *             player's own gold) and the session's clock is set back to
 *             the realm's; a group leader's journey takes the members
 *             near along (U19.1 party travel: they are told
 *             "travelling" with the leader's name and arrive with the
 *             leader);
 *   cloud     /cloud lists, stores, fetches and deletes whole save files
 *             on the realm; a fetched save becomes a new local slot,
 *             never overwriting one;
 *   commands  /realm, /renown, /inspect, /loot, /take, /mail, /equip,
 *             /unequip, /cloud.
 *
 * The player's own movement stays predicted by the client (M16).
 */

#include "librefall.h"
#include "online/lf-world-game-private.h"
#include "online/lf-party-game-private.h"
#include "save/lf-save-file-private.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* a local door is the server's when it stands this near */
#define DOOR_MATCH (0.75f)

/* the load ids of the realm's containers in the loot system */
#define PROXY_LOAD_ID_BASE (G_GUINT64_CONSTANT(0xFFFD000000000000))

/* how near a realm container is looked into (below the server's reach) */
#define PROXY_REACH (2.9)

/* how far a bash reaches a door in front of the player */
#define BASH_REACH (2.5)

struct _LfWorldGame {
	LfOnlineClient *client;      /* weak */
	LfOnlineWorld  *world;       /* the client's */
	LfSession      *session;     /* weak */
	LfHookBus      *hooks;
	gulong          damage_id;
	gulong          arrow_id;    /* U17.5: arrow-landed */
	gulong          spell_id;    /* U17.5: spell-hit */
	gulong          cast_id;     /* M17 integration: spell-cast at a member */
	gulong          rest_id;
	gulong          door_id;
	gulong          event_id;
	gulong          granted_id;
	gulong          clock_id;
	gulong          changed_id;
	gulong          cloud_id;
	gulong          travel_id;
	gulong          journey_id;
	gulong          activate_id;
	gulong          take_id;     /* on the loot system */
	gulong          miss_id;     /* on the melee */
	LfLootSystem   *loot;        /* weak: the session's */
	LfMelee        *melee;       /* weak: the session's */
	GHashTable     *proxies;     /* guint64* entity -> LfContainer* (ref): the realm's loot */
	GHashTable     *proxy_items; /* GUINT64 item uid -> GUINT64 realm item id (0: gold) */
	guint64         looked_into; /* the realm container last opened */
	gint64          looked_at_us;
	gboolean        weather_dirty;
	GHashTable     *puppets;     /* guint64* entity -> LfEnemy* (the manager owns it) */
	GHashTable     *echoes;      /* load ids of doors the server's state turned */
	gchar          *cleared;     /* the room whose containers left */
	gboolean        deferring;
	gboolean        clock_dirty;
	gboolean        commands;
	/* the journey the realm makes the player wait for */
	gboolean        travelling;
	gboolean        granted;     /* running the journey the realm allowed */
	gint            travel_x;
	gint            travel_y;
	LfTravelOptions travel_options;
	gchar          *last_download;
};

static LfSession *
current_session(LfWorldGame *self)
{
	return self->session;
}

static void
post(
	LfWorldGame *self,
	const gchar *line
){
	if (self->session != NULL && line != NULL)
		lf_session_post_message_for(self->session, line, 4.0);
}

static void fill_proxy(LfWorldGame *self);
static void drop_proxies(LfWorldGame *self);

static LfEntity *
player_entity(LfWorldGame *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/* the server governs health: set it, never killing the local player */
static void
set_health(
	LfWorldGame *self,
	gint         health
){
	LfEntity *player;

	player = player_entity(self);
	if (player == NULL)
		return;
	health = CLAMP(health, 1, MAX(lf_entity_get_max_health(player), 1));
	lf_entity_set_health(player, health);
}

/* ------------------------------------------------------------------ */
/* Server messages                                                    */

/*
 * The realm decided the journey (its plan, price and any ambush): the
 * game makes exactly that journey, paying the realm's price, and its
 * clock is set back to the realm's.
 */
static void
on_journey(
	LfOnlineWorld *world,
	guint64        planned,
	guint64        arrival,
	const gchar   *name,
	guint          minutes,
	guint          gold,
	gboolean       interrupted,
	gpointer       user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	LfWorldGame *self;
	LfTravelResult decided;
	LfTravelPlan plan;
	LfTravel *travel;

	(void)world;
	self = (LfWorldGame *)user_data;
	if (!self->travelling || self->session == NULL ||
	    lf_world_travel_target_get_x(planned) != self->travel_x ||
	    lf_world_travel_target_get_y(planned) != self->travel_y)
		return;
	self->travelling = FALSE;
	travel = lf_travel_get_for_session(self->session);
	if (travel == NULL)
		return;
	memset(&decided, 0, sizeof(decided));
	decided.to_x = lf_world_travel_target_get_x(arrival);
	decided.to_y = lf_world_travel_target_get_y(arrival);
	decided.minutes = (gint)minutes;
	decided.gold_paid = (gint)gold;
	decided.interrupted = interrupted;
	decided.side = -1;
	self->granted = TRUE;
	if (!lf_travel_plan(travel, self->session, self->travel_x, self->travel_y,
	                    &self->travel_options, &plan, &error) ||
	    !lf_travel_execute_decided(travel, self->session, &plan, &decided, NULL, &error))
		line = g_strdup_printf(LF_TR("You cannot reach %s: %s"), name, error->message);
	self->granted = FALSE;
	/* the journey moved the session's clock: the realm's time is the time */
	self->clock_dirty = TRUE;
	post(self, line);
}

static void
on_event(
	LfOnlineWorld *world,
	gint           kind,
	guint64        entity,
	const gchar   *name,
	const gchar   *text,
	gint           number,
	gpointer       user_data
){
	LfWorldGame *self;
	g_autofree gchar *line = NULL;
	LfEntity *player;

	(void)world;
	self = (LfWorldGame *)user_data;
	player = player_entity(self);
	switch ((LfWorldEventKind)kind) {
	case LF_WORLD_EVENT_HIT:
		if (player != NULL)
			set_health(self, lf_entity_get_health(player) - number);
		/* U17.5: "arrow" and "spell" hits name what struck */
		if (g_strcmp0(text, "arrow") == 0)
			line = g_strdup_printf(LF_TR("%s's arrow hits you for %d."), name, number);
		else if (g_strcmp0(text, "spell") == 0)
			line = g_strdup_printf(LF_TR("%s's spell hurts you for %d."), name, number);
		else
			line = g_strdup_printf(LF_TR("%s hits you for %d."), name, number);
		break;
	case LF_WORLD_EVENT_SHOT:
		/* U17.5: an arrow flew (yours: the arrows left; a foe's: look out) */
		line = g_strcmp0(text, "incoming") == 0
		       ? g_strdup_printf(LF_TR("%s looses an arrow at you."), name)
		       : (number == 0 ? g_strdup(LF_TR("That was your last arrow.")) : NULL);
		break;
	case LF_WORLD_EVENT_SPELL:
		/* U17.5: a spell reached its target (number: the health it took) */
		if (entity != 0 && g_strcmp0(text, "resisted") == 0)
			line = g_strdup(LF_TR("The spell is resisted."));
		else if (g_strcmp0(text, "missed") == 0)
			line = g_strdup(LF_TR("The spell misses."));
		break;
	case LF_WORLD_EVENT_DAMAGED:
		line = g_strcmp0(text, "dead") == 0 ? g_strdup_printf(LF_TR("You slay %s."), name) : NULL;
		break;
	case LF_WORLD_EVENT_KILLED:
		line = g_strdup_printf(LF_TR("%s falls to %s."), text, name);
		break;
	case LF_WORLD_EVENT_DIED:
		set_health(self, 1);
		line = number > 0
		       ? g_strdup_printf(LF_TR("%s has slain you; you lose %d gold. You will stand again "
		                               "shortly."), name, number)
		       : g_strdup_printf(LF_TR("%s has slain you. You will stand again shortly."), name);
		if (player != NULL && number > 0)
			lf_entity_set_gold(player, MAX(lf_entity_get_gold(player) - number, 0));
		break;
	case LF_WORLD_EVENT_RESPAWNED:
	case LF_WORLD_EVENT_HEALED:
		set_health(self, number);
		if (kind == LF_WORLD_EVENT_RESPAWNED)
			line = g_strdup(LF_TR("You stand again."));
		break;
	case LF_WORLD_EVENT_RESTING:
		line = g_strdup(number != 0 ? LF_TR("You rest. The realm's time goes on.")
		                            : LF_TR("You stop resting."));
		break;
	case LF_WORLD_EVENT_TAKEN:
		line = g_strdup_printf(LF_TR("%s takes %s."), name, text);
		break;
	case LF_WORLD_EVENT_RENOWN:
		line = g_strdup_printf(LF_TR("Your renown is now %d."), number);
		break;
	case LF_WORLD_EVENT_MAIL:
		line = g_strdup_printf(LF_TR("A letter from %s: %s"), name, text);
		break;
	case LF_WORLD_EVENT_SCHEDULED:
		line = g_strdup_printf(LF_TR("The realm stirs: %s."), name);
		break;
	case LF_WORLD_EVENT_REFUSED:
		line = g_strdup(text);
		break;
	case LF_WORLD_EVENT_IMPORTED:
		line = g_strdup_printf(LF_TR("%s is now your realm character (%d items)."), name, number);
		break;
	case LF_WORLD_EVENT_SENT:
		line = g_strdup_printf(LF_TR("Your letter to %s is on its way."), name);
		break;
	case LF_WORLD_EVENT_TRAVELLING:
		if (number > 0 && text != NULL && text[0] != '\0') {
			/* U19.1 party travel: the leader's journey is this player's too */
			self->travelling = TRUE;
			self->travel_x = lf_world_travel_target_get_x(entity);
			self->travel_y = lf_world_travel_target_get_y(entity);
			lf_travel_options_init(&self->travel_options);
			line = g_strdup_printf(LF_TR("%s takes the party to %s; the journey takes %d seconds "
			                             "(stay near; moving leaves the party's journey)."), text, name,
			                       number);
		} else if (number > 0) {
			line = g_strdup_printf(LF_TR("You set out for %s; the journey takes %d seconds "
			                             "(the realm's time does not skip)."), name, number);
		} else {
			self->travelling = FALSE;
			line = g_strdup_printf(LF_TR("Your journey is off (%s)."), text);
		}
		break;
	case LF_WORLD_EVENT_ARRIVED:
		line = g_strcmp0(text, "interrupted") == 0
		       ? g_strdup_printf(LF_TR("Your journey to %s is cut short."), name)
		       : g_strdup_printf(LF_TR("You reach %s."), name);
		break;
	case LF_WORLD_EVENT_DEPARTED:
		line = g_strdup_printf(LF_TR("%s sets out for %s."), name, text);
		break;
	case LF_WORLD_EVENT_CLOUD:
		line = g_strcmp0(text, "deleted") == 0
		       ? g_strdup_printf(LF_TR("Cloud save %s deleted."), name)
		       : g_strdup_printf(LF_TR("Cloud save %s stored on the realm."), name);
		break;
	case LF_WORLD_EVENT_MISSED:
	case LF_WORLD_EVENT_DOOR:
	default:
		break;
	}
	post(self, line);
}

static void
on_granted(
	LfOnlineWorld *world,
	guint64        item,
	const gchar   *name,
	gint           tier,
	guint          value,
	GBytes        *state,
	gpointer       user_data
){
	LfWorldGame *self;
	LfSession *session;
	LfEntity *player;
	g_autofree gchar *line = NULL;

	(void)world;
	(void)tier;
	self = (LfWorldGame *)user_data;
	session = current_session(self);
	player = player_entity(self);
	if (session == NULL || player == NULL)
		return;
	if (item == 0) {
		lf_entity_set_gold(player, (gint)MIN((guint64)lf_entity_get_gold(player) + value,
		                                      (guint64)G_MAXINT32));
		line = g_strdup_printf(LF_TR("You receive %u gold."), value);
	} else if (state != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_party_game_receive_item(session, state, &error)) {
			g_warning("online world: %s: %s", name, error->message);
			return;
		}
		line = g_strdup_printf(LF_TR("You receive %s."), name);
	}
	post(self, line);
}

static void
on_clock(
	LfOnlineWorld *world,
	guint64        seconds,
	gpointer       user_data
){
	(void)world;
	(void)seconds;
	((LfWorldGame *)user_data)->clock_dirty = TRUE;
}

/* the imported realm character's health governs the player's */
static void
on_changed(
	LfOnlineWorld *world,
	guint          opcode,
	gpointer       user_data
){
	g_autoptr(GVariant) character = NULL;
	gboolean imported;
	guint32 health;

	if (opcode == LF_ONLINE_OPCODE_WEATHER) {
		((LfWorldGame *)user_data)->weather_dirty = TRUE;
		return;
	}
	if (opcode == LF_ONLINE_OPCODE_CONTENTS) {
		fill_proxy((LfWorldGame *)user_data);
		return;
	}
	if (opcode != LF_ONLINE_OPCODE_CHARACTER)
		return;
	character = lf_online_world_get_character(world);
	if (character == NULL)
		return;
	g_variant_get_child(character, 3, "u", &health);
	g_variant_get_child(character, 9, "b", &imported);
	if (imported)
		set_health((LfWorldGame *)user_data, (gint)health);
}

/* ------------------------------------------------------------------ */
/* Puppets and doors                                                  */

static guint64
puppet_entity(
	LfWorldGame *self,
	guint64      load_id
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_hash_table_iter_init(&iter, self->puppets);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (lf_entity_get_load_id(LF_ENTITY(value)) == load_id)
			return *(guint64 *)key;
	return 0;
}

static void
drop_puppets(LfWorldGame *self)
{
	GHashTableIter iter;
	gpointer value;
	LfEntityManager *entities;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	g_hash_table_iter_init(&iter, self->puppets);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (entities != NULL)
			lf_entity_manager_remove(entities, LF_ENTITY(value));
	g_hash_table_remove_all(self->puppets);
}

/* the distance from the player's feet to @entity's */
static gdouble
player_distance(
	LfWorldGame *self,
	LfEntity    *entity
){
	gfloat a[3];
	gfloat b[3];

	if (self->session == NULL || entity == NULL)
		return G_MAXDOUBLE;
	lf_session_get_player_position(self->session, a);
	lf_entity_get_position(entity, b);
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	            (a[2] - b[2]) * (a[2] - b[2]));
}

/*
 * on_damage:
 * The player's blows on puppets go to the server; puppets hurt nobody.
 * Only a blow within reach is a melee "attack" (U17.5): an arrow's hit
 * is the realm's "shoot" (on_arrow_landed()) and a spell's damage its
 * "cast" (on_spell_hit()), so neither is sent again as a blow.
 */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	LfEnemy *puppet;
	const gchar *source;
	guint64 target;
	guint64 attacker;
	guint64 entity;

	self = (LfWorldGame *)user_data;
	if (!self->deferring)
		return FALSE;
	target = (guint64)lf_hook_event_get_int(event, "target-load-id", 0);
	attacker = (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0);
	if (attacker != 0 && puppet_entity(self, attacker) != 0) {
		lf_hook_event_set_int(event, "amount", 0);
		return FALSE;
	}
	entity = puppet_entity(self, target);
	if (entity == 0)
		return FALSE;
	lf_hook_event_set_int(event, "amount", 0);
	source = lf_hook_event_get_string(event, "source");
	puppet = (LfEnemy *)g_hash_table_lookup(self->puppets, &entity);
	if (attacker == LF_ENTITY_PLAYER_LOAD_ID &&
	    (g_strcmp0(source, "melee") == 0 || g_strcmp0(source, "hand-to-hand") == 0) &&
	    player_distance(self, LF_ENTITY(puppet)) <= LF_MELEE_REACH + 1.0)
		lf_online_world_request(self->world, LF_WORLD_ACTION_ATTACK, entity, NULL, 0);
	return FALSE;
}

/* U17.5: the player's arrow struck a puppet: the realm shoots for real
 * (its bow, its arrows, its dice); the arrow is not recovered locally */
static gboolean
on_arrow_landed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	guint64 entity;

	self = (LfWorldGame *)user_data;
	if (!self->deferring || !lf_hook_event_get_boolean(event, "hit", FALSE))
		return FALSE;
	entity = puppet_entity(self, (guint64)lf_hook_event_get_int(event, "target-load-id", 0));
	if (entity == 0)
		return FALSE;
	lf_hook_event_set_boolean(event, "recover", FALSE);
	lf_online_world_request(self->world, LF_WORLD_ACTION_SHOOT, entity, NULL, 0);
	return FALSE;
}

/* U17.5: the player's spell reached a puppet: the realm casts it for
 * real (its cost in the realm's spell points, its resistances) */
static gboolean
on_spell_hit(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;
	LfWorldGame *self;
	LfEffectBundle *last;
	LfEntity *player;
	guint64 entity;

	self = (LfWorldGame *)user_data;
	if (!self->deferring || self->session == NULL ||
	    lf_hook_event_get_int(event, "caster-load-id", 0) != (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	entity = puppet_entity(self, (guint64)lf_hook_event_get_int(event, "target-load-id", 0));
	player = LF_ENTITY(lf_session_get_player(self->session));
	if (entity == 0 || player == NULL)
		return FALSE;
	/* a touch spell hits while it is still the ready spell (the last
	 * spell is set when the release is over); a missile after */
	last = lf_effect_manager_get_ready_spell(lf_entity_get_effects(player));
	if (last == NULL)
		last = lf_effect_manager_get_last_spell(lf_entity_get_effects(player));
	text = last != NULL ? lf_world_spell_to_text(lf_effect_bundle_get_settings(last)) : NULL;
	if (text != NULL)
		lf_online_world_request(self->world, LF_WORLD_ACTION_CAST, entity, text, 0);
	return FALSE;
}

/* the replicated body of the group member @display_name (0: not seen) */
static guint64
member_body(
	LfWorldGame *self,
	const gchar *display_name
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(self->client);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (lf_online_client_get_entity(self->client, id, &kind, &name, NULL, NULL, NULL) &&
		    kind == LF_ONLINE_ENTITY_PLAYER && g_strcmp0(name, display_name) == 0)
			return id;
	}
	return 0;
}

/*
 * on_spell_cast:
 * M17 integration (M16 left the party target an account: other players
 * had no bodies to aim at): the player casts a touch or single-target
 * spell while a member of the online group is the party target
 * (/target Name, a party frame) and its body is in the realm-run room:
 * the realm casts it at that body (a heal heals the member there; a
 * hostile spell asks the realm's harm guard).  The local cast is called
 * off before any spell point is spent, so the spell stays ready; the
 * realm takes its own spell points and answers with its events.
 */
static gboolean
on_spell_cast(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;
	LfEffectBundleSettings *settings;
	LfWorldGame *self;
	LfOnlineParty *party;
	LfPartyMember *member;
	LfEffectBundle *ready;
	LfEntity *player;
	const gchar *target;
	guint64 body;

	self = (LfWorldGame *)user_data;
	if (!self->deferring || self->session == NULL || self->client == NULL ||
	    lf_hook_event_get_int(event, "caster-load-id", 0) != (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	party = lf_online_party_get_for_client(self->client);
	target = party != NULL ? lf_online_party_get_target(party) : NULL;
	member = target != NULL ? lf_online_party_get_member(party, target) : NULL;
	player = LF_ENTITY(lf_session_get_player(self->session));
	if (member == NULL || player == NULL)
		return FALSE;
	ready = lf_effect_manager_get_ready_spell(lf_entity_get_effects(player));
	settings = ready != NULL ? lf_effect_bundle_get_settings(ready) : NULL;
	if (settings == NULL || (settings->target != LF_EFFECT_TARGET_TOUCH &&
	                         settings->target != LF_EFFECT_TARGET_SINGLE_AT_RANGE))
		return FALSE;
	body = member_body(self, member->display_name);
	text = body != 0 ? lf_world_spell_to_text(settings) : NULL;
	if (text == NULL)
		return FALSE;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	lf_online_world_request(self->world, LF_WORLD_ACTION_CAST, body, text, 0);
	return FALSE;
}

/* online, rest never skips the realm's time: the server heals instead */
static gboolean
on_rest_start(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;

	self = (LfWorldGame *)user_data;
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	lf_online_world_request(self->world, LF_WORLD_ACTION_REST, 0, NULL, 0);
	return FALSE;
}

/* a string field of @event (a copy), @fallback when absent */
static gchar *
field_dup(
	LfHookEvent *event,
	const gchar *key,
	const gchar *fallback
){
	const gchar *value;

	value = lf_hook_event_get_string(event, key);
	return g_strdup(value != NULL ? value : fallback);
}

/* online, a fast journey waits for the realm instead of skipping time */
static gboolean
on_travel_request(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *mode = NULL;
	g_autofree gchar *speed = NULL;
	g_autofree gchar *sleep = NULL;
	g_autofree gchar *transport = NULL;
	g_autofree gchar *destination = NULL;
	LfWorldGame *self;
	gint64 minutes;
	gint x;
	gint y;

	self = (LfWorldGame *)user_data;
	if (self->granted || self->client == NULL ||
	    lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	mode = field_dup(event, "mode", "fast");
	if (g_strcmp0(mode, "fast") != 0)
		return FALSE;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	if (self->travelling) {
		post(self, LF_TR("You are already waiting for a journey."));
		return FALSE;
	}
	x = (gint)lf_hook_event_get_int(event, "map-x", -1);
	y = (gint)lf_hook_event_get_int(event, "map-y", -1);
	minutes = lf_hook_event_get_int(event, "minutes", 0);
	if (x < 0 || y < 0 || x >= LF_WORLD_MAP_WIDTH || y >= LF_WORLD_MAP_HEIGHT || minutes <= 0)
		return FALSE;
	speed = field_dup(event, "speed", "cautious");
	sleep = field_dup(event, "sleep", "inn");
	transport = field_dup(event, "transport", "foot");
	destination = field_dup(event, "destination", "");
	lf_travel_options_init(&self->travel_options);
	self->travel_options.speed_cautious = g_strcmp0(speed, "cautious") == 0;
	self->travel_options.sleep_inn = g_strcmp0(sleep, "inn") == 0;
	self->travel_options.travel_ship = g_strcmp0(transport, "ship") == 0;
	self->travel_x = x;
	self->travel_y = y;
	if (destination[0] == '\0') {
		g_free(destination);
		destination = g_strdup_printf("%d,%d", x, y);
	}
	/* the realm's name limit; the name is only what the player is told */
	if (strlen(destination) > LF_ONLINE_MAX_DISPLAY_NAME * 2)
		destination[g_utf8_find_prev_char(destination, destination +
		                                  LF_ONLINE_MAX_DISPLAY_NAME * 2) - destination] = '\0';
	/* the realm plans and prices it again: these are only the choices */
	self->travelling = lf_online_world_request(
		self->world, LF_WORLD_ACTION_TRAVEL, lf_world_travel_target(x, y), destination,
		lf_world_travel_number(MIN(minutes, (gint64)LF_WORLD_TRAVEL_MAX_MINUTES),
		                       (self->travel_options.speed_cautious ? LF_WORLD_TRAVEL_CAUTIOUS : 0u) |
		                       (self->travel_options.sleep_inn ? LF_WORLD_TRAVEL_INN : 0u) |
		                       (self->travel_options.travel_ship ? LF_WORLD_TRAVEL_SHIP : 0u)));
	return FALSE;
}

/* the replicated door standing at @at, 0 for none */
static guint64
server_door_at(
	LfWorldGame  *self,
	const gfloat *at
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		gdouble pos[3];
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (lf_online_client_get_entity(self->client, id, &kind, NULL, pos, NULL, NULL) &&
		    kind == LF_ONLINE_ENTITY_DOOR && fabs(pos[0] - at[0]) < DOOR_MATCH &&
		    fabs(pos[1] - at[1]) < DOOR_MATCH && fabs(pos[2] - at[2]) < DOOR_MATCH)
			return id;
	}
	return 0;
}

/* the player worked a door: the server's door turns instead */
static gboolean
on_door(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	gfloat at[3];
	gint64 load_id;
	guint64 door;

	self = (LfWorldGame *)user_data;
	if (!self->deferring)
		return FALSE;
	load_id = lf_hook_event_get_int(event, "load-id", 0);
	if (g_hash_table_remove(self->echoes, GINT_TO_POINTER((gint)load_id)))
		return FALSE;
	at[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	at[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
	at[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	door = server_door_at(self, at);
	if (door != 0)
		lf_online_world_request(self->world, LF_WORLD_ACTION_USE, door, NULL, 0);
	return FALSE;
}

/* the session's own doors follow the server's */
static void
follow_doors(
	LfWorldGame *self,
	LfSession   *session
){
	LfActionSystem *actions;
	LfScene *scene;
	guint i;

	actions = lf_session_get_action_system(session);
	scene = lf_world_get_scene(lf_session_get_world(session));
	if (actions == NULL || scene == NULL)
		return;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		LfOnlineEntityKind kind;
		gfloat at[3];
		guint32 flags;
		guint64 door;
		gboolean open;

		object = lf_scene_get_object(scene, i);
		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR ||
		    lf_action_system_is_moving(actions, object))
			continue;
		lf_scene_object_get_position(object, at);
		door = server_door_at(self, at);
		if (door == 0 ||
		    !lf_online_client_get_entity(self->client, door, &kind, NULL, NULL, NULL, &flags))
			continue;
		open = (flags & LF_WORLD_DOOR_OPEN) != 0;
		if (open != lf_scene_object_get_open(object)) {
			g_autoptr(GError) error = NULL;

			/* the hook this fires is the server's own change: no echo back */
			g_hash_table_add(self->echoes,
			                 GINT_TO_POINTER((gint)lf_scene_object_get_load_id(object)));
			if (!lf_action_system_toggle_door(actions, object, &error))
				g_hash_table_remove(self->echoes,
				                    GINT_TO_POINTER((gint)lf_scene_object_get_load_id(object)));
		}
	}
}

/* the session's foes leave and puppets stand where the server's are */
static void
follow_foes(
	LfWorldGame *self,
	LfSession   *session
){
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GPtrArray) gone = NULL;
	g_autoptr(GHashTable) seen = NULL;
	LfEntityManager *entities;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return;
	/* the session's own enemies: the server runs this room's foes */
	gone = g_ptr_array_new();
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		/* U19.2: a rival player's puppet is PvP's, not the session's */
		if (entity != NULL && LF_IS_ENEMY(entity) &&
		    puppet_entity(self, lf_entity_get_load_id(entity)) == 0 &&
		    g_object_get_data(G_OBJECT(entity), "lf-pvp-rival") == NULL)
			g_ptr_array_add(gone, entity);
	}
	for (i = 0; i < gone->len; i++)
		lf_entity_manager_remove(entities, LF_ENTITY(g_ptr_array_index(gone, i)));

	seen = g_hash_table_new(g_int64_hash, g_int64_equal);
	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		gdouble pos[3];
		gdouble yaw;
		guint32 flags;
		guint64 *id;
		LfEnemy *puppet;
		gfloat feet[3];

		id = &g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(self->client, *id, &kind, NULL, pos, &yaw, &flags) ||
		    kind != LF_ONLINE_ENTITY_FOE)
			continue;
		feet[0] = (gfloat)pos[0];
		feet[1] = (gfloat)pos[1];
		feet[2] = (gfloat)pos[2];
		puppet = (LfEnemy *)g_hash_table_lookup(self->puppets, id);
		if (puppet == NULL) {
			g_autoptr(GError) error = NULL;

			if (lf_world_flags_get_mobile(flags) < 0)
				continue;
			puppet = lf_entity_manager_spawn_enemy(entities, lf_world_flags_get_mobile(flags), feet,
			                                       &error);
			if (puppet == NULL)
				continue;
			lf_enemy_set_hostile(puppet, FALSE);
			/* a puppet carries nothing: the loot is the server's */
			lf_item_collection_clear(lf_entity_get_items(LF_ENTITY(puppet)));
			lf_entity_set_gold(LF_ENTITY(puppet), 0);
			g_hash_table_insert(self->puppets, g_memdup2(id, sizeof(*id)), puppet);
		}
		lf_entity_set_position(LF_ENTITY(puppet), feet);
		g_hash_table_add(seen, id);
	}
	/* foes the server no longer shows as foes (slain, gone) leave */
	g_hash_table_iter_init(&iter, self->puppets);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_hash_table_contains(seen, key))
			continue;
		lf_entity_manager_remove(entities, LF_ENTITY(value));
		g_hash_table_iter_remove(&iter);
	}
}

/* ------------------------------------------------------------------ */
/* The realm's containers in the loot window                          */

/*
 * Every container and body the realm publishes in the room (a replicated
 * "loot" entity) gets a remote LfContainer in the session's loot system
 * (lf_container_set_remote()): drawn as a pile, opened with the normal
 * loot window, never saved.  Coming within reach asks the realm what it
 * holds (open); the answer fills it with the real items (their states,
 * fresh uids here).  Taking from it in the window is a request
 * (LfLootSystem::remote-take -> take): the item leaves the pile at once
 * and arrives through the realm's grant, or the pile is refilled when
 * the realm refused.
 */

static void
drop_proxy(
	LfWorldGame *self,
	LfContainer *container
){
	guint i;
	LfItemCollection *items;

	items = lf_container_get_items(container);
	for (i = 0; i < lf_item_collection_get_count(items); i++)
		g_hash_table_remove(self->proxy_items,
		                    GSIZE_TO_POINTER((gsize)lf_item_get_uid(lf_item_collection_get_item(items, i))));
	if (self->loot != NULL)
		lf_loot_system_remove(self->loot, container);
}

static void
drop_proxies(LfWorldGame *self)
{
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->proxies);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		drop_proxy(self, LF_CONTAINER(value));
	g_hash_table_remove_all(self->proxies);
	g_hash_table_remove_all(self->proxy_items);
	self->looked_into = 0;
}

/* the realm's last contents go into their pile */
static void
fill_proxy(LfWorldGame *self)
{
	g_autoptr(GVariant) contents = NULL;
	g_autoptr(GVariant) items = NULL;
	LfItemTemplateTable *templates;
	LfItemCollection *collection;
	LfContainer *container;
	GVariantIter iter;
	guint64 entity;
	guint64 id;
	guint32 gold;
	guint32 value;
	const gchar *name;
	guint8 tier;
	GVariant *state;
	guint i;

	contents = lf_online_world_get_contents(self->world, &entity);
	container = contents != NULL ? (LfContainer *)g_hash_table_lookup(self->proxies, &entity) : NULL;
	if (container == NULL || self->session == NULL)
		return;
	templates = lf_session_get_item_templates(self->session);
	collection = lf_container_get_items(container);
	for (i = 0; i < lf_item_collection_get_count(collection); i++)
		g_hash_table_remove(self->proxy_items,
		                    GSIZE_TO_POINTER((gsize)lf_item_get_uid(lf_item_collection_get_item(collection, i))));
	lf_item_collection_clear(collection);
	g_variant_get_child(contents, 1, "u", &gold);
	if (gold > 0 && templates != NULL) {
		g_autoptr(LfItem) coins = NULL;

		coins = lf_item_new_gold(templates, (gint)gold);
		if (coins != NULL) {
			g_hash_table_insert(self->proxy_items, GSIZE_TO_POINTER((gsize)lf_item_get_uid(coins)),
			                    GSIZE_TO_POINTER((gsize)0));
			lf_item_collection_add(collection, coins);
		}
	}
	items = g_variant_get_child_value(contents, 2);
	g_variant_iter_init(&iter, items);
	while (templates != NULL &&
	       g_variant_iter_next(&iter, "(t&syu@ay)", &id, &name, &tier, &value, &state)) {
		g_autoptr(GVariant) owned = state;
		g_autoptr(GVariant) dict = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfItem) item = NULL;
		g_autoptr(LfItem) fresh = NULL;

		/* the realm's bytes: checked in full like a received item */
		bytes = g_variant_get_data_as_bytes(owned);
		dict = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
		if (!g_variant_is_normal_form(dict))
			continue;
		item = lf_item_new_from_state(templates, dict, NULL);
		if (item == NULL)
			continue;
		fresh = lf_item_new(templates, lf_item_get_group(item), lf_item_get_group_index(item), NULL);
		if (fresh != NULL)
			lf_item_set_uid(item, lf_item_get_uid(fresh));
		g_hash_table_insert(self->proxy_items, GSIZE_TO_POINTER((gsize)lf_item_get_uid(item)),
		                    GSIZE_TO_POINTER((gsize)id));
		lf_item_collection_add(collection, item);
	}
}

/* the window takes from a pile of the realm: a request instead */
static gboolean
on_remote_take(
	LfLootSystem *loot,
	LfContainer  *container,
	LfItem       *item,
	gpointer      user_data
){
	LfWorldGame *self;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gpointer realm_id;
	guint64 entity;

	(void)loot;
	self = (LfWorldGame *)user_data;
	entity = 0;
	g_hash_table_iter_init(&iter, self->proxies);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (value == (gpointer)container)
			entity = *(guint64 *)key;
	if (entity == 0 || !g_hash_table_lookup_extended(self->proxy_items,
	                                                  GSIZE_TO_POINTER((gsize)lf_item_get_uid(item)),
	                                                  NULL, &realm_id))
		return FALSE;
	if (!lf_online_world_request(self->world, LF_WORLD_ACTION_TAKE, entity, NULL,
	                             (guint)GPOINTER_TO_SIZE(realm_id)))
		return FALSE;
	/* it leaves the pile now; a refusal brings the realm's contents back */
	g_hash_table_remove(self->proxy_items, GSIZE_TO_POINTER((gsize)lf_item_get_uid(item)));
	lf_item_collection_remove(lf_container_get_items(container), item);
	return TRUE;
}

/* a pile for every container and body the realm shows; open the nearest */
static void
follow_loot(
	LfWorldGame *self,
	LfSession   *session
){
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gfloat feet[3];
	gdouble best;
	guint64 nearest;
	guint i;

	if (self->loot == NULL)
		return;
	lf_session_get_player_position(session, feet);
	seen = g_hash_table_new(g_int64_hash, g_int64_equal);
	ids = lf_online_client_list_entities(self->client);
	best = PROXY_REACH * PROXY_REACH;
	nearest = 0;
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		g_autofree gchar *name = NULL;
		LfContainer *container;
		gdouble pos[3];
		gdouble d;
		guint32 flags;
		guint64 *id;
		gfloat at[3];

		id = &g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(self->client, *id, &kind, &name, pos, NULL, &flags) ||
		    kind != LF_ONLINE_ENTITY_LOOT)
			continue;
		at[0] = (gfloat)pos[0];
		at[1] = (gfloat)pos[1];
		at[2] = (gfloat)pos[2];
		container = (LfContainer *)g_hash_table_lookup(self->proxies, id);
		if (container == NULL) {
			/* a slain foe's body lies as a pile; a chest is a treasure pile */
			container = lf_container_new((flags & LF_WORLD_FOE_DEAD) != 0
			                             ? LF_CONTAINER_KIND_DROPPED_LOOT
			                             : LF_CONTAINER_KIND_RANDOM_TREASURE,
			                             PROXY_LOAD_ID_BASE | (*id & G_GUINT64_CONSTANT(0xFFFFFFFFFFFF)),
			                             at);
			lf_container_set_remote(container, TRUE);
			if (name != NULL && name[0] != '\0')
				lf_container_set_name(container, name);
			g_hash_table_insert(self->proxies, g_memdup2(id, sizeof(*id)), container);
			lf_loot_system_add(self->loot, container);
		}
		g_hash_table_add(seen, id);
		d = (pos[0] - feet[0]) * (pos[0] - feet[0]) + (pos[1] - feet[1]) * (pos[1] - feet[1]) +
		    (pos[2] - feet[2]) * (pos[2] - feet[2]);
		if (d < best) {
			best = d;
			nearest = *id;
		}
	}
	g_hash_table_iter_init(&iter, self->proxies);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_hash_table_contains(seen, key))
			continue;
		drop_proxy(self, LF_CONTAINER(value));
		g_hash_table_iter_remove(&iter);
	}
	/* the nearest within reach: what it holds, once (again after a second) */
	if (nearest != 0 && (nearest != self->looked_into ||
	                     g_get_monotonic_time() - self->looked_at_us > 5 * G_USEC_PER_SEC)) {
		if (lf_online_world_request(self->world, LF_WORLD_ACTION_OPEN, nearest, NULL, 0)) {
			self->looked_into = nearest;
			self->looked_at_us = g_get_monotonic_time();
		}
	}
}

/* ------------------------------------------------------------------ */
/* Locks and bashing                                                  */

/*
 * The player works a door of a realm room: the activation is the
 * realm's (consumed here): steal mode picks the lock (pick), any other
 * mode opens or shuts it (use).
 */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	LfSceneObject *object;
	g_autofree gchar *mode = NULL;
	gfloat at[3];
	guint64 door;

	self = (LfWorldGame *)user_data;
	if (!self->deferring)
		return FALSE;
	object = LF_IS_SCENE_OBJECT(lf_hook_event_get_subject(event))
	         ? LF_SCENE_OBJECT(lf_hook_event_get_subject(event)) : NULL;
	if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR)
		return FALSE;
	lf_scene_object_get_position(object, at);
	door = server_door_at(self, at);
	if (door == 0)
		return FALSE;
	mode = field_dup(event, "mode", "grab");
	lf_online_world_request(self->world, g_strcmp0(mode, "steal") == 0 ? LF_WORLD_ACTION_PICK
	                                                                   : LF_WORLD_ACTION_USE,
	                        door, NULL, 0);
	return TRUE;
}

/* a swing that hit nothing may hit a realm door in front: a bash */
static void
on_melee_miss(
	LfMelee  *melee,
	LfEntity *target,
	gpointer  user_data
){
	g_autoptr(GArray) ids = NULL;
	LfWorldGame *self;
	gfloat feet[3];
	gfloat yaw;
	gdouble forward[2];
	gdouble best;
	guint64 door;
	guint i;

	(void)melee;
	self = (LfWorldGame *)user_data;
	if (target != NULL || !self->deferring || self->session == NULL)
		return;
	lf_session_get_player_position(self->session, feet);
	lf_session_get_player_look(self->session, &yaw, NULL);
	/* LfCameraRig: 0 degrees looks along +Z */
	forward[0] = sin((gdouble)yaw * G_PI / 180.0);
	forward[1] = cos((gdouble)yaw * G_PI / 180.0);
	ids = lf_online_client_list_entities(self->client);
	best = BASH_REACH;
	door = 0;
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		gdouble pos[3];
		gdouble dx;
		gdouble dz;
		gdouble d;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(self->client, id, &kind, NULL, pos, NULL, NULL) ||
		    kind != LF_ONLINE_ENTITY_DOOR)
			continue;
		dx = pos[0] - feet[0];
		dz = pos[2] - feet[2];
		d = sqrt(dx * dx + dz * dz);
		/* in front: within 60 degrees of the look */
		if (d < best && (d < 0.3 || (dx * forward[0] + dz * forward[1]) / d > 0.5)) {
			best = d;
			door = id;
		}
	}
	if (door != 0)
		lf_online_world_request(self->world, LF_WORLD_ACTION_BASH, door, NULL, 0);
}

/*
 * The realm's weather: the server rolls each realm day's six climate
 * weathers and tells every player; they go into the session's weather
 * as a restored state with the realm's day, so the session's own daily
 * roll never runs for a day the realm told, and the next weather update
 * outside applies the realm's slot.
 */
static void
realm_weather(
	LfWorldGame *self,
	LfSession   *session
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) restored = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder slots;
	GVariantDict dict;
	guint8 values[LF_WORLD_WEATHER_SLOTS];
	LfWeather *weather;
	gint64 day;
	guint i;

	if (!self->weather_dirty)
		return;
	weather = lf_session_get_weather(session);
	if (weather == NULL || !lf_online_world_get_weather(self->world, &day, values))
		return;
	self->weather_dirty = FALSE;
	state = lf_weather_save_state(weather);
	g_variant_builder_init(&slots, G_VARIANT_TYPE("ai"));
	for (i = 0; i < LF_WORLD_WEATHER_SLOTS; i++)
		g_variant_builder_add(&slots, "i", (gint32)values[i]);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert_value(&dict, "slots", g_variant_builder_end(&slots));
	g_variant_dict_insert(&dict, "day", "x", day);
	g_variant_dict_insert(&dict, "initialized", "b", TRUE);
	restored = g_variant_ref_sink(g_variant_dict_end(&dict));
	if (!lf_weather_restore_state(weather, restored, &error))
		g_warning("online world: the realm's weather: %s", error->message);
}

/* whether the server runs the room the client is in */
static gboolean
room_is_run(LfWorldGame *self)
{
	g_autoptr(GArray) ids = NULL;
	const gchar *room;
	guint i;

	room = lf_online_client_get_room(self->client);
	if (room == NULL || g_str_has_prefix(room, "exterior:"))
		return FALSE;
	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;

		if (lf_online_client_get_entity(self->client, g_array_index(ids, guint64, i), &kind, NULL,
		                                NULL, NULL, NULL) && kind != LF_ONLINE_ENTITY_PLAYER &&
		    kind != LF_ONLINE_ENTITY_OBJECT)
			return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* The session                                                        */

static void
detach(LfWorldGame *self)
{
	if (self->session != NULL) {
		LfMacroRunner *runner;

		drop_puppets(self);
		drop_proxies(self);
		runner = lf_macro_runner_get_for_session(self->session);
		if (runner != NULL)
			lf_macro_runner_unregister_owner(runner, LF_WORLD_SLASH_OWNER);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect(self->hooks, self->damage_id);
		lf_hook_bus_disconnect(self->hooks, self->arrow_id);
		lf_hook_bus_disconnect(self->hooks, self->spell_id);
		lf_hook_bus_disconnect(self->hooks, self->cast_id);
		lf_hook_bus_disconnect(self->hooks, self->rest_id);
		lf_hook_bus_disconnect(self->hooks, self->door_id);
		lf_hook_bus_disconnect(self->hooks, self->travel_id);
		lf_hook_bus_disconnect(self->hooks, self->activate_id);
		g_clear_object(&self->hooks);
	}
	if (self->loot != NULL) {
		g_clear_signal_handler(&self->take_id, self->loot);
		g_object_remove_weak_pointer(G_OBJECT(self->loot), (gpointer *)&self->loot);
		self->loot = NULL;
	}
	if (self->melee != NULL) {
		g_clear_signal_handler(&self->miss_id, self->melee);
		g_object_remove_weak_pointer(G_OBJECT(self->melee), (gpointer *)&self->melee);
		self->melee = NULL;
	}
	self->deferring = FALSE;
	self->commands = FALSE;
	self->travelling = FALSE;
	self->weather_dirty = TRUE;
	g_clear_pointer(&self->cleared, g_free);
}

static void
attach(
	LfWorldGame *self,
	LfSession   *session
){
	detach(self);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	/* late: after the rules changed the amount, before it is applied */
	self->damage_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DAMAGE, on_damage, self, NULL,
	                                      LF_HOOK_PRIORITY_LATE);
	self->arrow_id = lf_hook_bus_connect(self->hooks, LF_HOOK_ARROW_LANDED, on_arrow_landed, self,
	                                     NULL, LF_HOOK_PRIORITY_LATE);
	self->spell_id = lf_hook_bus_connect(self->hooks, LF_HOOK_SPELL_HIT, on_spell_hit, self, NULL,
	                                     LF_HOOK_PRIORITY_DEFAULT);
	self->cast_id = lf_hook_bus_connect(self->hooks, LF_HOOK_SPELL_CAST, on_spell_cast, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->rest_id = lf_hook_bus_connect(self->hooks, LF_HOOK_REST_START, on_rest_start, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->door_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DOOR_OPENED, on_door, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->travel_id = lf_hook_bus_connect(self->hooks, LF_HOOK_TRAVEL_REQUEST, on_travel_request,
	                                      self, NULL, LF_HOOK_PRIORITY_DEFAULT);
	/* early: the realm's doors are worked before anything local runs */
	self->activate_id = lf_hook_bus_connect(self->hooks, LF_HOOK_ACTIVATE, on_activate, self, NULL,
	                                        LF_HOOK_PRIORITY_EARLY);
	self->loot = lf_session_get_loot(session);
	if (self->loot != NULL) {
		g_object_add_weak_pointer(G_OBJECT(self->loot), (gpointer *)&self->loot);
		self->take_id = g_signal_connect(self->loot, "remote-take", G_CALLBACK(on_remote_take), self);
	}
	self->melee = lf_session_get_melee(session);
	if (self->melee != NULL) {
		g_object_add_weak_pointer(G_OBJECT(self->melee), (gpointer *)&self->melee);
		self->miss_id = g_signal_connect(self->melee, "miss", G_CALLBACK(on_melee_miss), self);
	}
	self->clock_dirty = TRUE;
}

void
lf_world_game_update(
	LfWorldGame *self,
	LfSession   *session
){
	gboolean run;

	g_return_if_fail(self != NULL);

	if (session == NULL) {
		detach(self);
		return;
	}
	if (session != self->session)
		attach(self, session);
	if (!self->commands && lf_macro_runner_get_for_session(session) != NULL) {
		lf_world_game_register_commands(lf_macro_runner_get_for_session(session), self->world);
		self->commands = TRUE;
	}
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE) {
		if (self->deferring)
			drop_puppets(self);
		self->deferring = FALSE;
		self->travelling = FALSE;
		self->weather_dirty = TRUE;
		drop_proxies(self);
		return;
	}

	/* the realm's sky */
	if (self->clock_dirty && lf_online_world_has_clock(self->world) &&
	    lf_session_get_world_time(session) != NULL) {
		LfWorldTime *time;

		time = lf_session_get_world_time(session);
		lf_world_time_set_time_scale(time, lf_online_world_get_time_scale(self->world));
		lf_world_time_from_seconds(time, lf_online_world_get_world_seconds(self->world));
		self->clock_dirty = FALSE;
	}

	realm_weather(self, session);

	run = room_is_run(self);
	if (!run) {
		if (self->deferring) {
			drop_puppets(self);
			drop_proxies(self);
		}
		self->deferring = FALSE;
		return;
	}
	self->deferring = TRUE;
	/* the room's containers are the server's: the session's own leave once */
	if (g_strcmp0(self->cleared, lf_online_client_get_room(self->client)) != 0 &&
	    lf_session_get_loot(session) != NULL) {
		lf_loot_system_clear(lf_session_get_loot(session));
		g_free(self->cleared);
		self->cleared = g_strdup(lf_online_client_get_room(self->client));
	}
	follow_foes(self, session);
	follow_doors(self, session);
	follow_loot(self, session);
}

gboolean
lf_world_game_is_travelling(LfWorldGame *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->travelling;
}

const gchar *
lf_world_game_get_last_download(LfWorldGame *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->last_download;
}

gchar *
lf_world_game_store_download(
	const gchar  *directory,
	const gchar  *slot,
	GBytes       *file,
	GError      **error
){
	g_autofree gchar *name = NULL;
	guint n;

	g_return_val_if_fail(directory != NULL && slot != NULL && file != NULL, NULL);

	if (g_mkdir_with_parents(directory, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", directory, g_strerror(errno));
		return NULL;
	}
	/* never over a local save: the first free name */
	for (n = 0; n < 1000; n++) {
		g_autofree gchar *path = NULL;

		g_free(name);
		name = n == 0 ? g_strdup(slot)
		       : n == 1 ? g_strconcat(slot, "-cloud", NULL)
		       : g_strdup_printf("%s-cloud-%u", slot, n);
		if (!lf_save_game_is_valid_slot_name(name))
			break;
		path = lf_save_file_slot_path(directory, name);
		if (g_file_test(path, G_FILE_TEST_EXISTS))
			continue;
		if (!g_file_set_contents(path, (const gchar *)g_bytes_get_data(file, NULL),
		                         (gssize)g_bytes_get_size(file), error))
			return NULL;
		return g_steal_pointer(&name);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_IO, LF_TR("no free save name for %s"), slot);
	return NULL;
}

/* a cloud save arrived: it becomes a new local slot */
static void
on_cloud_save(
	LfOnlineWorld *world,
	const gchar   *slot,
	gint64         saved,
	GBytes        *file,
	gpointer       user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *written = NULL;
	LfWorldGame *self;
	LfSaveGame *saves;

	(void)world;
	(void)saved;
	self = (LfWorldGame *)user_data;
	saves = self->session != NULL ? lf_session_get_save_game(self->session) : NULL;
	if (saves == NULL)
		return;
	written = lf_world_game_store_download(lf_save_game_get_directory(saves), slot, file, &error);
	if (written == NULL) {
		line = g_strdup_printf(LF_TR("Cloud save %s could not be written: %s"), slot,
		                       error->message);
	} else {
		line = g_strdup_printf(LF_TR("Cloud save %s is your save %s now: load it to play it."),
		                       slot, written);
		g_free(self->last_download);
		self->last_download = g_steal_pointer(&written);
	}
	post(self, line);
}

gboolean
lf_world_game_is_deferring(LfWorldGame *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->deferring;
}

LfEnemy *
lf_world_game_get_puppet(
	LfWorldGame *self,
	guint64      entity
){
	g_return_val_if_fail(self != NULL, NULL);
	return (LfEnemy *)g_hash_table_lookup(self->puppets, &entity);
}

/* ------------------------------------------------------------------ */
/* Slash commands                                                     */

static gboolean
not_online(GError **error)
{
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
	                    LF_TR("you are not playing on a realm"));
	return FALSE;
}

/* the nearest replicated container (or slain foe's body) */
static guint64
nearest_loot(
	LfOnlineWorld *world,
	LfSession     *session
){
	g_autoptr(GArray) ids = NULL;
	LfOnlineClient *client;
	gfloat feet[3];
	gdouble best;
	guint64 found;
	guint i;

	client = lf_online_world_get_client(world);
	lf_session_get_player_position(session, feet);
	ids = lf_online_client_list_entities(client);
	best = 1.0e9;
	found = 0;
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		gdouble pos[3];
		gdouble d;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(client, id, &kind, NULL, pos, NULL, NULL) ||
		    kind != LF_ONLINE_ENTITY_LOOT)
			continue;
		d = (pos[0] - feet[0]) * (pos[0] - feet[0]) + (pos[1] - feet[1]) * (pos[1] - feet[1]) +
		    (pos[2] - feet[2]) * (pos[2] - feet[2]);
		if (d < best) {
			best = d;
			found = id;
		}
	}
	return found;
}

typedef struct {
	LfOnlineWorld *world;
} Commands;

static void
commands_free(gpointer data)
{
	Commands *commands;

	commands = (Commands *)data;
	g_object_unref(commands->world);
	g_free(commands);
}

static gboolean
parse_id(
	const gchar  *text,
	guint64      *out,
	GError      **error
){
	gchar *end;

	*out = g_ascii_strtoull(text != NULL ? text : "", &end, 10);
	if (text == NULL || text[0] == '\0' || *end != '\0' || *out == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("not an id: %s"),
		            text != NULL ? text : "");
		return FALSE;
	}
	return TRUE;
}

/* "/mail send NAME [gold=N] [item=ID]... TEXT" */
static gboolean
mail_send(
	LfOnlineWorld  *world,
	gchar         **words,
	GError        **error
){
	g_autoptr(GString) text = NULL;
	guint64 items[LF_WORLD_MAIL_ITEMS];
	guint n_items;
	guint gold;
	guint i;

	if (words[1] == NULL || words[1][0] == '\0') {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    LF_TR("/mail send NAME [gold=N] [item=ID] TEXT"));
		return FALSE;
	}
	gold = 0;
	n_items = 0;
	text = g_string_new(NULL);
	/* the attachments come before the text */
	for (i = 2; words[i] != NULL; i++) {
		const gchar *word;

		word = words[i];
		if (word[0] == '\0')
			continue;
		if (text->len == 0 && g_str_has_prefix(word, "gold=")) {
			gold = (guint)g_ascii_strtoull(word + 5, NULL, 10);
		} else if (text->len == 0 && g_str_has_prefix(word, "item=")) {
			if (n_items >= LF_WORLD_MAIL_ITEMS) {
				g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				                    LF_TR("a letter carries at most four items"));
				return FALSE;
			}
			if (!parse_id(word + 5, &items[n_items], error))
				return FALSE;
			n_items++;
		} else {
			if (text->len > 0)
				g_string_append_c(text, ' ');
			g_string_append(text, word);
		}
	}
	return lf_online_world_send_mail(world, words[1], LF_TR("A letter"), text->str, gold,
	                                 n_items > 0 ? items : NULL, n_items) || not_online(error);
}

static gboolean
cmd_world(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	Commands *commands;
	LfOnlineWorld *world;
	LfOnlineClient *client;
	g_auto(GStrv) words = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *trimmed = NULL;
	guint64 id;

	commands = (Commands *)user_data;
	world = commands->world;
	client = lf_online_world_get_client(world);
	if (client == NULL || lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE)
		return not_online(error);
	trimmed = g_strstrip(g_strdup(argument != NULL ? argument : ""));
	words = g_strsplit(trimmed, " ", -1);

	if (g_strcmp0(command, "realm") == 0) {
		if (g_strcmp0(words[0], "import") == 0) {
			g_autoptr(GVariant) payload = NULL;
			LfSession *session;

			session = lf_macro_runner_get_session(runner);
			payload = session != NULL ? lf_online_world_build_import(session, error) : NULL;
			if (payload == NULL)
				return session != NULL ? FALSE : not_online(error);
			/* a full reference: the import takes its own */
			return lf_online_world_import(world, payload) || not_online(error);
		}
		if (g_strcmp0(words[0], "rest") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_REST, 0, NULL, 0);
		return lf_online_world_request(world, LF_WORLD_ACTION_CHARACTER, 0, NULL, 0);
	}
	if (g_strcmp0(command, "renown") == 0) {
		LfSession *session;

		session = lf_macro_runner_get_session(runner);
		line = g_strdup_printf(LF_TR("Your renown: %d."), lf_online_world_get_renown(world));
		if (session != NULL)
			lf_session_post_message_for(session, line, 4.0);
		return TRUE;
	}
	if (g_strcmp0(command, "inspect") == 0) {
		if (words[0] == NULL || words[0][0] == '\0') {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("/inspect NAME"));
			return FALSE;
		}
		return lf_online_world_request(world, LF_WORLD_ACTION_INSPECT, 0, trimmed, 0);
	}
	if (g_strcmp0(command, "loot") == 0) {
		LfSession *session;

		session = lf_macro_runner_get_session(runner);
		id = session != NULL ? nearest_loot(world, session) : 0;
		if (id == 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, LF_TR("nothing to loot here"));
			return FALSE;
		}
		return lf_online_world_request(world, LF_WORLD_ACTION_OPEN, id, NULL, 0);
	}
	if (g_strcmp0(command, "take") == 0) {
		guint64 container;
		g_autoptr(GVariant) contents = NULL;

		contents = lf_online_world_get_contents(world, &container);
		if (contents == NULL) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, LF_TR("/loot first"));
			return FALSE;
		}
		if (g_strcmp0(words[0], "gold") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_TAKE, container, NULL, 0);
		if (!parse_id(words[0], &id, error))
			return FALSE;
		return lf_online_world_request(world, LF_WORLD_ACTION_TAKE, container, NULL, (guint)id);
	}
	if (g_strcmp0(command, "equip") == 0 || g_strcmp0(command, "unequip") == 0) {
		if (!parse_id(words[0], &id, error))
			return FALSE;
		return lf_online_world_request(world, g_strcmp0(command, "equip") == 0
		                                      ? LF_WORLD_ACTION_EQUIP : LF_WORLD_ACTION_UNEQUIP,
		                               0, NULL, (guint)id);
	}
	if (g_strcmp0(command, "cloud") == 0) {
		LfSession *session;
		LfSaveGame *saves;

		if (words[0] == NULL || words[0][0] == '\0' || g_strcmp0(words[0], "list") == 0)
			return lf_online_world_cloud(world, LF_WORLD_CLOUD_LIST, NULL, NULL, error);
		if (words[1] == NULL || words[1][0] == '\0') {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    LF_TR("/cloud [list | save SLOT | load SLOT | delete SLOT]"));
			return FALSE;
		}
		if (g_strcmp0(words[0], "load") == 0)
			return lf_online_world_cloud(world, LF_WORLD_CLOUD_GET, words[1], NULL, error);
		if (g_strcmp0(words[0], "delete") == 0)
			return lf_online_world_cloud(world, LF_WORLD_CLOUD_DELETE, words[1], NULL, error);
		if (g_strcmp0(words[0], "save") == 0) {
			g_autoptr(GBytes) file = NULL;
			g_autofree gchar *path = NULL;
			g_autofree gchar *contents = NULL;
			gsize length;

			session = lf_macro_runner_get_session(runner);
			saves = session != NULL ? lf_session_get_save_game(session) : NULL;
			if (saves == NULL || !lf_save_game_is_valid_slot_name(words[1])) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("not a save name: %s"),
				            words[1]);
				return FALSE;
			}
			/* the slot as it is on disk: save first to send the game now */
			path = lf_save_file_slot_path(lf_save_game_get_directory(saves), words[1]);
			if (!g_file_get_contents(path, &contents, &length, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, LF_TR("no save %s"), words[1]);
				return FALSE;
			}
			file = g_bytes_new_take(g_steal_pointer(&contents), length);
			return lf_online_world_cloud(world, LF_WORLD_CLOUD_PUT, words[1], file, error);
		}
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    LF_TR("/cloud [list | save SLOT | load SLOT | delete SLOT]"));
		return FALSE;
	}
	if (g_strcmp0(command, "mail") == 0) {
		if (g_strcmp0(words[0], "send") == 0)
			return mail_send(world, words, error);
		if (g_strcmp0(words[0], "take") == 0) {
			if (!parse_id(words[1], &id, error))
				return FALSE;
			return lf_online_world_request(world, LF_WORLD_ACTION_MAIL_TAKE, id, NULL, 0);
		}
		return lf_online_world_request(world, LF_WORLD_ACTION_MAIL_LIST, 0, NULL, 0);
	}
	if (g_strcmp0(command, "bots") == 0) {
		g_autoptr(GString) roles = NULL;
		guint64 count;
		guint i;

		/* U17.3: the realm's bots; the server answers with a notice */
		if (words[0] == NULL || words[0][0] == '\0' || g_strcmp0(words[0], "list") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_BOTS, 0, "list", 0);
		if (g_strcmp0(words[0], "dismiss") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_BOTS, 0, "dismiss", 0);
		if (g_strcmp0(words[0], "fill") == 0) {
			count = 1;
			i = 1;
			if (words[1] != NULL && g_ascii_isdigit(words[1][0])) {
				if (!g_ascii_string_to_unsigned(words[1], 10, 1, LF_PARTY_MAX_MEMBERS, &count, NULL)) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("/bots fill 1 .. %d"),
					            LF_PARTY_MAX_MEMBERS);
					return FALSE;
				}
				i = 2;
			}
			roles = g_string_new("fill");
			for (; words[i] != NULL; i++)
				if (words[i][0] != '\0')
					g_string_append_printf(roles, " %s", words[i]);
			return lf_online_world_request(world, LF_WORLD_ACTION_BOTS, 0, roles->str, (guint)count);
		}
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    LF_TR("/bots [fill [N] [tank|healer|damage ...] | dismiss | list]"));
		return FALSE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/%s", command);
	return FALSE;
}

static const struct {
	const gchar *name;
	const gchar *help;
} world_commands[] = {
	{ "realm", "/realm [import|rest]: your realm character; import this character once; rest" },
	{ "renown", "/renown: your realm-wide renown" },
	{ "inspect", "/inspect NAME: another player's level, renown and worn gear" },
	{ "loot", "/loot: look into the nearest container or body the realm holds" },
	{ "take", "/take ID|gold: take an item (or the gold) of the container you looked into" },
	{ "equip", "/equip ID: wear a realm item (inspect cards show it)" },
	{ "unequip", "/unequip ID: take a realm item off" },
	{ "mail", "/mail [send NAME [gold=N] [item=ID] TEXT | take ID]: your letters" },
	{ "cloud", "/cloud [list | save SLOT | load SLOT | delete SLOT]: your saves on the realm" },
	{ "bots", "/bots [fill [N] [ROLE ...] | dismiss | list]: bots for your party" },
};

void
lf_world_game_register_commands(
	LfMacroRunner *runner,
	LfOnlineWorld *world
){
	guint i;

	g_return_if_fail(LF_IS_MACRO_RUNNER(runner));
	g_return_if_fail(LF_IS_ONLINE_WORLD(world));

	lf_macro_runner_unregister_owner(runner, LF_WORLD_SLASH_OWNER);
	for (i = 0; i < G_N_ELEMENTS(world_commands); i++) {
		g_autoptr(GError) error = NULL;
		Commands *commands;

		commands = g_new0(Commands, 1);
		commands->world = (LfOnlineWorld *)g_object_ref(world);
		if (!lf_macro_runner_register_command(runner, world_commands[i].name, world_commands[i].help,
		                                      LF_WORLD_SLASH_OWNER, cmd_world, commands,
		                                      commands_free, &error))
			g_debug("online world: /%s: %s", world_commands[i].name, error->message);
	}
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

LfWorldGame *
lf_world_game_new(LfOnlineClient *client)
{
	LfWorldGame *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = g_new0(LfWorldGame, 1);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	self->world = (LfOnlineWorld *)g_object_ref(lf_online_world_get_for_client(client));
	self->puppets = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->echoes = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->proxies = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->proxy_items = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->weather_dirty = TRUE;
	self->event_id = g_signal_connect(self->world, "event", G_CALLBACK(on_event), self);
	self->granted_id = g_signal_connect(self->world, "granted", G_CALLBACK(on_granted), self);
	self->clock_id = g_signal_connect(self->world, "clock", G_CALLBACK(on_clock), self);
	self->changed_id = g_signal_connect(self->world, "changed", G_CALLBACK(on_changed), self);
	self->cloud_id = g_signal_connect(self->world, "cloud-save", G_CALLBACK(on_cloud_save), self);
	self->journey_id = g_signal_connect(self->world, "journey", G_CALLBACK(on_journey), self);
	return self;
}

void
lf_world_game_free(LfWorldGame *self)
{
	if (self == NULL)
		return;
	detach(self);
	g_clear_signal_handler(&self->event_id, self->world);
	g_clear_signal_handler(&self->granted_id, self->world);
	g_clear_signal_handler(&self->clock_id, self->world);
	g_clear_signal_handler(&self->changed_id, self->world);
	g_clear_signal_handler(&self->cloud_id, self->world);
	g_clear_signal_handler(&self->journey_id, self->world);
	g_free(self->last_download);
	g_clear_object(&self->world);
	if (self->client != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
	g_hash_table_unref(self->puppets);
	g_hash_table_unref(self->echoes);
	g_hash_table_unref(self->proxies);
	g_hash_table_unref(self->proxy_items);
	g_free(self);
}
