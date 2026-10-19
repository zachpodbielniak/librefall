/*
 * test-delves.c - delves (M12, U12.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The rules (tiers, affixes, the week's rotation, layouts and their
 * checks, tiers opened, keys, the journey, the companion's levels and
 * talents) on their own, then delves in the synthetic session world:
 * a run's instance, its scaled foes, the companion, the keeper and the
 * rewards, the gates, the affixes on the run, and the save section.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* the fixture's dungeon: "Castle Test", region 0, location 1 */
#define TS_REGION   (0)
#define TS_DUNGEON  (1)
#define TS_TOWN     (0)

/* =========================================================================
 * Tiers
 * ========================================================================= */

static void
test_tier_table(void)
{
	LfDelveTier prev;
	LfDelveTier row;
	gint tier;

	lf_delve_tier_get(LF_DELVE_MIN_TIER, &prev);
	g_assert_cmpint(prev.tier, ==, 1);
	g_assert_cmpint(prev.affixes, ==, 0);
	for (tier = 2; tier <= LF_DELVE_MAX_TIER; tier++) {
		lf_delve_tier_get(tier, &row);
		g_assert_cmpint(row.tier, ==, tier);
		/* every tier harder and richer than the one below */
		g_assert_cmpint(row.level_offset, >, prev.level_offset);
		g_assert_cmpfloat(row.health_scale, >, prev.health_scale);
		g_assert_cmpfloat(row.damage_scale, >, prev.damage_scale);
		g_assert_cmpint(row.elite_chance, >=, prev.elite_chance);
		g_assert_cmpint(row.champion_chance, >=, prev.champion_chance);
		g_assert_cmpint(row.item_level, >, prev.item_level);
		g_assert_cmpint(row.reward_tier, >=, prev.reward_tier);
		g_assert_cmpint(row.gold, >, prev.gold);
		g_assert_cmpint(row.journey_xp, >, prev.journey_xp);
		g_assert_cmpint(row.companion_xp, >, prev.companion_xp);
		prev = row;
	}
	/* the affixes: none to 3, one 4 .. 7, two from 8 */
	lf_delve_tier_get(3, &row);
	g_assert_cmpint(row.affixes, ==, 0);
	lf_delve_tier_get(4, &row);
	g_assert_cmpint(row.affixes, ==, 1);
	lf_delve_tier_get(8, &row);
	g_assert_cmpint(row.affixes, ==, 2);
	lf_delve_tier_get(11, &row);
	g_assert_cmpint(row.reward_tier, ==, LF_ITEM_TIER_EPIC);

	/* out of range clamps */
	lf_delve_tier_get(0, &row);
	g_assert_cmpint(row.tier, ==, 1);
	lf_delve_tier_get(99, &row);
	g_assert_cmpint(row.tier, ==, 11);

	/* foes' level: the player's plus the offset, never below their own */
	g_assert_cmpint(lf_delve_tier_foe_level(1, 10, 1), ==, 8);
	g_assert_cmpint(lf_delve_tier_foe_level(1, 10, 9), ==, 9);
	g_assert_cmpint(lf_delve_tier_foe_level(11, 10, 1), ==, 20);
	g_assert_cmpint(lf_delve_tier_foe_level(1, 1, 1), ==, 1);
	g_assert_cmpint(lf_delve_tier_foe_level(11, 99, 1), ==, 100);

	/* party scaling, for M19's groups */
	g_assert_cmpfloat(lf_delve_party_health_scale(1), ==, 1.0);
	g_assert_cmpfloat_with_epsilon(lf_delve_party_health_scale(5), 3.4, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_delve_party_health_scale(99), 3.4, 1e-9);
	g_assert_cmpfloat(lf_delve_party_health_scale(0), ==, 1.0);
}

static void
test_affix_scales(void)
{
	guint fortified;
	guint frenzied;
	LfDelveTier row;

	fortified = 1u << LF_DELVE_AFFIX_FORTIFIED;
	frenzied = 1u << LF_DELVE_AFFIX_FRENZIED;
	lf_delve_tier_get(8, &row);
	g_assert_cmpfloat_with_epsilon(lf_delve_foe_health_scale(8, 1, 0, FALSE), row.health_scale, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_delve_foe_health_scale(8, 1, fortified, FALSE), row.health_scale * 1.25, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_delve_foe_health_scale(8, 1, frenzied, TRUE), row.health_scale * 2.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_delve_foe_health_scale(8, 2, 0, FALSE), row.health_scale * 1.6, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_delve_foe_damage_scale(8, 0), row.damage_scale, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_delve_foe_damage_scale(8, frenzied), row.damage_scale * 1.2, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_delve_foe_damage_scale(8, fortified), row.damage_scale, 1e-9);
}

static void
test_tier_gates(void)
{
	g_assert_true(lf_delve_tier_is_open(1, 0));
	g_assert_true(lf_delve_tier_is_open(3, 0));
	g_assert_false(lf_delve_tier_is_open(4, 0));
	g_assert_false(lf_delve_tier_is_open(4, 2));
	g_assert_true(lf_delve_tier_is_open(4, 3));
	g_assert_true(lf_delve_tier_is_open(8, 7));
	g_assert_false(lf_delve_tier_is_open(9, 7));
	g_assert_true(lf_delve_tier_is_open(11, 11));
	g_assert_false(lf_delve_tier_is_open(0, 11));
	g_assert_false(lf_delve_tier_is_open(12, 11));

	g_assert_false(lf_delve_tier_needs_key(8));
	g_assert_true(lf_delve_tier_needs_key(9));
	g_assert_true(lf_delve_tier_needs_key(11));
}

/* =========================================================================
 * Affixes and the week
 * ========================================================================= */

static guint
popcount(guint mask)
{
	guint n;

	for (n = 0; mask != 0; mask &= mask - 1)
		n++;
	return n;
}

static void
test_week_rotation(void)
{
	g_autoptr(GHashTable) pairs = NULL;
	guint week;
	guint counts[LF_DELVE_AFFIX_COUNT];
	gint a;

	pairs = g_hash_table_new(g_direct_hash, g_direct_equal);
	memset(counts, 0, sizeof(counts));
	for (week = 0; week < 400; week++) {
		guint mask;
		guint first;

		mask = lf_delve_week_affixes(week);
		/* two different affixes, the same every time for a week */
		g_assert_cmpuint(popcount(mask), ==, 2);
		g_assert_cmpuint(mask, ==, lf_delve_week_affixes(week));
		g_assert_cmpuint(mask & ~((1u << LF_DELVE_AFFIX_COUNT) - 1u), ==, 0);
		g_hash_table_add(pairs, GUINT_TO_POINTER(mask));
		for (a = 0; a < LF_DELVE_AFFIX_COUNT; a++)
			if ((mask & (1u << a)) != 0)
				counts[a]++;

		/* the tiers: none below 4, the first from 4, both from 8 */
		g_assert_cmpuint(lf_delve_affixes_for_tier(mask, week, 3), ==, 0);
		first = lf_delve_affixes_for_tier(mask, week, 4);
		g_assert_cmpuint(popcount(first), ==, 1);
		g_assert_cmpuint(first & mask, ==, first);
		g_assert_cmpuint(lf_delve_affixes_for_tier(mask, week, 7), ==, first);
		g_assert_cmpuint(lf_delve_affixes_for_tier(mask, week, 8), ==, mask);
		g_assert_cmpuint(lf_delve_affixes_for_tier(0, week, 8), ==, 0);
	}
	/* every pair turns up over the years, every affix often */
	g_assert_cmpuint(g_hash_table_size(pairs), ==, 15);
	for (a = 0; a < LF_DELVE_AFFIX_COUNT; a++)
		g_assert_cmpuint(counts[a], >, 60);

	/* the week of the clock */
	g_assert_cmpuint(lf_delve_week_of_seconds(0), ==, 0);
	g_assert_cmpuint(lf_delve_week_of_seconds(7 * 86400 - 1), ==, 0);
	g_assert_cmpuint(lf_delve_week_of_seconds(7 * 86400), ==, 1);
}

static void
test_bountiful_rotation(void)
{
	guint hits[7];
	guint week;
	gint changes;
	gint last;
	guint i;

	g_assert_cmpint(lf_delve_week_bountiful(3, 0, 0), ==, -1);
	g_assert_cmpint(lf_delve_week_bountiful(3, 0, 1), ==, 0);
	memset(hits, 0, sizeof(hits));
	changes = 0;
	last = -1;
	for (week = 0; week < 700; week++) {
		gint pick;

		pick = lf_delve_week_bountiful(week, 17, 7);
		g_assert_cmpint(pick, >=, 0);
		g_assert_cmpint(pick, <, 7);
		g_assert_cmpint(pick, ==, lf_delve_week_bountiful(week, 17, 7));
		hits[pick]++;
		if (pick != last)
			changes++;
		last = pick;
	}
	/* it moves round, and every delve gets its weeks */
	g_assert_cmpint(changes, >, 400);
	for (i = 0; i < 7; i++)
		g_assert_cmpuint(hits[i], >, 50);
	/* regions rotate apart */
	for (week = 0, changes = 0; week < 50; week++)
		if (lf_delve_week_bountiful(week, 1, 7) != lf_delve_week_bountiful(week, 2, 7))
			changes++;
	g_assert_cmpint(changes, >, 20);
}

