/*
 * lf-camera-rig.c - free, first-person and third-person cameras
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Direction convention (matches libregnum's 3D template): forward is
 * (sin yaw cos pitch, sin pitch, cos yaw cos pitch); with Y up in a
 * right-handed space the matching right vector is (-cos yaw, 0, sin yaw).
 *
 * M2 (U2.3): a body-driven rig follows an LfPlayerMotor (the session
 * moves the body; the rig only places the camera), the eye height
 * follows crouching, and the third-person camera sits on a spring arm:
 * a ray from the head towards the wanted camera position shortens the
 * arm to the first solid hit at once, and the arm eases back out at
 * SPRING_ARM_RETURN_SPEED when the view clears.
 *
 * M7 acceptance: the arm also keeps LF_CAMERA_RIG_CLEARANCE of room
 * around the eye (fourteen short rays), so a wall beside the camera or
 * the ground below it is never cut by the near plane.
 *
 * M8 (U8.4): the arm's wanted length is libregnum's LrgCameraZoom
 * (camera.zoom-*): the wheel moves its target, the arm eases there, and
 * zooming in past the near end crosses into first person (the zoom's
 * "crossed" signal sets the mode); every other mode change (the toggle
 * key, scripts) is handed back to the zoom so both agree.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"

#include <libregnum.h>
#include <math.h>

#define PITCH_LIMIT (89.0f)
/* gap kept between the third-person camera and what it hit: a little
 * more than the clearance, so a wall straight behind passes the
 * clearance test (arm_with_clearance()) at once */
#define SPRING_ARM_MARGIN (LF_CAMERA_RIG_CLEARANCE + 0.01f)
/* shortest arm: the camera never enters the head */
#define SPRING_ARM_MIN (0.1f)
/* units per second the arm grows back after an obstruction */
#define SPRING_ARM_RETURN_SPEED (4.0f)
/* units the arm shortens per clearance test (arm_with_clearance()) */
#define SPRING_ARM_STEP (0.15f)
/*
 * M7 acceptance: an arm shorter than SPRING_ARM_COLLAPSE (a camera
 * squeezed against the body in a doorway or a trench) shows nothing but
 * a wall and half a body, so the eye moves into the head and the body
 * is hidden (lf_camera_rig_get_body_visible()) until the arm is longer
 * than SPRING_ARM_EXPAND again (the gap keeps it from flickering).
 */
#define SPRING_ARM_COLLAPSE (1.0f)
#define SPRING_ARM_EXPAND (1.3f)
#define DEG2RAD(d) ((gfloat)((d) * G_PI / 180.0))

struct _LfCameraRig {
	GObject         parent_instance;

	LfHookBus      *hooks;
	LfCameraMode    mode;
	LfCameraMode    body_mode;     /* last first/third person mode */
	gfloat          player[3];
	gfloat          free_eye[3];
	gfloat          yaw;
	gfloat          pitch;
	gfloat          distance;
	gfloat          shoulder;
	gfloat          vertical_speed;
	gboolean        airborne;
	LfGroundFunc    ground;
	gpointer        ground_data;
	GDestroyNotify  ground_destroy;

	/* M2: motor-driven body, crouch eye, third-person spring arm */
	gboolean          body_driven;
	gfloat            eye_height;
	LfCollisionWorld *collision;   /* owned, nullable */
	gfloat            arm;         /* current arm length, < 0 = full */
	gboolean          collapsed;   /* the arm is too short: the eye moved
	                                * into the head (M7 acceptance) */

	/* M3 (U3.5): the hit recoil, Daggerfall Unity's CameraRecoiler */
	gfloat            recoil_timer;       /* radians left, <= 0: none */
	gfloat            recoil_timer_start;
	gfloat            recoil_scale;       /* degrees at full timer */
	gfloat            recoil_axis[2];     /* unit: pitch, yaw share */
	guint32           recoil_seed;        /* sway axis sequence */

	/* M7 contract (movement lane): the head bob's view offset */
	gfloat            bob_side;           /* along the view's right */
	gfloat            bob_nod[2];         /* pitch, yaw degrees */

	/* M8 (U8.4): the arm's wanted length, and the crossing into the eye */
	LrgCameraZoom    *zoom;               /* owned */
	gboolean          syncing;            /* a mode change the zoom made */

	/* M21 (U21.5): photo mode shows the body whatever the arm allows */
	gboolean            force_body;
};

G_DEFINE_FINAL_TYPE(LfCameraRig, lf_camera_rig, G_TYPE_OBJECT)

