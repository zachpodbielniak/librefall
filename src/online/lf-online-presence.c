/*
 * lf-online-presence.c - the game's side of presence: the chat log, the
 * roster, friends, and the chat and staff commands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  The client hands over the server's presence messages
 * after lf_online_decode() validated them; this file only keeps them and
 * turns them into lines.  Requests are checked for shape before they go
 * (an empty line, an unclean text, a missing target), never for rights:
 * the server decides.
 */

#include "librefall.h"
#include "online/lf-online-presence-private.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* LfOnlineChatLine                                                   */

struct _LfOnlineChatLine {
	gint                 refs;
	LfOnlineChatChannel  channel;
	gchar               *sender;
	gchar               *target;
	gchar               *text;
	gint64               time;
	guint64              entity;
	gboolean             outgoing;
	gboolean             hidden;
	GVariant            *links;       /* the gaps unit (G4): aa{sv} or NULL */
};

G_DEFINE_BOXED_TYPE(LfOnlineChatLine, lf_online_chat_line, lf_online_chat_line_ref,
                    lf_online_chat_line_unref)

LfOnlineChatLine *
lf_online_chat_line_new(
	LfOnlineChatChannel  channel,
	const gchar         *sender,
	const gchar         *target,
	const gchar         *text,
	gint64               time,
	guint64              entity,
	gboolean             outgoing
){
	LfOnlineChatLine *self;

	self = g_new0(LfOnlineChatLine, 1);
	self->refs = 1;
	self->channel = channel;
	self->sender = g_strdup(sender != NULL ? sender : "");
	self->target = g_strdup(target != NULL ? target : "");
	self->text = g_strdup(text != NULL ? text : "");
	self->time = time;
	self->entity = entity;
	self->outgoing = outgoing;
	return self;
}

LfOnlineChatLine *
lf_online_chat_line_ref(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->refs);
	return self;
}

void
lf_online_chat_line_unref(LfOnlineChatLine *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->refs))
		return;
	g_free(self->sender);
	g_free(self->target);
	g_free(self->text);
	g_clear_pointer(&self->links, g_variant_unref);
	g_free(self);
}

GVariant *
lf_online_chat_line_get_links(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->links;
}

void
lf_online_chat_line_set_links(
	LfOnlineChatLine *self,
	GVariant         *links
){
	g_return_if_fail(self != NULL);

	g_clear_pointer(&self->links, g_variant_unref);
	if (links != NULL && g_variant_is_of_type(links, G_VARIANT_TYPE("aa{sv}")) &&
	    g_variant_n_children(links) > 0)
		self->links = g_variant_ref_sink(links);
}

/* the text with each "[item:N]" shown as "[name]" (the gaps unit, G4) */
static gchar *
linked_text(LfOnlineChatLine *self)
{
	GString *out;
	const gchar *at;
	const gchar *from;

	if (self->links == NULL)
		return g_strdup(self->text);
	out = g_string_new(NULL);
	from = self->text;
	for (at = strstr(from, "[item:"); at != NULL; at = strstr(from, "[item:")) {
		gchar *end;
		guint64 n;

		n = g_ascii_strtoull(at + 6, &end, 10);
		if (end == at + 6 || *end != ']' || n == 0 || n > g_variant_n_children(self->links)) {
			g_string_append_len(out, from, (gssize)(at + 1 - from));
			from = at + 1;
			continue;
		}
		g_string_append_len(out, from, (gssize)(at - from));
		{
			g_autoptr(GVariant) link = g_variant_get_child_value(self->links, (gsize)(n - 1));
			const gchar *name;

			if (!g_variant_lookup(link, "name", "&s", &name) || name[0] == '\0')
				name = "?";
			g_string_append_printf(out, "[%s]", name);
		}
		from = end + 1;
	}
	g_string_append(out, from);
	return g_string_free(out, FALSE);
}

LfOnlineChatChannel
lf_online_chat_line_get_channel(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, LF_ONLINE_CHAT_SYSTEM);
	return self->channel;
}

const gchar *
lf_online_chat_line_get_sender(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->sender;
}

const gchar *
lf_online_chat_line_get_target(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->target;
}

const gchar *
lf_online_chat_line_get_text(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->text;
}

gint64
lf_online_chat_line_get_time(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->time;
}

guint64
lf_online_chat_line_get_entity(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->entity;
}

gboolean
lf_online_chat_line_is_outgoing(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->outgoing;
}

gboolean
lf_online_chat_line_is_hidden(LfOnlineChatLine *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->hidden;
}

void
lf_online_chat_line_set_hidden(
	LfOnlineChatLine *self,
	gboolean          hidden
){
	g_return_if_fail(self != NULL);
	self->hidden = hidden;
}

gchar *
lf_online_chat_line_format(LfOnlineChatLine *self)
{
	g_autofree gchar *text = NULL;

	g_return_val_if_fail(self != NULL, NULL);

	text = linked_text(self);
	switch (self->channel) {
	case LF_ONLINE_CHAT_SAY:
		return g_strdup_printf(LF_TR("%s says: %s"), self->sender, text);
	case LF_ONLINE_CHAT_YELL:
		return g_strdup_printf(LF_TR("%s yells: %s"), self->sender, text);
	case LF_ONLINE_CHAT_WHISPER:
		return self->outgoing ? g_strdup_printf(LF_TR("To %s: %s"), self->target, text)
		                      : g_strdup_printf(LF_TR("%s whispers: %s"), self->sender, text);
	case LF_ONLINE_CHAT_PARTY:
		return g_strdup_printf(LF_TR("[Party] %s: %s"), self->sender, text);
	case LF_ONLINE_CHAT_REALM:
		return g_strdup_printf(LF_TR("[Realm] %s: %s"), self->sender, text);
	case LF_ONLINE_CHAT_TRADE:
		return g_strdup_printf(LF_TR("[Trade] %s: %s"), self->sender, text);
	case LF_ONLINE_CHAT_CUSTOM:
		return g_strdup_printf("[%s] %s: %s", self->target, self->sender, text);
	case LF_ONLINE_CHAT_REGION:
		return g_strdup_printf(LF_TR("[Region] %s: %s"), self->sender, text);
	case LF_ONLINE_CHAT_SYSTEM:
	default:
		return g_strdup(text);
	}
}

/* ------------------------------------------------------------------ */
/* LfOnlineRosterEntry and LfOnlineFriend                             */

struct _LfOnlineRosterEntry {
	gint                 refs;
	gchar               *display;
	gchar               *room;
	gchar               *tag;
	guint64              entity;
	LfOnlineRole         role;
	LfOnlineRosterFlags  flags;
};

G_DEFINE_BOXED_TYPE(LfOnlineRosterEntry, lf_online_roster_entry, lf_online_roster_entry_ref,
                    lf_online_roster_entry_unref)

/* an entry from a validated "(ssstyy)" */
static LfOnlineRosterEntry *
roster_entry_new(GVariant *value)
{
	LfOnlineRosterEntry *self;
	const gchar *display;
	const gchar *room;
	const gchar *tag;
	guint8 role;
	guint8 flags;

	self = g_new0(LfOnlineRosterEntry, 1);
	self->refs = 1;
	g_variant_get(value, "(&s&s&styy)", &display, &room, &tag, &self->entity, &role, &flags);
	self->display = g_strdup(display);
	self->room = g_strdup(room);
	self->tag = g_strdup(tag);
	self->role = (LfOnlineRole)role;
	self->flags = (LfOnlineRosterFlags)flags;
	return self;
}

