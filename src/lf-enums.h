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
 * @LF_HOOK_LAST: number of hook points; not a valid hook
 *
 * Every point where configuration, built-in features and mods can
 * attach behaviour.  See #LfHookReduction for how each point combines
 * handler results.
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
