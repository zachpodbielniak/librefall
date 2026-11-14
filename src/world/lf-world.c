/*
 * lf-world.c - the space switcher: exterior, dungeon, interior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports the transition logic of Daggerfall Unity's PlayerEnterExit
 * (StartDungeonInterior, TransitionDungeonInterior, TransitionInterior,
 * BuildingTransitionExteriorLogic, DungeonTransitionExteriorLogic,
 * MovePlayerToMarker) and StreamingWorld (TeleportToCoordinates,
 * PositionPlayerToDungeonExit, PositionPlayerToLocation).
 * Daggerfall Unity: Copyright (C) 2009-2023 Daggerfall Workshop,
 * MIT License (see docs/licenses.org).
 *
 * The world holds one space at a time.  Inside (dungeon, interior) it
 * owns the space's LfScene; the overworld is created lazily on the first
 * exterior arrival and kept (but not updated: streaming is suppressed)
 * while inside, so leaving a building does not rebuild the town.
 *
 * Collision: the one LfCollisionWorld is rebuilt on every space change.
 * Inside it holds the scene's static triangles and its objects.  Outside
 * it holds the overworld's terrain function and one static chunk per
 * loaded map pixel (added and removed on the overworld's pixel-loaded /
 * pixel-unloaded signals).  Pixel scenes are built in a frame anchored
 * at the pixel's location origin, which the collision world's object
 * API cannot express, so each exterior scene object is mirrored by a
 * proxy LfSceneObject in engine space (same load id, bounds, collision);
 * proxies follow floating origin shifts.  Ray hits report the load id,
 * and lf_world_find_object() returns the real object.
 *
 * Collision failures (a malformed mesh, a degenerate object) are logged
 * as warnings and never fail a transition: a space without collision is
 * better than no space.
 */

#include "librefall.h"
#include "formats/lf-maps-file-private.h"
#include "world/lf-scene-private.h"

#include <math.h>
#include <string.h>

/* how far below an eye-level marker the floor is looked for */
#define ARRIVAL_PROBE_DROP (4.0f)

/* DFU: exiting a building puts the player controller.radius * 3 out */
#define BUILDING_EXIT_DISTANCE (LF_PLAYER_MOTOR_RADIUS * 3.0f)

/* DFU: the dungeon exit puts the player radius + 0.1 out of the door */
#define DUNGEON_EXIT_DISTANCE (LF_PLAYER_MOTOR_RADIUS + 0.1f)

/* a player farther than this from the door used was not in front of it */
#define DOOR_NEAR_DISTANCE (8.0f)

/* north (-Z) in the LfCameraRig yaw convention: DFU's Vector3.forward */
#define YAW_NORTH (180.0f)
/* the height above the lowest enter flat within which a flat is on the
 * ground floor (a storey is about 3.2 m) */
#define ARRIVAL_FLOOR_SLACK (1.5f)

enum {
	SIGNAL_SPACE_CHANGED,
	SIGNAL_ORIGIN_SHIFTED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/*
 * LayoutPolicy:
 * The smaller-dungeons decision the world installs on its maps file
 * (DFU MapsFile.UseSmallerDungeon).  The maps file calls it from any
 * thread that reads a location (terrain prefetch included), so it is
 * shared by reference count, the setting is an atomic int and the pins
 * are behind a mutex.  A pin is a quest run's dungeon site with the
 * setting the quest was bound under (Quest.SmallerDungeonsState): the
 * dungeon keeps that layout, its quest markers with it, until the run
 * ends.
 */
typedef struct {
	gint        region;
	gint        location;
	gboolean    smaller;
} LayoutPin;

typedef struct {
	gint        ref_count;
	GMutex      lock;       /* guards pins */
	gint        smaller;    /* atomic: enhancements.smaller-dungeons */
	GHashTable *pins;       /* guint64 * uid -> LayoutPin * */
} LayoutPolicy;

/* one loaded exterior map pixel's collision */
typedef struct {
	guint      chunk_id;    /* 0 when the collision world refused it */
	GPtrArray *proxies;     /* LfSceneObject in engine space */
	gint       x;           /* the pixel */
	gint       y;
	guint      published;   /* triangles of the scene's geometry in the world (gaps G8) */
	GArray    *late;        /* guint chunk ids of models placed after the pixel was added */
} ExteriorChunk;

struct _LfWorld {
	GObject           parent_instance;

	LfConfig         *config;       /* owned */
	LfHookBus        *hooks;        /* owned */
	LfAssets         *assets;       /* owned */
	LfMapsFile       *maps;         /* owned */
	LfBlocksFile     *blocks;       /* owned */
	LfWoodsFile      *woods;        /* owned, nullable */
	LfRoadNetwork    *roads;        /* owned, nullable (M10, U10.2) */
	LfWorldTime      *clock;        /* owned */
	LfCollisionWorld *collision;    /* owned */
	GRand            *rand;         /* random start markers */
	LfSpace           space;

	/* exterior */
	LfOverworld      *overworld;    /* owned, lazy */
	LfBuildingTintFunc building_tint; /* gaps (G10): burnt buildings, nullable */
	gpointer          building_tint_data;
	gulong            loaded_id;
	gulong            unloaded_id;
	GHashTable       *chunks;       /* pixel id + 1 -> ExteriorChunk */
	gboolean          attached;     /* chunks follow the overworld */

	/* dungeon / interior */
	LfScene          *scene;        /* owned */
	guint             published;    /* triangles of the scene's geometry in the world (gaps G8) */
	LfLocation       *location;     /* owned */
	gint              map_x;
	gint              map_y;
	LfBuildingKey     interior_key;
	gint              building_type;
	gchar            *block_name;
	LfCustomDungeon  *custom;       /* M13 (U13.4): the custom dungeon inside, owned */

	/* the way back out of an interior (or a custom dungeon), relative to
	 * a map pixel origin */
	gboolean          has_return;
	gint              return_x;
	gint              return_y;
	gfloat            return_offset[3];
	gfloat            return_yaw;

	/* the player as last seen */
	LfArrivalPoint    arrival;
	gboolean          has_arrival;
	gfloat            feet[3];
	gboolean          has_feet;

	/* smaller dungeons: the maps file's layout decision */
	LayoutPolicy     *layouts;
	gulong            layouts_notify;
	gboolean          layout_changed; /* a restore entered another layout than saved */

	/* M10 (U10.3): interiors built by their owners (a wagon's caravan),
	 * prefix -> CustomInterior; the key of the one the player is in */
	GHashTable       *custom_funcs;
	gchar            *custom_key;
	gchar            *custom_pending;  /* handed to enter_inside() */

	/* M12 (U12.5): a dungeon instance (a delve): its tag ends the space
	 * key; next_instance is taken by the next enter_inside() */
	gchar            *instance;
	gchar            *next_instance;
};

typedef struct {
	LfWorldCustomInteriorFunc func;
	gpointer                  data;
	GDestroyNotify            destroy;
} CustomInterior;

static void
custom_interior_free(gpointer data)
{
	CustomInterior *custom;

	custom = (CustomInterior *)data;
	if (custom->destroy != NULL)
		custom->destroy(custom->data);
	g_free(custom);
}

G_DEFINE_FINAL_TYPE(LfWorld, lf_world, G_TYPE_OBJECT)

/* --- small helpers --- */

static LayoutPolicy *
layout_policy_ref(LayoutPolicy *policy)
{
	g_atomic_int_inc(&policy->ref_count);
	return policy;
}

static void
layout_policy_unref(gpointer data)
{
	LayoutPolicy *policy;

	policy = (LayoutPolicy *)data;
	if (!g_atomic_int_dec_and_test(&policy->ref_count))
		return;
	g_hash_table_unref(policy->pins);
	g_mutex_clear(&policy->lock);
	g_free(policy);
}

static LayoutPolicy *
layout_policy_new(void)
{
	LayoutPolicy *policy;

	policy = g_new0(LayoutPolicy, 1);
	policy->ref_count = 1;
	g_mutex_init(&policy->lock);
	policy->pins = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	return policy;
}

/*
 * world_dungeon_layout:
 * The maps file's LfDungeonLayoutFunc (any thread): a dungeon a quest
 * run pinned keeps the setting the run was bound under; any other takes
 * enhancements.smaller-dungeons; a smaller one is cut by
 * lf_dungeon_smaller_layout() (never the main story's).
 */
static LfDungeonBlock *
world_dungeon_layout(
	LfLocation *location,
	guint      *out_n_blocks,
	gpointer    user_data
){
	LayoutPolicy *policy;
	const LfDungeonBlock *blocks;
	GHashTableIter iter;
	gpointer value;
	gboolean smaller;
	gint region;
	gint index;
	guint n;

	policy = (LayoutPolicy *)user_data;
	region = (gint)lf_location_get_region_index(location);
	index = (gint)lf_location_get_location_index(location);
	smaller = g_atomic_int_get(&policy->smaller) != 0;
	g_mutex_lock(&policy->lock);
	g_hash_table_iter_init(&iter, policy->pins);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		const LayoutPin *pin;

		pin = (const LayoutPin *)value;
		if (pin->region == region && pin->location == index) {
			smaller = pin->smaller;
			break;
		}
	}
	g_mutex_unlock(&policy->lock);
	if (!smaller)
		return NULL;
	blocks = lf_location_get_dungeon_blocks(location, &n);
	return lf_dungeon_smaller_layout(blocks, n, lf_location_get_summary(location)->map_id,
	                                 out_n_blocks);
}

/* enhancements.smaller-dungeons changed: the next locations read follow it */
static void
on_smaller_dungeons(
	GObject    *object,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfWorld *self;
	gboolean smaller;

	(void)pspec;
	self = LF_WORLD(user_data);
	g_object_get(object, "enhancements-smaller-dungeons", &smaller, NULL);
	g_atomic_int_set(&self->layouts->smaller, smaller ? 1 : 0);
}

static gpointer
pixel_key(
	gint x,
	gint y
){
	/* map pixel ids start at 0; the hash table needs non-NULL keys */
	return GINT_TO_POINTER(lf_map_coords_get_map_pixel_id(x, y) + 1);
}

/*
 * report_collision:
 * The collision world never fails a transition; a failure to add
 * geometry or an object to it is logged as a warning and the space is
 * entered without that piece of collision.
 */
static void
report_collision(
	const gchar *what,
	GError      *error
){
	if (error == NULL)
		return;
	g_warning("world: %s: %s", what, error->message);
}

/* heading (LfCameraRig yaw, degrees) of a horizontal direction */
static gfloat
yaw_of(
	gfloat dx,
	gfloat dz
){
	if (fabsf(dx) < 1e-4f && fabsf(dz) < 1e-4f)
		return YAW_NORTH;
	return atan2f(dx, dz) * (gfloat)(180.0 / G_PI);
}

static void
copy3(
	gfloat       *out,
	const gfloat *in
){
	out[0] = in[0];
	out[1] = in[1];
	out[2] = in[2];
}

/*
 * settle_feet:
 * Puts @feet on the floor below the eye-level point @eye: the first
 * walkable collision surface within ARRIVAL_PROBE_DROP, else (no
 * collision yet) the librefall marker convention, the eye height below.
 */
static void
settle_feet(
	LfWorld      *self,
	const gfloat *eye,
	gfloat       *feet
){
	gfloat height;

	copy3(feet, eye);
	if (lf_collision_world_probe_ground(self->collision, eye, ARRIVAL_PROBE_DROP, &height))
		feet[1] = height;
	else
		feet[1] = eye[1] - LF_CAMERA_RIG_EYE_HEIGHT;
}

/*
 * settle_exterior:
 * Puts @feet (a point near the ground outside) on the ground: collision
 * when it has a surface around, else the terrain height.
 */
static void
settle_exterior(
	LfWorld *self,
	gfloat  *feet
){
	gfloat probe[3];
	gfloat height;

	probe[0] = feet[0];
	probe[1] = feet[1] + LF_CAMERA_RIG_EYE_HEIGHT;
	probe[2] = feet[2];
	if (lf_collision_world_probe_ground(self->collision, probe, ARRIVAL_PROBE_DROP * 2.0f, &height)) {
		feet[1] = height;
		return;
	}
	if (self->overworld != NULL &&
	    lf_overworld_get_ground_height(self->overworld, feet[0], feet[2], &height))
		feet[1] = height;
}

/*
 * door_placement:
 * The engine-space centre of a static door's trigger volume (its local
 * bounds through its transform, plus @origin, the frame of the scene it
 * belongs to) and its horizontal outward direction.  Scene objects carry
 * no door normal, so the outward side is taken as pointing away from
 * the object's model origin (the building or dungeon block it belongs
 * to lies behind the door face); the caller may know better.
 */
