/*
 * lf-enchant.c - enchanted items: payloads, held effects, the item maker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 U5.5 (m5-items).  Ports Daggerfall Unity's EntityEffectManager magic
 * item handling (DoItemEnchantmentPayloads, StartEquippedItem,
 * StartHeldItem, UnequipHeldItem, UseItem, StrikeWithItem, BrokenItem,
 * MagicRoundCallback, RerollEffectCallback, the magic item part of
 * DoMagicRound, RerollItemEffects), ItemEquipTable's equip payloads,
 * DaggerfallUnityItem's enchantment helpers (GetCombinedEnchantmentSettings,
 * SetEnchantments, LowerCondition, ItemBreaks), FormulaHelper's
 * enchantment formulas (GetItemEnchantmentPower and the material
 * multipliers, CalculateCastingCost / getCostFromSettings,
 * GetSpellEnchantPtCost), DaggerfallItemMakerWindow's totals,
 * WeaponManager / EnemyAttack's strike payloads and ItemHelper's enemy
 * weapon poison (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  The numbers are data/tables/enchantments.yaml.  See
 * docs/items/magic.org.
 */

#include "librefall.h"
#include "items/lf-magic-items-private.h"

#include <math.h>
#include <string.h>

/* =========================================================================
 * Names of the classic enchantments (DFU enum identifiers: the effect keys)
 * ========================================================================= */

/* DFU API/ItemsFile.cs EnchantmentTypes, by value */
static const gchar *const enchantment_keys[] = {
	"CastWhenUsed", "CastWhenHeld", "CastWhenStrikes", "ExtraSpellPts", "PotentVs",
	"RegensHealth", "VampiricEffect", "IncreasedWeightAllowance", "RepairsObjects",
	"AbsorbsSpells", "EnhancesSkill", "FeatherWeight", "StrengthensArmor",
	"ImprovesTalents", "GoodRepWith", "SoulBound", "ItemDeteriorates", "UserTakesDamage",
	"VisionProblems", "WalkingProblems", "LowDamageVs", "HealthLeech", "BadReactionsFrom",
	"ExtraWeight", "WeakensArmor", "BadRepWith"
};

/* DFU Game/Items/ItemEnums.cs ArtifactsSubTypes, by value */
static const gchar *const artifact_keys[] = {
	"Masque_of_Clavicus", "Mehrunes_Razor", "Mace_of_Molag_Bal", "Hircine_Ring",
	"Sanguine_Rose", "Oghma_Infinium", "Wabbajack", "Ring_of_Namira", "Skull_of_Corruption",
	"Azuras_Star", "Volendrung", "Warlocks_Ring", "Auriels_Bow", "Necromancers_Amulet",
	"Chrysamere", "Lords_Mail", "Staff_of_Magnus", "Ring_of_Khajiit", "Ebony_Mail",
	"Auriels_Shield", "Spell_Breaker", "Skeletons_Key", "Ebony_Blade"
};

const gchar *
lf_enchant_classic_effect_key(
	gint type,
	gint param
){
	if (type == (gint)LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT) {
		if (param < 0 || param >= (gint)G_N_ELEMENTS(artifact_keys))
			return NULL;
		return artifact_keys[param];
	}
	if (type < 0 || type >= (gint)G_N_ELEMENTS(enchantment_keys))
		return NULL;
	return enchantment_keys[type];
}

/* =========================================================================
 * enchantments.yaml, parsed once
 * ========================================================================= */

#define TABLE_NAME          "enchantments"
#define MATERIAL_COUNT      (10)
#define CLASSIC_TYPE_SLOTS  (27)

typedef struct {
	gdouble  material[MATERIAL_COUNT];
	gint     gold_per_point;
	gint     max_enchantments;
	GArray  *non_param;                        /* gint by type */
	GArray  *param_costs[CLASSIC_TYPE_SLOTS];  /* gint by param, NULL none */
	gint     item_skill;
	gint     minimum_cost;
	GArray  *range_mods;                       /* gint by range type */
	GArray  *settings_types;                   /* gint by effect type */
	GArray  *effect_indices;                   /* 12 gint per effect type */
	GArray  *coefficients;                     /* 4 gint per row */
	gint     poison_min_level;
	gint     poison_chance;
	gint     poison_assassin;
	gint     poison_assassin_chance;
	gint     poison_first;
	gint     poison_last;
	GArray  *poison_mobiles;                   /* gint mobile ids */
	GArray  *artifact_archives;                /* male, female */
	GArray  *artifact_records;                 /* gint by artifact */
} EnchantTables;

/* a number node (integer or double) as gint; FALSE for anything else */
static gboolean
node_int(
	GVariant *node,
	gint     *out
){
	g_autoptr(GVariant) value = NULL;

	if (node == NULL)
		return FALSE;
	value = g_variant_is_of_type(node, G_VARIANT_TYPE_VARIANT) ?
	        g_variant_get_variant(node) : g_variant_ref(node);
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64)) {
		*out = (gint)g_variant_get_int64(value);
		return TRUE;
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE)) {
		*out = (gint)g_variant_get_double(value);
		return TRUE;
	}
	return FALSE;
}

/* a number node as gdouble */
static gboolean
node_double(
	GVariant *node,
	gdouble  *out
){
	g_autoptr(GVariant) value = NULL;

	if (node == NULL)
		return FALSE;
	value = g_variant_is_of_type(node, G_VARIANT_TYPE_VARIANT) ?
	        g_variant_get_variant(node) : g_variant_ref(node);
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64)) {
		*out = (gdouble)g_variant_get_int64(value);
		return TRUE;
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE)) {
		*out = g_variant_get_double(value);
		return TRUE;
	}
	return FALSE;
}

/*
 * int_list:
 * The integers of the sequence at @path (nested sequences flattened one
 * level, for the row tables).  An empty array when the path is missing.
 */
static GArray *
int_list(const gchar *path)
{
	g_autoptr(GVariant) seq = NULL;
	GArray *out;
	gsize i;

	out = g_array_new(FALSE, FALSE, sizeof(gint));
	seq = lf_tables_lookup(lf_tables_get_default(), TABLE_NAME, path);
	if (seq == NULL || !g_variant_is_of_type(seq, G_VARIANT_TYPE("av")))
		return out;
	for (i = 0; i < g_variant_n_children(seq); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) child = NULL;
		gint value;

		boxed = g_variant_get_child_value(seq, i);
		child = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(child, G_VARIANT_TYPE("av"))) {
			gsize j;

			for (j = 0; j < g_variant_n_children(child); j++) {
				g_autoptr(GVariant) inner = NULL;

				inner = g_variant_get_child_value(child, j);
				if (node_int(inner, &value))
					g_array_append_val(out, value);
			}
		} else if (node_int(child, &value)) {
			g_array_append_val(out, value);
		}
	}
	return out;
}

