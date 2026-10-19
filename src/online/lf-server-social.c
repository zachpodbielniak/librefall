/*
 * lf-server-social.c - the realm's presence: chat routing, emotes, dice,
 * the roster, friends and ignores, channels, reports and moderation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  One #Player per logged-in account holds what the
 * routing needs at once: the display name, the friends and ignores, the
 * channels, the mute, the body's look and pose, the last lines (a
 * report's context).  Accounts keep the friends, ignores and channels
 * in their record's "social" section and the mute in "moderation"
 * (format 4, docs/online/state.org); every change is written at once.
 * A friendship is kept on both sides: a request is OUTGOING for the
 * asker and INCOMING for the asked, a friendship FRIEND for both, so
 * either record alone tells the truth; an offline side's record is
 * read, changed and written.
 *
 * Trust: a client only asks.  Rooms, positions, roles and the dice come
 * from the server; every request takes a token of the player's chat or
 * social bucket (LrgMmoGate), chat lines are limited in length, and the
 * mute and the ignore lists are applied here, never by the receiver.
 */

#include "librefall.h"
#include "online/lf-server-world-private.h"

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* the lines of a player kept as a report's context */
#define RECENT_LINES (6)

/* chat lines dropped within this window that make a flood */
#define FLOOD_WINDOW_US (60 * G_TIME_SPAN_SECOND)
#define FLOOD_DROPS (10)

/* party slots are asked again this often */
#define PARTY_REFRESH_US (500 * G_TIME_SPAN_MILLISECOND)

/* a mute without a length */
#define DEFAULT_MUTE_MINUTES (10)

typedef struct {
	LfOnlineFriendState  state;     /* from the owner's side */
	gchar               *display;   /* the other's display name, last seen */
} Friend;

typedef struct {
	gchar          *account;
	gchar          *display;
	gboolean        guest;
	GHashTable     *friends;      /* account -> Friend* */
	GHashTable     *ignored;      /* account -> display name */
	GHashTable     *channels;     /* channel names joined (a set) */
	gint64          muted_until;  /* Unix seconds, 0: not muted */
	gchar          *mute_reason;
	gchar          *muted_by;
	guint           kicks;
	LfRace          race;
	LfMobileGender  gender;
	guint           variant;
	LfOnlineEmote   emote;
	gint64          emote_until_us;
	gchar          *room;         /* the room the roster last showed */
	LfOnlineRole    role;         /* the role the roster last showed */
	guint           party_slot;
	guint           drops;
	gint64          drops_since_us;
	GQueue         *recent;       /* gchar* "channel: text", newest last */
	GVariant       *looks;        /* M21 integration: a(ss) worn looks, NULL: none sent */
} Player;

struct _LfServerSocial {
	GObject            parent_instance;
	LfServer          *server;        /* borrowed: the server owns us */
	GHashTable        *players;       /* account -> Player* */
	LrgMmoGate        *chat_gate;
	LrgMmoGate        *social_gate;
	GRand             *rand;
	LfServerPartyFunc  party_func;
	gpointer           party_data;
	GDestroyNotify     party_destroy;
	guint64            dropped;
	gint64             last_party_us;
};

G_DEFINE_FINAL_TYPE(LfServerSocial, lf_server_social, G_TYPE_OBJECT)

enum {
	SIGNAL_CHAT_ROUTED,
	SIGNAL_REPORT_FILED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void send_friends(LfServerSocial *self, Player *player);

/* ------------------------------------------------------------------ */
/* Players                                                            */

static void
friend_free(gpointer data)
{
	Friend *friend;

	friend = (Friend *)data;
	g_free(friend->display);
	g_free(friend);
}

static Friend *
friend_new(
	LfOnlineFriendState  state,
	const gchar         *display
){
	Friend *friend;

	friend = g_new0(Friend, 1);
	friend->state = state;
	friend->display = g_strdup(display != NULL ? display : "");
	return friend;
}

static void
player_free(gpointer data)
{
	Player *player;

	player = (Player *)data;
	g_free(player->account);
	g_free(player->display);
	g_clear_pointer(&player->friends, g_hash_table_unref);
	g_clear_pointer(&player->ignored, g_hash_table_unref);
	g_clear_pointer(&player->channels, g_hash_table_unref);
	g_free(player->mute_reason);
	g_free(player->muted_by);
	g_free(player->room);
	if (player->recent != NULL)
		g_queue_free_full(player->recent, g_free);
	g_clear_pointer(&player->looks, g_variant_unref);
	g_free(player);
}

static GHashTable *
new_friends_table(void)
{
	return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, friend_free);
}

static GHashTable *
new_string_table(void)
{
	return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

static gint64
now_seconds(void)
{
	return g_get_real_time() / G_USEC_PER_SEC;
}

static LfServerConfig *
config_of(LfServerSocial *self)
{
	return lf_server_get_config(self->server);
}

static Player *
find_player(
	LfServerSocial *self,
	const gchar    *account
){
	return account != NULL ? (Player *)g_hash_table_lookup(self->players, account) : NULL;
}

/* the friends of a "social" section, a{s(us)} */
static void
read_friends(
	GVariant   *section,
	GHashTable *friends
){
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	const gchar *account;
	guint32 state;
	const gchar *display;

	list = g_variant_lookup_value(section, "friends", G_VARIANT_TYPE("a{s(us)}"));
	if (list == NULL)
		return;
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "{&s(u&s)}", &account, &state, &display)) {
		/* a damaged entry is dropped, never guessed at */
		if (!lf_online_account_is_valid(account) || state > LF_ONLINE_FRIEND_FRIEND)
			continue;
		g_hash_table_replace(friends, g_strdup(account),
		                     friend_new((LfOnlineFriendState)state, display));
	}
}

static GVariant *
build_social(Player *player)
{
	GVariantBuilder friends;
	GVariantBuilder ignored;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	g_autoptr(GPtrArray) channels = NULL;

	g_variant_builder_init(&friends, G_VARIANT_TYPE("a{s(us)}"));
	g_hash_table_iter_init(&iter, player->friends);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		Friend *friend;

		friend = (Friend *)value;
		g_variant_builder_add(&friends, "{s(us)}", (const gchar *)key, (guint32)friend->state,
		                      friend->display);
	}
	g_variant_builder_init(&ignored, G_VARIANT_TYPE("a{ss}"));
	g_hash_table_iter_init(&iter, player->ignored);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&ignored, "{ss}", (const gchar *)key, (const gchar *)value);
	channels = g_ptr_array_new();
	g_hash_table_iter_init(&iter, player->channels);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(channels, key);
	g_ptr_array_sort_values(channels, (GCompareFunc)g_strcmp0);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "friends", g_variant_builder_end(&friends));
	g_variant_dict_insert_value(&dict, "ignored", g_variant_builder_end(&ignored));
	g_variant_dict_insert_value(&dict, "channels",
	                            g_variant_new_strv((const gchar * const *)channels->pdata,
	                                               (gssize)channels->len));
	return g_variant_dict_end(&dict);
}

static GVariant *
build_moderation(
	gint64       muted_until,
	const gchar *reason,
	const gchar *by,
	guint        kicks
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "muted-until", "x", muted_until);
	g_variant_dict_insert(&dict, "mute-reason", "s", reason != NULL ? reason : "");
	g_variant_dict_insert(&dict, "muted-by", "s", by != NULL ? by : "");
	g_variant_dict_insert(&dict, "kicks", "u", (guint32)kicks);
	return g_variant_dict_end(&dict);
}

/* writes a player's friends, ignores and channels (guests: nothing) */
static void
save_social(
	LfServerSocial *self,
	Player         *player
){
	g_autoptr(GError) error = NULL;

	if (player->guest)
		return;
	if (!lf_server_store_save_account_section(lf_server_get_store(self->server), player->account,
	                                          "social", build_social(player), &error))
		g_warning("online social: %s: %s", player->account, error->message);
}

static void
save_moderation(
	LfServerSocial *self,
	Player         *player
){
	g_autoptr(GError) error = NULL;

	if (player->guest)
		return;
	if (!lf_server_store_save_account_section(lf_server_get_store(self->server), player->account,
	                                          "moderation",
	                                          build_moderation(player->muted_until,
	                                                           player->mute_reason,
	                                                           player->muted_by, player->kicks),
	                                          &error))
		g_warning("online social: %s: %s", player->account, error->message);
}

/* the player's stored social and moderation sections, or a guest's
 * defaults: the realm and trade channels */
