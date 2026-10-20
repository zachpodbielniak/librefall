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
 *
 * M8 (U8.6): the full main menu (`ui.main-menu: full`, the default) is a
 * second root, MainMenu, shown on the title stage instead of the classic
 * title: our own layout of two columns of buttons on the 320x200 panel
 * both skins draw, with Continue (the newest save), the windows of the
 * front end (lf-ui-frontend-windows.h) and Quit.  The classic title stays
 * built and comes back with `ui.main-menu: classic` or the menu's
 * Classic button.  See docs/frontend/main-menu.org.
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

/* the title's buttons; the full menu's are MENU_ITEM + LfMainMenuItem */
enum {
	TITLE_LOAD,
	TITLE_NEW_GAME,
	TITLE_EXIT,
	TITLE_OPTIONS,
	TITLE_CONTROLLER,
	MENU_CLASSIC = 50,
	MENU_ITEM = 100
};

/* the full menu's layout: two columns of six */
#define MENU_BUTTON_W   (112.0f)
#define MENU_BUTTON_H   (14.0f)
#define MENU_LEFT_X     (40.0f)
#define MENU_RIGHT_X    (168.0f)
#define MENU_TOP_Y      (62.0f)
#define MENU_STEP_Y     (19.0f)
#define MENU_ITEMS      (LF_MAIN_MENU_ITEM_QUIT + 1)

/* the buttons' frame names, by LfMainMenuItem */
static const gchar *const menu_button_names[MENU_ITEMS] = {
	"MainMenuContinue", "MainMenuNewGame", "MainMenuLoad", "MainMenuOptions", "MainMenuMods",
	"MainMenuAchievements", "MainMenuProfiles", "MainMenuTutorials", "MainMenuGallery",
	"MainMenuFeatures", "MainMenuCredits", "MainMenuQuit"
};

/* the columns: the game on the left, the extras on the right */
static const LfMainMenuItem menu_left[] = {
	LF_MAIN_MENU_ITEM_CONTINUE, LF_MAIN_MENU_ITEM_NEW_GAME, LF_MAIN_MENU_ITEM_LOAD,
	LF_MAIN_MENU_ITEM_OPTIONS, LF_MAIN_MENU_ITEM_PROFILES, LF_MAIN_MENU_ITEM_QUIT
};
static const LfMainMenuItem menu_right[] = {
	LF_MAIN_MENU_ITEM_MODS, LF_MAIN_MENU_ITEM_ACHIEVEMENTS, LF_MAIN_MENU_ITEM_TUTORIALS,
	LF_MAIN_MENU_ITEM_GALLERY, LF_MAIN_MENU_ITEM_FEATURES, LF_MAIN_MENU_ITEM_CREDITS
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
	GPtrArray       *hud_hidden;       /* names of gameplay HUD roots we hid */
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
	title = lf_ui_manager_get_frame(self->ui, LF_UI_MAIN_MENU_NAME);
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
	LfFrontEnd *self;

	self = LF_FRONT_END(object);
	g_free(self->message);
	g_clear_pointer(&self->hud_hidden, g_ptr_array_unref);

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
	self->hud_hidden = g_ptr_array_new_with_free_func(g_free);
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
 * use_controller:
 * M21 (U21.1): the title's and the full menu's "Use controller" button:
 * the one-click setup for the pad that is connected (lf_controller_apply_for_pad(),
 * saved to the user's file); the message line says how it went.
 */
static void
use_controller(LfFrontEnd *self)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *note = NULL;
	LfController *controller;

	controller = self->ui != NULL ? lf_controller_get_for_ui(self->ui) : NULL;
	if (controller == NULL || !lf_controller_is_connected(controller)) {
		set_message(self, LF_TR("No controller found: plug one in."));
		return;
	}
	if (!lf_controller_apply_for_pad(controller, &error)) {
		note = g_strdup_printf(LF_TR("Controller: %s"), error->message);
		set_message(self, note);
		return;
	}
	note = g_strdup_printf(LF_TR("%s set up for librefall."),
	                       lf_controller_family_get_display_name(lf_controller_get_family(controller)));
	set_message(self, note);
}

/*
 * on_controller_update:
 * OnUpdate of the title and menu panels: their "Use controller" button
 * shows while a pad is connected, and reads "Controller set up" once a
 * profile is applied (a click applies it again).
 */
static void
on_controller_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfFrontEnd) self = NULL;
	g_autofree gchar *profile = NULL;
	LfController *controller;
	LfUiFrame *button;
	const gchar *name;
	gboolean connected;
	gint state;

	(void)slot;
	(void)args;
	self = (LfFrontEnd *)g_weak_ref_get(&((TitleClick *)user_data)->front_end);
	if (self == NULL || self->ui == NULL)
		return;
	name = lf_ui_frame_get_name(frame);
	button = lf_ui_manager_get_frame(self->ui, g_strcmp0(name, "TitleMenuPanel") == 0
	                                           ? "TitleMenuController" : "MainMenuController");
	if (button == NULL)
		return;
	controller = lf_controller_get_for_ui(self->ui);
	connected = controller != NULL && lf_controller_is_connected(controller);
	profile = connected ? lf_controller_get_profile(lf_session_get_config(self->session)) : NULL;

	/* shown, and the label, only when the state changed */
	state = connected ? (profile != NULL ? 2 : 1) : 0;
	if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "lf-pad-state")) == state + 1)
		return;
	g_object_set_data(G_OBJECT(button), "lf-pad-state", GINT_TO_POINTER(state + 1));
	if (!connected) {
		lf_ui_frame_hide(button);
		return;
	}
	lf_ui_button_set_text(LF_UI_BUTTON(button),
	                      profile != NULL ? LF_TR("Controller set up") : LF_TR("Use controller"));
	lf_ui_frame_show(button);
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
	case TITLE_CONTROLLER:
		use_controller(self);
		break;
	case MENU_CLASSIC:
		lf_front_end_set_menu_style(self, LF_MAIN_MENU_STYLE_CLASSIC);
		break;
	default:
		if (id >= MENU_ITEM && id < MENU_ITEM + MENU_ITEMS &&
		    !lf_front_end_activate(self, (LfMainMenuItem)(id - MENU_ITEM), &error)) {
			g_message("front end: %s: %s", lf_front_end_get_item_label((LfMainMenuItem)(id - MENU_ITEM)),
			          error->message);
			set_message(self, error->message);
		}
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