/* one integer at @path, @fallback when missing */
static gint
int_at(
	const gchar *path,
	gint         fallback
){
	gint64 value;

	if (!lf_tables_lookup_int(lf_tables_get_default(), TABLE_NAME, path, &value))
		return fallback;
	return (gint)value;
}

/* reads the table once; the result lives for the process */
static const EnchantTables *
tables_get(void)
{
	static EnchantTables *cached = NULL;

	if (g_once_init_enter_pointer(&cached)) {
		g_autoptr(GVariant) materials = NULL;
		EnchantTables *t;
		guint i;

		t = g_new0(EnchantTables, 1);

		/* --- item maker capacity and prices --- */
		materials = lf_tables_lookup(lf_tables_get_default(), TABLE_NAME,
		                             "material-power-multipliers");
		for (i = 0; materials != NULL && g_variant_is_of_type(materials, G_VARIANT_TYPE("av")) &&
		     i < MATERIAL_COUNT && i < g_variant_n_children(materials); i++) {
			g_autoptr(GVariant) node = NULL;

			node = g_variant_get_child_value(materials, i);
			if (!node_double(node, &t->material[i]))
				t->material[i] = 0.0;
		}
		t->gold_per_point = int_at("gold-per-point", 10);
		t->max_enchantments = int_at("max-enchantments", 10);
		t->non_param = int_list("non-param-costs");
		for (i = 0; i < CLASSIC_TYPE_SLOTS; i++) {
			g_autofree gchar *path = NULL;
			GArray *costs;

			path = g_strdup_printf("param-costs/%u", i);
			costs = int_list(path);
			if (costs->len == 0) {
				g_array_unref(costs);
				costs = NULL;
			}
			t->param_costs[i] = costs;
		}

		/* --- classic casting cost --- */
		t->item_skill = int_at("casting-cost/item-skill", 50);
		t->minimum_cost = int_at("casting-cost/minimum", 5);
		t->range_mods = int_list("casting-cost/range-modifiers");
		t->settings_types = int_list("casting-cost/settings-types");
		t->effect_indices = int_list("casting-cost/effect-indices");
		t->coefficients = int_list("casting-cost/coefficients");

		/* --- enemy weapon poison --- */
		t->poison_min_level = int_at("enemy-weapon-poison/min-player-level", 2);
		t->poison_chance = int_at("enemy-weapon-poison/chance", 5);
		t->poison_assassin = int_at("enemy-weapon-poison/assassin", -1);
		t->poison_assassin_chance = int_at("enemy-weapon-poison/assassin-chance", 60);
		t->poison_first = int_at("enemy-weapon-poison/poisons/0", (gint)LF_POISON_NUX_VOMICA);
		t->poison_last = int_at("enemy-weapon-poison/poisons/1", (gint)LF_POISON_NUX_VOMICA);
		t->poison_mobiles = int_list("enemy-weapon-poison/mobiles");

		/* --- artifact images --- */
		t->artifact_archives = int_list("artifact-archives");
		t->artifact_records = int_list("artifact-texture-records");

		g_once_init_leave_pointer(&cached, t);
	}
	return cached;
}

/* element @index of @array, @fallback outside it */
static gint
array_int(
	GArray *array,
	gint    index,
	gint    fallback
){
	if (array == NULL || index < 0 || (guint)index >= array->len)
		return fallback;
	return g_array_index(array, gint, index);
}

gint
lf_enchant_table_non_param_cost(gint type)
{
	return array_int(tables_get()->non_param, type, 0);
}

gint
lf_enchant_table_param_cost(
	gint type,
	gint param
){
	if (type < 0 || type >= CLASSIC_TYPE_SLOTS)
		return 0;
	return array_int(tables_get()->param_costs[type], param, 0);
}

gboolean
lf_enchant_table_artifact_texture(
	gint      artifact_index,
	gboolean  female,
	gint     *out_archive,
	gint     *out_record
){
	const EnchantTables *t;
	gint archive;
	gint record;

	t = tables_get();
	archive = array_int(t->artifact_archives, female ? 1 : 0, -1);
	record = array_int(t->artifact_records, artifact_index, -1);
	if (archive < 0 || record < 0)
		return FALSE;
	if (out_archive != NULL)
		*out_archive = archive;
	if (out_record != NULL)
		*out_record = record;
	return TRUE;
}

/* =========================================================================
 * Classic casting cost (FormulaHelper.CalculateCastingCost, item maker form)
 * ========================================================================= */

/*
 * cost_from_settings:
 * DFU getCostFromSettings: the settings type picks which of duration,
 * chance and magnitude the four coefficients weigh.  Integer arithmetic
 * in DFU's order (C and C# both truncate toward zero); a per-level of 0
 * counts as 1 where DFU would divide by zero.
 */
static gint
cost_from_settings(
	gint                 settings_type,
	const LfSpellEffect *e,
	const gint          *c
){
	gint dur_base;
	gint dur_mod;
	gint dur_per;
	gint ch_base;
	gint ch_mod;
	gint ch_per;
	gint mag_base;
	gint mag_level;
	gint mag_per;

	dur_base = (gint)e->duration_base;
	dur_mod = (gint)e->duration_mod;
	dur_per = MAX((gint)e->duration_per_level, 1);
	ch_base = (gint)e->chance_base;
	ch_mod = (gint)e->chance_mod;
	ch_per = MAX((gint)e->chance_per_level, 1);
	mag_base = ((gint)e->magnitude_base_high + (gint)e->magnitude_base_low) / 2;
	mag_level = ((gint)e->magnitude_level_base + (gint)e->magnitude_level_high) / 2;
	mag_per = MAX((gint)e->magnitude_per_level, 1);

	switch (settings_type) {
	case 1:
		/* duration and chance */
		return c[0] * dur_base + dur_mod / dur_per * c[1] +
		       c[2] * ch_base + ch_mod / ch_per * c[3];
	case 2:
		/* duration and magnitude */
		return c[0] * dur_base + dur_mod / dur_per * c[1] +
		       mag_base * c[2] + mag_level / mag_per * c[3];
	case 3:
		/* duration */
		return c[0] * dur_base + dur_mod / dur_per * c[1];
	case 4:
		/* chance */
		return c[0] * ch_base + ch_mod / ch_per * c[1];
	case 5:
		/* magnitude */
		return c[0] * mag_base + mag_level / mag_per * c[1];
	case 6:
		/* duration and magnitude, DFU's other operand order */
		return c[0] * dur_base + c[1] * dur_mod / dur_per +
		       mag_base * c[2] + c[3] / mag_per * mag_level;
	case 7:
		/* unused by classic data: magnitude scaled by duration */
		return mag_base * c[0] +
		       c[1] * mag_level / mag_per * dur_base / MAX(dur_mod, 1);
	default:
		return 0;
	}
}

