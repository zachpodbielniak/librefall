/*
 * test-arena2-online-pvp.c - the PvP match maps against real data
 *                            (M19, U19.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in: uses $LIBREFALL_ARENA2 or the autodetected install; every test
 * skips without data.
 *
 *   - layouts: each map (the arena, capture the flag, resource control,
 *     the Iliac Bay siege) laid out in the hall the clients build from the
 *     real BLOCKS.BSA; every point stands on the hall's walk grid and is
 *     connected to the arrival; the bases are apart;
 *   - smoke: a realm with the real world data (the room source
 *     librefall-server uses with its arena2 key) and four clients plays
 *     one match of each battleground (1v1) and a 2v2 arena: the match's
 *     objectives are the real layout's, a flag is taken and captured, a
 *     well taken, a gate struck, an arena blow lands, then each ends.
 */

#include <librefall.h>
#include "online/lf-pvp-map-private.h"

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#define PASSWORD "correct horse battery staple"

static gchar *arena2 = NULL;

static const gchar *const maps[] = { "arena", "capture-the-flag", "resource-control", "iliac-siege" };

/* ------------------------------------------------------------------ */
/* Layouts                                                            */

static void
test_layouts(void)
{
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	source = lf_server_session_source_new_for_arena2(arena2, &error);
	g_assert_no_error(error);
	session = lf_server_session_source_get_session(source);
	for (i = 0; i < G_N_ELEMENTS(maps); i++) {
		g_autofree gchar *key = NULL;
		LfPvpMapLayout layout;
		LfNavGrid *grid;
		LfWorld *world;
		gdouble arrival[3];
		gfloat from[3];
		gdouble apart;
		guint p;
		guint t;

		lf_pvp_map_layout(session, maps[i], &layout, arrival, &error);
		g_assert_no_error(error);
		g_assert_true(layout.walkable);
		apart = sqrt((layout.spawn[0][0] - layout.spawn[1][0]) * (layout.spawn[0][0] - layout.spawn[1][0]) +
		             (layout.spawn[0][2] - layout.spawn[1][2]) * (layout.spawn[0][2] - layout.spawn[1][2]));
		g_printerr("# %s: %u points, bases %.1f m apart\n", maps[i], layout.n_points, apart);
		g_assert_cmpfloat(apart, >=, 4.0);

		/* the hall again: every point on its floor, connected to the arrival */
		world = lf_session_get_world(session);
		key = g_strdup_printf("pvp:%s:1", maps[i]);
		g_assert_true(lf_world_enter_custom_interior(world, key, &error));
		g_assert_no_error(error);
		grid = lf_nav_grid_ensure_for_world(world, &error);
		g_assert_no_error(error);
		g_assert_nonnull(grid);
		for (t = 0; t < 3; t++)
			from[t] = (gfloat)arrival[t];
		for (p = 0; p < layout.n_points; p++) {
			gfloat at[3];

			for (t = 0; t < 3; t++)
				at[t] = (gfloat)(arrival[t] + layout.points[p].at[t]);
			g_printerr("#   %s %d at %.1f %.1f %.1f\n",
			           lf_enum_to_nick(LF_TYPE_PVP_OBJECTIVE_KIND, (gint)layout.points[p].kind),
			           layout.points[p].team, at[0], at[1], at[2]);
			at[1] += 0.3f;
			g_assert_true(lf_nav_grid_project(grid, at, NULL));
			g_assert_true(lf_nav_grid_is_connected(grid, from, at));
		}
		if (g_strcmp0(maps[i], "arena") == 0)
			g_assert_cmpuint(layout.n_points, ==, 2);
		else if (g_strcmp0(maps[i], "capture-the-flag") == 0)
			g_assert_cmpuint(layout.n_points, ==, 4);
		else
			g_assert_cmpuint(layout.n_points, ==, 5);
		(void)lf_world_exit_interior(world, NULL);
	}
}

/*
 * The gaps unit G5: the points a realm with ARENA2 lays out stand on the
 * hall's real floor in the open: head room over each (no table or shelf
 * over a base, the M21 integration's overhead rule) and its bases
 * apart, on every map.
 */
