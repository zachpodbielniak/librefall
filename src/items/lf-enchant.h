/*
 * lf-enchant.h - enchanted items: payloads, held effects, the item maker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.5 (m5-items), following Daggerfall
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
 * (lf_item_get_enchantment(), mapped through the registry's enchantment
 * templates by classic type and parameter) followed by its custom ones.
 *
 * Returns: (transfer full) (element-type LfEnchantmentSettings): the
 *   settings (empty for an unenchanted item); contract stub: empty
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
 * damage, breaks and magic rounds call their payloads; durability loss
 * and used-up items are applied.
 *
 * Returns: the damage strikes add (0 otherwise); contract stub: 0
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
 * and breaking items, weapon strikes and magic rounds run
 * lf_enchant_do_payloads(), and held items reroll their effects every
 * %LF_ENCHANT_REROLL_HOURS.  The session calls it after creating the
 * magic system.  Contract stub: does nothing.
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
 *   item without usable enchantments; contract stub:
 *   %LF_ERROR_NOT_IMPLEMENTED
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
 *   use magic item window lists it); contract stub: %FALSE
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
 * `EnchantmentPoints` / FormulaHelper's item enchantment capacity by
 * template and material).
 *
 * Returns: the capacity; contract stub: 0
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
 * The item maker's running totals (DFU DaggerfallItemMakerWindow).
 * Contract stub: 0 and 0.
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
 * DFU `SetEnchantments`: replaces the item's enchantments (classic types
 * stay classic, custom ones custom), sets the name, runs the
 * %LF_PAYLOAD_FLAGS_ENCHANTED payloads.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED over capacity;
 *   contract stub: %LF_ERROR_NOT_IMPLEMENTED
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
