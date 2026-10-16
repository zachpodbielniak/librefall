/*
 * lf-crime-system.h - crimes, witnesses, guards and the legal reputation of regions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.6 (m6-crime), porting Daggerfall
 * Unity's PlayerEntity crime state (CrimeCommitted, reputationLossPerCrime,
 * RegionData.LegalRep, SpawnCityGuards and the guards' arrest), the
 * crimes of PlayerActivate (trespassing, breaking and entering, theft,
 * pickpocketing) and EnemyDeath / MobilePersonNPC (assault, murder;
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/crime/crime.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CRIME_SYSTEM_H
#define LF_CRIME_SYSTEM_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

/**
 * LF_CRIME_SYSTEM_STATE_VERSION:
 *
 * Version of lf_crime_system_save_state()'s layout.
 */
#define LF_CRIME_SYSTEM_STATE_VERSION (1u)

/**
 * LF_CRIME_CITY_WATCH_MOBILE:
 *
 * The enemy id of the city watch (Daggerfall Unity's
 * MobileTypes.Knight_CityWatch); guards are the living entities of team
 * %LF_MOBILE_TEAM_CITY_WATCH.
 */
#define LF_CRIME_CITY_WATCH_MOBILE (146)

#define LF_TYPE_CRIME_SYSTEM (lf_crime_system_get_type())

G_DECLARE_FINAL_TYPE(LfCrimeSystem, lf_crime_system, LF, CRIME_SYSTEM, GObject)

/**
 * LfCrimeSystem:
 *
 * The player's standing with the law: the crime the guards pursue now,
 * the legal reputation of each region (%LF_REPUTATION_MIN ..
 * %LF_REPUTATION_MAX), banishments, the guards spawned for a crime and
 * the arrest.  lf_crime_system_commit() records a crime the town saw
 * (%LF_HOOK_CRIME_COMMITTED) and calls the city watch
 * (lf_npc_manager_spawn_guards()); a guard who reaches the player
 * arrests them (%LF_HOOK_ARRESTED) and the court sentences them
 * (lf_court_sentence(), %LF_HOOK_SENTENCED).  The session owns one
 * (lf_session_get_crime()), steps it every tick and saves it (section
 * "crime").
 */

/**
 * lf_crime_system_new:
 * @config: the configuration
 * @hooks: the hook bus
 *
 * Returns: (transfer full): no crime, every region at reputation 0
 */
LfCrimeSystem *
lf_crime_system_new(
	LfConfig  *config,
	LfHookBus *hooks
);

/**
 * lf_crime_system_attach:
 * @self: an #LfCrimeSystem
 * @session: (nullable): the session the law watches (held weakly)
 *
 * Gives the crime system its session: the hooks it follows (damage to
 * and deaths of guards: assault and murder; items taken from house
 * furniture and closed shops' shelves: theft) and the building doors of
 * the session's #LfActivation (locks, lock picking, breaking in) need
 * it.  lf_crime_system_commit(), lf_crime_system_update() and
 * lf_crime_system_arrest() attach the session they are given, so a
 * ticking session is attached from its first step.
 */
void
lf_crime_system_attach(
	LfCrimeSystem *self,
	LfSession     *session
);

/**
 * lf_crime_system_commit:
 * @self: an #LfCrimeSystem
 * @session: the session (the region, the town, the guards)
 * @crime: the crime
 * @witnessed: someone saw it (unseen crimes only count when found out)
 *
 * Emits %LF_HOOK_CRIME_COMMITTED (fields "crime", "region",
 * "witnessed", "legal-reputation" after the loss).  A witnessed crime
 * is pursued (the worse of it and the pursued crime, by classic
 * reputation loss, wins), the region's legal reputation drops by the
 * pursued crime's classic loss (lf_crime_get_reputation_loss(), once
 * per pursuit: a worse crime takes only the difference; the region's
 * people faction loses half, as Daggerfall Unity's LowerRepForCrime)
 * and, in a town, the city watch comes (lf_npc_manager_spawn_guards(),
 * 2 .. 5 guards while fewer than 6 are about).  %LF_CRIME_LOAN_DEFAULT
 * only costs the reputation (no one pursues a debtor).  An unwitnessed
 * crime is only announced.
 */
void
lf_crime_system_commit(
	LfCrimeSystem *self,
	LfSession     *session,
	LfCrime        crime,
	gboolean       witnessed
);

/**
 * lf_crime_system_get_crime:
 * @self: an #LfCrimeSystem
 *
 * Returns: the crime the guards pursue, %LF_CRIME_NONE
 */
LfCrime
lf_crime_system_get_crime(LfCrimeSystem *self);

/**
 * lf_crime_system_get_region:
 * @self: an #LfCrimeSystem
 *
 * Returns: the region of the pursued crime (its court), -1 without one
 */
gint
lf_crime_system_get_region(LfCrimeSystem *self);

/**
 * lf_crime_system_is_arrested:
 * @self: an #LfCrimeSystem
 *
 * Returns: %TRUE between lf_crime_system_arrest() and the sentence
 */
gboolean
lf_crime_system_is_arrested(LfCrimeSystem *self);

