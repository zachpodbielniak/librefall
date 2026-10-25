/*
 * lf-game.c - the librefall game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfGame is a plain GObject that owns a private subclass of libregnum's
 * LrgGame3DTemplate (LfGameWindow), so libregnum types stay out of
 * librefall's public headers.  Per frame (pre_update): poll input,
 * handle toggles, read the mouse, move the rig, point the libregnum
 * camera, animate the scene and emit the update hooks.  Drawing happens
 * in the active game state (inside the template's 3D pass) and the HUD
 * hook in draw_ui.
 *
 * On the overworld (lf_game_new_overworld()) the game also drives an
 * LfOverworld: the loading state loads and uploads the view distance,
 * pre_update feeds it the player's position after the rig moved and
 * applies floating origin shifts, and the world state draws it before
 * the features' scene.
 *
 * M2 (U2.4): a game made with lf_game_new_for_session() presents an
 * LfSession instead.  pre_update turns input into the session's
 * LfMotorInput and look, steps the session (which emits pre-update and
 * post-update itself) and puts the rig's body at the motor's feet; the
 * world state draws the session world's current space; a
 * LfWorld::space-changed switches to the transition state
 * (lf-transition-state.c), which releases the old space's GPU data and
 * uploads the new one.  The UI manager draws in the HUD pass.  The
 * viewer constructors keep their M1 behaviour.
 */

#include "lf-game-private.h"
#include "steeds/lf-steeds-private.h"
#include "game/states/lf-states-private.h"
#include "util/lf-perf-private.h"
#include "world/lf-scene-private.h"
#include "look/lf-world-look-private.h"

#include <errno.h>
#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#define LF_GAME_FAR_CLIP   (2000.0f)
#define LF_GAME_NEAR_CLIP  (0.05f)

/* windmill loop keys: bits 60-61 the space, 32-47 x+8192, 16-31 y+8192, 0-15 index+1 */
#define LF_GAME_SPIN_SPACE_EXTERIOR (1u)
#define LF_GAME_SPIN_SPACE_WORLD    (2u)

G_DEFINE_FINAL_TYPE(LfGame, lf_game, G_TYPE_OBJECT)
G_DEFINE_FINAL_TYPE(LfGameWindow, lf_game_window, LRG_TYPE_GAME_3D_TEMPLATE)
G_DEFINE_FINAL_TYPE(LfLoadingState, lf_loading_state, LRG_TYPE_GAME_STATE)
G_DEFINE_FINAL_TYPE(LfWorldState, lf_world_state, LRG_TYPE_GAME_STATE)

static void
emit_with_double(
	LfHookBus   *hooks,
	LfHookPoint  point,
	const gchar *key,
	gdouble      value
){
	g_autoptr(LfHookEvent) event = NULL;

	if (lf_hook_bus_get_handler_count(hooks, point) == 0)
		return;
	event = lf_hook_event_new(point);
	lf_hook_event_set_double(event, key, value);
	lf_hook_bus_emit(hooks, event);
}

/*
 * update_overworld:
 * One overworld frame at the rig's position (the free camera's eye in
 * free mode, so streaming follows what is seen).  A floating origin
 * shift moves the rig and the flats of the features' scene with it.
 */
static void
update_overworld(
	LfGame  *game,
	gdouble  delta
){
	gfloat position[3];
	gfloat offset[3];
	guint i;

	if (lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_FREE)
		lf_camera_rig_get_eye(game->rig, position);
	else
		lf_camera_rig_get_player_position(game->rig, position);

	if (!lf_overworld_update(game->overworld, position, delta, offset))
		return;

	lf_camera_rig_translate(game->rig, offset);
	for (i = 0; i < lf_scene_get_flat_count(game->scene); i++) {
		gfloat flat[3];

		if (!lf_scene_get_flat(game->scene, i, NULL, NULL, flat))
			continue;
		flat[0] += offset[0];
		flat[1] += offset[1];
		flat[2] += offset[2];
		lf_scene_set_flat_position(game->scene, i, flat);
	}
}

/* --- shared state vfuncs --- */

/* documented in lf-game-private.h */
void
lf_game_state_noop(LrgGameState *state)
{
	(void)state;
}

void
lf_game_fail(
	LfGame      *game,
	const gchar *message
){
	g_free(game->upload_error);
	game->upload_error = g_strdup(message);
	lrg_game_template_quit(LRG_GAME_TEMPLATE(game->window));
}

void
lf_game_show_loading(LfGame *game)
{
	LfLoadingState *loading;

	loading = (LfLoadingState *)g_object_new(LF_TYPE_LOADING_STATE, NULL);
	loading->game = game;
	game->loading = TRUE;
	game->world_ready = FALSE;
	lrg_game_template_replace_state(LRG_GAME_TEMPLATE(game->window), LRG_GAME_STATE(loading));
}

gboolean
lf_game_front_end_active(LfGame *game)
{
	return game->front_end != NULL &&
	       lf_front_end_get_stage(game->front_end) != LF_FRONT_END_STAGE_GAME;
}

void
lf_game_show_world(LfGame *game)
{
	LfWorldState *world;

	world = (LfWorldState *)g_object_new(LF_TYPE_WORLD_STATE, NULL);
	world->game = game;
	lrg_game_template_replace_state(LRG_GAME_TEMPLATE(game->window), LRG_GAME_STATE(world));
}

/*
 * report_optional:
 * Pieces of the presentation that may fail without stopping the game
 * (activation, the UI skin, the HUD) are logged as warnings; the game
 * keeps running without them.
 */
static void
report_optional(
	const gchar *what,
	GError      *error
){
	if (error == NULL)
		return;
	g_warning("game: %s: %s", what, error->message);
}

/* ------------------------------------------------------------------ */
/* M3: combat, loot, saves, sounds (wiring by the M3 contract, U3.0)    */

/* LfEntity::damaged of the player: the camera recoil (U3.5) */
static void
on_player_damaged(
	LfEntity       *player,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker,
	gpointer        user_data
){
	LfGame *game;
	gint recoil;

	(void)source;
	(void)attacker;
	game = LF_GAME(user_data);
	if (amount <= 0)
		return;
	/* M14 (U14.8): a11y.reduced-motion caps the shake at "low" */
	recoil = (gint)lf_a11y_get_camera_recoil(game->config);
	lf_camera_rig_add_recoil(game->rig, (LfCameraRecoil)recoil,
	                         (gfloat)amount / (gfloat)MAX(lf_entity_get_max_health(player), 1));
}

/* the player entity may be replaced (new game, load): follow it */
static void
track_player(LfGame *game)
{
	LfPlayer *player;

	player = lf_session_get_player(game->session);
	if (player == game->recoil_player)
		return;
	if (game->recoil_player != NULL)
		g_clear_signal_handler(&game->recoil_id, game->recoil_player);
	g_clear_weak_pointer(&game->recoil_player);
	if (player == NULL)
		return;
	g_set_weak_pointer(&game->recoil_player, player);
	game->recoil_id = g_signal_connect(player, "damaged", G_CALLBACK(on_player_damaged), game);
}

/*
 * game_spell_actions:
 * M5 (wiring by the M5 contract, U5.0): `recast-spell` readies the last
 * spell, `abort-spell` forgets the ready one, and `attack` with a spell
 * ready casts it instead of swinging.  Refusals go to the message line
 * (the effect manager posts the player's messages).  Returns TRUE when
 * the attack went to the spell (the weapon must not swing this frame).
 */
static gboolean
game_spell_actions(LfGame *game)
{
	LfEffectManager *effects;
	LfPlayer *player;

	player = lf_session_get_player(game->session);
	if (player == NULL || !game->captured || game->paused)
		return FALSE;
	effects = lf_entity_get_effects(LF_ENTITY(player));
	if (lf_input_was_pressed(game->input, "recast-spell")) {
		g_autoptr(GError) error = NULL;

		if (!lf_effect_manager_recast_last_spell(effects, &error))
			g_debug("game: recast: %s", error->message);
	}
	if (lf_input_was_pressed(game->input, "abort-spell"))
		lf_effect_manager_abort_ready_spell(effects);
	if (lf_effect_manager_get_ready_spell(effects) == NULL)
		return FALSE;
	if (lf_input_was_pressed(game->input, "attack")) {
		g_autoptr(GError) error = NULL;

		if (!lf_effect_manager_cast_ready_spell(effects, &error))
			g_debug("game: cast: %s", error->message);
	}
	if (lf_session_get_melee(game->session) != NULL)
		lf_melee_set_attack_held(lf_session_get_melee(game->session), FALSE);
	return TRUE;
}

/*
 * game_actions:
 * The M3 input actions of a presented session, after the windows had
 * their turn: attack (held; vanilla gestures come from the mouse look),
 * ready-weapon, quicksave, quickload.  Failures go to the message line.
 */
static void
game_actions(LfGame *game)
{
	LfMelee *melee;
	LfSaveGame *save;

	/* M5: with a spell ready, attack releases it (DFU ActivateCenterObject);
	 * recast and abort act on the player's ready spell */
	melee = lf_session_get_melee(game->session);
	/* tab targeting: a click that selected a unit neither swings nor casts */
	if (lf_game_targeting_attack(game)) {
		if (melee != NULL)
			lf_melee_set_attack_held(melee, FALSE);
		melee = NULL;
	} else if (game_spell_actions(game))
		melee = NULL;
	if (melee != NULL) {
		lf_melee_set_attack_held(melee, game->captured && !game->paused &&
		                         lf_input_is_down(game->input, "attack"));
		if (lf_input_was_pressed(game->input, "ready-weapon"))
			lf_melee_toggle_ready(melee);
		/* M7: activating lowers a drawn bow without a shot (BowDrawback) */
		if (lf_input_was_pressed(game->input, "activate"))
			lf_melee_lower_bow(melee);
	}

	/* M8 (U8.6): the screenshot action (F11) */
	lf_game_frontend_actions(game);

	save = lf_session_get_save_game(game->session);
	if (save == NULL)
		return;
	if (lf_input_was_pressed(game->input, "quicksave")) {
		g_autoptr(GError) error = NULL;

		if (!lf_save_game_quicksave(save, &error)) {
			lf_session_post_message(game->session, "Quicksave failed.");
			report_optional("quicksave", error);
		}
	}
	if (lf_input_was_pressed(game->input, "quickload")) {
		g_autoptr(GError) error = NULL;

		if (!lf_save_game_quickload(save, &error)) {
			lf_session_post_message(game->session, "Quickload failed.");
			report_optional("quickload", error);
		}
	}
}

/* stable across frames; a counter would reshuffle when the pixel hash does */
static guint64
spin_sound_key(
	guint space,
	gint  x,
	gint  y,
	guint index
){
	return ((guint64)(space & 3u) << 60) |
	       ((guint64)((guint)(x + 8192) & 0xffffu) << 32) |
	       ((guint64)((guint)(y + 8192) & 0xffffu) << 16) |
	       (guint64)((index + 1u) & 0xffffu);
}

/* one scene's looping spinners, positions shifted by @origin (0 inside) */
static void
sustain_scene_spinners(
	LfGame       *game,
	LfScene      *scene,
	guint         space,
	gint          x,
	gint          y,
	const gfloat *origin
){
	guint n;
	guint i;

	if (scene == NULL || origin == NULL)
		return;
	n = lf_scene_get_spinner_count(scene);
	for (i = 0; i < n; i++) {
		gint clip;
		gfloat pos[3];
		gfloat mn;
		gfloat mx;
		gfloat roll;
		guint k;

		if (!lf_scene_get_spinner_sound(scene, i, &clip, pos, &mn, &mx, &roll))
			continue;
		for (k = 0; k < 3; k++)
			pos[k] += origin[k];
		(void)lf_sfx_loop_at(game->sfx, spin_sound_key(space, x, y, i), clip, pos,
		                     mn, mx, roll, 1.0f);
	}
}

/*
 * sustain_spinner_sounds:
 * Windmills of Daggerfall: each spinning part that named a clip keeps one
 * voice.  A session's game->scene is the empty features scene; the mills
 * stand in the loaded exterior pixel scenes (local positions plus the
 * pixel origin) or in the interior world scene.  lf_sfx_update() has
 * already run, so a voice that finished is free to start again.
 */
static void
sustain_spinner_sounds(LfGame *game)
{
	LfWorld *world;
	LfSpace space;
	gfloat origin[3];

	if (game->sfx == NULL)
		return;
	origin[0] = 0.0f;
	origin[1] = 0.0f;
	origin[2] = 0.0f;
	lf_sfx_loops_begin(game->sfx);
	world = game->session != NULL ? lf_session_get_world(game->session) : NULL;
	space = world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
	if (space == LF_SPACE_EXTERIOR && world != NULL &&
	    lf_world_get_overworld(world) != NULL) {
		LfOverworld *overworld;
		g_autoptr(GArray) pixels = NULL;
		guint i;

		overworld = lf_world_get_overworld(world);
		pixels = lf_overworld_list_pixels(overworld);
		for (i = 0; i < pixels->len; i++) {
			const LfMapPixel *pixel;
			LfScene *scene;
			gfloat pixel_origin[3];

			pixel = &g_array_index(pixels, LfMapPixel, i);
			scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
			if (scene == NULL ||
			    !lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y,
			                                        pixel_origin))
				continue;
			sustain_scene_spinners(game, scene, LF_GAME_SPIN_SPACE_EXTERIOR,
			                       pixel->x, pixel->y, pixel_origin);
		}
	} else if (world != NULL) {
		sustain_scene_spinners(game, lf_world_get_scene(world),
		                       LF_GAME_SPIN_SPACE_WORLD, 0, 0, origin);
	}
	lf_sfx_loops_end(game->sfx);
}

/*
 * present_m3:
 * Per presented frame after the session stepped: the weapon view
 * follows the melee state (first person only), the HUD bars the
 * player's vitals, the listener the camera.
 */
static void
present_m3(
	LfGame  *game,
	gdouble  delta
){
	LfPlayer *player;
	gfloat eye[3];
	gfloat target[3];
	gfloat forward[3];
	gfloat length;

	track_player(game);
	player = lf_session_get_player(game->session);

	if (game->weapon_view != NULL && lf_session_get_melee(game->session) != NULL) {
		/* M7: the Daedra's FLC covers the screen, the hands too */
		lf_weapon_view_set_visible(game->weapon_view,
			lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_FIRST_PERSON &&
			!lf_session_is_player_dead(game->session) &&
			!(game->ui != NULL && lf_ui_daedra_window_get_open(game->ui) != NULL));
		lf_weapon_view_update(game->weapon_view, lf_session_get_melee(game->session),
		                      (gfloat)delta,
		                      lf_player_motor_get_state(lf_session_get_player_motor(game->session)) !=
		                      LF_MOTOR_STATE_IDLE);
	}
	/* M14 (U14.5): decals, the first-person widgets */
	lf_game_present_uifx(game, delta);

	if (game->ui != NULL && player != NULL) {
		gfloat health;
		gfloat fatigue;
		gfloat magicka;

		lf_entity_get_vital_fractions(LF_ENTITY(player), &health, &fatigue, &magicka);
		lf_ui_hud_set_vitals(game->ui, health, fatigue, magicka);
	}

	if (game->sfx != NULL) {
		lf_camera_rig_get_eye(game->rig, eye);
		lf_camera_rig_get_target(game->rig, target);
		forward[0] = target[0] - eye[0];
		forward[1] = target[1] - eye[1];
		forward[2] = target[2] - eye[2];
		length = sqrtf(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
		if (length > 1e-6f) {
			forward[0] /= length;
			forward[1] /= length;
			forward[2] /= length;
			lf_sfx_set_listener(game->sfx, eye, forward);
		}
		lf_sfx_update(game->sfx);
		sustain_spinner_sounds(game);
	}
}

/*
 * setup_m3:
 * Window start-up: the weapon view, the sound effects (without
 * DAGGER.SND or an audio device the game is silent) and the built-in
 * windows (inventory, loot, pause, save/load, death).
 */
static void
setup_m3(LfGame *game)
{
	LfAssets *assets;

	assets = lf_session_get_assets(game->session);
	game->weapon_view = lf_weapon_view_new(game->config, assets);

	{
		g_autoptr(GError) error = NULL;

		game->sounds = lf_sound_library_new(lf_session_get_vfs(game->session), &error);
		/* no DAGGER.SND is a silent game, not a fault */
		if (game->sounds == NULL && g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			g_debug("game: sound effects: %s", error->message);
		} else if (game->sounds == NULL) {
			report_optional("sound effects", error);
		} else {
			gboolean sound;

			/* audio.enabled off (--no-sound): a silent LfSfx, no device */
			sound = TRUE;
			g_object_get(game->config, "audio-enabled", &sound, NULL);
			game->sfx = lf_sfx_new_full(game->config, game->sounds, sound);
			lf_sfx_attach_session(game->sfx, game->session);
		}
	}
	/* M14 (U14.6): Better Ambience's effects on the device mix and the
	 * sound beds' streams (both inert while their options are off) */
	if (game->sfx != NULL && lf_sfx_has_device(game->sfx)) {
		g_autoptr(GError) error = NULL;
		LfBetterAmbience *ambience;
		LfSoundBeds *beds;

		ambience = lf_better_ambience_get_for_session(game->session);
		if (ambience != NULL && !lf_better_ambience_attach_mix(ambience))
			g_debug("game: no effects on the audio mix");
		beds = lf_sound_beds_get_for_session(game->session);
		if (beds != NULL && !lf_sound_beds_start(beds, &error))
			report_optional("sound beds", error);
	}

	if (game->ui != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_ui_windows_install(game->ui, game->session, &error))
			report_optional("windows", error);
	}
	/* M8 (U8.6): the mods page's host, save thumbnails */
	lf_game_frontend_setup(game);
}

