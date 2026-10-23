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
 * LF_MOBILE_BILLBOARD_DEFAULT_FRAMES:
 *
 * Frames per record assumed until lf_mobile_billboard_set_records() or
 * lf_mobile_billboard_load_records() gave the real counts (headless
 * unit tests); attack sequences always follow their own frame lists.
 */
#define LF_MOBILE_BILLBOARD_DEFAULT_FRAMES (4)

/**
 * LF_MOBILE_BILLBOARD_DEFAULT_WIDTH:
 *
 * Sprite width in metres assumed without record sizes.
 */
#define LF_MOBILE_BILLBOARD_DEFAULT_WIDTH (0.8f)

/**
 * LF_MOBILE_BILLBOARD_DEFAULT_HEIGHT:
 *
 * Sprite height in metres assumed without record sizes.
 */
#define LF_MOBILE_BILLBOARD_DEFAULT_HEIGHT (1.6f)

/**
 * lf_mobile_billboard_set_records:
 * @self: an #LfMobileBillboard
 * @frame_counts: (array length=n_records): frames of each TEXTURE record
 * @sizes: (array) (nullable): width and height in metres of each record
 *   (`2 * n_records` values), %NULL to keep the defaults
 * @n_records: records of the sprite archive
 *
 * What the animation needs to know about the sprite archive: when a
 * looping state wraps and a one-shot ends (frame counts of the front
 * view, so the simulation does not depend on the viewer) and how tall
 * the sprite is (lf_mobile_billboard_get_size()).  GPU-free.
 */
void
lf_mobile_billboard_set_records(
	LfMobileBillboard *self,
	const guint       *frame_counts,
	const gfloat      *sizes,
	guint              n_records
);

/**
 * lf_mobile_billboard_load_records:
 * @self: an #LfMobileBillboard
 * @assets: the asset store
 * @error: return location for a #GError
 *
 * lf_mobile_billboard_set_records() from the sprite archive's
 * TEXTURE.nnn (frame counts and lf_assets_get_billboard_size() of every
 * record).  GPU-free.
 *
 * Returns: %TRUE on success; on failure the defaults stay
 */
gboolean
lf_mobile_billboard_load_records(
	LfMobileBillboard  *self,
	LfAssets           *assets,
	GError            **error
);

/**
 * lf_mobile_billboard_get_record_count:
 * @self: an #LfMobileBillboard
 *
 * Returns: records known from lf_mobile_billboard_set_records(), 0
 *   before
 */
