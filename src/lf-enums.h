/*
 * lf-enums.h - enumerations shared across librefall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every enum is registered as a GType so it is visible to GObject
 * Introspection and its value nicks double as the stable string names
 * used by YAML configuration and scripting mods (e.g. "location-enter").
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENUMS_H
#define LF_ENUMS_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LfHookPoint:
 * @LF_HOOK_CONFIG_LOADED: YAML and C configuration have been applied
 * @LF_HOOK_STARTUP: the engine is starting, before the first frame
 * @LF_HOOK_ARENA2_MOUNTED: the Daggerfall data directory was resolved
 * @LF_HOOK_MODS_LOADED: every enabled mod finished loading
 * @LF_HOOK_WORLD_READY: the first world view finished building
 * @LF_HOOK_PRE_UPDATE: start of a frame's simulation step
 * @LF_HOOK_POST_UPDATE: end of a frame's simulation step
 * @LF_HOOK_PRE_DRAW: before the world is drawn
 * @LF_HOOK_POST_DRAW: after the world is drawn, before the HUD
 * @LF_HOOK_DRAW_HUD: 2D overlay drawing
 * @LF_HOOK_LOCATION_ENTER: the player entered a location's area
 * @LF_HOOK_LOCATION_EXIT: the player left a location's area
 * @LF_HOOK_DUNGEON_ENTER: the player entered a dungeon
 * @LF_HOOK_DUNGEON_EXIT: the player left a dungeon
 * @LF_HOOK_INTERIOR_ENTER: the player entered a building interior
 * @LF_HOOK_INTERIOR_EXIT: the player left a building interior
 * @LF_HOOK_MAP_PIXEL_CHANGED: the player crossed into another world map pixel
 * @LF_HOOK_TIME_OF_DAY: the in-game hour changed
 * @LF_HOOK_WEATHER_CHANGED: the active weather changed
 * @LF_HOOK_CAMERA_MODE_CHANGED: the camera switched between free, first and third person
 * @LF_HOOK_SAVE: a save is being written; handlers add their own data
 * @LF_HOOK_LOAD: a save was read; handlers restore their own data
 * @LF_HOOK_SHUTDOWN: the engine is shutting down
 * @LF_HOOK_INPUT_ACTION: an input action fired (consumable)
 * @LF_HOOK_CHAT_COMMAND: a chat or console command was entered (consumable)
 * @LF_HOOK_ASSET_TEXTURE: a texture is being loaded (transform)
 * @LF_HOOK_ASSET_MODEL: a 3D model is being loaded (transform)
 * @LF_HOOK_ASSET_BLOCK: an RMB/RDB block is being loaded (transform)
 * @LF_HOOK_ASSET_LOCATION: a location record is being loaded (transform)
 * @LF_HOOK_SPAWN_FLAT: a billboard flat is about to be placed (transform)
 * @LF_HOOK_TRAVEL_REQUEST: the player asked to travel (decision)
 * @LF_HOOK_ENTER_BUILDING: the player tries to enter a building (decision)
 * @LF_HOOK_SPACE_CHANGED: the active world space changed (exterior,
 *   dungeon, interior); fires after the matching enter/exit hooks
 * @LF_HOOK_NEW_GAME: a new game started and the player stands at the start
 * @LF_HOOK_ACTIVATE: the player activated something (consumable; a
 *   handler that consumes it replaces the default behaviour)
 * @LF_HOOK_ACTION_TRIGGERED: an RDB action of a scene object ran
 * @LF_HOOK_DOOR_OPENED: an action door finished opening or closing
 * @LF_HOOK_PLAYER_LANDED: the player touched the ground after a jump or fall
 * @LF_HOOK_UI_EVENT: a UI event was fired to the frames registered for it
 * @LF_HOOK_UI_FRAME_CREATED: a UI frame was created
 * @LF_HOOK_LAST: number of hook points; not a valid hook
 *
 * Every point where configuration, built-in features and mods can
 * attach behaviour.  See #LfHookReduction for how each point combines
 * handler results.
 *
 * Values are append-only: compiled C configurations and native mods
 * carry the numeric values, so new points are added before
 * %LF_HOOK_LAST in the milestone that introduces them, whatever their
 * reduction.  Scripts use the nicks.
 */
