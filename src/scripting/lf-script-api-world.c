/*
 * lf-script-api-world.c - lf.world.*: spaces, transitions, scene objects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M2, U2.8), bound as the nested
 * table lf.world and as the flat names lf_world_*.  Everything acts on
 * the LfWorld of the session the API learnt from world-ready:
 *
 *   space(), map_x(), map_y(), location(), region()     where the player is
 *   hour(), advance_to_hour(hour)                       the world clock
 *   object_count([kind]), object_id(index[, kind])      the active space's
 *   nearest([kind]), object_x/_y/_z(id), object_kind(id) scene objects
 *   object_building(id), building_door(index), find_door(bx, by, record)
 *   object_action(id)                                   "kind,magnitude,next" of the
 *                                                       object's RDB action (M7)
 *   object_trigger(id)                                  its classic trigger flags (M7)
 *   activate(id)                                        activate as if in reach
 *   enter_dungeon(name[, region]), enter_building(bx, by, record), exit(),
 *   teleport(map_x, map_y[, arrival]), teleport_to(name[, region[, arrival]])
 *   water_surface(x, z)                                 engine Y of the water
 *                                                       over x, z, or nil (M7
 *                                                       contract, movement lane)
 *   nearest_flat(archive)                               "x,y,z,record,frame,frames"
 *                                                       of the nearest billboard of
 *                                                       a TEXTURE archive, or nil
 *
 * Load ids cross the bridge as decimal strings.  Object indices are
 * zero-based in every language.  A transition a script starts also puts
 * the player at the world's arrival point (idempotent when the session
 * already did), so the next tick starts where the transition says.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* =========================================================================
 * Scene object helpers shared with lf-script-api-player.c
 * ========================================================================= */

/* appends the objects of @scene (of @kind, -1 for all) with @origin */
static void
collect_scene(
	GArray       *refs,
	LfScene      *scene,
	const gfloat *origin,
	gint          kind
){
	guint count;
	guint i;

	count = lf_scene_get_object_count(scene);
	for (i = 0; i < count; i++) {
		LfScriptObjectRef ref;

		ref.object = lf_scene_get_object(scene, i);
		if (ref.object == NULL ||
		    (kind >= 0 && (gint)lf_scene_object_get_kind(ref.object) != kind))
			continue;
		memcpy(ref.origin, origin, sizeof(ref.origin));
		g_array_append_val(refs, ref);
	}
}

/*
 * lf_script_world_collect_objects:
 * Inside, the one scene of the dungeon or interior (engine positions,
 * origin zero).  Outside, the overworld's pixel scenes are relative to
 * their anchor, so each carries the origin
 * lf_overworld_get_pixel_scene_origin() reports; only the 3x3 pixels
 * around the player are searched (what the player can walk to).
 */
GArray *
lf_script_world_collect_objects(
	LfWorld *world,
	gint     kind
){
	GArray *refs;
	LfScene *scene;
	LfOverworld *overworld;
	gfloat origin[3];
	gint map_x;
	gint map_y;
	gint dx;
	gint dy;

	refs = g_array_new(FALSE, FALSE, sizeof(LfScriptObjectRef));
	memset(origin, 0, sizeof(origin));

	/* --- dungeon or interior: one scene in engine space --- */
	scene = lf_world_get_scene(world);
	if (scene != NULL) {
		collect_scene(refs, scene, origin, kind);
		return refs;
	}

	/* --- exterior: the loaded pixel scenes around the player --- */
	overworld = lf_world_get_overworld(world);
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR || overworld == NULL ||
	    !lf_world_get_map_pixel(world, &map_x, &map_y))
		return refs;
	for (dy = -1; dy <= 1; dy++) {
		for (dx = -1; dx <= 1; dx++) {
			scene = lf_overworld_get_pixel_scene(overworld, map_x + dx, map_y + dy);
			if (scene == NULL ||
			    !lf_overworld_get_pixel_scene_origin(overworld, map_x + dx, map_y + dy, origin))
				continue;
			collect_scene(refs, scene, origin, kind);
		}
	}
	return refs;
}

gboolean
lf_script_world_find_object(
	LfWorld           *world,
	guint64            load_id,
	LfScriptObjectRef *out
){
	g_autoptr(GArray) refs = NULL;
	LfSceneObject *object;
	guint i;

	refs = lf_script_world_collect_objects(world, -1);
	for (i = 0; i < refs->len; i++) {
		const LfScriptObjectRef *ref;

		ref = &g_array_index(refs, LfScriptObjectRef, i);
		if (lf_scene_object_get_load_id(ref->object) == load_id) {
			*out = *ref;
			return TRUE;
		}
	}

	/* the world may know objects outside the searched pixels */
	object = lf_world_find_object(world, load_id);
	if (object == NULL)
		return FALSE;
	out->object = object;
	memset(out->origin, 0, sizeof(out->origin));
	return TRUE;
}

