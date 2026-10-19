/*
 * lf-script-api-crafting.c - lf.crafting: online professions and
 * crafting orders
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.2.  Scripts reach the realm's professions through the
 * session's #LfOnlineCrafting (left by the "online" feature).  Every
 * request is answered by the server later: the functions return the
 * request id (0 when it could not be sent); what the server said last
 * (the state, the board, the writs, a line) is read back with the
 * getters.  Without the feature everything reports "disabled", 0 or -1.
 * See docs/mods/scripting-api.org and docs/online/crafting.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "online/lf-feature-online-private.h"

static LfOnlineCrafting *
crafting_end(LfScriptApi *self)
{
	if (self->session == NULL)
		return NULL;
	return (LfOnlineCrafting *)g_object_get_data(G_OBJECT(self->session), LF_FEATURE_ONLINE_CRAFTING_KEY);
}

static LfUiManager *
crafting_ui(LfScriptApi *self)
{
	return self->game != NULL ? lf_game_get_ui(self->game) : NULL;
}

static void
return_int(
	GValue *return_value,
	gint64  value
){
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, value);
}

static void
return_bool(
	GValue   *return_value,
	gboolean  value
){
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, value);
}

static void
return_string(
	GValue      *return_value,
	const gchar *value
){
	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, value != NULL ? value : "");
}

/* lf.crafting.state() -> "disabled" | the client's state nick */
static gboolean
host_crafting_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineCrafting *crafting;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.crafting.state", n_args, 0, 0, error))
		return FALSE;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	return_string(return_value, crafting != NULL
	              ? lf_enum_to_nick(LF_TYPE_ONLINE_STATE,
	                                (gint)lf_online_client_get_state(lf_online_crafting_get_client(crafting)))
	              : "disabled");
	return TRUE;
}

/*
 * lf.crafting.request(action[, key, value[, grade]]) -> request id: any
 * request but deposit and withdraw by its nick ("state", "learn",
 * "gather", "craft", "board", "claim", "fulfil", "writs", "writ", ...);
 * the one argument as key and value, a timing grade for craft, fulfil
 * and writ, an intent made here where the request carries one
 */
static gboolean
host_crafting_request(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineCrafting *crafting;
	const gchar *nick;
	const gchar *key;
	const gchar *value;
	gint action;
	gint grade;

	(void)scripting;
	if (!lf_script_check_arity("lf.crafting.request", n_args, 1, 4, error))
		return FALSE;
	nick = lf_script_require_string("lf.crafting.request", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_CRAFT_ACTION, nick, &action) || action == LF_CRAFT_ACTION_NOTIFY ||
	    action == LF_CRAFT_ACTION_RESOLVE || action == LF_CRAFT_ACTION_DEPOSIT ||
	    action == LF_CRAFT_ACTION_WITHDRAW) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.crafting.request: unknown request \"%s\"", nick);
		return FALSE;
	}
	key = NULL;
	value = NULL;
	if (n_args > 1) {
		key = lf_script_require_string("lf.crafting.request", args, 1, error);
		if (key == NULL)
			return FALSE;
		if (n_args < 3) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.crafting.request: %s needs a value", key);
			return FALSE;
		}
		value = lf_script_require_string("lf.crafting.request", args, 2, error);
		if (value == NULL)
			return FALSE;
	}
	if (!lf_script_optional_nick("lf.crafting.request", LF_TYPE_TIMING_GRADE, args, n_args, 3,
	                             LF_TIMING_GRADE_GOOD, &grade, error))
		return FALSE;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	return_int(return_value, crafting != NULL
	           ? (gint64)lf_online_crafting_simple(crafting, (LfCraftAction)action, key, value, grade) : 0);
	return TRUE;
}

/* lf.crafting.post(recipe, fee[, hours[, crafter]]) -> request id */
static gboolean
host_crafting_post(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineCrafting *crafting;
	const gchar *recipe;
	const gchar *crafter;
	gdouble fee;
	gdouble hours;

	(void)scripting;
	if (!lf_script_check_arity("lf.crafting.post", n_args, 2, 4, error))
		return FALSE;
	recipe = lf_script_require_string("lf.crafting.post", args, 0, error);
	if (recipe == NULL || !lf_script_require_number("lf.crafting.post", args, 1, &fee, error))
		return FALSE;
	hours = 24.0;
	if (n_args > 2 && !lf_script_require_number("lf.crafting.post", args, 2, &hours, error))
		return FALSE;
	crafter = NULL;
	if (n_args > 3 && (crafter = lf_script_require_string("lf.crafting.post", args, 3, error)) == NULL)
		return FALSE;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	return_int(return_value, crafting != NULL && fee >= 0.0 && hours >= 1.0 &&
	           hours <= (gdouble)LF_CRAFT_MAX_DURATION_HOURS
	           ? (gint64)lf_online_crafting_post(crafting, recipe, (gint64)fee, (guint)hours, crafter, NULL) : 0);
	return TRUE;
}

