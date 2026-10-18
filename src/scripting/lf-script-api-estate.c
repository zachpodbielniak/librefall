/*
 * lf-script-api-estate.c - lf.estate.*, lf.business.* and lf.invest.*:
 *   real estate, businesses and investments
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Three area modules of the lf.* script API (M13 unit U13.5)
 * (docs/economy/estate.org, business.org, investments.org).  Every
 * function needs a session.  Lists come back as text: records one per
 * line, fields separated by tabs; id lists comma-separated.
 *
 *   lf.estate.listings() -> string         "key\ttype\tquality\tname\tsale|rent\tprice"
 *   lf.estate.buy(key) -> int              the property's id
 *   lf.estate.rent(key) -> int
 *   lf.estate.sell(id) -> bool             lf.estate.end_rent(id) -> bool
 *   lf.estate.home(id) / let(id) / evict(id) / repair(id) / pay_owed(id) -> bool
 *   lf.estate.properties() -> string       "1,2"
 *   lf.estate.property(id) -> string       "name\ttown\tstate\tcondition\tvalue\trent\ttenant\towed\tbusiness"
 *   lf.estate.sale_price(id) -> int
 *   lf.estate.here() -> int                the property the player stands in, 0 none
 *   lf.estate.index([region]) -> int       the market index this month
 *   lf.estate.conditions([region]) -> string   "war,plague", "" none
 *   lf.estate.set_conditions(region, names) -> bool   this month's override
 *   lf.estate.furnish(kind) -> int         a piece placed before the player
 *   lf.estate.furniture([property]) -> string  "id\tkind\tx,y,z\tyaw\titems"
 *   lf.estate.remove_furniture(id) -> bool
 *   lf.estate.move_furniture(id, x, y, z[, yaw]) -> bool   puts a piece somewhere
 *   lf.estate.carry() -> int               the move mode: picks up the aimed piece, then sets it down (the held id, 0 none)
 *   lf.estate.held() -> int                the piece being carried, 0 none
 *   lf.estate.storage([id]) -> bool        opens a chest
 *   lf.estate.week() -> int                the last week run
 *   lf.estate.drawn() -> int               pieces drawn in this interior
 *
 *   lf.business.open(property, kind[, name]) -> int
 *   lf.business.close(id) -> bool
 *   lf.business.list() -> string           "1,2"
 *   lf.business.info(id) -> string         "name\tkind\tprice\tstock\ttill\treputation\tstaff\tweeks\tprofit\tevents"
 *   lf.business.candidates(id) -> string   "name\trole\tskill\twage" per line
 *   lf.business.hire(id, index) -> int     lf.business.fire(id, staff) -> bool
 *   lf.business.staff(id) -> string        "id\tname\trole\tskill\twage" per line
 *   lf.business.price(id, percent) -> bool
 *   lf.business.restock_target(id, units) -> bool
 *   lf.business.restock(id, units[, source]) -> int
 *   lf.business.collect(id) -> int
 *   lf.business.sources() -> string        "wholesale,..."
 *   lf.business.simulate(id) -> string     this week: "customers,sales,revenue,profit,events"
 *
 *   lf.invest.offers() -> string           "index\tkind\tname\trate\trisk\tminimum\tunit price"
 *   lf.invest.invest(index, amount) -> int
 *   lf.invest.withdraw(id) -> int          the gold paid out
 *   lf.invest.holdings() -> string         "1,2"
 *   lf.invest.holding(id) -> string        "kind\tname\tprincipal\tvalue\tearned\tmatures"
 *   lf.invest.share_price([region]) -> int
 *   lf.invest.ledger([account]) -> string  "day\taccount\twhat\tamount", newest first, at most 50
 *   lf.invest.total(account) -> int
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "economy/lf-economy-private.h"

#include <string.h>

/* the session's estate after an arity check */
static LfEstate *
require_estate(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfEstate *estate;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	estate = lf_estate_get_for_session(session);
	if (estate == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no estate", name);
	if (out_session != NULL)
		*out_session = session;
	return estate;
}

/* an integer argument */
static gboolean
int_arg(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	gdouble value;

	if (!lf_script_require_number(name, args, index, &value, error))
		return FALSE;
	*out = (gint)value;
	return TRUE;
}

/* an optional region argument, else the player's region */
static gboolean
region_arg(
	const gchar   *name,
	LfSession     *session,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint          *out,
	GError       **error
){
	if (n_args > index && G_IS_VALUE(&args[index]))
		return int_arg(name, args, index, out, error);
	*out = lf_economy_player_region(session);
	if (*out < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: the player is in no region", name);
		return FALSE;
	}
	return TRUE;
}

/* "1,2,3" of the ids */
static gchar *
join_ids(
	GPtrArray *records,
	gsize      id_offset
){
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < records->len; i++)
		g_string_append_printf(out, "%s%u", i > 0 ? "," : "",
		                       *(const guint *)((const gchar *)g_ptr_array_index(records, i) + id_offset));
	return g_string_free(out, FALSE);
}

