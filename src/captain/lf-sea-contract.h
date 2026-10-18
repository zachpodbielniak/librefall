/*
 * lf-sea-contract.h - the harbourmasters' contracts: carry a consignment,
 * escort a merchantman, hunt pirates, survey a coast
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org, "Contracts").  Re-derived from
 * the described behaviour of Captain's Sea (a Daggerfall Unity mod;
 * none of its code, numbers or text): a harbourmaster's board offers a
 * few contracts that change every three days; a contract has a kind,
 * a deadline, a reward and objectives; once its objectives are met it is
 * paid at its return point (the destination of a delivery or an escort,
 * the harbour it was taken at for a hunt or a survey).  This header is
 * the value type and the board's generator, a pure function of the
 * seed, the harbours and the day; #LfCaptain keeps the player's.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SEA_CONTRACT_H
#define LF_SEA_CONTRACT_H

#include <glib-object.h>
#include "lf-types.h"
#include "sea/lf-ship.h"
#include "sea/lf-harbour.h"
#include "captain/lf-sea-trade.h"

G_BEGIN_DECLS

/**
 * LF_SEA_CONTRACT_BOARD_SIZE:
 *
 * The contracts a harbourmaster's board offers at a time.
 */
#define LF_SEA_CONTRACT_BOARD_SIZE (4)

/**
 * LF_SEA_CONTRACT_BOARD_DAYS:
 *
 * Days a board stays the same before new contracts are posted.
 */
#define LF_SEA_CONTRACT_BOARD_DAYS (3)

/**
 * LF_SEA_CONTRACT_MAX_POINTS:
 *
 * The most points a survey asks for.
 */
#define LF_SEA_CONTRACT_MAX_POINTS (4)

/**
 * LF_SEA_CONTRACT_DAY:
 *
 * Game seconds in a day.
 */
#define LF_SEA_CONTRACT_DAY (86400)

/**
 * LfSeaContractKind:
 * @LF_SEA_CONTRACT_DELIVER: carry a consignment to a harbour by a deadline
 * @LF_SEA_CONTRACT_ESCORT: see a merchantman safe to a harbour
 * @LF_SEA_CONTRACT_HUNT: sink pirates (counted by #LfSeaObjectiveSource)
 * @LF_SEA_CONTRACT_SURVEY: sail to points off the coast and sound them
 *
 * What a contract asks.  Nicks "deliver", "escort", "hunt", "survey".
 */
typedef enum {
	LF_SEA_CONTRACT_DELIVER,
	LF_SEA_CONTRACT_ESCORT,
	LF_SEA_CONTRACT_HUNT,
	LF_SEA_CONTRACT_SURVEY
} LfSeaContractKind;

GType lf_sea_contract_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_CONTRACT_KIND (lf_sea_contract_kind_get_type())

/**
 * LF_SEA_CONTRACT_KIND_COUNT:
 *
 * The number of #LfSeaContractKind values.
 */
#define LF_SEA_CONTRACT_KIND_COUNT (4)

/**
 * LfSeaContractState:
 * @LF_SEA_CONTRACT_OFFERED: on a board
 * @LF_SEA_CONTRACT_ACTIVE: taken, under way
 * @LF_SEA_CONTRACT_DONE: met and paid
 * @LF_SEA_CONTRACT_FAILED: the deadline passed, the ship was lost or the
 *   player gave it up
 *
 * Where a contract stands.  Nicks "offered", "active", "done", "failed".
 */
typedef enum {
	LF_SEA_CONTRACT_OFFERED,
	LF_SEA_CONTRACT_ACTIVE,
	LF_SEA_CONTRACT_DONE,
	LF_SEA_CONTRACT_FAILED
} LfSeaContractState;

GType lf_sea_contract_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_CONTRACT_STATE (lf_sea_contract_state_get_type())

#define LF_TYPE_SEA_CONTRACT (lf_sea_contract_get_type())

/**
 * LfSeaContract:
 * @id: unique and stable: "HARBOUR:PERIOD:SLOT" for a board's
 * @kind: what it asks
 * @state: where it stands
 * @title: its line on the board (our own words)
 * @origin: the harbour id it was posted at
 * @origin_name: that harbour's town
 * @origin_x: Daggerfall world X of the origin's quay head
 * @origin_z: Daggerfall world Z
 * @destination: (nullable): the harbour a delivery or an escort goes to
 * @destination_name: (nullable): its town
 * @destination_x: world X of the destination's quay head
 * @destination_z: world Z
 * @good: a delivery's consignment
 * @units: its units
 * @ship: the owned ship carrying the consignment (0 before it is taken)
 * @target: pirates a hunt asks for, points a survey has
 * @progress: pirates sunk, points sounded
 * @n_points: a survey's points
 * @points: (array fixed-size=8): their world X and Z, in pairs
 * @visited: a bit per point sounded
 * @escort_x: world X of the merchantman an escort guards
 * @escort_z: world Z
 * @deadline: the game second it must be met by
 * @reward: gold paid when met
 *
 * One contract.  Reference counted; copies are independent.
 */