static void
test_affix_strings(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	guint mask;

	text = lf_delve_affixes_to_string((1u << LF_DELVE_AFFIX_DARKNESS) | (1u << LF_DELVE_AFFIX_SWIFT));
	g_assert_cmpstr(text, ==, "darkness,swift");
	g_assert_true(lf_delve_affixes_from_string(" swift , darkness", &mask, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(mask, ==, (1u << LF_DELVE_AFFIX_DARKNESS) | (1u << LF_DELVE_AFFIX_SWIFT));
	g_assert_true(lf_delve_affixes_from_string("", &mask, &error));
	g_assert_cmpuint(mask, ==, 0);
	mask = 7;
	g_assert_false(lf_delve_affixes_from_string("darkness,dragons", &mask, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpuint(mask, ==, 7);
	g_assert_cmpstr(lf_delve_affix_get_name(LF_DELVE_AFFIX_FIRE_AURA), ==, "Fire Aura");
}

/* =========================================================================
 * Layouts
 * ========================================================================= */

/*
 * a classic layout: a 3 x 3 square of interior blocks (the start in the
 * middle) inside a ring of 12 border blocks, plus a far interior block
 * with no neighbour; names "W<n>" interior, "B<n>" border
 */
static LfDungeonBlock *
square_layout(guint *out_n)
{
	static gchar names[32][16];
	GArray *blocks;
	gint x;
	gint z;
	guint k;

	blocks = g_array_new(FALSE, TRUE, sizeof(LfDungeonBlock));
	k = 0;
	for (z = -2; z <= 2; z++)
		for (x = -2; x <= 2; x++) {
			LfDungeonBlock b;
			gboolean ring;

			if ((x == -2 || x == 2) && (z == -2 || z == 2))
				continue;    /* no corners, as Daggerfall's */
			memset(&b, 0, sizeof(b));
			ring = x == -2 || x == 2 || z == -2 || z == 2;
			g_snprintf(names[k], sizeof(names[k]), "%c%04u.RDB", ring ? 'B' : 'W', k);
			b.block_name = names[k];
			b.x = (gint8)x;
			b.z = (gint8)z;
			b.is_starting_block = x == 0 && z == 0;
			g_array_append_val(blocks, b);
			k++;
		}
	{
		LfDungeonBlock far;

		memset(&far, 0, sizeof(far));
		g_snprintf(names[k], sizeof(names[k]), "N%04u.RDB", k);
		far.block_name = names[k];
		far.x = 9;
		far.z = 9;
		g_array_append_val(blocks, far);
	}
	*out_n = blocks->len;
	return (LfDungeonBlock *)g_array_free(blocks, FALSE);
}

static gboolean
same_layout(
	const LfDungeonBlock *a,
	guint                 na,
	const LfDungeonBlock *b,
	guint                 nb
){
	guint i;

	if (na != nb)
		return FALSE;
	for (i = 0; i < na; i++)
		if (a[i].x != b[i].x || a[i].z != b[i].z || g_strcmp0(a[i].block_name, b[i].block_name) != 0 ||
		    a[i].is_starting_block != b[i].is_starting_block)
			return FALSE;
	return TRUE;
}

static void
test_layout_subset(void)
{
	g_autofree LfDungeonBlock *classic = NULL;
	guint n_classic;
	guint size;
	guint32 seed;
	gboolean varied;

	classic = square_layout(&n_classic);
	varied = FALSE;
	for (size = 1; size <= LF_DELVE_MAX_SIZE; size++)
		for (seed = 1; seed < 40; seed++) {
			g_autofree LfDungeonBlock *a = NULL;
			g_autofree LfDungeonBlock *b = NULL;
			g_autofree LfDungeonBlock *c = NULL;
			g_autoptr(GError) error = NULL;
			guint na;
			guint nb;
			guint nc;
			guint i;

			a = lf_delve_layout_build(classic, n_classic, LF_DELVE_LAYOUT_KIND_SUBSET, size, seed, &na, &error);
			g_assert_no_error(error);
			g_assert_nonnull(a);
			/* determinism */
			b = lf_delve_layout_build(classic, n_classic, LF_DELVE_LAYOUT_KIND_SUBSET, size, seed, &nb, NULL);
			g_assert_true(same_layout(a, na, b, nb));
			/* closed and connected, the asked size */
			g_assert_true(lf_delve_layout_is_connected(a, na));
			g_assert_cmpuint(lf_delve_layout_count_interior(a, na), ==, size);
			/* the entrance first, at its own place */
			g_assert_true(a[0].is_starting_block);
			g_assert_cmpint(a[0].x, ==, 0);
			g_assert_cmpint(a[0].z, ==, 0);
			/* subset: blocks where they lie, the far block never */
			for (i = 0; i < na; i++) {
				g_assert_cmpint(ABS(a[i].x), <=, 2);
				g_assert_cmpint(ABS(a[i].z), <=, 2);
				if (a[i].block_name[0] == 'W') {
					guint k;
					gboolean found;

					found = FALSE;
					for (k = 0; k < n_classic; k++)
						if (classic[k].x == a[i].x && classic[k].z == a[i].z &&
						    strcmp(classic[k].block_name, a[i].block_name) == 0)
							found = TRUE;
					g_assert_true(found);
				}
			}
			c = lf_delve_layout_build(classic, n_classic, LF_DELVE_LAYOUT_KIND_SUBSET, size, seed + 1000, &nc, NULL);
			if (!same_layout(a, na, c, nc))
				varied = TRUE;
		}
	g_assert_true(varied);

	/* the size is clamped */
	{
		g_autofree LfDungeonBlock *big = NULL;
		guint n;

		big = lf_delve_layout_build(classic, n_classic, LF_DELVE_LAYOUT_KIND_SUBSET, 99, 5, &n, NULL);
		g_assert_cmpuint(lf_delve_layout_count_interior(big, n), ==, LF_DELVE_MAX_SIZE);
	}
}

static void
test_layout_generated(void)
{
	g_autofree LfDungeonBlock *classic = NULL;
	guint n_classic;
	guint32 seed;
	gboolean moved;

	classic = square_layout(&n_classic);
	moved = FALSE;
	for (seed = 1; seed < 60; seed++) {
		g_autofree LfDungeonBlock *a = NULL;
		g_autofree LfDungeonBlock *b = NULL;
		g_autoptr(GHashTable) names = NULL;
		guint na;
		guint nb;
		guint i;

		a = lf_delve_layout_build(classic, n_classic, LF_DELVE_LAYOUT_KIND_GENERATED, 4, seed, &na, NULL);
		g_assert_nonnull(a);
		b = lf_delve_layout_build(classic, n_classic, LF_DELVE_LAYOUT_KIND_GENERATED, 4, seed, &nb, NULL);
		g_assert_true(same_layout(a, na, b, nb));
		g_assert_true(lf_delve_layout_is_connected(a, na));
		g_assert_cmpuint(lf_delve_layout_count_interior(a, na), ==, 4);
		/* the entrance keeps its block; no interior block twice while
		 * the pool (nine) has others */
		g_assert_true(a[0].is_starting_block);
		names = g_hash_table_new(g_str_hash, g_str_equal);
		for (i = 0; i < na; i++) {
			if (a[i].block_name[0] == 'B')
				continue;
			g_assert_false(g_hash_table_contains(names, a[i].block_name));
			g_hash_table_add(names, (gpointer)a[i].block_name);
			if (i > 0 && (ABS(a[i].x) > 1 || ABS(a[i].z) > 1 ||
			              g_strcmp0(a[i].block_name, classic[0].block_name) == 0))
				moved = TRUE;
		}
	}
	/* generated layouts go where the classic one has no block of theirs */
	g_assert_true(moved);
}

static void
test_layout_failures(void)
{
	g_autoptr(GError) error = NULL;
	LfDungeonBlock blocks[4];
	LfDungeonBlock *layout;
	guint n;

	/* no border block, no interior block */
	memset(blocks, 0, sizeof(blocks));
	blocks[0].block_name = "W0000001.RDB";
	blocks[0].is_starting_block = TRUE;
	blocks[1].block_name = "W0000002.RDB";
	blocks[1].x = 1;
	n = 99;
	layout = lf_delve_layout_build(blocks, 2, LF_DELVE_LAYOUT_KIND_SUBSET, 2, 1, &n, &error);
	g_assert_null(layout);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpuint(n, ==, 0);
	g_clear_error(&error);
	blocks[0].block_name = "B0000001.RDB";
	blocks[1].block_name = "B0000002.RDB";
	g_assert_null(lf_delve_layout_build(blocks, 2, LF_DELVE_LAYOUT_KIND_GENERATED, 2, 1, &n, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_delve_layout_build(NULL, 0, LF_DELVE_LAYOUT_KIND_SUBSET, 2, 1, &n, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);

	/* a lone interior block with one border block in the pool: closed by
	 * four copies of it */
	blocks[0].block_name = "W0000001.RDB";
	layout = lf_delve_layout_build(blocks, 2, LF_DELVE_LAYOUT_KIND_SUBSET, 3, 1, &n, NULL);
	g_assert_nonnull(layout);
	g_assert_cmpuint(n, ==, 5);
	g_assert_true(lf_delve_layout_is_connected(layout, n));

	/* the checks: an open side, two starts, a shared cell, no start, a gap */
	g_assert_false(lf_delve_layout_is_connected(layout, 4));
	layout[1].is_starting_block = TRUE;
	g_assert_false(lf_delve_layout_is_connected(layout, n));
	layout[1].is_starting_block = FALSE;
	layout[1].x = layout[2].x;
	layout[1].z = layout[2].z;
	g_assert_false(lf_delve_layout_is_connected(layout, n));
	g_free(layout);
	g_assert_false(lf_delve_layout_is_connected(NULL, 0));
	memset(blocks, 0, sizeof(blocks));
	blocks[0].block_name = "B1.RDB";
	g_assert_false(lf_delve_layout_is_connected(blocks, 1));
	blocks[0].is_starting_block = TRUE;
	blocks[1].block_name = "B2.RDB";
	blocks[1].x = 5;
	g_assert_false(lf_delve_layout_is_connected(blocks, 2));
	g_assert_true(lf_delve_layout_is_connected(blocks, 1));
}

/* =========================================================================
 * The journey and the companion
 * ========================================================================= */

static void
test_journey(void)
{
	LfItemTier tier;
	gint gold;
	gint keys;

	g_assert_cmpint(lf_delve_journey_level(-5), ==, 0);
	g_assert_cmpint(lf_delve_journey_level(499), ==, 0);
	g_assert_cmpint(lf_delve_journey_level(500), ==, 1);
	g_assert_cmpint(lf_delve_journey_level(G_MAXINT64), ==, LF_DELVE_JOURNEY_MAX_LEVEL);

	lf_delve_journey_reward(1, &gold, &keys, &tier);
	g_assert_cmpint(gold, ==, 100);
	g_assert_cmpint(keys, ==, 0);
	g_assert_cmpint(tier, ==, LF_ITEM_TIER_NONE);
	lf_delve_journey_reward(2, &gold, &keys, &tier);
	g_assert_cmpint(keys, ==, 1);
	lf_delve_journey_reward(5, NULL, NULL, &tier);
	g_assert_cmpint(tier, ==, LF_ITEM_TIER_RARE);
	lf_delve_journey_reward(10, NULL, NULL, &tier);
	g_assert_cmpint(tier, ==, LF_ITEM_TIER_EPIC);
	lf_delve_journey_reward(20, &gold, NULL, &tier);
	g_assert_cmpint(tier, ==, LF_ITEM_TIER_LEGENDARY);
	g_assert_cmpint(gold, ==, 2000);
}

static void
test_companion_rules(void)
{
	LfDelveCompanionStats healer;
	LfDelveCompanionStats tank;
	LfDelveCompanionStats damage;
	LfDelveCompanionStats ranked;
	gint ranks[LF_DELVE_TALENT_COUNT];
	gint level;
	guint i;

	/* the curve: level n at 50 n (n - 1) + 100 (n - 1) */
	g_assert_cmpint(lf_delve_companion_xp_for_level(1), ==, 0);
	g_assert_cmpint(lf_delve_companion_xp_for_level(2), ==, 200);
	g_assert_cmpint(lf_delve_companion_xp_for_level(3), ==, 500);
	g_assert_cmpint(lf_delve_companion_level(0), ==, 1);
	g_assert_cmpint(lf_delve_companion_level(199), ==, 1);
	g_assert_cmpint(lf_delve_companion_level(200), ==, 2);
	g_assert_cmpint(lf_delve_companion_level(G_MAXINT64 / 4), ==, LF_DELVE_COMPANION_MAX_LEVEL);
	for (level = 1; level < LF_DELVE_COMPANION_MAX_LEVEL; level++) {
		g_assert_cmpint(lf_delve_companion_level(lf_delve_companion_xp_for_level(level)), ==, level);
		g_assert_cmpint(lf_delve_companion_level(lf_delve_companion_xp_for_level(level + 1) - 1), ==, level);
	}
	g_assert_cmpint(lf_delve_companion_talent_points(1), ==, 0);
	g_assert_cmpint(lf_delve_companion_talent_points(10), ==, 9);

	/* the talent table: three a role, findable */
	g_assert_cmpuint(lf_delve_talent_count(), ==, LF_DELVE_TALENT_COUNT);
	for (i = 0; i < lf_delve_talent_count(); i++) {
		g_assert_cmpint(lf_delve_talent_find(lf_delve_talent_get_id(i)), ==, (gint)i);
		g_assert_nonnull(lf_delve_talent_get_name(i));
		g_assert_nonnull(lf_delve_talent_get_description(i));
		g_assert_cmpint(lf_delve_talent_get_role(i), ==, (LfDelveRole)(i / 3));
	}
	g_assert_cmpint(lf_delve_talent_find("nope"), ==, -1);
	g_assert_null(lf_delve_talent_get_id(99));

	/* roles */
	lf_delve_companion_stats(LF_DELVE_ROLE_HEALER, 5, NULL, &healer);
	lf_delve_companion_stats(LF_DELVE_ROLE_TANK, 5, NULL, &tank);
	lf_delve_companion_stats(LF_DELVE_ROLE_DAMAGE, 5, NULL, &damage);
	g_assert_cmpfloat(healer.heal_fraction, >, 0.0);
	g_assert_cmpfloat(tank.heal_fraction, ==, 0.0);
	g_assert_cmpfloat(tank.taunt_seconds, >, 0.0);
	g_assert_cmpfloat(damage.taunt_seconds, ==, 0.0);
	g_assert_cmpint(tank.max_health, >, damage.max_health);
	g_assert_cmpfloat(damage.damage_scale, >, tank.damage_scale);
	g_assert_cmpfloat(tank.damage_scale, >, healer.damage_scale);
	g_assert_cmpfloat(tank.damage_taken, <, 1.0);
	/* levels make it stronger */
	lf_delve_companion_stats(LF_DELVE_ROLE_DAMAGE, 20, NULL, &ranked);
	g_assert_cmpint(ranked.max_health, >, damage.max_health);
	g_assert_cmpfloat(ranked.damage_scale, >, damage.damage_scale);

	/* talents of the role work, another role's do nothing */
	memset(ranks, 0, sizeof(ranks));
	ranks[lf_delve_talent_find("keen-edge")] = 3;
	ranks[lf_delve_talent_find("stalwart")] = 3;
	lf_delve_companion_stats(LF_DELVE_ROLE_DAMAGE, 5, ranks, &ranked);
	g_assert_cmpfloat(ranked.damage_scale, >, damage.damage_scale);
	g_assert_cmpint(ranked.max_health, ==, damage.max_health);
	lf_delve_companion_stats(LF_DELVE_ROLE_TANK, 5, ranks, &ranked);
	g_assert_cmpint(ranked.max_health, >, tank.max_health);
	ranks[lf_delve_talent_find("quick-hands")] = 3;
	ranks[lf_delve_talent_find("sheltering")] = 2;
	lf_delve_companion_stats(LF_DELVE_ROLE_HEALER, 5, ranks, &ranked);
	g_assert_cmpfloat(ranked.heal_seconds, ==, healer.heal_seconds - 3.0);
	g_assert_cmpfloat_with_epsilon(ranked.player_ward, 0.9, 1e-9);
	/* a rank above the cap counts as the cap */
	ranks[lf_delve_talent_find("keen-edge")] = 99;
	lf_delve_companion_stats(LF_DELVE_ROLE_DAMAGE, 5, ranks, &healer);
	ranks[lf_delve_talent_find("keen-edge")] = 3;
	lf_delve_companion_stats(LF_DELVE_ROLE_DAMAGE, 5, ranks, &ranked);
	g_assert_cmpfloat(healer.damage_scale, ==, ranked.damage_scale);

	g_assert_cmpint(lf_delve_companion_mobile_id(LF_DELVE_ROLE_HEALER), ==, 132);
	g_assert_cmpint(lf_delve_companion_mobile_id(LF_DELVE_ROLE_TANK), ==, 145);
	g_assert_cmpint(lf_delve_companion_mobile_id(LF_DELVE_ROLE_DAMAGE), ==, 143);
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfDelves  *delves;
	guint      started;
	guint      completed;
	gint64     completed_tier;
	gboolean   completed_bountiful;
	guint      foes_to_place;  /* placed as the delve is entered */
	guint      hook_ids[3];
} Fx;

/*
 * space-changed: the fixture's dungeon has no enemy markers, so a delve
 * gets its foes here, after the entity manager populated the space and
 * before the run counts them (as a real dungeon's markers would be)
 */
static gboolean
on_space(
	LfHookEvent *event,
	gpointer     user_data
){
	static const gint kinds[] = { 0, 9, 128 };
	LfWorld *world;
	Fx *f;
	guint i;

	(void)event;
	f = (Fx *)user_data;
	world = lf_session_get_world(f->session);
	if (g_strcmp0(lf_world_get_instance(world), LF_DELVES_INSTANCE) != 0)
		return FALSE;
	for (i = 0; i < f->foes_to_place; i++) {
		g_autoptr(GError) error = NULL;
		LfEnemy *enemy;
		gfloat feet[3];

		lf_entity_get_position(LF_ENTITY(lf_session_get_player(f->session)), feet);
		feet[0] += 6.0f + 2.0f * (gfloat)i;
		enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), kinds[i % 3], feet, &error);
		g_assert_no_error(error);
		lf_enemy_set_hostile(enemy, TRUE);
	}
	return FALSE;
}

static gboolean
on_started(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	f->started++;
	g_assert_cmpint(lf_hook_event_get_int(event, "tier", 0), >=, 1);
	g_assert_cmpint(lf_hook_event_get_int(event, "region", -1), ==, TS_REGION);
	return FALSE;
}

static gboolean
on_completed(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	f->completed++;
	f->completed_tier = lf_hook_event_get_int(event, "tier", 0);
	f->completed_bountiful = lf_hook_event_get_boolean(event, "bountiful", FALSE);
	g_assert_nonnull(lf_hook_event_get_string(event, "rewards"));
	return FALSE;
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
	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 11, "saves-dir", saves, "delves-enabled", TRUE,
	             "start-in-dungeon", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->delves = lf_delves_get_for_session(f->session);
	g_assert_nonnull(f->delves);
	g_assert_true(lf_delves_attach(f->session) == f->delves);
	f->hook_ids[0] = lf_hook_bus_connect(lf_session_get_hooks(f->session), LF_HOOK_DELVE_STARTED,
	                                     on_started, f, NULL, 0);
	f->hook_ids[1] = lf_hook_bus_connect(lf_session_get_hooks(f->session), LF_HOOK_DELVE_COMPLETED,
	                                     on_completed, f, NULL, 0);
	f->hook_ids[2] = lf_hook_bus_connect(lf_session_get_hooks(f->session), LF_HOOK_SPACE_CHANGED,
	                                     on_space, f, NULL, -10000);
	f->foes_to_place = 5;
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	lf_hook_bus_disconnect(lf_session_get_hooks(f->session), f->hook_ids[0]);
	lf_hook_bus_disconnect(lf_session_get_hooks(f->session), f->hook_ids[1]);
	lf_hook_bus_disconnect(lf_session_get_hooks(f->session), f->hook_ids[2]);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

static void
step(
	Fx    *f,
	guint  ticks
){
	guint i;

	for (i = 0; i < ticks; i++)
		lf_session_step(f->session, 1.0 / 60.0);
}

/* the run's living foes */
static GPtrArray *
living_foes(Fx *f)
{
	LfEntityManager *entities;
	GPtrArray *foes;
	guint i;

	entities = lf_session_get_entities(f->session);
	foes = g_ptr_array_new();
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) && lf_enemy_is_hostile(LF_ENEMY(entity)) &&
		    lf_entity_get_team(entity) != LF_MOBILE_TEAM_PLAYER_ALLY)
			g_ptr_array_add(foes, entity);
	}
	return foes;
}

/* slays the run's foes until the keeper comes, then the keeper */
static void
clear_run(Fx *f)
{
	LfEntity *keeper;
	guint guard;

	for (guard = 0; lf_delves_get_keeper(f->delves) == 0 && guard < 200; guard++) {
		g_autoptr(GPtrArray) foes = NULL;

		foes = living_foes(f);
		g_assert_cmpuint(foes->len, >, 0);
		lf_entity_die((LfEntity *)g_ptr_array_index(foes, 0), player(f));
	}
	g_assert_cmpuint(lf_delves_get_keeper(f->delves), !=, 0);
	keeper = lf_entity_manager_find(lf_session_get_entities(f->session), lf_delves_get_keeper(f->delves));
	g_assert_nonnull(keeper);
	g_assert_false(lf_delves_is_run_complete(f->delves));
	lf_entity_die(keeper, player(f));
	g_assert_true(lf_delves_is_run_complete(f->delves));
}

/* =========================================================================
 * Session tests
 * ========================================================================= */

static void
test_session_run(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) sites = NULL;
	g_autofree gchar *key = NULL;
	LfWorld *world;
	LfEnemy *companion;
	LfEntity *keeper;
	guint items_before;
	gint gold_before;
	guint i;

	(void)data;
	world = lf_session_get_world(f->session);
	/* the rewards into the pack (M12's way; G9's chest is /delves/session/chest) */
	g_object_set(f->world.config, "delves-reward-chest", FALSE, NULL);

	/* --- the region's delves: Castle Test only (Sentinel Docks has no dungeon) --- */
	sites = lf_delves_list_region_sites(f->delves, TS_REGION, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(sites->len, ==, 1);
	g_assert_cmpint(((LfDelveSite *)g_ptr_array_index(sites, 0))->location, ==, TS_DUNGEON);
	g_assert_cmpstr(((LfDelveSite *)g_ptr_array_index(sites, 0))->name, ==, LF_TS_DUNGEON_NAME);
	g_assert_true(((LfDelveSite *)g_ptr_array_index(sites, 0))->bountiful);
	g_clear_pointer(&sites, g_ptr_array_unref);
	sites = lf_delves_list_sites(f->delves);
	g_assert_cmpuint(sites->len, ==, 1);
	g_assert_true(lf_delves_board_available(f->delves));

	/* --- a tier 1 run --- */
	gold_before = lf_entity_get_gold(player(f));
	items_before = lf_item_collection_get_count(lf_entity_get_items(player(f)));
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(f->started, ==, 1);
	g_assert_true(lf_delves_in_run(f->delves));
	g_assert_cmpint(lf_delves_get_run_tier(f->delves), ==, 1);
	g_assert_true(lf_delves_get_run_bountiful(f->delves));
	g_assert_cmpuint(lf_delves_get_run_affixes(f->delves), ==, 0);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_cmpstr(lf_world_get_instance(world), ==, LF_DELVES_INSTANCE);
	key = lf_world_get_space_key(world);
	g_assert_true(g_str_has_suffix(key, ":delve"));
	g_assert_false(lf_delves_board_available(f->delves));

	/* a second run while one is under way is refused */
	g_assert_false(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* --- the companion: an ally, never hurt by the player --- */
	companion = lf_delves_get_companion(f->delves);
	g_assert_nonnull(companion);
	g_assert_cmpint(lf_entity_get_team(LF_ENTITY(companion)), ==, LF_MOBILE_TEAM_PLAYER_ALLY);
	g_assert_false(lf_enemy_is_hostile(companion));
	{
		gint health;

		health = lf_entity_get_health(LF_ENTITY(companion));
		lf_entity_damage(LF_ENTITY(companion), 5, LF_DAMAGE_SOURCE_MELEE, player(f));
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(companion)), ==, health);
		/* a foe's killing blow only beats it down */
		lf_entity_damage(LF_ENTITY(companion), 100000, LF_DAMAGE_SOURCE_FALL, NULL);
		g_assert_false(lf_entity_is_dead(LF_ENTITY(companion)));
		g_assert_true(lf_delves_is_companion_downed(f->delves));
		step(f, (guint)(LF_DELVES_DOWNED_SECONDS * 60.0) + 10);
		g_assert_false(lf_delves_is_companion_downed(f->delves));
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(companion)), >, 1);
	}

	/* --- the foes are the tier's: level, damage --- */
	{
		g_autoptr(GPtrArray) foes = NULL;

		foes = living_foes(f);
		g_assert_cmpuint(foes->len, ==, lf_delves_get_run_foes(f->delves));
		for (i = 0; i < foes->len; i++) {
			LfEnemy *enemy;

			enemy = LF_ENEMY(g_ptr_array_index(foes, i));
			g_assert_cmpint(lf_entity_get_level(LF_ENTITY(enemy)), >=,
			                lf_delve_tier_foe_level(1, lf_entity_get_level(player(f)), 1));
			if (lf_enemy_get_rank(enemy) == LF_FOE_RANK_PLAIN)
				g_assert_cmpfloat_with_epsilon(lf_enemy_get_damage_scale(enemy),
				                               lf_delve_foe_damage_scale(1, 0), 1e-9);
		}
	}
	g_assert_cmpuint(lf_delves_get_run_foes(f->delves), ==, 5);
	g_assert_cmpuint(lf_delves_get_run_objective(f->delves), ==, 3);   /* 60% of 5 */
	g_assert_cmpuint(lf_delves_get_keeper(f->delves), ==, 0);

	/* --- clear it: the keeper, then the rewards --- */
	clear_run(f);
	g_assert_cmpuint(f->completed, ==, 1);
	g_assert_cmpint(f->completed_tier, ==, 1);
	g_assert_true(f->completed_bountiful);
	g_assert_cmpint(lf_entity_get_gold(player(f)), >=, gold_before + 50);
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(player(f))), >, items_before);
	g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 1);
	g_assert_cmpuint(lf_delves_get_completions(f->delves, 1), ==, 1);
	g_assert_cmpuint(lf_delves_get_completions(f->delves, 0), ==, 1);
	g_assert_cmpint(lf_delves_get_journey_xp(f->delves), ==, 150);   /* 100, bountiful +50 */
	g_assert_cmpint(lf_delves_get_companion_xp(f->delves), >=, 80);
	g_assert_cmpint(lf_delves_get_keys(f->delves), ==, 0);   /* tier 1 earns none */
	g_assert_nonnull(lf_delves_get_run_rewards(f->delves));
	g_assert_nonnull(strstr(lf_delves_get_run_rewards(f->delves), "needs a key"));
	/* the keeper's body stays a body: a second death completes nothing */
	keeper = lf_entity_manager_find(lf_session_get_entities(f->session), lf_delves_get_keeper(f->delves));
	g_assert_nonnull(keeper);

	/* --- leaving ends the run; the next run meets the foes again --- */
	g_assert_true(lf_delves_leave(f->delves, &error));
	g_assert_no_error(error);
	g_assert_false(lf_delves_in_run(f->delves));
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	g_assert_null(lf_world_get_instance(world));
	g_assert_false(lf_delves_leave(f->delves, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	step(f, 2);
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 2, 1, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_delves_get_run_kills(f->delves), ==, 0);
	/* the keeper waits for the objective (or at once in a delve without foes) */
	g_assert_true(lf_delves_get_keeper(f->delves) == 0 || lf_delves_get_run_foes(f->delves) == 0);
	{
		g_autoptr(GPtrArray) foes = NULL;

		foes = living_foes(f);
		g_assert_cmpuint(foes->len, ==, lf_delves_get_run_foes(f->delves));
	}
	clear_run(f);
	g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 2);
	g_assert_cmpuint(f->completed, ==, 2);
	g_assert_cmpuint(lf_delves_get_run_kills(f->delves), ==, 3);

	/* a delve without foes: its keeper waits at the entrance */
	g_assert_true(lf_delves_leave(f->delves, NULL));
	step(f, 2);
	f->foes_to_place = 0;
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 3, 1, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_delves_get_run_objective(f->delves), ==, 0);
	g_assert_cmpuint(lf_delves_get_keeper(f->delves), !=, 0);
	clear_run(f);
	g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 3);
}