/* ------------------------------------------------------------------ */
/* M4: music, lighting, front end (wiring by the M4 contract, U4.0)     */

/*
 * setup_m4:
 * Window start-up: the music player (no SoundFont or MIDI.BSA: one
 * warning, the game stays without music) follows the session's song
 * manager.
 */
static void
setup_m4(LfGame *game)
{
	g_autoptr(GError) error = NULL;
	gboolean sound;

	/* audio.enabled off (--no-sound): the songs keep time, nothing is heard */
	sound = TRUE;
	g_object_get(game->config, "audio-enabled", &sound, NULL);
	game->music_player = lf_music_player_new_full(game->config, lf_session_get_vfs(game->session),
	                                              sound, &error);
	if (game->music_player != NULL) {
		lf_music_player_attach(game->music_player, lf_session_get_music(game->session),
		                       game->session);
	} else {
		g_warning("game: no music: %s", error->message);
	}
}

/* per presented frame: the synthesizer's stream */
static void
present_m4(
	LfGame  *game,
	gdouble  delta
){
	if (game->music_player != NULL)
		lf_music_player_update(game->music_player, delta);
}

/* window shutdown: the music stops, the lighting shader goes */
static void
shutdown_m4(LfGame *game)
{
	if (game->music_player != NULL) {
		lf_music_player_attach(game->music_player, NULL, NULL);
		lf_music_player_stop(game->music_player);
	}
	lf_lighting_release_gpu(lf_session_get_lighting(game->session));
	/* M5: missile and hand textures */
	if (lf_session_get_spell_cast(game->session) != NULL)
		lf_spell_cast_release_gpu(lf_session_get_spell_cast(game->session));
}

/* ------------------------------------------------------------------ */
/* Lanes (wired by the M6 contract): weather view, UI addons, automaps  */

/*
 * setup_lanes:
 * Window start-up: the weather on screen (M8 travel lane), the UI event
 * bridge and the UI addons (M10 lane: mods with a ui: section, from the
 * mod host's directories, then the bundled ones of
 * lf_ui_addon_host_add_bundled_search_paths(); none under --no-mods).
 * Addon failures are logged, never fatal.
 */
static void
setup_lanes(LfGame *game)
{
	g_auto(GStrv) paths = NULL;
	gboolean enabled;
	guint i;

	game->weather_view = lf_weather_view_new();
	if (game->ui == NULL)
		return;

	game->ui_events = lf_ui_event_bridge_new(game->ui, game->hooks);
	lf_ui_event_bridge_set_session(game->ui_events, game->session);

	g_object_get(game->config, "ui-addons-enabled", &enabled, NULL);
	if (game->mods == NULL || !enabled)
		return;
	game->addons = lf_ui_addon_host_new(game->ui, game->config, game->hooks);
	lf_ui_addon_host_set_session(game->addons, game->session);
	lf_ui_addon_host_set_game(game->addons, game);
	lf_ui_addon_host_attach_save_game(game->addons, lf_session_get_save_game(game->session));
	paths = lf_mod_host_get_search_paths(game->mods);
	for (i = 0; paths != NULL && paths[i] != NULL; i++)
		lf_ui_addon_host_add_search_path(game->addons, paths[i]);
	/* the addons that ship with the game (the example HUD), last */
	lf_ui_addon_host_add_bundled_search_paths(game->addons);
	{
		g_autoptr(GError) error = NULL;

		if (lf_ui_addon_host_discover(game->addons, &error) == 0 && error != NULL)
			g_message("ui addons: %s", error->message);
	}
	{
		g_autoptr(GError) error = NULL;

		if (!lf_ui_addon_host_load_all(game->addons, &error))
			g_message("ui addons: %s", error->message);
	}
}

/* per presented frame: the weather view follows the session's weather */
static void
present_lanes(
	LfGame  *game,
	gdouble  delta
){
	if (game->weather_view != NULL) {
		lf_weather_view_sync(game->weather_view, lf_session_get_weather(game->session),
		                     lf_world_get_space(lf_session_get_world(game->session)));
		lf_weather_view_update(game->weather_view, (gfloat)delta);
	}
	/* M14 (U14.2): the enhanced sky follows the session */
	lf_game_present_sky(game, delta);
	/* while a window holds the simulation, vitals do not change: one poll */
	if (game->ui_events != NULL && game->paused)
		lf_ui_event_bridge_poll(game->ui_events);
}

/* GPU data of the automap views while the context exists */
static void
release_automap_views(LfGame *game)
{
	static const gchar *const views[] = { "AutomapWindowView", "ExteriorAutomapWindowView" };
	guint i;

	if (game->ui == NULL)
		return;
	for (i = 0; i < G_N_ELEMENTS(views); i++) {
		LfUiFrame *frame;

		frame = lf_ui_manager_get_frame(game->ui, views[i]);
		if (frame != NULL && LF_IS_UI_AUTOMAP_VIEW(frame) &&
		    lf_ui_automap_view_get_renderer(LF_UI_AUTOMAP_VIEW(frame)) != NULL)
			lf_automap_renderer_release_gpu(
				lf_ui_automap_view_get_renderer(LF_UI_AUTOMAP_VIEW(frame)));
	}
}

/* window shutdown: addons write their variables before the UI goes */
static void
shutdown_lanes(LfGame *game)
{
	g_clear_object(&game->addons);
	g_clear_object(&game->ui_events);
	release_automap_views(game);
	lf_game_shutdown_sky(game);
	if (game->session != NULL && lf_session_get_npcs(game->session) != NULL)
		lf_npc_manager_release_gpu(lf_session_get_npcs(game->session));
	g_clear_object(&game->weather_view);
}

/* LfFrontEnd::game-started: upload the world, then play */
static void
on_front_end_game_started(
	LfFrontEnd *front_end,
	gpointer    user_data
){
	LfGame *game;

	(void)front_end;
	game = LF_GAME(user_data);
	if (game->window != NULL)
		lf_game_show_loading(game);
}

/* window shutdown: GPU data and voices go while the context exists */
static void
shutdown_m3(LfGame *game)
{
	if (game->weapon_view != NULL)
		lf_weapon_view_release_gpu(game->weapon_view);
	if (lf_session_get_entities(game->session) != NULL)
		lf_entity_manager_release_gpu(lf_session_get_entities(game->session));
	if (lf_session_get_loot(game->session) != NULL)
		lf_loot_system_release_gpu(lf_session_get_loot(game->session));
	if (lf_steeds_get_for_session(game->session) != NULL)
		lf_steeds_release_gpu(lf_steeds_get_for_session(game->session));
	/* M21 (U21.6) */
	if (lf_spirit_get_for_session(game->session) != NULL)
		lf_spirit_release_gpu(lf_spirit_get_for_session(game->session));
	/* M14 (U14.6): off the device before it closes */
	if (lf_better_ambience_get_for_session(game->session) != NULL)
		lf_better_ambience_detach_mix(lf_better_ambience_get_for_session(game->session));
	if (lf_sound_beds_get_for_session(game->session) != NULL)
		lf_sound_beds_stop(lf_sound_beds_get_for_session(game->session));
	/* M15 (U15.1) */
	lf_game_shutdown_sea(game);
	/* M15 (U15.3) */
	lf_game_shutdown_captain(game);
	/* M21 (U21.5): photo mode's targets and shaders */
	lf_game_shutdown_photo(game);
	if (game->sfx != NULL) {
		lf_sfx_stop_all(game->sfx);
		lf_sfx_attach_session(game->sfx, NULL);
	}
}

/* --- presenting a session --- */

/* the far plane: the overworld's view outside, the default inside */
static void
set_far_clip(LfGame *game)
{
	LfWorld *world;
	gfloat far_clip;

	if (game->window == NULL)
		return;
	far_clip = LF_GAME_FAR_CLIP;
	world = lf_session_get_world(game->session);
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_world_get_overworld(world) != NULL)
		/* M14 (U14.3): out to the horizon ring when it is on */
		far_clip = MAX(far_clip, lf_overworld_get_view_reach(lf_world_get_overworld(world)));
	lrg_game_3d_template_set_far_clip(LRG_GAME_3D_TEMPLATE(game->window), far_clip);
}

/* documented in lf-game-private.h */
gboolean
lf_game_upload_space(
	LfGame  *game,
	GError **error
){
	LfWorld *world;
	LfScene *scene;

	world = lf_session_get_world(game->session);
	scene = lf_world_get_scene(world);

	/* the inside scene left: its meshes go while the context lives */
	if (game->shown != NULL && game->shown != scene)
		g_clear_object(&game->shown);

	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		/* the overworld stays uploaded while inside, so only what was
		 * loaded since needs the GPU */
		if (!lf_overworld_upload(lf_world_get_overworld(world), error))
			return FALSE;
	} else if (scene != NULL && game->shown == NULL) {
		if (!lf_scene_upload(scene, error))
			return FALSE;
		game->shown = (LfScene *)g_object_ref(scene);
	}

	set_far_clip(game);
	game->transition_pending = FALSE;
	return TRUE;
}

/*
 * sync_rig:
 * The rig follows the session: look from the session (transitions and
 * scripts turn the player there), body at the motor's feet, eye at the
 * motor's height (crouching), with the first-person head bob of the
 * movement lane (LfHeadBobber, lf_game_head_bob_m7()).
 */
static void
sync_rig(
	LfGame  *game,
	gdouble  delta
){
	LfPlayerMotor *motor;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;
	gfloat eye;

	motor = lf_session_get_player_motor(game->session);
	lf_session_get_player_look(game->session, &yaw, &pitch);
	lf_camera_rig_set_look(game->rig, yaw, pitch);
	game->synced_look[0] = yaw;
	game->synced_look[1] = pitch;

	lf_player_motor_get_position(motor, feet);
	lf_camera_rig_set_player_position(game->rig, feet);

	eye = lf_player_motor_get_height(motor) - LF_PLAYER_MOTOR_EYE_OFFSET;
	eye += lf_game_head_bob_m7(game, delta);
	lf_camera_rig_set_eye_height(game->rig, eye);
}

/*
 * on_session_post_update:
 * Runs first among post-update handlers (lowest priority value), so the
 * features' handlers (the third-person body) already see this tick's
 * rig position.
 */
static gboolean
on_session_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGame *game;

	game = LF_GAME(user_data);
	sync_rig(game, lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	LfGame *game;

	(void)world;
	game = LF_GAME(user_data);
	game->transition_pending = TRUE;
	/* a new space starts the head bob at rest */
	if (game->bobber != NULL)
		lf_head_bobber_reset(game->bobber);

	if (game->ui != NULL) {
		g_autoptr(LfHookEvent) args = NULL;

		args = lf_hook_event_new(LF_HOOK_UI_EVENT);
		lf_hook_event_set_string(args, "space", lf_enum_to_nick(LF_TYPE_SPACE, (gint)space));
		lf_hook_event_set_string(args, "previous", lf_enum_to_nick(LF_TYPE_SPACE, (gint)previous));
		lf_ui_manager_fire_event(game->ui, "SPACE_CHANGED", args);
	}
}

/* a floating origin shift moves the free camera and the features' flats */
static void
on_origin_shifted(
	LfWorld  *world,
	gfloat    x,
	gfloat    y,
	gfloat    z,
	gpointer  user_data
){
	LfGame *game;
	gfloat offset[3];
	guint i;

	(void)world;
	game = LF_GAME(user_data);
	offset[0] = x;
	offset[1] = y;
	offset[2] = z;
	lf_camera_rig_translate(game->rig, offset);
	for (i = 0; i < lf_scene_get_flat_count(game->scene); i++) {
		gfloat flat[3];

		if (!lf_scene_get_flat(game->scene, i, NULL, NULL, flat))
			continue;
		flat[0] += offset[0];
		flat[1] += offset[1];
		flat[2] += offset[2];
		lf_scene_set_flat_position(game->scene, i, flat);
	}
}

/*
 * sneak_conflicts_with_zoom:
 * G7: the zoom modifier (controls.camera-zoom-modifier, Ctrl by default)
 * and the sneak key are the same physical key by default (LeftControl):
 * a zoom must not also be a sneak.  TRUE when a key bound to "sneak" is
 * the modifier's.
 */
static gboolean
sneak_conflicts_with_zoom(LfGame *game)
{
	const gchar * const *keys;
	gint modifier;
	guint i;

	modifier = LF_ZOOM_MODIFIER_CTRL;
	g_object_get(game->config, "controls-camera-zoom-modifier", &modifier, NULL);
	keys = lf_config_get_binding(game->config, "sneak");
	for (i = 0; keys != NULL && keys[i] != NULL; i++) {
		if ((modifier == LF_ZOOM_MODIFIER_CTRL &&
		     (g_ascii_strcasecmp(keys[i], "LeftControl") == 0 || g_ascii_strcasecmp(keys[i], "RightControl") == 0)) ||
		    (modifier == LF_ZOOM_MODIFIER_ALT &&
		     (g_ascii_strcasecmp(keys[i], "LeftAlt") == 0 || g_ascii_strcasecmp(keys[i], "RightAlt") == 0)) ||
		    (modifier == LF_ZOOM_MODIFIER_SHIFT &&
		     (g_ascii_strcasecmp(keys[i], "LeftShift") == 0 || g_ascii_strcasecmp(keys[i], "RightShift") == 0)))
			return TRUE;
	}
	return FALSE;
}

/*
 * sneak_frame:
 * The sneak intent of this frame: whether sneaking is held (or toggled
 * on), after the toggle's change.  Normally the key's state.
 * When the sneak key is also the zoom modifier, a hold counts as a sneak
 * only once the key has been held LF_SNEAK_GRACE seconds without a
 * wheel notch (Ctrl and the wheel is a zoom, never a sneak: the hold is
 * dropped for good until the key is let go), and the toggle changes on
 * release instead of on the press (a zoom never toggles it).
 */
#define LF_SNEAK_GRACE (0.18f)

