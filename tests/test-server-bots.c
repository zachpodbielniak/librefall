/*
 * test-server-bots.c - the realm's bots: U17.2's brains on the server
 *                      (M17, U17.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a realm on 127.0.0.1 (plaintext, loopback only) in the same
 * process with a temporary SQLite store, rooms planned by an
 * LfServerPlanSource, and guest clients:
 *
 *   - identities: a bot is a local seat of the realm without a
 *     connection, a replicated body with the bot flag a client sees, a
 *     guest's realm character; bad names and places refused; nobody may
 *     register a bot's account; a full realm gives a bot's seat to a
 *     player who logs in;
 *   - fill-ins: a player's "/bots fill" (the world action) brings a tank
 *     and a healer into the player's group; they follow the player
 *     (through a door of the same map pixel, U19.1's party travel; not
 *     to another pixel without a journey),
 *     the tank taunts the foe off the player, the healer heals, the foe
 *     falls to the bots' blows; the mirror agrees with the server; a
 *     player invited into the full party takes a bot's place; dismiss;
 *     a fill-in leaves when its player does;
 *   - crews: a room of bots-rooms gets its crew at the start, the crew's
 *     leader hunts a far foe, the crew shrinks as a player comes and is
 *     back on the realm event "bots-fill" after the player went;
 *   - answers: the bots answer a ready check;
 *   - state: a group is stored without its bots, a bot's character never;
 *   - load: N bots (LF_BOT_LOAD_COUNT, default 100) in N / 5 rooms of ten
 *     foes each for a simulated minute: the tick budget, the mirror
 *     against the server, few refusals, and nothing left behind (bodies,
 *     seats, groups, mirrors) once they are gone.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#define ROOM "dungeon:101,200"
#define OTHER_ROOM "dungeon:5,5"

typedef struct {
	gchar              *dir;
	gchar              *store;
	LfServerConfig     *config;
	LfServer           *server;
	LfServerPlanSource *plans;
	GPtrArray          *clients;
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

/* simulated seconds of the world and the bots, with the network served */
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

/* a foe of a plan: id, position, health, damage */
static void
add_foe(
	GVariantBuilder *foes,
	guint            id,
	const gchar     *name,
	gdouble          x,
	gdouble          z,
	guint            health,
	guint            damage
){
	GVariantDict d;

	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "id", "u", (guint32)id);
	g_variant_dict_insert(&d, "name", "s", name);
	g_variant_dict_insert(&d, "mobile", "i", 0);
	g_variant_dict_insert(&d, "level", "u", 2u);
	g_variant_dict_insert(&d, "health", "u", (guint32)health);
	g_variant_dict_insert(&d, "damage-min", "u", (guint32)damage);
	g_variant_dict_insert(&d, "damage-max", "u", (guint32)damage);
	g_variant_dict_insert(&d, "armor", "u", 0u);
	g_variant_dict_insert(&d, "speed", "d", 3.0);
	g_variant_dict_insert(&d, "x", "d", x);
	g_variant_dict_insert(&d, "y", "d", 0.0);
	g_variant_dict_insert(&d, "z", "d", z);
	g_variant_dict_insert(&d, "gold", "u", 5u);
	g_variant_builder_add_value(foes, g_variant_dict_end(&d));
}

/* a plan of @count foes, the first at (@x, 0, 0), the others in a row */
static GVariant *
plan_of(
	guint   count,
	gdouble x,
	guint   health,
	guint   damage
){
	GVariantBuilder foes;
	GVariantDict plan;
	guint i;

	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < count; i++)
		add_foe(&foes, 10 + i, "Rat", x + (gdouble)(i % 5) * 3.0, (gdouble)(i / 5) * 3.0, health, damage);
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	return g_variant_dict_end(&plan);
}

static void
realm_setup(
	Realm    *realm,
	gboolean  start
){
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-bots-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "allow-plaintext", TRUE, "realm-name", "Bot Realm", "auth-burst", 100u,
	             "auth-rate", 100.0, "max-speed", 1000.0, "attack-interval", 0.4,
	             "foe-attack-interval", 1.0, "respawn-seconds", 2u, "mail-delay", 0u,
	             "foe-respawn-seconds", 0u, "bots-enabled", TRUE, "bots-difficulty", "expert",
	             NULL);
	realm->plans = lf_server_plan_source_new();
	if (start) {
		realm->server = lf_server_new(realm->config, &error);
		g_assert_no_error(error);
		lf_server_world_set_room_source(lf_server_get_world(realm->server),
		                                LF_SERVER_ROOM_SOURCE(realm->plans));
		lf_server_world_set_seed(lf_server_get_world(realm->server), 7);
		g_assert_true(lf_server_start(realm->server, &error));
		g_assert_no_error(error);
	}
}

