/*
 * test-box-ten.c - ten boxes on the synthetic world: the controller and
 *                  its channel, ten sessions with their multiboxing and
 *                  broadcast links, the main box swapped, the broadcast
 *                  source following it, round robin and key groups
 *                  (M22, U22.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: one synthetic ARENA2 (fixtures/lf-test-session.c), ten
 * sessions each with its own hook bus and input map (no keyboard: keys
 * are injected), the links and the box channel in a short temporary
 * runtime directory, and no compositor (placement none, a 2560x2880
 * screen).  This is what `librefall --multibox 10` runs, without the
 * windows.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-session.h"

#define BOXES (10)
#define STEP (1.0 / 60.0)
#define WAIT_US (8 * G_USEC_PER_SEC)

typedef struct {
	LfTsWorld        world;
	gchar           *runtime;
	LfHookBus       *hooks[BOXES];
	LfSession       *sessions[BOXES];
	LfInput         *inputs[BOXES];
	LfOnlineClient  *online[BOXES];
	LfMultibox      *multibox[BOXES];
	LfMultiboxLink  *links[BOXES];
	LfBoxClient     *clients[BOXES];
	LfBoxPlacer     *placer;
	LfBoxLayoutSet  *layouts;
	LfBoxController *controller;
} Ten;

typedef gboolean (*Ready) (Ten *t, gpointer data);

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

/* one round: every link, every box client, the controller's context */
static void
pump(Ten *t)
{
	guint i;

	for (i = 0; i < BOXES; i++) {
		lf_multibox_update(t->multibox[i], STEP);
		lf_box_client_iterate(t->clients[i]);
		/* what the game window does with the controller's switches */
		(void)lf_box_client_apply_to_multibox(t->clients[i], t->multibox[i]);
	}
	while (g_main_context_iteration(NULL, FALSE))
		;
	g_usleep(500);
}

static gboolean
wait_for(
	Ten      *t,
	Ready     ready,
	gpointer  data
){
	gint64 until;

	until = g_get_monotonic_time() + WAIT_US;
	while (g_get_monotonic_time() < until) {
		pump(t);
		if (ready(t, data))
			return TRUE;
	}
	return FALSE;
}

static void
pump_for(
	Ten   *t,
	guint  rounds
){
	guint i;

	for (i = 0; i < rounds; i++)
		pump(t);
}

/* ------------------------------------------------------------------ */
/* The fixture                                                        */

static void
ten_setup(
	Ten           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autofree gchar *actions = NULL;
	g_autofree gchar *groups = NULL;
	guint i;

	(void)data;
	t->runtime = g_dir_make_tmp("lfbt-XXXXXX", &error);
	g_assert_no_error(error);
	lf_ts_world_setup(&t->world);
	g_object_get(t->world.config, "multibox-actions", &actions, "multibox-key-groups", &groups, NULL);

	/* --- ten sessions on the synthetic world, linked in group "box" --- */
	for (i = 0; i < BOXES; i++) {
		g_autofree gchar *profile = g_strdup_printf("box-%u", i + 1);

		t->hooks[i] = lf_hook_bus_new();
		t->sessions[i] = lf_session_new(t->world.config, t->hooks[i], t->world.vfs, &error);
		g_assert_no_error(error);
		t->inputs[i] = lf_input_new(t->world.config, t->hooks[i]);
		lf_input_set_reader(t->inputs[i], no_keys, NULL, NULL);
		t->online[i] = lf_online_client_new();
		t->multibox[i] = lf_multibox_attach(t->sessions[i], t->online[i]);
		lf_multibox_set_input(t->multibox[i], t->inputs[i]);
		lf_multibox_set_broadcast_actions(t->multibox[i], actions);
		g_assert_true(lf_multibox_set_key_groups(t->multibox[i], groups, &error));
		t->links[i] = lf_multibox_link_new(i == 0 ? LF_MULTIBOX_ROLE_LEADER : LF_MULTIBOX_ROLE_MEMBER, "box",
		                                   profile, t->runtime, &error);
		g_assert_no_error(error);
		lf_multibox_set_link(t->multibox[i], t->links[i]);
	}

	/* --- the launcher's controller, no compositor, the player's monitor --- */
	outputs = lf_box_parse_screen("2560x2880", &error);
	t->placer = LF_BOX_PLACER(lf_box_placer_none_new(outputs));
	t->layouts = lf_box_layout_set_new();
	t->controller = lf_box_controller_new("box", BOXES, t->layouts, t->placer);
	g_assert_true(lf_box_controller_lineup(t->controller, &error));
	g_assert_no_error(error);
	g_assert_true(lf_box_controller_listen(t->controller, t->runtime, &error));
	g_assert_no_error(error);
	for (i = 0; i < BOXES; i++) {
		t->clients[i] = lf_box_client_new("box", i + 1, t->runtime, &error);
		g_assert_no_error(error);
	}
}

