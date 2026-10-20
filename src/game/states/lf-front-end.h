/*
 * lf-front-end.h - intro, title menu, character creation, then the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); the stage machine is real, the windowed states
 * (intro playback, title and main menu, the options and load windows
 * reached from the title, the character creation host) are U4.7
 * (m4-frontend) and U4.8 (m4-video, the intro playback).  Daggerfall
 * Unity's StartGameBehaviour / DaggerfallStartWindow flow (MIT).  See
 * docs/design/m4-contract.org and docs/game/front-end.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FRONT_END_H
#define LF_FRONT_END_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "ui/windows/chargen/lf-character-document.h"

G_BEGIN_DECLS

/**
 * LF_UI_TITLE_MENU_NAME:
 *
 * Global name of the title menu's root frame (lf_front_end_attach_ui()):
 * the classic start window `PICK03I0.IMG` with its Load Game, Start New
 * Game and Exit buttons (Daggerfall Unity's DaggerfallStartWindow) plus
 * an Options button and a message line.
 */
#define LF_UI_TITLE_MENU_NAME "TitleMenu"

/**
 * LF_UI_MAIN_MENU_NAME:
 *
 * Global name of the full main menu's root frame (M8 U8.6,
 * `ui.main-menu: full`): "MainMenuPanel" (320 x 200) with "MainMenuTitle",
 * "MainMenuProfile" (the active profile), "MainMenuContinueInfo" (the
 * newest save), one button per #LfMainMenuItem named "MainMenu" + the
 * item's nick in camel case ("MainMenuContinue", "MainMenuNewGame",
 * "MainMenuLoad", "MainMenuOptions", "MainMenuMods",
 * "MainMenuAchievements", "MainMenuProfiles", "MainMenuTutorials",
 * "MainMenuGallery", "MainMenuFeatures", "MainMenuCredits",
 * "MainMenuQuit"), "MainMenuClassic" (the classic title for this run) and
 * "MainMenuMessage".
 */
#define LF_UI_MAIN_MENU_NAME "MainMenu"

/**
 * lf_front_end_get_intro_videos:
 *
 * The cinematics of the intro, in order (Daggerfall Unity's new game
 * wizard): `ANIM0000.VID`, `ANIM0011.VID`, `DAG2.VID`.  Missing files
 * are skipped.
 *
 * Returns: (transfer none) (array zero-terminated=1): the file names
 */
const gchar * const *
lf_front_end_get_intro_videos(void);

/**
 * lf_front_end_resolve_first_stage:
 * @config: the configuration
 *
 * Where a windowed launch begins: %LF_FRONT_END_STAGE_INTRO when
 * `video.intro` is on and `start.skip-intro` off;
 * %LF_FRONT_END_STAGE_TITLE when only `video.intro` is off; with
 * `start.skip-intro`: %LF_FRONT_END_STAGE_GAME for
 * `start.quick-character` or `start.skip-chargen` (the character is
 * made without windows), else %LF_FRONT_END_STAGE_CHARGEN.  Pure.
 *
 * Returns: the first stage
 */
LfFrontEndStage
lf_front_end_resolve_first_stage(LfConfig *config);

#define LF_TYPE_FRONT_END (lf_front_end_get_type())
G_DECLARE_FINAL_TYPE(LfFrontEnd, lf_front_end, LF, FRONT_END, GObject)

/**
 * lf_front_end_new:
 * @session: the session the front end starts (no game started yet)
 *
 * GPU-free: the stages and their transitions.  #LfGame presents it
 * (lf_game_set_front_end()); scripts and tests drive it directly.
 *
 * Returns: (transfer full): a new #LfFrontEnd at %LF_FRONT_END_STAGE_INTRO
 *   that has not begun
 */
LfFrontEnd *
lf_front_end_new(LfSession *session);

/**
 * lf_front_end_get_session:
 * @self: an #LfFrontEnd
 *
 * Returns: (transfer none): the session
 */
LfSession *
lf_front_end_get_session(LfFrontEnd *self);

