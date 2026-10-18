/*
 * lf-bot-party.h - the party a bot brain belongs to
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  #LfBotParty is the abstract party a brain reads: the
 * leader it follows and assists, the members it heals and protects, the
 * focus (the foe the leader fights).  #LfBotLocalParty is the offline
 * party of the player and the bot companions; the online server adapts
 * its parties (M16) to the same interface.  See docs/bots/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOT_PARTY_H
#define LF_BOT_PARTY_H

#include <glib-object.h>

#include "lf-types.h"
#include "bots/lf-actor.h"

G_BEGIN_DECLS

#define LF_TYPE_BOT_PARTY (lf_bot_party_get_type())

G_DECLARE_INTERFACE(LfBotParty, lf_bot_party, LF, BOT_PARTY, GObject)

/**
 * LfBotPartyInterface:
 * @parent_iface: the parent interface
 * @get_leader: the member the others follow (may be a bot itself)
 * @get_size: the members, the leader included
 * @get_member: one member by index (0 .. size - 1)
 * @get_focus: the foe the party fights together (the leader's), %NULL
 *   for none
 *
 * What a brain knows of its party.
 */
struct _LfBotPartyInterface {
	GTypeInterface parent_iface;

	LfActor  *(*get_leader) (LfBotParty *self);
	guint     (*get_size)   (LfBotParty *self);
	LfActor  *(*get_member) (LfBotParty *self,
	                         guint       index);
	LfEntity *(*get_focus)  (LfBotParty *self);

	/*< private >*/
	gpointer padding[8];
};

/**
 * lf_bot_party_get_leader:
 * @self: an #LfBotParty
 *
 * Returns: (transfer none) (nullable): the leader
 */
LfActor *
lf_bot_party_get_leader(LfBotParty *self);

/**
 * lf_bot_party_get_size:
 * @self: an #LfBotParty
 *
 * Returns: the members, the leader included
 */
guint
lf_bot_party_get_size(LfBotParty *self);

/**
 * lf_bot_party_get_member:
 * @self: an #LfBotParty
 * @index: 0 .. size - 1
 *
 * Returns: (transfer none) (nullable): the member
 */
LfActor *
lf_bot_party_get_member(
	LfBotParty *self,
	guint       index
);

/**
 * lf_bot_party_get_focus:
 * @self: an #LfBotParty
 *
 * Returns: (transfer none) (nullable): the foe the party fights
 */
LfEntity *
lf_bot_party_get_focus(LfBotParty *self);

/**
 * lf_bot_party_has_entity:
 * @self: an #LfBotParty
 * @entity: an entity
 *
 * Returns: %TRUE when @entity is a member's body
 */
gboolean
lf_bot_party_has_entity(
	LfBotParty *self,
	LfEntity   *entity
);

/* --- the offline party --- */

#define LF_TYPE_BOT_LOCAL_PARTY (lf_bot_local_party_get_type())

G_DECLARE_FINAL_TYPE(LfBotLocalParty, lf_bot_local_party, LF, BOT_LOCAL_PARTY, GObject)

/**
 * lf_bot_local_party_new:
 * @leader: (nullable): the leader (referenced; the player's actor)
 *
 * Returns: (transfer full): a party of the leader alone
 */
LfBotLocalParty *
lf_bot_local_party_new(LfActor *leader);

/**
 * lf_bot_local_party_set_leader:
 * @self: an #LfBotLocalParty
 * @leader: (nullable): the new leader (also a member)
 */
void
lf_bot_local_party_set_leader(
	LfBotLocalParty *self,
	LfActor         *leader
);

/**
 * lf_bot_local_party_add:
 * @self: an #LfBotLocalParty
 * @member: an actor (referenced; once)
 *
 * Returns: %TRUE when @member joined
 */
gboolean
lf_bot_local_party_add(
	LfBotLocalParty *self,
	LfActor         *member
);

/**
 * lf_bot_local_party_remove:
 * @self: an #LfBotLocalParty
 * @member: a member
 *
 * The leader leaves only by lf_bot_local_party_set_leader().
 *
 * Returns: %TRUE when @member left
 */
gboolean
lf_bot_local_party_remove(
	LfBotLocalParty *self,
	LfActor         *member
);

/**
 * lf_bot_local_party_set_focus:
 * @self: an #LfBotLocalParty
 * @focus: (nullable): the foe the leader fights (weak)
 */
void
lf_bot_local_party_set_focus(
	LfBotLocalParty *self,
	LfEntity        *focus
);

G_END_DECLS

#endif /* LF_BOT_PARTY_H */
