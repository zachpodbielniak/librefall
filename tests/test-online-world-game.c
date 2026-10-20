/*
 * test-online-world-game.c - the game's side of the shared world and the
 *                            session room source (M17, U17.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic ARENA2 of the session fixture with the M3 data
 * (MONSTER.BSA, the item templates), a new game in its dungeon, a TLS
 * realm on 127.0.0.1 in the same process whose room of the session's
 * space is planned by the test, and the session's client:
 *
 *   - the session source reads a headless session's space as a plan the
 *     server accepts; exteriors are empty; bad keys refused;
 *   - the realm clock becomes the session's world time; the day's
 *     climate weathers are the realm's (rolled on the server);
 *   - the realm's chest is a remote pile in the loot window: taking is a
 *     request, the grant brings the item, the save never holds it;
 *   - in the server-run room the session defers: its own enemies leave,
 *     a puppet stands where the server's foe is, the player's blow on it
 *     is cancelled locally and lands on the server's foe;
 *   - a granted item (a real item state) joins the player's inventory;
 *   - online, the session's rest is denied and the server rests instead;
 *   - the session's character imported into the realm character;
 *   - the slash commands are registered and answer offline;
 *   - online, a fast journey waits for the realm and then runs in the
 *     session without moving the realm's clock; offline it is classic;
 *   - /cloud save and /cloud load: a whole save goes up and comes back
 *     as a new local slot that loads, never over an existing one;
 *   - world raids (M19): in an exterior a raid's foes make the session
 *     defer with puppets, the news and /raids answers become lines, a blow
 *     on the boss's puppet hurts the server's boss, the mount event adds
 *     a steed (or says steeds are off).
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "online/lf-world-game-private.h"
#include "online/lf-server-world-private.h"
#include "online/lf-server-multibox-private.h"

#define PASSWORD "correct horse battery staple"

typedef struct {
	LfTsWorld           world;
	LfSession          *session;
	gchar              *dir;
	gchar              *cert;
	gchar              *key;
	gchar              *room;
	LfServerConfig     *config;
	LfServer           *server;
	LfServerPlanSource *plans;
	LfOnlineClient     *client;
	LfWorldGame        *game;
	GPtrArray          *events;
	gboolean            skipped;
} Fx;

typedef gboolean (*Condition) (Fx *f);

static void
fx_iterate(Fx *f)
{
	g_main_context_iteration(NULL, FALSE);
	if (f->client != NULL)
		lf_online_client_iterate(f->client);
	lf_server_iterate(f->server);
	if (f->game != NULL)
		lf_world_game_update(f->game, f->session);
}

static gboolean
run_until(
	Fx        *f,
	Condition  condition
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
	while (!condition(f)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		fx_iterate(f);
		g_usleep(1000);
	}
	return TRUE;
}

static void
run_for(
	Fx      *f,
	gdouble  seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		fx_iterate(f);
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
	g_ptr_array_add(((Fx *)user_data)->events,
	                g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind),
	                                name, text, number));
}

static gboolean
heard(
	Fx          *f,
	const gchar *prefix
){
	guint i;

	for (i = 0; i < f->events->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(f->events, i), prefix))
			return TRUE;
	return FALSE;
}

/* a real item of the session (the first the new game gave) */
static GVariant *
real_item(
	Fx      *f,
	gchar  **name,
	guint32 *value
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) normal = NULL;
	LfItemCollection *items;
	LfItem *item;

	items = lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)));
	g_assert_cmpuint(lf_item_collection_get_count(items), >, 0);
	item = lf_item_collection_get_item(items, 0);
	*name = lf_item_get_name(item);
	*value = (guint32)MAX(lf_item_get_value(item), 0);
	state = lf_item_save_state(item);
	normal = g_variant_get_normal_form(state);
	return g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, g_variant_get_data(normal),
	                               g_variant_get_size(normal), TRUE,
	                               (GDestroyNotify)g_variant_unref, g_variant_ref(normal));
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *store = NULL;
	g_autofree gchar *item_name = NULL;
	g_autoptr(GVariant) foes = NULL;
	GVariantBuilder items;
	GVariantDict plan;
	gfloat feet[3];
	guint32 value;
	gchar *text;
	gboolean outside;

	outside = g_strcmp0((const gchar *)data, "outside") == 0;
	memset(f, 0, sizeof(*f));
	f->dir = g_dir_make_tmp("lf-world-game-XXXXXX", &error);
	g_assert_no_error(error);
	f->cert = g_build_filename(f->dir, "cert.pem", NULL);
	f->key = g_build_filename(f->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, f->cert, f->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		f->skipped = TRUE;
		return;
	}
	f->events = g_ptr_array_new_with_free_func(g_free);

	/* the game: a new game in the fixture's dungeon */
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	/* the journey test starts outside, where the travel map works */
	if (outside)
		g_object_set(f->world.config, "start-in-dungeon", FALSE, "start-tutorial", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->room = lf_online_room_key_for_world(lf_session_get_world(f->session));
	g_assert_nonnull(f->room);
	lf_session_get_player_position(f->session, feet);

	/* the realm runs that room: a foe of mobile 0 beside the player, a chest */
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	{
		GVariant *state;

		state = real_item(f, &item_name, &value);
		g_variant_builder_add(&items, "(syu@ay)", item_name, (guint8)0, value, state);
	}
	g_variant_dict_init(&plan, NULL);
	text = g_strdup_printf("[{'id': <uint32 7001>, 'name': <'Ghoul'>, 'mobile': <0>, "
	                       "'level': <uint32 2>, 'health': <uint32 500>, 'damage-min': <uint32 1>, "
	                       "'damage-max': <uint32 1>, 'speed': <0.0>, 'x': <%f>, 'y': <%f>, "
	                       "'z': <%f>}]", (gdouble)feet[0] + 1.0, (gdouble)feet[1],
	                       (gdouble)feet[2]);
	foes = g_variant_parse(G_VARIANT_TYPE("aa{sv}"), text, NULL, NULL, &error);
	g_free(text);
	g_assert_no_error(error);
	/* g_variant_parse() gives a full reference: the dict takes its own */
	g_variant_dict_insert_value(&plan, "foes", foes);
	{
		GVariantBuilder containers;
		GVariantDict chest;

		g_variant_dict_init(&chest, NULL);
		g_variant_dict_insert(&chest, "id", "u", 7002u);
		g_variant_dict_insert(&chest, "name", "s", "Chest");
		g_variant_dict_insert(&chest, "x", "d", (gdouble)feet[0]);
		g_variant_dict_insert(&chest, "y", "d", (gdouble)feet[1]);
		g_variant_dict_insert(&chest, "z", "d", (gdouble)feet[2] + 1.0);
		g_variant_dict_insert_value(&chest, "items", g_variant_builder_end(&items));
		g_variant_builder_init(&containers, G_VARIANT_TYPE("aa{sv}"));
		g_variant_builder_add_value(&containers, g_variant_dict_end(&chest));
		g_variant_dict_insert_value(&plan, "containers", g_variant_builder_end(&containers));
	}
	f->plans = lf_server_plan_source_new();
	if (outside) {
		/* the overworld is each game's own: no plan for it */
		g_variant_unref(g_variant_ref_sink(g_variant_dict_end(&plan)));
		lf_entity_set_gold(LF_ENTITY(lf_session_get_player(f->session)), 100);
	} else {
		g_assert_true(lf_server_plan_source_set_plan(f->plans, f->room, g_variant_dict_end(&plan),
		                                             &error));
		g_assert_no_error(error);
	}

	store = g_build_filename(f->dir, "realm.db", NULL);
	f->config = lf_server_config_new();
	g_object_set(f->config, "bind", "127.0.0.1", "port", 0u, "store", store, "tls-certificate",
	             f->cert, "tls-key", f->key, "auth-burst", 50u, "auth-rate", 50.0,
	             "max-speed", 1000.0, "attack-interval", 0.05, "foe-aggro-radius", 0.0,
	             "rest-heal-rate", 100.0, NULL);
	f->server = lf_server_new(f->config, &error);
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(f->server), LF_SERVER_ROOM_SOURCE(f->plans));
	lf_server_world_set_item_templates(lf_server_get_world(f->server),
	                                   lf_session_get_item_templates(f->session));
	g_assert_true(lf_server_start(f->server, &error));
	g_assert_no_error(error);

	f->client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(f->client, f->cert, &error));
	g_signal_connect(lf_online_world_get_for_client(f->client), "event", G_CALLBACK(on_event), f);
	g_assert_true(lf_online_client_connect(f->client, "localhost", lf_server_get_port(f->server),
	                                       LF_ONLINE_MODE_REGISTER, "brienne", PASSWORD, "Brienne",
	                                       NULL));
	f->game = lf_world_game_new(f->client);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_pointer(&f->game, lf_world_game_free);
	if (f->client != NULL)
		lf_online_client_disconnect(f->client);
	if (f->server != NULL) {
		lf_server_stop(f->server);
		g_clear_object(&f->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&f->client);
	g_clear_object(&f->config);
	g_clear_object(&f->plans);
	g_clear_object(&f->session);
	if (!f->skipped)
		lf_ts_world_teardown(&f->world);
	g_clear_pointer(&f->events, g_ptr_array_unref);
	if (f->dir != NULL) {
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(f->dir, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = g_build_filename(f->dir, name, NULL);

			g_unlink(path);
		}
		g_rmdir(f->dir);
	}
	g_free(f->dir);
	g_free(f->cert);
	g_free(f->key);
	g_free(f->room);
}

static gboolean
online(Fx *f)
{
	return lf_online_client_get_state(f->client) == LF_ONLINE_STATE_ONLINE &&
	       lf_online_world_has_clock(lf_online_world_get_for_client(f->client));
}

static gboolean
deferring(Fx *f)
{
	return lf_world_game_is_deferring(f->game);
}

/* the player arrives in the room of the session's space */
static void
arrive(Fx *f)
{
	gfloat feet[3];

	g_assert_true(run_until(f, online));
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_online_client_enter(f->client, f->room, feet[0], feet[1], feet[2], 0.0));
	g_assert_true(run_until(f, deferring));
}

/* ------------------------------------------------------------------ */

