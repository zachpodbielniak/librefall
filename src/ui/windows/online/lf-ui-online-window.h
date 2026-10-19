/*
 * lf-ui-online-window.h - the online window: server, account, log in
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  The connect window of the "online" feature: the
 * server, the account and the display name (each edited in the input
 * box and kept in the user's configuration), the connection's state or
 * the server's refusal (the version notice among them), and Log in
 * (asks the password in a masked box), Register, Guest, Disconnect and
 * Close.  See docs/manual/online.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ONLINE_WINDOW_H
#define LF_UI_ONLINE_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "online/lf-online-client.h"

G_BEGIN_DECLS

/**
 * LF_UI_ONLINE_WINDOW_NAME:
 * The window's root (%LF_UI_WINDOW_KIND_ONLINE).  Its parts:
 * "OnlineWindowTitle", "OnlineWindowServerLabel" / "...ServerValue",
 * "OnlineWindowAccountLabel" / "...AccountValue",
 * "OnlineWindowNameLabel" / "...NameValue", "OnlineWindowMods0" and
 * "OnlineWindowMods1" (the realm's server mods, M16 U16.5),
 * "OnlineWindowStatus0" and "OnlineWindowStatus1", and the buttons "OnlineWindowLogin",
 * "OnlineWindowRegister", "OnlineWindowGuest", "OnlineWindowDisconnect",
 * "OnlineWindowRealty" (M18 U18.3: opens the realty window while online)
 * and "OnlineWindowClose".
 */
#define LF_UI_ONLINE_WINDOW_NAME "OnlineWindow"

/**
 * lf_ui_online_window_set_client:
 * @ui: the UI manager
 * @client: (nullable): the online feature's client
 * @config: (nullable): the configuration holding online.*
 *
 * What the window shows and drives (kept with references); the feature
 * hands them over when it activates and clears them when it stops.
 */
void
lf_ui_online_window_set_client(
	LfUiManager    *ui,
	LfOnlineClient *client,
	LfConfig       *config
);

/**
 * lf_ui_online_window_get_client:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the client
 */
LfOnlineClient *
lf_ui_online_window_get_client(LfUiManager *ui);

/**
 * lf_ui_online_window_open:
 * @ui: the UI manager (with the game's windows installed)
 *
 * Opens the window (built on first use).
 *
 * Returns: %FALSE without a client or windows
 */
gboolean
lf_ui_online_window_open(LfUiManager *ui);

/**
 * lf_ui_online_window_connect:
 * @ui: the UI manager
 * @mode: how to log in
 * @secret: (nullable): the password for login and register
 *
 * Connects to online.server with online.account and
 * online.display-name, as the window's buttons do.
 *
 * Returns: %FALSE when there is no client, no server, or a connection is
 *   already open; the status line says why
 */
gboolean
lf_ui_online_window_connect(
	LfUiManager  *ui,
	LfOnlineMode  mode,
	const gchar  *secret
);

/**
 * lf_ui_online_window_click:
 * @ui: the UI manager
 * @part: a button part after the window name ("Guest", "Close", ...)
 *
 * Clicks a shown button (scripts and tests).
 *
 * Returns: %FALSE when the window is closed or the part is not a shown
 *   button
 */
gboolean
lf_ui_online_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_online_window_describe:
 * @client: (nullable): a client
 * @config: (nullable): the configuration
 *
 * The status the window and the HUD show: "Not connected.",
 * "Connecting to HOST...", "Online in REALM as NAME.", the refusal...
 *
 * Returns: (transfer full): the text
 */
gchar *
lf_ui_online_window_describe(
	LfOnlineClient *client,
	LfConfig       *config
);

/**
 * lf_ui_online_window_describe_mods:
 * @client: (nullable): a client
 *
 * The realm's server mods as the window shows them ("Server mods:
 * example-server-lua 0.1.0 (needs example-lua)."), "" before a server
 * sent its manifest (M16 U16.5).
 *
 * Returns: (transfer full): the text
 */
gchar *
lf_ui_online_window_describe_mods(LfOnlineClient *client);

G_END_DECLS

#endif /* LF_UI_ONLINE_WINDOW_H */