/**
 * lf_front_end_get_stage:
 * @self: an #LfFrontEnd
 *
 * Returns: the current stage
 */
LfFrontEndStage
lf_front_end_get_stage(LfFrontEnd *self);

/**
 * lf_front_end_get_chargen:
 * @self: an #LfFrontEnd
 *
 * Returns: (transfer none) (nullable): the character creation of
 *   %LF_FRONT_END_STAGE_CHARGEN, %NULL in other stages
 */
LfChargen *
lf_front_end_get_chargen(LfFrontEnd *self);

/**
 * lf_front_end_begin:
 * @self: an #LfFrontEnd
 * @error: return location for a #GError
 *
 * Enters lf_front_end_resolve_first_stage(); a first stage of
 * %LF_FRONT_END_STAGE_CHARGEN or %LF_FRONT_END_STAGE_GAME runs
 * lf_front_end_new_game() at once.
 *
 * Returns: %TRUE when the front end runs; %FALSE when the new game failed
 */
gboolean
lf_front_end_begin(
	LfFrontEnd  *self,
	GError     **error
);

/**
 * lf_front_end_intro_finished:
 * @self: an #LfFrontEnd
 *
 * The intro ended or was skipped: %LF_FRONT_END_STAGE_INTRO ->
 * %LF_FRONT_END_STAGE_TITLE.  Does nothing in other stages.
 */
void
lf_front_end_intro_finished(LfFrontEnd *self);

/**
 * lf_front_end_new_game:
 * @self: an #LfFrontEnd
 * @error: return location for a #GError
 *
 * The title menu's "New Game": with `start.quick-character` the
 * quick-start character starts at once; with `start.skip-chargen` a
 * random character (lf_chargen_roll_random()) starts; otherwise
 * %LF_FRONT_END_STAGE_CHARGEN with a new #LfChargen whose
 * #LfChargen::finished starts the game and #LfChargen::cancelled goes
 * back to the title.  When the creation data cannot be read the error
 * is returned and the stage does not change.
 *
 * Returns: %TRUE when creation or the game started
 */
gboolean
lf_front_end_new_game(
	LfFrontEnd  *self,
	GError     **error
);

/**
 * lf_front_end_start_game:
 * @self: an #LfFrontEnd
 * @character: (nullable): the finished character, %NULL for the
 *   quick-start character
 * @error: return location for a #GError
 *
 * lf_new_game_start() with the `start.*` options and @character, then
 * %LF_FRONT_END_STAGE_GAME and #LfFrontEnd::game-started.  A failed
 * start keeps the stage.
 *
 * Returns: %TRUE when the game started
 */
gboolean
lf_front_end_start_game(
	LfFrontEnd           *self,
	LfCharacterDocument  *character,
	GError              **error
);

/**
 * lf_front_end_load_game:
 * @self: an #LfFrontEnd
 * @slot: a save slot
 * @error: return location for a #GError
 *
 * The title menu's "Load": lf_save_game_load(), then
 * %LF_FRONT_END_STAGE_GAME and #LfFrontEnd::game-started.  Any load of
 * the session's #LfSaveGame while the stage is not
 * %LF_FRONT_END_STAGE_GAME (the load window opened from the title, a
 * script) does the same; a load while the game runs is the running
 * game's own (no #LfFrontEnd::game-started).
 *
 * Returns: %TRUE when the slot was loaded
 */
gboolean
lf_front_end_load_game(
	LfFrontEnd   *self,
	const gchar  *slot,
	GError      **error
);

/**
 * lf_front_end_return_to_title:
 * @self: an #LfFrontEnd
 *
 * Character creation was cancelled, or the player died in the game this
 * front end started (the death screen calls it, as Daggerfall Unity's
 * PlayerDeath returns to the start window): drops the #LfChargen and
 * goes back to %LF_FRONT_END_STAGE_TITLE.  From the game stage #LfGame
 * then shows the title menu again; the session keeps its world until a
 * new game or a load replaces it.
 */
void
lf_front_end_return_to_title(LfFrontEnd *self);

