/*
 * test-content-defs.c - the big content catalogue, the group scaling and
 *                       the ledger of sigils and the Firmament (M19, U19.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic, no session: the built-in catalogue and every refusal of its
 * reader (versions, ids, ranges, effect kinds, requirement cycles, a
 * reward naming a set that does not exist, a bonus asking for more
 * pieces than its set has); the group scale (a party of one is the
 * design, health and damage and foes and loot grow with every player,
 * the knee after the fifth, the cap, the foe counts, the tier bonus);
 * the ledger: sigils owned, attuned (slots, a slot's piece giving way,
 * the limit) and their set bonuses by the effects they total, rolling
 * the set's fewest, the Firmament (points earned and spent, requirements,
 * refunds, respec), lockouts and clears, and the saved state with every
 * refusal of the reader.
 */

#include <librefall.h>
#include <string.h>
#include <glib/gstdio.h>

static LfContentCatalogue *
builtin(void)
{
	return lf_content_catalogue_get_builtin();
}

static void
assert_refused(
	const gchar *yaml,
	const gchar *fragment
){
	g_autoptr(GError) error = NULL;
	LfContentCatalogue *parsed;

	parsed = lf_content_catalogue_parse(yaml, -1, &error);
	if (parsed != NULL)
		g_error("not refused (wanted \"%s\"):\n%s", fragment, yaml);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	if (strstr(error->message, fragment) == NULL)
		g_error("refused with \"%s\", wanted \"%s\":\n%s", error->message, fragment, yaml);
}

/* ------------------------------------------------------------------ */
/* The catalogue                                                      */

static void
test_builtin(void)
{
	LfContentCatalogue *catalogue;
	const LfSuperDungeonDef *super;
	const LfSigilSet *set;
	guint i;
	guint j;

	catalogue = builtin();
	g_assert_nonnull(catalogue);
	g_assert_cmpuint(lf_content_catalogue_get_super_dungeon_count(catalogue), ==, 3);
	g_assert_cmpuint(lf_content_catalogue_get_elite_gate_count(catalogue), ==, 2);
	g_assert_cmpuint(lf_content_catalogue_get_serpent_count(catalogue), ==, 2);
	g_assert_cmpuint(lf_content_catalogue_get_sigil_set_count(catalogue), ==, 4);
	g_assert_cmpuint(lf_content_catalogue_get_constellation_count(catalogue), ==, 4);
	g_assert_cmpuint(lf_content_catalogue_get_node_count(catalogue), >=, 18);

	/* the first dungeon in full */
	super = lf_content_catalogue_find_super_dungeon(catalogue, "drowned-reliquary");
	g_assert_nonnull(super);
	g_assert_cmpstr(super->name, ==, "The Drowned Reliquary");
	g_assert_cmpuint(super->wings->len, ==, 3);
	g_assert_cmpuint(super->min_group, ==, 1);
	g_assert_cmpuint(super->max_group, ==, 5);
	g_assert_cmpuint(super->lockout_hours, ==, 7 * 24);
	g_assert_cmpstr(super->reward.sigil_set, ==, "wardens-vigil");
	g_assert_cmpint(super->reward.tier, ==, (gint)LF_ITEM_TIER_RARE);
	g_assert_cmpuint(((const LfSuperWing *)g_ptr_array_index(super->wings, 2))->roster->len, ==, 5);

	/* every reward's set exists, every wing's keeper is a mobile and
	 * every piece belongs to exactly one set */
	for (i = 0; i < lf_content_catalogue_get_super_dungeon_count(catalogue); i++) {
		super = lf_content_catalogue_get_super_dungeon(catalogue, i);
		g_assert_nonnull(lf_content_catalogue_find_sigil_set(catalogue, super->reward.sigil_set));
		for (j = 0; j < super->wings->len; j++)
			g_assert_cmpint(((const LfSuperWing *)g_ptr_array_index(super->wings, j))->keeper_mobile, >=, 0);
	}
	set = lf_content_catalogue_find_sigil_set(catalogue, "ember-oath");
	g_assert_nonnull(set);
	g_assert_cmpuint(set->pieces->len, ==, 4);
	g_assert_nonnull(lf_content_catalogue_find_sigil_piece(catalogue, "ember-brand", &set));
	g_assert_cmpstr(set->id, ==, "ember-oath");
	g_assert_null(lf_content_catalogue_find_sigil_piece(catalogue, "no-such-piece", NULL));
	g_assert_null(lf_content_catalogue_find_super_dungeon(catalogue, "nope"));
	g_assert_null(lf_content_catalogue_get_super_dungeon(catalogue, 99));
	g_assert_cmpuint(lf_content_catalogue_get_shared_rules(catalogue)->goal_factor, ==, 3);

	/* the same catalogue every time */
	g_assert_true(builtin() == catalogue);
}

#define HEAD "version: 1\n"
#define SET_OK \
	"sigil-sets:\n" \
	"  - id: s\n" \
	"    name: S\n" \
	"    pieces:\n" \
	"      - { id: s1, name: One, slot: a }\n" \
	"      - { id: s2, name: Two, slot: b }\n" \
	"    bonuses:\n" \
	"      - { pieces: 2, effects: [ { kind: gold, amount: 5 } ] }\n"

static void
test_parse_ok(void)
{
	g_autoptr(GError) error = NULL;
	LfContentCatalogue *catalogue;

	/* the smallest document, and one with only a set */
	catalogue = lf_content_catalogue_parse(HEAD, -1, &error);
	g_assert_no_error(error);
	g_assert_nonnull(catalogue);
	g_assert_cmpuint(lf_content_catalogue_get_super_dungeon_count(catalogue), ==, 0);
	lf_content_catalogue_unref(catalogue);
	catalogue = lf_content_catalogue_parse(HEAD SET_OK, -1, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_content_catalogue_get_sigil_set_count(catalogue), ==, 1);
	lf_content_catalogue_unref(catalogue);
}

