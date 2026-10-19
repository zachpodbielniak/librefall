/*
 * lf-naval.h - naval combat and boarding, living crews, sea lanes and
 * ambushes on crossings (M15 unit U15.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived from the described behaviour of the sea-combat and ambush
 * mods for Daggerfall Unity (Come Sail Away, Warm Ashes' ships): no
 * code, number, mesh, picture or text of theirs (docs/sea/naval.org).
 * Ballistae, not cannons: Tamriel's ships throw bolts, chained bolts and
 * scatter shot.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NAVAL_H
#define LF_NAVAL_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "sea/lf-ship.h"
#include "sea/lf-sea.h"

G_BEGIN_DECLS

/**
 * LF_NAVAL_SAVE_SECTION:
 *
 * The save section of the naval state ("naval", version 1).
 */
#define LF_NAVAL_SAVE_SECTION "naval"

/**
 * LF_NAVAL_INTERIOR_PREFIX:
 *
 * The custom interiors' prefix of a deck fight ("boarding:ID").
 */
#define LF_NAVAL_INTERIOR_PREFIX "boarding"

/**
 * LF_NAVAL_GRAVITY:
 *
 * The pull on a ballista's shot, metres a second squared.
 */
#define LF_NAVAL_GRAVITY (9.81)

/**
 * LF_NAVAL_SHOT_SPEED:
 *
 * The speed a ballista throws its shot at, metres a second.
 */
#define LF_NAVAL_SHOT_SPEED (58.0)

/**
 * LF_NAVAL_GRAPPLE_REACH:
 *
 * The gap (metres) between two ships' sides the grapples cross.
 */
#define LF_NAVAL_GRAPPLE_REACH (12.0)

/**
 * LF_NAVAL_ENGAGE_RANGE:
 *
 * Within this many metres a hostile ship engages the player.
 */
#define LF_NAVAL_ENGAGE_RANGE (700.0)

/**
 * LF_NAVAL_MAX_FIGHTERS:
 *
 * At most this many of a boarded ship's hands fight the player on her
 * deck; the rest strike when they fall.
 */
#define LF_NAVAL_MAX_FIGHTERS (6)

/**
 * LfNavalFaction:
 * @LF_NAVAL_FACTION_MERCHANT: a trader on a sea lane; never hostile
 * @LF_NAVAL_FACTION_PIRATE: always hostile
 * @LF_NAVAL_FACTION_PRIVATEER: hostile; sails under a letter of marque
 * @LF_NAVAL_FACTION_NAVY: a patrol; hostile once the player is infamous
 *   (attacked a merchant or the navy)
 *
 * Who sails a ship that is not the player's.  Value nicks ("merchant",
 * "pirate", "privateer", "navy") are stable.
 */
typedef enum {
	LF_NAVAL_FACTION_MERCHANT,
	LF_NAVAL_FACTION_PIRATE,
	LF_NAVAL_FACTION_PRIVATEER,
	LF_NAVAL_FACTION_NAVY
} LfNavalFaction;

GType lf_naval_faction_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NAVAL_FACTION (lf_naval_faction_get_type())

/**
 * LfNavalSide:
 * @LF_NAVAL_SIDE_PORT: the left side, looking forward
 * @LF_NAVAL_SIDE_STARBOARD: the right side
 *
 * A broadside.  Nicks "port", "starboard".
 */
typedef enum {
	LF_NAVAL_SIDE_PORT,
	LF_NAVAL_SIDE_STARBOARD
} LfNavalSide;

GType lf_naval_side_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NAVAL_SIDE (lf_naval_side_get_type())

/**
 * LfNavalShot:
 * @LF_NAVAL_SHOT_BOLT: a ballista bolt: the hull
 * @LF_NAVAL_SHOT_CHAIN: two bolts on a chain: the sails and rigging
 * @LF_NAVAL_SHOT_SCATTER: a bag of iron: the crew
 *
 * What a broadside throws.  Nicks "bolt", "chain", "scatter".
 */
typedef enum {
	LF_NAVAL_SHOT_BOLT,
	LF_NAVAL_SHOT_CHAIN,
	LF_NAVAL_SHOT_SCATTER
} LfNavalShot;

GType lf_naval_shot_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NAVAL_SHOT (lf_naval_shot_get_type())

/**
 * LfNavalState:
 * @LF_NAVAL_STATE_SAILING: about her business (a lane, a patrol)
 * @LF_NAVAL_STATE_ENGAGING: closing with the player to fight
 * @LF_NAVAL_STATE_FLEEING: running from a fight
 * @LF_NAVAL_STATE_GRAPPLED: held alongside by grapples
 * @LF_NAVAL_STATE_STRUCK: she struck her colours: a prize to take
 * @LF_NAVAL_STATE_SUNK: she went down
 *
 * What a ship that is not the player's is doing.  Nicks "sailing",
 * "engaging", "fleeing", "grappled", "struck", "sunk".
 */
