/*
 * lf-mw-moves.h - Daggerfall actions to Morrowind animation: weapon
 * stances and their KF groups, swing directions to attacks, motions
 * (walking, swimming, the M10 parkour states, the held map) to groups
 * and procedural poses, sheath placements, spell effect meshes
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_MOVES_H
#define LF_MW_MOVES_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "physics/lf-parkour.h"
#include "mw/lf-mw-skeleton.h"
#include "entity/lf-player-body.h"

G_BEGIN_DECLS

/**
 * LfMwStance:
 * @LF_MW_STANCE_NONE: nothing drawn (arms down)
 * @LF_MW_STANCE_HAND_TO_HAND: fists
 * @LF_MW_STANCE_ONE_HAND: a one-handed weapon
 * @LF_MW_STANCE_TWO_CLOSE: a two-handed weapon held close (claymore,
 *   warhammer, battle axe)
 * @LF_MW_STANCE_TWO_WIDE: a two-handed weapon held wide (staff)
 * @LF_MW_STANCE_BOW: a bow
 * @LF_MW_STANCE_SPELL: hands readied for a spell
 *
 * How the hands are held, which picks Morrowind's animation groups.
 */
typedef enum {
	LF_MW_STANCE_NONE,
	LF_MW_STANCE_HAND_TO_HAND,
	LF_MW_STANCE_ONE_HAND,
	LF_MW_STANCE_TWO_CLOSE,
	LF_MW_STANCE_TWO_WIDE,
	LF_MW_STANCE_BOW,
	LF_MW_STANCE_SPELL
} LfMwStance;

GType lf_mw_stance_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MW_STANCE (lf_mw_stance_get_type())

/**
 * LfMwMotion:
 * @LF_MW_MOTION_IDLE: standing
 * @LF_MW_MOTION_WALK: walking forward
 * @LF_MW_MOTION_RUN: running forward
 * @LF_MW_MOTION_SNEAK: sneaking forward
 * @LF_MW_MOTION_JUMP: in the air
 * @LF_MW_MOTION_SWIM_IDLE: treading water
 * @LF_MW_MOTION_SWIM: swimming forward
 * @LF_MW_MOTION_HIT: flinching from a hit
 * @LF_MW_MOTION_DEATH: dying
 * @LF_MW_MOTION_ATTACK: swinging or shooting (the stance's attack group)
 * @LF_MW_MOTION_CAST: casting a spell
 * @LF_MW_MOTION_MANTLE: parkour mantle (jump group, reaching pose)
 * @LF_MW_MOTION_CLAMBER: parkour clamber (jump group, reaching pose)
 * @LF_MW_MOTION_VAULT: parkour vault (jump group, tucked pose)
 * @LF_MW_MOTION_HANG: hanging from a lip (idle group, arms up)
 * @LF_MW_MOTION_CLIMB: free-climbing (idle group, alternating reach)
 * @LF_MW_MOTION_LOWER: climbing down into a hang (idle group, arms up)
 * @LF_MW_MOTION_LEAP: leaping between holds (jump group, arms up)
 * @LF_MW_MOTION_HOLD_MAP: holding the M10 map in both hands (idle group,
 *   forearms raised in front)
 *
 * What the body is doing.  Morrowind has no climbing animation, so the
 * parkour motions and the held map play a base group with a procedural
 * pose on top (lf_mw_motion_apply_pose()).
 */
typedef enum {
	LF_MW_MOTION_IDLE,
	LF_MW_MOTION_WALK,
	LF_MW_MOTION_RUN,
	LF_MW_MOTION_SNEAK,
	LF_MW_MOTION_JUMP,
	LF_MW_MOTION_SWIM_IDLE,
	LF_MW_MOTION_SWIM,
	LF_MW_MOTION_HIT,
	LF_MW_MOTION_DEATH,
	LF_MW_MOTION_ATTACK,
	LF_MW_MOTION_CAST,
	LF_MW_MOTION_MANTLE,
	LF_MW_MOTION_CLAMBER,
	LF_MW_MOTION_VAULT,
	LF_MW_MOTION_HANG,
	LF_MW_MOTION_CLIMB,
	LF_MW_MOTION_LOWER,
	LF_MW_MOTION_LEAP,
	LF_MW_MOTION_HOLD_MAP
} LfMwMotion;

