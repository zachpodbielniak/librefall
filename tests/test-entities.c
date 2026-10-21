/*
 * test-entities.c - entities, enemies, billboards, AI and spawning (M3, U3.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the enemy catalog is built from synthetic tables in the
 * shapes of data/tables/enemies.yaml and encounters.yaml, dungeons come
 * from the session fixture's ARENA2 with the RDB spawn fixture as every
 * dungeon block, AI runs in hand-built collision rooms.  Checks that
 * depend on other M3 units (random streams, formulas, built-in tables)
 * assert their real behaviour (the units are integrated).
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"

/* ------------------------------------------------------------------ */
/* Synthetic tables                                                     */

#define ID_RAT       (0)
#define ID_IMP       (1)
#define ID_FISH      (11)
#define ID_SCORPION  (20)
#define ID_MAGE      (128)

static void
put_int(
	GVariantDict *d,
	const gchar  *key,
	gint64        value
){
	g_variant_dict_insert_value(d, key, g_variant_new_int64(value));
}

static void
put_str(
	GVariantDict *d,
	const gchar  *key,
	const gchar  *value
){
	g_variant_dict_insert_value(d, key, g_variant_new_string(value));
}

static void
put_bool(
	GVariantDict *d,
	const gchar  *key,
	gboolean      value
){
	g_variant_dict_insert_value(d, key, g_variant_new_boolean(value));
}

/* a YAML-style sequence of integers: av of x */
static GVariant *
int_seq(
	const gint *values,
	guint       n
){
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
	for (i = 0; i < n; i++)
		g_variant_builder_add(&builder, "v", g_variant_new_int64(values[i]));
	return g_variant_builder_end(&builder);
}

static void
put_ints(
	GVariantDict *d,
	const gchar  *key,
	const gint   *values,
	guint         n
){
	g_variant_dict_insert_value(d, key, int_seq(values, n));
}

/* the common keys of a row */
static void
row_base(
	GVariantDict *d,
	gint          id,
	const gchar  *behaviour,
	const gchar  *affinity,
	gint          texture,
	const gchar  *team
){
	static const gint corpse[2] = { 401, 1 };

	g_variant_dict_init(d, NULL);
	put_int(d, "id", id);
	put_str(d, "behaviour", behaviour);
	put_str(d, "affinity", affinity);
	put_int(d, "male-texture", texture);
	put_ints(d, "corpse-texture", corpse, 2);
	put_str(d, "team", team);
}

/*
 * enemies_data:
 * Five enemies in the enemies.yaml shape: a rat (idle, hit frame in the
 * middle), an imp (flying, no idle), a slaughterfish (aquatic), a giant
 * scorpion (mirrored sprites) and a mage (humanoid, two attack lists).
 * @extra is appended as one more row when not NULL.
 */
static GVariant *
enemies_data(GVariant *extra)
{
	static const gint rat_frames[7] = { 0, 1, 2, -1, 3, 4, 5 };
	static const gint imp_frames[6] = { 0, 1, 2, -1, 3, 1 };
	static const gint mage_frames[4] = { 0, 1, -1, 3 };
	static const gint mage_frames2[3] = { -1, 2, 1 };
	static const gint spell[4] = { 0, 1, 2, 3 };
	GVariantBuilder rows;
	GVariantDict d;
	GVariantDict data;

	g_variant_builder_init(&rows, G_VARIANT_TYPE("av"));

	row_base(&d, ID_RAT, "general", "animal", 255, "vermin");
	put_bool(&d, "has-idle", TRUE);
	put_int(&d, "bark-sound", 116);
	put_int(&d, "attack-sound", 117);
	put_int(&d, "min-damage", 1);
	put_int(&d, "max-damage", 4);
	put_int(&d, "min-health", 9);
	put_int(&d, "max-health", 16);
	put_int(&d, "level", 1);
	put_int(&d, "armor-value", 6);
	put_int(&d, "min-metal-to-hit", -1);
	put_ints(&d, "attack-frames", rat_frames, 7);
	g_variant_builder_add(&rows, "v", g_variant_dict_end(&d));

	row_base(&d, ID_IMP, "flying", "darkness", 256, "magic");
	put_int(&d, "min-health", 11);
	put_int(&d, "max-health", 18);
	put_int(&d, "level", 2);
	put_str(&d, "loot-table-key", "D");
	put_ints(&d, "attack-frames", imp_frames, 6);
	put_ints(&d, "spell-frames", spell, 4);
	g_variant_builder_add(&rows, "v", g_variant_dict_end(&d));

	row_base(&d, ID_FISH, "aquatic", "water", 266, "aquatic");
	put_int(&d, "min-health", 5);
	put_int(&d, "max-health", 5);
	put_ints(&d, "attack-frames", rat_frames, 7);
	g_variant_builder_add(&rows, "v", g_variant_dict_end(&d));

	row_base(&d, ID_SCORPION, "general", "animal", 275, "scorpions");
	put_int(&d, "min-health", 20);
	put_int(&d, "max-health", 30);
	put_ints(&d, "attack-frames", rat_frames, 7);
	g_variant_builder_add(&rows, "v", g_variant_dict_end(&d));

	row_base(&d, ID_MAGE, "general", "human", 486, "knights-and-mages");
	put_int(&d, "female-texture", 485);
	put_bool(&d, "has-idle", TRUE);
	put_bool(&d, "has-ranged-attack1", TRUE);
	put_bool(&d, "casts-magic", TRUE);
	put_bool(&d, "has-spell-animation", TRUE);
	put_int(&d, "chance-for-attack2", 50);
	put_ints(&d, "attack-frames", mage_frames, 4);
	put_ints(&d, "attack-frames2", mage_frames2, 3);
	put_ints(&d, "spell-frames", spell, 4);
	g_variant_builder_add(&rows, "v", g_variant_dict_end(&d));

	if (extra != NULL)
		g_variant_builder_add(&rows, "v", extra);

	g_variant_dict_init(&data, NULL);
	g_variant_dict_insert_value(&data, "enemies", g_variant_builder_end(&rows));
	return g_variant_ref_sink(g_variant_dict_end(&data));
}

/*
 * encounters_data:
 * 20 lists: list 0 (crypt) and every other dungeon type rats only,
 * list 1 mages only, list 19 (water) slaughterfish.
 */
static GVariant *
encounters_data(void)
{
	static const gint rats[6] = { ID_RAT, ID_RAT, ID_RAT, ID_RAT, ID_RAT, ID_RAT };
	static const gint mages[1] = { ID_MAGE };
	static const gint fish[1] = { ID_FISH };
	GVariantBuilder tables;
	GVariantDict data;
	guint i;

	g_variant_builder_init(&tables, G_VARIANT_TYPE("av"));
	for (i = 0; i < 20; i++) {
		if (i == 1)
			g_variant_builder_add(&tables, "v", int_seq(mages, 1));
		else if (i == 19)
			g_variant_builder_add(&tables, "v", int_seq(fish, 1));
		else
			g_variant_builder_add(&tables, "v", int_seq(rats, 6));
	}
	g_variant_dict_init(&data, NULL);
	g_variant_dict_insert_value(&data, "tables", g_variant_builder_end(&tables));
	put_int(&data, "underwater-table", 19);
	return g_variant_ref_sink(g_variant_dict_end(&data));
}

/* classes: class 0 (mobile 128) is a named career with skills */
static GPtrArray *
make_classes(void)
{
	GPtrArray *classes;
	LfCareer *career;

	classes = g_ptr_array_new_with_free_func((GDestroyNotify)lf_career_unref);
	career = lf_career_new();
	career->name = g_strdup("Mage");
	career->hit_points_per_level = 6;
	career->attributes[LF_ATTRIBUTE_INTELLIGENCE] = 70;
	career->primary_skills[0] = LF_SKILL_DESTRUCTION;
	g_ptr_array_add(classes, career);
	g_ptr_array_add(classes, NULL);
	return classes;
}

static LfEnemyCatalog *
make_catalog(void)
{
	g_autoptr(GVariant) enemies = NULL;
	g_autoptr(GVariant) encounters = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	g_autoptr(GError) error = NULL;
	LfEnemyCatalog *catalog;

	enemies = enemies_data(NULL);
	encounters = encounters_data();
	classes = make_classes();
	catalog = lf_enemy_catalog_new_from_data(enemies, encounters, NULL, classes, &error);
	g_assert_no_error(error);
	g_assert_nonnull(catalog);
	return catalog;
}

/* whether the gameplay random stream has landed (U3.2) */
static gboolean
random_works(void)
{
	g_autoptr(LfRandom) random = NULL;
	gint first;
	guint i;

	random = lf_random_new(5);
	first = lf_random_range(random, 0, 1000000);
	for (i = 0; i < 8; i++) {
		if (lf_random_range(random, 0, 1000000) != first)
			return TRUE;
	}
	return FALSE;
}

/* a hook recorder: "nick" per event plus the last event kept */
typedef struct {
	GPtrArray   *nicks;
	LfHookEvent *last;
	gint64       halve;   /* damage: when 1 the handler halves the amount */
} HookLog;

static gboolean
record_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	HookLog *log;

	log = (HookLog *)user_data;
	g_ptr_array_add(log->nicks, g_strdup(lf_enum_to_nick(LF_TYPE_HOOK_POINT,
	                                                     (gint)lf_hook_event_get_point(event))));
	g_clear_object(&log->last);
	log->last = (LfHookEvent *)g_object_ref(event);
	if (lf_hook_event_get_point(event) == LF_HOOK_DAMAGE && log->halve == 1)
		lf_hook_event_set_int(event, "amount", lf_hook_event_get_int(event, "amount", 0) / 2);
	return FALSE;
}

static guint
count_nick(
	HookLog     *log,
	const gchar *nick
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < log->nicks->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(log->nicks, i), nick) == 0)
			count++;
	}
	return count;
}

static void
hook_log_init(
	HookLog   *log,
	LfHookBus *hooks
){
	static const LfHookPoint points[] = {
		LF_HOOK_ENTITY_SPAWNED, LF_HOOK_ENTITY_DIED, LF_HOOK_DAMAGE, LF_HOOK_LEVEL_UP
	};
	guint i;

	memset(log, 0, sizeof(*log));
	log->nicks = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < G_N_ELEMENTS(points); i++)
		lf_hook_bus_connect(hooks, points[i], record_hook, log, NULL, 0);
}

static void
hook_log_clear(HookLog *log)
{
	g_ptr_array_unref(log->nicks);
	g_clear_object(&log->last);
}

/* ------------------------------------------------------------------ */
/* Catalog                                                              */

static void
test_catalog_build(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	const LfMobileEnemy *rat;
	const LfMobileEnemy *mage;
	const LfMobileEnemy *imp;
	const gint *ids;
	guint count;

	catalog = make_catalog();
	g_assert_cmpuint(lf_enemy_catalog_get_count(catalog), ==, 5);
	ids = lf_enemy_catalog_get_ids(catalog, &count);
	g_assert_cmpuint(count, ==, 5);
	g_assert_cmpint(ids[0], ==, ID_RAT);
	g_assert_cmpint(ids[1], ==, ID_IMP);
	g_assert_cmpint(ids[4], ==, ID_MAGE);

	/* every field of the rat row, defaults for the rest */
	rat = lf_enemy_catalog_lookup(catalog, ID_RAT);
	g_assert_nonnull(rat);
	g_assert_cmpint(rat->behaviour, ==, LF_MOBILE_BEHAVIOUR_GENERAL);
	g_assert_cmpint(rat->affinity, ==, LF_MOBILE_AFFINITY_ANIMAL);
	g_assert_cmpint(rat->team, ==, LF_MOBILE_TEAM_VERMIN);
	g_assert_cmpint(rat->male_texture, ==, 255);
	g_assert_cmpint(rat->female_texture, ==, 255);
	g_assert_cmpint(rat->corpse_texture_archive, ==, 401);
	g_assert_cmpint(rat->corpse_texture_record, ==, 1);
	g_assert_true(rat->has_idle);
	g_assert_cmpint(rat->min_damage, ==, 1);
	g_assert_cmpint(rat->max_damage, ==, 4);
	g_assert_cmpint(rat->min_health, ==, 9);
	g_assert_cmpint(rat->max_health, ==, 16);
	g_assert_cmpint(rat->armor_value, ==, 6);
	g_assert_cmpint(rat->bark_sound, ==, 116);
	g_assert_cmpint(rat->move_sound, ==, -1);
	g_assert_cmpint(rat->min_metal_to_hit, ==, -1);
	g_assert_cmpstr(rat->loot_table_key, ==, "");
	g_assert_cmpuint(rat->n_attack_frames[0], ==, 7);
	g_assert_cmpint(rat->attack_frames[3], ==, LF_MOBILE_ENEMY_HIT_FRAME);
	g_assert_cmpuint(rat->n_attack_frames[1], ==, 0);
	g_assert_false(rat->has_ranged_combat);

	imp = lf_enemy_catalog_lookup(catalog, ID_IMP);
	g_assert_cmpint(imp->behaviour, ==, LF_MOBILE_BEHAVIOUR_FLYING);
	g_assert_cmpstr(imp->loot_table_key, ==, "D");
	g_assert_cmpuint(imp->n_spell_frames, ==, 4);

	/* the second attack list sits at its slot; a casting archer-less
	 * mage has no bow (DFU hasBowAttack) */
	mage = lf_enemy_catalog_lookup(catalog, ID_MAGE);
	g_assert_cmpuint(mage->n_attack_frames[1], ==, 3);
	g_assert_cmpint(mage->attack_frames[LF_MOBILE_ENEMY_MAX_FRAMES], ==, LF_MOBILE_ENEMY_HIT_FRAME);
	g_assert_cmpint(mage->attack_chances[1], ==, 50);
	g_assert_true(mage->casts_spells);
	g_assert_false(mage->has_ranged_combat);
	g_assert_null(lf_enemy_catalog_lookup(catalog, 7));

	/* careers: humanoids from the classes, monsters without MONSTER.BSA none */
	g_assert_nonnull(lf_enemy_catalog_get_career(catalog, ID_MAGE));
	g_assert_cmpstr(lf_enemy_catalog_get_name(catalog, ID_MAGE), ==, "Mage");
	g_assert_null(lf_enemy_catalog_get_career(catalog, ID_RAT));
	g_assert_null(lf_enemy_catalog_get_name(catalog, ID_RAT));
	g_assert_null(lf_enemy_catalog_get_career(catalog, 129));
	g_assert_null(lf_enemy_catalog_get_career(catalog, 7));

	/* the boxed copy is deep */
	{
		g_autoptr(LfMobileEnemy) copy = NULL;

		copy = lf_mobile_enemy_copy(imp);
		g_assert_cmpstr(copy->loot_table_key, ==, "D");
		g_assert_true(copy->loot_table_key != imp->loot_table_key);
	}
}

