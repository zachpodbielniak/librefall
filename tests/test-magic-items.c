/*
 * test-magic-items.c - enchantments, potions and magic items (U5.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic tests of src/items/lf-enchant.c, lf-potion.c,
 * src/magic/lf-magic-items.c and the U5.5 blocks of the loot generator:
 * the classic enchantment keys and combined settings, equipping an item
 * with a constant effect (held bundle, modifiers, unequip, saves),
 * using charges (cast when used, wear, breaking), weapon strikes, magic
 * rounds and rerolls, capacity and the item maker, the classic casting
 * cost, MAGIC.DEF items and artifacts, potion recipes, drinking and
 * brewing, magic loot and poisoned enemy weapons.  The enchantment
 * effects are small test types registered under test keys (and under
 * "CastWhenUsed", replacing U5.2c's in the test's own registries), so
 * the tests stand without the Enchanting port.  All data is synthetic
 * (tests/fixtures).
 */

#include <librefall.h>
#include <string.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-session.h"
#include "items/lf-magic-items-private.h"

/* =========================================================================
 * Test enchantment effects
 * ========================================================================= */

#define KEY_HELD      "LfTest-HeldFortify"
#define KEY_STRIKES   "LfTest-Strikes"
#define KEY_ROUND     "LfTest-Round"
#define KEY_ENCHANTED "LfTest-Enchanted"
#define KEY_USED      "CastWhenUsed"

#define HELD_STRENGTH     (5)
#define STRIKE_BONUS      (7)
#define USE_WEAR          (10)

static gint round_calls;
static gint reroll_calls;
static gint enchanted_calls;

/* one offer of @key for the item maker */
static GPtrArray *
offer(
	const gchar *key,
	const gchar *custom,
	gint         cost
){
	GPtrArray *out;
	LfEnchantmentSettings *s;

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
	s = lf_enchantment_settings_new(key, LF_ENCHANTMENT_TYPE_NONE, LF_ENCHANTMENT_PARAM_NONE);
	s->custom_param = g_strdup(custom);
	s->primary_display_name = g_strdup("Test Power");
	s->enchant_cost = cost;
	g_ptr_array_add(out, s);
	return out;
}

/* --- a held constant effect: Strength + 5 while worn --- */

#define TEST_TYPE_HELD (test_held_get_type())
G_DECLARE_FINAL_TYPE(TestHeld, test_held, TEST, HELD, LfEffect)
struct _TestHeld { LfEffect parent_instance; };
G_DEFINE_FINAL_TYPE(TestHeld, test_held, LF_TYPE_EFFECT)

static void
test_held_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(test_held_parent_class)->start(effect, manager, caster);
	lf_effect_set_stat_mod(effect, LF_ATTRIBUTE_STRENGTH, HELD_STRENGTH);
}

static GPtrArray *
test_held_settings(LfEffect *effect)
{
	(void)effect;
	return offer(KEY_HELD, "fortify", 300);
}

static void
test_held_class_init(TestHeldClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = test_held_start;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = test_held_settings;
}

static void
test_held_init(TestHeld *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, KEY_HELD);
	props->allowed_stations = LF_MAGIC_STATION_ITEM_MAKER;
	props->payload_flags = LF_PAYLOAD_FLAGS_HELD;
}

/* --- cast when used: the classic spell, 10 condition a use --- */

#define TEST_TYPE_USED (test_used_get_type())
G_DECLARE_FINAL_TYPE(TestUsed, test_used, TEST, USED, LfEffect)
struct _TestUsed { LfEffect parent_instance; };
G_DEFINE_FINAL_TYPE(TestUsed, test_used, LF_TYPE_EFFECT)

/* DFU CastWhenUsed: caster-only spells land at once, others get ready */
static gboolean
test_used_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectManager *manager;

	(void)effect;
	(void)target;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_USED || source == NULL || param == NULL)
		return FALSE;
	result->durability_loss = USE_WEAR;
	if (item != NULL && lf_item_get_condition(item) <= 0)
		return TRUE;
	manager = lf_entity_get_effects(source);
	settings = lf_effect_registry_classic_spell_settings(lf_effect_manager_get_registry(manager),
	                                                     param->classic_param, NULL);
	if (settings == NULL)
		return TRUE;
	if (settings->target == LF_EFFECT_TARGET_CASTER) {
		bundle = lf_effect_bundle_new(settings, source);
		lf_effect_bundle_set_cast_by_item(bundle, item);
		lf_effect_manager_assign_bundle(manager, bundle,
		                                LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS | LF_ASSIGN_FLAGS_BYPASS_CHANCE);
	} else {
		lf_effect_manager_set_ready_spell(manager, settings, TRUE, NULL);
	}
	return TRUE;
}

static void
test_used_class_init(TestUsedClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = test_used_payload;
}

static void
test_used_init(TestUsed *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, KEY_USED);
	props->payload_flags = LF_PAYLOAD_FLAGS_USED;
}

/* --- strikes: + 7 damage, 1 condition a hit --- */

#define TEST_TYPE_STRIKES (test_strikes_get_type())
G_DECLARE_FINAL_TYPE(TestStrikes, test_strikes, TEST, STRIKES, LfEffect)
struct _TestStrikes { LfEffect parent_instance; };
G_DEFINE_FINAL_TYPE(TestStrikes, test_strikes, LF_TYPE_EFFECT)

static gboolean
test_strikes_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	(void)effect;
	(void)param;
	(void)source;
	(void)item;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_STRIKES || target == NULL)
		return FALSE;
	result->strikes_modulate_damage = STRIKE_BONUS;
	result->durability_loss = 1;
	return TRUE;
}

static void
test_strikes_class_init(TestStrikesClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = test_strikes_payload;
}

static void
test_strikes_init(TestStrikes *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, KEY_STRIKES);
	props->payload_flags = LF_PAYLOAD_FLAGS_STRIKES;
}

/* --- rounds and rerolls: counted --- */

#define TEST_TYPE_ROUND (test_round_get_type())
G_DECLARE_FINAL_TYPE(TestRound, test_round, TEST, ROUND, LfEffect)
struct _TestRound { LfEffect parent_instance; };
G_DEFINE_FINAL_TYPE(TestRound, test_round, LF_TYPE_EFFECT)

static gboolean
test_round_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	(void)effect;
	(void)param;
	(void)source;
	(void)target;
	(void)item;
	(void)source_damage;
	(void)result;
	if (context == LF_PAYLOAD_FLAGS_MAGIC_ROUND)
		round_calls++;
	else if (context == LF_PAYLOAD_FLAGS_REROLL_EFFECT)
		reroll_calls++;
	else
		return FALSE;
	return TRUE;
}

static void
test_round_class_init(TestRoundClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = test_round_payload;
}

static void
test_round_init(TestRound *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, KEY_ROUND);
	props->payload_flags = LF_PAYLOAD_FLAGS_HELD | LF_PAYLOAD_FLAGS_MAGIC_ROUND |
	                       LF_PAYLOAD_FLAGS_REROLL_EFFECT;
}

/* --- enchanted: marks the item when the item maker applies it --- */

#define TEST_TYPE_ENCHANTED (test_enchanted_get_type())
G_DECLARE_FINAL_TYPE(TestEnchanted, test_enchanted, TEST, ENCHANTED, LfEffect)
struct _TestEnchanted { LfEffect parent_instance; };
G_DEFINE_FINAL_TYPE(TestEnchanted, test_enchanted, LF_TYPE_EFFECT)

static gboolean
test_enchanted_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	(void)effect;
	(void)param;
	(void)source;
	(void)target;
	(void)source_damage;
	(void)result;
	if (context != LF_PAYLOAD_FLAGS_ENCHANTED || item == NULL)
		return FALSE;
	enchanted_calls++;
	lf_item_set_enchantment_points(item, 99);
	return TRUE;
}

