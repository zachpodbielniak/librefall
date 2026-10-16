/*
 * test-effects-a.c - the Destruction and Restoration effects (U5.2a)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic tests of the ports of Daggerfall Unity's Effects/Destruction
 * and Effects/Restoration: registration (keys, classic keys, properties
 * as DFU's SetProperties), each family's behaviour on synthetic entities
 * (continuous damage, damage, disintegrate, drains, transfers, the
 * vampiric fortify base, cures, fortifies, free action, attribute and
 * vital heals, regenerate, spell absorption), incumbency, saves, and the
 * classic spell conversion of the U5.2a fixture records.
 *
 * Managers run without a session (the default registry and the seed 0
 * random source).  Bundles that should not be resisted are assigned
 * with the caster target type: magnitudes then skip the saving throw
 * (lf_effect_get_magnitude()), so the numbers are exact.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-m5.h"
#include "magic/effects/lf-effects-a-private.h"

/*
 * The player always carries U5.2c's Passive-Specials bundle (one bundle,
 * one effect, assigned at the first update); the counts below leave it
 * out so the assertions count only what the test cast.
 */
static guint
passive_specials_present(LfEffectManager *manager)
{
	return lf_effect_manager_has_effect(manager, LF_EFFECT_KEY_PASSIVE_SPECIALS) ? 1u : 0u;
}

static guint
cast_bundle_count(LfEffectManager *manager)
{
	return lf_effect_manager_get_bundle_count(manager) - passive_specials_present(manager);
}

static guint
cast_effect_count(LfEffectManager *manager)
{
	return lf_effect_manager_get_effect_count(manager) - passive_specials_present(manager);
}

/* ------------------------------------------------------------------ */
/* test effect types                                                   */

/* "TestA-Ailment": a plain effect with duration (disease, poison bundles) */
#define TEST_TYPE_AILMENT (test_ailment_get_type())
G_DECLARE_FINAL_TYPE(TestAilment, test_ailment, TEST, AILMENT, LfEffect)

struct _TestAilment {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(TestAilment, test_ailment, LF_TYPE_EFFECT)

static void
test_ailment_class_init(TestAilmentClass *klass)
{
	(void)klass;
}

static void
test_ailment_init(TestAilment *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "TestA-Ailment");
	props->support_duration = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
}

/* "Paralyze" stand-in (U5.2b owns the real one): an incumbent with duration */
#define TEST_TYPE_PARALYZE (test_paralyze_get_type())
G_DECLARE_FINAL_TYPE(TestParalyze, test_paralyze, TEST, PARALYZE, LfIncumbentEffect)

struct _TestParalyze {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(TestParalyze, test_paralyze, LF_TYPE_INCUMBENT_EFFECT)

static void
test_paralyze_class_init(TestParalyzeClass *klass)
{
	(void)klass;
}

static void
test_paralyze_init(TestParalyze *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECT_KEY_PARALYZE);
	props->support_duration = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
}

/* "TestA-Vampiric-Strength": a concrete VampiricFortifyEffect */
#define TEST_TYPE_VAMPIRIC (test_vampiric_get_type())
G_DECLARE_FINAL_TYPE(TestVampiric, test_vampiric, TEST, VAMPIRIC, LfVampiricFortifyEffect)

struct _TestVampiric {
	LfVampiricFortifyEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(TestVampiric, test_vampiric, LF_TYPE_VAMPIRIC_FORTIFY_EFFECT)

static void
test_vampiric_class_init(TestVampiricClass *klass)
{
	(void)klass;
}

static void
test_vampiric_init(TestVampiric *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "TestA-Vampiric-Strength");
	props->support_magnitude = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_OTHER;
	props->magic_skill = LF_SKILL_DESTRUCTION;
	lf_vampiric_fortify_effect_set_stat(LF_VAMPIRIC_FORTIFY_EFFECT(self), LF_ATTRIBUTE_STRENGTH);
}

