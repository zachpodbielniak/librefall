/*
 * lf-pickup-feed.h - the items and gold the player takes, in a corner
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  A scrolling feed (libregnum's #LrgFeed) of what the
 * player picks up: one row per item name, gold summed in one row, rows
 * of the same thing merged while shown.  See docs/ui/hud-pieces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PICKUP_FEED_H
#define LF_PICKUP_FEED_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_PICKUP_FEED_ROWS:
 *
 * Rows the feed shows at once.
 */
#define LF_PICKUP_FEED_ROWS (6)

/**
 * LF_PICKUP_FEED_SECONDS:
 *
 * How long a row stays (merging restarts it).
 */
#define LF_PICKUP_FEED_SECONDS (4.0)

#define LF_TYPE_PICKUP_FEED (lf_pickup_feed_get_type())

G_DECLARE_FINAL_TYPE(LfPickupFeed, lf_pickup_feed, LF, PICKUP_FEED, GObject)

/**
 * LfPickupFeed:
 *
 * The feed's rows, oldest first.  #LfHud pushes every
 * %LF_HOOK_ITEM_PICKED_UP into it.
 *
 * Signals: #LfPickupFeed::changed when rows came, merged or went.
 */

/**
 * LfPickupFeed::changed:
 * @self: the feed
 */

/**
 * lf_pickup_feed_new:
 *
 * Returns: (transfer full): an empty feed of %LF_PICKUP_FEED_ROWS rows
 */
LfPickupFeed *
lf_pickup_feed_new(void);

/**
 * lf_pickup_feed_push:
 * @self: an #LfPickupFeed
 * @name: the item's name ("Iron Dagger"; ignored for gold)
 * @count: the stack size, or gold pieces for currency
 * @group: the item's group (%LF_ITEM_GROUP_CURRENCY sums gold)
 *
 * Returns: %TRUE when a row was added or merged
 */
gboolean
lf_pickup_feed_push(
	LfPickupFeed *self,
	const gchar  *name,
	gint64        count,
	LfItemGroup   group
);

/**
 * lf_pickup_feed_update:
 * @self: an #LfPickupFeed
 * @delta: seconds passed
 */
void
lf_pickup_feed_update(
	LfPickupFeed *self,
	gdouble       delta
);

/**
 * lf_pickup_feed_get_count:
 * @self: an #LfPickupFeed
 *
 * Returns: the rows shown
 */
guint
lf_pickup_feed_get_count(LfPickupFeed *self);

/**
 * lf_pickup_feed_get_line:
 * @self: an #LfPickupFeed
 * @index: 0 for the oldest
 *
 * Returns: (transfer full) (nullable): the row's text ("+ Iron Dagger",
 *   "+ Arrow x 30", "+ 50 gold")
 */
gchar *
lf_pickup_feed_get_line(
	LfPickupFeed *self,
	guint         index
);

/**
 * lf_pickup_feed_get_alpha:
 * @self: an #LfPickupFeed
 * @index: 0 for the oldest
 *
 * Returns: the row's opacity (it fades over its last second)
 */
gfloat
lf_pickup_feed_get_alpha(
	LfPickupFeed *self,
	guint         index
);

/**
 * lf_pickup_feed_clear:
 * @self: an #LfPickupFeed
 */
void
lf_pickup_feed_clear(LfPickupFeed *self);

G_END_DECLS

#endif /* LF_PICKUP_FEED_H */
