/*
 * lf-dungeon-builder.c - lay out RDB dungeon blocks and whole dungeons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Utility/RDBLayout.cs
 * (AddModels, AddActionDoors, AddActionModelHelper, AddActionFlatHelper,
 * AddAction, GetTranslationActionVector, GetRotationActionVector,
 * IsActionDoor, HasAction), Internal/DaggerfallDungeon.cs and
 * DungeonTextureTables.cs.
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Scene geometry (M2, U2.2): static models go to the batch and the
 * collision sink; action models, action doors and the flats an action
 * chain needs become scene objects with stable load ids, their action
 * records resolved to engine space and to load ids; door faces become
 * static doors.  See docs/world/dungeons.org.
 *
 * Lights (M4, U4.6; RDBLayout.AddLights / AddLight, PlayerEnterExit's
 * castle block and special area checks): every LIGHT object becomes a
 * scene light of its radius; light flats (TEXTURE.210) not standing at a
 * LIGHT object of their block become flat lights; castle blocks (start
 * marker magnitude != 0) and Daggerfall's treasure room block become
 * lighting zones.  See docs/world/lighting.org.
 *
 * Water (movement lane; DaggerfallBillboard's start marker summary,
 * DaggerfallDungeon.LayoutDungeon and RDBLayout.AddWater): a block whose
 * start marker carries a water level (its sound index) gets a water
 * plane over its whole square in the collision sink, tagged
 * LF_COLLISION_TAG_WATER.  See docs/physics/water.org.
 */

#include "librefall.h"
#include "world/lf-scene-geometry-private.h"
#include "world/lf-lighting-private.h"

#include <math.h>
#include <string.h>

/* editor flats in TEXTURE.199 */
#define EDITOR_ENTER_MARKER     (8)
#define EDITOR_START_MARKER     (10)
#define EDITOR_RANDOM_MONSTER   (15)
#define EDITOR_FIXED_MONSTER    (16)
#define EDITOR_RANDOM_TREASURE  (19)
#define FIXED_TREASURE_ARCHIVE  (216)

/* RDBLayout special models */
#define RED_BRICK_DOOR_MODEL    (72100)
#define MIN_TAPESTRY_MODEL      (42500)
#define MAX_TAPESTRY_MODEL      (42571)

/* DFU RdbActionAxes */
#define AXIS_NEGATIVE_X         (1)
#define AXIS_POSITIVE_X         (2)
#define AXIS_NEGATIVE_Y         (3)
#define AXIS_POSITIVE_Y         (4)
#define AXIS_NEGATIVE_Z         (5)
#define AXIS_POSITIVE_Z         (6)

/* AddAction: the ±X/Y/Z action kinds move axis byte * 8 units over
 * classic duration 50 */
#define AXIS_KIND_DURATION      (50.0f)
#define AXIS_KIND_SCALE         (8)

/* classic durations are in 1/20 s (DaggerfallAction.Duration) */
#define CLASSIC_TICKS_PER_SECOND (20.0f)

/* classic angle units per turn */
#define CLASSIC_ANGLE_UNITS     (2048.0f)

/* load id offsets of dungeon static doors: flagged so they never meet
 * an object position (objects use their position, as DFU) */
#define STATIC_DOOR_OFFSET_FLAG (0x80000000u)

/* side of the trigger box of an action flat whose texture is missing */
#define FLAT_TRIGGER_SIDE       (0.5f)

/* PlayerEnterExit.SpecialAreaCheck: Daggerfall's treasure room */
#define SPECIAL_AREA_BLOCK      "S0000161.RDB"

/* lock levels by the high nibble of the trigger/lock word (AddActionDoor) */
static const gint lock_values[16] = {
	0x00, 0x02, 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x0E,
	0x10, 0x12, 0x14, 0x19, 0x1E, 0x32, 0x80, 0xFF
};

/*
 * BlockBuild:
 * State of one RDB block while it is laid out: the load id scope and
 * grid, the block offsets some action targets (links point at offsets
 * anywhere in the block), and the scene objects created so far with
 * their raw next offsets.
 */
typedef struct {
	LfRdbBlock  *block;
	const gchar *scope;
	guint        grid;
	gint         block_x;    /* layout grid position (spawn records) */
	gint         block_z;
	GHashTable  *targets;    /* gint32 offset set */
	GHashTable  *created;    /* gint32 offset -> LfSceneObject * (scene owns) */
	GArray      *pending;    /* PendingLink */
	GArray      *lights;     /* LfSceneLight of LIGHT objects (M4) */
	GArray      *flat_lights; /* LfSceneLight of light flats, merged at the end */
	gboolean     castle;     /* a start marker flags a castle block */
} BlockBuild;

typedef struct {
	gint32 from;
	gint32 to;
} PendingLink;

static const gint default_texture_table[LF_DUNGEON_TEXTURE_TABLE_LENGTH] = {
	119, 120, 122, 123, 124, 168
};

const gint *
lf_dungeon_default_texture_table(void)
{
	return default_texture_table;
}

/*
 * model_matrix:
 * RDBLayout.GetModelMatrix: identity * T(position) * Rz * Rx * Ry, in
 * Unity space, with angles -rotation / RotationDivisor.
 */
