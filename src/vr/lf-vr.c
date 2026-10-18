/*
 * lf-vr.c - playing in a headset: the VR runtime, the input, the panel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7; see lf-vr.h.  The controls (docs/vr/input.org), main
 * hand / off hand (vr.main-hand swaps them):
 *
 *   main stick X      turn (snap or smooth, vr.turn)
 *   main trigger      draw a bow; click on the panel
 *   main A            activate along the aim
 *   main B            jump
 *   main stick click  recentre and recalibrate
 *   main swing        a melee strike in the swing's direction
 *   off stick         move (head-relative); clicked: run
 *   off trigger       cast the ready spell (or ready the last one)
 *   off thrust        cast the ready spell
 *   off A (X)         draw or sheathe the weapon
 *   menu, off B (Y)   Escape
 */

#include "librefall.h"
#include "vr/lf-vr-private.h"

#include <math.h>
#include <string.h>

struct _LfVr {
	GObject               parent_instance;

	LfConfig             *config;        /* owned */
	gulong                notify_id;
	LrgVRService         *service;       /* owned */
	LrgVRComfortSettings *settings;      /* owned */
	LfVrRig              *rig;           /* owned */
	LfVrGesture          *gesture[2];    /* owned, per LrgVRHand */
	LfVrPanel            *panel;         /* owned */
	gboolean              running;

	LrgVRHand             main_hand;
	gfloat                ui_distance;
	gfloat                ui_width;

	/* edges and motion */
	guint                 buttons[2];
	gboolean              trigger_down[2];
	gboolean              have_anchor;
	gfloat                last_anchor[3];
	gboolean              window_open;   /* a window was open last apply */
};

G_DEFINE_FINAL_TYPE(LfVr, lf_vr, G_TYPE_OBJECT)

/* --- the vr.* options --- */

static void
read_config(LfVr *self)
{
	LrgVRTurnMode turn;
	gdouble snap;
	gdouble speed;
	gboolean vignette;
	gdouble strength;
	gboolean seated;
	gdouble height;
	gdouble ui_distance;
	gdouble ui_width;
	gdouble swing;
	LrgVRHand hand;
	guint i;

	g_object_get(self->config,
	             "vr-turn", &turn,
	             "vr-snap-angle", &snap,
	             "vr-turn-speed", &speed,
	             "vr-vignette", &vignette,
	             "vr-vignette-strength", &strength,
	             "vr-seated", &seated,
	             "vr-height", &height,
	             "vr-ui-distance", &ui_distance,
	             "vr-ui-width", &ui_width,
	             "vr-swing-speed", &swing,
	             "vr-main-hand", &hand,
	             NULL);
	lrg_vr_comfort_settings_set_turn_mode(self->settings, turn);
	lrg_vr_comfort_settings_set_snap_turn_angle(self->settings, (gfloat)snap);
	lrg_vr_comfort_settings_set_smooth_turn_speed(self->settings, (gfloat)speed);
	lrg_vr_comfort_settings_set_vignette_enabled(self->settings, vignette);
	lrg_vr_comfort_settings_set_vignette_intensity(self->settings, (gfloat)strength);
	lrg_vr_comfort_settings_set_seated(self->settings, seated);
	lf_vr_rig_set_height_offset(self->rig, (gfloat)height);
	self->ui_distance = (gfloat)ui_distance;
	self->ui_width = (gfloat)ui_width;
	for (i = 0; i < 2; i++)
		lf_vr_gesture_set_swing_speed(self->gesture[i], (gfloat)swing);
	self->main_hand = hand == LRG_VR_HAND_LEFT ? LRG_VR_HAND_LEFT : LRG_VR_HAND_RIGHT;
}

static void
on_config_notify(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	if (g_str_has_prefix(pspec->name, "vr-"))
		read_config(LF_VR(user_data));
}

/* --- GObject --- */

static void
lf_vr_dispose(GObject *object)
{
	LfVr *self;

	self = LF_VR(object);
	lf_vr_stop(self);
	if (self->config != NULL && self->notify_id != 0)
		g_clear_signal_handler(&self->notify_id, self->config);
	g_clear_object(&self->config);
	g_clear_object(&self->service);
	g_clear_object(&self->rig);
	g_clear_object(&self->settings);
	g_clear_object(&self->gesture[0]);
	g_clear_object(&self->gesture[1]);
	g_clear_object(&self->panel);
	G_OBJECT_CLASS(lf_vr_parent_class)->dispose(object);
}

static void
lf_vr_class_init(LfVrClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_vr_dispose;
}

static void
lf_vr_init(LfVr *self)
{
	self->main_hand = LRG_VR_HAND_RIGHT;
	self->ui_distance = 1.4f;
	self->ui_width = 1.6f;
}

/* --- public --- */

