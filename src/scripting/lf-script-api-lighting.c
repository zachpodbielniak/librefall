/*
 * lf-script-api-lighting.c - lf.lighting.*: the lights of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4), bound as the nested table
 * lf.lighting and as the flat names lf_lighting_*: the lights of the active space: ambient, sun, torch, point lights.
 * The M4 contract (U4.0) registers the module with an empty table;
 * U4.6 (m4-lighting) adds the functions listed in docs/design/m4-contract.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

const LfHostFunction lf_script_api_lighting_functions[] = {
	{ NULL, NULL }
};
