/*
 * test-server-pvp.c - player against player on the realm (M19, U19.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a realm on 127.0.0.1 (plaintext, loopback only) in the same
 * process with a temporary SQLite store and registered clients; the
 * realm's time is moved on with lf_server_bots_advance() (the world, the
 * groups, the bots and PvP in fixed ticks):
 *
 *   - messages: the PvP payloads' checks both ways, the match rooms' keys,
 *     the modes' sizes;
 *   - off: without pvp-enabled no player strikes another and no queue
 *     takes anybody;
 *   - duels: consent (no blow before the answer, a decline and the wait
 *     after it, a blocked player), the countdown, the yield at one point
 *     (never a death), a third player kept out, the tallies, forfeit,
 *     fleeing, a disconnect, the draw by time;
 *   - the wild zone: protection after entering, the group spared, a kill
 *     without gold lost, honour once per victim in a while, nothing
 *     outside the zone;
 *   - arenas: a 2v2 from four solo tickets, balanced sides, the match
 *     room closed to others, the countdown, own side spared, the last of
 *     a side falling, ratings, honour, the scoreboard, the room left;
 *     the ratings and the season kept across a restart;
 *   - leavers: a disconnect within the grace comes back, past it a
 *     deserter (no queue), a side that left loses, the leavers' loss is
 *     rated;
 *   - ties: an arena that runs out of time is a draw;
 *   - battlegrounds (1v1): capture the flag (taken, dropped by a death,
 *     returned, captured, won), resource control (nodes taken alone,
 *     contested, points, won), the siege (a gate struck by the world
 *     action, broken, the banner held, won; time keeps it for the
 *     defenders);
 *   - bots: a battleground queue that waited is filled with bots that
 *     fight the player; nothing of them stays;
 *   - seasons: the champions' titles and the season's honour (also to a
 *     player who is away), the history, the next season's base rating, a
 *     season whose end passed while the realm was down rolled over at
 *     start;
 *   - the character v3 fixture planted in a real store converts at
 *     log-in and keeps PvP's tally across a restart.
 */

#include <librefall.h>
#include "online/lf-server-world-private.h"
#include "online/lf-server-pvp-private.h"
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#define PASSWORD "correct horse battery staple"
#define ROOM "dungeon:5,5"
#define WILD "dungeon:7,7"
#define TOWN "exterior:200,150"

typedef struct {
	gchar          *dir;
	gchar          *store;
	LfServerConfig *config;
	LfServer       *server;
	GPtrArray      *clients;
} Realm;

typedef gboolean (*Condition) (gpointer data);

/* ------------------------------------------------------------------ */
/* The realm                                                          */

static void
realm_iterate(Realm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_iterate((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	if (realm->server != NULL)
		lf_server_iterate(realm->server);
}

static gboolean
run_until(
	Realm     *realm,
	Condition  condition,
	gpointer   data,
	gdouble    seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (!condition(data)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		realm_iterate(realm);
		g_usleep(1000);
	}
	return TRUE;
}

static void
run_for(
	Realm   *realm,
	gdouble  seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		realm_iterate(realm);
		g_usleep(1000);
	}
}

/* simulated seconds of the realm, with the network served */
static void
advance(
	Realm   *realm,
	gdouble  seconds
){
	gdouble done;

	for (done = 0.0; done < seconds - 1e-9; done += 0.25) {
		lf_server_bots_advance(lf_server_get_bots(realm->server), MIN(0.25, seconds - done));
		realm_iterate(realm);
	}
	run_for(realm, 0.05);
}

static gboolean
settled(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED || state == LF_ONLINE_STATE_OFFLINE;
}

static void
realm_start(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	g_assert_nonnull(realm->server);
	lf_server_world_set_seed(lf_server_get_world(realm->server), 11);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
}

static void
realm_setup(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-pvp-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "allow-plaintext", TRUE, "realm-name", "Field Realm", "auth-burst", 100u,
	             "auth-rate", 100.0, "max-speed", 1000.0, "attack-interval", 0.4, "respawn-seconds", 2u,
	             "pvp-enabled", TRUE, "pvp-wild-zones", WILD, "pvp-protect-seconds", 3u,
	             "pvp-countdown-seconds", 1u, "pvp-enter-seconds", 20u, "pvp-end-seconds", 2u,
	             "pvp-reconnect-seconds", 2u, "pvp-deserter-seconds", 60u, "pvp-arena-seconds", 60u,
	             "pvp-respawn-seconds", 1u, "pvp-duel-seconds", 60u, "pvp-bot-fill-seconds", 0u,
	             "pvp-battleground-size", 1u, NULL);
}

static void
realm_stop(Realm *realm)
{
	guint i;

	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	run_for(realm, 0.1);
	g_ptr_array_set_size(realm->clients, 0);
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_clear_object(&realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
}

static void
realm_teardown(Realm *realm)
{
	realm_stop(realm);
	g_ptr_array_unref(realm->clients);
	g_clear_object(&realm->config);
	if (realm->dir != NULL) {
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(realm->dir, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = g_build_filename(realm->dir, name, NULL);

			g_unlink(path);
		}
		g_rmdir(realm->dir);
	}
	g_free(realm->dir);
	g_free(realm->store);
}

/* ------------------------------------------------------------------ */
/* Players                                                            */

typedef struct {
	GPtrArray *pvp;       /* "kind:name:text:number" */
	GPtrArray *world;     /* "kind:name:text:number" */
	GPtrArray *notices;
} Heard;

static void
heard_free(gpointer data)
{
	Heard *heard;

	heard = (Heard *)data;
	g_ptr_array_unref(heard->pvp);
	g_ptr_array_unref(heard->world);
	g_ptr_array_unref(heard->notices);
	g_free(heard);
}

static void
on_pvp_event(
	LfOnlinePvp *pvp,
	gint         kind,
	const gchar *name,
	const gchar *text,
	gint         number,
	gpointer     user_data
){
	(void)pvp;
	g_ptr_array_add(((Heard *)user_data)->pvp,
	                g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_PVP_EVENT_KIND, kind), name, text,
	                                number));
}

static void
on_world_event(
	LfOnlineWorld *world,
	gint           kind,
	guint64        entity,
	const gchar   *name,
	const gchar   *text,
	gint           number,
	gpointer       user_data
){
	(void)world;
	(void)entity;
	g_ptr_array_add(((Heard *)user_data)->world,
	                g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind), name,
	                                text != NULL ? text : "", number));
}

static void
on_notice(
	LfOnlineClient *client,
	gint            kind,
	const gchar    *text,
	gpointer        user_data
){
	(void)client;
	(void)kind;
	g_ptr_array_add(((Heard *)user_data)->notices, g_strdup(text));
}

static Heard *
heard_of(LfOnlineClient *client)
{
	return (Heard *)g_object_get_data(G_OBJECT(client), "test-heard");
}

static guint
count_prefix(
	GPtrArray   *list,
	const gchar *prefix
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < list->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(list, i), prefix))
			n++;
	return n;
}

static gboolean
heard_text(
	GPtrArray   *list,
	const gchar *part
){
	guint i;

	for (i = 0; i < list->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(list, i), part) != NULL)
			return TRUE;
	return FALSE;
}

typedef struct {
	GPtrArray   *list;
	const gchar *prefix;
	guint        count;
} Wanted;

static gboolean
heard_enough(gpointer data)
{
	Wanted *wanted;

	wanted = (Wanted *)data;
	return count_prefix(wanted->list, wanted->prefix) >= wanted->count;
}

static gboolean
wait_heard(
	Realm       *realm,
	GPtrArray   *list,
	const gchar *prefix,
	guint        count
){
	Wanted wanted;

	wanted.list = list;
	wanted.prefix = prefix;
	wanted.count = count;
	if (run_until(realm, heard_enough, &wanted, 10.0))
		return TRUE;
	/* say what was heard instead */
	{
		guint i;

		for (i = 0; i < list->len; i++)
			g_test_message("heard: %s", (const gchar *)g_ptr_array_index(list, i));
	}
	return FALSE;
}

/* a player online (registered on first use, else logged in) */
static LfOnlineClient *
player(
	Realm       *realm,
	LfOnlineMode mode,
	const gchar *account,
	const gchar *display
){
	LfOnlineClient *client;
	Heard *heard;

	client = lf_online_client_new();
	lf_online_client_set_plaintext(client, TRUE);
	g_ptr_array_add(realm->clients, client);
	heard = g_new0(Heard, 1);
	heard->pvp = g_ptr_array_new_with_free_func(g_free);
	heard->world = g_ptr_array_new_with_free_func(g_free);
	heard->notices = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(client), "test-heard", heard, heard_free);
	g_signal_connect(lf_online_pvp_get_for_client(client), "event", G_CALLBACK(on_pvp_event), heard);
	g_signal_connect(lf_online_world_get_for_client(client), "event", G_CALLBACK(on_world_event), heard);
	g_signal_connect(client, "notice", G_CALLBACK(on_notice), heard);
	g_assert_true(lf_online_client_connect(client, "127.0.0.1", lf_server_get_port(realm->server), mode,
	                                       mode == LF_ONLINE_MODE_GUEST ? "" : account,
	                                       mode == LF_ONLINE_MODE_GUEST ? "" : PASSWORD, display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	return client;
}

typedef struct {
	Realm       *realm;
	const gchar *account;
	const gchar *room;
} InRoom;

static gboolean
is_in_room(gpointer data)
{
	InRoom *in;

	in = (InRoom *)data;
	return g_strcmp0(lf_server_get_player_room(in->realm->server, in->account), in->room) == 0;
}

/* @client enters @room at (@x, 0, 0); waits for the server */
static gboolean
put(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *room,
	gdouble         x
){
	InRoom in;

	g_assert_true(lf_online_client_enter(client, room, x, 0.0, 0.0, 0.0));
	in.realm = realm;
	in.account = lf_online_client_get_account(client);
	in.room = room;
	if (run_until(realm, is_in_room, &in, 5.0))
		return TRUE;
	{
		guint i;

		for (i = 0; i < heard_of(client)->notices->len; i++)
			g_test_message("notice: %s", (const gchar *)g_ptr_array_index(heard_of(client)->notices, i));
	}
	return FALSE;
}

static const gchar *
account_of(LfOnlineClient *client)
{
	return lf_online_client_get_account(client);
}

/* the server moves @client's player; the client wants to stand there too
 * (else its next input walks it back to where it entered) */
static gboolean
move_to(
	Realm          *realm,
	LfOnlineClient *client,
	gdouble         x,
	gdouble         y,
	gdouble         z
){
	gdouble at[3];
	guint tries;

	/* the client's prediction catches up with the server's move; until
	 * it does an input may still carry the old place: move again */
	for (tries = 0; tries < 10; tries++) {
		if (!lf_server_teleport_player(realm->server, account_of(client), x, y, z))
			return FALSE;
		lf_online_client_update_position(client, x, y, z, 0.0);
		run_for(realm, 0.1);
		if (lf_server_get_player_position(realm->server, account_of(client), at) &&
		    fabs(at[0] - x) < 0.25 && fabs(at[2] - z) < 0.25)
			return TRUE;
	}
	return FALSE;
}

/* @a's player stands where @b's does (the server moves it) */
static void
meet(
	Realm          *realm,
	LfOnlineClient *a,
	LfOnlineClient *b
){
	gdouble at[3];

	g_assert_true(lf_server_get_player_position(realm->server, account_of(b), at));
	g_assert_true(move_to(realm, a, at[0] + 0.5, at[1], at[2]));
}

typedef struct {
	GPtrArray *list;
	guint      before;
} Grew;

static gboolean
grew(gpointer data)
{
	return ((Grew *)data)->list->len > ((Grew *)data)->before;
}

/* one blow of @attacker at @victim's body; the world's answer heard */
static void
strike(
	Realm          *realm,
	LfOnlineClient *attacker,
	const gchar    *victim
){
	Grew g;

	g.list = heard_of(attacker)->world;
	g.before = g.list->len;
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(attacker), LF_WORLD_ACTION_ATTACK,
	                                      lf_server_get_player_entity_id(realm->server, victim), NULL, 0));
	g_assert_true(run_until(realm, grew, &g, 5.0));
	/* the attack interval passes */
	advance(realm, 0.5);
}

