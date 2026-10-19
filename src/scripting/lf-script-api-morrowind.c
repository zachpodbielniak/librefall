/*
 * lf-script-api-morrowind.c - lf.morrowind.*: what the Morrowind layer
 * shows (M14 U14.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API.  Read-only views of the
 * running game's Morrowind bodies (docs/look/morrowind-layer.org), for
 * window checks and mods; headless runs have no game window
 * (LF_ERROR_UNSUPPORTED).  @arms is truthy for the first-person arms,
 * else the third-person body.
 *
 *   active(arms) -> bool        the body (or the arms) exists
 *   error() -> string|nil       why the layer stays classic
 *   parts(arms) -> int          skinned meshes built
 *   group(arms) -> string|nil   the KF group playing
 *   motion(arms) -> string|nil  the LfMwMotion nick
 *   stance(arms) -> string|nil  the LfMwStance nick of the weapon
 *   drawn(arms) -> bool         the weapon is in the hand
 *   slot(arms, slot) -> string|nil  the BODY id dressing an LfMwPartSlot
 *   kind(arms, slot) -> string|nil  skin, clothing or armor there
 *   effect(arms) -> number      seconds the spell effect still shows
 *   npc_bodies() -> int         townspeople drawn as bodies
 *   quiver(arms) -> int         arrows shown in the quiver (gaps G8)
 *   nocked(arms) -> bool        an arrow is on the bow (gaps G8)
 *   blocking(arms) -> bool      the shield is raised (gaps G8)
 *   played(arms) -> number      seconds the group has played (gaps G8)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the actor asked for (after an arity check); NULL without one is no
 * error: the functions return nil or false */
static gboolean
find_actor(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          min_args,
	guint          max_args,
	LfMwActor    **out,
	GError       **error
){
	LfGame *game;

	*out = NULL;
	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return FALSE;
	*out = lf_game_mw_get_actor(game, n_args > 0 && lf_script_value_is_truthy(&args[0]));
	return TRUE;
}

static gboolean
host_morrowind_active(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.active", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_boolean(return_value, actor != NULL);
	return TRUE;
}

static gboolean
host_morrowind_error(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.morrowind.error", n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.morrowind.error", error);
	if (game == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_game_mw_get_error(game));
	return TRUE;
}

static gboolean
host_morrowind_parts(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.parts", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_int(return_value, actor != NULL ? (gint64)lf_mw_actor_get_part_count(actor) : 0);
	return TRUE;
}

static gboolean
host_morrowind_group(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.group", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_string(return_value, actor != NULL ? lf_mw_actor_get_group(actor) : NULL);
	return TRUE;
}

static gboolean
host_morrowind_motion(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.motion", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_string(return_value, actor != NULL
	                        ? lf_enum_to_nick(LF_TYPE_MW_MOTION, (gint)lf_mw_actor_get_motion(actor)) : NULL);
	return TRUE;
}

static gboolean
host_morrowind_stance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.stance", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_string(return_value, actor != NULL
	                        ? lf_enum_to_nick(LF_TYPE_MW_STANCE, (gint)lf_mw_actor_get_stance(actor)) : NULL);
	return TRUE;
}

static gboolean
host_morrowind_drawn(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.drawn", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_boolean(return_value, actor != NULL && lf_mw_actor_get_weapon_drawn(actor));
	return TRUE;
}

/* the slot nick argument (index 1) */
static gboolean
slot_argument(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	LfMwPartSlot  *out,
	GError       **error
){
	gint slot;

	if (n_args < 2) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a slot nick is required", name);
		return FALSE;
	}
	if (!lf_script_optional_nick(name, LF_TYPE_MW_PART_SLOT, args, n_args, 1, 0, &slot, error))
		return FALSE;
	*out = (LfMwPartSlot)slot;
	return TRUE;
}

