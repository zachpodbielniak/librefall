/*
 * lf-script-api-finder.c - lf.finder: the group finder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  Scripts read what the server last said of the
 * player's queue, proposal and instance, and send the same requests as
 * /finder and the finder window; every decision stays the server's.
 * Without the "online" feature, or offline, reads answer "nothing" and
 * requests FALSE.  See docs/mods/scripting-api.org and
 * docs/online/finder.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "online/lf-feature-online-private.h"
#include "online/lf-finder-game-private.h"

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the feature client's finder view, NULL when the feature is off */
static LfOnlineFinder *
finder_of(gpointer user_data)
{
	LfScriptApi *self;
	LfOnlineClient *client;

	self = LF_SCRIPT_API(user_data);
	if (self->session == NULL)
		return NULL;
	client = (LfOnlineClient *)g_object_get_data(G_OBJECT(self->session),
	                                             LF_FEATURE_ONLINE_CLIENT_KEY);
	return client != NULL ? lf_online_finder_get_for_client(client) : NULL;
}

/* the game's side (entering, quests), NULL when the feature is off */
static LfFinderGame *
game_of(gpointer user_data)
{
	LfScriptApi *self;

	self = LF_SCRIPT_API(user_data);
	if (self->session == NULL)
		return NULL;
	return (LfFinderGame *)g_object_get_data(G_OBJECT(self->session), LF_FINDER_GAME_KEY);
}

static LfUiManager *
ui_of(gpointer user_data)
{
	LfScriptApi *self;

	self = LF_SCRIPT_API(user_data);
	return self->game != NULL ? lf_game_get_ui(self->game) : NULL;
}

/* a request without arguments: leave, accept, decline, quit */
static gboolean
simple(
	const gchar      *name,
	LfFinderCommand   command,
	guint             n_args,
	GValue           *return_value,
	gpointer          user_data,
	GError          **error
){
	LfOnlineFinder *finder;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	lf_script_return_boolean(return_value, finder != NULL &&
	                         lf_online_finder_request(finder, command, LF_FINDER_KIND_DUNGEON, 0, 0, 0, 0, NULL));
	return TRUE;
}

/* lf.finder.status() -> "idle" | "queued" | "proposed" | "instance" ("" without online) */
HOST(host_finder_status)
{
	LfOnlineFinder *finder;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.status", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	lf_script_return_string(return_value, finder != NULL
	                        ? lf_enum_to_nick(LF_TYPE_FINDER_STATUS, (gint)lf_online_finder_get_status(finder))
	                        : "");
	return TRUE;
}

/* lf.finder.activity() -> the activity's name, "" when idle */
HOST(host_finder_activity)
{
	LfOnlineFinder *finder;
	const gchar *name;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.activity", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	name = finder != NULL ? lf_online_finder_get_activity(finder, NULL, NULL, NULL, NULL) : NULL;
	lf_script_return_string(return_value, name != NULL ? name : "");
	return TRUE;
}

/* lf.finder.kind() -> "dungeon" | "delve" | "raid" ("" when idle) */
HOST(host_finder_kind)
{
	LfOnlineFinder *finder;
	LfFinderKind kind;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.kind", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	if (finder == NULL || lf_online_finder_get_activity(finder, &kind, NULL, NULL, NULL) == NULL) {
		lf_script_return_string(return_value, "");
		return TRUE;
	}
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_FINDER_KIND, (gint)kind));
	return TRUE;
}

/* lf.finder.place() -> "x,y" of the activity ("" when idle) */
HOST(host_finder_place)
{
	g_autofree gchar *text = NULL;
	LfOnlineFinder *finder;
	gint x;
	gint y;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.place", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	if (finder != NULL && lf_online_finder_get_activity(finder, NULL, &x, &y, NULL) != NULL)
		text = g_strdup_printf("%d,%d", x, y);
	lf_script_return_string(return_value, text != NULL ? text : "");
	return TRUE;
}

/* lf.finder.tier() -> the delve tier (0: none) */
HOST(host_finder_tier)
{
	LfOnlineFinder *finder;
	guint tier;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.tier", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	tier = 0;
	if (finder != NULL)
		lf_online_finder_get_activity(finder, NULL, NULL, NULL, &tier);
	lf_script_return_int(return_value, (gint64)tier);
	return TRUE;
}

