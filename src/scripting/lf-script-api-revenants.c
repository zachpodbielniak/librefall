/*
 * lf-script-api-revenants.c - lf.revenants.*: revenants and feuds (M12, U12.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.revenants and the flat names lf_revenants_*: the feud ledger of the
 * session (its records by id), recording a foe, standing a revenant,
 * the kill-or-spare choice, lairs, bands and flights.  Revenants are
 * named by their ledger id (a number), foes by load id (as lf.entity
 * does); an unknown id raises LF_ERROR_NOT_FOUND.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>
#include <string.h>

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* the session's ledger (LF_ERROR_UNSUPPORTED without one) */
static LfRevenants *
require_ledger(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfRevenants *revenants;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	revenants = lf_revenants_get_for_session(session);
	if (revenants == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no feud ledger", name);
	return revenants;
}

/* argument @index as a revenant's id */
static LfRevenant *
require_revenant(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	LfRevenants  **out_ledger,
	GError       **error
){
	LfRevenants *revenants;
	LfRevenant *revenant;
	gint64 id;

	revenants = require_ledger(user_data, name, error);
	if (revenants == NULL)
		return NULL;
	if (!lf_script_value_get_int64(&args[index], &id) || id <= 0 || id > G_MAXUINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u must be a revenant id", name, index + 1);
		return NULL;
	}
	revenant = lf_revenants_get(revenants, (guint)id);
	if (revenant == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no revenant %" G_GINT64_FORMAT, name, id);
		return NULL;
	}
	if (out_ledger != NULL)
		*out_ledger = revenants;
	return revenant;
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
 * The ledger
 * ========================================================================= */

/* lf.revenants.enabled() -> foes.revenants */
static gboolean
host_revenants_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.revenants.enabled", n_args, 0, 0, error))
		return FALSE;
	revenants = require_ledger(user_data, "lf.revenants.enabled", error);
	if (revenants == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_revenants_is_enabled(revenants));
	return TRUE;
}

/* lf.revenants.count([living]) -> records (only living feuds when true) */
static gboolean
host_revenants_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.count", n_args, 0, 1, error))
		return FALSE;
	revenants = require_ledger(user_data, "lf.revenants.count", error);
	if (revenants == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_revenants_get_count(revenants, n_args > 0 && lf_script_value_is_truthy(&args[0])));
	return TRUE;
}

