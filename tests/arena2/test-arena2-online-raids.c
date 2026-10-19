/*
 * test-arena2-online-raids.c - world raids on a realm with its own
 *                              Daggerfall data (M19, U19.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in: uses $LIBREFALL_ARENA2 or the autodetected install; skips
 * without data.  A TLS realm on 127.0.0.1 in the process, as
 * librefall-server runs it with an arena2 key (the session source as its
 * room source, the item templates, the raids' world source), and a guest
 * client:
 *
 *   - with no raids-sites the sites come from the world map: a boss site
 *     per region with locations, a town site per city;
 *   - a world boss at its derived site stands on the terrain, is fought
 *     and pays the guest (gold, a real item, the weekly lockout);
 *   - an Oblivion gate at Daggerfall grows its plane from the real
 *     BLOCKS.BSA: the room plans the plane's Daedra, the guest steps in
 *     (/raids enter), the warden stands at the sigil, falls, the sigil is
 *     taken and the gate closes;
 *   - a town raid on Daggerfall left alone is lost and wrecks real
 *     buildings of the city (their keys).
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"
#include "online/lf-server-raids-private.h"

static gchar *arena2 = NULL;

typedef struct {
	gchar                 *dir;
	gchar                 *cert;
	gchar                 *key;
	LfServerConfig        *config;
	LfServer              *server;
	LfServerSessionSource *source;
	LfOnlineClient        *client;
	GPtrArray             *events;
} Realm;

typedef gboolean (*Condition) (Realm *realm, gpointer data);

static void
iterate(Realm *realm)
{
	g_main_context_iteration(NULL, FALSE);
	if (realm->client != NULL)
		lf_online_client_iterate(realm->client);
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
	while (!condition(realm, data)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		iterate(realm);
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
		iterate(realm);
		g_usleep(1000);
	}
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
	g_ptr_array_add(((Realm *)user_data)->events,
	                g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind), name, text,
	                                number));
}

static gboolean
heard(
	Realm   *realm,
	gpointer needle
){
	guint i;

	for (i = 0; i < realm->events->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(realm->events, i), (const gchar *)needle) != NULL)
			return TRUE;
	return FALSE;
}

static gboolean
online(
	Realm   *realm,
	gpointer data
){
	(void)data;
	return lf_online_client_get_state(realm->client) == LF_ONLINE_STATE_ONLINE;
}

static gboolean
realm_setup(Realm *realm)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *store = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-arena2-raids-XXXXXX", &error);
	g_assert_no_error(error);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error))
		return FALSE;
	realm->events = g_ptr_array_new_with_free_func(g_free);
	store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", store, "tls-certificate", realm->cert,
	             "tls-key", realm->key, "realm-name", "Arena Realm", "max-speed", 100000.0,
	             "attack-interval", 0.05, "foe-attack-interval", 30.0, "raids-enabled", TRUE,
	             "raids-health-base", 30u, "raids-health-per-level", 0u, "raids-tag-seconds", 0.5,
	             "raids-town-watch", 0u, "raids-town-limit-seconds", 30u, "raids-plane-blocks", 4u, NULL);
	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	/* as librefall-server with an arena2 key */
	realm->source = lf_server_session_source_new_for_arena2(arena2, &error);
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(realm->server), LF_SERVER_ROOM_SOURCE(realm->source));
	lf_server_world_set_item_templates(lf_server_get_world(realm->server),
	                                   lf_session_get_item_templates(
	                                       lf_server_session_source_get_session(realm->source)));
	lf_server_raids_use_item_templates(lf_server_get_raids(realm->server),
	                                   lf_session_get_item_templates(
	                                       lf_server_session_source_get_session(realm->source)));
	lf_server_raids_set_world_source(lf_server_get_raids(realm->server), realm->source);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);

	realm->client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(realm->client, realm->cert, &error));
	g_signal_connect(lf_online_world_get_for_client(realm->client), "event", G_CALLBACK(on_event), realm);
	g_assert_true(lf_online_client_connect(realm->client, "localhost", lf_server_get_port(realm->server),
	                                       LF_ONLINE_MODE_GUEST, "", "", "Tester", NULL));
	g_assert_true(run_until(realm, online, NULL, 30.0));
	return TRUE;
}

