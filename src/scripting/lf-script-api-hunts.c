/*
 * lf-script-api-hunts.c - lf.hunts.*: hunts, prey and the hunt vendor (M13, U13.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.hunts and the flat names lf_hunts_*: the hunt board of the player's
 * location (its offers by index), taking a prey, the hunt under way (its
 * fields, the signs, rumours, torment, ambush and stand), the marks and
 * the hunt vendor, and in the windowed game the board window and the
 * tracker.  Difficulties are LfHuntDifficulty nicks (normal, hard,
 * nightmare); positions are Daggerfall world coordinates except where a
 * name says "engine".
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* the session's hunts (LF_ERROR_UNSUPPORTED without one) */
static LfHunts *
require_hunts(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfHunts *hunts;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	hunts = lf_hunts_get_for_session(session);
	if (hunts == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no hunts", name);
	return hunts;
}

/* the hunt under way (LF_ERROR_NOT_FOUND without one) */
static LfPrey *
require_prey(
	LfHunts      *hunts,
	const gchar  *name,
	GError      **error
){
	LfPrey *prey;

	prey = lf_hunts_get_prey(hunts);
	if (prey == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no hunt is under way", name);
	return prey;
}

/* argument @index as an index (0 ..) */
static gboolean
require_index(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gint64 value;

	if (!lf_script_value_get_int64(&args[index], &value) || value < 0 || value > G_MAXINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u must be an index from 0", name, index + 1);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

/* the game's windows (LF_ERROR_UNSUPPORTED headless) */
static LfUiManager *
require_ui(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfGame *game;
	LfUiManager *ui;

	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	if (ui == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this game has no windows", name);
	return ui;
}

/* a field of a prey record; FALSE for an unknown field */
static gboolean
return_prey_field(
	LfPrey       *prey,
	const gchar  *field,
	GValue       *return_value
){
	if (strcmp(field, "name") == 0)
		lf_script_return_string(return_value, lf_prey_get_name(prey));
	else if (strcmp(field, "kind") == 0)
		lf_script_return_string(return_value, lf_prey_get_kind_name(prey));
	else if (strcmp(field, "mobile-id") == 0)
		lf_script_return_int(return_value, lf_prey_get_mobile_id(prey));
	else if (strcmp(field, "level") == 0)
		lf_script_return_int(return_value, lf_prey_get_level(prey));
	else if (strcmp(field, "rank") == 0)
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)lf_prey_get_rank(prey)));
	else if (strcmp(field, "affixes") == 0) {
		g_autofree gchar *text = lf_foe_affixes_to_string(lf_prey_get_affixes(prey));

		lf_script_return_string(return_value, text);
	} else if (strcmp(field, "difficulty") == 0)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_HUNT_DIFFICULTY, (gint)lf_prey_get_difficulty(prey)));
	else if (strcmp(field, "revenant") == 0)
		lf_script_return_int(return_value, lf_prey_get_revenant_id(prey));
	else if (strcmp(field, "seed") == 0)
		lf_script_return_int(return_value, lf_prey_get_seed(prey));
	else if (strcmp(field, "humanoid") == 0)
		lf_script_return_boolean(return_value, lf_prey_is_humanoid(prey));
	else
		return FALSE;
	return TRUE;
}

/* =========================================================================
 * The board
 * ========================================================================= */

/* lf.hunts.enabled() -> hunts.enabled */
static gboolean
host_hunts_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.enabled", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.enabled", error);
	if (hunts == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_hunts_is_enabled(hunts));
	return TRUE;
}

/* lf.hunts.available() -> a hunt board may be read here */
static gboolean
host_hunts_available(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.available", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.available", error);
	if (hunts == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_hunts_board_available(hunts));
	return TRUE;
}

/* lf.hunts.board() -> the number of offers of the board here */
static gboolean
host_hunts_board(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) offers = NULL;
	LfHunts *hunts;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.board", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.board", error);
	if (hunts == NULL)
		return FALSE;
	offers = lf_hunts_list_board(hunts);
	lf_script_return_int(return_value, offers->len);
	return TRUE;
}

