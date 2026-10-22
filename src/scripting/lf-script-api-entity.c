/*
 * lf-script-api-entity.c - lf.entity.*: the player entity and the enemies of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M3, U3.3), bound as the nested
 * table lf.entity and as the flat names lf_entity_*.  Entities are named
 * by their load id as a decimal string (64-bit ids do not fit script
 * numbers); "1" is the player.
 *
 *   count(), id(i)                      the active space's entities
 *   player()                            "1"
 *   name(id), kind(id), mobile_id(id)   identity (-1: not an enemy)
 *   health(id), max_health(id), is_dead(id)
 *   x(id), y(id), z(id)                 feet
 *   nearest([alive])                    nearest to the player, or nil
 *   damage(id, amount)                  lf_entity_damage(), source "script"
 *   kill(id)                            lf_entity_die()
 *   spawn(mobile_id, x, y, z)           lf_entity_manager_spawn_enemy()
 *   ai_state(id)                        LfEnemyAiState nick (nil for the player)
 *   sprite(id)                          "state,archive,frame,records" of an
 *                                       enemy's sprite (nil for the player)
 *   ai_target(id)                       the enemy's target id, or nil (M7
 *                                       contract, enemy AI lane)
 *   ai_set_target(id, target)           forces a target (nil: none)
 *   ai_path_length(id)                  walk-grid waypoints left
 *   ai_dormant(id)                      the enemy sleeps far from the player
 *   knockback(id, speed, dx, dy, dz)    pushes the enemy along a direction
 *   language(mobile_id)                 the LfSkill nick that pacifies it
 *                                       ("none")
 *   level(), attribute(name), skill(name)   the player
 *
 * Unknown ids fail with LF_ERROR_NOT_FOUND so a script error names them.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>

/* the session's entity manager (LF_ERROR_UNSUPPORTED without a session) */
static LfEntityManager *
require_entities(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	return lf_session_get_entities(session);
}

/* the player entity of the session */
static LfEntity *
require_player(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no player", name);
		return NULL;
	}
	return LF_ENTITY(player);
}

/*
 * require_entity:
 * Argument @index as a load id, resolved in the active space (the
 * player included).
 */
static LfEntity *
require_entity(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfEntityManager *entities;
	LfEntity *entity;
	guint64 load_id;

	entities = require_entities(user_data, name, error);
	if (entities == NULL)
		return NULL;
	if (!lf_script_require_load_id(name, args, index, &load_id, error))
		return NULL;
	entity = lf_entity_manager_find(entities, load_id);
	if (entity == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: no entity %" G_GUINT64_FORMAT " in the active space", name, load_id);
	return entity;
}

/* =========================================================================
 * The list
 * ========================================================================= */

static gboolean
host_entity_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntityManager *entities;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.entity.count", n_args, 0, 0, error))
		return FALSE;
	entities = require_entities(user_data, "lf.entity.count", error);
	if (entities == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_entity_manager_get_count(entities));
	return TRUE;
}

static gboolean
host_entity_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntityManager *entities;
	LfEntity *entity;
	gdouble index;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.id", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.entity.id", args, 0, &index, error))
		return FALSE;
	entities = require_entities(user_data, "lf.entity.id", error);
	if (entities == NULL)
		return FALSE;
	entity = (index >= 0.0 && index < 4294967295.0) ?
	         lf_entity_manager_get_entity(entities, (guint)index) : NULL;
	if (entity == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.entity.id: index %g is not below lf.entity.count()", index);
		return FALSE;
	}
	lf_script_return_load_id(return_value, lf_entity_get_load_id(entity));
	return TRUE;
}

static gboolean
host_entity_player(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.entity.player", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_load_id(return_value, LF_ENTITY_PLAYER_LOAD_ID);
	return TRUE;
}

/* =========================================================================
 * One entity
 * ========================================================================= */

static gboolean
host_entity_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *entity;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.name", n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, "lf.entity.name", args, 0, error);
	if (entity == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_entity_get_name(entity));
	return TRUE;
}

static gboolean
host_entity_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *entity;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.kind", n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, "lf.entity.kind", args, 0, error);
	if (entity == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(entity)));
	return TRUE;
}

static gboolean
host_entity_mobile_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *entity;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.mobile_id", n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, "lf.entity.mobile_id", args, 0, error);
	if (entity == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     LF_IS_ENEMY(entity) ? lf_enemy_get_mobile_id(LF_ENEMY(entity)) : -1);
	return TRUE;
}

