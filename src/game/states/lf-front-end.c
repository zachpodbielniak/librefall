/*
 * lf-front-end.c - intro, title menu, character creation, then the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The stage machine (M4 contract, U4.0) and its UI binding (U4.7): the
 * title menu, the creation windows of the chargen stage, the HUD hidden
 * until the game runs, Escape in the menus, and loads from the title.
 *
 * The title menu is Daggerfall Unity's DaggerfallStartWindow (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): the classic start
 * window PICK03I0.IMG from the user's ARENA2 with invisible buttons over
 * its art at DFU's rectangles (Load Game 72,45 147x15; Start New Game
 * 72,99 147x15; Exit 125,145 41x15) and its hotkeys (DFU's
 * DialogShortcuts.txt: L load, S start, E exit; librefall adds O for
 * Options).  librefall adds an Options button under the art and a
 * message line.  A death returns here (lf_front_end_return_to_title()
 * from the game stage, called by the death screen).
 *
 * Character creation runs U4.2's LfChargen and its windows; a failure
 * to load its data leaves the front end on the title with the reason
 * (no silent quick start).  The windowed state lives
 * in lf-front-end-states.c, the intro playback in lf-video-state.c
 * (U4.8).  See docs/game/front-end.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

static const gchar * const intro_videos[] = {
	"ANIM0000.VID",
	"ANIM0011.VID",
	"DAG2.VID",
	NULL
};

/* DaggerfallStartWindow.nativeImgName */
#define TITLE_ART "classic:PICK03I0.IMG"

/* the title's buttons */
enum {
	TITLE_LOAD,
	TITLE_NEW_GAME,
	TITLE_EXIT,
	TITLE_OPTIONS
};

