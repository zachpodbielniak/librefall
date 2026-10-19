/*
 * test-online-parties.c - parties and raid groups on a local test realm
 *                         (M16, U16.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic, as test-online-server.c: each test generates a self-signed
 * certificate, runs LfServer on 127.0.0.1 with a free port and a store
 * in a temporary directory, and connects several LfOnlineClients in the
 * same process.  The groups' timers run on lf_server_groups_advance_clock()
 * and the loot rolls on a fixed seed.
 *
 * What is checked:
 *   - the shared rules: need beats greed, round robin skips members out
 *     of range, which items are rolled for (tiers, or value without);
 *   - invitations: by display name, accept, decline, lapse, a full party,
 *     who may invite, one group at a time;
 *   - leaders: promotion, kicks by the leader only, the leader leaving,
 *     a group of one disbands;
 *   - raid groups: forty seats in subgroups of five, moves, a full
 *     subgroup, back to a party only when it fits;
 *   - every loot rule: free-for-all (no message is needed), round robin,
 *     master looter (assign, and keeping it when the time runs out),
 *     need / greed (need wins, all pass keeps it, below the threshold
 *     and untiered by value), the item's bytes reaching the winner only;
 *   - ready checks: answers, and the deadline;
 *   - party frames data: the others' vitals, levels and rooms; the frame
 *     layout and click to target; map pins;
 *   - kill credit for the members near the killer only;
 *   - a reconnect restores the member, a server restart the groups, and a
 *     member offline too long is dropped;
 *   - malformed group messages close the connection; commands without
 *     authority are refused and change nothing.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"

#define PASSWORD "correct horse battery staple"

typedef struct {
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	gchar          *store;
	LfServerConfig *config;
	LfServer       *server;
	GPtrArray      *clients;   /* LfOnlineClient* */
} Realm;

/* what one client heard, beyond the view's state */
typedef struct {
	GPtrArray *events;     /* gchar*: "kind:account:text:number" */
	GPtrArray *awards;     /* gchar*: "item:winner:choice:value:bytes" */
	GPtrArray *credits;    /* gchar*: "account:mobile:name" */
	GPtrArray *rolls;      /* gchar*: "id:item:assign" */
} Heard;

typedef gboolean (*Condition) (gpointer data);

static void
realm_iterate(Realm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_iterate((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	if (realm->server != NULL)
		lf_server_iterate(realm->server);
}

static gboolean
run_until(
	Realm     *realm,
	Condition  condition,
	gpointer   data,
	gdouble    seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (!condition(data)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		realm_iterate(realm);
		g_usleep(1000);
	}
	return TRUE;
}

static void
run_for(
	Realm   *realm,
	gdouble  seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		realm_iterate(realm);
		g_usleep(1000);
	}
}

static gboolean
settled(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED || state == LF_ONLINE_STATE_OFFLINE;
}

static void
server_start(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
	lf_server_groups_set_seed(lf_server_get_groups(realm->server), 1234);
}

static gboolean
realm_setup(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-parties-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS: no test certificate");
		return FALSE;
	}
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "tls-certificate", realm->cert, "tls-key", realm->key,
	             "realm-name", "Party Realm", "auth-burst", 100u, "auth-rate", 100.0,
	             "max-speed", 1000.0, NULL);
	server_start(realm);
	return TRUE;
}

static void
realm_teardown(Realm *realm)
{
	if (realm->clients != NULL) {
		guint i;

		for (i = 0; i < realm->clients->len; i++)
			lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
		g_ptr_array_unref(realm->clients);
	}
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_object_unref(realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&realm->config);
	if (realm->dir != NULL) {
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(realm->dir, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = g_build_filename(realm->dir, name, NULL);

			g_unlink(path);
		}
		g_rmdir(realm->dir);
	}
	g_free(realm->dir);
	g_free(realm->cert);
	g_free(realm->key);
	g_free(realm->store);
}

/* --- what a client heard --- */

static void
heard_free(gpointer data)
{
	Heard *heard;

	heard = (Heard *)data;
	g_ptr_array_unref(heard->events);
	g_ptr_array_unref(heard->awards);
	g_ptr_array_unref(heard->credits);
	g_ptr_array_unref(heard->rolls);
	g_free(heard);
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
	(void)party;
	(void)name;
	g_ptr_array_add(((Heard *)user_data)->events,
	                g_strdup_printf("%s:%s:%s:%u", lf_enum_to_nick(LF_TYPE_PARTY_EVENT_KIND, kind),
	                                account, text, number));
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
	g_autofree gchar *bytes = NULL;

	(void)party;
	(void)roll;
	(void)name;
	bytes = state != NULL ? g_strndup(g_bytes_get_data(state, NULL), g_bytes_get_size(state))
	                      : g_strdup("");
	g_ptr_array_add(((Heard *)user_data)->awards,
	                g_strdup_printf("%s:%s:%s:%u:%s", item, winner,
	                                lf_enum_to_nick(LF_TYPE_PARTY_ROLL_CHOICE, choice), value > 0 ? 1u : 0u,
	                                bytes));
}

static void
on_credit(
	LfOnlineParty *party,
	const gchar   *account,
	const gchar   *name,
	gint           mobile,
	const gchar   *foe,
	gpointer       user_data
){
	(void)party;
	(void)name;
	g_ptr_array_add(((Heard *)user_data)->credits, g_strdup_printf("%s:%d:%s", account, mobile, foe));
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
	(void)party;
	(void)looter;
	g_ptr_array_add(((Heard *)user_data)->rolls,
	                g_strdup_printf("%u:%s:%d", roll, item, assign ? 1 : 0));
}

static Heard *
heard_of(LfOnlineClient *client)
{
	Heard *heard;
	LfOnlineParty *party;

	heard = (Heard *)g_object_get_data(G_OBJECT(client), "test-heard");
	if (heard != NULL)
		return heard;
	heard = g_new0(Heard, 1);
	heard->events = g_ptr_array_new_with_free_func(g_free);
	heard->awards = g_ptr_array_new_with_free_func(g_free);
	heard->credits = g_ptr_array_new_with_free_func(g_free);
	heard->rolls = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(client), "test-heard", heard, heard_free);
	party = lf_online_party_get_for_client(client);
	g_signal_connect(party, "event", G_CALLBACK(on_event), heard);
	g_signal_connect(party, "award", G_CALLBACK(on_award), heard);
	g_signal_connect(party, "credit", G_CALLBACK(on_credit), heard);
	g_signal_connect(party, "roll", G_CALLBACK(on_roll), heard);
	return heard;
}

/* whether any of @list starts with @prefix */
static gboolean
has_prefix(
	GPtrArray   *list,
	const gchar *prefix
){
	guint i;

	for (i = 0; i < list->len; i++) {
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(list, i), prefix))
			return TRUE;
	}
	return FALSE;
}

static guint
count_prefix(
	GPtrArray   *list,
	const gchar *prefix
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < list->len; i++) {
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(list, i), prefix))
			n++;
	}
	return n;
}

typedef struct {
	GPtrArray   *list;
	const gchar *prefix;
	guint        count;
} Wanted;

static gboolean
heard_enough(gpointer data)
{
	Wanted *wanted;

	wanted = (Wanted *)data;
	return count_prefix(wanted->list, wanted->prefix) >= wanted->count;
}

/* runs until @list holds @count entries starting with @prefix */
static gboolean
wait_heard(
	Realm       *realm,
	GPtrArray   *list,
	const gchar *prefix,
	guint        count
){
	Wanted wanted;

	wanted.list = list;
	wanted.prefix = prefix;
	wanted.count = count;
	return run_until(realm, heard_enough, &wanted, 10.0);
}

/* --- players --- */

static LfOnlineClient *
realm_client(Realm *realm)
{
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, realm->cert, &error));
	g_assert_no_error(error);
	g_ptr_array_add(realm->clients, client);
	heard_of(client);
	return client;
}

static LfOnlineClient *
realm_guest(
	Realm       *realm,
	const gchar *display
){
	LfOnlineClient *client;

	client = realm_client(realm);
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm->server),
	                                       LF_ONLINE_MODE_GUEST, "", "", display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	return client;
}

static void
realm_login(
	Realm          *realm,
	LfOnlineClient *client,
	LfOnlineMode    mode,
	const gchar    *account,
	const gchar    *display
){
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm->server),
	                                       mode, account, PASSWORD, display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
}

static LfOnlineParty *
party_of(LfOnlineClient *client)
{
	return lf_online_party_get_for_client(client);
}

static guint
member_count(LfOnlineClient *client)
{
	g_autoptr(GPtrArray) members = NULL;

	members = lf_online_party_get_members(party_of(client));
	return members->len;
}

static const gchar *
account_of(LfOnlineClient *client)
{
	return lf_online_client_get_account(client);
}

typedef struct {
	LfOnlineClient *client;
	guint           members;
} GroupSize;