void
lf_script_object_position(
	const LfScriptObjectRef *ref,
	gfloat                  *out
){
	guint i;

	lf_scene_object_get_position(ref->object, out);
	for (i = 0; i < 3; i++)
		out[i] += ref->origin[i];
}

void
lf_script_object_center(
	const LfScriptObjectRef *ref,
	gfloat                  *out
){
	LfTransform transform;
	gfloat min[3];
	gfloat max[3];
	gfloat local[3];
	guint i;

	lf_scene_object_get_local_bounds(ref->object, min, max);

	/* no bounds (an empty box at the origin): aim at the position */
	if (min[0] >= max[0] && min[1] >= max[1] && min[2] >= max[2]) {
		lf_script_object_position(ref, out);
		return;
	}
	for (i = 0; i < 3; i++)
		local[i] = 0.5f * (min[i] + max[i]);
	lf_scene_object_get_transform(ref->object, &transform);
	lf_transform_apply(&transform, local, out);
	for (i = 0; i < 3; i++)
		out[i] += ref->origin[i];
}

void
lf_script_return_outcome(
	GValue                   *out,
	const LfActivationResult *result
){
	lf_script_return_string(out,
		lf_enum_to_nick(LF_TYPE_ACTIVATION_OUTCOME, (gint)result->outcome));
}

/* =========================================================================
 * Local helpers
 * ========================================================================= */

/* the world of the API's session (LF_ERROR_UNSUPPORTED without one) */
static LfWorld *
require_world(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	return lf_script_api_require_world(LF_SCRIPT_API(user_data), name, error);
}

/*
 * place_at_arrival:
 * After a transition a script started, the player stands at the world's
 * arrival point facing its heading (the pitch is kept).
 */
static void
place_at_arrival(
	LfScriptApi *self,
	LfWorld     *world
){
	LfArrivalPoint arrival;
	gfloat pitch;

	if (self->session == NULL || !lf_world_get_arrival(world, &arrival))
		return;
	lf_session_teleport_player(self->session, arrival.position);
	lf_session_get_player_look(self->session, NULL, &pitch);
	lf_session_set_player_look(self->session, arrival.yaw, pitch);
}

/* reads the optional kind argument at @index (nil or absent: every kind) */
static gboolean
optional_kind(
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint          *out,
	GError       **error
){
	return lf_script_optional_nick(name, LF_TYPE_SCENE_OBJECT_KIND, args, n_args, index,
	                               -1, out, error);
}

