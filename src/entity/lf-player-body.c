/*
 * lf-player-body.c - the third-person body: a directional, animated sprite
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported in behaviour from Daggerfall Unity's
 * MobilePersonBillboard (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity): the people
 * archives per race, gender and outfit, MoveAnims (five records for
 * eight directions, three mirrored) and the walking frame rate.  The
 * tables and the orientation rule are M6's (lf-npc-private.h), shared
 * with the townsfolk so the player looks like the people of the world.
 *
 * DFU's idle record faces the viewer, which is wrong for a body seen
 * from behind; a standing player shows the first frame of the walking
 * record of the viewing direction instead.
 *
 * A swing or a cast is not in the townsfolk sheet (records 0..4 walk,
 * record 5 the camera-facing idle). Those bodies lunge or lift. A
 * combat sheet, the beast archives and any archive with the enemy
 * layout, plays the attack records (walk record + 5) and, when the
 * file has them, the spell records (walk record + 20), the same blocks
 * LfMobileBillboard uses.
 */

#include "librefall.h"
#include "entity/lf-npc-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* a feet jump this long is a teleport, not a step */
#define BODY_TELEPORT_DISTANCE (10.0f)

/* walking frames assumed before the archive is read */
#define BODY_DEFAULT_FRAMES (4u)

/* enemy layout: attack records follow the five walking ones; the spell
 * block starts at 20, so it needs 25 records (0..24) */
#define BODY_ATTACK_RECORD (5)
#define BODY_SPELL_RECORD  (20)
#define BODY_COMBAT_RECORDS (10u)
#define BODY_SPELL_RECORDS  (25u)

struct _LfPlayerBody {
	GObject             parent_instance;

	gint                archive;
	gboolean            archive_forced;
	gint                beast;     /* the beast form's archive, -1 */
	guint               frames;

	gfloat              feet[3];
	gfloat              yaw;
	gboolean            has_feet;
	gboolean            walking;
	gdouble             anim_time;
	LfBodyPose          pose;      /* photo mode's pose (gaps) */
	gfloat              strike;    /* 0..1 through a swing; < 0 none */
	gfloat              cast;      /* 0..1 through a cast; < 0 none */
	gboolean            combat_sheet;
	guint               record_count;

	LrgBillboardBatch  *batch;     /* GPU, created on first draw */
};

G_DEFINE_FINAL_TYPE(LfPlayerBody, lf_player_body, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfBodyPose, lf_body_pose,
	G_DEFINE_ENUM_VALUE(LF_BODY_POSE_STAND, "stand"),
	G_DEFINE_ENUM_VALUE(LF_BODY_POSE_BOW, "bow"),
	G_DEFINE_ENUM_VALUE(LF_BODY_POSE_SIT, "sit"),
	G_DEFINE_ENUM_VALUE(LF_BODY_POSE_CHEER, "cheer"),
	G_DEFINE_ENUM_VALUE(LF_BODY_POSE_SLUMP, "slump"),
	G_DEFINE_ENUM_VALUE(LF_BODY_POSE_WAVE, "wave"),
	G_DEFINE_ENUM_VALUE(LF_BODY_POSE_LEAN, "lean"))

const gchar *
lf_body_pose_get_label(LfBodyPose pose)
{
	static const gchar *const labels[LF_BODY_POSE_COUNT] = {
		"Standing", "Bow", "Sitting", "Cheer", "Slump", "Wave", "At ease"
	};

	return (guint)pose < LF_BODY_POSE_COUNT ? labels[pose] : labels[0];
}