static void
register_test_types(void)
{
	static gsize once = 0;

	if (g_once_init_enter(&once)) {
		LfEffectRegistry *registry;

		registry = lf_effect_registry_get_default();
		g_assert_true(lf_effect_registry_register_type(registry, TEST_TYPE_AILMENT, "test",
		                                               FALSE, NULL));
		g_assert_true(lf_effect_registry_register_type(registry, TEST_TYPE_VAMPIRIC, "test",
		                                               FALSE, NULL));
		/* after integration the real Paralyze (U5.2b) is already there */
		if (!lf_effect_registry_has_key(registry, LF_EFFECT_KEY_PARALYZE))
			g_assert_true(lf_effect_registry_register_type(registry, TEST_TYPE_PARALYZE,
			                                               "test", FALSE, NULL));
		g_once_init_leave(&once, 1);
	}
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */

/*
 * a level 1 player: health 50 of 100, Strength and Endurance 50
 * (fatigue 3200 of 6400), Intelligence 50 with a x2 career (magicka
 * 100 of 100), every other attribute 50
 */
static LfPlayer *
make_player(void)
{
	LfPlayer *player;
	LfEntity *entity;
	LfCareer *career;
	guint i;

	player = lf_player_new(NULL, NULL);
	entity = LF_ENTITY(player);
	career = lf_career_new();
	career->spell_point_multiplier_value = 2.0;
	lf_entity_set_career(entity, career);
	lf_career_unref(career);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		lf_entity_set_permanent_attribute(entity, (LfAttribute)i, 50);
	lf_entity_set_max_health(entity, 100);
	lf_entity_set_health(entity, 50);
	lf_entity_set_fatigue(entity, 3200);
	lf_entity_set_magicka(entity, lf_entity_get_max_magicka(entity));
	return player;
}

/* a bare enemy (no AI, no sprite) with the player's numbers */
static LfEnemy *
make_enemy(gboolean hostile)
{
	LfEnemy *enemy;
	LfEntity *entity;
	guint i;

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	entity = LF_ENTITY(enemy);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		lf_entity_set_permanent_attribute(entity, (LfAttribute)i, 50);
	lf_entity_set_max_health(entity, 100);
	lf_entity_set_health(entity, 100);
	lf_entity_set_fatigue(entity, 3200);
	lf_enemy_set_hostile(enemy, hostile);
	return enemy;
}

/* settings: magnitude exactly @magnitude, @rounds rounds, chance @chance */
static void
fixed_settings(
	LfEffectSettings *settings,
	gint              magnitude,
	gint              rounds,
	gint              chance
){
	lf_effect_settings_init_default(settings);
	lf_effect_settings_set_magnitude(settings, magnitude, magnitude, 0, 0, 1);
	lf_effect_settings_set_duration(settings, rounds, 0, 1);
	lf_effect_settings_set_chance(settings, chance, 0, 1);
}

/* a one-effect bundle of @caster */
static LfEffectBundle *
make_bundle(
	LfEntity               *caster,
	LfBundleType            type,
	LfEffectTarget          target,
	const gchar            *key,
	const LfEffectSettings *settings
){
	g_autoptr(LfEffectBundleSettings) bundle = NULL;

	bundle = lf_effect_bundle_settings_new(type, target, LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(bundle, "Test Bundle");
	lf_effect_bundle_settings_add_effect(bundle, key, settings);
	return lf_effect_bundle_new(bundle, caster);
}

/*
 * assigns a one-effect spell of @caster to @host without a saving throw
 * on the magnitude (the caster target type); returns the live bundle
 */
static LfLiveBundle *
cast_exact(
	LfEntity    *caster,
	LfEntity    *host,
	const gchar *key,
	gint         magnitude,
	gint         rounds,
	gint         chance
){
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectSettings settings;

	fixed_settings(&settings, magnitude, rounds, chance);
	bundle = make_bundle(caster, LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER, key, &settings);
	return lf_effect_manager_assign_bundle(lf_entity_get_effects(host), bundle,
	                                       LF_ASSIGN_FLAGS_NONE);
}

static LfEffectManager *
manager_of(gpointer entity)
{
	return lf_entity_get_effects(LF_ENTITY(entity));
}

/* ------------------------------------------------------------------ */
/* registration                                                        */

typedef struct {
	const gchar *key;
	guint        group;
	guint        subgroup;
	gboolean     incumbent;
} Expected;

/* DFU's keys and classic keys of the two schools (none: G_MAXUINT) */
static const Expected expected[] = {
	{ "ContinuousDamage-Fatigue", 1, 1, TRUE },
	{ "ContinuousDamage-Health", 1, 0, TRUE },
	{ "ContinuousDamage-SpellPoints", 1, 2, TRUE },
	{ "Damage-Fatigue", 4, 1, FALSE },
	{ "Damage-Health", 4, 0, FALSE },
	{ "Damage-SpellPoints", 4, 2, FALSE },
	{ "Disintegrate", 5, 255, FALSE },
	{ "Drain-Strength", 7, 0, TRUE },
	{ "Drain-Intelligence", 7, 1, TRUE },
	{ "Drain-Willpower", 7, 2, TRUE },
	{ "Drain-Agility", 7, 3, TRUE },
	{ "Drain-Endurance", 7, 4, TRUE },
	{ "Drain-Personality", 7, 5, TRUE },
	{ "Drain-Speed", 7, 6, TRUE },
	{ "Drain-Luck", 7, 7, TRUE },
	{ "Transfer-Strength", 11, 0, TRUE },
	{ "Transfer-Intelligence", 11, 1, TRUE },
	{ "Transfer-Willpower", 11, 2, TRUE },
	{ "Transfer-Agility", 11, 3, TRUE },
	{ "Transfer-Endurance", 11, 4, TRUE },
	{ "Transfer-Personality", 11, 5, TRUE },
	{ "Transfer-Speed", 11, 6, TRUE },
	{ "Transfer-Luck", 11, 7, TRUE },
	{ "Transfer-Health", 11, 8, FALSE },
	{ "Transfer-Fatigue", 11, 9, FALSE },
	{ "Cure-Disease", 3, 0, FALSE },
	{ "Cure-Poison", 3, 1, FALSE },
	{ "Cure-Paralyzation", 3, 2, FALSE },
	{ "Fortify-Strength", 9, 0, TRUE },
	{ "Fortify-Intelligence", 9, 1, TRUE },
	{ "Fortify-Willpower", 9, 2, TRUE },
	{ "Fortify-Agility", 9, 3, TRUE },
	{ "Fortify-Endurance", 9, 4, TRUE },
	{ "Fortify-Personality", 9, 5, TRUE },
	{ "Fortify-Speed", 9, 6, TRUE },
	{ "Fortify-Luck", 9, 7, TRUE },
	{ "FreeAction", 26, 255, TRUE },
	{ "Heal-Strength", 10, 0, FALSE },
	{ "Heal-Intelligence", 10, 1, FALSE },
	{ "Heal-Willpower", 10, 2, FALSE },
	{ "Heal-Agility", 10, 3, FALSE },
	{ "Heal-Endurance", 10, 4, FALSE },
	{ "Heal-Personality", 10, 5, FALSE },
	{ "Heal-Speed", 10, 6, FALSE },
	{ "Heal-Luck", 10, 7, FALSE },
	{ "Heal-Health", 10, 8, FALSE },
	{ "Heal-Fatigue", 10, 9, FALSE },
	{ "Heal-SpellPoints", G_MAXUINT, 0, FALSE },
	{ "Regenerate", 18, 255, TRUE },
	{ "SpellAbsorption", 20, 255, TRUE },
};

static void
test_registration(void)
{
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfEffectRegistry) destruction = NULL;
	g_autoptr(LfEffectRegistry) restoration = NULL;
	g_autoptr(GPtrArray) heals = NULL;
	const LfEffectProperties *props;
	LfEffect *template;
	guint i;

	registry = lf_effect_registry_new_builtin();
	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		template = lf_effect_registry_get_template(registry, expected[i].key);
		g_assert_nonnull(template);
		g_assert_cmpstr(lf_effect_registry_get_owner(registry, expected[i].key), ==, "builtin");
		g_assert_cmpint(LF_IS_INCUMBENT_EFFECT(template), ==, expected[i].incumbent);
		if (expected[i].group == G_MAXUINT) {
			g_assert_cmpint(lf_effect_get_properties(template)->classic_key, ==, 0);
			continue;
		}
		g_assert_cmpint(lf_effect_get_properties(template)->classic_key, ==,
		                lf_magic_make_classic_key(expected[i].group, expected[i].subgroup,
		                                          LF_MAGIC_FAMILY_SPELLS));
		g_assert_true(lf_effect_registry_get_template_by_classic_key(
			registry, lf_magic_make_classic_key(expected[i].group, expected[i].subgroup,
			                                    LF_MAGIC_FAMILY_SPELLS)) == template);
	}

	/* each school registers 25 concrete classes */
	destruction = lf_effect_registry_new();
	lf_effects_register_destruction(destruction);
	g_assert_cmpuint(lf_effect_registry_get_count(destruction), ==, 25);
	restoration = lf_effect_registry_new();
	lf_effects_register_restoration(restoration);
	g_assert_cmpuint(lf_effect_registry_get_count(restoration), ==, 25);

	/* DFU SetProperties samples */
	props = lf_effect_get_properties(lf_effect_registry_get_template(registry, "Drain-Luck"));
	g_assert_false(props->show_spell_icon);
	g_assert_true(props->support_magnitude);
	g_assert_false(props->support_duration);
	g_assert_cmpstr(props->group_name, ==, "Drain");
	g_assert_cmpstr(props->subgroup_name, ==, "Luck");
	g_assert_cmpint(props->spellmaker_text, ==, 1526);
	g_assert_cmpint(props->spellbook_text, ==, 1226);
	g_assert_cmpuint(props->allowed_targets, ==, LF_EFFECT_TARGETS_OTHER);
	g_assert_cmpuint(props->allowed_elements, ==, LF_EFFECT_ELEMENTS_ALL);
	g_assert_cmpint(props->magic_skill, ==, LF_SKILL_DESTRUCTION);
	g_assert_cmpfloat(props->magnitude_costs.cost_a, ==, 8.0f);
	g_assert_cmpfloat(props->magnitude_costs.cost_b, ==, 100.0f);
	g_assert_cmpfloat(props->magnitude_costs.offset_gold, ==, 116.0f);

	props = lf_effect_get_properties(lf_effect_registry_get_template(registry,
	                                                                 "Transfer-Health"));
	g_assert_cmpuint(props->allowed_elements, ==, LF_EFFECT_ELEMENT_MAGIC);
	g_assert_cmpfloat(props->magnitude_costs.offset_gold, ==, 40.0f);

	props = lf_effect_get_properties(lf_effect_registry_get_template(registry,
	                                                                 "ContinuousDamage-Health"));
	g_assert_true(props->support_duration);
	g_assert_cmpfloat(props->duration_costs.cost_a, ==, 28.0f);
	g_assert_cmpstr(props->group_name, ==, "Continuous Damage");

	props = lf_effect_get_properties(lf_effect_registry_get_template(registry, "Disintegrate"));
	g_assert_true(props->support_chance);
	g_assert_null(props->subgroup_name);
	g_assert_cmpfloat(props->chance_costs.cost_b, ==, 140.0f);

	props = lf_effect_get_properties(lf_effect_registry_get_template(registry,
	                                                                 "SpellAbsorption"));
	g_assert_cmpint(props->chance_function, ==, LF_CHANCE_FUNCTION_CUSTOM);
	g_assert_cmpint(props->magic_skill, ==, LF_SKILL_RESTORATION);

	props = lf_effect_get_properties(lf_effect_registry_get_template(registry,
	                                                                 "Heal-SpellPoints"));
	g_assert_cmpuint(props->allowed_targets, ==, LF_EFFECT_TARGET_CASTER);
	g_assert_cmpuint(props->allowed_stations, ==, LF_MAGIC_STATION_POTION_MAKER);
	g_assert_cmpint(props->magic_skill, ==, LF_SKILL_NONE);
	g_assert_cmpint(props->spellmaker_text, ==, LF_EFFECT_TEXT_NONE);

	props = lf_effect_get_properties(lf_effect_registry_get_template(registry,
	                                                                 "Fortify-Strength"));
	g_assert_cmpuint(props->allowed_stations, ==,
	                 LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER);
	props = lf_effect_get_properties(lf_effect_registry_get_template(registry,
	                                                                 "Fortify-Luck"));
	g_assert_cmpuint(props->allowed_stations, ==, LF_MAGIC_STATION_SPELLMAKER);

	/* the potion maker's heals */
	heals = lf_effect_registry_get_templates_in_group(registry, "Heal",
	                                                  LF_MAGIC_STATION_POTION_MAKER);
	g_assert_cmpuint(heals->len, ==, 3);

	/* the attributes of the stat families */
	g_assert_cmpint(lf_effects_a_get_stat(lf_effect_registry_get_template(registry,
	                                                                      "Drain-Speed")),
	                ==, LF_ATTRIBUTE_SPEED);
	g_assert_cmpint(lf_effects_a_get_stat(lf_effect_registry_get_template(registry,
	                                                                      "Transfer-Willpower")),
	                ==, LF_ATTRIBUTE_WILLPOWER);
	g_assert_cmpint(lf_effects_a_get_stat(lf_effect_registry_get_template(registry,
	                                                                      "Fortify-Personality")),
	                ==, LF_ATTRIBUTE_PERSONALITY);
	g_assert_cmpint(lf_effects_a_get_stat(lf_effect_registry_get_template(registry,
	                                                                      "Heal-Intelligence")),
	                ==, LF_ATTRIBUTE_INTELLIGENCE);
	g_assert_cmpint(lf_effects_a_get_stat(lf_effect_registry_get_template(registry,
	                                                                      "Heal-Health")),
	                ==, -1);
}