static void
test_session_gates(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	GVariantBuilder builder;

	(void)data;
	/* a closed tier, a key tier without a key */
	g_assert_false(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 4, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_false(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 0, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_false(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 9, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	/* a town without a dungeon, no such location */
	g_assert_false(lf_delves_start(f->delves, TS_REGION, TS_TOWN, 1, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_delves_start(f->delves, TS_REGION, 77, 1, 1, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_delves_in_run(f->delves));

	/* best tier 8: tier 9 opens but costs a key */
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "best-tier", g_variant_new_int32(8));
	state = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_true(lf_delves_restore_state(f->delves, state, &error));
	g_assert_no_error(error);
	g_assert_false(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 10, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_false(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 9, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "key"));
	g_clear_error(&error);
	g_assert_cmpint(lf_delves_add_keys(f->delves, 2), ==, 2);
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 9, 1, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_delves_get_keys(f->delves), ==, 1);
	/* tier 9: the week's two affixes */
	g_assert_cmpuint(lf_delves_get_run_affixes(f->delves), ==, lf_delves_get_week_affixes(f->delves));
	clear_run(f);
	/* completed at 9: a key earned, the bountiful coffer opened with one */
	g_assert_cmpint(lf_delves_get_keys(f->delves), ==, 1);
	g_assert_nonnull(strstr(lf_delves_get_run_rewards(f->delves), "bountiful coffer"));
	g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 9);
	/* the catalogue's delve achievements follow delve-completed */
	{
		LfAchievements *achievements;

		achievements = lf_achievements_get_for_session(f->session);
		g_assert_nonnull(achievements);
		g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(achievements, "first-delve")));
		g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(achievements, "delve-tier-8")));
		g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(achievements, "bountiful-coffer")));
		g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(achievements, "delve-tier-11")));
		g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(achievements, "companion-10")));
	}
	g_assert_true(lf_delves_leave(f->delves, NULL));

	/* keys are capped */
	g_assert_cmpint(lf_delves_add_keys(f->delves, 50), ==, LF_DELVE_MAX_KEYS);
	g_assert_cmpint(lf_delves_add_keys(f->delves, -50), ==, 0);

	/* delves off */
	g_object_set(f->world.config, "delves-enabled", FALSE, NULL);
	g_assert_false(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_assert_false(lf_delves_board_available(f->delves));
}