typedef enum {
	LF_NAVAL_STATE_SAILING,
	LF_NAVAL_STATE_ENGAGING,
	LF_NAVAL_STATE_FLEEING,
	LF_NAVAL_STATE_GRAPPLED,
	LF_NAVAL_STATE_STRUCK,
	LF_NAVAL_STATE_SUNK
} LfNavalState;

GType lf_naval_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NAVAL_STATE (lf_naval_state_get_type())

/**
 * LfNavalPrize:
 * @LF_NAVAL_PRIZE_SHIP: take her into the fleet with a prize crew
 * @LF_NAVAL_PRIZE_CARGO: take her cargo as gold and let her go
 *
 * What a won boarding takes.  Nicks "ship", "cargo".
 */
typedef enum {
	LF_NAVAL_PRIZE_SHIP,
	LF_NAVAL_PRIZE_CARGO
} LfNavalPrize;

GType lf_naval_prize_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NAVAL_PRIZE (lf_naval_prize_get_type())

/* ------------------------------------------------------------------ */
/* The laws (pure)                                                     */
/* ------------------------------------------------------------------ */

/**
 * lf_naval_get_guns:
 * @klass: a ship type
 *
 * Ballistae on each side: rowboat 0, sloop 1, cog 2, caravel 3,
 * carrack 5.
 *
 * Returns: the guns of one broadside
 */
guint
lf_naval_get_guns(LfShipClass klass);

/**
 * lf_naval_get_reload_seconds:
 * @klass: a ship type
 * @crew: hands aboard
 * @morale: the crew's morale, 0 .. 100
 *
 * A broadside's reload: 10 s with two hands to every gun of both sides
 * and steady morale (50 and up); a short crew takes longer (four times
 * at most), a crew below 50 morale up to half again as long.
 *
 * Returns: seconds; G_MAXDOUBLE for a ship without guns
 */
gdouble
lf_naval_get_reload_seconds(
	LfShipClass klass,
	guint       crew,
	gdouble     morale
);

/**
 * lf_naval_solve_elevation:
 * @range: metres to the mark over flat water
 * @height: metres the shot starts above the water
 * @speed: the shot's speed, metres a second
 *
 * The low arc's elevation that lands a shot at @range.
 *
 * Returns: degrees above the horizon, or a negative number past the
 *   gun's reach
 */
gdouble
lf_naval_solve_elevation(
	gdouble range,
	gdouble height,
	gdouble speed
);

/**
 * lf_naval_apply_hit:
 * @table: the ships table
 * @ship: the ship struck
 * @shot: what struck her
 * @roll: a uniform number in [0, 1) for the hit's luck
 * @rigging: (inout): her rigging, 0 (shot away) .. 1
 * @crew: (inout): her hands
 *
 * The damage model.  A bolt takes 16 hull points (a stouter hull takes
 * less) and a hand one time in four; a chained bolt 0.12 of the rigging
 * and 3 hull; scatter shot two hands (three on a lucky roll) and 2
 * hull.  At no hull she is a wreck (@ship's state
 * %LF_SHIP_STATE_WRECKED).
 *
 * Returns: %TRUE when the hit sank her
 */
gboolean
lf_naval_apply_hit(
	LfShipTable *table,
	LfShip      *ship,
	LfNavalShot  shot,
	gdouble      roll,
	gdouble     *rigging,
	guint       *crew
);

/**
 * LF_NAVAL_RAM_SPEED:
 * The closing speed in m/s from which a bow driven into another hull is
 * a ram (below it the hulls only bump and part).
 */
#define LF_NAVAL_RAM_SPEED (1.5)

/**
 * LF_NAVAL_RAM_DAMAGE:
 * Hull points per (m/s)² of closing speed a ram takes from the rammed
 * ship between equal masses (lf_naval_collide()).
 */
#define LF_NAVAL_RAM_DAMAGE (3.0)

/**
 * LfNavalContact:
 * @touching: the two hulls touched (and were parted)
 * @rammer: 0 when the first ship's bow struck the second, 1 the other
 *   way round, -1 for a bump without a ram
 * @closing: the speed in m/s the rammer's bow drove in (0 for a bump)
 * @loss: the hull points each ship lost (first, second)
 * @sank: whether each ship sank
 *
 * What lf_naval_collide() found.
 */
typedef struct {
	gboolean touching;
	gint     rammer;
	gdouble  closing;
	gdouble  loss[2];
	gboolean sank[2];
} LfNavalContact;

/**
 * lf_naval_collide:
 * @table: the ships table
 * @a: one ship
 * @b: another ship
 * @out: (out caller-allocates): what happened
 *
 * The gaps unit (U15.2 left the ships passing through each other):
 * whether @a and @b touch, with their hulls as the oriented rectangles
 * of their types (length by beam round their positions and headings):
 * a bow, a stern or a middle inside the other hull.  Touching hulls are
 * parted along the line between them.  A bow driven into the other hull
 * at LF_NAVAL_RAM_SPEED or more is a ram: the rammed ship loses
 * LF_NAVAL_RAM_DAMAGE x closing² x twice the rammer's share of their
 * masses (a stouter hull less, as a bolt), the rammer a quarter of that
 * (her stem takes it); the rammer loses most of her way, the rammed some.
 * At no hull a ship is a wreck.  Wrecked ships never touch.
 *
 * Returns: @out's touching
 */
