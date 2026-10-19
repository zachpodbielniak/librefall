/*
 * lf-game.h - the librefall game window (world viewer for now)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GAME_H
#define LF_GAME_H

#include <glib-object.h>
#include "lf-types.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "world/lf-scene.h"
#include "world/lf-overworld.h"
#include "game/lf-input.h"
#include "game/lf-camera-rig.h"
#include "session/lf-session.h"
#include "controller/lf-controller.h"
#include "ui/lf-ui-manager.h"
#include "vr/lf-vr.h"

G_BEGIN_DECLS

#define LF_TYPE_GAME (lf_game_get_type())

G_DECLARE_FINAL_TYPE(LfGame, lf_game, LF, GAME, GObject)

/**
 * LfGame:
 *
 * Owns the window and main loop (a libregnum 3D game template), the
 * #LfInput action map, the #LfCameraRig and the active features, and
 * draws one #LfScene.
 *
 * States: a loading state shows "Loading..." for one frame, uploads the
 * scene, then switches to the world state.  The player starts at the
 * scene's first %LF_SCENE_MARKER_START in the configured camera mode.
 *
 * Controls come from the `input:` configuration (defaults: WASD move,
 * Space jump / fly up, C crouch / fly down, LeftShift run, mouse look,
 * F5 first/third person, F6 free camera, Escape quit).
 *
 * Hooks emitted: %LF_HOOK_WORLD_READY (field "title"),
 * %LF_HOOK_PRE_UPDATE and %LF_HOOK_POST_UPDATE ("delta"),
 * %LF_HOOK_PRE_DRAW, %LF_HOOK_POST_DRAW and %LF_HOOK_DRAW_HUD
 * ("width", "height").
 *
 * M2: a game made with lf_game_new_for_session() presents an
 * #LfSession; the session then emits %LF_HOOK_PRE_UPDATE and
 * %LF_HOOK_POST_UPDATE from its ticks and the game adds a transition
 * state for space changes (see lf_game_new_for_session()).
 */

/**
 * lf_game_new:
 * @config: options (window, field of view, mouse)
 * @hooks: the hook bus
 * @scene: the area to show; uploaded when the window opens
 * @title: (nullable): text shown in the title and overlay
 *
 * Returns: (transfer full): a new game
 */
LfGame *
lf_game_new(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfScene     *scene,
	const gchar *title
);

/**
 * lf_game_new_overworld:
 * @config: options (window, field of view, mouse)
 * @hooks: the hook bus
 * @overworld: a started overworld (lf_overworld_start_at_location())
 * @title: (nullable): text shown in the title and overlay
 *
 * A game on the streamed overworld.  The player starts at the
 * overworld's start position and walks on its terrain (the rig's ground
 * function is the overworld's).  The loading state loads the whole view
 * distance and uploads it; each frame then calls lf_overworld_update()
 * with the player's position (the free camera's eye in free mode),
 * applies floating origin shifts to the rig and to the flats of
 * lf_game_get_scene(), and draws the overworld (sky, terrain, pixel
 * scenes) before that scene.
 *
 * lf_game_get_scene() is an initially empty scene for features and
 * scripts (the third-person body, `lf.spawn_flat`); its positions are
 * engine positions and follow floating origin shifts (flats only).
 *
 * Returns: (transfer full): a new game
 */
LfGame *
lf_game_new_overworld(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfOverworld *overworld,
	const gchar *title
);

/**
 * lf_game_get_overworld:
 * @self: an #LfGame
 *
 * Returns: (transfer none) (nullable): the overworld, or %NULL for a
 *   game created with lf_game_new()
 */
LfOverworld *
lf_game_get_overworld(LfGame *self);

/**
 * lf_game_get_config:
 * @self: an #LfGame
 *
 * Returns: (transfer none): the configuration
 */
LfConfig *
lf_game_get_config(LfGame *self);

/**
 * lf_game_get_hooks:
 * @self: an #LfGame
 *
 * Returns: (transfer none): the hook bus
 */
LfHookBus *
lf_game_get_hooks(LfGame *self);

/**
 * lf_game_get_scene:
 * @self: an #LfGame
 *
 * Returns: (transfer none): the scene being shown (on the overworld,
 *   the scene for features and scripts drawn on top of it)
 */
LfScene *
lf_game_get_scene(LfGame *self);

/**
 * lf_game_get_rig:
 * @self: an #LfGame
 *
 * Returns: (transfer none): the camera rig
 */
LfCameraRig *
lf_game_get_rig(LfGame *self);

/**
 * lf_game_set_script_pointer:
 * @self: an #LfGame
 * @active: whether a script holds the UI pointer (the mouse and the pad's
 *   cursor are ignored while it does)
 * @x: the pointer, screen pixels
 * @y: the pointer, screen pixels
 *
 * M21 (U21.3): lets a script rest the pointer on a frame (lf.ui.hover())
 * across frames, as the windowed checks of the item tooltips need.
 */
void
lf_game_set_script_pointer(
	LfGame   *self,
	gboolean  active,
	gfloat    x,
	gfloat    y
);

