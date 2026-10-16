/*
 * lf-feature-builtin.c - librefall's built-in features
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * third-person-body: until a body system exists, the player is drawn as
 *   a billboard (configurable archive/record) at the player's feet and
 *   only in third person.  Options: archive (default 182), record (0).
 * hud: the viewer overlay (title, flat count, camera mode, FPS), drawn
 *   from the draw-hud hook.
 */

#include "librefall.h"
#include "features/lf-feature-builtin-private.h"

#include <graylib.h>

/* --- third-person-body --- */

struct _LfFeatureThirdPersonBody {
	LfFeature  parent_instance;

	guint      flat;
	gboolean   has_flat;
};

G_DEFINE_FINAL_TYPE(LfFeatureThirdPersonBody, lf_feature_third_person_body, LF_TYPE_FEATURE)

static gboolean
body_follow_player(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGame *game;
	LfFeatureThirdPersonBody *self;
	LfCameraRig *rig;
	gfloat position[3];

	(void)event;
	self = (LfFeatureThirdPersonBody *)user_data;
	game = (LfGame *)g_object_get_data(G_OBJECT(self), "lf-game");
	rig = lf_game_get_rig(game);

	lf_camera_rig_get_player_position(rig, position);
	lf_scene_set_flat_position(lf_game_get_scene(game), self->flat, position);
	lf_scene_set_flat_visible(lf_game_get_scene(game), self->flat,
	                          lf_camera_rig_get_mode(rig) == LF_CAMERA_MODE_THIRD_PERSON);
	return FALSE;
}

static gboolean
body_activate(
	LfFeature  *feature,
	LfGame     *game,
	GError    **error
){
	LfFeatureThirdPersonBody *self;
	LfScene *scene;
	LfConfig *config;
	guint64 archive;
	guint64 record;
	gfloat position[3];

	self = LF_FEATURE_THIRD_PERSON_BODY(feature);
	scene = lf_game_get_scene(game);
	config = lf_game_get_config(game);

	if (!g_ascii_string_to_unsigned(lf_feature_get_option(feature, config, "archive", "182"),
	                                10, 0, 511, &archive, error) ||
	    !g_ascii_string_to_unsigned(lf_feature_get_option(feature, config, "record", "0"),
	                                10, 0, 127, &record, error))
		return FALSE;

	lf_camera_rig_get_player_position(lf_game_get_rig(game), position);
	self->flat = lf_scene_get_flat_count(scene);
	if (!lf_scene_add_flat(scene, (guint)archive, (guint)record, position, error))
		return FALSE;
	self->has_flat = TRUE;
	lf_scene_set_flat_visible(scene, self->flat, FALSE);

	/* borrowed: the game outlives its features */
	g_object_set_data(G_OBJECT(self), "lf-game", game);
	lf_hook_bus_connect(lf_game_get_hooks(game), LF_HOOK_POST_UPDATE,
	                    body_follow_player, self, NULL, LF_HOOK_PRIORITY_LATE);
	return TRUE;
}

static void
body_deactivate(
	LfFeature *feature,
	LfGame    *game
){
	LfFeatureThirdPersonBody *self;

	self = LF_FEATURE_THIRD_PERSON_BODY(feature);
	if (self->has_flat)
		lf_scene_set_flat_visible(lf_game_get_scene(game), self->flat, FALSE);
}

static void
lf_feature_third_person_body_class_init(LfFeatureThirdPersonBodyClass *klass)
{
	LfFeatureClass *fc;

	fc = LF_FEATURE_CLASS(klass);
	fc->id = "third-person-body";
	fc->description = "Draw the player as a billboard in third person";
	fc->default_enabled = TRUE;
	fc->activate = body_activate;
	fc->deactivate = body_deactivate;
}

static void
lf_feature_third_person_body_init(LfFeatureThirdPersonBody *self)
{
	self->has_flat = FALSE;
}

/* --- hud --- */

struct _LfFeatureHud {
	LfFeature parent_instance;
};

G_DEFINE_FINAL_TYPE(LfFeatureHud, lf_feature_hud, LF_TYPE_FEATURE)

static gboolean
hud_draw(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGame *game;
	g_autoptr(GrlColor) text = NULL;
	g_autofree gchar *line = NULL;

	game = (LfGame *)user_data;
	/* the intro, title and creation screens carry no world to describe */
	if (lf_hook_event_get_boolean(event, "front-end", FALSE))
		return FALSE;
	/* M7 polish: an open window covers the view; the overlay would sit
	 * on its art (the modern skin fills the screen's height) */
	if (lf_game_get_ui(game) != NULL && lf_ui_windows_any_open(lf_game_get_ui(game)))
		return FALSE;

	text = grl_color_new(230, 220, 180, 255);
	line = g_strdup_printf("%s  |  %s  |  %u flats",
	                       lf_game_get_title(game),
	                       lf_enum_to_nick(LF_TYPE_CAMERA_MODE,
	                                       (gint)lf_camera_rig_get_mode(lf_game_get_rig(game))),
	                       lf_scene_get_flat_count(lf_game_get_scene(game)));
	grl_draw_text(line, 12, 12, 18, text);
	grl_draw_fps(12, 36);
	return FALSE;
}

static gboolean
hud_activate(
	LfFeature  *feature,
	LfGame     *game,
	GError    **error
){
	(void)feature;
	(void)error;

	lf_hook_bus_connect(lf_game_get_hooks(game), LF_HOOK_DRAW_HUD, hud_draw, game, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	return TRUE;
}

static void
lf_feature_hud_class_init(LfFeatureHudClass *klass)
{
	LfFeatureClass *fc;

	fc = LF_FEATURE_CLASS(klass);
	fc->id = "hud";
	fc->description = "Overlay with location, camera mode, flat count and FPS";
	fc->default_enabled = TRUE;
	fc->activate = hud_activate;
}

static void
lf_feature_hud_init(LfFeatureHud *self)
{
	(void)self;
}
