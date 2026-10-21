/*
 * lf-game-private.h - LfGame internals shared with its game states
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed, not scanned.  LfGame owns a private subclass of
 * libregnum's LrgGame3DTemplate (LfGameWindow) and three game states:
 * loading (first upload), world (play) and transition (a space change
 * of a presented session, lf-transition-state.c).
 */

#ifndef LF_GAME_PRIVATE_H
#define LF_GAME_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>
#include "game/lf-controls-private.h"

G_BEGIN_DECLS

#define LF_TYPE_GAME_WINDOW (lf_game_window_get_type())
G_DECLARE_FINAL_TYPE(LfGameWindow, lf_game_window, LF, GAME_WINDOW, LrgGame3DTemplate)

#define LF_TYPE_LOADING_STATE (lf_loading_state_get_type())
G_DECLARE_FINAL_TYPE(LfLoadingState, lf_loading_state, LF, LOADING_STATE, LrgGameState)

#define LF_TYPE_WORLD_STATE (lf_world_state_get_type())
G_DECLARE_FINAL_TYPE(LfWorldState, lf_world_state, LF, WORLD_STATE, LrgGameState)

#define LF_TYPE_TRANSITION_STATE (lf_transition_state_get_type())
G_DECLARE_FINAL_TYPE(LfTransitionState, lf_transition_state, LF, TRANSITION_STATE, LrgGameState)

/* M22 (U22.3): lf-game-boxes.c's state */
typedef struct _LfGameBoxes LfGameBoxes;

struct _LfGame {
	GObject       parent_instance;

	LfConfig     *config;
	LfHookBus    *hooks;
	LfScene      *scene;         /* the features' and scripts' scene */
	LfOverworld  *overworld;     /* viewer only: NULL for sessions */
	LfInput      *input;
	LfCameraRig  *rig;
	GPtrArray    *features;      /* LfFeature, active while running */
	gchar        *title;
	LfGameWindow *window;
	gchar        *upload_error;
	gboolean      loading;       /* the loading or transition state is current */
	gboolean      world_ready;   /* the world state is current */
	gboolean      captured;      /* the mouse is locked for looking */
	guint         mouse_settle;  /* frames whose mouse delta is dropped */

	/* a presented session (lf_game_new_for_session()) */
	LfSession    *session;
	LfUiManager  *ui;
	LfScene      *shown;         /* the inside scene uploaded, or NULL */
	gulong        space_changed_id;
	gulong        origin_shifted_id;
	guint         sync_hook_id;  /* post-update: rig follows the motor */
	gboolean      transition_pending;
	gboolean      ready_emitted;
	gboolean      sneaking;      /* controls.toggle-sneak state */
	gfloat        sneak_hold;    /* G7: seconds the sneak key has been held (zoom modifier conflict) */
	gboolean      sneak_zoomed;  /* G7: the wheel zoomed while it was held: this hold is no sneak */
	gfloat        synced_look[2]; /* yaw, pitch sync_rig() last gave the rig */

	/* M3 presentation (wired by the M3 contract, U3.0) */
	LfWeaponView   *weapon_view;   /* first-person weapon, nullable */
	LfSoundLibrary *sounds;        /* DAGGER.SND, nullable */
	LfSfx          *sfx;           /* sound effects, nullable */
	LfPlayer       *recoil_player; /* weak: whose "damaged" shakes the rig */
	gulong          recoil_id;
	gboolean        paused;        /* a built-in window holds the game */

	/* M4 presentation (wired by the M4 contract, U4.0) */
	LfFrontEnd     *front_end;     /* nullable: intro, title, chargen */
	gulong          game_started_id;
	gulong          stage_changed_id;  /* back to the title after a death */
	LfMusicPlayer  *music_player;  /* nullable: no SoundFont, no device */

	/* lanes applied by the M6 contract: weather on screen (M8), UI
	 * addons and the UI event bridge (M10) */
	LfWeatherView   *weather_view;  /* nullable before the window */
	LfUiAddonHost   *addons;        /* nullable: --no-mods, no window */
	LfUiEventBridge *ui_events;     /* nullable */
	LfModHost       *mods;          /* weak: whose search paths addons use */

	/* M7 contract presentation: the movement lane's water and head bob,
	 * the session's cinematics (lf-game-m7.c) */
	LfWaterRenderer *water;         /* nullable before the window */
	LfHeadBobber    *bobber;        /* owned */
	LfVideoSequence *cinematic;     /* the playing request, or NULL */
	guint            cinematic_id;  /* its LfCinematics id */
	gboolean         cinematic_skippable;

