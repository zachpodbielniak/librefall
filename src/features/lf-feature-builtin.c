/*
 * lf-feature-builtin.c - librefall's built-in features
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * third-person-body: in third person the player is an LfPlayerBody, the
 *   race's and gender's townsfolk sprite seen from eight directions,
 *   walking or standing (M7 parity, U7.3), and lunging through a swing
 *   or rising through a cast.  A beast plays its attack records.  Option:
 *   archive (a people archive to use instead of the race's).
 * hud: the viewer overlay (title, flat count, camera mode, FPS), drawn
 *   from the draw-hud hook.
 */

#include "librefall.h"
#include "features/lf-feature-builtin-private.h"

#include <graylib.h>

/* --- third-person-body --- */

/*
 * M7 parity (U7.3): the body is an LfPlayerBody, the player's race and
 * gender drawn as a townsperson from the eight directions, walking or
 * standing, following the rig's yaw (MobilePersonBillboard).  The option
 * "archive" forces another people archive; "record" is no longer used.
 */
struct _LfFeatureThirdPersonBody {
	LfFeature      parent_instance;

	LfPlayerBody  *body;       /* owned */
	LfGame        *game;       /* borrowed: the game outlives its features */
	LfHookBus     *hooks;      /* owned: the handlers go with the feature */
	guint          update_id;
	guint          draw_id;
	gboolean       active;
};

G_DEFINE_FINAL_TYPE(LfFeatureThirdPersonBody, lf_feature_third_person_body, LF_TYPE_FEATURE)

/*
 * beast_archive:
 * M7: a lycanthrope in beast form is drawn as its beast, the enemy
 * sprites of DFU MobileTypes.Werewolf (9) and Wereboar (14) from the
 * enemy catalogue; -1 otherwise (vampires have no other form in
 * Daggerfall: they keep their person).
 */
static gint
beast_archive(
	LfSession *session,
	LfPlayer  *player
){
	LfEffectManager *effects;
	LfEntityManager *entities;
	LfEnemyCatalog *catalog;
	const LfMobileEnemy *beast;
	gint mobile_id;

	effects = lf_entity_get_effects(LF_ENTITY(player));
	if (effects == NULL || !lf_curses_is_transformed(effects))
		return -1;
	switch (lf_curses_get_curse(effects)) {
	case LF_CURSE_WEREWOLF:
		mobile_id = 9;
		break;
	case LF_CURSE_WEREBOAR:
		mobile_id = 14;
		break;
	case LF_CURSE_NONE:
	case LF_CURSE_VAMPIRE:
	default:
		return -1;
	}
	entities = lf_session_get_entities(session);
	catalog = entities != NULL ? lf_entity_manager_get_catalog(entities) : NULL;
	beast = catalog != NULL ? lf_enemy_catalog_lookup(catalog, mobile_id) : NULL;
	return beast != NULL ? beast->male_texture : -1;
}

static void body_follow_action(LfFeatureThirdPersonBody *self);

/* the session's player picks the archive (race, gender, face as outfit) */
static void
body_follow_character(LfFeatureThirdPersonBody *self)
{
	LfSession *session;
	LfPlayer *player;

	session = lf_game_get_session(self->game);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	if (player == NULL)
		return;
	lf_player_body_set_character(self->body, lf_player_get_race(player),
	                             lf_entity_get_gender(LF_ENTITY(player)),
	                             lf_player_get_face_index(player) % 4);
	lf_player_body_set_beast_archive(self->body, beast_archive(session, player));
}

static gboolean
body_follow_player(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFeatureThirdPersonBody *self;
	LfCameraRig *rig;
	gfloat position[3];
	gfloat yaw;

	self = (LfFeatureThirdPersonBody *)user_data;
	if (!self->active)
		return FALSE;
	rig = lf_game_get_rig(self->game);
	lf_camera_rig_get_player_position(rig, position);
	lf_camera_rig_get_look(rig, &yaw, NULL);
	body_follow_character(self);
	lf_player_body_update(self->body, position, yaw, lf_hook_event_get_double(event, "delta", 0.0));
	body_follow_action(self);
	return FALSE;
}

/* the melee's swing and the spell cast, cleared when neither is playing */
static void
body_follow_action(LfFeatureThirdPersonBody *self)
{
	LfSession *session;
	LfMelee *melee;
	LfSpellCast *cast;

	session = lf_game_get_session(self->game);
	/* a game shell has no session: the body still follows the rig */
	melee = session != NULL ? lf_session_get_melee(session) : NULL;
	cast = session != NULL ? lf_session_get_spell_cast(session) : NULL;
	lf_player_body_set_strike(self->body,
	                          melee != NULL ? lf_melee_get_action_progress(melee) : -1.0f);
	lf_player_body_set_cast(self->body,
	                        cast != NULL ? lf_spell_cast_get_action_progress(cast) : -1.0f);
}