/* the first week from @from on whose affixes hold @want */
static guint
week_with(
	guint from,
	guint want
){
	guint week;

	for (week = from; week < from + 2000; week++)
		if ((lf_delve_week_affixes(week) & want) == want)
			return week;
	g_assert_not_reached();
	return 0;
}

static void
set_week(
	Fx    *f,
	guint  week
){
	LfWorldTime *clock;

	clock = lf_session_get_world_time(f->session);
	lf_world_time_from_seconds(clock, (guint64)week * 7u * 86400u + 3600u);
	g_assert_cmpuint(lf_delves_get_week(f->delves), ==, week);
}

static void
test_session_affixes(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GPtrArray) foes = NULL;
	GVariantBuilder builder;
	LfLighting *lighting;
	guint dark_frenzied;
	guint week;
	guint i;

	(void)data;
	lighting = lf_session_get_lighting(f->session);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "best-tier", g_variant_new_int32(7));
	state = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_true(lf_delves_restore_state(f->delves, state, &error));

	/* a week of darkness and frenzied foes, at tier 8: both */
	dark_frenzied = (1u << LF_DELVE_AFFIX_DARKNESS) | (1u << LF_DELVE_AFFIX_FRENZIED);
	week = week_with(lf_delves_get_week(f->delves) + 1, dark_frenzied);
	set_week(f, week);
	g_assert_cmpuint(lf_delves_get_week_affixes(f->delves), ==, dark_frenzied);
	g_assert_cmpuint(lf_delves_affixes_for_tier(f->delves, 8), ==, dark_frenzied);
	g_assert_cmpuint(lf_delves_affixes_for_tier(f->delves, 2), ==, 0);
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 8, 1, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_delves_get_run_affixes(f->delves), ==, dark_frenzied);
	g_assert_cmpfloat(lf_lighting_get_dungeon_scale(lighting), <, 1.0f);
	foes = living_foes(f);
	for (i = 0; i < foes->len; i++) {
		LfEnemy *enemy;

		enemy = LF_ENEMY(g_ptr_array_index(foes, i));
		if (lf_enemy_get_rank(enemy) == LF_FOE_RANK_PLAIN)
			g_assert_cmpfloat_with_epsilon(lf_enemy_get_damage_scale(enemy),
			                               lf_delve_foe_damage_scale(8, dark_frenzied), 1e-9);
	}
	g_assert_true(lf_delves_leave(f->delves, &error));
	g_assert_cmpfloat(lf_lighting_get_dungeon_scale(lighting), ==, 1.0f);

	/* delves.affixes off: none */
	g_object_set(f->world.config, "delves-affixes", FALSE, NULL);
	g_assert_cmpuint(lf_delves_affixes_for_tier(f->delves, 8), ==, 0);
}

