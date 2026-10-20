/*
 * lf-control-online.c - the control layer's online commands: realm, party, mail, finder, market
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  Online play through the online feature itself (the
 * window's: in a --headless game it runs in a game without a window,
 * lf_game_start_headless()), never a second client: its #LfOnlineClient
 * (object data of the session), its party, realm world, finder, goods
 * and market.  Actions are the player's own: the feature's slash
 * commands (/invite, /realm import, /loot, /take, /mail, /finder ...)
 * run through the session's macro runner (lf_control_run_slash()), or
 * the calls its windows make (the log-in, the auction house, the trade
 * window); state comes back from the same objects the windows draw.
 * Commands that wait for the realm (online.connect, party.accept,
 * realm.loot, mail.list, market.browse ...) are async: they complete
 * when the realm answered, or fail after their timeout.
 */

#include "librefall.h"
#include "control/lf-control-private.h"
#include "online/lf-feature-online-private.h"

#include <string.h>

#define CTL(user_data) LF_CONTROL(user_data)

/* where the password comes from (never through a socket line by default) */
#define ONLINE_PASSWORD_ENV "LIBREFALL_ONLINE_PASSWORD"

/* seconds an online command waits for the realm by default */
#define ONLINE_TIMEOUT (30.0)

/* ------------------------------------------------------------------ */
/* the feature's objects                                                 */

static LfOnlineClient *
client_of(LfControl *self)
{
	LfSession *session = lf_control_get_session(self);

	return session != NULL ? g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY) : NULL;
}

/* the client, or the call fails: the feature is off, or not online */
static LfOnlineClient *
require_client(
	LfControl      *self,
	LrgCommandCall *call,
	gboolean        online
){
	LfOnlineClient *client;

	if (lf_control_require_session(self, call) == NULL)
		return NULL;
	client = client_of(self);
	if (client == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED,
		                                  "%s: online play is off (start with -s features.online=true)",
		                                  lrg_command_call_get_name(call));
		return NULL;
	}
	if (online && lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "%s: not online (online.connect)",
		                                  lrg_command_call_get_name(call));
		return NULL;
	}
	return client;
}

/* runs a slash line for @call and completes it with the lines it wrote */
static void
slash(
	LfControl      *self,
	LrgCommandCall *call,
	const gchar    *line
){
	GError *error = NULL;
	JsonObject *object;

	object = lf_control_run_slash(self, line, &error);
	if (object == NULL) {
		lf_control_fail(call, error);
		return;
	}
	lrg_command_call_return_object(call, object);
}

/* "/command word word ..." from a prefix and the call's string parameters */
static gchar *
slash_line(
	const gchar        *prefix,
	LrgCommandCall     *call,
	const gchar *const *names
){
	GString *line = g_string_new(prefix);
	guint i;

	for (i = 0; names != NULL && names[i] != NULL; i++) {
		JsonNode *node = lrg_command_call_get_node(call, names[i]);

		if (node == NULL)
			continue;
		if (json_node_get_value_type(node) == G_TYPE_STRING)
			g_string_append_printf(line, " %s", json_node_get_string(node));
		else if (json_node_get_value_type(node) == G_TYPE_INT64)
			g_string_append_printf(line, " %" G_GINT64_FORMAT, json_node_get_int(node));
	}
	return g_string_free(line, FALSE);
}

/* an async wait on the realm: @check decides each tick */
static void
wait_for(
	LfControl      *self,
	LrgCommandCall *call,
	LfControlCheck  check,
	gpointer        data,
	GDestroyNotify  data_free
){
	LfControlPending *pending;

	pending = lf_control_pending_new(self, LF_CONTROL_PENDING_CHECK, call,
	                                 lrg_command_call_get_double(call, "timeout", ONLINE_TIMEOUT));
	pending->check = check;
	pending->data = data;
	pending->data_free = data_free;
	lf_control_add_pending(self, pending);
}

/* ------------------------------------------------------------------ */
/* online.*                                                              */

static JsonObject *
status_json(LfOnlineClient *client)
{
	JsonObject *object;

	object = json_object_new();
	if (client == NULL) {
		json_object_set_string_member(object, "state", "off");
		return object;
	}
	json_object_set_string_member(object, "state",
	                              lf_enum_to_nick(LF_TYPE_ONLINE_STATE, (gint)lf_online_client_get_state(client)));
	if (lf_online_client_get_realm_name(client) != NULL)
		json_object_set_string_member(object, "realm", lf_online_client_get_realm_name(client));
	if (lf_online_client_get_display_name(client) != NULL)
		json_object_set_string_member(object, "name", lf_online_client_get_display_name(client));
	if (lf_online_client_get_account(client) != NULL)
		json_object_set_string_member(object, "account", lf_online_client_get_account(client));
	json_object_set_boolean_member(object, "guest", lf_online_client_is_guest(client));
	if (lf_online_client_get_room(client) != NULL)
		json_object_set_string_member(object, "room", lf_online_client_get_room(client));
	json_object_set_int_member(object, "entity", (gint64)lf_online_client_get_entity_id(client));
	json_object_set_double_member(object, "latency_ms", lf_online_client_get_latency(client));
	if (lf_online_client_get_state(client) == LF_ONLINE_STATE_REFUSED ||
	    lf_online_client_get_state(client) == LF_ONLINE_STATE_FAILED) {
		const gchar *message = NULL;
		LfOnlineRefusal refusal = lf_online_client_get_refusal(client, &message);

		json_object_set_string_member(object, "refusal", lf_enum_to_nick(LF_TYPE_ONLINE_REFUSAL, (gint)refusal));
		if (message != NULL)
			json_object_set_string_member(object, "message", message);
	}
	return object;
}

/* online.connect waits for online, refused or failed */
static gboolean
check_connected(
	LfControl        *self,
	LfControlPending *pending
){
	LfOnlineClient *client = client_of(self);
	LfOnlineState state = client != NULL ? lf_online_client_get_state(client) : LF_ONLINE_STATE_OFFLINE;

	if (state == LF_ONLINE_STATE_CONNECTING || state == LF_ONLINE_STATE_AUTHENTICATING)
		return FALSE;
	if (state == LF_ONLINE_STATE_ONLINE) {
		lrg_command_call_return_object(pending->call, status_json(client));
		return TRUE;
	}
	{
		g_autoptr(JsonObject) status = status_json(client);

		lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_REFUSED, "online.connect: %s%s%s",
		                                  json_object_get_string_member(status, "state"),
		                                  json_object_has_member(status, "message") ? ": " : "",
		                                  json_object_has_member(status, "message")
		                                  ? json_object_get_string_member(status, "message") : "");
	}
	return TRUE;
}

