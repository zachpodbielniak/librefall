/*
 * lf-script-api-watch.c - lf.watch.*: the town watch fighting monsters in town
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M12, U12.4): thin wrappers
 * over LfTownWatch (docs/crime/town-watch.org).  Load ids are the
 * decimal strings lf.entity.* returns.
 *
 *   enabled() -> bool          ai.town-watch is on
 *   defenders() -> int         living defenders of the active space
 *   fallen() -> int            the town's fallen guards not back yet
 *   available() -> int         guards the town can still send
 *   helped() -> int            monsters the player helped kill in town
 *   calls() -> int             calls answered this session
 *   is_threat(load_id) -> bool a hostile monster the watch answers
 *   call([load_id]) -> int     guards sent at once at the monster (the
 *                              nearest threat to the player without
 *                              one); an error when the watch is off or
 *                              there is no threat
 *   dismiss() -> true          the defenders walk away
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "entity/lf-entity-private.h"

/* the session's watch (after an arity check), or an error */
static LfTownWatch *
require_watch(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfTownWatch *watch;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	watch = lf_town_watch_get_for_session(session);
	if (watch == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no town watch", name);
	if (out_session != NULL)
		*out_session = session;
	return watch;
}

/* the entity of the load id argument at @index, or an error */
static LfEntity *
require_entity(
	LfSession     *session,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfEntityManager *entities;
	LfEntity *entity;
	guint64 load_id;

	if (!lf_script_require_load_id(name, args, index, &load_id, error))
		return NULL;
	entities = lf_session_get_entities(session);
	entity = entities != NULL ? lf_entity_manager_find(entities, load_id) : NULL;
	if (entity == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no entity %" G_GUINT64_FORMAT,
		            name, load_id);
	return entity;
}

static gboolean
host_watch_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTownWatch *watch;

	(void)scripting;
	(void)args;
	watch = require_watch(user_data, "lf.watch.enabled", n_args, 0, 0, NULL, error);
	if (watch == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_town_watch_is_enabled(watch));
	return TRUE;
}

/* the counters: one getter each */
typedef guint (*WatchCount)(LfTownWatch *watch);

static gboolean
return_count(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	WatchCount    count,
	GValue       *return_value,
	GError      **error
){
	LfTownWatch *watch;

	watch = require_watch(user_data, name, n_args, 0, 0, NULL, error);
	if (watch == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)count(watch));
	return TRUE;
}

static gboolean
host_watch_defenders(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_count(user_data, "lf.watch.defenders", n_args, lf_town_watch_get_defender_count,
	                    return_value, error);
}

static gboolean
host_watch_fallen(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_count(user_data, "lf.watch.fallen", n_args, lf_town_watch_get_fallen_count,
	                    return_value, error);
}

static gboolean
host_watch_available(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_count(user_data, "lf.watch.available", n_args, lf_town_watch_get_available,
	                    return_value, error);
}

static gboolean
host_watch_helped(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_count(user_data, "lf.watch.helped", n_args, lf_town_watch_get_helped_count,
	                    return_value, error);
}

static gboolean
host_watch_calls(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_count(user_data, "lf.watch.calls", n_args, lf_town_watch_get_call_count,
	                    return_value, error);
}

static gboolean
host_watch_is_threat(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTownWatch *watch;
	LfSession *session;
	LfEntity *entity;

	(void)scripting;
	watch = require_watch(user_data, "lf.watch.is_threat", n_args, 1, 1, &session, error);
	if (watch == NULL)
		return FALSE;
	entity = require_entity(session, "lf.watch.is_threat", args, 0, error);
	if (entity == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_town_watch_is_threat(watch, entity));
	return TRUE;
}

/* the nearest threat to the player, NULL without */
static LfEntity *
nearest_threat(
	LfTownWatch *watch,
	LfSession   *session
){
	LfEntityManager *entities;
	LfEntity *best;
	gfloat feet[3];
	gfloat best_d;
	guint i;

	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return NULL;
	lf_session_get_player_position(session, feet);
	best = NULL;
	best_d = G_MAXFLOAT;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *e;
		gfloat at[3];
		gfloat d;

		e = lf_entity_manager_get_entity(entities, i);
		if (!lf_town_watch_is_threat(watch, e))
			continue;
		lf_entity_get_position(e, at);
		d = lf_entity_distance(feet, at);
		if (d < best_d) {
			best_d = d;
			best = e;
		}
	}
	return best;
}

static gboolean
host_watch_call(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTownWatch *watch;
	LfSession *session;
	LfEntity *monster;
	GError *local;
	guint came;

	(void)scripting;
	watch = require_watch(user_data, "lf.watch.call", n_args, 0, 1, &session, error);
	if (watch == NULL)
		return FALSE;
	if (n_args > 0) {
		monster = require_entity(session, "lf.watch.call", args, 0, error);
		if (monster == NULL)
			return FALSE;
	} else {
		monster = nearest_threat(watch, session);
		if (monster == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "lf.watch.call: no monster threatens the town");
			return FALSE;
		}
	}
	local = NULL;
	came = lf_town_watch_call(watch, monster, &local);
	if (local != NULL) {
		g_propagate_error(error, local);
		return FALSE;
	}
	lf_script_return_int(return_value, (gint64)came);
	return TRUE;
}

static gboolean
host_watch_dismiss(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTownWatch *watch;

	(void)scripting;
	(void)args;
	watch = require_watch(user_data, "lf.watch.dismiss", n_args, 0, 0, NULL, error);
	if (watch == NULL)
		return FALSE;
	lf_town_watch_dismiss(watch);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_watch_functions[] = {
	{ "lf_watch_enabled", host_watch_enabled },
	{ "lf_watch_defenders", host_watch_defenders },
	{ "lf_watch_fallen", host_watch_fallen },
	{ "lf_watch_available", host_watch_available },
	{ "lf_watch_helped", host_watch_helped },
	{ "lf_watch_calls", host_watch_calls },
	{ "lf_watch_is_threat", host_watch_is_threat },
	{ "lf_watch_call", host_watch_call },
	{ "lf_watch_dismiss", host_watch_dismiss },
	{ NULL, NULL }
};