/* reads a non-negative integer argument */
static gboolean
require_index(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gint64 value;

	if (!lf_script_value_get_int64(&args[index], &value) || value < 0 ||
	    value > (gint64)G_MAXUINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: argument %u must be a non-negative integer", name, index + 1);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

/* the object named by argument @index, or LF_ERROR_NOT_FOUND */
static gboolean
require_object(
	LfWorld            *world,
	const gchar        *name,
	const GValue       *args,
	guint               index,
	LfScriptObjectRef  *out,
	GError            **error
){
	guint64 load_id;

	if (!lf_script_require_load_id(name, args, index, &load_id, error))
		return FALSE;
	if (!lf_script_world_find_object(world, load_id, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: no object %" G_GUINT64_FORMAT " in the active space", name, load_id);
		return FALSE;
	}
	return TRUE;
}

/* finds a location by name (and optional region) in MAPS.BSA */
static LfLocation *
find_location(
	LfWorld       *world,
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	GError       **error
){
	const gchar *location_name;
	const gchar *region_name;
	guint region;
	guint location;

	location_name = lf_script_require_string(name, args, index, error);
	if (location_name == NULL)
		return NULL;
	region_name = index + 1 < n_args ? lf_script_value_get_string(&args[index + 1]) : NULL;
	if (!lf_maps_file_find_location(lf_world_get_maps(world), region_name, location_name,
	                                &region, &location, error))
		return NULL;
	return lf_maps_file_get_location(lf_world_get_maps(world), region, location, error);
}

/* =========================================================================
 * Where the player is
 * ========================================================================= */

/* the session's world clock, or an error naming @name */
static LfWorldTime *
require_clock(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfWorldTime *clock;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	clock = lf_session_get_world_time(session);
	if (clock == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no world clock",
		            name);
		return NULL;
	}
	return clock;
}

/* lf.world.hour() -> the time of day in hours (14.5 is 14:30) */
static gboolean
host_world_hour(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldTime *clock;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.world.hour", n_args, 0, 0, error))
		return FALSE;
	clock = require_clock(user_data, "lf.world.hour", error);
	if (clock == NULL)
		return FALSE;
	lf_script_return_double(return_value,
	                        (gdouble)lf_world_time_get_hour(clock) +
	                        (gdouble)lf_world_time_get_minute(clock) / 60.0 +
	                        lf_world_time_get_second(clock) / 3600.0);
	return TRUE;
}

/*
 * lf.world.advance_to_hour(hour) -> the hours that passed
 *
 * Raises the clock forward (never back, as resting and loitering do) to
 * the next HOUR:00:00, the same day when that is still ahead, else the
 * next day; already there passes no time.  The session sees the
 * new hour at its next tick (time-of-day, the lighting and the song
 * manager follow it then).
 */
static gboolean
host_world_advance_to_hour(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldTime *clock;
	gdouble hour;
	gint now;
	gint seconds;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.advance_to_hour", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.world.advance_to_hour", args, 0, &hour, error))
		return FALSE;
	if (hour < 0.0 || hour > 23.0 || hour != (gdouble)(gint)hour) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.world.advance_to_hour: the hour must be a whole number 0 .. 23, not %g",
		            hour);
		return FALSE;
	}
	clock = require_clock(user_data, "lf.world.advance_to_hour", error);
	if (clock == NULL)
		return FALSE;

	/*
	 * whole seconds from now to the next HOUR:00:00 (less than a day):
	 * counting whole seconds keeps the hour and minute exact; the
	 * current second's fraction stays on the clock
	 */
	now = lf_world_time_get_hour(clock) * 3600 + lf_world_time_get_minute(clock) * 60 +
	      (gint)lf_world_time_get_second(clock);
	seconds = (gint)hour * 3600 - now;
	if (seconds < 0)
		seconds += 24 * 3600;
	lf_world_time_raise_time(clock, (gdouble)seconds);
	lf_script_return_double(return_value, (gdouble)seconds / 3600.0);
	return TRUE;
}

/* lf.world.space() -> "none" | "exterior" | "dungeon" | "interior" */
static gboolean
host_world_space(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorld *world;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.world.space", n_args, 0, 0, error))
		return FALSE;
	world = require_world(user_data, "lf.world.space", error);
	if (world == NULL)
		return FALSE;

	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_SPACE, (gint)lf_world_get_space(world)));
	return TRUE;
}

/* shared body of map_x() and map_y(); nil in LF_SPACE_NONE */
static gboolean
world_map_pixel(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	gboolean      want_y,
	GValue       *return_value,
	GError      **error
){
	LfWorld *world;
	gint map_x;
	gint map_y;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return FALSE;
	world = require_world(user_data, name, error);
	if (world == NULL)
		return FALSE;

	if (lf_world_get_map_pixel(world, &map_x, &map_y))
		lf_script_return_int(return_value, want_y ? map_y : map_x);
	return TRUE;
}

static gboolean
host_world_map_x(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return world_map_pixel(user_data, "lf.world.map_x", n_args, FALSE, return_value, error);
}

static gboolean
host_world_map_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return world_map_pixel(user_data, "lf.world.map_y", n_args, TRUE, return_value, error);
}

/* lf.world.location() -> the current location's name, or nil */
static gboolean
host_world_location(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorld *world;
	LfLocation *location;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.world.location", n_args, 0, 0, error))
		return FALSE;
	world = require_world(user_data, "lf.world.location", error);
	if (world == NULL)
		return FALSE;

	location = lf_world_get_location(world);
	if (location != NULL)
		lf_script_return_string(return_value, lf_location_get_name(location));
	return TRUE;
}

/* lf.world.region() -> the current location's region name, or nil */
static gboolean
host_world_region(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorld *world;
	LfLocation *location;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.world.region", n_args, 0, 0, error))
		return FALSE;
	world = require_world(user_data, "lf.world.region", error);
	if (world == NULL)
		return FALSE;

	location = lf_world_get_location(world);
	if (location != NULL)
		lf_script_return_string(return_value, lf_location_get_region_name(location));
	return TRUE;
}

/* =========================================================================
 * Scene objects
 * ========================================================================= */

/* lf.world.object_count([kind]) -> objects of the active space */
static gboolean
host_world_object_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GArray) refs = NULL;
	LfWorld *world;
	gint kind;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.object_count", n_args, 0, 1, error) ||
	    !optional_kind("lf.world.object_count", args, n_args, 0, &kind, error))
		return FALSE;
	world = require_world(user_data, "lf.world.object_count", error);
	if (world == NULL)
		return FALSE;

	refs = lf_script_world_collect_objects(world, kind);
	lf_script_return_int(return_value, (gint64)refs->len);
	return TRUE;
}

