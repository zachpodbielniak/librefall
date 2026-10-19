/*
 * test-arena2-online-content.c - the realm's big content against real
 *                                data: a super dungeon wing planned from
 *                                Daggerfall's own dungeon blocks and
 *                                fought over the wire (M19, U19.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in: uses $LIBREFALL_ARENA2 or the autodetected install; skips
 * without data.  A realm wired exactly as librefall-server wires its
 * `arena2` key (the session source of the server's own ARENA2 as the
 * room source, its item templates and its map) with content-enabled, a
 * guest client on 127.0.0.1 that, standing in the street of the
 * Reliquary's map pixel:
 *
 *   - starts the Drowned Reliquary over the wire (/content start super):
 *     the realm answers run-enter with the wing's room key
 *     "dungeon:X,Y:sd-1-1", its seed and its tag;
 *   - the wing's room opens: the content's source builds it on the
 *     session source's custom dungeon of real blocks (real foes of the
 *     wing's roster, scaled, and the keeper), and the plan passes the
 *     world's checks;
 *   - walks to the keeper and strikes it until it falls; the realm
 *     clears the wing, opens the next and pays the wing's point;
 *   - the realm's map places the wing in a region: the board of that
 *     region is listed (the shared quests' observed kills use it).
 */

#include <librefall.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"

static gchar *arena2 = NULL;

typedef struct {
	LfServer       *server;
	LfOnlineClient *client;
	GPtrArray      *heard;    /* "name|text|number" of the content events */
} Realm;

typedef gboolean (*Condition) (gpointer data);

static void
iterate(Realm *realm)
{
	g_main_context_iteration(NULL, FALSE);
	if (realm->client != NULL)
		lf_online_client_iterate(realm->client);
	lf_server_iterate(realm->server);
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
		iterate(realm);
		g_usleep(1000);
	}
	return TRUE;
}

static gboolean
online(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED || state == LF_ONLINE_STATE_OFFLINE;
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
	if (kind == LF_WORLD_EVENT_CONTENT)
		g_ptr_array_add((GPtrArray *)user_data, g_strdup_printf("%s|%s|%d", name, text, number));
}

/* the text of the last event @name heard, NULL when none */
static gchar *
last_event(
	Realm       *realm,
	const gchar *name
){
	g_autofree gchar *prefix = NULL;
	guint i;

	prefix = g_strconcat(name, "|", NULL);
	for (i = realm->heard->len; i > 0; i--) {
		const gchar *entry;

		entry = (const gchar *)g_ptr_array_index(realm->heard, i - 1);
		if (g_str_has_prefix(entry, prefix)) {
			g_auto(GStrv) parts = g_strsplit(entry, "|", 3);

			return g_strdup(parts[1]);
		}
	}
	return NULL;
}

typedef struct {
	Realm       *realm;
	const gchar *name;
} Waiting;

static gboolean
heard_event(gpointer data)
{
	g_autofree gchar *text = NULL;
	Waiting *waiting;

	waiting = (Waiting *)data;
	text = last_event(waiting->realm, waiting->name);
	return text != NULL;
}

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

