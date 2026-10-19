/*
 * lf-online-world.c - the shared world's messages and the client's view
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  The content checks of the world messages (both
 * directions: the server never acts on a malformed request, the client
 * never shows a malformed answer) and #LfOnlineWorld, which keeps what
 * the server told the client: the realm clock, the realm character, the
 * last card, mailbox and contents, the receipts.
 */

#include "librefall.h"
#include "online/lf-feature-online-private.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfWorldAction, lf_world_action,
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_ATTACK, "attack"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_USE, "use"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_OPEN, "open"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_TAKE, "take"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_REST, "rest"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_STOP_REST, "stop-rest"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_INSPECT, "inspect"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_EQUIP, "equip"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_UNEQUIP, "unequip"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_MAIL_LIST, "mail-list"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_MAIL_TAKE, "mail-take"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_CHARACTER, "character"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_TRAVEL, "travel"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_STOP_TRAVEL, "stop-travel"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_PICK, "pick"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_BASH, "bash"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_HEAL, "heal"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_TAUNT, "taunt"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_BOTS, "bots"),

	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_SHOOT, "shoot"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_CAST, "cast"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_RAID, "raid"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_CONTENT, "content"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_SPIRIT, "spirit"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_REVENANT, "revenant"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_VAULT_LIST, "vault-list"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_VAULT_PUT, "vault-put"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_VAULT_TAKE, "vault-take"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_SHIP, "ship"))

G_DEFINE_ENUM_TYPE(LfWorldEventKind, lf_world_event_kind,
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_HIT, "hit"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_DAMAGED, "damaged"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_MISSED, "missed"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_KILLED, "killed"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_DIED, "died"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_RESPAWNED, "respawned"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_TAKEN, "taken"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_RESTING, "resting"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_HEALED, "healed"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_RENOWN, "renown"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_MAIL, "mail"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_SCHEDULED, "scheduled"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_REFUSED, "refused"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_IMPORTED, "imported"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_SENT, "sent"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_TRAVELLING, "travelling"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_ARRIVED, "arrived"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_DEPARTED, "departed"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_CLOUD, "cloud"),

	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_SHOT, "shot"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_SPELL, "spell"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_RAID, "raid"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_MOUNT, "mount"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_RAID_SITE, "raid-site"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_PLANE, "plane"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_TOWN, "town"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_CONTENT, "content"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_SKILL, "skill"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_SPIRIT, "spirit"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_CRIME, "crime"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_REVENANT, "revenant"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_ROOM, "room"))

G_DEFINE_ENUM_TYPE(LfWorldCloudOp, lf_world_cloud_op,
	G_DEFINE_ENUM_VALUE(LF_WORLD_CLOUD_LIST, "list"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_CLOUD_PUT, "put"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_CLOUD_GET, "get"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_CLOUD_DELETE, "delete"))

#define WORLD_KEY "lf-online-world"

/* the most receipts the client keeps of one session */
#define MAX_RECEIPTS (256)

/* ------------------------------------------------------------------ */
/* Validation                                                         */

static gboolean
text_ok(
	const gchar *text,
	gsize        limit
){
	return text != NULL && strlen(text) <= limit && g_utf8_validate(text, -1, NULL);
}

static gboolean
receipt_ok(GVariant *receipt)
{
	g_autoptr(GVariant) mac = NULL;
	const gchar *kind;
	const gchar *body;
	guint64 serial;
	gint64 time;

	g_variant_get(receipt, "(&stx&s@ay)", &kind, &serial, &time, &body, &mac);
	(void)time;
	return text_ok(kind, 32) && kind[0] != '\0' && serial != 0 && text_ok(body, 1024) &&
	       g_variant_get_size(mac) == 32;
}

/* a(syuay) or a(tsyu)-like item lists: names, tiers, sizes */
static gboolean
items_ok(
	GVariant *items,
	gsize     max,
	gboolean  with_state
){
	GVariantIter iter;
	GVariant *child;
	gboolean ok;

	if (g_variant_n_children(items) > max)
		return FALSE;
	ok = TRUE;
	g_variant_iter_init(&iter, items);
	while (ok && (child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = child;
		g_autoptr(GVariant) name = NULL;
		g_autoptr(GVariant) tier = NULL;
		gsize offset;

		/* (syuay) or (tsyu[b]): the name is the first string field */
		offset = g_variant_get_type_string(owned)[1] == 's' ? 0 : 1;
		name = g_variant_get_child_value(owned, offset);
		tier = g_variant_get_child_value(owned, offset + 1);
		ok = text_ok(g_variant_get_string(name, NULL), 64) &&
		     g_variant_get_byte(tier) <= LF_ITEM_TIER_ARTIFACT;
		if (ok && with_state) {
			g_autoptr(GVariant) state = NULL;

			state = g_variant_get_child_value(owned, offset + 3);
			ok = g_variant_get_size(state) >= 1 &&
			     g_variant_get_size(state) <= LF_PARTY_ITEM_STATE_LIMIT;
		}
	}
	return ok;
}

/* ------------------------------------------------------------------ */
/* Spells on the wire (U17.5)                                         */

/* the nick of @value of the enum @type, NULL when it has none */
static const gchar *
enum_nick(
	GType type,
	gint  value
){
	GEnumClass *klass;
	GEnumValue *found;
	const gchar *nick;

	klass = (GEnumClass *)g_type_class_ref(type);
	found = g_enum_get_value(klass, value);
	nick = found != NULL ? found->value_nick : NULL;
	g_type_class_unref(klass);
	return nick;
}

/* the value of the nick @nick of the enum @type; FALSE when unknown */
static gboolean
enum_value(
	GType        type,
	const gchar *nick,
	gint        *out
){
	GEnumClass *klass;
	GEnumValue *found;

	klass = (GEnumClass *)g_type_class_ref(type);
	found = g_enum_get_value_by_nick(klass, nick);
	if (found != NULL)
		*out = found->value;
	g_type_class_unref(klass);
	return found != NULL;
}

gchar *
lf_world_spell_to_text(const LfEffectBundleSettings *spell)
{
	g_autoptr(GString) text = NULL;
	const gchar *target;
	const gchar *element;
	guint count;
	guint i;

	g_return_val_if_fail(spell != NULL, NULL);

	count = lf_effect_bundle_settings_get_effect_count(spell);
	target = enum_nick(LF_TYPE_EFFECT_TARGET, (gint)spell->target);
	element = enum_nick(LF_TYPE_EFFECT_ELEMENT, (gint)spell->element);
	if (count == 0 || count > LF_WORLD_SPELL_MAX_EFFECTS || target == NULL || element == NULL)
		return NULL;
	text = g_string_new(NULL);
	g_string_append_printf(text, "%s;%s", target, element);
	for (i = 0; i < count; i++) {
		const LfEffectEntry *entry;
		const LfEffectSettings *e;

		entry = lf_effect_bundle_settings_get_effect(spell, i);
		e = &entry->settings;
		g_string_append_printf(text, ";%s:%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", entry->key,
		                       e->duration_base, e->duration_plus, e->duration_per_level,
		                       e->chance_base, e->chance_plus, e->chance_per_level,
		                       e->magnitude_base_min, e->magnitude_base_max,
		                       e->magnitude_plus_min, e->magnitude_plus_max,
		                       e->magnitude_per_level);
	}
	if (text->len > LF_WORLD_SPELL_MAX_TEXT)
		return NULL;
	return g_string_free(g_steal_pointer(&text), FALSE);
}

/* an effect key: 1 .. 48 of letters, digits, '-' and '_' */
static gboolean
spell_key_ok(const gchar *key)
{
	gsize n;

	n = strlen(key);
	if (n == 0 || n > 48)
		return FALSE;
	for (; *key != '\0'; key++)
		if (!g_ascii_isalnum(*key) && *key != '-' && *key != '_')
			return FALSE;
	return TRUE;
}

LfEffectBundleSettings *
lf_world_spell_from_text(
	const gchar  *text,
	GError      **error
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_auto(GStrv) parts = NULL;
	gint target;
	gint element;
	guint n;
	guint i;

	g_return_val_if_fail(text != NULL, NULL);

	parts = g_strsplit(text, ";", 0);
	n = g_strv_length(parts);
	if (strlen(text) > LF_WORLD_SPELL_MAX_TEXT || n < 3 || n > 2 + LF_WORLD_SPELL_MAX_EFFECTS ||
	    !enum_value(LF_TYPE_EFFECT_TARGET, parts[0], &target) ||
	    target == (gint)LF_EFFECT_TARGET_NONE ||
	    !enum_value(LF_TYPE_EFFECT_ELEMENT, parts[1], &element)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a spell: %s", text);
		return NULL;
	}
	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, (LfEffectTarget)target,
	                                      (LfEffectElement)element);
	for (i = 2; i < n; i++) {
		g_auto(GStrv) numbers = NULL;
		LfEffectSettings settings;
		gint values[11];
		gchar *colon;
		guint k;

		colon = strchr(parts[i], ':');
		if (colon == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an effect without settings");
			return NULL;
		}
		*colon = '\0';
		numbers = g_strsplit(colon + 1, ",", 0);
		if (!spell_key_ok(parts[i]) || g_strv_length(numbers) != 11) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a malformed effect");
			return NULL;
		}
		for (k = 0; k < 11; k++) {
			gint64 v;

			if (!g_ascii_string_to_signed(numbers[k], 10, -1000, 1000, &v, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an effect setting is not -1000 .. 1000");
				return NULL;
			}
			values[k] = (gint)v;
		}
		settings.duration_base = values[0];
		settings.duration_plus = values[1];
		settings.duration_per_level = values[2];
		settings.chance_base = values[3];
		settings.chance_plus = values[4];
		settings.chance_per_level = values[5];
		settings.magnitude_base_min = values[6];
		settings.magnitude_base_max = values[7];
		settings.magnitude_plus_min = values[8];
		settings.magnitude_plus_max = values[9];
		settings.magnitude_per_level = values[10];
		lf_effect_bundle_settings_add_effect(spell, parts[i], &settings);
	}
	return g_steal_pointer(&spell);
}