static GPtrArray *
test_enchanted_settings(LfEffect *effect)
{
	(void)effect;
	return offer(KEY_ENCHANTED, "mark", 100);
}

static void
test_enchanted_class_init(TestEnchantedClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = test_enchanted_payload;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = test_enchanted_settings;
}

static void
test_enchanted_init(TestEnchanted *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, KEY_ENCHANTED);
	props->allowed_stations = LF_MAGIC_STATION_ITEM_MAKER;
	props->payload_flags = LF_PAYLOAD_FLAGS_ENCHANTED;
}

/* registers the test effects into @registry (replacing same keys) */
static void
register_test_effects(LfEffectRegistry *registry)
{
	GType types[5];
	guint i;

	types[0] = TEST_TYPE_HELD;
	types[1] = TEST_TYPE_USED;
	types[2] = TEST_TYPE_STRIKES;
	types[3] = TEST_TYPE_ROUND;
	types[4] = TEST_TYPE_ENCHANTED;
	for (i = 0; i < G_N_ELEMENTS(types); i++) {
		g_autoptr(GError) error = NULL;

		g_assert_true(lf_effect_registry_register_type(registry, types[i], "test", TRUE, &error));
		g_assert_no_error(error);
	}
}

/* =========================================================================
 * A session with the M3 and M5 fixtures
 * ========================================================================= */

typedef struct {
	LfTsWorld            world;
	LfSession           *session;
	LfPlayer            *player;
	LfItemTemplateTable *templates;
	LfEffectRegistry    *registry;
	LfEffectManager     *manager;
} Fixture;

static void
fixture_setup(Fixture *f)
{
	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm5_add_m5_data(f->world.arena2);
	f->session = lf_ts_world_new_session(&f->world);
	f->player = lf_session_get_player(f->session);
	f->templates = lf_session_get_item_templates(f->session);
	g_assert_nonnull(f->player);
	g_assert_nonnull(f->templates);
	f->registry = lf_magic_get_registry(lf_session_get_magic(f->session));
	f->manager = lf_entity_get_effects(LF_ENTITY(f->player));
	register_test_effects(f->registry);
}

static void
fixture_teardown(Fixture *f)
{
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* an item of @template_index in the player's inventory (borrowed) */
static LfItem *
carried(
	Fixture *f,
	gint     template_index
){
	g_autoptr(LfItem) item = NULL;

	item = lf_tm5_item(f->templates, template_index);
	return lf_item_collection_add(lf_entity_get_items(LF_ENTITY(f->player)), item);
}

/* the live effect @key of @manager's bundles of @type, NULL when none */
static gboolean
has_bundle_type(
	LfEffectManager *manager,
	LfBundleType     type
){
	return lf_effect_manager_count_bundles(manager, type) > 0;
}

/* =========================================================================
 * Keys and combined settings
 * ========================================================================= */

static void
test_classic_keys(void)
{
	g_assert_cmpstr(lf_enchant_classic_effect_key(LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, 97), ==,
	                "CastWhenUsed");
	g_assert_cmpstr(lf_enchant_classic_effect_key(LF_ENCHANTMENT_TYPE_BAD_REP_WITH, 0), ==,
	                "BadRepWith");
	g_assert_cmpstr(lf_enchant_classic_effect_key(LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, 9),
	                ==, "Azuras_Star");
	g_assert_cmpstr(lf_enchant_classic_effect_key(LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, 22),
	                ==, "Ebony_Blade");
	g_assert_null(lf_enchant_classic_effect_key(LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, 23));
	g_assert_null(lf_enchant_classic_effect_key(LF_ENCHANTMENT_TYPE_NONE, 0));
	g_assert_null(lf_enchant_classic_effect_key(40, 0));
}

static void
test_item_settings(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(GPtrArray) all = NULL;
	g_autoptr(LfItem) plain = NULL;
	g_autoptr(GPtrArray) none = NULL;
	g_autoptr(LfItem) item = NULL;
	const LfEnchantmentSettings *s;

	templates = lf_tm5_item_templates(0);
	registry = lf_effect_registry_new_builtin();
	register_test_effects(registry);

	/* --- nothing on a plain item --- */
	plain = lf_tm5_item(templates, LF_TM5_TEMPLATE_RING);
	none = lf_enchant_get_item_settings(plain, registry);
	g_assert_cmpuint(none->len, ==, 0);
	g_assert_false(lf_enchant_is_usable(plain, registry));

	/* --- classic first (an unknown type skipped), then custom --- */
	item = lf_tm5_item(templates, LF_TM5_TEMPLATE_RING);
	lf_item_add_enchantment(item, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, 97);
	lf_item_add_enchantment(item, 40, 1);
	lf_item_add_enchantment(item, LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, 3);
	lf_item_add_custom_enchantment(item, KEY_HELD, "fortify");
	all = lf_enchant_get_item_settings(item, registry);
	g_assert_cmpuint(all->len, ==, 3);

	s = (const LfEnchantmentSettings *)g_ptr_array_index(all, 0);
	g_assert_cmpstr(s->effect_key, ==, "CastWhenUsed");
	g_assert_cmpint(s->classic_type, ==, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED);
	g_assert_cmpint(s->classic_param, ==, 97);
	g_assert_null(s->custom_param);

	s = (const LfEnchantmentSettings *)g_ptr_array_index(all, 1);
	g_assert_cmpstr(s->effect_key, ==, "Hircine_Ring");
	g_assert_cmpint(s->classic_param, ==, 3);

	/* the registered effect's offer gives names and cost */
	s = (const LfEnchantmentSettings *)g_ptr_array_index(all, 2);
	g_assert_cmpstr(s->effect_key, ==, KEY_HELD);
	g_assert_cmpint(s->classic_type, ==, LF_ENCHANTMENT_TYPE_NONE);
	g_assert_cmpstr(s->custom_param, ==, "fortify");
	g_assert_cmpstr(s->primary_display_name, ==, "Test Power");
	g_assert_cmpint(s->enchant_cost, ==, 300);

	g_assert_true(lf_enchant_is_usable(item, registry));
}

/* =========================================================================
 * Equipping a constant effect
 * ========================================================================= */

static void
test_equip_constant(void)
{
	Fixture f;
	LfEquipTable *equip;
	LfItem *ring;
	gint strength;

	fixture_setup(&f);
	equip = lf_entity_get_equipment(LF_ENTITY(f.player));
	strength = lf_entity_get_attribute(LF_ENTITY(f.player), LF_ATTRIBUTE_STRENGTH);

	ring = carried(&f, LF_TM5_TEMPLATE_RING);
	lf_item_add_custom_enchantment(ring, KEY_HELD, "fortify");

	/* --- equipping starts a held bundle tied to the ring --- */
	g_assert_cmpint(lf_equip_table_equip(equip, ring, NULL), !=, LF_EQUIP_SLOT_NONE);
	g_assert_true(has_bundle_type(f.manager, LF_BUNDLE_TYPE_HELD_MAGIC_ITEM));
	g_assert_true(lf_effect_manager_has_effect(f.manager, KEY_HELD));
	g_assert_true(lf_live_bundle_get_from_equipped_item(lf_effect_manager_get_bundle(f.manager, 0)) ==
	              ring);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(f.player), LF_ATTRIBUTE_STRENGTH), ==,
	                strength + HELD_STRENGTH);

	/* --- it survives magic rounds while worn --- */
	lf_magic_run_rounds(lf_session_get_magic(f.session), f.session, 30);
	g_assert_true(lf_effect_manager_has_effect(f.manager, KEY_HELD));

	/* --- taking it off ends it --- */
	g_assert_true(lf_equip_table_unequip(equip, ring));
	g_assert_false(lf_effect_manager_has_effect(f.manager, KEY_HELD));
	lf_effect_manager_update(f.manager, 0.0);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(f.player), LF_ATTRIBUTE_STRENGTH), ==,
	                strength);

	/* --- a plain item starts nothing --- */
	g_assert_cmpint(lf_equip_table_equip(equip, carried(&f, LF_TM5_TEMPLATE_RING), NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	g_assert_cmpuint(lf_effect_manager_count_bundles(f.manager, LF_BUNDLE_TYPE_HELD_MAGIC_ITEM),
	                 ==, 0);
	fixture_teardown(&f);
}

/* a worn ring's effect is saved with the entity and comes back tied to it */
static void
test_equip_saves(void)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfPlayer) other = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *restored;
	LfLiveBundle *bundle;
	LfItem *ring;
	LfItem *worn;
	Fixture f;
	gint strength;
	guint i;

	fixture_setup(&f);
	strength = lf_entity_get_attribute(LF_ENTITY(f.player), LF_ATTRIBUTE_STRENGTH);
	ring = carried(&f, LF_TM5_TEMPLATE_RING);
	lf_item_add_custom_enchantment(ring, KEY_HELD, "fortify");
	lf_item_set_time_effects_rerolled(ring, 1234);
	lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(f.player)), ring, NULL);
	state = lf_entity_save_state(LF_ENTITY(f.player));

	/* --- another entity of the same session restores it --- */
	other = lf_player_new(NULL, NULL);
	restored = lf_entity_get_effects(LF_ENTITY(other));
	lf_effect_manager_set_session(restored, f.session);
	g_assert_true(lf_entity_restore_state(LF_ENTITY(other), state, f.templates, &error));
	g_assert_no_error(error);

	bundle = NULL;
	for (i = 0; i < lf_effect_manager_get_bundle_count(restored); i++)
		if (lf_live_bundle_get_bundle_type(lf_effect_manager_get_bundle(restored, i)) ==
		    LF_BUNDLE_TYPE_HELD_MAGIC_ITEM)
			bundle = lf_effect_manager_get_bundle(restored, i);
	g_assert_nonnull(bundle);
	worn = lf_live_bundle_get_from_equipped_item(bundle);
	g_assert_nonnull(worn);
	g_assert_cmpuint(lf_item_get_uid(worn), ==, lf_item_get_uid(ring));
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(other)), worn));
	g_assert_cmpuint(lf_item_get_custom_enchantment_count(worn), ==, 1);
	g_assert_cmpuint(lf_item_get_time_effects_rerolled(worn), ==, 1234);
	lf_effect_manager_update(restored, 0.0);
	g_assert_cmpint(lf_entity_get_attribute(LF_ENTITY(other), LF_ATTRIBUTE_STRENGTH), ==,
	                strength + HELD_STRENGTH);
	fixture_teardown(&f);
}

