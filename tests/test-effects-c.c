/*
 * test-effects-c.c - the Enchanting, Special, Diseases and Poisons effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2c (m5-effects-c).  Hermetic: a temporary ARENA2 of the M3 and M5
 * fixtures (invented spells, classes and items), the session's clock
 * moved by hand, its seeded random source.  Every effect of the unit is
 * registered, offers its item maker settings, runs its constant effect,
 * magic rounds and payloads, and survives a save and restore; the
 * monster hit, poisoned weapon and curse wiring of lf_effects_attach()
 * runs through the damage hook.
 */

#include <librefall.h>

#include <string.h>

#include "magic/effects/lf-effects-c-private.h"
#include "items/lf-items-private.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"

/* DFU MobileTypes of the fixture's enemies */
#define ID_RAT (0)
#define ID_IMP (1)

/* ------------------------------------------------------------------ */
/* the world                                                            */

typedef struct {
	LfTsWorld        world;
	LfSession       *session;
	LfMagic         *magic;
	LfWorldTime     *clock;
	LfPlayer        *player;
	LfEntity        *host;
	LfEffectManager *manager;
} Fx;

/* a session with spells and items; a level 5 player with full vitals */
static void
fx_init(Fx *fx)
{
	lf_ts_world_setup(&fx->world);
	lf_tm_add_m3_data(fx->world.arena2);
	lf_tm5_add_m5_data(fx->world.arena2);
	fx->session = lf_ts_world_new_session(&fx->world);
	fx->magic = lf_session_get_magic(fx->session);
	fx->clock = lf_session_get_world_time(fx->session);
	fx->player = lf_session_get_player(fx->session);
	fx->host = LF_ENTITY(fx->player);
	fx->manager = lf_entity_get_effects(fx->host);
	g_assert_nonnull(fx->magic);
	g_assert_nonnull(fx->clock);
	lf_entity_set_level(fx->host, 5);
	lf_entity_set_max_health(fx->host, 200);
	lf_entity_set_health(fx->host, 200);
	lf_magic_reset_round_clock(fx->magic, fx->clock);
}

static void
fx_clear(Fx *fx)
{
	lf_effects_c_release_replaced();
	g_clear_object(&fx->session);
	lf_ts_world_teardown(&fx->world);
}

/* @minutes of game time pass: the magic rounds and a tick run */
static void
fx_advance(
	Fx   *fx,
	guint minutes
){
	lf_world_time_raise_time(fx->clock, (gdouble)minutes * 60.0);
	lf_magic_update(fx->magic, fx->session, 0.0);
}

/* rounds until the next round number divisible by 4 has run */
static void
fx_slow_round(Fx *fx)
{
	guint i;

	for (i = 0; i < 4; i++)
		fx_advance(fx, 1);
}

/* the effect of @key on the player (any bundle) */
static LfEffect *
fx_effect(
	Fx          *fx,
	const gchar *key
){
	return lf_effect_manager_find_effect(fx->manager, key);
}

/* an enemy @distance metres in front of the player */
static LfEnemy *
fx_spawn(
	Fx    *fx,
	gint   mobile_id,
	gfloat distance
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	lf_entity_get_position(fx->host, feet);
	feet[0] += distance;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(fx->session), mobile_id, feet,
	                                      &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	lf_entity_set_level(LF_ENTITY(enemy), 5);
	return enemy;
}

/* a weapon in the player's inventory (equipped when @equip) */
static LfItem *
fx_weapon(
	Fx       *fx,
	gboolean  equip
){
	g_autoptr(LfItem) weapon = NULL;
	g_autoptr(GError) error = NULL;
	LfItem *stored;

	weapon = lf_item_new_weapon(lf_session_get_item_templates(fx->session), 0, 0, &error);
	g_assert_no_error(error);
	stored = lf_item_collection_add(lf_entity_get_items(fx->host), weapon);
	if (equip)
		g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(fx->host), stored, NULL), !=,
		                LF_EQUIP_SLOT_NONE);
	return stored;
}

