/*
 * test-server-raids.c - world raids run by the realm: world bosses, gates
 *                       and town raids (M19, U19.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a TLS realm on 127.0.0.1 in the same process with a temporary
 * SQLite store, the raid sites from the server key raids-sites, and two
 * or three guest or registered clients; every number of the raids is set
 * small through the server keys so a fight takes a few blows:
 *
 *   - the pure rules (scaling, lockout keys, the mount, the sites' text);
 *   - sites: bad rooms, levels, names, duplicates refused; the config's
 *     raids-sites checked whole;
 *   - a world boss: announced to everyone, stood in an open room, tagged
 *     by everybody in range, slain by two clients, both paid and locked
 *     out for the week, the next kill of the same week paying nobody, the
 *     week's end paying again;
 *   - tagging: a client far away is paid nothing; one that only stood in
 *     range is paid; a negligible share without presence is not;
 *   - scaling to the players present, phases with a company of foes, the
 *     leash (everyone leaves: the boss heals and the raid resets), the
 *     boss standing again when its room opens;
 *   - the mount: once per account, signalled to the client;
 *   - persistence: timers, lockouts and mounts across a restart; a world
 *     record without the section; broken sections refused;
 *   - gates: a warden and waves, closed by the warden's death, collapsing
 *     on the realm clock, the scheduled window opening one;
 *   - town raids: waves cleared one by one, the captain, the limit;
 *   - /raid: list, status and lockouts answered; refused when raids are off;
 *   - personal loot from a loot function.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"
#include "online/lf-server-raids-private.h"

#define PASSWORD "correct horse battery staple"
#define ROOM "exterior:5,5"
#define OTHER_ROOM "exterior:9,9"
#define SITES "boss|3|Wayrest Region|Wayrest|exterior:5,5|0|0|0|1;" \
              "town|Wayrest|exterior:5,5|0|0|0|1"

typedef struct {
	gchar           *dir;
	gchar           *cert;
	gchar           *key;
	gchar           *store;
	LfServerConfig  *config;
	LfServer        *server;
	GPtrArray       *clients;
} Realm;

typedef struct {
	GPtrArray *events;   /* gchar*: "kind:name:text:number" */
	GPtrArray *grants;   /* gchar*: "id:name:value" */
} Heard;

typedef gboolean (*Condition) (gpointer data);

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

/* --- the realm --- */

static void
server_start(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	lf_server_world_set_seed(lf_server_get_world(realm->server), 99);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
}

/* a realm whose raids are small: bosses of 12 health, a six second leash is
 * set per test; foes strike every 30 s so nobody dies */
static gboolean
realm_setup(
	Realm       *realm,
	gboolean     raids,
	const gchar *sites
){
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-raids-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS: no test certificate");
		return FALSE;
	}
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "tls-certificate", realm->cert, "tls-key", realm->key,
	             "realm-name", "Raid Realm", "auth-burst", 100u, "auth-rate", 100.0,
	             "max-speed", 1000.0, "attack-interval", 0.05, "foe-attack-interval", 30.0,
	             "respawn-seconds", 1u, "mail-delay", 0u, "foe-respawn-seconds", 0u,
	             "raids-enabled", raids, "raids-sites", sites, "raids-health-base", 12u,
	             "raids-health-per-level", 0u, "raids-tag-seconds", 1.0, "raids-mount-chance", 0u,
	             "raids-boss-interval-hours", 120u, "raids-reset-seconds", 600u,
	             /* the town watch is tested on its own (test_watch) */
	             "raids-town-watch", 0u, NULL);
	server_start(realm);
	return TRUE;
}

static void
realm_teardown(Realm *realm)
{
	if (realm->clients != NULL) {
		guint i;

		for (i = 0; i < realm->clients->len; i++)
			lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
		g_ptr_array_unref(realm->clients);
	}
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_object_unref(realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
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
	g_free(realm->cert);
	g_free(realm->key);
	g_free(realm->store);
}

/* the server stops and a new one starts on the same store (a restart) */
static void
realm_restart(Realm *realm)
{
	guint i;

	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	run_for(realm, 0.3);
	lf_server_stop(realm->server);
	g_clear_object(&realm->server);
	g_ptr_array_set_size(realm->clients, 0);
	server_start(realm);
}

/* --- what a client heard --- */

static void
heard_free(gpointer data)
{
	Heard *heard;

	heard = (Heard *)data;
	g_ptr_array_unref(heard->events);
	g_ptr_array_unref(heard->grants);
	g_free(heard);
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
	(void)world;
	(void)entity;
	g_ptr_array_add(((Heard *)user_data)->events,
	                g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind),
	                                name, text, number));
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
	(void)world;
	(void)tier;
	(void)state;
	g_ptr_array_add(((Heard *)user_data)->grants,
	                g_strdup_printf("%" G_GUINT64_FORMAT ":%s:%u", item, name, value));
}

static Heard *
heard_of(LfOnlineClient *client)
{
	Heard *heard;
	LfOnlineWorld *world;

	heard = (Heard *)g_object_get_data(G_OBJECT(client), "test-heard");
	if (heard != NULL)
		return heard;
	heard = g_new0(Heard, 1);
	heard->events = g_ptr_array_new_with_free_func(g_free);
	heard->grants = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(client), "test-heard", heard, heard_free);
	world = lf_online_world_get_for_client(client);
	g_signal_connect(world, "event", G_CALLBACK(on_event), heard);
	g_signal_connect(world, "granted", G_CALLBACK(on_granted), heard);
	return heard;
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

/* a line of the list holding @needle */
static guint
count_containing(
	GPtrArray   *list,
	const gchar *needle
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < list->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(list, i), needle) != NULL)
			n++;
	return n;
}

typedef struct {
	GPtrArray   *list;
	const gchar *needle;
	guint        count;
} Wanted;

static gboolean
heard_enough(gpointer data)
{
	Wanted *wanted;

	wanted = (Wanted *)data;
	return count_containing(wanted->list, wanted->needle) >= wanted->count;
}

static gboolean
wait_heard(
	Realm       *realm,
	GPtrArray   *list,
	const gchar *needle,
	guint        count
){
	Wanted wanted;

	wanted.list = list;
	wanted.needle = needle;
	wanted.count = count;
	return run_until(realm, heard_enough, &wanted, 10.0);
}

static LfOnlineClient *
realm_join(
	Realm        *realm,
	LfOnlineMode  mode,
	const gchar  *account,
	const gchar  *display
){
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, realm->cert, &error));
	g_assert_no_error(error);
	g_ptr_array_add(realm->clients, client);
	heard_of(client);
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm->server),
	                                       mode, account, mode == LF_ONLINE_MODE_GUEST ? "" : PASSWORD,
	                                       display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	/* since M17's classic combat a guest's fists rarely hit a raid boss's
	 * classic body: the tests' fighters are masters of every skill */
	if (mode == LF_ONLINE_MODE_GUEST) {
		guint8 skills[LF_WORLD_SKILLS];

		memset(skills, 100, sizeof(skills));
		lf_server_world_equip_guest(lf_server_get_world(realm->server), lf_online_client_get_account(client),
		                            -1, 0, skills);
	}
	return client;
}

static LfOnlineWorld *
world_of(LfOnlineClient *client)
{
	return lf_online_world_get_for_client(client);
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

static LfServerRaids *
raids_of(Realm *realm)
{
	return lf_server_get_raids(realm->server);
}

static LfServerWorld *
server_world(Realm *realm)
{
	return lf_server_get_world(realm->server);
}

/* the gold grants of a client ("0:gold:N") */
static guint
gold_grants(Heard *heard)
{
	return count_prefix(heard->grants, "0:gold:");
}

/* --- fighting --- */

typedef struct {
	Realm      *realm;
	GPtrArray  *fighters;   /* LfOnlineClient* who strike */
	guint       raid;
	guint64     last_us;
} Fight;

static gboolean
raid_over(gpointer data)
{
	Fight *fight;
	g_autoptr(LfRaid) raid = NULL;
	guint64 boss;
	gint64 now;
	guint i;

	fight = (Fight *)data;
	raid = lf_server_raids_get(raids_of(fight->realm), fight->raid);
	if (raid == NULL)
		return TRUE;
	boss = lf_server_raids_get_boss_entity(raids_of(fight->realm), fight->raid);
	now = g_get_monotonic_time();
	if (boss != 0 && (guint64)now - fight->last_us >= 70 * 1000) {
		fight->last_us = (guint64)now;
		for (i = 0; i < fight->fighters->len; i++)
			lf_online_world_request(world_of((LfOnlineClient *)g_ptr_array_index(fight->fighters, i)),
			                        LF_WORLD_ACTION_ATTACK, boss, NULL, 0);
	}
	return FALSE;
}

/* the fighters strike the raid's boss until the raid is over */
static gboolean
fight_boss(
	Realm     *realm,
	guint      raid,
	GPtrArray *fighters
){
	Fight fight;

	fight.realm = realm;
	fight.fighters = fighters;
	fight.raid = raid;
	fight.last_us = 0;
	return run_until(realm, raid_over, &fight, 30.0);
}

typedef struct {
	Realm *realm;
	guint  raid;
} Standing;

static gboolean
boss_stands(gpointer data)
{
	Standing *standing;

	standing = (Standing *)data;
	return lf_server_raids_get_boss_entity(raids_of(standing->realm), standing->raid) != 0;
}

static void
wait_standing(
	Realm *realm,
	guint  raid
){
	Standing standing;

	standing.realm = realm;
	standing.raid = raid;
	g_assert_true(run_until(realm, boss_stands, &standing, 10.0));
}

typedef struct {
	Realm     *realm;
	guint      raid;
	GPtrArray *fighters;
} Present;

/* every fighter has stood in the fight for raids-tag-seconds (the tag board's
 * own count, so the payment does not hang on how fast the fight goes) */
static gboolean
all_present(gpointer data)
{
	Present *p;
	guint i;

	p = (Present *)data;
	for (i = 0; i < p->fighters->len; i++)
		if (lf_server_raids_get_presence(raids_of(p->realm), p->raid,
		                                 lf_online_client_get_account(
		                                     (LfOnlineClient *)g_ptr_array_index(p->fighters, i))) <
		    lf_server_config_get_raids_tag_seconds(p->realm->config))
			return FALSE;
	return TRUE;
}

static void
wait_present(
	Realm     *realm,
	guint      raid,
	GPtrArray *fighters
){
	Present present;

	present.realm = realm;
	present.raid = raid;
	present.fighters = fighters;
	g_assert_true(run_until(realm, all_present, &present, 20.0));
}

static GPtrArray *
fighters_of(
	LfOnlineClient *a,
	LfOnlineClient *b,
	LfOnlineClient *c
){
	GPtrArray *list;

	list = g_ptr_array_new();
	if (a != NULL)
		g_ptr_array_add(list, a);
	if (b != NULL)
		g_ptr_array_add(list, b);
	if (c != NULL)
		g_ptr_array_add(list, c);
	return list;
}

/* the health of the foe @id in @room, from the server's snapshot */
static guint
room_foe_health(
	Realm       *realm,
	const gchar *room,
	guint32      id
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) foes = NULL;
	GVariantIter iter;
	guint32 foe;
	const gchar *name;
	gboolean alive;
	guint32 hp;
	gdouble x;
	gdouble y;
	gdouble z;

	snapshot = lf_server_world_describe_room(server_world(realm), room);
	if (snapshot == NULL)
		return 0;
	foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &foe, &name, &alive, &hp, &x, &y, &z))
		if (foe == id)
			return alive ? hp : 0;
	return 0;
}

/* a raid's boss id (the slot 0 of its ids) */
static guint32
boss_id(guint raid)
{
	return 0x20000000u + raid * 64u;
}

/* ------------------------------------------------------------------ */