GType lf_mw_motion_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MW_MOTION (lf_mw_motion_get_type())

/**
 * LfMwEffectStage:
 * @LF_MW_EFFECT_CAST: at the caster's hands while casting
 * @LF_MW_EFFECT_HIT: on the target struck
 * @LF_MW_EFFECT_AREA: the burst of an area spell
 *
 * When a spell effect mesh shows.
 */
typedef enum {
	LF_MW_EFFECT_CAST,
	LF_MW_EFFECT_HIT,
	LF_MW_EFFECT_AREA
} LfMwEffectStage;

GType lf_mw_effect_stage_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MW_EFFECT_STAGE (lf_mw_effect_stage_get_type())

/**
 * lf_mw_stance_for_weapon:
 * @weapon_type: the Daggerfall weapon type shown (%LF_WEAPON_TYPE_NONE:
 *   nothing drawn)
 * @mw_kind: (nullable): the Morrowind weapon kind from
 *   lf_mw_item_map_get_weapon_kind(), which tells two-handed blades from
 *   one-handed ones
 * Returns: the stance
 */
LfMwStance
lf_mw_stance_for_weapon(
	LfWeaponType  weapon_type,
	const gchar  *mw_kind
);

/**
 * lf_mw_stance_get_attack_group:
 * @stance: a stance
 * Returns: (nullable): the KF group of its attacks ("weapononehand",
 *   "handtohand", "spellcast", ...), %NULL for %LF_MW_STANCE_NONE
 */
const gchar *
lf_mw_stance_get_attack_group(LfMwStance stance);

/**
 * lf_mw_stance_get_suffix:
 * @stance: a stance
 * Returns: the suffix of its movement groups ("1h" in "walkforward1h",
 *   "" with nothing drawn)
 */
const gchar *
lf_mw_stance_get_suffix(LfMwStance stance);

/**
 * lf_mw_attack_for_swing:
 * @direction: a Daggerfall swing direction
 *
 * Up thrusts, down chops, every sideways or diagonal swing slashes.
 *
 * Returns: (nullable): "thrust", "chop" or "slash", %NULL for
 *   %LF_SWING_DIRECTION_NONE
 */
const gchar *
lf_mw_attack_for_swing(LfSwingDirection direction);

/**
 * lf_mw_attack_get_markers:
 * @stance: a stance
 * @attack: (nullable): "chop", "slash" or "thrust" (ignored for bows
 *   and spells)
 * @out_start: (out) (transfer none): the event starting the swing
 * @out_hit: (out) (transfer none): the event the blow lands on
 * @out_stop: (out) (transfer none): the event ending the follow-through
 *
 * The KF markers of one attack, e.g. "chop start", "chop hit", "chop
 * small follow stop"; a bow shoots ("shoot start", "shoot release",
 * "shoot follow stop"), a spell casts at a target ("target start",
 * "target release", "target stop").
 *
 * Returns: %FALSE for %LF_MW_STANCE_NONE or an unknown attack
 */
gboolean
lf_mw_attack_get_markers(
	LfMwStance    stance,
	const gchar  *attack,
	gchar       **out_start,
	gchar       **out_hit,
	gchar       **out_stop
);

/**
 * lf_mw_motion_for_parkour:
 * @state: a parkour state
 * Returns: the motion showing it (%LF_MW_MOTION_JUMP for flight,
 *   %LF_MW_MOTION_IDLE for none)
 */
LfMwMotion
lf_mw_motion_for_parkour(LfParkourState state);

/**
 * lf_mw_motion_get_group:
 * @motion: a motion
 * @stance: the stance
 *
 * The KF group to play: the stance's suffix on the movement groups
 * ("runforward2c"), the swimming and reaction groups without one, the
 * attack group for attacks, "spellcast" for casting, and the base
 * groups of the procedural motions.
 *
 * Returns: (transfer full): the group name, lower case
 */
gchar *
lf_mw_motion_get_group(
	LfMwMotion motion,
	LfMwStance stance
);

/**
 * lf_mw_motion_loops:
 * @motion: a motion
 * Returns: %TRUE when the group repeats (movement, idles, the
 *   procedural holds), %FALSE for one-shots (attacks, hits, death)
 */
