/*
 * test-online-finder.c - the group finder on the realm (M19, U19.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a realm on 127.0.0.1 (plaintext, loopback only) in the same
 * process with a temporary SQLite store, rooms planned by an
 * LfServerPlanSource, and clients (guests, or registered accounts where a
 * restart needs the same account back).  The finder's clock is moved with
 * lf_server_finder_advance(), so nothing waits for real minutes.
 *
 *   - rules: the seats of each kind, role words, the finder messages'
 *     checks, instance room keys, finder-raids;
 *   - a dungeon: five players alone (a flexible one) form a group by role,
 *     the tank leads, the instance admits its members only, its foe falls,
 *     the quest is paid, members quit and the instance closes;
 *   - a delve with bots: one player starts at once with four bots, a
 *     newcomer of the group takes a bot's seat, outsiders are refused,
 *     the bots go with the instance;
 *   - a raid: a party queued by its leader and three players alone fill a
 *     raid of six; a raid group; finder-raids; a full instance;
 *   - failure paths in the queue: leaving, a party member disconnecting,
 *     a decline, silence, a disconnect while proposed, role swaps, the
 *     queue's timeout, every instance in use;
 *   - failure paths in an instance: an offline seat kept and lost, a bot
 *     backfilling a freed seat, a member leaving the group;
 *   - a restart: tickets with their ages, an instance and its members,
 *     completions; the hand-written finder record fixture;
 *   - party travel: a leader's journey takes the members near, arrives
 *     with them, ends with the leader; the fill-in bot follows through a
 *     door and on the journey, and waits elsewhere;
 *   - shared quests: an offer to the group and its answer.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"

#define DX (101)
#define DY (200)
#define DUNGEON "dungeon:101,200"
#define OUTSIDE "exterior:101,200"
#define OTHER_ROOM "dungeon:5,5"
#define PASSWORD "correct horse battery staple"

#define TANK   (1u << LF_BOT_ROLE_TANK)
#define HEALER (1u << LF_BOT_ROLE_HEALER)
#define DAMAGE (1u << LF_BOT_ROLE_DAMAGE)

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

static LfServerFinder *
finder(Realm *realm)
{
	return lf_server_get_finder(realm->server);
}

/* one round of the finder's work: its clock a second on, the realm ticking */
static void
step(Realm *realm)
{
	lf_server_finder_advance(finder(realm), 1.05);
	run_for(realm, 0.15);
}

/* simulated seconds of the bots (their balance and brains) */
static void
bots_advance(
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
add_foe(
	GVariantBuilder *foes,
	guint            id,
	gdouble          x,
	guint            health
){
	GVariantDict d;

	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "id", "u", (guint32)id);
	g_variant_dict_insert(&d, "name", "s", "Rat");
	g_variant_dict_insert(&d, "mobile", "i", 0);
	g_variant_dict_insert(&d, "level", "u", 1u);
	g_variant_dict_insert(&d, "health", "u", (guint32)health);
	g_variant_dict_insert(&d, "damage-min", "u", 1u);
	g_variant_dict_insert(&d, "damage-max", "u", 1u);
	g_variant_dict_insert(&d, "armor", "u", 0u);
	g_variant_dict_insert(&d, "speed", "d", 0.0);
	g_variant_dict_insert(&d, "x", "d", x);
	g_variant_dict_insert(&d, "y", "d", 0.0);
	g_variant_dict_insert(&d, "z", "d", 0.0);
	g_variant_dict_insert(&d, "gold", "u", 1u);
	g_variant_builder_add_value(foes, g_variant_dict_end(&d));
}

/* a plan of @count frail rats in a row from x = 1 */
static GVariant *
plan_of(guint count)
{
	GVariantBuilder foes;
	GVariantDict plan;
	guint i;

	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < count; i++)
		add_foe(&foes, 10 + i, 1.0 + (gdouble)i * 0.5, 1);
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	return g_variant_dict_end(&plan);
}

static void
realm_setup(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-finder-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "allow-plaintext", TRUE, "allow-registration", TRUE, "realm-name", "Finder Realm",
	             "auth-burst", 200u, "auth-rate", 200.0, "max-speed", 1000.0, "attack-interval", 0.05,
	             "foe-aggro-radius", 0.0, "foe-respawn-seconds", 0u, "mail-delay", 0u,
	             "bots-enabled", FALSE, "bots-difficulty", "expert", "finder-fill-after", 600u,
	             "finder-offline-seconds", 30u, NULL);
	realm->plans = lf_server_plan_source_new();
	g_assert_true(lf_server_plan_source_set_plan(realm->plans, DUNGEON, plan_of(2), &error));
	g_assert_no_error(error);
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

/* ------------------------------------------------------------------ */
/* Clients                                                            */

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

/* finder events as "kind:text" (and "kind:who" kept as "who" lines) */
static void
on_finder_event(
	LfOnlineFinder *view,
	gint            kind,
	const gchar    *name,
	const gchar    *activity,
	const gchar    *text,
	guint           number,
	gpointer        user_data
){
	(void)view;
	(void)activity;
	g_ptr_array_add((GPtrArray *)user_data, g_strdup_printf("%s:%s:%s:%u",
	                lf_enum_to_nick(LF_TYPE_FINDER_EVENT_KIND, kind), name, text, number));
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
	g_ptr_array_add((GPtrArray *)user_data, g_strdup_printf("%s:%s:%s:%d",
	                lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind), name, text, number));
}

static void
watch(LfOnlineClient *client)
{
	GPtrArray *notices;
	GPtrArray *events;
	GPtrArray *world;

	notices = g_ptr_array_new_with_free_func(g_free);
	events = g_ptr_array_new_with_free_func(g_free);
	world = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(client), "notices", notices, (GDestroyNotify)g_ptr_array_unref);
	g_object_set_data_full(G_OBJECT(client), "events", events, (GDestroyNotify)g_ptr_array_unref);
	g_object_set_data_full(G_OBJECT(client), "world", world, (GDestroyNotify)g_ptr_array_unref);
	g_signal_connect(client, "notice", G_CALLBACK(on_notice), notices);
	g_signal_connect(lf_online_finder_get_for_client(client), "event", G_CALLBACK(on_finder_event), events);
	g_signal_connect(lf_online_world_get_for_client(client), "event", G_CALLBACK(on_world_event), world);
}

