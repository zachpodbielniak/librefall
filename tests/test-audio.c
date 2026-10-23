/*
 * test-audio.c - sound library, sound effects and sound events (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.8.  A synthetic DAGGER.SND drives LfSoundLibrary (clips, ids,
 * durations, mod overrides); LfSfx runs without an audio device
 * (lf_sfx_new_full(..., FALSE)) so its volume and attenuation math is
 * checked without opening one; LfSoundEvents runs on real sessions of
 * the synthetic world (tests/fixtures/lf-test-session.h) and records
 * every LfSession::sound request.  The monster attract logic is driven
 * through its private per-enemy step so no enemy implementation is
 * needed; a real-enemy case runs once enemies can be built.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include "audio/lf-sound-events-private.h"
#include "audio/lf-ambience-private.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-interact.h"
#include "fixtures/lf-test-m3.h"

#define EPS (1e-4f)
#define TICK (1.0 / 60.0)

/* ---------------------------------------------------------------- */
/* fixtures                                                           */
/* ---------------------------------------------------------------- */

/* synthetic DAGGER.SND: ids and sample counts of its four records */
#define SND_CLIPS (4)
static const guint32 snd_ids[SND_CLIPS] = { 12, 300, 362, 53 };
static const gsize snd_sizes[SND_CLIPS] = { 11025, 0, 4, 2205 };

static GBytes *
build_snd(void)
{
	GBytes *records[SND_CLIPS];
	GBytes *snd;
	guint i;

	for (i = 0; i < SND_CLIPS; i++) {
		guint8 *samples;

		samples = (guint8 *)g_malloc(MAX(snd_sizes[i], (gsize)1));
		memset(samples, 0x80 + (gint)i, MAX(snd_sizes[i], (gsize)1));
		records[i] = g_bytes_new_take(samples, snd_sizes[i]);
	}
	snd = lf_tw_bsa_numbers(SND_CLIPS, snd_ids, records);
	for (i = 0; i < SND_CLIPS; i++)
		g_bytes_unref(records[i]);
	return snd;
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

/* writes the synthetic DAGGER.SND into @arena2 */
static void
install_snd(const gchar *arena2)
{
	g_autoptr(GBytes) snd = build_snd();
	g_autofree gchar *path = g_build_filename(arena2, "DAGGER.SND", NULL);

	write_bytes(path, snd);
}

/* a minimal PCM WAV image: @rate Hz, @bits, @channels, @samples bytes */
static GBytes *
make_wav(
	guint32 rate,
	guint16 bits,
	guint16 channels,
	guint32 data_size,
	guint16 format
){
	guint8 *wav;
	guint32 byte_rate;

	wav = (guint8 *)g_malloc0(44 + data_size);
	byte_rate = rate * channels * (bits / 8u);
	memcpy(wav, "RIFF", 4);
	wav[4] = (guint8)((36 + data_size) & 0xff);
	wav[5] = (guint8)(((36 + data_size) >> 8) & 0xff);
	wav[6] = (guint8)(((36 + data_size) >> 16) & 0xff);
	memcpy(wav + 8, "WAVEfmt ", 8);
	wav[16] = 16;
	wav[20] = (guint8)format;
	wav[22] = (guint8)channels;
	wav[24] = (guint8)(rate & 0xff);
	wav[25] = (guint8)((rate >> 8) & 0xff);
	wav[26] = (guint8)((rate >> 16) & 0xff);
	wav[28] = (guint8)(byte_rate & 0xff);
	wav[29] = (guint8)((byte_rate >> 8) & 0xff);
	wav[30] = (guint8)((byte_rate >> 16) & 0xff);
	wav[32] = (guint8)(channels * (bits / 8u));
	wav[34] = (guint8)bits;
	memcpy(wav + 36, "data", 4);
	wav[40] = (guint8)(data_size & 0xff);
	wav[41] = (guint8)((data_size >> 8) & 0xff);
	wav[42] = (guint8)((data_size >> 16) & 0xff);
	memset(wav + 44, 0x80, data_size);
	return g_bytes_new_take(wav, 44 + data_size);
}

/* one recorded LfSession::sound request */
typedef struct {
	gint     clip;
	gboolean positional;
	gfloat   position[3];
	gfloat   volume;
} Heard;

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
	/* the ambience plays at random times while the session ticks */
	if (lf_ambience_clip_is_ambient(clip))
		return;
	heard.clip = clip;
	heard.positional = positional;
	heard.position[0] = (gfloat)x;
	heard.position[1] = (gfloat)y;
	heard.position[2] = (gfloat)z;
	heard.volume = (gfloat)volume;
	g_array_append_val((GArray *)user_data, heard);
}

/* a session of the synthetic world with DAGGER.SND, its library and a log */
typedef struct {
	LfTsWorld       world;
	LfSession      *session;
	LfSoundLibrary *library;
	LfSoundEvents  *events;
	GArray         *heard;   /* Heard */
} EventsFixture;

static void
events_setup(
	EventsFixture *f,
	guint          seed
){
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&f->world);
	/* 0 keeps the configured seed (random) */
	if (seed != 0)
		g_object_set(f->world.config, "debug-seed", (gint)seed, NULL);
	install_snd(f->world.arena2);
	f->session = lf_ts_world_new_session(&f->world);
	f->library = lf_sound_library_new(f->world.vfs, &error);
	g_assert_no_error(error);
	f->heard = g_array_new(FALSE, TRUE, sizeof(Heard));
	g_signal_connect(f->session, "sound", G_CALLBACK(on_sound), f->heard);
	f->events = lf_sound_events_new(f->session, f->library);
}

static void
events_teardown(EventsFixture *f)
{
	g_clear_object(&f->events);
	g_clear_object(&f->session);
	g_clear_object(&f->library);
	g_array_unref(f->heard);
	lf_ts_world_teardown(&f->world);
}

/* starts the new game at @x, @y (the dungeon cell starts inside) */
static void
start_game(
	EventsFixture *f,
	gint           x,
	gint           y
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(f->world.config);
	options->cell_x = x;
	options->cell_y = y;
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
}

static guint
count_clip(
	GArray *heard,
	gint    clip
){
	guint i;
	guint n;

	n = 0;
	for (i = 0; i < heard->len; i++) {
		if (g_array_index(heard, Heard, i).clip == clip)
			n++;
	}
	return n;
}

/* emits a broadcast hook with int/double fields given as name, value pairs */
static void
emit_hook(
	LfSession   *session,
	LfHookPoint  point,
	const gchar *int_name,
	gint64       int_value,
	const gchar *double_name,
	gdouble      double_value
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(point);
	if (int_name != NULL)
		lf_hook_event_set_int(event, int_name, int_value);
	if (double_name != NULL)
		lf_hook_event_set_double(event, double_name, double_value);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
}

/* ---------------------------------------------------------------- */
/* clip names and WAV images                                          */
/* ---------------------------------------------------------------- */