gboolean
lf_world_validate_payload(
	guint     opcode,
	GVariant *payload
){
	g_return_val_if_fail(payload != NULL, FALSE);

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_WORLD_ACTION: {
		guint8 action;
		guint64 target;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(yt&su)", &action, &target, &text, &number);
		/* the gaps unit (G4): a vault move names its item and its intent */
		if (action == LF_WORLD_ACTION_VAULT_LIST)
			return target == 0 && text[0] == '\0';
		if (action == LF_WORLD_ACTION_VAULT_PUT || action == LF_WORLD_ACTION_VAULT_TAKE)
			return target != 0 && lf_online_account_is_valid(text);
		if (action == LF_WORLD_ACTION_TRAVEL)
			return (target >> 32) < (guint64)LF_WORLD_MAP_WIDTH &&
			       (target & 0xffffffffu) < (guint64)LF_WORLD_MAP_HEIGHT &&
			       (number >> 8) >= 1 && (number >> 8) <= LF_WORLD_TRAVEL_MAX_MINUTES &&
			       (number & 0xffu) <= (LF_WORLD_TRAVEL_CAUTIOUS | LF_WORLD_TRAVEL_INN |
			                            LF_WORLD_TRAVEL_SHIP) &&
			       text_ok(text, LF_ONLINE_MAX_DISPLAY_NAME * 2);
		if (action == LF_WORLD_ACTION_BOTS)
			return number <= 64 && text_ok(text, 128);
		/* U17.5: a cast carries its spell; the server parses it again */
		if (action == LF_WORLD_ACTION_CAST) {
			g_autoptr(LfEffectBundleSettings) spell = NULL;

			if (!text_ok(text, LF_WORLD_SPELL_MAX_TEXT))
				return FALSE;
			spell = lf_world_spell_from_text(text, NULL);
			return spell != NULL;
		}
		if (action == LF_WORLD_ACTION_SHOOT)
			return text[0] == '\0' && target != 0;
		if (action == LF_WORLD_ACTION_RAID)
			return text_ok(text, 64);
		/* M19 (U19.4): a command of the big content, a number for a claim's count */
		if (action == LF_WORLD_ACTION_CONTENT)
			return number <= 1000000 && text[0] != '\0' && text_ok(text, 160);
		/* the gaps unit G5: a step of the realm's spirit death */
		if (action == LF_WORLD_ACTION_SPIRIT)
			return lf_world_spirit_request_is_valid(text);
		/* the gaps unit G5: a revenant's record; the server parses it again */
		if (action == LF_WORLD_ACTION_REVENANT)
			return text[0] != '\0' && text_ok(text, 160);
		/* G1: the owned ship, 0 or 1 */
		if (action == LF_WORLD_ACTION_SHIP)
			return number <= 1 && text[0] == '\0' && target == 0;
		return action <= LF_WORLD_ACTION_TAUNT && text_ok(text, LF_ONLINE_MAX_DISPLAY_NAME * 2);
	}
	/* the gaps unit (G4): the bank vault, items as an inventory's */
	case LF_ONLINE_OPCODE_VAULT: {
		g_autoptr(GVariant) items = NULL;

		g_variant_get(payload, "(@a(tsyuay))", &items);
		return items_ok(items, LF_WORLD_VAULT_SLOTS, TRUE);
	}
	/* the gaps unit (G4): guilds, bounded and clean */
	case LF_ONLINE_OPCODE_GUILDS:
	case LF_ONLINE_OPCODE_CARD_GUILDS: {
		g_autoptr(GVariant) entries = NULL;
		GVariantIter iter;
		const gchar *head;
		const gchar *name;
		const gchar *title;
		guint32 rank;
		gboolean ok;

		if (opcode == LF_ONLINE_OPCODE_GUILDS) {
			guint32 version;

			g_variant_get(payload, "(u@a(sus))", &version, &entries);
			ok = version >= 1 && version <= 1000;
		} else {
			g_variant_get(payload, "(&s@a(sus))", &head, &entries);
			ok = text_ok(head, LF_ONLINE_MAX_DISPLAY_NAME);
		}
		ok = ok && g_variant_n_children(entries) <= LF_WORLD_MAX_GUILDS;
		g_variant_iter_init(&iter, entries);
		while (ok && g_variant_iter_next(&iter, "(&su&s)", &name, &rank, &title))
			ok = name[0] != '\0' && text_ok(name, LF_WORLD_MAX_GUILD_TEXT) &&
			     text_ok(title, LF_WORLD_MAX_GUILD_TEXT) && rank <= LF_WORLD_MAX_GUILD_RANK;
		return ok;
	}
	case LF_ONLINE_OPCODE_IMPORT: {
		g_autoptr(GVariant) attributes = NULL;
		g_autoptr(GVariant) skills = NULL;
		g_autoptr(GVariant) items = NULL;
		const gchar *name;
		const gchar *class_name;
		guint32 level;
		guint32 health;
		guint32 max_health;
		guint32 gold;

		g_variant_get(payload, "(&s&suuuu@ay@ay@a(syuay))", &name, &class_name, &level, &health,
		              &max_health, &gold, &attributes, &skills, &items);
		return text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME) && name[0] != '\0' &&
		       text_ok(class_name, 32) && level >= 1 && health <= max_health &&
		       max_health <= LF_PARTY_MAX_VITAL && gold <= LF_WORLD_MAX_GOLD &&
		       g_variant_get_size(attributes) == LF_WORLD_ATTRIBUTES &&
		       g_variant_get_size(skills) == LF_WORLD_SKILLS &&
		       items_ok(items, LF_WORLD_IMPORT_ITEMS, TRUE);
	}
	case LF_ONLINE_OPCODE_MAIL: {
		g_autoptr(GVariant) ids = NULL;
		const gchar *recipient;
		const gchar *subject;
		const gchar *text;
		guint32 gold;

		g_variant_get(payload, "(&s&s&su@at)", &recipient, &subject, &text, &gold, &ids);
		return text_ok(recipient, LF_ONLINE_MAX_ACCOUNT) && recipient[0] != '\0' &&
		       text_ok(subject, 64) && text_ok(text, 1024) && gold <= LF_WORLD_MAX_GOLD &&
		       g_variant_n_children(ids) <= LF_WORLD_MAIL_ITEMS;
	}
	case LF_ONLINE_OPCODE_CLOCK: {
		guint64 seconds;
		gint64 now;
		gdouble scale;

		g_variant_get(payload, "(txd)", &seconds, &now, &scale);
		(void)seconds;
		(void)now;
		return isfinite(scale) && scale >= 0.0 && scale <= 1000.0;
	}
	case LF_ONLINE_OPCODE_WORLD_EVENT: {
		guint8 kind;
		guint64 entity;
		const gchar *name;
		const gchar *text;
		gint32 number;

		g_variant_get(payload, "(yt&s&si)", &kind, &entity, &name, &text, &number);
		(void)entity;
		(void)number;
		return kind <= LF_WORLD_EVENT_ROOM && text_ok(name, 64) && text_ok(text, 1024);
	}
	case LF_ONLINE_OPCODE_CONTENTS: {
		g_autoptr(GVariant) items = NULL;
		guint64 container;
		guint32 gold;

		g_variant_get(payload, "(tu@a(tsyuay))", &container, &gold, &items);
		return container != 0 && gold <= LF_WORLD_MAX_GOLD && items_ok(items, 64, TRUE);
	}
	case LF_ONLINE_OPCODE_GRANT: {
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) receipt = NULL;
		guint64 id;
		const gchar *name;
		guint8 tier;
		guint32 value;

		g_variant_get(payload, "(t&syu@ay@" LF_WORLD_RECEIPT_TYPE ")", &id, &name, &tier, &value,
		              &state, &receipt);
		return text_ok(name, 64) && tier <= LF_ITEM_TIER_ARTIFACT &&
		       g_variant_get_size(state) <= LF_PARTY_ITEM_STATE_LIMIT &&
		       (id != 0 || g_variant_get_size(state) == 0) &&
		       (id == 0 || g_variant_get_size(state) > 0) && receipt_ok(receipt);
	}
	case LF_ONLINE_OPCODE_RECEIPT:
		return receipt_ok(payload);
	case LF_ONLINE_OPCODE_CHARACTER: {
		g_autoptr(GVariant) items = NULL;
		const gchar *name;
		const gchar *class_name;
		guint32 level;
		guint32 health;
		guint32 max_health;
		guint32 gold;
		gint32 renown;
		guint32 kills;
		guint32 deaths;
		gboolean imported;

		g_variant_get(payload, "(&s&suuuuiuub@a(tsyub))", &name, &class_name, &level, &health,
		              &max_health, &gold, &renown, &kills, &deaths, &imported, &items);
		(void)kills;
		(void)deaths;
		(void)imported;
		return text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME) && text_ok(class_name, 32) &&
		       health <= max_health && gold <= LF_WORLD_MAX_GOLD && renown >= 0 &&
		       items_ok(items, 256, FALSE);
	}
	case LF_ONLINE_OPCODE_CARD: {
		g_autoptr(GVariant) gear = NULL;
		const gchar *display;
		const gchar *name;
		const gchar *class_name;
		guint32 level;
		gint32 renown;
		guint32 kills;
		guint32 deaths;

		g_variant_get(payload, "(&s&s&suiuu@a(syu))", &display, &name, &class_name, &level,
		              &renown, &kills, &deaths, &gear);
		(void)level;
		(void)kills;
		(void)deaths;
		return text_ok(display, LF_ONLINE_MAX_DISPLAY_NAME) &&
		       text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME) && text_ok(class_name, 32) &&
		       renown >= 0 && items_ok(gear, 16, FALSE);
	}
	case LF_ONLINE_OPCODE_MAILBOX: {
		g_autoptr(GVariant) letters = NULL;
		GVariantIter iter;
		guint64 id;
		const gchar *from;
		const gchar *subject;
		const gchar *text;
		guint32 gold;
		gint64 sent;
		GVariant *items;
		gboolean ok;

		g_variant_get(payload, "(@a(tsssuxa(tsyu)))", &letters);
		if (g_variant_n_children(letters) > LF_SERVER_WORLD_MAILBOX)
			return FALSE;
		ok = TRUE;
		g_variant_iter_init(&iter, letters);
		while (ok && g_variant_iter_next(&iter, "(t&s&s&sux@a(tsyu))", &id, &from, &subject, &text,
		                                 &gold, &sent, &items)) {
			(void)sent;
			ok = id != 0 && text_ok(from, LF_ONLINE_MAX_DISPLAY_NAME) && text_ok(subject, 64) &&
			     text_ok(text, 1024) && gold <= LF_WORLD_MAX_GOLD &&
			     items_ok(items, LF_WORLD_MAIL_ITEMS, FALSE);
			g_variant_unref(items);
		}
		return ok;
	}
	case LF_ONLINE_OPCODE_CLOUD: {
		g_autoptr(GVariant) data = NULL;
		const gchar *slot;
		guint32 index;
		guint32 count;
		guint8 op;

		g_variant_get(payload, "(y&suu@ay)", &op, &slot, &index, &count, &data);
		if (op > LF_WORLD_CLOUD_DELETE || g_variant_get_size(data) > LF_WORLD_CLOUD_CHUNK)
			return FALSE;
		/* only a put carries a save, in chunks; every op but list names a slot */
		if ((op == LF_WORLD_CLOUD_PUT) != (g_variant_get_size(data) > 0))
			return FALSE;
		if (op == LF_WORLD_CLOUD_PUT ? (count == 0 || count > LF_WORLD_CLOUD_CHUNKS || index >= count)
		                             : (count != 0 || index != 0))
			return FALSE;
		return op == LF_WORLD_CLOUD_LIST ? slot[0] == '\0'
		                                 : lf_save_game_is_valid_slot_name(slot);
	}
	case LF_ONLINE_OPCODE_CLOUD_LIST: {
		g_autoptr(GVariant) slots = NULL;
		GVariantIter iter;
		const gchar *slot;
		const gchar *character;
		gint64 saved;
		guint32 format;
		guint32 size;
		gboolean ok;

		g_variant_get(payload, "(@a(sxsuu))", &slots);
		if (g_variant_n_children(slots) > LF_WORLD_CLOUD_SLOTS)
			return FALSE;
		ok = TRUE;
		g_variant_iter_init(&iter, slots);
		while (ok && g_variant_iter_next(&iter, "(&sx&suu)", &slot, &saved, &character, &format,
		                                 &size)) {
			(void)saved;
			(void)format;
			ok = lf_save_game_is_valid_slot_name(slot) && text_ok(character, 64) &&
			     size <= LF_WORLD_CLOUD_LIMIT;
		}
		return ok;
	}
	case LF_ONLINE_OPCODE_CLOUD_SAVE: {
		g_autoptr(GVariant) data = NULL;
		const gchar *slot;
		gint64 saved;
		guint32 index;
		guint32 count;

		g_variant_get(payload, "(&sxuu@ay)", &slot, &saved, &index, &count, &data);
		(void)saved;
		return lf_save_game_is_valid_slot_name(slot) && g_variant_get_size(data) > 0 &&
		       g_variant_get_size(data) <= LF_WORLD_CLOUD_CHUNK && count >= 1 &&
		       count <= LF_WORLD_CLOUD_CHUNKS && index < count;
	}
	case LF_ONLINE_OPCODE_WEATHER: {
		g_autoptr(GVariant) slots = NULL;
		const guint8 *values;
		gsize n;
		gint64 day;
		guint i;

		g_variant_get(payload, "(x@ay)", &day, &slots);
		values = (const guint8 *)g_variant_get_fixed_array(slots, &n, 1);
		if (day < 0 || n != LF_WORLD_WEATHER_SLOTS)
			return FALSE;
		for (i = 0; i < n; i++)
			if (values[i] >= LF_WEATHER_TYPE_COUNT)
				return FALSE;
		return TRUE;
	}
	case LF_ONLINE_OPCODE_JOURNEY: {
		guint64 planned;
		guint64 arrival;
		const gchar *name;
		guint32 minutes;
		guint32 gold;
		gboolean interrupted;

		g_variant_get(payload, "(tt&suub)", &planned, &arrival, &name, &minutes, &gold, &interrupted);
		(void)interrupted;
		return (planned >> 32) < (guint64)LF_WORLD_MAP_WIDTH &&
		       (planned & 0xffffffffu) < (guint64)LF_WORLD_MAP_HEIGHT &&
		       (arrival >> 32) < (guint64)LF_WORLD_MAP_WIDTH &&
		       (arrival & 0xffffffffu) < (guint64)LF_WORLD_MAP_HEIGHT &&
		       minutes <= LF_WORLD_TRAVEL_MAX_MINUTES && gold <= LF_WORLD_MAX_GOLD &&
		       text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME * 2);
	}
	default:
		return FALSE;
	}
}