/* lf.crafting.deposit(material, tier, count) / withdraw(...) -> request id */
static gboolean
material_move(
	const gchar   *name,
	gboolean       deposit,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineCrafting *crafting;
	const gchar *material;
	const gchar *nick;
	gdouble count;
	gint tier;
	guint64 request;

	if (!lf_script_check_arity(name, n_args, 3, 3, error))
		return FALSE;
	material = lf_script_require_string(name, args, 0, error);
	if (material == NULL || (nick = lf_script_require_string(name, args, 1, error)) == NULL ||
	    !lf_script_require_number(name, args, 2, &count, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &tier)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no tier \"%s\"", name, nick);
		return FALSE;
	}
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	request = 0;
	if (crafting != NULL && count >= 1.0 && count <= 1e9)
		request = deposit ? lf_online_crafting_deposit(crafting, material, (LfItemTier)tier, (gint64)count, NULL)
		                  : lf_online_crafting_withdraw(crafting, material, (LfItemTier)tier, (gint64)count);
	return_int(return_value, (gint64)request);
	return TRUE;
}

static gboolean
host_crafting_deposit(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return material_move("lf.crafting.deposit", TRUE, n_args, args, return_value, user_data, error);
}

static gboolean
host_crafting_withdraw(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return material_move("lf.crafting.withdraw", FALSE, n_args, args, return_value, user_data, error);
}

/* lf.crafting.import() -> the request id of the once-only import of the
 * session's professions and materials bag (M18 integration), 0 offline
 * or without professions */
static gboolean
host_crafting_import(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfOnlineCrafting *crafting;
	LfProfessions *professions;
	guint64 request;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.crafting.import", n_args, 0, 0, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	crafting = crafting_end(self);
	professions = self->session != NULL ? lf_professions_get_for_session(self->session) : NULL;
	request = crafting != NULL && professions != NULL ? lf_online_crafting_import(crafting, professions) : 0;
	return_int(return_value, (gint64)request);
	return TRUE;
}

/* lf.crafting.pending() -> material moves still unanswered */
static gboolean
host_crafting_pending(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineCrafting *crafting;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.crafting.pending", n_args, 0, 0, error))
		return FALSE;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	return_int(return_value, crafting != NULL ? (gint64)lf_online_crafting_get_pending_count(crafting) : 0);
	return TRUE;
}

/* lf.crafting.text() -> the last line the server said */
static gboolean
host_crafting_text(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineCrafting *crafting;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.crafting.text", n_args, 0, 0, error))
		return FALSE;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	return_string(return_value, crafting != NULL ? lf_online_crafting_get_last_text(crafting) : NULL);
	return TRUE;
}

/* lf.crafting.skill(profession) -> the realm skill last reported, -1 unknown */
static gboolean
host_crafting_skill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GVariant) known = NULL;
	LfOnlineCrafting *crafting;
	const gchar *profession;
	GVariantIter iter;
	GVariant *entry;
	gint64 skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.crafting.skill", n_args, 1, 1, error) ||
	    (profession = lf_script_require_string("lf.crafting.skill", args, 0, error)) == NULL)
		return FALSE;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	skill = -1;
	if (crafting != NULL && lf_online_crafting_get_state(crafting) != NULL)
		known = g_variant_lookup_value(lf_online_crafting_get_state(crafting), "known", G_VARIANT_TYPE("aa{sv}"));
	if (known != NULL) {
		g_variant_iter_init(&iter, known);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			const gchar *id;
			guint32 value;

			if (g_variant_lookup(entry, "id", "&s", &id) && g_strcmp0(id, profession) == 0 &&
			    g_variant_lookup(entry, "skill", "u", &value))
				skill = value;
			g_variant_unref(entry);
		}
	}
	return_int(return_value, skill);
	return TRUE;
}

/* lf.crafting.materials(material, tier) -> realm units last reported */
static gboolean
host_crafting_materials(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GVariant) bag = NULL;
	LfOnlineCrafting *crafting;
	const gchar *material;
	const gchar *tier;
	GVariantIter iter;
	GVariant *entry;
	gint64 total;

	(void)scripting;
	if (!lf_script_check_arity("lf.crafting.materials", n_args, 2, 2, error) ||
	    (material = lf_script_require_string("lf.crafting.materials", args, 0, error)) == NULL ||
	    (tier = lf_script_require_string("lf.crafting.materials", args, 1, error)) == NULL)
		return FALSE;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	total = 0;
	if (crafting != NULL && lf_online_crafting_get_state(crafting) != NULL)
		bag = g_variant_lookup_value(lf_online_crafting_get_state(crafting), "bag", G_VARIANT_TYPE("aa{sv}"));
	if (bag != NULL) {
		g_variant_iter_init(&iter, bag);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			const gchar *m;
			const gchar *t;
			gint64 count;

			if (g_variant_lookup(entry, "material", "&s", &m) && g_variant_lookup(entry, "tier", "&s", &t) &&
			    g_strcmp0(m, material) == 0 && g_strcmp0(t, tier) == 0 &&
			    g_variant_lookup(entry, "count", "x", &count))
				total = count;
			g_variant_unref(entry);
		}
	}
	return_int(return_value, total);
	return TRUE;
}

