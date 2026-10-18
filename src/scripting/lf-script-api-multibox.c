/*
 * lf-script-api-multibox.c - lf.multibox: /follow, /assist, /target and
 *                            the local key broadcast
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  Scripts drive the same multiboxing as the slash
 * commands (see lf-multibox.h).  Without the "online" feature (no
 * #LfMultibox on the session) reads answer "nothing" and actions FALSE;
 * an action that is refused returns FALSE and logs why at debug level.
 * See docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

static LfMultibox *
multibox_of(gpointer user_data)
{
	LfScriptApi *self;

	self = LF_SCRIPT_API(user_data);
	return self->session != NULL ? lf_multibox_get_for_session(self->session) : NULL;
}

/* an optional name at 0 (NULL when absent or "") */
static gboolean
optional_name(
	const gchar   *function,
	guint          n_args,
	const GValue  *args,
	const gchar  **out,
	GError       **error
){
	*out = NULL;
	if (n_args == 0)
		return TRUE;
	*out = lf_script_require_string(function, args, 0, error);
	return *out != NULL;
}

static void
note_refusal(
	const gchar *function,
	GError      *refused
){
	if (refused != NULL)
		g_debug("%s: %s", function, refused->message);
}

/* lf.multibox.follow([name]) -> true when following */
HOST(host_multibox_follow)
{
	g_autoptr(GError) refused = NULL;
	LfMultibox *multibox;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.multibox.follow", n_args, 0, 1, error) ||
	    !optional_name("lf.multibox.follow", n_args, args, &name, error))
		return FALSE;
	multibox = multibox_of(user_data);
	lf_script_return_boolean(return_value, multibox != NULL && lf_multibox_follow(multibox, name, &refused));
	note_refusal("lf.multibox.follow", refused);
	return TRUE;
}

/* lf.multibox.stop_follow() */
HOST(host_multibox_stop_follow)
{
	LfMultibox *multibox;

	(void)scripting;
	(void)args;
	(void)return_value;
	if (!lf_script_check_arity("lf.multibox.stop_follow", n_args, 0, 0, error))
		return FALSE;
	multibox = multibox_of(user_data);
	if (multibox != NULL)
		lf_multibox_stop_follow(multibox, "stopped");
	return TRUE;
}

/* lf.multibox.following() -> the account followed, "" for none */
HOST(host_multibox_following)
{
	LfMultibox *multibox;
	const gchar *account;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.multibox.following", n_args, 0, 0, error))
		return FALSE;
	multibox = multibox_of(user_data);
	account = multibox != NULL ? lf_multibox_get_following(multibox) : NULL;
	lf_script_return_string(return_value, account != NULL ? account : "");
	return TRUE;
}

/* lf.multibox.assist([name]) -> true when a target was set */
HOST(host_multibox_assist)
{
	g_autoptr(GError) refused = NULL;
	LfMultibox *multibox;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.multibox.assist", n_args, 0, 1, error) ||
	    !optional_name("lf.multibox.assist", n_args, args, &name, error))
		return FALSE;
	multibox = multibox_of(user_data);
	lf_script_return_boolean(return_value, multibox != NULL && lf_multibox_assist(multibox, name, &refused));
	note_refusal("lf.multibox.assist", refused);
	return TRUE;
}

/* lf.multibox.target(name) -> true when a member or an entity was targeted */
HOST(host_multibox_target)
{
	g_autoptr(GError) refused = NULL;
	LfMultibox *multibox;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.multibox.target", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.multibox.target", args, 0, error);
	if (name == NULL)
		return FALSE;
	multibox = multibox_of(user_data);
	lf_script_return_boolean(return_value, multibox != NULL && lf_multibox_target(multibox, name, &refused));
	note_refusal("lf.multibox.target", refused);
	return TRUE;
}

/* lf.multibox.member_target(account) -> "foe:Name", "member:account",
 * "none", or "" when the member told nothing */