/* ------------------------------------------------------------------ */
/* Cloud saves travel and are stored as zlib                          */

/* runs @converter over @data; NULL with LF_ERROR_INVALID_DATA past @limit */
static GBytes *
convert_bytes(
	GConverter  *converter,
	GBytes      *data,
	gsize        limit,
	GError     **error
){
	g_autoptr(GByteArray) out = NULL;
	const guint8 *in;
	gsize in_left;
	guint8 buffer[16384];

	out = g_byte_array_new();
	in = (const guint8 *)g_bytes_get_data(data, &in_left);
	for (;;) {
		g_autoptr(GError) local = NULL;
		GConverterResult result;
		gsize read;
		gsize written;

		read = 0;
		written = 0;
		result = g_converter_convert(converter, in, in_left, buffer, sizeof(buffer),
		                             G_CONVERTER_INPUT_AT_END, &read, &written, &local);
		if (result == G_CONVERTER_ERROR) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "cloud save: %s",
			            local->message);
			return NULL;
		}
		in += read;
		in_left -= read;
		if (out->len + written > limit) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "cloud save: larger than %" G_GSIZE_FORMAT " bytes", limit);
			return NULL;
		}
		g_byte_array_append(out, buffer, (guint)written);
		if (result == G_CONVERTER_FINISHED)
			break;
		if (read == 0 && written == 0 && in_left == 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "cloud save: truncated");
			return NULL;
		}
	}
	return g_byte_array_free_to_bytes(g_steal_pointer(&out));
}

