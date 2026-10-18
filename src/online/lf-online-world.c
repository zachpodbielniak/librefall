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
	G_DEFINE_ENUM_VALUE(LF_WORLD_ACTION_CHARACTER, "character"))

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
	G_DEFINE_ENUM_VALUE(LF_WORLD_EVENT_SENT, "sent"))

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

			state = g_variant_get_child_value(owned, 3);
			ok = g_variant_get_size(state) >= 1 &&
			     g_variant_get_size(state) <= LF_PARTY_ITEM_STATE_LIMIT;
		}
	}
	return ok;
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
		(void)target;
		(void)number;
		return action <= LF_WORLD_ACTION_CHARACTER && text_ok(text, LF_ONLINE_MAX_DISPLAY_NAME * 2);
	}
	case LF_ONLINE_OPCODE_IMPORT: {
		g_autoptr(GVariant) attributes = NULL;
		g_autoptr(GVariant) items = NULL;
		const gchar *name;
		const gchar *class_name;
		guint32 level;
		guint32 health;
		guint32 max_health;
		guint32 gold;

		g_variant_get(payload, "(&s&suuuu@ay@a(syuay))", &name, &class_name, &level, &health,
		              &max_health, &gold, &attributes, &items);
		return text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME) && name[0] != '\0' &&
		       text_ok(class_name, 32) && level >= 1 && health <= max_health &&
		       max_health <= LF_PARTY_MAX_VITAL && gold <= LF_WORLD_MAX_GOLD &&
		       g_variant_get_size(attributes) == LF_WORLD_ATTRIBUTES &&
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
		return kind <= LF_WORLD_EVENT_SENT && text_ok(name, 64) && text_ok(text, 1024);
	}
	case LF_ONLINE_OPCODE_CONTENTS: {
		g_autoptr(GVariant) items = NULL;
		guint64 container;
		guint32 gold;

		g_variant_get(payload, "(tu@a(tsyu))", &container, &gold, &items);
		return container != 0 && gold <= LF_WORLD_MAX_GOLD && items_ok(items, 64, FALSE);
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
	default:
		return FALSE;
	}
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

/* ------------------------------------------------------------------ */
/* LfOnlineWorld                                                      */

struct _LfOnlineWorld {
	GObject         parent_instance;
	LfOnlineClient *client;      /* weak */
	gulong          message_id;
	gulong          state_id;
	gboolean        has_clock;
	guint64         clock_seconds;
	gint64          clock_at_us; /* monotonic, when it arrived */
	gdouble         scale;
	GVariant       *character;
	GVariant       *card;
	GVariant       *mailbox;
	GVariant       *contents;
	guint64         contents_of;
	GPtrArray      *receipts;    /* GVariant* */
	gint            renown;
	gboolean        dead;
	gboolean        resting;
};

G_DEFINE_FINAL_TYPE(LfOnlineWorld, lf_online_world, G_TYPE_OBJECT)

enum {
	SIGNAL_EVENT,
	SIGNAL_GRANTED,
	SIGNAL_CLOCK,
	SIGNAL_CHANGED,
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
			break;
		case LF_WORLD_EVENT_RESPAWNED:
			self->dead = FALSE;
			break;
		case LF_WORLD_EVENT_RESTING:
			self->resting = number != 0;
			break;
		case LF_WORLD_EVENT_RENOWN:
			self->renown = number;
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
	case LF_ONLINE_OPCODE_MAILBOX:
		replace(&self->mailbox, payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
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
	g_clear_pointer(&self->character, g_variant_unref);
	g_clear_pointer(&self->card, g_variant_unref);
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
	g_clear_pointer(&self->character, g_variant_unref);
	g_clear_pointer(&self->card, g_variant_unref);
	g_clear_pointer(&self->mailbox, g_variant_unref);
	g_clear_pointer(&self->contents, g_variant_unref);
	g_clear_pointer(&self->receipts, g_ptr_array_unref);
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
}

static void
lf_online_world_init(LfOnlineWorld *self)
{
	self->receipts = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	self->scale = LF_WORLD_TIME_DEFAULT_SCALE;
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
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_IMPORT, g_variant_ref(owned));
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
		const gchar *item_name;

		item = lf_item_collection_get_item(carried, i);
		state = g_variant_ref_sink(lf_item_save_state(item));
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
	return g_variant_ref_sink(g_variant_new("(ssuuuu@ay@a(syuay))",
	                                        name != NULL && name[0] != '\0' ? name : "Adventurer",
	                                        class_name != NULL ? class_name : "",
	                                        (guint32)MAX(lf_entity_get_level(entity), 1),
	                                        (guint32)MAX(lf_entity_get_health(entity), 0),
	                                        (guint32)MAX(lf_entity_get_max_health(entity), 1),
	                                        (guint32)CLAMP(gold, 0, (gint)LF_WORLD_MAX_GOLD),
	                                        g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, attributes,
	                                                                  LF_WORLD_ATTRIBUTES, 1),
	                                        g_variant_builder_end(&items)));
}

GVariant *
lf_online_world_get_character(LfOnlineWorld *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(self), NULL);
	return self->character != NULL ? g_variant_ref(self->character) : NULL;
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