static void
test_parse_refusals(void)
{
	/* the document itself */
	assert_refused("version: 2\n", "version 2");
	assert_refused("- a\n- b\n", "expected a mapping");
	assert_refused("version: [1\n", "big content catalogue");
	assert_refused("version: x\n", "version");

	/* sigil sets */
	assert_refused(HEAD "sigil-sets:\n  - { name: S }\n", "no valid id");
	assert_refused(HEAD "sigil-sets:\n  - { id: s, name: S }\n", "2 .. 8 pieces");
	assert_refused(HEAD SET_OK
	               "  - id: s\n    name: S again\n    pieces:\n"
	               "      - { id: t1, name: One, slot: a }\n      - { id: t2, name: Two, slot: b }\n"
	               "    bonuses:\n      - { pieces: 2, effects: [ { kind: gold, amount: 5 } ] }\n",
	               "listed twice");
	assert_refused(HEAD "sigil-sets:\n  - id: s\n    name: S\n    pieces:\n"
	               "      - { id: s1, name: One, slot: a }\n      - { id: s2, name: Two, slot: a }\n"
	               "    bonuses:\n      - { pieces: 2, effects: [ { kind: gold, amount: 5 } ] }\n",
	               "repeats an id or a slot");
	assert_refused(HEAD "sigil-sets:\n  - id: s\n    name: S\n    pieces:\n"
	               "      - { id: s1, name: One, slot: a }\n      - { id: s2, name: Two, slot: b }\n"
	               "    bonuses:\n      - { pieces: 3, effects: [ { kind: gold, amount: 5 } ] }\n",
	               "needs 2 .. 2 pieces");
	assert_refused(HEAD "sigil-sets:\n  - id: s\n    name: S\n    pieces:\n"
	               "      - { id: s1, name: One, slot: a }\n      - { id: s2, name: Two, slot: b }\n"
	               "    bonuses:\n      - { pieces: 2, effects: [ { kind: luck, amount: 5 } ] }\n",
	               "unknown effect kind");
	assert_refused(HEAD "sigil-sets:\n  - id: s\n    name: S\n    pieces:\n"
	               "      - { id: s1, name: One, slot: a }\n      - { id: s2, name: Two, slot: b }\n"
	               "    bonuses:\n      - { pieces: 2, effects: [ { kind: gold, amount: 0 } ] }\n",
	               "non-zero amount");
	assert_refused(HEAD "sigil-sets:\n  - id: s\n    name: S\n    pieces:\n"
	               "      - { id: s1, name: One, slot: a }\n      - { id: s2, name: Two, slot: b }\n"
	               "    bonuses:\n      - { pieces: 2, effects: [] }\n", "no effects");

	/* super dungeons: ranges, wings and the reward's set */
	assert_refused(HEAD "super-dungeons:\n  - { id: d, name: D, map: [5000, 5], wings: [] }\n", "whole number");
	assert_refused(HEAD "super-dungeons:\n  - { id: d, name: D, map: [5, 700], wings: [] }\n",
	               "on the 1000 x 500 map");
	assert_refused(HEAD "super-dungeons:\n  - { id: d, name: D, map: [5, 5] }\n", "1 .. 8 wings");
	assert_refused(HEAD "super-dungeons:\n  - { id: d, name: D, map: [5, 5], group: [4, 2], wings: [ { name: W } ] }\n",
	               "min <= max");
	assert_refused(HEAD "super-dungeons:\n  - { id: d, name: D, map: [5, 5], wings: [ { name: W, keeper: K } ] }\n",
	               "keeper-mobile");
	assert_refused(HEAD "super-dungeons:\n  - id: d\n    name: D\n    map: [5, 5]\n"
	               "    reward: { sigil-set: ghost }\n    wings:\n"
	               "      - { name: W, keeper: K, keeper-mobile: 5, roster: [1] }\n",
	               "unknown set \"ghost\"");
	assert_refused(HEAD "super-dungeons:\n  - id: d\n    name: D\n    map: [5, 5]\n"
	               "    reward: { tier: poor }\n    wings:\n"
	               "      - { name: W, keeper: K, keeper-mobile: 5, roster: [1] }\n", "gear tier");
	assert_refused(HEAD "super-dungeons:\n  - id: d\n    name: D\n    map: [5, 5]\n    wings:\n"
	               "      - { name: W, keeper: K, keeper-mobile: 5, roster: [1], blocks: 99 }\n", "blocks");
	assert_refused(HEAD "super-dungeons:\n  - { id: d, name: D, map: [5, 5], wings: 7 }\n", "must be a list");

	/* elite gates and serpents */
	assert_refused(HEAD "elite-gates:\n  - { id: e, name: E, health: 0.5 }\n", "health");
	assert_refused(HEAD "elite-gates:\n  - { id: e, name: E, chance: 2000 }\n", "chance");
	assert_refused(HEAD "sea-serpents:\n  - { id: x, name: X, health: 1 }\n", "health");
	assert_refused(HEAD "sea-serpents:\n  - { id: x, name: X, reach: 1 }\n", "reach");

	/* the Firmament: unknown, self and cyclic requirements */
	assert_refused(HEAD "firmament:\n  constellations:\n    - id: c\n      name: C\n      nodes:\n"
	               "        - { id: n, name: N, requires: [ ghost ], effects: [ { kind: gold, amount: 1 } ] }\n",
	               "which is unknown");
	assert_refused(HEAD "firmament:\n  constellations:\n    - id: c\n      name: C\n      nodes:\n"
	               "        - { id: n, name: N, requires: [ n ], effects: [ { kind: gold, amount: 1 } ] }\n",
	               "which is itself");
	assert_refused(HEAD "firmament:\n  constellations:\n    - id: c\n      name: C\n      nodes:\n"
	               "        - { id: a, name: A, requires: [ b ], effects: [ { kind: gold, amount: 1 } ] }\n"
	               "        - { id: b, name: B, requires: [ a ], effects: [ { kind: gold, amount: 1 } ] }\n",
	               "through a cycle");
	assert_refused(HEAD "firmament:\n  constellations:\n    - id: c\n      name: C\n      nodes:\n"
	               "        - { id: a, name: A, cost: 99, effects: [ { kind: gold, amount: 1 } ] }\n", "cost");
	assert_refused(HEAD "firmament:\n  constellations:\n    - id: c\n      name: C\n      nodes:\n"
	               "        - { id: a, name: A, effects: [ { kind: gold, amount: 1 } ] }\n"
	               "        - { id: a, name: B, effects: [ { kind: gold, amount: 1 } ] }\n", "listed twice");

	/* the shared quests' rules */
	assert_refused(HEAD "shared-quests: { goal-factor: 0 }\n", "goal-factor");
	assert_refused(HEAD "shared-quests: 4\n", "must be a mapping");
}