static void
model_matrix(
	const LfRdbObject *obj,
	LfTransform       *out
){
	gfloat pos[3];
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
	LfTransform rx;
	LfTransform ry;
	LfTransform rz;

	pos[0] = (gfloat)obj->x_pos * LF_WORLD_SCALE;
	pos[1] = -(gfloat)obj->y_pos * LF_WORLD_SCALE;
	pos[2] = (gfloat)obj->z_pos * LF_WORLD_SCALE;
	lf_transform_unity_trs(pos, none, NULL, out);

	lf_transform_rotation(0, -(gfloat)obj->resources.model_resource.x_rotation /
	                         LF_BLOCKS_ROTATION_DIVISOR, &rx);
	lf_transform_rotation(1, -(gfloat)obj->resources.model_resource.y_rotation /
	                         LF_BLOCKS_ROTATION_DIVISOR, &ry);
	lf_transform_rotation(2, -(gfloat)obj->resources.model_resource.z_rotation /
	                         LF_BLOCKS_ROTATION_DIVISOR, &rz);

	lf_transform_multiply(out, &rz, out);
	lf_transform_multiply(out, &rx, out);
	lf_transform_multiply(out, &ry, out);
}

/* the engine position of a flat or light object (centre, not base) */
static void
point_position(
	const LfRdbObject *obj,
	const gfloat      *origin,
	gfloat            *engine
){
	engine[0] = origin[0] + (gfloat)obj->x_pos * LF_WORLD_SCALE;
	engine[1] = origin[1] - (gfloat)obj->y_pos * LF_WORLD_SCALE;
	engine[2] = -(origin[2] + (gfloat)obj->z_pos * LF_WORLD_SCALE);
}

/* RDBLayout.HasAction */
static gboolean
has_action(const LfRdbObject *obj)
{
	return obj->resources.model_resource.action_resource.flags != 0;
}

/* RDBLayout.IsActionDoor */
static gboolean
is_action_door(const LfRdbModelReference *ref)
{
	if (ref->model_id_num == RED_BRICK_DOOR_MODEL)
		return FALSE;
	return g_strcmp0(ref->description, "DOR") == 0 ||
	       g_strcmp0(ref->description, "DDR") == 0 ||
	       g_strcmp0(ref->description, "NEW") == 0 ||
	       g_strcmp0(ref->description, "CAV") == 0;
}

/* whether a classic action byte is an LfActionKind member (DFU Enum.IsDefined) */
static gboolean
is_action_kind(gint value)
{
	GEnumClass *klass;
	gboolean known;

	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_ACTION_KIND);
	known = g_enum_get_value(klass, value) != NULL;
	g_type_class_unref(klass);
	return known;
}

/* DFU RdbTriggerFlags members; other values mean "none" */
static guint
trigger_flags(guint raw)
{
	switch (raw) {
	case 0x01:
	case 0x02:
	case 0x03:
	case 0x05:
	case 0x06:
	case 0x08:
	case 0x09:
	case 0x0A:
		return raw;
	default:
		return 0;
	}
}

/* sets @axis to the unit vector of @v, or zero */
static void
set_axis(
	gfloat       *axis,
	const gfloat *v
){
	gfloat len;
	guint k;

	len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	for (k = 0; k < 3; k++)
		axis[k] = len > 0.0f ? v[k] / len : 0.0f;
}

/*
 * translation_vector:
 * RDBLayout.GetTranslationActionVector, Unity space (the axis signs are
 * DFU's: classic X and Z run opposite to Unity's).
 */
static void
translation_vector(
	gint    axis,
	gfloat  magnitude,
	gfloat *v
){
	v[0] = 0.0f;
	v[1] = 0.0f;
	v[2] = 0.0f;
	switch (axis) {
	case AXIS_NEGATIVE_X:
		v[0] = magnitude;
		break;
	case AXIS_NEGATIVE_Y:
		v[1] = -magnitude;
		break;
	case AXIS_NEGATIVE_Z:
		v[2] = magnitude;
		break;
	case AXIS_POSITIVE_X:
		v[0] = -magnitude;
		break;
	case AXIS_POSITIVE_Y:
		v[1] = magnitude;
		break;
	case AXIS_POSITIVE_Z:
		v[2] = -magnitude;
		break;
	default:
		break;
	}
}

/*
 * set_translation:
 * Unity world vector -> engine (Z mirrored) unit axis; the magnitude is
 * kept in Daggerfall units.
 */
static void
set_translation(
	LfSceneObjectAction *action,
	gint                 axis,
	gint                 magnitude
){
	gfloat unity[3];
	gfloat engine[3];

	translation_vector(axis, (gfloat)magnitude, unity);
	engine[0] = unity[0];
	engine[1] = unity[1];
	engine[2] = -unity[2];
	set_axis(action->axis, engine);
	action->magnitude = ABS(magnitude);
}

/*
 * set_rotation:
 * RDBLayout.GetRotationActionVector gives local Unity Euler degrees
 * about one axis (DaggerfallAction turns in Space.Self).  A turn by
 * angle t about local Unity axis e is a turn by t about the world axis
 * a = R e (R: the object's Unity rotation) through the object's origin.
 * Conjugating by the Z mirror S (engine = S unity S) gives a turn by t
 * about -S a, since S is a reflection.  The angle goes back to classic
 * units so the record stays in classic terms.
 */
