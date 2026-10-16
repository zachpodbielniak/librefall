/*
 * lf-effects-enchanting.c - the Enchanting effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2c (m5-effects-c).  Ports of Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Enchanting (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): AbsorbsSpells,
 * BadReactionsFrom, BadRepWith, CastWhenHeld, CastWhenStrikes,
 * CastWhenUsed, EnhancesSkill, ExtraSpellPts, ExtraWeight, FeatherWeight,
 * GoodRepWith, HealthLeech, ImprovesTalents, IncreasedWeightAllowance,
 * ItemDeteriorates, LowDamageVs, PotentVs, RegensHealth, RepairsObjects,
 * SoulBound, StrengthensArmor, UserTakesDamage, VampiricEffect,
 * WeakensArmor.
 *
 * Each effect is offered at the item maker (lf_effect_get_enchantment_
 * settings(): the classic parameters, DFU's short English labels and the
 * costs of enchantment-effects.yaml), runs in an item's held bundle while
 * the item is equipped (constant effects and magic rounds; the enchantment
 * parameter is the effect's lf_effect_get_enchantment_param()), and
 * answers lf_enchant_do_payloads() (U5.5) through its payload callback
 * for the moments it declares in its payload flags: enchanted, used,
 * equipped, strikes, breaks, magic round, reroll.  Payloads run on the
 * registry's templates as in DFU: they work on the entities and item they
 * are handed, never on the template's own state.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-c-private.h"
#include "items/lf-items-private.h"

#include <string.h>

/* rounds between the slow item effects (DFU *PerRounds constants) */
#define PER_ROUNDS (4u)

/* ------------------------------------------------------------------ */
/* shared parts                                                         */

/* DFU SetProperties of an enchantment: item maker only, no icon */
static void
enchant_props(
	LfEffect    *effect,
	const gchar *key,
	const gchar *group,
	guint        item_maker_flags,
	guint        payload_flags
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props, key);
	lf_effect_properties_set_names(props, group, NULL);
	props->show_spell_icon = FALSE;
	props->allowed_stations = LF_MAGIC_STATION_ITEM_MAKER;
	props->item_maker_flags = item_maker_flags;
	props->payload_flags = payload_flags;
}

/* the classic parameter of a live effect, -1 without one */
static gint
live_param(LfEffect *effect)
{
	const LfEnchantmentParam *param;

	param = lf_effect_get_enchantment_param(effect);
	return param != NULL ? param->classic_param : LF_ENCHANTMENT_PARAM_NONE;
}

/* a payload's classic parameter, -1 without one */
static gint
payload_param(const LfEnchantmentParam *param)
{
	return param != NULL ? param->classic_param : LF_ENCHANTMENT_PARAM_NONE;
}

/* a payload's parameter names a custom bundle (mods; not offered yet) */
static gboolean
payload_is_custom(const LfEnchantmentParam *param)
{
	return param != NULL && param->custom_param != NULL && param->custom_param[0] != '\0';
}

/* an empty settings array */
static GPtrArray *
settings_array(void)
{
	return g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
}

/* the table node of @key's costs ("<key>/<what>") */
static GArray *
cost_row(
	const gchar *key,
	const gchar *what
){
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("%s/%s", key, what);
	return lf_effects_c_table_ints("enchantment-effects", path);
}

gint
lf_effects_c_enchantment_cost(
	const gchar *key,
	gint         param
){
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) spells = NULL;
	g_autoptr(GArray) row = NULL;
	gint64 skill_cost;
	gsize i;

	g_return_val_if_fail(key != NULL, 0);

	/* effects without a parameter */
	path = g_strdup_printf("%s/cost", key);
	if (param < 0)
		return lf_effects_c_table_int("enchantment-effects", path, 0);

	/* every skill costs the same */
	g_free(path);
	path = g_strdup_printf("%s/skill-cost", key);
	if (lf_tables_lookup_int(lf_tables_get_default(), "enchantment-effects", path, &skill_cost))
		return (gint)skill_cost;

	/* the cast-when spells: [id, cost] pairs */
	g_free(path);
	path = g_strdup_printf("%s/spells", key);
	spells = lf_tables_lookup(lf_tables_get_default(), "enchantment-effects", path);
	if (spells != NULL && g_variant_is_of_type(spells, G_VARIANT_TYPE("av"))) {
		for (i = 0; i < g_variant_n_children(spells); i++) {
			g_autofree gchar *pair_path = NULL;
			gint id;

			pair_path = g_strdup_printf("%s/spells/%" G_GSIZE_FORMAT "/0", key, i);
			id = lf_effects_c_table_int("enchantment-effects", pair_path, -1);
			if (id == param) {
				g_free(pair_path);
				pair_path = g_strdup_printf("%s/spells/%" G_GSIZE_FORMAT "/1", key, i);
				return lf_effects_c_table_int("enchantment-effects", pair_path, 0);
			}
		}
		return 0;
	}

	/* one cost per parameter, or per trapped soul */
	row = cost_row(key, "params");
	if (row->len == 0) {
		g_array_unref(row);
		row = cost_row(key, "souls");
	}
	if ((guint)param < row->len)
		return g_array_index(row, gint, param);
	return 0;
}

LfEnchantmentSettings *
lf_effects_c_make_enchantment(
	const gchar       *key,
	LfEnchantmentType  classic_type,
	gint               classic_param,
	const gchar       *primary,
	const gchar       *secondary
){
	LfEnchantmentSettings *settings;

	settings = lf_enchantment_settings_new(key, classic_type, classic_param);
	settings->primary_display_name = g_strdup(primary);
	settings->secondary_display_name = g_strdup(secondary);
	settings->enchant_cost = lf_effects_c_enchantment_cost(key, classic_param);
	return settings;
}

/* the settings of an effect offering one enchantment without parameter */
static GPtrArray *
single_settings(
	LfEffect          *effect,
	LfEnchantmentType  type
){
	GPtrArray *settings;

	settings = settings_array();
	g_ptr_array_add(settings, lf_effects_c_make_enchantment(lf_effect_get_key(effect), type,
	                                                        LF_ENCHANTMENT_PARAM_NONE,
	                                                        lf_effect_get_properties(effect)->group_name,
	                                                        NULL));
	return settings;
}

/* the settings of an effect with labelled classic parameters 0 .. n-1 */
static GPtrArray *
labelled_settings(
	LfEffect           *effect,
	LfEnchantmentType   type,
	const gchar *const *labels,
	guint               n_labels
){
	GPtrArray *settings;
	guint i;

	settings = settings_array();
	for (i = 0; i < n_labels; i++)
		g_ptr_array_add(settings,
		                lf_effects_c_make_enchantment(lf_effect_get_key(effect), type, (gint)i,
		                                              lf_effect_get_properties(effect)->group_name,
		                                              labels[i]));
	return settings;
}

/* the registry the item maker's spells come from: the session's, else the default */
static LfEffectRegistry *
offer_registry(void)
{
	LfSession *session;
	LfMagic *magic;

	session = lf_effects_c_get_session(NULL);
	magic = session != NULL ? lf_session_get_magic(session) : NULL;
	return magic != NULL ? lf_magic_get_registry(magic) : lf_effect_registry_get_default();
}

/*
 * spell_settings:
 * The cast-when enchantments: every [spell id, cost] of the table whose
 * spell the user's SPELLS.STD has, named after it.  Without SPELLS.STD
 * nothing is offered (DFU throws).
 */
static GPtrArray *
spell_settings(
	LfEffect          *effect,
	LfEnchantmentType  type
){
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) spells = NULL;
	LfEffectRegistry *registry;
	GPtrArray *settings;
	const gchar *key;
	gsize i;

	settings = settings_array();
	key = lf_effect_get_key(effect);
	registry = offer_registry();
	path = g_strdup_printf("%s/spells", key);
	spells = lf_tables_lookup(lf_tables_get_default(), "enchantment-effects", path);
	if (spells == NULL || !g_variant_is_of_type(spells, G_VARIANT_TYPE("av")))
		return settings;
	for (i = 0; i < g_variant_n_children(spells); i++) {
		g_autofree gchar *id_path = NULL;
		const LfSpellRecord *record;
		gint id;

		id_path = g_strdup_printf("%s/spells/%" G_GSIZE_FORMAT "/0", key, i);
		id = lf_effects_c_table_int("enchantment-effects", id_path, -1);
		record = lf_effect_registry_get_classic_spell(registry, id);
		if (record == NULL)
			continue;
		g_ptr_array_add(settings,
		                lf_effects_c_make_enchantment(key, type, id,
		                                              lf_effect_get_properties(effect)->group_name,
		                                              record->name));
	}
	return settings;
}

/* @settings holds an enchantment of @key (any parameter) */
static gboolean
has_key(
	GPtrArray   *settings,
	const gchar *key
){
	guint i;

	for (i = 0; i < settings->len; i++) {
		if (g_strcmp0(((const LfEnchantmentSettings *)g_ptr_array_index(settings, i))->effect_key,
		              key) == 0)
			return TRUE;
	}
	return FALSE;
}

