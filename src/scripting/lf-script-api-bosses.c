/*
 * lf-script-api-bosses.c - lf.bosses.*: offline world bosses (M13, U13.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.bosses and the flat names lf_bosses_*: a region's world boss (the
 * player's region when the region is left out), its state, name, site,
 * phase and kills, making it stir or stand up, tagging it, resetting
 * it at its leash.  See
 * docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's world bosses (LF_ERROR_UNSUPPORTED without them) */
static LfWorldBosses *
require_bosses(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfWorldBosses *bosses;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	bosses = lf_world_bosses_get_for_session(session);
	if (bosses == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no world bosses", name);
	return bosses;
}

/* the optional region argument @index, else the player's region */
static gboolean
region_argument(
	LfWorldBosses  *bosses,
	const gchar    *name,
	guint           n_args,
	const GValue   *args,
	guint           index,
	gint           *out,
	GError        **error
){
	gdouble value;

	if (n_args <= index) {
		*out = lf_world_bosses_get_player_region(bosses);
		return TRUE;
	}
	if (!lf_script_require_number(name, args, index, &value, error))
		return FALSE;
	*out = (gint)value;
	return TRUE;
}

/* the region's boss record (nil result when there is none yet) */
static LfWorldBoss *
boss_argument(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	gboolean      *ok,
	GError       **error
){
	LfWorldBosses *bosses;
	gint region;

	*ok = FALSE;
	if (!lf_script_check_arity(name, n_args, 0, 1, error))
		return NULL;
	bosses = require_bosses(user_data, name, error);
	if (bosses == NULL || !region_argument(bosses, name, n_args, args, 0, &region, error))
		return NULL;
	*ok = TRUE;
	return lf_world_bosses_get(bosses, region);
}

/* lf.bosses.enabled() -> world-bosses.enabled */
static gboolean
host_bosses_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldBosses *bosses;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.bosses.enabled", n_args, 0, 0, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.enabled", error);
	if (bosses == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_world_bosses_is_enabled(bosses));
	return TRUE;
}

/* lf.bosses.region() -> the player's region, -1 none */
static gboolean
host_bosses_region(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldBosses *bosses;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.bosses.region", n_args, 0, 0, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.region", error);
	if (bosses == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_world_bosses_get_player_region(bosses));
	return TRUE;
}

/* one field of a region's boss: nil when the region has none yet */
#define BOSS_FIELD_HOST(fn, fname, body) \
	static gboolean \
	fn( \
		LrgScripting  *scripting, \
		guint          n_args, \
		const GValue  *args, \
		GValue        *return_value, \
		gpointer       user_data, \
		GError       **error \
	){ \
		g_autoptr(LfWorldBoss) boss = NULL; \
		gboolean ok; \
		(void)scripting; \
		boss = boss_argument(user_data, fname, n_args, args, &ok, error); \
		if (!ok) \
			return FALSE; \
		if (boss != NULL) { \
			body; \
		} \
		return TRUE; \
	}

/* lf.bosses.state([region]) -> "waiting", "stirring" or "standing" */
BOSS_FIELD_HOST(host_bosses_state, "lf.bosses.state",
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_WORLD_BOSS_STATE, (gint)boss->state)))
/* lf.bosses.name([region]) -> its unique name */
BOSS_FIELD_HOST(host_bosses_name, "lf.bosses.name", lf_script_return_string(return_value, boss->name))
/* lf.bosses.near([region]) -> the town its site is near */
BOSS_FIELD_HOST(host_bosses_near, "lf.bosses.near", lf_script_return_string(return_value, boss->near))
/* lf.bosses.mobile([region]) -> its kind, -1 while waiting */
BOSS_FIELD_HOST(host_bosses_mobile, "lf.bosses.mobile", lf_script_return_int(return_value, boss->mobile_id))
/* lf.bosses.phase([region]) -> 1 .. 3 */
BOSS_FIELD_HOST(host_bosses_phase, "lf.bosses.phase", lf_script_return_int(return_value, boss->phase))
/* lf.bosses.defeats([region]) -> the region's bosses killed */
BOSS_FIELD_HOST(host_bosses_defeats, "lf.bosses.defeats", lf_script_return_int(return_value, boss->defeats))
/* lf.bosses.site_x([region]) / site_y([region]) -> its site's map pixel */
BOSS_FIELD_HOST(host_bosses_site_x, "lf.bosses.site_x", lf_script_return_int(return_value, boss->site_x))
BOSS_FIELD_HOST(host_bosses_site_y, "lf.bosses.site_y", lf_script_return_int(return_value, boss->site_y))
/* lf.bosses.next_spawn([region]) -> game seconds it stirs at */
BOSS_FIELD_HOST(host_bosses_next_spawn, "lf.bosses.next_spawn",
	lf_script_return_double(return_value, (gdouble)boss->next_spawn))
/* lf.bosses.signature([region]) -> its signature legendary's id */
BOSS_FIELD_HOST(host_bosses_signature, "lf.bosses.signature", lf_script_return_string(return_value, boss->signature))
/* lf.bosses.tagged_by([region]) -> the party that tagged it, nil none */
BOSS_FIELD_HOST(host_bosses_tagged_by, "lf.bosses.tagged_by", lf_script_return_string(return_value, boss->tagged_by))
/* lf.bosses.load_id([region]) -> its entity's load id while it stands */
BOSS_FIELD_HOST(host_bosses_load_id, "lf.bosses.load_id",
	if (boss->load_id != 0) lf_script_return_load_id(return_value, boss->load_id))