gboolean
lf_naval_collide(
	LfShipTable    *table,
	LfShip         *a,
	LfShip         *b,
	LfNavalContact *out
);

/**
 * LF_NAVAL_ESCORT_PREFIX:
 * The lane tag of a merchant under the player's escort (the captain's
 * escort contracts, the gaps unit): "escort:" and the contract's id.
 * Pirates and privateers go for her when she is nearer than the player.
 */
#define LF_NAVAL_ESCORT_PREFIX "escort:"

/**
 * lf_naval_resolve_melee:
 * @own_crew: the player's hands
 * @own_morale: their morale
 * @enemy_crew: the boarded ship's hands
 * @enemy_morale: theirs
 * @out_own_lost: (out): the player's hands lost
 * @out_enemy_lost: (out): the boarded ship's hands lost
 *
 * The crews' fight on deck while the player fights the enemy's best:
 * each side's strength is its hands times (0.5 + morale / 100); the
 * enemy loses its share of the strength (at most nine in ten), the
 * player's crew half the enemy's share (at most six in ten).
 *
 * Returns: the enemy's hands left standing (the player's foes, at most
 *   %LF_NAVAL_MAX_FIGHTERS of them spawned)
 */
guint
lf_naval_resolve_melee(
	guint    own_crew,
	gdouble  own_morale,
	guint    enemy_crew,
	gdouble  enemy_morale,
	guint   *out_own_lost,
	guint   *out_enemy_lost
);

/**
 * lf_naval_roll_ambush:
 * @seed: the game's seed
 * @key: what is being crossed (a hash of the crossing and the day)
 * @chance: the chance, 0 .. 1
 *
 * A deterministic roll: the same seed, key and chance always answer
 * the same.
 *
 * Returns: %TRUE when an ambush happens
 */
gboolean
lf_naval_roll_ambush(
	guint32 seed,
	guint32 key,
	gdouble chance
);

/* ------------------------------------------------------------------ */
/* Sea lanes                                                           */
/* ------------------------------------------------------------------ */

#define LF_TYPE_SEA_LANE (lf_sea_lane_get_type())

/**
 * LfSeaLane:
 * @id: the lane's id, from its ends ("x0,y0-x1,y1", the lower pixel first)
 * @from_name: the first port town's name
 * @to_name: the second port town's name
 * @from_x: the first end, world X (40 units a metre)
 * @from_z: the first end, world Z
 * @to_x: the second end, world X
 * @to_z: the second end, world Z
 * @from_map_x: the first port's map pixel X
 * @from_map_y: its map pixel Y
 * @to_map_x: the second port's map pixel X
 * @to_map_y: its map pixel Y
 * @merchants: how many merchants sail it at once
 *
 * A trade route between two port towns, sailed by merchants both ways.
 */
typedef struct {
	gchar   *id;
	gchar   *from_name;
	gchar   *to_name;
	gdouble  from_x;
	gdouble  from_z;
	gdouble  to_x;
	gdouble  to_z;
	gint     from_map_x;
	gint     from_map_y;
	gint     to_map_x;
	gint     to_map_y;
	guint    merchants;
	/*< private >*/
	gint     ref_count;
} LfSeaLane;

GType
lf_sea_lane_get_type(void) G_GNUC_CONST;

/**
 * lf_sea_lane_new:
 * @from_name: the first port's name
 * @from_map_x: its map pixel X
 * @from_map_y: its map pixel Y
 * @to_name: the second port's name
 * @to_map_x: its map pixel X
 * @to_map_y: its map pixel Y
 *
 * A lane between the middles of two map pixels; one merchant for every
 * 8 km of it (at least one, at most four).
 *
 * Returns: (transfer full): the lane
 */
LfSeaLane *
lf_sea_lane_new(
	const gchar *from_name,
	gint         from_map_x,
	gint         from_map_y,
	const gchar *to_name,
	gint         to_map_x,
	gint         to_map_y
);

/**
 * lf_sea_lane_ref:
 * @self: a lane
 *
 * Returns: (transfer full): @self
 */
LfSeaLane *
lf_sea_lane_ref(LfSeaLane *self);

/**
 * lf_sea_lane_unref:
 * @self: (transfer full): a lane
 */
void
lf_sea_lane_unref(LfSeaLane *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSeaLane, lf_sea_lane_unref)

/**
 * lf_sea_lane_get_length:
 * @self: a lane
 *
 * Returns: metres from end to end
 */
gdouble
lf_sea_lane_get_length(const LfSeaLane *self);

/**
 * lf_sea_lane_get_merchant:
 * @self: a lane
 * @seed: the game's seed
 * @index: which merchant, below @self's merchants
 * @clock: the lane clock, seconds (the game clock over its time scale)
 * @out_x: (out): world X
 * @out_z: (out): world Z
 * @out_heading: (out): her heading (the camera convention)
 *
 * Where a lane's merchant is: each sails end to end and back at
 * 4.5 m/s, starting at a point hashed from @seed, the lane and @index.
 * The same arguments always give the same place.
 *
 * Returns: %FALSE for an index out of range
 */
