/*
 * lf-action-bars.h - the player's action bars
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  World of Warcraft style action bars over libregnum's
 * action bar module: %LF_ACTION_BARS_MAX bars of %LF_ACTION_BAR_SLOTS
 * slots (#LrgActionBar; the first pages through `ui.action-bar-pages`
 * pages), each slot holding a spell of the spellbook, a carried item,
 * an equipment set (#LfEquipmentSets), a macro (#LfUserMacroBook) or an
 * input action (#LfActionSlotKind).  #LfActionBars is the bars' game
 * (#LrgActionSlotProvider): it says whether a slot can be used (spell
 * points, a cast in progress, nothing left), what count it shows (items
 * carried) and its cooldown (the cast's recovery), and uses it when its
 * key (`action-bar-B-S`, 1 .. = on the first bar) is pressed or it is
 * clicked, after %LF_HOOK_ACTION_USED.  `ui.action-bars` shows them
 * (off by default: classic Daggerfall has none); `ui.action-bar-count`
 * says how many, `ui.action-bar-shown` which.  Object data of the
 * session (lf_action_bars_attach()); saved as sections "action-bars"
 * and "equipment-sets".  The HUD is lf-ui-action-bars.h.  See
 * docs/ui/action-bars.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ACTION_BARS_H
#define LF_ACTION_BARS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "actionbar/lf-equipment-sets.h"

G_BEGIN_DECLS

/**
 * LF_ACTION_BARS_MAX:
 *
 * Bars a character has (`ui.action-bar-count` shows 1 .. this many).
 */
#define LF_ACTION_BARS_MAX (6)

/**
 * LF_ACTION_BAR_SLOTS:
 *
 * Slots of a bar (one page).
 */
#define LF_ACTION_BAR_SLOTS (12)

/**
 * LF_ACTION_BAR_MAX_PAGES:
 *
 * Pages the first bar may have (`ui.action-bar-pages`).
 */
#define LF_ACTION_BAR_MAX_PAGES (6)

/**
 * LF_ACTION_BARS_SAVE_SECTION:
 *
 * The save section of the bars.
 */
#define LF_ACTION_BARS_SAVE_SECTION "action-bars"

/**
 * LF_EQUIPMENT_SETS_SAVE_SECTION:
 *
 * The save section of the equipment sets.
 */
#define LF_EQUIPMENT_SETS_SAVE_SECTION "equipment-sets"

#define LF_TYPE_ACTION_BARS (lf_action_bars_get_type())

G_DECLARE_FINAL_TYPE(LfActionBars, lf_action_bars, LF, ACTION_BARS, GObject)

/**
 * lf_action_bars_attach:
 * @session: a session
 *
 * Creates the session's bars (once) and the equipment sets: their save
 * sections, the cooldowns' clock on %LF_HOOK_POST_UPDATE, the new
 * game's reset.
 *
 * Returns: (transfer none): the bars
 */
LfActionBars *
lf_action_bars_attach(LfSession *session);

/**
 * lf_action_bars_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the bars of the session
 */
LfActionBars *
lf_action_bars_get_for_session(LfSession *session);

/**
 * lf_action_bars_get_equipment_sets:
 * @self: an #LfActionBars
 *
 * Returns: (transfer none): the character's equipment sets
 */
LfEquipmentSets *
lf_action_bars_get_equipment_sets(LfActionBars *self);

/**
 * lf_action_bars_get_bar:
 * @self: an #LfActionBars
 * @bar: a bar, 0 .. %LF_ACTION_BARS_MAX - 1
 *
 * Returns: (transfer none) (nullable) (type GObject.Object): the
 *   #LrgActionBar
 */
gpointer
lf_action_bars_get_bar(
	LfActionBars *self,
	guint         bar
);

/**
 * lf_action_bars_get_enabled:
 * @self: an #LfActionBars
 *
 * Returns: `ui.action-bars`: whether the bars show and their keys act
 */
gboolean
lf_action_bars_get_enabled(LfActionBars *self);

/**
 * lf_action_bars_get_count:
 * @self: an #LfActionBars
 *
 * Returns: `ui.action-bar-count`: the bars in use
 */
guint
lf_action_bars_get_count(LfActionBars *self);