/* @settings holds @key with classic parameter @param */
static gboolean
has_key_param(
	GPtrArray   *settings,
	const gchar *key,
	gint         param
){
	guint i;

	for (i = 0; i < settings->len; i++) {
		const LfEnchantmentSettings *s;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(settings, i);
		if (g_strcmp0(s->effect_key, key) == 0 && s->classic_param == param)
			return TRUE;
	}
	return FALSE;
}

/* the item of a live effect's held bundle, NULL for none */
static LfItem *
held_item(LfEffect *effect)
{
	LfLiveBundle *bundle;

	bundle = lf_effect_get_bundle(effect);
	return bundle != NULL ? lf_live_bundle_get_from_equipped_item(bundle) : NULL;
}

/* the slow item effects tick once every PER_ROUNDS magic rounds */
static gboolean
slow_round(LfEffect *effect)
{
	return lf_effects_c_magic_rounds(lf_effect_get_manager(effect)) % PER_ROUNDS == 0;
}

/* DFU Set*Modifier: keep the strongest of the held items (lowest / highest) */
static void
keep_lowest_modifier(
	LfEffectManager  *manager,
	LfEffectModifier  modifier,
	gint              value
){
	gint current;

	current = lf_effect_manager_get_modifier(manager, modifier);
	if (value < current)
		lf_effect_manager_change_modifier(manager, modifier, value - current);
}

static void
keep_highest_modifier(
	LfEffectManager  *manager,
	LfEffectModifier  modifier,
	gint              value
){
	gint current;

	current = lf_effect_manager_get_modifier(manager, modifier);
	if (value > current)
		lf_effect_manager_change_modifier(manager, modifier, value - current);
}

/*
 * DEFINE_ENCHANTMENT_TYPE:
 * One final LfEffect subtype per DFU class; the class and instance
 * initialisers follow each definition.
 */
#define DEFINE_ENCHANTMENT_TYPE(TypeName, type_name, TYPE_NAME)          \
	G_DECLARE_FINAL_TYPE(TypeName, type_name, LF, TYPE_NAME, LfEffect)   \
	struct _##TypeName {                                                 \
		LfEffect parent_instance;                                        \
	};                                                                   \
	G_DEFINE_FINAL_TYPE(TypeName, type_name, LF_TYPE_EFFECT)

/* ------------------------------------------------------------------ */
/* Absorbs Spells (DFU AbsorbsSpells)                                   */

DEFINE_ENCHANTMENT_TYPE(LfAbsorbsSpellsEffect, lf_absorbs_spells_effect, ABSORBS_SPELLS_EFFECT)

static GPtrArray *
absorbs_spells_settings(LfEffect *effect)
{
	return single_settings(effect, LF_ENCHANTMENT_TYPE_ABSORBS_SPELLS);
}

/* held: the host absorbs destruction spells like the Spell Absorption effect */
static void
absorbs_spells_constant(LfEffect *effect)
{
	if (lf_effect_get_manager(effect) != NULL)
		lf_effect_manager_set_flag(lf_effect_get_manager(effect),
		                           LF_ENTITY_EFFECT_FLAGS_ABSORBING_SPELLS, TRUE);
}

static void
lf_absorbs_spells_effect_class_init(LfAbsorbsSpellsEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = absorbs_spells_settings;
	LF_EFFECT_CLASS(klass)->constant_effect = absorbs_spells_constant;
}

static void
lf_absorbs_spells_effect_init(LfAbsorbsSpellsEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_ABSORBS_SPELLS, "Absorbs spells",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Bad Reactions From (DFU BadReactionsFrom)                            */

#define BAD_REACTIONS_RANGE (8.0f)

static const gchar *const bad_reactions_labels[] = {
	"from humanoids", "from animals", "from Daedra"
};

#define LF_TYPE_BAD_REACTIONS_EFFECT (lf_bad_reactions_effect_get_type())
G_DECLARE_FINAL_TYPE(LfBadReactionsEffect, lf_bad_reactions_effect, LF, BAD_REACTIONS_EFFECT,
                     LfEffect)

struct _LfBadReactionsEffect {
	LfEffect parent_instance;

	gboolean affected;   /* the monitored enemies are near (this round) */
};

G_DEFINE_FINAL_TYPE(LfBadReactionsEffect, lf_bad_reactions_effect, LF_TYPE_EFFECT)

static GPtrArray *
bad_reactions_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_BAD_REACTIONS_FROM, bad_reactions_labels,
	                         G_N_ELEMENTS(bad_reactions_labels));
}

/* near them, the armour weakens and the aim worsens (5 points each) */
static void
bad_reactions_constant(LfEffect *effect)
{
	LfEffectManager *manager;

	manager = lf_effect_get_manager(effect);
	if (manager == NULL || !LF_BAD_REACTIONS_EFFECT(effect)->affected)
		return;
	keep_highest_modifier(manager, LF_EFFECT_MODIFIER_DECREASED_ARMOR, -5);
	lf_effect_manager_change_modifier(manager, LF_EFFECT_MODIFIER_CHANCE_TO_HIT, -5);
}

/* every round: are humanoids (0), animals (1) or daedra (2) within 8 m? */
static void
bad_reactions_magic_round(LfEffect *effect)
{
	static const guint filters[] = {
		LF_EFFECTS_C_NEARBY_HUMANOID, LF_EFFECTS_C_NEARBY_ANIMAL, LF_EFFECTS_C_NEARBY_DAEDRA
	};
	g_autoptr(GPtrArray) nearby = NULL;
	LfBadReactionsEffect *self;
	gint param;

	LF_EFFECT_CLASS(lf_bad_reactions_effect_parent_class)->magic_round(effect);
	self = LF_BAD_REACTIONS_EFFECT(effect);
	self->affected = FALSE;
	param = live_param(effect);
	if (param < 0 || param >= (gint)G_N_ELEMENTS(filters))
		return;
	nearby = lf_effects_c_nearby(lf_effect_get_manager(effect), BAD_REACTIONS_RANGE,
	                             filters[param]);
	self->affected = nearby->len > 0;
}

static void
lf_bad_reactions_effect_class_init(LfBadReactionsEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = bad_reactions_settings;
	LF_EFFECT_CLASS(klass)->constant_effect = bad_reactions_constant;
	LF_EFFECT_CLASS(klass)->magic_round = bad_reactions_magic_round;
}

static void
lf_bad_reactions_effect_init(LfBadReactionsEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_BAD_REACTIONS_FROM, "Bad reactions from",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Good / Bad Rep With (DFU GoodRepWith, BadRepWith)                    */

#define REP_ALL (5)

static const gchar *const rep_labels[] = {
	"Commoners", "Merchants", "Scholars", "Nobility", "Underworld", "All"
};

/*
 * rep_exclusive:
 * DFU IsEnchantmentExclusiveTo: "All" excludes its own kind entirely, a
 * group excludes "All" of its kind, and each group the opposite
 * enchantment's same group.
 */
static gboolean
rep_exclusive(
	const gchar              *key,
	const gchar              *opposite,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	guint i;

	for (i = 0; i < settings->len; i++) {
		const LfEnchantmentSettings *s;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(settings, i);
		if (g_strcmp0(s->effect_key, key) == 0) {
			if (s->classic_param == REP_ALL)
				return TRUE;
			if (param != NULL && param->classic_param == REP_ALL)
				return TRUE;
		}
		if (g_strcmp0(s->effect_key, opposite) == 0 && param != NULL &&
		    s->classic_param == param->classic_param)
			return TRUE;
	}
	return FALSE;
}

/*
 * The reaction mods (+10 / -10 per round with the group, every group for
 * "All") are summed from the live effects by lf_effects_c_reaction_mod()
 * for the NPC reactions of M6; the magic round only keeps the effect
 * alive with its item.
 */
DEFINE_ENCHANTMENT_TYPE(LfGoodRepEffect, lf_good_rep_effect, GOOD_REP_EFFECT)

static GPtrArray *
good_rep_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_GOOD_REP_WITH, rep_labels,
	                         G_N_ELEMENTS(rep_labels));
}

static gboolean
good_rep_exclusive(
	LfEffect                 *effect,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)effect;
	return rep_exclusive(LF_EFFECT_KEY_GOOD_REP_WITH, LF_EFFECT_KEY_BAD_REP_WITH, settings, param);
}

static void
lf_good_rep_effect_class_init(LfGoodRepEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = good_rep_settings;
	LF_EFFECT_CLASS(klass)->is_enchantment_exclusive_to = good_rep_exclusive;
}

static void
lf_good_rep_effect_init(LfGoodRepEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_GOOD_REP_WITH, "Good rep with",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY, LF_PAYLOAD_FLAGS_HELD);
}

DEFINE_ENCHANTMENT_TYPE(LfBadRepEffect, lf_bad_rep_effect, BAD_REP_EFFECT)

