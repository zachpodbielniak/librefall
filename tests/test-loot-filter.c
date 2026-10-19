/*
 * test-loot-filter.c - the loot filter: rules, order, safety, YAML, the loot system (M21, U21.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: items come from the synthetic templates (fixtures/
 * lf-test-items.c), profile files go to a temporary directory, and the
 * loot system runs without a world.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "items/lf-items-private.h"
#include "fixtures/lf-test-items.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfItem *
make_weapon(
	LfItemTemplateTable *templates,
	gint                 group_index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_weapon(templates, group_index, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static LfItem *
make_armor(
	LfItemTemplateTable *templates,
	gint                 group_index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_armor(templates, group_index, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static LfItem *
make_item(
	LfItemTemplateTable *templates,
	LfItemGroup          group,
	gint                 index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new(templates, group, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* a rule from YAML text (asserts on failure) */
static LfLootRule *
rule_from(const gchar *yaml)
{
	g_autoptr(GError) error = NULL;
	LfLootRule *rule;

	rule = lf_loot_rule_new_from_yaml(yaml, &error);
	g_assert_no_error(error);
	g_assert_nonnull(rule);
	return rule;
}

/* an enabled filter with the given rules (YAML texts) and default action */
static LfLootFilter *
filter_with(
	LfLootAction  default_action,
	const gchar  *first,
	...
){
	LfLootFilter *filter;
	va_list args;
	const gchar *yaml;

	filter = lf_loot_filter_new("test");
	lf_loot_filter_set_enabled(filter, TRUE);
	lf_loot_filter_set_default_action(filter, default_action);
	va_start(args, first);
	for (yaml = first; yaml != NULL; yaml = va_arg(args, const gchar *)) {
		g_autoptr(LfLootRule) rule = rule_from(yaml);

		lf_loot_filter_add_rule(filter, rule);
	}
	va_end(args);
	return filter;
}

/* the action the filter picks for an item */
static LfLootAction
action_of(
	LfLootFilter *filter,
	LfItem       *item
){
	g_autoptr(LfLootDecision) decision = NULL;

	decision = lf_loot_filter_evaluate(filter, item);
	return decision->action;
}

/* whether a single rule (YAML) matches an item */
static gboolean
rule_matches(
	LfLootFilter *filter,
	const gchar  *yaml,
	LfItem       *item
){
	g_autoptr(LfLootRule) rule = rule_from(yaml);

	return lf_loot_filter_rule_matches(filter, rule, item);
}

static gboolean
test_func_yes(
	LfItem   *item,
	gpointer  user_data
){
	(void)item;
	(*(guint *)user_data)++;
	return TRUE;
}

static gboolean
test_func_junk(
	LfItem   *item,
	gpointer  user_data
){
	(void)user_data;
	return lf_item_is_junk(item);
}

/* =========================================================================
 * Classification
 * ========================================================================= */

static void
test_classify(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) shirt = NULL;
	g_autoptr(LfItem) gem = NULL;
	g_autoptr(LfItem) herb = NULL;
	g_autoptr(LfItem) ore = NULL;
	g_autoptr(LfItem) book = NULL;
	g_autoptr(LfItem) map = NULL;
	g_autoptr(LfItem) chair = NULL;
	g_autoptr(LfItem) draught = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) quest = NULL;
	g_autoptr(LfItem) marked = NULL;
	LfLootSlot slot;

	templates = lf_ti_template_table();
	sword = make_weapon(templates, 7, 1);
	cuirass = make_armor(templates, 0, 0x0201);
	shirt = make_item(templates, LF_ITEM_GROUP_MENS_CLOTHING, 0);
	gem = make_item(templates, LF_ITEM_GROUP_GEMS, 0);
	herb = make_item(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);
	ore = make_item(templates, LF_ITEM_GROUP_METAL_INGREDIENTS, 0);
	book = make_item(templates, LF_ITEM_GROUP_BOOKS, 0);
	map = make_item(templates, LF_ITEM_GROUP_MAPS, 0);
	chair = make_item(templates, LF_ITEM_GROUP_FURNITURE, 0);
	draught = make_item(templates, LF_ITEM_GROUP_DRUGS, 0);
	gold = lf_item_new_gold(templates, 40);
	quest = make_item(templates, LF_ITEM_GROUP_MISC_ITEMS, 0);
	marked = make_item(templates, LF_ITEM_GROUP_GEMS, 1);

	g_assert_cmpint(lf_loot_classify_item(sword), ==, LF_LOOT_KIND_WEAPON);
	g_assert_cmpint(lf_loot_classify_item(cuirass), ==, LF_LOOT_KIND_ARMOR);
	g_assert_cmpint(lf_loot_classify_item(shirt), ==, LF_LOOT_KIND_CLOTHING);
	g_assert_cmpint(lf_loot_classify_item(gem), ==, LF_LOOT_KIND_GEM);
	g_assert_cmpint(lf_loot_classify_item(herb), ==, LF_LOOT_KIND_INGREDIENT);
	/* gaps: the smith's metals are the profession-material kind */
	g_assert_cmpint(lf_loot_classify_item(ore), ==, LF_LOOT_KIND_MATERIAL);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_LOOT_KIND, (gint)LF_LOOT_KIND_MATERIAL), ==, "material");
	g_assert_cmpint(lf_loot_classify_item(book), ==, LF_LOOT_KIND_BOOK);
	g_assert_cmpint(lf_loot_classify_item(map), ==, LF_LOOT_KIND_MAP);
	g_assert_cmpint(lf_loot_classify_item(chair), ==, LF_LOOT_KIND_DECOR);
	g_assert_cmpint(lf_loot_classify_item(draught), ==, LF_LOOT_KIND_POTION);
	g_assert_cmpint(lf_loot_classify_item(gold), ==, LF_LOOT_KIND_GOLD);
	g_assert_cmpint(lf_loot_classify_item(quest), ==, LF_LOOT_KIND_MISC);

	/* a quest uid makes any item a quest item, and protects it */
	g_assert_false(lf_loot_item_is_protected(marked));
	lf_item_set_quest_uid(marked, 77);
	g_assert_cmpint(lf_loot_classify_item(marked), ==, LF_LOOT_KIND_QUEST);
	g_assert_true(lf_loot_item_is_protected(marked));
	g_assert_true(lf_loot_item_is_protected(gold));
	g_assert_false(lf_loot_item_is_protected(sword));

	/* slots: paired slots are one class, unequippable items have none */
	g_assert_true(lf_loot_item_slot(cuirass, &slot));
	g_assert_cmpint(slot, ==, LF_LOOT_SLOT_CHEST);
	g_assert_true(lf_loot_item_slot(sword, &slot));
	g_assert_cmpint(slot, ==, LF_LOOT_SLOT_HAND);
	g_assert_false(lf_loot_item_slot(herb, &slot));

	/* materials: weapons by metal, armour by family and metal */
	g_assert_cmpstr(lf_loot_item_material(sword), ==, "steel");
	g_assert_cmpstr(lf_loot_item_material(cuirass), ==, "steel");
	g_assert_null(lf_loot_item_material(herb));
	{
		g_autoptr(LfItem) leather = make_armor(templates, 0, 0x0000);
		g_autoptr(LfItem) chain = make_armor(templates, 0, 0x0100);
		g_autoptr(LfItem) iron = make_weapon(templates, 0, 0);
		g_autoptr(LfItem) daedric = make_weapon(templates, 0, 9);

		g_assert_cmpstr(lf_loot_item_material(leather), ==, "leather");
		g_assert_cmpstr(lf_loot_item_material(chain), ==, "chain");
		g_assert_cmpstr(lf_loot_item_material(iron), ==, "iron");
		g_assert_cmpstr(lf_loot_item_material(daedric), ==, "daedric");
	}

	/* enums have stable nicks */
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_LOOT_ACTION, LF_LOOT_ACTION_LEAVE), ==, "leave");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_LOOT_KIND, LF_LOOT_KIND_MAGIC_ITEM), ==, "magic-item");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_LOOT_SLOT, LF_LOOT_SLOT_BRACER), ==, "bracer");
}

