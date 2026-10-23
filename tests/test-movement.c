/*
 * test-movement.c - climbing, hanging, rappelling, swimming, water,
 * head bob, footsteps and the session's movement rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every scene is built here from triangles (floors, a
 * climbable block, a wall under a ceiling, a high ledge) and water
 * regions are synthetic; the session tests use the synthetic ARENA2 of
 * tests/fixtures/lf-test-session.c.  No game data is read.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "magic/effects/lf-effects-b-private.h"

#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#define DT (1.0f / 60.0f)

/* ========================================================================== */
/*                                   Helpers                                  */
/* ========================================================================== */

static void
tri(
	LfCollisionGeometry *g,
	gfloat ax, gfloat ay, gfloat az,
	gfloat bx, gfloat by, gfloat bz,
	gfloat cx, gfloat cy, gfloat cz
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];

	a[0] = ax; a[1] = ay; a[2] = az;
	b[0] = bx; b[1] = by; b[2] = bz;
	c[0] = cx; c[1] = cy; c[2] = cz;
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_STATIC);
}

static void
floor_quad(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0, gfloat x1, gfloat z1, gfloat h
){
	tri(g, x0, h, z0, x1, h, z0, x1, h, z1);
	tri(g, x0, h, z0, x1, h, z1, x0, h, z1);
}

static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

/*
 * The climbing level (engine units, Y up):
 *
 * - floor y = 0 over x, z in [-30, 30];
 * - a climbable block x in [5, 9], z in [-5, 5], 3 high (its top is a
 *   platform to climb onto);
 * - a 6 high wall x in [-11, -10], z in [-5, 5] under a ceiling slab at
 *   y = 2.6 .. 2.8 over x in [-20, -10] (hanging);
 * - a 10 high block x in [10, 14], z in [10, 14] (a ledge to rappel off).
 */
static LfCollisionWorld *
make_world(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, 5, 0, -5, 9, 3, 5);
	box(g, -11, 0, -5, -10, 6, 5);
	box(g, -20, 2.6f, -5, -11, 2.8f, 5);
	box(g, 10, 0, 10, 14, 10, 14);
	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, g, &error));
	g_assert_no_error(error);
	return world;
}

static LfConfig *
make_config(void)
{
	return lf_config_new();
}

/* a motor that always passes climbing checks (skill 95 + luck) */
static LfPlayerMotor *
make_motor(
	LfConfig         *config,
	LfHookBus        *hooks,
	LfCollisionWorld *world,
	gint              climbing,
	gint              luck
){
	LfPlayerMotor *motor;
	LfMotorAbilities abilities;

	motor = lf_player_motor_new(config, hooks);
	lf_player_motor_set_collision_world(motor, world);
	lf_motor_abilities_init(&abilities);
	abilities.climbing = climbing;
	abilities.luck = luck;
	lf_player_motor_set_abilities(motor, &abilities);
	return motor;
}

static void
input_zero(LfMotorInput *in)
{
	memset(in, 0, sizeof(*in));
}

/* records the modes a motor went through */
typedef struct {
	gboolean seen[LF_MOTOR_MODE_NOCLIP + 1];
	guint    changes;
	guint    skills;
	guint    splashes;
	guint    steps[LF_WATER_DEPTH_SUBMERGED + 1];
	gdouble  last_volume;
} Watch;

static void
on_mode(
	LfPlayerMotor *motor,
	gint           mode,
	gpointer       user_data
){
	Watch *w;

	(void)motor;
	w = (Watch *)user_data;
	w->seen[mode] = TRUE;
	w->changes++;
}

static void
on_skill(
	LfPlayerMotor *motor,
	gint           skill,
	gpointer       user_data
){
	(void)motor;
	g_assert_cmpint(skill, ==, LF_SKILL_CLIMBING);
	((Watch *)user_data)->skills++;
}

static void
on_splash(
	LfPlayerMotor *motor,
	gpointer       user_data
){
	(void)motor;
	((Watch *)user_data)->splashes++;
}

static void
on_step(
	LfPlayerMotor *motor,
	gint           depth,
	gdouble        volume,
	gpointer       user_data
){
	Watch *w;

	(void)motor;
	w = (Watch *)user_data;
	w->steps[depth]++;
	w->last_volume = volume;
}

static void
watch(
	LfPlayerMotor *motor,
	Watch         *w
){
	memset(w, 0, sizeof(*w));
	g_signal_connect(motor, "mode-changed", G_CALLBACK(on_mode), w);
	g_signal_connect(motor, "skill-used", G_CALLBACK(on_skill), w);
	g_signal_connect(motor, "splash", G_CALLBACK(on_splash), w);
	g_signal_connect(motor, "footstep", G_CALLBACK(on_step), w);
}

typedef struct {
	guint   count;
	gdouble fall;
	gint64  damage;
} Landing;

static gboolean
on_landed(
	LfHookEvent *event,
	gpointer     user_data
){
	Landing *landing;

	landing = (Landing *)user_data;
	landing->count++;
	landing->fall = lf_hook_event_get_double(event, "fall-distance", -1.0);
	landing->damage = lf_hook_event_get_int(event, "damage", -1);
	return FALSE;
}

static void
run(
	LfPlayerMotor      *motor,
	const LfMotorInput *in,
	gfloat              seconds
){
	guint n;
	guint i;

	n = (guint)(seconds / DT + 0.5f);
	for (i = 0; i < n; i++)
		lf_player_motor_step(motor, in, DT);
}

static void
settle(LfPlayerMotor *motor)
{
	LfMotorInput in;

	input_zero(&in);
	run(motor, &in, 1.0f);
}

/* a player whose effect manager the motor reads */
static LfPlayer *
make_player(void)
{
	LfPlayer *player;
	LfEntity *entity;
	LfCareer *career;

	player = lf_player_new(NULL, NULL);
	entity = LF_ENTITY(player);
	lf_entity_set_max_health(entity, 100);
	lf_entity_set_health(entity, 100);
	career = lf_career_new();
	lf_entity_set_career(entity, career);
	lf_career_unref(career);
	return player;
}

/* casts @key on the player itself (no saving throws), then one magic tick */
static void
cast_self(
	LfPlayer    *player,
	const gchar *key
){
	g_autoptr(LfEffectBundleSettings) bundle = NULL;
	g_autoptr(LfEffectBundle) spell = NULL;
	LfEffectSettings settings;

	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_duration(&settings, 60, 0, 1);
	lf_effect_settings_set_chance(&settings, 100, 0, 1);
	lf_effect_settings_set_magnitude(&settings, 10, 10, 0, 0, 1);
	bundle = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                       LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(bundle, key);
	lf_effect_bundle_settings_add_effect(bundle, key, &settings);
	spell = lf_effect_bundle_new(bundle, LF_ENTITY(player));
	g_assert_nonnull(lf_effect_manager_assign_bundle(lf_entity_get_effects(LF_ENTITY(player)), spell,
	                                                 LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS));
	lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(player)), 1.0 / 60.0);
}

/* ========================================================================== */
/*                                     Water                                  */
/* ========================================================================== */