static GPtrArray *
bad_rep_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_BAD_REP_WITH, rep_labels,
	                         G_N_ELEMENTS(rep_labels));
}

static gboolean
bad_rep_exclusive(
	LfEffect                 *effect,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)effect;
	return rep_exclusive(LF_EFFECT_KEY_BAD_REP_WITH, LF_EFFECT_KEY_GOOD_REP_WITH, settings, param);
}

static void
lf_bad_rep_effect_class_init(LfBadRepEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = bad_rep_settings;
	LF_EFFECT_CLASS(klass)->is_enchantment_exclusive_to = bad_rep_exclusive;
}

static void
lf_bad_rep_effect_init(LfBadRepEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_BAD_REP_WITH, "Bad rep with",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Cast When Held (DFU CastWhenHeld)                                    */

#define HELD_DEGRADE_RATE         (4u)
#define HELD_RESTING_DEGRADE_RATE (60u)

DEFINE_ENCHANTMENT_TYPE(LfCastWhenHeldEffect, lf_cast_when_held_effect, CAST_WHEN_HELD_EFFECT)

static GPtrArray *
cast_when_held_settings(LfEffect *effect)
{
	return spell_settings(effect, LF_ENCHANTMENT_TYPE_CAST_WHEN_HELD);
}

/* the user rests (items wear slower) */
static gboolean
is_resting(LfEffectManager *manager)
{
	LfSession *session;
	LfRest *rest;

	session = lf_effects_c_get_session(manager);
	rest = session != NULL ? lf_session_get_rest(session) : NULL;
	return rest != NULL && lf_rest_is_resting(rest);
}

/*
 * held_instantiate:
 * DFU InstantiateSpellBundle: the item's spell as a held bundle tied to
 * the item (recast on rerolls), saving throws bypassed; the cast sound
 * for the player; on the first equip the item loses the spell's casting
 * cost in condition; the reroll time is now.
 */
static void
held_instantiate(
	gint             spell_id,
	LfEntity        *source,
	LfItem          *item,
	gboolean         recast
){
	LfEffectManager *manager;
	LfLiveBundle *live;
	LfSession *session;

	manager = lf_entity_get_effects(source);
	live = lf_effects_c_assign_classic_spell(manager, spell_id, LF_BUNDLE_TYPE_HELD_MAGIC_ITEM,
	                                         source, item, NULL, LF_BUNDLE_RUNTIME_ITEM_RECAST,
	                                         LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
	if (live != NULL) {
		session = lf_effects_c_get_session(manager);
		if (lf_effect_manager_is_player(manager) && session != NULL)
			lf_session_play_sound(session,
			                      lf_magic_cast_sound(lf_live_bundle_get_element(live)), NULL,
			                      1.0f);
		if (!recast) {
			g_autoptr(LfEffectBundleSettings) settings = NULL;
			gint cost;

			settings = lf_effect_registry_classic_spell_settings(
				lf_effect_manager_get_registry(manager), spell_id, NULL);
			cost = 0;
			if (settings != NULL)
				lf_magic_total_costs(lf_effect_manager_get_registry(manager), settings, NULL,
				                     NULL, &cost);
			lf_effects_c_lower_condition(item, cost, source);
		}
	}
	lf_item_set_time_effects_rerolled(item, lf_effects_c_classic_minute(manager));
}

static gboolean
cast_when_held_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	LfEffectManager *manager;
	guint rate;

	(void)effect;
	(void)target;
	(void)source_damage;
	(void)result;
	if ((context != LF_PAYLOAD_FLAGS_EQUIPPED && context != LF_PAYLOAD_FLAGS_MAGIC_ROUND &&
	     context != LF_PAYLOAD_FLAGS_REROLL_EFFECT) ||
	    param == NULL || source == NULL || item == NULL || payload_is_custom(param))
		return FALSE;
	manager = lf_entity_get_effects(source);
	switch (context) {
	case LF_PAYLOAD_FLAGS_EQUIPPED:
		held_instantiate(param->classic_param, source, item, FALSE);
		return TRUE;
	case LF_PAYLOAD_FLAGS_REROLL_EFFECT:
		/* the manager removed the previous instance before the callback */
		held_instantiate(param->classic_param, source, item, TRUE);
		return TRUE;
	case LF_PAYLOAD_FLAGS_MAGIC_ROUND:
		/* a point of condition every 4 rounds, every 60 while resting */
		rate = is_resting(manager) ? HELD_RESTING_DEGRADE_RATE : HELD_DEGRADE_RATE;
		if (lf_effects_c_magic_rounds(manager) % rate == 0)
			lf_effects_c_lower_condition(item, 1, source);
		return TRUE;
	default:
		return FALSE;
	}
}

static void
lf_cast_when_held_effect_class_init(LfCastWhenHeldEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = cast_when_held_settings;
	LF_EFFECT_CLASS(klass)->enchantment_payload = cast_when_held_payload;
}

static void
lf_cast_when_held_effect_init(LfCastWhenHeldEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_CAST_WHEN_HELD, "Cast when held:",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY | LF_ITEM_MAKER_FLAGS_ALPHA_SORT_SECONDARY,
	              LF_PAYLOAD_FLAGS_EQUIPPED | LF_PAYLOAD_FLAGS_MAGIC_ROUND |
	              LF_PAYLOAD_FLAGS_REROLL_EFFECT);
}

/* ------------------------------------------------------------------ */
/* Cast When Strikes (DFU CastWhenStrikes)                              */

#define STRIKES_DURABILITY_LOSS (10)

DEFINE_ENCHANTMENT_TYPE(LfCastWhenStrikesEffect, lf_cast_when_strikes_effect,
                        CAST_WHEN_STRIKES_EFFECT)

static GPtrArray *
cast_when_strikes_settings(LfEffect *effect)
{
	return spell_settings(effect, LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES);
}

/* a hit casts the spell on the victim; the weapon loses 10 condition */
static gboolean
cast_when_strikes_payload(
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
	(void)item;
	if (context != LF_PAYLOAD_FLAGS_STRIKES || target == NULL || param == NULL ||
	    source_damage == 0)
		return FALSE;
	if (!payload_is_custom(param))
		lf_effects_c_assign_classic_spell(lf_entity_get_effects(target), param->classic_param,
		                                  LF_BUNDLE_TYPE_SPELL, source, NULL, NULL, 0,
		                                  LF_ASSIGN_FLAGS_SHOW_NON_PLAYER_FAILURES);
	result->durability_loss = STRIKES_DURABILITY_LOSS;
	return TRUE;
}

static void
lf_cast_when_strikes_effect_class_init(LfCastWhenStrikesEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = cast_when_strikes_settings;
	LF_EFFECT_CLASS(klass)->enchantment_payload = cast_when_strikes_payload;
}

static void
lf_cast_when_strikes_effect_init(LfCastWhenStrikesEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_CAST_WHEN_STRIKES, "Cast when strikes:",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY | LF_ITEM_MAKER_FLAGS_ALPHA_SORT_SECONDARY |
	              LF_ITEM_MAKER_FLAGS_WEAPON_ONLY,
	              LF_PAYLOAD_FLAGS_STRIKES);
}

/* ------------------------------------------------------------------ */
/* Cast When Used (DFU CastWhenUsed)                                    */

#define USED_DURABILITY_LOSS (10)

DEFINE_ENCHANTMENT_TYPE(LfCastWhenUsedEffect, lf_cast_when_used_effect, CAST_WHEN_USED_EFFECT)

static GPtrArray *
cast_when_used_settings(LfEffect *effect)
{
	return spell_settings(effect, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED);
}

/*
 * used: a broken item does nothing but still reports its loss (the
 * "item has broken" message); a caster-only spell lands on the user at
 * once (no saving throws or chance), any other becomes the ready spell
 * for free.  The item loses 10 condition.
 */
static gboolean
cast_when_used_payload(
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
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;

	(void)effect;
	(void)target;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_USED || source == NULL || param == NULL)
		return FALSE;
	result->durability_loss = USED_DURABILITY_LOSS;
	if (item != NULL && lf_item_get_condition(item) <= 0)
		return TRUE;
	if (payload_is_custom(param))
		return TRUE;

	manager = lf_entity_get_effects(source);
	settings = lf_effect_registry_classic_spell_settings(lf_effect_manager_get_registry(manager),
	                                                     param->classic_param, &error);
	if (settings == NULL) {
		g_debug("magic: cast when used %d: %s", param->classic_param, error->message);
		return TRUE;
	}
	if (settings->target == LF_EFFECT_TARGET_CASTER) {
		g_autoptr(LfEffectBundle) bundle = NULL;

		bundle = lf_effect_bundle_new(settings, source);
		lf_effect_bundle_set_cast_by_item(bundle, item);
		lf_effect_manager_assign_bundle(manager, bundle,
		                                LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS |
		                                LF_ASSIGN_FLAGS_BYPASS_CHANCE);
	} else if (!lf_effect_manager_set_ready_spell(manager, settings, TRUE, &error)) {
		g_debug("magic: cast when used %d: %s", param->classic_param, error->message);
	}
	return TRUE;
}

