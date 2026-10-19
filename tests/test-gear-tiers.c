/*
 * test-gear-tiers.c - gear tiers, affixes, services, the codex (M11, U11.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: items come from the synthetic templates (fixtures/
 * lf-test-items.c); the gear table is the shipped data/tables/gear.yaml
 * (lf_gear_table_get_default()) or YAML written here; the session cases
 * use the synthetic world (fixtures/lf-test-session.c).  Every roll uses
 * a seeded LfRandom.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "items/lf-items-private.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfItem *
make_weapon(
	LfItemTemplateTable *templates,
	gint                 index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_weapon(templates, index, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static LfItem *
make_armor(
	LfItemTemplateTable *templates,
	gint                 index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_armor(templates, index, material, &error);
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

/* the count of rolled ("roll") affixes */
static guint
rolled_affixes(LfItem *item)
{
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < lf_item_get_affix_count(item); i++) {
		const gchar *source;

		g_assert_true(lf_item_get_affix(item, i, NULL, NULL, NULL, NULL, &source));
		if (g_strcmp0(source, "roll") == 0)
			count++;
	}
	return count;
}

/* a player carrying @items (the first @worn equipped) */
static LfPlayer *
player_with(
	LfItem  **items,
	guint     count,
	guint     worn
){
	LfPlayer *player;
	guint i;

	player = lf_player_new("Tester", NULL);
	for (i = 0; i < count; i++) {
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), items[i]);
		if (i < worn)
			g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), items[i], NULL),
			                !=, LF_EQUIP_SLOT_NONE);
	}
	return player;
}

/* =========================================================================
 * The table
 * ========================================================================= */

static void
test_table_builtin(void)
{
	LfGearTable *table;
	g_auto(GStrv) affixes = NULL;
	g_auto(GStrv) legendaries = NULL;
	g_auto(GStrv) sets = NULL;

	table = lf_gear_table_get_default();
	g_assert_nonnull(table);
	g_assert_true(lf_gear_table_get_default() == table);
	affixes = lf_gear_table_get_affix_ids(table);
	g_assert_true(g_strv_contains((const gchar * const *)affixes, "keen"));
	g_assert_true(g_strv_contains((const gchar * const *)affixes, "ox"));
	legendaries = lf_gear_table_get_legendary_ids(table);
	g_assert_cmpuint(g_strv_length(legendaries), >=, 6);
	g_assert_cmpstr(lf_gear_table_get_legendary_name(table, "emberfang"), ==, "Emberfang");
	g_assert_null(lf_gear_table_get_legendary_name(table, "missing"));
	g_assert_cmpstr(lf_gear_table_get_gem_id(table, 0), ==, "ruby");
	g_assert_null(lf_gear_table_get_gem_id(table, 99));
	sets = lf_gear_table_get_set_ids(table);
	g_assert_true(g_strv_contains((const gchar * const *)sets, "wayfarer"));
	g_assert_cmpstr(lf_gear_table_get_set_name(table, "wayfarer"), ==, "Wayfarer's Garb");
	g_assert_cmpstr(lf_gear_table_get_theme_id(table, 15), ==, "undead");
	g_assert_cmpstr(lf_gear_table_get_theme_id(table, 0), ==, "beast");
	g_assert_null(lf_gear_table_get_theme_id(table, 999));

	/* the shared tables still hold their "gear" data: building the default
	 * table borrowed it (v0.5.1: it dropped a reference it never took, a
	 * use after free under the sanitizer once the data's last reference
	 * went) */
	{
		GVariant *data;
		g_autoptr(LfGearTable) again = NULL;
		g_autoptr(GError) error = NULL;

		data = lf_tables_get_data(lf_tables_get_default(), "gear");
		g_assert_nonnull(data);
		g_assert_true(g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT));
		again = lf_gear_table_new_from_data(data, &error);
		g_assert_no_error(error);
		g_assert_nonnull(again);
		g_assert_true(lf_tables_get_data(lf_tables_get_default(), "gear") == data);
	}
}

/* a minimal valid table, with @extra appended under data */
static gchar *
table_yaml(const gchar *extra)
{
	return g_strdup_printf(
		"provenance:\n  source: test\n  license: test\n"
		"data:\n"
		"  tiers:\n"
		"    uncommon: {base: 100, per-level: 10, cap: 500, affixes: [1, 1]}\n"
		"    rare: {base: 10, per-level: 5, cap: 200, affixes: [2, 2]}\n"
		"    epic: {base: 2, per-level: 1, cap: 50, affixes: [3, 3]}\n"
		"    legendary: {base: 1, per-level: 0, cap: 10}\n"
		"    poor: {worth: -50}\n"
		"    common: {}\n"
		"  affixes:\n"
		"    keen: {kind: damage, groups: [weapons], slot: prefix, words: [A, B, C], ranges: [[1, 2], [2, 3], [3, 4]]}\n"
		"  services: {salvage: [1, 1, 1, 1, 1, 1], essence: [0, 1, 1, 1, 1, 1]}\n"
		"%s", extra);
}

