/*
 * test-professions.c - professions, the materials bag, gathering, crafting (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the shipped data/tables/professions.yaml (the built-in
 * tables) or YAML written here; items from the synthetic templates
 * (fixtures/lf-test-items.c); the session cases use the synthetic world
 * (fixtures/lf-test-session.c) with saves in its temporary directory.
 * Every roll uses a seeded LfRandom.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-world.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfProfessions *
new_professions(void)
{
	LfProfessions *p;

	p = lf_professions_new(NULL);
	g_assert_nonnull(p);
	lf_professions_set_building(p, -1);
	return p;
}

/* learns @profession and lifts it to @skill (training the ranks free) */
static void
learn_at(
	LfProfessions *p,
	const gchar   *profession,
	guint          skill
){
	g_autoptr(GError) error = NULL;

	if (!lf_professions_knows(p, profession)) {
		g_assert_true(lf_professions_learn(p, profession, &error));
		g_assert_no_error(error);
	}
	while (lf_professions_get_max_skill(p, profession) < skill) {
		lf_professions_set_skill(p, profession, lf_professions_get_max_skill(p, profession));
		g_assert_true(lf_professions_train(p, profession, NULL, &error));
		g_assert_no_error(error);
	}
	g_assert_true(lf_professions_set_skill(p, profession, skill));
	g_assert_cmpuint(lf_professions_get_skill(p, profession), ==, skill);
}

/* a minimal valid table; the refusals edit it */
static const gchar good_table[] =
	"provenance:\n  source: t\n  license: t\n"
	"data:\n"
	"  ranks: [{name: One, cap: 10, level: 1, cost: 0}, {name: Two, cap: 20, level: 2, cost: 5}]\n"
	"  professions:\n"
	"    digging: {name: Digging, category: gathering}\n"
	"    making: {name: Making, category: crafting, specialisations: {maker: {name: Maker, rank: 1, masterwork: 100}}}\n"
	"  materials:\n"
	"    dirt: {name: Dirt, kind: ore, weight: 1.0, value: 1}\n"
	"    brick: {name: Brick, kind: metal, weight: 2.0, value: 3}\n"
	"    worm: {name: Worm, kind: bait, bait: true}\n"
	"  nodes:\n"
	"    pile: {profession: digging, skill: 1, respawn: 2, flat: [212, 7], places: [dungeon], yields: [{material: dirt, count: [1, 2], chance: 1000}]}\n"
	"  stations:\n"
	"    kiln: {name: Kiln, buildings: [general-store]}\n"
	"  recipes:\n"
	"    bake: {profession: making, name: Bake, skill: 1, station: kiln, source: starter, reagents: {dirt: 2}, product: {material: brick, count: 1}}\n"
	"  masterwork: {base: 10, per-skill: 2, perfect: 300, cap: 500}\n"
	"  gather: {per-skill: 10, uncommon: 60, rare: 8, skill-cap: 600}\n"
	"  fishing:\n"
	"    profession: digging\n"
	"    bite: [1.0, 2.0]\n"
	"    catches: [{material: dirt, waters: [river], weight: 1}]\n";

/* =========================================================================
 * The table
 * ========================================================================= */

static void
test_table_builtin(void)
{
	g_auto(GStrv) professions = NULL;
	g_auto(GStrv) recipes = NULL;
	g_auto(GStrv) nodes = NULL;
	g_auto(GStrv) stations = NULL;
	g_auto(GStrv) materials = NULL;
	LfProfessionsTable *table;
	guint i;
	static const gchar *const expected[] = {
		"mining", "skinning", "herbalism", "logging", "fishing", "foraging", "blacksmithing", "armoursmithing",
		"leatherworking", "tailoring", "alchemy", "enchanting", "cooking", "jewelcrafting", "fletching"
	};

	table = lf_professions_table_get_default();
	g_assert_nonnull(table);
	professions = lf_professions_table_get_profession_ids(table);
	g_assert_cmpuint(g_strv_length(professions), ==, G_N_ELEMENTS(expected));
	for (i = 0; i < G_N_ELEMENTS(expected); i++)
		g_assert_true(g_strv_contains((const gchar * const *)professions, expected[i]));
	recipes = lf_professions_table_get_recipe_ids(table, NULL);
	g_assert_cmpuint(g_strv_length(recipes), >=, 30);
	nodes = lf_professions_table_get_node_ids(table);
	g_assert_cmpuint(g_strv_length(nodes), >=, 10);
	stations = lf_professions_table_get_station_ids(table);
	g_assert_true(g_strv_contains((const gchar * const *)stations, "forge"));
	g_assert_true(g_strv_contains((const gchar * const *)stations, "alchemy-table"));
	materials = lf_professions_table_get_material_ids(table);
	/* sorted, and U11.1's salvage materials are bag materials */
	for (i = 1; materials[i] != NULL; i++)
		g_assert_cmpint(g_strcmp0(materials[i - 1], materials[i]), <, 0);
	g_assert_true(g_strv_contains((const gchar * const *)materials, "scrap-metal"));
	g_assert_true(g_strv_contains((const gchar * const *)materials, "gem-dust"));
	g_assert_true(g_strv_contains((const gchar * const *)materials, "cloth-scraps"));
	g_assert_cmpstr(lf_professions_table_get_name(table, "blacksmithing"), ==, "Blacksmithing");
	g_assert_cmpstr(lf_professions_table_get_name(table, "blacksmithing/bladesmith"), ==, "Bladesmith");
	g_assert_cmpstr(lf_professions_table_get_name(table, "iron-ingot"), ==, "Iron Ingot");
	g_assert_null(lf_professions_table_get_name(table, "no-such-thing"));
	g_assert_cmpfloat_with_epsilon(lf_professions_table_get_material_weight(table, "bear-hide"), 2.0, 1e-9);
	g_assert_cmpfloat(lf_professions_table_get_material_weight(table, "nothing"), ==, 0.0);

	/* recipes of one profession come by skill */
	g_strfreev(recipes);
	recipes = lf_professions_table_get_recipe_ids(table, "blacksmithing");
	g_assert_cmpstr(recipes[0], ==, "reclaim-scrap");
	for (i = 0; recipes[i] != NULL; i++)
		g_assert_nonnull(lf_professions_table_get_name(table, recipes[i]));
}

/* the table text with @from replaced by @to */
static GVariant *
edited(
	const gchar *from,
	const gchar *to
){
	g_autoptr(GString) text = NULL;
	guint replaced;

	text = g_string_new(good_table);
	replaced = g_string_replace(text, from, to, 1);
	g_assert_cmpuint(replaced, ==, 1);
	return lf_ti_yaml_data(text->str);
}

static void
test_table_refusals(void)
{
	g_autoptr(GVariant) good = NULL;
	g_autoptr(LfProfessionsTable) table = NULL;
	g_autoptr(GError) error = NULL;
	guint i;
	static const struct {
		const gchar *from;
		const gchar *to;
	} cases[] = {
		{ "category: gathering}", "category: farming}" },
		{ "{name: One, cap: 10", "{name: One, cap: 30" },
		{ "reagents: {dirt: 2}", "reagents: {mud: 2}" },
		{ "reagents: {dirt: 2}", "reagents: {dirt: 0}" },
		{ "product: {material: brick, count: 1}", "product: {thing: brick}" },
		{ "product: {material: brick, count: 1}", "product: {item: {group: spoons, index: 1}}" },
		{ "station: kiln", "station: oven" },
		{ "flat: [212, 7], ", "" },
		{ "places: [dungeon]", "places: [sky]" },
		{ "{material: dirt, count: [1, 2], chance: 1000}", "{material: dirt, count: [3, 2], chance: 1000}" },
		{ "buildings: [general-store]", "buildings: [castle]" },
		{ "waters: [river]", "waters: [lava]" },
		{ "bite: [1.0, 2.0]", "bite: [3.0, 2.0]" },
		{ "profession: digging\n    bite", "profession: sailing\n    bite" },
		{ "profession: making, name: Bake", "profession: baking, name: Bake" },
		{ "masterwork: {base: 10", "masterwork: {base: 2000" },
		{ "    dirt: {name: Dirt, kind: ore", "    Dirt!: {name: Dirt, kind: ore" }
	};

	good = lf_ti_yaml_data(good_table);
	table = lf_professions_table_new_from_data(good, &error);
	g_assert_no_error(error);
	g_assert_nonnull(table);
	g_assert_cmpstr(lf_professions_table_get_name(table, "making/maker"), ==, "Maker");

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GVariant) bad = NULL;
		g_autoptr(LfProfessionsTable) refused = NULL;

		bad = edited(cases[i].from, cases[i].to);
		refused = lf_professions_table_new_from_data(bad, &error);
		if (refused != NULL)
			g_error("case %u (%s -> %s) was accepted", i, cases[i].from, cases[i].to);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	/* not a mapping at all */
	{
		g_autoptr(LfProfessionsTable) refused = NULL;
		g_autoptr(GVariant) not_a_table = g_variant_ref_sink(g_variant_new_string("no"));

		refused = lf_professions_table_new_from_data(not_a_table, &error);
		g_assert_null(refused);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
}

/* =========================================================================
 * The bag and the timing act
 * ========================================================================= */

static guint changes;

static void
on_bag_changed(
	LfMaterialsBag *bag,
	const gchar    *material,
	gpointer        user_data
){
	(void)bag;
	(void)material;
	(void)user_data;
	changes++;
}