static gboolean
sneak_frame(
	LfGame   *game,
	gboolean  toggle
){
	gboolean conflict;
	gboolean down;

	conflict = sneak_conflicts_with_zoom(game);
	down = lf_input_is_down(game->input, "sneak");
	if (!conflict) {
		game->sneak_hold = 0.0f;
		game->sneak_zoomed = FALSE;
		if (toggle && lf_input_was_pressed(game->input, "sneak"))
			game->sneaking = !game->sneaking;
		return toggle ? game->sneaking : down;
	}

	/* --- the conflicting key: wheel notches while held make the hold a zoom --- */
	if (down) {
		game->sneak_hold += game->frame_delta;
		if (grl_input_get_mouse_wheel_move() != 0.0f)
			game->sneak_zoomed = TRUE;
	} else {
		if (toggle && game->sneak_hold > 0.0f && !game->sneak_zoomed)
			game->sneaking = !game->sneaking;
		game->sneak_hold = 0.0f;
		game->sneak_zoomed = FALSE;
	}
	if (toggle)
		return game->sneaking;
	return down && !game->sneak_zoomed && game->sneak_hold >= LF_SNEAK_GRACE;
}

/*
 * session_input:
 * This frame's devices as session input: movement intent (nothing in
 * the free camera, which the rig moves itself), sneak (held, or toggled
 * with controls.toggle-sneak), activation and its mode keys.
 */
static void
session_input(LfGame *game)
{
	LfMotorInput input;
	LfActivation *activation;
	gboolean toggle;
	gboolean sneaking;
	gfloat yaw;
	gfloat pitch;

	memset(&input, 0, sizeof(input));
	g_object_get(game->config, "controls-toggle-sneak", &toggle, NULL);
	sneaking = sneak_frame(game, toggle);

	if (lf_camera_rig_get_mode(game->rig) != LF_CAMERA_MODE_FREE) {
		/* M7: auto-run, slide and the left stick are in the frame */
		input.forward = game->frame_controls.forward;
		input.right = game->frame_controls.right;
		input.up = game->frame_controls.up;
		input.run = game->frame_controls.run;
		input.sneak = sneaking;
		input.crouch = lf_input_is_down(game->input, "crouch");
		input.jump = lf_input_was_pressed(game->input, "jump");
		/* M10: Jump held catches a lip in the air (parkour) */
		input.jump_held = lf_input_is_down(game->input, "jump");
		/* M14 (U14.7): the headset's movement stick */
		lf_game_vr_motor_input(game, &input);
	}
	/*
	 * The rig holds the look sync_rig() gave it plus this frame's mouse
	 * look.  When something else turned the player since that sync (a
	 * script's lf.player.look / face / approach, which run after the
	 * sync in post-update or in draw-hud), the session's look is the
	 * truth: the rig adopts it and keeps only this frame's mouse delta,
	 * otherwise the rig's stale look would overwrite the turn.
	 */
	{
		gfloat session_yaw;
		gfloat session_pitch;

		lf_session_get_player_look(game->session, &session_yaw, &session_pitch);
		if (session_yaw != game->synced_look[0] || session_pitch != game->synced_look[1]) {
			lf_camera_rig_get_look(game->rig, &yaw, &pitch);
			lf_camera_rig_set_look(game->rig, session_yaw + (yaw - game->synced_look[0]),
			                       session_pitch + (pitch - game->synced_look[1]));
			game->synced_look[0] = session_yaw;
			game->synced_look[1] = session_pitch;
		}
	}
	lf_camera_rig_get_look(game->rig, &yaw, &pitch);
	input.yaw = yaw;
	lf_session_set_player_input(game->session, &input);
	lf_session_set_player_look(game->session, yaw, pitch);

	activation = lf_session_get_activation(game->session);
	if (lf_input_was_pressed(game->input, "mode-steal"))
		lf_activation_set_mode(activation, LF_ACTIVATION_MODE_STEAL);
	if (lf_input_was_pressed(game->input, "mode-grab"))
		lf_activation_set_mode(activation, LF_ACTIVATION_MODE_GRAB);
	if (lf_input_was_pressed(game->input, "mode-info"))
		lf_activation_set_mode(activation, LF_ACTIVATION_MODE_INFO);
	if (lf_input_was_pressed(game->input, "mode-talk"))
		lf_activation_set_mode(activation, LF_ACTIVATION_MODE_TALK);
	if (lf_input_was_pressed(game->input, "activate")) {
		g_autoptr(GError) error = NULL;

		if (!lf_session_activate(game->session, NULL, &error))
			report_optional("activate", error);
	}
}

/*
 * update_session:
 * One presented frame: a quit requested from the session closes the
 * window; otherwise input into the session, the session's ticks
 * (pre-update ... post-update, where the rig follows the motor), the
 * free camera, and the transition state when the space changed.
 */
static void
update_session(
	LfGame  *game,
	gdouble  delta
){
	LfRigInput still;

	/* a script (lf.test.quit) or a failed --script ends the window too */
	if (lf_session_get_quit_requested(game->session, NULL)) {
		lrg_game_template_quit(LRG_GAME_TEMPLATE(game->window));
		return;
	}

	/* M22: results of worker threads (a realm connection's handshake)
	 * complete on the default main context, which nothing else iterates
	 * unless a toolkit (libdecor's GTK plugin) happens to */
	lf_game_dispatch_main_context();

	/* M14 (U14.7): the headset turns the camera before the input reads it */
	lf_game_vr_frame(game, delta);
	if (lf_game_photo_active(game)) {
		/* M21 (U21.5): the player stands still; the keys are the photo camera's */
		lf_game_photo_session_input(game);
	} else {
		session_input(game);
		game_actions(game);
		lf_game_vr_actions(game);
	}

	/* a built-in window (inventory, pause, save/load, death) holds the
	 * simulation, as classic Daggerfall pauses behind its windows */
	game->paused = game->ui != NULL && lf_ui_windows_any_open(game->ui);
	/* M7: a cinematic holds the simulation while it plays */
	if (lf_game_present_m7(game, delta))
		game->paused = TRUE;
	/* M21 (U21.5): photo mode holds the world while it frames the shot */
	if (lf_game_photo_frozen(game))
		game->paused = TRUE;
	if (!game->paused)
		lf_session_step(game->session, delta);
	present_m3(game, delta);
	present_m4(game, delta);
	present_lanes(game, delta);

	/* the rig moves only the free camera; the body is the motor's */
	memset(&still, 0, sizeof(still));
	if (lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_FREE) {
		still.forward = game->frame_controls.forward;
		still.right = game->frame_controls.right;
		still.up = game->frame_controls.up;
		still.run = game->frame_controls.run;
	}
	lf_camera_rig_update(game->rig, &still, (gfloat)delta);
	sync_rig(game, 0.0);

	if (game->ui != NULL)
		lf_ui_manager_update(game->ui, delta);

	if (game->transition_pending)
		lrg_game_template_replace_state(LRG_GAME_TEMPLATE(game->window),
		                                lf_transition_state_new(game));
}

/* --- world state --- */

static void
lf_world_state_enter(LrgGameState *state)
{
	LfWorldState *self;
	g_autoptr(LfHookEvent) ready = NULL;

	self = LF_WORLD_STATE(state);
	self->game->loading = FALSE;
	self->game->world_ready = TRUE;

	/* once: transitions come back here without a new world */
	if (self->game->ready_emitted)
		return;
	self->game->ready_emitted = TRUE;

	ready = lf_hook_event_new(LF_HOOK_WORLD_READY);
	lf_hook_event_set_string(ready, "title", self->game->title);
	lf_hook_event_set_object(ready, "game", G_OBJECT(self->game));
	if (self->game->session != NULL)
		lf_hook_event_set_object(ready, "session", G_OBJECT(self->game->session));
	lf_hook_bus_emit(self->game->hooks, ready);

	if (self->game->ui != NULL)
		lf_ui_manager_fire_event(self->game->ui, "PLAYER_ENTERING_WORLD", NULL);
}

static void
lf_world_state_draw(LrgGameState *state)
{
	LfWorldState *self;
	gfloat eye[3];

	self = LF_WORLD_STATE(state);
	lf_camera_rig_get_eye(self->game->rig, eye);
	/* M10 (U10.2): the travel view draws from its lifted camera */
	{
		gfloat target[3];

		(void)lf_game_travel_camera(self->game, eye, target);
	}
	lf_game_draw_world_scene(self->game, eye);
}

/*
 * lf_game_draw_world_scene:
 * The world pass from @eye inside the current camera (matrices set):
 * the desktop view's, and in a headset each eye's (M14, U14.7).
 */
void
lf_game_draw_world_scene(
	LfGame       *game,
	const gfloat *eye_in
){
	gfloat eye[3];

	/* the passes below take a writable eye */
	memcpy(eye, eye_in, sizeof(eye));

	/* M14 (U14.7): the hooks and the world look's frame once per frame,
	 * not once per eye */
	if (!game->vr_eye_pass) {
		lf_hook_bus_emit_simple(game->hooks, LF_HOOK_PRE_DRAW);
		/* M14 (U14.3): the world look's frame (sun, sky, heat haze) */
		lf_game_world_look_prepare(game);
	}
	if (game->overworld != NULL)
		lf_overworld_draw(game->overworld, eye);
	if (game->session != NULL) {
		LfWorld *world;

		/* the session world's space: overworld outside, scene inside */
		world = lf_session_get_world(game->session);
		/* M4: everything of the world draws lit (U4.6) */
		lf_perf_begin(LF_PERF_LIGHTING);
		lf_lighting_begin_draw(lf_session_get_lighting(game->session), eye);
		lf_perf_end(LF_PERF_LIGHTING);
		/* gaps G8 (U14.3): the shaded sea waits until the actors are in the
		 * frame it captures (below, still inside the lighting) */
		if (lf_game_get_world_look(game) != NULL)
			lf_world_look_set_water_deferred(lf_game_get_world_look(game),
			                                 lf_world_get_space(world) == LF_SPACE_EXTERIOR);
		if (lf_world_get_space(world) == LF_SPACE_EXTERIOR)
			lf_overworld_draw(lf_world_get_overworld(world), eye);
		else if (game->shown != NULL)
			lf_scene_draw(game->shown, eye);

		/* M3: enemies, corpses and treasure piles */
		lf_perf_begin(LF_PERF_ACTORS);
		if (lf_session_get_entities(game->session) != NULL)
			lf_entity_manager_draw(lf_session_get_entities(game->session),
			                       lf_session_get_assets(game->session), eye);
		if (lf_session_get_loot(game->session) != NULL)
			lf_loot_system_draw(lf_session_get_loot(game->session),
			                    lf_session_get_assets(game->session), eye);
		/* M6: the people of the space (U6.3) */
		if (lf_session_get_npcs(game->session) != NULL)
			lf_npc_manager_draw(lf_session_get_npcs(game->session),
			                    lf_session_get_assets(game->session), eye);
		/* M13 (U13.6): the parties on the roads near the player */
		lf_game_draw_world_living(game, eye);
		/* gaps G8: the travel view's impostors of the far places */
		lf_game_draw_world_travel(game, eye);
		/* M5: missiles, trails, impacts (U5.3) */
		if (lf_session_get_spell_cast(game->session) != NULL)
			lf_spell_cast_draw(lf_session_get_spell_cast(game->session),
			                   lf_session_get_assets(game->session), eye);
		/* M10 (U10.3): the horses and wagons outside; gaps G8: inside the
		 * lighting (the horses are lit) and before the water, so the sea
		 * and the rivers reflect them */
		if (lf_steeds_get_for_session(game->session) != NULL) {
			gfloat yaw;

			lf_camera_rig_get_look(game->rig, &yaw, NULL);
			lf_steeds_set_rider_view(lf_steeds_get_for_session(game->session),
			                         lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_THIRD_PERSON,
			                         yaw);
		}
		if (lf_steeds_get_for_session(game->session) != NULL)
			lf_steeds_draw(lf_steeds_get_for_session(game->session),
			               lf_session_get_assets(game->session), eye,
			               game->vr_eye_pass ? 0.0 :
			               lf_session_get_fixed_dt(game->session) > 0.0 ?
			               lf_session_get_fixed_dt(game->session) : 1.0 / 60.0);
		lf_perf_end(LF_PERF_ACTORS);
		/* gaps G8 (U14.3): the shaded sea, now that the monsters, the people,
		 * the loot, the missiles and the steeds are in the frame it captures */
		if (lf_game_get_world_look(game) != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR &&
		    lf_world_get_overworld(world) != NULL)
			(void)lf_world_look_draw_water(lf_game_get_world_look(game),
			                               lf_world_get_overworld(world), eye);
		lf_lighting_end_draw(lf_session_get_lighting(game->session));
		/* M15 (U15.1): the ships and harbours, before the sea's surface */
		lf_game_draw_world_sea(game, eye);
		/* M15 (U15.3): the posts, the merchantman, the rigging, the islands */
		lf_game_draw_world_captain(game, eye);
		/* M19 (U19.4): the sea serpent */
		lf_game_draw_world_bigcontent(game, eye);
		/* tab targeting: the rings under the target and the focus */
		if (!lf_game_photo_hud_hidden(game))
			lf_game_draw_world_targeting(game, eye);
		/* pack gaps: mod prefabs' smoke, after the opaque world and the
		 * sea, before the water surfaces, rain and snow.  The tint is the
		 * ambient (daylight already in it) and a share of the fog. */
		{
			LfLighting *lighting;
			gfloat tint[3];

			lighting = lf_session_get_lighting(game->session);
			if (lighting != NULL)
				lf_lighting_get_unlit_tint(lighting, tint);
			else {
				tint[0] = 1.0f;
				tint[1] = 1.0f;
				tint[2] = 1.0f;
			}
			if (lf_world_get_space(world) == LF_SPACE_EXTERIOR &&
			    lf_world_get_overworld(world) != NULL) {
				lf_overworld_set_particle_light(lf_world_get_overworld(world), tint);
				lf_overworld_draw_particles(lf_world_get_overworld(world), eye);
			} else if (game->shown != NULL) {
				lf_scene_set_particle_light(game->shown, tint);
				lf_scene_draw_particles(game->shown, eye);
			}
		}
		/* M7 contract: water surfaces, rain and snow (translucent, last) */
		lf_game_draw_world_m7(game, eye);
		/* M8 (U8.2): the quest waypoint's beacon of light; (U8.8) the
		 * chosen map pin's beacon.  M21 (U21.5): guidance is HUD, and photo
		 * mode hides the HUD */
		if (!lf_game_photo_hud_hidden(game)) {
			lf_game_draw_world_m8(game, eye);
			lf_game_draw_world_look(game, eye);
		}
		/* M13 (U13.9): items lying in the world */
		lf_game_draw_world_activities(game, eye);
		/* M11 (U11.1): the loot beams; (U11.5) the impact sprays */
		lf_game_draw_world_m11(game, eye);
		/* M13 (U13.1): the gather nodes */
		lf_game_draw_world_m13(game, eye);
		/* M13 (U13.4): the Oblivion gate's portal, the sigil stone */
		lf_game_draw_world_gates(game, eye);
		/* M13 (U13.7): the campfires */
		lf_game_draw_world_survival(game, eye);
		/* G9 (U12.5): the placed delve board and delve stone */
		lf_game_draw_world_m12(game, eye);
		/* M14 (U14.4): the player's Morrowind body in third person */
		lf_game_draw_world_mw(game, eye);
		/* M14 (U14.5): the blood decals */
		lf_game_draw_world_uifx(game, eye);
	}
	lf_scene_draw(game->scene, eye);
	if (!game->vr_eye_pass)
		lf_hook_bus_emit_simple(game->hooks, LF_HOOK_POST_DRAW);
}

/* the world moves in the window's pre_update; nothing per state */
static void
lf_world_state_update(
	LrgGameState *state,
	gdouble       delta
){
	(void)state;
	(void)delta;
}

