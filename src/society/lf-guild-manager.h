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

/**
 * LF_GUILD_VISIT_HEALED:
 *
 * lf_guild_manager_visit(): the temple healed the player for free.
 */
#define LF_GUILD_VISIT_HEALED (1u << 0)

/**
 * LF_GUILD_VISIT_MAGICKA:
 *
 * lf_guild_manager_visit(): the Mages Guild refilled a sorcerer's
 * magicka.
 */
#define LF_GUILD_VISIT_MAGICKA (1u << 1)

/**
 * LF_GUILD_VISIT_DAMAGED_ATTRIBUTES:
 *
 * lf_guild_manager_visit(): the temple offers to restore damaged
 * attributes (lf_guild_manager_restore_attributes()).
 */
#define LF_GUILD_VISIT_DAMAGED_ATTRIBUTES (1u << 2)

/**
 * LF_GUILD_SUMMON_FAILED:
 *
 * lf_guild_manager_summon(): the prince did not come (a coven's failure
 * also calls daedric foes).
 */
#define LF_GUILD_SUMMON_FAILED (0)

/**
 * LF_GUILD_SUMMON_BEFORE:
 *
 * lf_guild_manager_summon(): the prince came and remembers the player;
 * no new quest.
 */
#define LF_GUILD_SUMMON_BEFORE (1)

/**
 * LF_GUILD_SUMMON_QUEST:
 *
 * lf_guild_manager_summon(): the prince came and offers its quest.
 */
#define LF_GUILD_SUMMON_QUEST (2)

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
 * Also starts the Thieves Guild's or the Dark Brotherhood's initiation
 * quest when its letter is due and the player is outside (Daggerfall
 * Unity PlayerEntity.HandleStartingCrimeGuildQuests; see
 * lf_guild_manager_tally_crime()).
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
 * LF_GUILD_MANAGER_INVITE_SENT:
 *
 * The crime tally of a guild whose invitation was sent (Daggerfall Unity
 * PlayerEntity.InviteSent): no more tallying, no second letter.
 */
#define LF_GUILD_MANAGER_INVITE_SENT (100)

/**
 * lf_guild_manager_tally_crime:
 * @self: an #LfGuildManager
 * @session: the session (its clock)
 * @thieving: %TRUE for a theft (a picked lock, a picked pocket), %FALSE
 *   for a murder
 * @amount: how much the crime counts (1 a theft, 5 a murdered townsperson)
 *
 * Daggerfall Unity PlayerEntity.TallyCrimeGuildRequirements: the
 * Thieves Guild notices a thief at 10, the Dark Brotherhood a murderer
 * at 15; the guild's letter then comes three days later
 * (lf_guild_manager_update() starts the initiation quest the first time
 * the player is outside after that).  Nothing is counted once the
 * letter is due or was sent.
 */
void
lf_guild_manager_tally_crime(
	LfGuildManager *self,
	LfSession      *session,
	gboolean        thieving,
	guint           amount
);

/**
 * lf_guild_manager_get_crime_tally:
 * @self: an #LfGuildManager
 * @thieving: %TRUE for the Thieves Guild's tally, %FALSE for the Dark
 *   Brotherhood's
 * @out_letter_time: (out) (optional): the classic minute the guild's
 *   letter comes, 0 when none is due
 *
 * Returns: the tally (%LF_GUILD_MANAGER_INVITE_SENT once the letter came)
 */