static void
test_bag(void)
{
	g_autoptr(LfMaterialsBag) bag = NULL;
	g_autoptr(LfMaterialsBag) copy = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) ids = NULL;
	const gchar *material;
	LfItemTier tier;
	gint count;
	gint sum;

	bag = lf_materials_bag_new();
	changes = 0;
	g_signal_connect(bag, "changed", G_CALLBACK(on_bag_changed), NULL);
	g_assert_cmpint(lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_COMMON, 5), ==, 5);
	g_assert_cmpint(lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_NONE, 1), ==, 6);   /* none is common */
	g_assert_cmpint(lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_RARE, 2), ==, 2);
	g_assert_cmpint(lf_materials_bag_add(bag, "coal", LF_ITEM_TIER_UNCOMMON, 3), ==, 3);
	g_assert_cmpuint(changes, ==, 4);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ore"), ==, 8);
	g_assert_cmpint(lf_materials_bag_get_count(bag, "iron-ore", LF_ITEM_TIER_RARE), ==, 2);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "nothing"), ==, 0);
	g_assert_cmpuint(lf_materials_bag_get_stack_count(bag), ==, 3);
	ids = lf_materials_bag_get_materials(bag);
	g_assert_cmpuint(g_strv_length(ids), ==, 2);
	g_assert_cmpstr(ids[0], ==, "coal");

	/* stacks: material order, tiers ascending */
	g_assert_true(lf_materials_bag_get_stack(bag, 1, &material, &tier, &count));
	g_assert_cmpstr(material, ==, "iron-ore");
	g_assert_cmpint(tier, ==, LF_ITEM_TIER_COMMON);
	g_assert_cmpint(count, ==, 6);
	g_assert_false(lf_materials_bag_get_stack(bag, 3, NULL, NULL, NULL));

	/* take: the best first, all or nothing */
	g_assert_true(lf_materials_bag_take(bag, "iron-ore", 3, &sum));
	g_assert_cmpint(sum, ==, 2 * LF_ITEM_TIER_RARE + LF_ITEM_TIER_COMMON);
	g_assert_cmpint(lf_materials_bag_get_count(bag, "iron-ore", LF_ITEM_TIER_RARE), ==, 0);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ore"), ==, 5);
	g_assert_false(lf_materials_bag_take(bag, "iron-ore", 6, &sum));
	g_assert_cmpint(sum, ==, 0);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ore"), ==, 5);
	g_assert_false(lf_materials_bag_take(bag, "iron-ore", 0, NULL));

	/* never below 0, never above the cap */
	g_assert_cmpint(lf_materials_bag_add(bag, "coal", LF_ITEM_TIER_UNCOMMON, -10), ==, 0);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "coal"), ==, 0);
	g_assert_cmpint(lf_materials_bag_add(bag, "stone", LF_ITEM_TIER_COMMON, G_MAXINT), ==,
	                LF_MATERIALS_BAG_MAX_COUNT);

	/* round trip */
	state = g_variant_ref_sink(lf_materials_bag_save_state(bag));
	copy = lf_materials_bag_new();
	g_assert_true(lf_materials_bag_restore_state(copy, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_materials_bag_get_total(copy, "iron-ore"), ==, 5);
	g_assert_cmpint(lf_materials_bag_get_total(copy, "stone"), ==, LF_MATERIALS_BAG_MAX_COUNT);
	g_assert_cmpuint(lf_materials_bag_get_stack_count(copy), ==, lf_materials_bag_get_stack_count(bag));

	/* refusals change nothing */
	{
		static const gchar *const bad[] = {
			"[('ore', 'mythic', 1)]", "[('', 'common', 1)]", "[('ore', 'common', -1)]",
			"[('ore', 'none', 1)]", "[('ore', 'common', 1), ('ore', 'common', 2)]", "[('ore', 'common', 2000000)]"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(bad); i++) {
			g_autoptr(GVariant) v = g_variant_ref_sink(g_variant_new_parsed(bad[i]));

			g_assert_false(lf_materials_bag_restore_state(copy, v, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
			g_assert_cmpint(lf_materials_bag_get_total(copy, "iron-ore"), ==, 5);
		}
		{
			g_autoptr(GVariant) v = g_variant_ref_sink(g_variant_new_string("x"));

			g_assert_false(lf_materials_bag_restore_state(copy, v, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
		}
	}
	lf_materials_bag_clear(copy);
	g_assert_cmpuint(lf_materials_bag_get_stack_count(copy), ==, 0);
}

static void
test_timing_act(void)
{
	g_autoptr(LfTimingAct) act = NULL;
	g_autoptr(LfTimingAct) late = NULL;
	gdouble start;
	gdouble width;
	gdouble perfect;

	g_assert_cmpint(lf_timing_act_grade_at(0.1, 0.4, 0.2, 0.05), ==, LF_TIMING_GRADE_MISS);
	g_assert_cmpint(lf_timing_act_grade_at(0.41, 0.4, 0.2, 0.05), ==, LF_TIMING_GRADE_GOOD);
	g_assert_cmpint(lf_timing_act_grade_at(0.5, 0.4, 0.2, 0.05), ==, LF_TIMING_GRADE_PERFECT);
	g_assert_cmpint(lf_timing_act_grade_at(0.61, 0.4, 0.2, 0.05), ==, LF_TIMING_GRADE_MISS);
	g_assert_cmpint(lf_timing_act_grade_at(NAN, 0.4, 0.2, 0.05), ==, LF_TIMING_GRADE_MISS);

	/* one sweep a second: a triangle wave */
	act = lf_timing_act_new(1.0, 0.4, 0.2, 0.05, 10.0);
	lf_timing_act_get_zone(act, &start, &width, &perfect);
	g_assert_cmpfloat_with_epsilon(start, 0.4, 1e-9);
	lf_timing_act_update(act, 0.25);
	g_assert_cmpfloat_with_epsilon(lf_timing_act_get_position(act), 0.25, 1e-9);
	lf_timing_act_update(act, 1.0);
	g_assert_cmpfloat_with_epsilon(lf_timing_act_get_position(act), 0.75, 1e-9);   /* on its way back */
	lf_timing_act_update(act, 0.25);
	g_assert_cmpfloat_with_epsilon(lf_timing_act_get_position(act), 0.5, 1e-9);
	g_assert_false(lf_timing_act_is_finished(act));
	g_assert_cmpint(lf_timing_act_get_grade(act), ==, LF_TIMING_GRADE_NONE);
	g_assert_cmpint(lf_timing_act_strike(act), ==, LF_TIMING_GRADE_PERFECT);
	g_assert_true(lf_timing_act_is_finished(act));
	/* struck once: it keeps its grade and stops */
	lf_timing_act_update(act, 0.2);
	g_assert_cmpfloat_with_epsilon(lf_timing_act_get_position(act), 0.5, 1e-9);
	g_assert_cmpint(lf_timing_act_strike(act), ==, LF_TIMING_GRADE_PERFECT);

	/* running out is a miss; values out of range are clamped */
	late = lf_timing_act_new(-3.0, 2.0, 5.0, 9.0, 0.5);
	lf_timing_act_get_zone(late, &start, &width, &perfect);
	g_assert_cmpfloat(start, ==, 1.0);
	g_assert_cmpfloat(width, ==, 0.0);
	lf_timing_act_update(late, 0.6);
	g_assert_true(lf_timing_act_is_finished(late));
	g_assert_cmpint(lf_timing_act_get_grade(late), ==, LF_TIMING_GRADE_MISS);
	g_assert_cmpfloat(lf_timing_act_get_timeout(late), ==, 0.5);
}

/* =========================================================================
 * Learning, ranks, specialisations, recipes
 * ========================================================================= */

static void
test_learn_train(void)
{
	g_autoptr(LfProfessions) p = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) known = NULL;
	g_auto(GStrv) recipes = NULL;
	gint cost;

	p = new_professions();
	g_assert_true(lf_professions_is_enabled(p));
	g_assert_false(lf_professions_learn(p, "juggling", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	g_assert_true(lf_professions_learn(p, "blacksmithing", &error));
	g_assert_no_error(error);
	g_assert_false(lf_professions_learn(p, "blacksmithing", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* single player: every profession may be learned */
	g_assert_true(lf_professions_learn(p, "mining", NULL));
	g_assert_true(lf_professions_learn(p, "fishing", NULL));
	g_assert_true(lf_professions_learn(p, "alchemy", NULL));
	g_assert_true(lf_professions_learn(p, "cooking", NULL));
	known = lf_professions_get_known(p);
	g_assert_cmpuint(g_strv_length(known), ==, 5);
	g_assert_cmpuint(lf_professions_get_skill(p, "blacksmithing"), ==, 1);
	g_assert_cmpuint(lf_professions_get_max_skill(p, "blacksmithing"), ==, 25);
	g_assert_cmpint(lf_professions_get_rank(p, "blacksmithing"), ==, 0);
	g_assert_cmpstr(lf_professions_get_rank_name(p, "blacksmithing"), ==, "Novice");
	g_assert_cmpint(lf_professions_get_rank(p, "tailoring"), ==, -1);

	/* the starter recipes the skill reaches came with it */
	recipes = lf_professions_get_recipes(p, "blacksmithing");
	g_assert_true(g_strv_contains((const gchar * const *)recipes, "smelt-iron"));
	g_assert_true(g_strv_contains((const gchar * const *)recipes, "reclaim-scrap"));
	g_assert_false(g_strv_contains((const gchar * const *)recipes, "iron-dagger"));   /* skill 5 */
	g_assert_false(g_strv_contains((const gchar * const *)recipes, "smelt-steel"));   /* trainer */
	lf_professions_set_skill(p, "blacksmithing", 5);
	g_assert_true(lf_professions_knows_recipe(p, "iron-dagger"));

	/* training: the skill near the cap, the level, the gold */
	player = lf_player_new("Smith", NULL);
	lf_entity_set_level(LF_ENTITY(player), 1);
	lf_entity_set_gold(LF_ENTITY(player), 1000);
	cost = lf_professions_get_train_cost(p, "blacksmithing", 1, &error);
	g_assert_cmpint(cost, ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_professions_set_skill(p, "blacksmithing", 25);
	g_assert_false(lf_professions_train(p, "blacksmithing", LF_ENTITY(player), &error));   /* level 3 */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_level(LF_ENTITY(player), 3);
	g_assert_cmpint(lf_professions_get_train_cost(p, "blacksmithing", 3, NULL), ==, 150);
	g_assert_true(lf_professions_train(p, "blacksmithing", LF_ENTITY(player), &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 850);
	g_assert_cmpuint(lf_professions_get_max_skill(p, "blacksmithing"), ==, 50);
	g_assert_cmpstr(lf_professions_get_rank_name(p, "blacksmithing"), ==, "Apprentice");
	lf_entity_set_gold(LF_ENTITY(player), 10);
	lf_professions_set_skill(p, "blacksmithing", 50);
	lf_entity_set_level(LF_ENTITY(player), 20);
	g_assert_false(lf_professions_train(p, "blacksmithing", LF_ENTITY(player), &error));   /* 600 gold */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_professions_get_max_skill(p, "blacksmithing"), ==, 50);

	/* recipes: the trainer's gold, the skill, the specialist's */
	g_assert_true(lf_professions_learn_recipe(p, "smelt-steel", NULL, &error));
	g_assert_no_error(error);
	g_assert_false(lf_professions_learn_recipe(p, "smelt-steel", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_professions_learn_recipe(p, "smelt-mithril", NULL, &error));   /* skill 75 */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_professions_learn_recipe(p, "steel-longsword", NULL, &error));   /* a bladesmith's */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_professions_learn_recipe(p, "iron-longsword", LF_ENTITY(player), &error));   /* 60 gold */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_professions_learn_recipe(p, "no-recipe", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* specialisations: at the rank they need, one per profession */
	g_assert_false(lf_professions_specialise(p, "blacksmithing", "bladesmith", &error));   /* Expert */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_professions_specialise(p, "blacksmithing", "tailor", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	learn_at(p, "blacksmithing", 80);
	g_assert_cmpstr(lf_professions_get_rank_name(p, "blacksmithing"), ==, "Expert");
	g_assert_true(lf_professions_specialise(p, "blacksmithing", "bladesmith", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_professions_get_specialisation(p, "blacksmithing"), ==, "bladesmith");
	g_assert_false(lf_professions_specialise(p, "blacksmithing", "hammersmith", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_professions_learn_recipe(p, "steel-longsword", NULL, &error));
	g_assert_no_error(error);

	/* unlearning forgets the skill, recipes and specialisation */
	g_assert_true(lf_professions_unlearn(p, "blacksmithing"));
	g_assert_false(lf_professions_unlearn(p, "blacksmithing"));
	g_assert_false(lf_professions_knows(p, "blacksmithing"));
	g_assert_null(lf_professions_get_specialisation(p, "blacksmithing"));
	g_assert_false(lf_professions_knows_recipe(p, "smelt-iron"));
	g_assert_false(lf_professions_set_skill(p, "blacksmithing", 10));
}

/* =========================================================================
 * Gathering and nodes
 * ========================================================================= */

/* gathers @rounds times; the average units and the share above common */
static void
gather_stats(
	LfProfessions *p,
	const gchar   *node,
	guint          skill,
	guint          seed,
	guint          rounds,
	gdouble       *out_units,
	gdouble       *out_better
){
	g_autoptr(LfRandom) random = NULL;
	guint total;
	guint better;
	guint i;

	random = lf_random_new(seed);
	lf_materials_bag_clear(lf_professions_get_bag(p));
	total = 0;
	for (i = 0; i < rounds; i++) {
		gint units;

		/* hold the skill: the skill-ups would move it */
		lf_professions_set_skill(p, "mining", skill);
		units = lf_professions_gather(p, node, random, NULL);
		g_assert_cmpint(units, >=, 0);
		total += (guint)units;
	}
	better = (guint)(lf_materials_bag_get_count(lf_professions_get_bag(p), "iron-ore", LF_ITEM_TIER_UNCOMMON) +
	                 lf_materials_bag_get_count(lf_professions_get_bag(p), "iron-ore", LF_ITEM_TIER_RARE));
	*out_units = (gdouble)total / (gdouble)rounds;
	*out_better = (gdouble)better / (gdouble)MAX(lf_materials_bag_get_total(lf_professions_get_bag(p), "iron-ore"), 1);
}

static void
test_gather_yields(void)
{
	g_autoptr(LfProfessions) p = NULL;
	g_autoptr(LfProfessions) twin = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRandom) a = NULL;
	g_autoptr(LfRandom) b = NULL;
	gdouble low_units;
	gdouble low_better;
	gdouble high_units;
	gdouble high_better;
	guint gained;
	guint i;

	p = new_professions();
	g_assert_cmpint(lf_professions_gather(p, "iron-vein", NULL, &error), ==, -1);   /* not learned */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_professions_gather(p, "no-node", NULL, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	learn_at(p, "mining", 1);
	g_assert_cmpint(lf_professions_gather(p, "silver-vein", NULL, &error), ==, -1);   /* skill 40 */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the same seed yields the same */
	twin = new_professions();
	learn_at(twin, "mining", 1);
	a = lf_random_new(42);
	b = lf_random_new(42);
	for (i = 0; i < 20; i++)
		g_assert_cmpint(lf_professions_gather(p, "iron-vein", a, NULL), ==,
		                lf_professions_gather(twin, "iron-vein", b, NULL));
	g_assert_cmpstr(lf_professions_get_last_gather(p), ==, lf_professions_get_last_gather(twin));
	/* the skill rose from gathering an orange node */
	gained = lf_professions_get_skill(p, "mining");
	g_assert_cmpuint(gained, >, 1);

	/* more skill past the node: more units and better tiers */
	learn_at(p, "mining", 1);
	gather_stats(p, "iron-vein", 1, 7, 3000, &low_units, &low_better);
	learn_at(p, "mining", 100);
	gather_stats(p, "iron-vein", 100, 7, 3000, &high_units, &high_better);
	g_test_message("skill 1: %.3f units, %.3f better; skill 100: %.3f units, %.3f better", low_units, low_better,
	               high_units, high_better);
	g_assert_cmpfloat(high_units, >, low_units + 0.4);
	g_assert_cmpfloat(high_better, >, low_better * 2.0);
	/* yields stay in the table's ranges: iron 1..3 (+1), coal 1..2 (+1), amber 1 (+1) */
	g_assert_cmpfloat(high_units, <, 3.0 + 1.5 + 0.08 + 2.0);
	g_assert_cmpfloat(low_units, >, 1.5);
}

static guint gathered_hooks;

static gboolean
double_iron(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	gathered_hooks++;
	if (g_strcmp0(lf_hook_event_get_string(event, "material"), "iron-ore") == 0) {
		lf_hook_event_set_int(event, "count", 100);
		lf_hook_event_set_string(event, "tier", "epic");
	}
	return FALSE;
}

static void
test_nodes(void)
{
	g_autoptr(LfProfessions) p = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRandom) random = NULL;
	const gchar *id;
	gfloat at[3] = { 10.0f, 0.0f, 5.0f };
	gfloat position[3];
	gfloat eye[3] = { 10.0f, 1.6f, 2.0f };
	gfloat forward[3] = { 0.0f, -0.3f, 1.0f };
	gfloat away[3] = { 1.0f, 0.0f, 0.0f };
	gfloat offset[3] = { 100.0f, 0.0f, -50.0f };
	gboolean ready;
	guint64 respawn;
	gint index;

	p = new_professions();
	learn_at(p, "mining", 10);
	random = lf_random_new(3);
	lf_professions_set_time(p, 1000000);
	g_assert_cmpint(lf_professions_add_node(p, "no-node", at), ==, -1);
	index = lf_professions_add_node(p, "iron-vein", at);
	g_assert_cmpint(index, ==, 0);
	g_assert_cmpuint(lf_professions_get_node_count(p), ==, 1);
	g_assert_true(lf_professions_get_node(p, 0, &id, position, &ready, &respawn));
	g_assert_cmpstr(id, ==, "iron-vein");
	g_assert_true(ready);
	g_assert_cmpuint(respawn, ==, 0);
	g_assert_false(lf_professions_get_node(p, 1, NULL, NULL, NULL, NULL));

	/* aimed at: found within reach; looking away or too far: not */
	g_assert_cmpint(lf_professions_find_node(p, eye, forward), ==, 0);
	g_assert_cmpint(lf_professions_find_node(p, eye, away), ==, -1);
	eye[2] = -20.0f;
	g_assert_cmpint(lf_professions_find_node(p, eye, forward), ==, -1);

	/* gathered: it grows back after the node's 24 hours */
	g_assert_cmpint(lf_professions_gather_node(p, 0, random, &error), >, 0);
	g_assert_no_error(error);
	g_assert_true(lf_professions_get_node(p, 0, NULL, NULL, &ready, &respawn));
	g_assert_false(ready);
	g_assert_cmpuint(respawn, ==, 24 * 3600);
	g_assert_cmpint(lf_professions_gather_node(p, 0, random, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	eye[2] = 2.0f;
	g_assert_cmpint(lf_professions_find_node(p, eye, forward), ==, -1);   /* not ready: not found */
	lf_professions_set_time(p, 1000000 + 24 * 3600 - 1);
	g_assert_true(lf_professions_get_node(p, 0, NULL, NULL, &ready, &respawn));
	g_assert_false(ready);
	g_assert_cmpuint(respawn, ==, 1);
	lf_professions_set_time(p, 1000000 + 24 * 3600);
	g_assert_true(lf_professions_get_node(p, 0, NULL, NULL, &ready, NULL));
	g_assert_true(ready);
	g_assert_cmpint(lf_professions_gather_node(p, 0, random, &error), >, 0);
	g_assert_cmpint(lf_professions_gather_node(p, 5, random, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the floating origin moves them */
	lf_professions_translate(p, offset);
	g_assert_true(lf_professions_get_node(p, 0, NULL, position, NULL, NULL));
	g_assert_cmpfloat(position[0], ==, 110.0f);
	g_assert_cmpfloat(position[2], ==, -45.0f);
	lf_professions_clear_nodes(p);
	g_assert_cmpuint(lf_professions_get_node_count(p), ==, 0);

	/* skinning a corpse by the foe's mobile id */
	g_assert_cmpint(lf_professions_skin(p, 4, random, &error), ==, -1);   /* not learned */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	learn_at(p, "skinning", 40);
	g_assert_cmpint(lf_professions_skin(p, 4, random, &error), >, 0);
	g_assert_cmpint(lf_materials_bag_get_total(lf_professions_get_bag(p), "bear-hide"), >, 0);
	g_assert_cmpint(lf_professions_skin(p, 99, random, &error), ==, -1);   /* nothing skins it */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
}

/* =========================================================================
 * Crafting
 * ========================================================================= */

static void
test_craft_outcomes(void)
{
	g_autoptr(LfProfessions) p = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	LfMaterialsBag *bag;
	LfItem *item;
	LfItemTier tier;

	p = new_professions();
	bag = lf_professions_get_bag(p);
	random = lf_random_new(11);
	templates = lf_ti_template_table();
	lf_professions_set_item_templates(p, templates);
	player = lf_player_new("Crafter", NULL);

	/* refusals: unknown, not known, no station, no reagents */
	g_assert_cmpint(lf_professions_craft(p, "nothing", LF_TIMING_GRADE_GOOD, NULL, random, NULL, &error), ==,
	                LF_ITEM_TIER_NONE);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_professions_can_craft(p, "smelt-iron", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	learn_at(p, "blacksmithing", 1);
	g_assert_false(lf_professions_can_craft(p, "smelt-iron", &error));   /* the forge */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "Forge"));
	g_clear_error(&error);
	lf_professions_set_building(p, LF_BUILDING_TYPE_TAVERN);
	g_assert_false(lf_professions_station_available(p, "forge"));
	g_assert_true(lf_professions_station_available(p, "hearth"));
	g_assert_true(lf_professions_station_available(p, NULL));
	lf_professions_set_building(p, LF_BUILDING_TYPE_WEAPON_SMITH);
	g_assert_true(lf_professions_station_available(p, "forge"));
	g_assert_false(lf_professions_can_craft(p, "smelt-iron", &error));   /* no ore */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "Iron Ore"));
	g_clear_error(&error);

	/* a bag product at the reagents' tier; the reagents are gone */
	lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_UNCOMMON, 2);
	lf_materials_bag_add(bag, "coal", LF_ITEM_TIER_UNCOMMON, 1);
	tier = lf_professions_craft(p, "smelt-iron", LF_TIMING_GRADE_GOOD, NULL, random, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpint(tier, >=, LF_ITEM_TIER_UNCOMMON);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ore"), ==, 0);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "coal"), ==, 0);
	g_assert_cmpint(lf_materials_bag_get_count(bag, "iron-ingot", tier), ==, 1);
	g_assert_nonnull(lf_professions_get_last_result(p));
	g_assert_nonnull(strstr(lf_professions_get_last_result(p), "Smelt Iron"));

	/* a miss lowers the tier (never below poor, no masterwork) */
	lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_COMMON, 2);
	lf_materials_bag_add(bag, "coal", LF_ITEM_TIER_COMMON, 1);
	tier = lf_professions_craft(p, "smelt-iron", LF_TIMING_GRADE_MISS, NULL, random, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpint(tier, ==, LF_ITEM_TIER_POOR);
	g_assert_false(lf_professions_get_last_masterwork(p));

	/* an item product goes to the player, tiered by the gear rules */
	lf_professions_set_skill(p, "blacksmithing", 5);
	lf_materials_bag_add(bag, "iron-ingot", LF_ITEM_TIER_RARE, 2);
	g_assert_cmpint(lf_professions_craft(p, "iron-dagger", LF_TIMING_GRADE_GOOD, NULL, random, NULL, &error), ==,
	                LF_ITEM_TIER_NONE);   /* no one to receive it */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ingot"), >=, 2);   /* nothing was taken */
	item = NULL;
	tier = lf_professions_craft(p, "iron-dagger", LF_TIMING_GRADE_GOOD, LF_ENTITY(player), random, &item, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	g_assert_cmpint(tier, >=, LF_ITEM_TIER_RARE);
	g_assert_cmpint(lf_item_get_tier(item), ==, tier);
	g_assert_cmpint(lf_item_get_group(item), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(lf_item_get_item_level(item), >=, 1);
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(player)), item));
	/* rare gear rolls affixes */
	g_assert_cmpuint(lf_item_get_affix_count(item), >, 0);

	/* jewelcrafting cuts Daggerfall's gems for the sockets */
	learn_at(p, "jewelcrafting", 1);
	lf_professions_set_building(p, LF_BUILDING_TYPE_GEM_STORE);
	lf_materials_bag_add(bag, "rough-amber", LF_ITEM_TIER_COMMON, 1);
	item = NULL;
	tier = lf_professions_craft(p, "cut-amber", LF_TIMING_GRADE_GOOD, LF_ENTITY(player), random, &item, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	g_assert_cmpint(lf_item_get_group(item), ==, LF_ITEM_GROUP_GEMS);
	g_assert_cmpint(lf_item_get_group_index(item), ==, 7);

	/* fletching makes a stack of arrows */
	learn_at(p, "fletching", 5);
	lf_professions_set_building(p, LF_BUILDING_TYPE_WEAPON_SMITH);
	lf_materials_bag_add(bag, "arrow-shaft", LF_ITEM_TIER_COMMON, 10);
	lf_materials_bag_add(bag, "feather", LF_ITEM_TIER_COMMON, 5);
	lf_materials_bag_add(bag, "iron-ingot", LF_ITEM_TIER_COMMON, 1);
	item = NULL;
	lf_professions_craft(p, "iron-arrows", LF_TIMING_GRADE_GOOD, LF_ENTITY(player), random, &item, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	g_assert_cmpint(lf_item_get_stack_count(item), >=, 10);

	/* a potion needs the session's magic: refused here, nothing taken */
	learn_at(p, "alchemy", 1);
	lf_professions_set_building(p, LF_BUILDING_TYPE_ALCHEMIST);
	lf_materials_bag_add(bag, "marshwort", LF_ITEM_TIER_COMMON, 2);
	lf_materials_bag_add(bag, "cave-moss", LF_ITEM_TIER_COMMON, 1);
	g_assert_cmpint(lf_professions_craft(p, "draught-stamina", LF_TIMING_GRADE_GOOD, LF_ENTITY(player), random,
	                                     NULL, &error), ==, LF_ITEM_TIER_NONE);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "marshwort"), ==, 2);
}

static void
test_masterwork_odds(void)
{
	g_autoptr(LfProfessions) p = NULL;
	g_autoptr(LfRandom) random = NULL;
	LfMaterialsBag *bag;
	guint masterworks;
	guint rounds;
	gint chance;
	guint i;

	p = new_professions();
	bag = lf_professions_get_bag(p);
	lf_professions_set_building(p, LF_BUILDING_TYPE_WEAPON_SMITH);
	learn_at(p, "blacksmithing", 1);
	/* base 20, +3 per skill past the recipe's, cap 400; perfect x3, miss 0 */
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_GOOD), ==, 20);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_NONE), ==, 20);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_PERFECT), ==, 60);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_MISS), ==, 0);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "nothing", LF_TIMING_GRADE_GOOD), ==, 0);
	learn_at(p, "blacksmithing", 21);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_GOOD), ==, 80);
	learn_at(p, "blacksmithing", 125);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_GOOD), ==, 20 + 3 * 124);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_PERFECT), ==, 1000);
	/* a specialist: its own recipes fully, the rest of the craft by half */
	learn_at(p, "blacksmithing", 80);
	g_assert_true(lf_professions_specialise(p, "blacksmithing", "bladesmith", NULL));
	g_assert_true(lf_professions_learn_recipe(p, "steel-longsword", NULL, NULL));
	chance = lf_professions_get_masterwork_chance(p, "steel-longsword", LF_TIMING_GRADE_GOOD);
	g_assert_cmpint(chance, ==, 20 + 3 * (80 - 45) + 120);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_GOOD), ==,
	                MIN(400, 20 + 3 * (80 - 1) + 60));
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-steel", LF_TIMING_GRADE_GOOD), ==,
	                20 + 3 * (80 - 25) + 60);
	learn_at(p, "blacksmithing", 125);
	g_assert_cmpint(lf_professions_get_masterwork_chance(p, "smelt-iron", LF_TIMING_GRADE_GOOD), ==, 400);   /* the cap */

	/* the seeded rolls land near the odds: skill 21 on smelt-iron (8 %) */
	learn_at(p, "blacksmithing", 1);
	lf_professions_unlearn(p, "blacksmithing");
	learn_at(p, "blacksmithing", 21);
	random = lf_random_new(5);
	rounds = 4000;
	masterworks = 0;
	for (i = 0; i < rounds; i++) {
		LfItemTier tier;

		lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_COMMON, 2);
		lf_materials_bag_add(bag, "coal", LF_ITEM_TIER_COMMON, 1);
		/* skill-ups would move the odds: hold the skill */
		lf_professions_set_skill(p, "blacksmithing", 21);
		tier = lf_professions_craft(p, "smelt-iron", LF_TIMING_GRADE_GOOD, NULL, random, NULL, NULL);
		g_assert_cmpint(tier, !=, LF_ITEM_TIER_NONE);
		/* a masterwork lifts the tier one step past the reagents' common */
		g_assert_cmpint(tier, ==, lf_professions_get_last_masterwork(p) ? LF_ITEM_TIER_UNCOMMON : LF_ITEM_TIER_COMMON);
		masterworks += lf_professions_get_last_masterwork(p) ? 1 : 0;
	}
	g_test_message("masterworks: %u of %u (odds 80 per mille)", masterworks, rounds);
	g_assert_cmpuint(masterworks, >, rounds * 60 / 1000);
	g_assert_cmpuint(masterworks, <, rounds * 100 / 1000);

	/* perfect strikes: about three times as many */
	masterworks = 0;
	for (i = 0; i < rounds; i++) {
		lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_COMMON, 2);
		lf_materials_bag_add(bag, "coal", LF_ITEM_TIER_COMMON, 1);
		lf_professions_set_skill(p, "blacksmithing", 21);
		lf_professions_craft(p, "smelt-iron", LF_TIMING_GRADE_PERFECT, NULL, random, NULL, NULL);
		masterworks += lf_professions_get_last_masterwork(p) ? 1 : 0;
	}
	g_assert_cmpuint(masterworks, >, rounds * 200 / 1000);
	g_assert_cmpuint(masterworks, <, rounds * 280 / 1000);
}

