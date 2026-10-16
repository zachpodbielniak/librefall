/*
 * lf-movement-feature.c - the "movement" built-in feature
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  In the windowed game this feature:
 *
 * - makes sure the session has its LfMovement (breath, drowning, the
 *   motor's skills, climbing and swimming tallies, HUD messages, water
 *   sounds, the save section) through lf_movement_get_for_session();
 * - draws the water surfaces of the space after the world
 *   (LF_HOOK_POST_DRAW, inside the 3D mode) with an LfWaterRenderer;
 * - draws the underwater tint in the same pass while the camera is below
 *   a surface.
 *
 * It is the interim path of docs/design/lane-requests/movement.org: once
 * the session owns the movement and LfGame draws the water itself, the
 * feature goes away.  Swimming itself needs none of this (the motor
 * reads the collision world's water).
 */

#include "librefall.h"
#include "physics/lf-movement-feature-private.h"

struct _LfFeatureMovement {
	LfFeature        parent_instance;

	LfGame          *game;       /* borrowed: the game outlives its features */
	LfWaterRenderer *renderer;   /* owned */
};

G_DEFINE_FINAL_TYPE(LfFeatureMovement, lf_feature_movement, LF_TYPE_FEATURE)

/* the session of the game, with its movement attached */
static LfSession *
attached_session(LfFeatureMovement *self)
{
	LfSession *session;

	if (self->game == NULL)
		return NULL;
	session = lf_game_get_session(self->game);
	if (session != NULL)
		lf_movement_get_for_session(session);
	return session;
}

/*
 * on_post_draw:
 * The water surfaces, translucent, after the opaque world; then, with
 * the camera under water, the underwater tint (in the 3D pass: the
 * draw-hud pass draws above the HUD frames).
 */
static gboolean
on_post_draw(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFeatureMovement *self;
	LfSession *session;
	LfPlayerMotor *motor;
	LfWater *water;
	g_autoptr(LfWater) scratch = NULL;
	gfloat eye[3];

	(void)event;
	self = LF_FEATURE_MOVEMENT(user_data);
	session = attached_session(self);
	if (session == NULL)
		return FALSE;
	lf_water_renderer_draw_session(self->renderer, session);

	motor = lf_session_get_player_motor(session);
	if (motor == NULL)
		return FALSE;
	water = lf_player_motor_get_water(motor);
	if (water == NULL && lf_player_motor_get_collision_world(motor) != NULL) {
		scratch = lf_water_new();
		lf_collision_world_fill_water(lf_player_motor_get_collision_world(motor), scratch);
		water = scratch;
	}
	lf_camera_rig_get_eye(lf_game_get_rig(self->game), eye);
	lf_water_renderer_draw_underwater_3d(self->renderer, water, eye);
	return FALSE;
}

static gboolean
movement_activate(
	LfFeature  *feature,
	LfGame     *game,
	GError    **error
){
	LfFeatureMovement *self;

	(void)error;
	self = LF_FEATURE_MOVEMENT(feature);
	self->game = game;
	if (self->renderer == NULL)
		self->renderer = lf_water_renderer_new();
	/* the session's movement attaches on the first drawn frame */
	lf_hook_bus_connect(lf_game_get_hooks(game), LF_HOOK_POST_DRAW, on_post_draw, self, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	return TRUE;
}

static void
movement_deactivate(
	LfFeature *feature,
	LfGame    *game
){
	LfFeatureMovement *self;

	(void)game;
	self = LF_FEATURE_MOVEMENT(feature);
	if (self->renderer != NULL)
		lf_water_renderer_release_gpu(self->renderer);
	self->game = NULL;
}

static void
lf_feature_movement_dispose(GObject *object)
{
	LfFeatureMovement *self;

	self = LF_FEATURE_MOVEMENT(object);
	g_clear_object(&self->renderer);

	G_OBJECT_CLASS(lf_feature_movement_parent_class)->dispose(object);
}

static void
lf_feature_movement_class_init(LfFeatureMovementClass *klass)
{
	LfFeatureClass *fc;

	G_OBJECT_CLASS(klass)->dispose = lf_feature_movement_dispose;
	fc = LF_FEATURE_CLASS(klass);
	fc->id = "movement";
	fc->description = "Breath, drowning and swimming rules, dungeon water surfaces, underwater tint";
	fc->default_enabled = TRUE;
	fc->activate = movement_activate;
	fc->deactivate = movement_deactivate;
}

static void
lf_feature_movement_init(LfFeatureMovement *self)
{
	self->game = NULL;
	self->renderer = NULL;
}