/* lf.world.object_id(index[, kind]) -> load id, or nil past the end */
static gboolean
host_world_object_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GArray) refs = NULL;
	LfWorld *world;
	guint index;
	gint kind;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.object_id", n_args, 1, 2, error) ||
	    !require_index("lf.world.object_id", args, 0, &index, error) ||
	    !optional_kind("lf.world.object_id", args, n_args, 1, &kind, error))
		return FALSE;
	world = require_world(user_data, "lf.world.object_id", error);
	if (world == NULL)
		return FALSE;

	refs = lf_script_world_collect_objects(world, kind);
	if (index < refs->len)
		lf_script_return_load_id(return_value, lf_scene_object_get_load_id(
			g_array_index(refs, LfScriptObjectRef, index).object));
	return TRUE;
}

/* lf.world.nearest([kind]) -> load id of the closest object, or nil */
static gboolean
host_world_nearest(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	g_autoptr(GArray) refs = NULL;
	LfWorld *world;
	gfloat feet[3];
	gfloat best_distance;
	guint64 best;
	gint kind;
	guint i;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.world.nearest", n_args, 0, 1, error) ||
	    !optional_kind("lf.world.nearest", args, n_args, 0, &kind, error))
		return FALSE;
	world = require_world(user_data, "lf.world.nearest", error);
	if (world == NULL)
		return FALSE;

	/* distance from the feet to each object's centre; ties keep the first */
	lf_session_get_player_position(self->session, feet);
	refs = lf_script_world_collect_objects(world, kind);
	best = LF_SCENE_OBJECT_LOAD_ID_NONE;
	best_distance = G_MAXFLOAT;
	for (i = 0; i < refs->len; i++) {
		const LfScriptObjectRef *ref;
		gfloat center[3];
		gfloat distance;

		ref = &g_array_index(refs, LfScriptObjectRef, i);
		lf_script_object_center(ref, center);
		distance = (center[0] - feet[0]) * (center[0] - feet[0]) +
		           (center[1] - feet[1]) * (center[1] - feet[1]) +
		           (center[2] - feet[2]) * (center[2] - feet[2]);
		if (distance < best_distance) {
			best_distance = distance;
			best = lf_scene_object_get_load_id(ref->object);
		}
	}
	if (best != LF_SCENE_OBJECT_LOAD_ID_NONE)
		lf_script_return_load_id(return_value, best);
	return TRUE;
}

/* shared body of object_x/_y/_z: one coordinate of the position */
static gboolean
world_object_axis(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          axis,
	GValue        *return_value,
	GError       **error
){
	LfScriptObjectRef ref;
	LfWorld *world;
	gfloat position[3];

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	world = require_world(user_data, name, error);
	if (world == NULL || !require_object(world, name, args, 0, &ref, error))
		return FALSE;

	lf_script_object_position(&ref, position);
	lf_script_return_double(return_value, (gdouble)position[axis]);
	return TRUE;
}

static gboolean
host_world_object_x(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return world_object_axis(user_data, "lf.world.object_x", n_args, args, 0, return_value, error);
}

static gboolean
host_world_object_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return world_object_axis(user_data, "lf.world.object_y", n_args, args, 1, return_value, error);
}

static gboolean
host_world_object_z(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return world_object_axis(user_data, "lf.world.object_z", n_args, args, 2, return_value, error);
}

/* lf.world.object_kind(id) -> "action" | "door" | "container" | "static-door" */
static gboolean
host_world_object_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptObjectRef ref;
	LfWorld *world;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.object_kind", n_args, 1, 1, error))
		return FALSE;
	world = require_world(user_data, "lf.world.object_kind", error);
	if (world == NULL || !require_object(world, "lf.world.object_kind", args, 0, &ref, error))
		return FALSE;

	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_SCENE_OBJECT_KIND,
		(gint)lf_scene_object_get_kind(ref.object)));
	return TRUE;
}

/*
 * lf.world.object_action(id) -> "kind,magnitude,next" or nil
 * M7 (integration): the object's RDB action, its LfActionKind nick, the
 * magnitude (for set-global-var, the variable) and the load id of the
 * next object of its chain (0 none); nil for an object with no action.
 */