static void
test_water_regions(void)
{
	g_autoptr(LfWater) water = lf_water_new();
	gfloat p[3] = { 1, 0, 1 };
	gfloat bounds[4];
	gfloat y;
	gint level;
	gfloat eye[3];
	const gfloat shift[3] = { 10, 1, -10 };

	g_assert_false(lf_water_get_surface(water, p, &y));
	g_assert_cmpint(lf_water_get_depth_at(water, p, 1.8f), ==, LF_WATER_DEPTH_NONE);

	lf_water_add_region(water, -5, -5, 5, 5, 3.0f, -120);
	lf_water_add_region(water, 0, 0, 2, 2, 4.0f, LF_WATER_LEVEL_NONE);
	/* ignored: empty, not finite */
	lf_water_add_region(water, 5, 5, 5, 6, 1.0f, 0);
	lf_water_add_region(water, NAN, 0, 1, 1, 1.0f, 0);
	g_assert_cmpuint(lf_water_get_region_count(water), ==, 2);
	g_assert_true(lf_water_get_region(water, 0, bounds, &y, &level));
	g_assert_cmpfloat(bounds[2], ==, 5.0f);
	g_assert_cmpint(level, ==, -120);
	g_assert_false(lf_water_get_region(water, 2, NULL, NULL, NULL));

	/* the highest surface wins */
	g_assert_true(lf_water_get_surface(water, p, &y));
	g_assert_cmpfloat(y, ==, 4.0f);
	p[0] = -3;
	g_assert_true(lf_water_get_surface(water, p, &y));
	g_assert_cmpfloat(y, ==, 3.0f);

	/* DFU's centre tests: surface 3, standing (centre feet + 0.9) */
	p[1] = 2.5f;        /* centre 3.4: centre - 0.57 < 3 */
	g_assert_cmpint(lf_water_get_depth_at(water, p, 1.8f), ==, LF_WATER_DEPTH_SHALLOW);
	p[1] = 1.7f;        /* centre 2.6: + 0.30 < 3 */
	g_assert_cmpint(lf_water_get_depth_at(water, p, 1.8f), ==, LF_WATER_DEPTH_SWIMMING);
	p[1] = 1.0f;        /* centre 1.9: + 0.95 < 3 */
	g_assert_cmpint(lf_water_get_depth_at(water, p, 1.8f), ==, LF_WATER_DEPTH_SUBMERGED);
	p[1] = 3.7f;
	g_assert_cmpint(lf_water_get_depth_at(water, p, 1.8f), ==, LF_WATER_DEPTH_NONE);

	/* UnderwaterFog: 0 high above, 1 at the surface, linear between */
	eye[0] = -3; eye[1] = 3.5f; eye[2] = 0;
	g_assert_cmpfloat(lf_water_get_fog_factor(water, eye), ==, 0.0f);
	eye[1] = 3.0f;
	g_assert_cmpfloat(lf_water_get_fog_factor(water, eye), ==, 1.0f);
	eye[1] = 3.07f;
	g_assert_cmpfloat_with_epsilon(lf_water_get_fog_factor(water, eye), 0.5f, 1e-3f);

	/* floating origin */
	lf_water_translate(water, shift);
	p[0] = 7; p[2] = -9;
	g_assert_true(lf_water_get_surface(water, p, &y));
	g_assert_cmpfloat(y, ==, 4.0f);

	lf_water_clear(water);
	g_assert_cmpuint(lf_water_get_region_count(water), ==, 0);

	/* classic levels: -8 * sound index classic units, up is -Y classic */
	g_assert_cmpfloat_with_epsilon(lf_water_level_to_engine(-160), 4.0f, 1e-5f);
}

/* the synthetic RDB's start marker with @sound as its sound index */
static LfRdbBlock *
rdb_with_water(guint8 sound)
{
	g_autoptr(GBytes) bytes = lf_tb_rdb(1000, 0);
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) patched = NULL;
	const guint8 *data;
	guint8 *copy;
	gsize size;
	gsize i;
	gboolean found;
	LfRdbBlock *block;

	data = (const guint8 *)g_bytes_get_data(bytes, &size);
	copy = (guint8 *)g_memdup2(data, size);
	found = FALSE;
	/* texture word 199 << 7 | 10, then flags (2), magnitude, sound index */
	for (i = 0; i + 6 <= size && !found; i++) {
		if (copy[i] == 0x8A && copy[i + 1] == 0x63) {
			copy[i + 5] = sound;
			found = TRUE;
		}
	}
	g_assert_true(found);
	patched = g_bytes_new_take(copy, size);
	block = lf_rdb_block_new_from_bytes(patched, "W0000001.RDB", -1, &error);
	g_assert_no_error(error);
	return block;
}

static void
test_water_rdb_level(void)
{
	g_autoptr(LfRdbBlock) dry = rdb_with_water(0);
	g_autoptr(LfRdbBlock) wet = rdb_with_water(20);

	g_assert_cmpint(lf_water_rdb_block_level(dry), ==, LF_WATER_LEVEL_NONE);
	g_assert_cmpint(lf_water_rdb_block_level(wet), ==, -160);
	g_assert_cmpfloat_with_epsilon(lf_water_level_to_engine(lf_water_rdb_block_level(wet)), 4.0f, 1e-5f);
}


/* water triangles are water, not surfaces: rays and bodies pass through */
static void
test_water_collision_split(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfWater) water = lf_water_new();
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfPlayerMotor) motor = NULL;
	g_autoptr(GError) error = NULL;
	gfloat a[3] = { -10, 3, -10 };
	gfloat b[3] = { 10, 3, -10 };
	gfloat c[3] = { 10, 3, 10 };
	gfloat d[3] = { -10, 3, 10 };
	gfloat above[3] = { 0, 8, 0 };
	gfloat down[3] = { 0, -1, 0 };
	gfloat inside[3] = { 1, 1, 1 };
	gfloat outside[3] = { 15, 1, 1 };
	const gfloat shift[3] = { 100, 0, 0 };
	LfCollisionHit hit;
	gfloat surface;
	gfloat p[3];
	LfMotorInput in;
	Watch w;

	floor_quad(g, -30, -30, 30, 30, 0);
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_WATER);
	lf_collision_geometry_append_triangle(g, a, c, d, LF_COLLISION_TAG_WATER);
	g_assert_true(lf_collision_world_set_static(world, g, &error));
	g_assert_no_error(error);

	/* the two halves of the quad are one rectangle */
	g_assert_cmpuint(lf_collision_world_get_water_count(world), ==, 1);
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 2);
	g_assert_true(lf_collision_world_get_water_surface(world, inside, &surface));
	g_assert_cmpfloat(surface, ==, 3.0f);
	g_assert_false(lf_collision_world_get_water_surface(world, outside, NULL));

	/* a ray from above stops at the floor, not at the water */
	g_assert_true(lf_collision_world_raycast(world, above, down, 20.0f, &hit));
	g_assert_cmpfloat_with_epsilon(hit.position[1], 0.0f, 1e-3f);
	g_assert_cmpuint(hit.tag, ==, LF_COLLISION_TAG_STATIC);

	/* the water as LfWater, with its classic level */
	lf_collision_world_fill_water(world, water);
	g_assert_cmpuint(lf_water_get_region_count(water), ==, 1);
	{
		gint level;

		g_assert_true(lf_water_get_region(water, 0, NULL, &surface, &level));
		g_assert_cmpfloat(surface, ==, 3.0f);
		g_assert_cmpint(level, ==, -120);
	}

	/* a body falls through the plane into the water and swims */
	motor = lf_player_motor_new(config, NULL);
	watch(motor, &w);
	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_water(motor, water);
	lf_player_motor_set_position(motor, above);
	input_zero(&in);
	run(motor, &in, 2.0f);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[1], <, 3.0f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);
	g_assert_cmpuint(w.splashes, ==, 1);

	/* without an LfWater the motor swims in the collision world's water */
	lf_player_motor_set_water(motor, NULL);
	g_assert_null(lf_player_motor_get_water(motor));
	lf_player_motor_set_position(motor, above);
	run(motor, &in, 2.0f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);
	g_assert_cmpuint(w.splashes, ==, 2);

	/* floating origin moves the water with the static mesh */
	lf_collision_world_translate(world, shift);
	inside[0] += 100.0f;
	g_assert_true(lf_collision_world_get_water_surface(world, inside, &surface));
	g_assert_false(lf_collision_world_get_water_surface(world, (const gfloat[3]){ 1, 1, 1 }, NULL));
	lf_collision_world_fill_water(world, water);
	g_assert_true(lf_water_get_surface(water, inside, &surface));

	/* a static set without water clears it */
	{
		g_autoptr(LfCollisionGeometry) dry = lf_collision_geometry_new();

		floor_quad(dry, -1, -1, 1, 1, 0);
		g_assert_true(lf_collision_world_set_static(world, dry, &error));
		g_assert_cmpuint(lf_collision_world_get_water_count(world), ==, 0);
	}
}

