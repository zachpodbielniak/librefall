/*
 * test-foes.c - elite and champion foes, the plain-foe loot cap, the
 * naming rule, Meaner Monsters (M11, U11.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the session cases use the synthetic world
 * (fixtures/lf-test-session.c, fixtures/lf-test-m3.c); every roll uses a
 * seeded LfRandom.  Covered: the promotion odds of 40 000 seeded rolls,
 * the floor and the off switches; the powers drawn; the naming rule's
 * determinism and lists; affix strings and their refusals; Meaner
 * Monsters' rows on a definition and on a spawned monster; promotion in
 * a session (the options, the hook's cancel and rename, health, damage,
 * the look); every champion power on a synthetic session; the extra
 * loot, the boss source and the plain cap; the record's "foe" state, its
 * refusals and a save round trip; the target frame's badge; lf.foes from
 * Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* =========================================================================
 * Rolls
 * ========================================================================= */

static void
test_roll_odds(void)
{
	g_autoptr(LfRandom) random = NULL;
	guint counts[3] = { 0, 0, 0 };
	guint powers[LF_FOE_AFFIX_COUNT] = { 0 };
	guint i;

	/* 40 000 rolls at 50 + 15 per mille: 5 % elites, 1.5 % champions */
	random = lf_random_new(20261017);
	for (i = 0; i < 40000; i++) {
		LfFoeRank rank;
		guint affixes;
		guint a;

		rank = lf_foe_roll_rank(12, 3, 50, 15, random, &affixes);
		counts[rank]++;
		if (rank == LF_FOE_RANK_CHAMPION) {
			/* level 12: two distinct powers */
			g_assert_cmpuint(lf_foe_affixes_count(affixes), ==, 2);
			for (a = 0; a < LF_FOE_AFFIX_COUNT; a++)
				if ((affixes & (1u << a)) != 0)
					powers[a]++;
		} else {
			g_assert_cmpuint(affixes, ==, 0);
		}
	}
	g_test_message("plain %u elite %u champion %u", counts[0], counts[1], counts[2]);
	g_assert_cmpuint(counts[LF_FOE_RANK_ELITE], >, 1750);
	g_assert_cmpuint(counts[LF_FOE_RANK_ELITE], <, 2250);
	g_assert_cmpuint(counts[LF_FOE_RANK_CHAMPION], >, 480);
	g_assert_cmpuint(counts[LF_FOE_RANK_CHAMPION], <, 720);
	/* every power is drawn, none dominates */
	for (i = 0; i < LF_FOE_AFFIX_COUNT; i++) {
		g_assert_cmpuint(powers[i], >, counts[LF_FOE_RANK_CHAMPION] * 2 / LF_FOE_AFFIX_COUNT / 2);
		g_assert_cmpuint(powers[i], <, counts[LF_FOE_RANK_CHAMPION] * 2 / LF_FOE_AFFIX_COUNT * 2);
	}

	/* the same seed, the same sequence */
	{
		g_autoptr(LfRandom) a = NULL;
		g_autoptr(LfRandom) b = NULL;

		a = lf_random_new(77);
		b = lf_random_new(77);
		for (i = 0; i < 500; i++) {
			guint fa;
			guint fb;

			g_assert_cmpint(lf_foe_roll_rank(20, 3, 300, 300, a, &fa), ==,
			                lf_foe_roll_rank(20, 3, 300, 300, b, &fb));
			g_assert_cmpuint(fa, ==, fb);
		}
	}
}

static void
test_roll_floor(void)
{
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	guint affixes;
	guint i;

	random = lf_random_new(5);
	before = lf_random_get_state(random);
	/* below the floor, or both chances off: plain, and no draw made */
	g_assert_cmpint(lf_foe_roll_rank(2, 3, 1000, 1000, random, &affixes), ==, LF_FOE_RANK_PLAIN);
	g_assert_cmpint(lf_foe_roll_rank(30, 3, 0, 0, random, NULL), ==, LF_FOE_RANK_PLAIN);
	after = lf_random_get_state(random);
	g_assert_true(g_variant_equal(before, after));
	g_assert_cmpuint(affixes, ==, 0);

	/* certain: champions first, then elites */
	g_assert_cmpint(lf_foe_roll_rank(3, 3, 1000, 1000, random, NULL), ==, LF_FOE_RANK_CHAMPION);
	g_assert_cmpint(lf_foe_roll_rank(3, 3, 1000, 0, random, NULL), ==, LF_FOE_RANK_ELITE);
	/* out-of-range chances are clamped */
	g_assert_cmpint(lf_foe_roll_rank(3, 3, 5000, -4, random, NULL), ==, LF_FOE_RANK_ELITE);

	/* powers by level */
	g_assert_cmpuint(lf_foe_affixes_for_level(1), ==, 1);
	g_assert_cmpuint(lf_foe_affixes_for_level(9), ==, 1);
	g_assert_cmpuint(lf_foe_affixes_for_level(10), ==, 2);
	g_assert_cmpuint(lf_foe_affixes_for_level(20), ==, 3);
	for (i = 0; i < 200; i++) {
		guint mask;

		mask = lf_foe_roll_affixes(LF_FOE_AFFIX_COUNT + 3, random);
		g_assert_cmpuint(mask, ==, LF_FOE_AFFIX_MASK_ALL);
		mask = lf_foe_roll_affixes(0, random);
		g_assert_cmpuint(lf_foe_affixes_count(mask), ==, 1);
	}
}

/* =========================================================================
 * Names and strings
 * ========================================================================= */

static void
test_names(void)
{
	g_autoptr(GHashTable) seen = NULL;
	g_autofree gchar *plain = NULL;
	guint i;

	plain = lf_foe_make_name(LF_FOE_RANK_PLAIN, 0, FALSE, 1);
	g_assert_cmpstr(plain, ==, "");

	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (i = 0; i < 400; i++) {
		g_autofree gchar *a = NULL;
		g_autofree gchar *b = NULL;
		g_autofree gchar *c = NULL;
		guint32 seed;

		seed = lf_foe_name_seed((guint64)i, 7);
		a = lf_foe_make_name(LF_FOE_RANK_ELITE, 0, i % 2 == 0, seed);
		b = lf_foe_make_name(LF_FOE_RANK_ELITE, 0, i % 2 == 0, seed);
		/* deterministic, and always "Given the Epithet" */
		g_assert_cmpstr(a, ==, b);
		g_assert_nonnull(strstr(a, " the "));
		g_assert_true(g_ascii_isupper(a[0]));
		g_hash_table_add(seen, g_strdup(a));
		/* the same seed for a champion: the power's own epithets */
		c = lf_foe_make_name(LF_FOE_RANK_CHAMPION, 1u << LF_FOE_AFFIX_FIRE_AURA, i % 2 == 0, seed);
		g_assert_nonnull(strstr(c, " the "));
		/* the given name is the same for both ranks */
		g_assert_cmpint(strncmp(c, a, (gsize)(strstr(a, " the ") - a) + 5), ==, 0);
	}
	/* the lists spread: many distinct names over 400 seeds */
	g_assert_cmpuint(g_hash_table_size(seen), >, 150);

	/* the seed is stable and differs by load id and kind */
	g_assert_cmpuint(lf_foe_name_seed(42, 7), ==, lf_foe_name_seed(42, 7));
	g_assert_cmpuint(lf_foe_name_seed(42, 7), !=, lf_foe_name_seed(43, 7));
	g_assert_cmpuint(lf_foe_name_seed(42, 7), !=, lf_foe_name_seed(42, 8));

	/* the fire aura's epithets are fiery */
	{
		static const gchar * const fiery[] = {
			"Burning", "Ashen", "Smouldering", "Flamebearer", "Scorched", "Cinderborn", "Kindled", "Blazing"
		};
		for (i = 0; i < 50; i++) {
			g_autofree gchar *name = NULL;
			const gchar *epithet;
			guint k;
			gboolean found;

			name = lf_foe_make_name(LF_FOE_RANK_CHAMPION,
			                        (1u << LF_FOE_AFFIX_FIRE_AURA) | (1u << LF_FOE_AFFIX_TELEPORTER), FALSE, i);
			epithet = strstr(name, " the ") + 5;
			found = FALSE;
			for (k = 0; k < G_N_ELEMENTS(fiery); k++)
				found = found || g_strcmp0(epithet, fiery[k]) == 0;
			g_assert_true(found);
		}
	}
}

