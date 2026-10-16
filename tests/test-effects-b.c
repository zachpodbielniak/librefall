/*
 * test-effects-b.c - the Alteration, Illusion, Mysticism and Thaumaturgy
 *                    effects (U5.2b)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every effect class of the four schools: registration and properties,
 * the constant flags and concealment, the incumbents and their stacking,
 * Shield and Soul Trap through the damage hook, elemental resistance,
 * spell reflection and resistance, charm and pacify, the choice effects
 * (Create Item, Dispel Magic, Teleport, Identify), Lock and Open on
 * action doors, the detect effects, the spell lights, and the player
 * motor reading the flags.  Managers run without a session unless a test
 * needs the world (a synthetic one, lf-test-session).
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "magic/effects/lf-effects-b-private.h"
#include "magic/effects/lf-effects-c-private.h"

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-interact.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-session.h"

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

/* DFU mobile ids (MonsterCareers / ClassCareers) */
#define RAT              (0)
#define ORC              (7)
#define SKELETON         (15)
#define FIRE_DAEDRA      (26)
#define MAGE             (128)

#define TICK             (1.0 / 60.0)

/* ------------------------------------------------------------------ */
/* helpers                                                             */

/* a player with health, spell points and (optionally) a hook bus */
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

/* settings: duration base + 0, chance 100 % (or @chance), magnitude m-m */
static void
make_settings(
	LfEffectSettings *settings,
	gint              duration,
	gint              chance,
	gint              magnitude
){
	lf_effect_settings_init_default(settings);
	lf_effect_settings_set_duration(settings, duration, 0, 1);
	lf_effect_settings_set_chance(settings, chance, 0, 1);
	lf_effect_settings_set_magnitude(settings, magnitude, magnitude, 0, 0, 1);
}

/* a spell bundle of one effect */
static LfEffectBundle *
make_bundle(
	LfEntity               *caster,
	LfEffectTarget          target,
	const gchar            *key,
	const LfEffectSettings *settings
){
	g_autoptr(LfEffectBundleSettings) bundle = NULL;

	bundle = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, target, LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(bundle, key);
	lf_effect_bundle_settings_add_effect(bundle, key, settings);
	return lf_effect_bundle_new(bundle, caster);
}

/* assigns @key from @caster to @host without saving throws */
static LfLiveBundle *
cast_on(
	LfEntity    *caster,
	LfEntity    *host,
	const gchar *key,
	gint         duration,
	gint         chance,
	gint         magnitude
){
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectSettings settings;

	make_settings(&settings, duration, chance, magnitude);
	bundle = make_bundle(caster, caster == host ? LF_EFFECT_TARGET_CASTER : LF_EFFECT_TARGET_TOUCH,
	                     key, &settings);
	return lf_effect_manager_assign_bundle(lf_entity_get_effects(host), bundle,
	                                       LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
}

/* the process-wide enemy catalog of the built-in tables */
static LfEnemyCatalog *
catalog(void)
{
	static LfEnemyCatalog *shared = NULL;

	if (shared == NULL) {
		g_autoptr(GError) error = NULL;
		LfTables *tables;

		tables = lf_tables_get_default();
		shared = lf_enemy_catalog_new(tables, NULL, NULL, &error);
		g_assert_no_error(error);
	}
	return shared;
}

static LfEnemy *
make_enemy(
	gint       mobile_id,
	LfHookBus *hooks
){
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;

	random = lf_random_new(7);
	enemy = lf_enemy_new(catalog(), mobile_id, LF_MOBILE_GENDER_MALE, 1, random, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	lf_entity_set_max_health(LF_ENTITY(enemy), 40);
	lf_entity_set_health(LF_ENTITY(enemy), 40);
	if (hooks != NULL)
		lf_entity_set_hook_bus(LF_ENTITY(enemy), hooks);
	return enemy;
}

/* runs @n magic rounds and a constant-effect tick */
static void
rounds(
	LfEffectManager *manager,
	guint            n
){
	guint i;

	for (i = 0; i < n; i++)
		lf_effect_manager_magic_round(manager);
	lf_effect_manager_update(manager, TICK);
}

/* an item of a template index from the synthetic FALL.EXE */
static LfItem *
template_item(
	LfItemTemplateTable *templates,
	gint                 template_index
){
	g_autoptr(GError) error = NULL;
	LfItemGroup group;
	gint group_index;
	LfItem *item;

	group = lf_item_template_table_get_group(templates, template_index, &group_index);
	g_assert_cmpint(group, !=, LF_ITEM_GROUP_NONE);
	item = lf_item_new(templates, group, group_index, &error);
	g_assert_no_error(error);
	return item;
}

/* a new game in the synthetic world (dungeon start), the player ready */
typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfPlayer  *player;
	LfEffectManager *manager;
} Game;

static void
game_setup(Game *game)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&game->world);
	lf_tm_add_m3_data(game->world.arena2);
	lf_tm5_add_m5_data(game->world.arena2);
	game->session = lf_ts_world_new_session(&game->world);
	options = lf_new_game_options_new();
	g_assert_true(lf_new_game_start(game->session, options, &error));
	g_assert_no_error(error);
	game->player = lf_session_get_player(game->session);
	g_assert_nonnull(game->player);
	game->manager = lf_entity_get_effects(LF_ENTITY(game->player));
	g_assert_true(lf_effect_manager_get_session(game->manager) == game->session);
	lf_entity_set_magicka(LF_ENTITY(game->player),
	                      lf_entity_get_max_magicka(LF_ENTITY(game->player)));
}

static void
game_teardown(Game *game)
{
	game->player = NULL;
	game->manager = NULL;
	g_clear_object(&game->session);
	lf_ts_world_teardown(&game->world);
}

/* ------------------------------------------------------------------ */
/* registration                                                        */

typedef struct {
	const gchar *key;
	guint        group;
	guint        subgroup;
	LfSkill      skill;
	gint         spellmaker_text;
} KeyRow;

static const KeyRow key_rows[] = {
	/* Alteration */
	{ "Climbing", 28, 255, LF_SKILL_ALTERATION, 1578 },
	{ "ElementalResistance-Fire", 8, 0, LF_SKILL_ALTERATION, 1527 },
	{ "ElementalResistance-Frost", 8, 1, LF_SKILL_ALTERATION, 1528 },
	{ "ElementalResistance-Poison", 8, 2, LF_SKILL_ALTERATION, 1529 },
	{ "ElementalResistance-Shock", 8, 3, LF_SKILL_ALTERATION, 1530 },
	{ "ElementalResistance-Magicka", 8, 4, LF_SKILL_ALTERATION, 1531 },
	{ "Jumping", 27, 255, LF_SKILL_ALTERATION, 1577 },
	{ "Paralyze", 0, 255, LF_SKILL_ALTERATION, 1502 },
	{ "Shield", 35, 255, LF_SKILL_ALTERATION, 1590 },
	{ "Slowfall", 25, 255, LF_SKILL_ALTERATION, 1575 },
	{ "WaterBreathing", 30, 255, LF_SKILL_ALTERATION, 1582 },
	/* Illusion */
	{ "Chameleon-Normal", 23, 0, LF_SKILL_ILLUSION, 1571 },
	{ "Chameleon-True", 23, 1, LF_SKILL_ILLUSION, 1572 },
	{ "Invisibility-Normal", 13, 0, LF_SKILL_ILLUSION, 1560 },
	{ "Invisibility-True", 13, 1, LF_SKILL_ILLUSION, 1561 },
	{ "Light", 15, 255, LF_SKILL_ILLUSION, 1563 },
	{ "MorphSelf", 29, 255, LF_SKILL_ILLUSION, 1579 },
	{ "Shadow-Normal", 24, 0, LF_SKILL_ILLUSION, 1573 },
	{ "Shadow-True", 24, 1, LF_SKILL_ILLUSION, 1574 },
	/* Mysticism */
	{ "ComprehendLanguages", 44, 255, LF_SKILL_MYSTICISM, 1605 },
	{ "CreateItem", 2, 255, LF_SKILL_MYSTICISM, 1507 },
	{ "Dispel-Magic", 6, 0, LF_SKILL_MYSTICISM, 1516 },
	{ "Dispel-Undead", 6, 1, LF_SKILL_MYSTICISM, 1517 },
	{ "Dispel-Daedra", 6, 2, LF_SKILL_MYSTICISM, 1518 },
	{ "Lock", 16, 255, LF_SKILL_MYSTICISM, 1564 },
	{ "Open", 17, 255, LF_SKILL_MYSTICISM, 1565 },
	{ "Silence", 19, 255, LF_SKILL_MYSTICISM, 1567 },
	{ "SoulTrap", 12, 255, LF_SKILL_MYSTICISM, 1603 },
	{ "Teleport-Effect", 43, 255, LF_SKILL_MYSTICISM, 1602 },
	/* Thaumaturgy */
	{ "Charm", 34, 255, LF_SKILL_THAUMATURGY, 1589 },
	{ "Detect-Magic", 39, 0, LF_SKILL_THAUMATURGY, 1596 },
	{ "Detect-Enemy", 39, 1, LF_SKILL_THAUMATURGY, 1597 },
	{ "Detect-Treasure", 39, 2, LF_SKILL_THAUMATURGY, 1598 },
	{ "Identify", 40, 255, LF_SKILL_THAUMATURGY, 1599 },
	{ "Levitate", 14, 255, LF_SKILL_THAUMATURGY, 1562 },
	{ "Pacify-Animal", 33, 0, LF_SKILL_THAUMATURGY, 1585 },
	{ "Pacify-Undead", 33, 1, LF_SKILL_THAUMATURGY, 1586 },
	{ "Pacify-Humanoid", 33, 2, LF_SKILL_THAUMATURGY, 1587 },
	{ "Pacify-Daedra", 33, 3, LF_SKILL_THAUMATURGY, 1588 },
	{ "SpellReflection", 21, 255, LF_SKILL_THAUMATURGY, 1569 },
	{ "SpellResistance", 22, 255, LF_SKILL_THAUMATURGY, 1570 },
	{ "WaterWalking", 31, 255, LF_SKILL_THAUMATURGY, 1583 }
};