static LfOnlineClient *
join(
	Realm        *realm,
	LfOnlineMode  mode,
	const gchar  *account,
	const gchar  *display
){
	LfOnlineClient *client;

	client = lf_online_client_new();
	lf_online_client_set_plaintext(client, TRUE);
	g_ptr_array_add(realm->clients, client);
	watch(client);
	g_assert_true(lf_online_client_connect(client, "127.0.0.1", lf_server_get_port(realm->server), mode,
	                                       account, mode == LF_ONLINE_MODE_GUEST ? "" : PASSWORD, display,
	                                       NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	return client;
}

static LfOnlineClient *
guest(
	Realm       *realm,
	const gchar *display
){
	return join(realm, LF_ONLINE_MODE_GUEST, "", display);
}

static const gchar *
account_of(LfOnlineClient *client)
{
	return lf_online_client_get_account(client);
}

static LfOnlineFinder *
view_of(LfOnlineClient *client)
{
	return lf_online_finder_get_for_client(client);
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
send_queue(
	LfOnlineClient *client,
	LfFinderKind    kind,
	gint            x,
	gint            y,
	guint           tier,
	guint           roles
){
	return lf_online_finder_request(view_of(client), LF_FINDER_COMMAND_QUEUE, kind, x, y, tier, roles,
	                                "Castle Test");
}

static gboolean
send_command(
	LfOnlineClient  *client,
	LfFinderCommand  command,
	guint            roles,
	const gchar     *text
){
	return lf_online_finder_request(view_of(client), command, LF_FINDER_KIND_DUNGEON, 0, 0, 0, roles, text);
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

static void
forget(LfOnlineClient *client)
{
	g_ptr_array_set_size((GPtrArray *)g_object_get_data(G_OBJECT(client), "notices"), 0);
	g_ptr_array_set_size((GPtrArray *)g_object_get_data(G_OBJECT(client), "events"), 0);
	g_ptr_array_set_size((GPtrArray *)g_object_get_data(G_OBJECT(client), "world"), 0);
}

typedef struct {
	LfOnlineClient *client;
	LfFinderStatus  status;
} Standing;

static gboolean
stands(gpointer data)
{
	Standing *s;

	s = (Standing *)data;
	return lf_online_finder_get_status(view_of(s->client)) == s->status;
}

/* the client's view reaches @status */
static gboolean
wait_status(
	Realm          *realm,
	LfOnlineClient *client,
	LfFinderStatus  status
){
	Standing s;

	s.client = client;
	s.status = status;
	return run_until(realm, stands, &s, 10.0);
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

/* the role a member holds, from the client's view of its instance or proposal */
static gint
role_in_view(
	LfOnlineClient *client,
	const gchar    *account
){
	GVariantIter iter;
	const gchar *member;
	const gchar *display;
	guint8 role;
	guint8 state;
	gboolean bot;

	g_variant_iter_init(&iter, lf_online_finder_get_members(view_of(client)));
	while (g_variant_iter_next(&iter, "(&s&syyb)", &member, &display, &role, &state, &bot))
		if (g_strcmp0(member, account) == 0)
			return role;
	return -1;
}

/* --- a foe of a running room --- */

typedef struct {
	Realm          *realm;
	LfOnlineClient *client;
	const gchar    *room;
	guint32         foe;
	gint64          last;
} Slay;

static gboolean
foe_alive(
	Realm       *realm,
	const gchar *room,
	guint32      want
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
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z))
		if (id == want)
			return alive;
	g_assert_not_reached();
	return FALSE;
}

static gboolean
slain(gpointer data)
{
	Slay *s;
	gint64 now;

	s = (Slay *)data;
	if (!foe_alive(s->realm, s->room, s->foe))
		return TRUE;
	now = g_get_monotonic_time();
	if (now - s->last >= 60 * 1000) {
		s->last = now;
		lf_online_world_request(lf_online_world_get_for_client(s->client), LF_WORLD_ACTION_ATTACK,
		                        lf_server_world_get_entity_id(lf_server_get_world(s->realm->server), s->room,
		                                                      s->foe), NULL, 0);
	}
	return FALSE;
}

static void
slay(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *room,
	guint32         foe
){
	Slay s;

	s.realm = realm;
	s.client = client;
	s.room = room;
	s.foe = foe;
	s.last = 0;
	g_assert_true(run_until(realm, slain, &s, 15.0));
}

/* ------------------------------------------------------------------ */
/* Rules                                                              */

static void
test_rules(void)
{
	g_autoptr(LfServerConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autofree gchar *base = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *words = NULL;
	guint slots[3];
	guint mask;

	/* --- seats --- */
	g_assert_cmpuint(lf_finder_get_slots(LF_FINDER_KIND_DUNGEON, 0, slots), ==, 5);
	g_assert_cmpuint(slots[LF_BOT_ROLE_TANK], ==, 1);
	g_assert_cmpuint(slots[LF_BOT_ROLE_HEALER], ==, 1);
	g_assert_cmpuint(slots[LF_BOT_ROLE_DAMAGE], ==, 3);
	g_assert_cmpuint(lf_finder_get_slots(LF_FINDER_KIND_DELVE, 0, slots), ==, 5);
	g_assert_cmpuint(lf_finder_get_slots(LF_FINDER_KIND_RAID, 10, slots), ==, 10);
	g_assert_cmpuint(slots[LF_BOT_ROLE_TANK], ==, 2);
	g_assert_cmpuint(slots[LF_BOT_ROLE_HEALER], ==, 2);
	g_assert_cmpuint(slots[LF_BOT_ROLE_DAMAGE], ==, 6);
	g_assert_cmpuint(lf_finder_get_slots(LF_FINDER_KIND_RAID, 25, slots), ==, 25);
	g_assert_cmpuint(slots[LF_BOT_ROLE_HEALER], ==, 5);
	g_assert_cmpuint(lf_finder_get_slots(LF_FINDER_KIND_RAID, 2, slots), ==, 6);

	/* --- role words --- */
	g_assert_true(lf_finder_roles_from_string("tank, dps", &mask));
	g_assert_cmpuint(mask, ==, TANK | DAMAGE);
	g_assert_true(lf_finder_roles_from_string("any", &mask));
	g_assert_cmpuint(mask, ==, LF_FINDER_ROLES_ALL);
	g_assert_true(lf_finder_roles_from_string("", &mask));
	g_assert_cmpuint(mask, ==, 0);
	g_assert_false(lf_finder_roles_from_string("tank wizard", &mask));
	words = lf_finder_roles_to_string(HEALER | DAMAGE);
	g_assert_cmpstr(words, ==, "healer damage");

	/* --- messages --- */
	good = g_variant_ref_sink(g_variant_new("(yyiiuus)", (guint8)LF_FINDER_COMMAND_QUEUE,
	                                        (guint8)LF_FINDER_KIND_DELVE, 101, 200, 11u, TANK, "Hold"));
	g_assert_true(lf_online_validate(LF_ONLINE_OPCODE_FINDER, good, &error));
	g_assert_no_error(error);
	/* a delve of tier 12, a dungeon with a tier, no roles, off the map, a bad command, a bad quest */
	bad = g_variant_ref_sink(g_variant_new("(yyiiuus)", (guint8)LF_FINDER_COMMAND_QUEUE,
	                                       (guint8)LF_FINDER_KIND_DELVE, 101, 200, 12u, TANK, ""));
	g_assert_false(lf_online_validate(LF_ONLINE_OPCODE_FINDER, bad, &error));
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new("(yyiiuus)", (guint8)LF_FINDER_COMMAND_QUEUE,
	                                       (guint8)LF_FINDER_KIND_DUNGEON, 101, 200, 1u, TANK, ""));
	g_assert_false(lf_finder_validate_payload(LF_ONLINE_OPCODE_FINDER, bad));
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new("(yyiiuus)", (guint8)LF_FINDER_COMMAND_QUEUE,
	                                       (guint8)LF_FINDER_KIND_DUNGEON, 101, 200, 0u, 0u, ""));
	g_assert_false(lf_finder_validate_payload(LF_ONLINE_OPCODE_FINDER, bad));
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new("(yyiiuus)", (guint8)LF_FINDER_COMMAND_QUEUE,
	                                       (guint8)LF_FINDER_KIND_RAID, 1000, 200, 0u, TANK, ""));
	g_assert_false(lf_finder_validate_payload(LF_ONLINE_OPCODE_FINDER, bad));
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new("(yyiiuus)", (guint8)99, (guint8)0, 0, 0, 0u, 0u, ""));
	g_assert_false(lf_finder_validate_payload(LF_ONLINE_OPCODE_FINDER, bad));
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new("(yyiiuus)", (guint8)LF_FINDER_COMMAND_SHARE, (guint8)0, 0, 0,
	                                       0u, 0u, "no spaces"));
	g_assert_false(lf_finder_validate_payload(LF_ONLINE_OPCODE_FINDER, bad));
	g_clear_pointer(&bad, g_variant_unref);
	/* a state in an instance needs an instance key; an event needs a good quest */
	bad = g_variant_ref_sink(g_variant_new("(yyiiuuxuuuys@a(ssyyb)tsuub)", (guint8)LF_FINDER_STATUS_INSTANCE,
	                                       (guint8)0, 101, 200, 0u, TANK, (gint64)0, 0u, 0u, 0u, (guint8)0,
	                                       "x", g_variant_new_array(G_VARIANT_TYPE("(ssyyb)"), NULL, 0),
	                                       (guint64)1, DUNGEON, 0u, 0u, FALSE));
	g_assert_false(lf_finder_validate_payload(LF_ONLINE_OPCODE_FINDER_STATE, bad));
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new("(ysssu)", (guint8)LF_FINDER_EVENT_QUEST_OFFER, "A", "", "a b",
	                                       0u));
	g_assert_false(lf_finder_validate_payload(LF_ONLINE_OPCODE_FINDER_EVENT, bad));

	/* --- instance room keys --- */
	g_assert_true(lf_online_room_key_parse("dungeon:101,200:f12", NULL, NULL, NULL));
	g_assert_cmpstr(lf_online_room_key_get_instance("dungeon:101,200:f12"), ==, "f12");
	g_assert_null(lf_online_room_key_get_instance(DUNGEON));
	g_assert_null(lf_online_room_key_get_instance(OUTSIDE));
	base = lf_online_room_key_get_base("dungeon:101,200:delve-3");
	g_assert_cmpstr(base, ==, DUNGEON);
	g_assert_false(lf_online_room_key_parse("dungeon:101,200:", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("dungeon:101,200:f 1", NULL, NULL, NULL));
	g_assert_true(lf_online_instance_tag_is_valid("f_1.wing-2"));
	g_assert_true(lf_online_instance_tag_is_valid("012345678901234567890123456789012345678901234567"));
	g_assert_false(lf_online_instance_tag_is_valid("0123456789012345678901234567890123456789012345678"));

	/* --- finder-raids --- */
	config = lf_server_config_new();
	g_object_set(config, "bind", "127.0.0.1", "allow-plaintext", TRUE, "finder-raids", "101,200=Raid Hall; 5,5",
	             NULL);
	g_assert_true(lf_server_config_find_finder_raid(config, 101, 200, &name, &error));
	g_assert_cmpstr(name, ==, "Raid Hall");
	g_assert_true(lf_server_config_find_finder_raid(config, 5, 5, NULL, &error));
	g_assert_false(lf_server_config_find_finder_raid(config, 6, 5, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_server_config_validate(config, &error));
	g_object_set(config, "finder-raids", "101;200=Nowhere", NULL);
	g_assert_false(lf_server_config_validate(config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
}

/* ------------------------------------------------------------------ */
/* A dungeon of five                                                  */

static void
test_dungeon(void)
{
	g_autoptr(GError) error = NULL;
	LfOnlineClient *t;
	LfOnlineClient *h;
	LfOnlineClient *d[3];
	LfOnlineClient *outsider;
	LfServerVitals before;
	LfServerVitals after;
	const gchar *room;
	g_autofree gchar *instance = NULL;
	guint objective;
	gboolean completed;
	guint i;
	Realm realm;

	realm_setup(&realm);
	realm_start(&realm);
	t = guest(&realm, "Tamsin");
	h = guest(&realm, "Hollis");
	d[0] = guest(&realm, "Dorran");
	d[1] = guest(&realm, "Dagny");
	d[2] = guest(&realm, "Desmond");
	outsider = guest(&realm, "Osgood");

	/* --- five tickets: the first damage dealer could tank too --- */
	g_assert_true(send_queue(d[0], LF_FINDER_KIND_DUNGEON, DX, DY, 0, TANK | DAMAGE));
	g_assert_true(wait_status(&realm, d[0], LF_FINDER_STATUS_QUEUED));
	g_assert_true(wait_heard(&realm, d[0], "events", "queued:"));
	g_assert_cmpstr(lf_online_finder_get_activity(view_of(d[0]), NULL, NULL, NULL, NULL), ==, "Castle Test");
	g_assert_true(send_queue(t, LF_FINDER_KIND_DUNGEON, DX, DY, 0, TANK));
	g_assert_true(send_queue(h, LF_FINDER_KIND_DUNGEON, DX, DY, 0, HEALER));
	g_assert_true(send_queue(d[1], LF_FINDER_KIND_DUNGEON, DX, DY, 0, DAMAGE));
	run_for(&realm, 0.2);
	g_assert_cmpuint(lf_server_finder_get_queued(finder(&realm)), ==, 4);
	/* nothing yet: four players for five seats, and no bots */
	step(&realm);
	g_assert_cmpint(lf_server_finder_get_status(finder(&realm), account_of(t)), ==, LF_FINDER_STATUS_QUEUED);
	/* queueing twice is refused */
	g_assert_true(send_queue(t, LF_FINDER_KIND_DUNGEON, DX, DY, 0, TANK));
	g_assert_true(wait_heard(&realm, t, "events", "refused::you are queued already"));
	g_assert_true(send_queue(d[2], LF_FINDER_KIND_DUNGEON, DX, DY, 0, DAMAGE));
	run_for(&realm, 0.2);
	step(&realm);

	/* --- the proposal: the strict tank tanks, the flexible one deals damage --- */
	for (i = 0; i < 3; i++)
		g_assert_true(wait_status(&realm, d[i], LF_FINDER_STATUS_PROPOSED));
	g_assert_true(wait_status(&realm, t, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(wait_status(&realm, h, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(wait_heard(&realm, t, "events", "proposed:"));
	g_assert_cmpint(lf_online_finder_get_role(view_of(t)), ==, LF_BOT_ROLE_TANK);
	g_assert_cmpint(lf_online_finder_get_role(view_of(d[0])), ==, LF_BOT_ROLE_DAMAGE);
	g_assert_cmpint(role_in_view(h, account_of(h)), ==, LF_BOT_ROLE_HEALER);
	g_assert_cmpuint(g_variant_n_children(lf_online_finder_get_members(view_of(t))), ==, 5);
	g_assert_cmpuint(lf_online_finder_get_proposal(view_of(t), NULL), !=, 0);
	/* roles are fixed while a proposal waits */
	g_assert_true(send_command(t, LF_FINDER_COMMAND_ROLES, HEALER, NULL));
	g_assert_true(wait_heard(&realm, t, "events", "refused::answer the group found for you first"));

	/* --- everybody accepts --- */
	g_assert_true(send_command(t, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(h, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	for (i = 0; i < 3; i++)
		g_assert_true(send_command(d[i], LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	for (i = 0; i < 3; i++)
		g_assert_true(wait_status(&realm, d[i], LF_FINDER_STATUS_INSTANCE));
	g_assert_true(wait_status(&realm, t, LF_FINDER_STATUS_INSTANCE));
	g_assert_true(wait_heard(&realm, h, "events", "formed:Tamsin:"));
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 1);
	room = lf_server_finder_get_instance_room(finder(&realm), account_of(t));
	instance = g_strdup(room);
	g_assert_cmpstr(lf_online_room_key_get_instance(instance), ==, "f1");
	g_assert_true(g_str_has_prefix(instance, DUNGEON ":"));
	/* the group: the tank leads five */
	g_assert_cmpstr(lf_server_groups_get_leader(lf_server_get_groups(realm.server), account_of(d[2])), ==,
	                account_of(t));
	g_assert_cmpuint(group_size(&realm, account_of(t)), ==, 5);
	/* the room runs the dungeon's plan: two rats, a quest of two (60 % rounded up) */
	g_assert_true(lf_server_world_is_room_run(lf_server_get_world(realm.server), instance));
	g_assert_false(lf_server_world_is_room_run(lf_server_get_world(realm.server), DUNGEON));
	g_assert_cmpuint(lf_server_finder_get_progress(finder(&realm), account_of(t), &objective, &completed), ==, 0);
	g_assert_cmpuint(objective, ==, 2);
	g_assert_false(completed);
	g_assert_cmpstr(lf_online_finder_get_instance(view_of(h), &room) != 0 ? room : "", ==, instance);

	/* --- only the group gets in --- */
	enter(&realm, outsider, instance, 0.0);
	g_assert_true(wait_heard(&realm, outsider, "notices", "that instance belongs to another group"));
	g_assert_null(lf_server_get_player_room(realm.server, account_of(outsider)));
	enter(&realm, t, instance, 0.0);
	g_assert_cmpstr(lf_server_get_player_room(realm.server, account_of(t)), ==, instance);
	enter(&realm, h, instance, 0.2);
	g_assert_cmpint(role_in_view(t, account_of(t)), ==, LF_BOT_ROLE_TANK);

	/* --- the quest: both rats fall, everyone online is paid --- */
	g_assert_true(lf_server_world_get_vitals(lf_server_get_world(realm.server), account_of(h), &before));
	slay(&realm, t, instance, 10);
	g_assert_true(wait_heard(&realm, d[1], "events", "progress:"));
	slay(&realm, h, instance, 11);
	g_assert_true(wait_heard(&realm, d[1], "events", "completed:"));
	g_assert_true(has_prefix((GPtrArray *)g_object_get_data(G_OBJECT(t), "events"), "completed::" ));
	g_assert_true(lf_server_world_get_vitals(lf_server_get_world(realm.server), account_of(h), &after));
	g_assert_cmpuint(after.gold, >=, before.gold + 150);
	g_assert_cmpuint(lf_server_finder_get_completions(finder(&realm), account_of(d[2])), ==, 1);
	lf_server_finder_get_progress(finder(&realm), account_of(t), NULL, &completed);
	g_assert_true(completed);
	/* the classic dungeon is another room: its rats still stand */
	enter(&realm, outsider, DUNGEON, 0.0);
	g_assert_true(foe_alive(&realm, DUNGEON, 10));

	/* --- members quit; the last one closes the instance --- */
	g_assert_true(send_command(d[2], LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(wait_status(&realm, d[2], LF_FINDER_STATUS_IDLE));
	g_assert_true(wait_heard(&realm, t, "events", "departed:Desmond:quit"));
	g_assert_null(lf_server_groups_get_leader(lf_server_get_groups(realm.server), account_of(d[2])));
	/* a member who left may not come back in */
	enter(&realm, d[2], instance, 0.0);
	g_assert_true(wait_heard(&realm, d[2], "notices", "that instance belongs to another group"));
	g_assert_true(send_command(d[2], LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(wait_heard(&realm, d[2], "events", "refused::you are in no instance"));
	g_assert_true(send_command(d[0], LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(send_command(d[1], LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(send_command(h, LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(wait_status(&realm, h, LF_FINDER_STATUS_IDLE));
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 1);
	g_assert_true(send_command(t, LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(wait_heard(&realm, t, "events", "departed:Tamsin:quit"));
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 0);
	/* a closed instance turns everyone away */
	enter(&realm, outsider, instance, 0.0);
	g_assert_true(wait_heard(&realm, outsider, "notices", "that instance has closed"));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* A delve with bots                                                  */

static void
test_delve_bots(void)
{
	g_auto(GStrv) members = NULL;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	const gchar *room;
	g_autofree gchar *instance = NULL;
	guint bots;
	guint i;
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "bots-enabled", TRUE, "finder-fill-after", 0u, NULL);
	realm_start(&realm);
	a = guest(&realm, "Aveline");
	b = guest(&realm, "Bertram");
	c = guest(&realm, "Cosima");
	enter(&realm, a, OUTSIDE, 0.0);
	enter(&realm, b, OUTSIDE, 1.0);

	/* --- one healer for a delve of tier 3: it starts at once, short --- */
	g_assert_true(send_queue(a, LF_FINDER_KIND_DELVE, DX, DY, 3, HEALER));
	step(&realm);
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_PROPOSED));
	g_assert_cmpuint(g_variant_n_children(lf_online_finder_get_members(view_of(a))), ==, 1);
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_INSTANCE));
	run_for(&realm, 0.2);

	/* --- four bots took the other seats, in the group and the room --- */
	members = lf_server_finder_list_members(finder(&realm), account_of(a));
	g_assert_cmpuint(g_strv_length(members), ==, 5);
	g_assert_cmpuint(lf_server_bots_get_count(lf_server_get_bots(realm.server)), ==, 4);
	g_assert_cmpuint(group_size(&realm, account_of(a)), ==, 5);
	room = lf_server_finder_get_instance_room(finder(&realm), account_of(a));
	instance = g_strdup(room);
	g_assert_cmpuint(bots_in(&realm, instance), ==, 4);
	bots = 0;
	for (i = 0; members[i] != NULL; i++) {
		if (!lf_server_account_is_bot(members[i]))
			continue;
		bots++;
		g_assert_cmpstr(lf_server_bots_get_owner(lf_server_get_bots(realm.server), members[i]), ==,
		                account_of(a));
	}
	g_assert_cmpuint(bots, ==, 4);
	g_assert_cmpint(role_in_view(a, account_of(a)), ==, LF_BOT_ROLE_HEALER);
	{
		guint tanks;
		guint damage;
		GVariantIter iter;
		const gchar *member;
		const gchar *display;
		guint8 role;
		guint8 state;
		gboolean bot;

		tanks = damage = 0;
		g_variant_iter_init(&iter, lf_online_finder_get_members(view_of(a)));
		while (g_variant_iter_next(&iter, "(&s&syyb)", &member, &display, &role, &state, &bot)) {
			if (!bot)
				continue;
			tanks += role == LF_BOT_ROLE_TANK;
			damage += role == LF_BOT_ROLE_DAMAGE;
			g_assert_cmpint(state, ==, LF_FINDER_MEMBER_INSIDE);
		}
		g_assert_cmpuint(tanks, ==, 1);
		g_assert_cmpuint(damage, ==, 3);
	}
	g_assert_cmpstr(lf_online_finder_get_activity(view_of(a), NULL, NULL, NULL, &i), ==, "Castle Test");
	g_assert_cmpuint(i, ==, 3);

	/* --- the bots stay in the instance while their leader is outside --- */
	bots_advance(&realm, 3.0);
	g_assert_cmpuint(bots_in(&realm, instance), ==, 4);

	/* --- a newcomer of the group takes a bot's seat --- */
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(a), account_of(b)));
	run_for(&realm, 0.3);
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(b), account_of(a), TRUE));
	run_for(&realm, 0.3);
	g_assert_cmpstr(lf_server_groups_get_leader(lf_server_get_groups(realm.server), account_of(b)), ==,
	                account_of(a));
	enter(&realm, b, instance, 0.5);
	g_assert_cmpstr(lf_server_get_player_room(realm.server, account_of(b)), ==, instance);
	g_assert_true(wait_heard(&realm, a, "events", "joined:Bertram:"));
	g_clear_pointer(&members, g_strfreev);
	members = lf_server_finder_list_members(finder(&realm), account_of(a));
	g_assert_cmpuint(g_strv_length(members), ==, 5);
	g_assert_cmpuint(lf_server_bots_get_count(lf_server_get_bots(realm.server)), ==, 3);
	g_assert_cmpint(lf_server_finder_get_status(finder(&realm), account_of(b)), ==, LF_FINDER_STATUS_INSTANCE);

	/* --- an outsider is turned away --- */
	enter(&realm, c, instance, 0.0);
	g_assert_true(wait_heard(&realm, c, "notices", "that instance belongs to another group"));

	/* --- the players quit: the instance closes, its bots go --- */
	g_assert_true(send_command(b, LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_IDLE));
	g_assert_true(send_command(a, LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_IDLE));
	run_for(&realm, 0.3);
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 0);
	g_assert_cmpuint(lf_server_bots_get_count(lf_server_get_bots(realm.server)), ==, 0);
	g_assert_cmpuint(bots_in(&realm, instance), ==, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* A raid                                                             */

static void
test_raid(void)
{
	LfOnlineClient *leader;
	LfOnlineClient *m1;
	LfOnlineClient *m2;
	LfOnlineClient *s[3];
	LfOnlineClient *late;
	const gchar *instance;
	guint i;
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "finder-raid-size", 6u, "finder-raids", "101,200=Raid Hall", NULL);
	realm_start(&realm);
	leader = guest(&realm, "Leofric");
	m1 = guest(&realm, "Mirela");
	m2 = guest(&realm, "Mattias");
	s[0] = guest(&realm, "Saoirse");
	s[1] = guest(&realm, "Sander");
	s[2] = guest(&realm, "Selwyn");
	late = guest(&realm, "Latimer");

	/* --- a party of three --- */
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(leader), account_of(m1)));
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(leader), account_of(m2)));
	run_for(&realm, 0.3);
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(m1), account_of(leader), TRUE));
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(m2), account_of(leader), TRUE));
	run_for(&realm, 0.3);
	g_assert_cmpuint(group_size(&realm, account_of(leader)), ==, 3);

	/* the members set their roles; a member may not queue the party */
	g_assert_true(send_command(m1, LF_FINDER_COMMAND_ROLES, HEALER, NULL));
	g_assert_true(send_command(m2, LF_FINDER_COMMAND_ROLES, DAMAGE, NULL));
	g_assert_true(send_queue(m1, LF_FINDER_KIND_RAID, DX, DY, 0, HEALER));
	g_assert_true(wait_heard(&realm, m1, "events", "refused::your group's leader queues the group"));
	/* finder-raids names the raids */
	g_assert_true(send_queue(leader, LF_FINDER_KIND_RAID, 5, 5, 0, TANK));
	g_assert_true(wait_heard(&realm, leader, "events", "refused::this realm runs no raid there"));
	/* two healers and a tank cannot fit with the leader as a fourth strict role? they fit: queue */
	g_assert_true(send_queue(leader, LF_FINDER_KIND_RAID, DX, DY, 0, TANK));
	g_assert_true(wait_status(&realm, m2, LF_FINDER_STATUS_QUEUED));
	g_assert_cmpstr(lf_online_finder_get_activity(view_of(m1), NULL, NULL, NULL, NULL), ==, "Raid Hall");
	g_assert_cmpuint(lf_server_finder_get_queued(finder(&realm)), ==, 3);

	/* --- three alone fill the other seats (two tanks, two healers, two damage) --- */
	g_assert_true(send_queue(s[0], LF_FINDER_KIND_RAID, DX, DY, 0, TANK));
	g_assert_true(send_queue(s[1], LF_FINDER_KIND_RAID, DX, DY, 0, HEALER));
	g_assert_true(send_queue(s[2], LF_FINDER_KIND_RAID, DX, DY, 0, DAMAGE));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(wait_status(&realm, leader, LF_FINDER_STATUS_PROPOSED));
	g_assert_cmpuint(g_variant_n_children(lf_online_finder_get_members(view_of(leader))), ==, 6);
	g_assert_true(send_command(leader, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(m1, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(m2, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	for (i = 0; i < 3; i++)
		g_assert_true(send_command(s[i], LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, s[2], LF_FINDER_STATUS_INSTANCE));

	/* --- a raid group of six, led by the party's leader --- */
	g_assert_cmpint(lf_server_groups_get_kind(lf_server_get_groups(realm.server), account_of(s[0])), ==,
	                LF_PARTY_KIND_RAID);
	g_assert_cmpuint(group_size(&realm, account_of(leader)), ==, 6);
	g_assert_cmpstr(lf_server_groups_get_leader(lf_server_get_groups(realm.server), account_of(s[1])), ==,
	                account_of(leader));
	g_assert_cmpint(role_in_view(leader, account_of(m1)), ==, LF_BOT_ROLE_HEALER);
	instance = lf_server_finder_get_instance_room(finder(&realm), account_of(leader));
	g_assert_nonnull(instance);

	/* --- a seventh of the raid group finds the instance full --- */
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(leader), account_of(late)));
	run_for(&realm, 0.3);
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(late), account_of(leader), TRUE));
	run_for(&realm, 0.3);
	g_assert_cmpuint(group_size(&realm, account_of(leader)), ==, 7);
	enter(&realm, late, instance, 0.0);
	g_assert_true(wait_heard(&realm, late, "notices", "the instance is full"));
	g_assert_null(lf_server_get_player_room(realm.server, account_of(late)));
	/* a seat comes free: then the newcomer gets in */
	g_assert_true(send_command(s[2], LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(wait_status(&realm, s[2], LF_FINDER_STATUS_IDLE));
	enter(&realm, late, instance, 0.5);
	g_assert_cmpstr(lf_server_get_player_room(realm.server, account_of(late)), ==, instance);
	g_assert_cmpint(lf_server_finder_get_status(finder(&realm), account_of(late)), ==, LF_FINDER_STATUS_INSTANCE);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Failure paths in the queue                                         */

static void
test_queue_failures(void)
{
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *p1;
	LfOnlineClient *p2;
	LfOnlineClient *x;
	LfOnlineClient *y;
	LfOnlineClient *z;
	gint64 waited;
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "finder-fill-after", 0u, "finder-queue-timeout", 60u, "finder-accept-seconds",
	             10u, "finder-instances-max", 1u, NULL);
	realm_start(&realm);
	a = guest(&realm, "Ansel");
	b = guest(&realm, "Brisa");

	/* --- leaving mid-queue --- */
	g_assert_true(send_queue(a, LF_FINDER_KIND_DUNGEON, 5, 5, 0, TANK));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_QUEUED));
	g_assert_true(send_command(a, LF_FINDER_COMMAND_LEAVE, 0, NULL));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_IDLE));
	g_assert_true(wait_heard(&realm, a, "events", "left:Ansel:left"));
	g_assert_true(send_command(a, LF_FINDER_COMMAND_LEAVE, 0, NULL));
	g_assert_true(wait_heard(&realm, a, "events", "refused::you are not queued"));
	g_assert_cmpuint(lf_server_finder_get_queued(finder(&realm)), ==, 0);

	/* --- role swaps while queued keep the place --- */
	g_assert_true(send_queue(a, LF_FINDER_KIND_DUNGEON, 5, 5, 0, TANK));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_QUEUED));
	lf_server_finder_advance(finder(&realm), 20.0);
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ROLES, HEALER | DAMAGE, NULL));
	g_assert_true(wait_heard(&realm, a, "events", "roles:Ansel:"));
	run_for(&realm, 0.2);
	g_assert_cmpuint(lf_online_finder_get_roles(view_of(a)), ==, HEALER | DAMAGE);
	g_assert_true(send_command(a, LF_FINDER_COMMAND_STATUS, 0, NULL));
	run_for(&realm, 0.2);
	waited = lf_online_finder_get_wait(view_of(a), NULL);
	g_assert_cmpint(waited, >=, 20);

	/* --- the queue's time runs out --- */
	lf_server_finder_advance(finder(&realm), 41.0);
	step(&realm);
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_IDLE));
	g_assert_true(wait_heard(&realm, a, "events", "expired::the queue time ran out"));

	/* --- a decline: the decliner is out, the other back at its place --- */
	forget(a);
	g_assert_true(send_queue(a, LF_FINDER_KIND_DUNGEON, DX, DY, 0, TANK));
	g_assert_true(send_queue(b, LF_FINDER_KIND_DUNGEON, DX, DY, 0, HEALER));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_DECLINE, 0, NULL));
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_IDLE));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_QUEUED));
	g_assert_true(wait_heard(&realm, a, "events", "declined:Brisa:declined"));
	g_assert_true(wait_heard(&realm, b, "events", "left:Brisa:declined"));
	/* answering what is not there */
	g_assert_true(send_command(b, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_heard(&realm, b, "events", "refused::no group was found for you"));

	/* --- silence: nobody answers, both are out --- */
	forget(a);
	forget(b);
	g_assert_true(send_queue(b, LF_FINDER_KIND_DUNGEON, DX, DY, 0, HEALER));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	run_for(&realm, 0.2);
	lf_server_finder_advance(finder(&realm), 11.0);
	step(&realm);
	/* the one who accepted goes back; the silent one is out */
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_IDLE));
	g_assert_true(wait_heard(&realm, b, "events", "left:Brisa:no answer"));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_QUEUED));

	/* --- a disconnect while proposed is a decline --- */
	x = guest(&realm, "Xander");
	g_assert_true(send_queue(x, LF_FINDER_KIND_DUNGEON, DX, DY, 0, DAMAGE));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(wait_status(&realm, x, LF_FINDER_STATUS_PROPOSED));
	lf_online_client_disconnect(x);
	run_for(&realm, 0.4);
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_QUEUED));
	g_assert_true(wait_heard(&realm, a, "events", "declined:"));
	g_assert_true(send_command(a, LF_FINDER_COMMAND_LEAVE, 0, NULL));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_IDLE));

	/* --- a party: a member's disconnect leaves the others queued at their place --- */
	p1 = guest(&realm, "Perrine");
	p2 = guest(&realm, "Piers");
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(p1), account_of(p2)));
	run_for(&realm, 0.3);
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(p2), account_of(p1), TRUE));
	run_for(&realm, 0.3);
	/* a party whose roles cannot be seated is refused */
	g_assert_true(send_command(p2, LF_FINDER_COMMAND_ROLES, TANK, NULL));
	run_for(&realm, 0.2);
	g_assert_true(send_queue(p1, LF_FINDER_KIND_DUNGEON, 7, 7, 0, TANK));
	g_assert_true(wait_heard(&realm, p1, "events", "refused::your group does not fit the seats"));
	g_assert_true(send_command(p2, LF_FINDER_COMMAND_ROLES, DAMAGE, NULL));
	run_for(&realm, 0.2);
	g_assert_true(send_queue(p1, LF_FINDER_KIND_DUNGEON, 7, 7, 0, TANK));
	g_assert_true(wait_status(&realm, p2, LF_FINDER_STATUS_QUEUED));
	/* a swap that would leave the party unseatable is refused */
	g_assert_true(send_command(p2, LF_FINDER_COMMAND_ROLES, TANK, NULL));
	g_assert_true(wait_heard(&realm, p2, "events", "refused::your group would no longer fit"));
	lf_server_finder_advance(finder(&realm), 15.0);
	lf_online_client_disconnect(p2);
	run_for(&realm, 0.4);
	g_assert_true(wait_heard(&realm, p1, "events", "queued::requeued"));
	g_assert_cmpint(lf_server_finder_get_status(finder(&realm), account_of(p1)), ==, LF_FINDER_STATUS_QUEUED);
	g_assert_true(send_command(p1, LF_FINDER_COMMAND_STATUS, 0, NULL));
	run_for(&realm, 0.2);
	g_assert_cmpint(lf_online_finder_get_wait(view_of(p1), NULL), >=, 15);
	g_assert_true(send_command(p1, LF_FINDER_COMMAND_LEAVE, 0, NULL));
	g_assert_true(wait_status(&realm, p1, LF_FINDER_STATUS_IDLE));

	/* --- every instance in use: the group waits in the queue --- */
	y = guest(&realm, "Yvaine");
	z = guest(&realm, "Zoltan");
	g_assert_true(send_queue(a, LF_FINDER_KIND_DUNGEON, DX, DY, 0, TANK));
	g_assert_true(send_queue(b, LF_FINDER_KIND_DUNGEON, DX, DY, 0, HEALER));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_INSTANCE));
	g_assert_true(send_queue(y, LF_FINDER_KIND_DUNGEON, 5, 5, 0, TANK));
	g_assert_true(send_queue(z, LF_FINDER_KIND_DUNGEON, 5, 5, 0, DAMAGE));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(wait_status(&realm, y, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(send_command(y, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(z, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_heard(&realm, y, "events", "refused::every instance is in use"));
	g_assert_true(wait_status(&realm, y, LF_FINDER_STATUS_QUEUED));
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 1);
	/* the instance closes: the waiting group forms */
	g_assert_true(send_command(a, LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_QUIT, 0, NULL));
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_IDLE));
	step(&realm);
	g_assert_true(wait_status(&realm, y, LF_FINDER_STATUS_PROPOSED));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Failure paths in an instance                                       */

static void
test_instance_failures(void)
{
	g_auto(GStrv) members = NULL;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	const gchar *instance;
	guint i;
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "finder-fill-after", 0u, NULL);
	realm_start(&realm);
	a = guest(&realm, "Arwen");
	b = guest(&realm, "Bodil");
	c = guest(&realm, "Cedric");

	g_assert_true(send_queue(a, LF_FINDER_KIND_DUNGEON, DX, DY, 0, TANK));
	g_assert_true(send_queue(b, LF_FINDER_KIND_DUNGEON, DX, DY, 0, HEALER));
	g_assert_true(send_queue(c, LF_FINDER_KIND_DUNGEON, DX, DY, 0, DAMAGE));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(c, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, c, LF_FINDER_STATUS_INSTANCE));
	instance = lf_server_finder_get_instance_room(finder(&realm), account_of(a));
	enter(&realm, a, instance, 0.0);
	enter(&realm, b, instance, 0.5);

	/* --- a role swap inside --- */
	g_assert_true(send_command(c, LF_FINDER_COMMAND_ROLES, HEALER, NULL));
	g_assert_true(wait_heard(&realm, a, "events", "roles:Cedric:"));
	run_for(&realm, 0.2);
	g_assert_cmpint(role_in_view(a, account_of(c)), ==, LF_BOT_ROLE_HEALER);

	/* --- leaving the group the others are in is leaving the instance --- */
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(c), LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0));
	run_for(&realm, 0.3);
	step(&realm);
	g_assert_true(wait_heard(&realm, a, "events", "departed:Cedric:left-group"));
	g_assert_true(wait_status(&realm, c, LF_FINDER_STATUS_IDLE));
	members = lf_server_finder_list_members(finder(&realm), account_of(a));
	g_assert_cmpuint(g_strv_length(members), ==, 2);

	/* --- offline: the seat is kept, then lost --- */
	lf_online_client_disconnect(b);
	run_for(&realm, 0.4);
	{
		GVariantIter iter;
		const gchar *member;
		const gchar *display;
		guint8 role;
		guint8 state;
		gboolean bot;
		gboolean seen;

		seen = FALSE;
		g_variant_iter_init(&iter, lf_online_finder_get_members(view_of(a)));
		while (g_variant_iter_next(&iter, "(&s&syyb)", &member, &display, &role, &state, &bot))
			if (g_strcmp0(display, "Bodil") == 0) {
				g_assert_cmpint(state, ==, LF_FINDER_MEMBER_OFFLINE);
				seen = TRUE;
			}
		g_assert_true(seen);
	}
	step(&realm);
	g_assert_cmpuint(g_variant_n_children(lf_online_finder_get_members(view_of(a))), ==, 2);
	lf_server_finder_advance(finder(&realm), 31.0);
	step(&realm);
	g_assert_true(wait_heard(&realm, a, "events", "departed:Bodil:offline"));
	g_clear_pointer(&members, g_strfreev);
	members = lf_server_finder_list_members(finder(&realm), account_of(a));
	g_assert_cmpuint(g_strv_length(members), ==, 1);

	/* --- with bots, a freed seat is backfilled --- */
	g_object_set(realm.config, "bots-enabled", TRUE, NULL);
	step(&realm);
	run_for(&realm, 0.2);
	g_clear_pointer(&members, g_strfreev);
	members = lf_server_finder_list_members(finder(&realm), account_of(a));
	g_assert_cmpuint(g_strv_length(members), ==, 5);
	for (i = 0; members[i] != NULL; i++)
		g_assert_true(g_strcmp0(members[i], account_of(a)) == 0 || lf_server_account_is_bot(members[i]));
	g_assert_cmpuint(bots_in(&realm, instance), ==, 4);
	/* the last player gone, the instance closes and its bots leave */
	lf_online_client_disconnect(a);
	run_for(&realm, 0.4);
	lf_server_finder_advance(finder(&realm), 31.0);
	step(&realm);
	run_for(&realm, 0.3);
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 0);
	g_assert_cmpuint(lf_server_bots_get_count(lf_server_get_bots(realm.server)), ==, 0);

	/* --- an instance nobody is in expires --- */
	realm_teardown(&realm);
}

