/*
 * lf-front-end.h - intro, title menu, character creation, then the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); the stage machine is real, the windowed states
 * (intro playback, title and main menu, the options and load windows
 * reached from the title, the character creation host) are U4.7
 * (m4-frontend) and U4.8 (m4-video, the intro playback).  Daggerfall
 * Unity's StartGameBehaviour / DaggerfallStartWindow flow (MIT).  See
 * docs/design/m4-contract.org and docs/game/front-end.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FRONT_END_H
#define LF_FRONT_END_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "session/lf-session.h"
#include "ui/windows/chargen/lf-character-document.h"

G_BEGIN_DECLS

/**
 * lf_front_end_get_intro_videos:
 *
 * The cinematics of the intro, in order (Daggerfall Unity's new game
 * wizard): `ANIM0000.VID`, `ANIM0011.VID`, `DAG2.VID`.  Missing files
 * are skipped.
 *
 * Returns: (transfer none) (array zero-terminated=1): the file names
 */
const gchar * const *
lf_front_end_get_intro_videos(void);

/**
 * lf_front_end_resolve_first_stage:
 * @config: the configuration
 *
 * Where a windowed launch begins: %LF_FRONT_END_STAGE_INTRO when
 * `video.intro` is on and `start.skip-intro` off;
 * %LF_FRONT_END_STAGE_TITLE when only `video.intro` is off; with
 * `start.skip-intro`: %LF_FRONT_END_STAGE_GAME for
 * `start.quick-character` or `start.skip-chargen` (the character is
 * made without windows), else %LF_FRONT_END_STAGE_CHARGEN.  Pure.
 *
 * Returns: the first stage
 */
LfFrontEndStage
lf_front_end_resolve_first_stage(LfConfig *config);

#define LF_TYPE_FRONT_END (lf_front_end_get_type())
G_DECLARE_FINAL_TYPE(LfFrontEnd, lf_front_end, LF, FRONT_END, GObject)

/**
 * lf_front_end_new:
 * @session: the session the front end starts (no game started yet)
 *
 * GPU-free: the stages and their transitions.  #LfGame presents it
 * (lf_game_set_front_end()); scripts and tests drive it directly.
 *
 * Returns: (transfer full): a new #LfFrontEnd at %LF_FRONT_END_STAGE_INTRO
 *   that has not begun
 */
LfFrontEnd *
lf_front_end_new(LfSession *session);

/**
 * lf_front_end_get_session:
 * @self: an #LfFrontEnd
 *
 * Returns: (transfer none): the session
 */
LfSession *
lf_front_end_get_session(LfFrontEnd *self);

/**
 * lf_front_end_get_stage:
 * @self: an #LfFrontEnd
 *
 * Returns: the current stage
 */
LfFrontEndStage
lf_front_end_get_stage(LfFrontEnd *self);

/**
 * lf_front_end_get_chargen:
 * @self: an #LfFrontEnd
 *
 * Returns: (transfer none) (nullable): the character creation of
 *   %LF_FRONT_END_STAGE_CHARGEN, %NULL in other stages
 */
LfChargen *
lf_front_end_get_chargen(LfFrontEnd *self);

/**
 * lf_front_end_begin:
 * @self: an #LfFrontEnd
 * @error: return location for a #GError
 *
 * Enters lf_front_end_resolve_first_stage(); a first stage of
 * %LF_FRONT_END_STAGE_CHARGEN or %LF_FRONT_END_STAGE_GAME runs
 * lf_front_end_new_game() at once.
 *
 * Returns: %TRUE when the front end runs; %FALSE when the new game failed
 */
gboolean
lf_front_end_begin(
	LfFrontEnd  *self,
	GError     **error
);

/**
 * lf_front_end_intro_finished:
 * @self: an #LfFrontEnd
 *
 * The intro ended or was skipped: %LF_FRONT_END_STAGE_INTRO ->
 * %LF_FRONT_END_STAGE_TITLE.  Does nothing in other stages.
 */
void
lf_front_end_intro_finished(LfFrontEnd *self);

/**
 * lf_front_end_new_game:
 * @self: an #LfFrontEnd
 * @error: return location for a #GError
 *
 * The title menu's "New Game": with `start.quick-character` the
 * quick-start character starts at once; with `start.skip-chargen` a
 * random character (lf_chargen_roll_random()) starts; otherwise
 * %LF_FRONT_END_STAGE_CHARGEN with a new #LfChargen whose
 * #LfChargen::finished starts the game and #LfChargen::cancelled goes
 * back to the title.  While character creation is a contract stub
 * (%LF_ERROR_NOT_IMPLEMENTED) the quick-start character is used.
 *
 * Returns: %TRUE when creation or the game started
 */
gboolean
lf_front_end_new_game(
	LfFrontEnd  *self,
	GError     **error
);

/**
 * lf_front_end_start_game:
 * @self: an #LfFrontEnd
 * @character: (nullable): the finished character, %NULL for the
 *   quick-start character
 * @error: return location for a #GError
 *
 * lf_new_game_start() with the `start.*` options and @character, then
 * %LF_FRONT_END_STAGE_GAME and #LfFrontEnd::game-started.  A failed
 * start keeps the stage.
 *
 * Returns: %TRUE when the game started
 */
gboolean
lf_front_end_start_game(
	LfFrontEnd           *self,
	LfCharacterDocument  *character,
	GError              **error
);

/**
 * lf_front_end_load_game:
 * @self: an #LfFrontEnd
 * @slot: a save slot
 * @error: return location for a #GError
 *
 * The title menu's "Load": lf_save_game_load(), then
 * %LF_FRONT_END_STAGE_GAME and #LfFrontEnd::game-started.
 *
 * Returns: %TRUE when the slot was loaded
 */
gboolean
lf_front_end_load_game(
	LfFrontEnd   *self,
	const gchar  *slot,
	GError      **error
);

/**
 * lf_front_end_return_to_title:
 * @self: an #LfFrontEnd
 *
 * Character creation was cancelled: drops the #LfChargen and goes back
 * to %LF_FRONT_END_STAGE_TITLE.  Does nothing once the game runs.
 */
void
lf_front_end_return_to_title(LfFrontEnd *self);

/**
 * lf_front_end_quit:
 * @self: an #LfFrontEnd
 *
 * The title menu's "Exit": lf_session_request_quit() with status 0.
 */
void
lf_front_end_quit(LfFrontEnd *self);

/**
 * LfFrontEnd::stage-changed:
 * @front_end: the #LfFrontEnd
 * @stage: the new #LfFrontEndStage
 *
 * The windowed states follow it.
 */

/**
 * LfFrontEnd::game-started:
 * @front_end: the #LfFrontEnd
 *
 * A new game started or a save loaded; #LfGame uploads the world and
 * emits world-ready.
 */

G_END_DECLS

#endif /* LF_FRONT_END_H */