static void
test_pure(void)
{
	g_autofree gchar *key = NULL;
	g_autofree gchar *none = NULL;
	g_autofree gchar *mount = NULL;
	g_autofree gchar *again = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *coat;
	const gchar *coat_again;
	gdouble health;
	gdouble damage;
	gdouble h2;
	gdouble d2;

	/* a boss gains 90 % health a player, a gate or a town's raiders 70 % */
	lf_server_raids_scale(LF_RAID_KIND_WORLD_BOSS, 1, &health, &damage);
	g_assert_cmpfloat_with_epsilon(health, 1.0, 0.0001);
	g_assert_cmpfloat_with_epsilon(damage, 1.0, 0.0001);
	lf_server_raids_scale(LF_RAID_KIND_WORLD_BOSS, 5, &health, &damage);
	g_assert_cmpfloat_with_epsilon(health, 1.0 + 0.9 * 4.0, 0.0001);
	g_assert_cmpfloat_with_epsilon(damage, 1.0 + 0.1 * 4.0, 0.0001);
	lf_server_raids_scale(LF_RAID_KIND_GATE, 5, &h2, &d2);
	g_assert_cmpfloat_with_epsilon(h2, 1.0 + 0.7 * 4.0, 0.0001);
	g_assert_cmpfloat_with_epsilon(d2, damage, 0.0001);
	lf_server_raids_scale(LF_RAID_KIND_TOWN, 0, &h2, &d2);
	g_assert_cmpfloat_with_epsilon(h2, 1.0, 0.0001);
	/* never past the raid's largest size */
	lf_server_raids_scale(LF_RAID_KIND_WORLD_BOSS, 5000, &h2, &d2);
	lf_server_raids_scale(LF_RAID_KIND_WORLD_BOSS, LF_SERVER_RAIDS_MAX_SIZE, &health, &damage);
	g_assert_cmpfloat_with_epsilon(h2, health, 0.0001);

	/* only a world boss is locked out */
	key = lf_server_raids_lockout_key(LF_RAID_KIND_WORLD_BOSS, 7);
	g_assert_cmpstr(key, ==, "boss:7");
	none = lf_server_raids_lockout_key(LF_RAID_KIND_GATE, 7);
	g_assert_cmpstr(none, ==, "");

	/* the mount is the same for the same boss and region, within a steed's name */
	mount = lf_server_raids_make_mount("Vorgath the Ashen", 3, &coat);
	again = lf_server_raids_make_mount("Vorgath the Ashen", 3, &coat_again);
	g_assert_cmpstr(mount, ==, "Vorgath's Charger");
	g_assert_cmpstr(mount, ==, again);
	g_assert_cmpstr(coat, ==, coat_again);
	g_assert_true(g_strcmp0(coat, "white") == 0 || g_strcmp0(coat, "palomino") == 0 ||
	              g_strcmp0(coat, "black") == 0 || g_strcmp0(coat, "grey") == 0);
	{
		g_autofree gchar *long_mount = NULL;
		g_autofree gchar *name = g_strnfill(100, 'x');

		long_mount = lf_server_raids_make_mount(name, 1, NULL);
		g_assert_cmpuint(g_utf8_strlen(long_mount, -1), <=, LF_STEED_NAME_MAX);
		g_assert_cmpstr(long_mount, ==, "xxxxxxxxxxxxxx's Charger");
	}

	/* the enums have their nicks */
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_RAID_KIND, LF_RAID_KIND_WORLD_BOSS), ==, "world-boss");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_RAID_STATE, LF_RAID_STATE_WON), ==, "won");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_RAID_NOTICE, LF_RAID_NOTICE_LOCKED), ==, "locked");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_RAID_SITE_KIND, LF_RAID_SITE_TOWN), ==, "town");

	/* the sites' text: good, empty, and every kind of bad */
	g_assert_true(lf_server_raids_check_sites(SITES, &error));
	g_assert_no_error(error);
	g_assert_true(lf_server_raids_check_sites("", &error));
	g_assert_true(lf_server_raids_check_sites(NULL, &error));
	g_assert_false(lf_server_raids_check_sites("boss|3|Name|Town|exterior:5,5|0|0|0", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_server_raids_check_sites("boss|3|Name|Town|nowhere|0|0|0|1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_server_raids_check_sites("boss|300|Name|Town|exterior:5,5|0|0|0|1", &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_check_sites("boss|3|Name|Town|exterior:5,5|0|0|0|0", &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_check_sites("boss|3|Name|Town|exterior:5,5|nan|0|0|1", &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_check_sites("boss|3|Name|Town|exterior:5,5|x|0|0|1", &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_check_sites("town|Town|exterior:5,5|0|0|0|101", &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_check_sites("fort|Town|exterior:5,5|0|0|0|1", &error));
	g_clear_error(&error);
	/* a good entry before a bad one does not make the text good */
	g_assert_false(lf_server_raids_check_sites(SITES ";town|T|bad-room|0|0|0|1", &error));
	g_assert_nonnull(strstr(error->message, "bad-room"));
	g_clear_error(&error);
}

static void
test_sites(void)
{
	Realm realm;
	LfServerRaids *raids;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRaid) boss = NULL;
	g_autoptr(GPtrArray) list = NULL;
	guint i;

	if (!realm_setup(&realm, TRUE, ""))
		return;
	raids = raids_of(&realm);
	g_assert_cmpuint(lf_server_raids_get_site_count(raids), ==, 0);
	g_assert_true(lf_server_raids_add_site(raids, LF_RAID_SITE_BOSS, 3, "Wayrest Region", "Wayrest",
	                                       ROOM, 0, 0, 0, 5, &error));
	g_assert_no_error(error);
	g_assert_true(lf_server_raids_add_site(raids, LF_RAID_SITE_TOWN, -1, "", "Wayrest", ROOM, 0, 0, 0,
	                                       5, &error));
	g_assert_cmpuint(lf_server_raids_get_site_count(raids), ==, 2);

	/* the region's timer exists, waiting */
	boss = lf_server_raids_get_boss(raids, 3);
	g_assert_nonnull(boss);
	g_assert_cmpint(boss->state, ==, LF_RAID_STATE_WAITING);
	g_assert_cmpstr(boss->region_name, ==, "Wayrest Region");
	g_assert_cmpuint(boss->level, ==, 5);
	g_assert_cmpuint(boss->next_spawn, >, lf_server_world_get_world_seconds(server_world(&realm)));
	g_assert_null(lf_server_raids_get_boss(raids, 4));

	/* refusals: a taken region or town, a bad room, level, position, name, region */
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_BOSS, 3, "Other", "Elsewhere", ROOM,
	                                        0, 0, 0, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_TOWN, -1, "", "Wayrest", ROOM,
	                                        0, 0, 0, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_BOSS, 4, "R", "T", "not a room", 0,
	                                        0, 0, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_BOSS, 4, "R", "T", ROOM, 0, 0, 0, 0,
	                                        &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_BOSS, 4, "R", "T", ROOM, INFINITY, 0,
	                                        0, 5, &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_BOSS, 4, "R|x", "T", ROOM, 0, 0, 0, 5,
	                                        &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_BOSS, -1, "R", "T", ROOM, 0, 0, 0, 5,
	                                        &error));
	g_clear_error(&error);
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_TOWN, -1, "", "", ROOM, 0, 0, 0, 5,
	                                        &error));
	g_clear_error(&error);
	g_assert_cmpuint(lf_server_raids_get_site_count(raids), ==, 2);

	/* a hand-started raid needs its site and an idle boss */
	g_assert_null(lf_server_raids_stir_boss(raids, 40, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_server_raids_open_gate(raids, "Nowhere", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_server_raids_start_town_raid(raids, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the sites of a full realm: the 256th is the last */
	for (i = 0; i < 254; i++) {
		g_autofree gchar *town = g_strdup_printf("Town %u", i);

		g_assert_true(lf_server_raids_add_site(raids, LF_RAID_SITE_TOWN, -1, "", town, ROOM, 0, 0, 0,
		                                       1, &error));
	}
	g_assert_cmpuint(lf_server_raids_get_site_count(raids), ==, LF_SERVER_RAIDS_MAX_SITES);
	g_assert_false(lf_server_raids_add_site(raids, LF_RAID_SITE_TOWN, -1, "", "One more", ROOM, 0, 0, 0,
	                                        1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the waiting boss is listed */
	list = lf_server_raids_list(raids);
	g_assert_cmpuint(list->len, ==, 1);
	g_assert_cmpint(((LfRaid *)g_ptr_array_index(list, 0))->state, ==, LF_RAID_STATE_WAITING);
	realm_teardown(&realm);

	/* the server refuses to start with a bad sites key */
	{
		g_autoptr(LfServerConfig) config = lf_server_config_new();
		g_autoptr(GError) bad = NULL;

		g_object_set(config, "allow-plaintext", TRUE, "bind", "127.0.0.1", "raids-sites",
		             "boss|x", NULL);
		g_assert_false(lf_server_config_validate(config, &bad));
		g_assert_error(bad, LF_ERROR, LF_ERROR_CONFIG);
		g_assert_nonnull(strstr(bad->message, "raids-sites"));
	}
}

typedef struct {
	LfOnlineClient *client;
	guint64         entity;
} Replicated;

static gboolean
replicated_to(gpointer data)
{
	Replicated *replicated;

	replicated = (Replicated *)data;
	return lf_online_client_get_entity(replicated->client, replicated->entity, NULL, NULL, NULL, NULL,
	                                   NULL);
}

/* a world boss from the announcement to the weekly lockout */
static void
test_boss(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *ha;
	Heard *hb;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(LfRaid) waiting = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	guint id;
	gint64 until;
	guint64 clock;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(a);
	hb = heard_of(b);
	enter(&realm, a, ROOM, 1.0);
	enter(&realm, b, ROOM, 2.0);

	/* a boss stirs: everyone hears it, even somebody in another room */
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	g_assert_nonnull(raid);
	id = raid->id;
	g_assert_cmpint(raid->kind, ==, LF_RAID_KIND_WORLD_BOSS);
	g_assert_cmpint(raid->state, ==, LF_RAID_STATE_ACTIVE);
	g_assert_cmpstr(raid->room, ==, ROOM);
	g_assert_true(wait_heard(&realm, ha->events, "raid:", 1));
	g_assert_true(wait_heard(&realm, hb->events, " has risen near Wayrest in Wayrest Region!", 1));
	wait_standing(&realm, id);
	g_assert_cmpuint(lf_server_raids_get_foe_count(raids, id), ==, 1);
	/* a boss that stands cannot be stirred again */
	g_assert_null(lf_server_raids_stir_boss(raids, 3, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* the boss is a foe of the room with a name of its own */
	{
		LfOnlineEntityKind kind;
		g_autofree gchar *name = NULL;
		guint64 entity;
		Replicated replicated;

		entity = lf_server_raids_get_boss_entity(raids, id);
		replicated.client = a;
		replicated.entity = entity;
		g_assert_true(run_until(&realm, replicated_to, &replicated, 5.0));
		g_assert_true(lf_online_client_get_entity(a, entity, &kind, &name, NULL, NULL, NULL));
		g_assert_cmpint(kind, ==, LF_ONLINE_ENTITY_FOE);
		g_assert_cmpstr(name, ==, raid->name);
	}

	/* both fight it: everybody in range tags it; two players, 90 % more health */
	run_for(&realm, 1.2);
	{
		g_autoptr(LfRaid) now = lf_server_raids_get(raids, id);

		g_assert_cmpuint(now->participants, ==, 2);
	}
	g_assert_cmpuint(room_foe_health(&realm, ROOM, boss_id(id)), ==, 22);
	fighters = fighters_of(a, b, NULL);
	g_assert_true(fight_boss(&realm, id, fighters));
	g_assert_null(lf_server_raids_get(raids, id));

	/* the kill: announced, both paid in gold and renown, counted */
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 1));
	g_assert_true(wait_heard(&realm, hb->events, "paid you", 1));
	g_assert_true(wait_heard(&realm, ha->events, " has fallen!", 1));
	g_assert_cmpuint(gold_grants(ha), ==, 1);
	g_assert_cmpuint(gold_grants(hb), ==, 1);
	g_assert_true(wait_heard(&realm, ha->grants, "0:gold:", 1));
	g_assert_cmpuint(count_containing(ha->grants, "0:gold:350"), ==, 1);
	g_assert_cmpint(lf_server_world_get_renown(server_world(&realm), lf_online_client_get_account(a)), >=,
	                23);
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_WORLD_BOSS, LF_RAID_STATE_WON), ==, 1);

	/* the region waits again; its timer is the interval away */
	waiting = lf_server_raids_get_boss(raids, 3);
	g_assert_cmpint(waiting->state, ==, LF_RAID_STATE_WAITING);
	g_assert_cmpuint(waiting->defeats, ==, 1);
	clock = lf_server_world_get_world_seconds(server_world(&realm));
	g_assert_cmpuint(waiting->next_spawn, >=, clock + 120u * 3600u - 5u);

	/* the weekly lockout */
	until = lf_server_raids_get_lockout_until(raids, lf_online_client_get_account(a),
	                                          LF_RAID_KIND_WORLD_BOSS, 3);
	g_assert_cmpint(until, >, g_get_real_time() / G_USEC_PER_SEC);
	g_assert_cmpint(until, <=, g_get_real_time() / G_USEC_PER_SEC + 7 * 86400);
	g_assert_cmpint(lf_server_raids_get_lockout_until(raids, lf_online_client_get_account(a),
	                                                  LF_RAID_KIND_WORLD_BOSS, 4), ==, 0);
	g_assert_cmpint(lf_server_raids_get_lockout_until(raids, lf_online_client_get_account(a),
	                                                  LF_RAID_KIND_GATE, 3), ==, 0);

	/* the same week's second kill pays nobody: both are told they are locked out */
	g_clear_pointer(&raid, lf_raid_unref);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	id = raid->id;
	wait_standing(&realm, id);
	/* both stand near long enough to tag it (a master's blows fell it fast) */
	run_for(&realm, 1.2);
	g_assert_true(fight_boss(&realm, id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "locked out of", 1));
	g_assert_true(wait_heard(&realm, hb->events, "locked out of", 1));
	run_for(&realm, 0.3);
	g_assert_cmpuint(gold_grants(ha), ==, 1);
	g_assert_cmpuint(gold_grants(hb), ==, 1);
	g_assert_cmpuint(count_containing(ha->events, "paid you"), ==, 1);
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_WORLD_BOSS, LF_RAID_STATE_WON), ==, 2);

	/* a week later the loot is open again */
	lf_server_world_skip_wall_clock(server_world(&realm), 8 * 86400);
	g_assert_cmpint(lf_server_raids_get_lockout_until(raids, lf_online_client_get_account(a),
	                                                  LF_RAID_KIND_WORLD_BOSS, 3), ==, 0);
	g_clear_pointer(&raid, lf_raid_unref);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	id = raid->id;
	wait_standing(&realm, id);
	/* both tag it by standing near first (a master's blows fell it fast) */
	run_for(&realm, 1.2);
	g_assert_true(fight_boss(&realm, id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 2));
	g_assert_true(wait_heard(&realm, hb->events, "paid you", 2));
	g_assert_cmpuint(gold_grants(ha), ==, 2);
	g_assert_cmpuint(gold_grants(hb), ==, 2);
	realm_teardown(&realm);
}

/* who earns the rewards: a bystander far away does not, one who only stood near does */
static void
test_tagging(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfOnlineClient *d;
	Heard *ha;
	Heard *hb;
	Heard *hc;
	Heard *hd;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-tag-range", 20.0, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	c = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Cador");
	d = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Dunstan");
	ha = heard_of(a);
	hb = heard_of(b);
	hc = heard_of(c);
	hd = heard_of(d);
	/* a fights, b stands by the boss, c is in the room far away, d is elsewhere */
	enter(&realm, a, ROOM, 1.0);
	enter(&realm, b, ROOM, 3.0);
	enter(&realm, c, ROOM, 500.0);
	enter(&realm, d, OTHER_ROOM, 1.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);

	/* only b's presence is long enough (1 s of range) while a fights (a
	 * master's blows may fell it in less: b stands there a moment first) */
	run_for(&realm, 1.2);
	fighters = fighters_of(a, NULL, NULL);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 1));
	g_assert_true(wait_heard(&realm, hb->events, "paid you", 1));
	run_for(&realm, 0.5);
	g_assert_cmpuint(gold_grants(ha), ==, 1);
	g_assert_cmpuint(gold_grants(hb), ==, 1);
	/* c was in the room but not in range; d was never there */
	g_assert_cmpuint(gold_grants(hc), ==, 0);
	g_assert_cmpuint(gold_grants(hd), ==, 0);
	g_assert_cmpuint(count_containing(hc->events, "paid you"), ==, 0);
	/* everybody heard of the boss and of its fall, even d and c */
	g_assert_cmpuint(count_containing(hd->events, " has risen"), ==, 1);
	g_assert_cmpuint(count_containing(hd->events, " has fallen!"), ==, 1);
	realm_teardown(&realm);
}

