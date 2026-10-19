/*
 * lf-loot-filter.h - the loot filter: ordered rules over looted items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.4 (docs/items/loot-filter.org).  A filter is an ordered
 * list of rules plus a default action; the first enabled rule whose
 * conditions all hold decides what happens to an item of a corpse or a
 * treasure pile: take it on opening, show it (optionally highlighted,
 * optionally with a sound), hide it from the lists, or leave it behind
 * when "take all" runs.  Hidden items stay lootable on demand.  Quest
 * items and gold are never hidden or left: such a decision is lifted to
 * "show" (and flagged).  Profiles are YAML files in the configuration
 * directory; mods add rules (lf_loot_filter_add_rule_from_yaml()) and
 * predicates (the "loot-filter-predicate" hook).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LOOT_FILTER_H
#define LF_LOOT_FILTER_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item.h"
#include "items/lf-item-tier.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

/**
 * LfLootAction:
 * @LF_LOOT_ACTION_TAKE: taken when the container is opened and by
 *   "take all"; listed
 * @LF_LOOT_ACTION_SHOW: listed (highlighted when the rule has a colour);
 *   taken by "take all" like in the classic game (the default)
 * @LF_LOOT_ACTION_HIDE: not listed (until "show hidden" is on) and not
 *   taken by "take all"
 * @LF_LOOT_ACTION_LEAVE: listed but not taken by "take all"
 *
 * What a rule does with an item.  The nicks are the stable names YAML
 * and scripts use ("take", "show", "hide", "leave").
 */
typedef enum {
	LF_LOOT_ACTION_TAKE = 0,
	LF_LOOT_ACTION_SHOW,
	LF_LOOT_ACTION_HIDE,
	LF_LOOT_ACTION_LEAVE
} LfLootAction;

GType lf_loot_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LOOT_ACTION (lf_loot_action_get_type())

/**
 * LfLootTri:
 * @LF_LOOT_TRI_ANY: the condition is not used
 * @LF_LOOT_TRI_YES: the item must have the property
 * @LF_LOOT_TRI_NO: the item must not have it
 *
 * A yes / no / don't care condition (YAML: absent, true, false).
 */
typedef enum {
	LF_LOOT_TRI_ANY = 0,
	LF_LOOT_TRI_YES,
	LF_LOOT_TRI_NO
} LfLootTri;

GType lf_loot_tri_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LOOT_TRI (lf_loot_tri_get_type())

/**
 * LfLootKind:
 * @LF_LOOT_KIND_WEAPON: weapons, bows and arrows
 * @LF_LOOT_KIND_ARMOR: armour and shields
 * @LF_LOOT_KIND_CLOTHING: clothing
 * @LF_LOOT_KIND_JEWELLERY: jewellery
 * @LF_LOOT_KIND_MAGIC_ITEM: magic items
 * @LF_LOOT_KIND_ARTIFACT: artifacts
 * @LF_LOOT_KIND_BOOK: books
 * @LF_LOOT_KIND_POTION: potions
 * @LF_LOOT_KIND_INGREDIENT: plant, creature, metal and miscellaneous
 *   ingredients and reagents (the crafting inputs of M13)
 * @LF_LOOT_KIND_GEM: gems
 * @LF_LOOT_KIND_QUEST: quest items (always kept)
 * @LF_LOOT_KIND_GOLD: gold pieces (always kept)
 * @LF_LOOT_KIND_CURRENCY: other currency (letters of credit)
 * @LF_LOOT_KIND_MAP: maps
 * @LF_LOOT_KIND_DEED: house deeds
 * @LF_LOOT_KIND_DECOR: furniture, paintings, religious and useless items
 * @LF_LOOT_KIND_MISC: everything else
 * @LF_LOOT_KIND_MATERIAL: the metals of the smith: Daggerfall's
 *   metal ingredients, which the forge's professions treat as stock
 *   (before it, they were %LF_LOOT_KIND_INGREDIENT)
 *
 * What an item is, for the loot filter.  Every item has exactly one
 * kind (lf_loot_classify_item()).  The nicks are YAML and script names.
 */
typedef enum {
	LF_LOOT_KIND_WEAPON = 0,
	LF_LOOT_KIND_ARMOR,
	LF_LOOT_KIND_CLOTHING,
	LF_LOOT_KIND_JEWELLERY,
	LF_LOOT_KIND_MAGIC_ITEM,
	LF_LOOT_KIND_ARTIFACT,
	LF_LOOT_KIND_BOOK,
	LF_LOOT_KIND_POTION,
	LF_LOOT_KIND_INGREDIENT,
	LF_LOOT_KIND_GEM,
	LF_LOOT_KIND_QUEST,
	LF_LOOT_KIND_GOLD,
	LF_LOOT_KIND_CURRENCY,
	LF_LOOT_KIND_MAP,
	LF_LOOT_KIND_DEED,
	LF_LOOT_KIND_DECOR,
	LF_LOOT_KIND_MISC,
	LF_LOOT_KIND_MATERIAL
} LfLootKind;