static void
realm_teardown(Realm *realm)
{
	if (realm->client != NULL)
		lf_online_client_disconnect(realm->client);
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_clear_object(&realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&realm->client);
	g_clear_object(&realm->source);
	g_clear_object(&realm->config);
	g_clear_pointer(&realm->events, g_ptr_array_unref);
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
}

/* strikes the raid's boss until @needle is heard or the raid is over */
typedef struct {
	guint        raid;
	const gchar *needle;
} Strike;

static gboolean
struck_down(
	Realm   *realm,
	gpointer data
){
	static gint64 last;
	Strike *strike;
	g_autoptr(LfRaid) raid = NULL;
	guint64 boss;
	gint64 now;

	strike = (Strike *)data;
	if (strike->needle != NULL && heard(realm, (gpointer)strike->needle))
		return TRUE;
	raid = lf_server_raids_get(lf_server_get_raids(realm->server), strike->raid);
	if (raid == NULL)
		return TRUE;
	boss = lf_server_raids_get_boss_entity(lf_server_get_raids(realm->server), strike->raid);
	now = g_get_monotonic_time();
	if (boss != 0 && now - last > 60 * 1000) {
		LfServerFoeView view;
		guint32 id;

		last = now;
		/* stand at the boss (the realm moves foes; the guest follows) */
		id = 0x20000000u + strike->raid * 64u;
		if (lf_server_world_find_foe(lf_server_get_world(realm->server),
		                             lf_server_get_player_room(realm->server,
		                                                       lf_online_client_get_account(realm->client)),
		                             id, &view))
			lf_online_client_update_position(realm->client, view.pos[0] + 0.5, view.pos[1], view.pos[2], 0.0);
		lf_online_world_request(lf_online_world_get_for_client(realm->client), LF_WORLD_ACTION_ATTACK, boss, NULL,
		                        0);
	}
	return FALSE;
}

