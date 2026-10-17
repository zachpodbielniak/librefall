/*
 * lf-game-m8.c - the M8 units' presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U8.2 (quest log and guidance): the waypoint's beacon of light in the
 * 3D pass (libregnum's LrgBeacon over the position #LfQuestGuidance
 * resolves: the next door, the exit, the person, a corner of the path),
 * with ui.quest-beacon at the town and exact tiers, and the view the
 * HUD places the beacon's label for.
 */

#include "lf-game-private.h"

#include <libregnum.h>

/* the beacon's colour: the gold of the quest marks */
#define BEACON_R (250)
#define BEACON_G (205)
#define BEACON_B (50)

void
lf_game_draw_world_m8(
	LfGame       *game,
	const gfloat *eye
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	LfQuestGuidance *guidance;
	LrgBeaconShape shape;
	gboolean beacon;
	gdouble fov;
	gfloat target[3];

	if (game->session == NULL)
		return;

	/* the view for the HUD's label (one frame late, which is invisible) */
	if (game->ui != NULL) {
		g_object_get(game->config, "video-fov", &fov, NULL);
		lf_camera_rig_get_target(game->rig, target);
		lf_ui_guidance_set_view(game->ui, eye, target, (gfloat)fov);
	}

	guidance = lf_quest_guidance_get_for_session(game->session);
	beacon = FALSE;
	g_object_get(game->config, "ui-quest-beacon", &beacon, NULL);
	if (guidance == NULL || !beacon ||
	    lf_quest_guidance_get_tier(guidance) == LF_QUEST_GUIDANCE_TIER_JOURNAL ||
	    (game->ui != NULL && lf_ui_windows_any_open(game->ui)))
		return;
	w = lf_quest_guidance_get_waypoint(guidance, 0);
	if (w == NULL || !w->has_position || w->step == LF_QUEST_WAYPOINT_STEP_AREA ||
	    w->step == LF_QUEST_WAYPOINT_STEP_HERE || w->step == LF_QUEST_WAYPOINT_STEP_NONE)
		return;
	if (lrg_beacon_compute(NULL, eye, w->position, lf_session_get_time(game->session), &shape))
		lrg_beacon_draw(&shape, BEACON_R, BEACON_G, BEACON_B);
}
