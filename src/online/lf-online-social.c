/*
 * lf-online-social.c - the vocabulary of online presence
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  Enums, the clean-text check, channel names, the
 * player body's flags and the emotes' words.  Our own strings only.
 */

#include "librefall.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfOnlineChatChannel, lf_online_chat_channel,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_SAY, "say"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_YELL, "yell"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_WHISPER, "whisper"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_PARTY, "party"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_REALM, "realm"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_TRADE, "trade"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_CUSTOM, "custom"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_SYSTEM, "system"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_CHAT_REGION, "region"))

/* every channel a player speaks on (the system one is the client's own) */
gboolean
lf_online_chat_channel_is_sendable(gint channel)
{
	return channel >= (gint)LF_ONLINE_CHAT_SAY && channel <= (gint)LF_ONLINE_CHAT_REGION &&
	       channel != (gint)LF_ONLINE_CHAT_SYSTEM;
}

G_DEFINE_ENUM_TYPE(LfOnlineEmote, lf_online_emote,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_WAVE, "wave"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_BOW, "bow"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_DANCE, "dance"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_CHEER, "cheer"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_LAUGH, "laugh"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_POINT, "point"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_SALUTE, "salute"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_KNEEL, "kneel"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_SIT, "sit"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_CRY, "cry"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_SHRUG, "shrug"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_CLAP, "clap"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_THANK, "thank"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_EMOTE_FLEX, "flex"))

G_DEFINE_ENUM_TYPE(LfOnlineRole, lf_online_role,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ROLE_PLAYER, "player"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ROLE_MODERATOR, "moderator"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ROLE_ADMIN, "admin"))

G_DEFINE_ENUM_TYPE(LfOnlineSocialAction, lf_online_social_action,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_FRIEND_REQUEST, "friend-request"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_FRIEND_ACCEPT, "friend-accept"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_FRIEND_REMOVE, "friend-remove"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_IGNORE, "ignore"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_UNIGNORE, "unignore"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_JOIN, "join"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_LEAVE, "leave"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_REPORT, "report"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_ROSTER, "roster"))

G_DEFINE_ENUM_TYPE(LfOnlineModAction, lf_online_mod_action,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_KICK, "kick"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_MUTE, "mute"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_UNMUTE, "unmute"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_BAN, "ban"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_UNBAN, "unban"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_ROLE, "role"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_ANNOUNCE, "announce"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_REPORTS, "reports"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MOD_CLOSE_REPORT, "close-report"))

G_DEFINE_ENUM_TYPE(LfOnlinePresenceKind, lf_online_presence_kind,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_PRESENCE_JOINED, "joined"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_PRESENCE_LEFT, "left"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_PRESENCE_CHANGED, "changed"))

G_DEFINE_ENUM_TYPE(LfOnlineFriendState, lf_online_friend_state,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_FRIEND_OUTGOING, "outgoing"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_FRIEND_INCOMING, "incoming"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_FRIEND_FRIEND, "friend"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_FRIEND_IGNORED, "ignored"))

G_DEFINE_ENUM_TYPE(LfOnlineSocialEvent, lf_online_social_event,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_FRIEND_REQUEST, "friend-request"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED, "friend-added"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_FRIEND_REMOVED, "friend-removed"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_FRIEND_ONLINE, "friend-online"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_FRIEND_OFFLINE, "friend-offline"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_MUTED, "muted"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_UNMUTED, "unmuted"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_CHANNEL_JOINED, "channel-joined"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_CHANNEL_LEFT, "channel-left"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SOCIAL_EVENT_REFUSED, "refused"))

G_DEFINE_FLAGS_TYPE(LfOnlineRosterFlags, lf_online_roster_flags,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ROSTER_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ROSTER_GUEST, "guest"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ROSTER_FRIEND, "friend"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ROSTER_SAME_ROOM, "same-room"))