/* ------------------------------------------------------------------ */
/* Destruction                                                         */

static void
test_damage(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;

	caster = make_player();
	target = make_player();

	/* fatigue in classic units: 64 per point */
	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Damage-Fatigue", 10, 1,
	                            0));
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(target)), ==, 3200 - 640);

	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Damage-SpellPoints", 30,
	                            1, 0));
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(target)), ==, 70);

	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Damage-Health", 20, 1,
	                            0));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 30);

	/* one-round effects leave at the next magic round */
	g_assert_cmpuint(cast_bundle_count(manager_of(target)), ==, 3);
	lf_effect_manager_magic_round(manager_of(target));
	g_assert_cmpuint(cast_bundle_count(manager_of(target)), ==, 0);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(caster)), ==, 50);
}

static void
test_damage_fatigue_hostility(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfEnemy) passive = NULL;
	g_autoptr(LfEnemy) hostile = NULL;

	caster = make_player();
	passive = make_enemy(FALSE);
	hostile = make_enemy(TRUE);

	/* DFU leaves the fatigue of non-hostile people alone */
	cast_exact(LF_ENTITY(caster), LF_ENTITY(passive), "Damage-Fatigue", 5, 1, 0);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(passive)), ==, 3200);
	/* ... but PlayerAggro still turns them */
	g_assert_true(lf_enemy_is_hostile(passive));

	cast_exact(LF_ENTITY(caster), LF_ENTITY(hostile), "Damage-Fatigue", 5, 1, 0);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(hostile)), ==, 3200 - 320);

	/* spell point damage provokes a passive enemy too */
	g_clear_object(&passive);
	passive = make_enemy(FALSE);
	cast_exact(LF_ENTITY(caster), LF_ENTITY(passive), "Damage-SpellPoints", 5, 1, 0);
	g_assert_true(lf_enemy_is_hostile(passive));

	/* an enemy's magic does not provoke another enemy */
	g_clear_object(&passive);
	passive = make_enemy(FALSE);
	cast_exact(LF_ENTITY(hostile), LF_ENTITY(passive), "Damage-SpellPoints", 5, 1, 0);
	g_assert_false(lf_enemy_is_hostile(passive));
}

