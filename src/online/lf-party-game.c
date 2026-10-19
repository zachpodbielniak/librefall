/*
 * lf-party-game.c - the game's side of the player's online group
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  The online feature makes one of these for its client.
 * Per session (a new game or a load makes a new one) it attaches:
 *
 *   - the slash commands (/invite, /accept, /decline, /leave, /kick,
 *     /promote, /raid, /subgroup, /lootrule, /ready, /readycheck,
 *     /lootroll, /assign) on the session's macro runner;
 *   - the map source "online-party": a pin per member;
 *   - entity-died: the player's kills go to the server (kill credit for
 *     the members near) and, under a loot rule other than free-for-all,
 *     the body's items go to the group's rule instead of staying in it;
 *   - the Portal Stone's "travelled": the members near may follow
 *     (/portal) to the same map pixel for a minute (M10's solo stone,
 *     its party follow).
 *
 * Every frame it sends the player's vitals (when they changed, at most
 * four times a second).  From the server it takes: events and rolls (the
 * message line), awards (the item the player won joins the inventory),
 * kill credit (the quest world's shared kill, then the
 * party-kill-credit hook).  The frames are drawn on the HUD; with the
 * pointer free, a click on one targets its member.
 */

#include "librefall.h"
#include "online/lf-party-game-private.h"

#include <string.h>
#include <graylib.h>

/* vitals go out at most this often */
#define VITALS_INTERVAL_US (250 * G_TIME_SPAN_MILLISECOND)

/* the map source's name */
#define MAP_SOURCE "online-party"

struct _LfPartyGame {
	LfGame         *game;        /* borrowed: the game outlives its features */
	LfOnlineClient *client;      /* owned */
	LfOnlineParty  *party;       /* borrowed: the client's */
	LfSession      *session;     /* weak: the session attached to */
	LfHookBus      *hooks;       /* owned: the session's, while attached */
	guint           died_id;
	LfPortalStone  *stone;       /* weak: the session's */
	gulong          stone_id;
	gulong          event_id;
	gulong          roll_id;
	gulong          award_id;
	gulong          credit_id;
	GArray         *bodies;      /* guint64 load ids killed, to loot next frame */
	gint64          last_vitals;
	gboolean        commands;    /* the slash commands are on the session's runner */
};

/* ------------------------------------------------------------------ */
/* Slash commands                                                     */

/* the first word of @argument and the rest (both trimmed) */
static void
split_words(
	const gchar  *argument,
	gchar       **first,
	gchar       **rest
){
	g_autofree gchar *copy = NULL;
	gchar *space;

	copy = g_strstrip(g_strdup(argument != NULL ? argument : ""));
	space = strchr(copy, ' ');
	if (space == NULL) {
		*first = g_strdup(copy);
		*rest = g_strdup("");
		return;
	}
	*space = '\0';
	*first = g_strdup(copy);
	*rest = g_strstrip(g_strdup(space + 1));
}

static gboolean
not_online(GError **error)
{
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
	                    "you are not playing on a realm (features: online)");
	return FALSE;
}

static gboolean
need_name(
	const gchar  *command,
	const gchar  *argument,
	GError      **error
){
	if (argument[0] != '\0')
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/%s needs a name", command);
	return FALSE;
}

