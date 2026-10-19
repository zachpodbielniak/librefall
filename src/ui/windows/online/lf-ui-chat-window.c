/*
 * lf-ui-chat-window.c - the chat window: the chat log by channel tabs,
 * typing a line or a slash command
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  Built the first time it opens, like the online
 * window (so it needs no line in lf_ui_windows_install()).  The state
 * (tab, scroll, the presence's handler) is object data of the UI
 * manager; the client is the online window's
 * (lf_ui_online_window_get_client()).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define CW_STATE_KEY "lf-ui-chat-window"

#define TAB_Y      (20.0f)
#define TAB_W      (42.0f)
#define LINE_TOP   (34.0f)
#define LINE_H     (10.4f)
#define BUTTON_H   (11.0f)
#define LINE_CHARS (60)

G_DEFINE_ENUM_TYPE(LfUiChatTab, lf_ui_chat_tab,
	G_DEFINE_ENUM_VALUE(LF_UI_CHAT_TAB_ALL, "all"),
	G_DEFINE_ENUM_VALUE(LF_UI_CHAT_TAB_LOCAL, "local"),
	G_DEFINE_ENUM_VALUE(LF_UI_CHAT_TAB_WHISPER, "whisper"),
	G_DEFINE_ENUM_VALUE(LF_UI_CHAT_TAB_PARTY, "party"),
	G_DEFINE_ENUM_VALUE(LF_UI_CHAT_TAB_REALM, "realm"),
	G_DEFINE_ENUM_VALUE(LF_UI_CHAT_TAB_TRADE, "trade"),
	G_DEFINE_ENUM_VALUE(LF_UI_CHAT_TAB_CHANNELS, "channels"))

enum {
	ACT_TAB0,        /* ACT_TAB0 + LfUiChatTab */
	ACT_TYPE = 16,
	ACT_OLDER,
	ACT_NEWER,
	ACT_CLOSE,
	/* the gaps unit (G4): the item link spans, row * LF_ONLINE_CHAT_MAX_LINKS + link */
	ACT_LINK0 = 32
};

/* the tabs' buttons, in LfUiChatTab order */
static const struct {
	const gchar *part;
	const gchar *label;
} tabs[] = {
	{ "TabAll", LF_N("All") },
	{ "TabLocal", LF_N("Local") },
	{ "TabWhisper", LF_N("Whisper") },
	{ "TabParty", LF_N("Party") },
	{ "TabRealm", LF_N("Realm") },
	{ "TabTrade", LF_N("Trade") },
	{ "TabChannels", LF_N("Chans") }
};

typedef struct {
	LfUiChatTab       tab;
	guint             scroll;      /* lines back from the newest */
	LfOnlinePresence *presence;    /* the one the handler is on (weak) */
	gulong            line_id;
} CwState;

static void
cw_state_free(gpointer data)
{
	CwState *state;

	state = (CwState *)data;
	if (state->presence != NULL) {
		g_signal_handler_disconnect(state->presence, state->line_id);
		g_object_remove_weak_pointer(G_OBJECT(state->presence), (gpointer *)&state->presence);
	}
	g_free(state);
}

static CwState *
cw_state(LfUiManager *ui)
{
	CwState *state;

	state = (CwState *)g_object_get_data(G_OBJECT(ui), CW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(CwState, 1);
		g_object_set_data_full(G_OBJECT(ui), CW_STATE_KEY, state, cw_state_free);
	}
	return state;
}

static LfOnlinePresence *
presence_of(LfUiManager *ui)
{
	LfOnlineClient *client;

	client = lf_ui_online_window_get_client(ui);
	return client != NULL ? lf_online_client_get_presence(client) : NULL;
}

