/*
 * lf-melee.h - the player's melee attacks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.5 (combat).  Ports the
 * simulation half of Daggerfall Unity's WeaponManager (MIT): swing
 * modes, mouse gestures, the attack state machine timed by the weapon
 * animation, hit detection, damage, skill tallies.  See
 * docs/combat/melee.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MELEE_H
#define LF_MELEE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_MELEE_REACH:
 *
 * Weapon reach in metres (DFU WeaponManager `defaultWeaponReach`; the
 * hit test adds its `SphereCastRadius`, 0.25 m).
 */
#define LF_MELEE_REACH (2.25f)

/**
 * LF_MELEE_GESTURE_THRESHOLD:
 *
 * Minimum gesture travel as a fraction of the longer window side (DFU
 * `WeaponAttackThreshold` 0.005, divided by `controls.weapon-sensitivity`).
 */
#define LF_MELEE_GESTURE_THRESHOLD (0.005f)

/**
 * LF_MELEE_HIT_FRAME:
 *
 * Weapon animation frame at which the swing's hit is resolved (DFU
 * `FPSWeapon` hit frame).
 */
#define LF_MELEE_HIT_FRAME (2)

#define LF_TYPE_MELEE (lf_melee_get_type())

G_DECLARE_FINAL_TYPE(LfMelee, lf_melee, LF, MELEE, GObject)

/**
 * LfMelee:
 *
 * The player's weapon: drawn or sheathed (#LfPlayer weapon ready), which
 * hand swings, the current #LfWeaponState and frame, and the attack
 * input.  `controls.weapon-swing-mode` decides how input becomes a
 * swing: vanilla gestures (lf_melee_set_attack_held() plus
 * lf_melee_add_gesture() mouse deltas in pixels), click (each press
 * swings in a random direction) or hold.  A swing plays its weapon
 * state; at %LF_MELEE_HIT_FRAME the hit is resolved: ray from the eye
 * along the look (lf_entity_manager_raycast() within %LF_MELEE_REACH,
 * not behind a wall), lf_formulas_calculate_attack(), lf_entity_damage()
 * (source melee or hand-to-hand), skill tallies (weapon skill, critical
 * strike, backstabbing), fatigue cost, a passive target turns hostile;
 * sounds through lf_session_play_sound() (swing, hit, parry).  With
 * no entity in reach a walking townsperson can be struck
 * (lf_npc_manager_pick()): an ordinary one dies and the swing is a
 * murder, a guard's is an assault (lf_crime_system_person_attacked());
 * #LfMelee::miss is emitted for these swings.  Hitting an action object
 * or door does what DFU does (bash) in a later milestone.
 *
 * GPU-free: #LfWeaponView draws it.  The session owns one
 * (lf_session_get_melee()) and steps it after the motor.
 *
 * Signals: #LfMelee::swing (direction #LfSwingDirection);
 * #LfMelee::hit (target #LfEntity, damage int);
 * #LfMelee::miss (target #LfEntity or %NULL).
 */

/**
 * lf_melee_new:
 * @session: the session (weak reference: the session owns the melee)
 *
 * Returns: (transfer full): a melee state with the weapon sheathed
 */
LfMelee *
lf_melee_new(LfSession *session);

/**
 * lf_melee_toggle_ready:
 * @self: an #LfMelee
 *
 * The `ready-weapon` action: draws or sheathes the weapon (not during a
 * swing).
 *
 * Returns: %TRUE when the weapon is now drawn
 */
gboolean
lf_melee_toggle_ready(LfMelee *self);

/**
 * lf_melee_is_ready:
 * @self: an #LfMelee
 *
 * Returns: %TRUE when the weapon is drawn
 */
gboolean
lf_melee_is_ready(LfMelee *self);

/**
 * lf_melee_set_attack_held:
 * @self: an #LfMelee
 * @held: the `attack` action is down
 *
 * Latched input for the next tick; a press draws a sheathed weapon
 * first (as DFU).
 */
void
lf_melee_set_attack_held(
	LfMelee  *self,
	gboolean  held
);