static gboolean
cmd_party(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	LfOnlineParty *party;
	g_autofree gchar *first = NULL;
	g_autofree gchar *rest = NULL;
	gboolean sent;

	(void)runner;
	party = LF_ONLINE_PARTY(user_data);
	if (lf_online_party_get_client(party) == NULL ||
	    lf_online_client_get_state(lf_online_party_get_client(party)) != LF_ONLINE_STATE_ONLINE)
		return not_online(error);
	split_words(argument, &first, &rest);
	sent = FALSE;

	if (g_strcmp0(command, "invite") == 0) {
		if (!need_name(command, argument, error))
			return FALSE;
		sent = lf_online_party_invite(party, g_strstrip((gchar *)argument));
	} else if (g_strcmp0(command, "accept") == 0 || g_strcmp0(command, "decline") == 0) {
		sent = lf_online_party_answer_invite(party, first[0] != '\0' ? first : NULL,
		                                     g_strcmp0(command, "accept") == 0);
	} else if (g_strcmp0(command, "leave") == 0) {
		sent = lf_online_party_send(party, LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0);
	} else if (g_strcmp0(command, "kick") == 0 || g_strcmp0(command, "promote") == 0) {
		if (!need_name(command, argument, error))
			return FALSE;
		sent = lf_online_party_send(party, g_strcmp0(command, "kick") == 0
		                                   ? LF_PARTY_COMMAND_KICK : LF_PARTY_COMMAND_PROMOTE,
		                            argument, NULL, 0);
	} else if (g_strcmp0(command, "raid") == 0) {
		/* "/raid" forms a raid group, "/raid party" goes back */
		sent = lf_online_party_send(party, g_ascii_strcasecmp(first, "party") == 0 ||
		                                   g_ascii_strcasecmp(first, "off") == 0
		                                   ? LF_PARTY_COMMAND_PARTY : LF_PARTY_COMMAND_RAID,
		                            NULL, NULL, 0);
	} else if (g_strcmp0(command, "subgroup") == 0) {
		guint64 number;

		/* "/subgroup Name N" */
		if (!g_ascii_string_to_unsigned(g_strrstr(argument, " ") != NULL
		                                ? g_strrstr(argument, " ") + 1 : "", 10, 1,
		                                LF_RAID_MAX_MEMBERS / LF_RAID_SUBGROUP_SIZE, &number, NULL)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    "/subgroup Name N: N from 1 to 8");
			return FALSE;
		}
		{
			g_autofree gchar *name = g_strndup(argument, (gsize)(g_strrstr(argument, " ") - argument));

			sent = lf_online_party_send(party, LF_PARTY_COMMAND_MOVE, g_strstrip(name), NULL,
			                            (guint)number);
		}
	} else if (g_strcmp0(command, "lootrule") == 0) {
		gint rule;
		gint tier;
		const gchar *master;
		const gchar *threshold;

		/* "/lootrule need-greed [tier]", "/lootrule master-looter [Name]" */
		if (!lf_enum_from_nick(LF_TYPE_PARTY_LOOT_RULE, first, &rule)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    "/lootrule free-for-all|round-robin|master-looter [Name]|need-greed [tier]");
			return FALSE;
		}
		master = "";
		threshold = "";
		if (rule == LF_PARTY_LOOT_MASTER_LOOTER)
			master = rest;
		else if (rest[0] != '\0' && lf_enum_from_nick(LF_TYPE_ITEM_TIER, rest, &tier))
			threshold = rest;
		sent = lf_online_party_send(party, LF_PARTY_COMMAND_LOOT_RULE, master, threshold,
		                            (guint)rule);
	} else if (g_strcmp0(command, "readycheck") == 0) {
		sent = lf_online_party_send(party, LF_PARTY_COMMAND_READY_CHECK, NULL, NULL, 0);
	} else if (g_strcmp0(command, "ready") == 0) {
		/* the leader starts a check; during one, "/ready" or "/ready no" answers */
		if (lf_online_party_get_ready_check(party) == 0 && lf_online_party_is_leader(party))
			sent = lf_online_party_send(party, LF_PARTY_COMMAND_READY_CHECK, NULL, NULL, 0);
		else
			sent = lf_online_party_send(party, LF_PARTY_COMMAND_READY, NULL, NULL,
			                            g_ascii_strcasecmp(first, "no") == 0 ? 0u : 1u);
	} else if (g_strcmp0(command, "lootroll") == 0) {
		gint choice;
		guint64 id;

		/* "/lootroll need|greed|pass [id]" */
		if (!lf_enum_from_nick(LF_TYPE_PARTY_ROLL_CHOICE, first, &choice) ||
		    choice > LF_PARTY_ROLL_NEED) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    "/lootroll need|greed|pass [roll]");
			return FALSE;
		}
		id = 0;
		if (rest[0] != '\0' && !g_ascii_string_to_unsigned(rest, 10, 1, G_MAXUINT32, &id, NULL)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/lootroll: a roll number");
			return FALSE;
		}
		sent = lf_online_party_roll(party, (guint)id, (LfPartyRollChoice)choice);
		if (!sent) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no roll is open");
			return FALSE;
		}
	} else if (g_strcmp0(command, "portal") == 0) {
		LfSession *session;
		LfWorld *world;
		const gchar *place;
		gint x;
		gint y;

		/* "/portal": follow the latest portal a member near opened */
		session = lf_macro_runner_get_session(runner);
		world = session != NULL ? lf_session_get_world(session) : NULL;
		if (!lf_online_party_get_portal(party, &x, &y, &place, NULL)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no portal is open to follow");
			return FALSE;
		}
		if (world == NULL)
			return not_online(error);
		if (!lf_world_teleport_map_pixel(world, x, y, LF_ARRIVAL_ORIGIN, error))
			return FALSE;
		if (lf_session_get_encounters(session) != NULL)
			lf_encounters_prevent_spawns(lf_session_get_encounters(session), session);
		{
			g_autofree gchar *line = NULL;

			line = g_strdup_printf(LF_TR("You follow the portal to %s."), place);
			lf_session_post_message(session, line);
		}
		lf_online_party_close_portal(party);
		return TRUE;
	} else if (g_strcmp0(command, "assign") == 0) {
		guint64 id;

		/* "/assign N Name" */
		if (!g_ascii_string_to_unsigned(first, 10, 1, G_MAXUINT32, &id, NULL) || rest[0] == '\0') {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/assign Roll Name");
			return FALSE;
		}
		sent = lf_online_party_send(party, LF_PARTY_COMMAND_ASSIGN, rest, NULL, (guint)id);
	}
	if (!sent)
		return not_online(error);
	return TRUE;
}

