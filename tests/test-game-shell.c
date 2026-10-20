/*
 * test-game-shell.c - input actions, the camera rig and features
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Everything here runs without a window: input goes through a fake
 * reader, the rig is pure math, and features are activated against an
 * LfGame built on a synthetic ARENA2 scene (lf_game_run() is never
 * called, so no graphics context is needed).
 */

#include "librefall.h"

#include <math.h>
#include <raylib.h>

#include "fixtures/lf-test-data.h"
#include "game/lf-game-private.h"

#define EPS (1e-4f)

/* --- fake input reader --- */

typedef struct {
	GHashTable *held;   /* (device << 16 | code) -> present */
} FakeKeys;

static gboolean
fake_reader(
	LfInputDevice  device,
	gint           code,
	gpointer       user_data
){
	FakeKeys *keys;

	keys = (FakeKeys *)user_data;
	return g_hash_table_contains(keys->held,
	                             GINT_TO_POINTER(((gint)device << 16) | code));
}

static void
fake_set(
	FakeKeys      *keys,
	LfInputDevice  device,
	gint           code,
	gboolean       down
){
	gpointer key;

	key = GINT_TO_POINTER(((gint)device << 16) | code);
	if (down)
		g_hash_table_add(keys->held, key);
	else
		g_hash_table_remove(keys->held, key);
}

static LfInput *
make_input(
	LfConfig  *config,
	LfHookBus *hooks,
	FakeKeys  *keys
){
	LfInput *input;

	keys->held = g_hash_table_new(g_direct_hash, g_direct_equal);
	input = lf_input_new(config, hooks);
	lf_input_set_reader(input, fake_reader, keys, NULL);
	return input;
}

/* --- input --- */

static void
test_input_parse_key(void)
{
	LfInputDevice device;
	gint code;

	g_assert_true(lf_input_parse_key("W", &device, &code));
	g_assert_cmpint(device, ==, LF_INPUT_DEVICE_KEY);
	g_assert_cmpint(code, ==, KEY_W);

	/* names are case-insensitive */
	g_assert_true(lf_input_parse_key("leftshift", &device, &code));
	g_assert_cmpint(code, ==, KEY_LEFT_SHIFT);
	g_assert_true(lf_input_parse_key("F5", &device, &code));
	g_assert_cmpint(code, ==, KEY_F5);
	g_assert_true(lf_input_parse_key("Space", &device, &code));
	g_assert_cmpint(code, ==, KEY_SPACE);

	g_assert_true(lf_input_parse_key("MouseLeft", &device, &code));
	g_assert_cmpint(device, ==, LF_INPUT_DEVICE_MOUSE);
	g_assert_cmpint(code, ==, MOUSE_BUTTON_LEFT);

	g_assert_false(lf_input_parse_key("NotAKey", &device, &code));
	g_assert_false(lf_input_parse_key("", &device, &code));
}

static void
test_input_default_bindings(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfInput) input = NULL;

	config = lf_config_new();
	input = lf_input_new(config, NULL);

	g_assert_cmpuint(lf_input_get_binding_count(input, "move-forward"), ==, 2);
	g_assert_cmpuint(lf_input_get_binding_count(input, "toggle-camera"), ==, 1);
	g_assert_cmpuint(lf_input_get_binding_count(input, "no-such-action"), ==, 0);
}

static void
test_input_unknown_key_skipped(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfInput) input = NULL;
	const gchar *keys[] = { "Q", "Bogus", NULL };

	config = lf_config_new();
	lf_config_set_binding(config, "wave", keys);

	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*Bogus*");
	input = lf_input_new(config, NULL);
	g_test_assert_expected_messages();

	g_assert_cmpuint(lf_input_get_binding_count(input, "wave"), ==, 1);
}

static void
test_input_press_and_hold(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfInput) input = NULL;
	FakeKeys keys;

	config = lf_config_new();
	input = make_input(config, NULL, &keys);

	/* nothing held */
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "move-forward"));
	g_assert_false(lf_input_was_pressed(input, "move-forward"));

	/* the second binding ("Up") counts too; the press lasts one frame */
	fake_set(&keys, LF_INPUT_DEVICE_KEY, KEY_UP, TRUE);
	lf_input_poll(input);
	g_assert_true(lf_input_is_down(input, "move-forward"));
	g_assert_true(lf_input_was_pressed(input, "move-forward"));

	lf_input_poll(input);
	g_assert_true(lf_input_is_down(input, "move-forward"));
	g_assert_false(lf_input_was_pressed(input, "move-forward"));

	fake_set(&keys, LF_INPUT_DEVICE_KEY, KEY_UP, FALSE);
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "move-forward"));

	g_hash_table_unref(keys.held);
}