gboolean
lf_ui_chat_tab_shows(
	LfUiChatTab       tab,
	LfOnlineChatLine *line
){
	LfOnlineChatChannel channel;

	g_return_val_if_fail(line != NULL, FALSE);

	if (lf_online_chat_line_is_hidden(line))
		return FALSE;
	channel = lf_online_chat_line_get_channel(line);
	switch (tab) {
	case LF_UI_CHAT_TAB_LOCAL:
		return channel == LF_ONLINE_CHAT_SAY || channel == LF_ONLINE_CHAT_YELL ||
		       channel == LF_ONLINE_CHAT_SYSTEM;
	case LF_UI_CHAT_TAB_WHISPER:
		return channel == LF_ONLINE_CHAT_WHISPER;
	case LF_UI_CHAT_TAB_PARTY:
		return channel == LF_ONLINE_CHAT_PARTY;
	case LF_UI_CHAT_TAB_REALM:
		/* the gaps unit: the region's lines share the realm's tab */
		return channel == LF_ONLINE_CHAT_REALM || channel == LF_ONLINE_CHAT_REGION;
	case LF_UI_CHAT_TAB_TRADE:
		return channel == LF_ONLINE_CHAT_TRADE;
	case LF_UI_CHAT_TAB_CHANNELS:
		return channel == LF_ONLINE_CHAT_CUSTOM;
	case LF_UI_CHAT_TAB_ALL:
	default:
		return TRUE;
	}
}

/* the lines of the tab, newest last, @scroll lines back (references) */
static GPtrArray *
visible_lines(LfUiManager *ui)
{
	g_autoptr(GPtrArray) lines = NULL;
	GPtrArray *picked;
	LfOnlinePresence *presence;
	CwState *state;
	guint skip;
	gint i;

	picked = g_ptr_array_new_with_free_func((GDestroyNotify)lf_online_chat_line_unref);
	presence = presence_of(ui);
	state = cw_state(ui);
	if (presence == NULL)
		return picked;
	lines = lf_online_presence_get_lines(presence);
	skip = state->scroll;
	for (i = (gint)lines->len - 1; i >= 0 && picked->len < LF_UI_CHAT_WINDOW_ROWS; i--) {
		LfOnlineChatLine *line;

		line = (LfOnlineChatLine *)g_ptr_array_index(lines, (guint)i);
		if (!lf_ui_chat_tab_shows(state->tab, line))
			continue;
		if (skip > 0) {
			skip--;
			continue;
		}
		g_ptr_array_insert(picked, 0, lf_online_chat_line_ref(line));
	}
	return picked;
}

static gchar **
visible_rows(LfUiManager *ui)
{
	g_autoptr(GPtrArray) lines = NULL;
	GPtrArray *rows;
	guint i;

	rows = g_ptr_array_new();
	lines = visible_lines(ui);
	for (i = 0; i < lines->len; i++)
		g_ptr_array_add(rows, lf_online_chat_line_format(g_ptr_array_index(lines, i)));
	g_ptr_array_add(rows, NULL);
	return (gchar **)g_ptr_array_free(rows, FALSE);
}

/* the width of @text as the line labels draw it (a guess without a font) */
static gfloat
text_width(
	LfUiManager *ui,
	const gchar *text
){
	LfUiSkin *skin;
	gfloat width;

	skin = lf_ui_manager_get_skin(ui);
	if (skin != NULL && lf_ui_skin_measure_text(skin, NULL, text, &width, NULL))
		return width;
	return 5.0f * (gfloat)g_utf8_strlen(text, -1);
}

/*
 * bind_links:
 * The gaps unit (G4): over each "[name]" an item link shows in row @row
 * lies a span frame bound to the item's tooltip (LF_TOOLTIP_SOURCE_LINK),
 * the item rebuilt from the link's saved state with the session's
 * templates; a click on it opens the tooltip.  Spans of a row without
 * links (or cut off) are hidden.
 */