/* shared body of health(), max_health() */
static gboolean
entity_vital(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	gboolean       maximum,
	GValue        *return_value,
	GError       **error
){
	LfEntity *entity;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, name, args, 0, error);
	if (entity == NULL)
		return FALSE;
	lf_script_return_int(return_value, maximum ? lf_entity_get_max_health(entity) :
	                                             lf_entity_get_health(entity));
	return TRUE;
}

static gboolean
host_entity_health(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return entity_vital(user_data, "lf.entity.health", n_args, args, FALSE, return_value, error);
}

static gboolean
host_entity_max_health(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return entity_vital(user_data, "lf.entity.max_health", n_args, args, TRUE, return_value, error);
}

static gboolean
host_entity_is_dead(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *entity;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.is_dead", n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, "lf.entity.is_dead", args, 0, error);
	if (entity == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_entity_is_dead(entity));
	return TRUE;
}

/* shared body of x(), y(), z() */
static gboolean
entity_axis(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          axis,
	GValue        *return_value,
	GError       **error
){
	LfEntity *entity;
	gfloat feet[3];

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, name, args, 0, error);
	if (entity == NULL)
		return FALSE;
	lf_entity_get_position(entity, feet);
	lf_script_return_double(return_value, (gdouble)feet[axis]);
	return TRUE;
}

static gboolean
host_entity_x(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return entity_axis(user_data, "lf.entity.x", n_args, args, 0, return_value, error);
}

static gboolean
host_entity_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return entity_axis(user_data, "lf.entity.y", n_args, args, 1, return_value, error);
}

static gboolean
host_entity_z(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return entity_axis(user_data, "lf.entity.z", n_args, args, 2, return_value, error);
}

/* nearest([alive]): the nearest entity to the player, nil when none */
static gboolean
host_entity_nearest(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntityManager *entities;
	LfEntity *player;
	LfEntity *nearest;
	gboolean alive;
	gfloat feet[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.nearest", n_args, 0, 1, error))
		return FALSE;
	entities = require_entities(user_data, "lf.entity.nearest", error);
	if (entities == NULL)
		return FALSE;
	player = require_player(user_data, "lf.entity.nearest", error);
	if (player == NULL)
		return FALSE;
	alive = n_args > 0 ? lf_script_value_is_truthy(&args[0]) : FALSE;
	lf_entity_get_position(player, feet);
	nearest = lf_entity_manager_find_nearest(entities, feet, G_MAXFLOAT, alive, NULL);
	if (nearest == NULL)
		lf_script_return_string(return_value, NULL);
	else
		lf_script_return_load_id(return_value, lf_entity_get_load_id(nearest));
	return TRUE;
}

/* =========================================================================
 * Changes
 * ========================================================================= */

/* damage(id, amount): the damage the entity took after hooks */
static gboolean
host_entity_damage(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *entity;
	gdouble amount;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.damage", n_args, 2, 2, error) ||
	    !lf_script_require_number("lf.entity.damage", args, 1, &amount, error))
		return FALSE;
	entity = require_entity(user_data, "lf.entity.damage", args, 0, error);
	if (entity == NULL)
		return FALSE;
	if (!isfinite(amount) || amount < 0.0 || amount > (gdouble)G_MAXINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.entity.damage: the amount must be 0 .. %d", G_MAXINT);
		return FALSE;
	}
	lf_script_return_int(return_value,
	                     lf_entity_damage(entity, (gint)amount, LF_DAMAGE_SOURCE_SCRIPT, NULL));
	return TRUE;
}

static gboolean
host_entity_kill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *entity;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.kill", n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, "lf.entity.kill", args, 0, error);
	if (entity == NULL)
		return FALSE;
	lf_entity_die(entity, NULL);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* spawn(mobile_id, x, y, z): the new enemy's id */