static void
test_clip_names(void)
{
	g_assert_cmpstr(lf_sound_clip_get_name(LF_SOUND_CLIP_NORMAL_DOOR_OPEN), ==, "normal-door-open");
	g_assert_cmpstr(lf_sound_clip_get_name(LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1), ==,
	                "player-footstep-stone1");
	g_assert_cmpstr(lf_sound_clip_get_name(LF_SOUND_CLIP_SWING_MEDIUM_PITCH), ==, "swing-medium-pitch");
	g_assert_cmpstr(lf_sound_clip_get_name(0), ==, "spooky-high");
	g_assert_null(lf_sound_clip_get_name(-1));
	g_assert_null(lf_sound_clip_get_name(100000));

	g_assert_cmpint(lf_sound_clip_from_name("normal-door-open"), ==, LF_SOUND_CLIP_NORMAL_DOOR_OPEN);
	g_assert_cmpint(lf_sound_clip_from_name("NormalDoorOpen"), ==, LF_SOUND_CLIP_NORMAL_DOOR_OPEN);
	g_assert_cmpint(lf_sound_clip_from_name("NORMAL_DOOR_OPEN"), ==, LF_SOUND_CLIP_NORMAL_DOOR_OPEN);
	g_assert_cmpint(lf_sound_clip_from_name("hit1"), ==, LF_SOUND_CLIP_HIT1);
	g_assert_cmpint(lf_sound_clip_from_name("94"), ==, 94);
	g_assert_cmpint(lf_sound_clip_from_name("458"), ==, 458);
	g_assert_cmpint(lf_sound_clip_from_name("no-such-sound"), ==, LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_clip_from_name(""), ==, LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_clip_from_name("-4"), ==, LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_clip_from_name("12abc"), ==, LF_SOUND_CLIP_NONE);

	/* every named constant agrees with the table */
	g_assert_cmpint(lf_sound_clip_from_name("dungeon-door-open"), ==, LF_SOUND_CLIP_DUNGEON_DOOR_OPEN);
	g_assert_cmpint(lf_sound_clip_from_name("dungeon-door-close"), ==, LF_SOUND_CLIP_DUNGEON_DOOR_CLOSE);
	g_assert_cmpint(lf_sound_clip_from_name("normal-door-close"), ==, LF_SOUND_CLIP_NORMAL_DOOR_CLOSE);
	g_assert_cmpint(lf_sound_clip_from_name("fall-damage"), ==, LF_SOUND_CLIP_FALL_DAMAGE);
	g_assert_cmpint(lf_sound_clip_from_name("fall-hard"), ==, LF_SOUND_CLIP_FALL_HARD);
	g_assert_cmpint(lf_sound_clip_from_name("player-footstep-wood2"), ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD2);
	g_assert_cmpint(lf_sound_clip_from_name("player-footstep-snow1"), ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW1);
	g_assert_cmpint(lf_sound_clip_from_name("player-footstep-outside2"), ==,
	                LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE2);
	g_assert_cmpint(lf_sound_clip_from_name("breton-male-pain2"), ==, LF_SOUND_CLIP_BRETON_MALE_PAIN2);
	g_assert_cmpint(lf_sound_clip_from_name("nord-female-pain2"), ==, LF_SOUND_CLIP_NORD_FEMALE_PAIN2);
	g_assert_cmpint(lf_sound_clip_from_name("redguard-female-pain1"), ==, LF_SOUND_CLIP_REDGUARD_FEMALE_PAIN1);
	g_assert_cmpint(lf_sound_clip_from_name("dark-elf-female-pain1"), ==, LF_SOUND_CLIP_DARK_ELF_FEMALE_PAIN1);
	g_assert_cmpint(lf_sound_clip_from_name("gold-pieces"), ==, LF_SOUND_CLIP_GOLD_PIECES);
	g_assert_cmpint(lf_sound_clip_from_name("arena-fanfare-level-up"), ==, LF_SOUND_CLIP_ARENA_FANFARE_LEVEL_UP);
	g_assert_cmpint(lf_sound_clip_from_name("arrow-hit"), ==, LF_SOUND_CLIP_ARROW_HIT);
	g_assert_cmpint(lf_sound_clip_from_name("parry1"), ==, LF_SOUND_CLIP_PARRY1);
	g_assert_cmpint(lf_sound_clip_from_name("swing-low-pitch"), ==, LF_SOUND_CLIP_SWING_LOW_PITCH);
	g_assert_cmpint(lf_sound_clip_from_name("swing-high-pitch"), ==, LF_SOUND_CLIP_SWING_HIGH_PITCH);
	g_assert_cmpint(lf_sound_clip_from_name("equip-leather"), ==, LF_SOUND_CLIP_EQUIP_LEATHER);
	g_assert_cmpint(lf_sound_clip_from_name("equip-plate"), ==, LF_SOUND_CLIP_EQUIP_PLATE);
	g_assert_cmpint(lf_sound_clip_from_name("splash-large"), ==, LF_SOUND_CLIP_SPLASH_LARGE);
	g_assert_cmpint(lf_sound_clip_from_name("activate-lock-unlock"), ==, LF_SOUND_CLIP_ACTIVATE_LOCK_UNLOCK);
	g_assert_cmpint(lf_sound_clip_from_name("player-door-bash"), ==, LF_SOUND_CLIP_PLAYER_DOOR_BASH);
	g_assert_cmpint(lf_sound_clip_from_name("body-fall"), ==, LF_SOUND_CLIP_BODY_FALL);
}

static void
test_wav_duration(void)
{
	g_autoptr(GBytes) one_second = make_wav(11025, 8, 1, 11025, 1);
	g_autoptr(GBytes) stereo = make_wav(22050, 16, 2, 22050 * 4 / 2, 1);
	g_autoptr(GBytes) compressed = make_wav(11025, 8, 1, 100, 2);
	g_autoptr(GBytes) empty = make_wav(11025, 8, 1, 0, 1);
	g_autoptr(GBytes) garbage = g_bytes_new_static("RIFFxxxxWAVE", 12);
	g_autoptr(GBytes) nothing = g_bytes_new_static("", 0);
	g_autoptr(GBytes) truncated = NULL;

	g_assert_cmpfloat_with_epsilon(lf_sound_wav_get_duration(one_second), 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_sound_wav_get_duration(stereo), 0.5, 1e-9);
	g_assert_cmpfloat(lf_sound_wav_get_duration(compressed), ==, 0.0);
	g_assert_cmpfloat(lf_sound_wav_get_duration(empty), ==, 0.0);
	g_assert_cmpfloat(lf_sound_wav_get_duration(garbage), ==, 0.0);
	g_assert_cmpfloat(lf_sound_wav_get_duration(nothing), ==, 0.0);

	/* a data chunk longer than the image counts what is there */
	truncated = g_bytes_new_from_bytes(one_second, 0, 44 + 1000);
	g_assert_cmpfloat_with_epsilon(lf_sound_wav_get_duration(truncated), 1000.0 / 11025.0, 1e-9);
	g_clear_pointer(&truncated, g_bytes_unref);
	truncated = g_bytes_new_from_bytes(one_second, 0, 30);
	g_assert_cmpfloat(lf_sound_wav_get_duration(truncated), ==, 0.0);
}

/* ---------------------------------------------------------------- */
/* LfSoundLibrary                                                     */
/* ---------------------------------------------------------------- */

static gchar *
make_arena2(void)
{
	g_autoptr(GError) error = NULL;
	gchar *root;

	root = g_dir_make_tmp("lf-audio-XXXXXX", &error);
	g_assert_no_error(error);
	return root;
}

static void
remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	dir = g_dir_open(path, 0, NULL);
	if (dir != NULL) {
		while ((name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *child = g_build_filename(path, name, NULL);

			if (g_file_test(child, G_FILE_TEST_IS_DIR))
				remove_tree(child);
			else
				g_unlink(child);
		}
	}
	g_rmdir(path);
}

