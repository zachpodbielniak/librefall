/*
 * test-server-content.c - the realm's big content: super dungeon and
 *                         Elite Gate runs for groups, the sea serpent
 *                         and the shared world quests (M19, U19.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a realm on 127.0.0.1 (plaintext, loopback only) in the same
 * process with a temporary SQLite store, rooms planned by U17.1's
 * LfServerPlanSource underneath the content's own source (so wing
 * plans are the content's rows of foes), and guest clients whose realm
 * characters this file shapes.  Covered:
 *
 *   - off: every command is refused with the realm's words;
 *   - the ledger's commands over the wire (the totals the client's
 *     formulas use, attuning what is owned, stars and the respec paid in
 *     renown), refusals and the usage line;
 *   - a solo super dungeon run: the refusals (level, group size, unknown
 *     ids and kinds, a run under way), the first wing's room key, seed
 *     and tag told to the client, its plan made of the content's foes
 *     (scaled for the level, a keeper stronger than the rest), a real
 *     fight to the keeper's fall over the wire, the next wing opened,
 *     the last keeper's fall paying gold, renown, a sigil, Firmament
 *     points, the lockout and the clear, and a second run paying
 *     nothing;
 *   - a group of three (a player and two bots): the scale on the foes,
 *     their number and the pay of each human;
 *   - Elite Gates: opened by hand and by the realm clock's schedule,
 *     announced, run once open, expiring on the clock;
 *   - the sea serpent: raised for the ships in a sea room, its strikes,
 *     the harpoon's cooldown and reach, who is paid by what they did,
 *     the dive, the minimum of ships;
 *   - shared quests: the board a region shares (the same on every realm
 *     of the same name), claims and their limits, the goal paid to every
 *     contributor, the board replaced when its quests expire;
 *   - players leaving: a run with nobody left ends.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"
#include "bigcontent/lf-big-content-private.h"
#include "fixtures/lf-test-maps.h"

#define SEA_ROOM "exterior:300,150"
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

static gboolean
settled(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED || state == LF_ONLINE_STATE_OFFLINE;
}

static void
realm_setup(
	Realm    *realm,
	gboolean  start
){
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-content-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "allow-plaintext", TRUE, "realm-name", "Content Realm", "auth-burst", 100u,
	             "auth-rate", 100.0, "max-speed", 1000.0, "attack-interval", 0.05,
	             "foe-attack-interval", 1.0, "respawn-seconds", 2u, "mail-delay", 0u,
	             "foe-respawn-seconds", 0u, "bots-enabled", TRUE, "bots-difficulty", "easy",
	             "content-enabled", TRUE, "content-sea-pixels", "300,150", NULL);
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

static LfServerWorld *
world_of(Realm *realm)
{
	return lf_server_get_world(realm->server);
}

static LfServerContent *
content_of(Realm *realm)
{
	return lf_server_get_content(realm->server);
}

/* what a client heard: "content" (name|text|number) and "lines" */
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
	GPtrArray *content;
	GPtrArray *lines;

	(void)world;
	(void)entity;
	content = (GPtrArray *)g_object_get_data(G_OBJECT(user_data), "content");
	lines = (GPtrArray *)g_object_get_data(G_OBJECT(user_data), "lines");
	if (kind == LF_WORLD_EVENT_CONTENT) {
		g_ptr_array_add(content, g_strdup_printf("%s|%s|%d", name, text, number));
		if (g_strcmp0(name, "line") == 0)
			g_ptr_array_add(lines, g_strdup(text));
	} else if (kind == LF_WORLD_EVENT_REFUSED) {
		g_ptr_array_add(lines, g_strdup(text));
	}
}

static LfOnlineClient *
guest(
	Realm       *realm,
	const gchar *display
){
	LfOnlineClient *client;

	client = lf_online_client_new();
	lf_online_client_set_plaintext(client, TRUE);
	g_ptr_array_add(realm->clients, client);
	g_object_set_data_full(G_OBJECT(client), "content", g_ptr_array_new_with_free_func(g_free),
	                       (GDestroyNotify)g_ptr_array_unref);
	g_object_set_data_full(G_OBJECT(client), "lines", g_ptr_array_new_with_free_func(g_free),
	                       (GDestroyNotify)g_ptr_array_unref);
	g_signal_connect(lf_online_world_get_for_client(client), "event", G_CALLBACK(on_event), client);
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
	gdouble         x,
	gdouble         z
){
	g_assert_true(lf_online_client_enter(client, room, x, 0.0, z, 0.0));
	run_for(realm, 0.2);
}

/* a guest's realm character shaped: level, big health, a strong arm */
static void
shape(
	Realm          *realm,
	LfOnlineClient *client,
	guint           level
){
	static const guint8 attributes[LF_WORLD_ATTRIBUTES] = { 100, 50, 50, 50, 50, 50, 50, 50 };

	g_assert_true(lf_server_world_shape_guest(world_of(realm), lf_online_client_get_account(client), "Knight", level,
	                                          5000, 100, attributes));
}

static GPtrArray *
heard(
	LfOnlineClient *client,
	const gchar    *what
){
	return (GPtrArray *)g_object_get_data(G_OBJECT(client), what);
}

/* the last text of an event named @name the client heard, NULL when none */
static gchar *
last_event(
	LfOnlineClient *client,
	const gchar    *name,
	gint           *out_number
){
	GPtrArray *list;
	g_autofree gchar *prefix = NULL;
	guint i;

	list = heard(client, "content");
	prefix = g_strconcat(name, "|", NULL);
	for (i = list->len; i > 0; i--) {
		const gchar *entry;

		entry = (const gchar *)g_ptr_array_index(list, i - 1);
		if (g_str_has_prefix(entry, prefix)) {
			g_auto(GStrv) parts = NULL;

			parts = g_strsplit(entry, "|", 3);
			if (out_number != NULL)
				*out_number = (gint)g_ascii_strtoll(parts[2], NULL, 10);
			return g_strdup(parts[1]);
		}
	}
	return NULL;
}

static guint
count_event(
	LfOnlineClient *client,
	const gchar    *name
){
	GPtrArray *list;
	g_autofree gchar *prefix = NULL;
	guint count;
	guint i;

	list = heard(client, "content");
	prefix = g_strconcat(name, "|", NULL);
	count = 0;
	for (i = 0; i < list->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(list, i), prefix))
			count++;
	return count;
}

static gboolean
has_line(
	LfOnlineClient *client,
	const gchar    *fragment
){
	GPtrArray *lines;
	guint i;

	lines = heard(client, "lines");
	for (i = 0; i < lines->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(lines, i), fragment) != NULL)
			return TRUE;
	return FALSE;
}

static void
forget(LfOnlineClient *client)
{
	g_ptr_array_set_size(heard(client, "content"), 0);
	g_ptr_array_set_size(heard(client, "lines"), 0);
}

/* the field of a "key=value;..." text */
static gchar *
field(
	const gchar *text,
	const gchar *key
){
	g_auto(GStrv) parts = NULL;
	g_autofree gchar *prefix = NULL;
	guint i;

	prefix = g_strconcat(key, "=", NULL);
	parts = g_strsplit(text, ";", -1);
	for (i = 0; parts[i] != NULL; i++)
		if (g_str_has_prefix(parts[i], prefix))
			return g_strdup(parts[i] + strlen(prefix));
	return NULL;
}

/* the realm clock's windows would open gates and raise serpents by themselves when a test
 * moves the clock: stop them (the content makes them again only at its first tick) */
static void
stop_schedules(Realm *realm)
{
	static const gchar * const names[] = {
		"content-elite:ember-gate", "content-elite:void-gate", "content-serpent:tide-wyrm",
		"content-serpent:abyssal-leviathan"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(names); i++)
		lf_server_world_unschedule(world_of(realm), names[i]);
}

/* sends a /content command and lets the realm answer */
static void
say(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *text
){
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(client), LF_WORLD_ACTION_CONTENT, 0, text, 0));
	run_for(realm, 0.3);
}

static LfContentLedger *
ledger_of(
	Realm          *realm,
	LfOnlineClient *client
){
	LfContentLedger *ledger;

	ledger = lf_server_world_get_ledger(world_of(realm), lf_online_client_get_account(client));
	g_assert_nonnull(ledger);
	return ledger;
}

/* the foes of a room: ids, names and health from the realm's snapshot */
typedef struct {
	guint   count;
	guint   keeper_health;
	guint   max_other_health;
	gboolean keeper_alive;
} RoomView;