gint
lf_enchant_classic_casting_cost(const LfSpellRecord *record)
{
	const EnchantTables *t;
	gint cost;
	gint range;
	guint i;

	g_return_val_if_fail(record != NULL, 0);

	t = tables_get();
	cost = 0;
	for (i = 0; i < 3 && i < LF_SPELL_EFFECT_COUNT; i++) {
		const LfSpellEffect *e;
		gint coefficients[4];
		gint index;
		gint row;
		gint k;

		e = &record->effects[i];
		if (e->type < 0 || (guint)e->type >= t->settings_types->len)
			continue;

		/* the coefficient row of the effect and its subtype (none = 0) */
		index = 12 * e->type + (e->subtype < 0 ? 0 : e->subtype);
		row = array_int(t->effect_indices, index, -1);
		if (row < 0)
			continue;
		for (k = 0; k < 4; k++)
			coefficients[k] = array_int(t->coefficients, 4 * row + k, 0);

		/* the item maker always uses skill 50 */
		cost += cost_from_settings(g_array_index(t->settings_types, gint, e->type),
		                           e, coefficients) * (110 - t->item_skill) / 100;
	}

	/* the range type multiplier (halved), then the floor */
	range = array_int(t->range_mods, (gint)record->range_type, 2);
	cost = (cost * range) >> 1;
	if (cost < t->minimum_cost)
		cost = t->minimum_cost;
	return cost;
}

gint
lf_enchant_spell_enchant_cost(
	LfSpellsStd *spells,
	gint         spell_id
){
	const LfSpellRecord *record;

	if (spells == NULL || spell_id < 0)
		return 0;
	record = lf_spells_std_lookup(spells, (guint)spell_id);
	if (record == NULL)
		return 0;
	return 10 * lf_enchant_classic_casting_cost(record);
}

/* =========================================================================
 * The enchantments of an item
 * ========================================================================= */

/*
 * settings_for:
 * One combined enchantment: the template's own record for the parameter
 * when the registry has the effect (names, cost), otherwise the bare
 * key, type and parameter DFU's GetCombinedEnchantmentSettings returns.
 */
static LfEnchantmentSettings *
settings_for(
	LfEffectRegistry  *registry,
	const gchar       *key,
	LfEnchantmentType  type,
	gint               classic_param,
	const gchar       *custom_param
){
	LfEnchantmentSettings *settings;
	LfEffect *template;

	settings = NULL;
	template = lf_effect_registry_get_template(registry, key);
	if (template != NULL) {
		g_autoptr(LfEnchantmentParam) param = NULL;

		param = lf_enchantment_param_new(classic_param, custom_param);
		settings = lf_effect_find_enchantment_settings(template, param);
	}
	if (settings == NULL)
		return lf_enchantment_settings_new(key, type, classic_param);

	/* the item's own identity wins over the offer's */
	g_free(settings->effect_key);
	settings->effect_key = g_strdup(key);
	settings->classic_type = type;
	settings->classic_param = classic_param;
	g_free(settings->custom_param);
	settings->custom_param = g_strdup(custom_param);
	settings->parent_enchantment = 0;
	return settings;
}

/*
 * lf_enchant_get_item_settings:
 * DFU GetCombinedEnchantmentSettings: classic enchantments (empty slots
 * skipped; artifacts keyed by their ArtifactsSubTypes name), then the
 * custom ones.
 */
GPtrArray *
lf_enchant_get_item_settings(
	LfItem           *item,
	LfEffectRegistry *registry
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM(item), NULL);
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);

	/* --- classic --- */
	for (i = 0; i < lf_item_get_enchantment_count(item); i++) {
		const gchar *key;
		gint type;
		gint param;

		if (!lf_item_get_enchantment(item, i, &type, &param) || type < 0)
			continue;
		key = lf_enchant_classic_effect_key(type, param);
		if (key == NULL) {
			g_debug("enchant: item %" G_GUINT64_FORMAT ": unknown classic enchantment %d/%d",
			        lf_item_get_uid(item), type, param);
			continue;
		}
		g_ptr_array_add(out, settings_for(registry, key, (LfEnchantmentType)type, param, NULL));
	}

	/* --- custom --- */
	for (i = 0; i < lf_item_get_custom_enchantment_count(item); i++) {
		const gchar *key;
		const gchar *param;

		if (!lf_item_get_custom_enchantment(item, i, &key, &param) || key == NULL ||
		    key[0] == '\0')
			continue;
		g_ptr_array_add(out, settings_for(registry, key, LF_ENCHANTMENT_TYPE_NONE,
		                                  LF_ENCHANTMENT_PARAM_NONE, param));
	}
	return out;
}

/* =========================================================================
 * Payloads (EntityEffectManager.DoItemEnchantmentPayloads)
 * ========================================================================= */

/* the equip table quark that mutes the attach handler during our own unequips */
#define SUPPRESS_KEY "lf-enchant-suppress"

/* the delivered payload of @template, results zeroed when nothing happened */
static gboolean
payload(
	LfEffect                    *template,
	LfPayloadFlags               context,
	const LfEnchantmentSettings *settings,
	LfEntity                    *source,
	LfEntity                    *target,
	LfItem                      *item,
	gint                         source_damage,
	LfPayloadResult             *result
){
	g_autoptr(LfEnchantmentParam) param = NULL;

	param = lf_enchantment_param_new(settings->classic_param, settings->custom_param);
	return lf_effect_enchantment_payload(template, context, param, source, target, item,
	                                     source_damage, result);
}

/* unequips @item from @entity's table without waking the attach handler */
static gboolean
quiet_unequip(
	LfEntity *entity,
	LfItem   *item
){
	LfEquipTable *equip;
	gboolean done;

	if (entity == NULL)
		return FALSE;
	equip = lf_entity_get_equipment(entity);
	if (equip == NULL || lf_equip_table_get_slot(equip, item) == LF_EQUIP_SLOT_NONE)
		return FALSE;
	g_object_set_data(G_OBJECT(equip), SUPPRESS_KEY, GINT_TO_POINTER(1));
	done = lf_equip_table_force_unequip(equip, item);
	g_object_set_data(G_OBJECT(equip), SUPPRESS_KEY, NULL);
	return done;
}

/* removes every live bundle @item holds (DFU UnequipHeldItem's sweep) */
static void
remove_item_bundles(
	LfEffectManager *manager,
	LfItem          *item,
	gboolean         recast_only
){
	g_autoptr(GPtrArray) doomed = NULL;
	guint64 uid;
	guint i;

	uid = lf_item_get_uid(item);
	doomed = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_effect_manager_get_bundle_count(manager); i++) {
		LfLiveBundle *bundle;
		LfItem *from;

		bundle = lf_effect_manager_get_bundle(manager, i);
		from = lf_live_bundle_get_from_equipped_item(bundle);
		if (from == NULL || lf_item_get_uid(from) != uid)
			continue;
		if (recast_only &&
		    (lf_live_bundle_get_runtime_flags(bundle) & LF_BUNDLE_RUNTIME_ITEM_RECAST) == 0)
			continue;
		g_ptr_array_add(doomed, g_object_ref(bundle));
	}
	for (i = 0; i < doomed->len; i++)
		lf_effect_manager_remove_bundle(manager, LF_LIVE_BUNDLE(g_ptr_array_index(doomed, i)));
}

