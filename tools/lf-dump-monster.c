/*
 * lf-dump-monster.c - lf-dump monster: MONSTER.BSA monster careers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0) stub; implemented by U3.1 (readers).  The usage line is in
 * LF_DUMP_COMMANDS (lf-dump.h).
 */

#include "lf-dump.h"

gint
lf_dump_cmd_monster(
	const LfDumpOptions *opts,
	const gchar         *path
){
	(void)opts;
	(void)path;
	g_printerr("lf-dump: monster is not implemented yet (M3 unit U3.1 (readers))\n");
	return LF_DUMP_EXIT_ERROR;
}
