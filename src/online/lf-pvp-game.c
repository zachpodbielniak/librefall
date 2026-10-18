/*
 * lf-pvp-game.c - the game's side of player against player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  What the player's game does with the server's PvP:
 *
 *   maps      a match's room ("interior:custom:pvp:MAP:ID") is a custom
 *             interior of the game (prefix "pvp", lf_world_enter_custom_
 *             interior()) built from the player's own BLOCKS.BSA: every
 *             client builds the same hall, so the server's map points
 *             (offsets from the arrival) fall in the same place for
 *             everyone; the game enters it when the server names the
 *             room and leaves it when the match is over
 *   rivals    other players where they may be struck (the match's room,
 *             the wild zone, the duel's other player) get a puppet (an
 *             LfEnemy, not hostile, of a warrior's mobile) at their
 *             replicated place; the damage hook (late) cancels every
 *             local blow on a puppet and sends the player's to the
 *             server (the world action "attack" on the player's body);
 *             the server's hits come back as the world's "hit" events
 *   events    PvP's events become message lines; a match's end opens the
 *             scoreboard
 *   commands  /duel and /pvp
 */

#include "librefall.h"
#include "online/lf-pvp-game-private.h"
#include "formats/lf-block-private.h"

#include <string.h>

struct _LfPvpGame {
	LfOnlineClient *client;      /* weak */
	LfOnlinePvp    *pvp;
	LfOnlineWorld  *world;
	LfSession      *session;     /* weak */
	LfHookBus      *hooks;
	gulong          damage_id;
	gulong          event_id;
	gulong          changed_id;
	GHashTable     *rivals;      /* guint64* entity -> LfEnemy* (the manager owns it) */
	gchar          *entered;     /* the match room whose map was entered */
	gboolean        commands;
	gboolean        builder;
	gboolean        scoreboard;  /* a match ended: show its scoreboard */
};

/* the blocks each map is laid out from (name prefixes), best first */
static const struct {
	const gchar *map;
	const gchar *prefix;
} map_blocks[] = {
	{ "arena", "FIGH" },
	{ "capture-the-flag", "CAST" },
	{ "resource-control", "TEMP" },
	{ "iliac-siege", "PALA" }
};

/* ------------------------------------------------------------------ */
/* The maps                                                           */

/* the building of @block whose interior has the most models */
static gint
largest_interior(
	LfRmbBlock *block,
	guint      *out_models
){
	guint n_subs;
	guint best_models;
	gint best;
	guint s;

	(void)lf_rmb_block_get_subrecords(block, &n_subs);
	best = -1;
	best_models = 0;
	for (s = 0; s < n_subs; s++) {
		guint n_models;

		(void)lf_rmb_block_get_models(block, s, LF_RMB_BLOCK_PART_INTERIOR, &n_models);
		if (n_models <= best_models)
			continue;
		best_models = n_models;
		best = (gint)s;
	}
	*out_models = best_models;
	return best;
}

/* the largest interior of the blocks starting with @prefix (any, NULL) */
static LfRmbBlock *
find_hall(
	LfBlocksFile *blocks,
	const gchar  *prefix,
	guint        *out_record
){
	g_autoptr(LfRmbBlock) best_block = NULL;
	guint best_models;
	guint count;
	guint i;

	best_models = 0;
	count = lf_blocks_file_get_count(blocks);
	for (i = 0; i < count; i++) {
		g_autoptr(LfRmbBlock) block = NULL;
		const gchar *name;
		guint models;
		gint record;

		if (lf_blocks_file_get_block_type(blocks, i) != LF_BLOCK_TYPE_RMB)
			continue;
		name = lf_blocks_file_get_block_name(blocks, i);
		if (prefix != NULL && (name == NULL || g_ascii_strncasecmp(name, prefix, strlen(prefix)) != 0))
			continue;
		block = lf_blocks_file_get_rmb(blocks, i, NULL);
		if (block == NULL || (record = largest_interior(block, &models)) < 0 || models <= best_models)
			continue;
		best_models = models;
		*out_record = (guint)record;
		g_clear_pointer(&best_block, lf_rmb_block_unref);
		best_block = g_steal_pointer(&block);
	}
	return g_steal_pointer(&best_block);
}