gboolean
lf_sea_lane_get_merchant(
	const LfSeaLane *self,
	guint32          seed,
	guint            index,
	gdouble          clock,
	gdouble         *out_x,
	gdouble         *out_z,
	gdouble         *out_heading
);

/**
 * lf_sea_lane_get_voyage:
 * @self: a lane
 * @seed: the game's seed
 * @index: which merchant
 * @clock: the lane clock, seconds
 *
 * The gaps unit: which of her voyages (there and back) the merchant
 * lf_sea_lane_get_merchant() places is on: the count of whole periods
 * since the lane clock began, with her hashed start.  A merchant sunk
 * or taken stays gone until her next voyage.
 *
 * Returns: the voyage's number
 */
guint64
lf_sea_lane_get_voyage(
	const LfSeaLane *self,
	guint32          seed,
	guint            index,
	gdouble          clock
);

/**
 * lf_sea_lane_get_distance:
 * @self: a lane
 * @world_x: a point's world X
 * @world_z: its world Z
 *
 * Returns: metres from the point to the lane's line
 */
gdouble
lf_sea_lane_get_distance(
	const LfSeaLane *self,
	gdouble          world_x,
	gdouble          world_z
);

/**
 * LfSeaPort:
 * @name: the port town's name
 * @map_x: its map pixel X
 * @map_y: its map pixel Y
 *
 * A port town for lf_sea_lanes_build().
 */
typedef struct {
	const gchar *name;
	gint         map_x;
	gint         map_y;
} LfSeaPort;

/**
 * LfSeaPixelFunc:
 * @map_x: a map pixel X
 * @map_y: a map pixel Y
 * @user_data: the data given to lf_sea_lanes_build()
 *
 * Returns: %TRUE when the pixel is sea
 */
typedef gboolean (*LfSeaPixelFunc)(gint     map_x,
                                   gint     map_y,
                                   gpointer user_data);

/**
 * lf_sea_lanes_build:
 * @ports: (array length=n_ports): the port towns
 * @n_ports: how many
 * @max_pixels: the longest lane, in map pixels
 * @is_sea: (scope call) (closure user_data) (nullable): tells sea from
 *   land, %NULL to keep every lane
 * @user_data: data for @is_sea
 *
 * Joins each port to its two nearest within @max_pixels, once per pair,
 * keeping a lane only when at least half the pixels along it (its ends
 * aside) are sea.  The same ports always give the same lanes, in the
 * same order.
 *
 * Returns: (transfer container) (element-type LfSeaLane): the lanes
 */
GPtrArray *
lf_sea_lanes_build(
	const LfSeaPort *ports,
	guint            n_ports,
	gint             max_pixels,
	LfSeaPixelFunc   is_sea,
	gpointer         user_data
);

/* ------------------------------------------------------------------ */
/* Crews                                                               */
/* ------------------------------------------------------------------ */

#define LF_TYPE_CREW_MEMBER (lf_crew_member_get_type())

/**
 * LfCrewMember:
 * @name: the hand's name (our own syllables)
 * @morale: 0 (mutinous) .. 100 (devoted)
 * @wage: gold a day
 * @days: days served
 * @unpaid: days of wages owed
 *
 * One hand of one of the player's ships.
 */
typedef struct {
	gchar   *name;
	gdouble  morale;
	gint     wage;
	guint    days;
	guint    unpaid;
	/*< private >*/
	gint     ref_count;
} LfCrewMember;

GType
lf_crew_member_get_type(void) G_GNUC_CONST;

/**
 * lf_crew_member_new:
 * @name: the name
 * @morale: the morale (clamped to 0 .. 100)
 *
 * Returns: (transfer full): a new hand at the standard wage
 */
LfCrewMember *
lf_crew_member_new(
	const gchar *name,
	gdouble      morale
);

/**
 * lf_crew_member_ref:
 * @self: a hand
 *
 * Returns: (transfer full): @self
 */
LfCrewMember *
lf_crew_member_ref(LfCrewMember *self);

/**
 * lf_crew_member_unref:
 * @self: (transfer full): a hand
 */
void
lf_crew_member_unref(LfCrewMember *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfCrewMember, lf_crew_member_unref)

/**
 * lf_crew_member_make_name:
 * @seed: the game's seed
 * @index: a running number
 *
 * Returns: (transfer full): a sailor's name built from our own
 *   syllables, the same for the same arguments
 */
gchar *
lf_crew_member_make_name(
	guint32 seed,
	guint   index
);

/* ------------------------------------------------------------------ */
/* Ships at sea that are not the player's                              */
/* ------------------------------------------------------------------ */

#define LF_TYPE_NAVAL_SHIP (lf_naval_ship_get_type())

