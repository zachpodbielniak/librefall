/*
 * test-achievements.c - achievements: the catalogue, criteria from hooks,
 * character and account progress (M8, U8.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The built-in catalogue loads and validates; malformed catalogues fail
 * with a GError and add nothing; criteria count, take values and count
 * distinct keys from hook events (where patterns, the player subject),
 * nothing counts with achievements.enabled off; unlocks emit the hook
 * and queue a toast; the account's file is written, read back, refused
 * when broken; the character's progress resets with a new character and
 * round-trips through a real save (section "achievements" version 1);
 * a mod's achievements leave with the mod and keep their progress.  No
 * real game data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

static guint unlocked_hooks;

static gboolean
on_unlocked(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	g_assert_nonnull(lf_hook_event_get_string(event, "id"));
	unlocked_hooks++;
	return FALSE;
}

static LfAchievements *
new_achievements(
	LfConfig  *config,
	LfHookBus *hooks
){
	g_autoptr(GError) error = NULL;
	LfAchievements *a;

	a = lf_achievements_new(config, hooks, &error);
	g_assert_no_error(error);
	g_assert_nonnull(a);
	return a;
}

static void
emit_quest_ended(
	LfHookBus   *hooks,
	const gchar *quest,
	gboolean     success
){
	g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_QUEST_ENDED);

	lf_hook_event_set_int(event, "uid", 1);
	lf_hook_event_set_string(event, "quest", quest);
	lf_hook_event_set_boolean(event, "success", success);
	lf_hook_bus_emit(hooks, event);
}

/* --- the catalogue --- */

static void
test_builtin(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfAchievements) a = new_achievements(config, hooks);
	g_auto(GStrv) categories = NULL;
	LrgAchievement *every;
	LrgAchievement *ending;
	guint total;
	guint points;

	categories = lf_achievements_get_categories(a);
	g_assert_cmpuint(g_strv_length(categories), ==, 10);
	g_assert_true(g_strv_contains((const gchar * const *)categories, "main-quest"));
	/* M21 (U21.2): the appearance collection's own */
	g_assert_true(g_strv_contains((const gchar * const *)categories, "collections"));
	g_assert_cmpuint(lf_achievements_count(a, "collections", NULL, NULL, NULL), ==, 4);
	g_assert_nonnull(lf_achievements_get(a, "wardrobe-vast"));
	g_assert_nonnull(lf_achievements_get(a, "new-look"));
	/* M12 (U12.5): the delves' own */
	g_assert_true(g_strv_contains((const gchar * const *)categories, "delves"));
	g_assert_cmpuint(lf_achievements_count(a, "delves", NULL, NULL, NULL), ==, 7);
	/* M13 (U13.4): the world events' gates and bosses */
	g_assert_cmpstr(lf_achievements_get_category_name(a, "world-events"), ==, "World Events");
	g_assert_nonnull(lf_achievements_get(a, "gate-closer"));
	g_assert_nonnull(lf_achievements_get(a, "world-boss-regions"));
	g_assert_cmpstr(lf_achievements_get_category_name(a, "endings"), ==, "Endings");
	g_assert_cmpuint(lf_achievements_count(a, NULL, NULL, NULL, &total), >=, 30);
	g_assert_cmpuint(total, >, 0);
	g_assert_cmpuint(lf_achievements_count(a, "endings", NULL, &points, NULL), ==, 8);
	g_assert_cmpuint(points, ==, 0);
	every = lf_achievements_get(a, "every-ending");
	g_assert_nonnull(every);
	g_assert_cmpint(lrg_achievement_get_scope(every), ==, LRG_ACHIEVEMENT_SCOPE_ACCOUNT);
	ending = lf_achievements_get(a, "ending-blades");
	g_assert_true(lrg_achievement_is_hidden(ending));
	g_assert_cmpint(lrg_achievement_get_scope(ending), ==, LRG_ACHIEVEMENT_SCOPE_CHARACTER);
	g_assert_cmpstr(lf_achievements_get_owner(a, "first-blood"), ==, LF_ACHIEVEMENTS_BUILTIN_OWNER);
	{
		g_autofree gchar *hidden = lf_achievements_describe(a, "ending-blades");
		g_autofree gchar *plain = lf_achievements_describe(a, "wanderer");

		g_assert_cmpstr(hidden, ==, "Hidden");
		g_assert_cmpstr(plain, ==, "Places visited: 0/10");
	}
}

