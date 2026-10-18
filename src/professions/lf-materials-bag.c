/*
 * lf-materials-bag.c - the materials bag (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A hash table from material id to one count per tier.  Stacks are
 * enumerated in material id order, tiers ascending, so windows and
 * saves list them the same way every time.
 */

#include "librefall.h"

#include <string.h>

/* one material's counts, indexed by LfItemTier */
typedef struct {
	gint counts[LF_ITEM_TIER_COUNT];
} Counts;

struct _LfMaterialsBag {
	GObject     parent_instance;

	GHashTable *materials;   /* gchar* id -> Counts* (owned) */
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfMaterialsBag, lf_materials_bag, G_TYPE_OBJECT)

static void
lf_materials_bag_finalize(GObject *object)
{
	g_hash_table_unref(LF_MATERIALS_BAG(object)->materials);
	G_OBJECT_CLASS(lf_materials_bag_parent_class)->finalize(object);
}

static void
lf_materials_bag_class_init(LfMaterialsBagClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_materials_bag_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_materials_bag_init(LfMaterialsBag *self)
{
	self->materials = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfMaterialsBag *
lf_materials_bag_new(void)
{
	return (LfMaterialsBag *)g_object_new(LF_TYPE_MATERIALS_BAG, NULL);
}

/* the stored tier: none counts as common; out of range is clamped */
static LfItemTier
stored_tier(LfItemTier tier)
{
	if (tier <= LF_ITEM_TIER_NONE)
		return LF_ITEM_TIER_COMMON;
	if ((gint)tier >= LF_ITEM_TIER_COUNT)
		return LF_ITEM_TIER_ARTIFACT;
	return tier;
}

/* TRUE when no tier holds a unit */
static gboolean
counts_empty(const Counts *counts)
{
	guint i;

	for (i = 0; i < LF_ITEM_TIER_COUNT; i++)
		if (counts->counts[i] > 0)
			return FALSE;
	return TRUE;
}

gint
lf_materials_bag_add(
	LfMaterialsBag *self,
	const gchar    *material,
	LfItemTier      tier,
	gint            delta
){
	Counts *counts;
	gint64 next;
	LfItemTier t;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), 0);
	g_return_val_if_fail(material != NULL && material[0] != '\0', 0);

	t = stored_tier(tier);
	counts = (Counts *)g_hash_table_lookup(self->materials, material);
	if (counts == NULL) {
		if (delta <= 0)
			return 0;
		counts = g_new0(Counts, 1);
		g_hash_table_insert(self->materials, g_strdup(material), counts);
	}
	/* in 64 bits: a huge delta never wraps */
	next = (gint64)counts->counts[t] + (gint64)delta;
	next = CLAMP(next, 0, (gint64)LF_MATERIALS_BAG_MAX_COUNT);
	if ((gint)next == counts->counts[t])
		return (gint)next;
	counts->counts[t] = (gint)next;
	if (counts_empty(counts))
		g_hash_table_remove(self->materials, material);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, material);
	return (gint)next;
}

gint
lf_materials_bag_get_count(
	LfMaterialsBag *self,
	const gchar    *material,
	LfItemTier      tier
){
	const Counts *counts;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), 0);

	if (material == NULL)
		return 0;
	counts = (const Counts *)g_hash_table_lookup(self->materials, material);
	return counts != NULL ? counts->counts[stored_tier(tier)] : 0;
}

gint
lf_materials_bag_get_total(
	LfMaterialsBag *self,
	const gchar    *material
){
	const Counts *counts;
	gint64 total;
	guint i;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), 0);

	if (material == NULL)
		return 0;
	counts = (const Counts *)g_hash_table_lookup(self->materials, material);
	if (counts == NULL)
		return 0;
	total = 0;
	for (i = 0; i < LF_ITEM_TIER_COUNT; i++)
		total += counts->counts[i];
	return (gint)MIN(total, (gint64)G_MAXINT);
}

gboolean
lf_materials_bag_take(
	LfMaterialsBag *self,
	const gchar    *material,
	gint            count,
	gint           *out_tier_sum
){
	g_autofree gchar *id = NULL;
	Counts *counts;
	gint left;
	gint sum;
	gint t;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), FALSE);

	if (out_tier_sum != NULL)
		*out_tier_sum = 0;
	if (material == NULL || count < 1 || lf_materials_bag_get_total(self, material) < count)
		return FALSE;
	counts = (Counts *)g_hash_table_lookup(self->materials, material);

	/* the best units go first: a craft takes what lifts it most */
	left = count;
	sum = 0;
	for (t = LF_ITEM_TIER_COUNT - 1; t >= 0 && left > 0; t--) {
		gint used;

		used = MIN(left, counts->counts[t]);
		counts->counts[t] -= used;
		left -= used;
		sum += used * t;
	}
	id = g_strdup(material);
	if (counts_empty(counts))
		g_hash_table_remove(self->materials, material);
	if (out_tier_sum != NULL)
		*out_tier_sum = sum;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, id);
	return TRUE;
}