typedef enum {
	/* broadcast */
	LF_HOOK_CONFIG_LOADED,
	LF_HOOK_STARTUP,
	LF_HOOK_ARENA2_MOUNTED,
	LF_HOOK_MODS_LOADED,
	LF_HOOK_WORLD_READY,
	LF_HOOK_PRE_UPDATE,
	LF_HOOK_POST_UPDATE,
	LF_HOOK_PRE_DRAW,
	LF_HOOK_POST_DRAW,
	LF_HOOK_DRAW_HUD,
	LF_HOOK_LOCATION_ENTER,
	LF_HOOK_LOCATION_EXIT,
	LF_HOOK_DUNGEON_ENTER,
	LF_HOOK_DUNGEON_EXIT,
	LF_HOOK_INTERIOR_ENTER,
	LF_HOOK_INTERIOR_EXIT,
	LF_HOOK_MAP_PIXEL_CHANGED,
	LF_HOOK_TIME_OF_DAY,
	LF_HOOK_WEATHER_CHANGED,
	LF_HOOK_CAMERA_MODE_CHANGED,
	LF_HOOK_SAVE,
	LF_HOOK_LOAD,
	LF_HOOK_SHUTDOWN,

	/* consumable */
	LF_HOOK_INPUT_ACTION,
	LF_HOOK_CHAT_COMMAND,

	/* transform */
	LF_HOOK_ASSET_TEXTURE,
	LF_HOOK_ASSET_MODEL,
	LF_HOOK_ASSET_BLOCK,
	LF_HOOK_ASSET_LOCATION,
	LF_HOOK_SPAWN_FLAT,

	/* decision */
	LF_HOOK_TRAVEL_REQUEST,
	LF_HOOK_ENTER_BUILDING,

	/* M2 (walk the opening); reductions in lf_hook_point_get_reduction() */
	LF_HOOK_SPACE_CHANGED,
	LF_HOOK_NEW_GAME,
	LF_HOOK_ACTIVATE,
	LF_HOOK_ACTION_TRIGGERED,
	LF_HOOK_DOOR_OPENED,
	LF_HOOK_PLAYER_LANDED,
	LF_HOOK_UI_EVENT,
	LF_HOOK_UI_FRAME_CREATED,

	LF_HOOK_LAST
} LfHookPoint;

GType lf_hook_point_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HOOK_POINT (lf_hook_point_get_type())

/**
 * LfHookReduction:
 * @LF_HOOK_REDUCTION_BROADCAST: every handler runs; results are ignored
 * @LF_HOOK_REDUCTION_CONSUMABLE: handlers run in order until one returns %TRUE
 * @LF_HOOK_REDUCTION_TRANSFORM: every handler runs and may replace the
 *   event's subject; each sees the previous handler's result
 * @LF_HOOK_REDUCTION_DECISION: every handler may vote allow or deny;
 *   any deny wins, otherwise any allow wins, otherwise the caller's default
 *
 * How a hook point combines the results of its handlers.
 */
typedef enum {
	LF_HOOK_REDUCTION_BROADCAST,
	LF_HOOK_REDUCTION_CONSUMABLE,
	LF_HOOK_REDUCTION_TRANSFORM,
	LF_HOOK_REDUCTION_DECISION
} LfHookReduction;

GType lf_hook_reduction_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HOOK_REDUCTION (lf_hook_reduction_get_type())

/**
 * LfHookDecision:
 * @LF_HOOK_DECISION_NO_OPINION: the handler does not care
 * @LF_HOOK_DECISION_ALLOW: the handler allows the action
 * @LF_HOOK_DECISION_DENY: the handler forbids the action
 *
 * A vote cast by a handler on a %LF_HOOK_REDUCTION_DECISION hook.
 */
