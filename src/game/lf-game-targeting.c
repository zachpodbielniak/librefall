/*
 * lf-game-targeting.c - tab targeting in the game window: the keys, the
 * left click that selects, Escape, the rings under the target and the
 * focus
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tab-targeting unit (docs/combat/targeting.org).  Everything acts
 * only with combat.tab-targeting on and the pointer locked to the
 * crosshair (play, no window open); the decisions are #LfTargeting's.
 *
 * The left click: a press over a unit that is not the target selects it
 * and the attack is held off until the button comes up (so neither a
 * swing nor a ready spell goes off); a press over nothing or over the
 * target swings as classic Daggerfall does.  With
 * combat.tab-targeting-click-swings every press swings (the mouse-look
 * mode).  The right click (auto-attack) selects what is under the
 * crosshair and starts auto-attack on a hostile unit, or turns
 * auto-attack on and off for the target.
 */

#include "lf-game-private.h"
#include "physics/lf-physics-private.h"

#include <libregnum.h>
#include <math.h>

#define TARGETING_GAME_KEY "lf-game-targeting"

/* the ring's segments are graylib's own; three rings make it thick */
#define RING_LIFT    (0.04f)
#define MARKER_LIFT  (0.45f)

/* how far below a unit's middle the ring looks for the ground */
#define GROUND_PROBE (40.0f)

typedef struct {
	gboolean held_off;   /* the attack press selected: no swing until release */
} GameTargeting;

static GameTargeting *
game_targeting(LfGame *game)
{
	GameTargeting *state;

	state = (GameTargeting *)g_object_get_data(G_OBJECT(game), TARGETING_GAME_KEY);
	if (state == NULL) {
		state = g_new0(GameTargeting, 1);
		g_object_set_data_full(G_OBJECT(game), TARGETING_GAME_KEY, state, g_free);
	}
	return state;
}

/* the session's targeting when the option is on, else NULL */
static LfTargeting *
active_targeting(LfGame *game)
{
	LfTargeting *targeting;

	if (game->session == NULL)
		return NULL;
	targeting = lf_targeting_get_for_session(game->session);
	if (targeting == NULL || !lf_targeting_is_enabled(targeting))
		return NULL;
	return targeting;
}

static gboolean
config_flag(
	LfGame      *game,
	const gchar *name
){
	gboolean value;

	value = FALSE;
	g_object_get(game->config, name, &value, NULL);
	return value;
}

gboolean
lf_game_targeting_attack(LfGame *game)
{
	GameTargeting *state;
	LfTargeting *targeting;

	state = game_targeting(game);
	targeting = active_targeting(game);
	if (targeting == NULL || !game->captured || game->paused) {
		state->held_off = FALSE;
		return FALSE;
	}
	/* --- a press that selected stays off until the button is up --- */
	if (state->held_off) {
		if (!lf_input_is_down(game->input, "attack"))
			state->held_off = FALSE;
		return state->held_off;
	}
	if (!lf_input_was_pressed(game->input, "attack") || config_flag(game, "combat-tab-targeting-click-swings"))
		return FALSE;
	if (!lf_targeting_click(targeting, NULL, NULL))
		return FALSE;
	state->held_off = TRUE;
	return TRUE;
}

gboolean
lf_game_targeting_pointer_click(LfGame *game)
{
	LfTargeting *targeting;
	gdouble fov;
	gfloat eye[3];
	gfloat target[3];
	gfloat dir[3];
	gint width;
	gint height;

	targeting = active_targeting(game);
	if (targeting == NULL || game->captured || game->window == NULL ||
	    config_flag(game, "combat-tab-targeting-click-swings"))
		return FALSE;
	/* the ray from the camera through the pointer */
	width = height = 0;
	lrg_game_template_get_window_size(LRG_GAME_TEMPLATE(game->window), &width, &height);
	g_object_get(game->config, "video-fov", &fov, NULL);
	lf_camera_rig_get_eye(game->rig, eye);
	lf_camera_rig_get_target(game->rig, target);
	if (!lf_targeting_screen_ray(eye, target, (gfloat)fov, width, height, (gfloat)grl_input_get_mouse_x(),
	                             (gfloat)grl_input_get_mouse_y(), dir))
		return FALSE;
	return lf_targeting_click(targeting, eye, dir);
}

