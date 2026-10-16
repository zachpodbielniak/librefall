/*
 * test-magic.c - the magic effect framework
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The M5 contract's real parts (U5.0): value records, the effect base
 * class and its lifecycle, incumbents, scripted effects, the registry
 * and the classic spell conversion, the cost and saving throw formulas,
 * the effect manager (assignment, magic rounds, expiry, modifiers,
 * constant state, cures, saves, the ready spell and its cast), the
 * spellbook and the starting spells, with the reference effects
 * Damage-Health and Heal-Health.  Managers here run without a session:
 * the default registry and the seed 0 random source.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-m5.h"

/* ------------------------------------------------------------------ */
/* test effect types (registered into the default registry)            */

/* "Test-Fortify": +10 Strength while it runs, silences, 3 rounds */
#define TEST_TYPE_FORTIFY (test_fortify_get_type())
G_DECLARE_FINAL_TYPE(TestFortify, test_fortify, TEST, FORTIFY, LfEffect)

struct _TestFortify {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(TestFortify, test_fortify, LF_TYPE_EFFECT)

static void
fortify_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(test_fortify_parent_class)->start(effect, manager, caster);
	lf_effect_set_stat_mod(effect, LF_ATTRIBUTE_STRENGTH, 10);
	lf_effect_set_skill_mod(effect, LF_SKILL_ARCHERY, -5);
	lf_effect_set_resistance_mod(effect, LF_RESIST_ELEMENT_FIRE, 7);
}

static void
fortify_constant(LfEffect *effect)
{
	lf_effect_manager_set_flag(lf_effect_get_manager(effect), LF_ENTITY_EFFECT_FLAGS_SILENCED,
	                           TRUE);
	lf_effect_manager_change_modifier(lf_effect_get_manager(effect),
	                                  LF_EFFECT_MODIFIER_MAX_MAGICKA, 20);
}

static void
test_fortify_class_init(TestFortifyClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = fortify_start;
	LF_EFFECT_CLASS(klass)->constant_effect = fortify_constant;
}

static void
test_fortify_init(TestFortify *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "Test-Fortify");
	lf_effect_properties_set_names(props, "Test", "Fortify");
	props->support_duration = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->magic_skill = LF_SKILL_RESTORATION;
	lf_effect_costs_make(&props->duration_costs, 10.0f, 20.0f, 0.0f);
}

/* "Test-Shield": an incumbent with duration */
#define TEST_TYPE_SHIELD (test_shield_get_type())
G_DECLARE_FINAL_TYPE(TestShield, test_shield, TEST, SHIELD, LfIncumbentEffect)

struct _TestShield {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(TestShield, test_shield, LF_TYPE_INCUMBENT_EFFECT)

static void
test_shield_class_init(TestShieldClass *klass)
{
	(void)klass;
}

static void
test_shield_init(TestShield *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "Test-Shield");
	props->support_duration = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
}

/* "Test-Element-<n>": two variants with their own keys and classic keys */
#define TEST_TYPE_VARIANT (test_variant_get_type())
G_DECLARE_FINAL_TYPE(TestVariant, test_variant, TEST, VARIANT, LfEffect)

