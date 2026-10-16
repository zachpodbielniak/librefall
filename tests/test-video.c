/*
 * test-video.c - LfVideoPlayer and LfVideoSequence (U4.8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: synthetic VID and FLC files from lf-test-m4.h, temporary
 * ARENA2 and overlay directories, no window and no audio device.  The
 * GPU-free halves of the presentation (letterbox rectangle, sound
 * timeline, resynchronisation) come from lf-video-player-private.h.
 */

#include <librefall.h>
#include <math.h>
#include <glib/gstdio.h>
#include <string.h>
#include "media/lf-video-player-private.h"
#include "fixtures/lf-test-m4.h"

#define AV_TOTAL_SAMPLES (1000 + 800 + 800 + 740)

/* --- helpers --- */

static gboolean
near(
	gdouble a,
	gdouble b
){
	return fabs(a - b) < 1e-9;
}

/* the reader's own RGBA for @frame of @bytes */
static GBytes *
vid_reference_frame(
	GBytes *bytes,
	guint   frame
){
	g_autoptr(LfVidFile) vid = NULL;
	g_autoptr(GError) error = NULL;
	GBytes *rgba;

	vid = lf_vid_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	rgba = lf_vid_file_decode_frame_rgba(vid, frame, &error);
	g_assert_no_error(error);
	return rgba;
}

static GBytes *
flc_reference_frame(
	GBytes *bytes,
	guint   frame
){
	g_autoptr(LfFlcFile) flc = NULL;
	g_autoptr(GError) error = NULL;
	GBytes *rgba;

	flc = lf_flc_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	rgba = lf_flc_file_decode_frame_rgba(flc, frame, &error);
	g_assert_no_error(error);
	return rgba;
}

static void
assert_frame(
	LfVideoPlayer *player,
	GBytes        *expected
){
	GBytes *rgba;

	rgba = lf_video_player_get_frame_rgba(player);
	g_assert_nonnull(rgba);
	g_assert_true(g_bytes_equal(rgba, expected));
}

static void
write_file(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                    (gssize)g_bytes_get_size(bytes), &error);
	g_assert_no_error(error);
}

static gchar *
make_tmp(const gchar *pattern)
{
	g_autoptr(GError) error = NULL;
	gchar *dir;

	dir = g_dir_make_tmp(pattern, &error);
	g_assert_no_error(error);
	return dir;
}

/* --- the player: VID --- */

