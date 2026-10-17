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
 * The numbers come from data/tables/guilds.yaml (temples by their
 * deity's faction id, a "default" row for other deities), the rank
 * titles from the user's FALL.EXE (lf_guild_manager_load_names()).
 */

/**
 * LF_GUILD_RANK_NEVER:
 *
 * What lf_guild_get_service_rank() returns for a service the guild
 * never offers.
 */
#define LF_GUILD_RANK_NEVER (99)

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

/**
 * lf_guild_get_last_rank_change:
 * @self: an #LfGuild
 *
 * Returns: the classic minute of the player's last rank change (the
 *   join counts), 0 for a non-member
 */
guint32
lf_guild_get_last_rank_change(LfGuild *self);

/**
 * lf_guild_get_guild_skills:
 * @self: an #LfGuild
 *
 * Returns: (transfer full) (element-type LfSkill): the skills the rank
 *   requirements count (Guild.GuildSkills)
 */
GArray *
lf_guild_get_guild_skills(LfGuild *self);

/**
 * lf_guild_get_training_skills:
 * @self: an #LfGuild
 *
 * Returns: (transfer full) (element-type LfSkill): the skills the
 *   guild's trainers teach (empty for knightly orders and covens)
 */
GArray *
lf_guild_get_training_skills(LfGuild *self);

/**
 * lf_guild_get_training_max:
 * @self: an #LfGuild
 * @skill: a skill
 *
 * Returns: the highest skill value the guild trains to (50)
 */
gint
lf_guild_get_training_max(
	LfGuild *self,
	LfSkill  skill
);

/**
 * lf_guild_get_training_price:
 * @self: an #LfGuild
 * @level: the player's level
 *
 * Guild.GetTrainingPrice: 100 gold per level for members, 400 for
 * others.
 *
 * Returns: the price of one training session
 */
gint
lf_guild_get_training_price(
	LfGuild *self,
	gint     level
);

/**
 * lf_guild_get_service_rank:
 * @self: an #LfGuild
 * @service: a service
 *
 * Returns: the rank @service needs (-1 any visitor, 0 any member),
 *   %LF_GUILD_RANK_NEVER when the guild never offers it
 */
gint
lf_guild_get_service_rank(
	LfGuild        *self,
	LfGuildService  service
);

/**
 * lf_guild_can_access_service:
 * @self: an #LfGuild
 * @service: a service
 *
 * Guild.CanAccessService for the player's current rank (a non-member
 * has rank -1).
 *
 * Returns: %TRUE when the player may use @service
 */
gboolean
lf_guild_can_access_service(
	LfGuild        *self,
	LfGuildService  service
);

/**
 * lf_guild_can_access_library:
 * @self: an #LfGuild
 *
 * Returns: %TRUE when the rank opens the guild's library
 */
gboolean
lf_guild_can_access_library(LfGuild *self);

/**
 * lf_guild_reduced_cure_cost:
 * @self: an #LfGuild
 * @price: a cure price
 *
 * Temple.ReducedCureCost: Arkay's members pay (10 - rank) / 10.
 *
 * Returns: the price for the player
 */
gint
lf_guild_reduced_cure_cost(
	LfGuild *self,
	gint     price
);

/**
 * lf_guild_free_tavern_rooms:
 * @self: an #LfGuild
 * @region: the region the player is in
 *
 * KnightlyOrder.FreeTavernRooms: from rank 4, or in the order's region.
 *
 * Returns: %TRUE when taverns rent rooms for free
 */
gboolean
lf_guild_free_tavern_rooms(
	LfGuild *self,
	gint     region
);

/**
 * lf_guild_free_ship_travel:
 * @self: an #LfGuild
 *
 * Returns: %TRUE when ships carry the player for free (knights from
 *   rank 6)
 */
gboolean
lf_guild_free_ship_travel(LfGuild *self);

/**
 * lf_guild_fast_travel:
 * @self: an #LfGuild
 * @duration: a travel time
 *
 * Temple.FastTravel: Akatosh's members travel (95 - rank)% of the time.
 *
 * Returns: the travel time for the player
 */
gint
lf_guild_fast_travel(
	LfGuild *self,
	gint     duration
);

/**
 * lf_guild_deep_breath:
 * @self: an #LfGuild
 * @duration: a breath time
 *
 * Temple.DeepBreath: Kynareth's members hold their breath
 * (10 + rank) / 10 times as long.
 *
 * Returns: the breath time for the player
 */
gint
lf_guild_deep_breath(
	LfGuild *self,
	gint     duration
);

/**
 * lf_guild_get_avoid_death_chance:
 * @self: an #LfGuild
 *
 * Temple.AvoidDeath: Stendarr saves a member of rank r from a deadly
 * blow (not under water) with chance r in 50.
 *
 * Returns: the chance in percent
 */
gint
lf_guild_get_avoid_death_chance(LfGuild *self);

/**
 * lf_guild_get_skill_requirements:
 * @self: an #LfGuild
 * @rank: a rank (0 .. %LF_GUILD_RANK_COUNT - 1)
 * @high: (out) (optional): the value one guild skill needs
 * @low: (out) (optional): the value a second guild skill needs
 *
 * Guild.RankReqSkillHigh / RankReqSkillLow: @rank needs one of
 * lf_guild_get_guild_skills() at @high and another at @low.
 *
 * Returns: %FALSE when the guild has no such rank
 */
gboolean
lf_guild_get_skill_requirements(
	LfGuild *self,
	gint     rank,
	gint    *high,
	gint    *low
);

/**
 * lf_guild_calculate_rank:
 * @self: an #LfGuild
 * @player: the player entity (permanent skill values)
 * @reputation: the player's reputation with the guild's faction
 *
 * Guild.CalculateNewRank: the highest rank whose reputation the player
 * has and for which at least one guild skill reaches the rank's high
 * requirement and a second the low one; -1 (expulsion) for a negative
 * reputation, except the Thieves Guild and the Dark Brotherhood which
 * never expel (rank 0).
 *
 * Returns: the rank the player qualifies for
 */
gint
lf_guild_calculate_rank(
	LfGuild  *self,
	LfEntity *player,
	gint      reputation
);

/**
 * lf_guild_is_eligible:
 * @self: an #LfGuild
 * @player: the player entity
 * @reputation: the player's reputation with the guild's faction
 *
 * Guild.IsEligibleToJoin: the reputation of rank 0 and the skills of
 * rank 0 (one high, two in all).
 *
 * Returns: %TRUE when the player may join
 */
gboolean
lf_guild_is_eligible(
	LfGuild  *self,
	LfEntity *player,
	gint      reputation
);

G_END_DECLS

#endif /* LF_GUILD_H */