/* lf.finder.queue(kind, x, y[, tier[, roles]]) -> whether the request was sent */
HOST(host_finder_queue)
{
	LfOnlineFinder *finder;
	const gchar *kind_name;
	const gchar *roles_text;
	gdouble x;
	gdouble y;
	gdouble tier;
	guint roles;
	gint kind;

	(void)scripting;
	if (!lf_script_check_arity("lf.finder.queue", n_args, 3, 5, error))
		return FALSE;
	kind_name = lf_script_require_string("lf.finder.queue", args, 0, error);
	if (kind_name == NULL || !lf_script_require_number("lf.finder.queue", args, 1, &x, error) ||
	    !lf_script_require_number("lf.finder.queue", args, 2, &y, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_FINDER_KIND, kind_name, &kind)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.finder.queue: dungeon, delve or raid");
		return FALSE;
	}
	tier = kind == LF_FINDER_KIND_DELVE ? 1.0 : 0.0;
	if (n_args > 3 && !lf_script_require_number("lf.finder.queue", args, 3, &tier, error))
		return FALSE;
	roles = LF_FINDER_ROLES_ALL;
	if (n_args > 4) {
		roles_text = lf_script_require_string("lf.finder.queue", args, 4, error);
		if (roles_text == NULL)
			return FALSE;
		if (!lf_finder_roles_from_string(roles_text, &roles) || roles == 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    "lf.finder.queue: roles are tank, healer and damage");
			return FALSE;
		}
	}
	finder = finder_of(user_data);
	lf_script_return_boolean(return_value, finder != NULL && x >= 0.0 && y >= 0.0 && tier >= 0.0 &&
	                         x < (gdouble)LF_WORLD_MAP_WIDTH && y < (gdouble)LF_WORLD_MAP_HEIGHT &&
	                         tier <= (gdouble)LF_FINDER_DELVE_TIERS &&
	                         lf_online_finder_request(finder, LF_FINDER_COMMAND_QUEUE, (LfFinderKind)kind, (gint)x,
	                                                  (gint)y, (guint)tier, roles, NULL));
	return TRUE;
}

HOST(host_finder_leave)
{
	(void)scripting;
	(void)args;
	return simple("lf.finder.leave", LF_FINDER_COMMAND_LEAVE, n_args, return_value, user_data, error);
}

HOST(host_finder_accept)
{
	(void)scripting;
	(void)args;
	return simple("lf.finder.accept", LF_FINDER_COMMAND_ACCEPT, n_args, return_value, user_data, error);
}

HOST(host_finder_decline)
{
	(void)scripting;
	(void)args;
	return simple("lf.finder.decline", LF_FINDER_COMMAND_DECLINE, n_args, return_value, user_data, error);
}

HOST(host_finder_quit)
{
	(void)scripting;
	(void)args;
	return simple("lf.finder.quit", LF_FINDER_COMMAND_QUIT, n_args, return_value, user_data, error);
}

/* lf.finder.roles() -> the roles the server holds for the player ("tank healer") */
HOST(host_finder_roles)
{
	g_autofree gchar *text = NULL;
	LfOnlineFinder *finder;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.roles", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	text = lf_finder_roles_to_string(finder != NULL ? lf_online_finder_get_roles(finder) : 0);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.finder.set_roles(text) -> whether the role swap was sent */
HOST(host_finder_set_roles)
{
	LfOnlineFinder *finder;
	const gchar *text;
	guint roles;

	(void)scripting;
	if (!lf_script_check_arity("lf.finder.set_roles", n_args, 1, 1, error))
		return FALSE;
	text = lf_script_require_string("lf.finder.set_roles", args, 0, error);
	if (text == NULL)
		return FALSE;
	if (!lf_finder_roles_from_string(text, &roles) || roles == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "lf.finder.set_roles: tank, healer and damage");
		return FALSE;
	}
	finder = finder_of(user_data);
	if (ui_of(user_data) != NULL)
		lf_ui_finder_window_set_roles(ui_of(user_data), roles);
	lf_script_return_boolean(return_value, finder != NULL &&
	                         lf_online_finder_request(finder, LF_FINDER_COMMAND_ROLES, LF_FINDER_KIND_DUNGEON, 0, 0,
	                                                  0, roles, NULL));
	return TRUE;
}