static void
door_placement(
	LfSceneObject *door,
	const gfloat  *origin,
	gfloat        *out_centre,
	gfloat        *out_outward
){
	LfTransform transform;
	gfloat min[3];
	gfloat max[3];
	gfloat local[3];
	gfloat length;

	lf_scene_object_get_transform(door, &transform);
	lf_scene_object_get_local_bounds(door, min, max);
	local[0] = (min[0] + max[0]) * 0.5f;
	local[1] = (min[1] + max[1]) * 0.5f;
	local[2] = (min[2] + max[2]) * 0.5f;
	lf_transform_apply(&transform, local, out_centre);

	out_outward[0] = out_centre[0] - transform.m[12];
	out_outward[1] = 0.0f;
	out_outward[2] = out_centre[2] - transform.m[14];
	length = sqrtf(out_outward[0] * out_outward[0] + out_outward[2] * out_outward[2]);
	if (length < 1e-4f) {
		/* a door at its own origin: assume it faces south (+Z) */
		out_outward[0] = 0.0f;
		out_outward[2] = 1.0f;
	} else {
		out_outward[0] /= length;
		out_outward[2] /= length;
	}

	if (origin != NULL) {
		out_centre[0] += origin[0];
		out_centre[1] += origin[1];
		out_centre[2] += origin[2];
	}
}

/* --- hooks --- */

/* location-name, region-name, map-x, map-y, location-type, region-index */
static void
set_location_fields(
	LfHookEvent *event,
	LfLocation  *location
){
	const LfLocationSummary *summary;
	const gchar *type_nick;

	if (location == NULL)
		return;
	summary = lf_location_get_summary(location);
	lf_hook_event_set_string(event, "location-name", lf_location_get_name(location));
	lf_hook_event_set_string(event, "region-name", lf_location_get_region_name(location));
	lf_hook_event_set_int(event, "map-x", summary->map_pixel_x);
	lf_hook_event_set_int(event, "map-y", summary->map_pixel_y);
	type_nick = lf_enum_to_nick(LF_TYPE_LOCATION_TYPE, (gint)summary->location_type);
	if (type_nick != NULL)
		lf_hook_event_set_string(event, "location-type", type_nick);
	lf_hook_event_set_int(event, "region-index", (gint64)lf_location_get_region_index(location));
}

/*
 * space_event:
 * The enter or exit hook event of the current inside space, captured
 * while that space still exists: dungeon-enter/-exit with the location
 * fields, interior-enter/-exit adding the building fields.
 */
static LfHookEvent *
space_event(
	LfWorld  *self,
	gboolean  enter
){
	LfHookEvent *event;
	const gchar *type_name;

	if (self->space == LF_SPACE_DUNGEON) {
		event = lf_hook_event_new(enter ? LF_HOOK_DUNGEON_ENTER : LF_HOOK_DUNGEON_EXIT);
		set_location_fields(event, self->location);
		/* M12 (U12.5): a delve's instance tag */
		if (self->instance != NULL)
			lf_hook_event_set_string(event, "instance", self->instance);
		/* M13 (U13.4): a custom dungeon names itself */
		if (self->custom != NULL)
			lf_hook_event_set_string(event, "custom-tag", lf_custom_dungeon_get_tag(self->custom));
		return event;
	}
	if (self->space != LF_SPACE_INTERIOR)
		return NULL;

	event = lf_hook_event_new(enter ? LF_HOOK_INTERIOR_ENTER : LF_HOOK_INTERIOR_EXIT);
	set_location_fields(event, self->location);
	lf_hook_event_set_int(event, "building-index", (gint64)self->interior_key.record);
	lf_hook_event_set_int(event, "building-type", (gint64)self->building_type);
	type_name = self->building_type >= 0 ?
	            lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, self->building_type) : NULL;
	if (type_name != NULL)
		lf_hook_event_set_string(event, "building-type-name", type_name);
	lf_hook_event_set_int(event, "block-x", (gint64)self->interior_key.block_x);
	lf_hook_event_set_int(event, "block-y", (gint64)self->interior_key.block_y);
	if (self->block_name != NULL)
		lf_hook_event_set_string(event, "block-name", self->block_name);
	return event;
}

/*
 * finish_transition:
 * The notification half of every transition, in the documented order:
 * exit hook of the space left, enter hook of the space entered, the
 * space-changed signal, then the space-changed hook.  The exit event was
 * captured before the old space went away.
 */
static void
finish_transition(
	LfWorld     *self,
	LfSpace      previous,
	LfHookEvent *exit_event
){
	g_autoptr(LfHookEvent) enter_event = NULL;
	g_autoptr(LfHookEvent) changed = NULL;
	LfLocation *location;
	gint map_x;
	gint map_y;

	if (exit_event != NULL)
		lf_hook_bus_emit(self->hooks, exit_event);
	enter_event = space_event(self, TRUE);
	if (enter_event != NULL)
		lf_hook_bus_emit(self->hooks, enter_event);

	g_signal_emit(self, signals[SIGNAL_SPACE_CHANGED], 0, self->space, previous);

	changed = lf_hook_event_new(LF_HOOK_SPACE_CHANGED);
	lf_hook_event_set_string(changed, "space", lf_enum_to_nick(LF_TYPE_SPACE, (gint)self->space));
	lf_hook_event_set_string(changed, "previous", lf_enum_to_nick(LF_TYPE_SPACE, (gint)previous));
	location = lf_world_get_location(self);
	if (location != NULL) {
		lf_hook_event_set_string(changed, "location-name", lf_location_get_name(location));
		lf_hook_event_set_string(changed, "region-name", lf_location_get_region_name(location));
	}
	if (lf_world_get_map_pixel(self, &map_x, &map_y)) {
		lf_hook_event_set_int(changed, "map-x", map_x);
		lf_hook_event_set_int(changed, "map-y", map_y);
	}
	lf_hook_event_set_double(changed, "x", (gdouble)self->arrival.position[0]);
	lf_hook_event_set_double(changed, "y", (gdouble)self->arrival.position[1]);
	lf_hook_event_set_double(changed, "z", (gdouble)self->arrival.position[2]);
	lf_hook_event_set_double(changed, "yaw", (gdouble)self->arrival.yaw);
	lf_hook_bus_emit(self->hooks, changed);
}

/* --- exterior collision chunks --- */

static void
chunk_free(gpointer data)
{
	ExteriorChunk *chunk;

	chunk = (ExteriorChunk *)data;
	g_ptr_array_unref(chunk->proxies);
	g_clear_pointer(&chunk->late, g_array_unref);
	g_free(chunk);
}

/*
 * tail_chunk:
 * Gaps G8: the triangles @geometry gained since @published of them were
 * handed to the collision world (a model placed with lf.models.place, a
 * flat swapped for a 3D replacement after the space was built), added as
 * one more static chunk at @origin (NULL: none).  Returns the chunk id,
 * 0 when there was nothing to add or the world refused it; @published
 * follows the geometry either way.
 */
static guint
tail_chunk(
	LfWorld             *self,
	LfCollisionGeometry *geometry,
	guint               *published,
	const gfloat        *origin
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfCollisionGeometry) tail = NULL;
	const gfloat *vertices;
	const guint32 *tags;
	guint n_floats;
	guint n_tags;
	guint count;
	guint t;
	guint id;

	count = lf_collision_geometry_get_triangle_count(geometry);
	if (count <= *published) {
		/* a rebuilt scene shrank: follow it */
		*published = count;
		return 0;
	}
	vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
	tags = lf_collision_geometry_get_tags(geometry, &n_tags);
	if (vertices == NULL || n_floats < count * 9) {
		*published = count;
		return 0;
	}
	tail = lf_collision_geometry_new();
	for (t = *published; t < count; t++)
		lf_collision_geometry_append_triangle(tail, vertices + t * 9, vertices + t * 9 + 3,
		                                      vertices + t * 9 + 6,
		                                      tags != NULL && t < n_tags ? tags[t]
		                                                                : LF_COLLISION_TAG_STATIC);
	*published = count;
	if (lf_collision_geometry_get_triangle_count(tail) == 0)
		return 0;
	id = lf_collision_world_add_static(self->collision, tail, origin, &error);
	report_collision("late model geometry", error);
	return id;
}

/*
 * sync_late_collision:
 * Each update: models placed into the attached scene (or an exterior
 * pixel's scene) after its geometry went to the collision world become
 * solid too.
 */
static void
sync_late_collision(LfWorld *self)
{
	GHashTableIter iter;
	gpointer value;

	if (self->space == LF_SPACE_EXTERIOR && self->attached && self->overworld != NULL) {
		g_hash_table_iter_init(&iter, self->chunks);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			ExteriorChunk *chunk;
			LfScene *scene;
			gfloat origin[3];
			guint id;

			chunk = (ExteriorChunk *)value;
			scene = lf_overworld_get_pixel_scene(self->overworld, chunk->x, chunk->y);
			if (scene == NULL ||
			    !lf_overworld_get_pixel_scene_origin(self->overworld, chunk->x, chunk->y, origin))
				continue;
			id = tail_chunk(self, lf_scene_get_collision_geometry(scene), &chunk->published,
			                origin);
			if (id != 0) {
				if (chunk->late == NULL)
					chunk->late = g_array_new(FALSE, FALSE, sizeof(guint));
				g_array_append_val(chunk->late, id);
			}
		}
	} else if ((self->space == LF_SPACE_DUNGEON || self->space == LF_SPACE_INTERIOR) &&
	           self->scene != NULL) {
		(void)tail_chunk(self, lf_scene_get_collision_geometry(self->scene), &self->published,
		                 NULL);
	}
}

/*
 * make_proxy:
 * An engine-space stand-in for an exterior scene object: same kind,
 * model, load id, bounds and collision; transform moved by @origin.
 */
static LfSceneObject *
make_proxy(
	LfSceneObject *object,
	const gfloat  *origin
){
	LfSceneObject *proxy;
	LfTransform transform;
	gfloat min[3];
	gfloat max[3];

	lf_scene_object_get_transform(object, &transform);
	transform.m[12] += origin[0];
	transform.m[13] += origin[1];
	transform.m[14] += origin[2];
	proxy = lf_scene_object_new(lf_scene_object_get_kind(object),
	                            lf_scene_object_get_model_id(object),
	                            lf_scene_object_get_load_id(object), &transform);
	lf_scene_object_get_local_bounds(object, min, max);
	lf_scene_object_set_local_bounds(proxy, min, max);
	if (lf_scene_object_get_collision(object) != NULL)
		lf_scene_object_set_collision(proxy, lf_scene_object_get_collision(object));
	return proxy;
}

/*
 * chunk_add:
 * Puts a loaded pixel's static triangles and objects into the collision
 * world at the pixel scene's current engine origin.
 */
static void
chunk_add(
	LfWorld *self,
	gint     x,
	gint     y
){
	g_autoptr(GError) error = NULL;
	ExteriorChunk *chunk;
	LfScene *scene;
	LfCollisionGeometry *geometry;
	gfloat origin[3];
	guint i;

	if (g_hash_table_contains(self->chunks, pixel_key(x, y)))
		return;
	scene = lf_overworld_get_pixel_scene(self->overworld, x, y);
	if (scene == NULL || !lf_overworld_get_pixel_scene_origin(self->overworld, x, y, origin))
		return;

	chunk = g_new0(ExteriorChunk, 1);
	chunk->proxies = g_ptr_array_new_with_free_func(g_object_unref);
	chunk->x = x;
	chunk->y = y;
	g_hash_table_insert(self->chunks, pixel_key(x, y), chunk);

	geometry = lf_scene_get_collision_geometry(scene);
	chunk->published = lf_collision_geometry_get_triangle_count(geometry);
	if (lf_collision_geometry_get_triangle_count(geometry) > 0) {
		chunk->chunk_id = lf_collision_world_add_static(self->collision, geometry, origin, &error);
		report_collision("exterior chunk", error);
		g_clear_error(&error);
	}

	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *proxy;

		proxy = make_proxy(lf_scene_get_object(scene, i), origin);
		if (!lf_collision_world_add_object(self->collision, proxy, &error)) {
			report_collision("exterior object", error);
			g_clear_error(&error);
		}
		g_ptr_array_add(chunk->proxies, proxy);
	}

	/* M12 (U12.2): the pixel's large flats as cover (asked only with
	 * ai.prop-cover), grouped by the pixel so it leaves with it */
	lf_prop_cover_add_scene(lf_prop_cover_get_for(self->collision), scene, self->assets, origin,
	                        GPOINTER_TO_UINT(pixel_key(x, y)));
}

static void
chunk_remove(
	LfWorld *self,
	gint     x,
	gint     y
){
	ExteriorChunk *chunk;
	guint i;

	chunk = (ExteriorChunk *)g_hash_table_lookup(self->chunks, pixel_key(x, y));
	if (chunk == NULL)
		return;
	if (chunk->chunk_id != 0)
		lf_collision_world_remove_static(self->collision, chunk->chunk_id);
	for (i = 0; chunk->late != NULL && i < chunk->late->len; i++)
		lf_collision_world_remove_static(self->collision, g_array_index(chunk->late, guint, i));
	for (i = 0; i < chunk->proxies->len; i++)
		lf_collision_world_remove_object(self->collision,
		                                 LF_SCENE_OBJECT(g_ptr_array_index(chunk->proxies, i)));
	if (lf_prop_cover_peek(self->collision) != NULL)
		lf_prop_cover_remove_group(lf_prop_cover_peek(self->collision), GPOINTER_TO_UINT(pixel_key(x, y)));
	g_hash_table_remove(self->chunks, pixel_key(x, y));
}