static void
test_table_refusals(void)
{
	static const gchar *bad[] = {
		/* an unknown kind */
		"  curses:\n    x: {kind: nothing, range: [-2, -1], word: X}\n",
		/* a curse that helps */
		"  curses:\n    x: {kind: damage, range: [1, 2], word: X}\n",
		/* a legendary naming an affix the pool lacks */
		"  legendaries:\n    l: {name: L, groups: [weapons], base: {group: weapons, index: 0, material: 0}, "
		"affixes: [{affix: nope, value: 3}]}\n",
		/* a theme's signature naming no legendary */
		"  themes:\n    t: {mobiles: [1], signature: {legendary: nope, chance: 5}}\n",
		/* a set bonus of one piece */
		"  sets:\n    s: {name: S, groups: [armor], bonuses: [{pieces: 1, kind: armor, value: 1}]}\n",
		/* a resistance affix without a known element */
		"  affixes:\n    odd: {kind: resistance, param: nonsense, groups: [armor], slot: suffix, "
		"words: [x, y, z], ranges: [[1, 2], [2, 3], [3, 4]]}\n",
		/* an attribute affix without a known attribute */
		"  gems:\n    g: {index: 0, weapon: {kind: attribute, param: charm, value: 1}, other: {kind: armor, value: 1}}\n",
	};
	g_autofree gchar *good = NULL;
	g_autoptr(GVariant) data = NULL;
	g_autoptr(LfGearTable) table = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	good = table_yaml("");
	data = lf_ti_yaml_data(good);
	table = lf_gear_table_new_from_data(data, &error);
	g_assert_no_error(error);
	g_assert_nonnull(table);

	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autofree gchar *text = NULL;
		g_autoptr(GVariant) bad_data = NULL;
		g_autoptr(LfGearTable) bad_table = NULL;
		g_autoptr(GError) bad_error = NULL;

		text = table_yaml(bad[i]);
		bad_data = lf_ti_yaml_data(text);
		bad_table = lf_gear_table_new_from_data(bad_data, &bad_error);
		g_assert_null(bad_table);
		g_assert_error(bad_error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	/* no tiers at all */
	{
		g_autoptr(GVariant) empty = NULL;
		g_autoptr(LfGearTable) none = NULL;
		g_autoptr(GError) none_error = NULL;

		empty = lf_ti_yaml_data("provenance:\n  source: t\n  license: t\ndata:\n  affixes: {}\n");
		none = lf_gear_table_new_from_data(empty, &none_error);
		g_assert_null(none);
		g_assert_error(none_error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* =========================================================================
 * The roll
 * ========================================================================= */

/*
 * test_roll_distribution:
 * 40000 rolls of a level 10 body with the drought counter held at 0:
 * every tier's share is within 1.2 points of the nested thresholds (and
 * the poor chance of the rest).  The same seed rolls the same tiers.
 */
static void
test_roll_distribution(void)
{
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfGear) twin = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) again = NULL;
	guint counts[LF_ITEM_TIER_COUNT];
	gdouble expected[LF_ITEM_TIER_COUNT];
	gdouble t[4];
	gdouble rest;
	guint n;
	guint i;
	LfItemTier tier;

	gear = lf_gear_new(NULL);
	random = lf_random_new(20261017);
	memset(counts, 0, sizeof(counts));
	n = 40000;
	for (i = 0; i < n; i++) {
		lf_gear_set_drought(gear, 0);
		tier = lf_gear_roll_tier(gear, 10, LF_GEAR_SOURCE_CORPSE, NULL, 50, random);
		g_assert_cmpint(tier, >=, LF_ITEM_TIER_POOR);
		g_assert_cmpint(tier, <=, LF_ITEM_TIER_LEGENDARY);
		counts[tier]++;
	}
	for (tier = LF_ITEM_TIER_UNCOMMON; tier <= LF_ITEM_TIER_LEGENDARY; tier++)
		t[tier - LF_ITEM_TIER_UNCOMMON] = (gdouble)lf_gear_get_tier_threshold(gear, tier, 10,
		                                     LF_GEAR_SOURCE_CORPSE, NULL, 50) / 1000.0;
	/* thresholds: 110 + 14 x 10 = 250, 18 + 60 = 78, 4 + 25 = 29, 1 + 10 = 11 */
	g_assert_cmpfloat_with_epsilon(t[0], 0.250, 0.0011);
	g_assert_cmpfloat_with_epsilon(t[1], 0.078, 0.0011);
	g_assert_cmpfloat_with_epsilon(t[2], 0.029, 0.0011);
	g_assert_cmpfloat_with_epsilon(t[3], 0.011, 0.0011);
	expected[LF_ITEM_TIER_LEGENDARY] = t[3];
	expected[LF_ITEM_TIER_EPIC] = t[2] - t[3];
	expected[LF_ITEM_TIER_RARE] = t[1] - t[2];
	expected[LF_ITEM_TIER_UNCOMMON] = t[0] - t[1];
	rest = 1.0 - t[0];
	/* poor: max(60, 260 - 8 x 10) = 180 per mille of the rest */
	expected[LF_ITEM_TIER_POOR] = rest * 0.180;
	expected[LF_ITEM_TIER_COMMON] = rest * 0.820;
	for (tier = LF_ITEM_TIER_POOR; tier <= LF_ITEM_TIER_LEGENDARY; tier++) {
		gdouble share;

		share = (gdouble)counts[tier] / (gdouble)n;
		g_test_message("%s: %.4f (expected %.4f)", lf_item_tier_get_label(tier), share, expected[tier]);
		g_assert_cmpfloat_with_epsilon(share, expected[tier], 0.012);
	}

	/* the same seed, the same tiers (two states: the drought counter is
	 * part of the roll) */
	g_clear_object(&random);
	random = lf_random_new(77);
	again = lf_random_new(77);
	twin = lf_gear_new(NULL);
	lf_gear_set_drought(gear, 0);
	for (i = 0; i < 200; i++) {
		LfItemTier a;
		LfItemTier b;

		a = lf_gear_roll_tier(gear, 5, LF_GEAR_SOURCE_TREASURE, NULL, 50, random);
		b = lf_gear_roll_tier(twin, 5, LF_GEAR_SOURCE_TREASURE, NULL, 50, again);
		g_assert_cmpint(a, ==, b);
	}
}

/* the source, the theme and luck scale the odds; caps hold */
static void
test_roll_sources(void)
{
	g_autoptr(LfGear) gear = NULL;
	gint corpse;
	gint boss;
	gint treasure;
	gint lucky;
	gint unlucky;
	gint daedra;

	gear = lf_gear_new(NULL);
	corpse = lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 10, LF_GEAR_SOURCE_CORPSE, NULL, 50);
	treasure = lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 10, LF_GEAR_SOURCE_TREASURE, NULL, 50);
	boss = lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 10, LF_GEAR_SOURCE_BOSS, NULL, 50);
	lucky = lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 10, LF_GEAR_SOURCE_CORPSE, NULL, 100);
	unlucky = lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 10, LF_GEAR_SOURCE_CORPSE, NULL, 0);
	daedra = lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 10, LF_GEAR_SOURCE_CORPSE, "daedra", 50);
	g_assert_cmpint(treasure, >, corpse);
	g_assert_cmpint(boss, >, treasure);
	g_assert_cmpint(lucky, ==, (gint)floor(corpse * 1.5 + 0.5));
	g_assert_cmpint(unlucky, ==, (gint)floor(corpse * 0.5 + 0.5));
	g_assert_cmpint(daedra, >, corpse);
	/* the cap: a level 200 source stays at rare's cap of 260 */
	g_assert_cmpint(lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 200, LF_GEAR_SOURCE_CORPSE, NULL, 50),
	                ==, 260);
	/* nested: legendary never above epic */
	g_assert_cmpint(lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_LEGENDARY, 200, LF_GEAR_SOURCE_BOSS, NULL, 100),
	                <=, lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_EPIC, 200, LF_GEAR_SOURCE_BOSS, NULL, 100));
}

/*
 * test_drought:
 * After six rolls below uncommon each further one adds 40 per mille to
 * the uncommon threshold (half to rare), capped at 400; an uncommon or
 * better resets it.  Over a long run at level 1 the longest streak
 * without an uncommon stays short.
 */
static void
test_drought(void)
{
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfRandom) random = NULL;
	gint base_uncommon;
	gint base_rare;
	guint streak;
	guint longest;
	guint i;

	gear = lf_gear_new(NULL);
	base_uncommon = lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_UNCOMMON, 1, LF_GEAR_SOURCE_CORPSE, NULL, 50);
	base_rare = lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 1, LF_GEAR_SOURCE_CORPSE, NULL, 50);
	g_assert_cmpint(lf_gear_get_drought_bonus(gear), ==, 0);
	lf_gear_set_drought(gear, 6);
	g_assert_cmpint(lf_gear_get_drought_bonus(gear), ==, 0);
	lf_gear_set_drought(gear, 11);
	g_assert_cmpint(lf_gear_get_drought_bonus(gear), ==, 200);
	g_assert_cmpint(lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_UNCOMMON, 1, LF_GEAR_SOURCE_CORPSE, NULL, 50),
	                ==, base_uncommon + 200);
	g_assert_cmpint(lf_gear_get_tier_threshold(gear, LF_ITEM_TIER_RARE, 1, LF_GEAR_SOURCE_CORPSE, NULL, 50),
	                ==, base_rare + 100);
	lf_gear_set_drought(gear, 1000);
	g_assert_cmpint(lf_gear_get_drought_bonus(gear), ==, 400);

	/* the counter counts and resets */
	lf_gear_set_drought(gear, 0);
	random = lf_random_new(5);
	streak = 0;
	longest = 0;
	for (i = 0; i < 20000; i++) {
		LfItemTier tier;

		tier = lf_gear_roll_tier(gear, 1, LF_GEAR_SOURCE_CORPSE, NULL, 50, random);
		if (tier >= LF_ITEM_TIER_UNCOMMON) {
			g_assert_cmpuint(lf_gear_get_drought(gear), ==, 0);
			streak = 0;
		} else {
			streak++;
			g_assert_cmpuint(lf_gear_get_drought(gear), ==, streak);
		}
		longest = MAX(longest, streak);
	}
	/* without protection a 12.4 % chance runs dry for 60 rolls and more
	 * in 20000; with it the chance reaches 52 % by the 16th roll */
	g_test_message("longest drought: %u", longest);
	g_assert_cmpuint(longest, <, 30);
}

/* =========================================================================
 * Making pieces
 * ========================================================================= */