/* the dungeon builder lays a block's water level out as a water plane */
static void
test_water_dungeon_builder(void)
{
	LfTsWorld tw;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfRdbBlock) wet = rdb_with_water(20);
	g_autoptr(LfRdbBlock) dry = rdb_with_water(0);
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(GError) error = NULL;
	LfCollisionGeometry *sink;
	const guint32 *tags;
	const gfloat *vertices;
	guint n_tags;
	guint n_floats;
	guint water_triangles;
	guint i;
	gfloat probe[3];
	gfloat surface;

	lf_ts_world_setup(&tw);
	assets = lf_assets_new(tw.vfs, tw.hooks);
	scene = lf_scene_new(assets, tw.hooks);
	g_assert_true(lf_dungeon_builder_add_rdb(scene, dry, 0, 0, TRUE, NULL, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_dungeon_builder_add_rdb(scene, wet, 2, 3, FALSE, NULL, NULL, &error));
	g_assert_no_error(error);

	sink = lf_scene_get_collision_geometry(scene);
	tags = lf_collision_geometry_get_tags(sink, &n_tags);
	vertices = lf_collision_geometry_get_vertices(sink, &n_floats);
	water_triangles = 0;
	for (i = 0; i < n_tags; i++) {
		guint k;

		if (tags[i] != LF_COLLISION_TAG_WATER)
			continue;
		water_triangles++;
		for (k = 0; k < 3; k++) {
			const gfloat *v;

			v = vertices + i * 9 + k * 3;
			/* level -160 classic units: engine Y 4 */
			g_assert_cmpfloat_with_epsilon(v[1], 4.0f, 1e-4f);
			g_assert_cmpfloat(v[0], >=, 2.0f * LF_RDB_SIDE - 1e-3f);
			g_assert_cmpfloat(v[0], <=, 3.0f * LF_RDB_SIDE + 1e-3f);
			g_assert_cmpfloat(v[2], >=, -4.0f * LF_RDB_SIDE - 1e-3f);
			g_assert_cmpfloat(v[2], <=, -3.0f * LF_RDB_SIDE + 1e-3f);
		}
	}
	/* only the wet block */
	g_assert_cmpuint(water_triangles, ==, 2);

	g_assert_true(lf_collision_world_set_static(world, sink, &error));
	g_assert_no_error(error);
	probe[0] = 2.5f * LF_RDB_SIDE;
	probe[1] = 0.0f;
	probe[2] = -3.5f * LF_RDB_SIDE;
	g_assert_true(lf_collision_world_get_water_surface(world, probe, &surface));
	g_assert_cmpfloat_with_epsilon(surface, 4.0f, 1e-4f);
	probe[0] = 0.5f * LF_RDB_SIDE;
	probe[2] = -0.5f * LF_RDB_SIDE;
	g_assert_false(lf_collision_world_get_water_surface(world, probe, NULL));

	g_clear_object(&scene);
	g_clear_object(&assets);
	lf_ts_world_teardown(&tw);
}

/* ========================================================================== */
/*                                   Climbing                                 */
/* ========================================================================== */

/* push east into the 3 high block until on top of it */
static void
test_climb_onto_block(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = make_motor(config, NULL, world, 100, 100);
	gfloat start[3] = { 3, 0, 0 };
	gfloat p[3];
	gfloat highest;
	LfMotorInput in;
	Watch w;
	guint i;

	watch(motor, &w);
	lf_player_motor_set_position(motor, start);
	settle(motor);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);

	input_zero(&in);
	in.forward = 1.0f;
	in.yaw = 90.0f;
	highest = 0.0f;
	for (i = 0; i < (guint)(8.0f / DT); i++) {
		/* on the top: stop walking */
		if (lf_player_motor_is_grounded(motor) && highest > 2.9f)
			break;
		lf_player_motor_step(motor, &in, DT);
		lf_player_motor_get_position(motor, p);
		highest = MAX(highest, p[1]);
		if (lf_player_motor_get_mode(motor) == LF_MOTOR_MODE_CLIMB) {
			/* a climber is not grounded and holds the wall (below its edge) */
			g_assert_false(lf_player_motor_is_grounded(motor));
			if (p[1] < 2.5f)
				g_assert_cmpfloat(p[0], <=, 5.0f - LF_PLAYER_MOTOR_RADIUS + 0.05f);
		}
	}
	g_assert_true(w.seen[LF_MOTOR_MODE_CLIMB]);
	g_assert_cmpuint(w.skills, >, 0);
	/* a few more steps onto the block's top platform */
	run(motor, &in, 0.3f);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[0], >, 5.5f);
	g_assert_cmpfloat_with_epsilon(p[1], 3.0f, 0.05f);
	g_assert_true(lf_player_motor_is_grounded(motor));
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
}

/* classic climbing: let go of forward and fall; no climb without pushing */
static void
test_climb_release(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = NULL;
	gfloat start[3] = { 4.5f, 0, 0 };
	gfloat p[3];
	LfMotorInput in;
	Landing landing;
	guint i;

	memset(&landing, 0, sizeof(landing));
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, 0);
	motor = make_motor(config, hooks, world, 100, 100);
	lf_player_motor_set_position(motor, start);
	settle(motor);

	/* standing at the wall without pushing never climbs */
	input_zero(&in);
	in.yaw = 90.0f;
	run(motor, &in, 2.0f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);

	/* climb a little */
	in.forward = 1.0f;
	for (i = 0; i < 600; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_player_motor_get_position(motor, p);
		if (lf_player_motor_get_mode(motor) == LF_MOTOR_MODE_CLIMB && p[1] > 1.5f)
			break;
	}
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);
	landing.count = 0;

	/* let go: the fall starts at the wall, no damage from 1.5 */
	in.forward = 0.0f;
	run(motor, &in, 2.0f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	g_assert_true(lf_player_motor_is_grounded(motor));
	g_assert_cmpuint(landing.count, ==, 1);
	g_assert_cmpfloat(landing.fall, >, 1.4);
	g_assert_cmpfloat(landing.fall, <, 1.8);
	g_assert_cmpint(landing.damage, ==, 0);
}

/* a poor climber slips: the checks fail and gravity takes over */
static void
test_climb_slipping(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = make_motor(config, NULL, world, 0, 0);
	g_autoptr(LfRandom) random = lf_random_new(7);
	gfloat start[3] = { 4.5f, 0, 0 };
	LfMotorInput in;
	gboolean slipped;
	guint i;
	Watch w;

	watch(motor, &w);
	lf_player_motor_set_random(motor, random);
	lf_player_motor_set_position(motor, start);
	settle(motor);
	input_zero(&in);
	in.forward = 1.0f;
	in.yaw = 90.0f;
	slipped = FALSE;
	for (i = 0; i < (guint)(30.0f / DT) && !slipped; i++) {
		lf_player_motor_step(motor, &in, DT);
		slipped = lf_player_motor_is_slipping(motor);
	}
	g_assert_true(slipped);
	g_assert_cmpuint(w.skills, >=, 2);
}