LfOnlineRosterEntry *
lf_online_roster_entry_ref(LfOnlineRosterEntry *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->refs);
	return self;
}

void
lf_online_roster_entry_unref(LfOnlineRosterEntry *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->refs))
		return;
	g_free(self->display);
	g_free(self->room);
	g_free(self->tag);
	g_free(self);
}

const gchar *
lf_online_roster_entry_get_display_name(LfOnlineRosterEntry *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->display;
}

const gchar *
lf_online_roster_entry_get_room(LfOnlineRosterEntry *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->room;
}

const gchar *
lf_online_roster_entry_get_guild_tag(LfOnlineRosterEntry *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->tag;
}

guint64
lf_online_roster_entry_get_entity(LfOnlineRosterEntry *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->entity;
}

LfOnlineRole
lf_online_roster_entry_get_role(LfOnlineRosterEntry *self)
{
	g_return_val_if_fail(self != NULL, LF_ONLINE_ROLE_PLAYER);
	return self->role;
}

LfOnlineRosterFlags
lf_online_roster_entry_get_flags(LfOnlineRosterEntry *self)
{
	g_return_val_if_fail(self != NULL, LF_ONLINE_ROSTER_NONE);
	return self->flags;
}

struct _LfOnlineFriend {
	gint                 refs;
	gchar               *display;
	LfOnlineFriendState  state;
	gchar               *room;
	gboolean             online;
};

G_DEFINE_BOXED_TYPE(LfOnlineFriend, lf_online_friend, lf_online_friend_ref, lf_online_friend_unref)

LfOnlineFriend *
lf_online_friend_ref(LfOnlineFriend *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->refs);
	return self;
}

void
lf_online_friend_unref(LfOnlineFriend *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->refs))
		return;
	g_free(self->display);
	g_free(self->room);
	g_free(self);
}

const gchar *
lf_online_friend_get_display_name(LfOnlineFriend *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->display;
}

LfOnlineFriendState
lf_online_friend_get_state(LfOnlineFriend *self)
{
	g_return_val_if_fail(self != NULL, LF_ONLINE_FRIEND_FRIEND);
	return self->state;
}

const gchar *
lf_online_friend_get_room(LfOnlineFriend *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->room;
}

gboolean
lf_online_friend_is_online(LfOnlineFriend *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->online;
}

/* ------------------------------------------------------------------ */
/* LfOnlinePresence                                                   */

struct _LfOnlinePresence {
	GObject              parent_instance;
	LfOnlineClient      *client;      /* weak: the client owns us */
	GQueue              *lines;       /* LfOnlineChatLine*, oldest first */
	GHashTable          *roster;      /* casefolded display -> LfOnlineRosterEntry* */
	GPtrArray           *friends;     /* LfOnlineFriend* */
	GHashTable          *channels;    /* names */
	gchar               *reply;
	gchar               *joining;     /* a channel this player asked to join */
	gboolean             muted;
	LfOnlineChatChannel  channel;
	gchar               *channel_name;
	gboolean             have_look;
	LfRace               race;
	LfMobileGender       gender;
	guint                variant;
	GVariant            *looks;       /* M21 integration: this player's a(ss), NULL: none */
	GHashTable          *peer_looks;  /* guint64* entity -> GVariant* a(ss) */
	/* the gaps unit (G4): "[words]" in a line to item links */
	LfOnlineLinkResolver link_resolver;
	gpointer             link_data;
	GDestroyNotify       link_notify;
};

G_DEFINE_FINAL_TYPE(LfOnlinePresence, lf_online_presence, G_TYPE_OBJECT)

enum {
	SIGNAL_CHAT_LINE,
	SIGNAL_ROSTER_CHANGED,
	SIGNAL_FRIENDS_CHANGED,
	SIGNAL_SOCIAL_EVENT,
	SIGNAL_EMOTE,
	SIGNAL_ROLL,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static gboolean
online(LfOnlinePresence *self)
{
	return self->client != NULL &&
	       lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE;
}

static gboolean
not_online(GError **error)
{
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", LF_TR("You are not online."));
	return FALSE;
}

static gboolean
send_request(
	LfOnlinePresence  *self,
	LfOnlineOpcode     opcode,
	GVariant          *payload,
	GError           **error
){
	g_autoptr(GVariant) owned = NULL;

	owned = g_variant_ref_sink(payload);
	if (!online(self))
		return not_online(error);
	/* the encoder validates again; a refusal there is a bad request */
	if (!lf_online_validate((guint)opcode, owned, error))
		return FALSE;
	if (!lf_online_client_send(self->client, opcode, owned)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s", LF_TR("The server cannot be reached."));
		return FALSE;
	}
	return TRUE;
}

void
lf_online_presence_add_line(
	LfOnlinePresence *self,
	LfOnlineChatLine *line
){
	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));
	g_return_if_fail(line != NULL);

	g_queue_push_tail(self->lines, lf_online_chat_line_ref(line));
	while (g_queue_get_length(self->lines) > LF_ONLINE_PRESENCE_LOG_LINES)
		lf_online_chat_line_unref((LfOnlineChatLine *)g_queue_pop_head(self->lines));
	g_signal_emit(self, signals[SIGNAL_CHAT_LINE], 0, line);
}

void
lf_online_presence_add_system_line(
	LfOnlinePresence *self,
	const gchar      *text
){
	g_autoptr(LfOnlineChatLine) line = NULL;

	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));
	g_return_if_fail(text != NULL);

	line = lf_online_chat_line_new(LF_ONLINE_CHAT_SYSTEM, "", "", text,
	                               g_get_real_time() / G_USEC_PER_SEC, 0, FALSE);
	lf_online_presence_add_line(self, line);
}

GPtrArray *
lf_online_presence_get_lines(LfOnlinePresence *self)
{
	GPtrArray *lines;
	GList *link;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), NULL);

	lines = g_ptr_array_new_with_free_func((GDestroyNotify)lf_online_chat_line_unref);
	for (link = self->lines->head; link != NULL; link = link->next)
		g_ptr_array_add(lines, lf_online_chat_line_ref((LfOnlineChatLine *)link->data));
	return lines;
}

static gint
compare_entries(
	gconstpointer a,
	gconstpointer b
){
	LfOnlineRosterEntry *x;
	LfOnlineRosterEntry *y;

	x = *(LfOnlineRosterEntry **)a;
	y = *(LfOnlineRosterEntry **)b;
	return g_utf8_collate(x->display, y->display);
}

GPtrArray *
lf_online_presence_get_roster(LfOnlinePresence *self)
{
	GHashTableIter iter;
	gpointer value;
	GPtrArray *entries;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), NULL);

	entries = g_ptr_array_new_with_free_func((GDestroyNotify)lf_online_roster_entry_unref);
	g_hash_table_iter_init(&iter, self->roster);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(entries, lf_online_roster_entry_ref((LfOnlineRosterEntry *)value));
	g_ptr_array_sort(entries, compare_entries);
	return entries;
}

