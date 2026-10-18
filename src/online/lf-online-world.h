/*
 * lf-online-world.h - the shared world on the wire: requests, events,
 * receipts and the client's view of the realm (M17, U17.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  The server runs the rooms (foes, doors, loot), the
 * realm clock, the realm characters (cloud saves), renown, inspect cards
 * and mail (lf-server-world.h).  This header holds what both sides
 * share: the enums of the world messages, their content checks
 * (lf_world_validate_payload(), used by lf_online_validate()), the
 * receipt layout, and #LfOnlineWorld, the client's view of the shared
 * world (lf_online_world_get_for_client()).  See docs/online/world.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_WORLD_H
#define LF_ONLINE_WORLD_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-client.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_RECEIPT_TYPE:
 * The GVariant type of a signed receipt: kind, serial, Unix time, body,
 * HMAC-SHA256 of the other fields (32 bytes).
 */
#define LF_WORLD_RECEIPT_TYPE "(stxsay)"

/**
 * LF_WORLD_IMPORT_ITEMS:
 * The most items an imported character brings.
 */
#define LF_WORLD_IMPORT_ITEMS (64)

/**
 * LF_WORLD_IMPORT_LIMIT:
 * The largest import message in bytes.
 */
#define LF_WORLD_IMPORT_LIMIT (LF_WORLD_IMPORT_ITEMS * (8192 + 256) + 1024)

/**
 * LF_WORLD_ATTRIBUTES:
 * The attributes an imported character names (strength, intelligence,
 * willpower, agility, endurance, personality, speed, luck), each 1 .. 100.
 */
#define LF_WORLD_ATTRIBUTES (8)

/**
 * LF_WORLD_MAIL_ITEMS:
 * The most items one letter carries.
 */
#define LF_WORLD_MAIL_ITEMS (4)

/**
 * LF_WORLD_MAX_GOLD:
 * The most gold a realm character holds.
 */
#define LF_WORLD_MAX_GOLD (10000000u)

/**
 * LF_WORLD_FOE_DEAD:
 * Flag bit of a replicated foe: the foe is dead (its body is a container).
 */
#define LF_WORLD_FOE_DEAD (1u << 0)

/**
 * LF_WORLD_DOOR_OPEN:
 * Flag bit of a replicated door: open.
 */
#define LF_WORLD_DOOR_OPEN (1u << 0)

/**
 * LF_WORLD_DOOR_LOCKED:
 * Flag bit of a replicated door: locked.
 */
#define LF_WORLD_DOOR_LOCKED (1u << 1)

/**
 * LF_WORLD_LOOT_EMPTY:
 * Flag bit of a replicated container: nothing left in it.
 */
#define LF_WORLD_LOOT_EMPTY (1u << 0)

/**
 * lf_world_flags_get_health_percent:
 * @flags: a replicated foe's flags
 * Returns: the foe's health in percent (bits 8 .. 15 of its flags)
 */
#define lf_world_flags_get_health_percent(flags) ((guint)(((flags) >> 8) & 0xffu))

/**
 * lf_world_flags_get_mobile:
 * @flags: a replicated foe's flags
 * Returns: the foe's Daggerfall mobile id (bits 16 .. 31 hold it plus
 *   one), -1 when the server does not know it
 */
#define lf_world_flags_get_mobile(flags) ((gint)(((flags) >> 16) & 0xffffu) - 1)

/**
 * LfWorldAction:
 * @LF_WORLD_ACTION_ATTACK: hit the foe @target (nick "attack")
 * @LF_WORLD_ACTION_USE: open or close the door @target (nick "use")
 * @LF_WORLD_ACTION_OPEN: ask for the contents of the container @target
 *   (nick "open")
 * @LF_WORLD_ACTION_TAKE: take the item @number (0: the gold) from the
 *   container @target (nick "take")
 * @LF_WORLD_ACTION_REST: rest (heals over real time; never skips the
 *   realm's time) (nick "rest")
 * @LF_WORLD_ACTION_STOP_REST: stop resting (nick "stop-rest")
 * @LF_WORLD_ACTION_INSPECT: ask for the inspect card of the player
 *   @text (account or display name) (nick "inspect")
 * @LF_WORLD_ACTION_EQUIP: mark the realm item @number as worn (nick
 *   "equip")
 * @LF_WORLD_ACTION_UNEQUIP: take the realm item @number off (nick
 *   "unequip")
 * @LF_WORLD_ACTION_MAIL_LIST: ask for the delivered mail (nick
 *   "mail-list")
 * @LF_WORLD_ACTION_MAIL_TAKE: take the gold and items of the letter
 *   @target and remove it (nick "mail-take")
 * @LF_WORLD_ACTION_CHARACTER: ask for the realm character (nick
 *   "character")
 * What a world-action message asks of the server.
 */
