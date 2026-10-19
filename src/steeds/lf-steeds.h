/*
 * lf-steeds.h - owned horses and wagons: following, care, coats,
 * wagon sizes and upkeep, the caravan, the merchant yards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3.  Re-derived from the described behaviour of the
 * "Horse Cart and Cargo" Daggerfall Unity mod as Daggerfall Online uses
 * it: no code or art of that mod is used.  Daggerfall's own transport
 * (#LfTransport: the horse and cart items, the transport window, the
 * wagon) stays; the steeds give the horse and the wagon a body in the
 * world, a name, a coat and needs.  Everything is off unless
 * steeds.enabled is on.  See docs/steeds/00_index.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_STEEDS_H
#define LF_STEEDS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-palette.h"
#include "formats/lf-block.h"
#include "formats/lf-blocks-file.h"
#include "worlddata/lf-world-data.h"
#include "items/lf-item.h"
#include "items/lf-item-collection.h"
#include "assets/lf-assets.h"
#include "transport/lf-transport.h"
#include "world/lf-scene.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* Enums                                                              */
/* ------------------------------------------------------------------ */

/**
 * LfSteedKind:
 * @LF_STEED_KIND_HORSE: a horse (nick "horse")
 * @LF_STEED_KIND_WAGON: a wagon (nick "wagon")
 *
 * What an owned steed is.
 */
typedef enum {
	LF_STEED_KIND_HORSE,
	LF_STEED_KIND_WAGON
} LfSteedKind;

GType lf_steed_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STEED_KIND (lf_steed_kind_get_type())

/**
 * LfHorseCoat:
 * @LF_HORSE_COAT_BAY: the game's own brown (nick "bay")
 * @LF_HORSE_COAT_CHESTNUT: reddish brown (nick "chestnut")
 * @LF_HORSE_COAT_BLACK: black (nick "black")
 * @LF_HORSE_COAT_GREY: dappled grey (nick "grey")
 * @LF_HORSE_COAT_WHITE: white (nick "white")
 * @LF_HORSE_COAT_DUN: sandy dun (nick "dun")
 * @LF_HORSE_COAT_PALOMINO: golden (nick "palomino")
 *
 * A horse's coat: a palette recolour of Daggerfall's horse
 * (lf_horse_coat_recolour_palette()).
 */
typedef enum {
	LF_HORSE_COAT_BAY,
	LF_HORSE_COAT_CHESTNUT,
	LF_HORSE_COAT_BLACK,
	LF_HORSE_COAT_GREY,
	LF_HORSE_COAT_WHITE,
	LF_HORSE_COAT_DUN,
	LF_HORSE_COAT_PALOMINO
} LfHorseCoat;

GType lf_horse_coat_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HORSE_COAT (lf_horse_coat_get_type())

/**
 * LF_HORSE_COAT_COUNT:
 *
 * The number of coats.
 */
#define LF_HORSE_COAT_COUNT (7)

/**
 * LfSteedRarity:
 * @LF_STEED_RARITY_COMMON: a stable's horse (nick "common")
 * @LF_STEED_RARITY_RARE: a reward of a world quest, bonded from the first
 *   day (nick "rare"); with steeds.rare-edge it also runs faster
 *
 * How a horse came to the player; saved with the steed (the steeds
 * section, since version 5).
 */
typedef enum {
	LF_STEED_RARITY_COMMON,
	LF_STEED_RARITY_RARE
} LfSteedRarity;

GType lf_steed_rarity_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STEED_RARITY (lf_steed_rarity_get_type())

/**
 * LfWagonSize:
 * @LF_WAGON_SIZE_SMALL: a light cart: little load, a quick pace (nick
 *   "small")
 * @LF_WAGON_SIZE_MEDIUM: Daggerfall's wagon: 750 kg at the classic pace
 *   (nick "medium")
 * @LF_WAGON_SIZE_LARGE: the caravan: a heavy load, a slow pace and an
 *   inside to stand in (nick "large")
 *
 * The three wagons (lf_wagon_size_get_capacity() and friends).
 */
typedef enum {
	LF_WAGON_SIZE_SMALL,
	LF_WAGON_SIZE_MEDIUM,
	LF_WAGON_SIZE_LARGE
} LfWagonSize;

GType lf_wagon_size_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WAGON_SIZE (lf_wagon_size_get_type())

/**
 * LfSteedState:
 * @LF_STEED_STATE_FOLLOWING: walks after the player outside (a wagon
 *   after the active horse) and travels with the player (nick
 *   "following")
 * @LF_STEED_STATE_PARKED: stays where it was left (nick "parked")
 * @LF_STEED_STATE_RIDDEN: carries the player (the active horse, and the
 *   active wagon in cart mode) (nick "ridden")
 * @LF_STEED_STATE_STABLED: kept and fed at a merchant yard (nick
 *   "stabled")
 *
 * Where an owned steed is.
 */
typedef enum {
	LF_STEED_STATE_FOLLOWING,
	LF_STEED_STATE_PARKED,
	LF_STEED_STATE_RIDDEN,
	LF_STEED_STATE_STABLED
} LfSteedState;

GType lf_steed_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STEED_STATE (lf_steed_state_get_type())

/**
 * LfSteedYardKind:
 * @LF_STEED_YARD_STABLE: horses, feed and stabling (nick "stable")
 * @LF_STEED_YARD_WAGON: wagons and repairs (nick "wagon-yard")
 *
 * The two merchant yards.
 */
typedef enum {
	LF_STEED_YARD_STABLE,
	LF_STEED_YARD_WAGON
} LfSteedYardKind;

GType lf_steed_yard_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STEED_YARD_KIND (lf_steed_yard_kind_get_type())

