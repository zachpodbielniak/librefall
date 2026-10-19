/*
 * lf-script-api-online.c - lf.online: the online feature's state and
 *                          window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Scripts see whether the game is online, where, as
 * whom, and can open and click the online window (window tests).  The
 * client belongs to the "online" feature; without it every function
 * reports "disabled" or FALSE.  Credentials never pass through scripts.
 * U16.2 adds the presence: lf.online.chat (a typed line or command),
 * chat_log, roster, friends, open_chat, open_roster, chat_click and
 * roster_click.  Lists come back as one line per entry.
 * See docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "online/lf-feature-online-private.h"

/*
 * The environment variable lf.online.log_in() reads an account's password
 * from (the gaps unit): the window runner's live realm sets it, so
 * scripts never carry credentials (docs/mods/scripting-api.org).
 */
#define LF_ONLINE_PASSWORD_ENV "LIBREFALL_ONLINE_PASSWORD"

/* the feature's client, NULL when the feature is off */
static LfOnlineClient *
online_client(LfScriptApi *self)
{
	if (self->session == NULL)
		return NULL;
	return (LfOnlineClient *)g_object_get_data(G_OBJECT(self->session),
	                                           LF_FEATURE_ONLINE_CLIENT_KEY);
}

static LfUiManager *
online_ui(LfScriptApi *self)
{
	return self->game != NULL ? lf_game_get_ui(self->game) : NULL;
}

/* lf.online.state() -> "disabled" | "offline" | "connecting" | ... */
static gboolean
host_online_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineClient *client;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.state", n_args, 0, 0, error))
		return FALSE;
	client = online_client(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, client != NULL
	                   ? lf_enum_to_nick(LF_TYPE_ONLINE_STATE, (gint)lf_online_client_get_state(client))
	                   : "disabled");
	return TRUE;
}

/* lf.online.status() -> the text the window and the HUD show */
static gboolean
host_online_status(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.status", n_args, 0, 0, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, lf_ui_online_window_describe(online_client(self), self->config));
	return TRUE;
}

/* lf.online.realm() -> the realm's name, or "" when not online */
static gboolean
host_online_realm(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineClient *client;
	const gchar *realm;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.realm", n_args, 0, 0, error))
		return FALSE;
	client = online_client(LF_SCRIPT_API(user_data));
	realm = client != NULL && lf_online_client_get_state(client) == LF_ONLINE_STATE_ONLINE
	        ? lf_online_client_get_realm_name(client) : NULL;
	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, realm != NULL ? realm : "");
	return TRUE;
}

/* lf.online.near() -> how many replicated entities are near the player */
static gboolean
host_online_near(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GArray) ids = NULL;
	LfOnlineClient *client;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.near", n_args, 0, 0, error))
		return FALSE;
	client = online_client(LF_SCRIPT_API(user_data));
	if (client != NULL)
		ids = lf_online_client_list_entities(client);
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, ids != NULL ? (gint64)ids->len : 0);
	return TRUE;
}

/* lf.online.open_window() -> whether the online window opened */
static gboolean
host_online_open_window(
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
	if (!lf_script_check_arity("lf.online.open_window", n_args, 0, 0, error))
		return FALSE;
	ui = online_ui(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, ui != NULL && lf_ui_online_window_open(ui));
	return TRUE;
}

/* lf.online.click(part) -> whether a shown button of the window was clicked */
static gboolean
host_online_click(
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
	if (!lf_script_check_arity("lf.online.click", n_args, 1, 1, error))
		return FALSE;
	part = lf_script_require_string("lf.online.click", args, 0, error);
	if (part == NULL)
		return FALSE;
	ui = online_ui(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, ui != NULL && lf_ui_online_window_click(ui, part));
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* U16.2: presence                                                    */

static LfOnlinePresence *
online_presence(LfScriptApi *self)
{
	LfOnlineClient *client;

	client = online_client(self);
	return client != NULL ? lf_online_client_get_presence(client) : NULL;
}

/* lf.online.chat(line) -> whether the line or command was sent */
static gboolean
host_online_chat(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) local = NULL;
	LfOnlinePresence *presence;
	const gchar *line;
	gboolean ok;

	(void)scripting;
	if (!lf_script_check_arity("lf.online.chat", n_args, 1, 1, error))
		return FALSE;
	line = lf_script_require_string("lf.online.chat", args, 0, error);
	if (line == NULL)
		return FALSE;
	presence = online_presence(LF_SCRIPT_API(user_data));
	ok = presence != NULL && lf_online_presence_execute(presence, line, &local);
	/* a refusal is the script's answer, not its failure */
	if (!ok && local != NULL && presence != NULL)
		lf_online_presence_add_system_line(presence, local->message);
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, ok);
	return TRUE;
}

