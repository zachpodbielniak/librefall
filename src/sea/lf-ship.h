/*
 * lf-ship.h - ship types, owned ships, the wind and the sailing laws
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/ships.org).  Real-time sailing re-derived
 * from the described behaviour of Come Sail Away (a Daggerfall Unity mod
 * whose licence is a permission, not MIT): no code of it.  The five ship
 * types are data (data/tables/ships.yaml, #LfShipTable); an owned ship is
 * a reference-counted #LfShip record; lf_ship_step() moves one on the
 * water under its oars and sails in an #LfWind, with buoyancy (the draft
 * from the displacement), crew effects, steering, the anchor and running
 * aground.  Everything here is pure: no session, no GPU.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SHIP_H
#define LF_SHIP_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-weather.h"

G_BEGIN_DECLS

/**
 * LfShipClass:
 * @LF_SHIP_CLASS_ROWBOAT: a rowboat (oars only, one hand)
 * @LF_SHIP_CLASS_SLOOP: a sloop (one fore-and-aft sail, sweeps)
 * @LF_SHIP_CLASS_COG: a cog (one square sail, a deep hold)
 * @LF_SHIP_CLASS_CARAVEL: a caravel (lateen sails, quick and close-winded)
 * @LF_SHIP_CLASS_CARRACK: a carrack (three masts, the largest hold)
 *
 * The ship types of data/tables/ships.yaml, smallest first.  The nicks
 * ("rowboat" .. "carrack") are what saves, scripts and the table use.
 */
typedef enum {
	LF_SHIP_CLASS_ROWBOAT,
	LF_SHIP_CLASS_SLOOP,
	LF_SHIP_CLASS_COG,
	LF_SHIP_CLASS_CARAVEL,
	LF_SHIP_CLASS_CARRACK
} LfShipClass;

GType lf_ship_class_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SHIP_CLASS (lf_ship_class_get_type())

/**
 * LF_SHIP_CLASS_COUNT:
 *
 * The number of #LfShipClass values.
 */
#define LF_SHIP_CLASS_COUNT (5)

/**
 * LfShipRig:
 * @LF_SHIP_RIG_NONE: no sails (rowed)
 * @LF_SHIP_RIG_FORE_AFT: fore-and-aft or lateen sails: point higher,
 *   run slower
 * @LF_SHIP_RIG_SQUARE: square sails: best running and broad reaching,
 *   cannot point high
 *
 * How a type's sails take the wind (lf_ship_sail_efficiency()).
 */
typedef enum {
	LF_SHIP_RIG_NONE,
	LF_SHIP_RIG_FORE_AFT,
	LF_SHIP_RIG_SQUARE
} LfShipRig;

GType lf_ship_rig_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SHIP_RIG (lf_ship_rig_get_type())

/**
 * LfShipState:
 * @LF_SHIP_STATE_BERTHED: tied up at a harbour's berth
 * @LF_SHIP_STATE_SAILING: under way (the player at the helm or not)
 * @LF_SHIP_STATE_ANCHORED: at anchor away from a berth
 * @LF_SHIP_STATE_WRECKED: the hull gave out; she sails no more
 *
 * Where an owned ship is.
 */
typedef enum {
	LF_SHIP_STATE_BERTHED,
	LF_SHIP_STATE_SAILING,
	LF_SHIP_STATE_ANCHORED,
	LF_SHIP_STATE_WRECKED
} LfShipState;

GType lf_ship_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SHIP_STATE (lf_ship_state_get_type())

/**
 * LfShipUpgrade:
 * @LF_SHIP_UPGRADE_HULL: a stouter hull (more hull points)
 * @LF_SHIP_UPGRADE_SAILS: better canvas (more speed under sail)
 * @LF_SHIP_UPGRADE_HOLD: a bigger hold (more cargo)
 *
 * What a shipyard upgrades, each up to the table's levels.
 */
typedef enum {
	LF_SHIP_UPGRADE_HULL,
	LF_SHIP_UPGRADE_SAILS,
	LF_SHIP_UPGRADE_HOLD
} LfShipUpgrade;

GType lf_ship_upgrade_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SHIP_UPGRADE (lf_ship_upgrade_get_type())

/**
 * LF_SHIP_UPGRADE_COUNT:
 *
 * The number of #LfShipUpgrade values.
 */
#define LF_SHIP_UPGRADE_COUNT (3)

