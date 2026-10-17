/*
 * lf-item-gear.c - the gear part of LfItem: tier, affixes, sockets, marks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1 (docs/items/tiers.org).  An item carries its gear part
 * only after its first gear change (a roll, a lock, a junk mark): every
 * classic item stays exactly as before, and its saved state has no
 * "gear" key.  The rules that roll and change gear are #LfGear's
 * (src/gear/); this file only keeps the record and the values affixes
 * set on the item itself (value, weight, maximum condition), always
 * recomputed from the values the item had before its first affix, so a
 * reforge never compounds.
 *
 * The saved form (the "gear" a{sv} of lf_item_save_state()):
 *
 *   tier          s      the LfItemTier nick
 *   item-level    i
 *   affixes       a(ssiis)  kind nick, id, param, value, source
 *   sockets       as     "" for an empty socket
 *   legendary     s      "" for none
 *   set           s      "" for none
 *   hone          i
 *   locked, junk, cursed  b
 *   base          (idi)  value, weight, maximum condition before affixes
 *                        (absent until the first affix)
 */

#include "librefall.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

#define MAX_SOCKETS   (3)
#define MAX_HONE      (10)
#define MAX_AFFIXES   (16)
#define MAX_LEVEL     (100)

static void
affix_clear(gpointer data)
{
	LfItemAffixRecord *a;

	a = (LfItemAffixRecord *)data;
	g_free(a->id);
	g_free(a->source);
}

void
lf_item_gear_free(LfItemGear *gear)
{
	guint i;

	if (gear == NULL)
		return;
	for (i = 0; i < gear->affixes->len; i++)
		affix_clear(&g_array_index(gear->affixes, LfItemAffixRecord, i));
	g_array_unref(gear->affixes);
	g_ptr_array_unref(gear->sockets);
	g_free(gear->legendary);
	g_free(gear->set_id);
	g_free(gear);
}

/* --- tier and level --- */

LfItemTier
lf_item_get_tier(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), LF_ITEM_TIER_NONE);

	/* Daggerfall's artifacts are the ladder's ceiling, rolled or not */
	if (lf_item_is_artifact(self))
		return LF_ITEM_TIER_ARTIFACT;
	gear = lf_item_gear_peek(self);
	return gear != NULL ? gear->tier : LF_ITEM_TIER_NONE;
}

void
lf_item_set_tier(
	LfItem     *self,
	LfItemTier  tier
){
	g_return_if_fail(LF_IS_ITEM(self));
	g_return_if_fail((guint)tier < LF_ITEM_TIER_COUNT);

	if (tier == LF_ITEM_TIER_NONE && lf_item_gear_peek(self) == NULL)
		return;
	lf_item_gear_ensure(self)->tier = tier;
}

gint
lf_item_get_item_level(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	gear = lf_item_gear_peek(self);
	return gear != NULL ? gear->item_level : 0;
}

void
lf_item_set_item_level(
	LfItem *self,
	gint    level
){
	g_return_if_fail(LF_IS_ITEM(self));

	lf_item_gear_ensure(self)->item_level = CLAMP(level, 0, MAX_LEVEL);
}

/* --- affixes --- */

guint
lf_item_get_affix_count(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	gear = lf_item_gear_peek(self);
	return gear != NULL ? gear->affixes->len : 0;
}

gboolean
lf_item_get_affix(
	LfItem        *self,
	guint          index,
	LfAffixKind   *out_kind,
	const gchar  **out_id,
	gint          *out_param,
	gint          *out_value,
	const gchar  **out_source
){
	LfItemGear *gear;
	LfItemAffixRecord *a;

	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	gear = lf_item_gear_peek(self);
	if (gear == NULL || index >= gear->affixes->len)
		return FALSE;
	a = &g_array_index(gear->affixes, LfItemAffixRecord, index);
	if (out_kind != NULL)
		*out_kind = a->kind;
	if (out_id != NULL)
		*out_id = a->id;
	if (out_param != NULL)
		*out_param = a->param;
	if (out_value != NULL)
		*out_value = a->value;
	if (out_source != NULL)
		*out_source = a->source;
	return TRUE;
}

/* the item's values before its first affix, recorded once */
static void
record_base(LfItem *self)
{
	LfItemGear *gear;

	gear = lf_item_gear_ensure(self);
	if (gear->has_base)
		return;
	gear->has_base = TRUE;
	gear->base_value = lf_item_get_value(self);
	gear->base_weight = lf_item_get_unit_weight(self);
	gear->base_max_condition = lf_item_get_max_condition(self);
}

