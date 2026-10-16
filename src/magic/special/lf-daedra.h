/*
 * lf-daedra.h - the Daedra Princes and the Daedra summoning service
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop):
 * DaggerfallQuestPopupWindow (DaedraData, daedricFoes,
 * DaedraSummoningService, ConfirmSummon_OnButtonClick),
 * DaggerfallDaedraSummonedWindow (the refused quest's foes) and
 * FormulaHelper (CalculateDaedraSummoningCost,
 * CalculateDaedraSummoningChance).  The numbers are
 * data/tables/daedra.yaml; the FLC animations and the TEXT.RSC records
 * come from the user's ARENA2.  The guild services of M6 (the Mages
 * Guild, the temples, the witches covens) call lf_daedra_summoning_
 * select() and lf_daedra_summoning_summon() with their NPC's faction; the
 * summoned window (src/ui/windows/daedra/) shows the result.  See
 * docs/magic/daedra.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DAEDRA_H
#define LF_DAEDRA_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfDaedraWeather:
 * @LF_DAEDRA_WEATHER_NONE: clear (as a bonus condition: any weather)
 * @LF_DAEDRA_WEATHER_RAIN: rain
 * @LF_DAEDRA_WEATHER_THUNDER: a thunderstorm (also counts as rain)
 *
 * The weather of a summoning: a Daedra's bonus condition (DFU
 * `DaedraData.bonusCond`) and the weather at the summoning (DFU
 * `WeatherManager.IsRaining` / `IsStorming`).
 */
typedef enum {
	LF_DAEDRA_WEATHER_NONE,
	LF_DAEDRA_WEATHER_RAIN,
	LF_DAEDRA_WEATHER_THUNDER
} LfDaedraWeather;

GType lf_daedra_weather_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DAEDRA_WEATHER (lf_daedra_weather_get_type())

/**
 * LfDaedraSummonResult:
 * @LF_DAEDRA_SUMMON_NOT_TODAY: no Daedra answers today (TEXT.RSC
 *   %LF_DAEDRA_TEXT_NOT_TODAY)
 * @LF_DAEDRA_SUMMON_NOT_ENOUGH_GOLD: the player cannot pay the cost
 * @LF_DAEDRA_SUMMON_FAILED: the Daedra did not come (%LF_DAEDRA_TEXT_FAILED;
 *   daedric foes attack at a witches coven)
 * @LF_DAEDRA_SUMMON_SUMMONED_BEFORE: the Daedra came but was summoned
 *   before (%LF_DAEDRA_TEXT_SUMMONED_BEFORE in the summoned window)
 * @LF_DAEDRA_SUMMON_OFFERED: the Daedra came and offers its quest
 *
 * What a paid summoning came to.
 */
typedef enum {
	LF_DAEDRA_SUMMON_NOT_TODAY,
	LF_DAEDRA_SUMMON_NOT_ENOUGH_GOLD,
	LF_DAEDRA_SUMMON_FAILED,
	LF_DAEDRA_SUMMON_SUMMONED_BEFORE,
	LF_DAEDRA_SUMMON_OFFERED
} LfDaedraSummonResult;

GType lf_daedra_summon_result_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DAEDRA_SUMMON_RESULT (lf_daedra_summon_result_get_type())

/**
 * LF_DAEDRA_TEXT_NOT_TODAY:
 *
 * TEXT.RSC record (random sub-record) when no Daedra can be summoned.
 */
#define LF_DAEDRA_TEXT_NOT_TODAY (480)

/**
 * LF_DAEDRA_TEXT_ARE_YOU_SURE:
 *
 * TEXT.RSC record asking to confirm the summoning (it names the cost).
 */
#define LF_DAEDRA_TEXT_ARE_YOU_SURE (481)

/**
 * LF_DAEDRA_TEXT_SUMMONED_BEFORE:
 *
 * TEXT.RSC record a Daedra says when it was summoned before.
 */
#define LF_DAEDRA_TEXT_SUMMONED_BEFORE (482)

/**
 * LF_DAEDRA_TEXT_FAILED:
 *
 * TEXT.RSC record of a failed summoning.
 */
#define LF_DAEDRA_TEXT_FAILED (484)