static void
set_rotation(
	LfSceneObjectAction *action,
	const gfloat        *euler,
	const LfTransform   *unity_world
){
	gfloat world[3];
	gfloat engine[3];
	gfloat degrees;
	guint idx;
	guint k;

	degrees = 0.0f;
	idx = 0;
	for (k = 0; k < 3; k++) {
		if (euler[k] != 0.0f) {
			idx = k;
			degrees = euler[k];
			break;
		}
	}
	if (degrees == 0.0f) {
		memset(action->axis, 0, sizeof(action->axis));
		action->magnitude = 0;
		return;
	}

	/* column idx of the rotation part, signed like the angle */
	for (k = 0; k < 3; k++)
		world[k] = unity_world->m[idx * 4 + k] * (degrees < 0.0f ? -1.0f : 1.0f);
	engine[0] = -world[0];
	engine[1] = -world[1];
	engine[2] = world[2];
	set_axis(action->axis, engine);
	action->magnitude = (gint)lroundf(fabsf(degrees) * CLASSIC_ANGLE_UNITS / 360.0f);
}

/*
 * fill_action:
 * RDBLayout.AddAction: kind and trigger from the classic bytes
 * (unknown values mean none), then the movement vector for the
 * translating and rotating kinds, including DFU's per-model hacks
 * (TRP axis 13, coffin LID, WHEel).  @unity_world is the object's
 * Unity-space matrix (rotation axes follow it).
 */
static void
fill_action(
	LfSceneObjectAction *action,
	const gchar         *description,
	gint                 action_byte,
	gint                 axis_raw,
	gfloat               duration,
	gint                 magnitude,
	gint                 sound_index,
	guint                trigger_raw,
	const LfTransform   *unity_world
){
	memset(action, 0, sizeof(*action));
	action->kind = is_action_kind(action_byte) ? (LfActionKind)action_byte : LF_ACTION_KIND_NONE;
	action->duration = duration / CLASSIC_TICKS_PER_SECOND;
	action->magnitude = ABS(magnitude);
	action->sound_index = sound_index > 0 ? sound_index : -1;
	action->trigger_flags = trigger_flags(trigger_raw);

	switch (action->kind) {
	case LF_ACTION_KIND_TRANSLATION:
		set_translation(action, axis_raw, magnitude);
		break;
	case LF_ACTION_KIND_POSITIVE_X:
		set_translation(action, AXIS_POSITIVE_X, axis_raw * AXIS_KIND_SCALE);
		action->duration = AXIS_KIND_DURATION / CLASSIC_TICKS_PER_SECOND;
		break;
	case LF_ACTION_KIND_NEGATIVE_X:
		set_translation(action, AXIS_NEGATIVE_X, axis_raw * AXIS_KIND_SCALE);
		action->duration = AXIS_KIND_DURATION / CLASSIC_TICKS_PER_SECOND;
		break;
	case LF_ACTION_KIND_POSITIVE_Y:
		set_translation(action, AXIS_POSITIVE_Y, axis_raw * AXIS_KIND_SCALE);
		action->duration = AXIS_KIND_DURATION / CLASSIC_TICKS_PER_SECOND;
		break;
	case LF_ACTION_KIND_NEGATIVE_Y:
		set_translation(action, AXIS_NEGATIVE_Y, axis_raw * AXIS_KIND_SCALE);
		action->duration = AXIS_KIND_DURATION / CLASSIC_TICKS_PER_SECOND;
		break;
	case LF_ACTION_KIND_POSITIVE_Z:
		set_translation(action, AXIS_POSITIVE_Z, axis_raw * AXIS_KIND_SCALE);
		action->duration = AXIS_KIND_DURATION / CLASSIC_TICKS_PER_SECOND;
		break;
	case LF_ACTION_KIND_NEGATIVE_Z:
		set_translation(action, AXIS_NEGATIVE_Z, axis_raw * AXIS_KIND_SCALE);
		action->duration = AXIS_KIND_DURATION / CLASSIC_TICKS_PER_SECOND;
		break;
	case LF_ACTION_KIND_ROTATION: {
		gfloat euler[3];
		gfloat amount;
		gint axis;

		/* GetRotationActionVector, with its TRP special case */
		axis = axis_raw;
		amount = (gfloat)magnitude;
		if (axis_raw == 13 && g_strcmp0(description, "TRP") == 0) {
			axis = AXIS_NEGATIVE_X;
			amount = 400.0f;
		}
		euler[0] = 0.0f;
		euler[1] = 0.0f;
		euler[2] = 0.0f;
		switch (axis) {
		case AXIS_NEGATIVE_X:
			euler[0] = -amount;
			break;
		case AXIS_NEGATIVE_Y:
			euler[1] = -amount;
			break;
		case AXIS_NEGATIVE_Z:
			euler[2] = -amount;
			break;
		case AXIS_POSITIVE_X:
			euler[0] = amount;
			break;
		case AXIS_POSITIVE_Y:
			euler[1] = amount;
			break;
		case AXIS_POSITIVE_Z:
			euler[2] = amount;
			break;
		default:
			break;
		}
		euler[0] /= LF_BLOCKS_ROTATION_DIVISOR;
		euler[1] /= LF_BLOCKS_ROTATION_DIVISOR;
		euler[2] /= LF_BLOCKS_ROTATION_DIVISOR;

		/* AddAction's description hacks replace the rotation */
		if (g_strcmp0(description, "LID") == 0) {
			euler[0] = 0.0f;
			euler[1] = 0.0f;
			euler[2] = -90.0f;
		} else if (g_strcmp0(description, "WHE") == 0) {
			euler[0] = 0.0f;
			euler[1] = -360.0f;
			euler[2] = 0.0f;
		}
		set_rotation(action, euler, unity_world);
		break;
	}
	case LF_ACTION_KIND_SET_GLOBAL_VAR:
		/* DaggerfallAction.SetGlobalVar: the variable is the raw axis
		 * value (Lysandus' tomb sets 43, "Lysandus satisfied") */
		action->magnitude = MAX(axis_raw, 0);
		break;
	default:
		break;
	}
}