enum {
	SIGNAL_STAGE_CHANGED,
	SIGNAL_GAME_STARTED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfFrontEnd {
	GObject          parent_instance;

	LfSession       *session;          /* owned */
	LfChargen       *chargen;          /* owned, nullable */
	LfFrontEndStage  stage;
	gulong           loaded_id;        /* LfSaveGame::loaded */
	gchar           *message;          /* the title menu's message line */

	/* the attached UI (lf_front_end_attach_ui()) */
	LfUiManager     *ui;               /* owned, nullable */
	gboolean         chargen_windows;  /* the creation windows are installed */
	gboolean         hud_hidden;       /* we hid the HUD */
};

G_DEFINE_FINAL_TYPE(LfFrontEnd, lf_front_end, G_TYPE_OBJECT)

static void sync_ui(LfFrontEnd *self);

const gchar * const *
lf_front_end_get_intro_videos(void)
{
	return intro_videos;
}

LfFrontEndStage
lf_front_end_resolve_first_stage(LfConfig *config)
{
	gboolean intro;
	gboolean skip_intro;
	gboolean quick;
	gboolean skip_chargen;

	g_return_val_if_fail(LF_IS_CONFIG(config), LF_FRONT_END_STAGE_GAME);

	g_object_get(config,
	             "video-intro", &intro,
	             "start-skip-intro", &skip_intro,
	             "start-quick-character", &quick,
	             "start-skip-chargen", &skip_chargen,
	             NULL);
	if (!skip_intro)
		return intro ? LF_FRONT_END_STAGE_INTRO : LF_FRONT_END_STAGE_TITLE;
	if (quick || skip_chargen)
		return LF_FRONT_END_STAGE_GAME;
	return LF_FRONT_END_STAGE_CHARGEN;
}

/* replaces the title menu's message (NULL clears it) */
static void
set_message(
	LfFrontEnd  *self,
	const gchar *message
){
	g_free(self->message);
	self->message = g_strdup(message);
	sync_ui(self);
}

/* the creation windows go with their flow */
static void
uninstall_chargen_windows(LfFrontEnd *self)
{
	if (self->ui != NULL && self->chargen_windows)
		lf_chargen_windows_uninstall(self->ui);
	self->chargen_windows = FALSE;
}

static void
drop_chargen(LfFrontEnd *self)
{
	uninstall_chargen_windows(self);
	if (self->chargen == NULL)
		return;
	g_signal_handlers_disconnect_by_data(self->chargen, self);
	g_clear_object(&self->chargen);
}

/* forgets the attached UI's frames (the manager may already be going) */
static void
destroy_title(LfFrontEnd *self)
{
	LfUiFrame *title;

	if (self->ui == NULL)
		return;
	title = lf_ui_manager_get_frame(self->ui, LF_UI_TITLE_MENU_NAME);
	if (title != NULL)
		lf_ui_manager_destroy_frame(self->ui, title);
}

static void
lf_front_end_dispose(GObject *object)
{
	LfFrontEnd *self;
	LfSaveGame *save;

	self = LF_FRONT_END(object);
	lf_front_end_detach_ui(self);
	drop_chargen(self);
	if (self->session != NULL && self->loaded_id != 0) {
		save = lf_session_get_save_game(self->session);
		if (save != NULL)
			g_clear_signal_handler(&self->loaded_id, save);
		self->loaded_id = 0;
	}
	g_clear_object(&self->session);

	G_OBJECT_CLASS(lf_front_end_parent_class)->dispose(object);
}

static void
lf_front_end_finalize(GObject *object)
{
	g_free(LF_FRONT_END(object)->message);

	G_OBJECT_CLASS(lf_front_end_parent_class)->finalize(object);
}

static void
lf_front_end_class_init(LfFrontEndClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_front_end_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_front_end_finalize;

	/* documented in lf-front-end.h */
	signals[SIGNAL_STAGE_CHANGED] = g_signal_new("stage-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_FRONT_END_STAGE);
	signals[SIGNAL_GAME_STARTED] = g_signal_new("game-started",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 0);
}

static void
lf_front_end_init(LfFrontEnd *self)
{
	self->session = NULL;
	self->chargen = NULL;
	self->stage = LF_FRONT_END_STAGE_INTRO;
	self->loaded_id = 0;
	self->message = NULL;
	self->ui = NULL;
	self->chargen_windows = FALSE;
	self->hud_hidden = FALSE;
}

/*
 * set_stage:
 * The UI follows first (menus shown or hidden, windows closed), then
 * the stage-changed listeners run.
 */
static void
set_stage(
	LfFrontEnd      *self,
	LfFrontEndStage  stage
){
	if (self->stage == stage)
		return;
	self->stage = stage;
	sync_ui(self);
	g_signal_emit(self, signals[SIGNAL_STAGE_CHANGED], 0, (gint)stage);
}

/* the game runs: GAME, then game-started (LfGame uploads the world) */
static void
enter_game(LfFrontEnd *self)
{
	drop_chargen(self);
	g_clear_pointer(&self->message, g_free);
	set_stage(self, LF_FRONT_END_STAGE_GAME);
	g_signal_emit(self, signals[SIGNAL_GAME_STARTED], 0);
}

/*
 * on_save_loaded:
 * LfSaveGame::loaded: a load before the game runs (the load window
 * opened from the title, a script) starts the game; loads of a running
 * game are its own business.
 */
static void
on_save_loaded(
	LfSaveGame  *save,
	const gchar *slot,
	gpointer     user_data
){
	LfFrontEnd *self;

	(void)save;
	self = LF_FRONT_END(user_data);
	if (self->stage == LF_FRONT_END_STAGE_GAME)
		return;
	g_debug("front end: loaded %s from the menus", slot);
	enter_game(self);
}

LfFrontEnd *
lf_front_end_new(LfSession *session)
{
	LfFrontEnd *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfFrontEnd *)g_object_new(LF_TYPE_FRONT_END, NULL);
	self->session = (LfSession *)g_object_ref(session);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		self->loaded_id = g_signal_connect(save, "loaded", G_CALLBACK(on_save_loaded), self);
	return self;
}

LfSession *
lf_front_end_get_session(LfFrontEnd *self)
{
	g_return_val_if_fail(LF_IS_FRONT_END(self), NULL);

	return self->session;
}

LfFrontEndStage
lf_front_end_get_stage(LfFrontEnd *self)
{
	g_return_val_if_fail(LF_IS_FRONT_END(self), LF_FRONT_END_STAGE_GAME);

	return self->stage;
}

LfChargen *
lf_front_end_get_chargen(LfFrontEnd *self)
{
	g_return_val_if_fail(LF_IS_FRONT_END(self), NULL);

	return self->chargen;
}

const gchar *
lf_front_end_get_message(LfFrontEnd *self)
{
	g_return_val_if_fail(LF_IS_FRONT_END(self), NULL);

	return self->message;
}

LfUiManager *
lf_front_end_get_ui(LfFrontEnd *self)
{
	g_return_val_if_fail(LF_IS_FRONT_END(self), NULL);

	return self->ui;
}

gboolean
lf_front_end_begin(
	LfFrontEnd  *self,
	GError     **error
){
	LfFrontEndStage first;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	first = lf_front_end_resolve_first_stage(lf_session_get_config(self->session));
	if (first == LF_FRONT_END_STAGE_INTRO || first == LF_FRONT_END_STAGE_TITLE) {
		/* the initial stage is INTRO: entering TITLE notifies */
		self->stage = LF_FRONT_END_STAGE_INTRO;
		set_stage(self, first);
		return TRUE;
	}
	return lf_front_end_new_game(self, error);
}

void
lf_front_end_intro_finished(LfFrontEnd *self)
{
	g_return_if_fail(LF_IS_FRONT_END(self));

	if (self->stage == LF_FRONT_END_STAGE_INTRO)
		set_stage(self, LF_FRONT_END_STAGE_TITLE);
}

/* LfChargen::finished: the character starts the game */
static void
on_chargen_finished(
	LfChargen           *chargen,
	LfCharacterDocument *document,
	gpointer             user_data
){
	LfFrontEnd *self;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfCharacterDocument) held = NULL;