static void
test_continuous_damage(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;
	LfEffectManager *manager;
	LfEffect *effect;
	guint i;

	caster = make_player();
	target = make_player();
	manager = manager_of(target);

	/* 3 rounds of 5: the landing round, then two more */
	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target),
	                            "ContinuousDamage-Health", 5, 3, 0));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 45);
	effect = lf_effect_manager_find_effect(manager, "ContinuousDamage-Health");
	g_assert_cmpint(lf_effect_get_rounds_remaining(effect), ==, 2);

	/* a second cast stacks its rounds onto the incumbent and does no damage now */
	g_assert_null(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "ContinuousDamage-Health",
	                         5, 3, 0));
	g_assert_cmpuint(cast_effect_count(manager), ==, 1);
	g_assert_cmpint(lf_effect_get_rounds_remaining(effect), ==, 5);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 45);

	for (i = 0; i < 5; i++)
		lf_effect_manager_magic_round(manager);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 20);
	lf_effect_manager_magic_round(manager);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 20);

	/* fatigue and spell points */
	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target),
	                            "ContinuousDamage-Fatigue", 2, 2, 0));
	lf_effect_manager_magic_round(manager);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(target)), ==, 3200 - 2 * 128);
	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target),
	                            "ContinuousDamage-SpellPoints", 10, 2, 0));
	/* the kinds are separate incumbents */
	g_assert_cmpuint(cast_effect_count(manager), ==, 2);
	lf_effect_manager_magic_round(manager);
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(target)), ==, 80);
}

static void
test_disintegrate(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;
	g_autoptr(LfPlayer) god = NULL;

	caster = make_player();
	target = make_player();
	god = make_player();

	/* a failed chance drops the effect */
	g_assert_null(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Disintegrate", 0, 1, 0));
	g_assert_false(lf_entity_is_dead(LF_ENTITY(target)));

	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Disintegrate", 0, 1,
	                            100));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(target)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 0);

	/* god mode: full health instead */
	lf_player_set_god_mode(god, TRUE);
	cast_exact(LF_ENTITY(caster), LF_ENTITY(god), "Disintegrate", 0, 1, 100);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(god)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(god)), ==, 100);
}