/* =========================================================================
 * Using charges
 * ========================================================================= */

static void
test_use_charges(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) made = NULL;
	LfItemCollection *items;
	LfMagicDef *magic_def;
	LfItem *wand;
	LfItem *plain;
	Fixture f;
	gint health;

	fixture_setup(&f);
	items = lf_entity_get_items(LF_ENTITY(f.player));
	magic_def = lf_magic_get_magic_def(lf_session_get_magic(f.session));
	g_assert_nonnull(magic_def);

	/* --- the ring of MAGIC.DEF: cast when used Balm, 20 uses --- */
	made = lf_magic_items_create(magic_def, LF_TM5_MAGIC_RING, f.templates, 1,
	                             lf_session_get_random(f.session), &error);
	g_assert_no_error(error);
	wand = lf_item_collection_add(items, made);
	g_assert_true(lf_enchant_is_usable(wand, f.registry));
	g_assert_cmpint(lf_item_get_condition(wand), ==, 20);

	/* --- a use: the caster-only spell lands, ten uses gone --- */
	lf_entity_set_health(LF_ENTITY(f.player), 1);
	health = lf_entity_get_health(LF_ENTITY(f.player));
	g_assert_true(lf_enchant_use_item(f.manager, wand, items, &error));
	g_assert_no_error(error);
	g_assert_true(lf_effect_manager_has_effect(f.manager, LF_EFFECT_KEY_HEAL_HEALTH));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(f.player)), >, health);
	g_assert_cmpint(lf_item_get_condition(wand), ==, 10);
	g_assert_true(lf_item_collection_contains(items, wand));

	/* --- the last charge breaks it and it is gone --- */
	g_assert_true(lf_enchant_use_item(f.manager, wand, items, &error));
	g_assert_no_error(error);
	g_assert_false(lf_item_collection_contains(items, wand));

	/* --- an item without a "used" power cannot be used --- */
	plain = carried(&f, LF_TM5_TEMPLATE_RING);
	lf_item_add_custom_enchantment(plain, KEY_HELD, "fortify");
	g_assert_false(lf_enchant_use_item(f.manager, plain, items, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_true(lf_item_collection_contains(items, plain));
	fixture_teardown(&f);
}

/* lowering condition by hand: breaking unequips and removes */
static void
test_breaking(void)
{
	LfItemCollection *items;
	LfEquipTable *equip;
	LfItem *ring;
	Fixture f;

	fixture_setup(&f);
	items = lf_entity_get_items(LF_ENTITY(f.player));
	equip = lf_entity_get_equipment(LF_ENTITY(f.player));
	ring = carried(&f, LF_TM5_TEMPLATE_RING);
	lf_item_add_custom_enchantment(ring, KEY_HELD, "fortify");
	lf_item_set_condition(ring, 5);
	lf_equip_table_equip(equip, ring, NULL);
	g_assert_true(lf_effect_manager_has_effect(f.manager, KEY_HELD));

	g_assert_false(lf_enchant_lower_condition(f.manager, ring, 2, items));
	g_assert_cmpint(lf_item_get_condition(ring), ==, 3);
	g_assert_true(lf_item_collection_contains(items, ring));

	g_object_ref(ring);
	g_assert_true(lf_enchant_lower_condition(f.manager, ring, 10, items));
	g_assert_cmpint(lf_item_get_condition(ring), ==, 0);
	g_assert_cmpint(lf_equip_table_get_slot(equip, ring), ==, LF_EQUIP_SLOT_NONE);
	g_assert_false(lf_effect_manager_has_effect(f.manager, KEY_HELD));
	g_assert_false(lf_item_collection_contains(items, ring));
	g_object_unref(ring);
	fixture_teardown(&f);
}

/* =========================================================================
 * Strikes, magic rounds, rerolls
 * ========================================================================= */

static void
test_strikes(void)
{
	g_autoptr(LfPlayer) target = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) blade = NULL;
	LfItem *weapon;
	Fixture f;
	gint condition;

	fixture_setup(&f);
	g_assert_cmpuint(lf_entity_get_load_id(LF_ENTITY(f.player)), ==, LF_ENTITY_PLAYER_LOAD_ID);
	blade = lf_item_new_weapon(f.templates, 0, 1, &error);
	g_assert_no_error(error);
	weapon = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(f.player)), blade);
	lf_item_add_custom_enchantment(weapon, KEY_STRIKES, "edge");
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(f.player)), weapon, NULL),
	                ==, LF_EQUIP_SLOT_RIGHT_HAND);
	condition = lf_item_get_condition(weapon);

	target = lf_player_new(NULL, NULL);
	lf_entity_set_hook_bus(LF_ENTITY(target), f.world.hooks);
	lf_entity_set_load_id(LF_ENTITY(target), 4242);
	lf_entity_set_max_health(LF_ENTITY(target), 100);
	lf_entity_set_health(LF_ENTITY(target), 100);

	/* --- a weapon hit gains the strike's damage and wears the blade --- */
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(target), 10, LF_DAMAGE_SOURCE_MELEE,
	                                 LF_ENTITY(f.player)), ==, 10 + STRIKE_BONUS);
	g_assert_cmpint(lf_item_get_condition(weapon), ==, condition - 1);

	/* --- spells and falls are no strikes --- */
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(target), 10, LF_DAMAGE_SOURCE_SPELL,
	                                 LF_ENTITY(f.player)), ==, 10);
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(target), 3, LF_DAMAGE_SOURCE_MELEE, NULL), ==, 3);
	fixture_teardown(&f);
}