static void
test_registry(void)
{
	LfEffectRegistry *registry;
	LfEffect *template;
	const LfEffectProperties *props;
	guint i;

	registry = lf_effect_registry_get_default();
	for (i = 0; i < G_N_ELEMENTS(key_rows); i++) {
		LfEffect *by_classic;
		gint classic;

		template = lf_effect_registry_get_template(registry, key_rows[i].key);
		g_assert_nonnull(template);
		props = lf_effect_get_properties(template);
		g_assert_cmpstr(props->key, ==, key_rows[i].key);
		classic = lf_magic_make_classic_key(key_rows[i].group, key_rows[i].subgroup,
		                                    LF_MAGIC_FAMILY_SPELLS);
		g_assert_cmpint(props->classic_key, ==, classic);
		g_assert_cmpint(props->magic_skill, ==, key_rows[i].skill);
		g_assert_cmpint(props->spellmaker_text, ==, key_rows[i].spellmaker_text);
		g_assert_cmpint(props->spellbook_text, ==, key_rows[i].spellmaker_text - 300);
		g_assert_cmpstr(lf_effect_registry_get_owner(registry, key_rows[i].key), ==, "builtin");
		by_classic = lf_effect_registry_get_template_by_classic_key(registry, classic);
		g_assert_nonnull(by_classic);
		g_assert_cmpstr(lf_effect_get_key(by_classic), ==, key_rows[i].key);
	}

	/* names, flags and costs as DFU's SetProperties */
	template = lf_effect_registry_get_template(registry, "Shield");
	props = lf_effect_get_properties(template);
	g_assert_true(props->support_duration && props->support_magnitude && !props->support_chance);
	g_assert_cmpfloat(props->magnitude_costs.cost_a, ==, 80.0f);
	g_assert_cmpfloat(props->magnitude_costs.cost_b, ==, 60.0f);
	g_assert_cmpstr(props->group_name, ==, "Shield");

	template = lf_effect_registry_get_template(registry, "ElementalResistance-Magicka");
	props = lf_effect_get_properties(template);
	g_assert_cmpstr(props->group_name, ==, "Elemental Resistance");
	g_assert_cmpstr(props->subgroup_name, ==, "Magicka");
	g_assert_cmpint(lf_effect_get_variant_count(template), ==, 5);
	g_assert_cmpint(lf_effect_get_current_variant(template), ==, 4);
	g_assert_true((props->allowed_stations & LF_MAGIC_STATION_POTION_MAKER) != 0);

	template = lf_effect_registry_get_template(registry, "Lock");
	props = lf_effect_get_properties(template);
	g_assert_cmpfloat(props->chance_costs.offset_gold, ==, 120.0f);
	g_assert_false(props->show_spell_icon);

	template = lf_effect_registry_get_template(registry, "Pacify-Animal");
	g_assert_cmpfloat(lf_effect_get_properties(template)->chance_costs.offset_gold, ==, 160.0f);
	template = lf_effect_registry_get_template(registry, "Pacify-Daedra");
	g_assert_cmpfloat(lf_effect_get_properties(template)->chance_costs.cost_b, ==, 120.0f);

	template = lf_effect_registry_get_template(registry, "Detect-Treasure");
	g_assert_cmpfloat(lf_effect_get_properties(template)->duration_costs.offset_gold, ==, 160.0f);

	template = lf_effect_registry_get_template(registry, "Chameleon-True");
	props = lf_effect_get_properties(template);
	g_assert_cmpstr(props->display_name, ==, "Chameleon (True)");
	g_assert_cmpint(props->allowed_stations, ==, LF_MAGIC_STATION_SPELLMAKER);

	template = lf_effect_registry_get_template(registry, "Open");
	g_assert_cmpint(lf_effect_get_properties(template)->chance_function, ==,
	                LF_CHANCE_FUNCTION_CUSTOM);
	g_assert_true(LF_IS_INCUMBENT_EFFECT(template));

	/* Mage Light: five variants, no station, no classic key */
	for (i = 0; i < 5; i++) {
		static const gchar *const keys[] = {
			"MageLight-Inferno", "MageLight-Rime", "MageLight-Venom", "MageLight-Storm",
			"MageLight-Arcane"
		};

		template = lf_effect_registry_get_template(registry, keys[i]);
		g_assert_nonnull(template);
		g_assert_cmpint(lf_effect_get_properties(template)->allowed_stations, ==, 0);
		g_assert_cmpint(lf_effect_get_properties(template)->classic_key, ==, 0);
	}

	/* Morph Self and Teleport cost the fudge cost, show no icon */
	template = lf_effect_registry_get_template(registry, "MorphSelf");
	g_assert_false(lf_effect_get_properties(template)->show_spell_icon);
	g_assert_cmpint(lf_effect_get_properties(template)->allowed_stations, ==, 0);
}

/* ------------------------------------------------------------------ */
/* the constant flags                                                  */

typedef struct {
	const gchar         *key;
	LfEntityEffectFlags  flag;
} FlagRow;

static void
test_flags(void)
{
	static const FlagRow rows[] = {
		{ "Climbing", LF_ENTITY_EFFECT_FLAGS_ENHANCED_CLIMBING },
		{ "Jumping", LF_ENTITY_EFFECT_FLAGS_ENHANCED_JUMPING },
		{ "Slowfall", LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING },
		{ "WaterBreathing", LF_ENTITY_EFFECT_FLAGS_WATER_BREATHING },
		{ "WaterWalking", LF_ENTITY_EFFECT_FLAGS_WATER_WALKING },
		{ "Levitate", LF_ENTITY_EFFECT_FLAGS_LEVITATING },
		{ "Silence", LF_ENTITY_EFFECT_FLAGS_SILENCED }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(rows); i++) {
		g_autoptr(LfPlayer) player = NULL;
		LfEffectManager *manager;
		LfLiveBundle *live;
		LfEffect *effect;

		player = make_player(NULL);
		manager = lf_entity_get_effects(LF_ENTITY(player));

		/* 3 rounds; the landing round takes one */
		live = cast_on(LF_ENTITY(player), LF_ENTITY(player), rows[i].key, 3, 100, 0);
		g_assert_nonnull(live);
		lf_effect_manager_update(manager, TICK);
		g_assert_true(lf_effect_manager_has_flag(manager, rows[i].flag));
		effect = lf_effect_manager_find_incumbent(manager, rows[i].key);
		g_assert_nonnull(effect);
		g_assert_cmpint(lf_effect_get_rounds_remaining(effect), ==, 2);

		/* a second cast stacks its 3 rounds onto the incumbent (DFU AddState) */
		g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(player), rows[i].key, 3, 100, 0));
		g_assert_cmpint(lf_effect_get_rounds_remaining(effect), ==, 5);
		g_assert_cmpuint(cast_bundle_count(manager), ==, 1);

		/* the flag drops by itself once the effect is gone */
		rounds(manager, 5);
		g_assert_true(lf_effect_manager_has_flag(manager, rows[i].flag));
		rounds(manager, 1);
		g_assert_cmpuint(cast_bundle_count(manager), ==, 0);
		g_assert_false(lf_effect_manager_has_flag(manager, rows[i].flag));
	}
}

