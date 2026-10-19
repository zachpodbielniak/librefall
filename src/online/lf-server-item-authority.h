/*
 * lf-server-item-authority.h - who decides what an item is worth on the
 * server: the item authority interface, market items and the default
 * structural rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  Everything the market trades enters it through an
 * #LfServerItemAuthority: an item a player offers or lists is claimed
 * (validated and, once the server runs the characters, taken from the
 * character), gold put into the purse likewise, and goods leaving the
 * market for a character are released to it.  M18's default,
 * #LfServerItemRules, has no server-side characters yet: it validates
 * an item state structurally (every field, its type and range, no quest
 * items, no gold stacks) and against the item templates when the server
 * has them.  M17's server-run rooms (U17.1) implement the interface on
 * their realm characters so a claim also proves possession.  See
 * docs/online/market.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_ITEM_AUTHORITY_H
#define LF_SERVER_ITEM_AUTHORITY_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item-tier.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* LfMarketItem                                                       */

/**
 * LfMarketItem:
 *
 * An item inside the market: its market id (a unique item of libregnum's
 * LrgMmoMarket), the item state the game restores it from, and what the
 * authority derived from that state for listings and search.  A
 * reference-counted boxed record; immutable once the market gave it an
 * id.
 */
typedef struct _LfMarketItem LfMarketItem;

GType lf_market_item_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MARKET_ITEM (lf_market_item_get_type())

/**
 * lf_market_item_new:
 * @state: (transfer none): the item state (lf_item_save_state())
 * @name: the name listings show
 * @group: the item group (an #LfItemGroup value)
 * @group_index: the index inside the group
 * @tier: the gear tier
 * @slot: the slot class (lf_market_slot_class())
 * @value: the item's value in gold
 *
 * An authority builds one when it accepts a claim; the market gives it
 * its id (lf_market_item_set_id()).
 *
 * Returns: (transfer full): the item
 */
LfMarketItem *
lf_market_item_new(
	GVariant    *state,
	const gchar *name,
	gint         group,
	gint         group_index,
	LfItemTier   tier,
	const gchar *slot,
	gint64       value
);

/**
 * lf_market_item_new_from_variant:
 * @record: an a{sv} from lf_market_item_to_variant()
 * @error: return location for a #GError
 *
 * Restores a stored item (house listings, mailboxes, trades).
 *
 * Returns: (transfer full) (nullable): the item, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfMarketItem *
lf_market_item_new_from_variant(
	GVariant  *record,
	GError   **error
);

/**
 * lf_market_item_ref:
 * @self: an #LfMarketItem
 *
 * Returns: (transfer full): @self
 */
LfMarketItem *
lf_market_item_ref(LfMarketItem *self);

/**
 * lf_market_item_unref:
 * @self: (transfer full): an #LfMarketItem
 */
void
lf_market_item_unref(LfMarketItem *self);

/**
 * lf_market_item_to_variant:
 * @self: an #LfMarketItem
 *
 * Returns: (transfer floating): a{sv} with "id" s, "state" a{sv}, "name"
 *   s, "group" i, "group-index" i, "tier" s, "slot" s, "value" x, "kind" s
 */
GVariant *
lf_market_item_to_variant(LfMarketItem *self);

/**
 * lf_market_item_get_id:
 * @self: an #LfMarketItem
 *
 * Returns: (transfer none) (nullable): the market id, %NULL before the
 *   market gave one
 */
const gchar *
lf_market_item_get_id(LfMarketItem *self);

/**
 * lf_market_item_set_id:
 * @self: an #LfMarketItem without an id
 * @id: the market id (a valid LrgMmoMarket id)
 *
 * For the market only: names the unique item it minted for @self.
 */
void
lf_market_item_set_id(
	LfMarketItem *self,
	const gchar  *id
);

/**
 * lf_market_item_get_state:
 * @self: an #LfMarketItem
 *
 * Returns: (transfer none): the item state
 */
GVariant *
lf_market_item_get_state(LfMarketItem *self);

/**
 * lf_market_item_get_name:
 * @self: an #LfMarketItem
 *
 * Returns: (transfer none): the listed name
 */
const gchar *
lf_market_item_get_name(LfMarketItem *self);