/**
 * LfDaedra:
 * @index: the row (DFU daedraData index; 0 is Hircine)
 * @faction_id: the Daedra's FACTION.TXT id (1 .. 16)
 * @quest: the classic quest it offers ("X0C00Y00")
 * @day_of_year: its summoning day (1 .. 360)
 * @video: its FLC animation in ARENA2 ("HIRCINE.FLC")
 * @bonus: the weather that grants the 30% bonus (none: always)
 *
 * One Daedra Prince of data/tables/daedra.yaml.  Boxed; the table's
 * records are owned by the library.
 */
typedef struct {
	guint            index;
	gint             faction_id;
	gchar           *quest;
	gint             day_of_year;
	gchar           *video;
	LfDaedraWeather  bonus;
} LfDaedra;

GType lf_daedra_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DAEDRA (lf_daedra_get_type())

/**
 * lf_daedra_copy:
 * @daedra: an #LfDaedra
 *
 * Returns: (transfer full): a deep copy
 */
LfDaedra *
lf_daedra_copy(const LfDaedra *daedra);

/**
 * lf_daedra_free:
 * @daedra: (nullable): an #LfDaedra
 */
void
lf_daedra_free(LfDaedra *daedra);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfDaedra, lf_daedra_free)

/**
 * lf_daedra_get_count:
 *
 * Returns: the number of Daedra in the table (16)
 */
guint
lf_daedra_get_count(void);

/**
 * lf_daedra_get:
 * @index: a row
 *
 * Returns: (transfer none) (nullable): the Daedra, %NULL past the end
 */
const LfDaedra *
lf_daedra_get(guint index);

/**
 * lf_daedra_find_by_faction:
 * @faction_id: a Daedra's faction id
 *
 * Returns: (transfer none) (nullable): the Daedra
 */
const LfDaedra *
lf_daedra_find_by_faction(gint faction_id);

/**
 * lf_daedra_find_by_day:
 * @day_of_year: a day of the year (1 .. 360)
 *
 * Returns: (transfer none) (nullable): the Daedra whose summoning day
 *   it is, %NULL on the other days
 */
const LfDaedra *
lf_daedra_find_by_day(gint day_of_year);

/**
 * lf_daedra_summoning_cost:
 * @summoner_reputation: the player's reputation with the summoner's
 *   faction
 *
 * DFU `CalculateDaedraSummoningCost`: 200000 - reputation x 1000.
 *
 * Returns: the gold the summoning costs
 */
gint
lf_daedra_summoning_cost(gint summoner_reputation);

/**
 * lf_daedra_summoning_chance:
 * @daedra_reputation: the player's reputation with the Daedra
 * @bonus: the weather bonus (0 or 30)
 *
 * DFU `CalculateDaedraSummoningChance`: 30 + reputation + bonus.
 *
 * Returns: the percent chance the Daedra comes
 */
gint
lf_daedra_summoning_chance(
	gint daedra_reputation,
	gint bonus
);

/**
 * lf_daedra_weather_bonus:
 * @daedra: a Daedra
 * @weather: the weather at the summoning
 *
 * The 30% bonus of a Daedra whose condition holds (no condition always
 * holds; thunder counts as rain).
 *
 * Returns: the bonus in percent
 */
gint
lf_daedra_weather_bonus(
	const LfDaedra  *daedra,
	LfDaedraWeather  weather
);

/**
 * lf_daedra_get_foe:
 * @index: 0 .. 4
 *
 * DFU `daedricFoes`: Daedra Lord, Daedra Seducer, Daedroth, Fire Daedra,
 * Frost Daedra.
 *
 * Returns: the foe's mobile id (DFU MobileTypes), -1 past the end
 */
gint
lf_daedra_get_foe(guint index);

/**
 * lf_daedra_get_foe_count:
 *
 * Returns: the number of daedric foes (5)
 */
guint
lf_daedra_get_foe_count(void);

/* --- the summoning service --- */

/**
 * LfDaedraSummoner:
 * @faction_id: the summoning NPC's faction (FACTION.TXT id)
 * @faction_type: its FACTION.TXT type (8: a witches coven)
 * @guild_group: its guild group (22: the witches)
 * @reputation: the player's reputation with it
 *
 * The NPC who summons: what the guild service knows of its faction.
 */