LfOnlineRosterEntry *
lf_online_presence_find_entity(
	LfOnlinePresence *self,
	guint64           entity
){
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), NULL);

	if (entity == 0)
		return NULL;
	g_hash_table_iter_init(&iter, self->roster);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (((LfOnlineRosterEntry *)value)->entity == entity)
			return (LfOnlineRosterEntry *)value;
	}
	return NULL;
}

LfOnlineRosterEntry *
lf_online_presence_find_player(
	LfOnlinePresence *self,
	const gchar      *display_name
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), NULL);

	if (display_name == NULL)
		return NULL;
	key = g_utf8_casefold(display_name, -1);
	return (LfOnlineRosterEntry *)g_hash_table_lookup(self->roster, key);
}

GPtrArray *
lf_online_presence_get_friends(LfOnlinePresence *self)
{
	GPtrArray *friends;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), NULL);

	friends = g_ptr_array_new_with_free_func((GDestroyNotify)lf_online_friend_unref);
	for (i = 0; i < self->friends->len; i++)
		g_ptr_array_add(friends, lf_online_friend_ref(g_ptr_array_index(self->friends, i)));
	return friends;
}

gchar **
lf_online_presence_get_channels(LfOnlinePresence *self)
{
	GHashTableIter iter;
	gpointer key;
	GPtrArray *names;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), NULL);

	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->channels);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(names, g_strdup((const gchar *)key));
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

const gchar *
lf_online_presence_get_reply_target(LfOnlinePresence *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), NULL);
	return self->reply;
}

gboolean
lf_online_presence_is_muted(LfOnlinePresence *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);
	return self->muted;
}

void
lf_online_presence_set_channel(
	LfOnlinePresence    *self,
	LfOnlineChatChannel  channel,
	const gchar         *name
){
	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));
	if (channel == LF_ONLINE_CHAT_WHISPER || !lf_online_chat_channel_is_sendable((gint)channel))
		return;
	self->channel = channel;
	g_free(self->channel_name);
	self->channel_name = channel == LF_ONLINE_CHAT_CUSTOM ? lf_online_channel_name_normalize(name)
	                                                      : NULL;
	if (channel == LF_ONLINE_CHAT_CUSTOM && self->channel_name == NULL)
		self->channel = LF_ONLINE_CHAT_SAY;
}

LfOnlineChatChannel
lf_online_presence_get_channel(
	LfOnlinePresence  *self,
	const gchar      **name
){
	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), LF_ONLINE_CHAT_SAY);
	if (name != NULL)
		*name = self->channel_name;
	return self->channel;
}

/* ------------------------------------------------------------------ */
/* Requests                                                           */

void
lf_online_presence_set_link_resolver(
	LfOnlinePresence     *self,
	LfOnlineLinkResolver  resolver,
	gpointer              user_data,
	GDestroyNotify        notify
){
	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));

	if (self->link_notify != NULL)
		self->link_notify(self->link_data);
	self->link_resolver = resolver;
	self->link_data = user_data;
	self->link_notify = notify;
}

/*
 * resolve_links:
 * The gaps unit (G4): each "[words]" of @text the resolver knows becomes
 * "[item:N]" with its link, up to LF_ONLINE_CHAT_MAX_LINKS; the rest
 * stays as written.  Returns the new text and the links in @links (a
 * full reference), or NULL when nothing was linked.
 */
static gchar *
resolve_links(
	LfOnlinePresence  *self,
	const gchar       *text,
	GVariant         **links
){
	GVariantBuilder found;
	GString *out;
	const gchar *from;
	const gchar *open;
	guint count;

	*links = NULL;
	if (self->link_resolver == NULL || strchr(text, '[') == NULL)
		return NULL;
	g_variant_builder_init(&found, G_VARIANT_TYPE("aa{sv}"));
	out = g_string_new(NULL);
	count = 0;
	from = text;
	while ((open = strchr(from, '[')) != NULL) {
		g_autofree gchar *words = NULL;
		g_autoptr(GVariant) link = NULL;
		const gchar *close;

		close = strchr(open + 1, ']');
		if (close == NULL)
			break;
		words = g_strndup(open + 1, (gsize)(close - open - 1));
		if (count < LF_ONLINE_CHAT_MAX_LINKS && words[0] != '\0' &&
		    !g_str_has_prefix(words, "item:"))
			/* transfer full; a floating one is taken as ours */
			link = self->link_resolver(words, self->link_data);
		if (link != NULL)
			link = g_variant_take_ref(link);
		if (link != NULL && g_variant_is_of_type(link, G_VARIANT_TYPE_VARDICT)) {
			count++;
			g_string_append_len(out, from, (gssize)(open - from));
			g_string_append_printf(out, "[item:%u]", count);
			/* the builder takes its own reference; ours goes with link */
			g_variant_builder_add_value(&found, link);
		} else {
			g_string_append_len(out, from, (gssize)(close + 1 - from));
		}
		from = close + 1;
	}
	g_string_append(out, from);
	if (count == 0) {
		g_variant_builder_clear(&found);
		g_string_free(out, TRUE);
		return NULL;
	}
	*links = g_variant_ref_sink(g_variant_builder_end(&found));
	return g_string_free(out, FALSE);
}

gboolean
lf_online_presence_send_chat_linked(
	LfOnlinePresence     *self,
	LfOnlineChatChannel   channel,
	const gchar          *target,
	const gchar          *text,
	GVariant             *links,
	GError              **error
){
	g_autofree gchar *trimmed = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);
	g_return_val_if_fail(links != NULL, FALSE);

	trimmed = g_strstrip(g_strdup(text != NULL ? text : ""));
	if (trimmed[0] == '\0' || !lf_online_text_is_clean(trimmed, LF_ONLINE_MAX_CHAT) ||
	    !g_variant_is_of_type(links, G_VARIANT_TYPE("aa{sv}")) || g_variant_n_children(links) == 0 ||
	    g_variant_n_children(links) > LF_ONLINE_CHAT_MAX_LINKS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
		            LF_TR("Link one to three items in one line of at most 512 bytes."));
		return FALSE;
	}
	if (!lf_online_chat_channel_is_sendable((gint)channel)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s", LF_TR("You cannot speak there."));
		return FALSE;
	}
	return send_request(self, LF_ONLINE_OPCODE_CHAT_LINKED,
	            g_variant_new("(yss@aa{sv})", (guint8)channel, target != NULL ? target : "", trimmed, links),
	            error);
}

gboolean
lf_online_presence_send_chat(
	LfOnlinePresence     *self,
	LfOnlineChatChannel   channel,
	const gchar          *target,
	const gchar          *text,
	GError              **error
){
	g_autofree gchar *trimmed = NULL;
	g_autofree gchar *linked = NULL;
	g_autoptr(GVariant) links = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);

	trimmed = g_strstrip(g_strdup(text != NULL ? text : ""));
	if (trimmed[0] == '\0' || !lf_online_text_is_clean(trimmed, LF_ONLINE_MAX_CHAT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
		            LF_TR("Say something (one line, at most 512 bytes)."));
		return FALSE;
	}
	if ((channel == LF_ONLINE_CHAT_WHISPER || channel == LF_ONLINE_CHAT_CUSTOM) &&
	    (target == NULL || target[0] == '\0')) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
		            channel == LF_ONLINE_CHAT_WHISPER ? LF_TR("Whisper to whom?")
		                                              : LF_TR("Which channel?"));
		return FALSE;
	}
	if (!lf_online_chat_channel_is_sendable((gint)channel)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s", LF_TR("You cannot speak there."));
		return FALSE;
	}
	/* the gaps unit (G4): "[an item carried]" travels as an item link */
	linked = resolve_links(self, trimmed, &links);
	if (linked != NULL)
		return lf_online_presence_send_chat_linked(self, channel, target, linked, links, error);
	return send_request(self, LF_ONLINE_OPCODE_CHAT,
	            g_variant_new("(yss)", (guint8)channel, target != NULL ? target : "", trimmed),
	            error);
}

