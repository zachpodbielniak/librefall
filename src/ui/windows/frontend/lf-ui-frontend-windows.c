/*
 * lf-ui-frontend-windows.c - the front end's pages, the tutorial popup
 * and the developer console's drop-down
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  One engine for the five pages, on the classic 320x200
 * panel both skins draw (our own layout, after the U8.5 character
 * windows):
 *
 *   NAME > NAMEPanel (320 x 200)
 *     > ...Rim, ...Back, ...Title (top), ...ListBack, ...DetailsBack
 *     > the list, 6,16 150 x 140: LF_UI_FRONTEND_WINDOW_ROWS rows of 10
 *       units (headers in gold, the value right); Up / Down under it
 *     > ...Details (162,16 152 x 140); the gallery's ...Image over it
 *     > ...Status (6,181), ...Action0 .. 2 (162,166), ...Close
 *
 * Every page keeps a Pane in the state on the manager and reads its
 * model whenever it shows and after every action: profiles
 * (lf-profile.h), the mods of the attached LfModHost, the session's
 * LfTutorials, the profile's screenshots (lf-screenshots.h) and the
 * features list (lf-feature-list.h).  The tutorial popup follows
 * LfTutorials::pending; the console draws the session's LfDevConsole.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <libregnum.h>
#include <string.h>

#define FE_STATE_KEY     "lf-ui-frontend-windows"
#define LIST_X           (6.0f)
#define LIST_Y           (16.0f)
#define LIST_W           (150.0f)
#define ROW_H            (10.0f)
#define VALUE_W          (44.0f)
#define DETAILS_X        (162.0f)
#define DETAILS_Y        (16.0f)
#define DETAILS_W        (152.0f)
#define DETAILS_H        (146.0f)
#define DETAILS_LINES    (14)
#define IMAGE_H          (95.0f)
#define ACTION_Y         (166.0f)
#define ACTION_W         (49.0f)
#define ACTIONS          (3)
#define CONSOLE_H        (118.0f)
#define CONSOLE_LINE_H   (9.0f)

#define PANES            (5)
#define PANE_PROFILES    (0)
#define PANE_MODS        (1)
#define PANE_TUTORIALS   (2)
#define PANE_GALLERY     (3)
#define PANE_FEATURES    (4)

enum {
	ACT_ROW = 0,       /* + row */
	ACT_UP = 100,
	ACT_DOWN,
	ACT_CLOSE,
	ACT_ACTION         /* + action */
};

/* popup buttons */
enum {
	POP_NEXT,
	POP_CLOSE,
	POP_OFF
};

/* one row of a list */
typedef struct {
	gchar    *key;
	gchar    *text;
	gchar    *value;
	gchar    *joined;     /* "text\tvalue" for scripts */
	gboolean  header;
} Row;

typedef struct {
	LfUiWindowKind  kind;
	const gchar    *name;
	GArray         *rows;      /* Row */
	gchar          *selected;  /* key */
	guint           first;
	gchar          *details;
	gchar          *title;
	gchar          *status;
	gchar          *labels[ACTIONS];
	gchar          *confirm;   /* the profile Delete asks about */
} Pane;

typedef struct {
	Pane                 panes[PANES];
	GWeakRef             session;
	GWeakRef             mod_host;
	GWeakRef             tutorials;
	gulong               pending_id;
	LfUiModSettingsFunc  settings_func;
	gpointer             settings_data;
	GDestroyNotify       settings_destroy;
	/* the console */
	GString             *input;
	gchar               *hint;
	guint                scroll;   /* G7: lines scrolled back from the newest */
} FeState;

static const gchar *const pane_names[PANES] = {
	LF_UI_PROFILES_WINDOW_NAME, LF_UI_MODS_WINDOW_NAME, LF_UI_TUTORIALS_WINDOW_NAME,
	LF_UI_GALLERY_WINDOW_NAME, LF_UI_FEATURES_WINDOW_NAME
};

static const LfUiWindowKind pane_kinds[PANES] = {
	LF_UI_WINDOW_KIND_PROFILES, LF_UI_WINDOW_KIND_MODS, LF_UI_WINDOW_KIND_TUTORIALS,
	LF_UI_WINDOW_KIND_GALLERY, LF_UI_WINDOW_KIND_FEATURES
};

static const gchar *const pane_titles[PANES] = {
	"Profiles", "Mods", "Tutorials", "Gallery", "Features"
};

static void
row_clear(gpointer data)
{
	Row *row;

	row = (Row *)data;
	g_free(row->key);
	g_free(row->text);
	g_free(row->value);
	g_free(row->joined);
}

static void
pane_clear_model(Pane *pane)
{
	guint a;

	g_array_set_size(pane->rows, 0);
	g_clear_pointer(&pane->details, g_free);
	g_clear_pointer(&pane->title, g_free);
	for (a = 0; a < ACTIONS; a++)
		g_clear_pointer(&pane->labels[a], g_free);
}

static void
fe_state_free(gpointer data)
{
	g_autoptr(LfTutorials) tutorials = NULL;
	FeState *state;
	guint i;

	state = (FeState *)data;
	tutorials = (LfTutorials *)g_weak_ref_get(&state->tutorials);
	if (tutorials != NULL && state->pending_id != 0)
		g_signal_handler_disconnect(tutorials, state->pending_id);
	g_weak_ref_clear(&state->tutorials);
	g_weak_ref_clear(&state->session);
	g_weak_ref_clear(&state->mod_host);
	if (state->settings_destroy != NULL && state->settings_data != NULL)
		state->settings_destroy(state->settings_data);
	for (i = 0; i < PANES; i++) {
		pane_clear_model(&state->panes[i]);
		g_array_unref(state->panes[i].rows);
		g_free(state->panes[i].selected);
		g_free(state->panes[i].status);
		g_free(state->panes[i].confirm);
	}
	g_string_free(state->input, TRUE);
	g_free(state->hint);
	g_free(state);
}

static FeState *
fe_state(LfUiManager *ui)
{
	return (FeState *)g_object_get_data(G_OBJECT(ui), FE_STATE_KEY);
}

static gint
pane_index(LfUiWindowKind kind)
{
	gint i;

	for (i = 0; i < PANES; i++)
		if (pane_kinds[i] == kind)
			return i;
	return -1;
}

static Pane *
pane_for(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	FeState *state;
	gint index;

	state = fe_state(ui);
	index = pane_index(kind);
	return state != NULL && index >= 0 ? &state->panes[index] : NULL;
}

static Row *
add_row(
	Pane        *pane,
	const gchar *key,
	const gchar *text,
	const gchar *value,
	gboolean     header
){
	Row row;

	memset(&row, 0, sizeof(row));
	row.key = g_strdup(key);
	row.text = g_strdup(text);
	row.value = g_strdup(value != NULL ? value : "");
	row.joined = g_strdup_printf("%s\t%s", text, row.value);
	row.header = header;
	g_array_append_val(pane->rows, row);
	return &g_array_index(pane->rows, Row, pane->rows->len - 1);
}

static void
set_status(
	Pane        *pane,
	const gchar *status
){
	g_free(pane->status);
	pane->status = g_strdup(status);
}

static void
set_label(
	Pane        *pane,
	guint        action,
	const gchar *label
){
	g_free(pane->labels[action]);
	pane->labels[action] = g_strdup(label);
}

/* the session's configuration, or NULL */
static LfConfig *
config_of(LfSession *session)
{
	return session != NULL ? lf_session_get_config(session) : NULL;
}

/* ------------------------------------------------------------------ */
/* profiles                                                            */
/* ------------------------------------------------------------------ */

/* the number of files ending in @suffix in @dir (not the backups) */
static guint
count_files(
	const gchar *dir,
	const gchar *suffix
){
	g_autoptr(GDir) handle = NULL;
	const gchar *entry;
	guint n;

	handle = g_dir_open(dir, 0, NULL);
	n = 0;
	while (handle != NULL && (entry = g_dir_read_name(handle)) != NULL)
		if (g_str_has_suffix(entry, suffix) && strstr(entry, ".v") == NULL)
			n++;
	return n;
}