/* the 3D pass: only in third person */
static gboolean
body_draw(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFeatureThirdPersonBody *self;
	LfSession *session;
	LfAssets *assets;
	LfCameraRig *rig;
	gfloat eye[3];

	(void)event;
	self = (LfFeatureThirdPersonBody *)user_data;
	rig = lf_game_get_rig(self->game);
	/* a squeezed spring arm puts the eye in the head: no body then */
	if (!self->active || !lf_camera_rig_get_body_visible(rig))
		return FALSE;
	/* M14 (U14.4): the Morrowind body stands in for the sprite */
	if (lf_game_mw_draws_body(self->game))
		return FALSE;
	session = lf_game_get_session(self->game);
	assets = session != NULL ? lf_session_get_assets(session)
	         : lf_scene_get_assets(lf_game_get_scene(self->game));
	if (assets == NULL)
		return FALSE;
	/* gaps (G10): photo mode's pose, read when drawn because photo mode
	 * freezes the simulation (no post-update runs while it is up) */
	{
		LfPhoto *photo = session != NULL ? lf_photo_get_for_session(session) : NULL;

		lf_player_body_set_pose(self->body, photo != NULL ? lf_photo_get_pose(photo) : LF_BODY_POSE_STAND);
	}
	lf_camera_rig_get_eye(rig, eye);
	lf_player_body_draw(self->body, assets, eye);
	return FALSE;
}

static gboolean
body_activate(
	LfFeature  *feature,
	LfGame     *game,
	GError    **error
){
	LfFeatureThirdPersonBody *self;
	LfConfig *config;
	const gchar *archive_option;
	guint64 archive;

	self = LF_FEATURE_THIRD_PERSON_BODY(feature);
	config = lf_game_get_config(game);

	archive_option = lf_feature_get_option(feature, config, "archive", NULL);
	if (self->body == NULL) {
		self->body = lf_player_body_new();
		/* borrowed by tests and scripts: g_object_get_data(feature, "player-body") */
		g_object_set_data(G_OBJECT(self), "player-body", self->body);
	}
	if (archive_option != NULL) {
		if (!g_ascii_string_to_unsigned(archive_option, 10, 0, 511, &archive, error))
			return FALSE;
		lf_player_body_set_archive(self->body, (gint)archive);
	}

	self->game = game;
	self->active = TRUE;
	if (self->hooks == NULL)
		self->hooks = (LfHookBus *)g_object_ref(lf_game_get_hooks(game));
	if (self->update_id == 0)
		self->update_id = lf_hook_bus_connect(self->hooks, LF_HOOK_POST_UPDATE,
		                                      body_follow_player, self, NULL,
		                                      LF_HOOK_PRIORITY_LATE);
	if (self->draw_id == 0)
		self->draw_id = lf_hook_bus_connect(self->hooks, LF_HOOK_POST_DRAW, body_draw, self, NULL,
		                                    LF_HOOK_PRIORITY_DEFAULT);
	return TRUE;
}

static void
body_deactivate(
	LfFeature *feature,
	LfGame    *game
){
	LfFeatureThirdPersonBody *self;

	(void)game;
	self = LF_FEATURE_THIRD_PERSON_BODY(feature);
	self->active = FALSE;
	/* lf_feature_deactivate_all() removes the feature's hooks itself */
	self->update_id = 0;
	self->draw_id = 0;
	if (self->body != NULL)
		lf_player_body_release_gpu(self->body);
}

static void
lf_feature_third_person_body_finalize(GObject *object)
{
	LfFeatureThirdPersonBody *self;

	self = LF_FEATURE_THIRD_PERSON_BODY(object);
	if (self->hooks != NULL) {
		if (self->update_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->update_id);
		if (self->draw_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->draw_id);
	}
	g_clear_object(&self->hooks);
	g_clear_object(&self->body);
	G_OBJECT_CLASS(lf_feature_third_person_body_parent_class)->finalize(object);
}

static void
lf_feature_third_person_body_class_init(LfFeatureThirdPersonBodyClass *klass)
{
	LfFeatureClass *fc;

	G_OBJECT_CLASS(klass)->finalize = lf_feature_third_person_body_finalize;
	fc = LF_FEATURE_CLASS(klass);
	fc->id = "third-person-body";
	fc->description = "Draw the player in third person, walking, swinging and casting";
	fc->default_enabled = TRUE;
	fc->activate = body_activate;
	fc->deactivate = body_deactivate;
}

static void
lf_feature_third_person_body_init(LfFeatureThirdPersonBody *self)
{
	self->body = NULL;
	self->active = FALSE;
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
	/* M21 integration: photo mode's view (and a hidden HUD) shows no
	 * debug line */
	if (lf_hook_event_get_boolean(event, "photo", FALSE) ||
	    lf_hook_event_get_boolean(event, "hud-hidden", FALSE))
		return FALSE;

	text = grl_color_new(230, 220, 180, 255);
	line = g_strdup_printf("%s  |  %s  |  %u flats",
	                       lf_game_get_title(game),
	                       lf_enum_to_nick(LF_TYPE_CAMERA_MODE,
	                                       (gint)lf_camera_rig_get_mode(lf_game_get_rig(game))),
	                       lf_scene_get_flat_count(lf_game_get_scene(game)));
	/* a HUD layout piece ("debug-line", lowest priority: it gives way
	 * first), sized by the canvas and the HUD text size */
	if (lf_game_get_ui(game) != NULL) {
		gint size;
		gint x;
		gint y;

		size = MAX(10, (gint)(3.5f * lf_ui_hud_pieces_get_text_pixels(lf_game_get_ui(game))));
		if (!lf_ui_hud_pieces_claim_pixels(lf_game_get_ui(game), "debug-line",
		                                   grl_measure_text(line, size), size * 2 + 4, 0, &x, &y, NULL))
			return FALSE;
		grl_draw_text(line, x, y, size, text);
		grl_draw_fps(x, y + size + 4);
		return FALSE;
	}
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