/* Paralyze: other targets, immunity, the flag, aggro on a player's cast */
static void
test_paralyze(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(LfPlayer) immune = NULL;
	LfEffectManager *manager;

	player = make_player(NULL);
	enemy = make_enemy(RAT, NULL);
	lf_enemy_set_hostile(enemy, FALSE);
	manager = lf_entity_get_effects(LF_ENTITY(enemy));

	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(enemy), LF_EFFECT_KEY_PARALYZE, 5, 100,
	                         0));
	lf_effect_manager_update(manager, TICK);
	g_assert_true(lf_effect_manager_has_flag(manager, LF_ENTITY_EFFECT_FLAGS_PARALYZED));
	/* DFU PlayerAggro: the player's spell makes the enemy hostile */
	g_assert_true(lf_enemy_is_hostile(enemy));

	/* chance 0: the on-cast chance fails, nothing lands */
	immune = make_player(NULL);
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(immune), LF_EFFECT_KEY_PARALYZE, 5, 0, 0));
}

/* ------------------------------------------------------------------ */
/* elemental resistance                                                */

static void
test_elemental_resistance(void)
{
	static const gchar *const keys[] = {
		"ElementalResistance-Fire", "ElementalResistance-Frost", "ElementalResistance-Poison",
		"ElementalResistance-Shock", "ElementalResistance-Magicka"
	};
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;
	guint i;

	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		/* the chance (here 30 + 10 i) is the resistance chance, never a cast roll */
		g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), keys[i], 3,
		                         30 + 10 * (gint)i, 0));
	}
	lf_effect_manager_update(manager, TICK);
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		g_assert_true(lf_effect_manager_is_resisting(manager, (LfResistElement)i));
		g_assert_cmpint(lf_effect_manager_get_resistance_chance(manager, (LfResistElement)i), ==,
		                30 + 10 * (gint)i);
	}

	/* a chance of 0 still lands (ChanceSuccess is always true) */
	{
		g_autoptr(LfPlayer) other = NULL;

		other = make_player(NULL);
		g_assert_nonnull(cast_on(LF_ENTITY(other), LF_ENTITY(other), keys[0], 3, 0, 0));
		lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(other)), TICK);
		g_assert_true(lf_effect_manager_is_resisting(lf_entity_get_effects(LF_ENTITY(other)),
		                                             LF_RESIST_ELEMENT_FIRE));
	}

	/* same element stacks, other elements are other incumbents */
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(player), keys[0], 3, 30, 0));
	g_assert_cmpuint(cast_bundle_count(manager), ==, 5);

	/* gone: no resistance */
	rounds(manager, 10);
	g_assert_false(lf_effect_manager_is_resisting(manager, LF_RESIST_ELEMENT_FIRE));
}

/* ------------------------------------------------------------------ */
/* Shield                                                              */

static void
test_shield(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfPlayer) restored = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;
	LfEffect *shield;

	hooks = lf_hook_bus_new();
	player = make_player(hooks);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	g_assert_cmpint(lf_effects_get_shield_remaining(manager), ==, 0);

	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Shield", 10, 100, 10));
	g_assert_cmpint(lf_effects_get_shield_remaining(manager), ==, 10);

	/* the shield takes the hit */
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(player), 4, LF_DAMAGE_SOURCE_SPELL, NULL), ==, 0);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 50);
	g_assert_cmpint(lf_effects_get_shield_remaining(manager), ==, 6);

	/* a new shield tops up to the starting strength, no more */
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Shield", 10, 100, 3));
	g_assert_cmpint(lf_effects_get_shield_remaining(manager), ==, 9);
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Shield", 10, 100, 30));
	g_assert_cmpint(lf_effects_get_shield_remaining(manager), ==, 10);

	/* the save keeps the strength */
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(player), 3, LF_DAMAGE_SOURCE_FALL, NULL), ==, 0);
	state = lf_effect_manager_save_state(manager);
	restored = make_player(hooks);
	g_assert_true(lf_effect_manager_restore_state(lf_entity_get_effects(LF_ENTITY(restored)),
	                                              state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_effects_get_shield_remaining(lf_entity_get_effects(LF_ENTITY(restored))),
	                ==, 7);

	/* breaking it: the overflow passes, the effect resigns and expires */
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(player), 12, LF_DAMAGE_SOURCE_SPELL, NULL), ==, 5);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 45);
	g_assert_cmpint(lf_effects_get_shield_remaining(manager), ==, 0);
	shield = lf_effect_manager_find_effect(manager, "Shield");
	g_assert_nonnull(shield);
	g_assert_false(lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(shield)));
	g_assert_cmpint(lf_effect_get_rounds_remaining(shield), ==, 0);
	rounds(manager, 1);
	g_assert_false(lf_effect_manager_has_effect(manager, "Shield"));

	/* the next hit is not absorbed */
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(player), 5, LF_DAMAGE_SOURCE_SPELL, NULL), ==, 5);
}

/* ------------------------------------------------------------------ */
/* Illusion                                                            */

static void
test_concealment(void)
{
	static const struct {
		const gchar   *key;
		LfConcealment  bit;
	} rows[] = {
		{ "Chameleon-Normal", LF_CONCEALMENT_BLENDING_NORMAL },
		{ "Chameleon-True", LF_CONCEALMENT_BLENDING_TRUE },
		{ "Invisibility-Normal", LF_CONCEALMENT_INVISIBLE_NORMAL },
		{ "Invisibility-True", LF_CONCEALMENT_INVISIBLE_TRUE },
		{ "Shadow-Normal", LF_CONCEALMENT_SHADE_NORMAL },
		{ "Shadow-True", LF_CONCEALMENT_SHADE_TRUE }
	};
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;
	guint all;
	guint i;

	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	all = 0;
	for (i = 0; i < G_N_ELEMENTS(rows); i++) {
		g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), rows[i].key, 2, 100, 0));
		lf_effect_manager_update(manager, TICK);
		all |= (guint)rows[i].bit;
		g_assert_cmpuint(lf_effect_manager_get_concealment(manager), ==, all);
	}
	/* Normal and True are separate incumbents; the same kind stacks */
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Shadow-True", 2, 100, 0));
	g_assert_cmpuint(cast_bundle_count(manager), ==, G_N_ELEMENTS(rows));
	rounds(manager, 5);
	g_assert_cmpuint(lf_effect_manager_get_concealment(manager), ==, 0);
}