/* TRUE when a live bundle of @manager comes from @item */
static gboolean
has_item_bundle(
	LfEffectManager *manager,
	LfItem          *item
){
	guint64 uid;
	guint i;

	uid = lf_item_get_uid(item);
	for (i = 0; i < lf_effect_manager_get_bundle_count(manager); i++) {
		LfItem *from;

		from = lf_live_bundle_get_from_equipped_item(lf_effect_manager_get_bundle(manager, i));
		if (from != NULL && lf_item_get_uid(from) == uid)
			return TRUE;
	}
	return FALSE;
}

/*
 * start_held:
 * DFU StartHeldItem: a stateful held-magic-item bundle of the one
 * enchantment effect (no target, no element), tied to @item, assigned
 * with saving throws bypassed; the constant effects apply at once.
 */
static void
start_held(
	LfEffectManager             *manager,
	LfEffect                    *template,
	const LfEnchantmentSettings *settings,
	LfItem                      *item
){
	g_autoptr(LfEffectBundleSettings) bundle_settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectEntry *entry;

	bundle_settings = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_HELD_MAGIC_ITEM,
	                                                LF_EFFECT_TARGET_NONE,
	                                                LF_EFFECT_ELEMENT_NONE);
	lf_effect_bundle_settings_set_name(bundle_settings, settings->effect_key);
	entry = lf_effect_bundle_settings_add_effect(bundle_settings, lf_effect_get_key(template),
	                                             NULL);
	entry->enchantment_param = lf_enchantment_param_new(settings->classic_param,
	                                                    settings->custom_param);
	bundle = lf_effect_bundle_new(bundle_settings, lf_effect_manager_get_entity(manager));
	lf_effect_bundle_set_from_equipped_item(bundle, item);
	lf_effect_manager_assign_bundle(manager, bundle, LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
	lf_effect_manager_update(manager, 0.0);
}

/* the collection a used up or broken item leaves: @collection, else the user's */
static LfItemCollection *
owning_collection(
	LfEffectManager  *manager,
	LfItemCollection *collection
){
	LfEntity *entity;

	if (collection != NULL)
		return collection;
	entity = lf_effect_manager_get_entity(manager);
	return entity != NULL ? lf_entity_get_items(entity) : NULL;
}

gint
lf_enchant_do_payloads(
	LfEffectManager  *manager,
	LfPayloadFlags    context,
	LfItem           *item,
	LfItemCollection *collection,
	LfEntity         *target,
	gint              source_damage
){
	g_autoptr(GPtrArray) all = NULL;
	g_autoptr(LfItem) hold = NULL;
	LfEffectRegistry *registry;
	LfEntity *entity;
	gint added;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);
	g_return_val_if_fail(collection == NULL || LF_IS_ITEM_COLLECTION(collection), 0);
	g_return_val_if_fail(target == NULL || LF_IS_ENTITY(target), 0);

	registry = lf_effect_manager_get_registry(manager);
	entity = lf_effect_manager_get_entity(manager);
	all = lf_enchant_get_item_settings(item, registry);
	if (all->len == 0)
		return 0;

	/* the item may be used up or break on the way */
	hold = (LfItem *)g_object_ref(item);
	added = 0;
	for (i = 0; i < all->len; i++) {
		const LfEnchantmentSettings *s;
		LfPayloadResult result;
		LfEffect *template;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(all, i);
		template = lf_effect_registry_get_template(registry, s->effect_key);
		if (template == NULL) {
			g_debug("enchant: no effect \"%s\" for item %" G_GUINT64_FORMAT,
			        s->effect_key, lf_item_get_uid(item));
			continue;
		}

		/* --- equipped: a callback; its durability loss applies --- */
		if ((context & LF_PAYLOAD_FLAGS_EQUIPPED) != 0 &&
		    lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_EQUIPPED) &&
		    payload(template, LF_PAYLOAD_FLAGS_EQUIPPED, s, entity, entity, item, 0, &result) &&
		    result.durability_loss > 0)
			lf_enchant_lower_condition(manager, item, result.durability_loss,
			                           owning_collection(manager, NULL));

		/* --- held: a long-running bundle tied to the item --- */
		if ((context & LF_PAYLOAD_FLAGS_HELD) != 0 &&
		    lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_HELD))
			start_held(manager, template, s, item);

		/* --- unequipped: the callback, then the item's bundles go --- */
		if ((context & LF_PAYLOAD_FLAGS_UNEQUIPPED) != 0) {
			if (lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_UNEQUIPPED))
				payload(template, LF_PAYLOAD_FLAGS_UNEQUIPPED, s, entity, entity, item, 0,
				        &result);
			remove_item_bundles(manager, item, FALSE);
			lf_effect_manager_update(manager, 0.0);
		}

		/* --- used: the callback may use the item up or wear it --- */
		if ((context & LF_PAYLOAD_FLAGS_USED) != 0 &&
		    lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_USED) &&
		    payload(template, LF_PAYLOAD_FLAGS_USED, s, entity, entity, item, 0, &result)) {
			LfItemCollection *owner;

			owner = owning_collection(manager, collection);
			if (result.remove_item) {
				if (owner != NULL)
					lf_item_collection_remove(owner, item);
			} else if (result.durability_loss > 0) {
				lf_enchant_lower_condition(manager, item, result.durability_loss, owner);
			}
		}

		/* --- strikes: damage modulation and wear --- */
		if ((context & LF_PAYLOAD_FLAGS_STRIKES) != 0 &&
		    lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_STRIKES) &&
		    payload(template, LF_PAYLOAD_FLAGS_STRIKES, s, entity, target, item, source_damage,
		            &result)) {
			if (result.durability_loss > 0)
				lf_enchant_lower_condition(manager, item, result.durability_loss,
				                           owning_collection(manager, NULL));
			added += result.strikes_modulate_damage;
		}

		/* --- breaks --- */
		if ((context & LF_PAYLOAD_FLAGS_BREAKS) != 0 &&
		    lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_BREAKS))
			payload(template, LF_PAYLOAD_FLAGS_BREAKS, s, entity, entity, item, 0, &result);

		/* --- a broken item runs no further rounds or rerolls --- */
		if (lf_item_get_condition(item) > 0) {
			if ((context & LF_PAYLOAD_FLAGS_MAGIC_ROUND) != 0 &&
			    lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_MAGIC_ROUND))
				payload(template, LF_PAYLOAD_FLAGS_MAGIC_ROUND, s, entity, entity, item, 0,
				        &result);
			if ((context & LF_PAYLOAD_FLAGS_REROLL_EFFECT) != 0 &&
			    lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_REROLL_EFFECT))
				payload(template, LF_PAYLOAD_FLAGS_REROLL_EFFECT, s, entity, entity, item, 0,
				        &result);
		}
	}

	/* DFU clamps the strike's damage at 0 */
	if (source_damage + added < 0)
		added = -source_damage;
	return added;
}

