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

G_BEGIN_DECLS

/**
 * LF_GAME_FLY_SPEED:
 *
 * Free camera speed in engine units (about metres) per second; held
 * Shift multiplies it by 4.
 */
#define LF_GAME_FLY_SPEED (12.0f)

#define LF_TYPE_GAME (lf_game_get_type())

G_DECLARE_FINAL_TYPE(LfGame, lf_game, LF, GAME, GObject)

/**
 * LfGame:
 *
 * Owns the window and main loop (a libregnum 3D game template) and draws
 * one #LfScene.  Milestone 1 uses it as a world viewer: a free camera
 * starting at the scene's first %LF_SCENE_MARKER_START.
 *
 * Controls: WASD move, Space/C up/down, Shift faster, mouse look,
 * Escape quit.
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