/**
 * LfSteedOfferAction:
 * @LF_STEED_OFFER_BUY_HORSE: buy a horse of the offer's coat (nick
 *   "buy-horse")
 * @LF_STEED_OFFER_BUY_WAGON: buy a wagon of the offer's size (nick
 *   "buy-wagon")
 * @LF_STEED_OFFER_FEED: feed and rest an owned horse (nick "feed")
 * @LF_STEED_OFFER_STABLE: leave an owned horse at the stable (nick
 *   "stable")
 * @LF_STEED_OFFER_FETCH: take a stabled horse back (nick "fetch")
 * @LF_STEED_OFFER_REPAIR: mend an owned wagon (nick "repair")
 * @LF_STEED_OFFER_SELL: sell an owned steed for half its price (nick
 *   "sell")
 *
 * What a yard's offer does.
 */
typedef enum {
	LF_STEED_OFFER_BUY_HORSE,
	LF_STEED_OFFER_BUY_WAGON,
	LF_STEED_OFFER_FEED,
	LF_STEED_OFFER_STABLE,
	LF_STEED_OFFER_FETCH,
	LF_STEED_OFFER_REPAIR,
	LF_STEED_OFFER_SELL
} LfSteedOfferAction;

GType lf_steed_offer_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STEED_OFFER_ACTION (lf_steed_offer_action_get_type())

/**
 * LfSteedStep:
 * @LF_STEED_STEP_IDLE: close enough, no move (nick "idle")
 * @LF_STEED_STEP_MOVED: walked towards its leader (nick "moved")
 * @LF_STEED_STEP_BLOCKED: the ground ahead is too steep (nick "blocked")
 * @LF_STEED_STEP_SNAPPED: too far behind: placed behind the leader
 *   (nick "snapped")
 *
 * What one follow step did (lf_steed_follow_step()).
 */
typedef enum {
	LF_STEED_STEP_IDLE,
	LF_STEED_STEP_MOVED,
	LF_STEED_STEP_BLOCKED,
	LF_STEED_STEP_SNAPPED
} LfSteedStep;

GType lf_steed_step_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STEED_STEP (lf_steed_step_get_type())

/* ------------------------------------------------------------------ */
/* Constants                                                          */
/* ------------------------------------------------------------------ */

/**
 * LF_STEEDS_SAVE_SECTION:
 *
 * The save section of the owned steeds (version 1): every steed with
 * its care, state and place, the wagons' cargo, the active horse and
 * wagon.
 */
#define LF_STEEDS_SAVE_SECTION "steeds"

/**
 * LF_STEEDS_MAX:
 *
 * The most steeds (horses and wagons together) a character owns.
 */
#define LF_STEEDS_MAX (12)

/**
 * LF_STEED_NAME_MAX:
 *
 * The longest steed name, in characters.
 */
#define LF_STEED_NAME_MAX (24)

/**
 * LF_STEED_HUNGER_PER_HOUR:
 *
 * Hunger a horse gains per game hour away from a stable: from fed (0)
 * to starving (100) in three days.
 */
#define LF_STEED_HUNGER_PER_HOUR (100.0 / 72.0)

/**
 * LF_STEED_STAMINA_PER_KM:
 *
 * Stamina a ridden horse spends per kilometre (a fresh horse rides
 * 12.5 km before it tires).
 */
#define LF_STEED_STAMINA_PER_KM (8.0)

/**
 * LF_STEED_STAMINA_REST_PER_HOUR:
 *
 * Stamina a horse regains per game hour when not ridden (halved when
 * hungry, quartered when starving).
 */
#define LF_STEED_STAMINA_REST_PER_HOUR (12.0)

/**
 * LF_STEED_BOND_PER_KM:
 *
 * Bond a horse gains per kilometre ridden.
 */
#define LF_STEED_BOND_PER_KM (0.5)

/**
 * LF_STEED_NEGLECT_HUNGER:
 *
 * The hunger from which a horse is neglected: its bond falls by
 * %LF_STEED_NEGLECT_BOND_PER_HOUR.
 */
#define LF_STEED_NEGLECT_HUNGER (90.0)

/**
 * LF_STEED_NEGLECT_BOND_PER_HOUR:
 *
 * Bond a neglected horse loses per game hour.
 */
#define LF_STEED_NEGLECT_BOND_PER_HOUR (0.5)

/**
 * LF_STEED_FOLLOW_SLACK:
 *
 * Units beyond the follow distance a steed tolerates before it walks.
 */
#define LF_STEED_FOLLOW_SLACK (1.0f)

/**
 * LF_STEED_RUN_SPEED:
 *
 * The fastest a following steed moves, units per second.
 */
#define LF_STEED_RUN_SPEED (12.0f)

/**
 * LF_STEED_MAX_SLOPE:
 *
 * The steepest rise (height per unit walked) a steed climbs.
 */
#define LF_STEED_MAX_SLOPE (1.2f)

/**
 * LF_STEED_KICK_REACH:
 *
 * The gaps unit (G2, `steeds.combat`): a following horse fights the
 * hostile foes within this many units of it.
 */
#define LF_STEED_KICK_REACH (2.2f)

/**
 * LF_STEED_COMBAT_SECONDS:
 *
 * A following horse's fight (`steeds.combat`) takes a round this often:
 * it kicks the nearest foe in reach, each foe in reach strikes at it.
 */
#define LF_STEED_COMBAT_SECONDS (2.0)

/**
 * LF_STEED_LAME_HEALTH:
 *
 * A horse beaten down to no health stops and will not follow (it is
 * parked) until it mended back to this much.
 */
#define LF_STEED_LAME_HEALTH (25.0)

/**
 * LF_STEED_HEAL_PER_HOUR:
 *
 * Health a hurt horse mends per game hour (four times as much in a
 * stable).
 */
#define LF_STEED_HEAL_PER_HOUR (5.0)

