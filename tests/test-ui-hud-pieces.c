/*
 * test-ui-hud-pieces.c - the modern HUD pieces and the layout editor (M8, U8.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * On a UI manager without a skin (the 320x200 canvas) over a started
 * game of the synthetic world: every piece hidden in a classic run; the
 * world tooltip, the quick-loot plaque, the target frame, the pickup
 * feed, the hit numbers projected through a view, the damage flash and
 * the mode wheel on the screen; pieces hidden behind windows; the HUD
 * text size on their text; the HUD layout placing the new pieces and
 * moving the older ones (the compass, the quest tracker, the action
 * bars); the layout editor's boxes, selection, lock, hide, drag, nudge,
 * reset and text size buttons.  No real game data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "ui/lf-ui-theme-private.h"

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfHud       *hud;
	LfUiManager *ui;
} Fx;

static void
setup_with(
	Fx       *f,
	gboolean  modern
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "ui-modern-hud", modern,
	             "debug-god-mode", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->hud = lf_hud_get_for_session(f->session);
	f->ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(f->ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(f->ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(f->ui, 320, 200);
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	setup_with(f, TRUE);
}

static void
fx_setup_classic(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	setup_with(f, FALSE);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->ui);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* one UI frame: the HUD's update, then the layout (twice: layout follows) */
static void
tick(Fx *f)
{
	lf_ui_manager_update(f->ui, 1.0 / 60.0);
	lf_ui_manager_layout(f->ui, 320, 200);
	lf_ui_manager_update(f->ui, 1.0 / 60.0);
	lf_ui_manager_layout(f->ui, 320, 200);
}

static gboolean
visible(
	Fx          *f,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(f->ui, name);
	g_assert_nonnull(frame);
	return lf_ui_frame_is_visible(frame);
}