static void
test_vid_timing(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVideoPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	guint width;
	guint height;
	guint i;

	bytes = lf_tm4_vid_av();
	/* the extension decides the decoder, in any case */
	player = lf_video_player_new_from_bytes(bytes, "intro.vid", &error);
	g_assert_no_error(error);
	g_assert_nonnull(player);

	g_assert_cmpstr(lf_video_player_get_name(player), ==, "intro.vid");
	lf_video_player_get_size(player, &width, &height);
	g_assert_cmpuint(width, ==, LF_TM4_AV_SIZE);
	g_assert_cmpuint(height, ==, LF_TM4_AV_SIZE);
	g_assert_cmpuint(lf_video_player_get_frame_count(player), ==, LF_TM4_AV_FRAMES);

	/* DFU's clock: each frame lasts as long as the audio block before
	 * it, at least LF_VID_MIN_FRAME_SAMPLES */
	g_assert_true(near(lf_video_player_get_duration(player),
	                   (gdouble)AV_TOTAL_SAMPLES / LF_VID_SAMPLE_RATE));
	g_assert_true(near(lf_video_player_get_frame_start(player, 0), 0.0));
	g_assert_true(near(lf_video_player_get_frame_start(player, 1), 1000.0 / LF_VID_SAMPLE_RATE));
	g_assert_true(near(lf_video_player_get_frame_start(player, 2), 1800.0 / LF_VID_SAMPLE_RATE));
	g_assert_true(near(lf_video_player_get_frame_start(player, 3), 2600.0 / LF_VID_SAMPLE_RATE));

	/* opened at the first frame, already decoded */
	g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, 0);
	g_assert_true(near(lf_video_player_get_position(player), 0.0));
	{
		g_autoptr(GBytes) f0 = vid_reference_frame(bytes, 0);

		assert_frame(player, f0);
	}
	g_assert_false(lf_video_player_is_finished(player));

	/* 0.05 s: still frame 0 (it lasts 0.0907 s) */
	g_assert_false(lf_video_player_advance(player, 0.05));
	g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, 0);

	/* 0.1 s: frame 1, a delta of frame 0 */
	g_assert_true(lf_video_player_advance(player, 0.05));
	g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, 1);
	{
		g_autoptr(GBytes) f1 = vid_reference_frame(bytes, 1);

		assert_frame(player, f1);
	}

	/* past the end at once: frames 2 and 3 are decoded on the way and
	 * the last one stays; the position stops at the duration */
	g_assert_true(lf_video_player_advance(player, 1.0));
	g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, 3);
	{
		g_autoptr(GBytes) f3 = vid_reference_frame(bytes, 3);

		assert_frame(player, f3);
	}
	g_assert_true(lf_video_player_is_finished(player));
	g_assert_false(lf_video_player_was_skipped(player));
	g_assert_true(near(lf_video_player_get_position(player),
	                   lf_video_player_get_duration(player)));
	g_assert_false(lf_video_player_advance(player, 1.0));

	/* frame by frame with a fixed 60 Hz step hits every frame */
	g_clear_object(&player);
	player = lf_video_player_new_from_bytes(bytes, "INTRO.VID", &error);
	g_assert_no_error(error);
	for (i = 1; i < LF_TM4_AV_FRAMES; i++) {
		guint steps;

		steps = 0;
		while (lf_video_player_get_frame_index(player) < i) {
			lf_video_player_advance(player, 1.0 / 60.0);
			steps++;
			g_assert_cmpuint(steps, <, 20);
		}
		g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, i);
		g_assert_cmpfloat(lf_video_player_get_position(player), >=,
		                  lf_video_player_get_frame_start(player, i));
	}
}

static void
test_vid_bad_steps(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVideoPlayer) player = NULL;
	g_autoptr(GError) error = NULL;

	bytes = lf_tm4_vid_av();
	player = lf_video_player_new_from_bytes(bytes, "A.VID", &error);
	g_assert_no_error(error);

	/* negative and NaN steps do not move the clock */
	g_assert_false(lf_video_player_advance(player, -1.0));
	g_assert_false(lf_video_player_advance(player, (gdouble)NAN));
	g_assert_true(near(lf_video_player_get_position(player), 0.0));
	g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, 0);

	/* a zero step neither */
	g_assert_false(lf_video_player_advance(player, 0.0));
	g_assert_false(lf_video_player_is_finished(player));
}

static void
test_vid_skip(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVideoPlayer) player = NULL;
	g_autoptr(GError) error = NULL;

	bytes = lf_tm4_vid_av();
	player = lf_video_player_new_from_bytes(bytes, "A.VID", &error);
	g_assert_no_error(error);

	lf_video_player_advance(player, 0.1);
	lf_video_player_skip(player);
	g_assert_true(lf_video_player_is_finished(player));
	g_assert_true(lf_video_player_was_skipped(player));
	/* the frame shown when skipped stays; the clock stops */
	g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, 1);
	g_assert_false(lf_video_player_advance(player, 1.0));
	g_assert_true(near(lf_video_player_get_position(player), 0.1));

	/* skipping a finished player changes nothing */
	g_clear_object(&player);
	player = lf_video_player_new_from_bytes(bytes, "A.VID", &error);
	lf_video_player_advance(player, 10.0);
	lf_video_player_skip(player);
	g_assert_false(lf_video_player_was_skipped(player));
}