/* lf.revenants.ids() -> "3,1,2": the living first, strongest first */
static gboolean
host_revenants_ids(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(GString) text = NULL;
	LfRevenants *revenants;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.revenants.ids", n_args, 0, 0, error))
		return FALSE;
	revenants = require_ledger(user_data, "lf.revenants.ids", error);
	if (revenants == NULL)
		return FALSE;
	list = lf_revenants_list(revenants);
	text = g_string_new(NULL);
	for (i = 0; i < list->len; i++)
		g_string_append_printf(text, "%s%u", i > 0 ? "," : "",
		                       lf_revenant_get_id((LfRevenant *)g_ptr_array_index(list, i)));
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.revenants.of(load_id) -> the revenant the foe stands as, nil */
static gboolean
host_revenants_of(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenant *revenant;
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.of", n_args, 1, 1, error))
		return FALSE;
	enemy = require_enemy(user_data, "lf.revenants.of", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	revenant = lf_revenants_find_for_enemy(enemy);
	if (revenant != NULL)
		lf_script_return_int(return_value, lf_revenant_get_id(revenant));
	return TRUE;
}

/* lf.revenants.badge(load_id) -> the target frame's badge, nil */
static gboolean
host_revenants_badge(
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
	if (!lf_script_check_arity("lf.revenants.badge", n_args, 1, 1, error))
		return FALSE;
	enemy = require_enemy(user_data, "lf.revenants.badge", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	text = lf_revenants_describe(enemy);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/*
 * lf.revenants.get(id, field) -> one field of a record: "name", "given",
 * "kind", "grade", "level", "rank", "state", "deed", "fate", "kills",
 * "escapes", "returns", "due" (game seconds until due, 0 when due),
 * "lair" (nil without), "trophy" (nil before), "load-id" (nil when not
 * standing); G9: "habit" (the way it learned of the player, "none"),
 * "weakness" (nil until found), "signature" (its signature blow's name)
 */
static gboolean
host_revenants_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;
	LfRevenant *revenant;
	const gchar *field;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.get", n_args, 2, 2, error))
		return FALSE;
	revenant = require_revenant(user_data, "lf.revenants.get", args, 0, &revenants, error);
	if (revenant == NULL)
		return FALSE;
	field = lf_script_require_string("lf.revenants.get", args, 1, error);
	if (field == NULL)
		return FALSE;
	if (g_strcmp0(field, "name") == 0)
		lf_script_return_string(return_value, lf_revenant_get_name(revenant));
	else if (g_strcmp0(field, "given") == 0)
		lf_script_return_string(return_value, lf_revenant_get_given(revenant));
	else if (g_strcmp0(field, "kind") == 0)
		lf_script_return_string(return_value, lf_revenant_get_kind_name(revenant));
	else if (g_strcmp0(field, "grade") == 0)
		lf_script_return_int(return_value, lf_revenant_get_grade(revenant));
	else if (g_strcmp0(field, "level") == 0)
		lf_script_return_int(return_value, lf_revenant_get_level(revenant));
	else if (g_strcmp0(field, "rank") == 0)
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)lf_revenant_get_rank(revenant)));
	else if (g_strcmp0(field, "state") == 0)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_REVENANT_STATE, (gint)lf_revenant_get_state(revenant)));
	else if (g_strcmp0(field, "deed") == 0)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_REVENANT_DEED, (gint)lf_revenant_get_deed(revenant)));
	else if (g_strcmp0(field, "fate") == 0)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_REVENANT_END, (gint)lf_revenant_get_end(revenant)));
	else if (g_strcmp0(field, "kills") == 0)
		lf_script_return_int(return_value, lf_revenant_get_kills(revenant));
	else if (g_strcmp0(field, "escapes") == 0)
		lf_script_return_int(return_value, lf_revenant_get_escapes(revenant));
	else if (g_strcmp0(field, "returns") == 0)
		lf_script_return_int(return_value, lf_revenant_get_returns(revenant));
	else if (g_strcmp0(field, "due") == 0) {
		LfSession *session;
		guint64 now;

		session = lf_revenants_get_session(revenants);
		now = session != NULL && lf_session_get_world_time(session) != NULL
		      ? lf_world_time_to_seconds(lf_session_get_world_time(session)) : 0;
		lf_script_return_int(return_value, lf_revenant_get_due(revenant) > now
		                                   ? (gint64)(lf_revenant_get_due(revenant) - now) : 0);
	} else if (g_strcmp0(field, "lair") == 0)
		lf_script_return_string(return_value, lf_revenant_get_lair(revenant, NULL, NULL));
	else if (g_strcmp0(field, "trophy") == 0)
		lf_script_return_string(return_value, lf_revenant_get_trophy(revenant));
	else if (g_strcmp0(field, "load-id") == 0) {
		if (lf_revenant_get_load_id(revenant) != 0)
			lf_script_return_load_id(return_value, lf_revenant_get_load_id(revenant));
	} else if (g_strcmp0(field, "habit") == 0)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_REVENANT_HABIT, (gint)lf_revenant_get_habit(revenant)));
	else if (g_strcmp0(field, "weakness") == 0) {
		if (lf_revenant_is_weakness_known(revenant))
			lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_REVENANT_HABIT,
			                                                      (gint)lf_revenant_get_weakness(revenant)));
	} else if (g_strcmp0(field, "signature") == 0) {
		g_autofree gchar *signature = NULL;

		signature = lf_revenant_make_signature(revenant);
		lf_script_return_string(return_value, signature);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.revenants.get: unknown field \"%s\"", field);
		return FALSE;
	}
	return TRUE;
}