static void
lf_camera_rig_dispose(GObject *object)
{
	LfCameraRig *self;

	self = LF_CAMERA_RIG(object);
	if (self->zoom != NULL)
		g_signal_handlers_disconnect_by_data(self->zoom, self);
	g_clear_object(&self->zoom);
	g_clear_object(&self->hooks);
	g_clear_object(&self->collision);
	lf_camera_rig_set_ground_func(self, NULL, NULL, NULL);

	G_OBJECT_CLASS(lf_camera_rig_parent_class)->dispose(object);
}

static void
lf_camera_rig_class_init(LfCameraRigClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_camera_rig_dispose;
}

static void
lf_camera_rig_init(LfCameraRig *self)
{
	self->mode = LF_CAMERA_MODE_FIRST_PERSON;
	self->body_mode = LF_CAMERA_MODE_FIRST_PERSON;
	self->distance = 4.0f;
	self->shoulder = 0.6f;
	self->yaw = 180.0f;
	self->eye_height = LF_CAMERA_RIG_EYE_HEIGHT;
	self->arm = -1.0f;
	self->recoil_seed = 0x2545F491u;
	self->zoom = lrg_camera_zoom_new(1.5f, 8.0f);
	lrg_camera_zoom_set_distance(self->zoom, self->distance);
	lrg_camera_zoom_set_resume_distance(self->zoom, self->distance);
}

/* the zoom crossed into or out of first person: the rig follows */
static void
on_zoom_crossed(
	LrgCameraZoom *zoom,
	gboolean       first_person,
	gpointer       user_data
){
	LfCameraRig *self;

	(void)zoom;
	self = LF_CAMERA_RIG(user_data);
	if (self->syncing || self->mode == LF_CAMERA_MODE_FREE)
		return;
	self->syncing = TRUE;
	lf_camera_rig_set_mode(self, first_person ? LF_CAMERA_MODE_FIRST_PERSON
	                                          : LF_CAMERA_MODE_THIRD_PERSON);
	self->syncing = FALSE;
}

LfCameraRig *
lf_camera_rig_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfCameraRig *self;
	gdouble distance;
	gdouble shoulder;
	gdouble zoom_min;
	gdouble zoom_max;
	gdouble zoom_step;
	gdouble zoom_speed;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfCameraRig *)g_object_new(LF_TYPE_CAMERA_RIG, NULL);
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;

	g_object_get(config,
	             "camera-distance", &distance,
	             "camera-shoulder-offset", &shoulder,
	             "camera-zoom-min-distance", &zoom_min,
	             "camera-zoom-max-distance", &zoom_max,
	             "camera-zoom-step", &zoom_step,
	             "camera-zoom-speed", &zoom_speed,
	             NULL);
	self->distance = (gfloat)distance;
	self->shoulder = (gfloat)shoulder;

	/* the configured start mode, without a change notification */
	self->mode = lf_config_get_camera_mode(config);
	if (self->mode != LF_CAMERA_MODE_FREE)
		self->body_mode = self->mode;

	/* M8 (U8.4): the zoom starts at camera.distance (within its limits) */
	lf_camera_rig_set_zoom_limits(self, (gfloat)zoom_min, MAX((gfloat)zoom_max, (gfloat)distance),
	                              (gfloat)zoom_step, (gfloat)zoom_speed);
	lrg_camera_zoom_set_distance(self->zoom, self->distance);
	lrg_camera_zoom_set_resume_distance(self->zoom, self->distance);
	if (self->body_mode == LF_CAMERA_MODE_FIRST_PERSON)
		lrg_camera_zoom_set_first_person(self->zoom, TRUE);
	g_signal_connect(self->zoom, "crossed", G_CALLBACK(on_zoom_crossed), self);
	return self;
}

/* --- direction helpers --- */

static void
forward_flat(
	LfCameraRig *self,
	gfloat      *out
){
	out[0] = sinf(DEG2RAD(self->yaw));
	out[1] = 0.0f;
	out[2] = cosf(DEG2RAD(self->yaw));
}

static void
forward_full(
	LfCameraRig *self,
	gfloat      *out
){
	gfloat cp;

	cp = cosf(DEG2RAD(self->pitch));
	out[0] = sinf(DEG2RAD(self->yaw)) * cp;
	out[1] = sinf(DEG2RAD(self->pitch));
	out[2] = cosf(DEG2RAD(self->yaw)) * cp;
}

static void
right_vector(
	LfCameraRig *self,
	gfloat      *out
){
	out[0] = -cosf(DEG2RAD(self->yaw));
	out[1] = 0.0f;
	out[2] = sinf(DEG2RAD(self->yaw));
}