static void
cmd_connect(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfOnlineClient *client;
	LfConfig *config;
	LfUiManager *ui;
	const gchar *secret = NULL;
	LfOnlineMode mode;

	(void)command;
	client = require_client(self, call, FALSE);
	if (client == NULL)
		return;
	if (lf_online_client_get_state(client) == LF_ONLINE_STATE_ONLINE) {
		lrg_command_call_return_object(call, status_json(client));
		return;
	}
	ui = lf_control_get_game(self) != NULL ? lf_game_get_ui(lf_control_get_game(self)) : NULL;
	if (ui == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "online.connect: no game to log in");
		return;
	}

	/* --- where and who: the call sets the options the window reads --- */
	config = lf_session_get_config(lf_control_get_session(self));
	if (lrg_command_call_has_param(call, "server"))
		g_object_set(config, "online-server", lrg_command_call_get_string(call, "server"), NULL);
	if (lrg_command_call_has_param(call, "account"))
		g_object_set(config, "online-account", lrg_command_call_get_string(call, "account"), NULL);
	if (lrg_command_call_has_param(call, "name"))
		g_object_set(config, "online-display-name", lrg_command_call_get_string(call, "name"), NULL);
	if (lrg_command_call_get_boolean(call, "guest", FALSE)) {
		mode = LF_ONLINE_MODE_GUEST;
	} else {
		g_autofree gchar *account = NULL;

		g_object_get(config, "online-account", &account, NULL);
		mode = lrg_command_call_get_boolean(call, "register", FALSE) ? LF_ONLINE_MODE_REGISTER
		       : (account != NULL && account[0] != '\0') ? LF_ONLINE_MODE_LOGIN : LF_ONLINE_MODE_GUEST;
		if (mode != LF_ONLINE_MODE_GUEST) {
			secret = lrg_command_call_has_param(call, "password") ? lrg_command_call_get_string(call, "password")
			                                                       : g_getenv(ONLINE_PASSWORD_ENV);
			if (secret == NULL || secret[0] == '\0') {
				lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS,
				                                  "online.connect: the password (password=... or %s)",
				                                  ONLINE_PASSWORD_ENV);
				return;
			}
		}
	}
	if (!lf_ui_online_window_connect(ui, mode, secret)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_FAILED,
		                                  "online.connect: the log-in did not start (online.server set?)");
		return;
	}
	wait_for(self, call, check_connected, NULL, NULL);
}

static void
cmd_disconnect(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfOnlineClient *client;

	(void)command;
	client = require_client(CTL(user_data), call, FALSE);
	if (client == NULL)
		return;
	lf_online_client_disconnect(client);
	lrg_command_call_return_object(call, status_json(client));
}

static void
cmd_status(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	(void)command;
	lrg_command_call_return_object(call, status_json(client_of(CTL(user_data))));
}

static void
cmd_say(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	g_autofree gchar *line = NULL;
	const gchar *channel;

	(void)command;
	if (require_client(self, call, TRUE) == NULL)
		return;
	/* the chat commands are the feature's slash commands: /say, /party, /guild, /w NAME ... */
	channel = lrg_command_call_has_param(call, "channel") ? lrg_command_call_get_string(call, "channel") : "say";
	line = g_strdup_printf("/%s %s", channel, lrg_command_call_get_string(call, "text"));
	slash(self, call, line);
}

static void
cmd_players(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GArray) ids = NULL;
	LfOnlineClient *client;
	JsonObject *object;
	JsonArray *list;
	guint i;

	(void)command;
	client = require_client(CTL(user_data), call, FALSE);
	if (client == NULL)
		return;
	list = json_array_new();
	ids = lf_online_client_list_entities(client);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		guint64 id = g_array_index(ids, guint64, i);
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		gdouble position[3];
		gdouble yaw;
		JsonObject *entry;

		if (!lf_online_client_get_entity(client, id, &kind, &name, position, &yaw, NULL))
			continue;
		entry = json_object_new();
		json_object_set_int_member(entry, "id", (gint64)id);
		json_object_set_string_member(entry, "kind", lf_enum_to_nick(LF_TYPE_ONLINE_ENTITY_KIND, (gint)kind));
		json_object_set_string_member(entry, "name", name != NULL ? name : "");
		json_object_set_double_member(entry, "x", position[0]);
		json_object_set_double_member(entry, "y", position[1]);
		json_object_set_double_member(entry, "z", position[2]);
		json_array_add_object_element(list, entry);
	}
	object = json_object_new();
	json_object_set_array_member(object, "entities", list);
	lrg_command_call_return_object(call, object);
}

/* slash: any of the game's slash commands, typed as a player does */
static void
cmd_slash(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	const gchar *line;
	g_autofree gchar *full = NULL;

	(void)command;
	if (lf_control_require_session(CTL(user_data), call) == NULL)
		return;
	line = lrg_command_call_get_string(call, "line");
	full = line[0] == '/' ? g_strdup(line) : g_strdup_printf("/%s", line);
	slash(CTL(user_data), call, full);
}

/* ------------------------------------------------------------------ */
/* party.*                                                               */

static LfOnlineParty *
party_of(LfControl *self)
{
	LfOnlineClient *client = client_of(self);

	return client != NULL ? lf_online_party_get_for_client(client) : NULL;
}

static JsonObject *
party_json(LfOnlineParty *party)
{
	JsonObject *object;
	JsonArray *members;
	JsonArray *invites;
	GPtrArray *list;
	g_auto(GStrv) invited = NULL;
	guint i;

	object = json_object_new();
	json_object_set_boolean_member(object, "in_group", lf_online_party_in_group(party));
	json_object_set_string_member(object, "kind", lf_enum_to_nick(LF_TYPE_PARTY_KIND,
	                                                              (gint)lf_online_party_get_kind(party)));
	if (lf_online_party_get_leader(party) != NULL)
		json_object_set_string_member(object, "leader", lf_online_party_get_leader(party));
	json_object_set_boolean_member(object, "is_leader", lf_online_party_is_leader(party));
	json_object_set_string_member(object, "loot_rule",
	                              lf_enum_to_nick(LF_TYPE_PARTY_LOOT_RULE, (gint)lf_online_party_get_loot_rule(party)));
	members = json_array_new();
	list = lf_online_party_get_members(party);
	for (i = 0; list != NULL && i < list->len; i++) {
		LfPartyMember *member = g_ptr_array_index(list, i);
		JsonObject *entry = json_object_new();

		json_object_set_string_member(entry, "account", member->account != NULL ? member->account : "");
		json_object_set_string_member(entry, "name", member->display_name != NULL ? member->display_name : "");
		json_object_set_boolean_member(entry, "online", member->online);
		json_object_set_int_member(entry, "level", member->level);
		json_object_set_int_member(entry, "health", member->health);
		json_object_set_int_member(entry, "max_health", member->max_health);
		json_object_set_int_member(entry, "subgroup", member->subgroup);
		if (member->room != NULL)
			json_object_set_string_member(entry, "room", member->room);
		json_array_add_object_element(members, entry);
	}
	json_object_set_array_member(object, "members", members);
	invites = json_array_new();
	invited = lf_online_party_get_invites(party);
	for (i = 0; invited != NULL && invited[i] != NULL; i++)
		json_array_add_string_element(invites, invited[i]);
	json_object_set_array_member(object, "invites", invites);
	return object;
}

