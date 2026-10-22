/*
 * lf-scene-object.c - movable and activatable models split from the static batch
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A plain data holder, complete in the M2 contract (U2.0) so the
 * physics, world and interaction units can build fixtures without
 * waiting for the builders (U2.2) that create these from blocks.  U2.2
 * added the static door record (Daggerfall Unity `StaticDoor`) and the
 * world-space helpers.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* FNV-1a 64-bit parameters */
#define LF_FNV64_OFFSET (G_GUINT64_CONSTANT(0xcbf29ce484222325))
#define LF_FNV64_PRIME  (G_GUINT64_CONSTANT(0x100000001b3))

struct _LfSceneObject {
	GObject              parent_instance;

	LfSceneObjectKind    kind;
	guint32              model_id;
	guint64              load_id;
	LfTransform          transform;
	LfTransform          start_transform;
	gfloat               bounds_min[3];
	gfloat               bounds_max[3];
	LfCollisionGeometry *collision;    /* owned, nullable */
	LfSceneObjectAction  action;
	LfSceneObjectDoor    door;
	LfBuildingKey        building;
	LfSceneObjectStaticDoor static_door;
	gboolean             has_action;
	gboolean             has_door;
	gboolean             has_building;
	gboolean             has_static_door;
	gboolean             open;
	gchar               *interior;     /* a custom interior's key, nullable (pack gaps) */
};

G_DEFINE_ENUM_TYPE(LfStaticDoorType, lf_static_door_type,
	G_DEFINE_ENUM_VALUE(LF_STATIC_DOOR_TYPE_BUILDING, "building"),
	G_DEFINE_ENUM_VALUE(LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE, "dungeon-entrance"),
	G_DEFINE_ENUM_VALUE(LF_STATIC_DOOR_TYPE_DUNGEON_EXIT, "dungeon-exit"))

G_DEFINE_FINAL_TYPE(LfSceneObject, lf_scene_object, G_TYPE_OBJECT)

static void
lf_scene_object_dispose(GObject *object)
{
	LfSceneObject *self;

	self = LF_SCENE_OBJECT(object);
	g_clear_object(&self->collision);

	G_OBJECT_CLASS(lf_scene_object_parent_class)->dispose(object);
}

static void
lf_scene_object_finalize(GObject *object)
{
	g_free(LF_SCENE_OBJECT(object)->interior);
	G_OBJECT_CLASS(lf_scene_object_parent_class)->finalize(object);
}

static void
lf_scene_object_class_init(LfSceneObjectClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_scene_object_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_scene_object_finalize;
}

static void
lf_scene_object_init(LfSceneObject *self)
{
	lf_transform_identity(&self->transform);
	lf_transform_identity(&self->start_transform);
}

/* feeds @n bytes into a running FNV-1a 64 hash */
static guint64
fnv1a64(
	guint64       hash,
	const guint8 *bytes,
	gsize         n
){
	gsize i;

	for (i = 0; i < n; i++) {
		hash ^= (guint64)bytes[i];
		hash *= LF_FNV64_PRIME;
	}
	return hash;
}

/* feeds a 32-bit value little-endian, independent of the host order */
static guint64
fnv1a64_u32(
	guint64 hash,
	guint32 value
){
	guint8 bytes[4];

	bytes[0] = (guint8)(value & 0xffu);
	bytes[1] = (guint8)((value >> 8) & 0xffu);
	bytes[2] = (guint8)((value >> 16) & 0xffu);
	bytes[3] = (guint8)((value >> 24) & 0xffu);
	return fnv1a64(hash, bytes, sizeof(bytes));
}

LfSceneObject *
lf_scene_object_new(
	LfSceneObjectKind  kind,
	guint32            model_id,
	guint64            load_id,
	const LfTransform *transform
){
	LfSceneObject *self;

	g_return_val_if_fail(transform != NULL, NULL);

	self = (LfSceneObject *)g_object_new(LF_TYPE_SCENE_OBJECT, NULL);
	self->kind = kind;
	self->model_id = model_id;
	self->load_id = load_id;
	self->transform = *transform;
	self->start_transform = *transform;
	return self;
}

