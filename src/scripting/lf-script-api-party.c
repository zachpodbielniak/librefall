/*
 * lf-script-api-party.c - lf.party: the player's online party or raid
 *                         group
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  Scripts read the group the server last described
 * (members, leader, rule, vitals, rolls, invitations) and send the same
 * commands as the slash commands; every decision stays the server's.
 * Without the "online" feature, or offline, reads answer "nothing" and
 * commands FALSE.  See docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "online/lf-feature-online-private.h"

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the feature client's group view, NULL when the feature is off */
static LfOnlineParty *
party_of(gpointer user_data)
{
	LfScriptApi *self;
	LfOnlineClient *client;

	self = LF_SCRIPT_API(user_data);
	if (self->session == NULL)
		return NULL;
	client = (LfOnlineClient *)g_object_get_data(G_OBJECT(self->session),
	                                             LF_FEATURE_ONLINE_CLIENT_KEY);
	return client != NULL ? lf_online_party_get_for_client(client) : NULL;
}

/* an optional string argument at @index ("" when absent) */
static const gchar *
optional_string(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          index,
	GError       **error
){
	if (n_args <= index)
		return "";
	return lf_script_require_string(name, args, index, error);
}

HOST(host_party_in_group)
{
	LfOnlineParty *party;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.in_group", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	lf_script_return_boolean(return_value, party != NULL && lf_online_party_in_group(party));
	return TRUE;
}

HOST(host_party_kind)
{
	LfOnlineParty *party;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.kind", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	lf_script_return_string(return_value, party != NULL && lf_online_party_in_group(party)
	                        ? lf_enum_to_nick(LF_TYPE_PARTY_KIND, (gint)lf_online_party_get_kind(party))
	                        : "");
	return TRUE;
}

HOST(host_party_leader)
{
	LfOnlineParty *party;
	const gchar *leader;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.leader", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	leader = party != NULL ? lf_online_party_get_leader(party) : NULL;
	lf_script_return_string(return_value, leader != NULL ? leader : "");
	return TRUE;
}

HOST(host_party_is_leader)
{
	LfOnlineParty *party;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.is_leader", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	lf_script_return_boolean(return_value, party != NULL && lf_online_party_is_leader(party));
	return TRUE;
}

/* lf.party.members() -> "account,account,..." in the group's order */
HOST(host_party_members)
{
	g_autoptr(GPtrArray) members = NULL;
	g_autoptr(GString) text = NULL;
	LfOnlineParty *party;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.members", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	text = g_string_new(NULL);
	if (party != NULL)
		members = lf_online_party_get_members(party);
	for (i = 0; members != NULL && i < members->len; i++) {
		if (i > 0)
			g_string_append_c(text, ',');
		g_string_append(text, ((LfPartyMember *)g_ptr_array_index(members, i))->account);
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.party.member(account, field) -> a field of a member, nil for none */
HOST(host_party_member)
{
	LfOnlineParty *party;
	LfPartyMember *m;
	const gchar *account;
	const gchar *field;

	(void)scripting;
	if (!lf_script_check_arity("lf.party.member", n_args, 2, 2, error))
		return FALSE;
	account = lf_script_require_string("lf.party.member", args, 0, error);
	field = account != NULL ? lf_script_require_string("lf.party.member", args, 1, error) : NULL;
	if (field == NULL)
		return FALSE;
	party = party_of(user_data);
	m = party != NULL ? lf_online_party_get_member(party, account) : NULL;
	if (m == NULL)
		return TRUE;
	if (g_strcmp0(field, "name") == 0)
		lf_script_return_string(return_value, m->display_name);
	else if (g_strcmp0(field, "room") == 0)
		lf_script_return_string(return_value, m->room);
	else if (g_strcmp0(field, "zone") == 0) {
		g_autofree gchar *zone = lf_party_frames_describe_zone(m, NULL);

		lf_script_return_string(return_value, zone);
	}
	else if (g_strcmp0(field, "ready") == 0)
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_PARTY_READY, (gint)m->ready));
	else if (g_strcmp0(field, "online") == 0)
		lf_script_return_boolean(return_value, m->online);
	else if (g_strcmp0(field, "health") == 0)
		lf_script_return_int(return_value, m->health);
	else if (g_strcmp0(field, "max-health") == 0)
		lf_script_return_int(return_value, m->max_health);
	else if (g_strcmp0(field, "magicka") == 0)
		lf_script_return_int(return_value, m->magicka);
	else if (g_strcmp0(field, "max-magicka") == 0)
		lf_script_return_int(return_value, m->max_magicka);
	else if (g_strcmp0(field, "fatigue") == 0)
		lf_script_return_int(return_value, m->fatigue);
	else if (g_strcmp0(field, "max-fatigue") == 0)
		lf_script_return_int(return_value, m->max_fatigue);
	else if (g_strcmp0(field, "level") == 0)
		lf_script_return_int(return_value, m->level);
	else if (g_strcmp0(field, "subgroup") == 0)
		lf_script_return_int(return_value, m->subgroup);
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.party.member: unknown field \"%s\"", field);
		return FALSE;
	}
	return TRUE;
}