static const struct {
	const gchar *name;
	const gchar *help;
} commands[] = {
	{ "invite", "/invite Name - invite a player to your party (online)" },
	{ "accept", "/accept [Name] - join the party you were invited to" },
	{ "decline", "/decline [Name] - refuse an invitation" },
	{ "leave", "/leave - leave your party or raid group" },
	{ "kick", "/kick Name - remove a member (the leader)" },
	{ "promote", "/promote Name - make a member the leader (the leader)" },
	{ "raid", "/raid [party] - turn the party into a raid group, or back" },
	{ "subgroup", "/subgroup Name N - move a raid member to subgroup N (the leader)" },
	{ "lootrule", "/lootrule Rule [Name|tier] - the group's loot rule (the leader)" },
	{ "ready", "/ready [no] - start a ready check (the leader), or answer one" },
	{ "readycheck", "/readycheck - ask who is ready (the leader)" },
	{ "lootroll", "/lootroll need|greed|pass [N] - roll for an item" },
	{ "assign", "/assign N Name - give an item as master looter" },
	{ "portal", "/portal - follow a party member's Portal Stone portal" }
};

void
lf_party_game_register_commands(
	LfMacroRunner *runner,
	LfOnlineParty *party
){
	guint i;

	g_return_if_fail(LF_IS_MACRO_RUNNER(runner));
	g_return_if_fail(LF_IS_ONLINE_PARTY(party));

	/* a second registration replaces nothing: the first owner keeps it */
	lf_macro_runner_unregister_owner(runner, LF_PARTY_SLASH_OWNER);
	for (i = 0; i < G_N_ELEMENTS(commands); i++) {
		g_autoptr(GError) error = NULL;

		if (!lf_macro_runner_register_command(runner, commands[i].name, commands[i].help,
		                                      LF_PARTY_SLASH_OWNER, cmd_party,
		                                      g_object_ref(party), g_object_unref, &error))
			g_debug("online party: /%s: %s", commands[i].name, error->message);
	}
}

