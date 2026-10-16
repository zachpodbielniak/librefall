/*
 * lf-ui-guild-window.h - the guild service popup
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.2 (m6-society), porting
 * Daggerfall Unity's DaggerfallGuildServicePopupWindow (join, talk,
 * training, quests, spells, the crafting stations, healing, donations,
 * magic items) (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop). See docs/society/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_GUILD_WINDOW_H
#define LF_UI_GUILD_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

/**
 * LF_UI_GUILD_SERVICES_NAME:
 *
 * Global name of the guild service popup root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_GUILD_SERVICES).
 */
#define LF_UI_GUILD_SERVICES_NAME "GuildServicesWindow"

/**
 * lf_ui_guild_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the guild service popup hidden as the frame tree
 * %LF_UI_GUILD_SERVICES_NAME (strata fullscreen, the classic 320x200
 * panel "GuildServicesWindowPanel").  lf_ui_windows_install() calls it;
 * the M6 contract builds the empty root, U6.2 (m6-society) its layout.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_guild_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_guild_window_open:
 * @ui: the UI manager
 * @npc: the guild, temple or order member
 * @error: return location for a #GError
 *
 * Opens the popup with the member's services
 * (lf_guild_manager_get_npc_services()).
 *
 * Returns: %TRUE when the popup opened
 */
gboolean
lf_ui_guild_window_open(
	LfUiManager  *ui,
	LfNpc        *npc,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_GUILD_WINDOW_H */