static void
lf_world_state_class_init(LfWorldStateClass *klass)
{
	LrgGameStateClass *state_class;

	state_class = LRG_GAME_STATE_CLASS(klass);
	state_class->enter = lf_world_state_enter;
	state_class->draw = lf_world_state_draw;
	state_class->update = lf_world_state_update;
	state_class->exit = lf_game_state_noop;
}

static void
lf_world_state_init(LfWorldState *self)
{
	self->game = NULL;
}

/* --- loading state --- */

/*
 * The loading state lets one frame with the "Loading" text reach the
 * screen, then uploads the scene (which blocks) and switches to the
 * world state.
 */
static void
lf_loading_state_update(
	LrgGameState *state,
	gdouble       delta
){
	LfLoadingState *self;
	g_autoptr(GError) error = NULL;

	(void)delta;
	self = LF_LOADING_STATE(state);
	/* M4: the front end's fallback new game failed before the window */
	if (self->game->upload_error != NULL) {
		lrg_game_template_quit(LRG_GAME_TEMPLATE(self->game->window));
		return;
	}
	if (++self->frames < 2)
		return;

	/* a session: its world's current space (built by the new game) */
	if (self->game->session != NULL) {
		sync_rig(self->game, 0.0);
		if (!lf_game_upload_space(self->game, &error) ||
		    !lf_scene_upload(self->game->scene, &error)) {
			lf_game_fail(self->game, error->message);
			return;
		}
		lf_game_show_world(self->game);
		return;
	}

	/* the overworld: whole view distance now, behind the loading text */
	if (self->game->overworld != NULL) {
		update_overworld(self->game, 0.0);
		lf_overworld_load_pending(self->game->overworld);
		if (!lf_overworld_upload(self->game->overworld, &error)) {
			self->game->upload_error = g_strdup(error->message);
			lrg_game_template_quit(LRG_GAME_TEMPLATE(self->game->window));
			return;
		}
	}

	if (!lf_scene_upload(self->game->scene, &error)) {
		self->game->upload_error = g_strdup(error->message);
		lrg_game_template_quit(LRG_GAME_TEMPLATE(self->game->window));
		return;
	}

	lf_game_show_world(self->game);
}

static void
lf_loading_state_class_init(LfLoadingStateClass *klass)
{
	LrgGameStateClass *state_class;

	/* the window's draw_ui shows the loading text; nothing in 3D */
	state_class = LRG_GAME_STATE_CLASS(klass);
	state_class->update = lf_loading_state_update;
	state_class->enter = lf_game_state_noop;
	state_class->exit = lf_game_state_noop;
	state_class->draw = lf_game_state_noop;
}

static void
lf_loading_state_init(LfLoadingState *self)
{
	self->frames = 0;
}

/* --- the window (template subclass) --- */

static LrgGameState *
lf_game_window_create_initial_state(LrgGameTemplate *template)
{
	LfGameWindow *self;
	LfLoadingState *loading;

	self = LF_GAME_WINDOW(template);

	/* M4: the front end's menus (intro, title, creation) come first */
	if (lf_game_front_end_active(self->game)) {
		self->game->loading = FALSE;
		return lf_front_end_state_new(self->game, self->game->front_end);
	}
	loading = (LfLoadingState *)g_object_new(LF_TYPE_LOADING_STATE, NULL);
	loading->game = self->game;
	self->game->loading = TRUE;
	return LRG_GAME_STATE(loading);
}

static void
lf_game_window_configure(LrgGameTemplate *template)
{
	LfGameWindow *self;
	LrgGame3DTemplate *t3d;
	gdouble fov;

	self = LF_GAME_WINDOW(template);
	t3d = LRG_GAME_3D_TEMPLATE(template);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->configure(template);

	/* title and size are set in lf_game_run(): the standalone host
	 * creates the window before configure runs */
	g_object_get(self->game->config, "video-fov", &fov, NULL);
	lrg_game_3d_template_set_fov(t3d, (gfloat)fov);
	lrg_game_3d_template_set_near_clip(t3d, LF_GAME_NEAR_CLIP);
	/* the overworld's far plane reaches the edge of the loaded terrain */
	if (self->game->overworld != NULL)
		lrg_game_3d_template_set_far_clip(t3d, MAX(LF_GAME_FAR_CLIP,
		                                           lf_overworld_get_draw_distance(self->game->overworld)));
	else
		lrg_game_3d_template_set_far_clip(t3d, LF_GAME_FAR_CLIP);
	if (self->game->session != NULL)
		set_far_clip(self->game);
}

/* frames of mouse movement ignored after locking: the first deltas carry
 * the jump from wherever the pointer was to the lock position */
#define LF_GAME_MOUSE_SETTLE_FRAMES (2)

/* deltas beyond this (pixels per frame) are glitches, not looking */
#define LF_GAME_MOUSE_MAX_DELTA (400.0f)

/*
 * set_capture:
 * Locks or releases the pointer through the template's mouse look,
 * which grabs the game's own window only (never an embedding host's).
 */
static void
set_capture(
	LfGameWindow *self,
	gboolean      capture
){
	self->game->captured = capture;
	self->game->mouse_settle = LF_GAME_MOUSE_SETTLE_FRAMES;
	lrg_game_3d_template_set_mouse_look_enabled(LRG_GAME_3D_TEMPLATE(self), capture);
}

/* M21 (U21.5): photo mode gives the pointer to its panel and takes it back */
void
lf_game_set_capture(
	LfGame   *game,
	gboolean  capture
){
	if (game->window == NULL)
		return;
	set_capture(game->window, capture);
}

static void
lf_game_window_post_startup(LrgGameTemplate *template)
{
	LfGameWindow *self;
	g_autoptr(LrgCamera3D) camera = NULL;

	self = LF_GAME_WINDOW(template);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->post_startup(template);

	camera = lrg_camera3d_new();
	lrg_game_3d_template_set_camera(LRG_GAME_3D_TEMPLATE(template), camera);

	/*
	 * Escape belongs to the game (freeing the pointer, the pause menu,
	 * stepping back in character creation), not to raylib's exit key,
	 * which InitWindow sets to Escape and which would close the window
	 * on any press.  Quitting goes through the menus, the window's close
	 * button, or Escape in a viewer without windows (pre_update).
	 */
	grl_input_set_exit_key(GRL_KEY_NULL);

	/* M16 (U16.4): multibox.window-x / -y place the window (a
	 * --multibox launch tiles its clients); -1 leaves it to the system */
	{
		gint window_x;
		gint window_y;
		LrgWindow *window;

		g_object_get(self->game->config, "multibox-window-x", &window_x,
		             "multibox-window-y", &window_y, NULL);
		window = lrg_game_template_get_window(template);
		if (window_x >= 0 && window_y >= 0 && LRG_IS_GRL_WINDOW(window) &&
		    lrg_grl_window_get_grl_window(LRG_GRL_WINDOW(window)) != NULL)
			grl_window_set_position(lrg_grl_window_get_grl_window(LRG_GRL_WINDOW(window)),
			                        window_x, window_y);
	}

	/* M22 (U22.3): a box of a --multibox launch connects to its launcher */
	lf_game_setup_boxes(self->game);

	/* features add flats and hooks before the loading state uploads */
	self->game->features = lf_feature_activate_all(self->game, self->game->config);

	/* the UI skin needs the graphics context for its fonts and art;
	 * without one the frames still work, nothing draws */
	if (self->game->ui != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_ui_manager_load_skin(self->game->ui, lf_session_get_assets(self->game->session), &error))
			report_optional("UI skin", error);
	}
	if (self->game->session != NULL)
		setup_m3(self->game);
	if (self->game->session != NULL)
		setup_m4(self->game);
	if (self->game->session != NULL) {
		setup_lanes(self->game);
		lf_game_setup_m7(self->game);
	}

	/* the front end's menus want the pointer */
	set_capture(self, !lf_game_front_end_active(self->game));

	/* M14 (U14.7): video.vr / --vr: the headset binds to this context */
	lf_game_setup_vr(self->game);
	/* gaps (G10): the parkour's camera feel and sounds */
	lf_game_setup_parkour_feel(self->game);
}

static void
lf_game_window_shutdown(LrgGameTemplate *template)
{
	LfGameWindow *self;

	self = LF_GAME_WINDOW(template);
	if (self->game->features != NULL) {
		lf_feature_deactivate_all(self->game, self->game->features);
		g_clear_pointer(&self->game->features, g_ptr_array_unref);
	}
	/* M22 (U22.3): the box channel closes with the window */
	lf_game_shutdown_boxes(self->game);
	/* GPU data goes while the window (and its context) still exists */
	lf_game_shutdown_vr(self->game);
	lf_game_shutdown_parkour_feel(self->game);
	g_clear_object(&self->game->retro_target);
	g_clear_object(&self->game->ui_stretch_target);
	g_clear_object(&self->game->colour_grade);
	lf_game_look_shutdown(self->game);
	if (self->game->overworld != NULL)
		lf_overworld_release_gpu(self->game->overworld);
	if (self->game->session != NULL) {
		LfOverworld *overworld;

		overworld = lf_world_get_overworld(lf_session_get_world(self->game->session));
		if (overworld != NULL)
			lf_overworld_release_gpu(overworld);
		g_clear_object(&self->game->shown);
		lf_game_shutdown_m7(self->game);
		lf_game_shutdown_mw(self->game);
		shutdown_lanes(self->game);
		shutdown_m3(self->game);
		shutdown_m4(self->game);
	}
	if (self->game->ui != NULL && lf_ui_manager_get_skin(self->game->ui) != NULL)
		lf_ui_skin_release_gpu(lf_ui_manager_get_skin(self->game->ui));
	set_capture(self, FALSE);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->shutdown(template);
}

/*
 * lf_game_window_on_mouse_look:
 * The template reports pointer movement while the mouse is captured;
 * it turns the rig (right turns right, up looks up).  Deltas right
 * after capturing, and implausibly large ones, are dropped.
 */
static void
lf_game_window_on_mouse_look(
	LrgGame3DTemplate *template,
	gfloat             delta_x,
	gfloat             delta_y
){
	LfGame *game;
	gdouble sensitivity;
	gboolean invert;

	game = LF_GAME_WINDOW(template)->game;
	if (!game->world_ready || !game->captured || game->mouse_settle > 0)
		return;
	if (fabsf(delta_x) > LF_GAME_MOUSE_MAX_DELTA || fabsf(delta_y) > LF_GAME_MOUSE_MAX_DELTA)
		return;
	/* M8 (U8.4): the open mode wheel takes the mouse */
	if (lf_game_mouse_look_m8(game, delta_x, delta_y))
		return;

	/* M3: a vanilla swing gesture (attack held, weapon drawn) moves the
	 * weapon, not the view (Daggerfall Unity's WeaponManager) */
	if (game->session != NULL && lf_session_get_melee(game->session) != NULL &&
	    lf_input_is_down(game->input, "attack") &&
	    lf_melee_is_ready(lf_session_get_melee(game->session))) {
		gint mode;
		gint width;
		gint height;

		g_object_get(game->config, "controls-weapon-swing-mode", &mode, NULL);
		if (mode == LF_WEAPON_SWING_MODE_VANILLA) {
			lrg_game_template_get_window_size(LRG_GAME_TEMPLATE(template), &width, &height);
			lf_melee_add_gesture(lf_session_get_melee(game->session), delta_x, delta_y,
			                     (gfloat)MAX(width, height));
			return;
		}
	}

	g_object_get(game->config,
	             "camera-mouse-sensitivity", &sensitivity,
	             "camera-invert-y", &invert,
	             NULL);

	/* M7: through the smoother (controls.mouse-smoothing); pre_update
	 * applies it to the rig after the input poll */
	lf_controls_add_mouse_look(&game->controls, -delta_x * (gfloat)sensitivity,
	                           (invert ? delta_y : -delta_y) * (gfloat)sensitivity);
}

/* a window that loses focus gives the pointer back */
static void
lf_game_window_on_focus_lost(LrgGameTemplate *template)
{
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->on_focus_lost(template);
	if (LF_GAME_WINDOW(template)->game->captured)
		set_capture(LF_GAME_WINDOW(template), FALSE);
}

/*
 * apply_controls:
 * M7 acceptance: computes this frame's LfControlsFrame (none while a
 * window is open), turns the rig by the key and stick look and the
 * smoothed mouse look, levels it on center-view, and hands the
 * switch-hand key to the melee.
 */
static void
apply_controls(
	LfGame *game,
	gfloat  delta
){
	gdouble smoothing;
	gfloat mouse_yaw;
	gfloat mouse_pitch;
	gfloat yaw;
	gfloat pitch;

	/* M21 (U21.5): the keys, sticks and mouse fly the photo camera, not the player */
	if (lf_game_photo_active(game)) {
		lf_game_photo_controls(game, delta);
		return;
	}
	if (game->ui != NULL && lf_ui_windows_any_open(game->ui)) {
		memset(&game->frame_controls, 0, sizeof(game->frame_controls));
		lf_controls_clear_mouse_look(&game->controls);
		return;
	}
	lf_controls_frame(&game->controls, game->input, game->config, delta, &game->frame_controls);

	g_object_get(game->config, "controls-mouse-smoothing", &smoothing, NULL);
	lf_controls_take_mouse_look(&game->controls, smoothing, delta, &mouse_yaw, &mouse_pitch);
	if (game->frame_controls.turn != 0.0f || game->frame_controls.pitch != 0.0f ||
	    mouse_yaw != 0.0f || mouse_pitch != 0.0f || game->frame_controls.center) {
		lf_camera_rig_get_look(game->rig, &yaw, &pitch);
		yaw += game->frame_controls.turn + mouse_yaw;
		pitch += game->frame_controls.pitch + mouse_pitch;
		if (game->frame_controls.center)
			pitch = 0.0f;
		lf_camera_rig_set_look(game->rig, yaw, pitch);
	}

	if (game->session != NULL && lf_session_get_melee(game->session) != NULL &&
	    lf_input_was_pressed(game->input, "switch-hand"))
		lf_melee_switch_hand(lf_session_get_melee(game->session));
}

void
lf_game_set_script_pointer(
	LfGame   *self,
	gboolean  active,
	gfloat    x,
	gfloat    y
){
	g_return_if_fail(LF_IS_GAME(self));

	self->script_pointer = active;
	self->script_pointer_at[0] = x;
	self->script_pointer_at[1] = y;
}

/*
 * route_ui_input:
 * While the pointer is free (not captured for mouse look), the pointer
 * and Escape go to the UI first (docs/ui/00_index.org).  Returns TRUE
 * when a frame consumed this frame's click or key, which then does not
 * reach the game (no re-capture, no quit).
 */
