/*
 * lf-script-api-realty.c - lf.realty: online real estate, businesses,
 *                          investments between players and the wagon
 *                          warden
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.3.  Every request function sends one estate request to
 * the realm through the online feature's client and returns its id (0
 * when not online); lf.realty.status(id) and lf.realty.result(id, key)
 * read the answer when it came.  The realm is the authority: nothing here
 * changes the game.  The service (LfOnlineEstate) is kept on the session
 * and follows the feature's client.  See docs/mods/scripting-api.org and
 * docs/online/estate.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the online feature's estate service, NULL without it */
static LfOnlineEstate *
realty(LfScriptApi *self)
{
	return self->session != NULL ? lf_online_estate_get_for_session(self->session) : NULL;
}

/*
 * Sends @action with the arguments named by @spec, a comma-separated list
 * of "name:type" (type one of s, i, u, x, b, d; a trailing '?' makes it
 * optional), read from the script's arguments in order.  Returns the
 * request id, 0 when not online.
 */
static gboolean
realty_request(
	gpointer               user_data,
	const gchar           *name,
	LfOnlineEstateAction   action,
	const gchar           *spec,
	guint                  n_args,
	const GValue          *args,
	GValue                *return_value,
	GError               **error
){
	g_auto(GStrv) fields = NULL;
	LfOnlineEstate *estate;
	GVariantDict dict;
	guint required;
	guint i;

	fields = spec[0] != '\0' ? g_strsplit(spec, ",", -1) : g_new0(gchar *, 1);
	required = 0;
	for (i = 0; fields[i] != NULL; i++)
		if (!g_str_has_suffix(fields[i], "?"))
			required = i + 1;
	if (!lf_script_check_arity(name, n_args, required, g_strv_length(fields), error))
		return FALSE;

	g_variant_dict_init(&dict, NULL);
	for (i = 0; i < n_args && fields[i] != NULL; i++) {
		g_autofree gchar *key = NULL;
		const gchar *colon;
		gchar type;
		gint64 number;

		colon = strchr(fields[i], ':');
		key = g_strndup(fields[i], (gsize)(colon - fields[i]));
		type = colon[1];
		if (type == 's') {
			g_autofree gchar *text = lf_script_value_to_text(&args[i]);

			if (text == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u is not text", name, i + 1);
				g_variant_dict_clear(&dict);
				return FALSE;
			}
			g_variant_dict_insert(&dict, key, "s", text);
		} else if (type == 'b') {
			g_variant_dict_insert(&dict, key, "b", lf_script_value_is_truthy(&args[i]));
		} else if (type == 'd') {
			gdouble value;

			if (!lf_script_require_number(name, args, i, &value, error)) {
				g_variant_dict_clear(&dict);
				return FALSE;
			}
			g_variant_dict_insert(&dict, key, "d", value);
		} else {
			if (!lf_script_value_get_int64(&args[i], &number) ||
			    (type != 'x' && (number < (type == 'u' ? 0 : G_MININT32) || number > G_MAXINT32))) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u is not a number in range",
				            name, i + 1);
				g_variant_dict_clear(&dict);
				return FALSE;
			}
			if (type == 'x')
				g_variant_dict_insert(&dict, key, "x", number);
			else if (type == 'u')
				g_variant_dict_insert(&dict, key, "u", (guint32)number);
			else
				g_variant_dict_insert(&dict, key, "i", (gint32)number);
		}
	}
	estate = realty(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, estate != NULL
	                  ? (gint64)lf_online_estate_request(estate, action, g_variant_dict_end(&dict))
	                  : 0);
	if (estate == NULL)
		g_variant_dict_clear(&dict);
	return TRUE;
}

/* one host function per request: lf.realty.<what>(...) -> request id */
#define REALTY_FUNCTION(what, action, spec) \
	static gboolean \
	host_realty_##what( \
		LrgScripting  *scripting, \
		guint          n_args, \
		const GValue  *args, \
		GValue        *return_value, \
		gpointer       user_data, \
		GError       **error \
	){ \
		(void)scripting; \
		return realty_request(user_data, "lf.realty." #what, action, spec, n_args, args, \
		                      return_value, error); \
	}