static void
on_pixel_loaded(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	gpointer     user_data
){
	LfWorld *self;

	(void)overworld;
	self = LF_WORLD(user_data);
	if (self->attached)
		chunk_add(self, x, y);
}

static void
on_pixel_unloaded(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	gpointer     user_data
){
	LfWorld *self;

	(void)overworld;
	self = LF_WORLD(user_data);
	if (self->attached)
		chunk_remove(self, x, y);
}

/*
 * attach_exterior:
 * Makes the collision world the exterior's: terrain plus a chunk for
 * every pixel loaded so far; later loads arrive through the signals.
 */
static void
attach_exterior(LfWorld *self)
{
	g_autoptr(GArray) pixels = NULL;
	guint i;

	lf_collision_world_clear(self->collision);
	g_hash_table_remove_all(self->chunks);
	lf_collision_world_set_terrain_func(self->collision, lf_overworld_ground_func,
	                                    g_object_ref(self->overworld), g_object_unref);
	self->attached = TRUE;

	pixels = lf_overworld_list_pixels(self->overworld);
	for (i = 0; i < pixels->len; i++)
		chunk_add(self, g_array_index(pixels, LfMapPixel, i).x,
		          g_array_index(pixels, LfMapPixel, i).y);
}

/* the collision world forgets the exterior (the chunks' ids die with it) */
static void
detach_exterior(LfWorld *self)
{
	self->attached = FALSE;
	g_hash_table_remove_all(self->chunks);
	lf_collision_world_clear(self->collision);
}

/*
 * apply_shift:
 * A floating origin shift: every engine position the world keeps moves
 * with it, then LfWorld::origin-shifted tells the presentation.
 */
static void
apply_shift(
	LfWorld      *self,
	const gfloat *offset
){
	GHashTableIter iter;
	gpointer value;
	guint i;

	lf_collision_world_translate(self->collision, offset);
	g_hash_table_iter_init(&iter, self->chunks);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		ExteriorChunk *chunk;

		chunk = (ExteriorChunk *)value;
		for (i = 0; i < chunk->proxies->len; i++) {
			LfSceneObject *proxy;
			LfTransform transform;

			proxy = LF_SCENE_OBJECT(g_ptr_array_index(chunk->proxies, i));
			lf_scene_object_get_transform(proxy, &transform);
			transform.m[12] += offset[0];
			transform.m[13] += offset[1];
			transform.m[14] += offset[2];
			lf_scene_object_set_transform(proxy, &transform);
			lf_collision_world_update_object(self->collision, proxy);
		}
	}

	for (i = 0; i < 3; i++) {
		self->feet[i] += offset[i];
		self->arrival.position[i] += offset[i];
	}
	g_signal_emit(self, signals[SIGNAL_ORIGIN_SHIFTED], 0, offset[0], offset[1], offset[2]);
}

/*
 * ensure_overworld:
 * The overworld on the session's clock, created on the first exterior
 * arrival; WOODS.WLD is required.
 */
static gboolean
ensure_overworld(
	LfWorld  *self,
	GError  **error
){
	if (self->overworld != NULL)
		return TRUE;
	if (self->woods == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "the exterior needs WOODS.WLD, which this world was created without");
		return FALSE;
	}

	self->overworld = lf_overworld_new_with_clock(self->config, self->hooks, self->assets,
	                                              self->woods, self->maps, self->blocks,
	                                              self->clock);
	if (self->roads != NULL)
		lf_terrain_sampler_set_roads(lf_overworld_get_sampler(self->overworld), self->roads);
	if (self->building_tint != NULL)
		lf_overworld_set_building_tint(self->overworld, self->building_tint, self->building_tint_data);
	self->loaded_id = g_signal_connect(self->overworld, "pixel-loaded",
	                                   G_CALLBACK(on_pixel_loaded), self);
	self->unloaded_id = g_signal_connect(self->overworld, "pixel-unloaded",
	                                     G_CALLBACK(on_pixel_unloaded), self);
	return TRUE;
}

/*
 * find_exterior_door:
 * A static door of a loaded pixel scene: with @key, the door of that
 * building (any door of the building when key->door_index is G_MAXUINT,
 * then the one nearest @near); without, the lowest door without a
 * building key (DFU's "vertically lowest dungeon door").  Fills the
 * door's engine centre and outward direction.
 */
static gboolean
find_exterior_door(
	LfWorld             *self,
	gint                 map_x,
	gint                 map_y,
	const LfBuildingKey *key,
	const gfloat        *near,
	gfloat              *out_centre,
	gfloat              *out_outward
){
	LfScene *scene;
	gfloat origin[3];
	gfloat best_score;
	gboolean found;
	guint i;

	scene = lf_overworld_get_pixel_scene(self->overworld, map_x, map_y);
	if (scene == NULL || !lf_overworld_get_pixel_scene_origin(self->overworld, map_x, map_y, origin))
		return FALSE;

	found = FALSE;
	best_score = G_MAXFLOAT;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		const LfBuildingKey *building;
		gfloat centre[3];
		gfloat outward[3];
		gfloat score;

		object = lf_scene_get_object(scene, i);
		if (lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_STATIC_DOOR)
			continue;
		building = lf_scene_object_get_building(object);
		if (key != NULL) {
			if (building == NULL || building->block_x != key->block_x ||
			    building->block_y != key->block_y || building->record != key->record)
				continue;
			if (key->door_index != G_MAXUINT && building->door_index != key->door_index)
				continue;
		} else if (building != NULL) {
			continue;
		}

		door_placement(object, origin, centre, outward);
		if (key != NULL && near != NULL) {
			gfloat dx;
			gfloat dz;

			dx = centre[0] - near[0];
			dz = centre[2] - near[2];
			score = dx * dx + dz * dz;
		} else if (key != NULL) {
			score = (gfloat)i;
		} else {
			score = centre[1];
		}
		if (score < best_score) {
			best_score = score;
			copy3(out_centre, centre);
			copy3(out_outward, outward);
			found = TRUE;
		}
	}
	return found;
}

/*
 * exterior_arrival:
 * Where an exterior arrival in a loaded map pixel puts the player
 * (before settling on the ground for the door-relative ones):
 *
 * - ORIGIN: the location's central start marker, else the pixel centre
 *   (StreamingWorld.PositionPlayerToLocation / Origin);
 * - RANDOM_START_MARKER: one of the location's start markers;
 * - DUNGEON_ENTRANCE: outside the lowest dungeon door, facing away
 *   (PositionPlayerToDungeonExit), else ORIGIN;
 * - KEEP: @keep (the old pixel-relative offset) in the new pixel.
 */
static void
exterior_arrival(
	LfWorld        *self,
	gint            map_x,
	gint            map_y,
	LfArrival       arrival,
	const gfloat   *keep,
	LfArrivalPoint *out
){
	LfScene *scene;
	gfloat centre[3];
	gfloat outward[3];
	gfloat origin[3];
	guint n;

	out->yaw = YAW_NORTH;
	switch (arrival) {
	case LF_ARRIVAL_DUNGEON_ENTRANCE:
		if (find_exterior_door(self, map_x, map_y, NULL, NULL, centre, outward)) {
			out->position[0] = centre[0] + outward[0] * DUNGEON_EXIT_DISTANCE;
			out->position[1] = centre[1];
			out->position[2] = centre[2] + outward[2] * DUNGEON_EXIT_DISTANCE;
			out->yaw = yaw_of(outward[0], outward[2]);
			settle_exterior(self, out->position);
			return;
		}
		break;

	case LF_ARRIVAL_RANDOM_START_MARKER:
		scene = lf_overworld_get_pixel_scene(self->overworld, map_x, map_y);
		n = scene != NULL ? lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START) : 0;
		if (n > 0 && lf_overworld_get_pixel_scene_origin(self->overworld, map_x, map_y, origin)) {
			gfloat marker[3];

			lf_scene_get_marker(scene, LF_SCENE_MARKER_START,
			                    (guint)g_rand_int_range(self->rand, 0, (gint32)n), marker);
			out->position[0] = origin[0] + marker[0];
			out->position[1] = origin[1] + marker[1] - LF_CAMERA_RIG_EYE_HEIGHT;
			out->position[2] = origin[2] + marker[2];
			return;
		}
		break;

	case LF_ARRIVAL_KEEP:
		if (keep != NULL) {
			lf_streaming_plan_get_map_pixel_origin(lf_overworld_get_streaming_plan(self->overworld),
			                                       map_x, map_y, origin);
			out->position[0] = origin[0] + keep[0];
			out->position[1] = origin[1] + keep[1];
			out->position[2] = origin[2] + keep[2];
			settle_exterior(self, out->position);
			return;
		}
		break;

	case LF_ARRIVAL_ORIGIN:
	default:
		break;
	}

	if (!lf_overworld_get_map_pixel_start(self->overworld, map_x, map_y, out->position))
		lf_overworld_get_start_position(self->overworld, out->position);
}

/*
 * leave_inside:
 * Drops the dungeon or interior state (scene, location, building).  The
 * return point is kept: an interior entered from another one still
 * leads back to the original street.
 */
static void
leave_inside(LfWorld *self)
{
	g_clear_object(&self->scene);
	g_clear_pointer(&self->location, lf_location_unref);
	g_clear_pointer(&self->block_name, g_free);
	g_clear_pointer(&self->custom_key, g_free);
	g_clear_pointer(&self->custom, lf_custom_dungeon_unref);
	memset(&self->interior_key, 0, sizeof(self->interior_key));
	self->building_type = -1;
	g_clear_pointer(&self->instance, g_free);
}

/*
 * arrive_exterior:
 * The common tail of every exterior arrival.  The start pixel is loaded
 * (lf_overworld_start_at_map_pixel() or the kept overworld) and the
 * inside state is gone; @arrival is in the current engine frame.
 * Attaches the collision, settles nothing more, runs the first
 * overworld update at the arrival (map pixel and location hooks, then
 * the floating origin rebase, which moves the arrival), streams the
 * whole view distance and notifies.
 */
static void
arrive_exterior(
	LfWorld              *self,
	LfSpace               previous,
	LfHookEvent          *exit_event,
	const LfArrivalPoint *arrival
){
	g_autoptr(LfHookEvent) changed = NULL;
	gfloat offset[3];

	self->space = LF_SPACE_EXTERIOR;
	if (!self->attached)
		attach_exterior(self);
	self->arrival = *arrival;
	self->has_arrival = TRUE;
	copy3(self->feet, arrival->position);
	self->has_feet = TRUE;

	/* the exit hook first, so location-enter follows dungeon-exit */
	if (exit_event != NULL)
		lf_hook_bus_emit(self->hooks, exit_event);

	if (lf_overworld_update(self->overworld, self->feet, 0.0, offset))
		apply_shift(self, offset);
	lf_overworld_load_pending(self->overworld);

	finish_transition(self, previous, NULL);
}

/*
 * start_exterior_at:
 * Makes map pixel (x, y) the loaded exterior: kept when the overworld
 * already streams around it (and it is loaded), else restarted there
 * (StreamingWorld.InitWorld).  The pixel actually used (the plan clamps
 * to the map) is returned.
 */
static gboolean
start_exterior_at(
	LfWorld  *self,
	gint     *map_x,
	gint     *map_y,
	gboolean  allow_keep,
	GError  **error
){
	gint current_x;
	gint current_y;

	if (!ensure_overworld(self, error))
		return FALSE;

	lf_overworld_get_current_map_pixel(self->overworld, &current_x, &current_y);
	if (allow_keep && current_x == *map_x && current_y == *map_y &&
	    lf_overworld_get_pixel_scene(self->overworld, *map_x, *map_y) != NULL)
		return TRUE;

	if (!lf_overworld_start_at_map_pixel(self->overworld, *map_x, *map_y, NULL, error))
		return FALSE;
	lf_overworld_get_current_map_pixel(self->overworld, map_x, map_y);
	return TRUE;
}

/* --- inside spaces --- */

/*
 * attach_scene:
 * Makes the collision world the inside scene's: its static triangles
 * and every scene object.
 */
