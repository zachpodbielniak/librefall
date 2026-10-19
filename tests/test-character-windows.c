/*
 * test-character-windows.c - the skills tracker, the reputation window,
 * the achievements window and the toast (M8, U8.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Over a started game of the synthetic world with the society data: the
 * skill rows read the skill checks' numbers (uses scaled by the
 * reflexes, uses needed, the level-up sum's skills, the mastery cap);
 * the level's progress; recent gains from real skill checks, saved
 * (section "skill-gains" version 1) and refused when broken; the
 * reputation rows of guilds and factions with the next rank's needs and
 * services, the filters; the three windows on a UI manager without a
 * skin: actions, rows, selection, details, filters, the character
 * sheet's links; the toast with ui.achievement-toasts.  No real game
 * data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfPlayer    *player;
	LfUiManager *ui;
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
	lf_tm6_add_society_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "debug-god-mode", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->player = lf_session_get_player(f->session);
	g_assert_nonnull(f->player);
	g_assert_nonnull(lf_entity_get_career(LF_ENTITY(f->player)));
	f->ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(f->ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(f->ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(f->ui, 320, 200);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->ui);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* --- skills --- */

static void
test_skill_progress(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(LfSkillProgress) row = NULL;
	LfCareer *career;
	LfLevelProgress level;
	guint primary;
	guint levels;
	guint i;

	(void)data;
	career = lf_entity_get_career(LF_ENTITY(f->player));
	lf_player_tally_skill(f->player, career->primary_skills[0], 3);
	row = lf_skill_progress_new(f->player, career->primary_skills[0]);
	g_assert_cmpint(row->group, ==, LF_SKILL_GROUP_PRIMARY);
	g_assert_true(row->levels);
	g_assert_cmpint(row->uses, ==, lf_player_get_scaled_skill_uses(f->player, career->primary_skills[0]));
	g_assert_cmpint(row->uses, >, 0);
	g_assert_cmpint(row->needed, ==, lf_player_get_skill_uses_needed(f->player, career->primary_skills[0]));
	g_assert_cmpfloat_with_epsilon(row->fraction, MIN((gdouble)row->uses / (gdouble)row->needed, 1.0), 1e-9);
	g_assert_false(row->maxed);

	/* every skill, primary first; the level-up sum's skills marked */
	rows = lf_skill_progress_collect(f->player);
	g_assert_cmpuint(rows->len, ==, LF_SKILL_COUNT);
	primary = 0;
	levels = 0;
	for (i = 0; i < rows->len; i++) {
		const LfSkillProgress *p = (const LfSkillProgress *)g_ptr_array_index(rows, i);

		if (i > 0)
			g_assert_cmpint(((const LfSkillProgress *)g_ptr_array_index(rows, i - 1))->group, <=, p->group);
		if (p->group == LF_SKILL_GROUP_PRIMARY)
			primary++;
		if (p->levels)
			levels++;
		g_assert_true(p->fraction >= 0.0 && p->fraction <= 1.0);
	}
	g_assert_cmpuint(primary, ==, 3);
	g_assert_cmpuint(levels, ==, 3 + 2 + 1);

	/* a lowest major skill does not count; mastery stops the rows */
	lf_entity_set_skill(LF_ENTITY(f->player), career->major_skills[0], 5);
	lf_entity_set_skill(LF_ENTITY(f->player), career->major_skills[1], 60);
	lf_entity_set_skill(LF_ENTITY(f->player), career->major_skills[2], 70);
	{
		g_autoptr(LfSkillProgress) low = lf_skill_progress_new(f->player, career->major_skills[0]);
		g_autoptr(LfSkillProgress) high = lf_skill_progress_new(f->player, career->major_skills[2]);

		g_assert_false(low->levels);
		g_assert_true(high->levels);
	}
	lf_entity_set_skill(LF_ENTITY(f->player), career->primary_skills[1], 100);
	lf_entity_set_skill(LF_ENTITY(f->player), career->primary_skills[2], 95);
	{
		g_autoptr(LfSkillProgress) top = lf_skill_progress_new(f->player, career->primary_skills[1]);
		g_autoptr(LfSkillProgress) capped = lf_skill_progress_new(f->player, career->primary_skills[2]);

		g_assert_true(top->maxed);
		g_assert_true(capped->maxed);
		g_assert_cmpfloat(capped->fraction, ==, 1.0);
	}

	/* the level from the level-up skill sum: 15 points a level */
	lf_level_progress_get(f->player, &level);
	g_assert_cmpint(level.sum, ==, lf_player_get_level_up_skill_sum(f->player));
	g_assert_cmpint(level.next_sum - level.level_sum, ==, 15);
	g_assert_true(level.fraction >= 0.0 && level.fraction <= 1.0);
	{
		g_autofree gchar *name = lf_skill_get_display_name(LF_SKILL_HAND_TO_HAND);
		g_autofree gchar *blade = lf_skill_get_display_name(LF_SKILL_SHORT_BLADE);

		g_assert_cmpstr(name, ==, "Hand-to-Hand");
		g_assert_cmpstr(blade, ==, "Short Blade");
	}
}

