/*
 * lf-script-api-captain.c - lf.captain.*: Captain's Sea, cabins, ocean
 * holes and the Eltheric Ocean
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M15 unit U15.3)
 * (docs/sea/captain.org, docs/sea/ocean.org).  The model functions need
 * a session; open, window_take and window_lines the windowed game
 * (LF_ERROR_UNSUPPORTED headless).  Kinds, states, goods, verdicts and
 * vessels are the enums' nicks; positions are Daggerfall world
 * coordinates (X east, Z north, 40 units a metre); a harbour is its id
 * ("X,Y"), the one the player is at when left out.
 *
 *   enabled([option]) -> bool              sea.enabled and sea.captain (or the option,
 *                                          "cabins", "detailed-ships", "ocean-holes", "open-ocean")
 *   post(harbour) -> string                its harbourmaster's post "x,z"
 *   go_to_post(harbour) -> bool            the player beside it
 *   offers([harbour]) -> string            "action\tprice\tavailable\tlabel" lines
 *   take(index [, harbour]) -> bool        refusals raise
 *   board(harbour) -> string               "id\tkind\treward\ttitle" lines
 *   accept(id) -> bool                     a contract of its harbour's board; refusals raise
 *   contracts() -> string                  "id\tkind\tstate\tprogress\ttarget\treward\ttitle" lines
 *   contract(id) -> string                 "kind\tstate\tprogress\ttarget\tdeadline\treward\t
 *                                          destination\tescort_x\tescort_z\tship" (unknown raises)
 *   abandon(id) -> bool                    refusals raise
 *   objective() -> string                  the HUD's contract line, or nil
 *   ship_attacked(vessel, region [, by_player]) -> string   the verdict, reputation applied
 *   ship_sunk(vessel, region [, by_player]) -> bool
 *   judge(vessel, region) -> string        the verdict alone
 *   letters() -> string                    the regions, "1,17"
 *   letter_price(region) -> int
 *   grant_letter(region) -> bool           refusals raise
 *   revoke_letter(region) -> bool
 *   chart_area(map_x, map_y) -> int        -1 off the map
 *   charts() -> string                     the areas known, "300,301"
 *   reveal_chart(area) -> bool             refusals raise
 *   features(area) -> string               "id\tkind\tx\tz\tdepth\tname" lines
 *   known() -> string                      the same, of the charts and finds
 *   price(good [, harbour]) -> string      "buy,sell"
 *   buy(good, units [, harbour]) -> bool   refusals raise
 *   sell(good, units [, harbour]) -> bool  refusals raise
 *   hold(ship [, good]) -> int / number    units of a good, or the hold's kilograms
 *   trade_ship([harbour]) -> int           0 for none
 *   enter_cabin() / leave_cabin() -> bool  refusals raise
 *   cabin() -> int                         the ship whose cabin the player is in, 0
 *   locker(ship) -> int                    items in her locker
 *   ship_model(class) -> string            the class's model's source ("librefall:ship-sloop"
 *                                          for ours, a mod's file's path)
 *   decks() -> int                         the decks walkable now
 *   deck() -> int                          the ship whose deck the player stands on, 0
 *   step_on_deck() -> bool                 from the helm onto her deck; refusals raise
 *   holes([x, z]) -> string                "id\tx\tz\tregion\tlocation\tdepth" lines
 *   dive(id) -> bool                       down that hole; refusals raise
 *   flooded() -> bool
 *   ocean() -> bool                        out on the Eltheric Ocean
 *   islands([x, z [, metres]]) -> string   "id\tkind\tx\tz\tradius\theight\tname" lines
 *   visited() -> string                    the islands set foot on, "," joined
 *   open([harbour]) -> bool                windowed: the harbourmaster's window
 *   window_take(index) -> bool             windowed: as a click and Take
 *   window_lines() -> string               windowed: its lines, "\n" joined
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "captain/lf-captain-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the session's captain (after an arity check), or an error */
static LfCaptain *
require_captain(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfCaptain *captain;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	captain = lf_captain_get_for_session(session);
	if (captain == NULL || lf_captain_get_sea(captain) == NULL || lf_sea_get_table(lf_captain_get_sea(captain)) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no sea", name);
		return NULL;
	}
	return captain;
}

