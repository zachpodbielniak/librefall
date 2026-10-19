/*
 * test-multibox.c - multiboxing: the profiles of a launch, the macro
 *                   conditions of the group, /follow, /assist, /target
 *                   and the key broadcast in a session (M16, U16.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: isolated XDG directories, the synthetic ARENA2 of the
 * session fixture with a new game, a TLS realm on 127.0.0.1 in the same
 * process (as test-online-party-game.c) and two guests: Aldric (a bare
 * client) leads the party, Brienne plays the session with its
 * #LfMultibox.  The broadcast links live in a temporary runtime
 * directory.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#define STEP (1.0 / 60.0)

typedef struct {
	LfTsWorld       world;
	LfSession      *session;
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	LfServerConfig *config;
	LfServer       *server;
	LfOnlineClient *leader;     /* Aldric */
	LfOnlineClient *player;     /* Brienne, the session's */
	LfMultibox     *multibox;   /* Brienne's */
	gchar          *room;       /* the room Brienne entered */
	GPtrArray      *heard;      /* Aldric's member targets: "member:kind:name:account:room" */
	gboolean        skipped;
} Fx;

typedef gboolean (*Condition) (Fx *f);

/* ------------------------------------------------------------------ */
/* The fixture                                                        */

/* Brienne's position to the realm, as the online feature reports it */
static void
report_player(Fx *f)
{
	g_autofree gchar *room = NULL;
	LfOnlineSpaceKind kind;
	LfWorld *world;
	gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat feet[3];
	gint x;
	gint y;

	if (lf_online_client_get_state(f->player) != LF_ONLINE_STATE_ONLINE)
		return;
	world = lf_session_get_world(f->session);
	room = lf_online_room_key_for_world(world);
	if (room == NULL || !lf_online_room_key_parse(room, &kind, &x, &y))
		return;
	if (kind == LF_ONLINE_SPACE_EXTERIOR)
		g_assert_true(lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, origin));
	lf_session_get_player_position(f->session, feet);
	if (g_strcmp0(room, f->room) != 0) {
		g_assert_true(lf_online_client_enter(f->player, room, feet[0] - origin[0], feet[1] - origin[1],
		                                     feet[2] - origin[2], 0.0));
		g_free(f->room);
		f->room = g_steal_pointer(&room);
		return;
	}
	lf_online_client_update_position(f->player, feet[0] - origin[0], feet[1] - origin[1],
	                                 feet[2] - origin[2], 0.0);
}

static void
fx_iterate(Fx *f)
{
	g_main_context_iteration(NULL, FALSE);
	lf_online_client_iterate(f->leader);
	lf_online_client_iterate(f->player);
	lf_server_iterate(f->server);
	report_player(f);
	if (f->multibox != NULL)
		lf_multibox_update(f->multibox, 0.001);
}

static gboolean
run_until(
	Fx        *f,
	Condition  condition
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + 15 * G_USEC_PER_SEC;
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

static gboolean
both_online(Fx *f)
{
	return lf_online_client_get_state(f->leader) == LF_ONLINE_STATE_ONLINE &&
	       lf_online_client_get_state(f->player) == LF_ONLINE_STATE_ONLINE;
}

static gboolean
grouped(Fx *f)
{
	g_autoptr(GPtrArray) a = NULL;
	g_autoptr(GPtrArray) b = NULL;

	a = lf_online_party_get_members(lf_online_party_get_for_client(f->leader));
	b = lf_online_party_get_members(lf_online_party_get_for_client(f->player));
	return a->len == 2 && b->len == 2;
}

static gboolean
invited(Fx *f)
{
	g_auto(GStrv) invites = NULL;

	invites = lf_online_party_get_invites(lf_online_party_get_for_client(f->player));
	return invites[0] != NULL;
}

/* Aldric's client hears what Brienne targets */
static void
on_leader_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	const gchar *member;
	const gchar *room;
	const gchar *name;
	const gchar *account;
	guint8 kind;
	gdouble x;
	gdouble y;
	gdouble z;

	(void)client;
	if (opcode != LF_ONLINE_OPCODE_MEMBER_TARGET)
		return;
	g_variant_get(payload, "(&s&sy&s&sddd)", &member, &room, &kind, &name, &account, &x, &y, &z);
	g_ptr_array_add(((Fx *)user_data)->heard,
	                g_strdup_printf("%s:%s:%s:%s:%s", member,
	                                lf_enum_to_nick(LF_TYPE_MULTIBOX_TARGET_KIND, kind), name, account, room));
}

static LfOnlineClient *
connect_guest(
	Fx          *f,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, f->cert, &error));
	g_assert_no_error(error);
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(f->server),
	                                       LF_ONLINE_MODE_GUEST, "", "", name, "box-2"));
	return client;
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

	(void)data;
	memset(f, 0, sizeof(*f));
	f->dir = g_dir_make_tmp("lf-multibox-XXXXXX", &error);
	g_assert_no_error(error);
	f->cert = g_build_filename(f->dir, "cert.pem", NULL);
	f->key = g_build_filename(f->dir, "key.pem", NULL);
	f->heard = g_ptr_array_new_with_free_func(g_free);
	if (!lf_online_tls_generate_self_signed("localhost", 2, f->cert, f->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		f->skipped = TRUE;
		return;
	}

	/* the game: a new game on the synthetic data (the start dungeon) */
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 3, "saves-dir", saves, "debug-god-mode", TRUE,
	             "saves-autosave", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);

	/* the realm; movement is checked loosely (the test steps the game
	 * faster than the wall clock) */
	store = g_build_filename(f->dir, "realm.db", NULL);
	f->config = lf_server_config_new();
	g_object_set(f->config, "bind", "127.0.0.1", "port", 0u, "store", store, "tls-certificate",
	             f->cert, "tls-key", f->key, "auth-burst", 50u, "auth-rate", 50.0, NULL);
	f->server = lf_server_new(f->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(f->server, &error));
	g_assert_no_error(error);

	f->leader = connect_guest(f, "Aldric");
	f->player = connect_guest(f, "Brienne");
	g_assert_true(run_until(f, both_online));
	g_signal_connect(f->leader, "message", G_CALLBACK(on_leader_message), f);
	f->multibox = lf_multibox_attach(f->session, f->player);
	g_assert_true(lf_multibox_get_for_session(f->session) == f->multibox);
	g_assert_true(lf_multibox_attach(f->session, f->player) == f->multibox);

	/* Aldric invites Brienne, who accepts */
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(f->leader), "Brienne"));
	g_assert_true(run_until(f, invited));
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(f->player), NULL, TRUE));
	g_assert_true(run_until(f, grouped));
}

