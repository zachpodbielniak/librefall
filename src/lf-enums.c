/*
 * lf-enums.c - enum GType registration
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfActionKind values and LfActivationMode follow Daggerfall Unity
 * (Copyright (c) Daggerfall Workshop, MIT License): DFBlock.RdbActionFlags
 * and PlayerActivateModes.  See docs/licenses.org.
 */

#include "librefall.h"

G_DEFINE_ENUM_TYPE(LfHookPoint, lf_hook_point,
	G_DEFINE_ENUM_VALUE(LF_HOOK_CONFIG_LOADED, "config-loaded"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_STARTUP, "startup"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_ARENA2_MOUNTED, "arena2-mounted"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_MODS_LOADED, "mods-loaded"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_WORLD_READY, "world-ready"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_PRE_UPDATE, "pre-update"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_POST_UPDATE, "post-update"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_PRE_DRAW, "pre-draw"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_POST_DRAW, "post-draw"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_DRAW_HUD, "draw-hud"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_LOCATION_ENTER, "location-enter"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_LOCATION_EXIT, "location-exit"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_DUNGEON_ENTER, "dungeon-enter"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_DUNGEON_EXIT, "dungeon-exit"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_INTERIOR_ENTER, "interior-enter"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_INTERIOR_EXIT, "interior-exit"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_MAP_PIXEL_CHANGED, "map-pixel-changed"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_TIME_OF_DAY, "time-of-day"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_WEATHER_CHANGED, "weather-changed"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_CAMERA_MODE_CHANGED, "camera-mode-changed"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_SAVE, "save"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_LOAD, "load"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_SHUTDOWN, "shutdown"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_INPUT_ACTION, "input-action"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_CHAT_COMMAND, "chat-command"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_ASSET_TEXTURE, "asset-texture"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_ASSET_MODEL, "asset-model"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_ASSET_BLOCK, "asset-block"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_ASSET_LOCATION, "asset-location"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_SPAWN_FLAT, "spawn-flat"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_TRAVEL_REQUEST, "travel-request"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_ENTER_BUILDING, "enter-building"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_SPACE_CHANGED, "space-changed"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_NEW_GAME, "new-game"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_ACTIVATE, "activate"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_ACTION_TRIGGERED, "action-triggered"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_DOOR_OPENED, "door-opened"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_PLAYER_LANDED, "player-landed"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_UI_EVENT, "ui-event"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_UI_FRAME_CREATED, "ui-frame-created"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_LAST, "last"))

G_DEFINE_ENUM_TYPE(LfHookReduction, lf_hook_reduction,
	G_DEFINE_ENUM_VALUE(LF_HOOK_REDUCTION_BROADCAST, "broadcast"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_REDUCTION_CONSUMABLE, "consumable"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_REDUCTION_TRANSFORM, "transform"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_REDUCTION_DECISION, "decision"))

G_DEFINE_ENUM_TYPE(LfHookDecision, lf_hook_decision,
	G_DEFINE_ENUM_VALUE(LF_HOOK_DECISION_NO_OPINION, "no-opinion"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_DECISION_ALLOW, "allow"),
	G_DEFINE_ENUM_VALUE(LF_HOOK_DECISION_DENY, "deny"))

G_DEFINE_ENUM_TYPE(LfInstallSource, lf_install_source,
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_ENV, "env"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_CLI, "cli"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_C_CONFIG, "c-config"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_YAML_CONFIG, "yaml-config"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_STEAM, "steam"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_STEAM_FLATPAK, "steam-flatpak"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_HEROIC, "heroic"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_HEROIC_FLATPAK, "heroic-flatpak"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_WINE, "wine"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_DFU, "daggerfall-unity"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_SEARCH_PATH, "search-path"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_SOURCE_STANDARD, "standard"))

G_DEFINE_ENUM_TYPE(LfInstallStatus, lf_install_status,
	G_DEFINE_ENUM_VALUE(LF_INSTALL_STATUS_VALID, "valid"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_STATUS_INCOMPLETE, "incomplete"),
	G_DEFINE_ENUM_VALUE(LF_INSTALL_STATUS_NOT_FOUND, "not-found"))

G_DEFINE_ENUM_TYPE(LfCameraMode, lf_camera_mode,
	G_DEFINE_ENUM_VALUE(LF_CAMERA_MODE_FREE, "free"),
	G_DEFINE_ENUM_VALUE(LF_CAMERA_MODE_FIRST_PERSON, "first-person"),
	G_DEFINE_ENUM_VALUE(LF_CAMERA_MODE_THIRD_PERSON, "third-person"))