gboolean
lf_vr_probe(
	gchar  **runtime_name,
	gchar  **system_name,
	GError **error
){
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	return lrg_openxr_service_probe("librefall", runtime_name, system_name, error);
}

LfVr *
lf_vr_new(
	LfConfig     *config,
	LrgVRService *service
){
	LfVr *self;
	g_autoptr(LrgVRComfort) comfort = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(service == NULL || LRG_IS_VR_SERVICE(service), NULL);

	self = (LfVr *)g_object_new(LF_TYPE_VR, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	if (service != NULL) {
		self->service = (LrgVRService *)g_object_ref(service);
	} else {
		LrgOpenXRService *xr;
		gdouble scale;

		/* the eye images' size is fixed when the swapchains are made */
		xr = lrg_openxr_service_new("librefall");
		g_object_get(config, "vr-resolution-scale", &scale, NULL);
		lrg_openxr_service_set_resolution_scale(xr, (gfloat)scale);
		self->service = LRG_VR_SERVICE(xr);
	}
	self->settings = lrg_vr_comfort_settings_new();
	comfort = lrg_vr_comfort_new(self->settings);
	self->rig = lf_vr_rig_new(comfort);
	self->gesture[0] = lf_vr_gesture_new();
	self->gesture[1] = lf_vr_gesture_new();
	self->panel = lf_vr_panel_new(1280, 800);
	read_config(self);
	self->notify_id = g_signal_connect(config, "notify", G_CALLBACK(on_config_notify), self);
	return self;
}

LrgVRService *
lf_vr_get_service(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), NULL);

	return self->service;
}

LfVrRig *
lf_vr_get_rig(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), NULL);

	return self->rig;
}

LfVrPanel *
lf_vr_get_panel(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), NULL);

	return self->panel;
}

LrgVRHand
lf_vr_get_main_hand(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), LRG_VR_HAND_RIGHT);

	return self->main_hand;
}

gboolean
lf_vr_start(
	LfVr    *self,
	GError **error
){
	g_return_val_if_fail(LF_IS_VR(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->running)
		return TRUE;
	if (!lrg_vr_service_initialize(self->service, error))
		return FALSE;
	self->running = TRUE;
	lf_vr_rig_recenter(self->rig);
	lf_vr_gesture_reset(self->gesture[0]);
	lf_vr_gesture_reset(self->gesture[1]);
	self->have_anchor = FALSE;
	return TRUE;
}

void
lf_vr_stop(LfVr *self)
{
	g_return_if_fail(LF_IS_VR(self));

	if (!self->running)
		return;
	self->running = FALSE;
	lrg_vr_service_shutdown(self->service);
}

gboolean
lf_vr_is_running(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), FALSE);

	return self->running;
}

gboolean
lf_vr_should_quit(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), FALSE);

	return self->running && lrg_vr_service_should_quit(self->service);
}

/* a button's press edge on @hand */
static gboolean
pressed(
	guint  now,
	guint  before,
	guint  button
){
	return (now & button) != 0 && (before & button) == 0;
}

/* one hand: its ray into the world and its gesture tracker */
static gboolean
read_hand(
	LfVr      *self,
	LrgVRHand  hand,
	gfloat     delta,
	gfloat    *origin,
	gfloat    *direction
){
	gfloat pose[16];

	if (!lrg_vr_service_is_controller_tracked(self->service, hand)) {
		lf_vr_gesture_reset(self->gesture[hand]);
		return FALSE;
	}
	lrg_vr_service_get_controller_pose(self->service, hand, pose);
	lf_vr_rig_pose_ray(self->rig, pose, origin, direction);
	lf_vr_gesture_feed(self->gesture[hand], origin, delta);
	return TRUE;
}