/* "$XDG_CONFIG_HOME/librefall/..." for a path under @root (fits a line) */
static gchar *
short_dir(
	const gchar *path,
	const gchar *root,
	const gchar *what
){
	if (g_str_has_prefix(path, root) && path[strlen(root)] == G_DIR_SEPARATOR)
		return g_strdup_printf("(XDG %s)%s", what, path + strlen(root));
	return g_strdup(path);
}

static void
build_profiles(Pane *pane)
{
	g_auto(GStrv) names = NULL;
	const gchar *active;
	const gchar *next;
	guint i;

	names = lf_profile_list();
	active = lf_profile_get_name(lf_profile_get_active());
	next = lf_profile_get_requested_switch();
	pane->title = g_strdup_printf("Profiles - in use: %s", active);
	for (i = 0; names[i] != NULL; i++) {
		const gchar *value;

		value = strcmp(names[i], active) == 0 ? "in use" : g_strcmp0(names[i], next) == 0 ? "next" : "";
		add_row(pane, names[i], names[i], value, FALSE);
	}
	if (pane->selected == NULL)
		pane->selected = g_strdup(active);
	{
		g_autoptr(LfProfile) profile = lf_profile_new(pane->selected, NULL);

		if (profile != NULL) {
			g_autofree gchar *saves = lf_profile_get_saves_dir(profile);
			g_autofree gchar *shots = lf_profile_get_screenshots_dir(profile);

			g_autofree gchar *config_dir = short_dir(lf_profile_get_config_dir(profile), g_get_user_config_dir(),
			                                         "config");
			g_autofree gchar *data_dir = short_dir(lf_profile_get_data_dir(profile), g_get_user_data_dir(),
			                                       "data");

			pane->details = g_strdup_printf("%s%s\n\nSaves: %u\nScreenshots: %u\n\nSettings and key bindings:\n%s"
			                                "\n\nSaves and progress:\n%s",
			                                lf_profile_get_name(profile),
			                                lf_profile_is_default(profile) ? " (the default profile)" : "",
			                                count_files(saves, ".yaml"), count_files(shots, ".png"),
			                                config_dir, data_dir);
		}
	}
	set_label(pane, 0, "Use");
	set_label(pane, 1, "New");
	set_label(pane, 2, pane->confirm != NULL ? "Really?" : "Delete");
}

/* LfUiInputBoxFunc: the new profile's name */
static void
on_profile_name(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfProfile) profile = NULL;
	LfUiWindows *w;
	Pane *pane;

	(void)user_data;
	pane = pane_for(ui, LF_UI_WINDOW_KIND_PROFILES);
	if (pane == NULL || text == NULL)
		return;
	profile = lf_profile_create(text, &error);
	if (profile == NULL) {
		set_status(pane, error->message);
	} else {
		g_autofree gchar *note = g_strdup_printf("Profile %s created.", text);

		set_status(pane, note);
		g_free(pane->selected);
		pane->selected = g_strdup(text);
	}
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL)
		lf_ui_frontend_window_refresh(ui, LF_UI_WINDOW_KIND_PROFILES);
}

static void
press_profiles(
	LfUiWindows *w,
	Pane        *pane,
	guint        action
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *note = NULL;

	if (pane->selected == NULL)
		return;
	if (action != 2)
		g_clear_pointer(&pane->confirm, g_free);
	switch (action) {
	case 0:
		if (strcmp(pane->selected, lf_profile_get_name(lf_profile_get_active())) == 0) {
			set_status(pane, "This profile is in use.");
			return;
		}
		if (!lf_profile_request_switch(pane->selected, &error)) {
			set_status(pane, error->message);
			return;
		}
		note = g_strdup_printf("librefall starts again with the profile %s.", pane->selected);
		set_status(pane, note);
		session = lf_ui_windows_get_session(w);
		if (session != NULL)
			lf_session_request_quit(session, 0);
		return;
	case 1:
		if (!lf_ui_input_box_open(w->ui, "Name of the new profile", NULL, LF_PROFILE_NAME_MAX, on_profile_name,
		                          NULL, NULL))
			set_status(pane, "The name box is not available.");
		return;
	case 2:
	default:
		/* pressed twice: the first press asks */
		if (g_strcmp0(pane->confirm, pane->selected) != 0) {
			g_free(pane->confirm);
			pane->confirm = g_strdup(pane->selected);
			note = g_strdup_printf("Press again to delete %s (it is moved to deleted-profiles).", pane->selected);
			set_status(pane, note);
			return;
		}
		g_clear_pointer(&pane->confirm, g_free);
		if (!lf_profile_delete(pane->selected, &error)) {
			set_status(pane, error->message);
			return;
		}
		note = g_strdup_printf("Profile %s deleted (moved to deleted-profiles).", pane->selected);
		set_status(pane, note);
		g_clear_pointer(&pane->selected, g_free);
		return;
	}
}

/* ------------------------------------------------------------------ */
/* mods                                                                */
/* ------------------------------------------------------------------ */

static gboolean
mod_disabled_in(
	LfConfig    *config,
	const gchar *mod_id
){
	g_auto(GStrv) disabled = NULL;

	if (config == NULL)
		return FALSE;
	g_object_get(config, "mods-disabled", &disabled, NULL);
	return disabled != NULL && g_strv_contains((const gchar * const *)disabled, mod_id);
}

static void
build_mods(
	Pane      *pane,
	FeState   *state,
	LfSession *session
){
	g_autoptr(LfModHost) host = NULL;
	g_auto(GStrv) ids = NULL;
	g_auto(GStrv) settings_ids = NULL;
	LfModSettings *store;
	LfConfig *config;
	guint n_packs;
	guint i;

	host = (LfModHost *)g_weak_ref_get(&state->mod_host);
	config = config_of(session);
	ids = host != NULL ? lf_mod_host_list_mods(host) : NULL;
	pane->title = g_strdup_printf("Mods (%u)", ids != NULL ? g_strv_length(ids) : 0);
	for (i = 0; ids != NULL && ids[i] != NULL; i++) {
		const gchar *state_nick = NULL;
		g_autofree gchar *value = NULL;

		lf_mod_host_get_mod_info(host, ids[i], NULL, NULL, &state_nick, NULL);
		/* what the next start does, when it differs; built-in mods
		 * (U8.7) switch at once, so they show their state */
		if (lf_mod_host_is_builtin(host, ids[i]))
			value = g_strdup(state_nick != NULL ? state_nick : "");
		else if (mod_disabled_in(config, ids[i]) && g_strcmp0(state_nick, "disabled") != 0)
			value = g_strdup("off next");
		else if (!mod_disabled_in(config, ids[i]) && g_strcmp0(state_nick, "disabled") == 0)
			value = g_strdup("on next");
		else
			value = g_strdup(state_nick != NULL ? state_nick : "");
		add_row(pane, ids[i], ids[i], value, FALSE);
		if (pane->selected == NULL)
			pane->selected = g_strdup(ids[i]);
		if (g_strcmp0(pane->selected, ids[i]) == 0) {
			const gchar *version = NULL;
			const gchar *type = NULL;
			const gchar *error = NULL;

			lf_mod_host_get_mod_info(host, ids[i], &version, &type, &state_nick, &error);
			pane->details = g_strdup_printf("%s %s\nType: %s\nState: %s%s%s\n\n%s", ids[i],
			                                version != NULL ? version : "", type != NULL ? type : "?",
			                                state_nick != NULL ? state_nick : "?", error != NULL ? "\n" : "",
			                                error != NULL ? error : "",
			                                lf_mod_host_is_builtin(host, ids[i]) ?
			                                (lf_mod_host_is_enabled(host, ids[i]) ?
			                                 "Built in, enabled: switches off at once." :
			                                 "Built in, off: switches on at once.") :
			                                mod_disabled_in(config, ids[i]) ? "Disabled: not loaded at the next start." :
			                                "Enabled: loaded at every start.");
		}
	}
	/* --- dfmod-settings: the Daggerfall Unity bundles with settings
	 * (asset packs and .dfmod mods), each with its Settings page --- */
	n_packs = 0;
	store = host != NULL ? lf_mod_host_get_settings(host) : NULL;
	settings_ids = store != NULL ? lf_mod_settings_list_mods(store) : NULL;
	for (i = 0; settings_ids != NULL && settings_ids[i] != NULL; i++) {
		const gchar *title;
		GPtrArray *schema;

		if (!g_str_has_prefix(settings_ids[i], LF_DFMOD_SETTINGS_ID_PREFIX))
			continue;
		title = lf_mod_settings_get_title(store, settings_ids[i]);
		if (title == NULL)
			title = settings_ids[i] + strlen(LF_DFMOD_SETTINGS_ID_PREFIX);
		schema = lf_mod_settings_get_schema(store, settings_ids[i]);
		add_row(pane, settings_ids[i], title, "pack", FALSE);
		n_packs++;
		if (pane->selected == NULL)
			pane->selected = g_strdup(settings_ids[i]);
		if (g_strcmp0(pane->selected, settings_ids[i]) == 0)
			pane->details = g_strdup_printf("%s\nType: Daggerfall Unity bundle (%s)\n%u setting(s)\n\n"
			                                "Settings changes them; they are kept in your "
			                                "mod-settings.yaml.", title, settings_ids[i],
			                                schema != NULL ? schema->len : 0);
	}
	if (n_packs > 0) {
		g_free(pane->title);
		pane->title = g_strdup_printf("Mods (%u) and packs (%u)", ids != NULL ? g_strv_length(ids) : 0,
		                              n_packs);
	}
	if (pane->selected != NULL && g_str_has_prefix(pane->selected, LF_DFMOD_SETTINGS_ID_PREFIX)) {
		set_label(pane, 0, NULL);
		set_label(pane, 1, "Settings");
		set_label(pane, 2, NULL);
		return;
	}

	if ((ids == NULL || ids[0] == NULL) && n_packs == 0)
		pane->details = g_strdup(host == NULL ? "Mods are loaded when librefall starts; this run has none." :
		                         "No mods are installed. Put a mod's folder into the mods directory "
		                         "(see docs/mods) and start again.");
	if (pane->selected != NULL && host != NULL && lf_mod_host_is_builtin(host, pane->selected))
		set_label(pane, 0, lf_mod_host_is_enabled(host, pane->selected) ? "Disable" : "Enable");
	else
		set_label(pane, 0, pane->selected != NULL && mod_disabled_in(config, pane->selected) ? "Enable" : "Disable");
	set_label(pane, 1, "Settings");
	set_label(pane, 2, NULL);
}

