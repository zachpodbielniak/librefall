/*
 * lf-special-private.h - internals shared by the lane special files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_SPECIAL_PRIVATE_H
#define LF_SPECIAL_PRIVATE_H

#include "librefall.h"
#include "magic/special/lf-curses.h"
#include "magic/special/lf-daedra.h"
#include "magic/special/lf-special.h"
#include "magic/artifacts/lf-artifacts.h"

G_BEGIN_DECLS

/* object data keys of the session (until the session owns the objects) */
#define LF_SPECIAL_CURSES_KEY    "lf-special-curses"
#define LF_SPECIAL_SUMMONING_KEY "lf-special-daedra-summoning"

/*
 * lf_curses_session_reset:
 * A new game (@load FALSE) or a load (@load TRUE): the keeper adopts the
 * player as found, unless a load just restored its section.
 */
void
lf_curses_session_reset(
	LfCurses *self,
	gboolean  load
);

/* GCompareFunc of GINT_TO_POINTER keys */
gint
lf_special_compare_ints(
	gconstpointer a,
	gconstpointer b
);

G_END_DECLS

#endif /* LF_SPECIAL_PRIVATE_H */
