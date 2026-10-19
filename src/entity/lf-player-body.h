/*
 * lf-player-body.h - the third-person body: a directional, animated sprite
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  The player seen in third person is drawn the
 * way Daggerfall Unity draws a townsperson (MobilePersonBillboard, MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop): the race's and
 * gender's people archive, eight viewing directions from five records
 * (three mirrored), four walking frames per second, the first frame of
 * the walk while standing.  See docs/entity/player-body.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PLAYER_BODY_H
#define LF_PLAYER_BODY_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "assets/lf-assets.h"

G_BEGIN_DECLS

/**
 * LF_PLAYER_BODY_WALK_FPS:
 *
 * Walking frames per second (MobilePersonBillboard's move animation).
 */
#define LF_PLAYER_BODY_WALK_FPS (4.0f)

/**
 * LF_PLAYER_BODY_MOVE_THRESHOLD:
 *
 * Horizontal speed (units per second) above which the body walks.
 */
#define LF_PLAYER_BODY_MOVE_THRESHOLD (0.2f)

/**
 * LfBodyPose:
 * @LF_BODY_POSE_STAND: standing as always
 * @LF_BODY_POSE_BOW: a bow: the top of the body leans toward the viewer
 * @LF_BODY_POSE_SIT: sitting: the body squashed to three quarters of its height
 * @LF_BODY_POSE_CHEER: a cheer: taller, lifted off the ground, leaning to one side
 * @LF_BODY_POSE_SLUMP: slumped: shorter and bent forward
 * @LF_BODY_POSE_WAVE: a wave: a sway to the right
 * @LF_BODY_POSE_LEAN: leaning back, at ease
 *
 * Gaps (G10): the procedural poses of the third-person body, for photo
 * mode (the photo panel's Pose row).  The body is a camera-facing sprite, so
 * a pose is a shape: its height, a lift off the ground and a lean of its
 * top toward or away from the viewer or to the side (the billboard
 * batch's wind sway, a steady lean of the part above the feet).  Nicks:
 * "stand", "bow", "sit", "cheer", "slump", "wave", "lean".
 */
typedef enum {
	LF_BODY_POSE_STAND,
	LF_BODY_POSE_BOW,
	LF_BODY_POSE_SIT,
	LF_BODY_POSE_CHEER,
	LF_BODY_POSE_SLUMP,
	LF_BODY_POSE_WAVE,
	LF_BODY_POSE_LEAN
} LfBodyPose;

GType lf_body_pose_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BODY_POSE (lf_body_pose_get_type())

/**
 * LF_BODY_POSE_COUNT:
 *
 * The number of #LfBodyPose values.
 */
#define LF_BODY_POSE_COUNT (7)

#define LF_TYPE_PLAYER_BODY (lf_player_body_get_type())

G_DECLARE_FINAL_TYPE(LfPlayerBody, lf_player_body, LF, PLAYER_BODY, GObject)

/**
 * LfPlayerBody:
 *
 * The animation state of the player's third-person sprite.  The
 * simulation part is GPU-free and deterministic: lf_player_body_update()
 * follows the feet and the heading (the camera rig's yaw), walks while
 * the feet move faster than %LF_PLAYER_BODY_MOVE_THRESHOLD and stands
 * otherwise; lf_player_body_get_frame() picks the TEXTURE record, frame
 * and mirroring for a viewer (from behind: the back view).
 * Presentation: lf_player_body_draw() draws the frame as an upright
 * camera-facing quad; lf_player_body_release_gpu() drops GPU data.
 */

/**
 * lf_player_body_new:
 *
 * Returns: (transfer full): a standing Breton man (archive 385)
 */
LfPlayerBody *
lf_player_body_new(void);

/**
 * lf_player_body_set_character:
 * @self: an #LfPlayerBody
 * @race: the player's race (races without townsfolk sprites are shown
 *   as Bretons, as Daggerfall Unity's townsfolk)
 * @gender: male or female
 * @variant: the outfit 0 .. 3
 *
 * Picks the people archive of MobilePersonBillboard's tables.
 */
void
lf_player_body_set_character(
	LfPlayerBody   *self,
	LfRace          race,
	LfMobileGender  gender,
	gint            variant
);

/**
 * lf_player_body_set_archive:
 * @self: an #LfPlayerBody
 * @archive: a TEXTURE archive laid out as a townsperson's (five walking
 *   records, an idle record), e.g. a mod's
 *
 * Overrides the race's archive (the feature option "archive").
 */
void
lf_player_body_set_archive(
	LfPlayerBody *self,
	gint          archive
);