static void
bind_links(
	LfUiWindows      *w,
	guint             row,
	LfOnlineChatLine *line,
	const gchar      *shown
){
	GVariant *links;
	LfSession *session;
	const gchar *from;
	guint k;

	links = line != NULL ? lf_online_chat_line_get_links(line) : NULL;
	session = lf_ui_windows_get_session(w);
	from = shown;
	for (k = 0; k < LF_ONLINE_CHAT_MAX_LINKS; k++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *span = NULL;
		g_autoptr(LfItem) item = NULL;
		LfUiFrame *frame;
		const gchar *at;

		name = g_strdup_printf(LF_UI_CHAT_WINDOW_NAME "Line%uLink%u", row, k);
		frame = lf_ui_win_get(w, name, LF_TYPE_UI_FRAME);
		if (frame == NULL)
			continue;
		at = NULL;
		if (links != NULL && k < g_variant_n_children(links) && session != NULL &&
		    lf_session_get_item_templates(session) != NULL) {
			g_autoptr(GVariant) link = g_variant_get_child_value(links, k);
			g_autoptr(GVariant) state = g_variant_lookup_value(link, "state", G_VARIANT_TYPE_VARDICT);
			const gchar *sent;

			if (g_variant_lookup(link, "name", "&s", &sent) && state != NULL) {
				span = g_strdup_printf("[%s]", sent);
				at = strstr(from, span);
				item = lf_item_new_from_state(lf_session_get_item_templates(session), state, NULL);
			}
		}
		if (at == NULL || item == NULL) {
			lf_ui_item_tooltip_unbind(frame);
			lf_ui_frame_hide(frame);
			continue;
		}
		{
			g_autofree gchar *before = g_strndup(shown, (gsize)(at - shown));

			lf_ui_win_place(frame, 8.0f + text_width(w->ui, before), LINE_TOP + (gfloat)row * LINE_H,
			                MAX(text_width(w->ui, span), 4.0f), LINE_H);
		}
		lf_ui_item_tooltip_bind(frame, item, LF_TOOLTIP_SOURCE_LINK, NULL, -1);
		lf_ui_frame_show(frame);
		from = at + strlen(span);
	}
}

gchar **
lf_ui_chat_window_get_rows(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	return visible_rows(ui);
}

/* the channel plain lines go to, for the Type label */
static gchar *
channel_label(LfOnlinePresence *presence)
{
	const gchar *name;
	LfOnlineChatChannel channel;

	channel = lf_online_presence_get_channel(presence, &name);
	switch (channel) {
	case LF_ONLINE_CHAT_YELL:
		return g_strdup(LF_TR("Yell"));
	case LF_ONLINE_CHAT_PARTY:
		return g_strdup(LF_TR("Party"));
	case LF_ONLINE_CHAT_REALM:
		return g_strdup(LF_TR("Realm"));
	case LF_ONLINE_CHAT_TRADE:
		return g_strdup(LF_TR("Trade"));
	case LF_ONLINE_CHAT_REGION:
		return g_strdup(LF_TR("Region"));
	case LF_ONLINE_CHAT_CUSTOM:
		return g_strdup(name != NULL ? name : "?");
	case LF_ONLINE_CHAT_SAY:
	case LF_ONLINE_CHAT_WHISPER:
	case LF_ONLINE_CHAT_SYSTEM:
	default:
		return g_strdup(LF_TR("Say"));
	}
}

