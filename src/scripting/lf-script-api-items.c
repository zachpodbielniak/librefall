/*
 * lf-script-api-items.c - lf.items.*: inventory, equipment, containers and loot
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M3, U3.4), bound as the nested
 * table lf.items and as the flat names lf_items_*.  Everything acts on
 * the player entity and the loot system of the session the API learnt
 * from world-ready:
 *
 *   count(), name(i), uid(i), gold()          the player's inventory
 *   equip(uid), unequip(uid), equipped(slot)  equipment (slot nicks)
 *   containers(), container_id(i),            containers of the space
 *   container_items(id), open(id)
 *   take(id, uid), take_all(id), drop(uid)    moving items
 *
 * Inventory indices are zero-based in every language.  Item uids and
 * container load ids cross the bridge as decimal strings.  equip,
 * unequip and drop fire inventory-changed (reason "equip", "unequip",
 * "drop"); take fires item-picked-up then inventory-changed ("take").
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "scripting/lf-script-api-gear-private.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* the session's player entity (LF_ERROR_UNSUPPORTED without a session) */
static LfEntity *
require_player(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no player", name);
		return NULL;
	}
	return LF_ENTITY(player);
}

/* the session's loot system */
static LfLootSystem *
require_loot(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfLootSystem *loot;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	loot = lf_session_get_loot(session);
	if (loot == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no loot system", name);
		return NULL;
	}
	return loot;
}

/* reads a non-negative integer argument */
static gboolean
require_index(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gint64 value;

	if (!lf_script_value_get_int64(&args[index], &value) || value < 0 ||
	    value > (gint64)G_MAXUINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: argument %u must be a non-negative integer", name, index + 1);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

/* the player's item named by uid argument @index, or LF_ERROR_NOT_FOUND */
static LfItem *
require_item(
	LfEntity      *player,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfItem *item;
	guint64 uid;

	if (!lf_script_require_load_id(name, args, index, &uid, error))
		return NULL;
	item = lf_item_collection_find(lf_entity_get_items(player), uid);
	if (item == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: the player carries no item %" G_GUINT64_FORMAT, name, uid);
	return item;
}

/* the active container named by load id argument @index */
static LfContainer *
require_container(
	LfLootSystem  *loot,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfContainer *container;
	guint64 load_id;

	if (!lf_script_require_load_id(name, args, index, &load_id, error))
		return NULL;
	container = lf_loot_system_find(loot, load_id);
	if (container == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: no container %" G_GUINT64_FORMAT " in the active space", name, load_id);
	return container;
}

/* inventory-changed for the player, from a script */
static void
emit_changed(
	gpointer     user_data,
	LfEntity    *player,
	const gchar *reason,
	LfItem      *item
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_subject(event, G_OBJECT(player));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(player));
	lf_hook_event_set_string(event, "reason", reason);
	if (item != NULL)
		lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_bus_emit(LF_SCRIPT_API(user_data)->hooks, event);
}

/* =========================================================================
 * The inventory
 * ========================================================================= */

/* lf.items.count() -> stacks the player carries */
static gboolean
host_items_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.items.count", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.items.count", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_item_collection_get_count(lf_entity_get_items(player)));
	return TRUE;
}

/* lf.items.name(i) -> the long name of stack i, nil out of range */
static gboolean
host_items_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfEntity *player;
	LfItem *item;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.name", n_args, 1, 1, error) ||
	    !require_index("lf.items.name", args, 0, &index, error))
		return FALSE;
	player = require_player(user_data, "lf.items.name", error);
	if (player == NULL)
		return FALSE;
	item = lf_item_collection_get_item(lf_entity_get_items(player), index);
	if (item == NULL)
		return TRUE;
	text = lf_item_get_name(item);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.items.uid(i) -> the uid of stack i as a string, nil out of range */
static gboolean
host_items_uid(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.uid", n_args, 1, 1, error) ||
	    !require_index("lf.items.uid", args, 0, &index, error))
		return FALSE;
	player = require_player(user_data, "lf.items.uid", error);
	if (player == NULL)
		return FALSE;
	item = lf_item_collection_get_item(lf_entity_get_items(player), index);
	if (item != NULL)
		lf_script_return_load_id(return_value, lf_item_get_uid(item));
	return TRUE;
}