HOST(host_multibox_member_target)
{
	g_autofree gchar *text = NULL;
	LfMultiboxTargetKind kind;
	LfMultibox *multibox;
	const gchar *account;
	const gchar *name;
	const gchar *target;

	(void)scripting;
	if (!lf_script_check_arity("lf.multibox.member_target", n_args, 1, 1, error))
		return FALSE;
	account = lf_script_require_string("lf.multibox.member_target", args, 0, error);
	if (account == NULL)
		return FALSE;
	multibox = multibox_of(user_data);
	if (multibox == NULL ||
	    !lf_multibox_get_member_target(multibox, account, &kind, &name, &target, NULL, NULL)) {
		lf_script_return_string(return_value, "");
		return TRUE;
	}
	if (kind == LF_MULTIBOX_TARGET_FOE)
		text = g_strconcat("foe:", name, NULL);
	else if (kind == LF_MULTIBOX_TARGET_MEMBER)
		text = g_strconcat("member:", target, NULL);
	else
		text = g_strdup("none");
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.multibox.role() -> "leader", "member", "" without a broadcast group */
HOST(host_multibox_role)
{
	LfMultibox *multibox;
	LfMultiboxLink *link;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.multibox.role", n_args, 0, 0, error))
		return FALSE;
	multibox = multibox_of(user_data);
	link = multibox != NULL ? lf_multibox_get_link(multibox) : NULL;
	lf_script_return_string(return_value, link != NULL
	                        ? lf_enum_to_nick(LF_TYPE_MULTIBOX_ROLE, (gint)lf_multibox_link_get_role(link))
	                        : "");
	return TRUE;
}

/* lf.multibox.peers() -> a leader's authenticated clients */
HOST(host_multibox_peers)
{
	LfMultibox *multibox;
	LfMultiboxLink *link;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.multibox.peers", n_args, 0, 0, error))
		return FALSE;
	multibox = multibox_of(user_data);
	link = multibox != NULL ? lf_multibox_get_link(multibox) : NULL;
	lf_script_return_int(return_value, link != NULL ? (gint64)lf_multibox_link_get_peer_count(link) : 0);
	return TRUE;
}

/* lf.multibox.connected() -> a member's link to its leader is up (a
 * leader: it listens) */
HOST(host_multibox_connected)
{
	LfMultibox *multibox;
	LfMultiboxLink *link;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.multibox.connected", n_args, 0, 0, error))
		return FALSE;
	multibox = multibox_of(user_data);
	link = multibox != NULL ? lf_multibox_get_link(multibox) : NULL;
	lf_script_return_boolean(return_value, link != NULL && lf_multibox_link_is_connected(link));
	return TRUE;
}

/* lf.multibox.broadcasting([on]) -> whether a leader's presses go out
 * (after setting it) */
HOST(host_multibox_broadcasting)
{
	LfMultibox *multibox;

	(void)scripting;
	if (!lf_script_check_arity("lf.multibox.broadcasting", n_args, 0, 1, error))
		return FALSE;
	multibox = multibox_of(user_data);
	if (n_args == 1) {
		if (!G_VALUE_HOLDS_BOOLEAN(&args[0])) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    "lf.multibox.broadcasting: argument 1 must be a boolean");
			return FALSE;
		}
		if (multibox != NULL)
			lf_multibox_set_broadcasting(multibox, g_value_get_boolean(&args[0]));
	}
	lf_script_return_boolean(return_value, multibox != NULL && lf_multibox_get_broadcasting(multibox));
	return TRUE;
}

/* lf.multibox.invite() -> invitations sent to the broadcast group's clients */
HOST(host_multibox_invite)
{
	LfMultibox *multibox;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.multibox.invite", n_args, 0, 0, error))
		return FALSE;
	multibox = multibox_of(user_data);
	lf_script_return_int(return_value, multibox != NULL ? (gint64)lf_multibox_invite_peers(multibox) : 0);
	return TRUE;
}

const LfHostFunction lf_script_api_multibox_functions[] = {
	{ "lf_multibox_follow", host_multibox_follow },
	{ "lf_multibox_stop_follow", host_multibox_stop_follow },
	{ "lf_multibox_following", host_multibox_following },
	{ "lf_multibox_assist", host_multibox_assist },
	{ "lf_multibox_target", host_multibox_target },
	{ "lf_multibox_member_target", host_multibox_member_target },
	{ "lf_multibox_role", host_multibox_role },
	{ "lf_multibox_peers", host_multibox_peers },
	{ "lf_multibox_connected", host_multibox_connected },
	{ "lf_multibox_broadcasting", host_multibox_broadcasting },
	{ "lf_multibox_invite", host_multibox_invite },
	{ NULL, NULL }
};
