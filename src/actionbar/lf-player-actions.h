/*
 * lf-player-actions.h - what the player's action bars and macros do
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  The player actions an action bar slot or a macro line
 * performs, with the game's own rules (the same paths the spellbook and
 * the inventory window take): find and cast a spell of the spellbook,
 * find and use a carried item (drink a potion, use a magic item's
 * power, put a wearable on or off, read a quest item), and the checks
 * a greyed-out button shows (spell points, a cast in progress).  See
 * docs/ui/action-bars.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PLAYER_ACTIONS_H
#define LF_PLAYER_ACTIONS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "magic/lf-effect-bundle.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * LF_PLAYER_ACTIONS_CAST_SECONDS:
 *
 * How long the hand's cast animation takes (seven steps of
 * %LF_SPELL_CAST_FRAME_SECONDS, Daggerfall Unity's FPSSpellCasting): the
 * spell slots' recovery, after which the next spell may be cast.
 */
#define LF_PLAYER_ACTIONS_CAST_SECONDS (7 * 0.04)

/**
 * lf_player_actions_find_spell:
 * @session: a session
 * @name: a spell name (case-insensitive) or "#N", a zero-based index of
 *   the spellbook
 *
 * Returns: (transfer none) (nullable): the player's spell
 */
LfEffectBundleSettings *
lf_player_actions_find_spell(
	LfSession   *session,
	const gchar *name
);

/**
 * lf_player_actions_get_spell_cost:
 * @session: a session
 * @spell: a spell
 *
 * Returns: the spell points the player pays for @spell (0 for a free
 *   one: a lycanthrope's shape change), -1 without a player
 */
gint
lf_player_actions_get_spell_cost(
	LfSession              *session,
	LfEffectBundleSettings *spell
);

/**
 * lf_player_actions_can_cast:
 * @session: a session
 * @spell: a spell
 * @error: return location for a #GError
 *
 * The checks before a cast: a living player, no cast in progress, the
 * spell points (unless god mode or `debug.unlimited-magicka`).
 *
 * Returns: %TRUE when @spell can be cast now; %LF_ERROR_NOT_ALLOWED with
 *   the reason otherwise
 */
gboolean
lf_player_actions_can_cast(
	LfSession               *session,
	LfEffectBundleSettings  *spell,
	GError                 **error
);

/**
 * lf_player_actions_cast_spell:
 * @session: a session
 * @spell: a spell of the player's spellbook
 * @error: return location for a #GError
 *
 * The spellbook's pick and the attack that releases it: @spell becomes
 * the ready spell and is cast at once (the hand's animation plays, the
 * spell leaves on its release frame).  A refusal (spell points,
 * silence, a spell-cast veto, a touch spell without a target) leaves no
 * spell readied.
 *
 * Returns: %TRUE when the cast began; %LF_ERROR_NOT_ALLOWED with the
 *   game's reason otherwise
 */
gboolean
lf_player_actions_cast_spell(
	LfSession               *session,
	LfEffectBundleSettings  *spell,
	GError                 **error
);

/**
 * lf_player_actions_find_item:
 * @session: a session
 * @what: an item's stable id ("123" or "#123") or its name
 *   (case-insensitive; the first carried item of that name)
 *
 * Returns: (transfer none) (nullable): the carried item
 */
LfItem *
lf_player_actions_find_item(
	LfSession   *session,
	const gchar *what
);

/**
 * lf_player_actions_item_is_usable:
 * @session: a session
 * @item: a carried item
 *
 * Returns: %TRUE for a potion, an item with a "used" power, a wearable
 *   or a quest item
 */
gboolean
lf_player_actions_item_is_usable(
	LfSession *session,
	LfItem    *item
);

/**
 * lf_player_actions_use_item:
 * @session: a session
 * @item: a carried item
 * @error: return location for a #GError
 *
 * The inventory window's use (Daggerfall Unity UseItem): a potion is
 * drunk (one bottle less), an item with a "used" power runs it, a
 * wearable is put on or taken off, a quest item shows its "used"
 * message; then %LF_HOOK_INVENTORY_CHANGED.  M11 (U11.3): first
 * %LF_HOOK_ITEM_USED (lf_player_actions_emit_item_used()); a mod that
 * consumes it has used the item ("mod").
 *
 * Returns: (transfer none) (nullable): what happened ("drink", "use",
 *   "equip", "unequip", "read", "mod"); %NULL with %LF_ERROR_NOT_ALLOWED (the
 *   game's reason, or an item that cannot be used)
 */
const gchar *
lf_player_actions_use_item(
	LfSession  *session,
	LfItem     *item,
	GError    **error
);

/**
 * lf_player_actions_notify_inventory:
 * @session: a session
 * @reason: what changed ("use", "equip", "unequip", "equip-set")
 * @item: (nullable): the item
 *
 * Emits %LF_HOOK_INVENTORY_CHANGED for the player, as the inventory
 * window does after a change.
 */
void
lf_player_actions_notify_inventory(
	LfSession   *session,
	const gchar *reason,
	LfItem      *item
);

/**
 * lf_player_actions_emit_item_used:
 * @session: a session
 * @item: a carried item the player uses
 *
 * M11 (U11.3): emits %LF_HOOK_ITEM_USED (consumable; subject the item;
 * fields "uid", "template", "group" (#LfItemGroup nick), "group-index",
 * "name", "count") before any classic use, for the inventory window and
 * lf_player_actions_use_item() alike.  A handler that consumes it has
 * used the item (Roleplay & Realism's bandage); the caller then reports
 * %LF_HOOK_INVENTORY_CHANGED with reason "use".
 *
 * Returns: %TRUE when a handler consumed the use
 */
gboolean
lf_player_actions_emit_item_used(
	LfSession *session,
	LfItem    *item
);

G_END_DECLS

#endif /* LF_PLAYER_ACTIONS_H */