/* a share below the minimum earns nothing without presence */
static void
test_min_share(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *ha;
	Heard *hb;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	guint64 boss;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	/* ten minutes of presence are needed, and a tenth of the damage */
	g_object_set(realm.config, "raids-tag-seconds", 600.0, "raids-min-share", 40u,
	             "raids-health-base", 50u, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(a);
	hb = heard_of(b);
	enter(&realm, a, ROOM, 1.0);
	enter(&realm, b, ROOM, 2.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	boss = lf_server_raids_get_boss_entity(raids, raid->id);

	/* b strikes once, a until it falls: b's share is far below 40 % and it stood near for seconds */
	run_for(&realm, 0.7);
	lf_online_world_request(world_of(b), LF_WORLD_ACTION_ATTACK, boss, NULL, 0);
	run_for(&realm, 0.2);
	fighters = fighters_of(a, NULL, NULL);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 1));
	run_for(&realm, 0.5);
	g_assert_cmpuint(gold_grants(ha), ==, 1);
	g_assert_cmpuint(gold_grants(hb), ==, 0);
	realm_teardown(&realm);
}

static void
on_phase(
	LfServerRaids *raids,
	LfRaid        *raid,
	guint          phase,
	gpointer       user_data
){
	(void)raids;
	(void)raid;
	g_array_append_val((GArray *)user_data, phase);
}

typedef struct {
	Realm     *realm;
	guint      raid;
	guint      count;
	GPtrArray *fighters;
	guint64    last_us;
} Phased;

static gboolean
phase_two_stands(gpointer data)
{
	Phased *phased;
	g_autoptr(LfRaid) raid = NULL;
	guint64 boss;
	gint64 now;
	guint i;

	phased = (Phased *)data;
	raid = lf_server_raids_get(raids_of(phased->realm), phased->raid);
	if (raid == NULL)
		return TRUE;
	/* strike (not to the end: the boss stays alive through the phases we ask) */
	boss = lf_server_raids_get_boss_entity(raids_of(phased->realm), phased->raid);
	now = g_get_monotonic_time();
	if (boss != 0 && (guint64)now - phased->last_us >= 70 * 1000 && raid->health_percent > 20) {
		phased->last_us = (guint64)now;
		for (i = 0; i < phased->fighters->len; i++)
			lf_online_world_request(world_of((LfOnlineClient *)g_ptr_array_index(phased->fighters, i)),
			                        LF_WORLD_ACTION_ATTACK, boss, NULL, 0);
	}
	return raid->phase >= phased->count;
}

/* phases bring a company; the company leaves with the boss's death */
static void
test_phases(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GArray) phases = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	Phased phased;
	guint before;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	/* a third of the boss's health is many master's blows: however many land
	 * in one tick of a loaded realm, the test stops striking within a phase */
	g_object_set(realm.config, "raids-health-base", 600u, "raids-wave-size", 2u, NULL);
	raids = raids_of(&realm);
	phases = g_array_new(FALSE, FALSE, sizeof(guint));
	g_signal_connect(raids, "phase", G_CALLBACK(on_phase), phases);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 1.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	g_assert_cmpuint(lf_server_raids_get_foe_count(raids, raid->id), ==, 1);

	fighters = fighters_of(a, NULL, NULL);
	phased.realm = &realm;
	phased.raid = raid->id;
	phased.count = 2;
	phased.fighters = fighters;
	phased.last_us = 0;
	/* tagged before the blows (the news of the phase goes to the boss's fighters) */
	wait_present(&realm, raid->id, fighters);
	g_assert_true(run_until(&realm, phase_two_stands, &phased, 40.0));
	g_assert_true(wait_heard(&realm, ha->events, "calls for aid!", 1));
	before = lf_server_raids_get_foe_count(raids, raid->id);
	g_assert_cmpuint(before, >=, 3);
	g_assert_cmpuint(phases->len, ==, 1);
	g_assert_cmpuint(g_array_index(phases, guint, 0), ==, 2);
	{
		g_autoptr(LfRaid) now = lf_server_raids_get(raids, raid->id);

		g_assert_cmpuint(now->phase, ==, 2);
		g_assert_cmpuint(now->health_percent, <=, 66);
	}
	/* the company is in the room too */
	{
		g_autoptr(GVariant) snapshot = NULL;
		g_autoptr(GVariant) foes = NULL;

		snapshot = lf_server_world_describe_room(server_world(&realm), ROOM);
		foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
		g_assert_cmpuint(g_variant_n_children(foes), ==, before);
	}

	/* phase three: rages */
	phased.count = 3;
	g_assert_true(run_until(&realm, phase_two_stands, &phased, 40.0));
	g_assert_true(wait_heard(&realm, ha->events, "rages!", 1));
	g_assert_cmpuint(phases->len, ==, 2);

	/* the death of the boss takes its company with it */
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	run_for(&realm, 0.3);
	{
		g_autoptr(GVariant) snapshot = NULL;
		g_autoptr(GVariant) foes = NULL;

		snapshot = lf_server_world_describe_room(server_world(&realm), ROOM);
		foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
		g_assert_cmpuint(g_variant_n_children(foes), ==, 0);
	}
	realm_teardown(&realm);
}

/* more players, more health: the wounded boss keeps its share */
static void
test_scaling(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	guint one;
	guint two;
	guint three;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-health-base", 100u, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	c = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Cador");
	enter(&realm, a, ROOM, 1.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	run_for(&realm, 1.2);
	one = room_foe_health(&realm, ROOM, boss_id(raid->id));
	g_assert_cmpuint(one, ==, 100);

	/* a second and a third come near: the boss grows with them */
	enter(&realm, b, ROOM, 2.0);
	run_for(&realm, 1.2);
	two = room_foe_health(&realm, ROOM, boss_id(raid->id));
	g_assert_cmpuint(two, ==, 190);
	enter(&realm, c, ROOM, 3.0);
	run_for(&realm, 1.2);
	three = room_foe_health(&realm, ROOM, boss_id(raid->id));
	g_assert_cmpuint(three, ==, 280);
	{
		g_autoptr(LfRaid) now = lf_server_raids_get(raids, raid->id);

		g_assert_cmpuint(now->participants, ==, 3);
	}
	realm_teardown(&realm);
}

typedef struct {
	Realm   *realm;
	guint    raid;
} Healed;

static gboolean
boss_full_and_reset(gpointer data)
{
	Healed *healed;
	g_autoptr(LfRaid) raid = NULL;

	healed = (Healed *)data;
	raid = lf_server_raids_get(raids_of(healed->realm), healed->raid);
	return raid != NULL && raid->health_percent == 100 && raid->participants == 1 &&
	       room_foe_health(healed->realm, ROOM, boss_id(healed->raid)) == 12 * 10;
}

