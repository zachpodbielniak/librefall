/*
 * test-rosy.c - Rosy's Resources beds, organ and prison portals
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  The bundle is synthetic.  Nothing opens a sound device.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <string.h>

#include "fixtures/lf-test-dfmod.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

/* the tavern of the session fixture's town (lf_tb_rmb_interior()) */
#define TAVERN (1)

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	GPtrArray *messages;
	gdouble    seconds;
} Fixture;

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	Fixture *f;

	f = (Fixture *)user_data;
	f->seconds = lf_session_get_message_seconds(session);
	g_ptr_array_add(f->messages, g_strdup(text));
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	lf_ts_world_setup(&f->world);
	g_free(lf_tl_make_spaces_world(f->world.root));
	f->session = lf_ts_world_new_session(&f->world);
	f->messages = g_ptr_array_new_with_free_func(g_free);
	f->seconds = -1.0;
	g_signal_connect(f->session, "message", G_CALLBACK(on_message), f);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_ptr_array_unref(f->messages);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static GBytes *
titled_bundle(
	const gchar *title,
	gboolean     organ
){
	g_autofree gchar *json = NULL;
	g_autoptr(GBytes) text = NULL;
	g_autoptr(GBytes) audio = NULL;
	LfTestDfmodAsset a[2];
	gint16 pcm[32];
	guint i;

	json = g_strdup_printf("{ \"ModTitle\": \"%s\" }", title);
	text = g_bytes_new(json, strlen(json));
	memset(a, 0, sizeof(a));
	a[0].kind = LF_TEST_DFMOD_TEXT;
	a[0].name = "mod.dfmod";
	a[0].container = "assets/mod.dfmod.json";
	a[0].data = text;
	if (organ) {
		for (i = 0; i < G_N_ELEMENTS(pcm); i++)
			pcm[i] = (gint16)(i * 40);
		audio = lf_test_fsb5(2, 1, 5, (const guint8 *)pcm, sizeof(pcm));
		a[1].kind = LF_TEST_DFMOD_AUDIO;
		a[1].name = "Organ";
		a[1].container = "assets/audio/organ.wav";
		a[1].data = audio;
	}
	return lf_test_dfmod_build(NULL, a, organ ? 2u : 1u);
}

static void
mount_named(
	Fixture     *f,
	const gchar *name,
	gboolean     organ
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDfmod) mod = NULL;

	bytes = titled_bundle("DIEP - Rosy's Resources", organ);
	mod = lf_dfmod_new_from_bytes(bytes, name, &error);
	g_assert_no_error(error);
	g_assert_true(lf_dfmod_is_rosy(mod));
	lf_vfs_add_source(lf_session_get_vfs(f->session), LF_VFS_SOURCE(mod), "dfmod:rosy");
}

static void
go_to_town(Fixture *f)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
}

static LfLocation *
find_named(
	LfWorld     *world,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint region;
	guint index;

	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, name, &region, &index,
	                                         &error));
	g_assert_no_error(error);
	location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, &error);
	g_assert_no_error(error);
	return location;
}

