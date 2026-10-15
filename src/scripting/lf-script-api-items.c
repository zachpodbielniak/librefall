/*
 * lf-script-api-items.c - lf.items.*: inventory, equipment, containers and loot
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.items and as the flat names lf_items_*.  M3 contract (U3.0): the
 * table is empty until U3.4 (items) adds the functions listed in
 * docs/design/m3-contract.org ("Script API").
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

const LfHostFunction lf_script_api_items_functions[] = {
	{ NULL, NULL }
};