HOST(host_party_loot_rule)
{
	LfOnlineParty *party;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.loot_rule", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_PARTY_LOOT_RULE,
	                        party != NULL ? (gint)lf_online_party_get_loot_rule(party)
	                                      : LF_PARTY_LOOT_FREE_FOR_ALL));
	return TRUE;
}

HOST(host_party_ready_check)
{
	LfOnlineParty *party;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.ready_check", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	lf_script_return_int(return_value, party != NULL ? lf_online_party_get_ready_check(party) : 0);
	return TRUE;
}

/* lf.party.invites() -> "inviter,inviter,..." the latest first */
HOST(host_party_invites)
{
	g_auto(GStrv) invites = NULL;
	g_autofree gchar *text = NULL;
	LfOnlineParty *party;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.invites", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	if (party != NULL)
		invites = lf_online_party_get_invites(party);
	text = invites != NULL ? g_strjoinv(",", invites) : g_strdup("");
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.party.rolls() -> "id,id,..." the open rolls, oldest first */
HOST(host_party_rolls)
{
	g_autoptr(GArray) rolls = NULL;
	g_autoptr(GString) text = NULL;
	LfOnlineParty *party;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.rolls", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	text = g_string_new(NULL);
	if (party != NULL)
		rolls = lf_online_party_get_rolls(party);
	for (i = 0; rolls != NULL && i < rolls->len; i++)
		g_string_append_printf(text, "%s%u", i > 0 ? "," : "", g_array_index(rolls, guint, i));
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

HOST(host_party_target)
{
	LfOnlineParty *party;
	const gchar *target;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.target", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	target = party != NULL ? lf_online_party_get_target(party) : NULL;
	lf_script_return_string(return_value, target != NULL ? target : "");
	return TRUE;
}

/* lf.party.set_target([account]) -> whether the target is now set */
HOST(host_party_set_target)
{
	LfOnlineParty *party;
	const gchar *account;

	(void)scripting;
	if (!lf_script_check_arity("lf.party.set_target", n_args, 0, 1, error))
		return FALSE;
	account = optional_string("lf.party.set_target", n_args, args, 0, error);
	if (account == NULL)
		return FALSE;
	party = party_of(user_data);
	lf_script_return_boolean(return_value, party != NULL &&
	                         lf_online_party_set_target(party, account[0] != '\0' ? account : NULL));
	return TRUE;
}

/* lf.party.command(name, [target], [text], [number]) -> sent */
HOST(host_party_command)
{
	LfOnlineParty *party;
	const gchar *command;
	const gchar *target;
	const gchar *text;
	gdouble number;
	gint value;

	(void)scripting;
	if (!lf_script_check_arity("lf.party.command", n_args, 1, 4, error))
		return FALSE;
	command = lf_script_require_string("lf.party.command", args, 0, error);
	if (command == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_PARTY_COMMAND, command, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.party.command: unknown command \"%s\"", command);
		return FALSE;
	}
	target = optional_string("lf.party.command", n_args, args, 1, error);
	text = target != NULL ? optional_string("lf.party.command", n_args, args, 2, error) : NULL;
	if (text == NULL)
		return FALSE;
	number = 0.0;
	if (n_args > 3 && !lf_script_require_number("lf.party.command", args, 3, &number, error))
		return FALSE;
	if (number < 0.0 || number > (gdouble)G_MAXUINT32) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "lf.party.command: the number is out of range");
		return FALSE;
	}
	party = party_of(user_data);
	lf_script_return_boolean(return_value, party != NULL &&
	                         lf_online_party_send(party, (LfPartyCommand)value, target, text,
	                                              (guint)number));
	return TRUE;
}