	/* M7 acceptance: auto-run, slide, key look, the sticks, mouse
	 * smoothing and the pad's UI pointer (lf-controls.c) */
	LfControls       controls;
	LfControlsFrame  frame_controls;   /* this frame's, from pre_update */
	gboolean         pad_pointer;      /* the pad has the UI pointer */
	gfloat           pad_pointer_at[2];
	/* M21 (U21.3): a pointer a script holds (lf.ui.hover), in screen pixels */
	gboolean         script_pointer;
	gfloat           script_pointer_at[2];
	guint            pad_clicks_down;  /* ui-click .. ui-middle-click bits */
	/* M21 (U21.1): the controller watch, the real gamepad source it reads,
	 * the rumble hook, and the offer waiting for the UI (lf-game-pad.c) */
	LrgInput        *pad_source;
	LfController    *controller;
	guint            pad_damage_hook;
	gboolean         pad_offer_pending;
	gboolean         pad_offer_latched; /* the question is already queued */
	gfloat           frame_delta;      /* this presented frame's seconds */

	/* M7 acceptance: video.retro-mode's low-resolution 3D target */
	GrlRenderTexture *retro_target;    /* nullable */
	gboolean          retro_active;    /* the 3D pass drew into it */
	gboolean          retro_point;     /* point sampled (retro) or smooth (U8.6 render scale) */
	LrgColorGrade    *colour_grade;    /* U8.8: the 3D view's grade, nullable */

	/* M8 (U8.4): the interaction mode wheel's pointer while it is open
	 * (the mouse look moves it instead of the view), canvas units from
	 * the wheel's centre */
	gfloat           wheel_pointer[2];
	gboolean         wheel_by_key;     /* the key opened it: letting go closes */

	/* lf_game_request_screenshot(): the next drawn frame goes to a PNG */
	gchar          *screenshot_path;   /* pending capture, or NULL */
	gchar          *screenshot_error;  /* why the last capture failed, or NULL */

	/* M14 (U14.5): blood decals and the first-person widgets
	 * (lf-game-uifx.c), created with the first presented frame */
	LfDecals       *decals;            /* nullable */
	LfFpWidgets    *fp_widgets;        /* nullable */

	/* M14 (U14.7), lf-game-vr.c: the headset (video.vr / --vr) */
	LfVr             *vr;              /* owned, nullable */
	GError           *vr_error;        /* why it did not start, or NULL */
	LfVrFrame         vr_frame;        /* this frame's headset input */
	GrlRenderTexture *vr_ui_target;    /* the panel's texture, nullable */
	guint             pk_feel_hook;    /* the parkour feel's post-update hook (gaps) */
	gint              pk_last_state;   /* the parkour state it saw last */
	gdouble           pk_climb_clock;  /* seconds to the next climbing sound */
	gboolean          cursor_hidden;   /* the system pointer is hidden under the large one (gaps) */
	GrlRenderTexture *vr_keyboard_target; /* the virtual keyboard's texture, nullable (gaps) */
	GrlRenderTexture *vr_hands_target; /* the weapon and the casting hand, nullable (gaps) */
	gboolean          vr_eye_pass;     /* drawing an eye, not the desktop */
	/* gaps (G10, U14.8): video.aspect-correct-ui, the HUD and windows in
	 * the 4:3 rectangle with pixels 1.2 tall (lf_game_ui_stretch()) */
	GrlRenderTexture *ui_stretch_target; /* nullable */
	gboolean          ui_stretched;    /* this frame's UI went through it */
	gfloat            ui_stretch_rect[4]; /* x, y, width, height on the window */

	/* M22 (U22.3), lf-game-boxes.c: a box of a --multibox launch */
	LfGameBoxes      *boxes;           /* owned, nullable */
};

struct _LfGameWindow {
	LrgGame3DTemplate  parent_instance;
	LfGame            *game;   /* borrowed: the owner outlives the window */
};

struct _LfLoadingState {
	LrgGameState  parent_instance;
	LfGame       *game;
	guint         frames;
};

struct _LfWorldState {
	LrgGameState  parent_instance;
	LfGame       *game;
};

struct _LfTransitionState {
	LrgGameState  parent_instance;
	LfGame       *game;
	guint         frames;
};

/*
 * lf_game_state_noop:
 * libregnum's LrgGameState requires enter, exit, update and draw; states
 * use this for the ones they do not need.
 */
G_GNUC_INTERNAL void
lf_game_state_noop(LrgGameState *state);

/*
 * lf_game_show_world:
 * Replaces the current state by a new world state.
 */
G_GNUC_INTERNAL void
lf_game_show_world(LfGame *game);

/*
 * lf_game_show_loading:
 * Replaces the current state by a new loading state (M4: after the
 * front end started the game); it uploads the world's space and shows
 * the world state, which emits world-ready.
 */
