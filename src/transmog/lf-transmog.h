/*
 * lf-transmog.h - the appearance collection and transmogrification
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.2 (docs/items/transmog.org).  Nothing ported: the shape of
 * World of Warcraft's transmogrification and appearance collection taken
 * from how that game plays; World of Warcraft is not open source and none
 * of its code, text, art or data is used.
 *
 * Every wearable item (armour, shields, weapons, clothing; never the
 * named artifacts) has a stable appearance id: its template, material and
 * shape variant.  The session's #LfTransmog collects an appearance the
 * moment an item with it comes into the player's keeping, however it got
 * there (looted, bought, rewarded, crafted, picked up), so selling an item
 * unworn still leaves its appearance collected.  At a tailor's or an
 * armourer's counter an equipped item can then be drawn as any collected
 * appearance of the same slot and kind for gold, or have its slot hidden;
 * the item's stats never change.  Saved in the section "transmog" (the
 * collection, the outfits) and, account-wide, in the profile's
 * appearances.yaml; the look itself is part of the item's own state.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TRANSMOG_H
#define LF_TRANSMOG_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "items/lf-item.h"
#include "items/lf-item-tier.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_TRANSMOG_SAVE_SECTION:
 *
 * The save section of the appearance collection (version 1): the
 * character's collection with its favourites, the best gear tier each
 * appearance was seen at, and the saved outfits.
 */
#define LF_TRANSMOG_SAVE_SECTION "transmog"

/**
 * LF_TRANSMOG_STATE_VERSION:
 *
 * The inner layout version of lf_transmog_save_state() (its "version" key).
 */
#define LF_TRANSMOG_STATE_VERSION (1u)

/**
 * LF_TRANSMOG_ACCOUNT_FILE:
 *
 * The profile's account-wide collection file name, in the active
 * profile's data directory.
 */
#define LF_TRANSMOG_ACCOUNT_FILE "appearances.yaml"

/**
 * LF_TRANSMOG_HIDDEN_HEAD:
 *
 * The hidden look of the helm slot: the slot's item is not drawn.
 * Always known; the others are %LF_TRANSMOG_HIDDEN_SHOULDERS (both
 * pauldrons), %LF_TRANSMOG_HIDDEN_CLOAK (both cloak slots) and
 * %LF_TRANSMOG_HIDDEN_SHIRT (the shirt and robe slot).
 */
#define LF_TRANSMOG_HIDDEN_HEAD "hidden.head"

/**
 * LF_TRANSMOG_HIDDEN_SHOULDERS:
 *
 * The hidden look of the pauldron slots.
 */
#define LF_TRANSMOG_HIDDEN_SHOULDERS "hidden.shoulders"

/**
 * LF_TRANSMOG_HIDDEN_CLOAK:
 *
 * The hidden look of the cloak slots.
 */
#define LF_TRANSMOG_HIDDEN_CLOAK "hidden.cloak"

/**
 * LF_TRANSMOG_HIDDEN_SHIRT:
 *
 * The hidden look of the shirt and robe slot.
 */
#define LF_TRANSMOG_HIDDEN_SHIRT "hidden.shirt"

/**
 * LF_TRANSMOG_MIN_COST:
 *
 * The least a change of look costs, in gold, when the service is not
 * free (transmog.cost-percent above 0) and the look is not the item's own.
 */
#define LF_TRANSMOG_MIN_COST (5)

/**
 * LF_TRANSMOG_MAX_OUTFITS:
 *
 * How many outfits can be saved.
 */
#define LF_TRANSMOG_MAX_OUTFITS (20)

/**
 * LF_TRANSMOG_OUTFIT_NAME_MAX:
 *
 * The longest outfit name, in bytes.
 */
#define LF_TRANSMOG_OUTFIT_NAME_MAX (32)

