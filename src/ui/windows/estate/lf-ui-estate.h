/*
 * lf-ui-estate.h - the property market, properties, business and
 *   ledger windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  Four 320x200 windows on one layout: a title, an
 * information line, ten rows a page (a label and up to two buttons), a
 * status line, a row of six tool buttons and Previous / Next / Close
 * with buttons to the other three windows.  They are built the first
 * time one opens (lf_ui_windows_open() of their kinds), so they need no
 * line in lf_ui_windows_install().  The "holdings" action opens the
 * properties window.  Frame names and layout: docs/economy/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ESTATE_H
#define LF_UI_ESTATE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_PROPERTY_MARKET_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_PROPERTY_MARKET.
 */
#define LF_UI_PROPERTY_MARKET_WINDOW_NAME "PropertyMarketWindow"

/**
 * LF_UI_PROPERTIES_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_PROPERTIES.
 */
#define LF_UI_PROPERTIES_WINDOW_NAME "PropertiesWindow"

/**
 * LF_UI_BUSINESS_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_BUSINESS.
 */
#define LF_UI_BUSINESS_WINDOW_NAME "BusinessWindow"

/**
 * LF_UI_LEDGER_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_LEDGER.
 */
#define LF_UI_LEDGER_WINDOW_NAME "LedgerWindow"

/**
 * LF_UI_ESTATE_ROWS:
 * Rows on a page of the estate windows.
 */
#define LF_UI_ESTATE_ROWS (10)

/**
 * LF_UI_ESTATE_TOOLS:
 * Tool buttons of the estate windows.
 */
#define LF_UI_ESTATE_TOOLS (6)

/**
 * lf_ui_estate_is_kind:
 * @kind: a window kind
 *
 * Returns: %TRUE for the four estate windows
 */
gboolean
lf_ui_estate_is_kind(LfUiWindowKind kind);

/**
 * lf_ui_estate_ensure:
 * @ui: the UI manager (with the windows installed)
 *
 * Builds the four windows hidden when they do not exist yet
 * (lf_ui_windows_open() calls it for their kinds).
 *
 * Returns: %TRUE when they exist
 */
gboolean
lf_ui_estate_ensure(LfUiManager *ui);

/**
 * lf_ui_estate_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "holdings" opens the properties window (or closes an open estate
 * window); with estate, business and investments all off it says so on
 * the message line.
 *
 * Returns: %TRUE when @action was "holdings"
 */
gboolean
lf_ui_estate_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_estate_get_row:
 * @ui: the UI manager
 * @kind: one of the estate window kinds
 * @row: a row of the page shown (0 .. %LF_UI_ESTATE_ROWS - 1)
 *
 * Returns: (transfer full) (nullable): the row's label, %NULL for an
 *   empty row or a closed window
 */
gchar *
lf_ui_estate_get_row(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           row
);

/**
 * lf_ui_estate_get_status:
 * @ui: the UI manager
 * @kind: one of the estate window kinds
 *
 * Returns: (transfer none) (nullable): the window's status line
 */
const gchar *
lf_ui_estate_get_status(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

G_END_DECLS

#endif /* LF_UI_ESTATE_H */