/* =========================================================================
 * Deeds and returns
 * ========================================================================= */

/* lf.revenants.record(load_id[, deed]) -> the revenant's id ("slew" default) */
static gboolean
host_revenants_record(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;
	LfRevenant *revenant;
	LfEnemy *enemy;
	gint deed;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.record", n_args, 1, 2, error))
		return FALSE;
	revenants = require_ledger(user_data, "lf.revenants.record", error);
	if (revenants == NULL)
		return FALSE;
	enemy = require_enemy(user_data, "lf.revenants.record", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.revenants.record", LF_TYPE_REVENANT_DEED, args, n_args, 1,
	                             LF_REVENANT_DEED_SLEW, &deed, error))
		return FALSE;
	revenant = lf_revenants_record(revenants, enemy, (LfRevenantDeed)deed, error);
	if (revenant == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_revenant_get_id(revenant));
	return TRUE;
}

/* lf.revenants.stand(id[, distance]) -> the load id of its foe, standing
 * @distance metres (4) ahead of the player */
static gboolean
host_revenants_stand(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;
	LfRevenant *revenant;
	LfSession *session;
	LfPlayer *player;
	LfEnemy *enemy;
	gdouble distance;
	gfloat feet[3];
	gfloat yaw;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.stand", n_args, 1, 2, error))
		return FALSE;
	revenant = require_revenant(user_data, "lf.revenants.stand", args, 0, &revenants, error);
	if (revenant == NULL)
		return FALSE;
	distance = 4.0;
	if (n_args > 1 && !lf_script_require_number("lf.revenants.stand", args, 1, &distance, error))
		return FALSE;
	session = lf_revenants_get_session(revenants);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.revenants.stand: no player");
		return FALSE;
	}
	lf_entity_get_position(LF_ENTITY(player), feet);
	yaw = lf_entity_get_yaw(LF_ENTITY(player));
	feet[0] += sinf(yaw) * (gfloat)distance;
	feet[2] += cosf(yaw) * (gfloat)distance;
	enemy = lf_revenants_stand(revenants, lf_revenant_get_id(revenant), feet, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(enemy)));
	return TRUE;
}

