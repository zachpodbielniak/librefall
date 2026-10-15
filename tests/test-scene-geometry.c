/*
 * test-scene-geometry.c - collision, scene objects and static doors from the builders (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 unit U2.2.  Synthetic RDB and RMB blocks (fixtures/lf-test-blocks)
 * are built into scenes over a synthetic ARENA2 whose ARCH3D.BSA holds
 * one quad model per id the blocks use; the tests check the collision
 * sink, the scene objects (kinds, records, load ids, links) and the
 * static door records against hand-computed engine-space values.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-writer.h"

#define EPS (1e-3f)
#define S   (LF_WORLD_SCALE)

#define RDB_NAME "N0000999.RDB"
#define RMB_NAME "TESTDOOR.RMB"

typedef struct {
	gchar     *root;
	gchar     *arena2;
	LfVfs     *vfs;
	LfHookBus *hooks;
	LfAssets  *assets;
	LfScene   *scene;
} Fixture;

static void
write_file(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
}

/*
 * fixture_setup:
 * The interior ARENA2 (doors, editor flats, models 1000/2000/3000/9001)
 * plus TEXTURE.095 and the dungeon exit door 70300 (a door face of
 * TEXTURE.095), a tapestry 42500 and the interior ladder 41409.
 */
static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) exit_tex = NULL;
	g_autoptr(GBytes) arch3d = NULL;
	GBytes *records[7];
	guint32 ids[7] = { 1000, 2000, 3000, 9001, 70300, 42500, 41409 };
	guint i;

	(void)data;

	f->root = g_dir_make_tmp("lf-scene-geometry-XXXXXX", NULL);
	f->arena2 = lf_td_make_arena2(f->root);
	lf_td_add_interior_data(f->arena2);

	exit_tex = lf_td_texture_archive(4, 8, 8);
	write_file(f->arena2, "TEXTURE.095", exit_tex);

	records[0] = lf_td_quad_model(210, 1, 8, 4);
	records[1] = lf_td_quad_model(74, 0, 8, 8);
	records[2] = lf_td_quad_model_at(64, 0, 8, 8, 5.0f);
	records[3] = lf_td_quad_model(210, 2, 8, 4);
	records[4] = lf_td_quad_model(95, 0, 8, 8);
	records[5] = lf_td_quad_model(210, 3, 8, 4);
	records[6] = lf_td_quad_model(210, 0, 8, 4);
	arch3d = lf_tw_bsa_numbers(G_N_ELEMENTS(ids), ids, records);
	write_file(f->arena2, "ARCH3D.BSA", arch3d);
	for (i = 0; i < G_N_ELEMENTS(records); i++)
		g_bytes_unref(records[i]);

	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);
	f->scene = lf_scene_new(f->assets, f->hooks);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->scene);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
}

static void
assert_vec(
	const gfloat *v,
	gfloat        x,
	gfloat        y,
	gfloat        z
){
	g_assert_cmpfloat_with_epsilon(v[0], x, EPS);
	g_assert_cmpfloat_with_epsilon(v[1], y, EPS);
	g_assert_cmpfloat_with_epsilon(v[2], z, EPS);
}

static LfRdbBlock *
actions_block(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfRdbBlock *block;

	bytes = lf_tb_rdb_actions();
	block = lf_rdb_block_new_from_bytes(bytes, RDB_NAME, -1, &error);
	g_assert_no_error(error);
	return block;
}

/* the load id the dungeon builder gives object @index at grid (1, 2) */
static guint64
rdb_id(guint index)
{
	return lf_scene_object_make_load_id(RDB_NAME, (1u << 16) | 2u,
	                                    (guint32)lf_tb_rdb_actions_offset(index));
}

/* builds lf_tb_rdb_actions() as the starting block at grid (1, 2) */
static void
build_dungeon(Fixture *f)
{
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;

	block = actions_block();
	g_assert_true(lf_dungeon_builder_add_rdb(f->scene, block, 1, 2, TRUE, NULL, NULL, &error));
	g_assert_no_error(error);
}

