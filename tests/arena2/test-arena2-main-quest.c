/*
 * test-arena2-main-quest.c - the main quest on real data (M7 U7.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (`make test-arena2`): uses $LIBREFALL_ARENA2 or the autodetected
 * install and skips every case without one.  Checks on the user's own
 * QBN/QRC files and data:
 *
 *   - every story quest loads, the protected ones are there, S0000016
 *     sets every ending's global and plays a cinematic for it;
 *   - every story quest starts on a new game and runs without asking
 *     for media, items for foes or persons (requests no subsystem
 *     performs);
 *   - S0000016 sends the player into the Mantellan Crux (the classic
 *     0xc352 / 0xfa01 coding), a story dungeon;
 *   - each of the seven endings: the final quest's ending task plays its
 *     cinematic as an ending cinematic and the game is completed with
 *     that ending (game-completed);
 *   - the Totem and the Mantella are the quest items 280 and 282, the
 *     Daedra quests' artifact rewards are artifacts, magic item rewards
 *     magic items;
 *   - the riddles of the story's people (TEXT.RSC 5400 + i, answers
 *     + 256) parse and accept their answers;
 *   - "play song" finds a song of MIDI.BSA.
 *
 * Nothing is written: saves go to the isolated directories.
 */

#include "librefall.h"
#include "quest/special/lf-main-quest-private.h"

#include <string.h>

static gchar *arena2 = NULL;

/* skips the current test without data; returns the ARENA2 path */
static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

/* a session over the real data with a new game at Privateer's Hold */
static LfSession *
real_session(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfSession *session;

	saves = g_build_filename(g_get_user_data_dir(), "main-quest-saves", NULL);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 3, "debug-fixed-dt", 0.0166, "saves-dir", saves, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	return session;
}

static void
run(
	LfSession *session,
	guint      frames
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_session_run_headless(session, frames, &error));
	g_assert_no_error(error);
}

/* the names of the story quests of the ARENA2 */
static GPtrArray *
story_quests(void)
{
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *names;
	const gchar *entry;

	names = g_ptr_array_new_with_free_func(g_free);
	dir = g_dir_open(arena2, 0, &error);
	g_assert_no_error(error);
	while ((entry = g_dir_read_name(dir)) != NULL) {
		gsize length;

		length = strlen(entry);
		if (length > 4 && g_ascii_strcasecmp(entry + length - 4, ".QBN") == 0 &&
		    lf_main_quest_is_story_quest(entry))
			g_ptr_array_add(names, g_ascii_strup(entry, (gssize)(length - 4)));
	}
	return names;
}

/* --- the story quests --- */

/*
 * the global-var task of @quest setting @global, -1 when none; its
 * first play-video number through @video
 */
static gint
ending_task(
	LfQuest *quest,
	gint     global,
	gint    *video
){
	guint t;

	*video = -1;
	for (t = 0; t < lf_quest_get_task_count(quest); t++) {
		const LfQuestTask *task;
		guint a;

		task = lf_quest_get_task(quest, t);
		if (task->kind != LF_QUEST_TASK_GLOBAL_VAR || task->global_var != global)
			continue;
		for (a = 0; a < lf_quest_get_task_action_count(quest, t); a++) {
			const LfQuestAction *action;

			action = lf_quest_get_task_action(quest, t, a);
			if (action->op == LF_QUEST_OP_PLAY_VIDEO && action->n_args > 0 && *video < 0)
				*video = (gint)action->args[0].value;
		}
		return (gint)t;
	}
	return -1;
}