GType lf_loot_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LOOT_KIND (lf_loot_kind_get_type())

/**
 * LfLootSlot:
 * @LF_LOOT_SLOT_HEAD: helms and hats
 * @LF_LOOT_SLOT_CHEST: cuirasses and shirts
 * @LF_LOOT_SLOT_ARM: pauldrons
 * @LF_LOOT_SLOT_GLOVES: gauntlets and gloves
 * @LF_LOOT_SLOT_LEGS: greaves and trousers
 * @LF_LOOT_SLOT_FEET: boots and shoes
 * @LF_LOOT_SLOT_CLOAK: cloaks
 * @LF_LOOT_SLOT_HAND: weapons and shields
 * @LF_LOOT_SLOT_AMULET: amulets and torcs
 * @LF_LOOT_SLOT_RING: rings
 * @LF_LOOT_SLOT_BRACELET: bracelets
 * @LF_LOOT_SLOT_BRACER: bracers
 * @LF_LOOT_SLOT_MARK: marks
 * @LF_LOOT_SLOT_CRYSTAL: crystals and wands
 *
 * The equipment slot classes a rule can name (the paired slots of the
 * paper doll count as one).  Items that cannot be equipped have none.
 */
typedef enum {
	LF_LOOT_SLOT_HEAD = 0,
	LF_LOOT_SLOT_CHEST,
	LF_LOOT_SLOT_ARM,
	LF_LOOT_SLOT_GLOVES,
	LF_LOOT_SLOT_LEGS,
	LF_LOOT_SLOT_FEET,
	LF_LOOT_SLOT_CLOAK,
	LF_LOOT_SLOT_HAND,
	LF_LOOT_SLOT_AMULET,
	LF_LOOT_SLOT_RING,
	LF_LOOT_SLOT_BRACELET,
	LF_LOOT_SLOT_BRACER,
	LF_LOOT_SLOT_MARK,
	LF_LOOT_SLOT_CRYSTAL
} LfLootSlot;

GType lf_loot_slot_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LOOT_SLOT (lf_loot_slot_get_type())

/**
 * LfLootCondition:
 * @LF_LOOT_COND_TIER_MIN: item tier at least (rarity colour)
 * @LF_LOOT_COND_TIER_MAX: item tier at most
 * @LF_LOOT_COND_VALUE_MIN: stack value in gold at least
 * @LF_LOOT_COND_VALUE_MAX: stack value in gold at most
 * @LF_LOOT_COND_WEIGHT_MIN: stack weight in kilograms at least
 * @LF_LOOT_COND_WEIGHT_MAX: stack weight at most
 * @LF_LOOT_COND_PER_WEIGHT_MIN: gold per kilogram at least
 * @LF_LOOT_COND_PER_WEIGHT_MAX: gold per kilogram at most
 * @LF_LOOT_COND_KINDS: the item's #LfLootKind is in the set
 * @LF_LOOT_COND_SLOTS: the item's #LfLootSlot is in the set
 * @LF_LOOT_COND_MATERIALS: the item's material nick is in the list
 * @LF_LOOT_COND_ARMOR_WEIGHTS: armour of one of the weight classes
 * @LF_LOOT_COND_ENCHANTED: enchanted or not
 * @LF_LOOT_COND_TEXT: the name contains the text (case-insensitive)
 * @LF_LOOT_COND_NEW_APPEARANCE: the look is not yet collected (U21.2)
 * @LF_LOOT_COND_USABLE: the character can use the item
 * @LF_LOOT_COND_PREDICATES: every named custom predicate (the
 *   "loot-filter-predicate" hook) holds
 *
 * Bits of #LfLootRule.conditions: which conditions a rule uses.  All
 * conditions a rule uses must hold (logical and); a rule without any
 * matches every item.
 */
