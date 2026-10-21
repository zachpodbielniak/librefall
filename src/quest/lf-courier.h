/*
 * lf-courier.h - a press pass, four jobs, seven side jobs, and a sheet
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.5). Re-derived. Our paper, written from the living world.
 * See docs/quests/courier.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_COURIER_H
#define LF_COURIER_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_COURIER_CITY:
 *
 * The one city whose printer sells the pass.
 */
#define LF_COURIER_CITY "Daggerfall"

/**
 * LF_COURIER_PASS_NAME:
 *
 * The inventory item the printer sells, and the bookseller's shelf token
 * of the same name. The token costs nothing; the sale charges
 * %LF_COURIER_PASS_PRICE.
 */
#define LF_COURIER_PASS_NAME "Press Pass"

/**
 * LF_COURIER_PASS_PRICE:
 *
 * What the printer asks for the pass.
 */
#define LF_COURIER_PASS_PRICE (40)

/**
 * LF_COURIER_MAIN_COUNT:
 *
 * Jobs on the main line, in order.
 */
#define LF_COURIER_MAIN_COUNT (4)

/**
 * LF_COURIER_SIDE_COUNT:
 *
 * Side jobs. They do not depend on the main line.
 */
#define LF_COURIER_SIDE_COUNT (7)

#define LF_TYPE_COURIER (lf_courier_get_type())

G_DECLARE_FINAL_TYPE(LfCourier, lf_courier, LF, COURIER, GObject)

/**
 * lf_courier_attach:
 * @session: a session whose gameplay objects exist
 *
 * Returns: (transfer none): the session's object
 */
LfCourier *
lf_courier_attach(LfSession *session);

/**
 * lf_courier_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfCourier *
lf_courier_get_for_session(LfSession *session);

/**
 * lf_courier_buy:
 * @self: a courier object
 * @error: return location for a #GError
 *
 * Sells the pass only when the player is in %LF_COURIER_CITY.
 * Anywhere else, including a name that merely starts the same way,
 * the purse does not change. The option off does nothing.
 *
 * Returns: %TRUE when the pass was sold
 */
gboolean
lf_courier_buy(
	LfCourier  *self,
	GError    **error
);

/**
 * lf_courier_sell_pass:
 * @self: a courier object
 * @city: the city the printer is in
 * @error: return location for a #GError
 *
 * The sale itself, after lf_courier_buy() has checked the player's city.
 * @city must be %LF_COURIER_CITY. The option off does nothing.
 *
 * Returns: %TRUE when the pass was sold
 */
gboolean
lf_courier_sell_pass(
	LfCourier    *self,
	const gchar  *city,
	GError      **error
);

/**
 * lf_courier_start_main:
 * @self: a courier object
 * @beat: 0 .. %LF_COURIER_MAIN_COUNT - 1, the next beat only
 * @error: return location for a #GError
 *
 * Returns: the run's uid, or 0 when refused
 */
guint64
lf_courier_start_main(
	LfCourier  *self,
	gint        beat,
	GError    **error
);

/**
 * lf_courier_start_side:
 * @self: a courier object
 * @index: 0 .. %LF_COURIER_SIDE_COUNT - 1
 * @error: return location for a #GError
 *
 * Returns: the run's uid, or 0 when refused
 */
guint64
lf_courier_start_side(
	LfCourier  *self,
	gint        index,
	GError    **error
);

/**
 * lf_courier_side_count:
 *
 * Returns: %LF_COURIER_SIDE_COUNT
 */
gint
lf_courier_side_count(void);

/**
 * lf_courier_compose_issue:
 * @self: a courier object
 *
 * One issue of our paper. The sentences come from a raid, a guild rank
 * and a voyage the living world already has. The option off returns %NULL.
 *
 * Returns: (transfer full) (nullable): the issue text
 */
gchar *
lf_courier_compose_issue(LfCourier *self);

/**
 * lf_courier_get_place:
 * @self: a courier object
 *
 * The city remembered from location-enter (and from new-game, which is
 * emitted after that). When none was remembered, the live location.
 *
 * Returns: (transfer none) (nullable): the city name
 */
const gchar *
lf_courier_get_place(LfCourier *self);

/**
 * lf_courier_add_to_stock:
 * @session: the session
 * @stock: a shop's stock
 * @building_type: the building's type
 *
 * A bookseller in %LF_COURIER_CITY, while quests.courier is on, gains one
 * price-0 "Press Pass" token. The sale charges %LF_COURIER_PASS_PRICE.
 * Any other building, or any other city, is left alone.
 */
void
lf_courier_add_to_stock(
	LfSession        *session,
	LfItemCollection *stock,
	gint              building_type
);

/**
 * lf_courier_fulfill_purchase:
 * @session: the session
 * @stock: the shop stock the token came from
 * @items: (element-type LfItem): the basket
 * @error: return location for a #GError
 *
 * The trade window's buy path. A basket that is not the price-0 press
 * pass token is left to the shop. The token is removed and
 * lf_courier_sell_pass() sells the real pass. A mixed basket is refused.
 *
 * Returns: -1 when the basket is not ours, 0 when the sale failed, 1
 *   when this function handled it
 */
gint
lf_courier_fulfill_purchase(
	LfSession         *session,
	LfItemCollection  *stock,
	GPtrArray         *items,
	GError           **error
);

G_END_DECLS

#endif /* LF_COURIER_H */