static void
cmd_party_status(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);

	(void)command;
	if (require_client(self, call, FALSE) == NULL)
		return;
	lrg_command_call_return_object(call, party_json(party_of(self)));
}

/* party.accept waits until the player is in the group */
static gboolean
check_in_group(
	LfControl        *self,
	LfControlPending *pending
){
	LfOnlineParty *party = party_of(self);

	if (party == NULL || !lf_online_party_in_group(party))
		return FALSE;
	lrg_command_call_return_object(pending->call, party_json(party));
	return TRUE;
}

/* party commands: the feature's slash commands; accept waits for the group */
static void
cmd_party(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	static const gchar *const words[] = { "name", "rule", "number", "choice", NULL };
	const gchar *action;
	g_autofree gchar *prefix = NULL;
	g_autofree gchar *line = NULL;

	if (require_client(self, call, TRUE) == NULL)
		return;
	action = lrg_command_get_name(command) + strlen("party.");
	prefix = g_strdup_printf("/%s", strcmp(action, "loot-rule") == 0 ? "lootrule"
	                                : strcmp(action, "roll") == 0 ? "lootroll" : action);
	line = slash_line(prefix, call, words);
	if (strcmp(action, "accept") == 0 || strcmp(action, "decline") == 0) {
		/* the party's own answer (/accept is also a chat word): the named
		 * inviter, else the first invitation */
		LfOnlineParty *party = party_of(self);
		g_auto(GStrv) invites = lf_online_party_get_invites(party);
		const gchar *inviter = lrg_command_call_get_string(call, "name");

		if (inviter == NULL)
			inviter = invites != NULL ? invites[0] : NULL;
		if (inviter == NULL) {
			lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "%s: nobody invited you",
			                                  lrg_command_get_name(command));
			return;
		}
		if (!lf_online_party_answer_invite(party, inviter, strcmp(action, "accept") == 0)) {
			lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "%s: the answer was not sent",
			                                  lrg_command_get_name(command));
			return;
		}
		if (strcmp(action, "accept") == 0)
			wait_for(self, call, check_in_group, NULL, NULL);
		else
			lrg_command_call_return_object(call, party_json(party));
		return;
	}
	slash(self, call, line);
}

static void
cmd_assist(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	g_autoptr(LfTargetUnit) unit = NULL;
	GError *error = NULL;
	LfSession *session;
	LfTargeting *targeting;
	gfloat feet[3];

	(void)command;
	session = lf_control_require_session(self, call);
	if (session == NULL)
		return;
	targeting = lf_targeting_attach(session);
	if (!lf_targeting_assist(targeting, lrg_command_call_get_string(call, "name"), &error)) {
		lf_control_fail(call, error);
		return;
	}
	lf_session_get_player_position(session, feet);
	unit = lf_targeting_get_target_unit(targeting);
	if (unit == NULL) {
		lrg_command_call_return_value(call, NULL);
		return;
	}
	lrg_command_call_return_object(call, lf_control_unit_json(unit, feet));
}

/* ------------------------------------------------------------------ */
/* realm.* and mail.*                                                    */

static LfOnlineWorld *
world_of(LfControl *self)
{
	LfOnlineClient *client = client_of(self);

	return client != NULL ? lf_online_world_get_for_client(client) : NULL;
}

/* a container's contents without the item states (they are large) */
static JsonObject *
contents_json(GVariant *contents)
{
	g_autoptr(GVariantIter) items = NULL;
	JsonObject *object;
	JsonArray *list;
	guint64 container;
	guint32 gold;
	guint64 id;
	const gchar *name;
	guint8 tier;
	guint32 value;
	GVariant *state;

	object = json_object_new();
	list = json_array_new();
	g_variant_get(contents, "(tua(tsyuay))", &container, &gold, &items);
	while (g_variant_iter_next(items, "(t&syu@ay)", &id, &name, &tier, &value, &state)) {
		JsonObject *entry = json_object_new();

		json_object_set_int_member(entry, "id", (gint64)id);
		json_object_set_string_member(entry, "name", name);
		json_object_set_int_member(entry, "tier", tier);
		json_object_set_int_member(entry, "value", value);
		json_array_add_object_element(list, entry);
		g_variant_unref(state);
	}
	json_object_set_int_member(object, "container", (gint64)container);
	json_object_set_int_member(object, "gold", gold);
	json_object_set_array_member(object, "items", list);
	return object;
}

/* what changed in the realm's view since a command was sent */
typedef struct {
	guint     opcode;
	gboolean  seen;
} WorldWait;

static void
on_world_changed(
	LfOnlineWorld *world,
	guint          opcode,
	gpointer       user_data
){
	WorldWait *wait = user_data;

	(void)world;
	if (opcode == wait->opcode)
		wait->seen = TRUE;
}

static gboolean
check_contents(
	LfControl        *self,
	LfControlPending *pending
){
	WorldWait *wait = pending->data;
	g_autoptr(GVariant) contents = NULL;

	if (!wait->seen)
		return FALSE;
	contents = world_of(self) != NULL ? lf_online_world_get_contents(world_of(self), NULL) : NULL;
	if (contents == NULL) {
		lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_NOT_FOUND, "realm.loot: nothing here");
		return TRUE;
	}
	lrg_command_call_return_object(pending->call, contents_json(contents));
	return TRUE;
}

static gboolean
check_mailbox(
	LfControl        *self,
	LfControlPending *pending
){
	WorldWait *wait = pending->data;
	g_autoptr(GVariant) mailbox = NULL;

	if (!wait->seen)
		return FALSE;
	mailbox = world_of(self) != NULL ? lf_online_world_get_mailbox(world_of(self)) : NULL;
	if (mailbox == NULL)
		lrg_command_call_return_value(pending->call, json_node_new(JSON_NODE_NULL));
	else
		lrg_command_call_return_value(pending->call, json_gvariant_serialize(mailbox));
	return TRUE;
}