LfRmbBlock *
lf_pvp_game_build_map_block(
	LfBlocksFile  *blocks,
	const gchar   *map,
	GError       **error
){
	g_autoptr(LfRmbBlock) source = NULL;
	g_autofree gchar *name = NULL;
	const LfRmbSubRecord *subs;
	const LfRmbBuildingData *data;
	LfRmbSubRecord *sub;
	LfRmbBlock *block;
	RmbPart *part;
	const gchar *prefix;
	guint n_subs;
	guint n_data;
	guint record;
	guint i;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);
	g_return_val_if_fail(map != NULL, NULL);

	prefix = NULL;
	for (i = 0; i < G_N_ELEMENTS(map_blocks); i++)
		if (g_strcmp0(map_blocks[i].map, map) == 0)
			prefix = map_blocks[i].prefix;
	if (prefix == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no match map \"%s\"", map);
		return NULL;
	}
	record = 0;
	source = find_hall(blocks, prefix, &record);
	/* an archive without such halls (a mod's world, the tests' data) */
	if (source == NULL)
		source = find_hall(blocks, NULL, &record);
	if (source == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no building interior to lay %s out in", map);
		return NULL;
	}
	subs = lf_rmb_block_get_subrecords(source, &n_subs);
	data = lf_rmb_block_get_building_data(source, &n_data);

	/* one building at the block's origin: the hall, without its people */
	name = g_strdup_printf("LFPVP%.3s.RMB", map);
	block = lf_rmb_block_new_empty(name);
	lf_rmb_block_set_subrecord_count(block, 1);
	sub = &g_array_index(block->subrecords, LfRmbSubRecord, 0);
	sub->interior_header = subs[record].interior_header;
	sub->interior_header.num_people_records = 0;
	block->building_data[0].building_type = record < n_data ? data[record].building_type : LF_BUILDING_TYPE_HOUSE1;
	part = lf_rmb_block_get_part(block, 0, LF_RMB_BLOCK_PART_INTERIOR);
	lf_rmb_part_copy_into(part, lf_rmb_block_get_part(source, record, LF_RMB_BLOCK_PART_INTERIOR));
	g_array_set_size(part->people, 0);
	return block;
}

/* LfWorldCustomInteriorFunc for "pvp:MAP:ID" */
static LfRmbBlock *
build_map(
	LfWorld      *world,
	const gchar  *key,
	guint        *out_record,
	gchar       **out_name,
	GError      **error,
	gpointer      user_data
){
	g_autofree gchar *room = NULL;
	g_autofree gchar *map = NULL;
	LfBlocksFile *blocks;

	(void)user_data;
	room = g_strconcat("interior:custom:", key, NULL);
	if (!lf_pvp_room_key_parse(room, &map, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "\"%s\" is no match map", key);
		return NULL;
	}
	blocks = lf_world_get_blocks(world);
	if (blocks == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no blocks archive for the match map");
		return NULL;
	}
	*out_record = 0;
	if (out_name != NULL)
		*out_name = g_strdup(LF_TR("The Field of Honour"));
	return lf_pvp_game_build_map_block(blocks, map, error);
}

/* ------------------------------------------------------------------ */
/* Small things                                                       */

static void
post(
	LfPvpGame   *self,
	const gchar *line
){
	if (self->session != NULL && line != NULL && line[0] != '\0')
		lf_session_post_message_for(self->session, line, 5.0);
}

static guint64
rival_entity(
	LfPvpGame *self,
	guint64    load_id
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_hash_table_iter_init(&iter, self->rivals);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (lf_entity_get_load_id(LF_ENTITY(value)) == load_id)
			return *(guint64 *)key;
	return 0;
}