static void
test_spell_light(void)
{
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;
	gfloat feet[3] = { 1.0f, 2.0f, 3.0f };
	gfloat position[3];
	gfloat rgb[3];
	gfloat radius;
	gfloat intensity;

	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	lf_entity_set_position(LF_ENTITY(player), feet);
	lf_entity_set_yaw(LF_ENTITY(player), 90.0f);
	g_assert_false(lf_effects_get_spell_light(manager, NULL, position, rgb, &radius, &intensity));

	/* Mage Light Storm: its colour on the player, 18 m */
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "MageLight-Storm", 3, 100, 0));
	g_assert_true(lf_effects_get_spell_light(manager, NULL, position, rgb, &radius, &intensity));
	g_assert_cmpfloat_with_epsilon(radius, 18.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(intensity, 1.1f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(rgb[0], 68.0f / 255.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(rgb[2], 192.0f / 255.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(position[0], 1.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(position[1], 2.9f, 1e-5f);

	/* any Mage Light stacks onto the running one */
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(player), "MageLight-Inferno", 3, 100, 0));

	/* Light (the magic candle) wins: white, 15 m, 1.4 m ahead (yaw 90 = +X) */
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Light", 3, 100, 0));
	g_assert_true(lf_effects_get_spell_light(manager, NULL, position, rgb, &radius, &intensity));
	g_assert_cmpfloat_with_epsilon(radius, 15.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(rgb[1], 1.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(position[0], 2.4f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(position[2], 3.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(position[1], 2.0f + 1.35f, 1e-4f);

	/* everything expires */
	rounds(lf_entity_get_effects(LF_ENTITY(player)), 6);
	g_assert_false(lf_effects_get_spell_light(manager, NULL, position, rgb, &radius, &intensity));
}

static void
test_morph_self(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;

	hooks = lf_hook_bus_new();
	player = make_player(hooks);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	/* without lycanthropy nothing changes and the effect ends at once */
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "MorphSelf", 1, 100, 0));
	g_assert_cmpint(lf_effect_get_rounds_remaining(lf_effect_manager_find_effect(manager,
	                                                                             "MorphSelf")),
	                ==, 0);
	rounds(manager, 1);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);
}

/*
 * Integration: a monster slain while the player wears Azura's Star goes
 * into the empty star without a Soul Trap spell (DFU
 * DaggerfallEntityBehaviour); a humanoid never does, nor does a full
 * star take a second soul.
 */
static void
test_azuras_star(void)
{
	Game game;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) owned = NULL;
	g_autoptr(LfEnemy) mage = NULL;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfEnemy) bat = NULL;
	LfHookBus *hooks;
	LfItem *star;

	game_setup(&game);
	hooks = lf_entity_get_hook_bus(LF_ENTITY(game.player));
	g_assert_nonnull(hooks);
	templates = lf_ti_template_table();
	owned = template_item(templates, 133);
	lf_item_add_enchantment(owned, LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, 9);
	star = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(game.player)), owned);
	g_assert_cmpint(lf_item_get_trapped_soul(star), <, 0);
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player),
	                         LF_EFFECT_KEY_AZURAS_STAR, 5, 100, 0));
	g_assert_true(lf_effects_c_azuras_star_equipped(game.manager));

	/* a humanoid dies without filling it (the enemies live in the
	 * session, as spawned ones do) */
	mage = make_enemy(MAGE, hooks);
	lf_effect_manager_set_session(lf_entity_get_effects(LF_ENTITY(mage)), game.session);
	lf_entity_damage(LF_ENTITY(mage), 100, LF_DAMAGE_SOURCE_SPELL, LF_ENTITY(game.player));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(mage)));
	g_assert_cmpint(lf_item_get_trapped_soul(star), <, 0);

	/* a monster's soul goes into the star */
	rat = make_enemy(RAT, hooks);
	lf_effect_manager_set_session(lf_entity_get_effects(LF_ENTITY(rat)), game.session);
	lf_entity_damage(LF_ENTITY(rat), 100, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(game.player));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_cmpint(lf_item_get_trapped_soul(star), ==, RAT);

	/* full: the next monster simply dies */
	bat = make_enemy(3, hooks);
	lf_effect_manager_set_session(lf_entity_get_effects(LF_ENTITY(bat)), game.session);
	lf_entity_damage(LF_ENTITY(bat), 100, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(game.player));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(bat)));
	g_assert_cmpint(lf_item_get_trapped_soul(star), ==, RAT);
	game_teardown(&game);
}

/* ------------------------------------------------------------------ */
/* Spell Reflection, Spell Resistance                                  */

static void
test_spell_guards(void)
{
	g_autoptr(LfPlayer) caster = NULL;
	g_autoptr(LfPlayer) target = NULL;
	g_autoptr(LfEffectBundle) bolt = NULL;
	LfEffectManager *manager;
	LfEffectSettings settings;

	caster = make_player(NULL);
	target = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(target));
	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_magnitude(&settings, 10, 10, 0, 0, 1);

	/* reflection (chance 100): the bolt hits its caster */
	g_assert_nonnull(cast_on(LF_ENTITY(target), LF_ENTITY(target), LF_EFFECT_KEY_SPELL_REFLECTION,
	                         5, 100, 0));
	bolt = make_bundle(LF_ENTITY(caster), LF_EFFECT_TARGET_TOUCH, LF_EFFECT_KEY_DAMAGE_HEALTH,
	                   &settings);
	lf_effect_manager_receive_spell(manager, bolt);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 50);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(caster)), <, 50);
	g_assert_cmpint(lf_effect_get_rounds_remaining(
		lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_SPELL_REFLECTION)), ==, 4);

	/* resistance (chance 100) after the reflection is gone */
	rounds(manager, 5);
	g_assert_false(lf_effect_manager_has_effect(manager, LF_EFFECT_KEY_SPELL_REFLECTION));
	g_assert_nonnull(cast_on(LF_ENTITY(target), LF_ENTITY(target), LF_EFFECT_KEY_SPELL_RESISTANCE,
	                         5, 100, 0));
	g_clear_object(&bolt);
	bolt = make_bundle(LF_ENTITY(caster), LF_EFFECT_TARGET_TOUCH, LF_EFFECT_KEY_DAMAGE_HEALTH,
	                   &settings);
	lf_entity_set_health(LF_ENTITY(caster), 50);
	lf_effect_manager_receive_spell(manager, bolt);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(target)), ==, 50);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(caster)), ==, 50);

	/* chance 0: no protection */
	{
		g_autoptr(LfPlayer) open = NULL;

		open = make_player(NULL);
		g_assert_nonnull(cast_on(LF_ENTITY(open), LF_ENTITY(open), LF_EFFECT_KEY_SPELL_RESISTANCE,
		                         5, 0, 0));
		g_clear_object(&bolt);
		bolt = make_bundle(LF_ENTITY(caster), LF_EFFECT_TARGET_TOUCH,
		                   LF_EFFECT_KEY_DAMAGE_HEALTH, &settings);
		lf_effect_manager_receive_spell(lf_entity_get_effects(LF_ENTITY(open)), bolt);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(open)), <, 50);
	}
}

/* ------------------------------------------------------------------ */
/* Charm, Pacify                                                       */

static void
test_charm_pacify(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEnemy) skeleton = NULL;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfEnemy) orc = NULL;
	g_autoptr(LfEnemy) daedra = NULL;
	g_autoptr(LfEnemy) mage = NULL;

	player = make_player(NULL);
	skeleton = make_enemy(SKELETON, NULL);
	rat = make_enemy(RAT, NULL);
	orc = make_enemy(ORC, NULL);
	daedra = make_enemy(FIRE_DAEDRA, NULL);
	mage = make_enemy(MAGE, NULL);
	g_assert_cmpint(lf_entity_get_kind(LF_ENTITY(mage)), ==, LF_ENTITY_KIND_CLASS);

	/* each variant pacifies its own group only */
	cast_on(LF_ENTITY(player), LF_ENTITY(rat), "Pacify-Undead", 1, 100, 0);
	g_assert_true(lf_enemy_is_hostile(rat));
	cast_on(LF_ENTITY(player), LF_ENTITY(skeleton), "Pacify-Undead", 1, 100, 0);
	g_assert_false(lf_enemy_is_hostile(skeleton));
	cast_on(LF_ENTITY(player), LF_ENTITY(rat), "Pacify-Animal", 1, 100, 0);
	g_assert_false(lf_enemy_is_hostile(rat));
	cast_on(LF_ENTITY(player), LF_ENTITY(orc), "Pacify-Humanoid", 1, 100, 0);
	g_assert_false(lf_enemy_is_hostile(orc));
	cast_on(LF_ENTITY(player), LF_ENTITY(daedra), "Pacify-Daedra", 1, 100, 0);
	g_assert_false(lf_enemy_is_hostile(daedra));
	/* Pacify Humanoid does not work on class enemies */
	cast_on(LF_ENTITY(player), LF_ENTITY(mage), "Pacify-Humanoid", 1, 100, 0);
	g_assert_true(lf_enemy_is_hostile(mage));

	/* Charm: class enemies only */
	lf_enemy_set_hostile(orc, TRUE);
	cast_on(LF_ENTITY(player), LF_ENTITY(orc), "Charm", 1, 100, 0);
	g_assert_true(lf_enemy_is_hostile(orc));
	cast_on(LF_ENTITY(player), LF_ENTITY(mage), "Charm", 1, 100, 0);
	g_assert_false(lf_enemy_is_hostile(mage));

	/* a failed on-cast chance does nothing */
	lf_enemy_set_hostile(mage, TRUE);
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(mage), "Charm", 1, 0, 0));
	g_assert_true(lf_enemy_is_hostile(mage));
}

/* ------------------------------------------------------------------ */
/* Soul Trap                                                           */