static gboolean
host_world_object_action(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	const LfSceneObjectAction *action;
	LfScriptObjectRef ref;
	LfWorld *world;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.object_action", n_args, 1, 1, error))
		return FALSE;
	world = require_world(user_data, "lf.world.object_action", error);
	if (world == NULL || !require_object(world, "lf.world.object_action", args, 0, &ref, error))
		return FALSE;
	action = lf_scene_object_get_action(ref.object);
	if (action == NULL || action->kind == LF_ACTION_KIND_NONE)
		return TRUE;
	text = g_strdup_printf("%s,%d,%" G_GUINT64_FORMAT,
	                       lf_enum_to_nick(LF_TYPE_ACTION_KIND, (gint)action->kind),
	                       action->magnitude, action->next_load_id);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/*
 * lf.world.object_trigger(id) -> int or nil
 * M7 acceptance: the classic trigger flags of an object's action
 * (LF_ACTION_TRIGGER_FLAG_*: 2 activate, 1 walk on, 3 walk into, 10 its
 * door, ...), nil without an action: how a player sets it off.  The
 * certification's walk through the Mantellan Crux reads them.
 */
static gboolean
host_world_object_trigger(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const LfSceneObjectAction *action;
	LfScriptObjectRef ref;
	LfWorld *world;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.object_trigger", n_args, 1, 1, error))
		return FALSE;
	world = require_world(user_data, "lf.world.object_trigger", error);
	if (world == NULL || !require_object(world, "lf.world.object_trigger", args, 0, &ref, error))
		return FALSE;
	action = lf_scene_object_get_action(ref.object);
	if (action == NULL || action->kind == LF_ACTION_KIND_NONE)
		return TRUE;
	lf_script_return_int(return_value, (gint64)action->trigger_flags);
	return TRUE;
}

/* lf.world.object_building(id) -> "block_x,block_y,record,door_index" or nil */
static gboolean
host_world_object_building(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptObjectRef ref;
	LfWorld *world;
	const LfBuildingKey *key;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.object_building", n_args, 1, 1, error))
		return FALSE;
	world = require_world(user_data, "lf.world.object_building", error);
	if (world == NULL ||
	    !require_object(world, "lf.world.object_building", args, 0, &ref, error))
		return FALSE;

	key = lf_scene_object_get_building(ref.object);
	if (key != NULL) {
		g_value_init(return_value, G_TYPE_STRING);
		g_value_take_string(return_value, g_strdup_printf("%u,%u,%u,%u", key->block_x,
		                                                  key->block_y, key->record,
		                                                  key->door_index));
	}
	return TRUE;
}

/*
 * lf.world.object_center(id) -> "x,y,z": the middle of the object's box
 * where it stands (what the control layer's approach walks to for most
 * objects)
 */
static gboolean
host_world_object_center(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptObjectRef ref;
	LfWorld *world;
	gfloat centre[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.world.object_center", n_args, 1, 1, error))
		return FALSE;
	world = require_world(user_data, "lf.world.object_center", error);
	if (world == NULL || !require_object(world, "lf.world.object_center", args, 0, &ref, error))
		return FALSE;
	lf_script_object_center(&ref, centre);
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, g_strdup_printf("%.3f,%.3f,%.3f", (gdouble)centre[0], (gdouble)centre[1],
	                                                  (gdouble)centre[2]));
	return TRUE;
}

/*
 * lf.world.door_front(id [, distance]) -> "x,y,z": a static door's
 * centre moved @distance (default 0.8 m) along its normal, the spot in
 * front of it the control layer's approach walks to; nil for an object
 * that is no static door
 */
static gboolean
host_world_door_front(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptObjectRef ref;
	LfWorld *world;
	gfloat centre[3];
	gfloat normal[3];
	gdouble distance;
	guint k;

	(void)scripting;
	distance = 0.8;
	if (!lf_script_check_arity("lf.world.door_front", n_args, 1, 2, error) ||
	    (n_args == 2 && !lf_script_require_number("lf.world.door_front", args, 1, &distance, error)))
		return FALSE;
	world = require_world(user_data, "lf.world.door_front", error);
	if (world == NULL || !require_object(world, "lf.world.door_front", args, 0, &ref, error))
		return FALSE;
	if (lf_scene_object_get_kind(ref.object) != LF_SCENE_OBJECT_KIND_STATIC_DOOR ||
	    !lf_scene_object_get_static_door_world(ref.object, centre, normal))
		return TRUE;
	for (k = 0; k < 3; k++)
		centre[k] += ref.origin[k] + normal[k] * (gfloat)distance;
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, g_strdup_printf("%.3f,%.3f,%.3f", (gdouble)centre[0], (gdouble)centre[1],
	                                                  (gdouble)centre[2]));
	return TRUE;
}

