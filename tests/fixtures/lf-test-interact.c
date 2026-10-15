/*
 * lf-test-interact.c - a synthetic RDB room of action objects and doors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-interact.h for the layout.
 */

#include "lf-test-interact.h"

#include <string.h>

guint64
lf_ti_load_id(LfTiObject which)
{
	return lf_scene_object_make_load_id(LF_TI_BLOCK, 0, (guint32)(100u * ((guint)which + 1u)));
}

/* a translation-only placement */
static void
placement(
	gfloat       x,
	gfloat       y,
	gfloat       z,
	LfTransform *out
){
	lf_transform_identity(out);
	out->m[12] = x;
	out->m[13] = y;
	out->m[14] = z;
}

/* creates, boxes and adds one object; returns it borrowed from @scene */
static LfSceneObject *
add_object(
	LfScene           *scene,
	LfTiObject         which,
	LfSceneObjectKind  kind,
	guint32            model_id,
	const LfTransform *transform,
	const gfloat      *min,
	const gfloat      *max
){
	g_autoptr(LfSceneObject) object = NULL;

	object = lf_scene_object_new(kind, model_id, lf_ti_load_id(which), transform);
	lf_scene_object_set_local_bounds(object, min, max);
	lf_scene_add_object(scene, object);
	return object;
}

/* an action record with the given fields, everything else empty */
static void
action_record(
	LfSceneObjectAction *out,
	LfActionKind         kind,
	gfloat               ax,
	gfloat               ay,
	gfloat               az,
	gint                 magnitude,
	gfloat               duration,
	guint                trigger_flags,
	gint                 next
){
	memset(out, 0, sizeof(*out));
	out->kind = kind;
	out->axis[0] = ax;
	out->axis[1] = ay;
	out->axis[2] = az;
	out->magnitude = magnitude;
	out->duration = duration;
	out->sound_index = -1;
	out->trigger_flags = trigger_flags;
	out->next_load_id = next >= 0 ? lf_ti_load_id((LfTiObject)next) : LF_SCENE_OBJECT_LOAD_ID_NONE;
}

/* a door record: lock, hinge, contract defaults for the swing */
static void
door_record(
	LfSceneObjectDoor *out,
	gint               lock,
	gfloat             hx,
	gfloat             hy,
	gfloat             hz
){
	memset(out, 0, sizeof(*out));
	out->lock_level = lock;
	out->start_lock_level = lock;
	out->open_angle = LF_ACTION_DOOR_OPEN_ANGLE;
	out->open_duration = LF_ACTION_DOOR_OPEN_DURATION;
	out->hinge[0] = hx;
	out->hinge[1] = hy;
	out->hinge[2] = hz;
}