static gboolean
host_entity_spawn(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntityManager *entities;
	LfEnemy *enemy;
	gdouble mobile_id;
	gfloat feet[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.spawn", n_args, 4, 4, error) ||
	    !lf_script_require_number("lf.entity.spawn", args, 0, &mobile_id, error) ||
	    !lf_script_require_position("lf.entity.spawn", args, 1, feet, error))
		return FALSE;
	entities = require_entities(user_data, "lf.entity.spawn", error);
	if (entities == NULL)
		return FALSE;
	if (!isfinite(mobile_id) || mobile_id < 0.0 || mobile_id > 65535.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.entity.spawn: %g is no mobile id", mobile_id);
		return FALSE;
	}
	enemy = lf_entity_manager_spawn_enemy(entities, (gint)mobile_id, feet, error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(enemy)));
	return TRUE;
}

static gboolean
host_entity_ai_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *entity;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.ai_state", n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, "lf.entity.ai_state", args, 0, error);
	if (entity == NULL)
		return FALSE;
	if (!LF_IS_ENEMY(entity)) {
		lf_script_return_string(return_value, NULL);
		return TRUE;
	}
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_ENEMY_AI_STATE,
	                                        (gint)lf_enemy_ai_get_state(lf_enemy_get_ai(LF_ENEMY(entity)))));
	return TRUE;
}

/*
 * lf.entity.sprite(id) -> "state,archive,frame,records" or nil
 * An enemy's sprite: the LfMobileState nick playing (corpse: "corpse"),
 * the archive drawn (a pack's custom archive for a new enemy), the
 * animation frame and the archive's record count (0 before the records
 * are loaded); nil for the player.
 */
static gboolean
host_entity_sprite(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfMobileBillboard *billboard;
	LfEntity *entity;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.sprite", n_args, 1, 1, error))
		return FALSE;
	entity = require_entity(user_data, "lf.entity.sprite", args, 0, error);
	if (entity == NULL)
		return FALSE;
	if (!LF_IS_ENEMY(entity) || (billboard = lf_enemy_get_billboard(LF_ENEMY(entity))) == NULL)
		return TRUE;
	text = g_strdup_printf("%s,%d,%d,%u",
	                       lf_mobile_billboard_is_corpse(billboard) ? "corpse" :
	                       lf_enum_to_nick(LF_TYPE_MOBILE_STATE, (gint)lf_mobile_billboard_get_state(billboard)),
	                       lf_mobile_billboard_get_archive(billboard),
	                       lf_mobile_billboard_get_current_frame(billboard),
	                       lf_mobile_billboard_get_record_count(billboard));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* =========================================================================
 * Enemy AI (M7 contract, enemy AI lane request 8)
 * ========================================================================= */

/* argument @index as an enemy's AI */
static LfEnemyAi *
require_ai(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfEntity *entity;
	LfEnemyAi *ai;

	entity = require_entity(user_data, name, args, index, error);
	if (entity == NULL)
		return NULL;
	ai = LF_IS_ENEMY(entity) ? lf_enemy_get_ai(LF_ENEMY(entity)) : NULL;
	if (ai == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: entity %s is not an enemy", name,
		            lf_entity_get_name(entity) != NULL ? lf_entity_get_name(entity) : "?");
	return ai;
}

static gboolean
host_entity_ai_target(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemyAi *ai;
	LfEntity *target;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.ai_target", n_args, 1, 1, error))
		return FALSE;
	ai = require_ai(user_data, "lf.entity.ai_target", args, 0, error);
	if (ai == NULL)
		return FALSE;
	target = lf_enemy_ai_get_target(ai);
	if (target != NULL)
		lf_script_return_load_id(return_value, lf_entity_get_load_id(target));
	return TRUE;
}

static gboolean
host_entity_ai_set_target(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemyAi *ai;
	LfEntity *target;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.ai_set_target", n_args, 1, 2, error))
		return FALSE;
	ai = require_ai(user_data, "lf.entity.ai_set_target", args, 0, error);
	if (ai == NULL)
		return FALSE;
	target = NULL;
	if (n_args == 2 && G_IS_VALUE(&args[1])) {
		target = require_entity(user_data, "lf.entity.ai_set_target", args, 1, error);
		if (target == NULL)
			return FALSE;
	}
	lf_enemy_ai_set_target(ai, target);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_entity_ai_path_length(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemyAi *ai;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.ai_path_length", n_args, 1, 1, error))
		return FALSE;
	ai = require_ai(user_data, "lf.entity.ai_path_length", args, 0, error);
	if (ai == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_enemy_ai_get_path_length(ai));
	return TRUE;
}

static gboolean
host_entity_ai_dormant(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemyAi *ai;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.ai_dormant", n_args, 1, 1, error))
		return FALSE;
	ai = require_ai(user_data, "lf.entity.ai_dormant", args, 0, error);
	if (ai == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_enemy_ai_is_dormant(ai));
	return TRUE;
}

static gboolean
host_entity_knockback(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnemyAi *ai;
	gdouble speed;
	gfloat direction[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.knockback", n_args, 5, 5, error))
		return FALSE;
	ai = require_ai(user_data, "lf.entity.knockback", args, 0, error);
	if (ai == NULL ||
	    !lf_script_require_number("lf.entity.knockback", args, 1, &speed, error) ||
	    !lf_script_require_position("lf.entity.knockback", args, 2, direction, error))
		return FALSE;
	lf_enemy_ai_knockback(ai, (gfloat)speed, direction);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_entity_language(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const LfMobileEnemy *definition;
	LfSession *session;
	gint64 mobile_id;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.language", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &mobile_id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.entity.language: argument 1 (mobile id) must be a number");
		return FALSE;
	}
	/* the session's catalog knows a pack's own languages (foes.expansion) */
	session = LF_IS_SCRIPT_API(user_data)
	          ? lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.entity.language", NULL)
	          : NULL;
	definition = session != NULL && lf_session_get_enemies(session) != NULL
	             ? lf_enemy_catalog_lookup(lf_session_get_enemies(session), (gint)mobile_id) : NULL;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_SKILL, definition != NULL
	                                        ? (gint)lf_enemy_ai_get_definition_language(definition)
	                                        : (gint)lf_enemy_ai_get_language_skill((gint)mobile_id)));
	return TRUE;
}