static void
test_points_open(void)
{
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	source = lf_server_session_source_new_for_arena2(arena2, &error);
	g_assert_no_error(error);
	session = lf_server_session_source_get_session(source);
	for (i = 0; i < G_N_ELEMENTS(maps); i++) {
		g_autofree gchar *key = NULL;
		LfPvpMapLayout layout;
		LfCollisionWorld *collision;
		LfWorld *world;
		gdouble arrival[3];
		guint p;
		guint t;

		g_assert_true(lf_pvp_map_layout(session, maps[i], &layout, arrival, &error));
		g_assert_no_error(error);
		g_assert_true(layout.walkable);
		world = lf_session_get_world(session);
		key = g_strdup_printf("pvp:%s:1", maps[i]);
		g_assert_true(lf_world_enter_custom_interior(world, key, &error));
		g_assert_no_error(error);
		collision = lf_world_get_collision(world);
		g_assert_nonnull(collision);
		for (p = 0; p < layout.n_points + LF_PVP_TEAMS; p++) {
			static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
			LfCollisionHit hit;
			const gdouble *offset;
			gfloat from[3];
			gfloat room;

			offset = p < layout.n_points ? layout.points[p].at : layout.spawn[p - layout.n_points];
			for (t = 0; t < 3; t++)
				from[t] = (gfloat)(arrival[t] + offset[t]);
			from[1] += 0.1f;
			room = lf_collision_world_raycast(collision, from, up, 20.0f, &hit) ? hit.distance : 20.0f;
			g_printerr("# %s point %u: %.1f m of head room\n", maps[i], p, room);
			g_assert_cmpfloat(room, >=, 2.0f);
		}
		(void)lf_world_exit_interior(world, NULL);
	}
}

/* ------------------------------------------------------------------ */
/* The smoke run                                                      */

typedef struct {
	gchar                 *dir;
	LfServer              *server;
	LfServerSessionSource *source;
	GPtrArray             *clients;
} Realm;

typedef gboolean (*Condition) (gpointer data);

static void
realm_iterate(Realm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_iterate((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	lf_server_iterate(realm->server);
}

static gboolean
run_until(
	Realm     *realm,
	Condition  condition,
	gpointer   data
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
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
online(gpointer data)
{
	return lf_online_client_get_state(LF_ONLINE_CLIENT(data)) == LF_ONLINE_STATE_ONLINE;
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
	g_ptr_array_add((GPtrArray *)user_data,
	                g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_PVP_EVENT_KIND, kind), name, text, number));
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
	g_ptr_array_add((GPtrArray *)user_data,
	                g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind), name,
	                                text != NULL ? text : "", number));
}

static GPtrArray *
heard_list(LfOnlineClient *client)
{
	return (GPtrArray *)g_object_get_data(G_OBJECT(client), "heard");
}

static gboolean
heard(
	LfOnlineClient *client,
	const gchar    *part
){
	GPtrArray *list;
	guint i;

	list = heard_list(client);
	for (i = 0; i < list->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(list, i), part) != NULL)
			return TRUE;
	return FALSE;
}

static LfOnlineClient *
join(
	Realm       *realm,
	const gchar *account,
	const gchar *display
){
	LfOnlineClient *client;
	GPtrArray *list;

	client = lf_online_client_new();
	lf_online_client_set_plaintext(client, TRUE);
	list = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(client), "heard", list, (GDestroyNotify)g_ptr_array_unref);
	g_signal_connect(lf_online_pvp_get_for_client(client), "event", G_CALLBACK(on_pvp_event), list);
	g_signal_connect(lf_online_world_get_for_client(client), "event", G_CALLBACK(on_world_event), list);
	g_ptr_array_add(realm->clients, client);
	g_assert_true(lf_online_client_connect(client, "127.0.0.1", lf_server_get_port(realm->server),
	                                       LF_ONLINE_MODE_REGISTER, account, PASSWORD, display, NULL));
	g_assert_true(run_until(realm, online, client));
	return client;
}

static void
move_to(
	Realm          *realm,
	LfOnlineClient *client,
	const gdouble  *at
){
	guint tries;

	for (tries = 0; tries < 10; tries++) {
		gdouble now[3];

		g_assert_true(lf_server_teleport_player(realm->server, lf_online_client_get_account(client), at[0], at[1],
		                                        at[2]));
		lf_online_client_update_position(client, at[0], at[1], at[2], 0.0);
		run_for(realm, 0.1);
		if (lf_server_get_player_position(realm->server, lf_online_client_get_account(client), now) &&
		    fabs(now[0] - at[0]) < 0.25 && fabs(now[2] - at[2]) < 0.25)
			return;
	}
	g_assert_not_reached();
}

/* the objective of @kind (side @team, -1 any) the client's state shows */
static gboolean
objective(
	LfOnlineClient *client,
	guint           kind,
	gint            team,
	gdouble        *at
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	guint8 k;
	guint8 side;
	guint8 value;
	gdouble x;
	gdouble y;
	gdouble z;

	state = lf_online_pvp_get_state(lf_online_pvp_get_for_client(client));
	if (state == NULL)
		return FALSE;
	list = g_variant_get_child_value(state, 12);
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "(yyyddd)", &k, &side, &value, &x, &y, &z)) {
		if (k != kind || (team >= 0 && side != team))
			continue;
		at[0] = x;
		at[1] = y;
		at[2] = z;
		return TRUE;
	}
	return FALSE;
}