/* lf.items.gold() -> gold pieces the player carries */
static gboolean
host_items_gold(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.items.gold", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.items.gold", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_gold(player));
	return TRUE;
}

/* =========================================================================
 * Equipment
 * ========================================================================= */

/* lf.items.equip(uid) -> the slot nick, nil when it cannot be worn */
static gboolean
host_items_equip(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	LfEquipSlot slot;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.equip", n_args, 1, 1, error))
		return FALSE;
	player = require_player(user_data, "lf.items.equip", error);
	if (player == NULL)
		return FALSE;
	item = require_item(player, "lf.items.equip", args, 0, error);
	if (item == NULL)
		return FALSE;
	slot = lf_equip_table_equip(lf_entity_get_equipment(player), item, NULL);
	if (slot == LF_EQUIP_SLOT_NONE)
		return TRUE;
	emit_changed(user_data, player, "equip", item);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)slot));
	return TRUE;
}

/* lf.items.unequip(uid) -> true when it was worn */
static gboolean
host_items_unequip(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	gboolean done;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.unequip", n_args, 1, 1, error))
		return FALSE;
	player = require_player(user_data, "lf.items.unequip", error);
	if (player == NULL)
		return FALSE;
	item = require_item(player, "lf.items.unequip", args, 0, error);
	if (item == NULL)
		return FALSE;
	done = lf_equip_table_unequip(lf_entity_get_equipment(player), item);
	if (done)
		emit_changed(user_data, player, "unequip", item);
	lf_script_return_boolean(return_value, done);
	return TRUE;
}

/* lf.items.equipped(slot) -> the uid in that slot, nil when empty */
static gboolean
host_items_equipped(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *nick;
	LfEntity *player;
	LfItem *item;
	gint slot;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.equipped", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.items.equipped", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_EQUIP_SLOT, nick, &slot) || slot < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.items.equipped: unknown slot \"%s\"", nick);
		return FALSE;
	}
	player = require_player(user_data, "lf.items.equipped", error);
	if (player == NULL)
		return FALSE;
	item = lf_equip_table_get_item(lf_entity_get_equipment(player), (LfEquipSlot)slot);
	if (item != NULL)
		lf_script_return_load_id(return_value, lf_item_get_uid(item));
	return TRUE;
}

/* =========================================================================
 * Containers
 * ========================================================================= */

/* lf.items.containers() -> containers in the active space */
static gboolean
host_items_containers(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootSystem *loot;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.items.containers", n_args, 0, 0, error))
		return FALSE;
	loot = require_loot(user_data, "lf.items.containers", error);
	if (loot == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_loot_system_get_count(loot));
	return TRUE;
}

/* lf.items.container_id(i) -> load id string, nil out of range */
static gboolean
host_items_container_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootSystem *loot;
	LfContainer *container;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.container_id", n_args, 1, 1, error) ||
	    !require_index("lf.items.container_id", args, 0, &index, error))
		return FALSE;
	loot = require_loot(user_data, "lf.items.container_id", error);
	if (loot == NULL)
		return FALSE;
	container = lf_loot_system_get_container(loot, index);
	if (container != NULL)
		lf_script_return_load_id(return_value, lf_container_get_load_id(container));
	return TRUE;
}

/* lf.items.container_items(id) -> stacks in that container */
static gboolean
host_items_container_items(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootSystem *loot;
	LfContainer *container;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.container_items", n_args, 1, 1, error))
		return FALSE;
	loot = require_loot(user_data, "lf.items.container_items", error);
	if (loot == NULL)
		return FALSE;
	container = require_container(loot, "lf.items.container_items", args, 0, error);
	if (container == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_item_collection_get_count(lf_container_get_items(container)));
	return TRUE;
}

/* M8 (U8.4): one axis of a container's position (engine space) */
static gboolean
container_axis(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	guint          axis,
	GError       **error
){
	LfLootSystem *loot;
	LfContainer *container;
	gfloat position[3];

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	loot = require_loot(user_data, name, error);
	if (loot == NULL)
		return FALSE;
	container = require_container(loot, name, args, 0, error);
	if (container == NULL)
		return FALSE;
	lf_container_get_position(container, position);
	lf_script_return_double(return_value, (gdouble)position[axis]);
	return TRUE;
}

