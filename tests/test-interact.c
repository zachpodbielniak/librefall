/*
 * test-interact.c - activation, RDB action chains and action doors (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U2.5.  A synthetic RDB room (tests/fixtures/lf-test-interact.h) runs
 * through LfActionSystem and LfActivation against an LfWorld built on
 * the synthetic ARENA2 of lf_tl_make_world().  Collision ray casts are
 * replaced by a fake (lf_activation_set_raycast_func()) where a test
 * needs static geometry or ladders, so the tests do not depend on the
 * physics unit.
 */

#include <librefall.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-interact.h"

#define EPS (1e-3f)

/* one recorded hook emission */
typedef struct {
	LfHookPoint  point;
	gint64       load_id;
	gint64       chain_index;
	gchar       *action;
	gboolean     open;
	gboolean     hit;
	gchar       *mode;
	gint64       building_type;
	gint64       block_x;
	gint64       record;
} Seen;

typedef struct {
	gchar            *root;
	gchar            *arena2;
	LfConfig         *config;
	LfHookBus        *hooks;
	LfVfs            *vfs;
	LfAssets         *assets;
	LfMapsFile       *maps;
	LfBlocksFile     *blocks;
	LfWorldTime      *clock;
	LfWorld          *world;
	LfScene          *scene;
	LfCollisionWorld *collision;
	LfActionSystem   *actions;
	LfActivation     *activation;

	GArray           *seen;         /* Seen */
	GPtrArray        *messages;     /* gchar * */
	guint             teleports;
	gdouble           teleport[4];
	gboolean          consume;      /* the activate handler consumes */
	LfHookDecision    vote;         /* the enter-building handler's vote */

	/* the fake ray cast */
	gboolean          fake_hit;
	LfCollisionHit    fake;
} Fixture;

static void
seen_clear(gpointer data)
{
	Seen *s;

	s = (Seen *)data;
	g_free(s->action);
	g_free(s->mode);
}

/* records every interesting hook; the activate handler may consume */
static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;
	Seen s;
	LfHookPoint point;

	f = (Fixture *)user_data;
	memset(&s, 0, sizeof(s));
	point = lf_hook_event_get_point(event);
	s.point = point;
	s.load_id = lf_hook_event_get_int(event, "load-id", -1);
	s.chain_index = lf_hook_event_get_int(event, "chain-index", -1);
	s.action = g_strdup(lf_hook_event_get_string(event, "action"));
	s.open = lf_hook_event_get_boolean(event, "open", FALSE);
	s.hit = lf_hook_event_get_boolean(event, "hit", FALSE);
	s.mode = g_strdup(lf_hook_event_get_string(event, "mode"));
	s.building_type = lf_hook_event_get_int(event, "building-type", -1);
	s.block_x = lf_hook_event_get_int(event, "block-x", -1);
	s.record = lf_hook_event_get_int(event, "record", -1);
	g_array_append_val(f->seen, s);

	if (point == LF_HOOK_ENTER_BUILDING)
		lf_hook_event_vote(event, f->vote);
	return point == LF_HOOK_ACTIVATE && f->consume;
}

static void
on_message(
	GObject     *emitter,
	const gchar *text,
	gpointer     user_data
){
	Fixture *f;

	(void)emitter;
	f = (Fixture *)user_data;
	g_ptr_array_add(f->messages, g_strdup(text));
}

static void
on_teleport(
	GObject  *emitter,
	gdouble   x,
	gdouble   y,
	gdouble   z,
	gdouble   yaw,
	gpointer  user_data
){
	Fixture *f;

	(void)emitter;
	f = (Fixture *)user_data;
	f->teleports++;
	f->teleport[0] = x;
	f->teleport[1] = y;
	f->teleport[2] = z;
	f->teleport[3] = yaw;
}

