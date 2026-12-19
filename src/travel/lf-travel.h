/*
 * lf-travel.h - fast travel: plan, pay, pass the time, arrive
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane travel (U8.1).  Daggerfall Unity's DaggerfallTravelPopUp
 * (performFastTravel, the gold check), DaggerfallUI's travel map
 * opening rules, PlayerGPS's discovered locations and StreamingWorld's
 * DirectionFromStartMarker arrival (PositionPlayerToLocation) (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/travel/fast-travel.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TRAVEL_H
#define LF_TRAVEL_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"
#include "travel/lf-travel-time.h"

G_BEGIN_DECLS

/**
 * LF_TRAVEL_ENEMY_RANGE:
 *
 * Enemies within this many metres keep the player from travelling
 * (GameManager.AreEnemiesNearby: 1024 classic units).
 */
#define LF_TRAVEL_ENEMY_RANGE (25.6)

/**
 * LfTravelResult:
 * @to_x: map pixel X the player arrived at
 * @to_y: map pixel Y
 * @minutes: game minutes the journey took (without the wait for the
 *   morning of a cautious arrival)
 * @gold_paid: gold taken from the player
 * @interrupted: an encounter stopped the trip before the destination
 * @at_location: the player arrived at a location (beside it, facing
 *   it, or on its nearest start marker for towns)
 * @side: which side of the location the player came in from: 0 north,
 *   1 south, 2 east, 3 west (-1 without a location)
 *
 * What lf_travel_execute() did.  Plain value type.
 */
typedef struct {
	gint     to_x;
	gint     to_y;
	gint     minutes;
	gint     gold_paid;
	gboolean interrupted;
	gboolean at_location;
	gint     side;
} LfTravelResult;

#define LF_TYPE_TRAVEL (lf_travel_get_type())

G_DECLARE_FINAL_TYPE(LfTravel, lf_travel, LF, TRAVEL, GObject)

/**
 * LfTravel:
 *
 * Fast travel for a session.  lf_travel_plan() computes a trip from the
 * player's map pixel with the popup's choices and what the player owns
 * (a horse or a small cart in the inventory, a ship: see
 * lf_travel_set_owns_ship()); lf_travel_execute() runs
 * DaggerfallTravelPopUp.performFastTravel:
 *
 * 1. the rules of the travel map: outside only, no enemy within
 *    %LF_TRAVEL_ENEMY_RANGE, a character harmed by sunlight cannot set
 *    out by day (%LF_ERROR_NOT_ALLOWED);
 * 2. %LF_HOOK_TRAVEL_REQUEST (decision; fields "destination",
 *    "region", "map-x", "map-y", "from-x", "from-y", "hour", "mode"
 *    ("fast"), "minutes", "days", "cost", "speed" ("cautious",
 *    "reckless"), "sleep" ("inn", "camp"), "transport" ("foot",
 *    "horse", "cart", "ship")); a deny vote refuses;
 * 3. the gold check and payment (%LF_ERROR_NOT_ALLOWED when short);
 * 4. with travel encounters on, lf_encounters_roll_travel_interruption()
 *    may cut the trip short in the wilderness;
 * 5. lf_world_teleport_map_pixel() to the destination and the arrival
 *    beside the location on the side the player came from, facing it
 *    (StreamingWorld.PositionPlayerToLocation with
 *    DirectionFromStartMarker; towns use the start marker nearest to
 *    that spot), or the pixel's centre without a location;
 * 6. a cautious traveller arrives rested (health, fatigue and, unless
 *    the career forbids it, magicka full);
 * 7. the clock advances by the trip, then a cautious arrival waits for
 *    07:10 rather than arriving at night, and a character harmed by
 *    sunlight always arrives after dusk;
 * 8. random encounters skip the travelled minutes
 *    (lf_encounters_prevent_spawns()), the skills are raised
 *    (lf_player_raise_skills()), the destination is discovered; an
 *    interrupted trip then spawns its encounter.
 *
 * #LfTravel::travelled follows.  Every random decision draws from the
 * session's #LfRandom.  GPU-free; the travel map window
 * (lf-ui-travel-map-window.h) is its presentation.
 */

/**
 * LfTravel::travelled:
 * @travel: the #LfTravel
 * @result: the #LfTravelResult
 *
 * A fast travel finished.
 */