/*
 * a rebind reaches a live input map through LfConfig::binding-changed
 * (as LfGame wires it): the new key works, the old one stops, a new
 * action appears, and an unbound action matches nothing
 */
static void
on_rebind(
	LfConfig    *config,
	const gchar *action,
	gpointer     user_data
){
	(void)action;
	lf_input_reload_bindings(LF_INPUT(user_data), config);
}

static void
test_input_reload_bindings(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfInput) input = NULL;
	FakeKeys keys;
	const gchar *forward[] = { "I", NULL };
	const gchar *wave[] = { "Q", NULL };

	config = lf_config_new();
	input = make_input(config, NULL, &keys);
	g_signal_connect_object(config, "binding-changed", G_CALLBACK(on_rebind), input, 0);

	lf_config_set_binding(config, "move-forward", forward);
	g_assert_cmpuint(lf_input_get_binding_count(input, "move-forward"), ==, 1);
	fake_set(&keys, LF_INPUT_DEVICE_KEY, KEY_W, TRUE);
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "move-forward"));
	fake_set(&keys, LF_INPUT_DEVICE_KEY, KEY_I, TRUE);
	lf_input_poll(input);
	g_assert_true(lf_input_is_down(input, "move-forward"));

	/* a held action keeps its state across a reload: no second press */
	lf_config_set_binding(config, "wave", wave);
	lf_input_poll(input);
	g_assert_true(lf_input_is_down(input, "move-forward"));
	g_assert_false(lf_input_was_pressed(input, "move-forward"));
	g_assert_cmpuint(lf_input_get_binding_count(input, "wave"), ==, 1);

	lf_config_set_binding(config, "wave", NULL);
	g_assert_cmpuint(lf_input_get_binding_count(input, "wave"), ==, 0);

	g_hash_table_unref(keys.held);
}

typedef struct {
	guint     events;
	gboolean  consume;
	gchar    *last_action;
	gboolean  last_pressed;
} ActionLog;

static gboolean
on_input_action(
	LfHookEvent *event,
	gpointer     user_data
){
	ActionLog *log;

	log = (ActionLog *)user_data;
	log->events++;
	g_free(log->last_action);
	log->last_action = g_strdup(lf_hook_event_get_string(event, "action"));
	log->last_pressed = lf_hook_event_get_boolean(event, "pressed", FALSE);
	return log->consume;
}

static void
test_input_hook_and_consume(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfInput) input = NULL;
	FakeKeys keys;
	ActionLog log = { 0, FALSE, NULL, FALSE };

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	input = make_input(config, hooks, &keys);
	lf_hook_bus_connect(hooks, LF_HOOK_INPUT_ACTION, on_input_action, &log, NULL, 0);

	/* a change emits one event; an unchanged frame emits none */
	fake_set(&keys, LF_INPUT_DEVICE_KEY, KEY_F5, TRUE);
	lf_input_poll(input);
	lf_input_poll(input);
	g_assert_cmpuint(log.events, ==, 1);
	g_assert_cmpstr(log.last_action, ==, "toggle-camera");
	g_assert_true(log.last_pressed);
	g_assert_true(lf_input_is_down(input, "toggle-camera"));

	fake_set(&keys, LF_INPUT_DEVICE_KEY, KEY_F5, FALSE);
	lf_input_poll(input);
	g_assert_cmpuint(log.events, ==, 2);
	g_assert_false(log.last_pressed);

	/* a consumed press is invisible to the game, the hold is not */
	log.consume = TRUE;
	fake_set(&keys, LF_INPUT_DEVICE_KEY, KEY_F5, TRUE);
	lf_input_poll(input);
	g_assert_cmpuint(log.events, ==, 3);
	g_assert_false(lf_input_was_pressed(input, "toggle-camera"));
	g_assert_true(lf_input_is_down(input, "toggle-camera"));

	g_free(log.last_action);
	g_hash_table_unref(keys.held);
}

