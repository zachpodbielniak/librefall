/*
 * lf-script-api-models.c - lf.models.*: replacement and added 3D models
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M9, U9.3), bound as the nested
 * table lf.models and as the flat names lf_models_*.  It drives the
 * session's LfModelRegistry (docs/mods/models.org):
 *
 *   replace(model_id, path)          a .glb / .gltf replaces ARCH3D model
 *                                    model_id from the next scene built
 *                                    (nil path: back to the files of the
 *                                    overlays); true on success
 *   replace_flat(archive, record, path)
 *                                    the same for a billboard (flats added
 *                                    afterwards, e.g. lf.spawn_flat)
 *   register(name, path)             names an added model
 *   place(name, x, y, z [, yaw])     places an added model in the active
 *                                    scene (engine space, yaw in degrees
 *                                    about +Y); its index there
 *   count()                          models drawn on their own in the
 *                                    active scene (added and flat models)
 *   loaded()                         model files loaded since the cache
 *                                    was last cleared
 *   is_replaced(model_id)            whether the model the builders get
 *                                    for model_id is a replacement
 *   object_model(id)                 the ARCH3D model id of a scene object
 *                                    (a door, a mover; load id), 0 for none
 *
 * Paths are file names as the script sees them (relative to the working
 * directory).  Registration clears the model cache, so the next scene
 * built (a transition, lf.world.teleport) takes the change.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>

/* the session's assets (LF_ERROR_UNSUPPORTED without a session) */
static LfAssets *
require_assets(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	return lf_session_get_assets(session);
}

/* an optional string argument: NULL for nil, an error for other types */
static gboolean
optional_path(
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	const gchar  **out,
	GError       **error
){
	*out = NULL;
	if (n_args <= index || !G_IS_VALUE(&args[index]))
		return TRUE;
	*out = lf_script_value_get_string(&args[index]);
	if (*out == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: the path must be a string or nil",
		            name);
		return FALSE;
	}
	return TRUE;
}

static gboolean
require_model_id(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint32       *out,
	GError       **error
){
	gint64 id;

	if (!lf_script_value_get_int64(&args[index], &id) || id < 0 || id > G_MAXUINT32) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: the model id must be an integer",
		            name);
		return FALSE;
	}
	*out = (guint32)id;
	return TRUE;
}