static gboolean
fake_raycast(
	const gfloat   *origin,
	const gfloat   *direction,
	gfloat          max_distance,
	LfCollisionHit *out_hit,
	gpointer        user_data
){
	Fixture *f;

	(void)origin;
	(void)direction;
	f = (Fixture *)user_data;
	if (!f->fake_hit || f->fake.distance > max_distance)
		return FALSE;
	*out_hit = f->fake;
	return TRUE;
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *blocks_path = NULL;
	g_autoptr(GError) error = NULL;
	LfHookPoint points[4];
	guint i;

	(void)data;
	memset(f, 0, sizeof(*f));
	f->root = g_dir_make_tmp("lf-interact-XXXXXX", NULL);
	f->arena2 = lf_tl_make_world(f->root, NULL);
	f->config = lf_config_new();
	f->hooks = lf_hook_bus_new();
	f->vfs = lf_vfs_new(f->arena2);
	f->assets = lf_assets_new(f->vfs, f->hooks);
	f->maps = lf_tm_open_fixture();
	blocks_path = g_build_filename(f->arena2, "BLOCKS.BSA", NULL);
	f->blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	f->clock = lf_world_time_new();
	f->world = lf_world_new(f->config, f->hooks, f->assets, f->maps, f->blocks, NULL, f->clock);
	g_assert_nonnull(f->world);

	f->scene = lf_scene_new(f->assets, f->hooks);
	lf_ti_fill_scene(f->scene);
	f->collision = lf_collision_world_new();

	f->actions = lf_action_system_new(f->hooks, f->world);
	lf_action_system_set_scene(f->actions, f->scene);
	lf_action_system_set_collision_world(f->actions, f->collision);
	f->activation = lf_activation_new(f->config, f->hooks, f->world, f->actions);

	f->seen = g_array_new(FALSE, TRUE, sizeof(Seen));
	g_array_set_clear_func(f->seen, seen_clear);
	f->messages = g_ptr_array_new_with_free_func(g_free);
	f->vote = LF_HOOK_DECISION_NO_OPINION;

	points[0] = LF_HOOK_ACTIVATE;
	points[1] = LF_HOOK_ACTION_TRIGGERED;
	points[2] = LF_HOOK_DOOR_OPENED;
	points[3] = LF_HOOK_ENTER_BUILDING;
	for (i = 0; i < G_N_ELEMENTS(points); i++)
		lf_hook_bus_connect(f->hooks, points[i], on_hook, f, NULL, LF_HOOK_PRIORITY_DEFAULT);
	g_signal_connect(f->actions, "message", G_CALLBACK(on_message), f);
	g_signal_connect(f->activation, "message", G_CALLBACK(on_message), f);
	g_signal_connect(f->actions, "teleport-player", G_CALLBACK(on_teleport), f);
	g_signal_connect(f->activation, "teleport-player", G_CALLBACK(on_teleport), f);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->activation);
	g_clear_object(&f->actions);
	g_clear_object(&f->collision);
	g_clear_object(&f->scene);
	g_clear_object(&f->world);
	g_clear_object(&f->clock);
	g_clear_object(&f->blocks);
	g_clear_object(&f->maps);
	g_clear_object(&f->assets);
	g_clear_object(&f->vfs);
	g_clear_object(&f->hooks);
	g_clear_object(&f->config);
	g_clear_pointer(&f->seen, g_array_unref);
	g_clear_pointer(&f->messages, g_ptr_array_unref);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
}

/* ---------------------------------------------------------------- */
/* helpers                                                          */
/* ---------------------------------------------------------------- */

static LfSceneObject *
obj(
	Fixture    *f,
	LfTiObject  which
){
	LfSceneObject *object;

	object = lf_ti_object(f->scene, which);
	g_assert_nonnull(object);
	return object;
}

/* emissions of @point so far */
static guint
count_seen(
	Fixture     *f,
	LfHookPoint  point
){
	guint i;
	guint n;

	n = 0;
	for (i = 0; i < f->seen->len; i++)
		if (g_array_index(f->seen, Seen, i).point == point)
			n++;
	return n;
}

/* the @nth emission of @point */
static const Seen *
nth_seen(
	Fixture     *f,
	LfHookPoint  point,
	guint        nth
){
	guint i;

	for (i = 0; i < f->seen->len; i++) {
		if (g_array_index(f->seen, Seen, i).point != point)
			continue;
		if (nth == 0)
			return &g_array_index(f->seen, Seen, i);
		nth--;
	}
	g_assert_not_reached();
	return NULL;
}

/* runs the system in 1/60 s ticks for @seconds */
static void
run_for(
	Fixture *f,
	gfloat   seconds
){
	gint ticks;
	gint i;

	ticks = (gint)(seconds * 60.0f + 0.5f);
	for (i = 0; i < ticks; i++)
		lf_action_system_update(f->actions, 1.0f / 60.0f);
}

static void
position(
	LfSceneObject *object,
	gfloat        *out
){
	lf_scene_object_get_position(object, out);
}

/* engine forward (+Z column) of an object's transform */
static void
forward(
	LfSceneObject *object,
	gfloat        *out
){
	LfTransform m;

	lf_scene_object_get_transform(object, &m);
	out[0] = m.m[8];
	out[1] = m.m[9];
	out[2] = m.m[10];
}

static gboolean
activate_ray(
	Fixture            *f,
	gfloat              ex,
	gfloat              ey,
	gfloat              ez,
	gfloat              dx,
	gfloat              dy,
	gfloat              dz,
	LfActivationResult *result,
	GError            **error
){
	gfloat eye[3];
	gfloat dir[3];

	eye[0] = ex;
	eye[1] = ey;
	eye[2] = ez;
	dir[0] = dx;
	dir[1] = dy;
	dir[2] = dz;
	return lf_activation_activate(f->activation, eye, dir, result, error);
}