/* --- per block state --- */

static void
block_build_init(
	BlockBuild *bb,
	LfRdbBlock *block,
	gint        block_x,
	gint        block_z
){
	const gchar *name;
	guint root;

	name = lf_rdb_block_get_name(block);
	bb->block = block;
	bb->scope = name != NULL ? name : "RDB";
	/* the grid makes ids unique when a dungeon repeats a block */
	bb->grid = (((guint)block_x & 0xffffu) << 16) | ((guint)block_z & 0xffffu);
	bb->block_x = block_x;
	bb->block_z = block_z;
	bb->targets = g_hash_table_new(g_direct_hash, g_direct_equal);
	bb->created = g_hash_table_new(g_direct_hash, g_direct_equal);
	bb->pending = g_array_new(FALSE, FALSE, sizeof(PendingLink));
	bb->lights = g_array_new(FALSE, FALSE, sizeof(LfSceneLight));
	bb->flat_lights = g_array_new(FALSE, FALSE, sizeof(LfSceneLight));
	bb->castle = FALSE;

	/* every offset an action points at (models with an action record,
	 * flats with an action byte) */
	for (root = 0; root < lf_rdb_block_get_root_count(block); root++) {
		const LfRdbObject *objects;
		guint n;
		guint i;

		objects = lf_rdb_block_get_objects(block, root, &n);
		for (i = 0; i < n; i++) {
			gint32 next;

			next = -1;
			if (objects[i].type == LF_RDB_RESOURCE_TYPE_MODEL && has_action(&objects[i]))
				next = objects[i].resources.model_resource.action_resource.next_object_offset;
			else if (objects[i].type == LF_RDB_RESOURCE_TYPE_FLAT &&
			         objects[i].resources.flat_resource.action > 0)
				next = objects[i].resources.flat_resource.next_object_offset;
			if (next >= 0)
				g_hash_table_add(bb->targets, GINT_TO_POINTER(next));
		}
	}
}

static void
block_build_clear(BlockBuild *bb)
{
	g_hash_table_unref(bb->targets);
	g_hash_table_unref(bb->created);
	g_array_unref(bb->pending);
	g_array_unref(bb->lights);
	g_array_unref(bb->flat_lights);
}

/* the load id of the block object at @offset */
static guint64
object_load_id(
	BlockBuild *bb,
	gint32      offset
){
	return lf_scene_object_make_load_id(bb->scope, bb->grid, (guint32)offset);
}

/*
 * register_object:
 * Adds a created object to the scene and remembers it for linking;
 * @next is the raw offset its action targets (negative for none).
 */
static void
register_object(
	LfScene       *scene,
	BlockBuild    *bb,
	gint32         offset,
	LfSceneObject *object,
	gint32         next
){
	lf_scene_add_object(scene, object);
	g_hash_table_insert(bb->created, GINT_TO_POINTER(offset), object);
	if (next >= 0) {
		PendingLink link;

		link.from = offset;
		link.to = next;
		g_array_append_val(bb->pending, link);
	}
}

/*
 * resolve_links:
 * DaggerfallDungeon links actions through the block's action link
 * dictionary: next/previous offsets become the targets' load ids.  A
 * link to an object that is not linkable (DFU never put it in the
 * dictionary) stays 0.  The previous link of a target is set by its
 * first source (DFU: first match wins).
 */
static void
resolve_links(BlockBuild *bb)
{
	guint i;

	for (i = 0; i < bb->pending->len; i++) {
		PendingLink *link;
		LfSceneObject *from;
		LfSceneObject *to;
		const LfSceneObjectAction *current;
		LfSceneObjectAction action;

		link = &g_array_index(bb->pending, PendingLink, i);
		from = (LfSceneObject *)g_hash_table_lookup(bb->created, GINT_TO_POINTER(link->from));
		to = (LfSceneObject *)g_hash_table_lookup(bb->created, GINT_TO_POINTER(link->to));
		if (from == NULL || to == NULL || from == to)
			continue;

		current = lf_scene_object_get_action(from);
		if (current == NULL)
			continue;
		action = *current;
		action.next_load_id = lf_scene_object_get_load_id(to);
		lf_scene_object_set_action(from, &action);

		current = lf_scene_object_get_action(to);
		if (current != NULL && current->previous_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE) {
			action = *current;
			action.previous_load_id = lf_scene_object_get_load_id(from);
			lf_scene_object_set_action(to, &action);
		}
	}
}

/* --- models --- */

/* the action record of an RDB model (RDBLayout.AddActionModelHelper) */
static void
model_action(
	const LfRdbObject         *obj,
	const LfRdbModelReference *ref,
	const LfTransform         *unity_world,
	LfSceneObjectAction       *action
){
	const LfRdbModelResource *model;

	model = &obj->resources.model_resource;
	fill_action(action, ref->description, model->action_resource.flags,
	            (gint)model->action_resource.axis, (gfloat)model->action_resource.duration,
	            (gint)model->action_resource.magnitude, (gint)model->sound_index,
	            model->trigger_flag_starting_lock, unity_world);
}