	(void)chargen;
	self = LF_FRONT_END(user_data);
	held = lf_character_document_ref(document);
	/* keep ourselves alive: the start drops the chargen emitting this */
	g_object_ref(self);
	if (!lf_front_end_start_game(self, held, &error)) {
		g_warning("front end: the new game failed: %s", error->message);
		set_message(self, error->message);
	}
	g_object_unref(self);
}

/* LfChargen::cancelled: back to the title menu */
static void
on_chargen_cancelled(
	LfChargen *chargen,
	gpointer   user_data
){
	(void)chargen;
	lf_front_end_return_to_title(LF_FRONT_END(user_data));
}

gboolean
lf_front_end_new_game(
	LfFrontEnd  *self,
	GError     **error
){
	g_autoptr(GError) local = NULL;
	LfConfig *config;
	gboolean quick;
	gboolean skip_chargen;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->stage == LF_FRONT_END_STAGE_GAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the game runs already");
		return FALSE;
	}
	config = lf_session_get_config(self->session);
	g_object_get(config,
	             "start-quick-character", &quick,
	             "start-skip-chargen", &skip_chargen,
	             NULL);
	if (quick)
		return lf_front_end_start_game(self, NULL, error);

	drop_chargen(self);
	self->chargen = lf_chargen_new(self->session);
	if (!lf_chargen_load_data(self->chargen, &local)) {
		drop_chargen(self);
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "character creation: ");
		return FALSE;
	}

	if (skip_chargen) {
		LfCharacterDocument *document;
		g_autoptr(LfCharacterDocument) held = NULL;

		document = lf_chargen_roll_random(self->chargen, &local);
		if (document == NULL) {
			drop_chargen(self);
			g_propagate_prefixed_error(error, g_steal_pointer(&local),
			                           "random character: ");
			return FALSE;
		}
		held = lf_character_document_ref(document);
		return lf_front_end_start_game(self, held, error);
	}

	/* a presented front end needs the creation windows before the stage */
	if (self->ui != NULL) {
		if (lf_chargen_windows_install(self->ui, self->chargen, &local) == NULL) {
			drop_chargen(self);
			g_propagate_prefixed_error(error, g_steal_pointer(&local),
			                           "character creation windows: ");
			return FALSE;
		}
		self->chargen_windows = TRUE;
	}

	g_signal_connect(self->chargen, "finished", G_CALLBACK(on_chargen_finished), self);
	g_signal_connect(self->chargen, "cancelled", G_CALLBACK(on_chargen_cancelled), self);
	g_clear_pointer(&self->message, g_free);
	set_stage(self, LF_FRONT_END_STAGE_CHARGEN);
	return TRUE;
}