/**
 * LF_STEED_SNAP_DISTANCE:
 *
 * A following steed farther than this from its leader is placed behind
 * it (it caught up off screen).
 */
#define LF_STEED_SNAP_DISTANCE (80.0f)

/**
 * LF_STEED_REACH:
 *
 * How near (units) a parked steed must be to be mounted, a wagon to be
 * opened, a caravan to be entered.
 */
#define LF_STEED_REACH (10.0f)

/**
 * LF_STEED_CALL_DISTANCE:
 *
 * How far (units) the call (action call-steed) reaches parked steeds.
 */
#define LF_STEED_CALL_DISTANCE (400.0f)

/**
 * LF_STEED_YARD_REACH:
 *
 * How near (units) the player must stand to a yard's post to trade.
 */
#define LF_STEED_YARD_REACH (5.0f)

/* ------------------------------------------------------------------ */
/* LfSteed                                                            */
/* ------------------------------------------------------------------ */

/**
 * LfSteed:
 * @id: the steed's id, from 1, never reused by the character
 * @kind: horse or wagon
 * @name: its name
 * @coat: a horse's coat
 * @size: a wagon's size
 * @state: where it is
 * @stamina: a horse's stamina, 0 (spent) .. 100 (fresh)
 * @hunger: a horse's hunger, 0 (fed) .. 100 (starving)
 * @bond: a horse's bond with the player, 0 .. 100
 * @condition: a wagon's condition, 0 (broken) .. 100 (new)
 * @distance: units travelled (a horse: ridden; a wagon: since its last
 *   repair)
 * @map_x: the world map pixel where it was left or stabled (-1 none)
 * @map_y: the map pixel's Y
 * @place: (nullable): the name of the place (the town of its stable)
 * @has_position: whether @position is set
 * @position: (array fixed-size=3): Daggerfall world X, the height and
 *   world Z of a steed outside
 * @heading: the way it faces, degrees (0 north, 90 east)
 * @health: a horse's health, 0 (down) .. 100 (whole) (the gaps unit G2:
 *   with `steeds.combat` foes hurt a following horse; saved since the
 *   steeds section's version 4)
 * @rarity: how it came to the player (a rare mount is a world quest's
 *   reward)
 *
 * One owned steed.  Reference counted; steeds handed out are copies.
 */
typedef struct {
	/*< private >*/
	gint          ref_count;
	/*< public >*/
	guint         id;
	LfSteedKind   kind;
	gchar        *name;
	LfHorseCoat   coat;
	LfWagonSize   size;
	LfSteedState  state;
	gdouble       stamina;
	gdouble       hunger;
	gdouble       bond;
	gdouble       condition;
	gdouble       distance;
	gint          map_x;
	gint          map_y;
	gchar        *place;
	gboolean      has_position;
	gdouble       position[3];
	gdouble       heading;
	gdouble       health;
	LfSteedRarity rarity;
} LfSteed;

GType lf_steed_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STEED (lf_steed_get_type())

/**
 * lf_steed_new_horse:
 * @name: (nullable): its name ("Horse" when %NULL or empty)
 * @coat: its coat
 *
 * A fresh horse: stamina 100, hunger 0, bond 25, following, no place.
 * Its id is 0 until an #LfSteeds owns it.
 *
 * Returns: (transfer full): the horse
 */
LfSteed *
lf_steed_new_horse(
	const gchar *name,
	LfHorseCoat  coat
);

/**
 * lf_steed_new_rare:
 * @id: a rare mount's id (a reward of a world quest, "ash-courser")
 *
 * A new rare horse for @id: named from the id ("ash-courser" becomes
 * "Ash Courser"), a coat the id fixes (the known ids have their own,
 * any other id a stable pick from a hash of it), and a bond of 100 from
 * the first day, which is the whole of its edge (the steed's speed
 * factor grows with the bond).
 *
 * Returns: (transfer full): the horse
 */
LfSteed *
lf_steed_new_rare(const gchar *id);

/**
 * lf_steed_new_wagon:
 * @size: its size
 *
 * A new wagon (condition 100, following), named after its size.
 *
 * Returns: (transfer full): the wagon
 */
LfSteed *
lf_steed_new_wagon(LfWagonSize size);

/**
 * lf_steed_copy:
 * @self: a steed
 *
 * Returns: (transfer full): a deep copy
 */
LfSteed *
lf_steed_copy(const LfSteed *self);

/**
 * lf_steed_ref:
 * @self: a steed
 *
 * Returns: (transfer full): @self
 */
LfSteed *
lf_steed_ref(LfSteed *self);

/**
 * lf_steed_unref:
 * @self: (transfer full): a steed
 */
void
lf_steed_unref(LfSteed *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSteed, lf_steed_unref)

/* ------------------------------------------------------------------ */
/* The laws (pure; the session and the tests share them)             */
/* ------------------------------------------------------------------ */

/**
 * lf_steed_care_advance:
 * @steed: a horse (wagons are left alone)
 * @hours: game hours that passed (0 or more)
 * @ridden_km: kilometres it was ridden in that time
 *
 * The care simulation: away from a stable hunger rises by
 * %LF_STEED_HUNGER_PER_HOUR; riding spends %LF_STEED_STAMINA_PER_KM
 * (half again when hungry past 75) and adds %LF_STEED_BOND_PER_KM,
 * standing regains %LF_STEED_STAMINA_REST_PER_HOUR (halved past 60
 * hunger, quartered past %LF_STEED_NEGLECT_HUNGER); a horse that stays
 * past %LF_STEED_NEGLECT_HUNGER loses %LF_STEED_NEGLECT_BOND_PER_HOUR of
 * bond.  A stabled horse is fed and rested: hunger falls to 0 and
 * stamina recovers at twice the rate.  Every value stays in 0 .. 100.
 */