G_GNUC_INTERNAL void
lf_game_show_loading(LfGame *game);

/*
 * lf_game_front_end_active:
 * TRUE while a front end is set and its stage is not GAME: the window
 * presents the front-end states and the session does not step.
 */
G_GNUC_INTERNAL gboolean
lf_game_front_end_active(LfGame *game);

/*
 * lf_game_setup_m7:
 * Window start-up (post_startup): the water renderer, the cinematics
 * presenter.  (lf-game-m7.c)
 */
G_GNUC_INTERNAL void
lf_game_setup_m7(LfGame *game);

/*
 * lf_game_present_m7:
 * Per presented frame, before the session steps: plays the session's
 * current cinematic (starting it, skipping it on a key when allowed,
 * finishing it) and advances an open Daedra window's animation.
 * Returns TRUE while a cinematic holds the simulation.
 */
G_GNUC_INTERNAL gboolean
lf_game_present_m7(
	LfGame  *game,
	gdouble  delta
);

/*
 * lf_game_draw_world_m7:
 * Inside the world state's 3D pass, after the lit world: the space's
 * water surfaces and the rain and snow around the eye.
 */
G_GNUC_INTERNAL void
lf_game_draw_world_m7(
	LfGame       *game,
	const gfloat *eye
);

/*
 * lf_game_draw_world_m8:
 * Inside the world state's 3D pass, last: the quest waypoint's beacon
 * (U8.2), and the view the guidance HUD places its label for.
 * (lf-game-m8.c)
 */
G_GNUC_INTERNAL void
lf_game_draw_world_m8(
	LfGame       *game,
	const gfloat *eye
);

/*
 * lf_game_draw_world_m11:
 * Inside the world state's 3D pass, after M8's: the loot beams over
 * piles and bodies with uncommon or better gear (U11.1).  (lf-game-m11.c)
 */
G_GNUC_INTERNAL void
lf_game_draw_world_m11(
	LfGame       *game,
	const gfloat *eye
);

/*
 * lf_game_present_uifx:
 * M14 (U14.5), per presented frame after present_m3: the decals age, the
 * first-person widgets follow the player's hands, the player's light
 * flickers with a held flame.  (lf-game-uifx.c)
 */
G_GNUC_INTERNAL void
lf_game_present_uifx(
	LfGame  *game,
	gdouble  delta
);

/*
 * lf_game_draw_world_uifx:
 * M14 (U14.5), inside the 3D pass after M11's: the blood decals.
 */
G_GNUC_INTERNAL void
lf_game_draw_world_uifx(
	LfGame       *game,
	const gfloat *eye
);

/*
 * lf_game_draw_ui_uifx:
 * M14 (U14.5), in the UI pass right after the first-person weapon: the
 * shield or the handheld light and the condition bars (@shown: the
 * weapon view's visibility, FALSE while the hands climb).
 */
G_GNUC_INTERNAL void
lf_game_draw_ui_uifx(
	LfGame   *game,
	gint      width,
	gint      height,
	gfloat    bottom_offset,
	gboolean  shown
);

/* the loot-codex key (U11.1), the quick-heal and fletch-arrows keys
 * (U11.5; lf-game-m11.c) */
G_GNUC_INTERNAL void
lf_game_input_m11(
	LfGame   *game,
	gboolean  ui_consumed
);

/* the delve-board key (U12.5; lf-game-m12.c) */
G_GNUC_INTERNAL void
lf_game_input_m12(
	LfGame   *game,
	gboolean  ui_consumed
);

/* G9: the placed delve board and delve stone (lf-game-m12.c) */
G_GNUC_INTERNAL void
lf_game_draw_world_m12(
	LfGame       *game,
	const gfloat *eye
);

/* U11.5: TRUE when combat.readied-hands holds the hands up this frame
 * (a ready spell, first person, no window, no cast playing) */
G_GNUC_INTERNAL gboolean
lf_game_hands_readied_m11(LfGame *game);

/*
 * lf_game_draw_world_m13:
 * Inside the world state's 3D pass, after M11's: the gather nodes of
 * the space that are ready, as billboards (U13.1).  (lf-game-m13.c)
 */
G_GNUC_INTERNAL void
lf_game_draw_world_m13(
	LfGame       *game,
	const gfloat *eye
);

/* the fish, professions and materials-bag keys (U13.1; lf-game-m13.c) */
G_GNUC_INTERNAL void
lf_game_input_m13(
	LfGame   *game,
	gboolean  ui_consumed
);

/* the world quest board's key (U13.2; lf-game-worldquests.c) */
G_GNUC_INTERNAL void
lf_game_input_world_quests(
	LfGame   *game,
	gboolean  ui_consumed
);