typedef enum {
	LF_LOOT_COND_TIER_MIN = 1 << 0,
	LF_LOOT_COND_TIER_MAX = 1 << 1,
	LF_LOOT_COND_VALUE_MIN = 1 << 2,
	LF_LOOT_COND_VALUE_MAX = 1 << 3,
	LF_LOOT_COND_WEIGHT_MIN = 1 << 4,
	LF_LOOT_COND_WEIGHT_MAX = 1 << 5,
	LF_LOOT_COND_PER_WEIGHT_MIN = 1 << 6,
	LF_LOOT_COND_PER_WEIGHT_MAX = 1 << 7,
	LF_LOOT_COND_KINDS = 1 << 8,
	LF_LOOT_COND_SLOTS = 1 << 9,
	LF_LOOT_COND_MATERIALS = 1 << 10,
	LF_LOOT_COND_ARMOR_WEIGHTS = 1 << 11,
	LF_LOOT_COND_ENCHANTED = 1 << 12,
	LF_LOOT_COND_TEXT = 1 << 13,
	LF_LOOT_COND_NEW_APPEARANCE = 1 << 14,
	LF_LOOT_COND_USABLE = 1 << 15,
	LF_LOOT_COND_PREDICATES = 1 << 16
} LfLootCondition;

GType lf_loot_condition_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LOOT_CONDITION (lf_loot_condition_get_type())

/**
 * LF_LOOT_FILTER_VERSION:
 *
 * The profile file layout version ("version:" in the YAML).
 */
#define LF_LOOT_FILTER_VERSION (1)

/* --- LfLootRule --- */

#define LF_TYPE_LOOT_RULE (lf_loot_rule_get_type())

/**
 * LfLootRule:
 * @name: the rule's name (shown in the editor and reported in decisions)
 * @enabled: disabled rules are skipped
 * @action: what the rule does
 * @has_color: whether @color is set (a highlight in the lists)
 * @color: highlight red, green, blue, 0 .. 1
 * @sound: a DAGGER.SND clip played when a container holding a match
 *   opens, -1 for none
 * @conditions: #LfLootCondition bits in use
 * @tier_min: with %LF_LOOT_COND_TIER_MIN, an #LfItemTier; an item of
 *   %LF_ITEM_TIER_NONE (classic loot) counts as common
 * @tier_max: with %LF_LOOT_COND_TIER_MAX
 * @value_min: with %LF_LOOT_COND_VALUE_MIN (value of the stack; gold
 *   pieces count as their amount)
 * @value_max: with %LF_LOOT_COND_VALUE_MAX
 * @weight_min: with %LF_LOOT_COND_WEIGHT_MIN (kilograms of the stack)
 * @weight_max: with %LF_LOOT_COND_WEIGHT_MAX
 * @per_weight_min: with %LF_LOOT_COND_PER_WEIGHT_MIN (weightless items
 *   with a value count as infinitely good, weightless worthless ones as 0)
 * @per_weight_max: with %LF_LOOT_COND_PER_WEIGHT_MAX
 * @kinds: with %LF_LOOT_COND_KINDS, bit (1 << #LfLootKind) set
 * @slots: with %LF_LOOT_COND_SLOTS, bit (1 << #LfLootSlot) set
 * @armor_weights: with %LF_LOOT_COND_ARMOR_WEIGHTS, bit (1 <<
 *   #LfArmorWeight) set
 * @materials: (element-type utf8) (nullable): with
 *   %LF_LOOT_COND_MATERIALS, material nicks ("iron" .. "daedric",
 *   "leather", "chain"; see lf_loot_item_material())
 * @enchanted: with %LF_LOOT_COND_ENCHANTED
 * @new_appearance: with %LF_LOOT_COND_NEW_APPEARANCE
 * @usable: with %LF_LOOT_COND_USABLE
 * @text: (nullable): with %LF_LOOT_COND_TEXT
 * @predicates: (element-type utf8) (nullable): with
 *   %LF_LOOT_COND_PREDICATES, names handlers of the
 *   %LF_HOOK_LOOT_FILTER_PREDICATE hook decide
 *
 * One rule.  Reference counted; change it only through the setters (they
 * keep @conditions in step) or before it is added to a filter.
 */
typedef struct {
	gchar        *name;
	gboolean      enabled;
	LfLootAction  action;
	gboolean      has_color;
	gfloat        color[3];
	gint          sound;
	guint         conditions;
	gint          tier_min;
	gint          tier_max;
	gdouble       value_min;
	gdouble       value_max;
	gdouble       weight_min;
	gdouble       weight_max;
	gdouble       per_weight_min;
	gdouble       per_weight_max;
	guint         kinds;
	guint         slots;
	guint         armor_weights;
	GPtrArray    *materials;
	LfLootTri     enchanted;
	LfLootTri     new_appearance;
	LfLootTri     usable;
	gchar        *text;
	GPtrArray    *predicates;

	/*< private >*/
	gint          ref_count;
} LfLootRule;

GType lf_loot_rule_get_type(void) G_GNUC_CONST;

/**
 * lf_loot_rule_new:
 * @name: the rule's name
 * @action: what it does
 *
 * Returns: (transfer full): an enabled rule with no conditions
 */
