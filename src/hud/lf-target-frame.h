/*
 * lf-target-frame.h - which foe the target frame shows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The foe target frame (its name, level and health bar)
 * shows the living foe the player looks at, else the foe the player hit
 * last for a while.  See docs/ui/hud-pieces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TARGET_FRAME_H
#define LF_TARGET_FRAME_H

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-entity.h"

G_BEGIN_DECLS

/**
 * LF_TARGET_FRAME_HIT_SECONDS:
 *
 * How long the foe hit last stays in the frame after the player looked
 * away (every hit restarts it).
 */
#define LF_TARGET_FRAME_HIT_SECONDS (8.0)

/**
 * LF_TARGET_FRAME_LOOK_SECONDS:
 *
 * How long a foe only looked at stays after the player looked away.
 */
#define LF_TARGET_FRAME_LOOK_SECONDS (1.0)

/**
 * LF_TARGET_FRAME_DEAD_SECONDS:
 *
 * How long a foe that died stays (with an empty bar).
 */
#define LF_TARGET_FRAME_DEAD_SECONDS (1.5)

#define LF_TYPE_TARGET_FRAME (lf_target_frame_get_type())

G_DECLARE_FINAL_TYPE(LfTargetFrame, lf_target_frame, LF, TARGET_FRAME, GObject)

/**
 * LfTargetFrame:
 *
 * The selection rule: a living foe under the crosshair is the target at
 * once; when the crosshair leaves it, a foe the player hit within
 * %LF_TARGET_FRAME_HIT_SECONDS stays (a foe only looked at stays
 * %LF_TARGET_FRAME_LOOK_SECONDS); a hit on another foe while looking at
 * none makes that one the target; a target that died stays
 * %LF_TARGET_FRAME_DEAD_SECONDS.  Foes are held weakly.
 *
 * Signals: #LfTargetFrame::changed when the target changed.
 */

/**
 * LfTargetFrame::changed:
 * @self: the frame
 */

/**
 * lf_target_frame_new:
 *
 * Returns: (transfer full): a frame without a target
 */
LfTargetFrame *
lf_target_frame_new(void);

/**
 * lf_target_frame_note_hit:
 * @self: an #LfTargetFrame
 * @foe: the foe the player damaged
 */
void
lf_target_frame_note_hit(
	LfTargetFrame *self,
	LfEntity      *foe
);

/**
 * lf_target_frame_update:
 * @self: an #LfTargetFrame
 * @looked_at: (nullable): the living foe under the crosshair
 * @delta: seconds passed
 */
void
lf_target_frame_update(
	LfTargetFrame *self,
	LfEntity      *looked_at,
	gdouble        delta
);

/**
 * lf_target_frame_get_target:
 * @self: an #LfTargetFrame
 *
 * Returns: (transfer none) (nullable): the foe shown
 */
LfEntity *
lf_target_frame_get_target(LfTargetFrame *self);

/**
 * lf_target_frame_get_health:
 * @self: an #LfTargetFrame
 *
 * Returns: the target's health as a share of its maximum, 0 .. 1 (0
 *   without a target)
 */
gfloat
lf_target_frame_get_health(LfTargetFrame *self);

/**
 * lf_target_frame_is_looked_at:
 * @self: an #LfTargetFrame
 *
 * Returns: %TRUE while the target is under the crosshair
 */
gboolean
lf_target_frame_is_looked_at(LfTargetFrame *self);

/**
 * lf_target_frame_clear:
 * @self: an #LfTargetFrame
 *
 * Drops the target (a change of space).
 */
void
lf_target_frame_clear(LfTargetFrame *self);

G_END_DECLS

#endif /* LF_TARGET_FRAME_H */