void
lf_item_add_affix(
	LfItem      *self,
	LfAffixKind  kind,
	const gchar *id,
	gint         param,
	gint         value,
	const gchar *source
){
	LfItemGear *gear;
	LfItemAffixRecord a;

	g_return_if_fail(LF_IS_ITEM(self));
	g_return_if_fail(id != NULL);

	record_base(self);
	gear = lf_item_gear_ensure(self);
	if (gear->affixes->len >= MAX_AFFIXES) {
		g_warning("item %" G_GUINT64_FORMAT ": more than %d affixes, \"%s\" dropped",
		          lf_item_get_uid(self), MAX_AFFIXES, id);
		return;
	}
	a.kind = kind;
	a.id = g_strdup(id);
	a.param = param;
	a.value = value;
	a.source = g_strdup(source != NULL ? source : "roll");
	g_array_append_val(gear->affixes, a);
	lf_item_refresh_gear(self);
}

guint
lf_item_remove_affixes(
	LfItem      *self,
	const gchar *source
){
	LfItemGear *gear;
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	gear = lf_item_gear_peek(self);
	if (gear == NULL)
		return 0;
	removed = 0;
	for (i = gear->affixes->len; i > 0; i--) {
		LfItemAffixRecord *a;

		a = &g_array_index(gear->affixes, LfItemAffixRecord, i - 1);
		if (source != NULL && g_strcmp0(a->source, source) != 0)
			continue;
		affix_clear(a);
		g_array_remove_index(gear->affixes, i - 1);
		removed++;
	}
	if (removed > 0)
		lf_item_refresh_gear(self);
	return removed;
}

gint
lf_item_get_affix_total(
	LfItem      *self,
	LfAffixKind  kind,
	gint         param
){
	LfItemGear *gear;
	gint total;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	gear = lf_item_gear_peek(self);
	if (gear == NULL)
		return 0;
	total = 0;
	for (i = 0; i < gear->affixes->len; i++) {
		LfItemAffixRecord *a;

		a = &g_array_index(gear->affixes, LfItemAffixRecord, i);
		if (a->kind == kind && (param < 0 || a->param == param))
			total += a->value;
	}
	return total;
}

/*
 * lf_item_refresh_gear:
 * Worth, lightness and durability act on the item itself.  Each is a
 * per cent of the recorded base: worth at least 1 gold for a valued
 * item, lightness at most 90 % (an item never weighs nothing), the
 * condition keeps its share of the new maximum.
 */
void
lf_item_refresh_gear(LfItem *self)
{
	LfItemGear *gear;
	gint worth;
	gint lightness;
	gint durability;
	gint value;
	gint max_condition;
	gint condition;
	gdouble share;

	g_return_if_fail(LF_IS_ITEM(self));

	gear = lf_item_gear_peek(self);
	if (gear == NULL || !gear->has_base)
		return;
	worth = lf_item_get_affix_total(self, LF_AFFIX_KIND_WORTH, -1);
	lightness = CLAMP(lf_item_get_affix_total(self, LF_AFFIX_KIND_LIGHTNESS, -1), -100, 90);
	durability = MAX(-90, lf_item_get_affix_total(self, LF_AFFIX_KIND_DURABILITY, -1));

	value = (gint)floor((gdouble)gear->base_value * (gdouble)(100 + MAX(-100, worth)) / 100.0 + 0.5);
	if (gear->base_value > 0)
		value = MAX(1, value);
	lf_item_set_value(self, value);
	lf_item_set_unit_weight(self, gear->base_weight * (gdouble)(100 - lightness) / 100.0);

	if (gear->base_max_condition > 0) {
		share = lf_item_get_max_condition(self) > 0
		        ? (gdouble)lf_item_get_condition(self) / (gdouble)lf_item_get_max_condition(self)
		        : 1.0;
		max_condition = MAX(1, (gint)floor((gdouble)gear->base_max_condition *
		                                   (gdouble)(100 + durability) / 100.0 + 0.5));
		condition = (gint)floor(share * (gdouble)max_condition + 0.5);
		lf_item_set_max_condition_private(self, max_condition);
		lf_item_set_condition(self, CLAMP(condition, 0, max_condition));
	}
}