/* a mod's overlay: replace and add entries of every kind */
#define OVERLAY_OK \
	"version: 1\n" \
	"sigil-sets:\n" \
	"  - id: wardens-vigil\n" \
	"    name: The Warden's Vigil, Recut\n" \
	"    pieces:\n" \
	"      - { id: vigil-crown, name: Crown, slot: crown }\n" \
	"      - { id: vigil-band, name: Band, slot: band }\n" \
	"    bonuses:\n" \
	"      - { pieces: 2, effects: [ { kind: armor, amount: 9 } ] }\n" \
	"  - id: moth-veil\n" \
	"    name: The Moth Veil\n" \
	"    pieces:\n" \
	"      - { id: moth-wing, name: Wing, slot: crown }\n" \
	"      - { id: moth-dust, name: Dust, slot: band }\n" \
	"    bonuses:\n" \
	"      - { pieces: 2, effects: [ { kind: spell-cost, amount: 6 } ] }\n" \
	"super-dungeons:\n" \
	"  - id: moth-cellar\n" \
	"    name: The Moth Cellar\n" \
	"    map: [ 120, 210 ]\n" \
	"    reward: { sigil-set: moth-veil, sigil-chance: 1000 }\n" \
	"    wings:\n" \
	"      - { name: The Cellar, keeper: The Moth Queen, keeper-mobile: 3, roster: [ 0, 3 ] }\n" \
	"sea-serpents:\n" \
	"  - id: tide-wyrm\n" \
	"    name: The Tide Wyrm, Grown\n" \
	"    health: 4800\n" \
	"    reward: { sigil-set: moth-veil }\n" \
	"firmament:\n" \
	"  constellations:\n" \
	"    - id: the-lamp\n" \
	"      name: The Lamp Relit\n" \
	"      nodes:\n" \
	"        - { id: lamp-moth, name: The Moth, cost: 2, effects: [ { kind: spell-magnitude, amount: 9 } ] }\n" \
	"    - id: the-moth\n" \
	"      name: The Moth\n" \
	"      nodes:\n" \
	"        - { id: road-inn, name: The Inn Moved, cost: 1, effects: [ { kind: gold, amount: 2 } ] }\n" \
	"        - { id: moth-flight, name: The Flight, cost: 1, requires: [ lamp-moth ], effects: [ { kind: move-speed, amount: 1 } ] }\n" \
	"shared-quests: { claim-cap: 9 }\n"

