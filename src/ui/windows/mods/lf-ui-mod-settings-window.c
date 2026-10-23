/*
 * lf-ui-mod-settings-window.c - one mod's settings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  A 320x200 panel: the mod's name, ten setting rows a
 * page, the description of the row clicked last, and the page, reset
 * and close buttons.  The window is built the first time it opens (the
 * Mods page and scripts open it on demand), on the windows state the
 * game installed, so it needs no line in lf_ui_windows_install().  The
 * store comes from the game (lf_game_set_mod_host()).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <math.h>
#include <string.h>

#define MSW_STATE_KEY "lf-ui-mod-settings-window"
#define MSW_STORE_KEY "lf-ui-mod-settings-store"

/* the longest text setting the window types */
#define MSW_TEXT_MAX (256)

#define ROW_TOP    (24.0f)
#define ROW_H      (14.0f)
#define BUTTON_H   (10.0f)

enum {
	ACT_VALUE = 0,
	ACT_LESS = 100,
	ACT_MORE = 200,
	ACT_PREVIOUS = 300,
	ACT_NEXT,
	ACT_RESET,
	ACT_CLOSE
};

typedef struct {
	gchar *mod;       /* the mod shown */
	guint  page;
	gint   selected;  /* the setting index clicked last, -1 none */
	gchar *status;
	gint     editing;   /* G7: the text setting being typed, -1 none */
	GString *draft;     /* ... and what has been typed */
} MswState;

static void
msw_state_free(gpointer data)
{
	MswState *state;

	state = (MswState *)data;
	g_free(state->mod);
	g_free(state->status);
	if (state->draft != NULL)
		g_string_free(state->draft, TRUE);
	g_free(state);
}

static MswState *
msw_state(LfUiManager *ui)
{
	return (MswState *)g_object_get_data(G_OBJECT(ui), MSW_STATE_KEY);
}

void
lf_ui_mod_settings_window_set_store(
	LfUiManager   *ui,
	LfModSettings *settings
){
	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(settings == NULL || LF_IS_MOD_SETTINGS(settings));

	g_object_set_data_full(G_OBJECT(ui), MSW_STORE_KEY,
	                       settings != NULL ? g_object_ref(settings) : NULL, g_object_unref);
}

LfModSettings *
lf_ui_mod_settings_window_get_store(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	return (LfModSettings *)g_object_get_data(G_OBJECT(ui), MSW_STORE_KEY);
}

/* the schema of the mod shown, NULL when there is none */
static GPtrArray *
shown_schema(
	LfUiManager *ui,
	MswState    *state
){
	LfModSettings *store;

	store = lf_ui_mod_settings_window_get_store(ui);
	return store != NULL && state != NULL ? lf_mod_settings_get_schema(store, state->mod) : NULL;
}

/* --- refresh --- */

