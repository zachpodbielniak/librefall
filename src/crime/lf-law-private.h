/*
 * lf-law-private.h - what the shops and the court window ask of the law
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.8 (m13-law).  Not installed and not introspected.  The
 * shops (lf-shop.c) mark what is shoplifted and refuse stolen goods
 * through these.
 */

#ifndef LF_LAW_PRIVATE_H
#define LF_LAW_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_law_check_sale:
 * A merchant is offered @items: with law.enabled and law.stolen-goods a
 * stolen piece is refused (LF_ERROR_NOT_ALLOWED, "The merchant will not
 * touch stolen goods."), and law.report-chance percent of the time the
 * merchant also reports a witnessed theft.  TRUE when the sale may go
 * on (no law, nothing stolen).
 */
G_GNUC_INTERNAL gboolean
lf_law_check_sale(
	LfSession  *session,
	GPtrArray  *items,
	GError    **error
);

/*
 * lf_law_note_taken:
 * @item was just stolen into @into (shoplifting, private furniture): it,
 * or the stack it merged into, is marked (with law.stolen-goods).
 */
G_GNUC_INTERNAL void
lf_law_note_taken(
	LfSession        *session,
	LfItem           *item,
	LfItemCollection *into
);

G_END_DECLS

#endif /* LF_LAW_PRIVATE_H */