/* --- mode --- */

LfCameraMode
lf_camera_rig_get_mode(LfCameraRig *self)
{
	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), LF_CAMERA_MODE_FIRST_PERSON);
	return self->mode;
}

void
lf_camera_rig_set_mode(
	LfCameraRig  *self,
	LfCameraMode  mode
){
	LfCameraMode previous;

	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (mode == self->mode)
		return;

	/* the free camera starts exactly where the view was */
	if (mode == LF_CAMERA_MODE_FREE)
		lf_camera_rig_get_eye(self, self->free_eye);
	else
		self->body_mode = mode;

	previous = self->mode;
	self->mode = mode;

	/* M8 (U8.4): a change the zoom did not make is handed to it */
	if (!self->syncing && mode != LF_CAMERA_MODE_FREE) {
		self->syncing = TRUE;
		lrg_camera_zoom_set_first_person(self->zoom, mode == LF_CAMERA_MODE_FIRST_PERSON);
		self->syncing = FALSE;
	}

	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_CAMERA_MODE_CHANGED);
		lf_hook_event_set_string(event, "mode", lf_enum_to_nick(LF_TYPE_CAMERA_MODE, (gint)mode));
		lf_hook_event_set_string(event, "previous",
		                         lf_enum_to_nick(LF_TYPE_CAMERA_MODE, (gint)previous));
		lf_hook_bus_emit(self->hooks, event);
	}
}

void
lf_camera_rig_toggle_person(LfCameraRig *self)
{
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (self->mode == LF_CAMERA_MODE_FREE)
		lf_camera_rig_set_mode(self, self->body_mode);
	else if (self->mode == LF_CAMERA_MODE_FIRST_PERSON)
		lf_camera_rig_set_mode(self, LF_CAMERA_MODE_THIRD_PERSON);
	else
		lf_camera_rig_set_mode(self, LF_CAMERA_MODE_FIRST_PERSON);
}

void
lf_camera_rig_toggle_free(LfCameraRig *self)
{
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (self->mode == LF_CAMERA_MODE_FREE)
		lf_camera_rig_set_mode(self, self->body_mode);
	else
		lf_camera_rig_set_mode(self, LF_CAMERA_MODE_FREE);
}

/* --- state --- */

void
lf_camera_rig_set_player_position(
	LfCameraRig  *self,
	const gfloat *position
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(position != NULL);

	self->player[0] = position[0];
	self->player[1] = position[1];
	self->player[2] = position[2];
	self->vertical_speed = 0.0f;
	self->airborne = FALSE;

	if (self->mode == LF_CAMERA_MODE_FREE)
		lf_camera_rig_get_eye(self, self->free_eye);
}

void
lf_camera_rig_get_player_position(
	LfCameraRig *self,
	gfloat      *position
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(position != NULL);

	position[0] = self->player[0];
	position[1] = self->player[1];
	position[2] = self->player[2];
}

void
lf_camera_rig_translate(
	LfCameraRig  *self,
	const gfloat *offset
){
	guint axis;

	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(offset != NULL);

	/* both positions move so a free camera does not snap to the body */
	for (axis = 0; axis < 3; axis++) {
		self->player[axis] += offset[axis];
		self->free_eye[axis] += offset[axis];
	}
}

void
lf_camera_rig_set_look(
	LfCameraRig *self,
	gfloat       yaw,
	gfloat       pitch
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	self->yaw = fmodf(yaw, 360.0f);
	if (self->yaw < 0.0f)
		self->yaw += 360.0f;
	self->pitch = CLAMP(pitch, -PITCH_LIMIT, PITCH_LIMIT);
}

void
lf_camera_rig_get_look(
	LfCameraRig *self,
	gfloat      *yaw,
	gfloat      *pitch
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (yaw != NULL)
		*yaw = self->yaw;
	if (pitch != NULL)
		*pitch = self->pitch;
}

void
lf_camera_rig_set_ground_func(
	LfCameraRig    *self,
	LfGroundFunc    func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (self->ground_destroy != NULL)
		self->ground_destroy(self->ground_data);

	self->ground = func;
	self->ground_data = user_data;
	self->ground_destroy = destroy;
}

/* --- movement --- */

static void
update_spring_arm(
	LfCameraRig *self,
	gfloat       delta
);

static void
update_recoil(
	LfCameraRig *self,
	gfloat       delta
);