/**
 * LfShipStepFlags:
 * @LF_SHIP_STEP_NONE: nothing happened
 * @LF_SHIP_STEP_MOVED: the ship moved or turned
 * @LF_SHIP_STEP_AGROUND: the water ahead (or astern, backing) is too
 *   shallow for her draft: she stopped
 * @LF_SHIP_STEP_DAMAGED: she struck the ground hard enough to lose hull
 * @LF_SHIP_STEP_WRECKED: her hull gave out this step
 *
 * What lf_ship_step() did.
 */
typedef enum {
	LF_SHIP_STEP_NONE = 0,
	LF_SHIP_STEP_MOVED = 1 << 0,
	LF_SHIP_STEP_AGROUND = 1 << 1,
	LF_SHIP_STEP_DAMAGED = 1 << 2,
	LF_SHIP_STEP_WRECKED = 1 << 3
} LfShipStepFlags;

GType lf_ship_step_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SHIP_STEP_FLAGS (lf_ship_step_flags_get_type())

/**
 * LF_SHIP_WATER_DENSITY:
 *
 * Kilograms per cubic metre of sea water (the buoyancy).
 */
#define LF_SHIP_WATER_DENSITY (1025.0)

/**
 * LF_SHIP_HAND_MASS:
 *
 * Kilograms a hand (or the player) adds to the displacement.
 */
#define LF_SHIP_HAND_MASS (80.0)

/**
 * LF_SHIP_KEEL_CLEARANCE:
 *
 * Metres of water a ship keeps under her keel; less is running aground.
 */
#define LF_SHIP_KEEL_CLEARANCE (0.2)

/**
 * LF_SHIP_DF_UNITS_PER_METRE:
 *
 * Daggerfall world units in one metre (one engine unit).
 */
#define LF_SHIP_DF_UNITS_PER_METRE (40.0)

/* ------------------------------------------------------------------ */
/* Ship types                                                          */

#define LF_TYPE_SHIP_TYPE (lf_ship_type_get_type())

/**
 * LfShipType:
 * @klass: the type
 * @name: the type's name ("Cog")
 * @rig: how the sails take the wind
 * @price: gold at a shipyard
 * @hull: hull points when new
 * @cargo: kilograms the hold takes
 * @crew_min: hands she needs besides the player for full speed and
 *   handling
 * @crew_max: hands she takes besides the player
 * @oars: metres a second rowed ahead (0: no oars)
 * @sail: metres a second at full sail on a beam reach in the ideal wind
 * @turn: degrees a second with the helm hard over at steerage way
 * @accel: metres a second squared towards the target speed
 * @mass: kilograms, empty
 * @length: metres at the waterline
 * @beam: metres
 * @depth: metres from keel to deck (the draft may not reach it)
 * @masts: masts drawn
 * @block: block coefficient (displacement / (length x beam x draft))
 *
 * One row of data/tables/ships.yaml.  Reference counted; the table owns
 * its rows.
 */
typedef struct {
	LfShipClass klass;
	gchar      *name;
	LfShipRig   rig;
	gint        price;
	gint        hull;
	gdouble     cargo;
	guint       crew_min;
	guint       crew_max;
	gdouble     oars;
	gdouble     sail;
	gdouble     turn;
	gdouble     accel;
	gdouble     mass;
	gdouble     length;
	gdouble     beam;
	gdouble     depth;
	guint       masts;
	gdouble     block;
	/*< private >*/
	gint        ref_count;
} LfShipType;

GType
lf_ship_type_get_type(void) G_GNUC_CONST;

/**
 * lf_ship_type_ref:
 * @self: a ship type
 *
 * Returns: (transfer full): @self
 */
LfShipType *
lf_ship_type_ref(LfShipType *self);

/**
 * lf_ship_type_unref:
 * @self: (transfer full): a ship type
 */
void
lf_ship_type_unref(LfShipType *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfShipType, lf_ship_type_unref)

#define LF_TYPE_SHIP_TABLE (lf_ship_table_get_type())

G_DECLARE_FINAL_TYPE(LfShipTable, lf_ship_table, LF, SHIP_TABLE, GObject)

/**
 * LfShipTable:
 *
 * The parsed ships table: the five types, the wind the sails are rated
 * in, the upgrades, the crew hall's fee, the resale share and the
 * harbours' berth depth, quay reach and berth counts.  Immutable.
 */