typedef enum {
	LF_HOOK_DECISION_NO_OPINION,
	LF_HOOK_DECISION_ALLOW,
	LF_HOOK_DECISION_DENY
} LfHookDecision;

GType lf_hook_decision_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HOOK_DECISION (lf_hook_decision_get_type())

/**
 * LfInstallSource:
 * @LF_INSTALL_SOURCE_ENV: the `LIBREFALL_ARENA2` environment variable
 * @LF_INSTALL_SOURCE_CLI: the `--arena2` command line option
 * @LF_INSTALL_SOURCE_C_CONFIG: the compiled C configuration
 * @LF_INSTALL_SOURCE_YAML_CONFIG: the YAML `arena2.path` key
 * @LF_INSTALL_SOURCE_STEAM: a native Steam library
 * @LF_INSTALL_SOURCE_STEAM_FLATPAK: a Flatpak Steam library
 * @LF_INSTALL_SOURCE_HEROIC: the Heroic launcher (GOG), native install
 * @LF_INSTALL_SOURCE_HEROIC_FLATPAK: the Heroic launcher (GOG), Flatpak install
 * @LF_INSTALL_SOURCE_WINE: a Wine or Bottles prefix
 * @LF_INSTALL_SOURCE_DFU: the path configured in Daggerfall Unity's settings
 * @LF_INSTALL_SOURCE_SEARCH_PATH: a user-configured `arena2.search-paths` entry
 * @LF_INSTALL_SOURCE_STANDARD: a well-known directory
 *
 * Where a candidate Daggerfall installation came from.  Values are in
 * precedence order: lower values win.
 */
typedef enum {
	LF_INSTALL_SOURCE_ENV,
	LF_INSTALL_SOURCE_CLI,
	LF_INSTALL_SOURCE_C_CONFIG,
	LF_INSTALL_SOURCE_YAML_CONFIG,
	LF_INSTALL_SOURCE_STEAM,
	LF_INSTALL_SOURCE_STEAM_FLATPAK,
	LF_INSTALL_SOURCE_HEROIC,
	LF_INSTALL_SOURCE_HEROIC_FLATPAK,
	LF_INSTALL_SOURCE_WINE,
	LF_INSTALL_SOURCE_DFU,
	LF_INSTALL_SOURCE_SEARCH_PATH,
	LF_INSTALL_SOURCE_STANDARD
} LfInstallSource;

GType lf_install_source_get_type(void) G_GNUC_CONST;
#define LF_TYPE_INSTALL_SOURCE (lf_install_source_get_type())

/**
 * LfInstallStatus:
 * @LF_INSTALL_STATUS_VALID: an ARENA2 directory with every required file
 * @LF_INSTALL_STATUS_INCOMPLETE: an ARENA2 directory missing required files
 * @LF_INSTALL_STATUS_NOT_FOUND: no ARENA2 directory at or below the path
 *
 * Validation result for a candidate installation.
 */
typedef enum {
	LF_INSTALL_STATUS_VALID,
	LF_INSTALL_STATUS_INCOMPLETE,
	LF_INSTALL_STATUS_NOT_FOUND
} LfInstallStatus;

GType lf_install_status_get_type(void) G_GNUC_CONST;
#define LF_TYPE_INSTALL_STATUS (lf_install_status_get_type())

/**
 * LfCameraMode:
 * @LF_CAMERA_MODE_FREE: detached fly camera (viewer and debugging)
 * @LF_CAMERA_MODE_FIRST_PERSON: classic first-person view
 * @LF_CAMERA_MODE_THIRD_PERSON: over-the-shoulder orbit camera
 *
 * Player camera modes.
 */
typedef enum {
	LF_CAMERA_MODE_FREE,
	LF_CAMERA_MODE_FIRST_PERSON,
	LF_CAMERA_MODE_THIRD_PERSON
} LfCameraMode;