static void
test_craft_act(void)
{
	g_autoptr(LfProfessions) p = NULL;
	g_autoptr(GError) error = NULL;
	LfMaterialsBag *bag;
	LfTimingAct *act;
	gdouble start;
	gdouble width;
	guint steps;

	p = new_professions();
	bag = lf_professions_get_bag(p);
	lf_professions_set_building(p, LF_BUILDING_TYPE_WEAPON_SMITH);
	learn_at(p, "blacksmithing", 1);
	g_assert_false(lf_professions_begin_craft(p, "smelt-iron", &error));   /* no ore */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_professions_strike(p), ==, LF_TIMING_GRADE_NONE);   /* nothing running */

	lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_COMMON, 4);
	lf_materials_bag_add(bag, "coal", LF_ITEM_TIER_COMMON, 2);
	g_assert_true(lf_professions_begin_craft(p, "smelt-iron", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_professions_get_crafting(p), ==, "smelt-iron");
	g_assert_false(lf_professions_begin_craft(p, "smelt-iron", &error));   /* one at a time */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	act = lf_professions_get_craft_act(p);
	g_assert_nonnull(act);
	/* nothing is taken until it finishes */
	g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ore"), ==, 4);
	/* wait for the marker inside the zone, then strike */
	lf_timing_act_get_zone(act, &start, &width, NULL);
	for (steps = 0; steps < 1000; steps++) {
		gdouble at = lf_timing_act_get_position(act);

		if (at > start + 0.02 && at < start + width - 0.02)
			break;
		lf_professions_update(p, 0.005);
	}
	g_assert_cmpuint(steps, <, 1000);
	g_assert_cmpint(lf_professions_strike(p), >=, LF_TIMING_GRADE_GOOD);
	g_assert_null(lf_professions_get_crafting(p));
	g_assert_null(lf_professions_get_craft_act(p));
	g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ingot"), ==, 1);

	/* left alone it runs out: a miss (a poor ingot) */
	g_assert_true(lf_professions_begin_craft(p, "smelt-iron", NULL));
	for (steps = 0; steps < 2000 && lf_professions_get_crafting(p) != NULL; steps++)
		lf_professions_update(p, 0.01);
	g_assert_null(lf_professions_get_crafting(p));
	g_assert_cmpint(lf_materials_bag_get_count(bag, "iron-ingot", LF_ITEM_TIER_POOR), ==, 1);

	/* a cancelled craft takes nothing */
	lf_materials_bag_add(bag, "iron-ore", LF_ITEM_TIER_COMMON, 2);
	lf_materials_bag_add(bag, "coal", LF_ITEM_TIER_COMMON, 1);
	g_assert_true(lf_professions_begin_craft(p, "smelt-iron", NULL));
	lf_professions_cancel_craft(p);
	g_assert_null(lf_professions_get_crafting(p));
	g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ore"), ==, 2);
}

