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
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_TRADE, "trade"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MARKET, "market"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_TRADE_STATE, "trade-state"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_MARKET_REPLY, "market-reply"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CRAFT, "craft"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_OPCODE_CRAFT_REPLY, "craft-reply"))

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
	G_DEFINE_ENUM_VALUE(LF_ONLINE_REFUSAL_INVALID_NAME, "invalid-name"))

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
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ENTITY_OBJECT, "object"))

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
	/* M18 (U18.1): trade and the auction houses; an item state is a few
	 * hundred bytes, a browse page fifty listings */
	{ LF_ONLINE_OPCODE_TRADE,   "(usxa{sv})",  MARKET_ITEM_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_MARKET,  "(tua{sv})",   MARKET_ITEM_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_TRADE_STATE, "(tussx" TRADE_ITEMS_TYPE "x" TRADE_ITEMS_TYPE "bbs)",
	  2 * LF_TRADE_MAX_ITEMS * MARKET_ITEM_LIMIT + 4096, FALSE },
	{ LF_ONLINE_OPCODE_MARKET_REPLY, "(tuua{sv})", 512 * 1024, FALSE },
	/* M18 (U18.2): professions and crafting orders */
	{ LF_ONLINE_OPCODE_CRAFT,   "(tua{sv})",   MARKET_ITEM_LIMIT, TRUE },
	{ LF_ONLINE_OPCODE_CRAFT_REPLY, "(tuua{sv})", 512 * 1024, FALSE }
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
		if (!parse_pixel(&p, &x, &y) || *p != '\0')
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
		if (reason > LF_ONLINE_REFUSAL_INVALID_NAME || !string_ok(message, LF_ONLINE_MAX_TEXT) ||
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
		/* NOTIFY is the server's; RESOLVE comes after it */
		ok = request != 0 && action != LF_MARKET_ACTION_NOTIFY &&
		     action <= LF_MARKET_ACTION_RESOLVE && dict_ok(args, 6);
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
		ok = action <= LF_MARKET_ACTION_RESOLVE && status <= LF_MARKET_STATUS_FAILED &&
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
		ok = request != 0 && action != LF_CRAFT_ACTION_NOTIFY && action <= LF_CRAFT_ACTION_RESOLVE &&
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
		ok = action <= LF_CRAFT_ACTION_RESOLVE && status <= LF_MARKET_STATUS_FAILED && dict_ok(body, 8);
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
	if (k > LF_ONLINE_ENTITY_OBJECT || !string_ok(n, 64) || !isfinite(y))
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