/**
 * lf_crime_system_clear_crime:
 * @self: an #LfCrimeSystem
 *
 * The pursuit ends (sentence served, the player left the region).
 */
void
lf_crime_system_clear_crime(LfCrimeSystem *self);

/**
 * lf_crime_system_get_legal_reputation:
 * @self: an #LfCrimeSystem
 * @region: a region index
 *
 * Returns: the region's legal reputation of the player
 */
gint
lf_crime_system_get_legal_reputation(
	LfCrimeSystem *self,
	gint           region
);

/**
 * lf_crime_system_change_legal_reputation:
 * @self: an #LfCrimeSystem
 * @region: a region index
 * @delta: the change (clamped)
 * @reason: (nullable): why ("crime", "quest", "court")
 *
 * Emits %LF_HOOK_REPUTATION_CHANGED (kind "legal", "region").
 *
 * Returns: the new legal reputation
 */
gint
lf_crime_system_change_legal_reputation(
	LfCrimeSystem *self,
	gint           region,
	gint           delta,
	const gchar   *reason
);

/**
 * lf_crime_system_is_banished:
 * @self: an #LfCrimeSystem
 * @region: a region index
 *
 * Returns: %TRUE when a court banished the player from the region
 */
gboolean
lf_crime_system_is_banished(
	LfCrimeSystem *self,
	gint           region
);

/**
 * lf_crime_system_set_banished:
 * @self: an #LfCrimeSystem
 * @region: a region index
 * @banished: the banishment
 */
void
lf_crime_system_set_banished(
	LfCrimeSystem *self,
	gint           region,
	gboolean       banished
);

/**
 * lf_crime_system_arrest:
 * @self: an #LfCrimeSystem
 * @session: the session
 * @error: return location for a #GError
 *
 * The guards take the player (they surrendered, or a guard reached
 * them and took them, see lf_crime_system_update()): Daggerfall Unity's
 * CourtWindow: the player is taken out of any interior, kept at 1 health
 * or more, %LF_HOOK_ARRESTED (fields "crime", "region"), then the court
 * (#LfCrimeSystem::court).
 *
 * Returns: %TRUE when there was a crime to answer for; %FALSE without
 *   an error when there was none
 */
gboolean
lf_crime_system_arrest(
	LfCrimeSystem  *self,
	LfSession      *session,
	GError        **error
);

/**
 * LfCrimeSystem::court:
 * @crime_system: the crime system
 * @crime: the #LfCrime to answer for
 *
 * The player stands in court; the windowed game opens the court window,
 * a headless run (or a script) calls lf_court_sentence() and
 * lf_court_apply() itself.
 */

/**
 * LfCrimeSystem::surrender-asked:
 * @crime_system: the crime system
 * @crime: the #LfCrime pursued
 *
 * A guard reached the player during a pursuit: "do you surrender?"
 * (Daggerfall Unity's EnemyAttack, TEXT.RSC record 15), asked once per
 * pursuit.  Only emitted while a handler is connected (the windowed
 * game's yes / no box); the presenter answers with
 * lf_crime_system_answer_surrender().  Without one the guards apply
 * the forced surrender rule at once (lf_crime_system_update()).
 */

/**
 * lf_crime_system_answer_surrender:
 * @self: an #LfCrimeSystem
 * @session: the session
 * @surrender: yes (SurrenderToCityGuards(true): always the court) or no
 * @error: return location for a #GError
 *
 * The player's answer to #LfCrimeSystem::surrender-asked.  After a no
 * the guards fight on; a guard's hit the player would not survive then
 * rolls the forced surrender rule (a legal reputation above 0 always,
 * below -20 never, else a coin flip): taken, the hit leaves 1 health
 * and the arrest follows on the next lf_crime_system_update().
 *
 * Returns: %TRUE when the player was arrested; %FALSE for a no, or
 *   with %LF_ERROR_NOT_ALLOWED when no pursuit asks
 */
gboolean
lf_crime_system_answer_surrender(
	LfCrimeSystem  *self,
	LfSession      *session,
	gboolean        surrender,
	GError        **error
);

/**
 * lf_crime_system_is_surrender_asked:
 * @self: an #LfCrimeSystem
 *
 * Returns: %TRUE when this pursuit's "do you surrender?" was put (DFU
 *   HaveShownSurrenderToGuardsDialogue; saved)
 */
gboolean
lf_crime_system_is_surrender_asked(LfCrimeSystem *self);

/**
 * lf_crime_system_update:
 * @self: an #LfCrimeSystem
 * @session: the session
 * @delta: seconds
 *
 * Follows the guards and the town: leaving the pursuit's town (another
 * map pixel, or outside its location area) ends the pursuit (Daggerfall
 * Unity's OnExitLocationRect and fast travel); a living guard within
 * reach of the player asks for a surrender when a presenter listens
 * (#LfCrimeSystem::surrender-asked), else takes them as
 * SurrenderToCityGuards(false) rules once per pursuit (a legal
 * reputation above 0 always, below -20 never: the guards fight on; else
 * on a coin flip), then lf_crime_system_arrest(); an arrest a fatal
 * guard's hit decided (lf_crime_system_answer_surrender()) follows here;
 * once per game minute in a town a legal reputation below -10 (5%) or a
 * banishment (10%) makes a person who sees the player call the guards
 * (%LF_CRIME_CRIMINAL_CONSPIRACY); a person in a building the player
 * broke into sees them (%LF_CRIME_TRESPASSING).
 */
