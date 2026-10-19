/*
 * lf-item-tooltips.h - the item tooltip service
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.3 (docs/items/tooltips.org, docs/mods/tooltips.org).
 * #LfItemTooltips builds the World of Warcraft style tooltip of an item:
 * an #LrgTooltip made by ordered sections (#LfTooltipProvider), the
 * built-in ones (name, tier, flags, slot and kind, damage and armour,
 * material, durability, enchantments, affixes, sockets, set,
 * requirements, weight, stack, price, comparison deltas) and a mod's own.
 * It is the counterpart of WoW's GameTooltip hooks: a section is an
 * AddLine/AddDoubleLine author, %LF_HOOK_ITEM_TOOLTIP (and the "built"
 * signal) is OnTooltipSetItem, and sections can be hidden or moved.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ITEM_TOOLTIPS_H
#define LF_ITEM_TOOLTIPS_H

#include <glib-object.h>
#include <libregnum.h>
#include "lf-types.h"
#include "tooltip/lf-tooltip-provider.h"

G_BEGIN_DECLS

#define LF_TYPE_ITEM_TOOLTIPS (lf_item_tooltips_get_type())
G_DECLARE_FINAL_TYPE(LfItemTooltips, lf_item_tooltips, LF, ITEM_TOOLTIPS, GObject)

/**
 * LF_TOOLTIP_COLOR_WHITE:
 * LF_TOOLTIP_COLOR_GREY:
 * LF_TOOLTIP_COLOR_GREEN:
 * LF_TOOLTIP_COLOR_RED:
 * LF_TOOLTIP_COLOR_YELLOW:
 * LF_TOOLTIP_COLOR_GOLD:
 *
 * The colours of the built-in sections as 0xRRGGBBAA: plain text, quiet
 * text, a bonus or a gain, an unmet requirement or a loss, flags and
 * set names, and money.
 */
#define LF_TOOLTIP_COLOR_WHITE  (0xFFFFFFFFu)
#define LF_TOOLTIP_COLOR_GREY   (0x9D9D9DFFu)
#define LF_TOOLTIP_COLOR_GREEN  (0x1EFF00FFu)
#define LF_TOOLTIP_COLOR_RED    (0xFF2020FFu)
#define LF_TOOLTIP_COLOR_YELLOW (0xFFD100FFu)
#define LF_TOOLTIP_COLOR_GOLD   (0xFFD700FFu)

/**
 * lf_item_tooltips_new:
 *
 * A service without a session (tools and tests): the built-in sections,
 * no hook bus.
 *
 * Returns: (transfer full): the service
 */
LfItemTooltips *
lf_item_tooltips_new(void);

/**
 * lf_item_tooltips_set_hooks:
 * @self: an #LfItemTooltips
 * @hooks: (nullable): the hook bus %LF_HOOK_ITEM_TOOLTIP fires on
 *
 * lf_item_tooltips_attach() uses the session's bus; a service made with
 * lf_item_tooltips_new() has none until this.
 */
void
lf_item_tooltips_set_hooks(
	LfItemTooltips *self,
	LfHookBus      *hooks
);

/**
 * lf_item_tooltips_attach:
 * @session: an #LfSession
 *
 * The session's tooltip service (object data, made once): the built-in
 * sections, and %LF_HOOK_ITEM_TOOLTIP on the session's hook bus.  The
 * session calls it once; a second call returns the same service.
 *
 * Returns: (transfer none): the service
 */
LfItemTooltips *
lf_item_tooltips_attach(LfSession *session);

/**
 * lf_item_tooltips_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's service
 */
LfItemTooltips *
lf_item_tooltips_get_for_session(LfSession *session);

/**
 * lf_item_tooltips_add_provider:
 * @self: an #LfItemTooltips
 * @provider: (transfer none): a section
 * @owner: (nullable): the owner (a mod id) lf_item_tooltips_remove_owner()
 *   removes the section by
 * @error: return location for a #GError
 *
 * Adds a section.  An empty id, or one a section already has, is
 * %LF_ERROR_INVALID_DATA (nothing is added).
 *
 * Returns: %TRUE when added
 */
gboolean
lf_item_tooltips_add_provider(
	LfItemTooltips    *self,
	LfTooltipProvider *provider,
	const gchar       *owner,
	GError           **error
);

/**
 * lf_item_tooltips_add_section: (skip)
 * @self: an #LfItemTooltips
 * @id: the section's id
 * @priority: its place, lower first (the built-in sections are 50 ..
 *   950 in steps of 50: see docs/items/tooltips.org)
 * @owner: (nullable): the owner
 * @func: (scope notified) (closure user_data) (destroy notify): the section
 * @user_data: data for @func
 * @notify: (nullable): frees @user_data with the section
 * @error: return location for a #GError
 *
 * Adds a section made of a function (a #LfTooltipProvider underneath).
 *
 * Returns: %TRUE when added; see lf_item_tooltips_add_provider()
 */
gboolean
lf_item_tooltips_add_section(
	LfItemTooltips       *self,
	const gchar          *id,
	gint                  priority,
	const gchar          *owner,
	LfTooltipSectionFunc  func,
	gpointer              user_data,
	GDestroyNotify        notify,
	GError              **error
);

/**
 * lf_item_tooltips_remove_provider:
 * @self: an #LfItemTooltips
 * @id: a section id
 *
 * Returns: %TRUE when a section was removed
 */
gboolean
lf_item_tooltips_remove_provider(
	LfItemTooltips *self,
	const gchar    *id
);