static void
test_session_source(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(GVariant) plan = NULL;
	g_autoptr(GVariant) exterior = NULL;
	g_autoptr(GVariant) foes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *key = NULL;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	/* the new game's space read back as a plan the server accepts */
	plan = lf_server_session_source_plan_session(f->session);
	g_assert_true(lf_server_world_check_plan(plan, &error));
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) spawn = g_variant_lookup_value(plan, "spawn", G_VARIANT_TYPE("(ddd)"));

		g_assert_nonnull(spawn);
	}
	foes = g_variant_lookup_value(plan, "foes", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(foes);
	g_assert_cmpuint(g_variant_n_children(foes), ==,
	                 lf_entity_manager_get_alive_count(lf_session_get_entities(f->session)));

	/* a source on the session: the dungeon by its key, an exterior empty, bad keys */
	source = lf_server_session_source_new(f->session);
	g_assert_true(lf_server_session_source_get_session(source) == f->session);
	key = g_strdup_printf("dungeon:%d,%d", LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);
	g_clear_pointer(&plan, g_variant_unref);
	plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), key, &error);
	g_assert_no_error(error);
	g_assert_nonnull(plan);
	g_assert_true(lf_server_world_check_plan(plan, NULL));
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_DUNGEON);
	/* G1: an exterior is the realm's: its ground grid, its climate and town area, no foes of its own */
	{
		g_autofree gchar *town = g_strdup_printf("exterior:%d,%d", LF_TS_TOWN_X, LF_TS_TOWN_Y);
		g_autoptr(GVariant) heights = NULL;
		g_autoptr(GVariant) outside = NULL;
		g_autoptr(GVariant) none = NULL;
		g_autoptr(GVariant) description = NULL;
		g_autoptr(GVariant) spots = NULL;
		gdouble rect[4];
		gint32 climate;

		exterior = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), town, &error);
		g_assert_no_error(error);
		g_assert_nonnull(exterior);
		g_assert_true(lf_server_world_check_plan(exterior, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_EXTERIOR);
		heights = g_variant_lookup_value(exterior, "heights", G_VARIANT_TYPE("ad"));
		g_assert_nonnull(heights);
		g_assert_cmpuint(g_variant_n_children(heights), ==,
		                 LF_SERVER_SESSION_SOURCE_HEIGHTS * LF_SERVER_SESSION_SOURCE_HEIGHTS);
		outside = g_variant_lookup_value(exterior, "exterior", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(outside);
		g_assert_true(g_variant_lookup(outside, "climate", "i", &climate));
		/* the town's area lies inside its pixel's frame */
		g_assert_true(g_variant_lookup(outside, "location", "(dddd)", &rect[0], &rect[1], &rect[2], &rect[3]));
		g_assert_cmpfloat(rect[0], <, rect[2]);
		g_assert_cmpfloat(rect[1], <, rect[3]);
		g_assert_cmpfloat(rect[2], >, 0.0);
		g_assert_cmpfloat(rect[1], <, 0.0);
		none = g_variant_lookup_value(exterior, "foes", G_VARIANT_TYPE("aa{sv}"));
		g_assert_nonnull(none);
		g_assert_cmpuint(g_variant_n_children(none), ==, 0);
		/* its gather spots: the game's own placement, in the pixel's frame, the same every time */
		description = lf_server_crafting_world_describe_room(LF_SERVER_CRAFTING_WORLD(source), town, &error);
		g_assert_no_error(error);
		spots = g_variant_lookup_value(description, "spots", G_VARIANT_TYPE("a(ddd)"));
		g_assert_nonnull(spots);
		g_assert_cmpuint(g_variant_n_children(spots), >, 0);
		{
			g_autoptr(GArray) again = NULL;
			GVariantIter iter;
			gdouble x;
			gdouble y;
			gdouble z;
			guint i;

			again = lf_professions_exterior_spots(lf_world_get_overworld(lf_session_get_world(f->session)),
			                                      LF_TS_TOWN_X, LF_TS_TOWN_Y);
			g_assert_cmpuint(again->len, ==, 3 * g_variant_n_children(spots));
			g_assert_cmpuint(g_variant_n_children(spots), <=, LF_PROFESSIONS_NODES_PER_PIXEL);
			i = 0;
			g_variant_iter_init(&iter, spots);
			while (g_variant_iter_next(&iter, "(ddd)", &x, &y, &z)) {
				g_assert_cmpfloat(x, >, 0.0);
				g_assert_cmpfloat(x, <, LF_TERRAIN_SIZE);
				g_assert_cmpfloat(z, <, 0.0);
				g_assert_cmpfloat(z, >, -LF_TERRAIN_SIZE);
				/* never in the town's streets */
				g_assert_false(x >= rect[0] && x <= rect[2] && z >= rect[1] && z <= rect[3]);
				g_assert_cmpfloat_with_epsilon(x, g_array_index(again, gfloat, i), 1e-3);
				g_assert_cmpfloat_with_epsilon(z, g_array_index(again, gfloat, i + 2), 1e-3);
				i += 3;
			}
		}
		/* the session's own encounter foe for the realm, as a transient plan entry */
		{
			g_autoptr(GVariant) foe = NULL;
			gdouble at[3] = { 10.0, 0.0, -10.0 };
			gboolean transient;
			guint32 id;

			foe = g_variant_ref_sink(lf_server_session_source_make_foe(source, 0, 3, 77, at));
			g_assert_nonnull(foe);
			g_assert_true(g_variant_lookup(foe, "id", "u", &id));
			g_assert_cmpuint(id, ==, 77);
			g_assert_true(g_variant_lookup(foe, "transient", "b", &transient));
			g_assert_true(transient);
			g_assert_null(lf_server_session_source_make_foe(source, 9999, 3, 78, at));
		}
	}
	g_assert_null(lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), "nowhere", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* a pixel without a dungeon: the transition's error */
	g_assert_null(lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), "dungeon:50,50",
	                                               &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_null(lf_server_session_source_new_for_arena2("/nonexistent/arena2", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
}

/* the realm foe's health as foe_hurt() last read it (of 500) */
static guint32 foe_health_now;

static gboolean
foe_hurt(Fx *f)
{
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) foes = NULL;
	guint32 id;
	const gchar *name;
	gboolean alive;
	guint32 health;
	gdouble x;
	gdouble y;
	gdouble z;

	room = lf_server_world_describe_room(lf_server_get_world(f->server), f->room);
	foes = g_variant_lookup_value(room, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_get_child(foes, 0, "(u&sbuddd)", &id, &name, &alive, &health, &x, &y, &z);
	foe_health_now = health;
	return health < 500;
}

static void
on_session_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add(((Fx *)user_data)->events, g_strdup_printf("line:%s", text));
}

static guint
count_containing(
	Fx          *f,
	const gchar *needle
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < f->events->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(f->events, i), needle) != NULL)
			count++;
	return count;
}

static void
test_defer(
	Fx            *f,
	gconstpointer  data
){
	LfEntityManager *entities;
	LfEnemy *puppet;
	guint64 foe;
	guint64 seconds;
	gulong message_id;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	arrive(f);
	foe = lf_server_world_get_entity_id(lf_server_get_world(f->server), f->room, 7001);
	g_assert_cmpuint(foe, !=, 0);

	/* the realm's clock is the session's */
	seconds = lf_world_time_to_seconds(lf_session_get_world_time(f->session));
	g_assert_cmpfloat(fabs((gdouble)seconds -
	                       (gdouble)lf_server_world_get_world_seconds(lf_server_get_world(f->server))),
	                  <=, 60.0);

	/* the session's own enemies left; the puppet stands where the server's foe is */
	run_for(f, 0.3);
	entities = lf_session_get_entities(f->session);
	puppet = lf_world_game_get_puppet(f->game, foe);
	if (puppet == NULL) {
		/* the fixture's catalog has no mobile 0: the deferral without puppets */
		g_test_message("no puppet: the catalog lacks the mobile");
	} else {
		g_assert_false(lf_enemy_is_hostile(puppet));
		/* the gaps unit: the realm's id and the body name each other */
		g_assert_true(lf_world_game_find_body(f->session, foe) == LF_ENTITY(puppet));
		g_assert_cmpuint(lf_world_game_find_entity(f->session, LF_ENTITY(puppet)), ==, foe);
		g_assert_cmpuint(lf_world_game_find_entity(f->session,
		                                           LF_ENTITY(lf_session_get_player(f->session))), ==, 0);
		g_assert_null(lf_world_game_find_body(f->session, foe + 12345));
		/* a local miss at the puppet is still sent; thin air is not a blow */
		g_assert_nonnull(lf_session_get_melee(f->session));
		g_ptr_array_set_size(f->events, 0);
		g_signal_emit_by_name(lf_session_get_melee(f->session), "miss", LF_ENTITY(puppet));
		run_for(f, 0.6);
		g_assert_true(heard(f, "missed:") || heard(f, "damaged:"));
		g_ptr_array_set_size(f->events, 0);
		g_signal_emit_by_name(lf_session_get_melee(f->session), "miss", NULL);
		run_for(f, 0.6);
		g_assert_false(heard(f, "missed:"));
		g_assert_false(heard(f, "damaged:"));
		for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
			LfEntity *entity;

			entity = lf_entity_manager_get_entity(entities, i);
			if (LF_IS_ENEMY(entity))
				g_assert_true(LF_ENEMY(entity) == puppet);
		}
		/* the player's blows: nothing locally, the server's foe is hurt (the
		 * realm rolls DFU's to-hit, U17.5: a blow may miss, so a few) */
		for (i = 0; i < 40 && !foe_hurt(f); i++) {
			lf_entity_damage(LF_ENTITY(puppet), 5, LF_DAMAGE_SOURCE_MELEE,
			                 LF_ENTITY(lf_session_get_player(f->session)));
			g_assert_cmpint(lf_entity_get_health(LF_ENTITY(puppet)), ==,
			                lf_entity_get_max_health(LF_ENTITY(puppet)));
			run_for(f, 0.5);
		}
		g_assert_true(foe_hurt(f));
		/*
		 * the gaps unit: the realm's health in percent (rounded up) reaches
		 * the puppet on its own scale; struck until the percent falls
		 */
		for (i = 0; i < 80 && foe_health_now > 495; i++) {
			lf_entity_damage(LF_ENTITY(puppet), 5, LF_DAMAGE_SOURCE_MELEE,
			                 LF_ENTITY(lf_session_get_player(f->session)));
			run_for(f, 0.5);
			foe_hurt(f);
		}
		g_assert_cmpuint(foe_health_now, <=, 495);
		run_for(f, 0.3);
		foe_hurt(f);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(puppet)), ==,
		                MAX(1, lf_entity_get_max_health(LF_ENTITY(puppet)) *
		                       (gint)((foe_health_now * 100 + 499) / 500) / 100));
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(puppet)), <,
		                lf_entity_get_max_health(LF_ENTITY(puppet)));
		/* the puppet's blow on the player does nothing */
		{
			gint before;

			before = lf_entity_get_health(LF_ENTITY(lf_session_get_player(f->session)));
			lf_entity_damage(LF_ENTITY(lf_session_get_player(f->session)), 5,
			                 LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(puppet));
			g_assert_cmpint(lf_entity_get_health(LF_ENTITY(lf_session_get_player(f->session))), ==,
			                before);
		}
		/* the gaps unit: slain, the puppet lies as its corpse (the realm's body
		 * holds nothing here); no local death, the realm owns it */
		g_assert_true(lf_server_world_rescale_foe(lf_server_get_world(f->server), f->room, 7001, 2, 1, 1));
		{
			guint8 skills[LF_WORLD_SKILLS];

			memset(skills, 100, sizeof(skills));
			lf_server_world_set_skills(lf_server_get_world(f->server), "brienne", skills);
		}
		g_ptr_array_set_size(f->events, 0);
		message_id = g_signal_connect(f->session, "message", G_CALLBACK(on_session_message), f);
		for (i = 0; i < 40 && !lf_entity_is_dead(LF_ENTITY(puppet)); i++) {
			lf_entity_damage(LF_ENTITY(puppet), 5, LF_DAMAGE_SOURCE_MELEE,
			                 LF_ENTITY(lf_session_get_player(f->session)));
			run_for(f, 0.5);
		}
		run_for(f, 0.3);
		g_signal_handler_disconnect(f->session, message_id);
		g_assert_true(lf_entity_is_dead(LF_ENTITY(puppet)));
		/* one line of the kill for the killer: "You slay", never also "falls to" */
		g_assert_cmpuint(count_containing(f, "line:You slay"), ==, 1);
		g_assert_cmpuint(count_containing(f, "falls to"), ==, 0);
		g_assert_true(lf_world_game_find_body(f->session, foe) == LF_ENTITY(puppet));
		{
			gboolean present;

			present = FALSE;
			for (i = 0; i < lf_entity_manager_get_count(entities); i++)
				if (lf_entity_manager_get_entity(entities, i) == LF_ENTITY(puppet))
					present = TRUE;
			g_assert_true(present);
		}
	}
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity))
			g_assert_true(LF_ENEMY(entity) == puppet);
	}
	/* the session's own containers left: only the realm's (remote) remain */
	for (i = 0; i < lf_loot_system_get_count(lf_session_get_loot(f->session)); i++)
		g_assert_true(lf_container_get_remote(
			lf_loot_system_get_container(lf_session_get_loot(f->session), i)));
}

