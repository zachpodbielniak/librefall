/*
 * lf-parkour-hands.c - first-person hands on the ledge while climbing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 (U10.4).  The poses are re-derived from Daggerfall Online's
 * Parkour-Arc CLIMB4 hands (src/combat/climbHands.js; Copyright (c)
 * 2026 Lattymoy, MIT License, see docs/licenses.org): the hands come off
 * the weapon and onto the lip or the wall.  Drawn procedurally with
 * graylib shapes: no art from any game.
 */

#include "librefall.h"

#include <graylib.h>
#include <math.h>
#include <string.h>

G_DEFINE_BOXED_TYPE(LfParkourHandPose, lf_parkour_hand_pose,
                    lf_parkour_hand_pose_copy, lf_parkour_hand_pose_free)

/* a palm's size as shares of the view */
#define HAND_W (0.15f)
#define HAND_H (0.13f)

LfParkourHandPose *
lf_parkour_hand_pose_copy(const LfParkourHandPose *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return (LfParkourHandPose *)g_memdup2(self, sizeof(LfParkourHandPose));
}

void
lf_parkour_hand_pose_free(LfParkourHandPose *self)
{
	g_free(self);
}

static void
place(
	gfloat *hand,
	gfloat  x,
	gfloat  y
){
	hand[0] = x;
	hand[1] = y;
	hand[2] = HAND_W;
	hand[3] = HAND_H;
}

void
lf_parkour_hands_pose(
	LfParkourState     state,
	gfloat             progress,
	gfloat             grip,
	gfloat             time,
	LfParkourHandPose *out
){
	gfloat t;
	gfloat shake;

	g_return_if_fail(out != NULL);

	memset(out, 0, sizeof(*out));
	if (!isfinite(progress))
		progress = -1.0f;
	if (!isfinite(grip))
		grip = 1.0f;
	if (!isfinite(time))
		time = 0.0f;
	t = CLAMP(progress, 0.0f, 1.0f);
	grip = CLAMP(grip, 0.0f, 1.0f);
	/* a failing grip strains and shakes (under LF_PARKOUR_GRIP_LOW it shows) */
	out->strain = grip < LF_PARKOUR_GRIP_LOW ? 1.0f - grip / LF_PARKOUR_GRIP_LOW : 0.0f;
	shake = out->strain * 0.006f * sinf(time * 47.0f);

	switch (state) {
	case LF_PARKOUR_STATE_HANG:
		/* both hands on the lip just over the eye */
		out->visible = TRUE;
		out->curl = 1.0f;
		place(out->left, 0.24f + shake, 0.30f);
		place(out->right, 0.61f - shake, 0.30f + shake);
		break;
	case LF_PARKOUR_STATE_CLIMB: {
		gfloat phase;

		/* the hands take turns up the wall */
		out->visible = TRUE;
		out->curl = 0.3f;
		phase = sinf(time * 4.0f);
		place(out->left, 0.22f + shake, 0.36f + 0.07f * phase);
		place(out->right, 0.63f - shake, 0.36f - 0.07f * phase);
		break;
	}
	case LF_PARKOUR_STATE_MANTLE:
	case LF_PARKOUR_STATE_CLAMBER:
		/* pressing down on the top as the body rises over it, gone once over */
		if (t >= 0.9f)
			break;
		out->visible = TRUE;
		out->curl = 1.0f - t;
		place(out->left, 0.26f, 0.30f + 0.62f * t);
		place(out->right, 0.59f, 0.30f + 0.62f * t);
		break;
	case LF_PARKOUR_STATE_VAULT:
		/* one hand on the obstacle as the body passes over */
		if (t >= 0.8f)
			break;
		out->visible = TRUE;
		out->curl = 0.5f;
		place(out->left, 0.40f, 0.62f + 0.3f * t);
		place(out->right, 2.0f, 2.0f);
		out->right[2] = 0.0f;
		out->right[3] = 0.0f;
		break;
	case LF_PARKOUR_STATE_LOWER:
		/* sliding up onto the lip as the body goes down the face */
		out->visible = TRUE;
		out->curl = t;
		place(out->left, 0.26f, 0.92f - 0.62f * t);
		place(out->right, 0.59f, 0.92f - 0.62f * t);
		break;
	case LF_PARKOUR_STATE_LEAP:
		/* reaching out for the next hold */
		out->visible = TRUE;
		out->curl = t;
		place(out->left, 0.16f + 0.08f * t, 0.24f + 0.06f * t);
		place(out->right, 0.69f - 0.08f * t, 0.24f + 0.06f * t);
		break;
	case LF_PARKOUR_STATE_NONE:
	case LF_PARKOUR_STATE_FLIGHT:
	default:
		break;
	}
}