static void
test_rounds_and_reroll(void)
{
	LfWorldTime *clock;
	LfItem *ring;
	Fixture f;

	fixture_setup(&f);
	clock = lf_session_get_world_time(f.session);
	ring = carried(&f, LF_TM5_TEMPLATE_RING);
	lf_item_add_custom_enchantment(ring, KEY_ROUND, "count");
	round_calls = 0;
	reroll_calls = 0;
	lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(f.player)), ring, NULL);
	g_assert_true(has_bundle_type(f.manager, LF_BUNDLE_TYPE_HELD_MAGIC_ITEM));

	/* --- a magic round per round while worn --- */
	lf_magic_run_rounds(lf_session_get_magic(f.session), f.session, 3);
	g_assert_cmpint(round_calls, ==, 3);

	/* --- the reroll waits for the end of a rest --- */
	g_assert_cmpint(reroll_calls, ==, 0);
	lf_hook_bus_emit_simple(f.world.hooks, LF_HOOK_REST_END);
	g_assert_cmpint(reroll_calls, ==, 1);
	g_assert_cmpuint(lf_item_get_time_effects_rerolled(ring), ==, lf_world_time_to_classic(clock));

	/* --- not again before six hours --- */
	lf_magic_run_rounds(lf_session_get_magic(f.session), f.session, 1);
	lf_hook_bus_emit_simple(f.world.hooks, LF_HOOK_REST_END);
	g_assert_cmpint(reroll_calls, ==, 1);

	/* --- taken off: no more rounds --- */
	lf_equip_table_unequip(lf_entity_get_equipment(LF_ENTITY(f.player)), ring);
	lf_magic_run_rounds(lf_session_get_magic(f.session), f.session, 2);
	g_assert_cmpint(round_calls, ==, 4);
	fixture_teardown(&f);
}

/* the default player is replaced (new game, script): its worn gear starts */
static void
test_player_follow(void)
{
	g_autoptr(LfPlayer) next = NULL;
	g_autoptr(LfItem) ring = NULL;
	LfEffectManager *manager;
	Fixture f;

	fixture_setup(&f);
	next = lf_player_new(NULL, NULL);
	ring = lf_tm5_item(f.templates, LF_TM5_TEMPLATE_RING);
	lf_item_add_custom_enchantment(ring, KEY_HELD, "fortify");
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(next)), ring);
	lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(next)), ring, NULL);
	lf_session_set_player(f.session, next);
	manager = lf_entity_get_effects(LF_ENTITY(next));
	g_assert_false(lf_effect_manager_has_effect(manager, KEY_HELD));

	/* the next tick binds the new player */
	lf_session_step(f.session, lf_session_get_fixed_dt(f.session));
	g_assert_true(lf_effect_manager_has_effect(manager, KEY_HELD));

	/* and its equipment changes run payloads from then on */
	lf_equip_table_unequip(lf_entity_get_equipment(LF_ENTITY(next)), ring);
	g_assert_false(lf_effect_manager_has_effect(manager, KEY_HELD));
	fixture_teardown(&f);
}

/* =========================================================================
 * Capacity, costs and the item maker
 * ========================================================================= */

static void
test_capacity(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) iron = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LfItem) leather = NULL;
	g_autoptr(LfItem) ebony = NULL;
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(LfItemTemplateTable) empty = NULL;
	g_autoptr(LfItem) nothing = NULL;

	templates = lf_tm5_item_templates(1000);
	iron = lf_item_new_weapon(templates, 0, 0, NULL);
	steel = lf_item_new_weapon(templates, 0, 1, NULL);
	daedric = lf_item_new_weapon(templates, 0, 9, NULL);
	leather = lf_item_new_armor(templates, 0, 0x0000, NULL);
	ebony = lf_item_new_armor(templates, 0, 0x0207, NULL);
	ring = lf_tm5_item(templates, LF_TM5_TEMPLATE_RING);
	g_assert_cmpint(lf_enchant_get_capacity(iron), ==, 750);
	g_assert_cmpint(lf_enchant_get_capacity(steel), ==, 1000);
	g_assert_cmpint(lf_enchant_get_capacity(daedric), ==, 3000);
	g_assert_cmpint(lf_enchant_get_capacity(leather), ==, 1000);
	g_assert_cmpint(lf_enchant_get_capacity(ebony), ==, 2000);
	g_assert_cmpint(lf_enchant_get_capacity(ring), ==, 1000);

	empty = lf_tm5_item_templates(0);
	nothing = lf_tm5_item(empty, LF_TM5_TEMPLATE_RING);
	g_assert_cmpint(lf_enchant_get_capacity(nothing), ==, 0);
}