static void
test_library_load(void)
{
	g_autofree gchar *root = make_arena2();
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSoundLibrary) library = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GBytes) again = NULL;
	const guint8 *data;
	gsize size;

	/* lower case on disk: the VFS finds it in any case */
	{
		g_autoptr(GBytes) snd = build_snd();
		g_autofree gchar *path = g_build_filename(root, "dagger.snd", NULL);

		write_bytes(path, snd);
	}
	vfs = lf_vfs_new(root);
	library = lf_sound_library_new(vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(library);
	g_assert_cmpuint(lf_sound_library_get_count(library), ==, SND_CLIPS);
	g_assert_nonnull(lf_sound_library_get_snd_file(library));

	/* clip 0: one second of 8-bit mono 11025 Hz */
	wav = lf_sound_library_get_wav(library, 0, &error);
	g_assert_no_error(error);
	data = (const guint8 *)g_bytes_get_data(wav, &size);
	g_assert_cmpuint(size, ==, LF_SND_WAV_HEADER_SIZE + 11025);
	g_assert_cmpint(memcmp(data, "RIFF", 4), ==, 0);
	g_assert_cmpuint(data[LF_SND_WAV_HEADER_SIZE], ==, 0x80);
	g_assert_cmpfloat_with_epsilon(lf_sound_library_get_duration(library, 0), 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_sound_library_get_duration(library, 3), 0.2, 1e-9);

	/* cached: the same image again */
	again = lf_sound_library_get_wav(library, 0, &error);
	g_assert_true(again == wav);

	/* an empty record is a valid, silent image */
	g_clear_pointer(&again, g_bytes_unref);
	again = lf_sound_library_get_wav(library, 1, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(again), ==, LF_SND_WAV_HEADER_SIZE);
	g_assert_cmpfloat(lf_sound_library_get_duration(library, 1), ==, 0.0);

	/* out of range and negative */
	g_assert_null(lf_sound_library_get_wav(library, SND_CLIPS, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_sound_library_get_wav(library, -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpfloat(lf_sound_library_get_duration(library, 99), ==, 0.0);

	/* classic ids -> clips */
	g_assert_cmpint(lf_sound_library_get_clip_for_id(library, 362), ==, 2);
	g_assert_cmpint(lf_sound_library_get_clip_for_id(library, 12), ==, 0);
	g_assert_cmpint(lf_sound_library_get_clip_for_id(library, 99999), ==, LF_SOUND_CLIP_NONE);
	g_assert_false(lf_sound_library_has_override(library, 0));
	g_assert_false(lf_sound_library_has_override(library, -1));

	g_clear_object(&library);
	g_clear_object(&vfs);
	remove_tree(root);
}

static void
test_library_errors(void)
{
	g_autofree gchar *root = make_arena2();
	g_autofree gchar *path = g_build_filename(root, "DAGGER.SND", NULL);
	g_autoptr(LfVfs) vfs = lf_vfs_new(root);
	g_autoptr(LfSoundLibrary) library = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar *const garbage[] = { "", "x", "\xff\xff\xff\xff\x02\x01", NULL };
	guint i;

	/* missing: not found (the game is silent) */
	library = lf_sound_library_new(vfs, &error);
	g_assert_null(library);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* present but not a sound archive: invalid data, never a crash */
	for (i = 0; garbage[i] != NULL; i++) {
		g_assert_true(g_file_set_contents(path, garbage[i], (gssize)strlen(garbage[i]), NULL));
		library = lf_sound_library_new(vfs, &error);
		g_assert_null(library);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* every cut of a valid archive fails cleanly or loads */
	{
		g_autoptr(GBytes) good = build_snd();
		gsize size;
		gsize cut;

		size = g_bytes_get_size(good);
		for (cut = 0; cut < size; cut += 7) {
			g_autoptr(GBytes) part = g_bytes_new_from_bytes(good, 0, cut);
			g_autoptr(LfSoundLibrary) partial = NULL;
			g_autoptr(GError) local = NULL;

			write_bytes(path, part);
			partial = lf_sound_library_new(vfs, &local);
			if (partial == NULL)
				g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}

	g_clear_object(&vfs);
	remove_tree(root);
}

static void
test_library_overrides(void)
{
	g_autofree gchar *root = make_arena2();
	g_autofree gchar *mod = make_arena2();
	g_autofree gchar *sound_dir = g_build_filename(mod, "sound", NULL);
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSoundLibrary) library = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GBytes) half = make_wav(22050, 8, 1, 11025, 1);

	install_snd(root);
	vfs = lf_vfs_new(root);
	library = lf_sound_library_new(vfs, &error);
	g_assert_no_error(error);

	/* load clip 3 before the mod: cached */
	wav = lf_sound_library_get_wav(library, 3, &error);
	g_assert_cmpfloat_with_epsilon(lf_sound_wav_get_duration(wav), 0.2, 1e-9);
	g_clear_pointer(&wav, g_bytes_unref);

	g_assert_cmpint(g_mkdir_with_parents(sound_dir, 0755), ==, 0);
	{
		g_autofree gchar *good = g_build_filename(sound_dir, "3.wav", NULL);
		g_autofree gchar *bad = g_build_filename(sound_dir, "0.wav", NULL);
		g_autofree gchar *extra = g_build_filename(sound_dir, "500.wav", NULL);

		write_bytes(good, half);
		write_bytes(extra, half);
		g_assert_true(g_file_set_contents(bad, "not a wav", -1, NULL));
	}
	lf_vfs_add_overlay(vfs, mod, "test-mod");
	g_assert_true(lf_sound_library_has_override(library, 3));
	g_assert_false(lf_sound_library_has_override(library, 2));

	/* the cache still answers until it is cleared */
	wav = lf_sound_library_get_wav(library, 3, &error);
	g_assert_cmpfloat_with_epsilon(lf_sound_wav_get_duration(wav), 0.2, 1e-9);
	g_clear_pointer(&wav, g_bytes_unref);
	lf_sound_library_clear_cache(library);

	/* the override (0.5 s at 22050 Hz) replaces the clip */
	wav = lf_sound_library_get_wav(library, 3, &error);
	g_assert_no_error(error);
	g_assert_true(g_bytes_equal(wav, half));
	g_assert_cmpfloat_with_epsilon(lf_sound_library_get_duration(library, 3), 0.5, 1e-9);
	g_clear_pointer(&wav, g_bytes_unref);

	/* a mod may add clips past the end of DAGGER.SND */
	wav = lf_sound_library_get_wav(library, 500, &error);
	g_assert_no_error(error);
	g_assert_true(g_bytes_equal(wav, half));
	g_clear_pointer(&wav, g_bytes_unref);

	/* a broken override warns and keeps the original */
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*is not a PCM WAV file*");
	wav = lf_sound_library_get_wav(library, 0, &error);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(wav), ==, LF_SND_WAV_HEADER_SIZE + 11025);
	g_clear_pointer(&wav, g_bytes_unref);

	/* without the mod the originals come back */
	lf_vfs_remove_overlays(vfs, "test-mod");
	lf_sound_library_clear_cache(library);
	g_assert_false(lf_sound_library_has_override(library, 3));
	g_assert_cmpfloat_with_epsilon(lf_sound_library_get_duration(library, 3), 0.2, 1e-9);
	g_assert_null(lf_sound_library_get_wav(library, 500, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	g_clear_object(&library);
	g_clear_object(&vfs);
	remove_tree(root);
	remove_tree(mod);
}

/* ---------------------------------------------------------------- */
/* LfSfx without a device                                             */
/* ---------------------------------------------------------------- */

static void
test_sfx_headless(void)
{
	EventsFixture f;
	g_autoptr(LfSfx) sfx = NULL;
	gfloat ears[3] = { 0.0f, 1.7f, 0.0f };
	gfloat look[3] = { 0.0f, 0.0f, 1.0f };
	gfloat out[3];
	gfloat source[3];
	gfloat volume;
	gfloat pan;
	gint clip;
	gfloat held[3];
	gfloat mn;
	gfloat mx;
	gfloat roll;
	guint voice;
	gfloat loop_pos[3];

	events_setup(&f, 0);
	g_clear_object(&f.events);

	sfx = lf_sfx_new_full(f.world.config, f.library, FALSE);
	g_assert_false(lf_sfx_has_device(sfx));
	g_assert_true(lf_sfx_get_library(sfx) == f.library);
	g_assert_null(lf_sfx_get_events(sfx));
	g_assert_cmpuint(lf_sfx_get_voice_count(sfx), ==, 0);

	/* flat: request x sfx x master */
	g_object_set(f.world.config, "audio-sfx-volume", 0.5, "audio-master-volume", 0.8, NULL);
	volume = lf_sfx_compute(sfx, NULL, 1.0f, &pan);
	g_assert_cmpfloat_with_epsilon(volume, 0.4f, EPS);
	g_assert_cmpfloat(pan, ==, 0.0f);
	g_assert_cmpfloat_with_epsilon(lf_sfx_compute(sfx, NULL, 0.5f, NULL), 0.2f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_sfx_compute(sfx, NULL, 7.0f, NULL), 0.4f, EPS);
	g_assert_cmpfloat(lf_sfx_compute(sfx, NULL, -1.0f, NULL), ==, 0.0f);
	g_object_set(f.world.config, "audio-sfx-volume", 1.0, "audio-master-volume", 1.0, NULL);

	/* the listener */
	lf_sfx_set_listener(sfx, ears, look);
	lf_sfx_get_listener(sfx, out, NULL);
	g_assert_cmpfloat(out[1], ==, 1.7f);
	lf_sfx_get_listener(sfx, NULL, out);
	g_assert_cmpfloat(out[2], ==, 1.0f);

#ifdef LRG_AUDIO_HAS_POSITIONAL
	/* positional: linear between LF_SFX_MIN_DISTANCE and LF_SFX_MAX_DISTANCE */
	source[0] = 0.0f;
	source[1] = 1.7f;
	source[2] = LF_SFX_MIN_DISTANCE + (LF_SFX_MAX_DISTANCE - LF_SFX_MIN_DISTANCE) / 2.0f;
	volume = lf_sfx_compute(sfx, source, 1.0f, &pan);
	g_assert_cmpfloat_with_epsilon(volume, 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(pan, 0.0f, EPS);

	source[2] = LF_SFX_MAX_DISTANCE + 1.0f;
	g_assert_cmpfloat(lf_sfx_compute(sfx, source, 1.0f, NULL), ==, 0.0f);

	/* to the right of a listener looking along +Z is -X */
	source[0] = -5.0f;
	source[2] = 0.0f;
	volume = lf_sfx_compute(sfx, source, 1.0f, &pan);
	g_assert_cmpfloat_with_epsilon(pan, 1.0f, EPS);
	g_assert_cmpfloat(volume, <, 1.0f);
	source[0] = 5.0f;
	lf_sfx_compute(sfx, source, 1.0f, &pan);
	g_assert_cmpfloat_with_epsilon(pan, -1.0f, EPS);
#else
	source[0] = 5.0f;
	source[1] = 1.7f;
	source[2] = 0.0f;
#endif

	/* audio.positional-sfx off: everything is flat */
	g_object_set(f.world.config, "audio-positional-sfx", FALSE, NULL);
	volume = lf_sfx_compute(sfx, source, 1.0f, &pan);
	g_assert_cmpfloat_with_epsilon(volume, 1.0f, EPS);
	g_assert_cmpfloat(pan, ==, 0.0f);
	g_object_set(f.world.config, "audio-positional-sfx", TRUE, NULL);

	/* no device: nothing plays, nothing breaks */
	g_assert_false(lf_sfx_play(sfx, 0, NULL, 1.0f));
	g_assert_false(lf_sfx_play(sfx, -1, source, 1.0f));
	lf_sfx_update(sfx);
	lf_sfx_stop_all(sfx);

	/* a loop is remembered with no voice, and a frame that does not
	 * touch it drops it */
	loop_pos[0] = 4.0f;
	loop_pos[1] = 2.0f;
	loop_pos[2] = 1.0f;
	lf_sfx_loops_begin(sfx);
	g_assert_true(lf_sfx_loop_at(sfx, 42, 11, loop_pos, 1.0f, 500.0f, 1.0f, 1.0f));
	g_assert_true(lf_sfx_get_loop(sfx, 42, &clip, held, &mn, &mx, &roll, &voice));
	g_assert_cmpint(clip, ==, 11);
	g_assert_cmpfloat(held[0], ==, 4.0f);
	g_assert_cmpfloat(held[1], ==, 2.0f);
	g_assert_cmpfloat(held[2], ==, 1.0f);
	g_assert_cmpfloat(mn, ==, 1.0f);
	g_assert_cmpfloat(mx, ==, 500.0f);
	g_assert_cmpfloat(roll, ==, 1.0f);
	g_assert_cmpuint(voice, ==, 0);
	lf_sfx_loops_begin(sfx);
	lf_sfx_loops_end(sfx);
	g_assert_false(lf_sfx_get_loop(sfx, 42, NULL, NULL, NULL, NULL, NULL, NULL));

	/* attaching makes the events translator; requests reach the sfx */
	lf_sfx_attach_session(sfx, f.session);
	g_assert_nonnull(lf_sfx_get_events(sfx));
	g_assert_true(lf_sound_events_get_session(lf_sfx_get_events(sfx)) == f.session);
	lf_sfx_attach_session(sfx, f.session);
	lf_session_play_sound(f.session, 0, NULL, 1.0f);
	g_assert_cmpuint(f.heard->len, ==, 1);
	lf_sfx_attach_session(sfx, NULL);
	g_assert_null(lf_sfx_get_events(sfx));

	g_clear_object(&sfx);
	events_teardown(&f);
}

/* lf_sfx_new() on a machine without a device must be silent, not fail */
static void
test_sfx_device_optional(void)
{
	g_autofree gchar *root = make_arena2();
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSoundLibrary) library = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfSfx) sfx = NULL;
	g_autoptr(GError) error = NULL;

	if (g_strcmp0(g_getenv("LF_TEST_AUDIO_DEVICE"), "1") != 0) {
		g_test_skip("set LF_TEST_AUDIO_DEVICE=1 to open the audio device");
		remove_tree(root);
		return;
	}

	install_snd(root);
	vfs = lf_vfs_new(root);
	library = lf_sound_library_new(vfs, &error);
	g_assert_no_error(error);
	config = lf_config_new();
	/* checked, not heard */
	g_object_set(config, "audio-master-volume", 0.0, NULL);
	sfx = lf_sfx_new(config, library);
	if (!lf_sfx_has_device(sfx)) {
		g_assert_false(lf_sfx_play(sfx, 0, NULL, 1.0f));
	} else {
		/* silent at master volume 0: nothing starts */
		g_assert_false(lf_sfx_play(sfx, 0, NULL, 1.0f));
		g_object_set(config, "audio-master-volume", 0.01, NULL);
		g_assert_true(lf_sfx_play(sfx, 0, NULL, 1.0f));
		g_assert_true(lf_sfx_play(sfx, 0, NULL, 1.0f));
#ifdef LRG_AUDIO_HAS_POSITIONAL
		g_assert_cmpuint(lf_sfx_get_voice_count(sfx), ==, 2);
#endif
		/* an empty record cannot play and is not retried */
		g_assert_false(lf_sfx_play(sfx, 1, NULL, 1.0f));
		g_assert_false(lf_sfx_play(sfx, 1, NULL, 1.0f));
		g_assert_false(lf_sfx_play(sfx, 77, NULL, 1.0f));
		lf_sfx_stop_all(sfx);
		lf_sfx_update(sfx);
		g_assert_cmpuint(lf_sfx_get_voice_count(sfx), ==, 0);
	}
	g_clear_object(&sfx);
	g_clear_object(&library);
	g_clear_object(&vfs);
	remove_tree(root);
}

/* ---------------------------------------------------------------- */
/* LfSoundEvents                                                      */
/* ---------------------------------------------------------------- */

/* steps the session until @door stops moving (at most 10 s) */
static void
run_door(
	EventsFixture  *f,
	LfActionSystem *actions,
	LfSceneObject  *door
){
	guint i;

	lf_session_step(f->session, TICK);
	for (i = 0; i < 600 && lf_action_system_is_moving(actions, door); i++)
		lf_session_step(f->session, TICK);
	g_assert_false(lf_action_system_is_moving(actions, door));
}

static void
check_doors(
	EventsFixture *f,
	gint           open_clip,
	gint           close_clip
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GError) error = NULL;
	LfActionSystem *actions;
	LfSceneObject *door;
	gfloat where[3];
	Heard *heard;

	actions = lf_session_get_action_system(f->session);
	scene = lf_scene_new(lf_session_get_assets(f->session), lf_session_get_hooks(f->session));
	lf_ti_fill_scene(scene);
	lf_action_system_set_scene(actions, scene);
	door = lf_ti_object(scene, LF_TI_DOOR);
	lf_scene_object_get_position(door, where);

	/* a tick without movement is silent */
	lf_session_step(f->session, TICK);
	g_assert_cmpuint(count_clip(f->heard, open_clip), ==, 0);

	/* opening: one open sound at the door, when the swing starts */
	g_assert_true(lf_action_system_toggle_door(actions, door, &error));
	g_assert_no_error(error);
	lf_session_step(f->session, TICK);
	g_assert_cmpuint(count_clip(f->heard, open_clip), ==, 1);
	heard = &g_array_index(f->heard, Heard, f->heard->len - 1);
	g_assert_cmpint(heard->clip, ==, open_clip);
	g_assert_true(heard->positional);
	/* the door moved one tick before the scan saw it */
	g_assert_cmpfloat_with_epsilon(heard->position[0], where[0], 0.1f);
	g_assert_cmpfloat_with_epsilon(heard->position[2], where[2], 0.1f);
	run_door(f, actions, door);
	g_assert_true(lf_action_system_is_open(actions, door));
	g_assert_cmpuint(count_clip(f->heard, open_clip), ==, 1);
	g_assert_cmpuint(count_clip(f->heard, close_clip), ==, 0);

	/* closing: the close sound */
	g_assert_true(lf_action_system_toggle_door(actions, door, &error));
	run_door(f, actions, door);
	g_assert_cmpuint(count_clip(f->heard, close_clip), ==, 1);
	g_assert_cmpuint(count_clip(f->heard, open_clip), ==, 1);

	/* a locked door that refuses makes no door sound */
	g_assert_false(lf_action_system_toggle_door(actions, lf_ti_object(scene, LF_TI_LOCKED_DOOR), &error));
	g_clear_error(&error);
	lf_session_step(f->session, TICK);
	g_assert_cmpuint(count_clip(f->heard, open_clip), ==, 1);
}

static void
test_events_doors(void)
{
	EventsFixture f;

	events_setup(&f, 0);
	/* no space loaded: the normal (interior) door sounds */
	check_doors(&f, LF_SOUND_CLIP_NORMAL_DOOR_OPEN, LF_SOUND_CLIP_NORMAL_DOOR_CLOSE);
	events_teardown(&f);

	events_setup(&f, 0);
	start_game(&f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f.session)), ==, LF_SPACE_DUNGEON);
	check_doors(&f, LF_SOUND_CLIP_DUNGEON_DOOR_OPEN, LF_SOUND_CLIP_DUNGEON_DOOR_CLOSE);
	events_teardown(&f);
}