static gboolean
group_size_is(gpointer data)
{
	GroupSize *wanted;
	g_autoptr(GPtrArray) members = NULL;

	wanted = (GroupSize *)data;
	members = lf_online_party_get_members(party_of(wanted->client));
	return members->len == wanted->members;
}

/* runs until @client's view shows @members members (0: no group) */
static void
wait_members(
	Realm          *realm,
	LfOnlineClient *client,
	guint           members
){
	GroupSize wanted;

	wanted.client = client;
	wanted.members = members;
	g_assert_true(run_until(realm, group_size_is, &wanted, 10.0));
}

/* @leader invites @guest and @guest accepts */
static void
join(
	Realm          *realm,
	LfOnlineClient *leader,
	LfOnlineClient *guest
){
	Heard *heard;
	guint invited;
	guint before;
	g_autoptr(GPtrArray) members = NULL;

	heard = heard_of(guest);
	invited = count_prefix(heard->events, "invited:");
	members = lf_online_party_get_members(party_of(leader));
	before = MAX(members->len, 1);
	g_assert_true(lf_online_party_invite(party_of(leader), lf_online_client_get_display_name(guest)));
	g_assert_true(wait_heard(realm, heard->events, "invited:", invited + 1));
	g_assert_true(lf_online_party_answer_invite(party_of(guest), NULL, TRUE));
	wait_members(realm, leader, before + 1);
	wait_members(realm, guest, before + 1);
}

/* puts @client at @x in @room */
static void
place(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *room,
	gdouble         x
){
	g_assert_true(lf_online_client_enter(client, room, x, 0.0, 0.0, 0.0));
	run_for(realm, 0.15);
}

/* a loot message with raw item states (the server never parses them) */
static void
offer(
	LfOnlineClient *client,
	const gchar    *item,
	LfItemTier      tier,
	guint           value,
	const gchar    *bytes
){
	GVariantBuilder items;

	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&items, "(syu@ay)", item, (guint8)tier, (guint32)value,
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, bytes, strlen(bytes), 1));
	g_assert_true(lf_online_client_send(client, LF_ONLINE_OPCODE_LOOT,
	                                    g_variant_new("(s@a(syuay))", "a body",
	                                                  g_variant_builder_end(&items))));
}

static LfServerGroups *
groups_of(Realm *realm)
{
	return lf_server_get_groups(realm->server);
}

/* ------------------------------------------------------------------ */
/* The shared rules                                                   */

static void
test_rules(void)
{
	LfPartyRollChoice choices[4];
	guint rolls[4];
	const gchar *members[] = { "a", "b", "c", "d", NULL };
	const gchar *near[] = { "a", "c", "d", NULL };
	guint cursor;

	/* need beats a higher greed; the higher of two needs wins */
	choices[0] = LF_PARTY_ROLL_GREED;
	rolls[0] = 99;
	choices[1] = LF_PARTY_ROLL_NEED;
	rolls[1] = 10;
	choices[2] = LF_PARTY_ROLL_NEED;
	rolls[2] = 40;
	choices[3] = LF_PARTY_ROLL_PASS;
	rolls[3] = 0;
	g_assert_cmpint(lf_party_roll_winner(choices, rolls, 4), ==, 2);
	/* equal rolls: the first wins */
	rolls[1] = 40;
	g_assert_cmpint(lf_party_roll_winner(choices, rolls, 4), ==, 1);
	/* everybody passes */
	choices[0] = choices[1] = choices[2] = LF_PARTY_ROLL_PASS;
	g_assert_cmpint(lf_party_roll_winner(choices, rolls, 4), ==, -1);
	g_assert_cmpint(lf_party_roll_winner(choices, rolls, 0), ==, -1);

	/* round robin goes around, skipping who is not near */
	cursor = 0;
	g_assert_cmpint(lf_party_round_robin_next(members, near, &cursor), ==, 0);
	g_assert_cmpint(lf_party_round_robin_next(members, near, &cursor), ==, 2);
	g_assert_cmpint(lf_party_round_robin_next(members, near, &cursor), ==, 3);
	g_assert_cmpint(lf_party_round_robin_next(members, near, &cursor), ==, 0);
	near[0] = NULL;
	g_assert_cmpint(lf_party_round_robin_next(members, near, &cursor), ==, -1);

	/* tiers roll from the threshold up; untiered items by their worth */
	g_assert_true(lf_party_item_is_rollable(LF_ITEM_TIER_RARE, 1, LF_ITEM_TIER_UNCOMMON));
	g_assert_true(lf_party_item_is_rollable(LF_ITEM_TIER_UNCOMMON, 1, LF_ITEM_TIER_UNCOMMON));
	g_assert_false(lf_party_item_is_rollable(LF_ITEM_TIER_COMMON, 5000, LF_ITEM_TIER_UNCOMMON));
	g_assert_true(lf_party_item_is_rollable(LF_ITEM_TIER_NONE, LF_PARTY_ROLL_VALUE,
	                                        LF_ITEM_TIER_EPIC));
	g_assert_false(lf_party_item_is_rollable(LF_ITEM_TIER_NONE, LF_PARTY_ROLL_VALUE - 1,
	                                         LF_ITEM_TIER_POOR));
}

/* ------------------------------------------------------------------ */
/* Invitations                                                        */

static void
test_invites(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfOnlineClient *d;
	LfOnlineClient *others[4];
	Heard *heard_a;
	guint i;

	if (!realm_setup(&realm))
		return;
	a = realm_guest(&realm, "Aldric");
	b = realm_guest(&realm, "Brienne");
	c = realm_guest(&realm, "Cyrus");
	d = realm_guest(&realm, "Dagny");
	heard_a = heard_of(a);

	/* nobody of that name */
	g_assert_true(lf_online_party_invite(party_of(a), "Nobody Here"));
	g_assert_true(wait_heard(&realm, heard_a->events, "refused:", 1));
	g_assert_false(lf_online_party_in_group(party_of(a)));

	/* by display name, case ignored; accepted */
	g_assert_true(lf_online_party_invite(party_of(a), "brienne"));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "invited:", 1));
	g_assert_true(has_prefix(heard_of(b)->events, "invited:"));
	{
		g_auto(GStrv) invites = lf_online_party_get_invites(party_of(b));

		g_assert_cmpuint(g_strv_length(invites), ==, 1);
		g_assert_cmpstr(invites[0], ==, account_of(a));
	}
	g_assert_true(lf_online_party_answer_invite(party_of(b), account_of(a), TRUE));
	wait_members(&realm, a, 2);
	wait_members(&realm, b, 2);
	g_assert_cmpstr(lf_online_party_get_leader(party_of(b)), ==, account_of(a));
	g_assert_true(lf_online_party_is_leader(party_of(a)));
	g_assert_false(lf_online_party_is_leader(party_of(b)));
	g_assert_cmpint(lf_online_party_get_kind(party_of(a)), ==, LF_PARTY_KIND_PARTY);
	g_assert_cmpuint(lf_server_groups_get_count(groups_of(&realm)), ==, 1);

	/* only the leader invites */
	g_assert_true(lf_online_party_invite(party_of(b), "Cyrus"));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused:", 1));
	g_assert_false(has_prefix(heard_of(c)->events, "invited:"));

	/* declined: the leader hears it */
	g_assert_true(lf_online_party_invite(party_of(a), "Cyrus"));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "invited:", 1));
	g_assert_true(lf_online_party_answer_invite(party_of(c), NULL, FALSE));
	g_assert_true(wait_heard(&realm, heard_a->events, "declined:", 1));
	g_assert_false(lf_online_party_in_group(party_of(c)));
	/* answering again finds nothing */
	g_assert_true(lf_online_party_answer_invite(party_of(c), account_of(a), TRUE));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "refused:", 1));

	/* an invitation lapses after its time, for both sides */
	g_assert_true(lf_online_party_invite(party_of(a), "Dagny"));
	g_assert_true(wait_heard(&realm, heard_of(d)->events, "invited:", 1));
	lf_server_groups_advance_clock(groups_of(&realm), LF_PARTY_INVITE_SECONDS + 1);
	g_assert_true(wait_heard(&realm, heard_of(d)->events, "lapsed:", 1));
	g_assert_true(wait_heard(&realm, heard_a->events, "lapsed:", 1));
	g_assert_true(lf_online_party_answer_invite(party_of(d), account_of(a), TRUE));
	g_assert_true(wait_heard(&realm, heard_of(d)->events, "refused:", 1));
	g_assert_false(lf_online_party_in_group(party_of(d)));

	/* a party holds five: the sixth invitation is refused */
	join(&realm, a, c);
	join(&realm, a, d);
	for (i = 0; i < 2; i++) {
		gchar name[16];

		g_snprintf(name, sizeof(name), "Extra %c", 'A' + (gchar)i);
		others[i] = realm_guest(&realm, name);
	}
	join(&realm, a, others[0]);
	g_assert_cmpuint(member_count(a), ==, 5);
	i = count_prefix(heard_a->events, "refused:");
	g_assert_true(lf_online_party_invite(party_of(a), "Extra B"));
	g_assert_true(wait_heard(&realm, heard_a->events, "refused:", i + 1));
	g_assert_false(has_prefix(heard_of(others[1])->events, "invited:"));

	/* somebody in a group cannot be invited into another */
	g_assert_true(lf_online_party_invite(party_of(others[1]), "Brienne"));
	g_assert_true(wait_heard(&realm, heard_of(others[1])->events, "refused:", 1));
	g_assert_cmpuint(lf_server_groups_get_count(groups_of(&realm)), ==, 1);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Leaders                                                            */