static void
test_soul_trap(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfItem) gem = NULL;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfEnemy) bat = NULL;
	g_autoptr(LfEnemy) mage = NULL;
	g_autoptr(LfEnemy) lucky = NULL;

	templates = lf_ti_template_table();
	hooks = lf_hook_bus_new();
	player = make_player(hooks);
	gem = template_item(templates, 274);
	g_assert_cmpint(lf_item_get_trapped_soul(gem), <, 0);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), gem);

	/* humanoids and the player refuse the trap */
	mage = make_enemy(MAGE, hooks);
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(mage), "SoulTrap", 5, 100, 0));
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(player), "SoulTrap", 5, 100, 0));

	/* a monster: always lands (the chance is rolled at death) */
	rat = make_enemy(RAT, hooks);
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(rat), "SoulTrap", 5, 100, 0));
	lf_entity_damage(LF_ENTITY(rat), 100, LF_DAMAGE_SOURCE_SPELL, LF_ENTITY(player));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_cmpint(lf_item_get_trapped_soul(gem), ==, RAT);

	/* the gem is full: the next monster clings to life */
	bat = make_enemy(3, hooks);
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(bat), "SoulTrap", 5, 100, 0));
	lf_entity_damage(LF_ENTITY(bat), 100, LF_DAMAGE_SOURCE_SPELL, LF_ENTITY(player));
	g_assert_false(lf_entity_is_dead(LF_ENTITY(bat)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(bat)), ==, 1);

	/* a failed trap roll lets it die (chance 0 still lands) */
	lucky = make_enemy(RAT, hooks);
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(lucky), "SoulTrap", 5, 0, 0));
	lf_entity_damage(LF_ENTITY(lucky), 100, LF_DAMAGE_SOURCE_SPELL, LF_ENTITY(player));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(lucky)));

	/* filling by hand: Azura's Star only when asked, then gems */
	lf_item_set_trapped_soul(gem, -1);
	g_assert_false(lf_effects_fill_soul_trap(LF_ENTITY(player), 9, TRUE));
	g_assert_true(lf_effects_fill_soul_trap(LF_ENTITY(player), 9, FALSE));
	g_assert_cmpint(lf_item_get_trapped_soul(gem), ==, 9);
	g_assert_false(lf_effects_fill_soul_trap(LF_ENTITY(player), 9, FALSE));
	{
		g_autoptr(LfItem) star = NULL;

		star = template_item(templates, 133);
		lf_item_add_enchantment(star, LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, 9);
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), star);
		g_assert_true(lf_effects_fill_soul_trap(LF_ENTITY(player), 4, TRUE));
		g_assert_cmpint(lf_item_get_trapped_soul(star), ==, 4);
	}
}

/* ------------------------------------------------------------------ */
/* Comprehend Languages, Dispel Magic                                  */

static void
test_comprehend_languages(void)
{
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;

	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	/* custom chance: a chance of 0 still lands */
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "ComprehendLanguages", 4, 0,
	                         0));
	g_assert_null(cast_on(LF_ENTITY(player), LF_ENTITY(player), "ComprehendLanguages", 4, 0, 0));
	g_assert_cmpint(lf_effect_get_rounds_remaining(
		lf_effect_manager_find_incumbent(manager, "ComprehendLanguages")), ==, 7);
}