/* lf.online.chat_log([n]) -> the last n (20) shown lines, newest last */
static gboolean
host_online_chat_log(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) lines = NULL;
	LfOnlinePresence *presence;
	GString *text;
	gdouble wanted;
	guint start;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.online.chat_log", n_args, 0, 1, error))
		return FALSE;
	wanted = 20.0;
	if (n_args == 1 && !lf_script_require_number("lf.online.chat_log", args, 0, &wanted, error))
		return FALSE;
	wanted = CLAMP(wanted, 0.0, (gdouble)LF_ONLINE_PRESENCE_LOG_LINES);
	text = g_string_new(NULL);
	presence = online_presence(LF_SCRIPT_API(user_data));
	if (presence != NULL && wanted >= 1.0) {
		lines = lf_online_presence_get_lines(presence);
		start = lines->len > (guint)wanted ? lines->len - (guint)wanted : 0;
		for (i = start; i < lines->len; i++) {
			g_autofree gchar *line = NULL;

			if (lf_online_chat_line_is_hidden(g_ptr_array_index(lines, i)))
				continue;
			line = lf_online_chat_line_format(g_ptr_array_index(lines, i));
			if (text->len > 0)
				g_string_append_c(text, '\n');
			g_string_append(text, line);
		}
	}
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, g_string_free(text, FALSE));
	return TRUE;
}

/* lf.online.roster() -> the display names online, one per line */
static gboolean
host_online_roster(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) roster = NULL;
	LfOnlinePresence *presence;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.roster", n_args, 0, 0, error))
		return FALSE;
	text = g_string_new(NULL);
	presence = online_presence(LF_SCRIPT_API(user_data));
	if (presence != NULL) {
		roster = lf_online_presence_get_roster(presence);
		for (i = 0; i < roster->len; i++) {
			if (text->len > 0)
				g_string_append_c(text, '\n');
			g_string_append(text, lf_online_roster_entry_get_display_name(g_ptr_array_index(roster, i)));
		}
	}
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, g_string_free(text, FALSE));
	return TRUE;
}

/* lf.online.friends() -> "Name state online|offline" lines */
static gboolean
host_online_friends(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) friends = NULL;
	LfOnlinePresence *presence;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.friends", n_args, 0, 0, error))
		return FALSE;
	text = g_string_new(NULL);
	presence = online_presence(LF_SCRIPT_API(user_data));
	if (presence != NULL) {
		friends = lf_online_presence_get_friends(presence);
		for (i = 0; i < friends->len; i++) {
			LfOnlineFriend *friend;

			friend = (LfOnlineFriend *)g_ptr_array_index(friends, i);
			if (text->len > 0)
				g_string_append_c(text, '\n');
			g_string_append_printf(text, "%s %s %s", lf_online_friend_get_display_name(friend),
			                       lf_enum_to_nick(LF_TYPE_ONLINE_FRIEND_STATE,
			                                       (gint)lf_online_friend_get_state(friend)),
			                       lf_online_friend_is_online(friend) ? "online" : "offline");
		}
	}
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, g_string_free(text, FALSE));
	return TRUE;
}

typedef gboolean (*OpenFunc)(LfUiManager *ui);
typedef gboolean (*ClickFunc)(LfUiManager *ui, const gchar *part);

static gboolean
open_window(
	const gchar   *name,
	OpenFunc       open,
	guint          n_args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return FALSE;
	ui = online_ui(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, ui != NULL && open(ui));
	return TRUE;
}

static gboolean
click_window(
	const gchar   *name,
	ClickFunc      click,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *part;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	part = lf_script_require_string(name, args, 0, error);
	if (part == NULL)
		return FALSE;
	ui = online_ui(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, ui != NULL && click(ui, part));
	return TRUE;
}

/* lf.online.open_chat() -> whether the chat window opened */
static gboolean
host_online_open_chat(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return open_window("lf.online.open_chat", lf_ui_chat_window_open, n_args, return_value,
	                   user_data, error);
}

/* lf.online.open_roster() -> whether the roster window opened */
static gboolean
host_online_open_roster(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return open_window("lf.online.open_roster", lf_ui_roster_window_open, n_args, return_value,
	                   user_data, error);
}

/* lf.online.chat_click(part) -> whether a button of the chat window was clicked */
static gboolean
host_online_chat_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return click_window("lf.online.chat_click", lf_ui_chat_window_click, n_args, args,
	                    return_value, user_data, error);
}

/* lf.online.roster_click(part) -> whether a button of the roster window was clicked */
static gboolean
host_online_roster_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return click_window("lf.online.roster_click", lf_ui_roster_window_click, n_args, args,
	                    return_value, user_data, error);
}

/* M19: lf.online.raids() -> how many raids of the realm stand (its raid-site news) */
static gboolean
host_online_raids(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) raids = NULL;
	LfScriptApi *self;
	LfOnlineWorld *world;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.raids", n_args, 0, 0, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	world = self->session != NULL ? lf_online_world_get_for_session(self->session) : NULL;
	if (world != NULL)
		raids = lf_online_world_list_raids(world);
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, raids != NULL ? (gint64)raids->len : 0);
	return TRUE;
}

