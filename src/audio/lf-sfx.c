/*
 * lf-sfx.c - sound effect playback with positional attenuation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.8 (audio).  Plays LfSoundLibrary clips through a private
 * LrgAudioManager: one sound bank ("librefall-sfx", sound names are the
 * clip indices) filled lazily, one libregnum voice per request, the
 * camera as the listener.  Attenuation follows Daggerfall Unity's
 * DaggerfallAudioSource / EnemySounds set-up (MIT, Copyright (C)
 * 2009-2023 Daggerfall Workshop): linear rolloff between
 * LF_SFX_MIN_DISTANCE and LF_SFX_MAX_DISTANCE, full spatial blend.  See
 * docs/audio/sound-effects.org.
 *
 * Positional voices need libregnum's LRG_AUDIO_HAS_POSITIONAL API; built
 * against an older libregnum every sound plays flat through the bank.
 */

#include "librefall.h"
#include "audio/lf-audio-muffle-private.h"
#include "physics/lf-physics-private.h"

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* the bank of decoded clips inside the private audio manager */
#define LF_SFX_BANK "librefall-sfx"

/* gaps G8: the occluded voices' low-pass cut-offs and volumes */
#define LF_SFX_MUFFLE_ONE_WALL       (900.0f)
#define LF_SFX_MUFFLE_TWO_WALLS      (400.0f)
#define LF_SFX_MUFFLE_ONE_WALL_GAIN  (0.65f)
#define LF_SFX_MUFFLE_TWO_WALLS_GAIN (0.4f)

struct _LfSfx {
	GObject          parent_instance;

	LfConfig        *config;      /* owned */
	LfSoundLibrary  *library;     /* owned */
	LfSession       *session;     /* weak */
	gulong           sound_id;    /* LfSession::sound handler */
	LfSoundEvents   *events;      /* owned while attached */

	gboolean         device;      /* an audio device is open */
	LrgAudioManager *manager;     /* owned, only with a device */
	LrgSoundBank    *bank;        /* owned, only with a device */
	GHashTable      *failed;      /* clips that could not be loaded */

	gfloat           listener_position[3];
	gfloat           listener_forward[3];

	/* windmill loops: one voice per stable key, restarted when it ends */
	GPtrArray       *loops;       /* SfxLoop*, owned */
};

/* one emitter held across frames (Windmills of Daggerfall's looping sources) */
typedef struct {
	guint64  key;
	gint     clip;
	guint    voice;
	gfloat   position[3];
	gfloat   min_distance;
	gfloat   max_distance;
	gfloat   rolloff;
	gfloat   volume;
	gboolean touched;
	gboolean started;     /* flat path: played once, not stacked each frame */
} SfxLoop;

enum {
	SIGNAL_PLAYED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfSfx, lf_sfx, G_TYPE_OBJECT)

static void
detach(LfSfx *self)
{
	if (self->session != NULL && self->sound_id != 0)
		g_signal_handler_disconnect(self->session, self->sound_id);
	self->sound_id = 0;
	g_clear_object(&self->events);
	g_clear_weak_pointer(&self->session);
}

static void
lf_sfx_dispose(GObject *object)
{
	LfSfx *self;

	self = LF_SFX(object);
	detach(self);
	if (self->loops != NULL && self->manager != NULL) {
		guint i;

		for (i = 0; i < self->loops->len; i++) {
			SfxLoop *loop;

			loop = (SfxLoop *)g_ptr_array_index(self->loops, i);
#ifdef LRG_AUDIO_HAS_POSITIONAL
			if (loop->voice != 0)
				lrg_audio_manager_stop_voice(self->manager, loop->voice);
#else
			(void)loop;
#endif
		}
	}
	g_clear_pointer(&self->loops, g_ptr_array_unref);
	if (self->manager != NULL) {
#ifdef LRG_AUDIO_HAS_POSITIONAL
		lrg_audio_manager_stop_all_voices(self->manager);
#endif
		lrg_audio_manager_stop_all_sounds(self->manager);
	}
	g_clear_object(&self->manager);
	g_clear_object(&self->bank);
	g_clear_pointer(&self->failed, g_hash_table_unref);
	g_clear_object(&self->library);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_sfx_parent_class)->dispose(object);
}