gchar **
lf_materials_bag_get_materials(LfMaterialsBag *self)
{
	g_autofree gpointer *keys = NULL;
	GPtrArray *ids;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), NULL);

	keys = g_hash_table_get_keys_as_array(self->materials, &n);
	ids = g_ptr_array_new();
	for (i = 0; i < n; i++)
		g_ptr_array_add(ids, g_strdup((const gchar *)keys[i]));
	g_ptr_array_sort_values(ids, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(ids, NULL);
	return (gchar **)g_ptr_array_free(ids, FALSE);
}

guint
lf_materials_bag_get_stack_count(LfMaterialsBag *self)
{
	GHashTableIter iter;
	gpointer value;
	guint stacks;
	guint i;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), 0);

	stacks = 0;
	g_hash_table_iter_init(&iter, self->materials);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		for (i = 0; i < LF_ITEM_TIER_COUNT; i++)
			stacks += ((const Counts *)value)->counts[i] > 0 ? 1 : 0;
	return stacks;
}

gboolean
lf_materials_bag_get_stack(
	LfMaterialsBag  *self,
	guint            index,
	const gchar    **out_material,
	LfItemTier      *out_tier,
	gint            *out_count
){
	g_auto(GStrv) ids = NULL;
	guint seen;
	guint i;
	guint t;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), FALSE);

	/* walk materials in id order, tiers ascending */
	ids = lf_materials_bag_get_materials(self);
	seen = 0;
	for (i = 0; ids[i] != NULL; i++) {
		gpointer key;
		gpointer value;

		if (!g_hash_table_lookup_extended(self->materials, ids[i], &key, &value))
			continue;
		for (t = 0; t < LF_ITEM_TIER_COUNT; t++) {
			if (((const Counts *)value)->counts[t] <= 0)
				continue;
			if (seen == index) {
				/* the table's key outlives the strv */
				if (out_material != NULL)
					*out_material = (const gchar *)key;
				if (out_tier != NULL)
					*out_tier = (LfItemTier)t;
				if (out_count != NULL)
					*out_count = ((const Counts *)value)->counts[t];
				return TRUE;
			}
			seen++;
		}
	}
	return FALSE;
}

void
lf_materials_bag_clear(LfMaterialsBag *self)
{
	g_return_if_fail(LF_IS_MATERIALS_BAG(self));

	if (g_hash_table_size(self->materials) == 0)
		return;
	g_hash_table_remove_all(self->materials);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, "");
}

GVariant *
lf_materials_bag_save_state(LfMaterialsBag *self)
{
	GVariantBuilder builder;
	const gchar *material;
	LfItemTier tier;
	gint count;
	guint i;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ssi)"));
	for (i = 0; lf_materials_bag_get_stack(self, i, &material, &tier, &count); i++)
		g_variant_builder_add(&builder, "(ssi)", material, lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier),
		                      count);
	return g_variant_builder_end(&builder);
}

gboolean
lf_materials_bag_restore_state(
	LfMaterialsBag  *self,
	GVariant        *state,
	GError         **error
){
	g_autoptr(GHashTable) next = NULL;
	GVariantIter iter;
	const gchar *material;
	const gchar *nick;
	gint count;

	g_return_val_if_fail(LF_IS_MATERIALS_BAG(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("a(ssi)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "materials bag: the state is not a(ssi) but %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}

	/* --- check everything into a new table first --- */
	next = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "(&s&si)", &material, &nick, &count)) {
		Counts *counts;
		gint tier;

		if (material[0] == '\0' || !lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &tier) ||
		    tier == LF_ITEM_TIER_NONE || count < 0 || count > LF_MATERIALS_BAG_MAX_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "materials bag: bad stack \"%s\" (%s) x %d", material, nick, count);
			return FALSE;
		}
		if (count == 0)
			continue;
		counts = (Counts *)g_hash_table_lookup(next, material);
		if (counts == NULL) {
			counts = g_new0(Counts, 1);
			g_hash_table_insert(next, g_strdup(material), counts);
		}
		if (counts->counts[tier] != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "materials bag: stack \"%s\" (%s) twice",
			            material, nick);
			return FALSE;
		}
		counts->counts[tier] = count;
	}

	/* --- then swap it in --- */
	g_hash_table_unref(self->materials);
	self->materials = g_steal_pointer(&next);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, "");
	return TRUE;
}