static void
test_apply_affixes(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfRandom) random = NULL;
	guint i;

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	random = lf_random_new(3);

	for (i = 0; i < 50; i++) {
		g_autoptr(LfItem) sword = NULL;
		g_autofree gchar *plain = NULL;
		g_autofree gchar *named = NULL;
		gint base_value;

		sword = make_weapon(templates, 7, 1);
		plain = lf_item_get_name(sword);
		base_value = lf_item_get_value(sword);
		g_assert_true(lf_gear_is_eligible(gear, sword));
		g_assert_true(lf_gear_apply_tier(gear, sword, LF_ITEM_TIER_RARE, 12, random));
		g_assert_cmpint(lf_item_get_tier(sword), ==, LF_ITEM_TIER_RARE);
		g_assert_cmpint(lf_item_get_item_level(sword), ==, 12);
		g_assert_false(lf_gear_is_eligible(gear, sword));
		g_assert_false(lf_gear_apply_tier(gear, sword, LF_ITEM_TIER_EPIC, 12, random));
		/* rare: three affixes, a prefix and a suffix, a two-part name */
		g_assert_cmpuint(rolled_affixes(sword), ==, 3);
		g_assert_nonnull(lf_item_get_custom_name(sword));
		g_assert_nonnull(strstr(lf_item_get_custom_name(sword), plain));
		g_assert_nonnull(strstr(lf_item_get_custom_name(sword), " of "));
		/* rare and better drop unidentified: the plain template name */
		g_assert_false(lf_item_is_identified(sword));
		named = lf_item_get_name(sword);
		g_assert_cmpstr(named, !=, lf_item_get_custom_name(sword));
		/* worth +80 % (and maybe a gilded affix) */
		g_assert_cmpint(lf_item_get_base_value(sword), ==, base_value);
		g_assert_cmpint(lf_item_get_value(sword), >=, (gint)floor(base_value * 1.8 + 0.5));
		g_assert_false(lf_item_is_stackable_with(sword, sword));
	}

	/* poor: worn, worth less, a poor word, no affixes */
	{
		g_autoptr(LfItem) dagger = NULL;
		gint value;
		gint max_condition;

		dagger = make_weapon(templates, 0, 0);
		value = lf_item_get_value(dagger);
		max_condition = lf_item_get_max_condition(dagger);
		g_assert_true(lf_gear_apply_tier(gear, dagger, LF_ITEM_TIER_POOR, 1, random));
		g_assert_cmpuint(rolled_affixes(dagger), ==, 0);
		g_assert_cmpint(lf_item_get_value(dagger), ==, MAX(1, (gint)floor(value * 0.4 + 0.5)));
		g_assert_cmpint(lf_item_get_max_condition(dagger), ==, (gint)floor(max_condition * 0.6 + 0.5));
		g_assert_true(lf_item_is_identified(dagger));
		g_assert_true(lf_item_is_junk(dagger));
	}

	/* clothing tiers draw from their own pool: no damage, no armour */
	for (i = 0; i < 20; i++) {
		g_autoptr(LfItem) shirt = NULL;
		guint a;

		shirt = make_item(templates, LF_ITEM_GROUP_MENS_CLOTHING, 10);
		g_assert_true(lf_gear_apply_tier(gear, shirt, LF_ITEM_TIER_EPIC, 20, random));
		for (a = 0; a < lf_item_get_affix_count(shirt); a++) {
			LfAffixKind kind;

			lf_item_get_affix(shirt, a, &kind, NULL, NULL, NULL, NULL);
			g_assert_cmpint(kind, !=, LF_AFFIX_KIND_DAMAGE);
			g_assert_cmpint(kind, !=, LF_AFFIX_KIND_ARMOR);
		}
	}

	/* never: an arrow, gold, a book, an artifact, an enchanted item */
	{
		g_autoptr(LfItem) arrow = NULL;
		g_autoptr(LfItem) gold = NULL;
		g_autoptr(LfItem) enchanted = NULL;

		arrow = make_weapon(templates, 18, 0);
		gold = lf_item_new_gold(templates, 5);
		enchanted = make_weapon(templates, 3, 0);
		lf_item_add_enchantment(enchanted, LF_ENCHANTMENT_TYPE_REGENS_HEALTH, 0);
		g_assert_false(lf_gear_is_eligible(gear, arrow));
		g_assert_false(lf_gear_is_eligible(gear, gold));
		g_assert_false(lf_gear_is_eligible(gear, enchanted));
		/* Daggerfall's own magic items are rare as they are */
		g_assert_true(lf_gear_roll_item(gear, enchanted, 5, LF_GEAR_SOURCE_CORPSE, NULL, 50, random));
		g_assert_cmpint(lf_item_get_tier(enchanted), ==, LF_ITEM_TIER_RARE);
		g_assert_cmpuint(lf_item_get_affix_count(enchanted), ==, 0);
		g_assert_false(lf_gear_roll_item(gear, arrow, 5, LF_GEAR_SOURCE_CORPSE, NULL, 50, random));
		g_assert_cmpint(lf_item_get_tier(arrow), ==, LF_ITEM_TIER_NONE);
	}
}

/* affixes reach the stats: damage, armour, weight, and the fold */
static void
test_affix_stats(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfItem *items[3];
	gint stats[LF_ATTRIBUTE_COUNT];
	gint skills[LF_SKILL_COUNT];
	gint armor;
	gint strength;
	gdouble weight;

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	sword = make_weapon(templates, 7, 1);
	cuirass = make_armor(templates, 0, 0x0201);
	ring = make_item(templates, LF_ITEM_GROUP_JEWELLERY, 2);

	/* damage: +25 % and two hones on a hit of 8: 10 + 2 */
	g_assert_cmpint(lf_item_apply_damage_bonus(sword, 8), ==, 8);
	lf_item_add_affix(sword, LF_AFFIX_KIND_DAMAGE, "keen", -1, 25, NULL);
	lf_item_set_hone(sword, 2);
	g_assert_cmpint(lf_item_apply_damage_bonus(sword, 8), ==, 12);
	g_assert_cmpint(lf_item_apply_damage_bonus(sword, 0), ==, 0);

	/* armour: the piece's own plus its affixes */
	armor = lf_item_get_armor_value(cuirass);
	g_assert_cmpint(armor, >, 0);
	lf_item_add_affix(cuirass, LF_AFFIX_KIND_ARMOR, "warded", -1, 3, NULL);
	g_assert_cmpint(lf_item_get_armor_value(cuirass), ==, armor + 3);
	/* lightness: 40 % lighter; removing it restores the weight */
	weight = lf_item_get_unit_weight(cuirass);
	lf_item_add_affix(cuirass, LF_AFFIX_KIND_LIGHTNESS, "feather", -1, 40, NULL);
	g_assert_cmpfloat_with_epsilon(lf_item_get_unit_weight(cuirass), weight * 0.6, 0.0001);
	g_assert_cmpuint(lf_item_remove_affixes(cuirass, NULL), ==, 2);
	g_assert_cmpfloat_with_epsilon(lf_item_get_unit_weight(cuirass), weight, 0.0001);
	g_assert_cmpint(lf_item_get_armor_value(cuirass), ==, armor);

	/* the fold: worn attribute and skill affixes, not carried ones */
	lf_item_add_affix(cuirass, LF_AFFIX_KIND_ATTRIBUTE, "ox", LF_ATTRIBUTE_STRENGTH, 6, NULL);
	lf_item_add_affix(ring, LF_AFFIX_KIND_SKILL, "duelist", LF_SKILL_CRITICAL_STRIKE, 9, NULL);
	lf_item_add_affix(sword, LF_AFFIX_KIND_ATTRIBUTE, "ox", LF_ATTRIBUTE_STRENGTH, 4, NULL);
	items[0] = cuirass;
	items[1] = ring;
	items[2] = sword;
	player = player_with(items, 3, 2);
	lf_gear_compute_mods(gear, LF_ENTITY(player), stats, skills);
	g_assert_cmpint(stats[LF_ATTRIBUTE_STRENGTH], ==, 6);
	g_assert_cmpint(skills[LF_SKILL_CRITICAL_STRIKE], ==, 9);

	/* merged into the live values, and changes merge as deltas */
	strength = lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH);
	lf_gear_apply_mods(gear, LF_ENTITY(player));
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(player)), 0.0);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==, strength + 6);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), sword, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	lf_gear_apply_mods(gear, LF_ENTITY(player));
	lf_gear_apply_mods(gear, LF_ENTITY(player));
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(player)), 0.0);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==, strength + 10);
	lf_equip_table_unequip(lf_entity_get_equipment(LF_ENTITY(player)), cuirass);
	lf_gear_apply_mods(gear, LF_ENTITY(player));
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(player)), 0.0);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH), ==, strength + 4);
}