/**
 * LfAppearanceState:
 * @LF_APPEARANCE_STATE_NONE: the item has no appearance to collect (not
 *   wearable, an artifact), or the feature is off
 * @LF_APPEARANCE_STATE_COLLECTED: the appearance is in the collection
 * @LF_APPEARANCE_STATE_NOT_COLLECTED: the appearance is not collected yet
 *
 * What lf_transmog_get_item_state() says about an item.  Nicks "none",
 * "collected", "not-collected".
 */
typedef enum {
	LF_APPEARANCE_STATE_NONE,
	LF_APPEARANCE_STATE_COLLECTED,
	LF_APPEARANCE_STATE_NOT_COLLECTED
} LfAppearanceState;

GType lf_appearance_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_APPEARANCE_STATE (lf_appearance_state_get_type())

/**
 * LfAppearanceFilter:
 * @LF_APPEARANCE_FILTER_ALL: every appearance
 * @LF_APPEARANCE_FILTER_COLLECTED: the collected ones
 * @LF_APPEARANCE_FILTER_UNCOLLECTED: the ones not collected yet
 *
 * The filter of lf_transmog_list() and the collections window.  Nicks
 * "all", "collected", "uncollected".
 */
typedef enum {
	LF_APPEARANCE_FILTER_ALL,
	LF_APPEARANCE_FILTER_COLLECTED,
	LF_APPEARANCE_FILTER_UNCOLLECTED
} LfAppearanceFilter;

GType lf_appearance_filter_get_type(void) G_GNUC_CONST;
#define LF_TYPE_APPEARANCE_FILTER (lf_appearance_filter_get_type())

/* ===== LfAppearance: one row of a listing ===== */

#define LF_TYPE_APPEARANCE (lf_appearance_get_type())

/**
 * LfAppearance:
 *
 * A reference-counted record of one appearance as listed by
 * lf_transmog_list(): its id, name, slot and kind, whether it is
 * collected or a favourite, the best gear tier it was collected at and
 * its inventory icon.
 */
typedef struct _LfAppearance LfAppearance;

GType lf_appearance_get_type(void) G_GNUC_CONST;

/**
 * lf_appearance_ref:
 * @self: an #LfAppearance
 *
 * Returns: (transfer full): @self with one more reference
 */
LfAppearance *
lf_appearance_ref(LfAppearance *self);

/**
 * lf_appearance_unref:
 * @self: (transfer full): an #LfAppearance
 *
 * Drops a reference.
 */
void
lf_appearance_unref(LfAppearance *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfAppearance, lf_appearance_unref)

/**
 * lf_appearance_get_id:
 * @self: an #LfAppearance
 *
 * Returns: (transfer none): the stable appearance id
 */
const gchar *
lf_appearance_get_id(LfAppearance *self);

/**
 * lf_appearance_get_name:
 * @self: an #LfAppearance
 *
 * Returns: (transfer none): what the appearance is called, such as
 *   "Daedric Cuirass" (hidden looks: "Hidden Helm")
 */
const gchar *
lf_appearance_get_name(LfAppearance *self);

/**
 * lf_appearance_get_slot:
 * @self: an #LfAppearance
 *
 * Returns: the equip slot the appearance is worn in
 */
LfEquipSlot
lf_appearance_get_slot(LfAppearance *self);

/**
 * lf_appearance_get_kind:
 * @self: an #LfAppearance
 *
 * Returns: (transfer none): the kind: what may take this look in its
 *   slot ("armor-leather", "armor-chain", "armor-plate", "shield",
 *   "clothing", "weapon-TYPE-1h", "weapon-TYPE-2h"; "hidden" for hidden
 *   looks)
 */
const gchar *
lf_appearance_get_kind(LfAppearance *self);

/**
 * lf_appearance_is_collected:
 * @self: an #LfAppearance
 *
 * Returns: %TRUE when the appearance is in the collection
 */
gboolean
lf_appearance_is_collected(LfAppearance *self);

/**
 * lf_appearance_is_favorite:
 * @self: an #LfAppearance
 *
 * Returns: %TRUE when the player marked it a favourite
 */
gboolean
lf_appearance_is_favorite(LfAppearance *self);