static void
test_affix_strings(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *labels = NULL;
	guint mask;
	gfloat rgb[3];

	text = lf_foe_affixes_to_string((1u << LF_FOE_AFFIX_SWIFT) | (1u << LF_FOE_AFFIX_FIRE_AURA));
	g_assert_cmpstr(text, ==, "swift,fire-aura");
	labels = lf_foe_affixes_describe((1u << LF_FOE_AFFIX_SWIFT) | (1u << LF_FOE_AFFIX_FIRE_AURA));
	g_assert_cmpstr(labels, ==, "Swift, Fire aura");
	g_assert_true(lf_foe_affixes_from_string("teleporter, shielding", &mask, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(mask, ==, (1u << LF_FOE_AFFIX_TELEPORTER) | (1u << LF_FOE_AFFIX_SHIELDING));
	g_assert_true(lf_foe_affixes_from_string("", &mask, &error));
	g_assert_cmpuint(mask, ==, 0);
	g_assert_true(lf_foe_affixes_from_string(NULL, &mask, &error));
	mask = 99;
	g_assert_false(lf_foe_affixes_from_string("swift,lightning", &mask, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpuint(mask, ==, 99);
	g_assert_cmpint(lf_foe_affixes_first(0), ==, -1);
	g_assert_cmpint(lf_foe_affixes_first(1u << LF_FOE_AFFIX_SUMMONER), ==, LF_FOE_AFFIX_SUMMONER);
	g_assert_cmpstr(lf_foe_rank_get_label(LF_FOE_RANK_ELITE), ==, "Elite");
	g_assert_cmpstr(lf_foe_rank_get_label(LF_FOE_RANK_PLAIN), ==, "");
	g_assert_cmpstr(lf_foe_affix_get_label(LF_FOE_AFFIX_FIRE_AURA), ==, "Fire aura");
	lf_foe_affix_get_color(LF_FOE_AFFIX_FIRE_AURA, rgb);
	g_assert_cmpfloat(rgb[0], >, rgb[2]);
	lf_foe_rank_get_color(LF_FOE_RANK_ELITE, rgb);
	g_assert_cmpfloat(rgb[0], ==, 1.0f);
}

/* =========================================================================
 * Meaner Monsters
 * ========================================================================= */

static void
test_meaner_table(void)
{
	LfMobileEnemy definition;

	/* the rat: debuffed in damage, more health and armour */
	memset(&definition, 0, sizeof(definition));
	definition.id = 0;
	definition.level = 1;
	definition.min_health = 2;
	definition.max_health = 6;
	definition.armor_value = 7;
	definition.min_damage = 1;
	definition.max_damage = 3;
	definition.min_damage2 = 77;
	g_assert_true(lf_foe_meaner_monsters_apply(&definition));
	g_assert_cmpint(definition.level, ==, 1);
	g_assert_cmpint(definition.min_health, ==, 15);
	g_assert_cmpint(definition.max_health, ==, 25);
	g_assert_cmpint(definition.armor_value, ==, 8);
	g_assert_cmpint(definition.max_damage, ==, 4);
	/* -1 in the row leaves the field alone */
	g_assert_cmpint(definition.min_damage2, ==, 77);

	/* the grizzly keeps its level (-1), takes three damage pairs */
	memset(&definition, 0, sizeof(definition));
	definition.id = 4;
	definition.level = 4;
	g_assert_true(lf_foe_meaner_monsters_apply(&definition));
	g_assert_cmpint(definition.level, ==, 4);
	g_assert_cmpint(definition.min_damage2, ==, 8);
	g_assert_cmpint(definition.max_damage3, ==, 20);

	/* the id-35 quartet: the last row lands */
	memset(&definition, 0, sizeof(definition));
	definition.id = 35;
	g_assert_true(lf_foe_meaner_monsters_apply(&definition));
	g_assert_cmpint(definition.level, ==, 21);
	g_assert_cmpint(definition.max_health, ==, 130);
	g_assert_cmpint(definition.min_damage, ==, 5);
	g_assert_cmpint(definition.max_damage, ==, 15);

	/* untouched: the other atronachs, humanoids */
	definition.id = 36;
	g_assert_false(lf_foe_meaner_monsters_apply(&definition));
	g_assert_false(lf_foe_meaner_monsters_lists(37));
	g_assert_false(lf_foe_meaner_monsters_lists(128));
	g_assert_true(lf_foe_meaner_monsters_lists(40));

	g_assert_cmpfloat(lf_foe_meaner_monsters_get_scale(9), ==, 1.2f);
	g_assert_cmpfloat(lf_foe_meaner_monsters_get_scale(14), ==, 1.2f);
	g_assert_cmpfloat(lf_foe_meaner_monsters_get_scale(40), ==, 2.5f);
	g_assert_cmpfloat(lf_foe_meaner_monsters_get_scale(0), ==, 1.0f);
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfFoes    *foes;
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
	g_object_set(f->world.config, "debug-seed", 11, "saves-dir", saves, "foes-min-level", 1, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->foes = lf_foes_get_for_session(f->session);
	g_assert_nonnull(f->foes);
	g_assert_true(lf_foes_attach(f->session) == f->foes);
	g_assert_true(lf_foes_get_session(f->foes) == f->session);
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

/* an enemy @distance metres east of the player (on its floor) */
static LfEnemy *
spawn_at(
	Fx    *f,
	gint   mobile_id,
	gfloat distance
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	/* the player entity's feet: what the powers measure from */
	lf_entity_get_position(LF_ENTITY(lf_session_get_player(f->session)), feet);
	feet[0] += distance;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), mobile_id, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	/* exactly where asked: the powers measure from the player */
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	return enemy;
}

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

/* =========================================================================
 * Promotion in a session
 * ========================================================================= */

typedef struct {
	guint  calls;
	gchar *rank;
	gchar *affixes;
	gchar *set_rank;     /* nullable */
	gchar *set_name;     /* nullable */
} PromotedSpy;

static gboolean
on_promoted_spy(
	LfHookEvent *event,
	gpointer     user_data
){
	PromotedSpy *spy;

	spy = (PromotedSpy *)user_data;
	spy->calls++;
	g_free(spy->rank);
	spy->rank = g_strdup(lf_hook_event_get_string(event, "rank"));
	g_free(spy->affixes);
	spy->affixes = g_strdup(lf_hook_event_get_string(event, "affixes"));
	g_assert_true(LF_IS_ENEMY(lf_hook_event_get_subject(event)));
	g_assert_nonnull(lf_hook_event_get_string(event, "kind-name"));
	if (spy->set_rank != NULL)
		lf_hook_event_set_string(event, "rank", spy->set_rank);
	if (spy->set_name != NULL)
		lf_hook_event_set_string(event, "name", spy->set_name);
	return FALSE;
}

static void
test_promotion(
	Fx            *f,
	gconstpointer  data
){
	PromotedSpy spy;
	LfEnemy *enemy;
	LfEnemy *elite;
	LfEnemy *champion;
	g_autofree gchar *kind = NULL;
	g_autofree gchar *badge = NULL;
	gfloat rgb[3];
	gint before_health;
	gint health;
	guint handler;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	handler = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_ENEMY_PROMOTED, "test", on_promoted_spy, &spy,
	                                   NULL, 0);

	/* --- off: Daggerfall's foes --- */
	enemy = spawn_at(f, 0, 8.0f);
	g_assert_cmpint(lf_enemy_get_rank(enemy), ==, LF_FOE_RANK_PLAIN);
	g_assert_cmpfloat(lf_enemy_get_damage_scale(enemy), ==, 1.0);
	g_assert_false(lf_mobile_billboard_get_highlight(lf_enemy_get_billboard(enemy), NULL));
	g_assert_cmpfloat(lf_mobile_billboard_get_scale(lf_enemy_get_billboard(enemy)), ==, 1.0f);
	g_assert_null(lf_foes_describe(enemy));
	g_assert_cmpuint(spy.calls, ==, 0);

	/* --- elites certain --- */
	g_object_set(f->world.config, "foes-elites", TRUE, "foes-elite-chance", 1000, NULL);
	elite = spawn_at(f, 0, 9.0f);
	kind = g_strdup(lf_enemy_get_kind_name(elite));
	g_assert_cmpint(lf_enemy_get_rank(elite), ==, LF_FOE_RANK_ELITE);
	g_assert_cmpuint(spy.calls, ==, 1);
	g_assert_cmpstr(spy.rank, ==, "elite");
	g_assert_cmpstr(spy.affixes, ==, "");
	g_assert_nonnull(strstr(lf_entity_get_name(LF_ENTITY(elite)), " the "));
	g_assert_cmpstr(lf_enemy_get_kind_name(elite), ==, lf_enemy_get_kind_name(enemy));
	g_assert_cmpfloat(lf_enemy_get_damage_scale(elite), ==, 1.5);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(elite)), ==, lf_entity_get_max_health(LF_ENTITY(elite)));
	g_assert_true(lf_mobile_billboard_get_highlight(lf_enemy_get_billboard(elite), rgb));
	g_assert_cmpfloat(rgb[0], ==, 1.0f);
	g_assert_cmpfloat(lf_mobile_billboard_get_scale(lf_enemy_get_billboard(elite)), >, 1.1f);
	badge = lf_foes_describe(elite);
	g_assert_true(g_str_has_prefix(badge, "Elite "));
	g_assert_nonnull(strstr(badge, kind));
	g_assert_cmpuint(lf_foes_count_special(f->foes, LF_FOE_RANK_ELITE), ==, 1);
	g_assert_cmpuint(lf_foes_count_special(f->foes, LF_FOE_RANK_CHAMPION), ==, 0);

	/* the name follows the rule: its seed is the load id and the kind */
	{
		g_autofree gchar *expected = NULL;

		expected = lf_foe_make_name(LF_FOE_RANK_ELITE, 0, FALSE,
		                            lf_foe_name_seed(lf_entity_get_load_id(LF_ENTITY(elite)), 0));
		g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(elite)), ==, expected);
	}

	/* health: three times a plain roll of the same kind (scaled exactly) */
	{
		LfEnemy *plain;

		g_object_set(f->world.config, "foes-elites", FALSE, NULL);
		plain = spawn_at(f, 0, 12.0f);
		lf_entity_set_max_health(LF_ENTITY(plain), 10);
		g_object_set(f->world.config, "foes-elite-health", 4.0, NULL);
		g_assert_true(lf_foes_promote(f->foes, plain, LF_FOE_RANK_ELITE, 0));
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(plain)), ==, 40);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(plain)), ==, 40);
		/* promoted once only */
		g_assert_false(lf_foes_promote(f->foes, plain, LF_FOE_RANK_CHAMPION, 0));
		g_assert_false(lf_foes_promote(f->foes, enemy, LF_FOE_RANK_PLAIN, 0));
	}

	/* the elite's blows: one and a half times */
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	lf_entity_set_health(player(f), lf_entity_get_max_health(player(f)));
	before_health = lf_entity_get_health(player(f));
	lf_entity_damage(player(f), 10, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(elite));
	g_assert_cmpint(before_health - lf_entity_get_health(player(f)), ==, 15);
	before_health = lf_entity_get_health(player(f));
	lf_entity_damage(player(f), 10, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_cmpint(before_health - lf_entity_get_health(player(f)), ==, 10);

	/* --- champions certain: powers, their look --- */
	g_object_set(f->world.config, "foes-champions", TRUE, "foes-champion-chance", 1000, NULL);
	champion = spawn_at(f, 0, 14.0f);
	g_assert_cmpint(lf_enemy_get_rank(champion), ==, LF_FOE_RANK_CHAMPION);
	g_assert_cmpuint(lf_foe_affixes_count(lf_enemy_get_affixes(champion)), ==, 1);
	g_assert_cmpstr(spy.rank, ==, "champion");
	g_assert_cmpfloat(lf_enemy_get_damage_scale(champion), ==, 1.75);
	g_assert_cmpfloat(lf_mobile_billboard_get_scale(lf_enemy_get_billboard(champion)), ==, 1.25f);
	{
		g_autofree gchar *line = NULL;

		line = lf_foes_describe(champion);
		g_assert_true(g_str_has_prefix(line, "Champion "));
		g_assert_nonnull(strchr(line, ':'));
	}

	/* --- the hook: a rename, a cancel --- */
	spy.set_name = g_strdup("Bob the Test");
	enemy = spawn_at(f, 0, 15.0f);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(enemy)), ==, "Bob the Test");
	g_clear_pointer(&spy.set_name, g_free);
	spy.set_rank = g_strdup("plain");
	health = 0;
	enemy = spawn_at(f, 0, 16.0f);
	health = lf_entity_get_max_health(LF_ENTITY(enemy));
	g_assert_cmpint(lf_enemy_get_rank(enemy), ==, LF_FOE_RANK_PLAIN);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(enemy)), ==, lf_enemy_get_kind_name(enemy));
	g_assert_cmpint(health, >, 0);
	g_clear_pointer(&spy.set_rank, g_free);

	/* --- the glow off: no tint, the sprite's own size --- */
	g_object_set(f->world.config, "foes-glow", FALSE, NULL);
	lf_foes_apply_look(f->foes, champion);
	g_assert_false(lf_mobile_billboard_get_highlight(lf_enemy_get_billboard(champion), NULL));
	g_assert_cmpfloat(lf_mobile_billboard_get_scale(lf_enemy_get_billboard(champion)), ==, 1.0f);

	/* --- never the passive, never twice through the roll --- */
	{
		g_autoptr(LfRandom) random = NULL;

		random = lf_random_new(3);
		lf_enemy_set_hostile(enemy, FALSE);
		g_assert_cmpint(lf_foes_roll_rank(f->foes, enemy, random, NULL), ==, LF_FOE_RANK_PLAIN);
		g_assert_cmpint(lf_foes_roll_rank(f->foes, champion, random, NULL), ==, LF_FOE_RANK_PLAIN);
	}

	lf_hook_bus_disconnect(f->world.hooks, handler);
	g_free(spy.rank);
	g_free(spy.affixes);
}