/*
 * lf.world.building_door(index) -> load id of the index-th static door
 * with a building key in the active space ("building 0's door"), or nil
 */
static gboolean
host_world_building_door(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GArray) refs = NULL;
	LfWorld *world;
	guint index;
	guint seen;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.building_door", n_args, 0, 1, error))
		return FALSE;
	index = 0;
	if (n_args == 1 && !require_index("lf.world.building_door", args, 0, &index, error))
		return FALSE;
	world = require_world(user_data, "lf.world.building_door", error);
	if (world == NULL)
		return FALSE;

	refs = lf_script_world_collect_objects(world, (gint)LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	seen = 0;
	for (i = 0; i < refs->len; i++) {
		LfSceneObject *object;

		object = g_array_index(refs, LfScriptObjectRef, i).object;
		if (lf_scene_object_get_building(object) == NULL)
			continue;
		if (seen++ == index) {
			lf_script_return_load_id(return_value, lf_scene_object_get_load_id(object));
			break;
		}
	}
	return TRUE;
}

/* lf.world.find_door(block_x, block_y, record) -> the building's first door, or nil */
static gboolean
host_world_find_door(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GArray) refs = NULL;
	LfWorld *world;
	guint block_x;
	guint block_y;
	guint record;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.find_door", n_args, 3, 3, error) ||
	    !require_index("lf.world.find_door", args, 0, &block_x, error) ||
	    !require_index("lf.world.find_door", args, 1, &block_y, error) ||
	    !require_index("lf.world.find_door", args, 2, &record, error))
		return FALSE;
	world = require_world(user_data, "lf.world.find_door", error);
	if (world == NULL)
		return FALSE;

	refs = lf_script_world_collect_objects(world, (gint)LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	for (i = 0; i < refs->len; i++) {
		LfSceneObject *object;
		const LfBuildingKey *key;

		object = g_array_index(refs, LfScriptObjectRef, i).object;
		key = lf_scene_object_get_building(object);
		if (key != NULL && key->block_x == block_x && key->block_y == block_y &&
		    key->record == record) {
			lf_script_return_load_id(return_value, lf_scene_object_get_load_id(object));
			break;
		}
	}
	return TRUE;
}

/* lf.world.activate(id) -> outcome nick (lf_activation_activate_object) */
static gboolean
host_world_activate(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfScriptObjectRef ref;
	LfActivationResult result;
	LfActivation *activation;
	LfWorld *world;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.world.activate", n_args, 1, 1, error))
		return FALSE;
	world = require_world(user_data, "lf.world.activate", error);
	if (world == NULL || !require_object(world, "lf.world.activate", args, 0, &ref, error))
		return FALSE;
	activation = lf_session_get_activation(self->session);
	if (activation == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "lf.world.activate: the session has no activation");
		return FALSE;
	}

	memset(&result, 0, sizeof(result));
	if (!lf_activation_activate_object(activation, ref.object, &result, error))
		return FALSE;
	lf_script_return_outcome(return_value, &result);
	return TRUE;
}

/* =========================================================================
 * Transitions
 * ========================================================================= */

/* lf.world.enter_dungeon(name[, region]) -> true */
static gboolean
host_world_enter_dungeon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfLocation) location = NULL;
	LfWorld *world;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.enter_dungeon", n_args, 1, 2, error))
		return FALSE;
	world = require_world(user_data, "lf.world.enter_dungeon", error);
	if (world == NULL)
		return FALSE;
	location = find_location(world, "lf.world.enter_dungeon", args, n_args, 0, error);
	if (location == NULL || !lf_world_enter_dungeon(world, location, FALSE, error))
		return FALSE;

	place_at_arrival(LF_SCRIPT_API(user_data), world);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.world.enter_building(block_x, block_y, record) -> true */
static gboolean
host_world_enter_building(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorld *world;
	LfLocation *location;
	guint block_x;
	guint block_y;
	guint record;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.enter_building", n_args, 3, 3, error) ||
	    !require_index("lf.world.enter_building", args, 0, &block_x, error) ||
	    !require_index("lf.world.enter_building", args, 1, &block_y, error) ||
	    !require_index("lf.world.enter_building", args, 2, &record, error))
		return FALSE;
	world = require_world(user_data, "lf.world.enter_building", error);
	if (world == NULL)
		return FALSE;
	location = lf_world_get_location(world);
	if (location == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.world.enter_building: the player is not at a location");
		return FALSE;
	}
	if (!lf_world_enter_building(world, location, block_x, block_y, record, -1, error))
		return FALSE;

	place_at_arrival(LF_SCRIPT_API(user_data), world);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.world.exit() -> true; leaves the interior or dungeon */