/**
 * LfNavalShip:
 * @id: her id among the naval ships (not a fleet id)
 * @faction: who sails her
 * @state: what she is doing
 * @ship: (not nullable): her hull, rig and place (the sailing laws'
 *   record; @ship's crew is @crew)
 * @morale: her crew's morale, 0 .. 100
 * @rigging: her rigging, 0 (shot away) .. 1; caps the sail she can set
 * @reload: (array fixed-size=2): seconds until each broadside is ready
 *   (port, starboard)
 * @cargo_value: what her hold is worth in gold
 * @lane: (nullable): the id of the lane she trades on
 * @merchant: which of the lane's merchants she is
 * @tack: the tack she holds when she cannot point at her goal (-1, 1)
 * @tack_time: seconds on that tack (or since she sank)
 * @grapple_wait: seconds before she throws her grapples again (after
 *   the player cut them)
 *
 * A ship sailed by the AI: a lane's merchant, a pirate, a privateer or a
 * navy patrol.
 */
typedef struct {
	guint           id;
	LfNavalFaction  faction;
	LfNavalState    state;
	LfShip         *ship;
	gdouble         morale;
	gdouble         rigging;
	gdouble         reload[2];
	gint            cargo_value;
	gchar          *lane;
	guint           merchant;
	gint            tack;
	gdouble         tack_time;
	gdouble         grapple_wait;
	/*< private >*/
	gint            ref_count;
	gboolean        attacked;   /* the player's first blow was told (U15.4) */
} LfNavalShip;

GType
lf_naval_ship_get_type(void) G_GNUC_CONST;

/**
 * lf_naval_ship_ref:
 * @self: a naval ship
 *
 * Returns: (transfer full): @self
 */
LfNavalShip *
lf_naval_ship_ref(LfNavalShip *self);

/**
 * lf_naval_ship_unref:
 * @self: (transfer full): a naval ship
 */
void
lf_naval_ship_unref(LfNavalShip *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfNavalShip, lf_naval_ship_unref)

/**
 * lf_naval_ship_is_hostile:
 * @self: a naval ship
 * @infamous: the player has attacked a merchant or the navy
 *
 * Returns: %TRUE when she fights the player: pirates and privateers
 *   always, the navy when @infamous, a ship the player fired on
 *   (engaging) always; never one struck or sunk
 */
gboolean
lf_naval_ship_is_hostile(
	const LfNavalShip *self,
	gboolean           infamous
);

/**
 * LfNavalProjectile:
 * @x: world X
 * @z: world Z
 * @height: metres above the sea's surface
 * @vx: metres a second east
 * @vz: metres a second north
 * @vy: metres a second up
 * @shot: what it is
 * @from: who threw it: 0 the player's ship, else a naval ship's id
 *
 * A shot in flight.
 */
typedef struct {
	gdouble     x;
	gdouble     z;
	gdouble     height;
	gdouble     vx;
	gdouble     vz;
	gdouble     vy;
	LfNavalShot shot;
	guint       from;
} LfNavalProjectile;

/* ------------------------------------------------------------------ */
/* LfNaval: the session's sea fights                                   */
/* ------------------------------------------------------------------ */

#define LF_TYPE_NAVAL (lf_naval_get_type())

G_DECLARE_FINAL_TYPE(LfNaval, lf_naval, LF, NAVAL, GObject)

/**
 * LfNaval:
 *
 * A session's naval combat: the AI ships around the player, the shots
 * in flight, boarding and deck fights, prizes, the crews of the
 * player's ships, the sea lanes and the ambushes on crossings
 * (docs/sea/naval.org).  Attached by the session after #LfSea; with
 * sea.combat (and sea.enabled) off it does nothing and a plain run is
 * Daggerfall's.
 */

/**
 * lf_naval_attach:
 * @session: the session
 *
 * Creates the session's naval state once (after lf_sea_attach()):
 * hooks, the deck fights' interior builder, the save section.
 *
 * Returns: (transfer none) (nullable): the session's #LfNaval, %NULL
 *   without a sea
 */
LfNaval *
lf_naval_attach(LfSession *session);

/**
 * lf_naval_get_for_session:
 * @session: the session
 *
 * Returns: (transfer none) (nullable): the session's #LfNaval
 */
LfNaval *
lf_naval_get_for_session(LfSession *session);

/**
 * lf_naval_is_enabled:
 * @self: an #LfNaval
 *
 * Returns: %TRUE with sea.enabled and sea.combat on
 */
gboolean
lf_naval_is_enabled(LfNaval *self);

/**
 * lf_naval_reset:
 * @self: an #LfNaval
 *
 * Forgets the AI ships, shots, prizes, crews and infamy (a new game).
 */
void
lf_naval_reset(LfNaval *self);

/**
 * lf_naval_get_ships:
 * @self: an #LfNaval
 *
 * Returns: (transfer container) (element-type LfNavalShip): the AI ships
 *   around the player, sunk ones included until they are out of sight
 */
GPtrArray *
lf_naval_get_ships(LfNaval *self);

/**
 * lf_naval_find_ship:
 * @self: an #LfNaval
 * @id: a naval id
 *
 * Returns: (transfer none) (nullable): the ship
 */
LfNavalShip *
lf_naval_find_ship(
	LfNaval *self,
	guint    id
);

