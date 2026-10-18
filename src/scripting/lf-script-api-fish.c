/*
 * lf-script-api-fish.c - lf.fish.* (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.fish and the flat names lf_fish_*: the session's #LfFishing for
 * scripts and macros.  lf.fish.cast() returns false while a line is out
 * (so a macro loop may call it every round) and raises when fishing
 * cannot start (fishing off, the profession not learned, no water);
 * the bite resolves on its own when nothing reels, so
 *
 *   while not lf.cancelled() do lf.fish.cast() lf.wait(1) end
 *
 * fishes until the macro is stopped.  See docs/professions/fishing.org
 * and docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* every host function has the same signature */
#define HOST_FUNCTION(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value, \
	                   gpointer user_data, GError **error)

static LfFishing *
require_fishing(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfFishing *fishing;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	fishing = lf_fishing_get_for_session(session);
	if (fishing == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no fishing", name);
	return fishing;
}

/* lf.fish.enabled() -> fishing.enabled */
HOST_FUNCTION(host_enabled)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.enabled", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.enabled", error);
	if (f == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_fishing_is_enabled(f));
	return TRUE;
}

/* lf.fish.cast() -> true when the line went out, false while one is out */
HOST_FUNCTION(host_cast)
{
	g_autoptr(GError) local = NULL;
	LfFishing *f;
	LfFishingState state;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.cast", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.cast", error);
	if (f == NULL)
		return FALSE;
	state = lf_fishing_get_state(f);
	if (state == LF_FISHING_STATE_CASTING || state == LF_FISHING_STATE_WAITING || state == LF_FISHING_STATE_BITE) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	if (!lf_fishing_cast(f, &local)) {
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "lf.fish.cast: ");
		return FALSE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.fish.state() -> idle, casting, waiting, bite, caught or escaped */
HOST_FUNCTION(host_state)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.state", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.state", error);
	if (f == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_FISHING_STATE, (gint)lf_fishing_get_state(f)));
	return TRUE;
}

/* lf.fish.reel() -> the grade nick ("none" without a bite: the line comes in empty) */
HOST_FUNCTION(host_reel)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.reel", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.reel", error);
	if (f == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_TIMING_GRADE, (gint)lf_fishing_reel(f)));
	return TRUE;
}

/* lf.fish.cancel() -> true: the line comes in, the repeat stops */
HOST_FUNCTION(host_cancel)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.cancel", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.cancel", error);
	if (f == NULL)
		return FALSE;
	lf_fishing_cancel(f);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.fish.repeat([on]) -> whether casts repeat (switching it when given) */
HOST_FUNCTION(host_repeat)
{
	LfFishing *f;

	(void)scripting;
	if (!lf_script_check_arity("lf.fish.repeat", n_args, 0, 1, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.repeat", error);
	if (f == NULL)
		return FALSE;
	if (n_args > 0)
		lf_fishing_set_repeat(f, lf_script_value_is_truthy(&args[0]));
	lf_script_return_boolean(return_value, lf_fishing_is_repeating(f));
	return TRUE;
}

/* lf.fish.press() -> the state after a press of the fish key */
HOST_FUNCTION(host_press)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.press", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.press", error);
	if (f == NULL)
		return FALSE;
	lf_fishing_press(f);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_FISHING_STATE, (gint)lf_fishing_get_state(f)));
	return TRUE;
}

/* lf.fish.water() -> none, river, coast or dungeon */
HOST_FUNCTION(host_water)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.water", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.water", error);
	if (f == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_FISHING_WATER, (gint)lf_fishing_get_water(f)));
	return TRUE;
}

/* lf.fish.set_water(nick | nil) -> true: overrides the detection (nil: detect) */
HOST_FUNCTION(host_set_water)
{
	LfFishing *f;
	gint water;

	(void)scripting;
	if (!lf_script_check_arity("lf.fish.set_water", n_args, 0, 1, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.set_water", error);
	if (f == NULL ||
	    !lf_script_optional_nick("lf.fish.set_water", LF_TYPE_FISHING_WATER, args, n_args, 0, -1, &water, error))
		return FALSE;
	lf_fishing_set_water(f, water);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.fish.catches() -> catches landed this session */
HOST_FUNCTION(host_catches)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.catches", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.catches", error);
	if (f == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_fishing_get_catch_count(f));
	return TRUE;
}

/* lf.fish.last() -> "material tier grade" of the last catch, nil before one */
HOST_FUNCTION(host_last)
{
	g_autofree gchar *text = NULL;
	LfFishing *f;
	const gchar *material;
	LfItemTier tier;
	LfTimingGrade grade;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.last", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.last", error);
	if (f == NULL)
		return FALSE;
	material = lf_fishing_get_last_catch(f, &tier, &grade);
	if (material == NULL)
		return TRUE;
	text = g_strdup_printf("%s %s %s", material, lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier),
	                       lf_enum_to_nick(LF_TYPE_TIMING_GRADE, (gint)grade));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.fish.status() -> the HUD's line */
HOST_FUNCTION(host_status)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.status", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.status", error);
	if (f == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_fishing_get_status(f));
	return TRUE;
}

/* lf.fish.time_left() -> seconds until the state moves on */
HOST_FUNCTION(host_time_left)
{
	LfFishing *f;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.time_left", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.time_left", error);
	if (f == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_fishing_get_time_left(f));
	return TRUE;
}

/* lf.fish.act() -> "position,start,width,perfect" of the bite's act, nil without */
HOST_FUNCTION(host_act)
{
	g_autofree gchar *text = NULL;
	LfFishing *f;
	LfTimingAct *act;
	gdouble start;
	gdouble width;
	gdouble perfect;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.fish.act", n_args, 0, 0, error))
		return FALSE;
	f = require_fishing(user_data, "lf.fish.act", error);
	if (f == NULL)
		return FALSE;
	act = lf_fishing_get_act(f);
	if (act == NULL)
		return TRUE;
	lf_timing_act_get_zone(act, &start, &width, &perfect);
	text = g_strdup_printf("%.3f,%.3f,%.3f,%.3f", lf_timing_act_get_position(act), start, width, perfect);
	lf_script_return_string(return_value, text);
	return TRUE;
}

const LfHostFunction lf_script_api_fish_functions[] = {
	{ "lf_fish_enabled", host_enabled },
	{ "lf_fish_cast", host_cast },
	{ "lf_fish_state", host_state },
	{ "lf_fish_reel", host_reel },
	{ "lf_fish_cancel", host_cancel },
	{ "lf_fish_repeat", host_repeat },
	{ "lf_fish_press", host_press },
	{ "lf_fish_water", host_water },
	{ "lf_fish_set_water", host_set_water },
	{ "lf_fish_catches", host_catches },
	{ "lf_fish_last", host_last },
	{ "lf_fish_status", host_status },
	{ "lf_fish_time_left", host_time_left },
	{ "lf_fish_act", host_act },
	{ NULL, NULL }
};