/*
 * lf_game_capture_keys_m8:
 * U8.3: while the key binding window waits for a key, every raw key
 * press, gamepad button and side mouse button goes to it first; TRUE
 * when it took one (nothing else acts on this frame's keys then).
 */
G_GNUC_INTERNAL gboolean
lf_game_capture_keys_m8(LfGame *game);

/*
 * lf_game_input_m8:
 * U8.3, every frame after the windows had their keys: the bars' input
 * and glyph device, the macros' modifiers, the carried content's
 * pointer, Shift and the wheel over a bar, and (no window open, not
 * consumed) the action bar keys.
 */
G_GNUC_INTERNAL void
lf_game_input_m8(
	LfGame   *game,
	gboolean  ui_consumed
);

/*
 * lf_game_mouse_look_m8:
 * U8.4: while the interaction mode wheel is open the mouse moves its
 * pointer instead of the view; TRUE when it took the movement.
 */
G_GNUC_INTERNAL gboolean
lf_game_mouse_look_m8(
	LfGame *game,
	gfloat  delta_x,
	gfloat  delta_y
);

/*
 * lf_game_assist_pointer_m8:
 * U8.3 cursor assist: the gamepad's pointer (screen pixels) snaps onto
 * a near action bar button.  TRUE when it moved.
 */
G_GNUC_INTERNAL gboolean
lf_game_assist_pointer_m8(
	LfGame *game,
	gfloat *x,
	gfloat *y
);

/*
 * lf_game_draw_ui_m7:
 * The 2D pass before the weapon and the HUD: a playing cinematic covers
 * the screen (returns TRUE: nothing else draws), else the underwater
 * tint and an open Daedra window's animation.
 */
G_GNUC_INTERNAL gboolean
lf_game_draw_ui_m7(
	LfGame *game,
	gint    width,
	gint    height
);

/*
 * lf_game_head_bob_m7:
 * sync_rig()'s head bob: advances the bobber and gives the rig its
 * sideways offset and nod; returns the vertical offset for the eye.
 */
G_GNUC_INTERNAL gfloat
lf_game_head_bob_m7(
	LfGame  *game,
	gdouble  delta
);

/*
 * lf_game_shutdown_m7:
 * Window shutdown, while the context exists: GPU data, the presenter.
 */
G_GNUC_INTERNAL void
lf_game_shutdown_m7(LfGame *game);

/*
 * lf_game_route_ui_input:
 * Pointer, Escape and typed text to the UI frames while the pointer is
 * free; TRUE when a frame consumed them.  The front-end states use it
 * for the title menu and the creation windows.
 */
G_GNUC_INTERNAL gboolean
lf_game_route_ui_input(LfGame *game);

/*
 * lf_game_upload_space:
 * Session games: releases the GPU data of the space left (the inside
 * scene shown so far) and uploads the world's current space (the
 * overworld's loaded pixels, or lf_world_get_scene()); sets the far
 * plane for it.  Must run with the window's graphics context.
 */
G_GNUC_INTERNAL gboolean
lf_game_upload_space(
	LfGame  *game,
	GError **error
);

/*
 * lf_game_fail:
 * Records an upload error for lf_game_run() and stops the loop.
 */
G_GNUC_INTERNAL void
lf_game_fail(
	LfGame      *game,
	const gchar *message
);

/*
 * lf_transition_state_new:
 * The state shown while a session's world changes space: one dark frame
 * with the loading text, then lf_game_upload_space() and back to the
 * world state.
 */
G_GNUC_INTERNAL LrgGameState *
lf_transition_state_new(LfGame *game);

/* --- M8 (U8.6): the front end's presentation (lf-game-frontend.c) --- */

/*
 * lf_game_frontend_setup:
 * After the windows are installed: the mods page gets the game's mod
 * host; every save of the session asks for a thumbnail.
 */
G_GNUC_INTERNAL void
lf_game_frontend_setup(LfGame *game);

/*
 * lf_game_frontend_actions:
 * Every presented frame: the screenshot action writes the frame to the
 * profile's screenshots directory.
 */
G_GNUC_INTERNAL void
lf_game_frontend_actions(LfGame *game);

/*
 * lf_game_frontend_update_menus:
 * Every frame of the front end (the session does not step there): the
 * session's script tasks run, so console lines typed over the menus do.
 */
G_GNUC_INTERNAL void
lf_game_frontend_update_menus(
	LfGame  *game,
	gdouble  delta
);

/*
 * lf_game_frontend_before_ui:
 * Draw_ui after the 3D view, before the HUD and windows: a pending save
 * thumbnail captures the world now; a loading screenshot goes.
 */
G_GNUC_INTERNAL void
lf_game_frontend_before_ui(
	LfGame *game,
	gint    width,
	gint    height
);