gboolean
lf_front_end_start_game(
	LfFrontEnd           *self,
	LfCharacterDocument  *character,
	GError              **error
){
	g_autoptr(LfNewGameOptions) options = NULL;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	options = lf_new_game_options_new_from_config(lf_session_get_config(self->session));
	if (character != NULL) {
		options->quick_character = FALSE;
		lf_new_game_options_set_character(options, character);
	} else {
		options->quick_character = TRUE;
	}
	if (!lf_new_game_start(self->session, options, error))
		return FALSE;

	enter_game(self);
	return TRUE;
}

gboolean
lf_front_end_load_game(
	LfFrontEnd   *self,
	const gchar  *slot,
	GError      **error
){
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(slot != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	save = lf_session_get_save_game(self->session);
	if (save == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "this session has no save games");
		return FALSE;
	}
	if (!lf_save_game_load(save, slot, error))
		return FALSE;

	/* on_save_loaded() normally entered the game already */
	if (self->stage != LF_FRONT_END_STAGE_GAME)
		enter_game(self);
	return TRUE;
}

/*
 * lf_front_end_return_to_title:
 * From character creation (cancelled) and from the game (the death
 * screen, DFU's StateManager going back to the start state): the
 * session keeps its world until a new game or a load replaces it.
 */
void
lf_front_end_return_to_title(LfFrontEnd *self)
{
	g_return_if_fail(LF_IS_FRONT_END(self));

	drop_chargen(self);
	set_stage(self, LF_FRONT_END_STAGE_TITLE);
}

void
lf_front_end_quit(LfFrontEnd *self)
{
	g_return_if_fail(LF_IS_FRONT_END(self));

	lf_session_request_quit(self->session, 0);
}

/* ------------------------------------------------------------------ */
/* the UI binding                                                     */
/* ------------------------------------------------------------------ */

/* the closure of a title button: a weak front end and the button */
typedef struct {
	GWeakRef front_end;
	gint     id;
} TitleClick;

static TitleClick *
title_click_new(
	LfFrontEnd *self,
	gint        id
){
	TitleClick *click;

	click = g_new0(TitleClick, 1);
	g_weak_ref_init(&click->front_end, self);
	click->id = id;
	return click;
}

static void
title_click_free(gpointer data)
{
	TitleClick *click;

	click = (TitleClick *)data;
	g_weak_ref_clear(&click->front_end);
	g_free(click);
}

/* opens a built-in window over the title, or says why it cannot */
static void
open_window(
	LfFrontEnd     *self,
	LfUiWindowKind  kind,
	const gchar    *what
){
	g_autofree gchar *note = NULL;

	if (self->ui != NULL && lf_ui_windows_open(self->ui, kind))
		return;
	note = g_strdup_printf(LF_TR("The %s window is not available."), what);
	set_message(self, note);
}

/*
 * title_activate:
 * A title button (clicked or by its hotkey): only on the title stage
 * and only while no window covers the menu.
 */
static void
title_activate(
	LfFrontEnd *self,
	gint        id
){
	g_autoptr(GError) error = NULL;

	if (self->stage != LF_FRONT_END_STAGE_TITLE)
		return;
	/* the menu sits under the windows: they take the clicks first */
	if (self->ui != NULL && lf_ui_windows_any_open(self->ui))
		return;

	switch (id) {
	case TITLE_LOAD:
		open_window(self, LF_UI_WINDOW_KIND_LOAD, "load");
		break;
	case TITLE_NEW_GAME:
		if (!lf_front_end_new_game(self, &error)) {
			g_warning("front end: new game: %s", error->message);
			set_message(self, error->message);
		}
		break;
	case TITLE_EXIT:
		lf_front_end_quit(self);
		break;
	case TITLE_OPTIONS:
		open_window(self, LF_UI_WINDOW_KIND_OPTIONS, "options");
		break;
	default:
		break;
	}
}

