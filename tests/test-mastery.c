/*
 * test-mastery.c - skills past 100, master perks, the remastered
 * leveling, arcane specialisations and signature spells (M11, U11.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the session cases use the synthetic world
 * (fixtures/lf-test-session.c, fixtures/lf-test-m3.c) and a seeded
 * session; the fixture's Spellsword has Medical, Etiquette and
 * Streetwise as primary skills, Jumping, Orcish and Harpy as major and
 * Giantish .. Impish as minor ones (fixtures/lf-test-m3.c).  Covered:
 * the softcap's ladder, effective values and titles; the gain curve
 * past 100 with the bank and its re-pricing, the 95 lock, career and
 * miscellaneous skills; the master perks on every formula hook they
 * use, their announcement and the hooks' off state; the remastered
 * level, bonuses, pool and allowances; the specialisation's cost and
 * magnitude, its tree and its refusals; the signature spell's growth,
 * its bonuses, its extra effect and a paid cast; the save section's
 * round trip and refusals, a session save with skills past 100; and
 * lf.progression from Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* =========================================================================
 * Rules
 * ========================================================================= */

static void
test_rules(void)
{
	LfCareer career;
	gint gains;

	/* the ladder: 1 below 100, 4 / 8 / 16, nothing at 200 */
	g_assert_cmpint(lf_skill_softcap_cost_multiplier(99), ==, 1);
	g_assert_cmpint(lf_skill_softcap_cost_multiplier(100), ==, 4);
	g_assert_cmpint(lf_skill_softcap_cost_multiplier(124), ==, 4);
	g_assert_cmpint(lf_skill_softcap_cost_multiplier(125), ==, 8);
	g_assert_cmpint(lf_skill_softcap_cost_multiplier(149), ==, 8);
	g_assert_cmpint(lf_skill_softcap_cost_multiplier(150), ==, 16);
	g_assert_cmpint(lf_skill_softcap_cost_multiplier(199), ==, 16);
	g_assert_cmpint(lf_skill_softcap_cost_multiplier(200), ==, 0);

	/* a quarter point past 100, plus the milestones */
	g_assert_cmpint(lf_skill_softcap_effective(57), ==, 57);
	g_assert_cmpint(lf_skill_softcap_effective(100), ==, 100);
	g_assert_cmpint(lf_skill_softcap_effective(103), ==, 100);
	g_assert_cmpint(lf_skill_softcap_effective(104), ==, 101);
	g_assert_cmpint(lf_skill_softcap_effective(124), ==, 106);
	g_assert_cmpint(lf_skill_softcap_effective(125), ==, 108);
	g_assert_cmpint(lf_skill_softcap_effective(150), ==, 117);
	g_assert_cmpint(lf_skill_softcap_effective(175), ==, 127);
	g_assert_cmpint(lf_skill_softcap_effective(200), ==, 140);
	g_assert_cmpint(lf_skill_softcap_effective(260), ==, 140);
	g_assert_cmpint(lf_skill_softcap_milestone_bonus(199), ==, 9);
	g_assert_null(lf_skill_softcap_title(124));
	g_assert_cmpstr(lf_skill_softcap_title(125), ==, "Expert");
	g_assert_cmpstr(lf_skill_softcap_title(160), ==, "Master");
	g_assert_cmpstr(lf_skill_softcap_title(199), ==, "Grandmaster");
	g_assert_cmpstr(lf_skill_softcap_title(200), ==, "Legend");

	/* only career skills pass 100 */
	memset(&career, 0, sizeof(career));
	career.primary_skills[0] = LF_SKILL_LONG_BLADE;
	career.primary_skills[1] = LF_SKILL_NONE;
	career.primary_skills[2] = LF_SKILL_NONE;
	career.major_skills[0] = LF_SKILL_DESTRUCTION;
	career.major_skills[1] = LF_SKILL_NONE;
	career.major_skills[2] = LF_SKILL_NONE;
	for (gains = 0; gains < 6; gains++)
		career.minor_skills[gains] = LF_SKILL_NONE;
	career.minor_skills[3] = LF_SKILL_STEALTH;
	g_assert_true(lf_skill_softcap_can_pass(&career, LF_SKILL_LONG_BLADE));
	g_assert_true(lf_skill_softcap_can_pass(&career, LF_SKILL_DESTRUCTION));
	g_assert_true(lf_skill_softcap_can_pass(&career, LF_SKILL_STEALTH));
	g_assert_false(lf_skill_softcap_can_pass(&career, LF_SKILL_AXE));
	g_assert_false(lf_skill_softcap_can_pass(NULL, LF_SKILL_LONG_BLADE));

	/* DFU's governing attributes */
	g_assert_cmpint(lf_skill_get_governing_attribute(LF_SKILL_AXE), ==, LF_ATTRIBUTE_STRENGTH);
	g_assert_cmpint(lf_skill_get_governing_attribute(LF_SKILL_MERCANTILE), ==,
	                LF_ATTRIBUTE_PERSONALITY);
	g_assert_cmpint(lf_skill_get_governing_attribute(LF_SKILL_MYSTICISM), ==,
	                LF_ATTRIBUTE_WILLPOWER);
	g_assert_cmpint(lf_skill_get_governing_attribute(LF_SKILL_DODGING), ==, LF_ATTRIBUTE_SPEED);
	g_assert_cmpint(lf_skill_get_governing_attribute(LF_SKILL_SWIMMING), ==,
	                LF_ATTRIBUTE_ENDURANCE);
	g_assert_cmpint(lf_skill_get_governing_attribute(LF_SKILL_ORCISH), ==,
	                LF_ATTRIBUTE_INTELLIGENCE);
	g_assert_cmpint(lf_skill_get_governing_attribute(LF_SKILL_ARCHERY), ==, LF_ATTRIBUTE_AGILITY);

	/* the perk table */
	g_assert_cmpint(lf_master_perk_get_kind(LF_SKILL_LONG_BLADE), ==,
	                LF_MASTER_PERK_KIND_WEAPON_DAMAGE);
	g_assert_cmpint(lf_master_perk_get_amount(LF_SKILL_HAND_TO_HAND), ==, 25);
	/* G9: every one of the 35 skills has a master perk now; no skill has none */
	g_assert_cmpint(lf_master_perk_get_kind(LF_SKILL_ORCISH), ==, LF_MASTER_PERK_KIND_PACIFY);
	g_assert_cmpstr(lf_master_perk_get_name(LF_SKILL_ORCISH), ==, "Orc Tongue");
	{
		gint skill;

		for (skill = 0; skill < LF_SKILL_COUNT; skill++) {
			g_assert_cmpint(lf_master_perk_get_kind((LfSkill)skill), !=, LF_MASTER_PERK_KIND_NONE);
			g_assert_cmpint(lf_master_perk_get_amount((LfSkill)skill), >, 0);
			g_assert_nonnull(lf_master_perk_get_name((LfSkill)skill));
		}
	}
	g_assert_cmpint(lf_master_perk_get_kind(LF_SKILL_NONE), ==, LF_MASTER_PERK_KIND_NONE);
	g_assert_null(lf_master_perk_get_name(LF_SKILL_NONE));
	g_assert_null(lf_master_perk_describe(LF_SKILL_NONE));
	{
		g_autofree gchar *line = NULL;

		line = lf_master_perk_describe(LF_SKILL_MERCANTILE);
		g_assert_cmpstr(line, ==, "You buy 10% cheaper and sell 10% dearer.");
	}

	/* remastered leveling and the signature's growth */
	g_assert_cmpint(lf_remastered_level_for_gains(0), ==, 1);
	g_assert_cmpint(lf_remastered_level_for_gains(9), ==, 1);
	g_assert_cmpint(lf_remastered_level_for_gains(10), ==, 2);
	g_assert_cmpint(lf_remastered_level_for_gains(57), ==, 6);
	g_assert_cmpint(lf_remastered_attribute_bonus(2), ==, 0);
	g_assert_cmpint(lf_remastered_attribute_bonus(3), ==, 1);
	g_assert_cmpint(lf_remastered_attribute_bonus(8), ==, 2);
	g_assert_cmpint(lf_remastered_attribute_bonus(40), ==, 3);
	g_assert_cmpint(lf_signature_casts_for_level(1), ==, 10);
	g_assert_cmpint(lf_signature_casts_for_level(4), ==, 40);
	g_assert_cmpint(lf_signature_casts_for_level(5), ==, 0);
	g_assert_cmpint(lf_signature_cost_reduction(1), ==, 0);
	g_assert_cmpint(lf_signature_cost_reduction(5), ==, 20);
	g_assert_cmpint(lf_signature_magnitude_bonus(3), ==, 12);

	/* the specialisations and their tree */
	g_assert_cmpint(lf_specialisation_get_skill(LF_SPECIALISATION_ILLUSION), ==, LF_SKILL_ILLUSION);
	g_assert_cmpint(lf_specialisation_get_skill(LF_SPECIALISATION_NONE), ==, LF_SKILL_NONE);
	g_assert_cmpint(lf_specialisation_from_skill(LF_SKILL_THAUMATURGY), ==,
	                LF_SPECIALISATION_THAUMATURGY);
	g_assert_cmpint(lf_specialisation_from_skill(LF_SKILL_AXE), ==, LF_SPECIALISATION_NONE);
	g_assert_cmpint(lf_arcane_perk_points_for_skill(0), ==, 1);
	g_assert_cmpint(lf_arcane_perk_points_for_skill(49), ==, 2);
	g_assert_cmpint(lf_arcane_perk_points_for_skill(100), ==, 5);
	g_assert_cmpint(lf_arcane_perk_points_for_skill(180), ==, 5);
	g_assert_cmpint(lf_arcane_perk_get_max_rank(LF_ARCANE_PERK_ECONOMY), ==, 2);
	g_assert_cmpint(lf_arcane_perk_get_required_spent(LF_ARCANE_PERK_ARCHMAGE), ==, 4);

	/* the stable nicks */
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_LEVELING_MODE, LF_LEVELING_MODE_REMASTERED), ==,
	                "remastered");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SPECIALISATION, LF_SPECIALISATION_MYSTICISM), ==,
	                "mysticism");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_ARCANE_PERK, LF_ARCANE_PERK_STUDIOUS), ==, "studious");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_FORMULA_SPELL_COST), ==,
	                "formula-spell-cost");
	g_assert_true(lf_formula_hooks_is_formula(LF_HOOK_FORMULA_SPELL_MAGNITUDE));
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_FORMULA_SPELL_COST), ==,
	                LF_HOOK_REDUCTION_TRANSFORM);
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfMastery  *mastery;
	LfPlayer   *player;
	GPtrArray  *messages;
} Fx;

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add(((Fx *)user_data)->messages, g_strdup(text));
}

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
	g_object_set(f->world.config, "debug-seed", 11, "saves-dir", saves, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->mastery = lf_mastery_get_for_session(f->session);
	g_assert_nonnull(f->mastery);
	g_assert_true(lf_mastery_attach(f->session) == f->mastery);
	f->player = lf_session_get_player(f->session);
	g_assert_nonnull(f->player);
	f->messages = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(f->session, "message", G_CALLBACK(on_message), f);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_ptr_array_unref(f->messages);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static LfRandom *
random_of(Fx *f)
{
	return lf_session_get_random(f->session);
}

static gboolean
saw_message(
	Fx          *f,
	const gchar *part
){
	guint i;

	for (i = 0; i < f->messages->len; i++) {
		if (strstr((const gchar *)g_ptr_array_index(f->messages, i), part) != NULL)
			return TRUE;
	}
	return FALSE;
}

/* counts a signal into the gint at @user_data */
static void
count_signal(
	GObject  *object,
	gint      value,
	gpointer  user_data
){
	(void)object;
	(void)value;
	(*(gint *)user_data)++;
}

/* the uses a tally must add for a whole point now (past 100 the ladder) */
static gint
uses_for_point(
	Fx      *f,
	LfSkill  skill
){
	return lf_player_get_skill_uses_needed(f->player, skill);
}

/* =========================================================================
 * The softcap
 * ========================================================================= */

static void
test_softcap_off(
	Fx            *f,
	gconstpointer  data
){
	LfEntity *entity;
	gint i;

	(void)data;
	entity = LF_ENTITY(f->player);
	g_assert_false(lf_player_get_softcap(f->player));

	/* Daggerfall's ceiling: a primary skill at 100 stays there */
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 100);
	for (i = 0; i < 6; i++) {
		lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, 20000);
		lf_player_raise_skills(f->player, random_of(f));
	}
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL), ==, 100);
	g_assert_false(lf_player_can_raise_skill(f->player, LF_SKILL_MEDICAL));

	/* the 95 lock: another primary at 95 rises no further */
	lf_entity_set_skill(entity, LF_SKILL_ETIQUETTE, 95);
	lf_player_tally_skill(f->player, LF_SKILL_ETIQUETTE, 20000);
	lf_player_raise_skills(f->player, random_of(f));
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_ETIQUETTE), ==, 95);
	g_assert_false(lf_player_can_raise_skill(f->player, LF_SKILL_ETIQUETTE));
}