static void
test_leader(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	g_auto(GStrv) members = NULL;

	if (!realm_setup(&realm))
		return;
	a = realm_guest(&realm, "Aldric");
	b = realm_guest(&realm, "Brienne");
	c = realm_guest(&realm, "Cyrus");
	join(&realm, a, b);
	join(&realm, a, c);

	/* a member may not kick or promote */
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_KICK, "Cyrus", NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused:", 1));
	g_assert_cmpuint(member_count(a), ==, 3);
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_PROMOTE, "Brienne", NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused:", 2));
	g_assert_cmpstr(lf_server_groups_get_leader(groups_of(&realm), account_of(b)), ==, account_of(a));

	/* the leader promotes Brienne; now she leads and Aldric may not kick */
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_PROMOTE, "Brienne", NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "promoted:", 1));
	run_for(&realm, 0.2);
	g_assert_cmpstr(lf_online_party_get_leader(party_of(c)), ==, account_of(b));
	g_assert_true(lf_online_party_is_leader(party_of(b)));
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_KICK, "Cyrus", NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused:", 1));

	/* the new leader kicks Cyrus, who has no group any more */
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_KICK, "Cyrus", NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "kicked:", 1));
	wait_members(&realm, c, 0);
	g_assert_false(lf_online_party_in_group(party_of(c)));
	wait_members(&realm, a, 2);

	/* the leader leaves: the other leads; a group of one disbands */
	join(&realm, b, c);
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0));
	wait_members(&realm, b, 0);
	wait_members(&realm, a, 2);
	g_assert_nonnull(lf_online_party_get_leader(party_of(a)));
	g_assert_cmpstr(lf_online_party_get_leader(party_of(a)), !=, account_of(b));
	members = lf_server_groups_list_members(groups_of(&realm), account_of(a));
	g_assert_cmpuint(g_strv_length(members), ==, 2);
	g_assert_true(lf_online_party_send(party_of(c), LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "disbanded:", 1));
	wait_members(&realm, a, 0);
	g_assert_cmpuint(lf_server_groups_get_count(groups_of(&realm)), ==, 0);
	g_assert_null(lf_server_groups_list_members(groups_of(&realm), account_of(a)));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Raid groups                                                        */

static void
test_raid(void)
{
	Realm realm;
	LfOnlineClient *lead;
	LfOnlineClient *members[7];
	guint i;

	if (!realm_setup(&realm))
		return;
	lead = realm_guest(&realm, "Raid Leader");
	for (i = 0; i < G_N_ELEMENTS(members); i++) {
		gchar name[16];

		g_snprintf(name, sizeof(name), "Raider %c", 'A' + (gchar)i);
		members[i] = realm_guest(&realm, name);
	}
	for (i = 0; i < 4; i++)
		join(&realm, lead, members[i]);

	/* a member cannot make it a raid; moving needs a raid */
	g_assert_true(lf_online_party_send(party_of(members[0]), LF_PARTY_COMMAND_RAID, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(members[0])->events, "refused:", 1));
	g_assert_true(lf_online_party_send(party_of(lead), LF_PARTY_COMMAND_MOVE, "Raider A", NULL, 2));
	g_assert_true(wait_heard(&realm, heard_of(lead)->events, "refused:", 1));

	/* the leader makes it a raid: subgroups of five, the first five in 1 */
	g_assert_true(lf_online_party_send(party_of(lead), LF_PARTY_COMMAND_RAID, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(members[3])->events, "raid:", 1));
	run_for(&realm, 0.2);
	g_assert_cmpint(lf_online_party_get_kind(party_of(members[3])), ==, LF_PARTY_KIND_RAID);
	g_assert_cmpint(lf_server_groups_get_kind(groups_of(&realm), account_of(lead)), ==,
	                LF_PARTY_KIND_RAID);
	for (i = 4; i < G_N_ELEMENTS(members); i++)
		join(&realm, lead, members[i]);
	g_assert_cmpuint(member_count(lead), ==, 8);
	g_assert_cmpuint(lf_server_groups_get_subgroup(groups_of(&realm), account_of(members[3])), ==, 1);
	g_assert_cmpuint(lf_server_groups_get_subgroup(groups_of(&realm), account_of(members[6])), ==, 2);
	g_assert_cmpuint(lf_online_party_get_member(party_of(lead), account_of(members[6]))->subgroup,
	                 ==, 2);

	/* moves: to subgroup 3; into a full subgroup 1 refused; no subgroup 9 */
	g_assert_true(lf_online_party_send(party_of(lead), LF_PARTY_COMMAND_MOVE, "Raider G", NULL, 3));
	g_assert_true(wait_heard(&realm, heard_of(members[6])->events, "moved:", 1));
	g_assert_cmpuint(lf_server_groups_get_subgroup(groups_of(&realm), account_of(members[6])), ==, 3);
	i = count_prefix(heard_of(lead)->events, "refused:");
	g_assert_true(lf_online_party_send(party_of(lead), LF_PARTY_COMMAND_MOVE, "Raider F", NULL, 1));
	g_assert_true(wait_heard(&realm, heard_of(lead)->events, "refused:", i + 1));
	g_assert_true(lf_online_party_send(party_of(lead), LF_PARTY_COMMAND_MOVE, "Raider F", NULL, 9));
	g_assert_true(wait_heard(&realm, heard_of(lead)->events, "refused:", i + 2));
	g_assert_cmpuint(lf_server_groups_get_subgroup(groups_of(&realm), account_of(members[5])), ==, 2);

	/* back to a party only when everyone fits */
	g_assert_true(lf_online_party_send(party_of(lead), LF_PARTY_COMMAND_PARTY, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(lead)->events, "refused:", i + 3));
	g_assert_cmpint(lf_server_groups_get_kind(groups_of(&realm), account_of(lead)), ==,
	                LF_PARTY_KIND_RAID);
	for (i = 4; i < G_N_ELEMENTS(members); i++)
		g_assert_true(lf_online_party_send(party_of(members[i]), LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0));
	wait_members(&realm, lead, 5);
	g_assert_true(lf_online_party_send(party_of(lead), LF_PARTY_COMMAND_PARTY, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(members[0])->events, "party:", 1));
	g_assert_cmpint(lf_server_groups_get_kind(groups_of(&realm), account_of(lead)), ==,
	                LF_PARTY_KIND_PARTY);
	g_assert_cmpuint(lf_server_groups_get_subgroup(groups_of(&realm), account_of(members[0])), ==, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Loot                                                               */

/* a party of three standing together in one room */
static void
loot_party(
	Realm           *realm,
	LfOnlineClient **a,
	LfOnlineClient **b,
	LfOnlineClient **c
){
	*a = realm_guest(realm, "Aldric");
	*b = realm_guest(realm, "Brienne");
	*c = realm_guest(realm, "Cyrus");
	join(realm, *a, *b);
	join(realm, *a, *c);
	place(realm, *a, "dungeon:10,20", 0.0);
	place(realm, *b, "dungeon:10,20", 2.0);
	place(realm, *c, "dungeon:10,20", 4.0);
}

static void
set_rule(
	Realm           *realm,
	LfOnlineClient  *leader,
	LfOnlineClient  *other,
	LfPartyLootRule  rule,
	const gchar     *master,
	const gchar     *threshold
){
	guint before;

	before = count_prefix(heard_of(other)->events, "loot-rule:");
	g_assert_true(lf_online_party_send(party_of(leader), LF_PARTY_COMMAND_LOOT_RULE, master,
	                                   threshold, (guint)rule));
	g_assert_true(wait_heard(realm, heard_of(other)->events, "loot-rule:", before + 1));
	run_for(realm, 0.15);
	g_assert_cmpint(lf_online_party_get_loot_rule(party_of(other)), ==, rule);
}

static void
test_loot_round_robin(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfOnlineClient *far;
	gchar wanted[128];

	if (!realm_setup(&realm))
		return;
	loot_party(&realm, &a, &b, &c);

	/* free-for-all: the client keeps the body, nothing goes out */
	g_assert_cmpint(lf_online_party_get_loot_rule(party_of(a)), ==, LF_PARTY_LOOT_FREE_FOR_ALL);
	{
		g_autoptr(GPtrArray) none = g_ptr_array_new();

		g_assert_false(lf_online_party_offer_loot(party_of(a), "a body", none));
	}

	/* round robin: three items, one each, the bytes only to the winner */
	set_rule(&realm, a, b, LF_PARTY_LOOT_ROUND_ROBIN, NULL, NULL);
	offer(a, "Sword", LF_ITEM_TIER_COMMON, 10, "sword-bytes");
	offer(a, "Shield", LF_ITEM_TIER_COMMON, 10, "shield-bytes");
	offer(a, "Helm", LF_ITEM_TIER_COMMON, 10, "helm-bytes");
	g_assert_true(wait_heard(&realm, heard_of(b)->awards, "", 3));
	g_assert_true(wait_heard(&realm, heard_of(c)->awards, "", 3));
	g_assert_true(wait_heard(&realm, heard_of(a)->awards, "", 3));
	g_snprintf(wanted, sizeof(wanted), "Sword:%s:kept:0:sword-bytes", account_of(a));
	g_assert_true(has_prefix(heard_of(a)->awards, wanted));
	g_snprintf(wanted, sizeof(wanted), "Shield:%s:kept:0:shield-bytes", account_of(b));
	g_assert_true(has_prefix(heard_of(b)->awards, wanted));
	g_snprintf(wanted, sizeof(wanted), "Helm:%s:kept:0:helm-bytes", account_of(c));
	g_assert_true(has_prefix(heard_of(c)->awards, wanted));
	/* the others hear the name, never the item */
	g_snprintf(wanted, sizeof(wanted), "Shield:%s:kept:0:", account_of(b));
	g_assert_true(has_prefix(heard_of(a)->awards, wanted));
	g_assert_false(has_prefix(heard_of(a)->awards, "Shield:") &&
	               g_strrstr((const gchar *)g_ptr_array_index(heard_of(a)->awards, 1), "bytes"));

	/* a member far away is skipped: the next item goes round the near ones */
	far = c;
	place(&realm, far, "dungeon:10,20", 5000.0);
	offer(a, "Ring", LF_ITEM_TIER_COMMON, 10, "ring-bytes");
	g_assert_true(wait_heard(&realm, heard_of(a)->awards, "Ring:", 1));
	g_snprintf(wanted, sizeof(wanted), "Ring:%s:", account_of(c));
	g_assert_false(has_prefix(heard_of(a)->awards, wanted));
	g_assert_false(has_prefix(heard_of(far)->awards, "Ring:"));
	realm_teardown(&realm);
}

static void
test_loot_master(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	gchar wanted[128];
	g_autoptr(GArray) rolls = NULL;
	guint id;

	if (!realm_setup(&realm))
		return;
	loot_party(&realm, &a, &b, &c);

	/* the master looter must be in the group */
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_LOOT_RULE, "Nobody", "",
	                                   LF_PARTY_LOOT_MASTER_LOOTER));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused:", 1));
	set_rule(&realm, a, b, LF_PARTY_LOOT_MASTER_LOOTER, "Brienne", NULL);
	g_assert_cmpstr(lf_online_party_get_master_looter(party_of(c)), ==, account_of(b));

	/* Cyrus loots; Brienne hands it to Aldric */
	offer(c, "Amulet", LF_ITEM_TIER_RARE, 500, "amulet-bytes");
	g_assert_true(wait_heard(&realm, heard_of(b)->rolls, "", 1));
	g_assert_false(has_prefix(heard_of(a)->rolls, ""));
	rolls = lf_online_party_get_rolls(party_of(b));
	g_assert_cmpuint(rolls->len, ==, 1);
	id = g_array_index(rolls, guint, 0);
	{
		gboolean assign;
		const gchar *item;

		g_assert_true(lf_online_party_get_roll(party_of(b), id, &item, NULL, &assign));
		g_assert_true(assign);
		g_assert_cmpstr(item, ==, "Amulet");
	}
	/* only the master looter assigns */
	g_assert_true(lf_online_party_send(party_of(c), LF_PARTY_COMMAND_ASSIGN, "Cyrus", NULL, id));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "refused:", 1));
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_ASSIGN, "Aldric", NULL, id));
	g_assert_true(wait_heard(&realm, heard_of(a)->awards, "Amulet:", 1));
	g_snprintf(wanted, sizeof(wanted), "Amulet:%s:assigned:0:amulet-bytes", account_of(a));
	g_assert_true(has_prefix(heard_of(a)->awards, wanted));
	g_assert_true(wait_heard(&realm, heard_of(b)->awards, "Amulet:", 1));

	/* nothing done in time: the master looter keeps it */
	offer(c, "Cloak", LF_ITEM_TIER_COMMON, 5, "cloak-bytes");
	g_assert_true(wait_heard(&realm, heard_of(b)->rolls, "", 2));
	lf_server_groups_advance_clock(groups_of(&realm), LF_PARTY_ROLL_SECONDS + 1);
	g_assert_true(wait_heard(&realm, heard_of(b)->awards, "Cloak:", 1));
	g_snprintf(wanted, sizeof(wanted), "Cloak:%s:kept:0:cloak-bytes", account_of(b));
	g_assert_true(has_prefix(heard_of(b)->awards, wanted));
	realm_teardown(&realm);
}