/* the sound laid out on the frame clock, upsampled 4x */
static void
test_vid_audio_timeline(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVideoPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	gint16 out[8];
	gsize n;
	guint i;

	bytes = lf_tm4_vid_av();
	player = lf_video_player_new_from_bytes(bytes, "A.VID", &error);
	g_assert_no_error(error);

	/*
	 * frame 0 (0 .. 1000): 1000 x 0xC0; frame 1 (1000 .. 1800): 800 x
	 * 0x40; frame 2 (1800 .. 2600): silence; frame 3 (2600 ..): the
	 * 2100 samples read before it, then the 50-sample tail: 4750
	 */
	g_assert_cmpuint(lf_video_player_get_audio_length(player), ==,
	                 (gsize)4750 * LF_VIDEO_AUDIO_UPSAMPLE);

	n = lf_video_player_read_audio(player, 4 * 500, out, 4);
	g_assert_cmpuint(n, ==, 4);
	for (i = 0; i < 4; i++)
		g_assert_cmpint(out[i], ==, (0xC0 - 0x80) * 256);

	n = lf_video_player_read_audio(player, 4 * 1200, out, 4);
	for (i = 0; i < 4; i++)
		g_assert_cmpint(out[i], ==, (0x40 - 0x80) * 256);

	/* frame 2 brought no audio: silence */
	lf_video_player_read_audio(player, 4 * 2000, out, 4);
	for (i = 0; i < 4; i++)
		g_assert_cmpint(out[i], ==, 0);

	/* frame 3's sound starts with it, not where the stream had it */
	lf_video_player_read_audio(player, 4 * 2600, out, 4);
	g_assert_cmpint(out[0], ==, (0xA0 - 0x80) * 256);
	lf_video_player_read_audio(player, 4 * 4650, out, 4);
	g_assert_cmpint(out[0], ==, (0x60 - 0x80) * 256);
	lf_video_player_read_audio(player, 4 * 4720, out, 4);
	g_assert_cmpint(out[0], ==, (0x20 - 0x80) * 256);

	/* linear interpolation across the 0xC0 -> 0x40 edge */
	lf_video_player_read_audio(player, 4 * 999, out, 4);
	g_assert_cmpint(out[0], ==, (0xC0 - 0x80) * 256);
	g_assert_cmpint(out[2], ==, 0);
	g_assert_cmpint(out[1], >, out[2]);
	g_assert_cmpint(out[3], <, out[2]);

	/* past the end: silence, and the count of real samples */
	n = lf_video_player_read_audio(player, 4 * 4750 - 2, out, 8);
	g_assert_cmpuint(n, ==, 2);
	for (i = 2; i < 8; i++)
		g_assert_cmpint(out[i], ==, 0);
	n = lf_video_player_read_audio(player, G_MAXSIZE / 2, out, 8);
	g_assert_cmpuint(n, ==, 0);
}

static void
test_audio_sync(void)
{
	gsize rate;

	rate = LF_VIDEO_AUDIO_RATE;

	/* in step: unchanged (what is heard = cursor - queued) */
	g_assert_cmpuint(lf_video_player_sync_audio_cursor(rate + 6000, 6000, 1.0), ==, rate + 6000);
	g_assert_cmpuint(lf_video_player_sync_audio_cursor(rate + 6000 + rate / 5, 6000, 1.0),
	                 ==, rate + 6000 + rate / 5);

	/* behind (a stall) or ahead (a skipped burst): back to the picture */
	g_assert_cmpuint(lf_video_player_sync_audio_cursor(0, 0, 2.0), ==, 2 * rate);
	g_assert_cmpuint(lf_video_player_sync_audio_cursor(10 * rate, 0, 2.0), ==, 2 * rate);

	/* more queued than played and a negative position clamp to 0 */
	g_assert_cmpuint(lf_video_player_sync_audio_cursor(100, 6000, -1.0), ==, 100);
}

/* --- the player: FLC --- */