/* the shape of each pose: height share, lift, lean (negative: away from the viewer) and whether it leans to the side */
void
lf_body_pose_get_shape(
	LfBodyPose  pose,
	gfloat     *height_scale,
	gfloat     *lift,
	gfloat     *lean,
	gboolean   *side
){
	gfloat h;
	gfloat l;
	gfloat t;
	gboolean sideways;

	h = 1.0f;
	l = 0.0f;
	t = 0.0f;
	sideways = FALSE;
	switch (pose) {
	case LF_BODY_POSE_BOW:
		t = 0.30f;
		h = 0.96f;
		break;
	case LF_BODY_POSE_SIT:
		h = 0.72f;
		break;
	case LF_BODY_POSE_CHEER:
		h = 1.06f;
		l = 0.22f;
		t = 0.10f;
		sideways = TRUE;
		break;
	case LF_BODY_POSE_SLUMP:
		h = 0.90f;
		t = 0.18f;
		break;
	case LF_BODY_POSE_WAVE:
		t = 0.12f;
		sideways = TRUE;
		break;
	case LF_BODY_POSE_LEAN:
		t = -0.14f;
		break;
	case LF_BODY_POSE_STAND:
	default:
		break;
	}
	if (height_scale != NULL)
		*height_scale = h;
	if (lift != NULL)
		*lift = l;
	if (lean != NULL)
		*lean = t;
	if (side != NULL)
		*side = sideways;
}

void
lf_player_body_set_pose(
	LfPlayerBody *self,
	LfBodyPose    pose
){
	g_return_if_fail(LF_IS_PLAYER_BODY(self));

	self->pose = (guint)pose < LF_BODY_POSE_COUNT ? pose : LF_BODY_POSE_STAND;
}

LfBodyPose
lf_player_body_get_pose(LfPlayerBody *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_BODY(self), LF_BODY_POSE_STAND);

	return self->pose;
}

static void
lf_player_body_finalize(GObject *object)
{
	LfPlayerBody *self;

	self = LF_PLAYER_BODY(object);
	g_clear_object(&self->batch);
	G_OBJECT_CLASS(lf_player_body_parent_class)->finalize(object);
}

static void
lf_player_body_class_init(LfPlayerBodyClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_player_body_finalize;
}

static void
lf_player_body_init(LfPlayerBody *self)
{
	self->archive = lf_npc_mobile_archive(LF_RACE_BRETON, LF_MOBILE_GENDER_MALE, 0, FALSE);
	self->beast = -1;
	self->frames = BODY_DEFAULT_FRAMES;
	/* zero would be the first frame of a swing */
	self->strike = -1.0f;
	self->cast = -1.0f;
}

LfPlayerBody *
lf_player_body_new(void)
{
	return (LfPlayerBody *)g_object_new(LF_TYPE_PLAYER_BODY, NULL);
}

void
lf_player_body_set_character(
	LfPlayerBody   *self,
	LfRace          race,
	LfMobileGender  gender,
	gint            variant
){
	gint archive;

	g_return_if_fail(LF_IS_PLAYER_BODY(self));

	if (self->archive_forced)
		return;
	archive = lf_npc_mobile_archive(race, gender, variant, FALSE);
	if (archive != self->archive) {
		self->archive = archive;
		self->frames = BODY_DEFAULT_FRAMES;
		self->record_count = 0;
		if (self->beast < 0)
			self->combat_sheet = FALSE;
	}
}

void
lf_player_body_set_archive(
	LfPlayerBody *self,
	gint          archive
){
	g_return_if_fail(LF_IS_PLAYER_BODY(self));
	g_return_if_fail(archive >= 0);

	self->archive = archive;
	self->archive_forced = TRUE;
	self->frames = BODY_DEFAULT_FRAMES;
	self->record_count = 0;
	if (self->beast < 0)
		self->combat_sheet = FALSE;
}

/*
 * lf_player_body_set_beast_archive:
 * The beast replaces the person while set; a change of the archive
 * drawn rereads its frame count.
 */
void
lf_player_body_set_beast_archive(
	LfPlayerBody *self,
	gint          archive
){
	g_return_if_fail(LF_IS_PLAYER_BODY(self));

	archive = archive >= 0 ? archive : -1;
	if (archive == self->beast)
		return;
	self->beast = archive;
	self->frames = BODY_DEFAULT_FRAMES;
	/* the old file's record count does not describe the new archive */
	self->record_count = 0;
	self->combat_sheet = archive >= 0;
}

/* the archive drawn: the beast over the person */
static gint
drawn_archive(LfPlayerBody *self)
{
	return self->beast >= 0 ? self->beast : self->archive;
}