/* --- dungeon: static batch and collision --- */

static void
test_dungeon_collision(
	Fixture       *f,
	gconstpointer  data
){
	LfCollisionGeometry *collision;
	const guint32 *tags;
	guint n_tags;
	guint ladders;
	guint i;

	(void)data;

	build_dungeon(f);

	/* drawn statically: floor, exit door, tapestry, ladder (one quad
	 * each); the door, the movers and the locked door are objects */
	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), ==, 8);

	/* collided with: floor and ladder; DFU gives exit doors and
	 * tapestries no collider */
	collision = lf_scene_get_collision_geometry(f->scene);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(collision), ==, 4);
	tags = lf_collision_geometry_get_tags(collision, &n_tags);
	ladders = 0;
	for (i = 0; i < n_tags; i++) {
		if (tags[i] == LF_COLLISION_TAG_LADDER)
			ladders++;
		else
			g_assert_cmpuint(tags[i], ==, LF_COLLISION_TAG_STATIC);
	}
	g_assert_cmpuint(ladders, ==, 2);
}

/* --- dungeon: objects, records and links --- */

static void
test_dungeon_objects(
	Fixture       *f,
	gconstpointer  data
){
	LfSceneObject *door;
	LfSceneObject *mover;
	LfSceneObject *spinner;
	LfSceneObject *target;
	LfSceneObject *text;
	LfSceneObject *locked;
	LfSceneObject *exit;
	const LfSceneObjectDoor *door_rec;
	const LfSceneObjectAction *action;
	const LfSceneObjectStaticDoor *exit_rec;
	gfloat pos[3];

	(void)data;

	build_dungeon(f);
	g_assert_cmpuint(lf_scene_get_object_count(f->scene), ==, 7);

	door = lf_scene_find_object(f->scene, rdb_id(LF_TB_RDB_DOOR));
	mover = lf_scene_find_object(f->scene, rdb_id(LF_TB_RDB_MOVER));
	spinner = lf_scene_find_object(f->scene, rdb_id(LF_TB_RDB_SPINNER));
	target = lf_scene_find_object(f->scene, rdb_id(LF_TB_RDB_TARGET));
	text = lf_scene_find_object(f->scene, rdb_id(LF_TB_RDB_TEXT_FLAT));
	locked = lf_scene_find_object(f->scene, rdb_id(LF_TB_RDB_LOCKED_ACTION));
	g_assert_nonnull(door);
	g_assert_nonnull(mover);
	g_assert_nonnull(spinner);
	g_assert_nonnull(target);
	g_assert_nonnull(text);
	g_assert_nonnull(locked);

	/* hinged door: lock nibble 3 -> classic lock 6, hinge at its origin
	 * (block (1, 2) origin (51.2, 0, 102.4) Unity + (100, 0, 0) * s) */
	g_assert_cmpint(lf_scene_object_get_kind(door), ==, LF_SCENE_OBJECT_KIND_DOOR);
	g_assert_cmpuint(lf_scene_object_get_model_id(door), ==, 9001);
	g_assert_nonnull(lf_scene_object_get_collision(door));
	g_assert_null(lf_scene_object_get_action(door));
	door_rec = lf_scene_object_get_door(door);
	g_assert_nonnull(door_rec);
	g_assert_cmpint(door_rec->lock_level, ==, 6);
	g_assert_cmpint(door_rec->start_lock_level, ==, 6);
	g_assert_cmpfloat_with_epsilon(door_rec->open_angle, LF_ACTION_DOOR_OPEN_ANGLE, EPS);
	g_assert_cmpfloat_with_epsilon(door_rec->open_duration, LF_ACTION_DOOR_OPEN_DURATION, EPS);
	assert_vec(door_rec->hinge, 2048.0f * S + 100.0f * S, 0.0f, -(4096.0f * S));
	lf_scene_object_get_position(door, pos);
	assert_vec(pos, door_rec->hinge[0], door_rec->hinge[1], door_rec->hinge[2]);

	/* translation: classic axis 1 is Unity +X (DFU), engine +X */
	g_assert_cmpint(lf_scene_object_get_kind(mover), ==, LF_SCENE_OBJECT_KIND_ACTION);
	g_assert_cmpuint(lf_scene_object_get_model_id(mover), ==, 1000);
	g_assert_nonnull(lf_scene_object_get_collision(mover));
	action = lf_scene_object_get_action(mover);
	g_assert_nonnull(action);
	g_assert_cmpint(action->kind, ==, LF_ACTION_KIND_TRANSLATION);
	assert_vec(action->axis, 1.0f, 0.0f, 0.0f);
	g_assert_cmpint(action->magnitude, ==, 64);
	g_assert_cmpfloat_with_epsilon(action->duration, 2.0f, EPS);
	g_assert_cmpint(action->sound_index, ==, 5);
	g_assert_cmpuint(action->trigger_flags, ==, 2);
	g_assert_cmpuint(action->next_load_id, ==, rdb_id(LF_TB_RDB_SPINNER));
	g_assert_cmpuint(action->previous_load_id, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);

	/* rotation: 512 raw = 90 degrees = 512 classic angle units */
	action = lf_scene_object_get_action(spinner);
	g_assert_nonnull(action);
	g_assert_cmpint(action->kind, ==, LF_ACTION_KIND_ROTATION);
	g_assert_cmpint(action->magnitude, ==, 512);
	g_assert_cmpfloat_with_epsilon(action->duration, 1.0f, EPS);
	g_assert_cmpint(action->sound_index, ==, -1);
	g_assert_cmpuint(action->previous_load_id, ==, rdb_id(LF_TB_RDB_MOVER));
	g_assert_cmpuint(action->next_load_id, ==, rdb_id(LF_TB_RDB_TARGET));

	/* the editor flat at the end of the chain: a model-less object at
	 * the flat centre, linked back */
	g_assert_cmpint(lf_scene_object_get_kind(target), ==, LF_SCENE_OBJECT_KIND_ACTION);
	g_assert_cmpuint(lf_scene_object_get_model_id(target), ==, 0);
	g_assert_null(lf_scene_object_get_collision(target));
	action = lf_scene_object_get_action(target);
	g_assert_nonnull(action);
	g_assert_cmpint(action->kind, ==, LF_ACTION_KIND_NONE);
	g_assert_cmpuint(action->previous_load_id, ==, rdb_id(LF_TB_RDB_SPINNER));
	lf_scene_object_get_position(target, pos);
	assert_vec(pos, 2048.0f * S + 50.0f * S, 20.0f * S, -(4096.0f * S + 60.0f * S));

	/* an action flat keeps its action; it is still drawn as a billboard */
	action = lf_scene_object_get_action(text);
	g_assert_nonnull(action);
	g_assert_cmpint(action->kind, ==, LF_ACTION_KIND_SHOW_TEXT);
	g_assert_cmpuint(action->trigger_flags, ==, 2);
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 1);

	/* an action door with an action of its own; lock nibble 1 -> 2,
	 * the trigger word is not a trigger value, so no trigger */
	g_assert_cmpint(lf_scene_object_get_kind(locked), ==, LF_SCENE_OBJECT_KIND_DOOR);
	g_assert_cmpint(lf_scene_object_get_door(locked)->lock_level, ==, 2);
	action = lf_scene_object_get_action(locked);
	g_assert_nonnull(action);
	g_assert_cmpint(action->kind, ==, LF_ACTION_KIND_OPEN_DOOR);
	g_assert_cmpuint(action->trigger_flags, ==, 0);
	g_assert_cmpuint(action->next_load_id, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);

	/* the exit door model's door face is a dungeon exit static door */
	pos[0] = 0.0f;
	pos[1] = 0.0f;
	pos[2] = 0.0f;
	exit = lf_scene_find_closest_static_door(f->scene, pos, LF_STATIC_DOOR_TYPE_DUNGEON_EXIT);
	g_assert_nonnull(exit);
	g_assert_true(exit == lf_scene_find_closest_static_door(f->scene, pos, -1));
	g_assert_null(lf_scene_find_closest_static_door(f->scene, pos, LF_STATIC_DOOR_TYPE_BUILDING));
	g_assert_cmpint(lf_scene_object_get_kind(exit), ==, LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	g_assert_cmpuint(lf_scene_object_get_model_id(exit), ==, 0);
	g_assert_null(lf_scene_object_get_building(exit));
	g_assert_null(lf_scene_object_get_collision(exit));
	exit_rec = lf_scene_object_get_static_door(exit);
	g_assert_nonnull(exit_rec);
	g_assert_cmpint(exit_rec->type, ==, LF_STATIC_DOOR_TYPE_DUNGEON_EXIT);
	g_assert_cmpuint(lf_scene_object_get_load_id(exit), ==,
	                 lf_scene_object_make_load_id(RDB_NAME, (1u << 16) | 2u,
	                                              0x80000000u |
	                                              ((guint32)lf_tb_rdb_actions_offset(LF_TB_RDB_EXIT) << 8)));
	g_assert_true(lf_scene_object_get_static_door_world(exit, pos, NULL));
	assert_vec(pos, 2048.0f * S + 5.0f * S, 0.0f, -(4096.0f * S + 200.0f * S + 5.0f * S));
}