static void
test_meaner_session(
	Fx            *f,
	gconstpointer  data
){
	LfEnemy *rat;
	LfEnemy *plain;
	guint i;

	(void)data;
	plain = spawn_at(f, 0, 8.0f);
	g_assert_false(lf_enemy_is_meaner(plain));

	g_object_set(f->world.config, "foes-meaner-monsters", TRUE, NULL);
	rat = spawn_at(f, 0, 9.0f);
	g_assert_true(lf_enemy_is_meaner(rat));
	g_assert_cmpint(lf_enemy_get_definition(rat)->min_health, ==, 15);
	g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(rat)), >=, 15);
	g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(rat)), <=, 25);
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(rat)), ==, 1);
	for (i = 0; i < LF_BODY_PART_COUNT; i++)
		g_assert_cmpint(lf_entity_get_armor_value(LF_ENTITY(rat), (LfBodyPart)i), ==, 40);
	g_assert_cmpint(lf_enemy_get_definition(rat)->max_damage, ==, 4);
	/* once per enemy */
	{
		g_autoptr(LfRandom) random = NULL;

		random = lf_random_new(1);
		g_assert_false(lf_enemy_apply_meaner_monsters(rat, random));
	}

	/* the werewolf stands larger */
	{
		LfEnemy *wolf;

		wolf = spawn_at(f, 9, 10.0f);
		g_assert_true(lf_enemy_is_meaner(wolf));
		g_assert_cmpint(lf_entity_get_level(LF_ENTITY(wolf)), ==, 8);
		g_assert_cmpfloat_with_epsilon(lf_mobile_billboard_get_scale(lf_enemy_get_billboard(wolf)), 1.2f, 1e-4);
	}
}