GBytes *
lf_world_cloud_compress(
	GBytes  *data,
	GError **error
){
	g_autoptr(GZlibCompressor) compressor = NULL;

	g_return_val_if_fail(data != NULL, NULL);

	compressor = g_zlib_compressor_new(G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 9);
	return convert_bytes(G_CONVERTER(compressor), data, LF_WORLD_CLOUD_RAW_LIMIT, error);
}

GBytes *
lf_world_cloud_decompress(
	GBytes  *data,
	gsize    limit,
	GError **error
){
	g_autoptr(GZlibDecompressor) decompressor = NULL;

	g_return_val_if_fail(data != NULL, NULL);

	if (g_bytes_get_size(data) == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "cloud save: empty");
		return NULL;
	}
	decompressor = g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_ZLIB);
	return convert_bytes(G_CONVERTER(decompressor), data, limit, error);
}

gchar *
lf_world_receipt_get_field(
	GVariant    *receipt,
	const gchar *field
){
	g_auto(GStrv) pairs = NULL;
	const gchar *body;
	gsize length;
	guint i;

	g_return_val_if_fail(receipt != NULL && field != NULL, NULL);

	if (!g_variant_is_of_type(receipt, G_VARIANT_TYPE(LF_WORLD_RECEIPT_TYPE)))
		return NULL;
	g_variant_get_child(receipt, 3, "&s", &body);
	pairs = g_strsplit(body, ";", -1);
	length = strlen(field);
	for (i = 0; pairs[i] != NULL; i++)
		if (strncmp(pairs[i], field, length) == 0 && pairs[i][length] == '=')
			return g_strdup(pairs[i] + length + 1);
	return NULL;
}

gchar *
lf_world_text_get_field(
	const gchar *text,
	const gchar *field
){
	g_auto(GStrv) pairs = NULL;
	gsize length;
	guint i;

	g_return_val_if_fail(field != NULL, NULL);

	if (text == NULL)
		return NULL;
	pairs = g_strsplit(text, ";", -1);
	length = strlen(field);
	for (i = 0; pairs[i] != NULL; i++)
		if (strncmp(pairs[i], field, length) == 0 && pairs[i][length] == '=')
			return g_strdup(pairs[i] + length + 1);
	return NULL;
}

gboolean
lf_world_spirit_request_is_valid(const gchar *text)
{
	static const gchar *const requests[] = {
		"release", "corpse", "healer", "accept", "decline", "offer", "rejoin", "state", NULL
	};

	return text != NULL && g_strv_contains(requests, text);
}

/* ------------------------------------------------------------------ */
/* LfOnlineWorld                                                      */

struct _LfOnlineWorld {
	GObject         parent_instance;
	LfOnlineClient *client;      /* weak */
	gchar          *run_room;    /* G1: the exterior room the realm said it runs */
	gulong          message_id;
	gulong          state_id;
	gboolean        has_clock;
	guint64         clock_seconds;
	gint64          clock_at_us; /* monotonic, when it arrived */
	gdouble         scale;
	GVariant       *character;
	GVariant       *card;
	GVariant       *card_guilds;   /* the gaps unit (G4) */
	GVariant       *vault;         /* the gaps unit (G4): a(tsyuay) */
	GVariant       *mailbox;
	GVariant       *contents;
	guint64         contents_of;
	GPtrArray      *receipts;    /* GVariant* */
	gint            renown;
	gboolean        dead;
	gboolean        resting;
	gboolean        travelling;
	GVariant       *cloud_list;
	/* a cloud save arriving in chunks */
	gchar          *chunk_slot;
	GByteArray     *chunks;
	guint           chunk_next;
	/* the realm's weather */
	gboolean        has_weather;
	gint64          weather_day;
	guint8          weather[LF_WORLD_WEATHER_SLOTS];
	/* M19: the raids that stand and the towns' damage */
	GHashTable     *raids;       /* GUINT id -> LfRaid* */
	GHashTable     *towns;       /* room key -> GArray* of gint building keys */
	GHashTable     *sigils;      /* plane room key -> gdouble[3] the sigil stone */
};

G_DEFINE_FINAL_TYPE(LfOnlineWorld, lf_online_world, G_TYPE_OBJECT)

enum {
	SIGNAL_EVENT,
	SIGNAL_GRANTED,
	SIGNAL_CLOCK,
	SIGNAL_CHANGED,
	SIGNAL_CLOUD_LIST,
	SIGNAL_CLOUD_SAVE,
	SIGNAL_JOURNEY,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
replace(
	GVariant **slot,
	GVariant  *value
){
	g_clear_pointer(slot, g_variant_unref);
	*slot = value != NULL ? g_variant_ref(value) : NULL;
}

static void
keep_receipt(
	LfOnlineWorld *self,
	GVariant      *receipt
){
	g_ptr_array_add(self->receipts, g_variant_ref(receipt));
	while (self->receipts->len > MAX_RECEIPTS)
		g_ptr_array_remove_index(self->receipts, 0);
}

/*
 * M19: a raid's site ("KIND|ROOM|X|Y|Z|PLANE"): kept while it stands,
 * dropped when it is over; a malformed one is ignored (the realm's
 * messages were checked, the text's fields are checked here).
 */
static void
keep_raid_site(
	LfOnlineWorld *self,
	guint          id,
	const gchar   *name,
	const gchar   *text,
	gboolean       standing
){
	g_auto(GStrv) f = NULL;
	LfRaid *raid;
	gint kind;
	guint i;
	gdouble at[3];

	if (!standing) {
		raid = (LfRaid *)g_hash_table_lookup(self->raids, GUINT_TO_POINTER(id));
		if (raid != NULL && raid->plane_room[0] != '\0')
			g_hash_table_remove(self->sigils, raid->plane_room);
		g_hash_table_remove(self->raids, GUINT_TO_POINTER(id));
		return;
	}
	f = g_strsplit(text, "|", -1);
	if (id == 0 || g_strv_length(f) != 6 || !lf_enum_from_nick(LF_TYPE_RAID_KIND, f[0], &kind) ||
	    !lf_online_room_key_parse(f[1], NULL, NULL, NULL) ||
	    (f[5][0] != '\0' && !lf_online_room_key_parse(f[5], NULL, NULL, NULL)))
		return;
	for (i = 0; i < 3; i++) {
		gchar *end;

		at[i] = g_ascii_strtod(f[2 + i], &end);
		if (*end != '\0' || f[2 + i][0] == '\0' || !isfinite(at[i]) || fabs(at[i]) > 1.0e7)
			return;
	}
	raid = lf_raid_new(id, (LfRaidKind)kind, name, f[1]);
	memcpy(raid->position, at, sizeof(at));
	g_free(raid->plane_room);
	raid->plane_room = g_strdup(f[5]);
	g_hash_table_replace(self->raids, GUINT_TO_POINTER(id), raid);
}

/*
 * M19: a gate's plane ("X,Y,Z#PLANE": the sigil stone, then the plane in
 * lf_custom_dungeon_to_text()'s form): the stone is kept by the plane's
 * room for the game's drawing, compass and /raid sigil.
 */
static void
keep_sigil(
	LfOnlineWorld *self,
	const gchar   *room,
	const gchar   *text
){
	g_auto(GStrv) halves = NULL;
	g_auto(GStrv) f = NULL;
	gdouble *at;
	guint i;

	halves = g_strsplit(text, "#", 2);
	if (g_strv_length(halves) != 2 || !lf_online_room_key_parse(room, NULL, NULL, NULL))
		return;
	f = g_strsplit(halves[0], ",", -1);
	if (g_strv_length(f) != 3)
		return;
	at = g_new(gdouble, 3);
	for (i = 0; i < 3; i++) {
		gchar *end;

		at[i] = g_ascii_strtod(f[i], &end);
		if (*end != '\0' || f[i][0] == '\0' || !isfinite(at[i]) || fabs(at[i]) > 1.0e7) {
			g_free(at);
			return;
		}
	}
	g_hash_table_replace(self->sigils, g_strdup(room), at);
}

/* M19: a town's wrecked buildings ("TOWN|KEY,...|DEAD"), by its room */
static void
keep_town(
	LfOnlineWorld *self,
	const gchar   *room,
	const gchar   *text
){
	g_auto(GStrv) f = NULL;
	g_auto(GStrv) keys = NULL;
	GArray *wrecked;
	guint i;

	f = g_strsplit(text, "|", -1);
	if (g_strv_length(f) != 3 || !lf_online_room_key_parse(room, NULL, NULL, NULL))
		return;
	wrecked = g_array_new(FALSE, FALSE, sizeof(gint));
	keys = g_strsplit(f[1], ",", -1);
	for (i = 0; f[1][0] != '\0' && keys[i] != NULL && i < 4096; i++) {
		gchar *end;
		gint64 key;
		gint value;

		key = g_ascii_strtoll(keys[i], &end, 10);
		if (*end != '\0' || keys[i][0] == '\0' || key < 0 || key > G_MAXINT32)
			continue;
		value = (gint)key;
		g_array_append_val(wrecked, value);
	}
	if (wrecked->len == 0) {
		g_array_unref(wrecked);
		g_hash_table_remove(self->towns, room);
		return;
	}
	g_hash_table_replace(self->towns, g_strdup(room), wrecked);
}

static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	LfOnlineWorld *self;

