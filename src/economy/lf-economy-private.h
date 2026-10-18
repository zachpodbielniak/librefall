/*
 * lf-economy-private.h - helpers shared by the economy and its windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected (U6.5, m6-economy).  The economy's
 * files (trade, shop, bank, economy) and its windows (merchant, trade,
 * bank, tavern) share: the numbers of data/tables/shops.yaml and
 * training.yaml, the calendar (classic minutes, day of the year,
 * Daggerfall's holidays), the player's purse with letters of credit,
 * the shop stocking of DaggerfallLoot, the interior furniture of
 * DaggerfallInterior and TEXT.RSC records with their macros.  The
 * functions are exported (not G_GNUC_INTERNAL) so the hermetic tests can
 * reach them.
 *
 * Ported in part from Daggerfall Unity (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): FormulaHelper (GetHolidayId,
 * CalculateCost, ApplyRegionalPriceAdjustment, CalculateTradePrice,
 * CalculateShopliftingChance), DaggerfallLoot (StockShopShelf,
 * StockHouseContainer, CreateStockedDate), DaggerfallInterior
 * (AddFurnitureAction), PlayerEntity (GetGoldAmount, DeductGoldAmount).
 * See docs/economy/00_index.org.
 */

#ifndef LF_ECONOMY_PRIVATE_H
#define LF_ECONOMY_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the tables (data/tables/shops.yaml, training.yaml) */
#define LF_ECONOMY_SHOPS_TABLE    "shops"
#define LF_ECONOMY_TRAINING_TABLE "training"

/* the economy's own random stream (xored into the session seed) */
#define LF_ECONOMY_RANDOM_STREAM  (G_GUINT64_CONSTANT(0x45636f6e6f6d7921))

/* classic calendar */
#define LF_ECONOMY_MINUTES_PER_DAY   (1440u)
#define LF_ECONOMY_MINUTES_PER_MONTH (43200u)
#define LF_ECONOMY_MINUTES_PER_YEAR  (518400u)

/* TEXT.RSC records the economy shows (DFU ids) */
#define LF_ECONOMY_TEXT_SHOP_QUALITY_BEST  (266)   /* quality 18 .. 20 */
#define LF_ECONOMY_TEXT_SHOP_QUALITY_WORST (270)   /* quality 1 .. 3 */
#define LF_ECONOMY_TEXT_NOT_ENOUGH_GOLD    (454)
#define LF_ECONOMY_TEXT_TRADE_OFFER        (260)   /* DaggerfallTradeWindow.TradeMessageBaseId */
#define LF_ECONOMY_TEXT_PRIVATE_PROPERTY   (37)

/* --- tables --- */

/* an integer of a table, @fallback when it is missing */
gint
lf_economy_table_int(
	const gchar *table,
	const gchar *path,
	gint         fallback
);

/* the integers of a list node (empty when missing); free with g_array_unref */
GArray *
lf_economy_table_ints(
	const gchar *table,
	const gchar *path
);

/* the strings of a list node (empty when missing) */
GStrv
lf_economy_table_strings(
	const gchar *table,
	const gchar *path
);

/* whether the list node @path holds @value */
gboolean
lf_economy_table_contains(
	const gchar *table,
	const gchar *path,
	gint         value
);

/* --- calendar --- */

/* the session clock in classic minutes (0 without a clock) */
guint32
lf_economy_now(LfSession *session);

/* the day of the year (1 .. 360) of classic @minutes */
gint
lf_economy_day_of_year(guint32 minutes);

/* the hour of the day (0 .. 23) of classic @minutes */
gint
lf_economy_hour(guint32 minutes);

/* DFU CreateStockedDate: year * 1000 + day of the year */
gint
lf_economy_stocked_date(guint32 minutes);

/* FormulaHelper.GetHolidayId: the holiday (1 .. 53) on @minutes in
 * @region (0-based; -1 counts only the holidays of every region), 0 none */
gint
lf_economy_holiday(
	guint32 minutes,
	gint    region
);

/* a holiday id by its key in shops.yaml ("merchants-festival") */
gint
lf_economy_holiday_id(const gchar *name);

/* the region of the player's location, -1 in the wilderness */
gint
lf_economy_player_region(LfSession *session);

/* the packed key of the building the player is in, LF_BUILDING_KEY_NONE outside */
gint
lf_economy_current_building_key(LfSession *session);

/* the npc's building key, else the current building's */
gint
lf_economy_npc_building_key(
	LfSession *session,
	LfNpc     *npc
);