static void
test_session_companion(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfDelveCompanionStats stats;
	LfEnemy *companion;

	(void)data;
	g_assert_cmpint(lf_delves_get_companion_level(f->delves), ==, 1);
	g_assert_cmpint(lf_delves_get_free_talent_points(f->delves), ==, 0);
	g_assert_false(lf_delves_spend_talent(f->delves, "keen-edge", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_false(lf_delves_spend_talent(f->delves, "nope", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* levels with use */
	g_assert_cmpint(lf_delves_add_companion_xp(f->delves, lf_delve_companion_xp_for_level(4)), ==, 3);
	g_assert_cmpint(lf_delves_get_companion_level(f->delves), ==, 4);
	g_assert_cmpint(lf_delves_get_free_talent_points(f->delves), ==, 3);
	g_assert_true(lf_delves_spend_talent(f->delves, "keen-edge", &error));
	g_assert_true(lf_delves_spend_talent(f->delves, "keen-edge", &error));
	g_assert_true(lf_delves_spend_talent(f->delves, "keen-edge", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_delves_get_talent_rank(f->delves, "keen-edge"), ==, 3);
	g_assert_cmpint(lf_delves_get_free_talent_points(f->delves), ==, 0);
	g_assert_false(lf_delves_spend_talent(f->delves, "vigour", &error));
	g_clear_error(&error);
	lf_delves_add_companion_xp(f->delves, 100000);
	g_assert_false(lf_delves_spend_talent(f->delves, "keen-edge", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	lf_delves_reset_talents(f->delves);
	g_assert_cmpint(lf_delves_get_talent_rank(f->delves, "keen-edge"), ==, 0);
	g_assert_cmpint(lf_delves_get_talent_rank(f->delves, "nope"), ==, -1);

	/* in the delve: the figure of its role, its numbers */
	lf_delves_set_companion_role(f->delves, LF_DELVE_ROLE_TANK);
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_no_error(error);
	companion = lf_delves_get_companion(f->delves);
	g_assert_nonnull(companion);
	g_assert_cmpint(lf_enemy_get_mobile_id(companion), ==, 145);
	lf_delves_get_companion_stats(f->delves, &stats);
	g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(companion)), ==, stats.max_health);
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(companion)), ==, lf_delves_get_companion_level(f->delves));
	/* another role: another figure */
	lf_delves_set_companion_role(f->delves, LF_DELVE_ROLE_HEALER);
	companion = lf_delves_get_companion(f->delves);
	g_assert_nonnull(companion);
	g_assert_cmpint(lf_enemy_get_mobile_id(companion), ==, 132);
	/* the healer mends the player */
	lf_entity_set_health(player(f), 1);
	step(f, 60 * 9);
	g_assert_cmpint(lf_entity_get_health(player(f)), >, 1);
	/* it follows: far away, it catches up */
	{
		gfloat feet[3];

		lf_entity_get_position(LF_ENTITY(companion), feet);
		feet[0] += 60.0f;
		lf_entity_set_position(LF_ENTITY(companion), feet);
		step(f, 3);
		g_assert_cmpfloat(lf_entity_get_health(LF_ENTITY(companion)), >, 0);
		lf_entity_get_position(LF_ENTITY(companion), feet);
		{
			gfloat at[3];

			lf_entity_get_position(player(f), at);
			g_assert_cmpfloat(fabsf(feet[0] - at[0]) + fabsf(feet[2] - at[2]), <, LF_DELVES_CATCH_UP_DISTANCE);
		}
	}
	/* a group run brings no companion */
	g_assert_true(lf_delves_leave(f->delves, &error));
	step(f, 2);
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 3, &error));
	g_assert_cmpuint(lf_delves_get_run_party(f->delves), ==, 3);
	g_assert_null(lf_delves_get_companion(f->delves));
}

static void
test_session_journey(
	Fx            *f,
	gconstpointer  data
){
	gint gold;

	(void)data;
	gold = lf_entity_get_gold(player(f));
	g_assert_cmpint(lf_delves_add_journey_xp(f->delves, 0), ==, 0);
	g_assert_cmpint(lf_delves_add_journey_xp(f->delves, 1000), ==, 2);
	g_assert_cmpint(lf_delves_get_journey_level(f->delves), ==, 2);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold + 100 + 200);
	g_assert_cmpint(lf_delves_get_keys(f->delves), ==, 1);
	/* level 5: a cache piece */
	{
		guint before;

		before = lf_item_collection_get_count(lf_entity_get_items(player(f)));
		g_assert_cmpint(lf_delves_add_journey_xp(f->delves, 1500), ==, 3);
		g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(player(f))), >, before);
	}
	g_assert_cmpint(lf_delves_add_journey_xp(f->delves, G_MAXINT64 / 4), ==, LF_DELVE_JOURNEY_MAX_LEVEL - 5);
	g_assert_cmpint(lf_delves_get_keys(f->delves), ==, LF_DELVE_MAX_KEYS);
}

