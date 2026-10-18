/*
 * test-immersive-audio.c - footsteps, armour sway, Better Ambience,
 * sound beds and MIDI out (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.6).  On the synthetic spaces world (tests/fixtures):
 *
 *   - the surface law: armour classes, floor textures, the exterior
 *     climate and tile ladder, interior floors and boots;
 *   - LfFootsteps walking a dungeon floor: the immersive stride on its
 *     clock, the classic one silent, boots changing the set and the
 *     armour's weight the volume, replacement clip families from loose
 *     files and their no-repeat roll;
 *   - the armour sway with classic footsteps, standing still and off;
 *   - LfBetterAmbience: the reverb zone and preset of every space, the
 *     low-pass with the head under water (a synthetic water region), a
 *     buzz through the effects, the dungeon fog in the lighting;
 *   - LfSoundBeds: the levels of every space, the wind input and the
 *     weather's wind, layers from loose files fading to their levels and
 *     the outdoor bed muffled indoors;
 *   - the music player's MIDI out into a recording LrgMidiOutputBuffer.
 *
 * Every LfSession::sound request is recorded; no audio device is opened.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "world/lf-lighting-private.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-items.h"

#define TICK (1.0 / 60.0)
#define EPS  (1e-4f)

/* ---------------------------------------------------------------- */
/* fixtures                                                           */
/* ---------------------------------------------------------------- */

typedef struct {
	gint     clip;
	gfloat   volume;
} Heard;

typedef struct {
	LfTsWorld       world;
	LfSession      *session;
	LfSoundLibrary *library;
	LfSoundEvents  *events;
	GArray         *heard;   /* Heard */
	gchar          *pack;    /* a loose-file overlay, nullable */
} Fx;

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
	Heard heard;

	(void)session;
	(void)positional;
	(void)x;
	(void)y;
	(void)z;
	heard.clip = clip;
	heard.volume = (gfloat)volume;
	g_array_append_val((GArray *)user_data, heard);
}

static void
write_bytes(
	const gchar *path,
	GBytes      *bytes
){
	g_autoptr(GError) error = NULL;
	gsize size;
	gconstpointer data;

	data = g_bytes_get_data(bytes, &size);
	g_assert_true(g_file_set_contents(path, (const gchar *)data, (gssize)size, &error));
	g_assert_no_error(error);
}

/* a 16-bit mono PCM WAV of @frames samples at 11025 Hz, a square buzz */
static GBytes *
make_wav(guint32 frames)
{
	guint32 data_size;
	guint8 *wav;
	guint32 i;

	data_size = frames * 2;
	wav = (guint8 *)g_malloc0(44 + data_size);
	memcpy(wav, "RIFF", 4);
	wav[4] = (guint8)((36 + data_size) & 0xff);
	wav[5] = (guint8)(((36 + data_size) >> 8) & 0xff);
	wav[6] = (guint8)(((36 + data_size) >> 16) & 0xff);
	memcpy(wav + 8, "WAVEfmt ", 8);
	wav[16] = 16;
	wav[20] = 1;
	wav[22] = 1;
	wav[24] = (guint8)(11025 & 0xff);
	wav[25] = (guint8)((11025 >> 8) & 0xff);
	wav[28] = (guint8)((11025 * 2) & 0xff);
	wav[29] = (guint8)(((11025 * 2) >> 8) & 0xff);
	wav[32] = 2;
	wav[34] = 16;
	memcpy(wav + 36, "data", 4);
	wav[40] = (guint8)(data_size & 0xff);
	wav[41] = (guint8)((data_size >> 8) & 0xff);
	wav[42] = (guint8)((data_size >> 16) & 0xff);
	for (i = 0; i < frames; i++) {
		gint16 sample = (i % 4) < 2 ? 12000 : -12000;

		wav[44 + 2 * i] = (guint8)(sample & 0xff);
		wav[45 + 2 * i] = (guint8)((sample >> 8) & 0xff);
	}
	return g_bytes_new_take(wav, 44 + data_size);
}

/* a DAGGER.SND of four short clips (ids 1 .. 4) */
static void
install_snd(const gchar *arena2)
{
	static const guint32 ids[4] = { 1, 2, 3, 4 };
	GBytes *records[4];
	g_autoptr(GBytes) snd = NULL;
	g_autofree gchar *path = g_build_filename(arena2, "DAGGER.SND", NULL);
	guint i;

	for (i = 0; i < 4; i++) {
		guint8 *samples = (guint8 *)g_malloc(64);

		memset(samples, 0x80, 64);
		records[i] = g_bytes_new_take(samples, 64);
	}
	snd = lf_tw_bsa_numbers(4, ids, records);
	for (i = 0; i < 4; i++)
		g_bytes_unref(records[i]);
	write_bytes(path, snd);
}

/* writes Sound/<name>.wav (or sound/<name>.wav) into the pack overlay */
static void
pack_add(
	Fx          *fx,
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *sound_dir = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GBytes) wav = make_wav(2205);

	if (fx->pack == NULL) {
		fx->pack = g_build_filename(fx->world.root, "pack", NULL);
		g_assert_cmpint(g_mkdir_with_parents(fx->pack, 0755), ==, 0);
		lf_vfs_add_overlay(fx->world.vfs, fx->pack, "test-pack");
	}
	sound_dir = g_build_filename(fx->pack, dir, NULL);
	g_assert_cmpint(g_mkdir_with_parents(sound_dir, 0755), ==, 0);
	file = g_strconcat(name, ".wav", NULL);
	path = g_build_filename(sound_dir, file, NULL);
	write_bytes(path, wav);
}

static void
fx_setup(Fx *fx)
{
	g_autoptr(GError) error = NULL;

	memset(fx, 0, sizeof(*fx));
	lf_ts_world_setup(&fx->world);
	g_free(lf_tl_make_spaces_world(fx->world.root));
	install_snd(fx->world.arena2);
	g_object_set(fx->world.config, "debug-seed", 7, "debug-fixed-dt", TICK, NULL);
	fx->session = lf_ts_world_new_session(&fx->world);
	fx->library = lf_sound_library_new(fx->world.vfs, &error);
	g_assert_no_error(error);
	fx->heard = g_array_new(FALSE, TRUE, sizeof(Heard));
	g_signal_connect(fx->session, "sound", G_CALLBACK(on_sound), fx->heard);
}

/* the sound events (and with them the footsteps' library) */
static void
fx_events(Fx *fx)
{
	g_clear_object(&fx->events);
	fx->events = lf_sound_events_new(fx->session, fx->library);
}

static void
fx_teardown(Fx *fx)
{
	g_clear_object(&fx->events);
	g_clear_object(&fx->session);
	g_clear_object(&fx->library);
	g_array_unref(fx->heard);
	g_free(fx->pack);
	lf_ts_world_teardown(&fx->world);
}

static void
start_game(
	Fx   *fx,
	gint  x,
	gint  y
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(fx->world.config);
	options->cell_x = x;
	options->cell_y = y;
	g_assert_true(lf_new_game_start(fx->session, options, &error));
	g_assert_no_error(error);
}

/* the tavern of the town (block 0, 0, building 1) */
static void
enter_tavern(Fx *fx)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfLocation *docks;
	LfMapsFile *maps;
	guint region;
	guint index;

	world = lf_session_get_world(fx->session);
	maps = lf_world_get_maps(world);
	g_assert_true(lf_maps_file_find_location(maps, NULL, LF_TS_TOWN_NAME, &region, &index, &error));
	docks = lf_maps_file_get_location(maps, region, index, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_building(world, docks, 0, 0, 1, -1, &error));
	g_assert_no_error(error);
	lf_location_unref(docks);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
}