/* the exterior has no scene; furniture and the dungeon do */
static void
enter_tavern(Fixture *f)
{
	g_autoptr(LfLocation) town = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *world;

	go_to_town(f);
	world = lf_session_get_world(f->session);
	town = find_named(world, LF_TS_TOWN_NAME);
	g_assert_true(lf_world_enter_building(world, town, 0, 0, TAVERN, -1, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_interior(world, NULL, NULL));
	g_assert_nonnull(lf_world_get_scene(world));
}

/* a scene that is not a building: the prison portals refuse it */
static void
enter_dungeon(Fixture *f)
{
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(f->session);
	castle = find_named(world, LF_TS_DUNGEON_NAME);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_false(lf_world_get_interior(world, NULL, NULL));
	g_assert_nonnull(lf_world_get_scene(world));
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
}

static void
place(
	Fixture      *f,
	guint32       model,
	const gfloat *at,
	gfloat        radius
){
	LfScene *scene;

	scene = lf_world_get_scene(lf_session_get_world(f->session));
	g_assert_nonnull(scene);
	lf_scene_add_placement(scene, model, at, radius);
}

static gboolean
activate_at(
	Fixture      *f,
	const gfloat *point,
	gdouble       distance
){
	g_autoptr(LfHookEvent) event = NULL;

	g_ptr_array_set_size(f->messages, 0);
	f->seconds = -1.0;
	event = lf_hook_event_new(LF_HOOK_ACTIVATE);
	lf_hook_event_set_boolean(event, "hit", TRUE);
	lf_hook_event_set_int(event, "load-id", -1);
	lf_hook_event_set_double(event, "distance", distance);
	lf_hook_event_set_double(event, "x", (gdouble)point[0]);
	lf_hook_event_set_double(event, "y", (gdouble)point[1]);
	lf_hook_event_set_double(event, "z", (gdouble)point[2]);
	return lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
}

static const gchar *
last_message(Fixture *f)
{
	g_assert_cmpuint(f->messages->len, >, 0);
	return (const gchar *)g_ptr_array_index(f->messages, f->messages->len - 1);
}

/* a point nothing else in the town claims */
static void
isolated(
	Fixture *f,
	gfloat  *out
){
	lf_session_get_player_position(f->session, out);
	out[1] += 50.0f;
}

static void
test_identity(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) plain = NULL;
	g_autoptr(GBytes) standard = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDfmod) by_title = NULL;
	g_autoptr(LfDfmod) by_stem = NULL;
	g_autoptr(LfDfmod) by_id = NULL;
	g_autoptr(LfDfmod) other = NULL;

	bytes = titled_bundle("DIEP - Rosy's Resources", FALSE);
	by_title = lf_dfmod_new_from_bytes(bytes, "not-the-stem", &error);
	g_assert_no_error(error);
	g_assert_true(lf_dfmod_is_rosy(by_title));

	plain = titled_bundle("Nope", FALSE);
	by_stem = lf_dfmod_new_from_bytes(plain, "diep - rosy's resources", &error);
	g_assert_no_error(error);
	g_assert_true(lf_dfmod_is_rosy(by_stem));
	by_id = lf_dfmod_new_from_bytes(plain, "rosys-resources", &error);
	g_assert_no_error(error);
	g_assert_true(lf_dfmod_is_rosy(by_id));

	standard = lf_test_dfmod_standard(NULL);
	other = lf_dfmod_new_from_bytes(standard, "testmod", &error);
	g_assert_no_error(error);
	g_assert_false(lf_dfmod_is_rosy(other));
}

static void
test_bed(
	Fixture       *f,
	gconstpointer  data
){
	gfloat at[3];
	gfloat second[3];

	(void)data;

	enter_tavern(f);
	mount_named(f, "rosys-resources", FALSE);
	isolated(f, at);
	place(f, 41000u, at, 1.0f);
	g_assert_true(activate_at(f, at, 1.0));
	g_assert_cmpuint(f->messages->len, ==, 0);
	g_assert_true(lf_rosy_take_rest_window(f->session));
	g_assert_false(lf_rosy_take_rest_window(f->session));

	second[0] = at[0] + 5.0f;
	second[1] = at[1];
	second[2] = at[2];
	place(f, 42086u, second, 1.0f);
	g_assert_true(activate_at(f, second, (gdouble)LF_ACTIVATION_DEFAULT_DISTANCE));
	g_assert_true(lf_rosy_take_rest_window(f->session));
}