static void
realm_start(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(realm->server),
	                                LF_SERVER_ROOM_SOURCE(realm->plans));
	lf_server_world_set_seed(lf_server_get_world(realm->server), 7);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
}

static void
realm_stop(Realm *realm)
{
	guint i;

	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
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
	g_clear_object(&realm->plans);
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

static void
on_notice(
	LfOnlineClient *client,
	gint            kind,
	const gchar    *text,
	gpointer        user_data
){
	(void)client;
	(void)kind;
	g_ptr_array_add((GPtrArray *)user_data, g_strdup(text));
}

static void
on_party_event(
	LfOnlineParty *party,
	gint           kind,
	const gchar   *account,
	const gchar   *name,
	const gchar   *text,
	guint          number,
	gpointer       user_data
){
	(void)party;
	(void)account;
	(void)name;
	(void)text;
	(void)number;
	g_ptr_array_add((GPtrArray *)user_data,
	                g_strdup(lf_enum_to_nick(LF_TYPE_PARTY_EVENT_KIND, kind)));
}

/* a guest online; its notices and group events are kept on it */
static LfOnlineClient *
guest(
	Realm       *realm,
	const gchar *display
){
	LfOnlineClient *client;
	GPtrArray *notices;
	GPtrArray *events;

	client = lf_online_client_new();
	lf_online_client_set_plaintext(client, TRUE);
	g_ptr_array_add(realm->clients, client);
	notices = g_ptr_array_new_with_free_func(g_free);
	events = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(client), "notices", notices, (GDestroyNotify)g_ptr_array_unref);
	g_object_set_data_full(G_OBJECT(client), "events", events, (GDestroyNotify)g_ptr_array_unref);
	g_signal_connect(client, "notice", G_CALLBACK(on_notice), notices);
	g_signal_connect(lf_online_party_get_for_client(client), "event", G_CALLBACK(on_party_event), events);
	g_assert_true(lf_online_client_connect(client, "127.0.0.1", lf_server_get_port(realm->server),
	                                       LF_ONLINE_MODE_GUEST, "", "", display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	return client;
}

static void
enter(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *room,
	gdouble         x
){
	g_assert_true(lf_online_client_enter(client, room, x, 0.0, 0.0, 0.0));
	run_for(realm, 0.2);
}

static gboolean
has_prefix(
	GPtrArray   *list,
	const gchar *prefix
){
	guint i;

	for (i = 0; i < list->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(list, i), prefix))
			return TRUE;
	return FALSE;
}

typedef struct {
	GPtrArray   *list;
	const gchar *prefix;
} Heard;

static gboolean
heard(gpointer data)
{
	return has_prefix(((Heard *)data)->list, ((Heard *)data)->prefix);
}

/* forgets what @client heard so far */
static void
forget(LfOnlineClient *client)
{
	g_ptr_array_set_size((GPtrArray *)g_object_get_data(G_OBJECT(client), "notices"), 0);
	g_ptr_array_set_size((GPtrArray *)g_object_get_data(G_OBJECT(client), "events"), 0);
}

static gboolean
wait_heard(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *what,
	const gchar    *prefix
){
	Heard wanted;

	wanted.list = (GPtrArray *)g_object_get_data(G_OBJECT(client), what);
	wanted.prefix = prefix;
	return run_until(realm, heard, &wanted, 10.0);
}

/* the foe @id of @room: alive? (its health) */
static gboolean
foe_alive(
	Realm       *realm,
	const gchar *room,
	guint32      want,
	guint       *health
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) foes = NULL;
	GVariantIter iter;
	guint32 id;
	const gchar *name;
	gboolean alive;
	guint32 hp;
	gdouble x;
	gdouble y;
	gdouble z;

	snapshot = lf_server_world_describe_room(lf_server_get_world(realm->server), room);
	g_assert_nonnull(snapshot);
	foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z)) {
		if (id == want) {
			if (health != NULL)
				*health = hp;
			return alive;
		}
	}
	g_assert_not_reached();
	return FALSE;
}

/* the bots of @room */
static guint
bots_in(
	Realm       *realm,
	const gchar *room
){
	g_autoptr(GPtrArray) players = NULL;
	guint count;
	guint i;

	players = lf_server_list_room_players(realm->server, room);
	count = 0;
	for (i = 0; i < players->len; i++)
		if (lf_server_is_player_bot(realm->server, (const gchar *)g_ptr_array_index(players, i)))
			count++;
	return count;
}

