/*
 * lf-online-protocol.c - librefall's online wire protocol
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  The framing is libregnum's (lrg_mmo_protocol_*: a
 * bounded header with opcode and sequence, optional zlib with a bomb
 * guard); this file adds the per-opcode payload types, the size limits
 * and the content checks.  Every inbound message passes
 * lf_online_decode() before anything reads a field of it.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>
#include <libregnum.h>

G_DEFINE_ENUM_TYPE(LfOnlineOpcode, lf_online_opcode,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_HELLO, "hello"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_INPUT, "input"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_ENTER, "enter"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_ACK, "ack"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PING, "ping"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_BYE, "bye"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_WELCOME, "welcome"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_REFUSE, "refuse"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_STATE, "state"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PONG, "pong"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_NOTICE, "notice"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_APPEARANCE, "appearance"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CHAT, "chat"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_EMOTE, "emote"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_ROLL, "roll"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_SOCIAL, "social"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MODERATE, "moderate"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CHAT_LINE, "chat-line"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_EMOTE_SHOWN, "emote-shown"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_ROLL_RESULT, "roll-result"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_ROSTER, "roster"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PRESENCE, "presence"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_FRIENDS, "friends"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_SOCIAL_EVENT, "social-event"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PARTY, "party"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_VITALS, "vitals"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_KILL, "kill"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_LOOT, "loot"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PARTY_STATE, "party-state"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PARTY_EVENT, "party-event"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_LOOT_ROLL, "loot-roll"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_LOOT_AWARD, "loot-award"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CREDIT, "credit"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_TARGET, "target"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MEMBER_TARGET, "member-target"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_COMMAND, "command"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_RULE, "rule"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MODS, "mods"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_RULE_RESULT, "rule-result"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_COMMAND_RESULT, "command-result"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_WORLD_ACTION, "world-action"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_IMPORT, "import"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MAIL, "mail"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CLOCK, "clock"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_WORLD_EVENT, "world-event"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CONTENTS, "contents"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_GRANT, "grant"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_RECEIPT, "receipt"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CHARACTER, "character"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CARD, "card"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MAILBOX, "mailbox"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CLOUD, "cloud"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CLOUD_LIST, "cloud-list"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CLOUD_SAVE, "cloud-save"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_WEATHER, "weather"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_JOURNEY, "journey"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_TRADE, "trade"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MARKET, "market"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_TRADE_STATE, "trade-state"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MARKET_REPLY, "market-reply"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CRAFT, "craft"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CRAFT_REPLY, "craft-reply"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_ESTATE, "estate"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_ESTATE_REPLY, "estate-reply"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_FINDER, "finder"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_FINDER_STATE, "finder-state"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_FINDER_EVENT, "finder-event"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PVP, "pvp"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PVP_STATE, "pvp-state"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PVP_EVENT, "pvp-event"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PVP_SCOREBOARD, "pvp-scoreboard"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PVP_RATINGS, "pvp-ratings"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_LOOKS, "looks"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_PEER_LOOKS, "peer-looks"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_DATAGRAM_REQUEST, "datagram-request"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_DATAGRAM_STATUS, "datagram-status"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_DATAGRAM_OFFER, "datagram-offer"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_TARGET_UNIT, "target-unit"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_UNIT_TARGET, "unit-target"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CHAT_LINKED, "chat-linked"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CHAT_LINKED_LINE, "chat-linked-line"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_GUILDS, "guilds"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CARD_GUILDS, "card-guilds"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_VAULT, "vault"))

G_DEFINE_ENUM_TYPE(LfOnlineUnitTargetKind, lf_online_unit_target_kind,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_UNIT_TARGET_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_UNIT_TARGET_FOE, "foe"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_UNIT_TARGET_PLAYER, "player"))

G_DEFINE_ENUM_TYPE(LfOnlineMode, lf_online_mode,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MODE_LOGIN, "login"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MODE_REGISTER, "register"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MODE_GUEST, "guest"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_MODE_RESUME, "resume"))

G_DEFINE_ENUM_TYPE(LfOnlineRefusal, lf_online_refusal,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_VERSION, "version"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_BAD_CREDENTIALS, "bad-credentials"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_ACCOUNT_EXISTS, "account-exists"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_REGISTRATION_CLOSED, "registration-closed"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_GUESTS_CLOSED, "guests-closed"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_BANNED, "banned"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_FULL, "full"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_ALREADY_ONLINE, "already-online"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_RATE_LIMITED, "rate-limited"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_PROTOCOL, "protocol"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_TIMEOUT, "timeout"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_TOKEN_EXPIRED, "token-expired"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_SERVER_ERROR, "server-error"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_KICKED, "kicked"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_SHUTDOWN, "shutdown"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_INVALID_NAME, "invalid-name"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_CLIENT_MODS, "client-mods"))

G_DEFINE_ENUM_TYPE(LfOnlineNoticeKind, lf_online_notice_kind,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_NOTICE_INFO, "info"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_NOTICE_MOTD, "motd"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_NOTICE_WARNING, "warning"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_NOTICE_SHUTDOWN, "shutdown"))

G_DEFINE_ENUM_TYPE(LfOnlineEntityKind, lf_online_entity_kind,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ENTITY_PLAYER, "player"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ENTITY_FOE, "foe"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ENTITY_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ENTITY_LOOT, "loot"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ENTITY_OBJECT, "object"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ENTITY_NPC, "npc"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ENTITY_PROP, "prop"))

G_DEFINE_ENUM_TYPE(LfOnlineSpaceKind, lf_online_space_kind,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SPACE_EXTERIOR, "exterior"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SPACE_DUNGEON, "dungeon"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_SPACE_INTERIOR, "interior"))

G_DEFINE_QUARK(lf-online-refusal-quark, lf_online_refusal)

/* the replication page of a state message, as libregnum builds it */
#define STATE_PAGE_TYPE "(ta(ttddday)at)"

/* Daggerfall's world map, and the bounds of building keys */
#define MAP_WIDTH        (1000)
#define MAP_HEIGHT       (500)
#define BLOCK_LIMIT      (1024)
#define CUSTOM_KEY_LIMIT (64)

/* the largest coordinate a message may carry (libregnum's replicator
 * takes far more; nothing in Daggerfall's map comes close) */
#define COORD_LIMIT (1.0e7)

/* M18: one item state and its arguments; the offered items of a trade */
#define MARKET_ITEM_LIMIT (16 * 1024)
#define TRADE_ITEMS_TYPE  "a(sa{sv})"

/* the most keys a market request's or reply's dictionary may hold */
#define MARKET_MAX_KEYS (64)

typedef struct {
	guint        opcode;
	const gchar *signature;
	gsize        limit;
	gboolean     from_client;
} OpcodeInfo;

/*
 * The opcode table: the payload type and the largest payload.  Client
 * messages are small and fixed, so their limits are tight; the state
 * message may carry a replication page up to the transport's limit
 * (minus the LRGM header and the state fields).
 */
