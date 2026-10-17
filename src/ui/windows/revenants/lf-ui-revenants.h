/*
 * lf-ui-revenants.h - the revenants' words and the kill-or-spare choice
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.3.  The presentation of #LfRevenants: a HUD message when
 * a foe becomes a revenant or is raised, its taunt when it returns, the
 * end of a feud (the trophy, an ally's word of another lair), and the
 * message box "Kill" / "Spare" when a revenant yields (dismissed, it
 * kneels and asks again when the player comes back).  The badge in the
 * target frame is lf_revenants_describe() (lf-ui-hud-pieces.c).  See
 * docs/entity/revenants.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_REVENANTS_H
#define LF_UI_REVENANTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_REVENANTS_TAUNT_SECONDS:
 * Seconds a taunt stays among the HUD messages.
 */
#define LF_UI_REVENANTS_TAUNT_SECONDS (6.0)

/**
 * lf_ui_revenants_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Connects the HUD messages and the choice to the session's
 * #LfRevenants (nothing to do without one).  %LF_ERROR_FAILED when
 * installed already.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_revenants_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_REVENANTS_H */