gboolean
lf_online_text_is_clean(
	const gchar *text,
	gsize        max_bytes
){
	const gchar *p;

	if (text == NULL || strlen(text) > max_bytes || !g_utf8_validate(text, -1, NULL))
		return FALSE;
	for (p = text; *p != '\0'; p = g_utf8_next_char(p)) {
		gunichar c;
		GUnicodeType type;

		c = g_utf8_get_char(p);
		type = g_unichar_type(c);
		/* controls (line breaks, escapes), format characters (bidi
		 * overrides, zero-width joiners), separators other than space,
		 * unassigned and private code points */
		if (type == G_UNICODE_CONTROL || type == G_UNICODE_FORMAT ||
		    type == G_UNICODE_UNASSIGNED || type == G_UNICODE_PRIVATE_USE ||
		    type == G_UNICODE_SURROGATE || type == G_UNICODE_LINE_SEPARATOR ||
		    type == G_UNICODE_PARAGRAPH_SEPARATOR)
			return FALSE;
	}
	return TRUE;
}

gchar *
lf_online_channel_name_normalize(const gchar *name)
{
	gsize len;
	gsize i;

	if (name == NULL)
		return NULL;
	len = strlen(name);
	if (len == 0 || len > LF_ONLINE_MAX_CHANNEL_NAME)
		return NULL;
	for (i = 0; i < len; i++) {
		if (!g_ascii_isalnum(name[i]) && name[i] != '-' && name[i] != '_')
			return NULL;
	}
	return g_ascii_strdown(name, -1);
}

guint32
lf_online_player_flags_pack(
	LfRace          race,
	LfMobileGender  gender,
	guint           variant,
	LfOnlineEmote   emote,
	guint           party_slot,
	LfOnlineRole    role,
	gboolean        guest
){
	guint32 flags;

	if ((guint)race > LF_RACE_ARGONIAN)
		race = LF_RACE_NONE;
	if ((guint)gender > LF_MOBILE_GENDER_MALE)
		gender = LF_MOBILE_GENDER_UNSPECIFIED;
	if ((guint)emote > LF_ONLINE_EMOTE_LAST)
		emote = LF_ONLINE_EMOTE_NONE;
	if ((guint)role > LF_ONLINE_ROLE_ADMIN)
		role = LF_ONLINE_ROLE_PLAYER;

	flags = (guint32)race & 0x0fu;
	flags |= ((guint32)gender & 0x03u) << 4;
	flags |= ((guint32)MIN(variant, 3u) & 0x03u) << 6;
	flags |= ((guint32)emote & 0xffu) << 8;
	flags |= ((guint32)MIN(party_slot, 255u) & 0xffu) << 16;
	flags |= ((guint32)role & 0x03u) << 24;
	if (guest)
		flags |= 1u << 26;
	return flags;
}

gboolean
lf_online_player_flags_unpack(
	guint32          flags,
	LfRace          *race,
	LfMobileGender  *gender,
	guint           *variant,
	LfOnlineEmote   *emote,
	guint           *party_slot,
	LfOnlineRole    *role,
	gboolean        *guest
){
	guint value;

	value = flags & 0x0fu;
	if (race != NULL)
		*race = value <= LF_RACE_ARGONIAN ? (LfRace)value : LF_RACE_NONE;
	value = (flags >> 4) & 0x03u;
	if (gender != NULL)
		*gender = value <= LF_MOBILE_GENDER_MALE ? (LfMobileGender)value
		                                         : LF_MOBILE_GENDER_UNSPECIFIED;
	if (variant != NULL)
		*variant = (flags >> 6) & 0x03u;
	value = (flags >> 8) & 0xffu;
	if (emote != NULL)
		*emote = value <= LF_ONLINE_EMOTE_LAST ? (LfOnlineEmote)value : LF_ONLINE_EMOTE_NONE;
	if (party_slot != NULL)
		*party_slot = (flags >> 16) & 0xffu;
	value = (flags >> 24) & 0x03u;
	if (role != NULL)
		*role = value <= LF_ONLINE_ROLE_ADMIN ? (LfOnlineRole)value : LF_ONLINE_ROLE_PLAYER;
	if (guest != NULL)
		*guest = (flags & (1u << 26)) != 0;
	/* bit 27 is LF_ONLINE_PLAYER_FLAG_BOT (M17 U17.3) */
	return (flags & 0xf0000000u) == 0;
}

