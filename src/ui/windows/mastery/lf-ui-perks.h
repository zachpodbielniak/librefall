/*
 * lf-ui-perks.h - the perks window: specialisation, perk tree, signature
 *                 spell and master perks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * G9 (U11.4 / U11.6).  M11 gave the specialisation, its perk tree and the
 * signature spell script functions only; this is their window.  The
 * `perks` action opens it (unbound by default).  It reads #LfMastery and
 * shows what the options allow: the leveling mode, the specialisation
 * (a click on a school's button chooses it, once), the perk points and
 * the four arcane perks (a click buys the next rank), the signature
 * spell (a click makes the next spell of the spellbook the signature)
 * and the master perks the character has earned.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_PERKS_H
#define LF_UI_PERKS_H

#include <glib-object.h>
#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_PERKS_WINDOW_NAME:
 *
 * The root frame of the perks window (%LF_UI_WINDOW_KIND_PERKS).
 */
#define LF_UI_PERKS_WINDOW_NAME "PerksWindow"

/**
 * LF_UI_PERKS_ROWS:
 *
 * The window's text lines (lf_ui_perks_get_line()): 0 the leveling mode,
 * 1 the specialisation and points, 2 .. 5 the four arcane perks, 6 the
 * signature spell, 7 the master perks heading, 8 .. 13 the masters,
 * 14 the status line.
 */
#define LF_UI_PERKS_ROWS (15)

/**
 * lf_ui_perks_handle_action:
 * @ui: a UI manager
 * @action: an input action name
 *
 * "perks" opens the perks window (or closes it when open).
 *
 * Returns: %TRUE when the action was handled
 */
gboolean
lf_ui_perks_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_perks_open:
 * @ui: a UI manager
 *
 * Opens the perks window.
 *
 * Returns: %TRUE when it opened (or was open); %FALSE without a session
 *   or a mastery state
 */
gboolean
lf_ui_perks_open(LfUiManager *ui);

/**
 * lf_ui_perks_buy:
 * @ui: a UI manager
 * @perk: the arcane perk of the row
 *
 * What a click on an arcane perk's row does: buys the next rank; a
 * refusal goes to the status line.
 *
 * Returns: %TRUE when bought
 */
gboolean
lf_ui_perks_buy(
	LfUiManager  *ui,
	LfArcanePerk  perk
);

/**
 * lf_ui_perks_specialise:
 * @ui: a UI manager
 * @specialisation: a school
 *
 * What a click on a school's button does (once per character); a refusal
 * goes to the status line.
 *
 * Returns: %TRUE when chosen
 */
gboolean
lf_ui_perks_specialise(
	LfUiManager      *ui,
	LfSpecialisation  specialisation
);

/**
 * lf_ui_perks_cycle_signature:
 * @ui: a UI manager
 *
 * What the signature button does: the next spell of the spellbook
 * becomes the signature (the one after the current, round the book);
 * a refusal goes to the status line.
 *
 * Returns: %TRUE when a spell was made the signature
 */
gboolean
lf_ui_perks_cycle_signature(LfUiManager *ui);

/**
 * lf_ui_perks_get_line:
 * @ui: a UI manager
 * @row: a line, below %LF_UI_PERKS_ROWS
 *
 * Returns: (transfer none) (nullable): the line's text while the window
 *   is open
 */
const gchar *
lf_ui_perks_get_line(
	LfUiManager *ui,
	guint        row
);

G_END_DECLS

#endif /* LF_UI_PERKS_H */