static gdouble
flat_distance(
	const gdouble *a,
	const gdouble *b
){
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static void
assert_mirror(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	lf_server_bots_check_mirror(lf_server_get_bots(realm->server), &error);
	g_assert_no_error(error);
}

/* ------------------------------------------------------------------ */
/* Identities                                                         */

static gboolean
bot_seen(gpointer data)
{
	g_autoptr(GArray) entities = NULL;
	guint i;

	entities = lf_online_client_list_entities(LF_ONLINE_CLIENT(data));
	for (i = 0; i < entities->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		guint32 flags;

		if (lf_online_client_get_entity(LF_ONLINE_CLIENT(data), g_array_index(entities, guint64, i), &kind,
		                                &name, NULL, NULL, &flags) &&
		    kind == LF_ONLINE_ENTITY_PLAYER && (flags & LF_ONLINE_PLAYER_FLAG_BOT) != 0 &&
		    g_strcmp0(name, "Testbot") == 0)
			return TRUE;
	}
	return FALSE;
}

static void
test_identity(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) profile = NULL;
	g_autoptr(GPtrArray) players = NULL;
	LfOnlineClient *client;
	LfOnlineClient *refused;
	g_autoptr(GVariant) character = NULL;
	Realm realm;

	realm_setup(&realm, FALSE);
	g_object_set(realm.config, "max-players", 3u, "room-capacity", 3u, NULL);
	realm_start(&realm);

	/* --- bad names and places --- */
	g_assert_false(lf_server_add_bot(realm.server, "robot-1", "Robbie", ROOM, 0, 0, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_add_bot(realm.server, "bot-1", "!", ROOM, 0, 0, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_add_bot(realm.server, "bot-1", "Testbot", "nowhere", 0, 0, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_add_bot(realm.server, "bot-1", "Testbot", ROOM, NAN, 0, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_server_account_is_bot("bot-7"));
	g_assert_false(lf_server_account_is_bot("guest-7"));

	/* --- a bot: a seat without a connection, a guest's character --- */
	g_assert_true(lf_server_add_bot(realm.server, "bot-1", "Testbot", ROOM, 1.0, 0.0, 1.0, 90.0, &error));
	g_assert_no_error(error);
	g_assert_false(lf_server_add_bot(realm.server, "bot-1", "Testbot", ROOM, 0, 0, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_server_get_bot_count(realm.server), ==, 1);
	g_assert_cmpuint(lf_server_get_player_count(realm.server), ==, 0);
	g_assert_true(lf_server_is_player_bot(realm.server, "bot-1"));
	g_assert_true(lf_server_is_player_guest(realm.server, "bot-1"));
	g_assert_cmpstr(lf_server_get_player_room(realm.server, "bot-1"), ==, ROOM);
	players = lf_server_list_room_players(realm.server, ROOM);
	g_assert_cmpuint(players->len, ==, 1);
	character = lf_server_world_get_character(lf_server_get_world(realm.server), "bot-1");
	g_assert_nonnull(character);
	g_assert_true(lf_server_place_bot(realm.server, "bot-1", NULL, 2.0, 0.0, 2.0, 45.0, &error));
	g_assert_false(lf_server_place_bot(realm.server, "guest-1", NULL, 2.0, 0.0, 2.0, 45.0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- a player sees its body, flagged --- */
	client = guest(&realm, "Watcher");
	g_assert_cmpuint(lf_server_get_player_count(realm.server), ==, 1);
	enter(&realm, client, ROOM, 0.0);
	g_assert_true(run_until(&realm, bot_seen, client, 10.0));

	/* --- nobody registers a bot's account --- */
	refused = lf_online_client_new();
	lf_online_client_set_plaintext(refused, TRUE);
	g_ptr_array_add(realm.clients, refused);
	g_assert_true(lf_online_client_connect(refused, "127.0.0.1", lf_server_get_port(realm.server),
	                                       LF_ONLINE_MODE_REGISTER, "bot-9", "a long password here",
	                                       "Fake", NULL));
	g_assert_true(run_until(&realm, settled, refused, 30.0));
	g_assert_cmpint(lf_online_client_get_state(refused), ==, LF_ONLINE_STATE_REFUSED);

	/* --- a full realm: a bot's seat goes to the player --- */
	g_assert_true(lf_server_add_bot(realm.server, "bot-2", "Testbot Two", ROOM, 0, 0, 0, 0, &error));
	g_assert_no_error(error);
	g_assert_false(lf_server_add_bot(realm.server, "bot-3", "Testbot Three", ROOM, 0, 0, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	guest(&realm, "Latecomer");
	g_assert_cmpuint(lf_server_get_player_count(realm.server), ==, 2);
	g_assert_cmpuint(lf_server_get_bot_count(realm.server), ==, 1);

	/* --- nothing of a bot is stored --- */
	g_assert_true(lf_server_remove_bot(realm.server, lf_server_is_player_bot(realm.server, "bot-1")
	                                   ? "bot-1" : "bot-2"));
	g_assert_false(lf_server_remove_bot(realm.server, "bot-1"));
	g_assert_cmpuint(lf_server_get_bot_count(realm.server), ==, 0);
	profile = lf_server_store_load_account(lf_server_get_store(realm.server), "bot-1", &error);
	g_assert_null(profile);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Fill-ins                                                           */

static const gchar *
bot_of_role(
	Realm     *realm,
	LfBotRole  role
){
	g_autoptr(GPtrArray) bots = NULL;
	guint i;

	bots = lf_server_bots_list(lf_server_get_bots(realm->server));
	for (i = 0; i < bots->len; i++) {
		LfBot *bot;

		bot = lf_server_bots_get_bot(lf_server_get_bots(realm->server),
		                             (const gchar *)g_ptr_array_index(bots, i));
		if (lf_bot_get_role(bot) == role)
			return lf_actor_get_name(lf_bot_get_actor(bot)) != NULL
			       ? lf_server_actor_get_account(LF_SERVER_ACTOR(lf_bot_get_actor(bot))) : NULL;
	}
	return NULL;
}

static guint
group_size(
	Realm       *realm,
	const gchar *account
){
	g_auto(GStrv) members = NULL;

	members = lf_server_groups_list_members(lf_server_get_groups(realm->server), account);
	return members != NULL ? g_strv_length(members) : 0;
}

static void
test_fill_party(void)
{
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) refused = NULL;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfServerBots *bots;
	LfServerBotsStats stats;
	const gchar *tank;
	const gchar *healer;
	const gchar *player;
	gdouble at[3];
	gdouble mine[3];
	guint health;
	Realm realm;

	realm_setup(&realm, FALSE);
	g_object_set(realm.config, "bots-party-size", 3u, NULL);
	/* a strong rat right beside the player */
	g_assert_true(lf_server_plan_source_set_plan(realm.plans, ROOM, plan_of(1, 4.0, 160, 4), &error));
	g_assert_no_error(error);
	realm_start(&realm);
	bots = lf_server_get_bots(realm.server);

	a = guest(&realm, "Adela");
	player = lf_online_client_get_account(a);
	/* not in a place: refused */
	refused = lf_server_bots_fill_party(bots, player, 2, NULL, &error);
	g_assert_null(refused);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	enter(&realm, a, ROOM, 0.0);
	refused = lf_server_bots_fill_party(bots, player, 1, "wizard", &error);
	g_assert_null(refused);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* --- /bots fill 2 tank healer, as the client sends it --- */
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_BOTS, 0,
	                                      "fill tank healer", 2));
	g_assert_true(wait_heard(&realm, a, "notices", "Bots joined:"));
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 2);
	g_assert_cmpuint(group_size(&realm, player), ==, 3);
	tank = bot_of_role(&realm, LF_BOT_ROLE_TANK);
	healer = bot_of_role(&realm, LF_BOT_ROLE_HEALER);
	g_assert_nonnull(tank);
	g_assert_nonnull(healer);
	g_assert_cmpstr(lf_server_bots_get_owner(bots, tank), ==, player);
	g_assert_null(lf_server_bots_get_crew_room(bots, tank));
	g_assert_cmpstr(lf_server_groups_get_leader(lf_server_get_groups(realm.server), tank), ==, player);
	/* the party is full now */
	refused = lf_server_bots_fill_party(bots, player, 1, NULL, &error);
	g_assert_null(refused);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the fight: the tank takes the rat, the healer heals, the rat falls --- */
	advance(&realm, 1.0);
	assert_mirror(&realm);
	/* the gaps unit: the bots tell the group their vitals: the frames get every bar */
	run_for(&realm, 0.5);
	{
		LfPartyMember *member;

		member = lf_online_party_get_member(lf_online_party_get_for_client(a), healer);
		g_assert_nonnull(member);
		g_assert_cmpuint(member->max_health, >, 1);
		g_assert_cmpuint(member->max_magicka, >, 0);
		g_assert_cmpuint(member->max_fatigue, >, 0);
		g_assert_cmpuint(member->fatigue, <=, member->max_fatigue);
	}
	advance(&realm, 25.0);
	assert_mirror(&realm);
	g_assert_false(foe_alive(&realm, ROOM, 10, &health));
	lf_server_bots_get_stats(bots, &stats);
	g_test_message("fill-ins: %" G_GUINT64_FORMAT " thinks, %" G_GUINT64_FORMAT " requests, %"
	               G_GUINT64_FORMAT " refusals, %" G_GUINT64_FORMAT " kills; tank %u taunts, healer %u heals",
	               stats.thinks, stats.requests, stats.refusals, stats.kills,
	               lf_bot_get_taunts(lf_server_bots_get_bot(bots, tank)),
	               lf_bot_get_heals(lf_server_bots_get_bot(bots, healer)));
	g_assert_cmpuint(stats.kills, >=, 1);
	g_assert_cmpuint(lf_bot_get_taunts(lf_server_bots_get_bot(bots, tank)), >=, 1);
	g_assert_cmpuint(lf_bot_get_heals(lf_server_bots_get_bot(bots, healer)), >=, 1);
	g_assert_cmpuint(lf_server_actor_get_swings(lf_server_bots_get_actor(bots, tank)), >, 0);
	/* the world never had to refuse anything: the bots act on the server's state */
	g_assert_cmpuint(stats.refusals, ==, 0);

	/* --- they follow the player --- */
	lf_online_client_update_position(a, 6.0, 0.0, 6.0, 0.0);
	run_for(&realm, 0.3);
	lf_online_client_update_position(a, 6.0, 0.0, 12.0, 0.0);
	run_for(&realm, 0.3);
	advance(&realm, 6.0);
	g_assert_true(lf_server_get_player_position(realm.server, player, mine));
	g_assert_true(lf_server_get_player_position(realm.server, tank, at));
	g_assert_cmpfloat(flat_distance(at, mine), <, 5.0);
	g_assert_true(lf_server_get_player_position(realm.server, healer, at));
	g_assert_cmpfloat(flat_distance(at, mine), <, 6.0);

	/* --- a player invited into the full party takes a bot's place --- */
	b = guest(&realm, "Bertram");
	enter(&realm, b, ROOM, 1.0);
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(a),
	                                     lf_online_client_get_account(b)));
	g_assert_true(wait_heard(&realm, b, "events", "invited"));
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(b), player, TRUE));
	run_for(&realm, 0.3);
	advance(&realm, 1.5);
	g_assert_cmpuint(group_size(&realm, player), ==, 3);
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 1);
	g_assert_cmpstr(lf_server_groups_get_leader(lf_server_get_groups(realm.server),
	                                            lf_online_client_get_account(b)), ==, player);

	/* --- U19.1 party travel: another map pixel without a journey, the
	 * follower waits; through a door of the same pixel it walks to where
	 * the leader left and comes in where the leader stands --- */
	enter(&realm, a, OTHER_ROOM, 0.0);
	advance(&realm, 1.5);
	g_assert_cmpuint(bots_in(&realm, OTHER_ROOM), ==, 0);
	g_assert_cmpuint(bots_in(&realm, ROOM), ==, 1);
	enter(&realm, a, ROOM, 0.0);
	advance(&realm, 1.5);
	enter(&realm, a, "exterior:101,200", 0.0);
	advance(&realm, 8.0);
	g_assert_cmpuint(bots_in(&realm, "exterior:101,200"), ==, 1);

	/* --- dismissed --- */
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_BOTS, 0,
	                                      "dismiss", 0));
	g_assert_true(wait_heard(&realm, a, "notices", "Bots dismissed: 1"));
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 0);
	g_assert_cmpuint(group_size(&realm, player), ==, 2);

	/* --- a fill-in leaves with its player --- */
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(b), LF_WORLD_ACTION_BOTS, 0,
	                                      "fill", 1));
	g_assert_true(wait_heard(&realm, b, "notices", "only the group's leader asks for bots"));
	forget(a);
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_BOTS, 0,
	                                      "fill", 1));
	g_assert_true(wait_heard(&realm, a, "notices", "Bots joined:"));
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 1);
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_BOTS, 0,
	                                      "list", 0));
	g_assert_true(wait_heard(&realm, a, "notices", "Your bots:"));
	lf_online_client_disconnect(a);
	run_for(&realm, 0.5);
	advance(&realm, 1.5);
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Crews                                                              */