/* lf.items.container_x(id) -> number */
static gboolean
host_items_container_x(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return container_axis(user_data, "lf.items.container_x", n_args, args, return_value, 0, error);
}

/* lf.items.container_y(id) -> number (the floor under it) */
static gboolean
host_items_container_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return container_axis(user_data, "lf.items.container_y", n_args, args, return_value, 1, error);
}

/* lf.items.container_z(id) -> number */
static gboolean
host_items_container_z(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return container_axis(user_data, "lf.items.container_z", n_args, args, return_value, 2, error);
}

/* lf.items.open(id) -> true; the loot window (LfSession::container-opened) */
static gboolean
host_items_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfLootSystem *loot;
	LfContainer *container;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.open", n_args, 1, 1, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.items.open", error);
	if (session == NULL)
		return FALSE;
	loot = require_loot(user_data, "lf.items.open", error);
	if (loot == NULL)
		return FALSE;
	container = require_container(loot, "lf.items.open", args, 0, error);
	if (container == NULL)
		return FALSE;
	lf_session_open_container(session, container);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.items.take(id, uid) -> true when the player took it */
static gboolean
host_items_take(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootSystem *loot;
	LfContainer *container;
	LfItem *item;
	guint64 uid;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.take", n_args, 2, 2, error))
		return FALSE;
	loot = require_loot(user_data, "lf.items.take", error);
	if (loot == NULL)
		return FALSE;
	container = require_container(loot, "lf.items.take", args, 0, error);
	if (container == NULL || !lf_script_require_load_id("lf.items.take", args, 1, &uid, error))
		return FALSE;
	item = lf_item_collection_find(lf_container_get_items(container), uid);
	lf_script_return_boolean(return_value,
	                         item != NULL && lf_loot_system_take(loot, container, item));
	return TRUE;
}

/* lf.items.take_all(id) -> stacks taken */
static gboolean
host_items_take_all(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootSystem *loot;
	LfContainer *container;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.take_all", n_args, 1, 1, error))
		return FALSE;
	loot = require_loot(user_data, "lf.items.take_all", error);
	if (loot == NULL)
		return FALSE;
	container = require_container(loot, "lf.items.take_all", args, 0, error);
	if (container == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_loot_system_take_all(loot, container));
	return TRUE;
}

/* lf.items.drop(uid) -> the new container's id at the player's feet, nil on failure */
static gboolean
host_items_drop(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfLootSystem *loot;
	LfContainer *container;
	LfEntity *player;
	LfItem *item;
	gfloat feet[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.items.drop", n_args, 1, 1, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.items.drop", error);
	if (session == NULL)
		return FALSE;
	player = require_player(user_data, "lf.items.drop", error);
	loot = player != NULL ? require_loot(user_data, "lf.items.drop", error) : NULL;
	if (loot == NULL)
		return FALSE;
	item = require_item(player, "lf.items.drop", args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	container = lf_loot_system_drop(loot, item, feet);
	if (container != NULL)
		lf_script_return_load_id(return_value, lf_container_get_load_id(container));
	return TRUE;
}

const LfHostFunction lf_script_api_items_functions[] = {
	{ "lf_items_count", host_items_count },
	{ "lf_items_name", host_items_name },
	{ "lf_items_uid", host_items_uid },
	{ "lf_items_gold", host_items_gold },
	{ "lf_items_equip", host_items_equip },
	{ "lf_items_unequip", host_items_unequip },
	{ "lf_items_equipped", host_items_equipped },
	{ "lf_items_containers", host_items_containers },
	{ "lf_items_container_id", host_items_container_id },
	{ "lf_items_container_items", host_items_container_items },
	{ "lf_items_container_x", host_items_container_x },
	{ "lf_items_container_y", host_items_container_y },
	{ "lf_items_container_z", host_items_container_z },
	{ "lf_items_open", host_items_open },
	{ "lf_items_take", host_items_take },
	{ "lf_items_take_all", host_items_take_all },
	{ "lf_items_drop", host_items_drop },
	/* M11 (U11.1): tiers and affixes (lf-script-api-gear.c) */
	LF_SCRIPT_GEAR_ITEMS_FUNCTIONS,
	{ NULL, NULL }
};