struct _TestVariant {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(TestVariant, test_variant, LF_TYPE_EFFECT)

static void
variant_set(
	LfEffect *effect,
	gint      variant
){
	g_autofree gchar *key = NULL;
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	key = g_strdup_printf("Test-Element-%d", variant);
	lf_effect_properties_set_key(props, key);
	props->classic_key = lf_magic_make_classic_key(200, (guint)variant, LF_MAGIC_FAMILY_SPELLS);
}

static void
test_variant_class_init(TestVariantClass *klass)
{
	LF_EFFECT_CLASS(klass)->set_variant = variant_set;
}

static void
test_variant_init(TestVariant *self)
{
	lf_effect_set_variant_count(LF_EFFECT(self), 2);
	variant_set(LF_EFFECT(self), 0);
}

static void
register_test_types(void)
{
	static gsize once = 0;

	if (g_once_init_enter(&once)) {
		LfEffectRegistry *registry;

		registry = lf_effect_registry_get_default();
		g_assert_true(lf_effect_registry_register_type(registry, TEST_TYPE_FORTIFY, "test",
		                                               FALSE, NULL));
		g_assert_true(lf_effect_registry_register_type(registry, TEST_TYPE_SHIELD, "test",
		                                               FALSE, NULL));
		g_once_init_leave(&once, 1);
	}
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */

/* a player with health, magicka and its own hook bus */
static LfPlayer *
make_player(LfHookBus *hooks)
{
	LfPlayer *player;
	LfEntity *entity;
	LfCareer *career;

	player = lf_player_new(NULL, NULL);
	entity = LF_ENTITY(player);
	lf_entity_set_max_health(entity, 100);
	lf_entity_set_health(entity, 50);
	/* a career with spell points: Intelligence 50 x 2 = 100 magicka */
	career = lf_career_new();
	career->spell_point_multiplier_value = 2.0;
	lf_entity_set_career(entity, career);
	lf_career_unref(career);
	lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_INTELLIGENCE, 50);
	lf_entity_set_magicka(entity, 100);
	if (hooks != NULL)
		lf_entity_set_hook_bus(entity, hooks);
	return player;
}

/* a bundle of one effect */
static LfEffectBundle *
make_bundle(
	LfEntity        *caster,
	LfBundleType     type,
	LfEffectTarget   target,
	const gchar     *key,
	LfEffectSettings *settings
){
	g_autoptr(LfEffectBundleSettings) bundle = NULL;

	bundle = lf_effect_bundle_settings_new(type, target, LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(bundle, "Test Bundle");
	lf_effect_bundle_settings_add_effect(bundle, key, settings);
	return lf_effect_bundle_new(bundle, caster);
}

/* counts a signal's emissions (connected swapped) */
static void
count_signal(guint *counter)
{
	(*counter)++;
}

/* counts a hook point's emissions */
static gboolean
count_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(*(guint *)user_data)++;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* records                                                             */

static void
test_records(void)
{
	LfEffectSettings settings;
	LfEffectSettings back;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(LfEffectProperties) props = NULL;
	g_autoptr(LfEffectProperties) copy = NULL;
	g_autoptr(LfEnchantmentParam) a = NULL;
	g_autoptr(LfEnchantmentParam) b = NULL;
	g_autoptr(LfPotionRecipe) recipe = NULL;
	gint ingredients[] = { 42, 16, 62, 16 };
	gint reordered[] = { 62, 42, 16 };

	lf_effect_settings_init_default(&settings);
	g_assert_cmpint(settings.duration_per_level, ==, 1);
	g_assert_cmpint(settings.magnitude_plus_max, ==, 1);
	lf_effect_settings_set_magnitude(&settings, 5, 8, 1, 2, 3);
	value = g_variant_ref_sink(lf_effect_settings_to_variant(&settings));
	memset(&back, 0, sizeof(back));
	g_assert_true(lf_effect_settings_from_variant(&back, value));
	g_assert_true(lf_effect_settings_equal(&settings, &back));
	g_assert_false(lf_effect_settings_from_variant(&back, NULL));

	props = lf_effect_properties_new("Some-Key");
	g_assert_true(props->show_spell_icon);
	g_assert_cmpuint(props->allowed_targets, ==, LF_EFFECT_TARGET_CASTER);
	g_assert_cmpint(props->magic_skill, ==, LF_SKILL_NONE);
	lf_effect_properties_set_names(props, "Group", "Sub");
	copy = lf_effect_properties_copy(props);
	g_assert_cmpstr(copy->key, ==, "Some-Key");
	g_assert_cmpstr(copy->subgroup_name, ==, "Sub");
	g_assert_true(copy->group_name != props->group_name);

	a = lf_enchantment_param_new(5, NULL);
	b = lf_enchantment_param_new(5, "");
	g_assert_true(lf_enchantment_param_equal(a, b));
	g_free(b->custom_param);
	b->custom_param = g_strdup("mod");
	g_assert_false(lf_enchantment_param_equal(a, b));

	/* recipe keys ignore order and duplicates */
	lf_effect_settings_init_default(&settings);
	recipe = lf_potion_recipe_new("test", 50, &settings, ingredients, 4);
	g_assert_cmpint(recipe->ingredients[0], ==, 16);
	g_assert_cmpint(lf_potion_recipe_get_key(recipe), ==,
	                lf_potion_recipe_key_for_ingredients(reordered, 3));
	g_assert_cmpint(lf_potion_recipe_key_for_ingredients(NULL, 0), ==, 0);
	g_assert_cmpint(lf_potion_recipe_get_key(recipe), >, 0);
}

static void
test_bundle_settings_state(void)
{
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundleSettings) back = NULL;
	g_autoptr(LfEffectBundleSettings) copy = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectEntry *entry;
	LfEffectSettings s;

	settings = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_TOUCH,
	                                         LF_EFFECT_ELEMENT_FIRE);
	lf_effect_bundle_settings_set_name(settings, "Burn");
	lf_effect_settings_init_default(&s);
	lf_effect_settings_set_magnitude(&s, 4, 6, 1, 1, 2);
	entry = lf_effect_bundle_settings_add_effect(settings, LF_EFFECT_KEY_DAMAGE_HEALTH, &s);
	entry->enchantment_param = lf_enchantment_param_new(12, NULL);
	settings->standard_spell_index = 14;

	state = lf_effect_bundle_settings_save_state(settings);
	back = lf_effect_bundle_settings_new_from_state(state, &error);
	g_assert_no_error(error);
	g_assert_cmpint(back->target, ==, LF_EFFECT_TARGET_TOUCH);
	g_assert_cmpint(back->element, ==, LF_EFFECT_ELEMENT_FIRE);
	g_assert_cmpstr(back->name, ==, "Burn");
	g_assert_cmpint(back->standard_spell_index, ==, 14);
	g_assert_cmpuint(lf_effect_bundle_settings_get_effect_count(back), ==, 1);
	entry = lf_effect_bundle_settings_get_effect(back, 0);
	g_assert_cmpstr(entry->key, ==, LF_EFFECT_KEY_DAMAGE_HEALTH);
	g_assert_cmpint(entry->settings.magnitude_base_max, ==, 6);
	g_assert_nonnull(entry->enchantment_param);
	g_assert_cmpint(entry->enchantment_param->classic_param, ==, 12);

	copy = lf_effect_bundle_settings_copy(settings);
	g_assert_true(copy != settings);
	g_assert_cmpuint(lf_effect_bundle_settings_get_effect_count(copy), ==, 1);