/*
 * menu_button_for_key:
 * The full menu's hotkeys: the first letter of most entries (C, N, L,
 * O, M, A, P, T, G, F, R for credits, Q quit); -1 for other keys.
 */
static gint
menu_button_for_key(const gchar *key)
{
	static const gchar keys[MENU_ITEMS] = { 'C', 'N', 'L', 'O', 'M', 'A', 'P', 'T', 'G', 'F', 'R', 'Q' };
	gint i;

	if (key == NULL || key[0] == '\0' || key[1] != '\0')
		return -1;
	for (i = 0; i < MENU_ITEMS; i++)
		if (keys[i] == g_ascii_toupper(key[0]))
			return MENU_ITEM + i;
	return -1;
}

/* LF_UI_SCRIPT_ON_KEY_DOWN of the full menu */
static void
on_menu_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfFrontEnd) self = NULL;
	gint id;

	(void)frame;
	(void)slot;
	id = menu_button_for_key(args != NULL ? lf_hook_event_get_string(args, "key") : NULL);
	if (id < 0)
		return;
	self = (LfFrontEnd *)g_weak_ref_get(&((TitleClick *)user_data)->front_end);
	if (self != NULL)
		title_activate(self, id);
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
	/* M21 (U21.1): the one-click pad setup, shown while a pad is connected */
	make_button(self, panel, "TitleMenuController", 6.0f, 184.0f, 90.0f, 12.0f,
	            TITLE_CONTROLLER, LF_N("Use controller"), &local);
	if (panel != NULL && local == NULL) {
		lf_ui_frame_hide(lf_ui_manager_get_frame(self->ui, "TitleMenuController"));
		lf_ui_frame_set_script(panel, LF_UI_SCRIPT_ON_UPDATE, on_controller_update,
		                       title_click_new(self, -1), title_click_free);
	}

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

