/*
 * lf-video-player.c - plays a VID cinematic or an FLC animation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U4.8 (m4-video).  Timing and audio scheduling follow Daggerfall
 * Unity's DaggerfallVideo (Assets/Scripts/Game/UserInterface/
 * DaggerfallVideo.cs, MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, original author Gavin Clayton): a VID frame stays on screen
 * for the length of the audio block read before it (at least
 * LF_VID_MIN_FRAME_SAMPLES samples, the reader's rule), and that audio
 * block plays while the frame is shown.  Re-implemented in C on the
 * lane readers (LfVidFile, LfFlcFile); see docs/media/video.org and
 * docs/licenses.org.
 *
 * Playback is a clock: lf_video_player_advance() moves the position and
 * decodes every frame passed (the readers decode deltas incrementally),
 * so headless tests and scripted runs step it with a fixed dt.  The
 * presentation half uploads the current RGBA frame into a graylib
 * texture and streams the sound timeline (the VID's PCM laid out on the
 * frames' clock, upsampled 4x to 44100 Hz) through a graylib audio
 * stream that resynchronises to the picture when it drifts.
 */

#include "librefall.h"
#include "media/lf-video-player-private.h"

#include <string.h>

/* frame delay used when an FLC header gives none */
#define LF_VIDEO_FLC_FALLBACK_DELAY (1.0 / 15.0)

typedef enum {
	VIDEO_KIND_VID,
	VIDEO_KIND_FLC
} VideoKind;

struct _LfVideoPlayer {
	GObject         parent_instance;

	gchar          *name;
	VideoKind       kind;
	LfVidFile      *vid;          /* VIDEO_KIND_VID */
	LfFlcFile      *flc;          /* VIDEO_KIND_FLC */
	guint           width;
	guint           height;
	guint           frame_count;
	gdouble        *starts;       /* frame_count + 1 entries, seconds */

	gdouble         position;
	guint           frame;
	gboolean        finished;
	gboolean        skipped;
	GBytes         *rgba;         /* the current frame, or NULL */

	/* the sound timeline: unsigned 8-bit, 11025 Hz, on the frame clock */
	guint8         *pcm;
	gsize           pcm_length;

	/* presentation */
	GrlTexture     *texture;
	gboolean        texture_dirty;
	GrlAudioStream *stream;
	gsize           audio_cursor; /* next output sample to queue */
	gboolean        audio_failed; /* no device or no stream: stay silent */
};

G_DEFINE_FINAL_TYPE(LfVideoPlayer, lf_video_player, G_TYPE_OBJECT)

static void
lf_video_player_dispose(GObject *object)
{
	LfVideoPlayer *self;

	self = LF_VIDEO_PLAYER(object);

	/*
	 * the owner calls lf_video_player_release_gpu() while the window's
	 * context exists; this only drops what is left
	 */
	if (self->stream != NULL)
		grl_audio_stream_stop(self->stream);
	g_clear_object(&self->stream);
	g_clear_object(&self->texture);
	g_clear_object(&self->vid);
	g_clear_object(&self->flc);
	g_clear_pointer(&self->rgba, g_bytes_unref);

	G_OBJECT_CLASS(lf_video_player_parent_class)->dispose(object);
}

static void
lf_video_player_finalize(GObject *object)
{
	LfVideoPlayer *self;

	self = LF_VIDEO_PLAYER(object);
	g_free(self->name);
	g_free(self->starts);
	g_free(self->pcm);

	G_OBJECT_CLASS(lf_video_player_parent_class)->finalize(object);
}

static void
lf_video_player_class_init(LfVideoPlayerClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_video_player_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_video_player_finalize;
}

static void
lf_video_player_init(LfVideoPlayer *self)
{
	self->name = NULL;
	self->kind = VIDEO_KIND_VID;
	self->vid = NULL;
	self->flc = NULL;
	self->width = 0;
	self->height = 0;
	self->frame_count = 0;
	self->starts = NULL;
	self->position = 0.0;
	self->frame = 0;
	self->finished = FALSE;
	self->skipped = FALSE;
	self->rgba = NULL;
	self->pcm = NULL;
	self->pcm_length = 0;
	self->texture = NULL;
	self->texture_dirty = FALSE;
	self->stream = NULL;
	self->audio_cursor = 0;
	self->audio_failed = FALSE;
}

/* ------------------------------------------------------------------ */
/* opening                                                             */

/* TRUE when @name ends in @suffix, ignoring ASCII case */
static gboolean
has_suffix(
	const gchar *name,
	const gchar *suffix
){
	gsize n;
	gsize s;

	n = strlen(name);
	s = strlen(suffix);
	return n >= s && g_ascii_strcasecmp(name + n - s, suffix) == 0;
}