static void
test_instance_expiry(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *room = NULL;
	GVariant *record;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "finder-fill-after", 0u, "finder-instance-empty-seconds", 60u, NULL);
	realm_start(&realm);
	a = guest(&realm, "Annika");
	b = guest(&realm, "Bastian");
	g_assert_true(send_queue(a, LF_FINDER_KIND_DUNGEON, DX, DY, 0, TANK));
	g_assert_true(send_queue(b, LF_FINDER_KIND_DUNGEON, DX, DY, 0, HEALER));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_INSTANCE));
	/* inside, the instance stays */
	enter(&realm, a, lf_server_finder_get_instance_room(finder(&realm), account_of(a)), 0.0);
	lf_server_finder_advance(finder(&realm), 61.0);
	step(&realm);
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 1);
	/* its room's memory is written (as when the realm stops) */
	room = g_strdup(lf_server_finder_get_instance_room(finder(&realm), account_of(a)));
	lf_server_world_save_rooms(lf_server_get_world(realm.server));
	record = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_ROOM, room, &error);
	g_assert_no_error(error);
	g_clear_pointer(&record, g_variant_unref);
	/* nobody inside for a minute: it closes */
	enter(&realm, a, OUTSIDE, 0.0);
	lf_server_finder_advance(finder(&realm), 61.0);
	step(&realm);
	g_assert_true(wait_heard(&realm, b, "events", "closed::expired"));
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_IDLE));
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 0);
	/* M19 integration: a closed instance leaves no room memory, then or later */
	lf_server_world_save_rooms(lf_server_get_world(realm.server));
	record = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_ROOM, room, &error);
	g_assert_null(record);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Restarts                                                           */