static void
test_overlay(void)
{
	g_autoptr(GError) error = NULL;
	LfContentCatalogue *base;
	LfContentCatalogue *over;
	LfContentCatalogue *twice;
	const LfSigilSet *set;
	const LfSerpentDef *serpent;
	const LfFirmamentNode *node;
	guint base_supers;
	guint base_nodes;

	base = builtin();
	base_supers = lf_content_catalogue_get_super_dungeon_count(base);
	base_nodes = lf_content_catalogue_get_node_count(base);
	g_assert_cmpuint(lf_content_catalogue_get_document_count(base), ==, 1);

	over = lf_content_catalogue_parse_overlay(base, OVERLAY_OK, -1, &error);
	g_assert_no_error(error);
	g_assert_nonnull(over);
	g_assert_cmpuint(lf_content_catalogue_get_document_count(over), ==, 2);
	/* a set replaced where it stood (its pieces and bonuses with it), a new one after the others */
	set = lf_content_catalogue_get_sigil_set(over, 0);
	g_assert_cmpstr(set->id, ==, "wardens-vigil");
	g_assert_cmpstr(set->name, ==, "The Warden's Vigil, Recut");
	g_assert_cmpuint(set->pieces->len, ==, 2);
	g_assert_null(lf_content_catalogue_find_sigil_piece(over, "vigil-ward", NULL));
	g_assert_cmpuint(lf_content_catalogue_get_sigil_set_count(over), ==, 5);
	g_assert_nonnull(lf_content_catalogue_find_sigil_piece(over, "moth-dust", &set));
	g_assert_cmpstr(set->id, ==, "moth-veil");
	/* a new super dungeon whose reward names the new set; the others untouched */
	g_assert_cmpuint(lf_content_catalogue_get_super_dungeon_count(over), ==, base_supers + 1);
	g_assert_cmpstr(lf_content_catalogue_get_super_dungeon(over, base_supers)->id, ==, "moth-cellar");
	g_assert_nonnull(lf_content_catalogue_find_super_dungeon(over, "drowned-reliquary"));
	/* a serpent replaced in place */
	serpent = lf_content_catalogue_get_serpent(over, 0);
	g_assert_cmpstr(serpent->id, ==, "tide-wyrm");
	g_assert_cmpuint(serpent->health, ==, 4800);
	g_assert_cmpstr(serpent->reward.sigil_set, ==, "moth-veil");
	/* a constellation replaced takes its stars along; a star of another moves */
	g_assert_null(lf_content_catalogue_find_node(over, "lamp-wick"));
	g_assert_null(lf_content_catalogue_find_node(over, "lamp-flame"));
	node = lf_content_catalogue_find_node(over, "lamp-moth");
	g_assert_nonnull(node);
	g_assert_cmpstr(node->constellation, ==, "the-lamp");
	node = lf_content_catalogue_find_node(over, "road-inn");
	g_assert_cmpstr(node->constellation, ==, "the-moth");
	g_assert_cmpstr(node->name, ==, "The Inn Moved");
	g_assert_cmpuint(lf_content_catalogue_get_constellation_count(over), ==, 5);
	/* four lamp stars went, one came; road-inn moved; one star more */
	g_assert_cmpuint(lf_content_catalogue_get_node_count(over), ==, base_nodes - 4 + 1 + 1);
	/* the shared rules: the key named replaced, the others kept */
	g_assert_cmpuint(lf_content_catalogue_get_shared_rules(over)->claim_cap, ==, 9);
	g_assert_cmpuint(lf_content_catalogue_get_shared_rules(over)->goal_factor, ==, 3);
	/* the base never changes */
	g_assert_cmpuint(lf_content_catalogue_get_super_dungeon_count(base), ==, base_supers);
	g_assert_nonnull(lf_content_catalogue_find_node(base, "lamp-wick"));
	g_assert_cmpstr(lf_content_catalogue_find_sigil_set(base, "wardens-vigil")->name, ==, "The Warden's Vigil");

	/* an overlay over an overlay: the documents stack */
	twice = lf_content_catalogue_parse_overlay(over, "version: 1\nshared-quests: { renown: 7 }\n", -1, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_content_catalogue_get_document_count(twice), ==, 3);
	g_assert_cmpuint(lf_content_catalogue_get_shared_rules(twice)->claim_cap, ==, 9);
	g_assert_cmpint(lf_content_catalogue_get_shared_rules(twice)->renown, ==, 7);
	g_assert_nonnull(lf_content_catalogue_find_super_dungeon(twice, "moth-cellar"));
	lf_content_catalogue_unref(twice);
	lf_content_catalogue_unref(over);
}

static void
test_overlay_refusals(void)
{
	static const struct {
		const gchar *yaml;
		const gchar *fragment;
	} cases[] = {
		{ "version: 2\n", "overlay 1: big content catalogue: version 2" },
		{ "version: 1\nsuper-dungeons: 4\n", "must be a list" },
		/* the constellation goes with its stars: blade-tang required blade-point */
		{ "version: 1\nfirmament:\n  constellations:\n    - id: the-blade\n      name: B\n      nodes:\n"
		  "        - { id: blade-edge, name: E, effects: [ { kind: gold, amount: 1 } ] }\n"
		  "    - id: the-hilt\n      name: H\n      nodes:\n"
		  "        - { id: hilt-pommel, name: P, requires: [ blade-tang ], effects: [ { kind: gold, amount: 1 } ] }\n",
		  "which is unknown" },
		/* a set whose reward users stay is replaced without a piece another set has */
		{ "version: 1\nsigil-sets:\n  - id: moth\n    name: M\n    pieces:\n"
		  "      - { id: vigil-crown, name: C, slot: a }\n      - { id: m2, name: T, slot: b }\n"
		  "    bonuses:\n      - { pieces: 2, effects: [ { kind: gold, amount: 5 } ] }\n",
		  "is a piece of another set too" },
		/* twice in one overlay is still an error */
		{ "version: 1\nsea-serpents:\n  - { id: x, name: X }\n  - { id: x, name: Y }\n", "listed twice" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GError) error = NULL;
		LfContentCatalogue *over;

		over = lf_content_catalogue_parse_overlay(builtin(), cases[i].yaml, -1, &error);
		if (over != NULL)
			g_error("overlay %u not refused", i);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		if (strstr(error->message, cases[i].fragment) == NULL)
			g_error("overlay %u refused with \"%s\", wanted \"%s\"", i, error->message, cases[i].fragment);
	}
	/* the built-in catalogue itself passes the piece check */
	g_assert_cmpuint(lf_content_catalogue_get_sigil_set_count(builtin()), ==, 4);
}