/**
 * lf_ship_table_new_from_data:
 * @data: the table's "data" mapping (an `a{sv}`)
 * @error: return location for a #GError
 *
 * Validates the whole table: every type present once with positive
 * dimensions, crew minimum not over its maximum, the upgrades and the
 * harbour numbers.
 *
 * Returns: (transfer full) (nullable): the table, %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfShipTable *
lf_ship_table_new_from_data(
	GVariant  *data,
	GError   **error
);

/**
 * lf_ship_table_get_default:
 *
 * Returns: (transfer none) (nullable): the built-in table
 *   (data/tables/ships.yaml), parsed once
 */
LfShipTable *
lf_ship_table_get_default(void);

/**
 * lf_ship_table_get_ship_type:
 * @self: a table
 * @klass: a type
 *
 * Returns: (transfer none): the type's row
 */
const LfShipType *
lf_ship_table_get_ship_type(
	LfShipTable *self,
	LfShipClass  klass
);

/**
 * lf_ship_table_get_ideal_wind:
 * @self: a table
 *
 * Returns: the wind speed (metres a second) the sails are rated in
 */
gdouble
lf_ship_table_get_ideal_wind(LfShipTable *self);

/**
 * lf_ship_table_get_wind_max_factor:
 * @self: a table
 *
 * Returns: the most a stronger wind multiplies the sail speed by
 */
gdouble
lf_ship_table_get_wind_max_factor(LfShipTable *self);

/**
 * lf_ship_table_get_upgrade:
 * @self: a table
 * @upgrade: an upgrade
 * @levels: (out) (optional): its levels
 * @bonus: (out) (optional): per cent added per level
 * @cost: (out) (optional): per cent of the type's price per level
 */
void
lf_ship_table_get_upgrade(
	LfShipTable   *self,
	LfShipUpgrade  upgrade,
	guint         *levels,
	gdouble       *bonus,
	gdouble       *cost
);

/**
 * lf_ship_table_get_crew_fee:
 * @self: a table
 *
 * Returns: gold to sign one hand on
 */
gint
lf_ship_table_get_crew_fee(LfShipTable *self);

/**
 * lf_ship_table_get_resale:
 * @self: a table
 *
 * Returns: the per cent of a ship's price a shipyard pays (times its
 *   condition)
 */
gdouble
lf_ship_table_get_resale(LfShipTable *self);

/**
 * lf_ship_table_get_berth_depth:
 * @self: a table
 *
 * Returns: metres of water a berth needs
 */
gdouble
lf_ship_table_get_berth_depth(LfShipTable *self);

/**
 * lf_ship_table_get_quay_reach:
 * @self: a table
 *
 * Returns: the longest quay, metres from the shore to its berths
 */
gdouble
lf_ship_table_get_quay_reach(LfShipTable *self);

/**
 * lf_ship_table_get_berth_count:
 * @self: a table
 * @location_type: an #LfLocationType value
 *
 * Returns: the berths a harbour of that town size has
 */
guint
lf_ship_table_get_berth_count(
	LfShipTable *self,
	gint         location_type
);

/* ------------------------------------------------------------------ */
/* The wind                                                            */

#define LF_TYPE_WIND (lf_wind_get_type())

/**
 * LfWind:
 * @towards: the yaw (degrees, the camera convention: 0 along engine +Z,
 *   90 along +X) the wind blows towards
 * @speed: metres a second
 *
 * The wind at sea.  A plain value (copied).
 */
typedef struct {
	gdouble towards;
	gdouble speed;
} LfWind;

GType
lf_wind_get_type(void) G_GNUC_CONST;

/**
 * lf_wind_copy:
 * @self: a wind
 *
 * Returns: (transfer full): a copy
 */
LfWind *
lf_wind_copy(const LfWind *self);

/**
 * lf_wind_free:
 * @self: (transfer full): a wind
 */
void
lf_wind_free(LfWind *self);

/**
 * lf_wind_sample:
 * @seed: the game's seed
 * @day: the day of the year (0 ..)
 * @hours: hours into the day (fractional)
 * @weather: the weather
 * @out: (out caller-allocates): the wind
 *
 * A seeded wind field: each day has a prevailing direction and strength
 * hashed from @seed and @day, the direction veers smoothly through the
 * day and towards the next day's, gusts rise and fall over minutes, and
 * the weather scales it (fog 0.5, cloud 1.1, rain 1.3, snow 1.2,
 * thunder 1.9).  The same arguments always give the same wind.
 */
void
lf_wind_sample(
	guint32        seed,
	guint          day,
	gdouble        hours,
	LfWeatherType  weather,
	LfWind        *out
);