/**
 * lf_naval_spawn_ship:
 * @self: an #LfNaval
 * @faction: who sails her
 * @klass: her type
 * @world_x: world X
 * @world_z: world Z
 * @heading: her heading
 * @error: return location for a #GError
 *
 * Puts an AI ship to sea with a full crew, her sails set; a hostile one
 * engages the player at once when within %LF_NAVAL_ENGAGE_RANGE
 * (naval-engaged).
 *
 * Returns: her naval id; 0 with %LF_ERROR_NOT_ALLOWED (naval combat off,
 *   no sea here, too shallow for her)
 */
guint
lf_naval_spawn_ship(
	LfNaval        *self,
	LfNavalFaction  faction,
	LfShipClass     klass,
	gdouble         world_x,
	gdouble         world_z,
	gdouble         heading,
	GError        **error
);

/**
 * lf_naval_set_course:
 * @self: an #LfNaval
 * @id: a naval ship's id
 * @world_x: where she is to sail, world X
 * @world_z: world Z
 * @hold: drop her anchor and wait instead
 *
 * The gaps unit: a sailing ship (not engaging, fleeing or struck) steers
 * for the point instead of her lane, tacking as the wind wants, or waits
 * at anchor with @hold.  The captain's escorted merchantman sails this
 * way.  Courses are not saved: their owner sets them every step.
 *
 * Returns: %FALSE for no such ship or a point that is not finite
 */
gboolean
lf_naval_set_course(
	LfNaval  *self,
	guint     id,
	gdouble   world_x,
	gdouble   world_z,
	gboolean  hold
);

/**
 * lf_naval_clear_course:
 * @self: an #LfNaval
 * @id: a naval ship's id
 *
 * Forgets her course (lf_naval_set_course()).
 */
void
lf_naval_clear_course(
	LfNaval *self,
	guint    id
);

/**
 * lf_naval_remove_ship:
 * @self: an #LfNaval
 * @id: a naval id
 *
 * Returns: %TRUE when she was there
 */
gboolean
lf_naval_remove_ship(
	LfNaval *self,
	guint    id
);

/**
 * lf_naval_is_infamous:
 * @self: an #LfNaval
 *
 * Returns: %TRUE once the player fired on or boarded a merchant or the
 *   navy (the navy hunts the player then)
 */
gboolean
lf_naval_is_infamous(LfNaval *self);

/* --- the guns --- */

/**
 * lf_naval_fire:
 * @self: an #LfNaval
 * @ship: 0 for the ship at the player's helm, else a naval id
 * @side: the broadside
 * @shot: what to throw
 * @error: return location for a #GError
 *
 * Fires a broadside square to her side.  Each ballista's elevation is
 * laid for the nearest ship within 40 degrees of the beam on that side
 * (else for 120 m); the guns spread a little, so a long shot misses
 * more.  The broadside then reloads (lf_naval_get_reload_seconds()).
 * Firing on a merchant or the navy makes the player infamous.
 *
 * Returns: the shots thrown; 0 with %LF_ERROR_NOT_ALLOWED (combat off,
 *   no helm, no guns, still reloading)
 */
guint
lf_naval_fire(
	LfNaval      *self,
	guint         ship,
	LfNavalSide   side,
	LfNavalShot   shot,
	GError      **error
);

/**
 * lf_naval_get_reload:
 * @self: an #LfNaval
 * @ship: 0 for the ship at the player's helm, else a naval id
 * @side: the broadside
 *
 * Returns: seconds until @side is ready, 0 when it is; a negative
 *   number for no such ship
 */
gdouble
lf_naval_get_reload(
	LfNaval     *self,
	guint        ship,
	LfNavalSide  side
);

/**
 * lf_naval_get_projectiles:
 * @self: an #LfNaval
 * @out_count: (out): how many
 *
 * Returns: (array length=out_count) (transfer none): the shots in flight
 */
const LfNavalProjectile *
lf_naval_get_projectiles(
	LfNaval *self,
	guint   *out_count
);

/**
 * lf_naval_get_rigging:
 * @self: an #LfNaval
 * @fleet_id: one of the player's ships
 *
 * Returns: her rigging, 0 .. 1 (1 for an unknown ship)
 */
gdouble
lf_naval_get_rigging(
	LfNaval *self,
	guint    fleet_id
);

/**
 * lf_naval_step:
 * @self: an #LfNaval
 * @delta: seconds
 *
 * One tick (the session runs it every pre-update): the AI sails and
 * fires, the shots fly and strike, the lanes' merchants come and go
 * around the player, the lane ambushes roll.  Tests call it directly.
 */
void
lf_naval_step(
	LfNaval *self,
	gdouble  delta
);

/* --- boarding --- */

/**
 * lf_naval_can_grapple:
 * @self: an #LfNaval
 * @id: a naval id
 *
 * Returns: %TRUE when she lies alongside the ship at the player's helm
 *   (sides within %LF_NAVAL_GRAPPLE_REACH, closing at under 3 m/s) and
 *   is neither sunk nor already taken
 */
gboolean
lf_naval_can_grapple(
	LfNaval *self,
	guint    id
);

