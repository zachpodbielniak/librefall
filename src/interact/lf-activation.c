/*
 * lf-activation.c - what the player's "activate" does
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U2.5 (interaction).  Ports Daggerfall Unity's PlayerActivate (ray,
 * reach distances, action door / action / static door dispatch) and
 * DaggerfallLadder.ClimbLadder.
 *
 * Daggerfall Unity: Copyright (C) 2009-2023 Daggerfall Workshop,
 * MIT License (http://www.opensource.org/licenses/mit-license.php).
 * Original author Gavin Clayton, contributors Allofich, Numidium,
 * TheLacus and others; see docs/licenses.org.
 *
 * Differences from DFU: one target per activation (DFU runs every
 * matching check on the hit object); info mode only describes (the
 * contract's choice); the activate hook runs first and can consume the
 * whole activation; greetings and quest resources come with later
 * milestones.
 *
 * The building door block (use_static_door()'s locks and the steal mode
 * of use_action_door()) is U6.6's (m6-crime): locked buildings, lock
 * picking and breaking in go through lf_crime_building_door() and
 * lf_crime_pick_action_door() (src/crime/lf-crime-system.c, DFU
 * PlayerActivate.ActivateStaticDoor and DaggerfallActionDoor.AttemptLockpicking).
 */

#include "librefall.h"
#include "crime/lf-crime-private.h"

#include <math.h>
#include <string.h>

struct _LfActivation {
	GObject                  parent_instance;

	LfConfig                *config;   /* owned */
	LfHookBus               *hooks;    /* owned */
	LfWorld                 *world;    /* owned */
	LfActionSystem          *actions;  /* owned */
	LfActivationMode         mode;

	LfActivationRaycastFunc  raycast;
	gpointer                 raycast_data;
	GDestroyNotify           raycast_destroy;
};

G_DEFINE_FINAL_TYPE(LfActivation, lf_activation, G_TYPE_OBJECT)

enum {
	SIGNAL_MESSAGE,
	SIGNAL_TELEPORT_PLAYER,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* player-facing texts (librefall's own wording) */
#define LF_ACTIVATION_TEXT_TOO_FAR     "That is too far away."
#define LF_ACTIVATION_TEXT_LOCKED      "This door is locked."

/*
 * LfTarget:
 * What one activation aims at: the nearest ray hit (or a script's
 * object), the object it resolved to, and the eye for ladders.
 */
typedef struct {
	gboolean       hit;
	gfloat         distance;
	gfloat         position[3];
	guint32        tag;
	LfSceneObject *object;        /* borrowed, nullable */
	gboolean       has_eye;
	gfloat         eye[3];
	gfloat         yaw;
} LfTarget;

static void
lf_activation_dispose(GObject *object)
{
	LfActivation *self;

	self = LF_ACTIVATION(object);
	if (self->raycast_destroy != NULL && self->raycast_data != NULL)
		self->raycast_destroy(self->raycast_data);
	self->raycast = NULL;
	self->raycast_data = NULL;
	self->raycast_destroy = NULL;
	g_clear_object(&self->actions);
	g_clear_object(&self->world);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_activation_parent_class)->dispose(object);
}

static void
lf_activation_class_init(LfActivationClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_activation_dispose;

	/* documented in the header (LfActivation::message) */
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);