/**
 * lf_action_bars_is_shown:
 * @self: an #LfActionBars
 * @bar: a bar
 *
 * Returns: whether @bar is in use and listed in `ui.action-bar-shown`
 *   (and the bars are enabled)
 */
gboolean
lf_action_bars_is_shown(
	LfActionBars *self,
	guint         bar
);

/**
 * lf_action_bars_get_action_name:
 * @bar: a bar
 * @index: a slot
 *
 * Returns: (transfer full): the input action of a slot,
 *   "action-bar-<bar + 1>-<index + 1>"
 */
gchar *
lf_action_bars_get_action_name(
	guint bar,
	guint index
);

/**
 * lf_action_bars_parse_action_name:
 * @action: an input action
 * @out_bar: (out) (optional): its bar
 * @out_index: (out) (optional): its slot
 *
 * Returns: %TRUE for an "action-bar-B-S" name in range
 */
gboolean
lf_action_bars_parse_action_name(
	const gchar *action,
	guint       *out_bar,
	guint       *out_index
);

/* --- contents --- */

/**
 * lf_action_bars_place:
 * @self: an #LfActionBars
 * @bar: a bar
 * @index: a slot of its current page
 * @kind: what to put there
 * @id: the content: a spell's name, an item's stable id, an equipment
 *   set's name, a macro's id (or name), an input action
 * @error: return location for a #GError
 *
 * Puts content in a slot (the label and icon it has now are kept with
 * it).  The content must exist: the spell in the spellbook, the item
 * carried, the set saved, the macro written, the action bound or listed.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND for missing content,
 *   %LF_ERROR_INVALID_DATA for a slot out of range
 */
gboolean
lf_action_bars_place(
	LfActionBars      *self,
	guint              bar,
	guint              index,
	LfActionSlotKind   kind,
	const gchar       *id,
	GError           **error
);

/**
 * lf_action_bars_clear_slot:
 * @self: an #LfActionBars
 * @bar: a bar
 * @index: a slot of its current page
 *
 * Returns: %TRUE when the slot held something
 */
gboolean
lf_action_bars_clear_slot(
	LfActionBars *self,
	guint         bar,
	guint         index
);

/**
 * lf_action_bars_move:
 * @self: an #LfActionBars
 * @from_bar: a bar
 * @from_index: a slot of its current page
 * @to_bar: a bar
 * @to_index: a slot of its current page
 *
 * Moves a slot's content, swapping with what the target held (dragging
 * one button onto another, on one bar or across).
 *
 * Returns: %FALSE when a slot is out of range
 */
gboolean
lf_action_bars_move(
	LfActionBars *self,
	guint         from_bar,
	guint         from_index,
	guint         to_bar,
	guint         to_index
);

/**
 * lf_action_bars_get_kind:
 * @self: an #LfActionBars
 * @bar: a bar
 * @index: a slot of its current page
 * @out_kind: (out) (optional): what it holds
 *
 * Returns: (transfer none) (nullable): the content's id, %NULL for an
 *   empty slot
 */
const gchar *
lf_action_bars_get_kind(
	LfActionBars     *self,
	guint             bar,
	guint             index,
	LfActionSlotKind *out_kind
);

/**
 * lf_action_bars_describe:
 * @self: an #LfActionBars
 * @bar: a bar
 * @index: a slot of its current page
 * @out_icon: (out) (optional) (transfer full) (nullable): its icon name
 *   ("spell:N", a texture source, or %NULL for a text button)
 *
 * Returns: (transfer full) (nullable): the label to show (the spell's,
 *   item's, set's, macro's or action's current name, the kept one when
 *   the content is gone), %NULL for an empty slot
 */
gchar *
lf_action_bars_describe(
	LfActionBars  *self,
	guint          bar,
	guint          index,
	gchar        **out_icon
);

/**
 * lf_action_bars_query:
 * @self: an #LfActionBars
 * @bar: a bar
 * @index: a slot of its current page
 * @out_state: an `LrgActionSlotState` (libregnum) to fill with the
 *   slot's state now
 *
 * Returns: %FALSE for an empty slot
 */
gboolean
lf_action_bars_query(
	LfActionBars *self,
	guint         bar,
	guint         index,
	gpointer      out_state
);