/* ------------------------------------------------------------------ */
/* Server messages to the player                                      */

static LfSession *
current_session(LfPartyGame *self)
{
	return self->session;
}

static void
on_event(
	LfOnlineParty *party,
	gint           kind,
	const gchar   *account,
	const gchar   *name,
	const gchar   *text,
	guint          number,
	gpointer       user_data
){
	LfPartyGame *self;
	LfSession *session;
	g_autofree gchar *line = NULL;

	(void)party;
	(void)account;
	self = (LfPartyGame *)user_data;
	session = current_session(self);
	if (session == NULL)
		return;
	switch ((LfPartyEventKind)kind) {
	case LF_PARTY_EVENT_INVITED:
		line = g_strdup_printf(LF_TR("%s invites you to a party: /accept or /decline"), name);
		break;
	case LF_PARTY_EVENT_DECLINED:
		line = g_strdup_printf(LF_TR("%s declines your invitation."), name);
		break;
	case LF_PARTY_EVENT_LAPSED:
		line = g_strdup_printf(LF_TR("The invitation with %s lapsed."), name);
		break;
	case LF_PARTY_EVENT_JOINED:
		line = g_strdup_printf(LF_TR("%s joins the party."), name);
		break;
	case LF_PARTY_EVENT_LEFT:
		line = g_strdup_printf(LF_TR("%s leaves the party."), name);
		break;
	case LF_PARTY_EVENT_KICKED:
		line = g_strdup_printf(LF_TR("%s is removed from the party."), name);
		break;
	case LF_PARTY_EVENT_PROMOTED:
		line = g_strdup_printf(LF_TR("%s leads the party now."), name);
		break;
	case LF_PARTY_EVENT_DISBANDED:
		line = g_strdup(LF_TR("The party is disbanded."));
		break;
	case LF_PARTY_EVENT_RAID:
		line = g_strdup(LF_TR("The party is a raid group now."));
		break;
	case LF_PARTY_EVENT_PARTY:
		line = g_strdup(LF_TR("The raid group is a party again."));
		break;
	case LF_PARTY_EVENT_MOVED:
		line = g_strdup_printf(LF_TR("%s moves to subgroup %u."), name, number);
		break;
	case LF_PARTY_EVENT_LOOT_RULE:
		line = g_strdup_printf(LF_TR("Loot rule: %s."), text);
		break;
	case LF_PARTY_EVENT_READY_CHECK:
		line = g_strdup_printf(LF_TR("%s asks: ready? /ready or /ready no"), name);
		break;
	case LF_PARTY_EVENT_READY_DONE:
		line = text[0] != '\0'
		       ? g_strdup_printf(LF_TR("Ready check: %u ready; not ready: %s."), number, text)
		       : g_strdup_printf(LF_TR("Ready check: all %u ready."), number);
		break;
	case LF_PARTY_EVENT_REFUSED:
		line = g_strdup_printf(LF_TR("Party: %s."), text);
		break;
	case LF_PARTY_EVENT_ONLINE:
		line = g_strdup_printf(LF_TR("%s is back."), name);
		break;
	case LF_PARTY_EVENT_OFFLINE:
		line = g_strdup_printf(LF_TR("%s went offline."), name);
		break;
	case LF_PARTY_EVENT_PORTAL:
		line = g_strdup_printf(LF_TR("%s opens a portal to %s: /portal to follow"), name, text);
		break;
	default:
		return;
	}
	lf_session_post_message_for(session, line, 5.0);
}

