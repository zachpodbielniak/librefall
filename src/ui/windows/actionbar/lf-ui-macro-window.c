/*
 * lf-ui-macro-window.c - the macro window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  Our own layout after World of Warcraft's macro window,
 * on the 320x200 panel, its contents in the top 160 units so the action
 * bars (raised while it is open) stay free below:
 *
 *   MacroWindow > MacroWindowPanel
 *     > ...Back, ...Title, ...Close
 *     > ...Character / ...Account      the two lists (tabs)
 *     > ...Row0 .. Row9, ...Up, ...Down the macros of the tab
 *     > ...Name                        the name (click to type)
 *     > ...Icon (+IconImage)           the icon (a click picks the next)
 *     > ...Runtime                     the runtime of /run (a click cycles
 *                                      through the ones this build has)
 *     > ...Body (+BodyText)            the body (click to type; Enter is a
 *                                      new line, Escape ends typing)
 *     > ...New ...Save ...Delete ...Run ...Place
 *     > ...Status                      the last result or refusal
 *
 * The view state lives on the manager as object data.  A body that does
 * not parse is not saved; the status line says why (the line and the
 * problem).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "ui/windows/actionbar/lf-ui-actionbar-private.h"

#include <libregnum.h>
#include <string.h>

#define MW_STATE_KEY   "lf-ui-macro-window"
#define LIST_X         (6.0f)
#define LIST_Y         (28.0f)
#define LIST_W         (110.0f)
#define ROW_H          (10.0f)
#define EDIT_X         (124.0f)
#define EDIT_W         (190.0f)
#define BODY_Y         (58.0f)
#define BODY_H         (80.0f)
#define BODY_LINES     (9)
#define NAME_MAX_BYTES (48)

enum {
	ACT_ROW = 0,          /* + row */
	ACT_CHARACTER = 100,
	ACT_ACCOUNT,
	ACT_UP,
	ACT_DOWN,
	ACT_NAME,
	ACT_ICON,
	ACT_RUNTIME,
	ACT_BODY,
	ACT_NEW,
	ACT_SAVE,
	ACT_DELETE,
	ACT_RUN,
	ACT_PLACE,
	ACT_CLOSE
};

typedef enum {
	TYPING_NONE,
	TYPING_NAME,
	TYPING_BODY
} Typing;

typedef struct {
	LfUserMacroScope  scope;
	guint             first;
	gchar            *selected;   /* the id edited, NULL for a new macro */
	GString          *name;
	GString          *body;
	gint              icon;       /* spell icon index, -1 none */
	gchar            *runtime;
	Typing            typing;
	gchar            *status;
} MacroState;

static const gchar *const runtimes[] = { "lua", "python", "pygobject", "js", "c" };

static void
macro_state_free(gpointer data)
{
	MacroState *state;

	state = (MacroState *)data;
	g_free(state->selected);
	g_string_free(state->name, TRUE);
	g_string_free(state->body, TRUE);
	g_free(state->runtime);
	g_free(state->status);
	g_free(state);
}

static MacroState *
macro_state(LfUiManager *ui)
{
	return (MacroState *)g_object_get_data(G_OBJECT(ui), MW_STATE_KEY);
}

static LfMacroRunner *
session_runner(LfSession *session)
{
	return session != NULL ? lf_macro_runner_get_for_session(session) : NULL;
}

static void
set_status(
	MacroState  *state,
	const gchar *status
){
	g_free(state->status);
	state->status = g_strdup(status);
}

/* the editor shows @macro (NULL: an empty new one) */
static void
load_editor(
	MacroState  *state,
	LfUserMacro *macro
){
	const gchar *icon;

	g_clear_pointer(&state->selected, g_free);
	g_string_truncate(state->name, 0);
	g_string_truncate(state->body, 0);
	state->icon = -1;
	g_free(state->runtime);
	state->runtime = g_strdup(LF_USER_MACRO_DEFAULT_RUNTIME);
	state->typing = TYPING_NONE;
	if (macro == NULL)
		return;
	state->selected = g_strdup(lf_user_macro_get_id(macro));
	g_string_assign(state->name, lf_user_macro_get_name(macro));
	g_string_assign(state->body, lf_user_macro_get_body(macro));
	icon = lf_user_macro_get_icon(macro);
	if (icon != NULL && g_str_has_prefix(icon, "spell:"))
		state->icon = (gint)g_ascii_strtoll(icon + strlen("spell:"), NULL, 10);
	g_free(state->runtime);
	state->runtime = g_strdup(lf_user_macro_get_runtime(macro));
}