static void
update_free(
	LfCameraRig      *self,
	const LfRigInput *input,
	gfloat            delta
){
	gfloat fwd[3];
	gfloat right[3];
	gfloat speed;
	guint axis;

	forward_full(self, fwd);
	right_vector(self, right);
	speed = LF_CAMERA_RIG_FLY_SPEED * (input->run ? 4.0f : 1.0f) * delta;

	for (axis = 0; axis < 3; axis++)
		self->free_eye[axis] += (fwd[axis] * input->forward + right[axis] * input->right) * speed;
	self->free_eye[1] += input->up * speed;
}

static void
update_body(
	LfCameraRig      *self,
	const LfRigInput *input,
	gfloat            delta
){
	gfloat fwd[3];
	gfloat right[3];
	gfloat speed;
	gfloat ground;
	gboolean has_ground;

	forward_flat(self, fwd);
	right_vector(self, right);
	speed = LF_CAMERA_RIG_WALK_SPEED * (input->run ? 2.0f : 1.0f) * delta;

	self->player[0] += (fwd[0] * input->forward + right[0] * input->right) * speed;
	self->player[2] += (fwd[2] * input->forward + right[2] * input->right) * speed;

	ground = 0.0f;
	has_ground = self->ground != NULL &&
	             self->ground(self->player[0], self->player[2], &ground, self->ground_data);
	if (!has_ground)
		return;

	/* jumping and falling back to the ground */
	if (input->jump && !self->airborne) {
		self->vertical_speed = sqrtf(2.0f * LF_CAMERA_RIG_GRAVITY * LF_CAMERA_RIG_JUMP_HEIGHT);
		self->airborne = TRUE;
	}

	if (self->airborne) {
		self->vertical_speed -= LF_CAMERA_RIG_GRAVITY * delta;
		self->player[1] += self->vertical_speed * delta;
		if (self->player[1] <= ground) {
			self->player[1] = ground;
			self->vertical_speed = 0.0f;
			self->airborne = FALSE;
		}
	} else {
		self->player[1] = ground;
	}
}

void
lf_camera_rig_update(
	LfCameraRig      *self,
	const LfRigInput *input,
	gfloat            delta
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(input != NULL);

	if (self->mode == LF_CAMERA_MODE_FREE)
		update_free(self, input, delta);
	else if (!self->body_driven)
		update_body(self, input, delta);

	/* M8 (U8.4): the zoom eases the arm (and may cross into the eye) */
	if (self->mode != LF_CAMERA_MODE_FREE)
		lrg_camera_zoom_update(self->zoom, MAX(delta, 0.0f));
	update_spring_arm(self, delta);
	update_recoil(self, delta);
}

/* --- derived camera --- */

/*
 * The third-person arm's wanted length: the zoom's, or the near end while
 * the zoom stands in first person (a third person the zoom did not choose
 * yet, such as the first frame after a toggle).
 */
static gfloat
arm_length(LfCameraRig *self)
{
	gfloat length;

	length = lrg_camera_zoom_get_distance(self->zoom);
	if (length <= 0.0f)
		length = lrg_camera_zoom_get_min_distance(self->zoom);
	return length;
}

/* eye height point, shifted sideways in third person */
static void
pivot(
	LfCameraRig *self,
	gfloat      *out
){
	gfloat right[3];
	gfloat side;

	right_vector(self, right);
	side = self->mode == LF_CAMERA_MODE_THIRD_PERSON ? self->shoulder : 0.0f;
	out[0] = self->player[0] + right[0] * side;
	out[1] = self->player[1] + self->eye_height;
	out[2] = self->player[2] + right[2] * side;
}

/*
 * Third-person geometry: the head (the eye point, no shoulder offset),
 * the unit direction from the head to the wanted camera position and
 * the full arm length.
 */
static void
arm_geometry(
	LfCameraRig *self,
	gfloat      *head,
	gfloat      *dir,
	gfloat      *length
){
	gfloat p[3];
	gfloat fwd[3];
	gfloat wanted[3];
	gfloat len;
	guint axis;

	pivot(self, p);
	forward_full(self, fwd);
	head[0] = self->player[0];
	head[1] = self->player[1] + self->eye_height;
	head[2] = self->player[2];
	for (axis = 0; axis < 3; axis++)
		wanted[axis] = p[axis] - fwd[axis] * arm_length(self);
	for (axis = 0; axis < 3; axis++)
		dir[axis] = wanted[axis] - head[axis];
	len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (len > 0.0f) {
		for (axis = 0; axis < 3; axis++)
			dir[axis] /= len;
	}
	*length = len;
}

/*
 * The fourteen probe directions of a clearance test: the six axes and
 * the eight cube diagonals (normalised when used).
 */