void
lf_crime_system_update(
	LfCrimeSystem *self,
	LfSession     *session,
	gdouble        delta
);

/**
 * lf_crime_system_pickpocket:
 * @self: an #LfCrimeSystem
 * @session: the session
 * @npc: a person (townsfolk and guards; the steal mode of
 *   lf_npc_manager_click())
 * @error: return location for a #GError
 *
 * Daggerfall Unity's PlayerActivate.Pickpocket: one try per person,
 * within 3.2 metres; the Pickpocket skill is tallied and
 * lf_crime_pickpocket_chance() rolled: success gives 1 .. 6 gold two
 * times in three (else "nothing of value"), failure is
 * %LF_CRIME_PICKPOCKETING (witnessed).
 *
 * Returns: %TRUE when the attempt was made; %FALSE with
 *   %LF_ERROR_NOT_ALLOWED (too far, tried before, a dead person, no
 *   player)
 */
gboolean
lf_crime_system_pickpocket(
	LfCrimeSystem  *self,
	LfSession      *session,
	LfNpc          *npc,
	GError        **error
);

/**
 * lf_crime_system_person_attacked:
 * @self: an #LfCrimeSystem
 * @session: the session
 * @npc: the person the player hit
 * @killed: the hit killed them
 *
 * Daggerfall Unity's HandleAttackFromSource / WeaponManager for persons:
 * hurting anyone, or killing a guard, is %LF_CRIME_ASSAULT; killing
 * anyone else is %LF_CRIME_MURDER (both witnessed).  Whoever lets the
 * player hurt people calls it; hits on city watch entities are followed
 * through the hooks.
 */
void
lf_crime_system_person_attacked(
	LfCrimeSystem *self,
	LfSession     *session,
	LfNpc         *npc,
	gboolean       killed
);

/**
 * lf_crime_system_attempt_theft:
 * @self: an #LfCrimeSystem
 * @session: the session
 * @quality: the shop's or house's quality
 * @weight_and_count: the stolen items' weight (kilograms) plus their
 *   number
 *
 * Daggerfall Unity's DoSteal / AttemptPrivatePropertyTheft: the
 * Pickpocket skill is tallied and lf_crime_shoplifting_chance() rolled;
 * a caught thief commits %LF_CRIME_THEFT (witnessed).  Taking from
 * house furniture and the shelves of a closed shop calls it by itself
 * (%LF_HOOK_ITEM_PICKED_UP); a trade window's steal calls it directly.
 *
 * Returns: %TRUE when the theft was seen
 */
gboolean
lf_crime_system_attempt_theft(
	LfCrimeSystem *self,
	LfSession     *session,
	gint           quality,
	gint           weight_and_count
);

/**
 * lf_crime_is_player_in_town:
 * @session: the session
 * @in_location_rect: outside, the player must stand inside the town's
 *   area
 * @outside: the player must be outside
 *
 * Daggerfall Unity's PlayerGPS.IsPlayerInTown: the player's location is
 * a city, hamlet, village, farm, wealthy home, tavern or temple, and
 * the player is not in a dungeon.
 *
 * Returns: %TRUE in a town
 */
gboolean
lf_crime_is_player_in_town(
	LfSession *session,
	gboolean   in_location_rect,
	gboolean   outside
);

/**
 * lf_crime_get_player_region:
 * @session: the session
 *
 * Returns: the region of the player's location (or map pixel), -1 when
 *   unknown
 */
gint
lf_crime_get_player_region(LfSession *session);

/**
 * lf_crime_system_reset:
 * @self: an #LfCrimeSystem
 *
 * No crime, every region at 0, no banishment (a new game).
 */
void
lf_crime_system_reset(LfCrimeSystem *self);

/**
 * lf_crime_system_save_state:
 * @self: an #LfCrimeSystem
 *
 * `a{sv}` with "version" (u, %LF_CRIME_SYSTEM_STATE_VERSION), "crime"
 * (i), "legal" (`ai`, one per region) and "banished" (`ai`, regions),
 * plus "region" (i, the pursuit's), "pursuit" (`(ii)`, its map pixel),
 * "loss" (i, the reputation the pursuit took), "arrested" (b) and
 * "lockpicks" (`a(iii)`: map id, building key, the Lockpicking skill
 * a pick of the building last failed at).
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_crime_system_save_state(LfCrimeSystem *self);

/**
 * lf_crime_system_restore_state:
 * @self: an #LfCrimeSystem
 * @state: a state from lf_crime_system_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on error the system is reset
 */
gboolean
lf_crime_system_restore_state(
	LfCrimeSystem  *self,
	GVariant       *state,
	GError        **error
);

G_END_DECLS

#endif /* LF_CRIME_SYSTEM_H */