static void
test_skill_gains(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) gains = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	LfSkillTracker *tracker;
	LfSaveGame *save;
	gint before;
	guint i;

	(void)data;
	tracker = lf_skill_tracker_get_for_session(f->session);
	g_assert_nonnull(tracker);
	before = lf_entity_get_skill(LF_ENTITY(f->player), LF_SKILL_MEDICAL);
	/* a real skill check: enough uses for a point */
	lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, 2 * lf_player_get_skill_uses_needed(f->player, LF_SKILL_MEDICAL));
	lf_player_raise_skills(f->player, lf_session_get_random(f->session));
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(f->player), LF_SKILL_MEDICAL), ==, before + 1);
	gains = lf_skill_tracker_get_gains(tracker);
	g_assert_cmpuint(gains->len, >=, 1);
	g_assert_cmpint(((const LfSkillGain *)g_ptr_array_index(gains, 0))->value, >, 0);
	g_assert_cmpint(lf_skill_tracker_count_recent(tracker, LF_SKILL_MEDICAL), ==, 1);
	rows = lf_skill_tracker_collect(tracker, f->player);
	for (i = 0; i < rows->len; i++) {
		const LfSkillProgress *p = (const LfSkillProgress *)g_ptr_array_index(rows, i);

		if (p->skill == LF_SKILL_MEDICAL)
			g_assert_cmpint(p->recent, ==, 1);
	}

	/* the newest LF_SKILL_TRACKER_RECENT_GAINS only */
	for (i = 0; i < LF_SKILL_TRACKER_RECENT_GAINS + 3; i++)
		lf_skill_tracker_record(tracker, LF_SKILL_ARCHERY, 10 + (gint)i, i);
	g_clear_pointer(&gains, g_ptr_array_unref);
	gains = lf_skill_tracker_get_gains(tracker);
	g_assert_cmpuint(gains->len, ==, LF_SKILL_TRACKER_RECENT_GAINS);
	g_assert_cmpint(((const LfSkillGain *)g_ptr_array_index(gains, 0))->value, ==,
	                10 + LF_SKILL_TRACKER_RECENT_GAINS + 2);

	/* the state, refused when broken */
	state = lf_skill_tracker_save_state(tracker);
	bad = g_variant_ref_sink(g_variant_new_string("x"));
	g_assert_false(lf_skill_tracker_restore_state(tracker, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_skill_tracker_count_recent(tracker, LF_SKILL_ARCHERY), ==, LF_SKILL_TRACKER_RECENT_GAINS);

	/* through a real save: a new game forgets, the load brings them back */
	save = lf_session_get_save_game(f->session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_SKILL_TRACKER_SAVE_SECTION), ==, 1);
	g_assert_true(lf_save_game_save(save, "skills", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	g_assert_cmpint(lf_skill_tracker_count_recent(tracker, LF_SKILL_ARCHERY), ==, 0);
	g_assert_true(lf_save_game_load(save, "skills", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_skill_tracker_count_recent(tracker, LF_SKILL_ARCHERY), ==, LF_SKILL_TRACKER_RECENT_GAINS);
	(void)state;
}

/* G7: gains beyond the skill checks: a script's or a reward's rise counts, a drop and a check's own point do not */
static void
test_gains_beyond_checks(
	Fx            *f,
	gconstpointer  data
){
	LfSkillTracker *tracker;
	gint base;

	(void)data;
	tracker = lf_skill_tracker_get_for_session(f->session);
	g_assert_nonnull(tracker);
	/* the first tick only takes the values */
	lf_session_step(f->session, 0.1);
	g_assert_cmpint(lf_skill_tracker_count_recent(tracker, LF_SKILL_ARCHERY), ==, 0);
	base = lf_entity_get_base_skill(LF_ENTITY(f->player), LF_SKILL_ARCHERY);

	/* raised by something that is no skill check */
	lf_entity_set_skill(LF_ENTITY(f->player), LF_SKILL_ARCHERY, base + 3);
	lf_session_step(f->session, 0.1);
	g_assert_cmpint(lf_skill_tracker_count_recent(tracker, LF_SKILL_ARCHERY), ==, 1);
	{
		g_autoptr(GPtrArray) gains = lf_skill_tracker_get_gains(tracker);

		g_assert_cmpint(((const LfSkillGain *)g_ptr_array_index(gains, 0))->skill, ==, LF_SKILL_ARCHERY);
		g_assert_cmpint(((const LfSkillGain *)g_ptr_array_index(gains, 0))->value, ==, base + 3);
	}
	/* a drop is no gain, a still skill none either */
	lf_entity_set_skill(LF_ENTITY(f->player), LF_SKILL_ARCHERY, base);
	lf_session_step(f->session, 0.1);
	lf_session_step(f->session, 0.1);
	g_assert_cmpint(lf_skill_tracker_count_recent(tracker, LF_SKILL_ARCHERY), ==, 1);

	/* a skill check's point is recorded once, by its hook, not again by the comparison */
	lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, 2 * lf_player_get_skill_uses_needed(f->player, LF_SKILL_MEDICAL));
	lf_player_raise_skills(f->player, lf_session_get_random(f->session));
	lf_session_step(f->session, 0.1);
	g_assert_cmpint(lf_skill_tracker_count_recent(tracker, LF_SKILL_MEDICAL), ==, 1);
}

/* --- reputation --- */

static const LfReputationRow *
find_row(
	GPtrArray *rows,
	gint       faction
){
	guint i;

	for (i = 0; i < rows->len; i++)
		if (((const LfReputationRow *)g_ptr_array_index(rows, i))->faction == faction)
			return (const LfReputationRow *)g_ptr_array_index(rows, i);
	return NULL;
}

static void
test_reputation(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfReputationRow) row = NULL;
	g_autoptr(LfReputationRow) joined = NULL;
	g_autoptr(LfReputationRow) trainers = NULL;
	g_autoptr(GPtrArray) guilds = NULL;
	g_autoptr(GPtrArray) known = NULL;
	g_autoptr(GPtrArray) all = NULL;
	g_autoptr(GError) error = NULL;
	LfFactionTable *factions;

	(void)data;
	factions = lf_session_get_factions(f->session);
	g_assert_nonnull(factions);
	g_assert_cmpstr(lf_reputation_standing(-80), ==, "Hated");
	g_assert_cmpstr(lf_reputation_standing(-30), ==, "Hostile");
	g_assert_cmpstr(lf_reputation_standing(-1), ==, "Disliked");
	g_assert_cmpstr(lf_reputation_standing(0), ==, "Neutral");
	g_assert_cmpstr(lf_reputation_standing(15), ==, "Liked");
	g_assert_cmpstr(lf_reputation_standing(45), ==, "Honored");
	g_assert_cmpstr(lf_reputation_standing(90), ==, "Revered");
	g_assert_null(lf_reputation_row_new(f->session, 99999));

	/* an outsider: what joining needs */
	row = lf_reputation_row_new(f->session, LF_TM6S_FIGHTERS);
	g_assert_nonnull(row);
	g_assert_true(row->guild);
	g_assert_cmpint(row->guild_kind, ==, LF_GUILD_KIND_FIGHTERS_GUILD);
	g_assert_false(row->member);
	g_assert_cmpint(row->rank, ==, -1);
	g_assert_cmpint(row->next_rank, ==, 0);
	g_assert_nonnull(strstr(row->next_text, "Join"));
	g_assert_nonnull(strstr(row->next_text, "Needs reputation"));
	g_assert_nonnull(strstr(row->next_text, " at "));
	g_assert_false(row->next_ready);

	/* a member: the next rank's title, needs and services */
	lf_entity_set_skill(LF_ENTITY(f->player), LF_SKILL_AXE, 30);
	lf_entity_set_skill(LF_ENTITY(f->player), LF_SKILL_ARCHERY, 30);
	g_assert_true(lf_guild_manager_join(lf_session_get_guilds(f->session), f->session, LF_TM6S_FIGHTERS, &error));
	g_assert_no_error(error);
	joined = lf_reputation_row_new(f->session, LF_TM6S_FIGHTERS);
	g_assert_true(joined->member);
	g_assert_cmpint(joined->rank, ==, 0);
	g_assert_cmpint(joined->next_rank, ==, 1);
	g_assert_nonnull(strstr(joined->next_text, "Next:"));
	g_assert_cmpint(joined->next_reputation, ==,
	                lf_guild_get_required_reputation(lf_guild_manager_get_guild(lf_session_get_guilds(f->session),
	                                                                            LF_TM6S_FIGHTERS), 1));
	{
		gint high = 0;
		gint low = 0;

		g_assert_true(lf_guild_get_skill_requirements(lf_guild_manager_get_guild(lf_session_get_guilds(f->session),
		                                              LF_TM6S_FIGHTERS), 1, &high, &low));
		g_assert_cmpint(high, >=, low);
		g_assert_false(lf_guild_get_skill_requirements(lf_guild_manager_get_guild(lf_session_get_guilds(f->session),
		                                               LF_TM6S_FIGHTERS), 99, NULL, NULL));
	}
	/* the trainers' faction is a faction of its own, not a second guild row */
	trainers = lf_reputation_row_new(f->session, LF_TM6S_FIGHTER_TRAIN);
	g_assert_false(trainers->guild);

	/* the filters */
	lf_faction_table_set_reputation(factions, LF_TM6S_REALM, -60, NULL);
	known = lf_reputation_collect(f->session, LF_REPUTATION_FILTER_KNOWN);
	g_assert_nonnull(find_row(known, LF_TM6S_FIGHTERS));
	g_assert_nonnull(find_row(known, LF_TM6S_REALM));
	g_assert_cmpstr(find_row(known, LF_TM6S_REALM)->standing, ==, "Hated");
	g_assert_cmpint(((const LfReputationRow *)g_ptr_array_index(known, 0))->faction, ==, LF_TM6S_FIGHTERS);
	guilds = lf_reputation_collect(f->session, LF_REPUTATION_FILTER_GUILDS);
	g_assert_nonnull(find_row(guilds, LF_TM6S_MAGES));
	g_assert_null(find_row(guilds, LF_TM6S_FIGHTER_TRAIN));
	g_assert_null(find_row(guilds, LF_TM6S_REALM));
	all = lf_reputation_collect(f->session, LF_REPUTATION_FILTER_ALL);
	g_assert_cmpuint(all->len, ==, lf_faction_table_get_count(factions));
}