static const gfloat probe_dirs[14][3] = {
	{ 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f },
	{ 0.0f, 1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f },
	{ 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f },
	{ 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, -1.0f },
	{ 1.0f, -1.0f, 1.0f }, { 1.0f, -1.0f, -1.0f },
	{ -1.0f, 1.0f, 1.0f }, { -1.0f, 1.0f, -1.0f },
	{ -1.0f, -1.0f, 1.0f }, { -1.0f, -1.0f, -1.0f }
};

/*
 * Distance from @point to the nearest solid geometry along the probe
 * directions, at most @max_distance.  Rays are double-sided, so a point
 * just inside a wall reports the wall too.
 */
static gfloat
clearance_at(
	LfCameraRig  *self,
	const gfloat *point,
	gfloat        max_distance
){
	gfloat nearest;
	guint i;

	nearest = max_distance;
	for (i = 0; i < G_N_ELEMENTS(probe_dirs); i++) {
		LfCollisionHit hit;
		gfloat dir[3];
		gfloat len;

		len = sqrtf(probe_dirs[i][0] * probe_dirs[i][0] + probe_dirs[i][1] * probe_dirs[i][1] +
		            probe_dirs[i][2] * probe_dirs[i][2]);
		dir[0] = probe_dirs[i][0] / len;
		dir[1] = probe_dirs[i][1] / len;
		dir[2] = probe_dirs[i][2] / len;
		if (lf_collision_world_raycast_solid(self->collision, point, dir, nearest, &hit) &&
		    hit.distance < nearest)
			nearest = MAX(hit.distance, 0.0f);
	}
	return nearest;
}

/*
 * Shortens @arm (along @dir from @head) until the eye has
 * LF_CAMERA_RIG_CLEARANCE of room around it, in SPRING_ARM_STEP steps,
 * never below SPRING_ARM_MIN.  The centre ray alone keeps the camera
 * out of what lies behind it; a wall nearly parallel to the arm (the
 * side of a dungeon entrance or a house beside the player) is hit far
 * along the ray or not at all, and would sit inside the near plane.
 */
static gfloat
arm_with_clearance(
	LfCameraRig  *self,
	const gfloat *head,
	const gfloat *dir,
	gfloat        arm
){
	while (arm > SPRING_ARM_MIN) {
		gfloat eye[3];

		eye[0] = head[0] + dir[0] * arm;
		eye[1] = head[1] + dir[1] * arm;
		eye[2] = head[2] + dir[2] * arm;
		if (clearance_at(self, eye, LF_CAMERA_RIG_CLEARANCE) >= LF_CAMERA_RIG_CLEARANCE)
			break;
		arm = MAX(arm - SPRING_ARM_STEP, SPRING_ARM_MIN);
	}
	return arm;
}

/*
 * lf_camera_rig_get_clearance:
 * The clearance of the eye the renderer uses this frame.
 */
gfloat
lf_camera_rig_get_clearance(
	LfCameraRig *self,
	gfloat       max_distance
){
	gfloat eye[3];

	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), -1.0f);

	if (self->collision == NULL)
		return -1.0f;
	lf_camera_rig_get_eye(self, eye);
	return clearance_at(self, eye, MAX(max_distance, 0.0f));
}

/* Longest arm the geometry allows right now (the full length when clear). */
static gfloat
arm_allowed(
	LfCameraRig  *self,
	const gfloat *head,
	const gfloat *dir,
	gfloat        length
){
	LfCollisionHit hit;

	if (self->collision == NULL || length <= 0.0f)
		return length;
	if (!lf_collision_world_raycast_solid(self->collision, head, dir, length + SPRING_ARM_MARGIN, &hit))
		return length;
	return CLAMP(hit.distance - SPRING_ARM_MARGIN, SPRING_ARM_MIN, length);
}

/* shrinks the arm at once on an obstruction, eases it back afterwards */
static void
update_spring_arm(
	LfCameraRig *self,
	gfloat       delta
){
	gfloat head[3];
	gfloat dir[3];
	gfloat length;
	gfloat allowed;

	if (self->mode != LF_CAMERA_MODE_THIRD_PERSON || self->collision == NULL) {
		self->arm = -1.0f;
		self->collapsed = FALSE;
		return;
	}

	arm_geometry(self, head, dir, &length);
	allowed = arm_allowed(self, head, dir, length);
	/* room around the eye: walls beside the camera, the ground below */
	allowed = arm_with_clearance(self, head, dir, allowed);
	if (self->arm < 0.0f || self->arm > length)
		self->arm = length;
	if (allowed < self->arm)
		self->arm = allowed;
	else
		self->arm = MIN(allowed, self->arm + SPRING_ARM_RETURN_SPEED * MAX(delta, 0.0f));

	/* a squeezed arm moves the eye into the head (hysteresis) */
	if (self->arm < MIN(SPRING_ARM_COLLAPSE, length))
		self->collapsed = TRUE;
	else if (self->arm >= MIN(SPRING_ARM_EXPAND, length))
		self->collapsed = FALSE;
}