static void
load_player(
	LfServerSocial *self,
	Player         *player
){
	g_autoptr(GVariant) social = NULL;
	g_autoptr(GVariant) moderation = NULL;
	g_autoptr(GError) error = NULL;
	LfServerStore *store;

	store = lf_server_get_store(self->server);
	if (!player->guest) {
		social = lf_server_store_load_account_section(store, player->account, "social", &error);
		if (social == NULL && error != NULL && !g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
			g_warning("online social: %s: %s", player->account, error->message);
		g_clear_error(&error);
		moderation = lf_server_store_load_account_section(store, player->account, "moderation",
		                                                  &error);
		if (moderation == NULL && error != NULL &&
		    !g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
			g_warning("online social: %s: %s", player->account, error->message);
	}

	if (social != NULL) {
		g_autoptr(GVariant) ignored = NULL;
		g_autofree const gchar **channels = NULL;
		GVariantIter iter;
		const gchar *account;
		const gchar *display;
		guint i;

		read_friends(social, player->friends);
		ignored = g_variant_lookup_value(social, "ignored", G_VARIANT_TYPE("a{ss}"));
		if (ignored != NULL) {
			g_variant_iter_init(&iter, ignored);
			while (g_variant_iter_next(&iter, "{&s&s}", &account, &display)) {
				if (lf_online_account_is_valid(account))
					g_hash_table_replace(player->ignored, g_strdup(account), g_strdup(display));
			}
		}
		if (g_variant_lookup(social, "channels", "^a&s", &channels)) {
			for (i = 0; channels[i] != NULL; i++) {
				g_autofree gchar *name = lf_online_channel_name_normalize(channels[i]);

				if (name != NULL &&
				    g_hash_table_size(player->channels) < lf_server_config_get_max_channels(config_of(self)))
					g_hash_table_add(player->channels, g_steal_pointer(&name));
			}
		}
	} else {
		g_hash_table_add(player->channels, g_strdup("realm"));
		g_hash_table_add(player->channels, g_strdup("trade"));
	}

	if (moderation != NULL) {
		const gchar *reason;
		const gchar *by;
		guint32 kicks;

		if (!g_variant_lookup(moderation, "muted-until", "x", &player->muted_until))
			player->muted_until = 0;
		if (g_variant_lookup(moderation, "mute-reason", "&s", &reason))
			player->mute_reason = g_strdup(reason);
		if (g_variant_lookup(moderation, "muted-by", "&s", &by))
			player->muted_by = g_strdup(by);
		if (g_variant_lookup(moderation, "kicks", "u", &kicks))
			player->kicks = kicks;
		/* a mute that ended while the player was away is over */
		if (player->muted_until != 0 && player->muted_until <= now_seconds())
			player->muted_until = 0;
	}
}

/* ------------------------------------------------------------------ */
/* Sending                                                            */

static void
notice(
	LfServerSocial     *self,
	Player             *player,
	LfOnlineNoticeKind  kind,
	const gchar        *text
){
	lf_server_notify(self->server, player->account, kind, text);
}

/* a notice of several lines: one notice per line */
static void
notice_lines(
	LfServerSocial     *self,
	const gchar        *account,
	LfOnlineNoticeKind  kind,
	const gchar        *text
){
	g_auto(GStrv) lines = NULL;
	guint i;

	lines = g_strsplit(text, "\n", 64);
	for (i = 0; lines[i] != NULL; i++) {
		if (lines[i][0] != '\0')
			lf_server_notify(self->server, account, kind, lines[i]);
	}
}

static void
send_event(
	LfServerSocial      *self,
	Player              *player,
	LfOnlineSocialEvent  kind,
	const gchar         *display,
	const gchar         *text
){
	lf_server_send_to(self->server, player->account, LF_ONLINE_OPCODE_SOCIAL_EVENT,
	                  g_variant_new("(yss)", (guint8)kind,
	                                display != NULL && lf_online_display_name_is_valid(display)
	                                ? display : "",
	                                text != NULL ? text : ""));
}

static void
refuse(
	LfServerSocial *self,
	Player         *player,
	const gchar    *text
){
	send_event(self, player, LF_ONLINE_SOCIAL_EVENT_REFUSED, NULL, text);
}

/* ------------------------------------------------------------------ */
/* Where players are                                                  */

static const gchar *
room_of(
	LfServerSocial *self,
	Player         *player
){
	return lf_server_get_player_room(self->server, player->account);
}

static gboolean
distance_ok(
	LfServerSocial *self,
	Player         *a,
	Player         *b,
	gdouble         limit
){
	gdouble pa[3];
	gdouble pb[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;

	if (!lf_server_get_player_position(self->server, a->account, pa) ||
	    !lf_server_get_player_position(self->server, b->account, pb))
		return FALSE;
	dx = pa[0] - pb[0];
	dy = pa[1] - pb[1];
	dz = pa[2] - pb[2];
	return sqrt(dx * dx + dy * dy + dz * dz) <= limit;
}

static gboolean
ignores(
	Player *who,
	Player *whom
){
	return g_hash_table_contains(who->ignored, whom->account);
}

static gboolean
are_friends(
	Player *a,
	Player *b
){
	Friend *friend;

	friend = (Friend *)g_hash_table_lookup(a->friends, b->account);
	return friend != NULL && friend->state == LF_ONLINE_FRIEND_FRIEND;
}

/* an online player by display name (any case); NULL with a refusal text */
static Player *
resolve_online(
	LfServerSocial  *self,
	const gchar     *name,
	gchar          **why
){
	g_autofree gchar *wanted = NULL;
	GHashTableIter iter;
	gpointer value;
	Player *found;
	guint count;

	found = NULL;
	count = 0;
	if (name == NULL || name[0] == '\0') {
		*why = g_strdup(LF_TR("Name a player."));
		return NULL;
	}
	wanted = g_utf8_casefold(name, -1);
	g_hash_table_iter_init(&iter, self->players);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Player *player;
		g_autofree gchar *folded = NULL;

		player = (Player *)value;
		folded = g_utf8_casefold(player->display, -1);
		if (g_strcmp0(folded, wanted) == 0) {
			found = player;
			count++;
		}
	}
	if (count == 0) {
		*why = g_strdup_printf(LF_TR("No player called %s is online."), name);
		return NULL;
	}
	if (count > 1) {
		*why = g_strdup_printf(LF_TR("Several players are called %s."), name);
		return NULL;
	}
	return found;
}

/* an entry of @owner's friend table by its display name (any case) */
static const gchar *
friend_by_name(
	GHashTable  *table,
	gboolean     friends,
	const gchar *name
){
	g_autofree gchar *wanted = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	if (name == NULL)
		return NULL;
	wanted = g_utf8_casefold(name, -1);
	g_hash_table_iter_init(&iter, table);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_autofree gchar *folded = NULL;

		folded = g_utf8_casefold(friends ? ((Friend *)value)->display : (const gchar *)value, -1);
		if (g_strcmp0(folded, wanted) == 0)
			return (const gchar *)key;
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* The body's flags                                                   */

static void
update_flags(
	LfServerSocial *self,
	Player         *player,
	gint64          now_us
){
	LfOnlineEmote emote;

	emote = player->emote_until_us > now_us ? player->emote : LF_ONLINE_EMOTE_NONE;
	lf_server_set_player_flags(self->server, player->account,
	                           lf_online_player_flags_pack(player->race, player->gender,
	                                                       player->variant, emote,
	                                                       player->party_slot,
	                                                       lf_server_get_player_role(self->server,
	                                                                                 player->account),
	                                                       player->guest));
}

/* ------------------------------------------------------------------ */
/* The roster                                                         */

static GVariant *
roster_entry(
	LfServerSocial *self,
	Player         *viewer,
	Player         *player,
	gboolean        gone
){
	const gchar *room;
	const gchar *viewer_room;
	guint8 flags;

	room = gone ? NULL : room_of(self, player);
	viewer_room = viewer != NULL ? room_of(self, viewer) : NULL;
	flags = 0;
	if (player->guest)
		flags |= LF_ONLINE_ROSTER_GUEST;
	if (viewer != NULL && are_friends(viewer, player))
		flags |= LF_ONLINE_ROSTER_FRIEND;
	if (room != NULL && viewer_room != NULL && strcmp(room, viewer_room) == 0)
		flags |= LF_ONLINE_ROSTER_SAME_ROOM;
	/* the gaps unit (G4): the guild tag is the realm character's highest
	 * Daggerfall guild title (imported), cut to the wire's limit */
	{
		g_autofree gchar *title = NULL;
		LfServerWorld *world;

		world = lf_server_get_world(self->server);
		title = world != NULL && !gone ? lf_server_world_get_guild_title(world, player->account) : NULL;
		if (title != NULL && strlen(title) > LF_ONLINE_MAX_GUILD_TAG)
			*g_utf8_find_prev_char(title, title + LF_ONLINE_MAX_GUILD_TAG + 1) = '\0';
		if (title != NULL && !lf_online_text_is_clean(title, LF_ONLINE_MAX_GUILD_TAG))
			g_clear_pointer(&title, g_free);
		return g_variant_new("(ssstyy)", player->display, room != NULL ? room : "", title != NULL ? title : "",
		                     gone ? (guint64)0 : lf_server_get_player_entity(self->server, player->account),
		                     (guint8)(gone ? LF_ONLINE_ROLE_PLAYER
		                                   : lf_server_get_player_role(self->server, player->account)),
		                     flags);
	}
}

static void
send_roster(
	LfServerSocial *self,
	Player         *viewer
){
	GVariantBuilder builder;
	GHashTableIter iter;
	gpointer value;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ssstyy)"));
	g_hash_table_iter_init(&iter, self->players);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_variant_builder_add_value(&builder, roster_entry(self, viewer, (Player *)value, FALSE));
	lf_server_send_to(self->server, viewer->account, LF_ONLINE_OPCODE_ROSTER,
	                  g_variant_new("(@a(ssstyy))", g_variant_builder_end(&builder)));
}

/* one roster change to everyone but @player (who has it already) */
static void
broadcast_presence(
	LfServerSocial       *self,
	LfOnlinePresenceKind  kind,
	Player               *player,
	gboolean              include_self
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->players);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Player *viewer;

		viewer = (Player *)value;
		if (viewer == player && !include_self)
			continue;
		lf_server_send_to(self->server, viewer->account, LF_ONLINE_OPCODE_PRESENCE,
		                  g_variant_new("(y@(ssstyy))", (guint8)kind,
		                                roster_entry(self, viewer, player,
		                                             kind == LF_ONLINE_PRESENCE_LEFT)));
	}
}

void
lf_server_social_refresh_player(
	LfServerSocial *self,
	const gchar    *account
){
	Player *player;

	g_return_if_fail(LF_IS_SERVER_SOCIAL(self));

	player = account != NULL ? (Player *)g_hash_table_lookup(self->players, account) : NULL;
	if (player != NULL)
		broadcast_presence(self, LF_ONLINE_PRESENCE_CHANGED, player, TRUE);
}

/* ------------------------------------------------------------------ */
/* Friends                                                            */

static void
send_friends(
	LfServerSocial *self,
	Player         *player
){
	GVariantBuilder builder;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(sysb)"));
	g_hash_table_iter_init(&iter, player->friends);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		Friend *friend;
		Player *other;
		const gchar *room;
		const gchar *display;

		friend = (Friend *)value;
		other = find_player(self, (const gchar *)key);
		display = other != NULL ? other->display : friend->display;
		if (!lf_online_display_name_is_valid(display))
			continue;
		/* where a friend is, only for friends (never for requests) */
		room = other != NULL && friend->state == LF_ONLINE_FRIEND_FRIEND ? room_of(self, other) : NULL;
		g_variant_builder_add(&builder, "(sysb)", display, (guint8)friend->state,
		                      room != NULL ? room : "",
		                      other != NULL && friend->state == LF_ONLINE_FRIEND_FRIEND);
	}
	g_hash_table_iter_init(&iter, player->ignored);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (lf_online_display_name_is_valid((const gchar *)value))
			g_variant_builder_add(&builder, "(sysb)", (const gchar *)value,
			                      (guint8)LF_ONLINE_FRIEND_IGNORED, "", FALSE);
	}
	lf_server_send_to(self->server, player->account, LF_ONLINE_OPCODE_FRIENDS,
	                  g_variant_new("(@a(sysb))", g_variant_builder_end(&builder)));
}

/*
 * set_side:
 * Sets @other's entry in @account's friend table to @state (-1 removes
 * it): in memory when @account plays, else in its stored record.
 */
static gboolean
set_side(
	LfServerSocial  *self,
	const gchar     *account,
	const gchar     *other,
	const gchar     *other_display,
	gint             state,
	GError         **error
){
	g_autoptr(GVariant) social = NULL;
	g_autoptr(GHashTable) friends = NULL;
	Player *player;

	player = find_player(self, account);
	if (player != NULL) {
		if (state < 0)
			g_hash_table_remove(player->friends, other);
		else
			g_hash_table_replace(player->friends, g_strdup(other),
			                     friend_new((LfOnlineFriendState)state, other_display));
		save_social(self, player);
		return TRUE;
	}

	/* offline: read, change and write the "social" section */
	social = lf_server_store_load_account_section(lf_server_get_store(self->server), account,
	                                              "social", error);
	if (social == NULL)
		return FALSE;
	friends = new_friends_table();
	read_friends(social, friends);
	if (state < 0)
		g_hash_table_remove(friends, other);
	else
		g_hash_table_replace(friends, g_strdup(other),
		                     friend_new((LfOnlineFriendState)state, other_display));
	{
		GVariantBuilder builder;
		GVariantDict dict;
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		g_variant_builder_init(&builder, G_VARIANT_TYPE("a{s(us)}"));
		g_hash_table_iter_init(&iter, friends);
		while (g_hash_table_iter_next(&iter, &key, &value))
			g_variant_builder_add(&builder, "{s(us)}", (const gchar *)key,
			                      (guint32)((Friend *)value)->state, ((Friend *)value)->display);
		g_variant_dict_init(&dict, social);
		g_variant_dict_insert_value(&dict, "friends", g_variant_builder_end(&builder));
		return lf_server_store_save_account_section(lf_server_get_store(self->server), account,
		                                            "social", g_variant_dict_end(&dict), error);
	}
}

/* ------------------------------------------------------------------ */
/* The gaps unit: players who are not online                         */

static void remember_line(Player *player, LfOnlineChatChannel channel, const gchar *text);

/*
 * resolve_offline:
 * A registered player who is not online, named by the account or by the
 * display name the asker's own friend list keeps for it (offline display
 * names are not indexed by the store).  Sets @account and @display
 * (owned); FALSE for nobody known, a guest or a player online.
 */
static gboolean
resolve_offline(
	LfServerSocial  *self,
	Player          *asker,
	const gchar     *name,
	gchar          **account,
	gchar          **display
){
	g_autoptr(GVariant) profile = NULL;
	g_autofree gchar *wanted = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	const gchar *found;
	const gchar *stored;

	if (name == NULL || name[0] == '\0')
		return FALSE;
	found = NULL;
	wanted = g_utf8_casefold(name, -1);
	g_hash_table_iter_init(&iter, asker->friends);
	while (found == NULL && g_hash_table_iter_next(&iter, &key, &value)) {
		g_autofree gchar *folded = NULL;

		folded = g_utf8_casefold(((Friend *)value)->display != NULL ? ((Friend *)value)->display : "", -1);
		if (g_strcmp0(folded, wanted) == 0)
			found = (const gchar *)key;
	}
	/* the realm's index of display names (unique since state format 10) */
	if (found == NULL)
		found = lf_server_get_name_owner(self->server, name);
	if (found == NULL && lf_online_account_is_valid(name))
		found = name;
	if (found == NULL || find_player(self, found) != NULL || lf_server_account_is_bot(found) ||
	    !lf_server_store_has_account(lf_server_get_store(self->server), found))
		return FALSE;
	profile = lf_server_store_load_account_section(lf_server_get_store(self->server), found, "profile", NULL);
	*account = g_strdup(found);
	*display = g_strdup(profile != NULL && g_variant_lookup(profile, "display-name", "&s", &stored) &&
	                    stored[0] != '\0' ? stored : found);
	return TRUE;
}

