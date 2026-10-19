/*
 * lf-script-api-worlddata.c - lf.worlddata.*: world-data overrides from scripts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M9 unit U9.5), bound as the
 * nested table lf.worlddata and the flat names lf_worlddata_*.  A mod
 * registers overrides the way its WorldData files do, under its own id
 * and ranked with its files by load order (docs/mods/world-data.org):
 *
 *   add(file_name, text) -> true      registers text in Daggerfall Unity's
 *                                     JSON (or YAML, by the name's
 *                                     extension) under its DFU file name;
 *                                     raises on a bad name or bad text
 *                                     (nothing is registered then)
 *   add_file(path) -> true            the same for a file on disk
 *   remove(kind, key) -> count        drops this mod's override of key
 *   list(kind) -> "a,b,c"             the keys with an active override
 *   count(kind) -> n
 *   owner(kind, key) -> id|nil        whose override wins
 *   select_variant(file, variant) -> bool   makes the variant files of the
 *                                     place the data it serves ("" for the
 *                                     plain data); saved with the game (G7)
 *   variant(file) -> string|nil       the variant chosen for the place
 *   dump_block(name[, format]) -> text        the block the game serves
 *   dump_location(region, index[, format]) -> text
 *   dump_building(block, record[, format]) -> text
 *   location_index(region, name) -> index|-1  DFU GetNewDFLocationIndex
 *
 * kind is "block", "location", "new-location" or "building"; keys are
 * "NAME.RMB", "R:I", "R:NAME" and "NAME.RMB:RECORD"; format is "json"
 * (default) or "yaml".  The dump functions need a running game (they
 * read the session's archives through the overrides); the others work
 * from a mod's top level, before the world exists.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#define WD_HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

#define WORLD_DATA_KEY "lf-script-api-world-data"

void
lf_script_api_set_world_data(
	LfScriptApi *self,
	LfWorldData *world_data
){
	g_return_if_fail(LF_IS_SCRIPT_API(self));
	g_return_if_fail(world_data == NULL || LF_IS_WORLD_DATA(world_data));

	g_object_set_data_full(G_OBJECT(self), WORLD_DATA_KEY,
	                       world_data != NULL ? g_object_ref(world_data) : NULL,
	                       g_object_unref);
}

/*
 * require_world_data:
 * The registry the mod host handed over, else the running session's;
 * LF_ERROR_UNSUPPORTED when neither exists or world data is off.
 */
static LfWorldData *
require_world_data(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfScriptApi *self;
	LfWorldData *world_data;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	self = LF_SCRIPT_API(user_data);
	world_data = (LfWorldData *)g_object_get_data(G_OBJECT(self), WORLD_DATA_KEY);
	if (world_data == NULL && self->session != NULL && lf_session_get_world(self->session) != NULL)
		world_data = lf_maps_file_get_world_data(lf_world_get_maps(lf_session_get_world(self->session)));
	if (world_data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: no world data (not loaded by the mod host, or mods.world-data is off)", name);
		return NULL;
	}
	return world_data;
}

/* argument @index as a kind nick */
static gboolean
kind_arg(
	const gchar      *name,
	const GValue     *args,
	guint             index,
	LfWorldDataKind  *out,
	GError          **error
){
	const gchar *nick;
	gint value;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_WORLD_DATA_KIND, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: unknown kind \"%s\" (block, location, new-location, building)", name, nick);
		return FALSE;
	}
	*out = (LfWorldDataKind)value;
	return TRUE;
}

/* optional argument @index as a format nick, JSON when absent */
static gboolean
format_arg(
	const gchar        *name,
	const GValue       *args,
	guint               n_args,
	guint               index,
	LfWorldDataFormat  *out,
	GError            **error
){
	const gchar *nick;
	gint value;

	*out = LF_WORLD_DATA_FORMAT_JSON;
	nick = index < n_args ? lf_script_value_get_string(&args[index]) : NULL;
	if (nick == NULL)
		return TRUE;
	if (!lf_enum_from_nick(LF_TYPE_WORLD_DATA_FORMAT, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: unknown format \"%s\" (json, yaml)", name, nick);
		return FALSE;
	}
	*out = (LfWorldDataFormat)value;
	return TRUE;
}