gboolean
lf_online_presence_send_emote(
	LfOnlinePresence  *self,
	LfOnlineEmote      emote,
	const gchar       *target,
	GError           **error
){
	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);

	if (target != NULL && target[0] != '\0' && !lf_online_display_name_is_valid(target)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("%s is not a name."), target);
		return FALSE;
	}
	return send_request(self, LF_ONLINE_OPCODE_EMOTE,
	            g_variant_new("(ys)", (guint8)emote, target != NULL ? target : ""), error);
}

gboolean
lf_online_presence_send_roll(
	LfOnlinePresence  *self,
	guint              low,
	guint              high,
	GError           **error
){
	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);
	return send_request(self, LF_ONLINE_OPCODE_ROLL, g_variant_new("(uu)", (guint32)low, (guint32)high),
	            error);
}

gboolean
lf_online_presence_send_social(
	LfOnlinePresence      *self,
	LfOnlineSocialAction   action,
	const gchar           *target,
	const gchar           *text,
	GError               **error
){
	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);

	if (action == LF_ONLINE_SOCIAL_JOIN) {
		g_free(self->joining);
		self->joining = lf_online_channel_name_normalize(target);
	}
	return send_request(self, LF_ONLINE_OPCODE_SOCIAL,
	            g_variant_new("(yss)", (guint8)action, target != NULL ? target : "",
	                          text != NULL ? text : ""), error);
}

gboolean
lf_online_presence_send_moderate(
	LfOnlinePresence   *self,
	LfOnlineModAction   action,
	const gchar        *target,
	guint               minutes,
	const gchar        *text,
	GError            **error
){
	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);
	return send_request(self, LF_ONLINE_OPCODE_MODERATE,
	            g_variant_new("(ysus)", (guint8)action, target != NULL ? target : "",
	                          (guint32)minutes, text != NULL ? text : ""), error);
}

static void
send_look(LfOnlinePresence *self)
{
	if (!self->have_look || !online(self))
		return;
	lf_online_client_send(self->client, LF_ONLINE_OPCODE_APPEARANCE,
	                      g_variant_new("(yyy)", (guint8)self->race, (guint8)self->gender,
	                                    (guint8)self->variant));
}

/* M21 integration: the worn looks, when there are any and we are online */
static void
send_looks(LfOnlinePresence *self)
{
	if (self->looks == NULL || !online(self))
		return;
	lf_online_client_send(self->client, LF_ONLINE_OPCODE_LOOKS, g_variant_new("(@a(ss))", self->looks));
}

void
lf_online_presence_set_looks(
	LfOnlinePresence *self,
	GVariant         *looks
){
	g_autoptr(GVariant) sunk = NULL;
	g_autoptr(GVariant) wrapped = NULL;

	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));

	if (looks != NULL)
		sunk = g_variant_ref_sink(looks);
	if (sunk != NULL && !g_variant_is_of_type(sunk, G_VARIANT_TYPE("a(ss)")))
		return;
	/* what the wire would refuse is not sent at all */
	if (sunk != NULL) {
		wrapped = g_variant_ref_sink(g_variant_new("(@a(ss))", sunk));
		if (!lf_online_validate(LF_ONLINE_OPCODE_LOOKS, wrapped, NULL))
			return;
	}
	if ((sunk == NULL && self->looks == NULL) ||
	    (sunk != NULL && self->looks != NULL && g_variant_equal(sunk, self->looks)))
		return;
	g_clear_pointer(&self->looks, g_variant_unref);
	/* none: an empty list tells the others the worn looks are gone */
	if (sunk != NULL)
		self->looks = g_variant_ref(sunk);
	else
		self->looks = g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("(ss)"), NULL, 0));
	send_looks(self);
}

GVariant *
lf_online_presence_get_peer_looks(
	LfOnlinePresence *self,
	guint64           entity
){
	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), NULL);

	return (GVariant *)g_hash_table_lookup(self->peer_looks, &entity);
}

void
lf_online_presence_set_appearance(
	LfOnlinePresence *self,
	LfRace            race,
	LfMobileGender    gender,
	guint             variant
){
	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));

	if ((guint)race > LF_RACE_ARGONIAN)
		race = LF_RACE_NONE;
	if ((guint)gender > LF_MOBILE_GENDER_MALE)
		gender = LF_MOBILE_GENDER_UNSPECIFIED;
	variant = MIN(variant, 3u);
	if (self->have_look && self->race == race && self->gender == gender && self->variant == variant)
		return;
	self->have_look = TRUE;
	self->race = race;
	self->gender = gender;
	self->variant = variant;
	send_look(self);
}

/* ------------------------------------------------------------------ */
/* Commands                                                           */

typedef enum {
	CMD_CHANNEL,      /* arg: the channel */
	CMD_REPLY,
	CMD_CUSTOM,
	CMD_SOCIAL,       /* arg: the social action */
	CMD_EMOTE,        /* arg: the emote */
	CMD_ROLL,
	CMD_WHO,
	CMD_REPORT,
	CMD_MODERATE,     /* arg: the staff action */
	CMD_MUTE
} CommandKind;

static const struct {
	const gchar *name;
	CommandKind  kind;
	gint         arg;
} commands[] = {
	{ "s", CMD_CHANNEL, LF_ONLINE_CHAT_SAY },
	{ "say", CMD_CHANNEL, LF_ONLINE_CHAT_SAY },
	{ "y", CMD_CHANNEL, LF_ONLINE_CHAT_YELL },
	{ "yell", CMD_CHANNEL, LF_ONLINE_CHAT_YELL },
	{ "w", CMD_CHANNEL, LF_ONLINE_CHAT_WHISPER },
	{ "whisper", CMD_CHANNEL, LF_ONLINE_CHAT_WHISPER },
	{ "tell", CMD_CHANNEL, LF_ONLINE_CHAT_WHISPER },
	{ "r", CMD_REPLY, 0 },
	{ "reply", CMD_REPLY, 0 },
	{ "p", CMD_CHANNEL, LF_ONLINE_CHAT_PARTY },
	{ "party", CMD_CHANNEL, LF_ONLINE_CHAT_PARTY },
	{ "g", CMD_CHANNEL, LF_ONLINE_CHAT_REALM },
	{ "realm", CMD_CHANNEL, LF_ONLINE_CHAT_REALM },
	{ "trade", CMD_CHANNEL, LF_ONLINE_CHAT_TRADE },
	{ "region", CMD_CHANNEL, LF_ONLINE_CHAT_REGION },
	{ "c", CMD_CUSTOM, 0 },
	{ "join", CMD_SOCIAL, LF_ONLINE_SOCIAL_JOIN },
	{ "leave", CMD_SOCIAL, LF_ONLINE_SOCIAL_LEAVE },
	{ "friend", CMD_SOCIAL, LF_ONLINE_SOCIAL_FRIEND_REQUEST },
	{ "accept", CMD_SOCIAL, LF_ONLINE_SOCIAL_FRIEND_ACCEPT },
	{ "unfriend", CMD_SOCIAL, LF_ONLINE_SOCIAL_FRIEND_REMOVE },
	{ "ignore", CMD_SOCIAL, LF_ONLINE_SOCIAL_IGNORE },
	{ "unignore", CMD_SOCIAL, LF_ONLINE_SOCIAL_UNIGNORE },
	{ "who", CMD_WHO, 0 },
	{ "report", CMD_REPORT, 0 },
	{ "roll", CMD_ROLL, 0 },
	{ "kick", CMD_MODERATE, LF_ONLINE_MOD_KICK },
	{ "mute", CMD_MUTE, LF_ONLINE_MOD_MUTE },
	{ "unmute", CMD_MODERATE, LF_ONLINE_MOD_UNMUTE },
	{ "ban", CMD_MODERATE, LF_ONLINE_MOD_BAN },
	{ "unban", CMD_MODERATE, LF_ONLINE_MOD_UNBAN },
	{ "role", CMD_MODERATE, LF_ONLINE_MOD_ROLE },
	{ "announce", CMD_MODERATE, LF_ONLINE_MOD_ANNOUNCE },
	{ "reports", CMD_MODERATE, LF_ONLINE_MOD_REPORTS },
	{ "closereport", CMD_MODERATE, LF_ONLINE_MOD_CLOSE_REPORT }
};