/* the last BODY_LINES lines of the body, a cursor while it is typed */
static gchar *
body_view(MacroState *state)
{
	g_auto(GStrv) lines = NULL;
	GString *view;
	guint count;
	guint first;
	guint i;

	lines = g_strsplit(state->body->str, "\n", -1);
	count = g_strv_length(lines);
	first = count > BODY_LINES ? count - BODY_LINES : 0;
	view = g_string_new(NULL);
	for (i = first; i < count; i++) {
		g_autofree gchar *line = NULL;

		/* long lines are cut to the box (the whole line is kept) */
		line = g_utf8_substring(lines[i], 0, MIN(g_utf8_strlen(lines[i], -1), 44));
		if (i > first)
			g_string_append_c(view, '\n');
		g_string_append(view, line);
	}
	if (state->typing == TYPING_BODY)
		g_string_append_c(view, '_');
	if (view->len == 0)
		g_string_assign(view, LF_N("(click to write the macro: /cast, /use, /run ...)"));
	return g_string_free(view, FALSE);
}

static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *body = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *icon = NULL;
	LfUserMacroBook *book;
	LfMacroRunner *runner;
	MacroState *state;
	guint count;
	guint i;

	state = macro_state(w->ui);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	runner = session_runner(session);
	book = runner != NULL ? lf_macro_runner_get_book(runner) : NULL;
	count = book != NULL ? lf_user_macro_book_get_count(book, state->scope) : 0;
	if (state->first >= count)
		state->first = count > LF_UI_MACRO_WINDOW_ROWS ? count - LF_UI_MACRO_WINDOW_ROWS : 0;

	lf_ui_win_set_text(w, "MacroWindowTitle", LF_N("Macros"));
	lf_ui_win_set_text(w, "MacroWindowCharacterLabel",
	                   state->scope == LF_USER_MACRO_SCOPE_CHARACTER ? LF_N("> Character") : LF_N("Character"));
	lf_ui_win_set_text(w, "MacroWindowAccountLabel",
	                   state->scope == LF_USER_MACRO_SCOPE_ACCOUNT ? LF_N("> Account") : LF_N("Account"));

	/* --- the list --- */
	for (i = 0; i < LF_UI_MACRO_WINDOW_ROWS; i++) {
		g_autofree gchar *text_name = g_strdup_printf("MacroWindowRow%uText", i);
		g_autofree gchar *back_name = g_strdup_printf("MacroWindowRow%uBack", i);
		LfUserMacro *macro;

		macro = book != NULL ? lf_user_macro_book_get_nth(book, state->scope, state->first + i) : NULL;
		lf_ui_win_set_text(w, text_name, macro != NULL ? lf_user_macro_get_name(macro) : NULL);
		lf_ui_win_set_shown(w, back_name, macro != NULL && state->selected != NULL &&
		                                  strcmp(lf_user_macro_get_id(macro), state->selected) == 0);
	}

	/* --- the editor --- */
	name = g_strdup_printf("Name: %s%s", state->name->str, state->typing == TYPING_NAME ? "_" : "");
	lf_ui_win_set_text(w, "MacroWindowNameText", name);
	icon = state->icon >= 0 ? lf_ui_magic_icon_source(w, state->icon) : NULL;
	lf_ui_win_set_source(w, "MacroWindowIconImage", icon);
	lf_ui_win_set_shown(w, "MacroWindowIconImage", icon != NULL);
	lf_ui_win_set_text(w, "MacroWindowIconText", icon != NULL ? NULL : LF_N("Icon"));
	{
		g_autofree gchar *runtime = g_strdup_printf("Runtime: %s", state->runtime);

		lf_ui_win_set_text(w, "MacroWindowRuntimeText", runtime);
	}
	body = body_view(state);
	lf_ui_win_set_text(w, "MacroWindowBodyText", body);
	lf_ui_win_set_text(w, "MacroWindowStatus", state->status);
}