/*
 * add_action_door:
 * RDBLayout.AddActionDoor: a DOOR scene object at the model matrix,
 * locked by the high nibble of the trigger/lock word; with an action
 * record of its own it also carries the action (and can be linked).
 */
static gboolean
add_action_door(
	LfScene                   *scene,
	BlockBuild                *bb,
	const LfRdbObject         *obj,
	const LfRdbModelReference *ref,
	const LfTransform         *unity_world,
	GError                   **error
){
	g_autoptr(LfSceneObject) object = NULL;
	LfSceneObjectDoor door;
	LfTransform engine;
	gint32 next;

	lf_transform_from_unity(unity_world, &engine);
	object = lf_scene_geometry_new_model_object(scene, LF_SCENE_OBJECT_KIND_DOOR,
	                                            ref->model_id_num,
	                                            object_load_id(bb, obj->position),
	                                            &engine, error);
	if (object == NULL)
		return FALSE;

	door.lock_level = lock_values[(obj->resources.model_resource.trigger_flag_starting_lock >> 4) &
	                              0x0fu];
	door.start_lock_level = door.lock_level;
	door.open_angle = LF_ACTION_DOOR_OPEN_ANGLE;
	door.open_duration = LF_ACTION_DOOR_OPEN_DURATION;
	door.hinge[0] = engine.m[12];
	door.hinge[1] = engine.m[13];
	door.hinge[2] = engine.m[14];
	lf_scene_object_set_door(object, &door);

	next = -1;
	if (has_action(obj)) {
		LfSceneObjectAction action;

		model_action(obj, ref, unity_world, &action);
		lf_scene_object_set_action(object, &action);
		next = obj->resources.model_resource.action_resource.next_object_offset;
	}
	register_object(scene, bb, obj->position, object, next);
	return TRUE;
}

/*
 * add_model:
 * RDBLayout.AddModels + AddActionDoors for one model object: exit doors
 * only in the starting block, action doors and models with an action
 * record as scene objects, everything else static (exit doors and
 * tapestries drawn without collision, as DFU gives them no collider).
 * Door faces of every non action door model become static doors.
 */
static gboolean
add_model(
	LfScene            *scene,
	BlockBuild         *bb,
	const LfRdbObject  *obj,
	const LfTransform  *origin,
	gboolean            starting_block,
	GError            **error
){
	const LfRdbModelReference *refs;
	const LfRdbModelReference *ref;
	guint n_refs;
	guint index;
	guint32 model_id;
	LfTransform local;
	LfTransform engine;
	g_autoptr(GError) failure = NULL;
	LfMesh *mesh;
	gboolean collide;

	refs = lf_rdb_block_get_model_references(bb->block, &n_refs);
	index = obj->resources.model_resource.model_index;
	if (index >= n_refs) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: model reference %u out of range",
		            lf_rdb_block_get_name(bb->block), index);
		return FALSE;
	}
	ref = &refs[index];

	model_id = ref->model_id_num;
	if (model_id == 0)
		return TRUE;
	if (model_id == LF_DUNGEON_EXIT_DOOR_MODEL && !starting_block)
		return TRUE;

	model_matrix(obj, &local);
	lf_transform_multiply(origin, &local, &local);

	if (is_action_door(ref))
		return add_action_door(scene, bb, obj, ref, &local, error);

	lf_transform_from_unity(&local, &engine);
	mesh = lf_assets_get_mesh(lf_scene_get_assets(scene), model_id, &failure);
	if (mesh == NULL) {
		/* a mod's model no ARCH3D has is left out, not the dungeon */
		if (lf_assets_skip_missing_model(lf_scene_get_assets(scene), model_id, failure))
			return TRUE;
		g_propagate_error(error, g_steal_pointer(&failure));
		return FALSE;
	}

	if (has_action(obj)) {
		g_autoptr(LfSceneObject) object = NULL;
		LfSceneObjectAction action;

		object = lf_scene_geometry_new_model_object(scene, LF_SCENE_OBJECT_KIND_ACTION,
		                                            model_id,
		                                            object_load_id(bb, obj->position),
		                                            &engine, error);
		if (object == NULL)
			return FALSE;
		model_action(obj, ref, &local, &action);
		lf_scene_object_set_action(object, &action);
		register_object(scene, bb, obj->position, object,
		                obj->resources.model_resource.action_resource.next_object_offset);
	} else {
		collide = model_id != LF_DUNGEON_EXIT_DOOR_MODEL &&
		          !(model_id >= MIN_TAPESTRY_MODEL && model_id <= MAX_TAPESTRY_MODEL);
		if (!lf_scene_geometry_add_static_mesh(scene, mesh, model_id, &engine, collide, error))
			return FALSE;
		/* M24: a model with no action record that an action points at
		 * (a teleporter's destination): a model-less object in its place
		 * too, so the link holds.  DFU keeps only action models and editor
		 * flats in its link dictionary, and the teleporter in Medora's
		 * chamber of Direnni Tower ("there is nothing but a teleporter
		 * here, go through it") led nowhere: its target is such a model */
		if (g_hash_table_contains(bb->targets, GINT_TO_POINTER(obj->position))) {
			g_autoptr(LfSceneObject) target = NULL;
			LfSceneObjectAction none;
			gfloat min[3] = { -0.25f, -0.25f, -0.25f };
			gfloat max[3] = { 0.25f, 0.25f, 0.25f };

			target = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0, object_load_id(bb, obj->position), &engine);
			lf_scene_object_set_local_bounds(target, min, max);
			fill_action(&none, ref->description, 0, 0, 0.0f, 0, 0, 0, &local);
			lf_scene_object_set_action(target, &none);
			register_object(scene, bb, obj->position, target, -1);
		}
	}

	lf_scene_geometry_add_static_doors(scene, mesh, &engine, bb->scope, bb->grid,
	                                   STATIC_DOOR_OFFSET_FLAG |
	                                   ((guint32)obj->position << 8),
	                                   NULL, NULL);
	return TRUE;
}