/* everyone answers the roll for @item */
static void
roll_all(
	Realm             *realm,
	LfOnlineClient   **clients,
	LfPartyRollChoice *choices,
	guint              n,
	guint              rolls_seen
){
	guint i;

	for (i = 0; i < n; i++)
		g_assert_true(wait_heard(realm, heard_of(clients[i])->rolls, "", rolls_seen));
	for (i = 0; i < n; i++)
		g_assert_true(lf_online_party_roll(party_of(clients[i]), 0, choices[i]));
}

static void
test_loot_need_greed(void)
{
	Realm realm;
	LfOnlineClient *clients[3];
	LfPartyRollChoice choices[3];
	gchar wanted[128];
	g_autofree gchar *first = NULL;
	guint i;

	if (!realm_setup(&realm))
		return;
	loot_party(&realm, &clients[0], &clients[1], &clients[2]);
	/* a bad tier is refused */
	g_assert_true(lf_online_party_send(party_of(clients[0]), LF_PARTY_COMMAND_LOOT_RULE, "", "shiny",
	                                   LF_PARTY_LOOT_NEED_GREED));
	g_assert_true(wait_heard(&realm, heard_of(clients[0])->events, "refused:", 1));
	set_rule(&realm, clients[0], clients[1], LF_PARTY_LOOT_NEED_GREED, NULL, "rare");
	g_assert_cmpint(lf_online_party_get_threshold(party_of(clients[1])), ==, LF_ITEM_TIER_RARE);

	/* need beats greed whatever the dice */
	offer(clients[0], "Blade", LF_ITEM_TIER_EPIC, 900, "blade-bytes");
	choices[0] = LF_PARTY_ROLL_GREED;
	choices[1] = LF_PARTY_ROLL_NEED;
	choices[2] = LF_PARTY_ROLL_PASS;
	roll_all(&realm, clients, choices, 3, 1);
	g_assert_true(wait_heard(&realm, heard_of(clients[1])->awards, "Blade:", 1));
	g_snprintf(wanted, sizeof(wanted), "Blade:%s:need:1:blade-bytes", account_of(clients[1]));
	g_assert_true(has_prefix(heard_of(clients[1])->awards, wanted));
	for (i = 0; i < 3; i++)
		g_assert_true(wait_heard(&realm, heard_of(clients[i])->awards, "Blade:", 1));
	/* rolling twice is refused (the roll is gone) */
	g_assert_false(lf_online_party_roll(party_of(clients[2]), 0, LF_PARTY_ROLL_NEED));

	/* everybody passes: the looter keeps it */
	offer(clients[2], "Crown", LF_ITEM_TIER_LEGENDARY, 2000, "crown-bytes");
	choices[0] = choices[1] = choices[2] = LF_PARTY_ROLL_PASS;
	roll_all(&realm, clients, choices, 3, 2);
	g_assert_true(wait_heard(&realm, heard_of(clients[2])->awards, "Crown:", 1));
	g_snprintf(wanted, sizeof(wanted), "Crown:%s:kept:0:crown-bytes", account_of(clients[2]));
	g_assert_true(has_prefix(heard_of(clients[2])->awards, wanted));

	/* below the threshold no roll: the looter keeps it at once */
	offer(clients[1], "Tunic", LF_ITEM_TIER_UNCOMMON, 50, "tunic-bytes");
	g_assert_true(wait_heard(&realm, heard_of(clients[1])->awards, "Tunic:", 1));
	g_assert_cmpuint(heard_of(clients[0])->rolls->len, ==, 2);
	g_assert_false(has_prefix(heard_of(clients[0])->awards, "Tunic:"));

	/* untiered: rolled by value; two greeds, the seeded dice decide */
	offer(clients[0], "Gold Plate", LF_ITEM_TIER_NONE, LF_PARTY_ROLL_VALUE, "plate-bytes");
	choices[0] = LF_PARTY_ROLL_GREED;
	choices[1] = LF_PARTY_ROLL_GREED;
	choices[2] = LF_PARTY_ROLL_PASS;
	roll_all(&realm, clients, choices, 3, 3);
	g_assert_true(wait_heard(&realm, heard_of(clients[2])->awards, "Gold Plate:", 1));
	first = g_strdup((const gchar *)g_ptr_array_index(heard_of(clients[2])->awards,
	                                                  heard_of(clients[2])->awards->len - 1));
	g_assert_true(g_str_has_prefix(first, "Gold Plate:"));
	g_assert_nonnull(strstr(first, ":greed:1:"));
	g_assert_null(g_strstr_len(first, -1, account_of(clients[2])));

	/* silence passes: the deadline ends the roll */
	offer(clients[0], "Wand", LF_ITEM_TIER_RARE, 300, "wand-bytes");
	g_assert_true(wait_heard(&realm, heard_of(clients[1])->rolls, "", 4));
	g_assert_true(lf_online_party_roll(party_of(clients[1]), 0, LF_PARTY_ROLL_GREED));
	run_for(&realm, 0.2);
	g_assert_false(has_prefix(heard_of(clients[1])->awards, "Wand:"));
	lf_server_groups_advance_clock(groups_of(&realm), LF_PARTY_ROLL_SECONDS + 1);
	g_assert_true(wait_heard(&realm, heard_of(clients[1])->awards, "Wand:", 1));
	g_snprintf(wanted, sizeof(wanted), "Wand:%s:greed:1:wand-bytes", account_of(clients[1]));
	g_assert_true(has_prefix(heard_of(clients[1])->awards, wanted));
	realm_teardown(&realm);
}

