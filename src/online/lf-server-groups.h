/*
 * lf-server-groups.h - the realm server's parties and raid groups
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  #LfServerGroups is the authority for every group of
 * an #LfServer: membership on libregnum's LrgMmoGroup (invitations,
 * leaders, raid subgroups), loot rules and rolls, ready checks, the
 * members' vitals and positions replicated to each other, the kill
 * credit of members near each other, and the groups' persistence across
 * reconnects and restarts (the server store's "groups" record).  See
 * docs/online/parties.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_GROUPS_H
#define LF_SERVER_GROUPS_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-party.h"

G_BEGIN_DECLS

#define LF_TYPE_SERVER_GROUPS (lf_server_groups_get_type())
G_DECLARE_FINAL_TYPE(LfServerGroups, lf_server_groups, LF, SERVER_GROUPS, GObject)

/**
 * lf_server_groups_handle:
 * @self: an #LfServerGroups
 * @account: the playing sender
 * @opcode: the message's opcode
 * @payload: its validated payload
 *
 * Acts on a group message (%LF_ONLINE_OPCODE_PARTY .. %LF_ONLINE_OPCODE_LOOT).
 * A command the sender may not give is answered with a
 * %LF_PARTY_EVENT_REFUSED event and changes nothing.
 *
 * Returns: %FALSE when @opcode is not a group message
 */
gboolean
lf_server_groups_handle(
	LfServerGroups *self,
	const gchar    *account,
	guint           opcode,
	GVariant       *payload
);

/**
 * lf_server_groups_tick:
 * @self: an #LfServerGroups
 *
 * The groups' timers (invitations, ready checks, rolls, members offline
 * too long), the state of changed groups to their members (vitals and
 * positions at most twice a second), and the store when anything
 * changed.  The server calls it every tick.
 */
void
lf_server_groups_tick(LfServerGroups *self);

/**
 * lf_server_groups_load:
 * @self: an #LfServerGroups
 * @error: return location for a #GError
 *
 * Reads the groups from the server's store (every member offline until
 * they log in again).  A missing record is no group.
 *
 * Returns: %FALSE on a damaged or newer record
 */
gboolean
lf_server_groups_load(
	LfServerGroups  *self,
	GError         **error
);

/**
 * lf_server_groups_save:
 * @self: an #LfServerGroups
 * @error: return location for a #GError
 *
 * Writes every group to the server's store.
 *
 * Returns: %FALSE when the store failed
 */
gboolean
lf_server_groups_save(
	LfServerGroups  *self,
	GError         **error
);

/**
 * lf_server_groups_set_seed:
 * @self: an #LfServerGroups
 * @seed: a seed for the loot rolls
 *
 * Makes the rolls repeatable (tests); a new server seeds from the clock.
 */
void
lf_server_groups_set_seed(
	LfServerGroups *self,
	guint32         seed
);

/**
 * lf_server_groups_advance_clock:
 * @self: an #LfServerGroups
 * @seconds: seconds to move the groups' clock forward
 *
 * Moves the clock of the timers (invitations, ready checks, rolls,
 * offline members) forward, for tests.
 */
void
lf_server_groups_advance_clock(
	LfServerGroups *self,
	gdouble         seconds
);

/**
 * lf_server_groups_get_count:
 * @self: an #LfServerGroups
 *
 * Returns: the groups open now
 */
guint
lf_server_groups_get_count(LfServerGroups *self);

/**
 * lf_server_groups_list_members:
 * @self: an #LfServerGroups
 * @account: an account
 *
 * Returns: (transfer full) (nullable): the accounts of @account's group
 *   in member order, %NULL when @account is in none
 */
gchar **
lf_server_groups_list_members(
	LfServerGroups *self,
	const gchar    *account
);

/**
 * lf_server_groups_get_group_id:
 * @self: an #LfServerGroups
 * @account: an account
 *
 * Returns: the id of @account's group (stable while it lasts, kept by
 *   the store), 0 when @account is in none
 */
guint64
lf_server_groups_get_group_id(
	LfServerGroups *self,
	const gchar    *account
);

/**
 * lf_server_groups_get_leader:
 * @self: an #LfServerGroups
 * @account: an account
 *
 * Returns: (nullable): the leader of @account's group
 */
const gchar *
lf_server_groups_get_leader(
	LfServerGroups *self,
	const gchar    *account
);

/**
 * lf_server_groups_get_kind:
 * @self: an #LfServerGroups
 * @account: an account in a group
 *
 * Returns: the kind of @account's group (a party when in none)
 */
LfPartyKind
lf_server_groups_get_kind(
	LfServerGroups *self,
	const gchar    *account
);

/**
 * lf_server_groups_get_subgroup:
 * @self: an #LfServerGroups
 * @account: an account
 *
 * Returns: the raid subgroup of @account (from 1), 0 in a party or none
 */
guint
lf_server_groups_get_subgroup(
	LfServerGroups *self,
	const gchar    *account
);

/**
 * lf_server_groups_get_loot_rule:
 * @self: an #LfServerGroups
 * @account: an account
 *
 * Returns: the loot rule of @account's group (free-for-all in none)
 */
LfPartyLootRule
lf_server_groups_get_loot_rule(
	LfServerGroups *self,
	const gchar    *account
);

/**
 * lf_server_groups_share_loot:
 * @self: an #LfServerGroups
 * @account: the playing looter
 * @source: (nullable): where the items lie (a body's name)
 * @items: (transfer floating): the items, a(syuay) (name, #LfItemTier,
 *   value, state), held by the server
 * U17.1: hands out the items of a server-run room's body under the
 * looter's group rule.  The winners' items reach them through
 * #LfServerGroups::item-awarded (the shared world puts them into the
 * winner's realm inventory); the awards only announce them.
 * Returns: %FALSE when the looter keeps everything (no group, free for
 *   all, nobody near): the caller gives the items itself
 */
gboolean
lf_server_groups_share_loot(
	LfServerGroups *self,
	const gchar    *account,
	const gchar    *source,
	GVariant       *items
);

/**
 * LfServerGroups::item-awarded:
 * @groups: the #LfServerGroups
 * @account: the winner
 * @item: the item's name
 * @state: the item's state
 * U17.1: an item of a server-run room's body was awarded.
 */

G_END_DECLS

#endif /* LF_SERVER_GROUPS_H */