static void
remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = g_build_filename(path, name, NULL);

		if (g_file_test(child, G_FILE_TEST_IS_DIR) && !g_file_test(child, G_FILE_TEST_IS_SYMLINK))
			remove_tree(child);
		else
			g_unlink(child);
	}
	g_rmdir(path);
}

static void
ten_teardown(
	Ten           *t,
	gconstpointer  data
){
	guint i;

	(void)data;
	for (i = 0; i < BOXES; i++)
		g_clear_object(&t->clients[i]);
	lf_box_controller_close(t->controller);
	g_clear_object(&t->controller);
	g_clear_object(&t->layouts);
	g_clear_object(&t->placer);
	for (i = 0; i < BOXES; i++) {
		lf_multibox_set_link(t->multibox[i], NULL);
		lf_multibox_set_input(t->multibox[i], NULL);
		g_clear_object(&t->links[i]);
		g_clear_object(&t->sessions[i]);
		g_clear_object(&t->online[i]);
		g_clear_object(&t->inputs[i]);
		g_clear_object(&t->hooks[i]);
	}
	lf_ts_world_teardown(&t->world);
	remove_tree(t->runtime);
	g_free(t->runtime);
}

/* ------------------------------------------------------------------ */
/* Conditions                                                         */

static gboolean
all_ready(
	Ten      *t,
	gpointer  data
){
	guint i;

	(void)data;
	if (lf_multibox_link_get_peer_count(t->links[0]) != BOXES - 1)
		return FALSE;
	for (i = 0; i < BOXES; i++) {
		if (!lf_box_client_has_slot(t->clients[i]) ||
		    (i > 0 && !lf_multibox_link_is_connected(t->links[i])))
			return FALSE;
	}
	return TRUE;
}

/* @action held in every box but @except (-1: none) */
typedef struct {
	const gchar *action;
	gint         except;
	gboolean     held;
} Held;

static gboolean
held_everywhere(
	Ten      *t,
	gpointer  data
){
	Held *want;
	guint i;

	want = (Held *)data;
	for (i = 0; i < BOXES; i++) {
		if ((gint)i == want->except)
			continue;
		if (lf_input_is_held(t->inputs[i], want->action) != want->held)
			return FALSE;
	}
	return TRUE;
}

static gboolean
five_is_source(
	Ten      *t,
	gpointer  data
){
	gboolean source_five;
	gboolean source_one;

	(void)data;
	(void)lf_box_client_get_broadcast(t->clients[4], NULL, &source_five, NULL);
	(void)lf_box_client_get_broadcast(t->clients[0], NULL, &source_one, NULL);
	return source_five && !source_one && lf_box_client_is_main(t->clients[4]) &&
	       lf_multibox_get_source(t->multibox[4]) == LF_MULTIBOX_SOURCE_THIS;
}

static gboolean
round_robin_on(
	Ten      *t,
	gpointer  data
){
	(void)data;
	return lf_multibox_link_get_round_robin(t->links[0]) && lf_multibox_get_round_robin(t->multibox[4]);
}

static gboolean
bars_off(
	Ten      *t,
	gpointer  data
){
	(void)data;
	return !lf_multibox_get_group_enabled(t->multibox[4], "bars") &&
	       !lf_multibox_get_group_enabled(t->multibox[0], "bars");
}

/* a key of box @box down for one poll and up again, the links turning */
static void
tap(
	Ten         *t,
	guint        box,
	const gchar *key
){
	g_assert_true(lf_input_inject_key(t->inputs[box], key, 1));
	lf_input_poll(t->inputs[box]);
	pump_for(t, 40);
	lf_input_poll(t->inputs[box]);
	pump_for(t, 40);
}

static void
replayed_counts(
	Ten   *t,
	guint *out
){
	guint i;

	for (i = 0; i < BOXES; i++)
		out[i] = lf_multibox_get_replayed_count(t->multibox[i]);
}