static gint
compare_strings(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar *const *)a, *(const gchar *const *)b);
}

/* the same seed and choices give the same winner */
static gchar *
seeded_winner(void)
{
	Realm realm;
	LfOnlineClient *clients[3];
	LfPartyRollChoice choices[3];
	gchar *winner;

	if (!realm_setup(&realm))
		return NULL;
	loot_party(&realm, &clients[0], &clients[1], &clients[2]);
	set_rule(&realm, clients[0], clients[1], LF_PARTY_LOOT_NEED_GREED, NULL, "uncommon");
	lf_server_groups_set_seed(groups_of(&realm), 99);
	offer(clients[0], "Staff", LF_ITEM_TIER_RARE, 100, "staff-bytes");
	choices[0] = choices[1] = choices[2] = LF_PARTY_ROLL_NEED;
	roll_all(&realm, clients, choices, 3, 1);
	g_assert_true(wait_heard(&realm, heard_of(clients[0])->awards, "Staff:", 1));
	/* guest accounts are random: the rollers' order (by account) is what
	 * the seed replays, so the winner is told by its place in that order */
	{
		const gchar *sorted[3];
		const gchar *award;
		guint i;

		for (i = 0; i < 3; i++)
			sorted[i] = account_of(clients[i]);
		qsort(sorted, 3, sizeof(sorted[0]), compare_strings);
		award = (const gchar *)g_ptr_array_index(heard_of(clients[0])->awards, 0);
		winner = NULL;
		for (i = 0; i < 3; i++) {
			g_autofree gchar *prefix = g_strdup_printf("Staff:%s:", sorted[i]);

			if (g_str_has_prefix(award, prefix))
				winner = g_strdup_printf("roller %u", i);
		}
	}
	realm_teardown(&realm);
	return winner;
}

static void
test_loot_seeded(void)
{
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;

	first = seeded_winner();
	if (first == NULL && g_test_failed() == FALSE)
		return;
	second = seeded_winner();
	g_assert_nonnull(first);
	g_assert_cmpstr(first, ==, second);
}

/* ------------------------------------------------------------------ */
/* Ready checks                                                       */

static void
test_ready_check(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	const gchar *done;
	guint check;

	if (!realm_setup(&realm))
		return;
	a = realm_guest(&realm, "Aldric");
	b = realm_guest(&realm, "Brienne");
	c = realm_guest(&realm, "Cyrus");
	join(&realm, a, b);
	join(&realm, a, c);

	/* only the leader asks; nobody answers without a check */
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_READY_CHECK, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused:", 1));
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_READY, NULL, NULL, 1));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused:", 2));

	/* asked: Brienne is ready, Cyrus is not */
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_READY_CHECK, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "ready-check:", 1));
	run_for(&realm, 0.15);
	check = lf_online_party_get_ready_check(party_of(c));
	g_assert_cmpuint(check, >, 0);
	g_assert_cmpint(lf_online_party_get_member(party_of(c), account_of(a))->ready, ==,
	                LF_PARTY_READY_YES);
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_READY, NULL, NULL, 1));
	run_for(&realm, 0.15);
	g_assert_cmpint(lf_online_party_get_member(party_of(c), account_of(b))->ready, ==,
	                LF_PARTY_READY_YES);
	g_assert_true(lf_online_party_send(party_of(c), LF_PARTY_COMMAND_READY, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "ready-done:", 1));
	done = (const gchar *)g_ptr_array_index(heard_of(a)->events, heard_of(a)->events->len - 1);
	g_assert_true(g_str_has_suffix(done, ":Cyrus:2"));
	run_for(&realm, 0.15);
	g_assert_cmpuint(lf_online_party_get_ready_check(party_of(a)), ==, 0);

	/* nobody answers: the deadline ends it with the leader alone ready */
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_READY_CHECK, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "ready-check:", 2));
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_READY_CHECK, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused:", 1));
	lf_server_groups_advance_clock(groups_of(&realm), LF_PARTY_READY_SECONDS + 1);
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "ready-done:", 2));
	done = (const gchar *)g_ptr_array_index(heard_of(b)->events, heard_of(b)->events->len - 1);
	g_assert_true(g_str_has_suffix(done, ":1"));
	g_assert_nonnull(strstr(done, "Brienne"));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Party frames and map pins                                          */

typedef struct {
	LfOnlineParty *party;
	const gchar   *account;
	guint          health;
	const gchar   *room;
} MemberIs;

static gboolean
member_is(gpointer data)
{
	MemberIs *wanted;
	LfPartyMember *member;

	wanted = (MemberIs *)data;
	member = lf_online_party_get_member(wanted->party, wanted->account);
	return member != NULL && member->health == wanted->health &&
	       g_strcmp0(member->room, wanted->room) == 0;
}