static void
test_softcap_curve(
	Fx            *f,
	gconstpointer  data
){
	LfEntity *entity;
	gint classic;
	gint needed;
	gint total;
	gint gains;

	(void)data;
	entity = LF_ENTITY(f->player);
	g_object_set(f->world.config, "progression-softcap", TRUE, NULL);
	g_assert_true(lf_player_get_softcap(f->player));
	g_assert_true(lf_progression_get_softcap(lf_session_get_progression(f->session)));

	/* the 95 lock is lifted */
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 100);
	lf_entity_set_skill(entity, LF_SKILL_ETIQUETTE, 95);
	g_assert_true(lf_player_can_raise_skill(f->player, LF_SKILL_ETIQUETTE));
	lf_player_tally_skill(f->player, LF_SKILL_ETIQUETTE, uses_for_point(f, LF_SKILL_ETIQUETTE));
	lf_player_raise_skills(f->player, random_of(f));
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_ETIQUETTE), ==, 96);

	/* past 100 a point costs four times the classic threshold */
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 99);
	classic = uses_for_point(f, LF_SKILL_MEDICAL);
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 100);
	needed = uses_for_point(f, LF_SKILL_MEDICAL);
	g_assert_cmpint(needed, >, 3 * classic);
	g_assert_true(lf_player_can_raise_skill(f->player, LF_SKILL_MEDICAL));

	/* half of it banks half a point (average reflexes: no scaling) */
	gains = lf_player_get_skill_gains(f->player);
	lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, needed / 2);
	lf_player_raise_skills(f->player, random_of(f));
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL), ==, 100);
	g_assert_cmpfloat_with_epsilon(lf_player_get_skill_progress(f->player, LF_SKILL_MEDICAL),
	                               (gdouble)(needed / 2) / (gdouble)needed, 1e-9);
	g_assert_cmpint(lf_player_get_skill_uses(f->player, LF_SKILL_MEDICAL), ==, 0);
	/* the rest makes the point; the leftover is re-priced, kept below one */
	lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, needed / 2 + 10);
	lf_player_raise_skills(f->player, random_of(f));
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL), ==, 101);
	g_assert_cmpint(lf_player_get_skill_gains(f->player), ==, gains + 1);
	g_assert_cmpfloat(lf_player_get_skill_progress(f->player, LF_SKILL_MEDICAL), >, 0.0);
	g_assert_cmpfloat(lf_player_get_skill_progress(f->player, LF_SKILL_MEDICAL), <, 0.01);
	/* it reads as the softcap's effective value */
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_MEDICAL), ==, 100);

	/* the gain curve: each tier of the ladder costs about twice the last */
	{
		gint at_110;
		gint at_130;
		gint at_160;

		lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 110);
		at_110 = uses_for_point(f, LF_SKILL_MEDICAL);
		lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 130);
		at_130 = uses_for_point(f, LF_SKILL_MEDICAL);
		lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 160);
		at_160 = uses_for_point(f, LF_SKILL_MEDICAL);
		g_test_message("uses per point: 110 %d, 130 %d, 160 %d", at_110, at_130, at_160);
		g_assert_cmpint(at_130, >, 2 * at_110);
		g_assert_cmpint(at_160, >, 2 * at_130);
	}

	/* a cost above the tally's 20000 is bought over several checks (at
	 * level 10 the classic threshold is higher) */
	lf_entity_set_level(entity, 10);
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 190);
	needed = uses_for_point(f, LF_SKILL_MEDICAL);
	g_assert_cmpint(needed, >, 20000);
	total = 0;
	while (lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL) == 190 && total < 40 * needed) {
		lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, 20000);
		lf_player_raise_skills(f->player, random_of(f));
		total += 20000;
	}
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL), ==, 191);
	g_assert_cmpint(total, >=, needed);
	g_assert_cmpint(total, <, needed + 20000);

	/* the hard cap */
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 199);
	while (lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL) < 200) {
		lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, 20000);
		lf_player_raise_skills(f->player, random_of(f));
	}
	g_assert_false(lf_player_can_raise_skill(f->player, LF_SKILL_MEDICAL));
	g_assert_cmpfloat(lf_player_get_skill_progress(f->player, LF_SKILL_MEDICAL), ==, 0.0);
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 260);
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL), ==, LF_SKILL_HARD_CAP);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_MEDICAL), ==, 140);

	/* a miscellaneous skill stops at 100 */
	lf_entity_set_skill(entity, LF_SKILL_AXE, 100);
	g_assert_false(lf_player_can_raise_skill(f->player, LF_SKILL_AXE));
	lf_player_tally_skill(f->player, LF_SKILL_AXE, 20000);
	lf_player_raise_skills(f->player, random_of(f));
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_AXE), ==, 100);

	/* the tracker's row */
	{
		g_autoptr(LfSkillProgress) row = NULL;

		lf_entity_set_skill(entity, LF_SKILL_ETIQUETTE, 151);
		row = lf_skill_progress_new(f->player, LF_SKILL_ETIQUETTE);
		g_assert_cmpint(row->base, ==, 151);
		g_assert_cmpint(row->value, ==, 117);
		g_assert_true(row->past_cap);
		g_assert_cmpstr(row->title, ==, "Master");
		g_assert_false(row->maxed);
	}

	/* off again: no more climbing, the values stay */
	g_object_set(f->world.config, "progression-softcap", FALSE, NULL);
	g_assert_false(lf_player_get_softcap(f->player));
	g_assert_false(lf_player_can_raise_skill(f->player, LF_SKILL_ETIQUETTE));
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_ETIQUETTE), ==, 151);
}