/* --- flats --- */

/*
 * add_flat_object:
 * Flats with an action byte (RDBLayout.AddActionFlatHelper) and editor
 * flats some action targets (teleport destinations; DFU puts every
 * editor flat in the link dictionary) become model-less ACTION
 * objects at the flat centre, with the billboard's box as their
 * trigger volume.  Their action record exists even without an action
 * (kind none) so links can be stored.
 */
static void
add_flat_object(
	LfScene            *scene,
	BlockBuild         *bb,
	const LfRdbObject  *obj,
	const gfloat       *engine_centre
){
	g_autoptr(LfSceneObject) object = NULL;
	const LfRdbFlatResource *flat;
	LfSceneObjectAction action;
	LfTransform engine;
	LfTransform unity;
	gfloat width;
	gfloat height;
	gfloat min[3];
	gfloat max[3];
	gint32 next;

	flat = &obj->resources.flat_resource;
	lf_transform_identity(&engine);
	engine.m[12] = engine_centre[0];
	engine.m[13] = engine_centre[1];
	engine.m[14] = engine_centre[2];
	lf_transform_from_unity(&engine, &unity);

	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0,
	                             object_load_id(bb, obj->position), &engine);
	if (!lf_assets_get_billboard_size(lf_scene_get_assets(scene), (guint)flat->texture_archive,
	                                  (guint)flat->texture_record, &width, &height, NULL)) {
		width = FLAT_TRIGGER_SIDE;
		height = FLAT_TRIGGER_SIDE;
	}
	min[0] = -width / 2.0f;
	min[1] = -height / 2.0f;
	min[2] = -width / 2.0f;
	max[0] = width / 2.0f;
	max[1] = height / 2.0f;
	max[2] = width / 2.0f;
	lf_scene_object_set_local_bounds(object, min, max);

	next = -1;
	if (flat->action > 0) {
		/* AddActionFlatHelper passes the magnitude as the axis too */
		fill_action(&action, "FLT", (gint)flat->action, (gint)flat->magnitude, 0.0f,
		            (gint)flat->magnitude, (gint)flat->sound_index, (guint)flat->flags, &unity);
		next = flat->next_object_offset;
	} else {
		fill_action(&action, "FLT", 0, 0, 0.0f, 0, 0, 0, &unity);
	}
	lf_scene_object_set_action(object, &action);
	register_object(scene, bb, obj->position, object, next);
}

/*
 * add_spawn:
 * Records an M3 spawn marker (enemy or treasure) for the entity manager
 * and the loot system: DFU RDBLayout places fixed enemies at 199.16,
 * random enemies at 199.15, random treasure at 199.19 and keeps the
 * TEXTURE.216 piles as fixed treasure.  The marker's object load id is
 * the spawned thing's save id.
 */
static void
add_spawn(
	LfScene           *scene,
	BlockBuild        *bb,
	const LfRdbObject *obj,
	LfSpawnKind        kind,
	const gfloat      *engine,
	gboolean           starting_block
){
	LfSceneSpawn spawn;

	memset(&spawn, 0, sizeof(spawn));
	spawn.kind = kind;
	spawn.load_id = object_load_id(bb, obj->position);
	spawn.position[0] = engine[0];
	spawn.position[1] = engine[1];
	spawn.position[2] = engine[2];
	spawn.texture_archive = obj->resources.flat_resource.texture_archive;
	spawn.texture_record = obj->resources.flat_resource.texture_record;
	spawn.faction_or_mobile_id = obj->resources.flat_resource.faction_or_mobile_id;
	spawn.flags = obj->resources.flat_resource.flags;
	spawn.sound_index = obj->resources.flat_resource.sound_index;
	spawn.block_x = bb->block_x;
	spawn.block_z = bb->block_z;
	spawn.starting_block = starting_block;
	lf_scene_add_spawn(scene, &spawn);
}