/**
 * lf_naval_grapple:
 * @self: an #LfNaval
 * @id: a naval id, 0 for the nearest that can be grappled
 * @error: return location for a #GError
 *
 * Throws the grapples: the crews fight (lf_naval_resolve_melee()), and
 * the player crosses to her deck (a custom interior, "boarding:ID") to
 * fight the hands left standing.  Killing them all wins her
 * (#LfNaval::prize-offered); leaving her deck first cuts the grapples.
 * A struck ship is taken without a fight.
 *
 * Returns: %TRUE when the boarding began (or a struck ship was taken);
 *   %FALSE with %LF_ERROR_NOT_ALLOWED (not alongside, no helm)
 */
gboolean
lf_naval_grapple(
	LfNaval  *self,
	guint     id,
	GError  **error
);

/**
 * lf_naval_get_boarding:
 * @self: an #LfNaval
 *
 * Returns: the naval id of the ship being boarded, 0 for none
 */
guint
lf_naval_get_boarding(LfNaval *self);

/**
 * lf_naval_get_fighters_left:
 * @self: an #LfNaval
 *
 * Returns: the foes still standing on the boarded deck
 */
guint
lf_naval_get_fighters_left(LfNaval *self);

/**
 * lf_naval_get_prize:
 * @self: an #LfNaval
 *
 * Returns: the naval id of a won ship waiting for lf_naval_claim_prize(),
 *   0 for none
 */
guint
lf_naval_get_prize(LfNaval *self);

/**
 * lf_naval_claim_prize:
 * @self: an #LfNaval
 * @prize: the ship or her cargo
 * @error: return location for a #GError
 *
 * Takes the won ship into the fleet (anchored where she lies, half the
 * player's hands as her prize crew) or her cargo (gold, a share that
 * raises the crew's morale); ship-captured runs first.
 *
 * Returns: the fleet id of a ship taken, else 0 (the cargo); 0 with
 *   %LF_ERROR_NOT_FOUND without a prize
 */
guint
lf_naval_claim_prize(
	LfNaval       *self,
	LfNavalPrize   prize,
	GError       **error
);

/**
 * lf_naval_get_prizes:
 * @self: an #LfNaval
 *
 * Returns: (transfer full) (element-type guint): the fleet ids of the
 *   ships the player took as prizes, oldest first
 */
GArray *
lf_naval_get_prizes(LfNaval *self);

/* --- crews --- */

/**
 * lf_naval_get_crew:
 * @self: an #LfNaval
 * @fleet_id: one of the player's ships
 *
 * The ship's hands by name, kept in step with her crew count (hired or
 * paid off at the crew hall, lost in a fight).
 *
 * Returns: (transfer none) (nullable) (element-type LfCrewMember): the
 *   roster, %NULL for no such ship
 */
GPtrArray *
lf_naval_get_crew(
	LfNaval *self,
	guint    fleet_id
);

/**
 * lf_naval_get_morale:
 * @self: an #LfNaval
 * @fleet_id: one of the player's ships
 *
 * Returns: her crew's mean morale (50 for no hands or no ship)
 */
gdouble
lf_naval_get_morale(
	LfNaval *self,
	guint    fleet_id
);

/**
 * lf_naval_change_morale:
 * @self: an #LfNaval
 * @fleet_id: one of the player's ships
 * @amount: points to add (negative to take)
 *
 * Moves every hand's morale (clamped to 0 .. 100).
 */
void
lf_naval_change_morale(
	LfNaval *self,
	guint    fleet_id,
	gdouble  amount
);

/**
 * lf_naval_pay_wages:
 * @self: an #LfNaval
 *
 * A day's wages for every hand of the fleet (the session pays them at
 * midnight with sea.living-crews): paid, a hand's morale drifts up
 * towards 70; unpaid (not enough gold), it owes the day and loses 15.
 * Hands whose morale is under 20 desert when their ship is berthed.
 *
 * Returns: the gold paid
 */
gint
lf_naval_pay_wages(LfNaval *self);

/* --- lanes and ambushes --- */

/**
 * lf_naval_get_lanes:
 * @self: an #LfNaval
 *
 * Returns: (transfer container) (element-type LfSeaLane): the sea lanes
 *   known (around the places the player has sailed, and added ones)
 */
GPtrArray *
lf_naval_get_lanes(LfNaval *self);

/**
 * lf_naval_add_lane:
 * @self: an #LfNaval
 * @lane: (transfer none): a lane
 *
 * Adds a lane (a mod's route, a test's); one with the same id is
 * replaced.
 */
void
lf_naval_add_lane(
	LfNaval   *self,
	LfSeaLane *lane
);

/**
 * lf_naval_survey_lanes:
 * @self: an #LfNaval
 * @map_x: a map pixel X
 * @map_y: a map pixel Y
 *
 * Finds the port towns within 40 map pixels and builds their lanes
 * (lf_sea_lanes_build(), 60 pixels at most); the session surveys
 * around the player outside with sea.lanes.
 *
 * Returns: the lanes known afterwards
 */
guint
lf_naval_survey_lanes(
	LfNaval *self,
	gint     map_x,
	gint     map_y
);