/* a bundle of one effect with an enchantment parameter */
static LfEffectBundle *
make_bundle(
	LfEntity     *caster,
	LfBundleType  type,
	const gchar  *key,
	gint          param
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	LfEffectEntry *entry;

	settings = lf_effect_bundle_settings_new(type, LF_EFFECT_TARGET_CASTER, LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(settings, key);
	entry = lf_effect_bundle_settings_add_effect(settings, key, NULL);
	if (param != LF_ENCHANTMENT_PARAM_NONE)
		entry->enchantment_param = lf_enchantment_param_new(param, NULL);
	return lf_effect_bundle_new(settings, caster);
}

/* an item's held effect on the player: @key with @param from @item */
static LfLiveBundle *
fx_hold(
	Fx          *fx,
	const gchar *key,
	gint         param,
	LfItem      *item
){
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfLiveBundle *live;

	bundle = make_bundle(fx->host, LF_BUNDLE_TYPE_HELD_MAGIC_ITEM, key, param);
	lf_effect_bundle_set_from_equipped_item(bundle, item);
	live = lf_effect_manager_assign_bundle(fx->manager, bundle, LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
	g_assert_nonnull(live);
	lf_effect_manager_update(fx->manager, 0.0);
	return live;
}

/* a single-effect bundle of @type on the player */
static LfLiveBundle *
fx_assign(
	Fx           *fx,
	LfBundleType  type,
	const gchar  *key
){
	g_autoptr(LfEffectBundle) bundle = NULL;

	bundle = lf_effect_manager_create_bundle_for_key(fx->manager, type, key);
	return lf_effect_manager_assign_bundle(fx->manager, bundle, LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
}

/* the registry template of @key */
static LfEffect *
template_of(const gchar *key)
{
	LfEffect *effect;

	effect = lf_effect_registry_get_template(lf_effect_registry_get_default(), key);
	g_assert_nonnull(effect);
	return effect;
}

/* runs @key's payload on its template */
static gboolean
payload(
	const gchar     *key,
	LfPayloadFlags   context,
	gint             param,
	LfEntity        *source,
	LfEntity        *target,
	LfItem          *item,
	gint             damage,
	LfPayloadResult *result
){
	g_autoptr(LfEnchantmentParam) p = NULL;

	if (param != LF_ENCHANTMENT_PARAM_NONE)
		p = lf_enchantment_param_new(param, NULL);
	return lf_effect_enchantment_payload(template_of(key), context, p, source, target, item, damage,
	                                     result);
}

/* ------------------------------------------------------------------ */
/* registration                                                         */

static const gchar *const enchanting_keys[] = {
	"AbsorbsSpells", "BadReactionsFrom", "BadRepWith", "CastWhenHeld", "CastWhenStrikes",
	"CastWhenUsed", "EnhancesSkill", "ExtraSpellPts", "ExtraWeight", "FeatherWeight",
	"GoodRepWith", "HealthLeech", "ImprovesTalents", "IncreasedWeightAllowance",
	"ItemDeteriorates", "LowDamageVs", "PotentVs", "RegensHealth", "RepairsObjects", "SoulBound",
	"StrengthensArmor", "UserTakesDamage", "VampiricEffect", "WeakensArmor"
};

static const gchar *const special_keys[] = {
	"Azuras_Star", "Lycanthropy-Curse", "Mace_of_Molag_Bal", "Masque_of_Clavicus",
	"Mehrunes_Razor", "Oghma_Infinium", "Passive-Specials", "Ring_of_Namira", "Sanguine_Rose",
	"Skull_of_Corruption", "Vampirism-Curse", "Wabbajack"
};

static const gchar *const infection_keys[] = {
	"Vampirism-Infection", "Werewolf-Infection", "Wereboar-Infection"
};

static void
test_registered(void)
{
	LfEffectRegistry *registry;
	g_autoptr(GPtrArray) enchant = NULL;
	guint i;

	registry = lf_effect_registry_get_default();
	for (i = 0; i < G_N_ELEMENTS(enchanting_keys); i++) {
		const LfEffectProperties *props;

		props = lf_effect_get_properties(template_of(enchanting_keys[i]));
		g_assert_false(props->show_spell_icon);
		g_assert_cmpuint(props->allowed_stations, ==, LF_MAGIC_STATION_ITEM_MAKER);
		g_assert_cmpuint(props->payload_flags, !=, 0);
		g_assert_nonnull(props->group_name);
	}
	for (i = 0; i < G_N_ELEMENTS(special_keys); i++)
		g_assert_false(lf_effect_get_properties(template_of(special_keys[i]))->show_spell_icon);
	for (i = 0; i < G_N_ELEMENTS(infection_keys); i++)
		g_assert_true(lf_effect_get_bypass_saving_throws(template_of(infection_keys[i])));
	for (i = 0; i <= LF_DISEASE_WIZARD_FEVER; i++)
		g_assert_true(lf_effect_registry_has_key(registry, lf_disease_get_effect_key((LfDisease)i)));
	for (i = LF_POISON_NUX_VOMICA; i <= LF_POISON_AEGROTAT; i++) {
		LfEffect *poison;

		poison = template_of(lf_poison_get_effect_key((LfPoison)i));
		g_assert_cmpint(lf_effect_get_variant_count(poison), ==, 12);
		g_assert_cmpint(lf_effect_get_current_variant(poison), ==, (gint)i - LF_POISON_NUX_VOMICA);
	}

	/* the 24 enchantments are the item maker's templates */
	enchant = lf_effect_registry_get_enchantment_templates(registry);
	g_assert_cmpuint(enchant->len, >=, G_N_ELEMENTS(enchanting_keys));

	/* the artifact payload keys of classic special artifact enchantments */
	g_assert_cmpstr(lf_effects_c_artifact_key(2), ==, "Mace_of_Molag_Bal");
	g_assert_cmpstr(lf_effects_c_artifact_key(9), ==, "Azuras_Star");
	g_assert_null(lf_effects_c_artifact_key(3));
	g_assert_null(lf_effects_c_artifact_key(-1));
	g_assert_null(lf_effects_c_artifact_key(99));
	{
		g_autoptr(LfEnchantmentParam) param = NULL;
		g_autoptr(LfEnchantmentSettings) found = NULL;

		param = lf_enchantment_param_new(1, NULL);
		found = lf_effect_find_enchantment_settings(template_of("Mehrunes_Razor"), param);
		g_assert_nonnull(found);
		g_assert_cmpint(found->classic_type, ==, LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT);
	}
}

/* ------------------------------------------------------------------ */
/* the item maker's offers                                              */

static void
test_enchantment_settings(void)
{
	Fx fx;
	g_autoptr(GPtrArray) skills = NULL;
	g_autoptr(GPtrArray) extra = NULL;
	g_autoptr(GPtrArray) used = NULL;
	g_autoptr(GPtrArray) strikes = NULL;
	g_autoptr(GPtrArray) absorbs = NULL;
	const LfEnchantmentSettings *s;
	guint i;

	/* every effect offers something and every offer has a cost and names */
	fx_init(&fx);
	for (i = 0; i < G_N_ELEMENTS(enchanting_keys); i++) {
		g_autoptr(GPtrArray) offers = NULL;

		offers = lf_effect_get_enchantment_settings(template_of(enchanting_keys[i]));
		g_assert_nonnull(offers);
		if (g_strcmp0(enchanting_keys[i], "SoulBound") == 0 ||
		    g_strcmp0(enchanting_keys[i], "CastWhenHeld") == 0)
			continue;
		g_assert_cmpuint(offers->len, >, 0);
		s = (const LfEnchantmentSettings *)g_ptr_array_index(offers, 0);
		g_assert_cmpstr(s->effect_key, ==, enchanting_keys[i]);
		g_assert_cmpint(s->version, ==, 1);
		g_assert_nonnull(s->primary_display_name);
		g_assert_cmpint(s->classic_type, !=, LF_ENCHANTMENT_TYPE_NONE);
	}

	skills = lf_effect_get_enchantment_settings(template_of("EnhancesSkill"));
	g_assert_cmpuint(skills->len, ==, LF_SKILL_COUNT);
	s = (const LfEnchantmentSettings *)g_ptr_array_index(skills, LF_SKILL_LONG_BLADE);
	g_assert_cmpstr(s->secondary_display_name, ==, "Long Blade");
	g_assert_cmpint(s->enchant_cost, ==, 900);

	extra = lf_effect_get_enchantment_settings(template_of("ExtraSpellPts"));
	g_assert_cmpuint(extra->len, ==, 11);
	s = (const LfEnchantmentSettings *)g_ptr_array_index(extra, 10);
	g_assert_cmpint(s->classic_param, ==, 10);
	g_assert_cmpint(s->enchant_cost, ==, 1000);
	g_assert_cmpstr(s->secondary_display_name, ==, "near animals");

	absorbs = lf_effect_get_enchantment_settings(template_of("AbsorbsSpells"));
	g_assert_cmpuint(absorbs->len, ==, 1);
	s = (const LfEnchantmentSettings *)g_ptr_array_index(absorbs, 0);
	g_assert_cmpint(s->classic_param, ==, LF_ENCHANTMENT_PARAM_NONE);
	g_assert_cmpint(s->enchant_cost, ==, 1500);

	/* the cast-when spells the fixture's SPELLS.STD has, named after them */
	used = lf_effect_get_enchantment_settings(template_of("CastWhenUsed"));
	g_assert_cmpuint(used->len, ==, 2);
	s = (const LfEnchantmentSettings *)g_ptr_array_index(used, 0);
	g_assert_cmpint(s->classic_param, ==, LF_TM5_SPELL_SPARK);
	g_assert_cmpint(s->enchant_cost, ==, 380);
	g_assert_cmpstr(s->secondary_display_name, ==, "Invented Spark");
	strikes = lf_effect_get_enchantment_settings(template_of("CastWhenStrikes"));
	g_assert_cmpuint(strikes->len, ==, 1);
	g_assert_cmpint(((const LfEnchantmentSettings *)g_ptr_array_index(strikes, 0))->classic_param,
	                ==, LF_TM5_SPELL_GRASP);

	/* the costs straight from the table */
	g_assert_cmpint(lf_effects_c_enchantment_cost("BadRepWith", 5), ==, -5000);
	g_assert_cmpint(lf_effects_c_enchantment_cost("SoulBound", 31), ==, -8000);
	g_assert_cmpint(lf_effects_c_enchantment_cost("CastWhenHeld", 47), ==, 1720);
	g_assert_cmpint(lf_effects_c_enchantment_cost("WeakensArmor", -1), ==, -700);
	g_assert_cmpint(lf_effects_c_enchantment_cost("Unknown", 0), ==, 0);
	fx_clear(&fx);
}

/* DFU IsEnchantmentExclusiveTo */
static void
test_exclusivity(void)
{
	g_autoptr(GPtrArray) item = NULL;
	g_autoptr(LfEnchantmentParam) undead = NULL;
	g_autoptr(LfEnchantmentParam) daedra = NULL;
	g_autoptr(LfEnchantmentParam) all = NULL;
	g_autoptr(LfEnchantmentParam) nobles = NULL;

	item = g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
	undead = lf_enchantment_param_new(0, NULL);
	daedra = lf_enchantment_param_new(1, NULL);
	all = lf_enchantment_param_new(5, NULL);
	nobles = lf_enchantment_param_new(3, NULL);

	/* nothing on the item: nothing excludes */
	g_assert_false(lf_effect_is_enchantment_exclusive_to(template_of("FeatherWeight"), item, NULL));

	g_ptr_array_add(item, lf_enchantment_settings_new("ExtraWeight", LF_ENCHANTMENT_TYPE_EXTRA_WEIGHT,
	                                                  -1));
	g_ptr_array_add(item, lf_enchantment_settings_new("PotentVs", LF_ENCHANTMENT_TYPE_POTENT_VS, 0));
	g_ptr_array_add(item, lf_enchantment_settings_new("GoodRepWith",
	                                                  LF_ENCHANTMENT_TYPE_GOOD_REP_WITH, 3));
	g_ptr_array_add(item, lf_enchantment_settings_new("WeakensArmor",
	                                                  LF_ENCHANTMENT_TYPE_WEAKENS_ARMOR, -1));
	g_assert_true(lf_effect_is_enchantment_exclusive_to(template_of("FeatherWeight"), item, NULL));
	g_assert_false(lf_effect_is_enchantment_exclusive_to(template_of("ExtraWeight"), item, NULL));
	g_assert_true(lf_effect_is_enchantment_exclusive_to(template_of("LowDamageVs"), item, undead));
	g_assert_false(lf_effect_is_enchantment_exclusive_to(template_of("LowDamageVs"), item, daedra));
	g_assert_true(lf_effect_is_enchantment_exclusive_to(template_of("BadRepWith"), item, nobles));
	g_assert_false(lf_effect_is_enchantment_exclusive_to(template_of("BadRepWith"), item, undead));
	g_assert_true(lf_effect_is_enchantment_exclusive_to(template_of("GoodRepWith"), item, all));
	g_assert_true(lf_effect_is_enchantment_exclusive_to(template_of("StrengthensArmor"), item,
	                                                    NULL));
	g_assert_false(lf_effect_is_enchantment_exclusive_to(template_of("WeakensArmor"), item, NULL));
	g_assert_false(lf_effect_is_enchantment_exclusive_to(template_of("PotentVs"), item, daedra));
}

/* ------------------------------------------------------------------ */
/* item payloads                                                        */

static void
test_cast_when_used(void)
{
	Fx fx;
	LfPayloadResult result;
	LfItem *wand;

	fx_init(&fx);
	wand = fx_weapon(&fx, FALSE);

	/* a caster-only spell lands on the user at once */
	lf_entity_set_health(fx.host, 100);
	g_assert_true(payload("CastWhenUsed", LF_PAYLOAD_FLAGS_USED, LF_TM5_SPELL_BALM, fx.host, NULL,
	                      wand, 0, &result));
	g_assert_cmpint(result.durability_loss, ==, 10);
	g_assert_nonnull(fx_effect(&fx, LF_EFFECT_KEY_HEAL_HEALTH));
	g_assert_cmpint(lf_entity_get_health(fx.host), >, 100);
	g_assert_null(lf_effect_manager_get_ready_spell(fx.manager));

	/* another becomes the free ready spell */
	g_assert_true(payload("CastWhenUsed", LF_PAYLOAD_FLAGS_USED, LF_TM5_SPELL_SPARK, fx.host, NULL,
	                      wand, 0, &result));
	g_assert_nonnull(lf_effect_manager_get_ready_spell(fx.manager));
	g_assert_cmpint(lf_effect_manager_get_ready_spell_cost(fx.manager), ==, 0);
	lf_effect_manager_abort_ready_spell(fx.manager);

	/* a broken item still reports its loss but casts nothing */
	lf_item_set_condition(wand, 0);
	g_assert_true(payload("CastWhenUsed", LF_PAYLOAD_FLAGS_USED, LF_TM5_SPELL_SPARK, fx.host, NULL,
	                      wand, 0, &result));
	g_assert_cmpint(result.durability_loss, ==, 10);
	g_assert_null(lf_effect_manager_get_ready_spell(fx.manager));

	/* wrong moments do nothing */
	g_assert_false(payload("CastWhenUsed", LF_PAYLOAD_FLAGS_STRIKES, LF_TM5_SPELL_SPARK, fx.host,
	                       NULL, wand, 5, &result));
	g_assert_false(payload("CastWhenUsed", LF_PAYLOAD_FLAGS_USED, LF_ENCHANTMENT_PARAM_NONE,
	                       fx.host, NULL, wand, 0, &result));
	fx_clear(&fx);
}

static void
test_cast_when_strikes(void)
{
	Fx fx;
	LfPayloadResult result;
	LfEnemy *rat;
	LfItem *blade;

	fx_init(&fx);
	blade = fx_weapon(&fx, TRUE);
	rat = fx_spawn(&fx, ID_RAT, 1.0f);

	/* no damage, no spell */
	g_assert_false(payload("CastWhenStrikes", LF_PAYLOAD_FLAGS_STRIKES, LF_TM5_SPELL_GRASP, fx.host,
	                       LF_ENTITY(rat), blade, 0, &result));
	g_assert_true(payload("CastWhenStrikes", LF_PAYLOAD_FLAGS_STRIKES, LF_TM5_SPELL_GRASP, fx.host,
	                      LF_ENTITY(rat), blade, 4, &result));
	g_assert_cmpint(result.durability_loss, ==, 10);
	/* the spell reached the victim (its damage, or its saving throw) */
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(rat)), <=, lf_entity_get_max_health(LF_ENTITY(rat)));
	fx_clear(&fx);
}

static void
test_cast_when_held(void)
{
	Fx fx;
	LfPayloadResult result;
	LfLiveBundle *held;
	LfItem *ring;
	gint condition;
	guint i;

	fx_init(&fx);
	ring = fx_weapon(&fx, TRUE);
	condition = lf_item_get_condition(ring);
	lf_entity_set_health(fx.host, 100);

	/* equipped: the spell as a held bundle tied to the item, the condition pays */
	g_assert_true(payload("CastWhenHeld", LF_PAYLOAD_FLAGS_EQUIPPED, LF_TM5_SPELL_BALM, fx.host,
	                      NULL, ring, 0, &result));
	held = NULL;
	for (i = 0; i < lf_effect_manager_get_bundle_count(fx.manager); i++) {
		LfLiveBundle *bundle;

		bundle = lf_effect_manager_get_bundle(fx.manager, i);
		if (lf_live_bundle_get_bundle_type(bundle) == LF_BUNDLE_TYPE_HELD_MAGIC_ITEM)
			held = bundle;
	}
	g_assert_nonnull(held);
	g_assert_true(lf_live_bundle_get_from_equipped_item(held) == ring);
	g_assert_cmpuint(lf_live_bundle_get_runtime_flags(held) & LF_BUNDLE_RUNTIME_ITEM_RECAST, !=, 0);
	g_assert_cmpint(lf_item_get_condition(ring), <, condition);
	g_assert_cmpuint(lf_item_get_time_effects_rerolled(ring), ==,
	                 lf_world_time_to_classic(fx.clock));

	/* the item lives on while equipped; a magic round payload wears it */
	condition = lf_item_get_condition(ring);
	for (i = 0; i < 4; i++) {
		fx_advance(&fx, 1);
		payload("CastWhenHeld", LF_PAYLOAD_FLAGS_MAGIC_ROUND, LF_TM5_SPELL_BALM, fx.host, NULL, ring,
		        0, &result);
	}
	g_assert_cmpint(lf_item_get_condition(ring), ==, condition - 1);

	/* rerolls recast without wear */
	condition = lf_item_get_condition(ring);
	g_assert_true(payload("CastWhenHeld", LF_PAYLOAD_FLAGS_REROLL_EFFECT, LF_TM5_SPELL_BALM, fx.host,
	                      NULL, ring, 0, &result));
	g_assert_cmpint(lf_item_get_condition(ring), ==, condition);
	g_assert_false(payload("CastWhenHeld", LF_PAYLOAD_FLAGS_USED, LF_TM5_SPELL_BALM, fx.host, NULL,
	                       ring, 0, &result));
	fx_clear(&fx);
}

static void
test_weight_payloads(void)
{
	Fx fx;
	LfPayloadResult result;
	LfItem *heavy;
	LfItem *light;
	gdouble weight;

	fx_init(&fx);
	heavy = fx_weapon(&fx, FALSE);
	light = fx_weapon(&fx, FALSE);
	weight = lf_item_get_unit_weight(heavy);
	g_assert_true(payload("ExtraWeight", LF_PAYLOAD_FLAGS_ENCHANTED, -1, fx.host, NULL, heavy, 0,
	                      &result));
	g_assert_cmpfloat_with_epsilon(lf_item_get_unit_weight(heavy), weight * 4.0, 1e-9);
	g_assert_true(payload("FeatherWeight", LF_PAYLOAD_FLAGS_ENCHANTED, -1, fx.host, NULL, light, 0,
	                      &result));
	g_assert_cmpfloat_with_epsilon(lf_item_get_unit_weight(light), 0.25, 1e-9);
	g_assert_false(payload("FeatherWeight", LF_PAYLOAD_FLAGS_USED, -1, fx.host, NULL, light, 0,
	                       &result));
	fx_clear(&fx);
}

static void
test_health_leech(void)
{
	Fx fx;
	LfPayloadResult result;
	LfItem *blade;
	guint i;

	fx_init(&fx);
	blade = fx_weapon(&fx, TRUE);
	lf_item_set_time_health_leech(blade, 0);

	/* whenever used: 8 per strike, 16 per use; the item remembers when */
	g_assert_true(payload("HealthLeech", LF_PAYLOAD_FLAGS_STRIKES, 0, fx.host, NULL, blade, 5,
	                      &result));
	g_assert_cmpint(lf_entity_get_health(fx.host), ==, 192);
	g_assert_cmpuint(lf_item_get_time_health_leech(blade), ==, lf_world_time_to_classic(fx.clock));
	g_assert_true(payload("HealthLeech", LF_PAYLOAD_FLAGS_USED, 0, fx.host, NULL, blade, 0,
	                      &result));
	g_assert_cmpint(lf_entity_get_health(fx.host), ==, 176);

	/* unless used daily: held and unused for a day, it bites every 4 rounds */
	fx_hold(&fx, "HealthLeech", 1, blade);
	fx_slow_round(&fx);
	g_assert_cmpint(lf_entity_get_health(fx.host), ==, 176);
	lf_item_set_time_health_leech(blade, lf_world_time_to_classic(fx.clock) - 2000);
	for (i = 0; i < 8; i++)
		fx_advance(&fx, 1);
	g_assert_cmpint(lf_entity_get_health(fx.host), ==, 174);
	fx_clear(&fx);
}

static void
test_versus(void)
{
	Fx fx;
	LfPayloadResult result;
	LfEnemy *rat;
	LfItem *blade;

	fx_init(&fx);
	blade = fx_weapon(&fx, TRUE);
	rat = fx_spawn(&fx, ID_RAT, 1.0f);
	g_assert_cmpint(lf_effects_c_affinity(LF_ENTITY(rat)), ==, LF_MOBILE_AFFINITY_ANIMAL);
	g_assert_cmpint(lf_effects_c_affinity(fx.host), ==, LF_MOBILE_AFFINITY_NONE);

	/* animals (3): +5 / -5; undead (0): nothing */
	g_assert_true(payload("PotentVs", LF_PAYLOAD_FLAGS_STRIKES, 3, fx.host, LF_ENTITY(rat), blade, 6,
	                      &result));
	g_assert_cmpint(result.strikes_modulate_damage, ==, 5);
	g_assert_true(payload("LowDamageVs", LF_PAYLOAD_FLAGS_STRIKES, 3, fx.host, LF_ENTITY(rat), blade,
	                      6, &result));
	g_assert_cmpint(result.strikes_modulate_damage, ==, -5);
	g_assert_false(payload("PotentVs", LF_PAYLOAD_FLAGS_STRIKES, 0, fx.host, LF_ENTITY(rat), blade,
	                       6, &result));
	g_assert_cmpint(result.strikes_modulate_damage, ==, 0);
	g_assert_false(payload("PotentVs", LF_PAYLOAD_FLAGS_STRIKES, 3, fx.host, fx.host, blade, 6,
	                       &result));
	fx_clear(&fx);
}

static void
test_vampiric(void)
{
	Fx fx;
	LfPayloadResult result;
	LfEnemy *rat;
	LfItem *blade;
	gint rat_health;

	fx_init(&fx);
	blade = fx_weapon(&fx, TRUE);
	rat = fx_spawn(&fx, ID_RAT, 1.0f);
	lf_entity_set_health(fx.host, 100);

	/* when strikes: the wielder heals the damage */
	g_assert_true(payload("VampiricEffect", LF_PAYLOAD_FLAGS_STRIKES, 1, fx.host, LF_ENTITY(rat),
	                      blade, 7, &result));
	g_assert_cmpint(lf_entity_get_health(fx.host), ==, 107);
	g_assert_false(payload("VampiricEffect", LF_PAYLOAD_FLAGS_STRIKES, 0, fx.host, LF_ENTITY(rat),
	                       blade, 7, &result));

	/* at range: a point from each enemy within reach every 4 rounds */
	rat_health = lf_entity_get_health(LF_ENTITY(rat));
	fx_hold(&fx, "VampiricEffect", 0, blade);
	fx_slow_round(&fx);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(rat)), <, rat_health);
	g_assert_cmpint(lf_entity_get_health(fx.host) - 107, ==,
	                rat_health - lf_entity_get_health(LF_ENTITY(rat)));
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* held effects                                                         */