G_DEFINE_ENUM_TYPE(LfSpace, lf_space,
	G_DEFINE_ENUM_VALUE(LF_SPACE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_SPACE_EXTERIOR, "exterior"),
	G_DEFINE_ENUM_VALUE(LF_SPACE_DUNGEON, "dungeon"),
	G_DEFINE_ENUM_VALUE(LF_SPACE_INTERIOR, "interior"))

G_DEFINE_ENUM_TYPE(LfArrival, lf_arrival,
	G_DEFINE_ENUM_VALUE(LF_ARRIVAL_ORIGIN, "origin"),
	G_DEFINE_ENUM_VALUE(LF_ARRIVAL_RANDOM_START_MARKER, "random-start-marker"),
	G_DEFINE_ENUM_VALUE(LF_ARRIVAL_DUNGEON_ENTRANCE, "dungeon-entrance"),
	G_DEFINE_ENUM_VALUE(LF_ARRIVAL_KEEP, "keep"))

G_DEFINE_ENUM_TYPE(LfSceneObjectKind, lf_scene_object_kind,
	G_DEFINE_ENUM_VALUE(LF_SCENE_OBJECT_KIND_ACTION, "action"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_OBJECT_KIND_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_OBJECT_KIND_CONTAINER, "container"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_OBJECT_KIND_STATIC_DOOR, "static-door"))

G_DEFINE_ENUM_TYPE(LfActionKind, lf_action_kind,
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_TRANSLATION, "translation"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_POSITIVE_X, "positive-x"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_NEGATIVE_X, "negative-x"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_POSITIVE_Y, "positive-y"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_NEGATIVE_Y, "negative-y"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_POSITIVE_Z, "positive-z"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_NEGATIVE_Z, "negative-z"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_ROTATION, "rotation"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_CAST_SPELL, "cast-spell"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_SHOW_TEXT, "show-text"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT, "show-text-with-input"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_TELEPORT, "teleport"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_LOCK_DOOR, "lock-door"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_UNLOCK_DOOR, "unlock-door"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_OPEN_DOOR, "open-door"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_CLOSE_DOOR, "close-door"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_HURT21, "hurt21"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_HURT22, "hurt22"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_HURT23, "hurt23"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_HURT24, "hurt24"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_HURT25, "hurt25"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_POISON, "poison"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_UNKNOWN27, "unknown27"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_DRAIN_MAGICKA, "drain-magicka"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_DIALOGUE, "dialogue"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_ACTIVATE, "activate"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_SET_GLOBAL_VAR, "set-global-var"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_UNKNOWN32, "unknown32"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_UNKNOWN50, "unknown50"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_DOOR_TEXT, "door-text"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_KIND_UNKNOWN100, "unknown100"))

G_DEFINE_ENUM_TYPE(LfActivationMode, lf_activation_mode,
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_MODE_STEAL, "steal"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_MODE_GRAB, "grab"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_MODE_INFO, "info"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_MODE_TALK, "talk"))

G_DEFINE_ENUM_TYPE(LfActivationOutcome, lf_activation_outcome,
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_NOTHING, "nothing"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_OUT_OF_REACH, "out-of-reach"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_CONSUMED, "consumed"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_DOOR_TOGGLED, "door-toggled"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_DOOR_LOCKED, "door-locked"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED, "action-triggered"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_ENTERED_BUILDING, "entered-building"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_BUILDING_DENIED, "building-denied"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_EXITED, "exited"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_LADDER, "ladder"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVATION_OUTCOME_INFO, "info"))

G_DEFINE_ENUM_TYPE(LfMotorState, lf_motor_state,
	G_DEFINE_ENUM_VALUE(LF_MOTOR_STATE_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_STATE_WALK, "walk"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_STATE_RUN, "run"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_STATE_SNEAK, "sneak"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_STATE_CROUCH, "crouch"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_STATE_JUMP, "jump"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_STATE_FALL, "fall"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_STATE_NOCLIP, "noclip"))

G_DEFINE_ENUM_TYPE(LfUiSkinKind, lf_ui_skin_kind,
	G_DEFINE_ENUM_VALUE(LF_UI_SKIN_KIND_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_UI_SKIN_KIND_MODERN, "modern"))

