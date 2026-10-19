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
 *
 * Gaps (G10): the map is rebindable (vr.bind-*, see lf_vr_binding_parse());
 * vr.locomotion teleport swaps the movement stick for an arc and a jump;
 * vr.room-scale walks the body with the head; the virtual keyboard stands
 * under the panel while a frame of the UI wants typing.
 */

#include "librefall.h"
#include "vr/lf-vr-private.h"
#include "physics/lf-physics-private.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfVrAction, lf_vr_action,
	G_DEFINE_ENUM_VALUE(LF_VR_ACTION_ACTIVATE, "activate"),
	G_DEFINE_ENUM_VALUE(LF_VR_ACTION_JUMP, "jump"),
	G_DEFINE_ENUM_VALUE(LF_VR_ACTION_RECENTER, "recenter"),
	G_DEFINE_ENUM_VALUE(LF_VR_ACTION_READY_WEAPON, "ready-weapon"),
	G_DEFINE_ENUM_VALUE(LF_VR_ACTION_MENU, "menu"),
	G_DEFINE_ENUM_VALUE(LF_VR_ACTION_CAST, "cast"),
	G_DEFINE_ENUM_VALUE(LF_VR_ACTION_RUN, "run"))

/* a trigger counts as a button of its own: pulled past LF_VR_TRIGGER_DOWN or reported by the runtime */
#define VIRTUAL_TRIGGER (0x80000000u)

/* one "hand:button" of a binding: hand 0 main, 1 off, 2 either */
typedef struct {
	guint hand;
	guint mask;
} Binding;

#define BINDING_MAX (4)

typedef struct {
	Binding entries[BINDING_MAX];
	guint   count;
} BindingList;

/* the defaults, in LfVrAction order (and the option names' suffixes) */
static const struct {
	const gchar *option;
	const gchar *fallback;
} binding_defaults[LF_VR_ACTION_COUNT] = {
	{ "vr-bind-activate", "main:a" },
	{ "vr-bind-jump", "main:b" },
	{ "vr-bind-recenter", "main:stick" },
	{ "vr-bind-ready-weapon", "off:a" },
	{ "vr-bind-menu", "any:menu,off:b" },
	{ "vr-bind-cast", "off:trigger" },
	{ "vr-bind-run", "off:stick" }
};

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

	/* motion */
	gboolean              have_anchor;
	gfloat                last_anchor[3];
	gboolean              window_open;   /* a window was open last apply */

	/* gaps (G10) */
	gchar                *binding_text[LF_VR_ACTION_COUNT];
	BindingList           bindings[LF_VR_ACTION_COUNT];
	guint                 state[2];      /* buttons plus the virtual trigger, last frame */
	LrgVRLocomotionMode   locomotion;
	gboolean              room_scale;
	gboolean              tp_armed;      /* the stick was pushed forward */
	gboolean              tp_aiming;     /* last frame's frame->teleport_aiming */
	gboolean              tp_valid;
	gfloat                tp_target[3];
	gfloat                tp_arc[LF_VR_ARC_POINTS * 3];
	guint                 tp_arc_count;
	gfloat                blink;
	LfVrKeyboard         *keyboard;      /* owned */
	LfVrPanel            *keyboard_panel;/* owned */
	gboolean              keyboard_shown;
	gboolean              key_down;
};

G_DEFINE_FINAL_TYPE(LfVr, lf_vr, G_TYPE_OBJECT)

/* --- bindings --- */