/**
 * lf_melee_add_gesture:
 * @self: an #LfMelee
 * @dx: mouse movement in pixels this frame (right positive)
 * @dy: mouse movement in pixels (down positive)
 * @screen_size: the longer window side in pixels
 *
 * Feeds the vanilla gesture tracker while attack is held.
 */
void
lf_melee_add_gesture(
	LfMelee *self,
	gfloat   dx,
	gfloat   dy,
	gfloat   screen_size
);

/**
 * lf_melee_attack:
 * @self: an #LfMelee
 * @direction: the swing (%LF_SWING_DIRECTION_NONE: random, as click mode)
 *
 * Starts a swing now (scripts, tests); ignored while swinging or
 * sheathed.
 *
 * Returns: %TRUE when a swing started
 */
gboolean
lf_melee_attack(
	LfMelee          *self,
	LfSwingDirection  direction
);

/**
 * lf_melee_update:
 * @self: an #LfMelee
 * @delta: seconds
 *
 * One tick: input to swings, animation timing
 * (lf_formulas_melee_weapon_anim_time()), hit resolution.
 */
void
lf_melee_update(
	LfMelee *self,
	gfloat   delta
);

/**
 * lf_melee_is_swinging:
 * @self: an #LfMelee
 *
 * Returns: %TRUE during a swing
 */
gboolean
lf_melee_is_swinging(LfMelee *self);

/**
 * lf_melee_get_weapon_state:
 * @self: an #LfMelee
 *
 * Returns: the animation (the WEAPONxx.CIF record)
 */
LfWeaponState
lf_melee_get_weapon_state(LfMelee *self);

/**
 * lf_melee_get_frame:
 * @self: an #LfMelee
 *
 * Returns: the frame of the current animation
 */
gint
lf_melee_get_frame(LfMelee *self);

/**
 * lf_melee_get_action_progress:
 * @self: an #LfMelee
 *
 * Where the current swing is, for a body that moves with it. 0 at the
 * start, 1 on the last frame, 0.5 on the hit frame. A hand-to-hand (or
 * werecreature) left swing plays 0 1 2 3 4 2 1, so the frame number
 * repeats and is not this clock: 0.5 is the first frame 2, and the
 * return keeps going toward 1. Idle is -1.
 *
 * Returns: the swing's progress, or -1 when no swing is playing
 */
gfloat
lf_melee_get_action_progress(LfMelee *self);

/**
 * lf_melee_get_weapon_type:
 * @self: an #LfMelee
 *
 * Returns: the animation set of the weapon in the swinging hand
 *   (%LF_WEAPON_TYPE_MELEE bare-handed)
 */
LfWeaponType
lf_melee_get_weapon_type(LfMelee *self);

/**
 * lf_melee_get_weapon:
 * @self: an #LfMelee
 *
 * Returns: (transfer none) (nullable): the weapon in the swinging hand
 */
LfItem *
lf_melee_get_weapon(LfMelee *self);

/**
 * lf_melee_is_left_hand:
 * @self: an #LfMelee
 *
 * Returns: %TRUE when the left hand swings (`controls.handedness`)
 */
gboolean
lf_melee_is_left_hand(LfMelee *self);

/**
 * lf_melee_switch_hand:
 * @self: an #LfMelee
 *
 * The "switch-hand" action (Daggerfall Unity ToggleHand, M7): the
 * other hand becomes the attacking one, with "Using left hand." or
 * "Using right hand." on the HUD.  It counts while
 * `enhancements.bow-left-hand-with-switching` is on (a bow in the left
 * hand, a weapon in the right) or `controls.handedness` is "by-hand";
 * the left hand cannot be chosen while it holds a shield or nothing a
 * swing could use, nor in the middle of a swing.
 *
 * Returns: %TRUE when the hand changed
 */
gboolean
lf_melee_switch_hand(LfMelee *self);

/**
 * lf_melee_get_using_left_hand:
 * @self: an #LfMelee
 *
 * Returns: whether lf_melee_switch_hand() chose the left hand
 */
gboolean
lf_melee_get_using_left_hand(LfMelee *self);