static gboolean
host_models_replace(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAssets *assets;
	const gchar *path;
	guint32 model_id;

	(void)scripting;
	if (!lf_script_check_arity("lf.models.replace", n_args, 1, 2, error) ||
	    !require_model_id("lf.models.replace", args, 0, &model_id, error) ||
	    !optional_path("lf.models.replace", args, n_args, 1, &path, error))
		return FALSE;
	assets = require_assets(user_data, "lf.models.replace", error);
	if (assets == NULL)
		return FALSE;

	if (!lf_model_registry_set_replacement(lf_assets_get_model_registry(assets), model_id, path,
	                                       error))
		return FALSE;
	lf_assets_clear_models(assets);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_models_replace_flat(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAssets *assets;
	const gchar *path;
	gint64 archive;
	gint64 record;

	(void)scripting;
	if (!lf_script_check_arity("lf.models.replace_flat", n_args, 2, 3, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &archive) || archive < 0 || archive > 511 ||
	    !lf_script_value_get_int64(&args[1], &record) || record < 0 || record > 255) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.models.replace_flat: archive (0..511) and record (0..255) must be integers");
		return FALSE;
	}
	if (!optional_path("lf.models.replace_flat", args, n_args, 2, &path, error))
		return FALSE;
	assets = require_assets(user_data, "lf.models.replace_flat", error);
	if (assets == NULL)
		return FALSE;

	if (!lf_model_registry_set_flat(lf_assets_get_model_registry(assets), (guint)archive,
	                                (guint)record, path, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_models_register(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAssets *assets;
	const gchar *name;
	const gchar *path;

	(void)scripting;
	if (!lf_script_check_arity("lf.models.register", n_args, 2, 2, error))
		return FALSE;
	name = lf_script_require_string("lf.models.register", args, 0, error);
	if (name == NULL)
		return FALSE;
	path = lf_script_require_string("lf.models.register", args, 1, error);
	if (path == NULL)
		return FALSE;
	assets = require_assets(user_data, "lf.models.register", error);
	if (assets == NULL)
		return FALSE;

	if (!lf_model_registry_register(lf_assets_get_model_registry(assets), name, path, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_models_place(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;
	LfTransform engine;
	const gchar *name;
	gfloat position[3];
	gdouble yaw;
	gint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.models.place", n_args, 4, 5, error))
		return FALSE;
	name = lf_script_require_string("lf.models.place", args, 0, error);
	if (name == NULL || !lf_script_require_position("lf.models.place", args, 1, position, error))
		return FALSE;
	yaw = 0.0;
	if (n_args > 4 && G_IS_VALUE(&args[4]) &&
	    !lf_script_require_number("lf.models.place", args, 4, &yaw, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.models.place", error);
	if (game == NULL)
		return FALSE;

	/* yaw about +Y, then the position (column-major) */
	lf_transform_identity(&engine);
	engine.m[0] = (gfloat)cos(yaw * G_PI / 180.0);
	engine.m[2] = (gfloat)-sin(yaw * G_PI / 180.0);
	engine.m[8] = (gfloat)sin(yaw * G_PI / 180.0);
	engine.m[10] = (gfloat)cos(yaw * G_PI / 180.0);
	engine.m[12] = position[0];
	engine.m[13] = position[1];
	engine.m[14] = position[2];
	index = lf_scene_add_named_model(lf_game_get_scene(game), name, &engine, TRUE, error);
	if (index < 0)
		return FALSE;
	lf_script_return_int(return_value, index);
	return TRUE;
}

static gboolean
host_models_count(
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
	if (!lf_script_check_arity("lf.models.count", n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.models.count", error);
	if (game == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_scene_get_model_count(lf_game_get_scene(game)));
	return TRUE;
}

static gboolean
host_models_loaded(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAssets *assets;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.models.loaded", n_args, 0, 0, error))
		return FALSE;
	assets = require_assets(user_data, "lf.models.loaded", error);
	if (assets == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_model_registry_get_replaced_count(lf_assets_get_model_registry(assets)));
	return TRUE;
}

static gboolean
host_models_is_replaced(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAssets *assets;
	LfMesh *mesh;
	guint32 model_id;

	(void)scripting;
	if (!lf_script_check_arity("lf.models.is_replaced", n_args, 1, 1, error) ||
	    !require_model_id("lf.models.is_replaced", args, 0, &model_id, error))
		return FALSE;
	assets = require_assets(user_data, "lf.models.is_replaced", error);
	if (assets == NULL)
		return FALSE;
	mesh = lf_assets_get_mesh(assets, model_id, error);
	if (mesh == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_mesh_is_replacement(mesh));
	return TRUE;
}

static gboolean
host_models_object_model(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptObjectRef ref;
	LfWorld *world;
	guint64 load_id;

	(void)scripting;
	if (!lf_script_check_arity("lf.models.object_model", n_args, 1, 1, error) ||
	    !lf_script_require_load_id("lf.models.object_model", args, 0, &load_id, error))
		return FALSE;
	world = lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.models.object_model", error);
	if (world == NULL)
		return FALSE;
	if (!lf_script_world_find_object(world, load_id, &ref)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.models.object_model: no object %" G_GUINT64_FORMAT " in the active space",
		            load_id);
		return FALSE;
	}
	lf_script_return_int(return_value, lf_scene_object_get_model_id(ref.object));
	return TRUE;
}

const LfHostFunction lf_script_api_models_functions[] = {
	{ "lf_models_replace", host_models_replace },
	{ "lf_models_replace_flat", host_models_replace_flat },
	{ "lf_models_register", host_models_register },
	{ "lf_models_place", host_models_place },
	{ "lf_models_count", host_models_count },
	{ "lf_models_loaded", host_models_loaded },
	{ "lf_models_is_replaced", host_models_is_replaced },
	{ "lf_models_object_model", host_models_object_model },
	{ NULL, NULL }
};
