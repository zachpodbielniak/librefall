/*
 * lf-mw-moves.c - Daggerfall actions to Morrowind animation
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The group and marker names are those of the player's own
 * xbase_anim.kf and xbase_anim.1st.kf (lf-dump mw-kf lists them); the
 * procedural poses, the sheath placements and every mapping from
 * Daggerfall are librefall's own.  Poses are written in the character's
 * root space (Morrowind: X to the right, Y forward, Z up) and applied
 * with lf_mw_skeleton_rotate_node_world(), so they do not depend on the
 * biped bones' local axes.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfMwStance, lf_mw_stance,
	G_DEFINE_ENUM_VALUE(LF_MW_STANCE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_MW_STANCE_HAND_TO_HAND, "hand-to-hand"),
	G_DEFINE_ENUM_VALUE(LF_MW_STANCE_ONE_HAND, "one-hand"),
	G_DEFINE_ENUM_VALUE(LF_MW_STANCE_TWO_CLOSE, "two-close"),
	G_DEFINE_ENUM_VALUE(LF_MW_STANCE_TWO_WIDE, "two-wide"),
	G_DEFINE_ENUM_VALUE(LF_MW_STANCE_BOW, "bow"),
	G_DEFINE_ENUM_VALUE(LF_MW_STANCE_SPELL, "spell"))

G_DEFINE_ENUM_TYPE(LfMwMotion, lf_mw_motion,
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_WALK, "walk"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_RUN, "run"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_SNEAK, "sneak"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_JUMP, "jump"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_SWIM_IDLE, "swim-idle"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_SWIM, "swim"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_HIT, "hit"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_DEATH, "death"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_ATTACK, "attack"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_CAST, "cast"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_MANTLE, "mantle"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_CLAMBER, "clamber"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_VAULT, "vault"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_HANG, "hang"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_CLIMB, "climb"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_LOWER, "lower"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_LEAP, "leap"),
	G_DEFINE_ENUM_VALUE(LF_MW_MOTION_HOLD_MAP, "hold-map"))

G_DEFINE_ENUM_TYPE(LfMwEffectStage, lf_mw_effect_stage,
	G_DEFINE_ENUM_VALUE(LF_MW_EFFECT_CAST, "cast"),
	G_DEFINE_ENUM_VALUE(LF_MW_EFFECT_HIT, "hit"),
	G_DEFINE_ENUM_VALUE(LF_MW_EFFECT_AREA, "area"))

#define DEG(x) ((gfloat)(x) * (gfloat)G_PI / 180.0f)

/* --- stances --- */

LfMwStance
lf_mw_stance_for_weapon(
	LfWeaponType  weapon_type,
	const gchar  *mw_kind
){
	static const gchar *const two_close[] = {
		"claymore", "dai-katana", "warhammer", "battle-axe", NULL
	};
	guint i;

	if (weapon_type == LF_WEAPON_TYPE_NONE)
		return LF_MW_STANCE_NONE;
	if (weapon_type == LF_WEAPON_TYPE_MELEE || weapon_type == LF_WEAPON_TYPE_WERECREATURE)
		return LF_MW_STANCE_HAND_TO_HAND;
	if (weapon_type == LF_WEAPON_TYPE_BOW)
		return LF_MW_STANCE_BOW;
	if (mw_kind != NULL) {
		if (strcmp(mw_kind, "staff") == 0)
			return LF_MW_STANCE_TWO_WIDE;
		if (g_str_has_suffix(mw_kind, "bow"))
			return LF_MW_STANCE_BOW;
		for (i = 0; two_close[i] != NULL; i++)
			if (strcmp(mw_kind, two_close[i]) == 0)
				return LF_MW_STANCE_TWO_CLOSE;
		return LF_MW_STANCE_ONE_HAND;
	}
	switch (weapon_type) {
	case LF_WEAPON_TYPE_STAFF:
	case LF_WEAPON_TYPE_STAFF_MAGIC:
		return LF_MW_STANCE_TWO_WIDE;
	case LF_WEAPON_TYPE_WARHAMMER:
	case LF_WEAPON_TYPE_WARHAMMER_MAGIC:
	case LF_WEAPON_TYPE_BATTLEAXE:
	case LF_WEAPON_TYPE_BATTLEAXE_MAGIC:
		return LF_MW_STANCE_TWO_CLOSE;
	default:
		return LF_MW_STANCE_ONE_HAND;
	}
}