/* =========================================================================
 * Every predicate
 * ========================================================================= */

static void
test_predicates(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootFilter) filter = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) herb = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autofree gchar *text = NULL;
	gdouble value;
	gdouble weight;
	guint asked;

	templates = lf_ti_template_table();
	filter = lf_loot_filter_new("predicates");
	sword = make_weapon(templates, 7, 1);
	cuirass = make_armor(templates, 0, 0x0201);
	herb = make_item(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);
	gold = lf_item_new_gold(templates, 40);
	value = (gdouble)lf_item_get_value(sword);
	weight = lf_item_get_weight(sword);
	g_assert_cmpfloat(value, >, 10.0);
	g_assert_cmpfloat(weight, >, 0.5);

	/* a rule without conditions matches everything */
	g_assert_true(rule_matches(filter, "name: all\naction: show\n", sword));

	/* --- rarity: classic loot counts as common --- */
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  tier-min: common\n", sword));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  tier-min: uncommon\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  tier-max: common\n", sword));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  tier-max: poor\n", sword));
	lf_item_set_tier(sword, LF_ITEM_TIER_EPIC);
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  tier-min: rare\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  tier-min: epic\n  tier-max: epic\n", sword));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  tier-max: rare\n", sword));
	lf_item_set_tier(sword, LF_ITEM_TIER_POOR);
	g_assert_true(rule_matches(filter, "action: hide\nwhen:\n  tier-max: poor\n", sword));
	lf_item_set_tier(sword, LF_ITEM_TIER_NONE);

	/* --- value, weight, value per weight --- */
	text = g_strdup_printf("action: show\nwhen:\n  value-min: %d\n", (gint)value);
	g_assert_true(rule_matches(filter, text, sword));
	g_free(text);
	text = g_strdup_printf("action: show\nwhen:\n  value-min: %d\n", (gint)value + 1);
	g_assert_false(rule_matches(filter, text, sword));
	g_free(text);
	text = g_strdup_printf("action: show\nwhen:\n  value-max: %d\n", (gint)value - 1);
	g_assert_false(rule_matches(filter, text, sword));
	g_free(text);
	text = g_strdup_printf("action: show\nwhen:\n  value-max: %d\n", (gint)value);
	g_assert_true(rule_matches(filter, text, sword));
	g_free(text);
	text = g_strdup_printf("action: show\nwhen:\n  weight-min: %.3f\n  weight-max: %.3f\n", weight, weight);
	g_assert_true(rule_matches(filter, text, sword));
	g_free(text);
	text = g_strdup_printf("action: show\nwhen:\n  weight-min: %.3f\n", weight + 0.5);
	g_assert_false(rule_matches(filter, text, sword));
	g_free(text);
	text = g_strdup_printf("action: show\nwhen:\n  value-per-weight-min: %.3f\n", value / weight - 0.01);
	g_assert_true(rule_matches(filter, text, sword));
	g_free(text);
	text = g_strdup_printf("action: show\nwhen:\n  value-per-weight-min: %.3f\n", value / weight + 1.0);
	g_assert_false(rule_matches(filter, text, sword));
	g_free(text);
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  value-per-weight-max: 100000\n", sword));

	/* gold is worth its amount */
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  value-min: 40\n", gold));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  value-min: 41\n", gold));

	/* a stack is worth all of it */
	{
		g_autoptr(LfItem) arrows = make_weapon(templates, 18, 0);
		gint one;

		one = lf_item_get_value(arrows);
		lf_item_set_stack_count(arrows, 20);
		text = g_strdup_printf("action: show\nwhen:\n  value-min: %d\n", one * 20);
		g_assert_true(rule_matches(filter, text, arrows));
		g_clear_pointer(&text, g_free);
	}

	/* --- kinds and slots --- */
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  kinds: [weapon, armor]\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  kinds: weapon\n", sword));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  kinds: [armor, gem]\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  kinds: [ingredient]\n", herb));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  slots: [chest]\n", cuirass));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  slots: [head, feet]\n", cuirass));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  slots: [chest]\n", herb));

	/* --- material and armour weight class --- */
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  materials: [steel, silver]\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  materials: [STEEL]\n", cuirass));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  materials: [iron]\n", sword));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  materials: [iron]\n", herb));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  armor-weights: [plate]\n", cuirass));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  armor-weights: [leather, chain]\n", cuirass));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  armor-weights: [plate]\n", sword));
	{
		g_autoptr(LfItem) leather = make_armor(templates, 0, 0x0000);

		g_assert_true(rule_matches(filter, "action: show\nwhen:\n  armor-weights: [leather]\n", leather));
	}

	/* --- enchanted --- */
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  enchanted: true\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  enchanted: false\n", sword));
	lf_item_add_enchantment(sword, 0, 1);
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  enchanted: true\n", sword));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  enchanted: false\n", sword));

	/* --- the name, case-insensitively --- */
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  text: \"TESTITEM\"\n", sword));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  text: \"dragon\"\n", sword));

	/* --- the seams: appearance and usable (nothing is new or usable until told) --- */
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  new-appearance: true\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  new-appearance: false\n", sword));
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  usable: true\n", sword));
	asked = 0;
	lf_loot_filter_set_appearance_func(filter, test_func_yes, &asked, NULL);
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  new-appearance: true\n", sword));
	g_assert_cmpuint(asked, ==, 1);
	lf_loot_filter_set_usable_func(filter, test_func_junk, NULL, NULL);
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  usable: true\n", sword));
	lf_item_set_junk(sword, TRUE);
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  usable: true\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  usable: false\n  tier-min: poor\n", herb));

	/* --- every condition must hold --- */
	g_assert_false(rule_matches(filter, "action: show\nwhen:\n  kinds: [weapon]\n  tier-min: rare\n", sword));
	g_assert_true(rule_matches(filter, "action: show\nwhen:\n  kinds: [weapon]\n  tier-min: common\n  slots: [hand]\n", sword));
}

