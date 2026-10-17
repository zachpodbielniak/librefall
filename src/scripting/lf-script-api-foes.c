/*
 * lf-script-api-foes.c - lf.foes.*: elite and champion foes (M11, U11.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.foes and the flat names lf_foes_*: what a foe of the active space
 * stands as (its rank, powers, badge, kind, damage scale, Meaner
 * Monsters), promoting one, the naming rule, the champions' shield and
 * summons, the plain-foe loot cap.  Foes are named by load id (as
 * lf.entity does); an id that is not an enemy of the active space raises
 * LF_ERROR_NOT_FOUND.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* the session's foes (LF_ERROR_UNSUPPORTED without them) */
static LfFoes *
require_foes(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfFoes *foes;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	foes = lf_foes_get_for_session(session);
	if (foes == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no foes", name);
	return foes;
}

/* argument @index as the load id of an enemy of the active space */
static LfEnemy *
require_enemy(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfSession *session;
	LfEntity *entity;
	guint64 load_id;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	if (!lf_script_require_load_id(name, args, index, &load_id, error))
		return NULL;
	entity = lf_session_get_entities(session) != NULL
	         ? lf_entity_manager_find(lf_session_get_entities(session), load_id) : NULL;
	if (entity == NULL || !LF_IS_ENEMY(entity)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: no enemy %" G_GUINT64_FORMAT " in the active space", name, load_id);
		return NULL;
	}
	return LF_ENEMY(entity);
}

/* =========================================================================
 * One foe
 * ========================================================================= */

/* lf.foes.rank(id) -> "plain", "elite" or "champion" */
static gboolean
host_foes_rank(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.rank", n_args, 1, 1, error))
		return FALSE;
	enemy = require_enemy(user_data, "lf.foes.rank", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)lf_enemy_get_rank(enemy)));
	return TRUE;
}

/* lf.foes.affixes(id) -> a champion's powers, comma separated ("" none) */
static gboolean
host_foes_affixes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.affixes", n_args, 1, 1, error))
		return FALSE;
	enemy = require_enemy(user_data, "lf.foes.affixes", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	text = lf_foe_affixes_to_string(lf_enemy_get_affixes(enemy));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.foes.badge(id) -> the target frame's badge line, nil for a plain foe */
static gboolean
host_foes_badge(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.badge", n_args, 1, 1, error))
		return FALSE;
	enemy = require_enemy(user_data, "lf.foes.badge", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	text = lf_foes_describe(enemy);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.foes.kind_name(id) -> the name of its kind ("Orc Warlord") */
static gboolean
host_foes_kind_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.kind_name", n_args, 1, 1, error))
		return FALSE;
	enemy = require_enemy(user_data, "lf.foes.kind_name", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enemy_get_kind_name(enemy));
	return TRUE;
}

/* lf.foes.damage_scale(id) -> the factor on its damage */
static gboolean
host_foes_damage_scale(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.damage_scale", n_args, 1, 1, error))
		return FALSE;
	enemy = require_enemy(user_data, "lf.foes.damage_scale", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_enemy_get_damage_scale(enemy));
	return TRUE;
}

/* lf.foes.meaner(id) -> true when Meaner Monsters' row was applied to it */
static gboolean
host_foes_meaner(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.meaner", n_args, 1, 1, error))
		return FALSE;
	enemy = require_enemy(user_data, "lf.foes.meaner", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_enemy_is_meaner(enemy));
	return TRUE;
}

/* lf.foes.promote(id, rank [, affixes]) -> true when it became special */
static gboolean
host_foes_promote(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFoes *foes;
	LfEnemy *enemy;
	const gchar *nick;
	const gchar *list;
	gint rank;
	guint affixes;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.promote", n_args, 2, 3, error))
		return FALSE;
	foes = require_foes(user_data, "lf.foes.promote", error);
	enemy = foes != NULL ? require_enemy(user_data, "lf.foes.promote", args, 0, error) : NULL;
	nick = enemy != NULL ? lf_script_require_string("lf.foes.promote", args, 1, error) : NULL;
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_FOE_RANK, nick, &rank) || rank == LF_FOE_RANK_PLAIN) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.foes.promote: argument 2 must be \"elite\" or \"champion\", not \"%s\"", nick);
		return FALSE;
	}
	affixes = 0;
	list = n_args > 2 ? lf_script_value_get_string(&args[2]) : NULL;
	if (list != NULL && !lf_foe_affixes_from_string(list, &affixes, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_foes_promote(foes, enemy, (LfFoeRank)rank, affixes));
	return TRUE;
}