/* the mask of a button name, 0 when it is none */
static guint
button_mask(const gchar *name)
{
	static const struct {
		const gchar *name;
		guint        mask;
	} buttons[] = {
		/* a and b also take X and Y: a Touch-style left hand reports its X and Y as A and B */
		{ "a", LRG_VR_CONTROLLER_BUTTON_A | LRG_VR_CONTROLLER_BUTTON_X },
		{ "b", LRG_VR_CONTROLLER_BUTTON_B | LRG_VR_CONTROLLER_BUTTON_Y },
		{ "x", LRG_VR_CONTROLLER_BUTTON_X },
		{ "y", LRG_VR_CONTROLLER_BUTTON_Y },
		{ "menu", LRG_VR_CONTROLLER_BUTTON_MENU },
		{ "grip", LRG_VR_CONTROLLER_BUTTON_GRIP },
		{ "trigger", VIRTUAL_TRIGGER },
		{ "stick", LRG_VR_CONTROLLER_BUTTON_THUMBSTICK }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(buttons); i++)
		if (g_strcmp0(buttons[i].name, name) == 0)
			return buttons[i].mask;
	return 0;
}

/* parses a binding into @list (NULL: only the check); an empty list binds nothing */
static gboolean
binding_parse(
	const gchar  *spec,
	BindingList  *list,
	GError      **error
){
	g_auto(GStrv) parts = NULL;
	BindingList local;
	guint i;

	memset(&local, 0, sizeof(local));
	if (spec == NULL || spec[0] == '\0' || g_strcmp0(spec, "none") == 0) {
		if (list != NULL)
			*list = local;
		return TRUE;
	}
	parts = g_strsplit(spec, ",", -1);
	for (i = 0; parts[i] != NULL; i++) {
		g_auto(GStrv) pair = NULL;
		g_autofree gchar *entry = g_strstrip(g_strdup(parts[i]));
		guint mask;

		pair = g_strsplit(entry, ":", 2);
		if (pair[0] == NULL || pair[1] == NULL ||
		    (g_strcmp0(pair[0], "main") != 0 && g_strcmp0(pair[0], "off") != 0 && g_strcmp0(pair[0], "any") != 0)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "vr binding \"%s\": \"%s\" is not hand:button (hand main, off or any)", spec, entry);
			return FALSE;
		}
		mask = button_mask(pair[1]);
		if (mask == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "vr binding \"%s\": \"%s\" is not a button (a, b, x, y, menu, grip, trigger, stick)",
			            spec, pair[1]);
			return FALSE;
		}
		if (local.count >= BINDING_MAX) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "vr binding \"%s\": more than %d buttons",
			            spec, BINDING_MAX);
			return FALSE;
		}
		local.entries[local.count].hand = g_strcmp0(pair[0], "main") == 0 ? 0u :
		                                  g_strcmp0(pair[0], "off") == 0 ? 1u : 2u;
		local.entries[local.count].mask = mask;
		local.count++;
	}
	if (list != NULL)
		*list = local;
	return TRUE;
}

gboolean
lf_vr_binding_parse(
	const gchar  *spec,
	GError      **error
){
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	return binding_parse(spec, NULL, error);
}

/* the physical hand an entry names (main/off, swapped by vr.main-hand) */
static LrgVRHand
entry_hand(
	LfVr    *self,
	guint    hand
){
	if (hand == 0)
		return self->main_hand;
	return self->main_hand == LRG_VR_HAND_RIGHT ? LRG_VR_HAND_LEFT : LRG_VR_HAND_RIGHT;
}

/* whether any entry of the action is down in @state */
static gboolean
action_held(
	LfVr         *self,
	LfVrAction    action,
	const guint  *state
){
	const BindingList *list = &self->bindings[action];
	guint i;

	for (i = 0; i < list->count; i++) {
		const Binding *entry = &list->entries[i];
		guint h;

		for (h = 0; h < 2; h++) {
			if (entry->hand != 2 && entry_hand(self, entry->hand) != (LrgVRHand)h)
				continue;
			if ((state[h] & entry->mask) != 0)
				return TRUE;
		}
	}
	return FALSE;
}

/* the press edge of an action: down now, not before */
static gboolean
action_pressed(
	LfVr         *self,
	LfVrAction    action,
	const guint  *now
){
	return action_held(self, action, now) && !action_held(self, action, self->state);
}