typedef struct {
	gint faction_id;
	gint faction_type;
	gint guild_group;
	gint reputation;
} LfDaedraSummoner;

#define LF_TYPE_DAEDRA_SUMMONING (lf_daedra_summoning_get_type())

G_DECLARE_FINAL_TYPE(LfDaedraSummoning, lf_daedra_summoning, LF, DAEDRA_SUMMONING, GObject)

/**
 * LfDaedraSummoning:
 *
 * The session's summoning state (DFU PlayerEntity.DaedraSummonDay /
 * DaedraSummonIndex and the Daedra factions' Summoned flag and
 * reputation) and the service.  Until the factions of M6 hold the
 * Daedra's reputations and flags, the summoning keeps them itself (all
 * 0 at a new game); a reputation function replaces the lookup.  The
 * state is the session save's "daedra" section.
 *
 * Signals:
 *
 * - #LfDaedraSummoning::summoned (#LfDaedra, #LfDaedraSummonResult): a
 *   paid summoning ended (failed, summoned before, offered); the
 *   presentation opens the summoned window or a message box;
 * - #LfDaedraSummoning::quest-requested (quest, summoner faction id): the
 *   player accepted the Daedra's quest; the quest machine starts it
 *   (DFU QuestListsManager.GetQuest(quest, factionId)).
 */

/**
 * LfDaedraReputationFunc:
 * @faction_id: a faction id
 * @user_data: (closure): data given with the function
 *
 * The player's reputation with a faction (M6 plugs the factions in).
 *
 * Returns: the reputation
 */
typedef gint (*LfDaedraReputationFunc)(gint     faction_id,
                                       gpointer user_data);

/**
 * lf_daedra_summoning_new:
 * @session: the session
 *
 * Returns: (transfer full): the service for @session (weak)
 */
LfDaedraSummoning *
lf_daedra_summoning_new(LfSession *session);

/**
 * lf_daedra_summoning_get_for_session:
 * @session: the session
 *
 * The session's service, created on first use: until the session owns
 * it (lane request) it lives as object data of @session and registers
 * the "daedra" save section.
 *
 * Returns: (transfer none): the service
 */
LfDaedraSummoning *
lf_daedra_summoning_get_for_session(LfSession *session);

/**
 * lf_daedra_summoning_set_reputation_func:
 * @self: the service
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   the reputation lookup, %NULL for the service's own values
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 */
void
lf_daedra_summoning_set_reputation_func(
	LfDaedraSummoning      *self,
	LfDaedraReputationFunc  func,
	gpointer                user_data,
	GDestroyNotify          destroy
);

/**
 * lf_daedra_summoning_get_reputation:
 * @self: the service
 * @faction_id: a Daedra's faction id
 *
 * Returns: the player's reputation with the Daedra
 */
gint
lf_daedra_summoning_get_reputation(
	LfDaedraSummoning *self,
	gint               faction_id
);

/**
 * lf_daedra_summoning_set_reputation:
 * @self: the service
 * @faction_id: a Daedra's faction id
 * @reputation: the reputation (kept when no reputation function is set)
 */
void
lf_daedra_summoning_set_reputation(
	LfDaedraSummoning *self,
	gint               faction_id,
	gint               reputation
);

/**
 * lf_daedra_summoning_was_summoned:
 * @self: the service
 * @faction_id: a Daedra's faction id
 *
 * Returns: %TRUE when the player summoned that Daedra before (DFU
 *   `FactionFile.Flags.Summoned`)
 */
gboolean
lf_daedra_summoning_was_summoned(
	LfDaedraSummoning *self,
	gint               faction_id
);

/**
 * lf_daedra_summoning_set_summoned:
 * @self: the service
 * @faction_id: a Daedra's faction id
 * @summoned: the flag
 */
void
lf_daedra_summoning_set_summoned(
	LfDaedraSummoning *self,
	gint               faction_id,
	gboolean           summoned
);

/**
 * lf_daedra_summoning_select:
 * @self: the service
 * @summoner: the summoning NPC
 * @day_of_year: today (1 .. 360)
 *
 * DFU `DaedraSummoningService`: the Glenmoril witches always summon
 * Hircine; a witches coven summons a random Daedra each day (the same
 * one all day); everyone else only the Daedra whose summoning day it is.
 * The player then confirms (TEXT.RSC %LF_DAEDRA_TEXT_ARE_YOU_SURE with
 * the cost) or reads %LF_DAEDRA_TEXT_NOT_TODAY.
 *
 * Returns: (transfer none) (nullable): the Daedra, %NULL when none can
 *   be summoned today
 */
