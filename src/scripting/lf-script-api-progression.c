/*
 * lf-script-api-progression.c - lf.progression.*: skill tallies, levels, bonus points, encumbrance, fatigue, resting and loitering
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4), bound as the nested table
 * lf.progression and as the flat names lf_progression_*: skill tallies, levels, bonus points, encumbrance, fatigue, resting and loitering.
 * The M4 contract (U4.0) registers the module with an empty table;
 * U4.3 (m4-progression) adds the functions listed in docs/design/m4-contract.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

const LfHostFunction lf_script_api_progression_functions[] = {
	{ NULL, NULL }
};
