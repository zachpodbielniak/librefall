/*
 * lf-action-system.c - RDB action chains and action doors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0).  U2.5 ports Daggerfall Unity's
 * DaggerfallAction and DaggerfallActionDoor (MIT) here.  The stub keeps
 * its collaborators; triggering reports LF_ERROR_NOT_IMPLEMENTED.
 */

#include "librefall.h"

struct _LfActionSystem {
	GObject           parent_instance;

	LfHookBus        *hooks;      /* owned */
	LfWorld          *world;      /* owned, nullable */
	LfScene          *scene;      /* owned, nullable */
	LfCollisionWorld *collision;  /* owned, nullable */
};

G_DEFINE_FINAL_TYPE(LfActionSystem, lf_action_system, G_TYPE_OBJECT)

enum {
	SIGNAL_MESSAGE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_action_system_dispose(GObject *object)
{
	LfActionSystem *self;

	self = LF_ACTION_SYSTEM(object);
	g_clear_object(&self->collision);
	g_clear_object(&self->scene);
	g_clear_object(&self->world);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_action_system_parent_class)->dispose(object);
}

static void
lf_action_system_class_init(LfActionSystemClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_action_system_dispose;

	/* documented in the header (LfActionSystem::message); emitted from U2.5 */
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_action_system_init(LfActionSystem *self)
{
	(void)self;
}

/*
 * lf_action_system_new:
 * Following the world's space-changed signal is U2.5's; the stub only
 * keeps the reference.
 */
LfActionSystem *
lf_action_system_new(
	LfHookBus *hooks,
	LfWorld   *world
){
	LfActionSystem *self;

	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(world == NULL || LF_IS_WORLD(world), NULL);

	self = (LfActionSystem *)g_object_new(LF_TYPE_ACTION_SYSTEM, NULL);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->world = world != NULL ? (LfWorld *)g_object_ref(world) : NULL;
	return self;
}

void
lf_action_system_set_scene(
	LfActionSystem *self,
	LfScene        *scene
){
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));
	g_return_if_fail(scene == NULL || LF_IS_SCENE(scene));

	g_set_object(&self->scene, scene);
}

void
lf_action_system_set_collision_world(
	LfActionSystem   *self,
	LfCollisionWorld *collision
){
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));
	g_return_if_fail(collision == NULL || LF_IS_COLLISION_WORLD(collision));

	g_set_object(&self->collision, collision);
}

/* stub: U2.5 */
gboolean
lf_action_system_trigger(
	LfActionSystem  *self,
	LfSceneObject   *object,
	GError         **error
){
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.5)", G_STRFUNC);
	return FALSE;
}

/* stub: U2.5 */
gboolean
lf_action_system_toggle_door(
	LfActionSystem  *self,
	LfSceneObject   *door,
	GError         **error
){
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(door), FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.5)", G_STRFUNC);
	return FALSE;
}

/* stub: U2.5 */
void
lf_action_system_set_door_lock(
	LfActionSystem *self,
	LfSceneObject  *door,
	gint            lock_level
){
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));
	g_return_if_fail(LF_IS_SCENE_OBJECT(door));

	(void)lock_level;
}

/* stub: nothing moves before U2.5 */
gboolean
lf_action_system_is_moving(
	LfActionSystem *self,
	LfSceneObject  *object
){
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);

	return FALSE;
}

/* stub: nothing to animate */
void
lf_action_system_update(
	LfActionSystem *self,
	gfloat          delta
){
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));

	(void)delta;
}

/* stub: nothing to forget */
void
lf_action_system_reset(LfActionSystem *self)
{
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));
}
