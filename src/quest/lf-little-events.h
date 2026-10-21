/*
 * lf-little-events.h - small outdoor events, and one week in a city
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.5). Re-derived. Our events, on the quest machine.
 * See docs/quests/little-events.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LITTLE_EVENTS_H
#define LF_LITTLE_EVENTS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_LITTLE_EVENTS_GAP_MIN:
 *
 * The shortest gap, in hours, before a weather roll.
 */
#define LF_LITTLE_EVENTS_GAP_MIN (9)

/**
 * LF_LITTLE_EVENTS_GAP_SPAN:
 *
 * Added to the minimum: a draw of 0 .. this value, so the gap is 9 .. 14 hours.
 */
#define LF_LITTLE_EVENTS_GAP_SPAN (5)

/**
 * LF_LITTLE_EVENTS_PLAGUE_DAYS:
 *
 * How long the one city event lasts.
 */
#define LF_LITTLE_EVENTS_PLAGUE_DAYS (7)

/**
 * LF_LITTLE_EVENTS_PLAGUE_LEVEL:
 *
 * The player level the city event requires.
 */
#define LF_LITTLE_EVENTS_PLAGUE_LEVEL (5)

#define LF_TYPE_LITTLE_EVENTS (lf_little_events_get_type())

G_DECLARE_FINAL_TYPE(LfLittleEvents, lf_little_events, LF, LITTLE_EVENTS, GObject)

/**
 * lf_little_events_attach:
 * @session: a session whose gameplay objects exist
 *
 * Returns: (transfer none): the session's object
 */
LfLittleEvents *
lf_little_events_attach(LfSession *session);

/**
 * lf_little_events_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfLittleEvents *
lf_little_events_get_for_session(LfSession *session);

/**
 * lf_little_events_decide:
 * @place_type: an #LfLocationType
 * @weather: an #LfWeatherType
 * @gap_hours: hours since the last roll
 * @interval_draw: 0 .. 5, the extra hours on top of 9
 * @chance_die: 1 .. 3; 3 is the miss (a 2/3 chance)
 *
 * The weather roll. A city, hamlet or village, a gap that has reached
 * 9 + @interval_draw, and a die of 1 or 2, picks the weather's event.
 * Anything else returns %NULL. This draws no random number.
 *
 * Returns: (transfer none) (nullable): the quest id, or %NULL
 */
const gchar *
lf_little_events_decide(
	gint place_type,
	gint weather,
	gint gap_hours,
	gint interval_draw,
	gint chance_die
);

/**
 * lf_little_events_apply:
 * @self: a little-events object
 * @place_type: an #LfLocationType
 * @weather: an #LfWeatherType
 * @gap_hours: hours since the last roll
 * @interval_draw: 0 .. 5
 * @chance_die: 1 .. 3
 * @error: return location for a #GError
 *
 * What a tick calls after it has read the world: lf_little_events_decide(),
 * then that quest on the machine. The option off does nothing.
 *
 * Returns: %TRUE when an event is running
 */
gboolean
lf_little_events_apply(
	LfLittleEvents  *self,
	gint             place_type,
	gint             weather,
	gint             gap_hours,
	gint             interval_draw,
	gint             chance_die,
	GError         **error
);

/**
 * lf_little_events_poll:
 * @self: a little-events object
 *
 * The tick. The first call only arms the clock. A gap under 9 hours
 * does nothing. The option off does nothing.
 *
 * Returns: %TRUE when this call started an event
 */
gboolean
lf_little_events_poll(LfLittleEvents *self);

/**
 * lf_little_events_begin_plague:
 * @self: a little-events object
 * @level: the player's level
 * @place_type: an #LfLocationType
 * @city: the city name
 * @error: return location for a #GError
 *
 * One city in the current region, for %LF_LITTLE_EVENTS_PLAGUE_DAYS days,
 * and only at level %LF_LITTLE_EVENTS_PLAGUE_LEVEL or more. A second city
 * is refused while the week runs. The option off does nothing.
 *
 * Returns: %TRUE when the week is running
 */
gboolean
lf_little_events_begin_plague(
	LfLittleEvents  *self,
	gint             level,
	gint             place_type,
	const gchar     *city,
	GError         **error
);

/**
 * lf_little_events_plague_city:
 * @self: a little-events object
 *
 * Returns: (transfer none) (nullable): the city, or %NULL
 */
const gchar *
lf_little_events_plague_city(LfLittleEvents *self);

/**
 * lf_little_events_plague_days:
 * @self: a little-events object
 *
 * Returns: days left, 0 when none is running
 */
gint
lf_little_events_plague_days(LfLittleEvents *self);

G_END_DECLS

#endif /* LF_LITTLE_EVENTS_H */