/* lf.hunts.offer(index, field [, difficulty]) -> a field of an offer */
static gboolean
host_hunts_offer(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfPrey) prey = NULL;
	LfHunts *hunts;
	const gchar *field;
	guint index;
	gint difficulty;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.offer", n_args, 2, 3, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.offer", error);
	if (hunts == NULL || !require_index("lf.hunts.offer", args, 0, &index, error))
		return FALSE;
	field = lf_script_require_string("lf.hunts.offer", args, 1, error);
	if (field == NULL ||
	    !lf_script_optional_nick("lf.hunts.offer", LF_TYPE_HUNT_DIFFICULTY, args, n_args, 2,
	                             LF_HUNT_DIFFICULTY_NORMAL, &difficulty, error))
		return FALSE;
	prey = lf_hunts_get_offer(hunts, index, (LfHuntDifficulty)difficulty);
	if (prey == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.hunts.offer: the board has no offer %u", index);
		return FALSE;
	}
	if (!return_prey_field(prey, field, return_value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.hunts.offer: unknown field \"%s\"", field);
		return FALSE;
	}
	return TRUE;
}

/* lf.hunts.accept(index [, difficulty]) -> the prey's name */
static gboolean
host_hunts_accept(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	LfPrey *prey;
	guint index;
	gint difficulty;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.accept", n_args, 1, 2, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.accept", error);
	if (hunts == NULL || !require_index("lf.hunts.accept", args, 0, &index, error) ||
	    !lf_script_optional_nick("lf.hunts.accept", LF_TYPE_HUNT_DIFFICULTY, args, n_args, 1,
	                             LF_HUNT_DIFFICULTY_NORMAL, &difficulty, error))
		return FALSE;
	prey = lf_hunts_accept(hunts, index, (LfHuntDifficulty)difficulty, error);
	if (prey == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_prey_get_name(prey));
	return TRUE;
}

/* =========================================================================
 * The hunt under way
 * ========================================================================= */

/* lf.hunts.active() -> a hunt is under way */
static gboolean
host_hunts_active(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.active", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.active", error);
	if (hunts == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_hunts_get_prey(hunts) != NULL);
	return TRUE;
}

/* lf.hunts.get(field) -> a field of the hunt under way */
static gboolean
host_hunts_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	LfPrey *prey;
	const gchar *field;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.get", n_args, 1, 1, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.get", error);
	if (hunts == NULL)
		return FALSE;
	field = lf_script_require_string("lf.hunts.get", args, 0, error);
	if (field == NULL)
		return FALSE;
	prey = require_prey(hunts, "lf.hunts.get", error);
	if (prey == NULL)
		return FALSE;
	if (return_prey_field(prey, field, return_value))
		return TRUE;
	if (strcmp(field, "id") == 0) {
		lf_script_return_int(return_value, lf_hunts_get_hunt_id(hunts));
	} else if (strcmp(field, "signs") == 0) {
		lf_script_return_int(return_value, lf_hunts_get_signs_found(hunts));
	} else if (strcmp(field, "needed") == 0) {
		lf_script_return_int(return_value, lf_hunts_get_signs_needed(hunts));
	} else if (strcmp(field, "revealed") == 0) {
		lf_script_return_boolean(return_value, lf_hunts_is_revealed(hunts));
	} else if (strcmp(field, "radius") == 0) {
		lf_script_return_double(return_value, lf_hunts_get_search_radius(hunts));
	} else if (strcmp(field, "stash") == 0) {
		lf_script_return_int(return_value, lf_hunts_get_stash(hunts));
	} else if (strcmp(field, "torments") == 0) {
		lf_script_return_int(return_value, lf_hunts_get_torment_count(hunts));
	} else if (strcmp(field, "next-torment") == 0) {
		guint64 at;
		guint64 now;

		at = lf_hunts_get_next_torment(hunts);
		now = lf_world_time_to_seconds(lf_session_get_world_time(lf_hunts_get_session(hunts)));
		if (at == 0)
			lf_script_return_int(return_value, -1);
		else
			lf_script_return_int(return_value, at > now ? (gint64)(at - now) : 0);
	} else if (strcmp(field, "hobble") == 0) {
		lf_script_return_int(return_value, (gint64)lf_hunts_get_curse_left(hunts, LF_HUNT_TORMENT_HOBBLE));
	} else if (strcmp(field, "unnerve") == 0) {
		lf_script_return_int(return_value, (gint64)lf_hunts_get_curse_left(hunts, LF_HUNT_TORMENT_UNNERVE));
	} else if (strcmp(field, "ambush-attempts") == 0) {
		lf_script_return_int(return_value, lf_hunts_get_ambush_attempts(hunts));
	} else if (strcmp(field, "load-id") == 0) {
		LfEnemy *enemy;

		enemy = lf_hunts_get_prey_enemy(hunts);
		if (enemy != NULL)
			lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(enemy)));
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.hunts.get: unknown field \"%s\"", field);
		return FALSE;
	}
	return TRUE;
}