/* everyone leaves: the boss heals, grows back small and forgets who hurt it */
static void
test_leash(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	Healed healed;
	guint64 boss;
	guint hurt;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-health-base", 120u, "raids-reset-seconds", 1u, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 1.0);
	enter(&realm, b, ROOM, 2.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	run_for(&realm, 1.2);
	g_assert_cmpuint(room_foe_health(&realm, ROOM, boss_id(raid->id)), ==, 228);
	boss = lf_server_raids_get_boss_entity(raids, raid->id);
	{
		guint i;

		for (i = 0; i < 12 && room_foe_health(&realm, ROOM, boss_id(raid->id)) == 228; i++) {
			lf_online_world_request(world_of(a), LF_WORLD_ACTION_ATTACK, boss, NULL, 0);
			run_for(&realm, 0.08);
		}
	}
	hurt = room_foe_health(&realm, ROOM, boss_id(raid->id));
	g_assert_cmpuint(hurt, <, 228);
	g_assert_true(wait_heard(&realm, ha->events, "damaged:", 1));

	/* both walk off into another room: after the leash the boss heals and is small again */
	enter(&realm, a, OTHER_ROOM, 1.0);
	enter(&realm, b, OTHER_ROOM, 2.0);
	healed.realm = &realm;
	healed.raid = raid->id;
	/* the room sleeps first (empty for two seconds); the raid stands it again at full health when
	 * somebody comes back: the boss's room is not remembered */
	run_for(&realm, 3.0);
	g_assert_false(lf_server_world_is_room_run(server_world(&realm), ROOM));
	enter(&realm, a, ROOM, 1.0);
	wait_standing(&realm, raid->id);
	g_assert_true(run_until(&realm, boss_full_and_reset, &healed, 5.0));
	g_assert_cmpuint(room_foe_health(&realm, ROOM, boss_id(raid->id)), ==, 120);
	/* nobody is remembered but the one who just came back, and the phase is the first again */
	run_for(&realm, 1.2);
	{
		g_autoptr(LfRaid) now = lf_server_raids_get(raids, raid->id);

		g_assert_cmpstr(now->tagged_by, ==, lf_online_client_get_account(a));
		g_assert_cmpuint(now->phase, ==, 1);
		g_assert_cmpuint(now->participants, ==, 1);
	}
	realm_teardown(&realm);
}

typedef struct {
	Realm   *realm;
	guint    raid;
	gboolean in_room;
} Leashed;

static gboolean
reset_in_room(gpointer data)
{
	Leashed *leashed;
	g_autoptr(LfRaid) raid = NULL;

	leashed = (Leashed *)data;
	raid = lf_server_raids_get(raids_of(leashed->realm), leashed->raid);
	return raid != NULL && raid->health_percent == 100 &&
	       room_foe_health(leashed->realm, ROOM, boss_id(leashed->raid)) == 120;
}

/* the room keeps running with somebody in it, but out of range: the leash heals the boss */
static void
test_leash_in_room(void)
{
	Realm realm;
	LfOnlineClient *a;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	Leashed leashed;
	guint64 boss;
	guint i;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-health-base", 120u, "raids-reset-seconds", 1u,
	             "raids-tag-range", 10.0, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	enter(&realm, a, ROOM, 1.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	boss = lf_server_raids_get_boss_entity(raids, raid->id);
	run_for(&realm, 0.8);
	/* until it is hurt (a master's blows may fell it: stop at the first) */
	for (i = 0; i < 10 && room_foe_health(&realm, ROOM, boss_id(raid->id)) == 120; i++) {
		lf_online_world_request(world_of(a), LF_WORLD_ACTION_ATTACK, boss, NULL, 0);
		run_for(&realm, 0.08);
	}
	g_assert_cmpuint(room_foe_health(&realm, ROOM, boss_id(raid->id)), <, 120);
	g_assert_cmpuint(room_foe_health(&realm, ROOM, boss_id(raid->id)), >, 0);

	/* a walks 300 units off but stays in the room: the room runs on, the raid lets go */
	enter(&realm, a, ROOM, 300.0);
	leashed.realm = &realm;
	leashed.raid = raid->id;
	g_assert_true(run_until(&realm, reset_in_room, &leashed, 6.0));
	{
		g_autoptr(LfRaid) now = lf_server_raids_get(raids, raid->id);

		g_assert_cmpstr(now->tagged_by, ==, "");
		g_assert_cmpuint(now->participants, ==, 1);
	}
	realm_teardown(&realm);
}

/* the mount: rolled for the paid, once per account, told to the client */
static void
on_mount(
	LfServerRaids *raids,
	const gchar   *account,
	const gchar   *mount,
	LfRaid        *raid,
	gpointer       user_data
){
	(void)raids;
	(void)raid;
	g_ptr_array_add((GPtrArray *)user_data, g_strdup_printf("%s:%s", account, mount));
}

static void
test_mount(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GPtrArray) mounts = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	g_autofree gchar *account = NULL;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-mount-chance", 1000u, NULL);
	raids = raids_of(&realm);
	mounts = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(raids, "mount", G_CALLBACK(on_mount), mounts);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	account = g_strdup(lf_online_client_get_account(a));
	enter(&realm, a, ROOM, 1.0);
	fighters = fighters_of(a, NULL, NULL);

	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	g_assert_false(lf_server_raids_has_mount(raids, account, 3));
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "mount:", 1));
	g_assert_true(lf_server_raids_has_mount(raids, account, 3));
	g_assert_false(lf_server_raids_has_mount(raids, account, 4));
	g_assert_cmpuint(mounts->len, ==, 1);
	g_assert_nonnull(strstr((const gchar *)g_ptr_array_index(mounts, 0), "'s Charger"));
	/* the event names the mount and its coat */
	{
		guint i;
		gboolean found;

		found = FALSE;
		for (i = 0; i < ha->events->len; i++) {
			const gchar *line;

			line = (const gchar *)g_ptr_array_index(ha->events, i);
			if (g_str_has_prefix(line, "mount:")) {
				found = strstr(line, "'s Charger:") != NULL &&
				        (strstr(line, ":white:") != NULL || strstr(line, ":palomino:") != NULL ||
				         strstr(line, ":black:") != NULL || strstr(line, ":grey:") != NULL);
			}
		}
		g_assert_true(found);
	}

	/* the next week's kill pays the gold again but no second mount */
	lf_server_world_skip_wall_clock(server_world(&realm), 8 * 86400);
	g_clear_pointer(&raid, lf_raid_unref);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	wait_present(&realm, raid->id, fighters);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 2));
	run_for(&realm, 0.3);
	g_assert_cmpuint(mounts->len, ==, 1);
	g_assert_cmpuint(count_prefix(ha->events, "mount:"), ==, 1);
	realm_teardown(&realm);
}

/* timers, lockouts and mounts survive a restart; the section is the world record's */
static void
test_persist(void)
{
	Realm realm;
	LfOnlineClient *a;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(LfRaid) waiting = NULL;
	g_autoptr(LfRaid) after = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) section = NULL;
	LfServerRaids *raids;
	gint64 until;
	guint64 next_spawn;
	guint64 clock;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-mount-chance", 1000u, NULL);
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "wren", "Wren");
	enter(&realm, a, ROOM, 1.0);
	raids = raids_of(&realm);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	fighters = fighters_of(a, NULL, NULL);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	run_for(&realm, 0.3);
	until = lf_server_raids_get_lockout_until(raids, "wren", LF_RAID_KIND_WORLD_BOSS, 3);
	g_assert_cmpint(until, >, 0);
	waiting = lf_server_raids_get_boss(raids, 3);
	next_spawn = waiting->next_spawn;
	clock = lf_server_world_get_world_seconds(server_world(&realm));
	g_assert_cmpuint(next_spawn, >, clock);
	g_assert_true(lf_server_raids_has_mount(raids, "wren", 3));

	/* the server stops and starts again on the same store */
	realm_restart(&realm);
	raids = raids_of(&realm);
	g_assert_cmpint(lf_server_raids_get_lockout_until(raids, "wren", LF_RAID_KIND_WORLD_BOSS, 3), ==,
	                until);
	g_assert_true(lf_server_raids_has_mount(raids, "wren", 3));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_WORLD_BOSS, LF_RAID_STATE_WON), ==, 1);
	after = lf_server_raids_get_boss(raids, 3);
	g_assert_cmpint(after->state, ==, LF_RAID_STATE_WAITING);
	g_assert_cmpuint(after->defeats, ==, 1);
	/* the timer is the clock's of the realm that was running (the clock moved a little) */
	g_assert_cmpuint(after->next_spawn, ==, next_spawn);

	/* the world record holds the section next to the clock */
	record = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_WORLD,
	                                     NULL, &error);
	g_assert_no_error(error);
	section = g_variant_lookup_value(record, LF_SERVER_RAIDS_SECTION, G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(section);
	{
		g_autoptr(GVariant) clock_section = g_variant_lookup_value(record, "clock", G_VARIANT_TYPE_VARDICT);

		g_assert_nonnull(clock_section);
	}

	/* the same player after the restart is still locked out */
	g_clear_pointer(&raid, lf_raid_unref);
	a = realm_join(&realm, LF_ONLINE_MODE_LOGIN, "wren", "Wren");
	enter(&realm, a, ROOM, 1.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	{
		g_autoptr(GPtrArray) wren = fighters_of(a, NULL, NULL);

		g_assert_true(fight_boss(&realm, raid->id, wren));
	}
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "locked out of", 1));
	run_for(&realm, 0.2);
	g_assert_cmpuint(gold_grants(heard_of(a)), ==, 0);
	realm_teardown(&realm);
}

/* a boss that was standing when the realm stopped stands again after the restart */
static void
test_restart_standing(void)
{
	Realm realm;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(LfRaid) after = NULL;
	g_autoptr(GError) error = NULL;
	LfOnlineClient *a;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	raid = lf_server_raids_stir_boss(raids_of(&realm), 3, &error);
	g_assert_no_error(error);
	/* the raids stop with the server: the boss is stored as standing */
	realm_restart(&realm);
	after = lf_server_raids_get_boss(raids_of(&realm), 3);
	g_assert_cmpint(after->state, ==, LF_RAID_STATE_ACTIVE);
	/* the first tick stands it again (nobody is told twice of a boss that never fell) */
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	enter(&realm, a, ROOM, 1.0);
	{
		g_autoptr(GPtrArray) list = NULL;
		gint64 deadline;

		deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
		do {
			run_for(&realm, 0.2);
			g_clear_pointer(&list, g_ptr_array_unref);
			list = lf_server_raids_list(raids_of(&realm));
		} while (list->len == 1 && ((LfRaid *)g_ptr_array_index(list, 0))->id == 0 &&
		         g_get_monotonic_time() < deadline);
		g_assert_cmpuint(list->len, ==, 1);
		g_assert_cmpint(((LfRaid *)g_ptr_array_index(list, 0))->state, ==, LF_RAID_STATE_ACTIVE);
		wait_standing(&realm, ((LfRaid *)g_ptr_array_index(list, 0))->id);
	}
	realm_teardown(&realm);
}