static gboolean
has_contents(Fx *f)
{
	g_autoptr(GVariant) contents = NULL;

	contents = lf_online_world_get_contents(lf_online_world_get_for_client(f->client), NULL);
	return contents != NULL;
}

static guint before_count;

static gboolean
item_arrived(Fx *f)
{
	return lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session))))
	       > before_count;
}

static gboolean
rested(Fx *f)
{
	return heard(f, "resting:::1");
}

static gboolean
imported(Fx *f)
{
	return heard(f, "imported:");
}

static void
test_loot_rest_import(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) rest = NULL;
	LfMacroRunner *runner;
	LfOnlineWorld *world;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	arrive(f);
	world = lf_online_world_get_for_client(f->client);

	/* the slash commands are there; /take before /loot is an error */
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(runner);
	g_assert_true(lf_macro_runner_has_command(runner, "loot"));
	g_assert_true(lf_macro_runner_has_command(runner, "mail"));
	g_assert_false(lf_macro_runner_execute(runner, "/take 3", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* /loot and /take: the real item joins the inventory */
	g_assert_true(lf_macro_runner_execute(runner, "/loot", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, has_contents));
	{
		g_autoptr(GVariant) contents = NULL;
		g_autoptr(GVariant) items = NULL;
		g_autofree gchar *command = NULL;
		guint64 id;

		contents = lf_online_world_get_contents(world, NULL);
		items = g_variant_get_child_value(contents, 2);
		g_assert_cmpuint(g_variant_n_children(items), ==, 1);
		g_variant_get_child(items, 0, "(tsyu@ay)", &id, NULL, NULL, NULL, NULL);
		before_count = lf_item_collection_get_count(
			lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session))));
		command = g_strdup_printf("/take %" G_GUINT64_FORMAT, id);
		g_assert_true(lf_macro_runner_execute(runner, command, &error));
		g_assert_no_error(error);
		g_assert_true(run_until(f, item_arrived));
	}

	/* online, the session's rest is denied and the realm rests the player */
	rest = lf_hook_event_new(LF_HOOK_REST_START);
	lf_hook_event_set_string(rest, "mode", "rest");
	lf_hook_event_set_int(rest, "hours", 0);
	lf_hook_bus_emit(lf_session_get_hooks(f->session), rest);
	g_assert_cmpint(lf_hook_event_get_decision(rest), ==, LF_HOOK_DECISION_DENY);
	g_assert_true(run_until(f, rested));

	/* the session's character becomes the realm character, once */
	g_assert_true(lf_macro_runner_execute(runner, "/realm import", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, imported));
	{
		g_autoptr(GVariant) character = NULL;
		const gchar *name;
		gboolean flag;

		character = lf_server_world_get_character(lf_server_get_world(f->server), "brienne");
		g_assert_true(g_variant_lookup(character, "imported", "b", &flag));
		g_assert_true(flag);
		g_assert_true(g_variant_lookup(character, "name", "&s", &name));
		g_assert_cmpstr(name, ==, lf_session_get_player_name(f->session));
	}
}

static void
test_offline_commands(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMacroRunner *runner;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	lf_world_game_update(f->game, f->session);
	lf_online_client_disconnect(f->client);
	run_for(f, 0.2);
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_true(lf_macro_runner_has_command(runner, "realm"));
	g_assert_false(lf_macro_runner_execute(runner, "/renown", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_false(lf_world_game_is_deferring(f->game));
}


/* ------------------------------------------------------------------ */
/* World raids (M19, U19.3)                                           */

static gboolean in_room(Fx *f);

static gboolean
heard_raid_news(Fx *f)
{
	return heard(f, "raid:") && deferring(f);
}

static gboolean
heard_raid_list(Fx *f)
{
	guint i;

	for (i = 0; i < f->events->len; i++) {
		const gchar *line;

		line = (const gchar *)g_ptr_array_index(f->events, i);
		if (g_str_has_prefix(line, "raid:") && g_str_has_suffix(line, ":8") &&
		    strstr(line, "world boss") != NULL)
			return TRUE;
	}
	return FALSE;
}

static gboolean
heard_mount(Fx *f)
{
	return heard(f, "mount:");
}

static guint64 raid_strike_entity;

/* strikes the boss (the player's own blows are the puppet's, when there is one) until it is hurt */
static gboolean
raid_boss_hurt(Fx *f)
{
	g_autoptr(GPtrArray) list = NULL;
	static gint64 last = 0;
	gint64 now;
	guint i;

	list = lf_server_raids_list(lf_server_get_raids(f->server));
	for (i = 0; i < list->len; i++)
		if (((LfRaid *)g_ptr_array_index(list, i))->state == LF_RAID_STATE_ACTIVE &&
		    ((LfRaid *)g_ptr_array_index(list, i))->health_percent < 95)
			return TRUE;
	now = g_get_monotonic_time();
	if (raid_strike_entity != 0 && now - last > 70 * 1000) {
		last = now;
		lf_online_world_request(lf_online_world_get_for_client(f->client), LF_WORLD_ACTION_ATTACK,
		                        raid_strike_entity, NULL, 0);
	}
	return FALSE;
}

/*
 * The game's side of a world raid: in an exterior the realm's raid foes
 * make the session defer (puppets, the session's own world stays), the
 * announcement and the answers of /raids become lines, a blow on the
 * boss's puppet reaches the server's boss, and the mount event adds a
 * steed when steeds are on and says so when they are off.
 */
static void
test_raids(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRaid) raid = NULL;
	LfMacroRunner *runner;
	LfOnlineWorld *world;
	LfSteeds *steeds;
	LfEnemy *puppet;
	guint64 boss;
	gfloat feet[3];

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_object_set(f->config, "raids-enabled", TRUE, "raids-health-base", 500u,
	             "raids-health-per-level", 0u, "foe-attack-interval", 30.0, NULL);
	g_assert_true(run_until(f, online));
	lf_session_get_player_position(f->session, feet);
	g_assert_true(g_str_has_prefix(f->room, "exterior:"));
	g_assert_true(lf_server_raids_add_site(lf_server_get_raids(f->server), LF_RAID_SITE_BOSS, 2,
	                                       "Test Region", "Testburg", f->room,
	                                       (gdouble)feet[0] + 1.0, (gdouble)feet[1], (gdouble)feet[2],
	                                       1, &error));
	g_assert_no_error(error);
	g_assert_true(lf_online_client_enter(f->client, f->room, feet[0], feet[1], feet[2], 0.0));
	g_assert_true(run_until(f, in_room));
	/* an exterior with no raid is the session's own world */
	run_for(f, 0.3);
	g_assert_false(lf_world_game_is_deferring(f->game));

	/* a boss stirs: the news reaches the player and the exterior defers (puppets only) */
	raid = lf_server_raids_stir_boss(lf_server_get_raids(f->server), 2, &error);
	g_assert_no_error(error);
	g_assert_true(run_until(f, heard_raid_news));
	g_assert_true(heard(f, "raid:"));
	boss = lf_server_raids_get_boss_entity(lf_server_get_raids(f->server), raid->id);
	g_assert_cmpuint(boss, !=, 0);
	g_assert_true(lf_world_game_is_deferring(f->game));
	run_for(f, 0.3);
	puppet = lf_world_game_get_puppet(f->game, boss);
	if (puppet == NULL) {
		/* the fixture's catalog may lack the boss's mobile: the server's path is the same */
		g_test_message("no puppet: the catalog lacks the boss's mobile");
		raid_strike_entity = boss;
	} else {
		raid_strike_entity = boss;
		g_assert_false(lf_enemy_is_hostile(puppet));
		/* the player's blow on the puppet is the server's boss hurt */
		lf_entity_damage(LF_ENTITY(puppet), 5, LF_DAMAGE_SOURCE_MELEE,
		                 LF_ENTITY(lf_session_get_player(f->session)));
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(puppet)), ==,
		                lf_entity_get_max_health(LF_ENTITY(puppet)));
	}
	/* the boss has a classic body (U17.5): a master's fists hit it */
	{
		guint8 skills[LF_WORLD_SKILLS];

		memset(skills, 100, sizeof(skills));
		g_assert_true(lf_server_world_set_skills(lf_server_get_world(f->server), "brienne", skills));
	}
	g_assert_true(run_until(f, raid_boss_hurt));

	/* /raids asks the realm; the answers are lines; a bad sub-command is refused (/raid is the party's) */
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(runner);
	g_assert_true(lf_macro_runner_has_command(runner, "raids"));
	g_assert_true(lf_macro_runner_execute(runner, "/raids", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, heard_raid_list));
	g_assert_true(lf_macro_runner_execute(runner, "/raids status", &error));
	g_assert_true(lf_macro_runner_execute(runner, "/raids lockouts", &error));
	g_assert_no_error(error);
	g_assert_false(lf_macro_runner_execute(runner, "/raids frob", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* the mount: with steeds off the line says so and no steed comes */
	world = lf_online_world_get_for_client(f->client);
	(void)world;
	lf_server_world_notify(lf_server_get_world(f->server), "brienne", LF_WORLD_EVENT_MOUNT, 0,
	                       "Test's Charger", "white", 1);
	g_assert_true(run_until(f, heard_mount));
	steeds = lf_steeds_get_for_session(f->session);
	if (steeds != NULL) {
		g_assert_false(lf_steeds_is_enabled(steeds));
		g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 0);
		/* with steeds on the horse is added in the coat the realm names */
		g_object_set(f->world.config, "steeds-enabled", TRUE, NULL);
		lf_server_world_notify(lf_server_get_world(f->server), "brienne", LF_WORLD_EVENT_MOUNT, 0,
		                       "Second Charger", "palomino", 1);
		run_for(f, 0.4);
		g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 1);
		{
			g_autoptr(GPtrArray) owned = NULL;
			LfSteed *horse;

			owned = lf_steeds_list(steeds);
			horse = (LfSteed *)g_ptr_array_index(owned, 0);
			g_assert_cmpstr(horse->name, ==, "Second Charger");
			g_assert_cmpint(horse->coat, ==, LF_HORSE_COAT_PALOMINO);
		}
		/* an unknown coat is the white one rather than a lost mount */
		lf_server_world_notify(lf_server_get_world(f->server), "brienne", LF_WORLD_EVENT_MOUNT, 0,
		                       "Third Charger", "plaid", 1);
		run_for(f, 0.4);
		g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 2);
	}
}