/* one malformed variant of the tables; asserts INVALID_DATA */
static void
expect_invalid(
	GVariant    *enemies,
	GVariant    *encounters,
	const gchar *what
){
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(GError) error = NULL;

	catalog = lf_enemy_catalog_new_from_data(enemies, encounters, NULL, NULL, &error);
	if (catalog != NULL)
		g_error("%s was accepted", what);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_catalog_invalid(void)
{
	static const gint bad_frames[2] = { 0, 99 };
	static const gint long_frames[17] = { 0 };
	static const gint unknown_ids[1] = { 77 };
	g_autoptr(GVariant) not_dict = NULL;
	g_autoptr(GVariant) no_list = NULL;
	GVariantDict d;
	GVariantBuilder tables;
	GVariantDict enc;

	/* --- data shapes --- */
	not_dict = g_variant_ref_sink(g_variant_new_int64(3));
	expect_invalid(not_dict, NULL, "a non-mapping");
	g_variant_dict_init(&d, NULL);
	put_int(&d, "enemies", 3);
	no_list = g_variant_ref_sink(g_variant_dict_end(&d));
	expect_invalid(no_list, NULL, "a non-list");

	/* --- rows --- */
	g_variant_dict_init(&d, NULL);
	put_str(&d, "behaviour", "general");
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "a row without id");
	}
	row_base(&d, ID_RAT, "general", "animal", 1, "vermin");
	put_ints(&d, "attack-frames", bad_frames, 1);
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "a duplicate id");
	}
	row_base(&d, 50, "walking", "animal", 1, "vermin");
	put_ints(&d, "attack-frames", bad_frames, 1);
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "an unknown behaviour");
	}
	row_base(&d, 50, "general", "animal", 1, "vermin");
	put_ints(&d, "attack-frames", bad_frames, 2);
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "frame 99");
	}
	row_base(&d, 50, "general", "animal", 1, "vermin");
	put_ints(&d, "attack-frames", long_frames, 17);
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "17 frames");
	}
	row_base(&d, 50, "general", "animal", 1, "vermin");
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "no attack frames");
	}
	row_base(&d, 50, "general", "animal", 1, "vermin");
	put_ints(&d, "attack-frames", bad_frames, 1);
	put_int(&d, "min-health", 9);
	put_int(&d, "max-health", 2);
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "min-health above max-health");
	}
	row_base(&d, 50, "general", "animal", 1, "vermin");
	put_ints(&d, "attack-frames", bad_frames, 1);
	put_str(&d, "loot-table-key", "Z");
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "loot table Z");
	}
	row_base(&d, 50, "general", "animal", 1, "vermin");
	put_ints(&d, "attack-frames", bad_frames, 1);
	put_str(&d, "level", "high");
	{
		g_autoptr(GVariant) e = enemies_data(g_variant_dict_end(&d));
		expect_invalid(e, NULL, "a string level");
	}

	/* --- encounters naming unknown ids, or a bad water index --- */
	g_variant_builder_init(&tables, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&tables, "v", int_seq(unknown_ids, 1));
	g_variant_dict_init(&enc, NULL);
	g_variant_dict_insert_value(&enc, "tables", g_variant_builder_end(&tables));
	{
		g_autoptr(GVariant) e = enemies_data(NULL);
		g_autoptr(GVariant) t = g_variant_ref_sink(g_variant_dict_end(&enc));

		expect_invalid(e, t, "an unknown encounter id");
	}
	g_variant_builder_init(&tables, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&tables, "v", int_seq(bad_frames, 1));
	g_variant_dict_init(&enc, NULL);
	g_variant_dict_insert_value(&enc, "tables", g_variant_builder_end(&tables));
	put_int(&enc, "underwater-table", 4);
	{
		g_autoptr(GVariant) e = enemies_data(NULL);
		g_autoptr(GVariant) t = g_variant_ref_sink(g_variant_dict_end(&enc));

		expect_invalid(e, t, "a water table out of range");
	}

	/* --- tables without "enemies": not found --- */
	{
		g_autoptr(LfTables) tables_object = lf_tables_new();
		g_autoptr(LfEnemyCatalog) catalog = NULL;
		g_autoptr(GError) error = NULL;

		catalog = lf_enemy_catalog_new(tables_object, NULL, NULL, &error);
		g_assert_null(catalog);
		g_assert_true(g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND) ||
		              g_error_matches(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED));
	}
}

static void
test_catalog_random_encounter(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfRandom) random = NULL;
	guint i;

	catalog = make_catalog();
	random = lf_random_new(11);
	for (i = 0; i < 50; i++) {
		g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(catalog, 0, (gint)(i % 25) + 1,
		                                                       FALSE, random), ==, ID_RAT);
		g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(catalog, 1, 1, FALSE, random),
		                ==, ID_MAGE);
		g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(catalog, 5, 30, TRUE, random),
		                ==, ID_FISH);
	}
	g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(catalog, 20, 1, FALSE, random), ==, -1);
	g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(catalog, -1, 1, FALSE, random), ==, -1);
	g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(catalog, 255, 1, FALSE, random), ==, -1);

	/* without encounter lists nothing is picked */
	{
		g_autoptr(GVariant) enemies = enemies_data(NULL);
		g_autoptr(LfEnemyCatalog) bare = NULL;

		bare = lf_enemy_catalog_new_from_data(enemies, NULL, NULL, NULL, NULL);
		g_assert_nonnull(bare);
		g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(bare, 0, 1, FALSE, random), ==, -1);
		g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(bare, 0, 1, TRUE, random), ==, -1);
	}
}

/*
 * The built-in tables (data/tables/enemies.yaml, encounters.yaml) parse
 * into the full catalog once the table loader (U3.2) has landed.
 */
static void
test_catalog_builtin(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRandom) random = NULL;
	const LfMobileEnemy *rat;
	LfTables *tables;
	guint t;

	tables = lf_tables_get_default();
	g_assert_true(lf_tables_has_table(tables, "enemies"));
	catalog = lf_enemy_catalog_new(tables, NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_enemy_catalog_get_count(catalog), ==, 61);
	rat = lf_enemy_catalog_lookup(catalog, ID_RAT);
	g_assert_nonnull(rat);
	g_assert_cmpint(rat->male_texture, ==, 255);
	g_assert_cmpint(rat->attack_frames[3], ==, LF_MOBILE_ENEMY_HIT_FRAME);
	g_assert_nonnull(lf_enemy_catalog_lookup(catalog, 146));
	random = lf_random_new(3);
	for (t = 0; t < 19; t++)
		g_assert_cmpint(lf_enemy_catalog_pick_random_encounter(catalog, (gint)t, 1, FALSE, random),
		                >=, 0);
}

/* ------------------------------------------------------------------ */
/* Entities                                                             */

typedef struct {
	gint      damaged;
	gint      last_amount;
	gint      died;
	gint      vitals;
	LfEntity *killer;
} EntityLog;

static void
on_damaged(
	LfEntity       *entity,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker,
	gpointer        user_data
){
	EntityLog *log;

	(void)entity;
	(void)source;
	(void)attacker;
	log = (EntityLog *)user_data;
	log->damaged++;
	log->last_amount = amount;
}

static void
on_died(
	LfEntity *entity,
	LfEntity *killer,
	gpointer  user_data
){
	EntityLog *log;

	(void)entity;
	log = (EntityLog *)user_data;
	log->died++;
	log->killer = killer;
}

static void
on_vitals(
	LfEntity *entity,
	gpointer  user_data
){
	(void)entity;
	((EntityLog *)user_data)->vitals++;
}

