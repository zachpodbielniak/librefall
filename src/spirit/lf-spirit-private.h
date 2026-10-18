/*
 * lf-spirit-private.h - LfSpirit's presentation slot (not installed)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.6.  lf-spirit-draw.c keeps its GPU objects in the spirit
 * through these, so lf-spirit.c stays free of graphics.
 */

#ifndef LF_SPIRIT_PRIVATE_H
#define LF_SPIRIT_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the presentation's data, NULL until lf_spirit_draw() makes it */
gpointer
lf_spirit_get_view_private(LfSpirit *self);

/* replaces (and frees) the presentation's data */
void
lf_spirit_set_view_private(
	LfSpirit       *self,
	gpointer        view,
	GDestroyNotify  view_free
);

G_END_DECLS

#endif /* LF_SPIRIT_PRIVATE_H */