static void
on_roll(
	LfOnlineParty *party,
	guint          roll,
	const gchar   *item,
	const gchar   *looter,
	gboolean       assign,
	gpointer       user_data
){
	LfPartyGame *self;
	LfSession *session;
	g_autofree gchar *line = NULL;

	(void)party;
	self = (LfPartyGame *)user_data;
	session = current_session(self);
	if (session == NULL)
		return;
	line = assign
	       ? g_strdup_printf(LF_TR("%s looted %s: /assign %u Name"), looter, item, roll)
	       : g_strdup_printf(LF_TR("Roll for %s: /lootroll need|greed|pass %u"), item, roll);
	lf_session_post_message_for(session, line, 8.0);
}

gboolean
lf_party_game_receive_item(
	LfSession  *session,
	GBytes     *state,
	GError    **error
){
	g_autoptr(GVariant) variant = NULL;
	g_autoptr(LfItem) item = NULL;
	LfPlayer *player;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	/* another player's bytes: checked in full before anything uses them */
	variant = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, state, FALSE));
	if (!g_variant_is_normal_form(variant)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the item is damaged");
		return FALSE;
	}
	item = lf_item_new_from_state(lf_session_get_item_templates(session), variant, error);
	if (item == NULL)
		return FALSE;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no player to take the item");
		return FALSE;
	}
	/*
	 * the uid in the state is another game's (or the realm's copy of
	 * this game's own item): a fresh one of this process, so it never
	 * collides with an item the player already holds
	 */
	{
		g_autoptr(LfItem) fresh = NULL;

		fresh = lf_item_new(lf_item_get_templates(item), lf_item_get_group(item),
		                    lf_item_get_group_index(item), NULL);
		if (fresh != NULL)
			lf_item_set_uid(item, lf_item_get_uid(fresh));
	}
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
	return TRUE;
}

static void
on_award(
	LfOnlineParty *party,
	guint          roll,
	const gchar   *item,
	const gchar   *winner,
	const gchar   *name,
	gint           choice,
	guint          value,
	GBytes        *state,
	gpointer       user_data
){
	LfPartyGame *self;
	LfSession *session;
	g_autofree gchar *line = NULL;
	gboolean mine;

	(void)roll;
	self = (LfPartyGame *)user_data;
	session = current_session(self);
	if (session == NULL)
		return;
	mine = lf_online_party_get_client(party) != NULL &&
	       g_strcmp0(winner, lf_online_client_get_account(lf_online_party_get_client(party))) == 0;
	if (mine && state != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_party_game_receive_item(session, state, &error)) {
			g_warning("online party: %s: %s", item, error->message);
			return;
		}
		line = value > 0
		       ? g_strdup_printf(LF_TR("You receive %s (%s %u)."), item,
		                         lf_enum_to_nick(LF_TYPE_PARTY_ROLL_CHOICE, choice), value)
		       : g_strdup_printf(LF_TR("You receive %s."), item);
	} else if (!mine) {
		line = value > 0
		       ? g_strdup_printf(LF_TR("%s receives %s (%s %u)."), name, item,
		                         lf_enum_to_nick(LF_TYPE_PARTY_ROLL_CHOICE, choice), value)
		       : g_strdup_printf(LF_TR("%s receives %s."), name, item);
	}
	if (line != NULL)
		lf_session_post_message_for(session, line, 4.0);
}

static void
on_credit(
	LfOnlineParty *party,
	const gchar   *account,
	const gchar   *name,
	gint           mobile_id,
	const gchar   *foe,
	gpointer       user_data
){
	LfPartyGame *self;
	LfSession *session;
	LfQuestSessionWorld *quests;
	g_autoptr(LfHookEvent) event = NULL;
	gboolean quest;

	self = (LfPartyGame *)user_data;
	session = current_session(self);
	if (session == NULL)
		return;
	/* the safe part of QBN "kill N": a living quest enemy of that kind here */
	quests = lf_session_get_quest_world(session);
	quest = quests != NULL && lf_quest_session_world_share_kill(quests, mobile_id);
	if (quest) {
		g_autofree gchar *line = NULL;

		line = g_strdup_printf(LF_TR("%s's kill counts for your quest."), name);
		lf_session_post_message_for(session, line, 4.0);
	}
	/* world quests and mods count the rest */
	event = lf_hook_event_new(LF_HOOK_PARTY_KILL_CREDIT);
	lf_hook_event_set_subject(event, party);
	lf_hook_event_set_string(event, "account", account);
	lf_hook_event_set_string(event, "name", name);
	lf_hook_event_set_int(event, "mobile-id", mobile_id);
	lf_hook_event_set_string(event, "foe", foe);
	lf_hook_event_set_boolean(event, "quest", quest);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
}