/**
 * lf_action_bars_use:
 * @self: an #LfActionBars
 * @bar: a bar
 * @index: a slot of its current page
 * @error: return location for a #GError
 *
 * Uses a slot: %LF_HOOK_ACTION_USED may deny; a cooling down slot is
 * refused; then the spell is cast (and its recovery starts), the item
 * used, the set put on, the macro run (or stopped when it runs), the
 * action done.  Refusals carry the game's reason for the message line.
 *
 * Returns: %TRUE when the content was used; %LF_ERROR_NOT_FOUND for an
 *   empty slot or missing content, %LF_ERROR_NOT_ALLOWED otherwise
 */
gboolean
lf_action_bars_use(
	LfActionBars  *self,
	guint          bar,
	guint          index,
	GError       **error
);

/**
 * lf_action_bars_handle_action:
 * @self: an #LfActionBars
 * @action: an input action pressed
 *
 * With the bars enabled: "action-bar-B-S" uses that slot (refusals go to
 * the message line), "action-bar-page-next" / "action-bar-page-previous"
 * turn the first bar's page.
 *
 * Returns: %TRUE when @action was the bars'
 */
gboolean
lf_action_bars_handle_action(
	LfActionBars *self,
	const gchar  *action
);

/**
 * lf_action_bars_turn_page:
 * @self: an #LfActionBars
 * @bar: a bar
 * @forward: next (%TRUE) or previous page
 *
 * Returns: the new page
 */
guint
lf_action_bars_turn_page(
	LfActionBars *self,
	guint         bar,
	gboolean      forward
);

/**
 * lf_action_bars_note_cast:
 * @self: an #LfActionBars
 *
 * A spell was cast outside the bars (a macro's `/cast`): the spell
 * slots' recovery starts, as after a cast from a slot.
 */
void
lf_action_bars_note_cast(LfActionBars *self);

/**
 * lf_action_bars_do_action:
 * @self: an #LfActionBars
 * @action: an input action
 * @error: return location for a #GError
 *
 * Does @action as if its key was pressed (lf_input_trigger(): the game
 * acts on it the next frame).  Needs the game's input
 * (lf_action_bars_set_input()).
 *
 * Returns: %TRUE when queued; %LF_ERROR_NOT_ALLOWED without the game,
 *   %LF_ERROR_NOT_FOUND for an action the input does not know
 */
gboolean
lf_action_bars_do_action(
	LfActionBars  *self,
	const gchar   *action,
	GError       **error
);

/**
 * lf_action_bars_get_cooldown:
 * @self: an #LfActionBars
 * @category: a cooldown ("spell")
 * @out_duration: (out) (optional): its full length
 *
 * Returns: seconds left on @category
 */
gdouble
lf_action_bars_get_cooldown(
	LfActionBars *self,
	const gchar  *category,
	gdouble      *out_duration
);

/**
 * lf_action_bars_update:
 * @self: an #LfActionBars
 * @delta: seconds
 *
 * Advances the cooldowns (the session's post-update does it).
 */
void
lf_action_bars_update(
	LfActionBars *self,
	gdouble       delta
);

/**
 * lf_action_bars_set_input:
 * @self: an #LfActionBars
 * @input: (nullable): the game's input (weak), for "action" slots
 *
 * Without it (headless sessions) action slots are not usable.
 */
void
lf_action_bars_set_input(
	LfActionBars *self,
	LfInput      *input
);

/**
 * lf_action_bars_reset:
 * @self: an #LfActionBars
 *
 * Empties every bar, turns them to page 1, drops the sets and the
 * cooldowns (a new game).
 */
void
lf_action_bars_reset(LfActionBars *self);

/**
 * lf_action_bars_save_state:
 * @self: an #LfActionBars
 *
 * Returns: (transfer full): `a(uuuba(uu(ssss)))`, every bar's
 *   #LrgActionBar state, the save section "action-bars"
 */
GVariant *
lf_action_bars_save_state(LfActionBars *self);

/**
 * lf_action_bars_restore_state:
 * @self: an #LfActionBars
 * @state: lf_action_bars_save_state()'s value
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA leaves the bars
 *   unchanged
 */
gboolean
lf_action_bars_restore_state(
	LfActionBars  *self,
	GVariant      *state,
	GError       **error
);

G_END_DECLS

#endif /* LF_ACTION_BARS_H */