/* a static floor under the feet (the synthetic dungeon has none) */
static void
add_floor(Fx *fx)
{
	g_autoptr(LfCollisionGeometry) floor = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	gfloat feet[3];
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];

	lf_session_get_player_position(fx->session, feet);
	a[0] = feet[0] - 100.0f; a[1] = feet[1] - 0.05f; a[2] = feet[2] - 100.0f;
	b[0] = feet[0] + 100.0f; b[1] = a[1]; b[2] = feet[2] - 100.0f;
	c[0] = feet[0] + 100.0f; c[1] = a[1]; c[2] = feet[2] + 100.0f;
	d[0] = feet[0] - 100.0f; d[1] = a[1]; d[2] = feet[2] + 100.0f;
	lf_collision_geometry_append_triangle(floor, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(floor, a, c, d, LF_COLLISION_TAG_STATIC);
	g_assert_cmpuint(lf_collision_world_add_static(
		lf_player_motor_get_collision_world(lf_session_get_player_motor(fx->session)),
		floor, NULL, &error), >, 0);
	g_assert_no_error(error);
}

static void
run(
	Fx    *fx,
	guint  ticks
){
	guint i;

	for (i = 0; i < ticks; i++)
		lf_session_step(fx->session, TICK);
}

/* walks forward (@run: running) for @ticks */
static void
walk(
	Fx       *fx,
	guint     ticks,
	gboolean  running
){
	LfMotorInput input;

	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	input.run = running;
	lf_session_set_player_input(fx->session, &input);
	run(fx, ticks);
	lf_session_set_player_input(fx->session, NULL);
}

/* the dungeon, a floor, settled */
static void
into_dungeon(Fx *fx)
{
	start_game(fx, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(fx->session)), ==, LF_SPACE_DUNGEON);
	add_floor(fx);
	run(fx, 120);
	g_assert_true(lf_player_motor_is_grounded(lf_session_get_player_motor(fx->session)));
	g_array_set_size(fx->heard, 0);
}

/* a piece of armour into the player's slots */
static LfItem *
wear(
	Fx   *fx,
	gint  template_index,
	gint  material
){
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LfRandom) random = lf_random_new(3);
	g_autoptr(LfItemTemplateTable) templates = lf_ti_template_table();
	g_autoptr(GError) error = NULL;
	LfEntity *player;
	LfItem *stored;

	player = LF_ENTITY(lf_session_get_player(fx->session));
	item = lf_item_builder_create_armor(templates, template_index,
	                                    material, LF_MOBILE_GENDER_MALE, random, &error);
	g_assert_no_error(error);
	stored = lf_item_collection_add(lf_entity_get_items(player), item);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(player), stored, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	return stored;
}

static guint
count_clip(
	GArray *heard,
	gint    clip
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < heard->len; i++)
		if (g_array_index(heard, Heard, i).clip == clip)
			n++;
	return n;
}

/* ---------------------------------------------------------------- */
/* the surface law                                                    */
/* ---------------------------------------------------------------- */

