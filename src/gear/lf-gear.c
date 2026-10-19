/*
 * lf-gear.c - gear tiers: rolling, the codex, drought protection, services
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1 (docs/items/tiers.org).  The roll is our own, its shape
 * re-derived from the behaviour of Daggerfall Online's loot rarity
 * ladder (MIT; docs/licenses.org): the source decides the odds (a foe's
 * level, a dungeon's grade, a boss), never the player's level; luck
 * multiplies; affixes are plain numbers banded by tier.
 *
 * Attached to a session the gear state listens to:
 *
 *   loot-generated   rolls the pile's or body's items (loot.tiers), adds
 *                    the creature theme's drops first
 *   item-picked-up   the codex, the pickup banner (#LfGear::banner)
 *   inventory-changed, magic-round, load
 *                    the fold of worn affixes and set bonuses
 *   new-game         forgets the character's gear state
 */

#include "librefall.h"
#include "gear/lf-gear-private.h"
#include "items/lf-items-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define GEAR_DATA_KEY     "lf-gear"
#define APPLIED_DATA_KEY  "lf-gear-applied"
#define GEAR_HOOK_OWNER   "gear"
#define GEAR_PRIORITY     (-1000)    /* tiers roll before mods see the loot */

enum {
	HOOK_GENERATED,
	HOOK_PICKED_UP,
	HOOK_INVENTORY,
	HOOK_MAGIC_ROUND,
	HOOK_LOAD,
	HOOK_NEW_GAME,
	N_HOOKS
};

enum {
	SIGNAL_ITEM_ROLLED,
	SIGNAL_CODEX_CHANGED,
	SIGNAL_BANNER,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfGear {
	GObject       parent_instance;

	LfGearTable  *table;          /* owned */
	LfSession    *session;        /* weak pointer, nullable */
	LfHookBus    *hooks;          /* owned, nullable */
	gchar        *owner;
	guint         hook_ids[N_HOOKS];
	gboolean      enabled;        /* without a session */

	guint         drought;
	guint         codex[LF_ITEM_TIER_COUNT];
	GPtrArray    *legendaries;    /* gchar *, in the order found */
	GHashTable   *materials;      /* name -> GINT_TO_POINTER(count) */
	gint          essence;
	LfMaterialsBag *bag;          /* M13: the materials bag (owned), nullable */
};

G_DEFINE_FINAL_TYPE(LfGear, lf_gear, G_TYPE_OBJECT)

/* the modifiers merged into an entity last time (object data of it) */
typedef struct {
	gint stats[LF_ATTRIBUTE_COUNT];
	gint skills[LF_SKILL_COUNT];
	gint resist[LF_RESIST_ELEMENT_COUNT];
} Applied;

/* --- lifetime --- */

static void
lf_gear_dispose(GObject *object)
{
	LfGear *self;
	guint i;

	self = LF_GEAR(object);
	if (self->hooks != NULL) {
		for (i = 0; i < N_HOOKS; i++) {
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
			self->hook_ids[i] = 0;
		}
	}
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->table);
	G_OBJECT_CLASS(lf_gear_parent_class)->dispose(object);
}

static void
lf_gear_finalize(GObject *object)
{
	LfGear *self;

	self = LF_GEAR(object);
	g_ptr_array_unref(self->legendaries);
	g_hash_table_unref(self->materials);
	g_clear_object(&self->bag);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_gear_parent_class)->finalize(object);
}

static void
lf_gear_class_init(LfGearClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_gear_dispose;
	object_class->finalize = lf_gear_finalize;

	/**
	 * LfGear::item-rolled:
	 * @self: the gear state
	 * @item: the item that took a tier
	 *
	 * Emitted after lf_gear_apply_tier() made a piece.
	 */
	signals[SIGNAL_ITEM_ROLLED] = g_signal_new("item-rolled", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ITEM);

	/**
	 * LfGear::codex-changed:
	 * @self: the gear state
	 *
	 * The loot codex recorded a piece, or was restored or reset.
	 */
	signals[SIGNAL_CODEX_CHANGED] = g_signal_new("codex-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LfGear::banner:
	 * @self: the gear state
	 * @item: the piece picked up
	 *
	 * The player picked up a rare or better piece while loot.banners is
	 * on: the HUD shows its banner.
	 */
	signals[SIGNAL_BANNER] = g_signal_new("banner", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ITEM);
}

static void
lf_gear_init(LfGear *self)
{
	self->enabled = TRUE;
	self->legendaries = g_ptr_array_new_with_free_func(g_free);
	self->materials = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

LfGear *
lf_gear_new(LfGearTable *table)
{
	LfGear *self;

	g_return_val_if_fail(table == NULL || LF_IS_GEAR_TABLE(table), NULL);

	if (table == NULL)
		table = lf_gear_table_get_default();
	g_return_val_if_fail(table != NULL, NULL);
	self = (LfGear *)g_object_new(LF_TYPE_GEAR, NULL);
	self->table = (LfGearTable *)g_object_ref(table);
	return self;
}

LfGearTable *
lf_gear_get_table(LfGear *self)
{
	g_return_val_if_fail(LF_IS_GEAR(self), NULL);
	return self->table;
}

/* an option of the session's configuration, @fallback without one */
static gboolean
option(
	LfGear      *self,
	const gchar *key,
	gboolean     fallback
){
	gboolean value;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return fallback;
	value = fallback;
	g_object_get(lf_session_get_config(self->session), key, &value, NULL);
	return value;
}

gboolean
lf_gear_is_enabled(LfGear *self)
{
	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);

	if (self->session != NULL)
		return option(self, "loot-tiers", FALSE);
	return self->enabled;
}

void
lf_gear_set_enabled(
	LfGear   *self,
	gboolean  enabled
){
	g_return_if_fail(LF_IS_GEAR(self));
	self->enabled = enabled;
}

/* --- small helpers --- */

static const LfGearData *
data_of(LfGear *self)
{
	return lf_gear_table_get_data(self->table);
}

static gboolean
group_in(
	guint32 groups,
	gint    group
){
	return group >= 0 && group < 32 && (groups & (1u << group)) != 0;
}

/* the band of affix words and ranges of a tier */
static guint
band_of(LfItemTier tier)
{
	if (tier <= LF_ITEM_TIER_UNCOMMON)
		return 0;
	if (tier == LF_ITEM_TIER_RARE)
		return 1;
	return 2;
}

/* the item is worn by its owner */
static gboolean
is_worn(
	LfEntity *entity,
	LfItem   *item
){
	return lf_equip_table_get_slot(lf_entity_get_equipment(entity), item) != LF_EQUIP_SLOT_NONE;
}

/* pays @gold; LF_ERROR_NOT_ALLOWED when short */
static gboolean
pay(
	LfEntity  *player,
	gint       gold,
	GError   **error
){
	if (gold <= 0)
		return TRUE;
	if (lf_entity_get_gold(player) < gold) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You need %d gold for that.", gold);
		return FALSE;
	}
	lf_entity_set_gold(player, lf_entity_get_gold(player) - gold);
	return TRUE;
}