static void
test_super_wing(void)
{
	static const guint8 attributes[LF_WORLD_ATTRIBUTES] = { 100, 50, 50, 50, 50, 50, 50, 50 };
	g_autoptr(LfServerConfig) config = NULL;
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) foes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *store = NULL;
	g_autofree gchar *enter = NULL;
	g_autofree gchar *room = NULL;
	g_autofree gchar *tag = NULL;
	LfServerRunInfo info;
	LfSession *session;
	LfContentLedger *ledger;
	const gchar *account;
	GVariantIter iter;
	Waiting waiting;
	Realm realm;
	guint32 keeper;
	guint32 id;
	const gchar *name;
	gboolean alive;
	guint32 hp;
	gdouble x;
	gdouble y;
	gdouble z;
	gdouble kx;
	gdouble ky;
	gdouble kz;
	guint64 entity;
	guint count;
	guint guard;
	gint region;
	gint mx;
	gint my;
	LfOnlineSpaceKind kind;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	memset(&realm, 0, sizeof(realm));
	dir = g_dir_make_tmp("lf-arena2-content-XXXXXX", &error);
	g_assert_no_error(error);
	store = g_build_filename(dir, "realm.db", NULL);
	config = lf_server_config_new();
	g_object_set(config, "bind", "127.0.0.1", "port", 0u, "store", store, "allow-plaintext", TRUE,
	             "realm-name", "Real Content", "max-speed", 1000.0, "attack-interval", 0.05,
	             "foe-attack-interval", 2.0, "content-enabled", TRUE, NULL);

	/* --- the realm, wired as librefall-server wires its arena2 key --- */
	realm.server = lf_server_new(config, &error);
	g_assert_no_error(error);
	source = lf_server_session_source_new_for_arena2(arena2, &error);
	g_assert_no_error(error);
	session = lf_server_session_source_get_session(source);
	lf_server_world_set_room_source(lf_server_get_world(realm.server), LF_SERVER_ROOM_SOURCE(source));
	lf_server_world_set_item_templates(lf_server_get_world(realm.server), lf_session_get_item_templates(session));
	lf_server_world_set_maps(lf_server_get_world(realm.server), lf_world_get_maps(lf_session_get_world(session)));
	g_assert_true(lf_server_start(realm.server, &error));
	g_assert_no_error(error);

	/* --- a guest of level 10 who hits hard --- */
	realm.heard = g_ptr_array_new_with_free_func(g_free);
	realm.client = lf_online_client_new();
	lf_online_client_set_plaintext(realm.client, TRUE);
	g_signal_connect(lf_online_world_get_for_client(realm.client), "event", G_CALLBACK(on_event), realm.heard);
	g_assert_true(lf_online_client_connect(realm.client, "127.0.0.1", lf_server_get_port(realm.server),
	                                       LF_ONLINE_MODE_GUEST, "", "", "Delver", NULL));
	g_assert_true(run_until(&realm, online, realm.client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(realm.client), ==, LF_ONLINE_STATE_ONLINE);
	account = lf_online_client_get_account(realm.client);
	g_assert_true(lf_server_world_shape_guest(lf_server_get_world(realm.server), account, "Knight", 10, 5000, 100,
	                                          attributes));

	/* --- in the street before the Reliquary's location (a player plays in a room) --- */
	{
		const LfSuperDungeonDef *def;
		g_autofree gchar *street = NULL;

		def = lf_content_catalogue_find_super_dungeon(lf_server_content_get_catalogue(
			lf_server_get_content(realm.server)), "drowned-reliquary");
		g_assert_nonnull(def);
		street = g_strdup_printf("exterior:%d,%d", def->map_x, def->map_y);
		g_assert_true(lf_online_client_enter(realm.client, street, 0.0, 0.0, 0.0, 0.0));
		run_for(&realm, 0.3);
		g_assert_cmpstr(lf_server_get_player_room(realm.server, account), ==, street);
	}

	/* --- the run over the wire --- */
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(realm.client), LF_WORLD_ACTION_CONTENT, 0,
	                                      "start super drowned-reliquary", 0));
	waiting.realm = &realm;
	waiting.name = "run-enter";
	if (!run_until(&realm, heard_event, &waiting, 30.0)) {
		guint i;

		for (i = 0; i < realm.heard->len; i++)
			g_printerr("# heard: %s\n", (const gchar *)g_ptr_array_index(realm.heard, i));
		g_assert_not_reached();
	}
	enter = last_event(&realm, "run-enter");
	room = field(enter, "room");
	tag = field(enter, "tag");
	g_printerr("# run-enter: %s\n", enter);
	g_assert_nonnull(room);
	g_assert_true(g_str_has_prefix(room, "dungeon:"));
	g_assert_nonnull(strstr(room, ":sd-"));
	g_assert_true(lf_online_room_key_parse(room, &kind, &mx, &my));
	g_assert_cmpint(kind, ==, LF_ONLINE_SPACE_DUNGEON);

	/* --- the wing's room: real blocks, the roster's foes, the keeper --- */
	g_assert_nonnull(lf_server_open_room(realm.server, room, &error));
	g_assert_no_error(error);
	{
		const gchar *run_id = lf_server_content_find_run(lf_server_get_content(realm.server), account);

		g_assert_nonnull(run_id);
		g_assert_true(lf_server_content_get_run_info(lf_server_get_content(realm.server), run_id, &info));
	}
	g_assert_cmpstr(info.room, ==, room);
	keeper = info.keeper;
	g_assert_cmpuint(keeper, !=, 0);
	snapshot = lf_server_world_describe_room(lf_server_get_world(realm.server), room);
	g_assert_nonnull(snapshot);
	foes = g_variant_lookup_value(snapshot, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	count = 0;
	kx = ky = kz = 0.0;
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z)) {
		count++;
		if (id == keeper) {
			kx = x;
			ky = y;
			kz = z;
			g_printerr("# the keeper: %s, %u health at (%.1f, %.1f, %.1f)\n", name, hp, x, y, z);
		}
	}
	g_printerr("# %s: %u foes in the wing\n", room, count);
	g_assert_cmpuint(count, >, 1);

	/* --- beside the keeper, striking whenever the realm allows --- */
	entity = lf_server_world_get_entity_id(lf_server_get_world(realm.server), room, keeper);
	g_assert_cmpuint(entity, !=, 0);
	g_assert_true(lf_online_client_enter(realm.client, room, kx, ky, kz - 1.0, 0.0));
	run_for(&realm, 0.3);
	for (guard = 0; guard < 6000; guard++) {
		LfServerFoeView view;

		if (!lf_server_world_get_foe(lf_server_get_world(realm.server), room, entity, &view) || !view.alive)
			break;
		lf_online_world_request(lf_online_world_get_for_client(realm.client), LF_WORLD_ACTION_ATTACK, entity, NULL,
		                        0);
		run_for(&realm, 0.06);
	}
	g_printerr("# the keeper fell after %u swings\n", guard);
	g_assert_cmpuint(guard, <, 6000);
	waiting.name = "run-wing-cleared";
	g_assert_true(run_until(&realm, heard_event, &waiting, 10.0));
	{
		const gchar *run_id = lf_server_content_find_run(lf_server_get_content(realm.server), account);

		g_assert_nonnull(run_id);
		g_assert_true(lf_server_content_get_run_info(lf_server_get_content(realm.server), run_id, &info));
	}
	g_assert_cmpuint(info.cleared, ==, 1);
	g_assert_cmpuint(info.wing, ==, 1);
	ledger = lf_server_world_get_ledger(lf_server_get_world(realm.server), account);
	g_assert_nonnull(ledger);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), >=, 1);

	/* --- the realm's map places the wing in a region with a shared board --- */
	region = lf_maps_file_get_region_for_map_pixel(lf_world_get_maps(lf_session_get_world(session)), mx, my);
	g_printerr("# the wing's pixel (%d, %d) is in region %d\n", mx, my, region);
	g_assert_cmpint(region, >=, 0);
	{
		g_autoptr(GPtrArray) board = NULL;

		board = lf_server_content_list_shared_quests(lf_server_get_content(realm.server), region);
		g_printerr("# its shared board: %u quest(s)\n", board->len);
	}

	lf_online_client_disconnect(realm.client);
	g_clear_object(&realm.client);
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	g_ptr_array_unref(realm.heard);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	{
		g_autoptr(GDir) listing = g_dir_open(dir, 0, NULL);
		const gchar *entry;

		while (listing != NULL && (entry = g_dir_read_name(listing)) != NULL) {
			g_autofree gchar *path = g_build_filename(dir, entry, NULL);

			g_unlink(path);
		}
	}
	g_rmdir(dir);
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
	g_test_add_func("/arena2/online-content/super-wing", test_super_wing);
	return g_test_run();
}
