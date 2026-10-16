/*
 * lf-ui-daedra-window.h - the Daedra summoned window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3).  Ported from Daggerfall Unity's
 * DaggerfallDaedraSummonedWindow (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): the summoned Daedra's FLC animation (the user's
 * ARENA2, through #LfVideoPlayer, looping) fills the classic 320 x 200
 * screen while its words run below in chunks of four lines; a click shows
 * the next chunk.  A Daedra that offers its quest waits on the last chunk
 * for Y or N (the blinking cursor), then speaks its answer and a click
 * closes the window; Y starts the quest, N brings daedric foes
 * (lf_daedra_summoning_answer()).  A Daedra summoned before speaks a
 * TEXT.RSC record and a click after the last chunk closes the window.
 *
 * The window model (chunks, answer, video) is GPU-free and runs in the
 * hermetic tests; the frames (lf_ui_daedra_window_attach()) follow the
 * UI frame model; the video is drawn by lf_ui_daedra_window_draw()
 * (presentation).  See docs/magic/daedra.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_DAEDRA_WINDOW_H
#define LF_UI_DAEDRA_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "magic/special/lf-daedra.h"

G_BEGIN_DECLS

/**
 * LF_UI_DAEDRA_WINDOW_NAME:
 *
 * The global name of the window's root frame.
 */
#define LF_UI_DAEDRA_WINDOW_NAME "DaedraSummonedWindow"

/**
 * LF_UI_DAEDRA_WINDOW_TEXT_NAME:
 *
 * The global name of the window's text (a FontString).
 */
#define LF_UI_DAEDRA_WINDOW_TEXT_NAME "DaedraSummonedText"

/**
 * LF_UI_DAEDRA_WINDOW_CURSOR_NAME:
 *
 * The global name of the answer cursor (a FontString).
 */
#define LF_UI_DAEDRA_WINDOW_CURSOR_NAME "DaedraSummonedCursor"

/**
 * LF_UI_DAEDRA_WINDOW_LINES:
 *
 * Lines of text shown at once (DFU `TextLinesPerChunk`).
 */
#define LF_UI_DAEDRA_WINDOW_LINES (4)

#define LF_TYPE_UI_DAEDRA_WINDOW (lf_ui_daedra_window_get_type())

G_DECLARE_FINAL_TYPE(LfUiDaedraWindow, lf_ui_daedra_window, LF, UI_DAEDRA_WINDOW, GObject)

/**
 * LfUiDaedraWindow:
 *
 * One summoning's window.  Signals:
 *
 * - #LfUiDaedraWindow::answered (accepted): the player answered the
 *   offer (after lf_daedra_summoning_answer() ran);
 * - #LfUiDaedraWindow::closed: the last click; the window hid its frames.
 */

/**
 * lf_ui_daedra_window_new_offer:
 * @session: the session
 * @daedra: the Daedra
 * @summoner_faction_id: the summoner's faction (the quest's giver)
 * @offer: (array zero-terminated=1): the quest's offer lines (DFU
 *   `QuestorOffer` message)
 * @accept: (array zero-terminated=1) (nullable): the lines after Y
 *   (`AcceptQuest`)
 * @refuse: (array zero-terminated=1) (nullable): the lines after N
 *   (`RefuseQuest`)
 *
 * The window of a Daedra that offers its quest (the quest machine
 * supplies its messages).
 *
 * Returns: (transfer full): the window
 */
LfUiDaedraWindow *
lf_ui_daedra_window_new_offer(
	LfSession           *session,
	const LfDaedra      *daedra,
	gint                 summoner_faction_id,
	const gchar * const *offer,
	const gchar * const *accept,
	const gchar * const *refuse
);

/**
 * lf_ui_daedra_window_new_text:
 * @session: the session
 * @daedra: the Daedra
 * @lines: (array zero-terminated=1): what the Daedra says
 *
 * A window without a question (DFU's text id constructor): a Daedra
 * summoned before, or any record the caller formatted.
 *
 * Returns: (transfer full): the window
 */
LfUiDaedraWindow *
lf_ui_daedra_window_new_text(
	LfSession           *session,
	const LfDaedra      *daedra,
	const gchar * const *lines
);

/**
 * lf_ui_daedra_window_record_lines:
 * @session: the session (its TEXT.RSC, macros)
 * @record: a TEXT.RSC record id
 * @random: (nullable): picks one sub-record of a record with several
 *   (DFU `GetRandomTokens`); %NULL takes the first
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   record's lines (macros as lf_ui_hud_format_text_tokens() expands
 *   them), %NULL with %LF_ERROR_NOT_FOUND without TEXT.RSC or the record
 */
gchar **
lf_ui_daedra_window_record_lines(
	LfSession  *session,
	guint       record,
	LfRandom   *random,
	GError    **error
);

/**
 * lf_ui_daedra_window_get_daedra:
 * @self: the window
 *
 * Returns: (transfer none): the Daedra
 */