/* the item is the player's: carried */
static gboolean
require_carried(
	LfEntity  *player,
	LfItem    *item,
	GError   **error
){
	if (!lf_item_collection_contains(lf_entity_get_items(player), item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not carry that.");
		return FALSE;
	}
	return TRUE;
}

/* what destroying services ask: carried, not worn, not locked, tiered */
static gboolean
require_breakable(
	LfEntity  *player,
	LfItem    *item,
	GError   **error
){
	LfItemTier tier;

	if (!require_carried(player, item, error) || !lf_gear_can_part_with(item, error))
		return FALSE;
	if (is_worn(player, item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Take it off first.");
		return FALSE;
	}
	tier = lf_item_get_tier(item);
	if (tier == LF_ITEM_TIER_NONE || tier == LF_ITEM_TIER_ARTIFACT ||
	    lf_item_get_quest_uid(item) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That cannot be broken down.");
		return FALSE;
	}
	return TRUE;
}

/* --- rolling --- */

/* the luck multiplier: 1 + (Luck - 50) / 100, 0.5 .. 1.5 */
static gdouble
luck_multiplier(gint luck)
{
	return CLAMP(1.0 + ((gdouble)luck - 50.0) / 100.0, 0.5, 1.5);
}

gint
lf_gear_get_drought_bonus(LfGear *self)
{
	const LfGearData *d;

	g_return_val_if_fail(LF_IS_GEAR(self), 0);

	d = data_of(self);
	if (!option(self, "loot-drought-protection", TRUE) || self->drought <= (guint)d->drought_after)
		return 0;
	return MIN(d->drought_max, (gint)(self->drought - (guint)d->drought_after) * d->drought_step);
}

/* the four nested thresholds (uncommon .. legendary), per mille */
static void
thresholds(
	LfGear       *self,
	gint          source_level,
	LfGearSource  source,
	const gchar  *theme,
	gint          luck,
	gdouble      *out
){
	const LfGearData *d;
	const LfGearTheme *t;
	gdouble multiplier;
	gint drought;
	LfItemTier tier;

	d = data_of(self);
	multiplier = (gdouble)d->source_multiplier[CLAMP((gint)source, 0, 3)] / 100.0;
	t = lf_gear_table_find_theme(self->table, theme);
	if (t != NULL)
		multiplier *= (gdouble)t->multiplier / 100.0;
	multiplier *= luck_multiplier(luck);
	drought = lf_gear_get_drought_bonus(self);
	for (tier = LF_ITEM_TIER_UNCOMMON; tier <= LF_ITEM_TIER_LEGENDARY; tier++) {
		const LfGearTier *gt;
		gdouble v;

		gt = &d->tiers[tier];
		v = MIN(gt->cap, gt->base + gt->per_level * (gdouble)MAX(source_level, 0)) * multiplier;
		/* drought protection: all of it to uncommon, half to rare, a
		 * quarter to epic */
		if (tier == LF_ITEM_TIER_UNCOMMON)
			v += (gdouble)drought;
		else if (tier == LF_ITEM_TIER_RARE)
			v += (gdouble)drought / 2.0;
		else if (tier == LF_ITEM_TIER_EPIC)
			v += (gdouble)drought / 4.0;
		out[tier - LF_ITEM_TIER_UNCOMMON] = CLAMP(v, 0.0, 1000.0);
	}
	/* nested: a better tier never claims more of the draw than a worse */
	for (tier = LF_ITEM_TIER_RARE; tier <= LF_ITEM_TIER_LEGENDARY; tier++) {
		guint i;

		i = tier - LF_ITEM_TIER_UNCOMMON;
		out[i] = MIN(out[i], out[i - 1]);
	}
}

gint
lf_gear_get_tier_threshold(
	LfGear       *self,
	LfItemTier    tier,
	gint          source_level,
	LfGearSource  source,
	const gchar  *theme,
	gint          luck
){
	gdouble t[4];

	g_return_val_if_fail(LF_IS_GEAR(self), 0);
	g_return_val_if_fail(tier >= LF_ITEM_TIER_UNCOMMON && tier <= LF_ITEM_TIER_LEGENDARY, 0);

	thresholds(self, source_level, source, theme, luck, t);
	return (gint)floor(t[tier - LF_ITEM_TIER_UNCOMMON] + 0.5);
}

LfItemTier
lf_gear_roll_tier(
	LfGear       *self,
	gint          source_level,
	LfGearSource  source,
	const gchar  *theme,
	gint          luck,
	LfRandom     *random
){
	const LfGearData *d;
	gdouble t[4];
	gdouble draw;
	LfItemTier tier;
	gint poor;

	g_return_val_if_fail(LF_IS_GEAR(self), LF_ITEM_TIER_COMMON);
	g_return_val_if_fail(LF_IS_RANDOM(random), LF_ITEM_TIER_COMMON);

	d = data_of(self);
	thresholds(self, source_level, source, theme, luck, t);
	draw = (gdouble)lf_random_range(random, 0, 1000);
	if (draw < t[3])
		tier = LF_ITEM_TIER_LEGENDARY;
	else if (draw < t[2])
		tier = LF_ITEM_TIER_EPIC;
	else if (draw < t[1])
		tier = LF_ITEM_TIER_RARE;
	else if (draw < t[0])
		tier = LF_ITEM_TIER_UNCOMMON;
	else {
		poor = MAX(d->poor_floor, d->poor_chance - d->poor_per_level * MAX(source_level, 0));
		tier = lf_random_range(random, 0, 1000) < poor ? LF_ITEM_TIER_POOR : LF_ITEM_TIER_COMMON;
	}
	if (tier >= LF_ITEM_TIER_UNCOMMON)
		self->drought = 0;
	else
		self->drought++;
	return tier;
}

gboolean
lf_gear_is_eligible(
	LfGear *self,
	LfItem *item
){
	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (lf_item_get_tier(item) != LF_ITEM_TIER_NONE || lf_item_is_artifact(item) ||
	    lf_item_is_enchanted(item) || lf_item_get_quest_uid(item) != 0)
		return FALSE;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS &&
	    lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_ARROW)
		return FALSE;
	return group_in(data_of(self)->eligible, (gint)lf_item_get_group(item));
}

/* an affix value of a band, scaled by the item level */
static gint
scaled_value(
	LfGear   *self,
	gint      lo,
	gint      hi,
	gint      item_level,
	LfRandom *random
){
	gint value;

	value = lf_random_range_inclusive(random, lo, hi);
	value = (gint)floor((gdouble)value * (1000.0 + (gdouble)data_of(self)->level_scale *
	                                      (gdouble)item_level) / 1000.0 + 0.5);
	return MAX(1, value);
}

/* TRUE when the item already carries a rolled affix of @a's id or kind+param */
static gboolean
affix_taken(
	LfItem            *item,
	const LfGearAffix *a
){
	guint i;

	for (i = 0; i < lf_item_get_affix_count(item); i++) {
		LfAffixKind kind;
		const gchar *id;
		const gchar *source;
		gint param;

		lf_item_get_affix(item, i, &kind, &id, &param, NULL, &source);
		if (g_strcmp0(source, "roll") != 0 && g_strcmp0(source, "legendary") != 0)
			continue;
		if (g_strcmp0(id, a->id) == 0 || (kind == a->kind && param == a->param))
			return TRUE;
	}
	return FALSE;
}

/* the item has a rolled affix in the prefix (or suffix) slot */
static gboolean
has_slot(
	LfGear   *self,
	LfItem   *item,
	gboolean  prefix
){
	guint i;

	for (i = 0; i < lf_item_get_affix_count(item); i++) {
		const LfGearAffix *a;
		const gchar *id;
		const gchar *source;

		lf_item_get_affix(item, i, NULL, &id, NULL, NULL, &source);
		if (g_strcmp0(source, "roll") != 0)
			continue;
		a = lf_gear_table_find_affix(self->table, id);
		if (a != NULL && a->prefix == prefix)
			return TRUE;
	}
	return FALSE;
}

/*
 * roll_affixes:
 * @count affixes from the pool of the item's group: no id or kind and
 * parameter twice; the first leans to the group's own number half the
 * time (a weapon's damage, a piece of armour's armour); two or more
 * always hold a prefix and a suffix when the pool has both.
 */
static void
roll_affixes(
	LfGear     *self,
	LfItem     *item,
	LfItemTier  tier,
	gint        count,
	gint        item_level,
	LfRandom   *random
){
	const LfGearData *d;
	g_autoptr(GPtrArray) pool = NULL;
	LfAffixKind own;
	gint group;
	gint n;
	guint i;

	d = data_of(self);
	group = (gint)lf_item_get_group(item);
	own = group == LF_ITEM_GROUP_WEAPONS ? LF_AFFIX_KIND_DAMAGE : LF_AFFIX_KIND_ARMOR;
	pool = g_ptr_array_new();
	for (n = 0; n < count; n++) {
		gboolean need_prefix;
		gboolean need_suffix;
		gboolean lean;
		const LfGearAffix *pick;
		guint band;

		need_prefix = count >= 2 && n == count - 1 && !has_slot(self, item, TRUE);
		need_suffix = count >= 2 && n == count - 1 && !has_slot(self, item, FALSE);
		lean = n == 0 && lf_random_range(random, 0, 2) == 0;
		g_ptr_array_set_size(pool, 0);
		for (i = 0; i < d->affixes->len; i++) {
			const LfGearAffix *a;

			a = (const LfGearAffix *)g_ptr_array_index(d->affixes, i);
			if (!group_in(a->groups, group) || affix_taken(item, a))
				continue;
			if (need_prefix && !a->prefix)
				continue;
			if (need_suffix && !need_prefix && a->prefix)
				continue;
			if (lean && a->kind != own)
				continue;
			g_ptr_array_add(pool, (gpointer)a);
		}
		/* the lean found nothing (jewellery has no armour): any affix */
		if (pool->len == 0 && lean) {
			for (i = 0; i < d->affixes->len; i++) {
				const LfGearAffix *a;

				a = (const LfGearAffix *)g_ptr_array_index(d->affixes, i);
				if (group_in(a->groups, group) && !affix_taken(item, a))
					g_ptr_array_add(pool, (gpointer)a);
			}
		}
		if (pool->len == 0)
			break;
		pick = (const LfGearAffix *)g_ptr_array_index(pool, lf_random_range(random, 0, (gint)pool->len));
		band = band_of(tier);
		lf_item_add_affix(item, pick->kind, pick->id, pick->param,
		                  scaled_value(self, pick->lo[band], pick->hi[band], item_level, random), "roll");
	}
}

/* the item's own name with its material, ignoring custom names */
static gchar *
plain_name(LfItem *item)
{
	g_autofree gchar *custom = NULL;
	gboolean identified;
	gchar *name;

	custom = g_strdup(lf_item_get_custom_name(item));
	identified = lf_item_is_identified(item);
	lf_item_set_custom_name(item, NULL);
	lf_item_set_identified(item, TRUE);
	name = lf_item_get_name(item);
	lf_item_set_identified(item, identified);
	lf_item_set_custom_name(item, custom);
	return name;
}

/* the word of the first rolled affix in a slot, or NULL */
static const gchar *
slot_word(
	LfGear     *self,
	LfItem     *item,
	LfItemTier  tier,
	gboolean    prefix
){
	guint i;

	for (i = 0; i < lf_item_get_affix_count(item); i++) {
		const LfGearAffix *a;
		const gchar *id;
		const gchar *source;

		lf_item_get_affix(item, i, NULL, &id, NULL, NULL, &source);
		if (g_strcmp0(source, "roll") != 0)
			continue;
		a = lf_gear_table_find_affix(self->table, id);
		if (a != NULL && a->prefix == prefix)
			return a->words[band_of(tier)];
	}
	return NULL;
}

/* the curse's word, or NULL */
static const gchar *
curse_word(
	LfGear *self,
	LfItem *item
){
	const LfGearData *d;
	guint i;
	guint c;

	d = data_of(self);
	for (i = 0; i < lf_item_get_affix_count(item); i++) {
		const gchar *id;
		const gchar *source;

		lf_item_get_affix(item, i, NULL, &id, NULL, NULL, &source);
		if (g_strcmp0(source, "curse") != 0)
			continue;
		for (c = 0; c < d->curses->len; c++) {
			const LfGearCurse *curse;

			curse = (const LfGearCurse *)g_ptr_array_index(d->curses, c);
			if (g_strcmp0(curse->id, id) == 0)
				return curse->word;
		}
	}
	return NULL;
}

/*
 * compose_name:
 * poor: a poor word before the plain name; uncommon .. epic: the curse's
 * word, the first prefix's word, the plain name, the first suffix's
 * word; legendary: the record's name; common: the plain name.  The
 * poor word is kept in the name already given (reforge renames).
 */
static void
compose_name(
	LfGear      *self,
	LfItem      *item,
	const gchar *poor_word
){
	g_autofree gchar *plain = NULL;
	const LfGearLegendary *legendary;
	LfItemTier tier;
	GString *name;
	const gchar *word;

	tier = lf_item_get_tier(item);
	legendary = lf_gear_table_find_legendary(self->table, lf_item_get_legendary(item));
	if (legendary != NULL) {
		lf_item_set_custom_name(item, legendary->name);
		return;
	}
	plain = plain_name(item);
	name = g_string_new(NULL);
	if (tier == LF_ITEM_TIER_POOR && poor_word != NULL)
		g_string_append_printf(name, "%s ", poor_word);
	if (tier >= LF_ITEM_TIER_UNCOMMON) {
		word = curse_word(self, item);
		if (word != NULL)
			g_string_append_printf(name, "%s ", word);
		word = slot_word(self, item, tier, TRUE);
		if (word != NULL)
			g_string_append_printf(name, "%s ", word);
	}
	g_string_append(name, plain);
	if (tier >= LF_ITEM_TIER_UNCOMMON) {
		word = slot_word(self, item, tier, FALSE);
		if (word != NULL)
			g_string_append_printf(name, " %s", word);
	}
	if (strcmp(name->str, plain) == 0)
		lf_item_set_custom_name(item, NULL);
	else
		lf_item_set_custom_name(item, name->str);
	g_string_free(name, TRUE);
}

/* a random legendary record for the item's group, or NULL */
static const LfGearLegendary *
pick_legendary(
	LfGear   *self,
	LfItem   *item,
	LfRandom *random
){
	const LfGearData *d;
	g_autoptr(GPtrArray) pool = NULL;
	guint i;

	d = data_of(self);
	pool = g_ptr_array_new();
	for (i = 0; i < d->legendaries->len; i++) {
		const LfGearLegendary *l;

		l = (const LfGearLegendary *)g_ptr_array_index(d->legendaries, i);
		if (group_in(l->groups, (gint)lf_item_get_group(item)))
			g_ptr_array_add(pool, (gpointer)l);
	}
	if (pool->len == 0)
		return NULL;
	return (const LfGearLegendary *)g_ptr_array_index(pool, lf_random_range(random, 0, (gint)pool->len));
}

/* gives @item a legendary record's affixes, powers and name */
static void
make_legendary(
	LfGear                *self,
	LfItem                *item,
	const LfGearLegendary *record
){
	guint i;

	for (i = 0; i < record->affixes->len; i++) {
		const LfGearFixedAffix *fixed;

		fixed = &g_array_index(record->affixes, LfGearFixedAffix, i);
		lf_item_add_affix(item, fixed->affix->kind, fixed->affix->id, fixed->affix->param,
		                  fixed->value, "legendary");
	}
	for (i = 0; i + 1 < record->powers->len; i += 2)
		lf_item_add_enchantment(item, g_array_index(record->powers, gint, i),
		                        g_array_index(record->powers, gint, i + 1));
	lf_item_set_legendary(item, record->id);
	(void)self;
}

/* adds a random curse fit for the item's group */
static void
add_curse(
	LfGear   *self,
	LfItem   *item,
	LfRandom *random
){
	const LfGearData *d;
	g_autoptr(GPtrArray) pool = NULL;
	const LfGearCurse *curse;
	guint i;

	d = data_of(self);
	pool = g_ptr_array_new();
	for (i = 0; i < d->curses->len; i++) {
		const LfGearCurse *c;

		c = (const LfGearCurse *)g_ptr_array_index(d->curses, i);
		if (c->groups == 0 || group_in(c->groups, (gint)lf_item_get_group(item)))
			g_ptr_array_add(pool, (gpointer)c);
	}
	if (pool->len == 0)
		return;
	curse = (const LfGearCurse *)g_ptr_array_index(pool, lf_random_range(random, 0, (gint)pool->len));
	lf_item_add_affix(item, curse->kind, curse->id, curse->param,
	                  lf_random_range_inclusive(random, curse->lo, curse->hi), "curse");
	lf_item_set_cursed(item, TRUE);
}

gboolean
lf_gear_apply_tier(
	LfGear     *self,
	LfItem     *item,
	LfItemTier  tier,
	gint        item_level,
	LfRandom   *random
){
	const LfGearData *d;
	const LfGearTier *gt;
	const LfGearLegendary *legendary;
	const gchar *poor_word;
	gint count;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);
	g_return_val_if_fail(tier >= LF_ITEM_TIER_POOR && tier <= LF_ITEM_TIER_LEGENDARY, FALSE);

	if (!lf_gear_is_eligible(self, item))
		return FALSE;
	d = data_of(self);
	item_level = CLAMP(item_level, 1, 100);

	/* --- a legendary needs a record of the group --- */
	legendary = NULL;
	if (tier == LF_ITEM_TIER_LEGENDARY) {
		legendary = pick_legendary(self, item, random);
		if (legendary == NULL)
			tier = LF_ITEM_TIER_EPIC;
	}
	gt = &d->tiers[tier];
	lf_item_set_tier(item, tier);
	lf_item_set_item_level(item, item_level);

	/* --- what the tier itself gives: worth, a poor piece's wear --- */
	if (gt->worth != 0)
		lf_item_add_affix(item, LF_AFFIX_KIND_WORTH, "tier", -1, gt->worth, "tier");
	if (gt->durability != 0)
		lf_item_add_affix(item, LF_AFFIX_KIND_DURABILITY, "tier", -1, gt->durability, "tier");

	/* --- affixes, or the record's --- */
	if (legendary != NULL)
		make_legendary(self, item, legendary);
	else if (gt->affixes_max > 0) {
		count = lf_random_range_inclusive(random, gt->affixes_min, gt->affixes_max);
		roll_affixes(self, item, tier, count, item_level, random);
	}

	/* --- sockets, a set, a curse --- */
	if (gt->sockets_max > 0 && lf_random_range(random, 0, 1000) < gt->socket_chance)
		lf_item_set_socket_count(item, (guint)lf_random_range_inclusive(random, MAX(1, gt->sockets_min),
		                                                                gt->sockets_max));
	if (tier == LF_ITEM_TIER_EPIC && d->sets->len > 0 && lf_random_range(random, 0, 1000) < d->set_chance) {
		g_autoptr(GPtrArray) pool = NULL;
		guint i;

		pool = g_ptr_array_new();
		for (i = 0; i < d->sets->len; i++) {
			const LfGearSet *s;

			s = (const LfGearSet *)g_ptr_array_index(d->sets, i);
			if (group_in(s->groups, (gint)lf_item_get_group(item)))
				g_ptr_array_add(pool, (gpointer)s);
		}
		if (pool->len > 0)
			lf_item_set_set_id(item, ((const LfGearSet *)g_ptr_array_index(pool,
			                         lf_random_range(random, 0, (gint)pool->len)))->id);
	}
	if (tier >= LF_ITEM_TIER_UNCOMMON && tier <= LF_ITEM_TIER_EPIC && option(self, "loot-curses", TRUE) &&
	    lf_random_range(random, 0, 1000) < d->curse_chance)
		add_curse(self, item, random);

	/* --- the name, identification --- */
	poor_word = NULL;
	if (tier == LF_ITEM_TIER_POOR && d->poor_words->len > 0)
		poor_word = (const gchar *)g_ptr_array_index(d->poor_words,
		                                             lf_random_range(random, 0, (gint)d->poor_words->len));
	compose_name(self, item, poor_word);
	if (tier >= LF_ITEM_TIER_RARE && option(self, "loot-unidentified", TRUE))
		lf_item_set_identified(item, FALSE);
	g_signal_emit(self, signals[SIGNAL_ITEM_ROLLED], 0, item);
	return TRUE;
}