static void
test_raids_on_real_data(void)
{
	Realm realm;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(LfRaid) boss = NULL;
	g_autoptr(LfRaid) gate = NULL;
	g_autoptr(LfRaid) town = NULL;
	g_autoptr(GVariant) plan = NULL;
	LfServerRaids *raids;
	LfOnlineWorld *world;
	Strike strike;
	guint sites;
	guint bosses;
	guint wrecked;
	guint dead;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	if (!realm_setup(&realm)) {
		g_test_skip("built without GnuTLS");
		return;
	}
	raids = lf_server_get_raids(realm.server);
	world = lf_online_world_get_for_client(realm.client);

	/* --- the sites from the world map --- */
	sites = lf_server_raids_get_site_count(raids);
	list = lf_server_raids_list(raids);
	bosses = list->len;
	g_printerr("# %u sites from the world map, %u of them bosses\n", sites, bosses);
	g_assert_cmpuint(bosses, >=, 30);
	g_assert_cmpuint(sites, >, bosses + 20);
	g_assert_cmpuint(sites, <=, LF_SERVER_RAIDS_MAX_SITES);

	/* --- a world boss at its site, on the ground --- */
	boss = lf_server_raids_stir_boss(raids, ((LfRaid *)g_ptr_array_index(list, 0))->region, &error);
	g_assert_no_error(error);
	g_printerr("# %s at %s near %s in %s, %.1f %.1f %.1f\n", boss->name, boss->room, boss->town, boss->region_name,
	           boss->position[0], boss->position[1], boss->position[2]);
	g_assert_true(g_str_has_prefix(boss->room, "exterior:"));
	g_assert_true(lf_online_client_enter(realm.client, boss->room, boss->position[0] + 2.0, boss->position[1],
	                                     boss->position[2], 0.0));
	run_for(&realm, 0.5);
	strike.raid = boss->id;
	strike.needle = " has fallen!";
	g_assert_true(run_until(&realm, struck_down, &strike, 60.0));
	g_assert_true(run_until(&realm, heard, (gpointer)"paid you", 10.0));
	g_assert_cmpint(lf_server_raids_get_lockout_until(raids, lf_online_client_get_account(realm.client),
	                                                  LF_RAID_KIND_WORLD_BOSS, boss->region), >, 0);

	/* --- an Oblivion gate at Daggerfall, in its plane --- */
	gate = lf_server_raids_open_gate(raids, "Daggerfall", &error);
	g_assert_no_error(error);
	g_assert_nonnull(gate);
	g_printerr("# %s at %s, plane %s\n", gate->name, gate->room, gate->plane_room);
	g_assert_true(g_str_has_prefix(gate->plane_room, "dungeon:"));
	plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(realm.source), gate->plane_room, &error);
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) foes = NULL;

		foes = g_variant_lookup_value(plan, "foes", G_VARIANT_TYPE("aa{sv}"));
		g_printerr("# the plane plans %u Daedra\n", foes != NULL ? (guint)g_variant_n_children(foes) : 0u);
		g_assert_nonnull(foes);
		g_assert_cmpuint(g_variant_n_children(foes), >, 0);
	}
	g_assert_true(lf_online_client_enter(realm.client, gate->room, gate->position[0], gate->position[1],
	                                     gate->position[2], 0.0));
	run_for(&realm, 0.5);
	g_assert_true(lf_online_world_request(world, LF_WORLD_ACTION_RAID, 0, "enter", 0));
	g_assert_true(run_until(&realm, heard, (gpointer)"plane:", 10.0));
	{
		gdouble sigil[3];

		g_assert_true(lf_online_world_get_sigil(world, gate->plane_room, sigil));
		g_printerr("# the sigil stands at %.1f %.1f %.1f\n", sigil[0], sigil[1], sigil[2]);
		g_assert_true(lf_online_client_enter(realm.client, gate->plane_room, sigil[0], sigil[1] - 1.0, sigil[2],
		                                     0.0));
		run_for(&realm, 0.5);
		strike.raid = gate->id;
		strike.needle = "the sigil stone is unguarded";
		g_assert_true(run_until(&realm, struck_down, &strike, 60.0));
		lf_online_client_update_position(realm.client, sigil[0], sigil[1] - 1.0, sigil[2], 0.0);
		run_for(&realm, 0.3);
	}
	/* the take: asked again each second (the position the realm holds may lag a tick) */
	for (i = 0; i < 10 && !heard(&realm, (gpointer)"its sigil stone is taken!"); i++) {
		g_assert_true(lf_online_world_request(world, LF_WORLD_ACTION_RAID, 0, "sigil", 0));
		run_for(&realm, 1.0);
	}
	if (!heard(&realm, (gpointer)"its sigil stone is taken!")) {
		for (i = 0; i < realm.events->len; i++)
			g_printerr("# heard %s\n", (const gchar *)g_ptr_array_index(realm.events, i));
		g_assert_not_reached();
	}
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_GATE, LF_RAID_STATE_WON), ==, 1);

	/* --- a town raid on Daggerfall nobody fights: lost, real buildings wrecked --- */
	g_assert_true(lf_online_client_enter(realm.client, boss->room, 0.0, 0.0, 0.0, 0.0));
	town = lf_server_raids_start_town_raid(raids, "Daggerfall", &error);
	g_assert_no_error(error);
	run_for(&realm, 0.6);
	lf_server_world_skip_wall_clock(lf_server_get_world(realm.server), 31);
	g_assert_true(run_until(&realm, heard, (gpointer)"Daggerfall lies wrecked", 10.0));
	g_assert_true(lf_server_raids_get_town_damage(raids, "Daggerfall", &wrecked, &dead));
	g_printerr("# Daggerfall: %u buildings wrecked, %u dead\n", wrecked, dead);
	g_assert_cmpuint(wrecked, >, 0);
	g_assert_cmpuint(dead, >=, wrecked);
	for (i = 0; i < realm.events->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(realm.events, i), "town:"))
			g_printerr("# %s\n", (const gchar *)g_ptr_array_index(realm.events, i));
	realm_teardown(&realm);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	/* the isolated data dirs hold no GSettings schemas: no proxy resolver */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/online-raids/real-data", test_raids_on_real_data);
	return g_test_run();
}