static void
test_dispel_magic(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *label = NULL;
	LfEffectManager *manager;
	LfEffect *choice;

	player = make_player(NULL);
	enemy = make_enemy(RAT, NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	g_assert_null(lf_effects_find_choice(manager));

	/* two spells on the player: its own Shield, an enemy's Silence */
	cast_on(LF_ENTITY(player), LF_ENTITY(player), "Shield", 20, 100, 5);
	cast_on(LF_ENTITY(enemy), LF_ENTITY(player), "Silence", 20, 100, 0);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 2);

	/* chance 0: the player's own spell is always dispelled */
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Dispel-Magic", 1, 0, 0));
	choice = lf_effects_find_choice(manager);
	g_assert_nonnull(choice);
	g_assert_cmpstr(lf_effect_get_key(choice), ==, "Dispel-Magic");
	/* the dispel's own bundle shows no icon and is not offered */
	g_assert_cmpuint(lf_effects_get_choice_count(choice), ==, 2);
	label = lf_effects_get_choice_label(choice, 0);
	g_assert_cmpstr(label, ==, "Shield");
	g_assert_null(lf_effects_get_choice_label(choice, 2));
	g_assert_false(lf_effects_choose(choice, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the pending choice survives magic rounds */
	rounds(manager, 3);
	g_assert_true(lf_effects_find_choice(manager) == choice);

	g_assert_true(lf_effects_choose(choice, 0, &error));
	g_assert_no_error(error);
	g_assert_false(lf_effect_manager_has_effect(manager, "Shield"));
	g_assert_null(lf_effects_find_choice(manager));
	g_assert_cmpuint(lf_effects_get_choice_count(choice), ==, 0);
	g_assert_false(lf_effects_choose(choice, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	rounds(manager, 1);
	g_assert_false(lf_effect_manager_has_effect(manager, "Dispel-Magic"));

	/* another caster's spell needs the chance: 0 fails, 100 succeeds */
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Dispel-Magic", 1, 0, 0));
	choice = lf_effects_find_choice(manager);
	g_assert_cmpuint(lf_effects_get_choice_count(choice), ==, 1);
	g_assert_true(lf_effects_choose(choice, 0, NULL));
	g_assert_true(lf_effect_manager_has_effect(manager, "Silence"));
	rounds(manager, 1);
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Dispel-Magic", 1, 100, 0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(manager), 0, NULL));
	g_assert_false(lf_effect_manager_has_effect(manager, "Silence"));

	/* cancelling closes the prompt and the effect expires */
	rounds(manager, 1);
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Dispel-Magic", 1, 100, 0));
	choice = lf_effects_find_choice(manager);
	g_assert_true(lf_effects_choose(choice, -1, NULL));
	g_assert_null(lf_effects_find_choice(manager));
	rounds(manager, 1);
	g_assert_cmpuint(cast_bundle_count(manager), ==, 0);

	/* an enemy host never opens a prompt */
	g_assert_nonnull(cast_on(LF_ENTITY(enemy), LF_ENTITY(enemy), "Dispel-Magic", 1, 100, 0));
	g_assert_null(lf_effects_find_choice(lf_entity_get_effects(LF_ENTITY(enemy))));
}

/* ------------------------------------------------------------------ */
/* the player motor                                                    */

static void
motor_steps(
	LfPlayerMotor      *motor,
	const LfMotorInput *input,
	guint               n,
	gfloat              delta
){
	guint i;

	for (i = 0; i < n; i++)
		lf_player_motor_step(motor, input, delta);
}

static void
test_motor(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;
	LfMotorInput input;
	gfloat feet[3];
	gfloat start[3] = { 0.0f, 0.0f, 0.0f };
	gfloat plain_rise;
	gfloat spell_rise;

	config = lf_config_new();
	motor = lf_player_motor_new(config, NULL);
	player = make_player(NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	lf_player_motor_bind_effects(motor, manager);
	g_assert_true(lf_player_motor_get_bound_effects(motor) == manager);
	memset(&input, 0, sizeof(input));

	/* --- Jumping: +60 % jump speed --- */
	lf_player_motor_set_position(motor, start);
	motor_steps(motor, &input, 3, 0.05f);
	input.jump = TRUE;
	lf_player_motor_step(motor, &input, 0.05f);
	lf_player_motor_get_position(motor, feet);
	plain_rise = feet[1];
	input.jump = FALSE;
	motor_steps(motor, &input, 40, 0.05f);

	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Jumping", 10, 100, 0));
	lf_effect_manager_update(manager, TICK);
	lf_player_motor_set_position(motor, start);
	motor_steps(motor, &input, 3, 0.05f);
	input.jump = TRUE;
	lf_player_motor_step(motor, &input, 0.05f);
	lf_player_motor_get_position(motor, feet);
	spell_rise = feet[1];
	input.jump = FALSE;
	g_assert_cmpfloat(plain_rise, >, 0.0f);
	/* (4.5 x 1.6 - 1) / (4.5 - 1) of the first step's rise */
	g_assert_cmpfloat_with_epsilon(spell_rise / plain_rise, (7.2f - 1.0f) / (4.5f - 1.0f), 1e-3f);
	/* air control: forward input moves the body in the air */
	input.forward = 1.0f;
	lf_player_motor_step(motor, &input, 0.05f);
	lf_player_motor_get_position(motor, feet);
	g_assert_cmpfloat(feet[2], >, 0.0f);
	input.forward = 0.0f;
	motor_steps(motor, &input, 40, 0.05f);
	lf_effect_manager_clear(manager);
	lf_effect_manager_update(manager, TICK);

	/* --- Levitate: flies up and holds height without gravity --- */
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Levitate", 10, 100, 0));
	lf_effect_manager_update(manager, TICK);
	lf_player_motor_set_position(motor, start);
	input.up = 1.0f;
	motor_steps(motor, &input, 10, 0.05f);
	lf_player_motor_get_position(motor, feet);
	g_assert_cmpfloat_with_epsilon(feet[1], 2.0f, 1e-4f);
	g_assert_false(lf_player_motor_is_grounded(motor));
	input.up = 0.0f;
	motor_steps(motor, &input, 10, 0.05f);
	lf_player_motor_get_position(motor, feet);
	g_assert_cmpfloat_with_epsilon(feet[1], 2.0f, 1e-4f);
	input.forward = 1.0f;
	motor_steps(motor, &input, 10, 0.05f);
	lf_player_motor_get_position(motor, feet);
	g_assert_cmpfloat_with_epsilon(feet[2], 2.0f, 1e-4f);
	input.forward = 0.0f;

	/* --- Slowfall: the levitation ends, the fall is slow and harmless --- */
	lf_effect_manager_clear(manager);
	g_assert_nonnull(cast_on(LF_ENTITY(player), LF_ENTITY(player), "Slowfall", 10, 100, 0));
	lf_effect_manager_update(manager, TICK);
	lf_player_motor_step(motor, &input, 0.05f);  /* the fall starts */
	lf_player_motor_get_position(motor, start);
	motor_steps(motor, &input, 10, 0.05f);
	lf_player_motor_get_position(motor, feet);
	g_assert_cmpfloat_with_epsilon(start[1] - feet[1], 10.0f * 0.05f * 1.75f, 1e-3f);
	/* no jumping while slow falling, even on the ground */
	motor_steps(motor, &input, 40, 0.05f);
	g_assert_true(lf_player_motor_is_grounded(motor));
	g_assert_cmpfloat(lf_player_motor_get_last_fall_distance(motor), <, 0.2f);
	input.jump = TRUE;
	lf_player_motor_step(motor, &input, 0.05f);
	input.jump = FALSE;
	g_assert_true(lf_player_motor_is_grounded(motor));
	lf_effect_manager_clear(manager);
	lf_effect_manager_update(manager, TICK);

	/* --- Paralyze: no input reaches the body --- */
	{
		g_autoptr(LfPlayer) caster = NULL;

		caster = make_player(NULL);
		g_assert_nonnull(cast_on(LF_ENTITY(caster), LF_ENTITY(player), LF_EFFECT_KEY_PARALYZE, 10,
		                         100, 0));
	}
	lf_effect_manager_update(manager, TICK);
	lf_player_motor_get_position(motor, start);
	input.forward = 1.0f;
	motor_steps(motor, &input, 10, 0.05f);
	lf_player_motor_get_position(motor, feet);
	g_assert_cmpfloat_with_epsilon(feet[2], start[2], 1e-5f);
	lf_effect_manager_clear(manager);
	lf_effect_manager_update(manager, TICK);
	motor_steps(motor, &input, 10, 0.05f);
	lf_player_motor_get_position(motor, feet);
	g_assert_cmpfloat(feet[2], >, start[2]);

	/* unbinding: the motor no longer reads the effects */
	lf_player_motor_bind_effects(motor, NULL);
	g_assert_null(lf_player_motor_get_bound_effects(motor));
}

/* ------------------------------------------------------------------ */
/* the session: binding, lights, doors, teleport, detection, items     */

static void
test_session_binding_and_light(void)
{
	Game game;
	LfLighting *lighting;
	gfloat position[3];
	gfloat rgb[3];
	gfloat radius;

	game_setup(&game);
	lighting = lf_session_get_lighting(game.session);

	/* Levitate binds the player's effects to the session's motor */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Levitate", 5, 100,
	                         0));
	g_assert_true(lf_player_motor_get_bound_effects(lf_session_get_player_motor(game.session)) ==
	              game.manager);

	/* the Light spell lights the dungeon after the next tick */
	lf_session_step(game.session, lf_session_get_fixed_dt(game.session));
	g_assert_false(lf_lighting_get_spell_light(lighting, NULL, NULL, NULL));
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Light", 5, 100, 0));
	lf_session_step(game.session, lf_session_get_fixed_dt(game.session));
	g_assert_true(lf_lighting_get_spell_light(lighting, position, rgb, &radius));
	g_assert_cmpfloat_with_epsilon(radius, 15.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(rgb[0], 1.0f, 1e-5f);
	lf_effect_manager_clear(game.manager);
	lf_session_step(game.session, lf_session_get_fixed_dt(game.session));
	g_assert_false(lf_lighting_get_spell_light(lighting, NULL, NULL, &radius));
	g_assert_cmpfloat(radius, ==, 0.0f);

	game_teardown(&game);
}

static void
test_lock_and_open(void)
{
	Game game;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfActionSystem) actions = NULL;
	LfSceneObject *door;
	LfSceneObject *locked;
	g_autoptr(GError) error = NULL;

	game_setup(&game);
	scene = lf_scene_new(lf_session_get_assets(game.session), game.world.hooks);
	lf_ti_fill_scene(scene);
	actions = lf_action_system_new(game.world.hooks, NULL);
	lf_action_system_set_scene(actions, scene);
	lf_action_system_bind_effects(actions, game.manager);
	door = lf_ti_object(scene, LF_TI_DOOR);
	locked = lf_ti_object(scene, LF_TI_LOCKED_DOOR);
	lf_entity_set_level(LF_ENTITY(game.player), 3);

	/* without a spell the locked door refuses */
	g_assert_false(lf_action_system_toggle_door(actions, locked, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* Open below the lock level: the lock holds, the spell is used up */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Open", 1, 100, 0));
	rounds(game.manager, 3);
	g_assert_true(lf_effect_manager_has_effect(game.manager, "Open"));
	g_assert_true(lf_action_system_toggle_door(actions, locked, NULL));
	g_assert_cmpint(lf_action_system_get_door_lock(actions, locked), ==, 7);
	g_assert_false(lf_action_system_is_moving(actions, locked));
	rounds(game.manager, 1);
	g_assert_false(lf_effect_manager_has_effect(game.manager, "Open"));

	/* at level 7 it unlocks and swings open */
	lf_entity_set_level(LF_ENTITY(game.player), 7);
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Open", 1, 100, 0));
	g_assert_true(lf_action_system_toggle_door(actions, locked, NULL));
	g_assert_cmpint(lf_action_system_get_door_lock(actions, locked), ==, 0);
	g_assert_true(lf_action_system_is_moving(actions, locked));
	lf_action_system_update(actions, 2.0f);
	g_assert_true(lf_action_system_is_open(actions, locked));
	rounds(game.manager, 1);

	/* Open with a failed chance (its custom roll at start) gives up at once */
	g_assert_null(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Open", 1, 0, 0));
	g_assert_false(lf_effect_manager_has_effect(game.manager, "Open"));

	/* Lock: closes the open door and locks it to the caster's level */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Lock", 1, 100, 0));
	g_assert_true(lf_action_system_toggle_door(actions, locked, NULL));
	g_assert_cmpint(lf_action_system_get_door_lock(actions, locked), ==, 7);
	lf_action_system_update(actions, 2.0f);
	g_assert_false(lf_action_system_is_open(actions, locked));
	rounds(game.manager, 1);

	/* a plain door locks; a second Lock while one waits adds nothing */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Lock", 1, 100, 0));
	g_assert_null(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Lock", 1, 100, 0));
	g_assert_true(lf_action_system_toggle_door(actions, door, NULL));
	g_assert_cmpint(lf_action_system_get_door_lock(actions, door), ==, 7);
	g_assert_false(lf_action_system_is_moving(actions, door));
	/* the spell is spent: the next use is a plain (locked) toggle */
	g_assert_false(lf_action_system_toggle_door(actions, door, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	lf_action_system_bind_effects(actions, NULL);
	game_teardown(&game);
}

static void
test_teleport(void)
{
	Game game;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *label = NULL;
	g_autofree gchar *start_key = NULL;
	LfWorld *world;
	LfEffect *choice;
	gfloat anchor[3];
	gint anchor_x;
	gint anchor_y;
	gfloat moved[3];
	gfloat feet[3];

	game_setup(&game);
	world = lf_session_get_world(game.session);
	start_key = lf_world_get_space_key(world);
	g_assert_false(lf_effects_has_teleport_anchor(game.manager));

	/* teleporting without an anchor is refused */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Teleport-Effect", 1,
	                         100, 0));
	choice = lf_effects_find_choice(game.manager);
	g_assert_nonnull(choice);
	g_assert_cmpuint(lf_effects_get_choice_count(choice), ==, 2);
	label = lf_effects_get_choice_label(choice, 1);
	g_assert_cmpstr(label, ==, "Teleport");
	g_assert_false(lf_effects_choose(choice, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_effects_find_choice(game.manager));
	rounds(game.manager, 1);

	/* set the anchor here */
	lf_session_get_player_position(game.session, anchor);
	lf_world_get_map_pixel(world, &anchor_x, &anchor_y);
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Teleport-Effect", 1,
	                         100, 0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(game.manager), 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_effects_has_teleport_anchor(game.manager));
	/* the anchor outlives many rounds and survives a save */
	rounds(game.manager, 20);
	g_assert_true(lf_effects_has_teleport_anchor(game.manager));
	state = lf_effect_manager_save_state(game.manager);

	/* within the same space: only the position changes */
	moved[0] = anchor[0] + 3.0f;
	moved[1] = anchor[1];
	moved[2] = anchor[2] + 4.0f;
	lf_session_teleport_player(game.session, moved);
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Teleport-Effect", 1,
	                         100, 0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(game.manager), 1, &error));
	g_assert_no_error(error);
	lf_session_get_player_position(game.session, feet);
	g_assert_cmpfloat_with_epsilon(feet[0], anchor[0], 1e-4f);
	g_assert_cmpfloat_with_epsilon(feet[2], anchor[2], 1e-4f);
	/* the anchor is used up */
	g_assert_false(lf_effects_has_teleport_anchor(game.manager));
	rounds(game.manager, 1);
	g_assert_cmpuint(cast_bundle_count(game.manager), ==, 0);

	/* the saved anchor comes back and takes the player across spaces */
	g_assert_true(lf_effect_manager_restore_state(game.manager, state, &error));
	g_assert_no_error(error);
	g_assert_true(lf_effects_has_teleport_anchor(game.manager));
	/* the new game starts outside: travel far away (another map pixel) */
	g_assert_cmpstr(start_key, ==, "exterior");
	{
		gboolean moved_away;
		gint x;
		gint y;

		moved_away = lf_world_teleport_map_pixel(world, LF_TS_EMPTY_X, LF_TS_EMPTY_Y,
		                                         LF_ARRIVAL_ORIGIN, &error);
		g_assert_no_error(error);
		g_assert_true(moved_away);
		lf_world_get_map_pixel(world, &x, &y);
		g_assert_cmpint(x, ==, LF_TS_EMPTY_X);
	}
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Teleport-Effect", 1,
	                         100, 0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(game.manager), 1, &error));
	g_assert_no_error(error);
	{
		gint x;
		gint y;

		lf_world_get_map_pixel(world, &x, &y);
		g_assert_cmpint(x, ==, anchor_x);
		g_assert_cmpint(y, ==, anchor_y);
	}
	lf_session_get_player_position(game.session, feet);
	g_assert_cmpfloat_with_epsilon(feet[0], anchor[0], 1e-3f);
	g_assert_cmpfloat_with_epsilon(feet[2], anchor[2], 1e-3f);
	g_assert_false(lf_effects_has_teleport_anchor(game.manager));

	/* a new anchor replaces the old one */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Teleport-Effect", 1,
	                         100, 0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(game.manager), 0, NULL));
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Teleport-Effect", 1,
	                         100, 0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(game.manager), 0, NULL));
	rounds(game.manager, 1);
	g_assert_cmpuint(cast_bundle_count(game.manager), ==, 1);

	game_teardown(&game);
}