gint
lf_item_get_base_value(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	gear = lf_item_gear_peek(self);
	return gear != NULL && gear->has_base ? gear->base_value : lf_item_get_value(self);
}

/* --- sockets --- */

guint
lf_item_get_socket_count(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	gear = lf_item_gear_peek(self);
	return gear != NULL ? gear->sockets->len : 0;
}

void
lf_item_set_socket_count(
	LfItem *self,
	guint   count
){
	LfItemGear *gear;

	g_return_if_fail(LF_IS_ITEM(self));

	count = MIN(count, (guint)MAX_SOCKETS);
	gear = lf_item_gear_ensure(self);
	while (gear->sockets->len > count) {
		g_autofree gchar *source = NULL;
		const gchar *gem;

		gem = (const gchar *)g_ptr_array_index(gear->sockets, gear->sockets->len - 1);
		if (gem[0] != '\0') {
			source = g_strdup_printf("gem:%s", gem);
			lf_item_remove_affixes(self, source);
		}
		g_ptr_array_remove_index(gear->sockets, gear->sockets->len - 1);
	}
	while (gear->sockets->len < count)
		g_ptr_array_add(gear->sockets, g_strdup(""));
}

const gchar *
lf_item_get_socket(
	LfItem *self,
	guint   index
){
	LfItemGear *gear;
	const gchar *gem;

	g_return_val_if_fail(LF_IS_ITEM(self), NULL);

	gear = lf_item_gear_peek(self);
	if (gear == NULL || index >= gear->sockets->len)
		return NULL;
	gem = (const gchar *)g_ptr_array_index(gear->sockets, index);
	return gem[0] != '\0' ? gem : NULL;
}

void
lf_item_set_socket(
	LfItem      *self,
	guint        index,
	const gchar *gem
){
	LfItemGear *gear;

	g_return_if_fail(LF_IS_ITEM(self));

	gear = lf_item_gear_peek(self);
	g_return_if_fail(gear != NULL && index < gear->sockets->len);

	g_free(g_ptr_array_index(gear->sockets, index));
	g_ptr_array_index(gear->sockets, index) = g_strdup(gem != NULL ? gem : "");
}

/* --- records and marks --- */

const gchar *
lf_item_get_legendary(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), NULL);

	gear = lf_item_gear_peek(self);
	return gear != NULL ? gear->legendary : NULL;
}

void
lf_item_set_legendary(
	LfItem      *self,
	const gchar *id
){
	LfItemGear *gear;

	g_return_if_fail(LF_IS_ITEM(self));

	gear = lf_item_gear_ensure(self);
	g_free(gear->legendary);
	gear->legendary = id != NULL && id[0] != '\0' ? g_strdup(id) : NULL;
}

const gchar *
lf_item_get_set_id(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), NULL);

	gear = lf_item_gear_peek(self);
	return gear != NULL ? gear->set_id : NULL;
}

void
lf_item_set_set_id(
	LfItem      *self,
	const gchar *id
){
	LfItemGear *gear;

	g_return_if_fail(LF_IS_ITEM(self));

	gear = lf_item_gear_ensure(self);
	g_free(gear->set_id);
	gear->set_id = id != NULL && id[0] != '\0' ? g_strdup(id) : NULL;
}

gint
lf_item_get_hone(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	gear = lf_item_gear_peek(self);
	return gear != NULL ? gear->hone : 0;
}

void
lf_item_set_hone(
	LfItem *self,
	gint    hone
){
	g_return_if_fail(LF_IS_ITEM(self));

	lf_item_gear_ensure(self)->hone = CLAMP(hone, 0, MAX_HONE);
}

gboolean
lf_item_is_locked(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	gear = lf_item_gear_peek(self);
	return gear != NULL && gear->locked;
}

void
lf_item_set_locked(
	LfItem   *self,
	gboolean  locked
){
	g_return_if_fail(LF_IS_ITEM(self));

	if (!locked && lf_item_gear_peek(self) == NULL)
		return;
	lf_item_gear_ensure(self)->locked = locked;
}

gboolean
lf_item_is_junk(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	gear = lf_item_gear_peek(self);
	if (gear == NULL || gear->locked || lf_item_get_quest_uid(self) != 0 || lf_item_is_artifact(self))
		return FALSE;
	return gear->junk || gear->tier == LF_ITEM_TIER_POOR;
}