/**
 * lf_player_body_set_beast_archive:
 * @self: an #LfPlayerBody
 * @archive: the beast's TEXTURE archive (an enemy's move records 0 .. 4,
 *   e.g. the werewolf's 264, the wereboar's 269), or -1 for none
 *
 * A lycanthrope in beast form looks like the beast: while @archive is
 * set it is drawn instead of the people archive (and of a forced one);
 * -1 shows the person again.  lf_player_body_get_archive() reports the
 * archive drawn.
 */
void
lf_player_body_set_beast_archive(
	LfPlayerBody *self,
	gint          archive
);

/**
 * lf_player_body_get_archive:
 * @self: an #LfPlayerBody
 *
 * Returns: the TEXTURE archive drawn
 */
gint
lf_player_body_get_archive(LfPlayerBody *self);

/**
 * lf_player_body_set_frame_count:
 * @self: an #LfPlayerBody
 * @frames: frames of the walking records (1 or more)
 *
 * The walk's frame count, usually from the archive
 * (lf_player_body_draw() reads it); 4 until then.
 */
void
lf_player_body_set_frame_count(
	LfPlayerBody *self,
	guint         frames
);

/**
 * lf_player_body_update:
 * @self: an #LfPlayerBody
 * @feet: (array fixed-size=3): the player's feet
 * @yaw: the player's heading in degrees (#LfCameraRig convention)
 * @delta: seconds since the last update (0 only moves the body)
 *
 * A jump of the feet farther than ten units (a teleport, a floating
 * origin shift) does not count as walking.
 */
void
lf_player_body_update(
	LfPlayerBody *self,
	const gfloat *feet,
	gfloat        yaw,
	gdouble       delta
);

/**
 * lf_player_body_is_walking:
 * @self: an #LfPlayerBody
 *
 * Returns: %TRUE while the walk animation plays
 */
gboolean
lf_player_body_is_walking(LfPlayerBody *self);

/**
 * lf_player_body_get_position:
 * @self: an #LfPlayerBody
 * @out: (out caller-allocates) (array fixed-size=3): the feet
 * @out_yaw: (out) (optional): the heading
 */
void
lf_player_body_get_position(
	LfPlayerBody *self,
	gfloat       *out,
	gfloat       *out_yaw
);

/**
 * lf_player_body_get_frame:
 * @self: an #LfPlayerBody
 * @viewer: (array fixed-size=3): the camera
 * @out_record: (out): TEXTURE record
 * @out_frame: (out): frame of the record
 * @out_flip: (out): mirror horizontally
 *
 * MobilePersonBillboard.UpdateOrientation for the body: the record of
 * the viewing direction (0 the front, 4 the back), the walk frame, or
 * frame 0 of that record while standing.
 */
void
lf_player_body_get_frame(
	LfPlayerBody *self,
	const gfloat *viewer,
	gint         *out_record,
	gint         *out_frame,
	gboolean     *out_flip
);

/**
 * lf_body_pose_get_label:
 * @pose: a pose
 *
 * Returns: (transfer none): its name ("Standing", "Bow", ...)
 */
const gchar *
lf_body_pose_get_label(LfBodyPose pose);

/**
 * lf_body_pose_get_shape:
 * @pose: a pose
 * @height_scale: (out) (optional): the share of the sprite's height shown
 * @lift: (out) (optional): metres the body is lifted off the ground
 * @lean: (out) (optional): the steady bend of the top per metre of
 *   height (0.3 is a deep bow)
 * @side: (out) (optional): how much of the lean is to the viewer's right
 *   (1) rather than toward (0) or away from (-1) the viewer is the sign
 *   of @lean
 *
 * The shape of a pose, as lf_player_body_draw() applies it.
 */
void
lf_body_pose_get_shape(
	LfBodyPose  pose,
	gfloat     *height_scale,
	gfloat     *lift,
	gfloat     *lean,
	gboolean   *side
);

/**
 * lf_player_body_set_pose:
 * @self: an #LfPlayerBody
 * @pose: the pose to draw (photo mode; %LF_BODY_POSE_STAND otherwise)
 */
void
lf_player_body_set_pose(
	LfPlayerBody *self,
	LfBodyPose    pose
);

/**
 * lf_player_body_get_pose:
 * @self: an #LfPlayerBody
 *
 * Returns: the pose drawn
 */
LfBodyPose
lf_player_body_get_pose(LfPlayerBody *self);

/**
 * lf_player_body_draw:
 * @self: an #LfPlayerBody
 * @assets: the asset store
 * @eye: (array fixed-size=3): the camera
 *
 * Draws the current frame (needs a graphics context).
 */
void
lf_player_body_draw(
	LfPlayerBody *self,
	LfAssets     *assets,
	const gfloat *eye
);

/**
 * lf_player_body_release_gpu:
 * @self: an #LfPlayerBody
 *
 * Frees GPU data while the graphics context exists.
 */
void
lf_player_body_release_gpu(LfPlayerBody *self);

G_END_DECLS

#endif /* LF_PLAYER_BODY_H */