/* lf.finder.role() -> the player's role in the proposal or instance ("" when idle) */
HOST(host_finder_role)
{
	LfOnlineFinder *finder;
	LfFinderStatus status;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.role", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	status = finder != NULL ? lf_online_finder_get_status(finder) : LF_FINDER_STATUS_IDLE;
	lf_script_return_string(return_value, status == LF_FINDER_STATUS_PROPOSED || status == LF_FINDER_STATUS_INSTANCE
	                        ? lf_enum_to_nick(LF_TYPE_BOT_ROLE, lf_online_finder_get_role(finder)) : "");
	return TRUE;
}

/* lf.finder.wait() -> seconds queued; lf.finder.queued() -> accounts in that queue */
HOST(host_finder_wait)
{
	LfOnlineFinder *finder;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.wait", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	lf_script_return_int(return_value, finder != NULL ? lf_online_finder_get_wait(finder, NULL) : 0);
	return TRUE;
}

HOST(host_finder_queued)
{
	LfOnlineFinder *finder;
	guint queued;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.queued", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	queued = 0;
	if (finder != NULL)
		lf_online_finder_get_wait(finder, &queued);
	lf_script_return_int(return_value, (gint64)queued);
	return TRUE;
}

/* lf.finder.members() -> "account:role:state[:bot],..." of the proposal or instance */
HOST(host_finder_members)
{
	g_autoptr(GString) text = NULL;
	LfOnlineFinder *finder;
	GVariantIter iter;
	const gchar *account;
	const gchar *display;
	guint8 role;
	guint8 state;
	gboolean bot;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.members", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	text = g_string_new(NULL);
	if (finder != NULL) {
		g_variant_iter_init(&iter, lf_online_finder_get_members(finder));
		while (g_variant_iter_next(&iter, "(&s&syyb)", &account, &display, &role, &state, &bot)) {
			(void)display;
			if (text->len > 0)
				g_string_append_c(text, ',');
			g_string_append_printf(text, "%s:%s:%s%s", account, lf_enum_to_nick(LF_TYPE_BOT_ROLE, role),
			                       lf_enum_to_nick(LF_TYPE_FINDER_MEMBER_STATE, state), bot ? ":bot" : "");
		}
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.finder.instance() -> the instance's room key ("" for none) */
HOST(host_finder_instance)
{
	LfOnlineFinder *finder;
	const gchar *room;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.instance", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	room = NULL;
	if (finder != NULL)
		lf_online_finder_get_instance(finder, &room);
	lf_script_return_string(return_value, room != NULL ? room : "");
	return TRUE;
}

/* lf.finder.progress() -> foes slain; objective() -> foes to slay; completed() */
HOST(host_finder_progress)
{
	LfOnlineFinder *finder;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.progress", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	lf_script_return_int(return_value, finder != NULL ? lf_online_finder_get_progress(finder, NULL, NULL) : 0);
	return TRUE;
}

HOST(host_finder_objective)
{
	LfOnlineFinder *finder;
	guint objective;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.objective", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	objective = 0;
	if (finder != NULL)
		lf_online_finder_get_progress(finder, &objective, NULL);
	lf_script_return_int(return_value, (gint64)objective);
	return TRUE;
}

HOST(host_finder_completed)
{
	LfOnlineFinder *finder;
	gboolean completed;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.completed", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	completed = FALSE;
	if (finder != NULL)
		lf_online_finder_get_progress(finder, NULL, &completed);
	lf_script_return_boolean(return_value, completed);
	return TRUE;
}

/* lf.finder.enter() -> whether the player went into the instance */
HOST(host_finder_enter)
{
	g_autoptr(GError) local = NULL;
	LfFinderGame *game;
	gboolean ok;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.enter", n_args, 0, 0, error))
		return FALSE;
	game = game_of(user_data);
	ok = game != NULL && lf_finder_game_enter(game, &local);
	if (local != NULL)
		g_message("lf.finder.enter: %s", local->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

/* lf.finder.share(quest) -> whether the offer was sent to the group */
HOST(host_finder_share)
{
	LfOnlineFinder *finder;
	const gchar *quest;

	(void)scripting;
	if (!lf_script_check_arity("lf.finder.share", n_args, 1, 1, error))
		return FALSE;
	quest = lf_script_require_string("lf.finder.share", args, 0, error);
	if (quest == NULL)
		return FALSE;
	finder = finder_of(user_data);
	lf_script_return_boolean(return_value, finder != NULL &&
	                         lf_online_finder_request(finder, LF_FINDER_COMMAND_SHARE, LF_FINDER_KIND_DUNGEON, 0, 0,
	                                                  0, 0, quest));
	return TRUE;
}

/* lf.finder.take(quest) -> whether the shared quest started here */
HOST(host_finder_take)
{
	g_autoptr(GError) local = NULL;
	LfFinderGame *game;
	const gchar *quest;
	gboolean ok;

	(void)scripting;
	if (!lf_script_check_arity("lf.finder.take", n_args, 1, 1, error))
		return FALSE;
	quest = lf_script_require_string("lf.finder.take", args, 0, error);
	if (quest == NULL)
		return FALSE;
	game = game_of(user_data);
	ok = game != NULL && lf_finder_game_take_quest(game, quest, &local);
	if (local != NULL)
		g_message("lf.finder.take: %s", local->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

/* lf.finder.offers() -> "sharer:quest,..." of the quests offered */
HOST(host_finder_offers)
{
	g_autoptr(GString) text = NULL;
	LfOnlineFinder *finder;
	GVariantIter iter;
	const gchar *from;
	const gchar *quest;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.offers", n_args, 0, 0, error))
		return FALSE;
	finder = finder_of(user_data);
	text = g_string_new(NULL);
	if (finder != NULL) {
		g_variant_iter_init(&iter, lf_online_finder_get_offers(finder));
		while (g_variant_iter_next(&iter, "(&s&s)", &from, &quest)) {
			if (text->len > 0)
				g_string_append_c(text, ',');
			g_string_append_printf(text, "%s:%s", from, quest);
		}
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.finder.open_window() -> whether the finder window is open */
HOST(host_finder_open_window)
{
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.finder.open_window", n_args, 0, 0, error))
		return FALSE;
	ui = ui_of(user_data);
	lf_script_return_boolean(return_value, ui != NULL && lf_ui_finder_window_open(ui));
	return TRUE;
}

/* lf.finder.click(part) -> whether a shown button of the window was clicked */
HOST(host_finder_click)
{
	LfUiManager *ui;
	const gchar *part;

	(void)scripting;
	if (!lf_script_check_arity("lf.finder.click", n_args, 1, 1, error))
		return FALSE;
	part = lf_script_require_string("lf.finder.click", args, 0, error);
	if (part == NULL)
		return FALSE;
	ui = ui_of(user_data);
	lf_script_return_boolean(return_value, ui != NULL && lf_ui_finder_window_click(ui, part));
	return TRUE;
}

const LfHostFunction lf_script_api_finder_functions[] = {
	{ "lf_finder_status", host_finder_status },
	{ "lf_finder_activity", host_finder_activity },
	{ "lf_finder_kind", host_finder_kind },
	{ "lf_finder_place", host_finder_place },
	{ "lf_finder_tier", host_finder_tier },
	{ "lf_finder_queue", host_finder_queue },
	{ "lf_finder_leave", host_finder_leave },
	{ "lf_finder_accept", host_finder_accept },
	{ "lf_finder_decline", host_finder_decline },
	{ "lf_finder_quit", host_finder_quit },
	{ "lf_finder_roles", host_finder_roles },
	{ "lf_finder_set_roles", host_finder_set_roles },
	{ "lf_finder_role", host_finder_role },
	{ "lf_finder_wait", host_finder_wait },
	{ "lf_finder_queued", host_finder_queued },
	{ "lf_finder_members", host_finder_members },
	{ "lf_finder_instance", host_finder_instance },
	{ "lf_finder_progress", host_finder_progress },
	{ "lf_finder_objective", host_finder_objective },
	{ "lf_finder_completed", host_finder_completed },
	{ "lf_finder_enter", host_finder_enter },
	{ "lf_finder_share", host_finder_share },
	{ "lf_finder_take", host_finder_take },
	{ "lf_finder_offers", host_finder_offers },
	{ "lf_finder_open_window", host_finder_open_window },
	{ "lf_finder_click", host_finder_click },
	{ NULL, NULL }
};