/* the item level through formula-loot-level (field "source" = "gear") */
static gint
item_level_for(
	LfItemTier tier,
	gint       source_level,
	const LfGearData *d
){
	LfHookEvent *event;
	gint level;

	level = CLAMP(MAX(source_level, 1) + d->tiers[tier].level_offset, 1, 100);
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_LOOT_LEVEL);
	if (event != NULL) {
		lf_hook_event_set_string(event, "source", "gear");
		lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
		/* finish once: it consumes the event (CLAMP() evaluates its argument more than once) */
		level = lf_formula_hooks_finish_int(event, level);
		level = CLAMP(level, 1, 100);
	}
	return level;
}

gboolean
lf_gear_roll_item(
	LfGear       *self,
	LfItem       *item,
	gint          source_level,
	LfGearSource  source,
	const gchar  *theme,
	gint          luck,
	LfRandom     *random
){
	const LfGearData *d;
	LfItemTier tier;
	gint item_level;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	d = data_of(self);
	/* Daggerfall's own magic items are the rare tier as they are */
	if (lf_item_get_tier(item) == LF_ITEM_TIER_NONE && lf_item_is_enchanted(item) &&
	    !lf_item_is_artifact(item) && lf_item_get_quest_uid(item) == 0 &&
	    group_in(d->eligible, (gint)lf_item_get_group(item))) {
		lf_item_set_tier(item, LF_ITEM_TIER_RARE);
		lf_item_set_item_level(item, item_level_for(LF_ITEM_TIER_RARE, source_level, d));
		g_signal_emit(self, signals[SIGNAL_ITEM_ROLLED], 0, item);
		return TRUE;
	}
	if (!lf_gear_is_eligible(self, item))
		return FALSE;

	tier = lf_gear_roll_tier(self, source_level, source, theme, luck, random);
	item_level = item_level_for(tier, source_level, d);

	/* loot-tier: a mod may change the tier and the item level */
	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;
		const gchar *nick;
		LfItemTier changed;

		event = lf_hook_event_new(LF_HOOK_LOOT_TIER);
		lf_hook_event_set_subject(event, G_OBJECT(item));
		lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
		lf_hook_event_set_int(event, "item-level", item_level);
		lf_hook_event_set_string(event, "source", lf_enum_to_nick(LF_TYPE_GEAR_SOURCE, (gint)source));
		lf_hook_event_set_int(event, "level", source_level);
		lf_hook_event_set_string(event, "theme", theme != NULL ? theme : "");
		lf_hook_event_set_int(event, "drought", (gint64)self->drought);
		lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
		lf_hook_bus_emit(self->hooks, event);
		nick = lf_hook_event_get_string(event, "tier");
		if (lf_item_tier_from_nick(nick, &changed) && changed >= LF_ITEM_TIER_POOR &&
		    changed <= LF_ITEM_TIER_LEGENDARY)
			tier = changed;
		else
			g_debug("gear: loot-tier: \"%s\" is not a rollable tier, kept %s", nick != NULL ? nick : "",
			        lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
		item_level = CLAMP((gint)lf_hook_event_get_int(event, "item-level", item_level), 1, 100);
	}
	return lf_gear_apply_tier(self, item, tier, item_level, random);
}