/* a solid fill under the menu's art */
static LfUiFrame *
menu_fill(
	LfFrontEnd   *self,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	GError      **error
){
	LfUiFrame *frame;

	frame = make_frame(self->ui, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	lf_ui_frame_set_size(frame, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, 1.0f);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

/* a line of text at the top centre of the menu panel */
static LfUiFrame *
menu_text(
	LfFrontEnd   *self,
	LfUiFrame    *panel,
	const gchar  *name,
	gfloat        y,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	GError      **error
){
	LfUiFrame *child;

	child = make_frame(self->ui, "FontString", name, panel, error);
	if (child == NULL)
		return NULL;
	lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, y);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), r, g, b, 1.0f);
	lf_ui_frame_set_mouse_enabled(child, FALSE);
	return child;
}

/*
 * build_main_menu:
 * MainMenu (strata high, the whole canvas, black) > MainMenuPanel
 * (320x200, centred): a dark panel with a gold rim, the title, the
 * profile and the newest save, two columns of six buttons, the Classic
 * button and the message line.  Hidden until the title stage shows it.
 */
static gboolean
build_main_menu(
	LfFrontEnd  *self,
	GError     **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	root = make_frame(self->ui, "Frame", LF_UI_MAIN_MENU_NAME, NULL, &local);
	if (root != NULL) {
		lf_ui_frame_set_all_points(root, NULL);
		lf_ui_frame_set_strata(root, LF_UI_STRATA_HIGH);
		lf_ui_frame_set_mouse_enabled(root, TRUE);
		lf_ui_frame_set_keyboard_enabled(root, TRUE);
		lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_menu_key,
		                       title_click_new(self, -1), title_click_free);
		lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_title_update,
		                       title_click_new(self, -1), title_click_free);
		lf_ui_frame_hide(root);
	}
	child = make_frame(self->ui, "Texture", "MainMenuBackground", root, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.0f, 0.0f, 0.0f, 1.0f);
	}
	panel = make_frame(self->ui, "Frame", "MainMenuPanel", root, &local);
	if (panel != NULL) {
		lf_ui_frame_set_point(panel, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_frame_set_size(panel, 320.0f, 200.0f);
	}

	/* --- the panel: rim, back, a band behind the title --- */
	menu_fill(self, panel, "MainMenuRim", 0.0f, 0.0f, 320.0f, 200.0f, 0.55f, 0.42f, 0.18f, &local);
	menu_fill(self, panel, "MainMenuBack", 1.0f, 1.0f, 318.0f, 198.0f, 0.10f, 0.08f, 0.06f, &local);
	menu_fill(self, panel, "MainMenuBand", 1.0f, 8.0f, 318.0f, 24.0f, 0.18f, 0.13f, 0.08f, &local);
	child = menu_text(self, panel, "MainMenuTitle", 12.0f, 0.95f, 0.78f, 0.25f, &local);
	if (child != NULL)
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), "The Elder Scrolls II: Daggerfall - librefall");
	menu_text(self, panel, "MainMenuProfile", 37.0f, 0.70f, 0.66f, 0.56f, &local);
	menu_text(self, panel, "MainMenuContinueInfo", 47.0f, 0.85f, 0.85f, 0.80f, &local);

	/* --- the two columns --- */
	for (i = 0; i < G_N_ELEMENTS(menu_left); i++) {
		make_button(self, panel, menu_button_names[menu_left[i]], MENU_LEFT_X,
		            MENU_TOP_Y + MENU_STEP_Y * (gfloat)i, MENU_BUTTON_W, MENU_BUTTON_H,
		            MENU_ITEM + (gint)menu_left[i], lf_front_end_get_item_label(menu_left[i]), &local);
		make_button(self, panel, menu_button_names[menu_right[i]], MENU_RIGHT_X,
		            MENU_TOP_Y + MENU_STEP_Y * (gfloat)i, MENU_BUTTON_W, MENU_BUTTON_H,
		            MENU_ITEM + (gint)menu_right[i], lf_front_end_get_item_label(menu_right[i]), &local);
	}
	make_button(self, panel, "MainMenuClassic", 262.0f, 182.0f, 52.0f, 12.0f, MENU_CLASSIC, "Classic", &local);
	/* M21 (U21.1): the one-click pad setup under the columns, shown while a pad is connected */
	make_button(self, panel, "MainMenuController", MENU_LEFT_X + (MENU_RIGHT_X - MENU_LEFT_X) / 2.0f,
	            MENU_TOP_Y + MENU_STEP_Y * 6.0f, MENU_BUTTON_W, 13.0f, TITLE_CONTROLLER,
	            LF_N("Use controller"), &local);
	if (panel != NULL && local == NULL) {
		lf_ui_frame_hide(lf_ui_manager_get_frame(self->ui, "MainMenuController"));
		lf_ui_frame_set_script(panel, LF_UI_SCRIPT_ON_UPDATE, on_controller_update,
		                       title_click_new(self, -1), title_click_free);
	}

	child = make_frame(self->ui, "FontString", "MainMenuMessage", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f, -4.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}

	if (local != NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	return TRUE;
}