/*
 * Whether the third-person eye sits in the head this frame: the arm was
 * squeezed (update_spring_arm()) or the geometry allows less than
 * SPRING_ARM_COLLAPSE right now.  @arm receives the arm otherwise.
 */
static gboolean
third_person_collapsed(
	LfCameraRig *self,
	gfloat      *head,
	gfloat      *dir,
	gfloat      *arm
){
	gfloat length;

	arm_geometry(self, head, dir, &length);
	*arm = arm_allowed(self, head, dir, length);
	if (self->arm >= 0.0f)
		*arm = MIN(*arm, self->arm);
	return self->collapsed || *arm < MIN(SPRING_ARM_COLLAPSE, length);
}

/*
 * lf_camera_rig_get_body_visible:
 * Third person with an arm long enough to show the body.
 */
gboolean
lf_camera_rig_get_body_visible(LfCameraRig *self)
{
	gfloat head[3];
	gfloat dir[3];
	gfloat arm;

	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), FALSE);

	if (self->mode != LF_CAMERA_MODE_THIRD_PERSON)
		return FALSE;
	if (self->force_body || self->collision == NULL)
		return TRUE;
	return !third_person_collapsed(self, head, dir, &arm);
}

void
lf_camera_rig_set_force_body(
	LfCameraRig *self,
	gboolean     force
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	self->force_body = !!force;
}

gboolean
lf_camera_rig_get_force_body(LfCameraRig *self)
{
	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), FALSE);

	return self->force_body;
}

void
lf_camera_rig_get_eye(
	LfCameraRig *self,
	gfloat      *eye
){
	gfloat p[3];
	gfloat fwd[3];

	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(eye != NULL);

	switch (self->mode) {
	case LF_CAMERA_MODE_FREE:
		eye[0] = self->free_eye[0];
		eye[1] = self->free_eye[1];
		eye[2] = self->free_eye[2];
		return;
	case LF_CAMERA_MODE_THIRD_PERSON:
		if (self->collision != NULL) {
			gfloat head[3];
			gfloat dir[3];
			gfloat arm;

			/* never further than the geometry allows this frame; a
			 * squeezed arm puts the eye in the head */
			if (third_person_collapsed(self, head, dir, &arm)) {
				eye[0] = head[0];
				eye[1] = head[1];
				eye[2] = head[2];
				return;
			}
			eye[0] = head[0] + dir[0] * arm;
			eye[1] = head[1] + dir[1] * arm;
			eye[2] = head[2] + dir[2] * arm;
			return;
		}
		pivot(self, p);
		forward_full(self, fwd);
		eye[0] = p[0] - fwd[0] * arm_length(self);
		eye[1] = p[1] - fwd[1] * arm_length(self);
		eye[2] = p[2] - fwd[2] * arm_length(self);
		return;
	case LF_CAMERA_MODE_FIRST_PERSON:
	default:
		pivot(self, eye);
		/* the head bob sways the first-person eye sideways */
		if (self->bob_side != 0.0f) {
			gfloat right[3];

			right_vector(self, right);
			eye[0] += right[0] * self->bob_side;
			eye[2] += right[2] * self->bob_side;
		}
		return;
	}
}

void
lf_camera_rig_get_target(
	LfCameraRig *self,
	gfloat      *target
){
	gfloat eye[3];
	gfloat fwd[3];

	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(target != NULL);

	if (self->mode == LF_CAMERA_MODE_THIRD_PERSON && lf_camera_rig_get_body_visible(self)) {
		/* look at the pivot so the player stays framed */
		pivot(self, target);
		return;
	}

	lf_camera_rig_get_eye(self, eye);
	forward_full(self, fwd);
	if (self->mode == LF_CAMERA_MODE_FIRST_PERSON &&
	    (self->recoil_timer > 0.0f || self->bob_nod[0] != 0.0f || self->bob_nod[1] != 0.0f)) {
		gfloat sway;
		gfloat yaw;
		gfloat pitch;
		gfloat cp;

		/* the sway and the head bob's nod offset the view only; the
		 * look stays the motor's */
		sway = 0.0f;
		if (self->recoil_timer > 0.0f)
			sway = sinf(self->recoil_timer) * self->recoil_scale *
			       (self->recoil_timer / self->recoil_timer_start);
		pitch = CLAMP(self->pitch + sway * self->recoil_axis[0] + self->bob_nod[0],
		              -PITCH_LIMIT, PITCH_LIMIT);
		yaw = self->yaw + sway * self->recoil_axis[1] + self->bob_nod[1];
		cp = cosf(DEG2RAD(pitch));
		fwd[0] = sinf(DEG2RAD(yaw)) * cp;
		fwd[1] = sinf(DEG2RAD(pitch));
		fwd[2] = cosf(DEG2RAD(yaw)) * cp;
	}
	target[0] = eye[0] + fwd[0];
	target[1] = eye[1] + fwd[1];
	target[2] = eye[2] + fwd[2];
}