static void
test_crews(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) list = NULL;
	LfOnlineClient *visitor;
	LfServerBots *bots;
	LfServerBotsStats stats;
	const gchar *leader;
	Realm realm;

	realm_setup(&realm, FALSE);
	/* a rat far beyond the foes' senses: the crew must go to it */
	g_assert_true(lf_server_plan_source_set_plan(realm.plans, ROOM, plan_of(1, 40.0, 40, 2), &error));
	g_assert_no_error(error);
	g_object_set(realm.config, "bots-rooms", ROOM "; " OTHER_ROOM, "bots-per-room", 3u,
	             "bots-fill-period", 60u, "bots-loot", "gold", NULL);
	realm_start(&realm);
	bots = lf_server_get_bots(realm.server);

	/* --- the first tick: a crew in each room, one group each --- */
	advance(&realm, 0.1);
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 6);
	g_assert_cmpuint(bots_in(&realm, ROOM), ==, 3);
	g_assert_cmpuint(bots_in(&realm, OTHER_ROOM), ==, 3);
	list = lf_server_bots_list(bots);
	leader = (const gchar *)g_ptr_array_index(list, 0);
	g_assert_cmpstr(lf_server_bots_get_crew_room(bots, leader), ==, ROOM);
	g_assert_cmpuint(group_size(&realm, leader), ==, 3);
	g_assert_cmpint(lf_bot_get_command(lf_server_bots_get_bot(bots, leader)), ==, LF_BOT_COMMAND_HOLD);

	/* --- the hunt: the far rat falls; its gold is taken --- */
	advance(&realm, 30.0);
	assert_mirror(&realm);
	g_assert_false(foe_alive(&realm, ROOM, 10, NULL));
	lf_server_bots_get_stats(bots, &stats);
	g_test_message("crews: %" G_GUINT64_FORMAT " kills, %" G_GUINT64_FORMAT " requests, %"
	               G_GUINT64_FORMAT " refusals", stats.kills, stats.requests, stats.refusals);
	g_assert_cmpuint(stats.kills, ==, 1);
	g_assert_cmpuint(stats.refusals, ==, 0);

	/* --- a player comes: the crew makes room --- */
	visitor = guest(&realm, "Visitor");
	enter(&realm, visitor, ROOM, 0.0);
	advance(&realm, 1.5);
	g_assert_cmpuint(bots_in(&realm, ROOM), ==, 2);
	g_assert_cmpuint(bots_in(&realm, OTHER_ROOM), ==, 3);

	/* --- the player goes; the realm event brings the crew back --- */
	enter(&realm, visitor, "exterior:3,3", 0.0);
	advance(&realm, 1.5);
	g_assert_cmpuint(bots_in(&realm, ROOM), ==, 2);
	/* 60 game seconds at the default 12 per real second */
	advance(&realm, 6.0);
	g_assert_cmpuint(bots_in(&realm, ROOM), ==, 3);

	/* --- a player in a full realm: crews give their seats first --- */
	g_assert_true(lf_server_bots_make_room(bots));
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 5);
	lf_server_bots_clear(bots);
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 0);
	g_assert_cmpuint(lf_server_groups_get_count(lf_server_get_groups(realm.server)), ==, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Doors                                                              */

static gboolean
door_open(
	Realm   *realm,
	guint32  want
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) doors = NULL;
	GVariantIter iter;
	guint32 id;
	gboolean open;
	gboolean locked;

	snapshot = lf_server_world_describe_room(lf_server_get_world(realm->server), ROOM);
	g_assert_nonnull(snapshot);
	doors = g_variant_lookup_value(snapshot, "doors", G_VARIANT_TYPE("a(ubb)"));
	g_variant_iter_init(&iter, doors);
	while (g_variant_iter_next(&iter, "(ubb)", &id, &open, &locked))
		if (id == want)
			return open && !locked;
	g_assert_not_reached();
	return FALSE;
}