static const OpcodeInfo opcode_table[] = {
	{ LF_ONLINE_OPCODE_HELLO,   "(usyssss)",   4096, TRUE },
	{ LF_ONLINE_OPCODE_INPUT,   "(tdddd)",     64, TRUE },
	{ LF_ONLINE_OPCODE_ENTER,   "(tsdddd)",    512, TRUE },
	{ LF_ONLINE_OPCODE_ACK,     "(t)",         16, TRUE },
	{ LF_ONLINE_OPCODE_PING,    "(x)",         16, TRUE },
	{ LF_ONLINE_OPCODE_BYE,     "()",          8, TRUE },
	{ LF_ONLINE_OPCODE_WELCOME, "(ussssssxbtu)", 8192, FALSE },
	{ LF_ONLINE_OPCODE_REFUSE,  "(ussu)",      4096, FALSE },
	{ LF_ONLINE_OPCODE_STATE,   "(tdddsm" STATE_PAGE_TYPE ")", 1000 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_PONG,    "(xx)",        32, FALSE },
	{ LF_ONLINE_OPCODE_NOTICE,  "(us)",        4096, FALSE },
	/* U16.2: presence.  A roster names at most max-players entries of
	 * about 140 bytes; 256 KiB is several thousand players */
	{ LF_ONLINE_OPCODE_APPEARANCE,   "(yyy)",      16, TRUE },
	{ LF_ONLINE_OPCODE_CHAT,         "(yss)",      1024, TRUE },
	{ LF_ONLINE_OPCODE_EMOTE,        "(ys)",       128, TRUE },
	{ LF_ONLINE_OPCODE_ROLL,         "(uu)",       16, TRUE },
	{ LF_ONLINE_OPCODE_SOCIAL,       "(yss)",      1024, TRUE },
	{ LF_ONLINE_OPCODE_MODERATE,     "(ysus)",     1024, TRUE },
	{ LF_ONLINE_OPCODE_CHAT_LINE,    "(ysssxt)",   2048, FALSE },
	{ LF_ONLINE_OPCODE_EMOTE_SHOWN,  "(tsys)",     256, FALSE },
	{ LF_ONLINE_OPCODE_ROLL_RESULT,  "(tsuuu)",    128, FALSE },
	{ LF_ONLINE_OPCODE_ROSTER,       "(a(ssstyy))", 256 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_PRESENCE,     "(y(ssstyy))", 1024, FALSE },
	{ LF_ONLINE_OPCODE_FRIENDS,      "(a(sysb))",  64 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_SOCIAL_EVENT, "(yss)",      2048, FALSE },
	/* U16.3: parties and raid groups (lf-online-party.c validates them) */
	{ LF_ONLINE_OPCODE_PARTY,       "(yssu)",      512, TRUE },
	{ LF_ONLINE_OPCODE_VITALS,      "(uuuuuuu)",   64, TRUE },
	{ LF_ONLINE_OPCODE_KILL,        "(is)",        256, TRUE },
	{ LF_ONLINE_OPCODE_LOOT,        "(sa(syuay))", LF_PARTY_LOOT_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_PARTY_STATE, "(tyssyyua(ssybyuuuuuuusddd))", 32 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_PARTY_EVENT, "(ysssu)",     4096, FALSE },
	{ LF_ONLINE_OPCODE_LOOT_ROLL,   "(ussyuyu)",   512, FALSE },
	{ LF_ONLINE_OPCODE_LOOT_AWARD,  "(usssyuay)",  LF_PARTY_ITEM_STATE_LIMIT + 512, FALSE },
	{ LF_ONLINE_OPCODE_CREDIT,      "(ssis)",      512, FALSE },
	/* U16.4: multiboxing (lf-multibox.c validates them) */
	{ LF_ONLINE_OPCODE_TARGET,        "(yssddd)",   256, TRUE },
	{ LF_ONLINE_OPCODE_MEMBER_TARGET, "(ssyssddd)", 512, FALSE },
	/* M16 (U16.5): server-side mods */
	{ LF_ONLINE_OPCODE_COMMAND, "(ts)",        1024, TRUE },
	{ LF_ONLINE_OPCODE_RULE,    "(tsa{sv})",   4096, TRUE },
	{ LF_ONLINE_OPCODE_MODS,    "(a(sssas)asa(ss))", 64 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_RULE_RESULT, "(tbv)",   256, FALSE },
	{ LF_ONLINE_OPCODE_COMMAND_RESULT, "(tbs)", 4096, FALSE },
	/* U17.1 the shared world (lf-online-world.h) */
	{ LF_ONLINE_OPCODE_WORLD_ACTION, "(ytsu)",     512, TRUE },
	{ LF_ONLINE_OPCODE_IMPORT,      "(ssuuuuayaya(syuay))", LF_WORLD_IMPORT_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_MAIL,        "(sssuat)",    2048, TRUE },
	{ LF_ONLINE_OPCODE_CLOCK,       "(txd)",       64, FALSE },
	{ LF_ONLINE_OPCODE_WORLD_EVENT, "(ytssi)",     4096, FALSE },
	{ LF_ONLINE_OPCODE_CONTENTS,    "(tua(tsyuay))", LF_WORLD_IMPORT_LIMIT, FALSE },
	{ LF_ONLINE_OPCODE_GRANT,       "(tsyuay" LF_WORLD_RECEIPT_TYPE ")", LF_PARTY_ITEM_STATE_LIMIT + 2048, FALSE },
	{ LF_ONLINE_OPCODE_RECEIPT,     LF_WORLD_RECEIPT_TYPE, 2048, FALSE },
	{ LF_ONLINE_OPCODE_CHARACTER,   "(ssuuuuiuuba(tsyub))", 64 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_CARD,        "(sssuiuua(syu))", 4096, FALSE },
	{ LF_ONLINE_OPCODE_MAILBOX,     "(a(tsssuxa(tsyu)))", 64 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_CLOUD,       "(ysuuay)",    LF_WORLD_CLOUD_CHUNK + 1024, TRUE },
	{ LF_ONLINE_OPCODE_CLOUD_LIST,  "(a(sxsuu))",  32 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_CLOUD_SAVE,  "(sxuuay)",    LF_WORLD_CLOUD_CHUNK + 1024, FALSE },
	{ LF_ONLINE_OPCODE_WEATHER,     "(xay)",       64, FALSE },
	{ LF_ONLINE_OPCODE_JOURNEY,     "(ttsuub)",    512, FALSE },
	/* M18 (U18.1): trade and the auction houses; an item state is a few
	 * hundred bytes, a browse page fifty listings */
	{ LF_ONLINE_OPCODE_TRADE,   "(usxa{sv})",  MARKET_ITEM_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_MARKET,  "(tua{sv})",   MARKET_ITEM_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_TRADE_STATE, "(tussx" TRADE_ITEMS_TYPE "x" TRADE_ITEMS_TYPE "bbs)",
	  2 * LF_TRADE_MAX_ITEMS * MARKET_ITEM_LIMIT + 4096, FALSE },
	{ LF_ONLINE_OPCODE_MARKET_REPLY, "(tuua{sv})", 512 * 1024, FALSE },
	/* M18 (U18.2): professions and crafting orders */
	{ LF_ONLINE_OPCODE_CRAFT,   "(tua{sv})",   MARKET_ITEM_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_CRAFT_REPLY, "(tuua{sv})", 512 * 1024, FALSE },
	/* M18 (U18.3): the realm's estate */
	{ LF_ONLINE_OPCODE_ESTATE,  "(tua{sv})",   16 * 1024, TRUE },  /* one item state for load-wagon */
	{ LF_ONLINE_OPCODE_ESTATE_REPLY, "(tuua{sv})", 256 * 1024, FALSE },
	/* M19 (U19.1): the group finder (lf-online-finder.h) */
	{ LF_ONLINE_OPCODE_FINDER,       "(yyiiuus)",  1024, TRUE },
	{ LF_ONLINE_OPCODE_FINDER_STATE, LF_FINDER_STATE_TYPE, 32 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_FINDER_EVENT, "(ysssu)",    4096, FALSE },
	/* M19 (U19.2): player against player (lf-online-pvp.h) */
	{ LF_ONLINE_OPCODE_PVP,            "(yssu)",               512, TRUE },
	{ LF_ONLINE_OPCODE_PVP_STATE,      LF_PVP_STATE_TYPE,      4096, FALSE },
	{ LF_ONLINE_OPCODE_PVP_EVENT,      "(yssi)",               2048, FALSE },
	{ LF_ONLINE_OPCODE_PVP_SCOREBOARD, LF_PVP_SCOREBOARD_TYPE, 16 * 1024, FALSE },
	{ LF_ONLINE_OPCODE_PVP_RATINGS,    LF_PVP_RATINGS_TYPE,    32 * 1024, FALSE },
	/* M21 integration: the worn looks (32 entries of two 128 byte strings) */
	{ LF_ONLINE_OPCODE_LOOKS,          "(a(ss))",              10 * 1024, TRUE },
	{ LF_ONLINE_OPCODE_PEER_LOOKS,     "(ta(ss))",             10 * 1024, FALSE },
	/* the gaps unit: the datagram channel (two PEM certificates and a key) */
	{ LF_ONLINE_OPCODE_DATAGRAM_REQUEST, "(b)",                16, TRUE },
	{ LF_ONLINE_OPCODE_DATAGRAM_STATUS,  "(us)",               512, TRUE },
	{ LF_ONLINE_OPCODE_DATAGRAM_OFFER,   "(qssssxy)",          16 * 1024, FALSE },
	/* tab targeting: the target by the realm's id */
	{ LF_ONLINE_OPCODE_TARGET_UNIT,    "(yt)",                 64, TRUE },
	{ LF_ONLINE_OPCODE_UNIT_TARGET,    "(tyt)",                64, FALSE },
	/* the gaps unit (G4): chat item links, a line and up to three item states */
	{ LF_ONLINE_OPCODE_CHAT_LINKED,      "(yssaa{sv})",   1024 + LF_ONLINE_CHAT_MAX_LINKS * MARKET_ITEM_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_CHAT_LINKED_LINE, "(ysssxtaa{sv})", 2048 + LF_ONLINE_CHAT_MAX_LINKS * MARKET_ITEM_LIMIT, FALSE },
	/* the gaps unit (G4): guilds, sixteen of two short strings and a rank */
	{ LF_ONLINE_OPCODE_GUILDS,      "(ua(sus))",  4096, TRUE },
	{ LF_ONLINE_OPCODE_CARD_GUILDS, "(sa(sus))",  4096, FALSE },
	/* the gaps unit (G4): a vault of forty item states */
	{ LF_ONLINE_OPCODE_VAULT,       "(a(tsyuay))", LF_WORLD_VAULT_SLOTS * LF_PARTY_ITEM_STATE_LIMIT + 4096, FALSE }
};

static const OpcodeInfo *
opcode_info(guint opcode)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(opcode_table); i++) {
		if (opcode_table[i].opcode == opcode)
			return &opcode_table[i];
	}
	return NULL;
}

const gchar *
lf_online_opcode_get_signature(guint opcode)
{
	const OpcodeInfo *info;

	info = opcode_info(opcode);
	return info != NULL ? info->signature : NULL;
}

gsize
lf_online_opcode_get_limit(guint opcode)
{
	const OpcodeInfo *info;

	info = opcode_info(opcode);
	return info != NULL ? info->limit : 0;
}

gboolean
lf_online_opcode_is_from_client(guint opcode)
{
	const OpcodeInfo *info;

	info = opcode_info(opcode);
	return info != NULL && info->from_client;
}

/* ------------------------------------------------------------------ */
/* Names and keys                                                     */