/**
 * lf_naval_ambush:
 * @self: an #LfNaval
 * @error: return location for a #GError
 *
 * Hostile ships close around the player at sea: one or two pirates or
 * privateers (deterministic from the seed and the day), 350 to 500 m
 * off and closing (naval-engaged, reason "ambush").
 *
 * Returns: the ships placed; 0 with %LF_ERROR_NOT_ALLOWED (combat off,
 *   not outside, no deep water around)
 */
guint
lf_naval_ambush(
	LfNaval  *self,
	GError  **error
);

/**
 * lf_naval_interrupt_crossing_at:
 * @self: an #LfNaval
 * @at_x: where the voyage was cut, map pixel X
 * @at_y: its map pixel Y
 * @to_x: the crossing's end, map pixel X
 * @to_y: its map pixel Y
 * @minutes_left: the voyage's minutes not yet passed
 * @error: return location for a #GError
 *
 * The gaps unit: a ship passage the ambush cut on its way (the session
 * rolls it when the passage is asked for and cuts the journey there,
 * through the travel-request hook's "interrupt-minutes"): the player is
 * put at the helm of a passage cog at the first deep water from where it
 * was cut towards its end, and lf_naval_ambush() closes in; once the sea
 * is quiet the rest of the voyage's minutes pass and the passage goes on
 * to port.
 *
 * Returns: %TRUE when the passage stopped there; %FALSE with an error
 *   (no sea along the rest of it, sailing off)
 */
gboolean
lf_naval_interrupt_crossing_at(
	LfNaval  *self,
	gint      at_x,
	gint      at_y,
	gint      to_x,
	gint      to_y,
	gint      minutes_left,
	GError  **error
);

/**
 * lf_naval_get_passage:
 * @self: an #LfNaval
 * @out_map_x: (out) (optional): where the interrupted crossing was going
 * @out_map_y: (out) (optional): its map pixel Y
 *
 * A Daggerfall ship crossing that an ambush stopped at sea: the player
 * is at the helm of the passage ship (her fleet id); once the attackers
 * are sunk, taken or out of sight the passage goes on to the port it
 * was bound for.
 *
 * Returns: the passage ship's fleet id, 0 for none
 */
guint
lf_naval_get_passage(
	LfNaval *self,
	gint    *out_map_x,
	gint    *out_map_y
);

/**
 * lf_naval_interrupt_crossing:
 * @self: an #LfNaval
 * @from_x: the crossing's start, map pixel X
 * @from_y: its map pixel Y
 * @to_x: its end, map pixel X
 * @to_y: its map pixel Y
 * @error: return location for a #GError
 *
 * What a crossing ambushed near its end does: the player is put at the
 * helm of a passage cog at the first deep water walking back from the
 * end, and lf_naval_ambush() closes in.  Since the gaps unit the session
 * cuts an ambushed passage on its way instead
 * (lf_naval_interrupt_crossing_at()).
 *
 * Returns: %TRUE when the crossing was stopped; %FALSE with an error
 *   (no sea along it, sailing off)
 */
gboolean
lf_naval_interrupt_crossing(
	LfNaval  *self,
	gint      from_x,
	gint      from_y,
	gint      to_x,
	gint      to_y,
	GError  **error
);

/* --- saves, presentation --- */

/**
 * lf_naval_save_state:
 * @self: an #LfNaval
 *
 * Returns: (transfer floating): the "naval" section: the AI ships near
 *   the player, the boarding and the prize, the prizes taken, the
 *   crews, the infamy and the passage
 */
GVariant *
lf_naval_save_state(LfNaval *self);

/**
 * lf_naval_restore_state:
 * @self: an #LfNaval
 * @state: a section from lf_naval_save_state()
 * @error: return location for a #GError
 *
 * Checks everything before replacing anything.
 *
 * Returns: %TRUE on success; %FALSE with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_naval_restore_state(
	LfNaval   *self,
	GVariant  *state,
	GError   **error
);

/**
 * lf_naval_draw:
 * @self: an #LfNaval
 * @eye: (array fixed-size=3): the camera's engine position
 * @time: the session clock (the swell, the oars)
 *
 * Draws the AI ships (their sails in their colours: a pirate's black, a
 * privateer's red, the navy's blue, a merchant's canvas) and the shots
 * in flight, after lf_sea_draw().
 */
void
lf_naval_draw(
	LfNaval      *self,
	const gfloat *eye,
	gdouble       time
);

/**
 * lf_naval_describe:
 * @self: an #LfNaval
 *
 * Returns: (transfer full) (nullable): the HUD's combat line at the
 *   helm (the broadsides, the crew's morale, the nearest hostile ship),
 *   %NULL when there is none to show
 */
gchar *
lf_naval_describe(LfNaval *self);

/**
 * lf_naval_get_lane_segments:
 * @self: an #LfNaval
 *
 * Returns: (transfer full) (element-type gdouble): the known lanes as
 *   map pixel coordinates, four numbers a lane (x0, y0, x1, y1), for
 *   the map's ink
 */
GArray *
lf_naval_get_lane_segments(LfNaval *self);

G_END_DECLS

#endif /* LF_NAVAL_H */
