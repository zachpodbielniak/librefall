/*
 * test-online-m16.c - the M16 integration's seams between the units on
 *                     a local realm (U16.2 presence, U16.3 parties and
 *                     raid groups, U16.5 server-side mods)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every realm test runs an LfServer over TLS on 127.0.0.1 with
 * a certificate and a store in a temporary directory (fixtures/
 * lf-test-realm), and LfOnlineClients in the same process.
 *
 * What is checked:
 *   - party chat and the name plates' party colour come from the real
 *     groups (the server installs U16.3's groups as U16.2's party
 *     resolver): a member hears the party, someone outside does not,
 *     both members' bodies carry the same colour slot;
 *   - every chat line passes the server mods' server-chat filter
 *     (U16.5's hook on the server's bus): a rewritten line reaches the
 *     room rewritten, a blocked one reaches nobody and the speaker is
 *     told why, a rewrite the wire cannot carry is refused;
 *   - the console's split: the staff's words go to the presence, every
 *     other line to the server mods.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-realm.h"

#define ROOM "exterior:100,200"

/* generous chat limits, so the tests are not rate limited */
static const gchar *const talkative[] = {
	"chat-burst", "200", "chat-rate", "200", "social-burst", "200", "social-rate", "200", NULL
};

static gboolean
execute(
	LfOnlineClient *client,
	const gchar    *line
){
	g_autoptr(GError) error = NULL;
	gboolean ok;

	ok = lf_online_presence_execute(lf_online_client_get_presence(client), line, &error);
	if (!ok)
		g_test_message("'%s': %s", line, error->message);
	return ok;
}

/* ------------------------------------------------------------------ */
/* Party chat on the real groups                                      */

typedef struct {
	LfOnlineClient *client;
	guint           members;
} GroupSize;

static gboolean
group_size_is(gpointer data)
{
	g_autoptr(GPtrArray) members = NULL;
	GroupSize *wanted;

	wanted = (GroupSize *)data;
	members = lf_online_party_get_members(lf_online_party_get_for_client(wanted->client));
	return members->len == wanted->members;
}

typedef struct {
	LfOnlineClient *client;
	guint           slot;   /* out: the first non-zero party slot seen */
} SlotSeen;

/* whether @data's client sees a body with a party colour slot */
static gboolean
party_slot_seen(gpointer data)
{
	g_autoptr(GArray) ids = NULL;
	SlotSeen *seen;
	guint i;

	seen = (SlotSeen *)data;
	ids = lf_online_client_list_entities(seen->client);
	for (i = 0; i < ids->len; i++) {
		guint32 flags;
		guint slot;

		if (lf_online_client_get_entity(seen->client, g_array_index(ids, guint64, i), NULL, NULL,
		                                NULL, NULL, &flags) &&
		    lf_online_player_flags_unpack(flags, NULL, NULL, NULL, NULL, &slot, NULL, NULL) &&
		    slot != 0) {
			seen->slot = slot;
			return TRUE;
		}
	}
	return FALSE;
}