/* =========================================================================
 * The champions' powers
 * ========================================================================= */

typedef struct {
	guint counts[LF_FOE_AFFIX_COUNT];
} PowerSpy;

static void
on_power(
	LfFoes  *foes,
	LfEnemy *enemy,
	gint     affix,
	gpointer user_data
){
	PowerSpy *spy;

	(void)foes;
	(void)enemy;
	spy = (PowerSpy *)user_data;
	g_assert_cmpint(affix, >=, 0);
	g_assert_cmpint(affix, <, LF_FOE_AFFIX_COUNT);
	spy->counts[affix]++;
}

/* @seconds of updates in steps of 0.1 */
static void
run_for(
	Fx      *f,
	gdouble  seconds
){
	gint steps;
	gint i;

	steps = (gint)round(seconds * 10.0);
	for (i = 0; i < steps; i++)
		lf_foes_update(f->foes, 0.1);
}

static LfEnemy *
champion_with(
	Fx         *f,
	LfFoeAffix  affix,
	gfloat      distance
){
	LfEnemy *enemy;

	enemy = spawn_at(f, 0, distance);
	g_assert_true(lf_foes_promote(f->foes, enemy, LF_FOE_RANK_CHAMPION, 1u << affix));
	g_assert_cmpuint(lf_enemy_get_affixes(enemy), ==, 1u << affix);
	return enemy;
}

static void
test_power_swift(
	Fx            *f,
	gconstpointer  data
){
	LfEnemy *enemy;
	gint speed;

	(void)data;
	enemy = spawn_at(f, 0, 6.0f);
	speed = lf_entity_get_permanent_attribute(LF_ENTITY(enemy), LF_ATTRIBUTE_SPEED);
	g_assert_true(lf_foes_promote(f->foes, enemy, LF_FOE_RANK_CHAMPION, 1u << LF_FOE_AFFIX_SWIFT));
	g_assert_cmpint(lf_entity_get_permanent_attribute(LF_ENTITY(enemy), LF_ATTRIBUTE_SPEED), ==,
	                MIN(100, speed + LF_FOES_SWIFT_SPEED));
	g_assert_true(lf_enemy_has_affix(enemy, LF_FOE_AFFIX_SWIFT));
	g_assert_false(lf_enemy_has_affix(enemy, LF_FOE_AFFIX_SUMMONER));
}

static void
test_power_shielding(
	Fx            *f,
	gconstpointer  data
){
	PowerSpy spy;
	LfEnemy *enemy;
	LfEnemy *far;
	gfloat rgb[3];
	gint before;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	g_signal_connect(f->foes, "power", G_CALLBACK(on_power), &spy);
	enemy = champion_with(f, LF_FOE_AFFIX_SHIELDING, 5.0f);
	far = champion_with(f, LF_FOE_AFFIX_SHIELDING, 40.0f);
	lf_entity_set_max_health(LF_ENTITY(enemy), 1000);
	lf_entity_set_health(LF_ENTITY(enemy), 1000);
	g_assert_false(lf_foes_is_shield_up(f->foes, enemy));

	/* the fight starts: the ward rises (blue), a quarter of a hit lands */
	run_for(f, 0.1);
	g_assert_true(lf_foes_is_shield_up(f->foes, enemy));
	g_assert_false(lf_foes_is_shield_up(f->foes, far));
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_SHIELDING], ==, 1);
	/* G9: the ward shimmers as it rises */
	if (lf_combat_feel_get_for_session(f->session) != NULL)
		g_assert_cmpuint(lf_combat_feel_get_spray_particles(lf_combat_feel_get_for_session(f->session),
		                                                    LF_IMPACT_KIND_WARD), >, 0);
	g_assert_true(lf_mobile_billboard_get_highlight(lf_enemy_get_billboard(enemy), rgb));
	g_assert_cmpfloat(rgb[2], ==, 1.0f);
	before = lf_entity_get_health(LF_ENTITY(enemy));
	lf_entity_damage(LF_ENTITY(enemy), 100, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_cmpint(before - lf_entity_get_health(LF_ENTITY(enemy)), ==, 25);

	/* four seconds on, it falls: full hits */
	run_for(f, 4.5);
	g_assert_false(lf_foes_is_shield_up(f->foes, enemy));
	before = lf_entity_get_health(LF_ENTITY(enemy));
	lf_entity_damage(LF_ENTITY(enemy), 100, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_cmpint(before - lf_entity_get_health(LF_ENTITY(enemy)), ==, 100);

	/* twelve seconds into the fight it rises again */
	run_for(f, 7.6);
	g_assert_true(lf_foes_is_shield_up(f->foes, enemy));
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_SHIELDING], ==, 2);

	/* the player walks away: the ward drops */
	lf_entity_set_position(LF_ENTITY(enemy), (const gfloat[3]){ 500.0f, 0.0f, 500.0f });
	run_for(f, 0.1);
	g_assert_false(lf_foes_is_shield_up(f->foes, enemy));
}

static void
test_power_fire_aura(
	Fx            *f,
	gconstpointer  data
){
	PowerSpy spy;
	LfEnemy *enemy;
	gint before;
	gint burn;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	g_signal_connect(f->foes, "power", G_CALLBACK(on_power), &spy);
	enemy = champion_with(f, LF_FOE_AFFIX_FIRE_AURA, 2.0f);
	/* the burn: 1 + level / 3, times the champion's damage scale */
	burn = (gint)round((gdouble)(1 + lf_entity_get_level(LF_ENTITY(enemy)) / 3) * 1.75);
	lf_entity_set_max_health(player(f), 500);
	lf_entity_set_health(player(f), 500);
	before = lf_entity_get_health(player(f));
	run_for(f, 0.5);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, before);
	run_for(f, 0.6);
	g_assert_cmpint(before - lf_entity_get_health(player(f)), ==, burn);
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_FIRE_AURA], ==, 1);
	/* G9: embers rose with the burn (the combat feel's flame spray) */
	if (lf_combat_feel_get_for_session(f->session) != NULL)
		g_assert_cmpuint(lf_combat_feel_get_spray_particles(lf_combat_feel_get_for_session(f->session),
		                                                    LF_IMPACT_KIND_FLAME), >, 0);
	run_for(f, 3.0);
	g_assert_cmpint(before - lf_entity_get_health(player(f)), ==, burn * 4);

	/* out of its reach: no burn */
	lf_entity_set_position(LF_ENTITY(enemy), (const gfloat[3]){ 500.0f, 0.0f, 500.0f });
	before = lf_entity_get_health(player(f));
	run_for(f, 3.0);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, before);
}

static void
test_power_summoner(
	Fx            *f,
	gconstpointer  data
){
	PowerSpy spy;
	LfEnemy *enemy;
	LfEntityManager *entities;
	LfEnemy *minion;
	guint count;
	guint i;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	g_signal_connect(f->foes, "power", G_CALLBACK(on_power), &spy);
	enemy = champion_with(f, LF_FOE_AFFIX_SUMMONER, 6.0f);
	/* elites certain from now on: a summon is never one */
	g_object_set(f->world.config, "foes-elites", TRUE, "foes-elite-chance", 1000, NULL);
	entities = lf_session_get_entities(f->session);
	count = lf_entity_manager_get_count(entities);

	/* the first a third of the way into a fight, then one every ten s */
	run_for(f, 3.0);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, enemy), ==, 0);
	run_for(f, 0.5);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, enemy), ==, 1);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, count + 1);
	run_for(f, 10.0);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, enemy), ==, 2);
	/* two at a time */
	run_for(f, 25.0);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, enemy), ==, LF_FOES_SUMMON_MAX);
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_SUMMONER], ==, 2);

	/* the minions: plain (elites were certain), hostile, the summoner's */
	minion = NULL;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && lf_enemy_get_summoner(LF_ENEMY(entity)) != 0) {
			minion = LF_ENEMY(entity);
			g_assert_cmpuint(lf_enemy_get_summoner(minion), ==, lf_entity_get_load_id(LF_ENTITY(enemy)));
			g_assert_cmpint(lf_enemy_get_rank(minion), ==, LF_FOE_RANK_PLAIN);
			g_assert_true(lf_enemy_is_hostile(minion));
		}
	}
	g_assert_nonnull(minion);

	/* a slain minion leaves nothing, and another comes */
	lf_entity_die(LF_ENTITY(minion), player(f));
	g_assert_nonnull(lf_enemy_get_corpse(minion));
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(lf_enemy_get_corpse(minion))), ==, 0);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, enemy), ==, 1);
	run_for(f, 10.0);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, enemy), ==, 2);

	/* out of the fight: no summons */
	lf_entity_set_position(LF_ENTITY(enemy), (const gfloat[3]){ 500.0f, 0.0f, 500.0f });
	count = lf_entity_manager_get_count(entities);
	run_for(f, 30.0);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, count);
}