static void
lf_cast_when_used_effect_class_init(LfCastWhenUsedEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = cast_when_used_settings;
	LF_EFFECT_CLASS(klass)->enchantment_payload = cast_when_used_payload;
}

static void
lf_cast_when_used_effect_init(LfCastWhenUsedEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_CAST_WHEN_USED, "Cast when used:",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY | LF_ITEM_MAKER_FLAGS_ALPHA_SORT_SECONDARY,
	              LF_PAYLOAD_FLAGS_USED);
}

/* ------------------------------------------------------------------ */
/* Enhances Skill (DFU EnhancesSkill)                                   */

#define ENHANCES_SKILL_AMOUNT (15)

DEFINE_ENCHANTMENT_TYPE(LfEnhancesSkillEffect, lf_enhances_skill_effect, ENHANCES_SKILL_EFFECT)

/* "long-blade" -> "Long Blade" (the skill's enum nick as a label) */
static gchar *
skill_label(LfSkill skill)
{
	const gchar *nick;
	gchar *label;
	gsize i;

	nick = lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill);
	label = g_strdup(nick != NULL ? nick : "");
	for (i = 0; label[i] != '\0'; i++) {
		if (label[i] == '-')
			label[i] = ' ';
		if (i == 0 || label[i - 1] == ' ')
			label[i] = g_ascii_toupper(label[i]);
	}
	return label;
}

/* every skill, alike in cost */
static GPtrArray *
enhances_skill_settings(LfEffect *effect)
{
	GPtrArray *settings;
	guint i;

	settings = settings_array();
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		g_autofree gchar *label = NULL;

		label = skill_label((LfSkill)i);
		g_ptr_array_add(settings,
		                lf_effects_c_make_enchantment(lf_effect_get_key(effect),
		                                              LF_ENCHANTMENT_TYPE_ENHANCES_SKILL, (gint)i,
		                                              lf_effect_get_properties(effect)->group_name,
		                                              label));
	}
	return settings;
}

/* start: +15 to the parameter's skill */
static void
enhances_skill_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	gint param;

	LF_EFFECT_CLASS(lf_enhances_skill_effect_parent_class)->start(effect, manager, caster);
	param = live_param(effect);
	if (param >= 0 && param < LF_SKILL_COUNT)
		lf_effect_set_skill_mod(effect, (LfSkill)param, ENHANCES_SKILL_AMOUNT);
}

static void
lf_enhances_skill_effect_class_init(LfEnhancesSkillEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = enhances_skill_settings;
	LF_EFFECT_CLASS(klass)->start = enhances_skill_start;
}

static void
lf_enhances_skill_effect_init(LfEnhancesSkillEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_ENHANCES_SKILL, "Enhances skill",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY | LF_ITEM_MAKER_FLAGS_ALPHA_SORT_SECONDARY,
	              LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Extra Spell Points (DFU ExtraSpellPts)                               */

#define EXTRA_SPELL_POINTS (75)
#define EXTRA_SPELL_RADIUS (18.0f)

static const gchar *const extra_spell_labels[] = {
	"during Winter", "during Spring", "during Summer", "during Fall",
	"during Full Moon", "during Half Moon", "during New Moon",
	"near undead", "near Daedra", "near humanoids", "near animals"
};

DEFINE_ENCHANTMENT_TYPE(LfExtraSpellPtsEffect, lf_extra_spell_pts_effect, EXTRA_SPELL_PTS_EFFECT)

static GPtrArray *
extra_spell_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_EXTRA_SPELL_PTS, extra_spell_labels,
	                         G_N_ELEMENTS(extra_spell_labels));
}

/* the parameter's condition holds: a season (0-3), a moon (4-6), company (7-10) */
static gboolean
extra_spell_applies(
	LfEffectManager *manager,
	gint             param
){
	static const LfWorldSeason seasons[] = {
		LF_WORLD_SEASON_WINTER, LF_WORLD_SEASON_SPRING, LF_WORLD_SEASON_SUMMER,
		LF_WORLD_SEASON_FALL
	};
	static const guint filters[] = {
		LF_EFFECTS_C_NEARBY_UNDEAD, LF_EFFECTS_C_NEARBY_DAEDRA, LF_EFFECTS_C_NEARBY_HUMANOID,
		LF_EFFECTS_C_NEARBY_ANIMAL
	};
	g_autoptr(GPtrArray) nearby = NULL;
	LfSession *session;
	LfWorldTime *clock;

	if (param < 4) {
		session = lf_effects_c_get_session(manager);
		clock = session != NULL ? lf_session_get_world_time(session) : NULL;
		return param >= 0 && clock != NULL && lf_world_time_get_season(clock) == seasons[param];
	}
	if (param == 4)
		return lf_effects_c_moon_phase(manager, LF_LUNAR_PHASE_FULL);
	if (param == 5)
		return lf_effects_c_moon_phase(manager, LF_LUNAR_PHASE_HALF_WAX);
	if (param == 6)
		return lf_effects_c_moon_phase(manager, LF_LUNAR_PHASE_NEW);
	if (param > 10)
		return FALSE;
	nearby = lf_effects_c_nearby(manager, EXTRA_SPELL_RADIUS, filters[param - 7]);
	return nearby->len > 0;
}

/* +75 spell points while the parameter's condition holds */
static void
extra_spell_constant(LfEffect *effect)
{
	LfEffectManager *manager;
	gint param;

	manager = lf_effect_get_manager(effect);
	param = live_param(effect);
	if (manager == NULL || param < 0)
		return;
	if (extra_spell_applies(manager, param))
		lf_effect_manager_change_modifier(manager, LF_EFFECT_MODIFIER_MAX_MAGICKA,
		                                  EXTRA_SPELL_POINTS);
}

static void
lf_extra_spell_pts_effect_class_init(LfExtraSpellPtsEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = extra_spell_settings;
	LF_EFFECT_CLASS(klass)->constant_effect = extra_spell_constant;
}

static void
lf_extra_spell_pts_effect_init(LfExtraSpellPtsEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_EXTRA_SPELL_PTS, "Extra spell pts",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Extra Weight and Feather Weight (DFU ExtraWeight, FeatherWeight)     */

DEFINE_ENCHANTMENT_TYPE(LfExtraWeightEffect, lf_extra_weight_effect, EXTRA_WEIGHT_EFFECT)

static GPtrArray *
extra_weight_settings(LfEffect *effect)
{
	return single_settings(effect, LF_ENCHANTMENT_TYPE_EXTRA_WEIGHT);
}

/* enchanted: the item weighs four times as much */
static gboolean
extra_weight_payload(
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
	lf_item_set_unit_weight(item, lf_item_get_unit_weight(item) * 4.0);
	return TRUE;
}

static gboolean
extra_weight_exclusive(
	LfEffect                 *effect,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)effect;
	(void)param;
	return has_key(settings, LF_EFFECT_KEY_FEATHER_WEIGHT);
}

static void
lf_extra_weight_effect_class_init(LfExtraWeightEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = extra_weight_settings;
	LF_EFFECT_CLASS(klass)->enchantment_payload = extra_weight_payload;
	LF_EFFECT_CLASS(klass)->is_enchantment_exclusive_to = extra_weight_exclusive;
}

static void
lf_extra_weight_effect_init(LfExtraWeightEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_EXTRA_WEIGHT, "Extra weight",
	              LF_ITEM_MAKER_FLAGS_NONE, LF_PAYLOAD_FLAGS_ENCHANTED);
}

DEFINE_ENCHANTMENT_TYPE(LfFeatherWeightEffect, lf_feather_weight_effect, FEATHER_WEIGHT_EFFECT)

static GPtrArray *
feather_weight_settings(LfEffect *effect)
{
	return single_settings(effect, LF_ENCHANTMENT_TYPE_FEATHER_WEIGHT);
}

/* enchanted: the item weighs a quarter kilogram */
static gboolean
feather_weight_payload(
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
	lf_item_set_unit_weight(item, 0.25);
	return TRUE;
}

static gboolean
feather_weight_exclusive(
	LfEffect                 *effect,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)effect;
	(void)param;
	return has_key(settings, LF_EFFECT_KEY_EXTRA_WEIGHT);
}

static void
lf_feather_weight_effect_class_init(LfFeatherWeightEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = feather_weight_settings;
	LF_EFFECT_CLASS(klass)->enchantment_payload = feather_weight_payload;
	LF_EFFECT_CLASS(klass)->is_enchantment_exclusive_to = feather_weight_exclusive;
}

static void
lf_feather_weight_effect_init(LfFeatherWeightEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_FEATHER_WEIGHT, "Feather Weight",
	              LF_ITEM_MAKER_FLAGS_NONE, LF_PAYLOAD_FLAGS_ENCHANTED);
}