static void
test_party_chat_groups(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	GroupSize size;
	SlotSeen seen_by_a;
	SlotSeen seen_by_b;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	b = lf_tr_guest(&realm, "Old Dorn");
	c = lf_tr_guest(&realm, "Ash");
	lf_tr_enter(&realm, a, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, b, ROOM, 2.0, 0.0, 0.0);
	lf_tr_enter(&realm, c, ROOM, 4.0, 0.0, 0.0);

	/* no group: party chat is refused, as before */
	g_assert_true(execute(a, "/p anyone?"));
	g_assert_true(lf_tr_wait_line(&realm, a, "You are not in a party.", 1));

	/* a real party through U16.3's invitations */
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(a), "Old Dorn"));
	lf_tr_run_for(&realm, 0.3);
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(b), NULL, TRUE));
	size.client = a;
	size.members = 2;
	g_assert_true(lf_tr_run_until(&realm, group_size_is, &size, 10.0));
	size.client = b;
	g_assert_true(lf_tr_run_until(&realm, group_size_is, &size, 10.0));

	/* the party hears it, the third player does not */
	g_assert_true(execute(a, "/party pull the lever"));
	g_assert_true(lf_tr_wait_line(&realm, b, "[Party] Wren: pull the lever", 1));
	g_assert_true(lf_tr_wait_line(&realm, a, "[Party] Wren: pull the lever", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(c, "lever"), ==, 0);
	g_assert_true(execute(c, "/p me too"));
	g_assert_true(lf_tr_wait_line(&realm, c, "You are not in a party.", 1));

	/* both members' bodies carry the group's colour slot */
	seen_by_a.client = a;
	seen_by_a.slot = 0;
	seen_by_b.client = b;
	seen_by_b.slot = 0;
	g_assert_true(lf_tr_run_until(&realm, party_slot_seen, &seen_by_a, 10.0));
	g_assert_true(lf_tr_run_until(&realm, party_slot_seen, &seen_by_b, 10.0));
	g_assert_cmpuint(seen_by_a.slot, ==, seen_by_b.slot);
	g_assert_cmpuint(lf_server_groups_get_group_id(lf_server_get_groups(realm.server),
	                                               lf_online_client_get_account(a)), !=, 0);
	g_assert_cmpuint(lf_server_groups_get_group_id(lf_server_get_groups(realm.server),
	                                               lf_online_client_get_account(c)), ==, 0);
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The server mods' chat filter on every line                         */

/* server-chat: "frack" becomes "****", "SHOUT" is blocked with a reason,
 * "smuggle" is rewritten to a line the wire cannot carry */
static gboolean
filter_chat(
	LfHookEvent *event,
	gpointer     user_data
){
	const gchar *text;
	guint *seen;

	seen = (guint *)user_data;
	(*seen)++;
	text = lf_hook_event_get_string(event, "text");
	if (text == NULL)
		return FALSE;
	if (strstr(text, "SHOUT") != NULL) {
		lf_hook_event_set_boolean(event, "blocked", TRUE);
		lf_hook_event_set_string(event, "reason", "no shouting on this realm");
	} else if (strstr(text, "smuggle") != NULL) {
		lf_hook_event_set_string(event, "text", "two\nlines");
	} else if (strstr(text, "frack") != NULL) {
		g_autoptr(GString) out = g_string_new(text);

		g_string_replace(out, "frack", "****", 0);
		lf_hook_event_set_string(event, "text", out->str);
	}
	return FALSE;
}

static void
test_chat_filter(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfHookBus *bus;
	guint seen;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	b = lf_tr_guest(&realm, "Old Dorn");
	lf_tr_enter(&realm, a, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, b, ROOM, 2.0, 0.0, 0.0);

	/* a handler on the server's bus stands in for a server mod's */
	seen = 0;
	bus = lf_server_mods_get_hooks(lf_server_get_mods(realm.server));
	lf_hook_bus_connect(bus, LF_HOOK_SERVER_CHAT, filter_chat, &seen, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);

	g_assert_true(execute(a, "what the frack"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Wren says: what the ****", 1));
	g_assert_cmpuint(lf_tr_count_lines(b, "frack"), ==, 0);

	g_assert_true(execute(a, "I SHOUT NOW"));
	g_assert_true(lf_tr_wait_line(&realm, a, "no shouting on this realm", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(b, "SHOUT"), ==, 0);

	g_assert_true(execute(a, "/y smuggle this"));
	g_assert_true(lf_tr_wait_line(&realm, a, "The realm did not take that line.", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(b, "lines"), ==, 0);

	/* whispers pass the filter too */
	g_assert_true(execute(a, "/w Old Dorn frack off"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Wren whispers: **** off", 1));
	g_assert_cmpuint(seen, ==, 4);
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The console's split                                                */

static void
test_console_split(void)
{
	g_assert_true(lf_server_social_console_handles("who"));
	g_assert_true(lf_server_social_console_handles("kick \"Old Dorn\" spamming"));
	g_assert_true(lf_server_social_console_handles("HELP"));
	g_assert_true(lf_server_social_console_handles("  close 3"));
	g_assert_false(lf_server_social_console_handles("mods"));
	g_assert_false(lf_server_social_console_handles("visits"));
	g_assert_false(lf_server_social_console_handles(""));
	g_assert_false(lf_server_social_console_handles(NULL));
}

int
main(
	int   argc,
	char *argv[]
){
	/* the isolated data dirs hold no GSettings schemas: no proxy lookup */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/m16/party-chat-groups", test_party_chat_groups);
	g_test_add_func("/online/m16/chat-filter", test_chat_filter);
	g_test_add_func("/online/m16/console-split", test_console_split);

	return g_test_run();
}
