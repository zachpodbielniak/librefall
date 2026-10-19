/*
 * lf-ui-online-window.c - the online window: server, account, log in
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  A 320x200 panel built the first time it opens (the
 * online feature opens it), like the mod settings window, so it needs
 * no line in lf_ui_windows_install().  The server, account and name are
 * edited in the input box and written to the user's configuration file
 * at once; the password goes through a masked input box straight into
 * the client's hello and is never stored.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define OW_CLIENT_KEY "lf-ui-online-window-client"
#define OW_CONFIG_KEY "lf-ui-online-window-config"
#define OW_STATE_KEY "lf-ui-online-window"

#define ROW_TOP  (26.0f)
#define ROW_H    (16.0f)
#define BUTTON_H (11.0f)
#define STATUS_CHARS (54)

enum {
	ACT_SERVER,
	ACT_ACCOUNT,
	ACT_NAME,
	ACT_LOGIN,
	ACT_REGISTER,
	ACT_GUEST,
	ACT_DISCONNECT,
	ACT_CLOSE,
	/* U16.2 */
	ACT_CHAT,
	ACT_PLAYERS,
	ACT_REALTY    /* M18 (U18.3): the realty window */
};

typedef struct {
	gchar  *note;        /* a message of the window's own (bad address, ...) */
	gulong  state_id;    /* the client's state-changed handler */
} OwState;

static void
ow_state_free(gpointer data)
{
	OwState *state;

	state = (OwState *)data;
	g_free(state->note);
	g_free(state);
}

static OwState *
ow_state(LfUiManager *ui)
{
	OwState *state;

	state = (OwState *)g_object_get_data(G_OBJECT(ui), OW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(OwState, 1);
		g_object_set_data_full(G_OBJECT(ui), OW_STATE_KEY, state, ow_state_free);
	}
	return state;
}

static void
set_note(
	LfUiManager *ui,
	const gchar *note
){
	OwState *state;

	state = ow_state(ui);
	g_free(state->note);
	state->note = g_strdup(note);
}

LfOnlineClient *
lf_ui_online_window_get_client(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	return (LfOnlineClient *)g_object_get_data(G_OBJECT(ui), OW_CLIENT_KEY);
}

static LfConfig *
get_config(LfUiManager *ui)
{
	return (LfConfig *)g_object_get_data(G_OBJECT(ui), OW_CONFIG_KEY);
}

static gchar *
config_text(
	LfConfig    *config,
	const gchar *property
){
	gchar *value;

	value = NULL;
	if (config != NULL)
		g_object_get(config, property, &value, NULL);
	if (value == NULL)
		value = g_strdup("");
	return value;
}

gchar *
lf_ui_online_window_describe(
	LfOnlineClient *client,
	LfConfig       *config
){
	g_autofree gchar *server = NULL;
	const gchar *message;

	server = config_text(config, "online-server");
	if (client == NULL)
		return g_strdup(LF_TR("Online play is off (features: online)."));

	switch (lf_online_client_get_state(client)) {
	case LF_ONLINE_STATE_CONNECTING:
		return g_strdup_printf(LF_TR("Connecting to %s..."), server);
	case LF_ONLINE_STATE_AUTHENTICATING:
		return g_strdup(LF_TR("Logging in..."));
	case LF_ONLINE_STATE_ONLINE:
		return g_strdup_printf(lf_online_client_is_guest(client)
		                       ? LF_TR("Online in %s as %s (guest).")
		                       : LF_TR("Online in %s as %s."),
		                       lf_online_client_get_realm_name(client),
		                       lf_online_client_get_display_name(client));
	case LF_ONLINE_STATE_REFUSED:
		lf_online_client_get_refusal(client, &message);
		return g_strdup_printf(LF_TR("Refused: %s"), message != NULL ? message : "");
	case LF_ONLINE_STATE_FAILED:
		lf_online_client_get_refusal(client, &message);
		return g_strdup_printf(LF_TR("Connection failed: %s"), message != NULL ? message : "");
	case LF_ONLINE_STATE_OFFLINE:
	default:
		return g_strdup(server[0] != '\0' ? LF_TR("Not connected.")
		                : LF_TR("Not connected: choose a server."));
	}
}