static void
test_enemy_new(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfEnemy) mage = NULL;
	g_autoptr(LfEnemy) guard = NULL;
	g_autoptr(GError) error = NULL;
	LfEntity *entity;
	guint i;

	catalog = make_catalog();
	random = lf_random_new(42);

	/* --- a monster: definition level, health range, armor x 5 --- */
	rat = lf_enemy_new(catalog, ID_RAT, LF_MOBILE_GENDER_FEMALE, 10, random, &error);
	g_assert_no_error(error);
	entity = LF_ENTITY(rat);
	g_assert_cmpint(lf_entity_get_kind(entity), ==, LF_ENTITY_KIND_MONSTER);
	g_assert_cmpint(lf_enemy_get_mobile_id(rat), ==, ID_RAT);
	g_assert_cmpint(lf_entity_get_level(entity), ==, 1);
	g_assert_cmpint(lf_entity_get_max_health(entity), >=, 9);
	g_assert_cmpint(lf_entity_get_max_health(entity), <=, 16);
	g_assert_cmpint(lf_entity_get_health(entity), ==, lf_entity_get_max_health(entity));
	for (i = 0; i < LF_BODY_PART_COUNT; i++)
		g_assert_cmpint(lf_entity_get_armor_value(entity, (LfBodyPart)i), ==, 30);
	/* every skill level * 5 + 30, fatigue from Strength + Endurance */
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_DODGING), ==, 35);
	g_assert_cmpint(lf_entity_get_max_fatigue(entity), ==, (50 + 50) * 64);
	g_assert_cmpint(lf_entity_get_team(entity), ==, LF_MOBILE_TEAM_VERMIN);
	/* monsters have no gender; the name falls back without MONSTER.BSA */
	g_assert_cmpint(lf_entity_get_gender(entity), ==, LF_MOBILE_GENDER_UNSPECIFIED);
	g_assert_cmpstr(lf_entity_get_name(entity), ==, "Enemy 0");
	g_assert_true(lf_enemy_is_hostile(rat));
	g_assert_nonnull(lf_enemy_get_ai(rat));
	g_assert_nonnull(lf_enemy_get_billboard(rat));
	g_assert_cmpint(lf_mobile_billboard_get_archive(lf_enemy_get_billboard(rat)), ==, 255);
	g_assert_cmpint(lf_enemy_ai_get_state(lf_enemy_get_ai(rat)), ==, LF_ENEMY_AI_STATE_IDLE);
	g_assert_cmpint(lf_enemy_get_definition(rat)->id, ==, ID_RAT);

	/* --- a humanoid: the player's level, the class career and name --- */
	mage = lf_enemy_new(catalog, ID_MAGE, LF_MOBILE_GENDER_FEMALE, 4, random, &error);
	g_assert_no_error(error);
	entity = LF_ENTITY(mage);
	g_assert_cmpint(lf_entity_get_kind(entity), ==, LF_ENTITY_KIND_CLASS);
	g_assert_cmpint(lf_entity_get_level(entity), ==, 4);
	g_assert_cmpstr(lf_entity_get_name(entity), ==, "Mage");
	g_assert_cmpint(lf_entity_get_attribute(entity, LF_ATTRIBUTE_INTELLIGENCE), ==, 70);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_DESTRUCTION), ==, 50);
	g_assert_cmpint(lf_entity_get_gender(entity), ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_entity_get_max_health(entity), >=, 1);
	g_assert_cmpint(lf_mobile_billboard_get_archive(lf_enemy_get_billboard(mage)), ==, 485);
	g_assert_cmpint(lf_entity_get_armor_value(entity, LF_BODY_PART_HEAD), ==, 100);

	/* an unspecified humanoid gets a gender */
	guard = lf_enemy_new(catalog, ID_MAGE, LF_MOBILE_GENDER_UNSPECIFIED, 1, random, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gender(LF_ENTITY(guard)), !=, LF_MOBILE_GENDER_UNSPECIFIED);

	/* --- unknown ids --- */
	g_assert_null(lf_enemy_new(catalog, 77, LF_MOBILE_GENDER_UNSPECIFIED, 1, random, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* a god-mode blow: damage-applied reports it, ::damaged does not */
typedef struct {
	guint    applied;
	guint    damaged;
	gint64   amount;
	gint64   health;
	gboolean fatal;
	gboolean god_mode;
	gboolean would_kill;
} GodHit;

static gboolean
on_god_applied(
	LfHookEvent *event,
	gpointer     user_data
){
	GodHit *hit;

	hit = (GodHit *)user_data;
	hit->applied++;
	hit->amount = lf_hook_event_get_int(event, "amount", -1);
	hit->health = lf_hook_event_get_int(event, "health", -1);
	hit->fatal = lf_hook_event_get_boolean(event, "fatal", TRUE);
	hit->god_mode = lf_hook_event_get_boolean(event, "god-mode", FALSE);
	hit->would_kill = lf_hook_event_get_boolean(event, "would-kill", FALSE);
	return FALSE;
}

static void
on_god_damaged(
	LfEntity       *entity,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker,
	gpointer        user_data
){
	(void)entity;
	(void)amount;
	(void)source;
	(void)attacker;
	((GodHit *)user_data)->damaged++;
}

static void
test_entity_damage_and_death(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	LfEntity *entity;
	EntityLog log;
	HookLog hook_log;
	gint health;
	gint applied;

	catalog = make_catalog();
	random = lf_random_new(1);
	hooks = lf_hook_bus_new();
	hook_log_init(&hook_log, hooks);
	rat = lf_enemy_new(catalog, ID_RAT, LF_MOBILE_GENDER_UNSPECIFIED, 1, random, NULL);
	player = lf_player_new("Tester", NULL);
	entity = LF_ENTITY(rat);
	lf_entity_set_hook_bus(entity, hooks);
	lf_entity_set_hook_bus(LF_ENTITY(player), hooks);
	lf_entity_set_load_id(entity, 77);

	memset(&log, 0, sizeof(log));
	g_signal_connect(rat, "damaged", G_CALLBACK(on_damaged), &log);
	g_signal_connect(rat, "died", G_CALLBACK(on_died), &log);
	g_signal_connect(rat, "vitals-changed", G_CALLBACK(on_vitals), &log);

	/* --- the transform hook sees and changes the amount --- */
	lf_entity_set_max_health(entity, 20);
	lf_entity_set_health(entity, 20);
	hook_log.halve = 1;
	applied = lf_entity_damage(entity, 6, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(player));
	g_assert_cmpint(applied, ==, 3);
	g_assert_cmpint(lf_entity_get_health(entity), ==, 17);
	g_assert_cmpint(log.damaged, ==, 1);
	g_assert_cmpint(log.last_amount, ==, 3);
	g_assert_cmpuint(count_nick(&hook_log, "damage"), ==, 1);
	g_assert_cmpstr(lf_hook_event_get_string(hook_log.last, "source"), ==, "melee");
	g_assert_cmpstr(lf_hook_event_get_string(hook_log.last, "target-kind"), ==, "monster");
	g_assert_cmpint(lf_hook_event_get_int(hook_log.last, "target-load-id", 0), ==, 77);
	g_assert_cmpint(lf_hook_event_get_int(hook_log.last, "attacker-load-id", 0), ==, 1);
	g_assert_true(lf_hook_event_get_subject(hook_log.last) == (gpointer)entity);
	hook_log.halve = 0;

	/* being hit turns the enemy towards its attacker and plays hurt */
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(rat)) == LF_ENTITY(player));
	g_assert_cmpint(lf_mobile_billboard_get_state(lf_enemy_get_billboard(rat)), ==,
	                LF_MOBILE_STATE_HURT);

	/* --- nothing and negative amounts apply nothing --- */
	g_assert_cmpint(lf_entity_damage(entity, 0, LF_DAMAGE_SOURCE_SCRIPT, NULL), ==, 0);
	g_assert_cmpint(lf_entity_damage(entity, -5, LF_DAMAGE_SOURCE_SCRIPT, NULL), ==, 0);
	g_assert_cmpint(log.damaged, ==, 1);

	/* --- death at 0: the vfunc, the signal once, the hook, the corpse --- */
	health = lf_entity_get_health(entity);
	applied = lf_entity_damage(entity, 1000, LF_DAMAGE_SOURCE_FALL, LF_ENTITY(player));
	g_assert_cmpint(applied, ==, health);
	g_assert_true(lf_entity_is_dead(entity));
	g_assert_cmpint(lf_entity_get_health(entity), ==, 0);
	g_assert_cmpint(log.died, ==, 1);
	g_assert_true(log.killer == LF_ENTITY(player));
	g_assert_cmpuint(count_nick(&hook_log, "entity-died"), ==, 1);
	g_assert_cmpint(lf_hook_event_get_int(hook_log.last, "load-id", 0), ==, 77);
	g_assert_cmpint(lf_hook_event_get_int(hook_log.last, "mobile-id", -5), ==, ID_RAT);
	g_assert_cmpint(lf_hook_event_get_int(hook_log.last, "killer-load-id", 0), ==, 1);
	g_assert_cmpstr(lf_hook_event_get_string(hook_log.last, "kind"), ==, "monster");
	g_assert_true(lf_mobile_billboard_is_corpse(lf_enemy_get_billboard(rat)));
	g_assert_true(log.vitals > 0);

	/* the dead take no damage and die once */
	g_assert_cmpint(lf_entity_damage(entity, 5, LF_DAMAGE_SOURCE_MELEE, NULL), ==, 0);
	lf_entity_die(entity, NULL);
	g_assert_cmpint(log.died, ==, 1);
	g_assert_cmpuint(count_nick(&hook_log, "entity-died"), ==, 1);

	/* --- god mode: the player's hits apply nothing, and the blow is logged --- */
	{
		GodHit god_hit;
		guint id;

		memset(&god_hit, 0, sizeof(god_hit));
		lf_player_set_god_mode(player, TRUE);
		g_signal_connect(player, "damaged", G_CALLBACK(on_god_damaged), &god_hit);
		id = lf_hook_bus_connect(hooks, LF_HOOK_DAMAGE_APPLIED, on_god_applied, &god_hit, NULL, 0);
		g_assert_cmpint(lf_entity_damage(LF_ENTITY(player), 10, LF_DAMAGE_SOURCE_MELEE, entity), ==, 0);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 25);
		g_assert_cmpuint(god_hit.applied, ==, 1);
		g_assert_cmpint(god_hit.amount, ==, 10);
		g_assert_cmpint(god_hit.health, ==, 25);
		g_assert_false(god_hit.fatal);
		g_assert_true(god_hit.god_mode);
		g_assert_false(god_hit.would_kill);
		g_assert_cmpuint(god_hit.damaged, ==, 0);
		g_assert_cmpint(lf_entity_damage(LF_ENTITY(player), 1000, LF_DAMAGE_SOURCE_MELEE, entity), ==, 0);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 25);
		g_assert_cmpuint(god_hit.applied, ==, 2);
		g_assert_cmpint(god_hit.amount, ==, 1000);
		g_assert_cmpint(god_hit.health, ==, 25);
		g_assert_false(god_hit.fatal);
		g_assert_true(god_hit.god_mode);
		g_assert_true(god_hit.would_kill);
		g_assert_cmpuint(god_hit.damaged, ==, 0);
		g_assert_cmpint(lf_entity_damage(LF_ENTITY(player), 0, LF_DAMAGE_SOURCE_SCRIPT, NULL), ==, 0);
		g_assert_cmpuint(god_hit.applied, ==, 2);
		/* a real hit does not carry the god-mode fields */
		lf_player_set_god_mode(player, FALSE);
		g_assert_cmpint(lf_entity_damage(LF_ENTITY(player), 10, LF_DAMAGE_SOURCE_MELEE, NULL), ==, 10);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 15);
		g_assert_cmpuint(god_hit.applied, ==, 3);
		g_assert_cmpint(god_hit.amount, ==, 10);
		g_assert_false(god_hit.fatal);
		g_assert_false(god_hit.god_mode);
		g_assert_false(god_hit.would_kill);
		g_assert_cmpuint(god_hit.damaged, ==, 1);
		lf_hook_bus_disconnect(hooks, id);
		g_signal_handlers_disconnect_by_data(player, &god_hit);
	}

	/* without a hook bus damage and death still work */
	lf_entity_set_hook_bus(LF_ENTITY(player), NULL);
	lf_entity_die(LF_ENTITY(player), NULL);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(player)));

	hook_log_clear(&hook_log);
}

