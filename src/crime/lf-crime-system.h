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

G_BEGIN_DECLS

/**
 * LF_CRIME_SYSTEM_STATE_VERSION:
 *
 * Version of lf_crime_system_save_state()'s layout.
 */
#define LF_CRIME_SYSTEM_STATE_VERSION (1u)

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
 * lf_crime_system_commit:
 * @self: an #LfCrimeSystem
 * @session: the session (the region, the town, the guards)
 * @crime: the crime
 * @witnessed: someone saw it (unseen crimes only count when found out)
 *
 * Records the crime (the worst pursued crime wins), lowers the
 * region's legal reputation by the crime's classic loss when witnessed,
 * emits %LF_HOOK_CRIME_COMMITTED (fields "crime", "region",
 * "witnessed", "legal-reputation") and, in a town, calls the guards.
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
 * them): %LF_HOOK_ARRESTED (fields "crime", "region"), then the court
 * (#LfCrimeSystem::court).
 *
 * Returns: %TRUE when there was a crime to answer for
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
 * lf_crime_system_update:
 * @self: an #LfCrimeSystem
 * @session: the session
 * @delta: seconds
 *
 * Follows the guards: a guard next to the player arrests them; leaving
 * the town ends the pursuit.
 */
void
lf_crime_system_update(
	LfCrimeSystem *self,
	LfSession     *session,
	gdouble        delta
);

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
 * (i), "legal" (`ai`, one per region) and "banished" (`ai`, regions).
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