/*
 * lf_game_frontend_draw_loading:
 * The loading screen's picture: one of the profile's screenshots, dimmed
 * and covering the window (ui.loading-screenshots).
 */
G_GNUC_INTERNAL void
lf_game_frontend_draw_loading(
	LfGame *game,
	gint    width,
	gint    height
);

/*
 * M8 (U8.8, lf-game-look.c): the colour grade of the 3D view, the chosen
 * map pin's beacon, the sense pulse's and the lever echo's marks, and
 * the map-pin and sense-pulse keys.
 *
 * lf_game_look_view_frame (M14, U14.8): the 3D pass's target and its
 * place in the window: lf_a11y_get_view_frame() of video.retro-mode,
 * video.render-scale and video.aspect-correct, or the window's size when
 * only a grade or a filter needs a target; FALSE: straight to the
 * window.  lf_game_look_get_view_rect / _get_camera_aspect read back
 * the frame of this window size (the whole window when there is none).
 * lf_game_look_draw_view: draws that target through the grade, the
 * palette and the colour-blind filter, in that order; FALSE when the
 * caller must draw it plainly (no pass is on).  lf_game_look_get_passes:
 * the passes the last view drew ("grade,palettize,colour-blind").
 * lf_game_look_shutdown frees the passes' GPU data.
 */
G_GNUC_INTERNAL gboolean
lf_game_look_view_frame(
	LfGame      *game,
	gint         width,
	gint         height,
	LfViewFrame *out
);

G_GNUC_INTERNAL gboolean
lf_game_look_get_view_rect(
	LfGame       *game,
	gint          width,
	gint          height,
	GrlRectangle *out
);

G_GNUC_INTERNAL gfloat
lf_game_look_get_camera_aspect(LfGame *game);

G_GNUC_INTERNAL const gchar *
lf_game_look_get_passes(LfGame *game);

G_GNUC_INTERNAL void
lf_game_look_shutdown(LfGame *game);

G_GNUC_INTERNAL gboolean
lf_game_look_draw_view_into(
	LfGame             *game,
	GrlTexture         *texture,
	const GrlRectangle *source,
	const GrlRectangle *dest,
	GrlRenderTexture   *final_target
);

G_GNUC_INTERNAL gboolean
lf_game_look_draw_view(
	LfGame             *game,
	GrlTexture         *texture,
	const GrlRectangle *source,
	const GrlRectangle *dest
);

/* gaps (G10, U14.8): video.aspect-correct-ui's pixels are this many times
 * as tall as wide (Daggerfall's 320x200 on a 4:3 monitor) */
#define LF_GAME_UI_PIXEL_ASPECT (1.2f)

/* gaps (G10, U14.8): a window position to the stretched UI's pixels
 * (lf-game.c; unchanged while the UI draws straight to the window) */
void
lf_game_ui_map_pointer(
	LfGame *game,
	gfloat *x,
	gfloat *y
);

/*
 * lf_game_draw_world_gates:
 * Inside the world state's 3D pass, after M11's: the open Oblivion
 * gate's portal and column of light in the street, the sigil stone in
 * its plane (M13 U13.4; lf-game-gates.c); online (M19 U19.3) the realm's
 * raid where the player is: a gate's portal, its plane's sigil stone, a
 * boss's or a raided town's column of light.
 */
G_GNUC_INTERNAL void
lf_game_draw_world_gates(
	LfGame       *game,
	const gfloat *eye
);

G_GNUC_INTERNAL void
lf_game_draw_world_look(
	LfGame       *game,
	const gfloat *eye
);

/* M13 (U13.9): the items lying around, the activities' windows and key
 * (lf-game-activities.c) */
G_GNUC_INTERNAL void
lf_game_draw_world_activities(
	LfGame       *game,
	const gfloat *eye
);

G_GNUC_INTERNAL void
lf_game_input_activities(
	LfGame   *game,
	gboolean  ui_consumed
);

G_GNUC_INTERNAL void
lf_game_input_look(
	LfGame   *game,
	gboolean  ui_consumed
);

/* M13 (U13.5): the holdings key (lf-game-look.c) */
G_GNUC_INTERNAL void
lf_game_input_estate(
	LfGame   *game,
	gboolean  ui_consumed
);

/*
 * lf_game_draw_world_survival:
 * Inside the world state's 3D pass: the campfires of the active space
 * (U13.7).  (lf-game-survival.c)
 */
G_GNUC_INTERNAL void
lf_game_draw_world_survival(
	LfGame       *game,
	const gfloat *eye
);

/* the survival-use, camp and campfire keys (U13.7; lf-game-survival.c) */
G_GNUC_INTERNAL void
lf_game_input_survival(
	LfGame   *game,
	gboolean  ui_consumed
);