static void
test_malformed(void)
{
	static const struct {
		const gchar *yaml;
		gint         code;
		const gchar *words;
	} cases[] = {
		{ "version: 1\nachievements: [ {", LF_ERROR_INVALID_DATA, NULL },
		{ "- a\n- b\n", LF_ERROR_INVALID_DATA, "mapping" },
		{ "version: 2\n", LF_ERROR_UNKNOWN_VERSION, "version" },
		{ "version: 1\nachievements: 3\n", LF_ERROR_INVALID_DATA, "list" },
		{ "version: 1\nachievements:\n  - { id: x }\n", LF_ERROR_INVALID_DATA, "name" },
		{ "version: 1\nachievements:\n  - { id: first-blood, name: Again }\n", LF_ERROR_INVALID_DATA, "exists" },
		{ "version: 1\nachievements:\n  - { id: a, name: A }\n  - { id: a, name: B }\n",
		  LF_ERROR_INVALID_DATA, "twice" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, category: nowhere }\n", LF_ERROR_INVALID_DATA,
		  "category" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, scope: galaxy }\n", LF_ERROR_INVALID_DATA, "scope" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, points: lots }\n", LF_ERROR_INVALID_DATA, "points" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, hidden: maybe }\n", LF_ERROR_INVALID_DATA, "hidden" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, criteria: [ { id: c, hook: no-such-hook } ] }\n",
		  LF_ERROR_INVALID_DATA, "hook" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, criteria: [ { id: c, hook: level-up, count: 0 } ] }\n",
		  LF_ERROR_INVALID_DATA, "count" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, criteria: [ { id: c, hook: level-up, value: level, "
		  "distinct: level } ] }\n", LF_ERROR_INVALID_DATA, "together" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, criteria: [ { id: c, where: { x: y } } ] }\n",
		  LF_ERROR_INVALID_DATA, "hook" },
		{ "version: 1\nachievements:\n  - { id: a, name: A, criteria: [ { id: c }, { id: c } ] }\n",
		  LF_ERROR_INVALID_DATA, "twice" },
		{ "version: 1\ncategories: [ { id: quests } ]\n", LF_ERROR_INVALID_DATA, "exists" },
	};
	g_autoptr(LfAchievements) a = new_achievements(NULL, NULL);
	guint before;
	guint i;

	before = lf_achievements_count(a, NULL, NULL, NULL, NULL);
	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GError) error = NULL;
		g_auto(GStrv) categories = NULL;

		g_assert_cmpuint(lf_achievements_load_catalogue(a, cases[i].yaml, -1, "mod", &error), ==, 0);
		g_assert_error(error, LF_ERROR, cases[i].code);
		if (cases[i].words != NULL && strstr(error->message, cases[i].words) == NULL)
			g_error("case %u: '%s' lacks '%s'", i, error->message, cases[i].words);
		g_assert_cmpuint(lf_achievements_count(a, NULL, NULL, NULL, NULL), ==, before);
		categories = lf_achievements_get_categories(a);
		g_assert_cmpuint(g_strv_length(categories), ==, 10);
	}
	/* a good one adds its category and achievements */
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint(lf_achievements_load_catalogue(a,
			"version: 1\ncategories: [ { id: mine, name: Mine } ]\n"
			"achievements:\n  - { id: m1, name: M1, category: mine, points: 3 }\n"
			"  - { id: m2, name: M2, category: mine, criteria: [ { id: c, count: 2 } ] }\n",
			-1, "mod", &error), ==, 2);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_achievements_count(a, "mine", NULL, NULL, NULL), ==, 2);
	}
}

/* --- criteria from hooks --- */