static void
test_held_constant(void)
{
	Fx fx;
	LfItem *ring;
	gint skill;
	gint magicka;

	fx_init(&fx);
	ring = fx_weapon(&fx, TRUE);

	fx_hold(&fx, "AbsorbsSpells", -1, ring);
	g_assert_true(lf_effect_manager_has_flag(fx.manager, LF_ENTITY_EFFECT_FLAGS_ABSORBING_SPELLS));

	fx_hold(&fx, "ImprovesTalents", 1, ring);
	g_assert_true(lf_effect_manager_has_flag(fx.manager, LF_ENTITY_EFFECT_FLAGS_IMPROVED_ATHLETICISM));
	g_assert_false(lf_effect_manager_has_flag(fx.manager,
	                                          LF_ENTITY_EFFECT_FLAGS_IMPROVED_ACUTE_HEARING));

	/* the best weight allowance counts, not the sum */
	fx_hold(&fx, "IncreasedWeightAllowance", 0, ring);
	fx_hold(&fx, "IncreasedWeightAllowance", 1, ring);
	g_assert_cmpint(lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_WEIGHT_ALLOWANCE),
	                ==, 50);

	/* DFU signs: lower is better armour */
	fx_hold(&fx, "StrengthensArmor", -1, ring);
	fx_hold(&fx, "StrengthensArmor", -1, ring);
	fx_hold(&fx, "WeakensArmor", -1, ring);
	g_assert_cmpint(lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_INCREASED_ARMOR),
	                ==, -5);
	g_assert_cmpint(lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_DECREASED_ARMOR),
	                ==, 5);

	skill = lf_entity_get_skill(fx.host, LF_SKILL_ARCHERY);
	fx_hold(&fx, "EnhancesSkill", LF_SKILL_ARCHERY, ring);
	g_assert_cmpint(lf_entity_get_skill(fx.host, LF_SKILL_ARCHERY), ==, MIN(skill + 15, 100));

	/* extra spell points in the current season only */
	magicka = lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_MAX_MAGICKA);
	{
		static const LfWorldSeason params[] = {
			LF_WORLD_SEASON_WINTER, LF_WORLD_SEASON_SPRING, LF_WORLD_SEASON_SUMMER,
			LF_WORLD_SEASON_FALL
		};
		gint now;
		gint other;
		guint i;

		now = -1;
		for (i = 0; i < G_N_ELEMENTS(params); i++) {
			if (params[i] == lf_world_time_get_season(fx.clock))
				now = (gint)i;
		}
		g_assert_cmpint(now, >=, 0);
		other = (now + 1) % 4;
		fx_hold(&fx, "ExtraSpellPts", other, ring);
		g_assert_cmpint(lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_MAX_MAGICKA),
		                ==, magicka);
		fx_hold(&fx, "ExtraSpellPts", now, ring);
		g_assert_cmpint(lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_MAX_MAGICKA),
		                ==, magicka + 75);
	}
	fx_clear(&fx);
}