static void
set_typing(
	LfUiWindows *w,
	MacroState  *state,
	Typing       typing
){
	LfUiFrame *root;

	state->typing = typing;
	root = lf_ui_manager_get_frame(w->ui, LF_UI_MACRO_WINDOW_NAME);
	if (typing != TYPING_NONE && root != NULL)
		lf_ui_manager_set_focus(w->ui, root);
	else if (typing == TYPING_NONE && root != NULL && lf_ui_manager_get_focus(w->ui) == root)
		lf_ui_manager_set_focus(w->ui, NULL);
}

/* saves the editor: a new macro or the selected one */
static void
save_editor(
	LfUiWindows *w,
	MacroState  *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfMacroProgram) program = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *icon = NULL;
	LfMacroRunner *runner;
	LfUserMacro *macro;

	session = lf_ui_windows_get_session(w);
	runner = session_runner(session);
	if (runner == NULL)
		return;
	program = lf_macro_program_parse(state->body->str, &error);
	if (program == NULL) {
		set_status(state, error->message);
		return;
	}
	icon = state->icon >= 0 ? g_strdup_printf("spell:%d", state->icon) : NULL;
	if (state->selected != NULL)
		macro = lf_user_macro_book_update(lf_macro_runner_get_book(runner), state->selected, state->name->str,
		                                  icon, state->body->str, state->runtime, &error);
	else
		macro = lf_user_macro_book_create(lf_macro_runner_get_book(runner), state->scope, state->name->str,
		                                  icon, state->body->str, state->runtime, &error);
	if (macro == NULL) {
		set_status(state, error->message);
		return;
	}
	g_free(state->selected);
	state->selected = g_strdup(lf_user_macro_get_id(macro));
	set_status(state, LF_N("Saved."));
}

static void
next_runtime(
	LfMacroRunner *runner,
	MacroState    *state
){
	guint start;
	guint i;

	start = 0;
	for (i = 0; i < G_N_ELEMENTS(runtimes); i++) {
		if (g_strcmp0(runtimes[i], state->runtime) == 0)
			start = i;
	}
	for (i = 1; i <= G_N_ELEMENTS(runtimes); i++) {
		const gchar *candidate;

		candidate = runtimes[(start + i) % G_N_ELEMENTS(runtimes)];
		if (runner != NULL && lf_macro_runner_runtime_is_available(runner, candidate)) {
			g_free(state->runtime);
			state->runtime = g_strdup(candidate);
			return;
		}
	}
}

static void
macro_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfUserMacroBook *book;
	LfMacroRunner *runner;
	MacroState *state;

	(void)args;
	state = macro_state(w->ui);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	runner = session_runner(session);
	book = runner != NULL ? lf_macro_runner_get_book(runner) : NULL;
	if (id != ACT_NAME && id != ACT_BODY && state->typing != TYPING_NONE)
		set_typing(w, state, TYPING_NONE);

	if (id >= ACT_ROW && id < ACT_ROW + LF_UI_MACRO_WINDOW_ROWS) {
		LfUserMacro *macro;

		macro = book != NULL ? lf_user_macro_book_get_nth(book, state->scope, state->first + (guint)id) : NULL;
		if (macro != NULL) {
			load_editor(state, macro);
			set_status(state, NULL);
		}
	} else {
		switch (id) {
		case ACT_CHARACTER:
		case ACT_ACCOUNT:
			state->scope = id == ACT_ACCOUNT ? LF_USER_MACRO_SCOPE_ACCOUNT : LF_USER_MACRO_SCOPE_CHARACTER;
			state->first = 0;
			load_editor(state, NULL);
			set_status(state, NULL);
			break;
		case ACT_UP:
			if (state->first > 0)
				state->first--;
			break;
		case ACT_DOWN:
			if (book != NULL && state->first + LF_UI_MACRO_WINDOW_ROWS < lf_user_macro_book_get_count(book, state->scope))
				state->first++;
			break;
		case ACT_NAME:
			set_typing(w, state, state->typing == TYPING_NAME ? TYPING_NONE : TYPING_NAME);
			break;
		case ACT_BODY:
			set_typing(w, state, state->typing == TYPING_BODY ? TYPING_NONE : TYPING_BODY);
			break;
		case ACT_ICON:
			state->icon = state->icon + 1 >= lf_ui_magic_icon_count(w) ? -1 : state->icon + 1;
			break;
		case ACT_RUNTIME:
			next_runtime(runner, state);
			break;
		case ACT_NEW:
			load_editor(state, NULL);
			set_status(state, LF_N("A new macro: give it a name and a body, then Save."));
			break;
		case ACT_SAVE:
			save_editor(w, state);
			break;
		case ACT_DELETE:
			if (book != NULL && state->selected != NULL && lf_user_macro_book_remove(book, state->selected)) {
				load_editor(state, NULL);
				set_status(state, LF_N("Deleted."));
			}
			break;
		case ACT_RUN:
			if (runner == NULL)
				break;
			if ((state->selected != NULL ? lf_macro_runner_run(runner, state->selected, &error)
			                             : lf_macro_runner_run_text(runner, state->name->str, state->body->str,
			                                                        state->runtime, &error)) == 0)
				set_status(state, error->message);
			else
				set_status(state, LF_N("Running: it starts when the window closes."));
			break;
		case ACT_PLACE:
			if (state->selected == NULL) {
				set_status(state, LF_N("Save the macro first."));
				break;
			}
			if (lf_ui_action_bars_pick_up(w->ui, LF_ACTION_SLOT_KIND_MACRO, state->selected))
				set_status(state, LF_N("Click a button of a bar to put the macro there."));
			break;
		case ACT_CLOSE:
		default:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_MACROS);
			return;
		}
	}
	refresh(w);
}

