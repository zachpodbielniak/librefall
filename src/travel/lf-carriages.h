/*
 * lf-carriages.h - gate carriages: a driver at every walled city's gate sells fares
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.2.  Re-derived from the behaviour of Immersive Travel
 * (kkgobkk; its only licence is a permission given to Daggerfall
 * Online's author, so nothing of it is ported) as Daggerfall Online's
 * bible describes it: a carriage team and a driver stand outside the
 * gate of every walled city - the four gate blocks WALLAA08 .. WALLAA11
 * with our own records laid on them through the world-data layer
 * (M9, #LfWorldData) - and the driver (faction
 * %LF_CARRIAGE_DRIVER_FACTION) sells fares to the other cities: the
 * nights at inns of a cautious trip plus a daily fee.  The ride is
 * fast travel or a real-time journey by carriage.  See
 * docs/travel/carriages.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CARRIAGES_H
#define LF_CARRIAGES_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_CARRIAGE_DRIVER_FACTION:
 * The faction id of the carriage drivers' person flats (the id
 * Immersive Travel registers, kept so its drivers and ours agree).
 */
#define LF_CARRIAGE_DRIVER_FACTION (8642)

/**
 * LF_CARRIAGE_DAILY_FEE:
 * Gold the driver charges for every day on the road and one more.
 */
#define LF_CARRIAGE_DAILY_FEE (10)

/**
 * LF_CARRIAGE_MAX_FARES:
 * Destinations a driver offers: the nearest cities.
 */
#define LF_CARRIAGE_MAX_FARES (12)

/**
 * LF_CARRIAGE_OWNER:
 * The world-data owner of the carriage records.
 */
#define LF_CARRIAGE_OWNER "carriages"

/**
 * LfCarriageFare:
 * @name: (not nullable): the destination city
 * @map_x: its map pixel X
 * @map_y: its map pixel Y
 * @days: days on the road (a cautious trip with inns)
 * @minutes: game minutes of the trip
 * @gold: the fare: the inn nights plus %LF_CARRIAGE_DAILY_FEE per day
 *   and one
 * One destination a driver sells.  Reference-counted, immutable.
 */
typedef struct {
	gchar *name;
	gint   map_x;
	gint   map_y;
	gint   days;
	gint   minutes;
	gint   gold;
} LfCarriageFare;

GType lf_carriage_fare_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CARRIAGE_FARE (lf_carriage_fare_get_type())

/**
 * lf_carriage_fare_copy:
 * @fare: a fare
 * Returns: (transfer full): a copy
 */
LfCarriageFare *
lf_carriage_fare_copy(const LfCarriageFare *fare);

/**
 * lf_carriage_fare_free:
 * @fare: (nullable): a fare
 */
void
lf_carriage_fare_free(LfCarriageFare *fare);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfCarriageFare, lf_carriage_fare_free)

#define LF_TYPE_CARRIAGES (lf_carriages_get_type())

G_DECLARE_FINAL_TYPE(LfCarriages, lf_carriages, LF, CARRIAGES, GObject)

/**
 * LfCarriages:
 * The session's gate carriages (object data of the session).  With
 * `travel.carriages` the gate blocks are patched when it attaches (and
 * when the option is switched on); a click on a driver
 * (%LF_HOOK_NPC_CLICKED, faction %LF_CARRIAGE_DRIVER_FACTION) is
 * consumed and #LfCarriages::fare-requested asks the presentation for
 * the fare menu.
 */

/**
 * LfCarriages::fare-requested:
 * @carriages: the #LfCarriages
 * The player spoke to a driver.
 */

/**
 * lf_carriages_attach:
 * @session: a session
 * Returns: (transfer none): the session's carriages
 */
LfCarriages *
lf_carriages_attach(LfSession *session);

/**
 * lf_carriages_get_for_session:
 * @session: a session
 * Returns: (transfer none) (nullable): the session's carriages
 */
LfCarriages *
lf_carriages_get_for_session(LfSession *session);

/**
 * lf_carriages_is_gate_block:
 * @name: an RMB block name
 * Returns: %TRUE for the four city gate blocks (any case)
 */
gboolean
lf_carriages_is_gate_block(const gchar *name);

/**
 * lf_carriages_install:
 * @self: the carriages
 * @error: return location for a #GError
 * Lays the carriage records (a driver and the team) outside the gate of
 * each gate block BLOCKS.BSA (or a mod) serves, the gate's side read
 * from a city that uses the block, and registers the patched blocks
 * with the world-data layer under %LF_CARRIAGE_OWNER.  Exterior blocks
 * loaded later see them.  Installing again replaces them.
 * Returns: the gates patched, -1 with an error when no block could be
 *   read
 */
gint
lf_carriages_install(
	LfCarriages  *self,
	GError      **error
);

/**
 * lf_carriages_uninstall:
 * @self: the carriages
 * Removes the carriage records again.
 */
void
lf_carriages_uninstall(LfCarriages *self);

/**
 * lf_carriages_get_installed:
 * @self: the carriages
 * Returns: the gates patched now
 */
guint
lf_carriages_get_installed(LfCarriages *self);

/**
 * lf_carriages_list_fares:
 * @self: the carriages
 * @error: return location for a #GError
 * The fares from the player's map pixel: the %LF_CARRIAGE_MAX_FARES
 * nearest cities (the player's own excepted), nearest first.
 * Returns: (transfer full) (element-type LfCarriageFare) (nullable):
 *   the fares, %NULL with %LF_ERROR_NOT_ALLOWED outside
 */
GPtrArray *
lf_carriages_list_fares(
	LfCarriages  *self,
	GError      **error
);

/**
 * lf_carriages_ride:
 * @self: the carriages
 * @fare: a fare from lf_carriages_list_fares()
 * @realtime: %TRUE rides there in real time (a carriage journey, the
 *   inns paid by the fare), %FALSE travels at once (fast travel)
 * @error: return location for a #GError
 * Takes the fare's gold and sets out.  Nothing is paid when it cannot
 * set out.
 * Returns: %TRUE on the way (or arrived); %LF_ERROR_NOT_ALLOWED when
 *   the gold is short or travel is refused
 */
gboolean
lf_carriages_ride(
	LfCarriages           *self,
	const LfCarriageFare  *fare,
	gboolean               realtime,
	GError               **error
);

/**
 * lf_carriages_request_fare:
 * @self: the carriages
 * Emits #LfCarriages::fare-requested (a driver's click; scripts).
 */
void
lf_carriages_request_fare(LfCarriages *self);

G_END_DECLS

#endif /* LF_CARRIAGES_H */