/* --- dungeon: rotation axes reproduce DFU's local Unity rotation --- */

/* right-handed rotation by @degrees about unit @axis, column-major */
static void
axis_angle(
	const gfloat *axis,
	gfloat        degrees,
	LfTransform  *out
){
	gfloat c;
	gfloat s;
	gfloat t;
	gfloat x;
	gfloat y;
	gfloat z;

	c = cosf(degrees * (gfloat)G_PI / 180.0f);
	s = sinf(degrees * (gfloat)G_PI / 180.0f);
	t = 1.0f - c;
	x = axis[0];
	y = axis[1];
	z = axis[2];
	lf_transform_identity(out);
	out->m[0] = t * x * x + c;
	out->m[1] = t * x * y + s * z;
	out->m[2] = t * x * z - s * y;
	out->m[4] = t * x * y - s * z;
	out->m[5] = t * y * y + c;
	out->m[6] = t * y * z + s * x;
	out->m[8] = t * x * z + s * y;
	out->m[9] = t * y * z - s * x;
	out->m[10] = t * z * z + c;
}

static void
test_dungeon_rotation_axis(
	Fixture       *f,
	gconstpointer  data
){
	LfSceneObject *spinner;
	const LfSceneObjectAction *action;
	LfTransform start;
	LfTransform local_unity;
	LfTransform local_engine;
	LfTransform expected;
	LfTransform rotation;
	LfTransform actual;
	gfloat degrees;
	guint i;

	(void)data;

	build_dungeon(f);
	spinner = lf_scene_find_object(f->scene, rdb_id(LF_TB_RDB_SPINNER));
	g_assert_nonnull(spinner);
	action = lf_scene_object_get_action(spinner);
	lf_scene_object_get_start_transform(spinner, &start);

	/* DFU: RotateBy (0, 0, +90) in Space.Self, i.e. U * Rz(90) in Unity
	 * space; in engine space E * (S Rz(90) S) */
	lf_transform_rotation(2, 90.0f, &local_unity);
	lf_transform_from_unity(&local_unity, &local_engine);
	lf_transform_multiply(&start, &local_engine, &expected);

	/* librefall: turn about the world axis through the origin */
	degrees = (gfloat)action->magnitude * 360.0f / 2048.0f;
	axis_angle(action->axis, degrees, &rotation);
	lf_transform_multiply(&rotation, &start, &actual);
	actual.m[12] = start.m[12];
	actual.m[13] = start.m[13];
	actual.m[14] = start.m[14];

	/* the object's Y rotation of -90 turns local Z into a horizontal
	 * world axis, so this is not a trivial axis */
	g_assert_cmpfloat_with_epsilon(fabsf(action->axis[1]), 0.0f, EPS);
	for (i = 0; i < 16; i++)
		g_assert_cmpfloat_with_epsilon(actual.m[i], expected.m[i], EPS);
}