static void
test_entity_save_restore(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEnemy) mage = NULL;
	g_autoptr(LfEnemy) other = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfPlayer) player2 = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) player_state = NULL;
	g_autoptr(GError) error = NULL;
	gfloat feet[3] = { 1.5f, -2.0f, 7.25f };
	gfloat back[3];
	GVariantDict dict;

	catalog = make_catalog();
	random = lf_random_new(9);
	mage = lf_enemy_new(catalog, ID_MAGE, LF_MOBILE_GENDER_MALE, 3, random, NULL);
	lf_entity_set_load_id(LF_ENTITY(mage), 1234);
	lf_entity_set_position(LF_ENTITY(mage), feet);
	lf_entity_set_yaw(LF_ENTITY(mage), 33.0f);
	lf_entity_set_gold(LF_ENTITY(mage), 17);
	lf_entity_set_skill(LF_ENTITY(mage), LF_SKILL_ARCHERY, 61);
	lf_entity_set_max_health(LF_ENTITY(mage), 40);
	lf_entity_set_health(LF_ENTITY(mage), 12);
	lf_enemy_set_hostile(mage, FALSE);

	/* --- the documented keys --- */
	state = lf_entity_save_state(LF_ENTITY(mage));
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	g_assert_false(g_variant_is_floating(state));
	{
		static const gchar * const keys[] = {
			"kind", "name", "level", "attributes", "skills", "health", "max-health", "fatigue",
			"max-fatigue", "magicka", "max-magicka", "armor", "team", "gold", "position", "yaw",
			"load-id", "dead", "items", "equipment", "mobile-id", "hostile"
		};
		guint i;

		g_variant_dict_init(&dict, state);
		for (i = 0; i < G_N_ELEMENTS(keys); i++) {
			if (!g_variant_dict_contains(&dict, keys[i]))
				g_error("entity state lacks \"%s\"", keys[i]);
		}
		g_variant_dict_clear(&dict);
	}

	/* --- a round trip onto another enemy of the same kind --- */
	other = lf_enemy_new(catalog, ID_MAGE, LF_MOBILE_GENDER_MALE, 1, random, NULL);
	g_assert_true(lf_entity_restore_state(LF_ENTITY(other), state, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_entity_get_load_id(LF_ENTITY(other)), ==, 1234);
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(other)), ==, 3);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(other)), ==, 12);
	g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(other)), ==, 40);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(other)), ==, 17);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(other), LF_SKILL_ARCHERY), ==, 61);
	g_assert_cmpfloat(lf_entity_get_yaw(LF_ENTITY(other)), ==, 33.0f);
	g_assert_false(lf_enemy_is_hostile(other));
	lf_entity_get_position(LF_ENTITY(other), back);
	g_assert_cmpfloat(back[0], ==, 1.5f);
	g_assert_cmpfloat(back[2], ==, 7.25f);

	/* --- bad states change nothing --- */
	{
		g_autoptr(GVariant) bad = NULL;

		/* a rat is no mage */
		g_autoptr(LfEnemy) rat = lf_enemy_new(catalog, ID_RAT, LF_MOBILE_GENDER_UNSPECIFIED, 1,
		                                      random, NULL);
		gint before;

		before = lf_entity_get_health(LF_ENTITY(rat));
		g_assert_false(lf_entity_restore_state(LF_ENTITY(rat), state, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(rat)), ==, before);

		/* health above the maximum */
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "health", "i", 99);
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_entity_restore_state(LF_ENTITY(other), bad, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&bad, g_variant_unref);

		/* a dead flag that contradicts health */
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "dead", "b", TRUE);
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_entity_restore_state(LF_ENTITY(other), bad, NULL, &error));
		g_clear_error(&error);
		g_clear_pointer(&bad, g_variant_unref);

		/* short attribute array, wrong kind, not a dictionary */
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert_value(&dict, "attributes", g_variant_new_fixed_array(G_VARIANT_TYPE_INT32,
		                            (const gint32 *)(gpointer)"\1\0\0\0", 1, sizeof(gint32)));
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_entity_restore_state(LF_ENTITY(other), bad, NULL, &error));
		g_clear_error(&error);
		g_clear_pointer(&bad, g_variant_unref);

		bad = g_variant_ref_sink(g_variant_new_int32(4));
		g_assert_false(lf_entity_restore_state(LF_ENTITY(other), bad, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(other)), ==, 12);
	}

	/* --- the player's own fields --- */
	player = lf_player_new("Saver", NULL);
	lf_player_set_weapon_ready(player, TRUE);
	lf_player_tally_skill(player, LF_SKILL_RUNNING, 3);
	player_state = lf_entity_save_state(LF_ENTITY(player));
	player2 = lf_player_new("Other", NULL);
	g_assert_true(lf_entity_restore_state(LF_ENTITY(player2), player_state, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(player2)), ==, "Saver");
	g_assert_true(lf_player_is_weapon_ready(player2));
	g_assert_cmpint(lf_player_get_skill_uses(player2, LF_SKILL_RUNNING), ==,
	                lf_player_get_skill_uses(player, LF_SKILL_RUNNING));
	/* an enemy state is no player state */
	g_assert_false(lf_entity_restore_state(LF_ENTITY(player2), state, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_player_quick_and_levels(void)
{
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfPlayer) plain = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	LfEntity *entity;
	HookLog log;
	gint sum;
	gint needed;
	gint before;
	guint i;

	career = lf_career_new();
	career->name = g_strdup("Spellsword");
	career->hit_points_per_level = 8;
	career->attributes[LF_ATTRIBUTE_STRENGTH] = 60;
	career->attributes[LF_ATTRIBUTE_ENDURANCE] = 40;
	career->primary_skills[0] = LF_SKILL_LONG_BLADE;
	career->primary_skills[1] = LF_SKILL_DESTRUCTION;
	career->primary_skills[2] = LF_SKILL_DODGING;
	career->major_skills[0] = LF_SKILL_ARCHERY;
	career->major_skills[1] = LF_SKILL_AXE;
	career->major_skills[2] = LF_SKILL_STEALTH;
	career->minor_skills[0] = LF_SKILL_SWIMMING;
	career->minor_skills[1] = LF_SKILL_CLIMBING;
	random = lf_random_new(77);

	/* --- the plain player: career attributes, skill minimums --- */
	plain = lf_player_new("Plain", career);
	entity = LF_ENTITY(plain);
	g_assert_cmpint(lf_entity_get_kind(entity), ==, LF_ENTITY_KIND_PLAYER);
	g_assert_cmpuint(lf_entity_get_load_id(entity), ==, LF_ENTITY_PLAYER_LOAD_ID);
	g_assert_cmpint(lf_entity_get_team(entity), ==, LF_MOBILE_TEAM_PLAYER_ALLY);
	g_assert_cmpint(lf_entity_get_attribute(entity, LF_ATTRIBUTE_STRENGTH), ==, 60);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, 28);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_ARCHERY), ==, 18);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_SWIMMING), ==, 13);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_MEDICAL), ==, 3);
	g_assert_cmpint(lf_entity_get_max_fatigue(entity), ==, (60 + 40) * 64);
	g_assert_cmpint(lf_entity_get_health(entity), ==, 25);

	/* DFU SetCurrentLevelUpSkillSum: primaries, majors less the lowest,
	 * the best minor: 3 * 28 + (18 + 18) + 13 */
	g_assert_cmpint(lf_player_get_level_up_skill_sum(plain), ==, 3 * 28 + 2 * 18 + 13);

	/* --- the quick character: rolled skills, health, gold --- */
	player = lf_player_new_quick("Quick", career, NULL, random);
	entity = LF_ENTITY(player);
	g_assert_cmpstr(lf_entity_get_name(entity), ==, "Quick");
	for (i = 0; i < 3; i++) {
		gint value;

		value = lf_entity_get_skill(entity, career->primary_skills[i]);
		g_assert_cmpint(value, >=, 28);
		g_assert_cmpint(value, <=, 31);
	}
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_SWIMMING), >=, 13);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_SWIMMING), <=, 16);
	g_assert_cmpint(lf_entity_get_max_health(entity), >=, 1);
	g_assert_cmpint(lf_entity_get_health(entity), ==, lf_entity_get_max_health(entity));
	g_assert_cmpint(lf_entity_get_gold(entity), ==, 100);
	g_assert_cmpfloat(lf_player_get_encumbrance(player), >=, 100.0 / 400.0 - 1e-9);
	g_assert_false(lf_player_is_weapon_ready(player));

	/* --- tallies only count; the skill check raises the skill (DFU
	 * TallySkill and RaiseSkills) --- */
	hooks = lf_hook_bus_new();
	hook_log_init(&log, hooks);
	lf_entity_set_hook_bus(entity, hooks);
	sum = lf_player_get_level_up_skill_sum(player);
	g_assert_cmpint(sum, >, 0);
	before = lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE);
	needed = lf_formulas_skill_uses_for_advancement(before, 2, career->advancement_multiplier, 1);
	g_assert_cmpint(needed, >, 1);
	{
		lf_player_tally_skill(player, LF_SKILL_LONG_BLADE, 1);
		g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_LONG_BLADE), ==, 1);
		g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, before);
		g_assert_false(lf_player_raise_skills(player, random));
		g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, before);
		g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_LONG_BLADE), ==, 1);
		lf_player_tally_skill(player, LF_SKILL_LONG_BLADE, needed - 1);
		/* due, but nothing rises before the check */
		g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, before);
		lf_player_raise_skills(player, random);
		g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, before + 1);
		g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_LONG_BLADE), ==, 0);
	}

	/* --- reflexes scale the tallies (RaiseSkills' reflexesMod): very low
	 * reflexes count 3/4 of the uses, very high 5/4 --- */
	{
		gint value;
		gint due;

		value = lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE);
		due = lf_formulas_skill_uses_for_advancement(value, 2, career->advancement_multiplier,
		                                             lf_entity_get_level(entity));
		g_assert_cmpint(due, >=, 4);
		lf_player_set_reflexes(player, LF_REFLEXES_VERY_LOW);
		lf_player_tally_skill(player, LF_SKILL_LONG_BLADE, due);
		lf_player_raise_skills(player, random);
		g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, value);
		g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_LONG_BLADE), ==, due);
		lf_player_set_reflexes(player, LF_REFLEXES_VERY_HIGH);
		lf_player_raise_skills(player, random);
		g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, value + 1);
		g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_LONG_BLADE), ==, 0);

		/* very high reflexes reach the threshold with fewer uses */
		value = lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE);
		due = lf_formulas_skill_uses_for_advancement(value, 2, career->advancement_multiplier,
		                                             lf_entity_get_level(entity));
		lf_player_tally_skill(player, LF_SKILL_LONG_BLADE, (due * 4 + 4) / 5);
		lf_player_raise_skills(player, random);
		g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, value + 1);
		lf_player_set_reflexes(player, LF_REFLEXES_AVERAGE);
	}

	/* uses are clamped (DFU 20000 cap, never negative) */
	lf_player_tally_skill(player, LF_SKILL_RUNNING, -50);
	g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_RUNNING), ==, 0);
	lf_player_tally_skill(player, LF_SKILL_RUNNING, 30000);
	g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_RUNNING), ==, 20000);
	lf_player_tally_skill(player, LF_SKILL_RUNNING, -20000);

	/* --- the vital maxima follow the attributes (DFU MaxFatigue) --- */
	{
		gint fatigue;

		fatigue = lf_entity_get_fatigue(entity);
		lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_STRENGTH,
		                                  lf_entity_get_permanent_attribute(entity,
		                                                                    LF_ATTRIBUTE_STRENGTH) + 5);
		g_assert_cmpint(lf_entity_get_max_fatigue(entity), ==,
		                (lf_entity_get_attribute(entity, LF_ATTRIBUTE_STRENGTH) +
		                 lf_entity_get_attribute(entity, LF_ATTRIBUTE_ENDURANCE)) * 64);
		g_assert_cmpint(lf_entity_get_fatigue(entity), ==, fatigue);
		lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_ENDURANCE, 1);
		g_assert_cmpint(lf_entity_get_max_fatigue(entity), ==,
		                (lf_entity_get_attribute(entity, LF_ATTRIBUTE_STRENGTH) + 1) * 64);
		g_assert_cmpint(lf_entity_get_fatigue(entity), ==, lf_entity_get_max_fatigue(entity));
		lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_ENDURANCE, 40);

		/* magicka from Intelligence and the career's multiplier */
		career->spell_point_multiplier_value = 1.5;
		lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_INTELLIGENCE, 70);
		g_assert_cmpint(lf_entity_get_max_magicka(entity), ==, lf_formulas_spell_points(70, 1.5));
		g_assert_cmpint(lf_entity_get_max_magicka(entity), >, 0);
	}

	/* --- level-ups follow lf_formulas_player_level() (the raises above
	 * may have levelled already: count from here) --- */
	g_assert_cmpint(lf_formulas_player_level(10, 40), >, 1);
	{
		gint start_level;
		guint logged;

		logged = count_nick(&log, "level-up");

		start_level = lf_entity_get_level(entity);
		for (i = 0; i < 3; i++)
			lf_entity_set_skill(entity, career->primary_skills[i], 80);
		lf_player_raise_skills(player, random);
		g_assert_cmpint(lf_entity_get_level(entity), >, start_level);
		g_assert_cmpuint(count_nick(&log, "level-up") - logged, ==,
		                 (guint)(lf_entity_get_level(entity) - start_level));
		g_assert_cmpint(lf_hook_event_get_int(log.last, "level", 0), ==, lf_entity_get_level(entity));
	}
	hook_log_clear(&log);

	/* without a career the sum is 0 and the quick player still works */
	{
		g_autoptr(LfPlayer) nobody = lf_player_new_quick(NULL, NULL, NULL, random);

		g_assert_cmpint(lf_player_get_level_up_skill_sum(nobody), ==, 0);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(nobody)), >=, 1);
	}
}

/* ------------------------------------------------------------------ */
/* Billboards                                                           */

typedef struct {
	guint attack_frames;
	guint done;
	gint  last_done;
} BillboardLog;

static void
on_attack_frame(
	LfMobileBillboard *billboard,
	LfMobileState      state,
	gpointer           user_data
){
	(void)billboard;
	(void)state;
	((BillboardLog *)user_data)->attack_frames++;
}

static void
on_animation_done(
	LfMobileBillboard *billboard,
	LfMobileState      state,
	gpointer           user_data
){
	(void)billboard;
	((BillboardLog *)user_data)->done++;
	((BillboardLog *)user_data)->last_done = (gint)state;
}

/* the view from @viewer around an enemy at the origin facing @yaw */
static void
view(
	LfMobileBillboard *billboard,
	gfloat             yaw,
	gfloat             vx,
	gfloat             vz,
	gint              *record,
	gboolean          *flip
){
	gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat viewer[3];
	gint frame;

	viewer[0] = vx;
	viewer[1] = 1.0f;
	viewer[2] = vz;
	lf_mobile_billboard_get_frame(billboard, origin, yaw, viewer, record, &frame, flip);
}

static void
test_billboard_orientation(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfMobileBillboard) imp = NULL;
	g_autoptr(LfMobileBillboard) rat = NULL;
	g_autoptr(LfMobileBillboard) scorpion = NULL;
	gint record;
	gboolean flip;

	catalog = make_catalog();

	/* the imp has no idle group: it starts moving (records 0..4) */
	imp = lf_mobile_billboard_new(lf_enemy_catalog_lookup(catalog, ID_IMP),
	                              LF_MOBILE_GENDER_UNSPECIFIED);
	g_assert_cmpint(lf_mobile_billboard_get_state(imp), ==, LF_MOBILE_STATE_MOVE);

	/* yaw 0 faces +Z: a viewer at +Z sees the front, at -Z the back */
	view(imp, 0.0f, 0.0f, 5.0f, &record, &flip);
	g_assert_cmpint(record, ==, 0);
	g_assert_false(flip);
	view(imp, 0.0f, 0.0f, -5.0f, &record, &flip);
	g_assert_cmpint(record, ==, 4);
	g_assert_false(flip);

	/* the enemy's right (-X at yaw 0): the mirrored side view (east) */
	view(imp, 0.0f, -5.0f, 0.0f, &record, &flip);
	g_assert_cmpint(record, ==, 2);
	g_assert_true(flip);
	/* its left: the stored side view (west) */
	view(imp, 0.0f, 5.0f, 0.0f, &record, &flip);
	g_assert_cmpint(record, ==, 2);
	g_assert_false(flip);
	/* the diagonals: front-left 1, front-right 1 mirrored, back-left 3 */
	view(imp, 0.0f, 5.0f, 5.0f, &record, &flip);
	g_assert_cmpint(record, ==, 1);
	g_assert_false(flip);
	view(imp, 0.0f, -5.0f, 5.0f, &record, &flip);
	g_assert_cmpint(record, ==, 1);
	g_assert_true(flip);
	view(imp, 0.0f, 5.0f, -5.0f, &record, &flip);
	g_assert_cmpint(record, ==, 3);
	g_assert_false(flip);

	/* the heading turns the view: facing +X, a viewer at +X sees the front */
	view(imp, 90.0f, 5.0f, 0.0f, &record, &flip);
	g_assert_cmpint(record, ==, 0);

	/* the rat's idle mirrors the other side (DFU RatIdleAnims) */
	rat = lf_mobile_billboard_new(lf_enemy_catalog_lookup(catalog, ID_RAT),
	                              LF_MOBILE_GENDER_UNSPECIFIED);
	g_assert_cmpint(lf_mobile_billboard_get_state(rat), ==, LF_MOBILE_STATE_IDLE);
	view(rat, 0.0f, 0.0f, 5.0f, &record, &flip);
	g_assert_cmpint(record, ==, 15);
	view(rat, 0.0f, 5.0f, 0.0f, &record, &flip);
	g_assert_cmpint(record, ==, 17);
	g_assert_true(flip);
	view(rat, 0.0f, -5.0f, 0.0f, &record, &flip);
	g_assert_cmpint(record, ==, 17);
	g_assert_false(flip);

	/* the scorpion's sprites face the other way */
	scorpion = lf_mobile_billboard_new(lf_enemy_catalog_lookup(catalog, ID_SCORPION),
	                                   LF_MOBILE_GENDER_UNSPECIFIED);
	view(scorpion, 0.0f, 5.0f, 0.0f, &record, &flip);
	g_assert_cmpint(record, ==, 2);
	g_assert_true(flip);
	view(scorpion, 0.0f, 0.0f, 5.0f, &record, &flip);
	g_assert_true(flip);

	/* corpses are one still record */
	lf_mobile_billboard_set_corpse(rat);
	g_assert_true(lf_mobile_billboard_is_corpse(rat));
	view(rat, 0.0f, 5.0f, 5.0f, &record, &flip);
	g_assert_cmpint(record, ==, 1);
	g_assert_false(flip);
	g_assert_false(lf_mobile_billboard_set_state(rat, LF_MOBILE_STATE_HURT, 0));
}