static LfUiManager *
require_ui(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfGame *game;
	LfUiManager *ui;

	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	if (ui == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this game has no windows", name);
	return ui;
}

static gboolean
require_nick(
	const gchar   *name,
	GType          type,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	const gchar *text;

	text = lf_script_require_string(name, args, index, error);
	if (text == NULL)
		return FALSE;
	if (!lf_enum_from_nick(type, text, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown value \"%s\"", name, text);
		return FALSE;
	}
	return TRUE;
}

static gboolean
require_int(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	gdouble value;

	if (!lf_script_require_number(name, args, index, &value, error))
		return FALSE;
	if (!isfinite(value) || value < -1.0e9 || value > 1.0e9) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u is out of range", name, index + 1u);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

static gboolean
require_count(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gint value;

	if (!require_int(name, args, index, &value, error))
		return FALSE;
	if (value < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u is negative", name, index + 1u);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

/* a flag argument: a boolean, or a number (0 is false) */
static gboolean
flag_of(const GValue *value)
{
	if (G_VALUE_HOLDS_BOOLEAN(value))
		return g_value_get_boolean(value);
	if (G_VALUE_HOLDS_DOUBLE(value))
		return g_value_get_double(value) != 0.0;
	if (G_VALUE_HOLDS_INT64(value))
		return g_value_get_int64(value) != 0;
	if (G_VALUE_HOLDS_INT(value))
		return g_value_get_int(value) != 0;
	return TRUE;
}

/* an optional harbour id at @index (NULL: the one the player is at) */
static gboolean
optional_harbour(
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	const gchar  **out,
	GError       **error
){
	*out = NULL;
	if (n_args <= index)
		return TRUE;
	*out = lf_script_require_string(name, args, index, error);
	return *out != NULL;
}

static LfHarbour *
require_harbour(
	LfCaptain     *captain,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	const gchar *id;
	LfHarbour *harbour;

	id = lf_script_require_string(name, args, index, error);
	if (id == NULL)
		return NULL;
	harbour = lf_captain_resolve_harbour(captain, id);
	if (harbour == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no harbour \"%s\"", name, id);
	return harbour;
}

/* an optional point (x, z) at @index, else the player's */
static gboolean
point_or_player(
	LfCaptain     *captain,
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gdouble       *x,
	gdouble       *z,
	GError       **error
){
	if (n_args > index) {
		if (n_args < index + 2u) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a point is x and z", name);
			return FALSE;
		}
		return lf_script_require_number(name, args, index, x, error) &&
		       lf_script_require_number(name, args, index + 1u, z, error);
	}
	if (!lf_sea_get_player_world(lf_captain_get_sea(captain), x, z)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: the player is not outside", name);
		return FALSE;
	}
	return TRUE;
}

static void
append_features(
	GString   *out,
	GPtrArray *features
){
	guint i;

	for (i = 0; i < features->len; i++) {
		LfSeaFeature *feature;

		feature = (LfSeaFeature *)g_ptr_array_index(features, i);
		g_string_append_printf(out, "%s%s\t%s\t%.1f\t%.1f\t%.1f\t%s", out->len > 0 ? "\n" : "", feature->id,
		                       lf_enum_to_nick(LF_TYPE_SEA_FEATURE_KIND, (gint)feature->kind), feature->world_x,
		                       feature->world_z, feature->depth, feature->name);
	}
}

/* --- options and posts --- */

HOST(host_enabled)
{
	g_autofree gchar *option = NULL;
	LfCaptain *captain;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.enabled", n_args, 0, 1, error)) == NULL)
		return FALSE;
	if (n_args > 0) {
		const gchar *name;

		if ((name = lf_script_require_string("lf.captain.enabled", args, 0, error)) == NULL)
			return FALSE;
		option = g_strdup_printf("sea-%s", name);
	}
	lf_script_return_boolean(return_value, lf_captain_is_enabled(captain, option != NULL ? option : "sea-captain"));
	return TRUE;
}

HOST(host_post)
{
	g_autofree gchar *line = NULL;
	LfCaptain *captain;
	LfHarbour *harbour;
	gdouble x;
	gdouble z;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.post", n_args, 1, 1, error)) == NULL ||
	    (harbour = require_harbour(captain, "lf.captain.post", args, 0, error)) == NULL)
		return FALSE;
	lf_captain_get_post(captain, harbour, &x, &z);
	line = g_strdup_printf("%.1f,%.1f", x, z);
	lf_script_return_string(return_value, line);
	return TRUE;
}

HOST(host_go_to_post)
{
	LfCaptain *captain;
	LfHarbour *harbour;
	LfSea *sea;
	gdouble x;
	gdouble z;
	gfloat feet[3];

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.go_to_post", n_args, 1, 1, error)) == NULL ||
	    (harbour = require_harbour(captain, "lf.captain.go_to_post", args, 0, error)) == NULL)
		return FALSE;
	sea = lf_captain_get_sea(captain);
	lf_captain_get_post(captain, harbour, &x, &z);
	if (!lf_sea_world_to_engine(sea, x, z, 0.0f, feet)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.captain.go_to_post: the player is not outside");
		return FALSE;
	}
	feet[1] = lf_sea_ground_engine_y(sea, x, z) + 0.05f;
	lf_session_teleport_player(captain->session, feet);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_offers)
{
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GString) out = NULL;
	const gchar *harbour;
	LfCaptain *captain;
	guint i;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.offers", n_args, 0, 1, error)) == NULL ||
	    !optional_harbour("lf.captain.offers", args, n_args, 0, &harbour, error))
		return FALSE;
	offers = lf_captain_get_offers(captain, harbour);
	out = g_string_new(NULL);
	for (i = 0; i < offers->len; i++) {
		LfCaptainOffer *offer;

		offer = (LfCaptainOffer *)g_ptr_array_index(offers, i);
		g_string_append_printf(out, "%s%s\t%d\t%s\t%s", i > 0 ? "\n" : "",
		                       lf_enum_to_nick(LF_TYPE_CAPTAIN_OFFER_ACTION, (gint)offer->action), offer->price,
		                       offer->available ? "true" : "false", offer->label);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_take)
{
	const gchar *harbour;
	LfCaptain *captain;
	guint index;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.take", n_args, 1, 2, error)) == NULL ||
	    !require_count("lf.captain.take", args, 0, &index, error) ||
	    !optional_harbour("lf.captain.take", args, n_args, 1, &harbour, error) ||
	    !lf_captain_take_offer(captain, harbour, index, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- contracts --- */

HOST(host_board)
{
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(GString) out = NULL;
	LfCaptain *captain;
	LfHarbour *harbour;
	guint i;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.board", n_args, 1, 1, error)) == NULL ||
	    (harbour = require_harbour(captain, "lf.captain.board", args, 0, error)) == NULL)
		return FALSE;
	board = lf_captain_get_board(captain, harbour->id);
	out = g_string_new(NULL);
	for (i = 0; i < board->len; i++) {
		LfSeaContract *contract;

		contract = (LfSeaContract *)g_ptr_array_index(board, i);
		g_string_append_printf(out, "%s%s\t%s\t%d\t%s", i > 0 ? "\n" : "", contract->id,
		                       lf_enum_to_nick(LF_TYPE_SEA_CONTRACT_KIND, (gint)contract->kind), contract->reward,
		                       contract->title);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_accept)
{
	g_autoptr(GPtrArray) board = NULL;
	g_auto(GStrv) parts = NULL;
	const gchar *id;
	LfCaptain *captain;
	guint i;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.accept", n_args, 1, 1, error)) == NULL ||
	    (id = lf_script_require_string("lf.captain.accept", args, 0, error)) == NULL)
		return FALSE;
	/* "HARBOUR:PERIOD:SLOT": the board of its harbour */
	parts = g_strsplit(id, ":", 2);
	board = lf_captain_get_board(captain, parts[0]);
	for (i = 0; i < board->len; i++) {
		LfSeaContract *contract;

		contract = (LfSeaContract *)g_ptr_array_index(board, i);
		if (strcmp(contract->id, id) != 0)
			continue;
		if (!lf_captain_accept_contract(captain, contract, error))
			return FALSE;
		lf_script_return_boolean(return_value, TRUE);
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.captain.accept: no contract \"%s\" on its board", id);
	return FALSE;
}

HOST(host_contracts)
{
	g_autoptr(GPtrArray) contracts = NULL;
	g_autoptr(GString) out = NULL;
	LfCaptain *captain;
	guint i;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.contracts", n_args, 0, 0, error)) == NULL)
		return FALSE;
	contracts = lf_captain_get_contracts(captain);
	out = g_string_new(NULL);
	for (i = 0; i < contracts->len; i++) {
		LfSeaContract *contract;

		contract = (LfSeaContract *)g_ptr_array_index(contracts, i);
		g_string_append_printf(out, "%s%s\t%s\t%s\t%u\t%u\t%d\t%s", i > 0 ? "\n" : "", contract->id,
		                       lf_enum_to_nick(LF_TYPE_SEA_CONTRACT_KIND, (gint)contract->kind),
		                       lf_enum_to_nick(LF_TYPE_SEA_CONTRACT_STATE, (gint)contract->state), contract->progress,
		                       contract->target, contract->reward, contract->title != NULL ? contract->title : "");
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_contract)
{
	g_autofree gchar *line = NULL;
	LfSeaContract *contract;
	const gchar *id;
	LfCaptain *captain;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.contract", n_args, 1, 1, error)) == NULL ||
	    (id = lf_script_require_string("lf.captain.contract", args, 0, error)) == NULL)
		return FALSE;
	contract = lf_captain_find_contract(captain, id);
	if (contract == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.captain.contract: no contract \"%s\"", id);
		return FALSE;
	}
	line = g_strdup_printf("%s\t%s\t%u\t%u\t%" G_GUINT64_FORMAT "\t%d\t%s\t%.1f\t%.1f\t%u",
	                       lf_enum_to_nick(LF_TYPE_SEA_CONTRACT_KIND, (gint)contract->kind),
	                       lf_enum_to_nick(LF_TYPE_SEA_CONTRACT_STATE, (gint)contract->state), contract->progress,
	                       contract->target, contract->deadline, contract->reward,
	                       contract->destination != NULL ? contract->destination : "", contract->escort_x,
	                       contract->escort_z, contract->ship);
	lf_script_return_string(return_value, line);
	return TRUE;
}