/* what an offline player's record keeps: its friends and whom it ignores */
static gboolean
offline_lists(
	LfServerSocial  *self,
	const gchar     *account,
	GHashTable      *friends,
	GHashTable      *ignored
){
	g_autoptr(GVariant) social = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GError) error = NULL;
	GVariantIter iter;
	const gchar *other;
	const gchar *display;

	social = lf_server_store_load_account_section(lf_server_get_store(self->server), account, "social", &error);
	if (social == NULL)
		return error == NULL || g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	read_friends(social, friends);
	list = g_variant_lookup_value(social, "ignored", G_VARIANT_TYPE("a{ss}"));
	if (list != NULL) {
		g_variant_iter_init(&iter, list);
		while (g_variant_iter_next(&iter, "{&s&s}", &other, &display))
			g_hash_table_replace(ignored, g_strdup(other), g_strdup(display));
	}
	return TRUE;
}

/*
 * offline_friend_request:
 * A request to a registered player who is not online: written into both
 * records at once (OUTGOING here, INCOMING there), as for a player
 * online; the asked sees it in the friend list at the next log-in.  An
 * ignoring or full receiver keeps nothing and the asker is not told.
 */
static void
offline_friend_request(
	LfServerSocial *self,
	Player         *player,
	const gchar    *account,
	const gchar    *display
){
	g_autoptr(GHashTable) friends = NULL;
	g_autoptr(GHashTable) ignored = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	Friend *mine;
	Friend *theirs;
	guint limit;

	friends = new_friends_table();
	ignored = new_string_table();
	if (!offline_lists(self, account, friends, ignored)) {
		refuse(self, player, LF_TR("The request could not be kept; try again later."));
		return;
	}
	if (g_hash_table_contains(player->ignored, account)) {
		text = g_strdup_printf(LF_TR("You ignore %s."), display);
		refuse(self, player, text);
		return;
	}
	mine = (Friend *)g_hash_table_lookup(player->friends, account);
	theirs = (Friend *)g_hash_table_lookup(friends, player->account);
	if (mine != NULL && mine->state == LF_ONLINE_FRIEND_FRIEND) {
		text = g_strdup_printf(LF_TR("%s is your friend already."), display);
		refuse(self, player, text);
		return;
	}
	limit = lf_server_config_get_max_friends(config_of(self));
	if (mine == NULL && g_hash_table_size(player->friends) >= limit) {
		refuse(self, player, LF_TR("Your friend list is full."));
		return;
	}
	/* they asked first: a friendship at once, they learn it next time */
	if (theirs != NULL && theirs->state == LF_ONLINE_FRIEND_OUTGOING) {
		if (!set_side(self, player->account, account, display, LF_ONLINE_FRIEND_FRIEND, &error) ||
		    !set_side(self, account, player->account, player->display, LF_ONLINE_FRIEND_FRIEND, &error)) {
			g_warning("online social: friend request: %s", error->message);
			refuse(self, player, LF_TR("The request could not be kept; try again later."));
			return;
		}
		send_event(self, player, LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED, display, NULL);
		send_friends(self, player);
		return;
	}
	text = g_strdup_printf(LF_TR("Friend request sent to %s (offline: it waits for them)."), display);
	if (g_hash_table_contains(ignored, player->account) ||
	    (theirs == NULL && g_hash_table_size(friends) >= limit)) {
		notice(self, player, LF_ONLINE_NOTICE_INFO, text);
		return;
	}
	if (!set_side(self, player->account, account, display, LF_ONLINE_FRIEND_OUTGOING, &error) ||
	    !set_side(self, account, player->account, player->display, LF_ONLINE_FRIEND_INCOMING, &error)) {
		g_warning("online social: friend request: %s", error->message);
		refuse(self, player, LF_TR("The request could not be kept; try again later."));
		return;
	}
	notice(self, player, LF_ONLINE_NOTICE_INFO, text);
	send_friends(self, player);
}

/*
 * offline_whisper:
 * A whisper to a registered player who is not online becomes a letter in
 * its realm mailbox (M17's mail, read with /mail): from the whisperer,
 * the line as its text.  An ignoring receiver keeps nothing, and the
 * whisperer is told the same as when it is kept.
 */
static void
offline_whisper(
	LfServerSocial *self,
	Player         *sender,
	const gchar    *account,
	const gchar    *display,
	const gchar    *text
){
	g_autoptr(GHashTable) friends = NULL;
	g_autoptr(GHashTable) ignored = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *subject = NULL;
	g_autofree gchar *told = NULL;

	friends = new_friends_table();
	ignored = new_string_table();
	told = g_strdup_printf(LF_TR("%s is offline: your whisper waits in their mailbox."), display);
	if (!offline_lists(self, account, friends, ignored)) {
		refuse(self, sender, LF_TR("The whisper could not be kept; try again later."));
		return;
	}
	if (g_hash_table_contains(ignored, sender->account)) {
		notice(self, sender, LF_ONLINE_NOTICE_INFO, told);
		return;
	}
	subject = g_strdup_printf(LF_TR("A whisper from %s"), sender->display);
	if (!lf_server_world_send_letter(lf_server_get_world(self->server), account, sender->account,
	                                 sender->display, subject, text, 0, &error)) {
		g_autofree gchar *why = NULL;

		g_debug("online social: offline whisper to %s: %s", account, error->message);
		why = g_strdup_printf(LF_TR("%s is offline and cannot take letters."), display);
		refuse(self, sender, why);
		return;
	}
	remember_line(sender, LF_ONLINE_CHAT_WHISPER, text);
	notice(self, sender, LF_ONLINE_NOTICE_INFO, told);
}

static void
friend_request(
	LfServerSocial *self,
	Player         *player,
	const gchar    *target
){
	g_autofree gchar *why = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;
	Player *other;
	Friend *mine;
	Friend *theirs;
	guint limit;

	if (player->guest) {
		refuse(self, player, LF_TR("Guests cannot keep a friend list."));
		return;
	}
	other = resolve_online(self, target, &why);
	if (other == NULL) {
		g_autofree gchar *account = NULL;
		g_autofree gchar *display = NULL;

		/* the gaps unit: a registered player who is away gets it next time */
		if (resolve_offline(self, player, target, &account, &display)) {
			offline_friend_request(self, player, account, display);
			return;
		}
		refuse(self, player, why);
		return;
	}
	if (other == player) {
		refuse(self, player, LF_TR("You are your own friend already."));
		return;
	}
	if (other->guest) {
		refuse(self, player, LF_TR("Guests cannot keep a friend list."));
		return;
	}
	if (ignores(player, other)) {
		text = g_strdup_printf(LF_TR("You ignore %s."), other->display);
		refuse(self, player, text);
		return;
	}
	mine = (Friend *)g_hash_table_lookup(player->friends, other->account);
	theirs = (Friend *)g_hash_table_lookup(other->friends, player->account);
	if (mine != NULL && mine->state == LF_ONLINE_FRIEND_FRIEND) {
		text = g_strdup_printf(LF_TR("%s is your friend already."), other->display);
		refuse(self, player, text);
		return;
	}
	limit = lf_server_config_get_max_friends(config_of(self));
	if (mine == NULL && g_hash_table_size(player->friends) >= limit) {
		refuse(self, player, LF_TR("Your friend list is full."));
		return;
	}

	/* they asked first: a friendship at once */
	if (theirs != NULL && theirs->state == LF_ONLINE_FRIEND_OUTGOING) {
		set_side(self, player->account, other->account, other->display, LF_ONLINE_FRIEND_FRIEND,
		         NULL);
		set_side(self, other->account, player->account, player->display, LF_ONLINE_FRIEND_FRIEND,
		         NULL);
		send_event(self, player, LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED, other->display, NULL);
		send_event(self, other, LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED, player->display, NULL);
		send_friends(self, player);
		send_friends(self, other);
		return;
	}

	/* an ignored or full receiver: the asker learns nothing of it */
	text = g_strdup_printf(LF_TR("Friend request sent to %s."), other->display);
	if (ignores(other, player) ||
	    (theirs == NULL && g_hash_table_size(other->friends) >= limit)) {
		notice(self, player, LF_ONLINE_NOTICE_INFO, text);
		return;
	}
	if (!set_side(self, player->account, other->account, other->display,
	              LF_ONLINE_FRIEND_OUTGOING, &error) ||
	    !set_side(self, other->account, player->account, player->display,
	              LF_ONLINE_FRIEND_INCOMING, &error)) {
		g_warning("online social: friend request: %s", error->message);
		refuse(self, player, LF_TR("The request could not be kept; try again later."));
		return;
	}
	notice(self, player, LF_ONLINE_NOTICE_INFO, text);
	send_event(self, other, LF_ONLINE_SOCIAL_EVENT_FRIEND_REQUEST, player->display, NULL);
	send_friends(self, player);
	send_friends(self, other);
}

static void
friend_accept(
	LfServerSocial *self,
	Player         *player,
	const gchar    *target
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *other_account = NULL;
	g_autofree gchar *other_display = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *account;
	Friend *mine;
	Player *other;

	account = friend_by_name(player->friends, TRUE, target);
	mine = account != NULL ? (Friend *)g_hash_table_lookup(player->friends, account) : NULL;
	if (mine == NULL || mine->state != LF_ONLINE_FRIEND_INCOMING) {
		text = g_strdup_printf(LF_TR("%s did not ask to be your friend."), target);
		refuse(self, player, text);
		return;
	}
	other_account = g_strdup(account);
	other = find_player(self, other_account);
	other_display = g_strdup(other != NULL ? other->display : mine->display);
	if (!set_side(self, other_account, player->account, player->display, LF_ONLINE_FRIEND_FRIEND,
	              &error)) {
		g_warning("online social: friend accept: %s", error->message);
		refuse(self, player, LF_TR("The friendship could not be kept; try again later."));
		return;
	}
	set_side(self, player->account, other_account, other_display, LF_ONLINE_FRIEND_FRIEND, NULL);
	send_event(self, player, LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED, other_display, NULL);
	send_friends(self, player);
	if (other != NULL) {
		send_event(self, other, LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED, player->display, NULL);
		send_friends(self, other);
	}
}