GType lf_camera_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CAMERA_MODE (lf_camera_mode_get_type())

/**
 * LfSpace:
 * @LF_SPACE_NONE: nothing is loaded yet (a session before its start)
 * @LF_SPACE_EXTERIOR: the streamed overworld (#LfOverworld)
 * @LF_SPACE_DUNGEON: a dungeon built from RDB blocks
 * @LF_SPACE_INTERIOR: a building interior built from an RMB block
 *
 * The world space the player is in; see #LfWorld.
 */
typedef enum {
	LF_SPACE_NONE,
	LF_SPACE_EXTERIOR,
	LF_SPACE_DUNGEON,
	LF_SPACE_INTERIOR
} LfSpace;

GType lf_space_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPACE (lf_space_get_type())

/**
 * LfArrival:
 * @LF_ARRIVAL_ORIGIN: the map pixel's location start marker, or the
 *   pixel's centre on the ground without a location (Daggerfall Unity's
 *   `RepositionMethods.Origin`)
 * @LF_ARRIVAL_RANDOM_START_MARKER: a random start marker of the
 *   location, chosen with the session's seeded random source
 * @LF_ARRIVAL_DUNGEON_ENTRANCE: outside the location's dungeon entrance,
 *   facing away from it (`RepositionMethods.DungeonEntrance`)
 * @LF_ARRIVAL_KEEP: keep the player's position relative to the map
 *   pixel (fast travel within a pixel, script teleports)
 *
 * Where lf_world_teleport_map_pixel() puts the player.
 */
typedef enum {
	LF_ARRIVAL_ORIGIN,
	LF_ARRIVAL_RANDOM_START_MARKER,
	LF_ARRIVAL_DUNGEON_ENTRANCE,
	LF_ARRIVAL_KEEP
} LfArrival;

GType lf_arrival_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ARRIVAL (lf_arrival_get_type())

/**
 * LfSceneObjectKind:
 * @LF_SCENE_OBJECT_KIND_ACTION: an RDB model with an action record
 *   (moving walls, levers, platforms, switches)
 * @LF_SCENE_OBJECT_KIND_DOOR: an action door (RDB door models, RMB
 *   interior doors) that swings open around its hinge
 * @LF_SCENE_OBJECT_KIND_CONTAINER: a lootable container (filled in M3)
 * @LF_SCENE_OBJECT_KIND_STATIC_DOOR: a building entrance or exit
 *   trigger (RMB exterior door, interior exit door, dungeon exit door);
 *   has no model of its own
 *
 * What a movable or activatable #LfSceneObject is.
 */
typedef enum {
	LF_SCENE_OBJECT_KIND_ACTION,
	LF_SCENE_OBJECT_KIND_DOOR,
	LF_SCENE_OBJECT_KIND_CONTAINER,
	LF_SCENE_OBJECT_KIND_STATIC_DOOR
} LfSceneObjectKind;

GType lf_scene_object_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SCENE_OBJECT_KIND (lf_scene_object_kind_get_type())