/* gear sets: bonuses by the pieces worn */
static void
test_sets(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(LfItem) boots = NULL;
	g_autoptr(LfItem) shirt = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfItem *items[3];
	gint stats[LF_ATTRIBUTE_COUNT];
	gint skills[LF_SKILL_COUNT];

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	helm = make_armor(templates, 5, 0);
	boots = make_armor(templates, 6, 0);
	shirt = make_item(templates, LF_ITEM_GROUP_MENS_CLOTHING, 10);
	lf_item_set_set_id(helm, "wayfarer");
	lf_item_set_set_id(boots, "wayfarer");
	lf_item_set_set_id(shirt, "wayfarer");
	items[0] = helm;
	items[1] = boots;
	items[2] = shirt;

	/* one piece: nothing; two: +5 Speed; three: +10 Dodging too */
	player = player_with(items, 3, 1);
	g_assert_cmpuint(lf_gear_count_set_pieces(gear, LF_ENTITY(player), "wayfarer"), ==, 1);
	lf_gear_compute_mods(gear, LF_ENTITY(player), stats, skills);
	g_assert_cmpint(stats[LF_ATTRIBUTE_SPEED], ==, 0);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), boots, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	lf_gear_compute_mods(gear, LF_ENTITY(player), stats, skills);
	g_assert_cmpint(stats[LF_ATTRIBUTE_SPEED], ==, 5);
	g_assert_cmpint(skills[LF_SKILL_DODGING], ==, 0);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), shirt, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	g_assert_cmpuint(lf_gear_count_set_pieces(gear, LF_ENTITY(player), "wayfarer"), ==, 3);
	lf_gear_compute_mods(gear, LF_ENTITY(player), stats, skills);
	g_assert_cmpint(stats[LF_ATTRIBUTE_SPEED], ==, 5);
	g_assert_cmpint(skills[LF_SKILL_DODGING], ==, 10);
	g_assert_cmpint(stats[LF_ATTRIBUTE_ENDURANCE], ==, 0);
}

/* G9: the resistance affix kind merges into the live resistances */
static void
test_resistance_affix(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfItem *items[2];
	gint resist[LF_RESIST_ELEMENT_COUNT];
	gint base;

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	ring = make_item(templates, LF_ITEM_GROUP_JEWELLERY, 2);
	cuirass = make_armor(templates, 0, 0x0201);
	lf_item_add_affix(ring, LF_AFFIX_KIND_RESISTANCE, "ember", LF_RESIST_ELEMENT_FIRE, 12, NULL);
	lf_item_add_affix(cuirass, LF_AFFIX_KIND_RESISTANCE, "ember", LF_RESIST_ELEMENT_FIRE, 8, NULL);
	lf_item_add_affix(cuirass, LF_AFFIX_KIND_RESISTANCE, "rime", LF_RESIST_ELEMENT_FROST, 5, NULL);
	items[0] = ring;
	items[1] = cuirass;
	player = player_with(items, 2, 1);

	/* only what is worn counts */
	lf_gear_compute_resistances(gear, LF_ENTITY(player), resist);
	g_assert_cmpint(resist[LF_RESIST_ELEMENT_FIRE], ==, 12);
	g_assert_cmpint(resist[LF_RESIST_ELEMENT_FROST], ==, 0);
	base = lf_effect_manager_get_resistance_mod(lf_entity_get_effects(LF_ENTITY(player)), LF_RESIST_ELEMENT_FIRE);
	lf_gear_apply_mods(gear, LF_ENTITY(player));
	g_assert_cmpint(lf_effect_manager_get_resistance_mod(lf_entity_get_effects(LF_ENTITY(player)),
	                                                     LF_RESIST_ELEMENT_FIRE), ==, base + 12);
	/* a tick keeps it (the direct values are re-added) */
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(player)), 0.0);
	g_assert_cmpint(lf_effect_manager_get_resistance_mod(lf_entity_get_effects(LF_ENTITY(player)),
	                                                     LF_RESIST_ELEMENT_FIRE), ==, base + 12);

	/* the cuirass on: fire 20, frost 5, as deltas */
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), cuirass, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	lf_gear_apply_mods(gear, LF_ENTITY(player));
	lf_gear_apply_mods(gear, LF_ENTITY(player));
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(player)), 0.0);
	g_assert_cmpint(lf_effect_manager_get_resistance_mod(lf_entity_get_effects(LF_ENTITY(player)),
	                                                     LF_RESIST_ELEMENT_FIRE), ==, base + 20);
	g_assert_cmpint(lf_effect_manager_get_resistance_mod(lf_entity_get_effects(LF_ENTITY(player)),
	                                                     LF_RESIST_ELEMENT_FROST), ==, 5);
	/* off again */
	lf_equip_table_unequip(lf_entity_get_equipment(LF_ENTITY(player)), ring);
	lf_gear_apply_mods(gear, LF_ENTITY(player));
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(player)), 0.0);
	g_assert_cmpint(lf_effect_manager_get_resistance_mod(lf_entity_get_effects(LF_ENTITY(player)),
	                                                     LF_RESIST_ELEMENT_FIRE), ==, base + 8);
}

/* G9: a set's bonus lines */
static void
test_set_bonus_lines(void)
{
	g_autoptr(LfGear) gear = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	g_autofree gchar *third = NULL;
	gint pieces;

	gear = lf_gear_new(NULL);
	g_assert_cmpuint(lf_gear_get_set_bonus_count(gear, "wayfarer"), ==, 3);
	g_assert_cmpuint(lf_gear_get_set_bonus_count(gear, "nonsense"), ==, 0);
	first = lf_gear_describe_set_bonus(gear, "wayfarer", 0, &pieces);
	g_assert_cmpint(pieces, ==, 2);
	g_assert_cmpstr(first, ==, "+5 Speed");
	second = lf_gear_describe_set_bonus(gear, "wayfarer", 1, &pieces);
	g_assert_cmpint(pieces, ==, 3);
	g_assert_cmpstr(second, ==, "+10 Dodging");
	third = lf_gear_describe_set_bonus(gear, "wayfarer", 2, &pieces);
	g_assert_cmpstr(third, ==, "+8 Endurance");
	g_assert_cmpint(pieces, ==, 4);
	g_assert_null(lf_gear_describe_set_bonus(gear, "wayfarer", 3, NULL));
	g_assert_null(lf_gear_describe_set_bonus(gear, "nonsense", 0, NULL));
}