/* the built-in usable test: a career forbids weapon groups and armour weights */
static void
test_default_usable(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) herb = NULL;

	templates = lf_ti_template_table();
	career = lf_career_new();
	player = lf_player_new("Wearer", career);
	sword = make_weapon(templates, 7, 1);
	dagger = make_weapon(templates, 0, 0);
	cuirass = make_armor(templates, 0, 0x0201);
	herb = make_item(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);

	/* an open career can use everything; what cannot be worn is for all */
	g_assert_true(lf_loot_item_default_usable(sword, player));
	g_assert_true(lf_loot_item_default_usable(cuirass, player));
	g_assert_true(lf_loot_item_default_usable(herb, player));
	g_assert_true(lf_loot_item_default_usable(sword, NULL));

	/* forbidden short blades: the dagger goes, the sword stays; forbidden plate */
	career->forbidden_proficiencies = 1u << LF_PROFICIENCY_GROUP_SHORT_BLADES;
	career->forbidden_armors = 4;
	career->forbidden_materials = 1u << 1;
	g_assert_false(lf_loot_item_default_usable(dagger, player));
	g_assert_false(lf_loot_item_default_usable(sword, player));    /* steel is forbidden too */
	g_assert_false(lf_loot_item_default_usable(cuirass, player));
	g_assert_true(lf_loot_item_default_usable(herb, player));
	career->forbidden_materials = 0;
	g_assert_true(lf_loot_item_default_usable(sword, player));
	career->forbidden_armors = 0;
	g_assert_true(lf_loot_item_default_usable(cuirass, player));
}

/* =========================================================================
 * Order, defaults, safety, hooks
 * ========================================================================= */

static void
test_order_and_defaults(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootFilter) filter = NULL;
	g_autoptr(LfLootDecision) decision = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) herb = NULL;

	templates = lf_ti_template_table();
	sword = make_weapon(templates, 7, 1);
	herb = make_item(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);

	/* a fresh filter is the classic game: off, show everything */
	filter = lf_loot_filter_new(NULL);
	g_assert_cmpstr(lf_loot_filter_get_name(filter), ==, "classic");
	g_assert_false(lf_loot_filter_get_enabled(filter));
	g_assert_cmpint(lf_loot_filter_get_default_action(filter), ==, LF_LOOT_ACTION_SHOW);
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_SHOW);

	/* a disabled filter ignores its rules and default */
	lf_loot_filter_set_default_action(filter, LF_LOOT_ACTION_HIDE);
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_SHOW);
	lf_loot_filter_set_enabled(filter, TRUE);
	decision = lf_loot_filter_evaluate(filter, sword);
	g_assert_cmpint(decision->action, ==, LF_LOOT_ACTION_HIDE);
	g_assert_cmpint(decision->rule_index, ==, -1);
	g_assert_null(decision->rule_name);
	g_assert_false(decision->kept);
	g_clear_pointer(&decision, lf_loot_decision_free);

	/* the first enabled match wins */
	g_clear_object(&filter);
	filter = filter_with(LF_LOOT_ACTION_LEAVE,
	                     "name: weapons\naction: take\ncolor: \"#ff8000\"\nsound: 361\nwhen:\n  kinds: [weapon]\n",
	                     "name: everything\naction: hide\n",
	                     "name: also weapons\naction: show\nwhen:\n  kinds: [weapon]\n",
	                     NULL);
	decision = lf_loot_filter_evaluate(filter, sword);
	g_assert_cmpint(decision->action, ==, LF_LOOT_ACTION_TAKE);
	g_assert_cmpint(decision->rule_index, ==, 0);
	g_assert_cmpstr(decision->rule_name, ==, "weapons");
	g_assert_true(decision->has_color);
	g_assert_cmpfloat_with_epsilon(decision->color[0], 1.0f, 0.001);
	g_assert_cmpfloat_with_epsilon(decision->color[1], 128.0f / 255.0f, 0.001);
	g_assert_cmpfloat_with_epsilon(decision->color[2], 0.0f, 0.001);
	g_assert_cmpint(decision->sound, ==, 361);
	g_clear_pointer(&decision, lf_loot_decision_free);
	g_assert_cmpint(action_of(filter, herb), ==, LF_LOOT_ACTION_HIDE);

	/* moving the catch-all up changes the winner */
	g_assert_true(lf_loot_filter_move_rule(filter, 1, -1));
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_HIDE);
	g_assert_false(lf_loot_filter_move_rule(filter, 0, -1));
	g_assert_false(lf_loot_filter_move_rule(filter, 9, 1));
	g_assert_true(lf_loot_filter_move_rule(filter, 0, 5));
	g_assert_cmpint(lf_loot_filter_find_rule(filter, "everything"), ==, 2);
	g_assert_cmpint(lf_loot_filter_find_rule(filter, "nothing"), ==, -1);

	/* disabled rules are skipped; no match falls to the default */
	lf_loot_filter_move_rule(filter, 2, -2);
	g_assert_true(lf_loot_filter_set_rule_enabled(filter, 0, FALSE));
	g_assert_false(lf_loot_filter_set_rule_enabled(filter, 7, FALSE));
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_TAKE);
	g_assert_true(lf_loot_filter_remove_rule(filter, 0));
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 2);
	g_assert_false(lf_loot_filter_remove_rule(filter, 5));
	lf_loot_filter_clear_rules(filter);
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_LEAVE);
}

static void
test_quest_and_gold_safety(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootFilter) filter = NULL;
	g_autoptr(LfLootDecision) decision = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) quest = NULL;
	g_autoptr(LfItem) gem = NULL;
	LfLootAction action;

	templates = lf_ti_template_table();
	gold = lf_item_new_gold(templates, 12);
	quest = make_item(templates, LF_ITEM_GROUP_GEMS, 2);
	lf_item_set_quest_uid(quest, 9);
	gem = make_item(templates, LF_ITEM_GROUP_GEMS, 3);

	/* nothing hides or leaves them: not a rule, not the default, not a mod */
	for (action = LF_LOOT_ACTION_HIDE; action <= LF_LOOT_ACTION_LEAVE; action++) {
		g_clear_object(&filter);
		filter = filter_with(action, NULL);
		decision = lf_loot_filter_evaluate(filter, gold);
		g_assert_cmpint(decision->action, ==, LF_LOOT_ACTION_SHOW);
		g_assert_true(decision->kept);
		g_clear_pointer(&decision, lf_loot_decision_free);
		decision = lf_loot_filter_evaluate(filter, quest);
		g_assert_cmpint(decision->action, ==, LF_LOOT_ACTION_SHOW);
		g_assert_true(decision->kept);
		g_clear_pointer(&decision, lf_loot_decision_free);
		g_assert_cmpint(action_of(filter, gem), ==, action);
	}
	g_clear_object(&filter);
	filter = filter_with(LF_LOOT_ACTION_SHOW, "name: all\naction: hide\n", NULL);
	g_assert_cmpint(action_of(filter, gold), ==, LF_LOOT_ACTION_SHOW);
	g_assert_cmpint(action_of(filter, quest), ==, LF_LOOT_ACTION_SHOW);
	g_assert_cmpint(action_of(filter, gem), ==, LF_LOOT_ACTION_HIDE);

	/* take is not lifted: it already keeps the item */
	g_clear_object(&filter);
	filter = filter_with(LF_LOOT_ACTION_TAKE, NULL);
	decision = lf_loot_filter_evaluate(filter, gold);
	g_assert_cmpint(decision->action, ==, LF_LOOT_ACTION_TAKE);
	g_assert_false(decision->kept);
}

static gboolean
decide_hide_gems(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	g_assert_cmpstr(lf_hook_event_get_string(event, "action"), ==, "show");
	g_assert_nonnull(lf_hook_event_get_subject(event));
	if (g_strcmp0(lf_hook_event_get_string(event, "kind"), "gem") == 0 ||
	    g_strcmp0(lf_hook_event_get_string(event, "kind"), "gold") == 0)
		lf_hook_event_set_string(event, "action", "hide");
	return FALSE;
}