/* --- camera rig --- */

static void
assert_vec3(
	const gfloat *got,
	gfloat        x,
	gfloat        y,
	gfloat        z
){
	g_assert_cmpfloat_with_epsilon(got[0], x, EPS);
	g_assert_cmpfloat_with_epsilon(got[1], y, EPS);
	g_assert_cmpfloat_with_epsilon(got[2], z, EPS);
}

static LfCameraRig *
make_rig(
	LfCameraMode  mode,
	LfHookBus    *hooks
){
	g_autoptr(LfConfig) config = NULL;

	config = lf_config_new();
	lf_config_set_camera_mode(config, mode);
	g_object_set(config,
	             "camera-distance", 4.0,
	             "camera-shoulder-offset", 0.5,
	             NULL);
	return lf_camera_rig_new(config, hooks);
}

static void
test_rig_first_person_eye(void)
{
	g_autoptr(LfCameraRig) rig = NULL;
	const gfloat start[3] = { 1.0f, 2.0f, 3.0f };
	gfloat eye[3];
	gfloat target[3];

	rig = make_rig(LF_CAMERA_MODE_FIRST_PERSON, NULL);
	lf_camera_rig_set_player_position(rig, start);
	lf_camera_rig_set_look(rig, 0.0f, 0.0f);

	lf_camera_rig_get_eye(rig, eye);
	assert_vec3(eye, 1.0f, 2.0f + LF_CAMERA_RIG_EYE_HEIGHT, 3.0f);

	/* yaw 0 looks down +Z */
	lf_camera_rig_get_target(rig, target);
	assert_vec3(target, 1.0f, 2.0f + LF_CAMERA_RIG_EYE_HEIGHT, 4.0f);
}

static void
test_rig_look_wraps_and_clamps(void)
{
	g_autoptr(LfCameraRig) rig = NULL;
	gfloat yaw;
	gfloat pitch;

	rig = make_rig(LF_CAMERA_MODE_FIRST_PERSON, NULL);
	lf_camera_rig_set_look(rig, -90.0f, 120.0f);
	lf_camera_rig_get_look(rig, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 270.0f, EPS);
	g_assert_cmpfloat_with_epsilon(pitch, 89.0f, EPS);

	lf_camera_rig_set_look(rig, 725.0f, -200.0f);
	lf_camera_rig_get_look(rig, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 5.0f, EPS);
	g_assert_cmpfloat_with_epsilon(pitch, -89.0f, EPS);
}

static void
test_rig_walk(void)
{
	g_autoptr(LfCameraRig) rig = NULL;
	const gfloat start[3] = { 0.0f, 0.0f, 0.0f };
	LfRigInput move = { 1.0f, 0.0f, 0.0f, FALSE, FALSE };
	gfloat p[3];

	rig = make_rig(LF_CAMERA_MODE_FIRST_PERSON, NULL);
	lf_camera_rig_set_player_position(rig, start);

	/* walking ignores pitch: looking up still walks along the ground */
	lf_camera_rig_set_look(rig, 0.0f, 45.0f);
	lf_camera_rig_update(rig, &move, 1.0f);
	lf_camera_rig_get_player_position(rig, p);
	assert_vec3(p, 0.0f, 0.0f, LF_CAMERA_RIG_WALK_SPEED);

	/* yaw 90 faces +X; running doubles speed; strafing right goes +Z */
	lf_camera_rig_set_player_position(rig, start);
	lf_camera_rig_set_look(rig, 90.0f, 0.0f);
	move.run = TRUE;
	lf_camera_rig_update(rig, &move, 0.5f);
	lf_camera_rig_get_player_position(rig, p);
	assert_vec3(p, LF_CAMERA_RIG_WALK_SPEED, 0.0f, 0.0f);

	lf_camera_rig_set_player_position(rig, start);
	move.forward = 0.0f;
	move.right = 1.0f;
	move.run = FALSE;
	lf_camera_rig_update(rig, &move, 1.0f);
	lf_camera_rig_get_player_position(rig, p);
	assert_vec3(p, 0.0f, 0.0f, LF_CAMERA_RIG_WALK_SPEED);
}