	(void)client;
	self = LF_ONLINE_WORLD(user_data);
	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_CLOCK: {
		gint64 server_time;

		g_variant_get(payload, "(txd)", &self->clock_seconds, &server_time, &self->scale);
		(void)server_time;
		self->clock_at_us = g_get_monotonic_time();
		self->has_clock = TRUE;
		g_signal_emit(self, signals[SIGNAL_CLOCK], 0, self->clock_seconds);
		break;
	}
	case LF_ONLINE_OPCODE_WORLD_EVENT: {
		guint8 kind;
		guint64 entity;
		const gchar *name;
		const gchar *text;
		gint32 number;

		g_variant_get(payload, "(yt&s&si)", &kind, &entity, &name, &text, &number);
		switch ((LfWorldEventKind)kind) {
		case LF_WORLD_EVENT_DIED:
			self->dead = TRUE;
			self->resting = FALSE;
			self->travelling = FALSE;
			break;
		case LF_WORLD_EVENT_RESPAWNED:
			self->dead = FALSE;
			break;
		case LF_WORLD_EVENT_RESTING:
			self->resting = number != 0;
			break;
		case LF_WORLD_EVENT_TRAVELLING:
			self->travelling = number != 0;
			break;
		case LF_WORLD_EVENT_ARRIVED:
			self->travelling = FALSE;
			break;
		case LF_WORLD_EVENT_RENOWN:
			self->renown = number;
			break;
		case LF_WORLD_EVENT_RAID_SITE:
			keep_raid_site(self, (guint)entity, name, text, number != 0);
			break;
		case LF_WORLD_EVENT_TOWN:
			keep_town(self, name, text);
			break;
		case LF_WORLD_EVENT_PLANE:
			keep_sigil(self, name, text);
			break;
		case LF_WORLD_EVENT_ROOM:
			/* G1: the realm runs this exterior (its encounters, bodies and spots) */
			g_free(self->run_room);
			self->run_room = number != 0 ? g_strdup(name) : NULL;
			break;
		case LF_WORLD_EVENT_HIT:
		case LF_WORLD_EVENT_DAMAGED:
		case LF_WORLD_EVENT_MISSED:
		case LF_WORLD_EVENT_KILLED:
		case LF_WORLD_EVENT_DOOR:
		case LF_WORLD_EVENT_TAKEN:
		case LF_WORLD_EVENT_HEALED:
		case LF_WORLD_EVENT_MAIL:
		case LF_WORLD_EVENT_SCHEDULED:
		case LF_WORLD_EVENT_REFUSED:
		case LF_WORLD_EVENT_IMPORTED:
		case LF_WORLD_EVENT_SENT:
		case LF_WORLD_EVENT_DEPARTED:
		case LF_WORLD_EVENT_CLOUD:
		case LF_WORLD_EVENT_SHOT:
		case LF_WORLD_EVENT_SPELL:
		case LF_WORLD_EVENT_CONTENT:
		case LF_WORLD_EVENT_SKILL:
		case LF_WORLD_EVENT_SPIRIT:
		case LF_WORLD_EVENT_CRIME:
		case LF_WORLD_EVENT_REVENANT:
		default:
			break;
		}
		g_signal_emit(self, signals[SIGNAL_EVENT], 0, (gint)kind, entity, name, text, (gint)number);
		break;
	}
	case LF_ONLINE_OPCODE_CONTENTS:
		g_variant_get_child(payload, 0, "t", &self->contents_of);
		replace(&self->contents, payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_GRANT: {
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) receipt = NULL;
		g_autoptr(GBytes) bytes = NULL;
		guint64 id;
		const gchar *name;
		guint8 tier;
		guint32 value;

		g_variant_get(payload, "(t&syu@ay@" LF_WORLD_RECEIPT_TYPE ")", &id, &name, &tier, &value,
		              &state, &receipt);
		keep_receipt(self, receipt);
		if (g_variant_get_size(state) > 0)
			bytes = g_variant_get_data_as_bytes(state);
		g_signal_emit(self, signals[SIGNAL_GRANTED], 0, id, name, (gint)tier, (guint)value, bytes);
		break;
	}
	case LF_ONLINE_OPCODE_RECEIPT:
		keep_receipt(self, payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_CHARACTER: {
		gint32 renown;

		replace(&self->character, payload);
		g_variant_get_child(payload, 6, "i", &renown);
		self->renown = renown;
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	}
	case LF_ONLINE_OPCODE_CARD:
		replace(&self->card, payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_VAULT:
		g_clear_pointer(&self->vault, g_variant_unref);
		self->vault = g_variant_get_child_value(payload, 0);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_CARD_GUILDS:
		replace(&self->card_guilds, payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_MAILBOX:
		replace(&self->mailbox, payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_CLOUD_LIST:
		replace(&self->cloud_list, payload);
		g_signal_emit(self, signals[SIGNAL_CLOUD_LIST], 0, payload);
		break;
	case LF_ONLINE_OPCODE_CLOUD_SAVE: {
		g_autoptr(GVariant) data = NULL;
		g_autoptr(GBytes) packed = NULL;
		g_autoptr(GBytes) file = NULL;
		g_autoptr(GError) error = NULL;
		const gchar *slot;
		gint64 saved;
		guint32 index;
		guint32 count;

		g_variant_get(payload, "(&sxuu@ay)", &slot, &saved, &index, &count, &data);
		/* chunks arrive in order on the one stream: a new first chunk
		 * starts over, anything out of order drops what was gathered */
		if (index == 0) {
			g_free(self->chunk_slot);
			self->chunk_slot = g_strdup(slot);
			g_clear_pointer(&self->chunks, g_byte_array_unref);
			self->chunks = g_byte_array_new();
			self->chunk_next = 0;
		}
		if (self->chunks == NULL || index != self->chunk_next ||
		    g_strcmp0(slot, self->chunk_slot) != 0 ||
		    self->chunks->len + g_variant_get_size(data) > LF_WORLD_CLOUD_LIMIT) {
			g_warning("online world: cloud save %s: chunk %u out of order", slot, index);
			g_clear_pointer(&self->chunks, g_byte_array_unref);
			break;
		}
		g_byte_array_append(self->chunks, (const guint8 *)g_variant_get_data(data),
		                    (guint)g_variant_get_size(data));
		self->chunk_next++;
		if (self->chunk_next < count)
			break;
		packed = g_byte_array_free_to_bytes(g_steal_pointer(&self->chunks));
		file = lf_world_cloud_decompress(packed, LF_WORLD_CLOUD_RAW_LIMIT, &error);
		if (file == NULL) {
			g_warning("online world: cloud save %s: %s", slot, error->message);
			break;
		}
		g_signal_emit(self, signals[SIGNAL_CLOUD_SAVE], 0, slot, saved, file);
		break;
	}
	case LF_ONLINE_OPCODE_WEATHER: {
		g_autoptr(GVariant) slots = NULL;
		const guint8 *values;
		gsize n;

		g_variant_get(payload, "(x@ay)", &self->weather_day, &slots);
		values = (const guint8 *)g_variant_get_fixed_array(slots, &n, 1);
		memcpy(self->weather, values, MIN(n, sizeof(self->weather)));
		self->has_weather = TRUE;
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	}
	case LF_ONLINE_OPCODE_JOURNEY: {
		guint64 planned;
		guint64 arrival;
		const gchar *name;
		guint32 minutes;
		guint32 gold;
		gboolean interrupted;

		g_variant_get(payload, "(tt&suub)", &planned, &arrival, &name, &minutes, &gold, &interrupted);
		self->travelling = FALSE;
		g_signal_emit(self, signals[SIGNAL_JOURNEY], 0, planned, arrival, name, minutes, gold,
		              interrupted);
		break;
	}
	default:
		break;
	}
}

/* a new connection starts a new view */
static void
on_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfOnlineWorld *self;

	(void)client;
	self = LF_ONLINE_WORLD(user_data);
	if (state == LF_ONLINE_STATE_ONLINE)
		return;
	self->has_clock = FALSE;
	self->dead = FALSE;
	self->resting = FALSE;
	self->travelling = FALSE;
	self->has_weather = FALSE;
	/* the realm tells its raids and towns again at the next log in */
	g_hash_table_remove_all(self->raids);
	g_hash_table_remove_all(self->towns);
	g_hash_table_remove_all(self->sigils);
	g_clear_pointer(&self->chunks, g_byte_array_unref);
	g_clear_pointer(&self->cloud_list, g_variant_unref);
	g_clear_pointer(&self->character, g_variant_unref);
	g_clear_pointer(&self->card, g_variant_unref);
	g_clear_pointer(&self->card_guilds, g_variant_unref);
	g_clear_pointer(&self->vault, g_variant_unref);
	g_clear_pointer(&self->mailbox, g_variant_unref);
	g_clear_pointer(&self->contents, g_variant_unref);
}

static void
lf_online_world_dispose(GObject *object)
{
	LfOnlineWorld *self;

	self = LF_ONLINE_WORLD(object);
	if (self->client != NULL) {
		g_clear_signal_handler(&self->message_id, self->client);
		g_clear_signal_handler(&self->state_id, self->client);
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
		self->client = NULL;
	}
	G_OBJECT_CLASS(lf_online_world_parent_class)->dispose(object);
}

static void
lf_online_world_finalize(GObject *object)
{
	LfOnlineWorld *self;

	self = LF_ONLINE_WORLD(object);
	g_free(self->run_room);
	g_clear_pointer(&self->character, g_variant_unref);
	g_clear_pointer(&self->card, g_variant_unref);
	g_clear_pointer(&self->card_guilds, g_variant_unref);
	g_clear_pointer(&self->vault, g_variant_unref);
	g_clear_pointer(&self->mailbox, g_variant_unref);
	g_clear_pointer(&self->contents, g_variant_unref);
	g_clear_pointer(&self->cloud_list, g_variant_unref);
	g_clear_pointer(&self->chunks, g_byte_array_unref);
	g_free(self->chunk_slot);
	g_clear_pointer(&self->receipts, g_ptr_array_unref);
	g_clear_pointer(&self->raids, g_hash_table_unref);
	g_clear_pointer(&self->towns, g_hash_table_unref);
	g_clear_pointer(&self->sigils, g_hash_table_unref);
	G_OBJECT_CLASS(lf_online_world_parent_class)->finalize(object);
}

static void
lf_online_world_class_init(LfOnlineWorldClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_world_dispose;
	object_class->finalize = lf_online_world_finalize;

	signals[SIGNAL_EVENT] = g_signal_new("event", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_INT, G_TYPE_UINT64, G_TYPE_STRING, G_TYPE_STRING,
		G_TYPE_INT);
	signals[SIGNAL_GRANTED] = g_signal_new("granted", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_UINT64, G_TYPE_STRING, G_TYPE_INT, G_TYPE_UINT,
		G_TYPE_BYTES);
	signals[SIGNAL_CLOCK] = g_signal_new("clock", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT64);
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	signals[SIGNAL_CLOUD_LIST] = g_signal_new("cloud-list", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_VARIANT);
	signals[SIGNAL_CLOUD_SAVE] = g_signal_new("cloud-save", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_INT64,
		G_TYPE_BYTES);
	signals[SIGNAL_JOURNEY] = g_signal_new("journey", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 6, G_TYPE_UINT64, G_TYPE_UINT64,
		G_TYPE_STRING, G_TYPE_UINT, G_TYPE_UINT, G_TYPE_BOOLEAN);
}

static void
lf_online_world_init(LfOnlineWorld *self)
{
	self->receipts = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	self->scale = LF_WORLD_TIME_DEFAULT_SCALE;
	self->raids = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, (GDestroyNotify)lf_raid_unref);
	self->towns = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_array_unref);
	self->sigils = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfOnlineWorld *
lf_online_world_get_for_client(LfOnlineClient *client)
{
	LfOnlineWorld *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = (LfOnlineWorld *)g_object_get_data(G_OBJECT(client), WORLD_KEY);
	if (self != NULL)
		return self;
	self = (LfOnlineWorld *)g_object_new(LF_TYPE_ONLINE_WORLD, NULL);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	self->message_id = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_id = g_signal_connect(client, "state-changed", G_CALLBACK(on_state), self);
	/* the client owns its view: it goes when the client goes */
	g_object_set_data_full(G_OBJECT(client), WORLD_KEY, self, g_object_unref);
	return self;
}

LfOnlineClient *
lf_online_world_get_client(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->client;
}

static gboolean
online(LfOnlineWorld *self)
{
	return self->client != NULL &&
	       lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE;
}

gboolean
lf_online_world_has_clock(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);
	return self->has_clock;
}