static gboolean
decide_bogus(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	lf_hook_event_set_string(event, "action", "bury");
	return FALSE;
}

static gboolean
predicate_cheap(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	if (g_strcmp0(lf_hook_event_get_string(event, "predicate"), "cheap") == 0)
		lf_hook_event_vote(event, lf_hook_event_get_double(event, "value", 0.0) < 100.0
		                   ? LF_HOOK_DECISION_ALLOW : LF_HOOK_DECISION_DENY);
	return FALSE;
}

static void
test_hooks(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootFilter) filter = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfItem) gem = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) sword = NULL;
	guint handler;

	templates = lf_ti_template_table();
	hooks = lf_hook_bus_new();
	filter = filter_with(LF_LOOT_ACTION_SHOW,
	                     "name: cheap things\naction: leave\nwhen:\n  predicates: [cheap]\n", NULL);
	lf_loot_filter_set_hooks(filter, hooks);
	gem = make_item(templates, LF_ITEM_GROUP_GEMS, 3);
	gold = lf_item_new_gold(templates, 5);
	sword = make_weapon(templates, 7, 1);
	g_assert_cmpint(lf_item_get_value(sword), >=, 100);
	g_assert_cmpint(lf_item_get_value(gem), <, 100);

	/* a predicate nobody answers never matches */
	g_assert_cmpint(action_of(filter, gem), ==, LF_LOOT_ACTION_SHOW);

	/* a mod's predicate votes */
	handler = lf_hook_bus_connect(hooks, LF_HOOK_LOOT_FILTER_PREDICATE, predicate_cheap, NULL, NULL, 0);
	g_assert_cmpint(action_of(filter, gem), ==, LF_LOOT_ACTION_LEAVE);
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_SHOW);
	lf_hook_bus_disconnect(hooks, handler);
	g_assert_cmpint(action_of(filter, gem), ==, LF_LOOT_ACTION_SHOW);

	/* a mod changes the action; gold stays safe from it */
	handler = lf_hook_bus_connect(hooks, LF_HOOK_LOOT_FILTER_DECIDE, decide_hide_gems, NULL, NULL, 0);
	g_assert_cmpint(action_of(filter, gem), ==, LF_LOOT_ACTION_HIDE);
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_SHOW);
	g_assert_cmpint(action_of(filter, gold), ==, LF_LOOT_ACTION_SHOW);
	lf_hook_bus_disconnect(hooks, handler);

	/* an action that is none is reported and ignored */
	handler = lf_hook_bus_connect(hooks, LF_HOOK_LOOT_FILTER_DECIDE, decide_bogus, NULL, NULL, 0);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*unknown action*bury*");
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_SHOW);
	g_test_assert_expected_messages();
	lf_hook_bus_disconnect(hooks, handler);
}

/* =========================================================================
 * YAML
 * ========================================================================= */

/* a rule that uses every condition */
static const gchar full_rule[] =
	"name: \"Everything at once: \\\"quoted\\\"\"\n"
	"enabled: false\n"
	"action: leave\n"
	"color: \"#1eff00\"\n"
	"sound: 361\n"
	"when:\n"
	"  tier-min: uncommon\n"
	"  tier-max: legendary\n"
	"  value-min: 100\n"
	"  value-max: 5000.5\n"
	"  weight-min: 0.5\n"
	"  weight-max: 30\n"
	"  value-per-weight-min: 20\n"
	"  value-per-weight-max: 900\n"
	"  kinds: [weapon, armor, ingredient]\n"
	"  slots: [head, hand, ring]\n"
	"  materials: [steel, \"elven\"]\n"
	"  armor-weights: [chain, plate]\n"
	"  enchanted: false\n"
	"  text: \"blade of the north\"\n"
	"  new-appearance: true\n"
	"  usable: true\n"
	"  predicates: [first, second]\n";