void
lf_vr_update(
	LfVr         *self,
	const gfloat *anchor,
	gfloat        delta,
	LfVrFrame    *frame
){
	LrgVRHand main_hand;
	LrgVRHand off_hand;
	gfloat head[16];
	guint buttons[2];
	gboolean trigger[2];
	gfloat right[3];
	gfloat up[3];
	gfloat forward[3];
	gfloat speed;
	guint h;

	g_return_if_fail(LF_IS_VR(self));
	g_return_if_fail(anchor != NULL && frame != NULL);

	memset(frame, 0, sizeof(*frame));
	frame->swing = LF_SWING_DIRECTION_NONE;
	if (!self->running)
		return;
	if (!isfinite(delta) || delta < 0.0f)
		delta = 0.0f;

	main_hand = self->main_hand;
	off_hand = main_hand == LRG_VR_HAND_RIGHT ? LRG_VR_HAND_LEFT : LRG_VR_HAND_RIGHT;
	lrg_vr_service_poll_events(self->service);

	/* --- the buttons, and their edges against the last frame --- */
	for (h = 0; h < 2; h++) {
		buttons[h] = lrg_vr_service_get_controller_buttons(self->service, (LrgVRHand)h);
		trigger[h] = lrg_vr_service_get_controller_axis(self->service, (LrgVRHand)h,
		                                                LRG_VR_AXIS_TRIGGER) >= LF_VR_TRIGGER_DOWN ||
		             (buttons[h] & LRG_VR_CONTROLLER_BUTTON_TRIGGER) != 0;
	}
	frame->trigger_held = trigger[main_hand];
	frame->trigger_pressed = trigger[main_hand] && !self->trigger_down[main_hand];
	frame->activate = pressed(buttons[main_hand], self->buttons[main_hand], LRG_VR_CONTROLLER_BUTTON_A);
	frame->jump = pressed(buttons[main_hand], self->buttons[main_hand], LRG_VR_CONTROLLER_BUTTON_B);
	frame->recenter = pressed(buttons[main_hand], self->buttons[main_hand],
	                          LRG_VR_CONTROLLER_BUTTON_THUMBSTICK);
	frame->ready_weapon = pressed(buttons[off_hand], self->buttons[off_hand], LRG_VR_CONTROLLER_BUTTON_A) ||
	                      pressed(buttons[off_hand], self->buttons[off_hand], LRG_VR_CONTROLLER_BUTTON_X);
	frame->menu = pressed(buttons[off_hand], self->buttons[off_hand], LRG_VR_CONTROLLER_BUTTON_MENU) ||
	              pressed(buttons[main_hand], self->buttons[main_hand], LRG_VR_CONTROLLER_BUTTON_MENU) ||
	              pressed(buttons[off_hand], self->buttons[off_hand], LRG_VR_CONTROLLER_BUTTON_B) ||
	              pressed(buttons[off_hand], self->buttons[off_hand], LRG_VR_CONTROLLER_BUTTON_Y);
	frame->cast = trigger[off_hand] && !self->trigger_down[off_hand];
	frame->run = (buttons[off_hand] & LRG_VR_CONTROLLER_BUTTON_THUMBSTICK) != 0;
	for (h = 0; h < 2; h++) {
		self->buttons[h] = buttons[h];
		self->trigger_down[h] = trigger[h];
	}
	if (frame->recenter)
		lf_vr_rig_recenter(self->rig);

	/* --- turning first, so this frame's head already faces the turn --- */
	frame->turned = lf_vr_rig_turn(self->rig,
	                               lrg_vr_service_get_controller_axis(self->service, main_hand,
	                                                                  LRG_VR_AXIS_THUMBSTICK_X),
	                               delta);

	/* --- the head onto the anchor --- */
	lf_vr_rig_set_anchor(self->rig, anchor);
	lrg_vr_service_get_hmd_pose(self->service, head);
	frame->head_tracked = lf_vr_rig_set_head_pose(self->rig, head);
	lf_vr_rig_get_head(self->rig, frame->head, &frame->head_yaw, &frame->head_pitch);
	lf_vr_rig_get_head_axes(self->rig, right, up, forward);

	/* --- the hands: rays and gestures --- */
	frame->aim_valid = read_hand(self, main_hand, delta, frame->aim_origin, frame->aim_direction);
	frame->offhand_valid = read_hand(self, off_hand, delta, frame->offhand_origin,
	                                 frame->offhand_direction);
	if (frame->aim_valid)
		frame->swing = lf_vr_gesture_take_swing(self->gesture[main_hand], right, up);
	if (frame->offhand_valid && lf_vr_gesture_take_thrust(self->gesture[off_hand], forward))
		frame->cast = TRUE;

	/* --- the movement stick (the off hand), head-relative in the game --- */
	frame->move_right = CLAMP(lrg_vr_service_get_controller_axis(self->service, off_hand,
	                                                             LRG_VR_AXIS_THUMBSTICK_X), -1.0f, 1.0f);
	frame->move_forward = CLAMP(lrg_vr_service_get_controller_axis(self->service, off_hand,
	                                                               LRG_VR_AXIS_THUMBSTICK_Y), -1.0f, 1.0f);
	if (fabsf(frame->move_right) < LRG_VR_COMFORT_STICK_DEADZONE)
		frame->move_right = 0.0f;
	if (fabsf(frame->move_forward) < LRG_VR_COMFORT_STICK_DEADZONE)
		frame->move_forward = 0.0f;

	/* --- the vignette: the body's speed (the anchor's) and the turning --- */
	speed = 0.0f;
	if (self->have_anchor && delta > 0.0f) {
		gfloat dx;
		gfloat dz;

		dx = anchor[0] - self->last_anchor[0];
		dz = anchor[2] - self->last_anchor[2];
		speed = sqrtf(dx * dx + dz * dz) / delta;
		/* a teleport (a door, a fast travel) is no motion */
		if (speed > 50.0f)
			speed = 0.0f;
	}
	memcpy(self->last_anchor, anchor, sizeof(self->last_anchor));
	self->have_anchor = TRUE;
	frame->vignette = lrg_vr_comfort_update_vignette(lf_vr_rig_get_comfort(self->rig), speed,
	                                                 delta > 0.0f ? fabsf(frame->turned) / delta : 0.0f,
	                                                 delta);
}

