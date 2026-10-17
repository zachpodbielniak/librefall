/*
 * lf-dev-console.h - the developer console's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  A Quake-style console over libregnum's
 * #LrgDebugConsole: a line runs in a scripting runtime of the macro
 * runner (`debug.console-runtime`, Lua by default) with the whole lf.*
 * API; Lua lines run as tasks of the session's #LrgScriptScheduler, so
 * `lf.wait(2)` inside one waits without holding the frame.  Lines that
 * start with a slash are console commands (/help, /clear, /history,
 * /runtime, /runtimes, /log).  The history is the profile's
 * (`console-history` in its data directory), Tab completes over the
 * lf.* names (lf_script_api_list_function_names()) and the commands,
 * and the log (g_message and worse) is copied into the scrollback.  The
 * console exists only when lf_dev_console_is_enabled().  The drop-down
 * itself is lf-ui-console.h.  See docs/frontend/console.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DEV_CONSOLE_H
#define LF_DEV_CONSOLE_H

#include <glib-object.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_DEV_CONSOLE_HISTORY_FILE:
 *
 * The console history's file name in the profile's data directory.
 */
#define LF_DEV_CONSOLE_HISTORY_FILE "console-history"

/**
 * LF_DEV_CONSOLE_OWNER:
 *
 * The owner tag of the console's tasks.
 */
#define LF_DEV_CONSOLE_OWNER "console"

#define LF_TYPE_DEV_CONSOLE (lf_dev_console_get_type())
G_DECLARE_FINAL_TYPE(LfDevConsole, lf_dev_console, LF, DEV_CONSOLE, GObject)

/**
 * lf_dev_console_is_enabled:
 * @config: the configuration
 *
 * Returns: %TRUE with `debug.console`, and always in debug builds
 */
gboolean
lf_dev_console_is_enabled(LfConfig *config);

/**
 * lf_dev_console_new:
 * @session: the session whose macro runner runs the lines (weak)
 * @history_path: (nullable): the history file, %NULL for the active
 *   profile's %LF_DEV_CONSOLE_HISTORY_FILE
 *
 * Reads the history (an unreadable file is reported in the scrollback
 * and left alone), sets the runtime from `debug.console-runtime` and
 * starts copying the log.
 *
 * Returns: (transfer full): a new console
 */
LfDevConsole *
lf_dev_console_new(
	LfSession   *session,
	const gchar *history_path
);

/**
 * lf_dev_console_attach:
 * @session: a session
 *
 * The session's console, made on first use when
 * lf_dev_console_is_enabled() (object data of @session).
 *
 * Returns: (transfer none) (nullable): the console, %NULL when disabled
 */
LfDevConsole *
lf_dev_console_attach(LfSession *session);

/**
 * lf_dev_console_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the console lf_dev_console_attach()
 *   made
 */
LfDevConsole *
lf_dev_console_get_for_session(LfSession *session);

/**
 * lf_dev_console_get_console:
 * @self: an #LfDevConsole
 *
 * Returns: (transfer none) (type GObject.Object): the #LrgDebugConsole
 */
gpointer
lf_dev_console_get_console(LfDevConsole *self);

/**
 * lf_dev_console_get_runtime:
 * @self: an #LfDevConsole
 *
 * Returns: (transfer none): the runtime lines run in ("lua", ...)
 */
const gchar *
lf_dev_console_get_runtime(LfDevConsole *self);

/**
 * lf_dev_console_set_runtime:
 * @self: an #LfDevConsole
 * @runtime: a macro runtime name ("lua", "python", "pygobject", "js",
 *   "c")
 * @error: return location for a #GError
 *
 * Returns: %TRUE when @runtime is known and this build has it; %FALSE
 *   with %LF_ERROR_INVALID_DATA (unknown) or %LF_ERROR_UNSUPPORTED
 */
gboolean
lf_dev_console_set_runtime(
	LfDevConsole  *self,
	const gchar   *runtime,
	GError       **error
);