/* ------------------------------------------------------------------ */
/* The session                                                        */

static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfPartyGame *self;
	guint64 load_id;

	self = (LfPartyGame *)user_data;
	if (!lf_online_party_in_group(self->party) ||
	    lf_hook_event_get_int(event, "killer-load-id", -1) != (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	lf_online_party_report_kill(self->party, (gint)lf_hook_event_get_int(event, "mobile-id", -1),
	                            lf_hook_event_get_string(event, "name"));
	/* its body is made by now or within the frame: looted at the next update */
	load_id = (guint64)lf_hook_event_get_int(event, "load-id", 0);
	if (load_id != 0 && lf_online_party_get_loot_rule(self->party) != LF_PARTY_LOOT_FREE_FOR_ALL &&
	    self->bodies->len < 64)
		g_array_append_val(self->bodies, load_id);
	return FALSE;
}

/* the player's stone carried the player: the members near may follow */
static void
on_stone_travelled(
	LfPortalStone *stone,
	guint          index,
	gpointer       user_data
){
	LfPartyGame *self;
	const gchar *place;
	gint x;
	gint y;

	self = (LfPartyGame *)user_data;
	place = lf_portal_stone_get_bind(stone, index, &x, &y);
	if (place == NULL || !lf_online_party_in_group(self->party) || x < 0 || y < 0 || x >= 1000 ||
	    y >= 500)
		return;
	/* sent before the arrival's ENTER: the server still knows who was near */
	lf_online_party_send(self->party, LF_PARTY_COMMAND_PORTAL, NULL, place,
	                     (guint)y * 1000u + (guint)x);
}

/* the members' pins on every map tab that can place them */
static void
map_source(
	LfMapModel *model,
	LfSession  *session,
	gpointer    user_data
){
	LfPartyGame *self;
	g_autoptr(GPtrArray) members = NULL;
	g_autofree gchar *room = NULL;
	g_autofree gchar *space = NULL;
	gfloat origin[3];
	gboolean have_origin;
	LfWorld *world;
	LfOnlineClient *client;
	guint i;

	self = (LfPartyGame *)user_data;
	if (!lf_online_party_in_group(self->party))
		return;
	client = lf_online_party_get_client(self->party);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	have_origin = FALSE;
	memset(origin, 0, sizeof(origin));
	if (world != NULL) {
		LfOnlineSpaceKind kind;
		gint x;
		gint y;

		room = lf_online_room_key_for_world(world);
		space = lf_world_get_space_key(world);
		if (room != NULL && lf_online_room_key_parse(room, &kind, &x, &y)) {
			have_origin = kind != LF_ONLINE_SPACE_EXTERIOR ||
			              (lf_world_get_overworld(world) != NULL &&
			               lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y,
			                                                   origin));
		}
	}
	members = lf_online_party_get_members(self->party);
	for (i = 0; i < members->len; i++) {
		LfPartyMember *member;
		g_autoptr(LfMapMarker) marker = NULL;

		member = (LfPartyMember *)g_ptr_array_index(members, i);
		if (client != NULL && g_strcmp0(member->account, lf_online_client_get_account(client)) == 0)
			continue;
		marker = lf_party_member_map_marker(member, room, have_origin ? origin : NULL, space);
		if (marker != NULL)
			lf_map_model_add_marker(model, marker);
	}
}