HOST(host_abandon)
{
	const gchar *id;
	LfCaptain *captain;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.abandon", n_args, 1, 1, error)) == NULL ||
	    (id = lf_script_require_string("lf.captain.abandon", args, 0, error)) == NULL ||
	    !lf_captain_abandon_contract(captain, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_objective)
{
	g_autofree gchar *line = NULL;
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.objective", n_args, 0, 0, error)) == NULL)
		return FALSE;
	line = lf_captain_describe_objective(captain);
	if (line != NULL)
		lf_script_return_string(return_value, line);
	return TRUE;
}

/* --- letters of marque and sinkings --- */

HOST(host_ship_attacked)
{
	LfCaptain *captain;
	LfMarqueVerdict verdict;
	gint vessel;
	gint region;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.ship_attacked", n_args, 2, 3, error)) == NULL ||
	    !require_nick("lf.captain.ship_attacked", LF_TYPE_SEA_VESSEL, args, 0, &vessel, error) ||
	    !require_int("lf.captain.ship_attacked", args, 1, &region, error))
		return FALSE;
	verdict = lf_captain_notify_ship_attacked(captain, (LfSeaVessel)vessel, region, 0.0, 0.0,
	                                          n_args > 2 ? flag_of(&args[2]) : TRUE);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_MARQUE_VERDICT, (gint)verdict));
	return TRUE;
}