static void
test_overlay_files(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	g_autofree gchar *missing = NULL;
	LfContentCatalogue *over;
	const gchar *paths[3];
	const gchar *none[1];

	dir = g_dir_make_tmp("lf-content-overlay-XXXXXX", &error);
	g_assert_no_error(error);
	first = g_build_filename(dir, "first.yaml", NULL);
	second = g_build_filename(dir, "second.yaml", NULL);
	missing = g_build_filename(dir, "missing.yaml", NULL);
	g_assert_true(g_file_set_contents(first, OVERLAY_OK, -1, &error));
	g_assert_true(g_file_set_contents(second, "version: 1\nshared-quests: { claim-cap: 2 }\n", -1, &error));

	/* in order: the second's claim-cap wins over the first's */
	paths[0] = first;
	paths[1] = second;
	paths[2] = NULL;
	over = lf_content_catalogue_parse_overlay_files(builtin(), paths, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_content_catalogue_get_document_count(over), ==, 3);
	g_assert_cmpuint(lf_content_catalogue_get_shared_rules(over)->claim_cap, ==, 2);
	g_assert_nonnull(lf_content_catalogue_find_super_dungeon(over, "moth-cellar"));
	lf_content_catalogue_unref(over);
	/* none: the base itself */
	none[0] = NULL;
	over = lf_content_catalogue_parse_overlay_files(builtin(), none, &error);
	g_assert_true(over == builtin());
	lf_content_catalogue_unref(over);
	/* a missing file names itself */
	paths[1] = missing;
	g_assert_null(lf_content_catalogue_parse_overlay_files(builtin(), paths, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "missing.yaml"));
	g_clear_error(&error);
	/* a broken one too */
	g_assert_true(g_file_set_contents(second, "version: 1\nsea-serpents: [ { id: x } ]\n", -1, NULL));
	paths[1] = second;
	g_assert_null(lf_content_catalogue_parse_overlay_files(builtin(), paths, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "second.yaml"));

	g_unlink(first);
	g_unlink(second);
	g_rmdir(dir);
}

static void
test_describe(void)
{
	LfContentEffect effect;
	g_autofree gchar *text = NULL;

	effect.kind = LF_CONTENT_EFFECT_ATTACK_DAMAGE;
	effect.amount = 5;
	text = lf_content_effect_describe(&effect);
	g_assert_cmpstr(text, ==, "+5% attack damage");
	g_free(text);
	effect.kind = LF_CONTENT_EFFECT_ARMOR;
	effect.amount = 4;
	text = lf_content_effect_describe(&effect);
	g_assert_cmpstr(text, ==, "+4 armour");
}

/* ------------------------------------------------------------------ */
/* The scaling                                                        */

static void
test_scale(void)
{
	LfGroupScale solo;
	LfGroupScale five;
	LfGroupScale ten;
	LfGroupScale raid;
	LfGroupScale zero;
	LfGroupScale huge;
	gdouble gate_health;
	gdouble gate_damage;

	/* a party of one is the gates' rule at that level and nothing more */
	lf_group_scale_compute(1, 7, &solo);
	lf_gates_scale(7, 1, &gate_health, &gate_damage);
	g_assert_cmpfloat_with_epsilon(solo.health, gate_health, 1e-9);
	g_assert_cmpfloat_with_epsilon(solo.damage, gate_damage, 1e-9);
	g_assert_cmpfloat_with_epsilon(solo.foes, 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(solo.loot, 1.0, 1e-9);
	g_assert_cmpuint(solo.party_size, ==, 1);

	/* the party of five: 4 steps in full */
	lf_group_scale_compute(5, 1, &five);
	g_assert_cmpfloat_with_epsilon(five.health, 1.0 + 4 * 0.60, 1e-9);
	g_assert_cmpfloat_with_epsilon(five.damage, 1.0 + 4 * 0.10, 1e-9);
	g_assert_cmpfloat_with_epsilon(five.foes, 1.0 + 4 * 0.35, 1e-9);
	g_assert_cmpfloat_with_epsilon(five.loot, 1.0 + 4 * 0.25, 1e-9);

	/* past the fifth the steps are smaller */
	lf_group_scale_compute(10, 1, &ten);
	g_assert_cmpfloat_with_epsilon(ten.health, 1.0 + 4 * 0.60 + 5 * 0.45, 1e-9);
	g_assert_cmpfloat(ten.health - five.health, <, 5 * 0.60);
	g_assert_cmpfloat(ten.foes, >, five.foes);

	/* monotonic in the party and in the level */
	{
		LfGroupScale previous;
		guint party;

		lf_group_scale_compute(1, 1, &previous);
		for (party = 2; party <= LF_GROUP_SCALE_MAX_PARTY; party++) {
			LfGroupScale now;

			lf_group_scale_compute(party, 1, &now);
			g_assert_cmpfloat(now.health, >, previous.health);
			g_assert_cmpfloat(now.damage, >, previous.damage);
			g_assert_cmpfloat(now.foes, >, previous.foes);
			g_assert_cmpfloat(now.loot, >, previous.loot);
			previous = now;
		}
	}
	lf_group_scale_compute(1, 30, &raid);
	g_assert_cmpfloat(raid.health, >, solo.health);

	/* zero counts as one, a crowd as the cap */
	lf_group_scale_compute(0, 1, &zero);
	g_assert_cmpuint(zero.party_size, ==, 1);
	lf_group_scale_compute(10000, 1, &huge);
	g_assert_cmpuint(huge.party_size, ==, LF_GROUP_SCALE_MAX_PARTY);

	/* the foes of a room */
	g_assert_cmpuint(lf_group_scale_foe_count(10, &solo), ==, 10);
	g_assert_cmpuint(lf_group_scale_foe_count(10, &five), ==, 24);
	g_assert_cmpuint(lf_group_scale_foe_count(0, &five), ==, 0);
	g_assert_cmpuint(lf_group_scale_foe_count(250, &huge), ==, 256);

	/* the tier bonus */
	g_assert_cmpuint(lf_group_scale_tier_bonus(1), ==, 0);
	g_assert_cmpuint(lf_group_scale_tier_bonus(4), ==, 0);
	g_assert_cmpuint(lf_group_scale_tier_bonus(5), ==, 1);
	g_assert_cmpuint(lf_group_scale_tier_bonus(9), ==, 1);
	g_assert_cmpuint(lf_group_scale_tier_bonus(10), ==, 2);
}

/* ------------------------------------------------------------------ */
/* The ledger                                                         */

static void
test_sigils(void)
{
	g_autoptr(LfContentLedger) ledger = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) attuned = NULL;

	ledger = lf_content_ledger_new(builtin());

	/* nothing owned: nothing to attune */
	g_assert_false(lf_content_ledger_attune(ledger, "ember-crown", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* unknown sigils and bad counts */
	g_assert_false(lf_content_ledger_add_sigil(ledger, "no-such", 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_content_ledger_add_sigil(ledger, "ember-crown", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_content_ledger_attune(ledger, "no-such", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* own and attune: the Ember Oath's pieces; two give the first bonus */
	g_assert_true(lf_content_ledger_add_sigil(ledger, "ember-crown", 1, &error));
	g_assert_true(lf_content_ledger_add_sigil(ledger, "ember-brand", 2, &error));
	g_assert_true(lf_content_ledger_add_sigil(ledger, "ember-seal", 1, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_content_ledger_get_sigil_count(ledger, "ember-brand"), ==, 2);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE), ==, 0);
	g_assert_false(lf_content_ledger_has_effects(ledger));
	g_assert_true(lf_content_ledger_attune(ledger, "ember-crown", &error));
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE), ==, 0);
	g_assert_true(lf_content_ledger_attune(ledger, "ember-brand", &error));
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE), ==, 4);
	g_assert_true(lf_content_ledger_has_effects(ledger));

	/* the third piece: the second bonus joins the first */
	g_assert_true(lf_content_ledger_attune(ledger, "ember-seal", &error));
	g_assert_cmpuint(lf_content_ledger_get_set_pieces(ledger, "ember-oath"), ==, 3);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE), ==, 4 + 3);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_TO_HIT), ==, 6);

	/* the same sigil twice is refused; one in the same slot gives way */
	g_assert_false(lf_content_ledger_attune(ledger, "ember-seal", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_content_ledger_add_sigil(ledger, "vigil-crown", 1, &error));
	g_assert_true(lf_content_ledger_attune(ledger, "vigil-crown", &error));
	g_assert_false(lf_content_ledger_is_attuned(ledger, "ember-crown"));
	g_assert_true(lf_content_ledger_is_attuned(ledger, "vigil-crown"));
	g_assert_cmpuint(lf_content_ledger_get_set_pieces(ledger, "ember-oath"), ==, 2);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_TO_HIT), ==, 0);

	/* unattuning takes the bonus back */
	g_assert_true(lf_content_ledger_unattune(ledger, "ember-brand"));
	g_assert_false(lf_content_ledger_unattune(ledger, "ember-brand"));
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE), ==, 0);
	attuned = lf_content_ledger_list_attuned(ledger);
	g_assert_cmpuint(attuned->len, ==, 2);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(attuned, 0), ==, "ember-seal");
	g_assert_cmpstr((const gchar *)g_ptr_array_index(attuned, 1), ==, "vigil-crown");
}