/* lf.party.invite(name) -> sent */
HOST(host_party_invite)
{
	LfOnlineParty *party;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.party.invite", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.party.invite", args, 0, error);
	if (name == NULL)
		return FALSE;
	party = party_of(user_data);
	lf_script_return_boolean(return_value, party != NULL && lf_online_party_invite(party, name));
	return TRUE;
}

/* lf.party.answer(accept, [inviter]) -> sent */
HOST(host_party_answer)
{
	LfOnlineParty *party;
	const gchar *inviter;

	(void)scripting;
	if (!lf_script_check_arity("lf.party.answer", n_args, 1, 2, error))
		return FALSE;
	inviter = optional_string("lf.party.answer", n_args, args, 1, error);
	if (inviter == NULL)
		return FALSE;
	party = party_of(user_data);
	lf_script_return_boolean(return_value, party != NULL &&
	                         lf_online_party_answer_invite(party, inviter[0] != '\0' ? inviter : NULL,
	                                                       lf_script_value_is_truthy(&args[0])));
	return TRUE;
}

/* lf.party.roll(choice, [id]) -> sent */
HOST(host_party_roll)
{
	LfOnlineParty *party;
	const gchar *choice;
	gdouble id;
	gint value;

	(void)scripting;
	if (!lf_script_check_arity("lf.party.roll", n_args, 1, 2, error))
		return FALSE;
	choice = lf_script_require_string("lf.party.roll", args, 0, error);
	if (choice == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_PARTY_ROLL_CHOICE, choice, &value) || value > LF_PARTY_ROLL_NEED) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "lf.party.roll: need, greed or pass");
		return FALSE;
	}
	id = 0.0;
	if (n_args > 1 && !lf_script_require_number("lf.party.roll", args, 1, &id, error))
		return FALSE;
	party = party_of(user_data);
	lf_script_return_boolean(return_value, party != NULL && id >= 0.0 && id <= (gdouble)G_MAXUINT32 &&
	                         lf_online_party_roll(party, (guint)id, (LfPartyRollChoice)value));
	return TRUE;
}

/* lf.party.frames() -> how many party frames the HUD shows */
HOST(host_party_frames)
{
	g_autoptr(GArray) frames = NULL;
	LfOnlineParty *party;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.party.frames", n_args, 0, 0, error))
		return FALSE;
	party = party_of(user_data);
	if (party != NULL)
		frames = lf_party_frames_layout(party, 1280, 720);
	lf_script_return_int(return_value, frames != NULL ? (gint64)frames->len : 0);
	return TRUE;
}

const LfHostFunction lf_script_api_party_functions[] = {
	{ "lf_party_in_group", host_party_in_group },
	{ "lf_party_kind", host_party_kind },
	{ "lf_party_leader", host_party_leader },
	{ "lf_party_is_leader", host_party_is_leader },
	{ "lf_party_members", host_party_members },
	{ "lf_party_member", host_party_member },
	{ "lf_party_loot_rule", host_party_loot_rule },
	{ "lf_party_ready_check", host_party_ready_check },
	{ "lf_party_invites", host_party_invites },
	{ "lf_party_rolls", host_party_rolls },
	{ "lf_party_target", host_party_target },
	{ "lf_party_set_target", host_party_set_target },
	{ "lf_party_command", host_party_command },
	{ "lf_party_invite", host_party_invite },
	{ "lf_party_answer", host_party_answer },
	{ "lf_party_roll", host_party_roll },
	{ "lf_party_frames", host_party_frames },
	{ NULL, NULL }
};