static void
test_eat_bait(void)
{
	g_autoptr(LfProfessions) p = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	gint before;

	p = new_professions();
	player = lf_player_new("Eater", NULL);
	lf_entity_set_max_health(LF_ENTITY(player), 100);
	lf_entity_set_health(LF_ENTITY(player), 10);
	g_assert_false(lf_professions_eat(p, "grilled-fish", LF_ENTITY(player), &error));   /* none held */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_professions_eat(p, "iron-ore", LF_ENTITY(player), &error));   /* not food */
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_materials_bag_add(lf_professions_get_bag(p), "grilled-fish", LF_ITEM_TIER_COMMON, 1);
	before = lf_entity_get_health(LF_ENTITY(player));
	g_assert_true(lf_professions_eat(p, "grilled-fish", LF_ENTITY(player), &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, before + 12);
	g_assert_cmpint(lf_materials_bag_get_total(lf_professions_get_bag(p), "grilled-fish"), ==, 0);

	g_assert_null(lf_professions_get_bait(p));
	g_assert_true(lf_professions_set_bait(p, "lure", &error));
	g_assert_cmpstr(lf_professions_get_bait(p), ==, "lure");
	g_assert_false(lf_professions_set_bait(p, "iron-ore", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpstr(lf_professions_get_bait(p), ==, "lure");
	g_assert_true(lf_professions_set_bait(p, NULL, NULL));
	g_assert_null(lf_professions_get_bait(p));
}

/* =========================================================================
 * State
 * ========================================================================= */

static void
test_state_round_trip(void)
{
	g_autoptr(LfProfessions) p = NULL;
	g_autoptr(LfProfessions) q = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	gfloat at[3] = { 0.0f, 0.0f, 0.0f };
	gboolean ready;
	guint64 respawn;

	p = new_professions();
	lf_professions_set_time(p, 5000);
	learn_at(p, "blacksmithing", 80);
	learn_at(p, "mining", 12);
	g_assert_true(lf_professions_specialise(p, "blacksmithing", "hammersmith", NULL));
	g_assert_true(lf_professions_learn_recipe(p, "steel-warhammer", NULL, NULL));
	lf_materials_bag_add(lf_professions_get_bag(p), "iron-ore", LF_ITEM_TIER_RARE, 3);
	lf_materials_bag_add(lf_professions_get_bag(p), "grubs", LF_ITEM_TIER_COMMON, 7);
	g_assert_true(lf_professions_set_bait(p, "grubs", NULL));
	lf_professions_add_node(p, "iron-vein", at);
	g_assert_cmpint(lf_professions_gather_node(p, 0, NULL, NULL), >=, 0);

	state = g_variant_ref_sink(lf_professions_save_state(p));
	q = new_professions();
	lf_professions_set_time(q, 5000);
	g_assert_true(lf_professions_restore_state(q, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_professions_get_skill(q, "blacksmithing"), ==, 80);
	g_assert_cmpuint(lf_professions_get_max_skill(q, "blacksmithing"), ==, 100);
	g_assert_cmpuint(lf_professions_get_skill(q, "mining"), ==, lf_professions_get_skill(p, "mining"));
	g_assert_cmpstr(lf_professions_get_specialisation(q, "blacksmithing"), ==, "hammersmith");
	g_assert_true(lf_professions_knows_recipe(q, "steel-warhammer"));
	g_assert_true(lf_professions_knows_recipe(q, "smelt-iron"));
	g_assert_cmpint(lf_materials_bag_get_count(lf_professions_get_bag(q), "iron-ore", LF_ITEM_TIER_RARE), ==,
	                lf_materials_bag_get_count(lf_professions_get_bag(p), "iron-ore", LF_ITEM_TIER_RARE));
	g_assert_cmpint(lf_materials_bag_get_total(lf_professions_get_bag(q), "grubs"), >=, 7);
	g_assert_cmpstr(lf_professions_get_bait(q), ==, "grubs");
	/* the node timer came along (the same space key: "none" without a world) */
	lf_professions_add_node(q, "iron-vein", at);
	g_assert_true(lf_professions_get_node(q, 0, NULL, NULL, &ready, &respawn));
	g_assert_false(ready);
	g_assert_cmpuint(respawn, ==, 24 * 3600);

	/* bad states change nothing */
	{
		static const gchar *const bad[] = {
			"{'state': <(uint32 64, [('juggling', uint32 1, uint32 25)], @as [])>}",
			"{'state': <(uint32 64, [('mining', uint32 30, uint32 25)], @as [])>}",
			"{'state': <(uint32 64, [('mining', uint32 1, uint32 25)], ['no-recipe'])>}",
			"{'specialisations': <{'mining': 'bladesmith'}>}",
			"{'bag': <[('ore', 'mythic', 1)]>}",
			"{'bait': <'iron-ore'>}"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(bad); i++) {
			g_autoptr(GVariant) v = g_variant_ref_sink(g_variant_new_parsed(bad[i]));

			g_assert_false(lf_professions_restore_state(q, v, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
			g_assert_cmpuint(lf_professions_get_skill(q, "blacksmithing"), ==, 80);
		}
		{
			g_autoptr(GVariant) v = g_variant_ref_sink(g_variant_new_string("x"));

			g_assert_false(lf_professions_restore_state(q, v, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
		}
	}
	/* an empty state is no professions at all */
	{
		g_autoptr(GVariant) empty = g_variant_ref_sink(g_variant_new_parsed("@a{sv} {}"));

		g_assert_true(lf_professions_restore_state(q, empty, &error));
		g_assert_no_error(error);
		g_assert_false(lf_professions_knows(q, "blacksmithing"));
		g_assert_cmpuint(lf_materials_bag_get_stack_count(lf_professions_get_bag(q)), ==, 0);
	}
	lf_professions_reset(p);
	g_assert_false(lf_professions_knows(p, "mining"));
	g_assert_null(lf_professions_get_bait(p));
}

/* =========================================================================
 * U11.1's salvage in the bag
 * ========================================================================= */

static void
test_gear_bag(void)
{
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfMaterialsBag) bag = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) materials = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) names = NULL;
	gint gained;

	gear = lf_gear_new(NULL);
	random = lf_random_new(9);
	lf_gear_add_material(gear, "scrap-metal", 4);
	bag = lf_materials_bag_new();
	g_assert_null(lf_gear_get_materials_bag(gear));

	/* handed over: what was salvaged moves into the bag */
	lf_gear_set_materials_bag(gear, bag);
	g_assert_true(lf_gear_get_materials_bag(gear) == bag);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "scrap-metal"), ==, 4);
	g_assert_cmpint(lf_gear_get_material(gear, "scrap-metal"), ==, 4);
	names = lf_gear_get_material_names(gear);
	g_assert_cmpstr(names[0], ==, "scrap-metal");

	/* salvage adds at the piece's tier */
	templates = lf_ti_template_table();
	player = lf_player_new("Salvager", NULL);
	lf_entity_set_gold(LF_ENTITY(player), 10000);
	sword = lf_item_new_weapon(templates, 7, 1, NULL);
	g_assert_true(lf_gear_apply_tier(gear, sword, LF_ITEM_TIER_RARE, 10, random));
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), sword);
	gained = lf_gear_salvage(gear, LF_ENTITY(player), sword, &error);
	g_assert_no_error(error);
	g_assert_cmpint(gained, >, 0);
	g_assert_cmpint(lf_materials_bag_get_count(bag, "scrap-metal", LF_ITEM_TIER_RARE), ==, gained);
	g_assert_cmpint(lf_gear_get_material(gear, "scrap-metal"), ==, 4 + gained);

	/* reforging takes its scrap from the bag */
	dagger = lf_item_new_weapon(templates, 0, 1, NULL);
	g_assert_true(lf_gear_apply_tier(gear, dagger, LF_ITEM_TIER_UNCOMMON, 5, random));
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), dagger);
	g_assert_true(lf_gear_reforge(gear, LF_ENTITY(player), dagger, random, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_materials_bag_get_total(bag, "scrap-metal"), ==, 4 + gained - 2);

	/* the gear section keeps no materials of its own now */
	state = g_variant_ref_sink(lf_gear_save_state(gear));
	materials = g_variant_lookup_value(state, "materials", G_VARIANT_TYPE("a{si}"));
	g_assert_nonnull(materials);
	g_assert_cmpuint(g_variant_n_children(materials), ==, 0);

	/* an old gear section's materials load into the bag (common) */
	{
		g_autoptr(GVariant) old = g_variant_ref_sink(g_variant_new_parsed(
			"{'drought': <uint32 0>, 'materials': <{'gem-dust': 6, 'cloth-scraps': 2}>, 'essence': <3>}"));

		g_assert_true(lf_gear_restore_state(gear, old, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_materials_bag_get_count(bag, "gem-dust", LF_ITEM_TIER_COMMON), ==, 6);
		g_assert_cmpint(lf_materials_bag_get_total(bag, "cloth-scraps"), ==, 2);
		g_assert_cmpint(lf_materials_bag_get_total(bag, "scrap-metal"), ==, 0);   /* the restore replaced it */
	}
	lf_gear_reset(gear);
	g_assert_cmpuint(lf_materials_bag_get_stack_count(bag), ==, 0);
	lf_gear_set_materials_bag(gear, NULL);
	g_assert_null(lf_gear_get_materials_bag(gear));
}

/* =========================================================================
 * The session
 * ========================================================================= */

static guint crafted_hooks;

static gboolean
on_crafted(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	g_assert_nonnull(lf_hook_event_get_string(event, "recipe"));
	g_assert_nonnull(lf_hook_event_get_string(event, "tier"));
	crafted_hooks++;
	return FALSE;
}

static void
test_session(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfProfessions *p;
	LfSaveGame *save;
	LfGear *gear;
	guint handler;
	gint64 encumbrance;

	lf_ts_world_setup(&world);
	/* town blocks with building interiors (the world-data station record) */
	g_free(lf_tl_make_spaces_world(world.root));
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_m6_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "saves-dir", saves, NULL);
	session = lf_ts_world_new_session(&world);
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	p = lf_professions_get_for_session(session);
	g_assert_nonnull(p);
	g_assert_true(lf_professions_attach(session) == p);
	g_assert_nonnull(lf_fishing_get_for_session(session));

	/* off by default: the base game */
	g_assert_false(lf_professions_is_enabled(p));
	g_assert_cmpuint(lf_professions_get_node_count(p), ==, 0);
	g_object_set(world.config, "professions-enabled", TRUE, NULL);
	g_assert_true(lf_professions_is_enabled(p));

	/* the gear's materials live in our bag */
	gear = lf_gear_get_for_session(session);
	g_assert_nonnull(gear);
	g_assert_true(lf_gear_get_materials_bag(gear) == lf_professions_get_bag(p));

	/* the hooks: profession-gathered may change a yield, profession-crafted tells */
	gathered_hooks = 0;
	crafted_hooks = 0;
	handler = lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_PROFESSION_GATHERED, "test",
	                                   double_iron, NULL, NULL, 0);
	lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_PROFESSION_CRAFTED, "test", on_crafted, NULL,
	                         NULL, 0);
	g_assert_true(lf_professions_learn(p, "mining", NULL));
	g_assert_cmpint(lf_professions_gather(p, "iron-vein", NULL, &error), >=, 100);
	g_assert_no_error(error);
	g_assert_cmpuint(gathered_hooks, >, 0);
	g_assert_cmpint(lf_materials_bag_get_count(lf_professions_get_bag(p), "iron-ore", LF_ITEM_TIER_EPIC), ==, 100);
	lf_hook_bus_disconnect(lf_session_get_hooks(session), handler);

	/* the stations: anywhere with the option */
	g_assert_true(lf_professions_learn(p, "blacksmithing", NULL));
	lf_materials_bag_add(lf_professions_get_bag(p), "coal", LF_ITEM_TIER_COMMON, 5);
	g_assert_false(lf_professions_can_craft(p, "smelt-iron", NULL));
	/* gaps (G10): a world-data station record places an anvil in a town's building interior */
	{
		g_autoptr(GPtrArray) records = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_data_station_free);
		LfWorldDataStation *st;
		LfWorld *w = lf_session_get_world(session);
		LfLocation *town;
		gfloat feet[3];
		guint region;
		guint location;

		g_assert_true(lf_maps_file_find_location(lf_world_get_maps(w), NULL, LF_TS_TOWN_NAME, &region, &location,
		                                         &error));
		town = lf_maps_file_get_location(lf_world_get_maps(w), region, location, &error);
		g_assert_no_error(error);
		g_assert_true(lf_world_enter_building(w, town, 0, 0, 1, -1, &error));
		g_assert_no_error(error);
		g_assert_nonnull(lf_world_get_block_name(w));
		g_assert_false(lf_professions_station_available(p, "loom"));
		lf_session_get_player_position(session, feet);
		st = g_new0(LfWorldDataStation, 1);
		st->station = g_strdup("loom");
		st->block = g_strdup(lf_world_get_block_name(w));
		st->record = 1;
		st->location = g_strdup(LF_TS_TOWN_NAME);
		/* the record units of the player's spot (the interior builder's conversion, backwards) */
		st->position[0] = feet[0] / LF_WORLD_SCALE;
		st->position[1] = -feet[1] / LF_WORLD_SCALE;
		st->position[2] = -feet[2] / LF_WORLD_SCALE;
		g_ptr_array_add(records, st);
		lf_world_data_add_stations(lf_world_data_get_for_vfs(lf_session_get_vfs(session)), "test", records, "test",
		                           0);
		/* placed on the next entering of the building, gone outside it */
		g_assert_true(lf_world_exit_interior(w, &error));
		g_assert_no_error(error);
		g_assert_true(lf_world_enter_building(w, town, 0, 0, 1, -1, &error));
		g_assert_no_error(error);
		g_assert_true(lf_professions_station_available(p, "loom"));
		g_assert_true(lf_world_exit_interior(w, &error));
		g_assert_no_error(error);
		g_assert_false(lf_professions_station_available(p, "loom"));
		lf_world_data_remove_owner(lf_world_data_get_for_vfs(lf_session_get_vfs(session)), "test");
		lf_location_unref(town);
	}
	g_object_set(world.config, "professions-stations-anywhere", TRUE, NULL);
	g_assert_true(lf_professions_can_craft(p, "smelt-iron", NULL));
	g_object_set(world.config, "professions-timing-acts", FALSE, NULL);
	g_assert_true(lf_professions_begin_craft(p, "smelt-iron", &error));   /* finishes at once */
	g_assert_no_error(error);
	g_assert_null(lf_professions_get_crafting(p));
	g_assert_cmpuint(crafted_hooks, ==, 1);

	/* the bag's weight against encumbrance (professions.bag-weight) */
	encumbrance = lf_formulas_max_encumbrance(100);
	g_object_set(world.config, "professions-bag-weight", 1.0, NULL);
	g_assert_cmpfloat(lf_professions_get_bag_weight(p), >, 40.0);
	g_assert_cmpint(lf_formulas_max_encumbrance(100), <, encumbrance);
	g_object_set(world.config, "professions-bag-weight", 0.0, NULL);
	g_assert_cmpint(lf_formulas_max_encumbrance(100), ==, encumbrance);

	/* the save section round trip */
	save = lf_session_get_save_game(session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_PROFESSIONS_SAVE_SECTION), ==, 1);
	g_assert_true(lf_save_game_save(save, "prof", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_professions_unlearn(p, "mining");
	lf_materials_bag_clear(lf_professions_get_bag(p));
	g_assert_true(lf_save_game_load(save, "prof", &error));
	g_assert_no_error(error);
	g_assert_true(lf_professions_knows(p, "mining"));
	g_assert_true(lf_professions_knows(p, "blacksmithing"));
	g_assert_cmpint(lf_materials_bag_get_count(lf_professions_get_bag(p), "iron-ore", LF_ITEM_TIER_EPIC), >=, 98);

	/* a save without the section (older than M13): no professions; the
	 * gear's old materials stay in the bag */
	lf_gear_set_materials_bag(gear, NULL);
	lf_gear_add_material(gear, "gem-dust", 5);
	g_assert_true(lf_save_game_unregister_section(save, LF_PROFESSIONS_SAVE_SECTION));
	g_assert_true(lf_save_game_save(save, "old", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_gear_set_materials_bag(gear, lf_professions_get_bag(p));
	g_assert_true(lf_save_game_load(save, "old", &error));
	g_assert_no_error(error);
	g_assert_false(lf_professions_knows(p, "mining"));
	g_assert_cmpint(lf_materials_bag_get_total(lf_professions_get_bag(p), "gem-dust"), ==, 5);

	/* lf.professions from Lua */
	if (lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_autoptr(LfModHost) host = NULL;
		g_autofree gchar *dir = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *owner = NULL;
		GValue value = G_VALUE_INIT;
		LrgScripting *scripting;
		static const gchar source[] =
			"assert(lf.professions.enabled())\n"
			"assert(string.find(lf.professions.all(), 'fletching'))\n"
			"assert(lf.professions.learn('herbalism'))\n"
			"assert(not pcall(lf.professions.learn, 'herbalism'))\n"
			"assert(lf.professions.knows('herbalism'))\n"
			"assert(lf.professions.skill('herbalism') == 1)\n"
			"assert(lf.professions.rank('herbalism') == 'Novice')\n"
			"assert(lf.professions.set_skill('herbalism', 25))\n"
			"assert(lf.professions.train('herbalism', true))\n"
			"assert(lf.professions.max_skill('herbalism') == 50)\n"
			"assert(lf.professions.set_skill('herbalism', 30))\n"
			"assert(lf.professions.gather('frostpetal-patch') > 0)\n"
			"assert(string.find(lf.professions.last_gather(), 'frostpetal'))\n"
			"assert(lf.professions.bag('frostpetal') > 0)\n"
			"assert(lf.professions.bag_add('cave-moss', 4, 'rare') == 4)\n"
			"assert(lf.professions.bag('cave-moss', 'rare') == 4)\n"
			"assert(string.find(lf.professions.bag_list(), 'cave%-moss:rare:4'))\n"
			"assert(not pcall(lf.professions.bag_add, 'unobtainium', 1))\n"
			"assert(lf.professions.learn('cooking'))\n"
			"assert(lf.professions.bag_add('river-trout', 1) == 1)\n"
			"assert(lf.professions.can_craft('grill-fish') == true)\n"
			"local tier = lf.professions.craft('grill-fish')\n"
			"assert(tier == 'common' or tier == 'uncommon')\n"
			"assert(type(lf.professions.can_craft('grill-fish')) == 'string')\n"
			"assert(lf.professions.masterwork_chance('grill-fish', 'perfect') >= 60)\n"
			"local placed = lf.professions.nodes()\n"
			"assert(lf.professions.add_node('iron-vein', 1, 2, 3) == placed)\n"
			"assert(lf.professions.nodes() == placed + 1)\n"
			"assert(string.find(lf.professions.node(placed), '^iron%-vein 1%.00 2%.00 3%.00 true'))\n"
			"assert(lf.professions.node(placed + 1) == nil)\n"
			"assert(lf.professions.add_station('forge', 0, 0, 0))\n"
			"assert(lf.professions.station('forge'))\n"
			"assert(lf.professions.bait('grubs') == 'grubs')\n"
			"assert(lf.professions.bait('') == nil)\n"
			"assert(lf.fish.state() == 'idle')\n"
			"assert(lf.fish.water() == 'none' or lf.fish.water() == 'dungeon')\n"
			"assert(not pcall(lf.fish.cast))\n"
			"assert(lf.fish.reel() == 'none')\n"
			"assert(lf.fish.catches() == 0)\n"
			"assert(lf.fish.last() == nil)\n"
			"assert(not pcall(lf.professions.open, 'professions'))\n"
			"ok = true\n";

		dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
		path = g_build_filename(dir, "professions.lua", NULL);
		g_assert_true(g_file_set_contents(path, source, -1, &error));
		host = lf_mod_host_new(world.config, world.hooks, NULL);
		lf_mod_host_set_session(host, session);
		owner = lf_mod_host_load_script_file(host, path, &error);
		g_assert_no_error(error);
		g_assert_nonnull(owner);
		scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
		g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
		g_assert_true(g_value_get_boolean(&value));
		g_value_unset(&value);
	}

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* the live bundles of the player named "Well fed: ..." (a meal's timed effects) */
static guint
meal_bundles(
	LfEntity *player,
	gchar   **name
){
	LfEffectManager *manager;
	guint count;
	guint i;

	manager = lf_entity_get_effects(player);
	count = 0;
	for (i = 0; i < lf_effect_manager_get_bundle_count(manager); i++) {
		LfLiveBundle *bundle;

		bundle = lf_effect_manager_get_bundle(manager, i);
		if (g_str_has_prefix(lf_live_bundle_get_name(bundle), "Well fed: ")) {
			count++;
			if (name != NULL) {
				g_free(*name);
				*name = g_strdup(lf_live_bundle_get_name(bundle));
			}
		}
	}
	return count;
}

/*
 * test_meal_buffs (M13 gaps): a cooked meal gives timed effects, not
 * only health: hunters-stew Fortify Strength and Endurance, grilled
 * fish Endurance; a better meal more and longer; one meal's buffs at a
 * time; they end on the game clock and are kept by the save.
 */
/* gaps (G10): professions.enchant-masterwork raises an enchanted item's tier; the option off, nothing */
static void
test_enchant_masterwork(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LfRandom) random = NULL;
	LfProfessions *p;
	guint rolled;
	guint i;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "saves-dir", saves, "professions-enabled", TRUE, NULL);
	session = lf_ts_world_new_session(&world);
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	p = lf_professions_get_for_session(session);
	learn_at(p, "enchanting", 60);
	item = lf_item_builder_create_random_weapon(lf_session_get_item_templates(session), 5, LF_MOBILE_GENDER_MALE,
	                                            lf_session_get_random(session));
	g_assert_nonnull(item);
	lf_item_set_tier(item, LF_ITEM_TIER_COMMON);
	random = lf_random_new(11);

	/* classic: the option is off and no roll ever lifts the tier */
	for (i = 0; i < 200; i++)
		g_assert_false(lf_professions_enchant_masterwork(p, item, random));
	g_assert_cmpint(lf_item_get_tier(item), ==, LF_ITEM_TIER_COMMON);

	/* on: at skill 60 the chance is 20 + 3 * 50 = 170 per mille; the tier climbs one step a masterwork and stops at legendary */
	g_object_set(world.config, "professions-enchant-masterwork", TRUE, NULL);
	rolled = 0;
	for (i = 0; i < 4000 && lf_item_get_tier(item) < LF_ITEM_TIER_LEGENDARY; i++) {
		LfItemTier before = lf_item_get_tier(item);

		if (lf_professions_enchant_masterwork(p, item, random)) {
			rolled++;
			g_assert_cmpint(lf_item_get_tier(item), ==, before + 1);
		} else {
			g_assert_cmpint(lf_item_get_tier(item), ==, before);
		}
	}
	g_assert_cmpuint(rolled, ==, 4);    /* common -> uncommon -> rare -> epic -> legendary */
	g_assert_cmpint(lf_item_get_tier(item), ==, LF_ITEM_TIER_LEGENDARY);
	g_assert_false(lf_professions_enchant_masterwork(p, item, random));

	g_clear_object(&item);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_meal_buffs(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *name = NULL;
	LfProfessions *p;
	LfMaterialsBag *bag;
	LfEntity *player;
	LfSaveGame *save;
	gint strength;
	gint endurance;
	gint scale;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "saves-dir", saves, "professions-enabled", TRUE, NULL);
	session = lf_ts_world_new_session(&world);
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	p = lf_professions_get_for_session(session);
	bag = lf_professions_get_bag(p);
	player = LF_ENTITY(lf_session_get_player(session));
	strength = lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH);
	endurance = lf_entity_get_attribute(player, LF_ATTRIBUTE_ENDURANCE);
	g_assert_cmpuint(meal_bundles(player, NULL), ==, 0);

	/* --- a stew: two effects in one bundle named for the meal --- */
	lf_materials_bag_add(bag, "hunters-stew", LF_ITEM_TIER_COMMON, 1);
	g_assert_true(lf_professions_eat(p, "hunters-stew", player, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(meal_bundles(player, &name), ==, 1);
	g_assert_cmpstr(name, ==, "Well fed: Hunter's Stew");
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH), ==, strength + 5);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_ENDURANCE), ==, endurance + 5);

	/* --- another meal replaces it: never stacked --- */
	lf_materials_bag_add(bag, "grilled-fish", LF_ITEM_TIER_COMMON, 1);
	g_assert_true(lf_professions_eat(p, "grilled-fish", player, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(meal_bundles(player, &name), ==, 1);
	g_assert_cmpstr(name, ==, "Well fed: Grilled Fish");
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH), ==, strength);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_ENDURANCE), ==, endurance + 3);

	/* --- the same meal twice does not double it --- */
	lf_materials_bag_add(bag, "grilled-fish", LF_ITEM_TIER_COMMON, 1);
	g_assert_true(lf_professions_eat(p, "grilled-fish", player, &error));
	g_assert_cmpuint(meal_bundles(player, NULL), ==, 1);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_ENDURANCE), ==, endurance + 3);

	/* --- a better meal gives more (+25 % a tier above common) --- */
	lf_materials_bag_add(bag, "hunters-stew", LF_ITEM_TIER_EPIC, 1);
	g_assert_true(lf_professions_eat(p, "hunters-stew", player, &error));
	scale = 100 + 25 * ((gint)LF_ITEM_TIER_EPIC - (gint)LF_ITEM_TIER_COMMON);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH), ==, strength + 5 * scale / 100);
	g_assert_cmpuint(meal_bundles(player, NULL), ==, 1);

	/* --- the save keeps the meal; the game clock ends it --- */
	save = lf_session_get_save_game(session);
	g_assert_true(lf_save_game_save(save, "meal", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_world_time_raise_time(lf_session_get_world_time(session), 60.0 * 60.0);
	lf_session_step(session, 1.0 / 60.0);
	/* an hour later the epic stew (210 minutes) still holds */
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH), ==, strength + 5 * scale / 100);
	g_assert_true(lf_save_game_load(save, "meal", &error));
	g_assert_no_error(error);
	player = LF_ENTITY(lf_session_get_player(session));
	g_assert_cmpuint(meal_bundles(player, NULL), ==, 1);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH), ==, strength + 5 * scale / 100);
	lf_world_time_raise_time(lf_session_get_world_time(session), 5.0 * 3600.0);
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpuint(meal_bundles(player, NULL), ==, 0);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH), ==, strength);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_ENDURANCE), ==, endurance);

	/* --- a meal without buffs gives none (wild berries) --- */
	lf_materials_bag_add(bag, "wild-berries", LF_ITEM_TIER_COMMON, 1);
	g_assert_true(lf_professions_eat(p, "wild-berries", player, &error));
	g_assert_cmpuint(meal_bundles(player, NULL), ==, 0);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* G1 (U13.1): exterior nodes stream with the loaded pixels, on spots of the pixel alone */