guint64
lf_online_world_get_world_seconds(LfOnlineWorld *self)
{
	gdouble elapsed;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), 0);

	if (!self->has_clock)
		return 0;
	elapsed = (gdouble)(g_get_monotonic_time() - self->clock_at_us) / (gdouble)G_USEC_PER_SEC;
	return self->clock_seconds + (guint64)(MAX(elapsed, 0.0) * self->scale);
}

gdouble
lf_online_world_get_time_scale(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), 0.0);
	return self->scale;
}

gboolean
lf_online_world_request(
	LfOnlineWorld *self,
	LfWorldAction  action,
	guint64        target,
	const gchar   *text,
	guint          number
){
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);

	if (!online(self))
		return FALSE;
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_WORLD_ACTION,
	                             g_variant_new("(ytsu)", (guint8)action, target,
	                                           text != NULL ? text : "", (guint32)number));
}

gboolean
lf_online_world_send_mail(
	LfOnlineWorld *self,
	const gchar   *recipient,
	const gchar   *subject,
	const gchar   *text,
	guint          gold,
	const guint64 *items,
	guint          n_items
){
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);

	if (!online(self) || recipient == NULL || n_items > LF_WORLD_MAIL_ITEMS ||
	    (n_items > 0 && items == NULL))
		return FALSE;
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_MAIL,
	                             g_variant_new("(sssu@at)", recipient, subject != NULL ? subject : "",
	                                           text != NULL ? text : "", (guint32)gold,
	                                           g_variant_new_fixed_array(G_VARIANT_TYPE_UINT64,
	                                                                     items, n_items,
	                                                                     sizeof(guint64))));
}

gboolean
lf_online_world_import(
	LfOnlineWorld *self,
	GVariant      *payload
){
	g_autoptr(GVariant) owned = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);
	g_return_val_if_fail(payload != NULL, FALSE);

	owned = g_variant_ref_sink(payload);
	if (!online(self))
		return FALSE;
	/* the encoder borrows a full reference (its sink and unref): owned
	 * stays ours to drop */
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_IMPORT, owned);
}