/* the session's Portal Stone, once it has one */
static void
attach_stone(
	LfPartyGame *self,
	LfSession   *session
){
	if (self->stone != NULL)
		return;
	self->stone = lf_portal_stone_get_for_session(session);
	if (self->stone == NULL)
		return;
	g_object_add_weak_pointer(G_OBJECT(self->stone), (gpointer *)&self->stone);
	self->stone_id = g_signal_connect(self->stone, "travelled", G_CALLBACK(on_stone_travelled), self);
}

static void
detach(LfPartyGame *self)
{
	if (self->hooks != NULL && self->died_id != 0)
		lf_hook_bus_disconnect(self->hooks, self->died_id);
	self->died_id = 0;
	g_clear_object(&self->hooks);
	if (self->stone != NULL) {
		g_signal_handler_disconnect(self->stone, self->stone_id);
		g_object_remove_weak_pointer(G_OBJECT(self->stone), (gpointer *)&self->stone);
		self->stone = NULL;
	}
	if (self->session != NULL) {
		LfMacroRunner *runner;
		LfMapModel *model;

		runner = lf_macro_runner_get_for_session(self->session);
		if (runner != NULL)
			lf_macro_runner_unregister_owner(runner, LF_PARTY_SLASH_OWNER);
		model = lf_map_model_get_for_session(self->session);
		if (model != NULL)
			lf_map_model_remove_source(model, MAP_SOURCE);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_array_set_size(self->bodies, 0);
	self->commands = FALSE;
}

static void
attach(
	LfPartyGame *self,
	LfSession   *session
){
	LfMacroRunner *runner;

	detach(self);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	self->died_id = lf_hook_bus_connect(self->hooks, LF_HOOK_ENTITY_DIED, on_entity_died, self,
	                                    NULL, LF_HOOK_PRIORITY_DEFAULT);
	runner = lf_macro_runner_get_for_session(session);
	self->commands = runner != NULL;
	if (runner != NULL)
		lf_party_game_register_commands(runner, self->party);
	lf_map_model_add_source(lf_map_model_attach(session), MAP_SOURCE, map_source, self, NULL);
	attach_stone(self, session);
}

/* the bodies the player killed under a sharing rule: their items go to it */
static void
loot_bodies(
	LfPartyGame *self,
	LfSession   *session
){
	LfLootSystem *loot;
	guint i;

	loot = lf_session_get_loot(session);
	for (i = 0; loot != NULL && i < self->bodies->len; i++) {
		g_autoptr(GPtrArray) items = NULL;
		LfContainer *body;
		LfItemCollection *carried;
		guint count;
		guint j;

		body = lf_loot_system_find(loot, g_array_index(self->bodies, guint64, i));
		if (body == NULL)
			continue;
		carried = lf_container_get_items(body);
		count = MIN(lf_item_collection_get_count(carried), (guint)LF_PARTY_LOOT_ITEMS);
		if (count == 0)
			continue;
		items = g_ptr_array_new_with_free_func(g_object_unref);
		for (j = 0; j < count; j++)
			g_ptr_array_add(items, g_object_ref(lf_item_collection_get_item(carried, j)));
		/* the items leave the body only when the server has them */
		if (!lf_online_party_offer_loot(self->party, lf_container_get_name(body), items))
			continue;
		for (j = 0; j < items->len; j++)
			lf_item_collection_remove(carried, (LfItem *)g_ptr_array_index(items, j));
	}
	g_array_set_size(self->bodies, 0);
}

void
lf_party_game_update(
	LfPartyGame *self,
	LfSession   *session
){
	LfPlayer *player;
	gint64 now;

	g_return_if_fail(self != NULL);

	if (session == NULL) {
		detach(self);
		return;
	}
	if (session != self->session)
		attach(self, session);
	/* the runner and the stone may come after the session (the front end) */
	attach_stone(self, session);
	if (!self->commands && lf_macro_runner_get_for_session(session) != NULL) {
		lf_party_game_register_commands(lf_macro_runner_get_for_session(session), self->party);
		self->commands = TRUE;
	}
	if (!lf_online_party_in_group(self->party))
		return;

	loot_bodies(self, session);

	/* the frames of the others show the player's vitals */
	now = g_get_monotonic_time();
	player = lf_session_get_player(session);
	if (player != NULL && now - self->last_vitals >= VITALS_INTERVAL_US) {
		LfEntity *entity;

		entity = LF_ENTITY(player);
		self->last_vitals = now;
		lf_online_party_report_vitals(self->party, lf_entity_get_health(entity),
		                              lf_entity_get_max_health(entity),
		                              lf_entity_get_magicka(entity),
		                              lf_entity_get_max_magicka(entity),
		                              lf_entity_get_fatigue(entity),
		                              lf_entity_get_max_fatigue(entity),
		                              lf_entity_get_level(entity));
	}
}

void
lf_party_game_draw(
	LfPartyGame *self,
	LfHookEvent *event
){
	g_autofree gchar *room = NULL;
	LfSession *session;
	gint width;
	gint height;

	g_return_if_fail(self != NULL);

	if (!lf_online_party_in_group(self->party))
		return;
	width = (gint)lf_hook_event_get_int(event, "width", 1280);
	height = (gint)lf_hook_event_get_int(event, "height", 720);
	session = current_session(self);
	if (session != NULL && lf_session_get_world(session) != NULL)
		room = lf_online_room_key_for_world(lf_session_get_world(session));
	/* the HUD layout's "party-frames" under the player's frame (the base
	 * design is for 1920x1080 at HUD text size 1); none without a place */
	if (lf_game_get_ui(self->game) != NULL) {
		LfUiManager *ui;
		gfloat scale;
		gint need_w;
		gint need_h;
		gint least;
		gint x;
		gint y;
		gint have;

		ui = lf_game_get_ui(self->game);
		scale = lf_ui_hud_pieces_get_text_pixels(ui) / 5.4f;
		lf_party_frames_measure(self->party, scale, &need_w, &need_h, &least);
		if (need_w <= 0 || !lf_ui_hud_pieces_claim_pixels(ui, "party-frames", need_w, need_h, least, &x, &y, &have)) {
			lf_party_frames_set_placement(self->party, 0, 0, 1.0f, 0);
			return;
		}
		lf_party_frames_set_placement(self->party, x, y, scale, have);
	}
	lf_party_frames_draw(self->party, width, height, room);

	/* click to target, only with the pointer free (a held left button
	 * in first person is an attack, not a click on the HUD) */
	if (!lf_game_is_pointer_captured(self->game) &&
	    grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT))
		lf_party_frames_click(self->party, width, height, grl_input_get_mouse_x(),
		                      grl_input_get_mouse_y());
}

LfPartyGame *
lf_party_game_new(
	LfGame         *game,
	LfOnlineClient *client
){
	LfPartyGame *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = g_new0(LfPartyGame, 1);
	self->game = game;
	self->client = (LfOnlineClient *)g_object_ref(client);
	self->party = lf_online_party_get_for_client(client);
	self->bodies = g_array_new(FALSE, FALSE, sizeof(guint64));
	self->event_id = g_signal_connect(self->party, "event", G_CALLBACK(on_event), self);
	self->roll_id = g_signal_connect(self->party, "roll", G_CALLBACK(on_roll), self);
	self->award_id = g_signal_connect(self->party, "award", G_CALLBACK(on_award), self);
	self->credit_id = g_signal_connect(self->party, "credit", G_CALLBACK(on_credit), self);
	return self;
}

void
lf_party_game_free(LfPartyGame *self)
{
	if (self == NULL)
		return;
	detach(self);
	g_signal_handler_disconnect(self->party, self->event_id);
	g_signal_handler_disconnect(self->party, self->roll_id);
	g_signal_handler_disconnect(self->party, self->award_id);
	g_signal_handler_disconnect(self->party, self->credit_id);
	g_array_unref(self->bodies);
	g_clear_object(&self->client);
	g_free(self);
}