static void
test_yaml_round_trip(void)
{
	g_autoptr(LfLootFilter) one = NULL;
	g_autoptr(LfLootFilter) two = NULL;
	g_autoptr(LfLootRule) rule = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	g_autofree gchar *rule_text = NULL;
	g_autoptr(LfLootRule) again = NULL;
	LfLootRule *loaded;

	/* one rule with every condition survives text and back */
	rule = rule_from(full_rule);
	g_assert_cmpstr(rule->name, ==, "Everything at once: \"quoted\"");
	g_assert_false(rule->enabled);
	g_assert_cmpint(rule->action, ==, LF_LOOT_ACTION_LEAVE);
	g_assert_true(rule->has_color);
	g_assert_cmpint(rule->sound, ==, 361);
	g_assert_cmphex(rule->conditions, ==, (1u << 17) - 1);
	g_assert_cmpint(rule->tier_min, ==, LF_ITEM_TIER_UNCOMMON);
	g_assert_cmpint(rule->tier_max, ==, LF_ITEM_TIER_LEGENDARY);
	g_assert_cmpfloat(rule->value_max, ==, 5000.5);
	g_assert_cmpfloat(rule->weight_min, ==, 0.5);
	g_assert_cmphex(rule->kinds, ==, (1u << LF_LOOT_KIND_WEAPON) | (1u << LF_LOOT_KIND_ARMOR) | (1u << LF_LOOT_KIND_INGREDIENT));
	g_assert_cmphex(rule->slots, ==, (1u << LF_LOOT_SLOT_HEAD) | (1u << LF_LOOT_SLOT_HAND) | (1u << LF_LOOT_SLOT_RING));
	g_assert_cmpuint(rule->materials->len, ==, 2);
	g_assert_cmpuint(rule->predicates->len, ==, 2);
	g_assert_cmpint(rule->enchanted, ==, LF_LOOT_TRI_NO);
	g_assert_cmpint(rule->usable, ==, LF_LOOT_TRI_YES);
	rule_text = lf_loot_rule_to_yaml(rule);
	again = lf_loot_rule_new_from_yaml(rule_text, &error);
	g_assert_no_error(error);
	g_assert_nonnull(again);
	{
		g_autofree gchar *again_text = lf_loot_rule_to_yaml(again);

		g_assert_cmpstr(again_text, ==, rule_text);
	}
	g_assert_cmphex(again->conditions, ==, rule->conditions);
	g_assert_cmpstr(again->text, ==, "blade of the north");

	/* a whole filter: the order, the default and the switches' absence */
	one = filter_with(LF_LOOT_ACTION_HIDE, full_rule, "name: second\naction: take\nwhen:\n  kinds: [gold]\n", NULL);
	lf_loot_filter_set_name(one, "My Profile");
	first = lf_loot_filter_to_yaml(one);
	two = lf_loot_filter_new(NULL);
	g_assert_true(lf_loot_filter_load_yaml(two, first, -1, &error));
	g_assert_no_error(error);
	second = lf_loot_filter_to_yaml(two);
	g_assert_cmpstr(second, ==, first);
	g_assert_cmpstr(lf_loot_filter_get_name(two), ==, "My Profile");
	g_assert_cmpint(lf_loot_filter_get_default_action(two), ==, LF_LOOT_ACTION_HIDE);
	g_assert_cmpuint(lf_loot_filter_get_rule_count(two), ==, 2);
	loaded = lf_loot_filter_get_rule(two, 1);
	g_assert_cmpstr(loaded->name, ==, "second");
	g_assert_cmpint(loaded->action, ==, LF_LOOT_ACTION_TAKE);
	g_assert_false(lf_loot_filter_get_enabled(two));    /* the profile does not carry the switch */

	/* names that look like YAML booleans stay strings */
	{
		g_autoptr(LfLootRule) odd = lf_loot_rule_new("true", LF_LOOT_ACTION_SHOW);
		g_autoptr(LfLootRule) odd_back = NULL;
		g_autofree gchar *odd_text = lf_loot_rule_to_yaml(odd);

		odd_back = lf_loot_rule_new_from_yaml(odd_text, &error);
		g_assert_no_error(error);
		g_assert_cmpstr(odd_back->name, ==, "true");
	}

	/* the file: save, load, the directory is made */
	{
		g_autofree gchar *dir = g_build_filename(g_get_tmp_dir(), "lf-loot-filter-test", "nested", NULL);
		g_autofree gchar *path = g_build_filename(dir, "a.yaml", NULL);
		g_autoptr(LfLootFilter) three = lf_loot_filter_new(NULL);
		g_autofree gchar *third = NULL;

		g_assert_true(lf_loot_filter_save_file(one, path, &error));
		g_assert_no_error(error);
		g_assert_true(lf_loot_filter_load_file(three, path, &error));
		g_assert_no_error(error);
		third = lf_loot_filter_to_yaml(three);
		g_assert_cmpstr(third, ==, first);
		g_assert_false(lf_loot_filter_load_file(three, "/nonexistent/loot.yaml", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
	}
}

/* one bad profile: it fails with a message that names @needle and changes nothing */
static void
expect_bad(
	const gchar *yaml,
	const gchar *needle
){
	g_autoptr(LfLootFilter) filter = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;

	filter = filter_with(LF_LOOT_ACTION_TAKE, "name: keep\naction: show\n", NULL);
	lf_loot_filter_set_name(filter, "stays");
	before = lf_loot_filter_to_yaml(filter);
	g_assert_false(lf_loot_filter_load_yaml(filter, yaml, -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	if (strstr(error->message, needle) == NULL)
		g_error("the message \"%s\" does not name \"%s\"", error->message, needle);
	after = lf_loot_filter_to_yaml(filter);
	g_assert_cmpstr(after, ==, before);
}

static void
test_yaml_errors(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLootRule) rule = NULL;

	/* syntax, shape */
	expect_bad("rules: [unclosed\n", "bad YAML");
	expect_bad("- just\n- a list\n", "expected a mapping");
	expect_bad("version: 2\nrules: []\n", "version");
	expect_bad("version: one\nrules: []\n", "version");
	expect_bad("version: 1\nrules: nope\n", "\"rules\" must be a list");
	expect_bad("version: 1\nrules:\n  - plain\n", "rule 1 is not a mapping");
	expect_bad("version: 1\ndefault: bury\nrules: []\n", "\"default\"");

	/* rules name the rule and the key */
	expect_bad("version: 1\nrules:\n  - name: a\n    action: show\n  - name: b\n    action: bury\n", "rule 2");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: bury\n", "not an action");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      weight: 3\n", "unknown condition \"weight\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    colour: red\n", "unknown key \"colour\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    color: red\n", "\"color\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    sound: loud\n", "\"sound\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    enabled: maybe\n", "\"enabled\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when: 5\n", "\"when\" must be a mapping");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      tier-min: mythic\n", "not a tier");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      value-min: -5\n", "\"value-min\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      value-min: cheap\n", "\"value-min\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      kinds: [weapon, hat]\n", "\"kinds\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      slots: [elbow]\n", "\"slots\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      armor-weights: [paper]\n", "\"armor-weights\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      materials: []\n", "\"materials\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      enchanted: sometimes\n", "\"enchanted\"");
	expect_bad("version: 1\nrules:\n  - name: b\n    action: show\n    when:\n      text: \"\"\n", "\"text\"");

	/* a single rule is as strict */
	rule = lf_loot_rule_new_from_yaml("action: show\nwhen:\n  nonsense: 1\n", &error);
	g_assert_null(rule);
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
}

/* mods add rules as YAML; the same name replaces in place */
static void
test_add_rule_from_yaml(void)
{
	g_autoptr(LfLootFilter) filter = NULL;
	g_autoptr(GError) error = NULL;
	gint index;

	filter = lf_loot_filter_new("mod");
	index = lf_loot_filter_add_rule_from_yaml(filter, "name: mine\naction: hide\nwhen:\n  tier-max: poor\n", &error);
	g_assert_no_error(error);
	g_assert_cmpint(index, ==, 0);
	index = lf_loot_filter_add_rule_from_yaml(filter, "name: other\naction: show\n", &error);
	g_assert_cmpint(index, ==, 1);
	index = lf_loot_filter_add_rule_from_yaml(filter, "name: mine\naction: leave\nwhen:\n  tier-max: poor\n", &error);
	g_assert_cmpint(index, ==, 0);
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 2);
	g_assert_cmpint(lf_loot_filter_get_rule(filter, 0)->action, ==, LF_LOOT_ACTION_LEAVE);
	index = lf_loot_filter_add_rule_from_yaml(filter, "name: broken\naction: nope\n", &error);
	g_assert_cmpint(index, ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 2);
}

/* =========================================================================
 * Presets and profile files
 * ========================================================================= */

static void
test_presets(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootFilter) filter = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) epic = NULL;
	g_autoptr(LfItem) gem = NULL;
	const gchar *const *names;
	guint i;

	templates = lf_ti_template_table();
	filter = lf_loot_filter_new(NULL);
	names = lf_loot_filter_preset_names();
	g_assert_cmpuint(g_strv_length((gchar **)names), ==, 4);
	for (i = 0; names[i] != NULL; i++) {
		g_assert_nonnull(lf_loot_filter_preset_label(names[i]));
		g_assert_true(lf_loot_filter_apply_preset(filter, names[i]));
		g_assert_cmpstr(lf_loot_filter_get_name(filter), ==, names[i]);
	}
	g_assert_null(lf_loot_filter_preset_label("everything"));
	g_assert_false(lf_loot_filter_apply_preset(filter, "everything"));

	sword = make_weapon(templates, 7, 1);
	gold = lf_item_new_gold(templates, 12);
	epic = make_weapon(templates, 8, 1);
	lf_item_set_tier(epic, LF_ITEM_TIER_EPIC);
	gem = make_item(templates, LF_ITEM_GROUP_GEMS, 3);

	/* classic is Off: everything shows */
	g_assert_true(lf_loot_filter_apply_preset(filter, "classic"));
	g_assert_false(lf_loot_filter_get_enabled(filter));
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 0);
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_SHOW);

	/* hoarder takes it all */
	g_assert_true(lf_loot_filter_apply_preset(filter, "hoarder"));
	g_assert_true(lf_loot_filter_get_enabled(filter));
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_TAKE);
	g_assert_cmpint(action_of(filter, gold), ==, LF_LOOT_ACTION_TAKE);

	/* only valuables hides the cheap rest but keeps gold, rares and what is worth 100 */
	g_assert_true(lf_loot_filter_apply_preset(filter, "valuables"));
	g_assert_cmpint(action_of(filter, gold), ==, LF_LOOT_ACTION_TAKE);
	g_assert_cmpint(action_of(filter, epic), ==, LF_LOOT_ACTION_TAKE);
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_SHOW);    /* worth at least 100 */
	g_assert_cmpint(action_of(filter, gem), ==, LF_LOOT_ACTION_SHOW);      /* gems are on its list */
	{
		g_autoptr(LfItem) herb = make_item(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);

		g_assert_cmpint(action_of(filter, herb), ==, LF_LOOT_ACTION_HIDE);
	}

	/* rare and better hides classic loot and shows the colours */
	g_assert_true(lf_loot_filter_apply_preset(filter, "rare-and-better"));
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_HIDE);
	g_assert_cmpint(action_of(filter, gold), ==, LF_LOOT_ACTION_TAKE);
	{
		g_autoptr(LfLootDecision) decision = lf_loot_filter_evaluate(filter, epic);

		g_assert_cmpint(decision->action, ==, LF_LOOT_ACTION_SHOW);
		g_assert_true(decision->has_color);
		g_assert_cmpstr(decision->rule_name, ==, "Epic");
	}
	lf_item_set_tier(sword, LF_ITEM_TIER_RARE);
	g_assert_cmpint(action_of(filter, sword), ==, LF_LOOT_ACTION_SHOW);
}