static void
test_billboard_animation(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfMobileBillboard) rat = NULL;
	g_autoptr(LfMobileBillboard) mage = NULL;
	BillboardLog log;
	guint frames[30];
	guint i;

	catalog = make_catalog();
	rat = lf_mobile_billboard_new(lf_enemy_catalog_lookup(catalog, ID_RAT),
	                              LF_MOBILE_GENDER_UNSPECIFIED);
	memset(&log, 0, sizeof(log));
	g_signal_connect(rat, "attack-frame", G_CALLBACK(on_attack_frame), &log);
	g_signal_connect(rat, "animation-done", G_CALLBACK(on_animation_done), &log);

	/* six frames per record */
	for (i = 0; i < 30; i++)
		frames[i] = 6;
	lf_mobile_billboard_set_records(rat, frames, NULL, 30);
	g_assert_cmpuint(lf_mobile_billboard_get_record_count(rat), ==, 30);

	/* --- idle loops at 4 fps; moving switches to move at 6 fps --- */
	lf_mobile_billboard_update(rat, 0.24f, FALSE);
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(rat), ==, 0);
	lf_mobile_billboard_update(rat, 0.02f, FALSE);
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(rat), ==, 1);
	lf_mobile_billboard_update(rat, 1.5f, FALSE);
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(rat), <, 6);
	lf_mobile_billboard_update(rat, 0.01f, TRUE);
	g_assert_cmpint(lf_mobile_billboard_get_state(rat), ==, LF_MOBILE_STATE_MOVE);
	g_assert_false(lf_mobile_billboard_is_playing_one_shot(rat));

	/* --- the attack: frames 0,1,2, the hit, 3,4,5, then idle --- */
	g_assert_true(lf_mobile_billboard_set_state(rat, LF_MOBILE_STATE_PRIMARY_ATTACK, 0));
	g_assert_true(lf_mobile_billboard_is_playing_one_shot(rat));
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(rat), ==, 0);
	lf_mobile_billboard_update(rat, 0.1f, TRUE);
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(rat), ==, 1);
	lf_mobile_billboard_update(rat, 0.1f, TRUE);
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(rat), ==, 2);
	g_assert_cmpuint(log.attack_frames, ==, 0);
	lf_mobile_billboard_update(rat, 0.1f, TRUE);
	g_assert_cmpuint(log.attack_frames, ==, 1);
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(rat), ==, 3);
	/* moving does not interrupt a one-shot */
	g_assert_cmpint(lf_mobile_billboard_get_state(rat), ==, LF_MOBILE_STATE_PRIMARY_ATTACK);
	lf_mobile_billboard_update(rat, 0.1f, TRUE);
	lf_mobile_billboard_update(rat, 0.1f, TRUE);
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(rat), ==, 5);
	g_assert_cmpuint(log.done, ==, 0);
	lf_mobile_billboard_update(rat, 0.1f, TRUE);
	g_assert_cmpuint(log.done, ==, 1);
	g_assert_cmpint(log.last_done, ==, LF_MOBILE_STATE_PRIMARY_ATTACK);
	g_assert_cmpint(lf_mobile_billboard_get_state(rat), ==, LF_MOBILE_STATE_IDLE);
	g_assert_cmpuint(log.attack_frames, ==, 1);

	/* --- hurt: one pass of the record at 4 fps, then idle --- */
	g_assert_true(lf_mobile_billboard_set_state(rat, LF_MOBILE_STATE_HURT, 0));
	lf_mobile_billboard_update(rat, 1.0f, FALSE);
	g_assert_true(lf_mobile_billboard_is_playing_one_shot(rat));
	lf_mobile_billboard_update(rat, 0.5f, FALSE);
	g_assert_cmpint(lf_mobile_billboard_get_state(rat), ==, LF_MOBILE_STATE_IDLE);
	g_assert_cmpuint(log.done, ==, 2);
	g_assert_cmpint(log.last_done, ==, LF_MOBILE_STATE_HURT);

	/* --- absent animations are refused, the state stays --- */
	g_assert_false(lf_mobile_billboard_set_state(rat, LF_MOBILE_STATE_RANGED_ATTACK1, 0));
	g_assert_false(lf_mobile_billboard_set_state(rat, LF_MOBILE_STATE_SEDUCER_TRANSFORM1, 0));
	g_assert_false(lf_mobile_billboard_set_state(rat, LF_MOBILE_STATE_PRIMARY_ATTACK, 1));
	g_assert_false(lf_mobile_billboard_set_state(rat, LF_MOBILE_STATE_PRIMARY_ATTACK, 9));
	g_assert_cmpint(lf_mobile_billboard_get_state(rat), ==, LF_MOBILE_STATE_IDLE);
	/* spells borrow the attack records when there is no spell group */
	g_assert_true(lf_mobile_billboard_set_state(rat, LF_MOBILE_STATE_SPELL, 0));

	/* --- a list that starts with the hit fires at once --- */
	mage = lf_mobile_billboard_new(lf_enemy_catalog_lookup(catalog, ID_MAGE), LF_MOBILE_GENDER_MALE);
	memset(&log, 0, sizeof(log));
	g_signal_connect(mage, "attack-frame", G_CALLBACK(on_attack_frame), &log);
	g_assert_true(lf_mobile_billboard_set_state(mage, LF_MOBILE_STATE_PRIMARY_ATTACK, 1));
	g_assert_cmpuint(log.attack_frames, ==, 1);
	g_assert_cmpint(lf_mobile_billboard_get_current_frame(mage), ==, 2);
	g_assert_true(lf_mobile_billboard_set_state(mage, LF_MOBILE_STATE_RANGED_ATTACK1, 0));
	g_assert_cmpint(lf_mobile_billboard_get_archive(mage), ==, 486);

	/* a corpse never animates */
	lf_mobile_billboard_set_corpse(mage);
	lf_mobile_billboard_update(mage, 5.0f, TRUE);
	g_assert_false(lf_mobile_billboard_is_playing_one_shot(mage));
	g_assert_cmpuint(log.attack_frames, ==, 1);
}

static void
test_billboard_records(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfMobileBillboard) rat = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GBytes) archive = NULL;
	guint counts[2] = { 3, 2 };
	gfloat sizes[4] = { 1.0f, 0.5f, 2.0f, 3.0f };
	gfloat width;
	gfloat height;
	gint record;
	gint frame;
	gboolean flip;
	gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat viewer[3] = { 0.0f, 0.0f, 5.0f };

	catalog = make_catalog();
	rat = lf_mobile_billboard_new(lf_enemy_catalog_lookup(catalog, ID_RAT),
	                              LF_MOBILE_GENDER_UNSPECIFIED);

	/* defaults before anything is known */
	lf_mobile_billboard_get_size(rat, &width, &height);
	g_assert_cmpfloat(width, ==, LF_MOBILE_BILLBOARD_DEFAULT_WIDTH);
	g_assert_cmpfloat(height, ==, LF_MOBILE_BILLBOARD_DEFAULT_HEIGHT);
	g_assert_cmpuint(lf_mobile_billboard_get_record_count(rat), ==, 0);

	/* given sizes: the front record's */
	lf_mobile_billboard_set_records(rat, counts, sizes, 2);
	lf_mobile_billboard_get_size(rat, &width, &height);
	g_assert_cmpfloat(width, ==, 1.0f);
	g_assert_cmpfloat(height, ==, 0.5f);
	/* frames wrap into the record seen; unknown records keep the default */
	lf_mobile_billboard_get_frame(rat, origin, 0.0f, viewer, &record, &frame, &flip);
	g_assert_cmpint(record, ==, 15);
	g_assert_cmpint(frame, <, LF_MOBILE_BILLBOARD_DEFAULT_FRAMES);

	/* --- from a TEXTURE file of the asset store --- */
	root = g_dir_make_tmp("lf-entities-XXXXXX", NULL);
	arena2 = lf_td_make_arena2(root);
	archive = lf_td_texture_archive(4, 8, 16);
	path = g_build_filename(arena2, "TEXTURE.255", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(archive, NULL),
	                                  (gssize)g_bytes_get_size(archive), NULL));
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	g_assert_true(lf_mobile_billboard_load_records(rat, assets, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mobile_billboard_get_record_count(rat), ==, 4);
	lf_mobile_billboard_get_size(rat, &width, &height);
	g_assert_cmpfloat(width, >, 0.0f);
	g_assert_cmpfloat(height, >, 0.0f);

	/* a missing archive fails and keeps what was known */
	{
		g_autoptr(LfMobileBillboard) imp = NULL;

		imp = lf_mobile_billboard_new(lf_enemy_catalog_lookup(catalog, ID_IMP),
		                              LF_MOBILE_GENDER_UNSPECIFIED);
		g_assert_false(lf_mobile_billboard_load_records(imp, assets, &error));
		g_assert_nonnull(error);
		g_clear_error(&error);
		g_assert_cmpuint(lf_mobile_billboard_get_record_count(imp), ==, 0);
	}
	lf_mobile_billboard_release_gpu(rat);
	lf_td_rm_rf(root);
}

/* ------------------------------------------------------------------ */
/* Collision rooms                                                      */

static void
tri(
	LfCollisionGeometry *g,
	gfloat ax, gfloat ay, gfloat az,
	gfloat bx, gfloat by, gfloat bz,
	gfloat cx, gfloat cy, gfloat cz
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];

	a[0] = ax; a[1] = ay; a[2] = az;
	b[0] = bx; b[1] = by; b[2] = bz;
	c[0] = cx; c[1] = cy; c[2] = cz;
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_STATIC);
}

/* an axis-aligned box of twelve triangles */
static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

/*
 * make_room:
 * A closed 20 x 20 m room, floor at y = 0, ceiling at 4 m; with
 * @divider a wall across z = 0 (x -10 .. 10) splits it in two.
 */
static LfCollisionWorld *
make_room(gboolean divider)
{
	g_autoptr(LfCollisionGeometry) g = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;

	g = lf_collision_geometry_new();
	box(g, -10, -1, -10, 10, 0, 10);
	box(g, -10, 4, -10, 10, 5, 10);
	box(g, -11, 0, -10, -10, 4, 10);
	box(g, 10, 0, -10, 11, 4, 10);
	box(g, -10, 0, -11, 10, 4, -10);
	box(g, -10, 0, 10, 10, 4, 11);
	if (divider)
		box(g, -10, 0, -0.25f, 10, 4, 0.25f);
	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, g, &error));
	g_assert_no_error(error);
	return world;
}

typedef struct {
	LfConfig        *config;
	LfHookBus       *hooks;
	LfRandom        *random;
	LfEnemyCatalog  *catalog;
	LfEntityManager *manager;
	LfPlayer        *player;
} Arena;

static void
arena_init(
	Arena    *a,
	gboolean  divider
){
	g_autoptr(LfCollisionWorld) room = NULL;
	gfloat feet[3] = { 0.0f, 0.0f, 6.0f };

	a->config = lf_config_new();
	a->hooks = lf_hook_bus_new();
	a->random = lf_random_new(1234);
	a->catalog = make_catalog();
	a->manager = lf_entity_manager_new(a->config, a->hooks, NULL, a->catalog, a->random);
	room = make_room(divider);
	lf_entity_manager_set_collision_world(a->manager, room);
	a->player = lf_player_new("Target", NULL);
	lf_entity_set_hook_bus(LF_ENTITY(a->player), a->hooks);
	lf_entity_set_position(LF_ENTITY(a->player), feet);
	lf_entity_manager_set_player(a->manager, a->player);
}

static void
arena_clear(Arena *a)
{
	g_clear_object(&a->manager);
	g_clear_object(&a->player);
	g_clear_object(&a->catalog);
	g_clear_object(&a->random);
	g_clear_object(&a->hooks);
	g_clear_object(&a->config);
}

/* the horizontal distance between two entities */
static gfloat
gap(
	LfEntity *a,
	LfEntity *b
){
	gfloat pa[3];
	gfloat pb[3];

	lf_entity_get_position(a, pa);
	lf_entity_get_position(b, pb);
	return sqrtf((pa[0] - pb[0]) * (pa[0] - pb[0]) + (pa[2] - pb[2]) * (pa[2] - pb[2]));
}

typedef struct {
	guint     attacks;
	guint     hits;
	LfEntity *last_target;
	guint     sounds;
	gint      last_clip;
	guint     attack_clips;   /* the rat's attack sound (117) */
} AttackLog;

static void
on_attacked(
	LfEnemyAi *ai,
	LfEntity  *target,
	gint       damage,
	gboolean   hit,
	gpointer   user_data
){
	AttackLog *log;

	(void)ai;
	(void)damage;
	log = (AttackLog *)user_data;
	log->attacks++;
	if (hit)
		log->hits++;
	log->last_target = target;
}

static void
on_sound(
	LfEntityManager *manager,
	gint             clip,
	gdouble          x,
	gdouble          y,
	gdouble          z,
	gpointer         user_data
){
	AttackLog *log;

	(void)manager;
	(void)x;
	(void)y;
	(void)z;
	log = (AttackLog *)user_data;
	log->sounds++;
	log->last_clip = clip;
	if (clip == 117)
		log->attack_clips++;
}

/* ------------------------------------------------------------------ */
/* AI                                                                   */