static void
test_events_actions(void)
{
	EventsFixture f;
	g_autoptr(LfHookEvent) event = NULL;
	Heard *heard;

	events_setup(&f, 0);

	/* sound id 362 is clip 2 of the synthetic DAGGER.SND */
	event = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);
	lf_hook_event_set_int(event, "index", 362);
	lf_hook_event_set_double(event, "x", 4.0);
	lf_hook_event_set_double(event, "y", 1.0);
	lf_hook_event_set_double(event, "z", -2.0);
	lf_hook_bus_emit(lf_session_get_hooks(f.session), event);
	g_assert_cmpuint(f.heard->len, ==, 1);
	heard = &g_array_index(f.heard, Heard, 0);
	g_assert_cmpint(heard->clip, ==, 2);
	g_assert_true(heard->positional);
	g_assert_cmpfloat(heard->position[0], ==, 4.0f);
	g_assert_cmpfloat(heard->position[2], ==, -2.0f);
	g_assert_cmpfloat(heard->volume, ==, 1.0f);

	/* no index, index 0, an id without a clip (text): silent */
	emit_hook(f.session, LF_HOOK_ACTION_TRIGGERED, NULL, 0, NULL, 0.0);
	emit_hook(f.session, LF_HOOK_ACTION_TRIGGERED, "index", 0, NULL, 0.0);
	emit_hook(f.session, LF_HOOK_ACTION_TRIGGERED, "index", 4242, NULL, 0.0);
	emit_hook(f.session, LF_HOOK_ACTION_TRIGGERED, "index", -3, NULL, 0.0);
	g_assert_cmpuint(f.heard->len, ==, 1);

	/* without a library action sounds are skipped */
	g_clear_object(&f.events);
	f.events = lf_sound_events_new(f.session, NULL);
	emit_hook(f.session, LF_HOOK_ACTION_TRIGGERED, "index", 362, NULL, 0.0);
	g_assert_cmpuint(f.heard->len, ==, 1);

	events_teardown(&f);
}