/* the id under @key of entry @index (1-based) of a list, or "" */
static gboolean
list_id(
	const gchar   *name,
	GVariant      *list,
	const gchar   *key,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	GError       **error
){
	const gchar *id;
	gdouble index;

	if (!lf_script_check_arity(name, n_args, 0, 1, error))
		return FALSE;
	if (n_args == 0) {
		return_int(return_value, list != NULL ? (gint64)g_variant_n_children(list) : 0);
		return TRUE;
	}
	if (!lf_script_require_number(name, args, 0, &index, error))
		return FALSE;
	id = NULL;
	if (list != NULL && index >= 1.0 && index <= (gdouble)g_variant_n_children(list)) {
		g_autoptr(GVariant) entry = g_variant_get_child_value(list, (gsize)index - 1);

		if (!g_variant_lookup(entry, key, "&s", &id))
			id = NULL;
		return_string(return_value, id);
		return TRUE;
	}
	return_string(return_value, NULL);
	return TRUE;
}

/* lf.crafting.orders([i]) -> the last board's size, or order i's id */
static gboolean
host_crafting_orders(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineCrafting *crafting;

	(void)scripting;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	return list_id("lf.crafting.orders", crafting != NULL ? lf_online_crafting_get_board(crafting) : NULL,
	               "order", n_args, args, return_value, error);
}

/* lf.crafting.writs([i]) -> the last writs' count, or writ i's id */
static gboolean
host_crafting_writs(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineCrafting *crafting;

	(void)scripting;
	crafting = crafting_end(LF_SCRIPT_API(user_data));
	return list_id("lf.crafting.writs", crafting != NULL ? lf_online_crafting_get_writs(crafting) : NULL,
	               "writ", n_args, args, return_value, error);
}

/* lf.crafting.open() -> whether the notice board opened */
static gboolean
host_crafting_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.crafting.open", n_args, 0, 0, error))
		return FALSE;
	ui = crafting_ui(LF_SCRIPT_API(user_data));
	return_bool(return_value, ui != NULL && lf_ui_crafting_window_open(ui));
	return TRUE;
}

/* lf.crafting.click(part) -> whether a shown button was clicked */
static gboolean
host_crafting_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *part;

	(void)scripting;
	if (!lf_script_check_arity("lf.crafting.click", n_args, 1, 1, error) ||
	    (part = lf_script_require_string("lf.crafting.click", args, 0, error)) == NULL)
		return FALSE;
	ui = crafting_ui(LF_SCRIPT_API(user_data));
	return_bool(return_value, ui != NULL && lf_ui_crafting_window_click(ui, part));
	return TRUE;
}

/* lf.crafting.row(n) -> the text of row n (0-based), "" when empty */
static gboolean
host_crafting_row(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gdouble row;

	(void)scripting;
	if (!lf_script_check_arity("lf.crafting.row", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.crafting.row", args, 0, &row, error))
		return FALSE;
	ui = crafting_ui(LF_SCRIPT_API(user_data));
	return_string(return_value, ui != NULL && row >= 0.0 && row < (gdouble)LF_UI_CRAFTING_WINDOW_ROWS
	              ? lf_ui_crafting_window_get_row(ui, (guint)row) : NULL);
	return TRUE;
}

/* lf.crafting.status() -> the window's status line */
static gboolean
host_crafting_status(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.crafting.status", n_args, 0, 0, error))
		return FALSE;
	ui = crafting_ui(LF_SCRIPT_API(user_data));
	return_string(return_value, ui != NULL ? lf_ui_crafting_window_get_status(ui) : NULL);
	return TRUE;
}

const LfHostFunction lf_script_api_crafting_functions[] = {
	{ "lf_crafting_state", host_crafting_state },
	{ "lf_crafting_request", host_crafting_request },
	{ "lf_crafting_post", host_crafting_post },
	{ "lf_crafting_deposit", host_crafting_deposit },
	{ "lf_crafting_withdraw", host_crafting_withdraw },
	{ "lf_crafting_pending", host_crafting_pending },
	{ "lf_crafting_text", host_crafting_text },
	{ "lf_crafting_skill", host_crafting_skill },
	{ "lf_crafting_materials", host_crafting_materials },
	{ "lf_crafting_orders", host_crafting_orders },
	{ "lf_crafting_writs", host_crafting_writs },
	{ "lf_crafting_open", host_crafting_open },
	{ "lf_crafting_click", host_crafting_click },
	{ "lf_crafting_row", host_crafting_row },
	{ "lf_crafting_status", host_crafting_status },
	{ "lf_crafting_import", host_crafting_import },
	{ NULL, NULL }
};