/* =========================================================================
 * Master perks
 * ========================================================================= */

/* one formula event, as the formula would emit it; returns "value" */
static gdouble
run_formula(
	LfHookPoint  point,
	gdouble      value,
	const gchar *first_key,
	...)
{
	LfHookEvent *event;
	const gchar *key;
	va_list args;

	event = lf_formula_hooks_begin(point);
	if (event == NULL)
		return value;
	va_start(args, first_key);
	for (key = first_key; key != NULL; key = va_arg(args, const gchar *)) {
		const gchar *type;

		type = va_arg(args, const gchar *);
		if (g_strcmp0(type, "b") == 0)
			lf_hook_event_set_boolean(event, key, va_arg(args, gboolean));
		else if (g_strcmp0(type, "i") == 0)
			lf_hook_event_set_int(event, key, va_arg(args, gint));
		else if (g_strcmp0(type, "d") == 0)
			lf_hook_event_set_double(event, key, va_arg(args, gdouble));
		else if (g_strcmp0(type, "s") == 0)
			lf_hook_event_set_string(event, key, va_arg(args, const gchar *));
		else
			lf_hook_event_set_object(event, key, va_arg(args, gpointer));
	}
	va_end(args);
	if (point == LF_HOOK_FORMULA_MOVE_SPEED)
		return lf_formula_hooks_finish_double(event, value);
	return (gdouble)lf_formula_hooks_finish_int(event, (gint)value);
}

static void
test_master_perks(
	Fx            *f,
	gconstpointer  data
){
	LfHookBus *hooks;
	LfEntity *entity;
	guint before;
	gint announced;

	(void)data;
	entity = LF_ENTITY(f->player);
	hooks = lf_session_get_hooks(f->session);

	/* off: no handler of ours on the formulas */
	before = lf_hook_bus_get_handler_count(hooks, LF_HOOK_FORMULA_LOCKPICK);
	lf_entity_set_skill(entity, LF_SKILL_LOCKPICKING, 100);
	g_assert_false(lf_mastery_is_master(f->mastery, LF_SKILL_LOCKPICKING));
	g_object_set(f->world.config, "progression-master-perks", TRUE, NULL);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(hooks, LF_HOOK_FORMULA_LOCKPICK), ==, before + 1);
	g_assert_true(lf_mastery_is_master(f->mastery, LF_SKILL_LOCKPICKING));
	g_assert_cmpuint(lf_mastery_get_master_count(f->mastery), ==, 1);

	/* locks */
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_LOCKPICK, 40.0, "interior", "b", TRUE, NULL),
	                  ==, 55.0);

	/* hits: the player's land more (Critical Strike), the foes' less (Dodging) */
	lf_entity_set_skill(entity, LF_SKILL_CRITICAL_STRIKE, 100);
	lf_entity_set_skill(entity, LF_SKILL_DODGING, 100);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_TO_HIT, 60.0, "player", "b", TRUE, NULL), ==,
	                  65.0);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_TO_HIT, 60.0, "player", "b", FALSE, "target",
	                              "o", f->player, NULL), ==, 55.0);

	/* blows: bare hands 25 % harder, only the player's hits */
	lf_entity_set_skill(entity, LF_SKILL_HAND_TO_HAND, 100);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_ATTACK_DAMAGE, 20.0, "player", "b", TRUE, "hit",
	                              "b", TRUE, "weapon-template", "i", -1, NULL), ==, 25.0);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_ATTACK_DAMAGE, 20.0, "player", "b", FALSE, "hit",
	                              "b", TRUE, "weapon-template", "i", -1, NULL), ==, 20.0);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_ATTACK_DAMAGE, 20.0, "player", "b", TRUE, "hit",
	                              "b", FALSE, "weapon-template", "i", -1, NULL), ==, 20.0);

	/* prices */
	lf_entity_set_skill(entity, LF_SKILL_MERCANTILE, 100);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_PRICE, 200.0, "selling", "b", TRUE, NULL), ==,
	                  220.0);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_PRICE, 200.0, "selling", "b", FALSE, NULL), ==,
	                  180.0);

	/* running and swimming, falls */
	lf_entity_set_skill(entity, LF_SKILL_RUNNING, 100);
	lf_entity_set_skill(entity, LF_SKILL_SWIMMING, 100);
	lf_entity_set_skill(entity, LF_SKILL_JUMPING, 100);
	g_assert_cmpfloat_with_epsilon(run_formula(LF_HOOK_FORMULA_MOVE_SPEED, 10.0, "running", "b",
	                                           TRUE, NULL), 11.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(run_formula(LF_HOOK_FORMULA_MOVE_SPEED, 10.0, "swimming", "b",
	                                           TRUE, NULL), 12.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(run_formula(LF_HOOK_FORMULA_MOVE_SPEED, 10.0, NULL), 10.0, 1e-9);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_FALL_DAMAGE, 30.0, NULL), ==, 15.0);

	/* a school's perk: its spells cost 15 % less (scaled by its share) */
	lf_entity_set_skill(entity, LF_SKILL_DESTRUCTION, 100);
	g_assert_cmpint(lf_mastery_get_cost_reduction(f->mastery, LF_SKILL_DESTRUCTION, 1.0, NULL), ==,
	                15);
	g_assert_cmpint(lf_mastery_get_cost_reduction(f->mastery, LF_SKILL_RESTORATION, 1.0, NULL), ==,
	                0);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SPELL_COST, 100.0, "player", "b", TRUE, "school",
	                              "s", "destruction", "share", "d", 0.5, NULL), ==, 92.0);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SPELL_COST, 100.0, "player", "b", FALSE, "school",
	                              "s", "destruction", "share", "d", 1.0, NULL), ==, 100.0);

	/* below 100 nothing */
	lf_entity_set_skill(entity, LF_SKILL_LOCKPICKING, 99);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_LOCKPICK, 40.0, NULL), ==, 40.0);

	/* reaching 100 at a skill check announces the perk, once */
	announced = 0;
	g_signal_connect(f->mastery, "master-perk", G_CALLBACK(count_signal), &announced);
	lf_entity_set_skill(entity, LF_SKILL_LOCKPICKING, 99);
	lf_player_tally_skill(f->player, LF_SKILL_LOCKPICKING, uses_for_point(f, LF_SKILL_LOCKPICKING));
	lf_player_raise_skills(f->player, random_of(f));
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_LOCKPICKING), ==, 100);
	g_assert_true(saw_message(f, "You have mastered Lockpicking: Master Key."));
	g_assert_cmpint(announced, ==, 1);
	g_ptr_array_set_size(f->messages, 0);
	lf_entity_set_skill(entity, LF_SKILL_LOCKPICKING, 99);
	lf_player_tally_skill(f->player, LF_SKILL_LOCKPICKING, uses_for_point(f, LF_SKILL_LOCKPICKING));
	lf_player_raise_skills(f->player, random_of(f));
	g_assert_false(saw_message(f, "You have mastered"));
	g_assert_cmpint(announced, ==, 1);

	/* the description lists the working perks */
	{
		g_autofree gchar *text = NULL;

		text = lf_mastery_describe(f->mastery);
		g_assert_nonnull(strstr(text, "Master Key"));
		g_assert_nonnull(strstr(text, "Iron Fist"));
	}

	/* off again: the handlers leave */
	g_object_set(f->world.config, "progression-master-perks", FALSE, NULL);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(hooks, LF_HOOK_FORMULA_LOCKPICK), ==, before);
	g_assert_false(lf_mastery_is_master(f->mastery, LF_SKILL_LOCKPICKING));
}