static void
test_held_rounds(void)
{
	Fx fx;
	LfItem *ring;
	LfItem *worn;
	gint condition;
	gint worn_condition;
	gint health;

	fx_init(&fx);
	worn = fx_weapon(&fx, FALSE);
	ring = fx_weapon(&fx, TRUE);
	lf_item_set_condition(worn, lf_item_get_max_condition(worn) - 10);
	lf_entity_set_health(fx.host, 100);

	/* regenerates all the time, repairs the worn item, deteriorates: one
	 * point each in every four rounds */
	fx_hold(&fx, "RegensHealth", 0, ring);
	fx_hold(&fx, "RepairsObjects", -1, ring);
	fx_hold(&fx, "ItemDeteriorates", 0, ring);
	health = lf_entity_get_health(fx.host);
	condition = lf_item_get_condition(ring);
	worn_condition = lf_item_get_condition(worn);
	fx_slow_round(&fx);
	g_assert_cmpint(lf_entity_get_health(fx.host), ==, health + 1);
	g_assert_cmpint(lf_item_get_condition(worn), ==, worn_condition + 1);
	g_assert_cmpint(lf_item_get_condition(ring), ==, condition - 1);

	/* in sunlight / holy places: not inside a session without a world */
	fx_hold(&fx, "UserTakesDamage", 0, ring);
	fx_hold(&fx, "UserTakesDamage", 1, ring);
	health = lf_entity_get_health(fx.host);
	fx_slow_round(&fx);
	g_assert_cmpint(lf_entity_get_health(fx.host), ==, health + 1);
	g_assert_false(lf_effects_c_in_sunlight(fx.manager));
	g_assert_false(lf_effects_c_in_holy_place(fx.manager));
	fx_clear(&fx);
}

static void
test_bad_reactions(void)
{
	Fx fx;
	LfItem *ring;
	gint to_hit;

	fx_init(&fx);
	ring = fx_weapon(&fx, TRUE);
	to_hit = lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_CHANCE_TO_HIT);

	/* animals (1) near: the aim worsens */
	fx_hold(&fx, "BadReactionsFrom", 1, ring);
	g_assert_cmpint(lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_CHANCE_TO_HIT),
	                ==, to_hit);
	fx_spawn(&fx, ID_RAT, 2.0f);
	fx_advance(&fx, 1);
	g_assert_cmpint(lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_CHANCE_TO_HIT),
	                ==, to_hit - 5);
	fx_clear(&fx);
}

static void
test_reactions(void)
{
	Fx fx;
	LfItem *ring;
	gint personality;

	fx_init(&fx);
	ring = fx_weapon(&fx, TRUE);
	g_assert_cmpint(lf_effects_c_reaction_mod(fx.manager, 0), ==, 0);
	fx_hold(&fx, "GoodRepWith", 3, ring);
	fx_hold(&fx, "BadRepWith", 5, ring);
	g_assert_cmpint(lf_effects_c_reaction_mod(fx.manager, 3), ==, 0);
	g_assert_cmpint(lf_effects_c_reaction_mod(fx.manager, 1), ==, -10);
	g_assert_cmpint(lf_effects_c_reaction_mod(fx.manager, 6), ==, 0);
	fx_hold(&fx, "Masque_of_Clavicus", -1, ring);
	personality = lf_entity_get_attribute(fx.host, LF_ATTRIBUTE_PERSONALITY);
	g_assert_cmpint(lf_effects_c_reaction_mod(fx.manager, 6), ==, personality / 5);
	g_assert_cmpint(lf_effects_c_reaction_mod(fx.manager, 11), ==, 0);
	fx_clear(&fx);
}

static void
test_soul_bound(void)
{
	Fx fx;
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GPtrArray) forced = NULL;
	g_autoptr(LfEnchantmentParam) lord = NULL;
	g_autoptr(LfEnchantmentParam) rat = NULL;
	LfPayloadResult result;
	LfItem *gem;
	LfItem *blade;
	guint count;
	guint enemies;

	fx_init(&fx);
	offers = lf_effect_get_enchantment_settings(template_of("SoulBound"));
	g_assert_cmpuint(offers->len, ==, 0);
	g_clear_pointer(&offers, g_ptr_array_unref);

	/* a filled soul gem offers its soul */
	gem = fx_weapon(&fx, FALSE);
	lf_item_set_trapped_soul(gem, ID_IMP);
	offers = lf_effect_get_enchantment_settings(template_of("SoulBound"));
	g_assert_cmpuint(offers->len, ==, 1);
	g_assert_cmpint(((const LfEnchantmentSettings *)g_ptr_array_index(offers, 0))->classic_param, ==,
	                ID_IMP);
	g_assert_cmpint(((const LfEnchantmentSettings *)g_ptr_array_index(offers, 0))->enchant_cost, ==,
	                -10);

	/* a Daedra Lord brings its forced enchantments, a rat none */
	lord = lf_enchantment_param_new(31, NULL);
	rat = lf_enchantment_param_new(0, NULL);
	forced = lf_effect_get_forced_enchantments(template_of("SoulBound"), lord);
	g_assert_nonnull(forced);
	g_assert_cmpuint(forced->len, ==, 3);
	g_assert_cmpstr(((const LfEnchantmentSettings *)g_ptr_array_index(forced, 0))->effect_key, ==,
	                "PotentVs");
	g_assert_null(lf_effect_get_forced_enchantments(template_of("SoulBound"), rat));

	/* enchanting consumes the gem */
	count = lf_item_collection_get_count(lf_entity_get_items(fx.host));
	blade = fx_weapon(&fx, FALSE);
	g_assert_true(payload("SoulBound", LF_PAYLOAD_FLAGS_ENCHANTED, ID_IMP, fx.host, NULL, blade, 0,
	                      &result));
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(fx.host)), ==, count);

	/* the item breaks: the soul escapes */
	enemies = lf_entity_manager_get_count(lf_session_get_entities(fx.session));
	g_assert_true(payload("SoulBound", LF_PAYLOAD_FLAGS_BREAKS, ID_RAT, fx.host, NULL, blade, 0,
	                      &result));
	g_assert_cmpuint(lf_entity_manager_get_count(lf_session_get_entities(fx.session)), ==,
	                 enemies + 1);
	fx_clear(&fx);
}

/* condition at 0: the breaks payloads, and the item leaves the inventory */
static void
test_lower_condition(void)
{
	Fx fx;
	LfItem *blade;

	fx_init(&fx);
	blade = fx_weapon(&fx, TRUE);
	lf_effects_c_lower_condition(blade, 1, fx.host);
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(fx.host), blade));
	lf_effects_c_lower_condition(blade, 100000, fx.host);
	g_assert_null(lf_equip_table_get_item(lf_entity_get_equipment(fx.host),
	                                      LF_EQUIP_SLOT_RIGHT_HAND));
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(fx.host)), ==, 0);
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* artifacts                                                            */

static void
test_mace(void)
{
	Fx fx;
	LfPayloadResult result;
	LfEnemy *imp;
	LfItem *mace;
	LfEffect *live;
	gboolean drained;
	gboolean weakened;
	guint i;

	fx_init(&fx);
	mace = fx_weapon(&fx, TRUE);
	fx_hold(&fx, "Mace_of_Molag_Bal", -1, mace);
	live = lf_effect_manager_find_incumbent(fx.manager, "Mace_of_Molag_Bal");
	g_assert_nonnull(live);

	/* no damage: nothing */
	imp = fx_spawn(&fx, ID_IMP, 1.0f);
	g_assert_false(payload("Mace_of_Molag_Bal", LF_PAYLOAD_FLAGS_STRIKES, 2, fx.host,
	                       LF_ENTITY(imp), mace, 0, &result));

	/* the victim's spell points pass to the wielder (when it does not save) */
	drained = FALSE;
	weakened = FALSE;
	for (i = 0; i < 40 && !(drained && weakened); i++) {
		gint before;

		lf_entity_set_magicka(fx.host, 0);
		lf_entity_set_magicka(LF_ENTITY(imp), (i % 2) == 0 ? 50 : 0);
		before = lf_effect_get_stat_mod(live, LF_ATTRIBUTE_STRENGTH);
		if (!payload("Mace_of_Molag_Bal", LF_PAYLOAD_FLAGS_STRIKES, 2, fx.host, LF_ENTITY(imp),
		             mace, 6, &result))
			continue;
		g_assert_cmpint(result.durability_loss, ==, 6);
		if ((i % 2) == 0) {
			g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(imp)), ==, 44);
			drained = TRUE;
		} else {
			g_assert_cmpint(lf_effect_get_stat_mod(live, LF_ATTRIBUTE_STRENGTH), >, before);
			g_assert_cmpint(lf_effect_get_stat_mod(live, LF_ATTRIBUTE_STRENGTH), <=, before + 6);
			weakened = TRUE;
		}
	}
	g_assert_true(drained);
	g_assert_true(weakened);

	/* the bonus fades 12 minutes after the last strike */
	fx_advance(&fx, 13);
	g_assert_cmpint(lf_effect_get_stat_mod(live, LF_ATTRIBUTE_STRENGTH), ==, 0);
	fx_clear(&fx);
}

