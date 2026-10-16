/*
 * lf-special.h - the lane's session wiring for curses, Daedra and artifacts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3, M11 U11.2).  One call connects the special
 * systems to a session: the vampirism and lycanthropy keeper
 * (#LfCurses), the Daedra summoning service (#LfDaedraSummoning), their
 * save sections, and a tick that also takes the Oghma Infinium's level
 * up.  Until the session owns these objects (see
 * docs/design/lane-requests/special.org) they live as object data of
 * the session.  See docs/magic/curses.org and docs/magic/daedra.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SPECIAL_H
#define LF_SPECIAL_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_SPECIAL_HOOK_OWNER:
 *
 * The owner tag of the hook handlers lf_special_attach() connects.
 */
#define LF_SPECIAL_HOOK_OWNER "special"

/**
 * lf_special_attach:
 * @session: the session
 *
 * Idempotent.  Creates the session's #LfCurses and #LfDaedraSummoning,
 * registers the save sections "curses" and "daedra" with the session's
 * #LfSaveGame, and connects (owner %LF_SPECIAL_HOOK_OWNER):
 *
 * - %LF_HOOK_POST_UPDATE: lf_curses_update() and
 *   lf_artifacts_take_oghma_level_up();
 * - %LF_HOOK_NEW_GAME: the keeper adopts the new player, the summonings
 *   are forgotten;
 * - %LF_HOOK_LOAD: a save without the "curses" section adopts the
 *   loaded player.
 *
 * The handlers are disconnected when @session is finalized.
 */
void
lf_special_attach(LfSession *session);

/**
 * lf_special_is_attached:
 * @session: the session
 *
 * Returns: %TRUE after lf_special_attach()
 */
gboolean
lf_special_is_attached(LfSession *session);

G_END_DECLS

#endif /* LF_SPECIAL_H */