void
lf_item_set_junk(
	LfItem   *self,
	gboolean  junk
){
	g_return_if_fail(LF_IS_ITEM(self));

	if (!junk && lf_item_gear_peek(self) == NULL)
		return;
	lf_item_gear_ensure(self)->junk = junk;
}

gboolean
lf_item_is_cursed(LfItem *self)
{
	LfItemGear *gear;

	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	gear = lf_item_gear_peek(self);
	return gear != NULL && gear->cursed;
}

void
lf_item_set_cursed(
	LfItem   *self,
	gboolean  cursed
){
	g_return_if_fail(LF_IS_ITEM(self));

	if (!cursed && lf_item_gear_peek(self) == NULL)
		return;
	lf_item_gear_ensure(self)->cursed = cursed;
}

/* --- combat --- */

gint
lf_item_apply_damage_bonus(
	LfItem *self,
	gint    damage
){
	gint percent;

	g_return_val_if_fail(LF_IS_ITEM(self), damage);

	if (damage <= 0 || lf_item_gear_peek(self) == NULL)
		return damage;
	percent = MAX(-90, lf_item_get_affix_total(self, LF_AFFIX_KIND_DAMAGE, -1));
	damage = (gint)floor((gdouble)damage * (gdouble)(100 + percent) / 100.0 + 0.5);
	return MAX(1, damage + lf_item_get_hone(self));
}

/* --- the saved form --- */

GVariant *
lf_item_gear_save_state(LfItem *self)
{
	LfItemGear *gear;
	GVariantBuilder builder;
	GVariantBuilder affixes;
	GVariantBuilder sockets;
	guint i;

	gear = lf_item_gear_peek(self);
	if (gear == NULL)
		return NULL;
	g_variant_builder_init(&affixes, G_VARIANT_TYPE("a(ssiis)"));
	for (i = 0; i < gear->affixes->len; i++) {
		LfItemAffixRecord *a;

		a = &g_array_index(gear->affixes, LfItemAffixRecord, i);
		g_variant_builder_add(&affixes, "(ssiis)", lf_enum_to_nick(LF_TYPE_AFFIX_KIND, (gint)a->kind),
		                      a->id, a->param, a->value, a->source);
	}
	g_variant_builder_init(&sockets, G_VARIANT_TYPE_STRING_ARRAY);
	for (i = 0; i < gear->sockets->len; i++)
		g_variant_builder_add(&sockets, "s", (const gchar *)g_ptr_array_index(gear->sockets, i));

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "tier",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)gear->tier)));
	g_variant_builder_add(&builder, "{sv}", "item-level", g_variant_new_int32(gear->item_level));
	g_variant_builder_add(&builder, "{sv}", "affixes", g_variant_builder_end(&affixes));
	g_variant_builder_add(&builder, "{sv}", "sockets", g_variant_builder_end(&sockets));
	g_variant_builder_add(&builder, "{sv}", "legendary",
	                      g_variant_new_string(gear->legendary != NULL ? gear->legendary : ""));
	g_variant_builder_add(&builder, "{sv}", "set",
	                      g_variant_new_string(gear->set_id != NULL ? gear->set_id : ""));
	g_variant_builder_add(&builder, "{sv}", "hone", g_variant_new_int32(gear->hone));
	g_variant_builder_add(&builder, "{sv}", "locked", g_variant_new_boolean(gear->locked));
	g_variant_builder_add(&builder, "{sv}", "junk", g_variant_new_boolean(gear->junk));
	g_variant_builder_add(&builder, "{sv}", "cursed", g_variant_new_boolean(gear->cursed));
	if (gear->has_base)
		g_variant_builder_add(&builder, "{sv}", "base",
		                      g_variant_new("(idi)", gear->base_value, gear->base_weight,
		                                    gear->base_max_condition));
	return g_variant_builder_end(&builder);
}

/*
 * lf_item_gear_restore_state:
 * Every field is optional (its default is the classic item's) but a
 * field that is present must be valid: a wrong type, an unknown tier or
 * kind, too many sockets or affixes fail the item.
 */
