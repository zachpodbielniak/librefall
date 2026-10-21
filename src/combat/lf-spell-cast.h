/*
 * lf-spell-cast.h - casting: animation, release, missiles, areas
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.3 (m5-casting), following
 * Daggerfall Unity's FPSSpellCasting.cs, EntityEffectManager's release
 * handling (PlayerSpellCasting_OnReleaseFrame, EnemyCastReadySpell) and
 * DaggerfallMissile.cs (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  See docs/design/m5-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SPELL_CAST_H
#define LF_SPELL_CAST_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "assets/lf-assets.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

/**
 * LF_SPELL_CAST_TOUCH_RANGE:
 *
 * Reach of touch spells in metres (DFU `DaggerfallMissile.TouchRange`).
 */
#define LF_SPELL_CAST_TOUCH_RANGE (3.0f)

/**
 * LF_SPELL_CAST_RELEASE_FRAME:
 *
 * Frame of the first-person cast animation that releases the spell (DFU
 * `FPSSpellCasting.releaseFrame`).
 */
#define LF_SPELL_CAST_RELEASE_FRAME (5)

/**
 * LF_SPELL_CAST_FRAME_SECONDS:
 *
 * Seconds per frame of the cast animation (DFU `animSpeed`).
 */
#define LF_SPELL_CAST_FRAME_SECONDS (0.04)

#define LF_TYPE_SPELL_CAST (lf_spell_cast_get_type())

G_DECLARE_FINAL_TYPE(LfSpellCast, lf_spell_cast, LF, SPELL_CAST, GObject)

/**
 * LfSpellCast:
 *
 * Everything between "the cost is paid" and "the bundle lands", owned by
 * the session (lf_session_get_spell_cast()):
 *
 * - the player's first-person cast animation (the element's CIF:
 *   FIRE/COLD/POIS/SHOK/MAGIC hand art from the user's data, frame
 *   %LF_SPELL_CAST_RELEASE_FRAME releases; caster-only spells release at
 *   once when the bundle has no casting animation), the cast sound
 *   (lf_magic_cast_sound()) and, with `enhancements.spell-lighting`, the
 *   hand's light;
 * - the release (DFU `PlayerSpellCasting_OnReleaseFrame` /
 *   `EnemyCastReadySpell`): caster-only and touch through
 *   lf_effect_manager_release_spell(), target at range and area at range
 *   as an #LfMissile from the caster's eye along its aim, area around
 *   caster to every entity within %LF_MISSILE_EXPLOSION_RADIUS but the
 *   caster; then lf_effect_manager_spell_released();
 * - the missiles in flight (lf_missile_step()), cleared on a space change
 *   and moved by the floating origin;
 * - presentation: missile billboards with particle trails through
 *   libregnum's particle billboard renderer, the impact animation, and the
 *   hand.
 *
 * The simulation part is GPU-free; *_draw* and release_gpu are
 * presentation only.
 */

/**
 * lf_spell_cast_new:
 * @session: the session (weak)
 *
 * Returns: (transfer full): a caster with nothing in flight
 */
LfSpellCast *
lf_spell_cast_new(LfSession *session);

/**
 * lf_spell_cast_begin:
 * @self: an #LfSpellCast
 * @caster: the casting entity (its manager's ready spell was paid)
 * @bundle: the spell
 * @error: return location for a #GError
 *
 * Starts the cast: the player plays the animation and releases at the
 * release frame (lf_spell_cast_update()); other entities release at once.
 * Called by lf_effect_manager_cast_ready_spell().
 *
 * Bundles with `no_casting_anims` (and elements without an animation)
 * release at once for the player too.
 *
 * Returns: %TRUE when the cast started (or was released); %FALSE with
 *   %LF_ERROR_NOT_ALLOWED while the player's animation already plays
 */
gboolean
lf_spell_cast_begin(
	LfSpellCast     *self,
	LfEntity        *caster,
	LfEffectBundle  *bundle,
	GError         **error
);

/**
 * lf_spell_cast_release:
 * @self: an #LfSpellCast
 * @caster: the caster
 * @bundle: the spell
 *
 * Delivers @bundle by its target type (see #LfSpellCast) from the
 * caster's position and aim, then lf_effect_manager_spell_released() of
 * the caster.  The cast sound plays first (flat for the player, at the
 * caster otherwise).  A touch spell without anyone in reach is dropped.
 */
void
lf_spell_cast_release(
	LfSpellCast    *self,
	LfEntity       *caster,
	LfEffectBundle *bundle
);

/**
 * lf_spell_cast_find_touch_target:
 * @self: an #LfSpellCast
 * @caster: the caster
 *
 * DFU `GetEntityTargetInTouchRange`: a sphere cast of radius 0.25 m over
 * %LF_SPELL_CAST_TOUCH_RANGE along the caster's aim.
 *
 * The world's solid surfaces block it; the caster never touches itself;
 * the player is a candidate when someone else casts.
 *
 * Returns: (transfer none) (nullable): the entity in reach
 */
LfEntity *
lf_spell_cast_find_touch_target(
	LfSpellCast *self,
	LfEntity    *caster
);

/**
 * lf_spell_cast_find_touch_townsperson:
 * @self: an #LfSpellCast
 * @caster: the caster
 *
 * The walking townsperson the player's touch reaches before any entity
 * or wall (M7 parity: DFU's people are touch targets too; a harmful
 * touch on one is a crime, see docs/crime/crime.org).  Static people and
 * other casters' touches never reach one.
 *
 * Returns: (transfer none) (nullable): the person in reach
 */
LfNpc *
lf_spell_cast_find_touch_townsperson(
	LfSpellCast *self,
	LfEntity    *caster
);

