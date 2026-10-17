/*
 * lf-ui-gear-private.h - the gear tiers' parts of the item windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1.  Not installed, not scanned.  The inventory and loot
 * windows, the trade window and the action bars call these to frame
 * tiered items and to fill the info box.
 */

#ifndef LF_UI_GEAR_PRIVATE_H
#define LF_UI_GEAR_PRIVATE_H

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

G_BEGIN_DECLS

/* the item services' buttons of an info box */
#define LF_UI_GEAR_SERVICE_BUTTONS (10)

/* TRUE with loot.tiers on (the windows' gear parts show) */
G_GNUC_INTERNAL gboolean
lf_ui_gear_tiers_on(LfUiWindows *w);

/*
 * four one-unit edges "<name>Edge0" .. "<name>Edge3" inside @parent
 * (anchored to its sides, above its other parts at @level), hidden
 */
G_GNUC_INTERNAL void
lf_ui_gear_border_build(
	LfUiWindows  *w,
	const gchar  *name,
	LfUiFrame    *parent,
	gint          level,
	GError      **error
);

/* shows the edges in @item's tier colour; hides them for NULL, an
 * untiered item or with loot.tiers off */
G_GNUC_INTERNAL void
lf_ui_gear_border_show(
	LfUiWindows *w,
	const gchar *name,
	LfItem      *item
);

/*
 * the info box's gear parts inside @box: "<prefix>InfoName" (the name in
 * the tier's colour) and the service buttons "<prefix>InfoGear0" .. ,
 * each running @action with @action_base + its index; hidden
 */
G_GNUC_INTERNAL void
lf_ui_gear_info_build(
	LfUiWindows    *w,
	const gchar    *prefix,
	LfUiFrame      *box,
	LfUiWinAction   action,
	gint            action_base,
	GError        **error
);

/*
 * fills the info box for @item: TRUE when it is a gear item with
 * loot.tiers on (the name, @text's other lines plus the tier lines, the
 * services fitting the place); FALSE leaves the classic box (InfoName
 * and the buttons hidden), the caller sets InfoText to @text
 */
G_GNUC_INTERNAL gboolean
lf_ui_gear_info_refresh(
	LfUiWindows *w,
	const gchar *prefix,
	LfItem      *item,
	const gchar *text
);

/*
 * runs the service of button @index of the box last refreshed for
 * @item; returns the message to show (transfer full), NULL when the
 * button holds nothing
 */
G_GNUC_INTERNAL gchar *
lf_ui_gear_info_run(
	LfUiWindows *w,
	const gchar *prefix,
	LfItem      *item,
	guint        index
);

G_END_DECLS

#endif /* LF_UI_GEAR_PRIVATE_H */
