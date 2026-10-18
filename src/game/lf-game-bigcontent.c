/*
 * lf-game-bigcontent.c - the big content in the game window: the sea
 * serpent drawn, its line on the HUD, the harpoon key
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/sea-serpent.org).  Procedural, no art
 * of anyone's: the serpent is a chain of spheres rising from the water
 * in an arc and swaying, its head larger with two pale eyes, green until
 * it is hurt, then amber, then red.  The unbound action "harpoon" goes
 * to lf_big_content_harpoon_action(): the harpoon of the realm while the
 * player plays on one, else the offline fight's.
 */

#include "lf-game-private.h"
#include "sea/lf-sea-private.h"

#include <libregnum.h>
#include <math.h>

/* spheres of the body, and its length between two of them in metres */
#define SEGMENTS (12)
#define SPACING (2.4f)

void
lf_game_draw_world_bigcontent(
	LfGame       *game,
	const gfloat *eye
){
	GrlColor colour;
	GrlColor pale = { 235, 235, 200, 255 };
	LfBigContent *content;
	LfSerpentFight *serpent;
	LfSea *sea;
	gdouble world_x;
	gdouble world_z;
	gdouble time;
	gfloat base[3];
	gfloat level;
	guint i;

	(void)eye;
	if (game->session == NULL)
		return;
	content = lf_big_content_get_for_session(game->session);
	serpent = content != NULL ? lf_big_content_get_serpent(content) : NULL;
	sea = lf_sea_get_for_session(game->session);
	if (serpent == NULL || sea == NULL || lf_serpent_fight_is_over(serpent))
		return;
	lf_serpent_fight_get_position(serpent, &world_x, &world_z);
	if (!lf_sea_world_to_engine(sea, world_x, world_z, 0.0f, base) || !lf_sea_get_sea_level(sea, &level))
		return;

	/* the colour of its health: green, amber, red */
	switch (lf_serpent_fight_get_phase(serpent)) {
	case LF_SERPENT_PHASE_ENRAGED:
		colour.r = 200; colour.g = 40; colour.b = 30; colour.a = 255;
		break;
	case LF_SERPENT_PHASE_THRASHING:
		colour.r = 210; colour.g = 150; colour.b = 40; colour.a = 255;
		break;
	case LF_SERPENT_PHASE_RISING:
	case LF_SERPENT_PHASE_SURFACED:
	case LF_SERPENT_PHASE_SLAIN:
	case LF_SERPENT_PHASE_GONE:
	default:
		colour.r = 50; colour.g = 140; colour.b = 90; colour.a = 255;
		break;
	}
	time = lf_session_get_time(game->session);

	/* the body: an arch out of the water, swaying along its length */
	for (i = 0; i < SEGMENTS; i++) {
		GrlVector3 centre;
		gfloat t;
		gfloat radius;
		gfloat arch;

		t = (gfloat)i / (gfloat)(SEGMENTS - 1);
		/* it rises over the first seconds: the arch grows with the fight's phase */
		arch = lf_serpent_fight_get_phase(serpent) == LF_SERPENT_PHASE_RISING ? 0.35f : 1.0f;
		radius = (i == 0 ? 1.7f : 1.5f - 0.7f * t);
		centre.x = base[0] + (gfloat)i * SPACING + 1.0f * (gfloat)sin(time * 1.5 + (gdouble)i * 0.6);
		centre.y = level + (gfloat)sin(t * (gfloat)G_PI) * 7.0f * arch;
		centre.z = base[2] + 1.2f * (gfloat)cos(time * 1.1 + (gdouble)i * 0.5);
		grl_draw_sphere(&centre, radius, &colour);
		/* two pale eyes on the head */
		if (i == 0) {
			GrlVector3 eye_left = centre;
			GrlVector3 eye_right = centre;

			eye_left.x -= 1.2f;
			eye_left.y += 0.6f;
			eye_left.z -= 0.9f;
			eye_right.x -= 1.2f;
			eye_right.y += 0.6f;
			eye_right.z += 0.9f;
			grl_draw_sphere(&eye_left, 0.28f, &pale);
			grl_draw_sphere(&eye_right, 0.28f, &pale);
		}
	}
}

void
lf_game_draw_ui_bigcontent(
	LfGame *game,
	gint    width,
	gint    height
){
	g_autofree gchar *line = NULL;
	GrlColor ink = { 240, 220, 200, 255 };
	GrlColor shadow = { 0, 0, 0, 200 };
	LfBigContent *content;
	LfSerpentFight *serpent;
	gint x;

	(void)height;
	if (game->session == NULL)
		return;
	content = lf_big_content_get_for_session(game->session);
	serpent = content != NULL ? lf_big_content_get_serpent(content) : NULL;
	if (serpent == NULL || lf_serpent_fight_is_over(serpent))
		return;
	line = g_strdup_printf("%s  %u / %u", lf_serpent_fight_get_name(serpent), lf_serpent_fight_get_health(serpent),
	                       lf_serpent_fight_get_max_health(serpent));
	x = MAX(10, (width - grl_measure_text(line, 14)) / 2);
	grl_draw_text(line, x + 1, 43, 14, &shadow);
	grl_draw_text(line, x, 42, 14, &ink);
}

void
lf_game_input_bigcontent(
	LfGame   *game,
	gboolean  ui_consumed
){
	LfBigContent *content;

	if (game->ui == NULL || game->session == NULL || ui_consumed || lf_ui_windows_any_open(game->ui))
		return;
	content = lf_big_content_get_for_session(game->session);
	if (content != NULL && lf_input_was_pressed(game->input, "harpoon"))
		(void)lf_big_content_harpoon_action(content);
}