static void
test_drain(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;
	LfEffectManager *manager;
	LfEffect *drain;
	guint i;

	caster = make_player();
	target = make_player();
	manager = manager_of(target);

	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Drain-Strength", 10, 1,
	                            0));
	drain = lf_effect_manager_find_effect(manager, "Drain-Strength");
	g_assert_nonnull(drain);
	g_assert_true(lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(drain)));
	g_assert_cmpint(lf_effects_a_drain_get_magnitude(drain), ==, 10);
	g_assert_cmpint(lf_effect_get_rounds_remaining(drain), ==, 1);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(target), LF_ATTRIBUTE_STRENGTH), ==, 40);
	g_assert_true(lf_effect_manager_has_damaged_attributes(manager));

	/* a second drain adds to the incumbent */
	g_assert_null(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Drain-Strength", 5, 1, 0));
	g_assert_cmpuint(cast_effect_count(manager), ==, 1);
	g_assert_cmpint(lf_effects_a_drain_get_magnitude(drain), ==, 15);

	/* drains never run out of rounds */
	for (i = 0; i < 10; i++) {
		lf_effect_manager_magic_round(manager);
		lf_effect_manager_update(manager, 0.1);
	}
	g_assert_cmpuint(cast_bundle_count(manager), ==, 1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(target), LF_ATTRIBUTE_STRENGTH), ==, 35);

	/* never below 1 relative to the permanent value */
	cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Drain-Strength", 100, 1, 0);
	g_assert_cmpint(lf_effects_a_drain_get_magnitude(drain), ==, 49);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(target), LF_ATTRIBUTE_STRENGTH), ==, 1);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(target)));

	/* another attribute is another incumbent */
	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Drain-Luck", 3, 1, 0));
	g_assert_cmpuint(cast_effect_count(manager), ==, 2);

	/* healing: Heal-Strength (self) lowers the drain; healed out it ends */
	cast_exact(LF_ENTITY(target), LF_ENTITY(target), "Heal-Strength", 40, 1, 0);
	g_assert_cmpint(lf_effects_a_drain_get_magnitude(drain), ==, 9);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(target), LF_ATTRIBUTE_STRENGTH), ==, 41);
	lf_effect_manager_heal_attribute(manager, LF_ATTRIBUTE_STRENGTH, 20);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_effect_get_rounds_remaining(drain), ==, 0);
	lf_effect_manager_magic_round(manager);
	g_assert_false(lf_effect_manager_has_effect(manager, "Drain-Strength"));
	g_assert_true(lf_effect_manager_has_effect(manager, "Drain-Luck"));
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(target), LF_ATTRIBUTE_STRENGTH), ==, 50);

	/* a cure of all attribute damage ends the rest */
	lf_effect_manager_cure_all_attributes(manager);
	lf_effect_manager_update(manager, 0.1);
	lf_effect_manager_magic_round(manager);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);
}

static void
test_drain_data(void)
{
	g_autoptr(LfEffect) effect = NULL;
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GVariant) wrong = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectClass *klass;

	effect = lf_effect_registry_instantiate(lf_effect_registry_get_default(), "Drain-Speed",
	                                        NULL);
	klass = LF_EFFECT_GET_CLASS(effect);
	data = g_variant_ref_sink(klass->save_data(effect));
	g_assert_true(g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT));
	{
		const gchar *nick;
		gint32 forced;

		g_assert_true(g_variant_lookup(data, "stat", "&s", &nick));
		g_assert_cmpstr(nick, ==, "speed");
		g_assert_true(g_variant_lookup(data, "forced-rounds", "i", &forced));
		g_assert_cmpint(forced, ==, 1);
	}

	/* malformed data is refused with an error, never a crash */
	bad = g_variant_ref_sink(g_variant_new_parsed(
		"{'magnitude': <3>, 'stat': <'nope'>, 'forced-rounds': <1>}"));
	g_assert_false(klass->restore_data(effect, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	wrong = g_variant_ref_sink(g_variant_new_int32(4));
	g_assert_false(klass->restore_data(effect, wrong, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(klass->restore_data(effect, NULL, &error));
	g_assert_no_error(error);
}

static void
test_transfer(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;
	LfEffect *caster_drain;
	LfEffect *transfer;

	caster = make_player();
	target = make_player();

	/* the caster carries a Strength drain of 8 */
	cast_exact(LF_ENTITY(target), LF_ENTITY(caster), "Drain-Strength", 8, 1, 0);
	caster_drain = lf_effect_manager_find_effect(manager_of(caster), "Drain-Strength");

	/* Transfer-Strength 5: the target is drained, the caster healed */
	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Transfer-Strength", 5,
	                            1, 0));
	transfer = lf_effect_manager_find_effect(manager_of(target), "Transfer-Strength");
	g_assert_cmpint(lf_effects_a_drain_get_magnitude(transfer), ==, 5);
	g_assert_cmpint(lf_effects_a_drain_get_magnitude(caster_drain), ==, 3);

	/* a second transfer stacks and heals the caster's last 3 */
	g_assert_null(cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Transfer-Strength", 4, 1,
	                         0));
	g_assert_cmpint(lf_effects_a_drain_get_magnitude(transfer), ==, 9);
	lf_effect_manager_update(manager_of(caster), 0.1);
	lf_effect_manager_magic_round(manager_of(caster));
	g_assert_false(lf_effect_manager_has_effect(manager_of(caster), "Drain-Strength"));

	/* a transfer onto a drained host folds into the drain incumbent (DFU) */
	{
		g_autoptr(LfPlayer) other = NULL;
		LfEffect *drain;

		other = make_player();
		cast_exact(LF_ENTITY(caster), LF_ENTITY(other), "Drain-Agility", 6, 1, 0);
		drain = lf_effect_manager_find_effect(manager_of(other), "Drain-Agility");
		g_assert_null(cast_exact(LF_ENTITY(caster), LF_ENTITY(other), "Transfer-Agility", 2, 1,
		                         0));
		g_assert_cmpint(lf_effects_a_drain_get_magnitude(drain), ==, 8);
		g_assert_false(lf_effect_manager_has_effect(manager_of(other), "Transfer-Agility"));
	}

	/* Transfer-Health and Transfer-Fatigue move vitals */
	cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Transfer-Health", 10, 1, 0);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 40);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(caster)), ==, 60);
	cast_exact(LF_ENTITY(caster), LF_ENTITY(target), "Transfer-Fatigue", 3, 1, 0);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(target)), ==, 3200 - 192);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(caster)), ==, 3200 + 192);

	/* without a caster nothing moves */
	{
		g_autoptr(LfEffectBundle) bundle = NULL;
		LfEffectSettings settings;

		fixed_settings(&settings, 10, 1, 0);
		bundle = make_bundle(NULL, LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
		                     "Transfer-Health", &settings);
		lf_effect_manager_assign_bundle(manager_of(target), bundle, LF_ASSIGN_FLAGS_NONE);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 40);
	}
}