/**
 * LfTravel::discovered:
 * @travel: the #LfTravel
 * @map_x: the location's map pixel X
 * @map_y: its map pixel Y
 *
 * A location was discovered for the first time (lf_travel_discover());
 * restoring a saved set emits nothing.
 */

/**
 * lf_travel_new:
 *
 * Returns: (transfer full): fast travel without encounters, passage by
 *   ship for hire, no ship owned
 */
LfTravel *
lf_travel_new(void);

/**
 * lf_travel_get_for_session:
 * @session: an #LfSession
 *
 * The session's fast travel: the same as lf_session_get_travel() (kept
 * for the travel lane's callers).  The session creates it with
 * `travel.random-encounters` and `travel.ship-passage` applied.
 *
 * Returns: (transfer none) (nullable): the fast travel
 */
LfTravel *
lf_travel_get_for_session(LfSession *session);

/**
 * lf_travel_set_encounters:
 * @self: an #LfTravel
 * @enabled: whether a trip can be interrupted by an encounter
 */
void
lf_travel_set_encounters(
	LfTravel *self,
	gboolean  enabled
);

/**
 * lf_travel_get_encounters:
 * @self: an #LfTravel
 *
 * Returns: whether trips can be interrupted
 */
gboolean
lf_travel_get_encounters(LfTravel *self);

/**
 * lf_travel_set_owns_ship:
 * @self: an #LfTravel
 * @owns: the player owns a ship (free passage)
 *
 * The bank sets it when the player buys or sells a ship (#LfBank);
 * scripts and tests may set it too.
 */
void
lf_travel_set_owns_ship(
	LfTravel *self,
	gboolean  owns
);

/**
 * lf_travel_get_owns_ship:
 * @self: an #LfTravel
 *
 * Returns: whether the player owns a ship
 */
gboolean
lf_travel_get_owns_ship(LfTravel *self);

/**
 * lf_travel_set_ship_passage:
 * @self: an #LfTravel
 * @allowed: a player without a ship may pay for passage
 *
 * %TRUE (the default, Daggerfall Unity): "by ship" is always offered,
 * a player without a ship pays %LF_TRAVEL_SHIP_COST per started 24
 * ocean pixels.  %FALSE: only an owned ship sails; lf_travel_plan()
 * refuses "by ship" otherwise.
 */
void
lf_travel_set_ship_passage(
	LfTravel *self,
	gboolean  allowed
);

/**
 * lf_travel_get_ship_passage:
 * @self: an #LfTravel
 *
 * Returns: whether passage can be bought
 */
gboolean
lf_travel_get_ship_passage(LfTravel *self);

/**
 * lf_travel_get_player_pixel:
 * @session: the session
 * @out_x: (out) (optional): map pixel X
 * @out_y: (out) (optional): map pixel Y
 *
 * TravelTimeCalculator.GetPlayerTravelPosition: the world's map pixel
 * (inside, the location's).
 *
 * Returns: %FALSE before the world has a space
 */
gboolean
lf_travel_get_player_pixel(
	LfSession *session,
	gint      *out_x,
	gint      *out_y
);

/**
 * lf_travel_fill_player_options:
 * @self: an #LfTravel
 * @session: the session
 * @options: (inout): the popup's choices; the ownership fields are
 *   replaced
 *
 * DaggerfallTravelPopUp.OnPush: a horse (transportation item 1) or a
 * small cart (item 0) in the player's inventory, the owned ship; a
 * guild membership with free ship travel also counts as a ship, and a
 * knightly order's free inns set @free_tavern_rooms (never cleared).
 * lf_travel_plan() also applies the memberships' fast travel to the
 * trip's time before pricing it.
 */
void
lf_travel_fill_player_options(
	LfTravel        *self,
	LfSession       *session,
	LfTravelOptions *options
);

/**
 * lf_travel_check_can_travel:
 * @session: the session
 * @error: return location for a #GError
 *
 * The travel map's opening rules (DaggerfallUI's
 * dfuiOpenTravelMapWindow): outside, no enemy within
 * %LF_TRAVEL_ENEMY_RANGE, not a character harmed by sunlight by day, a
 * living player.
 *
 * Returns: %TRUE when the player may travel; %LF_ERROR_NOT_ALLOWED with
 *   the reason otherwise
 */
gboolean
lf_travel_check_can_travel(
	LfSession  *session,
	GError    **error
);

