/*
 * lf-sound-events-private.h - LfSoundEvents internals for tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.8 (audio).  The monster attract logic (DFU EnemySounds) as
 * per-enemy steps, so it can be tested without real enemies.  Not
 * installed, not introspected.
 */

#ifndef LF_SOUND_EVENTS_PRIVATE_H
#define LF_SOUND_EVENTS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* marks every attract timer unseen (start of a tick's scan) */
void
lf_sound_events_attract_begin(LfSoundEvents *self);

/*
 * one living enemy for one tick: @source is where it sounds, @ears the
 * player's eyes; returns the clip it requested or LF_SOUND_CLIP_NONE
 */
gint
lf_sound_events_attract_step(
	LfSoundEvents *self,
	guint64        load_id,
	gint           mobile_id,
	gint           move_sound,
	gint           bark_sound,
	const gfloat  *source,
	const gfloat  *ears,
	gfloat         delta
);

/* drops the timers of enemies not stepped since attract_begin */
void
lf_sound_events_attract_end(LfSoundEvents *self);

/* number of enemies with an attract timer */
guint
lf_sound_events_attract_get_count(LfSoundEvents *self);

G_END_DECLS

#endif /* LF_SOUND_EVENTS_PRIVATE_H */