/**
 * lf_appearance_get_tier:
 * @self: an #LfAppearance
 *
 * Returns: the best gear tier an item with this appearance was held at
 *   (%LF_ITEM_TIER_NONE for an uncollected one)
 */
LfItemTier
lf_appearance_get_tier(LfAppearance *self);

/**
 * lf_appearance_get_icon:
 * @self: an #LfAppearance
 * @out_archive: (out) (optional): the image archive of the inventory icon
 * @out_record: (out) (optional): the record
 *
 * Returns: %TRUE when the appearance has an icon (hidden looks have none)
 */
gboolean
lf_appearance_get_icon(
	LfAppearance *self,
	gint         *out_archive,
	gint         *out_record
);

/* ===== LfTransmog ===== */

#define LF_TYPE_TRANSMOG (lf_transmog_get_type())

G_DECLARE_FINAL_TYPE(LfTransmog, lf_transmog, LF, TRANSMOG, GObject)

/**
 * LfTransmog:
 *
 * The session's appearance collection and transmogrification
 * (docs/items/transmog.org).  Signals: #LfTransmog::unlocked (id, name),
 * #LfTransmog::applied (item, look) and #LfTransmog::changed (anything
 * the windows show).
 */

/**
 * lf_transmog_attach:
 * @session: a session
 *
 * Creates the session's transmog state (once): the hooks that watch the
 * player's keeping, the save section "transmog", the profile's account
 * file (read now).  Without the item templates the collection still
 * tracks ids but lists nothing.
 *
 * Returns: (transfer none) (nullable): the transmog state
 */
LfTransmog *
lf_transmog_attach(LfSession *session);

/**
 * lf_transmog_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's transmog state
 */
LfTransmog *
lf_transmog_get_for_session(LfSession *session);

/**
 * lf_transmog_is_enabled:
 * @self: an #LfTransmog
 *
 * Returns: the option transmog.enabled
 */
gboolean
lf_transmog_is_enabled(LfTransmog *self);

/**
 * lf_transmog_sync:
 * @self: an #LfTransmog
 *
 * Follows the player's inventory: connects to the current player's
 * keeping when it changed (a new game, a load, lf_session_set_player())
 * and collects every appearance already in it.  The hooks and the
 * session's updates call this; call it right after replacing the
 * player when items may change hands before the next tick.
 */
void
lf_transmog_sync(LfTransmog *self);

/* --- appearance ids --- */

/**
 * lf_transmog_get_appearance_id:
 * @item: an #LfItem
 *
 * The appearance id of @item's own look, ignoring any transmog:
 * "gG.tT.mM.vV" for group G, template T, material M and shape variant V.
 *
 * Returns: (transfer full) (nullable): the id, %NULL for an item with no
 *   appearance to collect (not worn on the body, an artifact)
 */
gchar *
lf_transmog_get_appearance_id(LfItem *item);

/**
 * lf_transmog_is_hidden_id:
 * @id: an appearance id
 *
 * Returns: %TRUE for one of the hidden looks
 */
gboolean
lf_transmog_is_hidden_id(const gchar *id);

/**
 * lf_transmog_new_look_item:
 * @templates: the item template table
 * @id: an appearance id (not a hidden one)
 * @error: return location for a #GError
 *
 * Builds the stand-in item that shows @id: the template, material and
 * variant the id names, with no stats of anyone's.  It never enters an
 * inventory.
 *
 * Returns: (transfer full) (nullable): the item, %NULL with
 *   %LF_ERROR_INVALID_DATA for an id that names no known look
 */
LfItem *
lf_transmog_new_look_item(
	LfItemTemplateTable  *templates,
	const gchar          *id,
	GError              **error
);

/**
 * lf_transmog_visual_item:
 * @config: (nullable): the configuration (transmog.enabled), %NULL for on
 * @item: an #LfItem
 *
 * What to draw for @item: @item itself when it has no look (or the
 * feature is off), else the stand-in item of its look.  The paper doll,
 * the first person weapon view and the Morrowind bodies call this; the
 * answer is cached on @item and never freed by the caller.  The seam for
 * online peers' bodies (M16): send each equipped slot's lf_item_get_look()
 * and draw the peer's items through this.
 *
 * Returns: (transfer none): the item to draw (not NULL; check
 *   lf_transmog_is_hidden_item() first)
 */