const LfDaedra *
lf_daedra_summoning_select(
	LfDaedraSummoning      *self,
	const LfDaedraSummoner *summoner,
	gint                    day_of_year
);

/**
 * lf_daedra_summoning_summon:
 * @self: the service
 * @summoner: the summoning NPC
 * @day_of_year: today
 * @weather: the weather now
 * @out_daedra: (out) (optional) (transfer none) (nullable): the Daedra
 *   that answered (Sheogorath may replace the selected one)
 * @out_cost: (out) (optional): the summoning's cost
 *
 * DFU `ConfirmSummon_OnButtonClick` after the player said yes: the cost
 * is paid from the player's gold, Sheogorath replaces the Daedra at 5%
 * (15% in a storm), the chance is rolled with the Daedra's weather
 * bonus; a failure at a witches coven brings 1 .. 3 daedric foes; a
 * Daedra met before speaks %LF_DAEDRA_TEXT_SUMMONED_BEFORE; otherwise
 * the meeting is recorded and the Daedra offers its quest.  Emits
 * #LfDaedraSummoning::summoned for every paid summoning.  Draws from
 * the session's random source.
 *
 * Returns: what happened
 */
LfDaedraSummonResult
lf_daedra_summoning_summon(
	LfDaedraSummoning       *self,
	const LfDaedraSummoner  *summoner,
	gint                     day_of_year,
	LfDaedraWeather          weather,
	const LfDaedra         **out_daedra,
	gint                    *out_cost
);

/**
 * lf_daedra_summoning_answer:
 * @self: the service
 * @daedra: the Daedra that offered its quest
 * @summoner_faction_id: the summoner's faction
 * @accept: the player's answer
 *
 * The answer to the offer (DFU DaggerfallDaedraSummonedWindow): yes
 * emits #LfDaedraSummoning::quest-requested; no brings 3 .. 5 daedric
 * foes of one kind 8 .. 64 metres away.
 *
 * Returns: the number of foes spawned
 */
guint
lf_daedra_summoning_answer(
	LfDaedraSummoning *self,
	const LfDaedra    *daedra,
	gint               summoner_faction_id,
	gboolean           accept
);

/**
 * lf_daedra_summoning_spawn_foes:
 * @self: the service
 * @mobile_id: the foes' mobile id
 * @count: how many
 * @min_distance: nearest distance from the player in metres
 * @max_distance: farthest distance in metres
 *
 * DFU `GameObjectHelper.CreateFoeSpawner`: hostile enemies around the
 * player at random headings and distances (the farthest is limited to
 * 2 x @min_distance + 4 m so they arrive soon; there is no line of
 * sight test yet).
 *
 * Returns: the number spawned
 */
guint
lf_daedra_summoning_spawn_foes(
	LfDaedraSummoning *self,
	gint               mobile_id,
	guint              count,
	gfloat             min_distance,
	gfloat             max_distance
);

/**
 * lf_daedra_summoning_save_state:
 * @self: the service
 *
 * Returns: (transfer full): `a{sv}`: "summon-day" (i), "summon-index"
 *   (i), "summoned" (ai, faction ids), "reputations" (a{ii})
 */
GVariant *
lf_daedra_summoning_save_state(LfDaedraSummoning *self);

/**
 * lf_daedra_summoning_restore_state:
 * @self: the service
 * @state: a state lf_daedra_summoning_save_state() wrote
 * @error: return location for a #GError
 *
 * Returns: %TRUE when restored; %LF_ERROR_INVALID_DATA leaves the
 *   service unchanged
 */
gboolean
lf_daedra_summoning_restore_state(
	LfDaedraSummoning  *self,
	GVariant           *state,
	GError            **error
);

/**
 * lf_daedra_summoning_reset:
 * @self: the service
 *
 * Forgets every summoning (a new game).
 */
void
lf_daedra_summoning_reset(LfDaedraSummoning *self);

G_END_DECLS

#endif /* LF_DAEDRA_H */