gint
lf_player_body_get_archive(LfPlayerBody *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_BODY(self), -1);

	return drawn_archive(self);
}

void
lf_player_body_set_frame_count(
	LfPlayerBody *self,
	guint         frames
){
	g_return_if_fail(LF_IS_PLAYER_BODY(self));

	self->frames = MAX(frames, 1u);
}

/* negative, or not a number: no action. Above 1 clamps to the end. */
static gfloat
clamp_progress(gfloat progress)
{
	if (!(progress >= 0.0f))
		return -1.0f;
	if (progress > 1.0f)
		return 1.0f;
	return progress;
}

void
lf_player_body_set_strike(
	LfPlayerBody *self,
	gfloat        progress
){
	g_return_if_fail(LF_IS_PLAYER_BODY(self));

	self->strike = clamp_progress(progress);
}

gfloat
lf_player_body_get_strike(LfPlayerBody *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_BODY(self), -1.0f);

	return self->strike;
}

void
lf_player_body_set_cast(
	LfPlayerBody *self,
	gfloat        progress
){
	g_return_if_fail(LF_IS_PLAYER_BODY(self));

	self->cast = clamp_progress(progress);
}

gfloat
lf_player_body_get_cast(LfPlayerBody *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_BODY(self), -1.0f);

	return self->cast;
}

/*
 * lf_player_body_set_record_count:
 * Ten records is the walking block plus the attack block. The beast
 * stays a combat sheet when this is told a short file: the catalogue
 * says the archive has the enemy layout even before the file is read.
 */
void
lf_player_body_set_record_count(
	LfPlayerBody *self,
	guint         records
){
	g_return_if_fail(LF_IS_PLAYER_BODY(self));

	self->record_count = records;
	if (self->beast < 0)
		self->combat_sheet = records >= BODY_COMBAT_RECORDS;
}

void
lf_player_body_get_action_shape(
	LfPlayerBody *self,
	gfloat       *lunge,
	gfloat       *lift,
	gfloat       *lean
){
	gfloat along;
	gfloat up;
	gfloat bend;
	gfloat sine;

	along = 0.0f;
	up = 0.0f;
	bend = 0.0f;
	if (!LF_IS_PLAYER_BODY(self) || self->combat_sheet) {
		if (lunge != NULL)
			*lunge = 0.0f;
		if (lift != NULL)
			*lift = 0.0f;
		if (lean != NULL)
			*lean = 0.0f;
		return;
	}
	/* a swing wins: the cast's lift would fight the step */
	if (self->strike >= 0.0f) {
		sine = sinf(self->strike * (gfloat)G_PI);
		along = sine * LF_PLAYER_BODY_LUNGE;
		bend = sine * LF_PLAYER_BODY_STRIKE_LEAN;
	} else if (self->cast >= 0.0f) {
		sine = sinf(self->cast * (gfloat)G_PI);
		up = sine * LF_PLAYER_BODY_CAST_LIFT;
		bend = sine * LF_PLAYER_BODY_CAST_LEAN;
	}
	if (lunge != NULL)
		*lunge = along;
	if (lift != NULL)
		*lift = up;
	if (lean != NULL)
		*lean = bend;
}

/*
 * lf_player_body_update:
 * The walk follows the feet: the horizontal distance moved this update
 * over @delta is the speed.  The animation clock only runs while
 * walking and restarts when the body stops.
 */
void
lf_player_body_update(
	LfPlayerBody *self,
	const gfloat *feet,
	gfloat        yaw,
	gdouble       delta
){
	gfloat dx;
	gfloat dz;
	gfloat distance;

	g_return_if_fail(LF_IS_PLAYER_BODY(self));
	g_return_if_fail(feet != NULL);

	self->yaw = isfinite(yaw) ? yaw : 0.0f;
	if (!self->has_feet) {
		memcpy(self->feet, feet, sizeof(self->feet));
		self->has_feet = TRUE;
		return;
	}
	dx = feet[0] - self->feet[0];
	dz = feet[2] - self->feet[2];
	distance = sqrtf(dx * dx + dz * dz);
	memcpy(self->feet, feet, sizeof(self->feet));
	if (!(delta > 0.0))
		return;
	if (distance > BODY_TELEPORT_DISTANCE) {
		self->walking = FALSE;
		self->anim_time = 0.0;
		return;
	}
	self->walking = distance / (gfloat)delta > LF_PLAYER_BODY_MOVE_THRESHOLD;
	if (self->walking)
		self->anim_time += delta;
	else
		self->anim_time = 0.0;
}