static void
press_mods(
	LfUiWindows *w,
	Pane        *pane,
	FeState     *state,
	guint        action
){
	static const gchar *const keys[] = { "mods-disabled", NULL };
	static const gchar *const builtin_keys[] = { "mods-builtin-enabled", NULL };
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) disabled = NULL;
	LfConfig *config;
	GPtrArray *next;
	gboolean was;
	guint i;

	if (pane->selected == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	config = config_of(session);
	if (config == NULL)
		return;
	if (action == 1) {
		if (state->settings_func == NULL ||
		    !state->settings_func(w->ui, pane->selected, state->settings_data))
			set_status(pane, "This mod has no settings page.");
		return;
	}
	if (action != 0)
		return;
	/* dfmod-settings: a bundle's row has only its Settings */
	if (g_str_has_prefix(pane->selected, LF_DFMOD_SETTINGS_ID_PREFIX))
		return;

	/* --- a built-in mod (U8.7): mods.builtin-enabled, switched now --- */
	host = (LfModHost *)g_weak_ref_get(&state->mod_host);
	if (host != NULL && lf_mod_host_is_builtin(host, pane->selected)) {
		was = lf_mod_host_is_enabled(host, pane->selected);
		if (!lf_mod_host_set_builtin_enabled(host, pane->selected, !was, &error))
			set_status(pane, error->message);
		else if (!lf_feature_list_save(config, builtin_keys, NULL, &error))
			set_status(pane, error->message);
		else
			set_status(pane, was ? "Switched off." : "Switched on.");
		return;
	}

	/* --- mods.disabled with the mod added or removed, then saved --- */
	g_object_get(config, "mods-disabled", &disabled, NULL);
	was = disabled != NULL && g_strv_contains((const gchar * const *)disabled, pane->selected);
	next = g_ptr_array_new();
	for (i = 0; disabled != NULL && disabled[i] != NULL; i++)
		if (strcmp(disabled[i], pane->selected) != 0)
			g_ptr_array_add(next, disabled[i]);
	if (!was)
		g_ptr_array_add(next, pane->selected);
	g_ptr_array_add(next, NULL);
	g_object_set(config, "mods-disabled", (gchar **)next->pdata, NULL);
	g_ptr_array_free(next, TRUE);
	if (!lf_feature_list_save(config, keys, NULL, &error))
		set_status(pane, error->message);
	else
		set_status(pane, was ? "Enabled; it loads at the next start." : "Disabled; it stays out from the next start.");
}

/* ------------------------------------------------------------------ */
/* tutorials                                                           */
/* ------------------------------------------------------------------ */

static void
build_tutorials(
	Pane      *pane,
	LfSession *session
){
	g_auto(GStrv) ids = NULL;
	LfTutorials *tutorials;
	guint i;

	tutorials = session != NULL ? lf_tutorials_get_for_session(session) : NULL;
	pane->title = g_strdup(tutorials != NULL && lf_tutorials_is_enabled(tutorials) ? "Tutorials - shown as you play" :
	                       "Tutorials - turned off");
	set_label(pane, 0, "Show");
	set_label(pane, 1, "Reset all");
	set_label(pane, 2, tutorials != NULL && lf_tutorials_is_enabled(tutorials) ? "Turn off" : "Turn on");
	if (tutorials == NULL)
		return;
	ids = lf_tutorials_list(tutorials);
	for (i = 0; ids[i] != NULL; i++) {
		add_row(pane, ids[i], lf_tutorials_get_name(tutorials, ids[i]),
		        lf_tutorials_is_seen(tutorials, ids[i]) ? "seen" : "new", FALSE);
		if (pane->selected == NULL)
			pane->selected = g_strdup(ids[i]);
		if (g_strcmp0(pane->selected, ids[i]) == 0)
			pane->details = g_strdup_printf("%s\nShown when %s.\n\n%s", lf_tutorials_get_name(tutorials, ids[i]),
			                                lf_tutorials_get_trigger(tutorials, ids[i]),
			                                lf_tutorials_get_page(tutorials, ids[i], 0));
	}
}

static void
press_tutorials(
	LfUiWindows *w,
	Pane        *pane,
	guint        action
){
	static const gchar *const keys[] = { "ui-tutorials", NULL };
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfTutorials *tutorials;
	gboolean on;

	session = lf_ui_windows_get_session(w);
	tutorials = session != NULL ? lf_tutorials_get_for_session(session) : NULL;
	if (tutorials == NULL)
		return;
	switch (action) {
	case 0:
		if (pane->selected != NULL)
			lf_tutorials_show(tutorials, pane->selected);
		break;
	case 1:
		lf_tutorials_reset(tutorials);
		set_status(pane, "Every tutorial shows again.");
		break;
	case 2:
	default:
		on = !lf_tutorials_is_enabled(tutorials);
		g_object_set(lf_session_get_config(session), "ui-tutorials", on, NULL);
		if (!lf_feature_list_save(lf_session_get_config(session), keys, NULL, &error))
			set_status(pane, error->message);
		else
			set_status(pane, on ? "Tutorials are on." : "Tutorials are off.");
		break;
	}
}

/* ------------------------------------------------------------------ */
/* the gallery                                                         */
/* ------------------------------------------------------------------ */