/**
 * lf_market_item_get_group:
 * @self: an #LfMarketItem
 *
 * Returns: the item group
 */
gint
lf_market_item_get_group(LfMarketItem *self);

/**
 * lf_market_item_get_group_index:
 * @self: an #LfMarketItem
 *
 * Returns: the index inside the group
 */
gint
lf_market_item_get_group_index(LfMarketItem *self);

/**
 * lf_market_item_get_tier:
 * @self: an #LfMarketItem
 *
 * Returns: the gear tier
 */
LfItemTier
lf_market_item_get_tier(LfMarketItem *self);

/**
 * lf_market_item_get_slot:
 * @self: an #LfMarketItem
 *
 * Returns: (transfer none): the slot class ("ring", "head", "none")
 */
const gchar *
lf_market_item_get_slot(LfMarketItem *self);

/**
 * lf_market_item_get_value:
 * @self: an #LfMarketItem
 *
 * Returns: the value in gold
 */
gint64
lf_market_item_get_value(LfMarketItem *self);

/**
 * lf_market_item_get_kind:
 * @self: an #LfMarketItem
 *
 * Returns: (transfer none): the item kind the price history is kept by,
 *   "GROUP:INDEX"
 */
const gchar *
lf_market_item_get_kind(LfMarketItem *self);

/**
 * lf_market_item_get_units:
 * @self: an #LfMarketItem
 *
 * The gaps unit: how many units the item holds, its state's "stack".
 *
 * Returns: the units, at least 1
 */
guint
lf_market_item_get_units(LfMarketItem *self);

/**
 * lf_market_item_new_part:
 * @self: an #LfMarketItem holding more than @units
 * @units: the units of the part, at least 1
 *
 * The gaps unit: a part of a stack, for a bulk listing's sale or a buy
 * order's fill: the same item with its state's "stack" set to @units and
 * no market id.
 *
 * Returns: (transfer full): the part
 */
LfMarketItem *
lf_market_item_new_part(
	LfMarketItem *self,
	guint         units
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMarketItem, lf_market_item_unref)

/* ------------------------------------------------------------------ */
/* LfServerItemAuthority                                              */

#define LF_TYPE_SERVER_ITEM_AUTHORITY (lf_server_item_authority_get_type())
G_DECLARE_INTERFACE(LfServerItemAuthority, lf_server_item_authority, LF, SERVER_ITEM_AUTHORITY, GObject)

/**
 * LfServerItemAuthorityInterface:
 * @parent_iface: the parent interface
 * @claim_item: validate an item a player hands to the market and take it
 *   from the player's character; returns the item without an id, or
 *   %NULL with an error (%LF_ERROR_INVALID_DATA for a bad item,
 *   %LF_ERROR_NOT_FOUND when the character does not have it)
 * @claim_gold: take gold from the player's character into the purse;
 *   %FALSE with an error when the character cannot pay
 * @release_item: give an item leaving the market to the player's
 *   character (it is also sent to the client)
 * @release_gold: give gold leaving the purse to the player's character
 * @claim_materials: take materials from the player's character into the
 *   realm materials (M18, U18.2); %NULL accepts every known material
 * @release_materials: give realm materials to the player's character
 *   (M18, U18.2); %NULL: the client adds them
 *
 * The server's authority over items and gold: the only way goods enter
 * or leave the market.
 */
struct _LfServerItemAuthorityInterface {
	GTypeInterface parent_iface;

	LfMarketItem *(*claim_item)   (LfServerItemAuthority  *self,
	                               const gchar            *account,
	                               GVariant               *state,
	                               const gchar            *name,
	                               const gchar            *slot,
	                               GError                **error);
	gboolean      (*claim_gold)   (LfServerItemAuthority  *self,
	                               const gchar            *account,
	                               gint64                  coins,
	                               GError                **error);
	void          (*release_item) (LfServerItemAuthority  *self,
	                               const gchar            *account,
	                               LfMarketItem           *item);
	void          (*release_gold) (LfServerItemAuthority  *self,
	                               const gchar            *account,
	                               gint64                  coins);
	gboolean      (*claim_materials)   (LfServerItemAuthority  *self,
	                                    const gchar            *account,
	                                    const gchar            *material,
	                                    LfItemTier              tier,
	                                    gint64                  count,
	                                    GError                **error);
	void          (*release_materials) (LfServerItemAuthority  *self,
	                                    const gchar            *account,
	                                    const gchar            *material,
	                                    LfItemTier              tier,
	                                    gint64                  count);
};