static void
test_flc_timing(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVideoPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	gdouble delay;
	guint i;

	bytes = lf_tm4_flc();
	player = lf_video_player_new_from_bytes(bytes, "anim.flc", &error);
	g_assert_no_error(error);

	delay = LF_TM4_FLC_DELAY_MS / 1000.0;
	g_assert_cmpuint(lf_video_player_get_frame_count(player), ==, LF_TM4_FLC_FRAMES);
	g_assert_true(near(lf_video_player_get_duration(player), LF_TM4_FLC_FRAMES * delay));
	/* silent */
	g_assert_cmpuint(lf_video_player_get_audio_length(player), ==, 0);

	for (i = 0; i < LF_TM4_FLC_FRAMES; i++) {
		g_autoptr(GBytes) expected = flc_reference_frame(bytes, i);

		g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, i);
		assert_frame(player, expected);
		g_assert_true(near(lf_video_player_get_frame_start(player, i), i * delay));
		lf_video_player_advance(player, delay);
	}
	g_assert_true(lf_video_player_is_finished(player));
	g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, LF_TM4_FLC_FRAMES - 1);

	/* .FLI picks the same decoder */
	g_clear_object(&player);
	player = lf_video_player_new_from_bytes(bytes, "ANIM.FLI", &error);
	g_assert_no_error(error);
}

/* --- the player: failures --- */