/**
 * LfActionKind:
 * @LF_ACTION_KIND_NONE: no action
 * @LF_ACTION_KIND_TRANSLATION: move along the action axis
 * @LF_ACTION_KIND_POSITIVE_X: move along +X
 * @LF_ACTION_KIND_NEGATIVE_X: move along -X
 * @LF_ACTION_KIND_POSITIVE_Y: move along +Y
 * @LF_ACTION_KIND_NEGATIVE_Y: move along -Y
 * @LF_ACTION_KIND_POSITIVE_Z: move along +Z
 * @LF_ACTION_KIND_NEGATIVE_Z: move along -Z
 * @LF_ACTION_KIND_ROTATION: rotate around the action axis
 * @LF_ACTION_KIND_CAST_SPELL: cast a spell at the player (M5)
 * @LF_ACTION_KIND_SHOW_TEXT: show a TEXT.RSC message
 * @LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT: show a message and ask for input
 * @LF_ACTION_KIND_TELEPORT: move the player to the target object
 * @LF_ACTION_KIND_LOCK_DOOR: lock the target door
 * @LF_ACTION_KIND_UNLOCK_DOOR: unlock the target door
 * @LF_ACTION_KIND_OPEN_DOOR: unlock and open the target door
 * @LF_ACTION_KIND_CLOSE_DOOR: close the target door (relock if it started locked)
 * @LF_ACTION_KIND_HURT21: hurt the player, random range
 * @LF_ACTION_KIND_HURT22: hurt the player, level times magnitude
 * @LF_ACTION_KIND_HURT23: hurt the player, level times magnitude
 * @LF_ACTION_KIND_HURT24: hurt the player, level times magnitude
 * @LF_ACTION_KIND_HURT25: hurt the player, level times magnitude
 * @LF_ACTION_KIND_POISON: poison the player
 * @LF_ACTION_KIND_UNKNOWN27: unknown classic action 27
 * @LF_ACTION_KIND_DRAIN_MAGICKA: drain magicka by the magnitude
 * @LF_ACTION_KIND_DIALOGUE: start a dialogue
 * @LF_ACTION_KIND_ACTIVATE: activate the next object in the chain
 * @LF_ACTION_KIND_SET_GLOBAL_VAR: set a quest global variable
 * @LF_ACTION_KIND_UNKNOWN32: unknown classic action 32
 * @LF_ACTION_KIND_UNKNOWN50: unknown classic action 50
 * @LF_ACTION_KIND_DOOR_TEXT: show text when clicked in info mode
 * @LF_ACTION_KIND_UNKNOWN100: unknown classic action 100
 *
 * RDB action types.  The values are the classic action byte (Daggerfall
 * Unity's `DFBlock.RdbActionFlags`), so a block's byte converts with a
 * cast after checking it is a member.
 */
typedef enum {
	LF_ACTION_KIND_NONE = 0x00,
	LF_ACTION_KIND_TRANSLATION = 0x01,
	LF_ACTION_KIND_POSITIVE_X = 0x02,
	LF_ACTION_KIND_NEGATIVE_X = 0x03,
	LF_ACTION_KIND_POSITIVE_Y = 0x04,
	LF_ACTION_KIND_NEGATIVE_Y = 0x05,
	LF_ACTION_KIND_POSITIVE_Z = 0x06,
	LF_ACTION_KIND_NEGATIVE_Z = 0x07,
	LF_ACTION_KIND_ROTATION = 0x08,
	LF_ACTION_KIND_CAST_SPELL = 0x09,
	LF_ACTION_KIND_SHOW_TEXT = 0x0B,
	LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT = 0x0C,
	LF_ACTION_KIND_TELEPORT = 0x0E,
	LF_ACTION_KIND_LOCK_DOOR = 0x10,
	LF_ACTION_KIND_UNLOCK_DOOR = 0x11,
	LF_ACTION_KIND_OPEN_DOOR = 0x12,
	LF_ACTION_KIND_CLOSE_DOOR = 0x14,
	LF_ACTION_KIND_HURT21 = 0x15,
	LF_ACTION_KIND_HURT22 = 0x16,
	LF_ACTION_KIND_HURT23 = 0x17,
	LF_ACTION_KIND_HURT24 = 0x18,
	LF_ACTION_KIND_HURT25 = 0x19,
	LF_ACTION_KIND_POISON = 0x1A,
	LF_ACTION_KIND_UNKNOWN27 = 0x1B,
	LF_ACTION_KIND_DRAIN_MAGICKA = 0x1C,
	LF_ACTION_KIND_DIALOGUE = 0x1D,
	LF_ACTION_KIND_ACTIVATE = 0x1E,
	LF_ACTION_KIND_SET_GLOBAL_VAR = 0x1F,
	LF_ACTION_KIND_UNKNOWN32 = 0x20,
	LF_ACTION_KIND_UNKNOWN50 = 0x32,
	LF_ACTION_KIND_DOOR_TEXT = 0x63,
	LF_ACTION_KIND_UNKNOWN100 = 0x64
} LfActionKind;