/* =========================================================================
 * Wear and breaking (DaggerfallUnityItem.LowerCondition / ItemBreaks)
 * ========================================================================= */

/* the break: message, unequip with payloads, breaks payloads */
static void
item_breaks(
	LfEffectManager *owner,
	LfItem          *item
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *text = NULL;
	LfEntity *entity;

	name = lf_item_get_name(item);
	text = g_strdup_printf("%s has broken.", name);
	lf_effect_manager_post_message(owner, text);

	/* DFU unequips through the equip table, whose stop payload runs */
	entity = lf_effect_manager_get_entity(owner);
	if (entity != NULL && quiet_unequip(entity, item))
		lf_enchant_do_payloads(owner, LF_PAYLOAD_FLAGS_UNEQUIPPED, item, NULL, NULL, 0);
	lf_enchant_do_payloads(owner, LF_PAYLOAD_FLAGS_BREAKS, item, NULL, NULL, 0);
}

gboolean
lf_enchant_lower_condition(
	LfEffectManager  *owner,
	LfItem           *item,
	gint              amount,
	LfItemCollection *collection
){
	g_autoptr(LfItem) hold = NULL;
	gint condition;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(owner), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	condition = lf_item_get_condition(item) - amount;
	if (condition > 0) {
		lf_item_set_condition(item, condition);
		return FALSE;
	}

	/* broken: DFU removes it unless magic repairs are allowed (they are not) */
	hold = (LfItem *)g_object_ref(item);
	lf_item_set_condition(item, 0);
	item_breaks(owner, item);
	if (collection != NULL && lf_item_collection_contains(collection, item))
		lf_item_collection_remove(collection, item);
	return TRUE;
}

/* =========================================================================
 * The player's items in play (lf_enchant_attach)
 * ========================================================================= */

/* the hooks the attachment listens to */
enum {
	HOOK_PRE_UPDATE,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	HOOK_MAGIC_ROUND,
	HOOK_REST_END,
	HOOK_DAMAGE,
	N_HOOKS
};

#define STATE_KEY "lf-enchant-state"

typedef struct {
	GWeakRef    session;
	LfHookBus  *hooks;            /* owned: handlers are removed from it */
	guint       hook_ids[N_HOOKS];
	GWeakRef    player;
	GWeakRef    equip;
	gulong      equip_handler;
	GPtrArray  *equipped;         /* LfItem refs equipped at the last look */
	GPtrArray  *pending_reroll;   /* LfItem refs whose held effects reroll */
} EnchantState;

/* the items of @equip, each once (two-handed weapons fill two slots) */
static GPtrArray *
equipped_items(LfEquipTable *equip)
{
	GPtrArray *out;
	gint slot;

	out = g_ptr_array_new_with_free_func(g_object_unref);
	for (slot = 0; equip != NULL && slot < LF_EQUIP_SLOT_COUNT; slot++) {
		LfItem *item;

		item = lf_equip_table_get_item(equip, (LfEquipSlot)slot);
		if (item != NULL && !g_ptr_array_find(out, item, NULL))
			g_ptr_array_add(out, g_object_ref(item));
	}
	return out;
}

/* the player's effect manager, NULL without a player */
static LfEffectManager *
player_manager(EnchantState *st)
{
	g_autoptr(LfPlayer) player = NULL;

	player = (LfPlayer *)g_weak_ref_get(&st->player);
	return player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
}

/*
 * on_equip_changed:
 * DFU ItemEquipTable.EquipItem / UnequipItem: what left the table runs
 * its unequipped payloads, what arrived its equipped and held ones.  The
 * snapshot is updated first, so payloads that unequip again are seen by
 * the nested emission.
 */
static void
on_equip_changed(
	LfEquipTable *equip,
	LfEquipSlot   slot,
	gpointer      user_data
){
	EnchantState *st;
	g_autoptr(GPtrArray) now = NULL;
	g_autoptr(GPtrArray) before = NULL;
	LfEffectManager *manager;
	guint i;

	(void)slot;
	st = (EnchantState *)user_data;
	now = equipped_items(equip);
	before = st->equipped;
	st->equipped = g_ptr_array_ref(now);
	if (g_object_get_data(G_OBJECT(equip), SUPPRESS_KEY) != NULL)
		return;
	manager = player_manager(st);
	if (manager == NULL)
		return;

	for (i = 0; i < before->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(before, i));
		if (!g_ptr_array_find(now, item, NULL) && lf_item_is_enchanted(item))
			lf_enchant_do_payloads(manager, LF_PAYLOAD_FLAGS_UNEQUIPPED, item, NULL, NULL, 0);
	}
	for (i = 0; i < now->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(now, i));
		if (!g_ptr_array_find(before, item, NULL) && lf_item_is_enchanted(item))
			lf_enchant_do_payloads(manager,
			                       (LfPayloadFlags)(LF_PAYLOAD_FLAGS_EQUIPPED | LF_PAYLOAD_FLAGS_HELD),
			                       item, NULL, NULL, 0);
	}
}

/* forgets the bound player's table */
static void
unbind(EnchantState *st)
{
	g_autoptr(LfEquipTable) equip = NULL;

	equip = (LfEquipTable *)g_weak_ref_get(&st->equip);
	if (equip != NULL && st->equip_handler != 0)
		g_signal_handler_disconnect(equip, st->equip_handler);
	st->equip_handler = 0;
	g_weak_ref_set(&st->equip, NULL);
	g_weak_ref_set(&st->player, NULL);
	g_ptr_array_set_size(st->equipped, 0);
	g_ptr_array_set_size(st->pending_reroll, 0);
}

/*
 * bind:
 * Follows @player's equipment.  With @start the enchanted items it
 * already wears and whose effects are not running start (a new game's
 * starting gear, a script swapping players); after a load the restored
 * bundles are the running effects, so nothing starts.
 */