static void
test_restart(void)
{
	LfOnlineClient *r;
	LfOnlineClient *s;
	LfOnlineClient *t;
	g_autofree gchar *instance = NULL;
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "finder-fill-after", 0u, NULL);
	realm_start(&realm);
	r = join(&realm, LF_ONLINE_MODE_REGISTER, "rowan", "Rowan");
	s = join(&realm, LF_ONLINE_MODE_REGISTER, "sable", "Sable");
	t = join(&realm, LF_ONLINE_MODE_REGISTER, "tobin", "Tobin");

	/* rowan waits alone for another dungeon; sable and tobin get an instance */
	g_assert_true(send_queue(r, LF_FINDER_KIND_DUNGEON, 5, 5, 0, TANK));
	g_assert_true(send_queue(s, LF_FINDER_KIND_DUNGEON, DX, DY, 0, TANK));
	g_assert_true(send_queue(t, LF_FINDER_KIND_DUNGEON, DX, DY, 0, HEALER));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(send_command(s, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(t, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, s, LF_FINDER_STATUS_INSTANCE));
	instance = g_strdup(lf_server_finder_get_instance_room(finder(&realm), "sable"));
	enter(&realm, s, instance, 0.0);
	slay(&realm, s, instance, 10);
	run_for(&realm, 0.2);
	lf_server_finder_advance(finder(&realm), 25.0);
	g_assert_cmpint(lf_server_finder_get_status(finder(&realm), "rowan"), ==, LF_FINDER_STATUS_QUEUED);

	/* --- the realm restarts --- */
	realm_stop(&realm);
	realm_start(&realm);
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 1);
	g_assert_cmpstr(lf_server_finder_get_instance_room(finder(&realm), "tobin"), ==, instance);
	g_assert_cmpint(lf_server_finder_get_status(finder(&realm), "sable"), ==, LF_FINDER_STATUS_INSTANCE);
	{
		guint objective;

		g_assert_cmpuint(lf_server_finder_get_progress(finder(&realm), "sable", &objective, NULL), ==, 1);
		g_assert_cmpuint(objective, ==, 2);
	}
	/* the ticket waits parked until rowan is back */
	g_assert_cmpint(lf_server_finder_get_status(finder(&realm), "rowan"), ==, LF_FINDER_STATUS_IDLE);
	g_assert_cmpuint(lf_server_finder_get_queued(finder(&realm)), ==, 0);
	r = join(&realm, LF_ONLINE_MODE_LOGIN, "rowan", "Rowan");
	g_assert_true(wait_status(&realm, r, LF_FINDER_STATUS_QUEUED));
	g_assert_true(wait_heard(&realm, r, "events", "queued::restored"));
	g_assert_cmpint(lf_online_finder_get_wait(view_of(r), NULL), >=, 25);

	/* sable is back: the seat and the room are hers again; the instance's memory too */
	s = join(&realm, LF_ONLINE_MODE_LOGIN, "sable", "Sable");
	g_assert_true(wait_status(&realm, s, LF_FINDER_STATUS_INSTANCE));
	enter(&realm, s, instance, 0.0);
	g_assert_cmpstr(lf_server_get_player_room(realm.server, "sable"), ==, instance);
	g_assert_false(foe_alive(&realm, instance, 10));
	/* tobin never came back: the seat is lost after finder-offline-seconds */
	lf_server_finder_advance(finder(&realm), 31.0);
	step(&realm);
	g_assert_true(wait_heard(&realm, s, "events", "departed:Tobin:offline"));
	(void)t;
	realm_teardown(&realm);
}

