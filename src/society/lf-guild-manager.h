/*
 * lf-guild-manager.h - the player's guild memberships and guild services
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.2 (m6-society), porting
 * Daggerfall Unity's GuildManager, Guilds/Services.cs (GuildNpcServices)
 * and DaggerfallGuildServicePopupWindow's rules (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop).  See docs/society/guilds.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GUILD_MANAGER_H
#define LF_GUILD_MANAGER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-bus.h"
#include "society/lf-faction-table.h"
#include "society/lf-guild.h"

G_BEGIN_DECLS

/**
 * LF_GUILD_MANAGER_STATE_VERSION:
 *
 * Version of lf_guild_manager_save_state()'s layout.
 */
#define LF_GUILD_MANAGER_STATE_VERSION (1u)

#define LF_TYPE_GUILD_MANAGER (lf_guild_manager_get_type())

G_DECLARE_FINAL_TYPE(LfGuildManager, lf_guild_manager, LF, GUILD_MANAGER, GObject)

/**
 * LfGuildManager:
 *
 * Every guild of a game (Daggerfall Unity's GuildManager): the
 * memberships with their ranks and the day of the last rank change,
 * joining (%LF_HOOK_FACTION_JOINED), the monthly promotion and demotion
 * checks (%LF_HOOK_GUILD_PROMOTED), expulsion, and which services an NPC
 * of a faction offers (GuildNpcServices).  The session owns one
 * (lf_session_get_guilds()), steps it every tick (the checks follow the
 * game clock) and saves it (section "guilds").
 */

/**
 * lf_guild_manager_new:
 * @factions: the game's faction table (reputations, guild groups)
 * @hooks: (nullable): the hook bus
 *
 * Returns: (transfer full): the manager, the player in no guild
 */
LfGuildManager *
lf_guild_manager_new(
	LfFactionTable *factions,
	LfHookBus      *hooks
);

/**
 * lf_guild_manager_get_guild:
 * @self: an #LfGuildManager
 * @faction_id: a faction id (a guild's, temple's or order's own, or of
 *   one of its NPCs)
 *
 * The guild a faction belongs to, created on first use.
 *
 * Returns: (transfer none) (nullable): the guild, %NULL when the
 *   faction belongs to none
 */
LfGuild *
lf_guild_manager_get_guild(
	LfGuildManager *self,
	gint            faction_id
);

/**
 * lf_guild_manager_get_guild_kind:
 * @self: an #LfGuildManager
 * @faction_id: a faction id
 *
 * Returns: the kind of guild the faction belongs to, %LF_GUILD_KIND_NONE
 */
LfGuildKind
lf_guild_manager_get_guild_kind(
	LfGuildManager *self,
	gint            faction_id
);

/**
 * lf_guild_manager_get_memberships:
 * @self: an #LfGuildManager
 *
 * Returns: (transfer full) (element-type gint): the faction ids of the
 *   guilds the player belongs to
 */
GArray *
lf_guild_manager_get_memberships(LfGuildManager *self);

/**
 * lf_guild_manager_is_member:
 * @self: an #LfGuildManager
 * @faction_id: a faction id
 *
 * Returns: %TRUE when the player belongs to the faction's guild
 */
gboolean
lf_guild_manager_is_member(
	LfGuildManager *self,
	gint            faction_id
);

/**
 * lf_guild_manager_get_rank:
 * @self: an #LfGuildManager
 * @faction_id: a faction id
 *
 * Returns: the player's rank in the faction's guild, -1 for none
 */
gint
lf_guild_manager_get_rank(
	LfGuildManager *self,
	gint            faction_id
);

/**
 * lf_guild_manager_can_join:
 * @self: an #LfGuildManager
 * @session: the session (the player's skills and reputation)
 * @faction_id: a faction id
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the player qualifies; %LF_ERROR_NOT_ALLOWED with
 *   the reason (reputation, skills, already a member, an enemy guild)
 */
gboolean
lf_guild_manager_can_join(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
);

/**
 * lf_guild_manager_join:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: a faction id
 * @error: return location for a #GError
 *
 * Joins at rank 0 and emits %LF_HOOK_FACTION_JOINED.
 *
 * Returns: %TRUE on success; the errors of lf_guild_manager_can_join()
 */
gboolean
lf_guild_manager_join(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
);

/**
 * lf_guild_manager_leave:
 * @self: an #LfGuildManager
 * @faction_id: a faction id
 * @expelled: an expulsion (reputation fell too low) rather than leaving
 *
 * Returns: %TRUE when the player was a member
 */
gboolean
lf_guild_manager_leave(
	LfGuildManager *self,
	gint            faction_id,
	gboolean        expelled
);

/**
 * lf_guild_manager_update:
 * @self: an #LfGuildManager
 * @session: the session (its clock, the player)
 *
 * Runs the rank checks that are due (Daggerfall Unity checks every 28
 * days since the last rank change): promotions emit
 * %LF_HOOK_GUILD_PROMOTED; demotions and expulsions post a message.
 * Called once per tick; cheap when nothing is due.
 *
 * Returns: the number of rank changes
 */
guint
lf_guild_manager_update(
	LfGuildManager *self,
	LfSession      *session
);

/**
 * lf_guild_manager_get_npc_services:
 * @self: an #LfGuildManager
 * @npc_faction_id: the faction of a guild NPC
 *
 * The services an NPC of the faction offers (GuildNpcServices), in the
 * service popup's order.
 *
 * Returns: (transfer full) (element-type LfGuildService): the services
 */
GArray *
lf_guild_manager_get_npc_services(
	LfGuildManager *self,
	gint            npc_faction_id
);

/**
 * lf_guild_manager_check_service:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the faction whose hall the player is in
 * @service: a service
 * @error: return location for a #GError
 *
 * Whether the player may use @service now (membership, rank, the
 * temple's deity, the Witches Festival); the windows ask before opening
 * the spellmaker, potion maker, item maker or a trade window.
 *
 * Returns: %TRUE when allowed; %LF_ERROR_NOT_ALLOWED with the reason
 */
gboolean
lf_guild_manager_check_service(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	LfGuildService   service,
	GError         **error
);

/**
 * lf_guild_manager_reset:
 * @self: an #LfGuildManager
 *
 * No memberships (a new game).
 */
void
lf_guild_manager_reset(LfGuildManager *self);

/**
 * lf_guild_manager_save_state:
 * @self: an #LfGuildManager
 *
 * `a{sv}` with "version" (u, %LF_GUILD_MANAGER_STATE_VERSION) and
 * "memberships" (`a(iix)`: faction id, rank, classic time of the last
 * rank change).
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_guild_manager_save_state(LfGuildManager *self);

/**
 * lf_guild_manager_restore_state:
 * @self: an #LfGuildManager
 * @state: a state from lf_guild_manager_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on error the manager is reset
 */
gboolean
lf_guild_manager_restore_state(
	LfGuildManager  *self,
	GVariant        *state,
	GError         **error
);

G_END_DECLS

#endif /* LF_GUILD_MANAGER_H */