/* typing; Enter is a new line in the body and ends the name */
static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	MacroState *state;
	const gchar *key;
	GString *field;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = macro_state(w->ui);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (state != NULL && key != NULL && state->typing != TYPING_NONE) {
		field = state->typing == TYPING_NAME ? state->name : state->body;
		if (g_ascii_strcasecmp(key, "Escape") == 0) {
			set_typing(w, state, TYPING_NONE);
		} else if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
			if (state->typing == TYPING_NAME)
				set_typing(w, state, TYPING_NONE);
			else if (field->len < LF_USER_MACRO_BODY_MAX)
				g_string_append_c(field, '\n');
		} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
			if (field->len > 0) {
				const gchar *last;

				last = g_utf8_find_prev_char(field->str, field->str + field->len);
				g_string_truncate(field, last != NULL ? (gsize)(last - field->str) : 0);
			}
		} else if (g_ascii_strcasecmp(key, "Space") == 0) {
			g_string_append_c(field, ' ');
		} else if (g_ascii_strcasecmp(key, "Tab") == 0) {
			if (state->typing == TYPING_BODY)
				g_string_append(field, "  ");
		} else if (g_utf8_strlen(key, -1) == 1 && g_unichar_isprint(g_utf8_get_char(key))) {
			gsize limit;

			limit = state->typing == TYPING_NAME ? NAME_MAX_BYTES : LF_USER_MACRO_BODY_MAX;
			if (field->len + strlen(key) <= limit)
				g_string_append(field, key);
		}
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	MacroState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = macro_state(w->ui);
	if (state != NULL) {
		set_typing(w, state, TYPING_NONE);
		set_status(state, NULL);
		refresh(w);
	}
	/* the bars show above the window: Place drops onto them */
	lf_ui_action_bars_set_raised(w->ui, TRUE);
	lf_ui_windows_state_unref(w);
}

static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	MacroState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = macro_state(w->ui);
	if (state != NULL && state->typing != TYPING_NONE)
		set_typing(w, state, TYPING_NONE);
	lf_ui_action_bars_set_raised(w->ui, FALSE);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *label,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	if (label != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(frame), label);
	lf_ui_win_on_click(frame, w, macro_action, id);
	return frame;
}

static LfUiFrame *
fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	gfloat        a,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, a);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	/* levels are absolute: above the parent's backs and buttons */
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	return frame;
}