typedef struct {
	gchar              *id;
	LfSeaContractKind   kind;
	LfSeaContractState  state;
	gchar              *title;
	gchar              *origin;
	gchar              *origin_name;
	gdouble             origin_x;
	gdouble             origin_z;
	gchar              *destination;
	gchar              *destination_name;
	gdouble             destination_x;
	gdouble             destination_z;
	LfSeaGood           good;
	guint               units;
	guint               ship;
	guint               target;
	guint               progress;
	guint               n_points;
	gdouble             points[LF_SEA_CONTRACT_MAX_POINTS * 2];
	guint               visited;
	gdouble             escort_x;
	gdouble             escort_z;
	guint64             deadline;
	gint                reward;

	/*< private >*/
	gint                ref_count;
} LfSeaContract;

GType
lf_sea_contract_get_type(void) G_GNUC_CONST;

/**
 * lf_sea_contract_new:
 * @id: its id
 * @kind: its kind
 *
 * Returns: (transfer full): an offered contract with no objectives yet
 */
LfSeaContract *
lf_sea_contract_new(
	const gchar       *id,
	LfSeaContractKind  kind
);

/**
 * lf_sea_contract_copy:
 * @self: a contract
 *
 * Returns: (transfer full): an independent copy
 */
LfSeaContract *
lf_sea_contract_copy(const LfSeaContract *self);

/**
 * lf_sea_contract_ref:
 * @self: a contract
 *
 * Returns: (transfer full): @self
 */
LfSeaContract *
lf_sea_contract_ref(LfSeaContract *self);

/**
 * lf_sea_contract_unref:
 * @self: (transfer full): a contract
 */
void
lf_sea_contract_unref(LfSeaContract *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSeaContract, lf_sea_contract_unref)

/**
 * lf_sea_contract_is_met:
 * @self: a contract
 *
 * Whether its objectives are met: a delivery's ship and an escort's
 * merchantman at the destination (see lf_sea_contract_set_arrived()),
 * the pirates sunk, the points sounded.
 *
 * Returns: %TRUE when only the turn-in is left
 */
gboolean
lf_sea_contract_is_met(const LfSeaContract *self);

/**
 * lf_sea_contract_set_arrived:
 * @self: a delivery or an escort
 *
 * The consignment or the merchantman reached the destination
 * (@progress becomes 1).
 */
void
lf_sea_contract_set_arrived(LfSeaContract *self);

/**
 * lf_sea_contract_get_return_point:
 * @self: a contract
 * @world_x: (out): world X of where it is paid
 * @world_z: (out): world Z
 *
 * The destination's quay head for a delivery or an escort, else the
 * origin's.
 */
void
lf_sea_contract_get_return_point(
	const LfSeaContract *self,
	gdouble             *world_x,
	gdouble             *world_z
);

/**
 * lf_sea_contract_get_mass:
 * @self: a contract
 *
 * Returns: kilograms a delivery's consignment weighs, 0 for the others
 */
gdouble
lf_sea_contract_get_mass(const LfSeaContract *self);

/**
 * lf_sea_contract_generate_board:
 * @seed: the world's seed
 * @origin: the harbour whose board it is
 * @destinations: (element-type LfHarbour) (nullable): other harbours a
 *   delivery or an escort may go to (without any, the board offers
 *   hunts and surveys only)
 * @now: the game second (the board's period is @now /
 *   (%LF_SEA_CONTRACT_DAY x %LF_SEA_CONTRACT_BOARD_DAYS))
 * @depth_func: (scope call) (closure user_data) (nullable): metres of water at a point,
 *   for a survey's points (they must lie in 3 m of water or more);
 *   %NULL offers no surveys
 * @user_data: data for @depth_func
 *
 * The board of @origin in the period of @now: %LF_SEA_CONTRACT_BOARD_SIZE
 * contracts, the same for the same arguments.  Deadlines count from the
 * period's start.
 *
 * Returns: (transfer full) (element-type LfSeaContract): the offered
 *   contracts, in slot order
 */
GPtrArray *
lf_sea_contract_generate_board(
	guint32          seed,
	const LfHarbour *origin,
	GPtrArray       *destinations,
	guint64          now,
	LfShipDepthFunc  depth_func,
	gpointer         user_data
);

/**
 * lf_sea_contract_save_state:
 * @self: a contract
 *
 * Returns: (transfer floating): an `a{sv}` of every field
 */
GVariant *
lf_sea_contract_save_state(const LfSeaContract *self);

/**
 * lf_sea_contract_new_from_state:
 * @state: a lf_sea_contract_save_state() value
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the contract, or %NULL with
 *   %LF_ERROR_INVALID_DATA (no id, an unknown kind, state or good)
 */
LfSeaContract *
lf_sea_contract_new_from_state(
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_SEA_CONTRACT_H */