static gboolean
flat_ground(
	gfloat    x,
	gfloat    z,
	gfloat   *height,
	gpointer  user_data
){
	(void)x;
	(void)z;
	*height = *(gfloat *)user_data;
	return TRUE;
}

static void
test_rig_ground_and_jump(void)
{
	g_autoptr(LfCameraRig) rig = NULL;
	const gfloat start[3] = { 0.0f, 10.0f, 0.0f };
	LfRigInput idle = { 0.0f, 0.0f, 0.0f, FALSE, FALSE };
	LfRigInput jump = { 0.0f, 0.0f, 0.0f, FALSE, TRUE };
	gfloat ground = 2.0f;
	gfloat p[3];
	gfloat peak;
	guint i;

	rig = make_rig(LF_CAMERA_MODE_FIRST_PERSON, NULL);
	lf_camera_rig_set_player_position(rig, start);
	lf_camera_rig_set_ground_func(rig, flat_ground, &ground, NULL);

	/* standing snaps to the ground */
	lf_camera_rig_update(rig, &idle, 0.016f);
	lf_camera_rig_get_player_position(rig, p);
	g_assert_cmpfloat_with_epsilon(p[1], ground, EPS);

	/* a jump peaks near the jump height and lands back on the ground */
	lf_camera_rig_update(rig, &jump, 0.001f);
	peak = 0.0f;
	for (i = 0; i < 2000; i++) {
		lf_camera_rig_update(rig, &idle, 0.001f);
		lf_camera_rig_get_player_position(rig, p);
		peak = MAX(peak, p[1] - ground);
	}
	g_assert_cmpfloat_with_epsilon(peak, LF_CAMERA_RIG_JUMP_HEIGHT, 0.02f);
	g_assert_cmpfloat_with_epsilon(p[1], ground, EPS);
}

static void
test_rig_third_person(void)
{
	g_autoptr(LfCameraRig) rig = NULL;
	const gfloat start[3] = { 0.0f, 0.0f, 0.0f };
	gfloat eye[3];
	gfloat target[3];
	gfloat h;

	rig = make_rig(LF_CAMERA_MODE_THIRD_PERSON, NULL);
	lf_camera_rig_set_player_position(rig, start);
	lf_camera_rig_set_look(rig, 0.0f, 0.0f);
	h = LF_CAMERA_RIG_EYE_HEIGHT;

	/* the right vector at yaw 0 is -X, so the shoulder shifts to -X;
	 * the eye sits distance behind the pivot and looks at it */
	lf_camera_rig_get_target(rig, target);
	assert_vec3(target, -0.5f, h, 0.0f);
	lf_camera_rig_get_eye(rig, eye);
	assert_vec3(eye, -0.5f, h, -4.0f);
}

typedef struct {
	guint  count;
	gchar *mode;
	gchar *previous;
} ModeLog;

static gboolean
on_mode_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	ModeLog *log;

	log = (ModeLog *)user_data;
	log->count++;
	g_free(log->mode);
	g_free(log->previous);
	log->mode = g_strdup(lf_hook_event_get_string(event, "mode"));
	log->previous = g_strdup(lf_hook_event_get_string(event, "previous"));
	return FALSE;
}

static void
test_rig_toggles(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfCameraRig) rig = NULL;
	ModeLog log = { 0, NULL, NULL };
	const gfloat start[3] = { 5.0f, 0.0f, 5.0f };
	LfRigInput fly = { 1.0f, 0.0f, 1.0f, FALSE, FALSE };
	gfloat before[3];
	gfloat after[3];
	gfloat p[3];

	hooks = lf_hook_bus_new();
	lf_hook_bus_connect(hooks, LF_HOOK_CAMERA_MODE_CHANGED, on_mode_changed, &log, NULL, 0);
	rig = make_rig(LF_CAMERA_MODE_FIRST_PERSON, hooks);
	lf_camera_rig_set_player_position(rig, start);

	/* first <-> third */
	lf_camera_rig_toggle_person(rig);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);
	g_assert_cmpstr(log.mode, ==, "third-person");
	g_assert_cmpstr(log.previous, ==, "first-person");

	/* free starts where the view was and leaves the body behind */
	lf_camera_rig_get_eye(rig, before);
	lf_camera_rig_toggle_free(rig);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FREE);
	lf_camera_rig_get_eye(rig, after);
	assert_vec3(after, before[0], before[1], before[2]);

	lf_camera_rig_update(rig, &fly, 1.0f);
	lf_camera_rig_get_eye(rig, after);
	g_assert_cmpfloat(after[1], >, before[1]);
	lf_camera_rig_get_player_position(rig, p);
	assert_vec3(p, start[0], start[1], start[2]);

	/* leaving free returns to the last body mode */
	lf_camera_rig_toggle_free(rig);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);

	/* setting the current mode does not notify */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_THIRD_PERSON);
	g_assert_cmpuint(log.count, ==, 3);

	g_free(log.mode);
	g_free(log.previous);
}