static void
refresh(LfUiWindows *w)
{
	g_autofree gchar *title = NULL;
	LfModSettings *store;
	GPtrArray *schema;
	MswState *state;
	const gchar *name;
	guint pages;
	guint row;

	state = msw_state(w->ui);
	store = lf_ui_mod_settings_window_get_store(w->ui);
	schema = shown_schema(w->ui, state);
	if (state == NULL || store == NULL)
		return;

	pages = schema != NULL ? MAX(1u, (schema->len + LF_UI_MOD_SETTINGS_WINDOW_ROWS - 1) /
	                                 LF_UI_MOD_SETTINGS_WINDOW_ROWS) : 1u;
	state->page = MIN(state->page, pages - 1);
	/* dfmod-settings: a bundle shows its title, not its id */
	name = lf_mod_settings_get_title(store, state->mod);
	if (name == NULL)
		name = state->mod;
	title = pages > 1 ? g_strdup_printf(LF_TR("Settings: %s (%u/%u)"), name, state->page + 1, pages)
	                  : g_strdup_printf("Settings: %s", name);
	lf_ui_win_set_text(w, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Title"), title);

	for (row = 0; row < LF_UI_MOD_SETTINGS_WINDOW_ROWS; row++) {
		g_autofree gchar *label = g_strdup_printf("%sRow%uLabel", LF_UI_MOD_SETTINGS_WINDOW_NAME, row);
		g_autofree gchar *value = g_strdup_printf("%sRow%uValue", LF_UI_MOD_SETTINGS_WINDOW_NAME, row);
		g_autofree gchar *less = g_strdup_printf("%sRow%uLess", LF_UI_MOD_SETTINGS_WINDOW_NAME, row);
		g_autofree gchar *more = g_strdup_printf("%sRow%uMore", LF_UI_MOD_SETTINGS_WINDOW_NAME, row);
		g_autofree gchar *text = NULL;
		LfModSetting *setting;
		LfModSettingKind kind;
		LfUiFrame *button;
		guint index;
		gboolean numeric;

		index = state->page * LF_UI_MOD_SETTINGS_WINDOW_ROWS + row;
		setting = schema != NULL && index < schema->len
		          ? (LfModSetting *)g_ptr_array_index(schema, index) : NULL;
		lf_ui_win_set_shown(w, label, setting != NULL);
		lf_ui_win_set_shown(w, value, setting != NULL);
		kind = setting != NULL ? lf_mod_setting_get_kind(setting) : LF_MOD_SETTING_KIND_STRING;
		numeric = setting != NULL && (kind == LF_MOD_SETTING_KIND_INT || kind == LF_MOD_SETTING_KIND_FLOAT);
		lf_ui_win_set_shown(w, less, numeric);
		lf_ui_win_set_shown(w, more, numeric);
		if (setting == NULL)
			continue;
		lf_ui_win_set_text(w, label, lf_mod_setting_get_label(setting));
		if (state->editing >= 0 && (guint)state->editing == index && state->draft != NULL)
			text = g_strdup_printf("%s_", state->draft->str);
		else
			text = lf_mod_settings_get_text(store, state->mod, lf_mod_setting_get_name(setting));
		button = lf_ui_win_get(w, value, LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button), text != NULL ? text : "");
	}

	/* the status line: a change's error, else the selection's description */
	if (state->status != NULL) {
		lf_ui_win_set_text(w, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Status"), state->status);
	} else if (schema != NULL && state->selected >= 0 && (guint)state->selected < schema->len) {
		const gchar *description;

		description = lf_mod_setting_get_description((LfModSetting *)g_ptr_array_index(schema,
		                                                                                (guint)state->selected));
		lf_ui_win_set_text(w, LF_UI_MOD_SETTINGS_WINDOW_NAME "Status", description != NULL ? description : "");
	} else {
		lf_ui_win_set_text(w, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Status"),
		                   schema == NULL || schema->len == 0 ? "This mod has no settings." : "");
	}
	lf_ui_win_set_shown(w, LF_UI_MOD_SETTINGS_WINDOW_NAME "Previous", state->page > 0);
	lf_ui_win_set_shown(w, LF_UI_MOD_SETTINGS_WINDOW_NAME "Next", state->page + 1 < pages);
}

/* --- changing a value --- */

/* G7: leaves the text being typed (committed or not) and gives the keyboard back */
static void
stop_editing(
	LfUiWindows *w,
	MswState    *state
){
	LfUiFrame *root;

	state->editing = -1;
	if (state->draft != NULL)
		g_string_truncate(state->draft, 0);
	root = lf_ui_manager_get_frame(w->ui, LF_UI_MOD_SETTINGS_WINDOW_NAME);
	if (root != NULL && lf_ui_manager_get_focus(w->ui) == root)
		lf_ui_manager_set_focus(w->ui, NULL);
}

static void
set_status(
	MswState    *state,
	const gchar *text
){
	g_free(state->status);
	state->status = g_strdup(text);
}

/* the next choice of an enum, the other value of a bool */
static GVariant *
next_value(
	LfModSetting *setting,
	GVariant     *value
){
	const gchar * const *choices;
	guint i;

	switch (lf_mod_setting_get_kind(setting)) {
	case LF_MOD_SETTING_KIND_BOOL:
		return g_variant_new_boolean(!g_variant_get_boolean(value));
	case LF_MOD_SETTING_KIND_ENUM:
		choices = lf_mod_setting_get_choices(setting);
		for (i = 0; choices[i] != NULL; i++) {
			if (g_strcmp0(choices[i], g_variant_get_string(value, NULL)) == 0)
				return g_variant_new_string(choices[i + 1] != NULL ? choices[i + 1] : choices[0]);
		}
		return g_variant_new_string(choices[0]);
	case LF_MOD_SETTING_KIND_INT:
	case LF_MOD_SETTING_KIND_FLOAT:
	case LF_MOD_SETTING_KIND_STRING:
	default:
		return NULL;
	}
}

/* a number moved one step (@direction -1 or 1), clamped into its range */
static GVariant *
stepped_value(
	LfModSetting *setting,
	GVariant     *value,
	gint          direction
){
	gdouble minimum;
	gdouble maximum;
	gdouble step;
	gdouble number;

	lf_mod_setting_get_range(setting, &minimum, &maximum);
	if (lf_mod_setting_get_kind(setting) == LF_MOD_SETTING_KIND_INT) {
		step = 1.0;
		if (isfinite(maximum - minimum) && maximum - minimum > 40.0)
			step = floor((maximum - minimum) / 20.0);
		number = (gdouble)g_variant_get_int64(value) + step * (gdouble)direction;
		return g_variant_new_int64((gint64)CLAMP(number, minimum, maximum));
	}
	step = isfinite(maximum - minimum) && maximum - minimum < 1e9 ? (maximum - minimum) / 20.0 : 0.1;
	if (step <= 0.0)
		step = 0.1;
	number = g_variant_get_double(value) + step * (gdouble)direction;
	/* keep two decimals: the window shows values people type */
	number = floor(number * 100.0 + 0.5) / 100.0;
	return g_variant_new_double(CLAMP(number, minimum, maximum));
}

static void
msw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	LfModSettings *store;
	GPtrArray *schema;
	MswState *state;
	LfModSetting *setting;
	GVariant *current;
	GVariant *changed;
	guint index;

	(void)args;
	state = msw_state(w->ui);
	store = lf_ui_mod_settings_window_get_store(w->ui);
	schema = shown_schema(w->ui, state);
	if (state == NULL || store == NULL)
		return;
	set_status(state, NULL);
	/* any other click leaves the text being typed, as it stands (not saved) */
	if (state->editing >= 0 && !(id < ACT_LESS && state->page * LF_UI_MOD_SETTINGS_WINDOW_ROWS + (guint)id ==
	                             (guint)state->editing))
		stop_editing(w, state);

	switch (id) {
	case ACT_PREVIOUS:
		if (state->page > 0)
			state->page--;
		refresh(w);
		return;
	case ACT_NEXT:
		state->page++;
		refresh(w);
		return;
	case ACT_RESET:
		lf_mod_settings_reset(store, state->mod, NULL);
		set_status(state, LF_N("Every setting is back to its default."));
		refresh(w);
		return;
	case ACT_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_MOD_SETTINGS);
		return;
	default:
		break;
	}

	/* --- a row: its value, "-" or "+" --- */
	index = state->page * LF_UI_MOD_SETTINGS_WINDOW_ROWS + (guint)(id % 100);
	if (schema == NULL || index >= schema->len)
		return;
	setting = (LfModSetting *)g_ptr_array_index(schema, index);
	state->selected = (gint)index;
	current = lf_mod_settings_get_value(store, state->mod, lf_mod_setting_get_name(setting));
	if (current == NULL)
		return;
	if (id >= ACT_MORE)
		changed = stepped_value(setting, current, 1);
	else if (id >= ACT_LESS)
		changed = stepped_value(setting, current, -1);
	else
		changed = next_value(setting, current);
	if (changed == NULL && id < ACT_LESS && lf_mod_setting_get_kind(setting) == LF_MOD_SETTING_KIND_STRING) {
		g_autofree gchar *text = NULL;
		LfUiFrame *root;

		/* G7: a text setting: type it, Enter saves, Escape leaves it as it was */
		text = lf_mod_settings_get_text(store, state->mod, lf_mod_setting_get_name(setting));
		if (state->draft == NULL)
			state->draft = g_string_new(NULL);
		g_string_assign(state->draft, text != NULL ? text : "");
		state->editing = (gint)index;
		root = lf_ui_manager_get_frame(w->ui, LF_UI_MOD_SETTINGS_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_set_focus(w->ui, root);
		set_status(state, "Type the value; Enter keeps it, Escape leaves it.");
		refresh(w);
		return;
	}
	if (changed == NULL) {
		refresh(w);
		return;
	}
	if (!lf_mod_settings_set_value(store, state->mod, lf_mod_setting_get_name(setting), changed, &error))
		set_status(state, error->message);
	refresh(w);
}