static GArray *
exterior_nodes(
	LfProfessions *p,
	LfOverworld   *overworld,
	gint           map_x,
	gint           map_y
){
	GArray *out;
	gfloat frame[3];
	guint i;

	out = g_array_new(FALSE, FALSE, sizeof(gfloat));
	lf_overworld_get_pixel_frame_origin(overworld, map_x, map_y, frame);
	for (i = 0; i < lf_professions_get_node_count(p); i++) {
		gfloat at[3];

		g_assert_true(lf_professions_get_node(p, i, NULL, at, NULL, NULL));
		at[0] -= frame[0];
		at[1] -= frame[1];
		at[2] -= frame[2];
		/* the nodes of this pixel only */
		if (at[0] >= 0.0f && at[0] <= LF_TERRAIN_SIZE && at[2] <= 0.0f && at[2] >= -LF_TERRAIN_SIZE)
			g_array_append_vals(out, at, 3);
	}
	return out;
}

static LfSession *
exterior_session(
	LfTsWorld *world,
	guint64    seed
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config, "debug-seed", (gint)seed, NULL);
	session = lf_ts_world_new_session(world);
	g_assert_cmpuint(lf_session_get_seed(session), ==, seed);
	options = lf_new_game_options_new_from_config(world->config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(session), LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_overworld_load_pending(lf_world_get_overworld(lf_session_get_world(session)));
	lf_session_step(session, 0.05);
	return session;
}