GVariant *
lf_online_world_build_guilds(LfSession *session)
{
	g_autoptr(GArray) memberships = NULL;
	GVariantBuilder guilds;
	LfGuildManager *manager;
	LfFactionTable *factions;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	g_variant_builder_init(&guilds, G_VARIANT_TYPE("a(sus)"));
	manager = lf_session_get_guilds(session);
	factions = lf_session_get_factions(session);
	memberships = manager != NULL ? lf_guild_manager_get_memberships(manager) : NULL;
	for (i = 0; memberships != NULL && i < memberships->len && i < LF_WORLD_MAX_GUILDS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *title = NULL;
		const gchar *faction_name;
		const gchar *rank_title;
		LfGuild *guild;
		gint faction;
		gint rank;

		faction = g_array_index(memberships, gint, i);
		guild = lf_guild_manager_get_guild(manager, faction);
		rank = lf_guild_manager_get_rank(manager, faction);
		if (guild == NULL || rank < 0)
			continue;
		faction_name = factions != NULL ? lf_faction_table_get_name(factions, faction) : NULL;
		rank_title = lf_guild_get_rank_title(guild, rank);
		/* bounded and clean as the realm wants them (cut at a character) */
		name = g_utf8_make_valid(faction_name != NULL && faction_name[0] != '\0'
		                         ? faction_name : lf_enum_to_nick(LF_TYPE_GUILD_KIND,
		                                                          (gint)lf_guild_get_kind(guild)), -1);
		title = g_utf8_make_valid(rank_title != NULL ? rank_title : "", -1);
		if (strlen(name) > LF_WORLD_MAX_GUILD_TEXT)
			*g_utf8_find_prev_char(name, name + LF_WORLD_MAX_GUILD_TEXT + 1) = '\0';
		if (strlen(title) > LF_WORLD_MAX_GUILD_TEXT)
			*g_utf8_find_prev_char(title, title + LF_WORLD_MAX_GUILD_TEXT + 1) = '\0';
		g_variant_builder_add(&guilds, "(sus)", name, (guint32)MIN(rank, LF_WORLD_MAX_GUILD_RANK), title);
	}
	return g_variant_ref_sink(g_variant_builder_end(&guilds));
}

gboolean
lf_online_world_import_guilds(
	LfOnlineWorld *self,
	GVariant      *guilds
){
	g_autoptr(GVariant) payload = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);
	g_return_val_if_fail(guilds != NULL, FALSE);

	if (!online(self) || !g_variant_is_of_type(guilds, G_VARIANT_TYPE("a(sus)")))
		return FALSE;
	payload = g_variant_ref_sink(g_variant_new("(u@a(sus))", (guint32)LF_WORLD_GUILDS_VERSION, guilds));
	if (!lf_world_validate_payload(LF_ONLINE_OPCODE_GUILDS, payload))
		return FALSE;
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_GUILDS, payload);
}

gboolean
lf_online_world_vault_move(
	LfOnlineWorld *self,
	gboolean       put,
	guint64        id
){
	g_autofree gchar *intent = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);

	/* an intent per move: a request sent again (a retry) is done once */
	intent = lf_online_market_new_intent();
	return lf_online_world_request(self, put ? LF_WORLD_ACTION_VAULT_PUT : LF_WORLD_ACTION_VAULT_TAKE, id,
	                               intent, 0);
}

GVariant *
lf_online_world_get_vault(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->vault != NULL ? g_variant_ref(self->vault) : NULL;
}

GVariant *
lf_online_world_get_card_guilds(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->card_guilds != NULL ? g_variant_ref(self->card_guilds) : NULL;
}

GVariant *
lf_online_world_build_import(
	LfSession  *session,
	GError    **error
){
	GVariantBuilder items;
	LfItemCollection *carried;
	LfEntity *entity;
	LfPlayer *player;
	guint8 attributes[LF_WORLD_ATTRIBUTES];
	guint8 skills[LF_WORLD_SKILLS];
	const gchar *name;
	const gchar *class_name;
	gint gold;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no character to import");
		return NULL;
	}
	entity = LF_ENTITY(player);
	for (i = 0; i < LF_WORLD_ATTRIBUTES; i++)
		attributes[i] = (guint8)CLAMP(lf_entity_get_permanent_attribute(entity, (LfAttribute)i),
		                              1, 100);
	for (i = 0; i < LF_WORLD_SKILLS; i++)
		skills[i] = (guint8)CLAMP(lf_entity_get_skill(entity, (LfSkill)i), 1, 100);
	name = lf_session_get_player_name(session);
	class_name = lf_session_get_player_class(session);
	gold = lf_entity_get_gold(entity);

	/* the most valuable things first, at most LF_WORLD_IMPORT_ITEMS */
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	carried = lf_entity_get_items(entity);
	count = MIN(lf_item_collection_get_count(carried), (guint)LF_WORLD_IMPORT_ITEMS);
	for (i = 0; i < count; i++) {
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) normal = NULL;
		LfItem *item;
		g_autofree gchar *item_name = NULL;

		item = lf_item_collection_get_item(carried, i);
		state = lf_item_save_state(item);
		normal = g_variant_get_normal_form(state);
		if (g_variant_get_size(normal) > LF_PARTY_ITEM_STATE_LIMIT)
			continue;
		item_name = lf_item_get_name(item);
		g_variant_builder_add(&items, "(syu@ay)",
		                      item_name != NULL && strlen(item_name) <= 64 ? item_name : "item",
		                      (guint8)lf_item_get_tier(item), (guint32)MAX(lf_item_get_value(item), 0),
		                      g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING,
		                                              g_variant_get_data(normal),
		                                              g_variant_get_size(normal), TRUE,
		                                              (GDestroyNotify)g_variant_unref,
		                                              g_variant_ref(normal)));
	}
	return g_variant_ref_sink(g_variant_new("(ssuuuu@ay@ay@a(syuay))",
	                                        name != NULL && name[0] != '\0' ? name : "Adventurer",
	                                        class_name != NULL ? class_name : "",
	                                        (guint32)MAX(lf_entity_get_level(entity), 1),
	                                        (guint32)MAX(lf_entity_get_health(entity), 0),
	                                        (guint32)MAX(lf_entity_get_max_health(entity), 1),
	                                        (guint32)CLAMP(gold, 0, (gint)LF_WORLD_MAX_GOLD),
	                                        g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, attributes,
	                                                                  LF_WORLD_ATTRIBUTES, 1),
	                                        g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, skills,
	                                                                  LF_WORLD_SKILLS, 1),
	                                        g_variant_builder_end(&items)));
}

GVariant *
lf_online_world_get_character(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->character != NULL ? g_variant_ref(self->character) : NULL;
}

const gchar *
lf_online_world_get_run_exterior(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->run_room;
}

gint
lf_online_world_get_renown(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), 0);
	return self->renown;
}

GVariant *
lf_online_world_get_card(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->card != NULL ? g_variant_ref(self->card) : NULL;
}

GVariant *
lf_online_world_get_mailbox(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->mailbox != NULL ? g_variant_ref(self->mailbox) : NULL;
}

GVariant *
lf_online_world_get_contents(
	LfOnlineWorld *self,
	guint64       *container
){
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	if (container != NULL)
		*container = self->contents != NULL ? self->contents_of : 0;
	return self->contents != NULL ? g_variant_ref(self->contents) : NULL;
}

GVariant *
lf_online_world_get_receipts(LfOnlineWorld *self)
{
	GVariantBuilder builder;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a" LF_WORLD_RECEIPT_TYPE));
	for (i = 0; i < self->receipts->len; i++)
		g_variant_builder_add_value(&builder, (GVariant *)g_ptr_array_index(self->receipts, i));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_online_world_is_dead(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);
	return self->dead;
}

gboolean
lf_online_world_is_resting(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);
	return self->resting;
}

gboolean
lf_online_world_is_travelling(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);
	return self->travelling;
}