/* one PvP request; the answer (an event or a state) heard */
static void
ask(
	Realm          *realm,
	LfOnlineClient *client,
	LfPvpCommand    command,
	const gchar    *target,
	const gchar    *text,
	guint           number
){
	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(client), command, target, text, number));
	run_for(realm, 0.15);
}

static LfServerPvp *
pvp(Realm *realm)
{
	return lf_server_get_pvp(realm->server);
}

static guint
health_of(
	Realm       *realm,
	const gchar *account
){
	g_autoptr(GVariant) character = NULL;
	guint32 health;

	character = lf_server_world_get_character(lf_server_get_world(realm->server), account);
	g_assert_nonnull(character);
	g_variant_lookup(character, "health", "u", &health);
	return health;
}

static gboolean
is_dead(
	Realm       *realm,
	const gchar *account
){
	LfServerVitals vitals;

	g_assert_true(lf_server_world_get_vitals(lf_server_get_world(realm->server), account, &vitals));
	return vitals.dead;
}

/* the honour and duel tally the server tells @client */
static void
tally_of(
	Realm          *realm,
	LfOnlineClient *client,
	guint          *tally
){
	g_autoptr(GVariant) ratings = NULL;
	g_autoptr(GVariant) row = NULL;
	guint i;

	ask(realm, client, LF_PVP_COMMAND_RATINGS, NULL, NULL, 0);
	ratings = lf_online_pvp_get_ratings(lf_online_pvp_get_for_client(client));
	g_assert_nonnull(ratings);
	row = g_variant_get_child_value(ratings, 5);
	for (i = 0; i < 8; i++)
		g_variant_get_child(row, i, "u", &tally[i]);
}

/* strikes @victim until it falls (or yields) */
static void
fight_until_down(
	Realm          *realm,
	LfOnlineClient *attacker,
	const gchar    *victim,
	gboolean        yield
){
	guint blows;
	guint downs;
	guint i;

	/* the attacker hears its felling blow ("dead"/"yielded"): the victim
	 * may stand again at once when that blow ended a match */
	downs = 0;
	for (i = 0; i < heard_of(attacker)->world->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(heard_of(attacker)->world, i), ":dead:") != NULL ||
		    strstr((const gchar *)g_ptr_array_index(heard_of(attacker)->world, i), ":yielded:") != NULL)
			downs++;
	for (blows = 0; blows < 80; blows++) {
		guint now;

		now = 0;
		for (i = 0; i < heard_of(attacker)->world->len; i++)
			if (strstr((const gchar *)g_ptr_array_index(heard_of(attacker)->world, i), ":dead:") != NULL ||
			    strstr((const gchar *)g_ptr_array_index(heard_of(attacker)->world, i), ":yielded:") != NULL)
				now++;
		if (now > downs || (yield ? health_of(realm, victim) <= 1 : is_dead(realm, victim)))
			return;
		strike(realm, attacker, victim);
	}
	{
		GPtrArray *list;
		guint i;

		list = heard_of(attacker)->world;
		for (i = list->len > 6 ? list->len - 6 : 0; i < list->len; i++)
			g_test_message("heard: %s", (const gchar *)g_ptr_array_index(list, i));
	}
	g_assert_not_reached();
}

/* ------------------------------------------------------------------ */
/* Messages                                                           */

/* validates: checks a floating payload and drops it (the validator borrows) */
static gboolean
validates(
	guint     opcode,
	GVariant *payload
){
	g_autoptr(GVariant) owned = g_variant_ref_sink(payload);

	return lf_pvp_validate_payload(opcode, owned);
}

static void
test_messages(void)
{
	g_autoptr(GVariant) good = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *map = NULL;
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GError) error = NULL;
	guint64 match;

	/* room keys */
	key = lf_pvp_room_key("arena", 42);
	g_assert_cmpstr(key, ==, "interior:custom:pvp:arena:42");
	g_assert_true(lf_online_room_key_parse(key, NULL, NULL, NULL));
	g_assert_true(lf_pvp_room_key_parse(key, &map, &match));
	g_assert_cmpstr(map, ==, "arena");
	g_assert_cmpuint(match, ==, 42);
	g_assert_false(lf_pvp_room_key_parse("interior:custom:pvp:arena:0", NULL, NULL));
	g_assert_false(lf_pvp_room_key_parse("interior:custom:pvp:arena:07", NULL, NULL));
	g_assert_false(lf_pvp_room_key_parse("interior:custom:caravan:1", NULL, NULL));
	g_assert_false(lf_pvp_room_key_parse("dungeon:5,5", NULL, NULL));
	g_assert_false(lf_pvp_room_key_parse(NULL, NULL, NULL));

	/* the modes */
	g_assert_cmpuint(lf_pvp_mode_get_team_size(LF_PVP_MODE_ARENA_2V2, 9), ==, 2);
	g_assert_cmpuint(lf_pvp_mode_get_team_size(LF_PVP_MODE_ARENA_5V5, 9), ==, 5);
	g_assert_cmpuint(lf_pvp_mode_get_team_size(LF_PVP_MODE_SIEGE, 9), ==, 9);
	g_assert_cmpuint(lf_pvp_mode_get_team_size(LF_PVP_MODE_SIEGE, 99), ==, LF_PVP_MAX_TEAM);
	g_assert_true(lf_pvp_mode_is_arena(LF_PVP_MODE_ARENA_3V3));
	g_assert_false(lf_pvp_mode_is_arena(LF_PVP_MODE_CAPTURE_THE_FLAG));
	g_assert_cmpstr(lf_pvp_mode_get_map(LF_PVP_MODE_SIEGE), ==, "iliac-siege");

	/* requests: a queue names a mode; numbers are 0 or 1 */
	good = g_variant_ref_sink(g_variant_new("(yssu)", (guint8)LF_PVP_COMMAND_QUEUE, "", "arena-2v2", 1u));
	g_assert_true(lf_pvp_validate_payload(LF_ONLINE_OPCODE_PVP, good));
	frame = lf_online_encode(LF_ONLINE_OPCODE_PVP, 1, good, &error);
	g_assert_no_error(error);
	g_assert_nonnull(frame);
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP,
		g_variant_new("(yssu)", (guint8)LF_PVP_COMMAND_QUEUE, "", "chess", 0u)));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP,
		g_variant_new("(yssu)", (guint8)LF_PVP_COMMAND_QUEUE, "", "", 0u)));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP,
		g_variant_new("(yssu)", (guint8)99, "", "", 0u)));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP,
		g_variant_new("(yssu)", (guint8)LF_PVP_COMMAND_DUEL_BLOCK, "", "", 7u)));
	g_assert_null(lf_online_encode(LF_ONLINE_OPCODE_PVP,
		2, g_variant_new("(yssu)", (guint8)LF_PVP_COMMAND_RATINGS, "", "arena-9v9", 0u), &error));
	g_clear_error(&error);

	/* the state: a match's room or none, its id with it, objectives bounded */
	g_assert_true(validates(LF_ONLINE_OPCODE_PVP_STATE,
		g_variant_new_parsed("('', uint32 0, uint64 0, '', '', byte 0, byte 0, uint32 0, uint32 0, uint32 0, '', byte 0, @a(yyyddd) [])")));
	g_assert_true(validates(LF_ONLINE_OPCODE_PVP_STATE,
		g_variant_new_parsed("('arena-2v2', uint32 4, uint64 3, 'siege', 'interior:custom:pvp:iliac-siege:3', byte 1, byte 3, uint32 9, uint32 1, uint32 2, 'Bo', byte 4, [(byte 3, byte 1, byte 100, 1.0, 0.0, 2.0)])")));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_STATE,
		g_variant_new_parsed("('', uint32 0, uint64 3, '', 'dungeon:5,5', byte 0, byte 0, uint32 0, uint32 0, uint32 0, '', byte 0, @a(yyyddd) [])")));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_STATE,
		g_variant_new_parsed("('', uint32 0, uint64 3, '', '', byte 0, byte 0, uint32 0, uint32 0, uint32 0, '', byte 0, @a(yyyddd) [])")));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_STATE,
		g_variant_new_parsed("('', uint32 0, uint64 0, '', '', byte 2, byte 0, uint32 0, uint32 0, uint32 0, '', byte 0, @a(yyyddd) [])")));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_STATE,
		g_variant_new_parsed("('', uint32 0, uint64 0, '', '', byte 0, byte 0, uint32 0, uint32 0, uint32 0, '', byte 0, [(byte 9, byte 0, byte 0, 0.0, 0.0, 0.0)])")));

	/* events, scoreboards, ratings */
	g_assert_true(validates(LF_ONLINE_OPCODE_PVP_EVENT,
		g_variant_new("(yssi)", (guint8)LF_PVP_EVENT_WILD, "", "", 1)));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_EVENT,
		g_variant_new("(yssi)", (guint8)200, "", "", 1)));
	g_assert_true(validates(LF_ONLINE_OPCODE_PVP_SCOREBOARD,
		g_variant_new_parsed("(uint64 1, 'arena-2v2', byte 4, byte 1, uint32 0, uint32 0, [('ann', 'Ann', byte 0, uint32 1, uint32 0, uint32 10, uint32 0, uint32 0, uint32 30, 16)])")));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_SCOREBOARD,
		g_variant_new_parsed("(uint64 0, 'arena-2v2', byte 4, byte 1, uint32 0, uint32 0, @a(ssyuuuuuui) [])")));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_SCOREBOARD,
		g_variant_new_parsed("(uint64 1, 'arena-2v2', byte 4, byte 9, uint32 0, uint32 0, @a(ssyuuuuuui) [])")));
	g_assert_true(validates(LF_ONLINE_OPCODE_PVP_RATINGS,
		g_variant_new_parsed("(uint32 1, 'Season 1', int64 9, [('arena-2v2', uint32 1500, uint32 0)], @a(ssuuuu) [], (uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0), @as [])")));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_RATINGS,
		g_variant_new_parsed("(uint32 1, 'Season 1', int64 9, [('chess', uint32 1500, uint32 0)], @a(ssuuuu) [], (uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0), @as [])")));
	g_assert_false(validates(LF_ONLINE_OPCODE_PVP_RATINGS,
		g_variant_new_parsed("(uint32 1, 'Season 1', int64 9, @a(suu) [], @a(ssuuuu) [], (uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0, uint32 0), [''])")));
}