/* decodes @frame of whichever reader the player wraps into RGBA */
static GBytes *
decode_rgba(
	LfVideoPlayer  *self,
	guint           frame,
	GError        **error
){
	if (self->kind == VIDEO_KIND_VID)
		return lf_vid_file_decode_frame_rgba(self->vid, frame, error);
	return lf_flc_file_decode_frame_rgba(self->flc, frame, error);
}

/*
 * build_vid_timeline:
 * Lays the VID's audio blocks out on the frame clock.  The samples read
 * since the previous frame (offset(i - 1) .. offset(i)) start playing
 * when frame i appears (DaggerfallVideo schedules each audio block at
 * the event time of the frame that follows it).  Frames without new
 * audio leave silence; a run of blocks longer than its frame keeps
 * playing into the next one rather than being cut, and audio after the
 * last frame follows it.  Silence is 0x80 (unsigned 8-bit PCM).
 */
static void
build_vid_timeline(LfVideoPlayer *self)
{
	g_autoptr(GBytes) audio = NULL;
	const guint8 *samples;
	gsize audio_length;
	gsize total;
	gsize write;
	gsize previous;
	guint i;

	audio = lf_vid_file_get_audio(self->vid);
	samples = (const guint8 *)g_bytes_get_data(audio, &audio_length);
	if (audio_length == 0)
		return;

	/* the picture's length in samples, plus every sample once, bounds
	 * the timeline from above */
	total = (gsize)(self->starts[self->frame_count] * (gdouble)LF_VID_SAMPLE_RATE + 0.5);
	self->pcm = (guint8 *)g_malloc(total + audio_length);
	memset(self->pcm, 0x80, total + audio_length);

	write = 0;
	previous = 0;
	for (i = 0; i <= self->frame_count; i++) {
		gsize start;
		gsize offset;

		if (i < self->frame_count) {
			start = (gsize)(self->starts[i] * (gdouble)LF_VID_SAMPLE_RATE + 0.5);
			offset = lf_vid_file_get_frame_audio_offset(self->vid, i);
		} else {
			/* the tail after the last frame */
			start = write;
			offset = audio_length;
		}
		offset = MIN(offset, audio_length);
		if (offset <= previous)
			continue;
		write = MAX(write, start);
		memcpy(self->pcm + write, samples + previous, offset - previous);
		write += offset - previous;
		previous = offset;
	}
	self->pcm_length = MAX(write, total);
}

LfVideoPlayer *
lf_video_player_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfVideoPlayer) self = NULL;
	gdouble clock;
	guint i;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	self = (LfVideoPlayer *)g_object_new(LF_TYPE_VIDEO_PLAYER, NULL);
	self->name = g_strdup(name);

	/* 1. the decoder from the extension */
	if (has_suffix(name, ".VID")) {
		self->kind = VIDEO_KIND_VID;
		self->vid = lf_vid_file_new_from_bytes(bytes, error);
		if (self->vid == NULL)
			return NULL;
		self->width = lf_vid_file_get_width(self->vid);
		self->height = lf_vid_file_get_height(self->vid);
		self->frame_count = lf_vid_file_get_frame_count(self->vid);
	} else if (has_suffix(name, ".FLC") || has_suffix(name, ".FLI")) {
		self->kind = VIDEO_KIND_FLC;
		self->flc = lf_flc_file_new_from_bytes(bytes, error);
		if (self->flc == NULL)
			return NULL;
		self->width = lf_flc_file_get_width(self->flc);
		self->height = lf_flc_file_get_height(self->flc);
		self->frame_count = lf_flc_file_get_frame_count(self->flc);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "video %s: not a VID, FLC or FLI file", name);
		return NULL;
	}
	if (self->frame_count == 0 || self->width == 0 || self->height == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "video %s: no frames to play", name);
		return NULL;
	}

	/* 2. the frame clock: VID frames last as long as their audio
	 * block (the reader's rule), FLC frames the header's delay */
	self->starts = g_new(gdouble, self->frame_count + 1);
	clock = 0.0;
	for (i = 0; i < self->frame_count; i++) {
		gdouble duration;

		self->starts[i] = clock;
		if (self->kind == VIDEO_KIND_VID) {
			duration = lf_vid_file_get_frame_duration(self->vid, i);
		} else {
			duration = lf_flc_file_get_frame_delay(self->flc);
			if (!(duration > 0.0))
				duration = LF_VIDEO_FLC_FALLBACK_DELAY;
		}
		clock += duration;
	}
	self->starts[self->frame_count] = clock;

	/* 3. the first frame, so a malformed stream fails here */
	self->rgba = decode_rgba(self, 0, error);
	if (self->rgba == NULL) {
		g_prefix_error(error, "video %s: ", name);
		return NULL;
	}
	self->texture_dirty = TRUE;

	/* 4. the sound */
	if (self->kind == VIDEO_KIND_VID)
		build_vid_timeline(self);

	return (LfVideoPlayer *)g_steal_pointer(&self);
}