static void
test_doors(void)
{
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) joined = NULL;
	GVariantBuilder doors;
	GVariantDict plan;
	LfServerActor *actor;
	LfOnlineClient *a;
	guint64 door;
	guint tries;
	Realm realm;

	realm_setup(&realm, FALSE);
	/* a locked door beside the start, and a magically held one */
	g_variant_builder_init(&doors, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_parsed(&doors, "{'id': <uint32 20>, 'x': <1.0>, 'y': <0.0>, 'z': <0.0>, "
	                             "'open': <false>, 'locked': <true>, 'lock': <uint32 3>}");
	g_variant_builder_add_parsed(&doors, "{'id': <uint32 21>, 'x': <0.0>, 'y': <0.0>, 'z': <1.0>, "
	                             "'open': <false>, 'locked': <true>, 'lock': <uint32 25>}");
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "doors", g_variant_builder_end(&doors));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	g_assert_true(lf_server_plan_source_set_plan(realm.plans, ROOM, g_variant_dict_end(&plan), &error));
	g_assert_no_error(error);
	realm_start(&realm);
	a = guest(&realm, "Doorman");
	enter(&realm, a, ROOM, 0.0);
	joined = lf_server_bots_fill_party(lf_server_get_bots(realm.server), lf_online_client_get_account(a), 1,
	                                   "tank", &error);
	g_assert_no_error(error);
	actor = lf_server_bots_get_actor(lf_server_get_bots(realm.server), joined[0]);
	g_assert_true(lf_server_place_bot(realm.server, joined[0], NULL, 0.5, 0.0, 0.5, 0.0, &error));

	/* --- the magic lock holds whatever the bot tries --- */
	door = lf_server_world_get_entity_id(lf_server_get_world(realm.server), ROOM, 21);
	g_assert_false(lf_server_actor_open_door(actor, door));
	g_assert_false(door_open(&realm, 21));

	/* --- the plain lock: picked or bashed open, as a player would --- */
	door = lf_server_world_get_entity_id(lf_server_get_world(realm.server), ROOM, 20);
	g_assert_cmpuint(door, !=, 0);
	for (tries = 0; tries < 300 && !door_open(&realm, 20); tries++)
		lf_server_actor_open_door(actor, door);
	g_test_message("doors: open after %u tries (%u refusals)", tries, lf_server_actor_get_refusals(actor));
	g_assert_true(door_open(&realm, 20));
	g_assert_true(lf_server_actor_request(actor, LF_WORLD_ACTION_CHARACTER, 0, NULL, 0));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Answers                                                            */