/* lf.hunts.mark(axis [, engine]) -> the next sign's (else the lair's)
 * world "x" or "z"; with engine truthy, the engine "x", "y" or "z" in
 * the exterior (nil elsewhere) */
static gboolean
host_hunts_mark(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	LfSession *session;
	LfWorld *world;
	const gchar *axis;
	gdouble x;
	gdouble z;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.mark", n_args, 1, 2, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.mark", error);
	if (hunts == NULL || require_prey(hunts, "lf.hunts.mark", error) == NULL)
		return FALSE;
	axis = lf_script_require_string("lf.hunts.mark", args, 0, error);
	if (axis == NULL)
		return FALSE;
	if (!lf_hunts_get_next_sign(hunts, &x, &z))
		lf_hunts_get_lair(hunts, &x, &z);
	if (n_args < 2 || !lf_script_value_is_truthy(&args[1])) {
		if (strcmp(axis, "x") == 0)
			lf_script_return_double(return_value, x);
		else if (strcmp(axis, "z") == 0)
			lf_script_return_double(return_value, z);
		else {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.hunts.mark: the axis is \"x\" or \"z\"");
			return FALSE;
		}
		return TRUE;
	}
	session = lf_hunts_get_session(hunts);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_world_get_overworld(world) != NULL) {
		gfloat engine[3];
		gfloat feet[3];

		lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(lf_world_get_overworld(world)), x, z,
		                                  engine);
		lf_session_get_player_position(session, feet);
		engine[1] = feet[1];
		if (strcmp(axis, "x") == 0)
			lf_script_return_double(return_value, engine[0]);
		else if (strcmp(axis, "y") == 0)
			lf_script_return_double(return_value, engine[1]);
		else if (strcmp(axis, "z") == 0)
			lf_script_return_double(return_value, engine[2]);
		else {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.hunts.mark: the axis is \"x\", \"y\" or \"z\"");
			return FALSE;
		}
	}
	return TRUE;
}

/* lf.hunts.find(world_x, world_z) -> a sign was found there */
static gboolean
host_hunts_find(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	gdouble x;
	gdouble z;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.find", n_args, 2, 2, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.find", error);
	if (hunts == NULL || !lf_script_require_number("lf.hunts.find", args, 0, &x, error) ||
	    !lf_script_require_number("lf.hunts.find", args, 1, &z, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_hunts_find_signs(hunts, x, z));
	return TRUE;
}

/* lf.hunts.sign(index) -> the kind nick of a found sign, nil when not found */
static gboolean
host_hunts_sign(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	LfHuntSignKind kind;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.sign", n_args, 1, 1, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.sign", error);
	if (hunts == NULL || !require_index("lf.hunts.sign", args, 0, &index, error))
		return FALSE;
	if (lf_hunts_get_sign(hunts, index, &kind, NULL, NULL))
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_HUNT_SIGN_KIND, (gint)kind));
	return TRUE;
}

/* lf.hunts.rumour() -> true (refusals raise) */
static gboolean
host_hunts_rumour(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.rumour", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.rumour", error);
	if (hunts == NULL || !lf_hunts_ask_rumour(hunts, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.hunts.torment() -> the torment's nick (refusals raise) */
static gboolean
host_hunts_torment(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	LfHuntTorment torment;
	GError *local;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.torment", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.torment", error);
	if (hunts == NULL)
		return FALSE;
	local = NULL;
	torment = lf_hunts_torment(hunts, &local);
	if (local != NULL) {
		g_propagate_error(error, local);
		return FALSE;
	}
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_HUNT_TORMENT, (gint)torment));
	return TRUE;
}