static void
test_vampiric_fortify(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;
	LfEffect *link;
	gfloat far[3] = { 100.0f, 0.0f, 0.0f };

	register_test_types();
	caster = make_player();
	target = make_player();
	manager = manager_of(target);

	g_assert_nonnull(cast_exact(LF_ENTITY(caster), LF_ENTITY(target),
	                            "TestA-Vampiric-Strength", 7, 1, 0));
	link = lf_effect_manager_find_effect(manager, "TestA-Vampiric-Strength");
	g_assert_true(lf_vampiric_fortify_effect_is_linked(LF_VAMPIRIC_FORTIFY_EFFECT(link)));
	g_assert_cmpint(lf_vampiric_fortify_effect_get_stat(LF_VAMPIRIC_FORTIFY_EFFECT(link)), ==,
	                LF_ATTRIBUTE_STRENGTH);
	g_assert_cmpint(lf_vampiric_fortify_effect_get_caster_mod(LF_VAMPIRIC_FORTIFY_EFFECT(link),
	                                                          LF_ATTRIBUTE_STRENGTH), ==, 7);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(target), LF_ATTRIBUTE_STRENGTH), ==, 43);

	/*
	 * the host's round sends the caster its modifiers for the caster's
	 * current round (the caster's own round clears them first)
	 */
	lf_effect_manager_magic_round(manager_of(caster));
	lf_effect_manager_magic_round(manager);
	lf_effect_manager_update(manager_of(caster), 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(caster), LF_ATTRIBUTE_STRENGTH), ==, 57);

	/* the state saves */
	data = g_variant_ref_sink(LF_EFFECT_GET_CLASS(link)->save_data(link));
	g_assert_true(LF_EFFECT_GET_CLASS(link)->restore_data(link, data, &error));
	g_assert_no_error(error);
	g_assert_true(lf_vampiric_fortify_effect_is_linked(LF_VAMPIRIC_FORTIFY_EFFECT(link)));

	/* the caster walks away: the link breaks and the bundle goes */
	lf_entity_set_position(LF_ENTITY(caster), far);
	lf_effect_manager_magic_round(manager);
	g_assert_false(lf_vampiric_fortify_effect_is_linked(LF_VAMPIRIC_FORTIFY_EFFECT(link)));
	lf_effect_manager_magic_round(manager);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);

	/* only the player links */
	enemy = make_enemy(TRUE);
	g_assert_null(cast_exact(LF_ENTITY(enemy), LF_ENTITY(target), "TestA-Vampiric-Strength", 7,
	                         1, 0));
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);
}

/* ------------------------------------------------------------------ */
/* Restoration                                                         */

static void
test_cures(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEffectBundle) disease = NULL;
	g_autoptr(LfEffectBundle) poison = NULL;
	g_autoptr(LfEffectBundle) paralysis = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;

	register_test_types();
	player = make_player();
	manager = manager_of(player);
	fixed_settings(&settings, 0, 10, 0);
	disease = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_DISEASE, LF_EFFECT_TARGET_CASTER,
	                      "TestA-Ailment", &settings);
	poison = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_POISON, LF_EFFECT_TARGET_CASTER,
	                     "TestA-Ailment", &settings);
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, disease, LF_ASSIGN_FLAGS_NONE));
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, poison, LF_ASSIGN_FLAGS_NONE));
	/* the real Paralyze (U5.2b) rolls its chance and the saving throw */
	fixed_settings(&settings, 0, 10, 100);
	paralysis = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                        LF_EFFECT_KEY_PARALYZE, &settings);
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, paralysis,
	                                                 LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS));

	/* a failed chance cures nothing */
	g_assert_null(cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Cure-Poison", 0, 1, 0));
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_POISON), ==, 1);

	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Cure-Poison", 0, 1, 100);
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_POISON), ==, 0);
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_DISEASE), ==, 1);

	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Cure-Disease", 0, 1, 100);
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);

	/* Cure-Paralyzation ends the Paralyze incumbent; it goes next round */
	g_assert_true(lf_effect_manager_has_effect(manager, LF_EFFECT_KEY_PARALYZE));
	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Cure-Paralyzation", 0, 1, 100);
	lf_effect_manager_magic_round(manager);
	g_assert_false(lf_effect_manager_has_effect(manager, LF_EFFECT_KEY_PARALYZE));
}