static void
test_surface_law(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfTables) tables = NULL;
	LfFloorType floor;

	tables = lf_tables_new_builtin(&error);
	g_assert_no_error(error);
	g_assert_true(lf_tables_has_table(tables, "footsteps"));
	g_assert_true(lf_tables_has_table(tables, "sound-beds"));

	/* the armour ladder */
	g_assert_cmpint(lf_armor_weight_for_material(-1), ==, LF_ARMOR_WEIGHT_NONE);
	g_assert_cmpint(lf_armor_weight_for_material(0x0000), ==, LF_ARMOR_WEIGHT_LEATHER);
	g_assert_cmpint(lf_armor_weight_for_material(0x0100), ==, LF_ARMOR_WEIGHT_CHAIN);
	g_assert_cmpint(lf_armor_weight_for_material(0x0103), ==, LF_ARMOR_WEIGHT_CHAIN);
	g_assert_cmpint(lf_armor_weight_for_material(0x0200), ==, LF_ARMOR_WEIGHT_PLATE);
	g_assert_cmpint(lf_armor_weight_for_material(0x0209), ==, LF_ARMOR_WEIGHT_PLATE);
	g_assert_cmpint(lf_armor_weight_for_item(NULL), ==, LF_ARMOR_WEIGHT_NONE);

	/* floor textures: archive and record */
	g_assert_true(lf_footsteps_floor_for_texture(tables, 28, 3, &floor));
	g_assert_cmpint(floor, ==, LF_FLOOR_TYPE_WOOD);
	g_assert_true(lf_footsteps_floor_for_texture(tables, 360, 3, &floor));
	g_assert_cmpint(floor, ==, LF_FLOOR_TYPE_STONE);
	g_assert_true(lf_footsteps_floor_for_texture(tables, 141, 2, &floor));
	g_assert_cmpint(floor, ==, LF_FLOOR_TYPE_TILE);
	g_assert_false(lf_footsteps_floor_for_texture(tables, 28, 2, NULL));
	g_assert_false(lf_footsteps_floor_for_texture(tables, 999, 9, NULL));
	g_assert_cmpint(lf_footsteps_floor_for_scene(tables, NULL), ==, LF_FLOOR_TYPE_TILE);

	/* water first, then paths with the boots */
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_WOODLANDS, LF_WORLD_SEASON_SUMMER, 0, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_DEEP_WATER);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_WOODLANDS, LF_WORLD_SEASON_SUMMER, 0, TRUE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_SHALLOW_WATER);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_DESERT, LF_WORLD_SEASON_SUMMER, 5, FALSE,
	                                          LF_ARMOR_WEIGHT_PLATE), ==, LF_FOOTSTEP_SET_SHALLOW_WATER);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_WOODLANDS, LF_WORLD_SEASON_WINTER, 46, FALSE,
	                                          LF_ARMOR_WEIGHT_PLATE), ==, LF_FOOTSTEP_SET_PLATE);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_WOODLANDS, LF_WORLD_SEASON_SUMMER, 55, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_UNARMORED);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_WOODLANDS, LF_WORLD_SEASON_SUMMER, 47, FALSE,
	                                          LF_ARMOR_WEIGHT_LEATHER), ==, LF_FOOTSTEP_SET_LEATHER);

	/* winter: snow where it snows, bog mud in snowy swamps */
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_WOODLANDS, LF_WORLD_SEASON_WINTER, 2, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_SNOW);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_SWAMP, LF_WORLD_SEASON_WINTER, 1, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_MUD);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_SWAMP, LF_WORLD_SEASON_WINTER, 2, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_SNOW);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_DESERT, LF_WORLD_SEASON_WINTER, 60, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_SAND);

	/* the climates' own ground */
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_WOODLANDS, LF_WORLD_SEASON_SUMMER, 1, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_GRAVEL);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_MOUNTAIN, LF_WORLD_SEASON_SUMMER, 3, FALSE,
	                                          LF_ARMOR_WEIGHT_CHAIN), ==, LF_FOOTSTEP_SET_CHAIN);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_HAUNTED_WOODLANDS, LF_WORLD_SEASON_SPRING, 2,
	                                          FALSE, LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_GRASS);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_DESERT2, LF_WORLD_SEASON_SUMMER, 2, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_GRAVEL);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_SUBTROPICAL, LF_WORLD_SEASON_SUMMER, 60, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_SAND);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_RAINFOREST, LF_WORLD_SEASON_SUMMER, 3, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_GRASS);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_SWAMP, LF_WORLD_SEASON_SUMMER, 60, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_MUD);
	g_assert_cmpint(lf_footsteps_exterior_set(tables, LF_CLIMATE_OCEAN, LF_WORLD_SEASON_SUMMER, 60, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_PATH);
	/* an unknown climate is the default woodlands */
	g_assert_cmpint(lf_footsteps_exterior_set(tables, -1, LF_WORLD_SEASON_SUMMER, 2, FALSE,
	                                          LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_GRASS);

	/* interiors: the floor and the boots */
	g_assert_cmpint(lf_footsteps_interior_set(LF_FLOOR_TYPE_WOOD, LF_ARMOR_WEIGHT_NONE), ==, LF_FOOTSTEP_SET_WOOD);
	g_assert_cmpint(lf_footsteps_interior_set(LF_FLOOR_TYPE_WOOD, LF_ARMOR_WEIGHT_LEATHER), ==,
	                LF_FOOTSTEP_SET_WOOD);
	g_assert_cmpint(lf_footsteps_interior_set(LF_FLOOR_TYPE_WOOD, LF_ARMOR_WEIGHT_PLATE), ==,
	                LF_FOOTSTEP_SET_PLATE);
	g_assert_cmpint(lf_footsteps_interior_set(LF_FLOOR_TYPE_STONE, LF_ARMOR_WEIGHT_LEATHER), ==,
	                LF_FOOTSTEP_SET_PATH);
	g_assert_cmpint(lf_footsteps_interior_set(LF_FLOOR_TYPE_STONE, LF_ARMOR_WEIGHT_NONE), ==,
	                LF_FOOTSTEP_SET_UNARMORED);
	g_assert_cmpint(lf_footsteps_interior_set(LF_FLOOR_TYPE_TILE, LF_ARMOR_WEIGHT_LEATHER), ==,
	                LF_FOOTSTEP_SET_TILE);
	g_assert_cmpint(lf_footsteps_interior_set(LF_FLOOR_TYPE_TILE, LF_ARMOR_WEIGHT_CHAIN), ==,
	                LF_FOOTSTEP_SET_CHAIN);
}

/* ---------------------------------------------------------------- */
/* footsteps                                                          */
/* ---------------------------------------------------------------- */

typedef struct {
	guint         count;
	LfFootstepSet set;
	gint          clip;
	gfloat        volume;
	gint          previous;
	gboolean      repeated;
} Steps;

static void
on_step(
	LfFootsteps   *footsteps,
	LfFootstepSet  set,
	gint           clip,
	gfloat         volume,
	gpointer       user_data
){
	Steps *steps = user_data;

	(void)footsteps;
	if (steps->count > 0 && clip == steps->previous)
		steps->repeated = TRUE;
	steps->previous = clip;
	steps->count++;
	steps->set = set;
	steps->clip = clip;
	steps->volume = volume;
}

/* immersive: the stride runs on its clock, the classic one is silent */
static void
test_footsteps_stride(void)
{
	Fx fx;
	Steps steps;
	LfFootsteps *footsteps;
	gint first;
	gint second;
	guint i;

	fx_setup(&fx);
	/* Daggerfall's own pairs: the generated families are test_footsteps_generated()'s */
	g_object_set(fx.world.config, "audio-footsteps", LF_FOOTSTEP_MODE_IMMERSIVE,
	             "audio-generated-clips", FALSE, NULL);
	fx_events(&fx);
	footsteps = lf_footsteps_get_for_session(fx.session);
	g_assert_nonnull(footsteps);
	g_assert_true(lf_footsteps_owns_stride(footsteps));
	memset(&steps, 0, sizeof(steps));
	g_signal_connect(footsteps, "step", G_CALLBACK(on_step), &steps);
	into_dungeon(&fx);
	steps.count = 0;

	/* standing: nothing */
	run(&fx, 60);
	g_assert_cmpuint(fx.heard->len, ==, 0);

	/* five seconds of walking: a step every 0.6 s, bare feet on a dungeon floor */
	walk(&fx, 300, FALSE);
	g_assert_cmpuint(steps.count, >=, 7);
	g_assert_cmpuint(steps.count, <=, 9);
	g_assert_cmpuint(fx.heard->len, ==, steps.count);
	g_assert_cmpint(steps.set, ==, LF_FOOTSTEP_SET_UNARMORED);
	g_assert_cmpint(lf_footsteps_get_set(footsteps), ==, LF_FOOTSTEP_SET_UNARMORED);
	g_assert_cmpuint(lf_footsteps_get_set_clips(footsteps, LF_FOOTSTEP_SET_UNARMORED, &first, &second), ==, 0);
	g_assert_cmpint(first, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1);
	g_assert_cmpint(second, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2);
	for (i = 0; i < fx.heard->len; i++) {
		gint clip = g_array_index(fx.heard, Heard, i).clip;

		g_assert_true(clip == first || clip == second);
		g_assert_cmpint(clip, ==, (i % 2) == 0 ? first : second);
		/* 0.7 x the unarmored set's 0.8, no armour */
		g_assert_cmpfloat_with_epsilon(g_array_index(fx.heard, Heard, i).volume, 0.56f, EPS);
	}
	g_assert_cmpuint(lf_footsteps_get_step_count(footsteps), ==, steps.count);

	/* running: one and a half times as many steps, louder */
	g_array_set_size(fx.heard, 0);
	steps.count = 0;
	walk(&fx, 300, TRUE);
	g_assert_cmpuint(steps.count, >=, 11);
	g_assert_cmpuint(steps.count, <=, 13);
	g_assert_cmpfloat_with_epsilon(steps.volume, 0.56f * 1.25f, EPS);

	/* a soft landing is a step of the set (the first after the arrival
	 * may be the silent arrival itself) */
	for (i = 0; i < 2; i++) {
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_PLAYER_LANDED);

		g_array_set_size(fx.heard, 0);
		lf_hook_event_set_int(event, "damage", 0);
		lf_hook_event_set_double(event, "fall-distance", 0.5);
		lf_hook_bus_emit(lf_session_get_hooks(fx.session), event);
	}
	g_assert_cmpuint(fx.heard->len, ==, 1);
	g_assert_true(g_array_index(fx.heard, Heard, 0).clip == first ||
	              g_array_index(fx.heard, Heard, 0).clip == second);

	/* classic again: the footsteps fall silent, the classic stride plays */
	g_object_set(fx.world.config, "audio-footsteps", LF_FOOTSTEP_MODE_CLASSIC, NULL);
	g_assert_false(lf_footsteps_owns_stride(footsteps));
	g_array_set_size(fx.heard, 0);
	steps.count = 0;
	walk(&fx, 300, FALSE);
	g_assert_cmpuint(steps.count, ==, 0);
	g_assert_cmpuint(fx.heard->len, >=, 2);
	g_assert_cmpfloat_with_epsilon(g_array_index(fx.heard, Heard, 0).volume,
	                               LF_SOUND_EVENTS_FOOTSTEP_VOLUME, EPS);

	fx_teardown(&fx);
}

/* boots choose the set, the armour's weight the volume */
static void
test_footsteps_armour(void)
{
	Fx fx;
	Steps steps;
	LfFootsteps *footsteps;
	gfloat factor;

	fx_setup(&fx);
	g_object_set(fx.world.config, "audio-footsteps", LF_FOOTSTEP_MODE_IMMERSIVE,
	             "audio-footstep-volume", 0.5, NULL);
	fx_events(&fx);
	footsteps = lf_footsteps_get_for_session(fx.session);
	memset(&steps, 0, sizeof(steps));
	g_signal_connect(footsteps, "step", G_CALLBACK(on_step), &steps);
	into_dungeon(&fx);

	/* plate boots and a chain cuirass */
	wear(&fx, 108, 0x0200);
	wear(&fx, 102, 0x0100);
	lf_footsteps_refresh(footsteps);
	g_assert_cmpint(lf_footsteps_get_boots(footsteps), ==, LF_ARMOR_WEIGHT_PLATE);
	g_assert_cmpint(lf_footsteps_get_set(footsteps), ==, LF_FOOTSTEP_SET_PLATE);
	g_assert_cmpuint(lf_footsteps_get_sway_weight(footsteps, LF_ARMOR_WEIGHT_CHAIN), ==, 3);
	g_assert_cmpuint(lf_footsteps_get_sway_weight(footsteps, LF_ARMOR_WEIGHT_PLATE), ==, 0);
	g_assert_cmpfloat(lf_footsteps_get_armor_kg(footsteps), >, 0.0);
	factor = lf_footsteps_get_armor_volume(footsteps);
	g_assert_cmpfloat(factor, >, 1.0f);
	g_assert_cmpfloat(factor, <=, 1.35f + EPS);

	walk(&fx, 120, FALSE);
	g_assert_cmpuint(steps.count, >=, 2);
	g_assert_cmpint(steps.set, ==, LF_FOOTSTEP_SET_PLATE);
	/* 0.7 x the plate set's 1.2 x the option's 0.5 x the weight factor */
	g_assert_cmpfloat_with_epsilon(steps.volume, 0.7f * 1.2f * 0.5f * factor, EPS);

	/* off with the boots: the walk refreshes every 250 ticks */
	lf_equip_table_unequip(lf_entity_get_equipment(LF_ENTITY(lf_session_get_player(fx.session))),
	                       lf_equip_table_get_item(lf_entity_get_equipment(LF_ENTITY(lf_session_get_player(fx.session))),
	                                               LF_EQUIP_SLOT_FEET));
	walk(&fx, 330, FALSE);
	g_assert_cmpint(lf_footsteps_get_boots(footsteps), ==, LF_ARMOR_WEIGHT_NONE);
	g_assert_cmpint(steps.set, ==, LF_FOOTSTEP_SET_UNARMORED);

	fx_teardown(&fx);
}