const LfDaedra *
lf_ui_daedra_window_get_daedra(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_get_chunk_count:
 * @self: the window
 *
 * Returns: the chunks of the current text (at least 1)
 */
guint
lf_ui_daedra_window_get_chunk_count(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_get_chunk_index:
 * @self: the window
 *
 * Returns: the chunk shown
 */
guint
lf_ui_daedra_window_get_chunk_index(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_get_text:
 * @self: the window
 *
 * Returns: (transfer full): the lines shown, joined by "\n"
 */
gchar *
lf_ui_daedra_window_get_text(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_is_waiting:
 * @self: the window
 *
 * Returns: %TRUE while the last chunk of an offer waits for Y or N
 */
gboolean
lf_ui_daedra_window_is_waiting(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_is_closed:
 * @self: the window
 *
 * Returns: %TRUE after the closing click
 */
gboolean
lf_ui_daedra_window_is_closed(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_click:
 * @self: the window
 *
 * DFU `PlayerPanel_OnMouseClick`: the next chunk; after the last chunk
 * of an answered offer or of a text, closes the window.  Ignored while
 * waiting for an answer.
 *
 * Returns: %TRUE when the click did something
 */
gboolean
lf_ui_daedra_window_click(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_close:
 * @self: the window
 *
 * Closes the window from outside its own clicks (lf_ui_windows_close(),
 * a script's `lf.ui.close("daedra-summoned")`).  DFU's window has no way
 * out but Y or N, so an offer still waiting for its answer is refused
 * first (lf_ui_daedra_window_answer() with N: the refusal's foes come);
 * then the frames and the animation go and #LfUiDaedraWindow::closed is
 * emitted, as after the last click.  Nothing happens to a closed window.
 *
 * Returns: %TRUE when the window was open
 */
gboolean
lf_ui_daedra_window_close(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_answer:
 * @self: the window
 * @accept: Y or N
 *
 * DFU `HandleAnswer`: only while waiting.  Runs
 * lf_daedra_summoning_answer() of the session's summoning service (Y
 * requests the quest, N brings the foes), shows the answer's lines and
 * emits #LfUiDaedraWindow::answered.
 *
 * Returns: %TRUE when the answer was taken
 */
gboolean
lf_ui_daedra_window_answer(
	LfUiDaedraWindow *self,
	gboolean          accept
);

/**
 * lf_ui_daedra_window_key:
 * @self: the window
 * @key: a key name as the UI manager passes them ("y", "n", "Enter",
 *   "Escape", ...)
 *
 * Y and N answer while waiting (DFU's Yes / No bindings); Enter, Space
 * and Escape act as a click otherwise.
 *
 * Returns: %TRUE when the key was used
 */
gboolean
lf_ui_daedra_window_key(
	LfUiDaedraWindow *self,
	const gchar      *key
);

/**
 * lf_ui_daedra_window_open_video:
 * @self: the window
 * @error: return location for a #GError
 *
 * Opens the Daedra's FLC from the session's data (done by
 * lf_ui_daedra_window_attach() too).
 *
 * Returns: %TRUE when the animation plays
 */
gboolean
lf_ui_daedra_window_open_video(
	LfUiDaedraWindow  *self,
	GError           **error
);

/**
 * lf_ui_daedra_window_get_video:
 * @self: the window
 *
 * Returns: (transfer none) (nullable): the animation's player
 */
LfVideoPlayer *
lf_ui_daedra_window_get_video(LfUiDaedraWindow *self);

/**
 * lf_ui_daedra_window_advance:
 * @self: the window
 * @delta: seconds
 *
 * Plays the animation on, from its start again when it ended (DFU's
 * FLCPlayer loops); blinks the cursor.  The frames' update script calls
 * it.
 */
void
lf_ui_daedra_window_advance(
	LfUiDaedraWindow *self,
	gdouble           delta
);

/**
 * lf_ui_daedra_window_attach:
 * @self: the window
 * @ui: the UI manager
 * @error: return location for a #GError
 *
 * Creates and shows the frames: %LF_UI_DAEDRA_WINDOW_NAME (full screen,
 * fullscreen strata, takes clicks and keys and the focus) with
 * %LF_UI_DAEDRA_WINDOW_TEXT_NAME (four lines centred at the bottom) and
 * %LF_UI_DAEDRA_WINDOW_CURSOR_NAME; opens the video.  The window is kept
 * as the UI manager's open Daedra window (lf_ui_daedra_window_get_open())
 * until it closes.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED while another one is open
 */
gboolean
lf_ui_daedra_window_attach(
	LfUiDaedraWindow  *self,
	LfUiManager       *ui,
	GError           **error
);

/**
 * lf_ui_daedra_window_get_open:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the open Daedra window of @ui
 */
LfUiDaedraWindow *
lf_ui_daedra_window_get_open(LfUiManager *ui);

/**
 * lf_ui_daedra_window_draw:
 * @self: the window
 * @screen_width: the window's width in pixels
 * @screen_height: the window's height in pixels
 *
 * Presentation: draws the animation's current frame letterboxed (the
 * frames draw the text over it).  Nothing after the window closed.
 */
void
lf_ui_daedra_window_draw(
	LfUiDaedraWindow *self,
	gint              screen_width,
	gint              screen_height
);

G_END_DECLS

#endif /* LF_UI_DAEDRA_WINDOW_H */