gint
lf_guild_manager_get_crime_tally(
	LfGuildManager *self,
	gboolean        thieving,
	guint32        *out_letter_time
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
 * rank change), plus "flags" (`a(ii)`: faction id, the knightly order's
 * armor and house flags), "summon" (`(ii)`: the coven's Daedra of the
 * day and that day, Daggerfall Unity's DaedraSummonIndex / Day),
 * "pending" (`as`: initiation quests won but not yet applied),
 * "politics-random" (the faction politics' random state) and, since M7,
 * "crime-guilds" (`(iuiu)`: the thieving tally, the classic minute of
 * the Thieves Guild's letter, the murder tally, the minute of the Dark
 * Brotherhood's letter; optional, older saves load with none).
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

/**
 * lf_guild_manager_load_names:
 * @self: an #LfGuildManager
 * @vfs: (nullable): the data directories; FALL.EXE is looked up beside
 *   and inside ARENA2
 *
 * Reads the rank titles from the user's FALL.EXE name pool
 * (data/tables/buildings.yaml name-pool, guilds.yaml rank-titles).
 * lf_guild_manager_update() calls it once with the session's data;
 * without FALL.EXE (or of an unknown release) ranks have no titles.
 *
 * Returns: %TRUE when the titles were found
 */
gboolean
lf_guild_manager_load_names(
	LfGuildManager *self,
	LfVfs          *vfs
);

/**
 * lf_guild_manager_get_membership:
 * @self: an #LfGuildManager
 * @kind: a guild kind
 *
 * The guild of @kind the player belongs to (one per kind: one temple,
 * one knightly order).
 *
 * Returns: (transfer none) (nullable): the guild, %NULL for none
 */
LfGuild *
lf_guild_manager_get_membership(
	LfGuildManager *self,
	LfGuildKind     kind
);

/**
 * lf_guild_manager_get_hall_faction:
 * @self: an #LfGuildManager
 * @npc_faction_id: the faction of the person serving
 * @building_faction_id: the faction owning the building (0 outside)
 *
 * PlayerActivate's choice of the guild a service belongs to: the
 * building's faction when it belongs to a guild (a temple hall's deity,
 * a knightly order's house), else the person's.
 *
 * Returns: the faction to pass to lf_guild_manager_check_service() and
 *   lf_guild_manager_get_guild()
 */
gint
lf_guild_manager_get_hall_faction(
	LfGuildManager *self,
	gint            npc_faction_id,
	gint            building_faction_id
);

/**
 * lf_guild_manager_visit:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the hall's faction
 *
 * What DaggerfallGuildServicePopupWindow.OnPush does when the player
 * speaks to a guild member: the rank check that is due
 * (lf_guild_manager_update()), free healing for temple members of the
 * healing rank, a sorcerer's magicka in the Mages Guild.
 *
 * Returns: %LF_GUILD_VISIT_HEALED, %LF_GUILD_VISIT_MAGICKA and
 *   %LF_GUILD_VISIT_DAMAGED_ATTRIBUTES bits
 */
guint
lf_guild_manager_visit(
	LfGuildManager *self,
	LfSession      *session,
	gint            faction_id
);

/**
 * lf_guild_manager_restore_attributes:
 * @self: an #LfGuildManager
 * @session: the session
 *
 * The temple's free restoration of damaged attributes (the player
 * accepted the offer of lf_guild_manager_visit()).
 */
void
lf_guild_manager_restore_attributes(
	LfGuildManager *self,
	LfSession      *session
);

/**
 * lf_guild_manager_get_cure_price:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the temple's faction
 * @quality: the temple's quality (1 .. 20)
 *
 * DaggerfallGuildServiceCureDisease: 250 gold per disease, Arkay's rank
 * discount, the temple's quality and the regional prices
 * (lf_trade_get_price()), half on the North Winds Festival; free on
 * South Wind's Prayer and the harvest festivals.
 *
 * Returns: the price, 0 when free, -1 when the player is not diseased
 */
gint
lf_guild_manager_get_cure_price(
	LfGuildManager *self,
	LfSession      *session,
	gint            faction_id,
	gint            quality
);

/**
 * lf_guild_manager_cure:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the temple's faction
 * @quality: the temple's quality
 * @error: return location for a #GError
 *
 * Pays lf_guild_manager_get_cure_price() and cures every disease.
 *
 * Returns: %TRUE when cured; %LF_ERROR_NOT_ALLOWED (not diseased, the
 *   gold, the service)
 */
gboolean
lf_guild_manager_cure(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	gint             quality,
	GError         **error
);

/**
 * lf_guild_manager_donate:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the temple's faction (its deity receives the gift)
 * @amount: the gold given
 * @error: return location for a #GError
 *
 * DaggerfallGuildServiceDonation: the gold leaves the player; a d100
 * roll under 2 x @amount / |reputation| + 1 raises the reputation with
 * the deity by one (without propagation, as classic).
 *
 * Returns: %TRUE when given; %LF_ERROR_NOT_ALLOWED (not enough gold, an
 *   amount below 1)
 */
gboolean
lf_guild_manager_donate(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	gint             amount,
	GError         **error
);

/**
 * lf_guild_manager_get_summoning:
 * @self: an #LfGuildManager
 * @session: the session
 * @summoner_faction_id: the faction of the summoner (a temple's or the
 *   Mages Guild's summoner, a coven)
 * @daedra_faction_id: (out) (optional): the prince who would come
 * @cost: (out) (optional): the price (200000 - 1000 x the summoner's
 *   reputation)
 *
 * DaedraSummoningService: the Glenmoril witches always call Hircine,
 * other covens one prince of the day, everyone else only the prince
 * whose summoning day it is.
 *
 * Returns: %TRUE when a prince can be summoned today
 */
gboolean
lf_guild_manager_get_summoning(
	LfGuildManager *self,
	LfSession      *session,
	gint            summoner_faction_id,
	gint           *daedra_faction_id,
	gint           *cost
);

/**
 * lf_guild_manager_summon:
 * @self: an #LfGuildManager
 * @session: the session
 * @summoner_faction_id: the summoner's faction
 * @quest: (out) (optional) (transfer full): the prince's quest name for
 *   %LF_GUILD_SUMMON_QUEST
 * @error: return location for a #GError
 *
 * ConfirmSummon: pays, lets Sheogorath take the place of the prince
 * (5%, 15% in a storm), rolls 30 + the prince's reputation + 30 in the
 * prince's weather; a coven's failure calls one to three daedric foes;
 * a prince summoned before (flag 0x40) gives no new quest.
 *
 * Returns: %LF_GUILD_SUMMON_FAILED, %LF_GUILD_SUMMON_BEFORE or
 *   %LF_GUILD_SUMMON_QUEST, or -1 with %LF_ERROR_NOT_ALLOWED (not today,
 *   not enough gold)
 */
gint
lf_guild_manager_summon(
	LfGuildManager  *self,
	LfSession       *session,
	gint             summoner_faction_id,
	gchar          **quest,
	GError         **error
);

/**
 * lf_guild_manager_teleport:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the hall's faction (the Mages Guild)
 * @region_name: (nullable): the destination's region, %NULL to search
 *   every region
 * @location_name: the destination, a location the player discovered
 * @error: return location for a #GError
 *
 * The Mages Guild's teleportation (DaggerfallTeleportPopUp): free and
 * instant, to the exterior of a discovered location.
 *
 * Returns: %TRUE after the jump; %LF_ERROR_NOT_ALLOWED (rank, not
 *   discovered), %LF_ERROR_NOT_FOUND (no such location)
 */
gboolean
lf_guild_manager_teleport(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	const gchar     *region_name,
	const gchar     *location_name,
	GError         **error
);

/**
 * lf_guild_manager_offer_armor:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the knightly order's faction
 * @error: return location for a #GError
 *
 * KnightlyOrder.ReceiveArmor: three to six pieces of the rank's
 * material (iron at rank 0) to choose one from, once per rank.
 *
 * Returns: (transfer full) (element-type LfItem): the pieces, or %NULL
 *   with %LF_ERROR_NOT_ALLOWED (not a member, already received at this
 *   rank) or the item builder's error
 */
GPtrArray *
lf_guild_manager_offer_armor(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
);

/**
 * lf_guild_manager_take_armor:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the knightly order's faction
 * @item: the chosen piece (from lf_guild_manager_offer_armor())
 * @error: return location for a #GError
 *
 * Puts @item in the player's inventory and remembers the rank's armor.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED as for the offer
 */
gboolean
lf_guild_manager_take_armor(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	LfItem          *item,
	GError         **error
);

/**
 * lf_guild_manager_receive_house:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the knightly order's faction
 * @error: return location for a #GError
 *
 * KnightlyOrder.ReceiveHouse: at the highest rank, once, a house of the
 * region when the player owns none (the bank's
 * %LF_BANK_TRANSACTION_BUY_HOUSE with amount 0: a gift).
 *
 * Returns: %TRUE when the house was given; %LF_ERROR_NOT_ALLOWED with
 *   the reason, or the bank's error
 */
gboolean
lf_guild_manager_receive_house(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
);

/**
 * lf_guild_manager_get_training_price:
 * @self: an #LfGuildManager
 * @session: the session
 * @faction_id: the trainer's (or the hall's) faction
 *
 * Guild.GetTrainingPrice for the player: members 100 gold per level,
 * visitors 400.
 *
 * Returns: the price of one session
 */
gint
lf_guild_manager_get_training_price(
	LfGuildManager *self,
	LfSession      *session,
	gint            faction_id
);

/**
 * lf_guild_manager_get_training_skills:
 * @self: an #LfGuildManager
 * @faction_id: the trainer's (or the hall's) faction
 *
 * DaggerfallGuildServiceTraining.GetTrainingSkills: a temple trainer
 * teaches the deity's skills to anyone, others their guild's.
 *
 * Returns: (transfer full) (element-type LfSkill): the skills
 */
GArray *
lf_guild_manager_get_training_skills(
	LfGuildManager *self,
	gint            faction_id
);

/**
 * lf_guild_manager_get_rank_title:
 * @self: an #LfGuildManager
 * @faction_id: a faction id
 *
 * Returns: (transfer none) (nullable): the player's title in the
 *   faction's guild (MacroHelper's %lev / %pct), %NULL for none
 */
const gchar *
lf_guild_manager_get_rank_title(
	LfGuildManager *self,
	gint            faction_id
);

/**
 * lf_guild_manager_get_bards_rank:
 * @self: an #LfGuildManager
 *
 * The optional singers' rank on this same guild save. -1 is not a
 * member. This is not a guild kind.
 *
 * Returns: the rank, or -1
 */
gint
lf_guild_manager_get_bards_rank(LfGuildManager *self);

/**
 * lf_guild_manager_set_bards_rank:
 * @self: an #LfGuildManager
 * @rank: the rank; anything below 0 is stored as -1
 *
 * Written only when it is at least 0, so a save with no key stays classic.
 */
void
lf_guild_manager_set_bards_rank(
	LfGuildManager *self,
	gint            rank
);

G_END_DECLS

#endif /* LF_GUILD_MANAGER_H */