/**
 * lf_game_get_input:
 * @self: an #LfGame
 *
 * Returns: (transfer none): the input action map
 */
LfInput *
lf_game_get_input(LfGame *self);

/**
 * lf_game_get_controller:
 * @self: an #LfGame
 *
 * M21 (U21.1).
 *
 * Returns: (transfer none): the controller watch (the pad's family, the
 *   "Use controller" setup)
 */
LfController *
lf_game_get_controller(LfGame *self);

/**
 * lf_game_get_title:
 * @self: an #LfGame
 *
 * Returns: (transfer none): the window title
 */
const gchar *
lf_game_get_title(LfGame *self);

/**
 * lf_game_new_for_session:
 * @config: options (window, field of view, mouse, `ui.*`)
 * @hooks: the hook bus
 * @session: a started session (lf_new_game_start() ran)
 * @title: (nullable): text shown in the title and overlay
 *
 * M2 (U2.4): the game presents a session.  Each frame it reads input
 * into the session's #LfMotorInput and look direction, calls
 * lf_session_step(), positions the rig at the motor's feet
 * (lf_camera_rig_set_body_driven()), and draws the session's world:
 * the overworld in %LF_SPACE_EXTERIOR, lf_world_get_scene() inside.
 * On #LfWorld::space-changed it enters a transition state that
 * releases the old space's GPU resources and uploads the new one.
 * The activate action calls lf_session_activate().  The UI
 * (#LfUiManager with the `ui.skin` skin) draws in the HUD pass.
 * lf_game_get_scene() stays the features' and scripts' scene.
 *
 * World-ready fires once the first space is uploaded, with "title",
 * "game" and "session"; the UI gets `PLAYER_ENTERING_WORLD` then, and
 * `SPACE_CHANGED` ("space", "previous") on every transition.
 *
 * Details:
 * - the rig's body is driven by the motor (lf_camera_rig_set_body_driven()),
 *   its eye at the motor's height minus %LF_PLAYER_MOTOR_EYE_OFFSET, with
 *   a small first-person head bob (`controls.head-bobbing`); the look is
 *   pushed to the session before each step and read back after it, so
 *   transitions and scripts can turn the player;
 * - `controls.toggle-sneak` makes the sneak key toggle; the mode keys
 *   (`mode-steal`, `mode-grab`, `mode-info`, `mode-talk`) set the
 *   activation mode, `activate` calls lf_session_activate();
 * - the free camera leaves the body where it is (the motor gets no
 *   movement);
 * - a transition shows one dark loading frame, releases the inside scene
 *   left, uploads the new space (the overworld stays uploaded while
 *   inside) and returns to play; the session does not step meanwhile;
 * - #LfWorld::origin-shifted moves the free camera and the flats of
 *   lf_game_get_scene();
 * - #LfSession::message feeds the HUD (lf_ui_hud_add_message());
 * - a quit requested on the session (lf_session_request_quit()) closes
 *   the window.
 *
 * Returns: (transfer full): a new game
 */
LfGame *
lf_game_new_for_session(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfSession   *session,
	const gchar *title
);

/**
 * lf_game_get_session:
 * @self: an #LfGame
 *
 * Returns: (transfer none) (nullable): the session, %NULL for the
 *   viewer games (lf_game_new(), lf_game_new_overworld())
 */
LfSession *
lf_game_get_session(LfGame *self);

/**
 * lf_game_get_ui:
 * @self: an #LfGame
 *
 * Returns: (transfer none) (nullable): the UI manager of a session
 *   game, %NULL for the viewer games
 */
LfUiManager *
lf_game_get_ui(LfGame *self);

/**
 * lf_game_is_pointer_captured:
 * @self: (nullable): an #LfGame
 *
 * Whether the mouse is locked for looking (first person play); a free
 * pointer may click on the HUD (M16 U16.3: the party frames).
 *
 * Returns: %TRUE while captured; %FALSE for %NULL
 */
gboolean
lf_game_is_pointer_captured(LfGame *self);

/**
 * lf_game_set_travel_view:
 * @self: an #LfGame
 * @open: %TRUE lifts the camera into the travel view
 *
 * M10 (U10.2): opens or closes the travel view as its key does (the key
 * also needs `travel.view`; scripts and tests do not).  It closes by
 * itself indoors.  See docs/travel/travel-view.org.
 */
void
lf_game_set_travel_view(
	LfGame   *self,
	gboolean  open
);

/**
 * lf_game_get_travel_view:
 * @self: an #LfGame
 *
 * Returns: %TRUE while the travel view is open
 */
gboolean
lf_game_get_travel_view(LfGame *self);

/**
 * lf_game_request_screenshot:
 * @self: an #LfGame
 * @path: (type filename): the PNG file to write; missing directories are
 *   created
 *
 * Captures the next frame the window draws (the 3D view, the weapon,
 * the HUD and every open window, after %LF_HOOK_DRAW_HUD) into @path.
 * A frame drawn while the game shows its loading text does not count.
 * A second request before the capture replaces the first.  Without a
 * window (`--no-window`) nothing is drawn, so the request stays pending.
 * This is how windowed checks (`make test-window`, `lf.test.screenshot`)
 * prove what the player sees.
 */