/* no pack installed: the families are made by code (U14.10) */
static void
test_footsteps_generated(void)
{
	Fx fx;
	Steps steps;
	LfFootsteps *footsteps;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GBytes) again = NULL;
	g_autoptr(GError) error = NULL;
	gint clip;
	gint first;
	gint second;
	gint stone;
	guint i;

	/* the library: only the known families, any take, the same clip twice */
	fx_setup(&fx);
	clip = lf_sound_library_find_generated_clip(fx.library, "sfx_footstep_stone_002");
	g_assert_cmpint(clip, >=, LF_SOUND_CLIP_NAMED_BASE);
	g_assert_cmpint(lf_sound_library_find_generated_clip(fx.library, "sfx_footstep_stone_002"), ==, clip);
	g_assert_cmpint(lf_sound_library_find_generated_clip(fx.library, "sfx_footstep_stone_003"), !=, clip);
	g_assert_cmpint(lf_sound_library_find_generated_clip(fx.library, "sfx_footstep_unknown_000"), ==,
	                LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_library_find_generated_clip(fx.library, "sfx_footstep_stone"), ==,
	                LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_library_find_generated_clip(fx.library, "sfx_footstep_stone_x1"), ==,
	                LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_library_find_generated_clip(fx.library, "sfx_footstep_stone_99999"), ==,
	                LF_SOUND_CLIP_NONE);
	g_assert_cmpstr(lf_sound_library_get_clip_file_name(fx.library, clip), ==, "~sfx_footstep_stone_002");
	wav = lf_sound_library_get_wav(fx.library, clip, &error);
	g_assert_no_error(error);
	g_assert_nonnull(wav);
	g_assert_cmpfloat(lf_sound_wav_get_duration(wav), >, 0.15);
	again = lf_sound_library_get_wav(fx.library, clip, &error);
	g_assert_true(g_bytes_equal(wav, again));
	/* a loose file of the same name is a different clip: the pack's own */
	pack_add(&fx, "Sound", "sfx_footstep_stone_002");
	g_assert_cmpint(lf_sound_library_find_named_clip(fx.library, "sfx_footstep_stone_002"), !=, clip);
	fx_teardown(&fx);

	/* the footsteps: the stone set is a family of four takes, never a Daggerfall pair */
	fx_setup(&fx);
	g_object_set(fx.world.config, "audio-footsteps", LF_FOOTSTEP_MODE_IMMERSIVE, NULL);
	fx_events(&fx);
	footsteps = lf_footsteps_get_for_session(fx.session);
	g_assert_cmpuint(lf_footsteps_get_set_clips(footsteps, LF_FOOTSTEP_SET_UNARMORED, &first, &second), ==, 4);
	g_assert_cmpuint(lf_footsteps_get_set_clips(footsteps, LF_FOOTSTEP_SET_WOOD, NULL, NULL), ==, 4);
	g_assert_cmpuint(lf_footsteps_get_set_clips(footsteps, LF_FOOTSTEP_SET_MUD, NULL, NULL), ==, 10);
	g_assert_cmpuint(lf_footsteps_get_set_clips(footsteps, LF_FOOTSTEP_SET_SNOW, NULL, NULL), ==, 3);
	memset(&steps, 0, sizeof(steps));
	g_signal_connect(footsteps, "step", G_CALLBACK(on_step), &steps);
	into_dungeon(&fx);
	steps.count = 0;
	walk(&fx, 600, FALSE);
	g_assert_cmpuint(steps.count, >=, 14);
	g_assert_false(steps.repeated);
	g_assert_cmpint(steps.clip, >=, LF_SOUND_CLIP_NAMED_BASE);
	/* every step the mixer was handed is a clip with sound */
	for (i = 0; i < fx.heard->len; i++) {
		g_autoptr(GBytes) heard = NULL;

		stone = g_array_index(fx.heard, Heard, i).clip;
		g_assert_cmpint(stone, >=, LF_SOUND_CLIP_NAMED_BASE);
		heard = lf_sound_library_get_wav(fx.library, stone, &error);
		g_assert_no_error(error);
		g_assert_nonnull(heard);
	}

	/* the option off: Daggerfall's pair again, once the sets are loaded again */
	g_object_set(fx.world.config, "audio-generated-clips", FALSE, NULL);
	lf_footsteps_set_library(footsteps, NULL);
	lf_footsteps_set_library(footsteps, fx.library);
	g_assert_cmpuint(lf_footsteps_get_set_clips(footsteps, LF_FOOTSTEP_SET_UNARMORED, NULL, NULL), ==, 0);
	fx_teardown(&fx);
}

/* a pack's clip family plays instead, never the same clip twice in a row */
static void
test_footsteps_pack(void)
{
	Fx fx;
	Steps steps;
	LfFootsteps *footsteps;
	gint clip;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GError) error = NULL;

	fx_setup(&fx);
	pack_add(&fx, "Sound", "sfx_footstep_stone_000");
	pack_add(&fx, "Sound", "sfx_footstep_stone_002");
	pack_add(&fx, "Sound", "sfx_footstep_stone_003");

	/* the library's named clips */
	clip = lf_sound_library_find_named_clip(fx.library, "sfx_footstep_stone_002");
	g_assert_cmpint(clip, >=, LF_SOUND_CLIP_NAMED_BASE);
	g_assert_cmpint(lf_sound_library_find_named_clip(fx.library, "sfx_footstep_stone_002"), ==, clip);
	g_assert_cmpstr(lf_sound_library_get_clip_file_name(fx.library, clip), ==, "sfx_footstep_stone_002");
	g_assert_null(lf_sound_library_get_clip_file_name(fx.library, 2));
	g_assert_cmpint(lf_sound_library_find_named_clip(fx.library, "sfx_footstep_stone_001"), ==,
	                LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_library_find_named_clip(fx.library, "../escape"), ==, LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_library_find_named_clip(fx.library, ""), ==, LF_SOUND_CLIP_NONE);
	wav = lf_sound_library_get_wav(fx.library, clip, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(wav), ==, 44 + 2 * 2205);
	g_assert_true(lf_sound_library_has_override(fx.library, clip));

	g_object_set(fx.world.config, "audio-footsteps", LF_FOOTSTEP_MODE_IMMERSIVE, NULL);
	fx_events(&fx);
	footsteps = lf_footsteps_get_for_session(fx.session);
	g_assert_cmpuint(lf_footsteps_get_set_clips(footsteps, LF_FOOTSTEP_SET_UNARMORED, NULL, NULL), ==, 3);
	/* the pack has no wood: that family is the generated one, the stone stays the pack's three */
	g_assert_cmpuint(lf_footsteps_get_set_clips(footsteps, LF_FOOTSTEP_SET_WOOD, NULL, NULL), ==, 4);
	memset(&steps, 0, sizeof(steps));
	g_signal_connect(footsteps, "step", G_CALLBACK(on_step), &steps);
	into_dungeon(&fx);
	steps.count = 0;
	walk(&fx, 600, FALSE);
	g_assert_cmpuint(steps.count, >=, 14);
	g_assert_false(steps.repeated);
	g_assert_cmpint(steps.clip, >=, LF_SOUND_CLIP_NAMED_BASE);

	fx_teardown(&fx);
}