static void
test_session_save(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	LfSaveGame *save;
	GVariantBuilder builder;
	gint saved_keys;
	guint64 slain;
	gfloat stood[3];

	(void)data;
	/* --- progress to keep --- */
	lf_delves_add_companion_xp(f->delves, lf_delve_companion_xp_for_level(3));
	lf_delves_set_companion_role(f->delves, LF_DELVE_ROLE_TANK);
	g_assert_true(lf_delves_spend_talent(f->delves, "stalwart", NULL));
	lf_delves_add_keys(f->delves, 3);
	lf_delves_add_journey_xp(f->delves, 700);
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_no_error(error);
	clear_run(f);
	g_assert_true(lf_delves_leave(f->delves, NULL));
	step(f, 2);

	/* --- the state round trip --- */
	state = lf_delves_save_state(f->delves);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	{
		g_autoptr(LfDelves) fresh = NULL;

		/* a second object of the same session: only state, no hooks */
		fresh = (LfDelves *)g_object_new(LF_TYPE_DELVES, NULL);
		g_assert_true(lf_delves_restore_state(fresh, state, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_delves_get_best_tier(fresh), ==, 1);
		g_assert_cmpuint(lf_delves_get_completions(fresh, 1), ==, 1);
		g_assert_cmpint(lf_delves_get_keys(fresh), ==, lf_delves_get_keys(f->delves));
		g_assert_cmpint(lf_delves_get_journey_xp(fresh), ==, lf_delves_get_journey_xp(f->delves));
		g_assert_cmpint(lf_delves_get_companion_xp(fresh), ==, lf_delves_get_companion_xp(f->delves));
		g_assert_cmpint(lf_delves_get_companion_role(fresh), ==, LF_DELVE_ROLE_TANK);
		g_assert_cmpint(lf_delves_get_talent_rank(fresh, "stalwart"), ==, 1);
		again = lf_delves_save_state(fresh);
		g_assert_true(g_variant_equal(state, again));
	}

	/* --- refusals leave the state alone --- */
	{
		static const gchar * const broken[] = {
			"{'keys': <'three'>}",
			"{'best-tier': <12>}",
			"{'companion-xp': <int64 -5>}",
			"{'companion-role': <'bard'>}",
			"{'run': <{'region': <0>, 'location': <1>, 'tier': <0>}>}",
			"{'run': <{'region': <0>, 'location': <1>, 'tier': <2>, 'affixes': <'dragons'>}>}",
			"[1, 2]"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(broken); i++) {
			g_autoptr(GVariant) bad = NULL;

			/* g_variant_parse() returns a full (non-floating) reference */
			bad = g_variant_parse(NULL, broken[i], NULL, NULL, &error);
			g_assert_no_error(error);
			g_assert_false(lf_delves_restore_state(f->delves, bad, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
			g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 1);
			g_assert_cmpint(lf_delves_get_companion_role(f->delves), ==, LF_DELVE_ROLE_TANK);
		}
	}
	/* an unknown talent (a later release's) is refunded, not refused */
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "companion-xp", g_variant_new_int64(lf_delve_companion_xp_for_level(5)));
	/* g_variant_new_parsed() is floating: the builder takes it */
	g_variant_builder_add(&builder, "{sv}", "talents",
	                      g_variant_new_parsed("@a{si} {'wings': 2, 'bulwark': 9}"));
	{
		g_autoptr(GVariant) odd = NULL;

		odd = g_variant_ref_sink(g_variant_builder_end(&builder));
		g_assert_true(lf_delves_restore_state(f->delves, odd, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_delves_get_talent_rank(f->delves, "bulwark"), ==, LF_DELVE_TALENT_MAX_RANK);
		g_assert_cmpint(lf_delves_get_free_talent_points(f->delves), ==, 1);
		g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 0);
	}
	g_assert_true(lf_delves_restore_state(f->delves, state, &error));

	/* --- through a save slot, inside a run (G9, section 2): progress
	 * kept, and the run resumes where the player stood, the slain foe
	 * still slain and counted --- */
	save = lf_session_get_save_game(f->session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_DELVES_SAVE_SECTION), ==, 2);
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 2, 1, &error));
	g_assert_no_error(error);
	{
		g_autoptr(GPtrArray) foes = NULL;
		gfloat feet[3];

		foes = living_foes(f);
		g_assert_cmpuint(foes->len, >, 1);
		slain = lf_entity_get_load_id((LfEntity *)g_ptr_array_index(foes, 0));
		lf_entity_die((LfEntity *)g_ptr_array_index(foes, 0), player(f));
		g_assert_cmpuint(lf_delves_get_run_kills(f->delves), ==, 1);
		lf_entity_get_position(player(f), feet);
		feet[0] += 1.0f;
		lf_session_teleport_player(f->session, feet);
		step(f, 2);
		lf_entity_get_position(player(f), stood);
	}
	saved_keys = lf_delves_get_keys(f->delves);
	g_assert_true(lf_save_game_save(save, "delve", LF_SAVE_KIND_MANUAL, "Delve", &error));
	g_assert_no_error(error);
	g_assert_true(lf_delves_leave(f->delves, NULL));
	step(f, 2);
	lf_delves_add_keys(f->delves, -10);
	g_assert_true(lf_save_game_load(save, "delve", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_delves_get_keys(f->delves), ==, saved_keys);
	g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 1);
	g_assert_true(lf_delves_in_run(f->delves));
	g_assert_cmpint(lf_delves_get_run_tier(f->delves), ==, 2);
	step(f, 2);
	g_assert_cmpstr(lf_world_get_instance(lf_session_get_world(f->session)), ==, LF_DELVES_INSTANCE);
	g_assert_true(lf_delves_in_run(f->delves));
	g_assert_cmpuint(lf_delves_get_run_kills(f->delves), ==, 1);
	{
		LfEntity *dead;
		gfloat feet[3];

		dead = lf_entity_manager_find(lf_session_get_entities(f->session), slain);
		g_assert_true(dead == NULL || lf_entity_is_dead(dead));
		lf_entity_get_position(player(f), feet);
		g_assert_cmpfloat(fabsf(feet[0] - stood[0]) + fabsf(feet[2] - stood[2]), <, 0.5f);
	}
	g_assert_nonnull(lf_delves_get_companion(f->delves));
	clear_run(f);
	g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 2);

	/* --- a broken run to resume is refused --- */
	{
		g_autoptr(GVariant) bad = NULL;

		bad = g_variant_parse(NULL, "{'run': <{'region': <0>, 'location': <1>, 'tier': <2>, 'resume': <true>}>}",
		                      NULL, NULL, &error);
		g_assert_no_error(error);
		g_assert_false(lf_delves_restore_state(f->delves, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* --- a new game forgets it all --- */
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(f->world.config);
		g_assert_true(lf_new_game_start(f->session, options, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 0);
		g_assert_cmpint(lf_delves_get_keys(f->delves), ==, 0);
		g_assert_false(lf_delves_in_run(f->delves));
	}
}

/* G9: the rewards lie in a chest where the keeper fell */
static void
test_session_chest(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfContainer *chest;
	LfEntity *keeper;
	gfloat fell[3];
	gfloat at[3];
	guint items_before;
	gint gold_before;
	guint i;
	gint gold;

	(void)data;
	gold_before = lf_entity_get_gold(player(f));
	items_before = lf_item_collection_get_count(lf_entity_get_items(player(f)));
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_no_error(error);
	for (i = 0; lf_delves_get_keeper(f->delves) == 0 && i < 200; i++) {
		g_autoptr(GPtrArray) foes = living_foes(f);

		lf_entity_die((LfEntity *)g_ptr_array_index(foes, 0), player(f));
	}
	keeper = lf_entity_manager_find(lf_session_get_entities(f->session), lf_delves_get_keeper(f->delves));
	g_assert_nonnull(keeper);
	lf_entity_get_position(keeper, fell);
	lf_entity_die(keeper, player(f));
	g_assert_true(lf_delves_is_run_complete(f->delves));

	/* nothing in the pack, the gold not in the purse */
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold_before);
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(player(f))), ==, items_before);
	g_assert_nonnull(strstr(lf_delves_get_run_rewards(f->delves), "in the reward chest"));

	/* the chest where it fell: the tier's piece and its gold */
	chest = NULL;
	for (i = 0; i < lf_loot_system_get_count(lf_session_get_loot(f->session)); i++) {
		LfContainer *c;

		c = lf_loot_system_get_container(lf_session_get_loot(f->session), i);
		if (g_strcmp0(lf_container_get_name(c), "Delve reward chest") == 0)
			chest = c;
	}
	g_assert_nonnull(chest);
	lf_container_get_position(chest, at);
	g_assert_cmpfloat(fabsf(at[0] - fell[0]) + fabsf(at[2] - fell[2]), <, 0.01f);
	gold = 0;
	for (i = 0; i < lf_item_collection_get_count(lf_container_get_items(chest)); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(lf_container_get_items(chest), i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY)
			gold += lf_item_get_stack_count(item);
	}
	g_assert_cmpint(gold, ==, 50);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(chest)), ==, 2);
}