/* --- load ids: stable, scoped by block and grid --- */

static void
test_load_ids(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(LfScene) again = NULL;
	g_autoptr(GError) error = NULL;
	guint n;
	guint i;

	(void)data;

	build_dungeon(f);
	n = lf_scene_get_object_count(f->scene);

	/* a second build gives the same ids in the same order */
	again = lf_scene_new(f->assets, f->hooks);
	block = actions_block();
	g_assert_true(lf_dungeon_builder_add_rdb(again, block, 1, 2, TRUE, NULL, NULL, &error));
	g_assert_cmpuint(lf_scene_get_object_count(again), ==, n);
	for (i = 0; i < n; i++)
		g_assert_cmpuint(lf_scene_object_get_load_id(lf_scene_get_object(again, i)), ==,
		                 lf_scene_object_get_load_id(lf_scene_get_object(f->scene, i)));

	/* the same block elsewhere in the grid: new ids, no clash (a clash
	 * would be a fatal warning), links stay inside each copy */
	g_assert_true(lf_dungeon_builder_add_rdb(again, block, 3, 2, FALSE, NULL, NULL, &error));
	g_assert_no_error(error);
	/* not the starting block: no exit door model, so no exit static door */
	g_assert_cmpuint(lf_scene_get_object_count(again), ==, 2 * n - 1);
	for (i = n; i < lf_scene_get_object_count(again); i++) {
		LfSceneObject *object;
		const LfSceneObjectAction *action;

		object = lf_scene_get_object(again, i);
		g_assert_null(lf_scene_find_object(f->scene, lf_scene_object_get_load_id(object)));
		action = lf_scene_object_get_action(object);
		if (action != NULL && action->next_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE)
			g_assert_null(lf_scene_find_object(f->scene, action->next_load_id));
	}
}