/* --- features --- */

typedef struct {
	gchar       *root;
	gchar       *arena2;
	LfConfig    *config;
	LfVfs       *vfs;
	LfHookBus   *hooks;
	LfAssets    *assets;
	LfScene     *scene;
	LfGame      *game;
} GameFixture;

static void
game_fixture_setup(
	GameFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const gchar *yaml;

	yaml = (const gchar *)data;
	f->root = g_dir_make_tmp("lf-game-shell-XXXXXX", &error);
	g_assert_no_error(error);
	f->arena2 = lf_td_make_arena2(f->root);

	f->config = lf_config_new();
	if (yaml != NULL) {
		lf_config_load_yaml_data(f->config, yaml, -1, &error);
		g_assert_no_error(error);
	}
	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);
	f->scene = lf_scene_new(f->assets, f->hooks);
	f->game = lf_game_new(f->config, f->hooks, f->scene, "Test");
}

static void
game_fixture_teardown(
	GameFixture   *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->game);
	g_clear_object(&f->scene);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	g_clear_object(&f->config);
	lf_td_rm_rf(f->root);
	g_free(f->arena2);
	g_free(f->root);
}

static GPtrArray *
activate(GameFixture *f)
{
	/* lf_feature_activate_all() registers the built-ins itself */
	return lf_feature_activate_all(f->game, f->config);
}

static LfFeature *
find_active(
	GPtrArray   *active,
	const gchar *id
){
	guint i;

	for (i = 0; i < active->len; i++) {
		LfFeature *feature;

		feature = (LfFeature *)g_ptr_array_index(active, i);
		if (g_strcmp0(lf_feature_get_id(feature), id) == 0)
			return feature;
	}
	return NULL;
}

static void
test_features_registry(void)
{
	g_autoptr(GArray) types = NULL;
	g_autofree gchar *listing = NULL;

	lf_feature_registry_ensure_builtin();
	lf_feature_registry_ensure_builtin();   /* idempotent */
	types = lf_feature_registry_list();
	g_assert_cmpuint(types->len, >=, 2);

	listing = lf_feature_registry_describe();
	g_assert_nonnull(strstr(listing, "third-person-body"));
	g_assert_nonnull(strstr(listing, "hud"));
}

/* a mod-style feature: refuses activation after connecting a hook */
typedef struct {
	LfFeature parent_instance;
} TestRefusing;
typedef struct {
	LfFeatureClass parent_class;
} TestRefusingClass;

static GType test_refusing_get_type(void);
G_DEFINE_TYPE(TestRefusing, test_refusing, LF_TYPE_FEATURE)

static gboolean
noop_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(void)user_data;
	return FALSE;
}

static gboolean
refusing_activate(
	LfFeature  *self,
	LfGame     *game,
	GError    **error
){
	(void)self;
	lf_hook_bus_connect(lf_game_get_hooks(game), LF_HOOK_PRE_UPDATE, noop_hook, NULL, NULL, 0);
	g_set_error_literal(error, LF_ERROR, LF_ERROR_FAILED, "not today");
	return FALSE;
}

static void
test_refusing_class_init(TestRefusingClass *klass)
{
	LF_FEATURE_CLASS(klass)->id = "test-refusing";
	LF_FEATURE_CLASS(klass)->description = "always refuses";
	LF_FEATURE_CLASS(klass)->default_enabled = TRUE;
	LF_FEATURE_CLASS(klass)->activate = refusing_activate;
}

static void
test_refusing_init(TestRefusing *self)
{
	(void)self;
}