/**
 * lf_travel_plan:
 * @self: an #LfTravel
 * @session: the session
 * @to_x: destination map pixel X (0-999)
 * @to_y: destination map pixel Y (0-499)
 * @choices: (nullable): speed, inn or camp, ship or not; %NULL for the
 *   popup's defaults.  Ownership comes from the player.
 * @out_plan: (out caller-allocates): the trip
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for a pixel off the
 *   map, %LF_ERROR_NOT_FOUND before the world has a space,
 *   %LF_ERROR_NOT_ALLOWED for a ship the player may not take
 */
gboolean
lf_travel_plan(
	LfTravel               *self,
	LfSession              *session,
	gint                    to_x,
	gint                    to_y,
	const LfTravelOptions  *choices,
	LfTravelPlan           *out_plan,
	GError                **error
);

/**
 * lf_travel_can_afford:
 * @session: the session
 * @plan: a trip
 *
 * DaggerfallTravelPopUp.enoughGoldCheck (the player's gold pieces pay
 * everything until letters of credit exist).
 *
 * Returns: %TRUE when the player has the gold
 */
gboolean
lf_travel_can_afford(
	LfSession          *session,
	const LfTravelPlan *plan
);

/**
 * lf_travel_get_trip_seconds:
 * @session: the session
 * @plan: a plan from lf_travel_plan()
 *
 * How long an uninterrupted lf_travel_execute() of @plan takes from
 * now: its minutes and the wait on arrival (a cautious traveller's for
 * the morning, a sunlight-harmed one's for dusk).  Nothing is changed.
 *
 * Returns: game seconds
 */
guint64
lf_travel_get_trip_seconds(
	LfSession          *session,
	const LfTravelPlan *plan
);

/**
 * lf_travel_execute:
 * @self: an #LfTravel
 * @session: the session
 * @plan: a trip from lf_travel_plan(); its start must still be the
 *   player's pixel
 * @out_result: (out caller-allocates) (optional): what happened
 * @error: return location for a #GError
 *
 * Performs the trip; see #LfTravel.  Nothing changes on failure.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED (a rule, the hook,
 *   the gold), %LF_ERROR_INVALID_DATA (a stale plan) or the world's
 *   error when the destination cannot be entered
 */
gboolean
lf_travel_execute(
	LfTravel            *self,
	LfSession           *session,
	const LfTravelPlan  *plan,
	LfTravelResult      *out_result,
	GError             **error
);

/**
 * lf_travel_execute_decided:
 * @self: an #LfTravel
 * @session: the session
 * @plan: a trip from lf_travel_plan(); its start must still be the
 *   player's pixel
 * @decided: what another authority decided (the realm, M17): the
 *   arrival pixel (@to_x, @to_y), the minutes, @gold_paid and whether
 *   it was @interrupted
 * @out_result: (out caller-allocates) (optional): what happened
 * @error: return location for a #GError
 *
 * As lf_travel_execute() but nothing is rolled or priced here: the
 * player pays @decided's gold (at most what they hold), arrives where
 * @decided says, after its minutes, and an interrupted trip spawns its
 * ambush as usual.  The travel-request hook is still asked.
 *
 * Returns: %TRUE on success; the errors of lf_travel_execute() but the
 *   gold
 */
gboolean
lf_travel_execute_decided(
	LfTravel              *self,
	LfSession             *session,
	const LfTravelPlan    *plan,
	const LfTravelResult  *decided,
	LfTravelResult        *out_result,
	GError               **error
);

/**
 * lf_travel_to_location:
 * @self: an #LfTravel
 * @session: the session
 * @region_name: (nullable): the region, %NULL to search all
 * @location_name: the location (any case)
 * @choices: (nullable): the popup's choices
 * @out_result: (out caller-allocates) (optional): what happened
 * @error: return location for a #GError
 *
 * lf_travel_plan() to the location's map pixel, then lf_travel_execute().
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND for an unknown location
 */
gboolean
lf_travel_to_location(
	LfTravel               *self,
	LfSession              *session,
	const gchar            *region_name,
	const gchar            *location_name,
	const LfTravelOptions  *choices,
	LfTravelResult         *out_result,
	GError                **error
);