static const gchar *
text_of(
	Fx          *f,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(f->ui, name);
	g_assert_nonnull(frame);
	g_assert_true(LF_IS_UI_FONT_STRING(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static void
rect_of(
	Fx          *f,
	const gchar *name,
	LfUiRect    *out
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(f->ui, name);
	g_assert_nonnull(frame);
	g_assert_true(lf_ui_frame_get_rect(frame, out));
}

/* a pile of @n items 1.5 m ahead on the player's feet, looked at */
static void
pile_ahead(
	Fx    *f,
	guint  n
){
	g_autoptr(LfContainer) container = NULL;
	LfItemTemplateTable *templates;
	gfloat eye[3];
	gfloat dir[3];
	gfloat feet[3];
	gfloat at[3];
	gfloat d[3];
	gfloat yaw;
	gfloat len;
	guint i;

	g_assert_true(lf_session_get_player_ray(f->session, eye, dir));
	lf_session_get_player_look(f->session, &yaw, NULL);
	lf_session_get_player_position(f->session, feet);
	at[0] = eye[0] + sinf(yaw * (gfloat)G_PI / 180.0f) * 1.5f;
	at[1] = feet[1];
	at[2] = eye[2] + cosf(yaw * (gfloat)G_PI / 180.0f) * 1.5f;
	container = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, G_GUINT64_CONSTANT(0xFFF0000000000001), at);
	templates = lf_session_get_item_templates(f->session);
	for (i = 0; i < n; i++) {
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) error = NULL;

		item = lf_item_new_weapon(templates, (gint)(i % 3), 1, &error);
		g_assert_no_error(error);
		lf_item_collection_add(lf_container_get_items(container), item);
	}
	lf_loot_system_add(lf_session_get_loot(f->session), container);
	d[0] = at[0] - eye[0];
	d[1] = at[1] + 0.2f - eye[1];
	d[2] = at[2] - eye[2];
	len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	lf_session_set_player_look(f->session, (gfloat)(atan2((gdouble)d[0], (gdouble)d[2]) * 180.0 / G_PI),
	                           (gfloat)(asin((gdouble)(d[1] / len)) * 180.0 / G_PI));
	lf_hud_update(f->hud, 1.0 / 60.0);
}

/* --- classic: nothing shows --- */

static void
test_classic(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	(void)data;
	pile_ahead(f, 3);
	lf_session_get_player_position(f->session, feet);
	feet[0] += 10.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	lf_entity_damage(LF_ENTITY(enemy), 1, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(lf_session_get_player(f->session)));
	tick(f);
	g_assert_true(visible(f, LF_UI_HUD_PIECES_NAME));
	g_assert_false(visible(f, "HudWorldTooltip"));
	g_assert_false(visible(f, "HudQuickLoot"));
	g_assert_false(visible(f, "HudTargetFrame"));
	g_assert_false(visible(f, "HudPickupFeed"));
	g_assert_false(visible(f, "HudHitNumbers"));
	g_assert_false(visible(f, "HudNameplates"));
	g_assert_false(visible(f, "HudDamageFlash"));
	g_assert_false(visible(f, "HudModeWheel"));
	g_assert_null(lf_hud_get_tooltip(f->hud));
	g_assert_cmpuint(lf_hit_numbers_get_count(lf_hud_get_hit_numbers(f->hud)), ==, 0);
}

/* --- the pieces --- */

static void
test_tooltip_and_plaque(
	Fx            *f,
	gconstpointer  data
){
	LfUiRect rect;
	LfUiRect plaque;

	(void)data;
	pile_ahead(f, 8);
	tick(f);
	g_assert_true(visible(f, "HudWorldTooltip"));
	g_assert_cmpstr(text_of(f, "HudWorldTooltipTitle"), ==, "Treasure");
	/* the activate key's label and the action */
	g_assert_cmpstr(text_of(f, "HudWorldTooltipAction"), ==, "E  Search");
	g_assert_cmpstr(text_of(f, "HudWorldTooltipDetail"), ==, "8 items");
	/* under the crosshair, the layout's default */
	rect_of(f, "HudWorldTooltip", &rect);
	g_assert_cmpfloat_with_epsilon(rect.x + rect.width / 2.0f, 160.0f, 0.6f);
	g_assert_cmpfloat(rect.y, >, 100.0f);

	/* the plaque: six rows, the first selected, the keys */
	g_assert_true(visible(f, "HudQuickLoot"));
	g_assert_cmpstr(text_of(f, "HudQuickLootTitle"), ==, "Treasure");
	g_assert_nonnull(text_of(f, "HudQuickLootRow5"));
	g_assert_true(visible(f, "HudQuickLootSelect"));
	g_assert_nonnull(g_strrstr(text_of(f, "HudQuickLootHint"), "Y take"));
	g_assert_nonnull(g_strrstr(text_of(f, "HudQuickLootHint"), "P all"));
	rect_of(f, "HudQuickLoot", &plaque);
	g_assert_cmpfloat(plaque.x, >, 160.0f);
	/* the selection scrolls the rows */
	lf_quick_loot_cycle(lf_hud_get_quick_loot(f->hud), -1);
	tick(f);
	{
		g_autofree gchar *last = lf_quick_loot_describe_item(lf_hud_get_quick_loot(f->hud), 7);

		g_assert_cmpstr(text_of(f, "HudQuickLootRow5"), ==, last);
	}

	/* the HUD text size makes the text and the plaque bigger */
	g_object_set(f->world.config, "ui-hud-text-scale", 2.0, NULL);
	tick(f);
	g_assert_cmpfloat(lf_ui_font_string_get_text_scale(LF_UI_FONT_STRING(
	                      lf_ui_manager_get_frame(f->ui, "HudQuickLootRow0"))), ==, 2.0f);
	{
		LfUiRect bigger;

		rect_of(f, "HudQuickLoot", &bigger);
		g_assert_cmpfloat(bigger.height, >, plaque.height * 1.5f);
	}
	g_object_set(f->world.config, "ui-hud-text-scale", 1.0, NULL);

	/* behind a window: hidden */
	g_assert_true(lf_ui_windows_open(f->ui, LF_UI_WINDOW_KIND_INVENTORY));
	tick(f);
	g_assert_false(visible(f, "HudWorldTooltip"));
	g_assert_false(visible(f, "HudQuickLoot"));
	g_assert_true(lf_ui_windows_close(f->ui, LF_UI_WINDOW_KIND_INVENTORY));
	tick(f);
	g_assert_true(visible(f, "HudQuickLoot"));

	/* taking everything: the plaque goes, the feed shows the take */
	lf_quick_loot_take_all(lf_hud_get_quick_loot(f->hud));
	tick(f);
	g_assert_false(visible(f, "HudQuickLoot"));
	g_assert_true(visible(f, "HudPickupFeed"));
	g_assert_nonnull(g_strrstr(text_of(f, "HudPickupFeedRow0"), "+ "));
	rect_of(f, "HudPickupFeed", &rect);
	g_assert_cmpfloat(rect.x + rect.width, >, 300.0f);
}

static void
test_target_numbers_flash(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	LfEntity *player;
	LfUiRect rect;
	gfloat eye[3];
	gfloat dir[3];
	gfloat target[3];
	gfloat feet[3];
	gfloat yaw;

	(void)data;
	player = LF_ENTITY(lf_session_get_player(f->session));
	/* a foe straight ahead, 6 m away */
	g_assert_true(lf_session_get_player_ray(f->session, eye, dir));
	lf_session_get_player_look(f->session, &yaw, NULL);
	lf_session_get_player_position(f->session, feet);
	feet[0] += sinf(yaw * (gfloat)G_PI / 180.0f) * 6.0f;
	feet[2] += cosf(yaw * (gfloat)G_PI / 180.0f) * 6.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);

	/* the player's hit: the target frame and a number over the foe */
	lf_entity_damage(LF_ENTITY(enemy), 3, LF_DAMAGE_SOURCE_MELEE, player);
	target[0] = eye[0] + sinf(yaw * (gfloat)G_PI / 180.0f);
	target[1] = eye[1];
	target[2] = eye[2] + cosf(yaw * (gfloat)G_PI / 180.0f);
	lf_ui_hud_pieces_set_view(f->ui, eye, target, 60.0f);
	tick(f);
	g_assert_true(visible(f, "HudTargetFrame"));
	g_assert_nonnull(g_strrstr(text_of(f, "HudTargetFrameName"), lf_entity_get_name(LF_ENTITY(enemy))));
	g_assert_true(visible(f, "HudTargetFrameBar"));
	rect_of(f, "HudTargetFrame", &rect);
	g_assert_cmpfloat(rect.y, <, 60.0f);
	g_assert_true(visible(f, "HudHitNumbers"));
	g_assert_cmpuint(lf_ui_hud_pieces_get_hit_numbers_shown(f->ui), ==, 1);
	g_assert_cmpstr(text_of(f, "HudHitNumber0"), ==, "3");
	/* projected near the middle of the screen: the foe's head height is
	 * a little below the eye, 6 m ahead */
	rect_of(f, "HudHitNumber0", &rect);
	g_assert_cmpfloat(fabsf(rect.x + rect.width / 2.0f - 160.0f), <, 8.0f);
	g_assert_cmpfloat(fabsf(rect.y + rect.height / 2.0f - 100.0f), <, 10.0f);
	/* without a view, nothing is projected */
	lf_ui_hud_pieces_set_view(f->ui, eye, target, 0.0f);
	tick(f);
	g_assert_false(visible(f, "HudHitNumbers"));
	/* numbers go after their life */
	lf_hud_update(f->hud, LF_HIT_NUMBERS_LIFETIME + 0.1);
	g_assert_cmpuint(lf_hit_numbers_get_count(lf_hud_get_hit_numbers(f->hud)), ==, 0);

	/* the player hurt: the edges flash */
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	lf_entity_damage(player, 10, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	tick(f);
	g_assert_true(visible(f, "HudDamageFlash"));
	g_assert_cmpfloat(lf_ui_hud_pieces_get_flash_alpha(f->ui), >, 0.2f);
	rect_of(f, "HudDamageFlashTop2", &rect);
	g_assert_cmpfloat(rect.width, ==, 320.0f);
	lf_hud_update(f->hud, LF_HIT_NUMBERS_FLASH_SECONDS + 0.1);
	tick(f);
	g_assert_false(visible(f, "HudDamageFlash"));
}

/* V's plates: off until asked, then a name and a bar over the foe's head */
static void
test_nameplates(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const LfUiThemePalette *theme;
	LfEnemy *enemy;
	LfUiRect rect;
	gfloat rgba[4];
	gfloat eye[3];
	gfloat dir[3];
	gfloat target[3];
	gfloat feet[3];
	gfloat yaw;
	const gchar *name;

	(void)data;
	g_assert_true(lf_session_get_player_ray(f->session, eye, dir));
	lf_session_get_player_look(f->session, &yaw, NULL);
	lf_session_get_player_position(f->session, feet);
	feet[0] += sinf(yaw * (gfloat)G_PI / 180.0f) * 6.0f;
	feet[2] += cosf(yaw * (gfloat)G_PI / 180.0f) * 6.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	lf_entity_set_max_health(LF_ENTITY(enemy), 40);
	lf_entity_set_health(LF_ENTITY(enemy), 10);
	name = lf_entity_get_name(LF_ENTITY(enemy));

	/* looking at the foe, still off: nothing */
	target[0] = eye[0] + sinf(yaw * (gfloat)G_PI / 180.0f);
	target[1] = eye[1];
	target[2] = eye[2] + cosf(yaw * (gfloat)G_PI / 180.0f);
	lf_ui_hud_pieces_set_view(f->ui, eye, target, 60.0f);
	tick(f);
	g_assert_false(visible(f, "HudNameplates"));

	g_object_set(f->world.config, "ui-nameplates", LF_NAMEPLATE_MODE_ENEMIES, NULL);
	tick(f);
	g_assert_true(visible(f, "HudNameplates"));
	g_assert_true(visible(f, "HudNameplate0"));
	g_assert_false(visible(f, "HudNameplate1"));
	if (name != NULL && name[0] != '\0')
		g_assert_cmpstr(text_of(f, "HudNameplate0Name"), ==, name);
	else
		g_assert_cmpstr(text_of(f, "HudNameplate0Name"), ==, "Foe");
	theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
	lf_ui_font_string_get_color(LF_UI_FONT_STRING(lf_ui_manager_get_frame(f->ui, "HudNameplate0Name")), rgba);
	g_assert_cmpfloat_with_epsilon(rgba[0], theme->hostile[0], 0.01f);
	g_assert_cmpfloat_with_epsilon(rgba[1], theme->hostile[1], 0.01f);
	g_assert_cmpfloat_with_epsilon(rgba[2], theme->hostile[2], 0.01f);
	rect_of(f, "HudNameplate0", &rect);
	g_assert_cmpfloat(fabsf(rect.x + rect.width / 2.0f - 160.0f), <, 12.0f);
	g_assert_cmpfloat(rect.y + rect.height, <, 130.0f);
	g_assert_cmpfloat(rect.y, >, 10.0f);
	rect_of(f, "HudNameplate0Bar", &rect);
	g_assert_cmpfloat_with_epsilon(rect.width, 12.0f, 0.75f);

	/* looking the other way: the head is off the screen */
	target[0] = eye[0] - sinf(yaw * (gfloat)G_PI / 180.0f);
	target[2] = eye[2] - cosf(yaw * (gfloat)G_PI / 180.0f);
	lf_ui_hud_pieces_set_view(f->ui, eye, target, 60.0f);
	tick(f);
	g_assert_false(visible(f, "HudNameplates"));

	/* a window hides them; off hides them */
	target[0] = eye[0] + sinf(yaw * (gfloat)G_PI / 180.0f);
	target[2] = eye[2] + cosf(yaw * (gfloat)G_PI / 180.0f);
	lf_ui_hud_pieces_set_view(f->ui, eye, target, 60.0f);
	g_assert_true(lf_ui_windows_open(f->ui, LF_UI_WINDOW_KIND_INVENTORY));
	tick(f);
	g_assert_false(visible(f, "HudNameplates"));
	g_assert_true(lf_ui_windows_close(f->ui, LF_UI_WINDOW_KIND_INVENTORY));
	tick(f);
	g_assert_true(visible(f, "HudNameplates"));
	g_object_set(f->world.config, "ui-nameplates", LF_NAMEPLATE_MODE_OFF, NULL);
	tick(f);
	g_assert_false(visible(f, "HudNameplates"));
}

/* --- G9: the status piece: the respawn penalty and the supply cooldown --- */

static void
test_status(
	Fx            *f,
	gconstpointer  data
){
	LfCombatFeel *feel;
	LfUiRect rect;

	(void)data;
	feel = lf_combat_feel_get_for_session(f->session);
	g_assert_nonnull(feel);

	/* nothing to tell: hidden */
	tick(f);
	g_assert_false(visible(f, "HudStatus"));

	/* the respawn penalty: minutes and seconds, the points lost */
	lf_combat_feel_start_debuff(feel, 252.0, 8);
	tick(f);
	g_assert_true(visible(f, "HudStatus"));
	g_assert_cmpstr(text_of(f, "HudStatusRow0"), ==, "Weakened 4:12 (-8)");
	rect_of(f, "HudStatus", &rect);
	g_assert_cmpfloat(rect.x, <, 160.0f);

	/* cleared: hidden again (the supply's cooldown row is the second line) */
	lf_combat_feel_start_debuff(feel, 0.0, 0);
	tick(f);
	g_assert_false(visible(f, "HudStatus"));
	g_assert_true(lf_hud_layout_get_frame_name(lf_hud_get_layout(f->hud), "status") != NULL);
	g_assert_cmpstr(lf_hud_layout_get_frame_name(lf_hud_get_layout(f->hud), "status"), ==, "HudStatus");
}

static void
test_mode_wheel(
	Fx            *f,
	gconstpointer  data
){
	LfUiRect a;
	LfUiRect b;

	(void)data;
	tick(f);
	g_assert_false(visible(f, "HudModeWheel"));
	g_assert_true(lf_hud_open_wheel(f->hud));
	tick(f);
	g_assert_true(visible(f, "HudModeWheel"));
	g_assert_cmpstr(text_of(f, "HudModeWheelTitle"), ==, "Grab");
	g_assert_cmpstr(text_of(f, "HudModeWheelItem0Text"), ==, "Steal");
	/* the items around the centre: steal above talk's right */
	rect_of(f, "HudModeWheelItem0", &a);
	rect_of(f, "HudModeWheelItem2", &b);
	g_assert_cmpfloat(a.y, <, b.y);
	g_assert_cmpfloat_with_epsilon(a.x, b.x, 0.01f);
	lf_interaction_wheel_point(lf_hud_get_interaction_wheel(f->hud), -30.0f, 0.0f);
	tick(f);
	g_assert_cmpstr(text_of(f, "HudModeWheelTitle"), ==, "Talk");
	g_assert_true(lf_hud_close_wheel(f->hud, TRUE));
	tick(f);
	g_assert_false(visible(f, "HudModeWheel"));
	g_assert_cmpint(lf_activation_get_mode(lf_session_get_activation(f->session)), ==, LF_ACTIVATION_MODE_TALK);
}

/* --- the layout on the screen --- */

static void
test_layout_moves(
	Fx            *f,
	gconstpointer  data
){
	LfHudLayout *layout;
	LfUiRect before;
	LfUiRect after;
	LfUiRect bars;
	LfUiRect moved;

	(void)data;
	layout = lf_hud_get_layout(f->hud);
	tick(f);

	/* a placed piece follows its placement */
	lf_hud_open_wheel(f->hud);
	g_assert_true(lf_hud_layout_set_position(layout, "mode-wheel", LRG_HUD_ANCHOR_TOP_LEFT, 10.0f, 20.0f));
	tick(f);
	rect_of(f, "HudModeWheel", &after);
	g_assert_cmpfloat(after.x, ==, 10.0f);
	g_assert_cmpfloat(after.y, ==, 20.0f);
	g_assert_true(lf_ui_hud_pieces_get_piece_rect(f->ui, "mode-wheel", &moved));
	g_assert_cmpfloat(moved.x, ==, 10.0f);
	lf_hud_close_wheel(f->hud, FALSE);

	/* the compass places itself; the layout moves it by the difference */
	rect_of(f, LF_UI_HUD_COMPASS_NAME, &before);
	g_assert_true(lf_ui_hud_pieces_get_piece_rect(f->ui, "compass", &moved));
	g_assert_cmpfloat_with_epsilon(moved.x, before.x, 0.01f);
	g_assert_true(lf_hud_layout_place_rect(layout, "compass", 4.0f, 4.0f, before.width, before.height,
	                                       320.0f, 200.0f));
	tick(f);
	rect_of(f, LF_UI_HUD_COMPASS_NAME, &after);
	g_assert_cmpfloat_with_epsilon(after.x, 4.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon(after.y, 4.0f, 0.01f);
	g_assert_cmpfloat(after.width, ==, before.width);
	/* still there next frame (no drift) */
	tick(f);
	rect_of(f, LF_UI_HUD_COMPASS_NAME, &after);
	g_assert_cmpfloat_with_epsilon(after.x, 4.0f, 0.01f);
	/* reset puts it back where its module had it */
	g_assert_true(lf_hud_layout_reset(layout, "compass"));
	tick(f);
	rect_of(f, LF_UI_HUD_COMPASS_NAME, &after);
	g_assert_cmpfloat_with_epsilon(after.x, before.x, 0.01f);
	g_assert_cmpfloat_with_epsilon(after.y, before.y, 0.01f);

	/* hidden: the layout hides it after its module showed it */
	g_assert_true(lf_hud_layout_set_hidden(layout, "compass", TRUE));
	tick(f);
	g_assert_false(visible(f, LF_UI_HUD_COMPASS_NAME));
	g_assert_true(lf_hud_layout_set_hidden(layout, "compass", FALSE));
	tick(f);
	g_assert_true(visible(f, LF_UI_HUD_COMPASS_NAME));

	/* the action bars move as one */
	g_assert_true(lf_ui_action_bars_get_bounds(f->ui, &bars));
	g_assert_true(lf_hud_layout_place_rect(layout, "action-bars", bars.x, bars.y - 40.0f, bars.width,
	                                       bars.height, 320.0f, 200.0f));
	tick(f);
	g_assert_true(lf_ui_action_bars_get_bounds(f->ui, &after));
	g_assert_cmpfloat_with_epsilon(after.y, bars.y - 40.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon(after.x, bars.x, 0.01f);
	{
		LfUiRect slot;

		g_assert_true(lf_ui_action_bars_get_slot_rect(f->ui, 0, 0, &slot));
		g_assert_cmpfloat(slot.y, <, bars.y);
	}
	lf_hud_layout_reset(layout, NULL);
	tick(f);
	g_assert_true(lf_ui_action_bars_get_bounds(f->ui, &after));
	g_assert_cmpfloat_with_epsilon(after.y, bars.y, 0.01f);
}

static void
test_editor(
	Fx            *f,
	gconstpointer  data
){
	LfHudLayout *layout;
	LfUiRect box;
	LfUiRect compass;
	LfUiRect moved;
	gdouble scale;
	guint i;
	gboolean found;

	(void)data;
	layout = lf_hud_get_layout(f->hud);
	tick(f);
	g_assert_false(lf_ui_hud_layout_window_select(f->ui, "compass"));
	g_assert_true(lf_ui_windows_handle_action(f->ui, "hud-layout"));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_HUD_LAYOUT));
	tick(f);
	/* a box over the compass */
	rect_of(f, LF_UI_HUD_COMPASS_NAME, &compass);
	found = FALSE;
	for (i = 0; i < LF_UI_HUD_LAYOUT_WINDOW_BOXES && !found; i++) {
		g_autofree gchar *name = g_strdup_printf("HudLayoutWindowBox%u", i);
		g_autofree gchar *text = g_strdup_printf("HudLayoutWindowBox%uText", i);

		if (!visible(f, name))
			continue;
		if (g_strcmp0(text_of(f, text), "Compass") == 0) {
			rect_of(f, name, &box);
			g_assert_cmpfloat_with_epsilon(box.x, compass.x, 0.01f);
			g_assert_cmpfloat_with_epsilon(box.y, compass.y, 0.01f);
			found = TRUE;
		}
	}
	g_assert_true(found);

	/* no two labels print at the same place: G7's three character
	 * windows are centred overlay pieces sharing one place, and their
	 * names used to print over each other (batch 3's window review) */
	{
		gfloat centres[LF_UI_HUD_LAYOUT_WINDOW_BOXES][2];
		guint n = 0;
		guint overlay = 0;
		guint j;

		for (i = 0; i < LF_UI_HUD_LAYOUT_WINDOW_BOXES; i++) {
			g_autofree gchar *name = g_strdup_printf("HudLayoutWindowBox%u", i);
			g_autofree gchar *text = g_strdup_printf("HudLayoutWindowBox%uText", i);
			LfUiRect r;

			if (!visible(f, name) || !visible(f, text))
				continue;
			if (g_str_has_suffix(text_of(f, text), " window"))
				overlay++;
			rect_of(f, text, &r);
			for (j = 0; j < n; j++)
				g_assert_false(fabsf(centres[j][0] - (r.x + r.width / 2.0f)) < 1.0f &&
				               fabsf(centres[j][1] - (r.y + r.height / 2.0f)) < 1.0f);
			centres[n][0] = r.x + r.width / 2.0f;
			centres[n][1] = r.y + r.height / 2.0f;
			n++;
		}
		g_assert_cmpuint(overlay, ==, 3);
	}

	/* select, lock, a drag is refused; unlock, drag */
	g_assert_true(lf_ui_hud_layout_window_select(f->ui, "compass"));
	g_assert_cmpstr(lf_ui_hud_layout_window_get_selected(f->ui), ==, "compass");
	g_assert_false(lf_ui_hud_layout_window_select(f->ui, "no-such-piece"));
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "Lock"));
	g_assert_true(lf_hud_layout_get_locked(layout, "compass"));
	tick(f);
	g_assert_nonnull(g_strrstr(text_of(f, "HudLayoutWindowSelected"), "locked"));
	g_assert_false(lf_ui_hud_layout_window_drag(f->ui, "compass", -100.0f, -50.0f));
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "Lock"));
	g_assert_true(lf_ui_hud_layout_window_drag(f->ui, "compass", -100.0f, -50.0f));
	tick(f);
	g_assert_true(lf_ui_hud_pieces_get_piece_rect(f->ui, "compass", &moved));
	g_assert_cmpfloat_with_epsilon(moved.x, compass.x - 100.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon(moved.y, compass.y - 50.0f, 0.01f);
	g_assert_true(lf_hud_layout_is_modified(layout, "compass"));

	/* hide and show, reset, reset all */
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "Hide"));
	g_assert_true(lf_hud_layout_get_hidden(layout, "compass"));
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "Hide"));
	g_assert_false(lf_hud_layout_get_hidden(layout, "compass"));
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "Reset"));
	g_assert_false(lf_hud_layout_is_modified(layout, "compass"));
	lf_hud_layout_set_position(layout, "target-frame", LRG_HUD_ANCHOR_LEFT, 5.0f, 5.0f);
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "ResetAll"));
	g_assert_false(lf_hud_layout_is_modified(layout, "target-frame"));

	/* the text size buttons */
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "TextLarger"));
	g_object_get(f->world.config, "ui-hud-text-scale", &scale, NULL);
	g_assert_cmpfloat(scale, ==, 1.0 + LF_UI_HUD_LAYOUT_WINDOW_TEXT_STEP);
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "TextSmaller"));
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "TextSmaller"));
	g_object_get(f->world.config, "ui-hud-text-scale", &scale, NULL);
	g_assert_cmpfloat(scale, ==, 1.0 - LF_UI_HUD_LAYOUT_WINDOW_TEXT_STEP);
	tick(f);
	g_assert_nonnull(g_strrstr(text_of(f, "HudLayoutWindowStatus"), "0.75"));
	g_assert_false(lf_ui_hud_layout_window_click(f->ui, "Nothing"));

	/* Done closes it; the key toggles it */
	g_assert_true(lf_ui_hud_layout_window_click(f->ui, "Done"));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_HUD_LAYOUT));
	g_assert_false(lf_ui_hud_layout_window_drag(f->ui, "compass", 1.0f, 1.0f));
	g_assert_true(lf_ui_windows_handle_action(f->ui, "hud-layout"));
	g_assert_true(lf_ui_windows_handle_action(f->ui, "hud-layout"));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_HUD_LAYOUT));
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_HUD_LAYOUT), ==, "hud-layout");
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/ui-hud-pieces/classic", Fx, NULL, fx_setup_classic, test_classic, fx_teardown);
	g_test_add("/ui-hud-pieces/tooltip-and-plaque", Fx, NULL, fx_setup, test_tooltip_and_plaque, fx_teardown);
	g_test_add("/ui-hud-pieces/target-numbers-flash", Fx, NULL, fx_setup, test_target_numbers_flash, fx_teardown);
	g_test_add("/ui-hud-pieces/nameplates", Fx, NULL, fx_setup, test_nameplates, fx_teardown);
	g_test_add("/ui-hud-pieces/status", Fx, NULL, fx_setup, test_status, fx_teardown);
	g_test_add("/ui-hud-pieces/mode-wheel", Fx, NULL, fx_setup, test_mode_wheel, fx_teardown);
	g_test_add("/ui-hud-pieces/layout-moves", Fx, NULL, fx_setup, test_layout_moves, fx_teardown);
	g_test_add("/ui-hud-pieces/editor", Fx, NULL, fx_setup, test_editor, fx_teardown);
	return g_test_run();
}