gboolean
lf_player_body_is_walking(LfPlayerBody *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_BODY(self), FALSE);

	return self->walking;
}

void
lf_player_body_get_position(
	LfPlayerBody *self,
	gfloat       *out,
	gfloat       *out_yaw
){
	g_return_if_fail(LF_IS_PLAYER_BODY(self));
	g_return_if_fail(out != NULL);

	memcpy(out, self->feet, sizeof(self->feet));
	if (out_yaw != NULL)
		*out_yaw = self->yaw;
}

/* one frame of @progress (0..1) inside a record of @frames, the last
 * frame at the end so the swing does not wrap back to the start */
static gint
progress_frame(
	gfloat progress,
	guint  frames
){
	gint frame;

	if (frames <= 1)
		return 0;
	if (progress >= 1.0f)
		return (gint)frames - 1;
	if (progress <= 0.0f)
		return 0;
	frame = (gint)(progress * (gfloat)frames);
	if (frame < 0)
		frame = 0;
	if (frame >= (gint)frames)
		frame = (gint)frames - 1;
	return frame;
}

/* the enemy block for this action, or the walking record of a townsfolk */
static gint
action_record(
	gint     walk_record,
	gboolean combat_sheet,
	guint    record_count,
	gboolean cast
){
	if (!combat_sheet)
		return walk_record;
	if (cast && record_count >= BODY_SPELL_RECORDS)
		return walk_record + BODY_SPELL_RECORD;
	return walk_record + BODY_ATTACK_RECORD;
}

void
lf_player_body_get_frame(
	LfPlayerBody *self,
	const gfloat *viewer,
	gint         *out_record,
	gint         *out_frame,
	gboolean     *out_flip
){
	gint record;
	gboolean flip;
	gint frame;

	g_return_if_fail(LF_IS_PLAYER_BODY(self));
	g_return_if_fail(viewer != NULL);

	lf_npc_mobile_view(lf_npc_view_orientation(self->feet, self->yaw, viewer), &record, &flip);
	frame = 0;
	if (self->strike >= 0.0f) {
		record = action_record(record, self->combat_sheet, self->record_count, FALSE);
		frame = progress_frame(self->strike, self->frames);
	} else if (self->cast >= 0.0f) {
		record = action_record(record, self->combat_sheet, self->record_count, TRUE);
		frame = progress_frame(self->cast, self->frames);
	} else if (self->walking) {
		frame = (gint)(self->anim_time * (gdouble)LF_PLAYER_BODY_WALK_FPS) % (gint)self->frames;
	}
	if (out_record != NULL)
		*out_record = record;
	if (out_frame != NULL)
		*out_frame = frame;
	if (out_flip != NULL)
		*out_flip = flip;
}

/*
 * lf_player_body_draw:
 * One quad in its own billboard batch (the townsfolk's path), the
 * frame count of the record read from the archive on the way.
 */