static void
drop_rivals(LfPvpGame *self)
{
	GHashTableIter iter;
	gpointer value;
	LfEntityManager *entities;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	g_hash_table_iter_init(&iter, self->rivals);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (entities != NULL)
			lf_entity_manager_remove(entities, LF_ENTITY(value));
	g_hash_table_remove_all(self->rivals);
}

/* ------------------------------------------------------------------ */
/* Events                                                             */

static gchar *
objective_line(
	const gchar *name,
	const gchar *what,
	gint         side
){
	if (g_strcmp0(what, "flag-taken") == 0)
		return g_strdup_printf(LF_TR("%s takes the flag of side %d."), name, side + 1);
	if (g_strcmp0(what, "flag-dropped") == 0)
		return g_strdup_printf(LF_TR("%s drops the flag of side %d."), name, side + 1);
	if (g_strcmp0(what, "flag-returned") == 0)
		return g_strdup_printf(LF_TR("The flag of side %d is home again."), side + 1);
	if (g_strcmp0(what, "flag-captured") == 0)
		return g_strdup_printf(LF_TR("%s captures a flag for side %d!"), name, side + 1);
	if (g_strcmp0(what, "node-taken") == 0)
		return g_strdup_printf(LF_TR("%s takes a well for side %d."), name, side + 1);
	if (g_strcmp0(what, "gate-broken") == 0)
		return g_strdup_printf(LF_TR("%s breaks a gate of the keep!"), name);
	if (g_strcmp0(what, "banner-taken") == 0)
		return g_strdup_printf(LF_TR("%s takes the keep's banner!"), name);
	return NULL;
}

static void
on_event(
	LfOnlinePvp *pvp,
	gint         kind,
	const gchar *name,
	const gchar *text,
	gint         number,
	gpointer     user_data
){
	LfPvpGame *self;
	g_autofree gchar *line = NULL;

	(void)pvp;
	self = (LfPvpGame *)user_data;
	switch ((LfPvpEventKind)kind) {
	case LF_PVP_EVENT_REFUSED:
		line = g_strdup(text);
		break;
	case LF_PVP_EVENT_DUEL_ASKED:
		line = g_strdup_printf(LF_TR("You challenge %s to a duel."), name);
		break;
	case LF_PVP_EVENT_DUEL_CHALLENGED:
		line = g_strdup_printf(LF_TR("%s challenges you to a duel (/duel accept or /duel decline)."), name);
		break;
	case LF_PVP_EVENT_DUEL_DECLINED:
		line = g_strdup_printf(LF_TR("No duel with %s (%s)."), name, text);
		break;
	case LF_PVP_EVENT_DUEL_START:
		line = g_strdup_printf(LF_TR("The duel with %s begins in %d seconds."), name, number);
		break;
	case LF_PVP_EVENT_DUEL_WON:
		line = g_strdup_printf(LF_TR("You won the duel against %s."), name);
		break;
	case LF_PVP_EVENT_DUEL_LOST:
		line = g_strdup_printf(LF_TR("You lost the duel against %s."), name);
		break;
	case LF_PVP_EVENT_DUEL_DRAW:
		line = g_strdup_printf(LF_TR("The duel with %s is a draw."), name);
		break;
	case LF_PVP_EVENT_QUEUED:
		line = g_strdup_printf(LF_TR("You wait for %s."), text);
		break;
	case LF_PVP_EVENT_UNQUEUED:
		line = g_strdup_printf(LF_TR("You no longer wait (%s)."), text);
		break;
	case LF_PVP_EVENT_MATCH_FOUND:
		line = g_strdup_printf(LF_TR("A match waits for you: %s."), name);
		break;
	case LF_PVP_EVENT_MATCH_START:
		line = number > 0 ? g_strdup_printf(LF_TR("The fight begins in %d seconds."), number)
		                  : g_strdup(LF_TR("Fight!"));
		break;
	case LF_PVP_EVENT_MATCH_OVER:
		line = number == 1 ? g_strdup_printf(LF_TR("Victory (%s)."), text)
		       : (number == 2 ? g_strdup_printf(LF_TR("Defeat (%s)."), text)
		                      : g_strdup_printf(LF_TR("A draw (%s)."), text));
		self->scoreboard = TRUE;
		break;
	case LF_PVP_EVENT_KILLED:
		line = g_strdup_printf(LF_TR("%s falls to %s."), name, text);
		break;
	case LF_PVP_EVENT_OBJECTIVE:
		line = objective_line(name, text, number);
		break;
	case LF_PVP_EVENT_RATING:
		line = g_strdup_printf(LF_TR("Your %s rating changes by %+d."), text, number);
		break;
	case LF_PVP_EVENT_HONOR:
		line = g_strdup_printf(LF_TR("You gain %d honour."), number);
		break;
	case LF_PVP_EVENT_SEASON:
		line = g_strdup_printf(LF_TR("Arena season %d begins."), number);
		break;
	case LF_PVP_EVENT_DESERTER:
		line = g_strdup_printf(LF_TR("You deserted: no queue for %d seconds."), number);
		break;
	case LF_PVP_EVENT_PROTECTED:
		line = number > 0 ? g_strdup_printf(LF_TR("You are protected for %d seconds."), number)
		                  : g_strdup(LF_TR("You are no longer protected."));
		break;
	case LF_PVP_EVENT_LEFT:
		line = g_strdup_printf(LF_TR("%s left the match (%s)."), name, text);
		break;
	case LF_PVP_EVENT_WILD:
		line = g_strdup(number != 0 ? LF_TR("You enter the wild zone: other players may attack you.")
		                            : LF_TR("You leave the wild zone."));
		break;
	default:
		break;
	}
	post(self, line);
}