/* ---------------------------------------------------------------- */
/* action system                                                    */
/* ---------------------------------------------------------------- */

/* classic trigger flags against trigger types (DFU Receive switch) */
static void
test_trigger_flags(
	Fixture       *f,
	gconstpointer  data
){
	LfSceneObject *lever;
	LfSceneObject *platform;
	LfSceneObject *exit_door;

	(void)data;
	lever = obj(f, LF_TI_LEVER);
	platform = obj(f, LF_TI_PLATFORM);
	exit_door = obj(f, LF_TI_EXIT_DOOR);

	g_assert_true(lf_action_system_accepts(f->actions, lever, LF_ACTION_TRIGGER_DIRECT));
	g_assert_true(lf_action_system_accepts(f->actions, lever, LF_ACTION_TRIGGER_ACTION_OBJECT));
	g_assert_false(lf_action_system_accepts(f->actions, lever, LF_ACTION_TRIGGER_WALK_ON));
	g_assert_false(lf_action_system_accepts(f->actions, lever, LF_ACTION_TRIGGER_DOOR));
	/* flag none: only other actions */
	g_assert_false(lf_action_system_accepts(f->actions, platform, LF_ACTION_TRIGGER_DIRECT));
	g_assert_true(lf_action_system_accepts(f->actions, platform, LF_ACTION_TRIGGER_ACTION_OBJECT));
	/* no record */
	g_assert_false(lf_action_system_accepts(f->actions, exit_door, LF_ACTION_TRIGGER_ACTION_OBJECT));

	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_ACTION_TRIGGER, LF_ACTION_TRIGGER_WALK_INTO), ==,
	                "walk-into");
}

/* the lever chain: four links, hook order, moves over time, door opens */
static void
test_chain_runs_over_time(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSceneObject *lever;
	LfSceneObject *platform;
	LfSceneObject *bridge;
	LfSceneObject *vault;
	gfloat pos[3];
	gfloat fwd[3];

	(void)data;
	lever = obj(f, LF_TI_LEVER);
	platform = obj(f, LF_TI_PLATFORM);
	bridge = obj(f, LF_TI_BRIDGE);
	vault = obj(f, LF_TI_VAULT_DOOR);

	g_assert_true(lf_action_system_trigger(f->actions, lever, &error));
	g_assert_no_error(error);

	/* every link ran in chain order */
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTION_TRIGGERED), ==, 4);
	g_assert_cmpint(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 0)->load_id, ==,
	                (gint64)lf_ti_load_id(LF_TI_LEVER));
	g_assert_cmpstr(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 0)->action, ==, "activate");
	g_assert_cmpint(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 1)->chain_index, ==, 1);
	g_assert_cmpstr(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 1)->action, ==, "translation");
	g_assert_cmpstr(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 2)->action, ==, "rotation");
	g_assert_cmpint(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 3)->load_id, ==,
	                (gint64)lf_ti_load_id(LF_TI_VAULT_DOOR));
	g_assert_cmpint(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 3)->chain_index, ==, 3);
	g_assert_cmpuint(lf_action_system_get_activation_count(f->actions, platform), ==, 1);

	/* the open-door action unlocked the vault door and set it swinging */
	g_assert_cmpint(lf_action_system_get_door_lock(f->actions, vault), ==, 0);
	g_assert_true(lf_action_system_is_moving(f->actions, platform));
	g_assert_true(lf_action_system_is_moving(f->actions, bridge));
	g_assert_true(lf_action_system_is_moving(f->actions, vault));
	g_assert_false(lf_action_system_is_moving(f->actions, lever));
	g_assert_cmpuint(lf_action_system_get_moving_count(f->actions), ==, 3);

	/* nothing moves before an update */
	position(platform, pos);
	g_assert_cmpfloat_with_epsilon(pos[1], 0.0f, EPS);

	/* half way through the platform's second: half its 1.6 units */
	run_for(f, 0.55f);
	position(platform, pos);
	g_assert_cmpfloat_with_epsilon(pos[1], 0.88f, 0.02f);
	g_assert_cmpfloat_with_epsilon(pos[0], 10.0f, EPS);
	/* the bridge (0.5 s) has finished its quarter turn: +Z now points +X */
	g_assert_false(lf_action_system_is_moving(f->actions, bridge));
	forward(bridge, fwd);
	g_assert_cmpfloat_with_epsilon(fwd[0], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(fwd[2], 0.0f, EPS);
	position(bridge, pos);
	g_assert_cmpfloat_with_epsilon(pos[0], 20.0f, EPS);
	g_assert_cmpuint(count_seen(f, LF_HOOK_DOOR_OPENED), ==, 0);

	/* while the chain moves the lever does nothing */
	g_assert_false(lf_action_system_trigger(f->actions, lever, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTION_TRIGGERED), ==, 4);

	run_for(f, 1.1f);
	position(platform, pos);
	g_assert_cmpfloat_with_epsilon(pos[1], 64.0f * LF_WORLD_SCALE, EPS);
	g_assert_false(lf_action_system_is_moving(f->actions, platform));
	g_assert_true(lf_action_system_is_open(f->actions, vault));
	g_assert_true(lf_scene_object_get_open(vault));
	g_assert_cmpuint(count_seen(f, LF_HOOK_DOOR_OPENED), ==, 1);
	g_assert_true(nth_seen(f, LF_HOOK_DOOR_OPENED, 0)->open);
	g_assert_cmpint(nth_seen(f, LF_HOOK_DOOR_OPENED, 0)->load_id, ==,
	                (gint64)lf_ti_load_id(LF_TI_VAULT_DOOR));
	g_assert_cmpuint(lf_action_system_get_moving_count(f->actions), ==, 0);

	/* again: moves play back to the start, the open door stays open */
	g_assert_true(lf_action_system_trigger(f->actions, lever, &error));
	run_for(f, 1.1f);
	position(platform, pos);
	g_assert_cmpfloat_with_epsilon(pos[1], 0.0f, EPS);
	forward(bridge, fwd);
	g_assert_cmpfloat_with_epsilon(fwd[2], 1.0f, EPS);
	g_assert_true(lf_action_system_is_open(f->actions, vault));
	g_assert_cmpuint(lf_action_system_get_activation_count(f->actions, lever), ==, 2);
}