/**
 * lf_server_item_authority_claim_item:
 * @self: an #LfServerItemAuthority
 * @account: the verified account handing the item over
 * @state: the item state the client sent (untrusted)
 * @name: (nullable): the name the client shows (untrusted; used only
 *   when the authority has no templates to name it)
 * @slot: (nullable): the client's equip slot nick (likewise)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the accepted item, without an id
 */
LfMarketItem *
lf_server_item_authority_claim_item(
	LfServerItemAuthority  *self,
	const gchar            *account,
	GVariant               *state,
	const gchar            *name,
	const gchar            *slot,
	GError                **error
);

/**
 * lf_server_item_authority_claim_gold:
 * @self: an #LfServerItemAuthority
 * @account: the verified account
 * @coins: positive gold
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the gold may enter the purse
 */
gboolean
lf_server_item_authority_claim_gold(
	LfServerItemAuthority  *self,
	const gchar            *account,
	gint64                  coins,
	GError                **error
);

/**
 * lf_server_item_authority_release_item:
 * @self: an #LfServerItemAuthority
 * @account: the receiving account
 * @item: the item leaving the market
 */
void
lf_server_item_authority_release_item(
	LfServerItemAuthority *self,
	const gchar           *account,
	LfMarketItem          *item
);

/**
 * lf_server_item_authority_release_gold:
 * @self: an #LfServerItemAuthority
 * @account: the receiving account
 * @coins: gold leaving the purse
 */
void
lf_server_item_authority_release_gold(
	LfServerItemAuthority *self,
	const gchar           *account,
	gint64                 coins
);

/**
 * lf_server_item_authority_claim_materials:
 * @self: an #LfServerItemAuthority
 * @account: the verified account
 * @material: a material id (checked against the professions table by the
 *   caller)
 * @tier: its tier
 * @count: positive units
 * @error: return location for a #GError
 *
 * M18 (U18.2): whether materials may enter the realm materials.  An
 * authority without the vfunc accepts them.
 *
 * Returns: %TRUE when accepted
 */
gboolean
lf_server_item_authority_claim_materials(
	LfServerItemAuthority  *self,
	const gchar            *account,
	const gchar            *material,
	LfItemTier              tier,
	gint64                  count,
	GError                **error
);

/**
 * lf_server_item_authority_release_materials:
 * @self: an #LfServerItemAuthority
 * @account: the receiving account
 * @material: a material id
 * @tier: its tier
 * @count: units leaving the realm materials
 */
void
lf_server_item_authority_release_materials(
	LfServerItemAuthority *self,
	const gchar           *account,
	const gchar           *material,
	LfItemTier             tier,
	gint64                 count
);

/* ------------------------------------------------------------------ */
/* LfServerItemRules                                                  */

#define LF_TYPE_SERVER_ITEM_RULES (lf_server_item_rules_get_type())
G_DECLARE_FINAL_TYPE(LfServerItemRules, lf_server_item_rules, LF, SERVER_ITEM_RULES, GObject)

/**
 * lf_server_item_rules_new:
 * @templates: (nullable): the item templates, when the server has the
 *   game data; without them only the structure is checked
 * @max_gold: the most gold one claim may bring into a purse
 *
 * Returns: (transfer full): the default authority
 */
LfServerItemRules *
lf_server_item_rules_new(
	LfItemTemplateTable *templates,
	gint64               max_gold
);

/**
 * lf_server_item_rules_check_state:
 * @state: an untrusted item state
 * @error: return location for a #GError
 *
 * The structural check alone: every field lf_item_new_from_state()
 * reads, with its type and a sane range; no quest item, no gold stack.
 *
 * Returns: %TRUE when @state is acceptable
 */
gboolean
lf_server_item_rules_check_state(
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_SERVER_ITEM_AUTHORITY_H */