/* ------------------------------------------------------------------ */
/* Online waits and cloud saves                                       */

static gboolean
not_travelling(Fx *f)
{
	return !lf_world_game_is_travelling(f->game);
}

static gboolean
in_room(Fx *f)
{
	return g_strcmp0(lf_online_client_get_room(f->client), f->room) == 0;
}

static gboolean
rich(Fx *f)
{
	return lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session))) >= 200;
}

/*
 * Online, a fast journey waits for the realm: the session's own trip is
 * denied, the server's wait passes in real time, then the journey runs
 * in the session and the session's clock stays the realm's.
 */
static gboolean
ship_imported(Fx *f)
{
	return heard(f, "imported:ship:");
}

static gboolean
ship_refused(Fx *f)
{
	guint i;

	for (i = 0; i < f->events->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(f->events, i), "brought over already") != NULL)
			return TRUE;
	return FALSE;
}

/* the last travel receipt of the session (NULL: none) */
static GVariant *
last_travel_receipt(GVariant *receipts)
{
	gsize i;

	for (i = g_variant_n_children(receipts); i > 0; i--) {
		g_autoptr(GVariant) receipt = g_variant_get_child_value(receipts, i - 1);
		g_autofree gchar *kind = NULL;

		g_variant_get_child(receipt, 0, "s", &kind);
		if (g_strcmp0(kind, "travel") == 0)
			return g_steal_pointer(&receipt);
	}
	return NULL;
}

/* the realm decided two journeys (two travel receipts) */
static gboolean
two_journeys(Fx *f)
{
	g_autoptr(GVariant) receipts = NULL;
	guint n;
	gsize i;

	receipts = lf_online_world_get_receipts(lf_online_world_get_for_client(f->client));
	n = 0;
	for (i = 0; receipts != NULL && i < g_variant_n_children(receipts); i++) {
		g_autoptr(GVariant) receipt = g_variant_get_child_value(receipts, i);
		g_autofree gchar *kind = NULL;

		g_variant_get_child(receipt, 0, "s", &kind);
		if (g_strcmp0(kind, "travel") == 0)
			n++;
	}
	return n >= 2 && !lf_world_game_is_travelling(f->game);
}

static void
test_travel(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfTravelPlan plan;
	LfTravel *travel;
	LfWorldTime *clock;
	guint64 before;
	guint64 after;
	guint64 realm;
	gfloat feet[3];
	gint x;
	gint y;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_assert_true(run_until(f, online));
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_online_client_enter(f->client, f->room, feet[0], feet[1], feet[2], 0.0));
	g_assert_true(run_until(f, in_room));
	g_assert_true(g_str_has_prefix(f->room, "exterior:"));
	g_assert_true(lf_travel_get_player_pixel(f->session, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);

	/* the realm plans with the server's map and charges the realm's gold */
	lf_server_world_set_maps(lf_server_get_world(f->server),
	                         lf_world_get_maps(lf_session_get_world(f->session)));
	g_assert_true(lf_server_world_give_gold(lf_server_get_world(f->server), "brienne", 100, "test"));
	g_assert_true(run_until(f, rich));

	/* the realm's clock is the session's */
	clock = lf_session_get_world_time(f->session);
	run_for(f, 0.2);
	before = lf_world_time_to_seconds(clock);

	/* the travel map's trip (104 game minutes): denied here, sent to the realm */
	travel = lf_travel_get_for_session(f->session);
	g_assert_true(lf_travel_plan(travel, f->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL, &plan,
	                             &error));
	g_assert_no_error(error);
	g_assert_cmpint(plan.minutes, ==, 104);
	g_assert_false(lf_travel_execute(travel, f->session, &plan, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_world_game_is_travelling(f->game));
	g_assert_true(lf_travel_get_player_pixel(f->session, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);

	/* about 0.9 s of waiting, then the journey runs here */
	g_assert_true(run_until(f, not_travelling));
	g_assert_true(heard(f, "travelling:"));
	g_assert_true(heard(f, "arrived:"));
	g_assert_true(lf_travel_get_player_pixel(f->session, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);
	/* the realm's price (its own plan: the same 104 minutes, the inn) was
	 * charged to the realm character with a receipt, and paid here too */
	g_assert_cmpint(plan.total_cost, >, 0);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session))), ==,
	                200 - plan.total_cost);
	{
		g_autoptr(GVariant) character = NULL;
		g_autoptr(GVariant) receipts = NULL;
		g_autoptr(GVariant) receipt = NULL;
		g_autofree gchar *kind = NULL;
		g_autofree gchar *minutes = NULL;
		guint32 gold;

		character = lf_server_world_get_character(lf_server_get_world(f->server), "brienne");
		g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
		g_assert_cmpuint(gold, ==, 100 - (guint)plan.total_cost);
		receipts = lf_online_world_get_receipts(lf_online_world_get_for_client(f->client));
		receipt = g_variant_get_child_value(receipts, g_variant_n_children(receipts) - 1);
		g_variant_get_child(receipt, 0, "s", &kind);
		g_assert_cmpstr(kind, ==, "travel");
		minutes = lf_world_receipt_get_field(receipt, "minutes");
		g_assert_cmpstr(minutes, ==, "104");
	}

	/* the trip's hours did not pass: the session follows the realm's clock */
	run_for(f, 0.1);
	after = lf_world_time_to_seconds(clock);
	realm = lf_online_world_get_world_seconds(lf_online_world_get_for_client(f->client));
	g_assert_cmpuint(after, <, before + 104 * 60);
	g_assert_cmpuint(after > realm ? after - realm : realm - after, <, 120);

	/* G1 (U17.1): the realm rides with the horse its realm character holds */
	{
		g_autoptr(LfItem) horse = NULL;
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) receipts = NULL;
		g_autoptr(GVariant) receipt = NULL;
		g_autofree gchar *minutes = NULL;
		LfMacroRunner *runner;
		LfItemTemplateTable *templates;
		LfTravelPlan walking;

		runner = lf_macro_runner_get_for_session(f->session);
		g_assert_true(lf_macro_runner_execute(runner, "/realm import", &error));
		g_assert_no_error(error);
		g_assert_true(run_until(f, imported));
		templates = lf_session_get_item_templates(f->session);
		lf_server_world_set_item_templates(lf_server_get_world(f->server), templates);
		horse = lf_item_new(templates, LF_ITEM_GROUP_TRANSPORTATION, 1, &error);
		g_assert_no_error(error);
		state = lf_item_save_state(horse);
		g_assert_true(lf_server_world_add_item(lf_server_get_world(f->server), "brienne", state, "Horse", 0, 0));
		g_assert_true(lf_server_world_give_gold(lf_server_get_world(f->server), "brienne", 500, "test"));
		/* the realm hears of the arrival in the town's pixel (the online feature's part) */
		{
			g_autofree gchar *town = g_strdup_printf("exterior:%d,%d", LF_TS_TOWN_X, LF_TS_TOWN_Y);

			g_assert_true(lf_online_client_enter(f->client, town, 400.0, 0.0, -400.0, 0.0));
		}
		run_for(f, 0.3);
		/* the game, without a horse of its own, plans walking */
		g_assert_true(lf_travel_plan(travel, f->session, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, NULL, &walking,
		                             &error));
		g_assert_no_error(error);
		g_assert_false(walking.options.has_horse);
		g_assert_false(lf_travel_execute(travel, f->session, &walking, NULL, &error));
		g_clear_error(&error);
		g_assert_true(run_until(f, two_journeys));
		g_assert_false(heard(f, "refused:"));
		receipts = lf_online_world_get_receipts(lf_online_world_get_for_client(f->client));
		receipt = last_travel_receipt(receipts);
		g_assert_nonnull(receipt);
		minutes = lf_world_receipt_get_field(receipt, "minutes");
		g_assert_nonnull(minutes);
		g_assert_cmpint(atoi(minutes), <, walking.minutes);

		/* G1 (U17.1): the game's owned ship comes to the realm character, once, kept in its record */
		{
			g_autoptr(GVariant) record = NULL;
			g_autoptr(GVariant) ship = NULL;
			LfTravelOptions options;
			gboolean owned;

			lf_travel_set_owns_ship(travel, TRUE);
			g_assert_true(lf_macro_runner_execute(runner, "/realm ship", &error));
			g_assert_no_error(error);
			g_assert_true(run_until(f, ship_imported));
			lf_travel_options_init(&options);
			lf_server_world_journey_options(lf_server_get_world(f->server), "brienne", LF_TS_TOWN_X, LF_TS_TOWN_Y,
			                                &options);
			g_assert_true(options.has_ship);
			g_assert_true(options.has_horse);
			record = lf_server_store_load_record(lf_server_get_store(f->server), LF_SERVER_RECORD_CHARACTER,
			                                     "brienne", &error);
			g_assert_no_error(error);
			ship = g_variant_lookup_value(record, "ship", G_VARIANT_TYPE_VARDICT);
			g_assert_nonnull(ship);
			g_assert_true(g_variant_lookup(ship, "owned", "b", &owned));
			g_assert_true(owned);
			/* a second time is refused */
			g_assert_true(lf_macro_runner_execute(runner, "/realm ship", &error));
			g_assert_true(run_until(f, ship_refused));
			lf_travel_set_owns_ship(travel, FALSE);
		}
	}

	/* offline the journey is the classic one again */
	lf_online_client_disconnect(f->client);
	run_for(f, 0.2);
	g_assert_true(lf_travel_plan(travel, f->session, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, NULL, &plan,
	                             &error));
	g_assert_true(lf_travel_execute(travel, f->session, &plan, NULL, &error));
	g_assert_no_error(error);
	g_assert_false(lf_world_game_is_travelling(f->game));
}

static gboolean
heard_cloud_saved(Fx *f)
{
	return heard(f, "cloud:hold:saved:");
}

static gboolean
downloaded(Fx *f)
{
	return lf_world_game_get_last_download(f->game) != NULL;
}

/*
 * /cloud save, /cloud load: a save slot goes up whole and comes back as
 * a new local slot (never over the existing one) that loads.
 */