gboolean
lf_game_targeting_escape(LfGame *game)
{
	LfTargeting *targeting;

	targeting = active_targeting(game);
	if (targeting == NULL || !game->captured)
		return FALSE;
	return lf_targeting_clear_target(targeting);
}

/* the right click: select and attack, or attack on / off */
static void
auto_attack_key(
	LfGame      *game,
	LfTargeting *targeting
){
	g_autoptr(LfTargetUnit) under = NULL;
	g_autoptr(LfTargetUnit) target = NULL;
	g_autoptr(GError) error = NULL;
	gfloat eye[3];
	gfloat dir[3];

	if (lf_session_get_player_ray(game->session, eye, dir))
		under = lf_targeting_pick(targeting, eye, dir);
	target = lf_targeting_get_target_unit(targeting);
	/* --- another unit under the crosshair: it becomes the target --- */
	if (under != NULL && (target == NULL || target->kind != under->kind || target->id != under->id)) {
		lf_targeting_set_target(targeting, under->kind, under->id);
		if (under->reaction == LF_TARGET_REACTION_HOSTILE &&
		    !lf_targeting_start_attack(targeting, &error))
			lf_session_post_message(game->session, error->message);
		return;
	}
	/* --- the target: auto-attack on or off --- */
	if (lf_targeting_is_attacking(targeting)) {
		lf_targeting_stop_attack(targeting, "stopped");
		return;
	}
	if (!lf_targeting_start_attack(targeting, &error))
		lf_session_post_message(game->session, error->message);
}

void
lf_game_input_targeting(
	LfGame   *game,
	gboolean  ui_consumed
){
	LfTargeting *targeting;
	gboolean backwards;
	gboolean friendly;

	targeting = active_targeting(game);
	if (targeting == NULL || ui_consumed || !game->captured)
		return;

	/* --- Tab: Shift backwards, Control the friends --- */
	if (lf_input_was_pressed(game->input, "target-next")) {
		backwards = lf_input_is_down(game->input, "run");
		friendly = lf_input_is_down(game->input, "sneak");
		if (!lf_targeting_cycle(targeting, friendly ? LF_TARGET_FILTER_FRIENDLY : LF_TARGET_FILTER_HOSTILE,
		                        backwards))
			lf_session_post_message(game->session, friendly ? LF_TR("There is no friend to target.")
			                                                : LF_TR("There is no enemy in sight."));
	}
	if (lf_input_was_pressed(game->input, "target-previous"))
		lf_targeting_cycle(targeting, LF_TARGET_FILTER_HOSTILE, TRUE);
	if (lf_input_was_pressed(game->input, "target-friend"))
		lf_targeting_cycle(targeting, LF_TARGET_FILTER_FRIENDLY, FALSE);
	if (lf_input_was_pressed(game->input, "target-last"))
		lf_targeting_target_last(targeting);
	if (lf_input_was_pressed(game->input, "clear-target"))
		lf_targeting_clear_target(targeting);

	/* --- the focus: the target, or (pressed on the focus) none --- */
	if (lf_input_was_pressed(game->input, "focus-target")) {
		LfTargetKind kind;
		LfTargetKind focus_kind;
		guint64 id;
		guint64 focus_id;

		if (lf_targeting_get_target(targeting, &kind, &id) &&
		    !(lf_targeting_get_focus(targeting, &focus_kind, &focus_id) && focus_kind == kind && focus_id == id))
			lf_targeting_focus_target(targeting);
		else
			lf_targeting_clear_focus(targeting);
	}
	if (lf_input_was_pressed(game->input, "target-focus"))
		lf_targeting_target_focus(targeting);

	if (lf_input_was_pressed(game->input, "auto-attack"))
		auto_attack_key(game, targeting);
}