static void
test_hooks(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfAchievements) a = NULL;
	g_autoptr(LfPlayer) player = lf_player_new("Tester", NULL);
	LrgAchievementToasts *toasts;
	LrgAchievementCriterion *c;
	guint i;

	g_object_set(config, "ui-achievement-toast-seconds", 2.0, NULL);
	a = new_achievements(config, hooks);
	unlocked_hooks = 0;
	lf_hook_bus_connect(hooks, LF_HOOK_ACHIEVEMENT_UNLOCKED, on_unlocked, NULL, NULL, 0);
	toasts = lf_achievements_get_toasts(a);

	/* a successful quest: First Errand; a failed one counts elsewhere */
	emit_quest_ended(hooks, "A0C00Y00", FALSE);
	g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(a, "first-errand")));
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "shrugged-off")));
	emit_quest_ended(hooks, "A0C00Y00", TRUE);
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "first-errand")));
	g_assert_cmpuint(unlocked_hooks, ==, 2);
	g_assert_cmpuint(lrg_achievement_toasts_get_count(toasts), ==, 1);
	g_assert_cmpuint(lrg_achievement_toasts_get_waiting(toasts), ==, 1);
	lrg_achievement_toasts_update(toasts, 2.5);
	g_assert_cmpstr(lrg_achievement_toast_get_id(lrg_achievement_toasts_get_toast(toasts, 0)), ==, "first-errand");
	/* the story's chapters match the glob, case-insensitively, and count distinct */
	emit_quest_ended(hooks, "s0000001", TRUE);
	emit_quest_ended(hooks, "S0000001", TRUE);
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "summoned-west")));
	c = lrg_achievement_get_criterion(lf_achievements_get(a, "deep-in-it"), "chapters");
	g_assert_cmpint(lrg_achievement_criterion_get_current(c), ==, 2);

	/* kills by the player only (killer-load-id 1) */
	for (i = 0; i < 3; i++) {
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_ENTITY_DIED);

		lf_hook_event_set_int(event, "killer-load-id", i == 2 ? 7 : 1);
		lf_hook_bus_emit(hooks, event);
	}
	c = lrg_achievement_get_criterion(lf_achievements_get(a, "seasoned"), "foes");
	g_assert_cmpint(lrg_achievement_criterion_get_current(c), ==, 2);
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "first-blood")));

	/* distinct places */
	for (i = 0; i < 12; i++) {
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);
		g_autofree gchar *name = g_strdup_printf("Town %u", i % 11);

		lf_hook_event_set_string(event, "location-name", name);
		lf_hook_bus_emit(hooks, event);
	}
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "wanderer")));

	c = lrg_achievement_get_criterion(lf_achievements_get(a, "well-travelled"), "places");
	g_assert_cmpint(lrg_achievement_criterion_get_current(c), ==, 11);

	/* levels: the player's only, the highest value */
	{
		g_autoptr(LfHookEvent) other = lf_hook_event_new(LF_HOOK_LEVEL_UP);
		g_autoptr(LfHookEvent) mine = lf_hook_event_new(LF_HOOK_LEVEL_UP);
		g_autoptr(LfHookEvent) lower = lf_hook_event_new(LF_HOOK_LEVEL_UP);

		lf_hook_event_set_int(other, "level", 30);
		lf_hook_bus_emit(hooks, other);
		g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(a, "level-5")));
		lf_hook_event_set_int(mine, "level", 7);
		lf_hook_event_set_subject(mine, G_OBJECT(player));
		lf_hook_bus_emit(hooks, mine);
		lf_hook_event_set_int(lower, "level", 3);
		lf_hook_event_set_subject(lower, G_OBJECT(player));
		lf_hook_bus_emit(hooks, lower);
		g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "level-5")));
		c = lrg_achievement_get_criterion(lf_achievements_get(a, "level-10"), "level");
		g_assert_cmpint(lrg_achievement_criterion_get_current(c), ==, 7);
	}

	/* G7: map discovery counts the distinct pixels (a pixel found twice is one) */
	for (i = 0; i < 30; i++) {
		g_autoptr(LfHookEvent) found = lf_hook_event_new(LF_HOOK_LOCATION_DISCOVERED);

		lf_hook_event_set_int(found, "pixel", 1000 + (i % 26));
		lf_hook_event_set_int(found, "map-x", (i % 26) + 3);
		lf_hook_event_set_int(found, "map-y", 7);
		lf_hook_event_set_string(found, "name", "Somewhere");
		lf_hook_bus_emit(hooks, found);
		if (i == 23)
			g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(a, "charted")));
	}
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "charted")));
	g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(a, "mapmaker")));
	/* achievements.enabled off: nothing counts */
	g_object_set(config, "achievements-enabled", FALSE, NULL);
	{
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_ENTITY_DIED);

		lf_hook_event_set_int(event, "killer-load-id", 1);
		g_assert_cmpuint(lf_achievements_handle_event(a, event), ==, 0);
	}
	c = lrg_achievement_get_criterion(lf_achievements_get(a, "seasoned"), "foes");
	g_assert_cmpint(lrg_achievement_criterion_get_current(c), ==, 2);

	/* scripts' criteria without hooks, and unlocks by hand */
	g_object_set(config, "achievements-enabled", TRUE, NULL);
	g_assert_true(lf_achievements_unlock(a, "crux-walker"));
	g_assert_false(lf_achievements_unlock(a, "crux-walker"));
	g_assert_false(lf_achievements_progress(a, "seasoned", "nope", 1));
	g_assert_true(lf_achievements_progress(a, "seasoned", "foes", 5));
}