static void
build_gallery(Pane *pane)
{
	g_autoptr(GPtrArray) shots = NULL;
	g_autofree gchar *dir = NULL;
	guint i;

	dir = lf_screenshots_get_dir();
	shots = lf_screenshots_list(dir);
	pane->title = g_strdup_printf("Gallery (%u)", shots->len);
	for (i = 0; i < shots->len; i++) {
		const gchar *path = (const gchar *)g_ptr_array_index(shots, i);
		g_autofree gchar *name = g_path_get_basename(path);

		add_row(pane, path, name, NULL, FALSE);
		if (pane->selected == NULL)
			pane->selected = g_strdup(path);
		if (g_strcmp0(pane->selected, path) == 0)
			pane->details = g_strdup_printf("%s", name);
	}
	if (shots->len == 0)
		pane->details = g_strdup_printf("No screenshots yet. Press the screenshot key (F11) in the game; "
		                                "they are kept in\n%s", dir);
	set_label(pane, 0, "Refresh");
	set_label(pane, 1, NULL);
	set_label(pane, 2, NULL);
}

/* ------------------------------------------------------------------ */
/* the features pane                                                   */
/* ------------------------------------------------------------------ */

static void
build_features(
	Pane      *pane,
	LfSession *session
){
	g_autoptr(GPtrArray) rows = NULL;
	const gchar *group;
	LfConfig *config;
	guint on;
	guint i;

	config = config_of(session);
	if (config == NULL) {
		pane->title = g_strdup("Features");
		return;
	}
	rows = lf_feature_list_collect(config);
	group = NULL;
	on = 0;
	for (i = 0; i < rows->len; i++) {
		const LfFeatureRow *r = (const LfFeatureRow *)g_ptr_array_index(rows, i);

		if (g_strcmp0(group, r->group) != 0) {
			group = r->group;
			add_row(pane, NULL, r->group, NULL, TRUE);
		}
		add_row(pane, r->key, r->name, r->enabled ? "on" : "off", FALSE);
		on += r->enabled ? 1 : 0;
		if (pane->selected == NULL)
			pane->selected = g_strdup(r->key);
		if (g_strcmp0(pane->selected, r->key) == 0) {
			pane->details = g_strdup_printf("%s: %s\n\n%s", r->name, r->enabled ? "on" : "off", r->description);
			set_label(pane, 0, r->enabled ? "Turn off" : "Turn on");
		}
	}
	pane->title = g_strdup_printf("Features - %u of %u on", on, rows->len);
	set_label(pane, 1, NULL);
	set_label(pane, 2, NULL);
}

static void
press_features(
	LfUiWindows *w,
	Pane        *pane,
	guint        action
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *keys[2];
	LfConfig *config;

	session = lf_ui_windows_get_session(w);
	config = config_of(session);
	if (action != 0 || config == NULL || pane->selected == NULL)
		return;
	if (!lf_feature_list_set(config, pane->selected, !lf_feature_list_get(config, pane->selected)))
		return;
	keys[0] = pane->selected;
	keys[1] = NULL;
	if (!lf_feature_list_save(config, keys, NULL, &error))
		set_status(pane, error->message);
	else
		set_status(pane, "Saved. Some features change at the next start or the next new game.");
}

/* ------------------------------------------------------------------ */
/* the page engine                                                     */
/* ------------------------------------------------------------------ */

static void
reload(
	LfUiWindows *w,
	FeState     *state,
	Pane        *pane
){
	g_autoptr(LfSession) session = NULL;
	gboolean seen;
	guint i;

	session = lf_ui_windows_get_session(w);
	pane_clear_model(pane);
	switch (pane->kind) {
	case LF_UI_WINDOW_KIND_PROFILES:
		build_profiles(pane);
		break;
	case LF_UI_WINDOW_KIND_MODS:
		build_mods(pane, state, session);
		break;
	case LF_UI_WINDOW_KIND_TUTORIALS:
		build_tutorials(pane, session);
		break;
	case LF_UI_WINDOW_KIND_GALLERY:
		build_gallery(pane);
		break;
	case LF_UI_WINDOW_KIND_FEATURES:
	default:
		build_features(pane, session);
		break;
	}
	/* the selection left the list (deleted, filtered): the first row */
	seen = FALSE;
	for (i = 0; i < pane->rows->len && !seen; i++)
		seen = !g_array_index(pane->rows, Row, i).header &&
		       g_strcmp0(g_array_index(pane->rows, Row, i).key, pane->selected) == 0;
	if (!seen) {
		g_clear_pointer(&pane->selected, g_free);
		for (i = 0; i < pane->rows->len && pane->selected == NULL; i++)
			if (!g_array_index(pane->rows, Row, i).header)
				pane->selected = g_strdup(g_array_index(pane->rows, Row, i).key);
		if (pane->selected != NULL) {
			reload(w, state, pane);
			return;
		}
	}
	if (pane->first >= pane->rows->len)
		pane->first = pane->rows->len > 0 ? pane->rows->len - 1 : 0;
}

/* the first line of @text that fits @width */
static gchar *
one_line(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width
){
	gchar *wrapped;

	wrapped = lf_ui_win_wrap(w, text, width);
	if (wrapped == NULL)
		return g_strdup(text);
	if (strchr(wrapped, '\n') != NULL)
		*strchr(wrapped, '\n') = '\0';
	return wrapped;
}

static gchar *
clip_lines(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width,
	guint        max_lines
){
	g_autofree gchar *wrapped = NULL;
	g_auto(GStrv) lines = NULL;
	GString *out;
	guint i;

	wrapped = lf_ui_win_wrap(w, text, width);
	lines = g_strsplit(wrapped != NULL ? wrapped : "", "\n", -1);
	out = g_string_new(NULL);
	for (i = 0; lines[i] != NULL && i < max_lines; i++) {
		if (i > 0)
			g_string_append_c(out, '\n');
		g_string_append(out, lines[i]);
	}
	return g_string_free(out, FALSE);
}

static void
refresh(
	LfUiWindows *w,
	Pane        *pane
){
	g_autofree gchar *details = NULL;
	g_autofree gchar *name = NULL;
	gboolean image;
	guint lines;
	guint i;

	for (i = 0; i < LF_UI_FRONTEND_WINDOW_ROWS; i++) {
		LfUiFrame *text_frame;
		LfUiFrame *value_frame;
		LfUiFrame *back;
		const Row *row;
		guint index;

		index = pane->first + i;
		text_frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sRow%uText", pane->name, i);
		value_frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sRow%uValue", pane->name, i);
		back = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, "%sRow%uBack", pane->name, i);
		if (text_frame == NULL || value_frame == NULL || back == NULL)
			continue;
		if (index >= pane->rows->len) {
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(text_frame), "");
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(value_frame), "");
			lf_ui_frame_hide(back);
			continue;
		}
		row = &g_array_index(pane->rows, Row, index);
		{
			g_autofree gchar *shown = one_line(w, row->text, LIST_W - VALUE_W - 4.0f);

			lf_ui_font_string_set_text(LF_UI_FONT_STRING(text_frame), shown);
		}
		if (row->header)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(text_frame), 0.95f, 0.78f, 0.25f, 1.0f);
		else
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(text_frame), 0.95f, 0.95f, 0.9f, 1.0f);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(value_frame), row->value);
		if (!row->header && g_strcmp0(row->key, pane->selected) == 0)
			lf_ui_frame_show(back);
		else
			lf_ui_frame_hide(back);
	}

	/* --- the details; the gallery's picture above its text --- */
	image = pane->kind == LF_UI_WINDOW_KIND_GALLERY && pane->selected != NULL;
	name = g_strdup_printf("%sImage", pane->name);
	if (lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE) != NULL) {
		g_autofree gchar *source = image ? g_strdup_printf("file:%s", pane->selected) : NULL;

		lf_ui_win_set_source(w, name, source);
		lf_ui_win_set_shown(w, name, image);
	}
	lines = image ? DETAILS_LINES - 10 : DETAILS_LINES;
	details = clip_lines(w, pane->details != NULL ? pane->details : "Nothing to show.", DETAILS_W, lines);
	{
		g_autofree gchar *details_name = g_strdup_printf("%sDetails", pane->name);
		g_autofree gchar *title_name = g_strdup_printf("%sTitle", pane->name);
		g_autofree gchar *status_name = g_strdup_printf("%sStatus", pane->name);
		g_autofree gchar *status = clip_lines(w, pane->status != NULL ? pane->status : "", 270.0f, 1);
		LfUiFrame *details_frame = lf_ui_win_get(w, details_name, LF_TYPE_UI_FONT_STRING);

		if (details_frame != NULL)
			lf_ui_win_place(details_frame, DETAILS_X, image ? DETAILS_Y + IMAGE_H + 3.0f : DETAILS_Y, DETAILS_W,
			                image ? DETAILS_H - IMAGE_H - 3.0f : DETAILS_H);
		lf_ui_win_set_text(w, details_name, details);
		lf_ui_win_set_text(w, title_name, pane->title);
		lf_ui_win_set_text(w, status_name, status);
	}
	for (i = 0; i < ACTIONS; i++) {
		LfUiFrame *button = lf_ui_win_getf(w, LF_TYPE_UI_BUTTON, "%sAction%u", pane->name, i);

		if (button == NULL)
			continue;
		if (pane->labels[i] != NULL) {
			lf_ui_button_set_text(LF_UI_BUTTON(button), pane->labels[i]);
			lf_ui_frame_show(button);
		} else {
			lf_ui_frame_hide(button);
		}
	}
}