static void
test_frames(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	MemberIs wanted;
	LfPartyMember *seen;
	g_autoptr(GArray) frames = NULL;
	g_autoptr(LfMapMarker) pin = NULL;
	g_autoptr(LfMapMarker) here = NULL;
	g_autofree gchar *zone = NULL;
	gfloat origin[3] = { 100.0f, 0.0f, 200.0f };
	LfPartyFrame *frame;

	if (!realm_setup(&realm))
		return;
	a = realm_guest(&realm, "Aldric");
	b = realm_guest(&realm, "Brienne");
	c = realm_guest(&realm, "Cyrus");
	join(&realm, a, b);
	join(&realm, a, c);

	/* Brienne's vitals and place reach Aldric's frames */
	place(&realm, a, "exterior:10,20", 0.0);
	place(&realm, b, "exterior:10,20", 3.0);
	place(&realm, c, "dungeon:44,55", 1.0);
	g_assert_true(lf_online_party_report_vitals(party_of(b), 40, 80, 20, 50, 70, 100, 7));
	/* unchanged vitals are not sent again */
	g_assert_false(lf_online_party_report_vitals(party_of(b), 40, 80, 20, 50, 70, 100, 7));
	wanted.party = party_of(a);
	wanted.account = account_of(b);
	wanted.health = 40;
	wanted.room = "exterior:10,20";
	g_assert_true(run_until(&realm, member_is, &wanted, 10.0));
	seen = lf_online_party_get_member(party_of(a), account_of(b));
	g_assert_cmpuint(seen->max_health, ==, 80);
	g_assert_cmpuint(seen->magicka, ==, 20);
	g_assert_cmpuint(seen->max_magicka, ==, 50);
	g_assert_cmpuint(seen->fatigue, ==, 70);
	g_assert_cmpuint(seen->max_fatigue, ==, 100);
	g_assert_cmpuint(seen->level, ==, 7);
	g_assert_true(seen->online);
	g_assert_cmpfloat_with_epsilon(seen->position[0], 3.0, 0.01);
	zone = lf_party_frames_describe_zone(seen, "exterior:10,20");
	g_assert_cmpstr(zone, ==, "here");
	g_clear_pointer(&zone, g_free);
	wanted.account = account_of(c);
	wanted.health = 1;
	wanted.room = "dungeon:44,55";
	g_assert_true(run_until(&realm, member_is, &wanted, 10.0));
	zone = lf_party_frames_describe_zone(lf_online_party_get_member(party_of(a), account_of(c)),
	                                     "exterior:10,20");
	g_assert_cmpstr(zone, ==, "dungeon 44,55");

	/* frames: the two others, in a column; a click targets, a second clears */
	frames = lf_party_frames_layout(party_of(a), 1280, 720);
	g_assert_cmpuint(frames->len, ==, 2);
	frame = &g_array_index(frames, LfPartyFrame, 0);
	g_assert_cmpstr(frame->member->account, !=, account_of(a));
	g_assert_false(frame->compact);
	g_assert_cmpint(g_array_index(frames, LfPartyFrame, 1).y, >, frame->y);
	g_assert_true(lf_party_frames_click(party_of(a), 1280, 720, frame->x + 5, frame->y + 5));
	g_assert_cmpstr(lf_online_party_get_target(party_of(a)), ==, frame->member->account);
	g_assert_true(lf_party_frames_click(party_of(a), 1280, 720, frame->x + 5, frame->y + 5));
	g_assert_null(lf_online_party_get_target(party_of(a)));
	g_assert_false(lf_party_frames_click(party_of(a), 1280, 720, 1200, 700));
	g_assert_false(lf_online_party_set_target(party_of(a), "nobody"));

	/* map pins: the pixel's centre; in the player's room, its position too */
	pin = lf_party_member_map_marker(lf_online_party_get_member(party_of(a), account_of(c)),
	                                 "exterior:10,20", origin, "exterior");
	g_assert_nonnull(pin);
	g_assert_cmpint(pin->kind, ==, LF_MAP_MARKER_PARTY);
	g_assert_cmpstr(pin->label, ==, "Cyrus");
	g_assert_true(pin->has_map_point);
	g_assert_cmpfloat_with_epsilon(pin->map_x, 44.5, 0.001);
	g_assert_cmpfloat_with_epsilon(pin->map_y, 55.5, 0.001);
	g_assert_false(pin->has_position);
	here = lf_party_member_map_marker(lf_online_party_get_member(party_of(a), account_of(b)),
	                                  "exterior:10,20", origin, "exterior");
	g_assert_true(here->has_position);
	g_assert_cmpfloat_with_epsilon(here->position[0], 103.0f, 0.01);
	g_assert_cmpfloat_with_epsilon(here->position[2], 200.0f, 0.01);
	g_assert_cmpstr(here->space, ==, "exterior");

	/* a raid lays its frames out by subgroup, compact */
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_RAID, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "raid:", 1));
	run_for(&realm, 0.2);
	g_clear_pointer(&frames, g_array_unref);
	frames = lf_party_frames_layout(party_of(a), 1280, 720);
	g_assert_cmpuint(frames->len, ==, 2);
	g_assert_true(g_array_index(frames, LfPartyFrame, 0).compact);

	/* someone who leaves loses the pin and the frame */
	g_assert_true(lf_online_party_send(party_of(c), LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0));
	wait_members(&realm, a, 2);
	g_clear_pointer(&frames, g_array_unref);
	frames = lf_party_frames_layout(party_of(a), 1280, 720);
	g_assert_cmpuint(frames->len, ==, 1);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Kill credit                                                        */

static void
test_credit(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfOnlineClient *stranger;
	gchar wanted[64];

	if (!realm_setup(&realm))
		return;
	a = realm_guest(&realm, "Aldric");
	b = realm_guest(&realm, "Brienne");
	c = realm_guest(&realm, "Cyrus");
	stranger = realm_guest(&realm, "Stranger");
	join(&realm, a, b);
	join(&realm, a, c);
	place(&realm, a, "dungeon:3,4", 0.0);
	place(&realm, b, "dungeon:3,4", 10.0);
	place(&realm, c, "dungeon:3,4", 5000.0);
	place(&realm, stranger, "dungeon:3,4", 1.0);

	/* outside a group nothing is sent */
	g_assert_false(lf_online_party_report_kill(party_of(stranger), 12, "Orc"));

	g_assert_true(lf_online_party_report_kill(party_of(a), 12, "Orc"));
	g_snprintf(wanted, sizeof(wanted), "%s:12:Orc", account_of(a));
	g_assert_true(wait_heard(&realm, heard_of(b)->credits, wanted, 1));
	run_for(&realm, 0.2);
	g_assert_cmpuint(heard_of(c)->credits->len, ==, 0);
	g_assert_cmpuint(heard_of(a)->credits->len, ==, 0);
	g_assert_cmpuint(heard_of(stranger)->credits->len, ==, 0);

	/* another room is out of range */
	place(&realm, b, "dungeon:3,5", 0.0);
	g_assert_true(lf_online_party_report_kill(party_of(a), 7, "Rat"));
	run_for(&realm, 0.3);
	g_assert_cmpuint(heard_of(b)->credits->len, ==, 1);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Reconnects and restarts                                            */

typedef struct {
	LfOnlineParty *party;
	const gchar   *account;
	gboolean       online;
} OnlineIs;

static gboolean
online_is(gpointer data)
{
	OnlineIs *wanted;
	LfPartyMember *member;

	wanted = (OnlineIs *)data;
	member = lf_online_party_get_member(wanted->party, wanted->account);
	return member != NULL && member->online == wanted->online;
}

static void
test_reconnect(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	OnlineIs wanted;
	g_auto(GStrv) members = NULL;
	g_autoptr(GError) error = NULL;

	if (!realm_setup(&realm))
		return;
	a = realm_client(&realm);
	b = realm_client(&realm);
	c = realm_client(&realm);
	realm_login(&realm, a, LF_ONLINE_MODE_REGISTER, "aldric", "Aldric");
	realm_login(&realm, b, LF_ONLINE_MODE_REGISTER, "brienne", "Brienne");
	realm_login(&realm, c, LF_ONLINE_MODE_REGISTER, "cyrus", "Cyrus");
	join(&realm, a, b);
	join(&realm, a, c);
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_RAID, NULL, NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "raid:", 1));
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_MOVE, "Cyrus", NULL, 4));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "moved:", 1));

	/* Brienne drops: she stays, offline, and comes back to her group */
	lf_online_client_disconnect(b);
	wanted.party = party_of(a);
	wanted.account = "brienne";
	wanted.online = FALSE;
	g_assert_true(run_until(&realm, online_is, &wanted, 10.0));
	g_assert_true(has_prefix(heard_of(a)->events, "offline:brienne"));
	g_assert_false(lf_online_party_in_group(party_of(b)));
	b = realm_client(&realm);
	realm_login(&realm, b, LF_ONLINE_MODE_LOGIN, "brienne", NULL);
	wait_members(&realm, b, 3);
	wanted.online = TRUE;
	g_assert_true(run_until(&realm, online_is, &wanted, 10.0));
	g_assert_true(has_prefix(heard_of(a)->events, "online:brienne"));
	g_assert_cmpstr(lf_online_party_get_leader(party_of(b)), ==, "aldric");
	g_assert_cmpint(lf_online_party_get_kind(party_of(b)), ==, LF_PARTY_KIND_RAID);

	/* the server restarts: the raid group comes back from the store */
	lf_online_client_disconnect(a);
	lf_online_client_disconnect(b);
	lf_online_client_disconnect(c);
	run_for(&realm, 0.3);
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	server_start(&realm);
	g_assert_cmpuint(lf_server_groups_get_count(groups_of(&realm)), ==, 1);
	members = lf_server_groups_list_members(groups_of(&realm), "brienne");
	g_assert_nonnull(members);
	g_assert_cmpuint(g_strv_length(members), ==, 3);
	g_assert_true(g_strv_contains((const gchar *const *)members, "aldric"));
	g_assert_true(g_strv_contains((const gchar *const *)members, "cyrus"));
	g_assert_cmpstr(lf_server_groups_get_leader(groups_of(&realm), "cyrus"), ==, "aldric");
	g_assert_cmpint(lf_server_groups_get_kind(groups_of(&realm), "cyrus"), ==, LF_PARTY_KIND_RAID);
	g_assert_cmpuint(lf_server_groups_get_subgroup(groups_of(&realm), "cyrus"), ==, 4);

	a = realm_client(&realm);
	b = realm_client(&realm);
	realm_login(&realm, a, LF_ONLINE_MODE_LOGIN, "aldric", NULL);
	realm_login(&realm, b, LF_ONLINE_MODE_LOGIN, "brienne", NULL);
	wait_members(&realm, a, 3);
	wait_members(&realm, b, 3);
	g_assert_true(lf_online_party_is_leader(party_of(a)));
	g_assert_false(lf_online_party_get_member(party_of(a), "cyrus")->online);
	g_assert_cmpuint(lf_online_party_get_member(party_of(b), "cyrus")->subgroup, ==, 4);

	/* Cyrus stays away past group-offline-timeout: dropped */
	lf_server_config_set_from_string(realm.config, "group-offline-timeout", "600", &error);
	g_assert_no_error(error);
	lf_server_groups_advance_clock(groups_of(&realm), 601.0);
	wait_members(&realm, a, 2);
	g_assert_true(has_prefix(heard_of(b)->events, "left:cyrus"));
	g_assert_null(lf_server_groups_list_members(groups_of(&realm), "cyrus"));
	realm_teardown(&realm);
}