/* --- scopes and the account's file --- */

static void
test_scopes(void)
{
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfAchievements) a = new_achievements(NULL, hooks);
	g_autoptr(LfAchievements) b = NULL;
	g_autoptr(LfAchievements) c = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;

	path = g_build_filename(g_get_user_data_dir(), "librefall", LF_ACHIEVEMENTS_FILE_NAME, NULL);
	lf_achievements_set_account_file(a, path);
	g_assert_true(lf_achievements_load_account(a, &error));   /* missing: empty */
	g_assert_no_error(error);

	/* an account achievement writes the file as it moves */
	{
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_GAME_COMPLETED);

		lf_hook_event_set_string(event, "ending", "blades");
		lf_hook_bus_emit(hooks, event);
	}
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "ending-blades")));
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	g_assert_nonnull(strstr(text, "every-ending"));
	g_assert_nonnull(strstr(text, "blades"));

	/* the character's state is its own */
	state = lf_achievements_save_state(a);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE(LRG_ACHIEVEMENT_STATE_TYPE)));
	lf_achievements_reset_character(a);
	g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(a, "ending-blades")));
	g_assert_cmpint(lrg_achievement_criterion_get_current(
		lrg_achievement_get_criterion(lf_achievements_get(a, "every-ending"), "endings")), ==, 1);
	g_assert_true(lf_achievements_restore_state(a, state, &error));
	g_assert_no_error(error);
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "ending-blades")));
	bad = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_achievements_restore_state(a, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "ending-blades")));

	/* another character (another game) reads the account back */
	b = new_achievements(NULL, NULL);
	lf_achievements_set_account_file(b, path);
	g_assert_true(lf_achievements_load_account(b, &error));
	g_assert_no_error(error);
	g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(b, "ending-blades")));
	g_assert_true(lrg_achievement_criterion_has_key(
		lrg_achievement_get_criterion(lf_achievements_get(b, "every-ending"), "endings"), "blades"));

	/* a broken file is refused and changes nothing */
	g_assert_true(g_file_set_contents(path, "version: 1\nachievements: [ { unlocked: true } ]\n", -1, NULL));
	c = new_achievements(NULL, NULL);
	lf_achievements_set_account_file(c, path);
	g_assert_false(lf_achievements_load_account(c, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(g_file_set_contents(path, "version: 9\n", -1, NULL));
	g_assert_false(lf_achievements_load_account(c, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
	g_clear_error(&error);
	g_assert_true(g_file_set_contents(path, "{ [", -1, NULL));
	g_assert_false(lf_achievements_load_account(c, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpint(lrg_achievement_criterion_get_current(
		lrg_achievement_get_criterion(lf_achievements_get(c, "every-ending"), "endings")), ==, 0);
}

/* --- a mod's achievements --- */

static void
test_mods(void)
{
	g_autoptr(LfAchievements) a = new_achievements(NULL, NULL);
	g_autoptr(LrgAchievement) coded = NULL;
	g_autoptr(LrgAchievementCriterion) crit = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *yaml = "version: 1\ncategories: [ { id: fishing, name: Fishing } ]\n"
	                    "achievements:\n  - { id: fish, name: Angler, category: fishing, "
	                    "criteria: [ { id: caught, count: 3 } ] }\n";

	g_assert_cmpuint(lf_achievements_load_catalogue(a, yaml, -1, "fishing-mod", &error), ==, 1);
	g_assert_true(lf_achievements_progress(a, "fish", "caught", 2));
	coded = lrg_achievement_new("coded", "Coded", NULL);
	lrg_achievement_set_category(coded, "nowhere");
	g_assert_false(lf_achievements_add(a, coded, "fishing-mod", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lrg_achievement_set_category(coded, "fishing");
	crit = lrg_achievement_criterion_new("progress", NULL, 2);
	lrg_achievement_add_criterion(coded, crit);
	g_assert_true(lf_achievements_add(a, coded, "fishing-mod", &error));
	g_assert_false(lf_achievements_add(a, coded, "fishing-mod", &error));
	g_clear_error(&error);

	/* the mod leaves: its achievements and category go, the progress waits */
	g_assert_cmpuint(lf_achievements_remove_owner(a, "fishing-mod"), ==, 2);
	g_assert_null(lf_achievements_get(a, "fish"));
	g_assert_null(lf_achievements_get_category_name(a, "fishing"));
	g_assert_cmpuint(lf_achievements_load_catalogue(a, yaml, -1, "fishing-mod", &error), ==, 1);
	g_assert_no_error(error);
	g_assert_cmpint(lrg_achievement_criterion_get_current(
		lrg_achievement_get_criterion(lf_achievements_get(a, "fish"), "caught")), ==, 2);
}

/* --- in a session: a new character, a save round trip --- */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
test_session_save(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfAchievements *a;
	LfSaveGame *save;
	LrgAchievementCriterion *places;
	LrgAchievementCriterion *chars;
	gint64 created;

	(void)data;
	a = lf_achievements_get_for_session(f->session);
	g_assert_nonnull(a);
	g_assert_nonnull(lf_achievements_get_account_file(a));
	save = lf_session_get_save_game(f->session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_ACHIEVEMENTS_SAVE_SECTION), ==, 1);
	g_assert_cmpuint(lf_save_game_get_builtin_version(LF_ACHIEVEMENTS_SAVE_SECTION), ==, 1);

	emit_quest_ended(lf_session_get_hooks(f->session), "Q1", TRUE);
	{
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);

		lf_hook_event_set_string(event, "location-name", "Somewhere");
		lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	}
	chars = lrg_achievement_get_criterion(lf_achievements_get(a, "many-lives"), "characters");
	created = lrg_achievement_criterion_get_current(chars);
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_CHARACTER_CREATED);
	places = lrg_achievement_get_criterion(lf_achievements_get(a, "wanderer"), "places");
	chars = lrg_achievement_get_criterion(lf_achievements_get(a, "many-lives"), "characters");
	g_assert_cmpint(lrg_achievement_criterion_get_current(places), >=, 1);
	g_assert_true(lf_save_game_save(save, "achieved", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);

	/* a new character forgets the character's, not the account's */
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(a, "first-errand")));
	g_assert_cmpint(lrg_achievement_criterion_get_current(places), ==, 0);
	g_assert_cmpint(lrg_achievement_criterion_get_current(chars), ==, created + 1);

	/* the load brings the character's back, silently */
	unlocked_hooks = 0;
	lf_hook_bus_connect(lf_session_get_hooks(f->session), LF_HOOK_ACHIEVEMENT_UNLOCKED, on_unlocked, NULL, NULL, 0);
	g_assert_true(lf_save_game_load(save, "achieved", &error));
	g_assert_no_error(error);
	g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(a, "first-errand")));
	g_assert_nonnull(lrg_achievement_get_unlock_time(lf_achievements_get(a, "first-errand")));
	g_assert_true(lrg_achievement_criterion_has_key(places, "Somewhere"));
	g_assert_cmpint(lrg_achievement_criterion_get_current(chars), ==, created + 1);
	g_assert_cmpuint(unlocked_hooks, ==, 0);
	g_assert_cmpuint(lrg_achievement_toasts_get_count(lf_achievements_get_toasts(a)), ==, 0);
}

static void
test_hook_points(void)
{
	g_assert_cmpint(LF_HOOK_SKILL_RAISED, ==, LF_HOOK_WORLD_TOOLTIP + 1);
	g_assert_cmpint(LF_HOOK_ACHIEVEMENT_UNLOCKED, ==, LF_HOOK_SKILL_RAISED + 1);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_SKILL_RAISED), ==, LF_HOOK_REDUCTION_BROADCAST);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_ACHIEVEMENT_UNLOCKED), ==, LF_HOOK_REDUCTION_BROADCAST);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_ACHIEVEMENT_UNLOCKED), ==, "achievement-unlocked");
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/achievements/catalogue/builtin", test_builtin);
	g_test_add_func("/achievements/catalogue/malformed", test_malformed);
	g_test_add_func("/achievements/criteria/hooks", test_hooks);
	g_test_add_func("/achievements/scopes", test_scopes);
	g_test_add_func("/achievements/mods", test_mods);
	g_test_add_func("/achievements/hook-points", test_hook_points);
	g_test_add("/achievements/session/save", Fx, NULL, fx_setup, test_session_save, fx_teardown);
	return g_test_run();
}