REALTY_FUNCTION(summary, LF_ONLINE_ESTATE_ACTION_SUMMARY, "")
REALTY_FUNCTION(market, LF_ONLINE_ESTATE_ACTION_MARKET, "region:i?")
REALTY_FUNCTION(sell, LF_ONLINE_ESTATE_ACTION_SELL, "deed:s,price:x,buyer:s?,days:u?")
REALTY_FUNCTION(cancel_sale, LF_ONLINE_ESTATE_ACTION_CANCEL_SALE, "deed:s")
REALTY_FUNCTION(buy, LF_ONLINE_ESTATE_ACTION_BUY, "deed:s,price:x,terms:s")
REALTY_FUNCTION(offer_lease, LF_ONLINE_ESTATE_ACTION_OFFER_LEASE,
                "deed:s,rent:x,weeks:u?,periods:u?,deposit:x?,tenant:s?")
REALTY_FUNCTION(take_lease, LF_ONLINE_ESTATE_ACTION_TAKE_LEASE, "deed:s,rent:x,terms:s")
REALTY_FUNCTION(end_lease, LF_ONLINE_ESTATE_ACTION_END_LEASE, "deed:s")
REALTY_FUNCTION(open_business, LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS, "deed:s,kind:s,name:s?")
REALTY_FUNCTION(hire, LF_ONLINE_ESTATE_ACTION_HIRE, "deed:s,role:s")
REALTY_FUNCTION(fire, LF_ONLINE_ESTATE_ACTION_FIRE, "deed:s,name:s")
REALTY_FUNCTION(set_business, LF_ONLINE_ESTATE_ACTION_SET_BUSINESS,
                "deed:s,price-level:i?,restock-target:i?,payout:u?")
REALTY_FUNCTION(close_business, LF_ONLINE_ESTATE_ACTION_CLOSE_BUSINESS, "deed:s")
REALTY_FUNCTION(open_venture, LF_ONLINE_ESTATE_ACTION_OPEN_VENTURE, "deed:s,unit-price:x,units:u")
REALTY_FUNCTION(invest, LF_ONLINE_ESTATE_ACTION_INVEST, "venture:s,units:u")
REALTY_FUNCTION(dividend, LF_ONLINE_ESTATE_ACTION_PAY_DIVIDEND, "venture:s,amount:x")
REALTY_FUNCTION(close_venture, LF_ONLINE_ESTATE_ACTION_CLOSE_VENTURE, "venture:s,buyback:x?")
REALTY_FUNCTION(wagon_key, LF_ONLINE_ESTATE_ACTION_WAGON_KEY, "wagon:u,account:s,grant:b?")
REALTY_FUNCTION(open_wagon, LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, "owner:s,wagon:u")
REALTY_FUNCTION(unpark_wagon, LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON, "wagon:u")
REALTY_FUNCTION(retrieve_wagon, LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON, "wagon:u")

/* appraise_here(key) and claim_here(key, price): a building of this town */
static gboolean
building_request(
	gpointer               user_data,
	const gchar           *name,
	LfOnlineEstateAction   action,
	guint                  n_args,
	const GValue          *args,
	GValue                *return_value,
	GError               **error
){
	LfScriptApi *self;
	LfOnlineEstate *estate;
	GVariantDict dict;
	GVariant *facts;
	gint64 key;
	gint64 price;
	guint wanted;

	self = LF_SCRIPT_API(user_data);
	price = 0;
	wanted = action == LF_ONLINE_ESTATE_ACTION_CLAIM ? 2 : 1;
	if (!lf_script_check_arity(name, n_args, wanted, wanted, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &key) || key < 0 || key > G_MAXINT32 ||
	    (wanted == 2 && !lf_script_value_get_int64(&args[1], &price))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: numbers expected", name);
		return FALSE;
	}
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, 0);
	estate = realty(self);
	facts = self->session != NULL ? lf_online_estate_building_here(self->session, (gint)key) : NULL;
	if (estate == NULL || facts == NULL) {
		if (facts != NULL)
			g_variant_unref(g_variant_ref_sink(facts));
		return TRUE;
	}
	g_variant_dict_init(&dict, facts);
	g_variant_unref(g_variant_ref_sink(facts));
	if (wanted == 2)
		g_variant_dict_insert(&dict, "price", "x", price);
	g_value_set_int64(return_value, (gint64)lf_online_estate_request(estate, action, g_variant_dict_end(&dict)));
	return TRUE;
}

static gboolean
host_realty_appraise_here(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return building_request(user_data, "lf.realty.appraise_here", LF_ONLINE_ESTATE_ACTION_APPRAISE,
	                        n_args, args, return_value, error);
}