/* lf.hunts.ambush() -> the load id of the prey that struck */
static gboolean
host_hunts_ambush(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	LfEnemy *enemy;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.ambush", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.ambush", error);
	if (hunts == NULL)
		return FALSE;
	enemy = lf_hunts_ambush(hunts, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(enemy)));
	return TRUE;
}

/* lf.hunts.stand([distance]) -> the load id of the prey stood metres east */
static gboolean
host_hunts_stand(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	LfEnemy *enemy;
	gdouble distance;
	gfloat feet[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.stand", n_args, 0, 1, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.stand", error);
	if (hunts == NULL)
		return FALSE;
	distance = 5.0;
	if (n_args > 0 && !lf_script_require_number("lf.hunts.stand", args, 0, &distance, error))
		return FALSE;
	lf_session_get_player_position(lf_hunts_get_session(hunts), feet);
	feet[0] += (gfloat)distance;
	enemy = lf_hunts_stand_prey(hunts, feet, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(enemy)));
	return TRUE;
}

/* lf.hunts.abandon() -> true (raises without a hunt) */
static gboolean
host_hunts_abandon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.abandon", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.abandon", error);
	if (hunts == NULL || !lf_hunts_abandon(hunts, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.hunts.tracker() -> the tracker's lines, one per line ("" no hunt) */
static gboolean
host_hunts_tracker(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *text = NULL;
	LfHunts *hunts;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.hunts.tracker", n_args, 0, 0, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.tracker", error);
	if (hunts == NULL)
		return FALSE;
	lines = lf_hunts_describe(hunts);
	text = g_strjoinv("\n", lines);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* =========================================================================
 * Marks and the vendor
 * ========================================================================= */

/* lf.hunts.currency([marks]) -> the hunt marks (set first when given) */
static gboolean
host_hunts_currency(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	gint64 marks;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.currency", n_args, 0, 1, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.currency", error);
	if (hunts == NULL)
		return FALSE;
	if (n_args > 0) {
		if (!lf_script_value_get_int64(&args[0], &marks) || marks < 0 || marks > G_MAXINT) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.hunts.currency: marks must be 0 or more");
			return FALSE;
		}
		lf_hunts_set_currency(hunts, (gint)marks);
	}
	lf_script_return_int(return_value, lf_hunts_get_currency(hunts));
	return TRUE;
}

/* lf.hunts.completed(difficulty) -> prey slain at it */
static gboolean
host_hunts_completed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHunts *hunts;
	gint difficulty;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.completed", n_args, 1, 1, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.completed", error);
	if (hunts == NULL ||
	    !lf_script_optional_nick("lf.hunts.completed", LF_TYPE_HUNT_DIFFICULTY, args, n_args, 0,
	                             LF_HUNT_DIFFICULTY_NORMAL, &difficulty, error))
		return FALSE;
	lf_script_return_int(return_value, lf_hunts_get_completed(hunts, (LfHuntDifficulty)difficulty));
	return TRUE;
}

/* lf.hunts.vendor([index]) -> the wares' count, or a ware's "label:cost" */
static gboolean
host_hunts_vendor(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	guint index;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.hunts.vendor", n_args, 0, 1, error))
		return FALSE;
	if (n_args == 0) {
		lf_script_return_int(return_value, lf_hunt_vendor_get_count());
		return TRUE;
	}
	if (!require_index("lf.hunts.vendor", args, 0, &index, error))
		return FALSE;
	if (lf_hunt_vendor_get_label(index) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.hunts.vendor: no ware %u", index);
		return FALSE;
	}
	text = g_strdup_printf("%s:%d", lf_hunt_vendor_get_label(index), lf_hunt_vendor_get_cost(index));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.hunts.buy(index[, slot]) -> the bought piece's uid, true for the lure; slot (a LfHuntArmorSlot nick:
 * "helm", "boots", ...) picks the piece of an armour ware and stays for the next buys (gaps) */
