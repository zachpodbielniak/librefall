/*
 * lf-ui-chat-window.h - the chat window: the chat log by channel tabs,
 * typing a line or a slash command
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  A 320x200 panel built the first time it opens (the
 * online feature's "chat-window" action, the online window's Chat
 * button), like the online window.  It shows the presence's log of the
 * online client of lf_ui_online_window_set_client() filtered by a tab;
 * Type (and the "chat" action) opens the input box, whose line goes to
 * lf_online_presence_execute(), and a slash command that is not a chat
 * command to the session's macro runner.  See docs/ui/chat-window.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_CHAT_WINDOW_H
#define LF_UI_CHAT_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "online/lf-online-presence.h"

G_BEGIN_DECLS

/**
 * LF_UI_CHAT_WINDOW_NAME:
 * The chat window's root frame.
 */
#define LF_UI_CHAT_WINDOW_NAME "ChatWindow"

/**
 * LF_UI_CHAT_WINDOW_ROWS:
 * Lines the window shows at once.
 */
#define LF_UI_CHAT_WINDOW_ROWS (13)

/**
 * LfUiChatTab:
 * @LF_UI_CHAT_TAB_ALL: every line
 * @LF_UI_CHAT_TAB_LOCAL: say, yell, emotes, rolls and notices
 * @LF_UI_CHAT_TAB_WHISPER: whispers
 * @LF_UI_CHAT_TAB_PARTY: the party
 * @LF_UI_CHAT_TAB_REALM: the realm channel
 * @LF_UI_CHAT_TAB_TRADE: the trade channel
 * @LF_UI_CHAT_TAB_CHANNELS: the custom channels
 *
 * The chat window's tabs.
 */
typedef enum {
	LF_UI_CHAT_TAB_ALL,
	LF_UI_CHAT_TAB_LOCAL,
	LF_UI_CHAT_TAB_WHISPER,
	LF_UI_CHAT_TAB_PARTY,
	LF_UI_CHAT_TAB_REALM,
	LF_UI_CHAT_TAB_TRADE,
	LF_UI_CHAT_TAB_CHANNELS
} LfUiChatTab;

GType lf_ui_chat_tab_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_CHAT_TAB (lf_ui_chat_tab_get_type())

/**
 * lf_ui_chat_tab_shows:
 * @tab: a tab
 * @line: a chat line
 *
 * Returns: %TRUE when @tab shows @line (hidden lines never show)
 */
gboolean
lf_ui_chat_tab_shows(
	LfUiChatTab       tab,
	LfOnlineChatLine *line
);

/**
 * lf_ui_chat_window_open:
 * @ui: the UI manager with an online client
 *
 * Returns: %TRUE when open
 */
gboolean
lf_ui_chat_window_open(LfUiManager *ui);

/**
 * lf_ui_chat_window_type:
 * @ui: the UI manager with an online client
 *
 * Opens the input box for one chat line (the "chat" action), labelled
 * with the channel lines without a command go to.
 *
 * Returns: %TRUE when the box opened
 */
gboolean
lf_ui_chat_window_type(LfUiManager *ui);

/**
 * lf_ui_chat_window_submit:
 * @ui: the UI manager with an online client
 * @line: a typed line
 *
 * What the input box does with its line: lf_online_presence_execute(),
 * else the session's macro runner for the slash commands it knows, else
 * (online) the realm as a command for its server-command handlers
 * (M16: U16.2 x U16.5); a refusal goes to the chat log.
 *
 * Returns: %TRUE when the line was taken
 */
gboolean
lf_ui_chat_window_submit(
	LfUiManager *ui,
	const gchar *line
);

/**
 * lf_ui_chat_window_set_tab:
 * @ui: the UI manager
 * @tab: the tab to show
 */
void
lf_ui_chat_window_set_tab(
	LfUiManager *ui,
	LfUiChatTab  tab
);

/**
 * lf_ui_chat_window_get_tab:
 * @ui: the UI manager
 *
 * Returns: the tab shown
 */
LfUiChatTab
lf_ui_chat_window_get_tab(LfUiManager *ui);

/**
 * lf_ui_chat_window_get_rows:
 * @ui: the UI manager
 *
 * Returns: (transfer full): the rows the window shows now (the newest
 *   last), as lf_online_chat_line_format() writes them
 */
gchar **
lf_ui_chat_window_get_rows(LfUiManager *ui);

/**
 * lf_ui_chat_window_click_link:
 * @ui: an #LfUiManager
 * @row: a line row, 0 .. %LF_UI_CHAT_WINDOW_ROWS - 1 (the top first)
 * @link: the link in the row, 0 .. %LF_ONLINE_CHAT_MAX_LINKS - 1
 *
 * The gaps unit (G4): clicks an item link's span: its item tooltip
 * opens (%LF_TOOLTIP_SOURCE_LINK; needs `ui.item-tooltips`).
 *
 * Returns: %TRUE when a tooltip is shown
 */
gboolean
lf_ui_chat_window_click_link(
	LfUiManager *ui,
	guint        row,
	guint        link
);

/**
 * lf_ui_chat_window_click:
 * @ui: the UI manager
 * @part: a button's name without the window's ("TabAll", "TabWhisper",
 *   "Type", "Older", "Newer", "Close", ...)
 *
 * Returns: %TRUE when the button exists, is shown and was clicked
 */
gboolean
lf_ui_chat_window_click(
	LfUiManager *ui,
	const gchar *part
);

G_END_DECLS

#endif /* LF_UI_CHAT_WINDOW_H */