/* M16 (U16.5): the server's mod manifest in one line */
gchar *
lf_ui_online_window_describe_mods(LfOnlineClient *client)
{
	g_autoptr(GVariant) mods = NULL;
	GVariant *manifest;
	GString *out;
	gsize i;

	manifest = client != NULL ? lf_online_client_get_manifest(client) : NULL;
	if (manifest == NULL)
		return g_strdup("");
	mods = g_variant_get_child_value(manifest, 0);
	if (g_variant_n_children(mods) == 0)
		return g_strdup(LF_TR("The realm runs no server mods."));
	out = g_string_new(LF_TR("Server mods:"));
	for (i = 0; i < g_variant_n_children(mods); i++) {
		g_autofree const gchar **required = NULL;
		const gchar *id;
		const gchar *version;

		g_variant_get_child(mods, i, "(&s&s&s^a&s)", &id, &version, NULL, &required);
		g_string_append_printf(out, "%s %s %s", i > 0 ? "," : "", id, version);
		if (required != NULL && required[0] != NULL) {
			g_autofree gchar *list = NULL;

			list = g_strjoinv(", ", (gchar **)required);
			g_string_append_printf(out, LF_TR(" (needs %s)"), list);
		}
	}
	g_string_append_c(out, '.');
	return g_string_free(out, FALSE);
}

/* --- refresh --- */

/* splits @text over the two status lines at a space */
static void
show_status(
	LfUiWindows *w,
	const gchar *text
){
	g_autofree gchar *first = NULL;
	const gchar *second;
	glong length;

	length = g_utf8_strlen(text, -1);
	if (length <= STATUS_CHARS) {
		lf_ui_win_set_text(w, LF_UI_ONLINE_WINDOW_NAME LF_N("Status0"), text);
		lf_ui_win_set_text(w, LF_UI_ONLINE_WINDOW_NAME LF_N("Status1"), "");
		return;
	}
	{
		const gchar *cut;
		const gchar *space;

		cut = g_utf8_offset_to_pointer(text, STATUS_CHARS);
		space = cut;
		while (space > text && *space != ' ')
			space--;
		if (space == text)
			space = cut;
		first = g_strndup(text, (gsize)(space - text));
		second = *space == ' ' ? space + 1 : space;
	}
	lf_ui_win_set_text(w, LF_UI_ONLINE_WINDOW_NAME LF_N("Status0"), first);
	lf_ui_win_set_text(w, LF_UI_ONLINE_WINDOW_NAME LF_N("Status1"), second);
}

/* M16 (U16.5): the mod manifest over its two lines, cut at a space */
static void
show_mods(
	LfUiWindows *w,
	const gchar *text
){
	g_autofree gchar *first = NULL;
	g_autofree gchar *rest = NULL;
	const gchar *cut;
	const gchar *space;

	if (g_utf8_strlen(text, -1) <= STATUS_CHARS) {
		lf_ui_win_set_text(w, LF_UI_ONLINE_WINDOW_NAME LF_N("Mods0"), text);
		lf_ui_win_set_text(w, LF_UI_ONLINE_WINDOW_NAME LF_N("Mods1"), "");
		return;
	}
	cut = g_utf8_offset_to_pointer(text, STATUS_CHARS);
	space = cut;
	while (space > text && *space != ' ')
		space--;
	if (space == text)
		space = cut;
	first = g_strndup(text, (gsize)(space - text));
	rest = g_strdup(*space == ' ' ? space + 1 : space);
	/* the second line ends in an ellipsis when it is too long too */
	if (g_utf8_strlen(rest, -1) > STATUS_CHARS) {
		gchar *shorter;

		shorter = g_utf8_substring(rest, 0, STATUS_CHARS - 3);
		g_free(rest);
		rest = g_strconcat(shorter, "...", NULL);
		g_free(shorter);
	}
	lf_ui_win_set_text(w, LF_UI_ONLINE_WINDOW_NAME LF_N("Mods0"), first);
	lf_ui_win_set_text(w, LF_UI_ONLINE_WINDOW_NAME LF_N("Mods1"), rest);
}

static void
set_value(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text,
	const gchar *empty
){
	LfUiFrame *frame;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (frame != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(frame), text != NULL && text[0] != '\0' ? text : empty);
}