G_GNUC_INTERNAL void
lf_game_draw_ui_look(
	LfGame *game,
	gint    width,
	gint    height
);

/*
 * M10 (U10.2), lf-game-travel.c: the road autopilot's and the travel
 * view's keys (lf_game_input_travel() returns TRUE when the view just
 * opened, so the window lets the mouse go, and *out_click_taken when a
 * click belongs to the view), the view's lifted camera
 * (lf_game_travel_camera() replaces eye and target while it is open),
 * and the journey's strip and the far places over the 3D view.
 */
G_GNUC_INTERNAL gboolean
lf_game_input_travel(
	LfGame   *game,
	gboolean  ui_consumed,
	gboolean *out_click_taken
);

G_GNUC_INTERNAL gboolean
lf_game_travel_camera(
	LfGame *game,
	gfloat *eye,
	gfloat *target
);

G_GNUC_INTERNAL void
lf_game_draw_ui_travel(
	LfGame *game,
	gint    width,
	gint    height
);

/* gaps G8: the far places' impostors in the 3D pass while the travel view is open */
G_GNUC_INTERNAL void
lf_game_draw_world_travel(
	LfGame       *game,
	const gfloat *eye
);

/*
 * M13 (U13.6), lf-game-living.c: the bodies of the parties near the
 * player (in the actors' pass) and the caravans' trade window.
 */
G_GNUC_INTERNAL void
lf_game_draw_world_living(
	LfGame       *game,
	const gfloat *eye
);

/*
 * M14 (U14.1): lf_game_draw_shadows() runs first in the window's
 * pre_draw (outside the 3D camera and any render texture): it plans the
 * shadow passes of the session's lighting (lf_lighting_prepare_shadows())
 * for this frame's view and draws the world's static models and terrain
 * into each (lf_lighting_begin_shadow_pass()).  Nothing with
 * video.shadows off.
 */
G_GNUC_INTERNAL void
lf_game_draw_shadows(
	LfGame *game,
	gint    width,
	gint    height
);

/*
 * M14 (U14.2), lf-game-sky.c: the enhanced sky and weather on screen.
 * lf_game_present_sky() makes the game's #LfSkyView (kept as object
 * data) on first use, gives it to the exterior overworld, syncs it and
 * the weather view's thunder delay once a frame; the storm's and the
 * horizon's thunder play through the session.  lf_game_shutdown_sky()
 * drops the GPU parts while the window is alive.
 */
G_GNUC_INTERNAL void
lf_game_present_sky(
	LfGame  *game,
	gdouble  delta
);

G_GNUC_INTERNAL void
lf_game_shutdown_sky(LfGame *game);

G_GNUC_INTERNAL LfSkyView *
lf_game_get_sky_view(LfGame *game);

/*
 * M14 (U14.3, lf-game-worldlook.c): the world look of the session's
 * overworld (NULL without one), and its frame: sun, sky and heat haze
 * from the session, and the far plane out to the horizon ring.
 */
G_GNUC_INTERNAL LfWorldLook *
lf_game_get_world_look(LfGame *game);

G_GNUC_INTERNAL void
lf_game_world_look_prepare(LfGame *game);

/*
 * M14 U14.4, the Morrowind layer (lf-game-mw.c): lf_game_update_mw()
 * after the session steps (bodies, arms, motions), lf_game_draw_world_mw()
 * in the 3D pass (the third-person body), lf_game_draw_ui_mw() in the UI
 * pass in place of the weapon sprite and the parkour hands (TRUE when it
 * drew the arms), lf_game_shutdown_mw() before the window closes.
 */
G_GNUC_INTERNAL void
lf_game_update_mw(
	LfGame  *game,
	gdouble  delta
);

G_GNUC_INTERNAL void
lf_game_draw_world_mw(
	LfGame       *game,
	const gfloat *eye
);

G_GNUC_INTERNAL gboolean
lf_game_draw_ui_mw(
	LfGame *game,
	gint    width,
	gint    height
);

G_GNUC_INTERNAL void
lf_game_shutdown_mw(LfGame *game);

/*
 * M14 (U14.7), lf-game-vr.c: the headset.  lf_game_draw_world_scene()
 * is the world pass of the world state (lf-game.c), drawn once per eye.
 * lf_game_setup_vr() starts the headset in post_startup (a failure
 * quits the window and lf_game_run() returns the error);
 * lf_game_vr_frame() reads it before the session's input (and turns the
 * camera to the head); lf_game_vr_motor_input() adds its movement stick;
 * lf_game_vr_render() draws both eyes and the panel after the desktop
 * frame; lf_game_shutdown_vr() stops it while the context exists.
 */