/* sends @line and waits for the realm's @opcode */
static void
slash_and_wait(
	LfControl      *self,
	LrgCommandCall *call,
	const gchar    *line,
	guint           opcode,
	LfControlCheck  check
){
	GError *error = NULL;
	g_autoptr(JsonObject) wrote = NULL;
	LfControlPending *pending;
	LfOnlineWorld *world;
	WorldWait *wait;

	world = world_of(self);
	if (world == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "%s: no realm world",
		                                  lrg_command_call_get_name(call));
		return;
	}
	wait = g_new0(WorldWait, 1);
	wait->opcode = opcode;
	pending = lf_control_pending_new(self, LF_CONTROL_PENDING_CHECK, call,
	                                 lrg_command_call_get_double(call, "timeout", ONLINE_TIMEOUT));
	pending->check = check;
	pending->data = wait;
	pending->data_free = g_free;
	pending->source = G_OBJECT(world);
	g_object_add_weak_pointer(pending->source, (gpointer *)&pending->source);
	pending->handler = g_signal_connect(world, "changed", G_CALLBACK(on_world_changed), wait);
	wrote = lf_control_run_slash(self, line, &error);
	if (wrote == NULL) {
		lf_control_fail(call, error);
		/* the entry goes on the next tick (its call is done) */
	}
	lf_control_add_pending(self, pending);
}

static void
cmd_realm_status(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) card = NULL;
	LfOnlineWorld *world;
	JsonObject *object;

	(void)command;
	if (require_client(self, call, FALSE) == NULL)
		return;
	world = world_of(self);
	object = json_object_new();
	if (world != NULL) {
		character = lf_online_world_get_character(world);
		card = lf_online_world_get_card(world);
		json_object_set_boolean_member(object, "dead", lf_online_world_is_dead(world));
		json_object_set_boolean_member(object, "resting", lf_online_world_is_resting(world));
		json_object_set_boolean_member(object, "travelling", lf_online_world_is_travelling(world));
		json_object_set_int_member(object, "renown", lf_online_world_get_renown(world));
		if (character != NULL)
			json_object_set_member(object, "character", json_gvariant_serialize(character));
		if (card != NULL)
			json_object_set_member(object, "card", json_gvariant_serialize(card));
	}
	lrg_command_call_return_object(call, object);
}

/* realm commands that are the feature's slash commands */
static void
cmd_realm(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	static const gchar *const words[] = { "what", "args", NULL };
	const gchar *action;
	g_autofree gchar *line = NULL;

	if (require_client(self, call, TRUE) == NULL)
		return;
	action = lrg_command_get_name(command) + strlen("realm.");
	if (strcmp(action, "import") == 0 || strcmp(action, "rest") == 0)
		line = g_strdup_printf("/realm %s", action);
	else {
		g_autofree gchar *prefix = g_strdup_printf("/%s", action);

		line = slash_line(prefix, call, words);
	}
	if (strcmp(action, "loot") == 0) {
		slash_and_wait(self, call, line, LF_ONLINE_OPCODE_CONTENTS, check_contents);
		return;
	}
	slash(self, call, line);
}

static void
cmd_mail(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	const gchar *action;
	g_autofree gchar *line = NULL;

	if (require_client(self, call, TRUE) == NULL)
		return;
	action = lrg_command_get_name(command) + strlen("mail.");
	if (strcmp(action, "list") == 0) {
		slash_and_wait(self, call, "/mail", LF_ONLINE_OPCODE_MAILBOX, check_mailbox);
		return;
	}
	if (strcmp(action, "take") == 0) {
		line = g_strdup_printf("/mail take %" G_GINT64_FORMAT, lrg_command_call_get_int(call, "id", 0));
	} else {
		GString *text = g_string_new("/mail send ");

		g_string_append(text, lrg_command_call_get_string(call, "to"));
		if (lrg_command_call_has_param(call, "gold"))
			g_string_append_printf(text, " gold=%" G_GINT64_FORMAT, lrg_command_call_get_int(call, "gold", 0));
		if (lrg_command_call_has_param(call, "item"))
			g_string_append_printf(text, " item=%" G_GINT64_FORMAT, lrg_command_call_get_int(call, "item", 0));
		g_string_append_printf(text, " %s", lrg_command_call_get_string(call, "text"));
		line = g_string_free(text, FALSE);
	}
	slash(self, call, line);
}

/* ------------------------------------------------------------------ */
/* finder.*                                                              */

static void
cmd_finder_status(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfOnlineClient *client;
	LfOnlineFinder *finder;
	g_autoptr(GVariant) members = NULL;
	JsonObject *object;
	const gchar *activity;
	const gchar *room = NULL;
	LfFinderKind kind = 0;
	guint seconds = 0;

	(void)command;
	client = require_client(CTL(user_data), call, FALSE);
	if (client == NULL)
		return;
	finder = lf_online_finder_get_for_client(client);
	object = json_object_new();
	json_object_set_string_member(object, "status", lf_enum_to_nick(LF_TYPE_FINDER_STATUS,
	                                                                (gint)lf_online_finder_get_status(finder)));
	activity = lf_online_finder_get_activity(finder, &kind, NULL, NULL, NULL);
	if (activity != NULL) {
		json_object_set_string_member(object, "activity", activity);
		json_object_set_string_member(object, "kind", lf_enum_to_nick(LF_TYPE_FINDER_KIND, (gint)kind));
	}
	if (lf_online_finder_get_proposal(finder, &seconds) != 0)
		json_object_set_int_member(object, "proposal_seconds", seconds);
	if (lf_online_finder_get_instance(finder, &room) != 0 && room != NULL)
		json_object_set_string_member(object, "instance", room);
	members = lf_online_finder_get_members(finder);
	if (members != NULL)
		json_object_set_member(object, "members", json_gvariant_serialize(members));
	lrg_command_call_return_object(call, object);
}

static void
cmd_finder(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	static const gchar *const words[] = { "args", NULL };
	g_autofree gchar *prefix = NULL;
	g_autofree gchar *line = NULL;

	if (require_client(self, call, TRUE) == NULL)
		return;
	prefix = g_strdup_printf("/finder %s", lrg_command_get_name(command) + strlen("finder."));
	line = slash_line(prefix, call, words);
	slash(self, call, line);
}

/* ------------------------------------------------------------------ */
/* market.*                                                              */

static LfOnlineGoods *
goods_of(LfControl *self)
{
	LfSession *session = lf_control_get_session(self);

	return session != NULL ? g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_GOODS_KEY) : NULL;
}

static LfOnlineMarket *
market_of(LfControl *self)
{
	LfOnlineGoods *goods = goods_of(self);

	return goods != NULL ? lf_online_goods_get_market(goods) : NULL;
}

/* a market request answered by its reply */
typedef struct {
	guint64   request;
	gint      status;
	JsonNode *body;
	gboolean  seen;
} MarketWait;

static void
market_wait_free(gpointer data)
{
	MarketWait *wait = data;

	g_clear_pointer(&wait->body, json_node_unref);
	g_free(wait);
}

