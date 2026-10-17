/*
 * lf-game-m11.c - the M11 units' presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U11.1 (gear tiers, docs/items/tiers.org): a beam of light in the best
 * tier's colour over every pile and body of the space that holds an
 * uncommon or better piece (loot.tiers and loot.beams), drawn with
 * libregnum's LrgBeacon in a tall thin style; the loot-codex key.
 */

#include "lf-game-private.h"

#include <libregnum.h>

/* the beam: thin, a few metres tall, seen from up close */
static void
beam_style(LrgBeaconStyle *style)
{
	lrg_beacon_style_init(style);
	style->min_radius = 0.06f;
	style->radius_per_unit = 0.002f;
	style->max_radius = 0.35f;
	style->height = 6.0f;
	style->fade_near = 0.0f;
	style->fade_far = 0.5f;
	style->alpha = 0.45f;
	style->marker_size = 0.0f;
	style->bob_amplitude = 0.0f;
	style->bob_period = 0.0f;
}

/* the best tier among a container's items (none below uncommon) */
static LfItemTier
best_tier(LfContainer *container)
{
	LfItemCollection *items;
	LfItemTier best;
	guint i;

	best = LF_ITEM_TIER_NONE;
	items = lf_container_get_items(container);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItemTier tier;

		tier = lf_item_get_tier(lf_item_collection_get_item(items, i));
		if (tier > best)
			best = tier;
	}
	return best >= LF_ITEM_TIER_UNCOMMON ? best : LF_ITEM_TIER_NONE;
}

void
lf_game_draw_world_m11(
	LfGame       *game,
	const gfloat *eye
){
	LrgBeaconStyle style;
	LfLootSystem *loot;
	gboolean tiers;
	gboolean beams;
	guint i;

	if (game->session == NULL || game->config == NULL)
		return;
	tiers = FALSE;
	beams = FALSE;
	g_object_get(game->config, "loot-tiers", &tiers, "loot-beams", &beams, NULL);
	loot = lf_session_get_loot(game->session);
	if (!tiers || !beams || loot == NULL)
		return;
	beam_style(&style);
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		LrgBeaconShape shape;
		LfItemTier tier;
		LfContainerKind kind;
		gfloat foot[3];
		gfloat r;
		gfloat g;
		gfloat b;

		container = lf_loot_system_get_container(loot, i);
		kind = lf_container_get_kind(container);
		if (kind == LF_CONTAINER_KIND_SHOP_SHELVES || kind == LF_CONTAINER_KIND_HOUSE_CONTAINER)
			continue;
		tier = best_tier(container);
		if (tier == LF_ITEM_TIER_NONE)
			continue;
		lf_container_get_position(container, foot);
		lf_item_tier_get_color(tier, &r, &g, &b);
		if (lrg_beacon_compute(&style, eye, foot, lf_session_get_time(game->session), &shape))
			lrg_beacon_draw(&shape, (guint8)(r * 255.0f), (guint8)(g * 255.0f), (guint8)(b * 255.0f));
	}
}

void
lf_game_input_m11(
	LfGame   *game,
	gboolean  ui_consumed
){
	if (game->ui == NULL || game->session == NULL || ui_consumed)
		return;
	/* the codex key also closes the codex */
	if (lf_input_was_pressed(game->input, "loot-codex") &&
	    (!lf_ui_windows_any_open(game->ui) || lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_LOOT_CODEX)))
		lf_ui_windows_handle_action(game->ui, "loot-codex");
	/* M13 (U13.3): the hunt board key also closes the board */
	if (lf_input_was_pressed(game->input, "hunt-board") &&
	    (!lf_ui_windows_any_open(game->ui) || lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_HUNT_BOARD)))
		lf_ui_windows_handle_action(game->ui, "hunt-board");
}