/* G9: the sixteen perks of the remaining skills */
static void
test_master_perks_rest(
	Fx            *f,
	gconstpointer  data
){
	LfEntity *entity;

	(void)data;
	entity = LF_ENTITY(f->player);
	g_object_set(f->world.config, "progression-master-perks", TRUE, NULL);

	/* below 100 nothing */
	g_assert_cmpint(lf_mastery_get_perk_bonus(f->mastery, LF_SKILL_MEDICAL), ==, 0);

	/* the places that roll them ask */
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 100);
	lf_entity_set_skill(entity, LF_SKILL_PICKPOCKET, 100);
	lf_entity_set_skill(entity, LF_SKILL_ORCISH, 100);
	lf_entity_set_skill(entity, LF_SKILL_STREETWISE, 100);
	g_assert_cmpint(lf_mastery_get_perk_bonus(f->mastery, LF_SKILL_MEDICAL), ==, 25);
	g_assert_cmpint(lf_mastery_get_perk_bonus(f->mastery, LF_SKILL_PICKPOCKET), ==, 10);
	g_assert_cmpint(lf_mastery_get_perk_bonus(f->mastery, LF_SKILL_ORCISH), ==, 15);
	g_assert_cmpint(lf_mastery_get_perk_bonus(f->mastery, LF_SKILL_STREETWISE), ==, 15);
	g_assert_cmpint(lf_mastery_get_perk_bonus(f->mastery, LF_SKILL_GIANTISH), ==, 0);

	/* climbing checks, sneaking, backstabs: through their formulas */
	lf_entity_set_skill(entity, LF_SKILL_CLIMBING, 100);
	lf_entity_set_skill(entity, LF_SKILL_STEALTH, 100);
	lf_entity_set_skill(entity, LF_SKILL_BACKSTABBING, 100);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_CLIMB, 50.0, NULL), ==, 65.0);
	g_assert_cmpfloat_with_epsilon(run_formula(LF_HOOK_FORMULA_MOVE_SPEED, 10.0, "sneaking", "b", TRUE, NULL),
	                               12.5, 1e-9);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_ATTACK_DAMAGE, 20.0, "player", "b", TRUE, "hit", "b", TRUE,
	                              "backstab", "b", TRUE, "weapon-template", "i", -1, NULL), ==, 25.0);
	/* a blow that is no backstab keeps its damage (bare hands are not mastered) */
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_ATTACK_DAMAGE, 20.0, "player", "b", TRUE, "hit", "b", TRUE,
	                              "backstab", "b", FALSE, "weapon-template", "i", -1, NULL), ==, 20.0);

	/* the perk switched off: nothing is asked of it */
	g_object_set(f->world.config, "progression-master-perks", FALSE, NULL);
	g_assert_cmpint(lf_mastery_get_perk_bonus(f->mastery, LF_SKILL_MEDICAL), ==, 0);
}

/* G9: the softcap title is told, and offered to the character sheet */
static void
test_titles(
	Fx            *f,
	gconstpointer  data
){
	LfEntity *entity;
	LfSkill skill;

	(void)data;
	entity = LF_ENTITY(f->player);
	g_object_set(f->world.config, "progression-softcap", TRUE, NULL);
	g_assert_null(lf_mastery_get_best_title(f->mastery, NULL));
	lf_entity_set_skill(entity, LF_SKILL_LONG_BLADE, 130);
	lf_entity_set_skill(entity, LF_SKILL_AXE, 126);
	g_assert_cmpstr(lf_mastery_get_best_title(f->mastery, &skill), ==, "Expert");
	g_assert_cmpint(skill, ==, LF_SKILL_LONG_BLADE);
	lf_entity_set_skill(entity, LF_SKILL_AXE, 152);
	g_assert_cmpstr(lf_mastery_get_best_title(f->mastery, &skill), ==, "Master");
	g_assert_cmpint(skill, ==, LF_SKILL_AXE);
	g_assert_cmpint(lf_mastery_get_best_base(f->mastery), ==, 152);

	/* crossing a milestone says so on the message line, once */
	g_ptr_array_set_size(f->messages, 0);
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_SKILL_RAISED);
		lf_hook_event_set_string(event, "skill", "long-blade");
		lf_hook_event_set_int(event, "value", 150);
		lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	}
	g_assert_true(saw_message(f, "has reached Master"));
	g_ptr_array_set_size(f->messages, 0);
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_SKILL_RAISED);
		lf_hook_event_set_string(event, "skill", "long-blade");
		lf_hook_event_set_int(event, "value", 151);
		lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	}
	g_assert_false(saw_message(f, "has reached"));

	/* the softcap off: no title */
	g_object_set(f->world.config, "progression-softcap", FALSE, NULL);
	g_assert_null(lf_mastery_get_best_title(f->mastery, NULL));
}