static void
refresh(LfUiWindows *w)
{
	g_autofree gchar *server = NULL;
	g_autofree gchar *account = NULL;
	g_autofree gchar *display = NULL;
	g_autofree gchar *status = NULL;
	LfOnlineClient *client;
	LfConfig *config;
	OwState *state;
	LfOnlineState now;
	gboolean busy;

	client = lf_ui_online_window_get_client(w->ui);
	config = get_config(w->ui);
	state = ow_state(w->ui);
	server = config_text(config, "online-server");
	account = config_text(config, "online-account");
	display = config_text(config, "online-display-name");
	set_value(w, LF_UI_ONLINE_WINDOW_NAME "ServerValue", server, LF_TR("(none)"));
	set_value(w, LF_UI_ONLINE_WINDOW_NAME "AccountValue", account, LF_TR("(guest)"));
	set_value(w, LF_UI_ONLINE_WINDOW_NAME "NameValue", display, LF_TR("(automatic)"));

	status = state->note != NULL ? g_strdup(state->note) : lf_ui_online_window_describe(client, config);
	show_status(w, status);
	{
		g_autofree gchar *mods = NULL;

		mods = lf_ui_online_window_describe_mods(client);
		show_mods(w, mods);
	}

	now = client != NULL ? lf_online_client_get_state(client) : LF_ONLINE_STATE_OFFLINE;
	busy = now == LF_ONLINE_STATE_CONNECTING || now == LF_ONLINE_STATE_AUTHENTICATING ||
	       now == LF_ONLINE_STATE_ONLINE;
	lf_ui_win_set_shown(w, LF_UI_ONLINE_WINDOW_NAME "Login", !busy);
	lf_ui_win_set_shown(w, LF_UI_ONLINE_WINDOW_NAME "Register", !busy);
	lf_ui_win_set_shown(w, LF_UI_ONLINE_WINDOW_NAME "Guest", !busy);
	lf_ui_win_set_shown(w, LF_UI_ONLINE_WINDOW_NAME "Disconnect", busy);
	/* U16.2: the chat and roster windows while online */
	lf_ui_win_set_shown(w, LF_UI_ONLINE_WINDOW_NAME "Chat", now == LF_ONLINE_STATE_ONLINE);
	lf_ui_win_set_shown(w, LF_UI_ONLINE_WINDOW_NAME "Players", now == LF_ONLINE_STATE_ONLINE);
	/* M18 (U18.3): the realm's houses, businesses, shares and wagons */
	lf_ui_win_set_shown(w, LF_UI_ONLINE_WINDOW_NAME "Realty", now == LF_ONLINE_STATE_ONLINE &&
	                    lf_ui_realty_window_get_estate(w->ui) != NULL);
}

static void
on_client_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfUiManager *ui;
	LfUiWindows *w;

	(void)client;
	(void)state;
	ui = LF_UI_MANAGER(user_data);
	set_note(ui, NULL);
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE))
		refresh(w);
}

void
lf_ui_online_window_set_client(
	LfUiManager    *ui,
	LfOnlineClient *client,
	LfConfig       *config
){
	LfOnlineClient *old;
	OwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(client == NULL || LF_IS_ONLINE_CLIENT(client));
	g_return_if_fail(config == NULL || LF_IS_CONFIG(config));

	state = ow_state(ui);
	old = lf_ui_online_window_get_client(ui);
	if (old != NULL && state->state_id != 0)
		g_signal_handler_disconnect(old, state->state_id);
	state->state_id = 0;
	g_object_set_data_full(G_OBJECT(ui), OW_CLIENT_KEY,
	                       client != NULL ? g_object_ref(client) : NULL, g_object_unref);
	g_object_set_data_full(G_OBJECT(ui), OW_CONFIG_KEY,
	                       config != NULL ? g_object_ref(config) : NULL, g_object_unref);
	if (client != NULL)
		state->state_id = g_signal_connect_object(client, "state-changed",
		                                          G_CALLBACK(on_client_state), ui, (GConnectFlags)0);
	if (client == NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_ONLINE);
}

/* --- the user's configuration file keeps the edited keys --- */

static void
save_key(
	LfConfig    *config,
	const gchar *key
){
	g_autoptr(LfConfig) base = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *value = NULL;

	path = lf_config_get_user_yaml_path();
	base = lf_config_new();
	found = g_file_test(path, G_FILE_TEST_EXISTS) ? g_strdup(path) : lf_config_find_yaml(NULL);
	if (found != NULL && !lf_config_load_yaml_file(base, found, &error)) {
		g_warning("online window: %s is not saved over: %s", found, error->message);
		return;
	}
	value = lf_config_get_value_string(config, key);
	if (value == NULL || !lf_config_set_from_string(base, key, value, &error) ||
	    !lf_config_save_yaml_file(base, path, &error))
		g_warning("online window: cannot save %s: %s", key,
		          error != NULL ? error->message : "no value");
}

typedef struct {
	gchar *property;   /* e.g. "online-server" */
	gchar *key;        /* e.g. "online.server" */
} Edit;

static void
edit_free(gpointer data)
{
	Edit *edit;

	edit = (Edit *)data;
	g_free(edit->property);
	g_free(edit->key);
	g_free(edit);
}