/* ------------------------------------------------------------------ */
/* Health Leech (DFU HealthLeech)                                       */

#define LEECH_WHENEVER_USED   (0)
#define LEECH_UNLESS_DAILY    (1)
#define LEECH_UNLESS_WEEKLY   (2)
#define LEECH_CAST_AMOUNT     (16)
#define LEECH_WEAPON_AMOUNT   (8)
#define LEECH_TIME_AMOUNT     (1)

static const gchar *const health_leech_labels[] = {
	"whenever used", "unless used daily", "unless used weekly"
};

DEFINE_ENCHANTMENT_TYPE(LfHealthLeechEffect, lf_health_leech_effect, HEALTH_LEECH_EFFECT)

static GPtrArray *
health_leech_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_HEALTH_LEECH, health_leech_labels,
	                         G_N_ELEMENTS(health_leech_labels));
}

/*
 * strikes, uses and the enchanting remember the minute (the item keeps
 * it); "whenever used" bites 8 health per strike and 16 per use.
 */
static gboolean
health_leech_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	gboolean acted;

	(void)effect;
	(void)target;
	(void)source_damage;
	(void)result;
	acted = FALSE;
	if (item != NULL && (context == LF_PAYLOAD_FLAGS_STRIKES || context == LF_PAYLOAD_FLAGS_USED ||
	                     context == LF_PAYLOAD_FLAGS_ENCHANTED)) {
		lf_item_set_time_health_leech(item, lf_effects_c_classic_minute(
			source != NULL ? lf_entity_get_effects(source) : NULL));
		acted = TRUE;
	}
	if (param == NULL || source == NULL || param->classic_param != LEECH_WHENEVER_USED)
		return acted;
	if (context == LF_PAYLOAD_FLAGS_STRIKES) {
		lf_entity_damage(source, LEECH_WEAPON_AMOUNT, LF_DAMAGE_SOURCE_SPELL, NULL);
		acted = TRUE;
	} else if (context == LF_PAYLOAD_FLAGS_USED) {
		lf_entity_damage(source, LEECH_CAST_AMOUNT, LF_DAMAGE_SOURCE_SPELL, NULL);
		acted = TRUE;
	}
	return acted;
}

/* held: unused for a day (or week), a point of health every 4 rounds */
static void
health_leech_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;
	LfItem *item;
	guint32 unused;
	gboolean active;
	gint param;

	LF_EFFECT_CLASS(lf_health_leech_effect_parent_class)->magic_round(effect);
	item = held_item(effect);
	manager = lf_effect_get_manager(effect);
	param = live_param(effect);
	if (item == NULL || manager == NULL || param < 0 || lf_effect_get_entity(effect) == NULL)
		return;
	unused = lf_effects_c_classic_minute(manager) - lf_item_get_time_health_leech(item);
	active = (param == LEECH_UNLESS_DAILY && unused > 1440u) ||
	         (param == LEECH_UNLESS_WEEKLY && unused > 1440u * 7u);
	if (active && slow_round(effect))
		lf_entity_damage(lf_effect_get_entity(effect), LEECH_TIME_AMOUNT, LF_DAMAGE_SOURCE_SPELL,
		                 NULL);
}

static void
lf_health_leech_effect_class_init(LfHealthLeechEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = health_leech_settings;
	LF_EFFECT_CLASS(klass)->enchantment_payload = health_leech_payload;
	LF_EFFECT_CLASS(klass)->magic_round = health_leech_magic_round;
}

static void
lf_health_leech_effect_init(LfHealthLeechEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_HEALTH_LEECH, "Health leech",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY,
	              LF_PAYLOAD_FLAGS_HELD | LF_PAYLOAD_FLAGS_USED | LF_PAYLOAD_FLAGS_STRIKES |
	              LF_PAYLOAD_FLAGS_ENCHANTED);
}

/* ------------------------------------------------------------------ */
/* Improves Talents (DFU ImprovesTalents)                               */

static const gchar *const talent_labels[] = { "hearing", "athleticism", "adrenaline rush" };

DEFINE_ENCHANTMENT_TYPE(LfImprovesTalentsEffect, lf_improves_talents_effect, IMPROVES_TALENTS_EFFECT)

static GPtrArray *
improves_talents_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_IMPROVES_TALENTS, talent_labels,
	                         G_N_ELEMENTS(talent_labels));
}

/* held by the player: the improved talent's flag */
static void
improves_talents_constant(LfEffect *effect)
{
	static const LfEntityEffectFlags flags[] = {
		LF_ENTITY_EFFECT_FLAGS_IMPROVED_ACUTE_HEARING,
		LF_ENTITY_EFFECT_FLAGS_IMPROVED_ATHLETICISM,
		LF_ENTITY_EFFECT_FLAGS_IMPROVED_ADRENALINE_RUSH
	};
	LfEffectManager *manager;
	gint param;

	manager = lf_effect_get_manager(effect);
	param = live_param(effect);
	if (manager == NULL || !lf_effect_manager_is_player(manager) || param < 0 ||
	    param >= (gint)G_N_ELEMENTS(flags))
		return;
	lf_effect_manager_set_flag(manager, flags[param], TRUE);
}

static void
lf_improves_talents_effect_class_init(LfImprovesTalentsEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = improves_talents_settings;
	LF_EFFECT_CLASS(klass)->constant_effect = improves_talents_constant;
}

static void
lf_improves_talents_effect_init(LfImprovesTalentsEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_IMPROVES_TALENTS, "Improves talents",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Increased Weight Allowance (DFU IncreasedWeightAllowance)            */

static const gchar *const weight_allowance_labels[] = { "25% additional", "50% additional" };

DEFINE_ENCHANTMENT_TYPE(LfWeightAllowanceEffect, lf_weight_allowance_effect,
                        WEIGHT_ALLOWANCE_EFFECT)

static GPtrArray *
weight_allowance_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_INCREASED_WEIGHT_ALLOWANCE,
	                         weight_allowance_labels, G_N_ELEMENTS(weight_allowance_labels));
}

/* held: the carrying capacity grows 25% or 50% (the best item counts) */
static void
weight_allowance_constant(LfEffect *effect)
{
	LfEffectManager *manager;
	gint param;

	manager = lf_effect_get_manager(effect);
	param = live_param(effect);
	if (manager == NULL || param < 0 || param > 1)
		return;
	keep_highest_modifier(manager, LF_EFFECT_MODIFIER_WEIGHT_ALLOWANCE, param == 0 ? 25 : 50);
}

static void
lf_weight_allowance_effect_class_init(LfWeightAllowanceEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = weight_allowance_settings;
	LF_EFFECT_CLASS(klass)->constant_effect = weight_allowance_constant;
}

static void
lf_weight_allowance_effect_init(LfWeightAllowanceEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_INCREASED_WEIGHT_ALLOWANCE,
	              "Increased Weight Allowance", LF_ITEM_MAKER_FLAGS_NONE, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Item Deteriorates and User Takes Damage                              */

#define CONDITION_ALL_THE_TIME (0)
#define CONDITION_IN_SUNLIGHT  (1)
#define CONDITION_IN_HOLY      (2)

static const gchar *const deteriorates_labels[] = {
	"all the time", "in sunlight", "in holy places"
};

DEFINE_ENCHANTMENT_TYPE(LfItemDeterioratesEffect, lf_item_deteriorates_effect,
                        ITEM_DETERIORATES_EFFECT)

static GPtrArray *
item_deteriorates_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, deteriorates_labels,
	                         G_N_ELEMENTS(deteriorates_labels));
}

/* held: a point of condition every 4 rounds (in sunlight / holy places) */
static void
item_deteriorates_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;
	LfItem *item;
	gint param;

	LF_EFFECT_CLASS(lf_item_deteriorates_effect_parent_class)->magic_round(effect);
	item = held_item(effect);
	manager = lf_effect_get_manager(effect);
	param = live_param(effect);
	if (item == NULL || manager == NULL || param < 0 || !slow_round(effect))
		return;
	if ((param == CONDITION_IN_SUNLIGHT && !lf_effects_c_in_sunlight(manager)) ||
	    (param == CONDITION_IN_HOLY && !lf_effects_c_in_holy_place(manager)))
		return;
	lf_effects_c_lower_condition(item, 1, lf_effect_get_entity(effect));
}

static void
lf_item_deteriorates_effect_class_init(LfItemDeterioratesEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = item_deteriorates_settings;
	LF_EFFECT_CLASS(klass)->magic_round = item_deteriorates_magic_round;
}

static void
lf_item_deteriorates_effect_init(LfItemDeterioratesEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_ITEM_DETERIORATES, "Item deteriorates",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY |
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_SECONDARY,
	              LF_PAYLOAD_FLAGS_HELD);
}

static const gchar *const user_damage_labels[] = { "in sunlight", "in holy places" };

DEFINE_ENCHANTMENT_TYPE(LfUserTakesDamageEffect, lf_user_takes_damage_effect,
                        USER_TAKES_DAMAGE_EFFECT)