static gboolean
host_world_exit(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorld *world;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.world.exit", n_args, 0, 0, error))
		return FALSE;
	world = require_world(user_data, "lf.world.exit", error);
	if (world == NULL || !lf_world_exit_interior(world, error))
		return FALSE;

	place_at_arrival(LF_SCRIPT_API(user_data), world);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* the shared tail of teleport() and teleport_to() */
static gboolean
teleport_pixel(
	gpointer      user_data,
	LfWorld      *world,
	gint          map_x,
	gint          map_y,
	gint          arrival,
	GValue       *return_value,
	GError      **error
){
	if (!lf_world_teleport_map_pixel(world, map_x, map_y, (LfArrival)arrival, error))
		return FALSE;
	place_at_arrival(LF_SCRIPT_API(user_data), world);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.world.teleport(map_x, map_y[, arrival]) -> true */
static gboolean
host_world_teleport(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorld *world;
	gint64 map_x;
	gint64 map_y;
	gint arrival;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.teleport", n_args, 2, 3, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &map_x) || map_x < 0 || map_x > 999 ||
	    !lf_script_value_get_int64(&args[1], &map_y) || map_y < 0 || map_y > 499) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.world.teleport: map_x (0..999) and map_y (0..499) must be integers");
		return FALSE;
	}
	if (!lf_script_optional_nick("lf.world.teleport", LF_TYPE_ARRIVAL, args, n_args, 2,
	                             (gint)LF_ARRIVAL_ORIGIN, &arrival, error))
		return FALSE;
	world = require_world(user_data, "lf.world.teleport", error);
	if (world == NULL)
		return FALSE;

	return teleport_pixel(user_data, world, (gint)map_x, (gint)map_y, arrival,
	                      return_value, error);
}

/* lf.world.teleport_to(name[, region[, arrival]]) -> true; a location's pixel */
static gboolean
host_world_teleport_to(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfLocation) location = NULL;
	const LfLocationSummary *summary;
	LfWorld *world;
	gint arrival;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.teleport_to", n_args, 1, 3, error) ||
	    !lf_script_optional_nick("lf.world.teleport_to", LF_TYPE_ARRIVAL, args, n_args, 2,
	                             (gint)LF_ARRIVAL_ORIGIN, &arrival, error))
		return FALSE;
	world = require_world(user_data, "lf.world.teleport_to", error);
	if (world == NULL)
		return FALSE;
	location = find_location(world, "lf.world.teleport_to", args, n_args, 0, error);
	if (location == NULL)
		return FALSE;

	summary = lf_location_get_summary(location);
	return teleport_pixel(user_data, world, summary->map_pixel_x, summary->map_pixel_y,
	                      arrival, return_value, error);
}

/* lf.world.water_surface(x, z) (M7 contract, movement lane) */
static gboolean
host_world_water_surface(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorld *world;
	LfCollisionWorld *collision;
	gdouble x;
	gdouble z;
	gfloat position[3];
	gfloat surface;

	(void)scripting;
	if (!lf_script_check_arity("lf.world.water_surface", n_args, 2, 2, error) ||
	    !lf_script_require_number("lf.world.water_surface", args, 0, &x, error) ||
	    !lf_script_require_number("lf.world.water_surface", args, 1, &z, error))
		return FALSE;
	world = lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.world.water_surface", error);
	if (world == NULL)
		return FALSE;
	collision = lf_world_get_collision(world);
	position[0] = (gfloat)x;
	position[1] = 0.0f;
	position[2] = (gfloat)z;
	if (collision != NULL && lf_collision_world_get_water_surface(collision, position, &surface)) {
		lf_script_return_double(return_value, (gdouble)surface);
		return TRUE;
	}
	/* pack-behaviours: else the player's water (the sea's surface and the
	 * inland volumes laid round the player, lf_movement_lay_inland_water()) */
	{
		LfSession *session;
		LfMovement *movement;

		session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.world.water_surface", NULL);
		movement = session != NULL ? lf_session_get_movement(session) : NULL;
		if (movement != NULL && lf_water_get_surface(lf_movement_get_water(movement), position, &surface))
			lf_script_return_double(return_value, (gdouble)surface);
	}
	return TRUE;
}