/* a toggled door swings 90 degrees about its hinge in 1.5 s */
static void
test_door_opens(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSceneObject *door;
	gfloat pos[3];
	gfloat fwd[3];
	gboolean in_collision;

	(void)data;
	door = obj(f, LF_TI_DOOR);
	in_collision = lf_collision_world_add_object(f->collision, door, NULL);

	g_assert_false(lf_action_system_is_open(f->actions, door));
	g_assert_true(lf_action_system_toggle_door(f->actions, door, &error));
	g_assert_no_error(error);
	g_assert_true(lf_action_system_is_moving(f->actions, door));
	if (in_collision)
		g_assert_cmpuint(lf_collision_world_get_object_count(f->collision), ==, 0);

	/* half the swing: 45 degrees about +Y through (-0.5, 0, -3) */
	run_for(f, 0.75f);
	forward(door, fwd);
	g_assert_cmpfloat_with_epsilon(fwd[0], sinf(G_PI / 4.0), 0.02f);
	g_assert_cmpuint(count_seen(f, LF_HOOK_DOOR_OPENED), ==, 0);

	/* fully open: the door's origin swung around the hinge */
	run_for(f, 0.8f);
	g_assert_false(lf_action_system_is_moving(f->actions, door));
	g_assert_true(lf_action_system_is_open(f->actions, door));
	position(door, pos);
	g_assert_cmpfloat_with_epsilon(pos[0], -0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(pos[2], -3.5f, EPS);
	g_assert_cmpuint(count_seen(f, LF_HOOK_DOOR_OPENED), ==, 1);
	g_assert_true(nth_seen(f, LF_HOOK_DOOR_OPENED, 0)->open);

	/* close: back to the start pose, collision restored */
	g_assert_true(lf_action_system_toggle_door(f->actions, door, &error));
	g_assert_false(lf_action_system_is_open(f->actions, door));
	run_for(f, 1.6f);
	position(door, pos);
	g_assert_cmpfloat_with_epsilon(pos[0], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(pos[2], -3.0f, EPS);
	g_assert_cmpuint(count_seen(f, LF_HOOK_DOOR_OPENED), ==, 2);
	g_assert_false(nth_seen(f, LF_HOOK_DOOR_OPENED, 1)->open);
	if (in_collision)
		g_assert_cmpuint(lf_collision_world_get_object_count(f->collision), ==, 1);
	else
		g_test_message("collision world is a stub; detach/attach not observable");
}

/* locked doors refuse, post a message; bashing and unlocking */
static void
test_locked_door(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSceneObject *door;

	(void)data;
	door = obj(f, LF_TI_LOCKED_DOOR);

	g_assert_false(lf_action_system_toggle_door(f->actions, door, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "locked"));
	g_clear_error(&error);
	g_assert_cmpuint(f->messages->len, ==, 1);
	g_assert_false(lf_action_system_is_moving(f->actions, door));

	/* bash: chance 20 - 7 = 13 */
	g_assert_false(lf_action_system_bash_door(f->actions, door, 14, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_action_system_get_door_lock(f->actions, door), ==, 7);
	g_assert_true(lf_action_system_bash_door(f->actions, door, 13, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_action_system_get_door_lock(f->actions, door), ==, 0);
	run_for(f, 1.6f);
	g_assert_true(lf_action_system_is_open(f->actions, door));

	/* bashing an open door closes it */
	g_assert_true(lf_action_system_bash_door(f->actions, door, 100, &error));
	run_for(f, 1.6f);
	g_assert_false(lf_action_system_is_open(f->actions, door));

	/* magically held: never */
	lf_action_system_set_door_lock(f->actions, door, LF_ACTION_DOOR_MAGIC_LOCK);
	g_assert_false(lf_action_system_bash_door(f->actions, door, 1, &error));
	g_assert_no_error(error);
	g_assert_false(lf_action_system_toggle_door(f->actions, door, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_cmpuint(f->messages->len, ==, 2);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(f->messages, 0), !=,
	                (const gchar *)g_ptr_array_index(f->messages, 1));

	/* unlocking lets the player open it */
	lf_action_system_set_door_lock(f->actions, door, 0);
	g_assert_true(lf_action_system_toggle_door(f->actions, door, &error));
	g_assert_no_error(error);

	/* a static door is no action door */
	g_assert_false(lf_action_system_toggle_door(f->actions, obj(f, LF_TI_EXIT_DOOR), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
}

/* close-door relocks to the built lock, lock-door locks, unlock-door */
static void
test_door_actions(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSceneObject *vault;
	LfSceneObjectAction action;

	(void)data;
	vault = obj(f, LF_TI_VAULT_DOOR);

	g_assert_true(lf_action_system_trigger(f->actions, vault, &error));
	run_for(f, 1.6f);
	g_assert_true(lf_action_system_is_open(f->actions, vault));
	g_assert_cmpint(lf_action_system_get_door_lock(f->actions, vault), ==, 0);

	action = *lf_scene_object_get_action(vault);
	action.kind = LF_ACTION_KIND_CLOSE_DOOR;
	lf_scene_object_set_action(vault, &action);
	g_assert_true(lf_action_system_trigger(f->actions, vault, &error));
	run_for(f, 1.6f);
	g_assert_false(lf_action_system_is_open(f->actions, vault));
	g_assert_cmpint(lf_action_system_get_door_lock(f->actions, vault), ==, 5);

	action.kind = LF_ACTION_KIND_UNLOCK_DOOR;
	lf_scene_object_set_action(vault, &action);
	g_assert_true(lf_action_system_trigger(f->actions, vault, &error));
	g_assert_cmpint(lf_action_system_get_door_lock(f->actions, vault), ==, 0);

	action.kind = LF_ACTION_KIND_LOCK_DOOR;
	lf_scene_object_set_action(vault, &action);
	g_assert_true(lf_action_system_trigger(f->actions, vault, &error));
	g_assert_cmpint(lf_action_system_get_door_lock(f->actions, vault), ==,
	                LF_ACTION_DOOR_ACTION_LOCK);
	g_assert_no_error(error);
}

/* a door's own action hears the player's toggle through the door trigger */
static void
test_door_trigger(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSceneObject *door;
	LfSceneObjectAction action;

	(void)data;
	door = obj(f, LF_TI_DOOR);
	memset(&action, 0, sizeof(action));
	action.kind = LF_ACTION_KIND_DOOR_TEXT;
	action.trigger_flags = LF_ACTION_TRIGGER_FLAG_DOOR;
	action.sound_index = 3;
	lf_scene_object_set_action(door, &action);

	g_assert_true(lf_action_system_toggle_door(f->actions, door, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTION_TRIGGERED), ==, 1);
	g_assert_cmpstr(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 0)->action, ==, "door-text");
	/* a trigger the flags reject is silently ignored */
	g_assert_false(lf_action_system_receive(f->actions, door, LF_ACTION_TRIGGER_DIRECT, &error));
	g_assert_no_error(error);
}

/* teleport sends the player to the next object, facing its forward */
static void
test_teleport(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_true(lf_action_system_receive(f->actions, obj(f, LF_TI_TELEPORTER),
	                                       LF_ACTION_TRIGGER_DIRECT, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(f->teleports, ==, 1);
	g_assert_cmpfloat_with_epsilon(f->teleport[0], 60.0, EPS);
	g_assert_cmpfloat_with_epsilon(f->teleport[1], 2.0, EPS);
	g_assert_cmpfloat_with_epsilon(f->teleport[2], 5.0, EPS);
	g_assert_cmpfloat_with_epsilon(f->teleport[3], 90.0, EPS);
}

/* text input stops the chain; cycles terminate */
static void
test_chain_limits(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSceneObject *platform;
	LfSceneObject *bridge;
	LfSceneObjectAction action;

	(void)data;
	g_assert_true(lf_action_system_receive(f->actions, obj(f, LF_TI_RIDDLE),
	                                       LF_ACTION_TRIGGER_DIRECT, &error));
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTION_TRIGGERED), ==, 1);
	g_assert_cmpstr(nth_seen(f, LF_HOOK_ACTION_TRIGGERED, 0)->action, ==,
	                "show-text-with-input");

	/* platform <-> bridge loop: each runs once */
	platform = obj(f, LF_TI_PLATFORM);
	bridge = obj(f, LF_TI_BRIDGE);
	action = *lf_scene_object_get_action(bridge);
	action.next_load_id = lf_ti_load_id(LF_TI_PLATFORM);
	lf_scene_object_set_action(bridge, &action);
	g_array_set_size(f->seen, 0);
	g_assert_true(lf_action_system_trigger(f->actions, platform, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTION_TRIGGERED), ==, 2);

	/* neither an action nor a door */
	g_assert_false(lf_action_system_trigger(f->actions, obj(f, LF_TI_EXIT_DOOR), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_false(lf_action_system_receive(f->actions, obj(f, LF_TI_EXIT_DOOR),
	                                        LF_ACTION_TRIGGER_DIRECT, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
}

/* reset and the world's space-changed take a new scene */
static void
test_follow_world(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSceneObject *door;

	(void)data;
	door = obj(f, LF_TI_DOOR);
	g_assert_true(lf_action_system_get_scene(f->actions) == f->scene);
	g_assert_true(lf_action_system_toggle_door(f->actions, door, &error));
	g_assert_true(lf_action_system_is_moving(f->actions, door));

	lf_action_system_reset(f->actions);
	g_assert_false(lf_action_system_is_moving(f->actions, door));
	g_assert_cmpuint(lf_action_system_get_moving_count(f->actions), ==, 0);

	/* the world announces a new space: its scene (none yet) and collision */
	g_signal_emit_by_name(f->world, "space-changed", LF_SPACE_DUNGEON, LF_SPACE_NONE);
	g_assert_true(lf_action_system_get_scene(f->actions) == lf_world_get_scene(f->world));
	g_assert_true(lf_action_system_get_collision_world(f->actions) ==
	              lf_world_get_collision(f->world));
	g_assert_null(lf_action_system_find_object(f->actions, lf_ti_load_id(LF_TI_DOOR)));

	/* update with nothing moving, and junk deltas, is harmless */
	lf_action_system_update(f->actions, NAN);
	lf_action_system_update(f->actions, -1.0f);
}

/* ---------------------------------------------------------------- */
/* activation                                                       */
/* ---------------------------------------------------------------- */

/* the eye's ray hits the lever: hook first, then the chain */
static void
test_activate_ray_hits(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;

	(void)data;
	g_assert_cmpint(lf_activation_get_mode(f->activation), ==, LF_ACTIVATION_MODE_GRAB);
	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 0.0f, 0.0f, 2.0f, &result, &error));
	g_assert_no_error(error);
	g_assert_true(result.hit);
	g_assert_cmpfloat_with_epsilon(result.distance, 1.95f, EPS);
	g_assert_cmpfloat_with_epsilon(result.position[2], 1.95f, EPS);
	g_assert_cmpuint(result.object_load_id, ==, lf_ti_load_id(LF_TI_LEVER));
	g_assert_cmpint(result.object_kind, ==, LF_SCENE_OBJECT_KIND_ACTION);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED);

	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTIVATE), ==, 1);
	g_assert_cmpuint(f->seen->len, >, 1);
	g_assert_cmpint(g_array_index(f->seen, Seen, 0).point, ==, LF_HOOK_ACTIVATE);
	g_assert_cmpstr(nth_seen(f, LF_HOOK_ACTIVATE, 0)->mode, ==, "grab");
	g_assert_true(nth_seen(f, LF_HOOK_ACTIVATE, 0)->hit);
	g_assert_cmpint(nth_seen(f, LF_HOOK_ACTIVATE, 0)->load_id, ==,
	                (gint64)lf_ti_load_id(LF_TI_LEVER));
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTION_TRIGGERED), ==, 4);
	g_assert_true(lf_action_system_is_moving(f->actions, obj(f, LF_TI_PLATFORM)));

	/* a miss still runs the hook */
	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 0.0f, 1.0f, 0.0f, &result, &error));
	g_assert_false(result.hit);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTIVATE), ==, 2);
	g_assert_false(nth_seen(f, LF_HOOK_ACTIVATE, 1)->hit);

	/* degenerate input */
	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 0.0f, 0.0f, 0.0f, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);
	g_assert_true(activate_ray(f, NAN, 1.7f, 0.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_false(result.hit);
	g_assert_no_error(error);
}

/* doors through the ray: toggle, locked, out of reach; an eye inside a box */
static void
test_activate_doors(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;

	(void)data;
	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 0.0f, 0.0f, -1.0f, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_DOOR_TOGGLED);
	g_assert_cmpfloat_with_epsilon(result.distance, 2.95f, EPS);
	g_assert_true(lf_action_system_is_moving(f->actions, obj(f, LF_TI_DOOR)));

	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 1.0f, 0.0f, 0.0f, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_DOOR_LOCKED);
	g_assert_cmpuint(result.object_load_id, ==, lf_ti_load_id(LF_TI_LOCKED_DOOR));
	g_assert_cmpuint(f->messages->len, ==, 1);

	/* 128 Daggerfall units = 3.2: from x = -0.5 the locked door is 3.45 away */
	g_assert_true(activate_ray(f, -0.5f, 1.7f, 0.0f, 1.0f, 0.0f, 0.0f, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_OUT_OF_REACH);
	g_assert_cmpuint(f->messages->len, ==, 2);

	/* from inside the locked door's box the ray passes through it */
	g_assert_true(activate_ray(f, 3.0f, 1.0f, 0.3f, 1.0f, 0.0f, 0.0f, &result, &error));
	g_assert_false(result.hit);
}

