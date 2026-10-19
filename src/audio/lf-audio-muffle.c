/*
 * lf-audio-muffle.c - low-passed copies of clips for occluded voices
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "audio/lf-audio-muffle-private.h"

#include <libregnum.h>

LrgWaveData *
lf_audio_muffle_wave(
	LrgWaveData  *wave,
	gfloat        cutoff,
	GError      **error
){
	g_autoptr(LrgLowPass) filter = NULL;
	g_autofree gfloat *samples = NULL;
	LrgWaveData *out;
	gsize count;
	guint channels;
	guint rate;

	g_return_val_if_fail(LRG_IS_WAVE_DATA(wave), NULL);

	samples = lrg_wave_data_get_samples(wave, &count);
	channels = lrg_wave_data_get_channels(wave);
	rate = lrg_wave_data_get_sample_rate(wave);
	if (samples == NULL || count == 0 || channels == 0 || channels > LRG_AUDIO_EFFECT_MAX_CHANNELS ||
	    rate == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the clip has no samples to muffle");
		return NULL;
	}

	/* a whole-clip pass: the filter starts at its cut-off (no glide) and
	 * runs over every frame */
	filter = lrg_low_pass_new(CLAMP(cutoff, 80.0f, (gfloat)rate * 0.45f));
	lrg_low_pass_set_glide(filter, 0.0f);
	lrg_audio_effect_process(LRG_AUDIO_EFFECT(filter), samples, (guint)(count / channels), channels,
	                         rate);
	out = lrg_wave_data_new_from_samples(rate, 32, channels, (const guint8 *)samples,
	                                     count * sizeof(gfloat));
	if (out == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the muffled clip cannot be built");
	return out;
}
