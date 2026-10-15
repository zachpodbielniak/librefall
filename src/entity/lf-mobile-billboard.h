/*
 * lf-mobile-billboard.h - directional, animated enemy sprites
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities).  Ports Daggerfall
 * Unity's DaggerfallMobileUnit (MIT): record selection by viewing angle,
 * mirrored directions, frame timing, attack frame events, corpses.  See
 * docs/entity/billboards.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MOBILE_BILLBOARD_H
#define LF_MOBILE_BILLBOARD_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "assets/lf-assets.h"
#include "entity/lf-enemy-catalog.h"

G_BEGIN_DECLS

/**
 * LF_MOBILE_BILLBOARD_FPS:
 *
 * Default animation speed in frames per second (DFU MobileUnit's
 * classic frame rate for moving; attacks use their own speeds).
 */
#define LF_MOBILE_BILLBOARD_FPS (10.0f)

/**
 * LF_MOBILE_BILLBOARD_ORIENTATIONS:
 *
 * Viewing directions per animation state; five records are stored and
 * three are mirrored (DFU MobileUnit).
 */
#define LF_MOBILE_BILLBOARD_ORIENTATIONS (8)

#define LF_TYPE_MOBILE_BILLBOARD (lf_mobile_billboard_get_type())

G_DECLARE_FINAL_TYPE(LfMobileBillboard, lf_mobile_billboard, LF, MOBILE_BILLBOARD, GObject)

/**
 * LfMobileBillboard:
 *
 * The animation state of one enemy sprite.  The simulation part is
 * GPU-free and deterministic: lf_mobile_billboard_update() advances the
 * current #LfMobileState, emits #LfMobileBillboard::attack-frame when an
 * attack sequence reaches %LF_MOBILE_ENEMY_HIT_FRAME and
 * #LfMobileBillboard::animation-done when a one-shot state (attack,
 * hurt, spell, transform) ends, after which it returns to move or idle.
 * lf_mobile_billboard_get_frame() picks the TEXTURE record and frame for
 * a viewer: the 8 directions map onto records `state * 5 + 0..4`, the
 * three left-hand ones mirrored.
 *
 * Presentation: lf_mobile_billboard_draw() draws the current frame as a
 * camera-facing quad (cylindrical, upright) through the asset store's
 * textures; lf_mobile_billboard_release_gpu() drops GPU data.  A corpse
 * (lf_mobile_billboard_set_corpse()) is a still billboard on the ground.
 *
 * Signals:
 *
 * - #LfMobileBillboard::attack-frame (state #LfMobileState): the attack
 *   lands now;
 * - #LfMobileBillboard::animation-done (state #LfMobileState).
 */

/**
 * lf_mobile_billboard_new:
 * @definition: the enemy's definition (copied)
 * @gender: male or female textures (unspecified: male)
 *
 * Returns: (transfer full): an idle (or moving, without idle frames)
 *   billboard
 */
LfMobileBillboard *
lf_mobile_billboard_new(
	const LfMobileEnemy *definition,
	LfMobileGender       gender
);

/**
 * lf_mobile_billboard_get_archive:
 * @self: an #LfMobileBillboard
 *
 * Returns: the TEXTURE archive of the sprite set
 */
gint
lf_mobile_billboard_get_archive(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_set_state:
 * @self: an #LfMobileBillboard
 * @state: the animation to play from its first frame
 * @attack_variant: for %LF_MOBILE_STATE_PRIMARY_ATTACK, which frame
 *   sequence 0..4 (#LfMobileEnemy.attack_frames); ignored otherwise
 *
 * Returns: %FALSE when the enemy has no such animation (state unchanged)
 */
gboolean
lf_mobile_billboard_set_state(
	LfMobileBillboard *self,
	LfMobileState      state,
	guint              attack_variant
);

/**
 * lf_mobile_billboard_get_state:
 * @self: an #LfMobileBillboard
 *
 * Returns: the current animation
 */
LfMobileState
lf_mobile_billboard_get_state(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_is_playing_one_shot:
 * @self: an #LfMobileBillboard
 *
 * Returns: %TRUE while an attack, hurt, spell or transform plays
 */
gboolean
lf_mobile_billboard_is_playing_one_shot(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_update:
 * @self: an #LfMobileBillboard
 * @delta: seconds
 * @moving: whether the enemy moved this tick (move vs idle)
 *
 * Advances the animation and emits the signals.
 */
void
lf_mobile_billboard_update(
	LfMobileBillboard *self,
	gfloat             delta,
	gboolean           moving
);

/**
 * lf_mobile_billboard_get_frame:
 * @self: an #LfMobileBillboard
 * @entity_position: (array fixed-size=3): the enemy's feet
 * @entity_yaw: the enemy's heading in degrees
 * @viewer_position: (array fixed-size=3): the camera
 * @out_record: (out): TEXTURE record to draw
 * @out_frame: (out): frame in that record
 * @out_flip: (out): mirror horizontally
 *
 * DFU `MobileUnit.UpdateOrientation` and the current frame.
 */
void
lf_mobile_billboard_get_frame(
	LfMobileBillboard *self,
	const gfloat      *entity_position,
	gfloat             entity_yaw,
	const gfloat      *viewer_position,
	gint              *out_record,
	gint              *out_frame,
	gboolean          *out_flip
);

/**
 * lf_mobile_billboard_set_corpse:
 * @self: an #LfMobileBillboard
 *
 * Shows the definition's corpse texture from now on (no animation).
 */
void
lf_mobile_billboard_set_corpse(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_is_corpse:
 * @self: an #LfMobileBillboard
 *
 * Returns: %TRUE after lf_mobile_billboard_set_corpse()
 */
gboolean
lf_mobile_billboard_is_corpse(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_draw:
 * @self: an #LfMobileBillboard
 * @assets: the asset store (textures, palette)
 * @entity_position: (array fixed-size=3): the enemy's feet
 * @entity_yaw: the enemy's heading
 * @eye: (array fixed-size=3): the camera position
 *
 * Presentation only: draws the current frame in the 3D pass.  Missing
 * textures are skipped (debug message once).
 */
void
lf_mobile_billboard_draw(
	LfMobileBillboard *self,
	LfAssets          *assets,
	const gfloat      *entity_position,
	gfloat             entity_yaw,
	const gfloat      *eye
);

/**
 * lf_mobile_billboard_release_gpu:
 * @self: an #LfMobileBillboard
 *
 * Drops GPU data (the window is closing or the space changed).
 */
void
lf_mobile_billboard_release_gpu(LfMobileBillboard *self);

G_END_DECLS

#endif /* LF_MOBILE_BILLBOARD_H */