/* sections the server cannot read are refused whole; a record from before has none */
static void
test_state(void)
{
	Realm realm;
	LfServerRaids *raids;
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	LfRaid *boss;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	raids = raids_of(&realm);

	/* a saved state round trips */
	good = g_variant_ref_sink(g_variant_new_parsed(
		"{'next-id': <uint32 7>, "
		"'regions': <[{'region': <int32 3>, 'cycle': <uint32 4>, 'defeats': <uint32 2>, "
		"'state': <byte 0>, 'next-spawn': <uint64 99999999>}, "
		"{'region': <int32 9>, 'cycle': <uint32 1>, 'defeats': <uint32 1>, 'state': <byte 0>, "
		"'next-spawn': <uint64 5>}]>, "
		"'lockouts': <[('wren', 'boss:3', int64 5)]>, "
		"'mounts': <[('wren', '3')]>, "
		"'won': <[uint32 4, 1, 0]>, 'failed': <[uint32 0, 2, 1]>}"));
	g_assert_true(lf_server_raids_restore_state(raids, good, &error));
	g_assert_no_error(error);
	boss = lf_server_raids_get_boss(raids, 3);
	g_assert_cmpuint(boss->defeats, ==, 2);
	g_assert_cmpuint(boss->next_spawn, ==, 99999999u);
	lf_raid_unref(boss);
	g_assert_true(lf_server_raids_has_mount(raids, "wren", 3));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_WORLD_BOSS, LF_RAID_STATE_WON), ==, 4);
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_GATE, LF_RAID_STATE_FAILED), ==, 2);
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_TOWN, LF_RAID_STATE_FAILED), ==, 1);
	/* region 9 has no site yet: it waits in the state and comes back when the site is added */
	g_assert_true(lf_server_raids_add_site(raids, LF_RAID_SITE_BOSS, 9, "Late Region", "Lateburgh", ROOM,
	                                       0, 0, 0, 1, &error));
	boss = lf_server_raids_get_boss(raids, 9);
	g_assert_cmpuint(boss->defeats, ==, 1);
	g_assert_cmpuint(boss->next_spawn, ==, 5u);
	lf_raid_unref(boss);

	/* every kind of bad state leaves everything as it was */
	{
		const gchar *broken[] = {
			"[1, 2]",
			"{'regions': <[{'region': <int32 300>, 'cycle': <uint32 0>, 'defeats': <uint32 0>, "
			"'state': <byte 0>, 'next-spawn': <uint64 0>}]>}",
			"{'regions': <[{'region': <int32 3>, 'cycle': <uint32 0>, 'defeats': <uint32 0>, "
			"'state': <byte 0>, 'next-spawn': <uint64 0>}, {'region': <int32 3>, 'cycle': <uint32 0>, "
			"'defeats': <uint32 0>, 'state': <byte 0>, 'next-spawn': <uint64 0>}]>}",
			"{'regions': <[{'region': <int32 3>, 'cycle': <uint32 0>, 'defeats': <uint32 0>, "
			"'state': <byte 9>, 'next-spawn': <uint64 0>}]>}",
			"{'regions': <[{'region': <int32 3>}]>}",
			"{'lockouts': <[('', 'boss:3', int64 5)]>}",
			"{'lockouts': <[('a', 'k', int64 1), ('a', 'k', int64 2)]>}",
			"{'mounts': <[('wren', 'x')]>}",
			"{'mounts': <[('', '3')]>}",
			"{'won': <[uint32 1, 2]>}",
			"{'failed': <'text'>}",
			"{'next-id': <uint32 4294967295>}"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(broken); i++) {
			g_autoptr(GVariant) value = NULL;

			value = g_variant_parse(NULL, broken[i], NULL, NULL, &error);
			g_assert_no_error(error);
			g_assert_false(lf_server_raids_restore_state(raids, value, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
			/* nothing changed */
			g_assert_true(lf_server_raids_has_mount(raids, "wren", 3));
			g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_WORLD_BOSS,
			                                           LF_RAID_STATE_WON), ==, 4);
		}
	}
	bad = g_variant_ref_sink(g_variant_new_string("nonsense"));
	g_assert_false(lf_server_raids_restore_state(raids, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a world record from before the raids (no section): nothing stored, the defaults */
	g_assert_true(lf_server_raids_restore_state(raids, NULL, &error));
	g_assert_false(lf_server_raids_has_mount(raids, "wren", 3));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_WORLD_BOSS, LF_RAID_STATE_WON), ==, 0);
	realm_teardown(&realm);
}

/* a stored world record of format 3 without the section (written by v0.12 and before) loads */
static void
test_old_world_record(void)
{
	Realm realm;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GVariant) record = NULL;
	guint steps;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v3",
	                        "world-v1-realm.gvariant", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), text,
	                                            NULL, NULL, &error);
	g_assert_no_error(error);
	/* the clock's weather step of U17.1 and the document steps from format 3: the new raids section needs none */
	converted = lf_server_store_convert(LF_SERVER_RECORD_WORLD, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_nonnull(converted);
	g_assert_cmpuint(steps, ==, 1 + (guint)LF_SERVER_STATE_FORMAT - 3);

	/* a server on a store holding that record starts with the raids' defaults and keeps its clock */
	if (!realm_setup(&realm, TRUE, SITES))
		return;
	{
		g_autoptr(LrgMmoStore) raw = NULL;
		g_autoptr(GVariant) normal = NULL;
		GVariantBuilder changes;
		guint64 revision;
		g_autoptr(GBytes) old = NULL;
		g_autoptr(GVariant) loaded = NULL;
		guint64 seconds;

		lf_server_stop(realm.server);
		g_clear_object(&realm.server);
		raw = lrg_mmo_store_new(realm.store, &error);
		g_assert_no_error(error);
		normal = g_variant_get_normal_form(stored);
		revision = 0;
		old = lrg_mmo_store_read(raw, "librefall/world", &revision, NULL);
		g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
		g_variant_builder_add(&changes, "(st@ay)", "librefall/world", revision,
		                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_variant_get_data(normal),
		                                                g_variant_get_size(normal), 1));
		{
			/* the store borrows the batch: hold the only reference here */
			g_autoptr(GVariant) commit_batch = g_variant_ref_sink(g_variant_builder_end(&changes));

			g_assert_true(lrg_mmo_store_commit(raw, commit_batch, &error));
		}
		g_assert_no_error(error);
		g_clear_object(&raw);
		server_start(&realm);
		g_assert_cmpuint(lf_server_raids_get_site_count(raids_of(&realm)), ==, 2);
		g_assert_false(lf_server_raids_has_mount(raids_of(&realm), "wren", 3));
		g_assert_cmpuint(lf_server_raids_get_count(raids_of(&realm), LF_RAID_KIND_WORLD_BOSS,
		                                           LF_RAID_STATE_WON), ==, 0);
		/* the fixture's clock is the realm's: 77 days in */
		seconds = lf_server_world_get_world_seconds(server_world(&realm));
		g_assert_cmpuint(seconds, >=, 77u * 86400u);
		/* and the next save writes the section beside it */
		g_assert_true(lf_server_world_save(server_world(&realm), &error));
		g_assert_no_error(error);
		loaded = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_WORLD,
		                                     NULL, &error);
		g_assert_no_error(error);
		record = g_variant_lookup_value(loaded, LF_SERVER_RAIDS_SECTION, G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(record);
	}
	realm_teardown(&realm);
}

/* gates: a warden, waves on a timer, closed by the warden, collapsing on the realm clock */
static void
test_gate(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(LfRaid) again = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	guint waves_seen;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-gate-wave-seconds", 5u, "raids-gate-waves", 3u,
	             "raids-wave-size", 2u, "raids-health-base", 60u, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 1.0);

	raid = lf_server_raids_open_gate(raids, "Wayrest", &error);
	g_assert_no_error(error);
	g_assert_cmpint(raid->kind, ==, LF_RAID_KIND_GATE);
	g_assert_cmpstr(raid->name, ==, "Oblivion Gate of Wayrest");
	g_assert_cmpuint(raid->waves, ==, 3);
	g_assert_true(wait_heard(&realm, ha->events, "An Oblivion gate has opened near Wayrest!", 1));
	wait_standing(&realm, raid->id);
	/* the warden and the first wave */
	g_assert_cmpuint(lf_server_raids_get_foe_count(raids, raid->id), ==, 3);
	g_assert_cmpuint(raid->ends, >, lf_server_world_get_world_seconds(server_world(&realm)));
	/* a second raid at the same town is refused while the gate stands */
	g_assert_null(lf_server_raids_open_gate(raids, "Wayrest", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_server_raids_start_town_raid(raids, "Wayrest", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* waves come every five seconds until the three are sent (nobody has to fight) */
	waves_seen = 0;
	{
		guint round;

		for (round = 0; round < 6 && waves_seen < 3; round++) {
			lf_server_world_skip_wall_clock(server_world(&realm), 6);
			run_for(&realm, 0.7);
			waves_seen = count_containing(ha->events, "pours out of the gate");
		}
	}
	g_assert_cmpuint(waves_seen, ==, 2);
	{
		g_autoptr(LfRaid) now = lf_server_raids_get(raids, raid->id);

		g_assert_cmpuint(now->wave, ==, 3);
	}
	/* the warden and three waves of two */
	g_assert_cmpuint(lf_server_raids_get_foe_count(raids, raid->id), ==, 1 + 3 * 2);

	/* the warden falls: the gate closes, its Daedra go back through it */
	fighters = fighters_of(a, NULL, NULL);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "is closed: its warden has fallen!", 1));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 1));
	run_for(&realm, 0.3);
	{
		g_autoptr(GVariant) snapshot = NULL;
		g_autoptr(GVariant) foes = NULL;

		snapshot = lf_server_world_describe_room(server_world(&realm), ROOM);
		foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
		g_assert_cmpuint(g_variant_n_children(foes), ==, 0);
	}
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_GATE, LF_RAID_STATE_WON), ==, 1);
	/* gates are not locked: nothing keeps the player from the next one */
	g_assert_cmpint(lf_server_raids_get_lockout_until(raids, lf_online_client_get_account(a),
	                                                  LF_RAID_KIND_GATE, 0), ==, 0);

	/* a gate nobody closes collapses when its life on the realm clock is over */
	again = lf_server_raids_open_gate(raids, "Wayrest", &error);
	g_assert_no_error(error);
	wait_standing(&realm, again->id);
	lf_server_world_set_world_seconds(server_world(&realm),
	                                  lf_server_world_get_world_seconds(server_world(&realm)) +
	                                  169u * 3600u);
	g_assert_true(wait_heard(&realm, ha->events, "collapsed unclosed", 1));
	g_assert_null(lf_server_raids_get(raids, again->id));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_GATE, LF_RAID_STATE_FAILED), ==, 1);
	g_assert_cmpuint(gold_grants(ha), ==, 1);
	realm_teardown(&realm);
}

/* a gate opens on its window of the realm clock, once, by the realm's draw */
static void
test_gate_window(void)
{
	Realm realm;
	g_autoptr(GPtrArray) list = NULL;
	LfServerRaids *raids;
	guint64 clock;
	guint i;
	guint gates;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	/* windows of an hour, every window opens a gate (the town's own window is shut) */
	g_object_set(realm.config, "raids-gate-interval-hours", 1u, "raids-gate-chance", 1000u,
	             "raids-town-chance", 0u, "raids-gate-lifetime-hours", 100u, NULL);
	g_assert_true(lf_server_raids_is_enabled(raids_of(&realm)));
	raids = raids_of(&realm);
	/* the first tick makes the baseline: nothing opens at once */
	run_for(&realm, 1.2);
	list = lf_server_raids_list(raids);
	gates = 0;
	for (i = 0; i < list->len; i++)
		if (((LfRaid *)g_ptr_array_index(list, i))->kind == LF_RAID_KIND_GATE)
			gates++;
	g_assert_cmpuint(gates, ==, 0);

	/* the window passes: a gate opens */
	clock = lf_server_world_get_world_seconds(server_world(&realm));
	lf_server_world_set_world_seconds(server_world(&realm), clock + 3700u);
	run_for(&realm, 1.2);
	g_clear_pointer(&list, g_ptr_array_unref);
	list = lf_server_raids_list(raids);
	gates = 0;
	for (i = 0; i < list->len; i++)
		if (((LfRaid *)g_ptr_array_index(list, i))->kind == LF_RAID_KIND_GATE)
			gates++;
	g_assert_cmpuint(gates, ==, 1);
	/* one gate at a time: the next window does not open a second */
	lf_server_world_set_world_seconds(server_world(&realm), clock + 3700u + 3700u);
	run_for(&realm, 1.2);
	g_clear_pointer(&list, g_ptr_array_unref);
	list = lf_server_raids_list(raids);
	gates = 0;
	for (i = 0; i < list->len; i++)
		if (((LfRaid *)g_ptr_array_index(list, i))->kind == LF_RAID_KIND_GATE)
			gates++;
	g_assert_cmpuint(gates, ==, 1);
	realm_teardown(&realm);
}

/* the chance 0 never opens one */
static void
test_window_chance(void)
{
	Realm realm;
	g_autoptr(GPtrArray) list = NULL;
	guint64 clock;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-gate-interval-hours", 1u, "raids-gate-chance", 0u,
	             "raids-town-interval-hours", 1u, "raids-town-chance", 0u, NULL);
	run_for(&realm, 1.2);
	clock = lf_server_world_get_world_seconds(server_world(&realm));
	lf_server_world_set_world_seconds(server_world(&realm), clock + 10u * 3700u);
	run_for(&realm, 1.2);
	list = lf_server_raids_list(raids_of(&realm));
	/* only the waiting boss is listed */
	g_assert_cmpuint(list->len, ==, 1);
	g_assert_cmpint(((LfRaid *)g_ptr_array_index(list, 0))->state, ==, LF_RAID_STATE_WAITING);
	realm_teardown(&realm);
}