static void
test_profiles(void)
{
	g_autoptr(LfLootFilter) one = NULL;
	g_autoptr(LfLootFilter) two = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *config_yaml = NULL;
	g_auto(GStrv) names = NULL;

	dir = g_build_filename(g_get_tmp_dir(), "lf-loot-filter-profiles", NULL);

	/* names become safe file names */
	path = lf_loot_filter_profile_path(dir, "../My Profile!");
	g_assert_true(g_str_has_suffix(path, "/lf-loot-filter-profiles/---my-profile-.yaml"));
	g_free(path);
	path = lf_loot_filter_profile_path(dir, "");
	g_assert_true(g_str_has_suffix(path, "/profile.yaml"));
	g_clear_pointer(&path, g_free);

	/* the default directory sits beside the user configuration */
	{
		g_autofree gchar *default_dir = lf_loot_filter_profile_dir();

		g_assert_true(g_str_has_suffix(default_dir, "/loot-filters"));
	}

	/* save, list, load */
	one = filter_with(LF_LOOT_ACTION_HIDE, "name: gems\naction: take\nwhen:\n  kinds: [gem]\n", NULL);
	lf_loot_filter_set_name(one, "Gem Hunter");
	g_assert_true(lf_loot_filter_save_profile(one, dir, &error));
	g_assert_no_error(error);
	lf_loot_filter_set_name(one, "alpha");
	g_assert_true(lf_loot_filter_save_profile(one, dir, &error));
	names = lf_loot_filter_list_profiles(dir);
	g_assert_cmpuint(g_strv_length(names), ==, 2);
	g_assert_cmpstr(names[0], ==, "alpha");
	g_assert_cmpstr(names[1], ==, "gem-hunter");
	two = lf_loot_filter_new(NULL);
	g_assert_true(lf_loot_filter_load_profile(two, dir, "gem-hunter", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_loot_filter_get_name(two), ==, "Gem Hunter");
	g_assert_cmpuint(lf_loot_filter_get_rule_count(two), ==, 1);
	g_assert_true(lf_loot_filter_get_enabled(two));

	/* a saved profile wins over a preset of the same name; a preset loads without a file */
	lf_loot_filter_set_name(one, "hoarder");
	lf_loot_filter_clear_rules(one);
	g_assert_true(lf_loot_filter_save_profile(one, dir, &error));
	g_assert_true(lf_loot_filter_load_profile(two, dir, "hoarder", &error));
	g_assert_cmpuint(lf_loot_filter_get_rule_count(two), ==, 0);
	g_assert_true(lf_loot_filter_load_profile(two, dir, "valuables", &error));
	g_assert_cmpuint(lf_loot_filter_get_rule_count(two), >, 0);

	/* unknown: not found, nothing changes */
	g_assert_false(lf_loot_filter_load_profile(two, dir, "nothing-here", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpstr(lf_loot_filter_get_name(two), ==, "valuables");

	/* a broken file reports itself and leaves the filter alone */
	path = lf_loot_filter_profile_path(dir, "broken");
	g_assert_true(g_file_set_contents(path, "version: 1\nrules:\n  - action: nope\n", -1, &error));
	g_assert_false(lf_loot_filter_load_profile(two, dir, "broken", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "broken.yaml"));
	g_clear_error(&error);
	g_assert_cmpstr(lf_loot_filter_get_name(two), ==, "valuables");

	/* delete sets a file aside; again: not found */
	g_assert_true(lf_loot_filter_delete_profile(dir, "broken", &error));
	g_assert_no_error(error);
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));
	g_assert_false(lf_loot_filter_delete_profile(dir, "broken", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the options go into a configuration file beside everything else it holds */
	config_yaml = g_build_filename(dir, "config.yaml", NULL);
	g_assert_true(g_file_set_contents(config_yaml, "video:\n  width: 1111\n", -1, &error));
	g_assert_true(lf_loot_filter_save_options(config_yaml, TRUE, "alpha", &error));
	g_assert_no_error(error);
	{
		g_autoptr(LfConfig) config = lf_config_new();
		gboolean enabled;
		g_autofree gchar *profile = NULL;
		gint width;

		g_assert_true(lf_config_load_yaml_file(config, config_yaml, &error));
		g_assert_no_error(error);
		g_object_get(config, "loot-filter-enabled", &enabled, "loot-filter-profile", &profile,
		             "video-width", &width, NULL);
		g_assert_true(enabled);
		g_assert_cmpstr(profile, ==, "alpha");
		g_assert_cmpint(width, ==, 1111);
	}
}

/* =========================================================================
 * The loot system
 * ========================================================================= */

typedef struct {
	LfItemTemplateTable *templates;
	LfRandom *random;
	LfHookBus *hooks;
	LfLootSystem *loot;
	LfPlayer *player;
} Rig;

static void
rig_setup(Rig *rig)
{
	rig->templates = lf_ti_template_table();
	rig->random = lf_random_new(5);
	rig->hooks = lf_hook_bus_new();
	rig->loot = lf_loot_system_new(rig->hooks, NULL, rig->templates, NULL, rig->random);
	rig->player = lf_player_new("Looter", NULL);
	lf_loot_system_set_player(rig->loot, rig->player);
	lf_loot_system_enter_space(rig->loot, "dungeon:1,1", NULL, 0, 0);
}

static void
rig_teardown(Rig *rig)
{
	g_clear_object(&rig->player);
	g_clear_object(&rig->loot);
	g_clear_object(&rig->hooks);
	g_clear_object(&rig->random);
	g_clear_object(&rig->templates);
}

/* a pile of kind @kind with a sword, a gem, a herb, gold and a quest gem */
static LfContainer *
make_pile(
	Rig              *rig,
	LfContainerKind   kind,
	guint64           load_id
){
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) gem = NULL;
	g_autoptr(LfItem) herb = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) quest = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 0.0f };
	LfContainer *pile;

	pile = lf_container_new(kind, load_id, position);
	sword = make_weapon(rig->templates, 7, 1);
	gem = make_item(rig->templates, LF_ITEM_GROUP_GEMS, 3);
	herb = make_item(rig->templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);
	gold = lf_item_new_gold(rig->templates, 25);
	quest = make_item(rig->templates, LF_ITEM_GROUP_GEMS, 4);
	lf_item_set_quest_uid(quest, 3);
	lf_item_collection_add(lf_container_get_items(pile), sword);
	lf_item_collection_add(lf_container_get_items(pile), gem);
	lf_item_collection_add(lf_container_get_items(pile), herb);
	lf_item_collection_add(lf_container_get_items(pile), gold);
	lf_item_collection_add(lf_container_get_items(pile), quest);
	lf_loot_system_add(rig->loot, pile);
	g_object_unref(pile);
	return lf_loot_system_find(rig->loot, load_id);
}