const gchar *
lf_vr_get_binding(
	LfVr       *self,
	LfVrAction  action
){
	g_return_val_if_fail(LF_IS_VR(self), NULL);
	g_return_val_if_fail((guint)action < LF_VR_ACTION_COUNT, NULL);

	return self->binding_text[action];
}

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
	LrgVRLocomotionMode locomotion;
	gboolean room_scale;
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
	             "vr-locomotion", &locomotion,
	             "vr-room-scale", &room_scale,
	             NULL);
	self->locomotion = locomotion;
	self->room_scale = room_scale;
	lrg_vr_comfort_settings_set_locomotion_mode(self->settings, locomotion);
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

	/* --- the map: a value that does not parse falls back to the default, loudly --- */
	for (i = 0; i < LF_VR_ACTION_COUNT; i++) {
		g_autofree gchar *text = NULL;
		g_autoptr(GError) error = NULL;

		g_object_get(self->config, binding_defaults[i].option, &text, NULL);
		if (!binding_parse(text, &self->bindings[i], &error)) {
			g_warning("%s: %s; using \"%s\"", binding_defaults[i].option, error->message,
			          binding_defaults[i].fallback);
			(void)binding_parse(binding_defaults[i].fallback, &self->bindings[i], NULL);
			g_free(text);
			text = g_strdup(binding_defaults[i].fallback);
		}
		g_free(self->binding_text[i]);
		self->binding_text[i] = g_steal_pointer(&text);
	}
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
	guint i;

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
	g_clear_object(&self->keyboard);
	g_clear_object(&self->keyboard_panel);
	for (i = 0; i < LF_VR_ACTION_COUNT; i++)
		g_clear_pointer(&self->binding_text[i], g_free);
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
	self->keyboard = lf_vr_keyboard_new();
	self->keyboard_panel = lf_vr_panel_new(LF_VR_KEYBOARD_WIDTH, LF_VR_KEYBOARD_HEIGHT);
	lf_vr_panel_set_drop(self->keyboard_panel, 0.55f);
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

LfVrPanel *
lf_vr_get_keyboard_panel(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), NULL);

	return self->keyboard_panel;
}

LfVrKeyboard *
lf_vr_get_keyboard(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), NULL);

	return self->keyboard;
}

gboolean
lf_vr_is_keyboard_shown(LfVr *self)
{
	g_return_val_if_fail(LF_IS_VR(self), FALSE);

	return self->keyboard_shown;
}

