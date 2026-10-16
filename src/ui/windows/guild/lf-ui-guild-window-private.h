/*
 * lf-ui-guild-window-private.h - the guild window's gate of the crafting stations (U6.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  M5 opened the spellmaker, the
 * potion maker and the item maker only with debug.spellmaker-anywhere;
 * from M6 a guild member whose rank allows it opens them through the
 * guild window (DoGuildService).  The window grants the station for the
 * session tick in which it opens it, so the key bindings still refuse
 * them later.
 */

#ifndef LF_UI_GUILD_WINDOW_PRIVATE_H
#define LF_UI_GUILD_WINDOW_PRIVATE_H

#include "ui/windows/lf-ui-windows-private.h"

G_BEGIN_DECLS

/* the guild window opened station @kind in the current tick */
G_GNUC_INTERNAL gboolean
lf_ui_guild_window_grants_station(
	LfUiWindows    *w,
	LfUiWindowKind  kind
);

G_END_DECLS

#endif /* LF_UI_GUILD_WINDOW_PRIVATE_H */