/* a town raid: wave after wave as each is cleared, then the captain */
typedef struct {
	Realm      *realm;
	guint       raid;
	GPtrArray  *fighters;
	guint       waves;
} TownFight;

static gboolean
town_over(gpointer data)
{
	TownFight *fight;
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) foes = NULL;
	g_autoptr(LfRaid) raid = NULL;
	GVariantIter iter;
	guint32 id;
	const gchar *name;
	gboolean alive;
	guint32 hp;
	gdouble x;
	gdouble y;
	gdouble z;
	guint i;

	fight = (TownFight *)data;
	raid = lf_server_raids_get(raids_of(fight->realm), fight->raid);
	if (raid == NULL)
		return TRUE;
	/* strike every living foe of the raid in the room */
	snapshot = lf_server_world_describe_room(server_world(fight->realm), ROOM);
	if (snapshot == NULL)
		return FALSE;
	foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z)) {
		guint64 entity;

		if (!alive)
			continue;
		entity = lf_server_world_get_entity_id(server_world(fight->realm), ROOM, id);
		for (i = 0; i < fight->fighters->len; i++)
			lf_online_world_request(world_of((LfOnlineClient *)g_ptr_array_index(fight->fighters, i)),
			                        LF_WORLD_ACTION_ATTACK, entity, NULL, 0);
		break;
	}
	fight->waves = MAX(fight->waves, raid->wave);
	g_usleep(60 * 1000);
	return FALSE;
}

static void
test_town_raid(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	TownFight fight;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-town-waves", 3u, "raids-wave-size", 2u, "raids-health-base", 6u,
	             NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 1.0);
	raid = lf_server_raids_start_town_raid(raids, "Wayrest", &error);
	g_assert_no_error(error);
	g_assert_cmpint(raid->kind, ==, LF_RAID_KIND_TOWN);
	g_assert_cmpstr(raid->name, ==, "Raid on Wayrest");
	g_assert_true(wait_heard(&realm, ha->events, "Raiders march on Wayrest!", 1));
	/* only the first wave stands: two raiders, no captain yet */
	run_for(&realm, 0.6);
	g_assert_cmpuint(lf_server_raids_get_foe_count(raids, raid->id), ==, 2);
	g_assert_cmpuint(lf_server_raids_get_boss_entity(raids, raid->id), ==, 0);

	fighters = fighters_of(a, NULL, NULL);
	fight.realm = &realm;
	fight.raid = raid->id;
	fight.fighters = fighters;
	fight.waves = 0;
	g_assert_true(run_until(&realm, town_over, &fight, 40.0));
	g_assert_cmpuint(fight.waves, ==, 3);
	g_assert_true(wait_heard(&realm, ha->events, "Wave 2 of 3 of the raiders attacks.", 1));
	g_assert_true(wait_heard(&realm, ha->events, "Wave 3 of 3 of the raiders attacks.", 1));
	g_assert_true(wait_heard(&realm, ha->events, "leads the raiders in person!", 1));
	g_assert_true(wait_heard(&realm, ha->events, "Raid on Wayrest is beaten back!", 1));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 1));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_TOWN, LF_RAID_STATE_WON), ==, 1);
	realm_teardown(&realm);
}

/* a town raid nobody fights is lost when the time is up; the raiders leave */
static void
test_town_limit(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-town-limit-seconds", 30u, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 500.0);
	raid = lf_server_raids_start_town_raid(raids, "Wayrest", &error);
	g_assert_no_error(error);
	run_for(&realm, 1.0);
	g_assert_cmpuint(lf_server_raids_get_foe_count(raids, raid->id), >, 0);
	{
		g_autoptr(LfRaid) live = lf_server_raids_get(raids, raid->id);

		g_assert_nonnull(live);
	}

	/* the limit passes: the town has fallen, the raiders are gone, nothing is paid */
	lf_server_world_skip_wall_clock(server_world(&realm), 40);
	g_assert_true(wait_heard(&realm, ha->events, "Raid on Wayrest was lost", 1));
	g_assert_null(lf_server_raids_get(raids, raid->id));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_TOWN, LF_RAID_STATE_FAILED), ==, 1);
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_TOWN, LF_RAID_STATE_WON), ==, 0);
	run_for(&realm, 0.3);
	{
		g_autoptr(GVariant) snapshot = NULL;
		g_autoptr(GVariant) foes = NULL;

		snapshot = lf_server_world_describe_room(server_world(&realm), ROOM);
		foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
		g_assert_cmpuint(g_variant_n_children(foes), ==, 0);
	}
	g_assert_cmpuint(gold_grants(ha), ==, 0);
	/* the town may be raided again */
	g_clear_pointer(&raid, lf_raid_unref);
	raid = lf_server_raids_start_town_raid(raids, "Wayrest", &error);
	g_assert_no_error(error);
	g_assert_nonnull(raid);
	realm_teardown(&realm);
}

/* /raid: list, status, lockouts; refused when raids are off */
static void
test_commands(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 1.0);

	/* a waiting boss is listed with its timer */
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "list", 0);
	g_assert_true(wait_heard(&realm, ha->events, "Wayrest Region: the next boss stirs in about", 1));
	/* not at a raid */
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "status", 0);
	g_assert_true(wait_heard(&realm, ha->events, "You are not at a raid.", 1));
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "lockouts", 0);
	g_assert_true(wait_heard(&realm, ha->events, "You are not locked out of any raid.", 1));
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "nonsense", 0);
	g_assert_true(wait_heard(&realm, ha->events, "raid: list, status, lockouts, enter, sigil or towns", 1));

	/* a standing boss: list and status name it */
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	run_for(&realm, 1.0);
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "list", 0);
	g_assert_true(wait_heard(&realm, ha->events, " (world boss, level 1, stands):", 1));
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "status", 0);
	g_assert_true(wait_heard(&realm, ha->events, ": phase 1, 1 fighting, the boss at 100%.", 1));

	/* after the kill the player's lockout is listed with its end */
	fighters = fighters_of(a, NULL, NULL);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 1));
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "lockouts", 0);
	g_assert_true(wait_heard(&realm, ha->events, "Locked out of boss:3 until ", 1));
	realm_teardown(&realm);

	/* raids off: the world refuses, nothing stands, the tick does nothing */
	if (!realm_setup(&realm, FALSE, SITES))
		return;
	g_assert_false(lf_server_raids_is_enabled(raids_of(&realm)));
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "list", 0);
	g_assert_true(wait_heard(&realm, ha->events, "this realm has no raids", 1));
	/* even past a boss's timer nothing stirs */
	lf_server_world_set_world_seconds(server_world(&realm),
	                                  lf_server_world_get_world_seconds(server_world(&realm)) +
	                                  200u * 3600u);
	run_for(&realm, 1.5);
	{
		g_autoptr(GPtrArray) list = NULL;

		list = lf_server_raids_list(raids_of(&realm));
		g_assert_cmpuint(list->len, ==, 1);
		g_assert_cmpint(((LfRaid *)g_ptr_array_index(list, 0))->state, ==, LF_RAID_STATE_WAITING);
	}
	realm_teardown(&realm);
}

/* the timer of the world boss: it stirs when its time has come */
static void
test_boss_timer(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) waiting = NULL;
	g_autoptr(LfRaid) standing = NULL;
	LfServerRaids *raids;
	guint64 clock;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	waiting = lf_server_raids_get_boss(raids, 3);
	/* the first timer is at most a quarter of the interval (30 game hours) and at least a minute */
	clock = lf_server_world_get_world_seconds(server_world(&realm));
	g_assert_cmpuint(waiting->next_spawn, >=, clock + 60u);
	g_assert_cmpuint(waiting->next_spawn, <=, clock + 30u * 3600u + 61u);
	run_for(&realm, 1.2);
	{
		g_autoptr(LfRaid) still = lf_server_raids_get_boss(raids, 3);

		g_assert_cmpint(still->state, ==, LF_RAID_STATE_WAITING);
	}
	/* the clock reaches it: the boss stirs on its own and is announced to everyone */
	lf_server_world_set_world_seconds(server_world(&realm), waiting->next_spawn + 5u);
	g_assert_true(wait_heard(&realm, ha->events, " has risen near Wayrest in Wayrest Region!", 1));
	standing = lf_server_raids_get_boss(raids, 3);
	g_assert_cmpint(standing->state, ==, LF_RAID_STATE_ACTIVE);
	g_assert_cmpuint(standing->id, !=, 0);
	realm_teardown(&realm);
}

/* personal loot: the loot function's items are granted with the gold */
static GVariant *
test_loot_func(
	LfRaid      *raid,
	const gchar *account,
	gpointer     user_data
){
	GVariantBuilder items;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) normal = NULL;

	(void)raid;
	(void)account;
	(*(guint *)user_data)++;
	state = g_variant_ref_sink(g_variant_new_parsed("{'value': <int32 450>, 'template': <int32 1>}"));
	normal = g_variant_get_normal_form(state);
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&items, "(syu@ay)", "Bossblade", (guint8)LF_ITEM_TIER_EPIC, 450u,
	                      g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, g_variant_get_data(normal),
	                                              g_variant_get_size(normal), TRUE,
	                                              (GDestroyNotify)g_variant_unref,
	                                              g_variant_ref(normal)));
	return g_variant_builder_end(&items);
}

static void
test_loot(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *ha;
	Heard *hb;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	guint rolls;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	raids = raids_of(&realm);
	rolls = 0;
	lf_server_raids_set_loot_func(raids, test_loot_func, &rolls, NULL);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(a);
	hb = heard_of(b);
	enter(&realm, a, ROOM, 1.0);
	enter(&realm, b, ROOM, 2.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	fighters = fighters_of(a, b, NULL);
	/* both stand in the fight long enough to be tagged, however fast the
	 * blows land (a loaded host: the boss could fall before one is) */
	wait_present(&realm, raid->id, fighters);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 1));
	g_assert_true(wait_heard(&realm, hb->events, "paid you", 1));
	g_assert_true(wait_heard(&realm, ha->grants, ":Bossblade:450", 1));
	g_assert_true(wait_heard(&realm, hb->grants, ":Bossblade:450", 1));
	/* each paid player rolled once, in the order of their share */
	g_assert_cmpuint(rolls, ==, 2);

	/* unrolling the loot function pays gold only again */
	lf_server_raids_set_loot_func(raids, NULL, NULL, NULL);
	g_clear_pointer(&raid, lf_raid_unref);
	lf_server_world_skip_wall_clock(server_world(&realm), 8 * 86400);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	wait_present(&realm, raid->id, fighters);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 2));
	run_for(&realm, 0.3);
	g_assert_cmpuint(count_containing(ha->grants, ":Bossblade:450"), ==, 1);
	realm_teardown(&realm);
}

/* a raid ends when its server stops: nothing paid, the foes leave */
static void
test_clear(void)
{
	Realm realm;
	LfOnlineClient *a;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	guint id;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	enter(&realm, a, ROOM, 1.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	id = raid->id;
	wait_standing(&realm, id);
	g_assert_true(lf_server_world_is_room_run(server_world(&realm), ROOM));
	/* the raid's stored state is the boss standing */
	{
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) regions = NULL;
		guint8 st;
		g_autoptr(GVariant) first = NULL;

		state = lf_server_raids_save_state(raids);
		regions = g_variant_lookup_value(state, "regions", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(regions), ==, 1);
		first = g_variant_get_child_value(regions, 0);
		g_assert_true(g_variant_lookup(first, "state", "y", &st));
		g_assert_cmpuint(st, ==, LF_RAID_STATE_ACTIVE);
	}
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* M19 finish: players away or dead, the town watch, lasting damage    */

typedef struct {
	LfOnlineWorld *world;
} MailWait;

static gboolean
has_letter(gpointer data)
{
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) letters = NULL;

	mailbox = lf_online_world_get_mailbox(((MailWait *)data)->world);
	if (mailbox == NULL)
		return FALSE;
	letters = g_variant_get_child_value(mailbox, 0);
	return g_variant_n_children(letters) > 0;
}