/* lf.bosses.stir([region]) -> its name, the boss announced now */
static gboolean
host_bosses_stir(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfWorldBoss) boss = NULL;
	LfWorldBosses *bosses;
	gint region;

	(void)scripting;
	if (!lf_script_check_arity("lf.bosses.stir", n_args, 0, 1, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.stir", error);
	if (bosses == NULL || !region_argument(bosses, "lf.bosses.stir", n_args, args, 0, &region, error))
		return FALSE;
	boss = lf_world_bosses_stir(bosses, region, error);
	if (boss == NULL)
		return FALSE;
	lf_script_return_string(return_value, boss->name);
	return TRUE;
}

/* lf.bosses.spawn([distance]) -> the boss's load id, standing in front of the player */
static gboolean
host_bosses_spawn(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldBosses *bosses;
	LfEnemy *enemy;
	gdouble distance;

	(void)scripting;
	if (!lf_script_check_arity("lf.bosses.spawn", n_args, 0, 1, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.spawn", error);
	if (bosses == NULL)
		return FALSE;
	distance = 8.0;
	if (n_args == 1 && !lf_script_require_number("lf.bosses.spawn", args, 0, &distance, error))
		return FALSE;
	enemy = lf_world_bosses_spawn_near_player(bosses, (gfloat)distance, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(enemy)));
	return TRUE;
}

/* lf.bosses.find(id) -> the region of the standing boss with load id @id, -1 */
static gboolean
host_bosses_find(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldBosses *bosses;
	guint64 load_id;

	(void)scripting;
	if (!lf_script_check_arity("lf.bosses.find", n_args, 1, 1, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.find", error);
	if (bosses == NULL || !lf_script_require_load_id("lf.bosses.find", args, 0, &load_id, error))
		return FALSE;
	lf_script_return_int(return_value, lf_world_bosses_find(bosses, load_id));
	return TRUE;
}

/* lf.bosses.tag(region, party) -> true when @party tagged it now */
static gboolean
host_bosses_tag(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldBosses *bosses;
	const gchar *party;
	gdouble region;

	(void)scripting;
	if (!lf_script_check_arity("lf.bosses.tag", n_args, 2, 2, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.tag", error);
	if (bosses == NULL || !lf_script_require_number("lf.bosses.tag", args, 0, &region, error))
		return FALSE;
	party = lf_script_require_string("lf.bosses.tag", args, 1, error);
	if (party == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_world_bosses_tag(bosses, (gint)region, party));
	return TRUE;
}

/* lf.bosses.leash([region]) -> true when a standing boss broke off and reset at its site */
static gboolean
host_bosses_leash(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldBosses *bosses;
	gint region;

	(void)scripting;
	if (!lf_script_check_arity("lf.bosses.leash", n_args, 0, 1, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.leash", error);
	if (bosses == NULL || !region_argument(bosses, "lf.bosses.leash", n_args, args, 0, &region, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_world_bosses_leash_boss(bosses, region));
	return TRUE;
}

/* lf.bosses.lockout_until([region]) -> world seconds the region's weekly lockout ends at, 0 none */
static gboolean
host_bosses_lockout_until(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldBosses *bosses;
	gint region;

	(void)scripting;
	if (!lf_script_check_arity("lf.bosses.lockout_until", n_args, 0, 1, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.lockout_until", error);
	if (bosses == NULL ||
	    !region_argument(bosses, "lf.bosses.lockout_until", n_args, args, 0, &region, error))
		return FALSE;
	lf_script_return_double(return_value, (gdouble)lf_world_bosses_get_lockout_until(bosses, region));
	return TRUE;
}

/* lf.bosses.has_mount([region]) -> true when the player won the region's boss's mount */
static gboolean
host_bosses_has_mount(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldBosses *bosses;
	gint region;

	(void)scripting;
	if (!lf_script_check_arity("lf.bosses.has_mount", n_args, 0, 1, error))
		return FALSE;
	bosses = require_bosses(user_data, "lf.bosses.has_mount", error);
	if (bosses == NULL || !region_argument(bosses, "lf.bosses.has_mount", n_args, args, 0, &region, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_world_bosses_has_mount(bosses, region));
	return TRUE;
}

const LfHostFunction lf_script_api_bosses_functions[] = {
	{ "lf_bosses_enabled", host_bosses_enabled },
	{ "lf_bosses_region", host_bosses_region },
	{ "lf_bosses_state", host_bosses_state },
	{ "lf_bosses_name", host_bosses_name },
	{ "lf_bosses_near", host_bosses_near },
	{ "lf_bosses_mobile", host_bosses_mobile },
	{ "lf_bosses_phase", host_bosses_phase },
	{ "lf_bosses_defeats", host_bosses_defeats },
	{ "lf_bosses_site_x", host_bosses_site_x },
	{ "lf_bosses_site_y", host_bosses_site_y },
	{ "lf_bosses_next_spawn", host_bosses_next_spawn },
	{ "lf_bosses_signature", host_bosses_signature },
	{ "lf_bosses_tagged_by", host_bosses_tagged_by },
	{ "lf_bosses_load_id", host_bosses_load_id },
	{ "lf_bosses_stir", host_bosses_stir },
	{ "lf_bosses_spawn", host_bosses_spawn },
	{ "lf_bosses_find", host_bosses_find },
	{ "lf_bosses_tag", host_bosses_tag },
	{ "lf_bosses_leash", host_bosses_leash },
	{ "lf_bosses_lockout_until", host_bosses_lockout_until },
	{ "lf_bosses_has_mount", host_bosses_has_mount },
	{ NULL, NULL }
};