LfLootRule *
lf_loot_rule_new(
	const gchar  *name,
	LfLootAction  action
);

/**
 * lf_loot_rule_ref:
 * @self: a rule
 *
 * Returns: (transfer full): @self
 */
LfLootRule *
lf_loot_rule_ref(LfLootRule *self);

/**
 * lf_loot_rule_unref:
 * @self: a rule
 *
 * Drops a reference.
 */
void
lf_loot_rule_unref(LfLootRule *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfLootRule, lf_loot_rule_unref)

/**
 * lf_loot_rule_copy:
 * @self: a rule
 *
 * Returns: (transfer full): an independent copy
 */
LfLootRule *
lf_loot_rule_copy(const LfLootRule *self);

/**
 * lf_loot_rule_set_tier_range:
 * @self: a rule
 * @min: an #LfItemTier, -1 to clear the lower bound
 * @max: an #LfItemTier, -1 to clear the upper bound
 */
void
lf_loot_rule_set_tier_range(
	LfLootRule *self,
	gint        min,
	gint        max
);

/**
 * lf_loot_rule_set_value_range:
 * @self: a rule
 * @min: gold, negative to clear the lower bound
 * @max: gold, negative to clear the upper bound
 */
void
lf_loot_rule_set_value_range(
	LfLootRule *self,
	gdouble     min,
	gdouble     max
);

/**
 * lf_loot_rule_set_weight_range:
 * @self: a rule
 * @min: kilograms, negative to clear the lower bound
 * @max: kilograms, negative to clear the upper bound
 */
void
lf_loot_rule_set_weight_range(
	LfLootRule *self,
	gdouble     min,
	gdouble     max
);

/**
 * lf_loot_rule_set_per_weight_range:
 * @self: a rule
 * @min: gold per kilogram, negative to clear the lower bound
 * @max: gold per kilogram, negative to clear the upper bound
 */
void
lf_loot_rule_set_per_weight_range(
	LfLootRule *self,
	gdouble     min,
	gdouble     max
);

/**
 * lf_loot_rule_set_kinds:
 * @self: a rule
 * @mask: bits (1 << #LfLootKind); 0 clears the condition
 */
void
lf_loot_rule_set_kinds(
	LfLootRule *self,
	guint       mask
);

/**
 * lf_loot_rule_set_slots:
 * @self: a rule
 * @mask: bits (1 << #LfLootSlot); 0 clears the condition
 */
void
lf_loot_rule_set_slots(
	LfLootRule *self,
	guint       mask
);

/**
 * lf_loot_rule_set_armor_weights:
 * @self: a rule
 * @mask: bits (1 << #LfArmorWeight); 0 clears the condition
 */
void
lf_loot_rule_set_armor_weights(
	LfLootRule *self,
	guint       mask
);

/**
 * lf_loot_rule_set_materials:
 * @self: a rule
 * @materials: (array zero-terminated=1) (nullable): material nicks,
 *   %NULL or empty clears the condition
 */
void
lf_loot_rule_set_materials(
	LfLootRule         *self,
	const gchar *const *materials
);

/**
 * lf_loot_rule_set_enchanted:
 * @self: a rule
 * @value: yes, no, or any to clear
 */
void
lf_loot_rule_set_enchanted(
	LfLootRule *self,
	LfLootTri   value
);

/**
 * lf_loot_rule_set_new_appearance:
 * @self: a rule
 * @value: yes, no, or any to clear
 */
void
lf_loot_rule_set_new_appearance(
	LfLootRule *self,
	LfLootTri   value
);

/**
 * lf_loot_rule_set_usable:
 * @self: a rule
 * @value: yes, no, or any to clear
 */
void
lf_loot_rule_set_usable(
	LfLootRule *self,
	LfLootTri   value
);

/**
 * lf_loot_rule_set_text:
 * @self: a rule
 * @text: (nullable): the name text, %NULL or "" clears the condition
 */
void
lf_loot_rule_set_text(
	LfLootRule  *self,
	const gchar *text
);

/**
 * lf_loot_rule_set_predicates:
 * @self: a rule
 * @predicates: (array zero-terminated=1) (nullable): predicate names,
 *   %NULL or empty clears the condition
 */
void
lf_loot_rule_set_predicates(
	LfLootRule         *self,
	const gchar *const *predicates
);

/**
 * lf_loot_rule_set_color:
 * @self: a rule
 * @has_color: whether the rule highlights
 * @red: 0 .. 1
 * @green: 0 .. 1
 * @blue: 0 .. 1
 */
void
lf_loot_rule_set_color(
	LfLootRule *self,
	gboolean    has_color,
	gfloat      red,
	gfloat      green,
	gfloat      blue
);