guint
lf_gear_roll_collection(
	LfGear           *self,
	LfItemCollection *items,
	gint              source_level,
	LfGearSource      source,
	const gchar      *theme,
	gint              luck,
	LfRandom         *random
){
	const LfGearTheme *t;
	g_autoptr(GPtrArray) snapshot = NULL;
	guint rolled;
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), 0);
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(items), 0);
	g_return_val_if_fail(LF_IS_RANDOM(random), 0);

	t = lf_gear_table_find_theme(self->table, theme);
	if (t != NULL && !t->tiers)
		return 0;
	snapshot = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_item_collection_get_count(items); i++)
		g_ptr_array_add(snapshot, g_object_ref(lf_item_collection_get_item(items, i)));
	rolled = 0;
	for (i = 0; i < snapshot->len; i++) {
		if (lf_gear_roll_item(self, LF_ITEM(g_ptr_array_index(snapshot, i)), source_level, source, theme,
		                      luck, random))
			rolled++;
	}
	return rolled;
}

/* a plain item of a group and index (weapons and armour with a material) */
static LfItem *
make_base(
	LfItemTemplateTable  *templates,
	gint                  group,
	gint                  index,
	gint                  material,
	GError              **error
){
	if (group == LF_ITEM_GROUP_WEAPONS && material >= 0)
		return lf_item_new_weapon(templates, index, material, error);
	if (group == LF_ITEM_GROUP_ARMOR && material >= 0)
		return lf_item_new_armor(templates, index, material, error);
	return lf_item_new(templates, (LfItemGroup)group, index, error);
}

LfItem *
lf_gear_create_legendary(
	LfGear               *self,
	LfItemTemplateTable  *templates,
	const gchar          *id,
	gint                  item_level,
	GError              **error
){
	g_autoptr(LfItem) item = NULL;
	const LfGearLegendary *record;
	const LfGearTier *gt;

	g_return_val_if_fail(LF_IS_GEAR(self), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	record = lf_gear_table_find_legendary(self->table, id);
	if (record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "gear: no legendary \"%s\"", id != NULL ? id : "");
		return NULL;
	}
	item = make_base(templates, record->base_group, record->base_index, record->base_material, error);
	if (item == NULL)
		return NULL;
	gt = &data_of(self)->tiers[LF_ITEM_TIER_LEGENDARY];
	lf_item_set_tier(item, LF_ITEM_TIER_LEGENDARY);
	lf_item_set_item_level(item, CLAMP(item_level, 1, 100));
	if (gt->worth != 0)
		lf_item_add_affix(item, LF_AFFIX_KIND_WORTH, "tier", -1, gt->worth, "tier");
	make_legendary(self, item, record);
	/* a signature drop's sockets are the most the tier gives, no roll */
	lf_item_set_socket_count(item, (guint)gt->sockets_max);
	compose_name(self, item, NULL);
	if (option(self, "loot-unidentified", TRUE))
		lf_item_set_identified(item, FALSE);
	g_signal_emit(self, signals[SIGNAL_ITEM_ROLLED], 0, item);
	return g_steal_pointer(&item);
}

guint
lf_gear_add_theme_drops(
	LfGear              *self,
	LfItemTemplateTable *templates,
	LfItemCollection    *items,
	const gchar         *theme,
	gint                 item_level,
	LfRandom            *random
){
	const LfGearTheme *t;
	guint added;
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), 0);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), 0);
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(items), 0);
	g_return_val_if_fail(LF_IS_RANDOM(random), 0);

	t = lf_gear_table_find_theme(self->table, theme);
	if (t == NULL)
		return 0;
	added = 0;
	for (i = 0; i < t->drops->len; i++) {
		const LfGearDrop *drop;
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) error = NULL;

		drop = &g_array_index(t->drops, LfGearDrop, i);
		if (lf_random_range(random, 0, 1000) >= drop->chance)
			continue;
		item = make_base(templates, drop->group, drop->index, drop->material, &error);
		if (item == NULL) {
			g_debug("gear: theme %s: drop %d/%d: %s", t->id, drop->group, drop->index, error->message);
			continue;
		}
		lf_item_collection_add(items, item);
		added++;
	}
	if (t->signature != NULL && lf_random_range(random, 0, 1000) < t->signature_chance) {
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) error = NULL;

		item = lf_gear_create_legendary(self, templates, t->signature->id, item_level, &error);
		if (item != NULL) {
			lf_item_collection_add(items, item);
			added++;
		} else {
			g_debug("gear: theme %s: signature: %s", t->id, error->message);
		}
	}
	return added;
}

/* --- drought --- */

guint
lf_gear_get_drought(LfGear *self)
{
	g_return_val_if_fail(LF_IS_GEAR(self), 0);
	return self->drought;
}

void
lf_gear_set_drought(
	LfGear *self,
	guint   count
){
	g_return_if_fail(LF_IS_GEAR(self));
	self->drought = count;
}

/* --- the codex --- */

void
lf_gear_codex_record(
	LfGear *self,
	LfItem *item
){
	LfItemTier tier;
	const gchar *legendary;

	g_return_if_fail(LF_IS_GEAR(self));
	g_return_if_fail(LF_IS_ITEM(item));

	tier = lf_item_get_tier(item);
	if (tier == LF_ITEM_TIER_NONE)
		return;
	self->codex[tier]++;
	legendary = lf_item_get_legendary(item);
	if (legendary != NULL && !lf_gear_codex_has_legendary(self, legendary))
		g_ptr_array_add(self->legendaries, g_strdup(legendary));
	g_signal_emit(self, signals[SIGNAL_CODEX_CHANGED], 0);
}

guint
lf_gear_codex_get_seen(
	LfGear     *self,
	LfItemTier  tier
){
	g_return_val_if_fail(LF_IS_GEAR(self), 0);
	return (guint)tier < LF_ITEM_TIER_COUNT ? self->codex[tier] : 0;
}

gboolean
lf_gear_codex_has_legendary(
	LfGear      *self,
	const gchar *id
){
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);

	for (i = 0; id != NULL && i < self->legendaries->len; i++) {
		if (strcmp((const gchar *)g_ptr_array_index(self->legendaries, i), id) == 0)
			return TRUE;
	}
	return FALSE;
}

gchar **
lf_gear_codex_get_legendaries(LfGear *self)
{
	GStrvBuilder *builder;
	gchar **result;
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), NULL);

	builder = g_strv_builder_new();
	for (i = 0; i < self->legendaries->len; i++)
		g_strv_builder_add(builder, (const gchar *)g_ptr_array_index(self->legendaries, i));
	result = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return result;
}

/* --- materials and essence --- */

gint
lf_gear_get_material(
	LfGear      *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_GEAR(self), 0);

	if (name == NULL)
		return 0;
	/* M13: the materials bag holds them once it is handed over */
	if (self->bag != NULL)
		return lf_materials_bag_get_total(self->bag, name);
	return GPOINTER_TO_INT(g_hash_table_lookup(self->materials, name));
}

/* adds (or takes, with a negative @delta) materials of a tier: to the
 * bag when there is one (taking the lowest tiers is the bag's choice:
 * reforging spends the best scrap first like any craft) */
static void
add_material_tiered(
	LfGear      *self,
	const gchar *name,
	LfItemTier   tier,
	gint         delta
){
	gint count;

	if (self->bag != NULL) {
		if (delta >= 0)
			lf_materials_bag_add(self->bag, name, tier, delta);
		else
			lf_materials_bag_take(self->bag, name, MIN(-delta, lf_materials_bag_get_total(self->bag, name)),
			                      NULL);
		return;
	}
	count = MAX(0, lf_gear_get_material(self, name) + delta);
	if (count == 0)
		g_hash_table_remove(self->materials, name);
	else
		g_hash_table_insert(self->materials, g_strdup(name), GINT_TO_POINTER(count));
}