static void
remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = g_build_filename(path, name, NULL);

		if (g_file_test(child, G_FILE_TEST_IS_DIR))
			remove_tree(child);
		else
			g_unlink(child);
	}
	g_rmdir(path);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	if (f->leader != NULL)
		lf_online_client_disconnect(f->leader);
	if (f->player != NULL)
		lf_online_client_disconnect(f->player);
	if (f->server != NULL) {
		lf_server_stop(f->server);
		g_clear_object(&f->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&f->session);
	g_clear_object(&f->leader);
	g_clear_object(&f->player);
	g_clear_object(&f->config);
	if (!f->skipped)
		lf_ts_world_teardown(&f->world);
	g_ptr_array_unref(f->heard);
	g_free(f->room);
	if (f->dir != NULL)
		remove_tree(f->dir);
	g_free(f->dir);
	g_free(f->cert);
	g_free(f->key);
}

static const gchar *
account_of(LfOnlineClient *client)
{
	return lf_online_client_get_account(client);
}

/* Brienne's position in her room's frame, from the session */
static void
my_room_position(
	Fx      *f,
	gdouble *out
){
	LfOnlineSpaceKind kind;
	LfWorld *world;
	gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat feet[3];
	gint x;
	gint y;

	g_assert_nonnull(f->room);
	g_assert_true(lf_online_room_key_parse(f->room, &kind, &x, &y));
	world = lf_session_get_world(f->session);
	if (kind == LF_ONLINE_SPACE_EXTERIOR)
		g_assert_true(lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, origin));
	lf_session_get_player_position(f->session, feet);
	out[0] = (gdouble)(feet[0] - origin[0]);
	out[1] = (gdouble)(feet[1] - origin[1]);
	out[2] = (gdouble)(feet[2] - origin[2]);
}

/* Aldric in Brienne's room at @offset metres along x from her */
static void
leader_near(
	Fx      *f,
	gdouble  offset
){
	gdouble at[3];

	run_for(f, 0.2);
	my_room_position(f, at);
	g_assert_true(lf_online_client_enter(f->leader, f->room, at[0] + offset, at[1], at[2], 0.0));
}

static gboolean
sees_leader(Fx *f)
{
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(f->player);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;

		if (lf_online_client_get_entity(f->player, g_array_index(ids, guint64, i), &kind, &name, NULL,
		                                NULL, NULL) &&
		    kind == LF_ONLINE_ENTITY_PLAYER && g_strcmp0(name, "Aldric") == 0)
			return TRUE;
	}
	return FALSE;
}

/* flat metres between Brienne and Aldric's replicated body */
static gdouble
distance_to_leader(Fx *f)
{
	g_autoptr(GArray) ids = NULL;
	gdouble mine[3];
	guint i;

	my_room_position(f, mine);
	ids = lf_online_client_list_entities(f->player);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		gdouble where[3];

		if (lf_online_client_get_entity(f->player, g_array_index(ids, guint64, i), &kind, &name, where,
		                                NULL, NULL) &&
		    kind == LF_ONLINE_ENTITY_PLAYER && g_strcmp0(name, "Aldric") == 0)
			return hypot(where[0] - mine[0], where[2] - mine[2]);
	}
	g_assert_not_reached();
	return 0.0;
}

/* steps the game while the realm runs, until Brienne is within @metres
 * of Aldric or @seconds of game time passed */
static gboolean
walk_until_near(
	Fx      *f,
	gdouble  metres,
	gdouble  seconds
){
	guint i;

	for (i = 0; i < (guint)(seconds / STEP); i++) {
		lf_session_step(f->session, STEP);
		g_main_context_iteration(NULL, FALSE);
		lf_online_client_iterate(f->leader);
		lf_online_client_iterate(f->player);
		lf_server_iterate(f->server);
		report_player(f);
		lf_multibox_update(f->multibox, STEP);
		if (i % 10 == 0)
			g_usleep(2000);
		if (distance_to_leader(f) <= metres)
			return TRUE;
	}
	return FALSE;
}

/* the synthetic dungeon has no floor: walking happens outside */
static void
go_outside(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	guint i;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	if (lf_world_get_arrival(world, &arrival)) {
		lf_session_teleport_player(f->session, arrival.position);
		lf_session_set_player_look(f->session, arrival.yaw, 0.0f);
	}
	for (i = 0; i < 120; i++)
		lf_session_step(f->session, STEP);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
}

static void
press(
	Fx          *f,
	const gchar *action
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
	lf_hook_event_set_string(event, "action", action);
	lf_hook_event_set_boolean(event, "pressed", TRUE);
	lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
}

static void
count_action(
	LfMultiboxLink *link,
	const gchar    *action,
	gpointer        user_data
){
	(void)link;
	(void)action;
	(*(guint *)user_data)++;
}

/* the gaps unit: the distinct actions a listener heard held down */
static void
count_hold(
	LfMultiboxLink *link,
	const gchar    *action,
	gboolean        down,
	gpointer        user_data
){
	(void)link;
	if (down)
		g_hash_table_add((GHashTable *)user_data, g_strdup(action));
}