/* the hand-written finder record of a realm, loaded by a starting server */
static void
test_fixture(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgMmoStore) store = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	GVariantBuilder changes;
	LfOnlineClient *rowan;
	Realm realm;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v8",
	                        "finder-realm.gvariant", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_no_error(error);
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), text, NULL,
	                                            NULL, &error);
	g_assert_no_error(error);

	realm_setup(&realm);
	store = lrg_mmo_store_new(realm.store, &error);
	g_assert_no_error(error);
	normal = g_variant_get_normal_form(stored);
	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	g_variant_builder_add(&changes, "(st@ay)", "librefall/finder", (guint64)0,
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_variant_get_data(normal),
	                                                g_variant_get_size(normal), 1));
	{
		/* the store borrows the batch: hold the only reference here */
		g_autoptr(GVariant) commit_batch = g_variant_ref_sink(g_variant_builder_end(&changes));

		g_assert_true(lrg_mmo_store_commit(store, commit_batch, &error));
	}
	g_assert_no_error(error);
	g_clear_object(&store);

	realm_start(&realm);
	g_assert_cmpuint(lf_server_finder_get_instance_count(finder(&realm)), ==, 1);
	g_assert_cmpstr(lf_server_finder_get_instance_room(finder(&realm), "sable"), ==, "dungeon:101,200:f7");
	g_assert_cmpint(lf_server_finder_get_status(finder(&realm), "tobin"), ==, LF_FINDER_STATUS_INSTANCE);
	g_assert_cmpuint(lf_server_finder_get_completions(finder(&realm), "sable"), ==, 2);
	{
		guint objective;
		gboolean completed;

		g_assert_cmpuint(lf_server_finder_get_progress(finder(&realm), "tobin", &objective, &completed), ==, 1);
		g_assert_cmpuint(objective, ==, 4);
		g_assert_false(completed);
	}
	/* rowan's ticket (twenty seconds old) comes back with rowan */
	rowan = join(&realm, LF_ONLINE_MODE_REGISTER, "rowan", "Rowan");
	g_assert_true(wait_status(&realm, rowan, LF_FINDER_STATUS_QUEUED));
	g_assert_cmpint(lf_online_finder_get_wait(view_of(rowan), NULL), >=, 20);
	g_assert_cmpstr(lf_online_finder_get_activity(view_of(rowan), NULL, NULL, NULL, NULL), ==, "Castle Test");
	realm_teardown(&realm);

	/* a damaged record stops the start and is kept as it was */
	realm_setup(&realm);
	store = lrg_mmo_store_new(realm.store, &error);
	g_assert_no_error(error);
	g_clear_pointer(&stored, g_variant_unref);
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 8, {'queue': <{'tickets': <[('dungeon-1-1', int64 5, [('rowan', uint32 1, uint32 1)])]>, "
		"'activities': <@a(syiius) []>}>}, {'queue': uint32 1})", NULL, NULL, &error);
	g_assert_no_error(error);
	g_clear_pointer(&normal, g_variant_unref);
	normal = g_variant_get_normal_form(stored);
	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	g_variant_builder_add(&changes, "(st@ay)", "librefall/finder", (guint64)0,
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_variant_get_data(normal),
	                                                g_variant_get_size(normal), 1));
	{
		/* the store borrows the batch: hold the only reference here */
		g_autoptr(GVariant) commit_batch = g_variant_ref_sink(g_variant_builder_end(&changes));

		g_assert_true(lrg_mmo_store_commit(store, commit_batch, &error));
	}
	g_clear_object(&store);
	realm.server = lf_server_new(realm.config, &error);
	g_assert_null(realm.server);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Party travel                                                       */