static void
bind(
	EnchantState *st,
	LfPlayer     *player,
	gboolean      start
){
	LfEffectManager *manager;
	LfEquipTable *equip;
	guint i;

	unbind(st);
	if (player == NULL)
		return;
	equip = lf_entity_get_equipment(LF_ENTITY(player));
	g_weak_ref_set(&st->player, player);
	g_weak_ref_set(&st->equip, equip);
	st->equip_handler = g_signal_connect(equip, "changed", G_CALLBACK(on_equip_changed), st);
	g_ptr_array_unref(st->equipped);
	st->equipped = equipped_items(equip);
	if (!start)
		return;
	manager = lf_entity_get_effects(LF_ENTITY(player));
	for (i = 0; i < st->equipped->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(st->equipped, i));
		if (lf_item_is_enchanted(item) && !has_item_bundle(manager, item))
			lf_enchant_do_payloads(manager,
			                       (LfPayloadFlags)(LF_PAYLOAD_FLAGS_EQUIPPED | LF_PAYLOAD_FLAGS_HELD),
			                       item, NULL, NULL, 0);
	}
}

/* binds the session's current player when it changed */
static void
ensure_player(
	EnchantState *st,
	LfSession    *session,
	gboolean      start
){
	g_autoptr(LfPlayer) bound = NULL;
	LfPlayer *player;

	player = lf_session_get_player(session);
	bound = (LfPlayer *)g_weak_ref_get(&st->player);
	if (player == bound)
		return;
	bind(st, player, start);
}

/* PRE_UPDATE: a player set outside a new game or a load */
static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	EnchantState *st;

	(void)event;
	st = (EnchantState *)user_data;
	session = (LfSession *)g_weak_ref_get(&st->session);
	if (session != NULL)
		ensure_player(st, session, TRUE);
	return FALSE;
}

/* NEW_GAME: the new character's worn enchanted gear starts */
static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	EnchantState *st;

	(void)event;
	st = (EnchantState *)user_data;
	session = (LfSession *)g_weak_ref_get(&st->session);
	if (session != NULL)
		bind(st, lf_session_get_player(session), TRUE);
	return FALSE;
}

/* LOAD: the restored bundles already carry the held effects */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	EnchantState *st;

	(void)event;
	st = (EnchantState *)user_data;
	session = (LfSession *)g_weak_ref_get(&st->session);
	if (session != NULL)
		bind(st, lf_session_get_player(session), FALSE);
	return FALSE;
}

/* the classic minute now, 0 without a clock */
static guint32
classic_now(LfSession *session)
{
	LfWorldTime *clock;

	clock = lf_session_get_world_time(session);
	return clock != NULL ? lf_world_time_to_classic(clock) : 0;
}

/*
 * on_magic_round:
 * DFU DoMagicRound's magic item part for the player: every equipped item
 * holding a live bundle runs its magic round payloads once, items whose
 * held effects are LF_ENCHANT_REROLL_HOURS old are scheduled for a
 * reroll; equipped items worn to nothing by the payloads break.
 */
static gboolean
on_magic_round(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) active = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;
	LfEquipTable *equip;
	EnchantState *st;
	guint32 now;
	guint i;

	(void)event;
	st = (EnchantState *)user_data;
	session = (LfSession *)g_weak_ref_get(&st->session);
	if (session == NULL)
		return FALSE;
	ensure_player(st, session, TRUE);
	player = (LfPlayer *)g_weak_ref_get(&st->player);
	if (player == NULL || lf_entity_is_dead(LF_ENTITY(player)))
		return FALSE;
	manager = lf_entity_get_effects(LF_ENTITY(player));
	equip = lf_entity_get_equipment(LF_ENTITY(player));
	now = classic_now(session);

	/* --- the items with running bundles --- */
	active = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_effect_manager_get_bundle_count(manager); i++) {
		LfItem *item;

		item = lf_live_bundle_get_from_equipped_item(lf_effect_manager_get_bundle(manager, i));
		if (item == NULL || lf_equip_table_get_slot(equip, item) == LF_EQUIP_SLOT_NONE ||
		    g_ptr_array_find(active, item, NULL))
			continue;
		g_ptr_array_add(active, g_object_ref(item));
		if ((now - MIN(now, lf_item_get_time_effects_rerolled(item))) / 60u >=
		    (guint32)LF_ENCHANT_REROLL_HOURS &&
		    !g_ptr_array_find(st->pending_reroll, item, NULL))
			g_ptr_array_add(st->pending_reroll, g_object_ref(item));
	}

	/* --- their magic round payloads, then wear that broke them --- */
	for (i = 0; i < active->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(active, i));
		lf_enchant_do_payloads(manager, LF_PAYLOAD_FLAGS_MAGIC_ROUND, item, NULL, NULL, 0);
		if (lf_item_get_max_condition(item) > 0 && lf_item_get_condition(item) <= 0 &&
		    lf_equip_table_get_slot(equip, item) != LF_EQUIP_SLOT_NONE)
			lf_enchant_lower_condition(manager, item, 0, lf_entity_get_items(LF_ENTITY(player)));
	}
	return FALSE;
}

/*
 * on_rest_end:
 * DFU RerollItemEffects (after sleeping and synthetic time): the
 * recastable bundles of each scheduled item go, the still equipped ones
 * run their reroll payloads and remember the minute.
 */
static gboolean
on_rest_end(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) pending = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfEffectManager *manager;
	EnchantState *st;
	guint i;

	(void)event;
	st = (EnchantState *)user_data;
	session = (LfSession *)g_weak_ref_get(&st->session);
	player = (LfPlayer *)g_weak_ref_get(&st->player);
	if (session == NULL || player == NULL || st->pending_reroll->len == 0)
		return FALSE;
	manager = lf_entity_get_effects(LF_ENTITY(player));
	pending = st->pending_reroll;
	st->pending_reroll = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < pending->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(pending, i));
		remove_item_bundles(manager, item, TRUE);
		if (lf_equip_table_get_slot(lf_entity_get_equipment(LF_ENTITY(player)), item) ==
		    LF_EQUIP_SLOT_NONE)
			continue;
		lf_enchant_do_payloads(manager, LF_PAYLOAD_FLAGS_REROLL_EFFECT, item, NULL, NULL, 0);
		lf_item_set_time_effects_rerolled(item, classic_now(session));
	}
	return FALSE;
}

/* the striking weapon of @attacker: the right hand's weapon, else the left's */
static LfItem *
striking_weapon(LfEntity *attacker)
{
	LfEquipTable *equip;
	LfItem *item;

	equip = lf_entity_get_equipment(attacker);
	if (equip == NULL)
		return NULL;
	item = lf_equip_table_get_item(equip, LF_EQUIP_SLOT_RIGHT_HAND);
	if (item != NULL && lf_item_is_weapon(item))
		return item;
	item = lf_equip_table_get_item(equip, LF_EQUIP_SLOT_LEFT_HAND);
	if (item != NULL && lf_item_is_weapon(item))
		return item;
	return NULL;
}