/* G9: cursed pieces bind with the option on */
static void
test_curses_bind(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) cursed = NULL;
	g_autoptr(LfItem) other = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfEquipTable *equip;
	LfItem *items[2];

	templates = lf_ti_template_table();
	cursed = make_armor(templates, 0, 0x0201);
	other = make_armor(templates, 0, 0x0200);
	lf_item_set_cursed(cursed, TRUE);
	items[0] = cursed;
	items[1] = other;
	player = player_with(items, 2, 1);
	equip = lf_entity_get_equipment(LF_ENTITY(player));

	/* off (classic): it comes off and another takes its place */
	g_assert_false(lf_equip_table_get_binds_cursed(equip));
	g_assert_false(lf_equip_table_is_stuck(equip, cursed));
	g_assert_true(lf_equip_table_unequip(equip, cursed));
	g_assert_cmpint(lf_equip_table_equip(equip, cursed, NULL), !=, LF_EQUIP_SLOT_NONE);

	/* on: stuck, and nothing pushes it out */
	lf_equip_table_set_binds_cursed(equip, TRUE);
	g_assert_true(lf_equip_table_is_stuck(equip, cursed));
	g_assert_false(lf_equip_table_is_stuck(equip, other));
	g_assert_false(lf_equip_table_unequip(equip, cursed));
	g_assert_cmpint(lf_equip_table_equip(equip, other, NULL), ==, LF_EQUIP_SLOT_NONE);
	g_assert_cmpint(lf_equip_table_get_slot(equip, cursed), !=, LF_EQUIP_SLOT_NONE);
	/* effects that destroy it still can */
	g_assert_true(lf_equip_table_force_unequip(equip, cursed));
	g_assert_cmpint(lf_equip_table_get_slot(equip, cursed), ==, LF_EQUIP_SLOT_NONE);
	/* worn again, stuck again; a lifted curse frees it */
	g_assert_cmpint(lf_equip_table_equip(equip, cursed, NULL), !=, LF_EQUIP_SLOT_NONE);
	g_assert_true(lf_equip_table_is_stuck(equip, cursed));
	lf_item_set_cursed(cursed, FALSE);
	g_assert_false(lf_equip_table_is_stuck(equip, cursed));
	g_assert_true(lf_equip_table_unequip(equip, cursed));
}

/* G9: the session option reveals a cursed piece when it is worn */
static void
test_curses_bind_session(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfItem) cursed = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	LfItemTemplateTable *templates;
	LfEntity *player;
	LfGear *gear;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	gear = lf_gear_get_for_session(session);
	g_assert_nonnull(gear);
	player = LF_ENTITY(lf_session_get_player(session));
	templates = lf_session_get_item_templates(session);
	cursed = make_armor(templates, 0, 0x0201);
	lf_item_set_cursed(cursed, TRUE);
	lf_item_set_identified(cursed, FALSE);
	lf_item_collection_add(lf_entity_get_items(player), cursed);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(player), cursed, NULL), !=, LF_EQUIP_SLOT_NONE);

	/* option off: nothing is revealed, nothing sticks */
	lf_gear_apply_mods(gear, player);
	g_assert_false(lf_item_is_identified(cursed));
	g_assert_false(lf_equip_table_get_binds_cursed(lf_entity_get_equipment(player)));

	/* on: the next inventory change reveals it and binds it */
	g_object_set(world.config, "loot-curses-bind", TRUE, NULL);
	g_assert_true(lf_item_is_identified(cursed));
	g_assert_true(lf_equip_table_get_binds_cursed(lf_entity_get_equipment(player)));
	g_assert_false(lf_equip_table_unequip(lf_entity_get_equipment(player), cursed));

	/* off again: free */
	g_object_set(world.config, "loot-curses-bind", FALSE, NULL);
	g_assert_true(lf_equip_table_unequip(lf_entity_get_equipment(player), cursed));
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* legendaries: records, powers, signature drops; themes */
static void
test_legendary_and_themes(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) blade = NULL;
	g_autoptr(LfItem) roll = NULL;
	g_autoptr(LfItemCollection) body = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	guint added;
	guint i;
	gint type;

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	random = lf_random_new(11);

	blade = lf_gear_create_legendary(gear, templates, "emberfang", 20, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_tier(blade), ==, LF_ITEM_TIER_LEGENDARY);
	g_assert_cmpstr(lf_item_get_legendary(blade), ==, "emberfang");
	g_assert_cmpstr(lf_item_get_custom_name(blade), ==, "Emberfang");
	g_assert_cmpuint(lf_item_get_enchantment_count(blade), ==, 1);
	g_assert_true(lf_item_get_enchantment(blade, 0, &type, NULL));
	g_assert_cmpint(type, ==, LF_ENCHANTMENT_TYPE_POTENT_VS);
	g_assert_cmpint(lf_item_get_affix_total(blade, LF_AFFIX_KIND_DAMAGE, -1), ==, 40);
	g_assert_cmpuint(lf_item_get_socket_count(blade), ==, 3);
	g_assert_null(lf_gear_create_legendary(gear, templates, "nope", 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	/* a rolled legendary takes a record of its group */
	roll = make_armor(templates, 6, 0);
	g_assert_true(lf_gear_apply_tier(gear, roll, LF_ITEM_TIER_LEGENDARY, 15, random));
	g_assert_nonnull(lf_item_get_legendary(roll));
	g_assert_cmpstr(lf_item_get_custom_name(roll), ==,
	                lf_gear_table_get_legendary_name(lf_gear_get_table(gear), lf_item_get_legendary(roll)));

	/* the codex */
	lf_gear_codex_record(gear, blade);
	lf_gear_codex_record(gear, roll);
	g_assert_cmpuint(lf_gear_codex_get_seen(gear, LF_ITEM_TIER_LEGENDARY), ==, 2);
	g_assert_true(lf_gear_codex_has_legendary(gear, "emberfang"));
	{
		g_auto(GStrv) found = NULL;

		found = lf_gear_codex_get_legendaries(gear);
		g_assert_cmpstr(found[0], ==, "emberfang");
	}

	/* themes: undead drops from its own table; beasts roll no tiers */
	body = lf_item_collection_new();
	added = 0;
	for (i = 0; i < 300; i++)
		added += lf_gear_add_theme_drops(gear, templates, body, "undead", 10, random);
	g_assert_cmpuint(added, >, 0);
	g_assert_cmpuint(lf_item_collection_get_count(body), ==, added);
	for (i = 0; i < lf_item_collection_get_count(body); i++) {
		LfItem *item;
		LfItemGroup group;

		item = lf_item_collection_get_item(body, i);
		group = lf_item_get_group(item);
		g_assert_true(group == LF_ITEM_GROUP_JEWELLERY || group == LF_ITEM_GROUP_GEMS ||
		              lf_item_get_legendary(item) != NULL);
	}
	g_assert_cmpuint(lf_gear_roll_collection(gear, body, 10, LF_GEAR_SOURCE_CORPSE, "beast", 50, random),
	                 ==, 0);
	g_assert_cmpuint(lf_gear_add_theme_drops(gear, templates, body, "missing", 1, random), ==, 0);
}

/* =========================================================================
 * Services
 * ========================================================================= */

static void
test_junk_and_lock(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) poor = NULL;
	g_autoptr(LfItem) marked = NULL;
	g_autoptr(LfItem) locked = NULL;
	g_autoptr(LfItem) plain = NULL;
	g_autoptr(LfItem) worn = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GPtrArray) junk = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRandom) random = NULL;
	LfItem *items[5];

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	random = lf_random_new(1);
	worn = make_armor(templates, 5, 0);
	poor = make_weapon(templates, 0, 0);
	marked = make_item(templates, LF_ITEM_GROUP_MENS_CLOTHING, 10);
	locked = make_weapon(templates, 1, 0);
	plain = make_weapon(templates, 2, 0);
	g_assert_true(lf_gear_apply_tier(gear, worn, LF_ITEM_TIER_POOR, 1, random));
	g_assert_true(lf_gear_apply_tier(gear, poor, LF_ITEM_TIER_POOR, 1, random));
	g_assert_true(lf_gear_apply_tier(gear, locked, LF_ITEM_TIER_POOR, 1, random));
	lf_item_set_junk(marked, TRUE);
	lf_item_set_locked(locked, TRUE);
	g_assert_true(lf_item_is_junk(poor));
	g_assert_true(lf_item_is_junk(marked));
	g_assert_false(lf_item_is_junk(locked));
	g_assert_false(lf_item_is_junk(plain));
	items[0] = worn;
	items[1] = poor;
	items[2] = marked;
	items[3] = locked;
	items[4] = plain;
	player = player_with(items, 5, 1);

	/* the filter: poor and marked, never worn, locked or plain */
	junk = lf_gear_collect_junk(gear, LF_ENTITY(player));
	g_assert_cmpuint(junk->len, ==, 2);
	g_assert_true(g_ptr_array_find(junk, poor, NULL));
	g_assert_true(g_ptr_array_find(junk, marked, NULL));

	/* the lock refuses parting with the item */
	g_assert_true(lf_gear_can_part_with(poor, NULL));
	g_assert_false(lf_gear_can_part_with(locked, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_gear_salvage(gear, LF_ENTITY(player), locked, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_gear_disenchant(gear, LF_ENTITY(player), locked, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(player)), locked));
	lf_item_set_locked(locked, FALSE);
	g_assert_true(lf_item_is_junk(locked));
}