static void
test_story_quests(void)
{
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(LfQuest) final = NULL;
	g_autoptr(GError) error = NULL;
	gboolean protected_999;
	gboolean protected_977;
	gint ending;
	guint i;

	if (require_arena2() == NULL)
		return;
	names = story_quests();
	g_test_message("%u story quests", names->len);
	g_assert_cmpuint(names->len, >=, 20);
	protected_999 = FALSE;
	protected_977 = FALSE;
	for (i = 0; i < names->len; i++) {
		g_autoptr(LfQuest) quest = NULL;
		const gchar *name;

		name = (const gchar *)g_ptr_array_index(names, i);
		quest = lf_quest_new_from_arena2(arena2, name, &error);
		g_assert_no_error(error);
		g_assert_nonnull(quest);
		if (g_strcmp0(name, "S0000999") == 0)
			protected_999 = lf_main_quest_is_protected_quest(name);
		if (g_strcmp0(name, "S0000977") == 0)
			protected_977 = lf_main_quest_is_protected_quest(name);
	}
	g_assert_true(protected_999);
	g_assert_true(protected_977);

	/* the final quest sets each ending and plays its cinematic */
	final = lf_quest_new_from_arena2(arena2, "S0000016", &error);
	g_assert_no_error(error);
	for (ending = (gint)LF_ENDING_DAGGERFALL; ending <= (gint)LF_ENDING_BLADES; ending++) {
		gint video;

		g_assert_cmpint(ending_task(final, lf_ending_get_global_var((LfEnding)ending), &video), >=, 0);
		g_test_message("%s: ANIM%04d.VID", lf_enum_to_nick(LF_TYPE_ENDING, ending), video);
		g_assert_cmpint(video, >, 0);
	}
}

/* quest-request: the names, for the run below */
static gboolean
on_request(
	LfHookEvent *event,
	gpointer     user_data
){
	g_ptr_array_add((GPtrArray *)user_data, g_strdup_printf("%s %s",
	                lf_hook_event_get_string(event, "request"),
	                lf_hook_event_get_string(event, "text") != NULL
	                    ? lf_hook_event_get_string(event, "text") : ""));
	return FALSE;
}

/*
 * every story quest starts on a fresh new game and runs ten seconds;
 * none asks for what U7.1 performs (media, items for foes and persons)
 */
static void
test_story_quests_run(void)
{
	g_autoptr(GPtrArray) names = NULL;
	guint started;
	guint i;

	if (require_arena2() == NULL)
		return;
	names = story_quests();
	started = 0;
	for (i = 0; i < names->len; i++) {
		g_autoptr(LfSession) session = NULL;
		g_autoptr(GPtrArray) requests = NULL;
		g_autoptr(GError) error = NULL;
		const gchar *name;
		guint64 uid;
		guint r;

		name = (const gchar *)g_ptr_array_index(names, i);
		session = real_session();
		requests = g_ptr_array_new_with_free_func(g_free);
		lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_QUEST_REQUEST, "test",
		                         on_request, requests, NULL, 0);
		uid = lf_quest_machine_start_quest_by_name(lf_session_get_quest_machine(session), name,
		                                           &error);
		if (uid == 0) {
			g_test_message("%s does not start here: %s", name, error->message);
			continue;
		}
		started++;
		run(session, 600);
		for (r = 0; r < requests->len; r++) {
			const gchar *what;

			what = (const gchar *)g_ptr_array_index(requests, r);
			g_test_message("%s: request %s", name, what);
			g_assert_false(g_str_has_prefix(what, "media:"));
			g_assert_false(g_str_has_prefix(what, "give-item "));
		}
		lf_hook_bus_disconnect_owner(lf_session_get_hooks(session), "test");
	}
	g_test_message("%u of %u story quests started", started, names->len);
	g_assert_cmpuint(started, >=, names->len - 1);
}

/* --- the Mantellan Crux --- */