static void
lf_sfx_class_init(LfSfxClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_sfx_dispose;

	/* documented in lf-sfx.h */
	signals[SIGNAL_PLAYED] = g_signal_new("played", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4,
		G_TYPE_INT, G_TYPE_UINT, G_TYPE_FLOAT, G_TYPE_FLOAT);
}

static void
lf_sfx_init(LfSfx *self)
{
	self->failed = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->loops = g_ptr_array_new_with_free_func(g_free);
	self->listener_forward[2] = 1.0f;
}

/*
 * lf_sfx_new_full:
 * With @open_device the default graylib audio device is opened (first
 * use) and checked; a machine without one keeps a silent LfSfx.  The
 * manager is private, not lrg_audio_manager_get_default(), so the game's
 * sounds never mix with another user's banks or volumes; its own
 * master/SFX channels stay at 1 and LfSfx applies the configuration per
 * request (the device master volume is left alone).
 */
LfSfx *
lf_sfx_new_full(
	LfConfig       *config,
	LfSoundLibrary *library,
	gboolean        open_device
){
	LfSfx *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(library), NULL);

	self = (LfSfx *)g_object_new(LF_TYPE_SFX, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->library = (LfSoundLibrary *)g_object_ref(library);

	if (open_device) {
		self->device = grl_audio_device_is_ready(grl_audio_device_get_default());
		if (self->device) {
			self->manager = (LrgAudioManager *)g_object_new(LRG_TYPE_AUDIO_MANAGER, NULL);
			self->bank = lrg_sound_bank_new(LF_SFX_BANK);
			lrg_audio_manager_add_bank(self->manager, self->bank);
		} else {
			g_debug("sfx: no audio device, sound effects are off");
		}
	}
	return self;
}

LfSfx *
lf_sfx_new(
	LfConfig       *config,
	LfSoundLibrary *library
){
	return lf_sfx_new_full(config, library, TRUE);
}

gboolean
lf_sfx_has_device(LfSfx *self)
{
	g_return_val_if_fail(LF_IS_SFX(self), FALSE);

	return self->device;
}

LfSoundLibrary *
lf_sfx_get_library(LfSfx *self)
{
	g_return_val_if_fail(LF_IS_SFX(self), NULL);

	return self->library;
}

LfSoundEvents *
lf_sfx_get_events(LfSfx *self)
{
	g_return_val_if_fail(LF_IS_SFX(self), NULL);

	return self->events;
}

/* ---------------------------------------------------------------- */
/* sessions                                                           */
/* ---------------------------------------------------------------- */

/* LfSession::sound -> lf_sfx_play() */
static void
on_session_sound(
	LfSession *session,
	gint       clip,
	gboolean   positional,
	gdouble    x,
	gdouble    y,
	gdouble    z,
	gdouble    volume,
	gpointer   user_data
){
	gfloat position[3];

	(void)session;
	position[0] = (gfloat)x;
	position[1] = (gfloat)y;
	position[2] = (gfloat)z;
	lf_sfx_play(LF_SFX(user_data), clip, positional ? position : NULL, (gfloat)volume);
}

/*
 * lf_sfx_attach_session:
 * Detaches from the previous session (its LfSoundEvents goes with it)
 * and, for a new one, plays its sound requests and creates the events
 * translator that turns hooks into requests.
 */