void
lf_gear_set_materials_bag(
	LfGear         *self,
	LfMaterialsBag *bag
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_return_if_fail(LF_IS_GEAR(self));
	g_return_if_fail(bag == NULL || LF_IS_MATERIALS_BAG(bag));

	if (bag == self->bag)
		return;
	if (bag != NULL)
		g_object_ref(bag);
	g_clear_object(&self->bag);
	self->bag = bag;
	if (bag == NULL)
		return;
	/* what was salvaged before moves into the bag */
	g_hash_table_iter_init(&iter, self->materials);
	while (g_hash_table_iter_next(&iter, &key, &value))
		lf_materials_bag_add(bag, (const gchar *)key, LF_ITEM_TIER_COMMON, GPOINTER_TO_INT(value));
	g_hash_table_remove_all(self->materials);
}

LfMaterialsBag *
lf_gear_get_materials_bag(LfGear *self)
{
	g_return_val_if_fail(LF_IS_GEAR(self), NULL);
	return self->bag;
}

void
lf_gear_add_material(
	LfGear      *self,
	const gchar *name,
	gint         delta
){
	g_return_if_fail(LF_IS_GEAR(self));
	g_return_if_fail(name != NULL && name[0] != '\0');

	add_material_tiered(self, name, LF_ITEM_TIER_COMMON, delta);
}

/* g_ptr_array_sort() order of two strings */
static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

gchar **
lf_gear_get_material_names(LfGear *self)
{
	g_autoptr(GPtrArray) names = NULL;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_GEAR(self), NULL);

	if (self->bag != NULL)
		return lf_materials_bag_get_materials(self->bag);
	names = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->materials);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(names, g_strdup((const gchar *)key));
	g_ptr_array_sort(names, compare_names);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_steal(names, NULL);
}

gint
lf_gear_get_essence(LfGear *self)
{
	g_return_val_if_fail(LF_IS_GEAR(self), 0);
	return self->essence;
}

void
lf_gear_add_essence(
	LfGear *self,
	gint    delta
){
	g_return_if_fail(LF_IS_GEAR(self));
	self->essence = MAX(0, self->essence + delta);
}

/* --- services --- */

gboolean
lf_gear_can_part_with(
	LfItem  *item,
	GError **error
){
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (lf_item_is_locked(item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That item is locked.");
		return FALSE;
	}
	return TRUE;
}

gint
lf_gear_get_hone_cost(
	LfGear *self,
	LfItem *item
){
	LfItemTier tier;
	gint hone;

	g_return_val_if_fail(LF_IS_GEAR(self), -1);
	g_return_val_if_fail(LF_IS_ITEM(item), -1);

	tier = lf_item_get_tier(item);
	if (!lf_item_is_weapon(item) || tier == LF_ITEM_TIER_NONE || tier == LF_ITEM_TIER_ARTIFACT)
		return -1;
	hone = lf_item_get_hone(item);
	if (hone >= data_of(self)->tiers[tier].hones)
		return -1;
	return data_of(self)->hone_gold * (hone + 1) * (hone + 1);
}

gboolean
lf_gear_hone(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
){
	gint cost;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(player), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_carried(player, item, error))
		return FALSE;
	cost = lf_gear_get_hone_cost(self, item);
	if (cost < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That cannot be honed any further.");
		return FALSE;
	}
	if (!pay(player, cost, error))
		return FALSE;
	lf_item_set_hone(item, lf_item_get_hone(item) + 1);
	return TRUE;
}

gint
lf_gear_get_scry_cost(
	LfGear *self,
	LfItem *item
){
	g_return_val_if_fail(LF_IS_GEAR(self), -1);
	g_return_val_if_fail(LF_IS_ITEM(item), -1);

	if (lf_item_is_identified(item) || lf_item_is_artifact(item))
		return -1;
	return data_of(self)->scry_gold * MAX(1, (gint)lf_item_get_tier(item) - (gint)LF_ITEM_TIER_COMMON);
}

gboolean
lf_gear_scry(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
){
	gint cost;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(player), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_carried(player, item, error))
		return FALSE;
	cost = lf_gear_get_scry_cost(self, item);
	if (cost < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is nothing more to learn about that.");
		return FALSE;
	}
	if (!pay(player, cost, error))
		return FALSE;
	lf_item_set_identified(item, TRUE);
	return TRUE;
}

gint
lf_gear_get_lift_curse_cost(
	LfGear *self,
	LfItem *item
){
	g_return_val_if_fail(LF_IS_GEAR(self), -1);
	g_return_val_if_fail(LF_IS_ITEM(item), -1);

	if (!lf_item_is_cursed(item))
		return -1;
	return data_of(self)->lift_curse_gold + data_of(self)->lift_curse_per_level * lf_item_get_item_level(item);
}

gboolean
lf_gear_lift_curse(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
){
	gint cost;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(player), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_carried(player, item, error))
		return FALSE;
	cost = lf_gear_get_lift_curse_cost(self, item);
	if (cost < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That bears no curse.");
		return FALSE;
	}
	if (!pay(player, cost, error))
		return FALSE;
	lf_item_remove_affixes(item, "curse");
	lf_item_set_cursed(item, FALSE);
	compose_name(self, item, NULL);
	if (is_worn(player, item))
		lf_gear_apply_mods(self, player);
	return TRUE;
}

/* takes @item out of the player's inventory */
static void
take_away(
	LfEntity *player,
	LfItem   *item
){
	g_autoptr(LfItem) held = NULL;

	held = (LfItem *)g_object_ref(item);
	lf_item_collection_remove(lf_entity_get_items(player), item);
}

gint
lf_gear_salvage(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
){
	const LfGearData *d;
	const gchar *material;
	LfItemTier tier;
	gint count;

	g_return_val_if_fail(LF_IS_GEAR(self), -1);
	g_return_val_if_fail(LF_IS_ENTITY(player), -1);
	g_return_val_if_fail(LF_IS_ITEM(item), -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	if (!require_breakable(player, item, error))
		return -1;
	d = data_of(self);
	material = (guint)lf_item_get_group(item) < G_N_ELEMENTS(d->materials)
	           ? d->materials[lf_item_get_group(item)] : NULL;
	if (material == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Nothing useful can be salvaged from that.");
		return -1;
	}
	tier = lf_item_get_tier(item);
	count = d->salvage[tier - LF_ITEM_TIER_POOR];
	take_away(player, item);
	/* M13: the bag keeps the salvaged piece's tier on its scrap */
	add_material_tiered(self, material, tier, count);
	return count;
}

gboolean
lf_gear_reforge(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	LfRandom  *random,
	GError   **error
){
	const LfGearData *d;
	const gchar *material;
	LfItemTier tier;
	gint steps;
	gint gold;
	gint scrap;
	gint count;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(player), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_carried(player, item, error))
		return FALSE;
	tier = lf_item_get_tier(item);
	if (tier < LF_ITEM_TIER_UNCOMMON || tier > LF_ITEM_TIER_EPIC) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Only uncommon, rare and epic pieces can be reforged.");
		return FALSE;
	}
	d = data_of(self);
	steps = (gint)tier - (gint)LF_ITEM_TIER_COMMON;
	gold = d->reforge_gold * steps;
	scrap = d->reforge_scrap * steps;
	material = (guint)lf_item_get_group(item) < G_N_ELEMENTS(d->materials)
	           ? d->materials[lf_item_get_group(item)] : NULL;
	if (material == NULL)
		material = "scrap-metal";
	if (lf_gear_get_material(self, material) < scrap) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You need %d %s for that.", scrap, material);
		return FALSE;
	}
	if (!pay(player, gold, error))
		return FALSE;
	lf_gear_add_material(self, material, -scrap);

	/* the rolled affixes and a curse go; tier, level, gems, set, hones stay */
	lf_item_remove_affixes(item, "roll");
	lf_item_remove_affixes(item, "curse");
	lf_item_set_cursed(item, FALSE);
	count = lf_random_range_inclusive(random, d->tiers[tier].affixes_min, d->tiers[tier].affixes_max);
	roll_affixes(self, item, tier, count, lf_item_get_item_level(item), random);
	compose_name(self, item, NULL);
	if (is_worn(player, item))
		lf_gear_apply_mods(self, player);
	return TRUE;
}

gint
lf_gear_disenchant(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
){
	const LfGearData *d;
	LfItemTier tier;
	gint essence;

	g_return_val_if_fail(LF_IS_GEAR(self), -1);
	g_return_val_if_fail(LF_IS_ENTITY(player), -1);
	g_return_val_if_fail(LF_IS_ITEM(item), -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	if (!require_breakable(player, item, error))
		return -1;
	d = data_of(self);
	tier = lf_item_get_tier(item);
	essence = d->essence[tier - LF_ITEM_TIER_POOR] * (10 + lf_item_get_item_level(item)) / 10;
	if (essence <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no magic in that to draw out.");
		return -1;
	}
	take_away(player, item);
	lf_gear_add_essence(self, essence);
	return essence;
}

gboolean
lf_gear_socket_gem(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	guint      socket,
	LfItem    *gem,
	GError   **error
){
	const LfGearGem *g;
	const LfGearBonus *bonus;
	g_autofree gchar *source = NULL;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(player), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(gem), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_carried(player, item, error) || !require_carried(player, gem, error))
		return FALSE;
	if (socket >= lf_item_get_socket_count(item) || lf_item_get_socket(item, socket) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That socket is not free.");
		return FALSE;
	}
	g = lf_item_get_group(gem) == LF_ITEM_GROUP_GEMS
	    ? lf_gear_table_find_gem(self->table,
	                             lf_gear_table_get_gem_id(self->table, lf_item_get_group_index(gem)))
	    : NULL;
	if (g == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That will not fit a socket.");
		return FALSE;
	}
	if (!pay(player, data_of(self)->socket_gold, error))
		return FALSE;

	/* one gem of the stack goes into the socket */
	if (lf_item_get_stack_count(gem) > 1)
		lf_item_set_stack_count(gem, lf_item_get_stack_count(gem) - 1);
	else
		take_away(player, gem);
	lf_item_set_socket(item, socket, g->id);
	bonus = lf_item_is_weapon(item) ? &g->weapon : &g->other;
	source = g_strdup_printf("gem:%s", g->id);
	lf_item_add_affix(item, bonus->kind, g->id, bonus->param, bonus->value, source);
	if (is_worn(player, item))
		lf_gear_apply_mods(self, player);
	return TRUE;
}

