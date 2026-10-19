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
 *
 * U11.5 (combat feel, docs/combat/feel.org): the impact sprays in the 3D
 * pass, the readied hands' gate, the quick-heal and fletch-arrows keys.
 */

#include "lf-game-private.h"

#include <libregnum.h>

/* the beam: thin, a few metres tall, seen from up close; @width (the
 * option loot.beam-width, 1 the thin classic look of M11) fattens it and
 * lifts its top by half as much */
static void
beam_style(
	LrgBeaconStyle *style,
	gfloat          width
){
	lrg_beacon_style_init(style);
	style->min_radius = 0.06f * width;
	style->radius_per_unit = 0.002f * width;
	style->max_radius = 0.35f * width;
	style->height = 6.0f * (1.0f + (width - 1.0f) * 0.5f);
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
	gdouble width;
	guint i;

	if (game->session == NULL || game->config == NULL)
		return;
	/* U11.5: the sprays of blood, dust and sparks */
	if (lf_combat_feel_get_for_session(game->session) != NULL)
		lf_combat_feel_draw(lf_combat_feel_get_for_session(game->session), eye);
	/* M21 (U21.6): the spirit healer, the resurrection stones, the corpse */
	if (lf_spirit_get_for_session(game->session) != NULL && lf_session_get_assets(game->session) != NULL)
		lf_spirit_draw(lf_spirit_get_for_session(game->session), lf_session_get_assets(game->session), eye);
	tiers = FALSE;
	beams = FALSE;
	width = 1.0;
	g_object_get(game->config, "loot-tiers", &tiers, "loot-beams", &beams, "loot-beam-width", &width, NULL);
	loot = lf_session_get_loot(game->session);
	if (!tiers || !beams || loot == NULL)
		return;
	beam_style(&style, (gfloat)width);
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
	LfCombatFeel *feel;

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

	/* M21 (U21.6): the spirit key (unbound by default) resurrects a ghost
	 * where it may; the refusal goes to the message line */
	if (lf_input_was_pressed(game->input, "spirit") && lf_spirit_get_for_session(game->session) != NULL &&
	    lf_spirit_session_is_ghost(game->session) && !game->paused) {
		g_autoptr(GError) spirit_error = NULL;

		if (!lf_spirit_resurrect(lf_spirit_get_for_session(game->session), &spirit_error))
			lf_session_post_message(game->session, spirit_error->message);
	}

	/* U11.5: the healing supply and fletching keys, in play only; the
	 * refusals (cooldown, nothing to use, option off) go to the message
	 * line */
	feel = lf_combat_feel_get_for_session(game->session);
	if (feel == NULL || lf_ui_windows_any_open(game->ui) || game->paused)
		return;
	if (lf_input_was_pressed(game->input, "quick-heal")) {
		g_autoptr(GError) error = NULL;
		gboolean on;

		on = FALSE;
		g_object_get(game->config, "supply-quick-heal", &on, NULL);
		if (on && lf_combat_feel_quick_heal(feel, &error) == NULL)
			lf_session_post_message(game->session, error->message);
	}
	if (lf_input_was_pressed(game->input, "fletch-arrows")) {
		g_autoptr(GError) error = NULL;
		gboolean on;

		on = FALSE;
		g_object_get(game->config, "arrows-fletching", &on, NULL);
		if (on && lf_combat_feel_fletch(feel, &error) == 0)
			lf_session_post_message(game->session, error->message);
	}
}

gboolean
lf_game_hands_readied_m11(LfGame *game)
{
	LfSpellCast *cast;
	gboolean on;

	if (game->session == NULL || game->config == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(game->config, "combat-readied-hands", &on, NULL);
	cast = lf_session_get_spell_cast(game->session);
	if (!on || cast == NULL || (game->ui != NULL && lf_ui_windows_any_open(game->ui)))
		return FALSE;
	return lf_spell_cast_get_readied_element(cast, NULL);
}