static void
on_title_click(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfFrontEnd) self = NULL;
	TitleClick *click;

	(void)frame;
	(void)slot;
	(void)args;
	click = (TitleClick *)user_data;
	self = (LfFrontEnd *)g_weak_ref_get(&click->front_end);
	if (self != NULL)
		title_activate(self, click->id);
}

/*
 * title_button_for_key:
 * DaggerfallStartWindow's hotkeys (DialogShortcuts.txt MainMenuLoad L,
 * MainMenuStart S, MainMenuExit E) plus O for librefall's Options; -1
 * for other keys.
 */
static gint
title_button_for_key(const gchar *key)
{
	if (key == NULL || key[0] == '\0' || key[1] != '\0')
		return -1;
	switch (g_ascii_toupper(key[0])) {
	case 'L':
		return TITLE_LOAD;
	case 'S':
		return TITLE_NEW_GAME;
	case 'E':
		return TITLE_EXIT;
	case 'O':
		return TITLE_OPTIONS;
	default:
		return -1;
	}
}

/* LF_UI_SCRIPT_ON_KEY_DOWN of the title menu: a hotkey activates its button */
static void
on_title_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfFrontEnd) self = NULL;
	gint id;

	(void)frame;
	(void)slot;
	id = title_button_for_key(args != NULL ? lf_hook_event_get_string(args, "key") : NULL);
	if (id < 0)
		return;
	self = (LfFrontEnd *)g_weak_ref_get(&((TitleClick *)user_data)->front_end);
	if (self != NULL)
		title_activate(self, id);
}

/*
 * on_title_update:
 * The title menu keeps the keyboard while it is shown and no window is
 * open over it (a click elsewhere, or a closed window, took it away).
 */
static void
on_title_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfFrontEnd) self = NULL;
	LfUiFrame *focus;

	(void)slot;
	(void)args;
	self = (LfFrontEnd *)g_weak_ref_get(&((TitleClick *)user_data)->front_end);
	if (self == NULL || self->ui == NULL || self->stage != LF_FRONT_END_STAGE_TITLE ||
	    !lf_ui_frame_is_visible(frame) || lf_ui_windows_any_open(self->ui))
		return;
	focus = lf_ui_manager_get_focus(self->ui);
	if (focus == frame)
		return;
	if (focus == NULL || !lf_ui_frame_is_visible(focus))
		lf_ui_manager_set_focus(self->ui, frame);
}

/* creates a frame; does nothing when @error holds an error already */
static LfUiFrame *
make_frame(
	LfUiManager  *ui,
	const gchar  *type,
	const gchar  *name,
	LfUiFrame    *parent,
	GError      **error
){
	if (*error != NULL)
		return NULL;
	return lf_ui_manager_create_frame(ui, type, name, parent, NULL, error);
}

/* an invisible (or labelled) button at DFU's native rectangle */
static void
make_button(
	LfFrontEnd   *self,
	LfUiFrame    *panel,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	const gchar  *label,
	GError      **error
){
	LfUiFrame *button;
	TitleClick *click;

	button = make_frame(self->ui, "Button", name, panel, error);
	if (button == NULL)
		return;
	lf_ui_frame_set_point(button, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	lf_ui_frame_set_size(button, width, height);
	if (label != NULL) {
		LfUiFontString *text;

		lf_ui_button_set_text(LF_UI_BUTTON(button), label);
		text = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
		if (text != NULL) {
			lf_ui_frame_clear_all_points(LF_UI_FRAME(text));
			lf_ui_frame_set_point(LF_UI_FRAME(text), LF_UI_POINT_CENTER, NULL,
			                      LF_UI_POINT_CENTER, 0.0f, 0.0f);
		}
	}
	click = title_click_new(self, id);
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_CLICK, on_title_click, click,
	                       title_click_free);
	lf_ui_frame_set_mouse_enabled(button, TRUE);
}