LfVideoPlayer *
lf_video_player_new_from_vfs(
	LfVfs        *vfs,
	const gchar  *name,
	GError      **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *relative = NULL;
	g_autofree gchar *override = NULL;
	const gchar *owner;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* 1. a mod's replacement (video/<NAME>, same format, any case) wins */
	owner = NULL;
	relative = g_strconcat("video/", name, NULL);
	override = lf_vfs_find_override(vfs, relative, &owner);
	if (override != NULL) {
		g_autoptr(GMappedFile) mapped = NULL;

		mapped = g_mapped_file_new(override, FALSE, error);
		if (mapped == NULL) {
			g_prefix_error(error, "video %s (from %s): ", name, owner != NULL ? owner : "?");
			return NULL;
		}
		bytes = g_mapped_file_get_bytes(mapped);
		return lf_video_player_new_from_bytes(bytes, name, error);
	}

	/* 2. ARENA2 */
	bytes = lf_vfs_map_arena2(vfs, name, error);
	if (bytes == NULL)
		return NULL;
	return lf_video_player_new_from_bytes(bytes, name, error);
}

/* ------------------------------------------------------------------ */
/* getters                                                             */

const gchar *
lf_video_player_get_name(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), NULL);

	return self->name;
}

void
lf_video_player_get_size(
	LfVideoPlayer *self,
	guint         *width,
	guint         *height
){
	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	if (width != NULL)
		*width = self->width;
	if (height != NULL)
		*height = self->height;
}

gdouble
lf_video_player_get_duration(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0.0);

	if (self->starts == NULL)
		return 0.0;
	return self->starts[self->frame_count];
}

gdouble
lf_video_player_get_position(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0.0);

	return self->position;
}

guint
lf_video_player_get_frame_index(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0);

	return self->frame;
}

guint
lf_video_player_get_frame_count(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0);

	return self->frame_count;
}

gdouble
lf_video_player_get_frame_start(
	LfVideoPlayer *self,
	guint          frame
){
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0.0);

	if (self->starts == NULL)
		return 0.0;
	return self->starts[MIN(frame, self->frame_count)];
}

/* ------------------------------------------------------------------ */
/* the clock                                                           */

gboolean
lf_video_player_advance(
	LfVideoPlayer *self,
	gdouble        dt
){
	g_autoptr(GError) error = NULL;
	GBytes *rgba;
	guint target;

	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), FALSE);

	if (self->finished || self->starts == NULL)
		return FALSE;

	/* 1. the position; a negative or NaN step does not move it */
	if (dt > 0.0)
		self->position += dt;

	/* 2. the frame whose time has come; at the end the last one stays */
	target = self->frame;
	while (target + 1 < self->frame_count && self->starts[target + 1] <= self->position)
		target++;
	if (self->position >= self->starts[self->frame_count]) {
		self->position = self->starts[self->frame_count];
		self->finished = TRUE;
	}
	if (target == self->frame)
		return FALSE;

	/* 3. decode; the readers apply every delta between the frames */
	rgba = decode_rgba(self, target, &error);
	if (rgba == NULL) {
		g_warning("video %s: frame %u: %s; playback ends",
		          self->name, target, error->message);
		self->finished = TRUE;
		return FALSE;
	}
	g_clear_pointer(&self->rgba, g_bytes_unref);
	self->rgba = rgba;
	self->frame = target;
	self->texture_dirty = TRUE;
	return TRUE;
}

GBytes *
lf_video_player_get_frame_rgba(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), NULL);

	return self->rgba;
}

gboolean
lf_video_player_is_finished(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), TRUE);

	return self->finished;
}

void
lf_video_player_skip(LfVideoPlayer *self)
{
	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	if (self->finished)
		return;
	self->finished = TRUE;
	self->skipped = TRUE;
}

gboolean
lf_video_player_was_skipped(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), FALSE);

	return self->skipped;
}

/* ------------------------------------------------------------------ */
/* GPU-free presentation helpers                                       */