static void
test_salvage_reforge_disenchant(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) epic = NULL;
	g_autoptr(LfItem) rare = NULL;
	g_autoptr(LfItem) uncommon = NULL;
	g_autoptr(LfItem) plain = NULL;
	g_autoptr(LfItem) worn = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *before = NULL;
	LfItem *items[5];
	gboolean changed;
	guint i;

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	random = lf_random_new(42);
	worn = make_weapon(templates, 5, 1);
	epic = make_weapon(templates, 7, 1);
	rare = make_armor(templates, 0, 0);
	uncommon = make_item(templates, LF_ITEM_GROUP_JEWELLERY, 2);
	plain = make_weapon(templates, 3, 0);
	g_assert_true(lf_gear_apply_tier(gear, worn, LF_ITEM_TIER_RARE, 10, random));
	g_assert_true(lf_gear_apply_tier(gear, epic, LF_ITEM_TIER_EPIC, 10, random));
	g_assert_true(lf_gear_apply_tier(gear, rare, LF_ITEM_TIER_RARE, 10, random));
	g_assert_true(lf_gear_apply_tier(gear, uncommon, LF_ITEM_TIER_UNCOMMON, 5, random));
	items[0] = worn;
	items[1] = epic;
	items[2] = rare;
	items[3] = uncommon;
	items[4] = plain;
	player = player_with(items, 5, 1);

	/* salvage: the group's material, by tier; the item is gone */
	g_assert_cmpint(lf_gear_salvage(gear, LF_ENTITY(player), rare, &error), ==, 3);
	g_assert_no_error(error);
	g_assert_cmpint(lf_gear_get_material(gear, "scrap-metal"), ==, 3);
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(player)), rare));
	g_assert_cmpint(lf_gear_salvage(gear, LF_ENTITY(player), plain, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_gear_salvage(gear, LF_ENTITY(player), worn, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_gear_salvage(gear, LF_ENTITY(player), rare, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* reforge: gold and scrap; refused without either */
	lf_entity_set_gold(LF_ENTITY(player), 0);
	g_assert_false(lf_gear_reforge(gear, LF_ENTITY(player), epic, random, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_gear_add_material(gear, "scrap-metal", 3);
	g_assert_cmpint(lf_gear_get_material(gear, "scrap-metal"), ==, 6);
	g_assert_false(lf_gear_reforge(gear, LF_ENTITY(player), epic, random, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_gear_get_material(gear, "scrap-metal"), ==, 6);
	lf_entity_set_gold(LF_ENTITY(player), 1000);
	changed = FALSE;
	before = g_strdup(lf_item_get_custom_name(epic));
	for (i = 0; i < 3 && !changed; i++) {
		g_assert_true(lf_gear_reforge(gear, LF_ENTITY(player), epic, random, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_item_get_tier(epic), ==, LF_ITEM_TIER_EPIC);
		g_assert_cmpuint(rolled_affixes(epic), ==, 4);
		g_assert_false(lf_item_is_cursed(epic));
		changed = g_strcmp0(before, lf_item_get_custom_name(epic)) != 0;
		lf_gear_add_material(gear, "scrap-metal", 6);
	}
	g_assert_true(changed);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), <, 1000);
	g_assert_false(lf_gear_reforge(gear, LF_ENTITY(player), plain, random, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* disenchant: essence by tier and item level: 3 x (10 + 5) / 10 */
	g_assert_cmpint(lf_gear_disenchant(gear, LF_ENTITY(player), uncommon, &error), ==, 4);
	g_assert_no_error(error);
	g_assert_cmpint(lf_gear_get_essence(gear), ==, 4);
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(player)), uncommon));
}

static void
test_hone_scry_curse(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *cursed_name = NULL;
	LfItem *items[2];
	gint cost;

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	random = lf_random_new(9);
	sword = make_weapon(templates, 7, 1);
	ring = make_item(templates, LF_ITEM_GROUP_JEWELLERY, 2);
	g_assert_true(lf_gear_apply_tier(gear, sword, LF_ITEM_TIER_RARE, 8, random));
	items[0] = sword;
	items[1] = ring;
	player = player_with(items, 2, 0);
	lf_entity_set_gold(LF_ENTITY(player), 500);

	/* hone: 40, then 160, then 360 gold; rare stops at three */
	g_assert_cmpint(lf_gear_get_hone_cost(gear, ring), ==, -1);
	g_assert_cmpint(lf_gear_get_hone_cost(gear, sword), ==, 40);
	g_assert_true(lf_gear_hone(gear, LF_ENTITY(player), sword, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_hone(sword), ==, 1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 460);
	g_assert_cmpint(lf_gear_get_hone_cost(gear, sword), ==, 160);
	g_assert_true(lf_gear_hone(gear, LF_ENTITY(player), sword, &error));
	g_assert_false(lf_gear_hone(gear, LF_ENTITY(player), sword, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_item_get_hone(sword), ==, 2);
	lf_entity_set_gold(LF_ENTITY(player), 1000);
	g_assert_true(lf_gear_hone(gear, LF_ENTITY(player), sword, &error));
	g_assert_cmpint(lf_gear_get_hone_cost(gear, sword), ==, -1);

	/* scry: the rare piece reveals its name */
	g_assert_false(lf_item_is_identified(sword));
	cost = lf_gear_get_scry_cost(gear, sword);
	g_assert_cmpint(cost, ==, 60);
	g_assert_true(lf_gear_scry(gear, LF_ENTITY(player), sword, &error));
	g_assert_true(lf_item_is_identified(sword));
	{
		g_autofree gchar *name = NULL;

		name = lf_item_get_name(sword);
		g_assert_cmpstr(name, ==, lf_item_get_custom_name(sword));
	}
	g_assert_cmpint(lf_gear_get_scry_cost(gear, sword), ==, -1);
	g_assert_false(lf_gear_scry(gear, LF_ENTITY(player), sword, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* a curse: its affix works until a temple lifts it */
	lf_item_add_affix(sword, LF_AFFIX_KIND_ATTRIBUTE, "frail", LF_ATTRIBUTE_ENDURANCE, -4, "curse");
	lf_item_set_cursed(sword, TRUE);
	g_assert_cmpint(lf_item_get_affix_total(sword, LF_AFFIX_KIND_ATTRIBUTE, LF_ATTRIBUTE_ENDURANCE), ==, -4);
	g_assert_cmpint(lf_gear_get_lift_curse_cost(gear, ring), ==, -1);
	cost = lf_gear_get_lift_curse_cost(gear, sword);
	g_assert_cmpint(cost, ==, 150 + 15 * 8);
	lf_entity_set_gold(LF_ENTITY(player), 10);
	g_assert_false(lf_gear_lift_curse(gear, LF_ENTITY(player), sword, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_item_is_cursed(sword));
	lf_entity_set_gold(LF_ENTITY(player), 1000);
	cursed_name = g_strdup(lf_item_get_custom_name(sword));
	g_assert_true(lf_gear_lift_curse(gear, LF_ENTITY(player), sword, &error));
	g_assert_no_error(error);
	g_assert_false(lf_item_is_cursed(sword));
	g_assert_cmpint(lf_item_get_affix_total(sword, LF_AFFIX_KIND_ATTRIBUTE, LF_ATTRIBUTE_ENDURANCE), ==, 0);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 1000 - cost);
}

static void
test_sockets(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(LfItem) rubies = NULL;
	g_autoptr(LfItem) shirt = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	LfItem *items[4];

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	sword = make_weapon(templates, 7, 1);
	helm = make_armor(templates, 5, 0);
	rubies = make_item(templates, LF_ITEM_GROUP_GEMS, 0);
	shirt = make_item(templates, LF_ITEM_GROUP_MENS_CLOTHING, 10);
	lf_item_set_stack_count(rubies, 2);
	lf_item_set_socket_count(sword, 1);
	lf_item_set_socket_count(helm, 2);
	items[0] = sword;
	items[1] = helm;
	items[2] = rubies;
	items[3] = shirt;
	player = player_with(items, 4, 0);
	lf_entity_set_gold(LF_ENTITY(player), 100);

	/* a ruby in a weapon: +8 % damage; in a helm: +3 Strength */
	g_assert_true(lf_gear_socket_gem(gear, LF_ENTITY(player), sword, 0, rubies, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_item_get_socket(sword, 0), ==, "ruby");
	g_assert_cmpint(lf_item_get_affix_total(sword, LF_AFFIX_KIND_DAMAGE, -1), ==, 8);
	g_assert_cmpint(lf_item_get_stack_count(rubies), ==, 1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 75);
	g_assert_false(lf_gear_socket_gem(gear, LF_ENTITY(player), sword, 0, rubies, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_gear_socket_gem(gear, LF_ENTITY(player), helm, 0, shirt, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_gear_socket_gem(gear, LF_ENTITY(player), helm, 1, rubies, &error));
	g_assert_cmpint(lf_item_get_affix_total(helm, LF_AFFIX_KIND_ATTRIBUTE, LF_ATTRIBUTE_STRENGTH), ==, 3);
	g_assert_null(lf_item_get_socket(helm, 0));
	/* the last ruby left the inventory */
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(player)), rubies));
	/* fewer sockets drop the gem's affix */
	lf_item_set_socket_count(helm, 1);
	g_assert_cmpint(lf_item_get_affix_total(helm, LF_AFFIX_KIND_ATTRIBUTE, LF_ATTRIBUTE_STRENGTH), ==, 0);
}

/* =========================================================================
 * Saved state
 * ========================================================================= */

static void
test_item_state(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) copy = NULL;
	g_autoptr(LfItem) plain = NULL;
	g_autoptr(LfItem) old = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) plain_state = NULL;
	g_autoptr(GVariant) gear_part = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	guint version;
	guint i;

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	random = lf_random_new(8);
	sword = make_weapon(templates, 7, 1);
	g_assert_true(lf_gear_apply_tier(gear, sword, LF_ITEM_TIER_EPIC, 20, random));
	lf_item_set_socket_count(sword, 2);
	lf_item_set_socket(sword, 1, "ruby");
	lf_item_set_hone(sword, 2);
	lf_item_set_locked(sword, TRUE);
	lf_item_set_set_id(sword, "battlemage");

	/* round trip */
	state = lf_item_save_state(sword);
	g_assert_true(g_variant_lookup(state, "version", "u", &version));
	g_assert_cmpuint(version, ==, LF_ITEM_STATE_VERSION);
	copy = lf_item_new_from_state(templates, state, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_tier(copy), ==, LF_ITEM_TIER_EPIC);
	g_assert_cmpint(lf_item_get_item_level(copy), ==, 20);
	g_assert_cmpuint(lf_item_get_affix_count(copy), ==, lf_item_get_affix_count(sword));
	for (i = 0; i < lf_item_get_affix_count(sword); i++) {
		const gchar *id_a;
		const gchar *id_b;
		gint value_a;
		gint value_b;

		lf_item_get_affix(sword, i, NULL, &id_a, NULL, &value_a, NULL);
		lf_item_get_affix(copy, i, NULL, &id_b, NULL, &value_b, NULL);
		g_assert_cmpstr(id_a, ==, id_b);
		g_assert_cmpint(value_a, ==, value_b);
	}
	g_assert_cmpint(lf_item_get_value(copy), ==, lf_item_get_value(sword));
	g_assert_cmpint(lf_item_get_base_value(copy), ==, lf_item_get_base_value(sword));
	g_assert_cmpuint(lf_item_get_socket_count(copy), ==, 2);
	g_assert_null(lf_item_get_socket(copy, 0));
	g_assert_cmpstr(lf_item_get_socket(copy, 1), ==, "ruby");
	g_assert_cmpint(lf_item_get_hone(copy), ==, 2);
	g_assert_true(lf_item_is_locked(copy));
	g_assert_cmpstr(lf_item_get_set_id(copy), ==, "battlemage");
	g_assert_cmpstr(lf_item_get_custom_name(copy), ==, lf_item_get_custom_name(sword));

	/* a classic item saves no gear; a v0.1.0 state (no version) loads */
	plain = make_weapon(templates, 3, 0);
	plain_state = lf_item_save_state(plain);
	gear_part = g_variant_lookup_value(plain_state, "gear", NULL);
	g_assert_null(gear_part);
	g_variant_dict_init(&dict, plain_state);
	g_variant_dict_remove(&dict, "version");
	{
		g_autoptr(GVariant) v1 = NULL;

		v1 = g_variant_ref_sink(g_variant_dict_end(&dict));
		old = lf_item_new_from_state(templates, v1, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_item_get_tier(old), ==, LF_ITEM_TIER_NONE);
		g_assert_cmpuint(lf_item_get_affix_count(old), ==, 0);
	}

	/* a later layout and broken gear are refused */
	{
		g_autoptr(GVariant) newer = NULL;
		g_autoptr(GVariant) broken = NULL;
		g_autoptr(LfItem) none = NULL;
		GVariantBuilder bad_gear;

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "version", "u", (guint32)(LF_ITEM_STATE_VERSION + 1));
		newer = g_variant_ref_sink(g_variant_dict_end(&dict));
		none = lf_item_new_from_state(templates, newer, &error);
		g_assert_null(none);
		g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
		g_clear_error(&error);

		g_variant_builder_init(&bad_gear, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&bad_gear, "{sv}", "tier", g_variant_new_string("mythic"));
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert_value(&dict, "gear", g_variant_builder_end(&bad_gear));
		broken = g_variant_ref_sink(g_variant_dict_end(&dict));
		none = lf_item_new_from_state(templates, broken, &error);
		g_assert_null(none);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_gear_state(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfGear) gear = NULL;
	g_autoptr(LfGear) other = NULL;
	g_autoptr(LfItem) blade = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) materials = NULL;

	templates = lf_ti_template_table();
	gear = lf_gear_new(NULL);
	blade = lf_gear_create_legendary(gear, templates, "hollowsong", 5, NULL);
	lf_gear_codex_record(gear, blade);
	lf_gear_add_material(gear, "scrap-metal", 7);
	lf_gear_add_material(gear, "gem-dust", 2);
	lf_gear_add_essence(gear, 13);
	lf_gear_set_drought(gear, 4);
	state = g_variant_ref_sink(lf_gear_save_state(gear));

	other = lf_gear_new(NULL);
	g_assert_true(lf_gear_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_gear_get_drought(other), ==, 4);
	g_assert_cmpint(lf_gear_get_essence(other), ==, 13);
	g_assert_cmpint(lf_gear_get_material(other, "scrap-metal"), ==, 7);
	materials = lf_gear_get_material_names(other);
	g_assert_cmpuint(g_strv_length(materials), ==, 2);
	g_assert_cmpstr(materials[0], ==, "gem-dust");
	g_assert_cmpuint(lf_gear_codex_get_seen(other, LF_ITEM_TIER_LEGENDARY), ==, 1);
	g_assert_true(lf_gear_codex_has_legendary(other, "hollowsong"));

	/* bad data changes nothing */
	bad = g_variant_ref_sink(g_variant_new_parsed("{'essence': <-3>}"));
	g_assert_false(lf_gear_restore_state(other, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpint(lf_gear_get_essence(other), ==, 13);
	lf_gear_reset(other);
	g_assert_cmpint(lf_gear_get_essence(other), ==, 0);
	g_assert_cmpuint(lf_gear_codex_get_seen(other, LF_ITEM_TIER_LEGENDARY), ==, 0);
}

/* =========================================================================
 * In a session: loot-generated, loot-tier, the option
 * ========================================================================= */

static gboolean
make_epic(
	LfHookEvent *event,
	gpointer     user_data
){
	guint *seen;

	seen = (guint *)user_data;
	(*seen)++;
	g_assert_nonnull(lf_hook_event_get_string(event, "tier"));
	g_assert_cmpint(lf_hook_event_get_int(event, "item-level", 0), >=, 1);
	lf_hook_event_set_string(event, "tier", "epic");
	lf_hook_event_set_int(event, "item-level", 33);
	return FALSE;
}

/* fills a pile and announces it as the loot system does */
static LfContainer *
generated_pile(
	LfSession           *session,
	LfItemTemplateTable *templates,
	guint64              load_id
){
	LfContainer *pile;
	g_autoptr(LfHookEvent) event = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 0.0f };
	guint i;

	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, load_id, position);
	for (i = 0; i < 4; i++) {
		g_autoptr(LfItem) item = NULL;

		item = make_weapon(templates, (gint)i + 3, 1);
		lf_item_collection_add(lf_container_get_items(pile), item);
	}
	{
		g_autoptr(LfItem) gold = NULL;

		gold = lf_item_new_gold(templates, 10);
		lf_item_collection_add(lf_container_get_items(pile), gold);
	}
	event = lf_hook_event_new(LF_HOOK_LOOT_GENERATED);
	lf_hook_event_set_subject(event, G_OBJECT(pile));
	lf_hook_event_set_string(event, "kind", "random-treasure");
	lf_hook_event_set_int(event, "dungeon-type", 13);
	lf_hook_event_set_int(event, "level", 1);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
	return pile;
}

static void
test_session(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfContainer) off = NULL;
	g_autoptr(LfContainer) on = NULL;
	LfItemTemplateTable *templates;
	LfGear *gear;
	guint seen;
	guint handler;
	guint i;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	session = lf_ts_world_new_session(&world);
	{
		g_autoptr(LfNewGameOptions) options = NULL;
		g_autoptr(GError) error = NULL;

		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	gear = lf_gear_get_for_session(session);
	g_assert_nonnull(gear);
	g_assert_true(lf_gear_attach(session) == gear);
	templates = lf_session_get_item_templates(session);
	g_assert_nonnull(templates);

	/* loot.tiers off: Daggerfall's loot, untouched */
	g_assert_false(lf_gear_is_enabled(gear));
	off = generated_pile(session, templates, 501);
	for (i = 0; i < lf_item_collection_get_count(lf_container_get_items(off)); i++)
		g_assert_cmpint(lf_item_get_tier(lf_item_collection_get_item(lf_container_get_items(off), i)), ==,
		                LF_ITEM_TIER_NONE);

	/* on: every weapon rolls; loot-tier may change tier and level */
	g_object_set(world.config, "loot-tiers", TRUE, NULL);
	g_assert_true(lf_gear_is_enabled(gear));
	seen = 0;
	handler = lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_LOOT_TIER, "test", make_epic,
	                                   &seen, NULL, 0);
	on = generated_pile(session, templates, 502);
	g_assert_cmpuint(seen, ==, 4);
	for (i = 0; i < lf_item_collection_get_count(lf_container_get_items(on)); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(lf_container_get_items(on), i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY) {
			g_assert_cmpint(lf_item_get_tier(item), ==, LF_ITEM_TIER_NONE);
			continue;
		}
		g_assert_cmpint(lf_item_get_tier(item), ==, LF_ITEM_TIER_EPIC);
		g_assert_cmpint(lf_item_get_item_level(item), ==, 33);
	}
	lf_hook_bus_disconnect(lf_session_get_hooks(session), handler);

	/* lf.gear and the lf.items accessors from Lua */
	if (lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_autoptr(LfModHost) host = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *dir = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *owner = NULL;
		GValue value = G_VALUE_INIT;
		LrgScripting *scripting;
		static const gchar source[] =
			"assert(lf.gear.enabled())\n"
			"local blade = lf.gear.legendary('emberfang', 12)\n"
			"assert(lf.items.tier(blade) == 'legendary')\n"
			"assert(lf.items.legendary(blade) == 'emberfang')\n"
			"assert(lf.items.item_level(blade) == 12)\n"
			"assert(lf.items.affix_total(blade, 'damage') == 40)\n"
			"assert(lf.items.affix_total(blade, 'attribute', 'strength') == 8)\n"
			"assert(string.find(lf.items.affixes(blade), 'damage keen %- 40 legendary', 1, false))\n"
			"assert(lf.items.sockets(blade) == 'empty,empty,empty')\n"
			"assert(string.find(lf.items.describe(blade), 'Legendary'))\n"
			"assert(lf.items.tier_color('epic') == '#a335ee')\n"
			"assert(not lf.items.locked(blade))\n"
			"assert(lf.items.locked(blade, true))\n"
			"assert(not pcall(lf.gear.salvage, blade))\n"
			"assert(lf.items.locked(blade, false) == false)\n"
			"assert(lf.gear.scry_cost(blade) > 0)\n"
			"assert(lf.gear.codex_record(blade))\n"
			"assert(lf.gear.codex_seen('legendary') == 1)\n"
			"assert(lf.gear.codex_legendaries() == 'emberfang')\n"
			"assert(lf.gear.threshold('rare', 10, 'corpse') == 78)\n"
			"assert(lf.gear.drought(9) == 9)\n"
			"assert(lf.gear.drought_bonus() == 120)\n"
			"assert(lf.gear.roll_tier(5, 'treasure') ~= nil)\n"
			"local gained = lf.gear.disenchant(blade)\n"
			"assert(gained == math.floor(25 * 22 / 10))\n"
			"assert(lf.gear.essence() == gained)\n"
			"assert(not pcall(lf.items.tier, blade))\n"
			"assert(not pcall(lf.items.tier_color, 'mythic'))\n"
			"assert(lf.gear.available('salvage'))\n"
			"assert(not lf.gear.available('lift-curse'))\n"
			"assert(not pcall(lf.gear.banner))\n"
			"ok = true\n";

		dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
		path = g_build_filename(dir, "gear.lua", NULL);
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

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/gear/table/builtin", test_table_builtin);
	g_test_add_func("/gear/table/refusals", test_table_refusals);
	g_test_add_func("/gear/roll/distribution", test_roll_distribution);
	g_test_add_func("/gear/roll/sources", test_roll_sources);
	g_test_add_func("/gear/roll/drought", test_drought);
	g_test_add_func("/gear/apply/affixes", test_apply_affixes);
	g_test_add_func("/gear/apply/stats", test_affix_stats);
	g_test_add_func("/gear/apply/sets", test_sets);
	g_test_add_func("/gear/apply/resistance", test_resistance_affix);
	g_test_add_func("/gear/apply/set-bonus-lines", test_set_bonus_lines);
	g_test_add_func("/gear/apply/curses-bind", test_curses_bind);
	g_test_add_func("/gear/apply/curses-bind-session", test_curses_bind_session);
	g_test_add_func("/gear/apply/legendary-themes", test_legendary_and_themes);
	g_test_add_func("/gear/services/junk-lock", test_junk_and_lock);
	g_test_add_func("/gear/services/salvage-reforge-disenchant", test_salvage_reforge_disenchant);
	g_test_add_func("/gear/services/hone-scry-curse", test_hone_scry_curse);
	g_test_add_func("/gear/services/sockets", test_sockets);
	g_test_add_func("/gear/state/item", test_item_state);
	g_test_add_func("/gear/state/gear", test_gear_state);
	g_test_add_func("/gear/session", test_session);
	return g_test_run();
}