	/* documented in the header (LfActivation::teleport-player) */
	signals[SIGNAL_TELEPORT_PLAYER] = g_signal_new("teleport-player",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 4, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lf_activation_init(LfActivation *self)
{
	self->mode = LF_ACTIVATION_MODE_GRAB;
}

LfActivation *
lf_activation_new(
	LfConfig       *config,
	LfHookBus      *hooks,
	LfWorld        *world,
	LfActionSystem *actions
){
	LfActivation *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(actions), NULL);

	self = (LfActivation *)g_object_new(LF_TYPE_ACTIVATION, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->world = (LfWorld *)g_object_ref(world);
	self->actions = (LfActionSystem *)g_object_ref(actions);
	return self;
}

LfActivationMode
lf_activation_get_mode(LfActivation *self)
{
	g_return_val_if_fail(LF_IS_ACTIVATION(self), LF_ACTIVATION_MODE_GRAB);

	return self->mode;
}

void
lf_activation_set_mode(
	LfActivation     *self,
	LfActivationMode  mode
){
	g_return_if_fail(LF_IS_ACTIVATION(self));

	self->mode = mode;
}

/* replaces the ray cast; the previous user data is released */
void
lf_activation_set_raycast_func(
	LfActivation            *self,
	LfActivationRaycastFunc  func,
	gpointer                 user_data,
	GDestroyNotify           destroy
){
	g_return_if_fail(LF_IS_ACTIVATION(self));

	if (self->raycast_destroy != NULL && self->raycast_data != NULL)
		self->raycast_destroy(self->raycast_data);
	self->raycast = func;
	self->raycast_data = func != NULL ? user_data : NULL;
	self->raycast_destroy = func != NULL ? destroy : NULL;
}

/* clears a result to "nothing happened" */
static void
result_clear(LfActivationResult *result)
{
	if (result == NULL)
		return;
	memset(result, 0, sizeof(*result));
	result->outcome = LF_ACTIVATION_OUTCOME_NOTHING;
}

static void
post_message(
	LfActivation *self,
	const gchar  *text
){
	g_signal_emit(self, signals[SIGNAL_MESSAGE], 0, text);
}

/* ---------------------------------------------------------------- */
/* geometry                                                         */
/* ---------------------------------------------------------------- */

/*
 * invert_linear:
 * Inverse of the 3x3 linear part of a column-major affine transform,
 * returned row-major in @inv (inv[r * 3 + c]).  FALSE when singular.
 */
static gboolean
invert_linear(
	const LfTransform *m,
	gdouble           *inv
){
	gdouble a[9];
	gdouble det;
	gint r;
	gint c;

	/* a[r * 3 + c] = element (row r, column c) = m[c * 4 + r] */
	for (r = 0; r < 3; r++)
		for (c = 0; c < 3; c++)
			a[r * 3 + c] = (gdouble)m->m[c * 4 + r];

	inv[0] = a[4] * a[8] - a[5] * a[7];
	inv[1] = a[2] * a[7] - a[1] * a[8];
	inv[2] = a[1] * a[5] - a[2] * a[4];
	inv[3] = a[5] * a[6] - a[3] * a[8];
	inv[4] = a[0] * a[8] - a[2] * a[6];
	inv[5] = a[2] * a[3] - a[0] * a[5];
	inv[6] = a[3] * a[7] - a[4] * a[6];
	inv[7] = a[1] * a[6] - a[0] * a[7];
	inv[8] = a[0] * a[4] - a[1] * a[3];
	det = a[0] * inv[0] + a[1] * inv[3] + a[2] * inv[6];
	if (fabs(det) < 1e-12)
		return FALSE;
	for (r = 0; r < 9; r++)
		inv[r] /= det;
	return TRUE;
}

/* @out = inv * @v */
static void
mul3(
	const gdouble *inv,
	const gdouble *v,
	gdouble       *out
){
	out[0] = inv[0] * v[0] + inv[1] * v[1] + inv[2] * v[2];
	out[1] = inv[3] * v[0] + inv[4] * v[1] + inv[5] * v[2];
	out[2] = inv[6] * v[0] + inv[7] * v[1] + inv[8] * v[2];
}

/* whether the object's local bounds enclose any volume or face */
static gboolean
object_has_bounds(
	LfSceneObject *object,
	gfloat        *min,
	gfloat        *max
){
	lf_scene_object_get_local_bounds(object, min, max);
	if (max[0] < min[0] || max[1] < min[1] || max[2] < min[2])
		return FALSE;
	return !(min[0] == max[0] && min[1] == max[1] && min[2] == max[2]);
}

/*
 * ray_object:
 * Ray against an object's local bounds through its current transform
 * (slab test in model space; an affine map keeps the ray parameter, so
 * with a unit world direction the parameter is the world distance).
 */
static gboolean
ray_object(
	LfSceneObject *object,
	const gfloat  *origin,
	const gfloat  *direction,
	gfloat         max_distance,
	gfloat        *out_distance
){
	LfTransform m;
	gfloat min[3];
	gfloat max[3];
	gdouble inv[9];
	gdouble rel[3];
	gdouble lo[3];
	gdouble ld[3];
	gdouble dir[3];
	gdouble t0;
	gdouble t1;
	gdouble a;
	gdouble b;
	gdouble tmp;
	gint i;

	if (!object_has_bounds(object, min, max))
		return FALSE;
	lf_scene_object_get_transform(object, &m);
	if (!invert_linear(&m, inv))
		return FALSE;

	for (i = 0; i < 3; i++) {
		rel[i] = (gdouble)origin[i] - (gdouble)m.m[12 + i];
		dir[i] = (gdouble)direction[i];
	}
	mul3(inv, rel, lo);
	mul3(inv, dir, ld);

	t0 = 0.0;
	t1 = (gdouble)max_distance;
	for (i = 0; i < 3; i++) {
		if (fabs(ld[i]) < 1e-12) {
			if (lo[i] < (gdouble)min[i] || lo[i] > (gdouble)max[i])
				return FALSE;
			continue;
		}
		a = ((gdouble)min[i] - lo[i]) / ld[i];
		b = ((gdouble)max[i] - lo[i]) / ld[i];
		if (a > b) {
			tmp = a;
			a = b;
			b = tmp;
		}
		if (a > t0)
			t0 = a;
		if (b < t1)
			t1 = b;
		if (t0 > t1)
			return FALSE;
	}
	/* a ray starting inside the box does not hit it (as Unity's colliders) */
	if (t0 <= 0.0)
		return FALSE;
	*out_distance = (gfloat)t0;
	return TRUE;
}

/* whether a world point lies in the object's box grown by @tolerance */
static gboolean
point_in_object(
	LfSceneObject *object,
	const gfloat  *point,
	gfloat         tolerance
){
	LfTransform m;
	gfloat min[3];
	gfloat max[3];
	gdouble inv[9];
	gdouble rel[3];
	gdouble local[3];
	gint i;

	if (!object_has_bounds(object, min, max))
		return FALSE;
	lf_scene_object_get_transform(object, &m);
	if (!invert_linear(&m, inv))
		return FALSE;
	for (i = 0; i < 3; i++)
		rel[i] = (gdouble)point[i] - (gdouble)m.m[12 + i];
	mul3(inv, rel, local);
	for (i = 0; i < 3; i++)
		if (local[i] < (gdouble)(min[i] - tolerance) ||
		    local[i] > (gdouble)(max[i] + tolerance))
			return FALSE;
	return TRUE;
}

/* ---------------------------------------------------------------- */
/* picking                                                          */
/* ---------------------------------------------------------------- */

/* the scene whose objects and markers activation sees */
static LfScene *
active_scene(LfActivation *self)
{
	LfScene *scene;

	scene = lf_action_system_get_scene(self->actions);
	if (scene == NULL)
		scene = lf_world_get_scene(self->world);
	return scene;
}

/*
 * pick:
 * Nearest of the collision ray cast and the scene objects' bounds; a
 * static hit inside (or just behind) a static door's box becomes that
 * door, as DFU's DaggerfallStaticDoors.HasHit(hit.point).
 */
static void
pick(
	LfActivation *self,
	const gfloat *eye,
	const gfloat *dir,
	LfTarget     *target
){
	LfCollisionHit hit;
	LfCollisionWorld *collision;
	LfScene *scene;
	LfSceneObject *object;
	LfSceneObject *best_object;
	gboolean have_ray;
	gfloat best;
	gfloat distance;
	guint n;
	guint i;

	memset(&hit, 0, sizeof(hit));
	have_ray = FALSE;
	if (self->raycast != NULL) {
		have_ray = self->raycast(eye, dir, LF_ACTIVATION_RAY_DISTANCE, &hit,
		                         self->raycast_data);
	} else {
		collision = lf_world_get_collision(self->world);
		if (collision != NULL)
			have_ray = lf_collision_world_raycast(collision, eye, dir,
			                                      LF_ACTIVATION_RAY_DISTANCE, &hit);
	}
	if (have_ray && !(hit.distance >= 0.0f && hit.distance <= LF_ACTIVATION_RAY_DISTANCE))
		have_ray = FALSE;

	best = have_ray ? hit.distance : LF_ACTIVATION_RAY_DISTANCE;
	best_object = NULL;
	if (have_ray && hit.object_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE)
		best_object = lf_action_system_find_object(self->actions, hit.object_load_id);

	/* the scene objects themselves (static door triggers need not be in collision) */
	scene = active_scene(self);
	n = scene != NULL ? lf_scene_get_object_count(scene) : 0;
	for (i = 0; i < n; i++) {
		object = lf_scene_get_object(scene, i);
		if (object == NULL)
			continue;
		if (!ray_object(object, eye, dir, best, &distance))
			continue;
		if (have_ray && distance >= best)
			continue;
		best = distance;
		best_object = object;
		have_ray = TRUE;
		hit.tag = LF_COLLISION_TAG_STATIC;
	}

	memset(target, 0, sizeof(*target));
	if (!have_ray)
		return;
	target->hit = TRUE;
	target->distance = best;
	for (i = 0; i < 3; i++)
		target->position[i] = eye[i] + dir[i] * best;
	target->tag = hit.tag;
	target->object = best_object;

	/* a wall hit just behind a static door's box is that door */
	if (target->object == NULL && scene != NULL) {
		for (i = 0; i < n; i++) {
			object = lf_scene_get_object(scene, i);
			if (object == NULL ||
			    lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_STATIC_DOOR)
				continue;
			if (point_in_object(object, target->position,
			                    LF_ACTIVATION_DOOR_POINT_TOLERANCE)) {
				target->object = object;
				break;
			}
		}
	}
}

/* ---------------------------------------------------------------- */
/* hooks                                                            */
/* ---------------------------------------------------------------- */

/* LF_HOOK_ACTIVATE; TRUE when a handler consumed the activation */
static gboolean
emit_activate(
	LfActivation   *self,
	const LfTarget *target
){
	g_autoptr(LfHookEvent) event = NULL;
	const LfBuildingKey *key;
	const gchar *nick;

	event = lf_hook_event_new(LF_HOOK_ACTIVATE);
	nick = lf_enum_to_nick(LF_TYPE_ACTIVATION_MODE, (gint)self->mode);
	lf_hook_event_set_string(event, "mode", nick != NULL ? nick : "grab");
	lf_hook_event_set_boolean(event, "hit", target->hit);
	lf_hook_event_set_double(event, "distance", (gdouble)target->distance);
	lf_hook_event_set_double(event, "x", (gdouble)target->position[0]);
	lf_hook_event_set_double(event, "y", (gdouble)target->position[1]);
	lf_hook_event_set_double(event, "z", (gdouble)target->position[2]);

	if (target->object != NULL) {
		lf_hook_event_set_int(event, "load-id",
			(gint64)lf_scene_object_get_load_id(target->object));
		nick = lf_enum_to_nick(LF_TYPE_SCENE_OBJECT_KIND,
			(gint)lf_scene_object_get_kind(target->object));
		lf_hook_event_set_string(event, "object-kind", nick != NULL ? nick : "action");
		lf_hook_event_set_int(event, "model-id",
			(gint64)lf_scene_object_get_model_id(target->object));
		key = lf_scene_object_get_building(target->object);
		if (key != NULL) {
			lf_hook_event_set_int(event, "block-x", (gint64)key->block_x);
			lf_hook_event_set_int(event, "block-y", (gint64)key->block_y);
			lf_hook_event_set_int(event, "record", (gint64)key->record);
			lf_hook_event_set_int(event, "door-index", (gint64)key->door_index);
		}
		lf_hook_event_set_subject(event, target->object);
	}
	return lf_hook_bus_emit(self->hooks, event);
}

/*
 * building_type:
 * The stored building type of the building a key names, read from the
 * location's RMB block; -1 when anything is missing.
 */
static gint
building_type(
	LfActivation        *self,
	LfLocation          *location,
	const LfBuildingKey *key
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBlocksFile *blocks;
	const gchar *name;
	guint index;

	if (location == NULL)
		return -1;
	blocks = lf_world_get_blocks(self->world);
	name = lf_location_get_block_name(location, key->block_x, key->block_y);
	if (blocks == NULL || name == NULL || !lf_blocks_file_find_block(blocks, name, &index))
		return -1;
	block = lf_blocks_file_get_rmb(blocks, index, &error);
	if (block == NULL) {
		g_debug("activation: building block %s: %s", name, error->message);
		return -1;
	}
	return lf_interior_builder_get_building_type(block, key->record);
}

/* the building type of a custom interior key that names a block's
 * building (World of Daggerfall's), -1 for other keys */
static gint
interior_building_type(
	LfActivation *self,
	const gchar  *interior
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autofree gchar *name = NULL;
	LfBlocksFile *blocks;
	const gchar *found;
	guint record;
	guint index;

	blocks = lf_world_get_blocks(self->world);
	if (blocks == NULL ||
	    !lf_wod_locations_parse_interior_key(interior, NULL, NULL, NULL, NULL, &name, &record))
		return -1;
	found = name;
	if (!lf_blocks_file_find_block(blocks, found, &index)) {
		found = lf_blocks_file_check_name(blocks, name);
		if (found == NULL || !lf_blocks_file_find_block(blocks, found, &index))
			return -1;
	}
	block = lf_blocks_file_get_rmb(blocks, index, NULL);
	return block != NULL ? lf_interior_builder_get_building_type(block, record) : -1;
}

/* LF_HOOK_ENTER_BUILDING; FALSE when a handler denied */
static gboolean
emit_enter_building(
	LfActivation        *self,
	const LfBuildingKey *key,
	gint                 type,
	const gchar         *name
){
	g_autoptr(LfHookEvent) event = NULL;
	LfWorldTime *clock;

	event = lf_hook_event_new(LF_HOOK_ENTER_BUILDING);
	lf_hook_event_set_string(event, "building-name", name != NULL ? name : "");
	lf_hook_event_set_int(event, "building-type", (gint64)type);
	clock = lf_world_get_clock(self->world);
	lf_hook_event_set_int(event, "hour",
		clock != NULL ? (gint64)lf_world_time_get_hour(clock) : (gint64)0);
	lf_hook_event_set_int(event, "block-x", (gint64)key->block_x);
	lf_hook_event_set_int(event, "block-y", (gint64)key->block_y);
	lf_hook_event_set_int(event, "record", (gint64)key->record);
	lf_hook_event_set_int(event, "door-index", (gint64)key->door_index);
	lf_hook_bus_emit(self->hooks, event);
	return lf_hook_event_get_decision(event) != LF_HOOK_DECISION_DENY;
}

/* ---------------------------------------------------------------- */
/* behaviour                                                        */
/* ---------------------------------------------------------------- */

static gboolean
inside(LfActivation *self)
{
	LfSpace space;

	space = lf_world_get_space(self->world);
	return space == LF_SPACE_DUNGEON || space == LF_SPACE_INTERIOR;
}

/*
 * door_location:
 * A static door of a neighbouring map pixel belongs to that pixel's
 * location.  The player's location is the fallback when the door is not
 * in a loaded pixel scene.
 */
static LfLocation *
door_location(
	LfActivation  *self,
	LfSceneObject *door
){
	LfOverworld *overworld;
	LfLocation *owner;

	overworld = lf_world_get_overworld(self->world);
	if (overworld != NULL && door != NULL) {
		owner = lf_overworld_get_object_location(overworld, door);
		if (owner != NULL)
			return owner;
	}
	return lf_world_get_location(self->world);
}

/* info mode text for a target */
static gchar *
describe(
	LfActivation   *self,
	const LfTarget *target
){
	const LfBuildingKey *key;
	const gchar *nick;
	LfLocation *location;
	gchar *text;
	gint type;

	if (target->object == NULL)
		return target->tag == LF_COLLISION_TAG_LADDER ? g_strdup("A ladder.") : NULL;

	switch (lf_scene_object_get_kind(target->object)) {
	case LF_SCENE_OBJECT_KIND_DOOR:
		if (lf_action_system_get_door_lock(self->actions, target->object) > 0 &&
		    !lf_action_system_is_open(self->actions, target->object))
			return g_strdup("A locked door.");
		return g_strdup("A door.");
	case LF_SCENE_OBJECT_KIND_ACTION:
		return g_strdup("Something that can be used.");
	case LF_SCENE_OBJECT_KIND_CONTAINER:
		return g_strdup("A container.");
	case LF_SCENE_OBJECT_KIND_STATIC_DOOR:
		if (inside(self))
			return g_strdup("The way out.");
		key = lf_scene_object_get_building(target->object);
		if (key == NULL && lf_scene_object_get_interior(target->object) == NULL)
			return g_strdup("An entrance.");
		if (lf_scene_object_get_interior(target->object) != NULL) {
			type = interior_building_type(self, lf_scene_object_get_interior(target->object));
		} else {
			location = door_location(self, target->object);
			type = building_type(self, location, key);
		}
		nick = type >= 0 ? lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, type) : NULL;
		if (nick == NULL)
			return g_strdup("The door of a building.");
		text = g_strdup_printf("The door of a %s.", nick);
		g_strdelimit(text, "-", ' ');
		return text;
	default:
		return NULL;
	}
}

/* reach check with the out-of-reach message */
static gboolean
in_reach(
	LfActivation        *self,
	const LfTarget      *target,
	gfloat               reach,
	LfActivationResult  *result
){
	if (target->distance <= reach)
		return TRUE;
	result->outcome = LF_ACTIVATION_OUTCOME_OUT_OF_REACH;
	post_message(self, LF_ACTIVATION_TEXT_TOO_FAR);
	return FALSE;
}

/*
 * nearest_marker:
 * The marker of @kind nearest @point; FALSE when the scene has none.
 */
static gboolean
nearest_marker(
	LfScene       *scene,
	LfSceneMarker  kind,
	const gfloat  *point,
	gfloat        *out
){
	gfloat pos[3];
	gfloat d;
	gfloat best_d;
	gboolean found;
	guint n;
	guint i;

	found = FALSE;
	best_d = G_MAXFLOAT;
	n = lf_scene_get_marker_count(scene, kind);
	for (i = 0; i < n; i++) {
		if (!lf_scene_get_marker(scene, kind, i, pos))
			continue;
		d = (pos[0] - point[0]) * (pos[0] - point[0]) +
		    (pos[1] - point[1]) * (pos[1] - point[1]) +
		    (pos[2] - point[2]) * (pos[2] - point[2]);
		if (!found || d < best_d) {
			best_d = d;
			memcpy(out, pos, sizeof(pos));
			found = TRUE;
		}
	}
	return found;
}

/*
 * climb_ladder:
 * DFU DaggerfallLadder.ClimbLadder: the ladder markers nearest the
 * player's body (capsule middle, as Unity's transform); up when below
 * the top marker, else down when above the bottom one.
 */
static void
climb_ladder(
	LfActivation       *self,
	const LfTarget     *target,
	LfActivationResult *result
){
	LfScene *scene;
	gfloat body[3];
	gfloat top[3];
	gfloat bottom[3];
	gboolean have_top;
	gboolean have_bottom;
	const gfloat *dest;

	scene = active_scene(self);
	if (scene == NULL || !target->has_eye)
		return;

	body[0] = target->eye[0];
	body[1] = target->eye[1] -
		(LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET) +
		LF_PLAYER_MOTOR_STANDING_HEIGHT * 0.5f;
	body[2] = target->eye[2];

	have_top = nearest_marker(scene, LF_SCENE_MARKER_LADDER_TOP, body, top);
	have_bottom = nearest_marker(scene, LF_SCENE_MARKER_LADDER_BOTTOM, body, bottom);

	dest = NULL;
	if (have_top && body[1] < top[1])
		dest = top;
	else if (have_bottom && body[1] > bottom[1])
		dest = bottom;
	if (dest == NULL)
		return;

	result->outcome = LF_ACTIVATION_OUTCOME_LADDER;
	g_signal_emit(self, signals[SIGNAL_TELEPORT_PLAYER], 0,
	              (gdouble)dest[0], (gdouble)dest[1], (gdouble)dest[2],
	              (gdouble)target->yaw);
}

/* action door: the player's toggle, then the door's own action (Direct) */
static void
use_action_door(
	LfActivation       *self,
	LfSceneObject      *door,
	LfActivationResult *result
){
	g_autoptr(GError) error = NULL;
	LfCrimeSystem *crime;

	/* --- U6.6 (m6-crime): steal mode picks a locked, closed door --- */
	crime = lf_crime_system_find_for_world(self->world);
	if (self->mode == LF_ACTIVATION_MODE_STEAL && crime != NULL &&
	    lf_action_system_get_door_lock(self->actions, door) > 0 &&
	    !lf_action_system_is_open(self->actions, door)) {
		result->outcome = lf_crime_pick_action_door(crime, self->actions, door)
		                  ? LF_ACTIVATION_OUTCOME_DOOR_TOGGLED : LF_ACTIVATION_OUTCOME_DOOR_LOCKED;
		return;
	}

	if (lf_action_system_toggle_door(self->actions, door, &error))
		result->outcome = LF_ACTIVATION_OUTCOME_DOOR_TOGGLED;
	else if (error != NULL && g_error_matches(error, LF_ERROR, LF_ERROR_FAILED))
		result->outcome = LF_ACTIVATION_OUTCOME_DOOR_LOCKED;
	else if (error != NULL)
		g_debug("activation: door: %s", error->message);

	if (lf_scene_object_get_action(door) != NULL)
		lf_action_system_receive(self->actions, door, LF_ACTION_TRIGGER_DIRECT, NULL);
}

/* static doors: leave, enter a building, or enter the dungeon */
static gboolean
use_static_door(
	LfActivation        *self,
	LfSceneObject       *door,
	LfActivationResult  *result,
	GError             **error
){
	g_autofree gchar *name = NULL;
	const LfBuildingKey *key;
	LfBuildingKey copy;
	LfLocation *location;
	LfCrimeSystem *crime;
	gint type;

	if (inside(self)) {
		if (!lf_world_exit_interior(self->world, error))
			return FALSE;
		result->outcome = LF_ACTIVATION_OUTCOME_EXITED;
		return TRUE;
	}

	/* pack gaps: a building no location owns (World of Daggerfall's farms
	 * and docks) is a custom interior named by the door */
	if (lf_scene_object_get_interior(door) != NULL) {
		g_autofree gchar *interior = g_strdup(lf_scene_object_get_interior(door));

		key = lf_scene_object_get_building(door);
		if (key != NULL)
			copy = *key;
		else
			memset(&copy, 0, sizeof(copy));
		type = interior_building_type(self, interior);
		if (!emit_enter_building(self, &copy, type, NULL)) {
			result->outcome = LF_ACTIVATION_OUTCOME_BUILDING_DENIED;
			return TRUE;
		}
		{
			g_autoptr(GError) local = NULL;

			if (!lf_world_enter_custom_interior(self->world, interior, &local)) {
				/* a building with no interior models: nothing happens, as
				 * for a town's (PlayerActivate) */
				if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
					return TRUE;
				g_propagate_error(error, g_steal_pointer(&local));
				return FALSE;
			}
		}
		result->outcome = LF_ACTIVATION_OUTCOME_ENTERED_BUILDING;
		return TRUE;
	}

	location = door_location(self, door);
	key = lf_scene_object_get_building(door);
	if (key == NULL) {
		/* outside, no building: the dungeon entrance of the location */
		if (location == NULL || !lf_location_has_dungeon(location))
			return TRUE;
		if (!lf_world_enter_dungeon(self->world, location, TRUE, error))
			return FALSE;
		result->outcome = LF_ACTIVATION_OUTCOME_ENTERED_BUILDING;
		return TRUE;
	}

	/* copy: hook handlers and the transition may destroy the door */
	copy = *key;
	type = building_type(self, location, &copy);

	/* --- U6.6 (m6-crime): the building's name, its lock, lock picking --- */
	crime = lf_crime_system_find_for_world(self->world);
	if (crime != NULL &&
	    lf_crime_building_door(crime, self->mode, &copy, type, &name) == LF_CRIME_DOOR_LOCKED) {
		result->outcome = LF_ACTIVATION_OUTCOME_DOOR_LOCKED;
		return TRUE;
	}

	if (!emit_enter_building(self, &copy, type, name)) {
		result->outcome = LF_ACTIVATION_OUTCOME_BUILDING_DENIED;
		return TRUE;
	}
	if (location == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no location to enter building %u,%u:%u of",
		            copy.block_x, copy.block_y, copy.record);
		return FALSE;
	}
	/*
	 * A key the owner's block does not have (or a building with no
	 * interior models) is not a script error: DFU's PlayerActivate
	 * returns quietly.  No location at all stays an error.
	 */
	{
		g_autoptr(GError) local = NULL;

		if (!lf_world_enter_building(self->world, location, copy.block_x, copy.block_y,
		                             copy.record, (gint)copy.door_index, &local)) {
			if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
				return TRUE;
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
	}
	result->outcome = LF_ACTIVATION_OUTCOME_ENTERED_BUILDING;
	return TRUE;
}

/*
 * run_target:
 * The activate hook, then the default behaviour for the target.  The
 * object is kept alive across the hook and transitions.
 */
static gboolean
run_target(
	LfActivation        *self,
	LfTarget            *target,
	LfActivationResult  *out_result,
	GError             **error
){
	g_autoptr(LfSceneObject) object = NULL;
	g_autofree gchar *text = NULL;
	LfActivationResult result;
	gboolean ok;

	result_clear(&result);
	result.hit = target->hit;
	result.distance = target->distance;
	memcpy(result.position, target->position, sizeof(result.position));
	if (target->object != NULL) {
		object = (LfSceneObject *)g_object_ref(target->object);
		result.object_load_id = lf_scene_object_get_load_id(object);
		result.object_kind = lf_scene_object_get_kind(object);
	}

	ok = TRUE;
	if (emit_activate(self, target)) {
		result.outcome = LF_ACTIVATION_OUTCOME_CONSUMED;
		goto out;
	}
	if (!target->hit)
		goto out;

	/* info mode: describe at any distance, never act */
	if (self->mode == LF_ACTIVATION_MODE_INFO) {
		text = describe(self, target);
		if (text != NULL) {
			result.outcome = LF_ACTIVATION_OUTCOME_INFO;
			post_message(self, text);
		}
		goto out;
	}

	if (object == NULL) {
		if (target->tag == LF_COLLISION_TAG_LADDER &&
		    in_reach(self, target, LF_ACTIVATION_DEFAULT_DISTANCE, &result))
			climb_ladder(self, target, &result);
		goto out;
	}

	switch (lf_scene_object_get_kind(object)) {
	case LF_SCENE_OBJECT_KIND_DOOR:
		if (in_reach(self, target, LF_ACTIVATION_DOOR_DISTANCE, &result))
			use_action_door(self, object, &result);
		break;
	case LF_SCENE_OBJECT_KIND_ACTION:
		if (in_reach(self, target, LF_ACTIVATION_DEFAULT_DISTANCE, &result) &&
		    lf_scene_object_get_action(object) != NULL &&
		    lf_action_system_receive(self->actions, object, LF_ACTION_TRIGGER_DIRECT, NULL))
			result.outcome = LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED;
		break;
	case LF_SCENE_OBJECT_KIND_STATIC_DOOR:
		if (in_reach(self, target, LF_ACTIVATION_DOOR_DISTANCE, &result))
			ok = use_static_door(self, object, &result, error);
		break;
	case LF_SCENE_OBJECT_KIND_CONTAINER:
	default:
		/* containers open with the inventory (M3) */
		break;
	}

out:
	if (!ok)
		result.outcome = LF_ACTIVATION_OUTCOME_NOTHING;
	if (out_result != NULL)
		*out_result = result;
	return ok;
}

/* ray from the eye; a zero direction hits nothing */
gboolean
lf_activation_activate(
	LfActivation        *self,
	const gfloat        *eye,
	const gfloat        *direction,
	LfActivationResult  *out_result,
	GError             **error
){
	LfTarget target;
	gfloat dir[3];
	gfloat len;

	g_return_val_if_fail(LF_IS_ACTIVATION(self), FALSE);
	g_return_val_if_fail(eye != NULL && direction != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	result_clear(out_result);
	memset(&target, 0, sizeof(target));
	len = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	            direction[2] * direction[2]);
	if (len > 1e-6f && isfinite(len) &&
	    isfinite(eye[0]) && isfinite(eye[1]) && isfinite(eye[2])) {
		dir[0] = direction[0] / len;
		dir[1] = direction[1] / len;
		dir[2] = direction[2] / len;
		pick(self, eye, dir, &target);
		target.yaw = (gfloat)(atan2((gdouble)dir[0], (gdouble)dir[2]) * 180.0 / G_PI);
	}
	target.has_eye = TRUE;
	memcpy(target.eye, eye, sizeof(target.eye));

	return run_target(self, &target, out_result, error);
}

/*
 * lf_activation_probe:
 * pick() without the hook or any behaviour: what an activation along
 * this ray would aim at.  The tag says ladder hits.
 */
LfSceneObject *
lf_activation_probe(
	LfActivation       *self,
	const gfloat       *eye,
	const gfloat       *direction,
	LfActivationResult *out_result,
	guint32            *out_tag
){
	LfTarget target;
	gfloat dir[3];
	gfloat len;

	g_return_val_if_fail(LF_IS_ACTIVATION(self), NULL);
	g_return_val_if_fail(eye != NULL && direction != NULL, NULL);

	result_clear(out_result);
	if (out_tag != NULL)
		*out_tag = 0;
	memset(&target, 0, sizeof(target));
	len = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	            direction[2] * direction[2]);
	if (!(len > 1e-6f) || !isfinite(len) ||
	    !isfinite(eye[0]) || !isfinite(eye[1]) || !isfinite(eye[2]))
		return NULL;
	dir[0] = direction[0] / len;
	dir[1] = direction[1] / len;
	dir[2] = direction[2] / len;
	pick(self, eye, dir, &target);
	if (!target.hit)
		return NULL;
	if (out_result != NULL) {
		out_result->hit = TRUE;
		out_result->distance = target.distance;
		memcpy(out_result->position, target.position, sizeof(out_result->position));
		if (target.object != NULL) {
			out_result->object_load_id = lf_scene_object_get_load_id(target.object);
			out_result->object_kind = lf_scene_object_get_kind(target.object);
		}
	}
	if (out_tag != NULL)
		*out_tag = target.tag;
	return target.object;
}

/* as if the ray hit @object at distance 0 */
gboolean
lf_activation_activate_object(
	LfActivation        *self,
	LfSceneObject       *object,
	LfActivationResult  *out_result,
	GError             **error
){
	LfTarget target;

	g_return_val_if_fail(LF_IS_ACTIVATION(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	result_clear(out_result);
	memset(&target, 0, sizeof(target));
	target.hit = TRUE;
	target.distance = 0.0f;
	target.tag = LF_COLLISION_TAG_STATIC;
	target.object = object;
	lf_scene_object_get_position(object, target.position);

	return run_target(self, &target, out_result, error);
}