static void
attach_scene(LfWorld *self)
{
	g_autoptr(GError) error = NULL;
	LfCollisionGeometry *geometry;
	guint i;

	if (self->attached)
		detach_exterior(self);
	else
		lf_collision_world_clear(self->collision);

	geometry = lf_scene_get_collision_geometry(self->scene);
	self->published = lf_collision_geometry_get_triangle_count(geometry);
	if (lf_collision_geometry_get_triangle_count(geometry) > 0 &&
	    !lf_collision_world_set_static(self->collision, geometry, &error)) {
		report_collision("scene static geometry", error);
		g_clear_error(&error);
	}
	for (i = 0; i < lf_scene_get_object_count(self->scene); i++) {
		if (!lf_collision_world_add_object(self->collision, lf_scene_get_object(self->scene, i),
		                                   &error)) {
			report_collision("scene object", error);
			g_clear_error(&error);
		}
	}

	/* M12 (U12.2): the space's large flats as cover (ai.prop-cover) */
	lf_prop_cover_add_scene(lf_prop_cover_get_for(self->collision), self->scene, self->assets, NULL, 0);
}

/*
 * build_options:
 * Climate texture swaps of @location; interiors always use summer (DFU
 * never passes the season to them), dungeons the clock's season.
 */
static void
build_options(
	LfWorld        *self,
	LfLocation     *location,
	gboolean        summer,
	LfBuildOptions *options
){
	LfClimateSettings climate;

	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(options, &climate,
	                              summer ? LF_CLIMATE_SEASON_SUMMER :
	                              lf_world_time_get_climate_season(self->clock));
	/* the prefab names of mod bundles follow the player's climate and the
	 * calendar season, interiors included (MeshReplacement.MakeModelKey) */
	lf_model_registry_set_climate(lf_assets_get_model_registry(self->assets), TRUE,
	                              options->climate, lf_world_time_get_season(self->clock));
	/* pack-behaviours: the material swaps of mod prefabs follow the
	 * location's climate and region and the calendar's winter */
	lf_model_registry_set_location(lf_assets_get_model_registry(self->assets), TRUE, climate.world_climate,
	                               (gint)lf_location_get_region_index(location),
	                               lf_world_time_get_season(self->clock) == LF_WORLD_SEASON_WINTER);
	options->building_tint = self->building_tint;
	options->building_tint_data = self->building_tint_data;
}

void
lf_world_set_building_tint(
	LfWorld            *self,
	LfBuildingTintFunc  func,
	gpointer            user_data
){
	g_return_if_fail(LF_IS_WORLD(self));

	self->building_tint = func;
	self->building_tint_data = user_data;
	if (self->overworld != NULL)
		lf_overworld_set_building_tint(self->overworld, func, user_data);
}

/*
 * dungeon_texture_table:
 * DaggerfallDungeon.UseLocationDungeonTextureTable for @location in the
 * `video.dungeon-textures` mode (lf_dungeon_texture_table_for_location():
 * the climate the player is in there, the dungeon's location id).
 */
static void
dungeon_texture_table(
	LfWorld    *self,
	LfLocation *location,
	gint       *out_table
){
	LfDungeonTextureMode mode;

	g_object_get(self->config, "video-dungeon-textures", &mode, NULL);
	lf_dungeon_texture_table_for_location(self->maps, location, mode, out_table);
}

/*
 * find_scene_door:
 * The static door of @scene nearest @near with model @model_id (0: any
 * static door without a building key).  Fills its centre.
 */
static gboolean
find_scene_door(
	LfScene      *scene,
	guint32       model_id,
	const gfloat *near,
	gfloat       *out_centre
){
	gfloat best;
	gboolean found;
	guint i;

	found = FALSE;
	best = G_MAXFLOAT;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		gfloat centre[3];
		gfloat outward[3];
		gfloat d;

		object = lf_scene_get_object(scene, i);
		if (lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_STATIC_DOOR)
			continue;
		if (model_id != 0 && lf_scene_object_get_model_id(object) != model_id)
			continue;
		if (model_id == 0 && lf_scene_object_get_building(object) != NULL)
			continue;
		door_placement(object, NULL, centre, outward);
		d = (centre[0] - near[0]) * (centre[0] - near[0]) +
		    (centre[2] - near[2]) * (centre[2] - near[2]);
		if (d < best) {
			best = d;
			copy3(out_centre, centre);
			found = TRUE;
		}
	}
	return found;
}

/*
 * enter_inside:
 * Commits a built dungeon or interior scene: captures the exit event of
 * the space left, swaps the state (@key, @building_type and @block_name,
 * taken over, describe an interior), rebuilds the collision, settles the
 * arrival and notifies.
 */
static void
enter_inside(
	LfWorld              *self,
	LfSpace               space,
	LfScene              *scene,
	LfLocation           *location,
	const LfBuildingKey  *key,
	gint                  building_type,
	gchar                *block_name,
	LfCustomDungeon      *custom,
	const LfArrivalPoint *eye_point
){
	g_autoptr(LfHookEvent) exit_event = NULL;
	const LfLocationSummary *summary;
	LfSpace previous;

	previous = self->space;
	exit_event = space_event(self, FALSE);
	leave_inside(self);

	/* M12 (U12.5): the instance tag of lf_world_enter_dungeon_layout() */
	self->instance = g_steal_pointer(&self->next_instance);
	self->space = space;
	/* M10 (U10.3): a custom interior's key, set before the enter hooks */
	self->custom_key = g_steal_pointer(&self->custom_pending);
	self->scene = (LfScene *)g_object_ref(scene);
	self->location = lf_location_ref(location);
	summary = lf_location_get_summary(location);
	self->map_x = summary->map_pixel_x;
	self->map_y = summary->map_pixel_y;
	if (key != NULL)
		self->interior_key = *key;
	self->building_type = building_type;
	self->block_name = block_name;
	if (custom != NULL)
		self->custom = lf_custom_dungeon_ref(custom);
	attach_scene(self);

	settle_feet(self, eye_point->position, self->arrival.position);
	self->arrival.yaw = eye_point->yaw;
	self->has_arrival = TRUE;
	copy3(self->feet, self->arrival.position);
	self->has_feet = TRUE;

	finish_transition(self, previous, exit_event);
}

/* --- GObject --- */

static void
lf_world_dispose(GObject *object)
{
	LfWorld *self;

	self = LF_WORLD(object);
	if (self->config != NULL)
		g_clear_signal_handler(&self->layouts_notify, self->config);
	if (self->overworld != NULL) {
		g_clear_signal_handler(&self->loaded_id, self->overworld);
		g_clear_signal_handler(&self->unloaded_id, self->overworld);
	}
	self->attached = FALSE;
	if (self->chunks != NULL)
		g_hash_table_remove_all(self->chunks);
	leave_inside(self);
	g_clear_object(&self->overworld);
	g_clear_object(&self->roads);
	g_clear_object(&self->collision);
	g_clear_object(&self->clock);
	g_clear_object(&self->woods);
	g_clear_object(&self->blocks);
	g_clear_object(&self->maps);
	g_clear_object(&self->assets);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	g_clear_pointer(&self->custom_funcs, g_hash_table_unref);
	g_clear_pointer(&self->custom_key, g_free);
	g_clear_pointer(&self->custom_pending, g_free);

	G_OBJECT_CLASS(lf_world_parent_class)->dispose(object);
}

static void
lf_world_finalize(GObject *object)
{
	LfWorld *self;

	self = LF_WORLD(object);
	g_hash_table_unref(self->chunks);
	g_rand_free(self->rand);
	g_free(self->instance);
	g_free(self->next_instance);
	if (self->layouts != NULL)
		layout_policy_unref(self->layouts);

	G_OBJECT_CLASS(lf_world_parent_class)->finalize(object);
}

static void
lf_world_class_init(LfWorldClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_world_dispose;
	object_class->finalize = lf_world_finalize;

	/* documented in lf-world.h (LfWorld::space-changed) */
	signals[SIGNAL_SPACE_CHANGED] = g_signal_new("space-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, LF_TYPE_SPACE, LF_TYPE_SPACE);

	/* documented in lf-world.h (LfWorld::origin-shifted) */
	signals[SIGNAL_ORIGIN_SHIFTED] = g_signal_new("origin-shifted",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 3, G_TYPE_FLOAT, G_TYPE_FLOAT, G_TYPE_FLOAT);
}

static void
lf_world_init(LfWorld *self)
{
	self->space = LF_SPACE_NONE;
	self->collision = lf_collision_world_new();
	self->chunks = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, chunk_free);
	self->building_type = -1;
}

/*
 * wod_building_name:
 * What the stand-in location of a World of Daggerfall building is
 * called: its type as the data gives it (the farms' houses are
 * residences, the docks' ships ships).
 */
static gchar *
wod_building_name(gint type)
{
	const gchar *nick;
	gchar *name;

	if (type == LF_BUILDING_TYPE_SHIP)
		return g_strdup("Ship");
	if (type == LF_BUILDING_TYPE_HOUSE_FOR_SALE ||
	    (type >= LF_BUILDING_TYPE_HOUSE1 && type <= LF_BUILDING_TYPE_HOUSE6))
		return g_strdup("Residence");
	nick = type >= 0 ? lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, type) : NULL;
	if (nick == NULL)
		return g_strdup("Building");
	name = g_strdup(nick);
	g_strdelimit(name, "-", ' ');
	name[0] = g_ascii_toupper(name[0]);
	return name;
}

/*
 * build_wod_interior:
 * LfWorldCustomInteriorFunc of the "wod" keys
 * (lf_wod_locations_make_interior_key()): the key's RMB block from
 * BLOCKS.BSA and the world-data overrides (World of Daggerfall ships its
 * farm and dock blocks as overrides), its building record.  Only the key
 * is needed, so a save made inside loads without the pixel streamed in.
 */
static LfRmbBlock *
build_wod_interior(
	LfWorld      *world,
	const gchar  *key,
	guint        *out_record,
	gchar       **out_name,
	GError      **error,
	gpointer      user_data
){
	g_autofree gchar *block_name = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	const gchar *name;
	guint record;
	guint index;
	gint type;

	(void)user_data;
	if (!lf_wod_locations_parse_interior_key(key, NULL, NULL, NULL, NULL, &block_name, &record)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "\"%s\" is not a World of Daggerfall building", key);
		return NULL;
	}
	name = block_name;
	if (!lf_blocks_file_find_block(world->blocks, name, &index)) {
		name = lf_blocks_file_check_name(world->blocks, block_name);
		if (name == NULL || !lf_blocks_file_find_block(world->blocks, name, &index)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no block %s", key, block_name);
			return NULL;
		}
	}
	block = lf_blocks_file_get_rmb(world->blocks, index, error);
	if (block == NULL)
		return NULL;
	type = lf_interior_builder_get_building_type(block, record);
	if (type < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: block %s has no building %u", key,
		            block_name, record);
		return NULL;
	}
	*out_record = record;
	if (out_name != NULL)
		*out_name = wod_building_name(type);
	return (LfRmbBlock *)g_steal_pointer(&block);
}

LfWorld *
lf_world_new(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfAssets     *assets,
	LfMapsFile   *maps,
	LfBlocksFile *blocks,
	LfWoodsFile  *woods,
	LfWorldTime  *clock
){
	LfWorld *self;
	gint seed;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);
	g_return_val_if_fail(woods == NULL || LF_IS_WOODS_FILE(woods), NULL);
	g_return_val_if_fail(LF_IS_WORLD_TIME(clock), NULL);

	self = (LfWorld *)g_object_new(LF_TYPE_WORLD, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->assets = (LfAssets *)g_object_ref(assets);
	self->maps = (LfMapsFile *)g_object_ref(maps);
	self->blocks = (LfBlocksFile *)g_object_ref(blocks);
	self->woods = woods != NULL ? (LfWoodsFile *)g_object_ref(woods) : NULL;
	self->clock = (LfWorldTime *)g_object_ref(clock);

	/* random start markers follow debug.seed like the session does */
	g_object_get(config, "debug-seed", &seed, NULL);
	self->rand = seed != 0 ? g_rand_new_with_seed((guint32)seed) : g_rand_new();

	/* smaller dungeons: the maps file asks the world's policy */
	self->layouts = layout_policy_new();
	on_smaller_dungeons(G_OBJECT(config), NULL, self);
	self->layouts_notify = g_signal_connect(config, "notify::enhancements-smaller-dungeons",
	                                        G_CALLBACK(on_smaller_dungeons), self);
	lf_maps_file_set_dungeon_layout_func(maps, world_dungeon_layout, layout_policy_ref(self->layouts),
	                                     layout_policy_unref);
	/* pack gaps: World of Daggerfall's farm and dock buildings */
	lf_world_set_custom_interior_func(self, LF_WOD_INTERIOR_PREFIX, build_wod_interior, NULL, NULL);
	return self;
}

void
lf_world_pin_dungeon_layout(
	LfWorld *self,
	guint64  uid,
	gint     region,
	gint     location
){
	LayoutPin *pin;
	guint64 *key;

	g_return_if_fail(LF_IS_WORLD(self));

	if (region < 0 || location < 0)
		return;
	pin = g_new0(LayoutPin, 1);
	pin->region = region;
	pin->location = location;
	pin->smaller = g_atomic_int_get(&self->layouts->smaller) != 0;
	key = g_new(guint64, 1);
	*key = uid;
	g_mutex_lock(&self->layouts->lock);
	/* a run keeps the state it was first bound under */
	if (!g_hash_table_contains(self->layouts->pins, key)) {
		g_hash_table_insert(self->layouts->pins, key, pin);
		key = NULL;
		pin = NULL;
	}
	g_mutex_unlock(&self->layouts->lock);
	g_free(key);
	g_free(pin);
}