G_GNUC_INTERNAL void
lf_game_draw_world_scene(
	LfGame       *game,
	const gfloat *eye
);

G_GNUC_INTERNAL void
lf_game_setup_vr(LfGame *game);

/* gaps (G10): the parkour's camera feel and sounds (lf-game-parkour.c): hooked to post-update */
void
lf_game_setup_parkour_feel(LfGame *game);

void
lf_game_shutdown_parkour_feel(LfGame *game);

G_GNUC_INTERNAL void
lf_game_vr_frame(
	LfGame  *game,
	gdouble  delta
);

G_GNUC_INTERNAL void
lf_game_vr_motor_input(
	LfGame       *game,
	LfMotorInput *input
);

G_GNUC_INTERNAL void
lf_game_vr_actions(LfGame *game);

G_GNUC_INTERNAL void
lf_game_vr_render(
	LfGame *game,
	gint    width,
	gint    height
);

G_GNUC_INTERNAL void
lf_game_shutdown_vr(LfGame *game);

/*
 * M15 (U15.1), lf-game-sea.c: the ships, harbours and lighthouses in the
 * 3D pass (before the translucent water), the helm's HUD line, the
 * sailing keys, the shutdown's GPU release.
 */
G_GNUC_INTERNAL void
lf_game_draw_world_sea(
	LfGame       *game,
	const gfloat *eye
);

G_GNUC_INTERNAL void
lf_game_draw_ui_sea(
	LfGame *game,
	gint    width,
	gint    height
);

G_GNUC_INTERNAL void
lf_game_input_sea(
	LfGame   *game,
	gboolean  ui_consumed
);

G_GNUC_INTERNAL void
lf_game_shutdown_sea(LfGame *game);

/*
 * M15 (U15.3), lf-game-captain.c: the harbourmasters' posts, the escorted
 * merchantman, the detailed ships and the islands in the 3D pass (after
 * the sea's shapes), the contract's HUD line, the ship-cabin key, the
 * shutdown's GPU release.
 */
G_GNUC_INTERNAL void
lf_game_draw_world_captain(
	LfGame       *game,
	const gfloat *eye
);

G_GNUC_INTERNAL void
lf_game_draw_ui_captain(
	LfGame *game,
	gint    width,
	gint    height
);

G_GNUC_INTERNAL void
lf_game_input_captain(
	LfGame   *game,
	gboolean  ui_consumed
);

/* the collections and transmog keys (U21.2; lf-game-transmog.c) */
G_GNUC_INTERNAL void
lf_game_input_transmog(
	LfGame   *game,
	gboolean  ui_consumed
);

G_GNUC_INTERNAL void
lf_game_shutdown_captain(LfGame *game);

/*
 * M19 (U19.4), lf-game-bigcontent.c: the offline sea serpent drawn over
 * the water, its name and health on the HUD, the harpoon key.
 */
G_GNUC_INTERNAL void
lf_game_draw_world_bigcontent(
	LfGame       *game,
	const gfloat *eye
);

G_GNUC_INTERNAL void
lf_game_draw_ui_bigcontent(
	LfGame *game,
	gint    width,
	gint    height
);

G_GNUC_INTERNAL void
lf_game_input_bigcontent(
	LfGame   *game,
	gboolean  ui_consumed
);

/*
 * M21 (U21.1), lf-game-pad.c: the controller watch (and the one-time offer
 * of the "Use controller" setup), the pad's window navigation split into
 * its two halves of lf_game_route_ui_input(), and the focus ring, the
 * prompt line and the on-screen keyboard hint drawn last.
 */
G_GNUC_INTERNAL void
lf_game_pad_init(LfGame *game);

G_GNUC_INTERNAL void
lf_game_pad_shutdown(LfGame *game);

G_GNUC_INTERNAL void
lf_game_pad_frame(LfGame *game);

G_GNUC_INTERNAL void
lf_game_pad_nav_input(
	LfGame *game,
	gfloat  mouse_x,
	gfloat  mouse_y
);

G_GNUC_INTERNAL void
lf_game_pad_nav_pointer(
	LfGame *game,
	gfloat *x,
	gfloat *y
);

G_GNUC_INTERNAL void
lf_game_draw_ui_pad(
	LfGame *game,
	gint    width,
	gint    height
);

/*
 * M21 (U21.5), lf-game-photo.c: photo mode in the window: the action and
 * the panel's input, the photo camera and its controls, the 3D view's
 * target (depth of field), the photo itself, the grade and finish passes,
 * the 2D overlays.
 */
G_GNUC_INTERNAL void
lf_game_set_capture(
	LfGame   *game,
	gboolean  capture
);

G_GNUC_INTERNAL gboolean
lf_game_photo_active(LfGame *game);

G_GNUC_INTERNAL gboolean
lf_game_photo_frozen(LfGame *game);