static void
test_water(
	Fixture       *f,
	gconstpointer  data
){
	LfPlayerMotor *motor;
	gfloat at[3];

	(void)data;

	enter_tavern(f);
	mount_named(f, "rosys-resources", FALSE);
	isolated(f, at);
	place(f, 41002u, at, 0.5f);
	motor = lf_session_get_player_motor(f->session);
	g_assert_true(lf_player_motor_is_grounded(motor));
	lf_player_motor_set_on_water_tile(motor, TRUE);
	g_assert_true(lf_player_motor_get_on_water_tile(motor));
	g_assert_true(activate_at(f, at, 1.0));
	g_assert_cmpstr(last_message(f), ==, "You cannot rest now.");
	g_assert_false(lf_rosy_take_rest_window(f->session));

	lf_player_motor_set_on_water_tile(motor, FALSE);
	g_assert_true(activate_at(f, at, 1.0));
	g_assert_true(lf_rosy_take_rest_window(f->session));
}

static void
test_too_far(
	Fixture       *f,
	gconstpointer  data
){
	gfloat at[3];

	(void)data;

	enter_tavern(f);
	mount_named(f, "rosys-resources", FALSE);
	isolated(f, at);
	place(f, 42069u, at, 1.0f);
	(void)activate_at(f, at, 4.0);
	g_assert_false(lf_rosy_take_rest_window(f->session));
	g_assert_cmpuint(f->messages->len, ==, 0);
}

static void
test_unmounted(
	Fixture       *f,
	gconstpointer  data
){
	gfloat at[3];

	(void)data;

	enter_tavern(f);
	isolated(f, at);
	place(f, 41001u, at, 1.0f);
	(void)activate_at(f, at, 1.0);
	g_assert_false(lf_rosy_take_rest_window(f->session));
	g_assert_cmpuint(f->messages->len, ==, 0);
}

static void
test_organ(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) clip = NULL;
	g_autofree gchar *type = NULL;
	const guint8 *p;
	gsize n;
	gfloat volume;
	gfloat at[3];
	gfloat quiet[3];

	(void)data;

	enter_tavern(f);
	mount_named(f, "rosys-resources", FALSE);
	isolated(f, quiet);
	place(f, 41120u, quiet, 1.0f);
	g_assert_true(activate_at(f, quiet, 1.0));
	g_assert_cmpuint(f->messages->len, ==, 0);
	g_assert_false(lf_rosy_take_organ(f->session, &clip, &type, &volume));

	mount_named(f, "rosys-resources", TRUE);
	isolated(f, at);
	at[0] += 8.0f;
	place(f, 41120u, at, 1.0f);
	g_assert_true(activate_at(f, at, 1.0));
	g_assert_cmpstr(last_message(f), ==, "You play a tune.");
	g_assert_cmpfloat(f->seconds, ==, 5.0);
	volume = 0.0f;
	g_assert_true(lf_rosy_take_organ(f->session, &clip, &type, &volume));
	g_assert_cmpstr(type, ==, ".wav");
	g_assert_cmpfloat(volume, ==, 0.5f);
	p = (const guint8 *)g_bytes_get_data(clip, &n);
	g_assert_cmpuint(n, >=, 4);
	g_assert_cmpint(memcmp(p, "RIFF", 4), ==, 0);
	g_assert_false(lf_rosy_take_organ(f->session, &clip, &type, &volume));
}

static void
test_prison_outside(
	Fixture       *f,
	gconstpointer  data
){
	LfPlayerMotor *motor;
	gfloat at[3];
	gfloat before[3];
	gfloat after[3];

	(void)data;

	enter_dungeon(f);
	mount_named(f, "rosys-resources", FALSE);
	lf_session_get_player_position(f->session, before);
	isolated(f, at);
	place(f, 69471u, at, 1.0f);
	g_assert_true(activate_at(f, at, 1.0));
	g_assert_cmpuint(f->messages->len, ==, 0);
	motor = lf_session_get_player_motor(f->session);
	lf_player_motor_get_position(motor, after);
	g_assert_cmpfloat(after[0], ==, before[0]);
	g_assert_cmpfloat(after[1], ==, before[1]);
	g_assert_cmpfloat(after[2], ==, before[2]);
}



