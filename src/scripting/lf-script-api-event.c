/*
 * lf-script-api-event.c - lf.event_* and lf.location_info
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API.  Host functions receive the
 * LfScriptApi as user data; shared helpers and the module table live in
 * lf-script-api-private.h.  Moved out of lf-script-api.c in M2 (U2.0)
 * without behaviour change.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* lf.event_hook() -> the running event's hook nick */
static gboolean
host_event_hook(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.event_hook", n_args, 0, 0, error))
		return FALSE;
	event = lf_script_require_current_event("lf.event_hook", error);
	if (event == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_static_string(return_value,
		lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)lf_hook_event_get_point(event)));
	return TRUE;
}

/* lf.event_get(key) -> the field's value or nil */
static gboolean
host_event_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *key;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.event_get", n_args, 1, 1, error))
		return FALSE;
	event = lf_script_require_current_event("lf.event_get", error);
	key = event != NULL ? lf_script_require_string("lf.event_get", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	lf_script_field_get(event, key, return_value);
	return TRUE;
}

/* lf.event_has(key) -> whether the field is set */
static gboolean
host_event_has(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *key;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.event_has", n_args, 1, 1, error))
		return FALSE;
	event = lf_script_require_current_event("lf.event_has", error);
	key = event != NULL ? lf_script_require_string("lf.event_has", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, lf_hook_event_has_field(event, key));
	return TRUE;
}

/* lf.event_set(key [, value]) -> sets (or with no value removes) a field */
static gboolean
host_event_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *key;

	(void)scripting;
	(void)return_value;
	(void)user_data;
	if (!lf_script_check_arity("lf.event_set", n_args, 1, 2, error))
		return FALSE;
	event = lf_script_require_current_event("lf.event_set", error);
	key = event != NULL ? lf_script_require_string("lf.event_set", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	if (n_args == 1) {
		lf_hook_event_set_string(event, key, NULL);
		return TRUE;
	}
	return lf_script_field_set(event, key, &args[1], error);
}

/* lf.event_fields() -> "a,b,c" */
static gboolean
host_event_fields(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.event_fields", n_args, 0, 0, error))
		return FALSE;
	event = lf_script_require_current_event("lf.event_fields", error);
	if (event == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, lf_script_fields_join(event));
	return TRUE;
}

/* lf.event_vote("allow" | "deny" | "no-opinion") */
static gboolean
host_event_vote(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *nick;

	(void)scripting;
	(void)return_value;
	(void)user_data;
	if (!lf_script_check_arity("lf.event_vote", n_args, 1, 1, error))
		return FALSE;
	event = lf_script_require_current_event("lf.event_vote", error);
	nick = event != NULL ? lf_script_require_string("lf.event_vote", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;

	return lf_script_vote_nick(event, nick, error);
}

/*
 * lf.location_info([field]) -> a field of the last location-enter or
 * dungeon-enter event ("location-name" by default; also "region-name" and
 * "hook"), or nil before the first one.
 */
static gboolean
host_location_info(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *field;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.location_info", n_args, 0, 1, error))
		return FALSE;

	field = "location-name";
	if (n_args == 1) {
		field = lf_script_require_string("lf.location_info", args, 0, error);
		if (field == NULL)
			return FALSE;
	}
	if (self->last_location == NULL)
		return TRUE;

	if (g_strcmp0(field, "hook") == 0) {
		g_value_init(return_value, G_TYPE_STRING);
		g_value_set_static_string(return_value,
			lf_enum_to_nick(LF_TYPE_HOOK_POINT,
			                (gint)lf_hook_event_get_point(self->last_location)));
		return TRUE;
	}
	lf_script_field_get(self->last_location, field, return_value);
	return TRUE;
}

const LfHostFunction lf_script_api_event_functions[] = {
	{ "lf_event_hook", host_event_hook },
	{ "lf_event_get", host_event_get },
	{ "lf_event_has", host_event_has },
	{ "lf_event_set", host_event_set },
	{ "lf_event_fields", host_event_fields },
	{ "lf_event_vote", host_event_vote },
	{ "lf_location_info", host_location_info },
	{ NULL, NULL }
};