static gboolean
in_match(gpointer data)
{
	return lf_online_pvp_get_match_room(lf_online_pvp_get_for_client(LF_ONLINE_CLIENT(data))) != NULL;
}

static gboolean
running(gpointer data)
{
	return lf_online_pvp_get_phase(lf_online_pvp_get_for_client(LF_ONLINE_CLIENT(data))) == LF_PVP_PHASE_RUNNING;
}

static gboolean
no_match(gpointer data)
{
	return lf_online_pvp_get_match_room(lf_online_pvp_get_for_client(LF_ONLINE_CLIENT(data))) == NULL;
}

/*
 * one match of @mode for @n clients: queued, entered at the hall's
 * arrival, running; the first client of side 0 in *@first, of side 1 in
 * *@second
 */
static void
start_match(
	Realm           *realm,
	const gchar     *mode,
	LfOnlineClient **clients,
	guint            n,
	const gdouble   *arrival,
	LfOnlineClient **first,
	LfOnlineClient **second
){
	const gchar *room;
	guint i;

	for (i = 0; i < n; i++)
		g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(clients[i]), LF_PVP_COMMAND_QUEUE, NULL,
		                                    mode, 0));
	run_for(realm, 0.2);
	advance(realm, 1.2);
	for (i = 0; i < n; i++)
		g_assert_true(run_until(realm, in_match, clients[i]));
	room = lf_online_pvp_get_match_room(lf_online_pvp_get_for_client(clients[0]));
	for (i = 0; i < n; i++)
		g_assert_true(lf_online_client_enter(clients[i], room, arrival[0], arrival[1], arrival[2], 0.0));
	run_for(realm, 0.3);
	advance(realm, 11.0);
	g_assert_true(run_until(realm, running, clients[0]));
	*first = NULL;
	*second = NULL;
	for (i = 0; i < n; i++) {
		gint team;

		team = lf_server_pvp_get_match_team(lf_server_get_pvp(realm->server),
		                                    lf_online_client_get_account(clients[i]));
		if (team == 0 && *first == NULL)
			*first = clients[i];
		if (team == 1 && *second == NULL)
			*second = clients[i];
	}
	g_assert_nonnull(*first);
	g_assert_nonnull(*second);
}

/* one side deserts; the match ends and everyone leaves its map */
static void
end_match(
	Realm           *realm,
	LfOnlineClient **clients,
	guint            n,
	LfOnlineClient  *leaver
){
	guint i;

	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(leaver), LF_PVP_COMMAND_LEAVE_MATCH, NULL,
	                                    NULL, 0));
	run_for(realm, 0.2);
	advance(realm, 17.0);
	for (i = 0; i < n; i++)
		g_assert_true(run_until(realm, no_match, clients[i]));
}

