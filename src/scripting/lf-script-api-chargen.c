/*
 * lf-script-api-chargen.c - lf.chargen.*: character creation driven by scripts and play tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4), bound as the nested table
 * lf.chargen and as the flat names lf_chargen_*: character creation driven by scripts and play tests: a headless LfChargen for the session (begin, the step functions, accept, start the game with the character).
 * The M4 contract (U4.0) registers the module with an empty table;
 * U4.2 (m4-chargen) adds the functions listed in docs/design/m4-contract.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

const LfHostFunction lf_script_api_chargen_functions[] = {
	{ NULL, NULL }
};