/* "Wren, level 3, Daggerfall" for the newest save, NULL without one */
static gchar *
continue_info(LfFrontEnd *self)
{
	g_autoptr(LfSaveSlotInfo) slot = NULL;

	slot = lf_front_end_get_continue_slot(self);
	if (slot == NULL)
		return g_strdup("No saved game yet");
	return g_strdup_printf("Continue: %s, level %d%s%s", slot->character_name != NULL ? slot->character_name : "?",
	                       slot->level, slot->location_name != NULL ? ", " : "",
	                       slot->location_name != NULL ? slot->location_name : "");
}

/* the full menu's texts and which entries can be used (dimmed if not) */
static void
sync_main_menu(LfFrontEnd *self)
{
	g_autofree gchar *profile = NULL;
	g_autofree gchar *info = NULL;
	LfUiFrame *frame;
	guint i;

	frame = lf_ui_manager_get_frame(self->ui, "MainMenuProfile");
	if (frame != NULL && LF_IS_UI_FONT_STRING(frame)) {
		profile = g_strdup_printf("Profile: %s", lf_profile_get_name(lf_profile_get_active()));
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), profile);
	}
	frame = lf_ui_manager_get_frame(self->ui, "MainMenuContinueInfo");
	if (frame != NULL && LF_IS_UI_FONT_STRING(frame)) {
		info = continue_info(self);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), info);
	}
	for (i = 0; i < MENU_ITEMS; i++) {
		frame = lf_ui_manager_get_frame(self->ui, menu_button_names[i]);
		if (frame == NULL || !LF_IS_UI_BUTTON(frame))
			continue;
		lf_ui_button_set_enabled(LF_UI_BUTTON(frame), lf_front_end_item_is_available(self, (LfMainMenuItem)i));
		lf_ui_frame_set_alpha(frame, lf_front_end_item_is_available(self, (LfMainMenuItem)i) ? 1.0f : 0.45f);
	}
	frame = lf_ui_manager_get_frame(self->ui, "MainMenuMessage");
	if (frame != NULL && LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), self->message);
}

/* a shown gameplay HUD root: strata background or low, or the action
 * bars while they sit at fullscreen-dialog over a window that edits them */
static gboolean
is_gameplay_hud(
	LfUiFrame *frame
){
	LfUiStrata strata;
	const gchar *name;

	strata = lf_ui_frame_get_strata(frame);
	if (strata <= LF_UI_STRATA_LOW)
		return TRUE;
	name = lf_ui_frame_get_name(frame);
	return strata == LF_UI_STRATA_FULLSCREEN_DIALOG &&
	       g_strcmp0(name, LF_UI_ACTION_BARS_HUD_NAME) == 0;
}

static gboolean
hud_was_hidden(
	LfFrontEnd  *self,
	const gchar *name
){
	guint i;

	for (i = 0; i < self->hud_hidden->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(self->hud_hidden, i), name) == 0)
			return TRUE;
	}
	return FALSE;
}

/*
 * hide_gameplay_hud:
 * HudFrame is one root.  The action bars, the quest tracker, the pieces
 * and the addon panels are others, and they used to draw over the intro
 * and the title.  Only roots that are shown are remembered, so a fishing
 * HUD or a loot banner that was already hidden is not forced on later.
 */