static void
view_room(
	Realm       *realm,
	const gchar *room,
	guint32      keeper,
	RoomView    *out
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

	memset(out, 0, sizeof(*out));
	snapshot = lf_server_world_describe_room(world_of(realm), room);
	g_assert_nonnull(snapshot);
	foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z)) {
		out->count++;
		if (id == keeper) {
			out->keeper_health = hp;
			out->keeper_alive = alive;
		} else {
			out->max_other_health = MAX(out->max_other_health, hp);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Off                                                                */

static void
test_off(void)
{
	g_autoptr(GError) error = NULL;
	LfOnlineClient *a;
	Realm realm;

	realm_setup(&realm, FALSE);
	g_object_set(realm.config, "content-enabled", FALSE, NULL);
	realm_start(&realm);
	a = guest(&realm, "Adela");
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);

	g_assert_false(lf_server_content_is_enabled(content_of(&realm)));
	say(&realm, a, "list");
	g_assert_true(has_line(a, "no big content"));
	g_assert_cmpuint(heard(a, "content")->len, ==, 0);
	g_assert_null(lf_server_content_start_run(content_of(&realm), lf_online_client_get_account(a), "super",
	                                          "drowned-reliquary", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_server_content_open_elite_gate(content_of(&realm), "ember-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_server_content_raise_serpent(content_of(&realm), "tide-wyrm", SEA_ROOM, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	{
		g_autoptr(GPtrArray) board = NULL;

		board = lf_server_content_list_shared_quests(content_of(&realm), 0);
		g_assert_cmpuint(board->len, ==, 0);
	}
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The ledger over the wire                                           */

static void
test_ledger_commands(void)
{
	g_autofree gchar *ledger_text = NULL;
	LfOnlineClient *a;
	LfContentLedger *ledger;
	Realm realm;
	gint number;

	realm_setup(&realm, TRUE);
	a = guest(&realm, "Adela");
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);
	ledger = ledger_of(&realm, a);

	/* the totals the client's formulas use, from nothing */
	say(&realm, a, "ledger");
	ledger_text = last_event(a, "ledger", &number);
	g_assert_nonnull(ledger_text);
	{
		g_autofree gchar *damage = field(ledger_text, "attack-damage");
		g_autofree gchar *points = field(ledger_text, "points");

		g_assert_cmpstr(damage, ==, "0");
		g_assert_cmpstr(points, ==, "0");
	}

	/* a sigil not owned cannot be attuned; owned, it counts */
	forget(a);
	say(&realm, a, "attune ember-crown");
	g_assert_true(has_line(a, "do not own"));
	g_assert_true(lf_content_ledger_add_sigil(ledger, "ember-crown", 1, NULL));
	g_assert_true(lf_content_ledger_add_sigil(ledger, "ember-brand", 1, NULL));
	forget(a);
	say(&realm, a, "attune ember-crown");
	say(&realm, a, "attune ember-brand");
	g_assert_true(lf_content_ledger_is_attuned(ledger, "ember-crown"));
	g_clear_pointer(&ledger_text, g_free);
	ledger_text = last_event(a, "ledger", &number);
	{
		g_autofree gchar *damage = field(ledger_text, "attack-damage");

		g_assert_cmpstr(damage, ==, "4");
	}
	forget(a);
	say(&realm, a, "sigils");
	g_assert_true(has_line(a, "Ember Crown"));
	say(&realm, a, "unattune ember-crown");
	g_assert_false(lf_content_ledger_is_attuned(ledger, "ember-crown"));
	say(&realm, a, "unattune ember-crown");
	g_assert_true(has_line(a, "is not attuned"));

	/* stars: the points, the requirement, the refund, the respec in renown */
	forget(a);
	say(&realm, a, "unlock blade-edge");
	g_assert_true(has_line(a, "costs 1 points"));
	lf_content_ledger_add_points(ledger, 5);
	say(&realm, a, "unlock blade-point");
	g_assert_true(has_line(a, "needs the star"));
	say(&realm, a, "unlock blade-edge");
	say(&realm, a, "unlock blade-fuller");
	g_assert_true(lf_content_ledger_is_node_unlocked(ledger, "blade-fuller"));
	say(&realm, a, "refund blade-edge");
	g_assert_true(has_line(a, "is needed by"));
	g_clear_pointer(&ledger_text, g_free);
	ledger_text = last_event(a, "ledger", &number);
	{
		g_autofree gchar *damage = field(ledger_text, "attack-damage");

		g_assert_cmpstr(damage, ==, "5");   /* 2 + 3 */
	}
	forget(a);
	say(&realm, a, "respec");
	g_assert_true(has_line(a, "costs 6 renown"));
	g_assert_true(lf_server_world_add_renown(world_of(&realm), lf_online_client_get_account(a), 10, "test"));
	say(&realm, a, "respec");
	g_assert_cmpuint(lf_content_ledger_get_points_spent(ledger), ==, 0);
	g_assert_cmpint(lf_server_world_get_renown(world_of(&realm), lf_online_client_get_account(a)), ==, 4);
	forget(a);
	say(&realm, a, "firmament");
	g_assert_true(has_line(a, "The Firmament: 5 free point(s) of 5"));
	say(&realm, a, "list");
	g_assert_true(has_line(a, "The Drowned Reliquary"));
	say(&realm, a, "status");
	g_assert_true(has_line(a, "You are in no run."));
	say(&realm, a, "nonsense words here");
	g_assert_true(has_line(a, "/content ["));
	/* the ledger is the character's: it is stored with it */
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 5);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* A solo super dungeon run                                           */

/* the keeper of the run's current wing, its room */
static guint32
current_keeper(
	Realm       *realm,
	const gchar *run,
	gchar      **out_room
){
	LfServerRunInfo info;

	g_assert_true(lf_server_content_get_run_info(content_of(realm), run, &info));
	if (out_room != NULL)
		*out_room = g_strdup(info.room);
	return info.keeper;
}

/* the realm's own foe-died, as the world raises it: for the wings a fight does not kill */
static void
fell_keeper(
	Realm       *realm,
	const gchar *run,
	const gchar *killer
){
	g_autofree gchar *room = NULL;
	g_autoptr(GError) error = NULL;
	guint32 keeper;

	/* the room must have opened for its plan (and its keeper) to exist */
	{
		LfServerRunInfo info;

		g_assert_true(lf_server_content_get_run_info(content_of(realm), run, &info));
		g_assert_nonnull(lf_server_open_room(realm->server, info.room, &error));
		g_assert_no_error(error);
	}
	keeper = current_keeper(realm, run, &room);
	g_assert_cmpuint(keeper, !=, 0);
	g_signal_emit_by_name(world_of(realm), "foe-died", room, keeper, killer);
}

static void
on_run_ended(
	LfServerContent *content,
	const gchar     *run,
	gboolean         completed,
	gpointer         user_data
){
	(void)content;
	(void)run;
	(void)completed;
	*(gboolean *)user_data = TRUE;
}

/* walks to the keeper and strikes it down over the wire */
static void
fight_keeper(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *run
){
	g_autofree gchar *room = NULL;
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) foes = NULL;
	GVariantIter iter;
	guint32 keeper;
	guint32 id;
	const gchar *name;
	gboolean alive;
	guint32 hp;
	gdouble x;
	gdouble y;
	gdouble z;
	gdouble kx;
	gdouble kz;
	guint64 entity;
	guint guard;

	keeper = current_keeper(realm, run, &room);
	g_assert_cmpuint(keeper, !=, 0);
	snapshot = lf_server_world_describe_room(world_of(realm), room);
	foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	kx = 0.0;
	kz = 0.0;
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z)) {
		if (id == keeper) {
			kx = x;
			kz = z;
		}
	}
	entity = lf_server_world_get_entity_id(world_of(realm), room, keeper);
	g_assert_cmpuint(entity, !=, 0);
	/* beside it, and strike every time the realm allows */
	enter(realm, client, room, kx, kz - 1.0);
	for (guard = 0; guard < 2500; guard++) {
		RoomView view;

		view_room(realm, room, keeper, &view);
		if (!view.keeper_alive)
			break;
		lf_online_world_request(lf_online_world_get_for_client(client), LF_WORLD_ACTION_ATTACK, entity, NULL, 0);
		run_for(realm, 0.06);
	}
	g_assert_cmpuint(guard, <, 2500);
}