/* ------------------------------------------------------------------ */
/* Rivals                                                             */

/* the player's blows on a rival go to the server; rivals hurt nobody */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfPvpGame *self;
	guint64 target;
	guint64 attacker;
	guint64 entity;

	self = (LfPvpGame *)user_data;
	if (g_hash_table_size(self->rivals) == 0)
		return FALSE;
	target = (guint64)lf_hook_event_get_int(event, "target-load-id", 0);
	attacker = (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0);
	if (attacker != 0 && rival_entity(self, attacker) != 0) {
		lf_hook_event_set_int(event, "amount", 0);
		return FALSE;
	}
	entity = rival_entity(self, target);
	if (entity == 0)
		return FALSE;
	lf_hook_event_set_int(event, "amount", 0);
	if (attacker == LF_ENTITY_PLAYER_LOAD_ID)
		lf_online_world_request(self->world, LF_WORLD_ACTION_ATTACK, entity, NULL, 0);
	return FALSE;
}

/* whether the player body @name in the current room may be a rival */
static gboolean
may_be_rival(
	LfPvpGame   *self,
	const gchar *name
){
	const gchar *room;
	const gchar *match;
	const gchar *opponent;

	room = lf_online_client_get_room(self->client);
	match = lf_online_pvp_get_match_room(self->pvp);
	if (match != NULL)
		return g_strcmp0(room, match) == 0 && lf_online_pvp_get_phase(self->pvp) == LF_PVP_PHASE_RUNNING;
	opponent = lf_online_pvp_get_duel_opponent(self->pvp);
	if (lf_online_pvp_get_duel_phase(self->pvp) == LF_PVP_DUEL_FIGHTING)
		return g_strcmp0(opponent, name) == 0;
	return lf_online_pvp_is_wild(self->pvp);
}