/*
 * lf_scene_object_make_load_id:
 * Saves (M3) persist these ids, so this is frozen: uppercase ASCII
 * name bytes, then the record index and object offset as
 * little-endian 32-bit values, FNV-1a 64.  Zero is reserved for "none".
 */
guint64
lf_scene_object_make_load_id(
	const gchar *block_name,
	guint        record_index,
	guint32      object_offset
){
	guint64 hash;
	gsize i;

	g_return_val_if_fail(block_name != NULL, LF_SCENE_OBJECT_LOAD_ID_NONE);

	hash = LF_FNV64_OFFSET;
	for (i = 0; block_name[i] != '\0'; i++) {
		guint8 c;

		c = (guint8)g_ascii_toupper(block_name[i]);
		hash = fnv1a64(hash, &c, 1);
	}
	hash = fnv1a64_u32(hash, (guint32)record_index);
	hash = fnv1a64_u32(hash, object_offset);

	return hash == LF_SCENE_OBJECT_LOAD_ID_NONE ? G_GUINT64_CONSTANT(1) : hash;
}

LfSceneObjectKind
lf_scene_object_get_kind(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), LF_SCENE_OBJECT_KIND_ACTION);

	return self->kind;
}

guint32
lf_scene_object_get_model_id(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), 0);

	return self->model_id;
}

guint64
lf_scene_object_get_load_id(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), LF_SCENE_OBJECT_LOAD_ID_NONE);

	return self->load_id;
}

void
lf_scene_object_get_transform(
	LfSceneObject *self,
	LfTransform   *out
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));
	g_return_if_fail(out != NULL);

	*out = self->transform;
}

void
lf_scene_object_set_transform(
	LfSceneObject     *self,
	const LfTransform *transform
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));
	g_return_if_fail(transform != NULL);

	self->transform = *transform;
}

void
lf_scene_object_get_start_transform(
	LfSceneObject *self,
	LfTransform   *out
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));
	g_return_if_fail(out != NULL);

	*out = self->start_transform;
}

/* the translation column of the column-major transform */
void
lf_scene_object_get_position(
	LfSceneObject *self,
	gfloat        *out
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));
	g_return_if_fail(out != NULL);

	out[0] = self->transform.m[12];
	out[1] = self->transform.m[13];
	out[2] = self->transform.m[14];
}

void
lf_scene_object_set_local_bounds(
	LfSceneObject *self,
	const gfloat  *min,
	const gfloat  *max
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));
	g_return_if_fail(min != NULL && max != NULL);

	memcpy(self->bounds_min, min, sizeof(self->bounds_min));
	memcpy(self->bounds_max, max, sizeof(self->bounds_max));
}

void
lf_scene_object_get_local_bounds(
	LfSceneObject *self,
	gfloat        *min,
	gfloat        *max
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));
	g_return_if_fail(min != NULL && max != NULL);

	memcpy(min, self->bounds_min, sizeof(self->bounds_min));
	memcpy(max, self->bounds_max, sizeof(self->bounds_max));
}

void
lf_scene_object_set_collision(
	LfSceneObject       *self,
	LfCollisionGeometry *geometry
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));
	g_return_if_fail(geometry == NULL || LF_IS_COLLISION_GEOMETRY(geometry));

	g_set_object(&self->collision, geometry);
}

LfCollisionGeometry *
lf_scene_object_get_collision(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), NULL);

	return self->collision;
}

void
lf_scene_object_set_action(
	LfSceneObject             *self,
	const LfSceneObjectAction *action
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));

	self->has_action = action != NULL;
	if (action != NULL)
		self->action = *action;
}

const LfSceneObjectAction *
lf_scene_object_get_action(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), NULL);

	return self->has_action ? &self->action : NULL;
}