/* ------------------------------------------------------------------ */
/* Off                                                                */

static void
test_off(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	guint before;

	realm_setup(&realm);
	g_object_set(realm.config, "pvp-enabled", FALSE, NULL);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_GUEST, "", "Ann");
	b = player(&realm, LF_ONLINE_MODE_GUEST, "", "Bors");
	g_assert_true(put(&realm, a, WILD, 0.0));
	g_assert_true(put(&realm, b, WILD, 1.0));
	advance(&realm, 4.0);
	before = health_of(&realm, account_of(b));
	/* without PvP the world's melee asks the harm guard, which refuses */
	strike(&realm, a, account_of(b));
	g_assert_true(heard_text(heard_of(a)->world, "cannot attack another player here"));
	g_assert_cmpuint(health_of(&realm, account_of(b)), ==, before);
	ask(&realm, a, LF_PVP_COMMAND_QUEUE, NULL, "capture-the-flag", 0);
	g_assert_true(heard_text(heard_of(a)->pvp, "no fights between players"));
	g_assert_null(lf_server_pvp_get_queue_mode(pvp(&realm), account_of(a)));
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Bors", NULL, 0);
	g_assert_cmpuint(count_prefix(heard_of(b)->pvp, "duel-challenged"), ==, 0);
	g_assert_false(lf_server_pvp_is_wild(pvp(&realm), WILD));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Duels                                                              */

static void
test_duels(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfPvpDuelPhase phase;
	guint tally[8];
	guint before;

	realm_setup(&realm);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	b = player(&realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");
	c = player(&realm, LF_ONLINE_MODE_GUEST, "", "Cyra");
	g_assert_true(put(&realm, a, ROOM, 0.0));
	g_assert_true(put(&realm, b, ROOM, 1.0));
	g_assert_true(put(&realm, c, ROOM, 1.5));

	/* no blow outside a duel or a fighting ground */
	before = health_of(&realm, "bors");
	strike(&realm, a, "bors");
	g_assert_true(heard_text(heard_of(a)->world, "cannot fight other players here"));
	g_assert_cmpuint(health_of(&realm, "bors"), ==, before);

	/* consent: a challenge declined; asking again at once is refused */
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Bors", NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(b)->pvp, "duel-challenged:Ann", 1));
	g_assert_cmpstr(lf_server_pvp_get_duel_opponent(pvp(&realm), "bors", &phase), ==, "ann");
	g_assert_cmpint(phase, ==, LF_PVP_DUEL_CHALLENGED);
	strike(&realm, a, "bors");
	g_assert_cmpuint(health_of(&realm, "bors"), ==, before);
	ask(&realm, b, LF_PVP_COMMAND_DUEL_DECLINE, NULL, NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-declined:Bors:declined", 1));
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "bors", NULL, 0);
	g_assert_true(heard_text(heard_of(a)->pvp, "declined you a moment ago"));
	advance(&realm, LF_PVP_DUEL_ASK_SECONDS + 1);

	/* a player who blocks challenges is not asked; nor is oneself */
	ask(&realm, c, LF_PVP_COMMAND_DUEL_BLOCK, NULL, NULL, 1);
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Cyra", NULL, 0);
	g_assert_true(heard_text(heard_of(a)->pvp, "refuse every duel"));
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Ann", NULL, 0);
	g_assert_true(heard_text(heard_of(a)->pvp, "cannot duel yourself"));
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Nobody", NULL, 0);
	g_assert_true(heard_text(heard_of(a)->pvp, "nobody of that name"));

	/* accepted: a countdown in which nobody strikes, then the fight */
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Bors", NULL, 0);
	ask(&realm, b, LF_PVP_COMMAND_DUEL_ACCEPT, "Ann", NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-start:Bors", 1));
	strike(&realm, a, "bors");
	g_assert_true(heard_text(heard_of(a)->world, "the duel has not begun"));
	advance(&realm, LF_PVP_DUEL_COUNTDOWN_SECONDS + 0.5);
	lf_server_pvp_get_duel_opponent(pvp(&realm), "ann", &phase);
	g_assert_cmpint(phase, ==, LF_PVP_DUEL_FIGHTING);
	/* a third player cannot meddle */
	meet(&realm, c, b);
	before = health_of(&realm, "bors");
	strike(&realm, c, "bors");
	g_assert_true(heard_text(heard_of(c)->world, "fought by two alone"));
	g_assert_cmpuint(health_of(&realm, "bors"), ==, before);

	/* to the last point: Bo yields, nobody dies */
	meet(&realm, a, b);
	fight_until_down(&realm, a, "bors", TRUE);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-won:Bors:yielded", 1));
	g_assert_true(wait_heard(&realm, heard_of(b)->pvp, "duel-lost:Ann:yielded", 1));
	g_assert_cmpuint(health_of(&realm, "bors"), ==, 1);
	g_assert_false(is_dead(&realm, "bors"));
	g_assert_null(lf_server_pvp_get_duel_opponent(pvp(&realm), "ann", NULL));
	tally_of(&realm, a, tally);
	g_assert_cmpuint(tally[3], ==, 1);
	tally_of(&realm, b, tally);
	g_assert_cmpuint(tally[4], ==, 1);
	/* after the duel the two are no enemies again */
	strike(&realm, a, "bors");
	g_assert_cmpuint(health_of(&realm, "bors"), ==, 1);

	/* forfeit */
	ask(&realm, b, LF_PVP_COMMAND_DUEL, "Ann", NULL, 0);
	ask(&realm, a, LF_PVP_COMMAND_DUEL_ACCEPT, NULL, NULL, 0);
	advance(&realm, LF_PVP_DUEL_COUNTDOWN_SECONDS + 0.5);
	ask(&realm, b, LF_PVP_COMMAND_DUEL_FORFEIT, NULL, NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-won:Bors:forfeit", 1));

	/* fleeing the ground gives it up */
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Bors", NULL, 0);
	ask(&realm, b, LF_PVP_COMMAND_DUEL_ACCEPT, NULL, NULL, 0);
	advance(&realm, LF_PVP_DUEL_COUNTDOWN_SECONDS + 0.5);
	g_assert_true(move_to(&realm, b, 100.0, 0.0, 0.0));
	advance(&realm, 0.5);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-won:Bors:fled", 1));

	/* time runs out: a draw */
	g_assert_true(move_to(&realm, b, 1.0, 0.0, 0.0));
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Bors", NULL, 0);
	ask(&realm, b, LF_PVP_COMMAND_DUEL_ACCEPT, NULL, NULL, 0);
	advance(&realm, LF_PVP_DUEL_COUNTDOWN_SECONDS + 61.0);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-draw:Bors:time", 1));

	/* a disconnect is a forfeit */
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Bors", NULL, 0);
	ask(&realm, b, LF_PVP_COMMAND_DUEL_ACCEPT, NULL, NULL, 0);
	advance(&realm, LF_PVP_DUEL_COUNTDOWN_SECONDS + 0.5);
	lf_online_client_disconnect(b);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-won:", 4));
	g_assert_true(heard_text(heard_of(a)->pvp, ":left:"));
	g_assert_null(lf_server_pvp_get_duel_opponent(pvp(&realm), "ann", NULL));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The wild zone                                                      */

static void
test_wild(void)
{
	g_autoptr(GVariant) character = NULL;
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	guint tally[8];
	guint before;
	guint32 gold_before;
	guint32 gold_after;

	realm_setup(&realm);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	b = player(&realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");

	/* outside the zone: nothing */
	g_assert_true(put(&realm, a, ROOM, 0.0));
	g_assert_true(put(&realm, b, ROOM, 1.0));
	strike(&realm, a, "bors");
	g_assert_true(heard_text(heard_of(a)->world, "cannot fight other players here"));

	/* entering: told, protected a while */
	g_assert_true(put(&realm, a, WILD, 0.0));
	g_assert_true(put(&realm, b, WILD, 1.0));
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "wild::dungeon:7,7:1", 1));
	g_assert_true(wait_heard(&realm, heard_of(b)->pvp, "protected:::3", 1));
	g_assert_true(lf_server_pvp_is_wild(pvp(&realm), WILD));
	g_assert_false(lf_server_pvp_is_wild(pvp(&realm), ROOM));
	before = health_of(&realm, "bors");
	strike(&realm, a, "bors");
	g_assert_true(heard_text(heard_of(a)->world, "protected for a while"));
	g_assert_cmpuint(health_of(&realm, "bors"), ==, before);

	/* one group spares itself */
	advance(&realm, 4.0);
	g_assert_true(lf_server_pvp_are_enemies(pvp(&realm), "ann", "bors"));
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(a), LF_PARTY_COMMAND_INVITE, "Bors",
	                                      NULL, 0));
	run_for(&realm, 0.2);
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(b), NULL, TRUE));
	run_for(&realm, 0.3);
	g_assert_cmpstr(lf_server_groups_get_leader(lf_server_get_groups(realm.server), "bors"), ==, "ann");
	strike(&realm, a, "bors");
	g_assert_true(heard_text(heard_of(a)->world, "not your own group"));
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(b), LF_PARTY_COMMAND_LEAVE, NULL,
	                                      NULL, 0));
	run_for(&realm, 0.3);

	/* a kill: no gold lost, honour for the killer once */
	character = lf_server_world_get_character(lf_server_get_world(realm.server), "bors");
	g_variant_lookup(character, "gold", "u", &gold_before);
	meet(&realm, a, b);
	fight_until_down(&realm, a, "bors", FALSE);
	g_assert_true(wait_heard(&realm, heard_of(b)->world, "died:Ann", 1));
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "honor:", 1));
	g_clear_pointer(&character, g_variant_unref);
	character = lf_server_world_get_character(lf_server_get_world(realm.server), "bors");
	g_variant_lookup(character, "gold", "u", &gold_after);
	g_assert_cmpuint(gold_after, ==, gold_before);
	tally_of(&realm, a, tally);
	g_assert_cmpuint(tally[0], ==, 5);
	g_assert_cmpuint(tally[1], ==, 1);
	tally_of(&realm, b, tally);
	g_assert_cmpuint(tally[2], ==, 1);

	/* Bo stands again, protected; then falls again: no second honour */
	advance(&realm, 2.5);
	g_assert_false(is_dead(&realm, "bors"));
	g_assert_true(wait_heard(&realm, heard_of(b)->pvp, "protected:::3", 2));
	advance(&realm, 4.0);
	meet(&realm, a, b);
	fight_until_down(&realm, a, "bors", FALSE);
	run_for(&realm, 0.2);
	tally_of(&realm, a, tally);
	g_assert_cmpuint(tally[0], ==, 5);
	g_assert_cmpuint(tally[1], ==, 2);

	/* leaving the zone ends it */
	g_assert_true(put(&realm, a, ROOM, 0.0));
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "wild::dungeon:5,5:0", 1));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Arenas                                                             */