void
lf_steed_care_advance(
	LfSteed *steed,
	gdouble  hours,
	gdouble  ridden_km
);

/**
 * lf_steed_get_speed_factor:
 * @steed: a horse
 *
 * Neglect slows a horse: the factor its riding speed is scaled by,
 * the product of stamina (1 from 25 up, down to 0.6 when spent), hunger
 * (1 up to 50, down to 0.7 when starving) and bond (0.95 .. 1.05).
 *
 * Returns: the factor, 0.42 .. 1.05 (1 for a wagon)
 */
gdouble
lf_steed_get_speed_factor(const LfSteed *steed);

/**
 * lf_steed_feed:
 * @steed: a horse
 * @amount: hunger taken away (positive)
 * @bond: bond added
 *
 * Feeds a horse (stable feed or an item).
 */
void
lf_steed_feed(
	LfSteed *steed,
	gdouble  amount,
	gdouble  bond
);

/**
 * lf_steed_item_feed_value:
 * @item: an item
 *
 * What feeding @item to a horse does: plant ingredients are fodder.
 *
 * Returns: the hunger it takes away, 0 when a horse will not eat it
 */
gdouble
lf_steed_item_feed_value(LfItem *item);

/**
 * lf_wagon_size_get_capacity:
 * @size: a wagon size
 *
 * Returns: what the wagon carries, kilograms (400, 750, 1500)
 */
gdouble
lf_wagon_size_get_capacity(LfWagonSize size);

/**
 * lf_wagon_size_get_speed:
 * @size: a wagon size
 *
 * Returns: its pace against Daggerfall's cart (1.15, 1, 0.8)
 */
gdouble
lf_wagon_size_get_speed(LfWagonSize size);

/**
 * lf_wagon_size_get_price:
 * @size: a wagon size
 *
 * Returns: its price at a wagon yard, gold
 */
gint
lf_wagon_size_get_price(LfWagonSize size);

/**
 * lf_wagon_size_get_wear:
 * @size: a wagon size
 *
 * Returns: the condition it loses per kilometre (1.5, 1, 0.8)
 */
gdouble
lf_wagon_size_get_wear(LfWagonSize size);

/**
 * lf_wagon_size_get_name:
 * @size: a wagon size
 *
 * Returns: (transfer none): "Cart", "Wagon" or "Caravan"
 */
const gchar *
lf_wagon_size_get_name(LfWagonSize size);

/**
 * lf_wagon_size_has_caravan:
 * @size: a wagon size
 *
 * Returns: %TRUE when the wagon has an inside to enter (the large one)
 */
gboolean
lf_wagon_size_has_caravan(LfWagonSize size);

/**
 * lf_wagon_get_speed_factor:
 * @size: a wagon size
 * @condition: its condition, 0 .. 100
 *
 * The wagon's pace (lf_wagon_size_get_speed()) times its condition's
 * (1 from 50 up, down to 0.75 near broken).
 *
 * Returns: the factor; 0 for a broken wagon (condition 0)
 */
gdouble
lf_wagon_get_speed_factor(
	LfWagonSize size,
	gdouble     condition
);

/**
 * lf_wagon_wear:
 * @steed: a wagon (horses are left alone)
 * @km: kilometres travelled
 *
 * Upkeep: the wagon loses lf_wagon_size_get_wear() condition per
 * kilometre (down to 0, broken) and counts the distance.
 */
void
lf_wagon_wear(
	LfSteed *steed,
	gdouble  km
);

/**
 * lf_wagon_get_repair_cost:
 * @size: a wagon size
 * @condition: its condition
 *
 * Returns: the gold a wagon yard asks to mend it to 100 (0 when whole)
 */
gint
lf_wagon_get_repair_cost(
	LfWagonSize size,
	gdouble     condition
);

/**
 * lf_horse_coat_get_name:
 * @coat: a coat
 *
 * Returns: (transfer none): its name ("Bay", "Chestnut", ...)
 */
const gchar *
lf_horse_coat_get_name(LfHorseCoat coat);

/**
 * lf_horse_coat_get_price:
 * @coat: a coat
 *
 * Returns: a horse's price at a stable, gold (rarer coats cost more)
 */
gint
lf_horse_coat_get_price(LfHorseCoat coat);

/**
 * lf_horse_coat_recolour_palette:
 * @palette: Daggerfall's palette (ART_PAL.COL)
 * @coat: a coat
 *
 * The coat as a palette recolour: every warm brown of @palette (the
 * horse's hide, mane and tail) is moved to the coat's colour ramp at
 * the same lightness; greys, the tack's metal and the transparent index
 * stay.  %LF_HORSE_COAT_BAY is the game's own horse (an unchanged copy).
 * Run over the player's own art at run time; nothing is stored.
 *
 * Returns: (transfer full): the recoloured palette
 */
LfPalette *
lf_horse_coat_recolour_palette(
	LfPalette   *palette,
	LfHorseCoat  coat
);

/**
 * LfSteedGroundFunc:
 * @x: engine X
 * @z: engine Z
 * @out_height: (out): the ground's engine Y there
 * @user_data: (closure): the caller's data
 *
 * The ground under a point (lf_overworld_ground_func() fits).
 *
 * Returns: %FALSE where the ground is unknown
 */
typedef gboolean (*LfSteedGroundFunc) (gfloat    x,
                                       gfloat    z,
                                       gfloat   *out_height,
                                       gpointer  user_data);