/* the groups record in the store: written, read back, damage refused */
static void
test_store(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) loaded = NULL;
	g_autoptr(GVariant) document = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	guint64 next;
	guint steps;

	dir = g_dir_make_tmp("lf-groups-store-XXXXXX", &error);
	g_assert_no_error(error);
	path = g_build_filename(dir, "realm.db", NULL);
	store = lf_server_store_new(path, &error);
	g_assert_no_error(error);

	/* none yet */
	loaded = lf_server_store_load_groups(store, &error);
	g_assert_null(loaded);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next-id", "t", (guint64)7);
	g_variant_dict_insert_value(&dict, "groups", g_variant_new_array(G_VARIANT_TYPE_VARDICT, NULL, 0));
	g_assert_true(lf_server_store_save_groups(store, g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	loaded = lf_server_store_load_groups(store, &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(loaded, "next-id", "t", &next));
	g_assert_cmpuint(next, ==, 7);

	/* not a dictionary */
	g_assert_false(lf_server_store_save_groups(store, g_variant_new_string("nope"), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a current document converts in no steps; format 3 (U16.3's first
	 * layout, before U16.2's format 4) in one step that keeps the
	 * section; an older format of a kind that did not exist then has no
	 * steps and is refused */
	document = g_variant_ref_sink(g_variant_new_parsed(
		"(uint32 4, {'groups': <{'next-id': <uint64 2>, 'groups': <@aa{sv} []>}>}, "
		"{'groups': uint32 1})"));
	converted = lf_server_store_convert(LF_SERVER_RECORD_GROUPS, document, &steps, &error);
	g_assert_no_error(error);
	g_assert_nonnull(converted);
	/* M18: formats 5 .. 7 changed no groups record: a step each */
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 4);
	g_clear_pointer(&document, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	document = g_variant_ref_sink(g_variant_new_parsed(
		"(uint32 3, {'groups': <{'next-id': <uint64 2>, 'groups': <@aa{sv} []>}>}, "
		"{'groups': uint32 1})"));
	converted = lf_server_store_convert(LF_SERVER_RECORD_GROUPS, document, &steps, &error);
	g_assert_no_error(error);
	g_assert_nonnull(converted);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 3);
	g_clear_pointer(&document, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	document = g_variant_ref_sink(g_variant_new_parsed(
		"(uint32 1, {'groups': <@a{sv} {}>}, {'groups': uint32 1})"));
	converted = lf_server_store_convert(LF_SERVER_RECORD_GROUPS, document, &steps, &error);
	g_assert_null(converted);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);

	g_clear_object(&store);
	{
		g_autofree gchar *wal = g_strconcat(path, "-wal", NULL);
		g_autofree gchar *shm = g_strconcat(path, "-shm", NULL);

		g_unlink(path);
		g_unlink(wal);
		g_unlink(shm);
	}
	g_rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* Refusals                                                           */

static void
test_refused(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfOnlineClient *bad;

	if (!realm_setup(&realm))
		return;
	a = realm_guest(&realm, "Aldric");
	b = realm_guest(&realm, "Brienne");
	c = realm_guest(&realm, "Cyrus");
	join(&realm, a, b);

	/* commands without authority change nothing */
	g_assert_true(lf_online_party_send(party_of(c), LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0));
	g_assert_true(lf_online_party_send(party_of(c), LF_PARTY_COMMAND_ROLL, NULL, "need", 77));
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_ASSIGN, "Aldric", NULL, 1));
	g_assert_true(lf_online_party_send(party_of(b), LF_PARTY_COMMAND_LOOT_RULE, NULL, NULL,
	                                   LF_PARTY_LOOT_ROUND_ROBIN));
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_LOOT_RULE, NULL, NULL, 9));
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_INVITE, "Aldric", NULL, 0));
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_KICK, "Aldric", NULL, 0));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "refused:", 2));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused:", 2));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused:", 3));
	g_assert_cmpint(lf_server_groups_get_loot_rule(groups_of(&realm), account_of(a)), ==,
	                LF_PARTY_LOOT_FREE_FOR_ALL);
	g_assert_cmpuint(member_count(a), ==, 2);
	g_assert_cmpint(lf_online_client_get_state(c), ==, LF_ONLINE_STATE_ONLINE);

	/* the encoder refuses what the server would refuse (and says so) */
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*bad group message*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*bad group message*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*bad group message*");
	g_assert_false(lf_online_client_send(c, LF_ONLINE_OPCODE_PARTY,
	                                     g_variant_new("(yssu)", (guint8)200, "", "", (guint32)0)));
	g_assert_false(lf_online_client_send(c, LF_ONLINE_OPCODE_VITALS,
	                                     g_variant_new("(uuuuuuu)", 90u, 80u, 0u, 0u, 0u, 0u, 1u)));
	g_assert_false(lf_online_client_send(c, LF_ONLINE_OPCODE_KILL, g_variant_new("(is)", -5, "Orc")));
	g_test_assert_expected_messages();

	/* a malformed group message on the wire closes the connection */
	bad = realm_guest(&realm, "Mallory");
	{
		g_autoptr(GBytes) frame = NULL;
		g_autoptr(GVariant) payload = NULL;
		g_autoptr(GBytes) data = NULL;

		payload = g_variant_ref_sink(g_variant_new("(uuuuuuu)", 500000u, 600000u, 0u, 0u, 0u, 0u, 0u));
		data = g_variant_get_data_as_bytes(payload);
		frame = lrg_mmo_protocol_encode(LF_ONLINE_OPCODE_VITALS, 50, data, FALSE, NULL);
		g_assert_nonnull(frame);
		g_assert_true(lf_online_client_send_raw(bad, frame));
	}
	g_assert_true(run_until(&realm, settled, bad, 10.0));
	run_for(&realm, 0.5);
	g_assert_cmpint(lf_online_client_get_state(bad), !=, LF_ONLINE_STATE_ONLINE);
	/* the group lives on */
	g_assert_cmpuint(member_count(a), ==, 2);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The Portal Stone's party follow                                    */

static void
test_portal(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	const gchar *where;
	const gchar *opener;
	gint x;
	gint y;

	if (!realm_setup(&realm))
		return;
	a = realm_guest(&realm, "Aldric");
	b = realm_guest(&realm, "Brienne");
	c = realm_guest(&realm, "Cyrus");
	join(&realm, a, b);
	join(&realm, a, c);
	place(&realm, a, "exterior:5,6", 0.0);
	place(&realm, b, "exterior:5,6", 4.0);
	place(&realm, c, "exterior:9,9", 0.0);

	/* Aldric's stone opens a portal to pixel (123, 45): Brienne may follow */
	g_assert_true(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_PORTAL, NULL, "Daggerfall",
	                                   45u * 1000u + 123u));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "portal:", 1));
	g_assert_true(lf_online_party_get_portal(party_of(b), &x, &y, &where, &opener));
	g_assert_cmpint(x, ==, 123);
	g_assert_cmpint(y, ==, 45);
	g_assert_cmpstr(where, ==, "Daggerfall");
	g_assert_cmpstr(opener, ==, "Aldric");
	lf_online_party_close_portal(party_of(b));
	g_assert_false(lf_online_party_get_portal(party_of(b), NULL, NULL, NULL, NULL));
	/* Cyrus is elsewhere; Aldric does not follow himself */
	run_for(&realm, 0.2);
	g_assert_false(has_prefix(heard_of(c)->events, "portal:"));
	g_assert_false(lf_online_party_get_portal(party_of(a), NULL, NULL, NULL, NULL));

	/* nobody near: refused; off the map: the encoder refuses it */
	g_assert_true(lf_online_party_send(party_of(c), LF_PARTY_COMMAND_PORTAL, NULL, "Wayrest", 7));
	g_assert_true(wait_heard(&realm, heard_of(c)->events, "refused:", 1));
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*bad group message*");
	g_assert_false(lf_online_party_send(party_of(a), LF_PARTY_COMMAND_PORTAL, NULL, "Nowhere",
	                                    600u * 1000u));
	g_test_assert_expected_messages();
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The gaps unit (G4): awards to a winner who went away               */