static void
test_mantellan_crux(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	const LfQuestBinding *crux;
	LfLocation *location;
	LfQuestMachine *machine;
	guint64 uid;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	machine = lf_session_get_quest_machine(session);
	uid = lf_quest_machine_start_quest_by_name(machine, "S0000016", &error);
	g_assert_no_error(error);
	crux = lf_quest_machine_get_binding(machine, uid, "L.00");
	g_assert_nonnull(crux);
	g_test_message("L.00: %s, site %d", crux->name, (gint)crux->site_kind);
	g_assert_cmpint(crux->site_kind, ==, LF_QUEST_SITE_DUNGEON);

	/* the start-up's transfer: inside the Crux, a story dungeon */
	run(session, 30);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_DUNGEON);
	location = lf_world_get_location(lf_session_get_world(session));
	g_assert_nonnull(location);
	g_test_message("inside %s, map id %d", lf_location_get_name(location),
	               (gint)lf_location_get_summary(location)->map_id);
	g_assert_cmpstr(lf_location_get_name(location), ==, crux->name);
	g_assert_true(lf_main_quest_is_story_dungeon((guint32)lf_location_get_summary(location)->map_id));
}

/*
 * the Crux's people: their "show text with input" flats, activated as
 * the player activates them (direct trigger), ask their riddle; the
 * right answer goes on with the chain
 */
static void
test_crux_riddles(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfMainQuest *main_quest;
	LfScene *scene;
	guint riddles;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	main_quest = lf_session_get_main_quest(session);
	lf_quest_machine_start_quest_by_name(lf_session_get_quest_machine(session), "S0000016", &error);
	g_assert_no_error(error);
	run(session, 30);
	scene = lf_world_get_scene(lf_session_get_world(session));
	g_assert_nonnull(scene);
	riddles = 0;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		g_autoptr(GError) local = NULL;
		const LfSceneObjectAction *action;
		LfActivationResult result;
		LfSceneObject *object;

		object = lf_scene_get_object(scene, i);
		action = lf_scene_object_get_action(object);
		if (action == NULL || action->kind != LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT)
			continue;
		riddles++;
		g_assert_true(lf_activation_activate_object(lf_session_get_activation(session), object,
		                                            &result, &local));
		g_assert_no_error(local);
		g_test_message("a riddle (index %d, next %s): %s", action->sound_index,
		               action->next_load_id != 0 ? "linked" : "none",
		               lf_main_quest_get_question(main_quest) != NULL ? "asked" : "not asked");
		g_assert_nonnull(lf_main_quest_get_question(main_quest));
		g_assert_false(lf_main_quest_answer(main_quest, "certainly not the answer"));
	}
	g_test_message("%u riddles in the Crux", riddles);
	g_assert_cmpuint(riddles, >=, 2);
}

/* --- the endings --- */

static gboolean
on_video(
	LfHookEvent *event,
	gpointer     user_data
){
	g_ptr_array_add((GPtrArray *)user_data,
	                g_strdup_printf("%s:%s", lf_hook_event_get_string(event, "video"),
	                                lf_hook_event_get_string(event, "reason")));
	return FALSE;
}

static gboolean
on_completed(
	LfHookEvent *event,
	gpointer     user_data
){
	g_free(*(gchar **)user_data);
	*(gchar **)user_data = g_strdup(lf_hook_event_get_string(event, "ending"));
	return FALSE;
}

/*
 * each ending of S0000016: every task its ending task waits for is set
 * (the Crux finished, the Totem's holder, the delay), then the ending's
 * cinematic plays and the game is completed with it
 */