/**
 * lf_loot_rule_describe:
 * @self: a rule
 *
 * Returns: (transfer full): the rule's conditions in a few words
 *   ("tier >= rare, value >= 100"), "everything" without conditions
 */
gchar *
lf_loot_rule_describe(const LfLootRule *self);

/**
 * lf_loot_rule_to_yaml:
 * @self: a rule
 *
 * Returns: (transfer full): the rule as one YAML mapping
 */
gchar *
lf_loot_rule_to_yaml(const LfLootRule *self);

/**
 * lf_loot_rule_new_from_yaml:
 * @yaml: one rule as a YAML mapping ("name", "action", "enabled",
 *   "color", "sound", "when" with the conditions)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the rule, or %NULL with
 *   %LF_ERROR_FAILED naming the offending key
 */
LfLootRule *
lf_loot_rule_new_from_yaml(
	const gchar  *yaml,
	GError      **error
);

/* --- LfLootDecision --- */

#define LF_TYPE_LOOT_DECISION (lf_loot_decision_get_type())

/**
 * LfLootDecision:
 * @action: what to do with the item
 * @rule_index: the deciding rule's place, -1 for the default action
 * @rule_name: (nullable): the deciding rule's name, %NULL for the default
 * @has_color: whether @color highlights the item
 * @color: highlight red, green, blue, 0 .. 1
 * @sound: the clip of the rule, -1 for none
 * @kept: whether a hide or leave decision was lifted to show because
 *   the item is a quest item or gold
 *
 * The result of lf_loot_filter_evaluate().
 */
typedef struct {
	LfLootAction  action;
	gint          rule_index;
	gchar        *rule_name;
	gboolean      has_color;
	gfloat        color[3];
	gint          sound;
	gboolean      kept;
} LfLootDecision;

GType lf_loot_decision_get_type(void) G_GNUC_CONST;

/**
 * lf_loot_decision_copy:
 * @self: a decision
 *
 * Returns: (transfer full): a copy
 */
LfLootDecision *
lf_loot_decision_copy(const LfLootDecision *self);

/**
 * lf_loot_decision_free:
 * @self: (nullable): a decision
 *
 * Frees a decision.
 */
void
lf_loot_decision_free(LfLootDecision *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfLootDecision, lf_loot_decision_free)

/* --- item classification --- */

/**
 * LfLootItemFunc:
 * @item: an item
 * @user_data: the closure data
 *
 * A question about an item (usable by the character, appearance not yet
 * collected).
 *
 * Returns: the answer
 */
typedef gboolean (*LfLootItemFunc)(
	LfItem   *item,
	gpointer  user_data
);

/**
 * lf_loot_classify_item:
 * @item: an item
 *
 * Returns: the item's #LfLootKind
 */
LfLootKind
lf_loot_classify_item(LfItem *item);

/**
 * lf_loot_item_slot:
 * @item: an item
 * @out_slot: (out): the #LfLootSlot
 *
 * Returns: %TRUE when the item can be equipped (and @out_slot is set)
 */
gboolean
lf_loot_item_slot(
	LfItem     *item,
	LfLootSlot *out_slot
);

/**
 * lf_loot_item_material:
 * @item: an item
 *
 * Returns: (transfer none) (nullable): the material nick ("leather",
 *   "chain", "iron", "steel", "silver", "elven", "dwarven", "mithril",
 *   "adamantium", "ebony", "orcish", "daedric") of armour and weapons,
 *   %NULL for everything else; static
 */
const gchar *
lf_loot_item_material(LfItem *item);

/**
 * lf_loot_item_is_protected:
 * @item: an item
 *
 * Returns: %TRUE for quest items and gold, which the filter never hides
 *   or leaves behind
 */
gboolean
lf_loot_item_is_protected(LfItem *item);

/**
 * lf_loot_item_default_usable:
 * @item: an item
 * @user_data: (nullable): the player's #LfEntity (its career decides)
 *
 * The built-in "usable" test: the item can be equipped and the career
 * forbids neither its weapon group nor its material nor its armour
 * weight; potions, books and ingredients are always usable.  An
 * #LfLootItemFunc.
 *
 * Returns: whether the character can use the item
 */
gboolean
lf_loot_item_default_usable(
	LfItem   *item,
	gpointer  user_data
);

/* --- LfLootFilter --- */

#define LF_TYPE_LOOT_FILTER (lf_loot_filter_get_type())

G_DECLARE_FINAL_TYPE(LfLootFilter, lf_loot_filter, LF, LOOT_FILTER, GObject)