gboolean
lf_mw_motion_loops(LfMwMotion motion);

/**
 * lf_mw_motion_has_pose:
 * @motion: a motion
 * Returns: %TRUE for the motions that add a procedural pose
 */
gboolean
lf_mw_motion_has_pose(LfMwMotion motion);

/**
 * lf_mw_motion_apply_pose:
 * @skeleton: a biped skeleton (base_anim.nif or base_anim.1st.nif),
 *   already posed by the base group
 * @motion: a motion
 * @phase: 0 .. 1 through the move (the climbing reach alternates with it)
 *
 * Turns the arm, spine and leg bones for the procedural motions: arms
 * raised overhead to hang, climb, lower and leap; reaching forward and
 * up to mantle and clamber; legs tucked to vault; both forearms raised
 * in front to hold the map.  Bones the skeleton lacks are skipped.
 *
 * Returns: the number of bones turned (0 for motions without a pose)
 */
guint
lf_mw_motion_apply_pose(
	LfMwSkeleton *skeleton,
	LfMwMotion    motion,
	gfloat        phase
);

/**
 * lf_mw_sheath_get_bone:
 * @stance: the stance of the weapon put away
 * Returns: (nullable): the bone the sheathed weapon rides on: the
 *   pelvis for one-handed weapons (the left hip), the upper spine for
 *   two-handed weapons and bows (the back), %NULL for fists or nothing
 */
const gchar *
lf_mw_sheath_get_bone(LfMwStance stance);

/**
 * lf_mw_body_pose_apply:
 * @skeleton: a biped skeleton, already posed by its group (the idle)
 * @pose: photo mode's pose (gaps, G10)
 *
 * The photo poses on a Morrowind body, turned bones in the character's
 * frame on top of the idle: a bow from the waist, sitting on the ground
 * with the legs out and the hands behind, both arms up in a cheer, a
 * slump of the back and head, the right hand raised in a wave, at ease
 * leaning back with the hands behind the back.  %LF_BODY_POSE_STAND
 * turns nothing.  The body cannot change its expression: Morrowind's
 * heads are rigid meshes without face morphs (and Daggerfall's bodies
 * are sprites).
 *
 * Returns: the number of bones turned
 */
guint
lf_mw_body_pose_apply(
	LfMwSkeleton *skeleton,
	LfBodyPose    pose
);

/**
 * lf_mw_body_pose_get_drop:
 * @pose: a pose
 *
 * Returns: how far the body is lowered for @pose, as a share of its
 *   height (sitting on the ground: the hips come down to it)
 */
gfloat
lf_mw_body_pose_get_drop(LfBodyPose pose);

/**
 * lf_mw_sheath_compute:
 * @skeleton: a biped skeleton, updated
 * @stance: the stance of the weapon put away
 * @out_matrix: (out caller-allocates) (array fixed-size=16): the weapon
 *   mesh's root-space matrix
 *
 * The sheath placement is fixed in the character's bind space (left
 * hip, blade down and back; across the back, hilt over the right
 * shoulder) and follows its bone: world(bone) * bind_world(bone)^-1 *
 * placement.
 *
 * Returns: %FALSE when the stance has no sheath or the skeleton lacks
 *   the bone
 */
gboolean
lf_mw_sheath_compute(
	LfMwSkeleton *skeleton,
	LfMwStance    stance,
	gfloat       *out_matrix
);

/**
 * lf_mw_effect_get_mesh:
 * @school: the spell's school skill (%LF_SKILL_DESTRUCTION ..
 *   %LF_SKILL_MYSTICISM)
 * @element: the element of a destruction spell (fire, cold, poison,
 *   shock, magic)
 * @stage: cast, hit or area
 *
 * Morrowind's effect meshes by school: destruction by element (fire and
 * shock and magic the destruction set, cold the frost set, poison the
 * poison set), restoration, alteration (and thaumaturgy), illusion and
 * mysticism their own.
 *
 * Returns: the mesh path under the archive ("meshes/e/...nif")
 */
const gchar *
lf_mw_effect_get_mesh(
	LfSkill          school,
	LfEffectElement  element,
	LfMwEffectStage  stage
);

G_END_DECLS

#endif /* LF_MW_MOVES_H */