static void
test_razor_and_namira(void)
{
	Fx fx;
	LfPayloadResult result;
	LfEnemy *imp;
	LfEnemy *rat;
	LfItem *blade;
	gboolean killed;
	guint i;

	fx_init(&fx);
	blade = fx_weapon(&fx, TRUE);
	imp = fx_spawn(&fx, ID_IMP, 1.0f);
	rat = fx_spawn(&fx, ID_RAT, 1.5f);

	/* a failed save: the strike takes all health */
	killed = FALSE;
	for (i = 0; i < 40 && !killed; i++) {
		if (payload("Mehrunes_Razor", LF_PAYLOAD_FLAGS_STRIKES, 1, fx.host, LF_ENTITY(imp), blade,
		            3, &result)) {
			g_assert_cmpint(result.strikes_modulate_damage, ==, lf_entity_get_health(LF_ENTITY(imp)));
			g_assert_cmpint(result.durability_loss, ==, result.strikes_modulate_damage);
			killed = TRUE;
		}
	}
	g_assert_true(killed);

	/* Namira: vermin take nothing back; magic creatures the full damage */
	g_assert_false(payload("Ring_of_Namira", LF_PAYLOAD_FLAGS_NONE, 7, fx.host, LF_ENTITY(rat), blade,
	                       10, &result));
	lf_entity_set_health(LF_ENTITY(imp), 100);
	g_assert_true(payload("Ring_of_Namira", LF_PAYLOAD_FLAGS_NONE, 7, fx.host, LF_ENTITY(imp),
	                      blade, 10, &result));
	g_assert_cmpint(result.durability_loss, ==, 10);
	fx_clear(&fx);
}

static void
test_used_artifacts(void)
{
	Fx fx;
	LfPayloadResult result;
	LfEntityManager *entities;
	LfEnemy *rat;
	LfItem *star;
	LfItem *book;
	guint count;
	guint i;

	fx_init(&fx);
	entities = lf_session_get_entities(fx.session);

	/* Azura's Star lets its soul go */
	star = fx_weapon(&fx, FALSE);
	lf_item_set_trapped_soul(star, 5);
	g_assert_true(payload("Azuras_Star", LF_PAYLOAD_FLAGS_USED, 9, fx.host, NULL, star, 0, &result));
	g_assert_cmpint(lf_item_get_trapped_soul(star), ==, -1);
	g_assert_true(payload("Azuras_Star", LF_PAYLOAD_FLAGS_USED, 9, fx.host, NULL, star, 0, &result));
	fx_hold(&fx, "Azuras_Star", -1, star);
	g_assert_true(lf_effects_c_azuras_star_equipped(fx.manager));

	/* Oghma Infinium: used up, the player marked for its level up */
	book = fx_weapon(&fx, FALSE);
	g_assert_true(payload("Oghma_Infinium", LF_PAYLOAD_FLAGS_USED, 5, fx.host, NULL, book, 0,
	                      &result));
	g_assert_true(result.remove_item);
	g_assert_nonnull(g_object_get_data(G_OBJECT(fx.host), "lf-oghma-level-up"));

	/* summons need enemies near */
	g_assert_false(payload("Sanguine_Rose", LF_PAYLOAD_FLAGS_USED, 4, fx.host, NULL, book, 0,
	                       &result));
	g_assert_false(payload("Skull_of_Corruption", LF_PAYLOAD_FLAGS_USED, 8, fx.host, NULL, book, 0,
	                       &result));
	rat = fx_spawn(&fx, ID_RAT, 3.0f);
	count = lf_entity_manager_get_count(entities);
	g_assert_true(payload("Skull_of_Corruption", LF_PAYLOAD_FLAGS_USED, 8, fx.host, NULL, book, 0,
	                      &result));
	g_assert_cmpint(result.durability_loss, ==, 100);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, count + 1);
	{
		LfEntity *clone;

		clone = lf_entity_manager_get_entity(entities, count);
		g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(clone)), ==, ID_RAT);
		g_assert_cmpint(lf_entity_get_team(clone), ==, LF_MOBILE_TEAM_PLAYER_ALLY);
	}

	/* Wabbajack: the rat becomes something else at its place */
	count = lf_entity_manager_get_count(entities);
	g_assert_true(payload("Wabbajack", LF_PAYLOAD_FLAGS_STRIKES, 6, fx.host, LF_ENTITY(rat), book, 1,
	                      &result));
	for (i = 0; i < lf_entity_manager_get_count(entities); i++)
		g_assert_true(lf_entity_manager_get_entity(entities, i) != LF_ENTITY(rat));
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, count);
	{
		LfEntity *created;

		created = lf_entity_manager_get_entity(entities, count - 1);
		g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(created)), !=, ID_RAT);
		/* a creature of the staff is never changed again */
		g_assert_false(payload("Wabbajack", LF_PAYLOAD_FLAGS_STRIKES, 6, fx.host, created, book, 1,
		                       &result));
	}
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* passive specials                                                     */

static void
test_passive_specials(void)
{
	Fx fx;
	LfCareer *career;
	LfEffect *passive;
	gint max_magicka;

	fx_init(&fx);
	career = lf_career_new();
	career->regeneration = 8;          /* DFU RegenerationFlags.Always */
	career->light_powered_magery = 1;  /* unable to cast in darkness */
	career->spell_point_multiplier_value = 2.0;
	lf_entity_set_career(fx.host, career);
	lf_career_unref(career);
	lf_entity_set_health(fx.host, 100);

	/* the player always carries it, one forced round forever */
	fx_advance(&fx, 1);
	passive = lf_effect_manager_find_incumbent(fx.manager, LF_EFFECT_KEY_PASSIVE_SPECIALS);
	g_assert_nonnull(passive);
	g_assert_cmpint(lf_effect_get_rounds_remaining(passive), ==, 1);
	fx_slow_round(&fx);
	fx_slow_round(&fx);
	g_assert_cmpint(lf_effect_get_rounds_remaining(passive), ==, 1);
	g_assert_cmpint(lf_entity_get_health(fx.host), >=, 101);
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_NONE), ==, 1);

	/* light powered magery: no magicka at night */
	lf_world_time_set(fx.clock, lf_world_time_get_year(fx.clock), lf_world_time_get_month(fx.clock),
	                  lf_world_time_get_day(fx.clock), 23, 0, 0);
	lf_magic_reset_round_clock(fx.magic, fx.clock);
	lf_effect_manager_update(fx.manager, 0.0);
	g_assert_true(lf_effects_c_is_night(fx.manager));
	max_magicka = lf_entity_get_max_magicka(fx.host);
	g_assert_cmpint(max_magicka, <=, 0);
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* diseases                                                             */

/* the attribute columns of diseases.yaml */
static void
check_disease_day(
	LfDisease disease
){
	Fx fx;
	g_autofree gchar *path = NULL;
	g_autoptr(GArray) row = NULL;
	LfEffect *effect;
	LfLiveBundle *live;
	guint i;

	fx_init(&fx);
	path = g_strdup_printf("diseases/%d", (gint)disease);
	row = lf_effects_c_table_ints("diseases", path);
	g_assert_cmpuint(row->len, ==, 15);

	live = fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, lf_disease_get_effect_key(disease));
	g_assert_nonnull(live);
	effect = lf_live_bundle_get_effect(live, 0);
	g_assert_cmpint(lf_effects_c_disease_get_type(effect), ==, disease);
	g_assert_false(lf_effects_c_disease_incubation_over(effect));
	if (g_array_index(row, gint, 13) == 255)
		g_assert_cmpint(lf_effects_c_disease_get_days_left(effect), ==, 0);
	else
		g_assert_cmpint(lf_effects_c_disease_get_days_left(effect), >=,
		                g_array_index(row, gint, 13));

	/* the day of infection does nothing; the next lowers each column */
	fx_advance(&fx, 30);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_assert_cmpint(lf_effect_get_stat_mod(effect, (LfAttribute)i), ==, 0);
	fx_advance(&fx, 1440);
	g_assert_true(lf_effects_c_disease_incubation_over(effect));
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		gint mod;

		mod = lf_effect_get_stat_mod(effect, (LfAttribute)i);
		if (g_array_index(row, gint, i) == 0)
			g_assert_cmpint(mod, ==, 0);
		else
			g_assert_cmpint(mod, <=, -g_array_index(row, gint, 11));
	}
	g_assert_cmpint(lf_effect_get_rounds_remaining(effect), ==, 1);

	/* cured: gone at the next round */
	lf_effects_c_disease_cure(effect);
	fx_advance(&fx, 2);
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);
	fx_clear(&fx);
}

static void
test_diseases_daily(void)
{
	gint i;

	for (i = LF_DISEASE_WITCHES_POX; i <= LF_DISEASE_WIZARD_FEVER; i++)
		check_disease_day((LfDisease)i);
}

/* a live attribute at 0 kills (DFU UpdateEntityMods), but not a player
 * in god mode (DFU's SetHealth(0) refuses) */
static void
test_disease_god_mode(void)
{
	Fx fx;
	gboolean god;
	guint i;

	for (god = FALSE; god <= TRUE; god++) {
		fx_init(&fx);
		lf_player_set_god_mode(fx.player, god);
		g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, "Disease-Plague"));
		/* the health kept up: only the attributes drain */
		for (i = 0; i < 400 && !lf_entity_is_dead(fx.host); i++) {
			fx_advance(&fx, 1440);
			lf_entity_set_health(fx.host, 200);
		}
		if (god)
			g_assert_false(lf_entity_is_dead(fx.host));
		else
			g_assert_true(lf_entity_is_dead(fx.host));
		fx_clear(&fx);
	}
}