static void
on_market_reply(
	LfOnlineMarket *market,
	guint64         request,
	gint            action,
	gint            status,
	GVariant       *body,
	gpointer        user_data
){
	MarketWait *wait = user_data;

	(void)market;
	(void)action;
	if (request == 0 || request != wait->request || wait->seen)
		return;
	wait->seen = TRUE;
	wait->status = status;
	wait->body = body != NULL ? json_gvariant_serialize(body) : json_node_new(JSON_NODE_NULL);
}

static gboolean
check_market(
	LfControl        *self,
	LfControlPending *pending
){
	MarketWait *wait = pending->data;

	(void)self;
	if (!wait->seen)
		return FALSE;
	if (wait->status != (gint)LF_MARKET_STATUS_OK) {
		const gchar *message = NULL;

		if (JSON_NODE_HOLDS_OBJECT(wait->body) &&
		    json_object_has_member(json_node_get_object(wait->body), "message"))
			message = json_object_get_string_member(json_node_get_object(wait->body), "message");
		lrg_command_call_return_new_error(pending->call,
		                                  wait->status == (gint)LF_MARKET_STATUS_NOT_FOUND
		                                  ? LRG_COMMAND_ERROR_NOT_FOUND : LRG_COMMAND_ERROR_REFUSED,
		                                  "%s: %s%s%s", lrg_command_call_get_name(pending->call),
		                                  lf_enum_to_nick(LF_TYPE_MARKET_STATUS, wait->status),
		                                  message != NULL ? ": " : "", message != NULL ? message : "");
		return TRUE;
	}
	lrg_command_call_return_value(pending->call, json_node_ref(wait->body));
	return TRUE;
}

/* waits for the market's reply to @request (0: the request was refused) */
static void
market_wait(
	LfControl      *self,
	LrgCommandCall *call,
	guint64         request
){
	LfControlPending *pending;
	MarketWait *wait;
	LfOnlineMarket *market = market_of(self);

	if (request == 0 || market == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED,
		                                  "%s: the request was not sent (online? a valid house?)",
		                                  lrg_command_call_get_name(call));
		return;
	}
	wait = g_new0(MarketWait, 1);
	wait->request = request;
	pending = lf_control_pending_new(self, LF_CONTROL_PENDING_CHECK, call,
	                                 lrg_command_call_get_double(call, "timeout", ONLINE_TIMEOUT));
	pending->check = check_market;
	pending->data = wait;
	pending->data_free = market_wait_free;
	pending->source = G_OBJECT(market);
	g_object_add_weak_pointer(pending->source, (gpointer *)&pending->source);
	pending->handler = g_signal_connect(market, "reply", G_CALLBACK(on_market_reply), wait);
	lf_control_add_pending(self, pending);
}

/* the house a call names, else the realm's (owned) */
static gchar *
house_of(LrgCommandCall *call)
{
	return lrg_command_call_has_param(call, "house") ? g_strdup(lrg_command_call_get_string(call, "house"))
	                                                 : lf_market_house_for_region(-1);
}

static void
cmd_market_status(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfOnlineMarket *market;
	JsonObject *object;

	(void)command;
	if (require_client(self, call, FALSE) == NULL)
		return;
	market = market_of(self);
	object = json_object_new();
	if (market != NULL) {
		json_object_set_int_member(object, "purse", lf_online_market_get_purse(market));
		json_object_set_string_member(object, "trade",
		                              lf_enum_to_nick(LF_TYPE_TRADE_STATE,
		                                              (gint)lf_online_market_get_trade_state(market)));
		json_object_set_int_member(object, "pending", lf_online_goods_get_pending_count(goods_of(self)));
		{
			g_autofree gchar *house = lf_market_house_for_region(-1);

			json_object_set_string_member(object, "house", house);
		}
	}
	lrg_command_call_return_object(call, object);
}

static LfItem *
pack_item(
	LfControl      *self,
	LrgCommandCall *call
){
	LfItem *item = lf_player_actions_find_item(lf_control_get_session(self), lrg_command_call_get_string(call, "item"));

	if (item == NULL)
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "%s: the player carries no '%s'",
		                                  lrg_command_call_get_name(call), lrg_command_call_get_string(call, "item"));
	return item;
}

static void
cmd_market(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfOnlineGoods *goods;
	LfOnlineMarket *market;
	GError *error = NULL;
	const gchar *action;
	g_autofree gchar *house = NULL;
	guint64 request = 0;

	if (require_client(self, call, TRUE) == NULL)
		return;
	house = house_of(call);
	goods = goods_of(self);
	market = market_of(self);
	if (goods == NULL || market == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "%s: no market here",
		                                  lrg_command_get_name(command));
		return;
	}
	action = lrg_command_get_name(command) + strlen("market.");

	if (strcmp(action, "deposit") == 0 || strcmp(action, "withdraw") == 0) {
		gint64 coins = lrg_command_call_get_int(call, "coins", 0);

		request = strcmp(action, "deposit") == 0 ? lf_online_goods_deposit(goods, coins, &error)
		                                         : lf_online_goods_withdraw(goods, coins);
		if (request == 0 && error != NULL) {
			lf_control_fail(call, error);
			return;
		}
		market_wait(self, call, request);
	} else if (strcmp(action, "collect") == 0) {
		lf_online_goods_collect_all(goods);
		lrg_command_call_return_value(call, NULL);
	} else if (strcmp(action, "sell") == 0) {
		LfItem *item = pack_item(self, call);
		gint duration = LF_MARKET_DURATION_MEDIUM;

		if (item == NULL)
			return;
		if (lrg_command_call_has_param(call, "duration"))
			lf_enum_from_nick(LF_TYPE_MARKET_DURATION, lrg_command_call_get_string(call, "duration"), &duration);
		request = lf_online_goods_sell(goods, item, house, lrg_command_call_get_int(call, "minimum", 1),
		                               lrg_command_call_get_int(call, "buyout", 0), (LfMarketDuration)duration,
		                               &error);
		if (request == 0 && error != NULL) {
			lf_control_fail(call, error);
			return;
		}
		market_wait(self, call, request);
	} else if (strcmp(action, "browse") == 0) {
		gint sort = LF_MARKET_SORT_PRICE;

		if (lrg_command_call_has_param(call, "sort"))
			lf_enum_from_nick(LF_TYPE_MARKET_SORT, lrg_command_call_get_string(call, "sort"), &sort);
		request = lf_online_market_browse(market, house, lrg_command_call_get_string(call, "text"),
		                                  NULL, NULL, (LfMarketSort)sort, FALSE,
		                                  (guint)lrg_command_call_get_int(call, "page", 0), 20);
		market_wait(self, call, request);
	} else if (strcmp(action, "bid") == 0) {
		request = lf_online_market_bid(market, house, lrg_command_call_get_string(call, "lot"),
		                               lrg_command_call_get_int(call, "amount", 0));
		market_wait(self, call, request);
	} else if (strcmp(action, "buyout") == 0) {
		request = lf_online_market_lot_request(market, LF_MARKET_ACTION_BUYOUT, house,
		                                       lrg_command_call_get_string(call, "lot"));
		market_wait(self, call, request);
	} else if (strcmp(action, "offer") == 0) {
		LfItem *item = pack_item(self, call);

		if (item == NULL)
			return;
		if (!lf_online_goods_offer(goods, item, &error)) {
			lf_control_fail(call, error);
			return;
		}
		lrg_command_call_return_value(call, NULL);
	} else {
		/* trade: invite, accept, decline, gold, confirm, cancel */
		gint trade = LF_TRADE_ACTION_CANCEL;
		JsonObject *object;

		if (strcmp(action, "trade") == 0)
			trade = LF_TRADE_ACTION_INVITE;
		else if (strcmp(action, "trade-accept") == 0)
			trade = LF_TRADE_ACTION_ACCEPT;
		else if (strcmp(action, "trade-decline") == 0)
			trade = LF_TRADE_ACTION_DECLINE;
		else if (strcmp(action, "gold") == 0)
			trade = LF_TRADE_ACTION_SET_GOLD;
		else if (strcmp(action, "confirm") == 0)
			trade = LF_TRADE_ACTION_CONFIRM;
		request = lf_online_market_trade(market, (LfTradeAction)trade,
		                                 lrg_command_call_get_string(call, "name"),
		                                 lrg_command_call_get_int(call, "coins", 0), NULL);
		if (request == 0) {
			lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "%s: the trade request was not sent",
			                                  lrg_command_get_name(command));
			return;
		}
		object = json_object_new();
		json_object_set_string_member(object, "trade",
		                              lf_enum_to_nick(LF_TYPE_TRADE_STATE,
		                                              (gint)lf_online_market_get_trade_state(market)));
		lrg_command_call_return_object(call, object);
	}
}