/**
 * lf_ship_type_get_mast_z:
 * @type: a ship type
 * @mast: which mast (0 the main mast, 1 the foremast, 2 the mizzen)
 *
 * The gaps unit: where a mast stands along her keel, metres from her
 * middle (+ towards the bow): the main mast amidships, a foremast ahead,
 * a mizzen abaft.  The sea draws the masts there and the walkable decks
 * collide with them there.
 *
 * Returns: metres along the keel
 */
gdouble
lf_ship_type_get_mast_z(
	const LfShipType *type,
	guint             mast
);

/**
 * lf_ship_type_get_mast_height:
 * @type: a ship type
 * @mast: which mast
 *
 * Returns: the mast's height above her deck, metres
 */
gdouble
lf_ship_type_get_mast_height(
	const LfShipType *type,
	guint             mast
);

/**
 * lf_wind_get_gust:
 * @day: the day of the year (0 ..)
 * @hours: hours into the day (fractional)
 * @out_veer: (out) (optional): degrees the gust swings the wind (-9 .. 9)
 *
 * The gusts over minutes: a factor on the wind's strength from two
 * incommensurate swings (0.8 .. 1.2), the same lf_wind_sample()'s field
 * blows with; the gaps unit gives them to the day's wind of the weather
 * (U14.2's, steady through the day before) and lets them swing its
 * direction a little.
 *
 * Returns: the factor on the wind's strength
 */
gdouble
lf_wind_get_gust(
	guint    day,
	gdouble  hours,
	gdouble *out_veer
);

/**
 * lf_wind_angle_off:
 * @wind: a wind
 * @heading: a yaw in degrees
 *
 * Returns: degrees between @heading and where the wind comes from, 0
 *   (head to wind) .. 180 (dead downwind)
 */
gdouble
lf_wind_angle_off(
	const LfWind *wind,
	gdouble       heading
);

/* ------------------------------------------------------------------ */
/* Owned ships                                                         */

#define LF_TYPE_SHIP (lf_ship_get_type())

/**
 * LfShip:
 * @id: the owner's id (1 ..), 0 before it is owned
 * @klass: the type
 * @name: her name
 * @state: where she is
 * @hull: hull points left
 * @crew: hands aboard besides the player
 * @cargo: kilograms in the hold
 * @upgrades: (array fixed-size=3): the level of each #LfShipUpgrade
 * @world_x: Daggerfall world X (east) of her middle
 * @world_z: Daggerfall world Z (north) of her middle
 * @heading: yaw in degrees (the camera convention)
 * @speed: metres a second through the water, negative astern
 * @sail: the canvas set, 0 (furled) .. 1 (full)
 * @rudder: the helm's angle, -1 (hard to port) .. 1 (hard to starboard)
 * @harbour: (nullable): the harbour id she is berthed at
 * @berth: her berth's index there
 *
 * One owned ship.  Reference counted; the sea subsystem keeps its own
 * and hands out references.
 */
typedef struct {
	guint        id;
	LfShipClass  klass;
	gchar       *name;
	LfShipState  state;
	gdouble      hull;
	guint        crew;
	gdouble      cargo;
	guint        upgrades[LF_SHIP_UPGRADE_COUNT];
	gdouble      world_x;
	gdouble      world_z;
	gdouble      heading;
	gdouble      speed;
	gdouble      sail;
	gdouble      rudder;
	gchar       *harbour;
	guint        berth;
	/*< private >*/
	gint         ref_count;
} LfShip;

GType
lf_ship_get_type(void) G_GNUC_CONST;

/**
 * lf_ship_new:
 * @table: the ships table
 * @klass: the type
 * @name: (nullable): her name, %NULL for the type's name
 *
 * A new ship: full hull, no crew, an empty hold, berthed nowhere,
 * furled, at the world's origin.
 *
 * Returns: (transfer full): the ship
 */
LfShip *
lf_ship_new(
	LfShipTable *table,
	LfShipClass  klass,
	const gchar *name
);

/**
 * lf_ship_copy:
 * @self: a ship
 *
 * Returns: (transfer full): a deep copy
 */
LfShip *
lf_ship_copy(const LfShip *self);

/**
 * lf_ship_ref:
 * @self: a ship
 *
 * Returns: (transfer full): @self
 */
LfShip *
lf_ship_ref(LfShip *self);

/**
 * lf_ship_unref:
 * @self: (transfer full): a ship
 */
void
lf_ship_unref(LfShip *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfShip, lf_ship_unref)