static void
hide_gameplay_hud(LfFrontEnd *self)
{
	LfUiFrame *root;
	guint n;
	guint i;

	root = lf_ui_manager_get_root(self->ui);
	if (root == NULL)
		return;
	n = lf_ui_frame_get_child_count(root);
	for (i = 0; i < n; i++) {
		LfUiFrame *child;
		const gchar *name;

		child = lf_ui_frame_get_child(root, i);
		if (child == NULL || !is_gameplay_hud(child))
			continue;
		name = lf_ui_frame_get_name(child);
		if (name == NULL || *name == '\0')
			continue;
		/* already recorded: a later show (an update, a panel built after
		 * attach) is taken down again, and still restored at the game */
		if (hud_was_hidden(self, name)) {
			if (lf_ui_frame_is_shown(child))
				lf_ui_frame_hide(child);
			continue;
		}
		if (!lf_ui_frame_is_shown(child))
			continue;
		lf_ui_frame_hide(child);
		g_ptr_array_add(self->hud_hidden, g_strdup(name));
	}
}

/* shows the roots hide_gameplay_hud() took down, and forgets them */
static void
restore_gameplay_hud(LfFrontEnd *self)
{
	guint i;

	for (i = 0; i < self->hud_hidden->len; i++) {
		LfUiFrame *frame;

		frame = lf_ui_manager_get_frame(self->ui, (const gchar *)g_ptr_array_index(self->hud_hidden, i));
		if (frame != NULL)
			lf_ui_frame_show(frame);
	}
	g_ptr_array_set_size(self->hud_hidden, 0);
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
	gboolean game;

	if (self->ui == NULL)
		return;
	game = self->stage == LF_FRONT_END_STAGE_GAME;

	{
		static const gchar *const roots[] = { LF_UI_TITLE_MENU_NAME, LF_UI_MAIN_MENU_NAME };
		LfMainMenuStyle style;
		guint r;

		/* the title stage shows the menu of ui.main-menu, the other hides */
		style = lf_front_end_get_menu_style(self);
		for (r = 0; r < G_N_ELEMENTS(roots); r++) {
			gboolean wanted;

			title = lf_ui_manager_get_frame(self->ui, roots[r]);
			if (title == NULL)
				continue;
			wanted = self->stage == LF_FRONT_END_STAGE_TITLE &&
			         (r == 0) == (style == LF_MAIN_MENU_STYLE_CLASSIC);
			if (wanted) {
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
		if (self->stage == LF_FRONT_END_STAGE_TITLE && style == LF_MAIN_MENU_STYLE_FULL)
			sync_main_menu(self);
	}
	message = lf_ui_manager_get_frame(self->ui, "TitleMenuMessage");
	if (message != NULL && LF_IS_UI_FONT_STRING(message))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(message), self->message);

	if (self->stage != LF_FRONT_END_STAGE_CHARGEN)
		uninstall_chargen_windows(self);

	/* the windows opened from the title close with it */
	if (game || self->stage == LF_FRONT_END_STAGE_CHARGEN) {
		static const LfUiWindowKind menu_windows[] = {
			LF_UI_WINDOW_KIND_OPTIONS, LF_UI_WINDOW_KIND_LOAD, LF_UI_WINDOW_KIND_MODS,
			LF_UI_WINDOW_KIND_ACHIEVEMENTS, LF_UI_WINDOW_KIND_PROFILES, LF_UI_WINDOW_KIND_TUTORIALS,
			LF_UI_WINDOW_KIND_GALLERY, LF_UI_WINDOW_KIND_FEATURES, LF_UI_WINDOW_KIND_CREDITS
		};
		guint k;

		for (k = 0; k < G_N_ELEMENTS(menu_windows); k++)
			if (lf_ui_windows_is_open(self->ui, menu_windows[k]))
				lf_ui_windows_close(self->ui, menu_windows[k]);
	}

	/* the menus stay (strata high); the gameplay HUD does not */
	if (game)
		restore_gameplay_hud(self);
	else
		hide_gameplay_hud(self);
}

/* every frame of the intro, the title and character creation */
void
lf_front_end_conceal_hud(LfFrontEnd *self)
{
	g_return_if_fail(LF_IS_FRONT_END(self));

	if (self->ui == NULL || self->stage == LF_FRONT_END_STAGE_GAME)
		return;
	hide_gameplay_hud(self);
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
	if (lf_ui_manager_get_frame(ui, LF_UI_MAIN_MENU_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a frame named %s exists already",
		            LF_UI_MAIN_MENU_NAME);
		return FALSE;
	}
	self->ui = (LfUiManager *)g_object_ref(ui);
	if (!build_title(self, error)) {
		g_clear_object(&self->ui);
		return FALSE;
	}
	/* M8 (U8.6): the full menu beside the classic title */
	if (!build_main_menu(self, error)) {
		destroy_title(self);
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
	g_return_if_fail(LF_IS_FRONT_END(self));

	if (self->ui == NULL)
		return;
	uninstall_chargen_windows(self);
	destroy_title(self);
	restore_gameplay_hud(self);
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
	       focus != lf_ui_manager_get_frame(self->ui, LF_UI_TITLE_MENU_NAME) &&
	       focus != lf_ui_manager_get_frame(self->ui, LF_UI_MAIN_MENU_NAME);
}

gboolean
lf_front_end_handle_action(
	LfFrontEnd  *self,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (self->stage == LF_FRONT_END_STAGE_GAME)
		return FALSE;
	/* M8 (U8.6): the developer console drops down over the menus too */
	if (strcmp(action, "console") == 0)
		return self->ui != NULL && lf_ui_frontend_windows_handle_action(self->ui, action);
	if (strcmp(action, "pause") != 0)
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

/* ------------------------------------------------------------------ */
/* the full main menu (M8 U8.6)                                         */
/* ------------------------------------------------------------------ */

LfMainMenuStyle
lf_front_end_get_menu_style(LfFrontEnd *self)
{
	gint style;

	g_return_val_if_fail(LF_IS_FRONT_END(self), LF_MAIN_MENU_STYLE_CLASSIC);

	g_object_get(lf_session_get_config(self->session), "ui-main-menu", &style, NULL);
	return (LfMainMenuStyle)style;
}

void
lf_front_end_set_menu_style(
	LfFrontEnd      *self,
	LfMainMenuStyle  style
){
	g_return_if_fail(LF_IS_FRONT_END(self));

	g_object_set(lf_session_get_config(self->session), "ui-main-menu", style, NULL);
	sync_ui(self);
}

const gchar *
lf_front_end_get_item_label(LfMainMenuItem item)
{
	switch (item) {
	case LF_MAIN_MENU_ITEM_CONTINUE:     return "Continue";
	case LF_MAIN_MENU_ITEM_NEW_GAME:     return "New Game";
	case LF_MAIN_MENU_ITEM_LOAD:         return "Load";
	case LF_MAIN_MENU_ITEM_OPTIONS:      return "Options";
	case LF_MAIN_MENU_ITEM_MODS:         return "Mods";
	case LF_MAIN_MENU_ITEM_ACHIEVEMENTS: return "Achievements";
	case LF_MAIN_MENU_ITEM_PROFILES:     return "Profiles";
	case LF_MAIN_MENU_ITEM_TUTORIALS:    return "Tutorials";
	case LF_MAIN_MENU_ITEM_GALLERY:      return "Gallery";
	case LF_MAIN_MENU_ITEM_FEATURES:     return "Features";
	case LF_MAIN_MENU_ITEM_CREDITS:      return "Credits";
	case LF_MAIN_MENU_ITEM_QUIT:
	default:                             return "Quit";
	}
}

/*
 * lf_front_end_get_continue_slot:
 * lf_save_game_list_slots() is newest first (by the time written).
 */
LfSaveSlotInfo *
lf_front_end_get_continue_slot(LfFrontEnd *self)
{
	g_autoptr(GPtrArray) slots = NULL;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_FRONT_END(self), NULL);

	save = lf_session_get_save_game(self->session);
	if (save == NULL)
		return NULL;
	slots = lf_save_game_list_slots(save, NULL);
	if (slots == NULL || slots->len == 0)
		return NULL;
	return lf_save_slot_info_copy((const LfSaveSlotInfo *)g_ptr_array_index(slots, 0));
}

gboolean
lf_front_end_continue(
	LfFrontEnd  *self,
	GError     **error
){
	g_autoptr(LfSaveSlotInfo) slot = NULL;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	slot = lf_front_end_get_continue_slot(self);
	if (slot == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no saved game to continue");
		return FALSE;
	}
	return lf_front_end_load_game(self, slot->slot, error);
}

/* the window an entry opens, or -1 */
static gint
item_window(LfMainMenuItem item)
{
	switch (item) {
	case LF_MAIN_MENU_ITEM_LOAD:         return LF_UI_WINDOW_KIND_LOAD;
	case LF_MAIN_MENU_ITEM_OPTIONS:      return LF_UI_WINDOW_KIND_OPTIONS;
	case LF_MAIN_MENU_ITEM_MODS:         return LF_UI_WINDOW_KIND_MODS;
	case LF_MAIN_MENU_ITEM_ACHIEVEMENTS: return LF_UI_WINDOW_KIND_ACHIEVEMENTS;
	case LF_MAIN_MENU_ITEM_PROFILES:     return LF_UI_WINDOW_KIND_PROFILES;
	case LF_MAIN_MENU_ITEM_TUTORIALS:    return LF_UI_WINDOW_KIND_TUTORIALS;
	case LF_MAIN_MENU_ITEM_GALLERY:      return LF_UI_WINDOW_KIND_GALLERY;
	case LF_MAIN_MENU_ITEM_FEATURES:     return LF_UI_WINDOW_KIND_FEATURES;
	case LF_MAIN_MENU_ITEM_CREDITS:      return LF_UI_WINDOW_KIND_CREDITS;
	case LF_MAIN_MENU_ITEM_CONTINUE:
	case LF_MAIN_MENU_ITEM_NEW_GAME:
	case LF_MAIN_MENU_ITEM_QUIT:
	default:                             return -1;
	}
}

gboolean
lf_front_end_item_is_available(
	LfFrontEnd     *self,
	LfMainMenuItem  item
){
	g_autoptr(LfSaveSlotInfo) slot = NULL;
	gint kind;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);

	if (item == LF_MAIN_MENU_ITEM_CONTINUE) {
		slot = lf_front_end_get_continue_slot(self);
		return slot != NULL;
	}
	if (item == LF_MAIN_MENU_ITEM_ACHIEVEMENTS && lf_achievements_get_for_session(self->session) == NULL)
		return FALSE;
	kind = item_window(item);
	if (kind < 0)
		return (gint)item >= 0 && (gint)item < MENU_ITEMS;
	return self->ui != NULL && lf_ui_win_root_name((LfUiWindowKind)kind) != NULL &&
	       lf_ui_manager_get_frame(self->ui, lf_ui_win_root_name((LfUiWindowKind)kind)) != NULL;
}

gboolean
lf_front_end_activate(
	LfFrontEnd      *self,
	LfMainMenuItem   item,
	GError         **error
){
	gint kind;

	g_return_val_if_fail(LF_IS_FRONT_END(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->stage == LF_FRONT_END_STAGE_GAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the game runs already");
		return FALSE;
	}
	if (self->ui != NULL && lf_ui_windows_any_open(self->ui)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a window covers the menu");
		return FALSE;
	}
	if (!lf_front_end_item_is_available(self, item)) {
		g_set_error(error, LF_ERROR, item == LF_MAIN_MENU_ITEM_CONTINUE ? LF_ERROR_NOT_FOUND : LF_ERROR_UNSUPPORTED,
		            item == LF_MAIN_MENU_ITEM_CONTINUE ? "there is no saved game to continue" :
		            "%s is not available here", lf_front_end_get_item_label(item));
		return FALSE;
	}
	switch (item) {
	case LF_MAIN_MENU_ITEM_CONTINUE:
		return lf_front_end_continue(self, error);
	case LF_MAIN_MENU_ITEM_NEW_GAME:
		return lf_front_end_new_game(self, error);
	case LF_MAIN_MENU_ITEM_QUIT:
		lf_front_end_quit(self);
		return TRUE;
	case LF_MAIN_MENU_ITEM_CREDITS:
		lf_ui_frontend_windows_fill_credits(self->ui);
		break;
	case LF_MAIN_MENU_ITEM_LOAD:
	case LF_MAIN_MENU_ITEM_OPTIONS:
	case LF_MAIN_MENU_ITEM_MODS:
	case LF_MAIN_MENU_ITEM_ACHIEVEMENTS:
	case LF_MAIN_MENU_ITEM_PROFILES:
	case LF_MAIN_MENU_ITEM_TUTORIALS:
	case LF_MAIN_MENU_ITEM_GALLERY:
	case LF_MAIN_MENU_ITEM_FEATURES:
	default:
		break;
	}
	kind = item_window(item);
	if (!lf_ui_windows_open(self->ui, (LfUiWindowKind)kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the %s window did not open",
		            lf_front_end_get_item_label(item));
		return FALSE;
	}
	return TRUE;
}