/* ---------------------------------------------------------------- */
/* armour sway                                                        */
/* ---------------------------------------------------------------- */

typedef struct {
	guint         count;
	LfArmorWeight weight;
	gint          clip;
} Sways;

static void
on_sway(
	LfFootsteps   *footsteps,
	LfArmorWeight  weight,
	gint           clip,
	gfloat         volume,
	gpointer       user_data
){
	Sways *sways = user_data;

	(void)footsteps;
	(void)volume;
	sways->count++;
	sways->weight = weight;
	sways->clip = clip;
}

static void
test_armor_sway(void)
{
	Fx fx;
	Sways sways;
	LfFootsteps *footsteps;

	fx_setup(&fx);
	g_object_set(fx.world.config, "audio-generated-clips", FALSE, NULL);
	fx_events(&fx);
	footsteps = lf_footsteps_get_for_session(fx.session);
	memset(&sways, 0, sizeof(sways));
	g_signal_connect(footsteps, "sway", G_CALLBACK(on_sway), &sways);
	into_dungeon(&fx);
	wear(&fx, 102, 0x0203);
	lf_footsteps_refresh(footsteps);
	g_assert_cmpuint(lf_footsteps_get_sway_weight(footsteps, LF_ARMOR_WEIGHT_PLATE), ==, 3);

	/* off (classic): no sway */
	walk(&fx, 300, FALSE);
	g_assert_cmpuint(sways.count, ==, 0);

	/* on, with classic footsteps: plate clinks every 0.7 .. 1.0 s */
	g_object_set(fx.world.config, "audio-armor-sway", TRUE, NULL);
	walk(&fx, 300, FALSE);
	g_assert_cmpuint(sways.count, >=, 4);
	g_assert_cmpuint(sways.count, <=, 8);
	g_assert_cmpint(sways.weight, ==, LF_ARMOR_WEIGHT_PLATE);
	g_assert_cmpint(sways.clip, ==, LF_SOUND_CLIP_EQUIP_PLATE);
	g_assert_cmpuint(count_clip(fx.heard, LF_SOUND_CLIP_EQUIP_PLATE), ==, sways.count);
	g_assert_cmpuint(lf_footsteps_get_sway_count(footsteps), ==, sways.count);

	/* standing still: no sway */
	sways.count = 0;
	run(&fx, 300);
	g_assert_cmpuint(sways.count, ==, 0);

	fx_teardown(&fx);
}

/* ---------------------------------------------------------------- */
/* Better Ambience                                                    */
/* ---------------------------------------------------------------- */

/* the zone and the preset of every space */
static void
test_reverb_zones(void)
{
	Fx fx;
	LfBetterAmbience *ambience;
	const LfLocationSummary *summary;
	LfReverbZone expected;

	/* the preset law */
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_DUNGEON, LF_REVERB_LEVEL_OFF), ==,
	                LRG_REVERB_PRESET_OFF);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_DUNGEON, LF_REVERB_LEVEL_LOW), ==,
	                LRG_REVERB_PRESET_CAVE);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_DUNGEON, LF_REVERB_LEVEL_MEDIUM), ==,
	                LRG_REVERB_PRESET_STONE_ROOM);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_DUNGEON, LF_REVERB_LEVEL_HIGH), ==,
	                LRG_REVERB_PRESET_QUARRY);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_CAVE, LF_REVERB_LEVEL_MEDIUM), ==,
	                LRG_REVERB_PRESET_CAVE);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_HALL, LF_REVERB_LEVEL_HIGH), ==,
	                LRG_REVERB_PRESET_HALL);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_ROOM, LF_REVERB_LEVEL_LOW), ==,
	                LRG_REVERB_PRESET_ROOM);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_ROOM, LF_REVERB_LEVEL_HIGH), ==,
	                LRG_REVERB_PRESET_STONE_ROOM);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_UNDERWATER, LF_REVERB_LEVEL_LOW), ==,
	                LRG_REVERB_PRESET_UNDERWATER);
	g_assert_cmpint(lf_reverb_zone_get_preset(LF_REVERB_ZONE_NONE, LF_REVERB_LEVEL_HIGH), ==,
	                LRG_REVERB_PRESET_OFF);

	fx_setup(&fx);
	ambience = lf_better_ambience_get_for_session(fx.session);
	g_assert_nonnull(ambience);
	g_assert_cmpuint(lrg_audio_effect_chain_get_count(lf_better_ambience_get_effects(ambience)), ==, 2);

	/* no space: the open air */
	g_assert_cmpint(lf_better_ambience_select_zone(fx.session), ==, LF_REVERB_ZONE_NONE);

	/* the town outside: nothing; off by default everywhere */
	start_game(&fx, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	run(&fx, 2);
	g_assert_cmpint(lf_better_ambience_get_zone(ambience), ==, LF_REVERB_ZONE_NONE);
	g_assert_false(lrg_audio_effect_get_enabled(LRG_AUDIO_EFFECT(lf_better_ambience_get_reverb(ambience))));

	/* the tavern: a room */
	g_object_set(fx.world.config, "audio-reverb", LF_REVERB_LEVEL_HIGH, NULL);
	enter_tavern(&fx);
	run(&fx, 2);
	g_assert_cmpint(lf_better_ambience_get_zone(ambience), ==, LF_REVERB_ZONE_ROOM);
	g_assert_cmpint(lrg_reverb_get_preset(lf_better_ambience_get_reverb(ambience)), ==,
	                LRG_REVERB_PRESET_STONE_ROOM);
	g_assert_true(lrg_audio_effect_get_enabled(LRG_AUDIO_EFFECT(lf_better_ambience_get_reverb(ambience))));

	/* the dungeon: by its type */
	g_object_set(fx.world.config, "audio-reverb", LF_REVERB_LEVEL_MEDIUM, NULL);
	start_game(&fx, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);
	run(&fx, 2);
	summary = lf_location_get_summary(lf_world_get_location(lf_session_get_world(fx.session)));
	switch (summary->dungeon_type) {
	case LF_DUNGEON_TYPE_NATURAL_CAVE:
	case LF_DUNGEON_TYPE_MINE:
	case LF_DUNGEON_TYPE_VOLCANIC_CAVES:
	case LF_DUNGEON_TYPE_HARPY_NEST:
	case LF_DUNGEON_TYPE_SPIDER_NEST:
	case LF_DUNGEON_TYPE_SCORPION_NEST:
	case LF_DUNGEON_TYPE_DRAGONS_DEN:
		expected = LF_REVERB_ZONE_CAVE;
		break;
	default:
		expected = LF_REVERB_ZONE_DUNGEON;
		break;
	}
	if (lf_music_get_environment(fx.session) == LF_MUSIC_ENVIRONMENT_CASTLE)
		expected = LF_REVERB_ZONE_HALL;
	g_assert_cmpint(lf_better_ambience_get_zone(ambience), ==, expected);
	g_assert_cmpint(lrg_reverb_get_preset(lf_better_ambience_get_reverb(ambience)), ==,
	                lf_reverb_zone_get_preset(expected, LF_REVERB_LEVEL_MEDIUM));

	/* off again: the reverb stops */
	g_object_set(fx.world.config, "audio-reverb", LF_REVERB_LEVEL_OFF, NULL);
	run(&fx, 1);
	g_assert_false(lrg_audio_effect_get_enabled(LRG_AUDIO_EFFECT(lf_better_ambience_get_reverb(ambience))));

	/* headless: the effects cannot go on a mix */
	g_assert_false(lf_better_ambience_attach_mix(ambience));
	lf_better_ambience_detach_mix(ambience);

	fx_teardown(&fx);
}