/**
 * lf_steed_follow_step:
 * @position: (inout) (array fixed-size=3): the steed's feet, engine units
 * @heading: (inout): the way it faces, degrees
 * @leader: (array fixed-size=3): its leader's feet (the player, or the
 *   horse for a wagon)
 * @leader_heading: the way the leader faces, degrees (where a snapped
 *   steed lands: behind it)
 * @distance: how far behind it walks
 * @delta: seconds
 * @ground: (nullable) (scope call) (closure user_data): the ground;
 *   without it the steed keeps its leader's height
 * @user_data: data for @ground
 *
 * One step of following: a steed farther than @distance +
 * %LF_STEED_FOLLOW_SLACK walks straight at its leader, faster the
 * farther it is (up to %LF_STEED_RUN_SPEED), stopping @distance short;
 * it stands on the ground and will not climb a rise steeper than
 * %LF_STEED_MAX_SLOPE (it slides along the free axis, else is blocked);
 * farther than %LF_STEED_SNAP_DISTANCE it is placed @distance behind the
 * leader.
 *
 * Returns: what the step did
 */
LfSteedStep
lf_steed_follow_step(
	gfloat             *position,
	gfloat             *heading,
	const gfloat       *leader,
	gfloat              leader_heading,
	gfloat              distance,
	gdouble             delta,
	LfSteedGroundFunc   ground,
	gpointer            user_data
);

/**
 * lf_steed_avoid:
 * @collision: (nullable): the space's collision world
 * @before: (array fixed-size=3): where the steed stood before its step
 * @where: (inout) (array fixed-size=3): where the step took it
 * @heading: (inout): the way it faces, degrees
 * @ground: (nullable) (scope call) (closure user_data): the ground
 * @user_data: data for @ground
 *
 * The gaps unit (G2): a following steed's step (lf_steed_follow_step())
 * that would take its body (0.7 units wide at the chest) into the
 * collision (a house, a wall) is turned 45, 90 or 135 degrees to either
 * side at the same length, onto ground no steeper than
 * %LF_STEED_MAX_SLOPE; when every turn is blocked it stays at @before.
 * A local turn: walking round a whole block is the exterior planner's.
 *
 * Returns: %TRUE when @where is clear (moved or turned), %FALSE when the
 *   steed stays at @before
 */
gboolean
lf_steed_avoid(
	LfCollisionWorld  *collision,
	const gfloat      *before,
	gfloat            *where,
	gfloat            *heading,
	LfSteedGroundFunc  ground,
	gpointer           user_data
);

/* ------------------------------------------------------------------ */
/* LfSteedOffer                                                       */
/* ------------------------------------------------------------------ */

/**
 * LfSteedOffer:
 * @action: what it does
 * @label: (not nullable): the line the yard's window shows
 * @price: its price, gold (negative: the yard pays, a sale)
 * @coat: the coat of a horse for sale
 * @size: the size of a wagon for sale
 * @steed: the owned steed it acts on (0 for a purchase)
 * @available: whether it can be taken now (enough gold, room, reach)
 *
 * One line of a yard's window (lf_steeds_get_offers()).
 */
typedef struct {
	/*< private >*/
	gint                ref_count;
	/*< public >*/
	LfSteedOfferAction  action;
	gchar              *label;
	gint                price;
	LfHorseCoat         coat;
	LfWagonSize         size;
	guint               steed;
	gboolean            available;
} LfSteedOffer;

GType lf_steed_offer_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STEED_OFFER (lf_steed_offer_get_type())

/**
 * lf_steed_offer_ref:
 * @self: an offer
 *
 * Returns: (transfer full): @self
 */
LfSteedOffer *
lf_steed_offer_ref(LfSteedOffer *self);

/**
 * lf_steed_offer_unref:
 * @self: (transfer full): an offer
 */
void
lf_steed_offer_unref(LfSteedOffer *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSteedOffer, lf_steed_offer_unref)

/* ------------------------------------------------------------------ */
/* The yards in the world data                                        */
/* ------------------------------------------------------------------ */

/**
 * LF_STEED_YARDS_OWNER:
 *
 * The world-data owner of the yards' block overrides.
 */
#define LF_STEED_YARDS_OWNER "steeds"

/**
 * lf_steed_yards_lay_out:
 * @block: an RMB town block
 *
 * The block with its merchant yards: beside its first tavern, on the
 * nearest open ground of the block's automap (a 5 x 5 cell square
 * clear of buildings and flats), a stable (a horse and a haystack of
 * Daggerfall's flats) and, a few paces on, a wagon yard (a signpost and
 * a log pile).  Both are block-level flats, so every town using the
 * block shows them.
 *
 * Returns: (transfer full) (nullable): a new block with the yards, or
 *   %NULL when @block has no tavern or no open ground beside it
 */
LfRmbBlock *
lf_steed_yards_lay_out(LfRmbBlock *block);

/**
 * lf_steed_yards_register:
 * @world_data: the world-data registry
 * @blocks: the blocks archive (read through @world_data)
 *
 * Places the yards in every town block with a tavern: drops the earlier
 * yards (owner %LF_STEED_YARDS_OWNER) and registers
 * lf_steed_yards_lay_out() of each block as a block override of
 * priority 0, so any mod's override of the same block wins (that block
 * then has no yard).
 *
 * Returns: the number of blocks given yards
 */
guint
lf_steed_yards_register(
	LfWorldData  *world_data,
	LfBlocksFile *blocks
);

/**
 * lf_steed_yards_find_in_scene:
 * @scene: a town's scene (the exterior's pixel scene)
 * @origin: (array fixed-size=3): the scene's origin, engine space
 * @feet: (array fixed-size=3): the player's feet, engine space
 * @reach: how near the post must be
 * @out_kind: (out) (optional): the yard found
 * @out_position: (out caller-allocates) (optional) (array fixed-size=3):
 *   its post, engine space
 *
 * Finds the nearest yard post (the stable's horse beside its haystack,
 * the wagon yard's signpost beside its logs) within @reach.
 *
 * Returns: %TRUE when one is within @reach
 */