/* advanced climbing: down with back, sideways with strafe, jump off */
static void
test_climb_advanced(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = make_motor(config, NULL, world, 100, 100);
	gfloat start[3] = { 4.5f, 0, 0 };
	gfloat p[3];
	gfloat q[3];
	LfMotorInput in;
	guint i;

	lf_player_motor_set_advanced_climbing(motor, TRUE);
	g_assert_true(lf_player_motor_get_advanced_climbing(motor));
	lf_player_motor_set_position(motor, start);
	settle(motor);

	input_zero(&in);
	in.forward = 1.0f;
	in.yaw = 90.0f;
	for (i = 0; i < 600; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_player_motor_get_position(motor, p);
		if (lf_player_motor_get_mode(motor) == LF_MOTOR_MODE_CLIMB && p[1] > 1.0f)
			break;
	}
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);

	/* advanced: still holds without pushing (only jump / crouch let go) */
	in.forward = 0.0f;
	lf_player_motor_get_position(motor, p);
	run(motor, &in, 0.5f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpfloat(q[1], >=, p[1] - 0.01f);

	/* strafe right (the motor's right at yaw 90 is +Z) moves along the wall */
	in.right = 1.0f;
	lf_player_motor_get_position(motor, p);
	run(motor, &in, 0.5f);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);
	g_assert_cmpfloat(q[2], >, p[2] + 0.3f);
	in.right = 0.0f;

	/* back climbs down */
	in.forward = -1.0f;
	lf_player_motor_get_position(motor, p);
	run(motor, &in, 0.3f);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpfloat(q[1], <, p[1] - 0.2f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);

	/* jump lets go and jumps off at once (WallEject) */
	in.forward = 0.0f;
	in.jump = TRUE;
	lf_player_motor_get_position(motor, p);
	lf_player_motor_step(motor, &in, DT);
	in.jump = FALSE;
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_JUMP);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpfloat(q[1], >, p[1]);
	run(motor, &in, 2.0f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/* advanced climbing: climb under a ceiling, hang, move along it, drop */
static void
test_hang(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = make_motor(config, NULL, world, 100, 100);
	gfloat start[3] = { -12, 0, 0 };
	gfloat p[3];
	gfloat q[3];
	LfMotorInput in;
	Watch w;
	guint i;

	watch(motor, &w);
	lf_player_motor_set_advanced_climbing(motor, TRUE);
	lf_player_motor_set_position(motor, start);
	settle(motor);

	/* push west into the wall under the ceiling until hanging */
	input_zero(&in);
	in.forward = 1.0f;
	in.yaw = 90.0f;
	in.yaw = 90.0f;
	/* facing +X towards x = -11 */
	for (i = 0; i < (guint)(10.0f / DT) && lf_player_motor_get_mode(motor) != LF_MOTOR_MODE_HANG; i++)
		lf_player_motor_step(motor, &in, DT);
	g_assert_true(w.seen[LF_MOTOR_MODE_CLIMB]);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_HANG);
	lf_player_motor_get_position(motor, p);
	/* the head is at the ceiling (2.6) */
	g_assert_cmpfloat_with_epsilon(p[1] + lf_player_motor_get_height(motor), 2.6f, 0.06f);

	/* back moves along the ceiling, away from the wall, still hanging */
	in.forward = -1.0f;
	run(motor, &in, 1.0f);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_HANG);
	g_assert_cmpfloat(q[0], <, p[0] - 0.5f);
	g_assert_cmpfloat_with_epsilon(q[1] + lf_player_motor_get_height(motor), 2.6f, 0.06f);

	/* crouch lets go */
	in.forward = 0.0f;
	in.crouch = TRUE;
	lf_player_motor_step(motor, &in, DT);
	in.crouch = FALSE;
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	run(motor, &in, 2.0f);
	g_assert_true(lf_player_motor_is_grounded(motor));

	/* without advanced climbing there is no hanging */
	lf_player_motor_set_advanced_climbing(motor, FALSE);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
}

/* advanced climbing: back off the 10 high ledge, swing down, climb down safely */
static void
test_rappel(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = NULL;
	gfloat top[3] = { 13.0f, 10.0f, 12.0f };
	gfloat p[3];
	LfMotorInput in;
	Landing landing;
	Watch w;
	gboolean no_save_seen;
	guint i;

	memset(&landing, 0, sizeof(landing));
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, 0);
	motor = make_motor(config, hooks, world, 100, 100);
	watch(motor, &w);
	lf_player_motor_set_advanced_climbing(motor, TRUE);
	lf_player_motor_set_position(motor, top);
	settle(motor);
	landing.count = 0;

	/* face west (yaw 270) and walk backwards: east, off the edge at x = 14 */
	input_zero(&in);
	in.forward = -1.0f;
	in.yaw = 270.0f;
	no_save_seen = FALSE;
	for (i = 0; i < (guint)(12.0f / DT) && !(lf_player_motor_is_grounded(motor) && w.seen[LF_MOTOR_MODE_CLIMB]); i++) {
		lf_player_motor_step(motor, &in, DT);
		if (lf_player_motor_get_mode(motor) == LF_MOTOR_MODE_RAPPEL && !lf_player_motor_can_save(motor))
			no_save_seen = TRUE;
	}
	g_assert_true(w.seen[LF_MOTOR_MODE_RAPPEL]);
	g_assert_true(no_save_seen);
	g_assert_true(w.seen[LF_MOTOR_MODE_CLIMB]);
	/* climbed all the way down the face */
	run(motor, &in, 0.1f);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.05f);
	g_assert_cmpfloat(p[0], >, 14.0f);
	g_assert_cmpfloat(p[0], <, 15.5f);
	/* nothing near a damaging fall */
	g_assert_cmpint(landing.damage, <=, 0);
	g_assert_true(lf_player_motor_can_save(motor));

	/* without advanced climbing the same walk is a plain fall */
	{
		Landing fall;

		memset(&fall, 0, sizeof(fall));
		lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &fall, NULL, 0);
		lf_player_motor_set_advanced_climbing(motor, FALSE);
		lf_player_motor_set_position(motor, top);
		settle(motor);
		fall.count = 0;
		for (i = 0; i < (guint)(6.0f / DT) && fall.count == 0; i++)
			lf_player_motor_step(motor, &in, DT);
		g_assert_cmpuint(fall.count, ==, 1);
		g_assert_cmpint(fall.damage, >, 0);
	}
}

/* ========================================================================== */
/*                                   Swimming                                 */
/* ========================================================================== */

/* a 3 deep pool over the whole floor (surface y = 3) */
static LfWater *
make_pool(void)
{
	LfWater *water;

	water = lf_water_new();
	lf_water_add_region(water, -20, -20, 20, 20, 3.0f, -120);
	return water;
}

static void
test_swim(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfWater) water = make_pool();
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorAbilities abilities;
	gfloat above[3] = { -2, 8, -2 };
	gfloat p[3];
	gfloat q[3];
	gfloat v[3];
	gfloat walk;
	LfMotorInput in;
	Landing landing;
	Watch w;

	memset(&landing, 0, sizeof(landing));
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, 0);
	motor = make_motor(config, hooks, world, 50, 50);
	watch(motor, &w);
	lf_player_motor_set_water(motor, water);
	g_assert_true(lf_player_motor_get_water(motor) == water);

	/* a fall into the pool splashes and never lands hard */
	lf_player_motor_set_position(motor, above);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	input_zero(&in);
	run(motor, &in, 2.0f);
	g_assert_cmpuint(w.splashes, ==, 1);
	g_assert_cmpuint(landing.count, ==, 0);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), >=, LF_WATER_DEPTH_SWIMMING);
	/* no gravity in water, and the swimmer is crouched (forcedSwimCrouch) */
	lf_player_motor_get_position(motor, p);
	run(motor, &in, 1.0f);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpfloat_with_epsilon(q[1], p[1], 1e-3f);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_height(motor), LF_PLAYER_MOTOR_CROUCH_HEIGHT, 1e-3f);

	/* forward at the swim speed: base * swimming / 200 + base / 4 */
	walk = lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK);
	in.forward = 1.0f;
	run(motor, &in, 0.5f);
	lf_player_motor_get_velocity(motor, v);
	g_assert_cmpfloat_with_epsilon(sqrtf(v[0] * v[0] + v[2] * v[2]), walk * 0.25f + walk / 4.0f, 0.02f);
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_WALK);
	in.forward = 0.0f;

	/* up rises until the head is at the surface, no higher */
	in.up = 1.0f;
	run(motor, &in, 3.0f);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1] + 0.5f * lf_player_motor_get_height(motor) + LF_WATER_SURFACE_OFFSET,
	                               3.0f, 0.05f);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SWIMMING);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);

	/* down (crouch) to the bottom: submerged */
	in.up = 0.0f;
	in.crouch = TRUE;
	run(motor, &in, 3.0f);
	in.crouch = FALSE;
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.02f);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SUBMERGED);

	/* overencumbered: sinks whatever is pressed */
	in.up = 1.0f;
	run(motor, &in, 1.0f);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[1], >, 0.5f);
	lf_player_motor_get_abilities(motor, &abilities);
	abilities.overencumbered = TRUE;
	lf_player_motor_set_abilities(motor, &abilities);
	run(motor, &in, 2.0f);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpfloat(q[1], <, p[1] - 0.4f);

	/* swimming onto the 3 high block's top leaves the water */
	abilities.overencumbered = FALSE;
	lf_player_motor_set_abilities(motor, &abilities);
	{
		gfloat on_block[3] = { 7, 3, 0 };

		lf_player_motor_set_position(motor, on_block);
		settle(motor);
		g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
		g_assert_cmpint(lf_player_motor_get_water_depth(motor), <=, LF_WATER_DEPTH_SHALLOW);
	}

	/* without water nothing is wet */
	lf_player_motor_set_water(motor, NULL);
	lf_player_motor_set_position(motor, above);
	settle(motor);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_NONE);
}