	/* a bad nick is invalid data */
	bad = g_variant_ref_sink(g_variant_new_parsed("{'version': <1>, 'type': <'nope'>}"));
	g_assert_null(lf_effect_bundle_settings_new_from_state(bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* ------------------------------------------------------------------ */
/* registry                                                            */

static void
test_registry(void)
{
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfEffectProperties) props = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEffect) instance = NULL;
	g_autoptr(GPtrArray) group = NULL;
	g_auto(GStrv) keys = NULL;
	g_auto(GStrv) groups = NULL;
	LfEffectSettings settings;
	LfEffect *template;

	registry = lf_effect_registry_new_builtin();
	g_assert_true(lf_effect_registry_has_key(registry, LF_EFFECT_KEY_DAMAGE_HEALTH));
	g_assert_true(lf_effect_registry_has_key(registry, LF_EFFECT_KEY_HEAL_HEALTH));
	g_assert_cmpstr(lf_effect_registry_get_owner(registry, LF_EFFECT_KEY_HEAL_HEALTH), ==,
	                "builtin");

	/* classic keys map to the reference effects */
	template = lf_effect_registry_get_template_by_classic_key(
		registry, lf_magic_make_classic_key(4, 0, LF_MAGIC_FAMILY_SPELLS));
	g_assert_nonnull(template);
	g_assert_cmpstr(lf_effect_get_key(template), ==, LF_EFFECT_KEY_DAMAGE_HEALTH);
	{
		g_autofree gchar *display = NULL;

		display = lf_effect_get_display_name(template);
		g_assert_cmpstr(display, ==, "Damage Health");
	}

	/* duplicates are refused, replacement allowed */
	g_assert_false(lf_effect_registry_register_type(registry,
	               G_OBJECT_TYPE(template), NULL, FALSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_true(lf_effect_registry_register_type(registry, G_OBJECT_TYPE(template), "again",
	                                               TRUE, &error));
	g_assert_no_error(error);
	g_assert_false(lf_effect_registry_register_type(registry, LF_TYPE_EFFECT, NULL, FALSE,
	                                                &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* multi-variant types register one template per variant */
	g_assert_true(lf_effect_registry_register_type(registry, TEST_TYPE_VARIANT, "variants",
	                                               FALSE, &error));
	g_assert_true(lf_effect_registry_has_key(registry, "Test-Element-0"));
	g_assert_true(lf_effect_registry_has_key(registry, "Test-Element-1"));
	template = lf_effect_registry_get_template_by_classic_key(
		registry, lf_magic_make_classic_key(200, 1, LF_MAGIC_FAMILY_SPELLS));
	g_assert_cmpstr(lf_effect_get_key(template), ==, "Test-Element-1");
	lf_effect_settings_init_default(&settings);
	settings.duration_base = 9;
	instance = lf_effect_registry_instantiate(registry, "Test-Element-1", &settings);
	g_assert_cmpstr(lf_effect_get_key(instance), ==, "Test-Element-1");
	g_assert_cmpint(lf_effect_get_settings(instance)->duration_base, ==, 9);
	g_assert_true(lf_effect_get_manager(instance) == NULL);
	g_assert_cmpuint(lf_effect_registry_unregister_owner(registry, "variants"), ==, 2);
	g_assert_false(lf_effect_registry_has_key(registry, "Test-Element-0"));
	g_assert_null(lf_effect_registry_get_template_by_classic_key(
		registry, lf_magic_make_classic_key(200, 1, LF_MAGIC_FAMILY_SPELLS)));

	/* scripted effects */
	props = lf_effect_properties_new("Script-Glow");
	lf_effect_properties_set_names(props, "Glow", NULL);
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	g_assert_true(lf_effect_registry_register_scripted(registry, props, "mod-x", FALSE, &error));
	g_assert_no_error(error);
	g_clear_object(&instance);
	instance = lf_effect_registry_instantiate(registry, "Script-Glow", NULL);
	g_assert_true(LF_IS_SCRIPTED_EFFECT(instance));
	g_assert_cmpstr(lf_effect_get_properties(instance)->group_name, ==, "Glow");

	/* group queries for the spellmaker */
	groups = lf_effect_registry_get_group_names(registry, LF_MAGIC_STATION_SPELLMAKER);
	g_assert_true(g_strv_contains((const gchar * const *)groups, "Damage"));
	g_assert_true(g_strv_contains((const gchar * const *)groups, "Glow"));
	/* the effect units add Heal-Fatigue and Heal-SpellPoints (U5.2a) */
	group = lf_effect_registry_get_templates_in_group(registry, "Heal",
	                                                  LF_MAGIC_STATION_POTION_MAKER);
	g_assert_cmpuint(group->len, >=, 1);
	{
		gboolean found;
		guint i;

		found = FALSE;
		for (i = 0; i < group->len; i++)
			found = found || g_strcmp0(lf_effect_get_key(LF_EFFECT(g_ptr_array_index(group, i))),
			                           LF_EFFECT_KEY_HEAL_HEALTH) == 0;
		g_assert_true(found);
	}
	keys = lf_effect_registry_get_keys(registry);
	g_assert_true(g_strv_contains((const gchar * const *)keys, LF_EFFECT_KEY_DAMAGE_HEALTH));
	g_assert_cmpint(g_strcmp0(keys[0], keys[1]), <, 0);

	g_assert_cmpuint(lf_effect_registry_unregister_owner(registry, "mod-x"), ==, 1);
	g_assert_null(lf_effect_registry_instantiate(registry, "Script-Glow", NULL));
}

static void
test_recipes(void)
{
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfPotionRecipe) recipe = NULL;
	g_autoptr(GArray) keys = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectSettings settings;
	gint ingredients[] = { 62, 16, 65, 42 };
	gint key;

	registry = lf_effect_registry_new_builtin();
	lf_effect_settings_init_default(&settings);
	recipe = lf_potion_recipe_new("test-heal", 50, &settings, ingredients, 4);
	key = lf_potion_recipe_get_key(recipe);
	g_assert_true(lf_effect_registry_add_recipe(registry, LF_EFFECT_KEY_HEAL_HEALTH, recipe,
	                                            &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_effect_registry_get_recipe(registry, key)->effect_key, ==,
	                LF_EFFECT_KEY_HEAL_HEALTH);
	g_assert_cmpstr(lf_effect_get_key(lf_effect_registry_get_recipe_effect(registry, key)), ==,
	                LF_EFFECT_KEY_HEAL_HEALTH);
	keys = lf_effect_registry_get_recipe_keys(registry);
	g_assert_cmpuint(keys->len, ==, 1);

	/* the same ingredients cannot brew two potions; unknown effects fail */
	g_assert_false(lf_effect_registry_add_recipe(registry, LF_EFFECT_KEY_DAMAGE_HEALTH, recipe,
	                                             &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_false(lf_effect_registry_add_recipe(registry, "Nope", recipe, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_classic_spells(void)
{
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(LfEffectBundleSettings) spark = NULL;
	g_autoptr(LfEffectBundleSettings) balm = NULL;
	g_autoptr(GError) error = NULL;
	const LfEffectEntry *entry;
	const LfSpellRecord *record;

	registry = lf_effect_registry_new_builtin();
	spells = lf_tm5_spells();
	lf_effect_registry_set_standard_spells(registry, spells);
	g_assert_nonnull(lf_effect_registry_get_classic_spell(registry, LF_TM5_SPELL_SPARK));

	spark = lf_effect_registry_classic_spell_settings(registry, LF_TM5_SPELL_SPARK, &error);
	g_assert_no_error(error);
	g_assert_cmpint(spark->target, ==, LF_EFFECT_TARGET_SINGLE_AT_RANGE);
	g_assert_cmpint(spark->element, ==, LF_EFFECT_ELEMENT_SHOCK);
	g_assert_cmpint(spark->bundle_type, ==, LF_BUNDLE_TYPE_SPELL);
	g_assert_cmpstr(spark->name, ==, "Invented Spark");
	g_assert_cmpint(spark->standard_spell_index, ==, LF_TM5_SPELL_SPARK);
	g_assert_cmpuint(lf_effect_bundle_settings_get_effect_count(spark), ==, 1);
	entry = lf_effect_bundle_settings_get_effect(spark, 0);
	g_assert_cmpstr(entry->key, ==, LF_EFFECT_KEY_DAMAGE_HEALTH);
	g_assert_cmpint(entry->settings.magnitude_base_min, ==, 5);
	g_assert_cmpint(entry->settings.magnitude_plus_max, ==, 1);
	/* no duration support: the duration keeps the defaults */
	g_assert_cmpint(entry->settings.duration_base, ==, 1);

	balm = lf_effect_registry_classic_spell_settings(registry, LF_TM5_SPELL_BALM, &error);
	g_assert_no_error(error);
	g_assert_cmpint(balm->target, ==, LF_EFFECT_TARGET_CASTER);

	/* a spell without implemented effects, an unknown id */
	g_assert_null(lf_effect_registry_classic_spell_settings(registry, LF_TM5_SPELL_UNKNOWN,
	                                                        &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	record = lf_effect_registry_get_classic_spell(registry, LF_TM5_SPELL_UNKNOWN);
	g_assert_false(lf_effect_registry_all_effects_implemented(registry, record));
	g_assert_null(lf_effect_registry_classic_spell_settings(registry, 250, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* ------------------------------------------------------------------ */
/* formulas                                                            */

static void
test_formulas(void)
{
	g_autoptr(LfEffectBundleSettings) bundle = NULL;
	LfEffectRegistry *registry;
	LfEffectSettings settings;
	LfEffectTarget target;
	LfEffectElement element;
	guint group;
	guint subgroup;
	guint family;
	gint gold;
	gint points;

	/* classic keys */
	g_assert_cmpint(lf_magic_make_classic_key(10, 8, LF_MAGIC_FAMILY_SPELLS), ==, (10 << 8) + 8);
	lf_magic_reverse_classic_key(lf_magic_make_classic_key(26, 255, 1), &group, &subgroup,
	                             &family);
	g_assert_cmpuint(group, ==, 26);
	g_assert_cmpuint(subgroup, ==, 255);
	g_assert_cmpuint(family, ==, 1);
	g_assert_true(lf_effect_target_from_classic(4, &target));
	g_assert_cmpint(target, ==, LF_EFFECT_TARGET_AREA_AT_RANGE);
	g_assert_false(lf_effect_target_from_classic(5, &target));
	g_assert_true(lf_effect_element_from_classic(3, &element));
	g_assert_cmpint(element, ==, LF_EFFECT_ELEMENT_SHOCK);
	g_assert_false(lf_effect_element_from_classic(-1, &element));

	/* target multipliers */
	g_assert_cmpint(lf_magic_apply_target_cost_multiplier(100, LF_EFFECT_TARGET_CASTER), ==, 100);
	g_assert_cmpint(lf_magic_apply_target_cost_multiplier(100, LF_EFFECT_TARGET_TOUCH), ==, 100);
	g_assert_cmpint(lf_magic_apply_target_cost_multiplier(100, LF_EFFECT_TARGET_SINGLE_AT_RANGE),
	                ==, 150);
	g_assert_cmpint(lf_magic_apply_target_cost_multiplier(100, LF_EFFECT_TARGET_AREA_AROUND_CASTER),
	                ==, 200);
	g_assert_cmpint(lf_magic_apply_target_cost_multiplier(100, LF_EFFECT_TARGET_AREA_AT_RANGE),
	                ==, 250);

	/* Damage-Health 5-5 + 1-1 per 1: 20 x 5 + 28 x 1 = 128 gold; skill 0:
	 * 128 x 110 / 400 = 35 points; at range x1.5 */
	registry = lf_effect_registry_get_default();
	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_magnitude(&settings, 5, 5, 1, 1, 1);
	lf_magic_effect_costs(lf_effect_get_properties(
		lf_effect_registry_get_template(registry, LF_EFFECT_KEY_DAMAGE_HEALTH)),
		&settings, NULL, &gold, &points);
	g_assert_cmpint(gold, ==, 128);
	g_assert_cmpint(points, ==, 35);
	bundle = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_SINGLE_AT_RANGE,
	                                       LF_EFFECT_ELEMENT_FIRE);
	lf_effect_bundle_settings_add_effect(bundle, LF_EFFECT_KEY_DAMAGE_HEALTH, &settings);
	lf_effect_bundle_settings_add_effect(bundle, "Not-Registered", &settings);
	lf_magic_total_costs(registry, bundle, NULL, &gold, &points);
	g_assert_cmpint(gold, ==, 192);
	g_assert_cmpint(points, ==, 52);

	/* the floor of 5 points, and the minimum casting cost flag */
	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_magnitude(&settings, 0, 0, 0, 0, 1);
	g_clear_pointer(&bundle, lf_effect_bundle_settings_unref);
	bundle = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                       LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_add_effect(bundle, LF_EFFECT_KEY_HEAL_HEALTH, &settings);
	lf_magic_total_costs(registry, bundle, NULL, NULL, &points);
	g_assert_cmpint(points, ==, LF_EFFECT_MANAGER_MIN_CAST_COST);

	/* an effect without components (Teleport) costs the fudge */
	{
		g_autoptr(LfEffectProperties) bare = NULL;

		bare = lf_effect_properties_new("Bare");
		lf_magic_effect_costs(bare, &settings, NULL, &gold, &points);
		g_assert_cmpint(gold, ==, 160 + 60 + 100);
		g_assert_cmpint(points, ==, 320 * 110 / 400);
	}

	/* cast sounds */
	g_assert_cmpint(lf_magic_cast_sound(LF_EFFECT_ELEMENT_MAGIC), ==, 349);
	g_assert_cmpint(lf_magic_cast_sound(LF_EFFECT_ELEMENT_COLD), ==, 353);
	g_assert_cmpint(lf_magic_cast_sound(LF_EFFECT_ELEMENT_NONE), ==, -1);
}

static void
test_saving_throw(void)
{
	g_autoptr(LfPlayer) target = NULL;
	g_autoptr(LfRandom) random = NULL;
	guint i;

	target = make_player(NULL);
	random = lf_random_new(7);
	for (i = 0; i < 50; i++) {
		gint percent;

		percent = lf_magic_saving_throw(LF_RESIST_ELEMENT_FIRE,
		                                LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FIRE),
		                                LF_ENTITY(target), 0, random);
		g_assert_cmpint(percent, >=, 0);
		g_assert_cmpint(percent, <=, 100);
	}
	/* a modifier of 100 is perfect immunity */
	g_assert_cmpint(lf_magic_saving_throw(LF_RESIST_ELEMENT_MAGIC,
	                                      LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_MAGIC),
	                                      LF_ENTITY(target), 100, random), ==, 0);
	g_assert_cmpint(lf_magic_caster_level(NULL, NULL), ==, 1);
	lf_entity_set_level(LF_ENTITY(target), 7);
	g_assert_cmpint(lf_magic_caster_level(LF_ENTITY(target), NULL), ==, 7);
}

/* ------------------------------------------------------------------ */
/* the manager                                                         */

static void
test_heal_self(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;
	LfLiveBundle *live;
	guint started;
	guint ended;

	hooks = lf_hook_bus_new();
	started = 0;
	ended = 0;
	lf_hook_bus_connect(hooks, LF_HOOK_EFFECT_STARTED, count_hook, &started, NULL, 0);
	lf_hook_bus_connect(hooks, LF_HOOK_EFFECT_ENDED, count_hook, &ended, NULL, 0);

	player = make_player(hooks);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	g_assert_true(lf_effect_manager_get_entity(manager) == LF_ENTITY(player));
	g_assert_true(lf_effect_manager_is_player(manager));
	g_assert_true(lf_effect_manager_get_registry(manager) == lf_effect_registry_get_default());

	/* Heal-Health 3-3 + 2-2 per 1 at level 1: 5 health at once */
	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_magnitude(&settings, 3, 3, 2, 2, 1);
	bundle = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                     LF_EFFECT_KEY_HEAL_HEALTH, &settings);
	live = lf_effect_manager_assign_bundle(manager, bundle, LF_ASSIGN_FLAGS_NONE);
	g_assert_nonnull(live);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 55);
	g_assert_cmpuint(started, ==, 1);
	g_assert_cmpuint(lf_effect_manager_get_effect_count(manager), ==, 1);
	g_assert_true(lf_effect_manager_has_effect(manager, LF_EFFECT_KEY_HEAL_HEALTH));
	g_assert_cmpstr(lf_live_bundle_get_name(live), ==, "Test Bundle");
	g_assert_true(lf_live_bundle_get_caster(live) == LF_ENTITY(player));

	/* an instant effect: the next round finds no rounds and removes it */
	lf_effect_manager_magic_round(manager);
	g_assert_cmpuint(lf_effect_manager_get_bundle_count(manager), ==, 0);
	g_assert_cmpuint(ended, ==, 1);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 55);
}

static void
test_damage_other(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectSettings settings;
	gint health;

	caster = make_player(NULL);
	target = make_player(NULL);
	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_magnitude(&settings, 10, 10, 0, 0, 1);
	bundle = make_bundle(LF_ENTITY(caster), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_TOUCH,
	                     LF_EFFECT_KEY_DAMAGE_HEALTH, &settings);
	lf_effect_manager_receive_spell(lf_entity_get_effects(LF_ENTITY(target)), bundle);
	/* the saving throw may lower the damage, never raise it */
	health = lf_entity_get_health(LF_ENTITY(target));
	g_assert_cmpint(health, >=, 40);
	g_assert_cmpint(health, <=, 50);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(caster)), ==, 50);
}

static void
test_rounds_and_mods(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;
	LfEffect *effect;
	gint strength;
	gint max_magicka;

	register_test_types();
	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	strength = lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH);
	max_magicka = lf_entity_get_max_magicka(LF_ENTITY(player));

	/* 3 rounds: the start round leaves 2 */
	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_duration(&settings, 3, 0, 1);
	bundle = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                     "Test-Fortify", &settings);
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, bundle, LF_ASSIGN_FLAGS_NONE));
	effect = lf_effect_manager_find_effect(manager, "Test-Fortify");
	g_assert_cmpint(lf_effect_get_rounds_remaining(effect), ==, 2);

	/* the tick sums modifiers and constant state */
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==,
	                strength + 10);
	g_assert_cmpint(lf_entity_get_permanent_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH),
	                ==, strength);
	g_assert_cmpint(lf_effect_manager_get_skill_mod(manager, LF_SKILL_ARCHERY), ==, -5);
	g_assert_cmpint(lf_effect_manager_get_resistance_mod(manager, LF_RESIST_ELEMENT_FIRE), ==, 7);
	g_assert_true(lf_effect_manager_has_flag(manager, LF_ENTITY_EFFECT_FLAGS_SILENCED));
	g_assert_cmpint(lf_entity_get_max_magicka(LF_ENTITY(player)), ==, max_magicka + 20);
	g_assert_true(lf_effect_manager_has_damaged_skills(manager));
	g_assert_false(lf_effect_manager_has_damaged_attributes(manager));

	/* silenced: no spell gets ready */
	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                      LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_add_effect(spell, LF_EFFECT_KEY_HEAL_HEALTH, NULL);
	g_assert_false(lf_effect_manager_set_ready_spell(manager, spell, FALSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* two more rounds run, the third ends it */
	lf_effect_manager_magic_round(manager);
	lf_effect_manager_magic_round(manager);
	/* spell bundles: the player's Passive-Specials (U5.2c) joins at the update */
	g_assert_cmpint(lf_effect_get_rounds_remaining(effect), ==, 0);
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_SPELL), ==, 1);
	lf_effect_manager_magic_round(manager);
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_SPELL), ==, 0);
	lf_effect_manager_update(manager, 0.1);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==,
	                strength);
	g_assert_false(lf_effect_manager_has_flag(manager, LF_ENTITY_EFFECT_FLAGS_SILENCED));
	g_assert_cmpint(lf_entity_get_max_magicka(LF_ENTITY(player)), ==, max_magicka);
}