/* a consuming activate handler replaces the default */
static void
test_activate_consumed(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;

	(void)data;
	f->consume = TRUE;
	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 0.0f, 0.0f, -1.0f, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(result.object_load_id, ==, lf_ti_load_id(LF_TI_DOOR));
	g_assert_false(lf_action_system_is_moving(f->actions, obj(f, LF_TI_DOOR)));
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTION_TRIGGERED), ==, 0);
}

/* info mode describes, at any distance, and never acts */
static void
test_activate_info(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;

	(void)data;
	lf_activation_set_mode(f->activation, LF_ACTIVATION_MODE_INFO);
	g_assert_cmpint(lf_activation_get_mode(f->activation), ==, LF_ACTIVATION_MODE_INFO);
	g_assert_true(activate_ray(f, -20.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(result.object_load_id, ==, lf_ti_load_id(LF_TI_EXIT_DOOR));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_INFO);
	g_assert_cmpstr(nth_seen(f, LF_HOOK_ACTIVATE, 0)->mode, ==, "info");

	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 1.0f, 0.0f, 0.0f, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_INFO);
	g_assert_cmpuint(f->messages->len, ==, 2);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(f->messages, 1), ==, "A locked door.");
	g_assert_false(lf_action_system_is_moving(f->actions, obj(f, LF_TI_LOCKED_DOOR)));
}