static void
follow_rivals(
	LfPvpGame *self,
	LfSession *session
){
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GHashTable) seen = NULL;
	LfEntityManager *entities;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint64 own;
	guint i;

	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return;
	own = lf_online_client_get_entity_id(self->client);
	seen = g_hash_table_new(g_int64_hash, g_int64_equal);
	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		gdouble pos[3];
		gdouble yaw;
		guint32 flags;
		guint64 *id;
		LfEnemy *rival;
		gfloat feet[3];

		id = &g_array_index(ids, guint64, i);
		if (*id == own ||
		    !lf_online_client_get_entity(self->client, *id, &kind, &name, pos, &yaw, &flags) ||
		    kind != LF_ONLINE_ENTITY_PLAYER || !may_be_rival(self, name))
			continue;
		feet[0] = (gfloat)pos[0];
		feet[1] = (gfloat)pos[1];
		feet[2] = (gfloat)pos[2];
		rival = (LfEnemy *)g_hash_table_lookup(self->rivals, id);
		if (rival == NULL) {
			g_autoptr(GError) error = NULL;

			rival = lf_entity_manager_spawn_enemy(entities, LF_PVP_RIVAL_MOBILE, feet, &error);
			if (rival == NULL) {
				g_debug("pvp: no puppet for %s: %s", name, error->message);
				continue;
			}
			lf_enemy_set_hostile(rival, FALSE);
			lf_entity_set_name(LF_ENTITY(rival), name);
			/* a rival's puppet carries nothing and is never the world's */
			lf_item_collection_clear(lf_entity_get_items(LF_ENTITY(rival)));
			lf_entity_set_gold(LF_ENTITY(rival), 0);
			lf_entity_set_saved(LF_ENTITY(rival), FALSE);
			g_object_set_data(G_OBJECT(rival), LF_PVP_RIVAL_KEY, GINT_TO_POINTER(1));
			g_hash_table_insert(self->rivals, g_memdup2(id, sizeof(*id)), rival);
		}
		lf_entity_set_position(LF_ENTITY(rival), feet);
		lf_entity_set_yaw(LF_ENTITY(rival), (gfloat)yaw);
		g_hash_table_add(seen, id);
	}
	/* players gone, or no longer to be struck, lose their puppets */
	g_hash_table_iter_init(&iter, self->rivals);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_hash_table_contains(seen, key))
			continue;
		lf_entity_manager_remove(entities, LF_ENTITY(value));
		g_hash_table_iter_remove(&iter);
	}
}

/* ------------------------------------------------------------------ */
/* The match map                                                      */

static void
follow_map(
	LfPvpGame *self,
	LfSession *session
){
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	const gchar *room;
	const gchar *custom;

	world = lf_session_get_world(session);
	if (world == NULL)
		return;
	if (!self->builder) {
		lf_world_set_custom_interior_func(world, LF_PVP_INTERIOR_PREFIX, build_map, NULL, NULL);
		self->builder = TRUE;
	}
	room = lf_online_pvp_get_match_room(self->pvp);
	custom = lf_world_get_custom_interior(world);

	/* --- a match: its map, once per match --- */
	if (room != NULL && lf_online_pvp_get_phase(self->pvp) != LF_PVP_PHASE_OVER) {
		const gchar *key;

		key = room + strlen("interior:custom:");
		if (g_strcmp0(custom, key) == 0 || g_strcmp0(self->entered, room) == 0)
			return;
		g_free(self->entered);
		self->entered = g_strdup(room);
		if (!lf_world_enter_custom_interior(world, key, &error)) {
			g_autofree gchar *line = NULL;

			line = g_strdup_printf(LF_TR("You cannot reach the match: %s"), error->message);
			post(self, line);
		}
		return;
	}
	/* --- no match (or it is over and gone): out of a match map --- */
	if (room == NULL && custom != NULL && g_str_has_prefix(custom, LF_PVP_INTERIOR_PREFIX ":")) {
		g_clear_pointer(&self->entered, g_free);
		if (!lf_world_exit_interior(world, &error))
			g_warning("pvp: leaving the match map: %s", error->message);
	}
	if (room == NULL)
		g_clear_pointer(&self->entered, g_free);
}

/* ------------------------------------------------------------------ */
/* The session                                                        */