HOST(host_ship_sunk)
{
	LfCaptain *captain;
	gint vessel;
	gint region;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.ship_sunk", n_args, 2, 3, error)) == NULL ||
	    !require_nick("lf.captain.ship_sunk", LF_TYPE_SEA_VESSEL, args, 0, &vessel, error) ||
	    !require_int("lf.captain.ship_sunk", args, 1, &region, error))
		return FALSE;
	lf_captain_notify_ship_sunk(captain, (LfSeaVessel)vessel, region, 0.0, 0.0, n_args > 2 ? flag_of(&args[2]) : TRUE);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_judge)
{
	LfCaptain *captain;
	gint vessel;
	gint region;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.judge", n_args, 2, 2, error)) == NULL ||
	    !require_nick("lf.captain.judge", LF_TYPE_SEA_VESSEL, args, 0, &vessel, error) ||
	    !require_int("lf.captain.judge", args, 1, &region, error))
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_MARQUE_VERDICT,
	                                                      (gint)lf_captain_judge_attack(captain, (LfSeaVessel)vessel,
	                                                                                    region)));
	return TRUE;
}

HOST(host_letters)
{
	g_autoptr(GArray) letters = NULL;
	g_autoptr(GString) out = NULL;
	LfCaptain *captain;
	guint i;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.letters", n_args, 0, 0, error)) == NULL)
		return FALSE;
	letters = lf_captain_get_letters(captain);
	out = g_string_new(NULL);
	for (i = 0; i < letters->len; i++)
		g_string_append_printf(out, "%s%d", i > 0 ? "," : "", g_array_index(letters, gint, i));
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_letter_price)
{
	LfCaptain *captain;
	gint region;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.letter_price", n_args, 1, 1, error)) == NULL ||
	    !require_int("lf.captain.letter_price", args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_captain_get_letter_price(captain, region));
	return TRUE;
}