/* a climb out of the water: checks never fail with the feet under water */
static void
test_swim_climb_out(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfWater) water = lf_water_new();
	g_autoptr(LfPlayerMotor) motor = make_motor(config, NULL, world, 0, 0);
	g_autoptr(LfRandom) random = lf_random_new(3);
	gfloat start[3] = { 3, 0.5f, 0 };
	gfloat p[3];
	LfMotorInput in;
	Watch w;
	guint i;

	/* water 2.6 deep west of the block, the block's top above it */
	lf_water_add_region(water, -20, -20, 5, 20, 2.6f, LF_WATER_LEVEL_NONE);
	watch(motor, &w);
	lf_player_motor_set_random(motor, random);
	lf_player_motor_set_water(motor, water);
	lf_player_motor_set_position(motor, start);
	input_zero(&in);
	in.forward = 1.0f;
	in.yaw = 90.0f;
	for (i = 0; i < (guint)(15.0f / DT); i++) {
		lf_player_motor_get_position(motor, p);
		if (lf_player_motor_is_grounded(motor) && p[1] > 2.9f)
			break;
		lf_player_motor_step(motor, &in, DT);
	}
	run(motor, &in, 0.3f);
	g_assert_true(w.seen[LF_MOTOR_MODE_SWIM]);
	g_assert_true(w.seen[LF_MOTOR_MODE_CLIMB]);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[0], >, 5.0f);
	g_assert_cmpfloat_with_epsilon(p[1], 3.0f, 0.05f);
}

/* Water Walking stands on the surface; Levitate flies along the look */
static void
test_water_walking_and_levitation(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfWater) water = make_pool();
	g_autoptr(LfPlayer) player = make_player();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = NULL;
	gfloat above[3] = { -15, 5, -15 };
	gfloat p[3];
	gfloat q[3];
	LfMotorInput in;
	Landing landing;
	Watch w;

	memset(&landing, 0, sizeof(landing));
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, 0);
	motor = lf_player_motor_new(config, hooks);
	lf_player_motor_set_collision_world(motor, world);
	watch(motor, &w);
	lf_player_motor_bind_effects(motor, lf_entity_get_effects(LF_ENTITY(player)));
	lf_player_motor_set_water(motor, water);
	cast_self(player, "WaterWalking");
	g_assert_true((lf_effect_manager_get_flags(lf_entity_get_effects(LF_ENTITY(player))) &
	               LF_ENTITY_EFFECT_FLAGS_WATER_WALKING) != 0);

	/* drop from 5 onto the pool's surface at 3 */
	lf_player_motor_set_position(motor, above);
	input_zero(&in);
	run(motor, &in, 2.0f);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 3.0f, 1e-3f);
	g_assert_true(lf_player_motor_is_grounded(motor));
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	g_assert_cmpuint(w.splashes, ==, 0);
	g_assert_cmpuint(landing.count, ==, 1);
	g_assert_cmpfloat_with_epsilon(landing.fall, 2.0, 0.05);

	/* walking on the water splashes like wading */
	in.forward = 1.0f;
	run(motor, &in, 3.0f);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpfloat_with_epsilon(q[1], 3.0f, 1e-3f);
	g_assert_cmpfloat(q[2], >, p[2] + 5.0f);
	g_assert_cmpuint(w.steps[LF_WATER_DEPTH_SHALLOW], >, 0);
	g_assert_cmpuint(w.steps[LF_WATER_DEPTH_NONE], ==, 0);
	in.forward = 0.0f;

	/* levitation: forward with the look 45 degrees up climbs */
	cast_self(player, "Levitate");
	lf_player_motor_get_position(motor, p);
	in.forward = 1.0f;
	in.pitch = 45.0f;
	run(motor, &in, 1.0f);
	lf_player_motor_get_position(motor, q);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_LEVITATE);
	g_assert_cmpfloat_with_epsilon(q[1] - p[1], 4.0f * sinf((gfloat)G_PI / 4.0f), 0.05f);
	g_assert_cmpfloat_with_epsilon(q[2] - p[2], 4.0f * cosf((gfloat)G_PI / 4.0f), 0.05f);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_NONE);
}

/* an exterior water tile: sunk body, swim speed, no jumps, no fall damage */
static void
test_water_tile(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	gfloat start[3] = { 0, 0, 0 };
	gfloat p[3];
	gfloat v[3];
	gfloat walk;
	LfMotorInput in;

	lf_player_motor_set_position(motor, start);
	settle(motor);
	lf_player_motor_set_on_water_tile(motor, TRUE);
	input_zero(&in);
	run(motor, &in, 1.0f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_height(motor), LF_PLAYER_MOTOR_SWIM_HEIGHT, 1e-3f);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SWIMMING);

	in.jump = TRUE;
	lf_player_motor_step(motor, &in, DT);
	in.jump = FALSE;
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[1], <=, 0.0f + 1e-4f);

	walk = lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK);
	in.forward = 1.0f;
	run(motor, &in, 0.5f);
	lf_player_motor_get_velocity(motor, v);
	g_assert_cmpfloat_with_epsilon(sqrtf(v[0] * v[0] + v[2] * v[2]), walk * 0.25f + walk / 4.0f, 0.02f);

	lf_player_motor_set_on_water_tile(motor, FALSE);
	run(motor, &in, 1.0f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_height(motor), LF_PLAYER_MOTOR_STANDING_HEIGHT, 1e-3f);
}

/* ========================================================================== */
/*                         Jumping, footsteps, head bob                       */
/* ========================================================================== */

static void
test_jump_skill(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	LfMotorAbilities abilities;
	gfloat start[3] = { 0, 0, 0 };
	gfloat p[3];
	gfloat apex;
	gfloat v;
	LfMotorInput in;
	guint i;

	lf_motor_abilities_init(&abilities);
	abilities.jumping = 100;
	abilities.athleticism = TRUE;
	lf_player_motor_set_abilities(motor, &abilities);
	lf_player_motor_set_position(motor, start);
	settle(motor);
	input_zero(&in);
	in.jump = TRUE;
	lf_player_motor_step(motor, &in, DT);
	in.jump = FALSE;
	apex = 0.0f;
	for (i = 0; i < 120; i++) {
		lf_player_motor_get_position(motor, p);
		apex = MAX(apex, p[1]);
		lf_player_motor_step(motor, &in, DT);
	}
	/* AcrobatMotor: 4.5 * (1 + 100 * 0.5 / 100 + 0.1) */
	v = LF_PLAYER_MOTOR_JUMP_SPEED * 1.6f;
	g_assert_cmpfloat_with_epsilon(apex, v * v / (2.0f * LF_PLAYER_MOTOR_GRAVITY), 0.08f);
}

static void
test_footsteps(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	g_autoptr(LfWater) shallow = lf_water_new();
	gfloat start[3] = { 0, 0, 0 };
	gfloat walk;
	guint expect;
	LfMotorInput in;
	Watch w;

	watch(motor, &w);
	lf_player_motor_set_position(motor, start);
	settle(motor);
	input_zero(&in);
	in.forward = 1.0f;
	walk = lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK);
	run(motor, &in, 4.0f);
	expect = (guint)(walk * 4.0f / LF_PLAYER_MOTOR_STEP_INTERVAL);
	g_assert_cmpuint(w.steps[LF_WATER_DEPTH_NONE], >=, expect - 1);
	g_assert_cmpuint(w.steps[LF_WATER_DEPTH_NONE], <=, expect);
	g_assert_cmpfloat(w.last_volume, ==, 1.0);

	/* sneaking is half as loud */
	in.sneak = TRUE;
	run(motor, &in, 3.0f);
	g_assert_cmpfloat(w.last_volume, ==, 0.5);
	in.sneak = FALSE;

	/* wading in 0.8 deep water */
	lf_water_add_region(shallow, -100, -100, 100, 100, 0.8f, LF_WATER_LEVEL_NONE);
	lf_player_motor_set_water(motor, shallow);
	run(motor, &in, 3.0f);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SHALLOW);
	g_assert_cmpuint(w.steps[LF_WATER_DEPTH_SHALLOW], >, 0);

	/* standing still makes no steps */
	memset(w.steps, 0, sizeof(w.steps));
	in.forward = 0.0f;
	run(motor, &in, 3.0f);
	g_assert_cmpuint(w.steps[LF_WATER_DEPTH_SHALLOW] + w.steps[LF_WATER_DEPTH_NONE], ==, 0);
}