static gboolean
in_room_of(gpointer data)
{
	gpointer *pair;

	pair = (gpointer *)data;
	return bots_in((Realm *)pair[0], (const gchar *)pair[1]) == 1;
}

static void
test_party_travel(void)
{
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	g_auto(GStrv) bots = NULL;
	g_autoptr(GError) error = NULL;
	gpointer pair[2];
	guint64 target;
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "bots-enabled", TRUE, "travel-wait-per-hour", 0.5, NULL);
	realm_start(&realm);
	a = guest(&realm, "Aldous");
	b = guest(&realm, "Brigid");
	c = guest(&realm, "Corentin");
	enter(&realm, a, OUTSIDE, 0.0);
	enter(&realm, b, OUTSIDE, 1.0);
	enter(&realm, c, OUTSIDE, 2.0);
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(a), account_of(b)));
	run_for(&realm, 0.3);
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(b), account_of(a), TRUE));
	run_for(&realm, 0.3);
	target = lf_world_travel_target(103, 201);

	/* --- the leader sets out: the member near comes along, the stranger does not --- */
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_TRAVEL, target,
	                                      "Daggerfall", lf_world_travel_number(120, LF_WORLD_TRAVEL_INN)));
	g_assert_true(wait_heard(&realm, b, "world", "travelling:Daggerfall:Aldous:"));
	g_assert_true(lf_online_world_is_travelling(lf_online_world_get_for_client(b)));
	g_assert_true(wait_heard(&realm, c, "world", "departed:Aldous:"));
	g_assert_false(has_prefix((GPtrArray *)g_object_get_data(G_OBJECT(c), "world"), "travelling:"));
	/* both arrive when the leader does */
	g_assert_true(wait_heard(&realm, a, "world", "arrived:Daggerfall::120"));
	g_assert_true(wait_heard(&realm, b, "world", "arrived:Daggerfall::120"));

	/* --- the leader gives up: the party's journey ends --- */
	forget(b);
	g_object_set(realm.config, "travel-wait-per-hour", 100.0, NULL);
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_TRAVEL, target,
	                                      "Daggerfall", lf_world_travel_number(600, LF_WORLD_TRAVEL_INN)));
	g_assert_true(wait_heard(&realm, b, "world", "travelling:Daggerfall:Aldous:60"));
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_STOP_TRAVEL, 0, NULL,
	                                      0));
	g_assert_true(wait_heard(&realm, b, "world", "travelling::leader:0"));

	/* --- a member who moves leaves the party's journey, the leader goes on --- */
	forget(a);
	forget(b);
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_TRAVEL, target,
	                                      "Daggerfall", lf_world_travel_number(600, LF_WORLD_TRAVEL_INN)));
	g_assert_true(wait_heard(&realm, b, "world", "travelling:Daggerfall:Aldous:60"));
	lf_online_client_update_position(b, 9.0, 0.0, 0.0, 0.0);
	g_assert_true(wait_heard(&realm, b, "world", "travelling::moved:0"));
	run_for(&realm, 0.3);
	g_assert_true(lf_online_world_is_travelling(lf_online_world_get_for_client(a)));
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_STOP_TRAVEL, 0, NULL,
	                                      0));
	run_for(&realm, 0.3);

	/* --- the fill-in bot: through a door of the same map pixel it follows --- */
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(b), LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0));
	run_for(&realm, 0.3);
	bots = lf_server_bots_fill_party(lf_server_get_bots(realm.server), account_of(a), 1, "damage", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_strv_length(bots), ==, 1);
	lf_online_client_update_position(a, 3.0, 0.0, 0.0, 0.0);
	run_for(&realm, 0.3);
	bots_advance(&realm, 2.0);
	enter(&realm, a, DUNGEON, 0.0);
	pair[0] = &realm;
	pair[1] = (gpointer)DUNGEON;
	{
		gint64 deadline;

		/* the bot walks to where the leader left, then comes in */
		deadline = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
		while (!in_room_of(pair) && g_get_monotonic_time() < deadline)
			bots_advance(&realm, 0.5);
	}
	g_assert_cmpuint(bots_in(&realm, DUNGEON), ==, 1);
	g_assert_cmpuint(bots_in(&realm, OUTSIDE), ==, 0);

	/* --- another map pixel without a journey: the bot waits behind --- */
	enter(&realm, a, OTHER_ROOM, 0.0);
	bots_advance(&realm, 4.0);
	g_assert_cmpuint(bots_in(&realm, OTHER_ROOM), ==, 0);
	g_assert_cmpuint(bots_in(&realm, DUNGEON), ==, 1);
	/* the leader comes back: the bot is with the party again */
	enter(&realm, a, DUNGEON, 0.0);
	bots_advance(&realm, 1.5);
	g_assert_cmpuint(bots_in(&realm, DUNGEON), ==, 1);

	/* --- on the leader's journey the bot arrives where the leader arrives --- */
	g_object_set(realm.config, "travel-wait-per-hour", 0.5, NULL);
	/* journeys set out from outside: the leader and its bot step out first */
	enter(&realm, a, OUTSIDE, 0.0);
	bots_advance(&realm, 8.0);
	g_assert_cmpuint(bots_in(&realm, OUTSIDE), ==, 1);
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_TRAVEL, target,
	                                      "Daggerfall", lf_world_travel_number(120, LF_WORLD_TRAVEL_INN)));
	g_assert_true(wait_heard(&realm, a, "world", "arrived:Daggerfall::120"));
	bots_advance(&realm, 0.5);
	enter(&realm, a, "exterior:103,201", 0.0);
	bots_advance(&realm, 1.5);
	g_assert_cmpuint(bots_in(&realm, "exterior:103,201"), ==, 1);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Shared quests                                                      */