void
lf_world_unpin_dungeon_layout(
	LfWorld *self,
	guint64  uid
){
	g_return_if_fail(LF_IS_WORLD(self));

	g_mutex_lock(&self->layouts->lock);
	g_hash_table_remove(self->layouts->pins, &uid);
	g_mutex_unlock(&self->layouts->lock);
}

void
lf_world_clear_dungeon_layout_pins(LfWorld *self)
{
	g_return_if_fail(LF_IS_WORLD(self));

	g_mutex_lock(&self->layouts->lock);
	g_hash_table_remove_all(self->layouts->pins);
	g_mutex_unlock(&self->layouts->lock);
}

gboolean
lf_world_take_dungeon_layout_changed(LfWorld *self)
{
	gboolean changed;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	changed = self->layout_changed;
	self->layout_changed = FALSE;
	return changed;
}

LfSpace
lf_world_get_space(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), LF_SPACE_NONE);

	return self->space;
}

/*
 * lf_world_enter_dungeon:
 * PlayerEnterExit.StartDungeonInterior (new game, teleport: start
 * marker, facing north) and TransitionDungeonInterior (walking in: the
 * enter marker, facing away from the nearest exit door).
 */
/*
 * enter_dungeon_with:
 * lf_world_enter_dungeon() with an optional layout replacing the
 * location's (M12 delves) and the instance tag the space key carries.
 */
static gboolean
enter_dungeon_with(
	LfWorld               *self,
	LfLocation            *location,
	const LfDungeonBlock  *layout,
	guint                  n_layout,
	const gchar           *instance,
	gboolean               prefer_enter_marker,
	GError               **error
){
	g_autoptr(LfScene) scene = NULL;
	LfBuildOptions options;
	LfArrivalPoint eye;
	gint table[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	gfloat door[3] = { 0.0f, 0.0f, 0.0f };
	gboolean have_marker;
	gboolean entered;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);

	if (!lf_location_has_dungeon(location)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no dungeon", lf_location_get_name(location));
		return FALSE;
	}

	/* 1. build (fallible; nothing changed yet), with the dungeon's
	 * texture table (video.dungeon-textures) */
	build_options(self, location, FALSE, &options);
	dungeon_texture_table(self, location, table);
	scene = lf_scene_new(self->assets, self->hooks);
	if (layout != NULL) {
		if (!lf_dungeon_builder_build_layout(scene, self->blocks, location, layout, n_layout, table,
		                                     &options, error))
			return FALSE;
	} else if (!lf_dungeon_builder_build(scene, self->blocks, location, table, &options, error)) {
		return FALSE;
	}

	/* 2. the marker: enter when walking in, start otherwise, either
	 * falling back to the other */
	entered = FALSE;
	have_marker = FALSE;
	if (prefer_enter_marker)
		have_marker = entered = lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, 0, eye.position);
	if (!have_marker)
		have_marker = lf_scene_get_marker(scene, LF_SCENE_MARKER_START, 0, eye.position);
	if (!have_marker && !prefer_enter_marker)
		have_marker = entered = lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, 0, eye.position);
	if (!have_marker) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "the dungeon of %s has no start or enter marker",
		            lf_location_get_name(location));
		return FALSE;
	}

	/* 3. heading: away from the nearest exit door when walking in */
	eye.yaw = YAW_NORTH;
	if (entered && find_scene_door(scene, LF_DUNGEON_EXIT_DOOR_MODEL, eye.position, door))
		eye.yaw = yaw_of(eye.position[0] - door[0], eye.position[2] - door[2]);

	/* 4. commit */
	g_free(self->next_instance);
	self->next_instance = g_strdup(instance);
	enter_inside(self, LF_SPACE_DUNGEON, scene, location, NULL, -1, NULL, NULL, &eye);
	return TRUE;
}

gboolean
lf_world_enter_dungeon(
	LfWorld     *self,
	LfLocation  *location,
	gboolean     prefer_enter_marker,
	GError     **error
){
	return enter_dungeon_with(self, location, NULL, 0, NULL, prefer_enter_marker, error);
}

/* M12 (U12.5): a dungeon built from another layout, as an instance */
gboolean
lf_world_enter_dungeon_layout(
	LfWorld               *self,
	LfLocation            *location,
	const LfDungeonBlock  *blocks,
	guint                  n_blocks,
	const gchar           *instance,
	gboolean               prefer_enter_marker,
	GError               **error
){
	guint i;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);
	g_return_val_if_fail(blocks != NULL || n_blocks == 0, FALSE);

	if (n_blocks == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an empty dungeon layout");
		return FALSE;
	}
	if (instance == NULL || instance[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a dungeon layout needs an instance tag");
		return FALSE;
	}
	for (i = 0; instance[i] != '\0'; i++)
		if (!g_ascii_isalnum(instance[i]) && instance[i] != '-') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "instance tag \"%s\": only letters, digits and '-'", instance);
			return FALSE;
		}
	return enter_dungeon_with(self, location, blocks, n_blocks, instance, prefer_enter_marker, error);
}

const gchar *
lf_world_get_instance(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->space == LF_SPACE_DUNGEON ? self->instance : NULL;
}

/*
 * capture_return_here:
 * M13 (U13.4): the way back out of a custom dungeon entered from the
 * street is where the player stood (relative to that map pixel's
 * origin, so it survives the overworld restart a load does), facing the
 * way they faced.  Entered from anywhere else there is none: the exit
 * then uses the location's dungeon entrance.
 */
static void
capture_return_here(LfWorld *self)
{
	LfStreamingPlan *plan;
	gfloat origin[3];
	gint x;
	gint y;

	if (self->space != LF_SPACE_EXTERIOR || self->overworld == NULL || !self->has_feet) {
		self->has_return = FALSE;
		return;
	}
	plan = lf_overworld_get_streaming_plan(self->overworld);
	lf_streaming_plan_engine_to_map_pixel(plan, self->feet, &x, &y);
	lf_streaming_plan_get_map_pixel_origin(plan, x, y, origin);
	self->return_x = x;
	self->return_y = y;
	self->return_offset[0] = self->feet[0] - origin[0];
	self->return_offset[1] = self->feet[1] - origin[1];
	self->return_offset[2] = self->feet[2] - origin[2];
	self->return_yaw = self->has_arrival ? self->arrival.yaw : YAW_NORTH;
	self->has_return = TRUE;
}

/*
 * lf_world_enter_custom_dungeon:
 * M13 (U13.4).  lf_world_enter_dungeon() for a layout the game made:
 * every block of @dungeon through lf_dungeon_builder_add_rdb() (the
 * location's climate and dungeon textures), the enemy markers rewritten
 * to the dungeon's roster and overrides, the arrival at the starting
 * block's enter marker (else its start marker), the way back captured
 * when entered from the street.
 */
gboolean
lf_world_enter_custom_dungeon(
	LfWorld          *self,
	LfLocation       *location,
	LfCustomDungeon  *dungeon,
	GError          **error
){
	g_autoptr(LfScene) scene = NULL;
	const LfDungeonBlock *list;
	LfBuildOptions options;
	LfArrivalPoint eye;
	gint table[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	gfloat door[3] = { 0.0f, 0.0f, 0.0f };
	gboolean entered;
	gboolean was_outside;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);
	g_return_val_if_fail(dungeon != NULL, FALSE);

	/* 1. check and build (fallible; nothing changed yet) */
	if (!lf_custom_dungeon_validate(dungeon, self->blocks, error))
		return FALSE;
	build_options(self, location, FALSE, &options);
	dungeon_texture_table(self, location, table);
	scene = lf_scene_new(self->assets, self->hooks);
	list = lf_custom_dungeon_get_blocks(dungeon, &n);
	for (i = 0; i < n; i++) {
		g_autoptr(LfRdbBlock) block = NULL;
		guint index;

		if (!lf_blocks_file_find_block(self->blocks, list[i].block_name, &index)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "custom dungeon block %s not found",
			            list[i].block_name);
			return FALSE;
		}
		block = lf_blocks_file_get_rdb(self->blocks, index, error);
		if (block == NULL)
			return FALSE;
		if (!lf_dungeon_builder_add_rdb(scene, block, list[i].x, list[i].z, list[i].is_starting_block, table,
		                                &options, error))
			return FALSE;
	}

	/* 2. the enemies: the roster and the overrides replace the markers' own */
	for (i = 0; i < lf_scene_get_spawn_count(scene); i++) {
		const LfSceneSpawn *spawn;
		gint mobile;

		spawn = lf_scene_get_spawn(scene, i);
		if (spawn->kind != LF_SPAWN_KIND_FIXED_ENEMY && spawn->kind != LF_SPAWN_KIND_RANDOM_ENEMY)
			continue;
		mobile = lf_custom_dungeon_pick_enemy(dungeon, spawn->load_id);
		if (mobile >= 0)
			lf_scene_set_spawn_enemy(scene, i, mobile);
	}

	/* 3. the arrival: walking in, the enter marker, else the start */
	entered = lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, 0, eye.position);
	if (!entered && !lf_scene_get_marker(scene, LF_SCENE_MARKER_START, 0, eye.position)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "custom dungeon %s has no start or enter marker", lf_custom_dungeon_get_tag(dungeon));
		return FALSE;
	}
	eye.yaw = YAW_NORTH;
	if (entered && find_scene_door(scene, LF_DUNGEON_EXIT_DOOR_MODEL, eye.position, door))
		eye.yaw = yaw_of(eye.position[0] - door[0], eye.position[2] - door[2]);

	/* 4. the way back while the street is still current, then commit */
	was_outside = self->space == LF_SPACE_EXTERIOR;
	if (was_outside)
		capture_return_here(self);
	else if (self->custom == NULL)
		self->has_return = FALSE;
	enter_inside(self, LF_SPACE_DUNGEON, scene, location, NULL, -1, NULL, dungeon, &eye);
	return TRUE;
}

LfCustomDungeon *
lf_world_get_custom_dungeon(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);
	return self->space == LF_SPACE_DUNGEON ? self->custom : NULL;
}

/*
 * load_rmb:
 * The RMB block at (block_x, block_y) of @location, and its checked
 * name.
 */
static LfRmbBlock *
load_rmb(
	LfWorld     *self,
	LfLocation  *location,
	guint        block_x,
	guint        block_y,
	gchar      **out_name,
	GError     **error
){
	const gchar *name;
	LfRmbBlock *block;
	LfClimateSettings settings;
	LfBuildOptions options;
	gboolean replace_ground;
	gboolean from_ship;

	if (block_x >= lf_location_get_width(location) ||
	    block_y >= lf_location_get_height(location)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no block (%u, %u); its grid is %u x %u",
		            lf_location_get_name(location), block_x, block_y,
		            lf_location_get_width(location), lf_location_get_height(location));
		return NULL;
	}

	/* the interior is entered from the block the exterior actually drew */
	lf_location_get_climate_settings(location, &settings);
	lf_build_options_from_climate(&options, &settings, LF_CLIMATE_SEASON_SUMMER);
	from_ship = self->overworld != NULL && lf_overworld_get_from_ship(self->overworld);
	lf_build_options_apply_exteriors(&options, self->config, from_ship);
	replace_ground = FALSE;
	block = NULL;
	if (!lf_dungeon_exteriors_take_block(self->blocks, location, block_x, block_y,
	                                     options.exterior_mode, options.climate, from_ship,
	                                     &block, &replace_ground, error))
		return NULL;
	if (block == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no exterior block at (%u, %u)",
		            lf_location_get_name(location), block_x, block_y);
		return NULL;
	}
	name = lf_rmb_block_get_name(block);
	*out_name = g_strdup(name != NULL ? name : "RMB");
	return block;
}

/*
 * capture_return:
 * The return point of a building entered from the exterior
 * (PlayerEnterExit.SetExteriorDoors + BuildingTransitionExteriorLogic):
 * outside the door used, facing away from it, when the door is known;
 * otherwise where the player stood.  Stored relative to the map pixel
 * so it survives an overworld restart.
 */