HOST(host_grant_letter)
{
	LfCaptain *captain;
	gint region;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.grant_letter", n_args, 1, 1, error)) == NULL ||
	    !require_int("lf.captain.grant_letter", args, 0, &region, error) ||
	    !lf_captain_grant_letter(captain, region, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_revoke_letter)
{
	LfCaptain *captain;
	gint region;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.revoke_letter", n_args, 1, 1, error)) == NULL ||
	    !require_int("lf.captain.revoke_letter", args, 0, &region, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_captain_revoke_letter(captain, region));
	return TRUE;
}

/* --- charts --- */

HOST(host_chart_area)
{
	LfCaptain *captain;
	gint x;
	gint y;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.chart_area", n_args, 2, 2, error)) == NULL ||
	    !require_int("lf.captain.chart_area", args, 0, &x, error) ||
	    !require_int("lf.captain.chart_area", args, 1, &y, error))
		return FALSE;
	(void)captain;
	lf_script_return_int(return_value, lf_sea_chart_area_for_pixel(x, y));
	return TRUE;
}

HOST(host_charts)
{
	g_autoptr(GString) out = NULL;
	LfCaptain *captain;
	gint area;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.charts", n_args, 0, 0, error)) == NULL)
		return FALSE;
	out = g_string_new(NULL);
	for (area = 0; area < LF_SEA_CHART_AREA_COUNT; area++) {
		if (lf_captain_knows_chart(captain, area))
			g_string_append_printf(out, "%s%d", out->len > 0 ? "," : "", area);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_reveal_chart)
{
	LfCaptain *captain;
	gint area;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.reveal_chart", n_args, 1, 1, error)) == NULL ||
	    !require_int("lf.captain.reveal_chart", args, 0, &area, error) ||
	    !lf_captain_reveal_chart(captain, area, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_features)
{
	g_autoptr(GPtrArray) features = NULL;
	g_autoptr(GString) out = NULL;
	LfCaptain *captain;
	gint area;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.features", n_args, 1, 1, error)) == NULL ||
	    !require_int("lf.captain.features", args, 0, &area, error))
		return FALSE;
	features = lf_captain_get_chart_features(captain, area);
	out = g_string_new(NULL);
	append_features(out, features);
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_known)
{
	g_autoptr(GPtrArray) features = NULL;
	g_autoptr(GString) out = NULL;
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.known", n_args, 0, 0, error)) == NULL)
		return FALSE;
	features = lf_captain_get_known_features(captain);
	out = g_string_new(NULL);
	append_features(out, features);
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

/* --- trade --- */

HOST(host_price)
{
	g_autofree gchar *line = NULL;
	const gchar *id;
	LfCaptain *captain;
	LfHarbour *harbour;
	gint good;
	guint64 day;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.price", n_args, 1, 2, error)) == NULL ||
	    !require_nick("lf.captain.price", LF_TYPE_SEA_GOOD, args, 0, &good, error) ||
	    !optional_harbour("lf.captain.price", args, n_args, 1, &id, error))
		return FALSE;
	harbour = id != NULL ? lf_captain_resolve_harbour(captain, id) : lf_captain_find_post(captain, 90.0);
	if (harbour == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.captain.price: no harbour");
		return FALSE;
	}
	day = lf_captain_get_day(captain);
	line = g_strdup_printf("%d,%d", lf_sea_market_get_buy_price(lf_captain_get_market(captain), harbour->id,
	                                                            (LfSeaGood)good, day),
	                       lf_sea_market_get_sell_price(lf_captain_get_market(captain), harbour->id, (LfSeaGood)good,
	                                                    day));
	lf_script_return_string(return_value, line);
	return TRUE;
}

HOST(host_buy)
{
	const gchar *harbour;
	LfCaptain *captain;
	gint good;
	guint units;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.buy", n_args, 2, 3, error)) == NULL ||
	    !require_nick("lf.captain.buy", LF_TYPE_SEA_GOOD, args, 0, &good, error) ||
	    !require_count("lf.captain.buy", args, 1, &units, error) ||
	    !optional_harbour("lf.captain.buy", args, n_args, 2, &harbour, error) ||
	    !lf_captain_buy_goods(captain, harbour, (LfSeaGood)good, units, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_sell)
{
	const gchar *harbour;
	LfCaptain *captain;
	gint good;
	guint units;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.sell", n_args, 2, 3, error)) == NULL ||
	    !require_nick("lf.captain.sell", LF_TYPE_SEA_GOOD, args, 0, &good, error) ||
	    !require_count("lf.captain.sell", args, 1, &units, error) ||
	    !optional_harbour("lf.captain.sell", args, n_args, 2, &harbour, error) ||
	    !lf_captain_sell_goods(captain, harbour, (LfSeaGood)good, units, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_hold)
{
	LfCaptain *captain;
	guint ship;
	gint good;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.hold", n_args, 1, 2, error)) == NULL ||
	    !require_count("lf.captain.hold", args, 0, &ship, error))
		return FALSE;
	if (n_args > 1) {
		if (!require_nick("lf.captain.hold", LF_TYPE_SEA_GOOD, args, 1, &good, error))
			return FALSE;
		lf_script_return_int(return_value, lf_captain_get_hold(captain, ship, (LfSeaGood)good));
		return TRUE;
	}
	lf_script_return_double(return_value, lf_captain_get_hold_mass(captain, ship));
	return TRUE;
}

HOST(host_trade_ship)
{
	const gchar *id;
	LfCaptain *captain;
	LfHarbour *harbour;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.trade_ship", n_args, 0, 1, error)) == NULL ||
	    !optional_harbour("lf.captain.trade_ship", args, n_args, 0, &id, error))
		return FALSE;
	harbour = id != NULL ? lf_captain_resolve_harbour(captain, id) : lf_captain_find_post(captain, 90.0);
	lf_script_return_int(return_value, harbour != NULL ? lf_captain_get_trade_ship(captain, harbour->id) : 0);
	return TRUE;
}

/* --- cabins --- */

HOST(host_enter_cabin)
{
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.enter_cabin", n_args, 0, 0, error)) == NULL ||
	    !lf_captain_enter_cabin(captain, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_leave_cabin)
{
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.leave_cabin", n_args, 0, 0, error)) == NULL ||
	    !lf_captain_leave_cabin(captain, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_cabin)
{
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.cabin", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_captain_get_cabin_ship(captain));
	return TRUE;
}

HOST(host_locker)
{
	LfContainer *locker;
	LfCaptain *captain;
	guint ship;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.locker", n_args, 1, 1, error)) == NULL ||
	    !require_count("lf.captain.locker", args, 0, &ship, error))
		return FALSE;
	locker = lf_captain_get_locker(captain, ship);
	lf_script_return_int(return_value, locker != NULL ? lf_item_collection_get_count(lf_container_get_items(locker)) : 0);
	return TRUE;
}

/* --- detailed ships: models and decks --- */

HOST(host_ship_model)
{
	LfCaptain *captain;
	LfMesh *mesh;
	gint klass;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.ship_model", n_args, 1, 1, error)) == NULL ||
	    !require_nick("lf.captain.ship_model", LF_TYPE_SHIP_CLASS, args, 0, &klass, error))
		return FALSE;
	mesh = lf_captain_get_ship_model(captain, (LfShipClass)klass);
	lf_script_return_string(return_value, mesh != NULL ? lf_mesh_get_source(mesh) : NULL);
	return TRUE;
}

HOST(host_decks)
{
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.decks", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_captain_get_deck_count(captain));
	return TRUE;
}

HOST(host_deck)
{
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.deck", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_captain_get_deck_ship(captain));
	return TRUE;
}

HOST(host_step_on_deck)
{
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.step_on_deck", n_args, 0, 0, error)) == NULL ||
	    !lf_captain_step_on_deck(captain, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- ocean holes --- */

HOST(host_holes)
{
	g_autoptr(GPtrArray) holes = NULL;
	g_autoptr(GString) out = NULL;
	LfCaptain *captain;
	gdouble x;
	gdouble z;
	guint i;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.holes", n_args, 0, 2, error)) == NULL ||
	    !point_or_player(captain, "lf.captain.holes", args, n_args, 0, &x, &z, error))
		return FALSE;
	holes = lf_captain_get_holes_near(captain, x, z);
	out = g_string_new(NULL);
	for (i = 0; i < holes->len; i++) {
		LfSeaFeature *hole;

		hole = (LfSeaFeature *)g_ptr_array_index(holes, i);
		g_string_append_printf(out, "%s%s\t%.1f\t%.1f\t%d\t%d\t%.1f", i > 0 ? "\n" : "", hole->id, hole->world_x,
		                       hole->world_z, hole->region, hole->location, hole->depth);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_dive)
{
	g_autoptr(LfSeaFeature) hole = NULL;
	const gchar *id;
	LfCaptain *captain;
	LfSeabed *seabed;
	gint x;
	gint y;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.dive", n_args, 1, 1, error)) == NULL ||
	    (id = lf_script_require_string("lf.captain.dive", args, 0, error)) == NULL)
		return FALSE;
	seabed = lf_sea_get_seabed(lf_captain_get_sea(captain));
	if (seabed != NULL && sscanf(id, "hole:%d,%d", &x, &y) == 2)
		hole = lf_sea_chart_feature_at_pixel(seabed, x, y);
	if (hole == NULL || strcmp(hole->id, id) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.captain.dive: no hole \"%s\"", id);
		return FALSE;
	}
	if (!lf_captain_dive_hole(captain, hole, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_flooded)
{
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.flooded", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_captain_is_flooded(captain));
	return TRUE;
}

/* --- the Eltheric Ocean --- */

HOST(host_ocean)
{
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.ocean", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_captain_in_open_ocean(captain));
	return TRUE;
}

HOST(host_islands)
{
	g_autoptr(GPtrArray) islands = NULL;
	g_autoptr(GString) out = NULL;
	LfCaptain *captain;
	gdouble metres;
	gdouble x;
	gdouble z;
	guint i;

	(void)scripting;
	if ((captain = require_captain(user_data, "lf.captain.islands", n_args, 0, 3, error)) == NULL ||
	    !point_or_player(captain, "lf.captain.islands", args, MIN(n_args, 2u), 0, &x, &z, error))
		return FALSE;
	metres = 3000.0;
	if (n_args > 2 && !lf_script_require_number("lf.captain.islands", args, 2, &metres, error))
		return FALSE;
	islands = lf_eltheric_get_islands_near(x, z, metres);
	out = g_string_new(NULL);
	for (i = 0; i < islands->len; i++) {
		LfSeaIsland *island;

		island = (LfSeaIsland *)g_ptr_array_index(islands, i);
		g_string_append_printf(out, "%s%s\t%s\t%.1f\t%.1f\t%.1f\t%.1f\t%s", i > 0 ? "\n" : "", island->id,
		                       lf_enum_to_nick(LF_TYPE_SEA_ISLAND_KIND, (gint)island->kind), island->world_x,
		                       island->world_z, island->radius, island->height, island->name);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_visited)
{
	g_auto(GStrv) islands = NULL;
	g_autofree gchar *text = NULL;
	LfCaptain *captain;

	(void)scripting;
	(void)args;
	if ((captain = require_captain(user_data, "lf.captain.visited", n_args, 0, 0, error)) == NULL)
		return FALSE;
	islands = lf_captain_get_visited_islands(captain);
	text = g_strjoinv(",", islands);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* --- the window --- */

HOST(host_open)
{
	const gchar *harbour;
	LfUiManager *ui;

	(void)scripting;
	if (!lf_script_check_arity("lf.captain.open", n_args, 0, 1, error) ||
	    !optional_harbour("lf.captain.open", args, n_args, 0, &harbour, error) ||
	    (ui = require_ui(user_data, "lf.captain.open", error)) == NULL ||
	    !lf_ui_harbourmaster_window_open(ui, harbour, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_window_take)
{
	LfUiManager *ui;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.captain.window_take", n_args, 1, 1, error) ||
	    !require_count("lf.captain.window_take", args, 0, &index, error) ||
	    (ui = require_ui(user_data, "lf.captain.window_take", error)) == NULL ||
	    !lf_ui_harbourmaster_window_take(ui, index, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_window_lines)
{
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *text = NULL;
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.captain.window_lines", n_args, 0, 0, error) ||
	    (ui = require_ui(user_data, "lf.captain.window_lines", error)) == NULL)
		return FALSE;
	lines = lf_ui_harbourmaster_window_get_lines(ui);
	if (lines != NULL) {
		text = g_strjoinv("\n", lines);
		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

const LfHostFunction lf_script_api_captain_functions[] = {
	{ "lf_captain_enabled", host_enabled },
	{ "lf_captain_post", host_post },
	{ "lf_captain_go_to_post", host_go_to_post },
	{ "lf_captain_offers", host_offers },
	{ "lf_captain_take", host_take },
	{ "lf_captain_board", host_board },
	{ "lf_captain_accept", host_accept },
	{ "lf_captain_contracts", host_contracts },
	{ "lf_captain_contract", host_contract },
	{ "lf_captain_abandon", host_abandon },
	{ "lf_captain_objective", host_objective },
	{ "lf_captain_ship_attacked", host_ship_attacked },
	{ "lf_captain_ship_sunk", host_ship_sunk },
	{ "lf_captain_judge", host_judge },
	{ "lf_captain_letters", host_letters },
	{ "lf_captain_letter_price", host_letter_price },
	{ "lf_captain_grant_letter", host_grant_letter },
	{ "lf_captain_revoke_letter", host_revoke_letter },
	{ "lf_captain_chart_area", host_chart_area },
	{ "lf_captain_charts", host_charts },
	{ "lf_captain_reveal_chart", host_reveal_chart },
	{ "lf_captain_features", host_features },
	{ "lf_captain_known", host_known },
	{ "lf_captain_price", host_price },
	{ "lf_captain_buy", host_buy },
	{ "lf_captain_sell", host_sell },
	{ "lf_captain_hold", host_hold },
	{ "lf_captain_trade_ship", host_trade_ship },
	{ "lf_captain_enter_cabin", host_enter_cabin },
	{ "lf_captain_leave_cabin", host_leave_cabin },
	{ "lf_captain_cabin", host_cabin },
	{ "lf_captain_locker", host_locker },
	{ "lf_captain_ship_model", host_ship_model },
	{ "lf_captain_decks", host_decks },
	{ "lf_captain_deck", host_deck },
	{ "lf_captain_step_on_deck", host_step_on_deck },
	{ "lf_captain_holes", host_holes },
	{ "lf_captain_dive", host_dive },
	{ "lf_captain_flooded", host_flooded },
	{ "lf_captain_ocean", host_ocean },
	{ "lf_captain_islands", host_islands },
	{ "lf_captain_visited", host_visited },
	{ "lf_captain_open", host_open },
	{ "lf_captain_window_take", host_window_take },
	{ "lf_captain_window_lines", host_window_lines },
	{ NULL, NULL }
};