/*
 * build_title:
 * TitleMenu (strata high, the whole canvas, black) > TitleMenuPanel
 * (320x200, centred) > TitleMenuArt (PICK03I0.IMG) and the buttons;
 * TitleMenuOptions under DFU's Exit button, TitleMenuMessage at the
 * bottom edge.
 */
static gboolean
build_title(
	LfFrontEnd  *self,
	GError     **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;

	root = make_frame(self->ui, "Frame", LF_UI_TITLE_MENU_NAME, NULL, &local);
	if (root != NULL) {
		lf_ui_frame_set_all_points(root, NULL);
		lf_ui_frame_set_strata(root, LF_UI_STRATA_HIGH);
		lf_ui_frame_set_mouse_enabled(root, TRUE);
		/* the hotkeys: the menu holds the keyboard while it is shown */
		lf_ui_frame_set_keyboard_enabled(root, TRUE);
		lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_title_key,
		                       title_click_new(self, -1), title_click_free);
		lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_title_update,
		                       title_click_new(self, -1), title_click_free);
		lf_ui_frame_hide(root);
	}
	child = make_frame(self->ui, "Texture", "TitleMenuBackground", root, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.0f, 0.0f, 0.0f, 1.0f);
	}
	panel = make_frame(self->ui, "Frame", "TitleMenuPanel", root, &local);
	if (panel != NULL) {
		lf_ui_frame_set_point(panel, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER,
		                      0.0f, 0.0f);
		lf_ui_frame_set_size(panel, 320.0f, 200.0f);
	}
	child = make_frame(self->ui, "Texture", "TitleMenuArt", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(child), TITLE_ART);
	}

	/* DaggerfallStartWindow.Setup() */
	make_button(self, panel, "TitleMenuLoad", 72.0f, 45.0f, 147.0f, 15.0f, TITLE_LOAD,
	            NULL, &local);
	make_button(self, panel, "TitleMenuNewGame", 72.0f, 99.0f, 147.0f, 15.0f,
	            TITLE_NEW_GAME, NULL, &local);
	make_button(self, panel, "TitleMenuExit", 125.0f, 145.0f, 41.0f, 15.0f, TITLE_EXIT,
	            NULL, &local);
	/* librefall: the options window has no classic button */
	make_button(self, panel, "TitleMenuOptions", 115.0f, 166.0f, 61.0f, 12.0f,
	            TITLE_OPTIONS, LF_N("Options"), &local);

	child = make_frame(self->ui, "FontString", "TitleMenuMessage", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM,
		                      0.0f, -4.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}

	if (local != NULL) {
		destroy_title(self);
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	return TRUE;
}

/*
 * sync_ui:
 * Shows what the stage presents: the title menu (with the message) in
 * TITLE; in GAME the front-end windows close, the creation windows go
 * and the HUD comes back.  Runs on every stage change and message.
 */