static void
test_head_bobber(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	g_autoptr(LfHeadBobber) bob = lf_head_bobber_new();
	gfloat start[3] = { 0, 0, 0 };
	gfloat offset[2];
	gfloat nod[2];
	gfloat most;
	LfMotorInput in;
	guint i;

	lf_player_motor_set_position(motor, start);
	settle(motor);
	input_zero(&in);
	in.forward = 1.0f;
	most = 0.0f;
	for (i = 0; i < 120; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_head_bobber_update(bob, motor, TRUE, DT);
		lf_head_bobber_get_offset(bob, offset);
		lf_head_bobber_get_nod(bob, nod);
		g_assert_cmpfloat(fabsf(offset[0]), <=, 0.045f + 1e-4f);
		g_assert_cmpfloat(offset[1], <=, 0.062f + 1e-4f);
		g_assert_cmpfloat(nod[0], <=, 0.0f);
		most = MAX(most, offset[1]);
	}
	g_assert_cmpint(lf_head_bobber_get_style(bob), ==, LF_BOB_STYLE_WALKING);
	g_assert_cmpfloat(most, >, 0.03f);

	in.run = TRUE;
	for (i = 0; i < 30; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_head_bobber_update(bob, motor, TRUE, DT);
	}
	g_assert_cmpint(lf_head_bobber_get_style(bob), ==, LF_BOB_STYLE_RUNNING);

	/* stopping eases back to rest within half a second */
	input_zero(&in);
	for (i = 0; i < 60; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_head_bobber_update(bob, motor, TRUE, DT);
	}
	lf_head_bobber_get_offset(bob, offset);
	g_assert_cmpfloat(fabsf(offset[0]) + fabsf(offset[1]), <, 1e-3f);

	/* off: at rest */
	in.forward = 1.0f;
	for (i = 0; i < 30; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_head_bobber_update(bob, motor, FALSE, DT);
	}
	lf_head_bobber_get_offset(bob, offset);
	g_assert_cmpfloat(offset[0], ==, 0.0f);
	g_assert_cmpfloat(offset[1], ==, 0.0f);
}

/* ========================================================================== */
/*                                 Save state                                 */
/* ========================================================================== */

static void
test_save_restore(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = make_motor(config, NULL, world, 100, 100);
	g_autoptr(LfPlayerMotor) loaded = make_motor(config, NULL, world, 100, 100);
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	gfloat start[3] = { 4.5f, 0, 0 };
	gfloat p[3];
	gfloat q[3];
	LfMotorInput in;
	guint i;

	lf_player_motor_set_position(motor, start);
	settle(motor);
	input_zero(&in);
	in.forward = 1.0f;
	in.yaw = 90.0f;
	for (i = 0; i < 600; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_player_motor_get_position(motor, p);
		if (lf_player_motor_get_mode(motor) == LF_MOTOR_MODE_CLIMB && p[1] > 1.0f)
			break;
	}
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);
	state = lf_player_motor_save_state(motor);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));

	/* restore onto a fresh motor: the same body, still climbing */
	g_assert_true(lf_player_motor_restore_state(loaded, state, &error));
	g_assert_no_error(error);
	lf_player_motor_get_position(loaded, q);
	g_assert_cmpfloat(q[0], ==, p[0]);
	g_assert_cmpfloat(q[1], ==, p[1]);
	g_assert_cmpint(lf_player_motor_get_mode(loaded), ==, LF_MOTOR_MODE_CLIMB);

	/* FreezeMotor: still for a second, then the climb goes on */
	run(loaded, &in, 0.5f);
	lf_player_motor_get_position(loaded, q);
	g_assert_cmpfloat(q[1], ==, p[1]);
	run(loaded, &in, 1.5f);
	lf_player_motor_get_position(loaded, q);
	g_assert_cmpfloat(q[1], >, p[1] + 0.3f);
	g_assert_cmpint(lf_player_motor_get_mode(loaded), ==, LF_MOTOR_MODE_CLIMB);

	/* round trip of the round trip */
	{
		g_autoptr(GVariant) again = lf_player_motor_save_state(loaded);
		g_autoptr(LfPlayerMotor) third = make_motor(config, NULL, world, 100, 100);

		g_assert_true(lf_player_motor_restore_state(third, again, &error));
		g_assert_no_error(error);
		lf_player_motor_get_position(third, p);
		lf_player_motor_get_position(loaded, q);
		g_assert_cmpfloat(p[1], ==, q[1]);
	}

	/* bad states change nothing */
	{
		GVariantDict dict;
		g_autoptr(GVariant) bad = NULL;
		g_autoptr(GVariant) rappel = NULL;
		g_autoptr(GVariant) nan_feet = NULL;
		g_autoptr(GVariant) wrong = g_variant_ref_sink(g_variant_new_int32(3));
		gfloat before[3];

		lf_player_motor_get_position(loaded, before);

		g_variant_dict_init(&dict, state);
		g_variant_dict_remove(&dict, "height");
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_player_motor_restore_state(loaded, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "mode", "s", "rappel");
		rappel = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_player_motor_restore_state(loaded, rappel, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "feet", "(ddd)", NAN, 0.0, 0.0);
		nan_feet = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_player_motor_restore_state(loaded, nan_feet, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		g_assert_false(lf_player_motor_restore_state(loaded, wrong, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		lf_player_motor_get_position(loaded, q);
		g_assert_cmpfloat(q[1], ==, before[1]);
		g_assert_cmpint(lf_player_motor_get_mode(loaded), ==, LF_MOTOR_MODE_CLIMB);
	}

	/* a teleport lets go of the wall */
	lf_player_motor_set_position(loaded, start);
	g_assert_cmpint(lf_player_motor_get_mode(loaded), ==, LF_MOTOR_MODE_GROUND);
}

static void
test_abilities(void)
{
	g_autoptr(LfConfig) config = make_config();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	g_autoptr(LfMotorAbilities) copy = NULL;
	LfMotorAbilities a;
	LfMotorAbilities b;

	lf_player_motor_get_abilities(motor, &a);
	g_assert_cmpint(a.running, ==, 50);
	g_assert_cmpint(a.jumping, ==, 0);
	g_assert_cmpint(a.luck, ==, 50);
	a.climbing = 400;
	a.swimming = -3;
	a.climbing_bonus = 30;
	lf_player_motor_set_abilities(motor, &a);
	lf_player_motor_get_abilities(motor, &b);
	g_assert_cmpint(b.climbing, ==, 100);
	g_assert_cmpint(b.swimming, ==, 0);
	g_assert_cmpint(b.climbing_bonus, ==, 30);
	copy = lf_motor_abilities_copy(&b);
	g_assert_cmpint(copy->climbing, ==, 100);
	g_assert_true(G_TYPE_IS_BOXED(LF_TYPE_MOTOR_ABILITIES));

	/* nicks are the names scripts and saves use */
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_MOTOR_MODE, LF_MOTOR_MODE_RAPPEL), ==, "rappel");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_WATER_DEPTH, LF_WATER_DEPTH_SUBMERGED), ==, "submerged");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_BOB_STYLE, LF_BOB_STYLE_SWIMMING), ==, "swimming");
}

/* ========================================================================== */
/*                              Water renderer (CPU)                          */
/* ========================================================================== */