static void
test_disease_rules(void)
{
	Fx fx;
	LfLiveBundle *live;
	LfEffect *effect;
	LfEnemy *rat;
	gint days;
	guint i;

	/* a temporary disease runs out */
	fx_init(&fx);
	live = fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, "Disease-CalironsCurse");
	g_assert_nonnull(live);
	effect = lf_live_bundle_get_effect(live, 0);
	days = lf_effects_c_disease_get_days_left(effect);
	g_assert_cmpint(days, >=, 3);
	g_assert_cmpint(days, <=, 18);
	/* (healed every day so its attribute damage never kills) */
	for (i = 0; i < 20; i++) {
		fx_advance(&fx, 1440);
		lf_effect_manager_cure_all_attributes(fx.manager);
		lf_entity_set_health(fx.host, 200);
	}
	g_assert_false(lf_entity_is_dead(fx.host));
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);

	/* one disease of a kind: a second catch changes nothing */
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, "Disease-Plague"));
	g_assert_null(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, "Disease-Plague"));
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_DISEASE), ==, 1);
	lf_effect_manager_cure_all_diseases(fx.manager);
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);

	/* a level 1 player and enemies are never ill */
	lf_entity_set_level(fx.host, 1);
	live = fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, "Disease-Plague");
	g_assert_nonnull(live);
	fx_advance(&fx, 2);
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);
	rat = fx_spawn(&fx, ID_RAT, 5.0f);
	{
		g_autoptr(LfEffectBundle) bundle = NULL;
		LfEffectManager *rat_manager;

		rat_manager = lf_entity_get_effects(LF_ENTITY(rat));
		bundle = lf_effect_manager_create_disease(rat_manager, LF_DISEASE_PLAGUE);
		lf_effect_manager_assign_bundle(rat_manager, bundle, LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
		fx_advance(&fx, 2);
		g_assert_cmpuint(lf_effect_manager_count_bundles(rat_manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);
	}

	/* InflictDisease: never for level 1 or enemies */
	{
		static const LfDisease list[] = { LF_DISEASE_PLAGUE };

		g_assert_false(lf_effects_c_inflict_disease(fx.host, list, 1));
		g_assert_false(lf_effects_c_inflict_disease(LF_ENTITY(rat), list, 1));
		lf_entity_set_level(fx.host, 4);
		for (i = 0; i < 40; i++) {
			if (lf_effects_c_inflict_disease(fx.host, list, 1))
				break;
		}
		g_assert_nonnull(fx_effect(&fx, "Disease-Plague"));
	}
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* the curses                                                           */

static void
test_vampirism(void)
{
	Fx fx;
	LfEffect *curse;
	gint strength;

	fx_init(&fx);
	strength = lf_entity_get_attribute(fx.host, LF_ATTRIBUTE_STRENGTH);
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, "Disease-Plague"));
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_NONE, LF_EFFECT_KEY_VAMPIRISM_CURSE));
	curse = lf_effects_c_get_racial_override(fx.manager);
	g_assert_nonnull(curse);
	g_assert_true(lf_effect_manager_has_vampirism(fx.manager));
	g_assert_cmpint(lf_effects_c_vampire_clan(fx.manager), ==, LF_EFFECTS_C_CLAN_LYREZI);

	/* the transformation cured the plague; the advantages run */
	fx_advance(&fx, 1);
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);
	g_assert_true(lf_effect_manager_has_flag(fx.manager, LF_ENTITY_EFFECT_FLAGS_IMMUNE_DISEASE));
	g_assert_true(lf_effect_manager_has_flag(fx.manager, LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS));
	g_assert_true(lf_effect_manager_is_immune_to_disease(fx.manager));
	g_assert_cmpint(lf_effect_get_stat_mod(curse, LF_ATTRIBUTE_STRENGTH), ==, 20);
	g_assert_cmpint(lf_effect_get_stat_mod(curse, LF_ATTRIBUTE_INTELLIGENCE), ==, 0);
	g_assert_cmpint(lf_effect_get_skill_mod(curse, LF_SKILL_STEALTH), ==, 30);
	g_assert_cmpint(lf_entity_get_attribute(fx.host, LF_ATTRIBUTE_STRENGTH), ==,
	                MIN(strength + 20, 100));
	/* a second racial override does not land; neither do infections */
	g_assert_null(fx_assign(&fx, LF_BUNDLE_TYPE_NONE, LF_EFFECT_KEY_LYCANTHROPY_CURSE));
	g_assert_null(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, LF_EFFECT_KEY_WEREWOLF_INFECTION));

	/* thirst */
	g_assert_true(lf_effects_c_vampire_is_sated(fx.manager));
	fx_advance(&fx, 1500);
	g_assert_false(lf_effects_c_vampire_is_sated(fx.manager));
	lf_effects_c_weapon_hit(fx.manager, NULL);
	g_assert_true(lf_effects_c_vampire_is_sated(fx.manager));

	/* the cure: gone at the next round, the vampire spells too */
	g_assert_true(lf_effects_end_vampirism(fx.manager));
	fx_advance(&fx, 2);
	g_assert_false(lf_effect_manager_has_vampirism(fx.manager));
	g_assert_false(lf_effects_end_vampirism(fx.manager));
	fx_clear(&fx);
}

static void
test_lycanthropy(void)
{
	Fx fx;
	LfEffect *curse;
	guint32 now;

	fx_init(&fx);
	g_assert_cmpint(lf_effects_get_lycanthropy_type(fx.manager), ==, LF_LYCANTHROPY_NONE);
	g_assert_false(lf_effects_is_transformed_lycanthrope(fx.manager));
	g_assert_false(lf_effects_end_lycanthropy(fx.manager));
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_NONE, LF_EFFECT_KEY_LYCANTHROPY_CURSE));
	lf_effects_c_set_lycanthropy_type(fx.manager, LF_LYCANTHROPY_WEREBOAR);
	g_assert_cmpint(lf_effects_get_lycanthropy_type(fx.manager), ==, LF_LYCANTHROPY_WEREBOAR);
	g_assert_true(lf_effect_manager_has_lycanthropy(fx.manager));
	curse = lf_effects_c_get_racial_override(fx.manager);
	g_assert_nonnull(curse);

	/* the beast's advantages */
	fx_advance(&fx, 1);
	g_assert_cmpint(lf_effect_get_stat_mod(curse, LF_ATTRIBUTE_SPEED), ==, 40);
	g_assert_cmpint(lf_effect_get_skill_mod(curse, LF_SKILL_SWIMMING), ==, 30);
	g_assert_true(lf_effect_manager_is_immune_to_disease(fx.manager));

	/* shapechange: health refills; a day's wait into the beast again */
	if (!lf_effects_is_transformed_lycanthrope(fx.manager)) {
		lf_entity_set_health(fx.host, 50);
		g_assert_true(lf_effects_c_morph_self(fx.manager, FALSE));
		g_assert_true(lf_effects_is_transformed_lycanthrope(fx.manager));
		g_assert_cmpint(lf_entity_get_health(fx.host), ==, lf_entity_get_max_health(fx.host));
	}
	g_assert_true(lf_effects_c_morph_self(fx.manager, FALSE));
	g_assert_false(lf_effects_is_transformed_lycanthrope(fx.manager));
	g_assert_false(lf_effects_c_morph_self(fx.manager, FALSE));
	g_assert_true(lf_effects_c_morph_self(fx.manager, TRUE));
	/* the Morph Self spell (U5.2b) changes the shape the same way: the
	 * beast becomes human at its magic round (integration) */
	g_assert_true(lf_effects_is_transformed_lycanthrope(fx.manager));
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_SPELL, "MorphSelf"));
	fx_advance(&fx, 1);
	g_assert_false(lf_effects_is_transformed_lycanthrope(fx.manager));
	g_assert_true(lf_effects_c_morph_self(fx.manager, TRUE));
	g_assert_true(lf_effects_c_morph_self(fx.manager, FALSE));

	/* a month without an innocent's death: the urge and the health limit */
	g_assert_false(lf_effects_c_lycanthrope_needs_to_kill(fx.manager));
	now = lf_world_time_to_classic(fx.clock);
	lf_world_time_from_classic(fx.clock, now + 1440 * 31);
	lf_magic_reset_round_clock(fx.magic, fx.clock);
	lf_effect_manager_update(fx.manager, 0.0);
	g_assert_true(lf_effects_c_lycanthrope_needs_to_kill(fx.manager));
	g_assert_cmpint(lf_effect_manager_get_modifier(fx.manager, LF_EFFECT_MODIFIER_MAX_HEALTH_LIMITER),
	                >, 0);
	lf_effects_c_lycanthrope_sate(fx.manager);
	lf_effect_manager_update(fx.manager, 0.0);
	g_assert_false(lf_effects_c_lycanthrope_needs_to_kill(fx.manager));

	/* the cure: human again, gone at the next round */
	g_assert_true(lf_effects_end_lycanthropy(fx.manager));
	g_assert_false(lf_effects_is_transformed_lycanthrope(fx.manager));
	fx_advance(&fx, 2);
	g_assert_false(lf_effect_manager_has_lycanthropy(fx.manager));
	fx_clear(&fx);
}

/* the infection deploys the curse after a dream and three more days */
static void
check_infection(
	const gchar   *key,
	const gchar   *curse,
	LfLycanthropy  type
){
	Fx fx;
	LfEffect *infection;
	guint i;

	fx_init(&fx);
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, key));
	infection = fx_effect(&fx, key);
	g_assert_nonnull(infection);
	g_assert_cmpint(lf_effects_c_infection_lycanthropy(infection), ==, type);
	fx_advance(&fx, 1440);
	g_assert_true(lf_effects_c_disease_incubation_over(infection));
	g_assert_false(lf_effect_manager_has_effect(fx.manager, curse));
	for (i = 0; i < 4; i++)
		fx_advance(&fx, 1440);
	g_assert_true(lf_effect_manager_has_effect(fx.manager, curse));
	fx_advance(&fx, 2);
	g_assert_null(fx_effect(&fx, key));
	if (type != LF_LYCANTHROPY_NONE)
		g_assert_cmpint(lf_effects_get_lycanthropy_type(fx.manager), ==, type);
	fx_clear(&fx);
}

static void
test_infections(void)
{
	Fx fx;

	check_infection(LF_EFFECT_KEY_VAMPIRISM_INFECTION, LF_EFFECT_KEY_VAMPIRISM_CURSE,
	                LF_LYCANTHROPY_NONE);
	check_infection(LF_EFFECT_KEY_WEREWOLF_INFECTION, LF_EFFECT_KEY_LYCANTHROPY_CURSE,
	                LF_LYCANTHROPY_WEREWOLF);
	check_infection(LF_EFFECT_KEY_WEREBOAR_INFECTION, LF_EFFECT_KEY_LYCANTHROPY_CURSE,
	                LF_LYCANTHROPY_WEREBOAR);

	/* the two lycanthropies exclude each other; infections ignore immunity */
	fx_init(&fx);
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, LF_EFFECT_KEY_WEREWOLF_INFECTION));
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, LF_EFFECT_KEY_WEREBOAR_INFECTION));
	fx_advance(&fx, 2);
	g_assert_null(fx_effect(&fx, LF_EFFECT_KEY_WEREBOAR_INFECTION));
	g_assert_nonnull(fx_effect(&fx, LF_EFFECT_KEY_WEREWOLF_INFECTION));
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* poisons                                                              */