static void
sync_ui(LfFrontEnd *self)
{
	LfUiFrame *title;
	LfUiFrame *message;
	LfUiFrame *hud;
	gboolean game;

	if (self->ui == NULL)
		return;
	game = self->stage == LF_FRONT_END_STAGE_GAME;

	title = lf_ui_manager_get_frame(self->ui, LF_UI_TITLE_MENU_NAME);
	if (title != NULL) {
		if (self->stage == LF_FRONT_END_STAGE_TITLE) {
			lf_ui_frame_show(title);
			/* the hotkeys reach the menu */
			if (!lf_ui_windows_any_open(self->ui))
				lf_ui_manager_set_focus(self->ui, title);
		} else {
			if (lf_ui_manager_get_focus(self->ui) == title)
				lf_ui_manager_set_focus(self->ui, NULL);
			lf_ui_frame_hide(title);
		}
	}
	message = lf_ui_manager_get_frame(self->ui, "TitleMenuMessage");
	if (message != NULL && LF_IS_UI_FONT_STRING(message))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(message), self->message);

	if (self->stage != LF_FRONT_END_STAGE_CHARGEN)
		uninstall_chargen_windows(self);

	/* the windows opened from the title close with it */
	if (game || self->stage == LF_FRONT_END_STAGE_CHARGEN) {
		lf_ui_windows_close(self->ui, LF_UI_WINDOW_KIND_OPTIONS);
		lf_ui_windows_close(self->ui, LF_UI_WINDOW_KIND_LOAD);
	}

	hud = lf_ui_manager_get_frame(self->ui, LF_UI_HUD_NAME);
	if (hud != NULL) {
		if (!game && lf_ui_frame_is_shown(hud)) {
			lf_ui_frame_hide(hud);
			self->hud_hidden = TRUE;
		} else if (game && self->hud_hidden) {
			lf_ui_frame_show(hud);
			self->hud_hidden = FALSE;
		}
	}
}

gboolean
lf_front_end_attach_ui(
	LfFrontEnd   *self,
	LfUiManager  *ui,
	GError      **error
){
	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->ui != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the front end has a UI already");
		return FALSE;
	}
	if (lf_ui_manager_get_frame(ui, LF_UI_TITLE_MENU_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a frame named %s exists already",
		            LF_UI_TITLE_MENU_NAME);
		return FALSE;
	}
	self->ui = (LfUiManager *)g_object_ref(ui);
	if (!build_title(self, error)) {
		g_clear_object(&self->ui);
		return FALSE;
	}
	/* a death in the game this front end starts returns to its title */
	lf_ui_windows_set_front_end(ui, self);

	/* a front end that began in the chargen stage gets its windows now */
	if (self->stage == LF_FRONT_END_STAGE_CHARGEN && self->chargen != NULL) {
		if (lf_chargen_windows_install(ui, self->chargen, error) == NULL) {
			destroy_title(self);
			g_clear_object(&self->ui);
			return FALSE;
		}
		self->chargen_windows = TRUE;
	}
	sync_ui(self);
	return TRUE;
}

void
lf_front_end_detach_ui(LfFrontEnd *self)
{
	LfUiFrame *hud;

	g_return_if_fail(LF_IS_FRONT_END(self));

	if (self->ui == NULL)
		return;
	uninstall_chargen_windows(self);
	destroy_title(self);
	hud = lf_ui_manager_get_frame(self->ui, LF_UI_HUD_NAME);
	if (hud != NULL && self->hud_hidden)
		lf_ui_frame_show(hud);
	self->hud_hidden = FALSE;
	g_clear_object(&self->ui);
}

/* whether a shown text field has the keys (the save window's name);
 * the title menu's own hotkey focus does not count */
static gboolean
focus_takes_keys(LfFrontEnd *self)
{
	LfUiFrame *focus;

	focus = lf_ui_manager_get_focus(self->ui);
	return focus != NULL && lf_ui_frame_is_visible(focus) &&
	       lf_ui_frame_get_keyboard_enabled(focus) &&
	       focus != lf_ui_manager_get_frame(self->ui, LF_UI_TITLE_MENU_NAME);
}

gboolean
lf_front_end_handle_action(
	LfFrontEnd  *self,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (self->stage == LF_FRONT_END_STAGE_GAME || strcmp(action, "pause") != 0)
		return FALSE;
	if (self->ui != NULL) {
		if (focus_takes_keys(self))
			return FALSE;
		if (lf_ui_windows_any_open(self->ui))
			return lf_ui_windows_handle_action(self->ui, "pause");
	}
	if (self->stage == LF_FRONT_END_STAGE_CHARGEN && self->chargen != NULL) {
		g_autoptr(LfFrontEnd) held = NULL;

		/* the race step's back cancels: the chargen goes meanwhile */
		held = (LfFrontEnd *)g_object_ref(self);
		lf_chargen_back(self->chargen);
		return TRUE;
	}
	return FALSE;
}