/* a flat ground at the player's feet, with a hole (no ground) round x = +hole */
typedef struct {
	gfloat floor_y;
	gfloat hole_x;       /* ground is missing from here east, NAN: none */
} FlatGround;

static gboolean
flat_ground(
	gfloat    x,
	gfloat    z,
	gfloat   *height,
	gpointer  user_data
){
	FlatGround *ground;

	(void)z;
	ground = (FlatGround *)user_data;
	if (!isnan(ground->hole_x) && x >= ground->hole_x)
		return FALSE;
	*height = ground->floor_y;
	return TRUE;
}

/* the blink's ground probe: it lands on the ground, drawn in towards the
 * player short of a drop, and does not happen where the player stands
 * with ground nowhere near */
static void
test_power_teleporter_ground(
	Fx            *f,
	gconstpointer  data
){
	static FlatGround ground;
	PowerSpy spy;
	LfEnemy *enemy;
	LfCollisionWorld *collision;
	gfloat feet[3];
	gfloat at[3];

	(void)data;
	memset(&spy, 0, sizeof(spy));
	g_signal_connect(f->foes, "power", G_CALLBACK(on_power), &spy);
	collision = lf_entity_manager_get_collision_world(lf_session_get_entities(f->session));
	g_assert_nonnull(collision);
	lf_entity_get_position(player(f), feet);
	ground.floor_y = feet[1] - 0.5f;
	ground.hole_x = feet[0] + 1.2f;
	lf_collision_world_set_terrain_func(collision, flat_ground, &ground, NULL);

	/* ground to 1.2 m east of the player, a drop beyond: the blink lands on
	 * the near side, on the ground's height */
	enemy = champion_with(f, LF_FOE_AFFIX_TELEPORTER, 12.0f);
	run_for(f, 6.1);
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_TELEPORTER], ==, 1);
	lf_entity_get_position(LF_ENTITY(enemy), at);
	g_assert_cmpfloat(at[0] - feet[0], <, 1.2f);
	g_assert_cmpfloat_with_epsilon(at[1], ground.floor_y, 0.01);

	/* no ground at all round the player (a hole from its own feet): no blink */
	lf_entity_set_position(LF_ENTITY(enemy), (const gfloat[3]){ feet[0] + 12.0f, feet[1], feet[2] });
	ground.hole_x = feet[0] - 100.0f;
	run_for(f, 6.5);
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_TELEPORTER], ==, 1);
	lf_entity_get_position(LF_ENTITY(enemy), at);
	g_assert_cmpfloat(at[0] - feet[0], >, 10.0f);

	/* the ground comes back: the blink was retried a second at a time,
	 * not a whole cycle later */
	ground.hole_x = feet[0] + 1.2f;
	run_for(f, LF_FOES_TELEPORT_RETRY_SECONDS + 0.1);
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_TELEPORTER], ==, 2);
	lf_entity_get_position(LF_ENTITY(enemy), at);
	g_assert_cmpfloat(at[0] - feet[0], <, 1.2f);
	lf_collision_world_set_terrain_func(collision, NULL, NULL, NULL);
}

static void
test_power_teleporter(
	Fx            *f,
	gconstpointer  data
){
	PowerSpy spy;
	LfEnemy *enemy;
	gfloat distance;
	gfloat a[3];
	gfloat b[3];

	(void)data;
	memset(&spy, 0, sizeof(spy));
	g_signal_connect(f->foes, "power", G_CALLBACK(on_power), &spy);
	/* ground everywhere, at the player's feet (the synthetic world has a
	 * floor patch only) */
	{
		static FlatGround everywhere;
		gfloat feet0[3];

		lf_entity_get_position(player(f), feet0);
		everywhere.floor_y = feet0[1];
		everywhere.hole_x = NAN;
		lf_collision_world_set_terrain_func(lf_entity_manager_get_collision_world(lf_session_get_entities(f->session)),
		                                    flat_ground, &everywhere, NULL);
	}
	enemy = champion_with(f, LF_FOE_AFFIX_TELEPORTER, 12.0f);
	run_for(f, 5.5);
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_TELEPORTER], ==, 0);
	run_for(f, 0.6);
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_TELEPORTER], ==, 1);
	lf_entity_get_position(LF_ENTITY(enemy), a);
	lf_entity_get_position(player(f), b);
	distance = sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
	g_assert_cmpfloat(distance, <=, LF_FOES_TELEPORT_LANDING + 0.01f);
	g_assert_cmpfloat(distance, >=, 0.4f);
	/* close already: no blink */
	run_for(f, 6.5);
	g_assert_cmpuint(spy.counts[LF_FOE_AFFIX_TELEPORTER], ==, 1);
}

/* =========================================================================
 * Loot: the extra drop, the boss source, the plain cap
 * ========================================================================= */

typedef struct {
	guint  rolls;
	guint  boss;
	gchar *force;      /* the tier every roll is pushed to, nullable */
} TierSpy;

static gboolean
on_tier_spy(
	LfHookEvent *event,
	gpointer     user_data
){
	TierSpy *spy;

	spy = (TierSpy *)user_data;
	spy->rolls++;
	if (g_strcmp0(lf_hook_event_get_string(event, "source"), "boss") == 0)
		spy->boss++;
	if (spy->force != NULL)
		lf_hook_event_set_string(event, "tier", spy->force);
	return FALSE;
}

/* the most tiered piece on a slain foe's body */
static LfItemTier
best_tier(LfEnemy *enemy)
{
	LfItemCollection *items;
	LfItemTier best;
	guint i;

	items = lf_container_get_items(lf_enemy_get_corpse(enemy));
	best = LF_ITEM_TIER_NONE;
	for (i = 0; i < lf_item_collection_get_count(items); i++)
		best = MAX(best, lf_item_get_tier(lf_item_collection_get_item(items, i)));
	return best;
}

static guint
pieces_on(LfEnemy *enemy)
{
	return lf_item_collection_get_count(lf_container_get_items(lf_enemy_get_corpse(enemy)));
}