/* lf.foes.shield_up(id) -> true while a shielding champion's ward is up */
static gboolean
host_foes_shield_up(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFoes *foes;
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.shield_up", n_args, 1, 1, error))
		return FALSE;
	foes = require_foes(user_data, "lf.foes.shield_up", error);
	enemy = foes != NULL ? require_enemy(user_data, "lf.foes.shield_up", args, 0, error) : NULL;
	if (enemy == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_foes_is_shield_up(foes, enemy));
	return TRUE;
}

/* lf.foes.summons(id) -> a champion's minions alive */
static gboolean
host_foes_summons(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFoes *foes;
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.summons", n_args, 1, 1, error))
		return FALSE;
	foes = require_foes(user_data, "lf.foes.summons", error);
	enemy = foes != NULL ? require_enemy(user_data, "lf.foes.summons", args, 0, error) : NULL;
	if (enemy == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_foes_count_summons(foes, enemy));
	return TRUE;
}

/* =========================================================================
 * The space and the rules
 * ========================================================================= */

/* lf.foes.count([rank]) -> living elites and champions (or one rank) */
static gboolean
host_foes_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFoes *foes;
	gint rank;

	(void)scripting;
	if (!lf_script_check_arity("lf.foes.count", n_args, 0, 1, error))
		return FALSE;
	foes = require_foes(user_data, "lf.foes.count", error);
	if (foes == NULL ||
	    !lf_script_optional_nick("lf.foes.count", LF_TYPE_FOE_RANK, args, n_args, 0, LF_FOE_RANK_PLAIN, &rank,
	                             error))
		return FALSE;
	lf_script_return_int(return_value, lf_foes_count_special(foes, (LfFoeRank)rank));
	return TRUE;
}

/* lf.foes.loot_cap() -> the best tier of a plain foe's body ("none": no cap) */
static gboolean
host_foes_loot_cap(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFoes *foes;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.foes.loot_cap", n_args, 0, 0, error))
		return FALSE;
	foes = require_foes(user_data, "lf.foes.loot_cap", error);
	if (foes == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_foes_get_plain_loot_cap(foes)));
	return TRUE;
}

/* lf.foes.make_name(rank, affixes, humanoid, seed) -> "Given the Epithet" */
static gboolean
host_foes_make_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *name = NULL;
	const gchar *nick;
	const gchar *list;
	gint rank;
	guint affixes;
	gint64 seed;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.foes.make_name", n_args, 4, 4, error))
		return FALSE;
	nick = lf_script_require_string("lf.foes.make_name", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_FOE_RANK, nick, &rank)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.foes.make_name: unknown rank \"%s\"", nick);
		return FALSE;
	}
	list = lf_script_value_get_string(&args[1]);
	affixes = 0;
	if (list != NULL && !lf_foe_affixes_from_string(list, &affixes, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[3], &seed)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.foes.make_name: argument 4 must be a number");
		return FALSE;
	}
	name = lf_foe_make_name((LfFoeRank)rank, affixes, lf_script_value_is_truthy(&args[2]),
	                        (guint32)(seed & 0xffffffff));
	lf_script_return_string(return_value, name);
	return TRUE;
}

const LfHostFunction lf_script_api_foes_functions[] = {
	{ "lf_foes_rank", host_foes_rank },
	{ "lf_foes_affixes", host_foes_affixes },
	{ "lf_foes_badge", host_foes_badge },
	{ "lf_foes_kind_name", host_foes_kind_name },
	{ "lf_foes_damage_scale", host_foes_damage_scale },
	{ "lf_foes_meaner", host_foes_meaner },
	{ "lf_foes_promote", host_foes_promote },
	{ "lf_foes_shield_up", host_foes_shield_up },
	{ "lf_foes_summons", host_foes_summons },
	{ "lf_foes_count", host_foes_count },
	{ "lf_foes_loot_cap", host_foes_loot_cap },
	{ "lf_foes_make_name", host_foes_make_name },
	{ NULL, NULL }
};