/**
 * LfLootFilter:
 *
 * A named profile: ordered #LfLootRule list, a default action, and two
 * switches: "enabled" (a disabled filter shows everything, the classic
 * game) and "show-hidden" (hidden items are listed anyway; the loot
 * window's toggle).  Properties: "name", "default-action"
 * (#LfLootAction), "enabled", "show-hidden".
 *
 * Signals: #LfLootFilter::changed after every edit.  Single-threaded.
 */

/**
 * LfLootFilter::changed:
 * @filter: the filter
 *
 * The rules, the default action or a switch changed.
 */

/**
 * lf_loot_filter_new:
 * @name: (nullable): the profile's name, "classic" when %NULL
 *
 * Returns: (transfer full): a disabled filter without rules whose
 *   default is %LF_LOOT_ACTION_SHOW (the classic game)
 */
LfLootFilter *
lf_loot_filter_new(const gchar *name);

/**
 * lf_loot_filter_get_name:
 * @self: a filter
 *
 * Returns: (transfer none): the profile's name
 */
const gchar *
lf_loot_filter_get_name(LfLootFilter *self);

/**
 * lf_loot_filter_set_name:
 * @self: a filter
 * @name: the new name
 */
void
lf_loot_filter_set_name(
	LfLootFilter *self,
	const gchar  *name
);

/**
 * lf_loot_filter_get_enabled:
 * @self: a filter
 *
 * Returns: whether the filter acts (otherwise everything is shown)
 */
gboolean
lf_loot_filter_get_enabled(LfLootFilter *self);

/**
 * lf_loot_filter_set_enabled:
 * @self: a filter
 * @enabled: whether it acts
 */
void
lf_loot_filter_set_enabled(
	LfLootFilter *self,
	gboolean      enabled
);

/**
 * lf_loot_filter_get_show_hidden:
 * @self: a filter
 *
 * Returns: whether hidden items are listed anyway
 */
gboolean
lf_loot_filter_get_show_hidden(LfLootFilter *self);

/**
 * lf_loot_filter_set_show_hidden:
 * @self: a filter
 * @show_hidden: whether to list hidden items
 */
void
lf_loot_filter_set_show_hidden(
	LfLootFilter *self,
	gboolean      show_hidden
);

/**
 * lf_loot_filter_get_default_action:
 * @self: a filter
 *
 * Returns: what happens to an item no rule matches
 */
LfLootAction
lf_loot_filter_get_default_action(LfLootFilter *self);

/**
 * lf_loot_filter_set_default_action:
 * @self: a filter
 * @action: the new default
 */
void
lf_loot_filter_set_default_action(
	LfLootFilter *self,
	LfLootAction  action
);

/**
 * lf_loot_filter_set_hooks:
 * @self: a filter
 * @hooks: (nullable): the hook bus custom predicates and the decision
 *   hook run on
 */
void
lf_loot_filter_set_hooks(
	LfLootFilter *self,
	LfHookBus    *hooks
);

/**
 * lf_loot_filter_set_usable_func:
 * @self: a filter
 * @func: (nullable) (scope notified): the "usable by the character"
 *   test; %NULL: nothing is usable
 * @user_data: closure data
 * @destroy: (nullable): frees @user_data
 */
void
lf_loot_filter_set_usable_func(
	LfLootFilter   *self,
	LfLootItemFunc  func,
	gpointer        user_data,
	GDestroyNotify  destroy
);

/**
 * lf_loot_filter_set_appearance_func:
 * @self: a filter
 * @func: (nullable) (scope notified): the "appearance not yet collected"
 *   test (U21.2's seam); %NULL: no appearance is new
 * @user_data: closure data
 * @destroy: (nullable): frees @user_data
 */
void
lf_loot_filter_set_appearance_func(
	LfLootFilter   *self,
	LfLootItemFunc  func,
	gpointer        user_data,
	GDestroyNotify  destroy
);

/**
 * lf_loot_filter_get_rule_count:
 * @self: a filter
 *
 * Returns: the number of rules
 */
guint
lf_loot_filter_get_rule_count(LfLootFilter *self);

/**
 * lf_loot_filter_get_rule:
 * @self: a filter
 * @index: a rule's place
 *
 * Returns: (transfer none) (nullable): the rule; change it through the
 *   setters and call lf_loot_filter_rule_changed()
 */
LfLootRule *
lf_loot_filter_get_rule(
	LfLootFilter *self,
	guint         index
);

/**
 * lf_loot_filter_rule_changed:
 * @self: a filter
 *
 * Tells the filter that a rule was edited in place (emits ::changed).
 */
void
lf_loot_filter_rule_changed(LfLootFilter *self);

/**
 * lf_loot_filter_add_rule:
 * @self: a filter
 * @rule: (transfer none): a rule; the filter keeps a reference
 *
 * Appends @rule.
 *
 * Returns: the rule's place
 */