static void
detach(LfPvpGame *self)
{
	if (self->session != NULL) {
		LfMacroRunner *runner;
		LfWorld *world;

		drop_rivals(self);
		runner = lf_macro_runner_get_for_session(self->session);
		if (runner != NULL)
			lf_macro_runner_unregister_owner(runner, LF_PVP_SLASH_OWNER);
		world = lf_session_get_world(self->session);
		if (world != NULL && self->builder)
			lf_world_set_custom_interior_func(world, LF_PVP_INTERIOR_PREFIX, NULL, NULL, NULL);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect(self->hooks, self->damage_id);
		g_clear_object(&self->hooks);
	}
	self->commands = FALSE;
	self->builder = FALSE;
	g_clear_pointer(&self->entered, g_free);
}

static void
attach(
	LfPvpGame *self,
	LfSession *session
){
	detach(self);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	/* late: after the rules changed the amount, before it is applied */
	self->damage_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DAMAGE, on_damage, self, NULL,
	                                      LF_HOOK_PRIORITY_LATE);
}

void
lf_pvp_game_update(
	LfPvpGame   *self,
	LfSession   *session,
	LfUiManager *ui
){
	g_return_if_fail(self != NULL);

	if (session == NULL) {
		detach(self);
		return;
	}
	if (session != self->session)
		attach(self, session);
	if (!self->commands && lf_macro_runner_get_for_session(session) != NULL) {
		lf_pvp_game_register_commands(lf_macro_runner_get_for_session(session), self->pvp);
		self->commands = TRUE;
	}
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE) {
		drop_rivals(self);
		return;
	}
	follow_map(self, session);
	follow_rivals(self, session);
	if (self->scoreboard && ui != NULL) {
		self->scoreboard = FALSE;
		if (!lf_ui_windows_any_open(ui))
			lf_ui_pvp_window_open(ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD);
	}
}

LfEnemy *
lf_pvp_game_get_rival(
	LfPvpGame *self,
	guint64    entity
){
	g_return_val_if_fail(self != NULL, NULL);
	return (LfEnemy *)g_hash_table_lookup(self->rivals, &entity);
}

guint
lf_pvp_game_get_rival_count(LfPvpGame *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return g_hash_table_size(self->rivals);
}

/* ------------------------------------------------------------------ */
/* Slash commands                                                     */

static gboolean
not_online(GError **error)
{
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", LF_TR("You are not playing on a realm."));
	return FALSE;
}