static void
test_answers(void)
{
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) joined = NULL;
	LfOnlineClient *a;
	Realm realm;

	realm_setup(&realm, FALSE);
	realm_start(&realm);
	a = guest(&realm, "Asker");
	enter(&realm, a, ROOM, 0.0);
	joined = lf_server_bots_fill_party(lf_server_get_bots(realm.server), lf_online_client_get_account(a), 2,
	                                   NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_strv_length(joined), ==, 2);
	/* a tank first, then a healer: what the party lacks */
	g_assert_cmpint(lf_bot_get_role(lf_server_bots_get_bot(lf_server_get_bots(realm.server), joined[0])), ==,
	                LF_BOT_ROLE_TANK);
	g_assert_cmpint(lf_bot_get_role(lf_server_bots_get_bot(lf_server_get_bots(realm.server), joined[1])), ==,
	                LF_BOT_ROLE_HEALER);
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(a), LF_PARTY_COMMAND_READY_CHECK,
	                                   NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, a, "events", "ready-check"));
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(a), LF_PARTY_COMMAND_READY, NULL,
	                                   NULL, 1));
	advance(&realm, 0.2);
	/* everybody answered: the check is done before its time runs out */
	g_assert_true(wait_heard(&realm, a, "events", "ready-done"));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* State                                                              */