static void
test_renderer_build(void)
{
	g_autoptr(LfWaterRenderer) renderer = lf_water_renderer_new();
	g_autoptr(LfWater) water = make_pool();
	g_autoptr(GError) error = NULL;
	gfloat eye[3] = { 0, 1, 0 };

	g_assert_true(lf_water_renderer_build(renderer, NULL, -1, &error));
	g_assert_cmpuint(lf_water_renderer_get_quad_count(renderer), ==, 0);
	g_assert_cmpint(lf_water_renderer_get_ground_archive(renderer), ==, LF_WATER_RENDERER_DEFAULT_ARCHIVE);

	lf_water_add_region(water, 30, 30, 40, 40, 1.0f, LF_WATER_LEVEL_NONE);
	g_assert_true(lf_water_renderer_build(renderer, water, 402, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_water_renderer_get_quad_count(renderer), ==, 2);
	g_assert_cmpint(lf_water_renderer_get_ground_archive(renderer), ==, 402);

	/* under the pool's surface the tint is at full strength */
	g_assert_cmpfloat(lf_water_renderer_get_underwater_alpha(renderer, water, eye), >, 0.5f);
	eye[1] = 10.0f;
	g_assert_cmpfloat(lf_water_renderer_get_underwater_alpha(renderer, water, eye), ==, 0.0f);
	g_assert_cmpfloat(lf_water_renderer_get_underwater_alpha(renderer, NULL, eye), ==, 0.0f);
}

/* pack-close: inland water regions (rows of terrain cells of one level)
 * are built as one heightfield: the shared corners of cells of different
 * levels meet at their mean (no open step between them), the outer
 * corners stay at their cell's level, the dungeon's regions stay quads */
static void
test_renderer_inland(void)
{
	g_autoptr(LfWaterRenderer) renderer = lf_water_renderer_new();
	g_autoptr(LfWater) water = lf_water_new();
	g_autoptr(GError) error = NULL;
	const gfloat t = LF_TERRAIN_TILE_SIZE;
	gfloat y;

	/* a row of two cells at 2.0 m, the next row one cell at 1.0 m */
	lf_water_add_region(water, 0.0f, 0.0f, 2.0f * t, t, 2.0f, LF_WATER_INLAND_LEVEL);
	lf_water_add_region(water, 0.0f, t, t, 2.0f * t, 1.0f, LF_WATER_INLAND_LEVEL);
	/* a dungeon pool far off */
	lf_water_add_region(water, 100.0f, 100.0f, 110.0f, 110.0f, 5.0f, LF_WATER_LEVEL_NONE);
	g_assert_true(lf_water_renderer_build(renderer, water, 302, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_water_renderer_get_inland_cell_count(renderer), ==, 3);
	g_assert_cmpuint(lf_water_renderer_get_quad_count(renderer), ==, 3 + 1);
	/* outer corners at their level */
	g_assert_true(lf_water_renderer_get_inland_corner(renderer, 0.0f, 0.0f, &y));
	g_assert_cmpfloat_with_epsilon(y, 2.0f, 1e-5f);
	g_assert_true(lf_water_renderer_get_inland_corner(renderer, 0.0f, 2.0f * t, &y));
	g_assert_cmpfloat_with_epsilon(y, 1.0f, 1e-5f);
	/* the shared edge: one height for both rows, between their levels */
	g_assert_true(lf_water_renderer_get_inland_corner(renderer, 0.0f, t, &y));
	g_assert_cmpfloat_with_epsilon(y, 1.5f, 1e-5f);
	g_assert_true(lf_water_renderer_get_inland_corner(renderer, t, t, &y));
	g_assert_cmpfloat_with_epsilon(y, (2.0f + 2.0f + 1.0f) / 3.0f, 1e-5f);
	g_assert_false(lf_water_renderer_get_inland_corner(renderer, 5.0f * t, 5.0f * t, &y));
	/* without inland water: none */
	g_assert_true(lf_water_renderer_build(renderer, NULL, 302, &error));
	g_assert_cmpuint(lf_water_renderer_get_inland_cell_count(renderer), ==, 0);
}

/* ========================================================================== */
/*                         The session's movement rules                       */
/* ========================================================================== */

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfPlayer   *player;      /* the session's */
	LfMovement *movement;
	guint       messages;
	guint       sounds;
} Sess;

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	(void)text;
	((Sess *)user_data)->messages++;
}

static void
on_sound(
	LfSession *session,
	gint       clip,
	gboolean   positional,
	gdouble    x,
	gdouble    y,
	gdouble    z,
	gdouble    volume,
	gpointer   user_data
){
	(void)session;
	(void)positional;
	(void)x;
	(void)y;
	(void)z;
	(void)volume;
	if (clip == LF_SOUND_CLIP_SPLASH_LARGE)
		((Sess *)user_data)->sounds++;
}

static void
sess_open(Sess *t)
{
	g_autoptr(LfPlayer) player = NULL;
	GPtrArray *classes;
	LfCareer *career;

	memset(t, 0, sizeof(*t));
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	/* ten game minutes per second: the per minute rules run often */
	g_object_set(t->world.config, "world-time-scale", 600.0, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	lf_player_motor_set_collision_world(lf_session_get_player_motor(t->session), NULL);
	classes = lf_session_get_classes(t->session);
	g_assert_nonnull(classes);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Swimmer", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	t->movement = (LfMovement *)g_object_ref(lf_movement_get_for_session(t->session));
	g_signal_connect(t->session, "message", G_CALLBACK(on_message), t);
	g_signal_connect(t->session, "sound", G_CALLBACK(on_sound), t);
}

static void
sess_close(Sess *t)
{
	g_clear_object(&t->movement);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

static void
sess_run(
	Sess    *t,
	gdouble  seconds
){
	guint n;
	guint i;

	n = (guint)(seconds / 0.05 + 0.5);
	for (i = 0; i < n && !lf_session_is_player_dead(t->session); i++)
		lf_session_step(t->session, 0.05);
}

/* stand-ins for a section that takes the movement's name */
static GVariant *
dummy_save(
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	(void)error;
	return g_variant_ref_sink(g_variant_new_boolean(TRUE));
}

static gboolean
dummy_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)state;
	(void)user_data;
	(void)error;
	return TRUE;
}

/* the motor is given the player's skills; drowning; Swimming tallies */
static void
test_session_drowning(void)
{
	Sess t;
	LfPlayerMotor *motor;
	LfMotorAbilities abilities;
	gfloat feet[3];
	gint max_breath;
	gint uses_before;
	gint peak;
	guint i;

	sess_open(&t);
	motor = lf_session_get_player_motor(t.session);
	g_assert_true(lf_player_motor_get_water(motor) == lf_movement_get_water(t.movement));
	/* one movement per session, kept on the session */
	g_assert_true(lf_movement_get_for_session(t.session) == t.movement);
	g_assert_cmpuint(lf_water_get_region_count(lf_movement_get_water(t.movement)), ==, 0);

	/* abilities follow the entity */
	lf_entity_set_skill(LF_ENTITY(t.player), LF_SKILL_CLIMBING, 77);
	sess_run(&t, 0.1);
	lf_player_motor_get_abilities(motor, &abilities);
	g_assert_cmpint(abilities.climbing, ==, 77);
	g_assert_cmpint(abilities.swimming, ==, lf_entity_get_skill(LF_ENTITY(t.player), LF_SKILL_SWIMMING));

	/* the save section is ours */
	g_assert_false(lf_save_game_register_section(lf_session_get_save_game(t.session),
	                                             LF_MOVEMENT_SAVE_SECTION, 2, dummy_save, dummy_load, NULL, NULL));

	/* deep water over the player */
	lf_player_motor_get_position(motor, feet);
	lf_water_add_region(lf_movement_get_water(t.movement), feet[0] - 50, feet[2] - 50,
	                    feet[0] + 50, feet[2] + 50, feet[1] + 20.0f, LF_WATER_LEVEL_NONE);
	max_breath = lf_movement_get_max_breath(t.movement);
	g_assert_cmpint(max_breath, ==,
	                lf_entity_get_attribute(LF_ENTITY(t.player), LF_ATTRIBUTE_ENDURANCE) / 2);
	g_assert_cmpint(max_breath, >, 2);
	uses_before = lf_player_get_skill_uses(t.player, LF_SKILL_SWIMMING);

	sess_run(&t, 0.5);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SUBMERGED);
	g_assert_cmpuint(t.sounds, ==, 1);
	peak = lf_movement_get_breath(t.movement);
	g_assert_cmpint(peak, >=, max_breath - 1);
	g_assert_cmpint(peak, <=, max_breath);

	/* about a point a second, then death */
	sess_run(&t, 3.2);
	g_assert_cmpint(lf_movement_get_breath(t.movement), <, peak - 1);
	g_assert_cmpint(lf_movement_get_breath(t.movement), >, peak - 5);
	g_assert_false(lf_session_is_player_dead(t.session));
	for (i = 0; i < 200 && !lf_session_is_player_dead(t.session); i++)
		sess_run(&t, 1.0);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(t.player)));
	g_assert_cmpint(lf_player_get_skill_uses(t.player, LF_SKILL_SWIMMING), >, uses_before);
	sess_close(&t);
}


/* pack-behaviours: a pond's water volume (the level the streamed inland
 * water carries, lf_movement_lay_inland_water()) is water like the sea's
 * and a dungeon's: the player swims, dives below its surface (crouch),
 * runs out of breath under it, rises to the surface again and breathes;
 * the regions go with their level and nothing else */