static void
test_fortify(void)
{
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;
	LfEffect *fortify;
	guint i;

	player = make_player();
	manager = manager_of(player);

	g_assert_nonnull(cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Fortify-Strength", 10,
	                            3, 0));
	fortify = lf_effect_manager_find_effect(manager, "Fortify-Strength");
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==, 60);

	/* same settings: the rounds stack, the bonus does not */
	g_assert_null(cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Fortify-Strength", 10, 3,
	                         0));
	g_assert_cmpint(lf_effect_get_rounds_remaining(fortify), ==, 5);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==, 60);

	/* other settings: a second incumbent with its own bonus */
	g_assert_nonnull(cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Fortify-Strength", 4, 1,
	                            0));
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==, 64);

	/* both expire */
	for (i = 0; i < 7; i++)
		lf_effect_manager_magic_round(manager);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==, 50);
}

static void
test_free_action(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEffectBundle) paralysis = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;

	register_test_types();
	player = make_player();
	manager = manager_of(player);

	g_assert_nonnull(cast_exact(LF_ENTITY(player), LF_ENTITY(player), "FreeAction", 0, 2, 0));
	g_assert_true(lf_effect_manager_is_immune_to_paralysis(manager));
	lf_effect_manager_update(manager, 0.1);
	g_assert_true(lf_effect_manager_has_flag(manager, LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS));

	/* paralysis cannot land, even past its chance and the saving throw */
	fixed_settings(&settings, 0, 5, 100);
	paralysis = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                        LF_EFFECT_KEY_PARALYZE, &settings);
	g_assert_null(lf_effect_manager_assign_bundle(manager, paralysis,
	                                              LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS));

	/* the end lifts the immunity */
	lf_effect_manager_magic_round(manager);
	lf_effect_manager_magic_round(manager);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);
	g_assert_false(lf_effect_manager_is_immune_to_paralysis(manager));
	lf_effect_manager_update(manager, 0.1);
	g_assert_false(lf_effect_manager_has_flag(manager, LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS));
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, paralysis,
	                                                 LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS));
}

static void
test_heals(void)
{
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;

	player = make_player();
	manager = manager_of(player);

	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Heal-Fatigue", 10, 1, 0);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(player)), ==, 3200 + 640);
	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Heal-Fatigue", 100, 1, 0);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(player)), ==,
	                lf_entity_get_max_fatigue(LF_ENTITY(player)));

	lf_entity_set_magicka(LF_ENTITY(player), 10);
	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Heal-SpellPoints", 25, 1, 0);
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(player)), ==, 35);

	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Heal-Health", 20, 1, 0);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 70);

	/* an attribute heal without damage changes nothing */
	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Heal-Luck", 20, 1, 0);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_LUCK), ==, 50);
	g_assert_false(lf_effect_manager_has_damaged_attributes(manager));
}

static void
test_regenerate(void)
{
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;
	LfEffect *regenerate;
	guint i;

	player = make_player();
	manager = manager_of(player);

	g_assert_nonnull(cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Regenerate", 3, 4, 0));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 53);
	regenerate = lf_effect_manager_find_effect(manager, "Regenerate");

	/* same settings stack rounds, other settings are another incumbent */
	g_assert_null(cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Regenerate", 3, 4, 0));
	g_assert_cmpint(lf_effect_get_rounds_remaining(regenerate), ==, 7);
	g_assert_nonnull(cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Regenerate", 1, 1, 0));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 54);

	for (i = 0; i < 7; i++)
		lf_effect_manager_magic_round(manager);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 54 + 21);
	lf_effect_manager_magic_round(manager);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);
}

static void
test_spell_absorption(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;
	g_autoptr(LfEffectBundle) bolt = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;

	caster = make_player();
	target = make_player();
	manager = manager_of(target);

	g_assert_nonnull(cast_exact(LF_ENTITY(target), LF_ENTITY(target), "SpellAbsorption", 0, 5,
	                            100));
	g_assert_nonnull(lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_SPELL_ABSORPTION));

	/* a Destruction spell from another caster is absorbed as spell points */
	lf_entity_set_magicka(LF_ENTITY(target), 0);
	fixed_settings(&settings, 1, 1, 0);
	bolt = make_bundle(LF_ENTITY(caster), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_TOUCH,
	                   LF_EFFECT_KEY_DAMAGE_HEALTH, &settings);
	g_assert_null(lf_effect_manager_receive_spell(manager, bolt));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 50);
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(target)), >, 0);

	/* stacking adds rounds */
	g_assert_null(cast_exact(LF_ENTITY(target), LF_ENTITY(target), "SpellAbsorption", 0, 5,
	                         100));
	g_assert_cmpint(lf_effect_get_rounds_remaining(
		lf_effect_manager_find_effect(manager, LF_EFFECT_KEY_SPELL_ABSORPTION)), ==, 9);
}

/* ------------------------------------------------------------------ */
/* saves                                                               */