static void
test_events_landing(void)
{
	EventsFixture f;
	g_autoptr(LfHookEvent) event = NULL;
	gint first;
	gint second;

	events_setup(&f, 0);
	lf_sound_events_get_footstep_clips(f.events, &first, &second);

	/* the first landing after attaching is the arrival: silent */
	emit_hook(f.session, LF_HOOK_PLAYER_LANDED, "damage", 0, "fall-distance", 1.0);
	g_assert_cmpuint(f.heard->len, ==, 0);

	/* a short drop: a footstep, flat */
	emit_hook(f.session, LF_HOOK_PLAYER_LANDED, "damage", 0, "fall-distance", 1.0);
	g_assert_cmpuint(f.heard->len, ==, 1);
	g_assert_cmpint(g_array_index(f.heard, Heard, 0).clip, ==, first);
	g_assert_false(g_array_index(f.heard, Heard, 0).positional);
	g_assert_cmpfloat_with_epsilon(g_array_index(f.heard, Heard, 0).volume,
	                               LF_SOUND_EVENTS_FOOTSTEP_VOLUME, EPS);

	/* beyond half the damage threshold: hard fall */
	emit_hook(f.session, LF_HOOK_PLAYER_LANDED, "damage", 0, "fall-distance",
	          (gdouble)LF_PLAYER_MOTOR_FALL_DAMAGE_THRESHOLD * 0.6);
	g_assert_cmpint(g_array_index(f.heard, Heard, 1).clip, ==, LF_SOUND_CLIP_FALL_HARD);

	/* damage: the fall damage sound */
	event = lf_hook_event_new(LF_HOOK_PLAYER_LANDED);
	lf_hook_event_set_int(event, "damage", 3);
	lf_hook_event_set_double(event, "fall-distance", 9.0);
	lf_hook_bus_emit(lf_session_get_hooks(f.session), event);
	g_assert_cmpint(g_array_index(f.heard, Heard, 2).clip, ==, LF_SOUND_CLIP_FALL_DAMAGE);

	/* the next step alternates */
	emit_hook(f.session, LF_HOOK_PLAYER_LANDED, "damage", 0, "fall-distance", 0.5);
	g_assert_cmpint(g_array_index(f.heard, Heard, 3).clip, ==, second);

	/* a space change makes the next landing silent again */
	emit_hook(f.session, LF_HOOK_SPACE_CHANGED, NULL, 0, NULL, 0.0);
	emit_hook(f.session, LF_HOOK_PLAYER_LANDED, "damage", 0, "fall-distance", 0.5);
	g_assert_cmpuint(f.heard->len, ==, 4);

	events_teardown(&f);
}