static void
update_pane(
	LfUiWindows *w,
	Pane        *pane
){
	FeState *state;

	state = fe_state(w->ui);
	if (state == NULL)
		return;
	reload(w, state, pane);
	refresh(w, pane);
}

static void
press(
	LfUiWindows *w,
	FeState     *state,
	Pane        *pane,
	guint        action
){
	switch (pane->kind) {
	case LF_UI_WINDOW_KIND_PROFILES:
		press_profiles(w, pane, action);
		break;
	case LF_UI_WINDOW_KIND_MODS:
		press_mods(w, pane, state, action);
		break;
	case LF_UI_WINDOW_KIND_TUTORIALS:
		press_tutorials(w, pane, action);
		break;
	case LF_UI_WINDOW_KIND_GALLERY:
		set_status(pane, NULL);
		break;
	case LF_UI_WINDOW_KIND_FEATURES:
	default:
		press_features(w, pane, action);
		break;
	}
}

static void
fe_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	FeState *state;
	Pane *pane;
	gint act;

	(void)args;
	state = fe_state(w->ui);
	if (state == NULL || id < 0 || id / 1000 >= PANES)
		return;
	pane = &state->panes[id / 1000];
	act = id % 1000;
	if (act >= ACT_ROW && act < ACT_ROW + LF_UI_FRONTEND_WINDOW_ROWS) {
		guint index = pane->first + (guint)(act - ACT_ROW);

		if (index < pane->rows->len && !g_array_index(pane->rows, Row, index).header) {
			g_free(pane->selected);
			pane->selected = g_strdup(g_array_index(pane->rows, Row, index).key);
		}
	} else if (act >= ACT_ACTION && act < ACT_ACTION + ACTIONS) {
		if (pane->labels[act - ACT_ACTION] == NULL)
			return;
		press(w, state, pane, (guint)(act - ACT_ACTION));
	} else {
		switch (act) {
		case ACT_UP:
			if (pane->first > 0)
				pane->first--;
			break;
		case ACT_DOWN:
			if (pane->first + 1 < pane->rows->len)
				pane->first++;
			break;
		case ACT_CLOSE:
		default:
			lf_ui_windows_close(w->ui, pane->kind);
			return;
		}
	}
	/* the window may have gone with the press (a restart) */
	if (lf_ui_manager_get_frame(w->ui, pane->name) != NULL)
		update_pane(w, pane);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	FeState *state;
	guint i;

	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = fe_state(w->ui);
	if (state != NULL)
		for (i = 0; i < PANES; i++)
			if (g_strcmp0(lf_ui_frame_get_name(frame), pane_names[i]) == 0) {
				set_status(&state->panes[i], NULL);
				g_clear_pointer(&state->panes[i].confirm, g_free);
				update_pane(w, &state->panes[i]);
			}
	lf_ui_windows_state_unref(w);
}

/* --- building a page --- */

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
button(
	LfUiWindows   *w,
	LfUiFrame     *parent,
	const gchar   *name,
	const gchar   *text,
	gfloat         x,
	gfloat         y,
	gfloat         width,
	LfUiWinAction  action,
	gint           id,
	GError       **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 10.0f);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, action, id);
	return frame;
}

static void
build_page(
	LfUiWindows  *w,
	gint          index,
	GError      **error
){
	const gchar *name;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	gchar *part;
	guint i;

	name = pane_names[index];
	panel = NULL;
	root = lf_ui_win_make_root(w, name, 0.5f, &panel, error);
	if (root == NULL)
		return;

#define PART(suffix) (g_free(part), part = g_strdup_printf("%s%s", name, suffix))
	part = NULL;
	fill(w, panel, PART("Rim"), 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H, 0.55f, 0.42f, 0.18f, 1.0f, error);
	fill(w, panel, PART("Back"), 1.0f, 1.0f, LF_UI_WIN_NATIVE_W - 2.0f, LF_UI_WIN_NATIVE_H - 2.0f,
	     0.13f, 0.10f, 0.07f, 0.97f, error);
	fill(w, panel, PART("ListBack"), LIST_X - 2.0f, LIST_Y - 1.0f, LIST_W + 4.0f,
	     ROW_H * (gfloat)LF_UI_FRONTEND_WINDOW_ROWS + 2.0f, 0.08f, 0.06f, 0.04f, 1.0f, error);
	fill(w, panel, PART("DetailsBack"), DETAILS_X - 2.0f, DETAILS_Y - 1.0f, DETAILS_W + 4.0f, DETAILS_H + 2.0f,
	     0.18f, 0.15f, 0.10f, 1.0f, error);
	child = lf_ui_win_make(w, "FontString", PART("Title"), panel, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 4.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.78f, 0.25f, 1.0f);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), pane_titles[index]);
	}

	/* --- the list --- */
	for (i = 0; i < LF_UI_FRONTEND_WINDOW_ROWS && (error == NULL || *error == NULL); i++) {
		g_autofree gchar *row_name = g_strdup_printf("%sRow%u", name, i);
		g_autofree gchar *back_name = g_strdup_printf("%sRow%uBack", name, i);
		g_autofree gchar *text_name = g_strdup_printf("%sRow%uText", name, i);
		g_autofree gchar *value_name = g_strdup_printf("%sRow%uValue", name, i);
		LfUiFrame *row;

		row = lf_ui_win_make(w, "Button", row_name, panel, error);
		if (row == NULL)
			break;
		lf_ui_win_place(row, LIST_X, LIST_Y + ROW_H * (gfloat)i, LIST_W, ROW_H);
		lf_ui_win_on_click(row, w, fe_action, index * 1000 + ACT_ROW + (gint)i);
		child = fill(w, row, back_name, 0.0f, 0.0f, LIST_W, ROW_H, 0.6f, 0.5f, 0.25f, 0.35f, error);
		if (child != NULL) {
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(row) + 2);
			lf_ui_frame_hide(child);
		}
		child = lf_ui_win_make(w, "FontString", text_name, row, error);
		if (child != NULL) {
			lf_ui_win_place(child, 2.0f, 1.0f, LIST_W - VALUE_W - 4.0f, ROW_H - 1.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(row) + 3);
		}
		child = lf_ui_win_make(w, "FontString", value_name, row, error);
		if (child != NULL) {
			lf_ui_win_place(child, LIST_W - VALUE_W - 2.0f, 1.0f, VALUE_W, ROW_H - 1.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_RIGHT);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.6f, 1.0f);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(row) + 3);
		}
	}
	button(w, panel, PART("Up"), "Up", LIST_X, 160.0f, 73.0f, fe_action, index * 1000 + ACT_UP, error);
	button(w, panel, PART("Down"), "Down", LIST_X + 77.0f, 160.0f, 73.0f, fe_action, index * 1000 + ACT_DOWN, error);

	/* --- the details (the gallery's picture), the actions, the status --- */
	if (pane_kinds[index] == LF_UI_WINDOW_KIND_GALLERY) {
		child = lf_ui_win_make(w, "Texture", PART("Image"), panel, error);
		if (child != NULL) {
			lf_ui_win_place(child, DETAILS_X, DETAILS_Y, DETAILS_W, IMAGE_H);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_hide(child);
		}
	}
	child = lf_ui_win_make(w, "FontString", PART("Details"), panel, error);
	if (child != NULL) {
		lf_ui_win_place(child, DETAILS_X, DETAILS_Y, DETAILS_W, DETAILS_H);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
	}
	for (i = 0; i < ACTIONS; i++) {
		g_autofree gchar *action_name = g_strdup_printf("%sAction%u", name, i);

		button(w, panel, action_name, "", DETAILS_X + (ACTION_W + 2.5f) * (gfloat)i, ACTION_Y, ACTION_W, fe_action,
		       index * 1000 + ACT_ACTION + (gint)i, error);
	}
	child = lf_ui_win_make(w, "FontString", PART("Status"), panel, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, LIST_X, 183.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.6f, 1.0f);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
	}
	button(w, panel, PART("Close"), "Close", 284.0f, 181.0f, 30.0f, fe_action, index * 1000 + ACT_CLOSE, error);
	g_free(part);
