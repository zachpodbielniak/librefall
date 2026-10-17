/*
 * lf-script-api-gear-private.h - the lf.items tier accessors (M11, U11.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Host functions of lf-script-api-gear.c listed in the items table
 * (lf-script-api-items.c).  Not installed, not scanned.
 */

#ifndef LF_SCRIPT_API_GEAR_PRIVATE_H
#define LF_SCRIPT_API_GEAR_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

#define LF_SCRIPT_GEAR_DECLARE(fn) \
	G_GNUC_INTERNAL gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                            GValue *return_value, gpointer user_data, GError **error)

LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_tier);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_item_level);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_affixes);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_affix_total);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_describe);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_sockets);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_legendary);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_set);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_hone);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_locked);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_junk);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_cursed);
LF_SCRIPT_GEAR_DECLARE(lf_script_gear_items_tier_color);

/* the rows of the items table, appended at its end */
#define LF_SCRIPT_GEAR_ITEMS_FUNCTIONS \
	{ "lf_items_tier", lf_script_gear_items_tier }, \
	{ "lf_items_item_level", lf_script_gear_items_item_level }, \
	{ "lf_items_affixes", lf_script_gear_items_affixes }, \
	{ "lf_items_affix_total", lf_script_gear_items_affix_total }, \
	{ "lf_items_describe", lf_script_gear_items_describe }, \
	{ "lf_items_sockets", lf_script_gear_items_sockets }, \
	{ "lf_items_legendary", lf_script_gear_items_legendary }, \
	{ "lf_items_set", lf_script_gear_items_set }, \
	{ "lf_items_hone", lf_script_gear_items_hone }, \
	{ "lf_items_locked", lf_script_gear_items_locked }, \
	{ "lf_items_junk", lf_script_gear_items_junk }, \
	{ "lf_items_cursed", lf_script_gear_items_cursed }, \
	{ "lf_items_tier_color", lf_script_gear_items_tier_color }

G_END_DECLS

#endif /* LF_SCRIPT_API_GEAR_PRIVATE_H */