G_DEFINE_ENUM_TYPE(LfUiStrata, lf_ui_strata,
	G_DEFINE_ENUM_VALUE(LF_UI_STRATA_BACKGROUND, "background"),
	G_DEFINE_ENUM_VALUE(LF_UI_STRATA_LOW, "low"),
	G_DEFINE_ENUM_VALUE(LF_UI_STRATA_MEDIUM, "medium"),
	G_DEFINE_ENUM_VALUE(LF_UI_STRATA_HIGH, "high"),
	G_DEFINE_ENUM_VALUE(LF_UI_STRATA_DIALOG, "dialog"),
	G_DEFINE_ENUM_VALUE(LF_UI_STRATA_FULLSCREEN, "fullscreen"),
	G_DEFINE_ENUM_VALUE(LF_UI_STRATA_FULLSCREEN_DIALOG, "fullscreen-dialog"),
	G_DEFINE_ENUM_VALUE(LF_UI_STRATA_TOOLTIP, "tooltip"))

G_DEFINE_ENUM_TYPE(LfUiPoint, lf_ui_point,
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_TOP_LEFT, "top-left"),
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_TOP, "top"),
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_TOP_RIGHT, "top-right"),
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_LEFT, "left"),
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_CENTER, "center"),
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_RIGHT, "right"),
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_BOTTOM_LEFT, "bottom-left"),
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_BOTTOM, "bottom"),
	G_DEFINE_ENUM_VALUE(LF_UI_POINT_BOTTOM_RIGHT, "bottom-right"))

G_DEFINE_ENUM_TYPE(LfUiScript, lf_ui_script,
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_LOAD, "on-load"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_UPDATE, "on-update"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_EVENT, "on-event"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_SHOW, "on-show"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_HIDE, "on-hide"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_CLICK, "on-click"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_ENTER, "on-enter"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_LEAVE, "on-leave"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_KEY_DOWN, "on-key-down"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_DRAG_START, "on-drag-start"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_DRAG_STOP, "on-drag-stop"),
	G_DEFINE_ENUM_VALUE(LF_UI_SCRIPT_ON_VALUE_CHANGED, "on-value-changed"))

G_DEFINE_ENUM_TYPE(LfUiJustify, lf_ui_justify,
	G_DEFINE_ENUM_VALUE(LF_UI_JUSTIFY_LEFT, "left"),
	G_DEFINE_ENUM_VALUE(LF_UI_JUSTIFY_CENTER, "center"),
	G_DEFINE_ENUM_VALUE(LF_UI_JUSTIFY_RIGHT, "right"))

/*
 * lf_enum_from_nick:
 * @enum_type: a #GType derived from %G_TYPE_ENUM
 * @nick: a value nick
 * @out_value: (out): location for the matching value
 *
 * Looks up an enum value by nick.  Short aliases "first" and "third"
 * are accepted for #LfCameraMode for convenience on the command line.
 *
 * Returns: %TRUE if @nick names a value of @enum_type
 */
gboolean
lf_enum_from_nick(
	GType        enum_type,
	const gchar *nick,
	gint        *out_value
){
	g_autoptr(GEnumClass) klass = NULL;
	GEnumValue *value;

	g_return_val_if_fail(G_TYPE_IS_ENUM(enum_type), FALSE);
	g_return_val_if_fail(out_value != NULL, FALSE);

	if (nick == NULL)
		return FALSE;

	/* convenience aliases for the camera mode */
	if (enum_type == LF_TYPE_CAMERA_MODE) {
		if (g_strcmp0(nick, "first") == 0) {
			*out_value = LF_CAMERA_MODE_FIRST_PERSON;
			return TRUE;
		}
		if (g_strcmp0(nick, "third") == 0) {
			*out_value = LF_CAMERA_MODE_THIRD_PERSON;
			return TRUE;
		}
	}

	klass = (GEnumClass *)g_type_class_ref(enum_type);
	value = g_enum_get_value_by_nick(klass, nick);
	if (value == NULL)
		return FALSE;

	*out_value = value->value;
	return TRUE;
}

/*
 * lf_enum_to_nick:
 * @enum_type: a #GType derived from %G_TYPE_ENUM
 * @value: an enum value
 *
 * The returned string is owned by the enum class, which stays alive
 * for the life of the process once the type is registered.
 *
 * Returns: (transfer none) (nullable): the nick, or %NULL
 */
const gchar *
lf_enum_to_nick(
	GType enum_type,
	gint  value
){
	GEnumClass *klass;
	GEnumValue *enum_value;

	g_return_val_if_fail(G_TYPE_IS_ENUM(enum_type), NULL);

	/* static enum classes are never finalized, so a peek after a ref
	 * keeps the nick valid without holding the reference */
	klass = (GEnumClass *)g_type_class_ref(enum_type);
	enum_value = g_enum_get_value(klass, value);
	g_type_class_unref(klass);

	return enum_value != NULL ? enum_value->value_nick : NULL;
}