const gchar *
lf_mw_stance_get_attack_group(LfMwStance stance)
{
	switch (stance) {
	case LF_MW_STANCE_HAND_TO_HAND:
		return "handtohand";
	case LF_MW_STANCE_ONE_HAND:
		return "weapononehand";
	case LF_MW_STANCE_TWO_CLOSE:
		return "weapontwohand";
	case LF_MW_STANCE_TWO_WIDE:
		return "weapontwowide";
	case LF_MW_STANCE_BOW:
		return "bowandarrow";
	case LF_MW_STANCE_SPELL:
		return "spellcast";
	case LF_MW_STANCE_NONE:
	default:
		return NULL;
	}
}

const gchar *
lf_mw_stance_get_suffix(LfMwStance stance)
{
	switch (stance) {
	case LF_MW_STANCE_HAND_TO_HAND:
		return "hh";
	case LF_MW_STANCE_ONE_HAND:
	case LF_MW_STANCE_BOW:
		return "1h";
	case LF_MW_STANCE_TWO_CLOSE:
		return "2c";
	case LF_MW_STANCE_TWO_WIDE:
		return "2w";
	case LF_MW_STANCE_SPELL:
	case LF_MW_STANCE_NONE:
	default:
		return "";
	}
}

const gchar *
lf_mw_attack_for_swing(LfSwingDirection direction)
{
	switch (direction) {
	case LF_SWING_DIRECTION_UP:
		return "thrust";
	case LF_SWING_DIRECTION_DOWN:
		return "chop";
	case LF_SWING_DIRECTION_UP_LEFT:
	case LF_SWING_DIRECTION_UP_RIGHT:
	case LF_SWING_DIRECTION_LEFT:
	case LF_SWING_DIRECTION_RIGHT:
	case LF_SWING_DIRECTION_DOWN_LEFT:
	case LF_SWING_DIRECTION_DOWN_RIGHT:
		return "slash";
	case LF_SWING_DIRECTION_NONE:
	default:
		return NULL;
	}
}

gboolean
lf_mw_attack_get_markers(
	LfMwStance    stance,
	const gchar  *attack,
	gchar       **out_start,
	gchar       **out_hit,
	gchar       **out_stop
){
	g_return_val_if_fail(out_start != NULL && out_hit != NULL && out_stop != NULL, FALSE);

	*out_start = NULL;
	*out_hit = NULL;
	*out_stop = NULL;
	if (stance == LF_MW_STANCE_NONE)
		return FALSE;
	if (stance == LF_MW_STANCE_BOW) {
		*out_start = g_strdup("shoot start");
		*out_hit = g_strdup("shoot release");
		*out_stop = g_strdup("shoot follow stop");
		return TRUE;
	}
	if (stance == LF_MW_STANCE_SPELL) {
		*out_start = g_strdup("target start");
		*out_hit = g_strdup("target release");
		*out_stop = g_strdup("target stop");
		return TRUE;
	}
	if (attack == NULL || (strcmp(attack, "chop") != 0 && strcmp(attack, "slash") != 0 &&
	                       strcmp(attack, "thrust") != 0))
		return FALSE;
	*out_start = g_strdup_printf("%s start", attack);
	*out_hit = g_strdup_printf("%s hit", attack);
	*out_stop = g_strdup_printf("%s small follow stop", attack);
	return TRUE;
}

/* --- motions --- */

LfMwMotion
lf_mw_motion_for_parkour(LfParkourState state)
{
	switch (state) {
	case LF_PARKOUR_STATE_MANTLE:
		return LF_MW_MOTION_MANTLE;
	case LF_PARKOUR_STATE_CLAMBER:
		return LF_MW_MOTION_CLAMBER;
	case LF_PARKOUR_STATE_VAULT:
		return LF_MW_MOTION_VAULT;
	case LF_PARKOUR_STATE_HANG:
		return LF_MW_MOTION_HANG;
	case LF_PARKOUR_STATE_CLIMB:
		return LF_MW_MOTION_CLIMB;
	case LF_PARKOUR_STATE_LOWER:
		return LF_MW_MOTION_LOWER;
	case LF_PARKOUR_STATE_LEAP:
		return LF_MW_MOTION_LEAP;
	case LF_PARKOUR_STATE_FLIGHT:
		return LF_MW_MOTION_JUMP;
	case LF_PARKOUR_STATE_WALL_RUN:
		/* gaps (G10): the legs run on along the wall */
		return LF_MW_MOTION_RUN;
	case LF_PARKOUR_STATE_NONE:
	default:
		return LF_MW_MOTION_IDLE;
	}
}

