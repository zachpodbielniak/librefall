/*
 * lf-ui-merchant-window.h - the shopkeeper's services and the trade
 * window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.5 (m6-economy), porting
 * Daggerfall Unity's DaggerfallMerchantServicePopupWindow and
 * DaggerfallTradeWindow (buy, sell, repair, identify, the cost box, the
 * shop quality message) (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop). See docs/economy/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_MERCHANT_WINDOW_H
#define LF_UI_MERCHANT_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

/**
 * LF_UI_MERCHANT_SERVICES_NAME:
 *
 * Global name of the merchant services popup root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_MERCHANT_SERVICES).
 */
#define LF_UI_MERCHANT_SERVICES_NAME "MerchantServicesWindow"

/**
 * LF_UI_TRADE_WINDOW_NAME:
 *
 * Global name of the trade window root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_TRADE).
 */
#define LF_UI_TRADE_WINDOW_NAME "TradeWindow"

/**
 * lf_ui_merchant_services_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the service popup (talk, sell, buy, repair, identify, exit)
 * hidden as the frame tree %LF_UI_MERCHANT_SERVICES_NAME (strata
 * fullscreen, the classic 320x200 panel "MerchantServicesWindowPanel").
 * lf_ui_windows_install() calls it; the M6 contract builds the empty
 * root, U6.5 (m6-economy) its layout.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_merchant_services_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_trade_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the trade window hidden as the frame tree
 * %LF_UI_TRADE_WINDOW_NAME (strata fullscreen, the classic 320x200 panel
 * "TradeWindowPanel").  lf_ui_windows_install() calls it; the M6
 * contract builds the empty root, U6.5 (m6-economy) its layout.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_trade_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_merchant_services_open:
 * @ui: the UI manager
 * @npc: the shopkeeper
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the popup opened
 */
gboolean
lf_ui_merchant_services_open(
	LfUiManager  *ui,
	LfNpc        *npc,
	GError      **error
);

/**
 * lf_ui_trade_window_open:
 * @ui: the UI manager
 * @mode: what the window does
 * @building_key: the shop (its #LfShop and quality)
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the window opened; %LF_ERROR_NOT_ALLOWED when the
 *   shop does not trade that way
 */
gboolean
lf_ui_trade_window_open(
	LfUiManager  *ui,
	LfTradeMode   mode,
	gint          building_key,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_MERCHANT_WINDOW_H */
