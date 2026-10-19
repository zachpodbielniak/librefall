/*
 * test-occlusion.c - sounds behind walls (gaps G8, U14.6)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a collision world of two parallel walls counts the surfaces
 * between a listener and an emitter (none, one, two, never more than the
 * cap, door-like objects without geometry do not count); the muffling
 * filter removes a 6 kHz tone and keeps a 150 Hz one; the option exists
 * and defaults off.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "audio/lf-audio-muffle-private.h"
#include "physics/lf-physics-private.h"

/* a wall at x = @x spanning y 0 .. 4 and z -4 .. 4 */
static void
add_wall(
	LfCollisionGeometry *geometry,
	gfloat               x
){
	gfloat a[3] = { x, 0.0f, -4.0f };
	gfloat b[3] = { x, 0.0f, 4.0f };
	gfloat c[3] = { x, 4.0f, 4.0f };
	gfloat d[3] = { x, 4.0f, -4.0f };

	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
}

static void
test_count_walls(void)
{
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfCollisionGeometry) geometry = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	gfloat listener[3] = { 0.0f, 1.6f, 0.0f };
	gfloat clear[3] = { -6.0f, 1.6f, 0.0f };
	gfloat one[3] = { 6.0f, 1.6f, 0.0f };
	gfloat two[3] = { 14.0f, 1.6f, 0.0f };
	gfloat above[3] = { 14.0f, 30.0f, 0.0f };

	add_wall(geometry, 3.0f);
	add_wall(geometry, 10.0f);
	g_assert_true(lf_collision_world_set_static(world, geometry, &error));
	g_assert_no_error(error);

	g_assert_cmpuint(lf_collision_world_count_walls(world, listener, clear, 2), ==, 0);
	g_assert_cmpuint(lf_collision_world_count_walls(world, listener, one, 2), ==, 1);
	g_assert_cmpuint(lf_collision_world_count_walls(world, listener, two, 2), ==, 2);
	/* the cap */
	g_assert_cmpuint(lf_collision_world_count_walls(world, listener, two, 1), ==, 1);
	g_assert_cmpuint(lf_collision_world_count_walls(world, listener, two, 0), ==, 0);
	/* over the walls (4 m high) the way is open */
	g_assert_cmpuint(lf_collision_world_count_walls(world, listener, above, 2), ==, 0);
	/* a zero-length segment crosses nothing */
	g_assert_cmpuint(lf_collision_world_count_walls(world, listener, listener, 2), ==, 0);
}

/* a tone's amplitude: the RMS of the samples after the first @skip frames */
static gfloat
rms_of(
	LrgWaveData *wave,
	gsize        skip
){
	g_autofree gfloat *samples = NULL;
	gsize count;
	gdouble sum;
	gsize i;

	samples = lrg_wave_data_get_samples(wave, &count);
	g_assert_nonnull(samples);
	sum = 0.0;
	for (i = skip; i < count; i++)
		sum += (gdouble)samples[i] * (gdouble)samples[i];
	return (gfloat)sqrt(sum / (gdouble)(count - skip));
}

static LrgWaveData *
tone(gfloat hz)
{
	enum { RATE = 22050, FRAMES = 11025 };
	g_autofree gfloat *samples = NULL;
	LrgWaveData *wave;
	guint i;

	samples = g_new(gfloat, FRAMES);
	for (i = 0; i < FRAMES; i++)
		samples[i] = 0.5f * sinf(2.0f * (gfloat)G_PI * hz * (gfloat)i / (gfloat)RATE);
	wave = lrg_wave_data_new_from_samples(RATE, 32, 1, (const guint8 *)samples,
	                                      FRAMES * sizeof(gfloat));
	g_assert_nonnull(wave);
	return wave;
}

static void
test_muffle(void)
{
	g_autoptr(LrgWaveData) low = tone(150.0f);
	g_autoptr(LrgWaveData) high = tone(6000.0f);
	g_autoptr(LrgWaveData) low_out = NULL;
	g_autoptr(LrgWaveData) high_out = NULL;
	g_autoptr(GError) error = NULL;
	gfloat low_in;
	gfloat high_in;

	low_in = rms_of(low, 2000);
	high_in = rms_of(high, 2000);
	low_out = lf_audio_muffle_wave(low, 900.0f, &error);
	g_assert_no_error(error);
	high_out = lf_audio_muffle_wave(high, 900.0f, &error);
	g_assert_no_error(error);
	g_assert_nonnull(low_out);
	g_assert_nonnull(high_out);

	/* the clip's shape survives */
	g_assert_cmpuint(lrg_wave_data_get_sample_rate(low_out), ==, 22050);
	g_assert_cmpuint(lrg_wave_data_get_channels(low_out), ==, 1);
	g_assert_cmpuint(lrg_wave_data_get_frame_count(low_out), ==, lrg_wave_data_get_frame_count(low));

	/* a 150 Hz tone passes (within 3 dB), a 6 kHz tone is cut to a tenth or less */
	g_assert_cmpfloat(rms_of(low_out, 2000), >, low_in * 0.7f);
	g_assert_cmpfloat(rms_of(high_out, 2000), <, high_in * 0.1f);

	/* a stronger muffle (lower cut-off) cuts the 150 Hz tone's neighbour more */
	{
		g_autoptr(LrgWaveData) mid = tone(800.0f);
		g_autoptr(LrgWaveData) one_wall = lf_audio_muffle_wave(mid, 900.0f, &error);
		g_autoptr(LrgWaveData) two_walls = lf_audio_muffle_wave(mid, 400.0f, &error);

		g_assert_cmpfloat(rms_of(two_walls, 2000), <, rms_of(one_wall, 2000));
	}
}

static void
test_option(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	gboolean on;

	on = TRUE;
	g_object_get(config, "audio-occlusion", &on, NULL);
	g_assert_false(on);
	g_object_set(config, "audio-occlusion", TRUE, NULL);
	g_object_get(config, "audio-occlusion", &on, NULL);
	g_assert_true(on);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/occlusion/count-walls", test_count_walls);
	g_test_add_func("/occlusion/muffle", test_muffle);
	g_test_add_func("/occlusion/option", test_option);
	return g_test_run();
}