static void
capture_return(
	LfWorld             *self,
	LfLocation          *location,
	const LfBuildingKey *key
){
	const LfLocationSummary *summary;
	LfStreamingPlan *plan;
	gfloat centre[3];
	gfloat outward[3];
	gfloat point[3];
	gfloat origin[3];
	gfloat yaw;
	gint x;
	gint y;

	summary = lf_location_get_summary(location);
	plan = lf_overworld_get_streaming_plan(self->overworld);
	x = summary->map_pixel_x;
	y = summary->map_pixel_y;

	if (find_exterior_door(self, x, y, key, self->has_feet ? self->feet : NULL, centre, outward)) {
		/* the player activated the door from outside: their side is out */
		if (self->has_feet) {
			gfloat dx;
			gfloat dz;
			gfloat length;

			dx = self->feet[0] - centre[0];
			dz = self->feet[2] - centre[2];
			length = sqrtf(dx * dx + dz * dz);
			if (length > 1e-3f && length < DOOR_NEAR_DISTANCE) {
				outward[0] = dx / length;
				outward[2] = dz / length;
			}
		}
		point[0] = centre[0] + outward[0] * BUILDING_EXIT_DISTANCE;
		point[1] = centre[1];
		point[2] = centre[2] + outward[2] * BUILDING_EXIT_DISTANCE;
		settle_exterior(self, point);
		yaw = yaw_of(outward[0], outward[2]);
		/* M24: a point the player could not walk to from where they
		 * stood (The Bat and Wolf in Daggerfall: its door record lies
		 * inside the building, behind the face the player uses, and the
		 * point fell in a closed pen of its walls nobody could leave):
		 * back where the player stood, facing away from the door */
		if (self->has_feet && self->collision != NULL &&
		    hypotf(self->feet[0] - centre[0], self->feet[2] - centre[2]) < DOOR_NEAR_DISTANCE * 4.0f) {
			gfloat from[3];
			gfloat direction[3];
			gfloat length;

			/* a door used from near it only (a door of a neighbouring
			 * pixel's town, used from afar, keeps its own way out); at
			 * the waist, so a step or the door's sill is no wall */
			from[0] = self->feet[0];
			from[1] = self->feet[1] + 1.0f;
			from[2] = self->feet[2];
			direction[0] = point[0] - from[0];
			direction[1] = point[1] + 1.0f - from[1];
			direction[2] = point[2] - from[2];
			length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
			if (length > 1e-3f) {
				direction[0] /= length;
				direction[1] /= length;
				direction[2] /= length;
				if (lf_collision_world_raycast(self->collision, from, direction, length, NULL)) {
					copy3(point, self->feet);
					yaw = yaw_of(self->feet[0] - centre[0], self->feet[2] - centre[2]);
				}
			}
		}
	} else if (self->has_feet) {
		copy3(point, self->feet);
		yaw = self->has_arrival ? self->arrival.yaw : YAW_NORTH;
		lf_streaming_plan_engine_to_map_pixel(plan, point, &x, &y);
	} else {
		self->has_return = FALSE;
		return;
	}

	lf_streaming_plan_get_map_pixel_origin(plan, x, y, origin);
	self->return_x = x;
	self->return_y = y;
	self->return_offset[0] = point[0] - origin[0];
	self->return_offset[1] = point[1] - origin[1];
	self->return_offset[2] = point[2] - origin[2];
	self->return_yaw = yaw;
	self->has_return = TRUE;
}

/*
 * lf_world_enter_building:
 * PlayerEnterExit.TransitionInterior: lay the interior out, land on its
 * enter marker (librefall's interior builder records DFU's 199.8 enter
 * flats as start markers and the door faces as enter markers), facing
 * away from the nearest door face.
 */
gboolean
lf_world_enter_building(
	LfWorld     *self,
	LfLocation  *location,
	guint        block_x,
	guint        block_y,
	guint        record,
	gint         door_index,
	GError     **error
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autofree gchar *block_name = NULL;
	LfBuildOptions options;
	LfBuildingKey key;
	LfArrivalPoint eye;
	gfloat door[3] = { 0.0f, 0.0f, 0.0f };
	gint building_type;
	guint n_doors;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);

	/* 1. build (fallible; nothing changed yet) */
	block = load_rmb(self, location, block_x, block_y, &block_name, error);
	if (block == NULL)
		return FALSE;
	build_options(self, location, TRUE, &options);
	scene = lf_scene_new(self->assets, self->hooks);
	if (!lf_interior_builder_build(scene, block, record, &options, error))
		return FALSE;
	building_type = lf_interior_builder_get_building_type(block, record);

	/* 2. landing: the central enter flat, else the first door face */
	if (!lf_scene_get_start(scene, eye.position) &&
	    !lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, 0, eye.position)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "building %u of block %s in %s has no enter marker",
		            record, block_name, lf_location_get_name(location));
		return FALSE;
	}
	eye.yaw = YAW_NORTH;
	n_doors = lf_scene_get_marker_count(scene, LF_SCENE_MARKER_ENTER);
	/* several enter flats (a tavern's rooms upstairs): the one nearest the
	 * building's own door out (its static door), as DFU's
	 * FindClosestEnterMarker measures from the door used, not the central
	 * one (The Rat and Mug of Burgmarket Minster put the player across the
	 * house from its only door, which the walk out never reached); without
	 * a static door, the one nearest an enter flat (that measure alone put
	 * the player upstairs in The Nhej Residence of Mesehret, its enter
	 * flats on two floors, and no walk led down to Soger) */
	/* (the ground floor's: a house with a door upstairs, its outside
	 * stair the only way to it, kept the player from its people below:
	 * Soger in The Nhej Residence of Mesehret) */
	if (n_doors > 0 && lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START) > 1) {
		gfloat best_start = G_MAXFLOAT;
		gfloat lowest = G_MAXFLOAT;
		guint s;

		for (s = 0; s < lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START); s++) {
			gfloat start[3];

			lf_scene_get_marker(scene, LF_SCENE_MARKER_START, s, start);
			lowest = MIN(lowest, start[1]);
		}
		for (s = 0; s < lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START); s++) {
			LfSceneObject *out_door;
			gfloat start[3];
			gfloat centre[3];

			lf_scene_get_marker(scene, LF_SCENE_MARKER_START, s, start);
			if (start[1] > lowest + ARRIVAL_FLOOR_SLACK)
				continue;
			out_door = lf_scene_find_closest_static_door(scene, start, -1);
			if (out_door != NULL && lf_scene_object_get_static_door_world(out_door, centre, NULL)) {
				gfloat d = (centre[0] - start[0]) * (centre[0] - start[0]) +
				           (centre[1] - start[1]) * (centre[1] - start[1]) +
				           (centre[2] - start[2]) * (centre[2] - start[2]);

				if (d < best_start) {
					best_start = d;
					copy3(eye.position, start);
				}
				continue;
			}
			for (i = 0; i < n_doors; i++) {
				gfloat marker[3];
				gfloat d;

				lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, i, marker);
				d = (marker[0] - start[0]) * (marker[0] - start[0]) +
				    (marker[1] - start[1]) * (marker[1] - start[1]) +
				    (marker[2] - start[2]) * (marker[2] - start[2]);
				if (d < best_start) {
					best_start = d;
					copy3(eye.position, start);
				}
			}
		}
	}
	if (n_doors > 0) {
		gfloat best;

		best = G_MAXFLOAT;
		for (i = 0; i < n_doors; i++) {
			gfloat marker[3];
			gfloat d;

			lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, i, marker);
			d = (marker[0] - eye.position[0]) * (marker[0] - eye.position[0]) +
			    (marker[2] - eye.position[2]) * (marker[2] - eye.position[2]);
			if (d < best) {
				best = d;
				copy3(door, marker);
			}
		}
		eye.yaw = yaw_of(eye.position[0] - door[0], eye.position[2] - door[2]);
	}

	/* 3. the way back, while the street is still the current space */
	key.block_x = block_x;
	key.block_y = block_y;
	key.record = record;
	key.door_index = door_index >= 0 ? (guint)door_index : G_MAXUINT;
	if (self->space == LF_SPACE_EXTERIOR)
		capture_return(self, location, &key);
	else if (self->space != LF_SPACE_INTERIOR)
		self->has_return = FALSE;

	/* 4. commit (an unknown door reports door index 0) */
	if (door_index < 0)
		key.door_index = 0;
	enter_inside(self, LF_SPACE_INTERIOR, scene, location, &key, building_type,
	             (gchar *)g_steal_pointer(&block_name), NULL, &eye);
	return TRUE;
}

/*
 * lf_world_exit_interior:
 * BuildingTransitionExteriorLogic (back to the return point) and
 * DungeonTransitionExteriorLogic (to the dungeon entrance; the exterior
 * is started there when it was never loaded or streams elsewhere).
 */
gboolean
lf_world_exit_interior(
	LfWorld  *self,
	GError  **error
){
	g_autoptr(LfHookEvent) exit_event = NULL;
	g_autoptr(LfLocation) location = NULL;
	const LfLocationSummary *summary;
	LfArrivalPoint arrival;
	LfSpace previous;
	gboolean custom;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	if (self->space != LF_SPACE_DUNGEON && self->space != LF_SPACE_INTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the player is not inside (space %s)",
		            lf_enum_to_nick(LF_TYPE_SPACE, (gint)self->space));
		return FALSE;
	}

	/* 1. the target pixel; load it (fallible; the inside space stays) */
	location = lf_location_ref(self->location);
	summary = lf_location_get_summary(location);
	custom = self->custom != NULL && self->has_return;
	if ((self->space == LF_SPACE_INTERIOR || custom) && self->has_return) {
		map_x = self->return_x;
		map_y = self->return_y;
	} else {
		map_x = summary->map_pixel_x;
		map_y = summary->map_pixel_y;
	}
	if (!start_exterior_at(self, &map_x, &map_y, TRUE, error))
		return FALSE;

	/* 2. the space left */
	previous = self->space;
	exit_event = space_event(self, FALSE);
	leave_inside(self);

	/* 3. the arrival, with the exterior collision attached */
	self->space = LF_SPACE_EXTERIOR;
	attach_exterior(self);
	if ((previous == LF_SPACE_INTERIOR || custom) && self->has_return) {
		gfloat origin[3];

		lf_streaming_plan_get_map_pixel_origin(lf_overworld_get_streaming_plan(self->overworld),
		                                       map_x, map_y, origin);
		arrival.position[0] = origin[0] + self->return_offset[0];
		arrival.position[1] = origin[1] + self->return_offset[1];
		arrival.position[2] = origin[2] + self->return_offset[2];
		arrival.yaw = self->return_yaw;
	} else if (previous == LF_SPACE_DUNGEON) {
		exterior_arrival(self, map_x, map_y, LF_ARRIVAL_DUNGEON_ENTRANCE, NULL, &arrival);
	} else {
		exterior_arrival(self, map_x, map_y, LF_ARRIVAL_ORIGIN, NULL, &arrival);
	}
	self->has_return = FALSE;

	arrive_exterior(self, previous, exit_event, &arrival);
	return TRUE;
}

/*
 * lf_world_teleport_map_pixel:
 * StreamingWorld.TeleportToCoordinates: always a fresh start at the
 * pixel (InitWorld), then the reposition method.
 */
gboolean
lf_world_teleport_map_pixel(
	LfWorld    *self,
	gint        map_x,
	gint        map_y,
	LfArrival   arrival,
	GError    **error
){
	g_autoptr(LfHookEvent) exit_event = NULL;
	LfArrivalPoint point;
	LfSpace previous;
	gfloat keep[3];
	gboolean have_keep;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	/* KEEP: the offset inside the current exterior pixel */
	have_keep = FALSE;
	if (arrival == LF_ARRIVAL_KEEP && self->space == LF_SPACE_EXTERIOR && self->has_feet) {
		LfStreamingPlan *plan;
		gfloat origin[3];
		gint x;
		gint y;

		plan = lf_overworld_get_streaming_plan(self->overworld);
		lf_streaming_plan_engine_to_map_pixel(plan, self->feet, &x, &y);
		lf_streaming_plan_get_map_pixel_origin(plan, x, y, origin);
		keep[0] = self->feet[0] - origin[0];
		keep[1] = self->feet[1] - origin[1];
		keep[2] = self->feet[2] - origin[2];
		have_keep = TRUE;
	}

	/* 1. restart the exterior there (fallible) */
	if (!start_exterior_at(self, &map_x, &map_y, FALSE, error))
		return FALSE;

	/* 2. the space left (an exterior teleport leaves nothing) */
	previous = self->space;
	exit_event = space_event(self, FALSE);
	leave_inside(self);
	self->has_return = FALSE;

	/* 3. arrival with the exterior collision attached */
	self->space = LF_SPACE_EXTERIOR;
	attach_exterior(self);
	exterior_arrival(self, map_x, map_y, arrival, have_keep ? keep : NULL, &point);
	arrive_exterior(self, previous, exit_event, &point);
	return TRUE;
}