static void
test_loot(
	Fx            *f,
	gconstpointer  data
){
	TierSpy spy;
	LfEnemy *plain;
	LfEnemy *elite;
	LfEnemy *champion;
	guint handler;
	guint plain_pieces;
	guint i;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	g_object_set(f->world.config, "loot-tiers", TRUE, "loot-creature-themes", FALSE, NULL);
	handler = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_LOOT_TIER, "test", on_tier_spy, &spy, NULL, 0);
	g_assert_cmpint(lf_foes_get_plain_loot_cap(f->foes), ==, LF_ITEM_TIER_NONE);

	/* --- no cap: a plain body takes what the roll says --- */
	spy.force = g_strdup("epic");
	plain_pieces = 0;
	for (i = 0; i < 6; i++) {
		plain = spawn_at(f, 128 + (gint)(i % 3), 8.0f);
		lf_entity_die(LF_ENTITY(plain), player(f));
		plain_pieces += pieces_on(plain);
		if (best_tier(plain) != LF_ITEM_TIER_NONE)
			g_assert_cmpint(best_tier(plain), ==, LF_ITEM_TIER_EPIC);
	}
	g_assert_cmpuint(spy.boss, ==, 0);

	/* --- the cap: never above uncommon on a plain body --- */
	g_object_set(f->world.config, "foes-plain-loot-cap", LF_ITEM_TIER_UNCOMMON, NULL);
	g_assert_cmpint(lf_foes_get_plain_loot_cap(f->foes), ==, LF_ITEM_TIER_UNCOMMON);
	spy.rolls = 0;
	for (i = 0; i < 6; i++) {
		plain = spawn_at(f, 128 + (gint)(i % 3), 8.0f);
		lf_entity_die(LF_ENTITY(plain), player(f));
		g_assert_cmpint(best_tier(plain), <=, LF_ITEM_TIER_UNCOMMON);
	}
	g_assert_cmpuint(spy.rolls, >, 0);

	/* --- an elite: uncapped, rolled as a boss, more on its body --- */
	spy.rolls = 0;
	spy.boss = 0;
	elite = spawn_at(f, 128, 8.0f);
	g_assert_true(lf_foes_promote(f->foes, elite, LF_FOE_RANK_ELITE, 0));
	lf_entity_die(LF_ENTITY(elite), player(f));
	g_assert_cmpuint(spy.rolls, >, 0);
	g_assert_cmpuint(spy.boss, ==, spy.rolls);
	g_assert_cmpint(best_tier(elite), ==, LF_ITEM_TIER_EPIC);
	g_assert_cmpuint(pieces_on(elite), >=, 2);
	g_assert_cmpint(lf_item_collection_count_gold(lf_container_get_items(lf_enemy_get_corpse(elite))), >=,
	                20 * lf_entity_get_level(LF_ENTITY(elite)));
	g_assert_cmpstr(lf_container_get_name(lf_enemy_get_corpse(elite)), ==, lf_entity_get_name(LF_ENTITY(elite)));

	/* --- a champion: two extra pieces --- */
	champion = spawn_at(f, 129, 8.0f);
	g_assert_true(lf_foes_promote(f->foes, champion, LF_FOE_RANK_CHAMPION, 1u << LF_FOE_AFFIX_SWIFT));
	lf_entity_die(LF_ENTITY(champion), player(f));
	g_assert_cmpuint(pieces_on(champion), >=, 3);
	g_assert_cmpint(lf_item_collection_count_gold(lf_container_get_items(lf_enemy_get_corpse(champion))), >=,
	                40 * lf_entity_get_level(LF_ENTITY(champion)));

	/* --- with the creature themes: a beast elite's extra pieces still
	 * roll (the beast theme rolls no tiers on a plain body) --- */
	g_object_set(f->world.config, "loot-creature-themes", TRUE, NULL);
	spy.rolls = 0;
	spy.boss = 0;
	elite = spawn_at(f, 0, 8.0f);
	g_assert_true(lf_foes_promote(f->foes, elite, LF_FOE_RANK_ELITE, 0));
	lf_entity_die(LF_ENTITY(elite), player(f));
	g_assert_cmpuint(spy.rolls, >, 0);
	g_assert_cmpuint(spy.boss, ==, spy.rolls);
	g_assert_cmpint(best_tier(elite), ==, LF_ITEM_TIER_EPIC);

	lf_hook_bus_disconnect(f->world.hooks, handler);
	g_free(spy.force);
	(void)plain_pieces;
}

/* =========================================================================
 * Saving
 * ========================================================================= */

static void
test_record(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfEnemy) copy = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	LfEnemy *champion;
	LfEnemyCatalog *catalog;

	(void)data;
	g_object_set(f->world.config, "foes-meaner-monsters", TRUE, NULL);
	champion = spawn_at(f, 9, 6.0f);
	g_assert_true(lf_foes_promote(f->foes, champion, LF_FOE_RANK_CHAMPION,
	                              (1u << LF_FOE_AFFIX_SHIELDING) | (1u << LF_FOE_AFFIX_TELEPORTER)));
	lf_enemy_set_summoner(champion, 77);
	state = lf_entity_save_state(LF_ENTITY(champion));
	{
		g_autoptr(GVariant) foe = NULL;
		const gchar *rank;

		foe = g_variant_lookup_value(state, "foe", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(foe);
		g_assert_true(g_variant_lookup(foe, "rank", "&s", &rank));
		g_assert_cmpstr(rank, ==, "champion");
	}

	/* a fresh werewolf of the catalog takes the record back */
	catalog = lf_session_get_enemies(f->session);
	random = lf_random_new(1);
	copy = lf_enemy_new(catalog, 9, LF_MOBILE_GENDER_UNSPECIFIED, 1, random, &error);
	g_assert_no_error(error);
	g_assert_false(lf_enemy_is_meaner(copy));
	g_assert_true(lf_entity_restore_state(LF_ENTITY(copy), state, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_enemy_get_rank(copy), ==, LF_FOE_RANK_CHAMPION);
	g_assert_cmpuint(lf_enemy_get_affixes(copy), ==, lf_enemy_get_affixes(champion));
	g_assert_cmpfloat(lf_enemy_get_damage_scale(copy), ==, 1.75);
	g_assert_true(lf_enemy_is_meaner(copy));
	g_assert_cmpint(lf_enemy_get_definition(copy)->max_damage3, ==, 30);
	g_assert_cmpuint(lf_enemy_get_summoner(copy), ==, 77);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(copy)), ==, lf_entity_get_name(LF_ENTITY(champion)));
	g_assert_cmpstr(lf_enemy_get_kind_name(copy), ==, lf_enemy_get_kind_name(champion));
	g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(copy)), ==, lf_entity_get_max_health(LF_ENTITY(champion)));

	/* refusals: a bad rank, a bad power, a bad scale, "foe" not a dictionary */
	{
		static const gchar * const bad[] = {
			"{'rank': <'boss'>}",
			"{'rank': <'champion'>, 'affixes': <['swift', 'lightning']>}",
			"{'rank': <'elite'>, 'damage-scale': <-2.0>}",
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(bad) + 1; i++) {
			g_autoptr(GVariant) broken = NULL;
			g_autoptr(LfEnemy) other = NULL;
			g_autoptr(GError) local = NULL;
			GVariantDict dict;
			GVariant *foe;

			foe = i < G_N_ELEMENTS(bad) ? g_variant_parse(G_VARIANT_TYPE_VARDICT, bad[i], NULL, NULL, &local)
			                            : g_variant_ref_sink(g_variant_new_string("champion"));
			g_assert_no_error(local);
			g_variant_dict_init(&dict, state);
			g_variant_dict_insert_value(&dict, "foe", foe);
			broken = g_variant_ref_sink(g_variant_dict_end(&dict));
			g_variant_unref(foe);
			other = lf_enemy_new(catalog, 9, LF_MOBILE_GENDER_UNSPECIFIED, 1, random, &local);
			g_assert_false(lf_entity_restore_state(LF_ENTITY(other), broken, NULL, &local));
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}

	/* a record without "foe" (before M11): a plain foe */
	{
		g_autoptr(GVariant) old = NULL;
		g_autoptr(LfEnemy) other = NULL;
		GVariantDict dict;

		g_variant_dict_init(&dict, state);
		g_variant_dict_remove(&dict, "foe");
		old = g_variant_ref_sink(g_variant_dict_end(&dict));
		other = lf_enemy_new(catalog, 9, LF_MOBILE_GENDER_UNSPECIFIED, 1, random, &error);
		g_assert_true(lf_entity_restore_state(LF_ENTITY(other), old, NULL, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_enemy_get_rank(other), ==, LF_FOE_RANK_PLAIN);
		g_assert_false(lf_enemy_is_meaner(other));
	}
}

static void
test_save_round_trip(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	LfSaveGame *save;
	LfEnemy *champion;
	LfEntity *found;
	gfloat rgb[3];
	guint64 id;
	gint health;

	(void)data;
	champion = spawn_at(f, 0, 6.0f);
	g_assert_true(lf_foes_promote(f->foes, champion, LF_FOE_RANK_CHAMPION, 1u << LF_FOE_AFFIX_FIRE_AURA));
	lf_entity_set_health(LF_ENTITY(champion), lf_entity_get_max_health(LF_ENTITY(champion)) - 3);
	id = lf_entity_get_load_id(LF_ENTITY(champion));
	name = g_strdup(lf_entity_get_name(LF_ENTITY(champion)));
	health = lf_entity_get_health(LF_ENTITY(champion));
	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "foes", LF_SAVE_KIND_MANUAL, "Champion", &error));
	g_assert_no_error(error);
	/* 3 since the foe records (U11.2), 4 since the item layout 3 (M21), 5 since the clocks (G9),
	 * 6 since the streamed enemies (pack gaps) */
	g_assert_cmpuint(lf_save_game_get_section_version(save, "entities"), ==, 6);

	/* elites certain now: the restored champion stays what it was */
	g_object_set(f->world.config, "foes-elites", TRUE, "foes-elite-chance", 1000, NULL);
	g_assert_true(lf_save_game_load(save, "foes", &error));
	g_assert_no_error(error);
	found = lf_entity_manager_find(lf_session_get_entities(f->session), id);
	g_assert_nonnull(found);
	g_assert_true(LF_IS_ENEMY(found));
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(found)), ==, LF_FOE_RANK_CHAMPION);
	g_assert_true(lf_enemy_has_affix(LF_ENEMY(found), LF_FOE_AFFIX_FIRE_AURA));
	g_assert_cmpstr(lf_entity_get_name(found), ==, name);
	g_assert_cmpint(lf_entity_get_health(found), ==, health);
	g_assert_cmpfloat(lf_enemy_get_damage_scale(LF_ENEMY(found)), ==, 1.75);
	/* its look came back with it */
	g_assert_true(lf_mobile_billboard_get_highlight(lf_enemy_get_billboard(LF_ENEMY(found)), rgb));
	g_assert_cmpfloat(lf_mobile_billboard_get_scale(lf_enemy_get_billboard(LF_ENEMY(found))), ==, 1.25f);
}