GType lf_action_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTION_KIND (lf_action_kind_get_type())

/**
 * LfActivationMode:
 * @LF_ACTIVATION_MODE_STEAL: steal (pickpocket, take owned items)
 * @LF_ACTIVATION_MODE_GRAB: the default mode: use, open, take
 * @LF_ACTIVATION_MODE_INFO: describe what is under the crosshair
 * @LF_ACTIVATION_MODE_TALK: talk to people
 *
 * Daggerfall's activation modes (Daggerfall Unity's
 * `PlayerActivateModes`).
 */
typedef enum {
	LF_ACTIVATION_MODE_STEAL,
	LF_ACTIVATION_MODE_GRAB,
	LF_ACTIVATION_MODE_INFO,
	LF_ACTIVATION_MODE_TALK
} LfActivationMode;

GType lf_activation_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTIVATION_MODE (lf_activation_mode_get_type())

/**
 * LfActivationOutcome:
 * @LF_ACTIVATION_OUTCOME_NOTHING: the ray hit nothing activatable
 * @LF_ACTIVATION_OUTCOME_OUT_OF_REACH: something activatable, too far away
 * @LF_ACTIVATION_OUTCOME_CONSUMED: an %LF_HOOK_ACTIVATE handler took over
 * @LF_ACTIVATION_OUTCOME_DOOR_TOGGLED: an action door started opening or closing
 * @LF_ACTIVATION_OUTCOME_DOOR_LOCKED: the door is locked
 * @LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED: an action chain started
 * @LF_ACTIVATION_OUTCOME_ENTERED_BUILDING: the player entered a building
 * @LF_ACTIVATION_OUTCOME_BUILDING_DENIED: %LF_HOOK_ENTER_BUILDING denied entry
 * @LF_ACTIVATION_OUTCOME_EXITED: the player left an interior or dungeon
 * @LF_ACTIVATION_OUTCOME_LADDER: the player climbed a ladder
 * @LF_ACTIVATION_OUTCOME_INFO: info mode described the target
 *
 * What one lf_activation_activate() call did.
 */
typedef enum {
	LF_ACTIVATION_OUTCOME_NOTHING,
	LF_ACTIVATION_OUTCOME_OUT_OF_REACH,
	LF_ACTIVATION_OUTCOME_CONSUMED,
	LF_ACTIVATION_OUTCOME_DOOR_TOGGLED,
	LF_ACTIVATION_OUTCOME_DOOR_LOCKED,
	LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED,
	LF_ACTIVATION_OUTCOME_ENTERED_BUILDING,
	LF_ACTIVATION_OUTCOME_BUILDING_DENIED,
	LF_ACTIVATION_OUTCOME_EXITED,
	LF_ACTIVATION_OUTCOME_LADDER,
	LF_ACTIVATION_OUTCOME_INFO
} LfActivationOutcome;

GType lf_activation_outcome_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTIVATION_OUTCOME (lf_activation_outcome_get_type())

/**
 * LfMotorState:
 * @LF_MOTOR_STATE_IDLE: on the ground, not moving
 * @LF_MOTOR_STATE_WALK: on the ground, walking
 * @LF_MOTOR_STATE_RUN: on the ground, running
 * @LF_MOTOR_STATE_SNEAK: on the ground, sneaking (half speed, quiet)
 * @LF_MOTOR_STATE_CROUCH: on the ground, crouched (lower capsule)
 * @LF_MOTOR_STATE_JUMP: airborne, rising from a jump
 * @LF_MOTOR_STATE_FALL: airborne, falling
 * @LF_MOTOR_STATE_NOCLIP: `debug.noclip`: flying through geometry
 *
 * What the #LfPlayerMotor is doing.  Swimming, climbing and levitation
 * are added by later milestones (append-only).
 */