static void
test_player_errors(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) junk = NULL;
	g_autoptr(GBytes) empty = NULL;
	LfVideoPlayer *player;
	GError *error = NULL;
	GByteArray *b;

	good = lf_tm4_vid_av();

	/* another extension */
	player = lf_video_player_new_from_bytes(good, "intro.wav", &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	player = lf_video_player_new_from_bytes(good, "VID", &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);

	/* not a VID, not an FLC */
	junk = g_bytes_new_static("garbage, not a cinematic", 24);
	player = lf_video_player_new_from_bytes(junk, "X.VID", &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	player = lf_video_player_new_from_bytes(junk, "X.FLC", &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a VID header with no frames before its end block */
	b = g_byte_array_new();
	g_byte_array_append(b, g_bytes_get_data(good, NULL), 3 + 2 * 6 + 1 + 768);
	g_byte_array_append(b, (const guint8 *)"\x14", 1);
	empty = g_byte_array_free_to_bytes(b);
	player = lf_video_player_new_from_bytes(empty, "X.VID", &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* every truncation fails cleanly or plays what is there */
	{
		gsize size;
		gsize cut;

		size = g_bytes_get_size(good);
		for (cut = 0; cut < size; cut += 97) {
			g_autoptr(GBytes) part = NULL;

			part = g_bytes_new_from_bytes(good, 0, cut);
			player = lf_video_player_new_from_bytes(part, "X.VID", &error);
			if (player == NULL) {
				g_assert_nonnull(error);
				g_clear_error(&error);
				continue;
			}
			g_assert_no_error(error);
			while (!lf_video_player_is_finished(player))
				lf_video_player_advance(player, 0.05);
			g_object_unref(player);
		}
	}
}

static void
test_compute_rect(void)
{
	gfloat rect[4];

	/* 320x200 on 1920x1080: pillarbox */
	g_assert_true(lf_video_player_compute_rect(320, 200, 1920, 1080, 0.0f, rect));
	g_assert_cmpfloat_with_epsilon(rect[2], 1728.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[3], 1080.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[0], 96.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[1], 0.0f, 1e-3);

	/* 320x200 on 640x480: letterbox */
	g_assert_true(lf_video_player_compute_rect(320, 200, 640, 480, 0.0f, rect));
	g_assert_cmpfloat_with_epsilon(rect[0], 0.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[1], 40.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[2], 640.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[3], 400.0f, 1e-3);

	/* exact fit */
	g_assert_true(lf_video_player_compute_rect(320, 200, 1280, 800, 0.0f, rect));
	g_assert_cmpfloat_with_epsilon(rect[0], 0.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[1], 0.0f, 1e-3);

	/* nothing to fit */
	g_assert_false(lf_video_player_compute_rect(0, 200, 640, 480, 0.0f, rect));
	g_assert_false(lf_video_player_compute_rect(320, 200, 0, 480, 0.0f, rect));
	g_assert_cmpfloat(rect[2], ==, 0.0f);

	/* the UI's whole scale: 320x200 x 3 centred in 1280x776, like the
	 * title (the fit alone would be 3.88) */
	g_assert_true(lf_video_player_compute_rect(320, 200, 1280, 776, 3.0f, rect));
	g_assert_cmpfloat_with_epsilon(rect[2], 960.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[3], 600.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[0], 160.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[1], 88.0f, 1e-3);

	/* a scale larger than the screen shrinks to fit */
	g_assert_true(lf_video_player_compute_rect(320, 200, 640, 400, 4.0f, rect));
	g_assert_cmpfloat_with_epsilon(rect[2], 640.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(rect[3], 400.0f, 1e-3);
}

/* --- the player through the VFS --- */

static void
test_player_vfs(void)
{
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *mod = NULL;
	g_autofree gchar *video_dir = NULL;
	g_autoptr(GBytes) base = NULL;
	g_autoptr(GBytes) replacement = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfVideoPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	guint width;

	arena2 = make_tmp("lf-video-arena2-XXXXXX");
	base = lf_tm4_vid();
	write_file(arena2, "ANIM0000.VID", base);
	vfs = lf_vfs_new(arena2);

	/* ARENA2, any case */
	player = lf_video_player_new_from_vfs(vfs, "anim0000.vid", &error);
	g_assert_no_error(error);
	lf_video_player_get_size(player, &width, NULL);
	g_assert_cmpuint(width, ==, LF_TM4_VID_WIDTH);
	g_clear_object(&player);

	/* missing */
	player = lf_video_player_new_from_vfs(vfs, "DAG2.VID", &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a mod's video/ANIM0000.VID wins */
	mod = make_tmp("lf-video-mod-XXXXXX");
	video_dir = g_build_filename(mod, "video", NULL);
	g_assert_cmpint(g_mkdir(video_dir, 0700), ==, 0);
	replacement = lf_tm4_vid_av();
	write_file(video_dir, "ANIM0000.VID", replacement);
	lf_vfs_add_overlay(vfs, mod, "test-mod");
	player = lf_video_player_new_from_vfs(vfs, "ANIM0000.VID", &error);
	g_assert_no_error(error);
	lf_video_player_get_size(player, &width, NULL);
	g_assert_cmpuint(width, ==, LF_TM4_AV_SIZE);
	g_clear_object(&player);

	/* removing the mod restores ARENA2's */
	lf_vfs_remove_overlays(vfs, "test-mod");
	player = lf_video_player_new_from_vfs(vfs, "ANIM0000.VID", &error);
	g_assert_no_error(error);
	lf_video_player_get_size(player, &width, NULL);
	g_assert_cmpuint(width, ==, LF_TM4_VID_WIDTH);
}

/* --- the sequence --- */

typedef struct {
	GPtrArray *started;    /* names from video-started hooks */
	GPtrArray *finished;   /* names from video-finished hooks */
	guint      skipped;    /* video-finished with skipped = true */
	gint       width;      /* last video-started width */
	gdouble    duration;   /* last video-started duration */
	gdouble    position;   /* last video-finished position */
	guint      signal_started;
	guint      signal_finished;
	guint      done;
	gboolean   done_skipped;
} Record;

static void
record_init(Record *r)
{
	memset(r, 0, sizeof(*r));
	r->started = g_ptr_array_new_with_free_func(g_free);
	r->finished = g_ptr_array_new_with_free_func(g_free);
}

static void
record_clear(Record *r)
{
	g_ptr_array_unref(r->started);
	g_ptr_array_unref(r->finished);
}

static gboolean
on_hook_started(
	LfHookEvent *event,
	gpointer     data
){
	Record *r;

	r = (Record *)data;
	g_ptr_array_add(r->started, g_strdup(lf_hook_event_get_string(event, "name")));
	r->width = (gint)lf_hook_event_get_int(event, "width", -1);
	g_assert_cmpint(lf_hook_event_get_int(event, "height", -1), >, 0);
	r->duration = lf_hook_event_get_double(event, "duration", -1.0);
	return FALSE;
}

static gboolean
on_hook_finished(
	LfHookEvent *event,
	gpointer     data
){
	Record *r;

	r = (Record *)data;
	g_ptr_array_add(r->finished, g_strdup(lf_hook_event_get_string(event, "name")));
	if (lf_hook_event_get_boolean(event, "skipped", FALSE))
		r->skipped++;
	r->position = lf_hook_event_get_double(event, "position", -1.0);
	return FALSE;
}

static void
on_signal_started(
	LfVideoSequence *sequence,
	LfVideoPlayer   *player,
	gpointer         data
){
	(void)sequence;
	g_assert_true(LF_IS_VIDEO_PLAYER(player));
	((Record *)data)->signal_started++;
}

static void
on_signal_finished(
	LfVideoSequence *sequence,
	LfVideoPlayer   *player,
	gpointer         data
){
	(void)sequence;
	g_assert_true(lf_video_player_is_finished(player));
	((Record *)data)->signal_finished++;
}

static void
on_done(
	LfVideoSequence *sequence,
	gboolean         skipped,
	gpointer         data
){
	Record *r;

	(void)sequence;
	r = (Record *)data;
	r->done++;
	r->done_skipped = skipped;
}

static LfVideoSequence *
make_sequence(
	LfVfs               *vfs,
	LfHookBus           *hooks,
	const gchar * const *names,
	Record              *r
){
	LfVideoSequence *sequence;

	sequence = lf_video_sequence_new(vfs, hooks, names);
	g_signal_connect(sequence, "video-started", G_CALLBACK(on_signal_started), r);
	g_signal_connect(sequence, "video-finished", G_CALLBACK(on_signal_finished), r);
	g_signal_connect(sequence, "finished", G_CALLBACK(on_done), r);
	return sequence;
}

static void
test_sequence_plays(void)
{
	static const gchar * const names[] = {
		"ANIM0000.VID", "MISSING.VID", "BROKEN.VID", "ANIM.FLC", NULL
	};
	g_autofree gchar *arena2 = NULL;
	g_autoptr(GBytes) vid = NULL;
	g_autoptr(GBytes) flc = NULL;
	g_autoptr(GBytes) junk = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVideoSequence) sequence = NULL;
	LfVideoPlayer *player;
	Record r;
	guint steps;

	arena2 = make_tmp("lf-video-seq-XXXXXX");
	vid = lf_tm4_vid_av();
	flc = lf_tm4_flc();
	junk = g_bytes_new_static("not a video at all", 18);
	write_file(arena2, "ANIM0000.VID", vid);
	write_file(arena2, "BROKEN.VID", junk);
	write_file(arena2, "ANIM.FLC", flc);
	vfs = lf_vfs_new(arena2);

	hooks = lf_hook_bus_new();
	record_init(&r);
	lf_hook_bus_connect(hooks, LF_HOOK_VIDEO_STARTED, on_hook_started, &r, NULL, 0);
	lf_hook_bus_connect(hooks, LF_HOOK_VIDEO_FINISHED, on_hook_finished, &r, NULL, 0);
	sequence = make_sequence(vfs, hooks, names, &r);

	/* nothing opens before the first advance */
	g_assert_null(lf_video_sequence_get_current(sequence));
	g_assert_cmpuint(r.started->len, ==, 0);

	/* 1. the first file opens at its first frame */
	g_assert_true(lf_video_sequence_advance(sequence, 1.0 / 60.0));
	player = lf_video_sequence_get_current(sequence);
	g_assert_nonnull(player);
	g_assert_cmpstr(lf_video_player_get_name(player), ==, "ANIM0000.VID");
	g_assert_cmpuint(lf_video_player_get_frame_index(player), ==, 0);
	g_assert_true(near(lf_video_player_get_position(player), 0.0));
	g_assert_cmpuint(lf_video_sequence_get_index(sequence), ==, 0);
	g_assert_cmpuint(r.started->len, ==, 1);
	g_assert_cmpint(r.width, ==, LF_TM4_AV_SIZE);
	g_assert_true(near(r.duration, (gdouble)AV_TOTAL_SAMPLES / LF_VID_SAMPLE_RATE));

	/* 2. it plays out; the last frame shows until the next call */
	steps = 0;
	while (!lf_video_player_is_finished(lf_video_sequence_get_current(sequence))) {
		g_assert_true(lf_video_sequence_advance(sequence, 1.0 / 60.0));
		g_assert_cmpuint(++steps, <, 100);
	}
	g_assert_cmpuint(r.finished->len, ==, 0);

	/* 3. the missing file is passed over quietly, the broken one with a
	 * warning; the FLC opens */
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*BROKEN.VID*skipped*");
	g_assert_true(lf_video_sequence_advance(sequence, 1.0 / 60.0));
	g_test_assert_expected_messages();
	g_assert_cmpuint(r.finished->len, ==, 1);
	g_assert_cmpstr((const gchar *)r.finished->pdata[0], ==, "ANIM0000.VID");
	g_assert_cmpuint(r.skipped, ==, 0);
	g_assert_true(near(r.position, (gdouble)AV_TOTAL_SAMPLES / LF_VID_SAMPLE_RATE));
	player = lf_video_sequence_get_current(sequence);
	g_assert_cmpstr(lf_video_player_get_name(player), ==, "ANIM.FLC");
	g_assert_cmpuint(lf_video_sequence_get_index(sequence), ==, 3);
	g_assert_cmpuint(lf_video_sequence_get_played_count(sequence), ==, 2);

	/* 4. any key: the FLC ends at once, then the sequence */
	lf_video_sequence_advance(sequence, 0.01);
	lf_video_sequence_skip(sequence);
	g_assert_cmpuint(r.done, ==, 0);
	g_assert_false(lf_video_sequence_advance(sequence, 0.01));
	g_assert_true(lf_video_sequence_is_finished(sequence));
	g_assert_true(lf_video_sequence_was_skipped(sequence));
	g_assert_null(lf_video_sequence_get_current(sequence));
	g_assert_cmpuint(lf_video_sequence_get_index(sequence), ==, 4);
	g_assert_cmpuint(r.finished->len, ==, 2);
	g_assert_cmpuint(r.skipped, ==, 1);
	g_assert_true(near(r.position, 0.01));
	g_assert_cmpuint(r.done, ==, 1);
	g_assert_true(r.done_skipped);

	/* hooks and signals agree */
	g_assert_cmpuint(r.signal_started, ==, 2);
	g_assert_cmpuint(r.signal_finished, ==, 2);

	/* finished: nothing more, "finished" stays emitted once */
	g_assert_false(lf_video_sequence_advance(sequence, 1.0));
	lf_video_sequence_skip(sequence);
	lf_video_sequence_skip_all(sequence);
	g_assert_cmpuint(r.done, ==, 1);

	record_clear(&r);
}

static void
test_sequence_skip_all(void)
{
	static const gchar * const names[] = { "A.VID", "B.VID", NULL };
	g_autofree gchar *arena2 = NULL;
	g_autoptr(GBytes) vid = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfVideoSequence) sequence = NULL;
	Record r;

	arena2 = make_tmp("lf-video-all-XXXXXX");
	vid = lf_tm4_vid();
	write_file(arena2, "A.VID", vid);
	write_file(arena2, "B.VID", vid);
	vfs = lf_vfs_new(arena2);
	record_init(&r);
	sequence = make_sequence(vfs, NULL, names, &r);

	g_assert_true(lf_video_sequence_advance(sequence, 0.0));
	lf_video_sequence_skip_all(sequence);
	g_assert_false(lf_video_sequence_advance(sequence, 0.0));
	g_assert_cmpuint(r.signal_started, ==, 1);
	g_assert_cmpuint(r.signal_finished, ==, 1);
	g_assert_cmpuint(r.done, ==, 1);
	g_assert_true(r.done_skipped);

	record_clear(&r);
}

static void
test_sequence_nothing(void)
{
	static const gchar * const none[] = { NULL };
	static const gchar * const intro[] = { "ANIM0000.VID", "ANIM0011.VID", "DAG2.VID", NULL };
	g_autofree gchar *arena2 = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	LfVideoSequence *sequence;
	Record r;

	record_init(&r);

	/* an empty list ends on the first advance, not skipped */
	sequence = make_sequence(NULL, NULL, none, &r);
	g_assert_false(lf_video_sequence_is_finished(sequence));
	g_assert_false(lf_video_sequence_advance(sequence, 0.1));
	g_assert_true(lf_video_sequence_is_finished(sequence));
	g_assert_cmpuint(r.done, ==, 1);
	g_assert_false(r.done_skipped);
	g_object_unref(sequence);

	/* no data files */
	sequence = make_sequence(NULL, NULL, intro, &r);
	g_assert_false(lf_video_sequence_advance(sequence, 0.1));
	g_assert_cmpuint(r.done, ==, 2);
	g_object_unref(sequence);

	/* an ARENA2 without any of the intro's files */
	arena2 = make_tmp("lf-video-empty-XXXXXX");
	vfs = lf_vfs_new(arena2);
	sequence = make_sequence(vfs, NULL, intro, &r);
	g_assert_false(lf_video_sequence_advance(sequence, 0.1));
	g_assert_cmpuint(r.done, ==, 3);
	g_assert_cmpuint(r.signal_started, ==, 0);
	g_assert_cmpuint(lf_video_sequence_get_played_count(sequence), ==, 0);
	g_object_unref(sequence);

	record_clear(&r);
}

/* the front end's intro list goes through the sequence unchanged */
static void
test_sequence_intro(void)
{
	g_autofree gchar *arena2 = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfVideoSequence) sequence = NULL;
	Record r;
	guint steps;

	arena2 = make_tmp("lf-video-intro-XXXXXX");
	lf_tm4_add_m4_data(arena2);
	vfs = lf_vfs_new(arena2);
	record_init(&r);
	sequence = make_sequence(vfs, NULL, lf_front_end_get_intro_videos(), &r);

	/* the synthetic ARENA2 has ANIM0000.VID only: it plays, then the
	 * sequence ends without being skipped */
	steps = 0;
	while (lf_video_sequence_advance(sequence, 1.0 / 30.0))
		g_assert_cmpuint(++steps, <, 1000);
	g_assert_cmpuint(r.signal_started, ==, 1);
	g_assert_cmpuint(r.done, ==, 1);
	g_assert_false(r.done_skipped);

	record_clear(&r);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/video/vid/timing", test_vid_timing);
	g_test_add_func("/video/vid/bad-steps", test_vid_bad_steps);
	g_test_add_func("/video/vid/skip", test_vid_skip);
	g_test_add_func("/video/vid/audio-timeline", test_vid_audio_timeline);
	g_test_add_func("/video/audio-sync", test_audio_sync);
	g_test_add_func("/video/flc/timing", test_flc_timing);
	g_test_add_func("/video/player/errors", test_player_errors);
	g_test_add_func("/video/player/rect", test_compute_rect);
	g_test_add_func("/video/player/vfs", test_player_vfs);
	g_test_add_func("/video/sequence/plays", test_sequence_plays);
	g_test_add_func("/video/sequence/skip-all", test_sequence_skip_all);
	g_test_add_func("/video/sequence/nothing", test_sequence_nothing);
	g_test_add_func("/video/sequence/intro", test_sequence_intro);

	return g_test_run();
}