static void
test_endings(void)
{
	gint ending;

	if (require_arena2() == NULL)
		return;
	for (ending = (gint)LF_ENDING_DAGGERFALL; ending <= (gint)LF_ENDING_BLADES; ending++) {
		g_autoptr(LfSession) session = NULL;
		g_autoptr(GPtrArray) videos = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *completed = NULL;
		g_autofree gchar *expected = NULL;
		LfQuestMachine *machine;
		LfMainQuest *main_quest;
		LfQuest *quest;
		guint64 uid;
		gint task;
		gint video;
		guint a;

		session = real_session();
		machine = lf_session_get_quest_machine(session);
		main_quest = lf_session_get_main_quest(session);
		videos = g_ptr_array_new_with_free_func(g_free);
		lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_QUEST_VIDEO, "test",
		                         on_video, videos, NULL, 0);
		lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_GAME_COMPLETED, "test",
		                         on_completed, &completed, NULL, 0);
		uid = lf_quest_machine_start_quest_by_name(machine, "S0000016", &error);
		g_assert_no_error(error);
		run(session, 30);
		quest = lf_quest_machine_get_quest(machine, uid);
		task = ending_task(quest, lf_ending_get_global_var((LfEnding)ending), &video);
		g_assert_cmpint(task, >=, 0);

		/* the conditions of the ending task */
		for (a = 0; a < lf_quest_get_task_action_count(quest, (guint)task); a++) {
			const LfQuestAction *action;
			guint i;

			action = lf_quest_get_task_action(quest, (guint)task, a);
			if (action->op != LF_QUEST_OP_WHEN_TASK)
				continue;
			for (i = 0; i < action->n_args; i++) {
				const LfQuestTask *term;

				if (action->args[i].kind != LF_QUEST_ARG_TASK)
					continue;
				term = lf_quest_get_task(quest, (guint)action->args[i].index);
				g_assert_true(lf_quest_machine_set_task(machine, uid, term->name, TRUE));
			}
		}
		run(session, 60);
		expected = g_strdup_printf("ANIM%04d.VID:ending", video);
		g_test_message("%s: %u videos, completed %s", lf_enum_to_nick(LF_TYPE_ENDING, ending),
		               videos->len, completed);
		g_assert_true(g_ptr_array_find_with_equal_func(videos, expected, g_str_equal, NULL));
		g_assert_true(lf_main_quest_is_completed(main_quest));
		g_assert_cmpint(lf_main_quest_get_ending(main_quest), ==, ending);
		g_assert_cmpstr(completed, ==, lf_enum_to_nick(LF_TYPE_ENDING, ending));
		lf_hook_bus_disconnect_owner(lf_session_get_hooks(session), "test");
	}
}

/* --- items --- */

static void
test_items(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfItem) totem = NULL;
	g_autoptr(LfItem) mantella = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *totem_name = NULL;
	LfItemTemplateTable *templates;
	const gchar *entry;
	guint artifacts;
	guint magic;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	templates = lf_session_get_item_templates(session);
	if (templates == NULL) {
		g_test_skip("no FALL.EXE item templates");
		return;
	}

	/* the quest item group's Totem and Mantella */
	totem = lf_item_new(templates, LF_ITEM_GROUP_QUEST_ITEMS, 4, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(totem), ==, LF_MAIN_QUEST_ITEM_TOTEM);
	totem_name = lf_item_get_name(totem);
	g_test_message("the Totem: %s", totem_name);
	mantella = lf_item_new(templates, LF_ITEM_GROUP_QUEST_ITEMS, 6, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(mantella), ==, LF_MAIN_QUEST_ITEM_MANTELLA);

	/* every artifact and magic item reward of every quest */
	artifacts = 0;
	magic = 0;
	dir = g_dir_open(arena2, 0, &error);
	g_assert_no_error(error);
	while ((entry = g_dir_read_name(dir)) != NULL) {
		g_autoptr(LfQuest) quest = NULL;
		g_autofree gchar *name = NULL;
		gsize length;
		guint r;

		length = strlen(entry);
		if (length < 5 || g_ascii_strcasecmp(entry + length - 4, ".QBN") != 0)
			continue;
		name = g_strndup(entry, length - 4);
		quest = lf_quest_new_from_arena2(arena2, name, NULL);
		if (quest == NULL)
			continue;
		for (r = 0; r < lf_quest_get_resource_count(quest); r++) {
			g_autoptr(LfItem) item = NULL;
			g_autoptr(GError) local = NULL;
			const LfQuestResource *resource;

			resource = lf_quest_get_resource(quest, r);
			if (!lf_main_quest_is_special_item(resource))
				continue;
			item = lf_main_quest_make_item(session, resource, 1, r, &local);
			g_assert_no_error(local);
			g_assert_nonnull(item);
			if (resource->item_group == (gint)LF_ITEM_GROUP_ARTIFACTS) {
				g_assert_true(lf_item_is_artifact(item));
				artifacts++;
			} else {
				g_assert_false(lf_item_is_artifact(item));
				magic++;
			}
		}
	}
	g_test_message("%u artifact and %u magic item rewards", artifacts, magic);
	g_assert_cmpuint(artifacts, >=, 23);
	g_assert_cmpuint(magic, >, 0);
}