static void
friend_remove(
	LfServerSocial *self,
	Player         *player,
	const gchar    *target
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *other_account = NULL;
	g_autofree gchar *other_display = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *account;
	Friend *mine;
	Player *other;
	gboolean tell;

	account = friend_by_name(player->friends, TRUE, target);
	mine = account != NULL ? (Friend *)g_hash_table_lookup(player->friends, account) : NULL;
	if (mine == NULL) {
		text = g_strdup_printf(LF_TR("%s is not on your friend list."), target);
		refuse(self, player, text);
		return;
	}
	other_account = g_strdup(account);
	other_display = g_strdup(mine->display);
	/* the other side hears of an ended friendship or a withdrawn request */
	tell = mine->state != LF_ONLINE_FRIEND_INCOMING;
	if (!set_side(self, other_account, player->account, NULL, -1, &error) &&
	    !g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
		g_warning("online social: friend remove: %s", error->message);
	set_side(self, player->account, other_account, NULL, -1, NULL);
	send_event(self, player, LF_ONLINE_SOCIAL_EVENT_FRIEND_REMOVED, other_display, NULL);
	send_friends(self, player);
	other = find_player(self, other_account);
	if (other != NULL) {
		if (tell)
			send_event(self, other, LF_ONLINE_SOCIAL_EVENT_FRIEND_REMOVED, player->display, NULL);
		send_friends(self, other);
	}
}

static void
ignore(
	LfServerSocial *self,
	Player         *player,
	const gchar    *target,
	gboolean        on
){
	g_autofree gchar *why = NULL;
	g_autofree gchar *text = NULL;
	const gchar *account;
	Player *other;

	if (!on) {
		account = friend_by_name(player->ignored, FALSE, target);
		if (account == NULL) {
			text = g_strdup_printf(LF_TR("You do not ignore %s."), target);
			refuse(self, player, text);
			return;
		}
		text = g_strdup_printf(LF_TR("You no longer ignore %s."),
		                       (const gchar *)g_hash_table_lookup(player->ignored, account));
		g_hash_table_remove(player->ignored, account);
		save_social(self, player);
		notice(self, player, LF_ONLINE_NOTICE_INFO, text);
		send_friends(self, player);
		return;
	}

	other = resolve_online(self, target, &why);
	if (other == NULL) {
		/* a friend or a request may be ignored while away */
		account = friend_by_name(player->friends, TRUE, target);
		if (account == NULL) {
			refuse(self, player, why);
			return;
		}
		if (g_hash_table_size(player->ignored) >= lf_server_config_get_max_ignores(config_of(self))) {
			refuse(self, player, LF_TR("Your ignore list is full."));
			return;
		}
		g_hash_table_replace(player->ignored, g_strdup(account),
		                     g_strdup(((Friend *)g_hash_table_lookup(player->friends, account))->display));
	} else {
		if (other == player) {
			refuse(self, player, LF_TR("You cannot ignore yourself."));
			return;
		}
		if (!g_hash_table_contains(player->ignored, other->account) &&
		    g_hash_table_size(player->ignored) >= lf_server_config_get_max_ignores(config_of(self))) {
			refuse(self, player, LF_TR("Your ignore list is full."));
			return;
		}
		g_hash_table_replace(player->ignored, g_strdup(other->account), g_strdup(other->display));
	}
	save_social(self, player);
	text = g_strdup_printf(LF_TR("You ignore %s."), target);
	notice(self, player, LF_ONLINE_NOTICE_INFO, text);
	send_friends(self, player);
}

/* ------------------------------------------------------------------ */
/* Channels                                                           */

static void
channel_join(
	LfServerSocial *self,
	Player         *player,
	const gchar    *target,
	gboolean        join
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *text = NULL;

	name = lf_online_channel_name_normalize(target);
	if (name == NULL) {
		refuse(self, player, LF_TR("Channel names are 1 to 24 letters, digits, - or _."));
		return;
	}
	if (join) {
		if (g_hash_table_contains(player->channels, name)) {
			text = g_strdup_printf(LF_TR("You are in %s already."), name);
			refuse(self, player, text);
			return;
		}
		if (g_hash_table_size(player->channels) >= lf_server_config_get_max_channels(config_of(self))) {
			refuse(self, player, LF_TR("You are in too many channels; leave one first."));
			return;
		}
		g_hash_table_add(player->channels, g_strdup(name));
		send_event(self, player, LF_ONLINE_SOCIAL_EVENT_CHANNEL_JOINED, NULL, name);
	} else {
		if (!g_hash_table_remove(player->channels, name)) {
			text = g_strdup_printf(LF_TR("You are not in %s."), name);
			refuse(self, player, text);
			return;
		}
		send_event(self, player, LF_ONLINE_SOCIAL_EVENT_CHANNEL_LEFT, NULL, name);
	}
	save_social(self, player);
}

/* ------------------------------------------------------------------ */
/* Limits                                                             */

static gboolean
is_muted(
	Player *player,
	gint64  now
){
	return player->muted_until != 0 && now < player->muted_until;
}

static void
mute_player(
	LfServerSocial *self,
	Player         *player,
	gint64          until,
	const gchar    *reason,
	const gchar    *by
){
	g_autoptr(GDateTime) when = NULL;
	g_autofree gchar *stamp = NULL;
	g_autofree gchar *text = NULL;
	gchar *new_reason;
	gchar *new_by;

	/* copies first: @reason and @by may be the player's own strings */
	new_reason = g_strdup(reason != NULL ? reason : "");
	new_by = g_strdup(by != NULL ? by : "");
	player->muted_until = until;
	g_free(player->mute_reason);
	player->mute_reason = new_reason;
	g_free(player->muted_by);
	player->muted_by = new_by;
	reason = new_reason;
	save_moderation(self, player);
	when = g_date_time_new_from_unix_utc(until);
	stamp = when != NULL ? g_date_time_format(when, "%H:%M UTC") : g_strdup("?");
	text = reason != NULL && reason[0] != '\0'
	       ? g_strdup_printf(LF_TR("You are muted until %s: %s"), stamp, reason)
	       : g_strdup_printf(LF_TR("You are muted until %s."), stamp);
	send_event(self, player, LF_ONLINE_SOCIAL_EVENT_MUTED, NULL, text);
}

static void
unmute_player(
	LfServerSocial *self,
	Player         *player
){
	player->muted_until = 0;
	g_clear_pointer(&player->mute_reason, g_free);
	g_clear_pointer(&player->muted_by, g_free);
	save_moderation(self, player);
	send_event(self, player, LF_ONLINE_SOCIAL_EVENT_UNMUTED, NULL, LF_TR("You may speak again."));
}

/* one token of the chat bucket; a flood mutes for a while */
static gboolean
admit_chat(
	LfServerSocial *self,
	Player         *player,
	gint64          now_us
){
	guint flood;

	if (lrg_mmo_gate_admit(self->chat_gate, player->account, now_us, NULL))
		return TRUE;
	self->dropped++;
	if (now_us - player->drops_since_us > FLOOD_WINDOW_US) {
		player->drops = 0;
		player->drops_since_us = now_us;
	}
	player->drops++;
	flood = lf_server_config_get_flood_mute(config_of(self));
	if (flood > 0 && player->drops >= FLOOD_DROPS && !is_muted(player, now_seconds())) {
		player->drops = 0;
		mute_player(self, player, now_seconds() + (gint64)flood, LF_TR("flooding the chat"),
		            "flood");
	} else if (player->drops == 1) {
		/* said once per burst, not once per dropped line */
		notice(self, player, LF_ONLINE_NOTICE_WARNING, LF_TR("You are speaking too fast."));
	}
	return FALSE;
}

static gboolean
admit_social(
	LfServerSocial *self,
	Player         *player,
	gint64          now_us
){
	if (lrg_mmo_gate_admit(self->social_gate, player->account, now_us, NULL))
		return TRUE;
	self->dropped++;
	refuse(self, player, LF_TR("Too many requests: wait a moment."));
	return FALSE;
}

static gboolean
refuse_muted(
	LfServerSocial *self,
	Player         *player
){
	g_autofree gchar *text = NULL;
	gint64 left;

	left = player->muted_until - now_seconds();
	text = g_strdup_printf(LF_TR("You are muted for %d more minutes."),
	                       (gint)MAX(1, (left + 59) / 60));
	refuse(self, player, text);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Chat                                                               */

static void
remember_line(
	Player              *player,
	LfOnlineChatChannel  channel,
	const gchar         *text
){
	g_queue_push_tail(player->recent,
	                  g_strdup_printf("%s: %s",
	                                  lf_enum_to_nick(LF_TYPE_ONLINE_CHAT_CHANNEL, (gint)channel),
	                                  text));
	while (g_queue_get_length(player->recent) > RECENT_LINES)
		g_free(g_queue_pop_head(player->recent));
}

/* @list of Player*: who hears @sender in @channel; NULL with a refusal */
static GPtrArray *
recipients(
	LfServerSocial       *self,
	Player               *sender,
	LfOnlineChatChannel   channel,
	const gchar          *channel_name,
	gchar               **why
){
	GPtrArray *list;
	GHashTableIter iter;
	gpointer value;
	const gchar *room;
	gdouble distance;

	list = g_ptr_array_new();
	distance = lf_server_config_get_say_distance(config_of(self));
	switch (channel) {
	case LF_ONLINE_CHAT_SAY:
	case LF_ONLINE_CHAT_YELL:
		room = room_of(self, sender);
		if (room == NULL) {
			*why = g_strdup(LF_TR("You are not anywhere yet."));
			g_ptr_array_unref(list);
			return NULL;
		}
		g_hash_table_iter_init(&iter, self->players);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			Player *other;

			other = (Player *)value;
			if (g_strcmp0(room_of(self, other), room) != 0)
				continue;
			if (channel == LF_ONLINE_CHAT_SAY && other != sender &&
			    !distance_ok(self, sender, other, distance))
				continue;
			g_ptr_array_add(list, other);
		}
		return list;
	case LF_ONLINE_CHAT_PARTY: {
		g_auto(GStrv) party = NULL;
		guint slot;
		guint i;

		party = self->party_func != NULL ? self->party_func(self, sender->account, &slot,
		                                                    self->party_data) : NULL;
		if (party == NULL) {
			*why = g_strdup(LF_TR("You are not in a party."));
			g_ptr_array_unref(list);
			return NULL;
		}
		for (i = 0; party[i] != NULL; i++) {
			Player *member;

			member = find_player(self, party[i]);
			if (member != NULL && member != sender)
				g_ptr_array_add(list, member);
		}
		g_ptr_array_add(list, sender);
		return list;
	}
	case LF_ONLINE_CHAT_REALM:
	case LF_ONLINE_CHAT_TRADE:
	case LF_ONLINE_CHAT_CUSTOM:
		if (!g_hash_table_contains(sender->channels, channel_name)) {
			*why = g_strdup_printf(LF_TR("Join the %s channel first (/join %s)."), channel_name,
			                       channel_name);
			g_ptr_array_unref(list);
			return NULL;
		}
		g_hash_table_iter_init(&iter, self->players);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			Player *other;

			other = (Player *)value;
			if (g_hash_table_contains(other->channels, channel_name))
				g_ptr_array_add(list, other);
		}
		return list;
	case LF_ONLINE_CHAT_REGION: {
		LfServerWorld *world;
		gint region;

		/* the gaps unit: everyone whose room lies in the sender's region */
		world = lf_server_get_world(self->server);
		region = world != NULL ? lf_server_world_get_room_region(world, room_of(self, sender)) : -1;
		if (region < 0) {
			*why = g_strdup(LF_TR("The realm does not know which region you are in."));
			g_ptr_array_unref(list);
			return NULL;
		}
		g_hash_table_iter_init(&iter, self->players);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			Player *other;

			other = (Player *)value;
			if (other == sender ||
			    lf_server_world_get_room_region(world, room_of(self, other)) == region)
				g_ptr_array_add(list, other);
		}
		return list;
	}
	case LF_ONLINE_CHAT_WHISPER:
	case LF_ONLINE_CHAT_SYSTEM:
	default:
		*why = g_strdup(LF_TR("You cannot speak there."));
		g_ptr_array_unref(list);
		return NULL;
	}
}

/*
 * links_match:
 * The gaps unit (G4): every "[item:N]" of @text names one of @count
 * links (N from 1), and every link is named.  A line whose text a mod
 * rewrote is checked again, so a link never points past the list.
 */
static gboolean
links_match(
	const gchar *text,
	guint        count
){
	gboolean named[LF_ONLINE_CHAT_MAX_LINKS];
	const gchar *at;
	guint i;

	memset(named, 0, sizeof(named));
	for (at = strstr(text, "[item:"); at != NULL; at = strstr(at + 1, "[item:")) {
		gchar *end;
		guint64 n;

		n = g_ascii_strtoull(at + 6, &end, 10);
		if (end == at + 6 || *end != ']' || n == 0 || n > count)
			return FALSE;
		named[n - 1] = TRUE;
	}
	for (i = 0; i < count; i++)
		if (!named[i])
			return FALSE;
	return TRUE;
}

/*
 * links_check:
 * The gaps unit (G4): the links a client sent, checked as items: every
 * state passes the market's item rules (bounded fields, no gold stacks,
 * no quest items), so a link shows an item the game can make.  Returns
 * the links to deliver (a full reference), NULL with @why when one is
 * refused.
 */
static GVariant *
links_check(
	GVariant  *links,
	gchar    **why
){
	GVariantBuilder checked;
	GVariantIter iter;
	GVariant *link;

	g_variant_builder_init(&checked, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, links);
	while ((link = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GError) error = NULL;
		GVariantDict dict;
		const gchar *name;

		state = g_variant_lookup_value(link, "state", G_VARIANT_TYPE_VARDICT);
		if (state == NULL || !g_variant_lookup(link, "name", "&s", &name) ||
		    !lf_online_text_is_clean(name, 128) || !lf_server_item_rules_check_state(state, &error)) {
			*why = g_strdup_printf(LF_TR("That item cannot be linked (%s)."),
			                       error != NULL ? error->message : LF_TR("malformed"));
			g_variant_unref(link);
			g_variant_builder_clear(&checked);
			return NULL;
		}
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert_value(&dict, "state", state);
		g_variant_dict_insert(&dict, "name", "s", name);
		g_variant_builder_add_value(&checked, g_variant_dict_end(&dict));
		g_variant_unref(link);
	}
	return g_variant_ref_sink(g_variant_builder_end(&checked));
}