static void
test_exterior_stream(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfSession) other = NULL;
	g_autoptr(GArray) first = NULL;
	g_autoptr(GArray) again = NULL;
	g_autoptr(GArray) theirs = NULL;
	g_autoptr(GArray) spots = NULL;
	g_autoptr(GError) error = NULL;
	LfOverworld *overworld;
	LfProfessions *p;
	guint i;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	g_object_set(world.config, "professions-enabled", TRUE, NULL);
	session = exterior_session(&world, 11);
	p = lf_professions_get_for_session(session);
	overworld = lf_world_get_overworld(lf_session_get_world(session));
	g_assert_nonnull(overworld);

	/* the town's pixel grows its spots' nodes (and the loaded neighbours theirs) */
	spots = lf_professions_exterior_spots(overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_cmpuint(spots->len, >, 0);
	g_assert_cmpuint(spots->len / 3, <=, LF_PROFESSIONS_NODES_PER_PIXEL);
	first = exterior_nodes(p, overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_cmpuint(first->len, ==, spots->len);
	for (i = 0; i < spots->len; i++)
		g_assert_cmpfloat_with_epsilon(g_array_index(first, gfloat, i), g_array_index(spots, gfloat, i), 1e-3);
	g_assert_cmpuint(lf_professions_get_node_count(p), >=, spots->len / 3);
	/* an unloaded pixel has no spots */
	g_clear_pointer(&spots, g_array_unref);
	spots = lf_professions_exterior_spots(overworld, 900, 400);
	g_assert_cmpuint(spots->len, ==, 0);

	/* away and back: the same nodes on the same spots */
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(session), LF_TS_EMPTY_X, LF_TS_EMPTY_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_overworld_load_pending(overworld);
	lf_session_step(session, 0.05);
	g_clear_pointer(&again, g_array_unref);
	again = exterior_nodes(p, overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_cmpuint(again->len, ==, 0);
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(session), LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_overworld_load_pending(overworld);
	lf_session_step(session, 0.05);
	g_clear_pointer(&again, g_array_unref);
	again = exterior_nodes(p, overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_cmpuint(again->len, ==, first->len);
	for (i = 0; i < first->len; i++)
		g_assert_cmpfloat_with_epsilon(g_array_index(again, gfloat, i), g_array_index(first, gfloat, i), 1e-3);

	/* another game with another seed finds the same spots (the realm checks them) */
	other = exterior_session(&world, 12345);
	theirs = exterior_nodes(lf_professions_get_for_session(other),
	                        lf_world_get_overworld(lf_session_get_world(other)), LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_cmpuint(theirs->len, ==, first->len);
	for (i = 0; i < first->len; i++)
		g_assert_cmpfloat_with_epsilon(g_array_index(theirs, gfloat, i), g_array_index(first, gfloat, i), 1e-3);
	g_clear_object(&other);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/professions/table/builtin", test_table_builtin);
	g_test_add_func("/professions/table/refusals", test_table_refusals);
	g_test_add_func("/professions/bag", test_bag);
	g_test_add_func("/professions/timing-act", test_timing_act);
	g_test_add_func("/professions/learn-train", test_learn_train);
	g_test_add_func("/professions/gather/yields-by-skill", test_gather_yields);
	g_test_add_func("/professions/gather/nodes-respawn", test_nodes);
	g_test_add_func("/professions/craft/outcomes", test_craft_outcomes);
	g_test_add_func("/professions/craft/masterwork-odds", test_masterwork_odds);
	g_test_add_func("/professions/craft/timing-act", test_craft_act);
	g_test_add_func("/professions/bag/eat-bait", test_eat_bait);
	g_test_add_func("/professions/state/round-trip", test_state_round_trip);
	g_test_add_func("/professions/gear-salvage", test_gear_bag);
	g_test_add_func("/professions/session", test_session);
	g_test_add_func("/professions/meal-buffs", test_meal_buffs);
	g_test_add_func("/professions/exterior-stream", test_exterior_stream);
	g_test_add_func("/professions/enchant-masterwork", test_enchant_masterwork);
	return g_test_run();
}