/*
 * on_damage:
 * DFU WeaponManager / EnemyAttack: a weapon hit (melee or ranged) of any
 * entity runs the strikes payloads of its enchanted weapon; the damage
 * they add (or take) changes the hit.
 */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	const gchar *source;
	LfEntityManager *entities;
	LfEntity *attacker;
	LfItem *weapon;
	GObject *subject;
	EnchantState *st;
	gint64 amount;
	gint64 attacker_id;
	gint added;

	st = (EnchantState *)user_data;
	session = (LfSession *)g_weak_ref_get(&st->session);
	if (session == NULL || !lf_hook_event_has_field(event, "attacker-load-id"))
		return FALSE;
	source = lf_hook_event_get_string(event, "source");
	if (g_strcmp0(source, "melee") != 0 && g_strcmp0(source, "ranged") != 0)
		return FALSE;

	/* --- who struck with what --- */
	attacker_id = lf_hook_event_get_int(event, "attacker-load-id", 0);
	entities = lf_session_get_entities(session);
	attacker = NULL;
	if (attacker_id == (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		attacker = LF_ENTITY(lf_session_get_player(session));
	else if (entities != NULL)
		attacker = lf_entity_manager_find(entities, (guint64)attacker_id);
	if (attacker == NULL)
		return FALSE;
	weapon = striking_weapon(attacker);
	if (weapon == NULL || !lf_item_is_enchanted(weapon))
		return FALSE;

	/* --- the payloads change the amount --- */
	subject = lf_hook_event_get_subject(event);
	amount = lf_hook_event_get_int(event, "amount", 0);
	added = lf_enchant_do_payloads(lf_entity_get_effects(attacker), LF_PAYLOAD_FLAGS_STRIKES,
	                               weapon, lf_entity_get_items(attacker),
	                               (subject != NULL && LF_IS_ENTITY(subject)) ? LF_ENTITY(subject) : NULL,
	                               (gint)CLAMP(amount, 0, (gint64)G_MAXINT));
	if (added != 0)
		lf_hook_event_set_int(event, "amount", MAX(amount + added, 0));
	return FALSE;
}

/* the attachment dies with the session */
static void
state_free(gpointer data)
{
	EnchantState *st;
	guint i;

	st = (EnchantState *)data;
	for (i = 0; i < N_HOOKS; i++)
		if (st->hook_ids[i] != 0)
			lf_hook_bus_disconnect(st->hooks, st->hook_ids[i]);
	unbind(st);
	g_ptr_array_unref(st->equipped);
	g_ptr_array_unref(st->pending_reroll);
	g_weak_ref_clear(&st->session);
	g_weak_ref_clear(&st->player);
	g_weak_ref_clear(&st->equip);
	g_object_unref(st->hooks);
	g_free(st);
}

void
lf_enchant_attach(LfSession *session)
{
	LfItemTemplateTable *templates;
	EnchantState *st;
	LfHookBus *hooks;

	g_return_if_fail(LF_IS_SESSION(session));

	if (g_object_get_data(G_OBJECT(session), STATE_KEY) != NULL)
		return;

	/* the loot generator and the magic item constructors find the
	 * session's MAGIC.DEF, spells and recipes through the templates */
	templates = lf_session_get_item_templates(session);
	if (templates != NULL)
		lf_magic_items_set_session(templates, session);

	hooks = lf_session_get_hooks(session);
	st = g_new0(EnchantState, 1);
	g_weak_ref_init(&st->session, session);
	g_weak_ref_init(&st->player, NULL);
	g_weak_ref_init(&st->equip, NULL);
	st->hooks = (LfHookBus *)g_object_ref(hooks);
	st->equipped = g_ptr_array_new_with_free_func(g_object_unref);
	st->pending_reroll = g_ptr_array_new_with_free_func(g_object_unref);
	st->hook_ids[HOOK_PRE_UPDATE] = lf_hook_bus_connect_full(hooks, LF_HOOK_PRE_UPDATE, "enchant",
	                                                         on_pre_update, st, NULL, 0);
	st->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(hooks, LF_HOOK_NEW_GAME, "enchant",
	                                                       on_new_game, st, NULL, 0);
	st->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(hooks, LF_HOOK_LOAD, "enchant",
	                                                   on_load, st, NULL, 0);
	st->hook_ids[HOOK_MAGIC_ROUND] = lf_hook_bus_connect_full(hooks, LF_HOOK_MAGIC_ROUND,
	                                                          "enchant", on_magic_round, st,
	                                                          NULL, 0);
	st->hook_ids[HOOK_REST_END] = lf_hook_bus_connect_full(hooks, LF_HOOK_REST_END, "enchant",
	                                                       on_rest_end, st, NULL, 0);
	st->hook_ids[HOOK_DAMAGE] = lf_hook_bus_connect_full(hooks, LF_HOOK_DAMAGE, "enchant",
	                                                     on_damage, st, NULL, 0);
	g_object_set_data_full(G_OBJECT(session), STATE_KEY, st, state_free);

	/* the default player is already there */
	bind(st, lf_session_get_player(session), TRUE);
}

/* =========================================================================
 * Using, capacity, the item maker
 * ========================================================================= */

/* TRUE when one of @all's effects has a used payload */
static gboolean
any_usable(
	LfEffectRegistry *registry,
	GPtrArray        *all
){
	guint i;

	for (i = 0; i < all->len; i++) {
		const LfEnchantmentSettings *s;
		LfEffect *template;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(all, i);
		template = lf_effect_registry_get_template(registry, s->effect_key);
		if (template != NULL && lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_USED))
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_enchant_use_item(
	LfEffectManager   *manager,
	LfItem            *item,
	LfItemCollection  *collection,
	GError           **error
){
	g_autoptr(GPtrArray) all = NULL;
	LfEffectRegistry *registry;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(collection == NULL || LF_IS_ITEM_COLLECTION(collection), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	registry = lf_effect_manager_get_registry(manager);
	all = lf_enchant_get_item_settings(item, registry);
	if (!any_usable(registry, all)) {
		g_autofree gchar *name = NULL;

		name = lf_item_get_name(item);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no power to use", name);
		return FALSE;
	}
	lf_enchant_do_payloads(manager, LF_PAYLOAD_FLAGS_USED, item, collection, NULL, 0);
	return TRUE;
}

gboolean
lf_enchant_is_usable(
	LfItem           *item,
	LfEffectRegistry *registry
){
	g_autoptr(GPtrArray) all = NULL;

	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), FALSE);

	if (!lf_item_is_enchanted(item))
		return FALSE;
	all = lf_enchant_get_item_settings(item, registry);
	return any_usable(registry, all);
}

/*
 * lf_enchant_get_capacity:
 * DFU GetItemEnchantmentPower: the template's points plus the material's
 * share (weapons by material, plate armor by its material; leather,
 * chain and everything else at the base).
 */
gint
lf_enchant_get_capacity(LfItem *item)
{
	const LfItemTemplate *template;
	const EnchantTables *t;
	gdouble multiplier;
	gint material;
	gint base;

	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	template = lf_item_template_table_get_template(lf_item_get_templates(item),
	                                               lf_item_get_template_index(item));
	if (template == NULL)
		return 0;
	t = tables_get();
	base = template->enchantment_points;
	material = lf_item_get_material(item);
	multiplier = 0.0;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS) {
		if (material >= 0 && material < MATERIAL_COUNT)
			multiplier = t->material[material];
	} else if (lf_item_get_group(item) == LF_ITEM_GROUP_ARMOR) {
		if (material >= LF_ITEM_ARMOR_PLATE_BASE &&
		    material < LF_ITEM_ARMOR_PLATE_BASE + MATERIAL_COUNT)
			multiplier = t->material[material - LF_ITEM_ARMOR_PLATE_BASE];
	}
	return base + (gint)floor((gdouble)base * multiplier);
}