/* the nearest flat of @archive in @scene (positions relative to @origin) */
static void
nearest_flat_in(
	LfScene      *scene,
	const gfloat *origin,
	guint         archive,
	const gfloat *feet,
	gfloat       *best_distance,
	gchar       **best
){
	guint i;

	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		gfloat position[3];
		gfloat distance;
		guint a;
		guint record;
		guint frame;
		guint frames;
		guint k;

		if (!lf_scene_get_flat(scene, i, &a, &record, position) || a != archive ||
		    !lf_scene_get_flat_visible(scene, i))
			continue;
		for (k = 0; k < 3; k++)
			position[k] += origin[k];
		distance = (position[0] - feet[0]) * (position[0] - feet[0]) +
		           (position[2] - feet[2]) * (position[2] - feet[2]);
		if (distance >= *best_distance)
			continue;
		*best_distance = distance;
		lf_scene_get_flat_frame(scene, i, &frame, &frames);
		g_free(*best);
		*best = g_strdup_printf("%.3f,%.3f,%.3f,%u,%u,%u", (gdouble)position[0],
		                        (gdouble)position[1], (gdouble)position[2], record, frame, frames);
	}
}

/*
 * lf.world.nearest_flat(archive) -> "x,y,z,record,frame,frames" or nil
 * The nearest visible billboard of a TEXTURE archive (201: the animals)
 * to the player, horizontally: its base in engine space, its record,
 * the frame it shows now and its frame count (lf_scene_get_flat_frame()).
 * Searched as lf.world.nearest: the dungeon or interior scene, or the
 * 3x3 loaded pixels around the player outside.
 */
static gboolean
host_world_nearest_flat(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *best = NULL;
	LfScriptApi *self;
	LfWorld *world;
	LfScene *scene;
	LfOverworld *overworld;
	gfloat feet[3];
	gfloat origin[3];
	gfloat best_distance;
	gdouble archive;
	gint map_x;
	gint map_y;
	gint dx;
	gint dy;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.world.nearest_flat", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.world.nearest_flat", args, 0, &archive, error))
		return FALSE;
	world = require_world(user_data, "lf.world.nearest_flat", error);
	if (world == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	best_distance = G_MAXFLOAT;
	memset(origin, 0, sizeof(origin));

	scene = lf_world_get_scene(world);
	if (scene != NULL) {
		nearest_flat_in(scene, origin, (guint)archive, feet, &best_distance, &best);
	} else {
		overworld = lf_world_get_overworld(world);
		if (overworld != NULL && lf_world_get_map_pixel(world, &map_x, &map_y)) {
			for (dy = -1; dy <= 1; dy++) {
				for (dx = -1; dx <= 1; dx++) {
					scene = lf_overworld_get_pixel_scene(overworld, map_x + dx, map_y + dy);
					if (scene == NULL ||
					    !lf_overworld_get_pixel_scene_origin(overworld, map_x + dx, map_y + dy, origin))
						continue;
					nearest_flat_in(scene, origin, (guint)archive, feet, &best_distance, &best);
				}
			}
		}
	}
	if (best != NULL)
		lf_script_return_string(return_value, best);
	return TRUE;
}

const LfHostFunction lf_script_api_world_functions[] = {
	{ "lf_world_space", host_world_space },
	{ "lf_world_water_surface", host_world_water_surface },
	{ "lf_world_hour", host_world_hour },
	{ "lf_world_advance_to_hour", host_world_advance_to_hour },
	{ "lf_world_map_x", host_world_map_x },
	{ "lf_world_map_y", host_world_map_y },
	{ "lf_world_location", host_world_location },
	{ "lf_world_region", host_world_region },
	{ "lf_world_object_count", host_world_object_count },
	{ "lf_world_object_id", host_world_object_id },
	{ "lf_world_nearest", host_world_nearest },
	{ "lf_world_object_x", host_world_object_x },
	{ "lf_world_object_y", host_world_object_y },
	{ "lf_world_object_z", host_world_object_z },
	{ "lf_world_object_kind", host_world_object_kind },
	{ "lf_world_object_action", host_world_object_action },
	{ "lf_world_object_trigger", host_world_object_trigger },
	{ "lf_world_object_building", host_world_object_building },
	{ "lf_world_object_center", host_world_object_center },
	{ "lf_world_door_front", host_world_door_front },
	{ "lf_world_building_door", host_world_building_door },
	{ "lf_world_find_door", host_world_find_door },
	{ "lf_world_activate", host_world_activate },
	{ "lf_world_enter_dungeon", host_world_enter_dungeon },
	{ "lf_world_enter_building", host_world_enter_building },
	{ "lf_world_exit", host_world_exit },
	{ "lf_world_teleport", host_world_teleport },
	{ "lf_world_teleport_to", host_world_teleport_to },
	{ "lf_world_nearest_flat", host_world_nearest_flat },
	{ NULL, NULL }
};