/**
 * lf_travel_format_destination:
 * @label: (nullable): a location's name, or a quest's title
 * @map_x: map pixel X, or -1 when the spot has no pixel
 * @map_y: map pixel Y, or -1 when the spot has no pixel
 *
 * The place a travel step names. A known pixel is written after the
 * label as ` @x,y` (`The Grey Pelt @170,192`), so a caller can
 * fast-travel there when @label is not a location. With no label the
 * text is `@x,y`. Unknown pixels leave the label on its own.
 *
 * Returns: (transfer full): the place text
 */
gchar *
lf_travel_format_destination(
	const gchar *label,
	gint         map_x,
	gint         map_y
);

/**
 * lf_travel_to_place:
 * @self: an #LfTravel
 * @session: the session
 * @region_name: (nullable): the region, %NULL to search all; ignored
 *   for a bare map pixel
 * @place: a location name, `@x,y`, `x,y`, or `name @x,y` (the form
 *   lf_travel_format_destination() writes)
 * @choices: (nullable): the popup's choices
 * @out_result: (out caller-allocates) (optional): what happened
 * @error: return location for a #GError
 *
 * lf_travel_to_location() when @place names a location. When it does
 * not, and @place carries a map pixel, lf_travel_plan() to that pixel
 * and lf_travel_execute(). A name that is a location is never replaced
 * by a different pixel beside it; when the location at that pixel has
 * the name (a name several regions share: Bleeding Idol of Kynareth),
 * the pixel's location is the one travelled to.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND when nothing in
 *   @place is a location or a map pixel
 */
gboolean
lf_travel_to_place(
	LfTravel               *self,
	LfSession              *session,
	const gchar            *region_name,
	const gchar            *place,
	const LfTravelOptions  *choices,
	LfTravelResult         *out_result,
	GError                **error
);

/**
 * lf_travel_discover:
 * @self: an #LfTravel
 * @map_x: the location's map pixel X
 * @map_y: the location's map pixel Y
 *
 * PlayerGPS.DiscoverLocation: the location shows on the travel map.
 */
void
lf_travel_discover(
	LfTravel *self,
	gint      map_x,
	gint      map_y
);

/**
 * lf_travel_is_discovered:
 * @self: an #LfTravel
 * @summary: a location's map table data
 *
 * DaggerfallTravelMapWindow.checkLocationDiscovered: discovered by the
 * player, flagged discovered in MAPS.BSA, or every location revealed.
 *
 * Returns: %TRUE when the location may show on the travel map
 */
gboolean
lf_travel_is_discovered(
	LfTravel                *self,
	const LfLocationSummary *summary
);

/**
 * lf_travel_set_reveal_all:
 * @self: an #LfTravel
 * @reveal: show undiscovered locations too (DFU's
 *   map_reveallocations console command; not saved)
 */
void
lf_travel_set_reveal_all(
	LfTravel *self,
	gboolean  reveal
);

/**
 * lf_travel_get_reveal_all:
 * @self: an #LfTravel
 *
 * Returns: whether every location shows
 */
gboolean
lf_travel_get_reveal_all(LfTravel *self);

/**
 * lf_travel_get_discovered_count:
 * @self: an #LfTravel
 *
 * Returns: locations the player discovered
 */
guint
lf_travel_get_discovered_count(LfTravel *self);

/**
 * lf_travel_get_choices:
 * @self: an #LfTravel
 * @out_choices: (out caller-allocates): the popup's last choices
 *
 * The travel popup remembers its toggles (TravelMapSaveData).
 */
void
lf_travel_get_choices(
	LfTravel        *self,
	LfTravelOptions *out_choices
);

/**
 * lf_travel_set_choices:
 * @self: an #LfTravel
 * @choices: the popup's choices (speed, sleep, ship)
 */
void
lf_travel_set_choices(
	LfTravel              *self,
	const LfTravelOptions *choices
);

/**
 * lf_travel_save_state:
 * @self: an #LfTravel
 *
 * Returns: (transfer full): `a{sv}`: "discovered" (`au`, map pixel
 *   ids), "owns-ship", "speed-cautious", "sleep-inn", "travel-ship"
 */
GVariant *
lf_travel_save_state(LfTravel *self);

/**
 * lf_travel_restore_state:
 * @self: an #LfTravel
 * @state: a state from lf_travel_save_state()
 * @error: return location for a #GError
 *
 * Validates everything before applying; nothing changes on failure.
 *
 * Returns: %TRUE on success, %LF_ERROR_INVALID_DATA otherwise
 */
gboolean
lf_travel_restore_state(
	LfTravel  *self,
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_TRAVEL_H */