/* G9: the real-use law: past 100 a fighting skill learns only from fights against foes worth it */
static void
test_real_use(
	Fx            *f,
	gconstpointer  data
){
	LfEntity *entity;
	LfEntity *rat;
	gfloat feet[3];

	(void)data;
	entity = LF_ENTITY(f->player);
	g_assert_cmpint(lf_mastery_real_use_level(100), ==, 4);
	g_assert_cmpint(lf_mastery_real_use_level(150), ==, 14);
	g_assert_cmpint(lf_mastery_real_use_level(200), ==, 24);
	g_assert_cmpint(lf_mastery_real_use_level(60), ==, 4);

	/* off: a use counts as ever */
	g_object_set(f->world.config, "progression-softcap", TRUE, NULL);
	lf_entity_set_skill(entity, LF_SKILL_LONG_BLADE, 120);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SKILL_GAIN, 3.0, "skill", "s", "long-blade", NULL), ==, 3.0);

	/* on, no fight lately: nothing is learned past 100, below 100 as ever, and
	 * a skill no fight teaches is never held back */
	g_object_set(f->world.config, "progression-real-use", TRUE, NULL);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SKILL_GAIN, 3.0, "skill", "s", "long-blade", NULL), ==, 0.0);
	lf_entity_set_skill(entity, LF_SKILL_AXE, 80);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SKILL_GAIN, 3.0, "skill", "s", "axe", NULL), ==, 3.0);
	lf_entity_set_skill(entity, LF_SKILL_LOCKPICKING, 130);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SKILL_GAIN, 3.0, "skill", "s", "lockpicking", NULL), ==, 3.0);

	/* a fight against a rat (level 1) is not worth it at 120 (needs level 8) */
	lf_entity_get_position(entity, feet);
	rat = LF_ENTITY(lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, NULL));
	g_assert_nonnull(rat);
	lf_entity_set_max_health(rat, 1000);
	lf_entity_set_health(rat, 1000);
	lf_entity_set_level(rat, 3);
	lf_entity_damage(rat, 2, LF_DAMAGE_SOURCE_MELEE, entity);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SKILL_GAIN, 3.0, "skill", "s", "long-blade", NULL), ==, 0.0);

	/* a level-9 foe is: the use counts */
	lf_entity_set_level(rat, 9);
	lf_entity_damage(rat, 2, LF_DAMAGE_SOURCE_MELEE, entity);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SKILL_GAIN, 3.0, "skill", "s", "long-blade", NULL), ==, 3.0);
}

/* =========================================================================
 * The remastered leveling
 * ========================================================================= */

/* raises @skill by one point at a skill check */
static void
raise_once(
	Fx      *f,
	LfSkill  skill
){
	gint before;

	before = lf_entity_get_base_skill(LF_ENTITY(f->player), skill);
	lf_player_tally_skill(f->player, skill, uses_for_point(f, skill));
	lf_progression_check_skills(lf_session_get_progression(f->session), random_of(f));
	g_assert_cmpint(lf_entity_get_base_skill(LF_ENTITY(f->player), skill), ==, before + 1);
}

static void
test_remastered(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gint deltas[LF_ATTRIBUTE_COUNT] = { 0 };
	LfProgression *progression;
	LfEntity *entity;
	gint strength;
	gint willpower;
	gint agility;
	gint i;

	(void)data;
	entity = LF_ENTITY(f->player);
	progression = lf_session_get_progression(f->session);
	g_assert_cmpint(lf_mastery_get_leveling(f->mastery), ==, LF_LEVELING_MODE_CLASSIC);
	lf_mastery_set_leveling(f->mastery, LF_LEVELING_MODE_REMASTERED);
	g_assert_cmpint(lf_player_get_leveling(f->player), ==, LF_LEVELING_MODE_REMASTERED);
	g_assert_cmpint(lf_progression_get_leveling(progression), ==, LF_LEVELING_MODE_REMASTERED);
	g_assert_cmpint(lf_entity_get_level(entity), ==, 1);
	g_assert_cmpint(lf_player_get_skill_gains(f->player), ==, 0);

	/* nine points of miscellaneous skills: still level 1 (the classic
	 * sum would not move either way) */
	lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_STRENGTH, 40);
	lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_WILLPOWER, 40);
	lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_AGILITY, 40);
	for (i = 0; i < 7; i++)
		raise_once(f, LF_SKILL_AXE);              /* Strength */
	raise_once(f, LF_SKILL_DESTRUCTION);          /* Willpower */
	raise_once(f, LF_SKILL_DESTRUCTION);
	g_assert_cmpint(lf_entity_get_level(entity), ==, 1);
	g_assert_cmpint(lf_player_get_skill_gains(f->player), ==, 9);
	g_assert_cmpint(lf_player_get_attribute_gains(f->player, LF_ATTRIBUTE_STRENGTH), ==, 7);
	{
		LfLevelProgress level;

		lf_level_progress_get(f->player, &level);
		g_assert_cmpint(level.sum, ==, 9);
		g_assert_cmpint(level.next_sum, ==, 10);
		g_assert_cmpfloat_with_epsilon(level.fraction, 0.9, 1e-9);
	}

	/* the tenth: level 2, the bonuses at once, 12 points to spend */
	raise_once(f, LF_SKILL_ARCHERY);              /* Agility */
	g_assert_cmpint(lf_entity_get_level(entity), ==, 2);
	strength = lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_STRENGTH);
	willpower = lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_WILLPOWER);
	agility = lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_AGILITY);
	g_assert_cmpint(strength, ==, 42);            /* 7 points: +2 */
	g_assert_cmpint(willpower, ==, 40);           /* 2 points: none */
	g_assert_cmpint(agility, ==, 40);
	g_assert_cmpint(lf_player_get_attribute_gains(f->player, LF_ATTRIBUTE_STRENGTH), ==, 0);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, LF_REMASTERED_LEVEL_POINTS);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_assert_cmpint(lf_progression_get_attribute_allowance(progression, (LfAttribute)i), ==,
		                LF_REMASTERED_MAX_PER_ATTRIBUTE);

	/* at most five to one attribute */
	deltas[LF_ATTRIBUTE_WILLPOWER] = 6;
	g_assert_false(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_WILLPOWER), ==, 40);
	deltas[LF_ATTRIBUTE_WILLPOWER] = 5;
	deltas[LF_ATTRIBUTE_AGILITY] = 3;
	g_assert_true(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_WILLPOWER), ==, 45);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 4);
	g_assert_cmpint(lf_progression_get_attribute_allowance(progression, LF_ATTRIBUTE_WILLPOWER), ==,
	                0);
	memset(deltas, 0, sizeof(deltas));
	deltas[LF_ATTRIBUTE_WILLPOWER] = 1;
	g_assert_false(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	memset(deltas, 0, sizeof(deltas));
	deltas[LF_ATTRIBUTE_LUCK] = 4;
	g_assert_true(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 0);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_assert_cmpint(lf_progression_get_attribute_allowance(progression, (LfAttribute)i), ==,
		                0);

	/* the save section keeps the mode and a pending allowance */
	for (i = 0; i < 10; i++)
		raise_once(f, LF_SKILL_AXE);
	g_assert_cmpint(lf_entity_get_level(entity), ==, 3);
	g_assert_cmpint(lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_STRENGTH), ==, 45);
	{
		g_autoptr(GVariant) state = NULL;

		state = lf_mastery_save_state(f->mastery);
		lf_mastery_set_leveling(f->mastery, LF_LEVELING_MODE_CLASSIC);
		g_assert_cmpint(lf_progression_get_attribute_allowance(progression, LF_ATTRIBUTE_SPEED), ==,
		                lf_progression_get_bonus_points(progression));
		g_assert_true(lf_mastery_restore_state(f->mastery, state, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_mastery_get_leveling(f->mastery), ==, LF_LEVELING_MODE_REMASTERED);
		g_assert_cmpint(lf_progression_get_attribute_allowance(progression, LF_ATTRIBUTE_SPEED), ==,
		                LF_REMASTERED_MAX_PER_ATTRIBUTE);
	}
}

/* =========================================================================
 * Specialisations
 * ========================================================================= */