#undef PART
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
}

/* ------------------------------------------------------------------ */
/* the tutorial popup                                                  */
/* ------------------------------------------------------------------ */

/* the session's tutorials (borrowed from the session), or NULL */
static LfTutorials *
tutorials_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	return session != NULL ? lf_tutorials_get_for_session(session) : NULL;
}

/*
 * popup_highlight:
 * G7: the page's target frame (LfTutorials' highlight step) outlined in
 * gold with four edge textures on the popup's root, which covers the
 * canvas; none for a page that points at nothing or a frame that is not
 * showing.
 */
#define HIGHLIGHT_EDGE (2.0f)

static void
popup_highlight(
	LfUiWindows *w,
	const gchar *target
){
	LfUiFrame *frame;
	LfUiFrame *root;
	LfUiRect rect;
	gboolean shown;
	guint i;

	root = lf_ui_win_get(w, LF_UI_TUTORIAL_POPUP_NAME, LF_TYPE_UI_FRAME);
	frame = target != NULL ? lf_ui_manager_get_frame(w->ui, target) : NULL;
	shown = frame != NULL && lf_ui_frame_is_shown(frame) && lf_ui_frame_get_rect(frame, &rect) &&
	        rect.width > 0.0f && rect.height > 0.0f;
	for (i = 0; i < 4; i++) {
		g_autofree gchar *name = g_strdup_printf("TutorialPopupOutline%u", i);
		LfUiFrame *edge;
		gfloat x;
		gfloat y;
		gfloat width;
		gfloat height;

		edge = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
		if (edge == NULL || root == NULL)
			continue;
		if (!shown) {
			lf_ui_frame_hide(edge);
			continue;
		}
		/* top, bottom, left, right: a little outside the frame */
		x = rect.x - HIGHLIGHT_EDGE;
		y = rect.y - HIGHLIGHT_EDGE;
		width = rect.width + 2.0f * HIGHLIGHT_EDGE;
		height = rect.height + 2.0f * HIGHLIGHT_EDGE;
		if (i == 1)
			y = rect.y + rect.height;
		if (i == 3)
			x = rect.x + rect.width;
		if (i < 2)
			height = HIGHLIGHT_EDGE;
		else
			width = HIGHLIGHT_EDGE;
		lf_ui_frame_clear_all_points(edge);
		lf_ui_frame_set_point(edge, LF_UI_POINT_TOP_LEFT, root, LF_UI_POINT_TOP_LEFT, x, y);
		lf_ui_frame_set_size(edge, width, height);
		lf_ui_frame_show(edge);
	}
}

static void
popup_refresh(LfUiWindows *w)
{
	g_autofree gchar *page = NULL;
	g_autofree gchar *wrapped = NULL;
	LfTutorials *tutorials;
	const gchar *id;
	LfUiFrame *next;
	guint count;

	tutorials = tutorials_of(w);
	id = tutorials != NULL ? lf_tutorials_get_pending(tutorials) : NULL;
	if (id == NULL)
		return;
	count = lf_tutorials_get_page_count(tutorials, id);
	page = g_strdup_printf("%u / %u", lf_tutorials_get_current_page(tutorials) + 1, count);
	wrapped = lf_ui_win_wrap(w, lf_tutorials_get_page(tutorials, id, lf_tutorials_get_current_page(tutorials)),
	                         196.0f);
	lf_ui_win_set_text(w, "TutorialPopupTitle", lf_tutorials_get_name(tutorials, id));
	lf_ui_win_set_text(w, "TutorialPopupText", wrapped);
	lf_ui_win_set_text(w, "TutorialPopupPage", page);
	next = lf_ui_win_get(w, "TutorialPopupNext", LF_TYPE_UI_BUTTON);
	if (next != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(next),
		                      lf_tutorials_get_current_page(tutorials) + 1 < count ? "Next" : "Done");
	popup_highlight(w, lf_tutorials_get_page_target(tutorials, id, lf_tutorials_get_current_page(tutorials)));
}

static void
popup_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	static const gchar *const keys[] = { "ui-tutorials", NULL };
	g_autoptr(LfSession) session = NULL;
	LfTutorials *tutorials;

	(void)args;
	tutorials = tutorials_of(w);
	if (tutorials == NULL)
		return;
	switch (id) {
	case POP_NEXT:
		if (lf_tutorials_next_page(tutorials)) {
			popup_refresh(w);
			return;
		}
		break;
	case POP_OFF:
		session = lf_ui_windows_get_session(w);
		if (session != NULL) {
			g_autoptr(GError) error = NULL;

			g_object_set(lf_session_get_config(session), "ui-tutorials", FALSE, NULL);
			if (!lf_feature_list_save(lf_session_get_config(session), keys, NULL, &error))
				g_message("tutorials: %s", error->message);
		}
		lf_tutorials_close(tutorials);
		break;
	case POP_CLOSE:
	default:
		lf_tutorials_close(tutorials);
		break;
	}
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TUTORIAL);
}

/* Escape or any close: the tutorial was read */
static void
on_popup_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	LfTutorials *tutorials;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	tutorials = tutorials_of(w);
	if (tutorials != NULL && lf_tutorials_get_pending(tutorials) != NULL)
		lf_tutorials_close(tutorials);
	lf_ui_windows_state_unref(w);
}

/* LfTutorials::pending: the popup opens over whatever shows */
static void
on_tutorial_pending(
	LfTutorials *tutorials,
	const gchar *id,
	gpointer     user_data
){
	LfUiManager *ui;
	LfUiWindows *w;

	(void)tutorials;
	(void)id;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return;
	lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TUTORIAL);
	popup_refresh(w);
}

static void
build_popup(
	LfUiWindows  *w,
	GError      **error
){
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_TUTORIAL_POPUP_NAME, 0.25f, &panel, error);
	if (root == NULL)
		return;
	fill(w, panel, "TutorialPopupRim", 50.0f, 40.0f, 220.0f, 116.0f, 0.55f, 0.42f, 0.18f, 1.0f, error);
	fill(w, panel, "TutorialPopupBack", 51.0f, 41.0f, 218.0f, 114.0f, 0.10f, 0.08f, 0.12f, 0.97f, error);
	child = lf_ui_win_make(w, "FontString", "TutorialPopupTitle", panel, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 45.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.78f, 0.25f, 1.0f);
	}
	child = lf_ui_win_make(w, "FontString", "TutorialPopupText", panel, error);
	if (child != NULL) {
		lf_ui_win_place(child, 62.0f, 58.0f, 196.0f, 76.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
	}
	child = lf_ui_win_make(w, "FontString", "TutorialPopupPage", panel, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 62.0f, 142.0f);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.7f, 0.66f, 0.56f, 1.0f);
	}
	/* G7: the outline of the part of the window the page talks about (placed by popup_highlight()) */
	for (i = 0; i < 4 && (error == NULL || *error == NULL); i++) {
		g_autofree gchar *outline = g_strdup_printf("TutorialPopupOutline%u", i);

		child = lf_ui_win_make(w, "Texture", outline, root, error);
		if (child == NULL)
			break;
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.95f, 0.78f, 0.25f, 1.0f);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
		lf_ui_frame_hide(child);
	}
	button(w, panel, "TutorialPopupOff", "No more tips", 100.0f, 141.0f, 58.0f, popup_action, POP_OFF, error);
	button(w, panel, "TutorialPopupClose", "Close", 162.0f, 141.0f, 44.0f, popup_action, POP_CLOSE, error);
	button(w, panel, "TutorialPopupNext", "Next", 210.0f, 141.0f, 50.0f, popup_action, POP_NEXT, error);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_popup_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
}