static void
test_ai_senses(void)
{
	Arena a;
	LfEnemy *rat;
	LfEnemyAi *ai;
	gfloat feet[3] = { 0.0f, 0.0f, -6.0f };
	gfloat near[3] = { 0.0f, 0.0f, 2.0f };
	guint i;

	/*
	 * --- a wall between them: neither seen nor (static) heard, and
	 * the player is outside the classic spawn box of a type 1 marker
	 * (9.6 m), so no stealth check senses it either (DFU) ---
	 */
	arena_init(&a, TRUE);
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, NULL);
	g_assert_nonnull(rat);
	ai = lf_enemy_get_ai(rat);
	lf_enemy_ai_set_spawn_distance_type(ai, 1);
	g_assert_false(lf_enemy_ai_can_see(ai, a.manager, LF_ENTITY(a.player)));
	for (i = 0; i < 120; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_null(lf_enemy_ai_get_target(ai));
	g_assert_cmpint(lf_enemy_ai_get_state(ai), ==, LF_ENEMY_AI_STATE_IDLE);
	lf_entity_get_position(LF_ENTITY(rat), feet);
	g_assert_cmpfloat_with_epsilon(feet[2], -6.0f, 1e-3f);
	/* gravity keeps it on the floor */
	g_assert_cmpfloat_with_epsilon(feet[1], 0.0f, 0.05f);
	arena_clear(&a);

	/* --- an open room: seen in front, not behind (field of view) --- */
	arena_init(&a, FALSE);
	feet[0] = 0.0f;
	feet[1] = 0.0f;
	feet[2] = -6.0f;
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, NULL);
	ai = lf_enemy_get_ai(rat);
	lf_entity_set_yaw(LF_ENTITY(rat), 0.0f);
	g_assert_true(lf_enemy_ai_can_see(ai, a.manager, LF_ENTITY(a.player)));
	lf_entity_set_yaw(LF_ENTITY(rat), 180.0f);
	g_assert_false(lf_enemy_ai_can_see(ai, a.manager, LF_ENTITY(a.player)));
	/* behind, the player is still sensed by the stealth check (DFU) */
	lf_entity_set_position(LF_ENTITY(a.player), near);
	for (i = 0; i < 10; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_true(lf_enemy_ai_get_target(ai) == LF_ENTITY(a.player));
	/* a passive enemy ignores the player */
	lf_enemy_ai_set_target(ai, NULL);
	lf_enemy_set_hostile(rat, FALSE);
	for (i = 0; i < 10; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_null(lf_enemy_ai_get_target(ai));
	/* the dead neither see nor act */
	lf_enemy_set_hostile(rat, TRUE);
	lf_entity_die(LF_ENTITY(rat), NULL);
	lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_cmpint(lf_enemy_ai_get_state(ai), ==, LF_ENEMY_AI_STATE_DEAD);
	g_assert_false(lf_enemy_ai_can_see(ai, a.manager, LF_ENTITY(rat)));
	arena_clear(&a);
}

/*
 * The milestone check: an enemy in a box room finds a stationary player,
 * walks up to melee range and attacks; the hit frame runs the attack
 * formulas against the player.
 */
static void
test_ai_approach_and_attack(void)
{
	Arena a;
	AttackLog log;
	LfEnemy *rat;
	LfEnemyAi *ai;
	gfloat start;
	gfloat feet[3] = { 0.0f, 0.0f, -6.0f };
	gboolean pursued;
	guint i;

	arena_init(&a, FALSE);
	memset(&log, 0, sizeof(log));
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, NULL);
	ai = lf_enemy_get_ai(rat);
	g_signal_connect(ai, "attacked", G_CALLBACK(on_attacked), &log);
	g_signal_connect(a.manager, "sound", G_CALLBACK(on_sound), &log);
	start = gap(LF_ENTITY(rat), LF_ENTITY(a.player));
	g_assert_cmpfloat(start, >, 11.0f);

	/* --- the approach --- */
	pursued = FALSE;
	for (i = 0; i < 6 * 60; i++) {
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
		if (lf_enemy_ai_get_state(ai) == LF_ENEMY_AI_STATE_PURSUING)
			pursued = TRUE;
	}
	g_assert_true(pursued);
	g_assert_true(lf_enemy_ai_get_target(ai) == LF_ENTITY(a.player));
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), <=, LF_ENEMY_AI_MELEE_RANGE + 0.1f);
	/* never through the player */
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), >, 0.5f);
	lf_entity_get_position(LF_ENTITY(rat), feet);
	g_assert_cmpfloat_with_epsilon(feet[1], 0.0f, 0.05f);
	/* it barked on noticing the player */
	g_assert_cmpuint(log.sounds, >=, 1);

	/* --- the attack: the rat attacks by itself on its Speed roll --- */
	g_assert_true(random_works());
	for (i = 0; i < 10 * 60 && log.attacks == 0; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_cmpuint(log.attacks, >=, 1);
	/* DFU EnemySounds.PlayAttackSound: one attack in two is heard */
	for (i = 0; i < 30 * 60 && log.attack_clips == 0; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_cmpuint(log.attack_clips, >=, 1);

	/* a swing at melee range reaches its hit frame and the formulas */
	log.attacks = 0;
	g_assert_true(lf_mobile_billboard_set_state(lf_enemy_get_billboard(rat),
	                                            LF_MOBILE_STATE_PRIMARY_ATTACK, 0));
	for (i = 0; i < 60 && log.attacks == 0; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_cmpuint(log.attacks, ==, 1);
	g_assert_true(log.last_target == LF_ENTITY(a.player));
	/* the player tallies dodging for every attack against them */
	g_assert_cmpint(lf_player_get_skill_uses(a.player, LF_SKILL_DODGING), >=, 1);
	/* hits took health; misses (the attack formulas decide) took none */
	if (log.hits == 0)
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(a.player)), ==, 25);
	else
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(a.player)), <, 25);

	/* a dead player is no target any more */
	lf_entity_die(LF_ENTITY(a.player), NULL);
	for (i = 0; i < 30; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_null(lf_enemy_ai_get_target(ai));
	arena_clear(&a);
}

/* assigns a default one-effect bundle of @key to @host's effects, ticks
 * them once so the flags and concealment of this tick are set */
static void
magic_on(
	LfEntity    *host,
	const gchar *key
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectSettings settings;
	LfEffectManager *effects;

	/* ten rounds, a sure chance (no rounds pass without a session) */
	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_duration(&settings, 10, 0, 1);
	lf_effect_settings_set_chance(&settings, 100, 0, 1);
	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                      LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(spell, "Test Spell");
	lf_effect_bundle_settings_add_effect(spell, key, &settings);
	bundle = lf_effect_bundle_new(spell, host);
	effects = lf_entity_get_effects(host);
	g_assert_nonnull(lf_effect_manager_assign_bundle(effects, bundle,
	                                                 LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS));
	lf_effect_manager_update(effects, 0.0);
}

/*
 * M5: the AI honours magic.  A paralyzed enemy neither notices nor
 * moves; an invisible player is never detected (DFU
 * BlockedByIllusionEffect), so the enemy stays put until the
 * invisibility is gone.
 */
static void
test_ai_magic(void)
{
	Arena a;
	LfEnemy *rat;
	LfEnemyAi *ai;
	gfloat feet[3] = { 0.0f, 0.0f, -6.0f };
	gfloat start;
	guint i;

	/* --- paralysis --- */
	arena_init(&a, FALSE);
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, NULL);
	ai = lf_enemy_get_ai(rat);
	magic_on(LF_ENTITY(rat), LF_EFFECT_KEY_PARALYZE);
	g_assert_true(lf_effect_manager_has_flag(lf_entity_get_effects(LF_ENTITY(rat)),
	                                         LF_ENTITY_EFFECT_FLAGS_PARALYZED));
	start = gap(LF_ENTITY(rat), LF_ENTITY(a.player));
	for (i = 0; i < 4 * 60; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_null(lf_enemy_ai_get_target(ai));
	g_assert_cmpfloat_with_epsilon(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), start, 1e-3f);
	/* free again: it comes */
	lf_effect_manager_clear(lf_entity_get_effects(LF_ENTITY(rat)));
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(rat)), 0.0);
	for (i = 0; i < 6 * 60; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_true(lf_enemy_ai_get_target(ai) == LF_ENTITY(a.player));
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), <, start - 1.0f);
	arena_clear(&a);

	/* --- an invisible player --- */
	arena_init(&a, FALSE);
	feet[0] = 0.0f;
	feet[1] = 0.0f;
	feet[2] = -6.0f;
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, NULL);
	ai = lf_enemy_get_ai(rat);
	magic_on(LF_ENTITY(a.player), "Invisibility-True");
	g_assert_cmpuint((guint)lf_effect_manager_get_concealment(
	                     lf_entity_get_effects(LF_ENTITY(a.player))) &
	                 (guint)LF_CONCEALMENT_INVISIBLE_TRUE, !=, 0);
	start = gap(LF_ENTITY(rat), LF_ENTITY(a.player));
	for (i = 0; i < 4 * 60; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_cmpint(lf_enemy_ai_get_state(ai), !=, LF_ENEMY_AI_STATE_PURSUING);
	g_assert_cmpint(lf_enemy_ai_get_state(ai), !=, LF_ENEMY_AI_STATE_ATTACKING);
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), >, start - 0.5f);
	/* visible again: found */
	lf_effect_manager_clear(lf_entity_get_effects(LF_ENTITY(a.player)));
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(a.player)), 0.0);
	for (i = 0; i < 6 * 60; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_true(lf_enemy_ai_get_target(ai) == LF_ENTITY(a.player));
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), <, start - 1.0f);
	arena_clear(&a);
}

/*
 * M21 (U21.6): a ghost is not seen, heard or followed, even by a foe that
 * sees through invisibility; the foe comes for the living player again.
 */
static void
test_ai_ghost(void)
{
	Arena a;
	LfEnemy *rat;
	LfEnemyAi *ai;
	gfloat feet[3] = { 0.0f, 0.0f, -6.0f };
	gfloat start;
	guint i;

	arena_init(&a, FALSE);
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, NULL);
	ai = lf_enemy_get_ai(rat);
	g_assert_false(lf_spirit_entity_is_ghost(LF_ENTITY(a.player)));
	lf_spirit_entity_set_ghost(LF_ENTITY(a.player), TRUE);
	g_assert_true(lf_spirit_entity_is_ghost(LF_ENTITY(a.player)));
	g_assert_false(lf_spirit_entity_is_ghost(LF_ENTITY(rat)));
	g_assert_false(lf_spirit_entity_is_ghost(NULL));
	start = gap(LF_ENTITY(rat), LF_ENTITY(a.player));
	for (i = 0; i < 4 * 60; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_cmpint(lf_enemy_ai_get_state(ai), !=, LF_ENEMY_AI_STATE_PURSUING);
	g_assert_cmpint(lf_enemy_ai_get_state(ai), !=, LF_ENEMY_AI_STATE_ATTACKING);
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), >, start - 0.5f);

	/* resurrected: found */
	lf_spirit_entity_set_ghost(LF_ENTITY(a.player), FALSE);
	for (i = 0; i < 6 * 60; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_true(lf_enemy_ai_get_target(ai) == LF_ENTITY(a.player));
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), <, start - 1.0f);
	arena_clear(&a);
}

/* classic AI (no enhanced combat AI) walks straight to melee range */
static void
test_ai_classic(void)
{
	Arena a;
	LfEnemy *rat;
	gfloat feet[3] = { 4.0f, 0.0f, -6.0f };
	guint i;

	arena_init(&a, FALSE);
	g_object_set(a.config, "enhancements-enhanced-combat-ai", FALSE, NULL);
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, NULL);
	lf_entity_set_yaw(LF_ENTITY(rat), 300.0f);
	for (i = 0; i < 8 * 60; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(rat)) == LF_ENTITY(a.player));
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), <=, LF_ENEMY_AI_MELEE_RANGE + 0.1f);
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(a.player)), >=, LF_ENEMY_AI_MELEE_RANGE - 0.5f);
	arena_clear(&a);
}

/* a flyer goes for the player's head, without gravity */
static void
test_ai_flyer(void)
{
	Arena a;
	LfEnemy *imp;
	gfloat feet[3] = { 0.0f, 1.5f, -6.0f };
	gfloat after[3];
	guint i;

	arena_init(&a, FALSE);
	imp = lf_entity_manager_spawn_enemy(a.manager, ID_IMP, feet, NULL);
	lf_entity_get_position(LF_ENTITY(imp), after);
	g_assert_cmpfloat(after[1], ==, 1.5f);
	for (i = 0; i < 6 * 60; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_cmpfloat(gap(LF_ENTITY(imp), LF_ENTITY(a.player)), <=, LF_ENEMY_AI_MELEE_RANGE + 0.1f);
	/* it aims its middle at the top of the player (DFU GetDestination:
	 * the target's centre plus half its height) and keeps its feet a
	 * metre off the floor (AttemptMove): feet at 1.8 m - 0.8 m */
	lf_entity_get_position(LF_ENTITY(imp), after);
	g_assert_cmpfloat_with_epsilon(after[1], LF_PLAYER_MOTOR_STANDING_HEIGHT -
	                               LF_MOBILE_BILLBOARD_DEFAULT_HEIGHT * 0.5f, 0.2f);
	arena_clear(&a);
}

/* enemies of different teams fight each other with infighting on */
static void
test_ai_infighting(void)
{
	Arena a;
	LfEnemy *rat;
	LfEnemy *scorpion;
	LfEnemy *rat2;
	gfloat p1[3] = { -3.0f, 0.0f, -8.0f };
	gfloat p2[3] = { 3.0f, 0.0f, -8.0f };
	gfloat p3[3] = { 0.0f, 0.0f, -9.0f };
	gfloat far_away[3] = { 9.0f, 0.0f, 9.0f };
	guint i;

	arena_init(&a, TRUE);
	/* the player is behind the wall, out of reach of the senses */
	lf_entity_set_position(LF_ENTITY(a.player), far_away);
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, p1, NULL);
	scorpion = lf_entity_manager_spawn_enemy(a.manager, ID_SCORPION, p2, NULL);
	lf_entity_set_yaw(LF_ENTITY(rat), 90.0f);
	lf_entity_set_yaw(LF_ENTITY(scorpion), 270.0f);

	g_object_set(a.config, "enhancements-enemy-infighting", TRUE, NULL);
	for (i = 0; i < 20; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(rat)) == LF_ENTITY(scorpion));
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(scorpion)) == LF_ENTITY(rat));

	/* the same team never; without infighting no one */
	rat2 = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, p3, NULL);
	for (i = 0; i < 20; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(rat2)) != LF_ENTITY(rat));
	g_object_set(a.config, "enhancements-enemy-infighting", FALSE, NULL);
	lf_enemy_ai_set_target(lf_enemy_get_ai(rat2), NULL);
	for (i = 0; i < 20; i++)
		lf_entity_manager_update(a.manager, 1.0f / 60.0f);
	g_assert_null(lf_enemy_ai_get_target(lf_enemy_get_ai(rat2)));
	arena_clear(&a);
}

/* ------------------------------------------------------------------ */
/* Manager                                                              */