gboolean
lf_item_gear_restore_state(
	LfItem    *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) affixes = NULL;
	g_autoptr(GVariant) sockets = NULL;
	g_autoptr(GVariant) base = NULL;
	LfItemGear *gear;
	const gchar *tier_nick;
	LfItemTier tier;
	gint item_level;
	gint hone;
	gboolean locked;
	gboolean junk;
	gboolean cursed;
	const gchar *legendary;
	const gchar *set_id;
	GVariantIter iter;
	const gchar *kind_nick;
	const gchar *id;
	const gchar *source;
	gint param;
	gint value;
	gint kind;

	/* --- validate --- */
	tier = LF_ITEM_TIER_NONE;
	if (g_variant_lookup(state, "tier", "&s", &tier_nick) && !lf_item_tier_from_nick(tier_nick, &tier)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item gear: unknown tier \"%s\"", tier_nick);
		return FALSE;
	}
	if (!g_variant_lookup(state, "item-level", "i", &item_level))
		item_level = 0;
	if (!g_variant_lookup(state, "hone", "i", &hone))
		hone = 0;
	if (item_level < 0 || item_level > MAX_LEVEL || hone < 0 || hone > MAX_HONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item gear: item level %d or hone %d out of range", item_level, hone);
		return FALSE;
	}
	if (!g_variant_lookup(state, "locked", "b", &locked))
		locked = FALSE;
	if (!g_variant_lookup(state, "junk", "b", &junk))
		junk = FALSE;
	if (!g_variant_lookup(state, "cursed", "b", &cursed))
		cursed = FALSE;
	if (!g_variant_lookup(state, "legendary", "&s", &legendary))
		legendary = "";
	if (!g_variant_lookup(state, "set", "&s", &set_id))
		set_id = "";
	affixes = g_variant_lookup_value(state, "affixes", G_VARIANT_TYPE("a(ssiis)"));
	sockets = g_variant_lookup_value(state, "sockets", G_VARIANT_TYPE_STRING_ARRAY);
	base = g_variant_lookup_value(state, "base", G_VARIANT_TYPE("(idi)"));
	if ((affixes != NULL && g_variant_n_children(affixes) > MAX_AFFIXES) ||
	    (sockets != NULL && g_variant_n_children(sockets) > MAX_SOCKETS)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item gear: too many affixes or sockets");
		return FALSE;
	}
	if (affixes != NULL) {
		g_variant_iter_init(&iter, affixes);
		while (g_variant_iter_next(&iter, "(&s&sii&s)", &kind_nick, &id, &param, &value, &source)) {
			if (!lf_enum_from_nick(LF_TYPE_AFFIX_KIND, kind_nick, &kind) || id[0] == '\0') {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "item gear: affix \"%s\" of kind \"%s\" is not valid", id, kind_nick);
				return FALSE;
			}
		}
	}
	if (base != NULL) {
		gdouble weight;
		gint b_value;
		gint b_max;

		g_variant_get(base, "(idi)", &b_value, &weight, &b_max);
		if (!isfinite(weight) || weight < 0.0 || b_value < 0 || b_max < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item gear: bad base values");
			return FALSE;
		}
	}

	/* --- apply (the affixes' effect on the item is already in its saved
	 * value, weight and condition: nothing is recomputed) --- */
	gear = lf_item_gear_ensure(self);
	gear->tier = tier;
	gear->item_level = item_level;
	gear->hone = hone;
	gear->locked = locked;
	gear->junk = junk;
	gear->cursed = cursed;
	g_free(gear->legendary);
	gear->legendary = legendary[0] != '\0' ? g_strdup(legendary) : NULL;
	g_free(gear->set_id);
	gear->set_id = set_id[0] != '\0' ? g_strdup(set_id) : NULL;
	if (base != NULL) {
		gear->has_base = TRUE;
		g_variant_get(base, "(idi)", &gear->base_value, &gear->base_weight, &gear->base_max_condition);
	}
	if (affixes != NULL) {
		g_variant_iter_init(&iter, affixes);
		while (g_variant_iter_next(&iter, "(&s&sii&s)", &kind_nick, &id, &param, &value, &source)) {
			LfItemAffixRecord a;

			lf_enum_from_nick(LF_TYPE_AFFIX_KIND, kind_nick, &kind);
			a.kind = (LfAffixKind)kind;
			a.id = g_strdup(id);
			a.param = param;
			a.value = value;
			a.source = g_strdup(source[0] != '\0' ? source : "roll");
			g_array_append_val(gear->affixes, a);
		}
	}
	if (sockets != NULL) {
		const gchar *gem;

		g_variant_iter_init(&iter, sockets);
		while (g_variant_iter_next(&iter, "&s", &gem))
			g_ptr_array_add(gear->sockets, g_strdup(gem));
	}
	return TRUE;
}