static void
test_detect(void)
{
	Game game;
	g_autoptr(LfEnemy) near = NULL;
	g_autoptr(LfEnemy) far = NULL;
	g_autoptr(LfContainer) chest = NULL;
	g_autoptr(LfContainer) empty = NULL;
	g_autoptr(LfItem) gem = NULL;
	gfloat feet[3];
	gfloat spot[3];
	gfloat position[3];

	game_setup(&game);
	lf_session_get_player_position(game.session, feet);
	lf_entity_set_position(LF_ENTITY(game.player), feet);

	near = make_enemy(RAT, NULL);
	far = make_enemy(SKELETON, NULL);
	spot[0] = feet[0] + 3.0f;
	spot[1] = feet[1];
	spot[2] = feet[2];
	lf_entity_set_position(LF_ENTITY(near), spot);
	lf_entity_set_load_id(LF_ENTITY(near), G_GUINT64_CONSTANT(777001));
	spot[0] = feet[0] + 30.0f;
	lf_entity_set_position(LF_ENTITY(far), spot);
	lf_entity_set_load_id(LF_ENTITY(far), G_GUINT64_CONSTANT(777002));
	lf_entity_manager_add(lf_session_get_entities(game.session), LF_ENTITY(near));
	lf_entity_manager_add(lf_session_get_entities(game.session), LF_ENTITY(far));

	g_assert_cmpuint(lf_effects_get_detected_count(game.manager, "Detect-Enemy"), ==, 0);
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Detect-Enemy", 5,
	                         100, 0));
	g_assert_cmpuint(lf_effects_get_detected_count(game.manager, "Detect-Enemy"), ==, 1);
	g_assert_true(lf_effects_get_detected_position(game.manager, "Detect-Enemy", 0, position));
	g_assert_cmpfloat_with_epsilon(position[0], feet[0] + 3.0f, 1e-4f);
	g_assert_false(lf_effects_get_detected_position(game.manager, "Detect-Enemy", 1, position));

	/* magic: the enemy under an effect */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Detect-Magic", 5,
	                         100, 0));
	g_assert_cmpuint(lf_effects_get_detected_count(game.manager, "Detect-Magic"), ==, 0);
	cast_on(LF_ENTITY(near), LF_ENTITY(near), "Shield", 5, 100, 3);
	rounds(game.manager, 1);
	g_assert_cmpuint(lf_effects_get_detected_count(game.manager, "Detect-Magic"), ==, 1);

	/* treasure: containers that hold something */
	spot[0] = feet[0] - 2.0f;
	chest = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, G_GUINT64_CONSTANT(888001), spot);
	gem = template_item(lf_session_get_item_templates(game.session), 274);
	lf_item_collection_add(lf_container_get_items(chest), gem);
	empty = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, G_GUINT64_CONSTANT(888002), feet);
	lf_loot_system_add(lf_session_get_loot(game.session), chest);
	lf_loot_system_add(lf_session_get_loot(game.session), empty);
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Detect-Treasure", 5,
	                         100, 0));
	g_assert_cmpuint(lf_effects_get_detected_count(game.manager, "Detect-Treasure"), ==, 1);
	g_assert_true(lf_effects_get_detected_position(game.manager, "Detect-Treasure", 0, position));
	g_assert_cmpfloat_with_epsilon(position[0], feet[0] - 2.0f, 1e-4f);

	/* the enemy leaves: its position is gone until the next round */
	lf_entity_manager_remove(lf_session_get_entities(game.session), LF_ENTITY(near));
	g_assert_false(lf_effects_get_detected_position(game.manager, "Detect-Enemy", 0, position));
	rounds(game.manager, 1);
	g_assert_cmpuint(lf_effects_get_detected_count(game.manager, "Detect-Enemy"), ==, 0);

	/* expiry forgets everything */
	rounds(game.manager, 10);
	g_assert_cmpuint(lf_effects_get_detected_count(game.manager, "Detect-Treasure"), ==, 0);
	game_teardown(&game);
}

static void
test_dispel_undead_daedra(void)
{
	Game game;
	g_autoptr(LfEnemy) skeleton = NULL;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfEnemy) daedra = NULL;
	LfEntityManager *entities;
	gfloat feet[3];

	game_setup(&game);
	entities = lf_session_get_entities(game.session);
	lf_session_get_player_position(game.session, feet);
	lf_entity_set_position(LF_ENTITY(game.player), feet);
	skeleton = make_enemy(SKELETON, NULL);
	rat = make_enemy(RAT, NULL);
	daedra = make_enemy(FIRE_DAEDRA, NULL);
	lf_entity_set_position(LF_ENTITY(skeleton), feet);
	lf_entity_set_position(LF_ENTITY(rat), feet);
	lf_entity_set_position(LF_ENTITY(daedra), feet);
	lf_entity_manager_add(entities, LF_ENTITY(skeleton));
	lf_entity_manager_add(entities, LF_ENTITY(rat));
	lf_entity_manager_add(entities, LF_ENTITY(daedra));

	/* chance 0 dispels nothing */
	cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Dispel-Undead", 1, 0, 0);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, 3);

	cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Dispel-Undead", 1, 100, 0);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, 2);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(skeleton)));
	cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Dispel-Daedra", 1, 100, 0);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, 1);
	g_assert_true(lf_entity_manager_get_entity(entities, 0) == LF_ENTITY(rat));
	game_teardown(&game);
}