static gboolean
add_flat(
	LfScene            *scene,
	BlockBuild         *bb,
	const LfRdbObject  *obj,
	const gfloat       *origin,
	gboolean            starting_block,
	GError            **error
){
	gint archive;
	gint record;
	gfloat engine[3];
	gboolean linkable;

	archive = obj->resources.flat_resource.texture_archive;
	record = obj->resources.flat_resource.texture_record;
	point_position(obj, origin, engine);

	/* action flats and editor flats some action targets are objects too */
	linkable = obj->resources.flat_resource.action > 0 ||
	           (archive == LF_CLIMATE_ARCHIVE_EDITOR_FLATS &&
	            g_hash_table_contains(bb->targets, GINT_TO_POINTER(obj->position)));
	if (linkable)
		add_flat_object(scene, bb, obj, engine);

	/* editor flats are invisible markers in game */
	if (archive == LF_CLIMATE_ARCHIVE_EDITOR_FLATS) {
		/* DaggerfallBillboard: any block's start marker with a magnitude
		 * makes the block a castle block (its own ambient light) */
		if (record == EDITOR_START_MARKER && obj->resources.flat_resource.magnitude != 0)
			bb->castle = TRUE;
		/* DaggerfallDungeon.LayoutDungeon reads the start and enter markers of the
		 * starting block only; every other block's editor flats are inert */
		if (record == EDITOR_START_MARKER && starting_block)
			lf_scene_add_marker(scene, LF_SCENE_MARKER_START, engine);
		else if (record == EDITOR_ENTER_MARKER && starting_block)
			lf_scene_add_marker(scene, LF_SCENE_MARKER_ENTER, engine);
		else if (record == EDITOR_FIXED_MONSTER)
			add_spawn(scene, bb, obj, LF_SPAWN_KIND_FIXED_ENEMY, engine, starting_block);
		else if (record == EDITOR_RANDOM_MONSTER)
			add_spawn(scene, bb, obj, LF_SPAWN_KIND_RANDOM_ENEMY, engine, starting_block);
		else if (record == EDITOR_RANDOM_TREASURE)
			add_spawn(scene, bb, obj, LF_SPAWN_KIND_RANDOM_TREASURE, engine, starting_block);
		return TRUE;
	}

	/* fixed treasure markers are replaced by loot piles (LfLootSystem) */
	if (archive == FIXED_TREASURE_ARCHIVE) {
		add_spawn(scene, bb, obj, LF_SPAWN_KIND_FIXED_TREASURE, engine, starting_block);
		return TRUE;
	}

	if (archive == LF_CLIMATE_ARCHIVE_LIGHTS) {
		LfSceneLight light;

		lf_scene_add_marker(scene, LF_SCENE_MARKER_LIGHT, engine);
		/* the light is decided when the block is done (merge_lights) */
		if (lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_DUNGEON, record, &light)) {
			memcpy(light.position, engine, sizeof(light.position));
			light.load_id = object_load_id(bb, obj->position);
			g_array_append_val(bb->flat_lights, light);
		}
	}

	return lf_scene_add_flat_centered(scene, (guint)archive, (guint)record, engine, error);
}

/* --- lights (M4, U4.6) --- */

/*
 * add_block_lights:
 * Records the block's LIGHT objects, then its light flats that do not
 * stand at one of them (Daggerfall places a LIGHT object at most lit
 * flats: one source, one light), and the block's lighting zone.
 */
static void
add_block_lights(
	LfScene    *scene,
	BlockBuild *bb
){
	const gchar *name;
	gfloat merge;
	gfloat x0;
	gfloat z0;
	guint i;
	guint j;

	merge = lf_lighting_get_merge_distance();
	for (i = 0; i < bb->lights->len; i++)
		lf_scene_add_light(scene, &g_array_index(bb->lights, LfSceneLight, i));

	for (i = 0; i < bb->flat_lights->len; i++) {
		const LfSceneLight *flat;
		gboolean merged;

		flat = &g_array_index(bb->flat_lights, LfSceneLight, i);
		merged = FALSE;
		for (j = 0; j < bb->lights->len && !merged; j++) {
			const LfSceneLight *marker;
			gfloat d[3];
			guint k;

			marker = &g_array_index(bb->lights, LfSceneLight, j);
			for (k = 0; k < 3; k++)
				d[k] = flat->position[k] - marker->position[k];
			merged = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= merge * merge;
		}
		if (!merged)
			lf_scene_add_light(scene, flat);
	}

	/* the block's square in engine X and Z (Z runs negative) */
	x0 = (gfloat)bb->block_x * LF_RDB_SIDE;
	z0 = -(gfloat)(bb->block_z + 1) * LF_RDB_SIDE;
	name = lf_rdb_block_get_name(bb->block);
	if (name != NULL && g_ascii_strcasecmp(name, SPECIAL_AREA_BLOCK) == 0)
		lf_lighting_scene_add_zone(scene, LF_LIGHTING_ZONE_SPECIAL, x0, z0,
		                           x0 + LF_RDB_SIDE, z0 + LF_RDB_SIDE);
	else if (bb->castle)
		lf_lighting_scene_add_zone(scene, LF_LIGHTING_ZONE_CASTLE, x0, z0,
		                           x0 + LF_RDB_SIDE, z0 + LF_RDB_SIDE);
}

/*
 * add_block_water:
 * RDBLayout.AddWater: the block's water level (lf_water_rdb_block_level())
 * as two water-tagged triangles covering the block square at the surface
 * height.  LfCollisionWorld keeps them as water, not as something to
 * stand on; the player motor swims below them, the entity manager spawns
 * water creatures below them.
 */
static void
add_block_water(
	LfScene    *scene,
	BlockBuild *bb
){
	LfCollisionGeometry *sink;
	gint level;
	gfloat y;
	gfloat x0;
	gfloat z0;
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];

	level = lf_water_rdb_block_level(bb->block);
	if (level == LF_WATER_LEVEL_NONE)
		return;
	y = lf_water_level_to_engine(level);
	x0 = (gfloat)bb->block_x * LF_RDB_SIDE;
	z0 = -(gfloat)(bb->block_z + 1) * LF_RDB_SIDE;
	a[0] = x0;               a[1] = y; a[2] = z0;
	b[0] = x0 + LF_RDB_SIDE; b[1] = y; b[2] = z0;
	c[0] = x0 + LF_RDB_SIDE; c[1] = y; c[2] = z0 + LF_RDB_SIDE;
	d[0] = x0;               d[1] = y; d[2] = z0 + LF_RDB_SIDE;
	sink = lf_scene_get_collision_geometry(scene);
	lf_collision_geometry_append_triangle(sink, a, b, c, LF_COLLISION_TAG_WATER);
	lf_collision_geometry_append_triangle(sink, a, c, d, LF_COLLISION_TAG_WATER);
}