typedef enum {
	LF_WORLD_ACTION_ATTACK,
	LF_WORLD_ACTION_USE,
	LF_WORLD_ACTION_OPEN,
	LF_WORLD_ACTION_TAKE,
	LF_WORLD_ACTION_REST,
	LF_WORLD_ACTION_STOP_REST,
	LF_WORLD_ACTION_INSPECT,
	LF_WORLD_ACTION_EQUIP,
	LF_WORLD_ACTION_UNEQUIP,
	LF_WORLD_ACTION_MAIL_LIST,
	LF_WORLD_ACTION_MAIL_TAKE,
	LF_WORLD_ACTION_CHARACTER
} LfWorldAction;

GType lf_world_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_ACTION (lf_world_action_get_type())

/**
 * LfWorldEventKind:
 * @LF_WORLD_EVENT_HIT: a foe hit the player: entity the foe, name its
 *   name, number the damage (nick "hit")
 * @LF_WORLD_EVENT_DAMAGED: the player's blow hit the foe: number the
 *   damage, text "dead" when it fell (nick "damaged")
 * @LF_WORLD_EVENT_MISSED: the player's blow missed (nick "missed")
 * @LF_WORLD_EVENT_KILLED: a foe near the player fell: name the killer's
 *   display name, text the foe's name (nick "killed")
 * @LF_WORLD_EVENT_DIED: the player died: name the foe, number the gold
 *   lost (nick "died")
 * @LF_WORLD_EVENT_RESPAWNED: the player stands again at the room's
 *   start (nick "respawned")
 * @LF_WORLD_EVENT_DOOR: a door the player used changed: number 1 open,
 *   0 shut (nick "door")
 * @LF_WORLD_EVENT_TAKEN: somebody took from a container the player has
 *   open: name the taker, text the item (nick "taken")
 * @LF_WORLD_EVENT_RESTING: resting started (number 1) or ended (0)
 *   (nick "resting")
 * @LF_WORLD_EVENT_HEALED: rest healed the player: number the health now
 *   (nick "healed")
 * @LF_WORLD_EVENT_RENOWN: the player's renown changed: number the new
 *   renown, text why (nick "renown")
 * @LF_WORLD_EVENT_MAIL: a letter arrived: name its sender, text its
 *   subject (nick "mail")
 * @LF_WORLD_EVENT_SCHEDULED: a scheduled realm event came due: name the
 *   event, number its occurrence (nick "scheduled")
 * @LF_WORLD_EVENT_REFUSED: the request was refused: text why (nick
 *   "refused")
 * @LF_WORLD_EVENT_IMPORTED: the offline character became the realm
 *   character (nick "imported")
 * @LF_WORLD_EVENT_SENT: the player's letter was accepted: name the
 *   recipient, number its delay in seconds (nick "sent")
 * What a world-event message tells the player.
 */
typedef enum {
	LF_WORLD_EVENT_HIT,
	LF_WORLD_EVENT_DAMAGED,
	LF_WORLD_EVENT_MISSED,
	LF_WORLD_EVENT_KILLED,
	LF_WORLD_EVENT_DIED,
	LF_WORLD_EVENT_RESPAWNED,
	LF_WORLD_EVENT_DOOR,
	LF_WORLD_EVENT_TAKEN,
	LF_WORLD_EVENT_RESTING,
	LF_WORLD_EVENT_HEALED,
	LF_WORLD_EVENT_RENOWN,
	LF_WORLD_EVENT_MAIL,
	LF_WORLD_EVENT_SCHEDULED,
	LF_WORLD_EVENT_REFUSED,
	LF_WORLD_EVENT_IMPORTED,
	LF_WORLD_EVENT_SENT
} LfWorldEventKind;