/* =========================================================================
 * G9: saved power clocks, shared aggro, Elite Dungeons, Meaner on a switch
 * ========================================================================= */

/* a champion's power clocks survive a save and a load: the summoner,
 * nine seconds into its cycle, calls its minion a second later instead of
 * starting the ten seconds again */
static void
test_clocks_saved(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	LfEnemy *found;
	LfSaveGame *save;
	guint64 id;

	(void)data;
	enemy = champion_with(f, LF_FOE_AFFIX_SUMMONER, 6.0f);
	id = lf_entity_get_load_id(LF_ENTITY(enemy));
	run_for(f, 3.0);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, enemy), ==, 0);
	g_assert_true(lf_enemy_get_powers_started(enemy));
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_power_clock(enemy, LF_ENEMY_CLOCK_SUMMON), 20.0 / 3.0 + 3.0, 1e-6);

	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "clocks", LF_SAVE_KIND_MANUAL, "Clocks", &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_load(save, "clocks", &error));
	g_assert_no_error(error);
	found = LF_ENEMY(lf_entity_manager_find(lf_session_get_entities(f->session), id));
	g_assert_nonnull(found);
	g_assert_true(lf_enemy_get_powers_started(found));
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_power_clock(found, LF_ENEMY_CLOCK_SUMMON), 20.0 / 3.0 + 3.0, 1e-6);
	/* not ten seconds later: a half second after the load */
	run_for(f, 0.2);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, found), ==, 0);
	run_for(f, 0.6);
	g_assert_cmpuint(lf_foes_count_summons(f->foes, found), ==, 1);

	/* a plain foe carries no clocks; out of range slots read zero */
	g_assert_false(lf_enemy_get_powers_started(spawn_at(f, 0, 30.0f)));
	g_assert_cmpfloat(lf_enemy_get_power_clock(found, LF_ENEMY_CLOCK_COUNT), ==, 0.0);
	lf_enemy_set_power_clock(found, 99, 5.0);
	lf_enemy_set_power_clock(found, LF_ENEMY_CLOCK_AURA, -1.0);
	g_assert_cmpfloat(lf_enemy_get_power_clock(found, LF_ENEMY_CLOCK_AURA), >=, 0.0);
}

/* the state with the foe's "clocks" replaced by @clocks */
static GVariant *
state_with_clocks(
	LfEnemy       *enemy,
	const gdouble *clocks,
	gsize          n
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) foe_value = NULL;
	GVariantDict dict;
	GVariantDict foe;

	state = lf_entity_save_state(LF_ENTITY(enemy));
	g_variant_dict_init(&dict, state);
	foe_value = g_variant_dict_lookup_value(&dict, "foe", G_VARIANT_TYPE_VARDICT);
	g_variant_dict_init(&foe, foe_value);
	g_variant_dict_insert_value(&foe, "clocks", g_variant_new_fixed_array(G_VARIANT_TYPE_DOUBLE, clocks, n,
	                                                                      sizeof(gdouble)));
	g_variant_dict_insert_value(&dict, "foe", g_variant_dict_end(&foe));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* a bad clock list is refused whole */
static void
test_clocks_refused(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) few_state = NULL;
	g_autoptr(GVariant) bad_state = NULL;
	LfEnemy *enemy;
	gdouble few[2] = { 1.0, 2.0 };
	gdouble bad[LF_ENEMY_CLOCK_COUNT] = { 1.0, 0.0, 0.0, -4.0, 0.0, 0.0 };

	(void)data;
	enemy = champion_with(f, LF_FOE_AFFIX_FIRE_AURA, 6.0f);
	few_state = state_with_clocks(enemy, few, 2);
	bad_state = state_with_clocks(enemy, bad, LF_ENEMY_CLOCK_COUNT);
	g_assert_false(lf_entity_restore_state(LF_ENTITY(enemy), few_state,
	                                       lf_session_get_item_templates(f->session), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_entity_restore_state(LF_ENTITY(enemy), bad_state,
	                                       lf_session_get_item_templates(f->session), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_false(lf_enemy_get_powers_started(enemy));
}

/* striking a minion wakes its summoner and the rest of the band, and a
 * blow on the champion wakes the minions */
static void
test_shared_aggro(
	Fx            *f,
	gconstpointer  data
){
	LfEnemy *champion;
	LfEnemy *minion;
	LfEnemy *sibling;
	LfEnemy *stranger;
	guint64 id;

	(void)data;
	champion = champion_with(f, LF_FOE_AFFIX_SUMMONER, 30.0f);
	id = lf_entity_get_load_id(LF_ENTITY(champion));
	minion = spawn_at(f, 0, 31.0f);
	sibling = spawn_at(f, 0, 32.0f);
	stranger = spawn_at(f, 0, 33.0f);
	lf_enemy_set_summoner(minion, id);
	lf_enemy_set_summoner(sibling, id);
	lf_enemy_set_hostile(champion, FALSE);
	lf_enemy_set_hostile(sibling, FALSE);
	lf_enemy_set_hostile(stranger, FALSE);
	lf_entity_set_max_health(LF_ENTITY(minion), 500);
	lf_entity_set_health(LF_ENTITY(minion), 500);
	lf_entity_set_max_health(LF_ENTITY(champion), 500);
	lf_entity_set_health(LF_ENTITY(champion), 500);

	lf_entity_damage(LF_ENTITY(minion), 3, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_true(lf_enemy_is_hostile(champion));
	g_assert_true(lf_enemy_is_hostile(sibling));
	g_assert_false(lf_enemy_is_hostile(stranger));
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(champion)) == player(f));
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(sibling)) == player(f));

	/* the other way: the champion struck, a quiet minion turns */
	lf_enemy_set_hostile(minion, FALSE);
	lf_enemy_ai_set_target(lf_enemy_get_ai(minion), NULL);
	lf_entity_damage(LF_ENTITY(champion), 3, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_true(lf_enemy_is_hostile(minion));
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(minion)) == player(f));
}