LfUiFrame *
lf_ui_macro_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	static const struct {
		const gchar *name;
		const gchar *text;
		gfloat       x;
		gfloat       width;
		gint         id;
	} row_buttons[] = {
		{ "MacroWindowNew", LF_N("New"), EDIT_X, 34.0f, ACT_NEW },
		{ "MacroWindowSave", LF_N("Save"), EDIT_X + 38.0f, 34.0f, ACT_SAVE },
		{ "MacroWindowDelete", LF_N("Delete"), EDIT_X + 76.0f, 40.0f, ACT_DELETE },
		{ "MacroWindowRun", LF_N("Run"), EDIT_X + 120.0f, 30.0f, ACT_RUN },
		{ "MacroWindowPlace", LF_N("Place"), EDIT_X + 154.0f, 36.0f, ACT_PLACE }
	};
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	MacroState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_MACRO_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_MACRO_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(MacroState, 1);
	state->scope = LF_USER_MACRO_SCOPE_CHARACTER;
	state->name = g_string_new(NULL);
	state->body = g_string_new(NULL);
	state->icon = -1;
	state->runtime = g_strdup(LF_USER_MACRO_DEFAULT_RUNTIME);
	g_object_set_data_full(G_OBJECT(ui), MW_STATE_KEY, state, macro_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_MACRO_WINDOW_NAME, 0.35f, &panel, &local);
	if (root != NULL)
		lf_ui_frame_set_keyboard_enabled(root, TRUE);
	fill(w, panel, "MacroWindowRim", 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, 162.0f, 0.55f, 0.42f, 0.18f, 1.0f, &local);
	fill(w, panel, "MacroWindowBack", 1.0f, 1.0f, LF_UI_WIN_NATIVE_W - 2.0f, 160.0f, 0.12f, 0.09f, 0.07f, 0.97f,
	     &local);
	child = lf_ui_win_make(w, "FontString", "MacroWindowTitle", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 3.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.78f, 0.25f, 1.0f);
	}
	button(w, panel, "MacroWindowClose", LF_N("Close"), 284.0f, 2.0f, 30.0f, 10.0f, ACT_CLOSE, &local);

	/* --- the tabs and the list --- */
	button(w, panel, "MacroWindowCharacter", NULL, LIST_X, 15.0f, 54.0f, 10.0f, ACT_CHARACTER, &local);
	label(w, panel, "MacroWindowCharacterLabel", LIST_X + 2.0f, 16.0f, 52.0f, 9.0f, &local);
	button(w, panel, "MacroWindowAccount", NULL, LIST_X + 56.0f, 15.0f, 54.0f, 10.0f, ACT_ACCOUNT, &local);
	label(w, panel, "MacroWindowAccountLabel", LIST_X + 58.0f, 16.0f, 52.0f, 9.0f, &local);
	fill(w, panel, "MacroWindowListBack", LIST_X - 1.0f, LIST_Y - 1.0f, LIST_W + 2.0f,
	     ROW_H * (gfloat)LF_UI_MACRO_WINDOW_ROWS + 2.0f, 0.07f, 0.05f, 0.04f, 1.0f, &local);
	for (i = 0; i < LF_UI_MACRO_WINDOW_ROWS && local == NULL; i++) {
		g_autofree gchar *name = g_strdup_printf("MacroWindowRow%u", i);
		g_autofree gchar *back = g_strdup_printf("MacroWindowRow%uBack", i);
		g_autofree gchar *text = g_strdup_printf("MacroWindowRow%uText", i);
		LfUiFrame *row;

		row = button(w, panel, name, NULL, LIST_X, LIST_Y + ROW_H * (gfloat)i, LIST_W, ROW_H,
		             ACT_ROW + (gint)i, &local);
		if (row == NULL)
			break;
		child = fill(w, row, back, 0.0f, 0.0f, LIST_W, ROW_H, 0.45f, 0.35f, 0.15f, 0.55f, &local);
		if (child != NULL)
			lf_ui_frame_hide(child);
		label(w, row, text, 2.0f, 1.0f, LIST_W - 4.0f, ROW_H - 1.0f, &local);
	}
	button(w, panel, "MacroWindowUp", LF_N("Up"), LIST_X, LIST_Y + 102.0f, 54.0f, 10.0f, ACT_UP, &local);
	button(w, panel, "MacroWindowDown", LF_N("Down"), LIST_X + 56.0f, LIST_Y + 102.0f, 54.0f, 10.0f, ACT_DOWN, &local);

	/* --- the editor --- */
	button(w, panel, "MacroWindowName", NULL, EDIT_X, 15.0f, EDIT_W, 10.0f, ACT_NAME, &local);
	label(w, panel, "MacroWindowNameText", EDIT_X + 2.0f, 16.0f, EDIT_W - 4.0f, 9.0f, &local);
	child = button(w, panel, "MacroWindowIcon", NULL, EDIT_X, 28.0f, 26.0f, 26.0f, ACT_ICON, &local);
	if (child != NULL) {
		fill(w, child, "MacroWindowIconBack", 0.0f, 0.0f, 26.0f, 26.0f, 0.3f, 0.24f, 0.12f, 1.0f, &local);
		child = lf_ui_win_make(w, "Texture", "MacroWindowIconImage", child, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 5.0f, 5.0f, 16.0f, 16.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(child) + 2);
		}
	}
	label(w, panel, "MacroWindowIconText", EDIT_X + 5.0f, 37.0f, 20.0f, 9.0f, &local);
	button(w, panel, "MacroWindowRuntime", NULL, EDIT_X + 30.0f, 28.0f, 90.0f, 10.0f, ACT_RUNTIME, &local);
	label(w, panel, "MacroWindowRuntimeText", EDIT_X + 32.0f, 29.0f, 88.0f, 9.0f, &local);
	child = label(w, panel, "MacroWindowHelp", EDIT_X + 30.0f, 41.0f, 160.0f, 9.0f, &local);
	if (child != NULL) {
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.65f, 0.6f, 0.5f, 1.0f);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_N("[combat] [mod:shift] [@target] ..."));
	}
	child = button(w, panel, "MacroWindowBody", NULL, EDIT_X, BODY_Y, EDIT_W, BODY_H, ACT_BODY, &local);
	if (child != NULL)
		fill(w, child, "MacroWindowBodyBack", 0.0f, 0.0f, EDIT_W, BODY_H, 0.06f, 0.05f, 0.04f, 1.0f, &local);
	label(w, panel, "MacroWindowBodyText", EDIT_X + 2.0f, BODY_Y + 1.0f, EDIT_W - 4.0f, BODY_H - 2.0f, &local);
	for (i = 0; i < G_N_ELEMENTS(row_buttons); i++)
		button(w, panel, row_buttons[i].name, row_buttons[i].text, row_buttons[i].x, BODY_Y + BODY_H + 3.0f,
		       row_buttons[i].width, 10.0f, row_buttons[i].id, &local);
	child = label(w, panel, "MacroWindowStatus", LIST_X, 150.0f, 308.0f, 9.0f, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.85f, 0.4f, 1.0f);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_MACRO_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), MW_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