static void
test_sigil_slots(void)
{
	g_autoptr(LfContentLedger) ledger = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar *ids[] = { "vigil-crown", "vigil-mantle", "vigil-band", "vigil-ward", "ember-brand",
	                              "ember-seal", "tide-scale" };
	guint i;

	ledger = lf_content_ledger_new(builtin());
	for (i = 0; i < G_N_ELEMENTS(ids); i++)
		g_assert_true(lf_content_ledger_add_sigil(ledger, ids[i], 1, &error));

	/* six slots: the seventh distinct slot is refused */
	for (i = 0; i < (guint)LF_SIGIL_SLOTS; i++)
		g_assert_true(lf_content_ledger_attune(ledger, ids[i], &error));
	g_assert_no_error(error);
	g_assert_false(lf_content_ledger_attune(ledger, ids[6], &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the full Warden's Vigil: its bonuses add */
	g_assert_cmpuint(lf_content_ledger_get_set_pieces(ledger, "wardens-vigil"), ==, 4);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ARMOR), ==, 4 + 6 + 8);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_SPELL_COST), ==, 5);
	/* out of range kinds are nothing */
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_COUNT), ==, 0);
}

static void
test_sigil_roll(void)
{
	g_autoptr(LfContentLedger) ledger = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) seen = NULL;
	guint i;

	ledger = lf_content_ledger_new(builtin());
	g_assert_null(lf_content_ledger_roll_sigil(ledger, "no-such-set", 1));

	/* a set fills before it repeats: four rolls, four different pieces */
	seen = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < 4; i++) {
		const gchar *id;

		id = lf_content_ledger_roll_sigil(ledger, "ember-oath", (guint64)i * 7919 + 3);
		g_assert_nonnull(id);
		g_assert_false(g_hash_table_contains(seen, id));
		g_hash_table_add(seen, (gpointer)id);
		g_assert_true(lf_content_ledger_add_sigil(ledger, id, 1, &error));
	}
	g_assert_no_error(error);
	/* then the next round starts again, all counts 1 -> a repeat is allowed */
	g_assert_nonnull(lf_content_ledger_roll_sigil(ledger, "ember-oath", 99));
	/* the same ledger and seed roll the same piece */
	g_assert_cmpstr(lf_content_ledger_roll_sigil(ledger, "ember-oath", 5), ==,
	                lf_content_ledger_roll_sigil(ledger, "ember-oath", 5));
}