/* the session's player actions of a frame without a window */
static void
apply_play(
	LfVr            *self,
	LfSession       *session,
	const LfVrFrame *frame
){
	LfMelee *melee;
	LfPlayer *player;
	LrgVRHand off_hand;

	off_hand = self->main_hand == LRG_VR_HAND_RIGHT ? LRG_VR_HAND_LEFT : LRG_VR_HAND_RIGHT;
	player = lf_session_get_player(session);
	melee = lf_session_get_melee(session);

	if (frame->activate) {
		g_autoptr(GError) error = NULL;

		if (!lf_session_activate(session, NULL, &error))
			g_debug("vr: activate: %s", error->message);
	}

	/* --- the off hand: spells, the weapon --- */
	if (frame->cast && player != NULL) {
		LfEffectManager *effects;
		g_autoptr(GError) error = NULL;

		effects = lf_entity_get_effects(LF_ENTITY(player));
		if (effects != NULL && lf_effect_manager_get_ready_spell(effects) != NULL) {
			if (lf_effect_manager_cast_ready_spell(effects, &error))
				lrg_vr_service_trigger_haptic(self->service, off_hand, 0.08f, 0.7f);
			else
				g_debug("vr: cast: %s", error->message);
		} else if (effects != NULL && !lf_effect_manager_recast_last_spell(effects, &error)) {
			g_debug("vr: recast: %s", error->message);
		}
	}
	if (melee == NULL)
		return;
	if (frame->ready_weapon)
		lf_melee_toggle_ready(melee);

	/* --- the main hand: a bow draws on the trigger, blades swing --- */
	if (lf_melee_get_weapon_type(melee) == LF_WEAPON_TYPE_BOW) {
		lf_melee_set_attack_held(melee, frame->trigger_held);
	} else if (frame->swing != LF_SWING_DIRECTION_NONE && lf_melee_is_ready(melee)) {
		if (lf_melee_attack(melee, frame->swing))
			lrg_vr_service_trigger_haptic(self->service, self->main_hand, 0.05f, 0.6f);
	}
}

gboolean
lf_vr_apply(
	LfVr            *self,
	LfSession       *session,
	LfUiManager     *ui,
	gboolean         ui_modal,
	const LfVrFrame *frame
){
	gboolean window;
	gboolean consumed;

	g_return_val_if_fail(LF_IS_VR(self), FALSE);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(ui == NULL || LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(frame != NULL, FALSE);

	if (!self->running)
		return FALSE;

	/* --- the aim: the main hand points for the whole session --- */
	if (session != NULL) {
		if (frame->aim_valid)
			lf_session_set_aim_ray(session, frame->aim_origin, frame->aim_direction);
		else
			lf_session_set_aim_ray(session, NULL, NULL);
	}

	/* --- the panel: frozen where a window opened, else after the head --- */
	/* (the game sizes the panel to the window: the UI's pointer space) */
	window = ui != NULL && ui_modal;
	if (frame->head_tracked && (!window || !self->window_open || !lf_vr_panel_is_placed(self->panel))) {
		gfloat yaw;

		yaw = frame->head_yaw;
		/* the HUD follows lazily: only once the head turned away */
		if (!window && lf_vr_panel_is_placed(self->panel)) {
			gfloat off;

			off = (gfloat)fmod((gdouble)(frame->head_yaw - lf_vr_panel_get_yaw(self->panel)) + 540.0,
			                   360.0) - 180.0f;
			yaw = fabsf(off) > 35.0f ? frame->head_yaw : lf_vr_panel_get_yaw(self->panel);
		}
		lf_vr_panel_place(self->panel, frame->head, yaw, self->ui_distance, self->ui_width);
	}
	self->window_open = window;

	consumed = FALSE;
	if (window) {
		consumed = lf_vr_panel_pointer(self->panel, ui,
		                               frame->aim_valid ? frame->aim_origin : NULL,
		                               frame->aim_valid ? frame->aim_direction : NULL,
		                               frame->trigger_held);
		if (consumed)
			lrg_vr_service_trigger_haptic(self->service, self->main_hand, 0.02f, 0.3f);
		return consumed;
	}
	/* no window: a release still reaches the UI, then the frame plays */
	(void)lf_vr_panel_pointer(self->panel, NULL, NULL, NULL, FALSE);
	if (session != NULL)
		apply_play(self, session, frame);
	return consumed;
}