/* ------------------------------------------------------------------ */
/* the console                                                         */
/* ------------------------------------------------------------------ */

static LfDevConsole *
console_of(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	FeState *state;

	state = fe_state(ui);
	session = state != NULL ? (LfSession *)g_weak_ref_get(&state->session) : NULL;
	return session != NULL ? lf_dev_console_get_for_session(session) : NULL;
}

static void
console_refresh(LfUiManager *ui)
{
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *input = NULL;
	LfDevConsole *console;
	LfUiWindows *w;
	FeState *state;
	guint n;
	guint i;

	w = lf_ui_windows_state_peek(ui);
	state = fe_state(ui);
	console = console_of(ui);
	if (w == NULL || state == NULL || console == NULL)
		return;
	/* G7: the drop-down shows ten lines but keeps the scrollback: Page Up and Page Down
	 * (and the wheel) walk back through it; @shown ends @scroll lines before the newest */
	lines = lf_dev_console_get_lines(console, LF_UI_CONSOLE_LINES + state->scroll);
	n = g_strv_length(lines);
	if (n < LF_UI_CONSOLE_LINES + state->scroll)
		state->scroll = n > LF_UI_CONSOLE_LINES ? n - LF_UI_CONSOLE_LINES : 0;
	n -= MIN(n, state->scroll);
	for (i = 0; i < LF_UI_CONSOLE_LINES; i++) {
		g_autofree gchar *name = g_strdup_printf("DevConsoleLine%u", i);
		/* the newest at the bottom */
		gint index = (gint)i - (gint)(LF_UI_CONSOLE_LINES - n);
		const gchar *text = index >= 0 ? lines[index] : "";
		LfUiFrame *frame = lf_ui_win_get(w, name, LF_TYPE_UI_FONT_STRING);

		if (frame == NULL)
			continue;
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
		if (text[0] == '!')
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 1.0f, 0.45f, 0.4f, 1.0f);
		else if (text[0] == '>')
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 0.95f, 0.78f, 0.25f, 1.0f);
		else
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 0.85f, 0.9f, 0.85f, 1.0f);
	}
	input = g_strdup_printf("%s> %s_", lf_dev_console_get_runtime(console), state->input->str);
	lf_ui_win_set_text(w, "DevConsoleInput", input);
	lf_ui_win_set_text(w, "DevConsoleHint", state->hint != NULL ? state->hint : "");
}

/* OnUpdate while shown: the log and the tasks' output come in */
static void
on_console_update(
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
	console_refresh(w->ui);
	lf_ui_windows_state_unref(w);
}

/* OnKeyDown: everything goes to lf_ui_console_key() */
static void
on_console_key(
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
		lf_ui_console_key(w->ui, key);
	lf_ui_windows_state_unref(w);
}

static void
build_console(
	LfUiWindows  *w,
	GError      **error
){
	LfUiFrame *root;
	LfUiFrame *child;
	guint i;

	root = lf_ui_win_make(w, "Frame", LF_UI_CONSOLE_NAME, NULL, error);
	if (root == NULL)
		return;
	lf_ui_frame_set_point(root, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
	lf_ui_frame_set_point(root, LF_UI_POINT_TOP_RIGHT, NULL, LF_UI_POINT_TOP_RIGHT, 0.0f, 0.0f);
	lf_ui_frame_set_size(root, 0.0f, CONSOLE_H);
	lf_ui_frame_set_strata(root, LF_UI_STRATA_TOOLTIP);
	lf_ui_frame_set_mouse_enabled(root, TRUE);
	lf_ui_frame_set_keyboard_enabled(root, TRUE);
	lf_ui_frame_hide(root);
	child = lf_ui_win_make(w, "Texture", "DevConsoleBack", root, error);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.02f, 0.03f, 0.05f, 0.88f);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
	}
	child = lf_ui_win_make(w, "Texture", "DevConsoleEdge", root, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT, 0.0f, 0.0f);
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, 0.0f, 0.0f);
		lf_ui_frame_set_size(child, 0.0f, 1.0f);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.55f, 0.42f, 0.18f, 1.0f);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
	}
	for (i = 0; i < LF_UI_CONSOLE_LINES && (error == NULL || *error == NULL); i++) {
		g_autofree gchar *name = g_strdup_printf("DevConsoleLine%u", i);

		child = lf_ui_win_make(w, "FontString", name, root, error);
		if (child == NULL)
			break;
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 4.0f,
		                      3.0f + CONSOLE_LINE_H * (gfloat)i);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
	}
	child = lf_ui_win_make(w, "FontString", "DevConsoleHint", root, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT, 4.0f, -13.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.6f, 0.7f, 0.85f, 1.0f);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
	}
	child = lf_ui_win_make(w, "FontString", "DevConsoleInput", root, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT, 4.0f, -3.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 1.0f, 1.0f, 0.85f, 1.0f);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_console_update, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_console_key, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
}

gboolean
lf_ui_console_is_open(LfUiManager *ui)
{
	LfUiFrame *root;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	root = lf_ui_manager_get_frame(ui, LF_UI_CONSOLE_NAME);
	return root != NULL && lf_ui_frame_is_shown(root);
}

gboolean
lf_ui_console_set_open(
	LfUiManager *ui,
	gboolean     open
){
	LfDevConsole *console;
	LfUiFrame *root;
	FeState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	console = console_of(ui);
	root = lf_ui_manager_get_frame(ui, LF_UI_CONSOLE_NAME);
	state = fe_state(ui);
	if (console == NULL || root == NULL || state == NULL)
		return FALSE;
	lf_dev_console_set_open(console, open);
	if (open) {
		lf_ui_frame_show(root);
		lf_ui_manager_set_focus(ui, root);
		console_refresh(ui);
	} else {
		if (lf_ui_manager_get_focus(ui) == root)
			lf_ui_manager_set_focus(ui, NULL);
		lf_ui_frame_hide(root);
		g_clear_pointer(&state->hint, g_free);
	}
	return TRUE;
}

const gchar *
lf_ui_console_get_input(LfUiManager *ui)
{
	FeState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	state = fe_state(ui);
	return state != NULL ? state->input->str : "";
}

/* the character a routed key types, 0 for none */
static gunichar
typed_char(const gchar *key)
{
	if (g_utf8_strlen(key, -1) == 1 && g_unichar_isprint(g_utf8_get_char(key)))
		return g_utf8_get_char(key);
	if (g_ascii_strcasecmp(key, "Space") == 0)
		return ' ';
	return 0;
}

