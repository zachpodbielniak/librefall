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
#include "game/lf-input.h"
#include "game/lf-camera-rig.h"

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
 * Returns: (transfer none): the scene being shown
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
 * lf_game_get_input:
 * @self: an #LfGame
 *
 * Returns: (transfer none): the input action map
 */
LfInput *
lf_game_get_input(LfGame *self);

/**
 * lf_game_get_title:
 * @self: an #LfGame
 *
 * Returns: (transfer none): the window title
 */
const gchar *
lf_game_get_title(LfGame *self);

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
