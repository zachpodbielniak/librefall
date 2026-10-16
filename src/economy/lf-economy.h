/*
 * lf-economy.h - the game's commerce: shops, the bank, taverns, training
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.5 (m6-economy), porting Daggerfall
 * Unity's DaggerfallTavernWindow (rooms, drinks, the rented room's
 * expiry), the guild training service (DaggerfallGuildServicePopupWindow
 * TrainingService and FormulaHelper.CalculateTrainingCost) and the
 * session-wide shop records (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  See docs/economy/00_index.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ECONOMY_H
#define LF_ECONOMY_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "economy/lf-shop.h"
#include "economy/lf-bank.h"

G_BEGIN_DECLS

/**
 * LF_ECONOMY_STATE_VERSION:
 *
 * Version of lf_economy_save_state()'s layout.
 */
#define LF_ECONOMY_STATE_VERSION (1u)

#define LF_TYPE_ECONOMY (lf_economy_get_type())

G_DECLARE_FINAL_TYPE(LfEconomy, lf_economy, LF, ECONOMY, GObject)

/**
 * LfEconomy:
 *
 * Everything that costs gold: the shops of the town (by building key,
 * with their stock and repairs), the bank accounts, the rooms rented in
 * taverns, drinks and skill training.  The session owns one
 * (lf_session_get_economy()), steps it every tick (repairs, rooms and
 * loans follow the clock) and saves it (section "economy").
 */

/**
 * lf_economy_new:
 * @session: (nullable): the session (weak)
 *
 * Returns: (transfer full): the economy, no accounts, shops or rooms
 */
LfEconomy *
lf_economy_new(LfSession *session);

/**
 * lf_economy_get_bank:
 * @self: an #LfEconomy
 *
 * Returns: (transfer none): the player's accounts
 */
LfBank *
lf_economy_get_bank(LfEconomy *self);

/**
 * lf_economy_get_shop:
 * @self: an #LfEconomy
 * @key: a packed building key of the current town
 *
 * The shop of a building, created on first use from the building
 * directory.
 *
 * Returns: (transfer none) (nullable): the shop, %NULL when the
 *   building does not trade
 */
LfShop *
lf_economy_get_shop(
	LfEconomy *self,
	gint       key
);

/**
 * lf_economy_rent_room:
 * @self: an #LfEconomy
 * @key: the tavern's packed building key
 * @days: nights to stay
 * @error: return location for a #GError
 *
 * Pays and rents a room: resting in the tavern is legal until it
 * expires.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED (gold)
 */
gboolean
lf_economy_rent_room(
	LfEconomy  *self,
	gint        key,
	gint        days,
	GError    **error
);

/**
 * lf_economy_has_room:
 * @self: an #LfEconomy
 * @key: a tavern's packed building key
 *
 * Returns: %TRUE while the player rents a room there
 */
gboolean
lf_economy_has_room(
	LfEconomy *self,
	gint       key
);

/**
 * lf_economy_buy_drink:
 * @self: an #LfEconomy
 * @key: the tavern's packed building key
 * @error: return location for a #GError
 *
 * Returns: %TRUE when paid (a drink heals a little fatigue)
 */
gboolean
lf_economy_buy_drink(
	LfEconomy  *self,
	gint        key,
	GError    **error
);

/**
 * lf_economy_get_training_price:
 * @self: an #LfEconomy
 * @skill: the skill
 *
 * Returns: the gold one training session of @skill costs the player
 */
gint
lf_economy_get_training_price(
	LfEconomy *self,
	LfSkill    skill
);

/**
 * lf_economy_train:
 * @self: an #LfEconomy
 * @skill: the skill
 * @trainer_faction: the guild that trains (its skill caps), 0 none
 * @error: return location for a #GError
 *
 * Pays, passes the training's hours and raises the skill's tally.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED (gold, the skill
 *   above what the trainer teaches, trained too recently)
 */
gboolean
lf_economy_train(
	LfEconomy  *self,
	LfSkill     skill,
	gint        trainer_faction,
	GError    **error
);

/**
 * lf_economy_update:
 * @self: an #LfEconomy
 * @session: the session
 *
 * Expires rooms, finishes repairs, checks loans (once per game hour).
 */
void
lf_economy_update(
	LfEconomy *self,
	LfSession *session
);

/**
 * lf_economy_reset:
 * @self: an #LfEconomy
 *
 * No accounts, shops, rooms or repairs (a new game).
 */
void
lf_economy_reset(LfEconomy *self);

/**
 * lf_economy_save_state:
 * @self: an #LfEconomy
 *
 * `a{sv}` with "version" (u, %LF_ECONOMY_STATE_VERSION), the bank
 * accounts, rooms and repairs (layout in docs/economy/00_index.org).
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_economy_save_state(LfEconomy *self);

/**
 * lf_economy_restore_state:
 * @self: an #LfEconomy
 * @state: a state from lf_economy_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on error the economy is reset
 */
gboolean
lf_economy_restore_state(
	LfEconomy  *self,
	GVariant   *state,
	GError    **error
);

G_END_DECLS

#endif /* LF_ECONOMY_H */