static void
on_edited(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	g_autofree gchar *host = NULL;
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	LfConfig *config;
	Edit *edit;
	guint port;

	edit = (Edit *)user_data;
	config = get_config(ui);
	if (text == NULL || config == NULL)
		return;

	/* check before keeping: a bad server, account or name is said, not stored */
	set_note(ui, NULL);
	if (g_strcmp0(edit->property, "online-server") == 0 && text[0] != '\0' &&
	    !lf_online_parse_address(text, &host, &port, &error))
		set_note(ui, error->message);
	else if (g_strcmp0(edit->property, "online-account") == 0 && text[0] != '\0' &&
	         !lf_online_account_is_valid(text))
		set_note(ui, LF_TR("Accounts are 1 to 64 letters, digits, _ or -."));
	else if (g_strcmp0(edit->property, "online-display-name") == 0 && text[0] != '\0' &&
	         !lf_online_display_name_is_valid(text))
		set_note(ui, LF_TR("Names are 3 to 32 letters, digits, spaces, ' or -."));
	else {
		/* empty is "unset" (null in config.yaml) */
		g_object_set(config, edit->property, text[0] != '\0' ? text : NULL, NULL);
		save_key(config, edit->key);
	}
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE))
		refresh(w);
}

static void
ask(
	LfUiWindows *w,
	const gchar *label,
	const gchar *property,
	const gchar *key,
	guint        max_chars
){
	g_autofree gchar *current = NULL;
	Edit *edit;

	current = config_text(get_config(w->ui), property);
	edit = g_new0(Edit, 1);
	edit->property = g_strdup(property);
	edit->key = g_strdup(key);
	lf_ui_input_box_open(w->ui, label, current, max_chars, on_edited, edit, edit_free);
}

gboolean
lf_ui_online_window_connect(
	LfUiManager  *ui,
	LfOnlineMode  mode,
	const gchar  *secret
){
	g_autofree gchar *server = NULL;
	g_autofree gchar *account = NULL;
	g_autofree gchar *display = NULL;
	g_autofree gchar *host = NULL;
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;
	LfConfig *config;
	LfUiWindows *w;
	guint port;
	gboolean ok;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	client = lf_ui_online_window_get_client(ui);
	config = get_config(ui);
	if (client == NULL || config == NULL)
		return FALSE;
	server = config_text(config, "online-server");
	account = config_text(config, "online-account");
	display = config_text(config, "online-display-name");

	ok = FALSE;
	set_note(ui, NULL);
	if (server[0] == '\0') {
		set_note(ui, LF_TR("Choose a server first."));
	} else if (!lf_online_parse_address(server, &host, &port, &error)) {
		set_note(ui, error->message);
	} else if (mode != LF_ONLINE_MODE_GUEST && account[0] == '\0') {
		set_note(ui, LF_TR("Choose an account first, or play as a guest."));
	} else {
		ok = lf_online_client_connect(client, host, port, mode,
		                              mode == LF_ONLINE_MODE_GUEST ? "" : account,
		                              secret != NULL ? secret : "", display,
		                              lf_profile_get_name(lf_profile_get_active()));
		if (!ok)
			set_note(ui, LF_TR("A connection is open already."));
	}
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE))
		refresh(w);
	return ok;
}

static void
on_password(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	LfOnlineMode mode;

	mode = (LfOnlineMode)GPOINTER_TO_INT(user_data);
	if (text == NULL)
		return;
	lf_ui_online_window_connect(ui, mode, text);
}

static void
ask_password(
	LfUiWindows  *w,
	LfOnlineMode  mode
){
	g_autofree gchar *account = NULL;
	g_autofree gchar *label = NULL;

	account = config_text(get_config(w->ui), "online-account");
	if (account[0] == '\0') {
		set_note(w->ui, LF_TR("Choose an account first, or play as a guest."));
		refresh(w);
		return;
	}
	label = g_strdup_printf(mode == LF_ONLINE_MODE_REGISTER
	                        ? LF_TR("New password for %s (12 or more characters)")
	                        : LF_TR("Password for %s"), account);
	if (lf_ui_input_box_open(w->ui, label, NULL, 128, on_password, GINT_TO_POINTER((gint)mode),
	                         NULL))
		lf_ui_input_box_set_secret(w->ui, TRUE);
}

