/*
 * lf-script-api-music.c - lf.music.*: the song manager
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4), bound as the nested table
 * lf.music and as the flat names lf_music_*: the song manager: environment, playlist, song.
 * The M4 contract (U4.0) registers the module with an empty table;
 * U4.5 (m4-music) adds the functions listed in docs/design/m4-contract.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

const LfHostFunction lf_script_api_music_functions[] = {
	{ NULL, NULL }
};
