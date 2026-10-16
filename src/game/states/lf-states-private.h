/*
 * lf-states-private.h - the windowed front-end states of LfGame
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed, not scanned.  M4 contract (U4.0): lf-game.c asks these
 * constructors for the state of the front end's stage.  The front-end
 * states (title and main menu, the options and load windows reached
 * from it, the character creation host) are U4.7's
 * (lf-front-end-states.c); the intro playback state is U4.8's
 * (lf-video-state.c).  A constructor that returns NULL (a contract stub)
 * makes LfGame fall back to a quick-start game.  See
 * docs/design/m4-contract.org.
 */

#ifndef LF_STATES_PRIVATE_H
#define LF_STATES_PRIVATE_H

#include "game/lf-game-private.h"

G_BEGIN_DECLS

/*
 * LfVideoStateDone:
 * Called once when the last cinematic of a video state ended (played
 * out, skipped, or missing); @skipped is TRUE when the player skipped
 * at least one.  The callback usually replaces the state.
 */
typedef void (*LfVideoStateDone) (LfGame   *game,
                                  gboolean  skipped,
                                  gpointer  user_data);

/*
 * lf_front_end_state_new:
 * The state presenting @front_end's current stage (intro: a video state
 * of lf_front_end_get_intro_videos() that then calls
 * lf_front_end_intro_finished(); title: the main menu; chargen: the
 * creation windows over a dark screen), following
 * LfFrontEnd::stage-changed until LfFrontEnd::game-started, when LfGame
 * itself switches to its loading state.  (U4.7)
 *
 * Returns: (transfer full) (nullable): the state, NULL while a stub
 */
G_GNUC_INTERNAL LrgGameState *
lf_front_end_state_new(
	LfGame     *game,
	LfFrontEnd *front_end
);

/*
 * lf_game_state_is_front_end:
 * TRUE when @state is a front-end state of lf_front_end_state_new().
 */
G_GNUC_INTERNAL gboolean
lf_game_state_is_front_end(LrgGameState *state);

/*
 * lf_front_end_state_draw_ui:
 * The window's 2D pass while the front end owns the screen (the video
 * frame, the title art); the UI frames are drawn by LfGame after it.
 * (U4.7, delegating to lf_video_state_draw_ui() for videos)
 */
G_GNUC_INTERNAL void
lf_front_end_state_draw_ui(
	LfGame *game,
	gint    width,
	gint    height
);

/*
 * lf_video_state_new:
 * A state playing @names (LfVideoPlayer through the session's VFS) one
 * after another; any key or click skips the current one; emits
 * video-started and video-finished for each; then calls @done.
 * (U4.8)
 *
 * Returns: (transfer full) (nullable): the state, NULL while a stub
 */
G_GNUC_INTERNAL LrgGameState *
lf_video_state_new(
	LfGame              *game,
	const gchar * const *names,
	LfVideoStateDone     done,
	gpointer             user_data
);

/*
 * lf_video_state_draw_ui:
 * Draws the current frame of a video state letterboxed.  (U4.8)
 */
G_GNUC_INTERNAL void
lf_video_state_draw_ui(
	LrgGameState *state,
	gint          width,
	gint          height
);

G_END_DECLS

#endif /* LF_STATES_PRIVATE_H */