gboolean
lf_world_update(
	LfWorld      *self,
	const gfloat *player_feet,
	gdouble       delta,
	gfloat       *out_offset
){
	gfloat offset[3];
	gboolean moved;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(player_feet != NULL, FALSE);

	offset[0] = offset[1] = offset[2] = 0.0f;
	moved = FALSE;
	if (self->space != LF_SPACE_NONE) {
		copy3(self->feet, player_feet);
		self->has_feet = TRUE;
	}

	switch (self->space) {
	case LF_SPACE_EXTERIOR:
		/* streaming only outside: it is suppressed while inside */
		moved = lf_overworld_update(self->overworld, player_feet, MAX(delta, 0.0), offset);
		if (moved)
			apply_shift(self, offset);
		break;
	case LF_SPACE_DUNGEON:
	case LF_SPACE_INTERIOR:
		/* pack-finish: a mill's roller turns by the clock's hour */
		if (self->clock != NULL) {
			lf_scene_set_hour(self->scene, lf_world_time_get_hour(self->clock));
			/* pack-behaviours: what exists in winter only follows the calendar */
			lf_scene_set_season(self->scene, lf_world_time_get_season(self->clock));
		}
		lf_scene_update(self->scene, (gfloat)MAX(delta, 0.0));
		break;
	case LF_SPACE_NONE:
	default:
		break;
	}
	sync_late_collision(self);

	if (out_offset != NULL)
		copy3(out_offset, offset);
	return moved;
}

gboolean
lf_world_get_arrival(
	LfWorld        *self,
	LfArrivalPoint *out
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (!self->has_arrival) {
		memset(out, 0, sizeof(*out));
		return FALSE;
	}
	*out = self->arrival;
	return TRUE;
}

LfScene *
lf_world_get_scene(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->scene;
}

void
lf_world_set_roads(
	LfWorld       *self,
	LfRoadNetwork *roads
){
	g_return_if_fail(LF_IS_WORLD(self));
	g_return_if_fail(roads == NULL || LF_IS_ROAD_NETWORK(roads));

	if (roads != NULL)
		g_object_ref(roads);
	g_clear_object(&self->roads);
	self->roads = roads;
	if (self->overworld != NULL)
		lf_terrain_sampler_set_roads(lf_overworld_get_sampler(self->overworld), roads);
}

LfWoodsFile *
lf_world_get_woods(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);
	return self->woods;
}

LfRoadNetwork *
lf_world_get_roads(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);
	return self->roads;
}

LfOverworld *
lf_world_get_overworld(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->overworld;
}

LfCollisionWorld *
lf_world_get_collision(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->collision;
}

LfLocation *
lf_world_get_location(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	if (self->space == LF_SPACE_EXTERIOR)
		return lf_overworld_get_current_location(self->overworld);
	return self->location;
}

gboolean
lf_world_get_interior(
	LfWorld       *self,
	LfBuildingKey *out_key,
	gint          *out_building_type
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	if (self->space != LF_SPACE_INTERIOR) {
		if (out_key != NULL)
			memset(out_key, 0, sizeof(*out_key));
		if (out_building_type != NULL)
			*out_building_type = -1;
		return FALSE;
	}
	if (out_key != NULL)
		*out_key = self->interior_key;
	if (out_building_type != NULL)
		*out_building_type = self->building_type;
	return TRUE;
}

const gchar *
lf_world_get_block_name(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->space == LF_SPACE_INTERIOR || self->space == LF_SPACE_DUNGEON ? self->block_name : NULL;
}

gboolean
lf_world_get_map_pixel(
	LfWorld *self,
	gint    *map_x,
	gint    *map_y
){
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	x = 0;
	y = 0;
	if (self->space == LF_SPACE_EXTERIOR) {
		lf_overworld_get_current_map_pixel(self->overworld, &x, &y);
	} else if (self->space != LF_SPACE_NONE) {
		x = self->map_x;
		y = self->map_y;
	}
	if (map_x != NULL)
		*map_x = x;
	if (map_y != NULL)
		*map_y = y;
	return self->space != LF_SPACE_NONE;
}

LfSceneObject *
lf_world_find_object(
	LfWorld *self,
	guint64  load_id
){
	g_autoptr(GArray) pixels = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	if (self->scene != NULL)
		return lf_scene_find_object(self->scene, load_id);
	if (self->space != LF_SPACE_EXTERIOR)
		return NULL;

	/* the real objects of the loaded pixel scenes, never the proxies */
	pixels = lf_overworld_list_pixels(self->overworld);
	for (i = 0; i < pixels->len; i++) {
		LfScene *scene;
		LfSceneObject *object;
		LfMapPixel *p;

		p = &g_array_index(pixels, LfMapPixel, i);
		scene = lf_overworld_get_pixel_scene(self->overworld, p->x, p->y);
		object = scene != NULL ? lf_scene_find_object(scene, load_id) : NULL;
		if (object != NULL)
			return object;
	}
	return NULL;
}

LfWorldTime *
lf_world_get_clock(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->clock;
}

LfConfig *
lf_world_get_config(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->config;
}

LfMapsFile *
lf_world_get_maps(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->maps;
}

LfBlocksFile *
lf_world_get_blocks(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->blocks;
}

/* ------------------------------------------------------------------ */
/* M3 contract (U3.0): persistence                                      */

/*
 * lf_world_get_space_key:
 * Implemented by the contract: the per-space records of the entity
 * manager, the loot system and the action system all key on it, so its
 * spelling is frozen (saves store it).
 */
gchar *
lf_world_get_space_key(LfWorld *self)
{
	LfBuildingKey key;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	switch (self->space) {
	case LF_SPACE_EXTERIOR:
		return g_strdup("exterior");
	case LF_SPACE_DUNGEON:
		lf_world_get_map_pixel(self, &map_x, &map_y);
		/* M12 (U12.5): an instance keeps records of its own */
		if (self->instance != NULL)
			return g_strdup_printf("dungeon:%d,%d:%s", map_x, map_y, self->instance);
		/* M13 (U13.4): a custom dungeon at the same pixel is its own space */
		if (self->custom != NULL)
			return g_strdup_printf("dungeon:%d,%d:%s", map_x, map_y, lf_custom_dungeon_get_tag(self->custom));
		return g_strdup_printf("dungeon:%d,%d", map_x, map_y);
	case LF_SPACE_INTERIOR:
		if (self->custom_key != NULL)
			return g_strdup_printf("interior:custom:%s", self->custom_key);
		lf_world_get_map_pixel(self, &map_x, &map_y);
		memset(&key, 0, sizeof(key));
		lf_world_get_interior(self, &key, NULL);
		return g_strdup_printf("interior:%d,%d:%u,%u:%u", map_x, map_y,
		                       key.block_x, key.block_y, key.record);
	case LF_SPACE_NONE:
	default:
		return g_strdup("none");
	}
}

/*
 * lf_world_save_state:
 * U3.6 (save).  The space and where it is: map pixel, the interior's
 * building key, the location's names (informational: the save window
 * shows them) and the interior's way back out, which is relative to a
 * map pixel origin and so survives the overworld restart a load does.
 */
GVariant *
lf_world_save_state(LfWorld *self)
{
	GVariantDict dict;
	g_autofree gchar *key = NULL;
	LfLocation *location;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "space", "s", lf_enum_to_nick(LF_TYPE_SPACE, (gint)self->space));
	key = lf_world_get_space_key(self);
	g_variant_dict_insert(&dict, "space-key", "s", key);

	/* where: the map pixel and the location's names */
	if (lf_world_get_map_pixel(self, &map_x, &map_y)) {
		g_variant_dict_insert(&dict, "map-x", "i", (gint32)map_x);
		g_variant_dict_insert(&dict, "map-y", "i", (gint32)map_y);
	}
	location = lf_world_get_location(self);
	if (location != NULL) {
		g_variant_dict_insert(&dict, "location-name", "s", lf_location_get_name(location));
		g_variant_dict_insert(&dict, "region-name", "s", lf_location_get_region_name(location));
	}

	/* smaller dungeons: the layout the player is in, the quests' pins */
	if (self->space == LF_SPACE_DUNGEON && location != NULL)
		g_variant_dict_insert(&dict, "dungeon-smaller", "b",
		                      lf_location_get_dungeon_layout_replaced(location));
	{
		GVariantBuilder pins;
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		g_variant_builder_init(&pins, G_VARIANT_TYPE("a(tiib)"));
		g_mutex_lock(&self->layouts->lock);
		g_hash_table_iter_init(&iter, self->layouts->pins);
		while (g_hash_table_iter_next(&iter, &key, &value)) {
			const LayoutPin *pin;

			pin = (const LayoutPin *)value;
			g_variant_builder_add(&pins, "(tiib)", *(guint64 *)key, (gint32)pin->region,
			                      (gint32)pin->location, pin->smaller);
		}
		g_mutex_unlock(&self->layouts->lock);
		g_variant_dict_insert_value(&dict, "layout-pins", g_variant_builder_end(&pins));
	}

	/* the interior's building */
	if (self->space == LF_SPACE_INTERIOR) {
		g_variant_dict_insert(&dict, "block-x", "i", (gint32)self->interior_key.block_x);
		g_variant_dict_insert(&dict, "block-y", "i", (gint32)self->interior_key.block_y);
		g_variant_dict_insert(&dict, "record", "i", (gint32)self->interior_key.record);
		g_variant_dict_insert(&dict, "door-index", "i",
		                      self->interior_key.door_index == G_MAXUINT ? (gint32)-1 :
		                      (gint32)self->interior_key.door_index);
		g_variant_dict_insert(&dict, "building-type", "i", (gint32)self->building_type);
		if (self->block_name != NULL)
			g_variant_dict_insert(&dict, "block-name", "s", self->block_name);
		/* M10 (U10.3): rebuilt by its owner's function on load */
		if (self->custom_key != NULL)
			g_variant_dict_insert(&dict, "custom-interior", "s", self->custom_key);
	}

	/* M13 (U13.4): the custom dungeon the player is in (world version 2) */
	if (self->space == LF_SPACE_DUNGEON && self->custom != NULL) {
		g_autoptr(GVariant) described = NULL;

		described = lf_custom_dungeon_to_variant(self->custom);
		g_variant_dict_insert_value(&dict, "custom-dungeon", described);
	}

	/* the way back out of an interior or a custom dungeon */
	g_variant_dict_insert(&dict, "has-return", "b", self->has_return);
	if (self->has_return) {
		g_variant_dict_insert(&dict, "return-map-x", "i", (gint32)self->return_x);
		g_variant_dict_insert(&dict, "return-map-y", "i", (gint32)self->return_y);
		g_variant_dict_insert(&dict, "return-x", "d", (gdouble)self->return_offset[0]);
		g_variant_dict_insert(&dict, "return-y", "d", (gdouble)self->return_offset[1]);
		g_variant_dict_insert(&dict, "return-z", "d", (gdouble)self->return_offset[2]);
		g_variant_dict_insert(&dict, "return-yaw", "d", (gdouble)self->return_yaw);
	}
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* an integer field of a world state, or INVALID_DATA naming it */
static gboolean
state_int(
	GVariantDict  *dict,
	const gchar   *key,
	gint32        *out,
	GError       **error
){
	if (g_variant_dict_lookup(dict, key, "i", out))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "world state: \"%s\" is missing or not an int32", key);
	return FALSE;
}

/* a double field of a world state, or INVALID_DATA naming it */
static gboolean
state_double(
	GVariantDict  *dict,
	const gchar   *key,
	gdouble       *out,
	GError       **error
){
	if (g_variant_dict_lookup(dict, key, "d", out) && isfinite(*out))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "world state: \"%s\" is missing or not a finite double", key);
	return FALSE;
}

/* the location at a map pixel (the dungeon or the interior's town) */
static LfLocation *
location_at(
	LfWorld  *self,
	gint      map_x,
	gint      map_y,
	GError  **error
){
	guint region;
	guint index;

	if (!lf_maps_file_find_location_at_map_pixel(self->maps, map_x, map_y, &region, &index, error))
		return NULL;
	return lf_maps_file_get_location(self->maps, region, index, error);
}

/*
 * lf_world_restore_state:
 * U3.6 (save).  Everything is read and checked first (the space, its
 * fields, the location at the map pixel, the return point); then the
 * space is entered through the normal transition, which is itself
 * all-or-nothing, so a failure at any point leaves the world as it was.
 * Inside spaces are always entered at their start marker: the caller
 * moves the player to the saved position afterwards.  The return point
 * is replaced last, since entering a building from the street would
 * have captured a new one.
 */