gboolean
lf_video_player_compute_rect(
	guint   frame_width,
	guint   frame_height,
	gint    screen_width,
	gint    screen_height,
	gfloat  scale,
	gfloat *rect
){
	gfloat scale_x;
	gfloat scale_y;
	gfloat fit;
	gfloat width;
	gfloat height;

	g_return_val_if_fail(rect != NULL, FALSE);

	rect[0] = rect[1] = rect[2] = rect[3] = 0.0f;
	if (frame_width == 0 || frame_height == 0 || screen_width <= 0 || screen_height <= 0)
		return FALSE;

	/* the smaller scale fits both axes; the other axis gets bars; a
	 * given scale (the UI's) is used unless it would not fit */
	scale_x = (gfloat)screen_width / (gfloat)frame_width;
	scale_y = (gfloat)screen_height / (gfloat)frame_height;
	fit = MIN(scale_x, scale_y);
	scale = scale > 0.0f ? MIN(scale, fit) : fit;
	width = (gfloat)frame_width * scale;
	height = (gfloat)frame_height * scale;
	rect[0] = ((gfloat)screen_width - width) * 0.5f;
	rect[1] = ((gfloat)screen_height - height) * 0.5f;
	rect[2] = width;
	rect[3] = height;
	return TRUE;
}

gsize
lf_video_player_get_audio_length(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0);

	return self->pcm_length * LF_VIDEO_AUDIO_UPSAMPLE;
}

/* a timeline sample, silence outside it */
static gint
pcm_at(
	LfVideoPlayer *self,
	gsize          index
){
	if (index >= self->pcm_length)
		return 0x80;
	return (gint)self->pcm[index];
}

gsize
lf_video_player_read_audio(
	LfVideoPlayer *self,
	gsize          offset,
	gint16        *out,
	gsize          count
){
	gsize length;
	gsize inside;
	gsize i;

	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0);
	g_return_val_if_fail(out != NULL || count == 0, 0);

	length = lf_video_player_get_audio_length(self);
	inside = 0;
	for (i = 0; i < count; i++) {
		gsize t;
		gsize s;
		gint a;
		gint b;
		gint value;

		t = offset + i;
		if (t >= length) {
			out[i] = 0;
			continue;
		}
		/* linear interpolation between the 11025 Hz samples */
		s = t / LF_VIDEO_AUDIO_UPSAMPLE;
		a = pcm_at(self, s);
		b = pcm_at(self, s + 1);
		value = a * LF_VIDEO_AUDIO_UPSAMPLE +
		        (b - a) * (gint)(t % LF_VIDEO_AUDIO_UPSAMPLE);
		/* unsigned 8-bit (scaled by the upsample factor) -> signed 16-bit */
		value = (value - 0x80 * LF_VIDEO_AUDIO_UPSAMPLE) * (256 / LF_VIDEO_AUDIO_UPSAMPLE);
		out[i] = (gint16)CLAMP(value, -32768, 32767);
		inside++;
	}
	return inside;
}

gsize
lf_video_player_sync_audio_cursor(
	gsize   cursor,
	gsize   queued,
	gdouble position
){
	gdouble heard;
	gdouble target;

	if (!(position > 0.0))
		position = 0.0;
	target = position * (gdouble)LF_VIDEO_AUDIO_RATE;

	/* what plays now: the cursor minus the samples still queued */
	heard = (gdouble)cursor - (gdouble)queued;
	if (heard < 0.0)
		heard = 0.0;
	if (ABS(heard - target) <= LF_VIDEO_AUDIO_MAX_DRIFT * (gdouble)LF_VIDEO_AUDIO_RATE)
		return cursor;
	return (gsize)(target + 0.5);
}

/* ------------------------------------------------------------------ */
/* presentation                                                        */