/**
 * lf_front_end_quit:
 * @self: an #LfFrontEnd
 *
 * The title menu's "Exit": lf_session_request_quit() with status 0.
 */
void
lf_front_end_quit(LfFrontEnd *self);

/**
 * lf_front_end_attach_ui:
 * @self: an #LfFrontEnd
 * @ui: the UI manager of the window presenting the front end
 * @error: return location for a #GError
 *
 * Builds the hidden title menu %LF_UI_TITLE_MENU_NAME (strata high,
 * below the built-in windows; Daggerfall Unity's hotkeys L load, S new
 * game, E exit, plus O options, while it has the keyboard focus, which
 * it takes whenever it is shown with no window over it) in @ui and
 * registers the front end with @ui's built-in windows, so a death in
 * the game returns to the title (lf_front_end_return_to_title()).  The
 * stages drive @ui from then on: %LF_FRONT_END_STAGE_TITLE shows the title menu;
 * %LF_FRONT_END_STAGE_CHARGEN installs the creation windows
 * (lf_chargen_windows_install()) for the stage's #LfChargen;
 * %LF_FRONT_END_STAGE_GAME hides the menu, closes the options and load
 * windows and uninstalls the creation windows.  Every shown top-level
 * frame at strata background or low (the HUD roots: %LF_UI_HUD_NAME,
 * the action bars, the quest tracker, addon panels and the rest) is
 * hidden while the stage is not %LF_FRONT_END_STAGE_GAME, and only those
 * that were shown come back; the action bars stay hidden while they are
 * raised over a window.  lf_front_end_conceal_hud() repeats that hide
 * every frame, so a root built after attach (the example HUD loads once
 * the window has started) or shown again by an update stays off the
 * intro.  The menu's buttons call
 * lf_front_end_new_game(), open the load window
 * (%LF_UI_WINDOW_KIND_LOAD) and the options window
 * (%LF_UI_WINDOW_KIND_OPTIONS) of lf_ui_windows_install(), and
 * lf_front_end_quit().  GPU-free.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when a UI is attached
 *   already or the menu's frame name is taken, or the error of the
 *   creation windows when the stage is %LF_FRONT_END_STAGE_CHARGEN
 */
gboolean
lf_front_end_attach_ui(
	LfFrontEnd   *self,
	LfUiManager  *ui,
	GError      **error
);

/**
 * lf_front_end_conceal_hud:
 * @self: an #LfFrontEnd
 *
 * Hides the gameplay HUD roots while the stage is not
 * %LF_FRONT_END_STAGE_GAME.  The window calls this every frame before
 * the HUD's updates and again after layout, so a root created after
 * attach or shown again does not draw over the intro.  Roots hidden
 * here are the ones lf_front_end_attach_ui() brings back at
 * %LF_FRONT_END_STAGE_GAME.  A no-op in the game stage, or with no UI.
 */
void
lf_front_end_conceal_hud(LfFrontEnd *self);

/**
 * lf_front_end_detach_ui:
 * @self: an #LfFrontEnd
 *
 * Destroys the title menu and the creation windows and shows the HUD
 * again; does nothing without an attached UI.
 */
void
lf_front_end_detach_ui(LfFrontEnd *self);

/**
 * lf_front_end_get_ui:
 * @self: an #LfFrontEnd
 *
 * Returns: (transfer none) (nullable): the attached UI manager
 */
LfUiManager *
lf_front_end_get_ui(LfFrontEnd *self);

/**
 * lf_front_end_handle_action:
 * @self: an #LfFrontEnd
 * @action: an input action that went down ("pause", ...)
 *
 * The keys of the front end, before the window routes them to the UI:
 * `pause` (Escape) leaves a focused text field alone (the UI routing
 * delivers it), else closes the topmost built-in window (options, load),
 * else steps character creation back (lf_chargen_back(); at the race
 * step that cancels back to the title).  Nothing in
 * %LF_FRONT_END_STAGE_GAME.
 *
 * Returns: %TRUE when the front end consumed the action
 */