static gboolean
host_realty_claim_here(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return building_request(user_data, "lf.realty.claim_here", LF_ONLINE_ESTATE_ACTION_CLAIM,
	                        n_args, args, return_value, error);
}

/* park_wagon(wagon, kind): where the player stands, in the room's frame */
static gboolean
host_realty_park_wagon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *room = NULL;
	g_autofree gchar *kind = NULL;
	LfScriptApi *self;
	LfOnlineEstate *estate;
	LfOnlineClient *client;
	GVariantDict dict;
	gdouble at[3];
	gint64 wagon;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.realty.park_wagon", n_args, 2, 2, error))
		return FALSE;
	kind = lf_script_value_to_text(&args[1]);
	if (!lf_script_value_get_int64(&args[0], &wagon) || wagon < 0 || wagon > G_MAXUINT32 || kind == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.realty.park_wagon: (wagon, kind) expected");
		return FALSE;
	}
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, 0);
	estate = realty(self);
	client = estate != NULL ? lf_online_estate_get_client(estate) : NULL;
	/* the server checks the wagon stands beside where it knows the player is */
	if (client == NULL || !lf_online_client_get_server_position(client, at, NULL))
		return TRUE;
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", (guint32)wagon);
	g_variant_dict_insert(&dict, "kind", "s", kind);
	g_variant_dict_insert(&dict, "x", "d", at[0]);
	g_variant_dict_insert(&dict, "y", "d", at[1]);
	g_variant_dict_insert(&dict, "z", "d", at[2]);
	g_value_set_int64(return_value,
	                  (gint64)lf_online_estate_request(estate, LF_ONLINE_ESTATE_ACTION_PARK_WAGON,
	                                                   g_variant_dict_end(&dict)));
	return TRUE;
}

/*
 * The gaps unit: lf.realty.load_wagon(wagon) sends each item of the
 * player's M10 wagon (and its gold) into the warden's keeping, journaled
 * (lf_online_estate_load_wagon()); returns how many went.
 * lf.realty.take_cargo(owner, wagon, cargo) takes one entry out,
 * journaled (lf_online_estate_take_cargo()); returns the request id.
 * lf.realty.pending_carries() counts the loads and takes unanswered.
 */
static gboolean
host_realty_load_wagon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfOnlineEstate *estate;
	gint64 wagon;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.realty.load_wagon", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &wagon) || wagon < 0 || wagon > G_MAXUINT32) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.realty.load_wagon: (wagon) expected");
		return FALSE;
	}
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, 0);
	estate = realty(self);
	if (estate == NULL ||
	    lf_online_client_get_state(lf_online_estate_get_client(estate)) != LF_ONLINE_STATE_ONLINE)
		return TRUE;
	if (self->session != NULL)
		lf_online_estate_set_session(estate, self->session);
	g_value_set_int64(return_value, (gint64)lf_online_estate_load_wagon(estate, (guint)wagon));
	return TRUE;
}

static gboolean
host_realty_take_cargo(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *owner = NULL;
	LfScriptApi *self;
	LfOnlineEstate *estate;
	gint64 wagon;
	gint64 cargo;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.realty.take_cargo", n_args, 3, 3, error))
		return FALSE;
	owner = lf_script_value_to_text(&args[0]);
	if (owner == NULL || !lf_script_value_get_int64(&args[1], &wagon) || wagon < 0 || wagon > G_MAXUINT32 ||
	    !lf_script_value_get_int64(&args[2], &cargo) || cargo <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.realty.take_cargo: (owner, wagon, cargo) expected");
		return FALSE;
	}
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, 0);
	estate = realty(self);
	if (estate == NULL ||
	    lf_online_client_get_state(lf_online_estate_get_client(estate)) != LF_ONLINE_STATE_ONLINE)
		return TRUE;
	if (self->session != NULL)
		lf_online_estate_set_session(estate, self->session);
	g_value_set_int64(return_value,
	                  (gint64)lf_online_estate_take_cargo(estate, owner, (guint)wagon, (guint64)cargo));
	return TRUE;
}

static gboolean
host_realty_pending_carries(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineEstate *estate;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.realty.pending_carries", n_args, 0, 0, error))
		return FALSE;
	estate = realty(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, estate != NULL ? (gint64)lf_online_estate_get_pending_carries(estate) : 0);
	return TRUE;
}