/**
 * lf_spell_cast_update:
 * @self: an #LfSpellCast
 * @delta: seconds of simulation
 *
 * Advances the cast animation (releasing at its frame) and steps every
 * missile; finished missiles go.  Called by the session every tick after
 * the entities.  Afterwards it hands #LfLighting this tick's spell
 * lights (with `enhancements.spell-lighting`).
 */
void
lf_spell_cast_update(
	LfSpellCast *self,
	gdouble      delta
);

/**
 * lf_spell_cast_is_casting:
 * @self: an #LfSpellCast
 *
 * Returns: %TRUE while the player's cast animation plays
 */
gboolean
lf_spell_cast_is_casting(LfSpellCast *self);

/**
 * lf_spell_cast_get_frame:
 * @self: an #LfSpellCast
 *
 * Returns: the current animation frame, -1 when not casting
 */
gint
lf_spell_cast_get_frame(LfSpellCast *self);

/**
 * lf_spell_cast_get_action_progress:
 * @self: an #LfSpellCast
 *
 * Where the cast animation is, for a body that moves with it. 0 at the
 * start, 1 on the last step, 0.5 on %LF_SPELL_CAST_RELEASE_FRAME. Idle
 * is -1.
 *
 * Returns: the cast's progress, or -1 when no cast is playing
 */
gfloat
lf_spell_cast_get_action_progress(LfSpellCast *self);

/**
 * lf_spell_cast_get_missile_count:
 * @self: an #LfSpellCast
 *
 * Returns: missiles in flight (or showing their impact)
 */
guint
lf_spell_cast_get_missile_count(LfSpellCast *self);

/**
 * lf_spell_cast_get_missile:
 * @self: an #LfSpellCast
 * @index: a missile index
 *
 * Returns: (transfer none) (nullable): the missile
 */
LfMissile *
lf_spell_cast_get_missile(
	LfSpellCast *self,
	guint        index
);

/**
 * lf_spell_cast_add_missile:
 * @self: an #LfSpellCast
 * @missile: a missile (referenced)
 */
void
lf_spell_cast_add_missile(
	LfSpellCast *self,
	LfMissile   *missile
);

/**
 * lf_spell_cast_clear:
 * @self: an #LfSpellCast
 *
 * Drops every missile and stops the animation (space changes, loads).
 */
void
lf_spell_cast_clear(LfSpellCast *self);

/**
 * lf_spell_cast_translate:
 * @self: an #LfSpellCast
 * @offset: (array fixed-size=3): the floating-origin shift
 */
void
lf_spell_cast_translate(
	LfSpellCast  *self,
	const gfloat *offset
);

/**
 * lf_spell_cast_draw:
 * @self: an #LfSpellCast
 * @assets: the asset store
 * @eye: (array fixed-size=3): the camera
 *
 * Presentation only: missiles, trails and impacts in the 3D pass.
 * Missiles are element billboards (TEXTURE.375 .. 379, record 0
 * flying, record 1 the impact) facing the camera about Y; their trails
 * are particles drawn by libregnum's LrgParticleBillboardRenderer.
 * Called inside the camera's 3D mode.
 */
void
lf_spell_cast_draw(
	LfSpellCast  *self,
	LfAssets     *assets,
	const gfloat *eye
);

/**
 * lf_spell_cast_set_hand_offset:
 * @self: an #LfSpellCast
 * @pixels: screen pixels to raise the casting hands by (>= 0)
 *
 * Raises the hands above a large HUD, as the weapon
 * (lf_weapon_view_set_bottom_offset(); Daggerfall Unity
 * FPSSpellCasting).
 */
void
lf_spell_cast_set_hand_offset(
	LfSpellCast *self,
	gfloat       pixels
);

/**
 * lf_spell_cast_draw_hand:
 * @self: an #LfSpellCast
 * @assets: the asset store
 * @screen_width: the window width
 * @screen_height: the window height
 *
 * Presentation only: the first-person cast animation over the world
 * (the weapon view hides while it plays): the element CIF's record of
 * the current step as a mirrored pair of hands on the bottom edge,
 * swapped for `controls.handedness` left.
 */
void
lf_spell_cast_draw_hand(
	LfSpellCast *self,
	LfAssets    *assets,
	gint         screen_width,
	gint         screen_height
);

/**
 * lf_spell_cast_release_gpu:
 * @self: an #LfSpellCast
 *
 * Presentation only: drops textures and particle buffers.
 */
void
lf_spell_cast_release_gpu(LfSpellCast *self);

/* --- M11 (U11.5): readied spellcasting hands --- */

/**
 * lf_spell_cast_get_readied_element:
 * @self: an #LfSpellCast
 * @out_element: (out) (optional): the ready spell's element
 *
 * Returns: %TRUE while the player holds a ready spell and no cast
 *   animation plays (what combat.readied-hands draws)
 */
gboolean
lf_spell_cast_get_readied_element(
	LfSpellCast     *self,
	LfEffectElement *out_element
);

/**
 * lf_spell_cast_draw_readied_hands:
 * @self: an #LfSpellCast
 * @assets: the asset store (the element's CIF)
 * @screen_width: window width in pixels
 * @screen_height: window height in pixels
 *
 * combat.readied-hands: while a spell is ready the element's hands stand
 * on their first cast frame, lowered and breathing, until the cast.
 */
void
lf_spell_cast_draw_readied_hands(
	LfSpellCast *self,
	LfAssets    *assets,
	gint         screen_width,
	gint         screen_height
);

G_END_DECLS

#endif /* LF_SPELL_CAST_H */