/* --- the windows --- */

static void
test_windows(
	Fx            *f,
	gconstpointer  data
){
	LfAchievements *achievements;
	const gchar *details;
	guint rows;

	(void)data;
	/* the skills tracker: rows with headers, a selection, details */
	g_assert_true(lf_ui_windows_handle_action(f->ui, "skills"));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_SKILLS));
	rows = lf_ui_character_window_get_row_count(f->ui, LF_UI_WINDOW_KIND_SKILLS);
	g_assert_cmpuint(rows, ==, LF_SKILL_COUNT + 4);
	g_assert_cmpstr(lf_ui_character_window_get_row_text(f->ui, LF_UI_WINDOW_KIND_SKILLS, 0), ==, "Primary skills\t");
	g_assert_true(lf_ui_character_window_select(f->ui, LF_UI_WINDOW_KIND_SKILLS, "medical"));
	g_assert_cmpstr(lf_ui_character_window_get_selected(f->ui, LF_UI_WINDOW_KIND_SKILLS), ==, "medical");
	details = lf_ui_character_window_get_details(f->ui, LF_UI_WINDOW_KIND_SKILLS);
	g_assert_nonnull(strstr(details, "Medical"));
	g_assert_nonnull(strstr(details, "uses"));
	g_assert_nonnull(strstr(lf_ui_character_window_get_title(f->ui, LF_UI_WINDOW_KIND_SKILLS), "level"));
	g_assert_false(lf_ui_character_window_select(f->ui, LF_UI_WINDOW_KIND_SKILLS, "no-skill"));
	g_assert_true(lf_ui_character_window_click(f->ui, LF_UI_WINDOW_KIND_SKILLS, "Down"));
	g_assert_false(lf_ui_character_window_click(f->ui, LF_UI_WINDOW_KIND_SKILLS, "Filter"));

	/* another character window's key switches */
	g_assert_true(lf_ui_windows_handle_action(f->ui, "reputation"));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_SKILLS));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_REPUTATION));
	g_assert_true(lf_ui_character_window_set_filter(f->ui, LF_UI_WINDOW_KIND_REPUTATION, LF_REPUTATION_FILTER_GUILDS));
	g_assert_cmpuint(lf_ui_character_window_get_row_count(f->ui, LF_UI_WINDOW_KIND_REPUTATION), >, 1);
	{
		g_autofree gchar *key = g_strdup_printf("%d", LF_TM6S_MAGES);

		g_assert_true(lf_ui_character_window_select(f->ui, LF_UI_WINDOW_KIND_REPUTATION, key));
		g_assert_nonnull(strstr(lf_ui_character_window_get_details(f->ui, LF_UI_WINDOW_KIND_REPUTATION),
		                        "not a member"));
	}
	g_assert_true(lf_ui_character_window_click(f->ui, LF_UI_WINDOW_KIND_REPUTATION, "Filter"));
	g_assert_false(lf_ui_character_window_set_filter(f->ui, LF_UI_WINDOW_KIND_REPUTATION, 9));
	g_assert_true(lf_ui_character_window_click(f->ui, LF_UI_WINDOW_KIND_REPUTATION, "Close"));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_REPUTATION));

	/* achievements: categories, points, hidden ones hidden */
	achievements = lf_achievements_get_for_session(f->session);
	g_assert_true(lf_achievements_unlock(achievements, "first-blood"));
	g_assert_true(lf_ui_windows_handle_action(f->ui, "achievements"));
	g_assert_nonnull(strstr(lf_ui_character_window_get_title(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS), "5 /"));
	g_assert_true(lf_ui_character_window_select(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS, "first-blood"));
	g_assert_nonnull(strstr(lf_ui_character_window_get_details(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS), "Earned"));
	g_assert_true(lf_ui_character_window_select(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS, "ending-blades"));
	g_assert_nonnull(strstr(lf_ui_character_window_get_details(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS),
	                        "Hidden achievement"));
	g_assert_true(lf_ui_character_window_set_filter(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS, 6));  /* combat */
	g_assert_cmpstr(lf_ui_character_window_get_row_text(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS, 0), ==, "Combat\t");
	g_assert_cmpuint(lf_ui_character_window_get_row_count(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS), ==, 5);
	/* progress follows while open */
	g_assert_true(lf_achievements_progress(achievements, "seasoned", "foes", 50));
	g_assert_true(lf_ui_character_window_select(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS, "seasoned"));
	g_assert_nonnull(strstr(lf_ui_character_window_get_details(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS), "50/100"));
	g_assert_true(lf_ui_windows_handle_action(f->ui, "achievements"));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_ACHIEVEMENTS));
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_ACHIEVEMENTS), ==, "achievements");

	/* the character sheet links */
	g_assert_true(lf_ui_windows_open(f->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	{
		LfUiFrame *link = lf_ui_manager_get_frame(f->ui, "CharacterSheetReputationLink");

		g_assert_nonnull(link);
		lf_ui_button_click(LF_UI_BUTTON(link), 0);
	}
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_REPUTATION));
}