GType lf_world_event_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_EVENT_KIND (lf_world_event_kind_get_type())

/**
 * lf_world_validate_payload:
 * @opcode: a U17.1 opcode
 * @payload: its payload, already of the opcode's type
 * The content checks of the world messages: enums in range, strings in
 * UTF-8 within their limits, counts within their limits, attributes in
 * range, receipts of the right size.  lf_online_validate() calls it.
 * Returns: %TRUE when the content is well formed
 */
gboolean
lf_world_validate_payload(
	guint     opcode,
	GVariant *payload
);

/**
 * lf_world_receipt_get_field:
 * @receipt: a receipt (%LF_WORLD_RECEIPT_TYPE)
 * @field: a field name of its body ("account", "item", ...)
 * The body of a receipt is "key=value" pairs separated by ';' (values
 * never hold ';' or '=').
 * Returns: (transfer full) (nullable): the value, %NULL when absent
 */
gchar *
lf_world_receipt_get_field(
	GVariant    *receipt,
	const gchar *field
);

/* ------------------------------------------------------------------ */
/* LfOnlineWorld                                                      */

#define LF_TYPE_ONLINE_WORLD (lf_online_world_get_type())
G_DECLARE_FINAL_TYPE(LfOnlineWorld, lf_online_world, LF, ONLINE_WORLD, GObject)

/**
 * lf_online_world_get_for_client:
 * @client: an #LfOnlineClient
 * The shared world as @client sees it, made on first use and owned by
 * the client.
 * Returns: (transfer none): the view
 */
LfOnlineWorld *
lf_online_world_get_for_client(LfOnlineClient *client);

/**
 * lf_online_world_get_client:
 * @self: an #LfOnlineWorld
 * Returns: (transfer none) (nullable): its client, %NULL once gone
 */
LfOnlineClient *
lf_online_world_get_client(LfOnlineWorld *self);

/**
 * lf_online_world_has_clock:
 * @self: an #LfOnlineWorld
 * Returns: whether the realm clock arrived
 */
gboolean
lf_online_world_has_clock(LfOnlineWorld *self);

/**
 * lf_online_world_get_world_seconds:
 * @self: an #LfOnlineWorld
 * The realm's world time now: the last clock message advanced by the
 * real time since at its time scale.
 * Returns: seconds since year 0 (lf_world_time_from_seconds())
 */
guint64
lf_online_world_get_world_seconds(LfOnlineWorld *self);

/**
 * lf_online_world_get_time_scale:
 * @self: an #LfOnlineWorld
 * Returns: the realm's game seconds per real second
 */
gdouble
lf_online_world_get_time_scale(LfOnlineWorld *self);

/**
 * lf_online_world_request:
 * @self: an #LfOnlineWorld
 * @action: what to ask
 * @target: the entity (or letter) it is about, or 0
 * @text: (nullable): its text argument
 * @number: its number argument
 * Returns: %FALSE when not online or the message could not be sent
 */
gboolean
lf_online_world_request(
	LfOnlineWorld *self,
	LfWorldAction  action,
	guint64        target,
	const gchar   *text,
	guint          number
);

/**
 * lf_online_world_send_mail:
 * @self: an #LfOnlineWorld
 * @recipient: an account or display name of a realm character
 * @subject: the subject (up to 64 bytes)
 * @text: the letter (up to 1024 bytes)
 * @gold: gold to attach from the realm character
 * @items: (array length=n_items) (nullable): realm item ids to attach
 * @n_items: how many, at most %LF_WORLD_MAIL_ITEMS
 * Returns: %FALSE when not online or the letter is malformed
 */
gboolean
lf_online_world_send_mail(
	LfOnlineWorld *self,
	const gchar   *recipient,
	const gchar   *subject,
	const gchar   *text,
	guint          gold,
	const guint64 *items,
	guint          n_items
);