static void
test_quests(void)
{
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	GVariant *offers;
	Realm realm;

	realm_setup(&realm);
	realm_start(&realm);
	a = guest(&realm, "Ailith");
	b = guest(&realm, "Barnaby");
	c = guest(&realm, "Clement");

	/* no group: nothing to share with */
	g_assert_true(send_command(a, LF_FINDER_COMMAND_SHARE, 0, "A0C00Y00"));
	g_assert_true(wait_heard(&realm, a, "events", "refused::share quests with a group"));
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(a), account_of(b)));
	run_for(&realm, 0.3);
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(b), account_of(a), TRUE));
	run_for(&realm, 0.3);

	/* the group hears the offer, the stranger not */
	g_assert_true(send_command(a, LF_FINDER_COMMAND_SHARE, 0, "A0C00Y00"));
	g_assert_true(wait_heard(&realm, b, "events", "quest-offer:Ailith:A0C00Y00"));
	offers = lf_online_finder_get_offers(view_of(b));
	g_assert_cmpuint(g_variant_n_children(offers), ==, 1);
	run_for(&realm, 0.2);
	g_assert_false(has_prefix((GPtrArray *)g_object_get_data(G_OBJECT(c), "events"), "quest-offer"));
	/* the taker's answer reaches the sharer */
	g_assert_true(lf_online_finder_forget_offer(view_of(b), "A0C00Y00"));
	g_assert_false(lf_online_finder_forget_offer(view_of(b), "A0C00Y00"));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_TAKE, 0, "A0C00Y00"));
	g_assert_true(wait_heard(&realm, a, "events", "quest-taken:Barnaby:A0C00Y00"));
	/* a malformed quest name never leaves the client */
	g_assert_false(send_command(b, LF_FINDER_COMMAND_SHARE, 0, "two words"));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* A delve instance, end to end                                       */

/* the health of foe @want of @room */
static guint
foe_health(
	Realm       *realm,
	const gchar *room,
	guint32      want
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
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z))
		if (id == want)
			return hp;
	g_assert_not_reached();
	return 0;
}

static void
test_delve_instance(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) mails = NULL;
	g_autofree gchar *instance = NULL;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfServerVitals before;
	LfServerVitals after;
	LfDelveTier row;
	GVariantDict plan;
	GVariantBuilder foes;
	const gchar *tag;
	guint tier;
	guint party;
	guint32 seed;
	guint size;
	guint32 gold;
	Realm realm;

	realm_setup(&realm);
	/* one sturdy rat of 4 health: the delve scales it */
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, 1.0, 4);
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	g_assert_true(lf_server_plan_source_set_plan(realm.plans, DUNGEON, g_variant_dict_end(&plan), &error));
	g_object_set(realm.config, "bots-enabled", TRUE, "finder-fill-after", 0u, NULL);
	realm_start(&realm);
	a = join(&realm, LF_ONLINE_MODE_REGISTER, "delia", "Delia");
	b = join(&realm, LF_ONLINE_MODE_REGISTER, "bram", "Bram");
	enter(&realm, a, OUTSIDE, 0.0);
	enter(&realm, b, OUTSIDE, 1.0);

	g_assert_true(lf_server_world_get_vitals(lf_server_get_world(realm.server), "delia", &before));
	/* --- two players for a tier 5 delve: three bots join them --- */
	g_assert_true(send_queue(a, LF_FINDER_KIND_DELVE, DX, DY, 5, TANK));
	g_assert_true(send_queue(b, LF_FINDER_KIND_DELVE, DX, DY, 5, HEALER));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_INSTANCE));
	instance = g_strdup(lf_server_finder_get_instance_room(finder(&realm), "delia"));

	/* --- the room's tag names the delve: tier, the group of five, the layout --- */
	tag = lf_online_room_key_get_instance(instance);
	g_assert_true(lf_finder_parse_delve_tag(tag, &tier, &party, &seed, &size));
	g_assert_cmpuint(tier, ==, 5);
	g_assert_cmpuint(party, ==, 5);
	g_assert_cmpuint(size, ==, 3);
	g_assert_true(lf_finder_tag_is_finder(tag));
	g_assert_false(lf_finder_parse_delve_tag("f3", NULL, NULL, NULL, NULL));
	g_assert_false(lf_finder_parse_delve_tag("f3-t12-p5-s1-n2", NULL, NULL, NULL, NULL));

	/* --- its foe as M12 scales it for the tier and the group --- */
	g_assert_true(lf_server_world_is_room_run(lf_server_get_world(realm.server), instance));
	{
		guint week;
		guint affixes;

		/* the week's affixes of tier 5 on the realm's clock (M19 integration) */
		week = lf_delve_week_of_seconds(lf_server_world_get_world_seconds(lf_server_get_world(realm.server)));
		affixes = lf_delve_affixes_for_tier(lf_delve_week_affixes(week), week, 5);
		g_assert_cmpuint(foe_health(&realm, instance, 10), ==,
		                 (guint)MAX(ceil(4.0 * lf_delve_foe_health_scale(5, 5, affixes, FALSE)), 1.0));
		/* and a week whose tier-5 affix is fortified would have a quarter more */
		g_assert_cmpfloat(lf_delve_foe_health_scale(5, 5, 1u << LF_DELVE_AFFIX_FORTIFIED, FALSE), >,
		                  lf_delve_foe_health_scale(5, 5, 0, FALSE));
	}
	g_assert_cmpuint(foe_health(&realm, instance, 10), >, 4);

	/* --- bram goes offline; delia's party slays the rat --- */
	lf_online_client_disconnect(b);
	run_for(&realm, 0.4);
	enter(&realm, a, instance, 0.0);
	/* the party (delia and the bots) slays the rat */
	if (foe_alive(&realm, instance, 10))
		slay(&realm, a, instance, 10);
	/* M19 integration: the objective draws out the delve's keeper (M12's
	 * rule on the realm), with the tier's gold in its body; the delve is
	 * done when it falls */
	g_assert_true(foe_alive(&realm, instance, 0x7ffffff0u));
	g_assert_cmpuint(lf_server_finder_get_completions(finder(&realm), "delia"), ==, 0);
	g_assert_cmpuint(foe_health(&realm, instance, 0x7ffffff0u), >, 8);
	slay(&realm, a, instance, 0x7ffffff0u);
	g_assert_true(wait_heard(&realm, a, "events", "completed:"));

	/* --- the tier's gold: in hand online, by the realm's mail offline --- */
	lf_delve_tier_get(5, &row);
	g_assert_true(lf_server_world_get_vitals(lf_server_get_world(realm.server), "delia", &after));
	g_assert_cmpuint(after.gold, >=, before.gold + (guint)row.gold);
	record = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_MAILBOX, "bram",
	                                     &error);
	g_assert_no_error(error);
	mailbox = g_variant_lookup_value(record, "mailbox", G_VARIANT_TYPE_VARDICT);
	mails = g_variant_lookup_value(mailbox, "mails", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(mails), ==, 1);
	{
		g_autoptr(GVariant) letter = g_variant_get_child_value(mails, 0);

		g_assert_true(g_variant_lookup(letter, "gold", "u", &gold));
		g_assert_cmpuint(gold, ==, (guint)row.gold);
	}
	g_assert_cmpuint(lf_server_finder_get_completions(finder(&realm), "bram"), ==, 1);
	/* the letter reaches bram when he is back */
	b = join(&realm, LF_ONLINE_MODE_LOGIN, "bram", "Bram");
	g_assert_true(wait_heard(&realm, b, "world", "mail:"));
	realm_teardown(&realm);
}


