/*
 * lf-world-game.c - the game's side of the shared world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  What the player's game does with the server's world:
 *
 *   clock     the realm clock becomes the session's world time (and its
 *             time scale): every player sees the same sky;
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
 *   commands  /realm, /renown, /inspect, /loot, /take, /mail, /equip,
 *             /unequip.
 *
 * The player's own movement stays predicted by the client (M16).
 */

#include "librefall.h"
#include "online/lf-world-game-private.h"
#include "online/lf-party-game-private.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* a local door is the server's when it stands this near */
#define DOOR_MATCH (0.75f)

struct _LfWorldGame {
	LfOnlineClient *client;      /* weak */
	LfOnlineWorld  *world;       /* the client's */
	LfSession      *session;     /* weak */
	LfHookBus      *hooks;
	gulong          damage_id;
	gulong          rest_id;
	gulong          door_id;
	gulong          event_id;
	gulong          granted_id;
	gulong          clock_id;
	gulong          changed_id;
	GHashTable     *puppets;     /* guint64* entity -> LfEnemy* (the manager owns it) */
	GHashTable     *echoes;      /* load ids of doors the server's state turned */
	gchar          *cleared;     /* the room whose containers left */
	gboolean        deferring;
	gboolean        clock_dirty;
	gboolean        commands;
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
	(void)entity;
	self = (LfWorldGame *)user_data;
	player = player_entity(self);
	switch ((LfWorldEventKind)kind) {
	case LF_WORLD_EVENT_HIT:
		if (player != NULL)
			set_health(self, lf_entity_get_health(player) - number);
		line = g_strdup_printf(LF_TR("%s hits you for %d."), name, number);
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

/* the player's blows on puppets go to the server; puppets hurt nobody */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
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
	if (attacker == LF_ENTITY_PLAYER_LOAD_ID)
		lf_online_world_request(self->world, LF_WORLD_ACTION_ATTACK, entity, NULL, 0);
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
		if (entity != NULL && LF_IS_ENEMY(entity) &&
		    puppet_entity(self, lf_entity_get_load_id(entity)) == 0)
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
		runner = lf_macro_runner_get_for_session(self->session);
		if (runner != NULL)
			lf_macro_runner_unregister_owner(runner, LF_WORLD_SLASH_OWNER);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect(self->hooks, self->damage_id);
		lf_hook_bus_disconnect(self->hooks, self->rest_id);
		lf_hook_bus_disconnect(self->hooks, self->door_id);
		g_clear_object(&self->hooks);
	}
	self->deferring = FALSE;
	self->commands = FALSE;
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
	self->rest_id = lf_hook_bus_connect(self->hooks, LF_HOOK_REST_START, on_rest_start, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->door_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DOOR_OPENED, on_door, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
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

	run = room_is_run(self);
	if (!run) {
		if (self->deferring)
			drop_puppets(self);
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
			return lf_online_world_import(world, g_variant_ref(payload)) || not_online(error);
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
	self->event_id = g_signal_connect(self->world, "event", G_CALLBACK(on_event), self);
	self->granted_id = g_signal_connect(self->world, "granted", G_CALLBACK(on_granted), self);
	self->clock_id = g_signal_connect(self->world, "clock", G_CALLBACK(on_clock), self);
	self->changed_id = g_signal_connect(self->world, "changed", G_CALLBACK(on_changed), self);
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
	g_clear_object(&self->world);
	if (self->client != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
	g_hash_table_unref(self->puppets);
	g_hash_table_unref(self->echoes);
	g_free(self);
}