/*
 * A player who tagged the boss and left before the kill: locked out like
 * the others, the gold and the spoils in the mailbox at once, the renown
 * and the mount when the player comes back.
 */
static void
test_offline_reward(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *again;
	Heard *ha;
	Heard *hb;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) mailbox = NULL;
	LfServerRaids *raids;
	MailWait wait;
	guint64 letter;
	guint32 gold;
	gint renown_before;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-mount-chance", 1000u, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "aldric", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "brienne", "Brienne");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 1.0);
	enter(&realm, b, ROOM, 2.0);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	/* both stand in range long enough to earn it, then Brienne leaves the realm */
	run_for(&realm, 1.3);
	renown_before = lf_online_world_get_renown(world_of(b));
	lf_online_client_disconnect(b);
	run_for(&realm, 0.5);
	fighters = fighters_of(a, NULL, NULL);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	g_assert_true(wait_heard(&realm, ha->events, "paid you", 1));

	/* Brienne is paid all the same: locked out, owed the renown, the mount won */
	g_assert_cmpint(lf_server_raids_get_lockout_until(raids, "brienne", LF_RAID_KIND_WORLD_BOSS, 3), >, 0);
	g_assert_cmpint(lf_server_raids_get_owed(raids, "brienne"), ==, 20 + 3 * 1);
	g_assert_true(lf_server_raids_has_mount(raids, "brienne", 3));
	g_assert_true(lf_server_raids_has_mount(raids, "aldric", 3));

	/* what is owed survives a restart (the raids' section v2) */
	realm_restart(&realm);
	raids = raids_of(&realm);
	g_assert_cmpint(lf_server_raids_get_owed(raids, "brienne"), ==, 23);

	/* she comes back: the line, the renown, the mount; the letter holds the gold */
	again = realm_join(&realm, LF_ONLINE_MODE_LOGIN, "brienne", "Brienne");
	hb = heard_of(again);
	g_assert_true(wait_heard(&realm, hb->events, "While you were away", 1));
	g_assert_true(wait_heard(&realm, hb->events, "mount:", 1));
	g_assert_cmpint(lf_server_raids_get_owed(raids, "brienne"), ==, 0);
	g_assert_cmpint(lf_online_world_get_renown(world_of(again)), >=, renown_before + 23);
	g_assert_true(lf_online_world_request(world_of(again), LF_WORLD_ACTION_MAIL_LIST, 0, NULL, 0));
	wait.world = world_of(again);
	g_assert_true(run_until(&realm, has_letter, &wait, 10.0));
	mailbox = lf_online_world_get_mailbox(world_of(again));
	{
		g_autoptr(GVariant) letters = NULL;
		const gchar *from;
		const gchar *subject;
		const gchar *text;
		gint64 sent;
		GVariant *items;

		letters = g_variant_get_child_value(mailbox, 0);
		g_variant_get_child(letters, 0, "(t&s&s&sux@a(tsyu))", &letter, &from, &subject, &text, &gold, &sent,
		                    &items);
		g_variant_unref(items);
		g_assert_cmpstr(from, ==, "The realm");
		g_assert_cmpstr(subject, ==, raid->name);
		g_assert_nonnull(strstr(text, "Your share of the reward"));
		/* a boss's gold: 300 + 40 a level + 5 a player it grew for (two) */
		g_assert_cmpuint(gold, ==, 300 + 40 + 5 * 2);
	}
	g_assert_true(lf_online_world_request(world_of(again), LF_WORLD_ACTION_MAIL_TAKE, letter, NULL, 0));
	g_assert_true(wait_heard(&realm, hb->grants, "0:gold:350", 1));
	/* paid once: nothing is owed any more after another restart */
	realm_restart(&realm);
	g_assert_cmpint(lf_server_raids_get_owed(raids_of(&realm), "brienne"), ==, 0);
	realm_teardown(&realm);
}

typedef struct {
	Realm       *realm;
	const gchar *account;
} Account;

static gboolean
is_dead(gpointer data)
{
	LfServerVitals vitals;

	return lf_server_world_get_vitals(server_world(((Account *)data)->realm), ((Account *)data)->account,
	                                  &vitals) && vitals.dead;
}

/* a player slain by the boss before the kill is paid like the living */
static void
test_dead_reward(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *hb;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GPtrArray) fighters = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	LfServerVitals vitals;
	Account dead;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	/* the boss strikes often, and nobody stands up again during the test */
	g_object_set(realm.config, "foe-attack-interval", 0.3, "respawn-seconds", 600u, "raids-health-base", 60u,
	             "raids-min-share", 0u, "raids-tag-seconds", 0.3, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	hb = heard_of(b);
	g_assert_true(lf_server_world_shape_guest(server_world(&realm), lf_online_client_get_account(a), NULL, 1,
	                                          10000, 10, NULL));
	/* Brienne lasts a blow or two of the boss */
	g_assert_true(lf_server_world_shape_guest(server_world(&realm), lf_online_client_get_account(b), NULL, 1,
	                                          30, 10, NULL));
	/* Brienne stands on the boss's spot, Aldric a little away */
	enter(&realm, b, ROOM, 0.5);
	enter(&realm, a, ROOM, 1.5);
	raid = lf_server_raids_stir_boss(raids, 3, &error);
	g_assert_no_error(error);
	wait_standing(&realm, raid->id);
	/* her blow (when it lands) or her time in range tags the boss before it cuts her down */
	lf_online_world_request(world_of(b), LF_WORLD_ACTION_ATTACK,
	                        lf_server_raids_get_boss_entity(raids, raid->id), NULL, 0);
	dead.realm = &realm;
	dead.account = lf_online_client_get_account(b);
	g_assert_true(run_until(&realm, is_dead, &dead, 10.0));
	fighters = fighters_of(a, NULL, NULL);
	g_assert_true(fight_boss(&realm, raid->id, fighters));
	/* still dead, and paid */
	g_assert_true(lf_server_world_get_vitals(server_world(&realm), dead.account, &vitals));
	g_assert_true(vitals.dead);
	g_assert_true(wait_heard(&realm, hb->events, "paid you", 1));
	g_assert_cmpuint(gold_grants(hb), ==, 1);
	g_assert_cmpint(lf_server_raids_get_lockout_until(raids, dead.account, LF_RAID_KIND_WORLD_BOSS, 3), >, 0);
	realm_teardown(&realm);
}

/* the guards of the town watch replicated to a client */
typedef struct {
	LfOnlineClient *client;
	guint           wanted;
} Guards;

static guint
count_guards(LfOnlineClient *client)
{
	g_autoptr(GArray) ids = NULL;
	guint n;
	guint i;

	ids = lf_online_client_list_entities(client);
	n = 0;
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		guint32 flags;

		if (lf_online_client_get_entity(client, g_array_index(ids, guint64, i), &kind, NULL, NULL, NULL,
		                                &flags) &&
		    kind == LF_ONLINE_ENTITY_FOE && (flags & LF_WORLD_FOE_ALLY) != 0 && (flags & LF_WORLD_FOE_DEAD) == 0)
			n++;
	}
	return n;
}

static gboolean
guards_seen(gpointer data)
{
	return count_guards(((Guards *)data)->client) >= ((Guards *)data)->wanted;
}

/* a guard's entity seen by @client, 0 for none */
static guint64
first_guard(LfOnlineClient *client)
{
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		guint32 flags;

		if (lf_online_client_get_entity(client, g_array_index(ids, guint64, i), &kind, NULL, NULL, NULL,
		                                &flags) &&
		    kind == LF_ONLINE_ENTITY_FOE && (flags & LF_WORLD_FOE_ALLY) != 0)
			return g_array_index(ids, guint64, i);
	}
	return 0;
}

/*
 * The town watch: a town raid calls raids-town-watch guards that stand
 * as allies (flag ally), nobody may strike them, and they fight the
 * raiders: with nobody striking, the raiders fall to them and the next
 * wave comes.
 */
static void
test_watch(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	Guards guards;
	guint64 guard;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	/* fights that end in a few blows: raiders of 2 health, guards of 4 */
	g_object_set(realm.config, "raids-town-watch", 3u, "foe-attack-interval", 0.2, "raids-wave-size", 2u,
	             "foe-aggro-radius", 30.0, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	/* in the room (it runs), out of the raiders' senses but near enough to see the fight */
	enter(&realm, a, ROOM, 45.0);
	raid = lf_server_raids_start_town_raid(raids, "Wayrest", &error);
	g_assert_no_error(error);
	g_assert_true(wait_heard(&realm, ha->events, "The town watch of Wayrest takes up arms: 3 guards.", 1));
	guards.client = a;
	guards.wanted = 3;
	g_assert_true(run_until(&realm, guards_seen, &guards, 5.0));
	/* the guards are not the raid's foes */
	g_assert_cmpuint(lf_server_raids_get_foe_count(raids, raid->id), ==, 2);
	/* and nobody strikes them */
	guard = first_guard(a);
	g_assert_cmpuint(guard, !=, 0);
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_ATTACK, guard, NULL, 0);
	g_assert_true(wait_heard(&realm, ha->events, "that is a guard of the town watch", 1));
	/* the watch beats the first wave alone: the second comes */
	g_assert_true(wait_heard(&realm, ha->events, "Wave 2 of 3 of the raiders attacks.", 1));
	realm_teardown(&realm);
}

typedef struct {
	LfServerRaids *raids;
	const gchar   *town;
} TownWait;

static gboolean
town_whole(gpointer data)
{
	return !lf_server_raids_get_town_damage(((TownWait *)data)->raids, ((TownWait *)data)->town, NULL, NULL);
}

/*
 * A lost town raid leaves its town damaged: its dead (without the
 * realm's game data no building is named), told to every player and
 * kept across a restart; the town mends one loss each
 * raids-repair-hours of the realm clock.  The watch the next raid calls
 * is short of the dead.
 */
static void
test_town_damage(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(LfRaid) next = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	TownWait wait;
	guint wrecked;
	guint dead;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-town-limit-seconds", 30u, "raids-repair-hours", 2u, NULL);
	raids = raids_of(&realm);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 400.0);
	raid = lf_server_raids_start_town_raid(raids, "Wayrest", &error);
	g_assert_no_error(error);
	/* nobody fights: the limit passes and the town is lost */
	run_for(&realm, 0.6);
	lf_server_world_skip_wall_clock(server_world(&realm), 31);
	g_assert_true(wait_heard(&realm, ha->events, "was lost: the raiders have their way.", 1));
	g_assert_true(wait_heard(&realm, ha->events, "Wayrest lies wrecked: 0 buildings burnt", 1));
	g_assert_true(lf_server_raids_get_town_damage(raids, "Wayrest", &wrecked, &dead));
	g_assert_cmpuint(wrecked, ==, 0);
	/* the townspeople: one at least (no building to burn without the game's data) */
	g_assert_cmpuint(dead, ==, 1);
	g_assert_true(wait_heard(&realm, ha->events, "town:" ROOM ":Wayrest||1", 1));
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_RAID, 0, "towns", 0));
	g_assert_true(wait_heard(&realm, ha->events, "Wayrest: 0 buildings wrecked, 1 dead to replace.", 1));

	/* kept across a restart; a newcomer is told */
	realm_restart(&realm);
	raids = raids_of(&realm);
	g_assert_true(lf_server_raids_get_town_damage(raids, "Wayrest", NULL, &dead));
	g_assert_cmpuint(dead, ==, 1);
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	g_assert_true(wait_heard(&realm, ha->events, "town:" ROOM ":Wayrest||1", 1));

	/* the watch of the next raid is one short */
	g_object_set(realm.config, "raids-town-watch", 2u, NULL);
	enter(&realm, a, ROOM, 400.0);
	next = lf_server_raids_start_town_raid(raids, "Wayrest", &error);
	g_assert_no_error(error);
	g_assert_true(wait_heard(&realm, ha->events, "takes up arms: 1 guards (1 still missing since the last raid).", 1));
	lf_server_raids_clear(raids);

	/* two game hours later the dead are replaced: the town is whole again and the players told */
	lf_server_world_set_world_seconds(server_world(&realm),
	                                  lf_server_world_get_world_seconds(server_world(&realm)) + 2u * 3600u + 60u);
	wait.raids = raids;
	wait.town = "Wayrest";
	g_assert_true(run_until(&realm, town_whole, &wait, 10.0));
	g_assert_true(wait_heard(&realm, ha->events, "town:" ROOM ":Wayrest||0", 1));
	realm_teardown(&realm);
}