static gboolean
no_keys(
	LfInputDevice device,
	gint          code,
	gpointer      user_data
){
	(void)device;
	(void)code;
	(void)user_data;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Without a realm                                                    */

/* the profiles of a launch: N clients, N separate profiles */
static void
test_launch(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) plan = NULL;
	g_auto(GStrv) listed = NULL;
	const gchar *extra[] = { "--arena2", "/data/ARENA2", NULL };
	GHashTable *dirs;
	gchar **argv;
	guint i;

	/* --- the command lines --- */
	plan = lf_multibox_plan_launch(3, NULL, "/usr/bin/librefall", 800, 450, extra, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(plan->len, ==, 3);
	argv = (gchar **)g_ptr_array_index(plan, 0);
	g_assert_cmpstr(argv[0], ==, "/usr/bin/librefall");
	g_assert_cmpstr(argv[1], ==, "--profile");
	g_assert_cmpstr(argv[2], ==, "box-1");
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.leader=true"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.group=box"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.broadcast=true"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.window-x=0"));
	g_assert_cmpstr(argv[g_strv_length(argv) - 2], ==, "--arena2");
	argv = (gchar **)g_ptr_array_index(plan, 1);
	g_assert_cmpstr(argv[2], ==, "box-2");
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.leader=false"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.window-x=800"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.window-y=0"));
	/* three windows tile two by two: the third starts the second row */
	argv = (gchar **)g_ptr_array_index(plan, 2);
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.window-x=0"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.window-y=450"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "video.width=800"));

	/* --- bad launches --- */
	g_assert_null(lf_multibox_plan_launch(1, NULL, "librefall", 800, 450, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_multibox_plan_launch(LF_MULTIBOX_MAX_CLIENTS + 1, NULL, "librefall", 800, 450,
	                                      NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_multibox_plan_launch(2, "../up", "librefall", 800, 450, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_multibox_plan_launch(2, "alt", "librefall", 100, 100, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* --- the profiles: made once, each with its own directories --- */
	g_assert_true(lf_multibox_prepare_profiles(3, "alt", &error));
	g_assert_no_error(error);
	g_assert_true(lf_multibox_prepare_profiles(3, "alt", &error));
	g_assert_no_error(error);
	listed = lf_profile_list();
	dirs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (i = 1; i <= 3; i++) {
		g_autofree gchar *name = lf_multibox_profile_name("alt", i);
		g_autoptr(LfProfile) profile = lf_profile_new(name, &error);
		g_autofree gchar *saves = NULL;
		g_autofree gchar *config = NULL;

		g_assert_no_error(error);
		g_assert_true(lf_profile_exists(profile));
		g_assert_true(g_strv_contains((const gchar * const *)listed, name));
		saves = lf_profile_get_saves_dir(profile);
		config = lf_profile_build_config_path(profile, "config.yaml");
		g_assert_false(g_hash_table_contains(dirs, saves));
		g_assert_false(g_hash_table_contains(dirs, config));
		g_assert_false(g_hash_table_contains(dirs, lf_profile_get_data_dir(profile)));
		g_hash_table_add(dirs, g_strdup(lf_profile_get_data_dir(profile)));
		g_hash_table_add(dirs, g_steal_pointer(&saves));
		g_hash_table_add(dirs, g_steal_pointer(&config));
	}
	g_hash_table_unref(dirs);

	/* one client's configuration is not another's */
	{
		g_autoptr(LfProfile) one = lf_profile_new("alt-1", NULL);
		g_autoptr(LfProfile) two = lf_profile_new("alt-2", NULL);
		g_autofree gchar *path_one = lf_profile_build_config_path(one, "config.yaml");
		g_autofree gchar *path_two = lf_profile_build_config_path(two, "config.yaml");

		g_assert_true(g_file_set_contents(path_one, "multibox:\n  leader: true\n", -1, NULL));
		g_assert_false(g_file_test(path_two, G_FILE_TEST_EXISTS));
	}
}

/* `librefall --multibox 1` is a usage error (nothing starts) */
static void
test_launch_flag(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *root = NULL;
	const gchar *args[] = { "--multibox", "1", NULL };
	gint status;

	root = g_dir_make_tmp("lf-multibox-flag-XXXXXX", &error);
	g_assert_no_error(error);
	status = lf_ts_run_librefall(root, args, NULL, &err);
	g_assert_cmpint(status, ==, 1);
	g_assert_nonnull(strstr(err, "--multibox takes 2 .. 10 clients"));
	g_rmdir(root);
}

static gboolean
fake_units(
	const gchar      *unit,
	gboolean          select,
	LfMacroUnitState *out_state,
	gpointer          user_data
){
	(void)select;
	(void)user_data;
	if (g_ascii_strcasecmp(unit, "Brienne") == 0) {
		out_state->exists = TRUE;
		out_state->member = TRUE;
		return TRUE;
	}
	if (g_ascii_strcasecmp(unit, "party2") == 0) {
		out_state->exists = TRUE;
		out_state->dead = TRUE;
		out_state->member = TRUE;
		return TRUE;
	}
	return FALSE;
}

/* the group's conditions and named units, parsed and evaluated */
static void
test_conditions(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMacroProgram) program = NULL;
	g_autofree gchar *text = NULL;
	LfMacroState state;
	const gchar *unit;

	program = lf_macro_program_parse(
		"/follow [@Brienne,member,nofollow] ; [party,nofollow] Aldric\n"
		"/cast [group:raid] Raid; [group:party] Party; [nogroup] Alone\n"
		"/cast [@party2,dead] Raise; [@party2,help] Heal; [@Nobody,exists] Ghost; [leader] Lead; [member] Ours\n"
		"/invite [@Carl,nomember]\n"
		"/assist [target=Brienne,exists] ; [raid,leader] Boss\n",
		&error);
	g_assert_no_error(error);
	text = lf_macro_program_describe(program);
	g_assert_nonnull(strstr(text, "follow [@Brienne,member,nofollow] ; [party,nofollow] Aldric"));
	g_assert_nonnull(strstr(text, "assist [@Brienne,exists] ; [raid,leader] Boss"));

	/* --- alone --- */
	memset(&state, 0, sizeof(state));
	g_assert_cmpstr(lf_macro_program_select_unit(program, 0, &state, fake_units, NULL, &unit), ==, "");
	g_assert_cmpstr(unit, ==, "Brienne");
	g_assert_null(lf_macro_program_select(program, 0, &state));   /* no resolver: no Brienne */
	g_assert_cmpstr(lf_macro_program_select(program, 1, &state), ==, "Alone");
	g_assert_cmpstr(lf_macro_program_select_unit(program, 2, &state, fake_units, NULL, &unit), ==, "Raise");
	g_assert_cmpstr(unit, ==, "party2");
	g_assert_cmpstr(lf_macro_program_select_unit(program, 3, &state, fake_units, NULL, &unit), ==, "");
	g_assert_cmpstr(unit, ==, "Carl");

	/* --- following: [nofollow] fails, the party target is no member --- */
	state.following = TRUE;
	g_assert_null(lf_macro_program_select_unit(program, 0, &state, fake_units, NULL, NULL));

	/* --- in a party, led by someone else --- */
	memset(&state, 0, sizeof(state));
	state.in_group = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 0, &state), ==, "Aldric");
	g_assert_cmpstr(lf_macro_program_select(program, 1, &state), ==, "Party");
	g_assert_cmpstr(lf_macro_program_select(program, 2, &state), ==, NULL);
	state.target_exists = TRUE;
	state.target_member = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 2, &state), ==, "Ours");
	state.group_leader = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 2, &state), ==, "Lead");

	/* --- a raid leader --- */
	state.in_raid = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 1, &state), ==, "Raid");
	g_assert_cmpstr(lf_macro_program_select_unit(program, 4, &state, NULL, NULL, &unit), ==, "Boss");
	g_assert_null(unit);
	g_assert_cmpstr(lf_macro_program_select_unit(program, 4, &state, fake_units, NULL, &unit), ==, "");
	g_assert_cmpstr(unit, ==, "Brienne");
}

