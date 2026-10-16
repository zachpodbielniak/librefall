/*
 * lf-enchant.h - enchanted items: payloads, held effects, the item maker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.5 (m5-items), ported from Daggerfall
 * Unity's EntityEffectManager magic item handling (DoItemEnchantmentPayloads,
 * StartEquippedItem, StartHeldItem, UnequipHeldItem, UseItem,
 * RerollItemEffects), DaggerfallUnityItem's enchantment helpers
 * (GetCombinedEnchantmentSettings, SetEnchantments) and FormulaHelper's
 * enchantment costs (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  See docs/design/m5-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENCHANT_H
#define LF_ENCHANT_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "magic/lf-effect-types.h"

G_BEGIN_DECLS

/**
 * LF_ENCHANT_REROLL_HOURS:
 *
 * Game hours between rerolls of a held item's effects (DFU
 * `rerollMinimumHours`).
 */
#define LF_ENCHANT_REROLL_HOURS (6)

/**
 * lf_enchant_get_item_settings:
 * @item: an item
 * @registry: the effect registry
 *
 * DFU `GetCombinedEnchantmentSettings`: the item's classic enchantments
 * (lf_item_get_enchantment(); empty slots and unknown types skipped),
 * keyed by DFU's `EnchantmentTypes` name ("CastWhenUsed") or, for
 * %LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, the `ArtifactsSubTypes`
 * name of the parameter ("Azuras_Star"), followed by its custom ones.
 * When @registry holds the effect, its offer for the parameter
 * (lf_effect_find_enchantment_settings()) supplies the display names
 * and the cost; the item's type and parameters always win.
 *
 * Returns: (transfer full) (element-type LfEnchantmentSettings): the
 *   settings (empty for an unenchanted item)
 */
GPtrArray *
lf_enchant_get_item_settings(
	LfItem           *item,
	LfEffectRegistry *registry
);

/**
 * lf_enchant_do_payloads:
 * @manager: the item user's effect manager
 * @context: the payload moment (one #LfPayloadFlags bit)
 * @item: the item
 * @collection: (nullable): the collection holding it (used up items go)
 * @target: (nullable): the entity struck (%LF_PAYLOAD_FLAGS_STRIKES)
 * @source_damage: the strike's damage
 *
 * DFU `DoItemEnchantmentPayloads`: runs every enchantment of @item that
 * wants @context: equipped and held items start their bundles (held
 * bundles are %LF_BUNDLE_TYPE_HELD_MAGIC_ITEM bundles tied to the item),
 * unequipping removes them, used items cast their spell, strikes add
 * damage, breaks and magic rounds call their payloads (magic rounds and
 * rerolls only while the item's condition is above 0); durability loss
 * is applied (an item worn to 0 breaks: unequipped, breaks payloads,
 * removed from its collection) and used-up items leave @collection.
 * Enchantments whose effect is not registered are skipped.
 *
 * Returns: the damage strikes add (0 otherwise), never more negative
 *   than -@source_damage
 */
gint
lf_enchant_do_payloads(
	LfEffectManager  *manager,
	LfPayloadFlags    context,
	LfItem           *item,
	LfItemCollection *collection,
	LfEntity         *target,
	gint              source_damage
);

/**
 * lf_enchant_attach:
 * @session: the session (wires equip and unequip of the player)
 *
 * Connects the player's inventory and equipment so equipping, unequipping
 * and breaking items, weapon strikes (melee and ranged hits of any
 * entity, through %LF_HOOK_DAMAGE) and magic rounds run
 * lf_enchant_do_payloads(), and held items whose effects are
 * %LF_ENCHANT_REROLL_HOURS old reroll them when a rest ends (DFU
 * `RerollItemEffects`).  It follows the session's player across new
 * games (worn gear starts), loads (the restored bundles are kept) and
 * lf_session_set_player(), and lets the loot generator find the
 * session's MAGIC.DEF.  The session calls it once, after creating the
 * magic system; a second call does nothing.
 */
void
lf_enchant_attach(LfSession *session);

/**
 * lf_enchant_use_item:
 * @manager: the user's effect manager
 * @item: an item with a "cast when used" enchantment
 * @collection: (nullable): its collection
 * @error: return location for a #GError
 *
 * The use magic item window and the inventory's use mode: the
 * %LF_PAYLOAD_FLAGS_USED payloads (the spell becomes the ready spell
 * without cost, the item loses condition).
 *
 * Returns: %TRUE when something was used; %LF_ERROR_NOT_FOUND for an
 *   item without usable enchantments
 */
gboolean
lf_enchant_use_item(
	LfEffectManager   *manager,
	LfItem            *item,
	LfItemCollection  *collection,
	GError           **error
);

/**
 * lf_enchant_is_usable:
 * @item: an item
 * @registry: the effect registry
 *
 * Returns: %TRUE when an enchantment of @item has a "used" payload (the
 *   use magic item window lists it)
 */
gboolean
lf_enchant_is_usable(
	LfItem           *item,
	LfEffectRegistry *registry
);

/**
 * lf_enchant_get_capacity:
 * @item: an item
 *
 * The item maker's enchantment point capacity of @item (DFU
 * `GetItemEnchantmentPower`): the template's enchantment points plus
 * floor(points x the material multiplier) for weapons and plate armor
 * (data/tables/enchantments.yaml).
 *
 * Returns: the capacity
 */
gint
lf_enchant_get_capacity(LfItem *item);

/**
 * lf_enchant_get_settings_cost:
 * @registry: the effect registry
 * @settings: (element-type LfEnchantmentSettings): chosen enchantments
 * @out_points: (out) (optional): enchantment points used
 * @out_gold: (out) (optional): the gold price at the item maker
 *
 * The item maker's running totals (DFU DaggerfallItemMakerWindow): the
 * points are the costs of every enchantment a parent did not force
 * (side effects are negative), the gold is ten times the positive
 * costs, forced ones included.
 */
void
lf_enchant_get_settings_cost(
	LfEffectRegistry *registry,
	GPtrArray        *settings,
	gint             *out_points,
	gint             *out_gold
);

/**
 * lf_enchant_apply:
 * @item: the item to enchant
 * @registry: the effect registry
 * @settings: (element-type LfEnchantmentSettings): the enchantments
 * @name: (nullable): the item's new name
 * @owner: (nullable): the enchanting entity (enchanted payloads)
 * @error: return location for a #GError
 *
 * DFU `SetEnchantments`: everything is validated first; then the
 * %LF_PAYLOAD_FLAGS_ENCHANTED payloads run, @owner takes the item off
 * (with the old enchantments' unequip payloads), the enchantments are
 * replaced (with a custom parameter custom, otherwise classic; at most
 * ten), the item is identified and named.  The gold is the caller's.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED over capacity,
 *   %LF_ERROR_INVALID_DATA for no enchantments or one without key or
 *   without classic type and custom parameter
 */
gboolean
lf_enchant_apply(
	LfItem            *item,
	LfEffectRegistry  *registry,
	GPtrArray         *settings,
	const gchar       *name,
	LfEntity          *owner,
	GError           **error
);

G_END_DECLS

#endif /* LF_ENCHANT_H */