/* a whole non-negative integer argument */
static gboolean
uint_arg(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gint64 value;

	if (!lf_script_value_get_int64(&args[index], &value) || value < 0 || value > G_MAXINT32) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: argument %u must be a whole number >= 0", name, index + 1);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

WD_HOST(host_worlddata_add)
{
	LfWorldData *world_data;
	const gchar *file_name;
	const gchar *text;

	(void)scripting;
	world_data = require_world_data(user_data, "lf.worlddata.add", n_args, 2, 2, error);
	if (world_data == NULL)
		return FALSE;
	file_name = lf_script_require_string("lf.worlddata.add", args, 0, error);
	text = file_name != NULL ? lf_script_require_string("lf.worlddata.add", args, 1, error) : NULL;
	if (text == NULL)
		return FALSE;
	if (!lf_world_data_add_text(world_data, file_name, text, -1,
	                            lf_script_api_get_owner(LF_SCRIPT_API(user_data)),
	                            LF_WORLD_DATA_PRIORITY_OWNER, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

WD_HOST(host_worlddata_add_file)
{
	LfWorldData *world_data;
	const gchar *path;

	(void)scripting;
	world_data = require_world_data(user_data, "lf.worlddata.add_file", n_args, 1, 1, error);
	if (world_data == NULL)
		return FALSE;
	path = lf_script_require_string("lf.worlddata.add_file", args, 0, error);
	if (path == NULL)
		return FALSE;
	if (!lf_world_data_add_file(world_data, path, lf_script_api_get_owner(LF_SCRIPT_API(user_data)),
	                            LF_WORLD_DATA_PRIORITY_OWNER, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

WD_HOST(host_worlddata_remove)
{
	LfWorldData *world_data;
	LfWorldDataKind kind;
	const gchar *key;

	(void)scripting;
	world_data = require_world_data(user_data, "lf.worlddata.remove", n_args, 2, 2, error);
	if (world_data == NULL || !kind_arg("lf.worlddata.remove", args, 0, &kind, error))
		return FALSE;
	key = lf_script_require_string("lf.worlddata.remove", args, 1, error);
	if (key == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_world_data_remove(world_data, kind, key,
	                                          lf_script_api_get_owner(LF_SCRIPT_API(user_data))));
	return TRUE;
}

WD_HOST(host_worlddata_list)
{
	g_auto(GStrv) keys = NULL;
	g_autofree gchar *joined = NULL;
	LfWorldData *world_data;
	LfWorldDataKind kind;

	(void)scripting;
	world_data = require_world_data(user_data, "lf.worlddata.list", n_args, 1, 1, error);
	if (world_data == NULL || !kind_arg("lf.worlddata.list", args, 0, &kind, error))
		return FALSE;
	keys = lf_world_data_list(world_data, kind);
	joined = g_strjoinv(",", keys);
	lf_script_return_string(return_value, joined);
	return TRUE;
}

WD_HOST(host_worlddata_count)
{
	LfWorldData *world_data;
	LfWorldDataKind kind;

	(void)scripting;
	world_data = require_world_data(user_data, "lf.worlddata.count", n_args, 1, 1, error);
	if (world_data == NULL || !kind_arg("lf.worlddata.count", args, 0, &kind, error))
		return FALSE;
	lf_script_return_int(return_value, lf_world_data_get_count(world_data, kind));
	return TRUE;
}

/* lf.worlddata.select_variant(file_name, variant) -> bool: the quest world update's half (G7) */
WD_HOST(host_worlddata_select_variant)
{
	LfWorldData *world_data;
	const gchar *file;
	const gchar *variant;

	(void)scripting;
	world_data = require_world_data(user_data, "lf.worlddata.select_variant", n_args, 2, 2, error);
	if (world_data == NULL)
		return FALSE;
	file = lf_script_require_string("lf.worlddata.select_variant", args, 0, error);
	variant = file != NULL ? lf_script_require_string("lf.worlddata.select_variant", args, 1, error) : NULL;
	if (file == NULL || variant == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_world_data_select_variant(world_data, file, variant));
	return TRUE;
}

/* lf.worlddata.variant(file_name) -> the chosen variant, "" for none, nil for a name that is no place */
WD_HOST(host_worlddata_variant)
{
	g_autofree gchar *variant = NULL;
	LfWorldData *world_data;
	const gchar *file;

	(void)scripting;
	world_data = require_world_data(user_data, "lf.worlddata.variant", n_args, 1, 1, error);
	if (world_data == NULL)
		return FALSE;
	file = lf_script_require_string("lf.worlddata.variant", args, 0, error);
	if (file == NULL)
		return FALSE;
	variant = lf_world_data_get_variant(world_data, file);
	if (variant != NULL)
		lf_script_return_string(return_value, variant);
	return TRUE;
}

WD_HOST(host_worlddata_owner)
{
	g_autofree gchar *owner = NULL;
	LfWorldData *world_data;
	LfWorldDataKind kind;
	const gchar *key;

	(void)scripting;
	world_data = require_world_data(user_data, "lf.worlddata.owner", n_args, 2, 2, error);
	if (world_data == NULL || !kind_arg("lf.worlddata.owner", args, 0, &kind, error))
		return FALSE;
	key = lf_script_require_string("lf.worlddata.owner", args, 1, error);
	if (key == NULL)
		return FALSE;
	owner = lf_world_data_get_owner(world_data, kind, key);
	lf_script_return_string(return_value, owner);
	return TRUE;
}

/* the session's world, for the dump functions */
static LfWorld *
require_archives(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	return lf_script_api_require_world(LF_SCRIPT_API(user_data), name, error);
}

WD_HOST(host_worlddata_dump_block)
{
	g_autofree gchar *text = NULL;
	LfWorldDataFormat format;
	LfBlocksFile *blocks;
	const gchar *name;
	LfWorld *world;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.worlddata.dump_block", n_args, 1, 2, error))
		return FALSE;
	world = require_archives(user_data, "lf.worlddata.dump_block", error);
	if (world == NULL)
		return FALSE;
	name = lf_script_require_string("lf.worlddata.dump_block", args, 0, error);
	if (name == NULL || !format_arg("lf.worlddata.dump_block", args, n_args, 1, &format, error))
		return FALSE;

	blocks = lf_world_get_blocks(world);
	if (!lf_blocks_file_find_block(blocks, name, &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.worlddata.dump_block: no block %s", name);
		return FALSE;
	}
	if (lf_blocks_file_get_block_type(blocks, index) == LF_BLOCK_TYPE_RDB) {
		g_autoptr(LfRdbBlock) rdb = NULL;

		rdb = lf_blocks_file_get_rdb(blocks, index, error);
		text = rdb != NULL ? lf_world_data_dump_rdb(rdb, (gint)index, format, error) : NULL;
	} else {
		g_autoptr(LfRmbBlock) rmb = NULL;

		rmb = lf_blocks_file_get_rmb(blocks, index, error);
		text = rmb != NULL ? lf_world_data_dump_rmb(rmb, (gint)index, format, error) : NULL;
	}
	if (text == NULL)
		return FALSE;
	lf_script_return_string(return_value, text);
	return TRUE;
}

WD_HOST(host_worlddata_dump_location)
{
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *text = NULL;
	LfWorldDataFormat format;
	LfWorld *world;
	guint region;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.worlddata.dump_location", n_args, 2, 3, error))
		return FALSE;
	world = require_archives(user_data, "lf.worlddata.dump_location", error);
	if (world == NULL || !uint_arg("lf.worlddata.dump_location", args, 0, &region, error) ||
	    !uint_arg("lf.worlddata.dump_location", args, 1, &index, error) ||
	    !format_arg("lf.worlddata.dump_location", args, n_args, 2, &format, error))
		return FALSE;
	location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, error);
	if (location == NULL)
		return FALSE;
	text = lf_world_data_dump_location(location, format, error);
	if (text == NULL)
		return FALSE;
	lf_script_return_string(return_value, text);
	return TRUE;
}

WD_HOST(host_worlddata_dump_building)
{
	g_autoptr(LfRmbBlock) block = NULL;
	g_autofree gchar *text = NULL;
	LfWorldDataFormat format;
	LfBlocksFile *blocks;
	const gchar *name;
	LfWorld *world;
	guint record;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.worlddata.dump_building", n_args, 2, 3, error))
		return FALSE;
	world = require_archives(user_data, "lf.worlddata.dump_building", error);
	if (world == NULL)
		return FALSE;
	name = lf_script_require_string("lf.worlddata.dump_building", args, 0, error);
	if (name == NULL || !uint_arg("lf.worlddata.dump_building", args, 1, &record, error) ||
	    !format_arg("lf.worlddata.dump_building", args, n_args, 2, &format, error))
		return FALSE;
	blocks = lf_world_get_blocks(world);
	if (!lf_blocks_file_find_block(blocks, name, &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.worlddata.dump_building: no block %s", name);
		return FALSE;
	}
	block = lf_blocks_file_get_rmb(blocks, index, error);
	text = block != NULL ? lf_world_data_dump_building(block, record, format, error) : NULL;
	if (text == NULL)
		return FALSE;
	lf_script_return_string(return_value, text);
	return TRUE;
}

WD_HOST(host_worlddata_location_index)
{
	g_autoptr(LfRegion) region = NULL;
	LfWorld *world;
	const gchar *name;
	guint region_index;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.worlddata.location_index", n_args, 2, 2, error))
		return FALSE;
	world = require_archives(user_data, "lf.worlddata.location_index", error);
	if (world == NULL || !uint_arg("lf.worlddata.location_index", args, 0, &region_index, error))
		return FALSE;
	name = lf_script_require_string("lf.worlddata.location_index", args, 1, error);
	if (name == NULL)
		return FALSE;
	region = lf_maps_file_get_region(lf_world_get_maps(world), region_index, error);
	if (region == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_region_find_location(region, name, &index) ? (gint64)index : -1);
	return TRUE;
}

const LfHostFunction lf_script_api_worlddata_functions[] = {
	{ "lf_worlddata_add", host_worlddata_add },
	{ "lf_worlddata_add_file", host_worlddata_add_file },
	{ "lf_worlddata_remove", host_worlddata_remove },
	{ "lf_worlddata_list", host_worlddata_list },
	{ "lf_worlddata_count", host_worlddata_count },
	{ "lf_worlddata_owner", host_worlddata_owner },
	{ "lf_worlddata_select_variant", host_worlddata_select_variant },
	{ "lf_worlddata_variant", host_worlddata_variant },
	{ "lf_worlddata_dump_block", host_worlddata_dump_block },
	{ "lf_worlddata_dump_location", host_worlddata_dump_location },
	{ "lf_worlddata_dump_building", host_worlddata_dump_building },
	{ "lf_worlddata_location_index", host_worlddata_location_index },
	{ NULL, NULL }
};