static void
test_cloud(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *again = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *first = NULL;
	LfMacroRunner *runner;
	LfSaveGame *saves;
	gsize length;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_assert_true(run_until(f, online));
	fx_iterate(f);
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(runner);
	g_assert_true(lf_macro_runner_has_command(runner, "cloud"));
	saves = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(saves, "hold", LF_SAVE_KIND_MANUAL, "In the hold", &error));
	g_assert_no_error(error);
	path = g_build_filename(lf_save_game_get_directory(saves), "hold.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &original, &length, &error));

	/* a slot that does not exist is an error here, nothing is sent */
	g_assert_false(lf_macro_runner_execute(runner, "/cloud save nothing", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	g_assert_true(lf_macro_runner_execute(runner, "/cloud save hold", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, heard_cloud_saved));
	g_assert_true(lf_macro_runner_execute(runner, "/cloud", &error));
	g_assert_true(lf_macro_runner_execute(runner, "/cloud load hold", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, downloaded));
	/* "hold" is here already: the download is a new slot */
	first = g_strdup(lf_world_game_get_last_download(f->game));
	g_assert_cmpstr(first, ==, "hold-cloud");
	g_assert_true(g_file_get_contents(path, &again, NULL, &error));
	g_assert_cmpstr(again, ==, original);
	g_free(path);
	path = g_build_filename(lf_save_game_get_directory(saves), "hold-cloud.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &copy, NULL, &error));
	g_assert_no_error(error);

	/* and it loads */
	g_assert_true(lf_save_game_load(saves, "hold-cloud", &error));
	g_assert_no_error(error);

	/* a second fetch takes the next free name */
	g_assert_true(lf_macro_runner_execute(runner, "/cloud load hold", &error));
	g_assert_true(run_until(f, downloaded));
	{
		gint64 deadline;

		deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
		while (g_strcmp0(lf_world_game_get_last_download(f->game), "hold-cloud-2") != 0 &&
		       g_get_monotonic_time() < deadline) {
			fx_iterate(f);
			g_usleep(1000);
		}
	}
	g_assert_cmpstr(lf_world_game_get_last_download(f->game), ==, "hold-cloud-2");

	/* the store helper: a bad name is refused, nothing written */
	{
		g_autoptr(GBytes) bytes = g_bytes_new_static("x", 1);
		g_autofree gchar *slot = NULL;

		slot = lf_world_game_store_download(lf_save_game_get_directory(saves), "../escape", bytes,
		                                    &error);
		g_assert_null(slot);
		g_assert_error(error, LF_ERROR, LF_ERROR_IO);
		g_clear_error(&error);
	}
	/* bad sub-commands */
	g_assert_false(lf_macro_runner_execute(runner, "/cloud save", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
}


/* the realm's weather: the server's roll lands in the session's weather */
static gboolean
weather_told(Fx *f)
{
	return lf_online_world_get_weather(lf_online_world_get_for_client(f->client), NULL, NULL);
}

static void
test_weather(
	Fx            *f,
	gconstpointer  data
){
	guint8 server[LF_WORLD_WEATHER_SLOTS];
	LfWeather *weather;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	weather = lf_session_get_weather(f->session);
	g_assert_nonnull(weather);
	g_assert_true(run_until(f, online));
	g_assert_true(run_until(f, weather_told));
	run_for(f, 0.1);
	g_assert_cmpint(lf_server_world_get_weather(lf_server_get_world(f->server), server), >=, 0);
	for (i = 0; i < LF_WORLD_WEATHER_SLOTS; i++)
		g_assert_cmpint(lf_weather_get_climate_weather(weather, (LfWeatherClimate)i), ==,
		                (gint)server[i]);
	/* the session's own daily roll does not replace the realm's day */
	lf_weather_update(weather, f->session, 0.016);
	for (i = 0; i < LF_WORLD_WEATHER_SLOTS; i++)
		g_assert_cmpint(lf_weather_get_climate_weather(weather, (LfWeatherClimate)i), ==,
		                (gint)server[i]);
}

/*
 * The realm's chest in the normal loot window: a remote pile with the
 * real item, taken through the loot system as a request, granted by the
 * realm; never in the save.
 */
static gboolean
has_pile(Fx *f)
{
	LfLootSystem *loot;
	guint i;

	loot = lf_session_get_loot(f->session);
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;

		container = lf_loot_system_get_container(loot, i);
		if (lf_container_get_remote(container) &&
		    lf_item_collection_get_count(lf_container_get_items(container)) > 0)
			return TRUE;
	}
	return FALSE;
}

static guint before_items;

static gboolean
item_in_pack(Fx *f)
{
	return lf_item_collection_get_count(
		lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)))) > before_items;
}

static void
test_loot_window(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	LfLootSystem *loot;
	LfContainer *pile;
	LfItem *item;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	arrive(f);
	g_assert_true(run_until(f, has_pile));
	loot = lf_session_get_loot(f->session);
	pile = NULL;
	for (i = 0; i < lf_loot_system_get_count(loot); i++)
		if (lf_container_get_remote(lf_loot_system_get_container(loot, i)))
			pile = lf_loot_system_get_container(loot, i);
	g_assert_nonnull(pile);
	g_assert_cmpstr(lf_container_get_name(pile), ==, "Chest");
	/* the pile is never in the save */
	state = lf_loot_system_save_state(loot);
	{
		g_autofree gchar *text = g_variant_print(state, FALSE);

		g_assert_null(strstr(text, "Chest"));
	}
	/* the window's take is a request: the item leaves the pile at once
	 * and arrives through the realm's grant */
	before_items = lf_item_collection_get_count(
		lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session))));
	item = lf_item_collection_get_item(lf_container_get_items(pile), 0);
	g_assert_true(lf_loot_system_take(loot, pile, item));
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(pile)), ==, 0);
	g_assert_true(run_until(f, item_in_pack));
}


/* U17.5: the client's bow and spells on a puppet go to the realm */
static gboolean
heard_shoot_answer(Fx *f)
{
	return heard(f, "refused::you hold no bow") || heard(f, "refused::the realm cannot read bows");
}

static gboolean
heard_cast_answer(Fx *f)
{
	LfServerCombatStats stats;

	lf_server_world_get_combat_stats(lf_server_get_world(f->server), &stats);
	return stats.player_casts > 0 || heard(f, "refused::no clear line") ||
	       heard(f, "refused::out of range") || heard(f, "refused::not enough spell points") ||
	       heard(f, "refused::no target for the spell there");
}

static void
test_ranged(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;
	LfEnemy *puppet;
	guint64 foe;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	arrive(f);
	foe = lf_server_world_get_entity_id(lf_server_get_world(f->server), f->room, 7001);
	run_for(f, 0.3);
	puppet = lf_world_game_get_puppet(f->game, foe);
	if (puppet == NULL) {
		g_test_skip("the fixture's catalog lacks the mobile: no puppet");
		return;
	}

	/* --- an arrow of the player's lands on the puppet: the realm shoots
	 * (with the realm character's bow: it has none), the arrow is not
	 * recovered locally --- */
	event = lf_hook_event_new(LF_HOOK_ARROW_LANDED);
	lf_hook_event_set_boolean(event, "hit", TRUE);
	lf_hook_event_set_boolean(event, "recover", TRUE);
	lf_hook_event_set_int(event, "target-load-id", (gint64)lf_entity_get_load_id(LF_ENTITY(puppet)));
	lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	g_assert_false(lf_hook_event_get_boolean(event, "recover", TRUE));
	g_assert_true(run_until(f, heard_shoot_answer));

	/* --- a spell of the player's (the ready one, as a touch spell is
	 * while it is released) reaches the puppet: the realm casts it --- */
	manager = lf_entity_get_effects(LF_ENTITY(lf_session_get_player(f->session)));
	spell = lf_world_spell_from_text("touch;fire;Damage-Health:1,0,1,0,0,1,3,3,0,0,1", &error);
	g_assert_no_error(error);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, spell, TRUE, &error));
	g_assert_no_error(error);
	g_clear_object(&event);
	event = lf_hook_event_new(LF_HOOK_SPELL_HIT);
	lf_hook_event_set_int(event, "caster-load-id", (gint64)LF_ENTITY_PLAYER_LOAD_ID);
	lf_hook_event_set_int(event, "target-load-id", (gint64)lf_entity_get_load_id(LF_ENTITY(puppet)));
	lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	g_assert_true(run_until(f, heard_cast_answer));
	/* the puppet took nothing locally */
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(puppet)), ==, lf_entity_get_max_health(LF_ENTITY(puppet)));
}

/* ------------------------------------------------------------------ */
/* M19: an Oblivion gate's plane on the realm                         */

/* the plane the test waits for, the gate's raid */
static const gchar *plane_wanted;
static guint plane_raid;

static gboolean
heard_containing(
	Fx          *f,
	const gchar *needle
){
	guint i;

	for (i = 0; i < f->events->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(f->events, i), needle) != NULL)
			return TRUE;
	return FALSE;
}

static gboolean
heard_raid_site(Fx *f)
{
	return heard(f, "raid-site:Oblivion Gate of Testtown:gate|");
}

static gboolean
heard_guarded(Fx *f)
{
	return heard_containing(f, "The warden guards the sigil stone.");
}

static gboolean
heard_town(Fx *f)
{
	return heard(f, "town:");
}

static gboolean
in_space(Fx *f)
{
	g_autofree gchar *key = NULL;

	key = lf_world_get_space_key(lf_session_get_world(f->session));
	return g_strcmp0(key, plane_wanted) == 0;
}

static gboolean
outside_again(Fx *f)
{
	return lf_world_get_space(lf_session_get_world(f->session)) == LF_SPACE_EXTERIOR;
}

static gboolean
warden_stands(Fx *f)
{
	return lf_server_raids_get_boss_entity(lf_server_get_raids(f->server), plane_raid) != 0;
}

static gboolean
heard_sigil(Fx *f)
{
	guint i;

	for (i = 0; i < f->events->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(f->events, i), "the sigil stone is unguarded") != NULL)
			return TRUE;
	return FALSE;
}

static gboolean
heard_closed(Fx *f)
{
	guint i;

	for (i = 0; i < f->events->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(f->events, i), "its sigil stone is taken!") != NULL)
			return TRUE;
	return FALSE;
}

/* strikes the warden until it falls (the raid's boss entity is gone) */
static gboolean
warden_down(Fx *f)
{
	static gint64 last;
	guint64 warden;
	gint64 now;

	if (heard_sigil(f))
		return TRUE;
	warden = lf_server_raids_get_boss_entity(lf_server_get_raids(f->server), plane_raid);
	now = g_get_monotonic_time();
	if (warden != 0 && now - last > 70 * 1000) {
		last = now;
		lf_online_world_request(lf_online_world_get_for_client(f->client), LF_WORLD_ACTION_ATTACK, warden,
		                        NULL, 0);
	}
	return FALSE;
}

/*
 * The plane: a realm with its own game data (a headless session on the
 * fixture's ARENA2 as its room source) grows a gate's plane from the
 * fixture's dungeon blocks; the player steps in with /raid enter and the
 * game builds the same plane and enters it; the realm runs the plane's
 * room (its Daedra from the plane's markers, the warden at the sigil);
 * the warden's fall leaves the sigil unguarded, taking it closes the
 * gate, everybody is paid and the game is back in the street.  A town
 * whose buildings a raid wrecked keeps their doors shut.
 */