static void
test_session_inland_dive(void)
{
	Sess t;
	LfPlayerMotor *motor;
	LfMotorInput in;
	gfloat feet[3];
	gfloat surface;
	gfloat p[3];
	gint peak;

	sess_open(&t);
	motor = lf_session_get_player_motor(t.session);
	lf_player_motor_get_position(motor, feet);
	/* a pond 3 m deep around the player's head, and the sea's own water elsewhere */
	surface = feet[1] + 3.0f;
	lf_water_add_region(lf_movement_get_water(t.movement), feet[0] - 6.0f, feet[2] - 6.0f, feet[0] + 6.0f,
	                    feet[2] + 6.0f, surface, LF_WATER_INLAND_LEVEL);
	lf_water_add_region(lf_movement_get_water(t.movement), feet[0] + 100.0f, feet[2] + 100.0f, feet[0] + 200.0f,
	                    feet[2] + 200.0f, surface, LF_WATER_LEVEL_NONE);

	/* --- in it: swimming --- */
	sess_run(&t, 0.2);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), >=, LF_WATER_DEPTH_SWIMMING);

	/* --- dive: below the surface, breath runs out --- */
	memset(&in, 0, sizeof(in));
	in.crouch = TRUE;
	lf_session_set_player_input(t.session, &in);
	sess_run(&t, 1.5);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[1] + lf_player_motor_get_height(motor), <, surface);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SUBMERGED);
	peak = lf_movement_get_breath(t.movement);
	g_assert_cmpint(peak, >, 0);
	in.crouch = FALSE;
	lf_session_set_player_input(t.session, &in);
	sess_run(&t, 3.2);
	g_assert_cmpint(lf_movement_get_breath(t.movement), <, peak);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SUBMERGED);

	/* --- up to the surface: the head out, breathing again --- */
	in.up = 1.0f;
	lf_session_set_player_input(t.session, &in);
	sess_run(&t, 4.0);
	in.up = 0.0f;
	lf_session_set_player_input(t.session, &in);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1] + 0.5f * lf_player_motor_get_height(motor) + LF_WATER_SURFACE_OFFSET,
	                               surface, 0.1f);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SWIMMING);
	sess_run(&t, 0.5);
	g_assert_cmpint(lf_movement_get_breath(t.movement), ==, 0);
	g_assert_false(lf_session_is_player_dead(t.session));

	/* --- outside the streamed world nothing was laid, so nothing is taken;
	 * the pond goes by its level, the sea's water stays --- */
	lf_movement_lay_inland_water(t.movement, NULL);
	g_assert_cmpuint(lf_water_count_level(lf_movement_get_water(t.movement), LF_WATER_INLAND_LEVEL), ==, 1);
	g_assert_cmpuint(lf_water_remove_level(lf_movement_get_water(t.movement), LF_WATER_INLAND_LEVEL), ==, 1);
	g_assert_cmpuint(lf_water_get_region_count(lf_movement_get_water(t.movement)), ==, 1);
	sess_close(&t);
}

/* Water Breathing: no breath is used */
static void
test_session_water_breathing(void)
{
	Sess t;
	LfPlayerMotor *motor;
	gfloat feet[3];

	sess_open(&t);
	motor = lf_session_get_player_motor(t.session);
	cast_self(t.player, "WaterBreathing");
	lf_player_motor_get_position(motor, feet);
	lf_water_add_region(lf_movement_get_water(t.movement), feet[0] - 50, feet[2] - 50,
	                    feet[0] + 50, feet[2] + 50, feet[1] + 20.0f, LF_WATER_LEVEL_NONE);
	sess_run(&t, 5.0);
	g_assert_cmpint(lf_player_motor_get_water_depth(motor), ==, LF_WATER_DEPTH_SUBMERGED);
	g_assert_cmpint(lf_movement_get_breath(t.movement), ==, 0);
	g_assert_false(lf_session_is_player_dead(t.session));

	/* set_breath clamps to the maximum */
	lf_movement_set_breath(t.movement, 100000);
	g_assert_cmpint(lf_movement_get_breath(t.movement), ==, lf_movement_get_max_breath(t.movement));
	sess_close(&t);
}

/* climbing in a session: tallies, the HUD message, the save section */
static void
test_session_climb_and_save(void)
{
	Sess t;
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(GError) error = NULL;
	LfPlayerMotor *motor;
	LfMotorInput in;
	gfloat start[3] = { 4.5f, 0, 0 };
	gint uses_before;
	guint i;

	sess_open(&t);
	/* a new game in the fixture's dungeon (its blocks have no water) */
	{
		g_autoptr(LfNewGameOptions) options = lf_new_game_options_new_from_config(t.world.config);

		g_assert_true(lf_new_game_start(t.session, options, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(t.session)), ==, LF_SPACE_DUNGEON);
	g_assert_cmpuint(lf_water_get_region_count(lf_movement_get_water(t.movement)), ==, 0);
	t.player = lf_session_get_player(t.session);
	motor = lf_session_get_player_motor(t.session);
	lf_player_motor_set_collision_world(motor, world);
	lf_entity_set_skill(LF_ENTITY(t.player), LF_SKILL_CLIMBING, 100);
	lf_session_teleport_player(t.session, start);
	uses_before = lf_player_get_skill_uses(t.player, LF_SKILL_CLIMBING);

	input_zero(&in);
	in.forward = 1.0f;
	lf_session_set_player_look(t.session, 90.0f, 0.0f);
	lf_session_set_player_input(t.session, &in);
	for (i = 0; i < 100 && lf_player_motor_get_mode(motor) != LF_MOTOR_MODE_CLIMB; i++)
		sess_run(&t, 0.05);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);
	g_assert_cmpint(lf_player_get_skill_uses(t.player, LF_SKILL_CLIMBING), >, uses_before);
	g_assert_cmpuint(t.messages, >, 0);

	/* quicksave while climbing, then a quickload brings the climb back */
	if (!lf_save_game_quicksave(lf_session_get_save_game(t.session), &error))
		g_printerr("QUICKSAVE: %s\n", error->message);
	g_assert_no_error(error);
	g_assert_no_error(error);
	lf_session_teleport_player(t.session, start);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	g_assert_true(lf_save_game_quickload(lf_session_get_save_game(t.session), &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);

	/* detached: no more hooks or section */
	lf_movement_detach(t.movement);
	g_assert_true(lf_save_game_register_section(lf_session_get_save_game(t.session),
	                                            LF_MOVEMENT_SAVE_SECTION, 2, dummy_save, dummy_load, NULL, NULL));
	sess_close(&t);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/movement/water/regions", test_water_regions);
	g_test_add_func("/movement/water/rdb-level", test_water_rdb_level);
	g_test_add_func("/movement/water/collision-split", test_water_collision_split);
	g_test_add_func("/movement/water/dungeon-builder", test_water_dungeon_builder);
	g_test_add_func("/movement/abilities", test_abilities);
	g_test_add_func("/movement/climb/onto-block", test_climb_onto_block);
	g_test_add_func("/movement/climb/release", test_climb_release);
	g_test_add_func("/movement/climb/slipping", test_climb_slipping);
	g_test_add_func("/movement/climb/advanced", test_climb_advanced);
	g_test_add_func("/movement/climb/hang", test_hang);
	g_test_add_func("/movement/climb/rappel", test_rappel);
	g_test_add_func("/movement/swim/pool", test_swim);
	g_test_add_func("/movement/swim/climb-out", test_swim_climb_out);
	g_test_add_func("/movement/swim/water-walking-levitation", test_water_walking_and_levitation);
	g_test_add_func("/movement/swim/water-tile", test_water_tile);
	g_test_add_func("/movement/jump-skill", test_jump_skill);
	g_test_add_func("/movement/footsteps", test_footsteps);
	g_test_add_func("/movement/head-bobber", test_head_bobber);
	g_test_add_func("/movement/save-restore", test_save_restore);
	g_test_add_func("/movement/renderer/build", test_renderer_build);
	g_test_add_func("/movement/session/drowning", test_session_drowning);
	g_test_add_func("/movement/water-renderer/inland", test_renderer_inland);
	g_test_add_func("/movement/session/inland-dive", test_session_inland_dive);
	g_test_add_func("/movement/session/water-breathing", test_session_water_breathing);
	g_test_add_func("/movement/session/climb-and-save", test_session_climb_and_save);
	return g_test_run();
}