gboolean
lf_front_end_handle_action(
	LfFrontEnd  *self,
	const gchar *action
);

/**
 * lf_front_end_get_message:
 * @self: an #LfFrontEnd
 *
 * Returns: (transfer none) (nullable): the last failure the title menu
 *   shows (a new game or the creation windows that could not start), or
 *   %NULL
 */
const gchar *
lf_front_end_get_message(LfFrontEnd *self);

/* --- the full main menu (M8 U8.6) --- */

/**
 * lf_front_end_get_menu_style:
 * @self: an #LfFrontEnd
 *
 * Returns: the menu the title stage shows (`ui.main-menu`, or the one
 *   lf_front_end_set_menu_style() chose for this run)
 */
LfMainMenuStyle
lf_front_end_get_menu_style(LfFrontEnd *self);

/**
 * lf_front_end_set_menu_style:
 * @self: an #LfFrontEnd
 * @style: the menu to show from now on
 *
 * Sets `ui.main-menu` of the running configuration (not the file) and
 * shows that menu.
 */
void
lf_front_end_set_menu_style(
	LfFrontEnd      *self,
	LfMainMenuStyle  style
);

/**
 * lf_front_end_get_item_label:
 * @item: a menu entry
 *
 * Returns: (transfer none): its label ("Continue", "New Game", ...)
 */
const gchar *
lf_front_end_get_item_label(LfMainMenuItem item);

/**
 * lf_front_end_get_continue_slot:
 * @self: an #LfFrontEnd
 *
 * The save Continue loads: the newest slot of the session's save
 * directory (by the time it was written, any kind: a typed save, the
 * quicksave or the autosave).
 *
 * Returns: (transfer full) (nullable): the slot info, %NULL without saves
 */
LfSaveSlotInfo *
lf_front_end_get_continue_slot(LfFrontEnd *self);

/**
 * lf_front_end_continue:
 * @self: an #LfFrontEnd
 * @error: return location for a #GError
 *
 * Loads lf_front_end_get_continue_slot() (lf_front_end_load_game()).
 *
 * Returns: %TRUE when it loaded; %FALSE with %LF_ERROR_NOT_FOUND without
 *   saves, or the load's error
 */
gboolean
lf_front_end_continue(
	LfFrontEnd  *self,
	GError     **error
);

/**
 * lf_front_end_item_is_available:
 * @self: an #LfFrontEnd
 * @item: a menu entry
 *
 * Continue needs a save; the window entries need an attached UI with
 * their window (Achievements also the session's #LfAchievements); the
 * others are always there.
 *
 * Returns: %TRUE when @item can be activated now
 */
gboolean
lf_front_end_item_is_available(
	LfFrontEnd     *self,
	LfMainMenuItem  item
);

/**
 * lf_front_end_activate:
 * @self: an #LfFrontEnd
 * @item: a menu entry
 * @error: return location for a #GError
 *
 * What the entry's button does, outside %LF_FRONT_END_STAGE_GAME:
 * Continue lf_front_end_continue(), New Game lf_front_end_new_game(),
 * Quit lf_front_end_quit(); the others open their window over the menu
 * (Credits with librefall's own credits text).
 *
 * Returns: %TRUE when it acted; %FALSE with %LF_ERROR_NOT_ALLOWED in the
 *   game stage or while a window covers the menu, %LF_ERROR_UNSUPPORTED
 *   for an entry that is not available, or the entry's own error
 */
gboolean
lf_front_end_activate(
	LfFrontEnd      *self,
	LfMainMenuItem   item,
	GError         **error
);

/**
 * LfFrontEnd::stage-changed:
 * @front_end: the #LfFrontEnd
 * @stage: the new #LfFrontEndStage
 *
 * The windowed states follow it.
 */

/**
 * LfFrontEnd::game-started:
 * @front_end: the #LfFrontEnd
 *
 * A new game started or a save loaded; #LfGame uploads the world and
 * emits world-ready.
 */

G_END_DECLS

#endif /* LF_FRONT_END_H */