/*
 * The gaps pass (batch 3): the realm's delve keeper on floor the group
 * reaches, as the offline keeper since the batch 2 integration.  The
 * plan's walk mesh is a hall (x -10 .. 10) and a ledge across a gap
 * (x 20 .. 26) the walk cannot cross; the room's strongest foe stands on
 * the ledge.  The keeper called where the rat fell (on the hall's floor)
 * stays there; called again with no fallen foe (a room that slept: the
 * keeper gone), it would stand at the strongest foe on the ledge, and
 * comes a few metres from Delia instead, on her floor.
 */

/* the floor x0 .. x1, z -6 .. 6 at y 0, as two triangles (little-endian float32) */
static void
add_floor(
	guint32 *data,
	gfloat   x0,
	gfloat   x1
){
	const gfloat tris[18] = { x0, 0.0f, -6.0f, x1, 0.0f, -6.0f, x1, 0.0f, 6.0f,
	                          x0, 0.0f, -6.0f, x1, 0.0f, 6.0f, x0, 0.0f, 6.0f };
	guint i;

	for (i = 0; i < 18; i++) {
		union {
			gfloat  f;
			guint32 u;
		} bits;

		bits.f = tris[i];
		data[i] = GUINT32_TO_LE(bits.u);
	}
}

/* where the foe @want of @room stands */
static void
foe_position(
	Realm       *realm,
	const gchar *room,
	guint32      want,
	gdouble     *out
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) foes = NULL;
	GVariantIter iter;
	const gchar *name;
	gboolean alive;
	guint32 id;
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
			out[0] = x;
			out[1] = y;
			out[2] = z;
			return;
		}
	}
	g_assert_not_reached();
}

typedef struct {
	Realm       *realm;
	const gchar *room;
} KeeperBack;

static gboolean
keeper_back(gpointer data)
{
	KeeperBack *k;
	LfServerFoeView view;

	k = (KeeperBack *)data;
	step(k->realm);
	return lf_server_world_find_foe(lf_server_get_world(k->realm->server), k->room, 0x7ffffff0u, &view) &&
	       view.alive;
}

static void
test_delve_keeper_reach(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *instance = NULL;
	LfOnlineClient *a;
	LfOnlineClient *b;
	GVariantDict plan;
	GVariantBuilder foes;
	KeeperBack back;
	guint32 *geometry;
	gdouble origin[3] = { 0.0, 0.0, 0.0 };
	gdouble at[3];
	Realm realm;

	realm_setup(&realm);
	/* a frail rat in the hall, a sturdy one on the ledge (the strongest) */
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, 1.0, 4);
	add_foe(&foes, 11, 23.0, 400);
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	geometry = g_new(guint32, 36);
	add_floor(geometry, -10.0f, 10.0f);
	add_floor(geometry + 18, 20.0f, 26.0f);
	g_variant_dict_insert_value(&plan, "geometry",
	                            g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, geometry, 36 * sizeof(guint32),
	                                                    TRUE, g_free, geometry));
	g_assert_true(lf_server_plan_source_set_plan(realm.plans, DUNGEON, g_variant_dict_end(&plan), &error));
	g_assert_no_error(error);
	/* half the foes is the objective: the hall's rat alone */
	g_object_set(realm.config, "bots-enabled", TRUE, "finder-fill-after", 0u, "finder-objective-percent", 50u,
	             NULL);
	realm_start(&realm);
	a = join(&realm, LF_ONLINE_MODE_REGISTER, "delia", "Delia");
	b = join(&realm, LF_ONLINE_MODE_REGISTER, "bram", "Bram");
	enter(&realm, a, OUTSIDE, 0.0);
	enter(&realm, b, OUTSIDE, 1.0);
	g_assert_true(send_queue(a, LF_FINDER_KIND_DELVE, DX, DY, 1, TANK));
	g_assert_true(send_queue(b, LF_FINDER_KIND_DELVE, DX, DY, 1, HEALER));
	run_for(&realm, 0.2);
	step(&realm);
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_INSTANCE));
	instance = g_strdup(lf_server_finder_get_instance_room(finder(&realm), "delia"));
	enter(&realm, a, instance, 0.0);
	g_assert_true(lf_server_world_is_room_run(lf_server_get_world(realm.server), instance));

	/* --- the hall's rat falls: the keeper comes where it fell, on the hall's floor --- */
	slay(&realm, a, instance, 10);
	g_assert_true(foe_alive(&realm, instance, 0x7ffffff0u));
	foe_position(&realm, instance, 0x7ffffff0u, at);
	g_assert_cmpfloat(fabs(at[0] - 1.0), <, 0.5);

	/* --- the keeper gone (a room that slept): called again with no fallen
	 * foe, not on the ledge with the strongest but on Delia's floor --- */
	lf_server_world_remove_foe(lf_server_get_world(realm.server), instance, 0x7ffffff0u);
	back.realm = &realm;
	back.room = instance;
	g_assert_true(run_until(&realm, keeper_back, &back, 10.0));
	foe_position(&realm, instance, 0x7ffffff0u, at);
	g_assert_cmpfloat(at[0], >=, -10.0);
	g_assert_cmpfloat(at[0], <=, 10.0);
	g_assert_true(lf_server_world_reachable(lf_server_get_world(realm.server), instance, origin, at));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The random-dungeon queue                                           */

static void
test_random(void)
{
	LfOnlineClient *a;
	LfOnlineClient *b;
	const gchar *room;
	Realm realm;

	realm_setup(&realm);
	g_object_set(realm.config, "finder-fill-after", 0u, NULL);
	realm_start(&realm);
	a = guest(&realm, "Rhosyn");
	b = guest(&realm, "Rolf");
	/* no list, no random queue */
	g_assert_true(send_queue(a, LF_FINDER_KIND_RANDOM, 0, 0, 0, TANK));
	g_assert_true(wait_heard(&realm, a, "events", "refused::this realm offers no random dungeons"));
	realm_teardown(&realm);

	realm_setup(&realm);
	g_object_set(realm.config, "finder-fill-after", 0u, "finder-dungeons", "101,200=Castle Test", NULL);
	realm_start(&realm);
	a = guest(&realm, "Rhosyn");
	b = guest(&realm, "Rolf");
	/* the place asked is ignored: the realm picks */
	g_assert_true(send_queue(a, LF_FINDER_KIND_RANDOM, 5, 5, 0, TANK));
	g_assert_true(send_queue(b, LF_FINDER_KIND_RANDOM, 0, 0, 0, HEALER));
	run_for(&realm, 0.2);
	g_assert_cmpstr(lf_online_finder_get_activity(view_of(a), NULL, NULL, NULL, NULL), ==, "Random dungeon");
	step(&realm);
	g_assert_true(wait_status(&realm, a, LF_FINDER_STATUS_PROPOSED));
	g_assert_true(send_command(a, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(send_command(b, LF_FINDER_COMMAND_ACCEPT, 0, NULL));
	g_assert_true(wait_status(&realm, b, LF_FINDER_STATUS_INSTANCE));
	room = lf_server_finder_get_instance_room(finder(&realm), account_of(a));
	g_assert_true(g_str_has_prefix(room, DUNGEON ":f"));
	g_assert_cmpstr(lf_online_finder_get_activity(view_of(b), NULL, NULL, NULL, NULL), ==, "Castle Test");
	{
		LfFinderKind kind;

		lf_online_finder_get_activity(view_of(a), &kind, NULL, NULL, NULL);
		g_assert_cmpint(kind, ==, LF_FINDER_KIND_DUNGEON);
	}
	realm_teardown(&realm);
}

int
main(
	int   argc,
	char *argv[]
){
	/* the isolated directories hold no GSettings schemas: no proxy lookups */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/finder/rules", test_rules);
	g_test_add_func("/online/finder/dungeon", test_dungeon);
	g_test_add_func("/online/finder/delve-bots", test_delve_bots);
	g_test_add_func("/online/finder/raid", test_raid);
	g_test_add_func("/online/finder/queue-failures", test_queue_failures);
	g_test_add_func("/online/finder/instance-failures", test_instance_failures);
	g_test_add_func("/online/finder/instance-expiry", test_instance_expiry);
	g_test_add_func("/online/finder/restart", test_restart);
	g_test_add_func("/online/finder/fixture", test_fixture);
	g_test_add_func("/online/finder/party-travel", test_party_travel);
	g_test_add_func("/online/finder/quests", test_quests);
	g_test_add_func("/online/finder/delve-instance", test_delve_instance);
	g_test_add_func("/online/finder/delve-keeper-reach", test_delve_keeper_reach);
	g_test_add_func("/online/finder/random", test_random);
	return g_test_run();
}
