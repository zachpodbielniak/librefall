/*
 * lf-collision-world.c - static, terrain and dynamic collision of one space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0).  U2.3 implements it on libregnum's
 * LrgCollisionMesh and LrgCharacterController (U2.1); until then the
 * world is empty: nothing blocks and every query misses.
 */

#include "librefall.h"

#include <string.h>

struct _LfCollisionWorld {
	GObject parent_instance;
};

G_DEFINE_FINAL_TYPE(LfCollisionWorld, lf_collision_world, G_TYPE_OBJECT)

static void
lf_collision_world_class_init(LfCollisionWorldClass *klass)
{
	(void)klass;
}

static void
lf_collision_world_init(LfCollisionWorld *self)
{
	(void)self;
}

LfCollisionWorld *
lf_collision_world_new(void)
{
	return (LfCollisionWorld *)g_object_new(LF_TYPE_COLLISION_WORLD, NULL);
}

/* stub: U2.3 builds the static mesh */
gboolean
lf_collision_world_set_static(
	LfCollisionWorld     *self,
	LfCollisionGeometry  *geometry,
	GError              **error
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(geometry == NULL || LF_IS_COLLISION_GEOMETRY(geometry), FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.3)", G_STRFUNC);
	return FALSE;
}

/* stub: U2.3 adds streamed static chunks */
guint
lf_collision_world_add_static(
	LfCollisionWorld     *self,
	LfCollisionGeometry  *geometry,
	const gfloat         *origin,
	GError              **error
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), 0);
	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(geometry), 0);

	(void)origin;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.3)", G_STRFUNC);
	return 0;
}

/* stub: no chunk ever exists */
gboolean
lf_collision_world_remove_static(
	LfCollisionWorld *self,
	guint             chunk_id
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);

	(void)chunk_id;
	return FALSE;
}

/* stub: the function is released at once so callers never leak */
void
lf_collision_world_set_terrain_func(
	LfCollisionWorld *self,
	LfGroundFunc      func,
	gpointer          user_data,
	GDestroyNotify    destroy
){
	g_return_if_fail(LF_IS_COLLISION_WORLD(self));

	(void)func;
	if (destroy != NULL)
		destroy(user_data);
}

/* stub: U2.3 instances object collision */
gboolean
lf_collision_world_add_object(
	LfCollisionWorld  *self,
	LfSceneObject     *object,
	GError           **error
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.3)", G_STRFUNC);
	return FALSE;
}

/* stub */
void
lf_collision_world_update_object(
	LfCollisionWorld *self,
	LfSceneObject    *object
){
	g_return_if_fail(LF_IS_COLLISION_WORLD(self));
	g_return_if_fail(LF_IS_SCENE_OBJECT(object));
}

/* stub: no object is ever present */
gboolean
lf_collision_world_remove_object(
	LfCollisionWorld *self,
	LfSceneObject    *object
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);

	return FALSE;
}

/* stub: nothing to drop */
void
lf_collision_world_clear(LfCollisionWorld *self)
{
	g_return_if_fail(LF_IS_COLLISION_WORLD(self));
}

/* stub: nothing to move */
void
lf_collision_world_translate(
	LfCollisionWorld *self,
	const gfloat     *offset
){
	g_return_if_fail(LF_IS_COLLISION_WORLD(self));
	g_return_if_fail(offset != NULL);
}

/* stub: every ray misses */
gboolean
lf_collision_world_raycast(
	LfCollisionWorld *self,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	LfCollisionHit   *out_hit
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(origin != NULL && direction != NULL, FALSE);

	(void)max_distance;
	if (out_hit != NULL)
		memset(out_hit, 0, sizeof(*out_hit));
	return FALSE;
}

/*
 * stub: the capsule moves freely (nothing blocks, never grounded) so
 * callers see the contract's shape before U2.3 lands
 */
gboolean
lf_collision_world_move_capsule(
	LfCollisionWorld *self,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height,
	const gfloat     *motion,
	gfloat            step_height,
	gfloat            max_slope_degrees,
	LfCollisionMove  *out_move
){
	guint i;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(feet != NULL && motion != NULL && out_move != NULL, FALSE);

	(void)radius;
	(void)height;
	(void)step_height;
	(void)max_slope_degrees;
	memset(out_move, 0, sizeof(*out_move));
	for (i = 0; i < 3; i++)
		out_move->position[i] = feet[i] + motion[i];
	out_move->ground_normal[1] = 1.0f;
	return FALSE;
}

/* stub: no ground anywhere */
gboolean
lf_collision_world_probe_ground(
	LfCollisionWorld *self,
	const gfloat     *position,
	gfloat            max_drop,
	gfloat           *out_height
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	(void)max_drop;
	if (out_height != NULL)
		*out_height = 0.0f;
	return FALSE;
}

guint
lf_collision_world_get_triangle_count(LfCollisionWorld *self)
{
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), 0);

	return 0;
}

guint
lf_collision_world_get_object_count(LfCollisionWorld *self)
{
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), 0);

	return 0;
}