void
lf_scene_object_set_door(
	LfSceneObject           *self,
	const LfSceneObjectDoor *door
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));

	self->has_door = door != NULL;
	if (door != NULL)
		self->door = *door;
}

const LfSceneObjectDoor *
lf_scene_object_get_door(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), NULL);

	return self->has_door ? &self->door : NULL;
}

void
lf_scene_object_set_building(
	LfSceneObject       *self,
	const LfBuildingKey *key
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));

	self->has_building = key != NULL;
	if (key != NULL)
		self->building = *key;
}

const LfBuildingKey *
lf_scene_object_get_building(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), NULL);

	return self->has_building ? &self->building : NULL;
}

void
lf_scene_object_set_interior(
	LfSceneObject *self,
	const gchar   *key
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));

	g_free(self->interior);
	self->interior = key != NULL && key[0] != '\0' ? g_strdup(key) : NULL;
}

const gchar *
lf_scene_object_get_interior(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), NULL);

	return self->interior;
}

void
lf_scene_object_set_static_door(
	LfSceneObject                 *self,
	const LfSceneObjectStaticDoor *door
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));

	self->has_static_door = door != NULL;
	if (door != NULL)
		self->static_door = *door;
}

const LfSceneObjectStaticDoor *
lf_scene_object_get_static_door(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), NULL);

	return self->has_static_door ? &self->static_door : NULL;
}

/*
 * lf_scene_object_get_static_door_world:
 * The centre goes through the full affine transform; the normal only
 * through its 3x3 part (rotation and scale), then is renormalized so a
 * scaled building still gives a unit normal.
 */
gboolean
lf_scene_object_get_static_door_world(
	LfSceneObject *self,
	gfloat        *centre,
	gfloat        *normal
){
	const gfloat *m;
	const gfloat *n;
	gfloat out[3];
	gfloat len;

	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), FALSE);

	if (!self->has_static_door)
		return FALSE;

	if (centre != NULL)
		lf_transform_apply(&self->transform, self->static_door.centre, centre);

	if (normal != NULL) {
		m = self->transform.m;
		n = self->static_door.normal;
		out[0] = m[0] * n[0] + m[4] * n[1] + m[8] * n[2];
		out[1] = m[1] * n[0] + m[5] * n[1] + m[9] * n[2];
		out[2] = m[2] * n[0] + m[6] * n[1] + m[10] * n[2];
		len = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
		if (len > 0.0f) {
			out[0] /= len;
			out[1] /= len;
			out[2] /= len;
		}
		memcpy(normal, out, sizeof(out));
	}
	return TRUE;
}

/*
 * lf_scene_object_get_world_bounds:
 * Transforms the eight corners of the local box; with only translation
 * and rotation about Y (most placements) this is tight enough for
 * culling and scene bounds.
 */
void
lf_scene_object_get_world_bounds(
	LfSceneObject *self,
	gfloat        *min,
	gfloat        *max
){
	guint c;
	guint k;

	g_return_if_fail(LF_IS_SCENE_OBJECT(self));
	g_return_if_fail(min != NULL && max != NULL);

	for (c = 0; c < 8; c++) {
		gfloat corner[3];
		gfloat world[3];

		corner[0] = (c & 1u) != 0 ? self->bounds_max[0] : self->bounds_min[0];
		corner[1] = (c & 2u) != 0 ? self->bounds_max[1] : self->bounds_min[1];
		corner[2] = (c & 4u) != 0 ? self->bounds_max[2] : self->bounds_min[2];
		lf_transform_apply(&self->transform, corner, world);
		for (k = 0; k < 3; k++) {
			if (c == 0 || world[k] < min[k])
				min[k] = world[k];
			if (c == 0 || world[k] > max[k])
				max[k] = world[k];
		}
	}
}

gboolean
lf_scene_object_get_open(LfSceneObject *self)
{
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(self), FALSE);

	return self->open;
}

void
lf_scene_object_set_open(
	LfSceneObject *self,
	gboolean       open
){
	g_return_if_fail(LF_IS_SCENE_OBJECT(self));

	self->open = open;
}