static GPtrArray *
user_takes_damage_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_USER_TAKES_DAMAGE, user_damage_labels,
	                         G_N_ELEMENTS(user_damage_labels));
}

/* held: a point of health every 4 rounds in sunlight (0) or holy places (1) */
static void
user_takes_damage_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;
	LfEntity *host;
	gint param;

	LF_EFFECT_CLASS(lf_user_takes_damage_effect_parent_class)->magic_round(effect);
	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	param = live_param(effect);
	if (manager == NULL || host == NULL || !slow_round(effect))
		return;
	if ((param == 0 && lf_effects_c_in_sunlight(manager)) ||
	    (param == 1 && lf_effects_c_in_holy_place(manager)))
		lf_entity_damage(host, 1, LF_DAMAGE_SOURCE_SPELL, NULL);
}

static void
lf_user_takes_damage_effect_class_init(LfUserTakesDamageEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = user_takes_damage_settings;
	LF_EFFECT_CLASS(klass)->magic_round = user_takes_damage_magic_round;
}

static void
lf_user_takes_damage_effect_init(LfUserTakesDamageEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_USER_TAKES_DAMAGE, "User takes damage",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY |
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_SECONDARY,
	              LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Potent Vs and Low Damage Vs (DFU PotentVs, LowDamageVs)              */

static const gchar *const versus_labels[] = { "Undead", "Daedra", "Humanoid", "Animals" };

/* the victim belongs to the parameter's kind (undead, daedra, humans, animals) */
static gboolean
versus_matches(
	LfEntity *target,
	gint      param
){
	static const LfMobileAffinity affinities[] = {
		LF_MOBILE_AFFINITY_UNDEAD, LF_MOBILE_AFFINITY_DAEDRA, LF_MOBILE_AFFINITY_HUMAN,
		LF_MOBILE_AFFINITY_ANIMAL
	};

	if (target == NULL || !LF_IS_ENEMY(target) || param < 0 ||
	    param >= (gint)G_N_ELEMENTS(affinities))
		return FALSE;
	return lf_effects_c_affinity(target) == affinities[param];
}

DEFINE_ENCHANTMENT_TYPE(LfPotentVsEffect, lf_potent_vs_effect, POTENT_VS_EFFECT)

static GPtrArray *
potent_vs_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_POTENT_VS, versus_labels,
	                         G_N_ELEMENTS(versus_labels));
}

/* strikes on the kind: 5 more damage */
static gboolean
potent_vs_payload(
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
	(void)source;
	(void)item;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_STRIKES || !versus_matches(target, payload_param(param)))
		return FALSE;
	result->strikes_modulate_damage = 5;
	return TRUE;
}

static gboolean
potent_vs_exclusive(
	LfEffect                 *effect,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)effect;
	return param != NULL && has_key_param(settings, LF_EFFECT_KEY_LOW_DAMAGE_VS,
	                                      param->classic_param);
}

static void
lf_potent_vs_effect_class_init(LfPotentVsEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = potent_vs_settings;
	LF_EFFECT_CLASS(klass)->enchantment_payload = potent_vs_payload;
	LF_EFFECT_CLASS(klass)->is_enchantment_exclusive_to = potent_vs_exclusive;
}

static void
lf_potent_vs_effect_init(LfPotentVsEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_POTENT_VS, "Potent vs",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY | LF_ITEM_MAKER_FLAGS_WEAPON_ONLY,
	              LF_PAYLOAD_FLAGS_STRIKES);
}

DEFINE_ENCHANTMENT_TYPE(LfLowDamageVsEffect, lf_low_damage_vs_effect, LOW_DAMAGE_VS_EFFECT)

static GPtrArray *
low_damage_vs_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_LOW_DAMAGE_VS, versus_labels,
	                         G_N_ELEMENTS(versus_labels));
}

/* strikes on the kind: 5 less damage */
static gboolean
low_damage_vs_payload(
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
	(void)source;
	(void)item;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_STRIKES || !versus_matches(target, payload_param(param)))
		return FALSE;
	result->strikes_modulate_damage = -5;
	return TRUE;
}

static gboolean
low_damage_vs_exclusive(
	LfEffect                 *effect,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)effect;
	return param != NULL && has_key_param(settings, LF_EFFECT_KEY_POTENT_VS, param->classic_param);
}

static void
lf_low_damage_vs_effect_class_init(LfLowDamageVsEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = low_damage_vs_settings;
	LF_EFFECT_CLASS(klass)->enchantment_payload = low_damage_vs_payload;
	LF_EFFECT_CLASS(klass)->is_enchantment_exclusive_to = low_damage_vs_exclusive;
}

static void
lf_low_damage_vs_effect_init(LfLowDamageVsEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_LOW_DAMAGE_VS, "Low damage vs",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY | LF_ITEM_MAKER_FLAGS_WEAPON_ONLY,
	              LF_PAYLOAD_FLAGS_STRIKES);
}

/* ------------------------------------------------------------------ */
/* Regens Health (DFU RegensHealth)                                     */

static const gchar *const regens_labels[] = { "all the time", "in sunlight", "in darkness" };

DEFINE_ENCHANTMENT_TYPE(LfRegensHealthEffect, lf_regens_health_effect, REGENS_HEALTH_EFFECT)

static GPtrArray *
regens_health_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_REGENS_HEALTH, regens_labels,
	                         G_N_ELEMENTS(regens_labels));
}

/* held: a point of health every 4 rounds (always, in sunlight, in darkness) */
static void
regens_health_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;
	LfEntity *host;
	gboolean regenerate;
	gint param;

	LF_EFFECT_CLASS(lf_regens_health_effect_parent_class)->magic_round(effect);
	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	param = live_param(effect);
	if (manager == NULL || host == NULL || param < 0 || !slow_round(effect))
		return;
	regenerate = param == CONDITION_ALL_THE_TIME ||
	             (param == 1 && lf_effects_c_in_sunlight(manager)) ||
	             (param == 2 && !lf_effects_c_in_sunlight(manager));
	if (regenerate)
		lf_entity_set_health(host, lf_entity_get_health(host) + 1);
}

static void
lf_regens_health_effect_class_init(LfRegensHealthEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = regens_health_settings;
	LF_EFFECT_CLASS(klass)->magic_round = regens_health_magic_round;
}

static void
lf_regens_health_effect_init(LfRegensHealthEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_REGENS_HEALTH, "Regens health",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Repairs Objects (DFU RepairsObjects)                                 */

DEFINE_ENCHANTMENT_TYPE(LfRepairsObjectsEffect, lf_repairs_objects_effect, REPAIRS_OBJECTS_EFFECT)

static GPtrArray *
repairs_objects_settings(LfEffect *effect)
{
	return single_settings(effect, LF_ENCHANTMENT_TYPE_REPAIRS_OBJECTS);
}

/*
 * held by the player: every 4 rounds the first worn item of the
 * inventory gains a point of condition (magic items are never repaired,
 * DFU's AllowMagicRepairs default).
 */
static void
repairs_objects_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;
	LfItemCollection *items;
	guint i;

	LF_EFFECT_CLASS(lf_repairs_objects_effect_parent_class)->magic_round(effect);
	manager = lf_effect_get_manager(effect);
	if (manager == NULL || !lf_effect_manager_is_player(manager) || !slow_round(effect))
		return;
	items = lf_entity_get_items(lf_effect_manager_get_entity(manager));
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (item == NULL || lf_item_get_condition(item) >= lf_item_get_max_condition(item) ||
		    lf_item_is_enchanted(item))
			continue;
		lf_item_set_condition(item, lf_item_get_condition(item) + 1);
		return;
	}
}

static void
lf_repairs_objects_effect_class_init(LfRepairsObjectsEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = repairs_objects_settings;
	LF_EFFECT_CLASS(klass)->magic_round = repairs_objects_magic_round;
}