static void
refresh(LfUiWindows *w)
{
	g_auto(GStrv) rows = NULL;
	g_autoptr(GPtrArray) lines = NULL;
	g_autofree gchar *label = NULL;
	LfOnlinePresence *presence;
	CwState *state;
	guint count;
	guint i;

	state = cw_state(w->ui);
	rows = visible_rows(w->ui);
	lines = visible_lines(w->ui);
	count = g_strv_length(rows);
	for (i = 0; i < LF_UI_CHAT_WINDOW_ROWS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *cut = NULL;
		const gchar *text;

		name = g_strdup_printf(LF_UI_CHAT_WINDOW_NAME "Line%u", i);
		/* the newest at the bottom: the rows fill from below */
		text = i + count >= LF_UI_CHAT_WINDOW_ROWS ? rows[i + count - LF_UI_CHAT_WINDOW_ROWS] : "";
		if (g_utf8_strlen(text, -1) > LINE_CHARS) {
			g_autofree gchar *head = g_utf8_substring(text, 0, LINE_CHARS - 3);

			cut = g_strconcat(head, "...", NULL);
			text = cut;
		}
		lf_ui_win_set_text(w, name, text);
		/* the gaps unit (G4): the row's item links */
		bind_links(w, i, i + count >= LF_UI_CHAT_WINDOW_ROWS && i + count - LF_UI_CHAT_WINDOW_ROWS < lines->len
		           ? (LfOnlineChatLine *)g_ptr_array_index(lines, i + count - LF_UI_CHAT_WINDOW_ROWS) : NULL,
		           text);
	}
	for (i = 0; i < G_N_ELEMENTS(tabs); i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *frame;

		name = g_strconcat(LF_UI_CHAT_WINDOW_NAME, tabs[i].part, NULL);
		frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (frame != NULL) {
			g_autofree gchar *text = NULL;

			text = (guint)state->tab == i ? g_strdup_printf("[%s]", lf_tr(tabs[i].label))
			                              : g_strdup(lf_tr(tabs[i].label));
			lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
		}
	}
	presence = presence_of(w->ui);
	label = presence != NULL ? channel_label(presence) : g_strdup("");
	{
		g_autofree gchar *line = g_strdup_printf(LF_TR("Lines go to: %s"), label);

		lf_ui_win_set_text(w, LF_UI_CHAT_WINDOW_NAME "Channel", line);
	}
}

static void
refresh_if_open(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHAT))
		refresh(w);
}

static void
on_line(
	LfOnlinePresence *presence,
	LfOnlineChatLine *line,
	gpointer          user_data
){
	(void)presence;
	(void)line;
	refresh_if_open(LF_UI_MANAGER(user_data));
}

/* follows the current client's presence (a new client after a restart) */
static void
watch_presence(LfUiManager *ui)
{
	LfOnlinePresence *presence;
	CwState *state;

	state = cw_state(ui);
	presence = presence_of(ui);
	if (presence == state->presence)
		return;
	if (state->presence != NULL) {
		g_signal_handler_disconnect(state->presence, state->line_id);
		g_object_remove_weak_pointer(G_OBJECT(state->presence), (gpointer *)&state->presence);
	}
	state->presence = presence;
	state->line_id = 0;
	if (presence != NULL) {
		g_object_add_weak_pointer(G_OBJECT(presence), (gpointer *)&state->presence);
		state->line_id = g_signal_connect(presence, "chat-line", G_CALLBACK(on_line), ui);
	}
}

void
lf_ui_chat_window_set_tab(
	LfUiManager *ui,
	LfUiChatTab  tab
){
	CwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	if ((guint)tab >= G_N_ELEMENTS(tabs))
		return;
	state = cw_state(ui);
	state->tab = tab;
	state->scroll = 0;
	refresh_if_open(ui);
}

LfUiChatTab
lf_ui_chat_window_get_tab(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), LF_UI_CHAT_TAB_ALL);
	return cw_state(ui)->tab;
}

/* --- typing --- */

/* whether the macro runner knows @line's slash command (built-ins, the
 * game's, mods' and the realm's registered commands) */
static gboolean
first_word_known(
	LfMacroRunner *runner,
	const gchar   *line
){
	g_autofree gchar *word = NULL;
	const gchar *start;
	const gchar *end;

	start = line;
	while (*start == ' ' || *start == '\t')
		start++;
	if (*start != '/')
		return TRUE;
	start++;
	end = start;
	while (*end != '\0' && *end != ' ' && *end != '\t')
		end++;
	word = g_strndup(start, (gsize)(end - start));
	return lf_macro_runner_has_command(runner, word);
}