/**
 * lf_dev_console_list_runtimes:
 * @self: an #LfDevConsole
 *
 * Returns: (transfer full): the runtimes this build has
 */
gchar **
lf_dev_console_list_runtimes(LfDevConsole *self);

/**
 * lf_dev_console_run:
 * @self: an #LfDevConsole
 * @line: a line as typed
 * @error: return location for a #GError
 *
 * Executes @line: a slash command, or code in the runtime.  Lua code is
 * tried as an expression first (`1 + 2` prints 3), else as statements,
 * and runs as a task of the scheduler (owner %LF_DEV_CONSOLE_OWNER)
 * from the next frame: its values and errors are printed when it
 * finishes.  Other runtimes run at once.  The line joins the history,
 * which is written to the history file.
 *
 * Returns: (transfer full) (nullable): what was printed at once, %NULL
 *   with an error (also printed)
 */
gchar *
lf_dev_console_run(
	LfDevConsole  *self,
	const gchar   *line,
	GError       **error
);

/**
 * lf_dev_console_print:
 * @self: an #LfDevConsole
 * @text: a line
 * @is_error: whether it is an error line
 *
 * Adds a line to the scrollback (`lf.console.print`).
 */
void
lf_dev_console_print(
	LfDevConsole *self,
	const gchar  *text,
	gboolean      is_error
);

/**
 * lf_dev_console_get_lines:
 * @self: an #LfDevConsole
 * @count: the most lines, newest last (0 for every line)
 *
 * The scrollback with the log copied so far; commands as typed get a
 * "> " in front, errors "! ".
 *
 * Returns: (transfer full): the lines
 */
gchar **
lf_dev_console_get_lines(
	LfDevConsole *self,
	guint         count
);

/**
 * lf_dev_console_complete:
 * @self: an #LfDevConsole
 * @line: the input line
 *
 * Returns: (transfer full): the candidates for @line's last word: lf.*
 *   names and slash commands
 */
gchar **
lf_dev_console_complete(
	LfDevConsole *self,
	const gchar  *line
);

/**
 * lf_dev_console_complete_line:
 * @self: an #LfDevConsole
 * @line: the input line
 *
 * Returns: (transfer full): @line extended by the candidates' common
 *   prefix (the Tab key)
 */
gchar *
lf_dev_console_complete_line(
	LfDevConsole *self,
	const gchar  *line
);

/**
 * lf_dev_console_history_previous:
 * @self: an #LfDevConsole
 *
 * Returns: (transfer none) (nullable): the older entry (Up)
 */
const gchar *
lf_dev_console_history_previous(LfDevConsole *self);

/**
 * lf_dev_console_history_next:
 * @self: an #LfDevConsole
 *
 * Returns: (transfer none) (nullable): the newer entry, %NULL past the
 *   newest (Down)
 */
const gchar *
lf_dev_console_history_next(LfDevConsole *self);

/**
 * lf_dev_console_get_history:
 * @self: an #LfDevConsole
 *
 * Returns: (transfer full): the history, oldest first
 */
gchar **
lf_dev_console_get_history(LfDevConsole *self);

/**
 * lf_dev_console_get_history_path:
 * @self: an #LfDevConsole
 *
 * Returns: (transfer none): the history file
 */
const gchar *
lf_dev_console_get_history_path(LfDevConsole *self);

/**
 * lf_dev_console_get_running:
 * @self: an #LfDevConsole
 *
 * Returns: the console's tasks that have not finished
 */
guint
lf_dev_console_get_running(LfDevConsole *self);

/**
 * lf_dev_console_is_open:
 * @self: an #LfDevConsole
 *
 * Returns: %TRUE while the drop-down shows
 */
gboolean
lf_dev_console_is_open(LfDevConsole *self);

/**
 * lf_dev_console_set_open:
 * @self: an #LfDevConsole
 * @open: whether the drop-down shows
 */
void
lf_dev_console_set_open(
	LfDevConsole *self,
	gboolean      open
);

G_END_DECLS

#endif /* LF_DEV_CONSOLE_H */