static void
test_toast(
	Fx            *f,
	gconstpointer  data
){
	LfAchievements *achievements;

	(void)data;
	achievements = lf_achievements_get_for_session(f->session);
	/* classic: no toast even when earned */
	g_assert_true(lf_achievements_unlock(achievements, "wanderer"));
	g_assert_null(lf_ui_achievement_toast_get_text(f->ui));
	g_object_set(f->world.config, "ui-achievement-toasts", TRUE, NULL);
	g_assert_cmpstr(lf_ui_achievement_toast_get_text(f->ui), ==, "Achievement earned\nWanderer\n5 points");
	/* it ends with the session's ticks */
	lrg_achievement_toasts_update(lf_achievements_get_toasts(achievements), 60.0);
	g_assert_null(lf_ui_achievement_toast_get_text(f->ui));
	/* ui.modern-hud turns it on too */
	g_object_set(f->world.config, "ui-achievement-toasts", FALSE, "ui-modern-hud", TRUE, NULL);
	g_assert_true(lf_achievements_unlock(achievements, "delver"));
	g_assert_nonnull(lf_ui_achievement_toast_get_text(f->ui));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/character/skills/progress", Fx, NULL, fx_setup, test_skill_progress, fx_teardown);
	g_test_add("/character/skills/gains", Fx, NULL, fx_setup, test_skill_gains, fx_teardown);
	g_test_add("/character/skills/gains-beyond-checks", Fx, NULL, fx_setup, test_gains_beyond_checks, fx_teardown);
	g_test_add("/character/reputation", Fx, NULL, fx_setup, test_reputation, fx_teardown);
	g_test_add("/character/windows", Fx, NULL, fx_setup, test_windows, fx_teardown);
	g_test_add("/character/toast", Fx, NULL, fx_setup, test_toast, fx_teardown);
	return g_test_run();
}
