/*
 * lf-script-api-online.c - lf.online: the online feature's state and
 *                          window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Scripts see whether the game is online, where, as
 * whom, and can open and click the online window (window tests).  The
 * client belongs to the "online" feature; without it every function
 * reports "disabled" or FALSE.  Credentials never pass through scripts.
 * See docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "online/lf-feature-online-private.h"

/* the feature's client, NULL when the feature is off */
static LfOnlineClient *
online_client(LfScriptApi *self)
{
	if (self->session == NULL)
		return NULL;
	return (LfOnlineClient *)g_object_get_data(G_OBJECT(self->session),
	                                           LF_FEATURE_ONLINE_CLIENT_KEY);
}

static LfUiManager *
online_ui(LfScriptApi *self)
{
	return self->game != NULL ? lf_game_get_ui(self->game) : NULL;
}

/* lf.online.state() -> "disabled" | "offline" | "connecting" | ... */
static gboolean
host_online_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineClient *client;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.state", n_args, 0, 0, error))
		return FALSE;
	client = online_client(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, client != NULL
	                   ? lf_enum_to_nick(LF_TYPE_ONLINE_STATE, (gint)lf_online_client_get_state(client))
	                   : "disabled");
	return TRUE;
}

/* lf.online.status() -> the text the window and the HUD show */
static gboolean
host_online_status(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.status", n_args, 0, 0, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, lf_ui_online_window_describe(online_client(self), self->config));
	return TRUE;
}

/* lf.online.realm() -> the realm's name, or "" when not online */
static gboolean
host_online_realm(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineClient *client;
	const gchar *realm;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.realm", n_args, 0, 0, error))
		return FALSE;
	client = online_client(LF_SCRIPT_API(user_data));
	realm = client != NULL && lf_online_client_get_state(client) == LF_ONLINE_STATE_ONLINE
	        ? lf_online_client_get_realm_name(client) : NULL;
	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, realm != NULL ? realm : "");
	return TRUE;
}

/* lf.online.near() -> how many replicated entities are near the player */
static gboolean
host_online_near(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GArray) ids = NULL;
	LfOnlineClient *client;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.near", n_args, 0, 0, error))
		return FALSE;
	client = online_client(LF_SCRIPT_API(user_data));
	if (client != NULL)
		ids = lf_online_client_list_entities(client);
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, ids != NULL ? (gint64)ids->len : 0);
	return TRUE;
}

/* lf.online.open_window() -> whether the online window opened */
static gboolean
host_online_open_window(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.open_window", n_args, 0, 0, error))
		return FALSE;
	ui = online_ui(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, ui != NULL && lf_ui_online_window_open(ui));
	return TRUE;
}

/* lf.online.click(part) -> whether a shown button of the window was clicked */
static gboolean
host_online_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *part;

	(void)scripting;
	if (!lf_script_check_arity("lf.online.click", n_args, 1, 1, error))
		return FALSE;
	part = lf_script_require_string("lf.online.click", args, 0, error);
	if (part == NULL)
		return FALSE;
	ui = online_ui(LF_SCRIPT_API(user_data));
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, ui != NULL && lf_ui_online_window_click(ui, part));
	return TRUE;
}

/* M19: lf.online.raids() -> how many raids of the realm stand (its raid-site news) */
static gboolean
host_online_raids(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) raids = NULL;
	LfScriptApi *self;
	LfOnlineWorld *world;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.raids", n_args, 0, 0, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	world = self->session != NULL ? lf_online_world_get_for_session(self->session) : NULL;
	if (world != NULL)
		raids = lf_online_world_list_raids(world);
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, raids != NULL ? (gint64)raids->len : 0);
	return TRUE;
}

/*
 * M19: lf.online.raid_mark() -> "x,y,z,what" (engine space; what is the
 * raid's kind, or "sigil" in a gate's plane) where the compass points,
 * or nil when no raid stands where the player is
 */
static gboolean
host_online_raid_mark(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfRaid) raid = NULL;
	LfScriptApi *self;
	LfOnlineWorld *world;
	gboolean sigil;
	gfloat at[3];

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.online.raid_mark", n_args, 0, 0, error))
		return FALSE;
	self = LF_SCRIPT_API(user_data);
	world = self->session != NULL ? lf_online_world_get_for_session(self->session) : NULL;
	if (world == NULL || !lf_online_world_get_raid_mark(world, self->session, &sigil, at, &raid))
		return TRUE;
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value,
	                    g_strdup_printf("%.2f,%.2f,%.2f,%s", (gdouble)at[0], (gdouble)at[1], (gdouble)at[2],
	                                    sigil ? "sigil"
	                                          : raid != NULL ? lf_enum_to_nick(LF_TYPE_RAID_KIND, (gint)raid->kind)
	                                                         : "raid"));
	return TRUE;
}

const LfHostFunction lf_script_api_online_functions[] = {
	{ "lf_online_state", host_online_state },
	{ "lf_online_status", host_online_status },
	{ "lf_online_realm", host_online_realm },
	{ "lf_online_near", host_online_near },
	{ "lf_online_open_window", host_online_open_window },
	{ "lf_online_click", host_online_click },
	{ "lf_online_raids", host_online_raids },
	{ "lf_online_raid_mark", host_online_raid_mark },
	{ NULL, NULL }
};