/* the emotes are commands by their nicks */
static gint
emote_command(const gchar *name)
{
	gint value;

	if (!lf_enum_from_nick(LF_TYPE_ONLINE_EMOTE, name, &value) || value == LF_ONLINE_EMOTE_NONE)
		return -1;
	return value;
}

static gint
command_index(const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(commands); i++) {
		if (strcmp(commands[i].name, name) == 0)
			return (gint)i;
	}
	return -1;
}

gboolean
lf_online_presence_is_command(const gchar *command)
{
	g_autofree gchar *lower = NULL;

	if (command == NULL)
		return FALSE;
	lower = g_ascii_strdown(command[0] == '/' ? command + 1 : command, -1);
	return command_index(lower) >= 0 || emote_command(lower) >= 0;
}

gchar **
lf_online_presence_list_commands(void)
{
	GPtrArray *names;
	GEnumClass *emotes;
	guint i;

	names = g_ptr_array_new();
	for (i = 0; i < G_N_ELEMENTS(commands); i++)
		g_ptr_array_add(names, g_strdup(commands[i].name));
	emotes = (GEnumClass *)g_type_class_ref(LF_TYPE_ONLINE_EMOTE);
	for (i = 0; i < emotes->n_values; i++) {
		if (emotes->values[i].value != LF_ONLINE_EMOTE_NONE)
			g_ptr_array_add(names, g_strdup(emotes->values[i].value_nick));
	}
	g_type_class_unref(emotes);
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

/* @name is a prefix of @text ending at a space or the end, any case */
static gboolean
name_prefix(
	const gchar *text,
	const gchar *name,
	gsize       *length
){
	g_autofree gchar *head = NULL;
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	gsize len;

	len = strlen(name);
	if (len == 0 || strlen(text) < len || (text[len] != '\0' && text[len] != ' '))
		return FALSE;
	head = g_strndup(text, len);
	a = g_utf8_casefold(head, -1);
	b = g_utf8_casefold(name, -1);
	if (g_strcmp0(a, b) != 0)
		return FALSE;
	*length = len;
	return TRUE;
}

/*
 * split_target:
 * The target at the start of @argument and the rest: a quoted name, the
 * longest name of the roster or the friend list the argument starts
 * with (names may hold spaces), else the first word.
 */
static void
split_target(
	LfOnlinePresence  *self,
	const gchar       *argument,
	gchar            **target,
	gchar            **rest
){
	g_autofree gchar *line = NULL;
	GHashTableIter iter;
	gpointer value;
	const gchar *best;
	gsize best_len;
	gsize len;
	guint i;
	gchar *space;

	line = g_strstrip(g_strdup(argument != NULL ? argument : ""));
	*target = NULL;
	*rest = NULL;
	if (line[0] == '\0') {
		*target = g_strdup("");
		*rest = g_strdup("");
		return;
	}
	if (line[0] == '"') {
		gchar *end;

		end = strchr(line + 1, '"');
		if (end != NULL) {
			*target = g_strndup(line + 1, (gsize)(end - line - 1));
			*rest = g_strstrip(g_strdup(end + 1));
			return;
		}
	}
	best = NULL;
	best_len = 0;
	g_hash_table_iter_init(&iter, self->roster);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		const gchar *name;

		name = ((LfOnlineRosterEntry *)value)->display;
		if (name_prefix(line, name, &len) && len > best_len) {
			best = name;
			best_len = len;
		}
	}
	for (i = 0; i < self->friends->len; i++) {
		const gchar *name;

		name = ((LfOnlineFriend *)g_ptr_array_index(self->friends, i))->display;
		if (name_prefix(line, name, &len) && len > best_len) {
			best = name;
			best_len = len;
		}
	}
	if (best != NULL) {
		*target = g_strdup(best);
		*rest = g_strstrip(g_strdup(line + best_len));
		return;
	}
	space = strchr(line, ' ');
	if (space == NULL) {
		*target = g_strdup(line);
		*rest = g_strdup("");
		return;
	}
	*target = g_strndup(line, (gsize)(space - line));
	*rest = g_strstrip(g_strdup(space + 1));
}

static gboolean
usage(
	GError      **error,
	const gchar  *text
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s", text);
	return FALSE;
}

/* /who [filter]: the roster into the chat log */
static gboolean
run_who(
	LfOnlinePresence *self,
	const gchar      *filter
){
	g_autoptr(GPtrArray) roster = NULL;
	g_autofree gchar *wanted = NULL;
	GString *text;
	guint shown;
	guint i;

	roster = lf_online_presence_get_roster(self);
	wanted = filter != NULL && filter[0] != '\0' ? g_utf8_casefold(filter, -1) : NULL;
	text = g_string_new(NULL);
	shown = 0;
	for (i = 0; i < roster->len; i++) {
		LfOnlineRosterEntry *entry;
		g_autofree gchar *folded = NULL;

		entry = (LfOnlineRosterEntry *)g_ptr_array_index(roster, i);
		folded = g_utf8_casefold(entry->display, -1);
		if (wanted != NULL && strstr(folded, wanted) == NULL)
			continue;
		g_string_append(text, shown == 0 ? "" : ", ");
		g_string_append(text, entry->display);
		shown++;
	}
	{
		g_autofree gchar *line = NULL;
		g_autofree gchar *names = g_string_free(text, FALSE);

		line = g_strdup_printf(LF_TR("%u online: %s"), shown, names);
		lf_online_presence_add_system_line(self, line);
	}
	return TRUE;
}