static void
test_plane(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRaid) raid = NULL;
	g_autoptr(LfSession) headless = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(LfHookEvent) locked = NULL;
	LfServerFoeView view;
	LfServerRaids *raids;
	LfOnlineWorld *world;
	gfloat feet[3];
	gfloat origin[3];
	gint x;
	gint y;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_assert_true(run_until(f, online));
	world = lf_online_world_get_for_client(f->client);
	g_assert_true(g_str_has_prefix(f->room, "exterior:"));
	g_assert_true(lf_online_room_key_parse(f->room, NULL, &x, &y));
	g_assert_true(lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(lf_session_get_world(f->session)),
	                                                  x, y, origin));
	lf_session_get_player_position(f->session, feet);

	/* the realm's own game data: a headless game on the same ARENA2 */
	headless = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(headless, options, &error));
	g_assert_no_error(error);
	source = lf_server_session_source_new(headless);
	raids = lf_server_get_raids(f->server);
	g_object_set(f->config, "raids-enabled", TRUE, "raids-health-base", 6u, "raids-health-per-level", 0u,
	             "raids-plane-blocks", 3u, "raids-town-watch", 0u, "foe-attack-interval", 30.0,
	             "raids-tag-seconds", 0.5, NULL);
	/* the town site where the player stands (the realm's frame: the pixel's origin away) */
	g_assert_true(lf_server_raids_add_site(raids, LF_RAID_SITE_TOWN, -1, "", "Testtown", f->room,
	                                       (gdouble)(feet[0] - origin[0]), (gdouble)(feet[1] - origin[1]),
	                                       (gdouble)(feet[2] - origin[2]), 1, &error));
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(f->server), LF_SERVER_ROOM_SOURCE(source));
	lf_server_raids_set_world_source(raids, source);
	/* the administrator's site stays the only one: nothing is made from the map */
	g_assert_cmpuint(lf_server_raids_get_site_count(raids), ==, 1);
	g_assert_true(lf_online_client_enter(f->client, f->room, feet[0] - origin[0], feet[1] - origin[1],
	                                     feet[2] - origin[2], 0.0));
	run_for(f, 0.3);

	/* the gate grows its plane: the warden is in it, the portal in the street */
	raid = lf_server_raids_open_gate(raids, "Testtown", &error);
	g_assert_no_error(error);
	g_assert_nonnull(raid);
	g_assert_true(g_str_has_prefix(raid->plane_room, "dungeon:"));
	g_assert_nonnull(strstr(raid->plane_room, ":plane-"));
	plane_wanted = raid->plane_room;
	plane_raid = raid->id;
	g_assert_true(run_until(f, heard_raid_site));
	{
		g_autoptr(LfRaid) seen = NULL;

		seen = lf_online_world_find_raid(world, f->room);
		g_assert_nonnull(seen);
		g_assert_cmpint(seen->kind, ==, LF_RAID_KIND_GATE);
		g_assert_cmpstr(seen->plane_room, ==, raid->plane_room);
	}
	{
		gfloat mark[3];
		gboolean sigil;

		/* the compass and the window mark the portal: the site, where the player stands */
		g_assert_true(lf_online_world_get_raid_mark(world, f->session, &sigil, mark, NULL));
		g_assert_false(sigil);
		g_assert_cmpfloat(fabsf(mark[0] - feet[0]), <, 0.01f);
		g_assert_cmpfloat(fabsf(mark[2] - feet[2]), <, 0.01f);
	}

	/* the player steps in: the game builds the same plane and enters it */
	g_assert_true(lf_online_world_request(world, LF_WORLD_ACTION_RAID, 0, "enter", 0));
	g_assert_true(run_until(f, in_space));
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_DUNGEON);
	/* the gaps unit G5: the realm's plane burns red as a player's own gate does */
	{
		g_autoptr(LfColourGrade) look = NULL;

		look = lf_colour_grade_new_from_config(f->world.config);
		g_assert_nonnull(lf_gates_get_for_session(f->session));
		g_assert_true(lf_gates_apply_look(lf_gates_get_for_session(f->session), look));
	}
	g_assert_true(lf_online_room_key_parse(raid->plane_room, NULL, NULL, NULL));
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_online_client_enter(f->client, raid->plane_room, feet[0], feet[1], feet[2], 0.0));
	/* the realm runs the plane: the warden stands at the sigil */
	g_assert_true(run_until(f, warden_stands));
	g_assert_true(lf_server_world_is_room_run(lf_server_get_world(f->server), raid->plane_room));
	g_assert_true(lf_server_world_find_foe(lf_server_get_world(f->server), raid->plane_room,
	                                       0x20000000u + raid->id * 64u, &view));
	g_assert_nonnull(strstr(view.name, "Warden of the Sigil"));
	{
		gdouble sigil[3];
		gfloat mark[3];
		gboolean is_sigil;

		g_assert_true(lf_online_world_get_sigil(world, raid->plane_room, sigil));
		g_assert_true(lf_online_world_get_raid_mark(world, f->session, &is_sigil, mark, NULL));
		g_assert_true(is_sigil);
		/* the sigil is guarded: it cannot be taken yet */
		lf_online_client_update_position(f->client, sigil[0], sigil[1] - 1.0, sigil[2], 0.0);
		run_for(f, 0.3);
		g_assert_true(lf_online_world_request(world, LF_WORLD_ACTION_RAID, 0, "sigil", 0));
		g_assert_true(run_until(f, heard_guarded));
	}

	/* the warden falls: the stone is unguarded, taking it closes the gate */
	lf_online_client_update_position(f->client, view.pos[0], view.pos[1], view.pos[2], 0.0);
	run_for(f, 0.3);
	g_assert_true(run_until(f, warden_down));
	{
		gdouble sigil[3];

		g_assert_true(lf_online_world_get_sigil(world, raid->plane_room, sigil));
		lf_online_client_update_position(f->client, sigil[0], sigil[1] - 1.0, sigil[2], 0.0);
	}
	run_for(f, 0.3);
	g_assert_true(lf_online_world_request(world, LF_WORLD_ACTION_RAID, 0, "sigil", 0));
	g_assert_true(run_until(f, heard_closed));
	g_assert_true(heard(f, "raid:Oblivion Gate of Testtown:Oblivion Gate of Testtown paid you"));
	g_assert_cmpuint(lf_server_raids_get_count(raids, LF_RAID_KIND_GATE, LF_RAID_STATE_WON), ==, 1);
	/* the plane is gone: the game is back in the street and the source forgot it */
	g_assert_true(run_until(f, outside_again));
	g_assert_null(lf_online_world_find_raid(world, f->room));

	/* back in the street's room (the online feature reports it; here the test does) */
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_online_client_enter(f->client, f->room, feet[0] - origin[0], feet[1] - origin[1],
	                                     feet[2] - origin[2], 0.0));
	g_assert_true(run_until(f, in_room));
	/* the plane's room memory is not kept in the store (M19 integration) */
	{
		g_autoptr(GVariant) memory = NULL;
		g_autoptr(GError) error = NULL;

		lf_server_world_save_rooms(lf_server_get_world(f->server));
		memory = lf_server_store_load_record(lf_server_get_store(f->server), LF_SERVER_RECORD_ROOM,
		                                     raid->plane_room, &error);
		g_assert_null(memory);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}

	/* a wrecked building's doors stay shut while the realm says so */
	lf_server_world_notify(lf_server_get_world(f->server), "brienne", LF_WORLD_EVENT_TOWN, 0, f->room,
	                       "Testtown|65793|2", 1);
	g_assert_true(run_until(f, heard_town));
	g_assert_true(lf_online_world_is_wrecked(world, f->room, 65793));
	g_assert_cmpuint(lf_online_world_get_wrecked_count(world, f->room), ==, 1);
	locked = lf_hook_event_new(LF_HOOK_BUILDING_LOCKED);
	lf_hook_event_set_int(locked, "building-key", 65793);
	lf_hook_event_set_boolean(locked, "locked", FALSE);
	lf_hook_bus_emit(lf_session_get_hooks(f->session), locked);
	g_assert_cmpint(lf_hook_event_get_decision(locked), ==, LF_HOOK_DECISION_DENY);
	plane_wanted = NULL;
}
/* the gaps unit: the party target cast (on_spell_cast()) */
static gboolean
mira_seen(Fx *f)
{
	LfOnlineParty *party;
	g_autoptr(GArray) ids = NULL;
	guint i;

	party = lf_online_party_get_for_client(f->client);
	if (party == NULL || lf_online_party_get_member(party, "bot-mira") == NULL)
		return FALSE;
	ids = lf_online_client_list_entities(f->client);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;

		if (lf_online_client_get_entity(f->client, g_array_index(ids, guint64, i), &kind, &name, NULL,
		                                NULL, NULL) &&
		    kind == LF_ONLINE_ENTITY_PLAYER && g_strcmp0(name, "Mira") == 0)
			return TRUE;
	}
	return FALSE;
}

static gboolean
heard_heal_answer(Fx *f)
{
	return heard(f, "spell:Heal-Health:") || heard(f, "refused::");
}

static LfHookDecision
cast_spell(
	Fx          *f,
	const gchar *text
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;

	manager = lf_entity_get_effects(LF_ENTITY(lf_session_get_player(f->session)));
	spell = lf_world_spell_from_text(text, &error);
	g_assert_no_error(error);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, spell, TRUE, &error));
	g_assert_no_error(error);
	event = lf_hook_event_new(LF_HOOK_SPELL_CAST);
	lf_hook_event_set_int(event, "caster-load-id", (gint64)LF_ENTITY_PLAYER_LOAD_ID);
	lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	return lf_hook_event_get_decision(event);
}

static void
test_party_cast(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) invite = NULL;
	g_autoptr(GVariant) accept = NULL;
	g_autoptr(GError) error = NULL;
	LfServerCombatStats stats;
	LfOnlineParty *party;
	gfloat feet[3];

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	arrive(f);
	lf_session_get_player_position(f->session, feet);
	/* a member in the same room: a bot of the realm, invited and accepting */
	g_assert_true(lf_server_add_bot(f->server, "bot-mira", "Mira", f->room, feet[0] + 1.5, feet[1],
	                                feet[2], 0.0, &error));
	g_assert_no_error(error);
	invite = g_variant_ref_sink(g_variant_new("(yssu)", (guint8)LF_PARTY_COMMAND_INVITE, "bot-mira",
	                                          "", 0u));
	accept = g_variant_ref_sink(g_variant_new("(yssu)", (guint8)LF_PARTY_COMMAND_ACCEPT, "brienne",
	                                          "", 0u));
	g_assert_true(lf_server_groups_handle(lf_server_get_groups(f->server), "brienne",
	                                      LF_ONLINE_OPCODE_PARTY, invite));
	g_assert_true(lf_server_groups_handle(lf_server_get_groups(f->server), "bot-mira",
	                                      LF_ONLINE_OPCODE_PARTY, accept));
	g_assert_true(run_until(f, mira_seen));
	party = lf_online_party_get_for_client(f->client);

	/* --- without a party target the cast is the game's own --- */
	g_assert_true(lf_online_party_set_target(party, NULL));
	g_assert_cmpint(cast_spell(f, "touch;magic;Heal-Health:1,0,1,0,0,1,6,6,0,0,1"), !=,
	                LF_HOOK_DECISION_DENY);

	/* --- a touch heal with the member targeted: the local cast is called
	 * off and the realm casts it at the member's body (a friend's spell) --- */
	g_assert_true(lf_online_party_set_target(party, "bot-mira"));
	g_assert_cmpint(cast_spell(f, "touch;magic;Heal-Health:1,0,1,0,0,1,6,6,0,0,1"), ==,
	                LF_HOOK_DECISION_DENY);
	g_assert_true(run_until(f, heard_heal_answer));
	g_assert_true(heard(f, "spell:Heal-Health:landed:"));
	lf_server_world_get_combat_stats(lf_server_get_world(f->server), &stats);
	g_assert_cmpuint(stats.player_casts, ==, 1);

	/* --- a spell on oneself stays local even with a target --- */
	g_assert_cmpint(cast_spell(f, "caster;magic;Heal-Health:1,0,1,0,0,1,6,6,0,0,1"), !=,
	                LF_HOOK_DECISION_DENY);
	run_for(f, 0.2);
	lf_server_world_get_combat_stats(lf_server_get_world(f->server), &stats);
	g_assert_cmpuint(stats.player_casts, ==, 1);
}