void
lf_ti_fill_scene(LfScene *scene)
{
	static const gfloat small_min[3] = { -0.2f, -0.2f, -0.05f };
	static const gfloat small_max[3] = { 0.2f, 0.2f, 0.05f };
	static const gfloat door_min[3] = { -0.5f, 0.0f, -0.05f };
	static const gfloat door_max[3] = { 0.5f, 2.0f, 0.05f };
	static const gfloat side_min[3] = { -0.05f, 0.0f, -0.5f };
	static const gfloat side_max[3] = { 0.05f, 2.0f, 0.5f };
	static const gfloat exit_min[3] = { -0.1f, 0.0f, -0.5f };
	static const gfloat exit_max[3] = { 0.1f, 2.0f, 0.5f };
	static const gfloat shop_min[3] = { -0.5f, 0.0f, -0.1f };
	static const gfloat shop_max[3] = { 0.5f, 2.0f, 0.1f };
	static const gfloat ladder_bottom[3] = { 0.0f, 0.0f, 10.0f };
	static const gfloat ladder_top[3] = { 0.0f, 3.0f, 10.0f };
	LfTransform m;
	LfSceneObjectAction action;
	LfSceneObjectDoor door;
	LfBuildingKey key;
	LfSceneObject *object;

	/* lever -> platform -> bridge -> vault door */
	placement(0.0f, 1.7f, 2.0f, &m);
	object = add_object(scene, LF_TI_LEVER, LF_SCENE_OBJECT_KIND_ACTION, 1000, &m, small_min, small_max);
	action_record(&action, LF_ACTION_KIND_ACTIVATE, 0.0f, 0.0f, 0.0f, 0, 0.0f,
	              LF_ACTION_TRIGGER_FLAG_DIRECT, LF_TI_PLATFORM);
	lf_scene_object_set_action(object, &action);

	placement(10.0f, 0.0f, 0.0f, &m);
	object = add_object(scene, LF_TI_PLATFORM, LF_SCENE_OBJECT_KIND_ACTION, 1000, &m, small_min, small_max);
	action_record(&action, LF_ACTION_KIND_TRANSLATION, 0.0f, 1.0f, 0.0f, 64, 1.0f,
	              LF_ACTION_TRIGGER_FLAG_NONE, LF_TI_BRIDGE);
	lf_scene_object_set_action(object, &action);

	placement(20.0f, 0.0f, 0.0f, &m);
	object = add_object(scene, LF_TI_BRIDGE, LF_SCENE_OBJECT_KIND_ACTION, 1000, &m, small_min, small_max);
	action_record(&action, LF_ACTION_KIND_ROTATION, 0.0f, 1.0f, 0.0f, 512, 0.5f,
	              LF_ACTION_TRIGGER_FLAG_NONE, LF_TI_VAULT_DOOR);
	lf_scene_object_set_action(object, &action);

	placement(30.0f, 0.0f, 0.0f, &m);
	object = add_object(scene, LF_TI_VAULT_DOOR, LF_SCENE_OBJECT_KIND_DOOR, 9001, &m, door_min, door_max);
	door_record(&door, 5, 29.5f, 0.0f, 0.0f);
	lf_scene_object_set_door(object, &door);
	action_record(&action, LF_ACTION_KIND_OPEN_DOOR, 0.0f, 0.0f, 0.0f, 0, 0.0f,
	              LF_ACTION_TRIGGER_FLAG_NONE, -1);
	lf_scene_object_set_action(object, &action);

	/* plain doors */
	placement(0.0f, 0.0f, -3.0f, &m);
	object = add_object(scene, LF_TI_DOOR, LF_SCENE_OBJECT_KIND_DOOR, 9001, &m, door_min, door_max);
	door_record(&door, 0, -0.5f, 0.0f, -3.0f);
	lf_scene_object_set_door(object, &door);

	placement(3.0f, 0.0f, 0.0f, &m);
	object = add_object(scene, LF_TI_LOCKED_DOOR, LF_SCENE_OBJECT_KIND_DOOR, 9001, &m, side_min, side_max);
	door_record(&door, 7, 3.0f, 0.0f, -0.5f);
	lf_scene_object_set_door(object, &door);

	/* static doors */
	placement(-3.0f, 0.0f, 0.0f, &m);
	add_object(scene, LF_TI_EXIT_DOOR, LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, &m, exit_min, exit_max);

	placement(0.0f, 0.0f, 40.0f, &m);
	object = add_object(scene, LF_TI_SHOP_DOOR, LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, &m, shop_min, shop_max);
	key.block_x = 1;
	key.block_y = 2;
	key.record = 3;
	key.door_index = 0;
	lf_scene_object_set_building(object, &key);

	/* teleporter and its target (forward +Z turned to +X: yaw 90) */
	placement(50.0f, 0.0f, 0.0f, &m);
	object = add_object(scene, LF_TI_TELEPORTER, LF_SCENE_OBJECT_KIND_ACTION, 1000, &m, small_min, small_max);
	action_record(&action, LF_ACTION_KIND_TELEPORT, 0.0f, 0.0f, 0.0f, 0, 0.0f,
	              LF_ACTION_TRIGGER_FLAG_DIRECT, LF_TI_TELEPORT_TARGET);
	lf_scene_object_set_action(object, &action);

	placement(60.0f, 2.0f, 5.0f, &m);
	m.m[0] = 0.0f;
	m.m[2] = -1.0f;
	m.m[8] = 1.0f;
	m.m[10] = 0.0f;
	add_object(scene, LF_TI_TELEPORT_TARGET, LF_SCENE_OBJECT_KIND_ACTION, 0, &m, small_min, small_max);

	/* a riddle that would continue to the platform after an answer */
	placement(70.0f, 0.0f, 0.0f, &m);
	object = add_object(scene, LF_TI_RIDDLE, LF_SCENE_OBJECT_KIND_ACTION, 1000, &m, small_min, small_max);
	action_record(&action, LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT, 0.0f, 0.0f, 0.0f, 4, 0.0f,
	              LF_ACTION_TRIGGER_FLAG_DIRECT, LF_TI_PLATFORM);
	lf_scene_object_set_action(object, &action);

	lf_scene_add_marker(scene, LF_SCENE_MARKER_LADDER_BOTTOM, ladder_bottom);
	lf_scene_add_marker(scene, LF_SCENE_MARKER_LADDER_TOP, ladder_top);
}

LfSceneObject *
lf_ti_object(
	LfScene    *scene,
	LfTiObject  which
){
	return lf_scene_find_object(scene, lf_ti_load_id(which));
}