LfItem *
lf_transmog_visual_item(
	LfConfig *config,
	LfItem   *item
);

/**
 * lf_transmog_is_hidden_item:
 * @config: (nullable): the configuration, %NULL for on
 * @item: an #LfItem
 *
 * Returns: %TRUE when @item wears a hidden look: its slot is not drawn
 */
gboolean
lf_transmog_is_hidden_item(
	LfConfig *config,
	LfItem   *item
);

/* --- the collection --- */

/**
 * lf_transmog_note_item:
 * @self: an #LfTransmog
 * @item: an item that is in the player's keeping
 *
 * Collects @item's appearance (the hooks do this for every item that
 * comes in; scripts and tests may too).  A better gear tier updates the
 * tier the appearance is counted at.
 *
 * Returns: %TRUE when the appearance was new
 */
gboolean
lf_transmog_note_item(
	LfTransmog *self,
	LfItem     *item
);

/**
 * lf_transmog_is_collected:
 * @self: an #LfTransmog
 * @id: an appearance id
 *
 * Returns: %TRUE when @id is collected (the hidden looks always are)
 */
gboolean
lf_transmog_is_collected(
	LfTransmog  *self,
	const gchar *id
);

/**
 * lf_transmog_get_item_state:
 * @self: an #LfTransmog
 * @item: an #LfItem
 *
 * The seam for item tooltips (U21.3): whether the appearance of @item
 * is in the collection.
 *
 * Returns: the state; %LF_APPEARANCE_STATE_NONE when the feature is off
 *   or the item has no appearance
 */
LfAppearanceState
lf_transmog_get_item_state(
	LfTransmog *self,
	LfItem     *item
);

/**
 * lf_transmog_describe_item:
 * @self: an #LfTransmog
 * @item: an #LfItem
 *
 * The tooltip line of lf_transmog_get_item_state(), translated:
 * "Appearance collected" or "Appearance not collected".
 *
 * Returns: (transfer full) (nullable): the line, %NULL for no line
 */
gchar *
lf_transmog_describe_item(
	LfTransmog *self,
	LfItem     *item
);

/**
 * lf_transmog_get_count:
 * @self: an #LfTransmog
 *
 * Returns: how many appearances are collected
 */
guint
lf_transmog_get_count(LfTransmog *self);

/**
 * lf_transmog_get_total:
 * @self: an #LfTransmog
 *
 * Returns: how many appearances exist in the item tables (every
 *   template and material the item builders can make, with their shape
 *   variants)
 */
guint
lf_transmog_get_total(LfTransmog *self);

/**
 * lf_transmog_get_slot_count:
 * @self: an #LfTransmog
 * @slot: an equip slot
 * @out_total: (out) (optional): how many appearances the slot has
 *
 * Returns: how many of them are collected
 */
guint
lf_transmog_get_slot_count(
	LfTransmog  *self,
	LfEquipSlot  slot,
	guint       *out_total
);

/**
 * lf_transmog_get_tier_count:
 * @self: an #LfTransmog
 * @tier: a gear tier
 *
 * Returns: how many collected appearances were best held at @tier (an
 *   appearance only ever seen on classic items counts at
 *   %LF_ITEM_TIER_NONE)
 */
guint
lf_transmog_get_tier_count(
	LfTransmog  *self,
	LfItemTier   tier
);

/**
 * lf_transmog_list:
 * @self: an #LfTransmog
 * @slot: the slot to list, %LF_EQUIP_SLOT_NONE for every slot
 * @filter: which ones
 *
 * Returns: (transfer container) (element-type LfAppearance): the
 *   appearances by name
 */
GPtrArray *
lf_transmog_list(
	LfTransmog         *self,
	LfEquipSlot         slot,
	LfAppearanceFilter  filter
);