/* --- M2: motor-driven body, crouch eye, spring arm (U2.3) --- */

/*
 * lf_camera_rig_set_body_driven:
 * In first and third person lf_camera_rig_update() leaves the body to
 * the caller (the motor's feet through set_player_position); the free
 * camera still flies.
 */
void
lf_camera_rig_set_body_driven(
	LfCameraRig *self,
	gboolean     driven
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	self->body_driven = driven != FALSE;
	self->vertical_speed = 0.0f;
	self->airborne = FALSE;
}

/*
 * lf_camera_rig_set_eye_height:
 * Non-finite or negative heights are ignored.
 */
void
lf_camera_rig_set_eye_height(
	LfCameraRig *self,
	gfloat       height
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (!isfinite(height) || height < 0.0f)
		return;
	self->eye_height = height;
}

/*
 * lf_camera_rig_set_view_offset:
 * Non-finite values count as 0.  Only the first-person view uses them.
 */
void
lf_camera_rig_set_view_offset(
	LfCameraRig *self,
	gfloat       side,
	gfloat       pitch,
	gfloat       yaw
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	self->bob_side = isfinite(side) ? side : 0.0f;
	self->bob_nod[0] = isfinite(pitch) ? pitch : 0.0f;
	self->bob_nod[1] = isfinite(yaw) ? yaw : 0.0f;
}

/*
 * lf_camera_rig_set_collision_world:
 * The arm restarts at full length (and is clipped on the next query).
 */
void
lf_camera_rig_set_collision_world(
	LfCameraRig      *self,
	LfCollisionWorld *world
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(world == NULL || LF_IS_COLLISION_WORLD(world));

	g_set_object(&self->collision, world);
	self->arm = -1.0f;
	self->collapsed = FALSE;
}

/* --- M3: hit recoil (U3.5) --- */

/* CameraRecoiler.timerSpeed: radians of sway per second */
#define RECOIL_TIMER_SPEED ((gfloat)(2.0 * G_PI))
/* CameraRecoiler.baseMaxRecoilSeverity, degrees */
#define RECOIL_MAX_SEVERITY (50.0f)
/* hits below this fraction of maximum health do not sway */
#define RECOIL_MIN_FRACTION (0.02f)

/* counts the sway down (CameraRecoiler.Update) */
static void
update_recoil(
	LfCameraRig *self,
	gfloat       delta
){
	if (self->recoil_timer <= 0.0f)
		return;
	self->recoil_timer -= MAX(delta, 0.0f) * RECOIL_TIMER_SPEED;
	if (self->recoil_timer <= 0.0f)
		self->recoil_timer = 0.0f;
}

/* AdjustForUserSetting: the share of the maximum severity */
static gfloat
recoil_setting_factor(LfCameraRecoil strength)
{
	switch (strength) {
	case LF_CAMERA_RECOIL_LOW:
		return 0.25f;
	case LF_CAMERA_RECOIL_MEDIUM:
		return 0.5f;
	case LF_CAMERA_RECOIL_HIGH:
		return 0.75f;
	case LF_CAMERA_RECOIL_VERY_HIGH:
		return 1.0f;
	case LF_CAMERA_RECOIL_OFF:
	default:
		return 0.0f;
	}
}

/*
 * lf_camera_rig_add_recoil:
 * Daggerfall Unity's CameraRecoiler (MIT; see docs/licenses.org): a hit
 * taking more than 2% of maximum health starts a sway of
 * (5 + floor(5 * fraction)) half turns along a fresh axis, decaying
 * linearly; its severity is 50 degrees times the setting's share
 * (low 25% .. very high 100%) times the damage factor.  DFU's factor is
 * 1.5% per health point lost; with only the fraction at hand it is
 * 1.5% per percent of maximum health (clamped 0.015 .. 1).  The axis
 * comes from a fixed sequence (presentation only, no gameplay random).
 */