/* --- exterior: building doors with building keys, ground collision --- */

static LfRmbBlock *
door_block(gint32 rotation)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfRmbBlock *block;

	bytes = lf_tb_rmb(2000, 1024, 2048, rotation);
	block = lf_rmb_block_new_from_bytes(bytes, RMB_NAME, &error);
	g_assert_no_error(error);
	return block;
}

static void
test_exterior_doors(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;
	LfSceneObject *door;
	const LfBuildingKey *key;
	const LfSceneObjectStaticDoor *rec;
	LfBuildingKey wanted;
	gfloat centre[3];
	gfloat normal[3];

	(void)data;

	lf_build_options_init(&options);
	block = door_block(0);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 1, 0, &options, &error));
	g_assert_no_error(error);

	/* the building model (2 triangles) and 16 x 16 ground tiles */
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(
	                     lf_scene_get_collision_geometry(f->scene)), ==, 2 + 512);

	g_assert_cmpuint(lf_scene_get_object_count(f->scene), ==, 1);
	door = lf_scene_get_object(f->scene, 0);
	g_assert_cmpint(lf_scene_object_get_kind(door), ==, LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	g_assert_cmpuint(lf_scene_object_get_load_id(door), ==,
	                 lf_scene_object_make_load_id(RMB_NAME, 1u << 24, 0));

	key = lf_scene_object_get_building(door);
	g_assert_nonnull(key);
	g_assert_cmpuint(key->block_x, ==, 1);
	g_assert_cmpuint(key->block_y, ==, 0);
	g_assert_cmpuint(key->record, ==, 0);
	g_assert_cmpuint(key->door_index, ==, 0);

	rec = lf_scene_object_get_static_door(door);
	g_assert_cmpint(rec->type, ==, LF_STATIC_DOOR_TYPE_BUILDING);
	assert_vec(rec->centre, 5.0f * S, 0.0f, -5.0f * S);
	assert_vec(rec->size, 10.0f * S, 0.0f, 10.0f * S);
	assert_vec(rec->normal, 0.0f, 1.0f, 0.0f);

	/* block 1 at Unity x 102.4; building at (1024, 4096 - 2048) * s */
	g_assert_true(lf_scene_object_get_static_door_world(door, centre, normal));
	assert_vec(centre, 4096.0f * S + 1024.0f * S + 5.0f * S, 0.0f,
	           -(2048.0f * S + 5.0f * S));
	assert_vec(normal, 0.0f, 1.0f, 0.0f);

	wanted = *key;
	g_assert_true(lf_scene_find_building_door(f->scene, &wanted, FALSE) == door);
	wanted.door_index = 7;
	g_assert_null(lf_scene_find_building_door(f->scene, &wanted, FALSE));
	g_assert_true(lf_scene_find_building_door(f->scene, &wanted, TRUE) == door);
	wanted.record = 1;
	g_assert_null(lf_scene_find_building_door(f->scene, &wanted, TRUE));
}