/**
 * lf_online_world_import:
 * @self: an #LfOnlineWorld
 * @payload: (transfer floating): an import payload
 *   ("(ssuuuuaya(syuay))")
 * Sends an import as it is (the session builds one with
 * lf_online_world_build_import()).
 * Returns: %FALSE when not online or the payload is malformed
 */
gboolean
lf_online_world_import(
	LfOnlineWorld *self,
	GVariant      *payload
);

/**
 * lf_online_world_build_import:
 * @session: a session with a player
 * @error: return location for a #GError
 * The import payload of the session's player: name, class, level,
 * health, gold, attributes and up to %LF_WORLD_IMPORT_ITEMS items.
 * Returns: (transfer full) (nullable): the payload
 */
GVariant *
lf_online_world_build_import(
	LfSession  *session,
	GError    **error
);

/**
 * lf_online_world_get_character:
 * @self: an #LfOnlineWorld
 * Returns: (transfer full) (nullable): the last character message's
 *   payload ("(ssuuuuiuuba(tsyub))"), %NULL before one arrived
 */
GVariant *
lf_online_world_get_character(LfOnlineWorld *self);

/**
 * lf_online_world_get_renown:
 * @self: an #LfOnlineWorld
 * Returns: the realm character's renown as last told
 */
gint
lf_online_world_get_renown(LfOnlineWorld *self);

/**
 * lf_online_world_get_card:
 * @self: an #LfOnlineWorld
 * Returns: (transfer full) (nullable): the last inspect card
 *   ("(sssuiuua(syu))")
 */
GVariant *
lf_online_world_get_card(LfOnlineWorld *self);

/**
 * lf_online_world_get_mailbox:
 * @self: an #LfOnlineWorld
 * Returns: (transfer full) (nullable): the last mailbox
 *   ("(a(tsssuxa(tsyu)))")
 */
GVariant *
lf_online_world_get_mailbox(LfOnlineWorld *self);

/**
 * lf_online_world_get_contents:
 * @self: an #LfOnlineWorld
 * @container: (out) (optional): the container they belong to
 * Returns: (transfer full) (nullable): the last contents message
 *   ("(tua(tsyu))")
 */
GVariant *
lf_online_world_get_contents(
	LfOnlineWorld *self,
	guint64       *container
);

/**
 * lf_online_world_get_receipts:
 * @self: an #LfOnlineWorld
 * Returns: (transfer full): the receipts received this session, oldest
 *   first ("a(stxsay)")
 */
GVariant *
lf_online_world_get_receipts(LfOnlineWorld *self);

/**
 * lf_online_world_is_dead:
 * @self: an #LfOnlineWorld
 * Returns: whether the server reported the player dead and not yet
 *   respawned
 */
gboolean
lf_online_world_is_dead(LfOnlineWorld *self);

/**
 * lf_online_world_is_resting:
 * @self: an #LfOnlineWorld
 * Returns: whether the player rests online
 */
gboolean
lf_online_world_is_resting(LfOnlineWorld *self);

/**
 * LfOnlineWorld::event:
 * @world: the #LfOnlineWorld
 * @kind: the #LfWorldEventKind (as an integer)
 * @entity: the entity it is about (or 0)
 * @name: a name
 * @text: text
 * @number: a number
 * Something happened in the shared world.
 */

/**
 * LfOnlineWorld::granted:
 * @world: the #LfOnlineWorld
 * @item: the realm item id (0: gold)
 * @name: the item's name
 * @tier: its #LfItemTier (as an integer)
 * @value: its value, or the gold
 * @state: (nullable): the item's state (lf_item_save_state() in normal
 *   form), %NULL for gold
 * The server gave the player an item or gold.
 */

/**
 * LfOnlineWorld::clock:
 * @world: the #LfOnlineWorld
 * @seconds: the realm's world seconds
 * The realm clock arrived.
 */

/**
 * LfOnlineWorld::changed:
 * @world: the #LfOnlineWorld
 * @opcode: the message that changed the view (character, card, mailbox,
 *   contents, receipt), as an unsigned integer
 * The view changed.
 */

G_END_DECLS

#endif /* LF_ONLINE_WORLD_H */