typedef enum {
	LF_MOTOR_STATE_IDLE,
	LF_MOTOR_STATE_WALK,
	LF_MOTOR_STATE_RUN,
	LF_MOTOR_STATE_SNEAK,
	LF_MOTOR_STATE_CROUCH,
	LF_MOTOR_STATE_JUMP,
	LF_MOTOR_STATE_FALL,
	LF_MOTOR_STATE_NOCLIP
} LfMotorState;

GType lf_motor_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOTOR_STATE (lf_motor_state_get_type())

/**
 * LfUiSkinKind:
 * @LF_UI_SKIN_KIND_CLASSIC: Daggerfall's own art: 320x200 virtual
 *   canvas, FNT fonts, IMG/CIF textures
 * @LF_UI_SKIN_KIND_MODERN: libregnum's themed widgets at native resolution
 *
 * The UI skins selectable with `ui.skin`.
 */
typedef enum {
	LF_UI_SKIN_KIND_CLASSIC,
	LF_UI_SKIN_KIND_MODERN
} LfUiSkinKind;

GType lf_ui_skin_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_SKIN_KIND (lf_ui_skin_kind_get_type())

/**
 * LfUiStrata:
 * @LF_UI_STRATA_BACKGROUND: below everything
 * @LF_UI_STRATA_LOW: HUD decorations
 * @LF_UI_STRATA_MEDIUM: the default for new frames
 * @LF_UI_STRATA_HIGH: windows above the HUD
 * @LF_UI_STRATA_DIALOG: modal dialogs
 * @LF_UI_STRATA_FULLSCREEN: full-screen windows (maps, inventory)
 * @LF_UI_STRATA_FULLSCREEN_DIALOG: dialogs over full-screen windows
 * @LF_UI_STRATA_TOOLTIP: tooltips, always on top
 *
 * Draw layers of #LfUiFrame, bottom to top (World of Warcraft's frame
 * strata).  Within a stratum, frames draw by level, then creation order.
 */
typedef enum {
	LF_UI_STRATA_BACKGROUND,
	LF_UI_STRATA_LOW,
	LF_UI_STRATA_MEDIUM,
	LF_UI_STRATA_HIGH,
	LF_UI_STRATA_DIALOG,
	LF_UI_STRATA_FULLSCREEN,
	LF_UI_STRATA_FULLSCREEN_DIALOG,
	LF_UI_STRATA_TOOLTIP
} LfUiStrata;

GType lf_ui_strata_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_STRATA (lf_ui_strata_get_type())

/**
 * LfUiPoint:
 * @LF_UI_POINT_TOP_LEFT: top-left corner
 * @LF_UI_POINT_TOP: middle of the top edge
 * @LF_UI_POINT_TOP_RIGHT: top-right corner
 * @LF_UI_POINT_LEFT: middle of the left edge
 * @LF_UI_POINT_CENTER: centre
 * @LF_UI_POINT_RIGHT: middle of the right edge
 * @LF_UI_POINT_BOTTOM_LEFT: bottom-left corner
 * @LF_UI_POINT_BOTTOM: middle of the bottom edge
 * @LF_UI_POINT_BOTTOM_RIGHT: bottom-right corner
 *
 * Anchor points of a frame's rectangle.
 */
typedef enum {
	LF_UI_POINT_TOP_LEFT,
	LF_UI_POINT_TOP,
	LF_UI_POINT_TOP_RIGHT,
	LF_UI_POINT_LEFT,
	LF_UI_POINT_CENTER,
	LF_UI_POINT_RIGHT,
	LF_UI_POINT_BOTTOM_LEFT,
	LF_UI_POINT_BOTTOM,
	LF_UI_POINT_BOTTOM_RIGHT
} LfUiPoint;