/* G9: the dungeon's hand-made keeper: its name and powers (in the
 * delve's body when the game lacks its kind), its call at half health */
/* a slab of floor (its top at @y) for a walk grid of the test's own */
static void
floor_slab(
	LfCollisionGeometry *g,
	gfloat               x0,
	gfloat               z0,
	gfloat               x1,
	gfloat               z1,
	gfloat               y
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];

	a[0] = x0; a[1] = y; a[2] = z0;
	b[0] = x1; b[1] = y; b[2] = z0;
	c[0] = x1; c[1] = y; c[2] = z1;
	d[0] = x0; d[1] = y; d[2] = z1;
	/* the top, facing up */
	lf_collision_geometry_append_triangle(g, a, c, b, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(g, a, d, c, LF_COLLISION_TAG_STATIC);
}

/*
 * The gaps batch 2 integration: the keeper comes on floor the player
 * reaches, and a keeper that stands where the player's walk cannot reach
 * (as one that dropped off a ledge) is placed again, after a few
 * seconds, on floor the player reaches.  The walk grid is the test's own
 * (the synthetic dungeon is a few samples): a wide floor round the
 * player and a ledge 60 m off it, joined to nothing.
 */
static void
test_session_keeper_reach(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNavGrid) grid = NULL;
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	LfWorld *world;
	LfEntity *keeper;
	gfloat feet[3];
	gfloat at[3];
	gfloat ledge[3];
	gfloat home[3];
	gboolean back;
	guint i;

	(void)data;
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_no_error(error);
	world = lf_session_get_world(f->session);
	lf_entity_get_position(player(f), feet);
	geometry = lf_collision_geometry_new();
	floor_slab(geometry, feet[0] - 30.0f, feet[2] - 30.0f, feet[0] + 30.0f, feet[2] + 30.0f, feet[1]);
	floor_slab(geometry, feet[0] + 90.0f, feet[2] - 5.0f, feet[0] + 100.0f, feet[2] + 5.0f, feet[1] + 6.0f);
	grid = lf_nav_grid_new();
	g_assert_true(lf_nav_grid_bake(grid, geometry, lf_world_get_collision(world), NULL, &error));
	g_assert_no_error(error);
	lf_nav_grid_attach(grid, lf_world_get_collision(world), lf_world_get_scene(world));
	g_assert_true(lf_nav_grid_ensure_for_world(world, NULL) == grid);
	g_assert_cmpuint(lf_nav_grid_get_region(grid, feet), !=, 0);

	for (i = 0; lf_delves_get_keeper(f->delves) == 0 && i < 200; i++) {
		g_autoptr(GPtrArray) foes = living_foes(f);

		lf_entity_die((LfEntity *)g_ptr_array_index(foes, 0), player(f));
	}
	keeper = lf_entity_manager_find(lf_session_get_entities(f->session), lf_delves_get_keeper(f->delves));
	g_assert_nonnull(keeper);
	/* it came on floor the player reaches */
	lf_entity_get_position(keeper, at);
	g_assert_true(lf_nav_grid_is_connected(grid, feet, at));

	/* --- on the ledge nobody walks to --- */
	ledge[0] = feet[0] + 95.0f;
	ledge[1] = feet[1] + 6.0f;
	ledge[2] = feet[2];
	g_assert_cmpuint(lf_nav_grid_get_region(grid, ledge), !=, 0);
	g_assert_false(lf_nav_grid_is_connected(grid, feet, ledge));
	lf_entity_set_position(keeper, ledge);
	step(f, 1);
	lf_entity_get_position(keeper, at);
	g_assert_false(lf_nav_grid_is_connected(grid, feet, at));
	/* a few seconds out of reach: placed again where the player walks */
	/* (the player held where it stands and the keeper on the ledge: the
	 * synthetic dungeon has no floor of its own under either) */
	memcpy(home, feet, sizeof(home));
	back = FALSE;
	for (i = 0; i < 6 * 60 && !back; i++) {
		lf_session_teleport_player(f->session, home);
		lf_entity_set_position(keeper, at[0] > home[0] + 60.0f ? ledge : at);
		step(f, 1);
		lf_entity_get_position(keeper, at);
		back = lf_nav_grid_is_connected(grid, home, at);
	}
	g_assert_true(back);
	g_assert_cmpfloat(i, >=, 2 * 60);
	g_assert_false(lf_entity_is_dead(keeper));
}

