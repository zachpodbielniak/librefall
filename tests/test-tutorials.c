/*
 * test-tutorials.c - first-use tutorials: the catalogue, triggers from
 * the session's hooks, pages, the profile's seen state
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  Hermetic: isolated XDG directories, the synthetic
 * world; hooks are emitted on the session's bus by hand.
 */

#include "librefall.h"
#include "fixtures/lf-test-session.h"

#include <string.h>
#include <glib/gstdio.h>

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfTutorials *tutorials;
	guint        pending;
} Tu;

static void
on_pending(
	LfTutorials *tutorials,
	const gchar *id,
	gpointer     user_data
){
	(void)tutorials;
	(void)id;
	((Tu *)user_data)->pending++;
}

static void
tu_setup(
	Tu            *t,
	gconstpointer  data
){
	(void)data;
	lf_ts_world_setup(&t->world);
	t->session = lf_ts_world_new_session(&t->world);
	t->tutorials = lf_tutorials_get_for_session(t->session);
	g_assert_nonnull(t->tutorials);
	g_signal_connect(t->tutorials, "pending", G_CALLBACK(on_pending), t);
}

static void
tu_teardown(
	Tu            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

/* the UI's WINDOW_OPENED event for @window */
static void
open_window(
	Tu          *t,
	const gchar *window
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_hook_event_set_string(event, "event", "WINDOW_OPENED");
	lf_hook_event_set_string(event, "window", window);
	lf_hook_bus_emit(lf_session_get_hooks(t->session), event);
}

/* every tutorial has a title, a trigger and at least one page */
static void
test_catalogue(
	Tu            *t,
	gconstpointer  data
){
	g_auto(GStrv) ids = NULL;
	guint i;

	(void)data;
	ids = lf_tutorials_list(t->tutorials);
	g_assert_cmpuint(g_strv_length(ids), >=, 10);
	g_assert_true(g_strv_contains((const gchar * const *)ids, "inventory"));
	g_assert_true(g_strv_contains((const gchar * const *)ids, "first-dungeon"));
	g_assert_true(g_strv_contains((const gchar * const *)ids, "first-spell"));
	for (i = 0; ids[i] != NULL; i++) {
		g_assert_nonnull(lf_tutorials_get_name(t->tutorials, ids[i]));
		g_assert_nonnull(lf_tutorials_get_trigger(t->tutorials, ids[i]));
		g_assert_cmpuint(lf_tutorials_get_page_count(t->tutorials, ids[i]), >=, 1);
		g_assert_nonnull(lf_tutorials_get_page(t->tutorials, ids[i], 0));
		g_assert_null(lf_tutorials_get_page(t->tutorials, ids[i], 99));
		g_assert_false(lf_tutorials_is_seen(t->tutorials, ids[i]));
	}
	g_assert_null(lf_tutorials_get_name(t->tutorials, "nope"));
	g_assert_cmpuint(lf_tutorials_get_page_count(t->tutorials, "nope"), ==, 0);
	g_assert_false(lf_tutorials_set_seen(t->tutorials, "nope", TRUE));
}

/* G7: a page may point at a part of its window: a highlight step before the text step, and the
 * pages count the text steps only */
static void
test_targets(
	Tu            *t,
	gconstpointer  data
){
	(void)data;
	g_assert_cmpuint(lf_tutorials_get_page_count(t->tutorials, "inventory"), ==, 2);
	g_assert_cmpstr(lf_tutorials_get_page_target(t->tutorials, "inventory", 0), ==, "InventoryWindowLocalList");
	g_assert_cmpstr(lf_tutorials_get_page_target(t->tutorials, "inventory", 1), ==, "InventoryWindowPaperDoll");
	g_assert_nonnull(strstr(lf_tutorials_get_page(t->tutorials, "inventory", 0), "Click an item"));
	g_assert_nonnull(strstr(lf_tutorials_get_page(t->tutorials, "inventory", 1), "weight"));
	/* a tutorial with no frame to point at, an unknown one, a page past the end */
	g_assert_null(lf_tutorials_get_page_target(t->tutorials, "first-town", 0));
	g_assert_null(lf_tutorials_get_page_target(t->tutorials, "nope", 0));
	g_assert_null(lf_tutorials_get_page_target(t->tutorials, "inventory", 9));
	g_assert_cmpstr(lf_tutorials_get_page_target(t->tutorials, "talk", 0), ==, "TalkWindowTellMeAbout");
}

/* off by default (classic); ui.tutorials or the modern HUD preset on */
static void
test_enabled(
	Tu            *t,
	gconstpointer  data
){
	(void)data;
	g_assert_false(lf_tutorials_is_enabled(t->tutorials));
	open_window(t, "inventory");
	g_assert_null(lf_tutorials_get_pending(t->tutorials));
	g_assert_false(lf_tutorials_trigger(t->tutorials, "inventory"));

	g_object_set(t->world.config, "ui-modern-hud", TRUE, NULL);
	g_assert_true(lf_tutorials_is_enabled(t->tutorials));
	g_object_set(t->world.config, "ui-modern-hud", FALSE, "ui-tutorials", TRUE, NULL);
	g_assert_true(lf_tutorials_is_enabled(t->tutorials));

	/* a tutorial without a session never triggers */
	{
		g_autoptr(LfTutorials) bare = NULL;
		g_autofree gchar *path = g_build_filename(t->world.root, "bare.yaml", NULL);

		bare = lf_tutorials_new(NULL, path);
		g_assert_false(lf_tutorials_is_enabled(bare));
		g_assert_false(lf_tutorials_trigger(bare, "inventory"));
	}
}

/* the hooks trigger their tutorial once; one pending at a time */
static void
test_triggers(
	Tu            *t,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) cast = NULL;
	g_autoptr(LfHookEvent) foe = NULL;
	g_autoptr(LfHookEvent) dungeon = NULL;

	(void)data;
	g_object_set(t->world.config, "ui-tutorials", TRUE, NULL);
	open_window(t, "options");
	g_assert_null(lf_tutorials_get_pending(t->tutorials));
	open_window(t, "inventory");
	g_assert_cmpstr(lf_tutorials_get_pending(t->tutorials), ==, "inventory");
	g_assert_cmpuint(t->pending, ==, 1);

	/* another trigger waits until this one is read */
	dungeon = lf_hook_event_new(LF_HOOK_DUNGEON_ENTER);
	lf_hook_bus_emit(lf_session_get_hooks(t->session), dungeon);
	g_assert_cmpstr(lf_tutorials_get_pending(t->tutorials), ==, "inventory");

	/* the pages, then seen */
	g_assert_cmpuint(lf_tutorials_get_current_page(t->tutorials), ==, 0);
	g_assert_true(lf_tutorials_next_page(t->tutorials));
	g_assert_cmpuint(lf_tutorials_get_current_page(t->tutorials), ==, 1);
	g_assert_false(lf_tutorials_next_page(t->tutorials));
	g_assert_null(lf_tutorials_get_pending(t->tutorials));
	g_assert_true(lf_tutorials_is_seen(t->tutorials, "inventory"));

	/* seen: never again from the hook */
	open_window(t, "inventory");
	g_assert_null(lf_tutorials_get_pending(t->tutorials));

	/* only the player's spells; the hook is not vetoed */
	foe = lf_hook_event_new(LF_HOOK_SPELL_CAST);
	lf_hook_event_set_string(foe, "caster-kind", "monster");
	lf_hook_bus_emit(lf_session_get_hooks(t->session), foe);
	g_assert_null(lf_tutorials_get_pending(t->tutorials));
	cast = lf_hook_event_new(LF_HOOK_SPELL_CAST);
	lf_hook_event_set_string(cast, "caster-kind", "player");
	/* a decision hook: TRUE is nobody denied */
	g_assert_true(lf_hook_bus_emit(lf_session_get_hooks(t->session), cast));
	g_assert_cmpstr(lf_tutorials_get_pending(t->tutorials), ==, "first-spell");
	lf_tutorials_close(t->tutorials);
	g_assert_true(lf_tutorials_is_seen(t->tutorials, "first-spell"));

	/* the Tutorials page shows a seen one again, enabled or not */
	g_object_set(t->world.config, "ui-tutorials", FALSE, NULL);
	g_assert_true(lf_tutorials_show(t->tutorials, "inventory"));
	g_assert_cmpstr(lf_tutorials_get_pending(t->tutorials), ==, "inventory");
	g_assert_false(lf_tutorials_show(t->tutorials, "nope"));
	lf_tutorials_close(t->tutorials);
}