static void
test_features_duplicate_id(void)
{
	g_assert_true(lf_feature_registry_register(test_refusing_get_type()));
	g_assert_true(lf_feature_registry_register(test_refusing_get_type()));
}

static void
test_features_activation(
	GameFixture   *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) active = NULL;
	LfFeature *body;
	LfPlayerBody *sprite;
	LfCameraRig *rig;
	guint n_flats;
	gfloat position[3];
	gfloat yaw;
	const gfloat start[3] = { 3.0f, 0.0f, -2.0f };

	(void)data;
	g_assert_true(lf_feature_registry_register(test_refusing_get_type()));

	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*test-refusing*not today*");
	active = activate(f);
	g_test_assert_expected_messages();

	/* hud is off in the YAML; the refusing feature left no hooks behind */
	g_assert_null(find_active(active, "hud"));
	g_assert_null(find_active(active, "test-refusing"));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_DRAW_HUD), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_PRE_UPDATE), ==, 0);

	/* M7 parity: the body is an LfPlayerBody of the configured archive,
	 * drawn in the 3D pass in third person; it adds no scene flat */
	body = find_active(active, "third-person-body");
	g_assert_nonnull(body);
	g_assert_true(lf_feature_is_active(body));
	n_flats = lf_scene_get_flat_count(f->scene);
	g_assert_cmpuint(n_flats, ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_POST_UPDATE), ==, 1);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_POST_DRAW), ==, 1);
	sprite = (LfPlayerBody *)g_object_get_data(G_OBJECT(body), "player-body");
	g_assert_true(LF_IS_PLAYER_BODY(sprite));
	g_assert_cmpint(lf_player_body_get_archive(sprite), ==, 504);

	rig = lf_game_get_rig(f->game);
	lf_camera_rig_set_player_position(rig, start);
	lf_camera_rig_set_look(rig, 90.0f, 0.0f);
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_THIRD_PERSON);
	lf_hook_bus_emit_simple(f->hooks, LF_HOOK_POST_UPDATE);
	lf_player_body_get_position(sprite, position, &yaw);
	assert_vec3(position, start[0], start[1], start[2]);
	g_assert_cmpfloat_with_epsilon(yaw, 90.0f, 0.001f);
	g_assert_false(lf_player_body_is_walking(sprite));

	/* deactivation removes every owned hook */
	lf_feature_deactivate_all(f->game, active);
	g_assert_false(lf_feature_is_active(body));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_POST_UPDATE), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_POST_DRAW), ==, 0);
}

static void
test_features_bad_option(
	GameFixture   *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) active = NULL;

	(void)data;
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*third-person-body*");
	active = activate(f);
	g_test_assert_expected_messages();

	g_assert_null(find_active(active, "third-person-body"));
	g_assert_nonnull(find_active(active, "hud"));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_POST_UPDATE), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_DRAW_HUD), ==, 1);
	lf_feature_deactivate_all(f->game, active);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_DRAW_HUD), ==, 0);
}

/*
 * A game activates the built-in features on a registry nobody has touched:
 * run in a subprocess so no earlier test has registered them yet.
 */
static void
test_features_fresh_registry(
	GameFixture   *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) active = NULL;

	(void)data;
	if (!g_test_subprocess()) {
		g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed();
		return;
	}

	active = lf_feature_activate_all(f->game, f->config);
	g_assert_nonnull(find_active(active, "third-person-body"));
	/* M7 parity: the body is drawn by the feature, not a scene flat */
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 0);
	lf_feature_deactivate_all(f->game, active);
}

static void
test_game_accessors(
	GameFixture   *f,
	gconstpointer  data
){
	(void)data;
	g_assert_true(lf_game_get_config(f->game) == f->config);
	g_assert_true(lf_game_get_hooks(f->game) == f->hooks);
	g_assert_true(lf_game_get_scene(f->game) == f->scene);
	g_assert_true(LF_IS_CAMERA_RIG(lf_game_get_rig(f->game)));
	g_assert_true(LF_IS_INPUT(lf_game_get_input(f->game)));
	g_assert_cmpstr(lf_game_get_title(f->game), ==, "Test");
}