/* a destruction spell (Damage-Health 10 .. 20) on touch */
static LfEffectBundleSettings *
fire_touch(const gchar *name)
{
	LfEffectBundleSettings *spell;
	LfEffectSettings s;

	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_TOUCH,
	                                      LF_EFFECT_ELEMENT_FIRE);
	lf_effect_bundle_settings_set_name(spell, name);
	lf_effect_settings_init_default(&s);
	lf_effect_settings_set_magnitude(&s, 10, 20, 2, 4, 1);
	lf_effect_bundle_settings_add_effect(spell, LF_EFFECT_KEY_DAMAGE_HEALTH, &s);
	return spell;
}

/* a restoration spell (Heal-Health) on the caster */
static LfEffectBundleSettings *
self_heal(const gchar *name)
{
	LfEffectBundleSettings *spell;
	LfEffectSettings s;

	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                      LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(spell, name);
	lf_effect_settings_init_default(&s);
	lf_effect_settings_set_magnitude(&s, 5, 10, 1, 2, 1);
	lf_effect_bundle_settings_add_effect(spell, LF_EFFECT_KEY_HEAL_HEALTH, &s);
	return spell;
}

/* the player's spell points for @spell */
static gint
cost_of(
	Fx                     *f,
	LfEffectBundleSettings *spell
){
	gint points;

	lf_magic_total_costs(lf_effect_manager_get_registry(lf_entity_get_effects(LF_ENTITY(f->player))),
	                     spell, LF_ENTITY(f->player), NULL, &points);
	return points;
}

static void
test_specialisation(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfEffectBundleSettings) fire = NULL;
	g_autoptr(LfEffectBundleSettings) heal = NULL;
	g_autoptr(GError) error = NULL;
	LfEntity *entity;
	gint fire_cost;
	gint heal_cost;
	gint uses;

	(void)data;
	entity = LF_ENTITY(f->player);
	lf_entity_set_skill(entity, LF_SKILL_DESTRUCTION, 50);
	lf_entity_set_skill(entity, LF_SKILL_RESTORATION, 50);
	fire = fire_touch("Test Flame");
	heal = self_heal("Test Mend");
	fire_cost = cost_of(f, fire);
	heal_cost = cost_of(f, heal);
	g_assert_cmpint(fire_cost, >, 20);

	/* off: refused, nothing changes */
	g_assert_false(lf_mastery_specialise(f->mastery, LF_SPECIALISATION_DESTRUCTION, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_cmpint(lf_mastery_get_specialisation(f->mastery), ==, LF_SPECIALISATION_NONE);
	g_assert_cmpint(lf_mastery_get_perk_points(f->mastery), ==, 0);

	g_object_set(f->world.config, "progression-specialisations", TRUE, NULL);
	g_assert_false(lf_mastery_specialise(f->mastery, LF_SPECIALISATION_NONE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_ECONOMY, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_mastery_specialise(f->mastery, LF_SPECIALISATION_DESTRUCTION, &error));
	g_assert_no_error(error);
	g_assert_false(lf_mastery_specialise(f->mastery, LF_SPECIALISATION_ILLUSION, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the school costs 10 % less, other schools as before */
	g_assert_cmpint(cost_of(f, fire), ==, (gint)floor(fire_cost * 0.9 + 0.5));
	g_assert_cmpint(cost_of(f, heal), ==, heal_cost);
	g_assert_cmpint(lf_mastery_get_magnitude_bonus(f->mastery, LF_SKILL_DESTRUCTION, NULL), ==, 10);
	g_assert_cmpint(lf_mastery_get_magnitude_bonus(f->mastery, LF_SKILL_RESTORATION, NULL), ==, 0);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SPELL_MAGNITUDE, 20.0, "player", "b", TRUE,
	                              "school", "s", "destruction", NULL), ==, 22.0);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SPELL_MAGNITUDE, 20.0, "player", "b", FALSE,
	                              "school", "s", "destruction", NULL), ==, 20.0);

	/* the tree: 3 points at 50 */
	g_assert_cmpint(lf_mastery_get_perk_points(f->mastery), ==, 3);
	g_assert_false(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_STUDIOUS, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_ECONOMY, &error));
	g_assert_true(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_ECONOMY, &error));
	g_assert_no_error(error);
	g_assert_false(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_ECONOMY, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_STUDIOUS, &error));
	g_assert_no_error(error);
	g_assert_false(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_POTENCY, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_mastery_get_perk_rank(f->mastery, LF_ARCANE_PERK_ECONOMY), ==, 2);
	g_assert_cmpint(lf_mastery_get_cost_reduction(f->mastery, LF_SKILL_DESTRUCTION, 1.0, NULL), ==,
	                20);

	/* studious: the school's uses count twice */
	uses = lf_player_get_skill_uses(f->player, LF_SKILL_DESTRUCTION);
	lf_player_tally_skill(f->player, LF_SKILL_DESTRUCTION, 3);
	g_assert_cmpint(lf_player_get_skill_uses(f->player, LF_SKILL_DESTRUCTION), ==, uses + 6);
	uses = lf_player_get_skill_uses(f->player, LF_SKILL_RESTORATION);
	lf_player_tally_skill(f->player, LF_SKILL_RESTORATION, 3);
	g_assert_cmpint(lf_player_get_skill_uses(f->player, LF_SKILL_RESTORATION), ==, uses + 3);

	/* the school at 100: five points; archmage after four spent */
	lf_entity_set_skill(entity, LF_SKILL_DESTRUCTION, 100);
	g_assert_cmpint(lf_mastery_get_perk_points(f->mastery), ==, 5);
	g_assert_false(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_ARCHMAGE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_POTENCY, &error));
	g_assert_true(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_ARCHMAGE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_mastery_get_perk_points_spent(f->mastery), ==, 5);
	g_assert_cmpint(lf_mastery_get_magnitude_bonus(f->mastery, LF_SKILL_DESTRUCTION, NULL), ==, 25);
	g_assert_cmpint(lf_mastery_get_cost_reduction(f->mastery, LF_SKILL_DESTRUCTION, 1.0, NULL), ==,
	                30);
	/* with the master perk on top, and the cap */
	g_object_set(f->world.config, "progression-master-perks", TRUE, NULL);
	g_assert_cmpint(lf_mastery_get_cost_reduction(f->mastery, LF_SKILL_DESTRUCTION, 1.0, NULL), ==,
	                45);
	g_assert_cmpint(cost_of(f, fire), <, fire_cost * 6 / 10 + 1);

	/* off again: the bonuses stop, the choice is kept */
	g_object_set(f->world.config, "progression-specialisations", FALSE,
	             "progression-master-perks", FALSE, NULL);
	g_assert_cmpint(lf_mastery_get_specialisation(f->mastery), ==, LF_SPECIALISATION_NONE);
	lf_entity_set_skill(entity, LF_SKILL_DESTRUCTION, 50);
	g_assert_cmpint(cost_of(f, fire), ==, fire_cost);
	g_object_set(f->world.config, "progression-specialisations", TRUE, NULL);
	g_assert_cmpint(lf_mastery_get_specialisation(f->mastery), ==, LF_SPECIALISATION_DESTRUCTION);
}

/* =========================================================================
 * Signature spells
 * ========================================================================= */