gchar *
lf_mw_motion_get_group(
	LfMwMotion motion,
	LfMwStance stance
){
	const gchar *suffix;

	suffix = lf_mw_stance_get_suffix(stance);
	switch (motion) {
	case LF_MW_MOTION_WALK:
		return g_strconcat("walkforward", suffix, NULL);
	case LF_MW_MOTION_RUN:
		return g_strconcat("runforward", suffix, NULL);
	case LF_MW_MOTION_SNEAK:
		return g_strconcat("sneakforward", suffix, NULL);
	case LF_MW_MOTION_JUMP:
	case LF_MW_MOTION_MANTLE:
	case LF_MW_MOTION_CLAMBER:
	case LF_MW_MOTION_VAULT:
	case LF_MW_MOTION_LEAP:
		return g_strconcat("jump", suffix, NULL);
	case LF_MW_MOTION_SWIM_IDLE:
		return g_strdup("idleswim");
	case LF_MW_MOTION_SWIM:
		return g_strdup("swimwalkforward");
	case LF_MW_MOTION_HIT:
		return g_strdup("hit1");
	case LF_MW_MOTION_DEATH:
		return g_strdup("death1");
	case LF_MW_MOTION_ATTACK:
		if (lf_mw_stance_get_attack_group(stance) != NULL)
			return g_strdup(lf_mw_stance_get_attack_group(stance));
		return g_strdup("handtohand");
	case LF_MW_MOTION_CAST:
		return g_strdup("spellcast");
	case LF_MW_MOTION_HANG:
	case LF_MW_MOTION_CLIMB:
	case LF_MW_MOTION_LOWER:
	case LF_MW_MOTION_HOLD_MAP:
		return g_strdup("idle");
	case LF_MW_MOTION_IDLE:
	default:
		if (stance == LF_MW_STANCE_SPELL)
			return g_strdup("idlespell");
		return g_strconcat("idle", suffix, NULL);
	}
}

gboolean
lf_mw_motion_loops(LfMwMotion motion)
{
	switch (motion) {
	case LF_MW_MOTION_HIT:
	case LF_MW_MOTION_DEATH:
	case LF_MW_MOTION_ATTACK:
	case LF_MW_MOTION_CAST:
	case LF_MW_MOTION_JUMP:
	case LF_MW_MOTION_MANTLE:
	case LF_MW_MOTION_CLAMBER:
	case LF_MW_MOTION_VAULT:
	case LF_MW_MOTION_LEAP:
		return FALSE;
	default:
		return TRUE;
	}
}

gboolean
lf_mw_motion_has_pose(LfMwMotion motion)
{
	switch (motion) {
	case LF_MW_MOTION_MANTLE:
	case LF_MW_MOTION_CLAMBER:
	case LF_MW_MOTION_VAULT:
	case LF_MW_MOTION_HANG:
	case LF_MW_MOTION_CLIMB:
	case LF_MW_MOTION_LOWER:
	case LF_MW_MOTION_LEAP:
	case LF_MW_MOTION_HOLD_MAP:
		return TRUE;
	default:
		return FALSE;
	}
}

static const gfloat axis_x[3] = { 1.0f, 0.0f, 0.0f };
static const gfloat axis_y[3] = { 0.0f, 1.0f, 0.0f };
static const gfloat axis_z[3] = { 0.0f, 0.0f, 1.0f };

static guint
turn(
	LfMwSkeleton *skeleton,
	const gchar  *bone,
	const gfloat *axis,
	gfloat        degrees
){
	gint node = lf_mw_skeleton_find_node(skeleton, bone);

	if (node < 0)
		return 0;
	return lf_mw_skeleton_rotate_node_world(skeleton, (guint)node, axis, DEG(degrees)) ? 1 : 0;
}