static void
test_prison_none(
	Fixture       *f,
	gconstpointer  data
){
	LfPlayerMotor *motor;
	gfloat feet[3];
	gfloat after[3];

	(void)data;

	enter_tavern(f);
	mount_named(f, "rosys-resources", FALSE);
	lf_session_get_player_position(f->session, feet);
	place(f, 69471u, feet, 1.0f);
	g_assert_true(activate_at(f, feet, 1.0));
	g_assert_cmpstr(last_message(f), ==, "No nearby prison marker found.");
	motor = lf_session_get_player_motor(f->session);
	lf_player_motor_get_position(motor, after);
	g_assert_cmpfloat(after[0], ==, feet[0]);
	g_assert_cmpfloat(after[1], ==, feet[1]);
	g_assert_cmpfloat(after[2], ==, feet[2]);
}

static void
test_prison_nearest(
	Fixture       *f,
	gconstpointer  data
){
	LfScene *scene;
	LfPlayerMotor *motor;
	gfloat feet[3];
	gfloat near_m[3];
	gfloat far_m[3];
	gfloat exit_at[3];
	gfloat exit_m[3];
	gfloat now[3];

	(void)data;

	enter_tavern(f);
	mount_named(f, "rosys-resources", FALSE);
	scene = lf_world_get_scene(lf_session_get_world(f->session));
	lf_session_get_player_position(f->session, feet);
	place(f, 69471u, feet, 0.4f);

	far_m[0] = feet[0] + 20.0f;
	far_m[1] = feet[1];
	far_m[2] = feet[2];
	near_m[0] = feet[0] + 3.0f;
	near_m[1] = feet[1] + 1.0f;
	near_m[2] = feet[2];
	lf_scene_add_marker(scene, LF_SCENE_MARKER_PRISON, far_m);
	lf_scene_add_marker(scene, LF_SCENE_MARKER_PRISON, near_m);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SCENE_MARKER, LF_SCENE_MARKER_PRISON), ==, "prison");
	g_assert_true(activate_at(f, feet, 1.0));
	g_assert_cmpuint(f->messages->len, ==, 0);
	motor = lf_session_get_player_motor(f->session);
	lf_player_motor_get_position(motor, now);
	g_assert_cmpfloat(now[0], ==, near_m[0]);
	g_assert_cmpfloat(now[1], ==, near_m[1]);
	g_assert_cmpfloat(now[2], ==, near_m[2]);

	exit_at[0] = now[0] + 6.0f;
	exit_at[1] = now[1];
	exit_at[2] = now[2];
	exit_m[0] = exit_at[0];
	exit_m[1] = exit_at[1] + 2.0f;
	exit_m[2] = exit_at[2] + 2.0f;
	place(f, 69472u, exit_at, 0.4f);
	lf_scene_add_marker(scene, LF_SCENE_MARKER_PRISON_EXIT, exit_m);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SCENE_MARKER, LF_SCENE_MARKER_PRISON_EXIT), ==,
	                "prison-exit");
	g_assert_true(activate_at(f, exit_at, 1.0));
	lf_player_motor_get_position(motor, now);
	g_assert_cmpfloat(now[0], ==, exit_m[0]);
	g_assert_cmpfloat(now[1], ==, exit_m[1]);
	g_assert_cmpfloat(now[2], ==, exit_m[2]);
	g_assert_cmpuint(f->messages->len, ==, 0);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	g_test_add_func("/rosy/identity", test_identity);
	ADD("/rosy/bed-opens-rest", test_bed);
	ADD("/rosy/water-refuses", test_water);
	ADD("/rosy/too-far", test_too_far);
	ADD("/rosy/unmounted-ignores", test_unmounted);
	ADD("/rosy/organ", test_organ);
	ADD("/rosy/prison-not-inside", test_prison_outside);
	ADD("/rosy/prison-none", test_prison_none);
	ADD("/rosy/prison-nearest", test_prison_nearest);

#undef ADD

	return g_test_run();
}