/* a static floor quad (two triangles) at height @y around @x, @z */
static void
add_floor(
	LfSession *session,
	gfloat     x,
	gfloat     y,
	gfloat     z
){
	g_autoptr(LfCollisionGeometry) floor = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	gfloat a[3] = { x - 100.0f, y, z - 100.0f };
	gfloat b[3] = { x + 100.0f, y, z - 100.0f };
	gfloat c[3] = { x + 100.0f, y, z + 100.0f };
	gfloat d[3] = { x - 100.0f, y, z + 100.0f };

	lf_collision_geometry_append_triangle(floor, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(floor, a, c, d, LF_COLLISION_TAG_STATIC);
	g_assert_cmpuint(lf_collision_world_add_static(
		lf_player_motor_get_collision_world(lf_session_get_player_motor(session)),
		floor, NULL, &error), >, 0);
	g_assert_no_error(error);
}

/* walks with @input for @ticks and returns the horizontal distance */
static gfloat
walk(
	EventsFixture *f,
	LfMotorInput  *input,
	guint          ticks
){
	gfloat start[3];
	gfloat end[3];
	guint i;

	lf_session_get_player_position(f->session, start);
	lf_session_set_player_input(f->session, input);
	for (i = 0; i < ticks; i++)
		lf_session_step(f->session, TICK);
	lf_session_set_player_input(f->session, NULL);
	lf_session_get_player_position(f->session, end);
	return sqrtf((end[0] - start[0]) * (end[0] - start[0]) + (end[2] - start[2]) * (end[2] - start[2]));
}

static void
test_events_footsteps(void)
{
	EventsFixture f;
	LfMotorInput input;
	gfloat feet[3];
	gfloat walked;
	guint steps;
	guint i;

	events_setup(&f, 0);
	g_object_set(f.world.config, "debug-fixed-dt", TICK, NULL);
	start_game(&f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);

	/* the synthetic dungeon has no floor collision: lay one under the feet */
	lf_session_get_player_position(f.session, feet);
	add_floor(f.session, feet[0], feet[1] - 0.05f, feet[2]);

	/* settle (the arrival landing is silent), then stand still: nothing */
	for (i = 0; i < 120; i++)
		lf_session_step(f.session, TICK);
	g_assert_true(lf_player_motor_is_grounded(lf_session_get_player_motor(f.session)));
	g_assert_cmpuint(f.heard->len, ==, 0);

	/* walk: a step every 2.5 m, stone in a dungeon, alternating, flat */
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	walked = walk(&f, &input, 300);
	g_assert_cmpfloat(walked, >, LF_SOUND_EVENTS_STEP_DISTANCE * 2.0f);
	steps = count_clip(f.heard, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1) +
	        count_clip(f.heard, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2);
	g_assert_cmpuint(steps, ==, f.heard->len);
	g_assert_cmpuint(steps, >=, (guint)(walked / LF_SOUND_EVENTS_STEP_DISTANCE) - 1);
	g_assert_cmpuint(steps, <=, (guint)(walked / LF_SOUND_EVENTS_STEP_DISTANCE) + 1);
	g_assert_cmpint(g_array_index(f.heard, Heard, 0).clip, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1);
	g_assert_cmpint(g_array_index(f.heard, Heard, 1).clip, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2);
	g_assert_false(g_array_index(f.heard, Heard, 0).positional);
	g_assert_cmpfloat_with_epsilon(g_array_index(f.heard, Heard, 0).volume,
	                               LF_SOUND_EVENTS_FOOTSTEP_VOLUME, EPS);

	/* sneaking: half as loud */
	g_array_set_size(f.heard, 0);
	input.sneak = TRUE;
	walked = walk(&f, &input, 600);
	g_assert_cmpfloat(walked, >, LF_SOUND_EVENTS_STEP_DISTANCE * 1.5f);
	g_assert_cmpuint(f.heard->len, >=, 1);
	g_assert_cmpfloat_with_epsilon(g_array_index(f.heard, Heard, 0).volume,
	                               LF_SOUND_EVENTS_FOOTSTEP_VOLUME * 0.5f, EPS);

	/* a teleport is no walk */
	g_array_set_size(f.heard, 0);
	lf_session_get_player_position(f.session, feet);
	feet[0] += 50.0f;
	lf_session_teleport_player(f.session, feet);
	for (i = 0; i < 10; i++)
		lf_session_step(f.session, TICK);
	g_assert_cmpuint(f.heard->len, ==, 0);

	/* noclip flies silently */
	lf_player_motor_set_noclip(lf_session_get_player_motor(f.session), TRUE);
	input.sneak = FALSE;
	walk(&f, &input, 300);
	g_assert_cmpuint(f.heard->len, ==, 0);

	events_teardown(&f);
}

static void
test_events_footstep_ground(void)
{
	EventsFixture f;
	gint first;
	gint second;

	/* no space yet: stone */
	events_setup(&f, 0);
	lf_sound_events_get_footstep_clips(f.events, &first, &second);
	g_assert_cmpint(first, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1);
	g_assert_cmpint(second, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2);
	events_teardown(&f);

	/* outside in Morning Star (the fixture's start): snow ... */
	events_setup(&f, 0);
	start_game(&f, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f.session)), ==, LF_SPACE_EXTERIOR);
	g_assert_cmpint(lf_world_time_get_season(lf_session_get_world_time(f.session)), ==,
	                LF_WORLD_SEASON_WINTER);
	emit_hook(f.session, LF_HOOK_MAP_PIXEL_CHANGED, "climate", LF_CLIMATE_WOODLANDS, NULL, 0.0);
	lf_sound_events_get_footstep_clips(f.events, &first, &second);
	g_assert_cmpint(first, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW1);
	g_assert_cmpint(second, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW2);

	/* ... unless the climate never sees snow */
	emit_hook(f.session, LF_HOOK_MAP_PIXEL_CHANGED, "climate", LF_CLIMATE_DESERT, NULL, 0.0);
	lf_sound_events_get_footstep_clips(f.events, &first, NULL);
	g_assert_cmpint(first, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE1);

	/* ... or it is not winter */
	emit_hook(f.session, LF_HOOK_MAP_PIXEL_CHANGED, "climate", LF_CLIMATE_WOODLANDS, NULL, 0.0);
	lf_world_time_set(lf_session_get_world_time(f.session), 405, 5, 1, 12, 0, 0);
	lf_sound_events_get_footstep_clips(f.events, NULL, &second);
	g_assert_cmpint(second, ==, LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE2);
	events_teardown(&f);
}

static void
test_events_player_hurt(void)
{
	EventsFixture f;
	g_autoptr(LfPlayer) attacker = NULL;
	g_autoptr(LfPlayer) replacement = NULL;
	g_autoptr(LfPlayer) player = NULL;
	guint pains;
	guint i;

	events_setup(&f, 0);
	/* kept: lf_session_set_player() below drops the session's reference */
	player = (LfPlayer *)g_object_ref(lf_session_get_player(f.session));
	attacker = lf_player_new("Rat", NULL);

	/* a weapon hit: Hit1 .. Hit5, flat; pain 40 % of the time */
	pains = 0;
	for (i = 0; i < 400; i++) {
		Heard *hit;

		g_array_set_size(f.heard, 0);
		g_signal_emit_by_name(player, "damaged", 1, LF_DAMAGE_SOURCE_MELEE, attacker);
		g_assert_cmpuint(f.heard->len, >=, 1);
		hit = &g_array_index(f.heard, Heard, 0);
		g_assert_cmpint(hit->clip, >=, LF_SOUND_CLIP_HIT1);
		g_assert_cmpint(hit->clip, <=, LF_SOUND_CLIP_HIT1 + 4);
		g_assert_false(hit->positional);
		if (f.heard->len == 2) {
			pains++;
			g_assert_cmpint(g_array_index(f.heard, Heard, 1).clip, ==,
			                lf_sound_events_get_pain_clip(lf_entity_get_gender(LF_ENTITY(player)),
			                                              FALSE, 0));
		}
	}
	g_assert_cmpuint(pains, >, 400 * 25 / 100);
	g_assert_cmpuint(pains, <, 400 * 55 / 100);

	/* weaponless: Hit3 or Hit4; ranged: the arrow */
	for (i = 0; i < 50; i++) {
		gint clip;

		g_array_set_size(f.heard, 0);
		g_signal_emit_by_name(player, "damaged", 1, LF_DAMAGE_SOURCE_HAND_TO_HAND, attacker);
		clip = g_array_index(f.heard, Heard, 0).clip;
		g_assert_true(clip == LF_SOUND_CLIP_HIT1 + 2 || clip == LF_SOUND_CLIP_HIT1 + 3);
	}
	g_array_set_size(f.heard, 0);
	g_signal_emit_by_name(player, "damaged", 1, LF_DAMAGE_SOURCE_RANGED, attacker);
	g_assert_cmpint(g_array_index(f.heard, Heard, 0).clip, ==, LF_SOUND_CLIP_ARROW_HIT);

	/* no hit sound without an attacker; a fall never cries; nothing for 0 */
	g_array_set_size(f.heard, 0);
	for (i = 0; i < 50; i++) {
		g_signal_emit_by_name(player, "damaged", 0, LF_DAMAGE_SOURCE_MELEE, attacker);
		g_signal_emit_by_name(player, "damaged", 5, LF_DAMAGE_SOURCE_FALL, NULL);
	}
	g_assert_cmpuint(f.heard->len, ==, 0);
	for (i = 0; i < 50; i++)
		g_signal_emit_by_name(player, "damaged", 5, LF_DAMAGE_SOURCE_POISON, NULL);
	g_assert_cmpuint(count_clip(f.heard, LF_SOUND_CLIP_HIT1), ==, 0);
	g_assert_cmpuint(f.heard->len, >, 0);

	/* a new player is followed on the next tick; the old one is not */
	replacement = lf_player_new("Other", NULL);
	lf_session_set_player(f.session, replacement);
	lf_session_step(f.session, TICK);
	g_array_set_size(f.heard, 0);
	g_signal_emit_by_name(player, "damaged", 1, LF_DAMAGE_SOURCE_MELEE, attacker);
	g_assert_cmpuint(f.heard->len, ==, 0);
	g_signal_emit_by_name(replacement, "damaged", 1, LF_DAMAGE_SOURCE_MELEE, attacker);
	g_assert_cmpuint(f.heard->len, >=, 1);

	events_teardown(&f);
}

