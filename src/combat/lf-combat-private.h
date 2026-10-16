/*
 * lf-combat-private.h - in-library helpers of the combat layer (U3.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The pure pieces of LfMelee,
 * LfWeaponView and lf_death_handle() that the hermetic tests check
 * directly: the swing gesture sectors, the weapon animation table, the
 * classic 320x200 weapon layout, the metal palette swaps, the
 * back-facing test, target selection and the blood flat pool.
 *
 * Ports of Daggerfall Unity (Copyright (C) 2009-2023 Daggerfall
 * Workshop, MIT License): WeaponManager (gesture sectors, hit
 * selection), FPSWeapon and WeaponBasics (animation table, layout),
 * ImageProcessing (metal colour tables), EnemyBlood, SoundClips (clip
 * numbers).  See docs/licenses.org.
 */

#ifndef LF_COMBAT_PRIVATE_H
#define LF_COMBAT_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* --- DAGGER.SND clip numbers (DFU SoundClips) used by combat --- */

#define LF_COMBAT_CLIP_ARROW_SHOOT          (3)
/* M7: an arrow landing (DFU SoundClips.ArrowHit) */
#define LF_COMBAT_CLIP_ARROW_HIT            (4)
#define LF_COMBAT_CLIP_BODY_FALL            (15)
#define LF_COMBAT_CLIP_DRAW_WEAPON          (78)
#define LF_COMBAT_CLIP_SWING_LOW_PITCH      (105)
#define LF_COMBAT_CLIP_SWING_HIGH_PITCH     (106)
#define LF_COMBAT_CLIP_HIT1                 (108)
#define LF_COMBAT_CLIP_HIT2                 (109)
#define LF_COMBAT_CLIP_SWING_MEDIUM_PITCH   (347)
#define LF_COMBAT_CLIP_EQUIP_SHORT_BLADE    (377)
#define LF_COMBAT_CLIP_EQUIP_LONG_BLADE     (378)
#define LF_COMBAT_CLIP_EQUIP_TWO_HANDED     (379)
#define LF_COMBAT_CLIP_EQUIP_STAFF          (380)
#define LF_COMBAT_CLIP_PLAYER_DEATH         (405)   /* WoodElfMalePain1, classic */
#define LF_COMBAT_CLIP_EQUIP_MACE_OR_HAMMER (413)
#define LF_COMBAT_CLIP_EQUIP_FLAIL          (414)
#define LF_COMBAT_CLIP_EQUIP_AXE            (415)
#define LF_COMBAT_CLIP_EQUIP_BOW            (416)
#define LF_COMBAT_CLIP_PARRY1               (428)
#define LF_COMBAT_CLIP_PARRY6               (433)

/* --- melee tuning (DFU WeaponManager) --- */

/* radius of DFU's SphereCast; added to LF_MELEE_REACH */
#define LF_MELEE_SPHERE_RADIUS (0.25f)

/* fatigue points one swing costs (swingWeaponFatigueLoss) */
#define LF_MELEE_SWING_FATIGUE (11)

/* gesture points older than this are forgotten (MaxGestureSeconds) */
#define LF_MELEE_GESTURE_SECONDS (1.0f)

/* half angle of the arc test, degrees: targets the ray misses but the
 * player plainly faces (DFU's OverlapBox + in-view check) */
#define LF_MELEE_ARC_DEGREES (40.0f)

/* height assumed for an entity in the arc test (metres) */
#define LF_MELEE_TARGET_HEIGHT (1.8f)

/* frames of a strike animation (WeaponBasics NumFrames) */
#define LF_MELEE_STRIKE_FRAMES (5)

/* hit frame of the bow (FPSWeapon.GetHitFrame) */
#define LF_MELEE_BOW_HIT_FRAME (5)

/* M7 (controls.bow-drawback): the frame a drawn bow holds while attack
 * is held, and how long it may stay drawn (WeaponManager
 * MaxBowHeldDrawnSeconds) before it is lowered without a shot */
#define LF_MELEE_BOW_DRAWN_FRAME (3)
#define LF_MELEE_BOW_MAX_DRAWN_SECONDS (10.0f)

/* Daggerfall Unity's classicFrameUpdate (frames per second the classic
 * timing formulas divide by) */
#define LF_MELEE_CLASSIC_FRAME_UPDATE (980.0f)

/* blood splashes: TEXTURE.380, one-shot at 10 fps (EnemyBlood) */
#define LF_COMBAT_BLOOD_ARCHIVE (380)
#define LF_COMBAT_BLOOD_FPS     (10.0f)
#define LF_COMBAT_BLOOD_FRAMES  (5)
#define LF_COMBAT_BLOOD_MAX     (8)

/*
 * lf_melee_gesture_direction:
 * DFU WeaponManager.TrackMouseAttack's sectors for a summed gesture
 * (@x right positive, @y UP positive): 30 degree cones about the axes
 * give right, left and down, the upper half is all "up", the lower
 * diagonals down-left and down-right.  A zero vector gives "right"
 * (angle 0), as DFU.
 */
LfSwingDirection
lf_melee_gesture_direction(
	gfloat x,
	gfloat y
);

/*
 * lf_melee_state_for_direction:
 * FPSWeapon.OnAttackDirection: the strike animation of a swing; every
 * upward gesture thrusts.  %LF_WEAPON_STATE_IDLE for "none".
 */
LfWeaponState
lf_melee_state_for_direction(LfSwingDirection direction);