gboolean
lf_vr_get_teleport_arc(
	LfVr   *self,
	gfloat *points,
	guint  *n_points,
	gfloat *target
){
	g_return_val_if_fail(LF_IS_VR(self), FALSE);

	if (points != NULL)
		memcpy(points, self->tp_arc, sizeof(gfloat) * 3 * self->tp_arc_count);
	if (n_points != NULL)
		*n_points = self->tp_arc_count;
	if (target != NULL)
		memcpy(target, self->tp_target, sizeof(self->tp_target));
	return self->tp_valid;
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
	memset(self->state, 0, sizeof(self->state));
	self->tp_armed = FALSE;
	self->tp_aiming = FALSE;
	self->blink = 0.0f;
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
	guint state[2];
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

	/* --- the buttons (the trigger as a button of its own), and their edges against the last frame --- */
	for (h = 0; h < 2; h++) {
		buttons[h] = lrg_vr_service_get_controller_buttons(self->service, (LrgVRHand)h);
		trigger[h] = lrg_vr_service_get_controller_axis(self->service, (LrgVRHand)h,
		                                                LRG_VR_AXIS_TRIGGER) >= LF_VR_TRIGGER_DOWN ||
		             (buttons[h] & LRG_VR_CONTROLLER_BUTTON_TRIGGER) != 0;
		state[h] = (buttons[h] & ~VIRTUAL_TRIGGER) | (trigger[h] ? VIRTUAL_TRIGGER : 0u);
	}
	/* the main trigger draws a bow and clicks the panel: not rebindable */
	frame->trigger_held = trigger[main_hand];
	frame->trigger_pressed = trigger[main_hand] && !(self->state[main_hand] & VIRTUAL_TRIGGER);
	frame->activate = action_pressed(self, LF_VR_ACTION_ACTIVATE, state);
	frame->jump = action_pressed(self, LF_VR_ACTION_JUMP, state);
	frame->recenter = action_pressed(self, LF_VR_ACTION_RECENTER, state);
	frame->ready_weapon = action_pressed(self, LF_VR_ACTION_READY_WEAPON, state);
	frame->menu = action_pressed(self, LF_VR_ACTION_MENU, state);
	frame->cast = action_pressed(self, LF_VR_ACTION_CAST, state);
	frame->run = action_held(self, LF_VR_ACTION_RUN, state);
	for (h = 0; h < 2; h++)
		self->state[h] = state[h];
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

	/* --- gaps (G10): teleport locomotion: the stick pushed forward aims the arc from the off hand, and
	 * letting it go flies there; the stick moves nothing --- */
	frame->teleport_aiming = FALSE;
	frame->teleport = FALSE;
	if (self->locomotion == LRG_VR_LOCOMOTION_TELEPORT) {
		gfloat stick;

		stick = frame->move_forward;
		if (stick > 0.7f)
			self->tp_armed = TRUE;
		if (self->tp_armed && stick > 0.3f) {
			frame->teleport_aiming = TRUE;
			if (frame->offhand_valid) {
				memcpy(frame->teleport_origin, frame->offhand_origin, sizeof(frame->teleport_origin));
				memcpy(frame->teleport_direction, frame->offhand_direction,
				       sizeof(frame->teleport_direction));
			} else {
				/* an untracked hand: from the eyes along the look */
				memcpy(frame->teleport_origin, frame->head, sizeof(frame->teleport_origin));
				memcpy(frame->teleport_direction, forward, sizeof(frame->teleport_direction));
			}
		} else if (self->tp_armed) {
			self->tp_armed = FALSE;
			frame->teleport = TRUE;
		}
		frame->move_forward = 0.0f;
		frame->move_right = 0.0f;
		frame->run = FALSE;
	} else {
		self->tp_armed = FALSE;
	}

	/* --- gaps (G10): room-scale: the head's step away from the body is the body's to walk --- */
	if (self->room_scale && frame->head_tracked && self->locomotion != LRG_VR_LOCOMOTION_TELEPORT) {
		gfloat dx;
		gfloat dz;
		gfloat length;

		dx = frame->head[0] - anchor[0];
		dz = frame->head[2] - anchor[2];
		length = sqrtf(dx * dx + dz * dz);
		/* a few centimetres of sway is no step; a leap of the tracking (recalibration) is no walking */
		if (length > 0.03f && length < LF_VR_ROOM_WALK_MAX) {
			frame->room_walk[0] = dx;
			frame->room_walk[2] = dz;
		}
	}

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
	/* the blink of a teleport shuts the view at once */
	if (self->blink > 0.0f) {
		self->blink = MAX(self->blink - delta, 0.0f);
		frame->vignette = 1.0f;
	}
}

/* the throw of the teleport arc: speed (m/s) and gravity, sampled this often (s) */
#define ARC_SPEED   (9.0f)
#define ARC_GRAVITY (9.8f)
#define ARC_STEP    (0.05f)

/*
 * trace_arc:
 * Gaps (G10).  The off hand throws a ball along its ray: a parabola sampled
 * every ARC_STEP seconds, each chord cast against the collision world.  The
 * arc ends at the first hit; it lands (tp_valid) when that is floor (an
 * upward normal) within LF_VR_TELEPORT_RANGE of the hand; a ray that never
 * meets the world ends after LF_VR_ARC_POINTS samples, not valid.
 */