GPtrArray *
lf_gear_collect_junk(
	LfGear   *self,
	LfEntity *player
){
	LfItemCollection *items;
	GPtrArray *junk;
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(player), NULL);

	junk = g_ptr_array_new_with_free_func(g_object_unref);
	items = lf_entity_get_items(player);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_is_junk(item) && !lf_item_is_cursed(item) && !is_worn(player, item))
			g_ptr_array_add(junk, g_object_ref(item));
	}
	return junk;
}

gboolean
lf_gear_service_available(
	LfGear      *self,
	const gchar *service
){
	static const gchar * const anywhere[] = {
		"lock", "junk", "socket", "reforge", "salvage", "disenchant", NULL
	};
	LfWorld *world;
	gint type;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);

	if (service == NULL)
		return FALSE;
	if (g_strv_contains(anywhere, service))
		return TRUE;
	if (strcmp(service, "hone") != 0 && strcmp(service, "scry") != 0 &&
	    strcmp(service, "lift-curse") != 0 && strcmp(service, "sell-junk") != 0)
		return FALSE;
	if (self->session == NULL)
		return TRUE;
	world = lf_session_get_world(self->session);
	type = -1;
	if (world == NULL || !lf_world_get_interior(world, NULL, &type))
		return FALSE;
	if (strcmp(service, "hone") == 0)
		return type == LF_BUILDING_TYPE_WEAPON_SMITH || type == LF_BUILDING_TYPE_ARMORER;
	if (strcmp(service, "scry") == 0)
		return type == LF_BUILDING_TYPE_GUILD_HALL;
	if (strcmp(service, "lift-curse") == 0)
		return type == LF_BUILDING_TYPE_TEMPLE;
	/* sell-junk: anywhere that trades */
	return type == LF_BUILDING_TYPE_ALCHEMIST || type == LF_BUILDING_TYPE_ARMORER ||
	       type == LF_BUILDING_TYPE_BOOKSELLER || type == LF_BUILDING_TYPE_CLOTHING_STORE ||
	       type == LF_BUILDING_TYPE_GEM_STORE || type == LF_BUILDING_TYPE_GENERAL_STORE ||
	       type == LF_BUILDING_TYPE_PAWN_SHOP || type == LF_BUILDING_TYPE_WEAPON_SMITH;
}

/* --- the fold --- */

/* the fold into all three arrays */
static void
fold_mods(
	LfGear   *self,
	LfEntity *entity,
	gint     *out_stats,
	gint     *out_skills,
	gint     *out_resist
){
	const LfGearData *d;
	g_autoptr(GHashTable) sets = NULL;
	LfItemCollection *items;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_if_fail(LF_IS_GEAR(self));
	g_return_if_fail(LF_IS_ENTITY(entity));
	g_return_if_fail(out_stats != NULL && out_skills != NULL);

	memset(out_stats, 0, sizeof(gint) * LF_ATTRIBUTE_COUNT);
	memset(out_skills, 0, sizeof(gint) * LF_SKILL_COUNT);
	memset(out_resist, 0, sizeof(gint) * LF_RESIST_ELEMENT_COUNT);
	d = data_of(self);
	sets = g_hash_table_new(g_str_hash, g_str_equal);
	items = lf_entity_get_items(entity);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;
		guint a;

		item = lf_item_collection_get_item(items, i);
		if ((lf_item_get_affix_count(item) == 0 && lf_item_get_set_id(item) == NULL) ||
		    !is_worn(entity, item))
			continue;
		for (a = 0; a < lf_item_get_affix_count(item); a++) {
			LfAffixKind kind;
			gint param;
			gint v;

			lf_item_get_affix(item, a, &kind, NULL, &param, &v, NULL);
			if (kind == LF_AFFIX_KIND_ATTRIBUTE && param >= 0 && param < LF_ATTRIBUTE_COUNT)
				out_stats[param] += v;
			else if (kind == LF_AFFIX_KIND_SKILL && param >= 0 && param < LF_SKILL_COUNT)
				out_skills[param] += v;
			else if (kind == LF_AFFIX_KIND_RESISTANCE && param >= 0 && param < LF_RESIST_ELEMENT_COUNT)
				out_resist[param] += v;
		}
		if (lf_item_get_set_id(item) != NULL)
			g_hash_table_insert(sets, (gpointer)lf_item_get_set_id(item),
			                    GUINT_TO_POINTER(GPOINTER_TO_UINT(g_hash_table_lookup(sets,
			                                     lf_item_get_set_id(item))) + 1));
	}
	/* the gear sets' bonuses for the pieces worn */
	g_hash_table_iter_init(&iter, sets);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		const LfGearSet *set;
		guint b;

		set = lf_gear_table_find_set(self->table, (const gchar *)key);
		if (set == NULL)
			continue;
		for (b = 0; b < set->bonuses->len; b++) {
			const LfGearSetBonus *bonus;

			bonus = &g_array_index(set->bonuses, LfGearSetBonus, b);
			if ((guint)bonus->pieces > GPOINTER_TO_UINT(value))
				continue;
			if (bonus->bonus.kind == LF_AFFIX_KIND_ATTRIBUTE && bonus->bonus.param >= 0 &&
			    bonus->bonus.param < LF_ATTRIBUTE_COUNT)
				out_stats[bonus->bonus.param] += bonus->bonus.value;
			else if (bonus->bonus.kind == LF_AFFIX_KIND_SKILL && bonus->bonus.param >= 0 &&
			         bonus->bonus.param < LF_SKILL_COUNT)
				out_skills[bonus->bonus.param] += bonus->bonus.value;
			else if (bonus->bonus.kind == LF_AFFIX_KIND_RESISTANCE && bonus->bonus.param >= 0 &&
			         bonus->bonus.param < LF_RESIST_ELEMENT_COUNT)
				out_resist[bonus->bonus.param] += bonus->bonus.value;
		}
	}
	(void)d;
}

void
lf_gear_compute_mods(
	LfGear   *self,
	LfEntity *entity,
	gint     *out_stats,
	gint     *out_skills
){
	gint resist[LF_RESIST_ELEMENT_COUNT];

	g_return_if_fail(LF_IS_GEAR(self));
	g_return_if_fail(LF_IS_ENTITY(entity));
	g_return_if_fail(out_stats != NULL && out_skills != NULL);

	fold_mods(self, entity, out_stats, out_skills, resist);
}

void
lf_gear_compute_resistances(
	LfGear   *self,
	LfEntity *entity,
	gint     *out_resist
){
	gint stats[LF_ATTRIBUTE_COUNT];
	gint skills[LF_SKILL_COUNT];

	g_return_if_fail(LF_IS_GEAR(self));
	g_return_if_fail(LF_IS_ENTITY(entity));
	g_return_if_fail(out_resist != NULL);

	fold_mods(self, entity, stats, skills, out_resist);
}

void
lf_gear_apply_mods(
	LfGear   *self,
	LfEntity *entity
){
	Applied *applied;
	gint stats[LF_ATTRIBUTE_COUNT];
	gint skills[LF_SKILL_COUNT];
	gint delta_stats[LF_ATTRIBUTE_COUNT];
	gint delta_skills[LF_SKILL_COUNT];
	gint resist[LF_RESIST_ELEMENT_COUNT];
	gint delta_resist[LF_RESIST_ELEMENT_COUNT];
	gboolean changed;
	guint i;

	g_return_if_fail(LF_IS_GEAR(self));
	g_return_if_fail(LF_IS_ENTITY(entity));

	fold_mods(self, entity, stats, skills, resist);
	applied = (Applied *)g_object_get_data(G_OBJECT(entity), APPLIED_DATA_KEY);
	if (applied == NULL) {
		applied = g_new0(Applied, 1);
		g_object_set_data_full(G_OBJECT(entity), APPLIED_DATA_KEY, applied, g_free);
	}
	changed = FALSE;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		delta_stats[i] = stats[i] - applied->stats[i];
		changed |= delta_stats[i] != 0;
	}
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		delta_skills[i] = skills[i] - applied->skills[i];
		changed |= delta_skills[i] != 0;
	}
	for (i = 0; i < LF_RESIST_ELEMENT_COUNT; i++) {
		delta_resist[i] = resist[i] - applied->resist[i];
		changed |= delta_resist[i] != 0;
	}
	if (!changed)
		return;
	lf_effect_manager_merge_direct_resistance_mods(lf_entity_get_effects(entity), delta_resist);
	lf_effect_manager_merge_direct_stat_mods(lf_entity_get_effects(entity), delta_stats);
	lf_effect_manager_merge_direct_skill_mods(lf_entity_get_effects(entity), delta_skills);
	memcpy(applied->stats, stats, sizeof(stats));
	memcpy(applied->skills, skills, sizeof(skills));
	memcpy(applied->resist, resist, sizeof(resist));
}

