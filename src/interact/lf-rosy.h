/*
 * lf-rosy.h - Rosy's Resources custom activations
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Beds, the organ and the prison portals of the installed pack.  The
 * pack's DLL has no licence: it was read as a behaviour reference only
 * and nothing was copied.  See docs/interact/rosy.org and
 * docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ROSY_H
#define LF_ROSY_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_ROSY (lf_rosy_get_type())

G_DECLARE_FINAL_TYPE(LfRosy, lf_rosy, LF, ROSY, GObject)

/**
 * lf_rosy_attach:
 * @session: an #LfSession
 *
 * Attaches the pack's activations (once).  Idle until a bundle
 * lf_dfmod_is_rosy() recognises is mounted.  Nothing is saved.
 *
 * Returns: (transfer none): the session's #LfRosy
 */
LfRosy *
lf_rosy_attach(LfSession *session);

/**
 * lf_rosy_take_rest_window:
 * @session: a session
 *
 * %TRUE once after a Rosy bed was activated and rest was allowed, then
 * %FALSE until the next such bed.  The game opens the rest window on
 * that one %TRUE.
 *
 * Returns: %TRUE when the window should open
 */
gboolean
lf_rosy_take_rest_window(LfSession *session);

/**
 * lf_rosy_take_organ:
 * @session: a session
 * @bytes: (out) (transfer full): the decoded clip
 * @file_type: (out) (transfer full): ".wav", ".ogg" or ".mp3"
 * @volume: (out): the request volume before the configured volumes (0.5)
 *
 * Steals the organ clip queued by the last activation, if the bundle
 * had one.  The game plays it; a test may take it instead.
 *
 * Returns: %TRUE when a clip was waiting
 */
gboolean
lf_rosy_take_organ(
	LfSession *session,
	GBytes   **bytes,
	gchar    **file_type,
	gfloat    *volume
);

G_END_DECLS

#endif /* LF_ROSY_H */