static void
test_pain_clips(void)
{
	g_assert_cmpint(lf_sound_events_get_pain_clip(LF_MOBILE_GENDER_MALE, FALSE, 0), ==,
	                LF_SOUND_CLIP_BRETON_MALE_PAIN2);
	g_assert_cmpint(lf_sound_events_get_pain_clip(LF_MOBILE_GENDER_MALE, TRUE, 1), ==,
	                LF_SOUND_CLIP_BRETON_MALE_PAIN2);
	g_assert_cmpint(lf_sound_events_get_pain_clip(LF_MOBILE_GENDER_UNSPECIFIED, FALSE, 1), ==,
	                LF_SOUND_CLIP_BRETON_MALE_PAIN2);
	g_assert_cmpint(lf_sound_events_get_pain_clip(LF_MOBILE_GENDER_FEMALE, TRUE, 0), ==,
	                LF_SOUND_CLIP_NORD_FEMALE_PAIN2);
	g_assert_cmpint(lf_sound_events_get_pain_clip(LF_MOBILE_GENDER_FEMALE, FALSE, 0), ==,
	                LF_SOUND_CLIP_REDGUARD_FEMALE_PAIN1);
	g_assert_cmpint(lf_sound_events_get_pain_clip(LF_MOBILE_GENDER_FEMALE, FALSE, 1), ==,
	                LF_SOUND_CLIP_DARK_ELF_FEMALE_PAIN1);
}

static void
test_events_attract(void)
{
	EventsFixture f;
	gfloat ears[3] = { 0.0f, 1.7f, 0.0f };
	gfloat near[3] = { 0.0f, 0.9f, 5.0f };
	gfloat far[3] = { 0.0f, 0.9f, LF_SOUND_EVENTS_ATTRACT_RADIUS + 1.0f };
	gdouble t;
	guint barks;
	guint moves;
	guint i;
	gint clip;

	events_setup(&f, 0);

	/* nothing before the shortest delay */
	for (t = 0.0; t < LF_SOUND_EVENTS_ATTRACT_MIN_DELAY - 0.1; t += 0.1) {
		lf_sound_events_attract_begin(f.events);
		clip = lf_sound_events_attract_step(f.events, 7, 0, 200, 201, near, ears, 0.1f);
		lf_sound_events_attract_end(f.events);
		g_assert_cmpint(clip, ==, LF_SOUND_CLIP_NONE);
	}
	g_assert_cmpuint(f.heard->len, ==, 0);
	g_assert_cmpuint(lf_sound_events_attract_get_count(f.events), ==, 1);

	/* something by the longest delay, at the enemy */
	for (; t < LF_SOUND_EVENTS_ATTRACT_MAX_DELAY + 0.2 && f.heard->len == 0; t += 0.1) {
		lf_sound_events_attract_begin(f.events);
		lf_sound_events_attract_step(f.events, 7, 0, 200, 201, near, ears, 0.1f);
		lf_sound_events_attract_end(f.events);
	}
	g_assert_cmpuint(f.heard->len, ==, 1);
	clip = g_array_index(f.heard, Heard, 0).clip;
	g_assert_true(clip == 200 || clip == 201);
	g_assert_true(g_array_index(f.heard, Heard, 0).positional);
	g_assert_cmpfloat(g_array_index(f.heard, Heard, 0).position[2], ==, 5.0f);
	/* the synthetic world has no geometry in between */
	g_assert_cmpfloat(g_array_index(f.heard, Heard, 0).volume, ==, 1.0f);

	/* out of range: the timer runs, nothing sounds */
	g_array_set_size(f.heard, 0);
	for (i = 0; i < 300; i++)
		g_assert_cmpint(lf_sound_events_attract_step(f.events, 8, 0, 200, 201, far, ears, 0.1f), ==,
		                LF_SOUND_CLIP_NONE);
	g_assert_cmpuint(f.heard->len, ==, 0);
	/* ... and plays as soon as it comes near */
	g_assert_cmpint(lf_sound_events_attract_step(f.events, 8, 0, 200, 201, near, ears, 0.0f), !=,
	                LF_SOUND_CLIP_NONE);

	/* bark 80 %, move 20 % */
	barks = 0;
	moves = 0;
	for (i = 0; i < 2000; i++) {
		clip = lf_sound_events_attract_step(f.events, 9, 0, 200, 201, near, ears, 10.0f);
		if (clip == 201)
			barks++;
		else if (clip == 200)
			moves++;
	}
	g_assert_cmpuint(barks + moves, ==, 2000);
	g_assert_cmpuint(moves, >, 300);
	g_assert_cmpuint(moves, <, 500);

	/* class enemies are mute, except the city watch; no clip, no sound */
	for (i = 0; i < 10; i++)
		g_assert_cmpint(lf_sound_events_attract_step(f.events, 10, 130, 200, 201, near, ears, 10.0f), ==,
		                LF_SOUND_CLIP_NONE);
	g_assert_cmpint(lf_sound_events_attract_step(f.events, 11, 146, 200, 201, near, ears, 10.0f), !=,
	                LF_SOUND_CLIP_NONE);
	for (i = 0; i < 10; i++)
		g_assert_cmpint(lf_sound_events_attract_step(f.events, 12, 0, -1, -1, near, ears, 10.0f), ==,
		                LF_SOUND_CLIP_NONE);

	/* enemies not stepped in a scan are forgotten */
	g_assert_cmpuint(lf_sound_events_attract_get_count(f.events), ==, 6);
	lf_sound_events_attract_begin(f.events);
	lf_sound_events_attract_step(f.events, 9, 0, 200, 201, near, ears, 0.0f);
	lf_sound_events_attract_end(f.events);
	g_assert_cmpuint(lf_sound_events_attract_get_count(f.events), ==, 1);

	/* a space change forgets everything */
	emit_hook(f.session, LF_HOOK_SPACE_CHANGED, NULL, 0, NULL, 0.0);
	g_assert_cmpuint(lf_sound_events_attract_get_count(f.events), ==, 0);

	events_teardown(&f);
}