gboolean
lf_steed_yards_find_in_scene(
	LfScene         *scene,
	const gfloat    *origin,
	const gfloat    *feet,
	gfloat           reach,
	LfSteedYardKind *out_kind,
	gfloat          *out_position
);

/* ------------------------------------------------------------------ */
/* LfSteeds                                                           */
/* ------------------------------------------------------------------ */

#define LF_TYPE_STEEDS (lf_steeds_get_type())

G_DECLARE_FINAL_TYPE(LfSteeds, lf_steeds, LF, STEEDS, GObject)

/**
 * LfSteeds:
 *
 * The character's horses and wagons, one per #LfSession
 * (lf_steeds_attach()).  With steeds.enabled:
 *
 * - the active horse is Daggerfall's horse item, the active wagon its
 *   cart item and the wagon's cargo (#LfTransport); buying the first
 *   horse or wagon gives the item, a horse or cart item the player
 *   already carries becomes an owned bay horse or a medium wagon;
 * - outside, steeds not ridden follow the player (the wagon after the
 *   horse) or stay parked; inside, they wait at the door; following
 *   steeds travel with the player, parked and stabled ones stay;
 * - mounting needs the active horse within %LF_STEED_REACH (and the
 *   cart a whole active wagon), opening the wagon needs it near (or the
 *   caravan's inside);
 * - care runs on game time; the riding speed follows the active horse's
 *   lf_steed_get_speed_factor() (and the wagon's), the wagon's capacity
 *   its size;
 * - the merchant yards sell horses, wagons, feed, stabling and repairs.
 *
 * Saved as %LF_STEEDS_SAVE_SECTION.  New game: nothing owned.
 *
 * Signals: #LfSteeds::changed, #LfSteeds::yard-activated.
 */

/**
 * LfSteeds::changed:
 * @steeds: the #LfSteeds
 *
 * Something owned, its state, place or care changed (care changes are
 * announced at most once a game minute).
 */

/**
 * lf_steeds_attach:
 * @session: an #LfSession
 *
 * Creates the session's steeds once (later calls return it): its save
 * section, its hooks (new game, load, post-update, space changes,
 * inventory changes, travel, activation), the caravan's interior builder
 * and the transport's check; with steeds.enabled and steeds.yards the
 * yards are placed in the world data.
 *
 * Returns: (transfer none): the session's steeds
 */
LfSteeds *
lf_steeds_attach(LfSession *session);

/**
 * lf_steeds_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the steeds of @session
 */
LfSteeds *
lf_steeds_get_for_session(LfSession *session);

/**
 * lf_steeds_is_enabled:
 * @self: an #LfSteeds
 *
 * Returns: steeds.enabled
 */
gboolean
lf_steeds_is_enabled(LfSteeds *self);

/**
 * lf_steeds_add:
 * @self: an #LfSteeds
 * @steed: a steed to own (copied; its id is ignored)
 * @error: return location for a #GError
 *
 * Owns a steed beside the player (following outside).  The first horse
 * and the first wagon become active and give their transport item.
 *
 * Returns: the new id, 0 with %LF_ERROR_NOT_ALLOWED past
 *   %LF_STEEDS_MAX (or with steeds off), %LF_ERROR_INVALID_DATA for a
 *   bad steed
 */
guint
lf_steeds_add(
	LfSteeds  *self,
	LfSteed   *steed,
	GError   **error
);

/**
 * lf_steeds_remove:
 * @self: an #LfSteeds
 * @id: an owned steed
 * @error: return location for a #GError
 *
 * Gives a steed up (sold).  The ridden one must be dismounted first; a
 * wagon's cargo goes to the next wagon, else it is lost with the wagon
 * (refused unless empty); the active one is replaced by the next of its
 * kind, else its transport item goes.
 *
 * Returns: %TRUE when removed
 */
gboolean
lf_steeds_remove(
	LfSteeds  *self,
	guint      id,
	GError   **error
);

/**
 * lf_steeds_get:
 * @self: an #LfSteeds
 * @id: a steed id
 *
 * Returns: (transfer full) (nullable): a copy of the steed
 */
LfSteed *
lf_steeds_get(
	LfSteeds *self,
	guint     id
);

/**
 * lf_steeds_list:
 * @self: an #LfSteeds
 *
 * Returns: (transfer container) (element-type LfSteed): copies of every
 *   owned steed, oldest first
 */
GPtrArray *
lf_steeds_list(LfSteeds *self);

/**
 * lf_steeds_get_count:
 * @self: an #LfSteeds
 * @kind: what to count
 *
 * Returns: the owned steeds of @kind
 */
guint
lf_steeds_get_count(
	LfSteeds    *self,
	LfSteedKind  kind
);

/**
 * lf_steeds_get_active:
 * @self: an #LfSteeds
 * @kind: horse or wagon
 *
 * Returns: the active steed's id, 0 for none
 */
guint
lf_steeds_get_active(
	LfSteeds    *self,
	LfSteedKind  kind
);

/**
 * lf_steeds_set_active:
 * @self: an #LfSteeds
 * @id: an owned steed, not stabled
 * @error: return location for a #GError
 *
 * Makes @id the horse (or wagon) the player rides; changing the wagon
 * swaps the cargo the transport's wagon holds.  Refused while riding.
 *
 * Returns: %TRUE when active
 */
gboolean
lf_steeds_set_active(
	LfSteeds  *self,
	guint      id,
	GError   **error
);

/**
 * lf_steeds_rename:
 * @self: an #LfSteeds
 * @id: an owned steed
 * @name: its new name (trimmed, at most %LF_STEED_NAME_MAX characters)
 * @error: return location for a #GError
 *
 * Returns: %TRUE when renamed; %LF_ERROR_INVALID_DATA for an empty name
 */
gboolean
lf_steeds_rename(
	LfSteeds     *self,
	guint         id,
	const gchar  *name,
	GError      **error
);