/**
 * lf_item_tooltips_remove_owner:
 * @self: an #LfItemTooltips
 * @owner: an owner (a mod id)
 *
 * Removes every section an owner added (the mod host does it before a
 * mod unloads).
 *
 * Returns: how many sections were removed
 */
guint
lf_item_tooltips_remove_owner(
	LfItemTooltips *self,
	const gchar    *owner
);

/**
 * lf_item_tooltips_get_provider_ids:
 * @self: an #LfItemTooltips
 *
 * Returns: (transfer full): the section ids in the order they build,
 *   hidden ones included, %NULL terminated
 */
gchar **
lf_item_tooltips_get_provider_ids(LfItemTooltips *self);

/**
 * lf_item_tooltips_set_hidden:
 * @self: an #LfItemTooltips
 * @id: a section id (a section added later is hidden too)
 * @hidden: whether the section is left out of every tooltip
 *
 * Returns: %FALSE for an empty id
 */
gboolean
lf_item_tooltips_set_hidden(
	LfItemTooltips *self,
	const gchar    *id,
	gboolean        hidden
);

/**
 * lf_item_tooltips_is_hidden:
 * @self: an #LfItemTooltips
 * @id: a section id
 *
 * Returns: whether the section is hidden
 */
gboolean
lf_item_tooltips_is_hidden(
	LfItemTooltips *self,
	const gchar    *id
);

/**
 * lf_item_tooltips_set_priority:
 * @self: an #LfItemTooltips
 * @id: a section id
 * @priority: its new place, lower first; sections of equal priority
 *   build in the order they were added
 *
 * Moves a section (a built-in one too) for every later tooltip.
 *
 * Returns: %FALSE for an empty id
 */
gboolean
lf_item_tooltips_set_priority(
	LfItemTooltips *self,
	const gchar    *id,
	gint            priority
);

/**
 * lf_item_tooltips_reset_sections:
 * @self: an #LfItemTooltips
 *
 * Shows every section again and puts every priority back.
 */
void
lf_item_tooltips_reset_sections(LfItemTooltips *self);

/**
 * lf_item_tooltips_build: (skip)
 * @self: an #LfItemTooltips
 * @context: what to describe
 * @error: return location for a #GError
 *
 * Builds the tooltip: every section that is not hidden appends its lines
 * in priority order (lines without an id get their section's), then
 * %LF_HOOK_ITEM_TOOLTIP fires (handlers edit the tooltip through
 * lf_item_tooltips_get_building() or the lf.tooltip script functions),
 * then #LfItemTooltips::built.  Not reentrant from a section.
 *
 * Returns: (transfer full) (nullable): the tooltip, or %NULL with
 *   %LF_ERROR_FAILED when called while a tooltip is being built
 */
LrgTooltip *
lf_item_tooltips_build(
	LfItemTooltips    *self,
	LfTooltipContext  *context,
	GError           **error
);

/**
 * lf_item_tooltips_get_current:
 *
 * Returns: (transfer none) (nullable): the service that is building a
 *   tooltip right now (only inside a section, the hook or the "built"
 *   signal), %NULL otherwise
 */
LfItemTooltips *
lf_item_tooltips_get_current(void);

/**
 * lf_item_tooltips_get_building: (skip)
 * @self: an #LfItemTooltips
 *
 * Returns: (transfer none) (nullable): the tooltip being built, during a
 *   section, the hook and the "built" signal; %NULL otherwise
 */
LrgTooltip *
lf_item_tooltips_get_building(LfItemTooltips *self);

/**
 * lf_item_tooltips_get_building_context:
 * @self: an #LfItemTooltips
 *
 * Returns: (transfer none) (nullable): the context of the tooltip being built
 */
LfTooltipContext *
lf_item_tooltips_get_building_context(LfItemTooltips *self);

/**
 * lf_item_tooltips_set_compare_held:
 * @self: an #LfItemTooltips
 * @source: a name for the input holding the compare modifier ("keyboard",
 *   "pad": U21.1's controller layer reports its button the same way)
 * @held: whether that input holds the modifier now
 *
 * The comparison tooltip shows while any source holds the modifier.
 */
void
lf_item_tooltips_set_compare_held(
	LfItemTooltips *self,
	const gchar    *source,
	gboolean        held
);

/**
 * lf_item_tooltips_get_compare_held:
 * @self: an #LfItemTooltips
 *
 * Returns: whether any source holds the compare modifier
 */
gboolean
lf_item_tooltips_get_compare_held(LfItemTooltips *self);

/**
 * lf_item_tooltips_get_equipped_for:
 * @session: (nullable): a session
 * @item: an item
 *
 * The worn items @item would replace: what is in its slot, and in the
 * sibling slot of a pair (rings, amulets, bracelets, bracers, marks,
 * crystals), or a two-handed weapon's off hand.  The item itself is
 * never in the list.
 *
 * Returns: (transfer container) (element-type LfItem): the items, empty
 *   for an unequippable item or without a session
 */
GPtrArray *
lf_item_tooltips_get_equipped_for(
	LfSession *session,
	LfItem    *item
);

/**
 * LfItemTooltips::built: (skip)
 * @self: the service
 * @context: the #LfTooltipContext described
 * @tooltip: the finished #LrgTooltip; handlers may still edit it
 *
 * Runs after the sections and %LF_HOOK_ITEM_TOOLTIP (WoW's
 * OnTooltipSetItem) for C code that prefers a signal.
 */

G_END_DECLS

#endif /* LF_ITEM_TOOLTIPS_H */