static void
test_item_maker(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(GPtrArray) settings = NULL;
	g_autoptr(GPtrArray) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(GPtrArray) applied = NULL;
	g_autofree gchar *name = NULL;
	LfEnchantmentSettings *s;
	gint points;
	gint gold;
	guint i;

	templates = lf_tm5_item_templates(500);
	registry = lf_effect_registry_new_builtin();
	register_test_effects(registry);

	/* --- totals: a power, a side effect, a forced child --- */
	settings = offer(KEY_ENCHANTED, "mark", 300);
	s = lf_enchantment_settings_new(KEY_HELD, LF_ENCHANTMENT_TYPE_NONE, LF_ENCHANTMENT_PARAM_NONE);
	s->custom_param = g_strdup("fortify");
	s->enchant_cost = -100;
	g_ptr_array_add(settings, s);
	s = lf_enchantment_settings_new("CastWhenUsed", LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, 97);
	s->enchant_cost = 50;
	s->parent_enchantment = 1;
	g_ptr_array_add(settings, s);
	lf_enchant_get_settings_cost(registry, settings, &points, &gold);
	g_assert_cmpint(points, ==, 200);
	g_assert_cmpint(gold, ==, 3500);
	lf_enchant_get_settings_cost(registry, settings, NULL, NULL);

	/* --- refusals leave the item alone --- */
	ring = lf_tm5_item(templates, LF_TM5_TEMPLATE_RING);
	lf_item_add_enchantment(ring, LF_ENCHANTMENT_TYPE_ABSORBS_SPELLS, 0);
	((LfEnchantmentSettings *)g_ptr_array_index(settings, 0))->enchant_cost = 900;
	enchanted_calls = 0;
	g_assert_false(lf_enchant_apply(ring, registry, settings, "Nope", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(enchanted_calls, ==, 0);
	g_assert_cmpuint(lf_item_get_enchantment_count(ring), ==, 1);
	g_assert_null(lf_item_get_custom_name(ring));

	bad = g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
	g_assert_false(lf_enchant_apply(ring, registry, bad, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_ptr_array_add(bad, lf_enchantment_settings_new(KEY_HELD, LF_ENCHANTMENT_TYPE_NONE,
	                                                 LF_ENCHANTMENT_PARAM_NONE));
	g_assert_false(lf_enchant_apply(ring, registry, bad, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* --- success: replaced, named, identified, payload ran --- */
	((LfEnchantmentSettings *)g_ptr_array_index(settings, 0))->enchant_cost = 300;
	lf_item_set_identified(ring, FALSE);
	g_assert_true(lf_enchant_apply(ring, registry, settings, "Band of Tests", NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(enchanted_calls, ==, 1);
	g_assert_cmpint(lf_item_get_enchantment_points(ring), ==, 99);
	g_assert_true(lf_item_is_identified(ring));
	name = lf_item_get_name(ring);
	g_assert_cmpstr(name, ==, "Band of Tests");
	g_assert_cmpuint(lf_item_get_enchantment_count(ring), ==, 1);
	g_assert_cmpuint(lf_item_get_custom_enchantment_count(ring), ==, 2);
	applied = lf_enchant_get_item_settings(ring, registry);
	g_assert_cmpuint(applied->len, ==, 3);
	g_assert_cmpstr(((LfEnchantmentSettings *)g_ptr_array_index(applied, 0))->effect_key, ==,
	                "CastWhenUsed");
	for (i = 1; i < applied->len; i++)
		g_assert_nonnull(((LfEnchantmentSettings *)g_ptr_array_index(applied, i))->custom_param);
}

/* the item maker on a worn item: the owner takes it off first */
static void
test_item_maker_owner(void)
{
	g_autoptr(GPtrArray) settings = NULL;
	g_autoptr(GError) error = NULL;
	LfEquipTable *equip;
	LfItem *ring;
	Fixture f;

	fixture_setup(&f);
	equip = lf_entity_get_equipment(LF_ENTITY(f.player));
	ring = carried(&f, LF_TM5_TEMPLATE_RING);
	lf_item_add_custom_enchantment(ring, KEY_HELD, "fortify");
	lf_equip_table_equip(equip, ring, NULL);
	g_assert_true(lf_effect_manager_has_effect(f.manager, KEY_HELD));

	/* the session's templates carry no enchantment points: free powers only */
	settings = offer(KEY_ENCHANTED, "mark", 0);
	g_assert_true(lf_enchant_apply(ring, f.registry, settings, NULL, LF_ENTITY(f.player), &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_equip_table_get_slot(equip, ring), ==, LF_EQUIP_SLOT_NONE);
	g_assert_false(lf_effect_manager_has_effect(f.manager, KEY_HELD));
	g_assert_cmpuint(lf_item_get_custom_enchantment_count(ring), ==, 1);
	fixture_teardown(&f);
}

/* =========================================================================
 * Classic costs and MAGIC.DEF items
 * ========================================================================= */

static void
test_casting_cost(void)
{
	g_autoptr(LfSpellsStd) spells = NULL;
	const LfSpellRecord *balm;
	const LfSpellRecord *spark;
	LfSpellRecord copy;

	spells = lf_tm5_spells();
	balm = lf_spells_std_lookup(spells, LF_TM5_SPELL_BALM);
	spark = lf_spells_std_lookup(spells, LF_TM5_SPELL_SPARK);
	g_assert_nonnull(balm);
	g_assert_nonnull(spark);

	/* Heal Health: settings type 5, row 7 (5, 7): (5 x 3 + 2 x 7) x 60 % = 17, caster x 2 / 2 */
	g_assert_cmpint(lf_enchant_classic_casting_cost(balm), ==, 17);
	/* Damage Health: (5 x 5 + 1 x 7) x 60 % = 19, at range x 3 / 2 = 28 */
	g_assert_cmpint(lf_enchant_classic_casting_cost(spark), ==, 28);
	g_assert_cmpint(lf_enchant_spell_enchant_cost(spells, LF_TM5_SPELL_BALM), ==, 170);
	g_assert_cmpint(lf_enchant_spell_enchant_cost(spells, 200), ==, 0);
	g_assert_cmpint(lf_enchant_spell_enchant_cost(NULL, LF_TM5_SPELL_BALM), ==, 0);

	/* nothing usable costs the minimum 5 */
	copy = *balm;
	copy.effects[0].type = -1;
	g_assert_cmpint(lf_enchant_classic_casting_cost(&copy), ==, 5);
	copy.effects[0].type = 99;
	g_assert_cmpint(lf_enchant_classic_casting_cost(&copy), ==, 5);
}

static void
test_magic_def_items(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMagicDef) magic_def = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(LfItem) relic = NULL;
	g_autoptr(LfItem) missing = NULL;
	g_autoptr(LfItem) any = NULL;
	g_autofree gchar *name = NULL;
	gint archive;
	gint record;
	gint type;
	gint param;

	bytes = lf_tm5_magic_def();
	magic_def = lf_magic_def_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	templates = lf_tm5_item_templates(0);
	spells = lf_tm5_spells();
	random = lf_random_new(7);

	/* --- artifacts --- */
	g_assert_cmpuint(lf_magic_items_get_artifact_count(magic_def), ==, 1);
	g_assert_cmpint(lf_magic_items_find_artifact(magic_def, "invented RELIC"), ==,
	                LF_TM5_MAGIC_RELIC);
	g_assert_cmpint(lf_magic_items_find_artifact(magic_def, "Invented Ring"), ==, -1);
	g_assert_cmpint(lf_magic_items_find_artifact(magic_def, "nothing"), ==, -1);
	g_assert_cmpint(lf_magic_items_artifact_index(magic_def, LF_TM5_MAGIC_RELIC), ==, 0);
	g_assert_cmpint(lf_magic_items_artifact_index(magic_def, LF_TM5_MAGIC_RING), ==, -1);
	g_assert_cmpint(lf_magic_items_artifact_index(magic_def, 9), ==, -1);

	/* --- a regular item: name, enchantments, uses, worth, unidentified --- */
	ring = lf_magic_items_create_full(magic_def, LF_TM5_MAGIC_RING, templates, 3,
	                                  LF_MOBILE_GENDER_MALE, spells, NULL, random, &error);
	g_assert_no_error(error);
	g_assert_nonnull(ring);
	/* unidentified: the base item's name only (DFU ResolveItemName) */
	name = lf_item_get_name(ring);
	g_assert_cmpstr(name, !=, "Invented Ring");
	g_assert_cmpint(lf_item_get_group(ring), ==, LF_ITEM_GROUP_JEWELLERY);
	g_assert_cmpuint(lf_item_get_enchantment_count(ring), ==, 1);
	g_assert_true(lf_item_get_enchantment(ring, 0, &type, &param));
	g_assert_cmpint(type, ==, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED);
	g_assert_cmpint(param, ==, LF_TM5_SPELL_BALM);
	g_assert_cmpint(lf_item_get_condition(ring), ==, 20);
	g_assert_cmpint(lf_item_get_max_condition(ring), ==, 20);
	g_assert_cmpint(lf_item_get_value(ring), ==, 170);
	g_assert_false(lf_item_is_identified(ring));
	g_assert_false(lf_item_is_artifact(ring));
	lf_item_set_identified(ring, TRUE);
	g_free(name);
	name = lf_item_get_name(ring);
	g_assert_cmpstr(name, ==, "Invented Ring");

	/* --- the artifact: base weapon, MAGIC.DEF worth, image, identified --- */
	relic = lf_magic_items_create_full(magic_def, LF_TM5_MAGIC_RELIC, templates, 3,
	                                   LF_MOBILE_GENDER_FEMALE, spells, NULL, random, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_group(relic), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(lf_item_get_group_index(relic), ==, 1);
	g_assert_cmpint(lf_item_get_material(relic), ==, 2);
	g_assert_cmpint(lf_item_get_value(relic), ==, 1500);
	g_assert_cmpint(lf_item_get_condition(relic), ==, 20);
	g_assert_true(lf_item_is_artifact(relic));
	g_assert_cmpint(lf_item_get_artifact(relic), ==, LF_TM5_MAGIC_RELIC);
	g_assert_true(lf_item_is_identified(relic));
	g_assert_true(lf_enchant_table_artifact_texture(0, TRUE, &archive, &record));
	g_assert_cmpint(archive, ==, 433);
	g_assert_cmpint(record, ==, 12);
	g_assert_true(lf_item_get_enchantment(relic, 0, &type, &param));
	g_assert_cmpstr(lf_enchant_classic_effect_key(type, param), ==, "Hircine_Ring");

	/* --- a bad index; random picks only regular items --- */
	missing = lf_magic_items_create(magic_def, 7, templates, 1, random, &error);
	g_assert_null(missing);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	any = lf_magic_items_create_random(magic_def, templates, 1, random, &error);
	g_assert_no_error(error);
	g_assert_false(lf_item_is_artifact(any));
	g_assert_cmpuint(lf_item_get_enchantment_count(any), ==, 1);
}

/* the worth of each classic power class */
static void
test_magic_item_value(void)
{
	LfMagicItemTemplate t;
	guint i;

	memset(&t, 0, sizeof(t));
	for (i = 0; i < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; i++)
		t.enchantment_types[i] = -1;
	g_assert_cmpint(lf_magic_items_get_value(&t, NULL, NULL), ==, 0);

	t.enchantment_types[0] = LF_ENCHANTMENT_TYPE_ABSORBS_SPELLS;   /* 1500 */
	t.enchantment_types[1] = LF_ENCHANTMENT_TYPE_POTENT_VS;        /* param 2: 1000 */
	t.enchantment_params[1] = 2;
	t.enchantment_types[2] = LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES; /* side effect: 0 */
	t.enchantment_types[3] = LF_ENCHANTMENT_TYPE_GOOD_REP_WITH;    /* param 9: outside, 0 */
	t.enchantment_params[3] = 9;
	t.enchantment_types[4] = LF_ENCHANTMENT_TYPE_SOUL_BOUND;       /* no catalog: 0 */
	g_assert_cmpint(lf_magic_items_get_value(&t, NULL, NULL), ==, 2500);
	g_assert_cmpint(lf_enchant_table_non_param_cost(LF_ENCHANTMENT_TYPE_FEATHER_WEIGHT), ==, 100);
	g_assert_cmpint(lf_enchant_table_param_cost(LF_ENCHANTMENT_TYPE_GOOD_REP_WITH, 5), ==, 5000);
	g_assert_cmpint(lf_enchant_table_param_cost(99, 0), ==, 0);
}

/* =========================================================================
 * Potions
 * ========================================================================= */

/* the number of recipe rows whose effect @registry knows */
static guint
expected_recipes(LfEffectRegistry *registry)
{
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GVariant) recipes = NULL;
	guint count;
	gsize i;

	data = lf_ti_table_data("potion-recipes");
	recipes = g_variant_lookup_value(data, "recipes", G_VARIANT_TYPE("av"));
	g_assert_nonnull(recipes);
	count = 0;
	for (i = 0; i < g_variant_n_children(recipes); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) row = NULL;
		const gchar *effect;

		boxed = g_variant_get_child_value(recipes, i);
		row = g_variant_get_variant(boxed);
		g_assert_true(g_variant_lookup(row, "effect", "&s", &effect));
		if (lf_effect_registry_has_key(registry, effect))
			count++;
	}
	return count;
}

static gint
healing_key(void)
{
	gint ingredients[4];

	ingredients[0] = LF_TM5_INGREDIENT_TROLL;
	ingredients[1] = LF_TM5_INGREDIENT_ELIXIR;
	ingredients[2] = LF_TM5_INGREDIENT_MERCURY;
	ingredients[3] = LF_TM5_INGREDIENT_BERRIES;
	return lf_potion_recipe_key_for_ingredients(ingredients, 4);
}

static void
test_potion_register(void)
{
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfEffectRegistry) empty = NULL;
	g_autoptr(GArray) keys = NULL;
	const LfPotionRecipe *healing;
	guint expected;
	guint indexed;

	registry = lf_effect_registry_new_builtin();
	expected = expected_recipes(registry);
	g_assert_cmpuint(expected, >=, 2);
	indexed = lf_potion_register_recipes(registry, lf_tables_get_default());
	g_assert_cmpuint(indexed, ==, expected);
	keys = lf_effect_registry_get_recipe_keys(registry);
	g_assert_cmpuint(keys->len, >=, expected);

	/* healing: Heal-Health, 50 gold, image 15, 5-5 + 9-9 per level */
	healing = lf_effect_registry_get_recipe(registry, healing_key());
	g_assert_nonnull(healing);
	g_assert_cmpstr(healing->name, ==, "healing");
	g_assert_cmpstr(healing->effect_key, ==, LF_EFFECT_KEY_HEAL_HEALTH);
	g_assert_cmpint(healing->price, ==, 50);
	g_assert_cmpint(healing->texture_record, ==, 15);
	g_assert_cmpint(healing->settings.magnitude_base_min, ==, 5);
	g_assert_cmpint(healing->settings.magnitude_plus_max, ==, 9);
	g_assert_cmpint(healing->settings.duration_base, ==, 1);
	g_assert_cmpstr(lf_potion_get_recipe_name(registry, healing_key()), ==, "Healing");
	g_assert_null(lf_potion_get_recipe_name(registry, 12345));

	/* a second call indexes nothing new */
	g_assert_cmpuint(lf_potion_register_recipes(registry, lf_tables_get_default()), ==, expected);

	/* without the effects nothing is indexed */
	empty = lf_effect_registry_new();
	g_assert_cmpuint(lf_potion_register_recipes(empty, lf_tables_get_default()), ==, 0);
}

static void
test_potion_items(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) potion = NULL;
	g_autoptr(LfItem) other = NULL;
	g_autoptr(LfItem) none = NULL;
	g_autoptr(LfItem) recipe = NULL;
	g_autoptr(LfItemCollection) bag = NULL;
	gint archive;

	templates = lf_tm5_item_templates(0);
	registry = lf_effect_registry_new_builtin();
	lf_potion_register_recipes(registry, lf_tables_get_default());
	random = lf_random_new(11);

	/* --- a stack of healing: the bottle, the recipe's price and image --- */
	potion = lf_potion_create_item(registry, templates, healing_key(), 3, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(potion), ==, LF_TM5_TEMPLATE_BOTTLE);
	g_assert_cmpint(lf_item_get_potion_recipe(potion), ==, healing_key());
	g_assert_cmpint(lf_item_get_stack_count(potion), ==, 3);
	g_assert_cmpint(lf_item_get_value(potion), ==, 50);
	{
		g_autoptr(GVariant) state = NULL;

		gint record;
		gint shown_archive;
		gint shown_record;

		state = lf_item_save_state(potion);
		g_assert_true(g_variant_lookup(state, "archive", "i", &archive));
		g_assert_cmpint(archive, ==, 205);
		g_assert_true(g_variant_lookup(state, "record", "i", &record));
		/* the inventory shows the recipe's image, not the bottle's */
		lf_item_get_inventory_texture(potion, &shown_archive, &shown_record);
		g_assert_cmpint(shown_archive, ==, 205);
		g_assert_cmpint(shown_record, ==, record);
	}

	/* the same recipe stacks; the bag keeps one stack of four */
	other = lf_potion_create_item(registry, templates, healing_key(), 1, &error);
	g_assert_no_error(error);
	bag = lf_item_collection_new();
	lf_item_collection_add(bag, potion);
	lf_item_collection_add(bag, other);
	g_assert_cmpuint(lf_item_collection_get_count(bag), ==, 1);
	g_assert_cmpint(lf_item_get_stack_count(potion), ==, 4);

	/* --- unknown recipes are refused --- */
	none = lf_potion_create_item(registry, templates, 777, 1, &error);
	g_assert_null(none);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- random potions and recipes come from the registered recipes --- */
	g_clear_object(&none);
	none = lf_potion_create_random(registry, templates, random, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_effect_registry_get_recipe(registry, lf_item_get_potion_recipe(none)));
	recipe = lf_potion_create_recipe_item(registry, templates, random);
	g_assert_nonnull(recipe);
	g_assert_cmpint(lf_item_get_group(recipe), ==, LF_ITEM_GROUP_MISC_ITEMS);
	g_assert_nonnull(lf_effect_registry_get_recipe(registry, lf_item_get_potion_recipe(recipe)));
}

static void
test_potion_drink(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfPlayer) drinker = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) potion = NULL;
	g_autoptr(LfItem) bogus = NULL;
	LfEffectRegistry *registry;
	LfEffectManager *manager;
	LfItemCollection *items;
	LfLiveBundle *bundle;

	/* a manager without a session uses the default registry */
	registry = lf_effect_registry_get_default();
	lf_potion_register_recipes(registry, lf_tables_get_default());
	templates = lf_tm5_item_templates(0);
	drinker = lf_player_new(NULL, NULL);
	manager = lf_entity_get_effects(LF_ENTITY(drinker));
	items = lf_entity_get_items(LF_ENTITY(drinker));
	lf_entity_set_health(LF_ENTITY(drinker), 1);

	potion = lf_potion_create_item(registry, templates, healing_key(), 2, &error);
	g_assert_no_error(error);
	lf_item_collection_add(items, potion);

	/* --- drunk: a caster-only potion bundle, health up, one bottle less --- */
	g_assert_true(lf_potion_drink(manager, potion, items, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_effect_manager_count_bundles(manager, LF_BUNDLE_TYPE_POTION), ==, 1);
	bundle = lf_effect_manager_get_bundle(manager, 0);
	g_assert_cmpint(lf_live_bundle_get_target(bundle), ==, LF_EFFECT_TARGET_CASTER);
	g_assert_cmpstr(lf_live_bundle_get_name(bundle), ==, "Healing");
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(drinker)), >, 1);
	g_assert_cmpint(lf_item_get_stack_count(potion), ==, 1);

	/* --- the last one leaves the inventory --- */
	g_assert_true(lf_potion_drink(manager, potion, items, &error));
	g_assert_false(lf_item_collection_contains(items, potion));

	/* --- a potion of an unknown recipe --- */
	bogus = lf_tm5_item(templates, LF_TM5_TEMPLATE_BOTTLE);
	lf_item_set_potion_recipe(bogus, 777);
	g_assert_false(lf_potion_drink(manager, bogus, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* purification brews Cure-Disease with Heal-Health and Invisibility-Normal */
static void
test_potion_secondary(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfPlayer) drinker = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) potion = NULL;
	g_autoptr(LfEffectProperties) cure = NULL;
	g_autoptr(LfEffectProperties) invisible = NULL;
	LfEffectRegistry *registry;
	LfEffectManager *manager;
	LfLiveBundle *bundle;
	gint ingredients[8];

	/* stand-ins until the Restoration and Illusion ports are merged */
	registry = lf_effect_registry_get_default();
	cure = lf_effect_properties_new("Cure-Disease");
	invisible = lf_effect_properties_new("Invisibility-Normal");
	if (!lf_effect_registry_has_key(registry, "Cure-Disease"))
		g_assert_true(lf_effect_registry_register_scripted(registry, cure, "test", FALSE, NULL));
	if (!lf_effect_registry_has_key(registry, "Invisibility-Normal"))
		g_assert_true(lf_effect_registry_register_scripted(registry, invisible, "test", FALSE, NULL));
	lf_potion_register_recipes(registry, lf_tables_get_default());

	ingredients[0] = 62;
	ingredients[1] = 63;
	ingredients[2] = 60;
	ingredients[3] = 31;
	ingredients[4] = 56;
	ingredients[5] = 39;
	ingredients[6] = 3;
	ingredients[7] = 49;
	templates = lf_tm5_item_templates(0);
	potion = lf_potion_create_item(registry, templates,
	                               lf_potion_recipe_key_for_ingredients(ingredients, 8), 1, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_value(potion), ==, 500);

	drinker = lf_player_new(NULL, NULL);
	manager = lf_entity_get_effects(LF_ENTITY(drinker));
	g_assert_true(lf_potion_drink(manager, potion, NULL, &error));
	g_assert_no_error(error);
	bundle = lf_effect_manager_get_bundle(manager, 0);
	g_assert_nonnull(bundle);
	g_assert_nonnull(lf_live_bundle_find_effect(bundle, "Cure-Disease"));
	g_assert_nonnull(lf_live_bundle_find_effect(bundle, LF_EFFECT_KEY_HEAL_HEALTH));
	g_assert_nonnull(lf_live_bundle_find_effect(bundle, "Invisibility-Normal"));
}

static void
test_potion_brew(void)
{
	g_autoptr(GPtrArray) cauldron = NULL;
	g_autoptr(GPtrArray) wrong = NULL;
	g_autoptr(GPtrArray) junk = NULL;
	g_autoptr(GError) error = NULL;
	LfItemCollection *items;
	LfItem *potion;
	LfItem *elixir;
	Fixture f;
	guint count;

	fixture_setup(&f);
	items = lf_entity_get_items(LF_ENTITY(f.player));
	cauldron = g_ptr_array_new();
	elixir = carried(&f, LF_TM5_INGREDIENT_ELIXIR);
	lf_item_set_stack_count(elixir, 2);
	g_ptr_array_add(cauldron, elixir);
	g_ptr_array_add(cauldron, carried(&f, LF_TM5_INGREDIENT_BERRIES));
	g_ptr_array_add(cauldron, carried(&f, LF_TM5_INGREDIENT_MERCURY));
	g_ptr_array_add(cauldron, carried(&f, LF_TM5_INGREDIENT_TROLL));
	g_assert_cmpint(lf_potion_find_recipe(f.registry, cauldron), ==, healing_key());
	count = lf_item_collection_get_count(items);

	/* --- without the gold nothing happens --- */
	lf_entity_set_gold(LF_ENTITY(f.player), 10);
	g_assert_null(lf_potion_brew(f.session, cauldron, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, count);

	/* --- brewed: the price paid, one of each used, the potion carried --- */
	lf_entity_set_gold(LF_ENTITY(f.player), 120);
	potion = lf_potion_brew(f.session, cauldron, &error);
	g_assert_no_error(error);
	g_assert_nonnull(potion);
	g_assert_cmpint(lf_item_get_potion_recipe(potion), ==, healing_key());
	g_assert_true(lf_item_collection_contains(items, potion));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(f.player)), ==, 70);
	g_assert_true(lf_item_collection_contains(items, elixir));
	g_assert_cmpint(lf_item_get_stack_count(elixir), ==, 1);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, count - 3 + 1);

	/* --- a failed mix wastes the ingredients --- */
	wrong = g_ptr_array_new();
	g_ptr_array_add(wrong, elixir);
	g_ptr_array_add(wrong, carried(&f, 30));
	g_assert_cmpint(lf_potion_find_recipe(f.registry, wrong), ==, 0);
	g_assert_null(lf_potion_brew(f.session, wrong, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_item_collection_contains(items, elixir));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(f.player)), ==, 70);

	/* --- only carried, unenchanted ingredients go in --- */
	junk = g_ptr_array_new();
	g_ptr_array_add(junk, carried(&f, LF_TM5_TEMPLATE_RING));
	g_assert_null(lf_potion_brew(f.session, junk, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_ptr_array_set_size(junk, 0);
	g_assert_null(lf_potion_brew(f.session, junk, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* M8 (U8.8): a stack named twice must hold two units; nothing is spent */
	{
		g_autoptr(GPtrArray) twice = g_ptr_array_new();
		LfItem *berries;

		berries = carried(&f, LF_TM5_INGREDIENT_BERRIES);
		g_assert_cmpint(lf_item_get_stack_count(berries), ==, 1);
		g_ptr_array_add(twice, berries);
		g_ptr_array_add(twice, berries);
		count = lf_item_collection_get_count(items);
		g_assert_null(lf_potion_brew(f.session, twice, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		g_assert_true(lf_item_collection_contains(items, berries));
		g_assert_cmpuint(lf_item_collection_get_count(items), ==, count);
		/* with two the units suffice (no recipe: the mixture fails, both spent) */
		lf_item_set_stack_count(berries, 2);
		g_assert_null(lf_potion_brew(f.session, twice, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_assert_false(lf_item_collection_contains(items, berries));
	}
	fixture_teardown(&f);
}

/* =========================================================================
 * Loot
 * ========================================================================= */

/* TRUE when @items holds a MAGIC.DEF item / a potion */
static void
scan_loot(
	LfItemCollection *items,
	gboolean         *magic,
	gboolean         *potion
){
	guint i;

	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (g_strcmp0(lf_item_get_custom_name(item), "Invented Ring") == 0 &&
		    lf_item_is_enchanted(item))
			*magic = TRUE;
		if (lf_item_get_potion_recipe(item) != 0 &&
		    lf_item_get_group(item) == LF_ITEM_GROUP_USELESS_ITEMS1)
			*potion = TRUE;
	}
}

static void
test_loot(void)
{
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	gboolean magic;
	gboolean potion;
	Fixture f;
	guint i;

	fixture_setup(&f);
	generator = lf_ti_loot_generator(f.templates);
	random = lf_random_new(1234);
	magic = FALSE;
	potion = FALSE;

	/* --- treasure of a crypt (key K: magic 3 %, potions) --- */
	for (i = 0; i < 400 && !(magic && potion); i++) {
		g_autoptr(LfItemCollection) pile = NULL;

		pile = lf_item_collection_new();
		lf_loot_generator_generate_treasure(generator, 0, 5, random, pile);
		scan_loot(pile, &magic, &potion);
	}
	g_assert_true(magic);
	g_assert_true(potion);
	fixture_teardown(&f);
}

/* without a session behind the templates magic rolls give base items */
static void
test_loot_without_magic(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	gboolean magic;
	gboolean potion;
	guint i;

	templates = lf_tm5_item_templates(0);
	generator = lf_ti_loot_generator(templates);
	random = lf_random_new(99);
	magic = FALSE;
	potion = FALSE;
	for (i = 0; i < 200; i++) {
		g_autoptr(LfItemCollection) pile = NULL;

		pile = lf_item_collection_new();
		lf_loot_generator_generate_treasure(generator, 0, 5, random, pile);
		scan_loot(pile, &magic, &potion);
	}
	g_assert_false(magic);
	g_assert_false(potion);
}

static void
test_enemy_weapon_poison(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfPlayer) unarmed = NULL;
	g_autoptr(LfPlayer) armed = NULL;
	g_autoptr(LfItem) blade = NULL;
	LfPoison poison;
	guint hits;
	guint i;

	templates = lf_tm5_item_templates(0);
	random = lf_random_new(5);

	/* nothing to poison, or a level 1 player: never */
	unarmed = lf_player_new(NULL, NULL);
	g_assert_cmpint(lf_enchant_poison_enemy_weapon(LF_ENTITY(unarmed), 139, 10, random), ==,
	                LF_POISON_NONE);
	armed = lf_player_new(NULL, NULL);
	blade = lf_item_new_weapon(templates, 0, 1, NULL);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(armed)), blade);
	lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(armed)), blade, NULL);
	g_assert_cmpint(lf_enchant_poison_enemy_weapon(LF_ENTITY(armed), 7, 1, random), ==,
	                LF_POISON_NONE);
	/* a rat (mobile 0) carries none */
	for (i = 0; i < 100; i++)
		g_assert_cmpint(lf_enchant_poison_enemy_weapon(LF_ENTITY(armed), 0, 10, random), ==,
		                LF_POISON_NONE);

	/* an orc's blade: 5 %, Nux Vomica .. Thyrwort */
	hits = 0;
	for (i = 0; i < 400; i++) {
		poison = lf_enchant_poison_enemy_weapon(LF_ENTITY(armed), 7, 10, random);
		if (poison == LF_POISON_NONE)
			continue;
		hits++;
		g_assert_cmpint(poison, >=, 128);
		g_assert_cmpint(poison, <=, 135);
		g_assert_cmpint(lf_item_get_poison(blade), ==, poison);
	}
	g_assert_cmpuint(hits, >, 5);
	g_assert_cmpuint(hits, <, 60);
}

/* =========================================================================
 * The inventory's use mode
 * ========================================================================= */

/* clicks the button frame @name of @ui */
static void
press(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

static void
test_inventory_use(void)
{
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) bottles = NULL;
	g_autoptr(LfItem) made = NULL;
	LfItemCollection *items;
	LfItem *potion;
	LfItem *wand;
	Fixture f;

	fixture_setup(&f);
	ui = lf_ui_manager_new(f.world.config, f.world.hooks);
	g_assert_true(lf_ui_windows_install(ui, f.session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	items = lf_entity_get_items(LF_ENTITY(f.player));
	lf_item_collection_clear(items);

	/* --- a potion on the clothing and misc tab is drunk --- */
	bottles = lf_potion_create_item(f.registry, f.templates, healing_key(), 2, &error);
	g_assert_no_error(error);
	potion = lf_item_collection_add(items, bottles);
	lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_INVENTORY);
	press(ui, "InventoryWindowTabClothingMisc");
	press(ui, "InventoryWindowUseButton");
	press(ui, "InventoryWindowLocalItem0");
	g_assert_cmpuint(lf_effect_manager_count_bundles(f.manager, LF_BUNDLE_TYPE_POTION), ==, 1);
	g_assert_cmpint(lf_item_get_stack_count(potion), ==, 1);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));

	/* --- a wand on the magic items tab is used and the window closes --- */
	made = lf_magic_items_create(lf_magic_get_magic_def(lf_session_get_magic(f.session)),
	                             LF_TM5_MAGIC_RING, f.templates, 1,
	                             lf_session_get_random(f.session), &error);
	g_assert_no_error(error);
	wand = lf_item_collection_add(items, made);
	press(ui, "InventoryWindowTabMagicItems");
	press(ui, "InventoryWindowUseButton");
	press(ui, "InventoryWindowLocalItem0");
	g_assert_cmpint(lf_item_get_condition(wand), ==, 10);
	g_assert_true(lf_effect_manager_has_effect(f.manager, LF_EFFECT_KEY_HEAL_HEALTH));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_clear_object(&ui);
	fixture_teardown(&f);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/magic-items/enchant/classic-keys", test_classic_keys);
	g_test_add_func("/magic-items/enchant/item-settings", test_item_settings);
	g_test_add_func("/magic-items/enchant/equip-constant", test_equip_constant);
	g_test_add_func("/magic-items/enchant/equip-saves", test_equip_saves);
	g_test_add_func("/magic-items/enchant/use-charges", test_use_charges);
	g_test_add_func("/magic-items/enchant/breaking", test_breaking);
	g_test_add_func("/magic-items/enchant/strikes", test_strikes);
	g_test_add_func("/magic-items/enchant/rounds-and-reroll", test_rounds_and_reroll);
	g_test_add_func("/magic-items/enchant/player-follow", test_player_follow);
	g_test_add_func("/magic-items/enchant/capacity", test_capacity);
	g_test_add_func("/magic-items/enchant/item-maker", test_item_maker);
	g_test_add_func("/magic-items/enchant/item-maker-owner", test_item_maker_owner);
	g_test_add_func("/magic-items/enchant/casting-cost", test_casting_cost);
	g_test_add_func("/magic-items/magic-def/items", test_magic_def_items);
	g_test_add_func("/magic-items/magic-def/value", test_magic_item_value);
	g_test_add_func("/magic-items/potions/register", test_potion_register);
	g_test_add_func("/magic-items/potions/items", test_potion_items);
	g_test_add_func("/magic-items/potions/drink", test_potion_drink);
	g_test_add_func("/magic-items/potions/secondary", test_potion_secondary);
	g_test_add_func("/magic-items/potions/brew", test_potion_brew);
	g_test_add_func("/magic-items/inventory/use", test_inventory_use);
	g_test_add_func("/magic-items/loot/magic-and-potions", test_loot);
	g_test_add_func("/magic-items/loot/without-magic", test_loot_without_magic);
	g_test_add_func("/magic-items/loot/enemy-weapon-poison", test_enemy_weapon_poison);
	return g_test_run();
}