static void
test_loot_system_classic(void)
{
	Rig rig;
	LfContainer *pile;
	g_autoptr(GPtrArray) visible = NULL;

	rig_setup(&rig);

	/* the default filter is the classic game: all listed, all taken */
	g_assert_false(lf_loot_filter_get_enabled(lf_loot_system_get_filter(rig.loot)));
	pile = make_pile(&rig, LF_CONTAINER_KIND_CORPSE, 10);
	g_assert_false(lf_loot_system_filter_active(rig.loot, pile));
	visible = lf_loot_system_get_visible_items(rig.loot, pile);
	g_assert_cmpuint(visible->len, ==, 5);
	g_assert_cmpuint(lf_loot_system_count_hidden(rig.loot, pile), ==, 0);
	g_assert_cmpuint(lf_loot_system_apply_open(rig.loot, pile, NULL), ==, 0);
	g_assert_cmpuint(lf_loot_system_take_all(rig.loot, pile), ==, 5);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(rig.player)), ==, 25);
	rig_teardown(&rig);
}

static void
test_loot_system_filtered(void)
{
	Rig rig;
	LfLootFilter *filter;
	LfContainer *pile;
	LfContainer *dropped;
	LfContainer *shelves;
	g_autoptr(GPtrArray) visible = NULL;
	g_autoptr(LfLootRule) rule = NULL;
	gint sound;
	guint taken;

	rig_setup(&rig);
	filter = lf_loot_system_get_filter(rig.loot);
	lf_loot_filter_set_enabled(filter, TRUE);
	lf_loot_filter_set_default_action(filter, LF_LOOT_ACTION_HIDE);
	rule = rule_from("name: gems\naction: take\nsound: 361\nwhen:\n  kinds: [gem]\n");
	lf_loot_filter_add_rule(filter, rule);
	g_clear_pointer(&rule, lf_loot_rule_unref);
	rule = rule_from("name: herbs\naction: leave\ncolor: \"#00ff00\"\nwhen:\n  kinds: [ingredient]\n");
	lf_loot_filter_add_rule(filter, rule);
	g_clear_pointer(&rule, lf_loot_rule_unref);
	rule = rule_from("name: swords\naction: show\nwhen:\n  kinds: [weapon]\n");
	lf_loot_filter_add_rule(filter, rule);

	/* --- the lists: the hidden are not listed; the default hides gold and the quest gem? no: safety --- */
	pile = make_pile(&rig, LF_CONTAINER_KIND_RANDOM_TREASURE, 20);
	g_assert_true(lf_loot_system_filter_active(rig.loot, pile));
	visible = lf_loot_system_get_visible_items(rig.loot, pile);
	/* sword (show), gem (take), herb (leave), gold and quest gem (kept), nothing hidden */
	g_assert_cmpuint(visible->len, ==, 5);
	g_assert_cmpuint(lf_loot_system_count_hidden(rig.loot, pile), ==, 0);
	g_clear_pointer(&visible, g_ptr_array_unref);

	/* a rule that hides what it should */
	lf_loot_filter_set_rule_enabled(filter, 2, FALSE);
	lf_loot_filter_set_rule_enabled(filter, 1, FALSE);
	visible = lf_loot_system_get_visible_items(rig.loot, pile);
	g_assert_cmpuint(visible->len, ==, 3);    /* gem, gold, quest gem */
	g_assert_cmpuint(lf_loot_system_count_hidden(rig.loot, pile), ==, 2);
	g_clear_pointer(&visible, g_ptr_array_unref);

	/* show hidden lists them all again; nothing was removed */
	lf_loot_filter_set_show_hidden(filter, TRUE);
	visible = lf_loot_system_get_visible_items(rig.loot, pile);
	g_assert_cmpuint(visible->len, ==, 5);
	g_clear_pointer(&visible, g_ptr_array_unref);
	lf_loot_filter_set_show_hidden(filter, FALSE);

	/* --- opening takes the take rules, reports the sound --- */
	sound = -2;
	taken = lf_loot_system_apply_open(rig.loot, pile, &sound);
	g_assert_cmpuint(taken, ==, 1);
	g_assert_cmpint(sound, ==, 361);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(pile)), ==, 4);

	/* auto-take off: nothing is taken on opening */
	{
		LfContainer *second;

		lf_loot_system_set_auto_take(rig.loot, FALSE);
		second = make_pile(&rig, LF_CONTAINER_KIND_CORPSE, 21);
		taken = lf_loot_system_apply_open(rig.loot, second, &sound);
		g_assert_cmpuint(taken, ==, 0);
		g_assert_cmpint(sound, ==, 361);
		lf_loot_system_set_auto_take(rig.loot, TRUE);
	}

	/* --- take all leaves the hidden (the sword, the herb) but never the gold or the quest gem --- */
	taken = lf_loot_system_take_all(rig.loot, pile);
	g_assert_cmpuint(taken, ==, 2);    /* gold and the quest gem */
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(pile)), ==, 2);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(rig.player)), ==, 25);

	/* hidden items are still lootable one by one and on demand */
	{
		LfItem *sword;

		sword = lf_item_collection_get_item(lf_container_get_items(pile), 0);
		g_assert_true(lf_loot_system_take(rig.loot, pile, sword));
	}
	g_assert_cmpuint(lf_loot_system_take_everything(rig.loot, pile), ==, 1);
	g_assert_null(lf_loot_system_find(rig.loot, 20));    /* a pile that is empty goes */

	/* --- dropped loot, shop shelves and house containers are never filtered --- */
	dropped = make_pile(&rig, LF_CONTAINER_KIND_DROPPED_LOOT, 30);
	shelves = make_pile(&rig, LF_CONTAINER_KIND_SHOP_SHELVES, 31);
	g_assert_false(lf_loot_system_filter_active(rig.loot, dropped));
	g_assert_false(lf_loot_system_filter_active(rig.loot, shelves));
	g_assert_cmpuint(lf_loot_system_apply_open(rig.loot, dropped, &sound), ==, 0);
	g_assert_cmpint(sound, ==, -1);
	visible = lf_loot_system_get_visible_items(rig.loot, dropped);
	g_assert_cmpuint(visible->len, ==, 5);
	g_clear_pointer(&visible, g_ptr_array_unref);
	g_assert_cmpuint(lf_loot_system_take_all(rig.loot, dropped), ==, 5);

	/* the decision the window highlights with */
	{
		g_autoptr(LfLootDecision) decision = NULL;
		LfContainer *third;
		LfItem *herb;

		lf_loot_filter_set_rule_enabled(filter, 1, TRUE);
		third = make_pile(&rig, LF_CONTAINER_KIND_CORPSE, 32);
		herb = lf_item_collection_get_item(lf_container_get_items(third), 2);
		decision = lf_loot_system_get_decision(rig.loot, third, herb);
		g_assert_cmpint(decision->action, ==, LF_LOOT_ACTION_LEAVE);
		g_assert_true(decision->has_color);
		g_clear_pointer(&decision, lf_loot_decision_free);
		dropped = make_pile(&rig, LF_CONTAINER_KIND_DROPPED_LOOT, 33);
		decision = lf_loot_system_get_decision(rig.loot, dropped, herb);
		g_assert_cmpint(decision->action, ==, LF_LOOT_ACTION_SHOW);
		g_assert_false(decision->has_color);
	}
	rig_teardown(&rig);
}

