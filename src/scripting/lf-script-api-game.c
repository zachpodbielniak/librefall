/*
 * lf-script-api-game.c - lf.teleport, lf.spawn_flat, lf.set_camera_mode
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API.  Host functions receive the
 * LfScriptApi as user data; shared helpers and the module table live in
 * lf-script-api-private.h.  Moved out of lf-script-api.c in M2 (U2.0)
 * without behaviour change.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* lf.teleport(x, y, z): moves the player's feet to an engine position */
static gboolean
host_teleport(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfGame *game;
	gfloat position[3];

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.teleport", n_args, 3, 3, error) ||
	    !lf_script_require_position("lf.teleport", args, 0, position, error))
		return FALSE;
	game = lf_script_api_require_game(self, "lf.teleport", error);
	if (game == NULL)
		return FALSE;

	lf_camera_rig_set_player_position(lf_game_get_rig(game), position);
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.spawn_flat(archive, record, x, y, z) -> flat index */
static gboolean
host_spawn_flat(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfGame *game;
	LfScene *scene;
	gint64 archive;
	gint64 record;
	gfloat position[3];
	guint index;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.spawn_flat", n_args, 5, 5, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &archive) || archive < 0 || archive > 511 ||
	    !lf_script_value_get_int64(&args[1], &record) || record < 0 || record > 255) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.spawn_flat: archive (0..511) and record (0..255) must be integers");
		return FALSE;
	}
	if (!lf_script_require_position("lf.spawn_flat", args, 2, position, error))
		return FALSE;
	game = lf_script_api_require_game(self, "lf.spawn_flat", error);
	if (game == NULL)
		return FALSE;

	scene = lf_game_get_scene(game);
	index = lf_scene_get_flat_count(scene);
	if (!lf_scene_add_flat(scene, (guint)archive, (guint)record, position, error))
		return FALSE;
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, (gint64)index);
	return TRUE;
}

/* lf.set_camera_mode("free" | "first-person" | "third-person") */
static gboolean
host_set_camera_mode(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfGame *game;
	const gchar *nick;
	gint mode;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.set_camera_mode", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.set_camera_mode", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_CAMERA_MODE, nick, &mode)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.set_camera_mode: unknown mode '%s' "
		            "(free, first-person, third-person)", nick);
		return FALSE;
	}
	game = lf_script_api_require_game(self, "lf.set_camera_mode", error);
	if (game == NULL)
		return FALSE;

	lf_camera_rig_set_mode(lf_game_get_rig(game), (LfCameraMode)mode);
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_game_functions[] = {
	{ "lf_teleport", host_teleport },
	{ "lf_spawn_flat", host_spawn_flat },
	{ "lf_set_camera_mode", host_set_camera_mode },
	{ NULL, NULL }
};
