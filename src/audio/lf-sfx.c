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

#include <string.h>
#include <libregnum.h>

/* the bank of decoded clips inside the private audio manager */
#define LF_SFX_BANK "librefall-sfx"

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
};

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

		sfx_attenuation(&attenuation);
		positional = position != NULL && positional_enabled(self);
		voice = lrg_audio_manager_play_sound_at(self->manager, LF_SFX_BANK, name,
		                                        positional ? position : NULL,
		                                        CLAMP(volume, 0.0f, 1.0f) * configured_volume(self),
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
	g_return_if_fail(LF_IS_SFX(self));

	if (self->manager == NULL)
		return;
#ifdef LRG_AUDIO_HAS_POSITIONAL
	lrg_audio_manager_stop_all_voices(self->manager);
#endif
	lrg_audio_manager_stop_all_sounds(self->manager);
}
