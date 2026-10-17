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
 * (lf_session_get_economy()), steps it every tick (regional prices,
 * rooms and loans follow the clock, once per game day) and saves it
 * (section "economy").
 *
 * It follows the session's hooks: entering an interior collects the
 * building's shelves and private containers (Daggerfall Unity's
 * furniture models) and tells a shop's quality (`ui.shop-quality`);
 * activating a shelf of an open shop asks for the trade window
 * (#LfEconomy::trade-requested), a closed shop's shelves and a house's
 * containers open as containers (lf_session_open_container(), kinds
 * %LF_CONTAINER_KIND_SHOP_SHELVES and %LF_CONTAINER_KIND_HOUSE_CONTAINER;
 * the crime system decides what taking from them means).  Commerce rolls
 * draw from a random stream of its own, seeded from the session's seed.
 */

/**
 * LfEconomy::trade-requested:
 * @economy: the #LfEconomy
 * @mode: the trade window's mode (%LF_TRADE_MODE_BUY for shelves)
 * @building_key: the shop
 *
 * The player activated the shelves of an open shop; the windows open the
 * trade window (lf_ui_trade_window_open()).
 */

/**
 * LfEconomy::shop-quality:
 * @economy: the #LfEconomy
 * @building_key: the shop entered
 * @quality: its quality (1 .. 20)
 *
 * The player entered a shop with `ui.shop-quality` set to "popup"; the
 * windows show lf_economy_get_shop_quality_text() in a message box.
 * With "hud" the economy posts the lines to the HUD itself.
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
 * lf_economy_add_building:
 * @self: an #LfEconomy
 * @building: a building of the current town (copied)
 *
 * Makes a building the building directory does not know (a script's or
 * a mod's, or a test's) known to the economy: shops, taverns and houses
 * for sale of the current town.  The directory's records win for a key
 * both know.
 *
 * Returns: (transfer none): the economy's record
 */
const LfBuildingInfo *
lf_economy_add_building(
	LfEconomy            *self,
	const LfBuildingInfo *building
);

/**
 * lf_economy_add_shop:
 * @self: an #LfEconomy
 * @building: a trading building of the current town (copied)
 *
 * lf_economy_add_building() and a fresh shop for it (an older shop of
 * the key, its stock and repairs, is replaced).
 *
 * Returns: (transfer none) (nullable): the shop, %NULL when the building
 *   type does not trade
 */
LfShop *
lf_economy_add_shop(
	LfEconomy            *self,
	const LfBuildingInfo *building
);

/**
 * lf_economy_lookup_building:
 * @self: an #LfEconomy
 * @key: a packed building key of the current town
 *
 * Returns: (transfer none) (nullable): the building directory's record,
 *   else the economy's own (lf_economy_add_building())
 */
const LfBuildingInfo *
lf_economy_lookup_building(
	LfEconomy *self,
	gint       key
);

/**
 * lf_economy_get_buildings:
 * @self: an #LfEconomy
 *
 * Returns: (transfer container) (element-type LfBuildingInfo): the
 *   buildings of the current town added with lf_economy_add_building()
 */
GPtrArray *
lf_economy_get_buildings(LfEconomy *self);

/**
 * lf_economy_get_price_adjustment:
 * @self: an #LfEconomy
 * @region: a region index
 *
 * Daggerfall Unity's regional price adjustment: per mille, 750 .. 1250
 * at a new game, drifting daily against the merchants' power (250 ..
 * 4000).  Every shop cost is multiplied by it.
 *
 * Returns: the adjustment, 1000 for an unknown region
 */
gint
lf_economy_get_price_adjustment(
	LfEconomy *self,
	gint       region
);

/**
 * lf_economy_set_price_adjustment:
 * @self: an #LfEconomy
 * @region: a region index (0 .. %LF_REGION_COUNT - 1)
 * @per_mille: the adjustment
 */
void
lf_economy_set_price_adjustment(
	LfEconomy *self,
	gint       region,
	gint       per_mille
);

/**
 * lf_economy_get_shop_quality_text:
 * @self: an #LfEconomy
 * @quality: a shop quality (1 .. 20)
 *
 * The lines of the TEXT.RSC record Daggerfall describes a shop of this
 * quality with (records 266 .. 270), from the user's data.
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   lines, %NULL without TEXT.RSC
 */
GStrv
lf_economy_get_shop_quality_text(
	LfEconomy *self,
	gint       quality
);

/**
 * lf_economy_get_room_price:
 * @self: an #LfEconomy
 * @key: a tavern's packed building key
 * @days: nights to stay
 *
 * CalculateRoomCost (7 gold a night, Heart's Day free) bargained at the
 * tavern's quality; free for a knightly order's member whose rank or
 * region earns it (KnightlyOrder.FreeTavernRooms).
 *
 * Returns: the price, 0 for an unknown tavern
 */
gint
lf_economy_get_room_price(
	LfEconomy *self,
	gint       key,
	gint       days
);

/**
 * lf_economy_get_room_expiry:
 * @self: an #LfEconomy
 * @key: a tavern's packed building key
 *
 * Returns: the classic game minute the room there expires, 0 without
 *   one
 */
guint32
lf_economy_get_room_expiry(
	LfEconomy *self,
	gint       key
);

/**
 * lf_economy_buy_food:
 * @self: an #LfEconomy
 * @key: the tavern's packed building key
 * @item: the dish: 0 ale, 1 beer, 2 mead, 3 wine, 4 bread, 5 broth,
 *   6 cheese, 7 fowl, 8 gruel, 9 pie, 10 stew
 * @error: return location for a #GError
 *
 * Daggerfall Unity's tavern food and drink: 1 .. 3 gold (New Life is
 * free, Harvest's End half price), heals twice the price, once in four
 * hours.
 *
 * Returns: %TRUE when served; %LF_ERROR_NOT_ALLOWED (gold, not hungry)
 */
gboolean
lf_economy_buy_food(
	LfEconomy  *self,
	gint        key,
	guint       item,
	GError    **error
);

/**
 * lf_economy_get_training_skills:
 * @self: an #LfEconomy
 * @trainer_faction: the trainer's guild or temple, 0 none
 *
 * Returns: (transfer full) (element-type gint): the #LfSkill values the
 *   trainer teaches (every skill for an unknown trainer)
 */
GArray *
lf_economy_get_training_skills(
	LfEconomy *self,
	gint       trainer_faction
);

/**
 * lf_economy_get_trainer_price:
 * @self: an #LfEconomy
 * @trainer_faction: the trainer's guild or temple, 0 none
 *
 * Guild.GetTrainingPrice: 100 gold per level for members, 400 for
 * others.
 *
 * Returns: the price of one session with this trainer
 */
gint
lf_economy_get_trainer_price(
	LfEconomy *self,
	gint       trainer_faction
);

/**
 * lf_economy_update:
 * @self: an #LfEconomy
 * @session: the session
 *
 * Once per game day (Daggerfall Unity's PlayerEntity bookkeeping):
 * regional prices drift, expired rooms are given up, overdue loans are
 * checked (lf_bank_check_loans()).  Repairs finish by the clock and are
 * collected at the shop (lf_shop_collect_repairs()).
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
 * `a{sv}` with "version" (u, %LF_ECONOMY_STATE_VERSION), "bank", "shops"
 * (stock and repairs), "buildings", "rooms", "containers", "prices",
 * "training", "meal", "day" and "random" (layout in
 * docs/economy/00_index.org).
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

/**
 * LF_ECONOMY_BOOKSHELF_CAPACITY:
 *
 * The most books a bookshelf holds (DaggerfallBookshelf's ten draws).
 */
#define LF_ECONOMY_BOOKSHELF_CAPACITY (10)

/**
 * lf_economy_bookshelf_allowed:
 * @self: an #LfEconomy
 * @session: the session
 * @error: return location for a #GError
 *
 * M8 (U8.8): whether the player may read the bookshelves of the active
 * interior: a library's always, a guild hall's or temple's when the
 * guild's rank opens its library (lf_guild_can_access_library()); else
 * %LF_ERROR_NOT_ALLOWED with the refusal.
 *
 * Returns: %TRUE when allowed
 */
gboolean
lf_economy_bookshelf_allowed(
	LfEconomy  *self,
	LfSession  *session,
	GError    **error
);

/**
 * lf_economy_get_bookshelf_books:
 * @self: an #LfEconomy
 * @session: the session (its book catalog)
 * @load_id: the shelf's load id (#LfEconomy::bookshelf-opened)
 *
 * The books of a shelf, drawn once per shelf and kept (up to
 * %LF_ECONOMY_BOOKSHELF_CAPACITY; draws without a title are dropped, so
 * a shelf may hold fewer, none without book files).
 *
 * Returns: (transfer full) (element-type gint): the book ids
 */
GArray *
lf_economy_get_bookshelf_books(
	LfEconomy *self,
	LfSession *session,
	guint64    load_id
);

G_END_DECLS

#endif /* LF_ECONOMY_H */