/* the entity's direct modifiers were cleared: nothing of ours is in them */
static void
forget_applied(LfEntity *entity)
{
	Applied *applied;

	applied = (Applied *)g_object_get_data(G_OBJECT(entity), APPLIED_DATA_KEY);
	if (applied != NULL)
		memset(applied, 0, sizeof(*applied));
}

static gchar *affix_line(LfAffixKind kind, gint param, gint value);

guint
lf_gear_get_set_bonus_count(
	LfGear      *self,
	const gchar *set_id
){
	const LfGearSet *set;

	g_return_val_if_fail(LF_IS_GEAR(self), 0);
	g_return_val_if_fail(set_id != NULL, 0);

	set = lf_gear_table_find_set(self->table, set_id);
	return set != NULL ? set->bonuses->len : 0;
}

gchar *
lf_gear_describe_set_bonus(
	LfGear      *self,
	const gchar *set_id,
	guint        index,
	gint        *out_pieces
){
	const LfGearSet *set;
	const LfGearSetBonus *bonus;

	g_return_val_if_fail(LF_IS_GEAR(self), NULL);
	g_return_val_if_fail(set_id != NULL, NULL);

	set = lf_gear_table_find_set(self->table, set_id);
	if (set == NULL || index >= set->bonuses->len)
		return NULL;
	bonus = &g_array_index(set->bonuses, LfGearSetBonus, index);
	if (out_pieces != NULL)
		*out_pieces = bonus->pieces;
	return affix_line(bonus->bonus.kind, bonus->bonus.param, bonus->bonus.value);
}

guint
lf_gear_count_set_pieces(
	LfGear      *self,
	LfEntity    *entity,
	const gchar *set_id
){
	LfItemCollection *items;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), 0);
	g_return_val_if_fail(LF_IS_ENTITY(entity), 0);

	count = 0;
	items = lf_entity_get_items(entity);
	for (i = 0; set_id != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (g_strcmp0(lf_item_get_set_id(item), set_id) == 0 && is_worn(entity, item))
			count++;
	}
	return count;
}

/* --- descriptions --- */

/* "Long Blade" for "long-blade" */
static gchar *
title_of(const gchar *nick)
{
	gchar *text;
	gboolean start;
	gchar *p;

	text = g_strdup(nick != NULL ? nick : "");
	start = TRUE;
	for (p = text; *p != '\0'; p++) {
		if (*p == '-')
			*p = ' ';
		if (start && g_ascii_islower(*p))
			*p = g_ascii_toupper(*p);
		start = *p == ' ';
	}
	return text;
}

/* one affix as a line */
static gchar *
affix_line(
	LfAffixKind kind,
	gint        param,
	gint        value
){
	g_autofree gchar *name = NULL;

	switch (kind) {
	case LF_AFFIX_KIND_DAMAGE:
		return g_strdup_printf("%+d%% damage", value);
	case LF_AFFIX_KIND_ARMOR:
		return g_strdup_printf("%+d armour", value);
	case LF_AFFIX_KIND_ATTRIBUTE:
		name = title_of(lf_enum_to_nick(LF_TYPE_ATTRIBUTE, param));
		return g_strdup_printf("%+d %s", value, name);
	case LF_AFFIX_KIND_SKILL:
		name = title_of(lf_enum_to_nick(LF_TYPE_SKILL, param));
		return g_strdup_printf("%+d %s", value, name);
	case LF_AFFIX_KIND_LIGHTNESS:
		return g_strdup_printf("%d%% lighter", value);
	case LF_AFFIX_KIND_DURABILITY:
		return g_strdup_printf("%+d%% durability", value);
	case LF_AFFIX_KIND_RESISTANCE:
		name = title_of(lf_enum_to_nick(LF_TYPE_RESIST_ELEMENT, param));
		return g_strdup_printf("%+d %s resistance", value, name);
	case LF_AFFIX_KIND_WORTH:
	default:
		return g_strdup_printf("%+d%% worth", value);
	}
}

gchar *
lf_gear_describe_item(
	LfGear *self,
	LfItem *item
){
	GString *text;
	LfItemTier tier;
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	tier = lf_item_get_tier(item);
	if (tier == LF_ITEM_TIER_NONE)
		return g_strdup("");
	text = g_string_new(NULL);
	if (lf_item_is_cursed(item) && lf_item_is_identified(item))
		g_string_append_printf(text, "Cursed %s", lf_item_tier_get_label(tier));
	else
		g_string_append(text, lf_item_tier_get_label(tier));
	if (lf_item_get_item_level(item) > 0)
		g_string_append_printf(text, "\nItem level %d", lf_item_get_item_level(item));
	if (!lf_item_is_identified(item)) {
		g_string_append(text, "\nUnidentified");
		return g_string_free(text, FALSE);
	}
	for (i = 0; i < lf_item_get_affix_count(item); i++) {
		g_autofree gchar *line = NULL;
		const gchar *source;
		LfAffixKind kind;
		gint param;
		gint value;

		lf_item_get_affix(item, i, &kind, NULL, &param, &value, &source);
		if (g_strcmp0(source, "tier") == 0)
			continue;
		line = affix_line(kind, param, value);
		g_string_append_printf(text, "\n%s", line);
	}
	for (i = 0; i < lf_item_get_socket_count(item); i++) {
		g_autofree gchar *gem = NULL;

		gem = title_of(lf_item_get_socket(item, i));
		g_string_append_printf(text, "\nSocket: %s", gem[0] != '\0' ? gem : "empty");
	}
	if (lf_item_get_set_id(item) != NULL) {
		const gchar *name;

		name = lf_gear_table_get_set_name(self->table, lf_item_get_set_id(item));
		g_string_append_printf(text, "\nSet: %s", name != NULL ? name : lf_item_get_set_id(item));
		/* its bonus lines, one per tier */
		for (i = 0; i < lf_gear_get_set_bonus_count(self, lf_item_get_set_id(item)); i++) {
			g_autofree gchar *bonus = NULL;
			gint pieces;

			bonus = lf_gear_describe_set_bonus(self, lf_item_get_set_id(item), i, &pieces);
			if (bonus != NULL)
				g_string_append_printf(text, "\n  (%d) %s", pieces, bonus);
		}
	}
	if (lf_item_get_hone(item) > 0)
		g_string_append_printf(text, "\nHoned +%d", lf_item_get_hone(item));
	if (lf_item_is_locked(item))
		g_string_append(text, "\nLocked");
	return g_string_free(text, FALSE);
}

/* --- state --- */

GVariant *
lf_gear_save_state(LfGear *self)
{
	GVariantBuilder state;
	GVariantBuilder tiers;
	GVariantBuilder legendaries;
	GVariantBuilder materials;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), NULL);

	g_variant_builder_init(&tiers, G_VARIANT_TYPE("au"));
	for (i = 0; i < LF_ITEM_TIER_COUNT; i++)
		g_variant_builder_add(&tiers, "u", self->codex[i]);
	g_variant_builder_init(&legendaries, G_VARIANT_TYPE_STRING_ARRAY);
	for (i = 0; i < self->legendaries->len; i++)
		g_variant_builder_add(&legendaries, "s", (const gchar *)g_ptr_array_index(self->legendaries, i));
	g_variant_builder_init(&materials, G_VARIANT_TYPE("a{si}"));
	g_hash_table_iter_init(&iter, self->materials);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&materials, "{si}", (const gchar *)key, GPOINTER_TO_INT(value));

	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "drought", g_variant_new_uint32(self->drought));
	g_variant_builder_add(&state, "{sv}", "codex-tiers", g_variant_builder_end(&tiers));
	g_variant_builder_add(&state, "{sv}", "codex-legendaries", g_variant_builder_end(&legendaries));
	g_variant_builder_add(&state, "{sv}", "materials", g_variant_builder_end(&materials));
	g_variant_builder_add(&state, "{sv}", "essence", g_variant_new_int32(self->essence));
	return g_variant_builder_end(&state);
}