static void
trace_arc(
	LfVr             *self,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction
){
	gfloat position[3];
	gfloat velocity[3];
	guint n;

	self->tp_valid = FALSE;
	self->tp_arc_count = 0;
	memcpy(position, origin, sizeof(position));
	velocity[0] = direction[0] * ARC_SPEED;
	velocity[1] = direction[1] * ARC_SPEED;
	velocity[2] = direction[2] * ARC_SPEED;
	memcpy(&self->tp_arc[0], position, sizeof(position));
	n = 1;
	while (n < LF_VR_ARC_POINTS) {
		gfloat next[3];
		gfloat chord[3];
		gfloat length;
		LfCollisionHit hit;
		gint k;

		next[0] = position[0] + velocity[0] * ARC_STEP;
		next[1] = position[1] + velocity[1] * ARC_STEP - 0.5f * ARC_GRAVITY * ARC_STEP * ARC_STEP;
		next[2] = position[2] + velocity[2] * ARC_STEP;
		velocity[1] -= ARC_GRAVITY * ARC_STEP;
		for (k = 0; k < 3; k++)
			chord[k] = next[k] - position[k];
		length = sqrtf(chord[0] * chord[0] + chord[1] * chord[1] + chord[2] * chord[2]);
		if (length < 1e-5f)
			break;
		for (k = 0; k < 3; k++)
			chord[k] /= length;
		if (collision != NULL && lf_collision_world_raycast_solid(collision, position, chord, length, &hit)) {
			gfloat dx;
			gfloat dz;

			memcpy(&self->tp_arc[n * 3], hit.position, sizeof(hit.position));
			n++;
			dx = hit.position[0] - origin[0];
			dz = hit.position[2] - origin[2];
			if (hit.normal[1] >= 0.7f && sqrtf(dx * dx + dz * dz) <= LF_VR_TELEPORT_RANGE) {
				memcpy(self->tp_target, hit.position, sizeof(self->tp_target));
				self->tp_valid = TRUE;
			}
			break;
		}
		/* a walkable floor just under the sample is a landing even where the ray finds no triangle to hit
		 * (a floor the capsule stands on is walkable ground to the mover's probe) */
		if (collision != NULL && velocity[1] < 0.0f) {
			gfloat ground;
			gfloat dx;
			gfloat dz;

			if (lf_collision_world_probe_ground(collision, next, 0.35f, &ground) && ground <= position[1] + 0.05f) {
				next[1] = ground;
				memcpy(&self->tp_arc[n * 3], next, sizeof(next));
				n++;
				dx = next[0] - origin[0];
				dz = next[2] - origin[2];
				if (sqrtf(dx * dx + dz * dz) <= LF_VR_TELEPORT_RANGE) {
					memcpy(self->tp_target, next, sizeof(self->tp_target));
					self->tp_valid = TRUE;
				}
				break;
			}
		}
		memcpy(&self->tp_arc[n * 3], next, sizeof(next));
		n++;
		memcpy(position, next, sizeof(position));
	}
	self->tp_arc_count = n;
}

/* room-scale: the body walks the head's step, stopped by the walls; what it walked leaves the head's offset */
static void
walk_body(
	LfVr            *self,
	LfSession       *session,
	const LfVrFrame *frame
){
	LfPlayerMotor *motor;
	LfCollisionWorld *collision;
	LfCollisionMove move;
	gfloat feet[3];
	gfloat motion[3];
	gfloat dx;
	gfloat dz;

	motor = lf_session_get_player_motor(session);
	collision = motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
	if (collision == NULL)
		return;
	lf_player_motor_get_position(motor, feet);
	motion[0] = frame->room_walk[0];
	motion[1] = 0.0f;
	motion[2] = frame->room_walk[2];
	if (!lf_collision_world_move_capsule(collision, feet, LF_PLAYER_MOTOR_RADIUS,
	                                     lf_player_motor_get_height(motor), motion,
	                                     LF_PLAYER_MOTOR_STEP_HEIGHT, LF_PLAYER_MOTOR_MAX_SLOPE, &move))
		return;
	dx = move.position[0] - feet[0];
	dz = move.position[2] - feet[2];
	if (fabsf(dx) < 1e-5f && fabsf(dz) < 1e-5f)
		return;
	lf_player_motor_set_position(motor, move.position);
	lf_vr_rig_absorb(self->rig, dx, dz);
}