/* the head under water: the low-pass closes, the room is underwater */
static void
test_low_pass(void)
{
	Fx fx;
	LfBetterAmbience *ambience;
	g_autoptr(LfWater) water = NULL;
	g_autofree gfloat *buzz = NULL;
	LrgLowPass *low_pass;
	gfloat feet[3];
	gdouble peak;
	guint i;

	fx_setup(&fx);
	ambience = lf_better_ambience_get_for_session(fx.session);
	low_pass = lf_better_ambience_get_low_pass(ambience);
	g_object_set(fx.world.config, "audio-low-pass", TRUE, "audio-reverb", LF_REVERB_LEVEL_LOW, NULL);
	into_dungeon(&fx);
	g_assert_false(lf_better_ambience_is_underwater(fx.session));
	g_assert_cmpfloat(lrg_low_pass_get_cutoff(low_pass), ==, LRG_LOW_PASS_OPEN);

	/* deep water over the player */
	lf_session_get_player_position(fx.session, feet);
	water = lf_water_new();
	lf_water_add_region(water, feet[0] - 50.0f, feet[2] - 50.0f, feet[0] + 50.0f, feet[2] + 50.0f,
	                    feet[1] + 20.0f, LF_WATER_LEVEL_NONE);
	lf_player_motor_set_water(lf_session_get_player_motor(fx.session), water);
	run(&fx, 30);
	g_assert_cmpint(lf_player_motor_get_water_depth(lf_session_get_player_motor(fx.session)), ==,
	                LF_WATER_DEPTH_SUBMERGED);
	g_assert_true(lf_better_ambience_is_underwater(fx.session));
	g_assert_cmpint(lf_better_ambience_get_zone(ambience), ==, LF_REVERB_ZONE_UNDERWATER);
	g_assert_cmpfloat(lrg_low_pass_get_cutoff(low_pass), ==, LF_BETTER_AMBIENCE_UNDERWATER_CUTOFF);
	g_assert_cmpint(lrg_reverb_get_preset(lf_better_ambience_get_reverb(ambience)), ==,
	                LRG_REVERB_PRESET_UNDERWATER);

	/* a bright buzz through the mix's effects comes out muffled */
	lrg_reverb_set_wet(lf_better_ambience_get_reverb(ambience), 0.0f);
	buzz = g_new(gfloat, 2 * 48000);
	for (i = 0; i < 48000; i++) {
		buzz[2 * i] = (i % 8) < 4 ? 0.5f : -0.5f;
		buzz[2 * i + 1] = buzz[2 * i];
	}
	lrg_audio_effect_chain_process(lf_better_ambience_get_effects(ambience), buzz, 48000, 2, 48000);
	peak = 0.0;
	for (i = 24000; i < 48000; i++)
		peak = MAX(peak, fabs((gdouble)buzz[2 * i]));
	g_assert_cmpfloat(peak, <, 0.1);

	/* the option off: open even under water */
	g_object_set(fx.world.config, "audio-low-pass", FALSE, NULL);
	run(&fx, 1);
	g_assert_cmpfloat(lrg_low_pass_get_cutoff(low_pass), ==, LRG_LOW_PASS_OPEN);

	/* out of the water: open, the dungeon's room again */
	g_object_set(fx.world.config, "audio-low-pass", TRUE, NULL);
	lf_player_motor_set_water(lf_session_get_player_motor(fx.session), NULL);
	run(&fx, 30);
	g_assert_false(lf_better_ambience_is_underwater(fx.session));
	g_assert_cmpfloat(lrg_low_pass_get_cutoff(low_pass), ==, LRG_LOW_PASS_OPEN);
	g_assert_cmpint(lf_better_ambience_get_zone(ambience), !=, LF_REVERB_ZONE_UNDERWATER);

	fx_teardown(&fx);
}

/* a fog per dungeon, its own every time, none outside or off */
static void
test_dungeon_fog(void)
{
	Fx fx;
	LfBetterAmbience *ambience;
	LfDungeonFog a;
	LfDungeonFog b;
	LfDungeonFog c;
	LfFogSettings fog;
	guint i;

	lf_better_ambience_compute_fog("Castle Test", 1.0f, &a);
	lf_better_ambience_compute_fog("Castle Test", 1.0f, &b);
	lf_better_ambience_compute_fog("The Crypt of Hearthfire", 1.0f, &c);
	g_assert_true(memcmp(&a, &b, sizeof(a)) == 0);
	g_assert_true(memcmp(&a, &c, sizeof(a)) != 0);
	for (i = 0; i < 3; i++) {
		g_assert_cmpfloat(a.rgb[i], >=, 0.0f);
		g_assert_cmpfloat(a.rgb[i], <=, 1.0f);
	}
	g_assert_cmpfloat(a.start, >=, LF_BETTER_AMBIENCE_FOG_MIN_START);
	g_assert_cmpfloat(a.start, <=, LF_BETTER_AMBIENCE_FOG_MAX_START);
	g_assert_cmpfloat(a.end - a.start, >=, LF_BETTER_AMBIENCE_FOG_MIN_DISTANCE);
	g_assert_cmpfloat(a.end - a.start, <=, LF_BETTER_AMBIENCE_FOG_MAX_DISTANCE);
	lf_better_ambience_compute_fog("Castle Test", 0.5f, &b);
	g_assert_cmpfloat_with_epsilon(b.rgb[0], a.rgb[0] * 0.5f, EPS);

	fx_setup(&fx);
	ambience = lf_better_ambience_get_for_session(fx.session);
	start_game(&fx, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);
	run(&fx, 2);
	/* off by default: the classic dungeon fog */
	g_assert_false(lf_better_ambience_get_dungeon_fog(ambience, NULL));
	g_assert_false(lf_lighting_get_fog_override(lf_session_get_lighting(fx.session), NULL));

	g_object_set(fx.world.config, "audio-dungeon-fog", TRUE, NULL);
	run(&fx, 2);
	if (lf_music_get_environment(fx.session) != LF_MUSIC_ENVIRONMENT_CASTLE) {
		g_assert_true(lf_better_ambience_get_dungeon_fog(ambience, &b));
		lf_better_ambience_compute_fog(LF_TS_DUNGEON_NAME, 1.0f, &a);
		g_assert_true(memcmp(&a, &b, sizeof(a)) == 0);
		g_assert_true(lf_lighting_get_fog_override(lf_session_get_lighting(fx.session), &fog));
		g_assert_true(fog.enabled);
		g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_LINEAR);
		g_assert_cmpfloat(fog.start, ==, a.start);
		g_assert_cmpfloat(fog.end, ==, a.end);
		g_assert_true(lf_lighting_get_fog(lf_session_get_lighting(fx.session), &fog));
		g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_LINEAR);
		g_assert_cmpfloat(fog.end, ==, a.end);
	} else {
		/* Better Ambience leaves castles alone */
		g_assert_false(lf_better_ambience_get_dungeon_fog(ambience, NULL));
	}

	/* outside: gone */
	start_game(&fx, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	run(&fx, 2);
	g_assert_false(lf_better_ambience_get_dungeon_fog(ambience, NULL));
	g_assert_false(lf_lighting_get_fog_override(lf_session_get_lighting(fx.session), NULL));

	fx_teardown(&fx);
}

/* ---------------------------------------------------------------- */
/* sound beds                                                         */
/* ---------------------------------------------------------------- */