static void
test_incumbent(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEffectBundle) first = NULL;
	g_autoptr(LfEffectBundle) second = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;
	LfEffect *shield;

	register_test_types();
	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));

	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_duration(&settings, 5, 0, 1);
	first = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                    "Test-Shield", &settings);
	second = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                     "Test-Shield", &settings);
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, first, LF_ASSIGN_FLAGS_NONE));
	shield = lf_effect_manager_find_incumbent(manager, "Test-Shield");
	g_assert_nonnull(shield);
	g_assert_true(lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(shield)));
	g_assert_cmpint(lf_effect_get_rounds_remaining(shield), ==, 4);

	/* the second instance folds its rounds into the incumbent */
	g_assert_null(lf_effect_manager_assign_bundle(manager, second, LF_ASSIGN_FLAGS_NONE));
	g_assert_cmpuint(lf_effect_manager_get_bundle_count(manager), ==, 1);
	g_assert_cmpint(lf_effect_get_rounds_remaining(shield), ==, 9);

	/* ending the incumbent removes it at the next round */
	g_assert_true(lf_effect_manager_end_incumbent(manager, "Test-Shield"));
	lf_effect_manager_magic_round(manager);
	g_assert_cmpuint(lf_effect_manager_get_bundle_count(manager), ==, 0);
}