guint
lf_loot_filter_add_rule(
	LfLootFilter *self,
	LfLootRule   *rule
);

/**
 * lf_loot_filter_insert_rule:
 * @self: a filter
 * @index: where to insert (past the end appends)
 * @rule: (transfer none): a rule
 *
 * Returns: the rule's place
 */
guint
lf_loot_filter_insert_rule(
	LfLootFilter *self,
	guint         index,
	LfLootRule   *rule
);

/**
 * lf_loot_filter_remove_rule:
 * @self: a filter
 * @index: a rule's place
 *
 * Returns: %TRUE when a rule was removed
 */
gboolean
lf_loot_filter_remove_rule(
	LfLootFilter *self,
	guint         index
);

/**
 * lf_loot_filter_move_rule:
 * @self: a filter
 * @index: a rule's place
 * @delta: places to move (negative: earlier, so it wins sooner)
 *
 * Returns: %TRUE when the rule moved (it stops at the ends)
 */
gboolean
lf_loot_filter_move_rule(
	LfLootFilter *self,
	guint         index,
	gint          delta
);

/**
 * lf_loot_filter_set_rule_enabled:
 * @self: a filter
 * @index: a rule's place
 * @enabled: whether the rule acts
 *
 * Returns: %TRUE when @index names a rule
 */
gboolean
lf_loot_filter_set_rule_enabled(
	LfLootFilter *self,
	guint         index,
	gboolean      enabled
);

/**
 * lf_loot_filter_find_rule:
 * @self: a filter
 * @name: a rule's name
 *
 * Returns: the first rule of that name, -1 when there is none
 */
gint
lf_loot_filter_find_rule(
	LfLootFilter *self,
	const gchar  *name
);

/**
 * lf_loot_filter_add_rule_from_yaml:
 * @self: a filter
 * @yaml: a rule as YAML (lf_loot_rule_new_from_yaml())
 * @error: return location for a #GError
 *
 * The script API's entry: parses and appends a rule.  A rule of the same
 * name replaces the old one in place (so a mod's setup can run twice).
 *
 * Returns: the rule's place, -1 with @error set when @yaml is bad
 */
gint
lf_loot_filter_add_rule_from_yaml(
	LfLootFilter  *self,
	const gchar   *yaml,
	GError       **error
);

/**
 * lf_loot_filter_clear_rules:
 * @self: a filter
 *
 * Removes every rule.
 */
void
lf_loot_filter_clear_rules(LfLootFilter *self);

/**
 * lf_loot_filter_applies_to:
 * @kind: a container kind
 *
 * Returns: whether the filter acts on containers of @kind: corpses and
 *   treasure piles; what the player dropped, shop shelves and house
 *   containers are never filtered
 */
gboolean
lf_loot_filter_applies_to(LfContainerKind kind);

/**
 * lf_loot_filter_evaluate:
 * @self: a filter
 * @item: an item
 *
 * Runs the rules in order; the first enabled one whose conditions hold
 * decides, otherwise the default action.  A disabled filter always
 * decides %LF_LOOT_ACTION_SHOW.  The %LF_HOOK_LOOT_FILTER_DECIDE hook may
 * change the action; quest items and gold are lifted from hide / leave to
 * show last of all.
 *
 * Returns: (transfer full): the decision
 */
LfLootDecision *
lf_loot_filter_evaluate(
	LfLootFilter *self,
	LfItem       *item
);

/**
 * lf_loot_filter_rule_matches:
 * @self: a filter
 * @rule: a rule
 * @item: an item
 *
 * Returns: whether every condition of @rule holds for @item (ignores
 *   @rule's enabled switch)
 */
gboolean
lf_loot_filter_rule_matches(
	LfLootFilter     *self,
	const LfLootRule *rule,
	LfItem           *item
);

/**
 * lf_loot_filter_copy_from:
 * @self: a filter
 * @other: another filter
 *
 * Replaces @self's name, default action and rules by copies of @other's
 * (the switches, hooks and tests stay).
 */
void
lf_loot_filter_copy_from(
	LfLootFilter *self,
	LfLootFilter *other
);

/**
 * lf_loot_filter_to_yaml:
 * @self: a filter
 *
 * Returns: (transfer full): the profile as YAML ("version", "name",
 *   "default", "rules")
 */
gchar *
lf_loot_filter_to_yaml(LfLootFilter *self);

/**
 * lf_loot_filter_load_yaml:
 * @self: a filter
 * @yaml: a profile
 * @length: its length, -1 when zero-terminated
 * @error: return location for a #GError
 *
 * Replaces @self's name, default action and rules by the profile's.  The
 * whole profile is parsed first: on error @self is unchanged and
 * %LF_ERROR_FAILED names the offending rule and key.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_loot_filter_load_yaml(
	LfLootFilter  *self,
	const gchar   *yaml,
	gssize         length,
	GError       **error
);

/**
 * lf_loot_filter_load_file:
 * @self: a filter
 * @path: a profile file
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success (lf_loot_filter_load_yaml())
 */