/**
 * lf_melee_is_bow_drawn:
 * @self: an #LfMelee
 *
 * With `controls.bow-drawback` (Daggerfall Unity BowDrawback, M7) a
 * bow draws while attack is held, stays drawn on frame 3 and shoots
 * when attack is released; held drawn for ten seconds, or lowered with
 * lf_melee_lower_bow(), it goes back to idle without a shot.
 *
 * Returns: %TRUE while a bow is held drawn
 */
gboolean
lf_melee_is_bow_drawn(LfMelee *self);

/**
 * lf_melee_lower_bow:
 * @self: an #LfMelee
 *
 * Lowers a drawn bow without shooting (Daggerfall Unity: activating
 * while the bow is drawn).  Does nothing otherwise.
 *
 * Returns: %TRUE when a drawn bow was lowered
 */
gboolean
lf_melee_lower_bow(LfMelee *self);

/* --- M11 (U11.5): both hands drawn --- */

/**
 * lf_melee_get_off_hand:
 * @self: an #LfMelee
 * @out_left: (out) (optional): whether the off-hand weapon is the left
 *   hand's
 *
 * With `controls.handedness` dual-wield and a swinging weapon (not a
 * bow, not a shield) in each hand: the weapon of the hand that is not
 * the one lf_melee_get_weapon() shows, which the weapon view draws idle
 * on the other side (combat.both-hands).  A lycanthrope's claws have no
 * off hand.
 *
 * Returns: (transfer none) (nullable): the off-hand weapon
 */
LfItem *
lf_melee_get_off_hand(
	LfMelee  *self,
	gboolean *out_left
);

/* --- M12 (U12.2): weapon techniques --- */

/**
 * lf_melee_get_technique:
 * @self: an #LfMelee
 *
 * Returns: the #LfWeaponTechnique of the swing in progress
 *   (%LF_WEAPON_TECHNIQUE_NONE for a plain swing or none)
 */
LfWeaponTechnique
lf_melee_get_technique(LfMelee *self);

/**
 * lf_melee_get_charge:
 * @self: an #LfMelee
 *
 * With `combat.techniques` a swing that starts after the attack was held
 * %LF_WEAPON_TECHNIQUE_CHARGE_SECONDS is charged: in the vanilla swing
 * mode hold attack still, then make the gesture; in the click mode hold
 * the press and release it (a click swings on its release while the
 * option is on); the hold mode keeps swinging and has no charge.
 *
 * Returns: seconds the attack has been held while no swing played
 */
gfloat
lf_melee_get_charge(LfMelee *self);

/**
 * lf_melee_attack_technique:
 * @self: an #LfMelee
 * @direction: the swing (%LF_SWING_DIRECTION_NONE: the weapon's own
 *   technique's)
 *
 * Starts a charged swing now (scripts, tests): a technique when
 * `combat.techniques` is on and the player can pay its fatigue
 * ("You are too tired." otherwise, and the swing is plain).
 *
 * Returns: %TRUE when a swing started
 */
gboolean
lf_melee_attack_technique(
	LfMelee          *self,
	LfSwingDirection  direction
);

/* --- tab targeting --- */

/**
 * lf_melee_set_aim_target:
 * @self: an #LfMelee
 * @target: (nullable): the entity a swing's hit prefers
 *
 * With `combat.tab-targeting` the targeting sets its hostile target here
 * every frame: a swing's hit lands on it when it is alive, within the
 * swing's reach, within %LF_TARGETING_FACING_DEGREES of the look and not
 * behind a wall; otherwise the swing picks along the look as always.
 * The attack roll and the damage are the swing's own.  Held weakly.
 */
void
lf_melee_set_aim_target(
	LfMelee  *self,
	LfEntity *target
);

/**
 * lf_melee_get_aim_target:
 * @self: an #LfMelee
 *
 * Returns: (transfer none) (nullable): the entity a swing prefers
 */
LfEntity *
lf_melee_get_aim_target(LfMelee *self);

G_END_DECLS

#endif /* LF_MELEE_H */
