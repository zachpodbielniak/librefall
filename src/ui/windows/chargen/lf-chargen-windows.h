/*
 * lf-chargen-windows.h - the classic character creation windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.2 (m4-chargen): the ~17
 * CreateChar* windows of Daggerfall Unity (MIT) as #LfUiFrame trees
 * over the user's classic art.  See docs/design/m4-contract.org and
 * docs/ui/chargen.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CHARGEN_WINDOWS_H
#define LF_CHARGEN_WINDOWS_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "ui/windows/chargen/lf-chargen.h"

G_BEGIN_DECLS

/**
 * LF_UI_CHARGEN_WINDOW_NAME:
 *
 * Global name of the root frame of the creation windows; each step's
 * window is a child named "ChargenWindow<Step>" with the step's nick in
 * CamelCase (e.g. "ChargenWindowRace", "ChargenWindowBonusStats").
 */
#define LF_UI_CHARGEN_WINDOW_NAME "ChargenWindow"

/**
 * lf_chargen_windows_install:
 * @ui: the UI manager (classic skin: the windows use the user's IMG/CIF
 *   art: TAMRIEL2.IMG race map, CHGN00I0.IMG gender, CUST*.IMG custom
 *   class, BIOG00I0.IMG, CHAR00I0.IMG ...)
 * @chargen: the flow the windows drive
 * @error: return location for a #GError
 *
 * Builds the frame tree %LF_UI_CHARGEN_WINDOW_NAME (strata fullscreen
 * over a black screen, classic 320x200 layouts), shows it with the pane
 * of the current step, gives that pane the keyboard focus and follows
 * #LfChargen::step-changed (the step's pane) and #LfChargen::message (a
 * message box closed by a click or Enter).  The tree hides itself at
 * %LF_CHARGEN_STEP_DONE.  Clicks and keys call the #LfChargen
 * functions; the windows hold no rules of their own.  Without a skin
 * or the art, buttons carry text labels.  Frame names and keys are
 * listed in docs/ui/chargen.org.  (U4.2)
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists already
 */
LfUiFrame *
lf_chargen_windows_install(
	LfUiManager  *ui,
	LfChargen    *chargen,
	GError      **error
);

/**
 * lf_chargen_windows_uninstall:
 * @ui: the UI manager
 *
 * Destroys %LF_UI_CHARGEN_WINDOW_NAME and disconnects from the flow;
 * does nothing when the windows are not installed.  (U4.2)
 */
void
lf_chargen_windows_uninstall(LfUiManager *ui);

G_END_DECLS

#endif /* LF_CHARGEN_WINDOWS_H */