/* =========================================================================
 * The player's statistics
 * ========================================================================= */

static gboolean
host_entity_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.entity.level", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.entity.level", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_level(player));
	return TRUE;
}

/* attribute(name): an LfAttribute nick ("strength") */
static gboolean
host_entity_attribute(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	const gchar *nick;
	gint attribute;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.attribute", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.entity.attribute", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ATTRIBUTE, nick, &attribute)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.entity.attribute: unknown attribute \"%s\"", nick);
		return FALSE;
	}
	player = require_player(user_data, "lf.entity.attribute", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_attribute(player, (LfAttribute)attribute));
	return TRUE;
}

/* skill(name): an LfSkill nick ("hand-to-hand") */
static gboolean
host_entity_skill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	const gchar *nick;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.entity.skill", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.entity.skill", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_SKILL, nick, &skill) || skill < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.entity.skill: unknown skill \"%s\"", nick);
		return FALSE;
	}
	player = require_player(user_data, "lf.entity.skill", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_skill(player, (LfSkill)skill));
	return TRUE;
}

const LfHostFunction lf_script_api_entity_functions[] = {
	{ "lf_entity_count", host_entity_count },
	{ "lf_entity_id", host_entity_id },
	{ "lf_entity_player", host_entity_player },
	{ "lf_entity_name", host_entity_name },
	{ "lf_entity_kind", host_entity_kind },
	{ "lf_entity_mobile_id", host_entity_mobile_id },
	{ "lf_entity_health", host_entity_health },
	{ "lf_entity_max_health", host_entity_max_health },
	{ "lf_entity_is_dead", host_entity_is_dead },
	{ "lf_entity_x", host_entity_x },
	{ "lf_entity_y", host_entity_y },
	{ "lf_entity_z", host_entity_z },
	{ "lf_entity_nearest", host_entity_nearest },
	{ "lf_entity_damage", host_entity_damage },
	{ "lf_entity_kill", host_entity_kill },
	{ "lf_entity_spawn", host_entity_spawn },
	{ "lf_entity_ai_state", host_entity_ai_state },
	{ "lf_entity_sprite", host_entity_sprite },
	/* M7 contract: enemy AI lane */
	{ "lf_entity_ai_target", host_entity_ai_target },
	{ "lf_entity_ai_set_target", host_entity_ai_set_target },
	{ "lf_entity_ai_path_length", host_entity_ai_path_length },
	{ "lf_entity_ai_dormant", host_entity_ai_dormant },
	{ "lf_entity_knockback", host_entity_knockback },
	{ "lf_entity_language", host_entity_language },
	{ "lf_entity_level", host_entity_level },
	{ "lf_entity_attribute", host_entity_attribute },
	{ "lf_entity_skill", host_entity_skill },
	{ NULL, NULL }
};