/*
 * lf_ui_mod_settings_window_key:
 * G7: a key typed into the text setting being edited (the window's root
 * has the keyboard while one is).  Enter keeps the text through
 * lf_mod_settings_set_text() (a bad value says why and stays typed),
 * Escape leaves the setting as it was.
 */
gboolean
lf_ui_mod_settings_window_key(
	LfUiManager *ui,
	const gchar *key
){
	g_autoptr(GError) error = NULL;
	LfModSettings *store;
	GPtrArray *schema;
	LfUiWindows *w;
	MswState *state;
	LfModSetting *setting;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	state = msw_state(ui);
	store = lf_ui_mod_settings_window_get_store(ui);
	schema = shown_schema(ui, state);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || store == NULL || schema == NULL || w == NULL || state->editing < 0 ||
	    (guint)state->editing >= schema->len || state->draft == NULL ||
	    !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MOD_SETTINGS))
		return FALSE;
	setting = (LfModSetting *)g_ptr_array_index(schema, (guint)state->editing);
	if (g_ascii_strcasecmp(key, "Escape") == 0) {
		stop_editing(w, state);
		set_status(state, NULL);
	} else if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		if (lf_mod_settings_set_text(store, state->mod, lf_mod_setting_get_name(setting), state->draft->str,
		                             &error)) {
			stop_editing(w, state);
			set_status(state, NULL);
		} else {
			set_status(state, error->message);
		}
	} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (state->draft->len > 0) {
			const gchar *last;

			last = g_utf8_find_prev_char(state->draft->str, state->draft->str + state->draft->len);
			g_string_truncate(state->draft, last != NULL ? (gsize)(last - state->draft->str) : 0);
		}
	} else if (g_ascii_strcasecmp(key, "Space") == 0) {
		g_string_append_c(state->draft, ' ');
	} else if (g_utf8_strlen(key, -1) == 1 && g_unichar_isprint(g_utf8_get_char(key))) {
		if (state->draft->len + strlen(key) <= MSW_TEXT_MAX)
			g_string_append(state->draft, key);
	} else {
		return TRUE;
	}
	refresh(w);
	return TRUE;
}

