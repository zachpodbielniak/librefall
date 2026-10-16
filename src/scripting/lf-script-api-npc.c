/*
 * lf-script-api-npc.c - lf.npc.*: the people of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.3 (m6-npcs) owns it and adds
 * functions as its subsystem grows.  Until U6.3 (m6-npcs) lands, the C
 * functions are contract stubs (empty answers, or
 * LF_ERROR_NOT_IMPLEMENTED raised as script errors).
 *
 *   count() -> int                   people in the active space
 *   id(index) -> string | nil        a person's load id (0 based)
 *   name(load_id) -> string | nil    a person's name
 *   service(load_id) -> string       LfNpcService nick of a person
 *   click(load_id) -> bool           clicks a person as the player would
 *                                    (talk mode)
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"

static gboolean
host_npc_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.npc.count", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_npc_manager_get_count(lf_session_get_npcs(session)));
	return TRUE;
}

static gboolean
host_npc_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	gint index;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.id", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.npc.id", args, 0, &index, error))
		return FALSE;
	npc = index >= 0 ? lf_npc_manager_get_npc(lf_session_get_npcs(session), (guint)index) : NULL;
	if (npc != NULL)
		lf_script_return_load_id(return_value, lf_npc_get_load_id(npc));
	return TRUE;
}

static gboolean
host_npc_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	guint64 load_id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.name", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_require_load_id("lf.npc.name", args, 0, &load_id, error))
		return FALSE;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc != NULL && lf_npc_get_name(npc) != NULL)
		lf_script_return_string(return_value, lf_npc_get_name(npc));
	return TRUE;
}

static gboolean
host_npc_service(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	guint64 load_id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.service", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_require_load_id("lf.npc.service", args, 0, &load_id, error))
		return FALSE;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.npc.service: no such person");
		return FALSE;
	}
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_NPC_SERVICE, (gint)lf_npc_get_service(npc)));
	return TRUE;
}

static gboolean
host_npc_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	guint64 load_id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.click", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_require_load_id("lf.npc.click", args, 0, &load_id, error))
		return FALSE;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.npc.click: no such person");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_npc_manager_click(lf_session_get_npcs(session), session, npc, LF_ACTIVATION_MODE_TALK, error));
	return error == NULL || *error == NULL;
}

const LfHostFunction lf_script_api_npc_functions[] = {
	{ "lf_npc_count", host_npc_count },
	{ "lf_npc_id", host_npc_id },
	{ "lf_npc_name", host_npc_name },
	{ "lf_npc_service", host_npc_service },
	{ "lf_npc_click", host_npc_click },
	{ NULL, NULL }
};