/**
 * lf_steeds_set_care:
 * @self: an #LfSteeds
 * @id: an owned horse
 * @stamina: 0 .. 100 (clamped)
 * @hunger: 0 .. 100
 * @bond: 0 .. 100
 *
 * Sets a horse's needs (scripts, tests).
 *
 * Returns: %FALSE for no such horse
 */
gboolean
lf_steeds_set_care(
	LfSteeds *self,
	guint     id,
	gdouble   stamina,
	gdouble   hunger,
	gdouble   bond
);

/**
 * lf_steeds_set_condition:
 * @self: an #LfSteeds
 * @id: an owned wagon
 * @condition: 0 .. 100 (clamped)
 *
 * Returns: %FALSE for no such wagon
 */
gboolean
lf_steeds_set_condition(
	LfSteeds *self,
	guint     id,
	gdouble   condition
);

/**
 * lf_steeds_feed_item:
 * @self: an #LfSteeds
 * @id: an owned horse within %LF_STEED_REACH (or the ridden one)
 * @item: an item of the player's inventory (lf_steed_item_feed_value())
 * @error: return location for a #GError
 *
 * Feeds one of @item to the horse (the stack shrinks by one).
 *
 * Returns: %TRUE when eaten; %LF_ERROR_NOT_ALLOWED when the horse is not
 *   near or will not eat it
 */
gboolean
lf_steeds_feed_item(
	LfSteeds  *self,
	guint      id,
	LfItem    *item,
	GError   **error
);

/**
 * lf_steeds_simulate:
 * @self: an #LfSteeds
 * @hours: game hours
 * @ridden_km: kilometres the active horse (and in cart mode the active
 *   wagon) were ridden in that time
 *
 * Advances every steed's care (and the ridden wagon's wear) and applies
 * the riding speed.  The session's tick does it from the game clock and
 * the player's movement; scripts and tests call it directly.
 */
void
lf_steeds_simulate(
	LfSteeds *self,
	gdouble   hours,
	gdouble   ridden_km
);

/**
 * lf_steeds_get_ride_factor:
 * @self: an #LfSteeds
 * @mode: %LF_TRANSPORT_MODE_HORSE or %LF_TRANSPORT_MODE_CART
 *
 * The factor the steeds put on the riding speed of @mode: the active
 * horse's lf_steed_get_speed_factor() (times the active wagon's
 * lf_wagon_get_speed_factor() for the cart).  1 with steeds off or
 * nothing active.  lf_transport_get_ride_speed() includes it.
 *
 * Returns: the factor
 */
gdouble
lf_steeds_get_ride_factor(
	LfSteeds        *self,
	LfTransportMode  mode
);

/**
 * lf_steeds_park:
 * @self: an #LfSteeds
 * @id: an owned steed outside (following or parked)
 * @error: return location for a #GError
 *
 * The steed stays where it stands.
 *
 * Returns: %TRUE when parked
 */
gboolean
lf_steeds_park(
	LfSteeds  *self,
	guint      id,
	GError   **error
);

/**
 * lf_steeds_follow:
 * @self: an #LfSteeds
 * @id: an owned steed, parked within %LF_STEED_CALL_DISTANCE outside
 * @error: return location for a #GError
 *
 * The steed follows the player again.
 *
 * Returns: %TRUE when following
 */
gboolean
lf_steeds_follow(
	LfSteeds  *self,
	guint      id,
	GError   **error
);

/**
 * lf_steeds_call:
 * @self: an #LfSteeds
 *
 * The call (action call-steed): parked steeds within
 * %LF_STEED_CALL_DISTANCE of the player outside follow again.
 *
 * Returns: how many answered
 */
guint
lf_steeds_call(LfSteeds *self);

/**
 * lf_steeds_get_position:
 * @self: an #LfSteeds
 * @id: an owned steed
 * @out_position: (out caller-allocates) (array fixed-size=3): its feet,
 *   engine space
 *
 * Returns: %TRUE when the player is outside and the steed is in reach of
 *   the streamed world (ridden, following or parked; not stabled)
 */
gboolean
lf_steeds_get_position(
	LfSteeds *self,
	guint     id,
	gfloat   *out_position
);

/**
 * lf_steeds_is_near:
 * @self: an #LfSteeds
 * @id: an owned steed
 * @reach: units
 *
 * Returns: %TRUE when the steed is ridden, or outside within @reach of
 *   the player
 */
gboolean
lf_steeds_is_near(
	LfSteeds *self,
	guint     id,
	gfloat    reach
);

/**
 * lf_steeds_place_beside:
 * @self: an #LfSteeds
 * @id: an owned steed
 * @error: return location for a #GError
 *
 * Puts the steed beside the player outside (a following steed, fetched
 * or bought).  %LF_ERROR_NOT_ALLOWED inside.
 *
 * Returns: %TRUE when placed
 */
gboolean
lf_steeds_place_beside(
	LfSteeds  *self,
	guint      id,
	GError   **error
);

/**
 * lf_steeds_get_cargo:
 * @self: an #LfSteeds
 * @id: an owned wagon
 *
 * Returns: (transfer none) (nullable): what the wagon carries (the
 *   active wagon's is the transport's wagon)
 */
LfItemCollection *
lf_steeds_get_cargo(
	LfSteeds *self,
	guint     id
);

/**
 * lf_steeds_enter_caravan:
 * @self: an #LfSteeds
 * @error: return location for a #GError
 *
 * Steps into the active wagon when it is a caravan
 * (lf_wagon_size_has_caravan()) within %LF_STEED_REACH outside: a small
 * interior laid out from Daggerfall's own ship's-hold models
 * (lf_world_enter_custom_interior(), key "caravan:ID"); its door leads
 * back out beside the wagon, and the wagon's cargo is in reach inside.
 *
 * Returns: %TRUE when inside; %LF_ERROR_NOT_ALLOWED out of reach, not a
 *   caravan or steeds off; the world's error otherwise
 */