gboolean
lf_loot_filter_load_file(
	LfLootFilter  *self,
	const gchar   *path,
	GError       **error
);

/**
 * lf_loot_filter_save_file:
 * @self: a filter
 * @path: where to write the profile (its directory is created)
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success
 */
gboolean
lf_loot_filter_save_file(
	LfLootFilter  *self,
	const gchar   *path,
	GError       **error
);

/* --- presets and profiles --- */

/**
 * lf_loot_filter_preset_names:
 *
 * Returns: (transfer none) (array zero-terminated=1): the built-in
 *   presets' nicks: "classic" (Off: show everything), "hoarder",
 *   "valuables" (only valuables), "rare-and-better"; static
 */
const gchar *const *
lf_loot_filter_preset_names(void);

/**
 * lf_loot_filter_preset_label:
 * @preset: a preset nick
 *
 * Returns: (transfer none) (nullable): the preset's display name, %NULL
 *   for an unknown nick; static
 */
const gchar *
lf_loot_filter_preset_label(const gchar *preset);

/**
 * lf_loot_filter_apply_preset:
 * @self: a filter
 * @preset: a preset nick
 *
 * Replaces @self's name, default action and rules by the preset's;
 * "classic" also switches the filter off, any other preset on.
 *
 * Returns: %FALSE for an unknown preset (nothing changes)
 */
gboolean
lf_loot_filter_apply_preset(
	LfLootFilter *self,
	const gchar  *preset
);

/**
 * lf_loot_filter_profile_dir:
 *
 * Returns: (transfer full): the directory of the profile files
 *   ("loot-filters" beside the user configuration)
 */
gchar *
lf_loot_filter_profile_dir(void);

/**
 * lf_loot_filter_profile_path:
 * @dir: (nullable): the profile directory, %NULL for the default
 * @name: a profile name
 *
 * Returns: (transfer full): the file of @name in @dir; the name is
 *   lowercased and anything but letters, digits, "_" and "-" becomes "-"
 */
gchar *
lf_loot_filter_profile_path(
	const gchar *dir,
	const gchar *name
);

/**
 * lf_loot_filter_list_profiles:
 * @dir: (nullable): the profile directory, %NULL for the default
 *
 * Returns: (transfer full) (array zero-terminated=1): the file names
 *   (without ".yaml") of the saved profiles, sorted
 */
gchar **
lf_loot_filter_list_profiles(const gchar *dir);

/**
 * lf_loot_filter_load_profile:
 * @self: a filter
 * @dir: (nullable): the profile directory, %NULL for the default
 * @name: a profile name or a preset nick
 * @error: return location for a #GError
 *
 * Loads the saved profile of that name, else the preset of that nick.
 * The filter's enabled switch follows the profile ("classic" is off).
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND when there is neither
 */
gboolean
lf_loot_filter_load_profile(
	LfLootFilter  *self,
	const gchar   *dir,
	const gchar   *name,
	GError       **error
);

/**
 * lf_loot_filter_save_profile:
 * @self: a filter
 * @dir: (nullable): the profile directory, %NULL for the default
 * @error: return location for a #GError
 *
 * Writes @self to its name's file in @dir.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_loot_filter_save_profile(
	LfLootFilter  *self,
	const gchar   *dir,
	GError       **error
);

/**
 * lf_loot_filter_delete_profile:
 * @dir: (nullable): the profile directory, %NULL for the default
 * @name: a profile name
 * @error: return location for a #GError
 *
 * Moves the profile's file to the desktop trash, else renames it to
 * ".bak" beside it (reversible either way).
 *
 * Returns: %TRUE when a file was set aside
 */
gboolean
lf_loot_filter_delete_profile(
	const gchar  *dir,
	const gchar  *name,
	GError      **error
);

/**
 * lf_loot_filter_save_options:
 * @path: (nullable): the YAML file, %NULL for the user configuration
 *   (lf_config_get_user_yaml_path())
 * @enabled: the value of loot.filter-enabled
 * @profile: the value of loot.filter-profile
 * @error: return location for a #GError
 *
 * Writes the two options into the configuration file, leaving every other
 * setting of the file as it is (command line overrides are never written).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_loot_filter_save_options(
	const gchar  *path,
	gboolean      enabled,
	const gchar  *profile,
	GError      **error
);

G_END_DECLS

#endif /* LF_LOOT_FILTER_H */