static void
test_manager_registry(void)
{
	Arena a;
	HookLog log;
	g_autoptr(GError) error = NULL;
	LfEnemy *rat;
	LfEnemy *mage;
	LfEntity *hit;
	gfloat feet[3] = { 2.0f, 1.0f, 0.0f };
	gfloat origin[3] = { 2.0f, 1.0f, -5.0f };
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat distance;
	gfloat offset[3] = { 1.0f, 0.0f, 0.0f };

	arena_init(&a, FALSE);
	hook_log_init(&log, a.hooks);

	/* --- spawning: dynamic ids, on the ground, the hook --- */
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_entity_get_load_id(LF_ENTITY(rat)), ==, LF_ENTITY_DYNAMIC_LOAD_ID_BASE + 1);
	lf_entity_get_position(LF_ENTITY(rat), feet);
	g_assert_cmpfloat_with_epsilon(feet[1], 0.0f, 1e-3f);
	g_assert_cmpuint(count_nick(&log, "entity-spawned"), ==, 1);
	g_assert_false(lf_hook_event_get_boolean(log.last, "restored", FALSE));
	g_assert_cmpint(lf_hook_event_get_int(log.last, "mobile-id", -1), ==, ID_RAT);
	g_assert_cmpstr(lf_hook_event_get_string(log.last, "kind"), ==, "monster");
	mage = lf_entity_manager_spawn_enemy(a.manager, ID_MAGE, origin, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_entity_get_load_id(LF_ENTITY(mage)), ==, LF_ENTITY_DYNAMIC_LOAD_ID_BASE + 2);
	g_assert_null(lf_entity_manager_spawn_enemy(a.manager, 77, feet, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_entity_manager_get_count(a.manager), ==, 2);

	/* --- the hit test: upright cylinders, nearest first --- */
	hit = lf_entity_manager_raycast(a.manager, origin, forward, 20.0f, TRUE, &distance);
	g_assert_true(hit == LF_ENTITY(mage));
	g_assert_cmpfloat_with_epsilon(distance, 0.0f, 1e-4f);
	origin[2] = -3.0f;
	hit = lf_entity_manager_raycast(a.manager, origin, forward, 20.0f, TRUE, &distance);
	g_assert_true(hit == LF_ENTITY(rat));
	g_assert_cmpfloat_with_epsilon(distance, 3.0f - LF_ENEMY_AI_RADIUS, 1e-3f);
	g_assert_null(lf_entity_manager_raycast(a.manager, origin, forward, 2.0f, TRUE, NULL));
	/* from above, through the top cap */
	origin[0] = 2.0f;
	origin[1] = 5.0f;
	origin[2] = 0.0f;
	up[1] = -1.0f;
	hit = lf_entity_manager_raycast(a.manager, origin, up, 10.0f, TRUE, &distance);
	g_assert_true(hit == LF_ENTITY(rat));
	g_assert_cmpfloat_with_epsilon(distance, 5.0f - LF_MOBILE_BILLBOARD_DEFAULT_HEIGHT, 1e-3f);
	/* corpses only when asked */
	lf_entity_die(LF_ENTITY(rat), NULL);
	g_assert_null(lf_entity_manager_raycast(a.manager, origin, up, 10.0f, TRUE, NULL));
	g_assert_true(lf_entity_manager_raycast(a.manager, origin, up, 10.0f, FALSE, NULL) ==
	              LF_ENTITY(rat));
	g_assert_cmpuint(lf_entity_manager_get_alive_count(a.manager), ==, 1);
	g_assert_true(lf_entity_manager_find(a.manager, LF_ENTITY_PLAYER_LOAD_ID) ==
	              LF_ENTITY(a.player));
	g_assert_true(lf_entity_manager_find_nearest(a.manager, feet, 100.0f, TRUE, NULL) ==
	              LF_ENTITY(mage));

	/* --- translation and clearing --- */
	lf_entity_get_position(LF_ENTITY(mage), feet);
	lf_entity_manager_translate(a.manager, offset);
	lf_entity_get_position(LF_ENTITY(mage), origin);
	g_assert_cmpfloat(origin[0], ==, feet[0] + 1.0f);
	lf_entity_manager_clear(a.manager);
	g_assert_cmpuint(lf_entity_manager_get_count(a.manager), ==, 0);
	rat = lf_entity_manager_spawn_enemy(a.manager, ID_RAT, feet, NULL);
	g_assert_cmpuint(lf_entity_get_load_id(LF_ENTITY(rat)), ==, LF_ENTITY_DYNAMIC_LOAD_ID_BASE + 1);

	/* --- without a catalog nothing spawns --- */
	{
		g_autoptr(LfEntityManager) bare = NULL;

		bare = lf_entity_manager_new(a.config, a.hooks, NULL, NULL, a.random);
		g_assert_null(lf_entity_manager_spawn_enemy(bare, ID_RAT, feet, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
		lf_entity_manager_update(bare, 0.1f);
	}
	hook_log_clear(&log);
	arena_clear(&a);
}

/* fall and trap damage reach the player through the hooks */
static void
test_manager_fall_and_traps(void)
{
	Arena a;
	g_autoptr(LfHookEvent) landed = NULL;
	g_autoptr(LfHookEvent) trap = NULL;
	g_autoptr(LfHookEvent) other = NULL;
	LfEntity *player;
	gint health;
	guint i;

	arena_init(&a, FALSE);
	player = LF_ENTITY(a.player);
	lf_entity_set_max_health(player, 500);
	lf_entity_set_health(player, 500);

	landed = lf_hook_event_new(LF_HOOK_PLAYER_LANDED);
	lf_hook_event_set_int(landed, "damage", 7);
	lf_hook_bus_emit(a.hooks, landed);
	g_assert_cmpint(lf_entity_get_health(player), ==, 493);

	/* hurt22: magnitude times the level, every time */
	lf_entity_set_level(player, 3);
	trap = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);
	lf_hook_event_set_string(trap, "action", "hurt22");
	lf_hook_event_set_int(trap, "magnitude", 4);
	lf_hook_event_set_int(trap, "load-id", 99);
	lf_hook_bus_emit(a.hooks, trap);
	g_assert_cmpint(lf_entity_get_health(player), ==, 493 - 12);
	lf_hook_bus_emit(a.hooks, trap);
	g_assert_cmpint(lf_entity_get_health(player), ==, 493 - 24);

	/* hurt21: every twentieth trigger of one object, in [magnitude, index) x level */
	health = lf_entity_get_health(player);
	lf_hook_event_set_string(trap, "action", "hurt21");
	lf_hook_event_set_int(trap, "magnitude", 2);
	lf_hook_event_set_int(trap, "index", 5);
	for (i = 0; i < 21; i++)
		lf_hook_bus_emit(a.hooks, trap);
	g_assert_cmpint(health - lf_entity_get_health(player), >=, 2 * 2 * 3);
	g_assert_cmpint(health - lf_entity_get_health(player), <=, 2 * 4 * 3);

	/* other actions hurt no one */
	health = lf_entity_get_health(player);
	other = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);
	lf_hook_event_set_string(other, "action", "translation");
	lf_hook_event_set_int(other, "magnitude", 40);
	lf_hook_bus_emit(a.hooks, other);
	g_assert_cmpint(lf_entity_get_health(player), ==, health);
	arena_clear(&a);
}

/* --- a world whose dungeon blocks are all the spawn fixture --- */

typedef struct {
	gchar        *root;
	gchar        *arena2;
	LfConfig     *config;
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfMapsFile   *maps;
	LfBlocksFile *blocks;
	LfWorldTime  *clock;
	LfWorld      *world;
	LfLocation   *castle;
} Dungeon;

/* rewrites BLOCKS.BSA with every RDB block replaced by lf_tb_rdb_spawns() */
static void
use_spawn_blocks(const gchar *arena2)
{
	g_autoptr(LfBsaFile) bsa = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(GBytes) out = NULL;
	g_autofree gchar *path = NULL;
	guint i;

	path = g_build_filename(arena2, "BLOCKS.BSA", NULL);
	bsa = lf_bsa_file_new_from_file(path, &error);
	g_assert_no_error(error);
	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (i = 0; i < lf_bsa_file_get_count(bsa); i++) {
		const gchar *name;

		name = lf_bsa_file_get_record_name(bsa, i);
		g_ptr_array_add(names, g_strdup(name));
		if (g_str_has_suffix(name, ".RDB"))
			g_ptr_array_add(records, lf_tb_rdb_spawns());
		else
			g_ptr_array_add(records, lf_bsa_file_get_record(bsa, i));
	}
	out = lf_tw_bsa_names(names->len, (const gchar * const *)names->pdata,
	                      (GBytes * const *)records->pdata);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(out, NULL),
	                                  (gssize)g_bytes_get_size(out), NULL));
}

static void
dungeon_init(Dungeon *d)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *maps = NULL;
	g_autofree gchar *blocks = NULL;
	guint r;
	guint l;

	d->root = g_dir_make_tmp("lf-entities-dungeon-XXXXXX", NULL);
	d->arena2 = lf_tl_make_spaces_world(d->root);
	use_spawn_blocks(d->arena2);
	d->config = lf_config_new();
	g_object_set(d->config, "world-view-distance", 1, NULL);
	d->vfs = lf_vfs_new(d->arena2);
	d->hooks = lf_hook_bus_new();
	d->assets = lf_assets_new(d->vfs, d->hooks);
	maps = g_build_filename(d->arena2, "MAPS.BSA", NULL);
	blocks = g_build_filename(d->arena2, "BLOCKS.BSA", NULL);
	d->maps = lf_maps_file_new_from_file(maps, &error);
	g_assert_no_error(error);
	d->blocks = lf_blocks_file_new_from_file(blocks, &error);
	g_assert_no_error(error);
	d->clock = lf_world_time_new();
	d->world = lf_world_new(d->config, d->hooks, d->assets, d->maps, d->blocks, NULL, d->clock);
	g_assert_true(lf_maps_file_find_location(d->maps, NULL, LF_TS_DUNGEON_NAME, &r, &l, &error));
	g_assert_no_error(error);
	d->castle = lf_maps_file_get_location(d->maps, r, l, &error);
	g_assert_no_error(error);
}

static void
dungeon_clear(Dungeon *d)
{
	g_clear_pointer(&d->castle, lf_location_unref);
	g_clear_object(&d->world);
	g_clear_object(&d->clock);
	g_clear_object(&d->blocks);
	g_clear_object(&d->maps);
	g_clear_object(&d->assets);
	g_clear_object(&d->hooks);
	g_clear_object(&d->vfs);
	g_clear_object(&d->config);
	lf_td_rm_rf(d->root);
	g_free(d->root);
	g_free(d->arena2);
}

/* the enemy of @manager with mobile id @id, NULL when none */
static LfEnemy *
enemy_by_mobile(
	LfEntityManager *manager,
	gint             id
){
	guint i;

	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(manager, i);
		if (LF_IS_ENEMY(entity) && lf_enemy_get_mobile_id(LF_ENEMY(entity)) == id)
			return LF_ENEMY(entity);
	}
	return NULL;
}

/*
 * The synthetic RDB places a fixed imp and a random enemy: entering the
 * dungeon spawns both with the markers' load ids; re-entering restores
 * their records (the dead stay corpses); a save restores the remembered
 * spaces.
 */