static gboolean
host_hunts_buy(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) item = NULL;
	LfHunts *hunts;
	gint slot;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.buy", n_args, 1, 2, error))
		return FALSE;
	hunts = require_hunts(user_data, "lf.hunts.buy", error);
	if (hunts == NULL || !require_index("lf.hunts.buy", args, 0, &index, error))
		return FALSE;
	if (n_args > 1) {
		if (!lf_script_optional_nick("lf.hunts.buy", LF_TYPE_HUNT_ARMOR_SLOT, args, n_args, 1,
		                             (gint)lf_hunts_get_vendor_slot(hunts), &slot, error))
			return FALSE;
		lf_hunts_set_vendor_slot(hunts, (LfHuntArmorSlot)slot);
	}
	if (!lf_hunts_vendor_buy(hunts, index, &item, error))
		return FALSE;
	if (item != NULL)
		lf_script_return_load_id(return_value, lf_item_get_uid(item));
	else
		lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* =========================================================================
 * The windows
 * ========================================================================= */

/* lf.hunts.open_board([anywhere [, difficulty [, vendor]]]) -> it is open */
static gboolean
host_hunts_open_board(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gint difficulty;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.open_board", n_args, 0, 3, error))
		return FALSE;
	ui = require_ui(user_data, "lf.hunts.open_board", error);
	if (ui == NULL)
		return FALSE;
	if (n_args > 1) {
		if (!lf_script_optional_nick("lf.hunts.open_board", LF_TYPE_HUNT_DIFFICULTY, args, n_args, 1,
		                             LF_HUNT_DIFFICULTY_NORMAL, &difficulty, error))
			return FALSE;
		lf_ui_hunts_set_difficulty(ui, (LfHuntDifficulty)difficulty);
	}
	lf_ui_hunts_set_vendor(ui, n_args > 2 && lf_script_value_is_truthy(&args[2]));
	lf_script_return_boolean(return_value,
	                         lf_ui_hunts_open_board(ui, n_args > 0 && lf_script_value_is_truthy(&args[0])));
	return TRUE;
}

/* lf.hunts.board_line(row) -> a row of the open board, nil when empty */
static gboolean
host_hunts_board_line(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	guint row;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.board_line", n_args, 1, 1, error))
		return FALSE;
	ui = require_ui(user_data, "lf.hunts.board_line", error);
	if (ui == NULL || !require_index("lf.hunts.board_line", args, 0, &row, error))
		return FALSE;
	lf_script_return_string(return_value, lf_ui_hunts_get_board_line(ui, row));
	return TRUE;
}

/* lf.hunts.tracker_line(row) -> a line of the HUD tracker, nil when hidden */
static gboolean
host_hunts_tracker_line(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	guint row;

	(void)scripting;
	if (!lf_script_check_arity("lf.hunts.tracker_line", n_args, 1, 1, error))
		return FALSE;
	ui = require_ui(user_data, "lf.hunts.tracker_line", error);
	if (ui == NULL || !require_index("lf.hunts.tracker_line", args, 0, &row, error))
		return FALSE;
	lf_script_return_string(return_value, lf_ui_hunts_get_tracker_line(ui, row));
	return TRUE;
}

const LfHostFunction lf_script_api_hunts_functions[] = {
	{ "lf_hunts_enabled", host_hunts_enabled },
	{ "lf_hunts_available", host_hunts_available },
	{ "lf_hunts_board", host_hunts_board },
	{ "lf_hunts_offer", host_hunts_offer },
	{ "lf_hunts_accept", host_hunts_accept },
	{ "lf_hunts_active", host_hunts_active },
	{ "lf_hunts_get", host_hunts_get },
	{ "lf_hunts_mark", host_hunts_mark },
	{ "lf_hunts_find", host_hunts_find },
	{ "lf_hunts_sign", host_hunts_sign },
	{ "lf_hunts_rumour", host_hunts_rumour },
	{ "lf_hunts_torment", host_hunts_torment },
	{ "lf_hunts_ambush", host_hunts_ambush },
	{ "lf_hunts_stand", host_hunts_stand },
	{ "lf_hunts_abandon", host_hunts_abandon },
	{ "lf_hunts_tracker", host_hunts_tracker },
	{ "lf_hunts_currency", host_hunts_currency },
	{ "lf_hunts_completed", host_hunts_completed },
	{ "lf_hunts_vendor", host_hunts_vendor },
	{ "lf_hunts_buy", host_hunts_buy },
	{ "lf_hunts_open_board", host_hunts_open_board },
	{ "lf_hunts_board_line", host_hunts_board_line },
	{ "lf_hunts_tracker_line", host_hunts_tracker_line },
	{ NULL, NULL }
};