static void
handle_chat(
	LfServerSocial      *self,
	Player              *sender,
	LfOnlineChatChannel  channel,
	const gchar         *target,
	const gchar         *text,
	GVariant            *links,
	gint64               now_us
){
	g_autoptr(GPtrArray) list = NULL;
	g_autofree gchar *why = NULL;
	g_autofree gchar *channel_name = NULL;
	g_autofree gchar *filtered = NULL;
	g_autofree gchar *offline_account = NULL;
	g_autofree gchar *offline_display = NULL;
	const gchar *target_field;
	LfServerMods *mods;
	Player *recipient;
	guint64 entity;
	gint64 now;
	guint sent;
	guint i;

	now = now_seconds();
	recipient = NULL;
	if (channel == LF_ONLINE_CHAT_WHISPER) {
		recipient = resolve_online(self, target, &why);
		/* the gaps unit: a registered player who is away gets a letter */
		if (recipient == NULL && !resolve_offline(self, sender, target, &offline_account, &offline_display)) {
			refuse(self, sender, why);
			return;
		}
		if (recipient == sender) {
			refuse(self, sender, LF_TR("You whisper to yourself."));
			return;
		}
	}
	/* a muted player may still whisper to the staff */
	if (is_muted(sender, now) &&
	    (recipient == NULL ||
	     lf_server_get_player_role(self->server, recipient->account) == LF_ONLINE_ROLE_PLAYER)) {
		refuse_muted(self, sender);
		return;
	}
	if (!admit_chat(self, sender, now_us))
		return;
	if ((guint)g_utf8_strlen(text, -1) > lf_server_config_get_chat_max_length(config_of(self))) {
		self->dropped++;
		refuse(self, sender, LF_TR("That line is too long."));
		return;
	}

	/* the realm's mods see every line first (server-chat, U16.5): they
	 * may rewrite it or block it (the M16 integration) */
	mods = lf_server_get_mods(self->server);
	if (mods != NULL) {
		g_autofree gchar *reason = NULL;

		filtered = lf_server_mods_filter_chat(mods, sender->account,
		                                      lf_enum_to_nick(LF_TYPE_ONLINE_CHAT_CHANNEL,
		                                                      (gint)channel),
		                                      text, &reason);
		if (filtered == NULL) {
			refuse(self, sender, reason != NULL && reason[0] != '\0'
			                     ? reason : LF_TR("The realm did not take that line."));
			return;
		}
		/* a rewritten line still has to be one the wire carries */
		if (!lf_online_text_is_clean(filtered, LF_ONLINE_MAX_TEXT) || filtered[0] == '\0') {
			refuse(self, sender, LF_TR("The realm did not take that line."));
			return;
		}
		text = filtered;
	}
	/* the gaps unit (G4): the links still match the (maybe rewritten) text */
	if (links != NULL && !links_match(text, (guint)g_variant_n_children(links))) {
		refuse(self, sender, LF_TR("Those item links do not match the line."));
		return;
	}

	target_field = "";
	if (offline_account != NULL) {
		offline_whisper(self, sender, offline_account, offline_display, text);
		return;
	}
	if (channel == LF_ONLINE_CHAT_WHISPER) {
		list = g_ptr_array_new();
		g_ptr_array_add(list, sender);
		/* an ignoring receiver gets nothing; the sender is not told */
		if (!ignores(recipient, sender))
			g_ptr_array_add(list, recipient);
		target_field = recipient->display;
	} else {
		if (channel == LF_ONLINE_CHAT_REALM)
			channel_name = g_strdup("realm");
		else if (channel == LF_ONLINE_CHAT_TRADE)
			channel_name = g_strdup("trade");
		else if (channel == LF_ONLINE_CHAT_CUSTOM) {
			channel_name = lf_online_channel_name_normalize(target);
			if (channel_name == NULL) {
				refuse(self, sender, LF_TR("Name a channel."));
				return;
			}
			target_field = channel_name;
		}
		list = recipients(self, sender, channel, channel_name, &why);
		if (list == NULL) {
			refuse(self, sender, why);
			return;
		}
	}

	remember_line(sender, channel, text);
	entity = lf_server_get_player_entity(self->server, sender->account);
	sent = 0;
	for (i = 0; i < list->len; i++) {
		Player *other;

		other = (Player *)g_ptr_array_index(list, i);
		if (other != sender && ignores(other, sender))
			continue;
		if (links != NULL && g_variant_n_children(links) > 0
		    ? lf_server_send_to(self->server, other->account, LF_ONLINE_OPCODE_CHAT_LINKED_LINE,
		                        g_variant_new("(ysssxt@aa{sv})", (guint8)channel, sender->display,
		                                      target_field, text, now, entity, links))
		    : lf_server_send_to(self->server, other->account, LF_ONLINE_OPCODE_CHAT_LINE,
		                        g_variant_new("(ysssxt)", (guint8)channel, sender->display,
		                                      target_field, text, now, entity)))
			sent++;
	}
	g_signal_emit(self, signals[SIGNAL_CHAT_ROUTED], 0, (gint)channel, sender->account, text, sent);
}

guint
lf_server_social_speak(
	LfServerSocial      *self,
	const gchar         *account,
	const gchar         *display,
	LfOnlineChatChannel  channel,
	const gchar         *text
){
	g_autofree gchar *filtered = NULL;
	g_auto(GStrv) party = NULL;
	GHashTableIter iter;
	gpointer value;
	const gchar *room;
	LfServerMods *mods;
	gdouble limit;
	gdouble at[3];
	guint64 entity;
	gint64 now;
	guint slot;
	guint sent;

	g_return_val_if_fail(LF_IS_SERVER_SOCIAL(self), 0);
	g_return_val_if_fail(account != NULL && display != NULL && text != NULL, 0);
	g_return_val_if_fail(channel == LF_ONLINE_CHAT_SAY || channel == LF_ONLINE_CHAT_PARTY, 0);

	if (!lf_online_text_is_clean(text, LF_ONLINE_MAX_CHAT) || text[0] == '\0')
		return 0;
	mods = lf_server_get_mods(self->server);
	if (mods != NULL) {
		filtered = lf_server_mods_filter_chat(mods, account,
		                                      lf_enum_to_nick(LF_TYPE_ONLINE_CHAT_CHANNEL,
		                                                      (gint)channel), text, NULL);
		if (filtered == NULL || filtered[0] == '\0' ||
		    !lf_online_text_is_clean(filtered, LF_ONLINE_MAX_TEXT))
			return 0;
		text = filtered;
	}
	if (channel == LF_ONLINE_CHAT_PARTY) {
		party = self->party_func != NULL ? self->party_func(self, account, &slot, self->party_data)
		                                 : NULL;
		if (party == NULL)
			return 0;
	}
	room = lf_server_get_player_room(self->server, account);
	if (channel == LF_ONLINE_CHAT_SAY &&
	    (room == NULL || !lf_server_get_player_position(self->server, account, at)))
		return 0;
	limit = lf_server_config_get_say_distance(config_of(self));
	entity = lf_server_get_player_entity(self->server, account);
	now = now_seconds();
	sent = 0;
	g_hash_table_iter_init(&iter, self->players);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Player *other;
		gboolean hears;

		other = (Player *)value;
		if (g_hash_table_contains(other->ignored, account))
			continue;
		if (channel == LF_ONLINE_CHAT_PARTY) {
			hears = g_strv_contains((const gchar * const *)party, other->account);
		} else {
			gdouble there[3];
			gdouble dx;
			gdouble dy;
			gdouble dz;

			hears = g_strcmp0(room_of(self, other), room) == 0 &&
			        lf_server_get_player_position(self->server, other->account, there);
			if (hears) {
				dx = there[0] - at[0];
				dy = there[1] - at[1];
				dz = there[2] - at[2];
				hears = sqrt(dx * dx + dy * dy + dz * dz) <= limit;
			}
		}
		if (hears && lf_server_send_to(self->server, other->account, LF_ONLINE_OPCODE_CHAT_LINE,
		                               g_variant_new("(ysssxt)", (guint8)channel, display, "", text,
		                                             now, entity)))
			sent++;
	}
	g_signal_emit(self, signals[SIGNAL_CHAT_ROUTED], 0, (gint)channel, account, text, sent);
	return sent;
}

/* who sees @sender's emote or roll: the room within say-distance */
static GPtrArray *
audience(
	LfServerSocial *self,
	Player         *sender
){
	g_autofree gchar *why = NULL;
	GPtrArray *list;

	list = recipients(self, sender, LF_ONLINE_CHAT_SAY, NULL, &why);
	return list;
}

static void
handle_emote(
	LfServerSocial *self,
	Player         *sender,
	LfOnlineEmote   emote,
	const gchar    *target,
	gint64          now_us
){
	g_autoptr(GPtrArray) list = NULL;
	g_autofree gchar *why = NULL;
	const gchar *target_name;
	guint64 entity;
	guint i;

	if (is_muted(sender, now_seconds())) {
		refuse_muted(self, sender);
		return;
	}
	if (!admit_chat(self, sender, now_us))
		return;
	list = audience(self, sender);
	if (list == NULL) {
		refuse(self, sender, LF_TR("You are not anywhere yet."));
		return;
	}
	target_name = "";
	if (target[0] != '\0') {
		Player *other;

		/* the target must be there to be waved at */
		other = resolve_online(self, target, &why);
		if (other == NULL || g_strcmp0(room_of(self, other), room_of(self, sender)) != 0) {
			g_autofree gchar *text = g_strdup_printf(LF_TR("%s is not here."), target);

			refuse(self, sender, text);
			return;
		}
		target_name = other->display;
	}

	/* the pose shows in the body's flags for a few seconds */
	sender->emote = emote;
	sender->emote_until_us = now_us + LF_SERVER_SOCIAL_EMOTE_SECONDS * G_USEC_PER_SEC;
	update_flags(self, sender, now_us);

	entity = lf_server_get_player_entity(self->server, sender->account);
	for (i = 0; i < list->len; i++) {
		Player *other;

		other = (Player *)g_ptr_array_index(list, i);
		if (other != sender && ignores(other, sender))
			continue;
		lf_server_send_to(self->server, other->account, LF_ONLINE_OPCODE_EMOTE_SHOWN,
		                  g_variant_new("(tsys)", entity, sender->display, (guint8)emote,
		                                target_name));
	}
}

static void
handle_roll(
	LfServerSocial *self,
	Player         *sender,
	guint           low,
	guint           high,
	gint64          now_us
){
	g_autoptr(GPtrArray) list = NULL;
	guint64 entity;
	guint result;
	guint i;

	if (is_muted(sender, now_seconds())) {
		refuse_muted(self, sender);
		return;
	}
	if (!admit_chat(self, sender, now_us))
		return;
	list = audience(self, sender);
	if (list == NULL) {
		refuse(self, sender, LF_TR("You are not anywhere yet."));
		return;
	}
	/* the server's dice: the client only names the range */
	result = (guint)g_rand_int_range(self->rand, (gint32)low, (gint32)high + 1);
	entity = lf_server_get_player_entity(self->server, sender->account);
	for (i = 0; i < list->len; i++) {
		Player *other;

		other = (Player *)g_ptr_array_index(list, i);
		if (other != sender && ignores(other, sender))
			continue;
		lf_server_send_to(self->server, other->account, LF_ONLINE_OPCODE_ROLL_RESULT,
		                  g_variant_new("(tsuuu)", entity, sender->display, (guint32)low,
		                                (guint32)high, (guint32)result));
	}
}

/* ------------------------------------------------------------------ */
/* Reports                                                            */