static void
test_sound_bed_levels(void)
{
	Fx fx;
	LfSoundBedLevels levels;
	g_autoptr(LfRandom) random = lf_random_new(1);
	LfTables *tables;

	fx_setup(&fx);
	tables = lf_session_get_tables(fx.session);
	g_assert_cmpfloat_with_epsilon(lf_sound_beds_wind_for_weather(tables, LF_WEATHER_TYPE_SUNNY), 0.2f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_sound_beds_wind_for_weather(tables, LF_WEATHER_TYPE_THUNDER), 0.9f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_sound_beds_wind_for_weather(NULL, LF_WEATHER_TYPE_THUNDER), 0.2f, EPS);

	/* no space: silence */
	lf_sound_beds_compute_levels(fx.session, 0.5f, &levels);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_WIND], ==, 0.0f);

	/* outside, by day in town: the wind at its strength, the crowd */
	start_game(&fx, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	lf_world_time_set(lf_session_get_world_time(fx.session), 405, 5, 1, 12, 0, 0);
	lf_weather_set_weather(lf_session_get_weather(fx.session), LF_WEATHER_TYPE_SUNNY, random);
	lf_sound_beds_compute_levels(fx.session, 0.8f, &levels);
	g_assert_false(levels.muffled);
	g_assert_cmpfloat_with_epsilon(levels.wind, 0.8f, EPS);
	g_assert_cmpfloat_with_epsilon(levels.group[LF_SOUND_BED_GROUP_WIND], 0.8f, EPS);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_RAIN], ==, 0.0f);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_DUNGEON_DRIPS], ==, 0.0f);
	if (lf_music_get_environment(fx.session) == LF_MUSIC_ENVIRONMENT_CITY) {
		g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_TOWN], ==, 1.0f);
		g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_FOREST_DAY], ==, 0.0f);
	} else {
		g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_FOREST_DAY], ==, 1.0f);
	}
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_FOREST_NIGHT], ==, 0.0f);

	/* a storm without a daily wind: the weather's wind, loud rain, no birds */
	lf_weather_set_weather(lf_session_get_weather(fx.session), LF_WEATHER_TYPE_THUNDER, random);
	lf_sound_beds_compute_levels(fx.session, -1.0f, &levels);
	g_assert_cmpfloat_with_epsilon(levels.group[LF_SOUND_BED_GROUP_WIND], 0.9f, EPS);
	g_assert_cmpfloat_with_epsilon(levels.group[LF_SOUND_BED_GROUP_RAIN], 1.0f, EPS);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_FOREST_DAY], ==, 0.0f);

	/* a clear summer night: crickets */
	lf_weather_set_weather(lf_session_get_weather(fx.session), LF_WEATHER_TYPE_CLOUDY, random);
	lf_world_time_set(lf_session_get_world_time(fx.session), 405, 5, 1, 23, 0, 0);
	lf_sound_beds_compute_levels(fx.session, -1.0f, &levels);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_FOREST_NIGHT], ==, 1.0f);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_TOWN], ==, 0.0f);
	g_assert_cmpfloat_with_epsilon(levels.group[LF_SOUND_BED_GROUP_WIND], 0.3f, EPS);

	/* indoors: the weather through the walls */
	lf_weather_set_weather(lf_session_get_weather(fx.session), LF_WEATHER_TYPE_RAIN, random);
	enter_tavern(&fx);
	lf_sound_beds_compute_levels(fx.session, 0.6f, &levels);
	g_assert_true(levels.muffled);
	g_assert_cmpfloat_with_epsilon(levels.group[LF_SOUND_BED_GROUP_WIND], 0.6f * 0.55f, EPS);
	g_assert_cmpfloat_with_epsilon(levels.group[LF_SOUND_BED_GROUP_RAIN], 0.7f * 0.55f, EPS);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_FOREST_NIGHT], ==, 0.0f);

	/* under ground: drips and the moan, nothing from outside */
	start_game(&fx, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);
	lf_sound_beds_compute_levels(fx.session, 1.0f, &levels);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_WIND], ==, 0.0f);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_RAIN], ==, 0.0f);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_DUNGEON_DRIPS], ==, 1.0f);
	g_assert_cmpfloat(levels.group[LF_SOUND_BED_GROUP_DUNGEON_WIND], ==, 1.0f);

	fx_teardown(&fx);
}