static gboolean
cmd_pvp(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	g_auto(GStrv) words = NULL;
	g_autofree gchar *trimmed = NULL;
	LfOnlinePvp *pvp;
	const gchar *first;
	const gchar *second;
	gint mode;

	(void)runner;
	pvp = LF_ONLINE_PVP(user_data);
	trimmed = g_strstrip(g_strdup(argument != NULL ? argument : ""));
	words = g_strsplit(trimmed, " ", 3);
	first = words[0] != NULL ? words[0] : "";
	second = first[0] != '\0' && words[1] != NULL ? words[1] : "";

	if (g_strcmp0(command, "duel") == 0) {
		if (first[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
			            LF_TR("/duel NAME | accept [NAME] | decline [NAME] | forfeit | block | allow"));
			return FALSE;
		}
		if (g_strcmp0(first, "accept") == 0)
			return lf_online_pvp_command(pvp, LF_PVP_COMMAND_DUEL_ACCEPT, second, NULL, 0) || not_online(error);
		if (g_strcmp0(first, "decline") == 0)
			return lf_online_pvp_command(pvp, LF_PVP_COMMAND_DUEL_DECLINE, second, NULL, 0) || not_online(error);
		if (g_strcmp0(first, "forfeit") == 0)
			return lf_online_pvp_command(pvp, LF_PVP_COMMAND_DUEL_FORFEIT, NULL, NULL, 0) || not_online(error);
		if (g_strcmp0(first, "block") == 0 || g_strcmp0(first, "allow") == 0)
			return lf_online_pvp_command(pvp, LF_PVP_COMMAND_DUEL_BLOCK, NULL, NULL,
			                             g_strcmp0(first, "block") == 0 ? 1 : 0) || not_online(error);
		return lf_online_pvp_command(pvp, LF_PVP_COMMAND_DUEL, trimmed, NULL, 0) || not_online(error);
	}

	/* --- /pvp --- */
	if (g_strcmp0(first, "queue") == 0) {
		if (!lf_enum_from_nick(LF_TYPE_PVP_MODE, second, &mode)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
			            LF_TR("/pvp queue arena-2v2|arena-3v3|arena-5v5|capture-the-flag|resource-control|siege [party]"));
			return FALSE;
		}
		return lf_online_pvp_command(pvp, LF_PVP_COMMAND_QUEUE, NULL, second,
		                             words[1] != NULL && words[2] != NULL && g_strcmp0(words[2], "party") == 0)
		       || not_online(error);
	}
	if (g_strcmp0(first, "leave") == 0)
		return lf_online_pvp_command(pvp, LF_PVP_COMMAND_LEAVE_QUEUE, NULL, NULL, 0) || not_online(error);
	if (g_strcmp0(first, "desert") == 0)
		return lf_online_pvp_command(pvp, LF_PVP_COMMAND_LEAVE_MATCH, NULL, NULL, 0) || not_online(error);
	if (g_strcmp0(first, "score") == 0)
		return lf_online_pvp_command(pvp, LF_PVP_COMMAND_SCOREBOARD, NULL, NULL, 0) || not_online(error);
	if (g_strcmp0(first, "ratings") == 0) {
		if (second[0] != '\0' && !lf_enum_from_nick(LF_TYPE_PVP_MODE, second, &mode)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s", LF_TR("/pvp ratings [arena-2v2|arena-3v3|arena-5v5]"));
			return FALSE;
		}
		return lf_online_pvp_command(pvp, LF_PVP_COMMAND_RATINGS, NULL, second, 0) || not_online(error);
	}
	return lf_online_pvp_command(pvp, LF_PVP_COMMAND_STATE, NULL, NULL, 0) || not_online(error);
}

static const struct {
	const gchar *name;
	const gchar *help;
} pvp_commands[] = {
	{ "duel", "/duel NAME | accept [NAME] | decline [NAME] | forfeit | block | allow: duels" },
	{ "pvp", "/pvp [queue MODE [party] | leave | desert | score | ratings [BRACKET]]: arenas and battlegrounds" },
};

void
lf_pvp_game_register_commands(
	LfMacroRunner *runner,
	LfOnlinePvp   *pvp
){
	guint i;

	g_return_if_fail(LF_IS_MACRO_RUNNER(runner));
	g_return_if_fail(LF_IS_ONLINE_PVP(pvp));

	lf_macro_runner_unregister_owner(runner, LF_PVP_SLASH_OWNER);
	for (i = 0; i < G_N_ELEMENTS(pvp_commands); i++) {
		g_autoptr(GError) error = NULL;

		if (!lf_macro_runner_register_command(runner, pvp_commands[i].name, pvp_commands[i].help,
		                                      LF_PVP_SLASH_OWNER, cmd_pvp, g_object_ref(pvp),
		                                      g_object_unref, &error))
			g_debug("pvp: /%s: %s", pvp_commands[i].name, error->message);
	}
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

LfPvpGame *
lf_pvp_game_new(LfOnlineClient *client)
{
	LfPvpGame *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = g_new0(LfPvpGame, 1);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	self->pvp = (LfOnlinePvp *)g_object_ref(lf_online_pvp_get_for_client(client));
	self->world = (LfOnlineWorld *)g_object_ref(lf_online_world_get_for_client(client));
	self->rivals = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->event_id = g_signal_connect(self->pvp, "event", G_CALLBACK(on_event), self);
	return self;
}

void
lf_pvp_game_free(LfPvpGame *self)
{
	if (self == NULL)
		return;
	detach(self);
	g_clear_signal_handler(&self->event_id, self->pvp);
	g_clear_object(&self->pvp);
	g_clear_object(&self->world);
	if (self->client != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
	g_hash_table_unref(self->rivals);
	g_free(self);
}