static void
test_state(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) groups = NULL;
	g_autoptr(GVariant) character = NULL;
	g_auto(GStrv) joined = NULL;
	g_autofree gchar *text = NULL;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Realm realm;

	realm_setup(&realm, FALSE);
	realm_start(&realm);
	a = guest(&realm, "Keeper");
	b = guest(&realm, "Friend");
	enter(&realm, a, ROOM, 0.0);
	enter(&realm, b, ROOM, 0.0);
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(a), lf_online_client_get_account(b)));
	g_assert_true(wait_heard(&realm, b, "events", "invited"));
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(b), NULL, TRUE));
	run_for(&realm, 0.3);
	joined = lf_server_bots_fill_party(lf_server_get_bots(realm.server), lf_online_client_get_account(a), 2,
	                                   NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(group_size(&realm, lf_online_client_get_account(a)), ==, 4);

	/* --- the group is stored with its players only --- */
	g_assert_true(lf_server_groups_save(lf_server_get_groups(realm.server), &error));
	g_assert_no_error(error);
	stored = lf_server_store_load_groups(lf_server_get_store(realm.server), &error);
	g_assert_no_error(error);
	groups = g_variant_lookup_value(stored, "groups", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(groups), ==, 1);
	text = g_variant_print(groups, FALSE);
	g_assert_null(strstr(text, "bot-"));
	g_assert_nonnull(strstr(text, lf_online_client_get_account(a)));

	/* --- and the bot's realm character never --- */
	character = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_CHARACTER,
	                                        joined[0], &error);
	g_assert_null(character);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- a stopped server leaves no bot in its groups --- */
	realm_stop(&realm);
	realm_start(&realm);
	g_assert_null(lf_server_groups_get_leader(lf_server_get_groups(realm.server), joined[0]));
	g_assert_cmpuint(lf_server_bots_get_count(lf_server_get_bots(realm.server)), ==, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Load                                                               */

static void
test_load(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GString) rooms = NULL;
	g_autoptr(GPtrArray) samples = NULL;
	LfServerBotsStats stats;
	LfServerBots *bots;
	const gchar *env;
	gint64 worst;
	gint64 total;
	gdouble average;
	gdouble seconds;
	guint count;
	guint room_count;
	guint before;
	guint ticks;
	guint i;
	Realm realm;

	env = g_getenv("LF_BOT_LOAD_COUNT");
	count = env != NULL ? (guint)g_ascii_strtoull(env, NULL, 10) : 100;
	count = CLAMP(count, 5u, 1000u);
	env = g_getenv("LF_BOT_LOAD_SECONDS");
	seconds = env != NULL ? g_ascii_strtod(env, NULL) : 60.0;
	seconds = CLAMP(seconds, 1.0, 3600.0);
	room_count = (count + 4) / 5;
	before = lf_server_body_get_live_count();

	realm_setup(&realm, FALSE);
	rooms = g_string_new(NULL);
	for (i = 0; i < room_count; i++) {
		g_autofree gchar *key = NULL;

		key = g_strdup_printf("dungeon:%u,%u", 100 + i, 300 + i);
		g_assert_true(lf_server_plan_source_set_plan(realm.plans, key, plan_of(10, 6.0, 30, 7), &error));
		g_assert_no_error(error);
		g_string_append_printf(rooms, "%s%s", i > 0 ? ";" : "", key);
	}
	g_object_set(realm.config, "bots-rooms", rooms->str, "bots-per-room", 5u, "bots-max", count,
	             "max-players", count + 8, "max-rooms", room_count + 8, "foe-respawn-seconds", 20u,
	             "bots-loot", "gold", "bots-thinks-per-tick", 1000u, NULL);
	realm_start(&realm);
	bots = lf_server_get_bots(realm.server);

	/* --- every crew in its room --- */
	lf_server_bots_advance(bots, 0.05);
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, count);
	g_assert_cmpuint(lf_server_body_get_live_count(), >=, before + count + room_count * 10);

	/* --- a simulated minute, tick by tick: the realm's whole tick timed --- */
	samples = g_ptr_array_new();
	worst = 0;
	total = 0;
	ticks = (guint)(seconds * 20.0);
	for (i = 0; i < ticks; i++) {
		gint64 start;
		gint64 spent;

		start = g_get_monotonic_time();
		lf_server_bots_advance(bots, 0.05);
		spent = g_get_monotonic_time() - start;
		total += spent;
		worst = MAX(worst, spent);
		if (i % 20 == 19)
			assert_mirror(&realm);
	}
	average = (gdouble)total / (gdouble)ticks;
	lf_server_bots_get_stats(bots, &stats);
	g_test_message("load: %u bots in %u rooms (%u foes), %u ticks: realm tick %.0f us average, %"
	               G_GINT64_FORMAT " us worst; bots' share %.0f us average, %" G_GINT64_FORMAT
	               " us worst; %" G_GUINT64_FORMAT " thinks, %" G_GUINT64_FORMAT " requests, %"
	               G_GUINT64_FORMAT " refusals, %" G_GUINT64_FORMAT " kills, %" G_GUINT64_FORMAT
	               " deaths; %u bodies mirrored",
	               count, room_count, room_count * 10, ticks, average, worst,
	               (gdouble)stats.tick_us_total / (gdouble)MAX(stats.ticks, 1), stats.tick_us_max,
	               stats.thinks, stats.requests, stats.refusals, stats.kills, stats.deaths,
	               lf_server_body_get_live_count() - before);
	/* the realm ticks every 50 ms: the whole tick stays well inside it */
	g_assert_cmpfloat(average, <, 25000.0);
	g_assert_cmpuint(stats.kills, >, 0);
	g_assert_cmpuint(stats.refusals, ==, 0);
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, count);

	/* --- nothing left behind --- */
	lf_server_bots_clear(bots);
	g_assert_cmpuint(lf_server_bots_get_count(bots), ==, 0);
	g_assert_cmpuint(lf_server_get_bot_count(realm.server), ==, 0);
	g_assert_cmpuint(lf_server_groups_get_count(lf_server_get_groups(realm.server)), ==, 0);
	lf_server_bots_get_stats(bots, &stats);
	g_assert_cmpuint(stats.mirrored_rooms, ==, 0);
	realm_teardown(&realm);
	g_assert_cmpuint(lf_server_body_get_live_count(), ==, before);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);

	g_test_add_func("/server-bots/identity", test_identity);
	g_test_add_func("/server-bots/fill-party", test_fill_party);
	g_test_add_func("/server-bots/crews", test_crews);
	g_test_add_func("/server-bots/doors", test_doors);
	g_test_add_func("/server-bots/answers", test_answers);
	g_test_add_func("/server-bots/state", test_state);
	g_test_add_func("/server-bots/load", test_load);
	return g_test_run();
}