/**
 * lf_ship_save_state:
 * @self: a ship
 *
 * Returns: (transfer floating): her `a{sv}` save state
 */
GVariant *
lf_ship_save_state(const LfShip *self);

/**
 * lf_ship_new_from_state:
 * @table: the ships table
 * @state: an `a{sv}` from lf_ship_save_state()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the ship, %NULL with
 *   %LF_ERROR_INVALID_DATA for an unknown type or state or non-finite
 *   numbers
 */
LfShip *
lf_ship_new_from_state(
	LfShipTable  *table,
	GVariant     *state,
	GError      **error
);

/* ------------------------------------------------------------------ */
/* The laws                                                            */

/**
 * lf_ship_sail_efficiency:
 * @rig: a rig
 * @angle_off: degrees off the wind (lf_wind_angle_off()), 0 .. 180
 *
 * The share of a type's sail speed its canvas draws on a point of sail:
 * nothing in irons (inside 35 degrees fore-and-aft, 60 square), rising
 * to 1 on a beam reach; fore-and-aft rigs fall to 0.7 dead downwind,
 * square rigs keep 1 on a broad reach and 0.92 running.  A rig of
 * %LF_SHIP_RIG_NONE draws nothing.
 *
 * Returns: 0 .. 1
 */
gdouble
lf_ship_sail_efficiency(
	LfShipRig rig,
	gdouble   angle_off
);

/**
 * lf_ship_get_max_hull:
 * @table: the ships table
 * @self: a ship
 *
 * Returns: her hull points when sound, with the hull upgrade
 */
gdouble
lf_ship_get_max_hull(
	LfShipTable  *table,
	const LfShip *self
);

/**
 * lf_ship_get_capacity:
 * @table: the ships table
 * @self: a ship
 *
 * Returns: kilograms her hold takes, with the hold upgrade
 */
gdouble
lf_ship_get_capacity(
	LfShipTable  *table,
	const LfShip *self
);

/**
 * lf_ship_get_draft:
 * @table: the ships table
 * @self: a ship
 *
 * Buoyancy: her displacement (the empty mass, the cargo and the hands,
 * the player among them) over the sea water's density and her
 * waterplane, mass / (density x length x beam x block).
 *
 * Returns: metres from the waterline to her keel
 */
gdouble
lf_ship_get_draft(
	LfShipTable  *table,
	const LfShip *self
);

/**
 * lf_ship_get_freeboard:
 * @table: the ships table
 * @self: a ship
 *
 * Returns: metres from the waterline up to her deck (depth - draft;
 *   negative when swamped)
 */
gdouble
lf_ship_get_freeboard(
	LfShipTable  *table,
	const LfShip *self
);

/**
 * lf_ship_get_crew_speed_factor:
 * @table: the ships table
 * @self: a ship
 *
 * Under her crew minimum she makes 0.4 + 0.6 x crew / minimum of her
 * speed; past it each further hand adds up to 15 per cent at her
 * maximum.  A type needing no crew gets 1.
 *
 * Returns: the factor on her sail and oar speed
 */
gdouble
lf_ship_get_crew_speed_factor(
	LfShipTable  *table,
	const LfShip *self
);

/**
 * lf_ship_get_crew_handling_factor:
 * @table: the ships table
 * @self: a ship
 *
 * As lf_ship_get_crew_speed_factor() for her turn rate and
 * acceleration: 0.35 + 0.65 x crew / minimum under it, up to 1.3 at her
 * maximum.
 *
 * Returns: the factor on her turning and acceleration
 */
gdouble
lf_ship_get_crew_handling_factor(
	LfShipTable  *table,
	const LfShip *self
);

/**
 * lf_ship_get_cargo_factor:
 * @table: the ships table
 * @self: a ship
 *
 * Returns: the factor a full hold costs her speed, 1 empty .. 0.8 full
 */
gdouble
lf_ship_get_cargo_factor(
	LfShipTable  *table,
	const LfShip *self
);

/**
 * lf_ship_get_sail_speed:
 * @table: the ships table
 * @self: a ship
 * @wind: the wind
 *
 * The speed her canvas drives her at on her heading with the sail set:
 * the type's sail speed x lf_ship_sail_efficiency() x the wind's
 * strength over the ideal (capped) x the sail set x the sails upgrade,
 * crew and cargo factors.
 *
 * Returns: metres a second
 */
gdouble
lf_ship_get_sail_speed(
	LfShipTable  *table,
	const LfShip *self,
	const LfWind *wind
);