/* layers from loose files, fading to their levels; muffled indoors */
static void
test_sound_bed_layers(void)
{
	Fx fx;
	LfSoundBeds *beds;
	LrgSoundBed *outdoor;
	LrgSoundBed *local;
	LrgLowPass *muffle;
	g_autofree gfloat *frames = NULL;
	g_autoptr(LfRandom) random = lf_random_new(1);
	LfSoundBedLevels levels;
	gboolean sound;
	guint i;

	fx_setup(&fx);
	pack_add(&fx, "sound", "70");   /* the wind */
	pack_add(&fx, "Sound", "AmbientRaining");
	pack_add(&fx, "sound", "63");   /* a drip */
	fx_events(&fx);
	beds = lf_sound_beds_get_for_session(fx.session);
	g_assert_nonnull(beds);
	g_assert_cmpuint(lf_sound_beds_get_layer_count(beds), ==, 3);
	outdoor = lf_sound_beds_get_outdoor(beds);
	local = lf_sound_beds_get_local(beds);
	g_assert_true(lrg_sound_bed_has_layer(outdoor, "wind"));
	g_assert_true(lrg_sound_bed_has_layer(outdoor, "rain"));
	g_assert_true(lrg_sound_bed_has_layer(local, "drips-1"));
	g_assert_false(lrg_sound_bed_has_layer(local, "birds-1"));
	muffle = LRG_LOW_PASS(lrg_audio_effect_chain_get_effect(lrg_sound_bed_get_effects(outdoor), 0));
	g_assert_nonnull(muffle);

	start_game(&fx, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	lf_weather_set_weather(lf_session_get_weather(fx.session), LF_WEATHER_TYPE_SUNNY, random);

	/* off by default: silent */
	run(&fx, 2);
	g_assert_cmpfloat(lrg_sound_bed_get_level(outdoor, "wind"), ==, 0.0f);

	/* on, with a daily wind of 0.5: the wind bed at 0.7 x 0.5 */
	g_object_set(fx.world.config, "audio-sound-beds", TRUE, NULL);
	lf_sound_beds_set_wind_strength(beds, 0.5f);
	g_assert_cmpfloat(lf_sound_beds_get_wind_strength(beds), ==, 0.5f);
	run(&fx, 1);
	lf_sound_beds_get_levels(beds, &levels);
	g_assert_cmpfloat_with_epsilon(levels.wind, 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(lrg_sound_bed_get_level(outdoor, "wind"), 0.35f, EPS);
	g_assert_cmpfloat(lrg_sound_bed_get_level(outdoor, "rain"), ==, 0.0f);
	g_assert_cmpfloat(lrg_sound_bed_get_level(local, "drips-1"), ==, 0.0f);
	g_assert_cmpfloat(lrg_low_pass_get_cutoff(muffle), ==, LRG_LOW_PASS_OPEN);
	g_assert_cmpfloat_with_epsilon(lrg_sound_bed_get_volume(outdoor), 0.6f, EPS);

	/* the wind bed sounds when rendered */
	frames = g_new(gfloat, 2 * 4096);
	lrg_sound_bed_render(outdoor, frames, 4096);
	sound = FALSE;
	for (i = 0; i < 2 * 4096 && !sound; i++)
		sound = fabsf(frames[i]) > 1e-3f;
	g_assert_true(sound);

	/* rain, then the weather's own wind */
	lf_weather_set_weather(lf_session_get_weather(fx.session), LF_WEATHER_TYPE_THUNDER, random);
	lf_sound_beds_set_wind_strength(beds, -3.0f);
	g_assert_cmpfloat(lf_sound_beds_get_wind_strength(beds), <, 0.0f);
	run(&fx, 1);
	g_assert_cmpfloat_with_epsilon(lrg_sound_bed_get_level(outdoor, "wind"), 0.7f * 0.9f, EPS);
	g_assert_cmpfloat_with_epsilon(lrg_sound_bed_get_level(outdoor, "rain"), 0.8f, EPS);

	/* M14 integration (U14.2 x U14.6): with weather.wind the wind bed
	 * follows the atmosphere's daily wind, the one the flora sways in */
	g_object_set(fx.world.config, "weather-wind", TRUE, NULL);
	run(&fx, 1);
	{
		LfAtmosphere *atmosphere;
		gfloat daily;

		atmosphere = lf_atmosphere_get_for_session(fx.session);
		g_assert_nonnull(atmosphere);
		daily = -1.0f;
		lf_atmosphere_get_wind(atmosphere,
		                       (gint64)(lf_world_time_to_classic(lf_session_get_world_time(fx.session)) / 1440u),
		                       NULL, NULL, &daily);
		g_assert_cmpfloat(daily, >=, 0.0f);
		lf_sound_beds_get_levels(beds, &levels);
		g_assert_cmpfloat_with_epsilon(levels.wind, daily, EPS);
		g_assert_cmpfloat_with_epsilon(lrg_sound_bed_get_level(outdoor, "wind"), 0.7f * daily, EPS);
	}
	g_object_set(fx.world.config, "weather-wind", FALSE, NULL);
	run(&fx, 1);
	g_assert_cmpfloat_with_epsilon(lrg_sound_bed_get_level(outdoor, "wind"), 0.7f * 0.9f, EPS);

	/* indoors: muffled and quieter */
	enter_tavern(&fx);
	run(&fx, 1);
	g_assert_cmpfloat(lrg_low_pass_get_cutoff(muffle), ==, 500.0f);
	g_assert_cmpfloat_with_epsilon(lrg_sound_bed_get_level(outdoor, "rain"), 0.8f * 0.55f, EPS);

	/* a dungeon: the drips, nothing from outside */
	start_game(&fx, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);
	run(&fx, 1);
	g_assert_cmpfloat(lrg_sound_bed_get_level(outdoor, "wind"), ==, 0.0f);
	g_assert_cmpfloat_with_epsilon(lrg_sound_bed_get_level(local, "drips-1"), 0.5f, EPS);

	/* off: everything fades out */
	g_object_set(fx.world.config, "audio-sound-beds", FALSE, NULL);
	run(&fx, 1);
	g_assert_cmpfloat(lrg_sound_bed_get_level(local, "drips-1"), ==, 0.0f);

	/* headless: no streams */
	g_assert_false(lrg_sound_bed_has_stream(outdoor));
	lf_sound_beds_stop(beds);

	fx_teardown(&fx);
}

/* ---------------------------------------------------------------- */
/* MIDI out                                                           */
/* ---------------------------------------------------------------- */

static void
test_midi_out(void)
{
	static const gchar * const names[] = { "00.HMI", "01.HMI", "02.HMI", "03.HMI" };
	Fx fx;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMusicPlayer) player = NULL;
	g_autoptr(LrgMidiOutputBuffer) sink = NULL;
	g_autoptr(GBytes) sf2 = NULL;
	g_autoptr(GBytes) bsa = NULL;
	g_autofree gchar *sf2_path = NULL;
	g_autofree gchar *bsa_path = NULL;
	gboolean scaled;
	guint i;

	fx_setup(&fx);
	sf2 = lf_tm4_sf2();
	sf2_path = g_build_filename(fx.world.root, "test.sf2", NULL);
	write_bytes(sf2_path, sf2);
	bsa = lf_tm4_midi_bsa_named(G_N_ELEMENTS(names), names, TRUE);
	bsa_path = g_build_filename(fx.world.arena2, "MIDI.BSA", NULL);
	write_bytes(bsa_path, bsa);
	g_object_set(fx.world.config, "audio-soundfont", sf2_path, "audio-music-volume", 0.5,
	             "audio-master-volume", 1.0, NULL);

	/* audio.midi-out unset: the synthesizer, no output, no error */
	g_assert_null(lf_music_player_open_midi_output(fx.world.config, &error));
	g_assert_no_error(error);
	g_object_set(fx.world.config, "audio-midi-out", "", NULL);
	g_assert_null(lf_music_player_open_midi_output(fx.world.config, &error));
	g_assert_no_error(error);

	player = lf_music_player_new_full(fx.world.config, fx.world.vfs, FALSE, &error);
	g_assert_no_error(error);
	g_assert_null(lf_music_player_get_midi_output(player));

	/* the song plays on the synthesizer, then moves to the sink */
	g_assert_true(lf_music_player_play(player, "01.HMI", &error));
	g_assert_no_error(error);
	lf_music_player_update(player, 0.5);
	sink = lrg_midi_output_buffer_new();
	lf_music_player_set_midi_output(player, LRG_MIDI_OUTPUT(sink));
	g_assert_true(lf_music_player_get_midi_output(player) == LRG_MIDI_OUTPUT(sink));
	g_assert_true(lf_music_player_is_playing(player));
	g_assert_cmpstr(lf_music_player_get_song(player), ==, "01.HMI");

	/* ten seconds of frames: the song's notes and controllers go out
	 * (one frame more: ten seconds are a whole number of loops) */
	for (i = 0; i < 601; i++) {
		lrg_midi_output_buffer_set_clock(sink, (gdouble)i / 60.0);
		lf_music_player_update(player, 1.0 / 60.0);
	}
	g_assert_true(lf_music_player_is_playing(player));
	g_assert_cmpuint(lrg_midi_output_buffer_count_status(sink, 0x90), >, 4);
	g_assert_cmpuint(lrg_midi_output_buffer_count_status(sink, 0x80), >, 0);
	g_assert_cmpfloat(lf_music_player_get_position(player), >, 0.0);

	/* a volume change (0.5 -> 0.25) resends every used channel's CC 7,
	 * scaled from the General MIDI default of 100 */
	g_object_set(fx.world.config, "audio-music-volume", 0.25, NULL);
	i = lrg_midi_output_buffer_get_count(sink);
	lf_music_player_update(player, 1.0 / 60.0);
	scaled = FALSE;
	for (; i < lrg_midi_output_buffer_get_count(sink); i++) {
		guint8 status;
		guint8 control;
		guint8 value;

		lrg_midi_output_buffer_get_message(sink, i, &status, &control, &value, NULL);
		if ((status & 0xF0) == 0xB0 && control == 7) {
			g_assert_cmpuint(value, ==, 25);
			scaled = TRUE;
		}
	}
	g_assert_true(scaled);

	/* another song: no crossfade, the old notes are silenced first */
	i = lrg_midi_output_buffer_get_flush_count(sink);
	g_assert_true(lf_music_player_play(player, "02.HMI", &error));
	g_assert_cmpuint(lrg_midi_output_buffer_get_flush_count(sink), ==, i + 1);
	lf_music_player_stop(player);
	g_assert_false(lf_music_player_is_playing(player));
	g_assert_cmpuint(lrg_midi_output_buffer_get_flush_count(sink), ==, i + 2);

	/* back to the synthesizer */
	g_assert_true(lf_music_player_play(player, "03.HMI", &error));
	lf_music_player_set_midi_output(player, NULL);
	g_assert_null(lf_music_player_get_midi_output(player));
	lf_music_player_update(player, 0.5);
	g_assert_true(lf_music_player_is_playing(player));
	g_assert_cmpstr(lf_music_player_get_song(player), ==, "03.HMI");

	g_clear_object(&player);
	fx_teardown(&fx);
}

gint
main(
	gint   argc,
	gchar *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/immersive-audio/surface-law", test_surface_law);
	g_test_add_func("/immersive-audio/footsteps/stride", test_footsteps_stride);
	g_test_add_func("/immersive-audio/footsteps/armour", test_footsteps_armour);
	g_test_add_func("/immersive-audio/footsteps/pack", test_footsteps_pack);
	g_test_add_func("/immersive-audio/footsteps/generated", test_footsteps_generated);
	g_test_add_func("/immersive-audio/armor-sway", test_armor_sway);
	g_test_add_func("/immersive-audio/better-ambience/reverb-zones", test_reverb_zones);
	g_test_add_func("/immersive-audio/better-ambience/low-pass", test_low_pass);
	g_test_add_func("/immersive-audio/better-ambience/dungeon-fog", test_dungeon_fog);
	g_test_add_func("/immersive-audio/sound-beds/levels", test_sound_bed_levels);
	g_test_add_func("/immersive-audio/sound-beds/layers", test_sound_bed_layers);
	g_test_add_func("/immersive-audio/midi-out", test_midi_out);

	return g_test_run();
}