static void
test_create_item(void)
{
	Game game;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *label = NULL;
	g_autoptr(GVariant) state = NULL;
	LfItemCollection *items;
	LfEffect *choice;
	guint before;

	game_setup(&game);
	items = lf_entity_get_items(LF_ENTITY(game.player));
	before = lf_item_collection_get_count(items);

	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "CreateItem", 3, 100,
	                         0));
	choice = lf_effects_find_choice(game.manager);
	g_assert_nonnull(choice);
	g_assert_cmpuint(lf_effects_get_choice_count(choice), ==, 29);
	label = lf_effects_get_choice_label(choice, 22);
	g_assert_cmpstr(label, ==, "Steel Dagger");
	g_assert_true(lf_effects_choose(choice, 22, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before + 1);
	g_assert_true(lf_item_is_weapon(lf_item_collection_get_item(items, before)));
	state = lf_effect_manager_save_state(game.manager);

	/* the conjured dagger vanishes with the effect */
	rounds(game.manager, 3);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before);

	/* armour and robes */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "CreateItem", 3, 100,
	                         0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(game.manager), 0, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_group(lf_item_collection_get_item(items, before)), ==,
	                LF_ITEM_GROUP_ARMOR);
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "CreateItem", 3, 100,
	                         0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(game.manager), 28, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before + 2);
	/* dispelled or cleared (rest, death) the items go too */
	lf_effect_manager_clear_spell_bundles(game.manager);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before);

	/* cancelling ends the effect without an item */
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "CreateItem", 3, 100,
	                         0));
	g_assert_true(lf_effects_choose(lf_effects_find_choice(game.manager), -1, NULL));
	rounds(game.manager, 1);
	g_assert_cmpuint(cast_bundle_count(game.manager), ==, 0);
	game_teardown(&game);
}

static void
test_identify(void)
{
	Game game;
	g_autoptr(LfItem) mystery = NULL;
	g_autoptr(LfItem) other = NULL;
	g_autoptr(GError) error = NULL;
	LfEffect *choice;
	gint magicka;

	game_setup(&game);
	mystery = template_item(lf_session_get_item_templates(game.session), 133);
	other = template_item(lf_session_get_item_templates(game.session), 133);
	lf_item_set_identified(mystery, FALSE);
	lf_item_set_identified(other, FALSE);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(game.player)), mystery);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(game.player)), other);

	/*
	 * a 100 % chance is expensive (4028 gold): a Thaumaturgy master with
	 * Intelligence 100 pays 4028 x 10 / 400 = 100 spell points an item
	 */
	lf_entity_set_skill(LF_ENTITY(game.player), LF_SKILL_THAUMATURGY, 100);
	lf_entity_set_permanent_attribute(LF_ENTITY(game.player), LF_ATTRIBUTE_INTELLIGENCE, 100);
	lf_effect_manager_update(game.manager, TICK);
	lf_entity_set_magicka(LF_ENTITY(game.player),
	                      lf_entity_get_max_magicka(LF_ENTITY(game.player)));
	g_assert_cmpint(lf_entity_get_max_magicka(LF_ENTITY(game.player)), >=, 110);

	/* the cast refunds the spell points of Identify itself */
	magicka = lf_entity_get_magicka(LF_ENTITY(game.player)) - 10;
	lf_entity_set_magicka(LF_ENTITY(game.player), magicka);
	g_assert_nonnull(cast_on(LF_ENTITY(game.player), LF_ENTITY(game.player), "Identify", 1, 100,
	                         0));
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(game.player)), >, magicka);
	magicka = lf_entity_get_magicka(LF_ENTITY(game.player));
	choice = lf_effects_find_choice(game.manager);
	g_assert_nonnull(choice);
	g_assert_cmpuint(lf_effects_get_choice_count(choice), ==, 2);

	/* each identification costs the spell points */
	g_assert_true(lf_effects_choose(choice, 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_item_is_identified(mystery));
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(game.player)), ==, magicka - 100);
	g_assert_cmpuint(lf_effects_get_choice_count(choice), ==, 1);

	/* without the spell points it is refused */
	lf_entity_set_magicka(LF_ENTITY(game.player), 0);
	g_assert_false(lf_effects_choose(choice, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_item_is_identified(other));

	g_assert_true(lf_effects_choose(choice, -1, NULL));
	rounds(game.manager, 1);
	g_assert_null(lf_effects_find_choice(game.manager));
	game_teardown(&game);
}

/* ------------------------------------------------------------------ */
/* saves                                                               */

static void
test_save_restore(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfPlayer) restored = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;
	LfEffectManager *back;

	hooks = lf_hook_bus_new();
	player = make_player(hooks);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	cast_on(LF_ENTITY(player), LF_ENTITY(player), "Levitate", 5, 100, 0);
	cast_on(LF_ENTITY(player), LF_ENTITY(player), "ElementalResistance-Shock", 5, 45, 0);
	cast_on(LF_ENTITY(player), LF_ENTITY(player), "Invisibility-True", 5, 100, 0);
	cast_on(LF_ENTITY(player), LF_ENTITY(player), "Lock", 1, 100, 0);
	cast_on(LF_ENTITY(player), LF_ENTITY(player), "MageLight-Venom", 5, 100, 0);
	state = lf_effect_manager_save_state(manager);

	restored = make_player(hooks);
	back = lf_entity_get_effects(LF_ENTITY(restored));
	g_assert_true(lf_effect_manager_restore_state(back, state, &error));
	g_assert_no_error(error);
	lf_effect_manager_update(back, TICK);
	g_assert_true(lf_effect_manager_has_flag(back, LF_ENTITY_EFFECT_FLAGS_LEVITATING));
	g_assert_true(lf_effect_manager_is_resisting(back, LF_RESIST_ELEMENT_SHOCK));
	g_assert_cmpint(lf_effect_manager_get_resistance_chance(back, LF_RESIST_ELEMENT_SHOCK), ==, 45);
	g_assert_cmpuint(lf_effect_manager_get_concealment(back), ==, LF_CONCEALMENT_INVISIBLE_TRUE);
	g_assert_true(lf_effect_manager_has_effect(back, "Lock"));
	g_assert_true(lf_effect_manager_has_effect(back, "MageLight-Venom"));
	/* the waiting Lock keeps its round after a load */
	rounds(back, 3);
	g_assert_true(lf_effect_manager_has_effect(back, "Lock"));
	g_assert_cmpuint(cast_effect_count(back), ==,
	                 cast_effect_count(manager));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/effects-b/registry", test_registry);
	g_test_add_func("/effects-b/flags", test_flags);
	g_test_add_func("/effects-b/paralyze", test_paralyze);
	g_test_add_func("/effects-b/elemental-resistance", test_elemental_resistance);
	g_test_add_func("/effects-b/shield", test_shield);
	g_test_add_func("/effects-b/concealment", test_concealment);
	g_test_add_func("/effects-b/spell-light", test_spell_light);
	g_test_add_func("/effects-b/morph-self", test_morph_self);
	g_test_add_func("/effects-b/session/azuras-star", test_azuras_star);
	g_test_add_func("/effects-b/spell-guards", test_spell_guards);
	g_test_add_func("/effects-b/charm-pacify", test_charm_pacify);
	g_test_add_func("/effects-b/soul-trap", test_soul_trap);
	g_test_add_func("/effects-b/comprehend-languages", test_comprehend_languages);
	g_test_add_func("/effects-b/dispel-magic", test_dispel_magic);
	g_test_add_func("/effects-b/motor", test_motor);
	g_test_add_func("/effects-b/session/binding-and-light", test_session_binding_and_light);
	g_test_add_func("/effects-b/session/lock-and-open", test_lock_and_open);
	g_test_add_func("/effects-b/session/teleport", test_teleport);
	g_test_add_func("/effects-b/session/detect", test_detect);
	g_test_add_func("/effects-b/session/dispel-undead-daedra", test_dispel_undead_daedra);
	g_test_add_func("/effects-b/session/create-item", test_create_item);
	g_test_add_func("/effects-b/session/identify", test_identify);
	g_test_add_func("/effects-b/save-restore", test_save_restore);
	return g_test_run();
}