gboolean
lf_gear_restore_state(
	LfGear    *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) tiers = NULL;
	g_autoptr(GVariant) legendaries = NULL;
	g_autoptr(GVariant) materials = NULL;
	guint drought;
	gint essence;
	GVariantIter iter;
	const gchar *name;
	gint count;
	guint i;

	g_return_val_if_fail(LF_IS_GEAR(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	/* --- validate --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear: the state is not an a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, "drought", "u", &drought))
		drought = 0;
	if (!g_variant_lookup(state, "essence", "i", &essence))
		essence = 0;
	tiers = g_variant_lookup_value(state, "codex-tiers", G_VARIANT_TYPE("au"));
	legendaries = g_variant_lookup_value(state, "codex-legendaries", G_VARIANT_TYPE_STRING_ARRAY);
	materials = g_variant_lookup_value(state, "materials", G_VARIANT_TYPE("a{si}"));
	if (essence < 0 || (tiers != NULL && g_variant_n_children(tiers) > LF_ITEM_TIER_COUNT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear: bad essence or codex");
		return FALSE;
	}
	if (materials != NULL) {
		g_variant_iter_init(&iter, materials);
		while (g_variant_iter_next(&iter, "{&si}", &name, &count)) {
			if (name[0] == '\0' || count < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear: bad material \"%s\"", name);
				return FALSE;
			}
		}
	}

	/* --- apply --- */
	lf_gear_reset(self);
	self->drought = drought;
	self->essence = essence;
	for (i = 0; tiers != NULL && i < g_variant_n_children(tiers); i++)
		g_variant_get_child(tiers, i, "u", &self->codex[i]);
	if (legendaries != NULL) {
		g_variant_iter_init(&iter, legendaries);
		while (g_variant_iter_next(&iter, "&s", &name)) {
			if (name[0] != '\0' && !lf_gear_codex_has_legendary(self, name))
				g_ptr_array_add(self->legendaries, g_strdup(name));
		}
	}
	if (materials != NULL) {
		g_variant_iter_init(&iter, materials);
		while (g_variant_iter_next(&iter, "{&si}", &name, &count))
			lf_gear_add_material(self, name, count);
	}
	g_signal_emit(self, signals[SIGNAL_CODEX_CHANGED], 0);
	return TRUE;
}

void
lf_gear_reset(LfGear *self)
{
	g_return_if_fail(LF_IS_GEAR(self));

	self->drought = 0;
	self->essence = 0;
	memset(self->codex, 0, sizeof(self->codex));
	g_ptr_array_set_size(self->legendaries, 0);
	g_hash_table_remove_all(self->materials);
	/* M13: a restore or a new game empties the bag too (the professions
	 * section, loaded after "gear", fills it again) */
	if (self->bag != NULL)
		lf_materials_bag_clear(self->bag);
	g_signal_emit(self, signals[SIGNAL_CODEX_CHANGED], 0);
}

/* =========================================================================
 * Attached to a session
 * ========================================================================= */

/* the session's player entity, or NULL */
static LfEntity *
player_of(LfGear *self)
{
	LfPlayer *player;

	if (self->session == NULL)
		return NULL;
	player = lf_session_get_player(self->session);
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/*
 * on_generated:
 * The loot of a pile or a body: the source's level (a body: the foe's;
 * a pile: the dungeon's grade), its theme (creature themes), a boss (M11
 * U11.2: an elite's or a champion's body too, the event's "rank"), the
 * theme's own drops, then every eligible item's roll.  The source is
 * written back as the event's "source" for later handlers.
 */
static gboolean
on_generated(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGear *self;
	const LfGearData *d;
	const LfGearTheme *theme;
	LfContainer *container;
	LfEntity *player;
	LfGearSource source;
	const gchar *kind;
	gint level;
	gint luck;
	gint64 dungeon_type;
	gint64 mobile_id;

	self = LF_GEAR(user_data);
	if (!lf_gear_is_enabled(self) || self->session == NULL)
		return FALSE;
	container = LF_IS_CONTAINER(lf_hook_event_get_subject(event))
	            ? LF_CONTAINER(lf_hook_event_get_subject(event)) : NULL;
	if (container == NULL || lf_session_get_random(self->session) == NULL)
		return FALSE;
	d = data_of(self);
	kind = lf_hook_event_get_string(event, "kind");
	level = (gint)lf_hook_event_get_int(event, "level", 1);
	theme = NULL;
	if (g_strcmp0(kind, "corpse") == 0) {
		source = LF_GEAR_SOURCE_CORPSE;
		level = MAX(1, (gint)lf_hook_event_get_int(event, "enemy-level", level));
		mobile_id = lf_hook_event_get_int(event, "mobile-id", -1);
		if (option(self, "loot-creature-themes", TRUE))
			theme = lf_gear_table_find_theme_for_mobile(self->table, (gint)mobile_id);
		if ((theme != NULL && theme->boss) || level >= d->boss_level)
			source = LF_GEAR_SOURCE_BOSS;
		/* M11 (U11.2): an elite's or a champion's body rolls as a boss's */
		if (g_strcmp0(lf_hook_event_get_string(event, "rank"), "elite") == 0 ||
		    g_strcmp0(lf_hook_event_get_string(event, "rank"), "champion") == 0) {
			source = LF_GEAR_SOURCE_BOSS;
			/*
			 * a theme that rolls no tiers (beasts carry no gear) would
			 * leave the special body's extra pieces (LfFoes' drop, added
			 * just before) untiered: such a body rolls as a boss without
			 * the theme, so its pieces roll like any elite's
			 */
			if (theme != NULL && !theme->tiers)
				theme = NULL;
		}
	} else {
		source = LF_GEAR_SOURCE_TREASURE;
		dungeon_type = lf_hook_event_get_int(event, "dungeon-type", -1);
		if (dungeon_type >= 0 && (guint)dungeon_type < d->dungeon_levels->len)
			level = g_array_index(d->dungeon_levels, gint, dungeon_type);
	}
	/* M11 (U11.2): the source decided, for later handlers (the plain cap) */
	lf_hook_event_set_string(event, "source", lf_enum_to_nick(LF_TYPE_GEAR_SOURCE, (gint)source));
	player = player_of(self);
	luck = player != NULL ? lf_entity_get_attribute(player, LF_ATTRIBUTE_LUCK) : 50;
	if (theme != NULL && theme->tiers && lf_session_get_item_templates(self->session) != NULL)
		lf_gear_add_theme_drops(self, lf_session_get_item_templates(self->session),
		                        lf_container_get_items(container), theme->id, level,
		                        lf_session_get_random(self->session));
	lf_gear_roll_collection(self, lf_container_get_items(container), level, source,
	                        theme != NULL ? theme->id : NULL, luck, lf_session_get_random(self->session));
	return FALSE;
}

/* the codex and the banner of a picked-up piece */
static gboolean
on_picked_up(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGear *self;
	GObject *subject;

	self = LF_GEAR(user_data);
	subject = lf_hook_event_get_subject(event);
	if (!LF_IS_ITEM(subject) || lf_item_get_tier(LF_ITEM(subject)) == LF_ITEM_TIER_NONE)
		return FALSE;
	lf_gear_codex_record(self, LF_ITEM(subject));
	if (lf_item_get_tier(LF_ITEM(subject)) >= LF_ITEM_TIER_RARE && option(self, "loot-banners", TRUE))
		g_signal_emit(self, signals[SIGNAL_BANNER], 0, subject);
	return FALSE;
}

/*
 * sync_binds:
 * The curses option (loot.curses-bind) on the player's equipment table,
 * and the moment of truth: a cursed piece worn with the option on shows
 * its curse at once (it is identified and named for what it is).
 */
static void
sync_binds(
	LfGear   *self,
	LfEntity *player,
	gboolean  reveal
){
	LfItemCollection *items;
	gboolean binds;
	guint i;

	if (lf_entity_get_equipment(player) == NULL)
		return;
	binds = option(self, "loot-curses-bind", FALSE);
	lf_equip_table_set_binds_cursed(lf_entity_get_equipment(player), binds);
	if (!binds || !reveal)
		return;
	items = lf_entity_get_items(player);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (!lf_item_is_cursed(item) || lf_item_is_identified(item) || !is_worn(player, item))
			continue;
		lf_item_set_identified(item, TRUE);
		compose_name(self, item, NULL);
		if (self->session != NULL)
			lf_session_post_message(self->session, "It is cursed, and it will not come off.");
	}
}

/* the curses option changed: bind (or free) the worn cursed pieces at once */
static void
on_binds_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfGear *self;
	LfEntity *player;

	(void)config;
	(void)pspec;
	self = LF_GEAR(user_data);
	player = player_of(self);
	if (player != NULL)
		sync_binds(self, player, TRUE);
}

/* the player's equipment may have changed: fold again */
static gboolean
on_inventory(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGear *self;
	LfEntity *player;

	(void)event;
	self = LF_GEAR(user_data);
	player = player_of(self);
	if (player != NULL) {
		sync_binds(self, player, TRUE);
		lf_gear_apply_mods(self, player);
	}
	return FALSE;
}

/* the magic round cleared the direct modifiers: merge ours again */
static gboolean
on_magic_round(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGear *self;
	LfEntity *player;

	(void)event;
	self = LF_GEAR(user_data);
	player = player_of(self);
	if (player == NULL)
		return FALSE;
	forget_applied(player);
	sync_binds(self, player, FALSE);
	lf_gear_apply_mods(self, player);
	return FALSE;
}

/* a load restores a fresh effect state: nothing of ours is merged */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	return on_magic_round(event, user_data);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGear *self;

	self = LF_GEAR(user_data);
	lf_gear_reset(self);
	return on_magic_round(event, user_data);
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_gear_save_state(LF_GEAR(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the codex, never the character */
	if (!lf_gear_restore_state(LF_GEAR(user_data), state, &local))
		g_message("gear: save section skipped: %s", local->message);
	return TRUE;
}

LfGear *
lf_gear_attach(LfSession *session)
{
	LfGear *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_gear_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_gear_new(NULL);
	if (self == NULL)
		return NULL;
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), GEAR_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup(GEAR_HOOK_OWNER);
		self->hook_ids[HOOK_GENERATED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOOT_GENERATED,
			self->owner, on_generated, self, NULL, GEAR_PRIORITY);
		self->hook_ids[HOOK_PICKED_UP] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ITEM_PICKED_UP,
			self->owner, on_picked_up, self, NULL, 0);
		self->hook_ids[HOOK_INVENTORY] = lf_hook_bus_connect_full(self->hooks,
			LF_HOOK_INVENTORY_CHANGED, self->owner, on_inventory, self, NULL, 0);
		self->hook_ids[HOOK_MAGIC_ROUND] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_MAGIC_ROUND,
			self->owner, on_magic_round, self, NULL, 0);
		self->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner,
			on_load, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME,
			self->owner, on_new_game, self, NULL, 0);
	}
	if (lf_session_get_config(session) != NULL)
		g_signal_connect_object(lf_session_get_config(session), "notify::loot-curses-bind",
		                        G_CALLBACK(on_binds_changed), self, 0);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_GEAR_SAVE_SECTION, LF_SAVE_VERSION_GEAR, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfGear *
lf_gear_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfGear *)g_object_get_data(G_OBJECT(session), GEAR_DATA_KEY);
}