/* building doors ask enter-building; deny stops, allow reaches the world */
static void
test_activate_building_door(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;
	LfSceneObject *shop;

	(void)data;
	shop = obj(f, LF_TI_SHOP_DOOR);

	f->vote = LF_HOOK_DECISION_DENY;
	g_assert_true(lf_activation_activate_object(f->activation, shop, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_BUILDING_DENIED);
	g_assert_cmpint(result.object_kind, ==, LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	g_assert_cmpuint(count_seen(f, LF_HOOK_ENTER_BUILDING), ==, 1);
	g_assert_cmpint(nth_seen(f, LF_HOOK_ENTER_BUILDING, 0)->block_x, ==, 1);
	g_assert_cmpint(nth_seen(f, LF_HOOK_ENTER_BUILDING, 0)->record, ==, 3);
	/* no location yet: the type is unknown */
	g_assert_cmpint(nth_seen(f, LF_HOOK_ENTER_BUILDING, 0)->building_type, ==, -1);
	/* the activate hook carried the building key */
	g_assert_cmpint(nth_seen(f, LF_HOOK_ACTIVATE, 0)->block_x, ==, 1);

	/* allowed, but the world has no location in LF_SPACE_NONE */
	f->vote = LF_HOOK_DECISION_ALLOW;
	g_assert_false(lf_activation_activate_object(f->activation, shop, &result, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);
	g_clear_error(&error);

	/* the exit door outside, without a location: nothing to enter */
	g_assert_true(lf_activation_activate_object(f->activation, obj(f, LF_TI_EXIT_DOOR),
	                                            &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);
}

/* a wall hit just behind a static door's box is the door */
static void
test_activate_wall_behind_door(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;

	(void)data;
	lf_activation_set_mode(f->activation, LF_ACTIVATION_MODE_INFO);
	lf_activation_set_raycast_func(f->activation, fake_raycast, f, NULL);
	/* a wall at z = 40.15, 0.05 behind the shop door's box; the ray
	 * starts inside the box so only the wall is hit */
	f->fake_hit = TRUE;
	f->fake.distance = 0.15f;
	f->fake.tag = LF_COLLISION_TAG_STATIC;
	g_assert_true(activate_ray(f, 0.0f, 1.0f, 40.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(result.object_load_id, ==, lf_ti_load_id(LF_TI_SHOP_DOOR));

	/* far behind the box it is just a wall */
	f->fake.distance = 2.0f;
	g_assert_true(activate_ray(f, 0.0f, 1.0f, 40.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_true(result.hit);
	g_assert_cmpuint(result.object_load_id, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);

	/* a collision hit naming an object resolves to it, nearer than boxes */
	lf_activation_set_mode(f->activation, LF_ACTIVATION_MODE_GRAB);
	f->fake.distance = 1.0f;
	f->fake.object_load_id = lf_ti_load_id(LF_TI_DOOR);
	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_cmpuint(result.object_load_id, ==, lf_ti_load_id(LF_TI_DOOR));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_DOOR_TOGGLED);

	/* static geometry in front of the lever hides it */
	f->fake.object_load_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	f->fake.distance = 1.0f;
	g_assert_true(activate_ray(f, 0.0f, 1.7f, 0.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_cmpuint(result.object_load_id, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);
	g_assert_cmpfloat_with_epsilon(result.distance, 1.0f, EPS);

	lf_activation_set_raycast_func(f->activation, NULL, NULL, NULL);
}

/* ladders: up when below the top marker, down when above the bottom one */
static void
test_activate_ladder(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;

	(void)data;
	lf_activation_set_raycast_func(f->activation, fake_raycast, f, NULL);
	f->fake_hit = TRUE;
	f->fake.distance = 1.0f;
	f->fake.tag = LF_COLLISION_TAG_LADDER;

	/* standing on the floor near the ladder */
	g_assert_true(activate_ray(f, 0.0f, 1.71f, 9.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_LADDER);
	g_assert_cmpuint(f->teleports, ==, 1);
	g_assert_cmpfloat_with_epsilon(f->teleport[1], 3.0, EPS);
	g_assert_cmpfloat_with_epsilon(f->teleport[2], 10.0, EPS);
	g_assert_cmpfloat_with_epsilon(f->teleport[3], 0.0, EPS);

	/* standing at the top */
	g_assert_true(activate_ray(f, 0.0f, 4.71f, 9.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_LADDER);
	g_assert_cmpuint(f->teleports, ==, 2);
	g_assert_cmpfloat_with_epsilon(f->teleport[1], 0.0, EPS);

	/* out of reach */
	f->fake.distance = 3.5f;
	g_assert_true(activate_ray(f, 0.0f, 1.71f, 9.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_OUT_OF_REACH);
	g_assert_cmpuint(f->teleports, ==, 2);

	/* info mode names it */
	lf_activation_set_mode(f->activation, LF_ACTIVATION_MODE_INFO);
	g_assert_true(activate_ray(f, 0.0f, 1.71f, 9.0f, 0.0f, 0.0f, 1.0f, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_INFO);
}

/* scripts activate by object: action objects obey their trigger flags */
static void
test_activate_object(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;

	(void)data;
	/* the platform only moves from its chain */
	g_assert_true(lf_activation_activate_object(f->activation, obj(f, LF_TI_PLATFORM),
	                                            &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);
	g_assert_cmpfloat_with_epsilon(result.distance, 0.0f, EPS);
	g_assert_cmpuint(count_seen(f, LF_HOOK_ACTION_TRIGGERED), ==, 0);

	g_assert_true(lf_activation_activate_object(f->activation, obj(f, LF_TI_LEVER),
	                                            &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED);

	g_assert_true(lf_activation_activate_object(f->activation, obj(f, LF_TI_TELEPORTER),
	                                            &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED);
	g_assert_cmpuint(f->teleports, ==, 1);
	g_assert_no_error(error);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/interact/actions/trigger-flags", test_trigger_flags);
	ADD("/interact/actions/chain-runs-over-time", test_chain_runs_over_time);
	ADD("/interact/actions/door-opens", test_door_opens);
	ADD("/interact/actions/locked-door", test_locked_door);
	ADD("/interact/actions/door-actions", test_door_actions);
	ADD("/interact/actions/door-trigger", test_door_trigger);
	ADD("/interact/actions/teleport", test_teleport);
	ADD("/interact/actions/chain-limits", test_chain_limits);
	ADD("/interact/actions/follow-world", test_follow_world);
	ADD("/interact/activation/ray-hits", test_activate_ray_hits);
	ADD("/interact/activation/doors", test_activate_doors);
	ADD("/interact/activation/consumed", test_activate_consumed);
	ADD("/interact/activation/info", test_activate_info);
	ADD("/interact/activation/building-door", test_activate_building_door);
	ADD("/interact/activation/wall-behind-door", test_activate_wall_behind_door);
	ADD("/interact/activation/ladder", test_activate_ladder);
	ADD("/interact/activation/object", test_activate_object);

#undef ADD

	return g_test_run();
}