/* lf.revenants.release(id) -> true: a standing revenant leaves and bides */
static gboolean
host_revenants_release(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;
	LfRevenant *revenant;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.release", n_args, 1, 1, error))
		return FALSE;
	revenant = require_revenant(user_data, "lf.revenants.release", args, 0, &revenants, error);
	if (revenant == NULL)
		return FALSE;
	if (!lf_revenants_release(revenants, lf_revenant_get_id(revenant), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.revenants.flee(load_id) -> true when the foe began to run */
static gboolean
host_revenants_flee(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;
	LfEnemy *enemy;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.flee", n_args, 1, 1, error))
		return FALSE;
	revenants = require_ledger(user_data, "lf.revenants.flee", error);
	if (revenants == NULL)
		return FALSE;
	enemy = require_enemy(user_data, "lf.revenants.flee", args, 0, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_revenants_flee(revenants, enemy));
	return TRUE;
}

/* lf.revenants.band(id) -> its followers alive in the active space */
static gboolean
host_revenants_band(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;
	LfRevenant *revenant;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.band", n_args, 1, 1, error))
		return FALSE;
	revenant = require_revenant(user_data, "lf.revenants.band", args, 0, &revenants, error);
	if (revenant == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_revenants_count_band(revenants, lf_revenant_get_id(revenant)));
	return TRUE;
}

/* lf.revenants.taunt(id) -> what it says as it returns */
static gboolean
host_revenants_taunt(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *line = NULL;
	g_autofree gchar *first = NULL;
	LfRevenants *revenants;
	LfRevenant *revenant;
	LfSession *session;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.taunt", n_args, 1, 1, error))
		return FALSE;
	revenant = require_revenant(user_data, "lf.revenants.taunt", args, 0, &revenants, error);
	if (revenant == NULL)
		return FALSE;
	session = lf_revenants_get_session(revenants);
	name = session != NULL && lf_session_get_player(session) != NULL
	       ? lf_entity_get_name(LF_ENTITY(lf_session_get_player(session))) : NULL;
	first = name != NULL ? g_strdup(name) : NULL;
	if (first != NULL && strchr(first, ' ') != NULL)
		*strchr(first, ' ') = '\0';
	line = lf_revenant_make_taunt(revenant, first);
	lf_script_return_string(return_value, line);
	return TRUE;
}

/* =========================================================================
 * The choice and the lair
 * ========================================================================= */

/* lf.revenants.kill(id) -> the trophy's name (the revenant must kneel) */
static gboolean
host_revenants_kill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) trophy = NULL;
	LfRevenants *revenants;
	LfRevenant *revenant;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.kill", n_args, 1, 1, error))
		return FALSE;
	revenant = require_revenant(user_data, "lf.revenants.kill", args, 0, &revenants, error);
	if (revenant == NULL)
		return FALSE;
	if (!lf_revenants_kill(revenants, lf_revenant_get_id(revenant), &trophy, error))
		return FALSE;
	if (trophy != NULL) {
		g_autofree gchar *name = lf_item_get_name(trophy);   /* (transfer full) */

		lf_script_return_string(return_value, name);
	}
	return TRUE;
}

/* lf.revenants.spare(id) -> "ally" or "nemesis" (the revenant must kneel) */
static gboolean
host_revenants_spare(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;
	LfRevenant *revenant;
	LfRevenantMercy mercy;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.spare", n_args, 1, 1, error))
		return FALSE;
	revenant = require_revenant(user_data, "lf.revenants.spare", args, 0, &revenants, error);
	if (revenant == NULL)
		return FALSE;
	if (!lf_revenants_spare(revenants, lf_revenant_get_id(revenant), &mercy, error))
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_REVENANT_MERCY, (gint)mercy));
	return TRUE;
}

/* lf.revenants.claim_lair(id, map_x, map_y, name) -> true */
static gboolean
host_revenants_claim_lair(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRevenants *revenants;
	LfRevenant *revenant;
	const gchar *name;
	gint64 x;
	gint64 y;

	(void)scripting;
	if (!lf_script_check_arity("lf.revenants.claim_lair", n_args, 4, 4, error))
		return FALSE;
	revenant = require_revenant(user_data, "lf.revenants.claim_lair", args, 0, &revenants, error);
	if (revenant == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &x) || !lf_script_value_get_int64(&args[2], &y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.revenants.claim_lair: the map pixel must be numbers");
		return FALSE;
	}
	name = lf_script_require_string("lf.revenants.claim_lair", args, 3, error);
	if (name == NULL)
		return FALSE;
	if (!lf_revenants_claim_lair(revenants, lf_revenant_get_id(revenant), (gint)x, (gint)y, name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_revenants_functions[] = {
	{ "lf_revenants_enabled", host_revenants_enabled },
	{ "lf_revenants_count", host_revenants_count },
	{ "lf_revenants_ids", host_revenants_ids },
	{ "lf_revenants_of", host_revenants_of },
	{ "lf_revenants_badge", host_revenants_badge },
	{ "lf_revenants_get", host_revenants_get },
	{ "lf_revenants_record", host_revenants_record },
	{ "lf_revenants_stand", host_revenants_stand },
	{ "lf_revenants_release", host_revenants_release },
	{ "lf_revenants_flee", host_revenants_flee },
	{ "lf_revenants_band", host_revenants_band },
	{ "lf_revenants_taunt", host_revenants_taunt },
	{ "lf_revenants_kill", host_revenants_kill },
	{ "lf_revenants_spare", host_revenants_spare },
	{ "lf_revenants_claim_lair", host_revenants_claim_lair },
	{ NULL, NULL }
};