static const gchar *yaml_body_504 =
	"features:\n"
	"  hud: false\n"
	"  third-person-body:\n"
	"    archive: 504\n"
	"    record: 0\n";

static const gchar *yaml_body_bad =
	"features:\n"
	"  test-refusing: false\n"
	"  third-person-body:\n"
	"    archive: nope\n";

/* hud and third-person-body are the only features on by default */
static const gchar *yaml_online_tilde =
	"features:\n"
	"  hud: false\n"
	"  third-person-body: false\n"
	"  test-refusing: false\n"
	"  online: true\n"
	"online:\n"
	"  ca-file: ~/librefall-no-such-ca.pem\n";

/* a leading ~/ in online.ca-file is the home directory, not a relative path */
static void
test_online_ca_file_expands_tilde(
	GameFixture   *f,
	gconstpointer  data
){
	g_autofree gchar *pattern = NULL;
	g_autofree gchar *home = NULL;
	GPtrArray *active;

	(void)data;
	home = g_strdup(g_get_home_dir());
	g_assert_nonnull(home);
	g_assert_false(g_str_has_prefix(home, "~"));
	pattern = g_strdup_printf("*TLS trust %s/librefall-no-such-ca.pem*", home);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, pattern);
	active = activate(f);
	g_test_assert_expected_messages();
	g_assert_null(find_active(active, "online"));
	g_ptr_array_unref(active);
}

/*
 * The game window draws no world of its own: libregnum's
 * LrgGame3DTemplate draws a reference grid at the origin by default,
 * which showed as grey lines across every interior's floor.
 */
static void
test_window_draws_no_grid(void)
{
	LrgGame3DTemplateClass *klass;
	LrgGame3DTemplateClass *parent;

	klass = (LrgGame3DTemplateClass *)g_type_class_ref(LF_TYPE_GAME_WINDOW);
	parent = (LrgGame3DTemplateClass *)g_type_class_peek_parent(klass);
	g_assert_nonnull(klass->draw_world);
	g_assert_true(klass->draw_world != parent->draw_world);
	/* it touches neither the window nor the graphics context */
	klass->draw_world(NULL);
	g_type_class_unref(klass);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/game-shell/window/no-grid", test_window_draws_no_grid);
	g_test_add_func("/game-shell/input/parse-key", test_input_parse_key);
	g_test_add_func("/game-shell/input/default-bindings", test_input_default_bindings);
	g_test_add_func("/game-shell/input/unknown-key", test_input_unknown_key_skipped);
	g_test_add_func("/game-shell/input/press-and-hold", test_input_press_and_hold);
	g_test_add_func("/game-shell/input/hook-and-consume", test_input_hook_and_consume);
	g_test_add_func("/game-shell/input/reload-bindings", test_input_reload_bindings);

	g_test_add_func("/game-shell/rig/first-person", test_rig_first_person_eye);
	g_test_add_func("/game-shell/rig/look", test_rig_look_wraps_and_clamps);
	g_test_add_func("/game-shell/rig/walk", test_rig_walk);
	g_test_add_func("/game-shell/rig/ground-and-jump", test_rig_ground_and_jump);
	g_test_add_func("/game-shell/rig/third-person", test_rig_third_person);
	g_test_add_func("/game-shell/rig/toggles", test_rig_toggles);

	g_test_add("/game-shell/features/fresh-registry", GameFixture, yaml_body_504,
	           game_fixture_setup, test_features_fresh_registry, game_fixture_teardown);
	g_test_add_func("/game-shell/features/registry", test_features_registry);
	g_test_add_func("/game-shell/features/register-twice", test_features_duplicate_id);
	g_test_add("/game-shell/features/activation", GameFixture, yaml_body_504,
	           game_fixture_setup, test_features_activation, game_fixture_teardown);
	g_test_add("/game-shell/features/bad-option", GameFixture, yaml_body_bad,
	           game_fixture_setup, test_features_bad_option, game_fixture_teardown);
	g_test_add("/game-shell/features/online-ca-tilde", GameFixture, yaml_online_tilde,
	           game_fixture_setup, test_online_ca_file_expands_tilde, game_fixture_teardown);
	g_test_add("/game-shell/game/accessors", GameFixture, NULL,
	           game_fixture_setup, test_game_accessors, game_fixture_teardown);

	return g_test_run();
}