void
lf_sfx_attach_session(
	LfSfx     *self,
	LfSession *session
){
	g_return_if_fail(LF_IS_SFX(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (session == self->session && (session == NULL || self->events != NULL))
		return;

	detach(self);
	if (session == NULL)
		return;

	g_set_weak_pointer(&self->session, session);
	self->sound_id = g_signal_connect(session, "sound", G_CALLBACK(on_session_sound), self);
	self->events = lf_sound_events_new(session, self->library);
}

/* ---------------------------------------------------------------- */
/* listener and attenuation                                           */
/* ---------------------------------------------------------------- */

void
lf_sfx_set_listener(
	LfSfx        *self,
	const gfloat *position,
	const gfloat *forward
){
	g_return_if_fail(LF_IS_SFX(self));
	g_return_if_fail(position != NULL);
	g_return_if_fail(forward != NULL);

	memcpy(self->listener_position, position, sizeof(gfloat) * 3);
	memcpy(self->listener_forward, forward, sizeof(gfloat) * 3);
#ifdef LRG_AUDIO_HAS_POSITIONAL
	if (self->manager != NULL)
		lrg_audio_manager_set_listener(self->manager, position, forward, NULL);
#endif
}

void
lf_sfx_get_listener(
	LfSfx  *self,
	gfloat *out_position,
	gfloat *out_forward
){
	g_return_if_fail(LF_IS_SFX(self));

	if (out_position != NULL)
		memcpy(out_position, self->listener_position, sizeof(gfloat) * 3);
	if (out_forward != NULL)
		memcpy(out_forward, self->listener_forward, sizeof(gfloat) * 3);
}

/* audio.sfx-volume x audio.master-volume */
static gfloat
configured_volume(LfSfx *self)
{
	gdouble sfx;
	gdouble master;

	g_object_get(self->config, "audio-sfx-volume", &sfx, "audio-master-volume", &master, NULL);
	return (gfloat)CLAMP(sfx * master, 0.0, 1.0);
}

#ifdef LRG_AUDIO_HAS_POSITIONAL
static gboolean
positional_enabled(LfSfx *self)
{
	gboolean positional;

	g_object_get(self->config, "audio-positional-sfx", &positional, NULL);
	return positional;
}

/* DFU's 3D preset with the linear rolloff of EnemySounds */
static void
sfx_attenuation(LrgAudioAttenuation *out)
{
	out->min_distance = LF_SFX_MIN_DISTANCE;
	out->max_distance = LF_SFX_MAX_DISTANCE;
	out->rolloff = 0.0f;
	out->spatial_blend = 1.0f;
}
#endif

/*
 * lf_sfx_compute:
 * The configured volume, times the attenuation gain of a positional
 * sound (when audio.positional-sfx is on); the pan from the listener.
 */
gfloat
lf_sfx_compute(
	LfSfx        *self,
	const gfloat *position,
	gfloat        volume,
	gfloat       *out_pan
){
	gfloat gain;
	gfloat pan;

	g_return_val_if_fail(LF_IS_SFX(self), 0.0f);

	gain = 1.0f;
	pan = 0.0f;
#ifdef LRG_AUDIO_HAS_POSITIONAL
	if (position != NULL && positional_enabled(self)) {
		LrgAudioAttenuation attenuation;

		sfx_attenuation(&attenuation);
		lrg_audio_compute_spatial(self->listener_position, self->listener_forward, NULL,
		                          position, &attenuation, &gain, &pan);
	}
#else
	(void)position;
#endif

	if (out_pan != NULL)
		*out_pan = pan;
	return CLAMP(volume, 0.0f, 1.0f) * configured_volume(self) * gain;
}

/* ---------------------------------------------------------------- */
/* playback                                                           */
/* ---------------------------------------------------------------- */

/*
 * ensure_clip:
 * Decodes a clip into the bank on first use: WAV image from the library
 * (mod override or DAGGER.SND), LrgWaveData, then a GrlSound converted
 * to the device format.  A clip that fails (unknown index, empty
 * record, broken override) is remembered and not retried.
 */
static gboolean
ensure_clip(
	LfSfx       *self,
	gint         clip,
	const gchar *name
){
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(LrgWaveData) wave = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *data;
	gsize size;

	if (lrg_sound_bank_contains(self->bank, name))
		return TRUE;
	if (g_hash_table_contains(self->failed, GINT_TO_POINTER(clip)))
		return FALSE;

	wav = lf_sound_library_get_wav(self->library, clip, &error);
	if (wav != NULL) {
		data = (const guint8 *)g_bytes_get_data(wav, &size);
		if (size > LF_SND_WAV_HEADER_SIZE)
			wave = lrg_wave_data_new_from_memory(".wav", data, size, &error);
	}
	if (wave == NULL || !lrg_sound_bank_add_from_wave(self->bank, name, wave)) {
		g_debug("sfx: clip %d (%s) cannot play: %s", clip,
		        lf_sound_clip_get_name(clip) != NULL ? lf_sound_clip_get_name(clip) : "unnamed",
		        error != NULL ? error->message : "no samples");
		g_hash_table_add(self->failed, GINT_TO_POINTER(clip));
		return FALSE;
	}
	return TRUE;
}

#ifdef LRG_AUDIO_HAS_POSITIONAL
/*
 * walls_between:
 * Gaps G8 (U14.6): the solid surfaces (0 .. 2) between the listener and a
 * positional sound, when audio.occlusion is on and the session has a
 * collision world.  The emitter's side is pulled 0.25 m toward the
 * listener and lifted 0.4 m so the wall or ground it stands on does not
 * count.
 */
static guint
walls_between(
	LfSfx        *self,
	const gfloat *position
){
	LfWorld *world;
	LfCollisionWorld *collision;
	gfloat target[3];
	gfloat toward[3];
	gfloat length;
	gboolean on;
	guint k;

	on = FALSE;
	g_object_get(self->config, "audio-occlusion", &on, NULL);
	if (!on || self->session == NULL)
		return 0;
	world = lf_session_get_world(self->session);
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (collision == NULL)
		return 0;

	for (k = 0; k < 3; k++)
		toward[k] = self->listener_position[k] - position[k];
	length = sqrtf(toward[0] * toward[0] + toward[1] * toward[1] + toward[2] * toward[2]);
	if (length < 0.5f)
		return 0;
	for (k = 0; k < 3; k++)
		target[k] = position[k] + toward[k] / length * 0.25f;
	target[1] += 0.4f;
	return lf_collision_world_count_walls(collision, self->listener_position, target, 2);
}

/*
 * ensure_muffled:
 * The clip's muffled copy for @walls (1 or 2) in the bank under
 * "<clip>~m<walls>", made once; FALSE when it cannot be built (the
 * voice then plays unfiltered).
 */
static gboolean
ensure_muffled(
	LfSfx       *self,
	gint         clip,
	guint        walls,
	const gchar *name
){
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(LrgWaveData) wave = NULL;
	g_autoptr(LrgWaveData) muffled = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *data;
	gsize size;

	if (lrg_sound_bank_contains(self->bank, name))
		return TRUE;
	wav = lf_sound_library_get_wav(self->library, clip, &error);
	if (wav == NULL)
		return FALSE;
	data = (const guint8 *)g_bytes_get_data(wav, &size);
	if (size <= LF_SND_WAV_HEADER_SIZE)
		return FALSE;
	wave = lrg_wave_data_new_from_memory(".wav", data, size, &error);
	if (wave == NULL)
		return FALSE;
	muffled = lf_audio_muffle_wave(wave, walls == 1 ? LF_SFX_MUFFLE_ONE_WALL : LF_SFX_MUFFLE_TWO_WALLS,
	                               &error);
	if (muffled == NULL || !lrg_sound_bank_add_from_wave(self->bank, name, muffled)) {
		g_debug("sfx: clip %d cannot be muffled: %s", clip,
		        error != NULL ? error->message : "no samples");
		return FALSE;
	}
	return TRUE;
}
#endif

/*
 * lf_sfx_play:
 * Computes the volume (config x request x attenuation), skips silent
 * requests, loads the clip and starts a voice.
 */
gboolean
lf_sfx_play(
	LfSfx        *self,
	gint          clip,
	const gfloat *position,
	gfloat        volume
){
	g_autofree gchar *name = NULL;
	gfloat effective;
	gfloat pan;
	guint voice;

	g_return_val_if_fail(LF_IS_SFX(self), FALSE);

	if (clip < 0 || !self->device)
		return FALSE;

	effective = lf_sfx_compute(self, position, volume, &pan);
	if (effective <= 0.0f)
		return FALSE;

	name = g_strdup_printf("%d", clip);
	if (!ensure_clip(self, clip, name))
		return FALSE;

	voice = 0;
#ifdef LRG_AUDIO_HAS_POSITIONAL
	{
		LrgAudioAttenuation attenuation;
		gboolean positional;

		const gchar *played;
		g_autofree gchar *muffled_name = NULL;
		gfloat level;
		guint walls;

		sfx_attenuation(&attenuation);
		positional = position != NULL && positional_enabled(self);

		/* gaps G8: a voice behind walls starts from a muffled copy, quieter */
		played = name;
		level = CLAMP(volume, 0.0f, 1.0f) * configured_volume(self);
		walls = positional ? walls_between(self, position) : 0;
		if (walls > 0) {
			muffled_name = g_strdup_printf("%s~m%u", name, walls);
			if (ensure_muffled(self, clip, walls, muffled_name)) {
				played = muffled_name;
				level *= walls == 1 ? LF_SFX_MUFFLE_ONE_WALL_GAIN : LF_SFX_MUFFLE_TWO_WALLS_GAIN;
				effective *= walls == 1 ? LF_SFX_MUFFLE_ONE_WALL_GAIN : LF_SFX_MUFFLE_TWO_WALLS_GAIN;
			}
		}
		voice = lrg_audio_manager_play_sound_at(self->manager, LF_SFX_BANK, played,
		                                        positional ? position : NULL, level,
		                                        &attenuation);
		if (voice == 0)
			return FALSE;
	}
#else
	{
		GrlSound *sound;

		/* flat: the bank sound's own volume, overlapping instances */
		sound = lrg_sound_bank_get(self->bank, name);
		if (sound == NULL)
			return FALSE;
		grl_sound_set_volume(sound, effective);
		grl_sound_set_pan(sound, 0.0f);
		if (!lrg_audio_manager_play_sound_multi(self->manager, LF_SFX_BANK, name))
			return FALSE;
	}
#endif

	g_signal_emit(self, signals[SIGNAL_PLAYED], 0, clip, voice, effective, pan);
	return TRUE;
}

/*
 * lf_sfx_play_bytes:
 * A clip the library does not have (Rosy's organ).  Flat: the pack
 * plays it on an AudioSource with no position.  The bank keeps @name,
 * so a second tune does not decode again.
 */
gboolean
lf_sfx_play_bytes(
	LfSfx       *self,
	const gchar *name,
	const gchar *file_type,
	GBytes      *bytes,
	gfloat       volume
){
	const guint8 *data;
	gsize size;
	g_autoptr(GError) error = NULL;
	gfloat effective;
	gfloat pan;
	guint voice;

	g_return_val_if_fail(LF_IS_SFX(self), FALSE);
	g_return_val_if_fail(name != NULL && file_type != NULL && bytes != NULL, FALSE);

	if (!self->device || self->bank == NULL || self->manager == NULL)
		return FALSE;

	voice = 0;
	if (lrg_sound_bank_get(self->bank, name) == NULL) {
		data = (const guint8 *)g_bytes_get_data(bytes, &size);
		if (!lrg_sound_bank_load_from_memory(self->bank, name, file_type, data, size, &error)) {
			g_debug("sfx: %s did not load: %s", name,
			        error != NULL ? error->message : "no samples");
			return FALSE;
		}
	}

	effective = lf_sfx_compute(self, NULL, volume, &pan);
	if (effective <= 0.0f)
		return FALSE;

#ifdef LRG_AUDIO_HAS_POSITIONAL
	{
		LrgAudioAttenuation attenuation;
		gfloat level;

		sfx_attenuation(&attenuation);
		level = CLAMP(volume, 0.0f, 1.0f) * configured_volume(self);
		voice = lrg_audio_manager_play_sound_at(self->manager, LF_SFX_BANK, name, NULL, level,
		                                        &attenuation);
		if (voice == 0)
			return FALSE;
	}
#else
	{
		GrlSound *sound;

		sound = lrg_sound_bank_get(self->bank, name);
		if (sound == NULL)
			return FALSE;
		grl_sound_set_volume(sound, effective);
		grl_sound_set_pan(sound, 0.0f);
		if (!lrg_audio_manager_play_sound_multi(self->manager, LF_SFX_BANK, name))
			return FALSE;
	}
#endif

	g_signal_emit(self, signals[SIGNAL_PLAYED], 0, -1, voice, effective, pan);
	return TRUE;
}

/* the loop held under @key, or NULL */
static SfxLoop *
find_loop(
	LfSfx   *self,
	guint64  key
){
	guint i;

	for (i = 0; i < self->loops->len; i++) {
		SfxLoop *loop;

		loop = (SfxLoop *)g_ptr_array_index(self->loops, i);
		if (loop->key == key)
			return loop;
	}
	return NULL;
}

#ifdef LRG_AUDIO_HAS_POSITIONAL
/*
 * start_loop_voice:
 * One new voice of @loop's clip on its own curve.  A finished voice is
 * released first (lrg_audio_manager_update), so the restart does not
 * pile a dead alias on the live one.  FALSE when the clip will not load
 * or the device starts nothing; a silent configured volume is not a
 * failure (the request stays, and a later frame can start it).
 */
static gboolean
start_loop_voice(
	LfSfx   *self,
	SfxLoop *loop
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *muffled_name = NULL;
	LrgAudioAttenuation attenuation;
	const gchar *played;
	gfloat level;
	gfloat gain;
	gfloat pan;
	guint walls;
	guint voice;
	gboolean positional;

	name = g_strdup_printf("%d", loop->clip);
	if (!ensure_clip(self, loop->clip, name))
		return FALSE;

	level = CLAMP(loop->volume, 0.0f, 1.0f) * configured_volume(self);
	if (level <= 0.0f)
		return TRUE;

	attenuation.min_distance = loop->min_distance;
	attenuation.max_distance = loop->max_distance;
	attenuation.rolloff = loop->rolloff;
	attenuation.spatial_blend = 1.0f;
	positional = positional_enabled(self);

	/* the same wall copy a one-shot uses; a mill behind a wall starts muffled */
	played = name;
	walls = positional ? walls_between(self, loop->position) : 0;
	if (walls > 0) {
		muffled_name = g_strdup_printf("%s~m%u", name, walls);
		if (ensure_muffled(self, loop->clip, walls, muffled_name)) {
			played = muffled_name;
			level *= walls == 1 ? LF_SFX_MUFFLE_ONE_WALL_GAIN : LF_SFX_MUFFLE_TWO_WALLS_GAIN;
		}
	}

	if (loop->voice != 0)
		lf_sfx_update(self);
	voice = lrg_audio_manager_play_sound_at(self->manager, LF_SFX_BANK, played,
	                                        positional ? loop->position : NULL, level,
	                                        &attenuation);
	if (voice == 0)
		return FALSE;
	loop->voice = voice;
	gain = 1.0f;
	pan = 0.0f;
	if (positional)
		lrg_audio_compute_spatial(self->listener_position, self->listener_forward, NULL,
		                          loop->position, &attenuation, &gain, &pan);
	g_signal_emit(self, signals[SIGNAL_PLAYED], 0, loop->clip, voice, level * gain, pan);
	return TRUE;
}
#endif

void
lf_sfx_loops_begin(LfSfx *self)
{
	guint i;

	g_return_if_fail(LF_IS_SFX(self));

	for (i = 0; i < self->loops->len; i++)
		((SfxLoop *)g_ptr_array_index(self->loops, i))->touched = FALSE;
}

/*
 * lf_sfx_loop_at:
 * Finds or creates the loop for @key, marks it wanted this frame and
 * keeps its voice going.  With positional audio a finished voice is
 * started again.  Without it (or with audio.positional-sfx off) the
 * clip is started once: graylib cannot loop, and stacking a new flat
 * copy every frame would pile the sound up.  No device: remembered.
 */
gboolean
lf_sfx_loop_at(
	LfSfx        *self,
	guint64       key,
	gint          clip,
	const gfloat *position,
	gfloat        min_distance,
	gfloat        max_distance,
	gfloat        rolloff,
	gfloat        volume
){
	SfxLoop *loop;
	gboolean fresh;

	g_return_val_if_fail(LF_IS_SFX(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (clip < 0)
		return FALSE;

	loop = find_loop(self, key);
	fresh = loop == NULL;
	if (fresh) {
		loop = g_new0(SfxLoop, 1);
		loop->key = key;
		g_ptr_array_add(self->loops, loop);
	}
	if (loop->clip != clip && (loop->voice != 0 || loop->started)) {
#ifdef LRG_AUDIO_HAS_POSITIONAL
		if (self->manager != NULL && loop->voice != 0)
			lrg_audio_manager_stop_voice(self->manager, loop->voice);
#endif
		loop->voice = 0;
		loop->started = FALSE;
	}
	loop->clip = clip;
	loop->position[0] = position[0];
	loop->position[1] = position[1];
	loop->position[2] = position[2];
	loop->min_distance = min_distance;
	loop->max_distance = max_distance;
	loop->rolloff = rolloff;
	loop->volume = volume;
	loop->touched = TRUE;

	if (!self->device || self->manager == NULL || self->bank == NULL)
		return TRUE;

#ifdef LRG_AUDIO_HAS_POSITIONAL
	if (loop->voice != 0 && lrg_audio_manager_is_voice_playing(self->manager, loop->voice)) {
		if (positional_enabled(self))
			lrg_audio_manager_set_voice_position(self->manager, loop->voice, loop->position);
		return TRUE;
	}
	/* flat: one start, then leave it; a restart every frame would stack */
	if (!positional_enabled(self) && loop->voice != 0)
		return TRUE;
	if (!start_loop_voice(self, loop)) {
		if (fresh)
			g_ptr_array_remove(self->loops, loop);
		return FALSE;
	}
	return TRUE;
#else
	{
		g_autofree gchar *name = NULL;
		GrlSound *sound;
		gfloat effective;

		if (loop->started)
			return TRUE;
		name = g_strdup_printf("%d", clip);
		if (!ensure_clip(self, clip, name)) {
			if (fresh)
				g_ptr_array_remove(self->loops, loop);
			return FALSE;
		}
		effective = CLAMP(volume, 0.0f, 1.0f) * configured_volume(self);
		if (effective <= 0.0f)
			return TRUE;
		sound = lrg_sound_bank_get(self->bank, name);
		if (sound == NULL) {
			if (fresh)
				g_ptr_array_remove(self->loops, loop);
			return FALSE;
		}
		grl_sound_set_volume(sound, effective);
		grl_sound_set_pan(sound, 0.0f);
		if (!lrg_audio_manager_play_sound_multi(self->manager, LF_SFX_BANK, name)) {
			if (fresh)
				g_ptr_array_remove(self->loops, loop);
			return FALSE;
		}
		loop->started = TRUE;
		g_signal_emit(self, signals[SIGNAL_PLAYED], 0, clip, 0, effective, 0.0f);
		return TRUE;
	}
#endif
}

void
lf_sfx_loops_end(LfSfx *self)
{
	gint i;

	g_return_if_fail(LF_IS_SFX(self));

	for (i = (gint)self->loops->len - 1; i >= 0; i--) {
		SfxLoop *loop;

		loop = (SfxLoop *)g_ptr_array_index(self->loops, (guint)i);
		if (loop->touched)
			continue;
#ifdef LRG_AUDIO_HAS_POSITIONAL
		if (self->manager != NULL && loop->voice != 0)
			lrg_audio_manager_stop_voice(self->manager, loop->voice);
#endif
		g_ptr_array_remove_index(self->loops, (guint)i);
	}
}

gboolean
lf_sfx_get_loop(
	LfSfx   *self,
	guint64  key,
	gint    *out_clip,
	gfloat  *out_position,
	gfloat  *out_min,
	gfloat  *out_max,
	gfloat  *out_rolloff,
	guint   *out_voice
){
	SfxLoop *loop;

	g_return_val_if_fail(LF_IS_SFX(self), FALSE);

	loop = find_loop(self, key);
	if (loop == NULL)
		return FALSE;
	if (out_clip != NULL)
		*out_clip = loop->clip;
	if (out_position != NULL) {
		out_position[0] = loop->position[0];
		out_position[1] = loop->position[1];
		out_position[2] = loop->position[2];
	}
	if (out_min != NULL)
		*out_min = loop->min_distance;
	if (out_max != NULL)
		*out_max = loop->max_distance;
	if (out_rolloff != NULL)
		*out_rolloff = loop->rolloff;
	if (out_voice != NULL)
		*out_voice = loop->voice;
	return TRUE;
}

/* frees finished voices and re-spatialises the rest */
void
lf_sfx_update(LfSfx *self)
{
	g_return_if_fail(LF_IS_SFX(self));

	if (self->manager != NULL)
		lrg_audio_manager_update(self->manager);
}

guint
lf_sfx_get_voice_count(LfSfx *self)
{
	g_return_val_if_fail(LF_IS_SFX(self), 0);

#ifdef LRG_AUDIO_HAS_POSITIONAL
	if (self->manager != NULL)
		return lrg_audio_manager_get_voice_count(self->manager);
#endif
	return 0;
}

void
lf_sfx_stop_all(LfSfx *self)
{
	guint i;

	g_return_if_fail(LF_IS_SFX(self));

	/* the voices are about to die; the records stay until loops_end */
	if (self->loops != NULL) {
		for (i = 0; i < self->loops->len; i++) {
			SfxLoop *loop;

			loop = (SfxLoop *)g_ptr_array_index(self->loops, i);
			loop->voice = 0;
			loop->started = FALSE;
		}
	}
	if (self->manager == NULL)
		return;
#ifdef LRG_AUDIO_HAS_POSITIONAL
	lrg_audio_manager_stop_all_voices(self->manager);
#endif
	lrg_audio_manager_stop_all_sounds(self->manager);
}