/*
 * Nobody in the street when the limit passes: the watch meets the
 * raiders alone (M13's strength rule): five guards (15) hold against
 * three raiders, two waves to come and the captain (12); with three on
 * the roll and two still dead from the first raid (3) it does not.
 */
static void
test_watch_alone(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(LfRaid) lost = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	guint dead;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	g_object_set(realm.config, "raids-town-limit-seconds", 30u, "raids-town-watch", 5u, NULL);
	raids = raids_of(&realm);
	/* a player elsewhere hears the news; Wayrest's street is asleep */
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	enter(&realm, a, OTHER_ROOM, 0.0);
	raid = lf_server_raids_start_town_raid(raids, "Wayrest", &error);
	g_assert_no_error(error);
	run_for(&realm, 0.6);
	lf_server_world_skip_wall_clock(server_world(&realm), 31);
	g_assert_true(wait_heard(&realm, ha->events, "The town watch of Wayrest drove the raiders off alone.", 1));
	g_assert_true(wait_heard(&realm, ha->events, "is beaten back!", 1));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_TOWN, LF_RAID_STATE_WON), ==, 1);
	/* the fight cost the watch two of its five */
	g_assert_true(lf_server_raids_get_town_damage(raids, "Wayrest", NULL, &dead));
	g_assert_cmpuint(dead, ==, 2);
	g_assert_cmpuint(gold_grants(ha), ==, 0);

	/* one guard left on the roll cannot hold */
	g_object_set(realm.config, "raids-town-watch", 3u, NULL);
	lost = lf_server_raids_start_town_raid(raids, "Wayrest", &error);
	g_assert_no_error(error);
	run_for(&realm, 0.6);
	lf_server_world_skip_wall_clock(server_world(&realm), 31);
	g_assert_true(wait_heard(&realm, ha->events, "Raid on Wayrest was lost", 1));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_TOWN, LF_RAID_STATE_FAILED), ==, 1);
	realm_teardown(&realm);
}

/* the raids' section v1 (M19's first) converts through its step: towns and owed empty, nothing else lost */
static void
test_raids_v1_record(void)
{
	Realm realm;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	guint steps;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v3", "world-raids-v1.gvariant",
	                        NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), text, NULL, NULL,
	                                            &error);
	g_assert_no_error(error);
	converted = lf_server_store_convert(LF_SERVER_RECORD_WORLD, stored, &steps, &error);
	g_assert_no_error(error);
	/* raids 1 -> 2 (the clock is at 2 already) and the document steps from format 3 */
	g_assert_cmpuint(steps, ==, 1 + (guint)LF_SERVER_STATE_FORMAT - 3);
	{
		g_autoptr(GVariant) sections = NULL;
		g_autoptr(GVariant) versions = NULL;
		g_autoptr(GVariant) raids = NULL;
		g_autoptr(GVariant) towns = NULL;
		g_autoptr(GVariant) owed = NULL;
		g_autoptr(GVariant) lockouts = NULL;
		g_autoptr(GVariant) mounts = NULL;
		guint32 version;

		sections = g_variant_get_child_value(converted, 1);
		versions = g_variant_get_child_value(converted, 2);
		g_assert_true(g_variant_lookup(versions, "raids", "u", &version));
		g_assert_cmpuint(version, ==, 2);
		raids = g_variant_lookup_value(sections, "raids", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(raids);
		towns = g_variant_lookup_value(raids, "towns", G_VARIANT_TYPE("a(saiut)"));
		owed = g_variant_lookup_value(raids, "owed", G_VARIANT_TYPE("a(sia(ss)as)"));
		lockouts = g_variant_lookup_value(raids, "lockouts", G_VARIANT_TYPE("a(ssx)"));
		mounts = g_variant_lookup_value(raids, "mounts", G_VARIANT_TYPE("a(ss)"));
		g_assert_nonnull(towns);
		g_assert_nonnull(owed);
		g_assert_cmpuint(g_variant_n_children(towns), ==, 0);
		g_assert_cmpuint(g_variant_n_children(owed), ==, 0);
		g_assert_cmpuint(g_variant_n_children(lockouts), ==, 1);
		g_assert_cmpuint(g_variant_n_children(mounts), ==, 1);
	}
	/* a v1 section that names towns was never written: the step refuses it, nothing converts */
	{
		g_autofree gchar *broken = NULL;
		g_autoptr(GVariant) bad = NULL;
		g_autoptr(GVariant) none = NULL;
		gchar *at;

		at = strstr(text, "'next-id'");
		g_assert_nonnull(at);
		broken = g_strdup_printf("%.*s'towns': <@a(saiut) []>, %s", (gint)(at - text), text, at);
		bad = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), broken, NULL,
		                                         NULL, &error);
		g_assert_no_error(error);
		none = lf_server_store_convert(LF_SERVER_RECORD_WORLD, bad, NULL, &error);
		g_assert_null(none);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* planted in a real store: the realm keeps the timers, the mount and the counters */
	if (!realm_setup(&realm, TRUE, SITES))
		return;
	{
		g_autoptr(LrgMmoStore) raw = NULL;
		g_autoptr(GVariant) normal = NULL;
		g_autoptr(GBytes) old = NULL;
		GVariantBuilder changes;
		guint64 revision;

		lf_server_stop(realm.server);
		g_clear_object(&realm.server);
		raw = lrg_mmo_store_new(realm.store, &error);
		g_assert_no_error(error);
		normal = g_variant_get_normal_form(stored);
		revision = 0;
		old = lrg_mmo_store_read(raw, "librefall/world", &revision, NULL);
		g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
		g_variant_builder_add(&changes, "(st@ay)", "librefall/world", revision,
		                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_variant_get_data(normal),
		                                                g_variant_get_size(normal), 1));
		{
			/* the store borrows the batch: hold the only reference here */
			g_autoptr(GVariant) commit_batch = g_variant_ref_sink(g_variant_builder_end(&changes));

			g_assert_true(lrg_mmo_store_commit(raw, commit_batch, &error));
		}
		g_assert_no_error(error);
		g_clear_object(&raw);
		server_start(&realm);
	}
	g_assert_true(lf_server_raids_has_mount(raids_of(&realm), "wren", 3));
	g_assert_cmpuint(lf_server_raids_get_count(raids_of(&realm), LF_RAID_KIND_WORLD_BOSS, LF_RAID_STATE_WON), ==, 2);
	g_assert_cmpuint(lf_server_raids_get_count(raids_of(&realm), LF_RAID_KIND_TOWN, LF_RAID_STATE_FAILED), ==, 1);
	{
		g_autoptr(LfRaid) boss = NULL;

		boss = lf_server_raids_get_boss(raids_of(&realm), 3);
		g_assert_nonnull(boss);
		g_assert_cmpuint(boss->defeats, ==, 2);
		g_assert_cmpuint(boss->next_spawn, ==, 7000000);
	}
	g_assert_false(lf_server_raids_get_town_damage(raids_of(&realm), "Wayrest", NULL, NULL));
	realm_teardown(&realm);
}

/* broken towns and owed rewards are refused whole; a good state goes in */
static void
test_state_v2(void)
{
	Realm realm;
	g_autoptr(GError) error = NULL;
	LfServerRaids *raids;
	static const gchar * const broken[] = {
		"{'towns': <@a(saiut) [('', [1], uint32 0, uint64 5)]>}",
		"{'towns': <@a(saiut) [('Wayrest', [1], uint32 0, uint64 0)]>}",
		"{'towns': <@a(saiut) [('Wayrest', @ai [], uint32 1, uint64 9), ('Wayrest', @ai [], uint32 1, uint64 9)]>}",
		"{'towns': <[uint32 1]>}",
		"{'owed': <@a(sia(ss)as) [('', 3, @a(ss) [], @as [])]>}",
		"{'owed': <@a(sia(ss)as) [('wren', -1, @a(ss) [], @as [])]>}",
		"{'owed': <@a(sia(ss)as) [('wren', 3, [('', 'white')], @as [])]>}",
		"{'owed': <@a(sia(ss)as) [('wren', 3, @a(ss) [], @as []), ('wren', 1, @a(ss) [], @as [])]>}",
		NULL
	};
	guint i;

	if (!realm_setup(&realm, TRUE, SITES))
		return;
	raids = raids_of(&realm);
	for (i = 0; broken[i] != NULL; i++) {
		g_autoptr(GVariant) state = NULL;

		state = g_variant_parse(G_VARIANT_TYPE_VARDICT, broken[i], NULL, NULL, &error);
		g_assert_no_error(error);
		g_assert_false(lf_server_raids_restore_state(raids, state, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	{
		g_autoptr(GVariant) state = NULL;
		guint wrecked;
		guint dead;

		state = g_variant_parse(G_VARIANT_TYPE_VARDICT,
			"{'towns': <@a(saiut) [('Wayrest', [65537, 131074], uint32 3, uint64 99999999)]>, "
			"'owed': <@a(sia(ss)as) [('wren', 7, [('Vorgath Charger', 'white')], ['Vorgath'])]>}",
			NULL, NULL, &error);
		g_assert_no_error(error);
		g_assert_true(lf_server_raids_restore_state(raids, state, &error));
		g_assert_no_error(error);
		g_assert_true(lf_server_raids_get_town_damage(raids, "Wayrest", &wrecked, &dead));
		g_assert_cmpuint(wrecked, ==, 2);
		g_assert_cmpuint(dead, ==, 3);
		g_assert_cmpint(lf_server_raids_get_owed(raids, "wren"), ==, 7);
	}
	realm_teardown(&realm);
}

int
main(
	int    argc,
	char **argv
){
	/* the isolated directories hold no GSettings schemas: no proxy lookups */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/server-raids/pure", test_pure);
	g_test_add_func("/server-raids/sites", test_sites);
	g_test_add_func("/server-raids/boss", test_boss);
	g_test_add_func("/server-raids/boss-timer", test_boss_timer);
	g_test_add_func("/server-raids/tagging", test_tagging);
	g_test_add_func("/server-raids/min-share", test_min_share);
	g_test_add_func("/server-raids/phases", test_phases);
	g_test_add_func("/server-raids/scaling", test_scaling);
	g_test_add_func("/server-raids/leash", test_leash);
	g_test_add_func("/server-raids/leash-in-room", test_leash_in_room);
	g_test_add_func("/server-raids/mount", test_mount);
	g_test_add_func("/server-raids/persist", test_persist);
	g_test_add_func("/server-raids/restart-standing", test_restart_standing);
	g_test_add_func("/server-raids/state", test_state);
	g_test_add_func("/server-raids/old-world-record", test_old_world_record);
	g_test_add_func("/server-raids/gate", test_gate);
	g_test_add_func("/server-raids/gate-window", test_gate_window);
	g_test_add_func("/server-raids/window-chance", test_window_chance);
	g_test_add_func("/server-raids/town-raid", test_town_raid);
	g_test_add_func("/server-raids/town-limit", test_town_limit);
	g_test_add_func("/server-raids/commands", test_commands);
	g_test_add_func("/server-raids/loot", test_loot);
	g_test_add_func("/server-raids/clear", test_clear);
	g_test_add_func("/server-raids/offline-reward", test_offline_reward);
	g_test_add_func("/server-raids/dead-reward", test_dead_reward);
	g_test_add_func("/server-raids/watch", test_watch);
	g_test_add_func("/server-raids/town-damage", test_town_damage);
	g_test_add_func("/server-raids/watch-alone", test_watch_alone);
	g_test_add_func("/server-raids/raids-v1-record", test_raids_v1_record);
	g_test_add_func("/server-raids/state-v2", test_state_v2);

	return g_test_run();
}