static void
test_session_hand_made_keeper(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const LfDelveKeeper *own;
	LfLocation *location;
	LfEntity *keeper;
	g_autofree gchar *name = NULL;
	guint before;
	guint after;
	guint i;
	LfDungeonType type;

	(void)data;
	/* every dungeon type has one, each its own */
	g_assert_cmpuint(lf_delve_keeper_count(), ==, LF_DUNGEON_TYPE_CEMETERY + 1);
	for (i = 0; i <= LF_DUNGEON_TYPE_CEMETERY; i++) {
		own = lf_delve_keeper_for_dungeon((LfDungeonType)i);
		g_assert_nonnull(own);
		g_assert_cmpint(own->dungeon, ==, i);
		g_assert_cmpuint(own->affixes, !=, 0);
		g_assert_cmpfloat(own->health_scale, >=, 1.0);
	}
	g_assert_null(lf_delve_keeper_for_dungeon(LF_DUNGEON_TYPE_NO_DUNGEON));

	location = lf_maps_file_get_location(lf_world_get_maps(lf_session_get_world(f->session)), TS_REGION,
	                                     TS_DUNGEON, &error);
	g_assert_no_error(error);
	type = lf_location_get_summary(location)->dungeon_type;
	lf_location_unref(location);
	own = lf_delve_keeper_for_dungeon(type);
	g_assert_nonnull(own);

	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_no_error(error);
	for (i = 0; lf_delves_get_keeper(f->delves) == 0 && i < 200; i++) {
		g_autoptr(GPtrArray) foes = living_foes(f);

		lf_entity_die((LfEntity *)g_ptr_array_index(foes, 0), player(f));
	}
	keeper = lf_entity_manager_find(lf_session_get_entities(f->session), lf_delves_get_keeper(f->delves));
	g_assert_nonnull(keeper);
	name = g_strdup_printf("%s, Keeper of the Delve", own->name);
	g_assert_cmpstr(lf_entity_get_name(keeper), ==, name);
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(keeper)), ==, LF_FOE_RANK_CHAMPION);
	g_assert_cmpuint(lf_enemy_get_affixes(LF_ENEMY(keeper)) & own->affixes, ==, own->affixes);

	/* --- at half health it calls for aid, once --- */
	before = lf_entity_manager_get_count(lf_session_get_entities(f->session));
	lf_entity_set_health(keeper, lf_entity_get_max_health(keeper) / 2 - 1);
	step(f, 1);
	after = lf_entity_manager_get_count(lf_session_get_entities(f->session));
	g_assert_cmpuint(after, >=, before + LF_DELVE_KEEPER_MINIONS);
	step(f, 1);
	g_assert_cmpuint(lf_entity_manager_get_count(lf_session_get_entities(f->session)), <=,
	                 after + 1);   /* a summoner's own minion at most, never another call */

	/* --- the option off: the promoted keeper of M12 --- */
	lf_entity_die(keeper, player(f));
	g_assert_true(lf_delves_leave(f->delves, NULL));
	step(f, 2);
	g_object_set(f->world.config, "delves-hand-made-keepers", FALSE, NULL);
	g_assert_true(lf_delves_start(f->delves, TS_REGION, TS_DUNGEON, 1, 1, &error));
	g_assert_no_error(error);
	for (i = 0; lf_delves_get_keeper(f->delves) == 0 && i < 200; i++) {
		g_autoptr(GPtrArray) foes = living_foes(f);

		lf_entity_die((LfEntity *)g_ptr_array_index(foes, 0), player(f));
	}
	keeper = lf_entity_manager_find(lf_session_get_entities(f->session), lf_delves_get_keeper(f->delves));
	g_assert_nonnull(keeper);
	g_assert_null(strstr(lf_entity_get_name(keeper), own->name));
}

/* G9: the best tier is raised only by completions, or by a grant with
 * delves.grant-tiers */
static void
test_session_best_tier_guard(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_false(lf_delves_set_best_tier(f->delves, 7, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 0);
	g_assert_false(lf_delves_set_best_tier(f->delves, 12, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_object_set(f->world.config, "delves-grant-tiers", TRUE, NULL);
	g_assert_true(lf_delves_set_best_tier(f->delves, 7, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_delves_get_best_tier(f->delves), ==, 7);
	g_object_set(f->world.config, "delves-grant-tiers", FALSE, NULL);
	/* lowering is always allowed */
	g_assert_true(lf_delves_set_best_tier(f->delves, 2, &error));
	g_assert_no_error(error);
	g_assert_false(lf_delves_set_best_tier(f->delves, 3, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
}

static void
on_board_activated(
	LfDelves *delves,
	gboolean  stone,
	gpointer  user_data
){
	(void)delves;
	(void)stone;
	(*(guint *)user_data)++;
}

/* G9: the placed board beside the town's bulletin board and the stone at
 * the delve dungeon's way in; a look at either opens the window */
static void
test_session_board_object(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	guint opened;
	guint signalled;
	gfloat at[3];
	gfloat eye[3];
	gfloat dir[3];
	gboolean any;
	guint i;

	(void)data;
	opened = 0;
	signalled = 0;
	g_signal_connect(f->delves, "board-activated", G_CALLBACK(on_board_activated), &signalled);
	g_assert_cmpuint(lf_delves_get_board_spot_count(f->delves), ==, LF_DELVES_N_BOARD_SPOTS);
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(f->session), 101, 200, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	/* Castle Test: a delve dungeon; its stone stands when its pixel has a
	 * start marker; the town board only beside a bulletin board */
	any = FALSE;
	for (i = 0; i < LF_DELVES_N_BOARD_SPOTS; i++) {
		if (!lf_delves_get_board_spot(f->delves, i, at))
			continue;
		any = TRUE;
		/* a look at it from two metres in front touches it */
		eye[0] = at[0];
		eye[1] = at[1] + LF_DELVES_BOARD_HEIGHT * 0.5f;
		eye[2] = at[2] - 2.0f;
		dir[0] = 0.0f;
		dir[1] = 0.0f;
		dir[2] = 1.0f;
		g_assert_true(lf_delves_activate_board(f->delves, eye, dir));
		opened++;
		/* looking away does not */
		dir[2] = -1.0f;
		g_assert_false(lf_delves_activate_board(f->delves, eye, dir));
		/* too far does not */
		eye[2] = at[2] - LF_DELVES_BOARD_REACH - 1.0f;
		dir[2] = 1.0f;
		g_assert_false(lf_delves_activate_board(f->delves, eye, dir));
	}
	g_assert_true(any);
	g_assert_cmpuint(opened, >=, 1);
	g_assert_cmpuint(signalled, ==, opened);

	/* off: nothing stands */
	g_object_set(f->world.config, "delves-board-object", FALSE, NULL);
	for (i = 0; i < LF_DELVES_N_BOARD_SPOTS; i++)
		g_assert_false(lf_delves_get_board_spot(f->delves, i, NULL));
	g_object_set(f->world.config, "delves-board-object", TRUE, NULL);
	g_object_set(f->world.config, "delves-enabled", FALSE, NULL);
	for (i = 0; i < LF_DELVES_N_BOARD_SPOTS; i++)
		g_assert_false(lf_delves_get_board_spot(f->delves, i, NULL));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/delves/rules/tiers", test_tier_table);
	g_test_add_func("/delves/rules/affix-scales", test_affix_scales);
	g_test_add_func("/delves/rules/tier-gates", test_tier_gates);
	g_test_add_func("/delves/rules/week-rotation", test_week_rotation);
	g_test_add_func("/delves/rules/bountiful-rotation", test_bountiful_rotation);
	g_test_add_func("/delves/rules/affix-strings", test_affix_strings);
	g_test_add_func("/delves/layout/subset", test_layout_subset);
	g_test_add_func("/delves/layout/generated", test_layout_generated);
	g_test_add_func("/delves/layout/failures", test_layout_failures);
	g_test_add_func("/delves/rules/journey", test_journey);
	g_test_add_func("/delves/rules/companion", test_companion_rules);

#define ADD(path, func) g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)
	ADD("/delves/session/run", test_session_run);
	ADD("/delves/session/gates", test_session_gates);
	ADD("/delves/session/affixes", test_session_affixes);
	ADD("/delves/session/companion", test_session_companion);
	ADD("/delves/session/journey", test_session_journey);
	ADD("/delves/session/save", test_session_save);
	ADD("/delves/session/chest", test_session_chest);
	ADD("/delves/session/hand-made-keeper", test_session_hand_made_keeper);
	ADD("/delves/session/keeper-reach", test_session_keeper_reach);
	ADD("/delves/session/best-tier-guard", test_session_best_tier_guard);
	ADD("/delves/session/board-object", test_session_board_object);
#undef ADD

	return g_test_run();
}