void
lf_player_body_draw(
	LfPlayerBody *self,
	LfAssets     *assets,
	const gfloat *eye
){
	LfTextureFile *file;
	GrlTexture *texture;
	GrlVector3 position;
	GrlVector3 camera;
	GrlRectangle uv;
	gfloat width;
	gfloat height;
	gfloat lunge;
	gfloat rise;
	gfloat bend;
	gfloat rad;
	gfloat facing_x;
	gfloat facing_z;
	gboolean flip;
	gboolean fallback;
	gint record;
	gint frame;
	gint archive;
	guint index;

	g_return_if_fail(LF_IS_PLAYER_BODY(self));
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	archive = drawn_archive(self);
	if (!self->has_feet || archive < 0)
		return;
	file = lf_assets_get_texture_file(assets, (guint)archive, NULL);
	if (file == NULL)
		return;
	/* the record count decides a combat sheet before the frame is chosen */
	lf_player_body_set_record_count(self, lf_texture_file_get_record_count(file));
	lf_player_body_get_frame(self, eye, &record, &frame, &flip);
	fallback = FALSE;
	if (self->record_count == 0 || (guint)record >= self->record_count) {
		/* an action record this archive does not have: the walk view */
		lf_npc_mobile_view(lf_npc_view_orientation(self->feet, self->yaw, eye), &record, &flip);
		frame = 0;
		fallback = TRUE;
		if (self->record_count == 0 || (guint)record >= self->record_count)
			return;
	}
	self->frames = MAX(lf_texture_file_get_frame_count(file, (guint)record), 1u);
	if (!fallback && self->strike >= 0.0f)
		frame = progress_frame(self->strike, self->frames);
	else if (!fallback && self->cast >= 0.0f)
		frame = progress_frame(self->cast, self->frames);
	else if (!fallback)
		frame %= (gint)self->frames;
	texture = lf_assets_get_texture(assets, (guint)archive, (guint)record, (guint)frame, TRUE,
	                                NULL);
	if (texture == NULL ||
	    !lf_assets_get_billboard_size(assets, (guint)archive, (guint)record, &width, &height,
	                                  NULL))
		return;

	if (self->batch == NULL)
		self->batch = lrg_billboard_batch_new();
	lrg_billboard_batch_clear(self->batch);
	{
		/* gaps (G10): the pose's shape: a share of the height, a lift, a lean of the top */
		gfloat scale;
		gfloat lift;
		gfloat lean;
		gboolean side;

		lf_body_pose_get_shape(self->pose, &scale, &lift, &lean, &side);
		/* a swing steps along the facing; a cast rises. Photo mode's
		 * pose then adds its own lift and, when it is not a stand,
		 * its own lean, which replaces the action's. */
		lf_player_body_get_action_shape(self, &lunge, &rise, &bend);
		rad = self->yaw * (gfloat)G_PI / 180.0f;
		facing_x = sinf(rad);
		facing_z = cosf(rad);
		position.x = self->feet[0] + facing_x * lunge;
		position.y = self->feet[1] + rise + lift;
		position.z = self->feet[2] + facing_z * lunge;
		index = lrg_billboard_batch_add(self->batch, 0, &position, width, height * scale);
		if (self->pose != LF_BODY_POSE_STAND) {
			gfloat dx;
			gfloat dz;
			gfloat length;

			/* toward the viewer, or (sideways) to the viewer's right */
			dx = eye[0] - self->feet[0];
			dz = eye[2] - self->feet[2];
			length = sqrtf(dx * dx + dz * dz);
			if (length > 1e-4f) {
				dx /= length;
				dz /= length;
				if (side) {
					gfloat tx = dx;

					dx = -dz;
					dz = tx;
				}
				lrg_billboard_batch_set_sway(self->batch, index, 1.0f);
				lrg_billboard_batch_set_wind(self->batch, dx, dz, lean, 0.0f, 0.0f);
			}
		} else if (bend > 0.0f) {
			/* into the swing or the cast, along the facing */
			lrg_billboard_batch_set_sway(self->batch, index, 1.0f);
			lrg_billboard_batch_set_wind(self->batch, facing_x, facing_z, bend, 0.0f, 0.0f);
		}
	}
	lrg_billboard_batch_set_material_texture(self->batch, 0, texture);
	uv.x = flip ? 1.0f : 0.0f;
	uv.y = 0.0f;
	uv.width = flip ? -1.0f : 1.0f;
	uv.height = 1.0f;
	lrg_billboard_batch_set_uv(self->batch, index, &uv);
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	/* gaps G8: receives the sun's shadows and casts next frame */
	lf_lighting_billboard_actor(self->batch);
	lrg_billboard_batch_draw(self->batch, &camera);
}

void
lf_player_body_release_gpu(LfPlayerBody *self)
{
	g_return_if_fail(LF_IS_PLAYER_BODY(self));

	g_clear_object(&self->batch);
}