/* uploads the current frame when it changed; FALSE without a texture */
static gboolean
upload_frame(LfVideoPlayer *self)
{
	const guint8 *pixels;
	gsize size;

	if (self->rgba == NULL)
		return FALSE;
	pixels = (const guint8 *)g_bytes_get_data(self->rgba, &size);
	if (size < (gsize)self->width * self->height * 4)
		return FALSE;

	if (self->texture == NULL) {
		g_autoptr(GrlImage) image = NULL;

		image = grl_image_new_from_pixels((gint)self->width, (gint)self->height,
		                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
		if (image == NULL)
			return FALSE;
		self->texture = grl_texture_new_from_image(image);
		if (self->texture == NULL)
			return FALSE;
		/* Daggerfall's pixel art: no smoothing (DFU's default filter) */
		grl_texture_set_filter(self->texture, GRL_TEXTURE_FILTER_POINT);
		self->texture_dirty = FALSE;
		return TRUE;
	}
	if (self->texture_dirty) {
		GrlRectangle all;

		all.x = 0.0f;
		all.y = 0.0f;
		all.width = (gfloat)self->width;
		all.height = (gfloat)self->height;
		grl_texture_update_rec(self->texture, &all, pixels);
		self->texture_dirty = FALSE;
	}
	return TRUE;
}

void
lf_video_player_draw(
	LfVideoPlayer *self,
	gint           screen_width,
	gint           screen_height
){
	lf_video_player_draw_scaled(self, screen_width, screen_height, 0.0f);
}

void
lf_video_player_draw_scaled(
	LfVideoPlayer *self,
	gint           screen_width,
	gint           screen_height,
	gfloat         scale
){
	GrlColor black;
	GrlColor white;
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	gfloat rect[4];

	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	/* 1. the black screen behind the bars */
	black.r = black.g = black.b = 0;
	black.a = 255;
	grl_draw_rectangle(0, 0, screen_width, screen_height, &black);

	/* 2. the frame, aspect kept, centred */
	if (!lf_video_player_compute_rect(self->width, self->height,
	                                  screen_width, screen_height, scale, rect))
		return;
	if (!upload_frame(self))
		return;
	src.x = 0.0f;
	src.y = 0.0f;
	src.width = (gfloat)self->width;
	src.height = (gfloat)self->height;
	dst.x = rect[0];
	dst.y = rect[1];
	dst.width = rect[2];
	dst.height = rect[3];
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = white.g = white.b = white.a = 255;
	grl_draw_texture_pro(self->texture, &src, &dst, &origin, 0.0f, &white);
}

/* stops and drops the sound stream */
static void
close_stream(LfVideoPlayer *self)
{
	if (self->stream == NULL)
		return;
	grl_audio_stream_stop(self->stream);
	g_clear_object(&self->stream);
}

/* opens the stream at the picture's position; FALSE when silent */
static gboolean
open_stream(LfVideoPlayer *self)
{
	GrlAudioDevice *device;

	if (self->stream != NULL)
		return TRUE;
	if (self->audio_failed)
		return FALSE;

	device = grl_audio_device_get_default();
	if (device == NULL || !grl_audio_device_is_ready(device)) {
		g_debug("video %s: no audio device; playing silently", self->name);
		self->audio_failed = TRUE;
		return FALSE;
	}

	/*
	 * raylib streams take exactly one sub-buffer per update; make it
	 * the size this player writes (LrgProceduralAudio's size too, so
	 * later procedural streams keep working)
	 */
	grl_audio_stream_set_default_buffer_size(LF_VIDEO_AUDIO_BUFFER);
	self->stream = grl_audio_stream_new(LF_VIDEO_AUDIO_RATE, 16, 1);
	if (self->stream == NULL || !grl_audio_stream_is_valid(self->stream)) {
		g_debug("video %s: no audio stream; playing silently", self->name);
		g_clear_object(&self->stream);
		self->audio_failed = TRUE;
		return FALSE;
	}
	self->audio_cursor = (gsize)(self->position * (gdouble)LF_VIDEO_AUDIO_RATE + 0.5);
	grl_audio_stream_play(self->stream);
	return TRUE;
}

void
lf_video_player_update_audio(
	LfVideoPlayer *self,
	gfloat         volume
){
	gint16 buffer[LF_VIDEO_AUDIO_BUFFER];
	guint fills;

	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	/* 1. nothing to hear: FLC, a silent VID, or playback over */
	if (self->finished || self->pcm_length == 0) {
		close_stream(self);
		return;
	}
	if (!open_stream(self))
		return;

	grl_audio_stream_set_volume(self->stream, CLAMP(volume, 0.0f, 1.0f));

	/* 2. follow the picture: two sub-buffers may be queued ahead */
	self->audio_cursor = lf_video_player_sync_audio_cursor(self->audio_cursor,
	                                                       (gsize)LF_VIDEO_AUDIO_BUFFER * 3 / 2,
	                                                       self->position);

	/* 3. refill every buffer the device has played */
	for (fills = 0; fills < 2 && grl_audio_stream_is_processed(self->stream); fills++) {
		lf_video_player_read_audio(self, self->audio_cursor, buffer, LF_VIDEO_AUDIO_BUFFER);
		grl_audio_stream_update(self->stream, buffer, LF_VIDEO_AUDIO_BUFFER);
		self->audio_cursor += LF_VIDEO_AUDIO_BUFFER;
	}
}

void
lf_video_player_release_gpu(LfVideoPlayer *self)
{
	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	close_stream(self);
	g_clear_object(&self->texture);
	/* a later draw uploads the current frame again */
	self->texture_dirty = TRUE;
}