/*
 * The gaps unit (M18 left the estate authority's move to another town
 * covered by real data only): the session source, standing in the
 * dungeon, verifies a claim on a building of the town elsewhere: it moves
 * its session to the town's pixel, finds the building by its key and
 * overwrites the client's facts with the world's; a key the town lacks
 * and a pixel without a town are not found.
 */
static void
test_estate_authority_moves(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(GPtrArray) buildings = NULL;
	g_autoptr(GError) error = NULL;
	const LfBuildingInfo *wanted;
	LfServerBuilding building;
	LfWorld *world;
	gint x;
	gint y;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	world = lf_session_get_world(f->session);
	/* --- the town's buildings, read once from there --- */
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	buildings = lf_online_estate_town_buildings(f->session);
	wanted = NULL;
	for (i = 0; buildings != NULL && i < buildings->len && wanted == NULL; i++) {
		const LfBuildingInfo *info = (const LfBuildingInfo *)g_ptr_array_index(buildings, i);

		if (info != NULL)
			wanted = info;
	}
	if (wanted == NULL) {
		g_test_skip("the synthetic town has no buildings");
		return;
	}
	/* --- back to an empty pixel: the authority must move to verify --- */
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_EMPTY_X, LF_TS_EMPTY_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	source = lf_server_session_source_new(f->session);
	memset(&building, 0, sizeof(building));
	building.map_x = LF_TS_TOWN_X;
	building.map_y = LF_TS_TOWN_Y;
	building.building_key = wanted->key;
	/* the client's lies: another type, a palace's quality, a made-up name */
	building.building_type = (gint)wanted->building_type == 0 ? 1 : 0;
	building.quality = 99;
	building.region = 7;
	building.name = g_strdup("Not Really");
	(void)lf_server_estate_authority_verify_building(LF_SERVER_ESTATE_AUTHORITY(source), "wren", &building,
	                                                 &error);
	/* whatever the rules say of its type, the world's facts were taken */
	g_clear_error(&error);
	lf_world_get_map_pixel(world, &x, &y);
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	g_assert_cmpint(building.building_type, ==, (gint)wanted->building_type);
	g_assert_cmpint(building.quality, ==, wanted->quality);
	g_assert_cmpint(building.region, ==, (gint)lf_location_get_region_index(lf_world_get_location(world)));
	if (wanted->name != NULL && wanted->name[0] != '\0')
		g_assert_cmpstr(building.name, ==, wanted->name);
	g_free(building.name);

	/* --- a key the town lacks: not found --- */
	memset(&building, 0, sizeof(building));
	building.map_x = LF_TS_TOWN_X;
	building.map_y = LF_TS_TOWN_Y;
	building.building_key = 999999;
	g_assert_false(lf_server_estate_authority_verify_building(LF_SERVER_ESTATE_AUTHORITY(source), "wren",
	                                                          &building, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_free(building.name);
	/* --- a pixel without a town, and one off the map --- */
	memset(&building, 0, sizeof(building));
	building.map_x = LF_TS_EMPTY_X;
	building.map_y = LF_TS_EMPTY_Y;
	building.building_key = wanted->key;
	g_assert_false(lf_server_estate_authority_verify_building(LF_SERVER_ESTATE_AUTHORITY(source), "wren",
	                                                          &building, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	building.map_x = 5000;
	g_assert_false(lf_server_estate_authority_verify_building(LF_SERVER_ESTATE_AUTHORITY(source), "wren",
	                                                          &building, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_free(building.name);
}

/* ------------------------------------------------------------------ */
/* the gaps unit: the /bots slash command's parsing (U17.3)          */

static void
on_notice(
	LfOnlineClient *client,
	gint            kind,
	const gchar    *text,
	gpointer        user_data
){
	(void)client;
	(void)kind;
	g_ptr_array_add(((Fx *)user_data)->events, g_strdup_printf("notice:%s", text));
}

static gboolean
heard_bots_joined(Fx *f)
{
	return heard_containing(f, "notice:Bots joined:");
}

static gboolean
heard_bots_list(Fx *f)
{
	return heard_containing(f, "notice:Your bots:");
}

static gboolean
heard_bots_dismissed(Fx *f)
{
	return heard_containing(f, "notice:Bots dismissed:");
}

/* the bots of the player's group (the player's own seat not counted) */
static guint
bots_in_group(Fx *f)
{
	g_auto(GStrv) members = NULL;
	guint count;
	guint i;

	members = lf_server_groups_list_members(lf_server_get_groups(f->server), "brienne");
	count = 0;
	for (i = 0; members != NULL && members[i] != NULL; i++)
		if (lf_server_is_player_bot(f->server, members[i]))
			count++;
	return count;
}

/*
 * /bots [fill [N] [ROLE ...] | dismiss | list]: what the game parses
 * (counts, roles, the words) reaches the realm as the "bots" world
 * action; the realm's answers are notices; malformed lines are refused
 * here with LF_ERROR_INVALID_DATA and send nothing
 */
static void
test_bots_command(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMacroRunner *runner;
	gulong notice_id;
	guint refusals;
	guint i;
	const gchar *bad[] = { "/bots fill 0", "/bots fill 99", "/bots fill 1x", "/bots frob",
	                       "/bots fill -2", "/bots dismissall", "/bots fill 2 tank wizard" };

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_object_set(f->config, "bots-enabled", TRUE, "bots-max", 16u, "bots-party-size", 5u, NULL);
	arrive(f);
	notice_id = g_signal_connect(f->client, "notice", G_CALLBACK(on_notice), f);
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(runner);
	g_assert_true(lf_macro_runner_has_command(runner, "bots"));

	/* malformed: refused locally, nothing reaches the realm */
	refusals = f->events->len;
	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_assert_false(lf_macro_runner_execute(runner, bad[i], &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	run_for(f, 0.3);
	g_assert_cmpuint(f->events->len, ==, refusals);
	g_assert_cmpuint(bots_in_group(f), ==, 0);

	/* a count and two roles: two bots join the player's party */
	g_assert_true(lf_macro_runner_execute(runner, "/bots fill 2 tank healer", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, heard_bots_joined));
	g_assert_true(heard_containing(f, "(tank)"));
	g_assert_true(heard_containing(f, "(healer)"));
	g_assert_cmpuint(bots_in_group(f), ==, 2);

	/* the bare command and "list" both list them */
	g_assert_true(lf_macro_runner_execute(runner, "/bots", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, heard_bots_list));
	g_ptr_array_set_size(f->events, 0);
	g_assert_true(lf_macro_runner_execute(runner, "/bots list", &error));
	g_assert_true(run_until(f, heard_bots_list));

	/* a role without a count: one bot of that role */
	g_ptr_array_set_size(f->events, 0);
	g_assert_true(lf_macro_runner_execute(runner, "/bots fill damage", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, heard_bots_joined));
	g_assert_true(heard_containing(f, "(damage)"));
	g_assert_cmpuint(bots_in_group(f), ==, 3);

	/* dismiss sends them all away */
	g_assert_true(lf_macro_runner_execute(runner, "/bots dismiss", &error));
	g_assert_no_error(error);
	g_assert_true(run_until(f, heard_bots_dismissed));
	g_assert_true(heard_containing(f, "notice:Bots dismissed: 3"));
	g_assert_cmpuint(bots_in_group(f), ==, 0);
	g_signal_handler_disconnect(f->client, notice_id);
}

/* ------------------------------------------------------------------ */
/* The gaps unit G5: the realm's WoW style death in the game          */

static LfSpiritState spirit_wanted;

static gboolean
spirit_in_state(Fx *f)
{
	return lf_spirit_get_state(lf_spirit_get_for_session(f->session)) == spirit_wanted;
}

/*
 * A realm with death-spirit: its foe kills the player; the game's spirit
 * follows the realm (the local player falls, the prompt), the release is
 * asked and the ghost stands at the room's stone the realm chose, the
 * rising at the corpse is asked and done with the realm's numbers.
 */
static void
test_spirit_death(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSpirit *spirit;
	const gchar *name;
	gboolean stone;
	gfloat corpse[3];

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_object_set(f->config, "death-spirit", TRUE, "foe-aggro-radius", 30.0, "foe-attack-interval", 0.2, NULL);
	arrive(f);
	spirit = lf_spirit_get_for_session(f->session);
	g_assert_nonnull(spirit);
	lf_session_get_player_position(f->session, corpse);
	g_assert_true(lf_server_world_rescale_foe(lf_server_get_world(f->server), f->room, 7001, 500, 500, 500));

	/* --- the realm's foe kills: the game's spirit follows --- */
	spirit_wanted = LF_SPIRIT_STATE_DEAD;
	g_assert_true(run_until(f, spirit_in_state));
	g_assert_true(lf_spirit_is_realm(spirit));
	g_assert_true(lf_session_is_player_dead(f->session));
	g_assert_cmpstr(lf_spirit_get_killer(spirit), ==, "Ghoul");

	/* --- the release is the realm's: the ghost at the room's stone --- */
	g_assert_true(lf_spirit_release(spirit, &error));
	g_assert_no_error(error);
	spirit_wanted = LF_SPIRIT_STATE_GHOST;
	g_assert_true(run_until(f, spirit_in_state));
	g_assert_false(lf_session_is_player_dead(f->session));
	g_assert_nonnull(lf_spirit_get_home(spirit, &name, &stone));
	g_assert_true(stone);
	g_assert_cmpstr(name, ==, "the entrance stone");
	g_assert_true(heard(f, "spirit:the entrance stone:released;serial=1;state=ghost"));

	/* --- back at the corpse (the realm sees the ghost there): risen --- */
	lf_online_client_update_position(f->client, corpse[0], corpse[1], corpse[2], 0.0);
	run_for(f, 0.5);
	g_assert_true(lf_spirit_resurrect_at_corpse(spirit, &error));
	g_assert_no_error(error);
	spirit_wanted = LF_SPIRIT_STATE_ALIVE;
	g_assert_true(run_until(f, spirit_in_state));
	g_assert_true(heard(f, "spirit:corpse:risen;serial=1;state=alive;how=corpse"));
	g_assert_false(lf_session_is_player_dead(f->session));
}

/* tab targeting: a puppet is the realm's foe by its realm id, hostile; the
 * realm tells which player its foe fights, so the target-of-target is the
 * player */
static gboolean
foe_fights_player(Fx *f)
{
	g_autoptr(LfTargetUnit) of = NULL;

	of = lf_targeting_get_target_of_target(lf_targeting_get_for_session(f->session));
	return of != NULL && of->kind == LF_TARGET_KIND_ENTITY && of->id == LF_ENTITY_PLAYER_LOAD_ID;
}

static void
test_puppet_targeting(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfTargetUnit) unit = NULL;
	g_autoptr(LfTargetUnit) target = NULL;
	LfTargeting *targeting;
	LfEnemy *puppet;
	guint64 foe;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_object_set(f->world.config, "combat-tab-targeting", TRUE, NULL);
	arrive(f);
	foe = lf_server_world_get_entity_id(lf_server_get_world(f->server), f->room, 7001);
	g_assert_cmpuint(foe, !=, 0);
	run_for(f, 0.3);
	puppet = lf_world_game_get_puppet(f->game, foe);
	g_assert_nonnull(puppet);
	/* the session alone sees a passive enemy */
	g_assert_false(lf_enemy_is_hostile(puppet));

	/* --- the world game's amendment: the realm id, hostile --- */
	targeting = lf_targeting_get_for_session(f->session);
	unit = lf_targeting_find_realm_unit(targeting, foe);
	g_assert_nonnull(unit);
	g_assert_cmpint(unit->kind, ==, LF_TARGET_KIND_ENTITY);
	g_assert_cmpuint(unit->id, ==, lf_entity_get_load_id(LF_ENTITY(puppet)));
	g_assert_cmpint(unit->reaction, ==, LF_TARGET_REACTION_HOSTILE);
	g_assert_true(lf_targeting_set_target(targeting, unit->kind, unit->id));
	target = lf_targeting_get_target_unit(targeting);
	g_assert_cmpuint(target->realm_id, ==, foe);
	/* Tab finds it, and auto-attack takes it (hostile through the amendment) */
	g_assert_true(lf_targeting_start_attack(targeting, NULL));
	g_assert_true(lf_targeting_stop_attack(targeting, NULL));

	/* --- the realm's foe fights the player: its target-of-target --- */
	lf_multibox_attach(f->session, f->client);
	/* a tank's taunt turns the realm's foe on the player (U17.3); the
	 * fixture's foe stands farther than the aggro radius */
	g_object_set(f->config, "foe-aggro-radius", 200.0, NULL);
	g_assert_true(lf_online_world_request(lf_online_world_get_for_client(f->client), LF_WORLD_ACTION_TAUNT,
	                                      foe, NULL, 0));
	for (i = 0; i < 40 && !foe_fights_player(f); i++)
		run_for(f, 0.25);

	g_assert_cmpstr(lf_server_world_get_foe_target(lf_server_get_world(f->server), f->room, foe), ==,
	                lf_online_client_get_account(f->client));
	g_assert_true(foe_fights_player(f));
	g_assert_true(lf_macro_runner_resolve_unit(lf_macro_runner_get_for_session(f->session), "targettarget",
	                                           FALSE, NULL));

	/* --- offline again: the puppets go, the target with them --- */
	lf_online_client_disconnect(f->client);
	run_for(f, 0.3);
	lf_targeting_update(targeting, 0.016);
	g_assert_null(lf_targeting_find_realm_unit(targeting, foe));
	g_assert_false(lf_targeting_get_target(targeting, NULL, NULL));
}

/*
 * One path for a target's realm id (the gaps pass, batch 3): the
 * multibox's own target report and tab targeting's target-unit both used
 * to carry a realm foe's id.  Now, with tab targeting off, the classic
 * target (the macro runner's) on a realm foe goes out on target-unit by
 * its id, and the multibox's report says nothing of it (no foe in a
 * member-target); a member's realm foe heard on unit-target is what
 * /assist takes, the very puppet.
 */
typedef struct {
	guint64 body;     /* the unit-target heard by bot-mira */
	guint8  kind;
	guint64 id;
	guint   unit_targets;
	guint   member_foes;  /* member-targets naming a foe, heard by bot-mira */
} OnePath;

static void
on_one_path_bot(
	LfServer    *server,
	const gchar *account,
	guint        opcode,
	GVariant    *payload,
	gpointer     user_data
){
	OnePath *heard;

	(void)server;
	heard = (OnePath *)user_data;
	if (g_strcmp0(account, "bot-mira") != 0)
		return;
	if (opcode == LF_ONLINE_OPCODE_UNIT_TARGET) {
		g_variant_get(payload, "(tyt)", &heard->body, &heard->kind, &heard->id);
		heard->unit_targets++;
	} else if (opcode == LF_ONLINE_OPCODE_MEMBER_TARGET) {
		guint8 kind;

		g_variant_get_child(payload, 2, "y", &kind);
		if (kind == LF_MULTIBOX_TARGET_FOE)
			heard->member_foes++;
	}
}

static void
test_one_target_path(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) invite = NULL;
	g_autoptr(GVariant) accept = NULL;
	g_autoptr(GVariant) told = NULL;
	g_autoptr(GError) error = NULL;
	LfMacroRunner *runner;
	LfMultibox *multibox;
	LfEnemy *puppet;
	OnePath heard;
	gulong handler;
	gboolean assisted;
	gfloat feet[3];
	guint64 foe;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	memset(&heard, 0, sizeof(heard));
	arrive(f);
	foe = lf_server_world_get_entity_id(lf_server_get_world(f->server), f->room, 7001);
	g_assert_cmpuint(foe, !=, 0);
	run_for(f, 0.3);
	puppet = lf_world_game_get_puppet(f->game, foe);
	g_assert_nonnull(puppet);
	g_object_set(f->world.config, "combat-tab-targeting", FALSE, NULL);

	/* --- Mira, a realm bot, in Brienne's group and room --- */
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_server_add_bot(f->server, "bot-mira", "Mira", f->room, feet[0] + 1.5, feet[1],
	                                feet[2], 0.0, &error));
	g_assert_no_error(error);
	invite = g_variant_ref_sink(g_variant_new("(yssu)", (guint8)LF_PARTY_COMMAND_INVITE, "bot-mira",
	                                          "", 0u));
	accept = g_variant_ref_sink(g_variant_new("(yssu)", (guint8)LF_PARTY_COMMAND_ACCEPT, "brienne",
	                                          "", 0u));
	g_assert_true(lf_server_groups_handle(lf_server_get_groups(f->server), "brienne",
	                                      LF_ONLINE_OPCODE_PARTY, invite));
	g_assert_true(lf_server_groups_handle(lf_server_get_groups(f->server), "bot-mira",
	                                      LF_ONLINE_OPCODE_PARTY, accept));
	g_assert_true(run_until(f, mira_seen));
	handler = g_signal_connect(f->server, "bot-message", G_CALLBACK(on_one_path_bot), &heard);

	/* --- Brienne's classic target, the realm's foe: on target-unit only --- */
	multibox = lf_multibox_attach(f->session, f->client);
	g_assert_nonnull(multibox);
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(runner);
	lf_macro_runner_set_target(runner, LF_ENTITY(puppet));
	for (i = 0; i < 60 && heard.unit_targets == 0; i++) {
		lf_multibox_update(multibox, 0.1);
		run_for(f, 0.05);
	}
	g_assert_cmpuint(heard.unit_targets, >, 0);
	g_assert_cmpuint(heard.body, ==, lf_online_client_get_entity_id(f->client));
	g_assert_cmpint(heard.kind, ==, LF_ONLINE_UNIT_TARGET_FOE);
	g_assert_cmpuint(heard.id, ==, foe);
	/* a few more frames: the multibox's own report never names the foe */
	for (i = 0; i < 10; i++) {
		lf_multibox_update(multibox, 0.1);
		run_for(f, 0.02);
	}
	g_assert_cmpuint(heard.member_foes, ==, 0);

	/* --- Mira targets the foe by id: Brienne's /assist Mira takes the very puppet --- */
	lf_macro_runner_set_target(runner, NULL);
	told = g_variant_ref_sink(g_variant_new("(yt)", (guint8)LF_ONLINE_UNIT_TARGET_FOE, foe));
	g_assert_cmpuint(lf_server_relay_unit_target(f->server, "bot-mira", told), >, 0);
	assisted = FALSE;
	for (i = 0; i < 40 && !assisted; i++) {
		run_for(f, 0.05);
		assisted = lf_multibox_assist(multibox, "Mira", NULL);
	}
	g_assert_true(assisted);
	g_assert_true(lf_macro_runner_get_target(runner) == LF_ENTITY(puppet));
	g_signal_handler_disconnect(f->server, handler);
}

gint
main(
	gint   argc,
	gchar *argv[]
){
	/* the isolated directories hold no GSettings schemas: no proxy lookups */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/online/world-game/session-source", Fx, NULL, fx_setup, test_session_source,
	           fx_teardown);
	g_test_add("/online/world-game/defer", Fx, NULL, fx_setup, test_defer, fx_teardown);
	g_test_add("/online/world-game/loot-rest-import", Fx, NULL, fx_setup, test_loot_rest_import,
	           fx_teardown);
	g_test_add("/online/world-game/offline-commands", Fx, NULL, fx_setup, test_offline_commands,
	           fx_teardown);
	g_test_add("/online/world-game/travel", Fx, "outside", fx_setup, test_travel, fx_teardown);
	g_test_add("/online/world-game/cloud", Fx, NULL, fx_setup, test_cloud, fx_teardown);
	g_test_add("/online/world-game/raids", Fx, "outside", fx_setup, test_raids, fx_teardown);
	g_test_add("/online/world-game/plane", Fx, "outside", fx_setup, test_plane, fx_teardown);
	g_test_add("/online/world-game/weather", Fx, NULL, fx_setup, test_weather, fx_teardown);
	g_test_add("/online/world-game/loot-window", Fx, NULL, fx_setup, test_loot_window, fx_teardown);
	g_test_add("/online/world-game/ranged", Fx, NULL, fx_setup, test_ranged, fx_teardown);
	g_test_add("/online/world-game/party-cast", Fx, NULL, fx_setup, test_party_cast, fx_teardown);
	g_test_add("/online/world-game/spirit-death", Fx, NULL, fx_setup, test_spirit_death, fx_teardown);
	g_test_add("/online/world-game/puppet-targeting", Fx, NULL, fx_setup, test_puppet_targeting, fx_teardown);
	g_test_add("/online/world-game/one-target-path", Fx, NULL, fx_setup, test_one_target_path, fx_teardown);
	g_test_add("/online/world-game/estate-authority-moves", Fx, NULL, fx_setup, test_estate_authority_moves,
	           fx_teardown);
	g_test_add("/online/world-game/bots-command", Fx, NULL, fx_setup, test_bots_command, fx_teardown);
	return g_test_run();
}