static void
test_smoke(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfServerConfig) config = NULL;
	g_autofree gchar *store = NULL;
	LfOnlineClient *clients[4];
	LfOnlineClient *first;
	LfOnlineClient *second;
	Realm realm;
	gdouble arrival[3];
	gdouble at[3];
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	memset(&realm, 0, sizeof(realm));
	realm.dir = g_dir_make_tmp("lf-arena2-pvp-XXXXXX", &error);
	g_assert_no_error(error);
	realm.clients = g_ptr_array_new_with_free_func(g_object_unref);
	store = g_build_filename(realm.dir, "realm.db", NULL);
	config = lf_server_config_new();
	g_object_set(config, "bind", "127.0.0.1", "port", 0u, "store", store, "allow-plaintext", TRUE, "auth-burst",
	             100u, "auth-rate", 100.0, "max-speed", 1000.0, "attack-interval", 0.3, "pvp-enabled", TRUE,
	             "pvp-battleground-size", 1u, "pvp-gate-health", 10u, "pvp-deserter-seconds", 0u,
	             "pvp-enter-seconds", 60u, NULL);
	realm.source = lf_server_session_source_new_for_arena2(arena2, &error);
	g_assert_no_error(error);
	realm.server = lf_server_new(config, &error);
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(realm.server), LF_SERVER_ROOM_SOURCE(realm.source));
	g_assert_true(lf_server_start(realm.server, &error));
	g_assert_no_error(error);
	clients[0] = join(&realm, "ann", "Ann");
	clients[1] = join(&realm, "bors", "Bors");
	clients[2] = join(&realm, "cyra", "Cyra");
	clients[3] = join(&realm, "dina", "Dina");

	/* --- capture the flag: the real flags, taken and captured --- */
	{
		LfPvpMapLayout layout;

		g_assert_true(lf_pvp_map_layout(lf_server_session_source_get_session(realm.source), "capture-the-flag",
		                                &layout, arrival, &error));
	}
	start_match(&realm, "capture-the-flag", clients, 2, arrival, &first, &second);
	g_assert_true(objective(first, LF_PVP_OBJECTIVE_FLAG, 1, at));
	move_to(&realm, first, at);
	advance(&realm, 0.5);
	g_assert_true(heard(first, "flag-taken:1"));
	g_assert_true(objective(first, LF_PVP_OBJECTIVE_FLAG, 0, at));
	move_to(&realm, first, at);
	advance(&realm, 0.5);
	g_assert_true(heard(first, "flag-captured:0"));
	end_match(&realm, clients, 2, second);

	/* --- resource control: a real well taken --- */
	{
		LfPvpMapLayout layout;

		g_assert_true(lf_pvp_map_layout(lf_server_session_source_get_session(realm.source), "resource-control",
		                                &layout, arrival, &error));
	}
	start_match(&realm, "resource-control", clients, 2, arrival, &first, &second);
	g_assert_true(objective(first, LF_PVP_OBJECTIVE_NODE, -1, at));
	move_to(&realm, first, at);
	g_assert_true(objective(first, LF_PVP_OBJECTIVE_BASE, 1, at));
	move_to(&realm, second, at);
	advance(&realm, 6.0);
	g_assert_true(heard(first, "node-taken:0"));
	end_match(&realm, clients, 2, second);

	/* --- the Iliac Bay siege: a real gate struck to pieces --- */
	{
		LfPvpMapLayout layout;

		g_assert_true(lf_pvp_map_layout(lf_server_session_source_get_session(realm.source), "iliac-siege", &layout,
		                                arrival, &error));
	}
	start_match(&realm, "siege", clients, 2, arrival, &first, &second);
	g_assert_true(objective(first, LF_PVP_OBJECTIVE_GATE, 1, at));
	move_to(&realm, first, at);
	advance(&realm, 0.3);
	for (i = 0; i < 40 && !heard(first, "gate-broken"); i++) {
		g_autoptr(GArray) ids = NULL;
		guint j;

		ids = lf_online_client_list_entities(first);
		for (j = 0; j < ids->len; j++) {
			LfOnlineEntityKind kind;
			guint32 flags;
			gdouble there[3];
			guint64 id;

			id = g_array_index(ids, guint64, j);
			if (lf_online_client_get_entity(first, id, &kind, NULL, there, NULL, &flags) &&
			    kind == LF_ONLINE_ENTITY_OBJECT && (flags & 0xffu) == LF_PVP_OBJECTIVE_GATE &&
			    fabs(there[0] - at[0]) < 0.5 && fabs(there[2] - at[2]) < 0.5)
				lf_online_world_request(lf_online_world_get_for_client(first), LF_WORLD_ACTION_ATTACK, id, NULL, 0);
		}
		run_for(&realm, 0.1);
		advance(&realm, 0.4);
	}
	g_assert_true(heard(first, "gate-broken:1"));
	end_match(&realm, clients, 2, second);

	/* --- an arena 2v2: a blow lands in the real hall --- */
	{
		LfPvpMapLayout layout;

		g_assert_true(lf_pvp_map_layout(lf_server_session_source_get_session(realm.source), "arena", &layout,
		                                arrival, &error));
	}
	start_match(&realm, "arena-2v2", clients, 4, arrival, &first, &second);
	g_assert_true(lf_server_get_player_position(realm.server, lf_online_client_get_account(second), at));
	at[0] += 0.5;
	move_to(&realm, first, at);
	for (i = 0; i < 10 && !heard(first, "damaged:"); i++) {
		lf_online_world_request(lf_online_world_get_for_client(first), LF_WORLD_ACTION_ATTACK,
		                        lf_server_get_player_entity_id(realm.server, lf_online_client_get_account(second)),
		                        NULL, 0);
		run_for(&realm, 0.1);
		advance(&realm, 0.4);
	}
	g_assert_true(heard(first, "damaged:"));
	g_printerr("# every match played in its real hall\n");

	for (i = 0; i < realm.clients->len; i++)
		lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm.clients, i));
	run_for(&realm, 0.2);
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	g_clear_object(&realm.source);
	g_ptr_array_unref(realm.clients);
	{
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(realm.dir, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = g_build_filename(realm.dir, name, NULL);

			g_unlink(path);
		}
		g_rmdir(realm.dir);
	}
	g_free(realm.dir);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/online-pvp/layouts", test_layouts);
	g_test_add_func("/arena2/online-pvp/points-open", test_points_open);
	g_test_add_func("/arena2/online-pvp/smoke", test_smoke);
	return g_test_run();
}