/* --- the player --- */

/* the player entity, or NULL */
LfEntity *
lf_economy_player(LfSession *session);

/* a letter of credit worth @amount (MiscItems.Letter_of_credit) */
LfItem *
lf_economy_new_letter_of_credit(
	LfItemTemplateTable *templates,
	gint                 amount
);

/* whether @item is a letter of credit */
gboolean
lf_economy_is_letter_of_credit(LfItem *item);

/* PlayerEntity.GetGoldAmount: gold pieces plus letters of credit */
gint
lf_economy_gold_amount(LfSession *session);

/* PlayerEntity.DeductGoldAmount: gold pieces first if enough, else
 * letters of credit, then gold pieces; returns what stayed unpaid */
gint
lf_economy_deduct_gold(
	LfSession *session,
	gint       amount
);

/* pays @amount to the player: gold pieces while they can be carried,
 * otherwise a letter of credit (DFU's sell rule); TRUE for a letter */
gboolean
lf_economy_pay_player(
	LfSession *session,
	gint       amount
);

/* the player can carry @kilograms more */
gboolean
lf_economy_can_carry(
	LfSession *session,
	gdouble    kilograms
);

/* emits LF_HOOK_INVENTORY_CHANGED for the player */
void
lf_economy_inventory_changed(
	LfSession   *session,
	const gchar *reason,
	LfItem      *item
);

/* --- prices --- */

/* the regional price adjustment (per mille) of the player's region,
 * 1000 without an economy or a region */
gint
lf_economy_price_adjustment(LfSession *session);

/* FormulaHelper.CalculateCost (with the regional adjustment) */
gint
lf_economy_calculate_cost(
	LfSession *session,
	gint       base_value,
	gint       quality
);

/* FormulaHelper.CalculateTradePrice */
gint
lf_economy_trade_price(
	LfSession *session,
	gint       cost,
	gint       quality,
	gboolean   selling
);

/* FormulaHelper.CalculateItemRepairTime: seconds of game time */
gint
lf_economy_repair_seconds(
	gint condition,
	gint max_condition
);

/* FormulaHelper.CalculateShopliftingChance */
gint
lf_economy_shoplifting_chance(
	LfSession *session,
	gint       quality,
	gint       weight_and_items
);

/* the guild of @faction (NULL for 0 or a faction without a guild) */
LfGuild *
lf_economy_guild(
	LfSession *session,
	gint       faction
);

/* --- building types --- */

/* RMBLayout.IsShop */
gboolean
lf_economy_is_shop_type(gint building_type);

/* the types an LfShop exists for (shops and guild halls) */
gboolean
lf_economy_is_trading_type(gint building_type);

/* PlayerActivate.IsBuildingOpen at @hour */
gboolean
lf_economy_type_is_open(
	gint building_type,
	gint hour
);

/* DaggerfallTradeWindow.storeBuysItemType: the shop takes @group */
gboolean
lf_economy_shop_buys(
	gint        building_type,
	LfItemGroup group
);

/* --- stocking --- */

/* DaggerfallLoot.StockShopShelf into @stock (cleared first) */
void
lf_economy_stock_shop(
	LfSession        *session,
	LfRandom         *random,
	LfItemCollection *stock,
	gint              building_type,
	gint              quality
);

/* DaggerfallLoot.StockHouseContainer into @items (cleared first);
 * @model_record is the furniture model id % 100 */
void
lf_economy_stock_house_container(
	LfSession        *session,
	LfRandom         *random,
	LfItemCollection *items,
	gint              building_type,
	gint              model_record
);

/* --- furniture (DaggerfallInterior.AddFurnitureAction) --- */

/*
 * LfEconomyFurniture:
 * A piece of interior furniture that holds goods: its load id (DFU's
 * building key << 30 | position bits), the container kind (shop shelves
 * or a house container), the model id and the model's axis-aligned
 * bounds in engine space.
 */
typedef struct {
	guint64          load_id;
	LfContainerKind  kind;
	guint32          model_id;
	gfloat           lo[3];
	gfloat           hi[3];
	gboolean         bookshelf;   /* M8 (U8.8): a library, guild or temple shelf */
} LfEconomyFurniture;

/* the container kind of furniture model @model_id in a building of
 * @building_type (@owned: the player's house), -1 for none */
gint
lf_economy_furniture_kind(
	guint32  model_id,
	gint     building_type,
	gboolean owned
);

