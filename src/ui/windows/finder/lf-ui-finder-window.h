/*
 * lf-ui-finder-window.h - the group finder window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  The group finder window (#LF_UI_WINDOW_KIND_FINDER):
 * choose a dungeon, a delve (with its tier) or a raid and the roles to
 * offer, queue, answer the group found, go into the instance or quit it.
 * The online feature gives it its #LfOnlineFinder and the game's side
 * (where the player stands, how to go in).  See docs/online/finder.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_FINDER_WINDOW_H
#define LF_UI_FINDER_WINDOW_H

#include <glib-object.h>
#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "online/lf-online-finder.h"

G_BEGIN_DECLS

/**
 * LF_UI_FINDER_WINDOW_NAME:
 *
 * The root frame of the group finder window.
 */
#define LF_UI_FINDER_WINDOW_NAME "FinderWindow"

/**
 * LfUiFinderEnterFunc:
 * @user_data: the data given to lf_ui_finder_window_set_finder()
 * @error: return location for a #GError
 *
 * Takes the player into the instance (the game's side).
 *
 * Returns: whether the player went in
 */
typedef gboolean (*LfUiFinderEnterFunc) (gpointer   user_data,
                                         GError   **error);

/**
 * lf_ui_finder_window_set_finder: (skip)
 * @ui: an #LfUiManager
 * @finder: (nullable): the client's finder view, %NULL when offline play
 *   ends
 * @enter: (nullable): what the Enter button does
 * @user_data: data for @enter
 * @destroy: (nullable): frees @user_data
 *
 * Gives the window its finder (the online feature does).  Without one
 * the window does not open.
 */
void
lf_ui_finder_window_set_finder(
	LfUiManager         *ui,
	LfOnlineFinder      *finder,
	LfUiFinderEnterFunc  enter,
	gpointer             user_data,
	GDestroyNotify       destroy
);

/**
 * lf_ui_finder_window_set_here:
 * @ui: an #LfUiManager
 * @map_x: the map pixel where the player stands, -1 for none
 * @map_y: the map pixel where the player stands, -1 for none
 * @name: (nullable): the location's name
 *
 * Where the player stands: the Here button makes it the activity.
 */
void
lf_ui_finder_window_set_here(
	LfUiManager *ui,
	gint         map_x,
	gint         map_y,
	const gchar *name
);

/**
 * lf_ui_finder_window_set_activity:
 * @ui: an #LfUiManager
 * @kind: the activity's kind
 * @map_x: its map pixel
 * @map_y: its map pixel
 * @tier: the delve tier (1 .. %LF_FINDER_DELVE_TIERS), else 0
 * @name: (nullable): its name
 *
 * Chooses the activity the Queue button queues for.
 *
 * Returns: whether the choice is an activity
 */
gboolean
lf_ui_finder_window_set_activity(
	LfUiManager  *ui,
	LfFinderKind  kind,
	gint          map_x,
	gint          map_y,
	guint         tier,
	const gchar  *name
);

/**
 * lf_ui_finder_window_set_roles:
 * @ui: an #LfUiManager
 * @roles: a role mask (bit `1 << role` of #LfBotRole)
 *
 * Chooses the roles the Queue button offers (and sends a role swap when
 * queued or in an instance).
 */
void
lf_ui_finder_window_set_roles(
	LfUiManager *ui,
	guint        roles
);

/**
 * lf_ui_finder_window_get_roles:
 * @ui: an #LfUiManager
 *
 * Returns: the roles the window offers
 */
guint
lf_ui_finder_window_get_roles(LfUiManager *ui);

/**
 * lf_ui_finder_window_open:
 * @ui: an #LfUiManager
 *
 * Opens (or refreshes) the group finder window; it is built the first
 * time.
 *
 * Returns: whether it is open
 */
gboolean
lf_ui_finder_window_open(LfUiManager *ui);

/**
 * lf_ui_finder_window_click:
 * @ui: an #LfUiManager
 * @part: a button of the window: "Kind", "Tier", "Where", "Here",
 *   "Tank", "Healer", "Damage", "Queue", "Leave", "Accept", "Decline",
 *   "Enter", "Quit", "Close"
 *
 * Clicks a shown button (scripts and tests).
 *
 * Returns: whether the button is there and shown
 */
gboolean
lf_ui_finder_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_finder_window_describe:
 * @finder: (nullable): a finder view
 *
 * Returns: (transfer full): the window's status line for @finder
 */
gchar *
lf_ui_finder_window_describe(LfOnlineFinder *finder);

G_END_DECLS

#endif /* LF_UI_FINDER_WINDOW_H */