static void
test_firmament(void)
{
	g_autoptr(LfContentLedger) ledger = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) nodes = NULL;

	ledger = lf_content_ledger_new(builtin());

	/* no points: nothing unlocks; an unknown star is not found */
	g_assert_cmpuint(lf_content_ledger_get_points_free(ledger), ==, 0);
	g_assert_false(lf_content_ledger_unlock_node(ledger, "blade-edge", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_content_ledger_unlock_node(ledger, "no-star", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the Blade: the edge first, the point after it, the tang needs two */
	lf_content_ledger_add_points(ledger, 3);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 3);
	g_assert_false(lf_content_ledger_unlock_node(ledger, "blade-point", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_content_ledger_unlock_node(ledger, "blade-edge", &error));
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE), ==, 2);
	g_assert_cmpuint(lf_content_ledger_get_points_free(ledger), ==, 2);
	g_assert_false(lf_content_ledger_unlock_node(ledger, "blade-edge", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_content_ledger_unlock_node(ledger, "blade-point", &error));
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_TO_HIT), ==, 3);
	/* the fuller costs 2, one point is left */
	g_assert_false(lf_content_ledger_unlock_node(ledger, "blade-fuller", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* a refund only of a star nobody needs */
	g_assert_false(lf_content_ledger_refund_node(ledger, "blade-edge", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_content_ledger_refund_node(ledger, "blade-point", &error));
	g_assert_cmpuint(lf_content_ledger_get_points_free(ledger), ==, 2);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_TO_HIT), ==, 0);
	g_assert_false(lf_content_ledger_refund_node(ledger, "blade-point", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* respec returns every point and leaves the earned ones */
	g_assert_true(lf_content_ledger_unlock_node(ledger, "blade-fuller", &error));
	nodes = lf_content_ledger_list_nodes(ledger);
	g_assert_cmpuint(nodes->len, ==, 2);
	g_assert_cmpuint(lf_content_ledger_respec(ledger), ==, 3);
	g_assert_cmpuint(lf_content_ledger_get_points_free(ledger), ==, 3);
	g_assert_cmpuint(lf_content_ledger_get_points_spent(ledger), ==, 0);
	g_assert_cmpuint(lf_content_ledger_respec(ledger), ==, 0);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE), ==, 0);

	/* points are capped */
	lf_content_ledger_add_points(ledger, 20000);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 10000);
	lf_content_ledger_add_points(ledger, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 10000);
}

static void
test_lockouts_and_clears(void)
{
	g_autoptr(LfContentLedger) ledger = NULL;

	ledger = lf_content_ledger_new(builtin());
	g_assert_cmpuint(lf_content_ledger_get_lockout(ledger, "super:x"), ==, 0);
	g_assert_false(lf_content_ledger_is_locked(ledger, "super:x", 10));
	lf_content_ledger_set_lockout(ledger, "super:x", 100);
	lf_content_ledger_set_lockout(ledger, "super:y", 50);
	g_assert_true(lf_content_ledger_is_locked(ledger, "super:x", 99));
	g_assert_false(lf_content_ledger_is_locked(ledger, "super:x", 100));
	g_assert_cmpuint(lf_content_ledger_prune_lockouts(ledger, 60), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_lockout(ledger, "super:y"), ==, 0);
	g_assert_cmpuint(lf_content_ledger_get_lockout(ledger, "super:x"), ==, 100);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger, "super:x"), ==, 0);
	lf_content_ledger_add_clear(ledger, "super:x");
	lf_content_ledger_add_clear(ledger, "super:x");
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger, "super:x"), ==, 2);

	/* reset forgets all of it */
	lf_content_ledger_reset(ledger);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger, "super:x"), ==, 0);
	g_assert_cmpuint(lf_content_ledger_get_lockout(ledger, "super:x"), ==, 0);
}

/* ------------------------------------------------------------------ */
/* The saved state                                                    */

static LfContentLedger *
make_full_ledger(void)
{
	LfContentLedger *ledger;
	GError *error;

	error = NULL;
	ledger = lf_content_ledger_new(builtin());
	g_assert_true(lf_content_ledger_add_sigil(ledger, "ember-crown", 3, &error));
	g_assert_true(lf_content_ledger_add_sigil(ledger, "vigil-ward", 1, &error));
	g_assert_true(lf_content_ledger_attune(ledger, "ember-crown", &error));
	g_assert_true(lf_content_ledger_attune(ledger, "vigil-ward", &error));
	lf_content_ledger_add_points(ledger, 7);
	g_assert_true(lf_content_ledger_unlock_node(ledger, "road-milestone", &error));
	g_assert_true(lf_content_ledger_unlock_node(ledger, "road-ledger", &error));
	g_assert_true(lf_content_ledger_unlock_node(ledger, "road-inn", &error));
	lf_content_ledger_set_lockout(ledger, "super:drowned-reliquary", 123456);
	lf_content_ledger_add_clear(ledger, "super:drowned-reliquary");
	g_assert_no_error(error);
	return ledger;
}

static void
test_state_round_trip(void)
{
	g_autoptr(LfContentLedger) ledger = NULL;
	g_autoptr(LfContentLedger) other = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GError) error = NULL;

	ledger = make_full_ledger();
	state = lf_content_ledger_save_state(ledger);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	other = lf_content_ledger_new(builtin());
	g_assert_true(lf_content_ledger_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_content_ledger_get_sigil_count(other, "ember-crown"), ==, 3);
	g_assert_true(lf_content_ledger_is_attuned(other, "vigil-ward"));
	g_assert_cmpuint(lf_content_ledger_get_points_earned(other), ==, 7);
	g_assert_cmpuint(lf_content_ledger_get_points_free(other), ==, 7 - 1 - 1 - 2);
	g_assert_true(lf_content_ledger_is_node_unlocked(other, "road-inn"));
	g_assert_cmpuint(lf_content_ledger_get_lockout(other, "super:drowned-reliquary"), ==, 123456);
	g_assert_cmpuint(lf_content_ledger_get_clears(other, "super:drowned-reliquary"), ==, 1);
	g_assert_cmpint(lf_content_ledger_get_effect(other, LF_CONTENT_EFFECT_MOVE_SPEED), ==,
	                lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_MOVE_SPEED));
	/* the same ledger saves the same bytes */
	again = lf_content_ledger_save_state(other);
	g_assert_true(g_variant_equal(state, again));
}