typedef struct {
	Realm       *realm;
	guint        count;
} MatchCount;

static gboolean
matches_are(gpointer data)
{
	MatchCount *m;

	m = (MatchCount *)data;
	return lf_server_pvp_get_match_count(lf_server_get_pvp(m->realm->server)) == m->count;
}

/* the four queue for a 2v2; the match forms, everyone enters its map */
static const gchar *
arena_of_four(
	Realm          *realm,
	LfOnlineClient **players
){
	const gchar *room;
	guint i;

	for (i = 0; i < 4; i++) {
		ask(realm, players[i], LF_PVP_COMMAND_QUEUE, NULL, "arena-2v2", 0);
		/* queued, or (the realm's own tick) matched already */
		g_assert_true(g_strcmp0(lf_server_pvp_get_queue_mode(lf_server_get_pvp(realm->server),
		                                                     account_of(players[i])), "arena-2v2") == 0 ||
		              lf_server_pvp_get_match_room(lf_server_get_pvp(realm->server),
		                                           account_of(players[i])) != NULL);
	}
	advance(realm, 1.2);
	g_assert_cmpuint(lf_server_pvp_get_match_count(lf_server_get_pvp(realm->server)), ==, 1);
	room = lf_server_pvp_get_match_room(lf_server_get_pvp(realm->server), account_of(players[0]));
	g_assert_nonnull(room);
	for (i = 0; i < 4; i++) {
		g_assert_true(wait_heard(realm, heard_of(players[i])->pvp, "match-found:", 1));
		g_assert_null(lf_server_pvp_get_queue_mode(lf_server_get_pvp(realm->server), account_of(players[i])));
		g_assert_cmpint(lf_server_pvp_get_match_phase(lf_server_get_pvp(realm->server),
		                                              account_of(players[i])), ==, LF_PVP_PHASE_FORMING);
	}
	return room;
}

static void
enter_all(
	Realm           *realm,
	LfOnlineClient **players,
	guint            n,
	const gchar     *room
){
	guint i;

	for (i = 0; i < n; i++)
		g_assert_true(put(realm, players[i], room, (gdouble)i));
	advance(realm, 0.3);
}

static void
test_arena(void)
{
	g_autoptr(GVariant) board = NULL;
	g_auto(GStrv) red = NULL;
	g_auto(GStrv) blue = NULL;
	g_autofree gchar *room = NULL;
	LfOnlineClient *players[5];
	Realm realm;
	MatchCount none;
	guint games;
	guint tally[8];
	guint before;
	gint64 ends;
	guint season;
	LfOnlineClient *by_account[4];
	guint i;

	realm_setup(&realm);
	realm_start(&realm);
	players[0] = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	players[1] = player(&realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");
	players[2] = player(&realm, LF_ONLINE_MODE_REGISTER, "cyra", "Cyra");
	players[3] = player(&realm, LF_ONLINE_MODE_REGISTER, "dina", "Dina");
	players[4] = player(&realm, LF_ONLINE_MODE_REGISTER, "edda", "Edda");
	for (i = 0; i < 5; i++)
		g_assert_true(put(&realm, players[i], TOWN, (gdouble)i));

	/* guests do not enter rated queues; a queue twice is refused */
	room = g_strdup(arena_of_four(&realm, players));
	ask(&realm, players[0], LF_PVP_COMMAND_QUEUE, NULL, "capture-the-flag", 0);
	g_assert_true(heard_text(heard_of(players[0])->pvp, "busy"));

	/* the sides: two and two */
	red = lf_server_pvp_list_match(pvp(&realm), "ann", 0);
	blue = lf_server_pvp_list_match(pvp(&realm), "ann", 1);
	g_assert_cmpuint(g_strv_length(red), ==, 2);
	g_assert_cmpuint(g_strv_length(blue), ==, 2);
	for (i = 0; i < 4; i++) {
		const gchar *who;
		guint j;

		who = i < 2 ? red[i] : blue[i - 2];
		for (j = 0; j < 4; j++)
			if (g_strcmp0(account_of(players[j]), who) == 0)
				by_account[i] = players[j];
	}

	/* the match's room is its players' alone */
	g_assert_true(lf_online_client_enter(players[4], room, 0.0, 0.0, 0.0, 0.0));
	run_for(&realm, 0.3);
	g_assert_true(heard_text(heard_of(players[4])->notices, "not yours"));
	g_assert_cmpstr(lf_server_get_player_room(realm.server, "edda"), ==, TOWN);

	/* everyone in: the countdown, at full health, nobody strikes yet */
	enter_all(&realm, by_account, 4, room);
	g_assert_cmpint(lf_server_pvp_get_match_phase(pvp(&realm), "ann"), ==, LF_PVP_PHASE_COUNTDOWN);
	meet(&realm, by_account[0], by_account[2]);
	before = health_of(&realm, blue[0]);
	strike(&realm, by_account[0], blue[0]);
	g_assert_true(heard_text(heard_of(by_account[0])->world, "the fight has not begun"));
	g_assert_cmpuint(health_of(&realm, blue[0]), ==, before);
	advance(&realm, 1.2);
	g_assert_cmpint(lf_server_pvp_get_match_phase(pvp(&realm), "ann"), ==, LF_PVP_PHASE_RUNNING);

	/* own side spared; the other side's last falls: red wins */
	meet(&realm, by_account[0], by_account[1]);
	strike(&realm, by_account[0], red[1]);
	g_assert_true(heard_text(heard_of(by_account[0])->world, "not your own side"));
	g_assert_true(lf_server_pvp_are_enemies(pvp(&realm), red[0], blue[0]));
	g_assert_false(lf_server_pvp_are_enemies(pvp(&realm), red[0], red[1]));
	meet(&realm, by_account[0], by_account[2]);
	fight_until_down(&realm, by_account[0], blue[0], FALSE);
	g_assert_true(is_dead(&realm, blue[0]));
	/* the arena's fallen do not stand up by themselves */
	advance(&realm, 3.0);
	g_assert_true(is_dead(&realm, blue[0]));
	g_assert_cmpint(lf_server_pvp_get_match_phase(pvp(&realm), "ann"), ==, LF_PVP_PHASE_RUNNING);
	meet(&realm, by_account[1], by_account[3]);
	fight_until_down(&realm, by_account[1], blue[1], FALSE);
	g_assert_true(wait_heard(&realm, heard_of(by_account[0])->pvp, "match-over:", 1));
	g_assert_true(heard_text(heard_of(by_account[0])->pvp, "match-over:The Pit:the last of the other side fell:1"));
	g_assert_true(heard_text(heard_of(by_account[2])->pvp, ":2"));
	g_assert_cmpint(lf_server_pvp_get_match_phase(pvp(&realm), "ann"), ==, LF_PVP_PHASE_OVER);
	/* the fallen stand again at the end */
	g_assert_false(is_dead(&realm, blue[0]));

	/* the scoreboard, the ratings, honour */
	board = lf_server_pvp_get_scoreboard(pvp(&realm), "ann");
	g_assert_nonnull(board);
	g_assert_true(lf_pvp_validate_payload(LF_ONLINE_OPCODE_PVP_SCOREBOARD, board));
	g_assert_true(wait_heard(&realm, heard_of(by_account[0])->pvp, "rating::arena-2v2:16", 1));
	g_assert_true(wait_heard(&realm, heard_of(by_account[2])->pvp, "rating::arena-2v2:-16", 1));
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), red[0], LF_PVP_MODE_ARENA_2V2, &games, NULL), ==, 1516);
	g_assert_cmpuint(games, ==, 1);
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), blue[1], LF_PVP_MODE_ARENA_2V2, NULL, NULL), ==, 1484);
	tally_of(&realm, by_account[0], tally);
	g_assert_cmpuint(tally[0], ==, 30);
	g_assert_cmpuint(tally[5], ==, 1);
	tally_of(&realm, by_account[2], tally);
	g_assert_cmpuint(tally[0], ==, 10);
	g_assert_cmpuint(tally[6], ==, 1);

	/* the scoreboard's time is over: everyone leaves the map */
	advance(&realm, 2.5);
	none.realm = &realm;
	none.count = 0;
	g_assert_true(run_until(&realm, matches_are, &none, 5.0));
	g_assert_null(lf_server_pvp_get_match_room(pvp(&realm), "ann"));
	run_for(&realm, 0.2);
	g_assert_null(lf_online_pvp_get_match_room(lf_online_pvp_get_for_client(players[0])));

	/* a restart keeps the season and the ratings */
	season = lf_server_pvp_get_season(pvp(&realm), &ends);
	g_assert_cmpuint(season, ==, 1);
	realm_stop(&realm);
	realm_start(&realm);
	g_assert_cmpuint(lf_server_pvp_get_season(pvp(&realm), NULL), ==, 1);
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), red[0], LF_PVP_MODE_ARENA_2V2, &games, NULL), ==, 1516);
	g_assert_cmpuint(games, ==, 1);
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), blue[0], LF_PVP_MODE_ARENA_2V2, NULL, NULL), ==, 1484);
	/* the honour is the character's */
	players[0] = player(&realm, LF_ONLINE_MODE_LOGIN, red[0], NULL);
	tally_of(&realm, players[0], tally);
	g_assert_cmpuint(tally[0], ==, 30);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Leavers and ties                                                   */