guint
lf_mw_motion_apply_pose(
	LfMwSkeleton *skeleton,
	LfMwMotion    motion,
	gfloat        phase
){
	guint n;
	gfloat swing;

	g_return_val_if_fail(LF_IS_MW_SKELETON(skeleton), 0);

	if (!lf_mw_motion_has_pose(motion))
		return 0;
	lf_mw_skeleton_update(skeleton);
	phase = CLAMP(phase, 0.0f, 1.0f);
	n = 0;
	switch (motion) {
	case LF_MW_MOTION_HANG:
	case LF_MW_MOTION_LOWER:
	case LF_MW_MOTION_LEAP:
		/* both arms up over the head, out to the sides a little */
		n += turn(skeleton, "Bip01 R UpperArm", axis_y, -160.0f);
		n += turn(skeleton, "Bip01 L UpperArm", axis_y, 160.0f);
		n += turn(skeleton, "Bip01 R Forearm", axis_x, 15.0f);
		n += turn(skeleton, "Bip01 L Forearm", axis_x, 15.0f);
		break;
	case LF_MW_MOTION_CLIMB:
		/* hand over hand: the arms take turns reaching higher */
		swing = 25.0f * sinf(phase * 2.0f * (gfloat)G_PI);
		n += turn(skeleton, "Bip01 R UpperArm", axis_y, -150.0f - swing);
		n += turn(skeleton, "Bip01 L UpperArm", axis_y, 150.0f - swing);
		n += turn(skeleton, "Bip01 R Thigh", axis_x, 30.0f + swing);
		n += turn(skeleton, "Bip01 L Thigh", axis_x, 30.0f - swing);
		break;
	case LF_MW_MOTION_MANTLE:
	case LF_MW_MOTION_CLAMBER:
		/* reach forward and up onto the top, the torso leaning in as
		 * the move goes on */
		n += turn(skeleton, "Bip01 Spine1", axis_x, -25.0f * phase);
		n += turn(skeleton, "Bip01 R UpperArm", axis_x, 135.0f - 60.0f * phase);
		n += turn(skeleton, "Bip01 L UpperArm", axis_x, 135.0f - 60.0f * phase);
		n += turn(skeleton, "Bip01 R Thigh", axis_x, 60.0f * phase);
		break;
	case LF_MW_MOTION_VAULT:
		/* legs tucked up and forward, one hand planted down */
		n += turn(skeleton, "Bip01 R Thigh", axis_x, 75.0f);
		n += turn(skeleton, "Bip01 L Thigh", axis_x, 75.0f);
		n += turn(skeleton, "Bip01 R Calf", axis_x, -90.0f);
		n += turn(skeleton, "Bip01 L Calf", axis_x, -90.0f);
		n += turn(skeleton, "Bip01 L UpperArm", axis_x, 30.0f);
		break;
	case LF_MW_MOTION_HOLD_MAP:
		/* forearms raised in front, hands in toward the sheet */
		n += turn(skeleton, "Bip01 R UpperArm", axis_x, 25.0f);
		n += turn(skeleton, "Bip01 L UpperArm", axis_x, 25.0f);
		n += turn(skeleton, "Bip01 R Forearm", axis_x, 80.0f);
		n += turn(skeleton, "Bip01 L Forearm", axis_x, 80.0f);
		n += turn(skeleton, "Bip01 R Forearm", axis_z, 20.0f);
		n += turn(skeleton, "Bip01 L Forearm", axis_z, -20.0f);
		break;
	default:
		break;
	}
	return n;
}

/* --- photo poses (gaps, G10) --- */