guint
lf_mobile_billboard_get_record_count(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_get_size:
 * @self: an #LfMobileBillboard
 * @out_width: (out) (optional): width in metres
 * @out_height: (out) (optional): height in metres
 *
 * The size of the standing front view (record 0; the corpse texture's
 * size once a corpse), %LF_MOBILE_BILLBOARD_DEFAULT_WIDTH x
 * %LF_MOBILE_BILLBOARD_DEFAULT_HEIGHT without record sizes.  Hit tests
 * and the AI's eye height use it.
 */
void
lf_mobile_billboard_get_size(
	LfMobileBillboard *self,
	gfloat            *out_width,
	gfloat            *out_height
);

/**
 * lf_mobile_billboard_get_current_frame:
 * @self: an #LfMobileBillboard
 *
 * Returns: the frame index the animation shows (front view)
 */
gint
lf_mobile_billboard_get_current_frame(LfMobileBillboard *self);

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
 * lf_mobile_billboard_set_corpse_texture:
 * @self: an #LfMobileBillboard
 * @archive: the corpse archive from now on
 * @record: its record
 *
 * Another corpse picture (both genders), such as a burnt corpse of an
 * enemy pack; the corpse keeps its size.
 */
void
lf_mobile_billboard_set_corpse_texture(
	LfMobileBillboard *self,
	gint               archive,
	gint               record
);

/**
 * lf_mobile_billboard_stand_up:
 * @self: an #LfMobileBillboard
 *
 * A corpse gets back up (an enemy pack's corpse that respawns): the
 * billboard animates again from the idle state.
 */
void
lf_mobile_billboard_stand_up(LfMobileBillboard *self);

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
 * LF_MOBILE_BILLBOARD_SPECTRAL_ALPHA:
 *
 * Opacity (0 .. 255) spectral enemies (ghosts, wraiths) are drawn with:
 * Daggerfall Unity draws them with its alpha-blended ghost shader
 * (cut-off 0.1); librefall blends the sprite at this opacity.
 */
#define LF_MOBILE_BILLBOARD_SPECTRAL_ALPHA (160)

/**
 * lf_mobile_billboard_casts_shadow:
 * @self: a #LfMobileBillboard
 *
 * Whether the sprite casts a shadow (video.billboard-shadows): not for
 * a definition with NoShadow (Daggerfall Unity's MobileEnemy.NoShadow:
 * wisps, ghosts, an enemy pack's NoShadow column), which still receives
 * the sun's shadows.
 *
 * Returns: %FALSE for a NoShadow definition
 */
gboolean
lf_mobile_billboard_casts_shadow(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_get_glow:
 * @self: an #LfMobileBillboard
 * @out_rgb: (out caller-allocates) (array fixed-size=3) (optional):
 *   linear colour of the glow, each 0 .. 1
 * @out_scale: (out) (optional): its scale 0 .. 1 (the definition's
 *   `glow-scale`)
 *
 * Enemies with a glow colour (DFU `MobileEnemy.GlowColor`: fire daedra,
 * atronachs, wraiths, ...) carry a light aura and draw unaffected by
 * the lights around them.  A corpse does not glow.
 *
 * Returns: %TRUE when the living sprite glows
 */
gboolean
lf_mobile_billboard_get_glow(
	LfMobileBillboard *self,
	gfloat            *out_rgb,
	gfloat            *out_scale
);

/**
 * lf_mobile_billboard_is_spectral:
 * @self: an #LfMobileBillboard
 *
 * Returns: %TRUE for spectral enemies, which are drawn translucent
 *   (%LF_MOBILE_BILLBOARD_SPECTRAL_ALPHA) while alive
 */
gboolean
lf_mobile_billboard_is_spectral(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_release_gpu:
 * @self: an #LfMobileBillboard
 *
 * Drops GPU data (the window is closing or the space changed).
 */
void
lf_mobile_billboard_release_gpu(LfMobileBillboard *self);

/* --- M11 (U11.2): special foes and Meaner Monsters --- */

/**
 * lf_mobile_billboard_set_scale:
 * @self: an #LfMobileBillboard
 * @scale: the factor on the record's size (1: its own; clamped to
 *   0.1 .. 10)
 *
 * An elite or a champion stands larger, as do Meaner Monsters' werewolf,
 * wereboar and dragonling.  lf_mobile_billboard_get_size() (and so the
 * hit cylinder) includes it.
 */
void
lf_mobile_billboard_set_scale(
	LfMobileBillboard *self,
	gfloat             scale
);

/**
 * lf_mobile_billboard_get_scale:
 * @self: an #LfMobileBillboard
 *
 * Returns: the size factor (1 by default)
 */
gfloat
lf_mobile_billboard_get_scale(LfMobileBillboard *self);

/**
 * lf_mobile_billboard_set_highlight:
 * @self: an #LfMobileBillboard
 * @rgb: (array fixed-size=3) (nullable): the glow colour (0 .. 1 each),
 *   %NULL for none
 *
 * A special foe's glow: while alive the quad is tinted @rgb and drawn
 * emissive (unlit), as glowing enemies are; a corpse is drawn plainly.
 */
void
lf_mobile_billboard_set_highlight(
	LfMobileBillboard *self,
	const gfloat      *rgb
);

/**
 * lf_mobile_billboard_get_highlight:
 * @self: an #LfMobileBillboard
 * @out_rgb: (out caller-allocates) (array fixed-size=3) (optional): the
 *   glow colour
 *
 * Returns: %TRUE when a glow is set
 */
gboolean
lf_mobile_billboard_get_highlight(
	LfMobileBillboard *self,
	gfloat            *out_rgb
);

/* --- M11 (U11.5): the hit flash --- */

/**
 * lf_mobile_billboard_flash:
 * @self: an #LfMobileBillboard
 * @rgb: (array fixed-size=3): the flash colour (0 .. 1 each)
 * @seconds: how long it lasts (at most 5), 0 to stop it
 *
 * A struck foe's flash (combat.hit-flash): while it lasts the living
 * quad is tinted @rgb and drawn unlit, over a glow; it fades with
 * lf_mobile_billboard_update().
 */
void
lf_mobile_billboard_flash(
	LfMobileBillboard *self,
	const gfloat      *rgb,
	gfloat             seconds
);

/**
 * lf_mobile_billboard_get_flash:
 * @self: an #LfMobileBillboard
 * @out_rgb: (out caller-allocates) (array fixed-size=3) (optional): its
 *   colour
 *
 * Returns: seconds left of the flash, 0 for none
 */
gfloat
lf_mobile_billboard_get_flash(
	LfMobileBillboard *self,
	gfloat            *out_rgb
);

/* --- M12 (U12.2): telegraphed blows --- */

/**
 * lf_mobile_billboard_set_tell:
 * @self: an #LfMobileBillboard
 * @strength: 0 (none) .. 1 (the blow is about to land)
 *
 * The visual tell of a wind-up (`combat.telegraphs`): the living sprite
 * is tinted towards a hot orange by @strength and drawn unlit, so it
 * reads in a dark dungeon.  The enemy AI sets it every update.
 */
void
lf_mobile_billboard_set_tell(
	LfMobileBillboard *self,
	gfloat             strength
);

/**
 * lf_mobile_billboard_get_tell:
 * @self: an #LfMobileBillboard
 *
 * Returns: the tell's strength, 0 .. 1
 */
gfloat
lf_mobile_billboard_get_tell(LfMobileBillboard *self);

G_END_DECLS

#endif /* LF_MOBILE_BILLBOARD_H */