/* ------------------------------------------------------------------ */
/* death online                                                          */

static void
cmd_release(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	LfSpirit *spirit;
	gboolean ok;
	JsonObject *object;

	(void)command;
	session = lf_control_require_session(self, call);
	if (session == NULL)
		return;
	spirit = lf_spirit_get_for_session(session);
	if (spirit == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "%s: death.mode is not spirit",
		                                  lrg_command_get_name(command));
		return;
	}
	if (strcmp(lrg_command_get_name(command), "release") == 0)
		ok = lf_spirit_release(spirit, &error);
	else if (lrg_command_call_get_boolean(call, "healer", FALSE))
		ok = lf_spirit_resurrect_at_healer(spirit, &error);
	else
		ok = lf_spirit_resurrect_at_corpse(spirit, &error);
	if (!ok) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_boolean_member(object, "dead", lf_session_is_player_dead(session));
	json_object_set_boolean_member(object, "ghost", lf_spirit_session_is_ghost(session));
	lrg_command_call_return_object(call, object);
}

/* ------------------------------------------------------------------ */
/* registration                                                          */

static LrgCommand *
add(
	LfControl         *self,
	const gchar       *name,
	const gchar       *group,
	const gchar       *summary,
	LrgCommandHandler  handler,
	const gchar       *example,
	LrgCommandFlags    flags
){
	LrgCommand *command;

	command = lrg_command_registry_add(lf_control_get_registry(self), name, group, summary, handler, self, NULL);
	lrg_command_set_flags(command, flags);
	lrg_command_set_example(command, example);
	return command;
}

static void
param(
	LrgCommand          *command,
	const gchar         *name,
	LrgCommandParamType  type,
	gboolean             required,
	const gchar         *description
){
	lrg_command_add_param_full(command, name, type,
	                           required ? LRG_COMMAND_PARAM_FLAG_REQUIRED : LRG_COMMAND_PARAM_FLAG_NONE, description);
}

static void
rest_param(
	LrgCommand  *command,
	const gchar *name,
	gboolean     required,
	const gchar *description
){
	lrg_command_add_param_full(command, name, LRG_COMMAND_PARAM_STRING,
	                           (required ? LRG_COMMAND_PARAM_FLAG_REQUIRED : LRG_COMMAND_PARAM_FLAG_NONE) |
	                           LRG_COMMAND_PARAM_FLAG_REST, description);
}

static void
timeout_param(LrgCommand *command)
{
	param(command, "timeout", LRG_COMMAND_PARAM_NUMBER, FALSE, "seconds to wait for the realm (30)");
}