static void
test_cures_and_keys(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEffectBundle) disease = NULL;
	g_autoptr(LfEffectBundle) spell = NULL;
	LfEffectManager *manager;

	register_test_types();
	g_assert_cmpstr(lf_disease_get_effect_key(LF_DISEASE_WITCHES_POX), ==, "Disease-WitchesPox");
	g_assert_cmpstr(lf_disease_get_effect_key(LF_DISEASE_WIZARD_FEVER), ==,
	                "Disease-WizardFever");
	g_assert_null(lf_disease_get_effect_key(LF_DISEASE_NONE));
	g_assert_cmpstr(lf_poison_get_effect_key(LF_POISON_NUX_VOMICA), ==, "Poison-Nux_Vomica");
	g_assert_cmpstr(lf_poison_get_effect_key(LF_POISON_AEGROTAT), ==, "Poison-Aegrotat");
	g_assert_null(lf_poison_get_effect_key(LF_POISON_NONE));

	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	disease = lf_effect_manager_create_disease(manager, LF_DISEASE_PLAGUE);
	g_assert_cmpint(lf_effect_bundle_get_settings(disease)->bundle_type, ==,
	                LF_BUNDLE_TYPE_DISEASE);
	g_assert_cmpstr(lf_effect_bundle_settings_get_effect(lf_effect_bundle_get_settings(disease),
	                                                     0)->key, ==, "Disease-Plague");

	/* a "disease" bundle of a registered effect is cured as one */
	spell = lf_effect_manager_create_bundle_for_key(manager, LF_BUNDLE_TYPE_DISEASE,
	                                                "Test-Fortify");
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, spell, LF_ASSIGN_FLAGS_NONE));
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_DISEASE), ==, 1);
	lf_entity_set_health(LF_ENTITY(player), 10);
	lf_effect_manager_cure_all(manager);
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==,
	                lf_entity_get_max_health(LF_ENTITY(player)));
	g_assert_false(lf_effect_manager_has_vampirism(manager));
	g_assert_false(lf_effect_manager_has_lycanthropy(manager));
}