static void
test_manager_dungeon_spawns(void)
{
	Dungeon d;
	HookLog log;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEntityManager) manager = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autofree gchar *key = NULL;
	LfScene *scene;
	LfEnemy *imp;
	LfEnemy *rat;
	guint64 imp_id;
	guint64 rat_id;
	const LfSceneSpawn *spawn;
	gfloat feet[3];
	guint i;

	dungeon_init(&d);
	hook_log_init(&log, d.hooks);
	catalog = make_catalog();
	random = lf_random_new(5);
	manager = lf_entity_manager_new(d.config, d.hooks, d.world, catalog, random);
	player = lf_player_new("Delver", NULL);
	lf_entity_manager_set_player(manager, player);
	g_assert_true(lf_entity_manager_get_world(manager) == d.world);
	g_assert_true(lf_entity_manager_get_collision_world(manager) == lf_world_get_collision(d.world));

	/* --- entering spawns the fixed imp and the random rat --- */
	g_assert_true(lf_world_enter_dungeon(d.world, d.castle, FALSE, &error));
	g_assert_no_error(error);
	scene = lf_world_get_scene(d.world);
	g_assert_cmpuint(lf_scene_get_spawn_count(scene), >=, 4);
	imp = enemy_by_mobile(manager, ID_IMP);
	rat = enemy_by_mobile(manager, ID_RAT);
	g_assert_nonnull(imp);
	g_assert_nonnull(rat);
	g_assert_cmpuint(lf_entity_manager_get_count(manager) % 2, ==, 0);
	g_assert_cmpuint(count_nick(&log, "entity-spawned"), ==, lf_entity_manager_get_count(manager));

	/* the markers' load ids and positions */
	imp_id = lf_entity_get_load_id(LF_ENTITY(imp));
	rat_id = lf_entity_get_load_id(LF_ENTITY(rat));
	for (i = 0; i < lf_scene_get_spawn_count(scene); i++) {
		spawn = lf_scene_get_spawn(scene, i);
		if (spawn->load_id == imp_id) {
			g_assert_cmpint(spawn->kind, ==, LF_SPAWN_KIND_FIXED_ENEMY);
			lf_entity_get_position(LF_ENTITY(imp), feet);
			/* flyers stay at the marker */
			g_assert_cmpfloat(feet[1], ==, spawn->position[1]);
			g_assert_cmpfloat(feet[0], ==, spawn->position[0]);
		}
		if (spawn->load_id == rat_id)
			g_assert_cmpint(spawn->kind, ==, LF_SPAWN_KIND_RANDOM_ENEMY);
	}
	g_assert_true(lf_entity_manager_find(manager, imp_id) == LF_ENTITY(imp));

	/* --- the dead stay dead on the next visit; the living are restored --- */
	lf_entity_die(LF_ENTITY(rat), NULL);
	lf_entity_set_health(LF_ENTITY(imp), 3);
	g_ptr_array_set_size(log.nicks, 0);
	g_assert_true(lf_world_enter_dungeon(d.world, d.castle, FALSE, &error));
	g_assert_no_error(error);
	rat = LF_ENEMY(lf_entity_manager_find(manager, rat_id));
	imp = LF_ENEMY(lf_entity_manager_find(manager, imp_id));
	g_assert_nonnull(rat);
	g_assert_nonnull(imp);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_true(lf_mobile_billboard_is_corpse(lf_enemy_get_billboard(rat)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(imp)), ==, 3);
	g_assert_true(lf_hook_event_get_boolean(log.last, "restored", FALSE));

	/* a script spawn is remembered too */
	feet[0] = 0.0f;
	feet[1] = 1.0f;
	feet[2] = 0.0f;
	g_assert_nonnull(lf_entity_manager_spawn_enemy(manager, ID_SCORPION, feet, NULL));

	/* --- save state: every space, the active one refreshed --- */
	state = lf_entity_manager_save_state(manager);
	key = lf_world_get_space_key(d.world);
	{
		g_autoptr(GVariant) spaces = g_variant_lookup_value(state, "spaces", G_VARIANT_TYPE_VARDICT);
		g_autoptr(GVariant) records = NULL;

		g_assert_nonnull(spaces);
		records = g_variant_lookup_value(spaces, key, G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(records);
		g_assert_cmpuint(g_variant_n_children(records), ==, lf_entity_manager_get_count(manager));
	}

	/* --- restore: the imp lives again at its saved health --- */
	lf_entity_die(LF_ENTITY(imp), NULL);
	g_assert_true(lf_entity_manager_restore_state(manager, state, NULL, &error));
	g_assert_no_error(error);
	imp = LF_ENEMY(lf_entity_manager_find(manager, imp_id));
	g_assert_false(lf_entity_is_dead(LF_ENTITY(imp)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(imp)), ==, 3);
	g_assert_true(lf_entity_is_dead(lf_entity_manager_find(manager, rat_id)));
	g_assert_nonnull(enemy_by_mobile(manager, ID_SCORPION));

	/* --- broken states change nothing --- */
	{
		g_autoptr(GVariant) bad = NULL;
		guint before;

		before = lf_entity_manager_get_count(manager);
		bad = g_variant_ref_sink(g_variant_new_parsed(
			"{'next-dynamic-id': <uint64 18446462598732840961>, "
			"'spaces': <{'dungeon:1,1': <{'12': <{'mobile-id': <0>}>}>}>}"));
		g_assert_false(lf_entity_manager_restore_state(manager, bad, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&bad, g_variant_unref);
		bad = g_variant_ref_sink(g_variant_new_parsed("{'spaces': <@a{sv} {}>}"));
		g_assert_false(lf_entity_manager_restore_state(manager, bad, NULL, &error));
		g_clear_error(&error);
		g_assert_cmpuint(lf_entity_manager_get_count(manager), ==, before);
		g_assert_false(lf_entity_is_dead(LF_ENTITY(imp)));
	}

	/* --- clear forgets everything; re-entering spawns fresh --- */
	lf_entity_manager_clear(manager);
	g_assert_cmpuint(lf_entity_manager_get_count(manager), ==, 0);
	g_assert_true(lf_world_enter_dungeon(d.world, d.castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_false(lf_entity_is_dead(lf_entity_manager_find(manager, rat_id)));
	g_assert_null(enemy_by_mobile(manager, ID_SCORPION));

	/* the same seed gives the same enemies */
	{
		g_autoptr(LfEntityManager) second = NULL;
		g_autoptr(LfRandom) same = lf_random_new(5);

		second = lf_entity_manager_new(d.config, d.hooks, d.world, catalog, same);
		g_assert_true(lf_world_enter_dungeon(d.world, d.castle, FALSE, &error));
		g_assert_cmpuint(lf_entity_manager_get_count(second), ==, lf_entity_manager_get_count(manager));
		for (i = 0; i < lf_entity_manager_get_count(manager); i++)
			g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(lf_entity_manager_get_entity(second, i))),
			                ==,
			                lf_enemy_get_mobile_id(LF_ENEMY(lf_entity_manager_get_entity(manager, i))));
	}

	hook_log_clear(&log);
	g_clear_object(&manager);
	dungeon_clear(&d);
}

/* ------------------------------------------------------------------ */
/* Script API                                                           */

/* the gaps unit: a spawn filter that turns every marker's enemy into the fish */
static gint
fish_filter(
	LfEntityManager    *manager,
	const LfSceneSpawn *spawn,
	gint                mobile_id,
	gpointer            user_data
){
	guint *calls;

	(void)manager;
	(void)spawn;
	calls = (guint *)user_data;
	(*calls)++;
	/* the fixed imp (a dry flyer) becomes a fish; a fish stays what it is */
	return mobile_id == ID_FISH ? mobile_id : ID_FISH;
}

/*
 * The gaps unit (G6): lf_entity_manager_set_spawn_filter() changes what a
 * marker builds, keeping its load id; an aquatic replacement is built
 * where the feature owns the water (the drowned dungeons), the next visit
 * without the filter builds the marker's own enemy again.
 */
static void
test_manager_spawn_filter(void)
{
	Dungeon d;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEntityManager) manager = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfEnemy *fish;
	guint64 imp_id;
	guint calls;
	guint i;

	dungeon_init(&d);
	catalog = make_catalog();
	random = lf_random_new(5);
	manager = lf_entity_manager_new(d.config, d.hooks, d.world, catalog, random);
	player = lf_player_new("Delver", NULL);
	lf_entity_manager_set_player(manager, player);

	/* --- unfiltered: the marker's imp, no fish (no water here) --- */
	g_assert_true(lf_world_enter_dungeon(d.world, d.castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_nonnull(enemy_by_mobile(manager, ID_IMP));
	g_assert_null(enemy_by_mobile(manager, ID_FISH));
	imp_id = lf_entity_get_load_id(LF_ENTITY(enemy_by_mobile(manager, ID_IMP)));
	lf_entity_manager_clear(manager);

	/* --- filtered: every marker builds the fish, with the marker's load id --- */
	calls = 0;
	lf_entity_manager_set_spawn_filter(manager, fish_filter, &calls);
	g_assert_true(lf_world_enter_dungeon(d.world, d.castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(calls, >=, 2);
	g_assert_null(enemy_by_mobile(manager, ID_IMP));
	fish = enemy_by_mobile(manager, ID_FISH);
	g_assert_nonnull(fish);
	g_assert_true(lf_entity_manager_find(manager, imp_id) != NULL);
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(manager, i);
		if (LF_IS_ENEMY(entity))
			g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(entity)), ==, ID_FISH);
	}

	/* --- cleared: the next fresh visit builds the marker's own enemy --- */
	lf_entity_manager_set_spawn_filter(manager, NULL, NULL);
	lf_entity_manager_clear(manager);
	calls = 0;
	g_assert_true(lf_world_enter_dungeon(d.world, d.castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(calls, ==, 0);
	g_assert_nonnull(enemy_by_mobile(manager, ID_IMP));
	g_assert_null(enemy_by_mobile(manager, ID_FISH));
	dungeon_clear(&d);
}

static void
test_script_api(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	GValue value = G_VALUE_INIT;
	gfloat feet[3] = { 1.0f, 2.0f, 3.0f };

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	host = lf_mod_host_new(world.config, world.hooks, NULL);
	lf_mod_host_set_session(host, session);

	/* one enemy in the session's manager */
	catalog = make_catalog();
	random = lf_random_new(2);
	rat = lf_enemy_new(catalog, ID_RAT, LF_MOBILE_GENDER_UNSPECIFIED, 1, random, NULL);
	lf_entity_set_load_id(LF_ENTITY(rat), 4242);
	lf_entity_set_position(LF_ENTITY(rat), feet);
	lf_entity_set_max_health(LF_ENTITY(rat), 10);
	lf_entity_set_health(LF_ENTITY(rat), 10);
	lf_entity_manager_add(lf_session_get_entities(session), LF_ENTITY(rat));

	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "entity.lua", NULL);
	g_assert_true(g_file_set_contents(path,
		"n = lf.entity.count()\n"
		"id = lf.entity.id(0)\n"
		"me = lf.entity.player()\n"
		"name = lf.entity.name(id)\n"
		"kind = lf.entity.kind(id) .. '/' .. lf.entity.kind(me)\n"
		"mobile = lf.entity.mobile_id(id)\n"
		"hp = lf.entity.health(id) .. '/' .. lf.entity.max_health(id)\n"
		"pos = lf.entity.x(id) + lf.entity.y(id) + lf.entity.z(id)\n"
		"near = lf.entity.nearest(true)\n"
		"state = lf.entity.ai_state(id)\n"
		"none = lf.entity.ai_state(me) == nil\n"
		"hit = lf.entity.damage(id, 4)\n"
		"after = lf.entity.health(id)\n"
		"lf.entity.kill(id)\n"
		"dead = lf.entity.is_dead(id)\n"
		"near_alive = lf.entity.nearest(true) == nil and lf.entity.nearest() == id\n"
		"level = lf.entity.level()\n"
		"str = lf.entity.attribute('strength')\n"
		"skill = lf.entity.skill('hand-to-hand')\n"
		"bad = not pcall(lf.entity.name, '99') and not pcall(lf.entity.id, 5)\n"
		"bad_names = not pcall(lf.entity.attribute, 'charm') and not pcall(lf.entity.skill, 'none')\n"
		"bad_damage = not pcall(lf.entity.damage, id, -1)\n"
		"no_spawn = not pcall(lf.entity.spawn, 0, 0, 0, 0)\n",
		-1, NULL));
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));

#define CHECK_STRING(var, expected) \
	G_STMT_START { \
		g_assert_true(lrg_scripting_get_global(scripting, var, &value, &error)); \
		g_assert_no_error(error); \
		g_assert_cmpstr(g_value_get_string(&value), ==, expected); \
		g_value_unset(&value); \
	} G_STMT_END
#define CHECK_TRUE(var) \
	G_STMT_START { \
		g_assert_true(lrg_scripting_get_global(scripting, var, &value, &error)); \
		g_assert_no_error(error); \
		g_assert_true(g_value_get_boolean(&value)); \
		g_value_unset(&value); \
	} G_STMT_END
#define CHECK_NUMBER(var, expected) \
	G_STMT_START { \
		gdouble number; \
		g_assert_true(lrg_scripting_get_global(scripting, var, &value, &error)); \
		g_assert_no_error(error); \
		number = G_VALUE_HOLDS_DOUBLE(&value) ? g_value_get_double(&value) : \
		         (gdouble)g_value_get_int64(&value); \
		g_assert_cmpfloat_with_epsilon(number, expected, 1e-4); \
		g_value_unset(&value); \
	} G_STMT_END

	CHECK_NUMBER("n", 1.0);
	CHECK_STRING("id", "4242");
	CHECK_STRING("me", "1");
	CHECK_STRING("name", "Enemy 0");
	CHECK_STRING("kind", "monster/player");
	CHECK_NUMBER("mobile", 0.0);
	CHECK_STRING("hp", "10/10");
	CHECK_NUMBER("pos", 6.0);
	CHECK_STRING("near", "4242");
	CHECK_STRING("state", "idle");
	CHECK_TRUE("none");
	CHECK_NUMBER("hit", 4.0);
	CHECK_NUMBER("after", 6.0);
	CHECK_TRUE("dead");
	CHECK_TRUE("near_alive");
	CHECK_NUMBER("level", (gdouble)lf_entity_get_level(LF_ENTITY(lf_session_get_player(session))));
	CHECK_NUMBER("str", (gdouble)lf_entity_get_attribute(LF_ENTITY(lf_session_get_player(session)),
	                                                     LF_ATTRIBUTE_STRENGTH));
	CHECK_NUMBER("skill", (gdouble)lf_entity_get_skill(LF_ENTITY(lf_session_get_player(session)),
	                                                   LF_SKILL_HAND_TO_HAND));
	CHECK_TRUE("bad");
	CHECK_TRUE("bad_names");
	CHECK_TRUE("bad_damage");
	CHECK_TRUE("no_spawn");
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));

#undef CHECK_STRING
#undef CHECK_TRUE
#undef CHECK_NUMBER

	g_clear_object(&host);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint   argc,
	gchar *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/entities/catalog/build", test_catalog_build);
	g_test_add_func("/entities/catalog/invalid", test_catalog_invalid);
	g_test_add_func("/entities/catalog/random-encounter", test_catalog_random_encounter);
	g_test_add_func("/entities/catalog/builtin", test_catalog_builtin);
	g_test_add_func("/entities/enemy/new", test_enemy_new);
	g_test_add_func("/entities/entity/damage-and-death", test_entity_damage_and_death);
	g_test_add_func("/entities/entity/save-restore", test_entity_save_restore);
	g_test_add_func("/entities/player/quick-and-levels", test_player_quick_and_levels);
	g_test_add_func("/entities/billboard/orientation", test_billboard_orientation);
	g_test_add_func("/entities/billboard/animation", test_billboard_animation);
	g_test_add_func("/entities/billboard/records", test_billboard_records);
	g_test_add_func("/entities/ai/senses", test_ai_senses);
	g_test_add_func("/entities/ai/approach-and-attack", test_ai_approach_and_attack);
	g_test_add_func("/entities/ai/classic", test_ai_classic);
	g_test_add_func("/entities/ai/flyer", test_ai_flyer);
	g_test_add_func("/entities/ai/infighting", test_ai_infighting);
	g_test_add_func("/entities/ai/magic", test_ai_magic);
	g_test_add_func("/entities/ai/ghost", test_ai_ghost);
	g_test_add_func("/entities/manager/registry", test_manager_registry);
	g_test_add_func("/entities/manager/fall-and-traps", test_manager_fall_and_traps);
	g_test_add_func("/entities/manager/dungeon-spawns", test_manager_dungeon_spawns);
	g_test_add_func("/entities/manager/spawn-filter", test_manager_spawn_filter);
	g_test_add_func("/entities/script/api", test_script_api);
	return g_test_run();
}