gboolean
lf_game_route_ui_input(LfGame *game)
{
	gfloat x;
	gfloat y;
	gboolean consumed;

	if (game->ui == NULL || game->captured)
		return FALSE;

	x = (gfloat)grl_input_get_mouse_x();
	y = (gfloat)grl_input_get_mouse_y();
	consumed = FALSE;

	/* M21 (U21.1): the d-pad moves the focus ring, the bumpers cycle tabs */
	lf_game_pad_nav_input(game, x, y);

	/*
	 * M7: the gamepad's UI pointer (DFU's controller cursor): the left
	 * stick moves it from where the mouse is, ui-click / ui-right-click
	 * / ui-middle-click press its buttons and ui-back is Escape; the
	 * mouse takes over again when it moves.
	 */
	{
		gint width;
		gint height;

		width = height = 0;
		if (game->window != NULL)
			lrg_game_template_get_window_size(LRG_GAME_TEMPLATE(game->window), &width, &height);
		game->pad_pointer = lf_controls_pointer(&game->controls, game->input, game->config,
		                                        game->frame_delta, x, y, width, height, &x, &y);
		game->pad_pointer_at[0] = x;
		game->pad_pointer_at[1] = y;
		/* gaps (U14.8): from here on the UI's own pixels (the pointer
		 * itself is drawn on the window) */
		lf_game_ui_map_pointer(game, &x, &y);
		/* M21 (U21.1): a focus ring hands the UI the focused frame's centre */
		lf_game_pad_nav_pointer(game, &x, &y);
		/* M8 (U8.3): the pointer snaps onto a near action bar button
		 * (only what the UI sees: the pointer itself keeps moving) */
		lf_game_assist_pointer_m8(game, &x, &y);
	}
	/* M21 (U21.3): a script's pointer (lf.ui.hover) replaces both (it is
	 * in the UI's own pixels already) */
	if (game->script_pointer) {
		x = game->script_pointer_at[0];
		y = game->script_pointer_at[1];
	}

	lf_ui_manager_pointer_move(game->ui, x, y);
	if (grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT))
		consumed |= lf_ui_manager_pointer_button(game->ui, 0, TRUE, x, y);
	if (grl_input_is_mouse_button_released(GRL_MOUSE_BUTTON_LEFT))
		consumed |= lf_ui_manager_pointer_button(game->ui, 0, FALSE, x, y);
	{
		static const gchar *const pad_clicks[] = { "ui-click", "ui-right-click", "ui-middle-click" };
		guint b;

		/* presses and releases of the pad's buttons, as the mouse's */
		for (b = 0; b < G_N_ELEMENTS(pad_clicks); b++) {
			gboolean down;
			guint bit;

			down = lf_input_is_down(game->input, pad_clicks[b]);
			bit = 1u << b;
			if (down && (game->pad_clicks_down & bit) == 0)
				consumed |= lf_ui_manager_pointer_button(game->ui, (gint)b, TRUE, x, y);
			else if (!down && (game->pad_clicks_down & bit) != 0)
				consumed |= lf_ui_manager_pointer_button(game->ui, (gint)b, FALSE, x, y);
			if (down)
				game->pad_clicks_down |= bit;
			else
				game->pad_clicks_down &= ~bit;
		}
	}
	/* (M21: ui-back with a window open closes it in lf_game_pad_nav_input()) */
	if ((lf_input_was_pressed(game->input, "pause") ||
	     (lf_input_was_pressed(game->input, "ui-back") && !lf_ui_windows_any_open(game->ui))) &&
	    lf_ui_manager_get_focus(game->ui) != NULL)
		consumed |= lf_ui_manager_key(game->ui, "Escape", TRUE);

	/*
	 * Text entry: while a frame has keyboard focus (the save window's
	 * name field) typed characters, Backspace and Enter go to it, and
	 * the game's own bindings (the inventory key) do not see them.
	 */
	if (lf_ui_manager_get_focus(game->ui) != NULL) {
		gint c;

		while ((c = grl_input_get_char_pressed()) > 0) {
			gchar text[8];
			gint length;

			if (!g_unichar_validate((gunichar)c) || !g_unichar_isprint((gunichar)c))
				continue;
			length = g_unichar_to_utf8((gunichar)c, text);
			text[length] = '\0';
			lf_ui_manager_key(game->ui, text, TRUE);
			consumed = TRUE;
		}
		if (grl_input_is_key_pressed(GRL_KEY_BACKSPACE)) {
			lf_ui_manager_key(game->ui, "Backspace", TRUE);
			consumed = TRUE;
		}
		if (grl_input_is_key_pressed(GRL_KEY_ENTER) || grl_input_is_key_pressed(GRL_KEY_KP_ENTER)) {
			lf_ui_manager_key(game->ui, "Enter", TRUE);
			consumed = TRUE;
		}
		/* M8 lane: the map windows pan, zoom and switch with these */
		{
			static const struct {
				gint         key;
				const gchar *name;
			} keys[] = {
				{ GRL_KEY_UP, "Up" }, { GRL_KEY_DOWN, "Down" }, { GRL_KEY_LEFT, "Left" },
				{ GRL_KEY_RIGHT, "Right" }, { GRL_KEY_PAGE_UP, "PageUp" },
				{ GRL_KEY_PAGE_DOWN, "PageDown" }, { GRL_KEY_HOME, "Home" },
				{ GRL_KEY_TAB, "Tab" }
			};
			guint i;

			for (i = 0; i < G_N_ELEMENTS(keys); i++) {
				if (grl_input_is_key_pressed((GrlKey)keys[i].key)) {
					lf_ui_manager_key(game->ui, keys[i].name, TRUE);
					consumed = TRUE;
				}
			}
		}
	}

	/* M10 lane: "key:<name>" bindings of UI addons (the game's own
	 * actions still see the key; bound actions go through input-action) */
	if (game->addons != NULL) {
		gint code;

		while ((code = (gint)grl_input_get_key_pressed()) > 0) {
			g_autofree gchar *name = NULL;

			name = lf_input_key_name(code);
			if (name != NULL)
				lf_ui_addon_host_handle_key(game->addons, name, TRUE);
		}
	}
	return consumed;
}

/* V: off, then enemies, then enemies and friendlies, then off again.
 * The mode is the config option for this session.  A value written in
 * the configuration is what the next launch reads. */
static void
cycle_nameplates(LfGame *game)
{
	LfNameplateMode mode;
	const gchar *text;

	if (game->config == NULL)
		return;
	g_object_get(game->config, "ui-nameplates", &mode, NULL);
	mode = lf_nameplate_mode_next(mode);
	g_object_set(game->config, "ui-nameplates", mode, NULL);
	switch (mode) {
	case LF_NAMEPLATE_MODE_ENEMIES:
		text = LF_TR("Nameplates: enemies.");
		break;
	case LF_NAMEPLATE_MODE_ALL:
		text = LF_TR("Nameplates: enemies and friendlies.");
		break;
	case LF_NAMEPLATE_MODE_OFF:
	default:
		text = LF_TR("Nameplates off.");
		break;
	}
	if (game->session != NULL)
		lf_session_post_message(game->session, text);
}