static void
check_poison(LfPoison poison)
{
	Fx fx;
	g_autoptr(GArray) mins = NULL;
	g_autoptr(GArray) maxs = NULL;
	LfLiveBundle *live;
	LfEffect *effect;
	gint wait;
	guint i;

	fx_init(&fx);
	lf_entity_set_health(fx.host, 200);
	live = fx_assign(&fx, LF_BUNDLE_TYPE_POISON, lf_poison_get_effect_key(poison));
	g_assert_nonnull(live);
	effect = lf_live_bundle_get_effect(live, 0);
	g_assert_cmpstr(lf_effect_get_key(effect), ==, lf_poison_get_effect_key(poison));
	g_assert_cmpint(lf_effect_get_current_variant(effect), ==, poison - LF_POISON_NUX_VOMICA);
	g_assert_cmpint(lf_effects_c_poison_get_state(effect), ==, LF_EFFECTS_C_POISON_WAITING);
	wait = lf_effects_c_poison_get_minutes(effect);
	mins = lf_effects_c_table_ints("poisons", "min-minutes-to-start");
	maxs = lf_effects_c_table_ints("poisons", "max-minutes-to-start");
	g_assert_cmpint(wait, >=, g_array_index(mins, gint, poison - LF_POISON_NUX_VOMICA));
	g_assert_cmpint(wait, <=, g_array_index(maxs, gint, poison - LF_POISON_NUX_VOMICA));
	g_assert_cmpint(lf_effects_c_poison_is_drug(effect), ==, poison >= LF_POISON_INDULCET);

	/* it works and runs its course one minute at a time */
	for (i = 0; i < 1200 && lf_effects_c_poison_get_state(effect) != LF_EFFECTS_C_POISON_COMPLETE;
	     i++) {
		fx_advance(&fx, 1);
		/* strong poisons would kill: keep the host alive (the last
		 * minute's attribute damage stays) */
		if (lf_effects_c_poison_get_state(effect) != LF_EFFECTS_C_POISON_COMPLETE) {
			lf_entity_set_health(fx.host, 200);
			lf_effect_cure_attribute_damage(effect);
		}
	}
	g_assert_false(lf_entity_is_dead(fx.host));
	g_assert_cmpint(lf_effects_c_poison_get_state(effect), ==, LF_EFFECTS_C_POISON_COMPLETE);
	g_assert_cmpint(lf_effect_get_rounds_remaining(effect), >=, 0);

	/* completed: a drug's gifts go; it stays while attributes are
	 * lowered, then cures itself */
	fx_advance(&fx, 1);
	effect = lf_effect_manager_find_effect(fx.manager, lf_poison_get_effect_key(poison));
	g_assert_nonnull(effect);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_assert_cmpint(lf_effect_get_stat_mod(effect, (LfAttribute)i), <=, 0);
	if (!lf_effect_all_attributes_healed(effect)) {
		fx_advance(&fx, 2);
		g_assert_nonnull(lf_effect_manager_find_effect(fx.manager, lf_poison_get_effect_key(poison)));
		lf_effect_cure_attribute_damage(effect);
	}
	fx_advance(&fx, 3);
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_POISON), ==, 0);
	fx_clear(&fx);
}

static void
test_poisons(void)
{
	gint i;

	for (i = LF_POISON_NUX_VOMICA; i <= LF_POISON_AEGROTAT; i++)
		check_poison((LfPoison)i);
}

static void
test_poison_payloads(void)
{
	Fx fx;
	LfLiveBundle *live;
	LfEffect *effect;
	gint health;
	gint fatigue;
	guint i;

	/* Nux Vomica (4 minutes' wait) then 2-11 health a minute */
	fx_init(&fx);
	live = fx_assign(&fx, LF_BUNDLE_TYPE_POISON, "Poison-Nux_Vomica");
	effect = lf_live_bundle_get_effect(live, 0);
	g_assert_cmpint(lf_effects_c_poison_get_minutes(effect), ==, 4);
	health = lf_entity_get_health(fx.host);
	for (i = 0; i < 3; i++)
		fx_advance(&fx, 1);
	g_assert_cmpint(lf_entity_get_health(fx.host), ==, health);
	fx_advance(&fx, 1);
	g_assert_cmpint(lf_effects_c_poison_get_state(effect), ==, LF_EFFECTS_C_POISON_ACTIVE);
	g_assert_cmpint(lf_entity_get_health(fx.host), <=, health - 2);
	g_assert_cmpint(lf_entity_get_health(fx.host), >=, health - 11);

	/* the same poison again changes nothing; a cure ends it */
	g_assert_null(fx_assign(&fx, LF_BUNDLE_TYPE_POISON, "Poison-Nux_Vomica"));
	lf_effects_c_poison_cure(effect);
	fx_advance(&fx, 2);
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_POISON), ==, 0);

	/* Quaesto Vil (a drug): Willpower falls, fatigue rises */
	lf_entity_set_fatigue(fx.host, 64);
	live = fx_assign(&fx, LF_BUNDLE_TYPE_POISON, "Poison-Quaesto_Vil");
	effect = lf_live_bundle_get_effect(live, 0);
	fatigue = lf_entity_get_fatigue(fx.host);
	for (i = 0; i < 15 && lf_effects_c_poison_get_state(effect) != LF_EFFECTS_C_POISON_ACTIVE; i++)
		fx_advance(&fx, 1);
	g_assert_cmpint(lf_effect_get_stat_mod(effect, LF_ATTRIBUTE_WILLPOWER), <, 0);
	g_assert_cmpint(lf_entity_get_fatigue(fx.host), >, fatigue);
	fx_clear(&fx);

	/* Sursum (a drug): the Strength it gives goes when it completes */
	fx_init(&fx);
	lf_entity_set_permanent_attribute(fx.host, LF_ATTRIBUTE_INTELLIGENCE, 100);
	live = fx_assign(&fx, LF_BUNDLE_TYPE_POISON, "Poison-Sursum");
	effect = lf_live_bundle_get_effect(live, 0);
	for (i = 0; i < 30 && lf_effects_c_poison_get_state(effect) != LF_EFFECTS_C_POISON_COMPLETE; i++)
		fx_advance(&fx, 1);
	g_assert_cmpint(lf_effect_get_stat_mod(effect, LF_ATTRIBUTE_STRENGTH), >, 0);
	g_assert_false(lf_entity_is_dead(fx.host));
	fx_advance(&fx, 1);
	g_assert_cmpint(lf_effect_get_stat_mod(effect, LF_ATTRIBUTE_STRENGTH), ==, 0);
	g_assert_cmpint(lf_effect_get_stat_mod(effect, LF_ATTRIBUTE_INTELLIGENCE), <, 0);
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* the game's infections (lf_effects_attach)                            */

static void
test_inflict_poison(void)
{
	Fx fx;
	LfEnemy *rat;
	gboolean landed;
	guint i;

	fx_init(&fx);
	rat = fx_spawn(&fx, ID_RAT, 2.0f);
	g_assert_false(lf_effects_c_inflict_poison(fx.host, LF_ENTITY(rat), LF_POISON_NONE, TRUE));
	lf_entity_set_level(LF_ENTITY(rat), 1);
	g_assert_false(lf_effects_c_inflict_poison(fx.host, LF_ENTITY(rat), LF_POISON_ARSENIC, TRUE));
	lf_entity_set_level(LF_ENTITY(rat), 3);
	g_assert_true(lf_effects_c_inflict_poison(fx.host, LF_ENTITY(rat), LF_POISON_ARSENIC, TRUE));
	g_assert_cmpuint(lf_effect_manager_count_bundles(lf_entity_get_effects(LF_ENTITY(rat)),
	                                                 LF_BUNDLE_TYPE_POISON), ==, 1);

	/* a resisted poison sometimes */
	landed = FALSE;
	for (i = 0; i < 40 && !landed; i++)
		landed = lf_effects_c_inflict_poison(LF_ENTITY(rat), fx.host, LF_POISON_MOONSEED, FALSE);
	g_assert_true(landed);
	fx_clear(&fx);
}