GType lf_ui_point_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_POINT (lf_ui_point_get_type())

/**
 * LfUiScript:
 * @LF_UI_SCRIPT_ON_LOAD: the frame was created and its template applied
 * @LF_UI_SCRIPT_ON_UPDATE: every UI update; args "elapsed" (double)
 * @LF_UI_SCRIPT_ON_EVENT: a registered event fired; args "event" plus the
 *   event's own fields
 * @LF_UI_SCRIPT_ON_SHOW: the frame became shown
 * @LF_UI_SCRIPT_ON_HIDE: the frame became hidden
 * @LF_UI_SCRIPT_ON_CLICK: clicked; args "button" (int), "x", "y"
 * @LF_UI_SCRIPT_ON_ENTER: the pointer entered the frame
 * @LF_UI_SCRIPT_ON_LEAVE: the pointer left the frame
 * @LF_UI_SCRIPT_ON_KEY_DOWN: a key went down while the frame had keyboard
 *   focus; args "key" (string)
 * @LF_UI_SCRIPT_ON_DRAG_START: a drag started on the frame
 * @LF_UI_SCRIPT_ON_DRAG_STOP: a drag ended
 * @LF_UI_SCRIPT_ON_VALUE_CHANGED: a slider/check/edit value changed;
 *   args "value"
 *
 * Script slots of an #LfUiFrame (World of Warcraft's `OnLoad`, ...).  The
 * nicks are "on-load", "on-update", ...; the `lf.ui` script API also
 * accepts the WoW spelling ("OnLoad").
 */
typedef enum {
	LF_UI_SCRIPT_ON_LOAD,
	LF_UI_SCRIPT_ON_UPDATE,
	LF_UI_SCRIPT_ON_EVENT,
	LF_UI_SCRIPT_ON_SHOW,
	LF_UI_SCRIPT_ON_HIDE,
	LF_UI_SCRIPT_ON_CLICK,
	LF_UI_SCRIPT_ON_ENTER,
	LF_UI_SCRIPT_ON_LEAVE,
	LF_UI_SCRIPT_ON_KEY_DOWN,
	LF_UI_SCRIPT_ON_DRAG_START,
	LF_UI_SCRIPT_ON_DRAG_STOP,
	LF_UI_SCRIPT_ON_VALUE_CHANGED
} LfUiScript;

GType lf_ui_script_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_SCRIPT (lf_ui_script_get_type())

/**
 * LfUiJustify:
 * @LF_UI_JUSTIFY_LEFT: left (or top) aligned
 * @LF_UI_JUSTIFY_CENTER: centred
 * @LF_UI_JUSTIFY_RIGHT: right (or bottom) aligned
 *
 * Text alignment of an #LfUiFontString.
 */
typedef enum {
	LF_UI_JUSTIFY_LEFT,
	LF_UI_JUSTIFY_CENTER,
	LF_UI_JUSTIFY_RIGHT
} LfUiJustify;

GType lf_ui_justify_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_JUSTIFY (lf_ui_justify_get_type())

/**
 * lf_enum_from_nick:
 * @enum_type: a #GType derived from %G_TYPE_ENUM
 * @nick: a value nick, e.g. "third-person"
 * @out_value: (out): location for the matching value
 *
 * Looks up an enum value by its nick.  Used by YAML and script bridges.
 *
 * Returns: %TRUE if @nick names a value of @enum_type
 */
gboolean
lf_enum_from_nick(
	GType        enum_type,
	const gchar *nick,
	gint        *out_value
);

/**
 * lf_enum_to_nick:
 * @enum_type: a #GType derived from %G_TYPE_ENUM
 * @value: an enum value
 *
 * Returns: (transfer none) (nullable): the nick for @value, or %NULL
 *   when @value is not a member of @enum_type
 */
const gchar *
lf_enum_to_nick(
	GType enum_type,
	gint  value
);

G_END_DECLS

#endif /* LF_ENUMS_H */
