/*
 * test-online-presence.c - presence on a local realm: peers, name
 *                          plates, the roster, chat channels, emotes,
 *                          dice, friends, moderation (M16, U16.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every realm test runs an LfServer over TLS on 127.0.0.1 with
 * a certificate and a store in a temporary directory (fixtures/
 * lf-test-realm), and two to four LfOnlineClients in the same process.
 *
 * What is checked:
 *   - the vocabulary: player body flags, clean text, channel names,
 *     emote lines, roll ranges, the commands' list and the parser's
 *     names with spaces; the new opcodes' validation, good and hostile;
 *   - peers: a player's look and movement reach the other player; the
 *     body takes the race's archive; the name plate's text;
 *   - the roster: joins, room changes and leaves reach everyone;
 *   - say within say-distance only, yell to the room, whisper and reply,
 *     the realm, trade and a custom channel with joining and leaving,
 *     party chat through the resolver slot and its colour slot;
 *   - ignores (chat, whispers, emotes and rolls of the ignored player
 *     never arrive), mutes by the staff and by a flood, the length and
 *     rate limits, a hostile chat frame closing the connection;
 *   - emotes (line and pose) and dice (one server result for everyone);
 *   - friends: request, accept, online and offline notices, kept across
 *     a server restart; guests refused;
 *   - moderation: roles through the console, kick, mute, ban and unban,
 *     a report with its context, the staff's rights and their limits.
 */

#include <librefall.h>
#include <libregnum.h>

#include <stdio.h>
#include <string.h>

#include "fixtures/lf-test-realm.h"
#include "fixtures/lf-test-maps.h"
#include "online/lf-server-bots-private.h"
#include "online/lf-online-peers-private.h"

#define ROOM "exterior:100,200"
#define OTHER_ROOM "exterior:101,200"

/* generous chat limits, so tests that talk a lot are not rate limited */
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
/* The vocabulary                                                     */