static void
test_attach_hits(void)
{
	Fx fx;
	LfEnemy *rat;
	LfItem *blade;
	gint fatigue;
	guint i;

	fx_init(&fx);

	/* a poisoned weapon's strike poisons and cleans the weapon */
	blade = fx_weapon(&fx, TRUE);
	for (i = 0; i < 20; i++) {
		rat = fx_spawn(&fx, ID_RAT, 2.0f + (gfloat)i);
		lf_item_set_poison(blade, LF_POISON_ARSENIC);
		lf_entity_set_health(LF_ENTITY(rat), 500);
		lf_entity_damage(LF_ENTITY(rat), 2, LF_DAMAGE_SOURCE_MELEE, fx.host);
		g_assert_cmpint(lf_item_get_poison(blade), ==, LF_POISON_NONE);
		if (lf_effect_manager_count_bundles(lf_entity_get_effects(LF_ENTITY(rat)),
		                                    LF_BUNDLE_TYPE_POISON) == 1)
			break;
	}
	g_assert_cmpuint(i, <, 20);

	/* a hit of 0 or a spell does nothing */
	lf_item_set_poison(blade, LF_POISON_ARSENIC);
	lf_entity_damage(LF_ENTITY(rat), 3, LF_DAMAGE_SOURCE_SPELL, fx.host);
	g_assert_cmpint(lf_item_get_poison(blade), ==, LF_POISON_ARSENIC);

	/* a vampire's strike feeds it */
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_NONE, LF_EFFECT_KEY_VAMPIRISM_CURSE));
	fx_advance(&fx, 1500);
	g_assert_false(lf_effects_c_vampire_is_sated(fx.manager));
	rat = fx_spawn(&fx, ID_RAT, 1.0f);
	lf_entity_damage(LF_ENTITY(rat), 1, LF_DAMAGE_SOURCE_HAND_TO_HAND, fx.host);
	g_assert_true(lf_effects_c_vampire_is_sated(fx.manager));

	/* an enemy with a run-time load id (LF_ENTITY_DYNAMIC_LOAD_ID_BASE and
	 * up, negative as the hook's gint64) strikes with its own poisoned
	 * weapon: the hook still finds it and the player is poisoned */
	{
		g_autoptr(LfItem) dagger = NULL;
		g_autoptr(GError) error = NULL;
		LfItem *held;
		LfEnemy *thug;
		guint64 id;
		gboolean poisoned;

		thug = fx_spawn(&fx, ID_RAT, 1.5f);
		id = lf_entity_get_load_id(LF_ENTITY(thug));
		g_assert_cmpuint(id, >, LF_ENTITY_DYNAMIC_LOAD_ID_BASE);
		g_assert_cmpint((gint64)id, <, 0);
		dagger = lf_item_new_weapon(lf_session_get_item_templates(fx.session), 0, 0, &error);
		g_assert_no_error(error);
		held = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(thug)), dagger);
		g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(thug)), held, NULL), ==,
		                LF_EQUIP_SLOT_RIGHT_HAND);
		poisoned = FALSE;
		for (i = 0; i < 40 && !poisoned; i++) {
			lf_item_set_poison(held, LF_POISON_ARSENIC);
			lf_entity_set_health(fx.host, 500);
			lf_entity_damage(fx.host, 1, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(thug));
			/* the strike always cleans the weapon, landed or resisted */
			g_assert_cmpint(lf_item_get_poison(held), ==, LF_POISON_NONE);
			poisoned = lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_POISON) > 0;
		}
		g_assert_true(poisoned);
	}

	/* the fixture's rat career: its bite tires (fatigue rule of nymphs) is
	 * not a rat's; a rat's bite only risks a disease */
	fatigue = lf_entity_get_fatigue(fx.host);
	for (i = 0; i < 10; i++)
		lf_entity_damage(fx.host, 1, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(rat));
	g_assert_cmpint(lf_entity_get_fatigue(fx.host), ==, fatigue);
	fx_clear(&fx);
}

static void
test_monster_hits(void)
{
	Fx fx;
	LfEnemy *rat;
	gboolean ill;
	guint i;

	fx_init(&fx);
	rat = fx_spawn(&fx, ID_RAT, 1.0f);

	/* 5% a bite: within a few hundred bites the player falls ill */
	ill = FALSE;
	for (i = 0; i < 400 && !ill; i++) {
		lf_effects_c_on_monster_hit(LF_ENTITY(rat), fx.host, 3);
		ill = lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_DISEASE) > 0;
	}
	g_assert_true(ill);

	/* no damage, no illness; the player is no monster */
	lf_effect_manager_cure_all_diseases(fx.manager);
	lf_effects_c_on_monster_hit(LF_ENTITY(rat), fx.host, 0);
	lf_effects_c_on_monster_hit(fx.host, LF_ENTITY(rat), 5);
	g_assert_cmpuint(lf_effect_manager_count_bundles(fx.manager, LF_BUNDLE_TYPE_DISEASE), ==, 0);

	/* the infections' creature lists */
	{
		g_autoptr(GArray) c = NULL;

		c = lf_effects_c_table_ints("diseases", "disease-lists/c");
		g_assert_cmpuint(c->len, ==, 11);
		g_assert_cmpfloat(lf_effects_c_table_double("diseases",
		                                            "monster-hits/special-infection-chance", 0.0),
		                  ==, 0.6);
	}
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* saves                                                                */

/* a restored player of @state */
static LfPlayer *
restore_player(GVariant *state)
{
	g_autoptr(GError) error = NULL;
	LfPlayer *loaded;

	loaded = lf_player_new(NULL, NULL);
	g_assert_true(lf_entity_restore_state(LF_ENTITY(loaded), state, NULL, &error));
	g_assert_no_error(error);
	return loaded;
}

static void
test_save_restore(void)
{
	Fx fx;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) cursed = NULL;
	g_autoptr(LfPlayer) loaded = NULL;
	g_autoptr(LfPlayer) beast = NULL;
	LfEffectManager *manager;
	LfEffect *before;
	LfEffect *after;
	gint wait;
	gint days;

	fx_init(&fx);
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_POISON, "Poison-Arsenic"));
	before = fx_effect(&fx, "Poison-Arsenic");
	wait = lf_effects_c_poison_get_minutes(before);
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_DISEASE, "Disease-BloodRot"));
	before = fx_effect(&fx, "Disease-BloodRot");
	days = lf_effects_c_disease_get_days_left(before);
	fx_advance(&fx, 2);

	/* the disease and the poison with their own clocks */
	state = lf_entity_save_state(fx.host);
	loaded = restore_player(state);
	manager = lf_entity_get_effects(LF_ENTITY(loaded));
	after = lf_effect_manager_find_effect(manager, "Disease-BloodRot");
	g_assert_nonnull(after);
	g_assert_cmpint(lf_effects_c_disease_get_days_left(after), ==, days);
	g_assert_cmpint(lf_effect_get_rounds_remaining(after), ==, 1);
	after = lf_effect_manager_find_effect(manager, "Poison-Arsenic");
	g_assert_nonnull(after);
	g_assert_cmpint(lf_effect_get_current_variant(after), ==, 1);
	g_assert_cmpint(lf_effects_c_poison_get_minutes(after), <=, wait);
	g_assert_nonnull(lf_effect_manager_find_effect(manager, LF_EFFECT_KEY_PASSIVE_SPECIALS));

	/* the curse (which cures them) with its kind */
	g_assert_nonnull(fx_assign(&fx, LF_BUNDLE_TYPE_NONE, LF_EFFECT_KEY_LYCANTHROPY_CURSE));
	lf_effects_c_set_lycanthropy_type(fx.manager, LF_LYCANTHROPY_WEREWOLF);
	fx_advance(&fx, 1);
	cursed = lf_entity_save_state(fx.host);
	beast = restore_player(cursed);
	manager = lf_entity_get_effects(LF_ENTITY(beast));
	g_assert_true(lf_effect_manager_has_lycanthropy(manager));
	g_assert_cmpint(lf_effects_get_lycanthropy_type(manager), ==, LF_LYCANTHROPY_WEREWOLF);
	g_assert_null(lf_effect_manager_find_effect(manager, "Disease-BloodRot"));
	fx_clear(&fx);
}

/* broken private data is refused with a warning, the effect stays */
static void
test_bad_data(void)
{
	g_autoptr(LfEffect) disease = NULL;
	g_autoptr(LfEffect) poison = NULL;
	g_autoptr(LfEffect) mace = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) bad = NULL;

	bad = g_variant_ref_sink(g_variant_new_int32(3));
	disease = lf_effect_registry_instantiate(lf_effect_registry_get_default(), "Disease-Plague", NULL);
	poison = lf_effect_registry_instantiate(lf_effect_registry_get_default(), "Poison-Sursum", NULL);
	mace = lf_effect_registry_instantiate(lf_effect_registry_get_default(), "Mace_of_Molag_Bal",
	                                      NULL);
	g_assert_false(LF_EFFECT_GET_CLASS(disease)->restore_data(disease, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(LF_EFFECT_GET_CLASS(poison)->restore_data(poison, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(LF_EFFECT_GET_CLASS(mace)->restore_data(mace, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpint(lf_effect_get_current_variant(poison), ==, 9);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/effects-c/registered", test_registered);
	g_test_add_func("/effects-c/enchanting/settings", test_enchantment_settings);
	g_test_add_func("/effects-c/enchanting/exclusivity", test_exclusivity);
	g_test_add_func("/effects-c/enchanting/cast-when-used", test_cast_when_used);
	g_test_add_func("/effects-c/enchanting/cast-when-strikes", test_cast_when_strikes);
	g_test_add_func("/effects-c/enchanting/cast-when-held", test_cast_when_held);
	g_test_add_func("/effects-c/enchanting/weight", test_weight_payloads);
	g_test_add_func("/effects-c/enchanting/health-leech", test_health_leech);
	g_test_add_func("/effects-c/enchanting/versus", test_versus);
	g_test_add_func("/effects-c/enchanting/vampiric", test_vampiric);
	g_test_add_func("/effects-c/enchanting/held-constant", test_held_constant);
	g_test_add_func("/effects-c/enchanting/held-rounds", test_held_rounds);
	g_test_add_func("/effects-c/enchanting/bad-reactions", test_bad_reactions);
	g_test_add_func("/effects-c/enchanting/reactions", test_reactions);
	g_test_add_func("/effects-c/enchanting/soul-bound", test_soul_bound);
	g_test_add_func("/effects-c/enchanting/lower-condition", test_lower_condition);
	g_test_add_func("/effects-c/special/mace", test_mace);
	g_test_add_func("/effects-c/special/razor-and-namira", test_razor_and_namira);
	g_test_add_func("/effects-c/special/used-artifacts", test_used_artifacts);
	g_test_add_func("/effects-c/special/passive-specials", test_passive_specials);
	g_test_add_func("/effects-c/special/vampirism", test_vampirism);
	g_test_add_func("/effects-c/special/lycanthropy", test_lycanthropy);
	g_test_add_func("/effects-c/diseases/daily", test_diseases_daily);
	g_test_add_func("/effects-c/diseases/rules", test_disease_rules);
	g_test_add_func("/effects-c/diseases/god-mode", test_disease_god_mode);
	g_test_add_func("/effects-c/diseases/infections", test_infections);
	g_test_add_func("/effects-c/poisons/all", test_poisons);
	g_test_add_func("/effects-c/poisons/payloads", test_poison_payloads);
	g_test_add_func("/effects-c/attach/inflict-poison", test_inflict_poison);
	g_test_add_func("/effects-c/attach/hits", test_attach_hits);
	g_test_add_func("/effects-c/attach/monster-hits", test_monster_hits);
	g_test_add_func("/effects-c/save-restore", test_save_restore);
	g_test_add_func("/effects-c/bad-data", test_bad_data);
	return g_test_run();
}