/* OnKeyDown of the root while the keyboard is the window's */
static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	const gchar *key;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (key != NULL)
		lf_ui_mod_settings_window_key(w->ui, key);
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
	lf_ui_win_on_click(frame, w, msw_action, id);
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
	return frame;
}

/* builds the window on @w; FALSE with @error when a part fails */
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
	guint row;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_MOD_SETTINGS_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", LF_UI_MOD_SETTINGS_WINDOW_NAME "Back", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_all_points(back, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.09f, 0.07f, 0.06f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, FALSE);
		}
		child = label(w, panel, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Title"), 8.0f, 7.0f, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		for (row = 0; row < LF_UI_MOD_SETTINGS_WINDOW_ROWS && local == NULL; row++) {
			g_autofree gchar *label_name = g_strdup_printf("%sRow%uLabel", LF_UI_MOD_SETTINGS_WINDOW_NAME, row);
			g_autofree gchar *value = g_strdup_printf("%sRow%uValue", LF_UI_MOD_SETTINGS_WINDOW_NAME, row);
			g_autofree gchar *less = g_strdup_printf("%sRow%uLess", LF_UI_MOD_SETTINGS_WINDOW_NAME, row);
			g_autofree gchar *more = g_strdup_printf("%sRow%uMore", LF_UI_MOD_SETTINGS_WINDOW_NAME, row);
			gfloat y;

			y = ROW_TOP + ROW_H * (gfloat)row;
			label(w, panel, label_name, 8.0f, y + 1.0f, 158.0f, &local);
			button(w, panel, less, "-", 170.0f, y, 14.0f, ACT_LESS + (gint)row, &local);
			button(w, panel, value, "", 186.0f, y, 96.0f, ACT_VALUE + (gint)row, &local);
			button(w, panel, more, "+", 284.0f, y, 14.0f, ACT_MORE + (gint)row, &local);
		}
		child = label(w, panel, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Status"), 8.0f, 168.0f, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.64f, 1.0f);
		button(w, panel, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Previous"), LF_N("Previous"), 8.0f, 183.0f, 52.0f,
		       ACT_PREVIOUS, &local);
		button(w, panel, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Next"), LF_N("Next"), 64.0f, 183.0f, 52.0f, ACT_NEXT, &local);
		button(w, panel, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Reset"), LF_N("Reset"), 202.0f, 183.0f, 52.0f, ACT_RESET,
		       &local);
		button(w, panel, LF_UI_MOD_SETTINGS_WINDOW_NAME LF_N("Close"), LF_N("Close"), 260.0f, 183.0f, 52.0f, ACT_CLOSE,
		       &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_MOD_SETTINGS_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the mod settings window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_keyboard_enabled(root, TRUE);
	return TRUE;
}

/* --- entry points --- */

gboolean
lf_ui_mod_settings_window_open(
	LfUiManager *ui,
	const gchar *mod_id
){
	g_autoptr(GError) error = NULL;
	LfModSettings *store;
	LfUiWindows *w;
	MswState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	store = lf_ui_mod_settings_window_get_store(ui);
	w = lf_ui_windows_state_peek(ui);
	if (store == NULL || w == NULL || mod_id == NULL || !lf_mod_settings_has_mod(store, mod_id))
		return FALSE;

	/* --- built on first use --- */
	if (lf_ui_manager_get_frame(ui, LF_UI_MOD_SETTINGS_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("mod settings window: %s", error->message);
		return FALSE;
	}
	state = msw_state(ui);
	if (state == NULL) {
		state = g_new0(MswState, 1);
		state->editing = -1;
		g_object_set_data_full(G_OBJECT(ui), MSW_STATE_KEY, state, msw_state_free);
	}
	g_free(state->mod);
	state->mod = g_strdup(mod_id);
	state->page = 0;
	state->selected = -1;
	stop_editing(w, state);
	set_status(state, NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MOD_SETTINGS)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_MOD_SETTINGS);
}

const gchar *
lf_ui_mod_settings_window_get_mod(LfUiManager *ui)
{
	MswState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = msw_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MOD_SETTINGS))
		return NULL;
	return state->mod;
}

gboolean
lf_ui_mod_settings_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MOD_SETTINGS))
		return FALSE;
	full = g_strconcat(LF_UI_MOD_SETTINGS_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gchar *
lf_ui_mod_settings_window_get_row(
	LfUiManager *ui,
	guint        row
){
	g_autofree gchar *text = NULL;
	LfModSettings *store;
	GPtrArray *schema;
	MswState *state;
	LfModSetting *setting;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = msw_state(ui);
	store = lf_ui_mod_settings_window_get_store(ui);
	schema = shown_schema(ui, state);
	if (state == NULL || schema == NULL || row >= LF_UI_MOD_SETTINGS_WINDOW_ROWS ||
	    !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MOD_SETTINGS))
		return NULL;
	index = state->page * LF_UI_MOD_SETTINGS_WINDOW_ROWS + row;
	if (index >= schema->len)
		return NULL;
	setting = (LfModSetting *)g_ptr_array_index(schema, index);
	text = lf_mod_settings_get_text(store, state->mod, lf_mod_setting_get_name(setting));
	return g_strdup_printf("%s: %s", lf_mod_setting_get_label(setting), text != NULL ? text : "");
}