static void
handle_report(
	LfServerSocial *self,
	Player         *reporter,
	const gchar    *target,
	const gchar    *reason
){
	g_autofree gchar *why = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *staff_text = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) context = NULL;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer value;
	GList *link;
	Player *other;
	const gchar *room;
	guint64 number;

	other = resolve_online(self, target, &why);
	if (other == NULL) {
		refuse(self, reporter, why);
		return;
	}
	if (other == reporter) {
		refuse(self, reporter, LF_TR("You cannot report yourself."));
		return;
	}
	if (reason == NULL || reason[0] == '\0') {
		refuse(self, reporter, LF_TR("Say why you report the player."));
		return;
	}
	/* the context: the reported player's last lines, as the server saw them */
	context = g_ptr_array_new();
	for (link = other->recent->head; link != NULL; link = link->next)
		g_ptr_array_add(context, link->data);
	room = room_of(self, other);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "reporter", "s", reporter->account);
	g_variant_dict_insert(&dict, "reporter-display", "s", reporter->display);
	g_variant_dict_insert(&dict, "target", "s", other->account);
	g_variant_dict_insert(&dict, "target-display", "s", other->display);
	g_variant_dict_insert(&dict, "reason", "s", reason);
	g_variant_dict_insert(&dict, "room", "s", room != NULL ? room : "");
	g_variant_dict_insert_value(&dict, "context",
	                            g_variant_new_strv((const gchar * const *)context->pdata,
	                                               (gssize)context->len));
	number = lf_server_store_add_report(lf_server_get_store(self->server), g_variant_dict_end(&dict),
	                                    &error);
	if (number == 0) {
		g_warning("online social: report: %s", error->message);
		refuse(self, reporter, LF_TR("The report could not be kept; try again later."));
		return;
	}
	g_message("online server: report #%" G_GUINT64_FORMAT " by %s about %s", number,
	          reporter->account, other->account);
	text = g_strdup_printf(LF_TR("Report #%u about %s filed. Thank you."), (guint)number,
	                       other->display);
	notice(self, reporter, LF_ONLINE_NOTICE_INFO, text);

	/* the staff online hear of it at once */
	staff_text = g_strdup_printf(LF_TR("Report #%u: %s about %s: %s"), (guint)number,
	                             reporter->display, other->display, reason);
	g_hash_table_iter_init(&iter, self->players);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Player *staff;

		staff = (Player *)value;
		if (lf_server_get_player_role(self->server, staff->account) >= LF_ONLINE_ROLE_MODERATOR)
			notice(self, staff, LF_ONLINE_NOTICE_WARNING, staff_text);
	}
	g_signal_emit(self, signals[SIGNAL_REPORT_FILED], 0, number);
}

/* ------------------------------------------------------------------ */
/* Moderation                                                         */

static LfOnlineRole
actor_role(
	LfServerSocial *self,
	const gchar    *actor
){
	if (g_strcmp0(actor, LF_SERVER_SOCIAL_CONSOLE) == 0)
		return LF_ONLINE_ROLE_ADMIN;
	return find_player(self, actor) != NULL ? lf_server_get_player_role(self->server, actor)
	                                        : LF_ONLINE_ROLE_PLAYER;
}

/* the stored role of an account that is not online */
static LfOnlineRole
stored_role(
	LfServerSocial *self,
	const gchar    *account
){
	g_autoptr(GVariant) profile = NULL;
	const gchar *nick;
	gint value;

	profile = lf_server_store_load_account_section(lf_server_get_store(self->server), account,
	                                               "profile", NULL);
	if (profile == NULL || !g_variant_lookup(profile, "role", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_ONLINE_ROLE, nick, &value))
		return LF_ONLINE_ROLE_PLAYER;
	return (LfOnlineRole)value;
}

/*
 * resolve_target:
 * A staff command's target: a display name online, an account online,
 * or (when @offline) an account with a record.  Sets @account (owned)
 * and @player (NULL when offline).
 */
static gboolean
resolve_target(
	LfServerSocial  *self,
	const gchar     *target,
	gboolean         offline,
	gchar          **account,
	Player         **player,
	GError         **error
){
	g_autofree gchar *why = NULL;
	Player *found;

	found = resolve_online(self, target, &why);
	if (found == NULL)
		found = find_player(self, target);
	if (found != NULL) {
		*account = g_strdup(found->account);
		*player = found;
		return TRUE;
	}
	if (offline && lf_online_account_is_valid(target) &&
	    lf_server_store_has_account(lf_server_get_store(self->server), target)) {
		*account = g_strdup(target);
		*player = NULL;
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s",
	            why != NULL ? why : LF_TR("No such player."));
	return FALSE;
}

static gboolean
moderate_reports(
	LfServerSocial  *self,
	gchar          **reply
){
	g_autoptr(GArray) open = NULL;
	GString *text;
	guint i;

	open = lf_server_store_list_open_reports(lf_server_get_store(self->server));
	text = g_string_new(NULL);
	if (open->len == 0)
		g_string_append(text, LF_TR("No open reports."));
	for (i = 0; i < open->len; i++) {
		g_autoptr(GVariant) report = NULL;
		const gchar *by;
		const gchar *about;
		const gchar *reason;
		const gchar *room;
		guint64 number;

		number = g_array_index(open, guint64, i);
		report = lf_server_store_load_report(lf_server_get_store(self->server), number, NULL);
		if (report == NULL)
			continue;
		if (!g_variant_lookup(report, "reporter-display", "&s", &by))
			by = "?";
		if (!g_variant_lookup(report, "target-display", "&s", &about))
			about = "?";
		if (!g_variant_lookup(report, "reason", "&s", &reason))
			reason = "";
		if (!g_variant_lookup(report, "room", "&s", &room))
			room = "";
		if (text->len > 0)
			g_string_append_c(text, '\n');
		g_string_append_printf(text, "#%" G_GUINT64_FORMAT " %s about %s (%s): %s", number, by,
		                       about, room[0] != '\0' ? room : "-", reason);
	}
	*reply = g_string_free(text, FALSE);
	return TRUE;
}

gboolean
lf_server_social_moderate(
	LfServerSocial     *self,
	const gchar        *actor,
	LfOnlineModAction   action,
	const gchar        *target,
	guint               minutes,
	const gchar        *text,
	gchar             **reply,
	GError            **error
){
	g_autofree gchar *account = NULL;
	g_autofree gchar *answer = NULL;
	g_autoptr(GError) local = NULL;
	LfOnlineRole role;
	LfOnlineRole needed;
	LfOnlineRole target_role;
	Player *player;
	const gchar *reason;

	g_return_val_if_fail(LF_IS_SERVER_SOCIAL(self), FALSE);
	g_return_val_if_fail(actor != NULL, FALSE);

	if (reply != NULL)
		*reply = NULL;
	target = target != NULL ? target : "";
	reason = text != NULL ? text : "";

	/* the rights: moderators for the light commands, admins for the rest */
	role = actor_role(self, actor);
	needed = action == LF_ONLINE_MOD_BAN || action == LF_ONLINE_MOD_UNBAN ||
	         action == LF_ONLINE_MOD_ROLE ? LF_ONLINE_ROLE_ADMIN : LF_ONLINE_ROLE_MODERATOR;
	if (role < needed) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            needed == LF_ONLINE_ROLE_ADMIN ? LF_TR("Only an administrator may do that.")
		                                           : LF_TR("Only the staff may do that."));
		return FALSE;
	}

	switch (action) {
	case LF_ONLINE_MOD_ANNOUNCE: {
		g_autofree gchar *line = NULL;
		guint count;

		if (reason[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s", LF_TR("Say what to announce."));
			return FALSE;
		}
		line = g_strdup_printf(LF_TR("Announcement: %s"), reason);
		count = lf_server_announce(self->server, LF_ONLINE_NOTICE_INFO, line);
		answer = g_strdup_printf(LF_TR("Announced to %u players."), count);
		break;
	}
	case LF_ONLINE_MOD_REPORTS:
		moderate_reports(self, &answer);
		break;
	case LF_ONLINE_MOD_CLOSE_REPORT: {
		guint64 number;

		if (!g_ascii_string_to_unsigned(target[0] == '#' ? target + 1 : target, 10, 1,
		                                G_MAXUINT64, &number, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s", LF_TR("Name a report number."));
			return FALSE;
		}
		if (!lf_server_store_close_report(lf_server_get_store(self->server), number, actor, error))
			return FALSE;
		answer = g_strdup_printf(LF_TR("Report #%u closed."), (guint)number);
		break;
	}
	case LF_ONLINE_MOD_UNBAN:
		if (!lf_online_account_is_valid(target)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
			            LF_TR("Unban takes an account id."));
			return FALSE;
		}
		if (!lf_server_accounts_set_banned(lf_server_get_accounts(self->server), target, FALSE,
		                                   &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: %s", target, local->message);
			return FALSE;
		}
		g_message("online server: %s unbanned %s", actor, target);
		answer = g_strdup_printf(LF_TR("%s may log in again."), target);
		break;
	case LF_ONLINE_MOD_KICK:
	case LF_ONLINE_MOD_MUTE:
	case LF_ONLINE_MOD_UNMUTE:
	case LF_ONLINE_MOD_BAN:
	case LF_ONLINE_MOD_ROLE:
	default:
		if (!resolve_target(self, target, action != LF_ONLINE_MOD_KICK, &account, &player, error))
			return FALSE;
		if (g_strcmp0(account, actor) == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s",
			            LF_TR("You cannot do that to yourself."));
			return FALSE;
		}
		target_role = player != NULL ? lf_server_get_player_role(self->server, account)
		                             : stored_role(self, account);
		if (g_strcmp0(actor, LF_SERVER_SOCIAL_CONSOLE) != 0 && target_role >= role) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s",
			            LF_TR("You cannot do that to staff of your rank or higher."));
			return FALSE;
		}

		if (action == LF_ONLINE_MOD_KICK) {
			g_autofree gchar *why = NULL;

			why = reason[0] != '\0' ? g_strdup_printf(LF_TR("Removed by the staff: %s"), reason)
			                        : g_strdup(LF_TR("Removed by the staff."));
			player->kicks++;
			save_moderation(self, player);
			lf_server_kick(self->server, account, why);
			g_message("online server: %s kicked %s", actor, account);
			answer = g_strdup_printf(LF_TR("%s was removed."), player->display);
		} else if (action == LF_ONLINE_MOD_MUTE) {
			gint64 until;

			until = now_seconds() + (gint64)(minutes > 0 ? minutes : DEFAULT_MUTE_MINUTES) * 60;
			if (player != NULL) {
				mute_player(self, player, until, reason, actor);
			} else if (!lf_server_store_save_account_section(lf_server_get_store(self->server),
			                                                 account, "moderation",
			                                                 build_moderation(until, reason, actor, 0),
			                                                 error)) {
				return FALSE;
			}
			g_message("online server: %s muted %s for %u minutes", actor, account,
			          minutes > 0 ? minutes : DEFAULT_MUTE_MINUTES);
			answer = g_strdup_printf(LF_TR("%s is muted for %u minutes."),
			                         player != NULL ? player->display : account,
			                         minutes > 0 ? minutes : DEFAULT_MUTE_MINUTES);
		} else if (action == LF_ONLINE_MOD_UNMUTE) {
			if (player != NULL) {
				unmute_player(self, player);
			} else if (!lf_server_store_save_account_section(lf_server_get_store(self->server),
			                                                 account, "moderation",
			                                                 build_moderation(0, "", "", 0), error)) {
				return FALSE;
			}
			answer = g_strdup_printf(LF_TR("%s may speak again."),
			                         player != NULL ? player->display : account);
		} else if (action == LF_ONLINE_MOD_BAN) {
			g_autofree gchar *why = NULL;

			why = reason[0] != '\0' ? g_strdup_printf(LF_TR("Banned: %s"), reason)
			                        : g_strdup(LF_TR("Banned."));
			if (player != NULL && player->guest) {
				/* a guest has no account to ban: it is removed */
				lf_server_kick(self->server, account, why);
				answer = g_strdup_printf(LF_TR("%s is a guest: removed, not banned."), player->display);
				break;
			}
			if (!lf_server_accounts_set_banned(lf_server_get_accounts(self->server), account, TRUE,
			                                   &local)) {
				g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: %s", account, local->message);
				return FALSE;
			}
			if (player != NULL)
				lf_server_kick(self->server, account, why);
			g_message("online server: %s banned %s", actor, account);
			answer = g_strdup_printf(LF_TR("%s is banned."), player != NULL ? player->display : account);
		} else {
			gint value;

			if (!lf_enum_from_nick(LF_TYPE_ONLINE_ROLE, reason, &value)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
				            LF_TR("Roles are player, moderator and admin."));
				return FALSE;
			}
			if (player != NULL) {
				if (player->guest || !lf_server_set_player_role(self->server, account,
				                                                (LfOnlineRole)value)) {
					g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s",
					            LF_TR("Guests have no role."));
					return FALSE;
				}
				update_flags(self, player, g_get_monotonic_time());
			} else {
				g_autoptr(GVariant) profile = NULL;
				GVariantDict dict;

				profile = lf_server_store_load_account_section(lf_server_get_store(self->server),
				                                               account, "profile", error);
				if (profile == NULL)
					return FALSE;
				g_variant_dict_init(&dict, profile);
				g_variant_dict_insert(&dict, "role", "s", reason);
				if (!lf_server_store_save_account(lf_server_get_store(self->server), account,
				                                  g_variant_dict_end(&dict), error))
					return FALSE;
			}
			g_message("online server: %s made %s %s", actor, account, reason);
			answer = g_strdup_printf(LF_TR("%s is now %s."),
			                         player != NULL ? player->display : account, reason);
		}
		break;
	}
	if (reply != NULL)
		*reply = g_steal_pointer(&answer);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Messages                                                           */