/* M8 (U8.8): whether model @model_id is a bookshelf in a building of
 * @building_type (DaggerfallInterior's shelves of a library, guild hall
 * or temple) */
gboolean
lf_economy_furniture_is_bookshelf(
	guint32  model_id,
	gint     building_type
);

/* DFU's furniture load id */
guint64
lf_economy_furniture_load_id(
	gint  building_key,
	gint  x_pos,
	gint  y_pos,
	gint  z_pos
);

/*
 * lf_economy_collect_furniture:
 * The furniture of interior @record of @block (LfEconomyFurniture);
 * the bounds come from the models' meshes (@assets; without assets the
 * bounds are a 1 m box around the model's origin).
 */
GArray *
lf_economy_collect_furniture(
	LfRmbBlock *block,
	guint       record,
	gint        building_key,
	gint        building_type,
	gboolean    owned,
	LfAssets   *assets
);

/*
 * lf_economy_set_furniture:
 * Replaces the furniture of the active interior (tests and the
 * interior-enter handler): @building_key and @building_type name the
 * building, @furniture (nullable) the pieces (copied).
 */
void
lf_economy_set_furniture(
	LfEconomy *self,
	gint       building_key,
	gint       building_type,
	GArray    *furniture
);

/* the furniture of the active interior (may be empty, never NULL) */
GArray *
lf_economy_get_furniture(LfEconomy *self);

/*
 * lf_economy_use_furniture:
 * What activating the piece at engine point @point does (DFU
 * PlayerActivate.ActivateLootContainer): an open shop's shelves ask
 * for the trade window (LfEconomy::trade-requested), a closed shop's
 * shelves and house containers open as containers (stocked once a day;
 * the player's own house keeps what is put in).  TRUE when a piece was
 * hit (the activation is consumed).
 */
gboolean
lf_economy_use_furniture(
	LfEconomy    *self,
	LfSession    *session,
	const gfloat *point
);

/* the container of a piece of furniture (created on first use), or NULL */
LfContainer *
lf_economy_get_furniture_container(
	LfEconomy *self,
	guint64    load_id
);

/* --- text --- */

/*
 * lf_economy_text_lines:
 * The lines of TEXT.RSC record @id from the session's data (one random
 * variant of a record with subrecords, drawn from the economy's
 * stream), macros expanded through the session's LfMacros with
 * @context (nullable).  NULL when the record or the file is missing.
 */
GStrv
lf_economy_text_lines(
	LfSession      *session,
	gint            id,
	LfMacroContext *context
);

/* the lines joined with spaces (NULL as for lf_economy_text_lines) */
gchar *
lf_economy_text(
	LfSession      *session,
	gint            id,
	LfMacroContext *context
);

/* adds @key -> @value (transfer full, as the save_state functions return it) to an a{sv} builder */
void
lf_economy_builder_add_owned(
	GVariantBuilder *builder,
	const gchar     *key,
	GVariant        *value
);

/* --- the shop's and bank's private parts --- */

/* LfShop's state for the economy's save ("stock", "stocked", "repairs") */
GVariant *
lf_shop_save_state(LfShop *self);

gboolean
lf_shop_restore_state(
	LfShop    *self,
	LfSession *session,
	GVariant  *state,
	GError   **error
);

/* the guild whose discounts the shop gives (a guild hall's owner), 0 none */
gint
lf_shop_get_guild_faction(LfShop *self);

/* the random stream the shop stocks and steals with */
void
lf_shop_set_random(
	LfShop   *self,
	LfRandom *random
);

/* LfBank's state for the economy's save */
GVariant *
lf_bank_save_state(LfBank *self);

gboolean
lf_bank_restore_state(
	LfBank    *self,
	GVariant  *state,
	GError   **error
);

/* empties every account (a new game) */
void
lf_bank_reset(LfBank *self);

/* M13 (U13.5): adds @amount (negative to draw) to the region's account;
 * FALSE and nothing changes when the region is out of range or the
 * account would fall below 0 (the estate's rents, wages and returns) */
gboolean
lf_bank_add_balance(
	LfBank *self,
	gint    region,
	gint    amount
);

/* the economy's random stream */
LfRandom *
lf_economy_get_random(LfEconomy *self);

/* the session's TEXT.RSC (loaded once), or NULL without one */
LfTextRsc *
lf_economy_get_text_rsc(LfEconomy *self);

G_END_DECLS

#endif /* LF_ECONOMY_PRIVATE_H */