static void
test_save_restore(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfPlayer) loaded = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;
	LfEffect *effect;

	register_test_types();
	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_duration(&settings, 6, 0, 1);
	bundle = make_bundle(LF_ENTITY(player), LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                     "Test-Fortify", &settings);
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, bundle, LF_ASSIGN_FLAGS_NONE));
	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_TOUCH,
	                                      LF_EFFECT_ELEMENT_COLD);
	lf_effect_bundle_settings_set_name(spell, "Chill");
	lf_effect_bundle_settings_add_effect(spell, LF_EFFECT_KEY_DAMAGE_HEALTH, NULL);
	lf_spellbook_add_spell(lf_entity_get_spellbook(LF_ENTITY(player)), spell);

	state = lf_entity_save_state(LF_ENTITY(player));
	loaded = lf_player_new(NULL, NULL);
	g_assert_true(lf_entity_restore_state(LF_ENTITY(loaded), state, NULL, &error));
	g_assert_no_error(error);
	manager = lf_entity_get_effects(LF_ENTITY(loaded));
	effect = lf_effect_manager_find_effect(manager, "Test-Fortify");
	g_assert_nonnull(effect);
	g_assert_cmpint(lf_effect_get_rounds_remaining(effect), ==, 5);
	g_assert_cmpint(lf_effect_get_stat_mod(effect, LF_ATTRIBUTE_STRENGTH), ==, 10);
	g_assert_cmpint(lf_effect_get_settings(effect)->duration_base, ==, 6);
	g_assert_true(lf_effect_get_manager(effect) == manager);
	g_assert_cmpuint(lf_spellbook_get_count(lf_entity_get_spellbook(LF_ENTITY(loaded))), ==, 1);
	g_assert_cmpint(lf_spellbook_find(lf_entity_get_spellbook(LF_ENTITY(loaded)), "chill"), ==, 0);

	/* a broken effects state changes nothing */
	bad = g_variant_ref_sink(g_variant_new_parsed("[{'type': <'spell'>}]"));
	g_assert_false(lf_effect_manager_restore_state(manager, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpuint(lf_effect_manager_get_bundle_count(manager), ==, 1);
}

static gboolean
deny_cast(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	return FALSE;
}

static void
test_ready_and_cast(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEffectBundleSettings) heal = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;
	guint released;
	guint deny;

	hooks = lf_hook_bus_new();
	player = make_player(hooks);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	released = 0;
	g_signal_connect_swapped(manager, "spell-released", G_CALLBACK(count_signal), &released);

	/* Heal-Health 1-1 + 1-1 per 1: 20 + 28 = 48 gold, 13 points at
	 * Restoration 0 (costs use the caster's school skill) */
	lf_entity_set_skill(LF_ENTITY(player), LF_SKILL_RESTORATION, 0);
	lf_effect_settings_init_default(&settings);
	heal = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                     LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(heal, "Mend");
	lf_effect_bundle_settings_add_effect(heal, LF_EFFECT_KEY_HEAL_HEALTH, &settings);

	/* not enough spell points */
	lf_entity_set_magicka(LF_ENTITY(player), 0);
	g_assert_false(lf_effect_manager_set_ready_spell(manager, heal, FALSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_effect_manager_get_ready_spell(manager));
	g_assert_false(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* free spells need no points */
	g_assert_true(lf_effect_manager_set_ready_spell(manager, heal, TRUE, &error));
	g_assert_cmpint(lf_effect_manager_get_ready_spell_cost(manager), ==, 0);
	lf_effect_manager_abort_ready_spell(manager);
	g_assert_null(lf_effect_manager_get_ready_spell(manager));

	/* a spell-cast veto keeps the points and the ready spell */
	g_assert_cmpint(lf_entity_get_max_magicka(LF_ENTITY(player)), ==, 100);
	lf_entity_set_magicka(LF_ENTITY(player), 13);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, heal, FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_effect_manager_get_ready_spell_cost(manager), ==, 13);
	deny = lf_hook_bus_connect(hooks, LF_HOOK_SPELL_CAST, deny_cast, NULL, NULL, 0);
	g_assert_false(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(player)), ==, 13);
	g_assert_nonnull(lf_effect_manager_get_ready_spell(manager));
	lf_hook_bus_disconnect(hooks, deny);

	/* the cast pays, heals (released at once without a session) and
	 * becomes the last spell */
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(player)), ==, 0);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 52);
	g_assert_false(lf_effect_manager_is_cast_in_progress(manager));
	g_assert_null(lf_effect_manager_get_ready_spell(manager));
	g_assert_nonnull(lf_effect_manager_get_last_spell(manager));
	g_assert_cmpstr(lf_effect_bundle_get_settings(lf_effect_manager_get_last_spell(manager))->name,
	                ==, "Mend");
	g_assert_cmpuint(released, ==, 1);

	/* recast readies it again (and is refused without points) */
	g_assert_false(lf_effect_manager_recast_last_spell(manager, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* ------------------------------------------------------------------ */
/* spellbook and magic                                                 */

static void
test_spellbook(void)
{
	g_autoptr(LfSpellbook) book = NULL;
	g_autoptr(LfEffectBundleSettings) a = NULL;
	g_autoptr(LfEffectBundleSettings) b = NULL;
	g_autoptr(LfSpellbook) back = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;

	book = lf_spellbook_new();
	a = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                  LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(a, "First");
	lf_effect_bundle_settings_add_effect(a, LF_EFFECT_KEY_HEAL_HEALTH, NULL);
	a->standard_spell_index = 97;
	b = lf_effect_bundle_settings_copy(a);
	lf_effect_bundle_settings_set_name(b, "Second");
	b->standard_spell_index = -1;
	lf_spellbook_add_spell(book, a);
	lf_spellbook_add_spell(book, b);
	g_assert_cmpuint(lf_spellbook_get_count(book), ==, 2);
	g_assert_cmpint(lf_spellbook_find(book, "SECOND"), ==, 1);
	g_assert_cmpint(lf_spellbook_find_standard(book, 97), ==, 0);
	g_assert_true(lf_spellbook_move_spell(book, 1, 0));
	g_assert_cmpstr(lf_spellbook_get_spell(book, 0)->name, ==, "Second");

	state = lf_spellbook_save_state(book);
	back = lf_spellbook_new();
	g_assert_true(lf_spellbook_restore_state(back, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_spellbook_get_count(back), ==, 2);
	g_assert_cmpstr(lf_spellbook_get_spell(back, 1)->name, ==, "First");
	g_assert_true(lf_spellbook_remove_spell(back, 0));
	g_assert_false(lf_spellbook_remove_spell(back, 5));
	lf_spellbook_clear(back);
	g_assert_cmpuint(lf_spellbook_get_count(back), ==, 0);
}

static void
test_starting_spells(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfMagic) magic = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GArray) ids = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEffectBundleSettings) bundle = NULL;
	LfCareer *career;

	config = lf_config_new();
	magic = lf_magic_new(config, NULL, NULL);
	g_assert_null(lf_magic_get_spells(magic));
	spells = lf_tm5_spells();
	lf_magic_set_spells(magic, spells);
	g_assert_true(lf_magic_get_spells(magic) == spells);

	/* the classic Spellsword set (DFU StartingSpells.txt) */
	ids = lf_magic_get_starting_spell_ids(magic, 1, NULL);
	g_assert_cmpuint(ids->len, ==, 3);
	g_assert_cmpint(g_array_index(ids, gint, 0), ==, 8);
	g_assert_cmpint(g_array_index(ids, gint, 1), ==, 44);
	g_assert_cmpint(g_array_index(ids, gint, 2), ==, 37);
	g_clear_pointer(&ids, g_array_unref);
	ids = lf_magic_get_starting_spell_ids(magic, 7, NULL);
	g_assert_cmpuint(ids->len, ==, 0);
	g_clear_pointer(&ids, g_array_unref);

	/* only 8 converts with the fixture's spells and the reference effects */
	player = lf_player_new(NULL, NULL);
	g_assert_cmpuint(lf_magic_assign_starting_spells(magic, LF_ENTITY(player), 1), ==, 1);
	g_assert_cmpint(lf_spellbook_find_standard(lf_entity_get_spellbook(LF_ENTITY(player)),
	                                           LF_TM5_SPELL_SPARK), ==, 0);

	/* a custom class with a destruction primary skill uses the Spellsword set */
	career = lf_career_new();
	career->primary_skills[0] = LF_SKILL_DESTRUCTION;
	ids = lf_magic_get_starting_spell_ids(magic, -1, career);
	g_assert_cmpuint(ids->len, ==, 3);
	g_clear_pointer(&ids, g_array_unref);
	career->primary_skills[0] = LF_SKILL_ARCHERY;
	ids = lf_magic_get_starting_spell_ids(magic, -1, career);
	g_assert_cmpuint(ids->len, ==, 0);
	lf_career_unref(career);

	bundle = lf_magic_create_spell_bundle(magic, LF_EFFECT_KEY_HEAL_HEALTH,
	                                      LF_EFFECT_ELEMENT_MAGIC, NULL);
	g_assert_cmpstr(bundle->name, ==, "Heal Health");
	g_assert_cmpint(bundle->target, ==, LF_EFFECT_TARGET_CASTER);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/magic/records", test_records);
	g_test_add_func("/magic/bundle-settings-state", test_bundle_settings_state);
	g_test_add_func("/magic/registry", test_registry);
	g_test_add_func("/magic/recipes", test_recipes);
	g_test_add_func("/magic/classic-spells", test_classic_spells);
	g_test_add_func("/magic/formulas", test_formulas);
	g_test_add_func("/magic/saving-throw", test_saving_throw);
	g_test_add_func("/magic/manager/heal-self", test_heal_self);
	g_test_add_func("/magic/manager/damage-other", test_damage_other);
	g_test_add_func("/magic/manager/rounds-and-mods", test_rounds_and_mods);
	g_test_add_func("/magic/manager/incumbent", test_incumbent);
	g_test_add_func("/magic/manager/cures-and-keys", test_cures_and_keys);
	g_test_add_func("/magic/manager/save-restore", test_save_restore);
	g_test_add_func("/magic/manager/ready-and-cast", test_ready_and_cast);
	g_test_add_func("/magic/spellbook", test_spellbook);
	g_test_add_func("/magic/starting-spells", test_starting_spells);
	return g_test_run();
}
