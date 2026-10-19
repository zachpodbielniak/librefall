/*
 * lf-ui-loot-filter-private.h - the loot filter's bits of the item lists
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.4.  Not installed.
 */

#ifndef LF_UI_LOOT_FILTER_PRIVATE_H
#define LF_UI_LOOT_FILTER_PRIVATE_H

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

G_BEGIN_DECLS

/* tints the border edges of the list row @name in the colour of the loot
 * filter rule that matches @item (a highlight over the tier colour);
 * does nothing without a colour */
G_GNUC_INTERNAL void
lf_ui_loot_filter_highlight(
	LfUiWindows  *w,
	const gchar  *name,
	LfLootSystem *loot,
	LfContainer  *container,
	LfItem       *item
);

G_END_DECLS

#endif /* LF_UI_LOOT_FILTER_PRIVATE_H */