/* --- the rings --- */

/*
 * ground_under:
 * The floor under a unit: a ray straight down from its middle into the
 * session's collision world (a flier's feet are in the air), else its
 * feet.
 */
static gfloat
ground_under(
	LfGame             *game,
	const LfTargetUnit *unit
){
	LfPlayerMotor *motor;
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gfloat from[3];
	gfloat down[3] = { 0.0f, -1.0f, 0.0f };

	motor = game->session != NULL ? lf_session_get_player_motor(game->session) : NULL;
	collision = motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
	if (collision == NULL)
		return unit->position[1];
	lf_target_unit_get_centre(unit, from);
	if (!lf_collision_world_raycast_solid(collision, from, down, GROUND_PROBE, &hit))
		return unit->position[1];
	/* never above the feet: a unit standing on a ledge keeps its own */
	return MIN(from[1] - hit.distance, unit->position[1]);
}

static void
ring(
	LfGame             *game,
	const LfTargetUnit *unit,
	const GrlColor     *color,
	gfloat              scale
){
	GrlVector3 centre;
	GrlVector3 axis;
	gint k;

	axis.x = 1.0f;
	axis.y = 0.0f;
	axis.z = 0.0f;
	centre.x = unit->position[0];
	centre.y = ground_under(game, unit) + RING_LIFT;
	centre.z = unit->position[2];
	for (k = 0; k < 3; k++)
		grl_draw_circle_3d(&centre, (unit->radius + 0.25f) * scale + 0.03f * (gfloat)k, &axis, 90.0f, color);
}

/* online: a marker over the target's head (its body's top, so it rides a
 * flier up and down), seen across the room */
static void
marker(
	const LfTargetUnit *unit,
	const GrlColor     *color
){
	GrlVector3 top;
	GrlVector3 tip;

	top.x = unit->position[0];
	top.y = unit->position[1] + unit->height + MARKER_LIFT;
	top.z = unit->position[2];
	grl_draw_sphere(&top, 0.09f, color);
	tip = top;
	tip.y -= 0.25f;
	grl_draw_line_3d(&top, &tip, color);
}

void
lf_game_draw_world_targeting(
	LfGame       *game,
	const gfloat *eye
){
	g_autoptr(LfTargetUnit) target = NULL;
	g_autoptr(LfTargetUnit) focus = NULL;
	LfTargeting *targeting;
	GrlColor hostile = { 230, 50, 40, 230 };
	GrlColor neutral = { 235, 210, 70, 230 };
	GrlColor friendly = { 80, 210, 90, 230 };
	GrlColor focus_colour = { 150, 120, 255, 200 };
	const GrlColor *colour;

	(void)eye;
	targeting = active_targeting(game);
	if (targeting == NULL)
		return;
	target = lf_targeting_get_target_unit(targeting);
	focus = lf_targeting_get_focus_unit(targeting);
	if (focus != NULL && !focus->dead &&
	    !(target != NULL && target->kind == focus->kind && target->id == focus->id))
		ring(game, focus, &focus_colour, 0.85f);
	if (target == NULL || (target->kind == LF_TARGET_KIND_ENTITY && target->id == LF_ENTITY_PLAYER_LOAD_ID))
		return;
	switch (target->reaction) {
	case LF_TARGET_REACTION_HOSTILE:  colour = &hostile; break;
	case LF_TARGET_REACTION_FRIENDLY: colour = &friendly; break;
	case LF_TARGET_REACTION_NEUTRAL:
	default:                          colour = &neutral; break;
	}
	ring(game, target, colour, 1.0f);
	/* a realm's unit carries the marker the others see too */
	if (target->realm_id != 0 || target->kind == LF_TARGET_KIND_PEER)
		marker(target, colour);
}