void
lf_camera_rig_add_recoil(
	LfCameraRig    *self,
	LfCameraRecoil  strength,
	gfloat          damage_fraction
){
	gfloat factor;
	gfloat angle;

	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (!isfinite(damage_fraction) || damage_fraction <= RECOIL_MIN_FRACTION ||
	    recoil_setting_factor(strength) <= 0.0f)
		return;
	damage_fraction = MIN(damage_fraction, 1.0f);

	factor = CLAMP(damage_fraction * 100.0f * 0.015f, 0.015f, 1.0f);
	self->recoil_timer_start = (gfloat)(5 + (gint)floorf(damage_fraction * 5.0f)) * (gfloat)G_PI;
	self->recoil_timer = self->recoil_timer_start;
	self->recoil_scale = RECOIL_MAX_SEVERITY * recoil_setting_factor(strength) * factor;

	/* xorshift32 for the sway axis (Random.insideUnitCircle.normalized) */
	self->recoil_seed ^= self->recoil_seed << 13;
	self->recoil_seed ^= self->recoil_seed >> 17;
	self->recoil_seed ^= self->recoil_seed << 5;
	angle = (gfloat)((gdouble)self->recoil_seed / 4294967296.0 * 2.0 * G_PI);
	self->recoil_axis[0] = cosf(angle);
	self->recoil_axis[1] = sinf(angle);
}

/* --- M8 (U8.4): the zoom --- */

/*
 * lf_camera_rig_zoom:
 * The free camera does not zoom.  Zooming out of first person enters
 * third person through the zoom's "crossed" signal (on_zoom_crossed()).
 */
gboolean
lf_camera_rig_zoom(
	LfCameraRig *self,
	gfloat       notches
){
	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), FALSE);

	if (self->mode == LF_CAMERA_MODE_FREE || !isfinite(notches) || notches == 0.0f)
		return FALSE;
	return lrg_camera_zoom_scroll(self->zoom, notches);
}

/*
 * lf_camera_rig_set_distance:
 * A jump without easing; the free camera keeps its mode.
 */
void
lf_camera_rig_set_distance(
	LfCameraRig *self,
	gfloat       distance
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (!isfinite(distance) || self->mode == LF_CAMERA_MODE_FREE)
		return;
	lrg_camera_zoom_set_distance(self->zoom, distance);
	if (distance > 0.0f)
		lrg_camera_zoom_set_resume_distance(self->zoom, distance);
	self->arm = -1.0f;
}

gfloat
lf_camera_rig_get_distance(LfCameraRig *self)
{
	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), 0.0f);

	if (self->mode != LF_CAMERA_MODE_THIRD_PERSON)
		return 0.0f;
	return arm_length(self);
}

gfloat
lf_camera_rig_get_zoom_target(LfCameraRig *self)
{
	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), 0.0f);

	if (self->mode != LF_CAMERA_MODE_THIRD_PERSON)
		return 0.0f;
	return MAX(lrg_camera_zoom_get_target(self->zoom), lrg_camera_zoom_get_min_distance(self->zoom));
}

gboolean
lf_camera_rig_is_zoom_crossing(LfCameraRig *self)
{
	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), FALSE);
	return self->mode == LF_CAMERA_MODE_THIRD_PERSON && lrg_camera_zoom_is_crossing(self->zoom);
}

/*
 * lf_camera_rig_set_zoom_limits:
 * Non-positive or non-finite values keep the current ones.
 */
void
lf_camera_rig_set_zoom_limits(
	LfCameraRig *self,
	gfloat       min_distance,
	gfloat       max_distance,
	gfloat       step,
	gfloat       speed
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	lrg_camera_zoom_set_limits(self->zoom, min_distance,
	                           max_distance > 0.0f ? max_distance
	                                               : lrg_camera_zoom_get_max_distance(self->zoom));
	lrg_camera_zoom_set_step(self->zoom, step);
	if (isfinite(speed) && speed >= 0.0f)
		lrg_camera_zoom_set_speed(self->zoom, speed);
}

void
lf_camera_rig_get_zoom_limits(
	LfCameraRig *self,
	gfloat      *min_distance,
	gfloat      *max_distance
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (min_distance != NULL)
		*min_distance = lrg_camera_zoom_get_min_distance(self->zoom);
	if (max_distance != NULL)
		*max_distance = lrg_camera_zoom_get_max_distance(self->zoom);
}