guint
lf_mw_body_pose_apply(
	LfMwSkeleton *skeleton,
	LfBodyPose    pose
){
	guint n;

	g_return_val_if_fail(LF_IS_MW_SKELETON(skeleton), 0);

	if (pose == LF_BODY_POSE_STAND || (guint)pose >= LF_BODY_POSE_COUNT)
		return 0;
	lf_mw_skeleton_update(skeleton);
	n = 0;
	/* root space: X right, Y forward, Z up; a negative turn about X bends
	 * forward (as the mantle's lean), a positive one lifts a limb forward */
	switch (pose) {
	case LF_BODY_POSE_BOW:
		/* from the waist, the head following, the arms hanging */
		n += turn(skeleton, "Bip01 Spine", axis_x, -15.0f);
		n += turn(skeleton, "Bip01 Spine1", axis_x, -15.0f);
		n += turn(skeleton, "Bip01 Spine2", axis_x, -10.0f);
		n += turn(skeleton, "Bip01 Head", axis_x, -15.0f);
		/* the arms hang straight down from the bent back */
		n += turn(skeleton, "Bip01 R UpperArm", axis_x, 40.0f);
		n += turn(skeleton, "Bip01 L UpperArm", axis_x, 40.0f);
		break;
	case LF_BODY_POSE_SIT:
		/* on the ground: thighs out in front, the hands planted behind */
		n += turn(skeleton, "Bip01 R Thigh", axis_x, 85.0f);
		n += turn(skeleton, "Bip01 L Thigh", axis_x, 85.0f);
		n += turn(skeleton, "Bip01 R Calf", axis_x, -10.0f);
		n += turn(skeleton, "Bip01 L Calf", axis_x, -10.0f);
		n += turn(skeleton, "Bip01 Spine", axis_x, 10.0f);
		n += turn(skeleton, "Bip01 R UpperArm", axis_x, -30.0f);
		n += turn(skeleton, "Bip01 L UpperArm", axis_x, -30.0f);
		break;
	case LF_BODY_POSE_CHEER:
		/* both arms thrown up, the head back */
		n += turn(skeleton, "Bip01 R UpperArm", axis_y, -150.0f);
		n += turn(skeleton, "Bip01 L UpperArm", axis_y, 150.0f);
		n += turn(skeleton, "Bip01 R Forearm", axis_y, -15.0f);
		n += turn(skeleton, "Bip01 L Forearm", axis_y, 15.0f);
		n += turn(skeleton, "Bip01 Head", axis_x, 15.0f);
		break;
	case LF_BODY_POSE_SLUMP:
		/* the back rounded, the head hung */
		n += turn(skeleton, "Bip01 Spine1", axis_x, -15.0f);
		n += turn(skeleton, "Bip01 Spine2", axis_x, -10.0f);
		n += turn(skeleton, "Bip01 Head", axis_x, -30.0f);
		/* the arms hang a little in front of the rounded back */
		n += turn(skeleton, "Bip01 R UpperArm", axis_x, 35.0f);
		n += turn(skeleton, "Bip01 L UpperArm", axis_x, 35.0f);
		break;
	case LF_BODY_POSE_WAVE:
		/* the right upper arm out to the side, the forearm up */
		n += turn(skeleton, "Bip01 R UpperArm", axis_y, -80.0f);
		n += turn(skeleton, "Bip01 R Forearm", axis_y, -70.0f);
		n += turn(skeleton, "Bip01 Head", axis_z, -10.0f);
		break;
	case LF_BODY_POSE_LEAN:
		/* at ease: leaning back, the hands behind the back */
		n += turn(skeleton, "Bip01 Spine", axis_x, 8.0f);
		n += turn(skeleton, "Bip01 R UpperArm", axis_x, -25.0f);
		n += turn(skeleton, "Bip01 L UpperArm", axis_x, -25.0f);
		n += turn(skeleton, "Bip01 R Forearm", axis_z, 40.0f);
		n += turn(skeleton, "Bip01 L Forearm", axis_z, -40.0f);
		break;
	case LF_BODY_POSE_STAND:
	default:
		break;
	}
	return n;
}

gfloat
lf_mw_body_pose_get_drop(LfBodyPose pose)
{
	/* the hips (about half the height) come down to the ground, less the
	 * thighs' own thickness */
	return pose == LF_BODY_POSE_SIT ? 0.44f : 0.0f;
}

/* --- sheaths --- */

const gchar *
lf_mw_sheath_get_bone(LfMwStance stance)
{
	switch (stance) {
	case LF_MW_STANCE_ONE_HAND:
		return "Bip01 Pelvis";
	case LF_MW_STANCE_TWO_CLOSE:
	case LF_MW_STANCE_TWO_WIDE:
	case LF_MW_STANCE_BOW:
		return "Bip01 Spine2";
	default:
		return NULL;
	}
}

/* rotation by @degrees about a principal axis, column-major */
static void
axis_rotation(
	gint    axis,
	gfloat  degrees,
	gfloat *m
){
	gfloat c = cosf(DEG(degrees));
	gfloat s = sinf(DEG(degrees));

	memset(m, 0, 16 * sizeof(gfloat));
	m[15] = 1.0f;
	if (axis == 0) {
		m[0] = 1.0f;
		m[5] = c;
		m[6] = s;
		m[9] = -s;
		m[10] = c;
	} else if (axis == 1) {
		m[5] = 1.0f;
		m[0] = c;
		m[2] = -s;
		m[8] = s;
		m[10] = c;
	} else {
		m[10] = 1.0f;
		m[0] = c;
		m[1] = s;
		m[4] = -s;
		m[5] = c;
	}
}