/* the teleport: arc while aiming, the jump on release (to where the last arc landed) */
static void
teleport(
	LfVr            *self,
	LfSession       *session,
	const LfVrFrame *frame
){
	LfPlayerMotor *motor;
	LfCollisionWorld *collision;

	motor = lf_session_get_player_motor(session);
	collision = motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
	if (frame->teleport_aiming) {
		trace_arc(self, collision, frame->teleport_origin, frame->teleport_direction);
		self->tp_aiming = TRUE;
		return;
	}
	if (frame->teleport && self->tp_aiming && self->tp_valid && motor != NULL) {
		lf_player_motor_set_position(motor, self->tp_target);
		self->blink = LF_VR_TELEPORT_BLINK;
		lrg_vr_service_trigger_haptic(self->service, entry_hand(self, 1), 0.05f, 0.5f);
	}
	self->tp_aiming = FALSE;
	self->tp_valid = FALSE;
	self->tp_arc_count = 0;
}

/* the virtual keyboard: a frame of the UI has keyboard focus, so it stands under the panel and the main hand types on it */
static gboolean
apply_keyboard(
	LfVr            *self,
	LfUiManager     *ui,
	const LfVrFrame *frame
){
	gfloat x;
	gfloat y;
	gboolean wanted;
	gboolean on_key;

	wanted = ui != NULL && lf_ui_manager_get_focus(ui) != NULL;
	self->keyboard_shown = wanted;
	if (!wanted) {
		self->key_down = FALSE;
		return FALSE;
	}
	/* under the window panel, a little nearer, a little lower */
	if (frame->head_tracked && lf_vr_panel_is_placed(self->panel)) {
		lf_vr_panel_place(self->keyboard_panel, frame->head, lf_vr_panel_get_yaw(self->panel),
		                  self->ui_distance * 0.85f, self->ui_width * 0.7f);
	}
	on_key = frame->aim_valid &&
	         lf_vr_panel_hit(self->keyboard_panel, frame->aim_origin, frame->aim_direction, &x, &y, NULL);
	if (!on_key) {
		self->key_down = FALSE;
		return FALSE;
	}
	/* one key a pull of the trigger */
	if (frame->trigger_held && !self->key_down) {
		gint index;

		self->key_down = TRUE;
		index = lf_vr_keyboard_key_at(self->keyboard, x, y);
		if (index >= 0) {
			const gchar *name;

			name = lf_vr_keyboard_press(self->keyboard, (guint)index);
			if (name != NULL)
				lf_ui_manager_key(ui, name, TRUE);
			lrg_vr_service_trigger_haptic(self->service, self->main_hand, 0.02f, 0.4f);
		}
	} else if (!frame->trigger_held) {
		self->key_down = FALSE;
	}
	return TRUE;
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
	gboolean on_keyboard;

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

	/* the keyboard under the panel takes the main hand's trigger when the ray is on it */
	on_keyboard = apply_keyboard(self, ui, frame);

	consumed = FALSE;
	if (window) {
		consumed = lf_vr_panel_pointer(self->panel, ui,
		                               frame->aim_valid ? frame->aim_origin : NULL,
		                               frame->aim_valid ? frame->aim_direction : NULL,
		                               frame->trigger_held && !on_keyboard);
		if (consumed)
			lrg_vr_service_trigger_haptic(self->service, self->main_hand, 0.02f, 0.3f);
		return consumed;
	}
	/* no window: a release still reaches the UI, then the frame plays */
	(void)lf_vr_panel_pointer(self->panel, NULL, NULL, NULL, FALSE);
	if (session != NULL) {
		/* gaps (G10): the body walks with the head; the teleport arc flies */
		if (frame->room_walk[0] != 0.0f || frame->room_walk[2] != 0.0f)
			walk_body(self, session, frame);
		if (self->locomotion == LRG_VR_LOCOMOTION_TELEPORT)
			teleport(self, session, frame);
		apply_play(self, session, frame);
	}
	return consumed;
}