static void
lf_repairs_objects_effect_init(LfRepairsObjectsEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_REPAIRS_OBJECTS, "Repairs objects",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Soul Bound (DFU SoulBound)                                           */

DEFINE_ENCHANTMENT_TYPE(LfSoulBoundEffect, lf_soul_bound_effect, SOUL_BOUND_EFFECT)

/* the player's inventory (the item maker's customer) */
static LfItemCollection *
player_items(void)
{
	LfSession *session;
	LfPlayer *player;

	session = lf_effects_c_get_session(NULL);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
}

/* @item is Azura's Star (the special artifact enchantment 9) */
static gboolean
is_azuras_star(LfItem *item)
{
	guint i;

	for (i = 0; i < lf_item_get_enchantment_count(item); i++) {
		gint type;
		gint param;

		if (lf_item_get_enchantment(item, i, &type, &param) &&
		    type == LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT &&
		    param == LF_EFFECTS_C_ARTIFACT_AZURAS_STAR)
			return TRUE;
	}
	return FALSE;
}

/* the creature's name for the item maker: the user's data, else its id */
static gchar *
soul_label(gint mobile_id)
{
	LfSession *session;
	LfEnemyCatalog *catalog;
	const gchar *name;

	session = lf_effects_c_get_session(NULL);
	catalog = session != NULL ? lf_session_get_enemies(session) : NULL;
	name = catalog != NULL ? lf_enemy_catalog_get_name(catalog, mobile_id) : NULL;
	if (name != NULL)
		return g_strdup(name);
	return g_strdup_printf("%d", mobile_id);
}

/*
 * DFU EnumerateFilledTraps: one enchantment per kind of soul the player
 * holds in filled soul gems or in Azura's Star.
 */
static GPtrArray *
soul_bound_settings(LfEffect *effect)
{
	gboolean seen[LF_EFFECTS_C_SOUL_COUNT];
	LfItemCollection *items;
	GPtrArray *settings;
	guint i;

	settings = settings_array();
	items = player_items();
	if (items == NULL)
		return settings;
	memset(seen, 0, sizeof(seen));
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;
		gint soul;

		item = lf_item_collection_get_item(items, i);
		soul = item != NULL ? lf_item_get_trapped_soul(item) : -1;
		if (soul >= 0 && soul < LF_EFFECTS_C_SOUL_COUNT)
			seen[soul] = TRUE;
	}
	for (i = 0; i < LF_EFFECTS_C_SOUL_COUNT; i++) {
		g_autofree gchar *label = NULL;

		if (!seen[i])
			continue;
		label = soul_label((gint)i);
		g_ptr_array_add(settings,
		                lf_effects_c_make_enchantment(lf_effect_get_key(effect),
		                                              LF_ENCHANTMENT_TYPE_SOUL_BOUND, (gint)i,
		                                              lf_effect_get_properties(effect)->group_name,
		                                              label));
	}
	return settings;
}

/*
 * DFU RemoveFilledTrap: the enchanting consumes a soul gem holding the
 * soul, else empties Azura's Star.
 */
static void
remove_filled_trap(
	LfItemCollection *items,
	gint              soul
){
	guint i;

	if (items == NULL || soul < 0 || soul >= LF_EFFECTS_C_SOUL_COUNT)
		return;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (item != NULL && lf_item_get_trapped_soul(item) == soul && !is_azuras_star(item)) {
			lf_item_collection_remove(items, item);
			return;
		}
	}
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (item != NULL && lf_item_get_trapped_soul(item) == soul && is_azuras_star(item)) {
			lf_item_set_trapped_soul(item, -1);
			return;
		}
	}
}

/* DFU MobileForcedEnchantmentSets: soul -> forced enchantments */
typedef struct {
	const gchar       *key;
	LfEnchantmentType  type;
	gint               param;
} Forced;

typedef struct {
	gint   soul;
	Forced effects[5];
	guint  count;
} ForcedSet;

static const ForcedSet forced_sets[] = {
	/* Daedra Lord */
	{ 31, { { LF_EFFECT_KEY_POTENT_VS, LF_ENCHANTMENT_TYPE_POTENT_VS, 1 },
	        { LF_EFFECT_KEY_USER_TAKES_DAMAGE, LF_ENCHANTMENT_TYPE_USER_TAKES_DAMAGE, 1 },
	        { LF_EFFECT_KEY_EXTRA_WEIGHT, LF_ENCHANTMENT_TYPE_EXTRA_WEIGHT, -1 } }, 3 },
	/* Daedra Seducer */
	{ 29, { { LF_EFFECT_KEY_GOOD_REP_WITH, LF_ENCHANTMENT_TYPE_GOOD_REP_WITH, 5 },
	        { LF_EFFECT_KEY_ITEM_DETERIORATES, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, 1 },
	        { LF_EFFECT_KEY_USER_TAKES_DAMAGE, LF_ENCHANTMENT_TYPE_USER_TAKES_DAMAGE, 1 },
	        { LF_EFFECT_KEY_HEALTH_LEECH, LF_ENCHANTMENT_TYPE_HEALTH_LEECH, 2 },
	        { LF_EFFECT_KEY_BAD_REACTIONS_FROM, LF_ENCHANTMENT_TYPE_BAD_REACTIONS_FROM, 1 } }, 5 },
	/* Daedroth */
	{ 27, { { LF_EFFECT_KEY_LOW_DAMAGE_VS, LF_ENCHANTMENT_TYPE_LOW_DAMAGE_VS, 1 },
	        { LF_EFFECT_KEY_BAD_REACTIONS_FROM, LF_ENCHANTMENT_TYPE_BAD_REACTIONS_FROM, 2 },
	        { LF_EFFECT_KEY_ITEM_DETERIORATES, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, 2 } }, 3 },
	/* Fire Atronach: cast when used Resist Fire (12) */
	{ 35, { { LF_EFFECT_KEY_CAST_WHEN_USED, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, 12 } }, 1 },
	/* Fire Daedra */
	{ 26, { { LF_EFFECT_KEY_ENHANCES_SKILL, LF_ENCHANTMENT_TYPE_ENHANCES_SKILL, LF_SKILL_DAEDRIC },
	        { LF_EFFECT_KEY_CAST_WHEN_USED, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, 12 },
	        { LF_EFFECT_KEY_BAD_REACTIONS_FROM, LF_ENCHANTMENT_TYPE_BAD_REACTIONS_FROM, 1 } }, 3 },
	/* Frost Daedra: cast when used Resist Cold (11) */
	{ 25, { { LF_EFFECT_KEY_ENHANCES_SKILL, LF_ENCHANTMENT_TYPE_ENHANCES_SKILL, LF_SKILL_DAEDRIC },
	        { LF_EFFECT_KEY_CAST_WHEN_USED, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, 11 },
	        { LF_EFFECT_KEY_ITEM_DETERIORATES, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, 2 } }, 3 },
	/* Ghost */
	{ 18, { { LF_EFFECT_KEY_FEATHER_WEIGHT, LF_ENCHANTMENT_TYPE_FEATHER_WEIGHT, -1 },
	        { LF_EFFECT_KEY_ITEM_DETERIORATES, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, 2 },
	        { LF_EFFECT_KEY_LOW_DAMAGE_VS, LF_ENCHANTMENT_TYPE_LOW_DAMAGE_VS, 0 } }, 3 },
	/* Lich */
	{ 32, { { LF_EFFECT_KEY_ENHANCES_SKILL, LF_ENCHANTMENT_TYPE_ENHANCES_SKILL,
	          LF_SKILL_DESTRUCTION },
	        { LF_EFFECT_KEY_ITEM_DETERIORATES, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, 1 },
	        { LF_EFFECT_KEY_LOW_DAMAGE_VS, LF_ENCHANTMENT_TYPE_LOW_DAMAGE_VS, 0 } }, 3 },
	/* Wraith */
	{ 23, { { LF_EFFECT_KEY_REGENS_HEALTH, LF_ENCHANTMENT_TYPE_REGENS_HEALTH, 2 },
	        { LF_EFFECT_KEY_ITEM_DETERIORATES, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, 2 },
	        { LF_EFFECT_KEY_LOW_DAMAGE_VS, LF_ENCHANTMENT_TYPE_LOW_DAMAGE_VS, 0 } }, 3 }
};

/* DFU GetForcedEnchantments: what a soul brings into the item */
static GPtrArray *
soul_bound_forced(
	LfEffect                 *effect,
	const LfEnchantmentParam *param
){
	GPtrArray *settings;
	guint i;
	guint j;

	(void)effect;
	if (param == NULL)
		return NULL;
	for (i = 0; i < G_N_ELEMENTS(forced_sets); i++) {
		if (forced_sets[i].soul != param->classic_param)
			continue;
		settings = settings_array();
		for (j = 0; j < forced_sets[i].count; j++) {
			const Forced *forced;

			forced = &forced_sets[i].effects[j];
			g_ptr_array_add(settings,
			                lf_effects_c_make_enchantment(forced->key, forced->type, forced->param,
			                                              NULL, NULL));
		}
		return settings;
	}
	return NULL;
}

/*
 * enchanted: the soul gem goes; breaks: the soul escapes as a hostile
 * creature beside the user.
 */
static gboolean
soul_bound_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	g_autoptr(GError) error = NULL;
	LfSession *session;
	LfEntityManager *entities;
	LfItemCollection *items;
	gfloat feet[3];

	(void)effect;
	(void)target;
	(void)item;
	(void)source_damage;
	(void)result;
	if (param == NULL)
		return FALSE;
	if (context == LF_PAYLOAD_FLAGS_ENCHANTED) {
		items = source != NULL ? lf_entity_get_items(source) : player_items();
		remove_filled_trap(items, param->classic_param);
		return TRUE;
	}
	if (context != LF_PAYLOAD_FLAGS_BREAKS || source == NULL)
		return FALSE;
	session = lf_effects_c_get_session(lf_entity_get_effects(source));
	entities = session != NULL ? lf_session_get_entities(session) : NULL;
	if (entities == NULL)
		return FALSE;
	lf_entity_get_position(source, feet);
	feet[0] += 1.5f;
	if (lf_entity_manager_spawn_enemy(entities, param->classic_param, feet, &error) == NULL)
		g_debug("magic: soul bound: %s", error->message);
	return TRUE;
}