/* the seen state is the profile's file; another profile has its own */
static void
test_seen_state(
	Tu            *t,
	gconstpointer  data
){
	g_autoptr(LfTutorials) again = NULL;
	g_autoptr(LfTutorials) other = NULL;
	g_autoptr(LfTutorials) broken = NULL;
	g_autoptr(LfProfile) alt = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *contents = NULL;
	g_autofree gchar *bad = NULL;

	(void)data;
	g_assert_true(lf_tutorials_set_seen(t->tutorials, "rest", TRUE));
	path = lf_profile_build_data_path(lf_profile_get_active(), LF_TUTORIALS_FILE_NAME);
	g_assert_true(g_file_get_contents(path, &contents, NULL, &error));
	g_assert_nonnull(strstr(contents, "rest"));

	again = lf_tutorials_new(NULL, NULL);
	g_assert_true(lf_tutorials_is_seen(again, "rest"));
	g_assert_false(lf_tutorials_is_seen(again, "inventory"));

	/* another profile starts fresh */
	alt = lf_profile_new("alt", NULL);
	lf_profile_set_active(alt);
	other = lf_tutorials_new(NULL, NULL);
	g_assert_false(lf_tutorials_is_seen(other, "rest"));
	lf_profile_set_active(NULL);

	/* reset forgets every one */
	lf_tutorials_reset(t->tutorials);
	g_assert_false(lf_tutorials_is_seen(t->tutorials, "rest"));
	g_clear_object(&again);
	again = lf_tutorials_new(NULL, NULL);
	g_assert_false(lf_tutorials_is_seen(again, "rest"));

	/* a file that cannot be read is never written over */
	bad = g_build_filename(t->world.root, "bad-dir.yaml", NULL);
	g_assert_cmpint(g_mkdir_with_parents(bad, 0700), ==, 0);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "tutorials: *");
	broken = lf_tutorials_new(NULL, bad);
	g_test_assert_expected_messages();
	g_assert_true(lf_tutorials_set_seen(broken, "rest", TRUE));
	g_assert_true(g_file_test(bad, G_FILE_TEST_IS_DIR));
}

#define ADD(path, func) g_test_add(path, Tu, NULL, tu_setup, func, tu_teardown)

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	ADD("/tutorials/catalogue", test_catalogue);
	ADD("/tutorials/targets", test_targets);
	ADD("/tutorials/enabled", test_enabled);
	ADD("/tutorials/triggers", test_triggers);
	ADD("/tutorials/seen-state", test_seen_state);

	return g_test_run();
}