static void
test_signature(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfEffectBundleSettings) fire = NULL;
	g_autoptr(LfEffectBundleSettings) heal = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellbook *book;
	LfEntity *entity;
	gint fire_cost;
	gint levels;
	gint i;

	(void)data;
	entity = LF_ENTITY(f->player);
	lf_entity_set_skill(entity, LF_SKILL_DESTRUCTION, 50);
	fire = fire_touch("Ember Kiss");
	heal = self_heal("Quiet Mend");
	book = lf_entity_get_spellbook(entity);
	lf_spellbook_add_spell(book, fire);
	lf_spellbook_add_spell(book, heal);
	fire_cost = cost_of(f, fire);

	/* off: refused */
	g_assert_false(lf_mastery_set_signature(f->mastery, "Ember Kiss", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);

	g_object_set(f->world.config, "progression-signature-spells", TRUE, NULL);
	g_assert_false(lf_mastery_set_signature(f->mastery, "Nothing Known", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_mastery_get_signature(f->mastery));
	g_assert_true(lf_mastery_set_signature(f->mastery, "ember kiss", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, 1);
	g_assert_cmpint(cost_of(f, fire), ==, fire_cost);

	/* growth: 10, 20, 30 and 40 casts */
	levels = 0;
	for (i = 0; i < 9; i++)
		g_assert_false(lf_mastery_note_cast(f->mastery, fire));
	g_assert_false(lf_mastery_note_cast(f->mastery, heal));
	g_assert_cmpint(lf_mastery_get_signature_casts(f->mastery), ==, 9);
	g_assert_true(lf_mastery_note_cast(f->mastery, fire));
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, 2);
	g_assert_cmpint(lf_mastery_get_signature_casts(f->mastery), ==, 0);
	g_assert_true(saw_message(f, "Ember Kiss grows to level 2"));
	g_assert_cmpint(cost_of(f, fire), ==, (gint)floor(fire_cost * 0.95 + 0.5));

	/* below the rider level the spell is as it was */
	{
		g_autoptr(LfEffectBundleSettings) same = NULL;

		same = lf_mastery_decorate_spell(f->mastery, fire);
		g_assert_true(same == fire);
	}
	for (i = 0; i < 20 + 30; i++)
		if (lf_mastery_note_cast(f->mastery, fire))
			levels++;
	g_assert_cmpint(levels, ==, 2);
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, 4);

	/* level 4: an extra effect, a harmful spell drains fatigue, a helpful one heals it */
	{
		g_autoptr(LfEffectBundleSettings) rider = NULL;
		const LfEffectEntry *entry;

		rider = lf_mastery_decorate_spell(f->mastery, fire);
		g_assert_true(rider != fire);
		g_assert_cmpuint(lf_effect_bundle_settings_get_effect_count(rider), ==, 2);
		g_assert_cmpuint(lf_effect_bundle_settings_get_effect_count(fire), ==, 1);
		entry = lf_effect_bundle_settings_get_effect(rider, 1);
		g_assert_cmpstr(entry->key, ==, "Damage-Fatigue");
		g_assert_cmpint(entry->settings.magnitude_base_max, ==, 5);
		/* the rider costs nothing */
		g_assert_cmpint(cost_of(f, fire), ==, (gint)floor(fire_cost * 0.85 + 0.5));
	}
	g_assert_true(lf_mastery_set_signature(f->mastery, "Quiet Mend", &error));
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, 1);
	g_assert_true(lf_mastery_set_signature(f->mastery, "Ember Kiss", &error));
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, 1);

	/* a paid cast in the session counts */
	{
		LfEffectManager *effects;

		effects = lf_entity_get_effects(entity);
		lf_entity_set_magicka(entity, lf_entity_get_max_magicka(entity));
		g_assert_true(lf_effect_manager_set_ready_spell(effects, heal, FALSE, &error));
		g_assert_no_error(error);
		g_assert_true(lf_mastery_set_signature(f->mastery, "Quiet Mend", &error));
		g_assert_true(lf_effect_manager_cast_ready_spell(effects, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_mastery_get_signature_casts(f->mastery), ==, 1);
	}

	/* the magnitude bonus at level 5: 24 % */
	g_assert_true(lf_mastery_set_signature(f->mastery, "Ember Kiss", &error));
	for (i = 0; i < 100; i++)
		lf_mastery_note_cast(f->mastery, fire);
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, LF_SIGNATURE_MAX_LEVEL);
	g_assert_cmpint(lf_mastery_get_magnitude_bonus(f->mastery, LF_SKILL_ILLUSION, "Ember Kiss"), ==,
	                24);
	g_assert_cmpfloat(run_formula(LF_HOOK_FORMULA_SPELL_MAGNITUDE, 50.0, "player", "b", TRUE,
	                              "school", "s", "destruction", "spell", "s", "Ember Kiss", NULL),
	                  ==, 62.0);
	{
		g_autoptr(LfEffectBundleSettings) rider = NULL;

		rider = lf_mastery_decorate_spell(f->mastery, fire);
		g_assert_cmpint(lf_effect_bundle_settings_get_effect(rider, 1)->settings.magnitude_base_max,
		                ==, 10);
	}

	/* given up */
	g_assert_true(lf_mastery_set_signature(f->mastery, "", &error));
	g_assert_null(lf_mastery_get_signature(f->mastery));
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, 0);
}

/* =========================================================================
 * Save state
 * ========================================================================= */