/**
 * lf_transmog_get_appearance:
 * @self: an #LfTransmog
 * @id: an appearance id
 *
 * Returns: (transfer full) (nullable): the record of @id, %NULL when it
 *   names nothing known
 */
LfAppearance *
lf_transmog_get_appearance(
	LfTransmog  *self,
	const gchar *id
);

/**
 * lf_transmog_set_favorite:
 * @self: an #LfTransmog
 * @id: a collected appearance id
 * @favorite: the mark
 *
 * Returns: %TRUE when @id is collected
 */
gboolean
lf_transmog_set_favorite(
	LfTransmog  *self,
	const gchar *id,
	gboolean     favorite
);

/* --- transmogrification --- */

/**
 * lf_transmog_service_available:
 * @self: an #LfTransmog
 *
 * Returns: %TRUE when the player can have an item's look changed here:
 *   transmog.enabled, and the player stands inside a tailor's (clothing
 *   store), an armourer's or a weapon smith's, or transmog.anywhere is on
 */
gboolean
lf_transmog_service_available(LfTransmog *self);

/**
 * lf_transmog_get_kind:
 * @item: an #LfItem
 *
 * Returns: (transfer full) (nullable): the kind of @item's slot (see
 *   lf_appearance_get_kind()); a look can only go on an item of the same
 *   slot and kind
 */
gchar *
lf_transmog_get_kind(LfItem *item);

/**
 * lf_transmog_get_cost:
 * @self: an #LfTransmog
 * @item: an #LfItem
 * @look: (nullable): the appearance id to show, %NULL for the item's own
 *
 * Returns: the gold the change costs: 0 for putting the item's own look
 *   back (or with transmog.cost-percent 0), else that percentage of the
 *   item's value, at least %LF_TRANSMOG_MIN_COST
 */
gint
lf_transmog_get_cost(
	LfTransmog  *self,
	LfItem      *item,
	const gchar *look
);

/**
 * lf_transmog_can_apply:
 * @self: an #LfTransmog
 * @item: an #LfItem
 * @look: (nullable): the appearance id to show, %NULL for the item's own
 * @error: return location for a #GError
 *
 * Whether @item may show @look: the feature is on, the item has an
 * appearance, @look is collected (or a hidden look of the item's slot)
 * and of the item's slot and kind (armour weight, weapon type and hands,
 * clothing), and it is not what the item shows already.  Class and
 * proficiency restrictions do not apply: a look is cosmetic.
 *
 * Returns: %TRUE when apply would work (gold aside); else
 *   %LF_ERROR_NOT_ALLOWED with the reason
 */
gboolean
lf_transmog_can_apply(
	LfTransmog   *self,
	LfItem       *item,
	const gchar  *look,
	GError      **error
);

/**
 * lf_transmog_apply:
 * @self: an #LfTransmog
 * @item: an item of the player's keeping
 * @look: (nullable): the appearance id to show, %NULL for the item's own
 * @error: return location for a #GError
 *
 * Changes @item's look for lf_transmog_get_cost() gold.  Fires
 * %LF_HOOK_TRANSMOG_APPLIED and #LfTransmog::applied.  A refusal changes
 * nothing, gold included.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_transmog_apply(
	LfTransmog   *self,
	LfItem       *item,
	const gchar  *look,
	GError      **error
);

/**
 * lf_transmog_list_for_item:
 * @self: an #LfTransmog
 * @item: an #LfItem
 *
 * Returns: (transfer container) (element-type LfAppearance): the
 *   collected appearances @item could show (same slot and kind, not the
 *   one it shows), then the hidden look of its slot if any
 */
GPtrArray *
lf_transmog_list_for_item(
	LfTransmog *self,
	LfItem     *item
);

/* --- outfits --- */

/**
 * lf_transmog_save_outfit:
 * @self: an #LfTransmog
 * @name: the outfit's name (at most %LF_TRANSMOG_OUTFIT_NAME_MAX bytes)
 * @error: return location for a #GError
 *
 * Saves what the player's equipped items show now, slot by slot, under
 * @name (replacing an outfit of that name).
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED for a bad name, too
 *   many outfits or nothing worn that can be saved
 */