/*
 * lf_enchant_get_settings_cost:
 * DFU DaggerfallItemMakerWindow: the points are every chosen
 * enchantment's cost (side effects are negative) except the ones a
 * parent forced; the gold is ten times the powers (positive costs,
 * forced ones included).
 */
void
lf_enchant_get_settings_cost(
	LfEffectRegistry *registry,
	GPtrArray        *settings,
	gint             *out_points,
	gint             *out_gold
){
	gint points;
	gint powers;
	guint i;

	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));
	g_return_if_fail(settings != NULL);

	points = 0;
	powers = 0;
	for (i = 0; i < settings->len; i++) {
		const LfEnchantmentSettings *s;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(settings, i);
		if (s == NULL)
			continue;
		if (s->parent_enchantment == 0)
			points += s->enchant_cost;
		if (s->enchant_cost > 0)
			powers += s->enchant_cost;
	}
	if (out_points != NULL)
		*out_points = points;
	if (out_gold != NULL)
		*out_gold = powers * tables_get()->gold_per_point;
}

/*
 * lf_enchant_apply:
 * DFU SetEnchantments: validated first (keys, classic types, the item's
 * capacity) so a refusal changes nothing; then the enchanted payloads,
 * the unequip (the owner must equip it again so the equip payloads run),
 * the new enchantments (at most ten), identification and the name.
 */
gboolean
lf_enchant_apply(
	LfItem            *item,
	LfEffectRegistry  *registry,
	GPtrArray         *settings,
	const gchar       *name,
	LfEntity          *owner,
	GError           **error
){
	const EnchantTables *t;
	gint points;
	gint capacity;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), FALSE);
	g_return_val_if_fail(settings != NULL, FALSE);
	g_return_val_if_fail(owner == NULL || LF_IS_ENTITY(owner), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	t = tables_get();

	/* --- validate --- */
	if (settings->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "no enchantments to apply");
		return FALSE;
	}
	for (i = 0; i < settings->len; i++) {
		const LfEnchantmentSettings *s;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(settings, i);
		if (s == NULL || s->effect_key == NULL || s->effect_key[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "enchantment %u has no effect key", i);
			return FALSE;
		}
		if ((s->custom_param == NULL || s->custom_param[0] == '\0') &&
		    s->classic_type == LF_ENCHANTMENT_TYPE_NONE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "enchantment %u (%s) is neither classic nor custom", i, s->effect_key);
			return FALSE;
		}
	}
	lf_enchant_get_settings_cost(registry, settings, &points, NULL);
	capacity = lf_enchant_get_capacity(item);
	if (points > capacity) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the item cannot be enchanted beyond its limit (%d of %d points)",
		            points, capacity);
		return FALSE;
	}

	/* --- the enchanted payloads (no user, no target) --- */
	for (i = 0; i < settings->len; i++) {
		const LfEnchantmentSettings *s;
		LfPayloadResult result;
		LfEffect *template;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(settings, i);
		template = lf_effect_registry_get_template(registry, s->effect_key);
		if (template != NULL &&
		    lf_effect_has_payload_flags(template, LF_PAYLOAD_FLAGS_ENCHANTED))
			payload(template, LF_PAYLOAD_FLAGS_ENCHANTED, s, NULL, NULL, item, 0, &result);
	}

	/* --- the owner takes it off with the old enchantments' payloads --- */
	if (owner != NULL && quiet_unequip(owner, item))
		lf_enchant_do_payloads(lf_entity_get_effects(owner), LF_PAYLOAD_FLAGS_UNEQUIPPED,
		                       item, NULL, NULL, 0);

	/* --- the new enchantments --- */
	lf_item_clear_enchantments(item);
	count = 0;
	for (i = 0; i < settings->len && count < (guint)t->max_enchantments; i++, count++) {
		const LfEnchantmentSettings *s;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(settings, i);
		if (s->custom_param != NULL && s->custom_param[0] != '\0')
			lf_item_add_custom_enchantment(item, s->effect_key, s->custom_param);
		else
			lf_item_add_enchantment(item, (gint)s->classic_type, s->classic_param);
	}
	lf_item_set_identified(item, TRUE);
	if (name != NULL && name[0] != '\0')
		lf_item_set_custom_name(item, name);
	return TRUE;
}

/* =========================================================================
 * Enemy weapons (ItemHelper.AssignEnemyStartingEquipment)
 * ========================================================================= */

LfPoison
lf_enchant_poison_enemy_weapon(
	LfEntity *entity,
	gint      mobile_id,
	gint      player_level,
	LfRandom *random
){
	const EnchantTables *t;
	LfEquipTable *equip;
	LfItem *weapon;
	gboolean eligible;
	gint chance;
	gint poison;
	guint i;

	g_return_val_if_fail(LF_IS_ENTITY(entity), LF_POISON_NONE);
	g_return_val_if_fail(LF_IS_RANDOM(random), LF_POISON_NONE);

	t = tables_get();
	if (player_level < t->poison_min_level)
		return LF_POISON_NONE;
	equip = lf_entity_get_equipment(entity);
	weapon = equip != NULL ? lf_equip_table_get_item(equip, LF_EQUIP_SLOT_RIGHT_HAND) : NULL;
	if (weapon == NULL)
		return LF_POISON_NONE;

	/* class enemies and the listed monsters carry poison */
	eligible = lf_entity_get_kind(entity) == LF_ENTITY_KIND_CLASS;
	for (i = 0; !eligible && i < t->poison_mobiles->len; i++)
		eligible = g_array_index(t->poison_mobiles, gint, i) == mobile_id;
	if (!eligible)
		return LF_POISON_NONE;

	chance = mobile_id == t->poison_assassin ? t->poison_assassin_chance : t->poison_chance;
	if (!lf_random_success_roll(random, chance))
		return LF_POISON_NONE;
	poison = lf_random_range(random, t->poison_first, t->poison_last + 1);
	lf_item_set_poison(weapon, (LfPoison)poison);
	return (LfPoison)poison;
}