G_GNUC_INTERNAL gboolean
lf_game_photo_hud_hidden(LfGame *game);

G_GNUC_INTERNAL gboolean
lf_game_input_photo(
	LfGame  *game,
	gdouble  delta
);

G_GNUC_INTERNAL void
lf_game_photo_controls(
	LfGame  *game,
	gdouble  delta
);

G_GNUC_INTERNAL void
lf_game_photo_session_input(LfGame *game);

G_GNUC_INTERNAL void
lf_game_photo_camera(
	LfGame      *game,
	LrgCamera3D *camera
);

G_GNUC_INTERNAL gboolean
lf_game_photo_view_frame(
	LfGame      *game,
	gint         width,
	gint         height,
	LfViewFrame *out
);

G_GNUC_INTERNAL gboolean
lf_game_photo_begin_scene(
	LfGame *game,
	gint    width,
	gint    height
);

G_GNUC_INTERNAL void
lf_game_photo_end_scene(
	LfGame           *game,
	GrlRenderTexture *target
);

G_GNUC_INTERNAL gboolean
lf_game_photo_capture_view(
	LfGame             *game,
	GrlTexture         *texture,
	const GrlRectangle *src,
	const GrlRectangle *dst,
	gint                width,
	gint                height
);

G_GNUC_INTERNAL gboolean
lf_game_photo_wants_grade(LfGame *game);

G_GNUC_INTERNAL void
lf_game_photo_adjust_grade(
	LfGame        *game,
	LrgColorGrade *effect
);

G_GNUC_INTERNAL LrgPhotoLook *
lf_game_photo_finish(LfGame *game);

G_GNUC_INTERNAL gboolean
lf_game_draw_ui_photo(
	LfGame *game,
	gint    width,
	gint    height
);

G_GNUC_INTERNAL void
lf_game_shutdown_photo(LfGame *game);

/*
 * tab targeting, lf-game-targeting.c: the targeting keys, the left click
 * that selects (TRUE: the attack is held off this frame), Escape clearing
 * the target (TRUE: it did, the pointer stays locked), the rings under
 * the target and the focus.
 */
G_GNUC_INTERNAL void
lf_game_input_targeting(
	LfGame   *game,
	gboolean  ui_consumed
);

G_GNUC_INTERNAL gboolean
lf_game_targeting_attack(LfGame *game);

G_GNUC_INTERNAL gboolean
lf_game_targeting_escape(LfGame *game);

/* a left click with the pointer free: the unit under the pointer (a ray
 * from the camera) becomes the target; TRUE when it did */
G_GNUC_INTERNAL gboolean
lf_game_targeting_pointer_click(LfGame *game);

G_GNUC_INTERNAL void
lf_game_draw_world_targeting(
	LfGame       *game,
	const gfloat *eye
);

/*
 * M22 (U22.1): a game without a window (`--headless`): the features are
 * activated as the window's start-up does (the online feature and its
 * parties, realm, market and finder run on the session's ticks); nothing
 * is drawn.  lf_game_stop_headless() deactivates them again.
 */
G_GNUC_INTERNAL void
lf_game_start_headless(LfGame *game);

G_GNUC_INTERNAL void
lf_game_stop_headless(LfGame *game);

/*
 * M22: dispatches what is ready on the default main context (worker
 * threads' results, such as a realm connection; the MCP server's GIO
 * transports), at most 64 sources a call.  The one place the game runs
 * the default context: the window's frame, lf_control_poll() (the
 * headless loop, the drawn frame) and lf_mcp_server_pump() (each tick)
 * all come here.  A call from inside a dispatched source (a request
 * whose command steps the game, which ticks and pumps again) returns 0
 * at once, so nothing is dispatched re-entrantly.  Game thread only.
 * Returns the sources dispatched.
 */
G_GNUC_INTERNAL guint
lf_game_dispatch_main_context(void);

/*
 * M22 (U22.3), lf-game-boxes.c: a box client of a --multibox launch
 * (multibox.box): the box channel, its slot, label, render scale and
 * frame rate cap, /box and the box-* key bindings.
 */
void
lf_game_setup_boxes(LfGame *game);

void
lf_game_boxes_frame(LfGame *game);

/* the slot's render scale, 1 when not a box */
gdouble
lf_game_boxes_render_scale(LfGame *game);

void
lf_game_draw_ui_boxes(
	LfGame *game,
	gint    width,
	gint    height
);

void
lf_game_shutdown_boxes(LfGame *game);

/* the box client, NULL when the game is not a box of a launch */
LfBoxClient *
lf_game_boxes_get_client(LfGame *game);

G_END_DECLS

#endif /* LF_GAME_PRIVATE_H */