void
lf_game_request_screenshot(
	LfGame      *self,
	const gchar *path
);

/**
 * lf_game_get_screenshot_pending:
 * @self: an #LfGame
 *
 * Returns: %TRUE while a lf_game_request_screenshot() capture waits for
 *   its frame
 */
gboolean
lf_game_get_screenshot_pending(LfGame *self);

/**
 * lf_game_get_screenshot_error:
 * @self: an #LfGame
 *
 * Returns: (nullable): why the last capture failed (the path and the
 *   reason: reading the framebuffer, writing the file), or %NULL when it
 *   succeeded or none was taken since the last request
 */
const gchar *
lf_game_get_screenshot_error(LfGame *self);

/**
 * lf_game_set_photo_mode:
 * @self: a session #LfGame in its world (lf_game_new_for_session())
 * @on: %TRUE to enter photo mode, %FALSE to leave it
 * @error: (nullable): a location for an error
 *
 * M21 (U21.5): what the photo-mode action does, for scripts and
 * windowed checks: the rig goes to third person, the world is frozen,
 * the HUD goes and the photo camera starts where the player's view is
 * (docs/photo/00_index.org).  Entering while photo mode is entered, or
 * leaving while it is not, does nothing and succeeds.
 *
 * Returns: %TRUE when the mode is as asked afterwards; %FALSE with
 *   %LF_ERROR_UNSUPPORTED before the world is ready
 */
gboolean
lf_game_set_photo_mode(
	LfGame    *self,
	gboolean   on,
	GError   **error
);

/**
 * lf_game_get_photo_mode:
 * @self: an #LfGame
 *
 * Returns: %TRUE while photo mode is entered
 */
gboolean
lf_game_get_photo_mode(LfGame *self);

/**
 * lf_game_set_front_end:
 * @self: a session #LfGame (lf_game_new_for_session())
 * @front_end: (nullable): the front end to present before the game, or
 *   %NULL
 *
 * M4: set before lf_game_run().  While @front_end's stage is not
 * %LF_FRONT_END_STAGE_GAME the window shows the front-end states
 * (intro, title menu, character creation; the session does not step),
 * with the pointer free; #LfFrontEnd::game-started switches to the
 * loading state, which uploads the world and emits world-ready.  Without
 * a front end (or once its stage is %LF_FRONT_END_STAGE_GAME) the game
 * starts as in M3: the session's game must already have started.
 */
void
lf_game_set_front_end(
	LfGame     *self,
	LfFrontEnd *front_end
);

/**
 * lf_game_get_front_end:
 * @self: an #LfGame
 *
 * Returns: (transfer none) (nullable): the front end
 */
LfFrontEnd *
lf_game_get_front_end(LfGame *self);

/**
 * lf_game_set_mod_host:
 * @self: an #LfGame
 * @mods: (nullable): the mod host of the run (weak), %NULL without mods
 *
 * M10 lane (applied by the M6 contract): UI addons are mods with a
 * `ui:` section, discovered in the same directories as @mods.  Set
 * before lf_game_run(); without a mod host (`--no-mods`) no addon
 * loads.
 */
void
lf_game_set_mod_host(
	LfGame    *self,
	LfModHost *mods
);

/**
 * lf_game_get_mod_host:
 * @self: an #LfGame
 *
 * M16 (U16.5): the online feature checks a realm's required client mods
 * against it.
 *
 * Returns: (transfer none) (nullable): the run's mod host
 */
LfModHost *
lf_game_get_mod_host(LfGame *self);

/**
 * lf_game_get_addon_host:
 * @self: an #LfGame
 *
 * Returns: (transfer none) (nullable): the UI addon host, %NULL before
 *   the window started or without mods
 */
LfUiAddonHost *
lf_game_get_addon_host(LfGame *self);

/**
 * lf_game_set_vr:
 * @self: an #LfGame, not running yet
 * @vr: (nullable): the VR layer to present through, %NULL for the
 *   default (an OpenXR one when video.vr is on)
 *
 * M14 (U14.7): the game starts @vr when its window opens (scripts and
 * tests hand it a simulated headset, lf_vr_new() with an
 * lrg_vr_stub_new_simulated()).
 */
void
lf_game_set_vr(
	LfGame *self,
	LfVr   *vr
);

/**
 * lf_game_get_vr:
 * @self: an #LfGame
 *
 * Returns: (transfer none) (nullable): the VR layer, %NULL when the game
 *   is not in a headset
 */
LfVr *
lf_game_get_vr(LfGame *self);

/**
 * lf_game_run:
 * @self: an #LfGame
 * @error: return location for a #GError
 *
 * Opens the window and runs until the player quits.
 *
 * Returns: %TRUE on a normal exit
 */
gboolean
lf_game_run(
	LfGame  *self,
	GError **error
);

G_END_DECLS

#endif /* LF_GAME_H */