gboolean
lf_online_presence_run_command(
	LfOnlinePresence  *self,
	const gchar       *command,
	const gchar       *argument,
	GError           **error
){
	g_autofree gchar *lower = NULL;
	g_autofree gchar *text = NULL;
	gint index;
	gint emote;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);
	g_return_val_if_fail(command != NULL, FALSE);

	lower = g_ascii_strdown(command[0] == '/' ? command + 1 : command, -1);
	text = g_strstrip(g_strdup(argument != NULL ? argument : ""));
	index = command_index(lower);
	emote = index < 0 ? emote_command(lower) : -1;
	if (index < 0 && emote < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/%s is not a chat command", lower);
		return FALSE;
	}

	if (emote >= 0) {
		g_autofree gchar *target = NULL;
		g_autofree gchar *rest = NULL;

		split_target(self, text, &target, &rest);
		return lf_online_presence_send_emote(self, (LfOnlineEmote)emote, target, error);
	}

	switch (commands[index].kind) {
	case CMD_CHANNEL: {
		LfOnlineChatChannel channel;

		channel = (LfOnlineChatChannel)commands[index].arg;
		if (channel == LF_ONLINE_CHAT_WHISPER) {
			g_autofree gchar *target = NULL;
			g_autofree gchar *rest = NULL;

			split_target(self, text, &target, &rest);
			if (target[0] == '\0')
				return usage(error, LF_TR("/w NAME TEXT"));
			return lf_online_presence_send_chat(self, channel, target, rest, error);
		}
		/* a channel command alone switches where plain lines go */
		if (text[0] == '\0') {
			lf_online_presence_set_channel(self, channel, NULL);
			return TRUE;
		}
		return lf_online_presence_send_chat(self, channel, NULL, text, error);
	}
	case CMD_REPLY:
		if (self->reply == NULL)
			return usage(error, LF_TR("Nobody has whispered to you yet."));
		return lf_online_presence_send_chat(self, LF_ONLINE_CHAT_WHISPER, self->reply, text, error);
	case CMD_CUSTOM: {
		g_autofree gchar *name = NULL;
		gchar *space;

		space = strchr(text, ' ');
		name = space != NULL ? g_strndup(text, (gsize)(space - text)) : g_strdup(text);
		if (name[0] == '\0')
			return usage(error, LF_TR("/c CHANNEL TEXT"));
		if (space == NULL) {
			lf_online_presence_set_channel(self, LF_ONLINE_CHAT_CUSTOM, name);
			return TRUE;
		}
		return lf_online_presence_send_chat(self, LF_ONLINE_CHAT_CUSTOM, name, space + 1, error);
	}
	case CMD_SOCIAL: {
		g_autofree gchar *target = NULL;
		g_autofree gchar *rest = NULL;

		split_target(self, text, &target, &rest);
		if (target[0] == '\0')
			return usage(error, LF_TR("Name a player or a channel."));
		return lf_online_presence_send_social(self, (LfOnlineSocialAction)commands[index].arg,
		                                      target, NULL, error);
	}
	case CMD_REPORT: {
		g_autofree gchar *target = NULL;
		g_autofree gchar *rest = NULL;

		split_target(self, text, &target, &rest);
		if (target[0] == '\0' || rest[0] == '\0')
			return usage(error, LF_TR("/report NAME REASON"));
		return lf_online_presence_send_social(self, LF_ONLINE_SOCIAL_REPORT, target, rest, error);
	}
	case CMD_ROLL: {
		guint low;
		guint high;

		if (!lf_online_roll_parse(text, &low, &high))
			return usage(error, LF_TR("/roll, /roll N or /roll N-M (at most 1000000)"));
		return lf_online_presence_send_roll(self, low, high, error);
	}
	case CMD_WHO:
		if (!online(self))
			return not_online(error);
		return run_who(self, text);
	case CMD_MUTE: {
		g_autofree gchar *target = NULL;
		g_autofree gchar *rest = NULL;
		g_autofree gchar *count = NULL;
		const gchar *reason;
		guint64 minutes;
		gchar *space;

		split_target(self, text, &target, &rest);
		space = strchr(rest, ' ');
		count = space != NULL ? g_strndup(rest, (gsize)(space - rest)) : g_strdup(rest);
		reason = space != NULL ? space + 1 : "";
		if (target[0] == '\0' ||
		    !g_ascii_string_to_unsigned(count, 10, 1, 5256000, &minutes, NULL))
			return usage(error, LF_TR("/mute NAME MINUTES [REASON]"));
		return lf_online_presence_send_moderate(self, LF_ONLINE_MOD_MUTE, target, (guint)minutes,
		                                        reason, error);
	}
	case CMD_MODERATE:
	default: {
		LfOnlineModAction action;
		g_autofree gchar *target = NULL;
		g_autofree gchar *rest = NULL;

		action = (LfOnlineModAction)commands[index].arg;
		if (action == LF_ONLINE_MOD_ANNOUNCE || action == LF_ONLINE_MOD_REPORTS)
			return lf_online_presence_send_moderate(self, action, "", 0, text, error);
		split_target(self, text, &target, &rest);
		if (target[0] == '\0')
			return usage(error, LF_TR("Name a player."));
		return lf_online_presence_send_moderate(self, action, target, 0, rest, error);
	}
	}
}

gboolean
lf_online_presence_execute(
	LfOnlinePresence  *self,
	const gchar       *line,
	GError           **error
){
	g_autofree gchar *trimmed = NULL;
	g_autofree gchar *command = NULL;
	const gchar *space;

	g_return_val_if_fail(LF_IS_ONLINE_PRESENCE(self), FALSE);
	g_return_val_if_fail(line != NULL, FALSE);

	trimmed = g_strstrip(g_strdup(line));
	if (trimmed[0] != '/')
		return lf_online_presence_send_chat(self, self->channel, self->channel_name, trimmed, error);
	space = strchr(trimmed, ' ');
	command = space != NULL ? g_strndup(trimmed + 1, (gsize)(space - trimmed - 1))
	                        : g_strdup(trimmed + 1);
	return lf_online_presence_run_command(self, command, space != NULL ? space + 1 : "", error);
}

/* ------------------------------------------------------------------ */
/* Inbound                                                            */

gboolean
lf_online_presence_handles(guint opcode)
{
	return (opcode >= LF_ONLINE_OPCODE_CHAT_LINE && opcode <= LF_ONLINE_OPCODE_SOCIAL_EVENT) ||
	       opcode == LF_ONLINE_OPCODE_PEER_LOOKS || opcode == LF_ONLINE_OPCODE_CHAT_LINKED_LINE;
}

static const gchar *
own_name(LfOnlinePresence *self)
{
	return self->client != NULL ? lf_online_client_get_display_name(self->client) : NULL;
}

static void
put_entry(
	LfOnlinePresence *self,
	GVariant         *value
){
	LfOnlineRosterEntry *entry;

	entry = roster_entry_new(value);
	g_hash_table_replace(self->roster, g_utf8_casefold(entry->display, -1), entry);
}