/* the door trigger is a volume around the flat face, in model space */
static void
test_exterior_door_trigger(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfSceneObject *door;
	gfloat min[3];
	gfloat max[3];

	(void)data;

	block = door_block(512);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, NULL, &error));
	door = lf_scene_get_object(f->scene, 0);
	lf_scene_object_get_local_bounds(door, min, max);
	assert_vec(min, 0.0f, -0.1f, -10.0f * S);
	assert_vec(max, 10.0f * S, 0.1f, 0.0f);

	/* the building turned by Unity Euler Y -90 carries the door with
	 * it: local +X goes to Unity +Z, engine -Z, and local -Z to -X */
	lf_scene_object_get_world_bounds(door, min, max);
	g_assert_cmpfloat_with_epsilon(max[0] - min[0], 10.0f * S, EPS);
	g_assert_cmpfloat_with_epsilon(max[2] - min[2], 10.0f * S, EPS);
	g_assert_cmpfloat_with_epsilon(min[0], 1024.0f * S - 10.0f * S, EPS);
	g_assert_cmpfloat_with_epsilon(max[2], -2048.0f * S, EPS);
}

/* collision is the drawn geometry: same bounds, ground facing up */
static void
test_collision_matches_render(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionGeometry *collision;
	LrgStaticBatch *batch;
	const gfloat *v;
	gfloat cmin[3];
	gfloat cmax[3];
	gfloat bmin[3];
	gfloat bmax[3];
	guint n_floats;
	guint up;
	guint i;
	guint k;

	(void)data;

	block = door_block(256);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, NULL, &error));

	collision = lf_scene_get_collision_geometry(f->scene);
	g_assert_true(lf_collision_geometry_get_bounds(collision, cmin, cmax));
	batch = (LrgStaticBatch *)lf_model_batch_get_static_batch(lf_scene_get_models(f->scene));
	for (i = 0; i < lrg_static_batch_get_chunk_count(batch); i++) {
		gfloat lo[3];
		gfloat hi[3];

		lrg_static_batch_get_chunk_bounds(batch, i, &lo[0], &lo[1], &lo[2],
		                                  &hi[0], &hi[1], &hi[2]);
		for (k = 0; k < 3; k++) {
			bmin[k] = i == 0 || lo[k] < bmin[k] ? lo[k] : bmin[k];
			bmax[k] = i == 0 || hi[k] > bmax[k] ? hi[k] : bmax[k];
		}
	}
	assert_vec(cmin, bmin[0], bmin[1], bmin[2]);
	assert_vec(cmax, bmax[0], bmax[1], bmax[2]);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(collision), ==,
	                 lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)));

	/* the ground winds counter-clockwise seen from above, like the
	 * rendered (front-facing) ground */
	v = lf_collision_geometry_get_vertices(collision, &n_floats);
	up = 0;
	for (i = 0; i + 9 <= n_floats; i += 9) {
		gfloat e1[3];
		gfloat e2[3];
		gfloat ny;

		for (k = 0; k < 3; k++) {
			e1[k] = v[i + 3 + k] - v[i + k];
			e2[k] = v[i + 6 + k] - v[i + k];
		}
		ny = e1[2] * e2[0] - e1[0] * e2[2];
		if (v[i + 1] < 0.0f && ny > 0.0f)
			up++;
	}
	g_assert_cmpuint(up, ==, 512);
}