/* the same seed gives the same sounds: no wall clock, own random stream */
static void
test_events_deterministic(void)
{
	EventsFixture a;
	EventsFixture b;
	gfloat ears[3] = { 0.0f, 1.7f, 0.0f };
	gfloat near[3] = { 0.0f, 0.9f, 5.0f };
	guint i;

	events_setup(&a, 77);
	events_setup(&b, 77);
	g_assert_cmpuint(lf_session_get_seed(a.session), ==, lf_session_get_seed(b.session));
	for (i = 0; i < 500; i++) {
		lf_sound_events_attract_step(a.events, 1, 0, 200, 201, near, ears, 0.5f);
		lf_sound_events_attract_step(b.events, 1, 0, 200, 201, near, ears, 0.5f);
	}
	g_assert_cmpuint(a.heard->len, >, 10);
	g_assert_cmpuint(a.heard->len, ==, b.heard->len);
	for (i = 0; i < a.heard->len; i++)
		g_assert_cmpint(g_array_index(a.heard, Heard, i).clip, ==, g_array_index(b.heard, Heard, i).clip);
	events_teardown(&a);
	events_teardown(&b);
}

static void
test_events_jingles(void)
{
	EventsFixture f;
	g_autoptr(LfHookEvent) gold = NULL;
	g_autoptr(LfHookEvent) letter = NULL;
	g_autoptr(LfHookEvent) sword = NULL;

	events_setup(&f, 0);

	gold = lf_hook_event_new(LF_HOOK_ITEM_PICKED_UP);
	lf_hook_event_set_string(gold, "group", "currency");
	lf_hook_event_set_int(gold, "group-index", 0);
	lf_hook_bus_emit(lf_session_get_hooks(f.session), gold);
	g_assert_cmpuint(count_clip(f.heard, LF_SOUND_CLIP_GOLD_PIECES), ==, 1);

	/* a letter of credit or a sword is no coin */
	letter = lf_hook_event_new(LF_HOOK_ITEM_PICKED_UP);
	lf_hook_event_set_string(letter, "group", "currency");
	lf_hook_event_set_int(letter, "group-index", 1);
	lf_hook_bus_emit(lf_session_get_hooks(f.session), letter);
	sword = lf_hook_event_new(LF_HOOK_ITEM_PICKED_UP);
	lf_hook_event_set_string(sword, "group", "weapons");
	lf_hook_event_set_int(sword, "group-index", 0);
	lf_hook_bus_emit(lf_session_get_hooks(f.session), sword);
	g_assert_cmpuint(f.heard->len, ==, 1);

	emit_hook(f.session, LF_HOOK_LEVEL_UP, "level", 2, NULL, 0.0);
	g_assert_cmpuint(count_clip(f.heard, LF_SOUND_CLIP_ARENA_FANFARE_LEVEL_UP), ==, 1);
	g_assert_false(g_array_index(f.heard, Heard, 1).positional);

	events_teardown(&f);
}

/* the handlers go with the object; a dead session is harmless */
static void
test_events_lifetime(void)
{
	EventsFixture f;
	LfHookBus *hooks;
	guint before;

	events_setup(&f, 0);
	hooks = lf_session_get_hooks(f.session);
	g_clear_object(&f.events);
	before = lf_hook_bus_get_handler_count(hooks, LF_HOOK_POST_UPDATE);

	f.events = lf_sound_events_new(f.session, f.library);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(hooks, LF_HOOK_POST_UPDATE), ==, before + 1);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(hooks, LF_HOOK_LEVEL_UP), >=, 1);
	g_clear_object(&f.events);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(hooks, LF_HOOK_POST_UPDATE), ==, before);
	emit_hook(f.session, LF_HOOK_LEVEL_UP, "level", 2, NULL, 0.0);
	g_assert_cmpuint(f.heard->len, ==, 0);

	/* the events object may outlive its session */
	f.events = lf_sound_events_new(f.session, f.library);
	g_object_ref(hooks);
	g_clear_object(&f.session);
	g_assert_null(lf_sound_events_get_session(f.events));
	{
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_LEVEL_UP);

		lf_hook_bus_emit(hooks, event);
	}
	g_clear_object(&f.events);
	g_object_unref(hooks);
	events_teardown(&f);
}

/*
 * Real enemies (needs the entity unit): an enemy next to the player
 * barks or moves within the longest delay.  Skipped while enemies cannot
 * be built.
 */
static void
test_events_real_enemy(void)
{
	EventsFixture f;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(GError) error = NULL;
	const LfMobileEnemy *definition;
	LfEnemyCatalog *catalog;
	gfloat feet[3];
	guint i;
	guint ids_count;
	const gint *ids;

	lf_ts_world_setup(&f.world);
	install_snd(f.world.arena2);
	lf_tm_add_m3_data(f.world.arena2);
	f.session = lf_ts_world_new_session(&f.world);
	f.library = lf_sound_library_new(f.world.vfs, &error);
	g_assert_no_error(error);
	f.heard = g_array_new(FALSE, TRUE, sizeof(Heard));
	g_signal_connect(f.session, "sound", G_CALLBACK(on_sound), f.heard);
	f.events = lf_sound_events_new(f.session, f.library);

	catalog = lf_session_get_enemies(f.session);
	ids_count = 0;
	ids = catalog != NULL ? lf_enemy_catalog_get_ids(catalog, &ids_count) : NULL;
	g_assert_nonnull(catalog);
	g_assert_nonnull(ids);
	g_assert_cmpuint(ids_count, >, 0);
	enemy = lf_enemy_new(catalog, ids[0], LF_MOBILE_GENDER_UNSPECIFIED, 1,
	                     lf_session_get_random(f.session), &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	definition = lf_enemy_get_definition(enemy);
	if (definition == NULL || (definition->bark_sound < 0 && definition->move_sound < 0)) {
		g_test_skip("the first synthetic monster has no sounds");
		events_teardown(&f);
		return;
	}

	g_object_set(f.world.config, "debug-god-mode", TRUE, NULL);
	lf_session_get_player_position(f.session, feet);
	feet[2] += 3.0f;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_entity_manager_add(lf_session_get_entities(f.session), LF_ENTITY(enemy));

	for (i = 0; i < (guint)((LF_SOUND_EVENTS_ATTRACT_MAX_DELAY + 1) * 60); i++)
		lf_session_step(f.session, TICK);
	g_assert_cmpuint(count_clip(f.heard, definition->bark_sound) +
	                 count_clip(f.heard, definition->move_sound), >, 0);

	events_teardown(&f);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/audio/clip-names", test_clip_names);
	g_test_add_func("/audio/wav-duration", test_wav_duration);
	g_test_add_func("/audio/library/load", test_library_load);
	g_test_add_func("/audio/library/errors", test_library_errors);
	g_test_add_func("/audio/library/overrides", test_library_overrides);
	g_test_add_func("/audio/sfx/headless", test_sfx_headless);
	g_test_add_func("/audio/sfx/device", test_sfx_device_optional);
	g_test_add_func("/audio/events/doors", test_events_doors);
	g_test_add_func("/audio/events/actions", test_events_actions);
	g_test_add_func("/audio/events/landing", test_events_landing);
	g_test_add_func("/audio/events/footsteps", test_events_footsteps);
	g_test_add_func("/audio/events/footstep-ground", test_events_footstep_ground);
	g_test_add_func("/audio/events/player-hurt", test_events_player_hurt);
	g_test_add_func("/audio/events/pain-clips", test_pain_clips);
	g_test_add_func("/audio/events/attract", test_events_attract);
	g_test_add_func("/audio/events/deterministic", test_events_deterministic);
	g_test_add_func("/audio/events/jingles", test_events_jingles);
	g_test_add_func("/audio/events/lifetime", test_events_lifetime);
	g_test_add_func("/audio/events/real-enemy", test_events_real_enemy);

	return g_test_run();
}
