/*
 * lf-enums.c - enum GType registration
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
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