gboolean
lf_server_social_handles(guint opcode)
{
	return (opcode >= LF_ONLINE_OPCODE_APPEARANCE && opcode <= LF_ONLINE_OPCODE_MODERATE) ||
	       opcode == LF_ONLINE_OPCODE_LOOKS || opcode == LF_ONLINE_OPCODE_CHAT_LINKED;
}

/*
 * send_looks:
 * M21 integration: @player's worn looks to @to (a peer-looks message:
 * the body's entity and the entries).  Nothing before the player sent
 * any.
 */
static void
send_looks(
	LfServerSocial *self,
	Player         *player,
	Player         *to
){
	guint64 entity;

	if (player->looks == NULL || player == to)
		return;
	/* the login's entity, a room or not: the body takes it in any room */
	entity = lf_server_get_player_entity_id(self->server, player->account);
	if (entity == 0)
		return;
	lf_server_send_to(self->server, to->account, LF_ONLINE_OPCODE_PEER_LOOKS,
	                  g_variant_new("(t@a(ss))", entity, player->looks));
}

void
lf_server_social_handle(
	LfServerSocial *self,
	const gchar    *account,
	guint           opcode,
	GVariant       *payload
){
	Player *player;
	gint64 now_us;

	g_return_if_fail(LF_IS_SERVER_SOCIAL(self));
	g_return_if_fail(payload != NULL);

	player = find_player(self, account);
	if (player == NULL)
		return;
	now_us = g_get_monotonic_time();

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_APPEARANCE: {
		guint8 race;
		guint8 gender;
		guint8 variant;

		if (!admit_social(self, player, now_us))
			return;
		g_variant_get(payload, "(yyy)", &race, &gender, &variant);
		player->race = (LfRace)race;
		player->gender = (LfMobileGender)gender;
		player->variant = variant;
		update_flags(self, player, now_us);
		break;
	}
	/* M21 integration: the worn looks (transmog), for every other player */
	case LF_ONLINE_OPCODE_LOOKS: {
		GHashTableIter iter;
		gpointer value;

		if (!admit_social(self, player, now_us))
			return;
		g_clear_pointer(&player->looks, g_variant_unref);
		player->looks = g_variant_get_child_value(payload, 0);
		g_hash_table_iter_init(&iter, self->players);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			send_looks(self, player, (Player *)value);
		break;
	}
	case LF_ONLINE_OPCODE_CHAT: {
		guint8 channel;
		const gchar *target;
		const gchar *text;

		g_variant_get(payload, "(y&s&s)", &channel, &target, &text);
		handle_chat(self, player, (LfOnlineChatChannel)channel, target, text, NULL, now_us);
		break;
	}
	/* the gaps unit (G4): a line with item links */
	case LF_ONLINE_OPCODE_CHAT_LINKED: {
		g_autoptr(GVariant) links = NULL;
		g_autoptr(GVariant) checked = NULL;
		g_autofree gchar *why = NULL;
		guint8 channel;
		const gchar *target;
		const gchar *text;

		g_variant_get(payload, "(y&s&s@aa{sv})", &channel, &target, &text, &links);
		checked = links_check(links, &why);
		if (checked == NULL) {
			refuse(self, player, why);
			return;
		}
		handle_chat(self, player, (LfOnlineChatChannel)channel, target, text, checked, now_us);
		break;
	}
	case LF_ONLINE_OPCODE_EMOTE: {
		guint8 emote;
		const gchar *target;

		g_variant_get(payload, "(y&s)", &emote, &target);
		handle_emote(self, player, (LfOnlineEmote)emote, target, now_us);
		break;
	}
	case LF_ONLINE_OPCODE_ROLL: {
		guint32 low;
		guint32 high;

		g_variant_get(payload, "(uu)", &low, &high);
		handle_roll(self, player, low, high, now_us);
		break;
	}
	case LF_ONLINE_OPCODE_SOCIAL: {
		guint8 action;
		const gchar *target;
		const gchar *text;

		if (!admit_social(self, player, now_us))
			return;
		g_variant_get(payload, "(y&s&s)", &action, &target, &text);
		switch ((LfOnlineSocialAction)action) {
		case LF_ONLINE_SOCIAL_FRIEND_REQUEST:
			friend_request(self, player, target);
			break;
		case LF_ONLINE_SOCIAL_FRIEND_ACCEPT:
			friend_accept(self, player, target);
			break;
		case LF_ONLINE_SOCIAL_FRIEND_REMOVE:
			friend_remove(self, player, target);
			break;
		case LF_ONLINE_SOCIAL_IGNORE:
			ignore(self, player, target, TRUE);
			break;
		case LF_ONLINE_SOCIAL_UNIGNORE:
			ignore(self, player, target, FALSE);
			break;
		case LF_ONLINE_SOCIAL_JOIN:
			channel_join(self, player, target, TRUE);
			break;
		case LF_ONLINE_SOCIAL_LEAVE:
			channel_join(self, player, target, FALSE);
			break;
		case LF_ONLINE_SOCIAL_REPORT:
			handle_report(self, player, target, text);
			break;
		case LF_ONLINE_SOCIAL_ROSTER:
		default:
			send_roster(self, player);
			break;
		}
		break;
	}
	case LF_ONLINE_OPCODE_MODERATE: {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *reply = NULL;
		guint8 action;
		const gchar *target;
		guint32 minutes;
		const gchar *text;

		if (!admit_social(self, player, now_us))
			return;
		g_variant_get(payload, "(y&su&s)", &action, &target, &minutes, &text);
		if (lf_server_social_moderate(self, account, (LfOnlineModAction)action, target, minutes, text,
		                              &reply, &error)) {
			if (reply != NULL)
				notice_lines(self, account, LF_ONLINE_NOTICE_INFO, reply);
		} else {
			lf_server_notify(self->server, account, LF_ONLINE_NOTICE_WARNING, error->message);
		}
		break;
	}
	case LF_ONLINE_OPCODE_HELLO:
	case LF_ONLINE_OPCODE_INPUT:
	case LF_ONLINE_OPCODE_ENTER:
	case LF_ONLINE_OPCODE_ACK:
	case LF_ONLINE_OPCODE_PING:
	case LF_ONLINE_OPCODE_BYE:
	case LF_ONLINE_OPCODE_WELCOME:
	case LF_ONLINE_OPCODE_REFUSE:
	case LF_ONLINE_OPCODE_STATE:
	case LF_ONLINE_OPCODE_PONG:
	case LF_ONLINE_OPCODE_NOTICE:
	case LF_ONLINE_OPCODE_CHAT_LINE:
	case LF_ONLINE_OPCODE_EMOTE_SHOWN:
	case LF_ONLINE_OPCODE_ROLL_RESULT:
	case LF_ONLINE_OPCODE_ROSTER:
	case LF_ONLINE_OPCODE_PRESENCE:
	case LF_ONLINE_OPCODE_FRIENDS:
	case LF_ONLINE_OPCODE_SOCIAL_EVENT:
	default:
		break;
	}
}

/* ------------------------------------------------------------------ */
/* Joining and leaving                                                */

void
lf_server_social_player_joined(
	LfServerSocial *self,
	const gchar    *account
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	Player *player;
	const gchar *display;

	g_return_if_fail(LF_IS_SERVER_SOCIAL(self));

	display = lf_server_get_player_display_name(self->server, account);
	if (display == NULL)
		return;
	player = g_new0(Player, 1);
	player->account = g_strdup(account);
	player->display = g_strdup(display);
	player->guest = lf_server_is_player_guest(self->server, account);
	player->friends = new_friends_table();
	player->ignored = new_string_table();
	player->channels = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	player->recent = g_queue_new();
	player->role = lf_server_get_player_role(self->server, account);
	load_player(self, player);
	g_hash_table_replace(self->players, g_strdup(account), player);
	update_flags(self, player, g_get_monotonic_time());

	/* the newcomer: everyone, its list, its channels, its mute */
	send_roster(self, player);
	broadcast_presence(self, LF_ONLINE_PRESENCE_JOINED, player, FALSE);
	g_hash_table_iter_init(&iter, player->friends);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		Player *other;

		other = find_player(self, (const gchar *)key);
		if (other == NULL)
			continue;
		/* the name a friend goes by now */
		g_free(((Friend *)value)->display);
		((Friend *)value)->display = g_strdup(other->display);
		if (are_friends(player, other) && are_friends(other, player)) {
			Friend *theirs;

			theirs = (Friend *)g_hash_table_lookup(other->friends, player->account);
			g_free(theirs->display);
			theirs->display = g_strdup(player->display);
			send_event(self, other, LF_ONLINE_SOCIAL_EVENT_FRIEND_ONLINE, player->display, NULL);
			send_friends(self, other);
		}
	}
	send_friends(self, player);
	/* the gaps unit: requests that came while the player was away */
	{
		guint waiting;

		waiting = 0;
		g_hash_table_iter_init(&iter, player->friends);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			if (((Friend *)value)->state == LF_ONLINE_FRIEND_INCOMING)
				waiting++;
		if (waiting > 0) {
			g_autofree gchar *text = NULL;

			text = waiting == 1 ? g_strdup(LF_TR("A friend request waits for you (/friends)."))
			                    : g_strdup_printf(LF_TR("%u friend requests wait for you (/friends)."), waiting);
			notice(self, player, LF_ONLINE_NOTICE_INFO, text);
		}
	}
	/* M21 integration: what the others wear */
	g_hash_table_iter_init(&iter, self->players);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		send_looks(self, (Player *)value, player);
	g_hash_table_iter_init(&iter, player->channels);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		send_event(self, player, LF_ONLINE_SOCIAL_EVENT_CHANNEL_JOINED, NULL, (const gchar *)key);
	if (is_muted(player, now_seconds()))
		mute_player(self, player, player->muted_until, player->mute_reason, player->muted_by);
}

void
lf_server_social_player_left(
	LfServerSocial *self,
	const gchar    *account
){
	GHashTableIter iter;
	gpointer key;
	gpointer stolen_key;
	gpointer stolen;
	Player *player;

	g_return_if_fail(LF_IS_SERVER_SOCIAL(self));

	/* out of the table first: nothing below may find it */
	if (account == NULL ||
	    !g_hash_table_steal_extended(self->players, account, &stolen_key, &stolen))
		return;
	g_free(stolen_key);
	player = (Player *)stolen;
	broadcast_presence(self, LF_ONLINE_PRESENCE_LEFT, player, FALSE);
	g_hash_table_iter_init(&iter, player->friends);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		Player *other;

		other = find_player(self, (const gchar *)key);
		if (other != NULL && are_friends(other, player)) {
			send_event(self, other, LF_ONLINE_SOCIAL_EVENT_FRIEND_OFFLINE, player->display, NULL);
			send_friends(self, other);
		}
	}
	player_free(player);
}