gboolean
lf_steeds_enter_caravan(
	LfSteeds  *self,
	GError   **error
);

/**
 * lf_steeds_in_caravan:
 * @self: an #LfSteeds
 *
 * Returns: %TRUE inside a caravan
 */
gboolean
lf_steeds_in_caravan(LfSteeds *self);

/**
 * lf_steeds_build_caravan_block:
 * @blocks: the blocks archive
 * @error: return location for a #GError
 *
 * The caravan's inside as an RMB block of one building: the interior
 * models and markers of Daggerfall's small ship's hold (SHIPAA00.RMB),
 * else of the smallest interior of the archive, without its people.
 *
 * Returns: (transfer full) (nullable): the block (building 0)
 */
LfRmbBlock *
lf_steeds_build_caravan_block(
	LfBlocksFile  *blocks,
	GError       **error
);

/**
 * lf_steeds_find_yard:
 * @self: an #LfSteeds
 * @out_kind: (out) (optional): the yard
 *
 * Returns: %TRUE when the player stands within %LF_STEED_YARD_REACH of
 *   a yard's post outside
 */
gboolean
lf_steeds_find_yard(
	LfSteeds        *self,
	LfSteedYardKind *out_kind
);

/**
 * lf_steeds_get_offers:
 * @self: an #LfSteeds
 * @kind: the yard
 *
 * What the yard offers now: a stable sells three horses (coats chosen
 * by the town and the week), feeds and rests, stables and gives back
 * horses, buys horses; a wagon yard sells the three wagons, mends and
 * buys wagons.  An offer the player cannot take (gold, room, reach) is
 * listed unavailable.
 *
 * Returns: (transfer container) (element-type LfSteedOffer): the offers
 */
GPtrArray *
lf_steeds_get_offers(
	LfSteeds        *self,
	LfSteedYardKind  kind
);

/**
 * lf_steeds_take_offer:
 * @self: an #LfSteeds
 * @offer: an offer of lf_steeds_get_offers()
 * @error: return location for a #GError
 *
 * Pays (or is paid) and does it: a bought steed stands beside the
 * player, a stabled horse is fed and kept at this town, a fetched one
 * follows again, a repaired wagon is whole.
 *
 * Returns: %TRUE when done; %LF_ERROR_NOT_ALLOWED (not enough gold, no
 *   room, the steed is not here) with nothing changed
 */
gboolean
lf_steeds_take_offer(
	LfSteeds      *self,
	LfSteedOffer  *offer,
	GError       **error
);

/**
 * lf_steeds_reset:
 * @self: an #LfSteeds
 *
 * The new-game state: nothing owned.
 */
void
lf_steeds_reset(LfSteeds *self);

/**
 * lf_steeds_save_state:
 * @self: an #LfSteeds
 *
 * Returns: (transfer full): `a{sv}`: "next-id" (`u`), "active-horse",
 *   "active-wagon" (`u`), "steeds" (`aa{sv}`, one dictionary per steed
 *   as documented in docs/steeds/steeds.org), "cargo" (`a{uv}`: the
 *   loads of the wagons not active, lf_item_collection_save_state())
 */
GVariant *
lf_steeds_save_state(LfSteeds *self);

/**
 * lf_steeds_restore_state:
 * @self: an #LfSteeds
 * @state: a state from lf_steeds_save_state()
 * @error: return location for a #GError
 *
 * Validates everything first; on error nothing changes.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA
 */
gboolean
lf_steeds_restore_state(
	LfSteeds  *self,
	GVariant  *state,
	GError   **error
);

/**
 * lf_steeds_draw:
 * @self: an #LfSteeds
 * @assets: the session's assets
 * @eye: (array fixed-size=3): the camera
 * @delta: seconds since the last frame (the horses' walk)
 *
 * Presentation (the windowed game, between its 3D begin and end): the
 * steeds outside that are not ridden, horses as Daggerfall's horse
 * billboard in their coat, wagons as placeholder boxes.  Needs a
 * graphics context.
 */
void
lf_steeds_draw(
	LfSteeds     *self,
	LfAssets     *assets,
	const gfloat *eye,
	gdouble       delta
);

/**
 * lf_steeds_release_gpu:
 * @self: an #LfSteeds
 *
 * Drops the uploaded coats while the graphics context exists.
 */
void
lf_steeds_release_gpu(LfSteeds *self);

/**
 * lf_steeds_fight_round:
 * @self: an #LfSteeds
 * @id: an owned steed
 * @random: the dice
 *
 * The gaps unit (G2): one round of a following horse's fight, as
 * `steeds.combat` runs every %LF_STEED_COMBAT_SECONDS outside: the horse
 * kicks the nearest hostile foe within %LF_STEED_KICK_REACH (2 .. 8 and
 * a point per 25 bond) and every such foe strikes back, one blow in two
 * landing for its classic damage roll.  Beaten to no health the horse
 * stops (parked; it will not follow or answer a call until it mended
 * back to %LF_STEED_LAME_HEALTH, %LF_STEED_HEAL_PER_HOUR an hour); a
 * hurt horse rides slower (lf_steed_get_speed_factor()).  Does nothing
 * for a wagon, a horse that does not follow or no such steed.
 *
 * Returns: the health the horse lost
 */
gdouble
lf_steeds_fight_round(
	LfSteeds *self,
	guint     id,
	LfRandom *random
);

/**
 * lf_steeds_get_kicks:
 * @self: an #LfSteeds
 *
 * Returns: the kicks the horses dealt
 */
guint
lf_steeds_get_kicks(LfSteeds *self);

G_END_DECLS

#endif /* LF_STEEDS_H */
