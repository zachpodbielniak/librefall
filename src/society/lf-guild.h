/*
 * lf-guild.h - one guild, temple or order the player can deal with
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.2 (m6-society), porting
 * Daggerfall Unity's Game/Guilds (Guild, FightersGuild, MagesGuild,
 * ThievesGuild, DarkBrotherhood, Temple, KnightlyOrder, NonMemberGuild;
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/society/guilds.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GUILD_H
#define LF_GUILD_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

#define LF_TYPE_GUILD (lf_guild_get_type())

G_DECLARE_FINAL_TYPE(LfGuild, lf_guild, LF, GUILD, GObject)

/**
 * LfGuild:
 *
 * The rules of one joinable (or service-only) faction: which faction it
 * is, its #LfGuildKind, the player's membership and rank, the
 * reputation each rank needs (Daggerfall Unity's `rankReqReputation`
 * and skill requirements), the services a rank opens and the benefits
 * of membership (free healing, cheaper repairs, altered quest rewards,
 * resting in the hall).  #LfGuildManager owns the guilds of a game.
 *
 * The kind selects Daggerfall Unity's subclass behaviour inside the
 * implementation; scripts and windows only use the functions below.
 */

/**
 * lf_guild_new:
 * @kind: the guild's kind
 * @faction_id: the faction it belongs to (FACTION.TXT id; a temple's
 *   deity, a knightly order, a guild's root faction)
 *
 * Returns: (transfer full): the guild, the player not a member
 */
LfGuild *
lf_guild_new(
	LfGuildKind kind,
	gint        faction_id
);

/**
 * lf_guild_get_kind:
 * @self: an #LfGuild
 *
 * Returns: the guild's kind
 */
LfGuildKind
lf_guild_get_kind(LfGuild *self);

/**
 * lf_guild_get_faction_id:
 * @self: an #LfGuild
 *
 * Returns: the faction id
 */
gint
lf_guild_get_faction_id(LfGuild *self);

/**
 * lf_guild_is_member:
 * @self: an #LfGuild
 *
 * Returns: %TRUE when the player belongs to the guild
 */
gboolean
lf_guild_is_member(LfGuild *self);

/**
 * lf_guild_get_rank:
 * @self: an #LfGuild
 *
 * Returns: the player's rank (0 .. %LF_GUILD_RANK_COUNT - 1), -1 for a
 *   non-member
 */
gint
lf_guild_get_rank(LfGuild *self);

/**
 * lf_guild_get_rank_title:
 * @self: an #LfGuild
 * @rank: a rank, -1 for the player's
 *
 * Returns: (transfer none) (nullable): the rank's title, %NULL without
 *   one
 */
const gchar *
lf_guild_get_rank_title(
	LfGuild *self,
	gint     rank
);

/**
 * lf_guild_get_required_reputation:
 * @self: an #LfGuild
 * @rank: a rank
 *
 * Returns: the reputation with the guild's faction @rank needs
 */
gint
lf_guild_get_required_reputation(
	LfGuild *self,
	gint     rank
);

/**
 * lf_guild_offers_service:
 * @self: an #LfGuild
 * @service: a service
 *
 * Returns: %TRUE when the guild's halls offer @service at all (a rank
 *   may still be needed: lf_guild_manager_check_service())
 */
gboolean
lf_guild_offers_service(
	LfGuild        *self,
	LfGuildService  service
);

/**
 * lf_guild_can_rest:
 * @self: an #LfGuild
 *
 * Returns: %TRUE when the player may rest in the guild's halls
 */
gboolean
lf_guild_can_rest(LfGuild *self);

/**
 * lf_guild_hall_access_anytime:
 * @self: an #LfGuild
 *
 * Returns: %TRUE when the halls stay open to the player at night
 */
gboolean
lf_guild_hall_access_anytime(LfGuild *self);

/**
 * lf_guild_free_healing:
 * @self: an #LfGuild
 *
 * Returns: %TRUE when the guild heals the player for free
 */
gboolean
lf_guild_free_healing(LfGuild *self);

/**
 * lf_guild_alter_reward:
 * @self: an #LfGuild
 * @reward: a quest reward in gold
 *
 * Returns: the reward the guild pays a member of the player's rank
 */
gint
lf_guild_alter_reward(
	LfGuild *self,
	gint     reward
);

/**
 * lf_guild_reduced_repair_cost:
 * @self: an #LfGuild
 * @price: a repair price
 *
 * Returns: the price for the player
 */
gint
lf_guild_reduced_repair_cost(
	LfGuild *self,
	gint     price
);

/**
 * lf_guild_reduced_identify_cost:
 * @self: an #LfGuild
 * @price: an identify price
 *
 * Returns: the price for the player
 */
gint
lf_guild_reduced_identify_cost(
	LfGuild *self,
	gint     price
);

G_END_DECLS

#endif /* LF_GUILD_H */