gboolean
lf_world_restore_state(
	LfWorld   *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfCustomDungeon) custom = NULL;
	GVariantDict dict;
	const gchar *nick;
	gint space;
	gint32 map_x;
	gint32 map_y;
	gint32 block_x;
	gint32 block_y;
	gint32 record;
	gint32 door_index;
	gboolean has_return;
	gint32 return_map[2];
	gdouble return_point[4];
	GHashTable *saved_pins;
	GHashTable *old_pins;
	gboolean was_smaller;
	gint saved_smaller;
	gboolean ok;
	const gchar *custom_interior;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "world state: expected a{sv}, got %s", g_variant_get_type_string(state));
		return FALSE;
	}

	/* --- 1. read and check everything --- */
	g_variant_dict_init(&dict, state);
	ok = FALSE;
	saved_pins = NULL;
	old_pins = NULL;
	saved_smaller = -1;
	block_x = block_y = record = 0;
	door_index = -1;
	has_return = FALSE;
	return_map[0] = return_map[1] = 0;
	memset(return_point, 0, sizeof(return_point));

	if (!g_variant_dict_lookup(&dict, "space", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_SPACE, nick, &space)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "world state: \"space\" is missing or not a space name");
		goto out;
	}
	if (space == LF_SPACE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "world state: the space \"none\" cannot be entered");
		goto out;
	}
	if (!state_int(&dict, "map-x", &map_x, error) || !state_int(&dict, "map-y", &map_y, error))
		goto out;
	if (space == LF_SPACE_INTERIOR) {
		if (!state_int(&dict, "block-x", &block_x, error) ||
		    !state_int(&dict, "block-y", &block_y, error) ||
		    !state_int(&dict, "record", &record, error))
			goto out;
		if (block_x < 0 || block_y < 0 || record < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "world state: building (%d, %d) record %d is out of range",
			            block_x, block_y, record);
			goto out;
		}
		if (!g_variant_dict_lookup(&dict, "door-index", "i", &door_index))
			door_index = -1;
	}
	custom_interior = NULL;
	if (space == LF_SPACE_INTERIOR)
		(void)g_variant_dict_lookup(&dict, "custom-interior", "&s", &custom_interior);
	/* M13 (U13.4): a custom dungeon comes back from its own description */
	if (space == LF_SPACE_DUNGEON) {
		g_autoptr(GVariant) described = NULL;

		described = g_variant_dict_lookup_value(&dict, "custom-dungeon", G_VARIANT_TYPE_VARDICT);
		if (described != NULL) {
			custom = lf_custom_dungeon_new_from_variant(described, error);
			if (custom == NULL)
				goto out;
		}
	}
	if (!g_variant_dict_lookup(&dict, "has-return", "b", &has_return))
		has_return = FALSE;
	if (has_return && (space == LF_SPACE_INTERIOR || custom != NULL)) {
		if (!state_int(&dict, "return-map-x", &return_map[0], error) ||
		    !state_int(&dict, "return-map-y", &return_map[1], error) ||
		    !state_double(&dict, "return-x", &return_point[0], error) ||
		    !state_double(&dict, "return-y", &return_point[1], error) ||
		    !state_double(&dict, "return-z", &return_point[2], error) ||
		    !state_double(&dict, "return-yaw", &return_point[3], error))
			goto out;
	}
	/* the quests' layout pins go in before the saved location is read
	 * (they decide its layout); a failure below puts the old ones back.
	 * A state without pins (a Recall anchor) leaves the current ones. */
	{
		g_autoptr(GVariant) pins = NULL;

		pins = g_variant_dict_lookup_value(&dict, "layout-pins", G_VARIANT_TYPE("a(tiib)"));
		if (pins != NULL) {
			GVariantIter iter;
			guint64 uid;
			gint32 region;
			gint32 index;
			gboolean smaller;

			saved_pins = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
			g_variant_iter_init(&iter, pins);
			while (g_variant_iter_next(&iter, "(tiib)", &uid, &region, &index, &smaller)) {
				LayoutPin *pin;
				guint64 *key;

				if (region < 0 || index < 0)
					continue;
				pin = g_new0(LayoutPin, 1);
				pin->region = region;
				pin->location = index;
				pin->smaller = smaller;
				key = g_new(guint64, 1);
				*key = uid;
				g_hash_table_replace(saved_pins, key, pin);
			}
			g_mutex_lock(&self->layouts->lock);
			old_pins = self->layouts->pins;
			self->layouts->pins = saved_pins;
			saved_pins = NULL;
			g_mutex_unlock(&self->layouts->lock);
		}
	}
	if (g_variant_dict_lookup(&dict, "dungeon-smaller", "b", &was_smaller))
		saved_smaller = was_smaller ? 1 : 0;

	if (space != LF_SPACE_EXTERIOR && custom_interior == NULL) {
		location = location_at(self, map_x, map_y, error);
		if (location == NULL)
			goto out;
	}

	/* --- 2. the transition (all-or-nothing itself) --- */
	switch (space) {
	case LF_SPACE_EXTERIOR:
		ok = lf_world_teleport_map_pixel(self, map_x, map_y, LF_ARRIVAL_ORIGIN, error);
		break;
	case LF_SPACE_DUNGEON:
		ok = custom != NULL ? lf_world_enter_custom_dungeon(self, location, custom, error)
		                    : lf_world_enter_dungeon(self, location, FALSE, error);
		break;
	case LF_SPACE_INTERIOR:
		if (custom_interior != NULL)
			ok = lf_world_enter_custom_interior(self, custom_interior, error);
		else
			ok = lf_world_enter_building(self, location, (guint)block_x, (guint)block_y,
			                             (guint)record, door_index, error);
		break;
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "world state: unknown space %d", space);
		break;
	}
	if (!ok)
		goto out;

	/*
	 * DFU SerializablePlayer: saved in a dungeon whose layout the
	 * smaller-dungeons setting has changed since; the caller keeps the
	 * player at the start marker instead of the saved position
	 * (lf_world_take_dungeon_layout_changed()).
	 */
	self->layout_changed = space == LF_SPACE_DUNGEON && custom == NULL && saved_smaller >= 0 &&
	                       (saved_smaller == 1) != lf_location_get_dungeon_layout_replaced(location);

	/* --- 3. the way back out, as saved --- */
	self->has_return = has_return && (space == LF_SPACE_INTERIOR || custom != NULL);
	if (self->has_return) {
		self->return_x = return_map[0];
		self->return_y = return_map[1];
		self->return_offset[0] = (gfloat)return_point[0];
		self->return_offset[1] = (gfloat)return_point[1];
		self->return_offset[2] = (gfloat)return_point[2];
		self->return_yaw = (gfloat)return_point[3];
	}

out:
	/* the pins as they were when the restore failed, else the old ones go */
	if (old_pins != NULL) {
		if (!ok) {
			g_mutex_lock(&self->layouts->lock);
			saved_pins = self->layouts->pins;
			self->layouts->pins = old_pins;
			g_mutex_unlock(&self->layouts->lock);
			old_pins = NULL;
		}
		if (old_pins != NULL)
			g_hash_table_unref(old_pins);
	}
	if (saved_pins != NULL)
		g_hash_table_unref(saved_pins);
	g_variant_dict_clear(&dict);
	return ok;
}

/* --- M10 (U10.3): interiors built by their owners --- */

void
lf_world_set_custom_interior_func(
	LfWorld                    *self,
	const gchar                *prefix,
	LfWorldCustomInteriorFunc   func,
	gpointer                    user_data,
	GDestroyNotify              destroy
){
	CustomInterior *custom;

	g_return_if_fail(LF_IS_WORLD(self));
	g_return_if_fail(prefix != NULL && prefix[0] != '\0' && strchr(prefix, ':') == NULL);

	if (self->custom_funcs == NULL)
		self->custom_funcs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
		                                           custom_interior_free);
	if (func == NULL) {
		g_hash_table_remove(self->custom_funcs, prefix);
		if (destroy != NULL)
			destroy(user_data);
		return;
	}
	custom = g_new0(CustomInterior, 1);
	custom->func = func;
	custom->data = user_data;
	custom->destroy = destroy;
	g_hash_table_replace(self->custom_funcs, g_strdup(prefix), custom);
}

/* a location of no map: @name at the player's pixel, its region's */
static LfLocation *
stand_in_location(
	LfWorld     *self,
	const gchar *name,
	gint         map_x,
	gint         map_y
){
	LfLocation *location;
	gint region;

	location = lf_location_new_private();
	location->name = g_strdup(name);
	location->exterior_name = g_strdup(name);
	region = self->maps != NULL ? lf_maps_file_get_region_for_map_pixel(self->maps, map_x, map_y) : -1;
	location->region_index = region >= 0 ? (guint)region : 0;
	location->summary.map_pixel_x = map_x;
	location->summary.map_pixel_y = map_y;
	location->summary.location_type = LF_LOCATION_TYPE_HOME_POOR;
	/* the pixel's climate (a World of Daggerfall farm's interior textures) */
	if (self->maps != NULL) {
		gint climate;

		climate = lf_maps_file_get_climate_index(self->maps, map_x, map_y);
		if (climate >= 0)
			location->climate = climate;
	}
	lf_location_fix_pointers(location);
	return location;
}

/*
 * custom_options:
 * The build options of a custom interior whose key names a map pixel (a
 * World of Daggerfall building): that pixel's climate, as a town's
 * interiors take their location's.  FALSE for the others (they build
 * with the defaults, as before).
 */
static gboolean
custom_options(
	LfWorld        *self,
	const gchar    *key,
	LfBuildOptions *options
){
	g_autoptr(LfLocation) location = NULL;
	gint map_x;
	gint map_y;

	if (!lf_wod_locations_parse_interior_key(key, &map_x, &map_y, NULL, NULL, NULL, NULL))
		return FALSE;
	location = stand_in_location(self, "", map_x, map_y);
	build_options(self, location, TRUE, options);
	return TRUE;
}

/*
 * lf_world_enter_custom_interior:
 * The owner's function lays out the block; the landing is the
 * interior's start (or first door) facing away from the door, as for a
 * building; from the exterior the way back is where the player stands.
 */
gboolean
lf_world_enter_custom_interior(
	LfWorld      *self,
	const gchar  *key,
	GError      **error
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *prefix = NULL;
	g_autofree gchar *name = NULL;
	CustomInterior *custom;
	LfBuildingKey building;
	LfBuildOptions options;
	LfArrivalPoint eye;
	const gchar *colon;
	gfloat door[3];
	guint record;
	guint n_doors;
	guint i;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* 1. the owner builds the block (fallible; nothing changed yet) */
	colon = strchr(key, ':');
	prefix = colon != NULL ? g_strndup(key, (gsize)(colon - key)) : g_strdup(key);
	custom = self->custom_funcs != NULL ?
	         (CustomInterior *)g_hash_table_lookup(self->custom_funcs, prefix) : NULL;
	if (custom == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no interior is built for \"%s\"", key);
		return FALSE;
	}
	record = 0;
	block = custom->func(self, key, &record, &name, error, custom->data);
	if (block == NULL)
		return FALSE;
	scene = lf_scene_new(self->assets, self->hooks);
	if (!lf_interior_builder_build(scene, block, record,
	                               custom_options(self, key, &options) ? &options : NULL, error))
		return FALSE;
	if (!lf_scene_get_start(scene, eye.position) &&
	    !lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, 0, eye.position)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the interior \"%s\" has no enter marker", key);
		return FALSE;
	}
	eye.yaw = YAW_NORTH;
	copy3(door, eye.position);
	n_doors = lf_scene_get_marker_count(scene, LF_SCENE_MARKER_ENTER);
	if (n_doors > 0) {
		gfloat best;

		best = G_MAXFLOAT;
		for (i = 0; i < n_doors; i++) {
			gfloat marker[3];
			gfloat d;

			lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, i, marker);
			d = (marker[0] - eye.position[0]) * (marker[0] - eye.position[0]) +
			    (marker[2] - eye.position[2]) * (marker[2] - eye.position[2]);
			if (d < best) {
				best = d;
				copy3(door, marker);
			}
		}
		eye.yaw = yaw_of(eye.position[0] - door[0], eye.position[2] - door[2]);
	}

	/* 2. the way back: where the player stands outside */
	if (!lf_world_get_map_pixel(self, &map_x, &map_y)) {
		map_x = 0;
		map_y = 0;
	}
	if (self->space == LF_SPACE_EXTERIOR && self->overworld != NULL && self->has_feet) {
		LfStreamingPlan *plan;
		gfloat origin[3];

		plan = lf_overworld_get_streaming_plan(self->overworld);
		lf_streaming_plan_engine_to_map_pixel(plan, self->feet, &map_x, &map_y);
		lf_streaming_plan_get_map_pixel_origin(plan, map_x, map_y, origin);
		self->return_x = map_x;
		self->return_y = map_y;
		self->return_offset[0] = self->feet[0] - origin[0];
		self->return_offset[1] = self->feet[1] - origin[1];
		self->return_offset[2] = self->feet[2] - origin[2];
		self->return_yaw = self->has_arrival ? self->arrival.yaw : YAW_NORTH;
		self->has_return = TRUE;
	} else if (self->space == LF_SPACE_DUNGEON) {
		self->has_return = FALSE;
	}

	/* 3. commit: no building of any map */
	location = stand_in_location(self, name != NULL ? name : prefix, map_x, map_y);
	memset(&building, 0, sizeof(building));
	g_free(self->custom_pending);
	self->custom_pending = g_strdup(key);
	enter_inside(self, LF_SPACE_INTERIOR, scene, location, &building, -1, NULL, NULL, &eye);
	return TRUE;
}

const gchar *
lf_world_get_custom_interior(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->space == LF_SPACE_INTERIOR ? self->custom_key : NULL;
}