static gboolean
host_morrowind_slot(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;
	LfMwPartSlot slot;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.slot", n_args, args, 2, 2, &actor, error) ||
	    !slot_argument("lf.morrowind.slot", n_args, args, &slot, error))
		return FALSE;
	lf_script_return_string(return_value, actor != NULL
	                        ? lf_mw_body_plan_get_body_id(lf_mw_actor_get_plan(actor), slot) : NULL);
	return TRUE;
}

static gboolean
host_morrowind_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;
	LfMwPartSlot slot;
	LfMwBodyPlan *plan;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.kind", n_args, args, 2, 2, &actor, error) ||
	    !slot_argument("lf.morrowind.kind", n_args, args, &slot, error))
		return FALSE;
	plan = actor != NULL ? lf_mw_actor_get_plan(actor) : NULL;
	lf_script_return_string(return_value, plan != NULL && lf_mw_body_plan_get_model(plan, slot) != NULL
	                        ? lf_enum_to_nick(LF_TYPE_MW_BODY_PART_KIND,
	                                          (gint)lf_mw_body_plan_get_kind(plan, slot)) : NULL);
	return TRUE;
}

static gboolean
host_morrowind_effect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.effect", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_double(return_value, actor != NULL ? (gdouble)lf_mw_actor_get_effect_time(actor) : 0.0);
	return TRUE;
}

static gboolean
host_morrowind_npc_bodies(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.morrowind.npc_bodies", n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.morrowind.npc_bodies", error);
	if (game == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_game_mw_count_npc_bodies(game));
	return TRUE;
}

/* gaps G8: quiver(arms) -> the arrows shown in the quiver */
static gboolean
host_morrowind_quiver(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.quiver", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_int(return_value, actor != NULL ? (gint64)lf_mw_actor_get_quiver_count(actor) : 0);
	return TRUE;
}

/* gaps G8: nocked(arms) -> an arrow is on the bow */
static gboolean
host_morrowind_nocked(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;
	gfloat matrix[16];

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.nocked", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_boolean(return_value, actor != NULL && lf_mw_actor_get_arrow_matrix(actor, matrix));
	return TRUE;
}

/* gaps G8: blocking(arms) -> the shield is raised */
static gboolean
host_morrowind_blocking(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.blocking", n_args, args, 0, 1, &actor, error))
		return FALSE;
	lf_script_return_boolean(return_value, actor != NULL && lf_mw_actor_is_blocking(actor));
	return TRUE;
}

/* gaps G8: played(arms) -> seconds since the playing range's start */
static gboolean
host_morrowind_played(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMwActor *actor;
	gfloat start;
	gfloat now;

	(void)scripting;
	if (!find_actor(user_data, "lf.morrowind.played", n_args, args, 0, 1, &actor, error))
		return FALSE;
	start = 0.0f;
	now = actor != NULL ? lf_mw_actor_get_time(actor, &start, NULL) : 0.0f;
	lf_script_return_double(return_value, actor != NULL ? (gdouble)(now - start) : 0.0);
	return TRUE;
}

const LfHostFunction lf_script_api_morrowind_functions[] = {
	{ "lf_morrowind_active", host_morrowind_active },
	{ "lf_morrowind_error", host_morrowind_error },
	{ "lf_morrowind_parts", host_morrowind_parts },
	{ "lf_morrowind_group", host_morrowind_group },
	{ "lf_morrowind_motion", host_morrowind_motion },
	{ "lf_morrowind_stance", host_morrowind_stance },
	{ "lf_morrowind_drawn", host_morrowind_drawn },
	{ "lf_morrowind_slot", host_morrowind_slot },
	{ "lf_morrowind_kind", host_morrowind_kind },
	{ "lf_morrowind_effect", host_morrowind_effect },
	{ "lf_morrowind_npc_bodies", host_morrowind_npc_bodies },
	{ "lf_morrowind_quiver", host_morrowind_quiver },
	{ "lf_morrowind_nocked", host_morrowind_nocked },
	{ "lf_morrowind_blocking", host_morrowind_blocking },
	{ "lf_morrowind_played", host_morrowind_played },
	{ NULL, NULL }
};