/* the emotes' words: alone, and at someone (our own phrasing) */
static const struct {
	const gchar *alone;
	const gchar *at;
} emote_words[] = {
	{ NULL, NULL },
	{ LF_N("%s waves."), LF_N("%s waves at %s.") },
	{ LF_N("%s bows."), LF_N("%s bows to %s.") },
	{ LF_N("%s dances."), LF_N("%s dances with %s.") },
	{ LF_N("%s cheers."), LF_N("%s cheers for %s.") },
	{ LF_N("%s laughs."), LF_N("%s laughs at %s.") },
	{ LF_N("%s points ahead."), LF_N("%s points at %s.") },
	{ LF_N("%s salutes."), LF_N("%s salutes %s.") },
	{ LF_N("%s kneels."), LF_N("%s kneels before %s.") },
	{ LF_N("%s sits down."), LF_N("%s sits down by %s.") },
	{ LF_N("%s weeps."), LF_N("%s weeps on %s's shoulder.") },
	{ LF_N("%s shrugs."), LF_N("%s shrugs at %s.") },
	{ LF_N("%s claps."), LF_N("%s applauds %s.") },
	{ LF_N("%s gives thanks."), LF_N("%s thanks %s.") },
	{ LF_N("%s flexes."), LF_N("%s flexes at %s.") }
};

/* @pattern with its first "%s" replaced by @a and the second by @b (no
 * printf: the patterns come from a table and from translations) */
static gchar *
fill(
	const gchar *pattern,
	const gchar *a,
	const gchar *b
){
	GString *out;
	const gchar *p;
	guint used;

	out = g_string_new(NULL);
	used = 0;
	for (p = pattern; *p != '\0'; p++) {
		if (p[0] == '%' && p[1] == 's' && used < 2) {
			g_string_append(out, used == 0 ? a : b);
			used++;
			p++;
		} else {
			g_string_append_c(out, *p);
		}
	}
	return g_string_free(out, FALSE);
}

gchar *
lf_online_emote_describe(
	LfOnlineEmote  emote,
	const gchar   *actor,
	const gchar   *target
){
	const gchar *who;

	G_STATIC_ASSERT(G_N_ELEMENTS(emote_words) == LF_ONLINE_EMOTE_LAST + 1);

	who = actor != NULL ? actor : "?";
	if ((guint)emote == 0 || (guint)emote > LF_ONLINE_EMOTE_LAST)
		return fill(LF_TR("%s does nothing."), who, "");
	if (target != NULL && target[0] != '\0')
		return fill(lf_tr(emote_words[emote].at), who, target);
	return fill(lf_tr(emote_words[emote].alone), who, "");
}

gboolean
lf_online_roll_parse(
	const gchar *text,
	guint       *low,
	guint       *high
){
	g_auto(GStrv) parts = NULL;
	g_autofree gchar *trimmed = NULL;
	guint64 a;
	guint64 b;

	g_return_val_if_fail(low != NULL && high != NULL, FALSE);

	trimmed = g_strstrip(g_strdup(text != NULL ? text : ""));
	if (trimmed[0] == '\0') {
		*low = 1;
		*high = 100;
		return TRUE;
	}
	parts = g_strsplit(trimmed, "-", 3);
	if (g_strv_length(parts) == 1) {
		if (!g_ascii_string_to_unsigned(parts[0], 10, 1, 1000000, &b, NULL))
			return FALSE;
		*low = 1;
		*high = (guint)b;
		return TRUE;
	}
	if (g_strv_length(parts) != 2 ||
	    !g_ascii_string_to_unsigned(g_strstrip(parts[0]), 10, 0, 1000000, &a, NULL) ||
	    !g_ascii_string_to_unsigned(g_strstrip(parts[1]), 10, 0, 1000000, &b, NULL) || a > b)
		return FALSE;
	*low = (guint)a;
	*high = (guint)b;
	return TRUE;
}