/* an item state the market's rules take, serialized as the wire's bytes */
static GBytes *
real_item_bytes(guint64 uid)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) built = NULL;
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "uid", "t", uid);
	g_variant_dict_insert(&dict, "template", "i", (gint32)35);
	g_variant_dict_insert(&dict, "group", "i", (gint32)3);
	g_variant_dict_insert(&dict, "group-index", "i", (gint32)5);
	g_variant_dict_insert(&dict, "material", "i", (gint32)0);
	g_variant_dict_insert(&dict, "condition", "i", (gint32)100);
	g_variant_dict_insert(&dict, "max-condition", "i", (gint32)100);
	g_variant_dict_insert(&dict, "stack", "i", (gint32)1);
	g_variant_dict_insert(&dict, "dye", "i", (gint32)0);
	g_variant_dict_insert(&dict, "variant", "i", (gint32)0);
	g_variant_dict_insert(&dict, "message", "i", (gint32)0);
	g_variant_dict_insert(&dict, "value", "i", (gint32)40);
	g_variant_dict_insert(&dict, "weight", "d", 1.0);
	g_variant_dict_insert(&dict, "archive", "i", (gint32)0);
	g_variant_dict_insert(&dict, "record", "i", (gint32)0);
	g_variant_dict_insert_value(&dict, "enchantments", g_variant_new_array(G_VARIANT_TYPE("(ii)"), NULL, 0));
	built = g_variant_ref_sink(g_variant_dict_end(&dict));
	state = g_variant_get_normal_form(built);
	return g_variant_get_data_as_bytes(state);
}

/* a loot message carrying a real item state */
static void
offer_real(
	LfOnlineClient *client,
	const gchar    *item,
	GBytes         *bytes
){
	GVariantBuilder items;

	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&items, "(syu@ay)", item, (guint8)LF_ITEM_TIER_COMMON, (guint32)40,
	                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, bytes, TRUE));
	g_assert_true(lf_online_client_send(client, LF_ONLINE_OPCODE_LOOT,
	                                    g_variant_new("(s@a(syuay))", "a body", g_variant_builder_end(&items))));
}

typedef struct {
	Realm       *realm;
	const gchar *account;
} OfflineWait;

static gboolean
is_offline(gpointer data)
{
	OfflineWait *wait;

	wait = (OfflineWait *)data;
	return lf_server_find_player(wait->realm->server, wait->account) == NULL;
}

/* the looter keeps the item but left: it waits in the mailbox */
static void
test_loot_away_registered(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfOnlineClient *back;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GPtrArray) entries = NULL;
	g_autoptr(GError) error = NULL;
	LfServerMarket *market;
	OfflineWait wait;
	guint loot;
	guint i;

	if (!realm_setup(&realm))
		return;
	a = realm_client(&realm);
	realm_login(&realm, a, LF_ONLINE_MODE_REGISTER, "aldric", "Aldric");
	b = realm_client(&realm);
	realm_login(&realm, b, LF_ONLINE_MODE_REGISTER, "brienne", "Brienne");
	c = realm_client(&realm);
	realm_login(&realm, c, LF_ONLINE_MODE_REGISTER, "cyrus", "Cyrus");
	join(&realm, a, b);
	join(&realm, a, c);
	place(&realm, a, "dungeon:10,20", 0.0);
	place(&realm, b, "dungeon:10,20", 2.0);
	place(&realm, c, "dungeon:10,20", 4.0);
	set_rule(&realm, a, b, LF_PARTY_LOOT_MASTER_LOOTER, "Brienne", NULL);

	/* Cyrus loots; Brienne (the master looter) and Cyrus (who keeps what
	 * nobody playing takes) both leave before it is handed out */
	bytes = real_item_bytes(9001);
	offer_real(c, "Steel Longsword", bytes);
	g_assert_true(wait_heard(&realm, heard_of(b)->rolls, "", 1));
	lf_online_client_disconnect(b);
	lf_online_client_disconnect(c);
	wait.realm = &realm;
	wait.account = "brienne";
	g_assert_true(run_until(&realm, is_offline, &wait, 10.0));
	wait.account = "cyrus";
	g_assert_true(run_until(&realm, is_offline, &wait, 10.0));
	lf_server_groups_advance_clock(groups_of(&realm), LF_PARTY_ROLL_SECONDS + 1);
	run_for(&realm, 0.3);

	/* the item waits as a loot delivery, a market item of hers */
	market = lf_server_get_market(realm.server);
	entries = lf_server_delivery_queue_list(lf_server_market_get_deliveries(market), "cyrus", &error);
	g_assert_no_error(error);
	loot = 0;
	for (i = 0; i < entries->len; i++) {
		LfServerDelivery *entry = (LfServerDelivery *)g_ptr_array_index(entries, i);

		if (lf_server_delivery_get_kind(entry) == LF_MARKET_DELIVERY_LOOT) {
			loot++;
			g_assert_cmpstr(lf_market_item_get_name(lf_server_delivery_get_item(entry)), ==, "Steel Longsword");
			g_assert_true(lf_server_delivery_is_collectable(entry));
		}
	}
	g_assert_cmpuint(loot, ==, 1);
	/* he comes back to it */
	back = realm_client(&realm);
	realm_login(&realm, back, LF_ONLINE_MODE_LOGIN, "cyrus", "Cyrus");
	g_assert_cmpint(lf_server_market_get_purse(market, "cyrus"), ==, 0);
	realm_teardown(&realm);
}

/* a guest looter who left: its session mailbox pays it on resume */
static void
test_loot_away_guest(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfOnlineClient *back;
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *account = NULL;
	g_autofree gchar *token = NULL;
	LfServerWorld *world;
	OfflineWait wait;

	if (!realm_setup(&realm))
		return;
	loot_party(&realm, &a, &b, &c);
	set_rule(&realm, a, b, LF_PARTY_LOOT_MASTER_LOOTER, "Brienne", NULL);
	account = g_strdup(account_of(c));
	token = g_strdup(lf_online_client_get_token(c));
	world = lf_server_get_world(realm.server);
	/* only guests have a session mailbox */
	g_assert_false(lf_server_world_hold_guest_award(world, "aldric", 5, NULL, "no"));

	bytes = real_item_bytes(9002);
	offer_real(c, "Steel Longsword", bytes);
	g_assert_true(wait_heard(&realm, heard_of(b)->rolls, "", 1));
	/* the master looter and the looter (who would keep it) both leave */
	wait.realm = &realm;
	wait.account = account_of(b);
	lf_online_client_disconnect(b);
	g_assert_true(run_until(&realm, is_offline, &wait, 10.0));
	/* the connection drops without a goodbye: the guest's token stays good */
	wait.account = account;
	g_ptr_array_remove(realm.clients, c);
	g_assert_true(run_until(&realm, is_offline, &wait, 10.0));
	lf_server_groups_advance_clock(groups_of(&realm), LF_PARTY_ROLL_SECONDS + 1);
	run_for(&realm, 0.3);
	g_assert_cmpuint(lf_server_world_count_guest_awards(world, account), ==, 1);

	/* the guest resumes its session: paid, nothing left owed */
	back = realm_client(&realm);
	g_assert_true(lf_online_client_connect(back, "localhost", lf_server_get_port(realm.server),
	                                       LF_ONLINE_MODE_RESUME, "", token, "Cyrus", NULL));
	g_assert_true(run_until(&realm, settled, back, 30.0));
	g_assert_cmpint(lf_online_client_get_state(back), ==, LF_ONLINE_STATE_ONLINE);
	run_for(&realm, 0.3);
	g_assert_cmpuint(lf_server_world_count_guest_awards(world, account), ==, 0);
	realm_teardown(&realm);
}

int
main(
	int   argc,
	char *argv[]
){
	/* the isolated data dirs hold no GSettings schemas: no proxy resolver */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/parties/rules", test_rules);
	g_test_add_func("/online/parties/invites", test_invites);
	g_test_add_func("/online/parties/leader", test_leader);
	g_test_add_func("/online/parties/raid", test_raid);
	g_test_add_func("/online/parties/loot-round-robin", test_loot_round_robin);
	g_test_add_func("/online/parties/loot-master", test_loot_master);
	g_test_add_func("/online/parties/loot-need-greed", test_loot_need_greed);
	g_test_add_func("/online/parties/loot-away-registered", test_loot_away_registered);
	g_test_add_func("/online/parties/loot-away-guest", test_loot_away_guest);
	g_test_add_func("/online/parties/loot-seeded", test_loot_seeded);
	g_test_add_func("/online/parties/ready-check", test_ready_check);
	g_test_add_func("/online/parties/frames", test_frames);
	g_test_add_func("/online/parties/credit", test_credit);
	g_test_add_func("/online/parties/reconnect", test_reconnect);
	g_test_add_func("/online/parties/store", test_store);
	g_test_add_func("/online/parties/refused", test_refused);
	g_test_add_func("/online/parties/portal", test_portal);

	return g_test_run();
}