/* --- interiors: exit doors and action doors --- */

static void
test_interior(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	const LfRmbDoorRecord *records;
	LfSceneObject *exit;
	LfSceneObject *door;
	gfloat marker[3];
	guint n_records;

	(void)data;

	bytes = lf_tb_rmb_interior(TRUE);
	block = lf_rmb_block_new_from_bytes(bytes, "ARMRGL01.RMB", &error);
	g_assert_no_error(error);
	g_assert_true(lf_interior_builder_build(f->scene, block, 1, NULL, &error));
	g_assert_no_error(error);

	/* models 1000, 2000 and 3000 collide (one quad each) */
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(
	                     lf_scene_get_collision_geometry(f->scene)), ==, 6);
	g_assert_cmpuint(lf_scene_get_object_count(f->scene), ==, 2);

	/* the door face of model 2000 (interior model 1) is the way out */
	exit = lf_scene_get_object(f->scene, 0);
	g_assert_cmpint(lf_scene_object_get_kind(exit), ==, LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	g_assert_null(lf_scene_object_get_building(exit));
	g_assert_cmpint(lf_scene_object_get_static_door(exit)->type, ==, LF_STATIC_DOOR_TYPE_BUILDING);
	g_assert_cmpuint(lf_scene_object_get_load_id(exit), ==,
	                 lf_scene_object_make_load_id("ARMRGL01.RMB", 1, 0x80000000u | (1u << 8)));
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_ENTER, 0, marker));
	g_assert_true(lf_scene_find_closest_static_door(f->scene, marker, -1) == exit);
	{
		gfloat centre[3];

		g_assert_true(lf_scene_object_get_static_door_world(exit, centre, NULL));
		assert_vec(centre, marker[0], marker[1], marker[2]);
	}

	/* the action door 9001, keyed by its door record position (DFU) */
	records = lf_rmb_block_get_doors(block, 1, LF_RMB_BLOCK_PART_INTERIOR, &n_records);
	g_assert_cmpuint(n_records, ==, 1);
	door = lf_scene_find_object(f->scene,
	                            lf_scene_object_make_load_id("ARMRGL01.RMB", 1,
	                                                         (guint32)records[0].position));
	g_assert_nonnull(door);
	g_assert_cmpint(lf_scene_object_get_kind(door), ==, LF_SCENE_OBJECT_KIND_DOOR);
	g_assert_cmpuint(lf_scene_object_get_model_id(door), ==, 9001);
	g_assert_nonnull(lf_scene_object_get_collision(door));
	g_assert_cmpint(lf_scene_object_get_door(door)->lock_level, ==, 0);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_DOOR, 0, marker));
	assert_vec(lf_scene_object_get_door(door)->hinge, marker[0], marker[1], marker[2]);
}

/* --- scene object helpers --- */