/*
 * M19: lf.online.raid_mark() -> "x,y,z,what" (engine space; what is the
 * raid's kind, or "sigil" in a gate's plane) where the compass points,
 * or nil when no raid stands where the player is
 */
static gboolean
host_online_raid_mark(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfRaid) raid = NULL;
	LfScriptApi *self;
	LfOnlineWorld *world;
	gboolean sigil;
	gfloat at[3];

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.raid_mark", n_args, 0, 0, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	world = self->session != NULL ? lf_online_world_get_for_session(self->session) : NULL;
	if (world == NULL || !lf_online_world_get_raid_mark(world, self->session, &sigil, at, &raid))
		return TRUE;
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value,
	                    g_strdup_printf("%.2f,%.2f,%.2f,%s", (gdouble)at[0], (gdouble)at[1], (gdouble)at[2],
	                                    sigil ? "sigil"
	                                          : raid != NULL ? lf_enum_to_nick(LF_TYPE_RAID_KIND, (gint)raid->kind)
	                                                         : "raid"));
	return TRUE;
}

/*
 * The gaps unit: lf.online.log_in([mode[, account]]) -> whether the
 * connection started.  mode is "guest", "login" or "register" (default:
 * "login" when online.account is set, else "guest"); account, when
 * given, becomes online.account first.  The password of "login" and
 * "register" comes from $LIBREFALL_ONLINE_PASSWORD (the window runner's
 * live realm sets it), so credentials still never pass through scripts;
 * a mode that needs it without it set raises.  The rest is the window's
 * own connect (lf_ui_online_window_connect()): the state then goes
 * "connecting" .. "online" or "refused".
 */
static gboolean
host_online_log_in(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *configured = NULL;
	LfScriptApi *self;
	LfUiManager *ui;
	const gchar *mode_nick;
	const gchar *account;
	const gchar *secret;
	gint mode;

	(void)scripting;
	if (!lf_script_check_arity("lf.online.log_in", n_args, 0, 2, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	mode_nick = NULL;
	account = NULL;
	if (n_args >= 1) {
		mode_nick = lf_script_require_string("lf.online.log_in", args, 0, error);
		if (mode_nick == NULL)
			return FALSE;
	}
	if (n_args >= 2) {
		account = lf_script_require_string("lf.online.log_in", args, 1, error);
		if (account == NULL)
			return FALSE;
		if (!lf_online_account_is_valid(account)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "lf.online.log_in: '%s' is not an account name", account);
			return FALSE;
		}
	}
	if (account != NULL && self->config != NULL)
		g_object_set(self->config, "online-account", account, NULL);
	if (self->config != NULL)
		g_object_get(self->config, "online-account", &configured, NULL);
	if (mode_nick == NULL)
		mode_nick = configured != NULL && configured[0] != '\0' ? "login" : "guest";
	if (!lf_enum_from_nick(LF_TYPE_ONLINE_MODE, mode_nick, &mode) || mode == (gint)LF_ONLINE_MODE_RESUME) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.online.log_in: mode '%s' is not guest, login or register", mode_nick);
		return FALSE;
	}
	secret = NULL;
	if (mode != (gint)LF_ONLINE_MODE_GUEST) {
		secret = g_getenv(LF_ONLINE_PASSWORD_ENV);
		if (secret == NULL || secret[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "lf.online.log_in: %s is not set (scripts never carry passwords)",
			            LF_ONLINE_PASSWORD_ENV);
			return FALSE;
		}
	}
	ui = online_ui(self);
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, ui != NULL && online_client(self) != NULL &&
	                    lf_ui_online_window_connect(ui, (LfOnlineMode)mode, secret));
	return TRUE;
}

const LfHostFunction lf_script_api_online_functions[] = {
	{ "lf_online_state", host_online_state },
	{ "lf_online_status", host_online_status },
	{ "lf_online_realm", host_online_realm },
	{ "lf_online_near", host_online_near },
	{ "lf_online_open_window", host_online_open_window },
	{ "lf_online_click", host_online_click },
	/* U16.2 */
	{ "lf_online_chat", host_online_chat },
	{ "lf_online_chat_log", host_online_chat_log },
	{ "lf_online_roster", host_online_roster },
	{ "lf_online_friends", host_online_friends },
	{ "lf_online_open_chat", host_online_open_chat },
	{ "lf_online_open_roster", host_online_open_roster },
	{ "lf_online_chat_click", host_online_chat_click },
	{ "lf_online_roster_click", host_online_roster_click },
	{ "lf_online_raids", host_online_raids },
	{ "lf_online_raid_mark", host_online_raid_mark },
	/* the gaps unit */
	{ "lf_online_log_in", host_online_log_in },
	{ NULL, NULL }
};