void
lf_server_social_iterate(
	LfServerSocial *self,
	gint64          now_us
){
	GHashTableIter iter;
	gpointer value;
	gboolean party;
	gint64 now;

	g_return_if_fail(LF_IS_SERVER_SOCIAL(self));

	now = now_seconds();
	party = self->party_func != NULL && now_us - self->last_party_us >= PARTY_REFRESH_US;
	if (party)
		self->last_party_us = now_us;
	g_hash_table_iter_init(&iter, self->players);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Player *player;
		const gchar *room;
		LfOnlineRole role;
		gboolean flags_changed;

		player = (Player *)value;
		flags_changed = FALSE;
		/* poses end */
		if (player->emote != LF_ONLINE_EMOTE_NONE && player->emote_until_us <= now_us) {
			player->emote = LF_ONLINE_EMOTE_NONE;
			flags_changed = TRUE;
		}
		/* mutes run out */
		if (player->muted_until != 0 && now >= player->muted_until)
			unmute_player(self, player);
		/* party colours */
		if (party) {
			g_auto(GStrv) members = NULL;
			guint slot;

			slot = 0;
			members = self->party_func(self, player->account, &slot, self->party_data);
			if (members == NULL)
				slot = 0;
			if (slot != player->party_slot) {
				player->party_slot = MIN(slot, 255u);
				flags_changed = TRUE;
			}
		}
		/* rooms and roles on the roster */
		room = room_of(self, player);
		role = lf_server_get_player_role(self->server, player->account);
		if (g_strcmp0(room, player->room) != 0 || role != player->role) {
			GHashTableIter friends;
			gpointer key;

			g_free(player->room);
			player->room = g_strdup(room);
			if (role != player->role)
				flags_changed = TRUE;
			player->role = role;
			/* the others see the move; the mover gets the whole roster
			 * again, since its same-room marks all changed */
			broadcast_presence(self, LF_ONLINE_PRESENCE_CHANGED, player, FALSE);
			send_roster(self, player);
			/* friends see where a friend is */
			g_hash_table_iter_init(&friends, player->friends);
			while (g_hash_table_iter_next(&friends, &key, NULL)) {
				Player *other;

				other = find_player(self, (const gchar *)key);
				if (other != NULL && are_friends(other, player))
					send_friends(self, other);
			}
		}
		if (flags_changed)
			update_flags(self, player, now_us);
	}
}

/* ------------------------------------------------------------------ */
/* The console                                                        */

static const gchar console_help[] =
	"who                         the players online\n"
	"kick NAME [REASON]          remove a player\n"
	"mute NAME MINUTES [REASON]  silence a player\n"
	"unmute NAME                 lift a mute\n"
	"ban NAME [REASON]           ban an account and remove it\n"
	"unban ACCOUNT               lift a ban\n"
	"role NAME ROLE              player, moderator or admin\n"
	"announce TEXT               a notice to everyone\n"
	"reports                     the open reports\n"
	"report N                    one report with its context\n"
	"close N                     close a report\n"
	"help                        this list\n"
	"stop                        stop the server (librefall-server's console)\n"
	"NAME is a display name (quoted when it has spaces) or an account id.";

/* the next word of @p (a quoted one may hold spaces); advances @p */
static gchar *
next_word(const gchar **p)
{
	const gchar *start;
	gchar *word;

	while (**p == ' ' || **p == '\t')
		(*p)++;
	if (**p == '\0')
		return NULL;
	if (**p == '"') {
		(*p)++;
		start = *p;
		while (**p != '\0' && **p != '"')
			(*p)++;
		word = g_strndup(start, (gsize)(*p - start));
		if (**p == '"')
			(*p)++;
		return word;
	}
	start = *p;
	while (**p != '\0' && **p != ' ' && **p != '\t')
		(*p)++;
	return g_strndup(start, (gsize)(*p - start));
}

static gchar *
console_who(LfServerSocial *self)
{
	g_auto(GStrv) accounts = NULL;
	GString *text;
	guint i;

	accounts = lf_server_list_players(self->server);
	text = g_string_new(NULL);
	g_string_append_printf(text, "%u players online", g_strv_length(accounts));
	for (i = 0; accounts[i] != NULL; i++) {
		Player *player;
		const gchar *room;

		player = find_player(self, accounts[i]);
		room = lf_server_get_player_room(self->server, accounts[i]);
		g_string_append_printf(text, "\n%s (%s)%s %s %s%s", accounts[i],
		                       player != NULL ? player->display : "?",
		                       player != NULL && player->guest ? " guest" : "",
		                       lf_enum_to_nick(LF_TYPE_ONLINE_ROLE,
		                                       (gint)lf_server_get_player_role(self->server,
		                                                                       accounts[i])),
		                       room != NULL ? room : "-",
		                       player != NULL && is_muted(player, now_seconds()) ? " muted" : "");
	}
	return g_string_free(text, FALSE);
}

static gchar *
console_report(
	LfServerSocial *self,
	const gchar    *number_text
){
	g_autoptr(GVariant) report = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree const gchar **context = NULL;
	GString *text;
	guint64 number;
	const gchar *field;
	guint i;
	static const gchar *const fields[] = { "reporter", "reporter-display", "target",
	                                       "target-display", "room", "reason", "status",
	                                       "closed-by", NULL };

	if (number_text == NULL ||
	    !g_ascii_string_to_unsigned(number_text[0] == '#' ? number_text + 1 : number_text, 10, 1,
	                                G_MAXUINT64, &number, NULL))
		return g_strdup("usage: report N");
	report = lf_server_store_load_report(lf_server_get_store(self->server), number, &error);
	if (report == NULL)
		return g_strdup(error->message);
	text = g_string_new(NULL);
	g_string_append_printf(text, "report #%" G_GUINT64_FORMAT, number);
	for (i = 0; fields[i] != NULL; i++) {
		if (g_variant_lookup(report, fields[i], "&s", &field))
			g_string_append_printf(text, "\n%s: %s", fields[i], field);
	}
	if (g_variant_lookup(report, "context", "^a&s", &context)) {
		for (i = 0; context[i] != NULL; i++)
			g_string_append_printf(text, "\n> %s", context[i]);
	}
	return g_string_free(text, FALSE);
}

/* the console's own commands, in lf_server_social_console()'s order */
static const gchar * const console_commands[] = {
	"help", "who", "report", "kick", "mute", "unmute", "ban", "unban", "role", "announce",
	"reports", "close", NULL
};

gboolean
lf_server_social_console_handles(const gchar *line)
{
	g_autofree gchar *command = NULL;
	const gchar *p;
	guint i;

	p = line != NULL ? line : "";
	command = next_word(&p);
	if (command == NULL)
		return FALSE;
	for (i = 0; console_commands[i] != NULL; i++) {
		if (g_ascii_strcasecmp(command, console_commands[i]) == 0)
			return TRUE;
	}
	return FALSE;
}

gchar *
lf_server_social_console(
	LfServerSocial *self,
	const gchar    *line
){
	g_autofree gchar *command = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *reply = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *p;
	const gchar *rest;
	LfOnlineModAction action;
	guint minutes;
	gboolean ok;

	g_return_val_if_fail(LF_IS_SERVER_SOCIAL(self), NULL);

	p = line != NULL ? line : "";
	command = next_word(&p);
	if (command == NULL)
		return g_strdup("");
	if (g_ascii_strcasecmp(command, "help") == 0)
		return g_strdup(console_help);
	if (g_ascii_strcasecmp(command, "who") == 0)
		return console_who(self);
	if (g_ascii_strcasecmp(command, "report") == 0) {
		target = next_word(&p);
		return console_report(self, target);
	}

	minutes = 0;
	if (g_ascii_strcasecmp(command, "kick") == 0)
		action = LF_ONLINE_MOD_KICK;
	else if (g_ascii_strcasecmp(command, "mute") == 0)
		action = LF_ONLINE_MOD_MUTE;
	else if (g_ascii_strcasecmp(command, "unmute") == 0)
		action = LF_ONLINE_MOD_UNMUTE;
	else if (g_ascii_strcasecmp(command, "ban") == 0)
		action = LF_ONLINE_MOD_BAN;
	else if (g_ascii_strcasecmp(command, "unban") == 0)
		action = LF_ONLINE_MOD_UNBAN;
	else if (g_ascii_strcasecmp(command, "role") == 0)
		action = LF_ONLINE_MOD_ROLE;
	else if (g_ascii_strcasecmp(command, "announce") == 0)
		action = LF_ONLINE_MOD_ANNOUNCE;
	else if (g_ascii_strcasecmp(command, "reports") == 0)
		action = LF_ONLINE_MOD_REPORTS;
	else if (g_ascii_strcasecmp(command, "close") == 0)
		action = LF_ONLINE_MOD_CLOSE_REPORT;
	else
		return g_strdup_printf("unknown command '%s' (help lists them)", command);

	if (action != LF_ONLINE_MOD_ANNOUNCE && action != LF_ONLINE_MOD_REPORTS) {
		target = next_word(&p);
		if (target == NULL)
			return g_strdup_printf("usage: %s NAME ...", command);
	}
	if (action == LF_ONLINE_MOD_MUTE) {
		g_autofree gchar *count = next_word(&p);
		guint64 value;

		if (count == NULL || !g_ascii_string_to_unsigned(count, 10, 1, 5256000, &value, NULL))
			return g_strdup("usage: mute NAME MINUTES [REASON]");
		minutes = (guint)value;
	}
	while (*p == ' ' || *p == '\t')
		p++;
	rest = p;
	ok = lf_server_social_moderate(self, LF_SERVER_SOCIAL_CONSOLE, action, target, minutes, rest,
	                               &reply, &error);
	if (!ok)
		return g_strdup(error->message);
	return g_strdup(reply != NULL ? reply : "done");
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

void
lf_server_social_set_party_func(
	LfServerSocial    *self,
	LfServerPartyFunc  func,
	gpointer           user_data,
	GDestroyNotify     destroy
){
	g_return_if_fail(LF_IS_SERVER_SOCIAL(self));

	if (self->party_destroy != NULL && self->party_data != NULL)
		self->party_destroy(self->party_data);
	self->party_func = func;
	self->party_data = user_data;
	self->party_destroy = destroy;
}

gint64
lf_server_social_get_mute(
	LfServerSocial  *self,
	const gchar     *account,
	const gchar    **reason
){
	Player *player;

	g_return_val_if_fail(LF_IS_SERVER_SOCIAL(self), 0);

	player = find_player(self, account);
	if (player == NULL || !is_muted(player, now_seconds()))
		return 0;
	if (reason != NULL)
		*reason = player->mute_reason != NULL ? player->mute_reason : "";
	return player->muted_until;
}

guint64
lf_server_social_get_dropped(LfServerSocial *self)
{
	g_return_val_if_fail(LF_IS_SERVER_SOCIAL(self), 0);
	return self->dropped;
}

static void
lf_server_social_finalize(GObject *object)
{
	LfServerSocial *self;

	self = LF_SERVER_SOCIAL(object);
	lf_server_social_set_party_func(self, NULL, NULL, NULL);
	g_clear_pointer(&self->players, g_hash_table_unref);
	g_clear_object(&self->chat_gate);
	g_clear_object(&self->social_gate);
	g_clear_pointer(&self->rand, g_rand_free);
	G_OBJECT_CLASS(lf_server_social_parent_class)->finalize(object);
}

static void
lf_server_social_class_init(LfServerSocialClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_social_finalize;

	/* LfServerSocial::chat-routed (gint LfOnlineChatChannel, account,
	 * text, guint recipients): after a line was delivered */
	signals[SIGNAL_CHAT_ROUTED] = g_signal_new("chat-routed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_INT, G_TYPE_STRING,
		G_TYPE_STRING, G_TYPE_UINT);
	/* LfServerSocial::report-filed (guint64 number) */
	signals[SIGNAL_REPORT_FILED] = g_signal_new("report-filed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT64);
}

static void
lf_server_social_init(LfServerSocial *self)
{
	self->players = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, player_free);
	/* the kernel's random seed: the dice are not predictable */
	self->rand = g_rand_new();
}

LfServerSocial *
lf_server_social_new(LfServer *server)
{
	LfServerSocial *self;
	LfServerConfig *config;
	guint origins;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerSocial *)g_object_new(LF_TYPE_SERVER_SOCIAL, NULL);
	self->server = server;
	config = lf_server_get_config(server);
	origins = lf_server_config_get_max_players(config) * 2 + 16;
	self->chat_gate = lrg_mmo_gate_new(origins, lf_server_config_get_chat_burst(config),
	                                   lf_server_config_get_chat_rate(config));
	self->social_gate = lrg_mmo_gate_new(origins, lf_server_config_get_social_burst(config),
	                                     lf_server_config_get_social_rate(config));
	return self;
}