static void
test_static_door_world(void)
{
	g_autoptr(LfSceneObject) object = NULL;
	LfSceneObjectStaticDoor door;
	LfTransform unity;
	LfTransform engine;
	const gfloat pos[3] = { 1.0f, 2.0f, 3.0f };
	const gfloat euler[3] = { 0.0f, 90.0f, 0.0f };
	gfloat centre[3];
	gfloat normal[3];
	gfloat min[3];
	gfloat max[3];

	/* Unity T(1, 2, 3) Ry(90) -> engine T(1, 2, -3) turning +X to +Z */
	lf_transform_unity_trs(pos, euler, NULL, &unity);
	lf_transform_from_unity(&unity, &engine);
	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, 42, &engine);
	g_assert_null(lf_scene_object_get_static_door(object));
	g_assert_false(lf_scene_object_get_static_door_world(object, centre, normal));

	door.type = LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE;
	door.centre[0] = 1.0f;
	door.centre[1] = 0.0f;
	door.centre[2] = 0.0f;
	door.normal[0] = 1.0f;
	door.normal[1] = 0.0f;
	door.normal[2] = 0.0f;
	door.size[0] = 0.0f;
	door.size[1] = 0.0f;
	door.size[2] = 0.0f;
	lf_scene_object_set_static_door(object, &door);
	g_assert_true(lf_scene_object_get_static_door_world(object, centre, normal));
	assert_vec(centre, 1.0f, 2.0f, -2.0f);
	assert_vec(normal, 0.0f, 0.0f, 1.0f);

	min[0] = -1.0f;
	min[1] = 0.0f;
	min[2] = -0.5f;
	max[0] = 1.0f;
	max[1] = 2.0f;
	max[2] = 0.5f;
	lf_scene_object_set_local_bounds(object, min, max);
	lf_scene_object_get_world_bounds(object, min, max);
	assert_vec(min, 0.5f, 2.0f, -4.0f);
	assert_vec(max, 1.5f, 4.0f, -2.0f);

	lf_scene_object_set_static_door(object, NULL);
	g_assert_null(lf_scene_object_get_static_door(object));

	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_STATIC_DOOR_TYPE, LF_STATIC_DOOR_TYPE_DUNGEON_EXIT),
	                ==, "dungeon-exit");
}

/* scene bounds count objects (their models left the static batch) */
static void
test_scene_bounds_objects(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfSceneObject) object = NULL;
	LfTransform transform;
	gfloat min[3];
	gfloat max[3];
	const gfloat lo[3] = { -1.0f, 0.0f, -1.0f };
	const gfloat hi[3] = { 1.0f, 3.0f, 1.0f };

	(void)data;

	lf_transform_identity(&transform);
	transform.m[12] = 10.0f;
	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 4242, 7, &transform);
	lf_scene_object_set_local_bounds(object, lo, hi);

	/* adding never loads the model: 4242 does not exist */
	lf_scene_add_object(f->scene, object);
	lf_scene_get_bounds(f->scene, min, max);
	assert_vec(min, 9.0f, 0.0f, -1.0f);
	assert_vec(max, 11.0f, 3.0f, 1.0f);
}

/* the per-object batches copy the static batch's texture settings */
static void
test_copy_texture_settings(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfModelBatch) source = NULL;
	g_autoptr(LfModelBatch) copy = NULL;
	g_autoptr(GError) error = NULL;
	guint archive;

	(void)data;

	source = lf_model_batch_new(f->assets);
	lf_model_batch_set_dungeon_textures(source, lf_dungeon_default_texture_table(), 300);
	copy = lf_model_batch_new(f->assets);
	lf_model_batch_copy_texture_settings(copy, source);

	/* model 2000 uses TEXTURE.074, which dungeons draw as 74 + 300 */
	g_assert_true(lf_model_batch_add_model(copy, 2000, NULL, 0, &error));
	g_assert_true(lf_model_batch_get_material_texture(copy, 0, &archive, NULL));
	g_assert_cmpuint(archive, ==, 374);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, fn) \
	g_test_add(path, Fixture, NULL, fixture_setup, fn, fixture_teardown)

	ADD("/scene-geometry/dungeon/collision", test_dungeon_collision);
	ADD("/scene-geometry/dungeon/objects", test_dungeon_objects);
	ADD("/scene-geometry/dungeon/rotation-axis", test_dungeon_rotation_axis);
	ADD("/scene-geometry/dungeon/load-ids", test_load_ids);
	ADD("/scene-geometry/exterior/doors", test_exterior_doors);
	ADD("/scene-geometry/exterior/door-trigger", test_exterior_door_trigger);
	ADD("/scene-geometry/exterior/collision-matches-render", test_collision_matches_render);
	ADD("/scene-geometry/interior", test_interior);
	ADD("/scene-geometry/scene/bounds-objects", test_scene_bounds_objects);
	ADD("/scene-geometry/model-batch/copy-texture-settings", test_copy_texture_settings);
	g_test_add_func("/scene-geometry/object/static-door-world", test_static_door_world);

#undef ADD

	return g_test_run();
}