gboolean
lf_parkour_hands_pose_for_motor(
	LfPlayerMotor     *motor,
	gfloat             time,
	LfParkourHandPose *out
){
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(motor), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	if ((lf_player_motor_get_parkour(motor) & LF_PARKOUR_HANDS) == 0)
		return FALSE;
	lf_parkour_hands_pose(lf_player_motor_get_parkour_state(motor), lf_player_motor_get_parkour_progress(motor),
	                      lf_player_motor_get_grip(motor), time, out);
	return out->visible;
}

/* one hand: the palm, four fingers over its top edge, the thumb inward */
static void
draw_hand(
	const gfloat   *hand,
	gboolean        left,
	gfloat          curl,
	const GrlColor *skin,
	const GrlColor *shade,
	gint            width,
	gint            height
){
	GrlRectangle palm;
	GrlRectangle part;
	gfloat finger_w;
	gfloat finger_h;
	guint i;

	if (hand[2] <= 0.0f || hand[3] <= 0.0f)
		return;
	palm.x = hand[0] * (gfloat)width;
	palm.y = hand[1] * (gfloat)height;
	palm.width = hand[2] * (gfloat)width;
	palm.height = hand[3] * (gfloat)height;
	/* the wrist first, under the bottom of the palm */
	part.width = palm.width * 0.6f;
	part.height = palm.height * 0.9f;
	part.x = palm.x + palm.width * 0.2f;
	part.y = palm.y + palm.height * 0.8f;
	grl_draw_rectangle_rec(&part, shade);
	grl_draw_rectangle_rounded(&palm, 0.45f, 6, skin);

	/* fingers: long and straight on a wall, short (curled over) on a lip */
	finger_w = palm.width / 4.6f;
	finger_h = palm.height * (0.75f - 0.4f * CLAMP(curl, 0.0f, 1.0f));
	for (i = 0; i < 4; i++) {
		part.x = palm.x + palm.width * 0.06f + (gfloat)i * (finger_w + palm.width * 0.035f);
		part.y = palm.y - finger_h * 0.85f;
		part.width = finger_w;
		part.height = finger_h + palm.height * 0.2f;
		grl_draw_rectangle_rounded(&part, 0.8f, 4, skin);
		/* the knuckle line where a curled finger folds over the edge */
		part.y = palm.y - finger_h * 0.85f + part.height * 0.35f;
		part.height = MAX(1.0f, palm.height * 0.04f);
		grl_draw_rectangle_rec(&part, shade);
	}
	/* the thumb, toward the middle of the view */
	part.width = palm.width * 0.28f;
	part.height = palm.height * 0.55f;
	part.x = left ? palm.x + palm.width * 0.85f : palm.x - part.width * 0.85f;
	part.y = palm.y + palm.height * 0.3f;
	grl_draw_rectangle_rounded(&part, 0.8f, 4, skin);
}

void
lf_parkour_hands_draw(
	const LfParkourHandPose *pose,
	gint                     width,
	gint                     height
){
	GrlColor skin;
	GrlColor shade;
	gfloat pale;

	g_return_if_fail(pose != NULL);

	if (!pose->visible || width <= 0 || height <= 0)
		return;
	/* a warm skin tone, paler under strain (the knuckles whiten) */
	pale = CLAMP(pose->strain, 0.0f, 1.0f) * 0.25f;
	skin.r = (guint8)(196.0f + (255.0f - 196.0f) * pale);
	skin.g = (guint8)(146.0f + (255.0f - 146.0f) * pale);
	skin.b = (guint8)(108.0f + (255.0f - 108.0f) * pale);
	skin.a = 255;
	shade.r = (guint8)(skin.r * 0.72f);
	shade.g = (guint8)(skin.g * 0.68f);
	shade.b = (guint8)(skin.b * 0.66f);
	shade.a = 255;
	draw_hand(pose->left, TRUE, pose->curl, &skin, &shade, width, height);
	draw_hand(pose->right, FALSE, pose->curl, &skin, &shade, width, height);
}
