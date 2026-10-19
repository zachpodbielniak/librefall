/*
 * lf-game-lighting.c - M14 (U14.1) in the game window: the shadow passes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Before the 3D camera begins (lf_game_window_pre_draw()), the session's
 * lighting plans this frame's shadow passes for the view the 3D pass is
 * about to use (the rig's eye and target, or the travel view's lifted
 * camera) and each pass draws the shadow casters: outside the overworld's
 * terrain and pixel scenes, inside the shown scene's models (gaps G8:
 * with video.billboard-shadows the scenes' flats and trees and the entity
 * layers' billboards too; the sky does not cast).  The lighting then samples the
 * atlases in its begin_draw.  See docs/world/shadows.org.
 */

#include "lf-game-private.h"
#include "util/lf-perf-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

void
lf_game_draw_shadows(
	LfGame *game,
	gint    width,
	gint    height
){
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	LfLighting *lighting;
	LfWorld *world;
	gfloat eye[3];
	gfloat target[3];
	gfloat forward[3];
	gdouble fov;
	guint passes;
	guint pass;
	guint k;

	if (game->session == NULL || !game->world_ready || game->loading ||
	    lf_game_front_end_active(game) || width <= 0 || height <= 0)
		return;
	lighting = lf_session_get_lighting(game->session);
	world = lf_session_get_world(game->session);
	if (lighting == NULL || world == NULL)
		return;

	/* the view lf_world_state_draw() will draw from */
	lf_camera_rig_get_eye(game->rig, eye);
	lf_camera_rig_get_target(game->rig, target);
	(void)lf_game_travel_camera(game, eye, target);
	for (k = 0; k < 3; k++)
		forward[k] = target[k] - eye[k];
	g_object_get(game->config, "video-fov", &fov, NULL);

	lf_perf_begin(LF_PERF_SHADOWS);
	passes = lf_lighting_prepare_shadows(lighting, eye, forward, up, (gfloat)fov,
	                                     (gfloat)width / (gfloat)height);
	for (pass = 0; pass < passes; pass++) {
		/* a still light or camera keeps last frame's pass */
		if (lf_lighting_shadow_pass_is_current(lighting, pass))
			continue;
		if (!lf_lighting_begin_shadow_pass(lighting, pass))
			break;
		if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
			if (lf_world_get_overworld(world) != NULL)
				lf_overworld_draw(lf_world_get_overworld(world), eye);
		} else if (game->shown != NULL) {
			lf_scene_draw(game->shown, eye);
		}
		/* gaps G8: the foes, people and loot of the last frame */
		lf_lighting_draw_actor_shadows(eye);
		lf_lighting_end_shadow_pass(lighting);
	}
	lf_perf_end(LF_PERF_SHADOWS);
}