/* the realm's answer to a take: granted, the item leaves the pile */
static gboolean
on_remote_take(
	LfLootSystem *loot,
	LfContainer  *container,
	LfItem       *item,
	gpointer      user_data
){
	(void)loot;
	(*(guint *)user_data)++;
	lf_item_collection_remove(lf_container_get_items(container), item);
	return TRUE;
}

/*
 * test_remote_containers:
 * M21 integration: a realm's container (M17's remote piles, a slain
 * foe's body given the dropped-loot kind) is filtered like found loot:
 * the hidden stay out of the list, take all asks the realm for the rest
 * only, opening takes the take rules through the realm.
 */
static void
test_remote_containers(void)
{
	Rig rig;
	LfLootFilter *filter;
	LfContainer *body;
	g_autoptr(GPtrArray) visible = NULL;
	g_autoptr(LfLootRule) rule = NULL;
	guint asked;

	rig_setup(&rig);
	asked = 0;
	g_signal_connect(rig.loot, "remote-take", G_CALLBACK(on_remote_take), &asked);
	filter = lf_loot_system_get_filter(rig.loot);
	lf_loot_filter_set_enabled(filter, TRUE);
	lf_loot_filter_set_default_action(filter, LF_LOOT_ACTION_HIDE);
	rule = rule_from("name: gems\naction: take\nwhen:\n  kinds: [gem]\n");
	lf_loot_filter_add_rule(filter, rule);

	body = make_pile(&rig, LF_CONTAINER_KIND_DROPPED_LOOT, 40);
	lf_container_set_remote(body, TRUE);
	g_assert_true(lf_loot_system_filter_active(rig.loot, body));
	/* the sword and the herb hidden; the gem, the gold and the quest gem listed */
	visible = lf_loot_system_get_visible_items(rig.loot, body);
	g_assert_cmpuint(visible->len, ==, 3);
	g_assert_cmpuint(lf_loot_system_count_hidden(rig.loot, body), ==, 2);
	/* opening takes the gem: one request */
	g_assert_cmpuint(lf_loot_system_apply_open(rig.loot, body, NULL), ==, 1);
	g_assert_cmpuint(asked, ==, 1);
	/* take all asks for the gold and the quest gem, never the hidden */
	g_assert_cmpuint(lf_loot_system_take_all(rig.loot, body), ==, 2);
	g_assert_cmpuint(asked, ==, 3);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(body)), ==, 2);
	rig_teardown(&rig);
}

/* the filter object notifies; the system's filter can be swapped by profile */
static void
on_changed(
	LfLootFilter *filter,
	gpointer      user_data
){
	(void)filter;
	(*(guint *)user_data)++;
}

static void
test_changed_signal(void)
{
	g_autoptr(LfLootFilter) filter = NULL;
	g_autoptr(LfLootRule) rule = NULL;
	guint changes;

	filter = lf_loot_filter_new("signals");
	changes = 0;
	g_signal_connect(filter, "changed", G_CALLBACK(on_changed), &changes);
	lf_loot_filter_set_enabled(filter, TRUE);
	lf_loot_filter_set_enabled(filter, TRUE);
	g_assert_cmpuint(changes, ==, 1);
	lf_loot_filter_set_show_hidden(filter, TRUE);
	lf_loot_filter_set_default_action(filter, LF_LOOT_ACTION_LEAVE);
	lf_loot_filter_set_name(filter, "renamed");
	g_assert_cmpuint(changes, ==, 4);
	rule = lf_loot_rule_new("r", LF_LOOT_ACTION_TAKE);
	lf_loot_filter_add_rule(filter, rule);
	lf_loot_filter_move_rule(filter, 0, 1);    /* no place to go: no change */
	lf_loot_filter_remove_rule(filter, 0);
	g_assert_cmpuint(changes, ==, 6);
}

/* the rule's describe text, for the editor */
static void
test_describe(void)
{
	g_autoptr(LfLootRule) rule = NULL;
	g_autofree gchar *text = NULL;

	rule = lf_loot_rule_new("empty", LF_LOOT_ACTION_SHOW);
	text = lf_loot_rule_describe(rule);
	g_assert_cmpstr(text, ==, "everything");
	g_clear_pointer(&text, g_free);
	lf_loot_rule_set_tier_range(rule, LF_ITEM_TIER_RARE, -1);
	lf_loot_rule_set_value_range(rule, 100, -1);
	lf_loot_rule_set_kinds(rule, (1u << LF_LOOT_KIND_WEAPON) | (1u << LF_LOOT_KIND_GEM));
	text = lf_loot_rule_describe(rule);
	g_assert_cmpstr(text, ==, "tier >= rare, value >= 100, weapon/gem");
	g_clear_pointer(&text, g_free);
	lf_loot_rule_set_tier_range(rule, -1, -1);
	lf_loot_rule_set_value_range(rule, -1, -1);
	lf_loot_rule_set_kinds(rule, 0);
	g_assert_cmpuint(rule->conditions, ==, 0);
	text = lf_loot_rule_describe(rule);
	g_assert_cmpstr(text, ==, "everything");
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/loot-filter/classify", test_classify);
	g_test_add_func("/loot-filter/system/remote-containers", test_remote_containers);
	g_test_add_func("/loot-filter/predicates", test_predicates);
	g_test_add_func("/loot-filter/default-usable", test_default_usable);
	g_test_add_func("/loot-filter/order-and-defaults", test_order_and_defaults);
	g_test_add_func("/loot-filter/quest-and-gold-safety", test_quest_and_gold_safety);
	g_test_add_func("/loot-filter/hooks", test_hooks);
	g_test_add_func("/loot-filter/yaml/round-trip", test_yaml_round_trip);
	g_test_add_func("/loot-filter/yaml/errors", test_yaml_errors);
	g_test_add_func("/loot-filter/yaml/add-rule", test_add_rule_from_yaml);
	g_test_add_func("/loot-filter/presets", test_presets);
	g_test_add_func("/loot-filter/profiles", test_profiles);
	g_test_add_func("/loot-filter/loot-system/classic", test_loot_system_classic);
	g_test_add_func("/loot-filter/loot-system/filtered", test_loot_system_filtered);
	g_test_add_func("/loot-filter/changed-signal", test_changed_signal);
	g_test_add_func("/loot-filter/describe", test_describe);
	return g_test_run();
}