gboolean
lf_ui_chat_window_submit(
	LfUiManager *ui,
	const gchar *line
){
	g_autoptr(GError) error = NULL;
	LfOnlinePresence *presence;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	presence = presence_of(ui);
	if (presence == NULL || line == NULL || line[0] == '\0')
		return FALSE;
	if (lf_online_presence_execute(presence, line, &error)) {
		refresh_if_open(ui);
		return TRUE;
	}
	/* not a chat command: maybe a macro command (/cast, /use, a mod's) */
	if (g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		LfUiWindows *w;
		LfSession *session;
		LfMacroRunner *runner;

		w = lf_ui_windows_state_peek(ui);
		session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
		runner = session != NULL ? lf_macro_runner_get_for_session(session) : NULL;
		g_clear_error(&error);
		if (runner != NULL && first_word_known(runner, line)) {
			if (lf_macro_runner_execute(runner, line, &error)) {
				refresh_if_open(ui);
				return TRUE;
			}
		} else if (lf_online_client_send_command(lf_ui_online_window_get_client(ui), line) != 0) {
			/* nobody here knows it: the realm's server-command handlers may
			 * (the answer arrives as a command result in the chat log) */
			refresh_if_open(ui);
			return TRUE;
		}
		if (error == NULL)
			g_set_error(&error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s", LF_TR("Unknown command."));
	}
	lf_online_presence_add_system_line(presence, error->message);
	refresh_if_open(ui);
	return FALSE;
}

static void
on_typed(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	(void)user_data;
	if (text != NULL && text[0] != '\0')
		lf_ui_chat_window_submit(ui, text);
}

gboolean
lf_ui_chat_window_type(LfUiManager *ui)
{
	g_autofree gchar *label = NULL;
	g_autofree gchar *channel = NULL;
	LfOnlinePresence *presence;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	presence = presence_of(ui);
	if (presence == NULL)
		return FALSE;
	channel = channel_label(presence);
	label = g_strdup_printf(LF_TR("%s (or /command)"), channel);
	return lf_ui_input_box_open(ui, label, NULL, 255, on_typed, NULL, NULL);
}

/* --- actions --- */

static void
cw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	CwState *state;

	(void)args;
	state = cw_state(w->ui);
	if (id >= ACT_TAB0 && id < ACT_TAB0 + (gint)G_N_ELEMENTS(tabs)) {
		lf_ui_chat_window_set_tab(w->ui, (LfUiChatTab)(id - ACT_TAB0));
		return;
	}
	if (id >= ACT_LINK0 && id < ACT_LINK0 + LF_UI_CHAT_WINDOW_ROWS * LF_ONLINE_CHAT_MAX_LINKS) {
		lf_ui_chat_window_click_link(w->ui, (guint)(id - ACT_LINK0) / LF_ONLINE_CHAT_MAX_LINKS,
		                             (guint)(id - ACT_LINK0) % LF_ONLINE_CHAT_MAX_LINKS);
		return;
	}
	switch (id) {
	case ACT_TYPE:
		lf_ui_chat_window_type(w->ui);
		break;
	case ACT_OLDER:
		state->scroll += LF_UI_CHAT_WINDOW_ROWS - 1;
		if (state->scroll > LF_ONLINE_PRESENCE_LOG_LINES)
			state->scroll = LF_ONLINE_PRESENCE_LOG_LINES;
		refresh(w);
		break;
	case ACT_NEWER:
		state->scroll = state->scroll > LF_UI_CHAT_WINDOW_ROWS - 1
		                ? state->scroll - (LF_UI_CHAT_WINDOW_ROWS - 1) : 0;
		refresh(w);
		break;
	case ACT_CLOSE:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_CHAT);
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
	watch_presence(w->ui);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *part,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;

	name = g_strconcat(LF_UI_CHAT_WINDOW_NAME, part, NULL);
	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, cw_action, id);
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
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_CHAT_WINDOW_NAME, 0.3f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", LF_UI_CHAT_WINDOW_NAME "Back", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_all_points(back, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.05f, 0.06f, 0.09f, 0.92f);
			lf_ui_frame_set_mouse_enabled(back, FALSE);
		}
		child = label(w, panel, LF_UI_CHAT_WINDOW_NAME LF_N("Title"), LF_TR("Chat"), 8.0f, 7.0f,
		              150.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		child = label(w, panel, LF_UI_CHAT_WINDOW_NAME LF_N("Channel"), NULL, 160.0f, 7.0f,
		              152.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.75f, 0.7f, 1.0f);
		for (i = 0; i < G_N_ELEMENTS(tabs); i++)
			button(w, panel, tabs[i].part, lf_tr(tabs[i].label), 8.0f + (gfloat)i * (TAB_W + 1.0f),
			       TAB_Y, TAB_W, ACT_TAB0 + (gint)i, &local);
		for (i = 0; i < LF_UI_CHAT_WINDOW_ROWS; i++) {
			g_autofree gchar *name = g_strdup_printf(LF_UI_CHAT_WINDOW_NAME "Line%u", i);

			guint k;

			child = label(w, panel, name, NULL, 8.0f, LINE_TOP + (gfloat)i * LINE_H, 304.0f, &local);
			if (child != NULL)
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.90f, 0.89f, 0.84f, 1.0f);
			/* the gaps unit (G4): the spans of the row's item links */
			for (k = 0; k < LF_ONLINE_CHAT_MAX_LINKS; k++) {
				g_autofree gchar *span = g_strdup_printf("%sLink%u", name, k);

				child = lf_ui_win_make(w, "Frame", span, panel, &local);
				if (child == NULL)
					break;
				lf_ui_win_place(child, 8.0f, LINE_TOP + (gfloat)i * LINE_H, 4.0f, LINE_H);
				lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 6);
				lf_ui_win_on_click(child, w, cw_action, ACT_LINK0 + (gint)(i * LF_ONLINE_CHAT_MAX_LINKS + k));
				lf_ui_frame_hide(child);
			}
		}
		button(w, panel, LF_N("Type"), LF_TR("Type"), 8.0f, 182.0f, 60.0f, ACT_TYPE, &local);
		button(w, panel, LF_N("Older"), LF_TR("Older"), 74.0f, 182.0f, 50.0f, ACT_OLDER, &local);
		button(w, panel, LF_N("Newer"), LF_TR("Newer"), 130.0f, 182.0f, 50.0f, ACT_NEWER, &local);
		button(w, panel, LF_N("Close"), LF_TR("Close"), 252.0f, 182.0f, 60.0f, ACT_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_CHAT_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the chat window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* --- entry points --- */

gboolean
lf_ui_chat_window_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || lf_ui_online_window_get_client(ui) == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_CHAT_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("chat window: %s", error->message);
		return FALSE;
	}
	watch_presence(ui);
	cw_state(ui)->scroll = 0;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHAT)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_CHAT);
}

gboolean
lf_ui_chat_window_click_link(
	LfUiManager *ui,
	guint        row,
	guint        link
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;
	LfUiRect rect;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHAT) || row >= LF_UI_CHAT_WINDOW_ROWS ||
	    link >= LF_ONLINE_CHAT_MAX_LINKS)
		return FALSE;
	name = g_strdup_printf(LF_UI_CHAT_WINDOW_NAME "Line%uLink%u", row, link);
	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL || !lf_ui_frame_is_shown(frame) || !lf_ui_frame_get_rect(frame, &rect))
		return FALSE;
	/* the tooltip opens where the span is, as if the pointer rested there */
	lf_ui_item_tooltip_set_pointer(ui, rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
	lf_ui_manager_pointer_move(ui, rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
	lf_ui_item_tooltip_update(ui, 1.0);
	return lf_ui_item_tooltip_get_shown(ui, NULL) != NULL;
}

gboolean
lf_ui_chat_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHAT))
		return FALSE;
	full = g_strconcat(LF_UI_CHAT_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}