static void
handle_chat_line(
	LfOnlinePresence *self,
	GVariant         *payload,
	GVariant         *links
){
	g_autoptr(LfOnlineChatLine) line = NULL;
	guint8 channel;
	const gchar *sender;
	const gchar *target;
	const gchar *text;
	const gchar *me;
	gint64 time;
	guint64 entity;
	gboolean outgoing;

	g_variant_get(payload, "(y&s&s&sxt)", &channel, &sender, &target, &text, &time, &entity);
	me = own_name(self);
	if (channel == LF_ONLINE_CHAT_WHISPER)
		outgoing = g_strcmp0(target, me) != 0;
	else
		outgoing = (entity != 0 && self->client != NULL &&
		            entity == lf_online_client_get_entity_id(self->client)) ||
		           g_strcmp0(sender, me) == 0;
	if (channel == LF_ONLINE_CHAT_WHISPER && !outgoing) {
		g_free(self->reply);
		self->reply = g_strdup(sender);
	}
	line = lf_online_chat_line_new((LfOnlineChatChannel)channel, sender, target, text, time, entity,
	                               outgoing);
	lf_online_chat_line_set_links(line, links);
	lf_online_presence_add_line(self, line);
}

static void
handle_social_event(
	LfOnlinePresence *self,
	GVariant         *payload
){
	g_autofree gchar *line = NULL;
	guint8 kind;
	const gchar *name;
	const gchar *text;

	g_variant_get(payload, "(y&s&s)", &kind, &name, &text);
	switch ((LfOnlineSocialEvent)kind) {
	case LF_ONLINE_SOCIAL_EVENT_FRIEND_REQUEST:
		line = g_strdup_printf(LF_TR("%s wants to be your friend (/accept %s)."), name, name);
		break;
	case LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED:
		line = g_strdup_printf(LF_TR("%s is now your friend."), name);
		break;
	case LF_ONLINE_SOCIAL_EVENT_FRIEND_REMOVED:
		line = g_strdup_printf(LF_TR("%s is no longer on your friend list."), name);
		break;
	case LF_ONLINE_SOCIAL_EVENT_FRIEND_ONLINE:
		line = g_strdup_printf(LF_TR("%s is online."), name);
		break;
	case LF_ONLINE_SOCIAL_EVENT_FRIEND_OFFLINE:
		line = g_strdup_printf(LF_TR("%s went offline."), name);
		break;
	case LF_ONLINE_SOCIAL_EVENT_MUTED:
		self->muted = TRUE;
		line = g_strdup(text);
		break;
	case LF_ONLINE_SOCIAL_EVENT_UNMUTED:
		self->muted = FALSE;
		line = g_strdup(text);
		break;
	case LF_ONLINE_SOCIAL_EVENT_CHANNEL_JOINED:
		g_hash_table_add(self->channels, g_strdup(text));
		/* the channels of a log-in come without a line; a /join gets one */
		if (g_strcmp0(self->joining, text) == 0) {
			line = g_strdup_printf(LF_TR("You joined %s."), text);
			g_clear_pointer(&self->joining, g_free);
		}
		break;
	case LF_ONLINE_SOCIAL_EVENT_CHANNEL_LEFT:
		g_hash_table_remove(self->channels, text);
		if (self->channel == LF_ONLINE_CHAT_CUSTOM && g_strcmp0(self->channel_name, text) == 0)
			lf_online_presence_set_channel(self, LF_ONLINE_CHAT_SAY, NULL);
		line = g_strdup_printf(LF_TR("You left %s."), text);
		break;
	case LF_ONLINE_SOCIAL_EVENT_REFUSED:
	default:
		line = g_strdup(text);
		break;
	}
	if (line != NULL && line[0] != '\0')
		lf_online_presence_add_system_line(self, line);
	g_signal_emit(self, signals[SIGNAL_SOCIAL_EVENT], 0, (gint)kind, name, text);
}

void
lf_online_presence_handle(
	LfOnlinePresence *self,
	guint             opcode,
	GVariant         *payload
){
	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));
	g_return_if_fail(payload != NULL);

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_CHAT_LINE:
		handle_chat_line(self, payload, NULL);
		break;
	/* the gaps unit (G4): a line with item links */
	case LF_ONLINE_OPCODE_CHAT_LINKED_LINE: {
		g_autoptr(GVariant) line = NULL;
		g_autoptr(GVariant) links = NULL;
		guint8 channel;
		const gchar *sender;
		const gchar *target;
		const gchar *text;
		gint64 time;
		guint64 entity;

		g_variant_get(payload, "(y&s&s&sxt@aa{sv})", &channel, &sender, &target, &text, &time, &entity, &links);
		line = g_variant_ref_sink(g_variant_new("(ysssxt)", channel, sender, target, text, time, entity));
		handle_chat_line(self, line, links);
		break;
	}
	case LF_ONLINE_OPCODE_EMOTE_SHOWN: {
		g_autoptr(LfOnlineChatLine) line = NULL;
		g_autofree gchar *text = NULL;
		guint64 entity;
		const gchar *actor;
		guint8 emote;
		const gchar *target;

		g_variant_get(payload, "(t&sy&s)", &entity, &actor, &emote, &target);
		text = lf_online_emote_describe((LfOnlineEmote)emote, actor, target);
		line = lf_online_chat_line_new(LF_ONLINE_CHAT_SYSTEM, actor, target, text,
		                               g_get_real_time() / G_USEC_PER_SEC, entity,
		                               g_strcmp0(actor, own_name(self)) == 0);
		lf_online_presence_add_line(self, line);
		g_signal_emit(self, signals[SIGNAL_EMOTE], 0, entity, (gint)emote);
		break;
	}
	case LF_ONLINE_OPCODE_ROLL_RESULT: {
		g_autoptr(LfOnlineChatLine) line = NULL;
		g_autofree gchar *text = NULL;
		guint64 entity;
		const gchar *actor;
		guint32 low;
		guint32 high;
		guint32 result;

		g_variant_get(payload, "(t&suuu)", &entity, &actor, &low, &high, &result);
		text = g_strdup_printf(LF_TR("%s rolls %u (%u-%u)."), actor, result, low, high);
		line = lf_online_chat_line_new(LF_ONLINE_CHAT_SYSTEM, actor, "", text,
		                               g_get_real_time() / G_USEC_PER_SEC, entity,
		                               g_strcmp0(actor, own_name(self)) == 0);
		lf_online_presence_add_line(self, line);
		g_signal_emit(self, signals[SIGNAL_ROLL], 0, entity, actor, low, high, result);
		break;
	}
	case LF_ONLINE_OPCODE_ROSTER: {
		g_autoptr(GVariant) entries = NULL;
		gsize i;
		gsize n;

		g_hash_table_remove_all(self->roster);
		entries = g_variant_get_child_value(payload, 0);
		n = g_variant_n_children(entries);
		for (i = 0; i < n; i++) {
			g_autoptr(GVariant) entry = g_variant_get_child_value(entries, i);

			put_entry(self, entry);
		}
		g_signal_emit(self, signals[SIGNAL_ROSTER_CHANGED], 0);
		break;
	}
	case LF_ONLINE_OPCODE_PRESENCE: {
		g_autoptr(GVariant) entry = NULL;
		guint8 kind;

		g_variant_get_child(payload, 0, "y", &kind);
		entry = g_variant_get_child_value(payload, 1);
		if (kind == LF_ONLINE_PRESENCE_LEFT) {
			const gchar *display;
			g_autofree gchar *key = NULL;

			g_variant_get_child(entry, 0, "&s", &display);
			key = g_utf8_casefold(display, -1);
			g_hash_table_remove(self->roster, key);
		} else {
			put_entry(self, entry);
		}
		g_signal_emit(self, signals[SIGNAL_ROSTER_CHANGED], 0);
		break;
	}
	case LF_ONLINE_OPCODE_FRIENDS: {
		g_autoptr(GVariant) entries = NULL;
		GVariantIter iter;
		const gchar *display;
		guint8 state;
		const gchar *room;
		gboolean is_online;

		g_ptr_array_set_size(self->friends, 0);
		entries = g_variant_get_child_value(payload, 0);
		g_variant_iter_init(&iter, entries);
		while (g_variant_iter_next(&iter, "(&sy&sb)", &display, &state, &room, &is_online)) {
			LfOnlineFriend *friend;

			friend = g_new0(LfOnlineFriend, 1);
			friend->refs = 1;
			friend->display = g_strdup(display);
			friend->state = (LfOnlineFriendState)state;
			friend->room = g_strdup(room);
			friend->online = is_online;
			g_ptr_array_add(self->friends, friend);
		}
		g_signal_emit(self, signals[SIGNAL_FRIENDS_CHANGED], 0);
		break;
	}
	case LF_ONLINE_OPCODE_SOCIAL_EVENT:
		handle_social_event(self, payload);
		break;
	/* M21 integration: another player's worn looks */
	case LF_ONLINE_OPCODE_PEER_LOOKS: {
		guint64 entity;
		GVariant *looks;

		g_variant_get(payload, "(t@a(ss))", &entity, &looks);
		g_hash_table_replace(self->peer_looks, g_memdup2(&entity, sizeof(entity)), looks);
		break;
	}
	case LF_ONLINE_OPCODE_HELLO:
	case LF_ONLINE_OPCODE_INPUT:
	case LF_ONLINE_OPCODE_ENTER:
	case LF_ONLINE_OPCODE_ACK:
	case LF_ONLINE_OPCODE_PING:
	case LF_ONLINE_OPCODE_BYE:
	case LF_ONLINE_OPCODE_APPEARANCE:
	case LF_ONLINE_OPCODE_CHAT:
	case LF_ONLINE_OPCODE_EMOTE:
	case LF_ONLINE_OPCODE_ROLL:
	case LF_ONLINE_OPCODE_SOCIAL:
	case LF_ONLINE_OPCODE_MODERATE:
	case LF_ONLINE_OPCODE_WELCOME:
	case LF_ONLINE_OPCODE_REFUSE:
	case LF_ONLINE_OPCODE_STATE:
	case LF_ONLINE_OPCODE_PONG:
	case LF_ONLINE_OPCODE_NOTICE:
	default:
		break;
	}
}