/* @state with @key replaced by @value (floating, consumed) */
static GVariant *
with_key(
	GVariant    *state,
	const gchar *key,
	GVariant    *value
){
	GVariantDict dict;

	g_variant_dict_init(&dict, state);
	g_variant_dict_insert_value(&dict, key, value);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static void
expect_refused(
	Fx       *f,
	GVariant *state
){
	g_autoptr(GVariant) owned = state;
	g_autoptr(GError) error = NULL;

	g_assert_false(lf_mastery_restore_state(f->mastery, owned, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_save_state(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfEffectBundleSettings) fire = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	LfSaveGame *save;
	LfEntity *entity;
	gint i;

	(void)data;
	entity = LF_ENTITY(f->player);
	g_object_set(f->world.config, "progression-softcap", TRUE, "progression-specialisations", TRUE,
	             "progression-signature-spells", TRUE, "progression-master-perks", TRUE, NULL);
	fire = fire_touch("Ember Kiss");
	lf_spellbook_add_spell(lf_entity_get_spellbook(entity), fire);
	lf_mastery_set_leveling(f->mastery, LF_LEVELING_MODE_REMASTERED);
	g_assert_true(lf_mastery_specialise(f->mastery, LF_SPECIALISATION_DESTRUCTION, &error));
	g_assert_true(lf_mastery_buy_perk(f->mastery, LF_ARCANE_PERK_POTENCY, &error));
	g_assert_true(lf_mastery_set_signature(f->mastery, "Ember Kiss", &error));
	g_assert_no_error(error);
	for (i = 0; i < 13; i++)
		lf_mastery_note_cast(f->mastery, fire);
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 99);
	lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, uses_for_point(f, LF_SKILL_MEDICAL));
	lf_progression_check_skills(lf_session_get_progression(f->session), random_of(f));
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL), ==, 100);
	/* past 100 with something banked */
	lf_player_tally_skill(f->player, LF_SKILL_MEDICAL, uses_for_point(f, LF_SKILL_MEDICAL) / 3);
	lf_progression_check_skills(lf_session_get_progression(f->session), random_of(f));

	/* the section's state, and back */
	state = lf_mastery_save_state(f->mastery);
	{
		g_autofree gchar *text = NULL;

		text = g_variant_print(state, FALSE);
		g_assert_nonnull(strstr(text, "'leveling': <'remastered'>"));
		g_assert_nonnull(strstr(text, "'specialisation': <'destruction'>"));
		g_assert_nonnull(strstr(text, "'signature': <'Ember Kiss'>"));
		g_assert_nonnull(strstr(text, "'signature-level': <2>"));
		g_assert_nonnull(strstr(text, "'signature-casts': <3>"));
		/* Medical reached 100 and has a master perk since G9 (Field Surgeon): announced */
		g_assert_nonnull(strstr(text, "'announced': <['medical']>"));
	}
	lf_mastery_reset(f->mastery);
	g_assert_cmpint(lf_mastery_get_specialisation(f->mastery), ==, LF_SPECIALISATION_NONE);
	g_assert_true(lf_mastery_restore_state(f->mastery, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_mastery_get_leveling(f->mastery), ==, LF_LEVELING_MODE_REMASTERED);
	g_assert_cmpint(lf_mastery_get_specialisation(f->mastery), ==, LF_SPECIALISATION_DESTRUCTION);
	g_assert_cmpint(lf_mastery_get_perk_rank(f->mastery, LF_ARCANE_PERK_POTENCY), ==, 1);
	g_assert_cmpstr(lf_mastery_get_signature(f->mastery), ==, "Ember Kiss");
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, 2);
	g_assert_cmpint(lf_mastery_get_signature_casts(f->mastery), ==, 3);

	/* refusals: nothing changes */
	expect_refused(f, g_variant_ref_sink(g_variant_new_string("no")));
	expect_refused(f, with_key(state, "version", g_variant_new_uint32(9)));
	expect_refused(f, with_key(state, "leveling", g_variant_new_string("oblivion")));
	expect_refused(f, with_key(state, "specialisation", g_variant_new_string("necromancy")));
	expect_refused(f, with_key(state, "perks", g_variant_new_fixed_array(G_VARIANT_TYPE_INT32,
	                                                                     (gint32[]){ 3, 0, 0, 0 }, 4,
	                                                                     sizeof(gint32))));
	expect_refused(f, with_key(state, "perks", g_variant_new_fixed_array(G_VARIANT_TYPE_INT32,
	                                                                     (gint32[]){ 1, 0 }, 2,
	                                                                     sizeof(gint32))));
	expect_refused(f, with_key(state, "signature-level", g_variant_new_int32(6)));
	expect_refused(f, with_key(state, "signature-casts", g_variant_new_int32(25)));
	expect_refused(f, with_key(state, "announced", g_variant_new_strv((const gchar *[]){ "magic" },
	                                                                   1)));
	{
		g_autoptr(GVariant) plain = NULL;

		plain = with_key(state, "specialisation", g_variant_new_string("none"));
		expect_refused(f, g_variant_ref(plain));
	}
	g_assert_cmpint(lf_mastery_get_specialisation(f->mastery), ==, LF_SPECIALISATION_DESTRUCTION);
	g_assert_cmpint(lf_mastery_get_signature_level(f->mastery), ==, 2);

	/* a session save: the section and the player's skills past 100 */
	lf_entity_set_skill(entity, LF_SKILL_ETIQUETTE, 163);
	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "path", LF_SAVE_KIND_MANUAL, "Path", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_MASTERY_SAVE_SECTION), ==, 1);
	/* 3 since the skills past 100 (U11.4), 4 since the item layout 3 (M21) */
	g_assert_cmpuint(lf_save_game_get_section_version(save, "player"), ==, 4);
	{
		gdouble banked;

		banked = lf_player_get_skill_progress(f->player, LF_SKILL_MEDICAL);
		g_assert_cmpfloat(banked, >, 0.2);
		lf_mastery_reset(f->mastery);
		lf_entity_set_skill(entity, LF_SKILL_ETIQUETTE, 10);
		g_assert_true(lf_save_game_load(save, "path", &error));
		g_assert_no_error(error);
		f->player = lf_session_get_player(f->session);
		entity = LF_ENTITY(f->player);
		g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_ETIQUETTE), ==, 163);
		g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_ETIQUETTE), ==, 120);
		g_assert_cmpfloat_with_epsilon(lf_player_get_skill_progress(f->player, LF_SKILL_MEDICAL),
		                               banked, 1e-9);
		g_assert_cmpint(lf_mastery_get_leveling(f->mastery), ==, LF_LEVELING_MODE_REMASTERED);
		g_assert_cmpint(lf_player_get_leveling(f->player), ==, LF_LEVELING_MODE_REMASTERED);
		g_assert_true(lf_player_get_softcap(f->player));
		g_assert_cmpstr(lf_mastery_get_signature(f->mastery), ==, "Ember Kiss");
	}

	/* a player state with a broken bank is refused */
	{
		g_autoptr(GVariant) player_state = NULL;
		g_autoptr(GVariant) broken = NULL;
		gdouble bad[LF_SKILL_COUNT];

		memset(bad, 0, sizeof(bad));
		bad[3] = 1.5;
		player_state = lf_entity_save_state(entity);
		broken = with_key(player_state, "skill-progress",
		                  g_variant_new_fixed_array(G_VARIANT_TYPE_DOUBLE, bad, LF_SKILL_COUNT,
		                                            sizeof(gdouble)));
		g_assert_false(lf_entity_restore_state(entity, broken, lf_session_get_item_templates(f->session), &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&broken, g_variant_unref);
		broken = with_key(player_state, "skill-gains", g_variant_new_int32(-2));
		g_assert_false(lf_entity_restore_state(entity, broken, lf_session_get_item_templates(f->session), &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_ETIQUETTE), ==, 163);
	}
}

/* =========================================================================
 * lf.progression from Lua
 * ========================================================================= */

static void
test_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfEffectBundleSettings) fire = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	static const gchar source[] =
		"assert(lf.progression.leveling() == 'classic')\n"
		"assert(not lf.progression.softcap())\n"
		"assert(lf.progression.effective(200) == 140)\n"
		"assert(lf.progression.effective(90) == 90)\n"
		"assert(lf.progression.base_skill('medical') == 120)\n"
		"assert(lf.progression.skill_progress('medical') == 0)\n"
		"assert(lf.progression.skill_gains() == 0)\n"
		"assert(lf.progression.master_perk('long-blade') == 'Blade Dancer')\n"
		"assert(lf.progression.master_perk('orcish') == 'Orc Tongue')\n"
		"assert(not lf.progression.master('medical'))\n"
		"assert(lf.progression.specialisation() == 'none')\n"
		"assert(not pcall(lf.progression.specialise, 'illusion'))\n"
		"assert(not pcall(lf.progression.base_skill, 'cooking'))\n"
		"assert(not pcall(lf.progression.set_leveling, 'oblivion'))\n"
		"assert(lf.progression.set_leveling('remastered'))\n"
		"assert(lf.progression.leveling() == 'remastered')\n"
		"assert(lf.progression.allowance('strength') == 0)\n"
		"lf.config_set('progression.specialisations', true)\n"
		"lf.config_set('progression.signature-spells', true)\n"
		"assert(lf.progression.specialise('illusion'))\n"
		"assert(lf.progression.specialisation() == 'illusion')\n"
		"assert(lf.progression.perk_points() == 1)\n"
		"assert(lf.progression.buy_perk('potency'))\n"
		"assert(lf.progression.perk_rank('potency') == 1)\n"
		"assert(not pcall(lf.progression.buy_perk, 'economy'))\n"
		"assert(lf.progression.signature() == nil)\n"
		"assert(not pcall(lf.progression.set_signature, 'Nope'))\n"
		"assert(lf.progression.set_signature('Ember Kiss'))\n"
		"assert(lf.progression.signature() == 'Ember Kiss')\n"
		"assert(lf.progression.signature_level() == 1)\n"
		"assert(lf.progression.signature_casts() == 0)\n"
		"assert(string.find(lf.progression.describe(), 'Specialist of Illusion', 1, true))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	lf_entity_set_skill(LF_ENTITY(f->player), LF_SKILL_MEDICAL, 120);
	lf_entity_set_skill(LF_ENTITY(f->player), LF_SKILL_ILLUSION, 10);
	fire = fire_touch("Ember Kiss");
	lf_spellbook_add_spell(lf_entity_get_spellbook(LF_ENTITY(f->player)), fire);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "mastery.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_cmpint(lf_mastery_get_specialisation(f->mastery), ==, LF_SPECIALISATION_ILLUSION);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/mastery/rules", test_rules);

#define ADD(path, func) g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)
	ADD("/mastery/softcap/off", test_softcap_off);
	ADD("/mastery/softcap/curve", test_softcap_curve);
	ADD("/mastery/master-perks", test_master_perks);
	ADD("/mastery/master-perks-rest", test_master_perks_rest);
	ADD("/mastery/titles", test_titles);
	ADD("/mastery/real-use", test_real_use);
	ADD("/mastery/leveling/remastered", test_remastered);
	ADD("/mastery/specialisation", test_specialisation);
	ADD("/mastery/signature", test_signature);
	ADD("/mastery/save", test_save_state);
	ADD("/mastery/script", test_script);
#undef ADD

	return g_test_run();
}