/* --- public --- */

gboolean
lf_dungeon_builder_add_rdb(
	LfScene               *scene,
	LfRdbBlock            *block,
	gint                   block_x,
	gint                   block_z,
	gboolean               starting_block,
	const gint            *texture_table,
	const LfBuildOptions  *options,
	GError               **error
){
	LfBuildOptions defaults;
	LfTransform origin;
	BlockBuild bb;
	gfloat origin_pos[3];
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
	guint root;
	gint climate_offset;
	gboolean ok;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(block != NULL, FALSE);

	if (options == NULL) {
		lf_build_options_init(&defaults);
		options = &defaults;
	}

	switch (options->climate) {
	case LF_CLIMATE_BASE_DESERT:
		climate_offset = 0;
		break;
	case LF_CLIMATE_BASE_MOUNTAIN:
		climate_offset = 100;
		break;
	case LF_CLIMATE_BASE_SWAMP:
		climate_offset = 400;
		break;
	case LF_CLIMATE_BASE_TEMPERATE:
	default:
		climate_offset = 300;
		break;
	}
	lf_model_batch_set_dungeon_textures(lf_scene_get_models(scene),
	                                    texture_table != NULL ? texture_table
	                                                          : default_texture_table,
	                                    climate_offset);

	/* DaggerfallDungeon.LayoutDungeon: block at (X, 0, Z) * RDBSide */
	origin_pos[0] = (gfloat)block_x * LF_RDB_SIDE;
	origin_pos[1] = 0.0f;
	origin_pos[2] = (gfloat)block_z * LF_RDB_SIDE;
	lf_transform_unity_trs(origin_pos, none, NULL, &origin);

	block_build_init(&bb, block, block_x, block_z);
	ok = TRUE;
	for (root = 0; ok && root < lf_rdb_block_get_root_count(block); root++) {
		const LfRdbObject *objects;
		guint n;
		guint i;

		objects = lf_rdb_block_get_objects(block, root, &n);
		for (i = 0; ok && i < n; i++) {
			switch (objects[i].type) {
			case LF_RDB_RESOURCE_TYPE_MODEL:
				ok = add_model(scene, &bb, &objects[i], &origin, starting_block, error);
				break;
			case LF_RDB_RESOURCE_TYPE_FLAT:
				ok = add_flat(scene, &bb, &objects[i], origin_pos, starting_block, error);
				break;
			case LF_RDB_RESOURCE_TYPE_LIGHT: {
				gfloat engine[3];
				LfSceneLight light;

				point_position(&objects[i], origin_pos, engine);
				lf_scene_add_marker(scene, LF_SCENE_MARKER_LIGHT, engine);

				/* RDBLayout.AddLight: a point light of the object's radius */
				lf_lighting_describe_rdb_light(objects[i].resources.light_resource.radius, &light);
				memcpy(light.position, engine, sizeof(light.position));
				light.load_id = object_load_id(&bb, objects[i].position);
				g_array_append_val(bb.lights, light);
				break;
			}
			default:
				break;
			}
		}
	}
	if (ok) {
		resolve_links(&bb);
		add_block_lights(scene, &bb);
		add_block_water(scene, &bb);
	}
	block_build_clear(&bb);
	return ok;
}

gboolean
lf_dungeon_builder_build(
	LfScene               *scene,
	LfBlocksFile          *blocks,
	LfLocation            *location,
	const gint            *texture_table,
	const LfBuildOptions  *options,
	GError               **error
){
	const LfDungeonBlock *list;
	guint n;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);

	list = lf_location_get_dungeon_blocks(location, &n);
	if (n == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no dungeon", lf_location_get_name(location));
		return FALSE;
	}
	return lf_dungeon_builder_build_layout(scene, blocks, location, list, n, texture_table, options, error);
}

gboolean
lf_dungeon_builder_build_layout(
	LfScene               *scene,
	LfBlocksFile          *blocks,
	LfLocation            *location,
	const LfDungeonBlock  *list,
	guint                  n,
	const gint            *texture_table,
	const LfBuildOptions  *options,
	GError               **error
){
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);
	g_return_val_if_fail(list != NULL || n == 0, FALSE);

	if (n == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: an empty dungeon layout", lf_location_get_name(location));
		return FALSE;
	}

	for (i = 0; i < n; i++) {
		guint index;
		g_autoptr(LfRdbBlock) block = NULL;

		if (list[i].block_name == NULL ||
		    !lf_blocks_file_find_block(blocks, list[i].block_name, &index)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "%s: dungeon block %s not found in BLOCKS.BSA",
			            lf_location_get_name(location),
			            list[i].block_name != NULL ? list[i].block_name : "?");
			return FALSE;
		}

		block = lf_blocks_file_get_rdb(blocks, index, error);
		if (block == NULL)
			return FALSE;
		if (!lf_dungeon_builder_add_rdb(scene, block, list[i].x, list[i].z,
		                                list[i].is_starting_block, texture_table,
		                                options, error))
			return FALSE;
	}
	return TRUE;
}
