/*
 * lf-server-bot-party.h - a server group as a bot party (M17, U17.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.3.  #LfServerBotParty is what a server bot's brain knows
 * of its group: the group of #LfServerGroups (U16.3) the bot belongs to,
 * its members as #LfServerActor<!-- -->s (bots and the people they
 * follow alike) with its leader, and the party's focus: the foe the
 * leader struck last.  #LfServerBots builds one per group with bots and
 * refreshes it from the groups as members come and go.  See
 * docs/online/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_BOT_PARTY_H
#define LF_SERVER_BOT_PARTY_H

#include <glib-object.h>

#include "lf-types.h"
#include "bots/lf-bot-party.h"
#include "online/lf-server-actor.h"

G_BEGIN_DECLS

#define LF_TYPE_SERVER_BOT_PARTY (lf_server_bot_party_get_type())

G_DECLARE_FINAL_TYPE(LfServerBotParty, lf_server_bot_party, LF, SERVER_BOT_PARTY, GObject)

/**
 * lf_server_bot_party_new:
 *
 * Returns: (transfer full): a party without members
 */
LfServerBotParty *
lf_server_bot_party_new(void);

/**
 * lf_server_bot_party_set_members:
 * @self: an #LfServerBotParty
 * @leader: (nullable): the leader's actor (also a member)
 * @members: (element-type LfServerActor): every member's actor, in the
 *   group's order (referenced)
 *
 * Replaces the members.
 */
void
lf_server_bot_party_set_members(
	LfServerBotParty *self,
	LfServerActor    *leader,
	GPtrArray        *members
);

/**
 * lf_server_bot_party_set_focus:
 * @self: an #LfServerBotParty
 * @focus: (nullable): the foe the party fights (weak)
 */
void
lf_server_bot_party_set_focus(
	LfServerBotParty *self,
	LfEntity         *focus
);

/**
 * lf_server_bot_party_has_account:
 * @self: an #LfServerBotParty
 * @account: an account
 *
 * Returns: whether @account is a member
 */
gboolean
lf_server_bot_party_has_account(
	LfServerBotParty *self,
	const gchar      *account
);

G_END_DECLS

#endif /* LF_SERVER_BOT_PARTY_H */