static void
test_vocabulary(void)
{
	g_auto(GStrv) commands = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *channel = NULL;
	LfRace race;
	LfMobileGender gender;
	LfOnlineEmote emote;
	LfOnlineRole role;
	guint variant;
	guint party;
	gboolean guest;
	guint low;
	guint high;
	guint32 flags;

	flags = lf_online_player_flags_pack(LF_RACE_NORD, LF_MOBILE_GENDER_FEMALE, 2,
	                                    LF_ONLINE_EMOTE_BOW, 7, LF_ONLINE_ROLE_MODERATOR, TRUE);
	g_assert_true(lf_online_player_flags_unpack(flags, &race, &gender, &variant, &emote, &party,
	                                            &role, &guest));
	g_assert_cmpint(race, ==, LF_RACE_NORD);
	g_assert_cmpint(gender, ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpuint(variant, ==, 2);
	g_assert_cmpint(emote, ==, LF_ONLINE_EMOTE_BOW);
	g_assert_cmpuint(party, ==, 7);
	g_assert_cmpint(role, ==, LF_ONLINE_ROLE_MODERATOR);
	g_assert_true(guest);
	/* bad data from another client reads as the defaults */
	g_assert_false(lf_online_player_flags_unpack(0xffffffffu, &race, &gender, NULL, &emote, NULL,
	                                             &role, NULL));
	g_assert_cmpint(race, ==, LF_RACE_NONE);
	g_assert_cmpint(gender, ==, LF_MOBILE_GENDER_UNSPECIFIED);
	g_assert_cmpint(emote, ==, LF_ONLINE_EMOTE_NONE);
	g_assert_cmpint(role, ==, LF_ONLINE_ROLE_PLAYER);
	g_assert_cmpuint(lf_online_player_flags_pack((LfRace)99, (LfMobileGender)9, 9,
	                                             (LfOnlineEmote)200, 999, (LfOnlineRole)7, FALSE) &
	                 0x0fu, ==, 0);

	g_assert_true(lf_online_text_is_clean("Hail, traveller! \xc3\xa9", 64));
	g_assert_false(lf_online_text_is_clean("two\nlines", 64));
	g_assert_false(lf_online_text_is_clean("bidi \xe2\x80\xae trick", 64));
	g_assert_false(lf_online_text_is_clean("zero\xe2\x80\x8bwidth", 64));
	g_assert_false(lf_online_text_is_clean("bell\x07", 64));
	g_assert_false(lf_online_text_is_clean("\xff\xfe", 64));
	g_assert_false(lf_online_text_is_clean("long enough", 4));
	g_assert_false(lf_online_text_is_clean(NULL, 4));

	channel = lf_online_channel_name_normalize("LFG_Daggerfall");
	g_assert_cmpstr(channel, ==, "lfg_daggerfall");
	g_assert_null(lf_online_channel_name_normalize("has space"));
	g_assert_null(lf_online_channel_name_normalize(""));
	g_assert_null(lf_online_channel_name_normalize("a-very-long-channel-name-indeed"));

	line = lf_online_emote_describe(LF_ONLINE_EMOTE_WAVE, "Wren", "Old Dorn");
	g_assert_cmpstr(line, ==, "Wren waves at Old Dorn.");
	g_clear_pointer(&line, g_free);
	line = lf_online_emote_describe(LF_ONLINE_EMOTE_BOW, "Wren", "");
	g_assert_cmpstr(line, ==, "Wren bows.");
	g_clear_pointer(&line, g_free);
	/* a percent sign in a name is a name, not a format */
	line = lf_online_emote_describe(LF_ONLINE_EMOTE_CRY, "100%s", "x%n");
	g_assert_cmpstr(line, ==, "100%s weeps on x%n's shoulder.");

	g_assert_true(lf_online_roll_parse("", &low, &high));
	g_assert_cmpuint(low, ==, 1);
	g_assert_cmpuint(high, ==, 100);
	g_assert_true(lf_online_roll_parse("20", &low, &high));
	g_assert_cmpuint(high, ==, 20);
	g_assert_true(lf_online_roll_parse(" 3 - 18 ", &low, &high));
	g_assert_cmpuint(low, ==, 3);
	g_assert_cmpuint(high, ==, 18);
	g_assert_false(lf_online_roll_parse("18-3", &low, &high));
	g_assert_false(lf_online_roll_parse("0", &low, &high));
	g_assert_false(lf_online_roll_parse("1-2000000", &low, &high));
	g_assert_false(lf_online_roll_parse("d20", &low, &high));

	commands = lf_online_presence_list_commands();
	g_assert_true(g_strv_contains((const gchar * const *)commands, "w"));
	g_assert_true(g_strv_contains((const gchar * const *)commands, "wave"));
	g_assert_true(g_strv_contains((const gchar * const *)commands, "roll"));
	g_assert_true(g_strv_contains((const gchar * const *)commands, "kick"));
	g_assert_true(lf_online_presence_is_command("/Dance"));
	g_assert_false(lf_online_presence_is_command("cast"));
	g_assert_false(lf_online_presence_is_command("none"));

	/* offline: nothing is sent, the reason is said */
	{
		g_autoptr(LfOnlineClient) client = lf_online_client_new();
		LfOnlinePresence *presence = lf_online_client_get_presence(client);
		g_autoptr(GError) error = NULL;

		g_assert_false(lf_online_presence_execute(presence, "hello", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		g_assert_false(lf_online_presence_execute(presence, "/cast Heal", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
		g_assert_false(lf_online_presence_execute(presence, "/w", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_false(lf_online_presence_execute(presence, "/roll 9-1", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		/* a channel command alone switches the channel */
		g_assert_true(lf_online_presence_execute(presence, "/y", &error));
		g_assert_cmpint(lf_online_presence_get_channel(presence, NULL), ==, LF_ONLINE_CHAT_YELL);
		g_assert_true(lf_online_presence_execute(presence, "/c LFG", &error));
		{
			const gchar *name;

			g_assert_cmpint(lf_online_presence_get_channel(presence, &name), ==,
			                LF_ONLINE_CHAT_CUSTOM);
			g_assert_cmpstr(name, ==, "lfg");
		}
	}
}

/* the presence messages' validation, both directions */
static void
test_protocol(void)
{
	g_autoptr(GError) error = NULL;
	static const struct {
		guint        opcode;
		const gchar *payload;
		gboolean     valid;
	} cases[] = {
		{ LF_ONLINE_OPCODE_APPEARANCE, "(byte 3, byte 1, byte 2)", TRUE },
		{ LF_ONLINE_OPCODE_APPEARANCE, "(byte 9, byte 1, byte 2)", FALSE },
		{ LF_ONLINE_OPCODE_APPEARANCE, "(byte 3, byte 3, byte 2)", FALSE },
		/* M21 integration: the worn looks */
		{ LF_ONLINE_OPCODE_LOOKS, "([('head', 'g2.t102.m513.v0'), ('cloak1', 'hidden.cloak')],)", TRUE },
		{ LF_ONLINE_OPCODE_LOOKS, "(@a(ss) [],)", TRUE },
		{ LF_ONLINE_OPCODE_LOOKS, "([('head', '')],)", FALSE },
		{ LF_ONLINE_OPCODE_LOOKS, "([('', 'g2.t102.m513.v0')],)", FALSE },
		{ LF_ONLINE_OPCODE_PEER_LOOKS, "(uint64 7, [('head', 'g2.t102.m513.v0')])", TRUE },
		{ LF_ONLINE_OPCODE_CHAT, "(byte 0, '', 'hello')", TRUE },
		{ LF_ONLINE_OPCODE_CHAT, "(byte 2, 'Old Dorn', 'psst')", TRUE },
		{ LF_ONLINE_OPCODE_CHAT, "(byte 0, '', '')", FALSE },
		{ LF_ONLINE_OPCODE_CHAT, "(byte 7, '', 'I am the system')", FALSE },
		{ LF_ONLINE_OPCODE_CHAT, "(byte 0, '', 'line\\nbreak')", FALSE },
		{ LF_ONLINE_OPCODE_EMOTE, "(byte 1, '')", TRUE },
		{ LF_ONLINE_OPCODE_EMOTE, "(byte 0, '')", FALSE },
		{ LF_ONLINE_OPCODE_EMOTE, "(byte 99, '')", FALSE },
		{ LF_ONLINE_OPCODE_ROLL, "(uint32 1, uint32 6)", TRUE },
		{ LF_ONLINE_OPCODE_ROLL, "(uint32 6, uint32 1)", FALSE },
		{ LF_ONLINE_OPCODE_ROLL, "(uint32 1, uint32 2000000)", FALSE },
		{ LF_ONLINE_OPCODE_SOCIAL, "(byte 0, 'Wren', '')", TRUE },
		{ LF_ONLINE_OPCODE_SOCIAL, "(byte 42, 'Wren', '')", FALSE },
		{ LF_ONLINE_OPCODE_MODERATE, "(byte 1, 'Wren', uint32 10, 'shouting')", TRUE },
		{ LF_ONLINE_OPCODE_MODERATE, "(byte 1, 'Wren', uint32 99999999, '')", FALSE },
		{ LF_ONLINE_OPCODE_CHAT_LINE, "(byte 0, 'Wren', '', 'hi', int64 1, uint64 3)", TRUE },
		{ LF_ONLINE_OPCODE_CHAT_LINE, "(byte 0, 'x', '', 'hi', int64 1, uint64 3)", FALSE },
		{ LF_ONLINE_OPCODE_ROLL_RESULT, "(uint64 1, 'Wren', uint32 1, uint32 6, uint32 4)", TRUE },
		{ LF_ONLINE_OPCODE_ROLL_RESULT, "(uint64 1, 'Wren', uint32 1, uint32 6, uint32 9)", FALSE },
		{ LF_ONLINE_OPCODE_ROSTER, "([('Wren', 'exterior:1,2', '', uint64 4, byte 0, byte 1)],)", TRUE },
		{ LF_ONLINE_OPCODE_ROSTER, "([('Wren', 'nowhere', '', uint64 4, byte 0, byte 1)],)", FALSE },
		{ LF_ONLINE_OPCODE_ROSTER, "([('Wren', '', '', uint64 4, byte 5, byte 1)],)", FALSE },
		{ LF_ONLINE_OPCODE_PRESENCE, "(byte 1, ('Wren', '', '', uint64 0, byte 0, byte 0))", TRUE },
		{ LF_ONLINE_OPCODE_FRIENDS, "([('Wren', byte 2, '', true)],)", TRUE },
		{ LF_ONLINE_OPCODE_FRIENDS, "([('Wren', byte 9, '', true)],)", FALSE },
		{ LF_ONLINE_OPCODE_SOCIAL_EVENT, "(byte 3, 'Wren', '')", TRUE },
		{ LF_ONLINE_OPCODE_SOCIAL_EVENT, "(byte 30, 'Wren', '')", FALSE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GVariant) payload = NULL;
		gboolean ok;

		payload = g_variant_parse(G_VARIANT_TYPE(lf_online_opcode_get_signature(cases[i].opcode)),
		                          cases[i].payload, NULL, NULL, &error);
		g_assert_no_error(error);
		ok = lf_online_validate(cases[i].opcode, payload, &error);
		if (ok != cases[i].valid)
			g_error("case %u (%s %s): expected %s", i,
			        lf_enum_to_nick(LF_TYPE_ONLINE_OPCODE, (gint)cases[i].opcode),
			        cases[i].payload, cases[i].valid ? "valid" : "refused");
		g_clear_error(&error);
	}
	/* the directions: a client cannot send a chat line as the server */
	g_assert_true(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_CHAT));
	g_assert_false(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_CHAT_LINE));
	g_assert_cmpuint(lf_online_opcode_get_limit(LF_ONLINE_OPCODE_ROLL), ==, 16);
}

/* ------------------------------------------------------------------ */
/* Peers and name plates                                              */

typedef struct {
	LfOnlineClient *viewer;
	const gchar    *name;
	guint32         flags_mask;
	guint32         flags;
	gdouble         x;
} PeerWait;

static gboolean
peer_seen(gpointer data)
{
	g_autoptr(GArray) ids = NULL;
	PeerWait *wait;
	guint i;

	wait = (PeerWait *)data;
	ids = lf_online_client_list_entities(wait->viewer);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		gdouble position[3];
		guint32 flags;

		if (!lf_online_client_get_entity(wait->viewer, g_array_index(ids, guint64, i), &kind, &name,
		                                 position, NULL, &flags))
			continue;
		if (kind == LF_ONLINE_ENTITY_PLAYER && g_strcmp0(name, wait->name) == 0 &&
		    (flags & wait->flags_mask) == wait->flags && position[0] >= wait->x - 0.01)
			return TRUE;
	}
	return FALSE;
}

/* M21 integration: a client holds @count worn looks of @entity */
typedef struct {
	LfOnlineClient *client;
	guint64         entity;
	gsize           count;
} LooksWait;

static gboolean
looks_seen(gpointer data)
{
	LooksWait *wait;
	GVariant *looks;

	wait = (LooksWait *)data;
	looks = lf_online_presence_get_peer_looks(lf_online_client_get_presence(wait->client), wait->entity);
	return looks != NULL && g_variant_n_children(looks) == wait->count;
}

/* peer-body-draw: counts the bodies offered, draws none of its own */
static gboolean
count_offer(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(*(guint *)user_data)++;
	return FALSE;
}

static void
test_peers(void)
{
	LfTrRealm realm;
	LfOnlineClient *wren;
	LfOnlineClient *dorn;
	LfOnlinePresence *seen;
	LfOnlinePeers *peers;
	LfPlayerBody *body;
	PeerWait wait;
	guint64 wren_entity;
	gfloat origin[3] = { 1000.0f, 0.0f, 2000.0f };
	g_autofree gchar *plate = NULL;
	gint breton_archive;
	gint nord_archive;

	if (!lf_tr_setup(&realm, talkative))
		return;
	wren = lf_tr_guest(&realm, "Wren");
	dorn = lf_tr_guest(&realm, "Old Dorn");
	lf_tr_enter(&realm, wren, ROOM, 10.0, 0.0, 10.0);
	lf_tr_enter(&realm, dorn, ROOM, 12.0, 0.0, 10.0);

	/* Wren's look reaches Dorn in the body's flags */
	lf_online_presence_set_appearance(lf_online_client_get_presence(wren), LF_RACE_NORD,
	                                  LF_MOBILE_GENDER_FEMALE, 1);
	wait.viewer = dorn;
	wait.name = "Wren";
	wait.flags_mask = 0xffu;
	wait.flags = lf_online_player_flags_pack(LF_RACE_NORD, LF_MOBILE_GENDER_FEMALE, 1,
	                                         LF_ONLINE_EMOTE_NONE, 0, LF_ONLINE_ROLE_PLAYER,
	                                         FALSE) & 0xffu;
	wait.x = 10.0;
	g_assert_true(lf_tr_run_until(&realm, peer_seen, &wait, 10.0));

	/* she walks; he sees it */
	lf_online_client_update_position(wren, 13.0, 0.0, 10.0, 90.0);
	wait.x = 12.9;
	g_assert_true(lf_tr_run_until(&realm, peer_seen, &wait, 10.0));

	/* the body: the Nord woman's townsfolk archive, not the default's */
	peers = lf_online_peers_new();
	lf_online_peers_update(peers, dorn, origin, 0.1);
	g_assert_cmpuint(lf_online_peers_get_count(peers), ==, 1);
	wren_entity = lf_server_get_player_entity(realm.server, lf_online_client_get_account(wren));
	g_assert_cmpuint(wren_entity, !=, 0);
	body = lf_online_peers_get_body(peers, wren_entity);
	g_assert_nonnull(body);
	{
		gfloat feet[3];
		g_autoptr(LfPlayerBody) breton = lf_player_body_new();
		g_autoptr(LfPlayerBody) nord = lf_player_body_new();

		lf_player_body_get_position(body, feet, NULL);
		g_assert_cmpfloat_with_epsilon(feet[0], 1013.0f, 0.5f);
		g_assert_cmpfloat_with_epsilon(feet[2], 2010.0f, 0.5f);
		lf_player_body_set_character(breton, LF_RACE_BRETON, LF_MOBILE_GENDER_MALE, 0);
		lf_player_body_set_character(nord, LF_RACE_NORD, LF_MOBILE_GENDER_FEMALE, 1);
		breton_archive = lf_player_body_get_archive(breton);
		nord_archive = lf_player_body_get_archive(nord);
		g_assert_cmpint(lf_player_body_get_archive(body), ==, nord_archive);
		g_assert_cmpint(nord_archive, !=, breton_archive);
	}

	/* the name plate: the roster's name, the staff's mark comes later */
	seen = lf_online_client_get_presence(dorn);
	plate = lf_online_peers_plate_text(peers, seen, wren_entity);
	g_assert_cmpstr(plate, ==, "Wren");
	g_assert_nonnull(lf_online_presence_find_entity(seen, wren_entity));
	/* a draw without assets offers the body to the hook only */
	g_assert_cmpuint(lf_online_peers_draw(peers, NULL, NULL, NULL, origin), ==, 0);
	/* the gaps batch 2 integration: offered from afar, not from inside it */
	{
		g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
		gfloat feet[3];
		gfloat eye[3];
		guint offered;

		offered = 0;
		lf_hook_bus_connect(hooks, LF_HOOK_PEER_BODY_DRAW, count_offer, &offered, NULL, 0);
		lf_player_body_get_position(body, feet, NULL);
		eye[0] = feet[0] + 5.0f;
		eye[1] = feet[1] + 1.6f;
		eye[2] = feet[2];
		lf_online_peers_draw(peers, NULL, hooks, NULL, eye);
		g_assert_cmpuint(offered, ==, 1);
		eye[0] = feet[0] + LF_ONLINE_PEERS_NEAR * 0.5f;
		lf_online_peers_draw(peers, NULL, hooks, NULL, eye);
		g_assert_cmpuint(offered, ==, 1);
	}

	/* M21 integration: her worn looks (transmog) reach Dorn, keyed by her
	 * body; a client logging in later gets them at once */
	{
		g_autofree gchar *text = NULL;
		LfOnlineClient *late;
		LooksWait looks;

		lf_online_presence_set_looks(lf_online_client_get_presence(wren),
		                             g_variant_new_parsed("[('head', 'g2.t102.m513.v0'), ('cloak1', 'hidden.cloak')]"));
		looks.client = dorn;
		looks.entity = wren_entity;
		looks.count = 2;
		g_assert_true(lf_tr_run_until(&realm, looks_seen, &looks, 10.0));
		text = lf_online_peers_looks_text(seen, wren_entity);
		g_assert_cmpstr(text, ==, "head=g2.t102.m513.v0;cloak1=hidden.cloak");
		late = lf_tr_guest(&realm, "Late Lyra");
		looks.client = late;
		g_assert_true(lf_tr_run_until(&realm, looks_seen, &looks, 10.0));
		/* she takes the cloak off: one entry left */
		lf_online_presence_set_looks(lf_online_client_get_presence(wren),
		                             g_variant_new_parsed("[('head', 'g2.t102.m513.v0')]"));
		looks.client = dorn;
		looks.count = 1;
		g_assert_true(lf_tr_run_until(&realm, looks_seen, &looks, 10.0));
		/* a list the wire refuses is never sent: Dorn keeps the last */
		lf_online_presence_set_looks(lf_online_client_get_presence(wren),
		                             g_variant_new_parsed("[('head', '')]"));
		lf_tr_run_for(&realm, 0.3);
		g_assert_true(looks_seen(&looks));
	}

	/* she leaves the room: her body goes */
	lf_tr_enter(&realm, wren, OTHER_ROOM, 1.0, 0.0, 1.0);
	lf_tr_run_for(&realm, 0.5);
	lf_online_peers_update(peers, dorn, origin, 0.1);
	g_assert_cmpuint(lf_online_peers_get_count(peers), ==, 0);
	lf_online_peers_free(peers);
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The roster                                                         */

typedef struct {
	LfOnlineClient *client;
	guint           count;
	const gchar    *name;
	const gchar    *room;
} RosterWait;

static gboolean
roster_is(gpointer data)
{
	g_autoptr(GPtrArray) roster = NULL;
	RosterWait *wait;

	wait = (RosterWait *)data;
	roster = lf_online_presence_get_roster(lf_online_client_get_presence(wait->client));
	if (roster->len != wait->count)
		return FALSE;
	if (wait->name != NULL) {
		LfOnlineRosterEntry *entry;

		entry = lf_online_presence_find_player(lf_online_client_get_presence(wait->client),
		                                       wait->name);
		return entry != NULL && g_strcmp0(lf_online_roster_entry_get_room(entry), wait->room) == 0;
	}
	return TRUE;
}

static void
test_roster(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfOnlineRosterEntry *entry;
	RosterWait wait;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	b = lf_tr_guest(&realm, "Old Dorn");
	c = lf_tr_guest(&realm, "Ash");

	wait.client = a;
	wait.count = 3;
	wait.name = NULL;
	g_assert_true(lf_tr_run_until(&realm, roster_is, &wait, 10.0));

	/* a room change shows on the others' rosters, with the same-room mark */
	lf_tr_enter(&realm, b, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, a, ROOM, 1.0, 0.0, 0.0);
	wait.name = "Old Dorn";
	wait.room = ROOM;
	g_assert_true(lf_tr_run_until(&realm, roster_is, &wait, 10.0));
	lf_tr_run_for(&realm, 0.3);
	entry = lf_online_presence_find_player(lf_online_client_get_presence(a), "old dorn");
	g_assert_nonnull(entry);
	g_assert_true((lf_online_roster_entry_get_flags(entry) & LF_ONLINE_ROSTER_SAME_ROOM) != 0);
	g_assert_true((lf_online_roster_entry_get_flags(entry) & LF_ONLINE_ROSTER_GUEST) != 0);
	g_assert_cmpstr(lf_online_roster_entry_get_guild_tag(entry), ==, "");
	g_assert_cmpuint(lf_online_roster_entry_get_entity(entry), ==,
	                 lf_server_get_player_entity(realm.server, lf_online_client_get_account(b)));

	/* a leave */
	lf_online_client_disconnect(c);
	wait.count = 2;
	wait.name = NULL;
	g_assert_true(lf_tr_run_until(&realm, roster_is, &wait, 10.0));
	g_assert_null(lf_online_presence_find_player(lf_online_client_get_presence(a), "Ash"));

	/* /who writes the roster into the log */
	g_assert_true(execute(a, "/who dorn"));
	g_assert_cmpuint(lf_tr_count_lines(a, "1 online: Old Dorn"), ==, 1);
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Chat channels                                                      */

static void
test_say_yell(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *near;
	LfOnlineClient *far;
	LfOnlineClient *away;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	near = lf_tr_guest(&realm, "Old Dorn");
	far = lf_tr_guest(&realm, "Ash");
	away = lf_tr_guest(&realm, "Bram");
	lf_tr_enter(&realm, a, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, near, ROOM, 10.0, 0.0, 0.0);
	/* beyond the default say-distance of 40 */
	lf_tr_enter(&realm, far, ROOM, 0.0, 0.0, 300.0);
	lf_tr_enter(&realm, away, OTHER_ROOM, 0.0, 0.0, 0.0);

	g_assert_true(execute(a, "Well met"));
	g_assert_true(lf_tr_wait_line(&realm, near, "Wren says: Well met", 1));
	g_assert_true(lf_tr_wait_line(&realm, a, "Wren says: Well met", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(far, "Well met"), ==, 0);
	g_assert_cmpuint(lf_tr_count_lines(away, "Well met"), ==, 0);
	/* the sender's own copy is marked */
	{
		g_autoptr(GPtrArray) lines = lf_online_presence_get_lines(lf_online_client_get_presence(a));
		LfOnlineChatLine *last = g_ptr_array_index(lines, lines->len - 1);

		g_assert_true(lf_online_chat_line_is_outgoing(last));
		g_assert_cmpint(lf_online_chat_line_get_channel(last), ==, LF_ONLINE_CHAT_SAY);
		g_assert_cmpuint(lf_online_chat_line_get_entity(last), !=, 0);
	}

	/* a yell reaches the whole room, not another one */
	g_assert_true(execute(a, "/y To arms"));
	g_assert_true(lf_tr_wait_line(&realm, far, "Wren yells: To arms", 1));
	g_assert_true(lf_tr_wait_line(&realm, near, "Wren yells: To arms", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(away, "To arms"), ==, 0);

	/* nowhere yet: refused */
	{
		LfOnlineClient *lost = lf_tr_guest(&realm, "Lost Soul");

		g_assert_true(execute(lost, "hello?"));
		g_assert_true(lf_tr_wait_line(&realm, lost, "You are not anywhere yet.", 1));
	}
	lf_tr_teardown(&realm);
}

static void
test_whisper(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	b = lf_tr_guest(&realm, "Old Dorn");
	c = lf_tr_guest(&realm, "Ash");
	/* whispers need no room; the roster gives the name with a space */
	lf_tr_run_for(&realm, 0.3);

	g_assert_true(execute(a, "/w old dorn meet me at the docks"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Wren whispers: meet me at the docks", 1));
	g_assert_true(lf_tr_wait_line(&realm, a, "To Old Dorn: meet me at the docks", 1));
	lf_tr_run_for(&realm, 0.2);
	g_assert_cmpuint(lf_tr_count_lines(c, "docks"), ==, 0);
	g_assert_cmpstr(lf_online_presence_get_reply_target(lf_online_client_get_presence(b)), ==,
	                "Wren");

	/* /r answers the last whisperer; quotes work too */
	g_assert_true(execute(b, "/r on my way"));
	g_assert_true(lf_tr_wait_line(&realm, a, "Old Dorn whispers: on my way", 1));
	g_assert_true(execute(c, "/tell \"Old Dorn\" hi"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Ash whispers: hi", 1));

	/* nobody of that name, and oneself */
	g_assert_true(execute(a, "/w Nobody hello"));
	g_assert_true(lf_tr_wait_line(&realm, a, "No player called Nobody is online.", 1));
	g_assert_true(execute(a, "/w Wren hello me"));
	g_assert_true(lf_tr_wait_line(&realm, a, "You whisper to yourself.", 1));
	lf_tr_teardown(&realm);
}

static void
test_channels(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	g_auto(GStrv) channels = NULL;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	b = lf_tr_guest(&realm, "Old Dorn");
	c = lf_tr_guest(&realm, "Ash");
	lf_tr_run_for(&realm, 0.3);
	/* everyone starts in realm and trade */
	channels = lf_online_presence_get_channels(lf_online_client_get_presence(a));
	g_assert_cmpuint(g_strv_length(channels), ==, 2);

	g_assert_true(execute(a, "/g hello realm"));
	g_assert_true(lf_tr_wait_line(&realm, b, "[Realm] Wren: hello realm", 1));
	g_assert_true(lf_tr_wait_line(&realm, c, "[Realm] Wren: hello realm", 1));

	/* Dorn leaves trade: he hears no more of it */
	g_assert_true(execute(b, "/leave trade"));
	g_assert_true(lf_tr_wait_line(&realm, b, "You left trade.", 1));
	g_assert_true(execute(a, "/trade selling a silver sword"));
	g_assert_true(lf_tr_wait_line(&realm, c, "[Trade] Wren: selling a silver sword", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(b, "silver sword"), ==, 0);
	/* not in it: refused */
	g_assert_true(execute(b, "/trade anyone?"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Join the trade channel first", 1));

	/* a custom channel */
	g_assert_true(execute(a, "/join LFG"));
	g_assert_true(execute(c, "/join lfg"));
	g_assert_true(lf_tr_wait_line(&realm, a, "You joined lfg.", 1));
	g_assert_true(lf_tr_wait_line(&realm, c, "You joined lfg.", 1));
	g_assert_true(execute(a, "/c lfg need a healer"));
	g_assert_true(lf_tr_wait_line(&realm, c, "[lfg] Wren: need a healer", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(b, "healer"), ==, 0);
	g_assert_true(execute(b, "/c lfg me!"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Join the lfg channel first", 1));
	g_assert_true(execute(a, "/join bad!name"));
	g_assert_true(lf_tr_wait_line(&realm, a, "Channel names are", 1));
	lf_tr_teardown(&realm);
}

/* the party slot of U16.3: Wren and Dorn are a party, slot 3 */
static gchar **
test_party(
	LfServerSocial *social,
	const gchar    *account,
	guint          *slot,
	gpointer        user_data
){
	const gchar *const *members;

	(void)social;
	members = (const gchar *const *)user_data;
	if (!g_strv_contains(members, account))
		return NULL;
	*slot = 3;
	return g_strdupv((gchar **)members);
}

static gboolean
party_slot_seen(gpointer data)
{
	g_autoptr(GArray) ids = NULL;
	LfOnlineClient *client;
	guint i;

	client = LF_ONLINE_CLIENT(data);
	ids = lf_online_client_list_entities(client);
	for (i = 0; i < ids->len; i++) {
		guint32 flags;
		guint slot;

		if (lf_online_client_get_entity(client, g_array_index(ids, guint64, i), NULL, NULL, NULL,
		                                NULL, &flags)) {
			lf_online_player_flags_unpack(flags, NULL, NULL, NULL, NULL, &slot, NULL, NULL);
			if (slot == 3)
				return TRUE;
		}
	}
	return FALSE;
}

static void
test_party_chat(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	gchar *members[3];

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	b = lf_tr_guest(&realm, "Old Dorn");
	c = lf_tr_guest(&realm, "Ash");

	/* no groups yet: refused */
	g_assert_true(execute(a, "/p anyone?"));
	g_assert_true(lf_tr_wait_line(&realm, a, "You are not in a party.", 1));

	members[0] = g_strdup(lf_online_client_get_account(a));
	members[1] = g_strdup(lf_online_client_get_account(b));
	members[2] = NULL;
	lf_server_social_set_party_func(lf_server_get_social(realm.server), test_party,
	                                g_strdupv(members), (GDestroyNotify)g_strfreev);
	g_free(members[0]);
	g_free(members[1]);
	g_assert_true(execute(a, "/party pull the lever"));
	g_assert_true(lf_tr_wait_line(&realm, b, "[Party] Wren: pull the lever", 1));
	g_assert_true(lf_tr_wait_line(&realm, a, "[Party] Wren: pull the lever", 1));
	lf_tr_run_for(&realm, 0.2);
	g_assert_cmpuint(lf_tr_count_lines(c, "lever"), ==, 0);

	/* the colour slot reaches the bodies' flags */
	lf_tr_enter(&realm, a, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, b, ROOM, 2.0, 0.0, 0.0);
	g_assert_true(lf_tr_run_until(&realm, party_slot_seen, b, 10.0));
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Ignores, mutes and limits                                          */

static void
test_ignore(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Pest");
	b = lf_tr_guest(&realm, "Old Dorn");
	c = lf_tr_guest(&realm, "Ash");
	lf_tr_enter(&realm, a, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, b, ROOM, 1.0, 0.0, 0.0);
	lf_tr_enter(&realm, c, ROOM, 2.0, 0.0, 0.0);

	g_assert_true(execute(b, "/ignore Pest"));
	g_assert_true(lf_tr_wait_line(&realm, b, "You ignore Pest.", 1));
	g_assert_true(execute(a, "buy my wares"));
	g_assert_true(execute(a, "/w Old Dorn buy my wares"));
	g_assert_true(execute(a, "/wave Old Dorn"));
	g_assert_true(execute(a, "/roll"));
	g_assert_true(lf_tr_wait_line(&realm, c, "Pest says: buy my wares", 1));
	g_assert_true(lf_tr_wait_line(&realm, c, "Pest rolls", 1));
	lf_tr_run_for(&realm, 0.4);
	g_assert_cmpuint(lf_tr_count_lines(b, "Pest"), ==, 1);    /* "You ignore Pest." only */
	/* the whisperer learns nothing of it */
	g_assert_cmpuint(lf_tr_count_lines(a, "To Old Dorn: buy my wares"), ==, 1);
	{
		g_autoptr(GPtrArray) friends = lf_online_presence_get_friends(lf_online_client_get_presence(b));

		g_assert_cmpuint(friends->len, ==, 1);
		g_assert_cmpint(lf_online_friend_get_state(g_ptr_array_index(friends, 0)), ==,
		                LF_ONLINE_FRIEND_IGNORED);
	}

	g_assert_true(execute(b, "/unignore pest"));
	g_assert_true(lf_tr_wait_line(&realm, b, "You no longer ignore Pest.", 1));
	g_assert_true(execute(a, "still selling"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Pest says: still selling", 1));
	g_assert_true(execute(b, "/ignore Old Dorn"));
	g_assert_true(lf_tr_wait_line(&realm, b, "You cannot ignore yourself.", 1));
	lf_tr_teardown(&realm);
}

static void
test_limits(void)
{
	static const gchar *const settings[] = {
		"chat-burst", "3", "chat-rate", "0.01", "flood-mute", "60", "chat-max-length", "20",
		NULL
	};
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfServerSocial *social;
	guint i;

	if (!lf_tr_setup(&realm, settings))
		return;
	a = lf_tr_guest(&realm, "Wren");
	b = lf_tr_guest(&realm, "Old Dorn");
	lf_tr_enter(&realm, a, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, b, ROOM, 1.0, 0.0, 0.0);
	social = lf_server_get_social(realm.server);

	/* too long (in characters) */
	g_assert_true(execute(a, "this line is far too long for the limit"));
	g_assert_true(lf_tr_wait_line(&realm, a, "That line is too long.", 1));

	/* a burst of three, then drops, then the flood mute */
	for (i = 0; i < 16; i++) {
		g_autofree gchar *line = g_strdup_printf("spam %u", i);

		g_assert_true(execute(a, line));
	}
	g_assert_true(lf_tr_wait_line(&realm, a, "You are muted until", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(b, "spam"), <=, 3);
	g_assert_cmpuint(lf_tr_count_lines(a, "You are speaking too fast."), >=, 1);
	g_assert_cmpuint(lf_server_social_get_dropped(social), >=, 10);
	g_assert_cmpint(lf_server_social_get_mute(social, lf_online_client_get_account(a), NULL), >, 0);
	g_assert_true(lf_online_presence_is_muted(lf_online_client_get_presence(a)));

	/* a hostile frame: a control character the encoder would refuse */
	{
		g_autoptr(GVariant) payload = NULL;
		g_autoptr(GBytes) data = NULL;
		g_autoptr(GBytes) frame = NULL;
		g_autoptr(GError) error = NULL;

		payload = g_variant_ref_sink(g_variant_new("(yss)", (guint8)0, "", "evil\x1b[2J"));
		data = g_variant_get_data_as_bytes(payload);
		frame = lrg_mmo_protocol_encode(LF_ONLINE_OPCODE_CHAT, 999, data, FALSE, &error);
		g_assert_no_error(error);
		g_assert_true(lf_online_client_send_raw(b, frame));
		lf_tr_run_for(&realm, 0.6);
		g_assert_cmpint(lf_online_client_get_state(b), !=, LF_ONLINE_STATE_ONLINE);
	}
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Emotes and dice                                                    */

typedef struct {
	LfOnlineClient *client;
	LfOnlineEmote   emote;
} PoseWait;

static gboolean
pose_seen(gpointer data)
{
	g_autoptr(GArray) ids = NULL;
	PoseWait *wait;
	guint i;

	wait = (PoseWait *)data;
	ids = lf_online_client_list_entities(wait->client);
	for (i = 0; i < ids->len; i++) {
		guint32 flags;
		LfOnlineEmote emote;

		if (lf_online_client_get_entity(wait->client, g_array_index(ids, guint64, i), NULL, NULL,
		                                NULL, NULL, &flags)) {
			lf_online_player_flags_unpack(flags, NULL, NULL, NULL, &emote, NULL, NULL, NULL);
			if (emote == wait->emote)
				return TRUE;
		}
	}
	return FALSE;
}

static guint
last_roll(
	LfOnlineClient *client,
	const gchar    *prefix
){
	g_autoptr(GPtrArray) lines = NULL;
	guint value;
	gint i;

	lines = lf_online_presence_get_lines(lf_online_client_get_presence(client));
	for (i = (gint)lines->len - 1; i >= 0; i--) {
		const gchar *text;

		text = lf_online_chat_line_get_text(g_ptr_array_index(lines, (guint)i));
		if (g_str_has_prefix(text, prefix) && sscanf(text + strlen(prefix), "%u", &value) == 1)
			return value;
	}
	return 0;
}

static void
test_emotes_dice(void)
{
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	PoseWait pose;
	guint i;
	gboolean varied;
	guint first;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	b = lf_tr_guest(&realm, "Old Dorn");
	lf_tr_enter(&realm, a, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, b, ROOM, 3.0, 0.0, 0.0);

	g_assert_true(execute(a, "/wave Old Dorn"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Wren waves at Old Dorn.", 1));
	g_assert_true(lf_tr_wait_line(&realm, a, "Wren waves at Old Dorn.", 1));
	pose.client = b;
	pose.emote = LF_ONLINE_EMOTE_WAVE;
	g_assert_true(lf_tr_run_until(&realm, pose_seen, &pose, 5.0));
	g_assert_true(execute(a, "/dance"));
	g_assert_true(lf_tr_wait_line(&realm, b, "Wren dances.", 1));
	/* a target who is not there */
	g_assert_true(execute(a, "/bow Nobody"));
	g_assert_true(lf_tr_wait_line(&realm, a, "Nobody is not here.", 1));

	/* the server rolls once: everyone reads the same number in range */
	varied = FALSE;
	first = 0;
	for (i = 0; i < 12; i++) {
		guint mine;
		guint theirs;

		g_assert_true(execute(a, "/roll 1-6"));
		g_assert_true(lf_tr_wait_line(&realm, b, "Wren rolls", i + 1));
		g_assert_true(lf_tr_wait_line(&realm, a, "Wren rolls", i + 1));
		mine = last_roll(a, "Wren rolls ");
		theirs = last_roll(b, "Wren rolls ");
		g_assert_cmpuint(mine, ==, theirs);
		g_assert_cmpuint(mine, >=, 1);
		g_assert_cmpuint(mine, <=, 6);
		if (i == 0)
			first = mine;
		else if (mine != first)
			varied = TRUE;
	}
	/* twelve rolls of a die are not all alike (odds 1 in 6^11) */
	g_assert_true(varied);
	g_assert_cmpuint(lf_tr_count_lines(b, "(1-6)."), ==, 12);
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Friends                                                            */

typedef struct {
	LfOnlineClient      *client;
	const gchar         *name;
	LfOnlineFriendState  state;
	gboolean             online;
} FriendWait;

static gboolean
friend_is(gpointer data)
{
	g_autoptr(GPtrArray) friends = NULL;
	FriendWait *wait;
	guint i;

	wait = (FriendWait *)data;
	friends = lf_online_presence_get_friends(lf_online_client_get_presence(wait->client));
	for (i = 0; i < friends->len; i++) {
		LfOnlineFriend *friend = g_ptr_array_index(friends, i);

		if (g_strcmp0(lf_online_friend_get_display_name(friend), wait->name) == 0 &&
		    lf_online_friend_get_state(friend) == wait->state &&
		    lf_online_friend_is_online(friend) == wait->online)
			return TRUE;
	}
	return FALSE;
}

static void
test_friends(void)
{
	LfTrRealm realm;
	LfOnlineClient *alice;
	LfOnlineClient *bob;
	LfOnlineClient *guest;
	FriendWait wait;

	if (!lf_tr_setup(&realm, talkative))
		return;
	alice = lf_tr_account(&realm, "alice", "Alice");
	bob = lf_tr_account(&realm, "bob", "Bob");
	guest = lf_tr_guest(&realm, "Drifter");
	lf_tr_run_for(&realm, 0.3);

	/* a request, seen on both sides */
	g_assert_true(execute(alice, "/friend Bob"));
	g_assert_true(lf_tr_wait_line(&realm, bob, "Alice wants to be your friend", 1));
	wait.client = bob;
	wait.name = "Alice";
	wait.state = LF_ONLINE_FRIEND_INCOMING;
	wait.online = FALSE;
	g_assert_true(lf_tr_run_until(&realm, friend_is, &wait, 5.0));
	wait.client = alice;
	wait.name = "Bob";
	wait.state = LF_ONLINE_FRIEND_OUTGOING;
	g_assert_true(lf_tr_run_until(&realm, friend_is, &wait, 5.0));

	/* accepted: friends, online */
	g_assert_true(execute(bob, "/accept alice"));
	g_assert_true(lf_tr_wait_line(&realm, alice, "Bob is now your friend.", 1));
	wait.state = LF_ONLINE_FRIEND_FRIEND;
	wait.online = TRUE;
	g_assert_true(lf_tr_run_until(&realm, friend_is, &wait, 5.0));
	{
		LfOnlineRosterEntry *entry;

		lf_tr_run_for(&realm, 0.2);
		g_assert_true(execute(alice, "/who"));
		entry = lf_online_presence_find_player(lf_online_client_get_presence(alice), "Bob");
		g_assert_nonnull(entry);
	}

	/* guests keep no friends */
	g_assert_true(execute(guest, "/friend Alice"));
	g_assert_true(lf_tr_wait_line(&realm, guest, "Guests cannot keep a friend list.", 1));
	g_assert_true(execute(alice, "/friend Drifter"));
	g_assert_true(lf_tr_wait_line(&realm, alice, "Guests cannot keep a friend list.", 1));

	/* Bob goes: Alice is told; he comes back: told again */
	lf_online_client_disconnect(bob);
	g_assert_true(lf_tr_wait_line(&realm, alice, "Bob went offline.", 1));
	wait.online = FALSE;
	g_assert_true(lf_tr_run_until(&realm, friend_is, &wait, 5.0));
	g_assert_cmpint(lf_tr_connect(&realm, bob, LF_ONLINE_MODE_LOGIN, "bob", LF_TR_PASSWORD, "Bob"),
	                ==, LF_ONLINE_STATE_ONLINE);
	g_assert_true(lf_tr_wait_line(&realm, alice, "Bob is online.", 1));
	wait.client = bob;
	wait.name = "Alice";
	wait.online = TRUE;
	g_assert_true(lf_tr_run_until(&realm, friend_is, &wait, 5.0));

	/* kept across a restart of the server */
	lf_tr_restart(&realm);
	g_assert_cmpint(lf_tr_connect(&realm, alice, LF_ONLINE_MODE_LOGIN, "alice", LF_TR_PASSWORD,
	                              "Alice"), ==, LF_ONLINE_STATE_ONLINE);
	wait.client = alice;
	wait.name = "Bob";
	wait.online = FALSE;
	g_assert_true(lf_tr_run_until(&realm, friend_is, &wait, 5.0));

	/* ended, on both sides (Bob offline: his record changes) */
	g_assert_true(execute(alice, "/unfriend Bob"));
	g_assert_true(lf_tr_wait_line(&realm, alice, "Bob is no longer on your friend list.", 1));
	g_assert_cmpint(lf_tr_connect(&realm, bob, LF_ONLINE_MODE_LOGIN, "bob", LF_TR_PASSWORD, "Bob"),
	                ==, LF_ONLINE_STATE_ONLINE);
	lf_tr_run_for(&realm, 0.3);
	{
		g_autoptr(GPtrArray) friends = lf_online_presence_get_friends(lf_online_client_get_presence(bob));

		g_assert_cmpuint(friends->len, ==, 0);
	}
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Moderation                                                         */

static gboolean
refused(gpointer data)
{
	return lf_online_client_get_state(LF_ONLINE_CLIENT(data)) == LF_ONLINE_STATE_REFUSED;
}

static void
test_moderation(void)
{
	LfTrRealm realm;
	LfOnlineClient *mod;
	LfOnlineClient *admin;
	LfOnlineClient *player;
	LfOnlineClient *rowdy;
	LfServerSocial *social;
	g_autofree gchar *answer = NULL;
	g_autoptr(GArray) open = NULL;
	const gchar *message;

	if (!lf_tr_setup(&realm, talkative))
		return;
	social = lf_server_get_social(realm.server);
	mod = lf_tr_account(&realm, "warden", "Warden");
	admin = lf_tr_account(&realm, "keeper", "Keeper");
	player = lf_tr_account(&realm, "wren", "Wren");
	rowdy = lf_tr_guest(&realm, "Rowdy");
	lf_tr_enter(&realm, player, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, rowdy, ROOM, 1.0, 0.0, 0.0);

	/* roles through the console (an admin itself) */
	answer = lf_server_social_console(social, "role Warden moderator");
	g_assert_cmpstr(answer, ==, "Warden is now moderator.");
	g_clear_pointer(&answer, g_free);
	answer = lf_server_social_console(social, "role keeper admin");
	g_assert_cmpstr(answer, ==, "Keeper is now admin.");
	g_clear_pointer(&answer, g_free);
	g_assert_cmpint(lf_server_get_player_role(realm.server, "warden"), ==, LF_ONLINE_ROLE_MODERATOR);
	answer = lf_server_social_console(social, "role Rowdy admin");
	g_assert_cmpstr(answer, ==, "Guests have no role.");
	g_clear_pointer(&answer, g_free);
	answer = lf_server_social_console(social, "who");
	g_assert_nonnull(strstr(answer, "4 players online"));
	g_assert_nonnull(strstr(answer, "warden (Warden) moderator"));
	g_clear_pointer(&answer, g_free);
	answer = lf_server_social_console(social, "help");
	g_assert_nonnull(strstr(answer, "kick NAME"));
	g_clear_pointer(&answer, g_free);
	answer = lf_server_social_console(social, "frobnicate");
	g_assert_nonnull(strstr(answer, "unknown command"));
	g_clear_pointer(&answer, g_free);

	/* a player has no staff rights */
	g_assert_true(execute(player, "/kick Rowdy"));
	g_assert_true(lf_tr_wait_line(&realm, player, "Only the staff may do that.", 1));
	/* a moderator cannot ban, nor touch an admin */
	g_assert_true(execute(mod, "/ban Rowdy"));
	g_assert_true(lf_tr_wait_line(&realm, mod, "Only an administrator may do that.", 1));
	g_assert_true(execute(mod, "/mute Keeper 5"));
	g_assert_true(lf_tr_wait_line(&realm, mod, "staff of your rank or higher", 1));

	/* a mute: the room stops hearing Rowdy; whispers to the staff pass */
	g_assert_true(execute(mod, "/mute Rowdy 5 shouting"));
	g_assert_true(lf_tr_wait_line(&realm, mod, "Rowdy is muted for 5 minutes.", 1));
	g_assert_true(lf_tr_wait_line(&realm, rowdy, "You are muted until", 1));
	g_assert_true(execute(rowdy, "LOUD NOISES"));
	g_assert_true(lf_tr_wait_line(&realm, rowdy, "You are muted for 5 more minutes.", 1));
	g_assert_true(execute(rowdy, "/w Warden please unmute me"));
	g_assert_true(lf_tr_wait_line(&realm, mod, "Rowdy whispers: please unmute me", 1));
	lf_tr_run_for(&realm, 0.2);
	g_assert_cmpuint(lf_tr_count_lines(player, "LOUD"), ==, 0);
	answer = lf_server_social_console(social, "unmute Rowdy");
	g_assert_cmpstr(answer, ==, "Rowdy may speak again.");
	g_clear_pointer(&answer, g_free);
	g_assert_true(lf_tr_wait_line(&realm, rowdy, "You may speak again.", 1));
	g_assert_true(execute(rowdy, "sorry"));
	g_assert_true(lf_tr_wait_line(&realm, player, "Rowdy says: sorry", 1));

	/* a report: stored with Rowdy's last lines, the staff told */
	g_assert_true(execute(player, "/report Rowdy shouting in town"));
	g_assert_true(lf_tr_wait_line(&realm, player, "Report #1 about Rowdy filed.", 1));
	g_assert_true(lf_tr_wait_line(&realm, mod, "Report #1: Wren about Rowdy: shouting in town", 1));
	open = lf_server_store_list_open_reports(lf_server_get_store(realm.server));
	g_assert_cmpuint(open->len, ==, 1);
	{
		g_autoptr(GVariant) report = lf_server_store_load_report(lf_server_get_store(realm.server),
		                                                          1, NULL);
		g_autofree const gchar **context = NULL;
		const gchar *text;

		g_assert_nonnull(report);
		g_assert_true(g_variant_lookup(report, "target", "&s", &text));
		g_assert_cmpstr(text, ==, lf_online_client_get_account(rowdy));
		g_assert_true(g_variant_lookup(report, "room", "&s", &text));
		g_assert_cmpstr(text, ==, ROOM);
		g_assert_true(g_variant_lookup(report, "context", "^a&s", &context));
		g_assert_true(g_strv_contains(context, "say: sorry"));
	}
	g_assert_true(execute(mod, "/reports"));
	g_assert_true(lf_tr_wait_line(&realm, mod, "#1 Wren about Rowdy", 1));
	answer = lf_server_social_console(social, "report 1");
	g_assert_nonnull(strstr(answer, "> say: sorry"));
	g_clear_pointer(&answer, g_free);
	g_assert_true(execute(mod, "/closereport 1"));
	g_assert_true(lf_tr_wait_line(&realm, mod, "Report #1 closed.", 1));
	/* a report needs a reason: refused before it is sent */
	g_assert_false(execute(player, "/report Rowdy"));

	/* a kick: the guest is removed with the reason */
	g_assert_true(execute(mod, "/kick Rowdy enough"));
	g_assert_true(lf_tr_run_until(&realm, refused, rowdy, 5.0));
	g_assert_cmpint(lf_online_client_get_refusal(rowdy, &message), ==, LF_ONLINE_REFUSAL_KICKED);
	g_assert_nonnull(strstr(message, "enough"));

	/* a ban by the admin: Wren is removed and cannot come back */
	g_assert_true(execute(admin, "/ban Wren cheating"));
	g_assert_true(lf_tr_run_until(&realm, refused, player, 5.0));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpint(lf_tr_connect(&realm, player, LF_ONLINE_MODE_LOGIN, "wren", LF_TR_PASSWORD,
	                              "Wren"), ==, LF_ONLINE_STATE_REFUSED);
	answer = lf_server_social_console(social, "unban wren");
	g_assert_cmpstr(answer, ==, "wren may log in again.");
	g_clear_pointer(&answer, g_free);
	g_assert_cmpint(lf_tr_connect(&realm, player, LF_ONLINE_MODE_LOGIN, "wren", LF_TR_PASSWORD,
	                              "Wren"), ==, LF_ONLINE_STATE_ONLINE);

	/* an announcement reaches everyone */
	g_assert_true(execute(mod, "/announce the bridge is closed"));
	g_assert_true(lf_tr_wait_line(&realm, player, "Announcement: the bridge is closed", 1));
	g_assert_true(lf_tr_wait_line(&realm, admin, "Announcement: the bridge is closed", 1));

	/* the staff mark on the name plate flags */
	{
		guint32 flags;
		LfOnlineRole role;

		lf_tr_enter(&realm, mod, ROOM, 2.0, 0.0, 0.0);
		lf_tr_enter(&realm, player, ROOM, 0.0, 0.0, 0.0);
		lf_tr_run_for(&realm, 0.5);
		g_assert_true(lf_online_client_get_entity(player,
		                                          lf_server_get_player_entity(realm.server, "warden"),
		                                          NULL, NULL, NULL, NULL, &flags));
		lf_online_player_flags_unpack(flags, NULL, NULL, NULL, NULL, NULL, &role, NULL);
		g_assert_cmpint(role, ==, LF_ONLINE_ROLE_MODERATOR);
	}
	lf_tr_teardown(&realm);
}

/* a mute kept in the store holds across a new log-in */
static void
test_mute_persists(void)
{
	LfTrRealm realm;
	LfOnlineClient *wren;
	g_autofree gchar *answer = NULL;

	if (!lf_tr_setup(&realm, talkative))
		return;
	wren = lf_tr_account(&realm, "wren", "Wren");
	lf_tr_enter(&realm, wren, ROOM, 0.0, 0.0, 0.0);
	answer = lf_server_social_console(lf_server_get_social(realm.server), "mute wren 30 spamming");
	g_assert_cmpstr(answer, ==, "Wren is muted for 30 minutes.");
	lf_online_client_disconnect(wren);
	lf_tr_wait_players(&realm, 0);
	/* offline too: the console mutes by account id */
	g_clear_pointer(&answer, g_free);
	answer = lf_server_social_console(lf_server_get_social(realm.server), "mute wren 45 again");
	g_assert_cmpstr(answer, ==, "wren is muted for 45 minutes.");
	g_assert_cmpint(lf_tr_connect(&realm, wren, LF_ONLINE_MODE_LOGIN, "wren", LF_TR_PASSWORD, "Wren"),
	                ==, LF_ONLINE_STATE_ONLINE);
	g_assert_true(lf_tr_wait_line(&realm, wren, "You are muted until", 1));
	g_assert_cmpint(lf_server_social_get_mute(lf_server_get_social(realm.server), "wren", NULL), >,
	                0);
	lf_tr_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The gaps unit: the region channel and the bots' lines              */

static void
test_region(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	LfTrRealm realm;
	LfOnlineClient *a;
	LfOnlineClient *below;
	LfOnlineClient *neighbour;
	LfOnlineClient *nowhere;

	if (!lf_tr_setup(&realm, talkative))
		return;
	a = lf_tr_guest(&realm, "Wren");
	below = lf_tr_guest(&realm, "Old Dorn");
	neighbour = lf_tr_guest(&realm, "Ash");
	nowhere = lf_tr_guest(&realm, "Bram");
	/* (100, 200) is region 2, (101, 200) region 0 on the synthetic map */
	lf_tr_enter(&realm, a, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, below, "dungeon:100,200", 0.0, 0.0, 900.0);
	lf_tr_enter(&realm, neighbour, OTHER_ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&realm, nowhere, "interior:custom:attic", 0.0, 0.0, 0.0);

	/* --- a realm without a map knows no regions --- */
	g_assert_true(execute(a, "/region anyone?"));
	g_assert_true(lf_tr_wait_line(&realm, a, "The realm does not know which region you are in.", 1));

	/* --- with the map: the region's rooms hear it, other regions not --- */
	maps = lf_tm_open_fixture();
	lf_server_world_set_maps(lf_server_get_world(realm.server), maps);
	g_assert_true(execute(a, "/region wolves on the road"));
	g_assert_true(lf_tr_wait_line(&realm, below, "[Region] Wren: wolves on the road", 1));
	g_assert_true(lf_tr_wait_line(&realm, a, "[Region] Wren: wolves on the road", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(neighbour, "wolves"), ==, 0);
	g_assert_cmpuint(lf_tr_count_lines(nowhere, "wolves"), ==, 0);
	/* a custom interior has no pixel: refused */
	g_assert_true(execute(nowhere, "/region hello"));
	g_assert_true(lf_tr_wait_line(&realm, nowhere, "The realm does not know which region", 1));
	/* the channel can be the default one */
	lf_online_presence_set_channel(lf_online_client_get_presence(neighbour), LF_ONLINE_CHAT_REGION, NULL);
	g_assert_cmpint(lf_online_presence_get_channel(lf_online_client_get_presence(neighbour), NULL), ==,
	                LF_ONLINE_CHAT_REGION);
	g_assert_true(lf_online_chat_channel_is_sendable(LF_ONLINE_CHAT_REGION));
	g_assert_false(lf_online_chat_channel_is_sendable(LF_ONLINE_CHAT_SYSTEM));
	g_assert_false(lf_online_chat_channel_is_sendable(LF_ONLINE_CHAT_REGION + 1));
	lf_tr_teardown(&realm);
}

static void
test_bot_lines(void)
{
	g_autoptr(GError) error = NULL;
	LfTrRealm realm;
	LfOnlineClient *near;
	LfOnlineClient *far;
	guint routed;

	if (!lf_tr_setup(&realm, talkative))
		return;
	near = lf_tr_guest(&realm, "Wren");
	far = lf_tr_guest(&realm, "Ash");
	lf_tr_enter(&realm, near, ROOM, 5.0, 0.0, 0.0);
	lf_tr_enter(&realm, far, ROOM, 0.0, 0.0, 300.0);
	g_assert_true(lf_server_add_bot(realm.server, "bot-xan", "Xan", ROOM, 0.0, 0.0, 0.0, 0.0, &error));
	g_assert_no_error(error);
	lf_tr_run_for(&realm, 0.2);

	/* --- a bot's line is said in its room, within say-distance --- */
	lf_server_bots_say(lf_server_get_bots(realm.server), "bot-xan", "Xan", "Stay close.");
	g_assert_true(lf_tr_wait_line(&realm, near, "Xan says: Stay close.", 1));
	lf_tr_run_for(&realm, 0.3);
	g_assert_cmpuint(lf_tr_count_lines(far, "Stay close"), ==, 0);
	/* --- the server's own call says how many heard it --- */
	routed = lf_server_social_speak(lf_server_get_social(realm.server), "bot-xan", "Xan",
	                                LF_ONLINE_CHAT_SAY, "Hello again.");
	g_assert_cmpuint(routed, ==, 1);
	g_assert_true(lf_tr_wait_line(&realm, near, "Xan says: Hello again.", 1));
	/* --- party lines need a party --- */
	g_assert_cmpuint(lf_server_social_speak(lf_server_get_social(realm.server), "bot-xan", "Xan",
	                                        LF_ONLINE_CHAT_PARTY, "Anyone?"), ==, 0);
	lf_tr_teardown(&realm);
}


/* the gaps unit: a friend request and a whisper reach a registered
 * player who is offline: the request waits in both records, the whisper
 * becomes a letter in the realm mailbox; an ignoring player keeps
 * neither; nobody known is still refused */
static void
test_offline(void)
{
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) mails = NULL;
	LfTrRealm realm;
	LfOnlineClient *alice;
	LfOnlineClient *bob;
	FriendWait wait;
	gboolean found;
	guint i;

	if (!lf_tr_setup(&realm, talkative))
		return;
	alice = lf_tr_account(&realm, "alice", "Alice");
	bob = lf_tr_account(&realm, "bob", "Bob");
	lf_tr_run_for(&realm, 0.3);
	lf_online_client_disconnect(bob);
	lf_tr_run_for(&realm, 0.5);

	/* nobody of that name: refused as before */
	g_assert_true(execute(alice, "/w nobody-here hello"));
	g_assert_true(lf_tr_wait_line(&realm, alice, "No player called nobody-here is online.", 1));

	/* Bob is away: by account the request and the whisper are kept */
	g_assert_true(execute(alice, "/friend bob"));
	g_assert_true(lf_tr_wait_line(&realm, alice, "Friend request sent to Bob (offline: it waits for them).", 1));
	wait.client = alice;
	wait.name = "Bob";
	wait.state = LF_ONLINE_FRIEND_OUTGOING;
	wait.online = FALSE;
	g_assert_true(lf_tr_run_until(&realm, friend_is, &wait, 5.0));
	/* and now by the name Alice's own list keeps for him */
	g_assert_true(execute(alice, "/w Bob See you at the Mole and Mug."));
	g_assert_true(lf_tr_wait_line(&realm, alice, "Bob is offline: your whisper waits in their mailbox.", 1));
	mailbox = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_MAILBOX, "bob",
	                                      NULL);
	g_assert_nonnull(mailbox);
	{
		g_autoptr(GVariant) section = g_variant_lookup_value(mailbox, "mailbox", G_VARIANT_TYPE_VARDICT);

		g_assert_nonnull(section);
		mails = g_variant_lookup_value(section, "mails", G_VARIANT_TYPE("aa{sv}"));
	}
	g_assert_nonnull(mails);
	found = FALSE;
	for (i = 0; i < g_variant_n_children(mails); i++) {
		g_autoptr(GVariant) letter = g_variant_get_child_value(mails, i);
		const gchar *text;
		const gchar *from;

		if (g_variant_lookup(letter, "text", "&s", &text) && g_variant_lookup(letter, "from", "&s", &from) &&
		    g_strcmp0(text, "See you at the Mole and Mug.") == 0 && g_strcmp0(from, "alice") == 0)
			found = TRUE;
	}
	g_assert_true(found);

	/* Bob comes back: the request waits for him */
	g_assert_cmpint(lf_tr_connect(&realm, bob, LF_ONLINE_MODE_LOGIN, "bob", LF_TR_PASSWORD, "Bob"),
	                ==, LF_ONLINE_STATE_ONLINE);
	g_assert_true(lf_tr_wait_line(&realm, bob, "A friend request waits for you (/friends).", 1));
	wait.client = bob;
	wait.name = "Alice";
	wait.state = LF_ONLINE_FRIEND_INCOMING;
	wait.online = FALSE;    /* a request carries no online state, as online */
	g_assert_true(lf_tr_run_until(&realm, friend_is, &wait, 5.0));

	/* Bob ignores Alice and leaves: her whisper is not kept, she is not told */
	g_assert_true(execute(bob, "/ignore Alice"));
	lf_tr_run_for(&realm, 0.3);
	lf_online_client_disconnect(bob);
	lf_tr_run_for(&realm, 0.5);
	g_clear_pointer(&mails, g_variant_unref);
	g_clear_pointer(&mailbox, g_variant_unref);
	g_assert_true(execute(alice, "/w bob Are you there?"));
	g_assert_true(lf_tr_wait_line(&realm, alice, "Bob is offline: your whisper waits in their mailbox.", 2));
	mailbox = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_MAILBOX, "bob",
	                                      NULL);
	{
		g_autoptr(GVariant) section = g_variant_lookup_value(mailbox, "mailbox", G_VARIANT_TYPE_VARDICT);

		mails = g_variant_lookup_value(section, "mails", G_VARIANT_TYPE("aa{sv}"));
	}
	for (i = 0; i < g_variant_n_children(mails); i++) {
		g_autoptr(GVariant) letter = g_variant_get_child_value(mails, i);
		const gchar *text;

		g_assert_true(g_variant_lookup(letter, "text", "&s", &text));
		g_assert_cmpstr(text, !=, "Are you there?");
	}
	lf_tr_teardown(&realm);
}

/* the gaps unit: display names unique per realm: the first to log in as
 * a name holds it, the next gets a numeric suffix and a notice; held
 * across a restart; a guest never takes a held name */
static void
test_unique_names(void)
{
	LfTrRealm realm;
	LfOnlineClient *alice;
	LfOnlineClient *carol;
	LfOnlineClient *guest;

	if (!lf_tr_setup(&realm, talkative))
		return;
	alice = lf_tr_account(&realm, "alice", "Alice");
	carol = lf_tr_account(&realm, "carol", "alice");
	g_assert_cmpstr(lf_online_client_get_display_name(alice), ==, "Alice");
	g_assert_cmpstr(lf_online_client_get_display_name(carol), ==, "alice 2");
	g_assert_true(lf_tr_wait_line(&realm, carol, "Another player holds the name alice on this realm: you are alice 2 here.", 1));
	g_assert_cmpstr(lf_server_get_name_owner(realm.server, "ALICE"), ==, "alice");
	g_assert_cmpstr(lf_server_get_name_owner(realm.server, "Alice 2"), ==, "carol");
	guest = lf_tr_guest(&realm, "Alice");
	g_assert_cmpstr(lf_online_client_get_display_name(guest), ==, "Alice 3");
	g_assert_null(lf_server_get_name_owner(realm.server, "Alice 3"));

	/* the index and the renamed profile outlive a restart; Alice away still holds her name */
	lf_tr_restart(&realm);
	g_assert_cmpint(lf_tr_connect(&realm, carol, LF_ONLINE_MODE_LOGIN, "carol", LF_TR_PASSWORD, "Alice"),
	                ==, LF_ONLINE_STATE_ONLINE);
	g_assert_cmpstr(lf_online_client_get_display_name(carol), ==, "alice 2");
	g_assert_cmpstr(lf_server_get_name_owner(realm.server, "alice"), ==, "alice");
	/* a whisper by the held name reaches Alice away (the index names her) */
	g_assert_true(execute(carol, "/w Alice Your name is safe."));
	g_assert_true(lf_tr_wait_line(&realm, carol, "Alice is offline: your whisper waits in their mailbox.", 1));
	lf_tr_teardown(&realm);
}

int
main(
	int   argc,
	char *argv[]
){
	/* the isolated data dirs hold no GSettings schemas: no proxy lookup */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/presence/vocabulary", test_vocabulary);
	g_test_add_func("/online/presence/protocol", test_protocol);
	g_test_add_func("/online/presence/peers", test_peers);
	g_test_add_func("/online/presence/roster", test_roster);
	g_test_add_func("/online/presence/say-yell", test_say_yell);
	g_test_add_func("/online/presence/whisper", test_whisper);
	g_test_add_func("/online/presence/channels", test_channels);
	g_test_add_func("/online/presence/party", test_party_chat);
	g_test_add_func("/online/presence/ignore", test_ignore);
	g_test_add_func("/online/presence/limits", test_limits);
	g_test_add_func("/online/presence/emotes-dice", test_emotes_dice);
	g_test_add_func("/online/presence/friends", test_friends);
	g_test_add_func("/online/presence/moderation", test_moderation);
	g_test_add_func("/online/presence/mute-persists", test_mute_persists);
	g_test_add_func("/online/presence/region", test_region);
	g_test_add_func("/online/presence/bot-lines", test_bot_lines);
	g_test_add_func("/online/presence/offline", test_offline);
	g_test_add_func("/online/presence/unique-names", test_unique_names);

	return g_test_run();
}