/* the weapon's bind-space placement: weapon meshes hold the grip at the
 * origin with the blade along +Y */
static void
sheath_placement(
	LfMwStance  stance,
	gfloat     *out
){
	gfloat a[16];
	gfloat b[16];

	if (stance == LF_MW_STANCE_ONE_HAND) {
		/* the left hip, blade down and back */
		axis_rotation(0, -110.0f, out);
		out[12] = -13.0f;
		out[13] = 3.0f;
		out[14] = 82.0f;
		return;
	}
	/* across the back: blade down to the left, the grip over the right
	 * shoulder */
	axis_rotation(1, 30.0f, a);
	axis_rotation(0, -90.0f, b);
	lf_mw_matrix_multiply(a, b, out);
	out[12] = 9.0f;
	out[13] = -11.0f;
	out[14] = 118.0f;
}

gboolean
lf_mw_sheath_compute(
	LfMwSkeleton *skeleton,
	LfMwStance    stance,
	gfloat       *out_matrix
){
	const gchar *bone;
	const gfloat *world;
	const gfloat *bind;
	gfloat inverse[16];
	gfloat follow[16];
	gfloat placement[16];
	gint node;

	g_return_val_if_fail(LF_IS_MW_SKELETON(skeleton), FALSE);
	g_return_val_if_fail(out_matrix != NULL, FALSE);

	bone = lf_mw_sheath_get_bone(stance);
	if (bone == NULL)
		return FALSE;
	node = lf_mw_skeleton_find_node(skeleton, bone);
	if (node < 0)
		return FALSE;
	world = lf_mw_skeleton_get_world(skeleton, (guint)node);
	bind = lf_mw_skeleton_get_bind_world(skeleton, (guint)node);
	lf_mw_matrix_invert_rigid(bind, inverse);
	lf_mw_matrix_multiply(world, inverse, follow);
	sheath_placement(stance, placement);
	lf_mw_matrix_multiply(follow, placement, out_matrix);
	return TRUE;
}

/* --- spell effects --- */

const gchar *
lf_mw_effect_get_mesh(
	LfSkill          school,
	LfEffectElement  element,
	LfMwEffectStage  stage
){
	/* cast, hit, area per school set */
	static const gchar *const destruction[3] = {
		"meshes/e/magic_cast_dst.nif", "meshes/e/magic_hit_dst.nif", "meshes/e/magic_area_dst.nif"
	};
	static const gchar *const frost[3] = {
		"meshes/e/magic_cast_frost.nif", "meshes/e/magic_hit_frost.nif", "meshes/e/magic_area_frost.nif"
	};
	static const gchar *const poison[3] = {
		"meshes/e/magic_cast_poison.nif", "meshes/e/magic_hit_poison.nif", "meshes/e/magic_area_poison.nif"
	};
	static const gchar *const restoration[3] = {
		"meshes/e/magic_cast_restore.nif", "meshes/e/magic_hit_rest.nif", "meshes/e/magic_area_rest.nif"
	};
	static const gchar *const alteration[3] = {
		"meshes/e/magic_cast_alt.nif", "meshes/e/magic_hit_alter.nif", "meshes/e/magic_area_alt.nif"
	};
	static const gchar *const illusion[3] = {
		"meshes/e/magic_cast_ill.nif", "meshes/e/magic_hit_ill.nif", "meshes/e/magic_area_ill.nif"
	};
	static const gchar *const mysticism[3] = {
		"meshes/e/magic_cast_myst.nif", "meshes/e/magic_hit_myst.nif", "meshes/e/magic_area_myst.nif"
	};
	const gchar *const *set;
	guint index;

	index = (guint)stage <= LF_MW_EFFECT_AREA ? (guint)stage : 0;
	switch (school) {
	case LF_SKILL_RESTORATION:
		set = restoration;
		break;
	case LF_SKILL_ALTERATION:
	case LF_SKILL_THAUMATURGY:
		set = alteration;
		break;
	case LF_SKILL_ILLUSION:
		set = illusion;
		break;
	case LF_SKILL_MYSTICISM:
		set = mysticism;
		break;
	case LF_SKILL_DESTRUCTION:
	default:
		if (element == LF_EFFECT_ELEMENT_COLD)
			set = frost;
		else if (element == LF_EFFECT_ELEMENT_POISON)
			set = poison;
		else
			set = destruction;
		break;
	}
	return set[index];
}