gboolean
lf_ui_console_key(
	LfUiManager *ui,
	const gchar *key
){
	LfDevConsole *console;
	FeState *state;
	gunichar c;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	console = console_of(ui);
	state = fe_state(ui);
	if (console == NULL || state == NULL || !lf_ui_console_is_open(ui))
		return FALSE;

	/* --- the console key itself and Escape close it --- */
	if (g_ascii_strcasecmp(key, "Escape") == 0 || g_ascii_strcasecmp(key, "Grave") == 0 ||
	    strcmp(key, "`") == 0 || strcmp(key, "~") == 0) {
		lf_ui_console_set_open(ui, FALSE);
		return TRUE;
	}
	if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		g_autofree gchar *line = g_strdup(state->input->str);
		g_autofree gchar *result = NULL;

		g_string_truncate(state->input, 0);
		g_clear_pointer(&state->hint, g_free);
		/* the line, its output and its error are in the scrollback */
		state->scroll = 0;
		result = lf_dev_console_run(console, line, NULL);
	} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (state->input->len > 0) {
			const gchar *last = g_utf8_find_prev_char(state->input->str, state->input->str + state->input->len);

			g_string_truncate(state->input, last != NULL ? (gsize)(last - state->input->str) : 0);
		}
	} else if (g_ascii_strcasecmp(key, "PageUp") == 0 || g_ascii_strcasecmp(key, "Page Up") == 0) {
		/* the refresh clamps it to the scrollback */
		state->scroll += LF_UI_CONSOLE_LINES / 2;
	} else if (g_ascii_strcasecmp(key, "PageDown") == 0 || g_ascii_strcasecmp(key, "Page Down") == 0) {
		state->scroll = state->scroll > LF_UI_CONSOLE_LINES / 2 ? state->scroll - LF_UI_CONSOLE_LINES / 2 : 0;
	} else if (g_ascii_strcasecmp(key, "Up") == 0) {
		const gchar *entry = lf_dev_console_history_previous(console);

		if (entry != NULL)
			g_string_assign(state->input, entry);
	} else if (g_ascii_strcasecmp(key, "Down") == 0) {
		const gchar *entry = lf_dev_console_history_next(console);

		g_string_assign(state->input, entry != NULL ? entry : "");
	} else if (g_ascii_strcasecmp(key, "Tab") == 0) {
		g_auto(GStrv) candidates = lf_dev_console_complete(console, state->input->str);
		g_autofree gchar *line = lf_dev_console_complete_line(console, state->input->str);
		guint n = g_strv_length(candidates);

		g_string_assign(state->input, line);
		g_free(state->hint);
		state->hint = NULL;
		if (n > 1) {
			GString *hint = g_string_new(NULL);
			guint i;

			for (i = 0; i < n && i < 8; i++)
				g_string_append_printf(hint, "%s%s", i > 0 ? "  " : "", candidates[i]);
			if (n > 8)
				g_string_append_printf(hint, "  (+%u)", n - 8);
			state->hint = g_string_free(hint, FALSE);
		}
	} else if ((c = typed_char(key)) != 0) {
		g_string_append_unichar(state->input, c);
	} else {
		return FALSE;
	}
	console_refresh(ui);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* public                                                              */
/* ------------------------------------------------------------------ */

gboolean
lf_ui_frontend_windows_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	FeState *state;
	LfTutorials *tutorials;
	gint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (fe_state(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_PROFILES_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the front-end windows exist already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(FeState, 1);
	for (i = 0; i < PANES; i++) {
		state->panes[i].kind = pane_kinds[i];
		state->panes[i].name = pane_names[i];
		state->panes[i].rows = g_array_new(FALSE, TRUE, sizeof(Row));
		g_array_set_clear_func(state->panes[i].rows, row_clear);
	}
	g_weak_ref_init(&state->session, session);
	g_weak_ref_init(&state->mod_host, NULL);
	g_weak_ref_init(&state->tutorials, NULL);
	state->input = g_string_new(NULL);
	g_object_set_data_full(G_OBJECT(ui), FE_STATE_KEY, state, fe_state_free);

	for (i = 0; i < PANES && local == NULL; i++)
		build_page(w, i, &local);
	if (local == NULL)
		build_popup(w, &local);
	if (local == NULL)
		build_console(w, &local);
	if (local != NULL) {
		g_object_set_data(G_OBJECT(ui), FE_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}

	/* the popup follows the session's tutorials */
	tutorials = lf_tutorials_get_for_session(session);
	if (tutorials != NULL) {
		g_weak_ref_set(&state->tutorials, tutorials);
		state->pending_id = g_signal_connect(tutorials, "pending", G_CALLBACK(on_tutorial_pending), ui);
	}
	return TRUE;
}

gboolean
lf_ui_frontend_windows_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (strcmp(action, "console") != 0 || console_of(ui) == NULL)
		return FALSE;
	return lf_ui_console_set_open(ui, !lf_ui_console_is_open(ui));
}

void
lf_ui_frontend_windows_fill_credits(LfUiManager *ui)
{
	LfUiWindows *w;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return;
	lf_ui_win_set_text(w, "CreditsWindowTitle", "librefall");
	lf_ui_win_set_text(w, "CreditsWindowText",
	                   "A free engine for The Elder Scrolls II: Daggerfall\n"
	                   "built on libregnum, by Zach Podbielniak\n\n"
	                   "In the spirit of Daggerfall Unity (Interkarma and the\n"
	                   "Daggerfall Workshop) and Daggerfall Online,\n"
	                   "whose MIT licensed code parts of it port\n\n"
	                   "Daggerfall itself is Bethesda Softworks'; librefall\n"
	                   "reads the game from your own copy\n\n"
	                   "Free software under the GNU AGPL, version 3 or later\n\n"
	                   "Click to continue");
}

void
lf_ui_frontend_windows_set_mod_host(
	LfUiManager *ui,
	GObject     *host
){
	FeState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(host == NULL || LF_IS_MOD_HOST(host));

	state = fe_state(ui);
	if (state != NULL)
		g_weak_ref_set(&state->mod_host, host);
}

void
lf_ui_frontend_windows_set_mod_settings_func(
	LfUiManager         *ui,
	LfUiModSettingsFunc  func,
	gpointer             user_data,
	GDestroyNotify       destroy
){
	FeState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = fe_state(ui);
	if (state == NULL) {
		if (destroy != NULL && user_data != NULL)
			destroy(user_data);
		return;
	}
	if (state->settings_destroy != NULL && state->settings_data != NULL)
		state->settings_destroy(state->settings_data);
	state->settings_func = func;
	state->settings_data = func != NULL ? user_data : NULL;
	state->settings_destroy = func != NULL ? destroy : NULL;
}

gboolean
lf_ui_frontend_window_refresh(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	LfUiWindows *w;
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	pane = pane_for(ui, kind);
	if (w == NULL || pane == NULL)
		return FALSE;
	update_pane(w, pane);
	return TRUE;
}

guint
lf_ui_frontend_window_get_row_count(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);
	pane = pane_for(ui, kind);
	return pane != NULL ? pane->rows->len : 0;
}

const gchar *
lf_ui_frontend_window_get_row_text(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           index
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	pane = pane_for(ui, kind);
	return pane != NULL && index < pane->rows->len ? g_array_index(pane->rows, Row, index).joined : NULL;
}

gboolean
lf_ui_frontend_window_select(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *key
){
	LfUiWindows *w;
	Pane *pane;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	pane = pane_for(ui, kind);
	if (w == NULL || pane == NULL || key == NULL)
		return FALSE;
	for (i = 0; i < pane->rows->len; i++) {
		const Row *row = &g_array_index(pane->rows, Row, i);

		if (!row->header && g_strcmp0(row->key, key) == 0) {
			g_free(pane->selected);
			pane->selected = g_strdup(key);
			update_pane(w, pane);
			return TRUE;
		}
	}
	return FALSE;
}

const gchar *
lf_ui_frontend_window_get_selected(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	pane = pane_for(ui, kind);
	return pane != NULL ? pane->selected : NULL;
}

const gchar *
lf_ui_frontend_window_get_details(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	pane = pane_for(ui, kind);
	return pane != NULL ? pane->details : NULL;
}

const gchar *
lf_ui_frontend_window_get_status(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	pane = pane_for(ui, kind);
	return pane != NULL ? pane->status : NULL;
}

const gchar *
lf_ui_frontend_window_get_action_label(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           action
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	pane = pane_for(ui, kind);
	return pane != NULL && action < ACTIONS ? pane->labels[action] : NULL;
}

gboolean
lf_ui_frontend_window_press(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           action
){
	LfUiWindows *w;
	gint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	index = pane_index(kind);
	if (w == NULL || index < 0 || action >= ACTIONS || pane_for(ui, kind)->labels[action] == NULL)
		return FALSE;
	fe_action(w, index * 1000 + ACT_ACTION + (gint)action, NULL);
	return TRUE;
}