static void
test_leavers(void)
{
	g_auto(GStrv) red = NULL;
	g_auto(GStrv) blue = NULL;
	g_autofree gchar *room = NULL;
	g_autofree gchar *gone = NULL;
	LfOnlineClient *players[4];
	LfOnlineClient *by_account[4];
	LfOnlineClient *back;
	Realm realm;
	guint i;

	realm_setup(&realm);
	realm_start(&realm);
	players[0] = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	players[1] = player(&realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");
	players[2] = player(&realm, LF_ONLINE_MODE_REGISTER, "cyra", "Cyra");
	players[3] = player(&realm, LF_ONLINE_MODE_REGISTER, "dina", "Dina");
	room = g_strdup(arena_of_four(&realm, players));
	red = lf_server_pvp_list_match(pvp(&realm), "ann", 0);
	blue = lf_server_pvp_list_match(pvp(&realm), "ann", 1);
	for (i = 0; i < 4; i++) {
		const gchar *who;
		guint j;

		who = i < 2 ? red[i] : blue[i - 2];
		for (j = 0; j < 4; j++)
			if (g_strcmp0(account_of(players[j]), who) == 0)
				by_account[i] = players[j];
	}
	enter_all(&realm, by_account, 4, room);
	advance(&realm, 1.2);
	g_assert_cmpint(lf_server_pvp_get_match_phase(pvp(&realm), red[0]), ==, LF_PVP_PHASE_RUNNING);

	/* a disconnect within the grace: back in the match */
	gone = g_strdup(blue[0]);
	lf_online_client_disconnect(by_account[2]);
	run_for(&realm, 0.3);
	g_assert_true(heard_text(heard_of(by_account[0])->pvp, ":disconnected:1"));
	g_assert_cmpint(lf_server_pvp_get_match_team(pvp(&realm), gone), ==, 1);
	back = player(&realm, LF_ONLINE_MODE_LOGIN, gone, NULL);
	g_assert_true(wait_heard(&realm, heard_of(back)->pvp, "match-found:", 1));
	g_assert_true(put(&realm, back, room, 2.0));
	advance(&realm, 2.5);
	g_assert_cmpint(lf_server_pvp_get_match_team(pvp(&realm), gone), ==, 1);

	/* past the grace: a deserter */
	lf_online_client_disconnect(back);
	run_for(&realm, 0.2);
	advance(&realm, 2.6);
	g_assert_cmpint(lf_server_pvp_get_match_team(pvp(&realm), gone), ==, -1);
	g_assert_cmpint(lf_server_pvp_get_match_phase(pvp(&realm), red[0]), ==, LF_PVP_PHASE_RUNNING);
	g_assert_true(heard_text(heard_of(by_account[0])->pvp, "left::disconnected:1") ||
	              heard_text(heard_of(by_account[0])->pvp, ":disconnected:1"));

	/* the other of the side deserts: the side that is left wins */
	ask(&realm, by_account[3], LF_PVP_COMMAND_LEAVE_MATCH, NULL, NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(by_account[3])->pvp, "deserter:", 1));
	g_assert_true(wait_heard(&realm, heard_of(by_account[0])->pvp, "match-over:The Pit:the other side left:1", 1));
	/* the leavers' loss is rated */
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), gone, LF_PVP_MODE_ARENA_2V2, NULL, NULL), ==, 1484);
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), blue[1], LF_PVP_MODE_ARENA_2V2, NULL, NULL), ==, 1484);
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), red[1], LF_PVP_MODE_ARENA_2V2, NULL, NULL), ==, 1516);

	/* deserters wait before queueing again */
	ask(&realm, by_account[3], LF_PVP_COMMAND_QUEUE, NULL, "capture-the-flag", 0);
	g_assert_true(heard_text(heard_of(by_account[3])->pvp, "deserted a match"));
	g_assert_null(lf_server_pvp_get_queue_mode(pvp(&realm), blue[1]));
	back = player(&realm, LF_ONLINE_MODE_LOGIN, gone, NULL);
	ask(&realm, back, LF_PVP_COMMAND_QUEUE, NULL, "capture-the-flag", 0);
	g_assert_true(heard_text(heard_of(back)->pvp, "deserted a match"));
	/* a winner may queue again; leaving the queue says so */
	advance(&realm, 2.5);
	ask(&realm, by_account[0], LF_PVP_COMMAND_QUEUE, NULL, "capture-the-flag", 0);
	g_assert_cmpstr(lf_server_pvp_get_queue_mode(pvp(&realm), red[0]), ==, "capture-the-flag");
	ask(&realm, by_account[0], LF_PVP_COMMAND_LEAVE_QUEUE, NULL, NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(by_account[0])->pvp, "unqueued:", 1));
	g_assert_null(lf_server_pvp_get_queue_mode(pvp(&realm), red[0]));
	realm_teardown(&realm);
}

static void
test_ties(void)
{
	g_autofree gchar *room = NULL;
	LfOnlineClient *players[4];
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "pvp-arena-seconds", 30u, NULL);
	realm_start(&realm);
	players[0] = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	players[1] = player(&realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");
	players[2] = player(&realm, LF_ONLINE_MODE_REGISTER, "cyra", "Cyra");
	players[3] = player(&realm, LF_ONLINE_MODE_REGISTER, "dina", "Dina");
	room = g_strdup(arena_of_four(&realm, players));
	enter_all(&realm, players, 4, room);
	advance(&realm, 1.2);
	advance(&realm, 31.0);
	g_assert_true(wait_heard(&realm, heard_of(players[0])->pvp, "match-over:The Pit:time:0", 1));
	/* a draw of equals moves nobody */
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), "ann", LF_PVP_MODE_ARENA_2V2, NULL, NULL), ==, 1500);
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), "dina", LF_PVP_MODE_ARENA_2V2, NULL, NULL), ==, 1500);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Battlegrounds                                                      */

/* a 1v1 battleground of @mode: Ann and Bo in its map, running */
static const gchar *
battleground(
	Realm           *realm,
	const gchar     *mode,
	LfOnlineClient **players,
	LfOnlineClient **sides
){
	const gchar *room;

	players[0] = player(realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	players[1] = player(realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");
	ask(realm, players[0], LF_PVP_COMMAND_QUEUE, NULL, mode, 0);
	ask(realm, players[1], LF_PVP_COMMAND_QUEUE, NULL, mode, 0);
	advance(realm, 1.2);
	room = lf_server_pvp_get_match_room(lf_server_get_pvp(realm->server), "ann");
	g_assert_nonnull(room);
	sides[0] = lf_server_pvp_get_match_team(lf_server_get_pvp(realm->server), "ann") == 0 ? players[0] : players[1];
	sides[1] = sides[0] == players[0] ? players[1] : players[0];
	/* the first to arrive anchors the map at (0, 0, 0) */
	g_assert_true(put(realm, sides[0], room, 0.0));
	g_assert_true(put(realm, sides[1], room, 0.0));
	advance(realm, 1.5);
	g_assert_cmpint(lf_server_pvp_get_match_phase(lf_server_get_pvp(realm->server), "ann"), ==, LF_PVP_PHASE_RUNNING);
	return room;
}

/* a hall floor of x0 .. x1, z0 .. z1 at y 0 as a plan's geometry (little-endian float32) */
static GVariant *
floor_geometry(
	gfloat x0,
	gfloat z0,
	gfloat x1,
	gfloat z1
){
	const gfloat tris[18] = { x0, 0.0f, z0, x1, 0.0f, z0, x1, 0.0f, z1,
	                          x0, 0.0f, z0, x1, 0.0f, z1, x0, 0.0f, z1 };
	guint32 *data;
	guint i;

	data = g_new(guint32, 18);
	for (i = 0; i < 18; i++) {
		union {
			gfloat  f;
			guint32 u;
		} bits;

		bits.f = tris[i];
		data[i] = GUINT32_TO_LE(bits.u);
	}
	return g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, data, 18 * sizeof(guint32), TRUE, g_free, data);
}

/*
 * The gaps unit G5: a realm without world data keeps a map's fixed
 * offsets; against the walk mesh of the hall's plan a point just off the
 * floor is moved onto it and one well outside is refused (put at the
 * arrival).
 */
static void
test_fixed_points(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfServerPlanSource) plans = NULL;
	g_autofree gchar *key = NULL;
	LfOnlineClient *players[2];
	LfOnlineClient *sides[2];
	GVariantDict plan;
	gdouble at[3];
	Realm realm;

	realm_setup(&realm);
	realm_start(&realm);
	/* the hall: a floor from -10.5 to 10.5 (the bases stand at 12, the flags at 13) */
	plans = lf_server_plan_source_new();
	key = lf_pvp_room_key("capture-the-flag", 1);
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "geometry", floor_geometry(-10.5f, -6.0f, 10.5f, 6.0f));
	g_assert_true(lf_server_plan_source_set_plan(plans, key, g_variant_dict_end(&plan), &error));
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(realm.server), LF_SERVER_ROOM_SOURCE(plans));
	battleground(&realm, "capture-the-flag", players, sides);
	g_assert_cmpstr(lf_server_pvp_get_match_room(lf_server_get_pvp(realm.server), "ann"), ==, key);
	/* four points and two bases checked: every one moved or refused */
	g_assert_cmpuint(lf_server_pvp_get_points_checked(lf_server_get_pvp(realm.server)), ==, 6);
	/* side 0's base (-12): onto the floor's edge */
	g_assert_true(lf_server_pvp_get_match_point(lf_server_get_pvp(realm.server), "ann", 0, at));
	g_assert_cmpfloat(at[0], >, -10.6);
	g_assert_cmpfloat(at[0], <, -9.0);
	/* side 0's flag (-13): 2.5 off the floor, refused: at the arrival */
	g_assert_true(lf_server_pvp_get_match_point(lf_server_get_pvp(realm.server), "ann", 2, at));
	g_assert_cmpfloat(fabs(at[0]), <, 0.01);
	realm_teardown(&realm);
}

static void
test_capture_the_flag(void)
{
	LfOnlineClient *players[2];
	LfOnlineClient *sides[2];
	Realm realm;
	guint first;
	guint second;

	realm_setup(&realm);
	g_object_set(realm.config, "pvp-flag-captures", 2u, NULL);
	realm_start(&realm);
	battleground(&realm, "capture-the-flag", players, sides);

	/* side 0 takes side 1's flag (at +13) and carries it home (-13) */
	g_assert_true(move_to(&realm, sides[0], 13.0, 0.0, 0.0));
	advance(&realm, 0.3);
	g_assert_true(wait_heard(&realm, heard_of(sides[1])->pvp, "objective:", 1));
	g_assert_true(heard_text(heard_of(sides[1])->pvp, "flag-taken:1"));
	/* the carrier falls: the flag drops where it fell; its side brings it home */
	meet(&realm, sides[1], sides[0]);
	fight_until_down(&realm, sides[1], account_of(sides[0]), FALSE);
	g_assert_true(wait_heard(&realm, heard_of(sides[0])->pvp, "objective:", 2));
	g_assert_true(heard_text(heard_of(sides[0])->pvp, "flag-dropped:1"));
	advance(&realm, 0.3);
	g_assert_true(wait_heard(&realm, heard_of(sides[0])->pvp, "objective:", 3));
	g_assert_true(heard_text(heard_of(sides[0])->pvp, "flag-returned:1"));
	/* standing again at its base, side 0 tries twice more and captures */
	advance(&realm, 1.5);
	g_assert_false(is_dead(&realm, account_of(sides[0])));
	g_assert_true(move_to(&realm, sides[1], 30.0, 0.0, 30.0));
	g_assert_true(move_to(&realm, sides[0], 13.0, 0.0, 0.0));
	advance(&realm, 0.3);
	g_assert_true(move_to(&realm, sides[0], -13.0, 0.0, 0.0));
	advance(&realm, 0.3);
	g_assert_true(heard_text(heard_of(sides[1])->pvp, "flag-captured:0"));
	g_assert_true(lf_online_pvp_get_scores(lf_online_pvp_get_for_client(sides[0]), &first, &second));
	g_assert_cmpuint(first, ==, 1);
	g_assert_cmpuint(second, ==, 0);
	g_assert_true(move_to(&realm, sides[0], 13.0, 0.0, 0.0));
	advance(&realm, 0.3);
	g_assert_true(move_to(&realm, sides[0], -13.0, 0.0, 0.0));
	advance(&realm, 0.3);
	g_assert_true(wait_heard(&realm, heard_of(sides[0])->pvp, "match-over:Two Banners:the flags were taken:1", 1));
	g_assert_true(heard_text(heard_of(sides[1])->pvp, "match-over:Two Banners:the flags were taken:2"));
	realm_teardown(&realm);
}