static void
lf_game_window_pre_update_body(
	LrgGameTemplate *template,
	gdouble          delta
){
	LfGameWindow *self;
	LfGame *game;
	LrgCamera3D *camera;
	LfRigInput move;
	LfAssets *assets;
	gfloat eye[3];
	gfloat target[3];
	gboolean ui_consumed;
	gboolean travel_click;

	travel_click = FALSE;
	self = LF_GAME_WINDOW(template);
	game = self->game;
	game->frame_delta = (gfloat)delta;

	/* one budget for the whole frame: scene updates run once per map
	 * pixel, and the loading state's upload runs after this */
	if (game->session != NULL) {
		assets = lf_session_get_assets(game->session);
		if (assets != NULL)
			lf_assets_texture_stream_tick(assets);
	}

	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->pre_update(template, delta);

	/* M21 (U21.1): the controller watch and the pad's window mode, before the input poll */
	lf_game_pad_frame(game);

	/* M4: the front end's menus get input and the UI; the world waits */
	if (lf_game_front_end_active(game)) {
		lf_input_poll(game->input);
		lf_game_route_ui_input(game);
		/* M14 (U14.7): the controller points at the menus' panel */
		lf_game_vr_frame(game, delta);
		lf_game_vr_actions(game);
		/* M8 (U8.6): screenshots of the menus too; console lines run */
		lf_game_frontend_actions(game);
		lf_game_frontend_update_menus(game, delta);
		/* before the HUD's updates, so a root built after attach (the
		 * example HUD) or shown again does not run or draw this frame */
		if (game->front_end != NULL)
			lf_front_end_conceal_hud(game->front_end);
		if (game->ui != NULL)
			lf_ui_manager_update(game->ui, delta);
		if (lf_session_get_quit_requested(game->session, NULL))
			lrg_game_template_quit(template);
		return;
	}
	if (!game->world_ready)
		return;

	/* a session emits pre-update and post-update in its own ticks */
	if (game->session == NULL)
		emit_with_double(game->hooks, LF_HOOK_PRE_UPDATE, "delta", delta);

	/* the template already applied this frame's mouse look */
	if (game->mouse_settle > 0)
		game->mouse_settle--;

	lf_input_poll(game->input);

	/* G7: any key at all, bound or not, stops the macros */
	if (game->session != NULL && lf_input_was_raw_pressed(game->input)) {
		LfMacroRunner *runner;

		runner = lf_macro_runner_get_for_session(game->session);
		if (runner != NULL)
			lf_macro_runner_cancel_on_input(runner, "raw-key");
	}

	/* M21 (U21.5): photo mode takes the keys and the pointer while it is
	 * entered; the action that enters it is read here too */
	if (lf_game_input_photo(game, delta))
		goto photo_frame;

	/* Escape frees the pointer first; with the pointer free it opens the
	 * pause menu (M3 windows) or, without the windows, quits.  A click
	 * into the window locks the pointer again. */
	/* M8 (U8.3): the key binding window takes the key it waits for */
	ui_consumed = lf_game_capture_keys_m8(game);
	ui_consumed |= lf_game_route_ui_input(game);
	if (game->ui != NULL && !ui_consumed) {
		if (lf_input_was_pressed(game->input, "inventory"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "inventory");
		/* M4: the character sheet and the rest window */
		if (lf_input_was_pressed(game->input, "character-sheet"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "character-sheet");
		if (lf_input_was_pressed(game->input, "rest") &&
		    lf_seat_rest_key_allowed(game->session))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "rest");
		/* M5: the spellbook and the use magic item window */
		if (lf_input_was_pressed(game->input, "cast-spell"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "cast-spell");
		if (lf_input_was_pressed(game->input, "spellbook"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "spellbook");
		if (lf_input_was_pressed(game->input, "use-magic-item"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "use-magic-item");
		/* M5 integration: the crafting stations, refused unless
		 * debug.spellmaker-anywhere (the guilds come with M6) */
		if (lf_input_was_pressed(game->input, "spellmaker"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "spellmaker");
		if (lf_input_was_pressed(game->input, "potion-maker"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "potion-maker");
		if (lf_input_was_pressed(game->input, "item-maker"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "item-maker");
		/* V cycles plates over heads.  M is the map: the local map, then
		 * the world map, then closed.  travel-map stays unbound unless
		 * the player binds it.  M6: the quest journal (L) */
		if (lf_input_was_pressed(game->input, "nameplates")) {
			cycle_nameplates(game);
			ui_consumed = TRUE;
		}
		if (lf_input_was_pressed(game->input, "travel-map"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "travel-map");
		if (lf_input_was_pressed(game->input, "automap"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "automap");
		/* M10 (U10.1): the map window and the held map (unbound) */
		if (lf_input_was_pressed(game->input, "map"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "map");
		if (lf_input_was_pressed(game->input, "held-map"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "held-map");
		if (lf_input_was_pressed(game->input, "quest-journal"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "quest-journal");
		/* M8 (U8.2): the quest log (J) */
		if (lf_input_was_pressed(game->input, "quest-log"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "quest-log");
		/* M8 (U8.3): the macro window (O) and the key bindings (K) */
		if (lf_input_was_pressed(game->input, "macros"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "macros");
		if (lf_input_was_pressed(game->input, "keybindings"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "keybindings");
		/* M8 (U8.4): the HUD layout editor (End) */
		if (lf_input_was_pressed(game->input, "hud-layout"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "hud-layout");
		/* M8 (U8.5): the skills tracker, reputation and achievements */
		if (lf_input_was_pressed(game->input, "skills"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "skills");
		if (lf_input_was_pressed(game->input, "reputation"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "reputation");
		if (lf_input_was_pressed(game->input, "achievements"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "achievements");
		/* G9: the perks window (unbound by default) */
		if (lf_input_was_pressed(game->input, "perks"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "perks");
		/* M13 (U13.8): the law page */
		if (lf_input_was_pressed(game->input, "law"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "law");
		/* gaps (G10, U13.7): the survival page */
		if (lf_input_was_pressed(game->input, "survival-pack"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "survival-pack");
		/* M8 (U8.6): the developer console (Grave, with debug.console) */
		if (lf_input_was_pressed(game->input, "console"))
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "console");
		if (lf_input_was_pressed(game->input, "pause") && !game->captured)
			ui_consumed |= lf_ui_windows_handle_action(game->ui, "pause");
		/* windows want the pointer */
		if (game->captured && lf_ui_windows_any_open(game->ui))
			set_capture(self, FALSE);
	}
	/* M23 (U23.4): chalk is unbound and runs with or without the windows.
	 * Sitting with rest.sit-menu, or one of Rosy's beds, opens the rest
	 * window once.  The organ clip is played flat when a device is open. */
	if (game->session != NULL) {
		g_autoptr(GBytes) organ = NULL;
		g_autofree gchar *organ_type = NULL;
		gfloat organ_volume;

		if (lf_input_was_pressed(game->input, "chalk-place"))
			lf_chalk_place(game->session, NULL);
		if (lf_input_was_pressed(game->input, "chalk-remove"))
			lf_chalk_remove(game->session);
		if (game->ui != NULL &&
		    (lf_seat_take_rest_menu(game->session) ||
		     lf_rosy_take_rest_window(game->session)))
			lf_ui_windows_handle_action(game->ui, "rest");
		organ_volume = 0.0f;
		if (lf_rosy_take_organ(game->session, &organ, &organ_type, &organ_volume) &&
		    game->sfx != NULL)
			(void)lf_sfx_play_bytes(game->sfx, "rosy-organ", organ_type, organ, organ_volume);
	}
	/* M10 (U10.2): the autopilot's and the travel view's keys; the
	 * view lets the mouse go and takes its clicks */
	if (lf_game_input_travel(game, ui_consumed, &travel_click) && game->captured)
		set_capture(self, FALSE);
	if (lf_input_was_pressed(game->input, "pause")) {
		/* tab targeting: Escape clears the target first */
		if (game->captured && lf_game_targeting_escape(game)) {
			/* the target is gone; the pointer stays */
		} else if (game->captured) {
			set_capture(self, FALSE);
		} else if (!ui_consumed) {
			lrg_game_template_quit(template);
			return;
		}
	} else if (!game->captured && !ui_consumed && !travel_click &&
	           grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT) &&
	           lf_game_targeting_pointer_click(game)) {
		/* tab targeting: the unit under the free pointer is the target
		 * (a click no window took); the pointer stays free */
	} else if (!game->captured && !ui_consumed && !travel_click &&
	           !(game->ui != NULL && lf_ui_windows_any_open(game->ui)) &&
	           grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT)) {
		set_capture(self, TRUE);
	}
	if (lf_input_was_pressed(game->input, "toggle-camera"))
		lf_camera_rig_toggle_person(game->rig);
	if (lf_input_was_pressed(game->input, "toggle-free-camera"))
		lf_camera_rig_toggle_free(game->rig);

	/* M8 (U8.3): the action bars' keys and the rest of their input */
	lf_game_input_m8(game, ui_consumed);
	/* M8 (U8.8): the map pin and sense pulse keys */
	lf_game_input_look(game, ui_consumed);
	lf_game_input_m11(game, ui_consumed);
	/* M12 (U12.5): the delve board key */
	lf_game_input_m12(game, ui_consumed);
	lf_game_input_m13(game, ui_consumed);
	lf_game_input_world_quests(game, ui_consumed);
	lf_game_input_estate(game, ui_consumed);
	/* M13 (U13.7): eat or drink, make camp, light a campfire */
	lf_game_input_survival(game, ui_consumed);
	/* M13 (U13.9): the activities' windows, epitaphs and key */
	lf_game_input_activities(game, ui_consumed);
	/* M15 (U15.1): the sailing keys (unbound by default) */
	lf_game_input_sea(game, ui_consumed);
	/* M15 (U15.3): the ship-cabin key (unbound by default) */
	lf_game_input_captain(game, ui_consumed);
	/* M19 (U19.4): the harpoon key (unbound by default) */
	lf_game_input_bigcontent(game, ui_consumed);
	/* M21 (U21.2): the collections and transmog keys (unbound by default) */
	lf_game_input_transmog(game, ui_consumed);
	/* tab targeting: Tab, the focus and auto-attack keys */
	lf_game_input_targeting(game, ui_consumed);

photo_frame:
	/*
	 * M7: this frame's controls (auto-run, slide, key look, the sticks)
	 * and the smoothed mouse look.  While a window is open the keys and
	 * sticks belong to it (Home, Insert and Delete pan the maps), so
	 * nothing moves or turns.
	 */
	apply_controls(game, (gfloat)delta);
	move.forward = game->frame_controls.forward;
	move.right = game->frame_controls.right;
	move.up = game->frame_controls.up;
	move.run = game->frame_controls.run;
	move.jump = lf_input_was_pressed(game->input, "jump");

	if (game->session != NULL) {
		update_session(game, delta);
		/* M14 (U14.4): the Morrowind bodies follow the player */
		lf_game_update_mw(game, delta);
		camera = lrg_game_3d_template_get_camera(LRG_GAME_3D_TEMPLATE(template));
		lf_camera_rig_get_eye(game->rig, eye);
		lf_camera_rig_get_target(game->rig, target);
		/* M10 (U10.2): the travel view lifts the camera */
		(void)lf_game_travel_camera(game, eye, target);
		lrg_camera3d_set_position_xyz(camera, eye[0], eye[1], eye[2]);
		lrg_camera3d_set_target_xyz(camera, target[0], target[1], target[2]);
		/* M21 (U21.5): the photo camera is the view while photo mode is entered */
		if (lf_game_photo_active(game))
			lf_game_photo_camera(game, camera);
		lf_scene_update(game->scene, (gfloat)delta);
		return;
	}

	lf_camera_rig_update(game->rig, &move, (gfloat)delta);
	if (game->overworld != NULL)
		update_overworld(game, delta);

	camera = lrg_game_3d_template_get_camera(LRG_GAME_3D_TEMPLATE(template));
	lf_camera_rig_get_eye(game->rig, eye);
	lf_camera_rig_get_target(game->rig, target);
	lrg_camera3d_set_position_xyz(camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz(camera, target[0], target[1], target[2]);

	lf_scene_update(game->scene, (gfloat)delta);
	emit_with_double(game->hooks, LF_HOOK_POST_UPDATE, "delta", delta);
}

/* one frame starts here: the frame timing (LIBREFALL_PERF_LOG) marks it
 * and times the update; see docs/world/performance.org */
static void
lf_game_window_pre_update(
	LrgGameTemplate *template,
	gdouble          delta
){
	lf_perf_frame_mark();
	lf_perf_begin(LF_PERF_UPDATE);
	lf_game_window_pre_update_body(template, delta);
	/* M22 (U22.3): the box channel, after this frame's input poll */
	lf_game_boxes_frame(LF_GAME_WINDOW(template)->game);
	lf_perf_end(LF_PERF_UPDATE);
}

/*
 * take_screenshot:
 * Writes the frame drawn so far to the pending screenshot path.  raylib
 * queues 2D and 3D draws in a render batch that is only flushed when
 * the buffers swap, after draw_ui returns, and reading the framebuffer
 * does not flush it.  grl_draw_end_scissor_mode() is graylib's public
 * flush (EndScissorMode() draws the active batch, then disables the
 * scissor test, which no frame uses at this point), so the capture holds
 * every draw of the frame.  Failures are kept for
 * lf_game_get_screenshot_error() and logged; the game goes on.
 */
static void
take_screenshot(LfGame *game)
{
	g_autoptr(LrgScreenshot) shot = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *dir = NULL;

	path = (gchar *)g_steal_pointer(&game->screenshot_path);
	grl_draw_end_scissor_mode();

	dir = g_path_get_dirname(path);
	if (g_mkdir_with_parents(dir, 0755) != 0) {
		game->screenshot_error = g_strdup_printf("%s: cannot create the directory: %s", path,
		                                         g_strerror(errno));
	} else {
		shot = lrg_screenshot_capture(&error);
		if (shot == NULL || !lrg_screenshot_save_png(shot, path, &error))
			game->screenshot_error = g_strdup_printf("%s: %s", path, error->message);
	}
	if (game->screenshot_error != NULL) {
		g_warning("screenshot %s", game->screenshot_error);
		return;
	}
	g_message("screenshot %s (%dx%d)", path, lrg_screenshot_get_width(shot),
	          lrg_screenshot_get_height(shot));
}

/*
 * emit_draw_hud:
 * The draw-hud hook of one drawn frame ("width", "height", and
 * "front-end": TRUE while the intro, title or character creation is
 * shown instead of the world).  Skipped without handlers.
 */
/*
 * view_target_size:
 * The 3D pass's render texture, if any: video.retro-mode's 200 or 400
 * rows (M7 acceptance, DFU RetroRenderingMode, point sampled), else
 * video.render-scale's fraction (U8.6, smooth), else the window's own
 * size while a colour grade (U8.8) or an M14 filter is on; with
 * video.aspect-correct a 4:3 view (M14, lf_game_look_view_frame()).
 * FALSE: straight to the window.
 */
static gboolean
view_target_size(
	LfGame   *game,
	gint      width,
	gint      height,
	gint     *out_width,
	gint     *out_height,
	gboolean *out_point
){
	LfViewFrame frame;

	if (!lf_game_look_view_frame(game, width, height, &frame))
		return FALSE;
	*out_width = frame.target_width;
	*out_height = frame.target_height;
	*out_point = frame.point;
	return TRUE;
}

/*
 * lf_game_window_pre_draw:
 * With video.retro-mode the 3D pass (sky, world, effects) draws into a
 * low-resolution render texture; draw_ui scales it up with point
 * sampling before the HUD, which stays at the window's resolution.
 */
static void
lf_game_window_pre_draw(LrgGameTemplate *template)
{
	LfGame *game;
	gint width;
	gint height;
	gint rw;
	gint rh;
	gboolean point;

	game = LF_GAME_WINDOW(template)->game;
	game->retro_active = FALSE;
	lrg_game_template_get_window_size(template, &width, &height);
	/* M14 (U14.1): the shadow passes, before any 3D target is bound (the
	 * 3D target keeps the window's aspect) */
	lf_game_draw_shadows(game, width, height);
	if (game->world_ready && !game->loading && !lf_game_front_end_active(game) &&
	    view_target_size(game, width, height, &rw, &rh, &point)) {
		if (game->retro_target != NULL && (grl_render_texture_get_width(game->retro_target) != rw ||
		                                   grl_render_texture_get_height(game->retro_target) != rh ||
		                                   game->retro_point != point))
			g_clear_object(&game->retro_target);
		if (game->retro_target == NULL) {
			/* retro mode keeps its pixels; the render scale is smoothed */
			game->retro_target = grl_render_texture_new(rw, rh);
			game->retro_point = point;
			if (game->retro_target != NULL && grl_render_texture_is_valid(game->retro_target))
				grl_texture_set_filter(grl_render_texture_get_texture(game->retro_target),
				                       point ? GRL_TEXTURE_FILTER_POINT : GRL_TEXTURE_FILTER_BILINEAR);
		}
		if (game->retro_target != NULL && grl_render_texture_is_valid(game->retro_target)) {
			GrlColor *clear;
			g_autoptr(GrlColor) black = NULL;

			/* M21 (U21.5): with the photo's depth of field on the scene
			 * draws into a target whose depth can be read instead */
			if (!lf_game_photo_begin_scene(game, rw, rh))
				grl_render_texture_begin(game->retro_target);
			clear = lrg_game_template_get_background_color(template);
			if (clear == NULL) {
				black = grl_color_new(0, 0, 0, 255);
				clear = black;
			}
			grl_draw_clear_background(clear);
			game->retro_active = TRUE;
		}
	} else if (game->retro_target != NULL && !game->world_ready) {
		g_clear_object(&game->retro_target);
	}
	/* M14 (U14.8): a stretched retro view (video.aspect-correct) keeps
	 * the window's 4:3 shape in its projection */
	lrg_camera3d_set_aspect(lrg_game_3d_template_get_camera(LRG_GAME_3D_TEMPLATE(template)),
	                        game->retro_active ? lf_game_look_get_camera_aspect(game) : 0.0f);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->pre_draw(template);
}

/*
 * end_retro:
 * Called first in the UI pass (the 3D camera has ended): the
 * low-resolution 3D view is drawn over the whole window, flipped (render
 * textures are stored bottom up) and point sampled.
 */
static void
end_retro(
	LfGame *game,
	gint    width,
	gint    height
){
	GrlTexture *texture;
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlColor white;

	if (!game->retro_active)
		return;
	game->retro_active = FALSE;
	/* M21 (U21.5): the depth of field's pass, or the plain end */
	lf_game_photo_end_scene(game, game->retro_target);
	texture = grl_render_texture_get_texture(game->retro_target);
	src.x = 0.0f;
	src.y = 0.0f;
	src.width = (gfloat)grl_render_texture_get_width(game->retro_target);
	src.height = -(gfloat)grl_render_texture_get_height(game->retro_target);
	/* M14 (U14.8): video.aspect-correct's 4:3 rectangle, black bars */
	if (lf_game_look_get_view_rect(game, width, height, &dst) &&
	    (dst.width < (gfloat)width || dst.height < (gfloat)height)) {
		g_autoptr(GrlColor) bars = grl_color_new(0, 0, 0, 255);
		gint right;
		gint bottom;

		right = (gint)(dst.x + dst.width);
		bottom = (gint)(dst.y + dst.height);
		grl_draw_rectangle(0, 0, width, (gint)dst.y, bars);
		grl_draw_rectangle(0, bottom, width, height - bottom, bars);
		grl_draw_rectangle(0, 0, (gint)dst.x, height, bars);
		grl_draw_rectangle(right, 0, width - right, height, bars);
	}
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = 255;
	white.g = 255;
	white.b = 255;
	white.a = 255;
	/* M21 (U21.5): a requested photo is this frame's view, saved */
	if (lf_game_photo_capture_view(game, texture, &src, &dst, width, height))
		return;
	/* U8.8: through the colour grade (plain when it is the identity) */
	if (!lf_game_look_draw_view(game, texture, &src, &dst))
		grl_draw_texture_pro(texture, &src, &dst, &origin, 0.0f, &white);
}

/* M7: the gamepad's UI pointer, a small arrow, when the pad has it */
static void
draw_pad_pointer(LfGame *game)
{
	GrlColor fill;
	GrlColor edge;
	gint x;
	gint y;
	gint i;

	if (!game->pad_pointer || game->captured)
		return;
	x = (gint)game->pad_pointer_at[0];
	y = (gint)game->pad_pointer_at[1];
	fill.r = 255;
	fill.g = 255;
	fill.b = 255;
	fill.a = 255;
	edge.r = 0;
	edge.g = 0;
	edge.b = 0;
	edge.a = 255;
	/* an arrow head: rows of growing width, outlined */
	for (i = 0; i < 12; i++)
		grl_draw_line(x, y + i, x + i / 2, y + i, &fill);
	grl_draw_line(x, y, x, y + 12, &edge);
	grl_draw_line(x, y, x + 6, y + 12, &edge);
	grl_draw_line(x, y + 12, x + 6, y + 12, &edge);
}

/*
 * update_system_cursor:
 * Gaps (G10).  Hides the operating system's pointer while the large one is
 * drawn (a11y.hide-system-cursor, on by default) and shows it again as soon
 * as it is not (the option off, high contrast off, the mouse captured).
 */
static void
update_system_cursor(
	LfGame   *game,
	gboolean  large_pointer
){
	gboolean wanted;

	wanted = FALSE;
	if (large_pointer)
		g_object_get(game->config, "a11y-hide-system-cursor", &wanted, NULL);
	if (wanted && !game->cursor_hidden && !IsCursorHidden()) {
		HideCursor();
		game->cursor_hidden = TRUE;
	} else if (!wanted && game->cursor_hidden) {
		ShowCursor();
		game->cursor_hidden = FALSE;
	}
}

/*
 * M14 (U14.8): under a11y.high-contrast a large yellow arrow, outlined in
 * black, at the free pointer (the pad's, else the mouse's; the system
 * cursor's tip sits on its tip), scaled with the window's height.
 */
static void
draw_access_pointer(
	LfGame *game,
	gint    height
){
	GrlVector2 a;
	GrlVector2 b;
	GrlVector2 c;
	GrlColor fill;
	GrlColor edge;
	gfloat size;
	gfloat x;
	gfloat y;

	if (game->captured || !lf_a11y_get_high_contrast(game->config)) {
		update_system_cursor(game, FALSE);
		return;
	}
	/* gaps (G10): a11y.hide-system-cursor: one pointer only */
	update_system_cursor(game, TRUE);
	if (game->pad_pointer) {
		x = game->pad_pointer_at[0];
		y = game->pad_pointer_at[1];
	} else {
		x = (gfloat)grl_input_get_mouse_x();
		y = (gfloat)grl_input_get_mouse_y();
	}
	size = MAX((gfloat)LF_A11Y_CURSOR_SIZE * (gfloat)height / 1080.0f, 28.0f);
	edge.r = 0;
	edge.g = 0;
	edge.b = 0;
	edge.a = 255;
	fill.r = 255;
	fill.g = 230;
	fill.b = 40;
	fill.a = 255;
	/* the outline: the same arrow, a little larger, behind */
	a.x = x - 2.0f;
	a.y = y - 3.0f;
	b.x = x - 2.0f;
	b.y = y + size + 3.0f;
	c.x = x + size * 0.72f + 3.0f;
	c.y = y + size * 0.72f + 1.0f;
	grl_draw_triangle(&a, &b, &c, &edge);
	a.x = x;
	a.y = y;
	b.x = x;
	b.y = y + size;
	c.x = x + size * 0.72f;
	c.y = y + size * 0.72f;
	grl_draw_triangle(&a, &b, &c, &fill);
}

static void
emit_draw_hud(
	LfGame   *game,
	gint      width,
	gint      height,
	gboolean  front_end
){
	g_autoptr(LfHookEvent) hud = NULL;

	if (game->hooks == NULL || lf_hook_bus_get_handler_count(game->hooks, LF_HOOK_DRAW_HUD) == 0)
		return;
	hud = lf_hook_event_new(LF_HOOK_DRAW_HUD);
	lf_hook_event_set_int(hud, "width", width);
	lf_hook_event_set_int(hud, "height", height);
	lf_hook_event_set_boolean(hud, "front-end", front_end);
	/* M21 (U21.5): photo mode still ticks the scripts (windowed checks
	 * run from this hook) but a mod that draws should not while the HUD
	 * is hidden */
	lf_hook_event_set_boolean(hud, "photo", lf_game_photo_active(game));
	lf_hook_event_set_boolean(hud, "hud-hidden", lf_game_photo_hud_hidden(game));
	lf_hook_bus_emit(game->hooks, hud);
}

/*
 * ui_stretch_rect:
 * Gaps (G10, U14.8): with video.aspect-correct and
 * video.aspect-correct-ui the HUD and the windows are laid out on a
 * canvas 1.2 times wider than tall per pixel and shown in the view's
 * 4:3 rectangle, so the classic art's pixels are 1.2 tall as on a 1990s
 * monitor.  Fills the rectangle (window pixels) and the UI's own size;
 * FALSE when the UI draws straight to the window.
 */
static gboolean
ui_stretch_rect(
	LfGame *game,
	gint    width,
	gint    height,
	gfloat *rect,
	gint   *ui_width,
	gint   *ui_height
){
	LfViewFrame frame;
	gboolean aspect;
	gboolean ui;

	if (game->config == NULL || width <= 0 || height <= 0)
		return FALSE;
	aspect = FALSE;
	ui = FALSE;
	g_object_get(game->config, "video-aspect-correct", &aspect, "video-aspect-correct-ui", &ui, NULL);
	if (!aspect || !ui)
		return FALSE;
	(void)lf_a11y_get_view_frame(TRUE, LF_RETRO_MODE_OFF, 1.0, width, height, &frame);
	rect[0] = frame.x;
	rect[1] = frame.y;
	rect[2] = frame.width;
	rect[3] = frame.height;
	*ui_width = MAX((gint)(frame.width + 0.5f), 1);
	*ui_height = MAX((gint)(frame.height / LF_GAME_UI_PIXEL_ASPECT + 0.5f), 1);
	return TRUE;
}

/*
 * lf_game_ui_map_pointer:
 * Gaps (G10, U14.8): a window position to the stretched UI's own
 * pixels (the inverse of its blit); unchanged when the UI is not
 * stretched.  Outside the 4:3 rectangle the point lands off the canvas.
 */
void
lf_game_ui_map_pointer(
	LfGame *game,
	gfloat *x,
	gfloat *y
){
	if (!game->ui_stretched || game->ui_stretch_rect[2] <= 0.0f)
		return;
	*x = *x - game->ui_stretch_rect[0];
	*y = (*y - game->ui_stretch_rect[1]) / LF_GAME_UI_PIXEL_ASPECT;
}

/*
 * hands_stretch_begin / _end:
 * Gaps (G10, U14.8): under video.aspect-correct-ui the first-person
 * weapon and hands go into the view's 4:3 rectangle with the UI's 1.2
 * tall pixels too: drawn for a screen of the rectangle's width and
 * 1/1.2 of its height, translated and scaled by the current matrix.
 * Returns whether a matrix was pushed; @width and @height become the
 * size to draw for.
 */
static gboolean
hands_stretch_begin(
	LfGame *game,
	gint   *width,
	gint   *height
){
	gfloat rect[4];
	gint uw;
	gint uh;

	if (!ui_stretch_rect(game, *width, *height, rect, &uw, &uh))
		return FALSE;
	rlDrawRenderBatchActive();
	rlPushMatrix();
	rlTranslatef(rect[0], rect[1], 0.0f);
	rlScalef(rect[2] / (gfloat)uw, rect[3] / (gfloat)uh, 1.0f);
	*width = uw;
	*height = uh;
	return TRUE;
}

static void
hands_stretch_end(gboolean pushed)
{
	if (!pushed)
		return;
	rlDrawRenderBatchActive();
	rlPopMatrix();
}

/* lays out and draws the HUD and windows, stretched (above) or straight */
static void
draw_ui_frames(
	LfGame *game,
	gint    width,
	gint    height
){
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlColor white;
	gfloat rect[4];
	gint uw;
	gint uh;

	if (!ui_stretch_rect(game, width, height, rect, &uw, &uh)) {
		game->ui_stretched = FALSE;
		g_clear_object(&game->ui_stretch_target);
		lf_ui_manager_layout(game->ui, width, height);
		lf_ui_manager_draw(game->ui, width, height);
		return;
	}
	if (game->ui_stretch_target != NULL && (grl_render_texture_get_width(game->ui_stretch_target) != uw ||
	                                        grl_render_texture_get_height(game->ui_stretch_target) != uh))
		g_clear_object(&game->ui_stretch_target);
	if (game->ui_stretch_target == NULL) {
		game->ui_stretch_target = grl_render_texture_new(uw, uh);
		if (game->ui_stretch_target != NULL && grl_render_texture_is_valid(game->ui_stretch_target))
			grl_texture_set_filter(grl_render_texture_get_texture(game->ui_stretch_target),
			                       GRL_TEXTURE_FILTER_POINT);
	}
	if (game->ui_stretch_target == NULL || !grl_render_texture_is_valid(game->ui_stretch_target)) {
		game->ui_stretched = FALSE;
		lf_ui_manager_layout(game->ui, width, height);
		lf_ui_manager_draw(game->ui, width, height);
		return;
	}
	memcpy(game->ui_stretch_rect, rect, sizeof(rect));
	game->ui_stretched = TRUE;
	grl_render_texture_begin(game->ui_stretch_target);
	{
		g_autoptr(GrlColor) clear = grl_color_new(0, 0, 0, 0);

		grl_draw_clear_background(clear);
	}
	lf_ui_manager_layout(game->ui, uw, uh);
	lf_ui_manager_draw(game->ui, uw, uh);
	/* the pad's focus ring and prompts are drawn on the frames' rectangles */
	lf_game_draw_ui_pad(game, uw, uh);
	grl_render_texture_end(game->ui_stretch_target);
	/* render textures are stored bottom up */
	src.x = 0.0f;
	src.y = 0.0f;
	src.width = (gfloat)uw;
	src.height = -(gfloat)uh;
	dst.x = rect[0];
	dst.y = rect[1];
	dst.width = rect[2];
	dst.height = rect[3];
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = 255;
	white.g = 255;
	white.b = 255;
	white.a = 255;
	grl_draw_texture_pro(grl_render_texture_get_texture(game->ui_stretch_target), &src, &dst, &origin, 0.0f,
	                     &white);
}

static void
lf_game_window_draw_ui(LrgGame3DTemplate *template)
{
	LfGameWindow *self;
	gfloat weapon_offset;
	gboolean mw_arms;
	gboolean hands_pushed;
	gint width;
	gint height;
	gint hw;
	gint hh;

	self = LF_GAME_WINDOW(template);
	lrg_game_template_get_window_size(LRG_GAME_TEMPLATE(template), &width, &height);
	/* M7: the retro mode's low-resolution 3D view, under everything */
	end_retro(self->game, width, height);
	/* gaps (U14.8): set again by draw_ui_frames() when the frames are stretched */
	self->game->ui_stretched = FALSE;

	/* M4: the front end draws its own screen (videos, title art) under
	 * the UI frames (menus, creation windows); draw-hud still fires
	 * once per drawn frame, marked "front-end", so a script loaded with
	 * the front end (a window test) advances while no world is shown */
	if (lf_game_front_end_active(self->game)) {
		lf_front_end_state_draw_ui(self->game, width, height);
		if (self->game->ui != NULL) {
			lf_ui_manager_layout(self->game->ui, width, height);
			/* layout can show a piece; the intro still paints without it */
			if (self->game->front_end != NULL)
				lf_front_end_conceal_hud(self->game->front_end);
			lf_ui_manager_draw(self->game->ui, width, height);
		}
		emit_draw_hud(self->game, width, height, TRUE);
		lf_game_draw_ui_pad(self->game, width, height);
		/* M22 (U22.3): the box's label */
		lf_game_draw_ui_boxes(self->game, width, height);
		draw_access_pointer(self->game, height);
		if (self->game->screenshot_path != NULL)
			take_screenshot(self->game);
		return;
	}

	if (self->game->loading) {
		g_autoptr(GrlColor) text = NULL;
		g_autofree gchar *line = NULL;

		/* M8 (U8.6): one of the player's screenshots behind the line */
		lf_game_frontend_draw_loading(self->game, width, height);
		text = grl_color_new(230, 220, 180, 255);
		line = g_strdup_printf("Loading %s...", self->game->title);
		grl_draw_text(line, 24, height / 2, 28, text);
		return;
	}

	/* M8 (U8.6): a save's thumbnail is the world without the HUD */
	lf_game_frontend_before_ui(self->game, width, height);

	lf_perf_begin(LF_PERF_UI);
	/* M7: a cinematic covers everything; else the underwater tint and a
	 * Daedra's animation under the weapon and the frames */
	if (lf_game_draw_ui_m7(self->game, width, height)) {
		emit_draw_hud(self->game, width, height, FALSE);
		lf_perf_end(LF_PERF_UI);
		if (self->game->screenshot_path != NULL)
			take_screenshot(self->game);
		return;
	}
	/* M8 lane: the lightning flash and the fog veil (rain and snow are in
	 * the 3D pass since the M7 contract) */
	if (self->game->weather_view != NULL) {
		/* M14 (U14.8): the global flash intensity */
		lf_weather_view_set_flash_scale(self->game->weather_view,
		                                (gfloat)lf_a11y_get_flash_intensity(self->game->config));
		lf_weather_view_draw(self->game->weather_view, width, height);
	}

	/* M21 (U21.5): photo mode draws its own overlays (frame, grid, panel)
	 * instead of the HUD, the weapon and the hands */
	if (lf_game_draw_ui_photo(self->game, width, height)) {
		emit_draw_hud(self->game, width, height, FALSE);
		lf_perf_end(LF_PERF_UI);
		if (self->game->screenshot_path != NULL)
			take_screenshot(self->game);
		return;
	}

	/* M3: the first-person weapon under the HUD, standing above a docked
	 * large HUD (post-M7; the offset uses the last frame's UI layout) */
	weapon_offset = self->game->ui != NULL ? lf_ui_hud_extras_get_weapon_offset(self->game->ui) : 0.0f;
	/* gaps (U14.8): in the 4:3 rectangle with tall pixels under video.aspect-correct-ui */
	hw = width;
	hh = height;
	/* M14 (U14.4): the Morrowind arms hold the weapon, the ledge and the spell
	 * (a 3D pass of their own: never stretched) */
	mw_arms = lf_game_draw_ui_mw(self->game, width, height);
	hands_pushed = hands_stretch_begin(self->game, &hw, &hh);
	/* M10 (U10.4): while climbing the hands are on the ledge, not on the weapon */
	if (!mw_arms) {
		LfParkourHandPose hands;
		gboolean show_hands;

		show_hands = self->game->session != NULL &&
		             lf_camera_rig_get_mode(self->game->rig) == LF_CAMERA_MODE_FIRST_PERSON &&
		             lf_session_get_player_motor(self->game->session) != NULL &&
		             lf_parkour_hands_pose_for_motor(lf_session_get_player_motor(self->game->session),
		                                             (gfloat)((gdouble)g_get_monotonic_time() / 1e6),
		                                             &hands);
		if (show_hands)
			lf_parkour_hands_draw(&hands, hw, hh);
		else if (self->game->weapon_view != NULL) {
			lf_weapon_view_set_bottom_offset(self->game->weapon_view, weapon_offset);
			/* M11 (U11.5): the weapon lowers while the casting hands are readied */
			lf_weapon_view_set_readied(self->game->weapon_view, lf_game_hands_readied_m11(self->game));
			lf_weapon_view_draw(self->game->weapon_view, hw, hh);
		}
		/* M14 (U14.5): the shield or the handheld light, the condition bars */
		lf_game_draw_ui_uifx(self->game, hw, hh, weapon_offset, !show_hands);
	}
	/* M5: the casting hand (U5.3) */
	if (!mw_arms && self->game->session != NULL && lf_session_get_spell_cast(self->game->session) != NULL) {
		lf_spell_cast_set_hand_offset(lf_session_get_spell_cast(self->game->session), weapon_offset);
		lf_spell_cast_draw_hand(lf_session_get_spell_cast(self->game->session),
		                        lf_session_get_assets(self->game->session), hw, hh);
		/* M11 (U11.5): the readied hands while a spell waits to be cast */
		if (lf_game_hands_readied_m11(self->game))
			lf_spell_cast_draw_readied_hands(lf_session_get_spell_cast(self->game->session),
			                                 lf_session_get_assets(self->game->session), hw, hh);
	}

	hands_stretch_end(hands_pushed);

	/* M8 (U8.8): what the sense pulse and the lever echo show, under the frames */
	lf_game_draw_ui_look(self->game, width, height);
	/* M10 (U10.2): the far places of the travel view, the journey's strip */
	lf_game_draw_ui_travel(self->game, width, height);
	/* M15 (U15.1): the helm's line */
	lf_game_draw_ui_sea(self->game, width, height);
	/* M15 (U15.3): the contract's line */
	lf_game_draw_ui_captain(self->game, width, height);
	/* M19 (U19.4): the serpent's health */
	lf_game_draw_ui_bigcontent(self->game, width, height);

	/* the frames (HUD, windows) first, the draw-hud hook on top; gaps
	 * (U14.8): stretched into the 4:3 view under video.aspect-correct-ui */
	if (self->game->ui != NULL)
		draw_ui_frames(self->game, width, height);

	emit_draw_hud(self->game, width, height, FALSE);
	/* M21 (U21.1): the focus ring, the pad's prompts, the keyboard hint
	 * (in the stretched pass when the UI is stretched) */
	if (!self->game->ui_stretched)
		lf_game_draw_ui_pad(self->game, width, height);
	/* M22 (U22.3): the box's label */
	lf_game_draw_ui_boxes(self->game, width, height);
	if (lf_a11y_get_high_contrast(self->game->config))
		draw_access_pointer(self->game, height);
	else {
		update_system_cursor(self->game, FALSE);
		draw_pad_pointer(self->game);
	}
	lf_perf_end(LF_PERF_UI);

	/* last: the capture holds everything this frame drew */
	if (self->game->screenshot_path != NULL)
		take_screenshot(self->game);
}

/*
 * lf_game_window_draw_world:
 * The game states draw the world (lf_world_state_draw()).  The
 * template's default draws a 20 x 20 metre reference grid at the engine
 * origin, which showed as grey lines across the floors of interiors
 * (they sit near the origin; outside, the terrain hid it): nothing.
 */
static void
lf_game_window_draw_world(LrgGame3DTemplate *self)
{
	(void)self;
}

/*
 * lf_game_window_post_draw:
 * The desktop frame (the 3D template ends the camera and draws the UI),
 * then M14 (U14.7): the headset's frame, both eyes and the panel.
 */
static void
lf_game_window_post_draw(LrgGameTemplate *template)
{
	gint width;
	gint height;

	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->post_draw(template);
	lrg_game_template_get_window_size(template, &width, &height);
	lf_game_vr_render(LF_GAME_WINDOW(template)->game, width, height);
}

static void
lf_game_window_class_init(LfGameWindowClass *klass)
{
	LrgGameTemplateClass *template_class;
	LrgGame3DTemplateClass *t3d_class;

	template_class = LRG_GAME_TEMPLATE_CLASS(klass);
	t3d_class = LRG_GAME_3D_TEMPLATE_CLASS(klass);

	template_class->configure = lf_game_window_configure;
	template_class->post_startup = lf_game_window_post_startup;
	template_class->shutdown = lf_game_window_shutdown;
	template_class->pre_update = lf_game_window_pre_update;
	template_class->pre_draw = lf_game_window_pre_draw;
	template_class->post_draw = lf_game_window_post_draw;
	template_class->create_initial_state = lf_game_window_create_initial_state;
	template_class->on_focus_lost = lf_game_window_on_focus_lost;
	t3d_class->draw_world = lf_game_window_draw_world;
	t3d_class->draw_ui = lf_game_window_draw_ui;
	t3d_class->on_mouse_look = lf_game_window_on_mouse_look;
}

static void
lf_game_window_init(LfGameWindow *self)
{
	self->game = NULL;
}

/* --- LfGame --- */

static void
lf_game_dispose(GObject *object)
{
	LfGame *self;

	self = LF_GAME(object);
	/* M22 (U22.3): a window that never shut down leaves its box channel */
	lf_game_shutdown_boxes(self);
	if (self->session != NULL) {
		LfWorld *world;

		world = lf_session_get_world(self->session);
		g_clear_signal_handler(&self->space_changed_id, world);
		g_clear_signal_handler(&self->origin_shifted_id, world);
	}
	if (self->sync_hook_id != 0 && self->hooks != NULL) {
		lf_hook_bus_disconnect(self->hooks, self->sync_hook_id);
		self->sync_hook_id = 0;
	}
	g_clear_object(&self->window);
	/* M14 (U14.7) */
	g_clear_object(&self->vr);
	g_clear_error(&self->vr_error);
	if (self->front_end != NULL) {
		g_clear_signal_handler(&self->game_started_id, self->front_end);
		g_clear_signal_handler(&self->stage_changed_id, self->front_end);
	}
	g_clear_object(&self->front_end);
	g_clear_object(&self->music_player);
	g_clear_object(&self->addons);
	g_clear_object(&self->ui_events);
	g_clear_object(&self->weather_view);
	g_clear_object(&self->cinematic);
	g_clear_object(&self->water);
	g_clear_object(&self->bobber);
	g_clear_weak_pointer(&self->mods);
	if (self->recoil_player != NULL)
		g_clear_signal_handler(&self->recoil_id, self->recoil_player);
	g_clear_weak_pointer(&self->recoil_player);
	g_clear_object(&self->sfx);
	g_clear_object(&self->sounds);
	g_clear_object(&self->weapon_view);
	/* M14 (U14.5) */
	g_clear_object(&self->decals);
	g_clear_object(&self->fp_widgets);
	g_clear_pointer(&self->features, g_ptr_array_unref);
	g_clear_object(&self->shown);
	g_clear_object(&self->ui);
	g_clear_object(&self->session);
	lf_game_pad_shutdown(self);
	g_clear_object(&self->input);
	g_clear_object(&self->rig);
	g_clear_object(&self->scene);
	g_clear_object(&self->overworld);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_game_parent_class)->dispose(object);
}

static void
lf_game_finalize(GObject *object)
{
	LfGame *self;

	self = LF_GAME(object);
	g_free(self->title);
	g_free(self->upload_error);
	g_free(self->screenshot_path);
	g_free(self->screenshot_error);

	G_OBJECT_CLASS(lf_game_parent_class)->finalize(object);
}

static void
lf_game_class_init(LfGameClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_game_dispose;
	object_class->finalize = lf_game_finalize;
}

static void
lf_game_init(LfGame *self)
{
	lf_controls_init(&self->controls);
	self->bobber = lf_head_bobber_new();
	self->window = NULL;
	self->features = NULL;
	self->overworld = NULL;
}

/*
 * face_point:
 * Turns the rig level towards @target (yaw 0 looks down +Z, 90 down +X).
 */
static void
face_point(
	LfCameraRig  *rig,
	const gfloat *target
){
	gfloat feet[3];
	gfloat dx;
	gfloat dz;

	lf_camera_rig_get_player_position(rig, feet);
	dx = target[0] - feet[0];
	dz = target[2] - feet[2];
	if (fabsf(dx) < 1e-3f && fabsf(dz) < 1e-3f)
		return;
	lf_camera_rig_set_look(rig, atan2f(dx, dz) * (gfloat)(180.0 / G_PI), 0.0f);
}

/* LfConfig::binding-changed: the input map re-resolves its keys */
static void
on_binding_changed(
	LfConfig    *config,
	const gchar *action,
	gpointer     user_data
){
	(void)action;
	lf_input_reload_bindings(LF_INPUT(user_data), config);
}

LfGame *
lf_game_new(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfScene     *scene,
	const gchar *title
){
	LfGame *self;
	gfloat start[3];

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_SCENE(scene), NULL);

	self = (LfGame *)g_object_new(LF_TYPE_GAME, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->scene = (LfScene *)g_object_ref(scene);
	self->title = g_strdup(title != NULL ? title : "librefall");
	self->input = lf_input_new(config, hooks);
	/* M21 (U21.1): the controller watch, the pad's offer and rumble */
	lf_game_pad_init(self);
	/* rebinding in the options window takes effect at once; the
	 * handler goes with the input map */
	g_signal_connect_object(config, "binding-changed", G_CALLBACK(on_binding_changed),
	                        self->input, 0);
	self->rig = lf_camera_rig_new(config, hooks);

	/* start markers are eye-level positions; the rig wants the feet */
	if (lf_scene_get_start(scene, start))
		start[1] -= LF_CAMERA_RIG_EYE_HEIGHT;
	else
		start[0] = start[1] = start[2] = 0.0f;
	lf_camera_rig_set_player_position(self->rig, start);

	/* look at the middle of what was built (a town from its edge) */
	if (lf_scene_get_flat_count(scene) > 0 ||
	    lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START) > 0) {
		gfloat min[3];
		gfloat max[3];
		gfloat middle[3];

		lf_scene_get_bounds(scene, min, max);
		middle[0] = (min[0] + max[0]) * 0.5f;
		middle[1] = (min[1] + max[1]) * 0.5f;
		middle[2] = (min[2] + max[2]) * 0.5f;
		face_point(self->rig, middle);
	}
	return self;
}

LfGame *
lf_game_new_overworld(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfOverworld *overworld,
	const gchar *title
){
	g_autoptr(LfScene) scene = NULL;
	LfGame *self;
	gfloat start[3];

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_OVERWORLD(overworld), NULL);

	/* the features' scene starts empty; lf_game_new() wants one */
	scene = lf_scene_new(lf_overworld_get_assets(overworld), hooks);
	self = lf_game_new(config, hooks, scene, title);
	self->overworld = (LfOverworld *)g_object_ref(overworld);

	lf_overworld_get_start_position(overworld, start);
	lf_camera_rig_set_player_position(self->rig, start);

	/* start looking north (-Z), up the town from its start marker */
	if (lf_overworld_get_current_location(overworld) != NULL)
		lf_camera_rig_set_look(self->rig, 180.0f, 0.0f);
	lf_camera_rig_set_ground_func(self->rig, lf_overworld_ground_func,
	                              g_object_ref(overworld), g_object_unref);
	return self;
}

LfOverworld *
lf_game_get_overworld(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->overworld;
}

LfConfig *
lf_game_get_config(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->config;
}

LfHookBus *
lf_game_get_hooks(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->hooks;
}

LfScene *
lf_game_get_scene(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->scene;
}

LfCameraRig *
lf_game_get_rig(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->rig;
}

LfInput *
lf_game_get_input(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->input;
}

LfController *
lf_game_get_controller(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->controller;
}

const gchar *
lf_game_get_title(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->title;
}

gboolean
lf_game_run(
	LfGame  *self,
	GError **error
){
	g_autofree gchar *title = NULL;
	g_autofree gchar *perf_log = NULL;
	gint width;
	gint height;
	gboolean vsync;
	gint target_fps;
	gchar *argv[2];
	gint status;

	g_return_val_if_fail(LF_IS_GAME(self), FALSE);

	self->window = (LfGameWindow *)g_object_new(LF_TYPE_GAME_WINDOW, NULL);
	self->window->game = self;

	/* M21 (U21.1): on a Steam Deck the 1280x800 handheld layout, when the
	 * options are still at their defaults */
	lf_controller_apply_deck_layout(self->config, lf_controller_is_steam_deck_host());

	/* libregnum's standalone host opens the window from these before
	 * the configure vfunc runs, so they must be set here */
	g_object_get(self->config,
	             "video-width", &width,
	             "video-height", &height,
	             "video-vsync", &vsync,
	             "video-target-fps", &target_fps,
	             "debug-perf-log", &perf_log,
	             NULL);
	title = g_strdup_printf("librefall - %s", self->title);
	lrg_game_template_set_title(LRG_GAME_TEMPLATE(self->window), title);
	lrg_game_template_set_window_size(LRG_GAME_TEMPLATE(self->window), width, height);
	/* video.vsync and video.target-fps (perf lane): the host reads them
	 * when it opens the window; the template's target-fps runs 1 .. 240,
	 * so "uncapped" (0) and anything above become its highest rate */
	if (target_fps <= 0 || target_fps > 240)
		target_fps = 240;
	g_object_set(self->window, "vsync", vsync, "target-fps", target_fps, NULL);
	/* debug.perf-log / --perf-log before the first frame mark */
	lf_perf_set_log(perf_log);

	/* librefall parsed its own command line already */
	argv[0] = (gchar *)"librefall";
	argv[1] = NULL;
	status = lrg_game_template_run(LRG_GAME_TEMPLATE(self->window), 1, argv);

	/* M14 (U14.7): --vr without a runtime or headset (main exits 9) */
	if (self->vr_error != NULL) {
		g_propagate_error(error, g_steal_pointer(&self->vr_error));
		return FALSE;
	}

	if (self->upload_error != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "uploading the scene failed: %s", self->upload_error);
		return FALSE;
	}
	if (status != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "game loop exited with status %d", status);
		return FALSE;
	}
	return TRUE;
}

/* --- presenting a session (M2, U2.4) --- */

LfGame *
lf_game_new_for_session(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfSession   *session,
	const gchar *title
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GError) error = NULL;
	LfGame *self;
	LfWorld *world;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	/* the features' scene starts empty, as on the overworld */
	scene = lf_scene_new(lf_session_get_assets(session), hooks);
	self = lf_game_new(config, hooks, scene, title);
	self->session = (LfSession *)g_object_ref(session);
	world = lf_session_get_world(session);

	/* the motor owns the body; the spring arm stops at the world */
	lf_camera_rig_set_body_driven(self->rig, TRUE);
	lf_camera_rig_set_collision_world(self->rig, lf_world_get_collision(world));
	sync_rig(self, 0.0);

	self->space_changed_id = g_signal_connect(world, "space-changed",
	                                          G_CALLBACK(on_space_changed), self);
	self->origin_shifted_id = g_signal_connect(world, "origin-shifted",
	                                           G_CALLBACK(on_origin_shifted), self);
	self->sync_hook_id = lf_hook_bus_connect(hooks, LF_HOOK_POST_UPDATE, on_session_post_update,
	                                         self, NULL, G_MININT);

	/* the UI: frames are headless, the skin is loaded with the window */
	self->ui = lf_ui_manager_new(config, hooks);
	/* M21 (U21.1): the menus and the options window find the controller here */
	lf_controller_attach_ui(self->controller, self->ui);
	if (!lf_ui_hud_create(self->ui, session, &error))
		report_optional("HUD", error);
	return self;
}

LfSession *
lf_game_get_session(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);

	return self->session;
}

LfUiManager *
lf_game_get_ui(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);

	return self->ui;
}

/* M16 (U16.3): the party frames take clicks only with the pointer free */
gboolean
lf_game_is_pointer_captured(LfGame *self)
{
	if (self == NULL)
		return FALSE;
	g_return_val_if_fail(LF_IS_GAME(self), FALSE);
	return self->captured;
}

/*
 * lf_game_request_screenshot:
 * Only remembers the path: take_screenshot() runs at the end of the next
 * drawn frame (draw_ui).  A new request forgets the last failure.
 */
void
lf_game_request_screenshot(
	LfGame      *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_GAME(self));
	g_return_if_fail(path != NULL && *path != '\0');

	g_free(self->screenshot_path);
	self->screenshot_path = g_strdup(path);
	g_clear_pointer(&self->screenshot_error, g_free);
}

gboolean
lf_game_get_screenshot_pending(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), FALSE);

	return self->screenshot_path != NULL;
}

const gchar *
lf_game_get_screenshot_error(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);

	return self->screenshot_error;
}

/* --- M4 (contract U4.0) --- */

/*
 * on_front_end_stage_changed:
 * The front end left the game (the death screen returned to the title):
 * the world state gives way to the front-end state, which shows the
 * title menu; the pointer is freed and the world waits (the session
 * does not step while the front end is active) until a new game or a
 * load starts it again through game-started.
 */
static void
on_front_end_stage_changed(
	LfFrontEnd      *front_end,
	LfFrontEndStage  stage,
	gpointer         user_data
){
	LfGame *game;

	game = LF_GAME(user_data);
	if (stage == LF_FRONT_END_STAGE_GAME || game->window == NULL)
		return;
	if (lf_game_state_is_front_end(
	        lrg_game_template_get_current_state(LRG_GAME_TEMPLATE(game->window))))
		return;
	g_debug("game: back to the front end (%s)",
	        lf_enum_to_nick(LF_TYPE_FRONT_END_STAGE, (gint)stage));
	if (game->ui != NULL) {
		lf_ui_windows_close(game->ui, LF_UI_WINDOW_KIND_DEATH);
		lf_ui_windows_close(game->ui, LF_UI_WINDOW_KIND_PAUSE);
	}
	game->world_ready = FALSE;
	game->loading = FALSE;
	game->paused = FALSE;
	set_capture(game->window, FALSE);
	lrg_game_template_replace_state(LRG_GAME_TEMPLATE(game->window),
	                                lf_front_end_state_new(game, front_end));
}

void
lf_game_set_front_end(
	LfGame     *self,
	LfFrontEnd *front_end
){
	g_return_if_fail(LF_IS_GAME(self));
	g_return_if_fail(self->session != NULL);
	g_return_if_fail(front_end == NULL || LF_IS_FRONT_END(front_end));

	if (self->front_end != NULL) {
		g_clear_signal_handler(&self->game_started_id, self->front_end);
		g_clear_signal_handler(&self->stage_changed_id, self->front_end);
	}
	g_set_object(&self->front_end, front_end);
	if (front_end != NULL) {
		self->game_started_id = g_signal_connect(front_end, "game-started",
		                                         G_CALLBACK(on_front_end_game_started), self);
		self->stage_changed_id = g_signal_connect(front_end, "stage-changed",
		                                          G_CALLBACK(on_front_end_stage_changed), self);
	}
}

LfFrontEnd *
lf_game_get_front_end(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);

	return self->front_end;
}

/* the mods page's Settings button (LfUiModSettingsFunc) */
static gboolean
open_mod_settings(
	LfUiManager *ui,
	const gchar *mod_id,
	gpointer     user_data
){
	(void)user_data;
	return lf_ui_mod_settings_window_open(ui, mod_id);
}

void
lf_game_set_mod_host(
	LfGame    *self,
	LfModHost *mods
){
	g_return_if_fail(LF_IS_GAME(self));
	g_return_if_fail(mods == NULL || LF_IS_MOD_HOST(mods));

	g_set_weak_pointer(&self->mods, mods);
	if (self->ui == NULL)
		return;
	/* U8.7: the mod settings window shows and changes the host's settings */
	lf_ui_mod_settings_window_set_store(self->ui, mods != NULL ? lf_mod_host_get_settings(mods) : NULL);
	/* U8.6: the mods page lists this host (the windows were installed
	 * before the executable hands the host over) and its Settings button
	 * opens U8.7's window */
	lf_ui_frontend_windows_set_mod_host(self->ui, mods != NULL ? G_OBJECT(mods) : NULL);
	lf_ui_frontend_windows_set_mod_settings_func(self->ui, mods != NULL ? open_mod_settings : NULL, NULL, NULL);
}

LfModHost *
lf_game_get_mod_host(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->mods;
}

LfUiAddonHost *
lf_game_get_addon_host(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);

	return self->addons;
}

/* --- M14 (U14.7): the headset --- */

void
lf_game_set_vr(
	LfGame *self,
	LfVr   *vr
){
	g_return_if_fail(LF_IS_GAME(self));
	g_return_if_fail(vr == NULL || LF_IS_VR(vr));

	if (self->vr == vr)
		return;
	if (self->vr != NULL)
		lf_vr_stop(self->vr);
	g_set_object(&self->vr, vr);
}

LfVr *
lf_game_get_vr(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);

	return self->vr;
}

/* ------------------------------------------------------------------ */
/* M22 (U22.1): headless games and the main context                    */

void
lf_game_start_headless(LfGame *game)
{
	g_return_if_fail(LF_IS_GAME(game));

	if (game->features == NULL)
		game->features = lf_feature_activate_all(game, game->config);
}

void
lf_game_stop_headless(LfGame *game)
{
	g_return_if_fail(LF_IS_GAME(game));

	if (game->features != NULL) {
		lf_feature_deactivate_all(game, game->features);
		g_clear_pointer(&game->features, g_ptr_array_unref);
	}
}

guint
lf_game_dispatch_main_context(void)
{
	static gboolean dispatching = FALSE;
	guint dispatched = 0;

	/* M22 integration: one guard for every caller (the frame, the
	 * control socket's poll, the MCP pump), so a source's handler that
	 * steps the game never iterates the context inside itself */
	if (dispatching)
		return 0;
	dispatching = TRUE;
	/* bounded: a source that keeps itself ready cannot hold the frame */
	while (dispatched < 64 && g_main_context_iteration(NULL, FALSE))
		dispatched++;
	dispatching = FALSE;
	return dispatched;
}