/*
 * lf_melee_is_back_facing:
 * TRUE when the target turns its back on the attacker: the attacker
 * lies in the rear octant of the target's heading (DFU MobileUnit
 * IsBackFacing: the billboard shows orientation 4 of 8).
 */
gboolean
lf_melee_is_back_facing(
	const gfloat *target_position,
	gfloat        target_yaw,
	const gfloat *attacker_position
);

/*
 * lf_melee_find_target:
 * The entity a swing from @eye along @forward (unit) strikes: first
 * lf_entity_manager_raycast() within LF_MELEE_REACH + sphere radius,
 * then the arc test over every living entity (nearest first, allies and
 * passive enemies skipped as DFU's MeleeAttackFriendlyProtection);
 * either one must not lie behind the first solid hit of @collision
 * (nullable).  @out_point receives the impact point on the target's
 * surface towards the eye.
 */
LfEntity *
lf_melee_find_target(
	LfEntityManager  *entities,
	LfCollisionWorld *collision,
	LfEntity         *attacker,
	const gfloat     *eye,
	const gfloat     *forward,
	gfloat           *out_distance,
	gfloat           *out_point
);

/*
 * lf_melee_get_anim_time:
 * Seconds per weapon animation frame: lf_formulas_melee_weapon_anim_time()
 * for the attacker's Speed, or DFU's own formula
 * (3 * (115 - Speed) / 980) when the rules give no usable number.
 */
gfloat
lf_melee_get_anim_time(
	gint         speed,
	LfWeaponType weapon_type,
	gboolean     two_handed
);

/*
 * lf_melee_swing_sound:
 * DaggerfallUnityItem.GetSwingSound by template (113 dagger .. 130 long
 * bow); hand-to-hand and unknown weapons swing high.
 */
gint
lf_melee_swing_sound(gint template_index);

/*
 * lf_melee_equip_sound:
 * DaggerfallUnityItem.GetEquipSound for weapons; LF_SOUND_CLIP_NONE
 * for anything else.
 */
gint
lf_melee_equip_sound(gint template_index);

/*
 * lf_melee_spawn_blood:
 * A blood splash (TEXTURE.380 record @blood_index) at @position in the
 * active scene of @world, shown for one animation and then hidden; up
 * to LF_COMBAT_BLOOD_MAX are reused per scene.  Returns FALSE (and logs
 * at debug level) when there is no scene or the texture is missing.
 */
gboolean
lf_melee_spawn_blood(
	LfMelee      *self,
	LfWorld      *world,
	gint          blood_index,
	const gfloat *position
);

/*
 * lf_melee_get_blood_active:
 * Number of blood splashes currently shown.
 */
guint
lf_melee_get_blood_active(LfMelee *self);

/* --- weapon view (FPSWeapon / WeaponBasics) --- */

typedef enum {
	LF_WEAPON_ALIGN_LEFT,
	LF_WEAPON_ALIGN_CENTER,
	LF_WEAPON_ALIGN_RIGHT
} LfWeaponAlign;

/*
 * LfWeaponAnim:
 * One row of WeaponBasics: the CIF record an animation plays, its frame
 * count, how it aligns to the classic 320x200 view and the horizontal
 * offset (fraction of the view width).
 */
typedef struct {
	gint          record;
	gint          frames;
	LfWeaponAlign align;
	gfloat        offset;
} LfWeaponAnim;

/*
 * lf_weapon_view_get_anim:
 * WeaponBasics.GetWeaponAnims(@weapon_type)[@state]; never NULL (an
 * out-of-range state gives the idle row).
 */
const LfWeaponAnim *
lf_weapon_view_get_anim(
	LfWeaponType  weapon_type,
	LfWeaponState state
);

/*
 * lf_weapon_view_layout:
 * FPSWeapon.UpdateWeapon's placement of a @width x @height CIF frame
 * in a @view_width x @view_height window: scaled from 320x200, bottom
 * aligned, left/centre/right by the animation row; a mirrored weapon
 * (left hand) in the idle, strike-down and strike-up states swaps a
 * right alignment for a left one.  @out_rect: x, y, width, height in
 * window pixels.
 */
void
lf_weapon_view_layout(
	const LfWeaponAnim *anim,
	LfWeaponState       state,
	gboolean            mirrored,
	gint                width,
	gint                height,
	gfloat              view_width,
	gfloat              view_height,
	gfloat             *out_rect
);

/*
 * lf_weapon_view_is_flipped:
 * FPSWeapon mirrors the left-hand weapon only in the idle, strike-down
 * and strike-up states (the other records are drawn for either hand).
 */
gboolean
lf_weapon_view_is_flipped(
	LfWeaponState state,
	gboolean      mirrored
);

/*
 * lf_weapon_view_metal_table:
 * ImageProcessing.GetMetalColorTable for a weapon material value
 * (DFU WeaponMaterialTypes 0 iron .. 9 daedric): 16 palette indices
 * replacing 0x70..0x7F, or NULL for steel and no material (the files'
 * own colours).
 */
const guint8 *
lf_weapon_view_metal_table(gint material);

/*
 * lf_weapon_view_apply_metal:
 * Swaps the 0x70..0x7F indices of @pixels (@n bytes) through @table.
 */
void
lf_weapon_view_apply_metal(
	guint8       *pixels,
	gsize         n,
	const guint8 *table
);

G_END_DECLS

#endif /* LF_COMBAT_PRIVATE_H */