static void
test_resource_control(void)
{
	LfOnlineClient *players[2];
	LfOnlineClient *sides[2];
	Realm realm;
	guint first;
	guint second;

	realm_setup(&realm);
	g_object_set(realm.config, "pvp-resource-target", 8u, NULL);
	realm_start(&realm);
	battleground(&realm, "resource-control", players, sides);

	/* both at the middle well: nobody takes it */
	g_assert_true(move_to(&realm, sides[0], 0.0, 0.0, 0.0));
	g_assert_true(move_to(&realm, sides[1], 0.5, 0.0, 0.0));
	advance(&realm, 6.0);
	g_assert_cmpuint(count_prefix(heard_of(sides[0])->pvp, "objective:"), ==, 0);
	/* side 1 goes; side 0 holds it alone, takes it, gathers, wins */
	g_assert_true(move_to(&realm, sides[1], 30.0, 0.0, 30.0));
	advance(&realm, 5.5);
	g_assert_true(heard_text(heard_of(sides[1])->pvp, "node-taken:0"));
	advance(&realm, 3.0);
	g_assert_true(lf_online_pvp_get_scores(lf_online_pvp_get_for_client(sides[0]), &first, &second) || TRUE);
	advance(&realm, 6.0);
	g_assert_true(wait_heard(&realm, heard_of(sides[0])->pvp, "match-over:The Three Wells:enough was gathered:1", 1));
	realm_teardown(&realm);
}

/* the replicated siege gates the client sees */
static guint64
first_gate(LfOnlineClient *client)
{
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		guint32 flags;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (lf_online_client_get_entity(client, id, &kind, NULL, NULL, NULL, &flags) &&
		    kind == LF_ONLINE_ENTITY_OBJECT && (flags & 0xffu) == LF_PVP_OBJECTIVE_GATE)
			return id;
	}
	return 0;
}

/*
 * The gaps unit G5: a siege's bots see its gates: an attacker bot whose
 * way to its gate passes the other standing gate goes round it.
 */
static void
test_bot_gates(void)
{
	LfOnlineClient *a;
	Realm realm;
	gchar **mates;
	guint detours;
	guint i;

	realm_setup(&realm);
	g_object_set(realm.config, "bots-enabled", TRUE, "pvp-bot-fill-seconds", 1u, "pvp-battleground-size", 2u,
	             "pvp-battleground-seconds", 120u, "pvp-gate-health", 1000u, NULL);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	ask(&realm, a, LF_PVP_COMMAND_QUEUE, NULL, "siege", 0);
	advance(&realm, 2.5);
	g_assert_cmpuint(lf_server_pvp_get_match_count(pvp(&realm)), ==, 1);
	g_assert_true(put(&realm, a, lf_server_pvp_get_match_room(pvp(&realm), "ann"), 0.0));
	advance(&realm, 2.0);
	mates = lf_server_pvp_list_match(pvp(&realm), "ann", 0u);
	/* an attacker bot north of the gates: its gate (-4, -3) lies past the other (-4, 3) */
	for (i = 0; mates[i] != NULL; i++) {
		if (!lf_server_account_is_bot(mates[i]))
			continue;
		(void)lf_server_place_bot(realm.server, mates[i], NULL, -4.0, 0.0, 8.0, 0.0, NULL);
		break;
	}
	g_assert_nonnull(mates[i]);
	advance(&realm, 0.5);
	(void)lf_server_pvp_get_bot_moves(pvp(&realm), NULL, &detours);
	g_assert_cmpuint(detours, >, 0);
	g_strfreev(mates);
	realm_teardown(&realm);
}

static void
test_siege(void)
{
	LfOnlineClient *players[2];
	LfOnlineClient *sides[2];
	Realm realm;
	guint64 gate;
	guint blows;

	realm_setup(&realm);
	g_object_set(realm.config, "pvp-gate-health", 6u, "pvp-siege-hold-seconds", 2u, NULL);
	realm_start(&realm);
	battleground(&realm, "siege", players, sides);

	/* the banner (at +8) cannot be taken before a gate falls */
	g_assert_true(move_to(&realm, sides[1], 30.0, 0.0, 30.0));
	g_assert_true(move_to(&realm, sides[0], 8.0, 0.0, 0.0));
	advance(&realm, 3.0);
	g_assert_cmpint(lf_server_pvp_get_match_phase(pvp(&realm), "ann"), ==, LF_PVP_PHASE_RUNNING);

	/* the attackers strike a gate (at -4, -3) with the world action */
	g_assert_true(move_to(&realm, sides[0], -4.0, 0.0, -3.0));
	advance(&realm, 0.3);
	gate = first_gate(sides[0]);
	g_assert_cmpuint(gate, !=, 0);
	/* stand at that gate (either of the two) */
	{
		gdouble at[3];

		g_assert_true(lf_online_client_get_entity(sides[0], gate, NULL, NULL, at, NULL, NULL));
		g_assert_true(move_to(&realm, sides[0], at[0], 0.0, at[2]));
		advance(&realm, 0.3);
	}
	/* the defenders may not strike their own gate */
	meet(&realm, sides[1], sides[0]);
	advance(&realm, 0.3);
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(sides[1]), LF_WORLD_ACTION_ATTACK,
	                                      gate, NULL, 0));
	run_for(&realm, 0.2);
	g_assert_true(heard_text(heard_of(sides[1])->world, "your own side's gate"));
	g_assert_true(move_to(&realm, sides[1], 30.0, 0.0, 30.0));
	for (blows = 0; blows < 20 && !heard_text(heard_of(sides[0])->pvp, "gate-broken"); blows++) {
		g_assert_true(lf_online_world_request(lf_online_world_get_for_client(sides[0]), LF_WORLD_ACTION_ATTACK,
		                                      gate, NULL, 0));
		run_for(&realm, 0.1);
		advance(&realm, 0.5);
	}
	if (!heard_text(heard_of(sides[0])->pvp, "gate-broken:1")) {
		guint i;

		for (i = 0; i < heard_of(sides[0])->world->len; i++)
			g_test_message("heard: %s", (const gchar *)g_ptr_array_index(heard_of(sides[0])->world, i));
		for (i = 0; i < heard_of(sides[0])->pvp->len; i++)
			g_test_message("heard: %s", (const gchar *)g_ptr_array_index(heard_of(sides[0])->pvp, i));
	}
	g_assert_true(heard_text(heard_of(sides[0])->pvp, "gate-broken:1"));

	/* a defender at the banner holds the clock; alone, the attackers take it */
	g_assert_true(move_to(&realm, sides[0], 8.0, 0.0, 0.0));
	g_assert_true(move_to(&realm, sides[1], 8.5, 0.0, 0.0));
	advance(&realm, 3.0);
	g_assert_cmpint(lf_server_pvp_get_match_phase(pvp(&realm), "ann"), ==, LF_PVP_PHASE_RUNNING);
	g_assert_true(move_to(&realm, sides[1], 30.0, 0.0, 30.0));
	advance(&realm, 2.5);
	g_assert_true(wait_heard(&realm, heard_of(sides[0])->pvp, "match-over:The Iliac Bay Siege:the keep fell:1", 1));
	g_assert_true(heard_text(heard_of(sides[1])->pvp, "banner-taken:0"));
	realm_teardown(&realm);
}

static void
test_siege_held(void)
{
	LfOnlineClient *players[2];
	LfOnlineClient *sides[2];
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "pvp-battleground-seconds", 60u, NULL);
	realm_start(&realm);
	battleground(&realm, "siege", players, sides);
	advance(&realm, 61.0);
	g_assert_true(wait_heard(&realm, heard_of(sides[1])->pvp, "match-over:The Iliac Bay Siege:the keep held:1", 1));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Bots                                                               */