gboolean
lf_online_world_cloud(
	LfOnlineWorld   *self,
	LfWorldCloudOp   op,
	const gchar     *slot,
	GBytes          *data,
	GError         **error
){
	g_autoptr(GBytes) packed = NULL;
	GVariant *bytes;
	gsize size;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);

	if (!online(self)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		                    LF_TR("you are not playing on a realm"));
		return FALSE;
	}
	if (op != LF_WORLD_CLOUD_LIST && (slot == NULL || !lf_save_game_is_valid_slot_name(slot))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("not a save name: %s"),
		            slot != NULL ? slot : "");
		return FALSE;
	}
	if (op == LF_WORLD_CLOUD_PUT) {
		if (data == NULL || g_bytes_get_size(data) == 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("an empty save"));
			return FALSE;
		}
		packed = lf_world_cloud_compress(data, error);
		if (packed == NULL)
			return FALSE;
		size = g_bytes_get_size(packed);
		if (size > LF_WORLD_CLOUD_LIMIT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            LF_TR("the save is too large for the realm (%u KiB)"), (guint)(size / 1024));
			return FALSE;
		}
		/* in chunks of LF_WORLD_CLOUD_CHUNK, in order on the one stream */
		count = (guint)((size + LF_WORLD_CLOUD_CHUNK - 1) / LF_WORLD_CLOUD_CHUNK);
		for (i = 0; i < count; i++) {
			g_autoptr(GBytes) chunk = NULL;
			gsize offset;

			offset = (gsize)i * LF_WORLD_CLOUD_CHUNK;
			chunk = g_bytes_new_from_bytes(packed, offset, MIN(size - offset, LF_WORLD_CLOUD_CHUNK));
			bytes = g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, chunk, TRUE);
			if (!lf_online_client_send(self->client, LF_ONLINE_OPCODE_CLOUD,
			                           g_variant_new("(ysuu@ay)", (guint8)op, slot, (guint32)i,
			                                         (guint32)count, bytes))) {
				g_set_error_literal(error, LF_ERROR, LF_ERROR_IO,
				                    LF_TR("the realm could not be reached"));
				return FALSE;
			}
		}
		return TRUE;
	}
	bytes = g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, NULL, 0, TRUE, NULL, NULL);
	if (!lf_online_client_send(self->client, LF_ONLINE_OPCODE_CLOUD,
	                           g_variant_new("(ysuu@ay)", (guint8)op,
	                                         op == LF_WORLD_CLOUD_LIST ? "" : slot, 0u, 0u, bytes))) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_IO, LF_TR("the realm could not be reached"));
		return FALSE;
	}
	return TRUE;
}

GVariant *
lf_online_world_get_cloud_list(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->cloud_list != NULL ? g_variant_ref(self->cloud_list) : NULL;
}

gboolean
lf_online_world_get_weather(
	LfOnlineWorld *self,
	gint64        *day,
	guint8        *slots
){
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);

	if (!self->has_weather)
		return FALSE;
	if (day != NULL)
		*day = self->weather_day;
	if (slots != NULL)
		memcpy(slots, self->weather, sizeof(self->weather));
	return TRUE;
}

static gint
compare_raid_ids(
	gconstpointer a,
	gconstpointer b
){
	guint x;
	guint y;

	x = (*(LfRaid * const *)a)->id;
	y = (*(LfRaid * const *)b)->id;
	return x < y ? -1 : x > y ? 1 : 0;
}

GPtrArray *
lf_online_world_list_raids(LfOnlineWorld *self)
{
	GHashTableIter iter;
	gpointer value;
	GPtrArray *out;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_raid_unref);
	g_hash_table_iter_init(&iter, self->raids);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(out, lf_raid_ref((LfRaid *)value));
	g_ptr_array_sort(out, compare_raid_ids);
	return out;
}

gboolean
lf_online_world_is_wrecked(
	LfOnlineWorld *self,
	const gchar   *room,
	gint           building_key
){
	GArray *wrecked;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);

	wrecked = room != NULL ? (GArray *)g_hash_table_lookup(self->towns, room) : NULL;
	for (i = 0; wrecked != NULL && i < wrecked->len; i++)
		if (g_array_index(wrecked, gint, i) == building_key)
			return TRUE;
	return FALSE;
}

guint
lf_online_world_get_wrecked_count(
	LfOnlineWorld *self,
	const gchar   *room
){
	GArray *wrecked;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), 0);

	wrecked = room != NULL ? (GArray *)g_hash_table_lookup(self->towns, room) : NULL;
	return wrecked != NULL ? wrecked->len : 0;
}

LfRaid *
lf_online_world_find_raid(
	LfOnlineWorld *self,
	const gchar   *room
){
	GHashTableIter iter;
	gpointer value;
	LfRaid *best;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);

	best = NULL;
	if (room == NULL)
		return NULL;
	g_hash_table_iter_init(&iter, self->raids);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfRaid *raid;

		raid = (LfRaid *)value;
		if ((g_strcmp0(raid->room, room) == 0 || g_strcmp0(raid->plane_room, room) == 0) &&
		    (best == NULL || raid->id < best->id))
			best = raid;
	}
	return best != NULL ? lf_raid_ref(best) : NULL;
}

gboolean
lf_online_world_get_sigil(
	LfOnlineWorld *self,
	const gchar   *room,
	gdouble       *out
){
	const gdouble *at;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	at = room != NULL ? (const gdouble *)g_hash_table_lookup(self->sigils, room) : NULL;
	if (at == NULL)
		return FALSE;
	memcpy(out, at, 3 * sizeof(gdouble));
	return TRUE;
}

LfOnlineWorld *
lf_online_world_get_for_session(LfSession *session)
{
	LfOnlineClient *client;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	client = (LfOnlineClient *)g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY);
	if (client == NULL || lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE)
		return NULL;
	return lf_online_world_get_for_client(client);
}

gboolean
lf_online_world_get_raid_mark(
	LfOnlineWorld *self,
	LfSession     *session,
	gboolean      *out_sigil,
	gfloat        *out,
	LfRaid       **out_raid
){
	g_autoptr(LfRaid) raid = NULL;
	LfOnlineSpaceKind kind;
	const gchar *room;
	gdouble sigil[3];
	gfloat origin[3];
	LfWorld *world;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (self->client == NULL)
		return FALSE;
	room = lf_online_client_get_room(self->client);
	if (out_sigil != NULL)
		*out_sigil = FALSE;
	if (out_raid != NULL)
		*out_raid = NULL;
	/* in a gate's plane: its sigil stone */
	if (lf_online_world_get_sigil(self, room, sigil)) {
		out[0] = (gfloat)sigil[0];
		out[1] = (gfloat)sigil[1];
		out[2] = (gfloat)sigil[2];
		if (out_sigil != NULL)
			*out_sigil = TRUE;
		if (out_raid != NULL)
			*out_raid = lf_online_world_find_raid(self, room);
		return TRUE;
	}
	/*
	 * Elsewhere: the site of a raid standing in this room, else (outside)
	 * the nearest raid standing in a map pixel the overworld has loaded
	 * round the player (a gate's portal stands just south of its town,
	 * in the pixel south of it), in engine space on the terrain.
	 */
	world = lf_session_get_world(session);
	if (world == NULL)
		return FALSE;
	raid = lf_online_world_find_raid(self, room);
	if (raid != NULL && g_strcmp0(raid->room, room) != 0)
		g_clear_pointer(&raid, lf_raid_unref);
	if (raid == NULL && lf_world_get_overworld(world) != NULL && g_str_has_prefix(room != NULL ? room : "", "exterior:")) {
		g_autoptr(GPtrArray) raids = NULL;
		gfloat feet[3];
		gfloat best;
		guint i;

		lf_session_get_player_position(session, feet);
		best = G_MAXFLOAT;
		raids = lf_online_world_list_raids(self);
		for (i = 0; i < raids->len; i++) {
			LfRaid *candidate;
			gfloat d;

			candidate = (LfRaid *)g_ptr_array_index(raids, i);
			if (!lf_online_room_key_parse(candidate->room, &kind, &x, &y) || kind != LF_ONLINE_SPACE_EXTERIOR ||
			    !lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, origin))
				continue;
			d = hypotf((gfloat)candidate->position[0] + origin[0] - feet[0],
			           (gfloat)candidate->position[2] + origin[2] - feet[2]);
			if (d < best) {
				best = d;
				g_clear_pointer(&raid, lf_raid_unref);
				raid = lf_raid_ref(candidate);
			}
		}
	}
	if (raid == NULL || !lf_online_room_key_parse(raid->room, &kind, &x, &y))
		return FALSE;
	memset(origin, 0, sizeof(origin));
	if (kind == LF_ONLINE_SPACE_EXTERIOR &&
	    (lf_world_get_overworld(world) == NULL ||
	     !lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, origin)))
		return FALSE;
	out[0] = (gfloat)raid->position[0] + origin[0];
	out[1] = (gfloat)raid->position[1] + origin[1];
	out[2] = (gfloat)raid->position[2] + origin[2];
	if (kind == LF_ONLINE_SPACE_EXTERIOR) {
		gfloat ground;

		if (lf_overworld_get_ground_height(lf_world_get_overworld(world), out[0], out[2], &ground))
			out[1] = ground;
	}
	if (out_raid != NULL)
		*out_raid = lf_raid_ref(raid);
	return TRUE;
}