gboolean
lf_online_account_is_valid(const gchar *account)
{
	gsize i;
	gsize len;

	if (account == NULL)
		return FALSE;
	len = strlen(account);
	if (len == 0 || len > LF_ONLINE_MAX_ACCOUNT)
		return FALSE;
	for (i = 0; i < len; i++) {
		gchar c;

		c = account[i];
		if (!g_ascii_isalnum(c) && c != '_' && c != '-')
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_online_display_name_is_valid(const gchar *name)
{
	const gchar *p;
	gsize len;
	gunichar previous;

	if (name == NULL || !g_utf8_validate(name, -1, NULL))
		return FALSE;
	len = strlen(name);
	if (len < 3 || len > LF_ONLINE_MAX_DISPLAY_NAME)
		return FALSE;
	if (!g_unichar_isalpha(g_utf8_get_char(name)))
		return FALSE;

	/* letters, digits, single inner spaces, apostrophes and hyphens */
	previous = 0;
	for (p = name; *p != '\0'; p = g_utf8_next_char(p)) {
		gunichar c;

		c = g_utf8_get_char(p);
		if (c == ' ') {
			if (previous == ' ')
				return FALSE;
		} else if (!g_unichar_isalnum(c) && c != '\'' && c != '-') {
			return FALSE;
		}
		previous = c;
	}
	return previous != ' ';
}

/* "N" with 1 to 4 digits and a value below @limit; advances @p */
static gboolean
parse_bounded(
	const gchar **p,
	gint          limit,
	gint         *out
){
	gint value;
	gint digits;
	gchar first;

	value = 0;
	digits = 0;
	first = **p;
	while (g_ascii_isdigit(**p)) {
		if (digits == 4)
			return FALSE;
		value = value * 10 + (**p - '0');
		digits++;
		(*p)++;
	}
	if (digits == 0 || value >= limit)
		return FALSE;
	/* no leading zeros: one spelling per room */
	if (digits > 1 && first == '0')
		return FALSE;
	*out = value;
	return TRUE;
}

/* "X,Y" of the world map; advances @p */
static gboolean
parse_pixel(
	const gchar **p,
	gint         *x,
	gint         *y
){
	if (!parse_bounded(p, MAP_WIDTH, x) || **p != ',')
		return FALSE;
	(*p)++;
	return parse_bounded(p, MAP_HEIGHT, y);
}

gboolean
lf_online_room_key_parse(
	const gchar        *key,
	LfOnlineSpaceKind  *kind,
	gint               *map_x,
	gint               *map_y
){
	const gchar *p;
	LfOnlineSpaceKind found;
	gint x;
	gint y;
	gint ignored;

	if (key == NULL || strlen(key) > LF_ONLINE_MAX_ROOM_KEY)
		return FALSE;

	x = 0;
	y = 0;
	if (g_str_has_prefix(key, "exterior:")) {
		found = LF_ONLINE_SPACE_EXTERIOR;
		p = key + strlen("exterior:");
		if (!parse_pixel(&p, &x, &y) || *p != '\0')
			return FALSE;
	} else if (g_str_has_prefix(key, "dungeon:")) {
		found = LF_ONLINE_SPACE_DUNGEON;
		p = key + strlen("dungeon:");
		if (!parse_pixel(&p, &x, &y))
			return FALSE;
		/* M19: an instance of the dungeon (U19.1's finder instances,
		 * U19.3's Oblivion planes, U19.4's super dungeon wings) ends in
		 * ":<tag>" */
		if (*p == ':' && !lf_online_instance_tag_is_valid(p + 1))
			return FALSE;
		if (*p != '\0' && *p != ':')
			return FALSE;
	} else if (g_str_has_prefix(key, "interior:custom:")) {
		gsize len;
		gsize i;

		found = LF_ONLINE_SPACE_INTERIOR;
		p = key + strlen("interior:custom:");
		len = strlen(p);
		if (len == 0 || len > CUSTOM_KEY_LIMIT)
			return FALSE;
		for (i = 0; i < len; i++) {
			if (!g_ascii_isalnum(p[i]) && strchr("_-.:/", p[i]) == NULL)
				return FALSE;
		}
	} else if (g_str_has_prefix(key, "interior:")) {
		found = LF_ONLINE_SPACE_INTERIOR;
		p = key + strlen("interior:");
		if (!parse_pixel(&p, &x, &y) || *p != ':')
			return FALSE;
		p++;
		if (!parse_bounded(&p, BLOCK_LIMIT, &ignored) || *p != ',')
			return FALSE;
		p++;
		if (!parse_bounded(&p, BLOCK_LIMIT, &ignored) || *p != ':')
			return FALSE;
		p++;
		if (!parse_bounded(&p, BLOCK_LIMIT, &ignored) || *p != '\0')
			return FALSE;
	} else {
		return FALSE;
	}

	if (kind != NULL)
		*kind = found;
	if (map_x != NULL)
		*map_x = x;
	if (map_y != NULL)
		*map_y = y;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* U19.1: instances                                                   */

gboolean
lf_online_instance_tag_is_valid(const gchar *tag)
{
	gsize i;

	if (tag == NULL || tag[0] == '\0' || strlen(tag) > LF_ONLINE_MAX_INSTANCE_TAG)
		return FALSE;
	for (i = 0; tag[i] != '\0'; i++) {
		if (!g_ascii_isalnum(tag[i]) && tag[i] != '-' && tag[i] != '_' && tag[i] != '.')
			return FALSE;
	}
	return TRUE;
}

const gchar *
lf_online_room_key_get_instance(const gchar *key)
{
	const gchar *tag;
	LfOnlineSpaceKind kind;

	if (!lf_online_room_key_parse(key, &kind, NULL, NULL) || kind != LF_ONLINE_SPACE_DUNGEON)
		return NULL;
	/* "dungeon:<x>,<y>:<tag>": the second colon starts the tag */
	tag = strchr(key + strlen("dungeon:"), ':');
	return tag != NULL ? tag + 1 : NULL;
}

gchar *
lf_online_room_key_get_base(const gchar *key)
{
	const gchar *tag;

	if (!lf_online_room_key_parse(key, NULL, NULL, NULL))
		return NULL;
	tag = lf_online_room_key_get_instance(key);
	if (tag == NULL)
		return g_strdup(key);
	return g_strndup(key, (gsize)(tag - 1 - key));
}

gboolean
lf_online_room_frame_offset(
	const gchar *from,
	const gchar *to,
	gdouble     *out_offset
){
	LfOnlineSpaceKind from_kind;
	LfOnlineSpaceKind to_kind;
	gint fx;
	gint fy;
	gint tx;
	gint ty;

	g_return_val_if_fail(out_offset != NULL, FALSE);

	out_offset[0] = 0.0;
	out_offset[1] = 0.0;
	out_offset[2] = 0.0;
	if (from == NULL || to == NULL)
		return FALSE;
	if (g_strcmp0(from, to) == 0)
		return TRUE;
	/* only exterior rooms share a frame family: a pixel's fixed frame */
	if (!lf_online_room_key_parse(from, &from_kind, &fx, &fy) ||
	    !lf_online_room_key_parse(to, &to_kind, &tx, &ty) ||
	    from_kind != LF_ONLINE_SPACE_EXTERIOR || to_kind != LF_ONLINE_SPACE_EXTERIOR)
		return FALSE;
	out_offset[0] = (gdouble)(fx - tx) * (gdouble)LF_TERRAIN_SIZE;
	out_offset[2] = (gdouble)(fy - ty) * (gdouble)LF_TERRAIN_SIZE;
	return TRUE;
}

gboolean
lf_online_room_to_overworld(
	const gchar   *room,
	const gdouble *position,
	gdouble       *out_position
){
	LfOnlineSpaceKind kind;
	gint x;
	gint y;

	g_return_val_if_fail(position != NULL && out_position != NULL, FALSE);

	out_position[0] = position[0];
	out_position[1] = position[1];
	out_position[2] = position[2];
	if (!lf_online_room_key_parse(room, &kind, &x, &y) || kind != LF_ONLINE_SPACE_EXTERIOR)
		return FALSE;
	out_position[0] += (gdouble)x * (gdouble)LF_TERRAIN_SIZE;
	out_position[2] += (gdouble)y * (gdouble)LF_TERRAIN_SIZE;
	return TRUE;
}

const gchar *
lf_online_room_replication_zone(const gchar *room)
{
	return room != NULL && g_str_has_prefix(room, "exterior:") ? LF_ONLINE_OVERWORLD_ZONE : room;
}

gchar *
lf_online_room_key_for_world(LfWorld *world)
{
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_WORLD(world), NULL);

	switch (lf_world_get_space(world)) {
	case LF_SPACE_EXTERIOR:
		lf_world_get_map_pixel(world, &x, &y);
		return g_strdup_printf("exterior:%d,%d", x, y);
	case LF_SPACE_DUNGEON:
	case LF_SPACE_INTERIOR:
		return lf_world_get_space_key(world);
	case LF_SPACE_NONE:
	default:
		return NULL;
	}
}

gboolean
lf_online_parse_address(
	const gchar  *text,
	gchar       **host,
	guint        *port,
	GError      **error
){
	g_autofree gchar *name = NULL;
	const gchar *rest;
	guint64 number;
	gsize i;

	g_return_val_if_fail(host != NULL && port != NULL, FALSE);

	if (text == NULL || text[0] == '\0' || strlen(text) > 260)
		goto bad;
	if (text[0] == '[') {
		const gchar *end;

		end = strchr(text, ']');
		if (end == NULL || end == text + 1)
			goto bad;
		name = g_strndup(text + 1, (gsize)(end - text - 1));
		for (i = 0; name[i] != '\0'; i++) {
			if (!g_ascii_isxdigit(name[i]) && name[i] != ':' && name[i] != '.')
				goto bad;
		}
		rest = end + 1;
	} else {
		const gchar *colon;

		colon = strchr(text, ':');
		name = colon != NULL ? g_strndup(text, (gsize)(colon - text)) : g_strdup(text);
		for (i = 0; name[i] != '\0'; i++) {
			if (!g_ascii_isalnum(name[i]) && name[i] != '.' && name[i] != '-')
				goto bad;
		}
		if (name[0] == '\0' || name[0] == '-' || name[0] == '.')
			goto bad;
		rest = colon != NULL ? colon : text + strlen(text);
	}

	number = LF_ONLINE_DEFAULT_PORT;
	if (rest[0] == ':') {
		if (!g_ascii_string_to_unsigned(rest + 1, 10, 1, 65535, &number, NULL))
			goto bad;
	} else if (rest[0] != '\0') {
		goto bad;
	}
	*host = g_steal_pointer(&name);
	*port = (guint)number;
	return TRUE;

bad:
	g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
	            "'%s' is not a server address (HOST or HOST:PORT)", text != NULL ? text : "");
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Versions                                                           */

static gboolean
parse_version(
	const gchar *version,
	guint64     *major,
	guint64     *minor
){
	g_auto(GStrv) parts = NULL;

	if (version == NULL)
		return FALSE;
	parts = g_strsplit(version, ".", 4);
	if (g_strv_length(parts) != 3)
		return FALSE;
	if (!g_ascii_string_to_unsigned(parts[0], 10, 0, 9999, major, NULL) ||
	    !g_ascii_string_to_unsigned(parts[1], 10, 0, 9999, minor, NULL))
		return FALSE;
	/* the micro number may carry a suffix ("2-dev") but must start with a digit */
	return g_ascii_isdigit(parts[2][0]);
}

gboolean
lf_online_versions_compatible(
	const gchar *a,
	const gchar *b
){
	guint64 a_major;
	guint64 a_minor;
	guint64 b_major;
	guint64 b_minor;

	if (!parse_version(a, &a_major, &a_minor) || !parse_version(b, &b_major, &b_minor))
		return FALSE;
	return a_major == b_major && a_minor == b_minor;
}

/* -1 when @a is older than @b, 1 when newer, 0 when equal or unparsable */
static gint
version_order(
	const gchar *a,
	guint        a_protocol,
	const gchar *b,
	guint        b_protocol
){
	guint64 a_major;
	guint64 a_minor;
	guint64 b_major;
	guint64 b_minor;

	if (a_protocol != b_protocol)
		return a_protocol < b_protocol ? -1 : 1;
	if (!parse_version(a, &a_major, &a_minor) || !parse_version(b, &b_major, &b_minor))
		return 0;
	if (a_major != b_major)
		return a_major < b_major ? -1 : 1;
	if (a_minor != b_minor)
		return a_minor < b_minor ? -1 : 1;
	return 0;
}

gchar *
lf_online_version_notice(
	const gchar *client_version,
	guint        client_protocol,
	const gchar *server_version,
	guint        server_protocol
){
	const gchar *advice;
	gint order;

	order = version_order(client_version, client_protocol, server_version, server_protocol);
	if (order < 0)
		advice = "update librefall to play on this server";
	else if (order > 0)
		advice = "this server is older than the game: ask its administrator to update it, or play an older release";
	else
		advice = "the versions cannot be compared; use the same release as the server";

	return g_strdup_printf("This server runs librefall %s (protocol %u) and this game is "
	                       "librefall %s (protocol %u): %s.",
	                       server_version != NULL ? server_version : "?", server_protocol,
	                       client_version != NULL ? client_version : "?", client_protocol,
	                       advice);
}

/* ------------------------------------------------------------------ */
/* Validation                                                         */

static gboolean
invalid(
	GError      **error,
	const gchar  *what,
	guint         opcode
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "online %s: %s",
	            lf_enum_to_nick(LF_TYPE_ONLINE_OPCODE, (gint)opcode), what);
	return FALSE;
}

/* a UTF-8 string of at most @limit bytes */
static gboolean
string_ok(
	const gchar *text,
	gsize        limit
){
	return text != NULL && strlen(text) <= limit && g_utf8_validate(text, -1, NULL);
}

static gboolean
coord_ok(gdouble value)
{
	return isfinite(value) && fabs(value) <= COORD_LIMIT;
}

/* the client sends empty strings where it has nothing; else valid ids */
static gboolean
account_field_ok(const gchar *account)
{
	return account[0] == '\0' || lf_online_account_is_valid(account);
}

static gboolean
validate_page(
	GVariant  *page,
	GError   **error
){
	g_autoptr(GVariant) updates = NULL;
	GVariantIter iter;
	guint64 id;
	guint64 revision;
	gdouble x;
	gdouble y;
	gdouble z;
	GVariant *state;

	updates = g_variant_get_child_value(page, 1);
	g_variant_iter_init(&iter, updates);
	while (g_variant_iter_next(&iter, "(ttddd@ay)", &id, &revision, &x, &y, &z, &state)) {
		gboolean ok;

		ok = id != 0 && coord_ok(x) && coord_ok(y) && coord_ok(z);
		g_variant_unref(state);
		if (!ok)
			return invalid(error, "bad entity update", LF_ONLINE_OPCODE_STATE);
	}
	return TRUE;
}

/* a display name field: "" or a valid display name */
static gboolean
display_field_ok(const gchar *name)
{
	return name[0] == '\0' || lf_online_display_name_is_valid(name);
}

/* a target: "", a display name, a channel name, an account id or a
 * report number; the server resolves it, here only its shape counts */
static gboolean
target_ok(const gchar *target)
{
	return lf_online_text_is_clean(target, LF_ONLINE_MAX_ACCOUNT);
}

/* one roster entry "(ssstyy)" */
static gboolean
roster_entry_ok(GVariant *entry)
{
	const gchar *display;
	const gchar *room;
	const gchar *tag;
	guint64 entity;
	guint8 role;
	guint8 flags;

	g_variant_get(entry, "(&s&s&styy)", &display, &room, &tag, &entity, &role, &flags);
	(void)entity;
	return lf_online_display_name_is_valid(display) &&
	       (room[0] == '\0' || lf_online_room_key_parse(room, NULL, NULL, NULL)) &&
	       lf_online_text_is_clean(tag, LF_ONLINE_MAX_GUILD_TAG) &&
	       role <= LF_ONLINE_ROLE_ADMIN && (flags & ~0x07u) == 0;
}

/* the presence messages of U16.2 (opcodes 7 .. 12 and 69 .. 75) */
static gboolean
validate_presence(
	guint      opcode,
	GVariant  *payload,
	GError   **error
){
	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_APPEARANCE: {
		guint8 race;
		guint8 gender;
		guint8 variant;

		g_variant_get(payload, "(yyy)", &race, &gender, &variant);
		if (race > LF_RACE_ARGONIAN || gender > LF_MOBILE_GENDER_MALE || variant > 3)
			return invalid(error, "bad appearance", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_CHAT: {
		guint8 channel;
		const gchar *target;
		const gchar *text;

		g_variant_get(payload, "(y&s&s)", &channel, &target, &text);
		/* the client never speaks for the system */
		if (!lf_online_chat_channel_is_sendable(channel) || !target_ok(target) || text[0] == '\0' ||
		    !lf_online_text_is_clean(text, LF_ONLINE_MAX_CHAT))
			return invalid(error, "bad chat line", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_EMOTE: {
		guint8 emote;
		const gchar *target;

		g_variant_get(payload, "(y&s)", &emote, &target);
		if (emote == LF_ONLINE_EMOTE_NONE || emote > LF_ONLINE_EMOTE_LAST ||
		    !display_field_ok(target))
			return invalid(error, "bad emote", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_ROLL: {
		guint32 low;
		guint32 high;

		g_variant_get(payload, "(uu)", &low, &high);
		if (low > high || high > 1000000)
			return invalid(error, "bad roll", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_SOCIAL: {
		guint8 action;
		const gchar *target;
		const gchar *text;

		g_variant_get(payload, "(y&s&s)", &action, &target, &text);
		if (action > LF_ONLINE_SOCIAL_ROSTER || !target_ok(target) ||
		    !lf_online_text_is_clean(text, LF_ONLINE_MAX_REASON))
			return invalid(error, "bad social request", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_MODERATE: {
		guint8 action;
		const gchar *target;
		guint32 minutes;
		const gchar *text;

		g_variant_get(payload, "(y&su&s)", &action, &target, &minutes, &text);
		/* a mute of ten years at most */
		if (action > LF_ONLINE_MOD_CLOSE_REPORT || !target_ok(target) || minutes > 5256000 ||
		    !lf_online_text_is_clean(text, LF_ONLINE_MAX_REASON))
			return invalid(error, "bad staff command", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_CHAT_LINE: {
		guint8 channel;
		const gchar *sender;
		const gchar *target;
		const gchar *text;
		gint64 time;
		guint64 entity;

		g_variant_get(payload, "(y&s&s&sxt)", &channel, &sender, &target, &text, &time, &entity);
		(void)time;
		(void)entity;
		if (channel > LF_ONLINE_CHAT_REGION || !display_field_ok(sender) || !target_ok(target) ||
		    text[0] == '\0' || !lf_online_text_is_clean(text, LF_ONLINE_MAX_TEXT))
			return invalid(error, "bad chat line", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_EMOTE_SHOWN: {
		guint64 entity;
		const gchar *actor;
		guint8 emote;
		const gchar *target;

		g_variant_get(payload, "(t&sy&s)", &entity, &actor, &emote, &target);
		(void)entity;
		if (!lf_online_display_name_is_valid(actor) || emote == LF_ONLINE_EMOTE_NONE ||
		    emote > LF_ONLINE_EMOTE_LAST || !display_field_ok(target))
			return invalid(error, "bad emote", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_ROLL_RESULT: {
		guint64 entity;
		const gchar *actor;
		guint32 low;
		guint32 high;
		guint32 result;

		g_variant_get(payload, "(t&suuu)", &entity, &actor, &low, &high, &result);
		(void)entity;
		if (!lf_online_display_name_is_valid(actor) || low > high || result < low ||
		    result > high)
			return invalid(error, "bad roll", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_ROSTER: {
		g_autoptr(GVariant) entries = NULL;
		gsize i;
		gsize n;

		entries = g_variant_get_child_value(payload, 0);
		n = g_variant_n_children(entries);
		for (i = 0; i < n; i++) {
			g_autoptr(GVariant) entry = g_variant_get_child_value(entries, i);

			if (!roster_entry_ok(entry))
				return invalid(error, "bad roster entry", opcode);
		}
		return TRUE;
	}
	case LF_ONLINE_OPCODE_PRESENCE: {
		g_autoptr(GVariant) entry = NULL;
		guint8 kind;

		g_variant_get_child(payload, 0, "y", &kind);
		entry = g_variant_get_child_value(payload, 1);
		if (kind > LF_ONLINE_PRESENCE_CHANGED || !roster_entry_ok(entry))
			return invalid(error, "bad presence", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_FRIENDS: {
		GVariantIter iter;
		g_autoptr(GVariant) entries = NULL;
		const gchar *display;
		guint8 state;
		const gchar *room;
		gboolean online;

		entries = g_variant_get_child_value(payload, 0);
		g_variant_iter_init(&iter, entries);
		while (g_variant_iter_next(&iter, "(&sy&sb)", &display, &state, &room, &online)) {
			(void)online;
			if (!lf_online_display_name_is_valid(display) || state > LF_ONLINE_FRIEND_IGNORED ||
			    (room[0] != '\0' && !lf_online_room_key_parse(room, NULL, NULL, NULL)))
				return invalid(error, "bad friend", opcode);
		}
		return TRUE;
	}
	case LF_ONLINE_OPCODE_SOCIAL_EVENT: {
		guint8 kind;
		const gchar *display;
		const gchar *text;

		g_variant_get(payload, "(y&s&s)", &kind, &display, &text);
		if (kind > LF_ONLINE_SOCIAL_EVENT_REFUSED || !display_field_ok(display) ||
		    !lf_online_text_is_clean(text, LF_ONLINE_MAX_TEXT))
			return invalid(error, "bad social event", opcode);
		return TRUE;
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
	default:
		return invalid(error, "unknown opcode", opcode);
	}
}

/* ------------------------------------------------------------------ */
/* M16 (U16.5): the server-side mod messages                          */

/* how many entries the mod messages may carry */
#define RULE_FIELDS_LIMIT   (32)
#define RULE_KEY_LIMIT      (32)
#define RULE_STRING_LIMIT   (256)
#define MANIFEST_MODS_LIMIT (128)
#define MANIFEST_REQ_LIMIT  (32)
#define MANIFEST_CMD_LIMIT  (256)
#define DESCRIPTION_LIMIT   (256)

/* a hook field name: lower-case letters, digits and '-' */
static gboolean
field_key_ok(const gchar *key)
{
	gsize i;

	if (key[0] == '\0' || strlen(key) > RULE_KEY_LIMIT)
		return FALSE;
	for (i = 0; key[i] != '\0'; i++) {
		if (!g_ascii_islower(key[i]) && !g_ascii_isdigit(key[i]) && key[i] != '-')
			return FALSE;
	}
	return TRUE;
}

/* a rule's scalar: an integer, a finite double, a boolean or a short string */
static gboolean
rule_value_ok(
	GVariant *value,
	gboolean  strings
){
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64) ||
	    g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
		return TRUE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return isfinite(g_variant_get_double(value));
	if (strings && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
		return string_ok(g_variant_get_string(value, NULL), RULE_STRING_LIMIT);
	return FALSE;
}

/*
 * the gaps unit: a structured rule field, the facts of an entity or an
 * item: a{sv} of at most 16 scalars under field names
 */
static gboolean
rule_facts_ok(GVariant *value)
{
	GVariantIter iter;
	const gchar *key;
	GVariant *inner;

	if (!g_variant_is_of_type(value, G_VARIANT_TYPE_VARDICT) || g_variant_n_children(value) > 16)
		return FALSE;
	g_variant_iter_init(&iter, value);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &inner)) {
		gboolean ok;

		ok = field_key_ok(key) && rule_value_ok(inner, TRUE);
		g_variant_unref(inner);
		if (!ok)
			return FALSE;
	}
	return TRUE;
}

/* a command line: printable UTF-8 whose first word is a command name */
static gboolean
command_line_ok(const gchar *line)
{
	g_autofree gchar *name = NULL;
	const gchar *p;
	const gchar *space;

	if (line[0] == '\0' || !string_ok(line, LF_ONLINE_MAX_COMMAND))
		return FALSE;
	for (p = line; *p != '\0'; p = g_utf8_next_char(p)) {
		if (g_unichar_iscntrl(g_utf8_get_char(p)))
			return FALSE;
	}
	space = strchr(line, ' ');
	name = space != NULL ? g_strndup(line, (gsize)(space - line)) : g_strdup(line);
	return lf_online_command_name_is_valid(name);
}

static gboolean
validate_mods_message(
	guint      opcode,
	GVariant  *payload,
	GError   **error
){
	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_COMMAND: {
		guint64 id;
		const gchar *line;

		g_variant_get(payload, "(t&s)", &id, &line);
		if (id == 0 || !command_line_ok(line))
			return invalid(error, "bad command", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_RULE: {
		g_autoptr(GVariant) fields = NULL;
		GVariantIter iter;
		const gchar *hook;
		const gchar *key;
		GVariant *value;
		guint64 id;

		g_variant_get(payload, "(t&s@a{sv})", &id, &hook, &fields);
		if (id == 0 || !lf_online_rule_is_valid(hook) ||
		    g_variant_n_children(fields) > RULE_FIELDS_LIMIT)
			return invalid(error, "bad rule", opcode);
		g_variant_iter_init(&iter, fields);
		while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
			gboolean ok;

			ok = field_key_ok(key) && (rule_value_ok(value, TRUE) || rule_facts_ok(value));
			g_variant_unref(value);
			if (!ok)
				return invalid(error, "bad rule field", opcode);
		}
		return TRUE;
	}
	case LF_ONLINE_OPCODE_MODS: {
		g_autoptr(GVariant) mods = NULL;
		g_autoptr(GVariant) rules = NULL;
		g_autoptr(GVariant) commands = NULL;
		gsize i;
		gsize j;

		g_variant_get(payload, "(@a(sssas)@as@a(ss))", &mods, &rules, &commands);
		if (g_variant_n_children(mods) > MANIFEST_MODS_LIMIT ||
		    g_variant_n_children(rules) > LF_HOOK_LAST ||
		    g_variant_n_children(commands) > MANIFEST_CMD_LIMIT)
			return invalid(error, "manifest too long", opcode);
		for (i = 0; i < g_variant_n_children(mods); i++) {
			g_autofree const gchar **required = NULL;
			const gchar *id;
			const gchar *version;
			const gchar *description;
			gsize n;

			g_variant_get_child(mods, i, "(&s&s&s^a&s)", &id, &version, &description, &required);
			n = required != NULL ? g_strv_length((gchar **)required) : 0;
			if (!lf_online_mod_id_is_valid(id) || !string_ok(version, 32) ||
			    !string_ok(description, DESCRIPTION_LIMIT) || n > MANIFEST_REQ_LIMIT)
				return invalid(error, "bad mod in the manifest", opcode);
			for (j = 0; j < n; j++) {
				if (!lf_online_mod_requirement_parse(required[j], NULL, NULL))
					return invalid(error, "bad required client mod", opcode);
			}
		}
		for (i = 0; i < g_variant_n_children(rules); i++) {
			const gchar *hook;

			g_variant_get_child(rules, i, "&s", &hook);
			if (!lf_online_rule_is_valid(hook))
				return invalid(error, "bad rule in the manifest", opcode);
		}
		for (i = 0; i < g_variant_n_children(commands); i++) {
			const gchar *name;
			const gchar *help;

			g_variant_get_child(commands, i, "(&s&s)", &name, &help);
			if (!lf_online_command_name_is_valid(name) || !string_ok(help, DESCRIPTION_LIMIT))
				return invalid(error, "bad command in the manifest", opcode);
		}
		return TRUE;
	}
	case LF_ONLINE_OPCODE_RULE_RESULT: {
		g_autoptr(GVariant) value = NULL;
		guint64 id;
		gboolean decided;

		g_variant_get(payload, "(tbv)", &id, &decided, &value);
		(void)decided;
		if (id == 0 || !rule_value_ok(value, FALSE))
			return invalid(error, "bad rule result", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_COMMAND_RESULT: {
		guint64 id;
		gboolean ok;
		const gchar *text;

		g_variant_get(payload, "(tb&s)", &id, &ok, &text);
		(void)ok;
		if (id == 0 || !string_ok(text, LF_ONLINE_MAX_TEXT))
			return invalid(error, "bad command result", opcode);
		return TRUE;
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
	default:
		return invalid(error, "unknown opcode", opcode);
	}
}

/*
 * dict_ok:
 * A market dictionary: at most MARKET_MAX_KEYS keys of 1 .. 32 ASCII
 * letters, digits and '-', every string inside valid UTF-8 of bounded
 * length, every double finite, nested dictionaries checked to @depth.
 * The receiver still reads every field with a typed lookup.
 */
static gboolean
value_ok(
	GVariant *value,
	guint     depth
);

static gboolean
dict_ok(
	GVariant *dict,
	guint     depth
){
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	guint count;

	if (!g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT))
		return FALSE;
	count = 0;
	g_variant_iter_init(&iter, dict);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		gsize i;
		gsize len;
		gboolean ok;

		len = strlen(key);
		ok = ++count <= MARKET_MAX_KEYS && len > 0 && len <= 32;
		for (i = 0; ok && i < len; i++)
			ok = g_ascii_isalnum(key[i]) || key[i] == '-';
		ok = ok && value_ok(value, depth);
		g_variant_unref(value);
		if (!ok)
			return FALSE;
	}
	return TRUE;
}

static gboolean
value_ok(
	GVariant *value,
	guint     depth
){
	const GVariantType *type;

	type = g_variant_get_type(value);
	if (g_variant_type_equal(type, G_VARIANT_TYPE_STRING))
		return string_ok(g_variant_get_string(value, NULL), LF_ONLINE_MAX_TEXT);
	if (g_variant_type_equal(type, G_VARIANT_TYPE_DOUBLE))
		return isfinite(g_variant_get_double(value));
	if (g_variant_type_is_basic(type))
		return TRUE;
	if (depth == 0)
		return FALSE;
	if (g_variant_type_equal(type, G_VARIANT_TYPE_VARDICT))
		return dict_ok(value, depth - 1);
	if (g_variant_type_is_container(type)) {
		GVariantIter iter;
		GVariant *child;

		g_variant_iter_init(&iter, value);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			gboolean ok;

			/* every level of nesting spends depth, variant boxes too */
			ok = value_ok(child, depth - 1);
			g_variant_unref(child);
			if (!ok)
				return FALSE;
		}
		return TRUE;
	}
	return FALSE;
}

/* the offered items of a trade state: at most LF_TRADE_MAX_ITEMS */
static gboolean
trade_items_ok(GVariant *items)
{
	GVariantIter iter;
	const gchar *id;
	GVariant *state;
	guint count;

	count = 0;
	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(&s@a{sv})", &id, &state)) {
		gboolean ok;

		ok = ++count <= LF_TRADE_MAX_ITEMS && lf_online_account_is_valid(id) && dict_ok(state, 5);
		g_variant_unref(state);
		if (!ok)
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_online_validate(
	guint      opcode,
	GVariant  *payload,
	GError   **error
){
	const gchar *signature;

	signature = lf_online_opcode_get_signature(opcode);
	if (signature == NULL)
		return invalid(error, "unknown opcode", opcode);
	if (payload == NULL || !g_variant_is_of_type(payload, G_VARIANT_TYPE(signature)))
		return invalid(error, "payload of the wrong type", opcode);

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_HELLO: {
		guint32 protocol;
		const gchar *version;
		guint8 mode;
		const gchar *account;
		const gchar *secret;
		const gchar *display;
		const gchar *profile;

		g_variant_get(payload, "(u&sy&s&s&s&s)", &protocol, &version, &mode,
		              &account, &secret, &display, &profile);
		(void)protocol;
		if (!string_ok(version, 32))
			return invalid(error, "bad version", opcode);
		if (mode > LF_ONLINE_MODE_RESUME)
			return invalid(error, "bad mode", opcode);
		if (!account_field_ok(account) || !string_ok(secret, LF_ONLINE_MAX_SECRET) ||
		    !string_ok(display, LF_ONLINE_MAX_DISPLAY_NAME) || !string_ok(profile, 64))
			return invalid(error, "bad identity fields", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_INPUT: {
		guint64 sequence;
		gdouble dx;
		gdouble dy;
		gdouble dz;
		gdouble yaw;

		g_variant_get(payload, "(tdddd)", &sequence, &dx, &dy, &dz, &yaw);
		if (sequence == 0 || !coord_ok(dx) || !coord_ok(dy) || !coord_ok(dz) ||
		    !isfinite(yaw) || fabs(yaw) > 100000.0)
			return invalid(error, "bad input", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_ENTER: {
		guint64 sequence;
		const gchar *room;
		gdouble x;
		gdouble y;
		gdouble z;
		gdouble yaw;

		g_variant_get(payload, "(t&sdddd)", &sequence, &room, &x, &y, &z, &yaw);
		if (sequence == 0)
			return invalid(error, "zero input sequence", opcode);
		if (!lf_online_room_key_parse(room, NULL, NULL, NULL))
			return invalid(error, "bad room key", opcode);
		if (!coord_ok(x) || !coord_ok(y) || !coord_ok(z) || !isfinite(yaw) ||
		    fabs(yaw) > 100000.0)
			return invalid(error, "bad position", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_ACK: {
		guint64 sequence;

		g_variant_get(payload, "(t)", &sequence);
		if (sequence == 0)
			return invalid(error, "zero sequence", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_PING:
	case LF_ONLINE_OPCODE_BYE:
	case LF_ONLINE_OPCODE_PONG:
		return TRUE;
	case LF_ONLINE_OPCODE_WELCOME: {
		guint32 protocol;
		const gchar *version;
		const gchar *realm;
		const gchar *motd;
		const gchar *account;
		const gchar *display;
		const gchar *token;
		gint64 expiry;
		gboolean guest;
		guint64 entity;
		guint32 hz;

		g_variant_get(payload, "(u&s&s&s&s&s&sxbtu)", &protocol, &version, &realm, &motd,
		              &account, &display, &token, &expiry, &guest, &entity, &hz);
		(void)protocol;
		(void)expiry;
		(void)guest;
		if (!string_ok(version, 32) || !string_ok(realm, 64) ||
		    !string_ok(motd, LF_ONLINE_MAX_TEXT) || !lf_online_account_is_valid(account) ||
		    !string_ok(display, LF_ONLINE_MAX_DISPLAY_NAME) ||
		    !string_ok(token, LF_ONLINE_MAX_SECRET) || entity == 0 || hz == 0 || hz > 1000)
			return invalid(error, "bad welcome", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_REFUSE: {
		guint32 reason;
		const gchar *message;
		const gchar *version;
		guint32 protocol;

		g_variant_get(payload, "(u&s&su)", &reason, &message, &version, &protocol);
		(void)protocol;
		if (reason > LF_ONLINE_REFUSAL_CLIENT_MODS || !string_ok(message, LF_ONLINE_MAX_TEXT) ||
		    !string_ok(version, 32))
			return invalid(error, "bad refusal", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_STATE: {
		guint64 ack;
		gdouble x;
		gdouble y;
		gdouble z;
		const gchar *room;
		GVariant *page;
		gboolean ok;

		g_variant_get(payload, "(tddd&sm@" STATE_PAGE_TYPE ")", &ack, &x, &y, &z, &room, &page);
		(void)ack;
		ok = coord_ok(x) && coord_ok(y) && coord_ok(z) &&
		     (room[0] == '\0' || lf_online_room_key_parse(room, NULL, NULL, NULL));
		if (ok && page != NULL)
			ok = validate_page(page, error);
		else if (!ok)
			invalid(error, "bad state", opcode);
		g_clear_pointer(&page, g_variant_unref);
		return ok;
	}
	case LF_ONLINE_OPCODE_TRADE: {
		guint32 action;
		const gchar *target;
		gint64 number;
		GVariant *item;
		gboolean ok;

		g_variant_get(payload, "(u&sx@a{sv})", &action, &target, &number, &item);
		ok = action <= LF_TRADE_ACTION_CANCEL && (target[0] == '\0' ||
		     lf_online_account_is_valid(target)) && number >= 0 &&
		     number <= LF_ONLINE_MAX_COINS && dict_ok(item, 5);
		g_variant_unref(item);
		if (!ok)
			return invalid(error, "bad trade action", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_MARKET: {
		guint64 request;
		guint32 action;
		GVariant *args;
		gboolean ok;

		g_variant_get(payload, "(tu@a{sv})", &request, &action, &args);
		/* NOTIFY is the server's; RESOLVE and the gaps unit's order actions come after it */
		ok = request != 0 && action != LF_MARKET_ACTION_NOTIFY &&
		     action <= LF_MARKET_LAST_ACTION && dict_ok(args, 6);
		g_variant_unref(args);
		if (!ok)
			return invalid(error, "bad market request", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_TRADE_STATE: {
		guint64 id;
		guint32 state;
		const gchar *partner;
		const gchar *name;
		const gchar *message;
		GVariant *mine;
		GVariant *theirs;
		gint64 my_gold;
		gint64 their_gold;
		gboolean ok;

		g_variant_get(payload, "(tu&s&sx@" TRADE_ITEMS_TYPE "x@" TRADE_ITEMS_TYPE "bb&s)",
		              &id, &state, &partner, &name, &my_gold, &mine, &their_gold, &theirs,
		              NULL, NULL, &message);
		(void)id;
		ok = state <= LF_TRADE_STATE_CANCELLED && (partner[0] == '\0' ||
		     lf_online_account_is_valid(partner)) && string_ok(name, LF_ONLINE_MAX_DISPLAY_NAME) &&
		     string_ok(message, LF_ONLINE_MAX_TEXT) && my_gold >= 0 && their_gold >= 0 &&
		     trade_items_ok(mine) && trade_items_ok(theirs);
		g_variant_unref(mine);
		g_variant_unref(theirs);
		if (!ok)
			return invalid(error, "bad trade state", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_MARKET_REPLY: {
		guint64 request;
		guint32 action;
		guint32 status;
		GVariant *body;
		gboolean ok;

		g_variant_get(payload, "(tuu@a{sv})", &request, &action, &status, &body);
		(void)request;
		ok = action <= LF_MARKET_LAST_ACTION && status <= LF_MARKET_STATUS_FAILED &&
		     dict_ok(body, 8);
		g_variant_unref(body);
		if (!ok)
			return invalid(error, "bad market reply", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_CRAFT: {
		guint64 request;
		guint32 action;
		GVariant *args;
		gboolean ok;

		g_variant_get(payload, "(tu@a{sv})", &request, &action, &args);
		/* NOTIFY is the server's; RESOLVE comes after it */
		ok = request != 0 && action != LF_CRAFT_ACTION_NOTIFY && action <= LF_CRAFT_ACTION_IMPORT &&
		     dict_ok(args, 6);
		g_variant_unref(args);
		if (!ok)
			return invalid(error, "bad craft request", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_CRAFT_REPLY: {
		guint64 request;
		guint32 action;
		guint32 status;
		GVariant *body;
		gboolean ok;

		g_variant_get(payload, "(tuu@a{sv})", &request, &action, &status, &body);
		(void)request;
		ok = action <= LF_CRAFT_ACTION_IMPORT && status <= LF_MARKET_STATUS_FAILED && dict_ok(body, 8);
		g_variant_unref(body);
		if (!ok)
			return invalid(error, "bad craft reply", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_NOTICE: {
		guint32 kind;
		const gchar *text;

		g_variant_get(payload, "(u&s)", &kind, &text);
		if (kind > LF_ONLINE_NOTICE_SHUTDOWN || !string_ok(text, LF_ONLINE_MAX_TEXT))
			return invalid(error, "bad notice", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_APPEARANCE:
	case LF_ONLINE_OPCODE_CHAT:
	case LF_ONLINE_OPCODE_EMOTE:
	case LF_ONLINE_OPCODE_ROLL:
	case LF_ONLINE_OPCODE_SOCIAL:
	case LF_ONLINE_OPCODE_MODERATE:
	case LF_ONLINE_OPCODE_CHAT_LINE:
	case LF_ONLINE_OPCODE_EMOTE_SHOWN:
	case LF_ONLINE_OPCODE_ROLL_RESULT:
	case LF_ONLINE_OPCODE_ROSTER:
	case LF_ONLINE_OPCODE_PRESENCE:
	case LF_ONLINE_OPCODE_FRIENDS:
	case LF_ONLINE_OPCODE_SOCIAL_EVENT:
		return validate_presence(opcode, payload, error);
	/* M21 integration: the worn looks; the strings are checked here, the
	 * nicks and ids where they are used (an unknown one draws nothing) */
	/* the gaps unit (G4): a chat line with item links: the line as the
	 * plain one, at most LF_ONLINE_CHAT_MAX_LINKS links, each an item
	 * state (checked as a dictionary here, as an item by its reader) and
	 * a clean name */
	case LF_ONLINE_OPCODE_CHAT_LINKED:
	case LF_ONLINE_OPCODE_CHAT_LINKED_LINE: {
		g_autoptr(GVariant) line = NULL;
		g_autoptr(GVariant) links = NULL;
		GVariantIter iter;
		GVariant *link;
		gboolean linked;

		if (opcode == LF_ONLINE_OPCODE_CHAT_LINKED) {
			guint8 channel;
			const gchar *target;
			const gchar *text;

			g_variant_get(payload, "(y&s&s@aa{sv})", &channel, &target, &text, &links);
			line = g_variant_ref_sink(g_variant_new("(yss)", channel, target, text));
			if (!lf_online_validate(LF_ONLINE_OPCODE_CHAT, line, error))
				return FALSE;
		} else {
			guint8 channel;
			const gchar *sender;
			const gchar *target;
			const gchar *text;
			gint64 time;
			guint64 entity;

			g_variant_get(payload, "(y&s&s&sxt@aa{sv})", &channel, &sender, &target, &text, &time, &entity,
			              &links);
			line = g_variant_ref_sink(g_variant_new("(ysssxt)", channel, sender, target, text, time, entity));
			if (!lf_online_validate(LF_ONLINE_OPCODE_CHAT_LINE, line, error))
				return FALSE;
		}
		linked = g_variant_n_children(links) <= LF_ONLINE_CHAT_MAX_LINKS;
		g_variant_iter_init(&iter, links);
		while (linked && (link = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) state = NULL;
			const gchar *name;

			state = g_variant_lookup_value(link, "state", G_VARIANT_TYPE_VARDICT);
			linked = state != NULL && dict_ok(state, 4) && g_variant_lookup(link, "name", "&s", &name) &&
			         string_ok(name, 128);
			g_variant_unref(link);
		}
		if (!linked)
			return invalid(error, "bad chat links", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_LOOKS:
	case LF_ONLINE_OPCODE_PEER_LOOKS: {
		g_autoptr(GVariant) entries = NULL;
		GVariantIter iter;
		const gchar *slot;
		const gchar *look;

		entries = g_variant_get_child_value(payload, opcode == LF_ONLINE_OPCODE_LOOKS ? 0 : 1);
		if (g_variant_n_children(entries) > LF_ONLINE_MAX_LOOKS)
			return invalid(error, "too many looks", opcode);
		g_variant_iter_init(&iter, entries);
		while (g_variant_iter_next(&iter, "(&s&s)", &slot, &look))
			if (!string_ok(slot, LF_ONLINE_MAX_LOOK) || slot[0] == '\0' ||
			    !string_ok(look, LF_ONLINE_MAX_LOOK) || look[0] == '\0')
				return invalid(error, "bad look", opcode);
		return TRUE;
	}
	/* the gaps unit: the datagram channel */
	case LF_ONLINE_OPCODE_DATAGRAM_REQUEST:
		return TRUE;
	case LF_ONLINE_OPCODE_DATAGRAM_STATUS: {
		const gchar *why;
		guint32 status;

		g_variant_get(payload, "(u&s)", &status, &why);
		if (status > 1 || !string_ok(why, 256))
			return invalid(error, "bad datagram status", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_DATAGRAM_OFFER: {
		const gchar *identity;
		const gchar *authority;
		const gchar *certificate;
		const gchar *key;
		gint64 expires;
		guint16 port;
		guint8 family;

		g_variant_get(payload, "(q&s&s&s&sxy)", &port, &identity, &authority, &certificate, &key, &expires,
		              &family);
		(void)expires;
		if (family != 0 && family != 4 && family != 6)
			return invalid(error, "bad datagram family", opcode);
		/* port 0 refuses: everything else empty then */
		if (port == 0)
			return identity[0] == '\0' && authority[0] == '\0' && certificate[0] == '\0' && key[0] == '\0'
			       ? TRUE : invalid(error, "bad datagram refusal", opcode);
		if (!string_ok(identity, 253) || identity[0] == '\0' ||
		    !g_str_has_prefix(authority, "-----BEGIN CERTIFICATE-----") ||
		    !g_str_has_prefix(certificate, "-----BEGIN CERTIFICATE-----") ||
		    !g_str_has_prefix(key, "-----BEGIN ") || strlen(authority) > 4096 ||
		    strlen(certificate) > 4096 || strlen(key) > 4096)
			return invalid(error, "bad datagram offer", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_PARTY:
	case LF_ONLINE_OPCODE_VITALS:
	case LF_ONLINE_OPCODE_KILL:
	case LF_ONLINE_OPCODE_LOOT:
	case LF_ONLINE_OPCODE_PARTY_STATE:
	case LF_ONLINE_OPCODE_PARTY_EVENT:
	case LF_ONLINE_OPCODE_LOOT_ROLL:
	case LF_ONLINE_OPCODE_LOOT_AWARD:
	case LF_ONLINE_OPCODE_CREDIT:
		if (!lf_party_validate_payload(opcode, payload))
			return invalid(error, "bad group message", opcode);
		return TRUE;
	case LF_ONLINE_OPCODE_TARGET:
	case LF_ONLINE_OPCODE_MEMBER_TARGET:
		if (!lf_multibox_validate_payload(opcode, payload))
			return invalid(error, "bad target message", opcode);
		return TRUE;
	case LF_ONLINE_OPCODE_COMMAND:
	case LF_ONLINE_OPCODE_RULE:
	case LF_ONLINE_OPCODE_MODS:
	case LF_ONLINE_OPCODE_RULE_RESULT:
	case LF_ONLINE_OPCODE_COMMAND_RESULT:
		return validate_mods_message(opcode, payload, error);
	case LF_ONLINE_OPCODE_WORLD_ACTION:
	case LF_ONLINE_OPCODE_IMPORT:
	case LF_ONLINE_OPCODE_MAIL:
	case LF_ONLINE_OPCODE_CLOCK:
	case LF_ONLINE_OPCODE_WORLD_EVENT:
	case LF_ONLINE_OPCODE_CONTENTS:
	case LF_ONLINE_OPCODE_GRANT:
	case LF_ONLINE_OPCODE_RECEIPT:
	case LF_ONLINE_OPCODE_CHARACTER:
	case LF_ONLINE_OPCODE_CARD:
	case LF_ONLINE_OPCODE_MAILBOX:
	case LF_ONLINE_OPCODE_CLOUD:
	case LF_ONLINE_OPCODE_CLOUD_LIST:
	case LF_ONLINE_OPCODE_CLOUD_SAVE:
	case LF_ONLINE_OPCODE_WEATHER:
	case LF_ONLINE_OPCODE_JOURNEY:
	case LF_ONLINE_OPCODE_GUILDS:
	case LF_ONLINE_OPCODE_CARD_GUILDS:
	case LF_ONLINE_OPCODE_VAULT:
		/* U17.1: the shared world's content checks */
		if (!lf_world_validate_payload(opcode, payload))
			return invalid(error, "bad world message", opcode);
		return TRUE;
	case LF_ONLINE_OPCODE_ESTATE: {
		guint64 id;
		guint32 action;
		g_autoptr(GVariant) args = NULL;

		g_variant_get(payload, "(tu@a{sv})", &id, &action, &args);
		if (id == 0 || action > LF_ONLINE_ESTATE_ACTION_LAST ||
		    !lf_online_estate_args_valid(args, TRUE))
			return invalid(error, "bad estate request", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_ESTATE_REPLY: {
		guint64 id;
		guint32 action;
		guint32 status;
		g_autoptr(GVariant) result = NULL;

		g_variant_get(payload, "(tuu@a{sv})", &id, &action, &status, &result);
		if (id == 0 || action > LF_ONLINE_ESTATE_ACTION_LAST ||
		    status > LF_ONLINE_ESTATE_STATUS_LAST || !lf_online_estate_args_valid(result, FALSE))
			return invalid(error, "bad estate reply", opcode);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_FINDER:
	case LF_ONLINE_OPCODE_FINDER_STATE:
	case LF_ONLINE_OPCODE_FINDER_EVENT:
		/* U19.1: the group finder's content checks */
		if (!lf_finder_validate_payload(opcode, payload))
			return invalid(error, "bad finder message", opcode);
		return TRUE;
	case LF_ONLINE_OPCODE_PVP:
	case LF_ONLINE_OPCODE_PVP_STATE:
	case LF_ONLINE_OPCODE_PVP_EVENT:
	case LF_ONLINE_OPCODE_PVP_SCOREBOARD:
	case LF_ONLINE_OPCODE_PVP_RATINGS:
		/* U19.2: player against player */
		if (!lf_pvp_validate_payload(opcode, payload))
			return invalid(error, "bad pvp message", opcode);
		return TRUE;
	/* tab targeting: a known kind, an id with a kind and none without */
	case LF_ONLINE_OPCODE_TARGET_UNIT:
	case LF_ONLINE_OPCODE_UNIT_TARGET: {
		guint64 body;
		guint64 id;
		guint8 kind;

		body = 1;
		if (opcode == LF_ONLINE_OPCODE_TARGET_UNIT)
			g_variant_get(payload, "(yt)", &kind, &id);
		else
			g_variant_get(payload, "(tyt)", &body, &kind, &id);
		if (body == 0 || kind > LF_ONLINE_UNIT_TARGET_PLAYER ||
		    (kind == LF_ONLINE_UNIT_TARGET_NONE) != (id == 0))
			return invalid(error, "bad unit target", opcode);
		return TRUE;
	}
	default:
		return invalid(error, "unknown opcode", opcode);
	}
}

/* ------------------------------------------------------------------ */
/* Frames                                                             */

GBytes *
lf_online_encode(
	LfOnlineOpcode   opcode,
	guint64          sequence,
	GVariant        *payload,
	GError         **error
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GBytes) data = NULL;
	g_autoptr(GError) local = NULL;
	GBytes *frame;

	g_return_val_if_fail(payload != NULL, NULL);

	owned = g_variant_ref_sink(payload);
	if (!lf_online_validate((guint)opcode, owned, error))
		return NULL;
	if (sequence == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "online: zero sequence");
		return NULL;
	}

	normal = g_variant_get_normal_form(owned);
	data = g_variant_get_data_as_bytes(normal);
	if (g_bytes_get_size(data) > lf_online_opcode_get_limit((guint)opcode)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "online %s: payload too large",
		            lf_enum_to_nick(LF_TYPE_ONLINE_OPCODE, (gint)opcode));
		return NULL;
	}

	/* only state is compressed: it never mixes secrets with other data */
	frame = lrg_mmo_protocol_encode((guint)opcode, sequence, data,
	                                opcode == LF_ONLINE_OPCODE_STATE, &local);
	if (frame == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "online: %s", local->message);
	return frame;
}

GVariant *
lf_online_decode(
	GBytes   *frame,
	gboolean  from_client,
	guint    *opcode,
	guint64  *sequence,
	GError  **error
){
	g_autoptr(GBytes) data = NULL;
	g_autoptr(GVariant) payload = NULL;
	g_autoptr(GError) local = NULL;
	const OpcodeInfo *info;
	guint code;
	guint64 seq;

	g_return_val_if_fail(frame != NULL, NULL);

	code = 0;
	seq = 0;
	data = lrg_mmo_protocol_decode(frame, &code, &seq, &local);
	if (data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "online: bad frame: %s",
		            local != NULL ? local->message : "unknown");
		return NULL;
	}

	/* the opcode, its direction and its size before the payload is parsed */
	info = opcode_info(code);
	if (info == NULL || info->from_client != from_client) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "online: opcode %u not accepted here", code);
		return NULL;
	}
	if (seq == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "online: zero sequence");
		return NULL;
	}
	if (g_bytes_get_size(data) > info->limit) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "online %s: payload of %" G_GSIZE_FORMAT " bytes over the limit",
		            lf_enum_to_nick(LF_TYPE_ONLINE_OPCODE, (gint)code), g_bytes_get_size(data));
		return NULL;
	}

	/* the exact type in normal form: one valid encoding per message */
	payload = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE(info->signature),
	                                                      data, FALSE));
	if (!g_variant_is_normal_form(payload)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "online %s: payload not in normal form",
		            lf_enum_to_nick(LF_TYPE_ONLINE_OPCODE, (gint)code));
		return NULL;
	}
	if (!lf_online_validate(code, payload, error))
		return NULL;

	if (opcode != NULL)
		*opcode = code;
	if (sequence != NULL)
		*sequence = seq;
	return g_steal_pointer(&payload);
}

/* ------------------------------------------------------------------ */
/* Entity state                                                       */

GBytes *
lf_online_entity_state_new(
	LfOnlineEntityKind  kind,
	const gchar        *name,
	gdouble             yaw,
	guint32             flags
){
	g_autoptr(GVariant) state = NULL;

	state = g_variant_ref_sink(g_variant_new("(ysdu)", (guint8)kind,
	                                         name != NULL ? name : "",
	                                         isfinite(yaw) ? yaw : 0.0, flags));
	return g_variant_get_data_as_bytes(state);
}

gboolean
lf_online_entity_state_parse(
	GBytes              *state,
	LfOnlineEntityKind  *kind,
	gchar              **name,
	gdouble             *yaw,
	guint32             *flags
){
	g_autoptr(GVariant) value = NULL;
	guint8 k;
	const gchar *n;
	gdouble y;
	guint32 f;

	if (state == NULL)
		return FALSE;
	value = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE("(ysdu)"), state, FALSE));
	if (!g_variant_is_normal_form(value))
		return FALSE;
	g_variant_get(value, "(y&sdu)", &k, &n, &y, &f);
	if (k > LF_ONLINE_ENTITY_PROP || !string_ok(n, 64) || !isfinite(y))
		return FALSE;
	if (kind != NULL)
		*kind = (LfOnlineEntityKind)k;
	if (name != NULL)
		*name = g_strdup(n);
	if (yaw != NULL)
		*yaw = y;
	if (flags != NULL)
		*flags = f;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* M16 (U16.5): mod ids, commands, versions, requirements, rules      */

gboolean
lf_online_mod_id_is_valid(const gchar *id)
{
	gsize i;

	if (id == NULL || id[0] == '\0' || id[0] == '.' || strlen(id) > LF_ONLINE_MAX_MOD_ID)
		return FALSE;
	for (i = 0; id[i] != '\0'; i++) {
		if (!g_ascii_isalnum(id[i]) && id[i] != '_' && id[i] != '-' && id[i] != '.')
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_online_command_name_is_valid(const gchar *name)
{
	gsize i;

	if (name == NULL || !g_ascii_islower(name[0]) || strlen(name) > 32)
		return FALSE;
	for (i = 0; name[i] != '\0'; i++) {
		if (!g_ascii_islower(name[i]) && !g_ascii_isdigit(name[i]) && name[i] != '-' &&
		    name[i] != '_')
			return FALSE;
	}
	return TRUE;
}

gint
lf_online_mod_version_compare(
	const gchar *a,
	const gchar *b
){
	g_auto(GStrv) pa = NULL;
	g_auto(GStrv) pb = NULL;
	guint na;
	guint nb;
	guint i;

	pa = g_strsplit(a != NULL ? a : "", ".", 0);
	pb = g_strsplit(b != NULL ? b : "", ".", 0);
	na = g_strv_length(pa);
	nb = g_strv_length(pb);
	for (i = 0; i < MAX(na, nb); i++) {
		guint64 va;
		guint64 vb;

		va = 0;
		vb = 0;
		if (i < na && !g_ascii_string_to_unsigned(pa[i], 10, 0, G_MAXUINT32, &va, NULL))
			va = 0;
		if (i < nb && !g_ascii_string_to_unsigned(pb[i], 10, 0, G_MAXUINT32, &vb, NULL))
			vb = 0;
		if (va != vb)
			return va < vb ? -1 : 1;
	}
	return 0;
}

gboolean
lf_online_mod_requirement_parse(
	const gchar  *text,
	gchar       **id,
	gchar       **min_version
){
	g_auto(GStrv) parts = NULL;
	g_autofree gchar *copy = NULL;
	gsize i;

	if (id != NULL)
		*id = NULL;
	if (min_version != NULL)
		*min_version = NULL;
	if (text == NULL || strlen(text) > 128)
		return FALSE;
	copy = g_strstrip(g_strdup(text));
	parts = g_strsplit(copy, ">=", 2);
	g_strstrip(parts[0]);
	if (!lf_online_mod_id_is_valid(parts[0]))
		return FALSE;
	if (parts[1] != NULL) {
		g_strstrip(parts[1]);
		/* a version: digits and dots, starting with a digit */
		if (!g_ascii_isdigit(parts[1][0]) || strlen(parts[1]) > 32)
			return FALSE;
		for (i = 0; parts[1][i] != '\0'; i++) {
			if (!g_ascii_isdigit(parts[1][i]) && parts[1][i] != '.')
				return FALSE;
		}
	}
	if (id != NULL)
		*id = g_strdup(parts[0]);
	if (min_version != NULL && parts[1] != NULL)
		*min_version = g_strdup(parts[1]);
	return TRUE;
}

gboolean
lf_online_rule_is_valid(const gchar *hook)
{
	gint point;

	if (hook == NULL || !g_str_has_prefix(hook, "formula-") ||
	    g_strcmp0(hook, "formula-move-speed") == 0)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_HOOK_POINT, hook, &point))
		return FALSE;
	return point >= 0 && point < LF_HOOK_LAST && lf_formula_hooks_is_formula((LfHookPoint)point);
}
