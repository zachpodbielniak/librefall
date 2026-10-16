/*
 * lf-player-history.h - the character's backstory (the history window)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity keeps the backstory the
 * biography generated as PlayerEntity.BackStory and shows it in
 * DaggerfallPlayerHistoryWindow (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  See docs/ui/parity-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PLAYER_HISTORY_H
#define LF_PLAYER_HISTORY_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_PLAYER_HISTORY_SAVE_SECTION:
 *
 * The save section of the backstory ("lines").
 */
#define LF_PLAYER_HISTORY_SAVE_SECTION "history"

/**
 * LF_PLAYER_HISTORY_MAX_LINES:
 *
 * Lines kept at most (a sanity limit for saves and hook fields).
 */
#define LF_PLAYER_HISTORY_MAX_LINES (512)

#define LF_TYPE_PLAYER_HISTORY (lf_player_history_get_type())

G_DECLARE_FINAL_TYPE(LfPlayerHistory, lf_player_history, LF, PLAYER_HISTORY, GObject)

/**
 * LfPlayerHistory:
 *
 * The lines of the player character's backstory, one per session
 * (lf_player_history_attach()).  Character creation hands them over
 * through the %LF_HOOK_CHARACTER_CREATED field "backstory" (the lines
 * joined with newlines); a quick-start character has none.  A new game
 * without that field clears it; saved as section
 * %LF_PLAYER_HISTORY_SAVE_SECTION, a save without the section clears it.
 */

/**
 * lf_player_history_attach:
 * @session: an #LfSession
 *
 * Creates the session's history once (later calls return it), with its
 * save section and its character-created, new-game and load hooks.
 *
 * Returns: (transfer none): the session's history
 */
LfPlayerHistory *
lf_player_history_attach(LfSession *session);

/**
 * lf_player_history_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the history of @session, %NULL
 *   before lf_player_history_attach()
 */
LfPlayerHistory *
lf_player_history_get_for_session(LfSession *session);

/**
 * lf_player_history_get_lines:
 * @self: an #LfPlayerHistory
 *
 * Returns: (transfer none) (array zero-terminated=1): the backstory
 *   lines (an empty array without one)
 */
const gchar * const *
lf_player_history_get_lines(LfPlayerHistory *self);

/**
 * lf_player_history_get_line_count:
 * @self: an #LfPlayerHistory
 *
 * Returns: the number of lines
 */
guint
lf_player_history_get_line_count(LfPlayerHistory *self);

/**
 * lf_player_history_set_lines:
 * @self: an #LfPlayerHistory
 * @lines: (nullable) (array zero-terminated=1): the new lines (copied;
 *   at most %LF_PLAYER_HISTORY_MAX_LINES are kept), %NULL clears
 */
void
lf_player_history_set_lines(
	LfPlayerHistory     *self,
	const gchar * const *lines
);

/**
 * lf_player_history_set_text:
 * @self: an #LfPlayerHistory
 * @text: (nullable): lines separated by newlines, %NULL clears
 *
 * Splits @text at its newlines (a trailing newline adds no line).
 */
void
lf_player_history_set_text(
	LfPlayerHistory *self,
	const gchar     *text
);

/**
 * lf_player_history_save_state:
 * @self: an #LfPlayerHistory
 *
 * Returns: (transfer full): `a{sv}` with "version" (`u`, 1) and
 *   "lines" (`as`)
 */
GVariant *
lf_player_history_save_state(LfPlayerHistory *self);

/**
 * lf_player_history_restore_state:
 * @self: an #LfPlayerHistory
 * @state: a state from lf_player_history_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA (nothing changes)
 */
gboolean
lf_player_history_restore_state(
	LfPlayerHistory  *self,
	GVariant         *state,
	GError          **error
);

G_END_DECLS

#endif /* LF_PLAYER_HISTORY_H */