void
lf_control_register_online(LfControl *self)
{
	LrgCommand *command;
	guint i;
	static const struct {
		const gchar *name;
		const gchar *summary;
		const gchar *example;
		const gchar *word;      /* the parameter, NULL for none */
		gboolean     required;
	} party[] = {
		{ "party.invite", "Invite a player to the party (/invite)", "party invite brienne", "name", TRUE },
		{ "party.accept", "Join the party you were invited to (/accept); completes once in the group",
		  "party accept", "name", FALSE },
		{ "party.decline", "Refuse an invitation (/decline)", "party decline", "name", FALSE },
		{ "party.leave", "Leave the party or raid group (/leave)", "party leave", NULL, FALSE },
		{ "party.kick", "Remove a member (/kick, the leader)", "party kick brienne", "name", TRUE },
		{ "party.promote", "Make a member the leader (/promote)", "party promote brienne", "name", TRUE },
		{ "party.raid", "Turn the party into a raid group, or back (/raid)", "party raid", NULL, FALSE },
		{ "party.loot-rule", "The group's loot rule (/lootrule: free-for-all, round-robin, master, group, "
		  "need-before-greed)", "party loot-rule group", "rule", TRUE },
		{ "party.roll", "Roll for an item (/lootroll need|greed|pass [N])", "party roll need", "choice", TRUE },
		{ "party.ready", "Start a ready check (the leader) or answer one (/ready)", "party ready", "choice", FALSE },
	};
	static const struct {
		const gchar *name;
		const gchar *summary;
		const gchar *example;
		const gchar *word;
	} realm[] = {
		{ "realm.import", "Import this character into the realm once (/realm import): the realm character "
		  "takes its skills and gear", "realm import", NULL },
		{ "realm.rest", "Rest on the realm (/realm rest; the realm heals over real time)", "realm rest", NULL },
		{ "realm.loot", "Look into the nearest container or body the realm holds (/loot); completes with its "
		  "items (id, name, value) and gold", "realm loot", NULL },
		{ "realm.take", "Take an item (by id) or the gold of the container looked into (/take)",
		  "realm take gold", "what" },
		{ "realm.equip", "Wear a realm item (/equip ID)", "realm equip 42", "what" },
		{ "realm.unequip", "Take a realm item off (/unequip ID)", "realm unequip 42", "what" },
		{ "realm.inspect", "Another player's level, renown and gear (/inspect NAME)", "realm inspect brienne",
		  "what" },
		{ "realm.renown", "Your realm-wide renown (/renown)", "realm renown", NULL },
		{ "realm.spirit", "The realm's death: raise (offer a resurrection), rejoin (back into the instance of "
		  "the corpse), state (/spirit)", "realm spirit state", "args" },
		{ "realm.bots", "Bots for your party (/bots fill [N] [ROLE ...] | dismiss | list)",
		  "realm bots fill 2 tank healer", "args" },
		{ "realm.raids", "The realm's world raids (/raids list | status | lockouts | enter | sigil | towns)",
		  "realm raids status", "args" },
		{ "realm.cloud", "Saves on the realm (/cloud list | save SLOT | load SLOT | delete SLOT)",
		  "realm cloud list", "args" },
	};
	static const struct {
		const gchar *name;
		const gchar *summary;
		const gchar *example;
	} finder[] = {
		{ "finder.queue", "Queue for an activity (/finder queue KIND [x,y|here] [TIER] [ROLE ...])",
		  "finder queue delve here 2 damage" },
		{ "finder.leave", "Leave the queue (/finder leave)", "finder leave" },
		{ "finder.accept", "Accept the group found (/finder accept)", "finder accept" },
		{ "finder.decline", "Decline the group found (/finder decline)", "finder decline" },
		{ "finder.roles", "Your roles (/finder roles ROLE ...)", "finder roles tank damage" },
		{ "finder.enter", "Enter the instance (/finder enter)", "finder enter" },
		{ "finder.quit", "Leave the instance (/finder quit)", "finder quit" },
		{ "finder.share", "Share a quest with the group (/finder share QUEST)", "finder share 3" },
		{ "finder.take", "Take a shared quest (/finder take QUEST)", "finder take 3" },
	};

	/* --- online.* --- */
	command = add(self, "online.connect", "online", "Log in to a realm (the online window's log-in): an account "
	              "(password from LIBREFALL_ONLINE_PASSWORD), registering one, or a guest; completes once online",
	              cmd_connect, "online connect server=realm.example account=agent1", LRG_COMMAND_FLAG_ASYNC);
	param(command, "server", LRG_COMMAND_PARAM_STRING, FALSE, "HOST or HOST:PORT (sets online.server)");
	param(command, "account", LRG_COMMAND_PARAM_STRING, FALSE, "the account (sets online.account)");
	param(command, "name", LRG_COMMAND_PARAM_STRING, FALSE, "the display name wanted (online.display-name)");
	param(command, "password", LRG_COMMAND_PARAM_STRING, FALSE, "the password (else LIBREFALL_ONLINE_PASSWORD)");
	param(command, "guest", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "play as a guest");
	param(command, "register", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "create the account first");
	timeout_param(command);
	add(self, "online.disconnect", "online", "Leave the realm", cmd_disconnect, "online disconnect",
	    LRG_COMMAND_FLAG_NONE);
	add(self, "online.status", "online", "The realm connection: state, realm, name, account, room, latency, "
	    "refusal", cmd_status, "online status", LRG_COMMAND_FLAG_READ_ONLY);
	command = add(self, "online.say", "online", "A chat line: say by default, or a channel's command (party, "
	              "guild, raid, yell, w NAME ...)", cmd_say, "online say channel=party 'pulling now'",
	              LRG_COMMAND_FLAG_NONE);
	rest_param(command, "text", TRUE, "the line");
	param(command, "channel", LRG_COMMAND_PARAM_STRING, FALSE, "the chat command (say, party, guild, w NAME)");
	add(self, "online.players", "online", "The realm's entities near the player: players, realm foes, bots",
	    cmd_players, "online players", LRG_COMMAND_FLAG_READ_ONLY);
	command = add(self, "slash", "online", "Run any slash command as a player types it (/follow, /who, /emote, "
	              "/invite ...); returns the message lines it wrote", cmd_slash, "slash '/who'",
	              LRG_COMMAND_FLAG_NONE);
	rest_param(command, "line", TRUE, "the command line, with or without the slash");

	/* --- party.* --- */
	add(self, "party.status", "party", "The party or raid group: kind, leader, loot rule, members (level, "
	    "health, room), invitations", cmd_party_status, "party status", LRG_COMMAND_FLAG_READ_ONLY);
	for (i = 0; i < G_N_ELEMENTS(party); i++) {
		command = add(self, party[i].name, "party", party[i].summary, cmd_party, party[i].example,
		              strcmp(party[i].name, "party.accept") == 0 ? LRG_COMMAND_FLAG_ASYNC : LRG_COMMAND_FLAG_NONE);
		if (party[i].word != NULL)
			param(command, party[i].word, LRG_COMMAND_PARAM_STRING, party[i].required, "the command's word");
		if (strcmp(party[i].name, "party.roll") == 0)
			param(command, "number", LRG_COMMAND_PARAM_INT, FALSE, "the roll's number");
		if (strcmp(party[i].name, "party.accept") == 0)
			timeout_param(command);
	}
	command = add(self, "party.assist", "party", "Target what a member (or the target) targets (/assist)",
	              cmd_assist, "party assist brienne", LRG_COMMAND_FLAG_NONE);
	param(command, "name", LRG_COMMAND_PARAM_STRING, FALSE, "a member's name (default: the target)");

	/* --- realm.* --- */
	add(self, "realm.status", "realm", "Your realm character: the character and card, renown, dead, resting, "
	    "travelling", cmd_realm_status, "realm status", LRG_COMMAND_FLAG_READ_ONLY);
	for (i = 0; i < G_N_ELEMENTS(realm); i++) {
		command = add(self, realm[i].name, "realm", realm[i].summary, cmd_realm, realm[i].example,
		              strcmp(realm[i].name, "realm.loot") == 0 ? LRG_COMMAND_FLAG_ASYNC : LRG_COMMAND_FLAG_NONE);
		if (realm[i].word != NULL) {
			if (strcmp(realm[i].word, "args") == 0)
				rest_param(command, "args", FALSE, "the command's words");
			else
				param(command, realm[i].word, LRG_COMMAND_PARAM_STRING, TRUE, "an id, gold or a name");
		}
		if (strcmp(realm[i].name, "realm.loot") == 0)
			timeout_param(command);
	}

	/* --- mail.* --- */
	command = add(self, "mail.list", "mail", "Your letters (/mail); completes with the mailbox", cmd_mail,
	              "mail list", LRG_COMMAND_FLAG_ASYNC | LRG_COMMAND_FLAG_READ_ONLY);
	timeout_param(command);
	command = add(self, "mail.send", "mail", "Send a letter, with gold or a realm item (/mail send)", cmd_mail,
	              "mail send brienne gold=50 'for the potions'", LRG_COMMAND_FLAG_NONE);
	param(command, "to", LRG_COMMAND_PARAM_STRING, TRUE, "the player");
	param(command, "gold", LRG_COMMAND_PARAM_INT, FALSE, "gold to send");
	param(command, "item", LRG_COMMAND_PARAM_INT, FALSE, "a realm item's id");
	rest_param(command, "text", TRUE, "the letter");
	command = add(self, "mail.take", "mail", "Take a letter's gold and items (/mail take ID)", cmd_mail,
	              "mail take 7", LRG_COMMAND_FLAG_NONE);
	param(command, "id", LRG_COMMAND_PARAM_INT, TRUE, "the letter");

	/* --- finder.* --- */
	add(self, "finder.status", "finder", "The group finder: status, activity, proposal, instance, members",
	    cmd_finder_status, "finder status", LRG_COMMAND_FLAG_READ_ONLY);
	for (i = 0; i < G_N_ELEMENTS(finder); i++) {
		command = add(self, finder[i].name, "finder", finder[i].summary, cmd_finder, finder[i].example,
		              LRG_COMMAND_FLAG_NONE);
		rest_param(command, "args", FALSE, "the command's words");
	}

	/* --- market.* --- */
	add(self, "market.status", "market", "The purse at the market, the trade's state, pending requests, the "
	    "realm's house", cmd_market_status, "market status", LRG_COMMAND_FLAG_READ_ONLY);
	command = add(self, "market.deposit", "market", "Put gold into the market purse", cmd_market,
	              "market deposit 100", LRG_COMMAND_FLAG_ASYNC);
	param(command, "coins", LRG_COMMAND_PARAM_INT, TRUE, "gold");
	timeout_param(command);
	command = add(self, "market.withdraw", "market", "Take gold from the market purse", cmd_market,
	              "market withdraw 100", LRG_COMMAND_FLAG_ASYNC);
	param(command, "coins", LRG_COMMAND_PARAM_INT, TRUE, "gold");
	timeout_param(command);
	add(self, "market.collect", "market", "Collect everything the mailbox holds for you (sales, won lots)",
	    cmd_market, "market collect", LRG_COMMAND_FLAG_NONE);
	command = add(self, "market.sell", "market", "List a carried item at an auction house", cmd_market,
	              "market sell 'Ebony Dagger' minimum=500 buyout=900", LRG_COMMAND_FLAG_ASYNC);
	param(command, "item", LRG_COMMAND_PARAM_STRING, TRUE, "uid or name");
	param(command, "minimum", LRG_COMMAND_PARAM_INT, FALSE, "the lowest first bid (1)");
	param(command, "buyout", LRG_COMMAND_PARAM_INT, FALSE, "the buy-now price (0: none)");
	param(command, "duration", LRG_COMMAND_PARAM_STRING, FALSE, "short, medium, long");
	param(command, "house", LRG_COMMAND_PARAM_STRING, FALSE, "the house (the realm's by default)");
	timeout_param(command);
	command = add(self, "market.browse", "market", "Search an auction house; completes with the listings",
	              cmd_market, "market browse text=dagger", LRG_COMMAND_FLAG_ASYNC | LRG_COMMAND_FLAG_READ_ONLY);
	param(command, "text", LRG_COMMAND_PARAM_STRING, FALSE, "words the name contains");
	param(command, "sort", LRG_COMMAND_PARAM_STRING, FALSE, "price, buyout, time-left, name, tier");
	param(command, "page", LRG_COMMAND_PARAM_INT, FALSE, "the page (0)");
	param(command, "house", LRG_COMMAND_PARAM_STRING, FALSE, "the house");
	timeout_param(command);
	command = add(self, "market.bid", "market", "Bid on a lot", cmd_market, "market bid LOT 120",
	              LRG_COMMAND_FLAG_ASYNC);
	param(command, "lot", LRG_COMMAND_PARAM_STRING, TRUE, "the lot id (browse lists them)");
	param(command, "amount", LRG_COMMAND_PARAM_INT, TRUE, "the total bid");
	param(command, "house", LRG_COMMAND_PARAM_STRING, FALSE, "the house");
	timeout_param(command);
	command = add(self, "market.buyout", "market", "Buy a lot now", cmd_market, "market buyout LOT",
	              LRG_COMMAND_FLAG_ASYNC);
	param(command, "lot", LRG_COMMAND_PARAM_STRING, TRUE, "the lot id");
	param(command, "house", LRG_COMMAND_PARAM_STRING, FALSE, "the house");
	timeout_param(command);
	command = add(self, "market.trade", "market", "Invite a player to trade", cmd_market, "market trade brienne",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "name", LRG_COMMAND_PARAM_STRING, TRUE, "the player's account");
	command = add(self, "market.trade-accept", "market", "Accept a trade invitation", cmd_market,
	              "market trade-accept aldric", LRG_COMMAND_FLAG_NONE);
	param(command, "name", LRG_COMMAND_PARAM_STRING, TRUE, "who invited");
	command = add(self, "market.trade-decline", "market", "Decline a trade invitation", cmd_market,
	              "market trade-decline aldric", LRG_COMMAND_FLAG_NONE);
	param(command, "name", LRG_COMMAND_PARAM_STRING, TRUE, "who invited");
	command = add(self, "market.offer", "market", "Put a carried item into the trade", cmd_market,
	              "market offer 'Ruby'", LRG_COMMAND_FLAG_NONE);
	param(command, "item", LRG_COMMAND_PARAM_STRING, TRUE, "uid or name");
	command = add(self, "market.gold", "market", "Offer gold in the trade", cmd_market, "market gold 50",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "coins", LRG_COMMAND_PARAM_INT, TRUE, "gold");
	add(self, "market.confirm", "market", "Accept both offers of the trade", cmd_market, "market confirm",
	    LRG_COMMAND_FLAG_NONE);
	add(self, "market.cancel", "market", "End the trade", cmd_market, "market cancel", LRG_COMMAND_FLAG_NONE);

	/* --- death (death.mode spirit, offline or on a realm with death-spirit) --- */
	add(self, "release", "act", "Release the spirit after a death (death.mode spirit; on a realm the realm "
	    "chooses the stone or healer)", cmd_release, "release", LRG_COMMAND_FLAG_NONE);
	command = add(self, "resurrect", "act", "Resurrect the ghost at its corpse, or at the healer (with the "
	              "sickness)", cmd_release, "resurrect healer=true", LRG_COMMAND_FLAG_NONE);
	param(command, "healer", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "at the healer instead of the corpse");
}