/* the target messages: only well-formed ones pass */
/* lf_multibox_validate_payload() borrows the payload: sunk here */
static gboolean
multibox_valid(
	guint     opcode,
	GVariant *payload
){
	g_autoptr(GVariant) owned = NULL;

	owned = g_variant_ref_sink(payload);
	return lf_multibox_validate_payload(opcode, owned);
}

static void
test_payloads(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) frame = NULL;
	const gchar *room = "exterior:100,200";

	g_assert_true(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", 0, "", "", 0.0, 0.0, 0.0)));
	g_assert_true(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", 1, "Rat", "", 1.0, 2.0, 3.0)));
	g_assert_true(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", 2, "", "guest-1", 0.0, 0.0, 0.0)));
	/* a kind out of range, fields a kind does not use, bad names, numbers */
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 3, "", "", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 0, "Rat", "", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "", "", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat\n", "", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 2, "", "not an account!", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat", "", NAN, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat", "", 0.0, 1.0e9, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(ysdd)", 1, "Rat", 0.0, 0.0)));
	g_assert_true(multibox_valid(LF_ONLINE_OPCODE_MEMBER_TARGET,
	              g_variant_new("(ssyssddd)", "guest-1", room, 1, "Rat", "", 0.0, 0.0, 0.0)));
	/* the gaps unit: a realm foe's id rides in the account field as "#ID" */
	g_assert_true(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", 1, "Rat", "#4294967300", 1.0, 2.0, 3.0)));
	g_assert_true(multibox_valid(LF_ONLINE_OPCODE_MEMBER_TARGET,
	              g_variant_new("(ssyssddd)", "guest-1", room, 1, "Rat", "#17", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat", "#", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat", "#0", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat", "#-3", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat", "#12a", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat", "#99999999999999999999", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_TARGET,
	               g_variant_new("(yssddd)", 1, "Rat", "guest-1", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_MEMBER_TARGET,
	               g_variant_new("(ssyssddd)", "guest-1", "nowhere", 1, "Rat", "", 0.0, 0.0, 0.0)));
	g_assert_false(multibox_valid(LF_ONLINE_OPCODE_PING, g_variant_new("(x)", (gint64)1)));

	/* the protocol refuses to send a bad one, and decodes a good one */
	g_assert_null(lf_online_encode(LF_ONLINE_OPCODE_TARGET, 1,
	                               g_variant_new("(yssddd)", 9, "", "", 0.0, 0.0, 0.0), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	frame = lf_online_encode(LF_ONLINE_OPCODE_TARGET, 1,
	                         g_variant_new("(yssddd)", 1, "Rat", "", 1.0, 2.0, 3.0), &error);
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) payload = NULL;
		guint opcode;
		guint64 sequence;

		payload = lf_online_decode(frame, TRUE, &opcode, &sequence, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(opcode, ==, LF_ONLINE_OPCODE_TARGET);
	}
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_ONLINE_OPCODE, LF_ONLINE_OPCODE_MEMBER_TARGET), ==, "member-target");
}

/* ------------------------------------------------------------------ */
/* In a realm                                                         */

/* /follow walks after the member's replicated body; own input stops it */
static void
test_follow(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMacroRunner *runner;
	gdouble first;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_true(lf_macro_runner_has_command(runner, "follow"));
	g_assert_true(lf_macro_runner_has_command(runner, "stopfollow"));
	g_assert_true(lf_macro_runner_has_command(runner, "assist"));
	g_assert_true(lf_macro_runner_has_command(runner, "multibox"));

	/* errors first: a stranger, the player itself */
	g_assert_false(lf_macro_runner_execute(runner, "/follow Nobody", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/follow", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_multibox_follow(f->multibox, "Brienne", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* --- outside, Aldric twelve metres off --- */
	go_outside(f);
	leader_near(f, 12.0);
	g_assert_true(run_until(f, sees_leader));
	first = distance_to_leader(f);
	g_assert_cmpfloat(first, >, 10.0);

	/* "/follow [@Aldric,member]": the named unit is the argument */
	g_assert_true(lf_macro_runner_execute(runner, "/follow [@Aldric,member,nofollow]", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_multibox_get_following(f->multibox), ==, account_of(f->leader));
	{
		LfMacroState state;

		lf_macro_runner_get_state(runner, &state);
		g_assert_true(state.following);
		g_assert_true(state.in_group);
		g_assert_false(state.group_leader);
	}
	g_assert_true(walk_until_near(f, 3.0 + 1.5, 20.0));
	g_assert_cmpstr(lf_multibox_get_following(f->multibox), ==, account_of(f->leader));

	/* --- Aldric walks on; Brienne keeps up --- */
	{
		gdouble at[3];

		g_assert_true(lf_online_client_get_predicted_position(f->leader, at));
		for (i = 0; i < 40; i++) {
			at[0] += 0.25;
			lf_online_client_update_position(f->leader, at[0], at[1], at[2], 0.0);
			run_for(f, 0.025);
		}
	}
	g_assert_cmpfloat(distance_to_leader(f), >, 5.0);
	g_assert_true(walk_until_near(f, 3.0 + 1.5, 20.0));

	/* --- a view key does not stop it; any other key of the player does --- */
	press(f, "toggle-camera");
	g_assert_nonnull(lf_multibox_get_following(f->multibox));
	press(f, "move-forward");
	g_assert_null(lf_multibox_get_following(f->multibox));
	g_assert_cmpstr(lf_multibox_get_stop_reason(f->multibox), ==, "input");

	/* --- /follow off, and Aldric leaving the group --- */
	g_assert_true(lf_macro_runner_execute(runner, "/follow Aldric", &error));
	g_assert_true(lf_macro_runner_execute(runner, "/follow off", &error));
	g_assert_cmpstr(lf_multibox_get_stop_reason(f->multibox), ==, "stopped");
	g_assert_true(lf_multibox_follow(f->multibox, "aldric", &error));   /* case does not matter */
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(f->leader), LF_PARTY_COMMAND_LEAVE,
	                                   NULL, NULL, 0));
	run_for(f, 0.4);
	g_assert_null(lf_multibox_get_following(f->multibox));
	g_assert_cmpstr(lf_multibox_get_stop_reason(f->multibox), ==, "left");
	g_assert_false(lf_multibox_follow(f->multibox, "Aldric", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

static gboolean
heard_rat(Fx *f)
{
	LfMultiboxTargetKind kind;

	return lf_multibox_get_member_target(f->multibox, account_of(f->leader), &kind, NULL, NULL, NULL, NULL) &&
	       kind == LF_MULTIBOX_TARGET_FOE;
}

static gboolean
heard_member(Fx *f)
{
	LfMultiboxTargetKind kind;

	return lf_multibox_get_member_target(f->multibox, account_of(f->leader), &kind, NULL, NULL, NULL, NULL) &&
	       kind == LF_MULTIBOX_TARGET_MEMBER;
}

static gboolean
leader_heard_two(Fx *f)
{
	return f->heard->len >= 1;
}

/* /assist targets what the member targets; /target names a member */
static void
test_assist(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *expected = NULL;
	LfEntityManager *entities;
	LfMacroRunner *runner;
	LfOnlineParty *party;
	LfEntity *rat;
	const gchar *name;
	const gchar *room;
	gfloat where[3];

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	runner = lf_macro_runner_get_for_session(f->session);
	party = lf_online_party_get_for_client(f->player);

	/* --- in the start dungeon: its rat --- */
	run_for(f, 0.2);
	g_assert_nonnull(f->room);
	entities = lf_session_get_entities(f->session);
	lf_session_get_player_position(f->session, where);
	where[0] += 3.0f;
	rat = LF_ENTITY(lf_entity_manager_spawn_enemy(entities, 0, where, &error));
	g_assert_no_error(error);
	g_assert_nonnull(rat);
	g_assert_nonnull(lf_entity_get_name(rat));
	g_assert_cmpint(lf_entity_get_health(rat), >, 0);
	lf_entity_get_position(rat, where);
	/* a second one of the same name, far from where Aldric sees his:
	 * /assist takes the nearer */
	{
		gfloat away[3];
		LfEntity *other;

		memcpy(away, where, sizeof(away));
		away[0] += 15.0f;
		other = LF_ENTITY(lf_entity_manager_spawn_enemy(entities, 0, away, &error));
		g_assert_no_error(error);
		g_assert_cmpstr(lf_entity_get_name(other), ==, lf_entity_get_name(rat));
	}

	/* nothing told yet */
	g_assert_false(lf_macro_runner_execute(runner, "/assist Aldric", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/assist", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* Aldric (in the same dungeon) targets the rat where he sees it,
	 * a little off where Brienne's world has it */
	g_assert_true(lf_online_client_enter(f->leader, f->room, 0.0, 0.0, 0.0, 0.0));
	g_assert_true(lf_online_client_send(f->leader, LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", (guint8)LF_MULTIBOX_TARGET_FOE, lf_entity_get_name(rat), "",
	                            (gdouble)where[0] + 1.0, (gdouble)where[1], (gdouble)where[2])));
	g_assert_true(run_until(f, heard_rat));
	g_assert_true(lf_multibox_get_member_target(f->multibox, account_of(f->leader), NULL, &name, NULL,
	                                            &room, NULL));
	g_assert_cmpstr(name, ==, lf_entity_get_name(rat));
	g_assert_cmpstr(room, ==, f->room);
	g_assert_true(lf_macro_runner_execute(runner, "/assist Aldric", &error));
	g_assert_no_error(error);
	g_assert_true(lf_macro_runner_get_target(runner) == rat);
	g_assert_null(lf_online_party_get_target(party));

	/* the gaps unit: a realm foe's id that names no body here (no
	 * realm-run room in this world) falls back to the name and the place */
	lf_macro_runner_set_target(runner, NULL);
	g_assert_true(lf_online_client_send(f->leader, LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", (guint8)LF_MULTIBOX_TARGET_FOE, lf_entity_get_name(rat), "#999",
	                            (gdouble)where[0] + 1.0, (gdouble)where[1], (gdouble)where[2] + 0.5)));
	run_for(f, 0.3);
	g_assert_true(lf_macro_runner_execute(runner, "/assist Aldric", &error));
	g_assert_no_error(error);
	g_assert_true(lf_macro_runner_get_target(runner) == rat);

	/* --- Aldric targets Brienne (a member): her party target follows --- */
	g_assert_true(lf_online_client_send(f->leader, LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", (guint8)LF_MULTIBOX_TARGET_MEMBER, "", account_of(f->player),
	                            0.0, 0.0, 0.0)));
	g_assert_true(run_until(f, heard_member));
	g_assert_true(lf_multibox_assist(f->multibox, "Aldric", &error));
	g_assert_no_error(error);
	g_assert_null(lf_macro_runner_get_target(runner));
	g_assert_cmpstr(lf_online_party_get_target(party), ==, account_of(f->player));

	/* a member target outside the group is dropped by the server */
	g_assert_true(lf_online_client_send(f->leader, LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", (guint8)LF_MULTIBOX_TARGET_MEMBER, "", "guest-stranger",
	                            0.0, 0.0, 0.0)));
	run_for(f, 0.3);
	g_assert_true(heard_member(f));
	{
		const gchar *target;

		g_assert_true(lf_multibox_get_member_target(f->multibox, account_of(f->leader), NULL, NULL,
		                                            &target, NULL, NULL));
		g_assert_cmpstr(target, ==, account_of(f->player));
	}

	/* --- /target Aldric: the party target, told to the group --- */
	g_ptr_array_set_size(f->heard, 0);
	g_assert_true(lf_macro_runner_execute(runner, "/target Aldric", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_online_party_get_target(party), ==, account_of(f->leader));
	g_assert_null(lf_macro_runner_get_target(runner));
	{
		LfMacroState state;
		LfMacroUnitState unit;

		lf_macro_runner_get_state(runner, &state);
		g_assert_true(state.target_exists);
		g_assert_true(state.target_member);
		g_assert_false(state.target_hostile);
		g_assert_true(lf_macro_runner_resolve_unit(runner, "Aldric", FALSE, &unit));
		g_assert_true(unit.member);
		g_assert_true(unit.exists);
		g_assert_true(lf_macro_runner_resolve_unit(runner, "party1", FALSE, &unit));
		g_assert_false(lf_macro_runner_resolve_unit(runner, "Nobody", FALSE, &unit));
	}
	g_assert_true(run_until(f, leader_heard_two));
	expected = g_strdup_printf("%s:member::%s:%s", account_of(f->player), account_of(f->leader), f->room);
	g_assert_cmpstr(g_ptr_array_index(f->heard, f->heard->len - 1), ==, expected);

	/* /target of a foe's name: the macro target, which clears the party one */
	{
		g_autofree gchar *line = g_strdup_printf("/target %s", lf_entity_get_name(rat));

		g_assert_true(lf_macro_runner_execute(runner, line, &error));
	}
	g_assert_true(lf_macro_runner_get_target(runner) == rat);
	g_assert_null(lf_online_party_get_target(party));
	g_assert_true(lf_multibox_target(f->multibox, "Aldric", &error));
	g_assert_cmpstr(lf_online_party_get_target(party), ==, account_of(f->leader));
	g_assert_false(lf_multibox_target(f->multibox, "Dragon of Nowhere", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_macro_runner_execute(runner, "/cleartarget", &error));
	g_assert_null(lf_online_party_get_target(party));

	/* --- out of the group, /assist says so --- */
	g_assert_true(lf_online_party_send(party, LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0));
	run_for(f, 0.4);
	g_assert_false(lf_multibox_assist(f->multibox, "Aldric", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* the broadcast: a member replays only the actions of its list; replays
 * do not stop /follow; a leader sends the player's own presses */
static void
test_broadcast(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMultiboxLink) leader = NULL;
	g_autoptr(LfMultiboxLink) member = NULL;
	g_autoptr(LfMultiboxLink) listener = NULL;
	g_autoptr(LfInput) input = NULL;
	g_autofree gchar *runtime = NULL;
	g_autoptr(GHashTable) held = NULL;
	LfMacroRunner *runner;
	guint heard;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	held = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	runtime = g_build_filename(f->dir, "run", NULL);
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_false(lf_macro_runner_execute(runner, "/multibox", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the lists --- */
	lf_multibox_set_broadcast_actions(f->multibox, " action-bar-1-* , jump,console,ui-click");
	g_assert_true(lf_multibox_action_is_broadcast(f->multibox, "jump"));
	g_assert_true(lf_multibox_action_is_broadcast(f->multibox, "action-bar-1-12"));
	g_assert_false(lf_multibox_action_is_broadcast(f->multibox, "action-bar-2-1"));
	g_assert_false(lf_multibox_action_is_broadcast(f->multibox, "attack"));
	g_assert_false(lf_multibox_action_is_broadcast(f->multibox, "console"));
	g_assert_false(lf_multibox_action_is_broadcast(f->multibox, "ui-click"));
	g_assert_false(lf_multibox_action_is_broadcast(f->multibox, "quicksave"));

	/* --- Brienne as a member: the test's leader link presses for her --- */
	leader = lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "box-1", runtime, &error);
	g_assert_no_error(error);
	member = lf_multibox_link_new(LF_MULTIBOX_ROLE_MEMBER, "box", "box-2", runtime, &error);
	g_assert_no_error(error);
	input = lf_input_new(f->world.config, lf_session_get_hooks(f->session));
	lf_input_set_reader(input, no_keys, NULL, NULL);
	lf_multibox_set_input(f->multibox, input);
	lf_multibox_set_link(f->multibox, member);
	for (i = 0; i < 400 && lf_multibox_link_get_peer_count(leader) == 0; i++) {
		lf_multibox_link_iterate(leader);
		fx_iterate(f);
		g_usleep(1000);
	}
	g_assert_cmpuint(lf_multibox_link_get_peer_count(leader), ==, 1);
	g_assert_false(lf_multibox_get_broadcasting(f->multibox));   /* a member does not send */
	g_assert_true(lf_macro_runner_execute(runner, "/multibox", &error));

	/* she follows Aldric; the leader's jump is replayed, the console never */
	g_assert_true(lf_multibox_follow(f->multibox, "Aldric", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_multibox_link_broadcast(leader, "jump"), ==, 1);
	g_assert_cmpuint(lf_multibox_link_broadcast(leader, "console"), ==, 1);
	g_assert_cmpuint(lf_multibox_link_broadcast(leader, "attack"), ==, 1);
	for (i = 0; i < 50 && lf_multibox_get_replayed_count(f->multibox) == 0; i++) {
		lf_multibox_link_iterate(leader);
		fx_iterate(f);
		g_usleep(1000);
	}
	run_for(f, 0.05);
	g_assert_cmpuint(lf_multibox_get_replayed_count(f->multibox), ==, 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "jump"));
	g_assert_false(lf_input_was_pressed(input, "attack"));
	g_assert_cmpstr(lf_multibox_get_following(f->multibox), ==, account_of(f->leader));
	/* the member reported Brienne's name to the leader */
	{
		g_auto(GStrv) names = lf_multibox_link_list_peer_names(leader);

		g_assert_cmpuint(g_strv_length(names), ==, 1);
		g_assert_cmpstr(names[0], ==, "Brienne");
	}

	/* --- Brienne as the leader: her presses go to a listening member --- */
	lf_multibox_set_link(f->multibox, NULL);
	g_clear_object(&member);
	g_clear_object(&leader);
	leader = lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "box-2", runtime, &error);
	g_assert_no_error(error);
	listener = lf_multibox_link_new(LF_MULTIBOX_ROLE_MEMBER, "box", "box-3", runtime, &error);
	g_assert_no_error(error);
	heard = 0;
	g_signal_connect(listener, "action", G_CALLBACK(count_action), &heard);
	g_signal_connect(listener, "hold", G_CALLBACK(count_hold), held);
	lf_multibox_set_link(f->multibox, leader);
	for (i = 0; i < 400 && !lf_multibox_link_is_connected(listener); i++) {
		lf_multibox_link_iterate(listener);
		fx_iterate(f);
		g_usleep(1000);
	}
	g_assert_true(lf_multibox_link_is_connected(listener));
	g_assert_true(lf_multibox_get_broadcasting(f->multibox));
	press(f, "action-bar-1-3");
	press(f, "console");
	press(f, "attack");
	g_assert_true(lf_macro_runner_execute(runner, "/multibox off", &error));
	press(f, "jump");
	g_assert_true(lf_macro_runner_execute(runner, "/multibox on", &error));
	press(f, "jump");
	for (i = 0; i < 100; i++) {
		lf_multibox_link_iterate(listener);
		fx_iterate(f);
		g_usleep(1000);
	}
	g_assert_cmpuint(lf_multibox_get_sent_count(f->multibox), ==, 2);
	/* action-bar-1-3 and the second jump held down; not the console, not
	 * attack, not the jump while it was off (the gaps unit: keys travel
	 * as "hold" and "let", never as one-off presses) */
	g_assert_cmpuint(heard, ==, 0);
	g_assert_cmpuint(g_hash_table_size(held), ==, 2);
	g_assert_true(g_hash_table_contains(held, "action-bar-1-3"));
	g_assert_true(g_hash_table_contains(held, "jump"));

	/* /multibox invite: Brienne leads the broadcast group; the member
	 * reported no realm name (a test link), so nobody is invited */
	g_assert_true(lf_macro_runner_execute(runner, "/multibox invite", &error));
	g_assert_cmpuint(lf_multibox_invite_peers(f->multibox), ==, 0);
	lf_multibox_set_link(f->multibox, NULL);
	lf_multibox_set_input(f->multibox, NULL);
}

/* the gaps unit: a key the leader holds is held on the member as long as
 * the leader holds it */
static void
test_held_keys(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMultiboxLink) leader = NULL;
	g_autoptr(LfMultiboxLink) member = NULL;
	g_autoptr(LfInput) input = NULL;
	g_autofree gchar *runtime = NULL;
	guint i;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	runtime = g_build_filename(f->dir, "run", NULL);
	lf_multibox_set_broadcast_actions(f->multibox, "move-forward,strafe-left,jump");
	leader = lf_multibox_link_new(LF_MULTIBOX_ROLE_LEADER, "box", "box-1", runtime, &error);
	g_assert_no_error(error);
	member = lf_multibox_link_new(LF_MULTIBOX_ROLE_MEMBER, "box", "box-2", runtime, &error);
	g_assert_no_error(error);
	input = lf_input_new(f->world.config, lf_session_get_hooks(f->session));
	lf_input_set_reader(input, no_keys, NULL, NULL);
	lf_multibox_set_input(f->multibox, input);
	lf_multibox_set_link(f->multibox, member);
	for (i = 0; i < 400 && lf_multibox_link_get_peer_count(leader) == 0; i++) {
		lf_multibox_link_iterate(leader);
		fx_iterate(f);
		g_usleep(1000);
	}
	g_assert_cmpuint(lf_multibox_link_get_peer_count(leader), ==, 1);

	/* --- held down: down at every poll, the press edge once --- */
	g_assert_cmpuint(lf_multibox_link_broadcast_hold(leader, "move-forward", TRUE), ==, 1);
	g_assert_cmpuint(lf_multibox_link_broadcast_hold(leader, "move-backward", TRUE), ==, 1);  /* not listed */
	for (i = 0; i < 100 && !lf_input_is_held(input, "move-forward"); i++) {
		lf_multibox_link_iterate(leader);
		fx_iterate(f);
		g_usleep(1000);
	}
	g_assert_true(lf_input_is_held(input, "move-forward"));
	g_assert_false(lf_input_is_held(input, "move-backward"));
	lf_input_poll(input);
	g_assert_true(lf_input_is_down(input, "move-forward"));
	g_assert_true(lf_input_was_pressed(input, "move-forward"));
	lf_input_poll(input);
	g_assert_true(lf_input_is_down(input, "move-forward"));
	g_assert_false(lf_input_was_pressed(input, "move-forward"));

	/* --- let go: up again --- */
	g_assert_cmpuint(lf_multibox_link_broadcast_hold(leader, "move-forward", FALSE), ==, 1);
	for (i = 0; i < 100 && lf_input_is_held(input, "move-forward"); i++) {
		lf_multibox_link_iterate(leader);
		fx_iterate(f);
		g_usleep(1000);
	}
	g_assert_false(lf_input_is_held(input, "move-forward"));
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "move-forward"));

	/* --- a "let" that never came: the hold expires --- */
	g_assert_cmpuint(lf_multibox_link_broadcast_hold(leader, "strafe-left", TRUE), ==, 1);
	for (i = 0; i < 100 && !lf_input_is_held(input, "strafe-left"); i++) {
		lf_multibox_link_iterate(leader);
		fx_iterate(f);
		g_usleep(1000);
	}
	g_assert_true(lf_input_is_held(input, "strafe-left"));
	lf_multibox_update(f->multibox, 1.0);
	g_assert_true(lf_input_is_held(input, "strafe-left"));
	lf_multibox_update(f->multibox, 1.0);
	g_assert_false(lf_input_is_held(input, "strafe-left"));

	/* --- the link goes: nothing stays held --- */
	g_assert_cmpuint(lf_multibox_link_broadcast_hold(leader, "jump", TRUE), ==, 1);
	for (i = 0; i < 100 && !lf_input_is_held(input, "jump"); i++) {
		lf_multibox_link_iterate(leader);
		fx_iterate(f);
		g_usleep(1000);
	}
	g_assert_true(lf_input_is_held(input, "jump"));
	lf_multibox_set_link(f->multibox, NULL);
	g_assert_false(lf_input_is_held(input, "jump"));
	lf_multibox_set_input(f->multibox, NULL);
}

/* ------------------------------------------------------------------ */
/* Tab targeting on the realm                                         */

/* Aldric's client hears what Brienne targets by id */
static guint64 leader_heard_unit;

static void
on_leader_unit_target(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	guint64 body;
	guint64 id;
	guint8 kind;

	(void)client;
	(void)user_data;
	if (opcode != LF_ONLINE_OPCODE_UNIT_TARGET)
		return;
	g_variant_get(payload, "(tyt)", &body, &kind, &id);
	leader_heard_unit = kind == LF_ONLINE_UNIT_TARGET_PLAYER ? id : 0;
}

/* Brienne's targeting sees Aldric's body, targeting her */
static gboolean
aldric_targets_brienne(Fx *f)
{
	g_autoptr(LfTargetUnit) aldric = NULL;

	aldric = lf_targeting_resolve(lf_targeting_get_for_session(f->session), "Aldric");
	return aldric != NULL && aldric->kind == LF_TARGET_KIND_PEER &&
	       aldric->target_realm_id == lf_online_client_get_entity_id(f->player);
}

static gboolean
leader_heard_aldric(Fx *f)
{
	return leader_heard_unit != 0 && leader_heard_unit == lf_online_client_get_entity_id(f->leader);
}

/*
 * The realm relays a target by id: Aldric targets Brienne, Brienne's
 * frames see it (his target-of-target is her), a bogus foe id is dropped
 * by the server, Brienne targeting Aldric reaches him by id and makes him
 * the party target; then the member's macro "/assist Aldric" +
 * "/startattack" auto-attacks the foe Aldric targets.
 */
static void
test_tab_targeting(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfTargetUnit) of = NULL;
	g_autoptr(LfTargetUnit) aldric = NULL;
	LfTargeting *targeting;
	LfMacroRunner *runner;
	LfEntity *rat;
	gfloat where[3];

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_object_set(f->world.config, "combat-tab-targeting", TRUE, NULL);
	targeting = lf_targeting_get_for_session(f->session);
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(targeting);
	g_assert_true(lf_macro_runner_has_command(runner, "assist"));
	leader_heard_unit = 0;
	g_signal_connect(f->leader, "message", G_CALLBACK(on_leader_unit_target), f);

	/* --- both in the start dungeon --- */
	run_for(f, 0.2);
	g_assert_nonnull(f->room);
	g_assert_true(lf_online_client_enter(f->leader, f->room, 0.0, 0.0, 0.0, 0.0));

	/* --- Aldric targets Brienne by id; her frames see it --- */
	g_assert_true(lf_online_client_send(f->leader, LF_ONLINE_OPCODE_TARGET_UNIT,
	              g_variant_new("(yt)", (guint8)LF_ONLINE_UNIT_TARGET_PLAYER,
	                            lf_online_client_get_entity_id(f->player))));
	g_assert_true(run_until(f, aldric_targets_brienne));
	aldric = lf_targeting_resolve(targeting, "Aldric");
	g_assert_true(aldric->member);
	g_assert_cmpint(aldric->reaction, ==, LF_TARGET_REACTION_FRIENDLY);
	g_assert_cmpint(aldric->party_slot, ==, 1);
	g_assert_true(lf_targeting_set_target(targeting, LF_TARGET_KIND_PEER, aldric->id));
	of = lf_targeting_get_target_of_target(targeting);
	g_assert_nonnull(of);
	g_assert_cmpuint(of->id, ==, LF_ENTITY_PLAYER_LOAD_ID);
	/* a member made the target is the party target (M17's party spells) */
	run_for(f, 0.05);
	g_assert_cmpstr(lf_online_party_get_target(lf_online_party_get_for_client(f->player)), ==,
	                account_of(f->leader));
	/* ... and Aldric hears Brienne's target by id */
	g_assert_true(run_until(f, leader_heard_aldric));

	/* --- a foe id that is not in the room is dropped by the server --- */
	g_assert_true(lf_online_client_send(f->leader, LF_ONLINE_OPCODE_TARGET_UNIT,
	              g_variant_new("(yt)", (guint8)LF_ONLINE_UNIT_TARGET_FOE, G_GUINT64_CONSTANT(987654321))));
	run_for(f, 0.3);
	g_assert_true(aldric_targets_brienne(f));

	/* --- the multibox member's macro: /assist Aldric, /startattack --- */
	lf_session_get_player_position(f->session, where);
	where[2] += 1.5f;
	rat = LF_ENTITY(lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, where, &error));
	g_assert_no_error(error);
	g_assert_nonnull(rat);
	lf_enemy_set_hostile(LF_ENEMY(rat), TRUE);
	lf_entity_get_position(rat, where);
	g_assert_true(lf_online_client_send(f->leader, LF_ONLINE_OPCODE_TARGET,
	              g_variant_new("(yssddd)", (guint8)LF_MULTIBOX_TARGET_FOE, lf_entity_get_name(rat), "",
	                            (gdouble)where[0], (gdouble)where[1], (gdouble)where[2])));
	g_assert_true(run_until(f, heard_rat));
	g_assert_true(lf_macro_runner_execute(runner, "/assist Aldric", &error));
	g_assert_no_error(error);
	g_assert_true(lf_macro_runner_execute(runner, "/startattack", &error));
	g_assert_no_error(error);
	{
		LfTargetKind kind;
		guint64 id;

		g_assert_true(lf_targeting_get_target(targeting, &kind, &id));
		g_assert_cmpint(kind, ==, LF_TARGET_KIND_ENTITY);
		g_assert_cmpuint(id, ==, lf_entity_get_load_id(rat));
	}
	g_assert_true(lf_targeting_is_attacking(targeting));
	g_assert_true(lf_macro_runner_get_target(runner) == rat);
}

gint
main(
	gint    argc,
	gchar **argv
){
	/* the isolated data dirs hold no GSettings schemas: no proxy resolver */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/multibox/launch", test_launch);
	g_test_add_func("/multibox/launch-flag", test_launch_flag);
	g_test_add_func("/multibox/conditions", test_conditions);
	g_test_add_func("/multibox/payloads", test_payloads);
	g_test_add("/multibox/follow", Fx, NULL, fx_setup, test_follow, fx_teardown);
	g_test_add("/multibox/assist", Fx, NULL, fx_setup, test_assist, fx_teardown);
	g_test_add("/multibox/broadcast", Fx, NULL, fx_setup, test_broadcast, fx_teardown);
	g_test_add("/multibox/held-keys", Fx, NULL, fx_setup, test_held_keys, fx_teardown);
	g_test_add("/multibox/tab-targeting", Fx, NULL, fx_setup, test_tab_targeting, fx_teardown);
	return g_test_run();
}