/* the month of the estate's clock */
static guint
month_now(LfEstate *estate)
{
	return lf_estate_now(estate) / LF_ESTATE_MINUTES_PER_DAY / LF_ESTATE_DAYS_PER_MONTH;
}

/* ===================================================================
 * lf.estate
 * =================================================================== */

/* lf.estate.listings() -> string */
static gboolean
host_estate_listings(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) listings = NULL;
	LfEstate *estate;
	GString *out;
	guint i;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.estate.listings", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	listings = lf_estate_get_listings(estate);
	out = g_string_new(NULL);
	for (i = 0; i < listings->len; i++) {
		LfPropertyListing *l;

		l = (LfPropertyListing *)g_ptr_array_index(listings, i);
		g_string_append_printf(out, "%s%d\t%s\t%d\t%s\t%s\t%d", i > 0 ? "\n" : "", l->building_key,
		                       lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, l->building_type), l->quality, l->name,
		                       l->for_rent ? "rent" : "sale", l->price);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

/* buy(key) / rent(key) */
static gboolean
acquire(
	const gchar   *name,
	gboolean       renting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;
	guint id;
	gint key;

	estate = require_estate(user_data, name, n_args, 1, 1, NULL, error);
	if (estate == NULL || !int_arg(name, args, 0, &key, error))
		return FALSE;
	id = renting ? lf_estate_rent(estate, key, error) : lf_estate_buy(estate, key, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

static gboolean
host_estate_buy(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return acquire("lf.estate.buy", FALSE, n_args, args, return_value, user_data, error);
}

static gboolean
host_estate_rent(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return acquire("lf.estate.rent", TRUE, n_args, args, return_value, user_data, error);
}

/* a property action by id: what names it */
typedef gboolean (*PropertyAction) (LfEstate *, guint, GError **);

static gboolean
property_action(
	const gchar    *name,
	PropertyAction  action,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	gpointer        user_data,
	GError        **error
){
	LfEstate *estate;
	gint id;

	estate = require_estate(user_data, name, n_args, 1, 1, NULL, error);
	if (estate == NULL || !int_arg(name, args, 0, &id, error))
		return FALSE;
	if (!action(estate, (guint)id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

#define PROPERTY_HOST(fn, script_name, action) \
	static gboolean \
	fn( \
		LrgScripting  *scripting, \
		guint          n_args, \
		const GValue  *args, \
		GValue        *return_value, \
		gpointer       user_data, \
		GError       **error \
	){ \
		(void)scripting; \
		return property_action(script_name, action, n_args, args, return_value, user_data, error); \
	}

PROPERTY_HOST(host_estate_sell, "lf.estate.sell", lf_estate_sell)
PROPERTY_HOST(host_estate_end_rent, "lf.estate.end_rent", lf_estate_end_rent)
PROPERTY_HOST(host_estate_home, "lf.estate.home", lf_estate_set_home)
PROPERTY_HOST(host_estate_let, "lf.estate.let", lf_estate_let)
PROPERTY_HOST(host_estate_evict, "lf.estate.evict", lf_estate_evict)
PROPERTY_HOST(host_estate_repair, "lf.estate.repair", lf_estate_repair)
PROPERTY_HOST(host_estate_pay_owed, "lf.estate.pay_owed", lf_estate_pay_owed)
PROPERTY_HOST(host_estate_remove_furniture, "lf.estate.remove_furniture", lf_estate_remove_furniture)

/* lf.estate.properties() -> string */
static gboolean
host_estate_properties(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *ids = NULL;
	LfEstate *estate;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.estate.properties", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	ids = join_ids(lf_estate_get_properties(estate), G_STRUCT_OFFSET(LfProperty, id));
	lf_script_return_string(return_value, ids);
	return TRUE;
}

/* the property of argument 0, or NULL with an error */
static LfProperty *
property_arg(
	LfEstate      *estate,
	const gchar   *name,
	const GValue  *args,
	GError       **error
){
	LfProperty *p;
	gint id;

	if (!int_arg(name, args, 0, &id, error))
		return NULL;
	p = lf_estate_get_property(estate, (guint)id);
	if (p == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no property %d", name, id);
	return p;
}

/* lf.estate.property(id) -> string */
static gboolean
host_estate_property(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfEstate *estate;
	LfProperty *p;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.property", n_args, 1, 1, NULL, error);
	if (estate == NULL || (p = property_arg(estate, "lf.estate.property", args, error)) == NULL)
		return FALSE;
	text = g_strdup_printf("%s\t%s\t%s\t%d\t%d\t%d\t%s\t%d\t%u", p->name, p->town,
	                       lf_enum_to_nick(LF_TYPE_PROPERTY_STATE, p->state), p->condition,
	                       lf_estate_get_property_value(estate, p), p->rent, p->tenant != NULL ? p->tenant : "",
	                       p->owed, p->business);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.estate.sale_price(id) -> int */
static gboolean
host_estate_sale_price(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;
	LfProperty *p;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.sale_price", n_args, 1, 1, NULL, error);
	if (estate == NULL || (p = property_arg(estate, "lf.estate.sale_price", args, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_estate_get_sale_price(estate, p));
	return TRUE;
}

/* lf.estate.here() -> int */
static gboolean
host_estate_here(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfEstate *estate;
	LfProperty *p;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.estate.here", n_args, 0, 0, &session, error);
	if (estate == NULL)
		return FALSE;
	p = lf_estate_find_here(estate, lf_economy_current_building_key(session));
	lf_script_return_int(return_value, p != NULL ? p->id : 0);
	return TRUE;
}

/* lf.estate.index([region]) -> int */
static gboolean
host_estate_index(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfEstate *estate;
	gint region;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.index", n_args, 0, 1, &session, error);
	if (estate == NULL || !region_arg("lf.estate.index", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_estate_get_index(estate, region, month_now(estate)));
	return TRUE;
}

/* lf.estate.conditions([region]) -> string */
static gboolean
host_estate_conditions(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GFlagsClass *klass;
	LfSession *session;
	LfEstate *estate;
	LfRegionCondition conditions;
	GString *out;
	guint bit;
	gint region;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.conditions", n_args, 0, 1, &session, error);
	if (estate == NULL || !region_arg("lf.estate.conditions", session, args, n_args, 0, &region, error))
		return FALSE;
	conditions = lf_estate_get_conditions(estate, region, month_now(estate));
	klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_REGION_CONDITION);
	out = g_string_new(NULL);
	for (bit = 0; bit < LF_REGION_CONDITION_COUNT; bit++)
		if (conditions & (1u << bit))
			g_string_append_printf(out, "%s%s", out->len > 0 ? "," : "",
			                       g_flags_get_first_value(klass, 1u << bit)->value_nick);
	g_type_class_unref(klass);
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

/* lf.estate.set_conditions(region, names) -> bool */
static gboolean
host_estate_set_conditions(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) names = NULL;
	GFlagsClass *klass;
	LfEstate *estate;
	const gchar *text;
	guint conditions;
	gint region;
	guint i;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.set_conditions", n_args, 2, 2, NULL, error);
	if (estate == NULL || !int_arg("lf.estate.set_conditions", args, 0, &region, error) ||
	    (text = lf_script_require_string("lf.estate.set_conditions", args, 1, error)) == NULL)
		return FALSE;
	if (region < 0 || region >= LF_REGION_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.estate.set_conditions: no region %d", region);
		return FALSE;
	}
	names = g_strsplit(text, ",", -1);
	klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_REGION_CONDITION);
	conditions = 0;
	for (i = 0; names[i] != NULL; i++) {
		GFlagsValue *value;

		g_strstrip(names[i]);
		if (names[i][0] == '\0')
			continue;
		value = g_flags_get_value_by_nick(klass, names[i]);
		if (value == NULL) {
			g_type_class_unref(klass);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.estate.set_conditions: no condition \"%s\"",
			            names[i]);
			return FALSE;
		}
		conditions |= value->value;
	}
	g_type_class_unref(klass);
	lf_estate_set_conditions(estate, region, month_now(estate), (LfRegionCondition)conditions);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.estate.furnish(kind) -> int */
static gboolean
host_estate_furnish(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;
	const gchar *kind;
	guint id;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.furnish", n_args, 1, 1, NULL, error);
	if (estate == NULL || (kind = lf_script_require_string("lf.estate.furnish", args, 0, error)) == NULL)
		return FALSE;
	id = lf_estate_place_furniture_here(estate, kind, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

/* lf.estate.carry() -> int: the held piece after the call (0 when it was set down) */
static gboolean
host_estate_carry(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.estate.carry", n_args, 0, 0, NULL, error);
	if (estate == NULL || !lf_estate_carry_furniture(estate, error))
		return FALSE;
	lf_script_return_int(return_value, (gint)lf_estate_get_held_furniture(estate));
	return TRUE;
}

/* lf.estate.held() -> int */
static gboolean
host_estate_held(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.estate.held", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint)lf_estate_get_held_furniture(estate));
	return TRUE;
}

/* lf.estate.move_furniture(id, x, y, z[, yaw]) -> bool */
static gboolean
host_estate_move_furniture(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;
	gint id;
	gdouble where[3];
	gdouble yaw;
	guint i;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.move_furniture", n_args, 4, 5, NULL, error);
	if (estate == NULL || !int_arg("lf.estate.move_furniture", args, 0, &id, error))
		return FALSE;
	for (i = 0; i < 3; i++)
		if (!lf_script_require_number("lf.estate.move_furniture", args, i + 1, &where[i], error))
			return FALSE;
	yaw = 0.0;
	if (n_args > 4 && !lf_script_require_number("lf.estate.move_furniture", args, 4, &yaw, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_estate_move_furniture(estate, (guint)MAX(id, 0), where, yaw));
	return TRUE;
}

/* lf.estate.furniture([property]) -> string */
static gboolean
host_estate_furniture(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) pieces = NULL;
	LfEstate *estate;
	GString *out;
	gint property;
	guint i;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.furniture", n_args, 0, 1, NULL, error);
	if (estate == NULL)
		return FALSE;
	property = 0;
	if (n_args > 0 && !int_arg("lf.estate.furniture", args, 0, &property, error))
		return FALSE;
	pieces = lf_estate_get_furniture(estate, (guint)MAX(property, 0));
	out = g_string_new(NULL);
	for (i = 0; i < pieces->len; i++) {
		LfFurniture *f;

		f = (LfFurniture *)g_ptr_array_index(pieces, i);
		g_string_append_printf(out, "%s%u\t%s\t%.2f,%.2f,%.2f\t%.0f\t%u", i > 0 ? "\n" : "", f->id, f->kind,
		                       f->position[0], f->position[1], f->position[2], f->yaw,
		                       f->storage != NULL ? lf_item_collection_get_count(lf_container_get_items(f->storage)) : 0);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

/* lf.estate.storage([id]) -> bool */
static gboolean
host_estate_storage(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;
	gint id;

	(void)scripting;
	estate = require_estate(user_data, "lf.estate.storage", n_args, 0, 1, NULL, error);
	if (estate == NULL)
		return FALSE;
	id = 0;
	if (n_args > 0 && !int_arg("lf.estate.storage", args, 0, &id, error))
		return FALSE;
	if (!lf_estate_open_storage(estate, (guint)MAX(id, 0), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.estate.drawn() -> int */
static gboolean
host_estate_drawn(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.estate.drawn", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_estate_get_drawn_count(estate));
	return TRUE;
}

/* lf.estate.week() -> int */
static gboolean
host_estate_week(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.estate.week", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_estate_get_week(estate));
	return TRUE;
}

const LfHostFunction lf_script_api_estate_functions[] = {
	{ "lf_estate_listings", host_estate_listings },
	{ "lf_estate_buy", host_estate_buy },
	{ "lf_estate_rent", host_estate_rent },
	{ "lf_estate_sell", host_estate_sell },
	{ "lf_estate_end_rent", host_estate_end_rent },
	{ "lf_estate_home", host_estate_home },
	{ "lf_estate_let", host_estate_let },
	{ "lf_estate_evict", host_estate_evict },
	{ "lf_estate_repair", host_estate_repair },
	{ "lf_estate_pay_owed", host_estate_pay_owed },
	{ "lf_estate_properties", host_estate_properties },
	{ "lf_estate_property", host_estate_property },
	{ "lf_estate_sale_price", host_estate_sale_price },
	{ "lf_estate_here", host_estate_here },
	{ "lf_estate_index", host_estate_index },
	{ "lf_estate_conditions", host_estate_conditions },
	{ "lf_estate_set_conditions", host_estate_set_conditions },
	{ "lf_estate_furnish", host_estate_furnish },
	{ "lf_estate_furniture", host_estate_furniture },
	{ "lf_estate_remove_furniture", host_estate_remove_furniture },
	{ "lf_estate_move_furniture", host_estate_move_furniture },
	{ "lf_estate_carry", host_estate_carry },
	{ "lf_estate_held", host_estate_held },
	{ "lf_estate_storage", host_estate_storage },
	{ "lf_estate_week", host_estate_week },
	{ "lf_estate_drawn", host_estate_drawn },
	{ NULL, NULL }
};

/* ===================================================================
 * lf.business
 * =================================================================== */

/* the businesses and the business of argument 0 */
static LfBusiness *
business_arg(
	gpointer        user_data,
	const gchar    *name,
	guint           n_args,
	guint           min_args,
	guint           max_args,
	const GValue   *args,
	LfBusinesses  **out,
	GError        **error
){
	LfEstate *estate;
	LfBusiness *b;
	gint id;

	estate = require_estate(user_data, name, n_args, min_args, max_args, NULL, error);
	if (estate == NULL || !int_arg(name, args, 0, &id, error))
		return NULL;
	*out = lf_estate_get_businesses(estate);
	b = lf_businesses_get(*out, (guint)id);
	if (b == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no business %d", name, id);
	return b;
}

/* lf.business.open(property, kind[, name]) -> int */
static gboolean
host_business_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;
	const gchar *kind;
	const gchar *name;
	gint property;
	gint value;
	guint id;

	(void)scripting;
	estate = require_estate(user_data, "lf.business.open", n_args, 2, 3, NULL, error);
	if (estate == NULL || !int_arg("lf.business.open", args, 0, &property, error) ||
	    (kind = lf_script_require_string("lf.business.open", args, 1, error)) == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_BUSINESS_KIND, kind, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.business.open: no business kind \"%s\"", kind);
		return FALSE;
	}
	name = NULL;
	if (n_args > 2 && (name = lf_script_require_string("lf.business.open", args, 2, error)) == NULL)
		return FALSE;
	id = lf_businesses_open(lf_estate_get_businesses(estate), (guint)property, (LfBusinessKind)value, name, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

/* lf.business.close(id) -> bool */
static gboolean
host_business_close(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfBusinesses *businesses;
	LfBusiness *b;

	(void)scripting;
	b = business_arg(user_data, "lf.business.close", n_args, 1, 1, args, &businesses, error);
	if (b == NULL || !lf_businesses_close(businesses, b->id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.business.list() -> string */
static gboolean
host_business_list(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *ids = NULL;
	LfEstate *estate;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.business.list", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	ids = join_ids(lf_businesses_get_all(lf_estate_get_businesses(estate)), G_STRUCT_OFFSET(LfBusiness, id));
	lf_script_return_string(return_value, ids);
	return TRUE;
}

/* lf.business.info(id) -> string */
static gboolean
host_business_info(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfBusinesses *businesses;
	LfBusiness *b;

	(void)scripting;
	b = business_arg(user_data, "lf.business.info", n_args, 1, 1, args, &businesses, error);
	if (b == NULL)
		return FALSE;
	text = g_strdup_printf("%s\t%s\t%d\t%d\t%d\t%d\t%u\t%u\t%d\t%s", b->name,
	                       lf_enum_to_nick(LF_TYPE_BUSINESS_KIND, b->kind), b->price_level, b->stock, b->till,
	                       b->reputation, b->staff->len, b->weeks, b->last.profit, b->last.events);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* the lines of staff records */
static gchar *
staff_lines(
	GPtrArray *staff,
	gboolean   with_id
){
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < staff->len; i++) {
		LfStaffMember *m;

		m = (LfStaffMember *)g_ptr_array_index(staff, i);
		if (i > 0)
			g_string_append_c(out, '\n');
		if (with_id)
			g_string_append_printf(out, "%u\t", m->id);
		g_string_append_printf(out, "%s\t%s\t%d\t%d", m->name, lf_enum_to_nick(LF_TYPE_STAFF_ROLE, m->role), m->skill,
		                       m->wage);
	}
	return g_string_free(out, FALSE);
}

/* lf.business.candidates(id) -> string */
static gboolean
host_business_candidates(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) candidates = NULL;
	g_autofree gchar *text = NULL;
	LfBusinesses *businesses;
	LfBusiness *b;

	(void)scripting;
	b = business_arg(user_data, "lf.business.candidates", n_args, 1, 1, args, &businesses, error);
	if (b == NULL)
		return FALSE;
	candidates = lf_businesses_get_candidates(businesses, b->id);
	text = staff_lines(candidates, FALSE);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.business.staff(id) -> string */
static gboolean
host_business_staff(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfBusinesses *businesses;
	LfBusiness *b;

	(void)scripting;
	b = business_arg(user_data, "lf.business.staff", n_args, 1, 1, args, &businesses, error);
	if (b == NULL)
		return FALSE;
	text = staff_lines(b->staff, TRUE);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.business.hire(id, index) -> int */
static gboolean
host_business_hire(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfBusinesses *businesses;
	LfBusiness *b;
	gint index;
	guint id;

	(void)scripting;
	b = business_arg(user_data, "lf.business.hire", n_args, 2, 2, args, &businesses, error);
	if (b == NULL || !int_arg("lf.business.hire", args, 1, &index, error))
		return FALSE;
	id = lf_businesses_hire(businesses, b->id, (guint)MAX(index, 0), error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

/* lf.business.fire(id, staff) -> bool */
static gboolean
host_business_fire(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfBusinesses *businesses;
	LfBusiness *b;
	gint staff;

	(void)scripting;
	b = business_arg(user_data, "lf.business.fire", n_args, 2, 2, args, &businesses, error);
	if (b == NULL || !int_arg("lf.business.fire", args, 1, &staff, error) ||
	    !lf_businesses_fire(businesses, b->id, (guint)MAX(staff, 0), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.business.price(id, percent) -> bool */
static gboolean
host_business_price(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfBusinesses *businesses;
	LfBusiness *b;
	gint percent;

	(void)scripting;
	b = business_arg(user_data, "lf.business.price", n_args, 2, 2, args, &businesses, error);
	if (b == NULL || !int_arg("lf.business.price", args, 1, &percent, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_businesses_set_price_level(businesses, b->id, percent));
	return TRUE;
}

/* lf.business.restock_target(id, units) -> bool */
static gboolean
host_business_restock_target(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfBusinesses *businesses;
	LfBusiness *b;
	gint units;

	(void)scripting;
	b = business_arg(user_data, "lf.business.restock_target", n_args, 2, 2, args, &businesses, error);
	if (b == NULL || !int_arg("lf.business.restock_target", args, 1, &units, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_businesses_set_restock_target(businesses, b->id, units));
	return TRUE;
}

/* lf.business.restock(id, units[, source]) -> int */
static gboolean
host_business_restock(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfBusinesses *businesses;
	LfBusiness *b;
	const gchar *source;
	gint units;
	gint taken;

	(void)scripting;
	b = business_arg(user_data, "lf.business.restock", n_args, 2, 3, args, &businesses, error);
	if (b == NULL || !int_arg("lf.business.restock", args, 1, &units, error))
		return FALSE;
	source = NULL;
	if (n_args > 2 && (source = lf_script_require_string("lf.business.restock", args, 2, error)) == NULL)
		return FALSE;
	taken = lf_businesses_restock(businesses, b->id, source, units, error);
	if (taken <= 0)
		return FALSE;
	lf_script_return_int(return_value, taken);
	return TRUE;
}

/* lf.business.collect(id) -> int */
static gboolean
host_business_collect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfBusinesses *businesses;
	LfBusiness *b;

	(void)scripting;
	b = business_arg(user_data, "lf.business.collect", n_args, 1, 1, args, &businesses, error);
	if (b == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_businesses_collect(businesses, b->id));
	return TRUE;
}

/* lf.business.sources() -> string */
static gboolean
host_business_sources(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) names = NULL;
	g_autofree gchar *text = NULL;
	LfEstate *estate;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.business.sources", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	names = lf_businesses_get_stock_source_names(lf_estate_get_businesses(estate));
	text = g_strjoinv(",", names);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.business.simulate(id) -> string */
static gboolean
host_business_simulate(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfBusinesses *businesses;
	LfBusinessWeek week;
	LfBusiness *b;

	(void)scripting;
	b = business_arg(user_data, "lf.business.simulate", n_args, 1, 1, args, &businesses, error);
	if (b == NULL)
		return FALSE;
	lf_business_simulate_week(businesses, b, lf_estate_get_week(lf_estate_get_for_session(
		lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.business.simulate", NULL))) + 1, &week);
	text = g_strdup_printf("%d,%d,%d,%d,%s", week.customers, week.sales, week.revenue, week.profit, week.events);
	lf_script_return_string(return_value, text);
	return TRUE;
}

const LfHostFunction lf_script_api_business_functions[] = {
	{ "lf_business_open", host_business_open },
	{ "lf_business_close", host_business_close },
	{ "lf_business_list", host_business_list },
	{ "lf_business_info", host_business_info },
	{ "lf_business_candidates", host_business_candidates },
	{ "lf_business_staff", host_business_staff },
	{ "lf_business_hire", host_business_hire },
	{ "lf_business_fire", host_business_fire },
	{ "lf_business_price", host_business_price },
	{ "lf_business_restock_target", host_business_restock_target },
	{ "lf_business_restock", host_business_restock },
	{ "lf_business_collect", host_business_collect },
	{ "lf_business_sources", host_business_sources },
	{ "lf_business_simulate", host_business_simulate },
	{ NULL, NULL }
};

/* ===================================================================
 * lf.invest
 * =================================================================== */

/* lf.invest.offers() -> string */
static gboolean
host_invest_offers(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) offers = NULL;
	LfEstate *estate;
	GString *out;
	guint i;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.invest.offers", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	offers = lf_investments_get_offers_here(lf_estate_get_investments(estate));
	out = g_string_new(NULL);
	for (i = 0; i < offers->len; i++) {
		LfInvestmentOffer *o;

		o = (LfInvestmentOffer *)g_ptr_array_index(offers, i);
		g_string_append_printf(out, "%s%u\t%s\t%s\t%d\t%d\t%d\t%d", i > 0 ? "\n" : "", i,
		                       lf_enum_to_nick(LF_TYPE_INVESTMENT_KIND, o->kind), o->name, o->rate, o->risk,
		                       o->minimum, o->unit_price);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

/* lf.invest.invest(index, amount) -> int */
static gboolean
host_invest_invest(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) offers = NULL;
	LfInvestments *investments;
	LfEstate *estate;
	gint index;
	gint amount;
	guint id;

	(void)scripting;
	estate = require_estate(user_data, "lf.invest.invest", n_args, 2, 2, NULL, error);
	if (estate == NULL || !int_arg("lf.invest.invest", args, 0, &index, error) ||
	    !int_arg("lf.invest.invest", args, 1, &amount, error))
		return FALSE;
	investments = lf_estate_get_investments(estate);
	offers = lf_investments_get_offers_here(investments);
	if (index < 0 || (guint)index >= offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.invest.invest: no offer %d", index);
		return FALSE;
	}
	id = lf_investments_invest(investments, (LfInvestmentOffer *)g_ptr_array_index(offers, (guint)index), amount,
	                           error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

/* lf.invest.withdraw(id) -> int */
static gboolean
host_invest_withdraw(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEstate *estate;
	gint id;
	gint paid;

	(void)scripting;
	estate = require_estate(user_data, "lf.invest.withdraw", n_args, 1, 1, NULL, error);
	if (estate == NULL || !int_arg("lf.invest.withdraw", args, 0, &id, error))
		return FALSE;
	paid = lf_investments_withdraw(lf_estate_get_investments(estate), (guint)MAX(id, 0), error);
	if (paid < 0)
		return FALSE;
	lf_script_return_int(return_value, paid);
	return TRUE;
}

/* lf.invest.holdings() -> string */
static gboolean
host_invest_holdings(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *ids = NULL;
	LfEstate *estate;

	(void)scripting;
	(void)args;
	estate = require_estate(user_data, "lf.invest.holdings", n_args, 0, 0, NULL, error);
	if (estate == NULL)
		return FALSE;
	ids = join_ids(lf_investments_get_all(lf_estate_get_investments(estate)), G_STRUCT_OFFSET(LfInvestment, id));
	lf_script_return_string(return_value, ids);
	return TRUE;
}

/* lf.invest.holding(id) -> string */
static gboolean
host_invest_holding(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfInvestment *inv;
	LfEstate *estate;
	gint id;

	(void)scripting;
	estate = require_estate(user_data, "lf.invest.holding", n_args, 1, 1, NULL, error);
	if (estate == NULL || !int_arg("lf.invest.holding", args, 0, &id, error))
		return FALSE;
	inv = lf_investments_get(lf_estate_get_investments(estate), (guint)MAX(id, 0));
	if (inv == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.invest.holding: no investment %d", id);
		return FALSE;
	}
	text = g_strdup_printf("%s\t%s\t%d\t%d\t%d\t%u", lf_enum_to_nick(LF_TYPE_INVESTMENT_KIND, inv->kind), inv->name,
	                       inv->principal, inv->value, inv->earned, inv->matures);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.invest.share_price([region]) -> int */
static gboolean
host_invest_share_price(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfEstate *estate;
	gint region;

	(void)scripting;
	estate = require_estate(user_data, "lf.invest.share_price", n_args, 0, 1, &session, error);
	if (estate == NULL || !region_arg("lf.invest.share_price", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_investments_get_share_price(lf_estate_get_investments(estate), region,
	                                                    lf_estate_now(estate) / LF_ESTATE_MINUTES_PER_DAY /
	                                                    LF_ESTATE_DAYS_PER_WEEK));
	return TRUE;
}

/* an account nick argument */
static gboolean
account_arg(
	const gchar      *name,
	const GValue     *args,
	guint             index,
	LfLedgerAccount  *out,
	GError          **error
){
	const gchar *nick;
	gint value;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_LEDGER_ACCOUNT, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no account \"%s\"", name, nick);
		return FALSE;
	}
	*out = (LfLedgerAccount)value;
	return TRUE;
}

/* lf.invest.ledger([account]) -> string */
static gboolean
host_invest_ledger(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLedgerAccount account;
	LfEstate *estate;
	GPtrArray *entries;
	GString *out;
	gboolean filter;
	guint shown;
	guint n;

	(void)scripting;
	estate = require_estate(user_data, "lf.invest.ledger", n_args, 0, 1, NULL, error);
	if (estate == NULL)
		return FALSE;
	filter = n_args > 0;
	account = LF_LEDGER_ACCOUNT_ESTATE;
	if (filter && !account_arg("lf.invest.ledger", args, 0, &account, error))
		return FALSE;
	entries = lf_ledger_get_entries(lf_estate_get_ledger(estate));
	out = g_string_new(NULL);
	shown = 0;
	for (n = entries->len; n > 0 && shown < 50; n--) {
		LfLedgerEntry *e;

		e = (LfLedgerEntry *)g_ptr_array_index(entries, n - 1);
		if (filter && e->account != account)
			continue;
		g_string_append_printf(out, "%s%u\t%s\t%s\t%d", shown > 0 ? "\n" : "", e->minute / LF_ESTATE_MINUTES_PER_DAY,
		                       lf_enum_to_nick(LF_TYPE_LEDGER_ACCOUNT, e->account), e->what, e->amount);
		shown++;
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

/* lf.invest.total(account) -> int */
static gboolean
host_invest_total(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLedgerAccount account;
	LfEstate *estate;

	(void)scripting;
	estate = require_estate(user_data, "lf.invest.total", n_args, 1, 1, NULL, error);
	if (estate == NULL || !account_arg("lf.invest.total", args, 0, &account, error))
		return FALSE;
	lf_script_return_int(return_value, lf_ledger_get_total(lf_estate_get_ledger(estate), account));
	return TRUE;
}

const LfHostFunction lf_script_api_invest_functions[] = {
	{ "lf_invest_offers", host_invest_offers },
	{ "lf_invest_invest", host_invest_invest },
	{ "lf_invest_withdraw", host_invest_withdraw },
	{ "lf_invest_holdings", host_invest_holdings },
	{ "lf_invest_holding", host_invest_holding },
	{ "lf_invest_share_price", host_invest_share_price },
	{ "lf_invest_ledger", host_invest_ledger },
	{ "lf_invest_total", host_invest_total },
	{ NULL, NULL }
};