/* Elite Dungeons: a stable, seeded, chance-weighted draw */
static void
test_elite_dungeons(
	Fx            *f,
	gconstpointer  data
){
	gint marked;
	gint x;
	gint y;

	(void)data;
	g_object_set(f->world.config, "foes-elite-dungeon-chance", 0, NULL);
	for (x = 0; x < 30; x++)
		g_assert_false(lf_foes_is_elite_dungeon(f->foes, x, 7));
	g_object_set(f->world.config, "foes-elite-dungeon-chance", 1000, NULL);
	for (x = 0; x < 30; x++)
		g_assert_true(lf_foes_is_elite_dungeon(f->foes, x, 7));
	g_object_set(f->world.config, "foes-elite-dungeon-chance", 100, NULL);
	marked = 0;
	for (x = 0; x < 100; x++)
		for (y = 0; y < 20; y++) {
			gboolean once;

			once = lf_foes_is_elite_dungeon(f->foes, x, y);
			g_assert_true(once == lf_foes_is_elite_dungeon(f->foes, x, y));
			marked += once ? 1 : 0;
		}
	/* about a tenth of 2000 dungeons */
	g_assert_cmpint(marked, >, 120);
	g_assert_cmpint(marked, <, 300);

	/* outside a dungeon the option changes nothing: no elite spawns at 0 */
	g_object_set(f->world.config, "foes-elite-dungeons", TRUE, "foes-elite-dungeon-chance", 1000, NULL);
	g_assert_cmpint(lf_enemy_get_rank(spawn_at(f, 0, 9.0f)), ==, LF_FOE_RANK_PLAIN);
}

/* Meaner Monsters switched on mid-game reaches the monsters standing */
static void
test_meaner_switch(
	Fx            *f,
	gconstpointer  data
){
	LfEnemy *rat;
	LfEnemy *elite;

	(void)data;
	rat = spawn_at(f, 0, 9.0f);
	elite = spawn_at(f, 0, 12.0f);
	g_assert_true(lf_foes_promote(f->foes, elite, LF_FOE_RANK_ELITE, 0));
	g_assert_false(lf_enemy_is_meaner(rat));
	g_object_set(f->world.config, "foes-meaner-monsters", TRUE, NULL);
	g_assert_true(lf_enemy_is_meaner(rat));
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(rat)), ==, 1);
	/* a special foe keeps what it was promoted to */
	g_assert_false(lf_enemy_is_meaner(elite));
}

/* =========================================================================
 * The target frame's badge
 * ========================================================================= */

static void
test_target_badge(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfUiFrame *badge;
	LfUiFrame *name;
	LfEnemy *elite;
	LfEnemy *plain;
	guint i;

	(void)data;
	g_object_set(f->world.config, "ui-modern-hud", TRUE, "debug-god-mode", TRUE, NULL);
	ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);

	elite = spawn_at(f, 0, 10.0f);
	g_assert_true(lf_foes_promote(f->foes, elite, LF_FOE_RANK_ELITE, 0));
	lf_entity_damage(LF_ENTITY(elite), 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	for (i = 0; i < 2; i++) {
		lf_ui_manager_update(ui, 1.0 / 60.0);
		lf_ui_manager_layout(ui, 320, 200);
	}
	name = lf_ui_manager_get_frame(ui, "HudTargetFrameName");
	badge = lf_ui_manager_get_frame(ui, "HudTargetFrameBadge");
	g_assert_nonnull(badge);
	g_assert_true(lf_ui_frame_is_visible(lf_ui_manager_get_frame(ui, "HudTargetFrame")));
	g_assert_nonnull(strstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(name)), " the "));
	g_assert_true(lf_ui_frame_is_visible(badge));
	g_assert_true(g_str_has_prefix(lf_ui_font_string_get_text(LF_UI_FONT_STRING(badge)), "Elite "));

	/* a plain foe hit next: no badge */
	plain = spawn_at(f, 0, 11.0f);
	lf_entity_damage(LF_ENTITY(plain), 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	for (i = 0; i < 2; i++) {
		lf_ui_manager_update(ui, 1.0 / 60.0);
		lf_ui_manager_layout(ui, 320, 200);
	}
	g_assert_true(lf_target_frame_get_target(lf_hud_get_target_frame(lf_hud_get_for_session(f->session))) ==
	              LF_ENTITY(plain));
	g_assert_false(lf_ui_frame_is_visible(badge));
}

/* =========================================================================
 * lf.foes from Lua
 * ========================================================================= */

static void
test_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *id = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	LfEnemy *enemy;
	static const gchar source[] =
		"local id = foe_id\n"
		"assert(lf.foes.rank(id) == 'plain')\n"
		"assert(lf.foes.badge(id) == nil)\n"
		"assert(lf.foes.affixes(id) == '')\n"
		"assert(lf.foes.count() == 0)\n"
		"assert(lf.foes.loot_cap() == 'none')\n"
		"assert(not pcall(lf.foes.promote, id, 'plain'))\n"
		"assert(not pcall(lf.foes.promote, id, 'champion', 'lightning'))\n"
		"assert(lf.foes.promote(id, 'champion', 'summoner,swift'))\n"
		"assert(lf.foes.rank(id) == 'champion')\n"
		"assert(lf.foes.affixes(id) == 'swift,summoner')\n"
		"assert(string.find(lf.foes.badge(id), 'Champion ', 1, true) == 1)\n"
		"assert(string.find(lf.foes.badge(id), 'Swift, Summoner', 1, true))\n"
		"assert(lf.foes.count('champion') == 1)\n"
		"assert(lf.foes.count('elite') == 0)\n"
		"assert(lf.foes.damage_scale(id) == 1.75)\n"
		"assert(not lf.foes.meaner(id))\n"
		"assert(not lf.foes.shield_up(id))\n"
		"assert(lf.foes.summons(id) == 0)\n"
		"assert(lf.foes.kind_name(id) ~= lf.entity.name(id))\n"
		"assert(string.find(lf.entity.name(id), ' the ', 1, true))\n"
		"assert(lf.foes.make_name('elite', '', false, 5) == lf.foes.make_name('elite', '', false, 5))\n"
		"assert(lf.foes.make_name('plain', '', false, 5) == '')\n"
		"assert(not pcall(lf.foes.make_name, 'boss', '', false, 5))\n"
		"assert(not pcall(lf.foes.rank, '424242'))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	enemy = spawn_at(f, 0, 7.0f);
	id = g_strdup_printf("%" G_GUINT64_FORMAT, lf_entity_get_load_id(LF_ENTITY(enemy)));
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "foes.lua", NULL);
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("foe_id = '%s'\n%s", id, source);
		g_assert_true(g_file_set_contents(path, text, -1, &error));
	}
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/foes/roll/odds", test_roll_odds);
	g_test_add_func("/foes/roll/floor", test_roll_floor);
	g_test_add_func("/foes/names", test_names);
	g_test_add_func("/foes/affix-strings", test_affix_strings);
	g_test_add_func("/foes/meaner/table", test_meaner_table);

#define ADD(path, func) g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)
	ADD("/foes/session/promotion", test_promotion);
	ADD("/foes/session/meaner", test_meaner_session);
	ADD("/foes/power/swift", test_power_swift);
	ADD("/foes/power/shielding", test_power_shielding);
	ADD("/foes/power/fire-aura", test_power_fire_aura);
	ADD("/foes/power/summoner", test_power_summoner);
	ADD("/foes/power/teleporter", test_power_teleporter);
	ADD("/foes/power/teleporter-ground", test_power_teleporter_ground);
	ADD("/foes/loot", test_loot);
	ADD("/foes/save/record", test_record);
	ADD("/foes/save/round-trip", test_save_round_trip);
	ADD("/foes/power/clocks-saved", test_clocks_saved);
	ADD("/foes/power/clocks-refused", test_clocks_refused);
	ADD("/foes/power/shared-aggro", test_shared_aggro);
	ADD("/foes/elite-dungeons", test_elite_dungeons);
	ADD("/foes/meaner-switch", test_meaner_switch);
	ADD("/foes/target-badge", test_target_badge);
	ADD("/foes/script", test_script);
#undef ADD

	return g_test_run();
}
