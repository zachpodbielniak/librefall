/*
 * lf-crime-formulas.h - the law's formulas: lock picking, pickpocketing, shoplifting, penalties
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.6 (m6-crime).  Ports Daggerfall Unity's FormulaHelper
 * (CalculateInteriorLockpickingChance, CalculateExteriorLockpickingChance,
 * CalculatePickpocketingChance, CalculateShopliftingChance),
 * PlayerActivate.GetBuildingLockValue and LookAtInteriorLock, the
 * reputation loss per crime of PlayerEntity and the penalty of
 * DaggerfallCourtWindow (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  The numbers live in data/tables/crimes.yaml.
 * See docs/crime/crime.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CRIME_FORMULAS_H
#define LF_CRIME_FORMULAS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_CRIME_CHANCE_MIN:
 *
 * The lowest chance the law's formulas return (Daggerfall Unity clamps
 * to 5 .. 95).
 */
#define LF_CRIME_CHANCE_MIN (5)

/**
 * LF_CRIME_CHANCE_MAX:
 *
 * The highest chance the law's formulas return.
 */
#define LF_CRIME_CHANCE_MAX (95)

/**
 * LF_CRIME_LOCK_TIER_COUNT:
 *
 * The number of lock descriptions lf_crime_lock_tier() chooses from.
 */
#define LF_CRIME_LOCK_TIER_COUNT (14)

/**
 * lf_crime_get_reputation_loss:
 * @crime: a crime
 *
 * Daggerfall Unity's PlayerEntity.reputationLossPerCrime (FALL.EXE
 * values, data/tables/crimes.yaml "reputation-loss").
 *
 * Returns: the legal reputation the crime costs, 0 for %LF_CRIME_NONE
 *   or an unknown value
 */
gint
lf_crime_get_reputation_loss(LfCrime crime);

/**
 * lf_crime_get_name:
 * @crime: a crime
 *
 * The charge as the court reads it ("Breaking and Entering"), MacroHelper's
 * %cri in librefall's wording.
 *
 * Returns: (transfer none): the name, "None" for %LF_CRIME_NONE
 */
const gchar *
lf_crime_get_name(LfCrime crime);

/**
 * lf_crime_get_legal_term:
 * @reputation: a legal reputation
 *
 * How a region thinks of the player (MacroHelper's %ltn tiers: above 80
 * "revered" .. below -80 "hated"), in librefall's wording.
 *
 * Returns: (transfer none): the term
 */
const gchar *
lf_crime_get_legal_term(gint reputation);

/**
 * lf_crime_interior_lockpick_chance:
 * @level: the player's level
 * @lock_value: the door's lock level
 * @skill: the player's live Lockpicking
 *
 * FormulaHelper.CalculateInteriorLockpickingChance: 5 x (@level -
 * @lock_value) + @skill, clamped to 5 .. 95.
 *
 * Returns: the chance in percent
 */
gint
lf_crime_interior_lockpick_chance(
	gint level,
	gint lock_value,
	gint skill
);

/**
 * lf_crime_exterior_lockpick_chance:
 * @lock_value: the building's lock value (lf_crime_building_lock_value())
 * @skill: the player's live Lockpicking
 *
 * FormulaHelper.CalculateExteriorLockpickingChance: @skill - 5 x
 * @lock_value, clamped to 5 .. 95.  The pick succeeds when the chance
 * is above a 1 .. 100 roll.
 *
 * Returns: the chance in percent
 */
gint
lf_crime_exterior_lockpick_chance(
	gint lock_value,
	gint skill
);

/**
 * lf_crime_building_lock_value:
 * @quality: the building's quality (1 .. 20)
 *
 * PlayerActivate.GetBuildingLockValue: @quality / 2 (no building door
 * is magically held).
 *
 * Returns: the lock value
 */
gint
lf_crime_building_lock_value(gint quality);

/**
 * lf_crime_lock_tier:
 * @chance: an interior lock picking chance
 * @lock_value: the lock's value (%LF_ACTION_DOOR_MAGIC_LOCK and above:
 *   magically held)
 *
 * PlayerActivate.LookAtInteriorLock's choice of text: 0 (magically
 * held), 1 (chance below 30), 2 (below 35), 3 (below 45), 4 .. 13
 * ((@chance - 45) / 5 + 4; 13 from 90).
 *
 * Returns: the tier, 0 .. %LF_CRIME_LOCK_TIER_COUNT - 1
 */
gint
lf_crime_lock_tier(
	gint chance,
	gint lock_value
);

/**
 * lf_crime_lock_description:
 * @tier: a tier of lf_crime_lock_tier()
 *
 * Returns: (transfer none): librefall's description of the lock
 */
const gchar *
lf_crime_lock_description(gint tier);

/**
 * lf_crime_pickpocket_chance:
 * @skill: the player's live Pickpocket
 *
 * FormulaHelper.CalculatePickpocketingChance for a townsperson: the
 * skill, clamped to 5 .. 95.
 *
 * Returns: the chance in percent
 */
gint
lf_crime_pickpocket_chance(gint skill);

/**
 * lf_crime_shoplifting_chance:
 * @skill: the player's live Pickpocket
 * @quality: the shop's (or house's) quality
 * @weight_and_count: the weight of the stolen items in kilograms plus
 *   their number
 *
 * FormulaHelper.CalculateShopliftingChance, the chance of being caught:
 * 100 - @skill + @quality + @weight_and_count, clamped to 5 .. 95.
 *
 * Returns: the chance in percent
 */
gint
lf_crime_shoplifting_chance(
	gint skill,
	gint quality,
	gint weight_and_count
);

/**
 * lf_crime_court_chance:
 * @legal_reputation: the region's legal reputation
 * @skill: Etiquette (debate) or the bribing skill
 * @personality: the player's live Personality
 *
 * DaggerfallCourtWindow.DebateLie_OnButtonClick: @legal_reputation +
 * (@skill + @personality) / 2, clamped to 5 .. 95.
 *
 * Returns: the chance to go free in percent
 */
gint
lf_crime_court_chance(
	gint legal_reputation,
	gint skill,
	gint personality
);

/**
 * lf_crime_get_penalty:
 * @crime: a crime (not %LF_CRIME_NONE)
 * @legal_reputation: the region's legal reputation
 *
 * DaggerfallCourtWindow's penalty: base + per-point x the reputation
 * (base - per-point x the reputation below 0), clamped to the crime's
 * minimum and maximum, then divided by 40: the number of 40 gold / 3
 * day units the court splits between the fine and prison.
 *
 * Returns: the penalty units, 0 for %LF_CRIME_NONE
 */
gint
lf_crime_get_penalty(
	LfCrime crime,
	gint    legal_reputation
);

G_END_DECLS

#endif /* LF_CRIME_FORMULAS_H */
