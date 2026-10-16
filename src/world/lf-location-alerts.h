/*
 * lf-location-alerts.h - "You are entering ..." and dungeon flavour text
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's
 * PlayerEnterExit.PlayerGPS_OnEnterLocationRect (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop): arriving at a location outside
 * puts a line on the HUD.  See docs/world/location-alerts.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LOCATION_ALERTS_H
#define LF_LOCATION_ALERTS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_LOCATION_ALERTS_FLAVOUR_FIRST:
 *
 * TEXT.RSC record of the first dungeon flavour set (500 + the dungeon
 * type); the second set starts at %LF_LOCATION_ALERTS_FLAVOUR_SECOND.
 */
#define LF_LOCATION_ALERTS_FLAVOUR_FIRST (500)

/**
 * LF_LOCATION_ALERTS_FLAVOUR_SECOND:
 *
 * TEXT.RSC record of the second dungeon flavour set (520 + the
 * dungeon type).
 */
#define LF_LOCATION_ALERTS_FLAVOUR_SECOND (520)

/**
 * LF_LOCATION_ALERTS_SECONDS:
 *
 * How long an entering line stays (DFU shows it two seconds, the
 * dungeon flavour three).
 */
#define LF_LOCATION_ALERTS_SECONDS (3.0)

#define LF_TYPE_LOCATION_ALERTS (lf_location_alerts_get_type())

G_DECLARE_FINAL_TYPE(LfLocationAlerts, lf_location_alerts, LF, LOCATION_ALERTS, GObject)

/**
 * LfLocationAlerts:
 *
 * One per #LfSession (lf_location_alerts_attach()).  On every
 * %LF_HOOK_LOCATION_ENTER of the exterior (fields "map-x", "map-y"):
 *
 * - dungeons (labyrinths, keeps, ruins) and graveyards: two flavour
 *   lines, TEXT.RSC records 500 and 520 plus the dungeon type, one
 *   subrecord of each (chosen from the map pixel and the day, so runs
 *   repeat; DFU draws them at random);
 * - covens and the player's ship: nothing;
 * - any other location: "You are entering NAME." (librefall's words).
 *
 * The lines go to the session's message line (lf_session_post_message_for())
 * and to #LfLocationAlerts::alert.  Inside, nothing is said.
 */

/**
 * LfLocationAlerts::alert:
 * @alerts: the #LfLocationAlerts
 * @text: the line
 *
 * A line was posted.
 */

/**
 * lf_location_alerts_attach:
 * @session: an #LfSession
 *
 * Creates the session's alerts once (later calls return them) and
 * connects them to the location-enter hook.
 *
 * Returns: (transfer none): the session's alerts
 */
LfLocationAlerts *
lf_location_alerts_attach(LfSession *session);

/**
 * lf_location_alerts_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the alerts of @session
 */
LfLocationAlerts *
lf_location_alerts_get_for_session(LfSession *session);

/**
 * lf_location_alerts_describe:
 * @self: an #LfLocationAlerts
 * @map_x: a map pixel column
 * @map_y: a map pixel row
 *
 * The lines arriving at the pixel's location would post.
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   lines, %NULL for no location or none to say
 */
gchar **
lf_location_alerts_describe(
	LfLocationAlerts *self,
	gint              map_x,
	gint              map_y
);

/**
 * lf_location_alerts_get_count:
 * @self: an #LfLocationAlerts
 *
 * Returns: lines posted since the session started
 */
guint
lf_location_alerts_get_count(LfLocationAlerts *self);

G_END_DECLS

#endif /* LF_LOCATION_ALERTS_H */