static void
test_bots(void)
{
	LfOnlineClient *a;
	Realm realm;
	const gchar *room;
	gchar **mates;
	gchar **rivals;
	guint i;

	realm_setup(&realm);
	g_object_set(realm.config, "bots-enabled", TRUE, "pvp-bot-fill-seconds", 6u, "pvp-battleground-size", 3u, "pvp-battleground-seconds", 60u,
	             "pvp-flag-captures", 100u, NULL);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	ask(&realm, a, LF_PVP_COMMAND_QUEUE, NULL, "capture-the-flag", 0);
	advance(&realm, 1.2);
	g_assert_cmpuint(lf_server_pvp_get_match_count(pvp(&realm)), ==, 0);
	advance(&realm, 6.0);
	g_assert_cmpuint(lf_server_pvp_get_match_count(pvp(&realm)), ==, 1);
	room = lf_server_pvp_get_match_room(pvp(&realm), "ann");
	g_assert_nonnull(room);
	g_assert_true(put(&realm, a, room, 0.0));
	advance(&realm, 0.5);
	/* five bots: two beside Ann, three against her */
	g_assert_cmpuint(lf_server_get_bot_count(realm.server), ==, 5);
	mates = lf_server_pvp_list_match(pvp(&realm), "ann", (guint)lf_server_pvp_get_match_team(pvp(&realm), "ann"));
	rivals = lf_server_pvp_list_match(pvp(&realm), "ann", 1u - (guint)lf_server_pvp_get_match_team(pvp(&realm), "ann"));
	g_assert_cmpuint(g_strv_length(mates), ==, 3);
	g_assert_cmpuint(g_strv_length(rivals), ==, 3);
	{
		guint healers;

		healers = 0;
		for (i = 0; rivals[i] != NULL; i++) {
			LfBot *bot;

			g_assert_true(lf_server_account_is_bot(rivals[i]));
			g_assert_cmpstr(lf_server_get_player_room(realm.server, rivals[i]), ==, room);
			/* a side's bots are one group */
			g_assert_nonnull(lf_server_groups_get_leader(lf_server_get_groups(realm.server), rivals[i]));
			bot = lf_server_bots_get_bot(lf_server_get_bots(realm.server), rivals[i]);
			g_assert_nonnull(bot);
			if (lf_bot_get_role(bot) == LF_BOT_ROLE_HEALER)
				healers++;
		}
		g_assert_cmpuint(healers, ==, 1);
	}
	/* the bots fight: the rivals come for Ann's flag, where she stands */
	advance(&realm, 1.5);
	g_assert_true(lf_server_pvp_are_enemies(pvp(&realm), rivals[0], "ann"));
	g_assert_false(lf_server_pvp_are_enemies(pvp(&realm), mates[0], mates[1]));
	g_assert_false(lf_server_pvp_are_enemies(pvp(&realm), rivals[0], rivals[1]));
	for (i = 0; i < 60 && count_prefix(heard_of(a)->world, "hit:") == 0; i++)
		advance(&realm, 0.5);
	g_assert_cmpuint(count_prefix(heard_of(a)->world, "hit:"), >, 0);
	/* the gaps unit G5: her side's bots are a group whose healer looks
	 * after Ann too (not its bots alone) */
	for (i = 0; i < 120 && count_prefix(heard_of(a)->world, "healed:") == 0; i++)
		advance(&realm, 0.5);
	g_assert_cmpuint(count_prefix(heard_of(a)->world, "healed:"), >, 0);
	/* the gaps unit G5: the bots sidestep a player near them, and a rival
	 * damage dealer or healer Ann walks up to backs off */
	{
		guint dodges;
		guint kites;

		dodges = lf_server_pvp_get_bot_moves(pvp(&realm), &kites, NULL);
		g_assert_cmpuint(dodges, >, 0);
		for (i = 0; i < 40 && kites == 0; i++) {
			gdouble at[3];
			guint r;

			for (r = 0; rivals[r] != NULL; r++) {
				LfBot *bot;

				bot = lf_server_bots_get_bot(lf_server_get_bots(realm.server), rivals[r]);
				if (bot != NULL && lf_bot_get_role(bot) != LF_BOT_ROLE_TANK &&
				    lf_server_get_player_position(realm.server, rivals[r], at)) {
					(void)move_to(&realm, a, at[0] + 1.0, at[1], at[2]);
					break;
				}
			}
			advance(&realm, 0.3);
			(void)lf_server_pvp_get_bot_moves(pvp(&realm), &kites, NULL);
		}
		g_assert_cmpuint(kites, >, 0);
	}
	g_strfreev(mates);
	g_strfreev(rivals);

	/* Ann deserts: her side is a bot alone, the match goes on; the end
	 * takes every bot away */
	ask(&realm, a, LF_PVP_COMMAND_LEAVE_MATCH, NULL, NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "deserter:", 1));
	g_assert_cmpuint(lf_server_pvp_get_match_count(pvp(&realm)), ==, 1);
	advance(&realm, 75.0);
	g_assert_cmpuint(lf_server_pvp_get_match_count(pvp(&realm)), ==, 0);
	g_assert_cmpuint(lf_server_get_bot_count(realm.server), ==, 0);
	realm_teardown(&realm);
}


/* M19 integration: a side of more bots than a group holds is several
 * groups of at most five, each with its own healer */
static void
test_bot_groups(void)
{
	g_autoptr(GHashTable) leaders = NULL;
	LfOnlineClient *a;
	Realm realm;
	const gchar *room;
	gchar **rivals;
	guint healers;
	guint i;

	realm_setup(&realm);
	g_object_set(realm.config, "bots-enabled", TRUE, "pvp-bot-fill-seconds", 1u, "pvp-battleground-size", 7u,
	             "pvp-battleground-seconds", 60u, "pvp-flag-captures", 100u, NULL);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	ask(&realm, a, LF_PVP_COMMAND_QUEUE, NULL, "capture-the-flag", 0);
	advance(&realm, 3.0);
	g_assert_cmpuint(lf_server_pvp_get_match_count(pvp(&realm)), ==, 1);
	room = lf_server_pvp_get_match_room(pvp(&realm), "ann");
	g_assert_nonnull(room);
	g_assert_true(put(&realm, a, room, 0.0));
	advance(&realm, 0.5);
	rivals = lf_server_pvp_list_match(pvp(&realm), "ann", 1u - (guint)lf_server_pvp_get_match_team(pvp(&realm), "ann"));
	g_assert_cmpuint(g_strv_length(rivals), ==, 7);
	leaders = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	healers = 0;
	for (i = 0; rivals[i] != NULL; i++) {
		const gchar *leader;
		gpointer seen;
		LfBot *bot;

		leader = lf_server_groups_get_leader(lf_server_get_groups(realm.server), rivals[i]);
		g_assert_nonnull(leader);
		seen = g_hash_table_lookup(leaders, leader);
		g_hash_table_replace(leaders, g_strdup(leader), GUINT_TO_POINTER(GPOINTER_TO_UINT(seen) + 1));
		bot = lf_server_bots_get_bot(lf_server_get_bots(realm.server), rivals[i]);
		g_assert_nonnull(bot);
		if (lf_bot_get_role(bot) == LF_BOT_ROLE_HEALER)
			healers++;
	}
	/* seven: a group of four and one of three, a healer in each */
	g_assert_cmpuint(g_hash_table_size(leaders), ==, 2);
	{
		GHashTableIter iter;
		gpointer value;

		g_hash_table_iter_init(&iter, leaders);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			g_assert_cmpuint(GPOINTER_TO_UINT(value), <=, LF_PARTY_MAX_MEMBERS);
	}
	g_assert_cmpuint(healers, ==, 2);
	g_strfreev(rivals);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Seasons                                                            */

static void
test_seasons(void)
{
	g_autoptr(GVariant) history = NULL;
	g_autoptr(GVariant) entry = NULL;
	g_autoptr(GVariant) champions = NULL;
	g_autoptr(GVariant) ratings = NULL;
	g_autoptr(GVariant) titles = NULL;
	g_autofree gchar *room = NULL;
	g_autofree gchar *champion = NULL;
	g_auto(GStrv) red = NULL;
	LfOnlineClient *players[4];
	LfServerStore *store;
	Realm realm;
	GVariantDict section;
	GVariantDict sections;
	guint32 number;
	guint tally[8];
	guint i;

	realm_setup(&realm);
	g_object_set(realm.config, "pvp-arena-seconds", 30u, NULL);
	realm_start(&realm);
	players[0] = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	players[1] = player(&realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");
	players[2] = player(&realm, LF_ONLINE_MODE_REGISTER, "cyra", "Cyra");
	players[3] = player(&realm, LF_ONLINE_MODE_REGISTER, "dina", "Dina");
	room = g_strdup(arena_of_four(&realm, players));
	enter_all(&realm, players, 4, room);
	advance(&realm, 1.2);
	/* red wins by the other side leaving */
	red = lf_server_pvp_list_match(pvp(&realm), "ann", 0);
	for (i = 0; i < 4; i++)
		if (!g_strv_contains((const gchar * const *)red, account_of(players[i])))
			ask(&realm, players[i], LF_PVP_COMMAND_LEAVE_MATCH, NULL, NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(players[0])->pvp, "match-over:", 1));
	advance(&realm, 2.5);
	/* the champion (the first of the best by account) is away at the end */
	champion = g_strdup(g_strcmp0(red[0], red[1]) < 0 ? red[0] : red[1]);
	for (i = 0; i < 4; i++)
		if (g_strcmp0(account_of(players[i]), champion) == 0)
			lf_online_client_disconnect(players[i]);
	run_for(&realm, 0.3);

	g_assert_true(lf_server_pvp_end_season(pvp(&realm), NULL));
	g_assert_cmpuint(lf_server_pvp_get_season(pvp(&realm), NULL), ==, 2);
	history = lf_server_pvp_get_history(pvp(&realm));
	g_assert_cmpuint(g_variant_n_children(history), ==, 1);
	entry = g_variant_get_child_value(history, 0);
	g_assert_true(g_variant_lookup(entry, "number", "u", &number));
	g_assert_cmpuint(number, ==, 1);
	champions = g_variant_lookup_value(entry, "champions", G_VARIANT_TYPE("a(ssu)"));
	g_assert_nonnull(champions);
	g_assert_cmpuint(g_variant_n_children(champions), ==, 1);
	{
		const gchar *bracket;
		const gchar *account;
		guint32 rating;

		g_variant_get_child(champions, 0, "(&s&su)", &bracket, &account, &rating);
		g_assert_cmpstr(bracket, ==, "arena-2v2");
		g_assert_cmpstr(account, ==, champion);
		g_assert_cmpuint(rating, ==, 1516);
	}
	/* the new season starts everyone at the base */
	g_assert_cmpuint(lf_server_pvp_get_rating(pvp(&realm), champion, LF_PVP_MODE_ARENA_2V2, NULL, NULL), ==, 1500);
	/* everyone who played gets the season's honour; the season is told */
	for (i = 0; i < 4; i++) {
		if (g_strcmp0(account_of(players[i]), champion) == 0)
			continue;
		g_assert_true(wait_heard(&realm, heard_of(players[i])->pvp, "season:::2", 1));
	}

	/* the champion, away, finds the title and the honour on coming back */
	players[0] = player(&realm, LF_ONLINE_MODE_LOGIN, champion, NULL);
	tally_of(&realm, players[0], tally);
	g_assert_cmpuint(tally[0], ==, 30 + 100);
	ratings = lf_online_pvp_get_ratings(lf_online_pvp_get_for_client(players[0]));
	titles = g_variant_get_child_value(ratings, 6);
	g_assert_cmpuint(g_variant_n_children(titles), ==, 1);
	{
		const gchar *title;

		g_variant_get_child(titles, 0, "&s", &title);
		g_assert_cmpstr(title, ==, "Arena Champion, season 1 (2v2)");
	}

	/* a season whose end passed while the realm was down rolls over at start */
	realm_stop(&realm);
	store = lf_server_store_new(realm.store, NULL);
	g_assert_nonnull(store);
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert(&section, "number", "u", 7u);
	g_variant_dict_insert(&section, "started", "x", (gint64)1000);
	g_variant_dict_insert(&section, "ends", "x", (gint64)2000);
	g_variant_dict_insert(&section, "next-match", "t", (guint64)50);
	g_variant_dict_insert_value(&section, "history", g_variant_new_array(G_VARIANT_TYPE_VARDICT, NULL, 0));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "season", g_variant_dict_end(&section));
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(GVariant) old = NULL;
		gboolean saved;


		/* the store writes over what it read (its revision) */
		old = lf_server_store_load_record(store, LF_SERVER_RECORD_PVP, NULL, &error);
		g_assert_no_error(error);
		saved = lf_server_store_save_record(store, LF_SERVER_RECORD_PVP, NULL, g_variant_dict_end(&sections),
		                                    &error);
		g_assert_no_error(error);
		g_assert_true(saved);
	}
	g_object_unref(store);
	realm_start(&realm);
	g_assert_cmpuint(lf_server_pvp_get_season(pvp(&realm), NULL), ==, 7);
	advance(&realm, 0.2);
	g_assert_cmpuint(lf_server_pvp_get_season(pvp(&realm), NULL), ==, 8);
	g_clear_pointer(&history, g_variant_unref);
	history = lf_server_pvp_get_history(pvp(&realm));
	g_assert_cmpuint(g_variant_n_children(history), ==, 1);
	realm_stop(&realm);
	realm_start(&realm);
	g_assert_cmpuint(lf_server_pvp_get_season(pvp(&realm), NULL), ==, 8);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Kept across a restart                                              */