static GVariant *
state_with(
	const gchar *sigils,
	const gchar *attuned,
	guint        earned,
	const gchar *nodes
){
	g_autofree gchar *text = NULL;

	text = g_strdup_printf("{'sigils': <%s>, 'attuned': <%s>, 'earned': <uint32 %u>, 'nodes': <%s>, "
	                       "'lockouts': <@a{st} {}>, 'clears': <@a{su} {}>}", sigils, attuned, earned, nodes);
	return g_variant_ref_sink(g_variant_parse(G_VARIANT_TYPE_VARDICT, text, NULL, NULL, NULL));
}

static void
assert_state_refused(GVariant *state)
{
	g_autoptr(LfContentLedger) ledger = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	g_autoptr(GError) error = NULL;

	g_assert_nonnull(state);
	ledger = make_full_ledger();
	before = lf_content_ledger_save_state(ledger);
	g_assert_false(lf_content_ledger_restore_state(ledger, state, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	/* nothing changed */
	after = lf_content_ledger_save_state(ledger);
	g_assert_true(g_variant_equal(before, after));
	g_variant_unref(state);
}

static void
test_state_refusals(void)
{
	g_autoptr(LfContentLedger) ledger = NULL;
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GError) error = NULL;
	gchar *s;

	/* not a dictionary */
	assert_state_refused(g_variant_ref_sink(g_variant_new_string("nope")));
	/* sections missing */
	assert_state_refused(g_variant_ref_sink(g_variant_parse(G_VARIANT_TYPE_VARDICT, "{'earned': <uint32 1>}",
	                                                        NULL, NULL, NULL)));
	/* a sigil with a zero count, past the limit, an attuned one not owned, two in a slot, too many */
	assert_state_refused(state_with("@a{su} {'ember-crown': uint32 0}", "@as []", 0, "@as []"));
	assert_state_refused(state_with("@a{su} {'ember-crown': uint32 5000}", "@as []", 0, "@as []"));
	assert_state_refused(state_with("@a{su} {'ember-crown': uint32 1}", "['ember-brand']", 0, "@as []"));
	assert_state_refused(state_with("@a{su} {'ember-crown': uint32 1, 'vigil-crown': uint32 1}",
	                                "['ember-crown', 'vigil-crown']", 0, "@as []"));
	s = "['vigil-crown', 'vigil-mantle', 'vigil-band', 'vigil-ward', 'ember-brand', 'ember-seal', 'tide-scale']";
	assert_state_refused(state_with("@a{su} {'vigil-crown': uint32 1, 'vigil-mantle': uint32 1, "
	                                "'vigil-band': uint32 1, 'vigil-ward': uint32 1, 'ember-brand': uint32 1, "
	                                "'ember-seal': uint32 1, 'tide-scale': uint32 1}", s, 0, "@as []"));
	assert_state_refused(state_with("@a{su} {'ember-crown': uint32 1}", "['ember-crown', 'ember-crown']", 0, "@as []"));
	/* a star without its requirement, in the wrong order, past the points */
	assert_state_refused(state_with("@a{su} {}", "@as []", 5, "['blade-point']"));
	assert_state_refused(state_with("@a{su} {}", "@as []", 5, "['blade-point', 'blade-edge']"));
	assert_state_refused(state_with("@a{su} {}", "@as []", 1, "['blade-edge', 'blade-point']"));
	assert_state_refused(state_with("@a{su} {}", "@as []", 20000, "@as []"));
	assert_state_refused(state_with("@a{su} {}", "@as []", 5, "['blade-edge', 'blade-edge']"));

	/* ids the catalogue does not know are kept, costing and doing nothing */
	good = state_with("@a{su} {'gone-sigil': uint32 2}", "['gone-sigil']", 3, "['gone-star']");
	ledger = lf_content_ledger_new(builtin());
	g_assert_true(lf_content_ledger_restore_state(ledger, good, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_content_ledger_get_sigil_count(ledger, "gone-sigil"), ==, 2);
	g_assert_true(lf_content_ledger_is_node_unlocked(ledger, "gone-star"));
	g_assert_cmpuint(lf_content_ledger_get_points_free(ledger), ==, 3);
	g_assert_false(lf_content_ledger_has_effects(ledger));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/content-defs/catalogue/builtin", test_builtin);
	g_test_add_func("/content-defs/catalogue/parse-ok", test_parse_ok);
	g_test_add_func("/content-defs/catalogue/refusals", test_parse_refusals);
	g_test_add_func("/content-defs/catalogue/describe", test_describe);
	g_test_add_func("/content-defs/catalogue/overlay", test_overlay);
	g_test_add_func("/content-defs/catalogue/overlay-refusals", test_overlay_refusals);
	g_test_add_func("/content-defs/catalogue/overlay-files", test_overlay_files);
	g_test_add_func("/content-defs/scale", test_scale);
	g_test_add_func("/content-defs/ledger/sigils", test_sigils);
	g_test_add_func("/content-defs/ledger/sigil-slots", test_sigil_slots);
	g_test_add_func("/content-defs/ledger/sigil-roll", test_sigil_roll);
	g_test_add_func("/content-defs/ledger/firmament", test_firmament);
	g_test_add_func("/content-defs/ledger/lockouts-clears", test_lockouts_and_clears);
	g_test_add_func("/content-defs/ledger/state-round-trip", test_state_round_trip);
	g_test_add_func("/content-defs/ledger/state-refusals", test_state_refusals);

	return g_test_run();
}