void
lf_online_presence_reset(LfOnlinePresence *self)
{
	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));

	g_hash_table_remove_all(self->roster);
	g_ptr_array_set_size(self->friends, 0);
	g_hash_table_remove_all(self->channels);
	g_hash_table_remove_all(self->peer_looks);
	g_clear_pointer(&self->reply, g_free);
	g_clear_pointer(&self->joining, g_free);
	self->muted = FALSE;
	g_signal_emit(self, signals[SIGNAL_ROSTER_CHANGED], 0);
	g_signal_emit(self, signals[SIGNAL_FRIENDS_CHANGED], 0);
}

void
lf_online_presence_welcomed(LfOnlinePresence *self)
{
	g_return_if_fail(LF_IS_ONLINE_PRESENCE(self));
	send_look(self);
	send_looks(self);
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_online_presence_dispose(GObject *object)
{
	LfOnlinePresence *self;

	self = LF_ONLINE_PRESENCE(object);
	if (self->client != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
		self->client = NULL;
	}
	if (self->link_notify != NULL)
		self->link_notify(self->link_data);
	self->link_resolver = NULL;
	self->link_notify = NULL;
	self->link_data = NULL;
	G_OBJECT_CLASS(lf_online_presence_parent_class)->dispose(object);
}

static void
lf_online_presence_finalize(GObject *object)
{
	LfOnlinePresence *self;

	self = LF_ONLINE_PRESENCE(object);
	g_queue_free_full(self->lines, (GDestroyNotify)lf_online_chat_line_unref);
	g_clear_pointer(&self->roster, g_hash_table_unref);
	g_clear_pointer(&self->friends, g_ptr_array_unref);
	g_clear_pointer(&self->channels, g_hash_table_unref);
	g_clear_pointer(&self->peer_looks, g_hash_table_unref);
	g_clear_pointer(&self->looks, g_variant_unref);
	g_free(self->reply);
	g_free(self->joining);
	g_free(self->channel_name);
	G_OBJECT_CLASS(lf_online_presence_parent_class)->finalize(object);
}

static void
lf_online_presence_class_init(LfOnlinePresenceClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_presence_dispose;
	object_class->finalize = lf_online_presence_finalize;

	/* LfOnlinePresence::chat-line (LfOnlineChatLine): a line reached the log */
	signals[SIGNAL_CHAT_LINE] = g_signal_new("chat-line", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ONLINE_CHAT_LINE);
	/* LfOnlinePresence::roster-changed */
	signals[SIGNAL_ROSTER_CHANGED] = g_signal_new("roster-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/* LfOnlinePresence::friends-changed */
	signals[SIGNAL_FRIENDS_CHANGED] = g_signal_new("friends-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/* LfOnlinePresence::social-event (gint LfOnlineSocialEvent, name, text) */
	signals[SIGNAL_SOCIAL_EVENT] = g_signal_new("social-event", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_INT, G_TYPE_STRING,
		G_TYPE_STRING);
	/* LfOnlinePresence::emote (guint64 entity, gint LfOnlineEmote) */
	signals[SIGNAL_EMOTE] = g_signal_new("emote", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT64, G_TYPE_INT);
	/* LfOnlinePresence::roll (guint64 entity, name, guint low, guint high, guint result) */
	signals[SIGNAL_ROLL] = g_signal_new("roll", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_UINT64, G_TYPE_STRING,
		G_TYPE_UINT, G_TYPE_UINT, G_TYPE_UINT);
}

static void
lf_online_presence_init(LfOnlinePresence *self)
{
	self->lines = g_queue_new();
	self->roster = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)lf_online_roster_entry_unref);
	self->friends = g_ptr_array_new_with_free_func((GDestroyNotify)lf_online_friend_unref);
	self->channels = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->peer_looks = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
	                                         (GDestroyNotify)g_variant_unref);
	self->channel = LF_ONLINE_CHAT_SAY;
}

/* the realm's answer to a slash command (U16.5's command-result): a
 * system line of the chat log, where a command typed in the chat window
 * shows its answer (the M16 integration) */
static void
on_command_result(
	LfOnlineClient *client,
	guint64         request,
	gboolean        ok,
	const gchar    *text,
	gpointer        user_data
){
	(void)client;
	(void)request;
	(void)ok;
	if (text != NULL && text[0] != '\0')
		lf_online_presence_add_system_line(LF_ONLINE_PRESENCE(user_data), text);
}

LfOnlinePresence *
lf_online_presence_new(LfOnlineClient *client)
{
	LfOnlinePresence *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = (LfOnlinePresence *)g_object_new(LF_TYPE_ONLINE_PRESENCE, NULL);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	/* the client owns the presence: the handler goes with the presence */
	g_signal_connect_object(client, "command-result", G_CALLBACK(on_command_result), self,
	                        (GConnectFlags)0);
	return self;
}