/* --- script and test entry points --- */

gboolean
lf_ui_macro_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	full = g_strdup_printf("%s%s", LF_UI_MACRO_WINDOW_NAME, part);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gboolean
lf_ui_macro_window_type(
	LfUiManager *ui,
	const gchar *field,
	const gchar *text
){
	LfUiWindows *w;
	MacroState *state;
	const gchar *p;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(field != NULL && text != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = macro_state(ui);
	if (w == NULL || state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MACROS))
		return FALSE;
	if (strcmp(field, "name") == 0)
		set_typing(w, state, TYPING_NAME);
	else if (strcmp(field, "body") == 0)
		set_typing(w, state, TYPING_BODY);
	else
		return FALSE;
	/* each character as the keyboard delivers it to the focused window */
	for (p = text; *p != '\0'; p = g_utf8_next_char(p)) {
		gchar key[8];
		gint length;

		if (*p == '\n') {
			lf_ui_manager_key(ui, LF_N("Enter"), TRUE);
			continue;
		}
		length = g_unichar_to_utf8(g_utf8_get_char(p), key);
		key[length] = '\0';
		lf_ui_manager_key(ui, key, TRUE);
	}
	refresh(w);
	return TRUE;
}

const gchar *
lf_ui_macro_window_get_status(LfUiManager *ui)
{
	MacroState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	state = macro_state(ui);
	return state != NULL ? state->status : NULL;
}

const gchar *
lf_ui_macro_window_get_selected(LfUiManager *ui)
{
	MacroState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	state = macro_state(ui);
	return state != NULL ? state->selected : NULL;
}

gboolean
lf_ui_macro_window_select(
	LfUiManager *ui,
	const gchar *id
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	MacroState *state;
	LfMacroRunner *runner;
	LfUserMacro *macro;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = macro_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	session = lf_ui_windows_get_session(w);
	runner = session_runner(session);
	macro = runner != NULL && id != NULL ? lf_user_macro_book_get(lf_macro_runner_get_book(runner), id) : NULL;
	if (id != NULL && macro == NULL)
		return FALSE;
	if (macro != NULL)
		state->scope = lf_user_macro_get_scope(macro);
	load_editor(state, macro);
	refresh(w);
	return TRUE;
}