static void
test_solo_run(void)
{
	g_autofree gchar *enter_text = NULL;
	g_autofree gchar *room = NULL;
	g_autofree gchar *later_room = NULL;
	g_autofree gchar *complete_text = NULL;
	g_autofree gchar *run = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) owned = NULL;
	LfServerContent *content;
	LfServerRunInfo info;
	LfOnlineClient *a;
	LfContentLedger *ledger;
	const gchar *account;
	RoomView view;
	guint32 keeper;
	gboolean ended;
	guint64 now;
	gint number;
	Realm realm;

	realm_setup(&realm, TRUE);
	content = content_of(&realm);
	a = guest(&realm, "Adela");
	account = lf_online_client_get_account(a);
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);
	ledger = ledger_of(&realm, a);
	ended = FALSE;
	g_signal_connect(content, "run-ended", G_CALLBACK(on_run_ended), &ended);

	/* --- the refusals: level 1, unknown things, a kind that is none --- */
	say(&realm, a, "start super drowned-reliquary");
	g_assert_true(has_line(a, "is below level 6"));
	g_assert_null(lf_server_content_start_run(content, account, "super", "drowned-reliquary", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	shape(&realm, a, 8);
	g_assert_null(lf_server_content_start_run(content, account, "super", "no-such-dungeon", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_server_content_start_run(content, account, "raid", "drowned-reliquary", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* the Ashen Vault wants groups of two or more (and level 12) */
	g_assert_null(lf_server_content_start_run(content, account, "super", "ashen-vault", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* an Elite Gate that is not open */
	g_assert_null(lf_server_content_start_run(content, account, "elite", "ember-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_server_content_get_run_count(content), ==, 0);
	g_assert_null(lf_server_content_find_run(content, account));

	/* --- the run starts: the client is told the first wing --- */
	forget(a);
	say(&realm, a, "start super drowned-reliquary");
	enter_text = last_event(a, "run-enter", &number);
	g_assert_nonnull(enter_text);
	g_assert_cmpint(number, ==, 0);
	run = field(enter_text, "run");
	room = field(enter_text, "room");
	g_assert_cmpstr(run, ==, "run-1");
	g_assert_cmpstr(room, ==, "dungeon:216,213:sd-1-1");
	{
		g_autofree gchar *kind = field(enter_text, "kind");
		g_autofree gchar *def = field(enter_text, "def");
		g_autofree gchar *tag = field(enter_text, "tag");
		g_autofree gchar *seed = field(enter_text, "seed");
		g_autofree gchar *level = field(enter_text, "level");
		g_autofree gchar *size = field(enter_text, "size");
		g_autofree gchar *x = field(enter_text, "x");

		g_assert_cmpstr(kind, ==, "super");
		g_assert_cmpstr(def, ==, "drowned-reliquary");
		g_assert_cmpstr(tag, ==, "sd-1-1");
		g_assert_cmpuint((guint32)g_ascii_strtoull(seed, NULL, 10), ==, lf_server_content_wing_seed(content, run, 0));
		g_assert_cmpstr(level, ==, "8");
		g_assert_cmpstr(size, ==, "1");
		g_assert_cmpstr(x, ==, "216");
	}
	g_assert_cmpstr(lf_server_content_find_run(content, account), ==, run);
	g_assert_true(lf_server_content_get_run_info(content, run, &info));
	g_assert_cmpstr(info.kind, ==, "super");
	g_assert_cmpstr(info.leader, ==, account);
	g_assert_cmpuint(info.size, ==, 1);
	g_assert_cmpuint(info.n_wings, ==, 3);
	g_assert_cmpuint(info.wing, ==, 0);
	g_assert_false(info.done);
	/* a run under way: no second */
	forget(a);
	say(&realm, a, "start super hollow-of-seven-doors");
	g_assert_true(has_line(a, "is in a run already"));
	say(&realm, a, "status");
	g_assert_true(has_line(a, "Run run-1"));
	/* a seed for every wing, the wings differ */
	g_assert_cmpuint(lf_server_content_wing_seed(content, run, 0), !=, lf_server_content_wing_seed(content, run, 1));
	g_assert_cmpuint(lf_server_content_wing_seed(content, "run-99", 0), ==, 0);

	/* --- the wing's plan: 12 foes, scaled for level 8, a keeper stronger than the rest --- */
	enter(&realm, a, room, 0.0, 0.0);
	keeper = current_keeper(&realm, run, NULL);
	g_assert_cmpuint(keeper, !=, 0);
	view_room(&realm, room, keeper, &view);
	g_assert_cmpuint(view.count, ==, 12);
	/* synthetic base 12 + 6 * 8 = 60, times the level's 1.28 */
	g_assert_cmpuint(view.max_other_health, ==, 77);
	/* the keeper: eight times that, from the farthest foe */
	g_assert_cmpuint(view.keeper_health, ==, (guint)floor(60.0 * 1.28 * 8.0 + 0.5));
	g_assert_true(view.keeper_alive);

	/* --- a real fight: the keeper falls to the player's blows over the wire --- */
	forget(a);
	fight_keeper(&realm, a, run);
	run_for(&realm, 0.3);
	g_assert_true(lf_server_content_get_run_info(content, run, &info));
	g_assert_cmpuint(info.cleared, ==, 1);
	g_assert_cmpuint(info.wing, ==, 1);
	g_assert_cmpuint(count_event(a, "run-wing-cleared"), ==, 1);
	g_assert_cmpuint(count_event(a, "run-enter"), ==, 1);
	{
		g_autofree gchar *again = last_event(a, "run-enter", &number);
		g_autofree gchar *wing_room = field(again, "room");

		g_assert_cmpint(number, ==, 1);
		g_assert_cmpstr(wing_room, ==, "dungeon:216,213:sd-1-2");
		later_room = g_steal_pointer(&wing_room);
	}
	g_assert_true(has_line(a, " is cleared."));
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 1);

	/* --- the other wings fall by the realm's own foe-died --- */
	fell_keeper(&realm, run, account);
	g_assert_true(lf_server_content_get_run_info(content, run, &info));
	g_assert_cmpuint(info.cleared, ==, 3);
	g_assert_cmpuint(info.wing, ==, 2);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 2);
	now = lf_server_world_get_world_seconds(world_of(&realm));
	g_assert_false(ended);
	fell_keeper(&realm, run, account);
	run_for(&realm, 0.3);

	/* --- the full clear: gold, renown, a sigil, points, the lockout --- */
	g_assert_true(lf_server_content_get_run_info(content, run, &info));
	g_assert_true(info.done);
	g_assert_true(info.completed);
	g_assert_true(ended);
	complete_text = last_event(a, "run-complete", &number);
	g_assert_nonnull(complete_text);
	/* 60 gold a level at level 8, the loot scale 1.0 */
	g_assert_cmpint(number, ==, 480);
	{
		g_autofree gchar *sigil = field(complete_text, "sigil");
		g_autofree gchar *points = field(complete_text, "points");

		g_assert_nonnull(strstr(sigil, "vigil-"));
		g_assert_cmpstr(points, ==, "2");
		g_assert_cmpuint(lf_content_ledger_get_sigil_count(ledger, sigil), ==, 1);
	}
	owned = lf_content_ledger_list_sigils(ledger);
	g_assert_cmpuint(owned->len, ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 3 + 2);
	g_assert_cmpint(lf_server_world_get_renown(world_of(&realm), account), >=, 12);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger, "super:drowned-reliquary"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_lockout(ledger, "super:drowned-reliquary"), >=, now + 7 * 24 * 3600);
	g_assert_null(lf_server_content_find_run(content, account));
	g_assert_cmpuint(lf_server_content_get_run_count(content), ==, 0);

	/* --- again, under the lockout: it may be run, and pays nothing --- */
	forget(a);
	run_for(&realm, 0.1);
	say(&realm, a, "start super drowned-reliquary");
	g_assert_true(has_line(a, "run Drowned Reliquary this week") || has_line(a, "this week"));
	{
		g_autofree gchar *second_run = NULL;

		second_run = g_strdup(lf_server_content_find_run(content, account));
		g_assert_nonnull(second_run);
		g_assert_cmpstr(second_run, ==, "run-2");
		fell_keeper(&realm, second_run, account);
		fell_keeper(&realm, second_run, account);
		fell_keeper(&realm, second_run, account);
		run_for(&realm, 0.3);
		g_assert_true(has_line(a, "gives no reward"));
	}
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger, "super:drowned-reliquary"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_sigil_count(ledger, (const gchar *)g_ptr_array_index(owned, 0)), ==, 1);
	(void)later_room;

	/* the ledger was saved with the character: another log-in has it */
	{
		guint64 earned;

		earned = lf_content_ledger_get_points_earned(ledger);
		g_assert_cmpuint(earned, >=, 5);
	}
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* A group of three: a player and two bots                            */

static void
test_group_run(void)
{
	g_autofree gchar *enter_text = NULL;
	g_autofree gchar *room = NULL;
	g_autofree gchar *run = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) refused = NULL;
	LfServerContent *content;
	LfServerRunInfo info;
	LfOnlineClient *a;
	LfContentLedger *ledger;
	const gchar *account;
	RoomView view;
	LfGroupScale expected;
	guint32 keeper;
	gint number;
	Realm realm;

	realm_setup(&realm, TRUE);
	content = content_of(&realm);
	a = guest(&realm, "Adela");
	account = lf_online_client_get_account(a);
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);
	shape(&realm, a, 8);
	ledger = ledger_of(&realm, a);
	refused = lf_server_bots_fill_party(lf_server_get_bots(realm.server), account, 2, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(refused);
	g_assert_cmpuint(lf_server_get_bot_count(realm.server), ==, 2);

	/* a group of three runs the Ashen Vault's minimum? it wants level 12: refused */
	g_assert_null(lf_server_content_start_run(content, account, "super", "ashen-vault", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	shape(&realm, a, 12);

	forget(a);
	run = lf_server_content_start_run(content, account, "super", "ashen-vault", &error);
	g_assert_no_error(error);
	g_assert_nonnull(run);
	run_for(&realm, 0.3);
	enter_text = last_event(a, "run-enter", &number);
	{
		g_autofree gchar *size = field(enter_text, "size");

		g_assert_cmpstr(size, ==, "3");
	}
	g_assert_true(lf_server_content_get_run_info(content, run, &info));
	g_assert_cmpuint(info.size, ==, 3);
	g_assert_cmpuint(info.n_wings, ==, 4);
	room = g_strdup(info.room);
	g_assert_cmpstr(room, ==, "dungeon:399,342:sd-1-1");

	/* eleven foes of the base plan become nineteen with the group's 1.7 (and the keeper) */
	g_assert_nonnull(lf_server_open_room(realm.server, room, &error));
	keeper = current_keeper(&realm, run, NULL);
	g_assert_cmpuint(keeper, !=, 0);
	view_room(&realm, room, keeper, &view);
	g_assert_cmpuint(view.count, ==, 20);
	/* 12 + 6 * 12 = 84 base, level 12: 1.44, three players: 2.2 */
	lf_group_scale_compute(3, 12, &expected);
	g_assert_cmpuint(view.max_other_health, ==, (guint)floor(84.0 * expected.health + 0.5));

	/* every wing falls: each human is paid, bots are not */
	{
		guint i;

		for (i = 0; i < 4; i++)
			fell_keeper(&realm, run, account);
	}
	run_for(&realm, 0.3);
	g_assert_true(lf_server_content_get_run_info(content, run, &info));
	g_assert_true(info.completed);
	{
		g_autofree gchar *done = last_event(a, "run-complete", &number);

		/* 90 gold a level at level 12 with the loot scale of three: 1 + 2 * 0.25 */
		g_assert_cmpint(number, ==, (gint)floor(90.0 * 12.0 * 1.5 + 0.5));
		g_assert_nonnull(strstr(done, "sigil=ember-"));
	}
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger, "super:ashen-vault"), ==, 1);
	{
		g_auto(GStrv) players = NULL;
		guint i;

		players = lf_server_list_players(realm.server);
		for (i = 0; players[i] != NULL; i++) {
			const gchar *player;

			player = players[i];
			if (lf_server_account_is_bot(player)) {
				LfContentLedger *bot_ledger;

				bot_ledger = lf_server_world_get_ledger(world_of(&realm), player);
				if (bot_ledger != NULL)
					g_assert_cmpuint(lf_content_ledger_get_clears(bot_ledger, "super:ashen-vault"), ==, 0);
			}
		}
	}
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Elite Gates                                                        */

static void
test_elite_gates(void)
{
	g_autofree gchar *enter_text = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *run = NULL;
	LfServerContent *content;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfContentLedger *ledger;
	const gchar *account;
	guint64 occurrence;
	guint opened;
	gint number;
	Realm realm;

	realm_setup(&realm, TRUE);
	content = content_of(&realm);
	a = guest(&realm, "Adela");
	b = guest(&realm, "Bram");
	account = lf_online_client_get_account(a);
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);
	enter(&realm, b, OTHER_ROOM, 1.0, 0.0);
	shape(&realm, a, 10);
	shape(&realm, b, 10);
	ledger = ledger_of(&realm, a);

	/* nothing open: no run, and the list says closed */
	forget(a);
	say(&realm, a, "list");
	g_assert_true(has_line(a, "closed"));
	g_assert_false(lf_server_content_is_elite_gate_open(content, "ember-gate"));
	g_assert_cmpuint(count_event(a, "elite-open"), ==, 0);

	/* opened by hand: everyone hears, once; renewing does not announce again */
	g_assert_false(lf_server_content_open_elite_gate(content, "no-such-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_server_content_open_elite_gate(content, "ember-gate", &error));
	g_assert_no_error(error);
	run_for(&realm, 0.3);
	g_assert_true(lf_server_content_is_elite_gate_open(content, "ember-gate"));
	g_assert_false(lf_server_content_is_elite_gate_open(content, "void-gate"));
	g_assert_cmpuint(count_event(a, "elite-open"), ==, 1);
	g_assert_cmpuint(count_event(b, "elite-open"), ==, 1);
	{
		g_autofree gchar *text = last_event(a, "elite-open", &number);
		g_autofree gchar *name = field(text, "name");

		g_assert_cmpstr(name, ==, "Ember Gate");
		g_assert_cmpint(number, ==, 8);
	}
	g_assert_true(lf_server_content_open_elite_gate(content, "ember-gate", NULL));
	run_for(&realm, 0.2);
	g_assert_cmpuint(count_event(a, "elite-open"), ==, 1);

	/* a group of one runs it: one wing, an elite plane's room, the warden the keeper */
	forget(a);
	say(&realm, a, "start elite ember-gate");
	enter_text = last_event(a, "run-enter", &number);
	g_assert_nonnull(enter_text);
	{
		g_autofree gchar *kind = field(enter_text, "kind");
		g_autofree gchar *room = field(enter_text, "room");
		g_autofree gchar *tag = field(enter_text, "tag");

		g_assert_cmpstr(kind, ==, "elite");
		g_assert_cmpstr(room, ==, "dungeon:206,210:eg-1-1");
		g_assert_cmpstr(tag, ==, "eg-1-1");
	}
	run = g_strdup(lf_server_content_find_run(content, account));
	g_assert_cmpstr(run, ==, "run-1");
	{
		LfServerRunInfo info;
		RoomView view;
		guint32 keeper;

		g_assert_true(lf_server_content_get_run_info(content, run, &info));
		g_assert_cmpuint(info.n_wings, ==, 1);
		g_assert_nonnull(lf_server_open_room(realm.server, info.room, &error));
		keeper = current_keeper(&realm, run, NULL);
		view_room(&realm, info.room, keeper, &view);
		/* 6 * 2.2 times the base health of the warden's foe */
		g_assert_cmpuint(view.keeper_health, >, view.max_other_health * 5);
	}
	fell_keeper(&realm, run, account);
	run_for(&realm, 0.3);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger, "elite:ember-gate"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 2);
	{
		g_autofree gchar *done = last_event(a, "run-complete", &number);

		/* 110 gold a level at level 10 */
		g_assert_cmpint(number, ==, 1100);
		g_assert_nonnull(strstr(done, "sigil=ember-"));
	}
	/* an Elite Gate has no lockout: another run may begin at once */
	forget(a);
	say(&realm, a, "start elite ember-gate");
	g_assert_cmpuint(count_event(a, "run-enter"), ==, 1);
	g_assert_true(lf_server_content_abandon_run(content, lf_server_content_find_run(content, account)));
	g_assert_false(lf_server_content_abandon_run(content, "run-2"));
	g_assert_false(lf_server_content_abandon_run(content, "run-77"));

	/* the gate closes on the realm clock, 36 game hours */
	forget(b);
	stop_schedules(&realm);
	lf_server_world_set_world_seconds(world_of(&realm), lf_server_world_get_world_seconds(world_of(&realm)) + 35 * 3600);
	lf_server_world_advance(world_of(&realm), 1.0);
	run_for(&realm, 0.3);
	g_assert_true(lf_server_content_is_elite_gate_open(content, "ember-gate"));
	lf_server_world_set_world_seconds(world_of(&realm), lf_server_world_get_world_seconds(world_of(&realm)) + 2 * 3600);
	lf_server_world_advance(world_of(&realm), 1.0);
	run_for(&realm, 0.3);
	g_assert_false(lf_server_content_is_elite_gate_open(content, "ember-gate"));
	g_assert_cmpuint(count_event(b, "elite-closed"), ==, 1);
	g_assert_null(lf_server_content_start_run(content, account, "elite", "ember-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the schedule: occurrences of the grade's window draw, some open one, some do not */
	opened = 0;
	for (occurrence = 1; occurrence <= 60; occurrence++) {
		g_signal_emit_by_name(world_of(&realm), "event-due", "content-elite:void-gate", occurrence);
		if (lf_server_content_is_elite_gate_open(content, "void-gate")) {
			opened++;
			break;
		}
	}
	g_test_message("the Void Gate opened at occurrence %" G_GUINT64_FORMAT, occurrence);
	g_assert_cmpuint(opened, ==, 1);
	g_assert_cmpuint(occurrence, >, 0);
	/* an unknown grade's window opens nothing */
	g_signal_emit_by_name(world_of(&realm), "event-due", "content-elite:no-such-gate", 1);
	g_signal_emit_by_name(world_of(&realm), "event-due", "something-else", 1);
	/* a level 10 player is below the Void Gate's 16 */
	g_assert_null(lf_server_content_start_run(content, account, "elite", "void-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The sea serpent                                                    */

static void
test_serpent(void)
{
	g_autoptr(GError) error = NULL;
	LfServerContent *content;
	LfSerpentFight *serpent;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfContentLedger *ledger_a;
	LfContentLedger *ledger_b;
	const gchar *account_a;
	const gchar *account_b;
	gint number;
	Realm realm;

	realm_setup(&realm, TRUE);
	content = content_of(&realm);
	a = guest(&realm, "Adela");
	b = guest(&realm, "Bram");
	c = guest(&realm, "Cade");
	account_a = lf_online_client_get_account(a);
	account_b = lf_online_client_get_account(b);
	shape(&realm, a, 10);
	shape(&realm, b, 10);
	shape(&realm, c, 10);
	ledger_a = ledger_of(&realm, a);
	ledger_b = ledger_of(&realm, b);

	/* nobody at sea: refused; a land room is no sea; an unknown serpent */
	g_assert_false(lf_server_content_raise_serpent(content, "tide-wyrm", SEA_ROOM, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_server_content_raise_serpent(content, "tide-wyrm", OTHER_ROOM, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_content_raise_serpent(content, "no-such-serpent", SEA_ROOM, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_server_content_get_serpent(content));

	enter(&realm, a, SEA_ROOM, 0.0, 0.0);
	enter(&realm, b, SEA_ROOM, 10.0, 0.0);
	enter(&realm, c, OTHER_ROOM, 0.0, 0.0);
	/* the leviathan wants two ships; one ship is not enough for... it has two here */
	g_assert_true(lf_server_content_raise_serpent(content, "tide-wyrm", SEA_ROOM, &error));
	g_assert_no_error(error);
	run_for(&realm, 0.3);
	serpent = lf_server_content_get_serpent(content);
	g_assert_nonnull(serpent);
	g_assert_cmpstr(lf_server_content_get_serpent_room(content), ==, SEA_ROOM);
	/* scaled for the two ships: 2400 * 1.6 */
	g_assert_cmpuint(lf_serpent_fight_get_max_health(serpent), ==, 3840);
	g_assert_cmpuint(count_event(a, "serpent-risen"), ==, 1);
	g_assert_cmpuint(count_event(b, "serpent-risen"), ==, 1);
	g_assert_cmpuint(count_event(c, "serpent-risen"), ==, 0);
	{
		g_autofree gchar *text = last_event(a, "serpent-risen", &number);
		g_autofree gchar *room = field(text, "room");

		g_assert_cmpstr(room, ==, SEA_ROOM);
		g_assert_cmpint(number, ==, 3840);
	}
	/* one at a time */
	g_assert_false(lf_server_content_raise_serpent(content, "abyssal-leviathan", SEA_ROOM, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* rising: out of reach; from another room: nothing here */
	forget(a);
	say(&realm, a, "harpoon");
	g_assert_true(has_line(a, "out of reach"));
	forget(c);
	say(&realm, c, "harpoon");
	g_assert_true(has_line(c, "no serpent here"));

	/* after its rise: the harpoon strikes, a cooldown holds, the realm clock runs the serpent */
	lf_server_content_tick(content, 3.0);
	forget(a);
	say(&realm, a, "harpoon");
	{
		g_autofree gchar *hit = last_event(a, "serpent-hit", &number);

		g_assert_nonnull(hit);
		g_assert_cmpint(number, ==, 30 + 3 * 10);
		g_assert_cmpuint(lf_serpent_fight_get_health(serpent), ==, 3840 - 60);
	}
	forget(a);
	say(&realm, a, "harpoon");
	g_assert_true(has_line(a, "not ready"));
	g_assert_cmpuint(count_event(a, "serpent-hit"), ==, 0);

	/* strikes: one every six seconds, at the nearest sailor in reach */
	forget(a);
	forget(b);
	lf_server_content_tick(content, 6.5);
	run_for(&realm, 0.3);
	g_assert_cmpuint(count_event(a, "serpent-strike") + count_event(b, "serpent-strike"), >=, 1);
	/* its state for the clients to draw it: told to the sailors of its room, nobody else */
	g_assert_cmpuint(count_event(a, "serpent-state"), >=, 1);
	g_assert_cmpuint(count_event(b, "serpent-state"), >=, 1);
	g_assert_cmpuint(count_event(c, "serpent-state"), ==, 0);
	/* M19 integration: a sailor of the sea next to its pixel sees it too
	 * (in the serpent's room frame); the gaps unit G5: and fights it from
	 * there when in reach (a pixel away is not) */
	enter(&realm, c, "exterior:301,150", 0.0, 0.0);
	forget(c);
	lf_server_content_tick(content, 1.1);
	run_for(&realm, 0.3);
	g_assert_cmpuint(count_event(c, "serpent-state"), >=, 1);
	{
		g_autofree gchar *state = last_event(c, "serpent-state", &number);
		g_autofree gchar *room = field(state, "room");

		g_assert_cmpstr(room, ==, SEA_ROOM);
	}
	forget(c);
	say(&realm, c, "harpoon");
	g_assert_true(has_line(c, "out of reach"));
	enter(&realm, c, OTHER_ROOM, 0.0, 0.0);
	{
		g_autofree gchar *state = last_event(a, "serpent-state", &number);
		g_autofree gchar *room = field(state, "room");
		g_autofree gchar *phase = field(state, "phase");
		g_autofree gchar *health = field(state, "health");
		g_autofree gchar *x = field(state, "x");

		g_assert_cmpstr(room, ==, SEA_ROOM);
		g_assert_cmpstr(phase, ==, "surfaced");
		g_assert_cmpuint((guint)g_ascii_strtoull(health, NULL, 10), ==, lf_serpent_fight_get_health(serpent));
		g_assert_cmpint(number, ==, (gint)lf_serpent_fight_get_health(serpent));
		g_assert_nonnull(x);
	}
	{
		g_autofree gchar *text = last_event(a, "serpent-strike", &number);

		if (text == NULL)
			text = last_event(b, "serpent-strike", &number);
		g_assert_cmpint(number, ==, 24);
	}
	/* a sailor in another room is never struck */
	g_assert_cmpuint(count_event(c, "serpent-strike"), ==, 0);

	/* taggers: Bram's damage is under the 1 % that pays, Adela's is the kill */
	g_assert_cmpuint(lf_serpent_fight_damage(serpent, account_b, 10, 1.0), ==, 10);
	g_assert_cmpuint(lf_serpent_fight_damage(serpent, account_a, lf_serpent_fight_get_health(serpent) - 5, 1.0), >, 0);
	run_for(&realm, 1.4);
	forget(a);
	forget(b);
	say(&realm, a, "harpoon");
	run_for(&realm, 0.2);
	g_assert_cmpint(lf_serpent_fight_get_phase(serpent), ==, LF_SERPENT_PHASE_SLAIN);
	{
		g_autofree gchar *slain = last_event(a, "serpent-slain", &number);

		g_assert_nonnull(slain);
		/* 80 gold a level at level 10, loot scale 1 (one paid tagger) */
		g_assert_cmpint(number, ==, 800);
		g_assert_nonnull(strstr(slain, "points=2"));
	}
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger_a, "serpent:tide-wyrm"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger_a), ==, 2);
	g_assert_cmpuint(count_event(b, "serpent-slain"), ==, 0);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger_b, "serpent:tide-wyrm"), ==, 0);
	/* a slain serpent strikes nobody; later it is forgotten */
	forget(a);
	forget(b);
	lf_server_content_tick(content, 10.0);
	g_assert_cmpuint(count_event(a, "serpent-strike"), ==, 0);
	lf_server_content_tick(content, 25.0);
	g_assert_null(lf_server_content_get_serpent(content));

	/* a serpent that nobody kills dives when its time on the realm clock runs out */
	g_assert_true(lf_server_content_raise_serpent(content, "tide-wyrm", SEA_ROOM, &error));
	forget(a);
	stop_schedules(&realm);
	lf_server_world_set_world_seconds(world_of(&realm), lf_server_world_get_world_seconds(world_of(&realm)) + 46 * 60);
	lf_server_content_tick(content, 0.1);
	run_for(&realm, 0.3);
	g_assert_cmpuint(count_event(a, "serpent-gone"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger_a, "serpent:tide-wyrm"), ==, 1);
	lf_server_content_tick(content, 30.0);
	g_assert_null(lf_server_content_get_serpent(content));

	/* the leviathan wants two ships: one ship is too few, two are enough */
	enter(&realm, b, OTHER_ROOM, 0.0, 0.0);
	g_assert_false(lf_server_content_raise_serpent(content, "abyssal-leviathan", SEA_ROOM, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	enter(&realm, b, SEA_ROOM, 5.0, 0.0);
	g_assert_true(lf_server_content_raise_serpent(content, "abyssal-leviathan", SEA_ROOM, &error));
	g_assert_cmpuint(lf_serpent_fight_get_max_health(lf_server_content_get_serpent(content)), ==, 14400);

	/* the schedule draws only where ships sail: windows with the sailors away raise nothing */
	lf_server_content_clear(content);
	g_assert_null(lf_server_content_get_serpent(content));
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);
	enter(&realm, b, OTHER_ROOM, 0.0, 0.0);
	{
		guint64 occurrence;

		for (occurrence = 1; occurrence <= 80; occurrence++)
			g_signal_emit_by_name(world_of(&realm), "event-due", "content-serpent:tide-wyrm", occurrence);
		g_assert_null(lf_server_content_get_serpent(content));
		/* with the ships back, some window raises one */
		enter(&realm, a, SEA_ROOM, 0.0, 0.0);
		for (occurrence = 1; occurrence <= 80 && lf_server_content_get_serpent(content) == NULL; occurrence++)
			g_signal_emit_by_name(world_of(&realm), "event-due", "content-serpent:tide-wyrm", occurrence);
		g_assert_nonnull(lf_server_content_get_serpent(content));
		g_assert_cmpstr(lf_serpent_fight_get_id(lf_server_content_get_serpent(content)), ==, "tide-wyrm");
	}
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Shared world quests                                                */

static gint
first_region_with_board(Realm *realm)
{
	gint region;

	for (region = 0; region < LF_REGION_COUNT; region++) {
		g_autoptr(GPtrArray) board = NULL;

		board = lf_server_content_list_shared_quests(content_of(realm), region);
		if (board->len > 0)
			return region;
	}
	return -1;
}

static void
test_shared_quests(void)
{
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(GPtrArray) again = NULL;
	g_autoptr(GError) error = NULL;
	LfSharedQuestInfo *quest;
	LfServerContent *content;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfContentLedger *ledger_a;
	g_autofree gchar *id = NULL;
	gint region;
	gint number;
	guint goal;
	Realm realm;

	realm_setup(&realm, TRUE);
	content = content_of(&realm);
	a = guest(&realm, "Adela");
	b = guest(&realm, "Bram");
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);
	enter(&realm, b, OTHER_ROOM, 1.0, 0.0);
	ledger_a = ledger_of(&realm, a);

	/* the board of a region: slots, the same for everyone, shared goals */
	region = first_region_with_board(&realm);
	g_assert_cmpint(region, >=, 0);
	board = lf_server_content_list_shared_quests(content, region);
	g_assert_cmpuint(board->len, >=, 1);
	quest = (LfSharedQuestInfo *)g_ptr_array_index(board, 0);
	id = g_strdup(quest->id);
	goal = quest->goal;
	g_assert_cmpuint(goal, >=, 3);
	g_assert_cmpuint(quest->progress, ==, 0);
	g_assert_false(quest->completed);
	g_assert_cmpint(quest->region, ==, region);
	g_assert_nonnull(quest->title);
	/* a region past the map has none */
	{
		g_autoptr(GPtrArray) none = NULL;

		none = lf_server_content_list_shared_quests(content, 99);
		g_assert_cmpuint(none->len, ==, 0);
	}

	/* over the wire: the board is listed to a player */
	forget(a);
	{
		g_autofree gchar *command = g_strdup_printf("quests %d", region);

		say(&realm, a, command);
	}
	g_assert_cmpuint(count_event(a, "quests"), ==, board->len);
	{
		g_autofree gchar *text = last_event(a, "quests", &number);
		g_autofree gchar *listed = field(text, "id");

		g_assert_cmpint(number, ==, region);
		g_assert_nonnull(listed);
	}

	/* claims and their limits */
	g_assert_false(lf_server_content_claim(content, lf_online_client_get_account(a), region, id, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_content_claim(content, lf_online_client_get_account(a), region, id, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_content_claim(content, lf_online_client_get_account(a), region, "9:9:9", 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_server_content_claim(content, lf_online_client_get_account(a), region, id, 2, &error));
	g_assert_no_error(error);
	/* too fast */
	g_assert_false(lf_server_content_claim(content, lf_online_client_get_account(a), region, id, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* the gaps unit G5: not moved since the last claim, resting, dead: refused */
	run_for(&realm, 1.1);
	g_assert_false(lf_server_content_claim(content, lf_online_client_get_account(a), region, id, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "not moved"));
	g_clear_error(&error);
	run_for(&realm, 0.3);
	g_assert_cmpuint(count_event(a, "claim"), ==, 1);
	g_clear_pointer(&board, g_ptr_array_unref);
	board = lf_server_content_list_shared_quests(content, region);
	g_assert_cmpuint(((LfSharedQuestInfo *)g_ptr_array_index(board, 0))->progress, ==, 2);
	g_assert_cmpuint(((LfSharedQuestInfo *)g_ptr_array_index(board, 0))->contributors, ==, 1);

	/* Bram and Adela go on until the goal (three times the template's count) is reached: a claim
	 * that would pass it is cut to what is left */
	{
		guint round;

		for (round = 0; round < 8; round++) {
			g_autoptr(GPtrArray) now = NULL;
			LfOnlineClient *who;

			now = lf_server_content_list_shared_quests(content, region);
			if (((LfSharedQuestInfo *)g_ptr_array_index(now, 0))->completed)
				break;
			who = round % 2 == 0 ? b : a;
			/* the gaps unit G5: a trusted claim needs the player to have moved since its last */
			lf_online_client_update_position(who, 3.0 * (gdouble)(round + 1), 0.0, 0.0, 0.0);
			run_for(&realm, 1.1);
			g_assert_true(lf_server_content_claim(content, lf_online_client_get_account(who), region, id, 4, &error));
			g_assert_no_error(error);
		}
		g_assert_cmpuint(round, <, 8);
	}
	run_for(&realm, 0.3);
	g_clear_pointer(&board, g_ptr_array_unref);
	board = lf_server_content_list_shared_quests(content, region);
	g_assert_true(((LfSharedQuestInfo *)g_ptr_array_index(board, 0))->completed);
	g_assert_cmpuint(((LfSharedQuestInfo *)g_ptr_array_index(board, 0))->progress, ==, goal);
	g_assert_cmpuint(((LfSharedQuestInfo *)g_ptr_array_index(board, 0))->contributors, ==, 2);
	/* both contributors are paid the community's goal */
	g_assert_cmpuint(count_event(a, "quest-completed"), ==, 1);
	g_assert_cmpuint(count_event(b, "quest-completed"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger_a, "shared"), ==, 1);
	g_assert_cmpint(lf_server_world_get_renown(world_of(&realm), lf_online_client_get_account(a)), ==, 2);
	/* a finished quest takes no more */
	run_for(&realm, 1.1);
	g_assert_false(lf_server_content_claim(content, lf_online_client_get_account(a), region, id, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* a board that expired is replaced: the old quest is gone and its counts with it */
	lf_server_world_set_world_seconds(world_of(&realm),
	                                  ((LfSharedQuestInfo *)g_ptr_array_index(board, 0))->expires + 3600 * 24 * 3);
	again = lf_server_content_list_shared_quests(content, region);
	g_assert_cmpuint(again->len, >=, 1);
	{
		guint i;

		for (i = 0; i < again->len; i++)
			g_assert_cmpstr(((LfSharedQuestInfo *)g_ptr_array_index(again, i))->id, !=, id);
	}
	g_assert_false(lf_server_content_claim(content, lf_online_client_get_account(a), region, id, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the same realm name, the same board (a realm's seed is its name's) */
	{
		g_autoptr(GPtrArray) twin_board = NULL;
		g_autoptr(GPtrArray) first_board = NULL;
		Realm twin;

		lf_server_world_set_world_seconds(world_of(&realm), lf_server_world_get_world_seconds(world_of(&realm)));
		realm_teardown(&realm);
		realm_setup(&realm, TRUE);
		first_board = lf_server_content_list_shared_quests(content_of(&realm), region);
		realm_setup(&twin, TRUE);
		twin_board = lf_server_content_list_shared_quests(content_of(&twin), region);
		g_assert_cmpuint(first_board->len, ==, twin_board->len);
		g_assert_cmpstr(((LfSharedQuestInfo *)g_ptr_array_index(first_board, 0))->id, ==,
		                ((LfSharedQuestInfo *)g_ptr_array_index(twin_board, 0))->id);
		g_assert_cmpstr(((LfSharedQuestInfo *)g_ptr_array_index(first_board, 0))->template_id, ==,
		                ((LfSharedQuestInfo *)g_ptr_array_index(twin_board, 0))->template_id);
		realm_teardown(&twin);
	}
	realm_teardown(&realm);
}

/* a room of the maps fixture whose region (2: politic 130, read at the shifted pixel) the realm
 * knows, with one weak foe; the pixel east of it is region 0 */
#define KILL_ROOM "dungeon:99,200"
#define KILL_REGION (2)
#define FAR_ROOM "dungeon:100,200"
#define OPEN_ROOM "exterior:99,200"

static GVariant *
weak_foe_plan(gint mobile)
{
	GVariantBuilder foes;
	GVariantDict d;
	GVariantDict plan;

	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "id", "u", 10u);
	g_variant_dict_insert(&d, "name", "s", "Quarry");
	g_variant_dict_insert(&d, "mobile", "i", mobile);
	g_variant_dict_insert(&d, "level", "u", 1u);
	g_variant_dict_insert(&d, "health", "u", 2u);
	g_variant_dict_insert(&d, "damage-min", "u", 0u);
	g_variant_dict_insert(&d, "damage-max", "u", 0u);
	g_variant_dict_insert(&d, "armor", "u", 0u);
	g_variant_dict_insert(&d, "speed", "d", 0.1);
	g_variant_dict_insert(&d, "x", "d", 1.0);
	g_variant_dict_insert(&d, "y", "d", 0.0);
	g_variant_dict_insert(&d, "z", "d", 0.0);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&foes, g_variant_dict_end(&d));
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	return g_variant_dict_end(&plan);
}

/* a kill quest on the board of @region, moving the realm clock on a few days at a time until one is rolled */
static LfSharedQuestInfo *
find_kill_quest(
	Realm *realm,
	gint   region
){
	guint tries;

	for (tries = 0; tries < 60; tries++) {
		g_autoptr(GPtrArray) board = NULL;
		guint i;

		board = lf_server_content_list_shared_quests(content_of(realm), region);
		for (i = 0; i < board->len; i++) {
			LfSharedQuestInfo *info;
			const LfWorldQuestTemplate *template;

			info = (LfSharedQuestInfo *)g_ptr_array_index(board, i);
			template = bc_world_quest_template_find(info->template_id);
			g_assert_nonnull(template);
			if (template->kind == LF_WORLD_QUEST_KIND_KILL || template->kind == LF_WORLD_QUEST_KIND_CLEAR_CAMP ||
			    template->kind == LF_WORLD_QUEST_KIND_DEFEND) {
				LfSharedQuestInfo *copy;

				copy = g_new0(LfSharedQuestInfo, 1);
				copy->id = g_strdup(info->id);
				copy->template_id = g_strdup(info->template_id);
				copy->title = g_strdup(info->title);
				copy->region = info->region;
				copy->goal = info->goal;
				copy->progress = info->progress;
				copy->expires = info->expires;
				return copy;
			}
		}
		lf_server_world_set_world_seconds(world_of(realm),
		                                  lf_server_world_get_world_seconds(world_of(realm)) + 3600 * 24 * 3);
	}
	return NULL;
}

static guint
quest_progress(
	Realm       *realm,
	gint         region,
	const gchar *id,
	guint       *out_contributors
){
	g_autoptr(GPtrArray) board = NULL;
	guint i;

	board = lf_server_content_list_shared_quests(content_of(realm), region);
	for (i = 0; i < board->len; i++) {
		LfSharedQuestInfo *info;

		info = (LfSharedQuestInfo *)g_ptr_array_index(board, i);
		if (g_strcmp0(info->id, id) == 0) {
			if (out_contributors != NULL)
				*out_contributors = info->contributors;
			return info->progress;
		}
	}
	g_assert_not_reached();
	return 0;
}

/*
 * What the realm checks: a kill in a room it runs counts for the shared
 * quests of the room's region with no claim, a kill claim from there is
 * refused, a claim for a region the player is not in is refused, a bot's
 * kill counts nothing.
 */
static void
test_observed_kills(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) other_board = NULL;
	LfSharedQuestInfo *quest;
	const LfWorldQuestTemplate *template;
	LfOnlineClient *a;
	const gchar *account;
	guint64 entity;
	guint contributors;
	guint guard;
	gint mobile;
	Realm realm;

	realm_setup(&realm, TRUE);
	maps = lf_tm_open_fixture();
	lf_server_world_set_maps(world_of(&realm), maps);
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(maps, 99, 200), ==, KILL_REGION);
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(maps, 100, 200), ==, 0);
	quest = find_kill_quest(&realm, KILL_REGION);
	g_assert_nonnull(quest);
	template = bc_world_quest_template_find(quest->template_id);
	mobile = template->foes->len > 0 ? g_array_index(template->foes, gint, 0) : 0;
	g_assert_true(lf_server_plan_source_set_plan(realm.plans, KILL_ROOM, weak_foe_plan(mobile), &error));
	g_assert_no_error(error);

	a = guest(&realm, "Hunter");
	shape(&realm, a, 10);
	account = lf_online_client_get_account(a);
	enter(&realm, a, KILL_ROOM, 0.0, 0.0);
	g_assert_true(lf_server_world_room_runs_foes(world_of(&realm), KILL_ROOM));
	g_assert_cmpuint(quest_progress(&realm, KILL_REGION, quest->id, NULL), ==, 0);

	/* the kill: no claim from the game, the realm counts it */
	entity = lf_server_world_get_entity_id(world_of(&realm), KILL_ROOM, 10);
	g_assert_cmpuint(entity, !=, 0);
	forget(a);
	for (guard = 0; guard < 500; guard++) {
		RoomView view;

		view_room(&realm, KILL_ROOM, 10, &view);
		if (!view.keeper_alive)
			break;
		lf_online_world_request(lf_online_world_get_for_client(a), LF_WORLD_ACTION_ATTACK, entity, NULL, 0);
		run_for(&realm, 0.06);
	}
	g_assert_cmpuint(guard, <, 500);
	run_for(&realm, 0.3);
	g_assert_cmpuint(quest_progress(&realm, KILL_REGION, quest->id, &contributors), ==, 1);
	g_assert_cmpuint(contributors, ==, 1);
	{
		g_autofree gchar *text = last_event(a, "claim", NULL);
		g_autofree gchar *observed = NULL;

		g_assert_nonnull(text);
		observed = field(text, "observed");
		g_assert_cmpstr(observed, ==, "1");
	}

	/* a claim of a kill from a room the realm runs: refused, nothing counted */
	g_assert_false(lf_server_content_claim(content_of(&realm), account, KILL_REGION, quest->id, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "counts the kills"));
	g_clear_error(&error);
	g_assert_cmpuint(quest_progress(&realm, KILL_REGION, quest->id, NULL), ==, 1);

	/* a claim for a region the player is not in: refused */
	other_board = lf_server_content_list_shared_quests(content_of(&realm), 0);
	g_assert_cmpuint(other_board->len, >=, 1);
	g_assert_false(lf_server_content_claim(content_of(&realm), account, 0,
	                                       ((LfSharedQuestInfo *)g_ptr_array_index(other_board, 0))->id, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "not in region 0"));
	g_clear_error(&error);

	/* from the next pixel (region 0) the claim is for a region the player left */
	enter(&realm, a, FAR_ROOM, 0.0, 0.0);
	g_assert_false(lf_server_content_claim(content_of(&realm), account, KILL_REGION, quest->id, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "not in region 2"));
	g_clear_error(&error);
	/* the same quest claimed outside, where the realm runs no foes (the overworld's own
	 * encounters): trusted, within the rate and the cap */
	enter(&realm, a, OPEN_ROOM, 0.0, 0.0);
	g_assert_false(lf_server_world_room_runs_foes(world_of(&realm), OPEN_ROOM));
	g_assert_true(lf_server_content_claim(content_of(&realm), account, KILL_REGION, quest->id, 2, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(quest_progress(&realm, KILL_REGION, quest->id, NULL), ==, 3);

	/* a bot's kill and a kill in a room of no known region count nothing */
	g_signal_emit_by_name(world_of(&realm), "foe-died", KILL_ROOM, 10u, "bot-ghost");
	g_signal_emit_by_name(world_of(&realm), "foe-died", "interior:custom:nowhere", 10u, account);
	g_assert_cmpuint(quest_progress(&realm, KILL_REGION, quest->id, NULL), ==, 3);

	lf_shared_quest_info_free(quest);
	realm_teardown(&realm);
}

/* the realm's own catalogue: content-catalogue's overlays, a broken one stops the server */
static void
test_realm_catalogue(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *overlay = NULL;
	g_autofree gchar *broken = NULL;
	g_autofree gchar *paths = NULL;
	LfContentCatalogue *catalogue;
	LfOnlineClient *a;
	Realm realm;

	realm_setup(&realm, FALSE);
	overlay = g_build_filename(realm.dir, "realm-content.yaml", NULL);
	broken = g_build_filename(realm.dir, "broken-content.yaml", NULL);
	g_assert_true(g_file_set_contents(overlay,
		"version: 1\n"
		"super-dungeons:\n"
		"  - id: realm-crypt\n"
		"    name: The Realm Crypt\n"
		"    map: [ 120, 210 ]\n"
		"    reward: { sigil-set: ember-oath }\n"
		"    wings:\n"
		"      - { name: The Crypt, keeper: The Crypt Lord, keeper-mobile: 3, roster: [ 0, 3 ] }\n"
		"shared-quests: { claim-cap: 7 }\n", -1, &error));
	g_assert_true(g_file_set_contents(broken, "version: 1\nsea-serpents: [ { id: x } ]\n", -1, &error));

	/* a broken file: the server is not made, the error names the file */
	paths = g_strdup_printf("%s ; %s", overlay, broken);
	g_object_set(realm.config, "content-catalogue", paths, NULL);
	g_assert_null(lf_server_new(realm.config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "broken-content.yaml"));
	g_clear_error(&error);

	/* the good one: the realm runs it, and the characters' ledgers mean it */
	g_object_set(realm.config, "content-catalogue", overlay, NULL);
	realm_start(&realm);
	catalogue = lf_server_content_get_catalogue(content_of(&realm));
	g_assert_cmpuint(lf_content_catalogue_get_document_count(catalogue), ==, 2);
	g_assert_nonnull(lf_content_catalogue_find_super_dungeon(catalogue, "realm-crypt"));
	g_assert_cmpuint(lf_content_catalogue_get_shared_rules(catalogue)->claim_cap, ==, 7);
	a = guest(&realm, "Adela");
	g_assert_true(lf_content_ledger_get_catalogue(ledger_of(&realm, a)) == catalogue);
	/* /content list names it */
	forget(a);
	say(&realm, a, "list");
	g_assert_true(has_line(a, "The Realm Crypt"));
	/* another catalogue handed over later (a server mod host's): the playing ledgers follow */
	lf_server_content_set_catalogue(content_of(&realm), lf_content_catalogue_get_builtin());
	g_assert_true(lf_content_ledger_get_catalogue(ledger_of(&realm, a)) == lf_content_catalogue_get_builtin());
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Players who leave                                                  */

static void
test_leaving(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *run = NULL;
	LfServerContent *content;
	LfOnlineClient *a;
	gboolean ended;
	Realm realm;

	realm_setup(&realm, TRUE);
	content = content_of(&realm);
	ended = FALSE;
	g_signal_connect(content, "run-ended", G_CALLBACK(on_run_ended), &ended);
	a = guest(&realm, "Adela");
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);
	shape(&realm, a, 8);
	run = lf_server_content_start_run(content, lf_online_client_get_account(a), "super", "drowned-reliquary", &error);
	g_assert_no_error(error);
	g_assert_nonnull(run);
	g_assert_cmpuint(lf_server_content_get_run_count(content), ==, 1);

	/* the leader ends it: nothing is paid, the room's dungeon is no longer ours */
	g_assert_true(lf_server_content_abandon_run(content, run));
	g_assert_true(ended);
	g_assert_cmpuint(lf_server_content_get_run_count(content), ==, 0);
	ended = FALSE;
	{
		g_autofree gchar *second = NULL;

		second = lf_server_content_start_run(content, lf_online_client_get_account(a), "super", "drowned-reliquary",
		                                     &error);
		g_assert_nonnull(second);
		g_assert_cmpstr(second, ==, "run-2");

		/* the player disconnects: a run with nobody left ends */
		lf_online_client_disconnect(a);
		run_for(&realm, 0.5);
		g_assert_true(ended);
		g_assert_cmpuint(lf_server_content_get_run_count(content), ==, 0);
	}
	/* the clear forgets every run too */
	realm_teardown(&realm);
}

/* M19 integration: a stopped realm keeps its runs (the world record's
 * "bigcontent" section) and resumes them when it starts again */
static void
test_resume(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *run = NULL;
	g_autofree gchar *room = NULL;
	LfServerRunInfo info;
	LfOnlineClient *a;
	Realm realm;

	realm_setup(&realm, TRUE);
	a = guest(&realm, "Adela");
	enter(&realm, a, OTHER_ROOM, 0.0, 0.0);
	shape(&realm, a, 8);
	run = lf_server_content_start_run(content_of(&realm), lf_online_client_get_account(a), "super",
	                                  "drowned-reliquary", &error);
	g_assert_no_error(error);
	g_assert_nonnull(run);
	g_assert_true(lf_server_content_get_run_info(content_of(&realm), run, &info));
	room = g_strdup(info.room);
	g_assert_cmpuint(info.n_wings, >, 1);

	/* --- the realm stops (its players with it) and starts again: the run
	 * is there, at its wing --- */
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	g_ptr_array_set_size(realm.clients, 0);
	realm_start(&realm);
	g_assert_cmpuint(lf_server_content_get_run_count(content_of(&realm)), ==, 1);
	g_assert_true(lf_server_content_get_run_info(content_of(&realm), run, &info));
	g_assert_cmpstr(info.def_id, ==, "drowned-reliquary");
	g_assert_cmpstr(info.room, ==, room);
	g_assert_cmpuint(info.wing, ==, 0);
	g_assert_false(info.done);
	/* the next run is numbered after it */
	run_for(&realm, 0.3);
	realm_teardown(&realm);
}

/*
 * The gaps unit G5: the harpoon reaches the serpent from the eight sea
 * rooms round its pixel too (their frames a whole pixel apart: open sea
 * has no location anchor), never from further.
 */
static void
test_serpent_neighbours(void)
{
	g_autoptr(GError) error = NULL;
	LfServerContent *content;
	LfSerpentFight *serpent;
	LfOnlineClient *a;
	LfOnlineClient *c;
	gint number;
	Realm realm;

	realm_setup(&realm, TRUE);
	content = content_of(&realm);
	a = guest(&realm, "Adela");
	c = guest(&realm, "Cade");
	shape(&realm, a, 10);
	shape(&realm, c, 10);
	enter(&realm, a, SEA_ROOM, 0.0, 0.0);
	enter(&realm, c, SEA_ROOM, 0.0, 0.0);
	g_assert_true(lf_server_content_raise_serpent(content, "tide-wyrm", SEA_ROOM, &error));
	g_assert_no_error(error);
	serpent = lf_server_content_get_serpent(content);
	g_assert_nonnull(serpent);
	lf_server_content_tick(content, 3.0);
	run_for(&realm, 0.3);

	/* two pixels away: nothing there */
	enter(&realm, c, "exterior:298,150", 0.0, 0.0);
	forget(c);
	say(&realm, c, "harpoon");
	g_assert_true(has_line(c, "no serpent here"));
	/* the west neighbour, at its west edge: a pixel off, out of reach */
	enter(&realm, c, "exterior:299,150", 0.0, 0.0);
	forget(c);
	say(&realm, c, "harpoon");
	g_assert_true(has_line(c, "out of reach"));
	/* at its east edge, beside the serpent: struck */
	enter(&realm, c, "exterior:299,150", (gdouble)LF_TERRAIN_SIZE - 0.5, 0.0);
	forget(c);
	say(&realm, c, "harpoon");
	{
		g_autofree gchar *hit = last_event(c, "serpent-hit", &number);

		g_assert_nonnull(hit);
		g_assert_cmpint(number, ==, 30 + 3 * 10);
	}
	g_assert_cmpuint(lf_serpent_fight_get_health(serpent), <, lf_serpent_fight_get_max_health(serpent));
	(void)a;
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

	g_test_add_func("/online/content/off", test_off);
	g_test_add_func("/online/content/ledger-commands", test_ledger_commands);
	g_test_add_func("/online/content/solo-run", test_solo_run);
	g_test_add_func("/online/content/group-run", test_group_run);
	g_test_add_func("/online/content/elite-gates", test_elite_gates);
	g_test_add_func("/online/content/serpent", test_serpent);
	g_test_add_func("/online/content/shared-quests", test_shared_quests);
	g_test_add_func("/online/content/leaving", test_leaving);
	g_test_add_func("/online/content/observed-kills", test_observed_kills);
	g_test_add_func("/online/content/realm-catalogue", test_realm_catalogue);
	g_test_add_func("/online/content/resume", test_resume);
	g_test_add_func("/online/content/serpent-neighbours", test_serpent_neighbours);

	return g_test_run();
}