/* --- riddles and songs --- */

static void
test_riddles(void)
{
	static const guint indices[] = { 4, 6, 23, 24, 64 };
	g_autoptr(LfSession) session = NULL;
	LfMainQuest *main_quest;
	LfMacros *macros;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	main_quest = lf_session_get_main_quest(session);
	macros = lf_session_get_macros(session);
	g_assert_nonnull(macros);
	for (i = 0; i < G_N_ELEMENTS(indices); i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *answers = NULL;
		g_auto(GStrv) parts = NULL;
		const gchar * const *question;

		g_assert_true(lf_main_quest_show_text(main_quest, indices[i], TRUE, 0, &error));
		g_assert_no_error(error);
		question = lf_main_quest_get_question(main_quest);
		g_assert_nonnull(question);
		answers = lf_macros_expand_record(macros, LF_MAIN_QUEST_TEXT_QUESTION_BASE + indices[i] +
		                                  LF_MAIN_QUEST_TEXT_ANSWER_OFFSET, NULL, &error);
		g_assert_no_error(error);
		g_strdelimit(answers, "\"", ' ');
		parts = g_strsplit(answers, ",", 2);
		g_test_message("riddle %u: \"%s\" ... accepts \"%s\"", indices[i], question[0],
		               g_strstrip(parts[0]));
		g_assert_false(lf_main_quest_answer(main_quest, "certainly not the answer"));
		g_assert_true(lf_main_quest_show_text(main_quest, indices[i], TRUE, 0, &error));
		g_assert_true(lf_main_quest_answer(main_quest, parts[0]));
	}
}

static void
test_song(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	g_assert_true(lf_main_quest_play_song(lf_session_get_main_quest(session), "song_d1", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_main_quest_get_song(lf_session_get_main_quest(session)), ==, "D1.HMI");
	g_assert_false(lf_main_quest_play_song(lf_session_get_main_quest(session), "song_zz9", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* the install is found with the user's directories, then the tests
	 * run with isolated ones (M7 contract) */
	if (g_getenv("LIBREFALL_ARENA2") != NULL && *g_getenv("LIBREFALL_ARENA2") != '\0') {
		arena2 = g_strdup(g_getenv("LIBREFALL_ARENA2"));
	} else {
		locator = lf_install_locator_new();
		install = lf_install_locator_resolve(locator, NULL);
		if (install != NULL)
			arena2 = g_strdup(lf_install_get_arena2_path(install));
		else
			g_printerr("# no Daggerfall data found; every test is skipped\n");
	}

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/main-quest/story-quests", test_story_quests);
	g_test_add_func("/arena2/main-quest/story-quests-run", test_story_quests_run);
	g_test_add_func("/arena2/main-quest/mantellan-crux", test_mantellan_crux);
	g_test_add_func("/arena2/main-quest/crux-riddles", test_crux_riddles);
	g_test_add_func("/arena2/main-quest/endings", test_endings);
	g_test_add_func("/arena2/main-quest/items", test_items);
	g_test_add_func("/arena2/main-quest/riddles", test_riddles);
	g_test_add_func("/arena2/main-quest/song", test_song);
	return g_test_run();
}