/**
 * LfShipControls:
 * @helm: the helm, -1 (to port, the turn-left key) .. 1 (to starboard)
 * @oars: the oars, -1 (backing) .. 1 (pulling ahead); nothing on a type
 *   without oars
 * @sail: the canvas to set or take in this step: -1 .. 1 per second
 * @anchored: the anchor is down: she stops and does not move
 *
 * What the helmsman asks for one step.
 */
typedef struct {
	gdouble  helm;
	gdouble  oars;
	gdouble  sail;
	gboolean anchored;
} LfShipControls;

/**
 * LfShipDepthFunc:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 * @user_data: the caller's data
 *
 * The water's depth at a point, metres (0 or less on land).
 *
 * Returns: the depth
 */
typedef gdouble (*LfShipDepthFunc)(
	gdouble  world_x,
	gdouble  world_z,
	gpointer user_data
);

/**
 * lf_ship_step:
 * @table: the ships table
 * @self: the ship to move
 * @wind: the wind
 * @controls: the helmsman's intent
 * @delta: seconds
 * @depth_func: (scope call) (closure user_data): the water's depth
 * @user_data: data for @depth_func
 *
 * One step under way: the sail set eases by @controls' sail, the target
 * speed is the sail speed plus the oars' (rowed by the hands, at least
 * the player), the speed moves towards it at the type's acceleration
 * (handling factor; the anchor and a furled, unrowed ship brake), the
 * rudder eases to the helm and turns her at the turn rate scaled by her
 * way (a rowed boat pivots), and she moves along her heading unless the
 * water at her bow (or stern, backing) is shallower than her draft plus
 * %LF_SHIP_KEEL_CLEARANCE: then she stops aground and, struck at more
 * than 0.5 metres a second, loses 4 hull points per metre a second; at
 * no hull she is wrecked.  A wrecked or berthed ship does not move.
 *
 * Returns: what happened
 */
LfShipStepFlags
lf_ship_step(
	LfShipTable          *table,
	LfShip               *self,
	const LfWind         *wind,
	const LfShipControls *controls,
	gdouble               delta,
	LfShipDepthFunc       depth_func,
	gpointer              user_data
);

/**
 * lf_ship_get_bob:
 * @table: the ships table
 * @self: a ship
 * @wind: the wind
 * @time: seconds of game time
 *
 * The swell's lift at her middle: an amplitude rising with the wind
 * (0.05 m calm, 0.6 m at 16 m/s), damped by her length.
 *
 * Returns: metres above her resting waterline
 */
gdouble
lf_ship_get_bob(
	LfShipTable  *table,
	const LfShip *self,
	const LfWind *wind,
	gdouble       time
);

/**
 * lf_ship_get_heel:
 * @table: the ships table
 * @self: a ship
 * @wind: the wind
 *
 * Returns: degrees she leans away from the wind under sail (positive to
 *   starboard)
 */
gdouble
lf_ship_get_heel(
	LfShipTable  *table,
	const LfShip *self,
	const LfWind *wind
);

/**
 * lf_ship_get_point:
 * @self: a ship
 * @along: metres ahead of her middle (negative astern)
 * @across: metres to starboard
 * @world_x: (out): Daggerfall world X of the point
 * @world_z: (out): Daggerfall world Z of the point
 */
void
lf_ship_get_point(
	const LfShip *self,
	gdouble       along,
	gdouble       across,
	gdouble      *world_x,
	gdouble      *world_z
);

/**
 * lf_ship_get_repair_cost:
 * @table: the ships table
 * @self: a ship
 *
 * Returns: gold to restore her hull (price / hull / 4 per point, at
 *   least 1 when damaged)
 */
gint
lf_ship_get_repair_cost(
	LfShipTable  *table,
	const LfShip *self
);

/**
 * lf_ship_get_upgrade_cost:
 * @table: the ships table
 * @self: a ship
 * @upgrade: an upgrade
 *
 * Returns: gold for her next level of @upgrade, -1 at the last level
 */
gint
lf_ship_get_upgrade_cost(
	LfShipTable   *table,
	const LfShip  *self,
	LfShipUpgrade  upgrade
);

/**
 * lf_ship_get_resale_value:
 * @table: the ships table
 * @self: a ship
 *
 * Returns: gold a shipyard pays for her (the resale share of her price
 *   times her condition)
 */
gint
lf_ship_get_resale_value(
	LfShipTable  *table,
	const LfShip *self
);

G_END_DECLS

#endif /* LF_SHIP_H */
