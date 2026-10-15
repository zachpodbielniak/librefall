/*
 * lf-script-api-frontend.c - lf.frontend.*: the windowed front end
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4), bound as the nested table
 * lf.frontend and as the flat names lf_frontend_*: the windowed front end: stage, new game, load, back to the title (errors when the run has no front end).
 * The M4 contract (U4.0) registers the module with an empty table;
 * U4.7 (m4-frontend) adds the functions listed in docs/design/m4-contract.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

const LfHostFunction lf_script_api_frontend_functions[] = {
	{ NULL, NULL }
};