/* ------------------------------------------------------------------ */
/* The test                                                           */

static void
test_ten(
	Ten           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *reply = NULL;
	guint before[BOXES];
	guint after[BOXES];
	Held want;
	guint seen[BOXES];
	guint i;

	(void)data;

	/* --- ten boxes connect: the main one and a 3x3 grid --- */
	g_assert_true(wait_for(t, all_ready, NULL));
	g_assert_cmpuint(lf_box_controller_get_connected(t->controller), ==, BOXES);
	g_assert_cmpstr(lf_box_layout_get_name(lf_box_controller_get_layout(t->controller)), ==, "tall-16x18");
	for (i = 0; i < BOXES; i++) {
		LfBoxRect frame;

		g_assert_true(lf_box_client_get_frame(t->clients[i], &frame));
		g_assert_true(lf_box_client_get_places_itself(t->clients[i]));
		if (i == 0) {
			g_assert_true(lf_box_client_is_main(t->clients[i]));
			g_assert_cmpint(frame.y, ==, 1442);
			g_assert_cmpfloat(lf_box_client_get_scale(t->clients[i]), ==, 1.0);
			g_assert_cmpint(lf_box_client_get_fps(t->clients[i]), ==, 0);
		} else {
			g_assert_false(lf_box_client_is_main(t->clients[i]));
			g_assert_cmpint(frame.y + frame.height, <=, 1440);
			g_assert_cmpfloat(lf_box_client_get_scale(t->clients[i]), ==, 0.5);
			g_assert_cmpint(lf_box_client_get_fps(t->clients[i]), ==, 30);
		}
		lf_box_client_set_name(t->clients[i], i == 4 ? "Brynja" : "Aela");
	}

	/* --- box 1 (the leader, main) walks: every box walks --- */
	g_assert_true(lf_input_inject_key(t->inputs[0], "W", 2));
	lf_input_poll(t->inputs[0]);
	want.action = "move-forward";
	want.except = 0;
	want.held = TRUE;
	g_assert_true(wait_for(t, held_everywhere, &want));
	lf_input_poll(t->inputs[0]);
	lf_input_poll(t->inputs[0]);
	want.held = FALSE;
	g_assert_true(wait_for(t, held_everywhere, &want));

	/* --- make box 5 main: it becomes the broadcast source --- */
	g_assert_true(lf_box_controller_run_command(t->controller, "/box main 5", &reply, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(reply, ==, "box 5 is main");
	g_assert_true(wait_for(t, five_is_source, NULL));
	g_assert_cmpuint(lf_box_controller_get_box_in_slot(t->controller, 4), ==, 1);
	g_assert_cmpfloat(lf_box_client_get_scale(t->clients[0]), ==, 0.5);
	g_assert_cmpstr(lf_box_controller_get_box_name(t->controller, 5), ==, "Brynja");
	g_assert_cmpstr(lf_box_client_get_label(t->clients[4]), ==, "5 Brynja");

	/* box 5 jumps: it goes up to the leader, which jumps too and relays
	 * to every other box, never back to box 5 */
	g_assert_true(lf_input_inject_key(t->inputs[4], "Space", 2));
	lf_input_poll(t->inputs[4]);
	want.action = "jump";
	want.except = 4;
	want.held = TRUE;
	g_assert_true(wait_for(t, held_everywhere, &want));
	g_assert_false(lf_input_is_held(t->inputs[4], "jump"));
	lf_input_poll(t->inputs[4]);
	lf_input_poll(t->inputs[4]);
	want.held = FALSE;
	g_assert_true(wait_for(t, held_everywhere, &want));

	/* box 1 is not the source any more: its keys stay its own */
	g_assert_true(lf_input_inject_key(t->inputs[0], "W", 2));
	lf_input_poll(t->inputs[0]);
	pump_for(t, 60);
	for (i = 1; i < BOXES; i++)
		g_assert_false(lf_input_is_held(t->inputs[i], "move-forward"));
	lf_input_poll(t->inputs[0]);
	lf_input_poll(t->inputs[0]);
	pump_for(t, 10);

	/* --- round robin: each bar press to the next box in turn --- */
	g_assert_true(lf_box_controller_run_command(t->controller, "round-robin on", NULL, &error));
	g_assert_true(wait_for(t, round_robin_on, NULL));
	memset(seen, 0, sizeof(seen));
	for (i = 0; i < BOXES - 1; i++) {
		guint k;
		guint got;

		replayed_counts(t, before);
		tap(t, 4, "1");
		replayed_counts(t, after);
		got = 0;
		for (k = 0; k < BOXES; k++) {
			g_assert_cmpuint(after[k] - before[k], <=, 1);
			if (after[k] > before[k]) {
				seen[k]++;
				got++;
			}
		}
		/* exactly one box, never box 5 itself */
		g_assert_cmpuint(got, ==, 1);
		g_assert_cmpuint(after[4], ==, before[4]);
	}
	/* nine presses went round all nine others once */
	for (i = 0; i < BOXES; i++)
		g_assert_cmpuint(seen[i], ==, i == 4 ? 0 : 1);
	/* movement still goes to every box */
	replayed_counts(t, before);
	tap(t, 4, "W");
	replayed_counts(t, after);
	for (i = 0; i < BOXES; i++)
		g_assert_cmpuint(after[i] - before[i], ==, i == 4 ? 0 : 1);

	/* --- a key group switched off: the bars go nowhere --- */
	g_assert_true(lf_box_controller_run_command(t->controller, "broadcast off bars", NULL, &error));
	g_assert_true(wait_for(t, bars_off, NULL));
	replayed_counts(t, before);
	tap(t, 4, "1");
	replayed_counts(t, after);
	for (i = 0; i < BOXES; i++)
		g_assert_cmpuint(after[i], ==, before[i]);
	g_assert_false(lf_multibox_action_is_broadcast(t->multibox[4], "action-bar-1-1"));
	g_assert_true(lf_multibox_action_is_broadcast(t->multibox[4], "jump"));

	/* --- the whole broadcast off --- */
	g_assert_true(lf_box_controller_run_command(t->controller, "broadcast off", NULL, &error));
	pump_for(t, 20);
	g_assert_false(lf_multibox_get_broadcasting(t->multibox[4]));
	g_clear_pointer(&reply, g_free);
	g_assert_true(lf_box_controller_run_command(t->controller, "status", &reply, &error));
	g_assert_nonnull(strstr(reply, "main: 5"));
	g_assert_nonnull(strstr(reply, "broadcast: false"));
	g_assert_nonnull(strstr(reply, "round-robin: true"));
}

static void
test_launch_plan(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) plan = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfBoxController) controller = NULL;
	LfBoxRect frames[BOXES];
	gchar **argv;
	guint i;

	/* --- the controller from the options: no compositor here --- */
	config = lf_config_new();
	g_object_set(config, "multibox-placement", "none", "multibox-screen", "2560x2880",
	             "multibox-restore-slots", FALSE, NULL);
	controller = lf_box_controller_new_from_config(BOXES, NULL, config, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_box_layout_get_name(lf_box_controller_get_layout(controller)), ==, "tall-16x18");
	for (i = 0; i < BOXES; i++)
		frames[i] = lf_box_controller_get_slot(controller, i + 1)->frame;

	/* --- ten command lines at their slots --- */
	plan = lf_box_plan_launch(BOXES, NULL, "/usr/bin/librefall", frames, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(plan->len, ==, BOXES);
	argv = (gchar **)g_ptr_array_index(plan, 9);
	g_assert_cmpstr(argv[2], ==, "box-10");
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.box=10"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.leader=false"));
	argv = (gchar **)g_ptr_array_index(plan, 0);
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.leader=true"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "multibox.window-y=1442"));
	g_assert_true(g_strv_contains((const gchar * const *)argv, "video.width=2560"));
	g_assert_null(lf_box_plan_launch(11, NULL, "librefall", frames, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* --- options that do not work --- */
	g_object_set(config, "multibox-layout", "nope", NULL);
	g_assert_null(lf_box_controller_new_from_config(BOXES, NULL, config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_object_set(config, "multibox-layout", "auto", "multibox-placement", "mutter", NULL);
	g_assert_null(lf_box_controller_new_from_config(BOXES, NULL, config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* 11 boxes never start */
	g_assert_cmpint(lf_box_launch(11, NULL, "librefall", config, NULL, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

gint
main(
	gint    argc,
	gchar **argv
){
	/* never the user's compositor */
	g_unsetenv("GOWL_SOCKET");
	g_unsetenv("SWAYSOCK");
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/box-ten/ten-boxes", Ten, NULL, ten_setup, test_ten, ten_teardown);
	g_test_add_func("/box-ten/launch-plan", test_launch_plan);
	return g_test_run();
}