static void
ow_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	LfOnlineClient *client;

	(void)args;
	client = lf_ui_online_window_get_client(w->ui);
	switch (id) {
	case ACT_SERVER:
		ask(w, LF_TR("Server (host or host:port)"), "online-server", "online.server", 128);
		break;
	case ACT_ACCOUNT:
		ask(w, LF_TR("Account (empty: guest)"), "online-account", "online.account",
		    LF_ONLINE_MAX_ACCOUNT);
		break;
	case ACT_NAME:
		ask(w, LF_TR("Name others see (empty: automatic)"), "online-display-name",
		    "online.display-name", LF_ONLINE_MAX_DISPLAY_NAME);
		break;
	case ACT_LOGIN:
		ask_password(w, LF_ONLINE_MODE_LOGIN);
		break;
	case ACT_REGISTER:
		ask_password(w, LF_ONLINE_MODE_REGISTER);
		break;
	case ACT_GUEST:
		lf_ui_online_window_connect(w->ui, LF_ONLINE_MODE_GUEST, NULL);
		break;
	case ACT_DISCONNECT:
		if (client != NULL)
			lf_online_client_disconnect(client);
		refresh(w);
		break;
	case ACT_CHAT:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_ONLINE);
		lf_ui_chat_window_open(w->ui);
		break;
	case ACT_PLAYERS:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_ONLINE);
		lf_ui_roster_window_open(w->ui);
		break;
	case ACT_REALTY:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_ONLINE);
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_REALTY);
		break;
	case ACT_CLOSE:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_ONLINE);
		break;
	}
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, ow_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 9.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	if (text != NULL)
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
	return frame;
}

static gboolean
build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *back;
	LfUiFrame *child;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_ONLINE_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", LF_UI_ONLINE_WINDOW_NAME "Back", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_all_points(back, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.06f, 0.07f, 0.10f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, FALSE);
		}
		child = label(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Title"), LF_TR("Online"), 8.0f, 7.0f,
		              304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);

		label(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("ServerLabel"), LF_TR("Server"), 8.0f,
		      ROW_TOP + 1.0f, 70.0f, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("ServerValue"), "", 80.0f, ROW_TOP, 232.0f,
		       ACT_SERVER, &local);
		label(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("AccountLabel"), LF_TR("Account"), 8.0f,
		      ROW_TOP + ROW_H + 1.0f, 70.0f, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("AccountValue"), "", 80.0f, ROW_TOP + ROW_H,
		       232.0f, ACT_ACCOUNT, &local);
		label(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("NameLabel"), LF_TR("Name"), 8.0f,
		      ROW_TOP + 2.0f * ROW_H + 1.0f, 70.0f, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("NameValue"), "", 80.0f,
		       ROW_TOP + 2.0f * ROW_H, 232.0f, ACT_NAME, &local);

		/* M16 (U16.5): the realm's server mods */
		child = label(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Mods0"), NULL, 8.0f, 80.0f,
		              304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.62f, 0.74f, 0.86f, 1.0f);
		child = label(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Mods1"), NULL, 8.0f, 92.0f,
		              304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.62f, 0.74f, 0.86f, 1.0f);

		child = label(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Status0"), NULL, 8.0f, 110.0f,
		              304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.80f, 0.78f, 0.70f, 1.0f);
		child = label(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Status1"), NULL, 8.0f, 122.0f,
		              304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.80f, 0.78f, 0.70f, 1.0f);

		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Login"), LF_TR("Log in"), 8.0f, 160.0f,
		       70.0f, ACT_LOGIN, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Register"), LF_TR("Register"), 84.0f, 160.0f,
		       70.0f, ACT_REGISTER, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Guest"), LF_TR("Guest"), 160.0f, 160.0f,
		       70.0f, ACT_GUEST, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Disconnect"), LF_TR("Disconnect"), 8.0f,
		       180.0f, 90.0f, ACT_DISCONNECT, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Close"), LF_TR("Close"), 242.0f, 180.0f,
		       70.0f, ACT_CLOSE, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Chat"), LF_TR("Chat"), 104.0f, 180.0f,
		       60.0f, ACT_CHAT, &local);
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Players"), LF_TR("Players"), 170.0f, 180.0f,
		       66.0f, ACT_PLAYERS, &local);
		/* M18 (U18.3): where Log in stands offline (hidden online) */
		button(w, panel, LF_UI_ONLINE_WINDOW_NAME LF_N("Realty"), LF_TR("Realty"), 8.0f, 160.0f,
		       70.0f, ACT_REALTY, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_ONLINE_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the online window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* --- entry points --- */

gboolean
lf_ui_online_window_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || lf_ui_online_window_get_client(ui) == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_ONLINE_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("online window: %s", error->message);
		return FALSE;
	}
	set_note(ui, NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_ONLINE);
}

gboolean
lf_ui_online_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE))
		return FALSE;
	full = g_strconcat(LF_UI_ONLINE_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}