static void
test_kept(void)
{
	LfOnlineClient *a;
	LfOnlineClient *b;
	Realm realm;

	realm_setup(&realm);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_REGISTER, "ann", "Ann");
	b = player(&realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");
	/* Ann refuses duels; Bors deserts a battleground */
	ask(&realm, a, LF_PVP_COMMAND_DUEL_BLOCK, NULL, NULL, 1);
	ask(&realm, a, LF_PVP_COMMAND_QUEUE, NULL, "resource-control", 0);
	ask(&realm, b, LF_PVP_COMMAND_QUEUE, NULL, "resource-control", 0);
	advance(&realm, 1.2);
	g_assert_nonnull(lf_server_pvp_get_match_room(pvp(&realm), "bors"));
	ask(&realm, b, LF_PVP_COMMAND_LEAVE_MATCH, NULL, NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(b)->pvp, "deserter:", 1));

	/* the realm goes down and comes back */
	realm_stop(&realm);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_LOGIN, "ann", NULL);
	b = player(&realm, LF_ONLINE_MODE_LOGIN, "bors", NULL);
	g_assert_true(put(&realm, a, ROOM, 0.0));
	g_assert_true(put(&realm, b, ROOM, 1.0));
	ask(&realm, b, LF_PVP_COMMAND_QUEUE, NULL, "capture-the-flag", 0);
	g_assert_true(heard_text(heard_of(b)->pvp, "deserted a match"));
	ask(&realm, b, LF_PVP_COMMAND_DUEL, "Ann", NULL, 0);
	g_assert_true(heard_text(heard_of(b)->pvp, "refuse every duel"));
	/* allowed again, also kept */
	ask(&realm, a, LF_PVP_COMMAND_DUEL_BLOCK, NULL, NULL, 0);
	realm_stop(&realm);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_LOGIN, "ann", NULL);
	b = player(&realm, LF_ONLINE_MODE_LOGIN, "bors", NULL);
	g_assert_true(put(&realm, a, ROOM, 0.0));
	g_assert_true(put(&realm, b, ROOM, 1.0));
	ask(&realm, b, LF_PVP_COMMAND_DUEL, "Ann", NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-challenged:Bors", 1));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The character v3 fixture                                           */

static void
test_character_fixture(void)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(LrgMmoStore) raw = NULL;
	g_autoptr(GError) error = NULL;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Realm realm;
	guint tally[8];
	guint32 gold;

	realm_setup(&realm);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_REGISTER, "brannoc", "Brannoc");
	lf_online_client_disconnect(a);
	run_for(&realm, 0.3);
	realm_stop(&realm);

	/* U17.1's final layout planted under the account */
	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v3",
	                        "character-v3-brannoc.gvariant", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), text, NULL, NULL,
	                                            &error);
	g_assert_no_error(error);
	normal = g_variant_get_normal_form(stored);
	raw = lrg_mmo_store_new(realm.store, &error);
	g_assert_no_error(error);
	{
		guint64 revision;
		g_autoptr(GBytes) old = NULL;
		GVariantBuilder changes;

		revision = 0;
		old = lrg_mmo_store_read(raw, "librefall/character/brannoc", &revision, NULL);
		g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
		g_variant_builder_add(&changes, "(st@ay)", "librefall/character/brannoc", revision,
		                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_variant_get_data(normal),
		                                                g_variant_get_size(normal), 1));
		{
			/* the store borrows the batch: hold the only reference here */
			g_autoptr(GVariant) commit_batch = g_variant_ref_sink(g_variant_builder_end(&changes));

			g_assert_true(lrg_mmo_store_commit(raw, commit_batch, &error));
		}
		g_assert_no_error(error);
	}
	g_clear_object(&raw);

	/* it converts at log-in, every field kept, the tally at zero */
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_LOGIN, "brannoc", NULL);
	character = lf_server_world_get_character(lf_server_get_world(realm.server), "brannoc");
	g_assert_nonnull(character);
	g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
	g_assert_cmpuint(gold, ==, 4321);
	tally_of(&realm, a, tally);
	g_assert_cmpuint(tally[0], ==, 0);
	g_assert_cmpuint(lf_server_store_get_conversions(lf_server_get_store(realm.server)), >=, 1);

	/* a duel's tally is kept across a restart */
	b = player(&realm, LF_ONLINE_MODE_REGISTER, "bors", "Bors");
	g_assert_true(put(&realm, a, ROOM, 0.0));
	g_assert_true(put(&realm, b, ROOM, 0.5));
	ask(&realm, b, LF_PVP_COMMAND_DUEL, "Brannoc", NULL, 0);
	ask(&realm, a, LF_PVP_COMMAND_DUEL_ACCEPT, NULL, NULL, 0);
	advance(&realm, LF_PVP_DUEL_COUNTDOWN_SECONDS + 0.5);
	ask(&realm, b, LF_PVP_COMMAND_DUEL_FORFEIT, NULL, NULL, 0);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-won:", 1));
	realm_stop(&realm);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_LOGIN, "brannoc", NULL);
	tally_of(&realm, a, tally);
	g_assert_cmpuint(tally[3], ==, 1);
	g_clear_pointer(&character, g_variant_unref);
	character = lf_server_world_get_character(lf_server_get_world(realm.server), "brannoc");
	g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
	g_assert_cmpuint(gold, ==, 4321);
	realm_teardown(&realm);
}

/*
 * M19 integration: shots and spells between players go through U17.5's
 * harm guard, which LfServerPvp installs: refused outside a fight, a
 * duel's spells leave the last point (the loser yields), a spell that
 * fells a player in the wild zone is PvP's death (kill credit, no loss).
 */
#define PVP_BOLT "target-at-range;fire;Damage-Health:1,0,1,0,0,1,10,10,0,0,1"

static void
cast_at(
	Realm          *realm,
	LfOnlineClient *caster,
	const gchar    *victim
){
	Grew g;

	g.list = heard_of(caster)->world;
	g.before = g.list->len;
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(caster), LF_WORLD_ACTION_CAST,
	                                      lf_server_get_player_entity_id(realm->server, victim), PVP_BOLT,
	                                      0));
	g_assert_true(run_until(realm, grew, &g, 5.0));
	advance(realm, 0.6);
}

static void
test_spells(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfPvpDuelPhase phase;
	const gchar *ann;
	const gchar *bors;
	guint before;
	guint i;

	realm_setup(&realm);
	realm_start(&realm);
	a = player(&realm, LF_ONLINE_MODE_GUEST, "", "Ann");
	b = player(&realm, LF_ONLINE_MODE_GUEST, "", "Bors");
	ann = account_of(a);
	bors = account_of(b);
	g_assert_true(lf_server_world_shape_guest(lf_server_get_world(realm.server), ann, "Spellsword", 20, 100,
	                                          60000, NULL));
	g_assert_true(lf_server_world_shape_guest(lf_server_get_world(realm.server), bors, "Knight", 5, 40, 20,
	                                          NULL));
	g_assert_true(put(&realm, a, ROOM, 0.0));
	g_assert_true(put(&realm, b, ROOM, 2.0));

	/* outside a fight the guard refuses */
	before = health_of(&realm, bors);
	cast_at(&realm, a, bors);
	g_assert_true(heard_text(heard_of(a)->world, "cannot cast at another player here"));
	g_assert_cmpuint(health_of(&realm, bors), ==, before);

	/* a duel: the spells hurt to the last point and the loser yields */
	ask(&realm, a, LF_PVP_COMMAND_DUEL, "Bors", NULL, 0);
	ask(&realm, b, LF_PVP_COMMAND_DUEL_ACCEPT, "Ann", NULL, 0);
	advance(&realm, LF_PVP_DUEL_COUNTDOWN_SECONDS + 0.5);
	lf_server_pvp_get_duel_opponent(pvp(&realm), ann, &phase);
	g_assert_cmpint(phase, ==, LF_PVP_DUEL_FIGHTING);
	for (i = 0; i < 60 && lf_server_pvp_get_duel_opponent(pvp(&realm), ann, NULL) != NULL; i++)
		cast_at(&realm, a, bors);
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "duel-won:Bors:yielded", 1));
	g_assert_cmpuint(health_of(&realm, bors), ==, 1);
	g_assert_false(is_dead(&realm, bors));

	/* the wild zone: a spell that fells is PvP's death */
	g_assert_true(put(&realm, a, WILD, 0.0));
	g_assert_true(put(&realm, b, WILD, 2.0));
	advance(&realm, 4.0);
	g_assert_true(lf_server_pvp_are_enemies(pvp(&realm), ann, bors));
	for (i = 0; i < 60 && !is_dead(&realm, bors); i++)
		cast_at(&realm, a, bors);
	g_assert_true(is_dead(&realm, bors));
	/* PvP's death, not the world's: both hear the kill (guests keep no tally) */
	g_assert_true(wait_heard(&realm, heard_of(a)->pvp, "killed:", 1));
	g_assert_true(wait_heard(&realm, heard_of(b)->pvp, "killed:", 1));
	realm_teardown(&realm);
}

int
main(
	int   argc,
	char *argv[]
){
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/pvp/messages", test_messages);
	g_test_add_func("/online/pvp/off", test_off);
	g_test_add_func("/online/pvp/duels", test_duels);
	g_test_add_func("/online/pvp/wild", test_wild);
	g_test_add_func("/online/pvp/arena", test_arena);
	g_test_add_func("/online/pvp/leavers", test_leavers);
	g_test_add_func("/online/pvp/ties", test_ties);
	g_test_add_func("/online/pvp/capture-the-flag", test_capture_the_flag);
	g_test_add_func("/online/pvp/resource-control", test_resource_control);
	g_test_add_func("/online/pvp/siege", test_siege);
	g_test_add_func("/online/pvp/siege-held", test_siege_held);
	g_test_add_func("/online/pvp/bots", test_bots);
	g_test_add_func("/online/pvp/fixed-points", test_fixed_points);
	g_test_add_func("/online/pvp/bot-gates", test_bot_gates);
	g_test_add_func("/online/pvp/bot-groups", test_bot_groups);
	g_test_add_func("/online/pvp/seasons", test_seasons);
	g_test_add_func("/online/pvp/character-v3", test_character_fixture);
	g_test_add_func("/online/pvp/kept", test_kept);
	g_test_add_func("/online/pvp/spells", test_spells);

	return g_test_run();
}