/* lf.realty.state() -> "disabled" | "offline" | "online" */
static gboolean
host_realty_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineEstate *estate;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.realty.state", n_args, 0, 0, error))
		return FALSE;
	estate = realty(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, estate == NULL ? "disabled"
	                   : lf_online_client_get_state(lf_online_estate_get_client(estate)) == LF_ONLINE_STATE_ONLINE
	                   ? "online" : "offline");
	return TRUE;
}

/* lf.realty.status(id) -> the status nick, "" while unanswered */
static gboolean
host_realty_status(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineEstate *estate;
	LfOnlineEstateStatus status;
	gint64 id;

	(void)scripting;
	if (!lf_script_check_arity("lf.realty.status", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &id) || id < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.realty.status: a request id expected");
		return FALSE;
	}
	estate = realty(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_STRING);
	if (estate != NULL && lf_online_estate_get_reply(estate, (guint64)id, &status, NULL))
		g_value_set_string(return_value, lf_enum_to_nick(LF_TYPE_ONLINE_ESTATE_STATUS, (gint)status));
	else
		g_value_set_string(return_value, "");
	return TRUE;
}

/* lf.realty.result(id, key) -> a field of the answer as text ("" none) */
static gboolean
host_realty_result(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) value = NULL;
	LfOnlineEstate *estate;
	const gchar *key;
	gint64 id;

	(void)scripting;
	if (!lf_script_check_arity("lf.realty.result", n_args, 2, 2, error))
		return FALSE;
	key = lf_script_require_string("lf.realty.result", args, 1, error);
	if (key == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &id) || id < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.realty.result: a request id expected");
		return FALSE;
	}
	estate = realty(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_STRING);
	if (estate != NULL && lf_online_estate_get_reply(estate, (guint64)id, NULL, &result))
		value = g_variant_lookup_value(result, key, NULL);
	if (value == NULL)
		g_value_set_string(return_value, "");
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
		g_value_set_string(return_value, g_variant_get_string(value, NULL));
	else
		g_value_take_string(return_value, g_variant_print(value, FALSE));
	return TRUE;
}

/* lf.realty.purse() -> the realm purse as the last answer said, -1 none */
static gboolean
host_realty_purse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineEstate *estate;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.realty.purse", n_args, 0, 0, error))
		return FALSE;
	estate = realty(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, estate != NULL ? lf_online_estate_get_purse(estate) : -1);
	return TRUE;
}

const LfHostFunction lf_script_api_realty_functions[] = {
	{ "lf_realty_state", host_realty_state },
	{ "lf_realty_status", host_realty_status },
	{ "lf_realty_result", host_realty_result },
	{ "lf_realty_purse", host_realty_purse },
	{ "lf_realty_summary", host_realty_summary },
	{ "lf_realty_market", host_realty_market },
	{ "lf_realty_appraise_here", host_realty_appraise_here },
	{ "lf_realty_claim_here", host_realty_claim_here },
	{ "lf_realty_sell", host_realty_sell },
	{ "lf_realty_cancel_sale", host_realty_cancel_sale },
	{ "lf_realty_buy", host_realty_buy },
	{ "lf_realty_offer_lease", host_realty_offer_lease },
	{ "lf_realty_take_lease", host_realty_take_lease },
	{ "lf_realty_end_lease", host_realty_end_lease },
	{ "lf_realty_open_business", host_realty_open_business },
	{ "lf_realty_hire", host_realty_hire },
	{ "lf_realty_fire", host_realty_fire },
	{ "lf_realty_set_business", host_realty_set_business },
	{ "lf_realty_close_business", host_realty_close_business },
	{ "lf_realty_open_venture", host_realty_open_venture },
	{ "lf_realty_invest", host_realty_invest },
	{ "lf_realty_dividend", host_realty_dividend },
	{ "lf_realty_close_venture", host_realty_close_venture },
	{ "lf_realty_park_wagon", host_realty_park_wagon },
	{ "lf_realty_wagon_key", host_realty_wagon_key },
	{ "lf_realty_open_wagon", host_realty_open_wagon },
	{ "lf_realty_unpark_wagon", host_realty_unpark_wagon },
	{ "lf_realty_retrieve_wagon", host_realty_retrieve_wagon },
	{ "lf_realty_load_wagon", host_realty_load_wagon },
	{ "lf_realty_take_cargo", host_realty_take_cargo },
	{ "lf_realty_pending_carries", host_realty_pending_carries },
	{ NULL, NULL }
};