static void
lf_soul_bound_effect_class_init(LfSoulBoundEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = soul_bound_settings;
	LF_EFFECT_CLASS(klass)->get_forced_enchantments = soul_bound_forced;
	LF_EFFECT_CLASS(klass)->enchantment_payload = soul_bound_payload;
}

static void
lf_soul_bound_effect_init(LfSoulBoundEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_SOUL_BOUND, "Soul bound",
	              LF_ITEM_MAKER_FLAGS_ALPHA_SORT_SECONDARY,
	              LF_PAYLOAD_FLAGS_ENCHANTED | LF_PAYLOAD_FLAGS_BREAKS);
}

/* ------------------------------------------------------------------ */
/* Strengthens / Weakens Armor (DFU StrengthensArmor, WeakensArmor)     */

/*
 * The armour modifiers keep DFU's signs: a lower armour value is better,
 * so StrengthensArmor sets the increased-armor modifier to -5 (the lowest
 * of all held items counts) and WeakensArmor the decreased-armor one to
 * +5 (the highest counts).
 */
DEFINE_ENCHANTMENT_TYPE(LfStrengthensArmorEffect, lf_strengthens_armor_effect,
                        STRENGTHENS_ARMOR_EFFECT)

static GPtrArray *
strengthens_armor_settings(LfEffect *effect)
{
	return single_settings(effect, LF_ENCHANTMENT_TYPE_STRENGTHENS_ARMOR);
}

static void
strengthens_armor_constant(LfEffect *effect)
{
	if (lf_effect_get_manager(effect) != NULL)
		keep_lowest_modifier(lf_effect_get_manager(effect), LF_EFFECT_MODIFIER_INCREASED_ARMOR, -5);
}

static gboolean
strengthens_armor_exclusive(
	LfEffect                 *effect,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)effect;
	(void)param;
	return has_key(settings, LF_EFFECT_KEY_WEAKENS_ARMOR);
}

static void
lf_strengthens_armor_effect_class_init(LfStrengthensArmorEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = strengthens_armor_settings;
	LF_EFFECT_CLASS(klass)->constant_effect = strengthens_armor_constant;
	LF_EFFECT_CLASS(klass)->is_enchantment_exclusive_to = strengthens_armor_exclusive;
}

static void
lf_strengthens_armor_effect_init(LfStrengthensArmorEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_STRENGTHENS_ARMOR, "Strengthens armor",
	              LF_ITEM_MAKER_FLAGS_NONE, LF_PAYLOAD_FLAGS_HELD);
}

DEFINE_ENCHANTMENT_TYPE(LfWeakensArmorEffect, lf_weakens_armor_effect, WEAKENS_ARMOR_EFFECT)

static GPtrArray *
weakens_armor_settings(LfEffect *effect)
{
	return single_settings(effect, LF_ENCHANTMENT_TYPE_WEAKENS_ARMOR);
}

static void
weakens_armor_constant(LfEffect *effect)
{
	if (lf_effect_get_manager(effect) != NULL)
		keep_highest_modifier(lf_effect_get_manager(effect), LF_EFFECT_MODIFIER_DECREASED_ARMOR, 5);
}

static gboolean
weakens_armor_exclusive(
	LfEffect                 *effect,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)effect;
	(void)param;
	return has_key(settings, LF_EFFECT_KEY_STRENGTHENS_ARMOR);
}

static void
lf_weakens_armor_effect_class_init(LfWeakensArmorEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = weakens_armor_settings;
	LF_EFFECT_CLASS(klass)->constant_effect = weakens_armor_constant;
	LF_EFFECT_CLASS(klass)->is_enchantment_exclusive_to = weakens_armor_exclusive;
}

static void
lf_weakens_armor_effect_init(LfWeakensArmorEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_WEAKENS_ARMOR, "Weakens armor",
	              LF_ITEM_MAKER_FLAGS_NONE, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Vampiric Effect (DFU VampiricEffect)                                 */

#define VAMPIRIC_AT_RANGE      (0)
#define VAMPIRIC_WHEN_STRIKES  (1)
#define VAMPIRIC_RANGE         (2.25f)

static const gchar *const vampiric_labels[] = { "at range", "when strikes" };

DEFINE_ENCHANTMENT_TYPE(LfVampiricEffect, lf_vampiric_effect, VAMPIRIC_EFFECT)

static GPtrArray *
vampiric_settings(LfEffect *effect)
{
	return labelled_settings(effect, LF_ENCHANTMENT_TYPE_VAMPIRIC_EFFECT, vampiric_labels,
	                         G_N_ELEMENTS(vampiric_labels));
}

/* at range: every 4 rounds each enemy within melee reach gives a point of health */
static void
vampiric_magic_round(LfEffect *effect)
{
	g_autoptr(GPtrArray) nearby = NULL;
	LfEffectManager *manager;
	LfEntity *host;
	guint i;

	LF_EFFECT_CLASS(lf_vampiric_effect_parent_class)->magic_round(effect);
	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	if (manager == NULL || host == NULL || live_param(effect) != VAMPIRIC_AT_RANGE ||
	    !slow_round(effect))
		return;
	nearby = lf_effects_c_nearby(manager, VAMPIRIC_RANGE, LF_EFFECTS_C_NEARBY_ENEMY);
	for (i = 0; i < nearby->len; i++) {
		LfEntity *enemy;

		enemy = LF_ENTITY(g_ptr_array_index(nearby, i));
		lf_entity_set_health(enemy, lf_entity_get_health(enemy) - 1);
		lf_entity_set_health(host, lf_entity_get_health(host) + 1);
	}
}

/* when strikes: the wielder heals the strike's damage */
static gboolean
vampiric_payload(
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
	(void)context;
	(void)item;
	(void)result;
	if (param == NULL || source == NULL || target == NULL ||
	    param->classic_param != VAMPIRIC_WHEN_STRIKES)
		return FALSE;
	lf_entity_set_health(source, lf_entity_get_health(source) + source_damage);
	return TRUE;
}

static void
lf_vampiric_effect_class_init(LfVampiricEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = vampiric_settings;
	LF_EFFECT_CLASS(klass)->magic_round = vampiric_magic_round;
	LF_EFFECT_CLASS(klass)->enchantment_payload = vampiric_payload;
}

static void
lf_vampiric_effect_init(LfVampiricEffect *self)
{
	enchant_props(LF_EFFECT(self), LF_EFFECT_KEY_VAMPIRIC_EFFECT, "Vampiric effect",
	              LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY,
	              LF_PAYLOAD_FLAGS_HELD | LF_PAYLOAD_FLAGS_STRIKES);
}

/* ------------------------------------------------------------------ */
/* registration                                                         */

void
lf_effects_register_enchanting(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	/* DFU's directory order */
	lf_effects_register_one(registry, lf_absorbs_spells_effect_get_type());
	lf_effects_register_one(registry, LF_TYPE_BAD_REACTIONS_EFFECT);
	lf_effects_register_one(registry, lf_bad_rep_effect_get_type());
	lf_effects_register_one(registry, lf_cast_when_held_effect_get_type());
	lf_effects_register_one(registry, lf_cast_when_strikes_effect_get_type());
	lf_effects_register_one(registry, lf_cast_when_used_effect_get_type());
	lf_effects_register_one(registry, lf_enhances_skill_effect_get_type());
	lf_effects_register_one(registry, lf_extra_spell_pts_effect_get_type());
	lf_effects_register_one(registry, lf_extra_weight_effect_get_type());
	lf_effects_register_one(registry, lf_feather_weight_effect_get_type());
	lf_effects_register_one(registry, lf_good_rep_effect_get_type());
	lf_effects_register_one(registry, lf_health_leech_effect_get_type());
	lf_effects_register_one(registry, lf_improves_talents_effect_get_type());
	lf_effects_register_one(registry, lf_weight_allowance_effect_get_type());
	lf_effects_register_one(registry, lf_item_deteriorates_effect_get_type());
	lf_effects_register_one(registry, lf_low_damage_vs_effect_get_type());
	lf_effects_register_one(registry, lf_potent_vs_effect_get_type());
	lf_effects_register_one(registry, lf_regens_health_effect_get_type());
	lf_effects_register_one(registry, lf_repairs_objects_effect_get_type());
	lf_effects_register_one(registry, lf_soul_bound_effect_get_type());
	lf_effects_register_one(registry, lf_strengthens_armor_effect_get_type());
	lf_effects_register_one(registry, lf_user_takes_damage_effect_get_type());
	lf_effects_register_one(registry, lf_vampiric_effect_get_type());
	lf_effects_register_one(registry, lf_weakens_armor_effect_get_type());
}