gboolean
lf_transmog_save_outfit(
	LfTransmog   *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_transmog_apply_outfit:
 * @self: an #LfTransmog
 * @name: an outfit's name
 * @out_applied: (out) (optional): how many items took a look
 * @out_skipped: (out) (optional): the slots whose item is missing or
 *   cannot take the outfit's look
 * @error: return location for a #GError
 *
 * Gives every equipped item the look the outfit holds for its slot, for
 * the sum of the costs; all or nothing as far as the gold goes.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND for no such outfit,
 *   %LF_ERROR_NOT_ALLOWED when the gold falls short
 */
gboolean
lf_transmog_apply_outfit(
	LfTransmog   *self,
	const gchar  *name,
	guint        *out_applied,
	guint        *out_skipped,
	GError      **error
);

/**
 * lf_transmog_remove_outfit:
 * @self: an #LfTransmog
 * @name: an outfit's name
 *
 * Returns: %TRUE when it existed
 */
gboolean
lf_transmog_remove_outfit(
	LfTransmog  *self,
	const gchar *name
);

/**
 * lf_transmog_list_outfits:
 * @self: an #LfTransmog
 *
 * Returns: (transfer full): the outfits' names in the order they were saved
 */
GStrv
lf_transmog_list_outfits(LfTransmog *self);

/* --- saving --- */

/**
 * lf_transmog_save_state:
 * @self: an #LfTransmog
 *
 * Returns: (transfer full): the character's part: `a{sv}` with "version"
 *   (u, %LF_TRANSMOG_STATE_VERSION), "collection" (the
 *   %LRG_COLLECTION_VARIANT_TYPE of the collection), "tiers" (`a(su)`) and
 *   "outfits" (`a(sa(ss))`)
 */
GVariant *
lf_transmog_save_state(LfTransmog *self);

/**
 * lf_transmog_restore_state:
 * @self: an #LfTransmog
 * @state: what lf_transmog_save_state() returned
 * @error: return location for a #GError
 *
 * Replaces the collection and the outfits (then folds in the profile's
 * account file).  Malformed state fails with %LF_ERROR_INVALID_DATA and
 * changes nothing; a newer version fails with %LF_ERROR_UNKNOWN_VERSION.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_transmog_restore_state(
	LfTransmog  *self,
	GVariant    *state,
	GError     **error
);

/**
 * lf_transmog_reset_character:
 * @self: an #LfTransmog
 *
 * A new character: the collection is the profile's account file's (empty
 * without one), no outfits.
 */
void
lf_transmog_reset_character(LfTransmog *self);

/**
 * lf_transmog_set_account_file:
 * @self: an #LfTransmog
 * @path: (nullable): the account's file, %NULL for none (the collection
 *   is then the character's alone)
 *
 * Changes where the account-wide collection is kept.
 */
void
lf_transmog_set_account_file(
	LfTransmog  *self,
	const gchar *path
);

/**
 * lf_transmog_get_account_file:
 * @self: an #LfTransmog
 *
 * Returns: (transfer none) (nullable): the account's file
 */
const gchar *
lf_transmog_get_account_file(LfTransmog *self);

/**
 * lf_transmog_load_account:
 * @self: an #LfTransmog
 * @error: return location for a #GError
 *
 * Folds the account's file into the collection (a missing file adds
 * nothing).  A broken file fails with %LF_ERROR_INVALID_DATA and changes
 * nothing.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_transmog_load_account(
	LfTransmog  *self,
	GError     **error
);

/**
 * lf_transmog_save_account:
 * @self: an #LfTransmog
 * @error: return location for a #GError
 *
 * Writes the whole collection to the account's file (nothing without one).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_transmog_save_account(
	LfTransmog  *self,
	GError     **error
);

G_END_DECLS

#endif /* LF_TRANSMOG_H */