static void
test_save_restore(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfPlayer) loaded = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;
	LfEffect *drain;
	LfEffect *fortify;

	caster = make_player();
	player = make_player();
	cast_exact(LF_ENTITY(caster), LF_ENTITY(player), "Drain-Willpower", 12, 1, 0);
	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "Fortify-Agility", 6, 4, 0);
	cast_exact(LF_ENTITY(player), LF_ENTITY(player), "FreeAction", 0, 4, 0);
	state = lf_effect_manager_save_state(manager_of(player));

	loaded = make_player();
	manager = manager_of(loaded);
	g_assert_true(lf_effect_manager_restore_state(manager, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 3);

	drain = lf_effect_manager_find_effect(manager, "Drain-Willpower");
	g_assert_nonnull(drain);
	g_assert_cmpint(lf_effects_a_drain_get_magnitude(drain), ==, 12);
	g_assert_cmpint(lf_effects_a_get_stat(drain), ==, LF_ATTRIBUTE_WILLPOWER);
	g_assert_cmpint(lf_effect_get_rounds_remaining(drain), ==, 1);
	fortify = lf_effect_manager_find_effect(manager, "Fortify-Agility");
	g_assert_cmpint(lf_effects_a_get_stat(fortify), ==, LF_ATTRIBUTE_AGILITY);
	g_assert_cmpint(lf_effect_get_rounds_remaining(fortify), ==, 3);

	/* free action holds from the moment it resumes */
	g_assert_true(lf_effect_manager_is_immune_to_paralysis(manager));

	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(loaded), LF_ATTRIBUTE_WILLPOWER), ==, 38);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(loaded), LF_ATTRIBUTE_AGILITY), ==, 56);

	/* the drain survives its rounds after the load */
	lf_effect_manager_magic_round(manager);
	lf_effect_manager_magic_round(manager);
	g_assert_true(lf_effect_manager_has_effect(manager, "Drain-Willpower"));
}

/* ------------------------------------------------------------------ */
/* classic spells                                                      */

static void
test_classic_spells(void)
{
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;
	static const struct {
		gint         id;
		LfEffectTarget target;
		const gchar *keys[2];
	} cases[] = {
		{ LF_TM5A_SPELL_SAP, LF_EFFECT_TARGET_TOUCH,
		  { "Drain-Strength", "ContinuousDamage-SpellPoints" } },
		{ LF_TM5A_SPELL_VIGOR, LF_EFFECT_TARGET_CASTER, { "Fortify-Agility", "Cure-Poison" } },
		{ LF_TM5A_SPELL_UNMAKE, LF_EFFECT_TARGET_SINGLE_AT_RANGE, { "Disintegrate", NULL } },
		{ LF_TM5A_SPELL_MEND, LF_EFFECT_TARGET_CASTER, { "Regenerate", "SpellAbsorption" } },
		{ LF_TM5A_SPELL_SIPHON, LF_EFFECT_TARGET_TOUCH, { "Transfer-Health", "Heal-Luck" } },
	};
	guint i;

	registry = lf_effect_registry_new_builtin();
	bytes = lf_tm5a_spells_std();
	spells = lf_spells_std_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_spells_std_get_count(spells), ==, LF_TM5A_SPELL_COUNT);
	lf_effect_registry_set_standard_spells(registry, spells);

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(LfEffectBundleSettings) settings = NULL;
		const LfSpellRecord *record;
		const LfEffectEntry *entry;
		guint count;
		guint e;

		record = lf_effect_registry_get_classic_spell(registry, cases[i].id);
		g_assert_nonnull(record);
		g_assert_true(lf_effect_registry_all_effects_implemented(registry, record));
		settings = lf_effect_registry_classic_spell_settings(registry, cases[i].id, &error);
		g_assert_no_error(error);
		g_assert_cmpint(settings->target, ==, cases[i].target);
		count = cases[i].keys[1] != NULL ? 2 : 1;
		g_assert_cmpuint(lf_effect_bundle_settings_get_effect_count(settings), ==, count);
		for (e = 0; e < count; e++) {
			entry = lf_effect_bundle_settings_get_effect(settings, e);
			g_assert_cmpstr(entry->key, ==, cases[i].keys[e]);
		}
	}

	/* the record's numbers reach the supported components */
	{
		g_autoptr(LfEffectBundleSettings) sap = NULL;
		const LfEffectEntry *entry;

		sap = lf_effect_registry_classic_spell_settings(registry, LF_TM5A_SPELL_SAP, &error);
		entry = lf_effect_bundle_settings_get_effect(sap, 0);
		g_assert_cmpint(entry->settings.magnitude_base_min, ==, 4);
		g_assert_cmpint(entry->settings.magnitude_plus_max, ==, 1);
	}
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/effects-a/registration", test_registration);
	g_test_add_func("/effects-a/destruction/damage", test_damage);
	g_test_add_func("/effects-a/destruction/damage-fatigue-hostility",
	                test_damage_fatigue_hostility);
	g_test_add_func("/effects-a/destruction/continuous-damage", test_continuous_damage);
	g_test_add_func("/effects-a/destruction/disintegrate", test_disintegrate);
	g_test_add_func("/effects-a/destruction/drain", test_drain);
	g_test_add_func("/effects-a/destruction/drain-data", test_drain_data);
	g_test_add_func("/effects-a/destruction/transfer", test_transfer);
	g_test_add_func("/effects-a/destruction/vampiric-fortify", test_vampiric_fortify);
	g_test_add_func("/effects-a/restoration/cures", test_cures);
	g_test_add_func("/effects-a/restoration/fortify", test_fortify);
	g_test_add_func("/effects-a/restoration/free-action", test_free_action);
	g_test_add_func("/effects-a/restoration/heals", test_heals);
	g_test_add_func("/effects-a/restoration/regenerate", test_regenerate);
	g_test_add_func("/effects-a/restoration/spell-absorption", test_spell_absorption);
	g_test_add_func("/effects-a/save-restore", test_save_restore);
	g_test_add_func("/effects-a/classic-spells", test_classic_spells);

	return g_test_run();
}
