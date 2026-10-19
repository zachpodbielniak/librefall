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
#include "online/lf-server-raids.h"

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
 * LF_WORLD_GUILDS_VERSION:
 * The gaps unit (G4): the layout of the guilds an offline character
 * brings over (%LF_ONLINE_OPCODE_GUILDS); a realm takes each layout
 * version once per account.
 */
#define LF_WORLD_GUILDS_VERSION (1)

/**
 * LF_WORLD_MAX_GUILDS:
 * The gaps unit (G4): the most guild memberships one import names.
 */
#define LF_WORLD_MAX_GUILDS (16)

/**
 * LF_WORLD_MAX_GUILD_TEXT:
 * The gaps unit (G4): the longest guild name or rank title, in bytes.
 */
#define LF_WORLD_MAX_GUILD_TEXT (64)

/**
 * LF_WORLD_MAX_GUILD_RANK:
 * The gaps unit (G4): the highest guild rank (Daggerfall's ten ranks).
 */
#define LF_WORLD_MAX_GUILD_RANK (9)

/**
 * LF_WORLD_VAULT_SLOTS:
 * The gaps unit (G4): the most items a realm character's bank vault
 * keeps.
 */
#define LF_WORLD_VAULT_SLOTS (40)

/**
 * LF_WORLD_VAULT_DONE:
 * The gaps unit (G4): how many of the last vault moves' intents a realm
 * character remembers (a repeated move is answered, never done twice).
 */
#define LF_WORLD_VAULT_DONE (32)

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
 * LF_WORLD_FOE_ALLY:
 * Flag bit of a replicated foe (M19, U19.3): a defender of the town (the
 * town watch the raids call): it fights the other foes and is never
 * attacked; the game shows it as a guard on the player's side.
 */
#define LF_WORLD_FOE_ALLY (1u << 2)

/**
 * LF_WORLD_FOE_RANK_SHIFT:
 * Bits 3 .. 4 of a replicated foe's flags hold its #LfFoeRank (the gaps
 * unit G5: a finder delve's elites and champions, the week's affixes).
 */
#define LF_WORLD_FOE_RANK_SHIFT (3)

/**
 * LF_WORLD_FOE_AURA:
 * Flag bit of a replicated foe (the gaps unit G5): it burns with the fire
 * aura (the realm burns the players near it; the game draws it burning).
 */
#define LF_WORLD_FOE_AURA (1u << 5)

/**
 * lf_world_flags_get_rank:
 * @flags: a replicated foe's flags
 * Returns: the foe's #LfFoeRank (bits 3 .. 4 of its flags)
 */
#define lf_world_flags_get_rank(flags) ((gint)(((flags) >> LF_WORLD_FOE_RANK_SHIFT) & 0x3u))

/**
 * LF_WORLD_BODY_ENTITY_KEY:
 * The gaps pass G1: the object data key of a game's pile that stands for
 * a realm body (a guint64 entity id): a skinning of it names the body,
 * so the realm checks the beast.
 */
#define LF_WORLD_BODY_ENTITY_KEY "lf-world-body-entity"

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
 * @LF_WORLD_ACTION_TRAVEL: set out on a fast journey to the map pixel
 *   @target (lf_world_travel_target()), @text the destination's name,
 *   @number the minutes the client planned and the travel options
 *   (lf_world_travel_number()): the server plans, prices and decides
 *   the journey; the realm's time never skips, the player waits in real
 *   time instead (nick "travel")
 * @LF_WORLD_ACTION_STOP_TRAVEL: give up the journey being waited for
 *   (nick "stop-travel")
 * @LF_WORLD_ACTION_PICK: pick the lock of the door @target with the
 *   classic interior rule (nick "pick")
 * @LF_WORLD_ACTION_BASH: bash the door @target with the classic rule
 *   (nick "bash")
 * @LF_WORLD_ACTION_HEAL: cast the realm's heal spell on the player @text
 *   (an account; the caster's own for itself), paid in the caster's
 *   spell points (nick "heal"; M17 U17.3)
 * @LF_WORLD_ACTION_TAUNT: turn the foe @target on the player (a tank's
 *   taunt) (nick "taunt"; U17.3)
 * @LF_WORLD_ACTION_BOTS: ask the realm for bots: @text "fill [ROLE ...]"
 *   with @number bots, "dismiss" or "list" (nick "bots"; U17.3, answered
 *   by #LfServerBots)
 * @LF_WORLD_ACTION_SHOOT: loose an arrow from the worn bow at the foe
 *   (or, where PvP allows it, the player) @target: the classic arrow
 *   rules on the server, one arrow of the realm character's spent, the
 *   flight and a clear line checked by the server (nick "shoot"; M17
 *   U17.5)
 * @LF_WORLD_ACTION_CAST: cast the spell @text (lf_world_spell_to_text())
 *   at the foe or player @target (0: the caster itself, or everyone
 *   around it for an area around the caster): the classic cost from the
 *   realm character's skills, paid in its spell points, silence, range,
 *   a clear line, resistances and the effects run on the server (nick
 *   "cast"; U17.5)
 * @LF_WORLD_ACTION_RAID: ask about the realm's raids: @text "list" (the
 *   open raids and the bosses' timers), "status" (the raid the player is
 *   in), "lockouts" (the player's lockouts and when they end), "enter"
 *   (step into the plane of the gate whose portal the player stands at),
 *   "sigil" (take the sigil stone of the plane the player is in), "towns"
 *   (the damage raided towns carry) (nick "raid"; M19 U19.3, answered by
 *   #LfServerRaids)
 * @LF_WORLD_ACTION_CONTENT: a big content command in @text ("list",
 *   "start super ID", "harpoon", "claim ID N REGION", "sigils", ...;
 *   nick "content"; M19 U19.4, answered by #LfServerContent with
 *   %LF_WORLD_EVENT_CONTENT events)
 * @LF_WORLD_ACTION_SPIRIT: a step of a WoW style death the realm runs
 *   (server key death-spirit): @text "release", "corpse", "healer",
 *   "accept", "decline" (with @number the death's serial, the deaths
 *   count the "died" step named: a step of an older death is refused),
 *   "offer" (resurrect the dead player @target, an entity), "rejoin"
 *   (enter again the instance the corpse lies in) or "state" (the death
 *   again); answered with %LF_WORLD_EVENT_SPIRIT (nick "spirit"; the gaps
 *   unit G5, appended)
 * @LF_WORLD_ACTION_REVENANT: the player's due revenant (M12's feud
 *   ledger) stands in the realm-run room the player is in: @text
 *   "ID|NAME|MOBILE|LEVEL|RANK|AFFIXES|GRADE", checked and bounded by the
 *   realm, which stands it as a foe of that player's alone (nick
 *   "revenant"; the gaps unit G5, appended)
 * @LF_WORLD_ACTION_VAULT_LIST: ask for the bank vault's contents (the
 *   gaps unit, G4; nick "vault-list")
 * @LF_WORLD_ACTION_VAULT_PUT: put the realm item @target into the bank
 *   vault, @text the move's intent (nick "vault-put")
 * @LF_WORLD_ACTION_VAULT_TAKE: take the vault's item @target back,
 *   @text the move's intent (nick "vault-take")
 * @LF_WORLD_ACTION_SHIP: bring the game's owned ship to the realm
 *   character, once: @number 1 when the game owns one, 0 when it does
 *   not (nick "ship"; the gaps pass G1, appended)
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
	LF_WORLD_ACTION_CHARACTER,
	LF_WORLD_ACTION_TRAVEL,
	LF_WORLD_ACTION_STOP_TRAVEL,
	LF_WORLD_ACTION_PICK,
	LF_WORLD_ACTION_BASH,
	/* U17.3: server bots */
	LF_WORLD_ACTION_HEAL,
	LF_WORLD_ACTION_TAUNT,
	LF_WORLD_ACTION_BOTS,
	/* U17.5: server combat */
	LF_WORLD_ACTION_SHOOT,
	LF_WORLD_ACTION_CAST,
	/* M19 (U19.3): world raids */
	LF_WORLD_ACTION_RAID,
	/* M19 (U19.4): the big content */
	LF_WORLD_ACTION_CONTENT,
	/* the gaps unit G5: the realm's WoW style death */
	LF_WORLD_ACTION_SPIRIT,
	/* the gaps unit G5: a revenant stands in a realm room */
	LF_WORLD_ACTION_REVENANT,
	/* the gaps unit (G4): the bank vault */
	LF_WORLD_ACTION_VAULT_LIST,
	LF_WORLD_ACTION_VAULT_PUT,
	LF_WORLD_ACTION_VAULT_TAKE,
	/* the gaps pass G1 */
	LF_WORLD_ACTION_SHIP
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
 * @LF_WORLD_EVENT_TRAVELLING: the player's journey wait started (number
 *   the real seconds to wait, name the destination) or ended without
 *   arriving (number 0, text why: "moved", "attacked", "cancelled",
 *   "died") (nick "travelling")
 * @LF_WORLD_EVENT_ARRIVED: the wait is over: the player may arrive;
 *   entity the destination (lf_world_travel_target()), name its name,
 *   number the journey's game minutes (nick "arrived")
 * @LF_WORLD_EVENT_DEPARTED: another player in the room set out: name
 *   their display name, text the destination (nick "departed")
 * @LF_WORLD_EVENT_CLOUD: a cloud save changed: name the slot, text
 *   "saved" or "deleted", number its stored size in bytes (nick "cloud")
 * @LF_WORLD_EVENT_SHOT: an arrow flew: to the shooter (entity the
 *   target, number the arrows left, text "loosed"), and to a player a
 *   foe shot at (entity the foe, name its name, text "incoming"); the
 *   hit or miss follows as "damaged" / "hit" / "missed" with text
 *   "arrow" when it lands (nick "shot"; M17 U17.5)
 * @LF_WORLD_EVENT_SPELL: a spell reached its target: to the caster
 *   (entity the target, name the spell, number the health it took, text
 *   "resisted", "absorbed", "reflected" or "landed") and to a player it
 *   reached (entity the caster, name the caster's name, number the health
 *   lost, text the spell's name) (nick "spell"; U17.5)
 * @LF_WORLD_EVENT_RAID: a world raid's news: entity the raid's id (0 for
 *   a line about no raid), name the raid's name, text the line, number
 *   the #LfRaidNotice (nick "raid"; M19 U19.3)
 * @LF_WORLD_EVENT_MOUNT: the player won a mount: name its name, text its
 *   coat's nick (#LfHorseCoat), number the raid's id (nick "mount"; M19
 *   U19.3: the game adds the steed)
 * @LF_WORLD_EVENT_RAID_SITE: where a raid stands: entity its id, name
 *   its name, text "KIND|ROOM|X|Y|Z|PLANE" (the site in the room's
 *   frame, a gate's plane room or ""), number 1 while it stands, 0 when
 *   it is over (nick "raid-site"; M19 U19.3: the map mark, the compass,
 *   a gate's portal)
 * @LF_WORLD_EVENT_PLANE: the player may step into a gate's Oblivion
 *   plane: entity the raid's id, name the plane's room key, text
 *   "X,Y,Z#PLANE": the sigil stone, then the plane
 *   (lf_custom_dungeon_to_text()) (nick "plane"; M19 U19.3)
 * @LF_WORLD_EVENT_TOWN: a raided town's lasting damage: name the town's
 *   room key, text "TOWN|KEY,...|DEAD" (its wrecked buildings' keys and
 *   its dead), number the wrecked buildings (nick "town"; M19 U19.3)
 * @LF_WORLD_EVENT_CONTENT: the big content speaks (nick "content"; M19
 *   U19.4): name the kind ("line", "run-enter", "run-wing-cleared",
 *   "run-complete", "run-ended", "elite-open", "elite-closed",
 *   "serpent-risen", "serpent-strike", "serpent-hit", "serpent-slain",
 *   "serpent-gone", "quests", "claim", "quest-completed", "ledger"),
 *   text its fields ("key=value;..." or a sentence for a "line"), number
 *   a value of the kind (docs/bigcontent/server.org)
 * @LF_WORLD_EVENT_SKILL: a skill of the realm character gained a point
 *   from the uses the realm tallied (its blows, shots, casts and picks):
 *   name the skill's #LfSkill nick, text "raised", number its new value
 *   (nick "skill";
 *   the gaps unit, appended after U17.5's; M19's units append too)
 * @LF_WORLD_EVENT_SPIRIT: a step of the realm's WoW style death: entity
 *   the death's serial, name who (the killer, the healer or stone, the
 *   one who offers), text "STEP;key=value;..." (STEP "died", "released",
 *   "risen", "offer", "declined", "rejoin", "stones" or "state"; the
 *   fields in docs/online/world.org, "Spirit death"), number the step's
 *   value (the seconds of an offer, the stones listed) (nick "spirit";
 *   the gaps unit G5, appended)
 * @LF_WORLD_EVENT_CRIME: the realm's law saw a crime (server key
 *   realm-law): to the criminal name the crime's #LfCrime nick, text the
 *   room, number 1 (its game commits the crime); to a witness entity the
 *   criminal's, name the crime's nick, text the criminal's display name,
 *   number 0 (nick "crime"; the gaps unit G5, appended)
 * @LF_WORLD_EVENT_REVENANT: the player's revenant on the realm: entity
 *   the foe it stands as, name its name, text "stands", "slain" or
 *   "gone", number its ledger id (nick "revenant"; the gaps unit G5,
 *   appended)
 * @LF_WORLD_EVENT_ROOM: the realm runs the exterior room the player is
 *   in (its random encounters, their bodies and its gather spots): name
 *   the room key, number 1 (nick "room"; the gaps pass G1, appended)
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
	LF_WORLD_EVENT_SENT,
	LF_WORLD_EVENT_TRAVELLING,
	LF_WORLD_EVENT_ARRIVED,
	LF_WORLD_EVENT_DEPARTED,
	LF_WORLD_EVENT_CLOUD,
	/* U17.5: server combat */
	LF_WORLD_EVENT_SHOT,
	LF_WORLD_EVENT_SPELL,
	/* M19 (U19.3): world raids */
	LF_WORLD_EVENT_RAID,
	LF_WORLD_EVENT_MOUNT,
	LF_WORLD_EVENT_RAID_SITE,
	LF_WORLD_EVENT_PLANE,
	LF_WORLD_EVENT_TOWN,
	/* M19 (U19.4): the big content */
	LF_WORLD_EVENT_CONTENT,
	/* the gaps unit (M15 .. M17) */
	LF_WORLD_EVENT_SKILL,
	/* the gaps unit G5: the realm's WoW style death */
	LF_WORLD_EVENT_SPIRIT,
	/* the gaps unit G5: the realm's law */
	LF_WORLD_EVENT_CRIME,
	/* the gaps unit G5: a revenant on the realm */
	LF_WORLD_EVENT_REVENANT,
	/* the gaps pass G1: server-run exteriors */
	LF_WORLD_EVENT_ROOM
} LfWorldEventKind;

GType lf_world_event_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_EVENT_KIND (lf_world_event_kind_get_type())

/**
 * LfWorldCloudOp:
 * @LF_WORLD_CLOUD_LIST: list the account's cloud saves (nick "list")
 * @LF_WORLD_CLOUD_PUT: store a save file under a slot name (nick "put")
 * @LF_WORLD_CLOUD_GET: fetch the save of a slot, converted to this
 *   server's save format (nick "get")
 * @LF_WORLD_CLOUD_DELETE: remove a slot (nick "delete")
 * What a cloud message asks of the server.
 */
typedef enum {
	LF_WORLD_CLOUD_LIST,
	LF_WORLD_CLOUD_PUT,
	LF_WORLD_CLOUD_GET,
	LF_WORLD_CLOUD_DELETE
} LfWorldCloudOp;

GType lf_world_cloud_op_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_CLOUD_OP (lf_world_cloud_op_get_type())

/**
 * LF_WORLD_CLOUD_CHUNK:
 * The most compressed bytes one cloud message carries: a save travels in
 * as many chunks as it needs.
 */
#define LF_WORLD_CLOUD_CHUNK (512u * 1024u)

/**
 * LF_WORLD_CLOUD_LIMIT:
 * The largest compressed cloud save, in bytes (all its chunks).
 */
#define LF_WORLD_CLOUD_LIMIT (16u * 1024u * 1024u)

/**
 * LF_WORLD_CLOUD_CHUNKS:
 * The most chunks one cloud save travels in.
 */
#define LF_WORLD_CLOUD_CHUNKS (LF_WORLD_CLOUD_LIMIT / LF_WORLD_CLOUD_CHUNK)

/**
 * LF_WORLD_CLOUD_RAW_LIMIT:
 * The largest save file (uncompressed) a cloud save may hold, in bytes.
 */
#define LF_WORLD_CLOUD_RAW_LIMIT (128u * 1024u * 1024u)

/**
 * LF_WORLD_ACTION_LANDED:
 * The number of a %LF_WORLD_ACTION_SHOOT or %LF_WORLD_ACTION_CAST world
 * action whose arrow or spell the game already flew to its target and
 * saw strike (the gaps unit): the realm does not fly it a second time
 * but lands it at its next tick, still checked against where the target
 * stands, the range and the sight.  Hits land when they look.
 */
#define LF_WORLD_ACTION_LANDED (1u)

/**
 * LF_WORLD_SKILLS:
 * The skills a realm character holds (#LfSkill, %LF_SKILL_COUNT).
 */
#define LF_WORLD_SKILLS (35)

/**
 * LF_WORLD_WEATHER_SLOTS:
 * The climate weathers of one realm day (#LfWeatherClimate slots).
 */
#define LF_WORLD_WEATHER_SLOTS (6)

/**
 * LF_WORLD_TRAVEL_CAUTIOUS:
 * Travel request flag (bits 0 .. 7 of its number): travel cautiously.
 */
#define LF_WORLD_TRAVEL_CAUTIOUS (1u << 0)

/**
 * LF_WORLD_TRAVEL_INN:
 * Travel request flag: sleep at inns.
 */
#define LF_WORLD_TRAVEL_INN (1u << 1)

/**
 * LF_WORLD_TRAVEL_SHIP:
 * Travel request flag: take a ship where the way crosses the sea.
 */
#define LF_WORLD_TRAVEL_SHIP (1u << 2)

/**
 * lf_world_travel_number:
 * @minutes: the game minutes the client planned
 * @flags: %LF_WORLD_TRAVEL_CAUTIOUS, %LF_WORLD_TRAVEL_INN,
 *   %LF_WORLD_TRAVEL_SHIP
 * Returns: the number of a travel request (minutes in bits 8 .. 31)
 */
#define lf_world_travel_number(minutes, flags) ((((guint32)(minutes)) << 8) | ((guint32)(flags) & 0xffu))

/**
 * LF_WORLD_CLOUD_SLOTS:
 * The most cloud slots one list message names.
 */
#define LF_WORLD_CLOUD_SLOTS (64)

/**
 * LF_WORLD_MAP_WIDTH:
 * Daggerfall's map pixels across (travel targets are below it).
 */
#define LF_WORLD_MAP_WIDTH (1000)

/**
 * LF_WORLD_MAP_HEIGHT:
 * Daggerfall's map pixels down.
 */
#define LF_WORLD_MAP_HEIGHT (500)

/**
 * LF_WORLD_TRAVEL_MAX_MINUTES:
 * The longest journey a travel request may name (sixty game days).
 */
#define LF_WORLD_TRAVEL_MAX_MINUTES (60u * 24u * 60u)

/**
 * lf_world_travel_target:
 * @x: a map pixel X
 * @y: a map pixel Y
 * Returns: the travel target of the map pixel (X in the high 32 bits)
 */
#define lf_world_travel_target(x, y) ((((guint64)(guint32)(x)) << 32) | (guint64)(guint32)(y))

/**
 * lf_world_travel_target_get_x:
 * @target: a travel target
 * Returns: its map pixel X
 */
#define lf_world_travel_target_get_x(target) ((gint)(guint32)((target) >> 32))

/**
 * lf_world_travel_target_get_y:
 * @target: a travel target
 * Returns: its map pixel Y
 */
#define lf_world_travel_target_get_y(target) ((gint)(guint32)((target) & 0xffffffffu))

/**
 * LF_WORLD_SPELL_MAX_TEXT:
 * Longest spell text a cast carries (lf_world_spell_to_text()).
 */
#define LF_WORLD_SPELL_MAX_TEXT (420)

/**
 * LF_WORLD_SPELL_MAX_EFFECTS:
 * Most effects of a spell a cast carries (Daggerfall's spellmaker
 * allows three).
 */
#define LF_WORLD_SPELL_MAX_EFFECTS (3)

/**
 * lf_world_spell_to_text:
 * @spell: a spell
 *
 * The compact text a world-action cast carries (M17 U17.5): the
 * target and element nicks, then each effect's key and its eleven
 * settings (duration base, plus, per level; chance base, plus, per
 * level; magnitude base min, base max, plus min, plus max, per level):
 * "target-at-range;fire;Damage-Health:1,0,1,0,0,1,5,10,1,2,1".  The
 * name is not sent: the server names a spell by its effects.
 *
 * Returns: (transfer full) (nullable): the text, %NULL for a spell
 *   without effects, with more than %LF_WORLD_SPELL_MAX_EFFECTS, or
 *   longer than %LF_WORLD_SPELL_MAX_TEXT
 */
gchar *
lf_world_spell_to_text(const LfEffectBundleSettings *spell);

/**
 * lf_world_spell_from_text:
 * @text: a spell's text (lf_world_spell_to_text())
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): a spell bundle (no name), or
 *   %NULL with %LF_ERROR_INVALID_DATA for anything that is not exactly
 *   that grammar (unknown nicks, settings out of -1000 .. 1000, an
 *   effect key that is not 1 .. 48 letters, digits, '-' or '_')
 */
LfEffectBundleSettings *
lf_world_spell_from_text(
	const gchar  *text,
	GError      **error
);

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

/**
 * lf_world_text_get_field:
 * @text: (nullable): "STEP;key=value;..." (a %LF_WORLD_EVENT_SPIRIT text)
 *   or "key=value;..." (a receipt's body)
 * @field: a field name
 * Returns: (transfer full) (nullable): the value, %NULL when absent
 */
gchar *
lf_world_text_get_field(
	const gchar *text,
	const gchar *field
);

/**
 * lf_world_spirit_request_is_valid:
 * @text: (nullable): the text of a %LF_WORLD_ACTION_SPIRIT action
 * Returns: %TRUE for one of the requests the realm's spirit death takes
 *   ("release", "corpse", "healer", "accept", "decline", "offer",
 *   "rejoin", "state")
 */
gboolean
lf_world_spirit_request_is_valid(const gchar *text);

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
 * lf_online_world_build_guilds:
 * @session: a session with a player
 *
 * The gaps unit (G4): the player's guild memberships for the realm:
 * per guild its name (the faction's), the rank and the rank's title
 * (from the user's FALL.EXE; empty without it), at most
 * %LF_WORLD_MAX_GUILDS.
 *
 * Returns: (transfer full): an a(sus)
 */
GVariant *
lf_online_world_build_guilds(LfSession *session);

/**
 * lf_online_world_import_guilds:
 * @self: an #LfOnlineWorld
 * @guilds: (transfer none): an a(sus) (lf_online_world_build_guilds())
 *
 * The gaps unit (G4): brings the guilds over to the realm character
 * (%LF_ONLINE_OPCODE_GUILDS, layout %LF_WORLD_GUILDS_VERSION); the realm
 * takes them once per account and layout and shows them on name plates
 * and inspect cards.
 *
 * Returns: %FALSE when not online or @guilds is malformed
 */
gboolean
lf_online_world_import_guilds(
	LfOnlineWorld *self,
	GVariant      *guilds
);

/**
 * lf_online_world_get_card_guilds:
 * @self: an #LfOnlineWorld
 *
 * The gaps unit (G4): the guilds of the last inspect card's player.
 *
 * Returns: (transfer full) (nullable): "(sa(sus))": the display name and
 *   the guilds (name, rank, title), %NULL before a card arrived
 */
GVariant *
lf_online_world_get_card_guilds(LfOnlineWorld *self);

/**
 * lf_online_world_vault_move:
 * @self: an #LfOnlineWorld
 * @put: %TRUE to put the realm item @id into the vault, %FALSE to take
 *   the vault's item @id out
 * @id: the item's realm id
 *
 * The gaps unit (G4): a move of the realm character's bank vault, with
 * a fresh intent so the realm carries it out once.
 *
 * Returns: %FALSE when not online
 */
gboolean
lf_online_world_vault_move(
	LfOnlineWorld *self,
	gboolean       put,
	guint64        id
);

/**
 * lf_online_world_get_vault:
 * @self: an #LfOnlineWorld
 *
 * The gaps unit (G4): the bank vault as last told
 * (%LF_WORLD_ACTION_VAULT_LIST asks).
 *
 * Returns: (transfer full) (nullable): an a(tsyuay): realm id, name,
 *   tier, value, saved state; %NULL before the realm told it
 */
GVariant *
lf_online_world_get_vault(LfOnlineWorld *self);

/**
 * lf_online_world_get_character:
 * @self: an #LfOnlineWorld
 * Returns: (transfer full) (nullable): the last character message's
 *   payload ("(ssuuuuiuuba(tsyub))"), %NULL before one arrived
 */
GVariant *
lf_online_world_get_character(LfOnlineWorld *self);

/**
 * lf_online_world_get_run_exterior:
 * @self: an #LfOnlineWorld
 * The gaps pass G1: the exterior room the realm last said it runs
 * (%LF_WORLD_EVENT_ROOM): there the realm rolls the random encounters,
 * so the game rolls none of its own.
 * Returns: (transfer none) (nullable): the room key, %NULL before any
 */
const gchar *
lf_online_world_get_run_exterior(LfOnlineWorld *self);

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
 *   ("(tua(tsyuay))": container, gold, the items with their realm id,
 *   name, tier, value and state)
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
 * lf_online_world_is_travelling:
 * @self: an #LfOnlineWorld
 * Returns: whether the player waits for a journey online
 */
gboolean
lf_online_world_is_travelling(LfOnlineWorld *self);

/**
 * lf_online_world_cloud:
 * @self: an #LfOnlineWorld
 * @op: what to ask
 * @slot: (nullable): the slot name (put, get, delete)
 * @data: (nullable): the save file's bytes for put (they are compressed
 *   before they travel)
 * @error: return location for a #GError
 * Asks the realm about the account's cloud saves.  The answers are
 * #LfOnlineWorld::cloud-list, #LfOnlineWorld::cloud-save and the
 * "cloud" and "refused" events.
 * Returns: %TRUE when sent; %FALSE with %LF_ERROR_NOT_ALLOWED when not
 *   online, %LF_ERROR_INVALID_DATA for a bad slot or a save too large
 */
gboolean
lf_online_world_cloud(
	LfOnlineWorld   *self,
	LfWorldCloudOp   op,
	const gchar     *slot,
	GBytes          *data,
	GError         **error
);

/**
 * lf_online_world_get_weather:
 * @self: an #LfOnlineWorld
 * @day: (out) (optional): the realm day the weathers belong to
 * @slots: (out caller-allocates) (array fixed-size=6) (optional): the
 *   six #LfWeatherType values of the day's climate slots
 * Returns: whether the realm told the weather yet
 */
gboolean
lf_online_world_get_weather(
	LfOnlineWorld *self,
	gint64        *day,
	guint8        *slots
);

/**
 * lf_online_world_get_cloud_list:
 * @self: an #LfOnlineWorld
 * Returns: (transfer full) (nullable): the last cloud list
 *   ("(a(sxsuu))": slot, saved (Unix s), character, save format, stored
 *   bytes), %NULL before one arrived
 */
GVariant *
lf_online_world_get_cloud_list(LfOnlineWorld *self);

/**
 * lf_world_cloud_compress:
 * @data: bytes
 * @error: return location for a #GError
 * The zlib form a cloud save travels and is stored in.
 * Returns: (transfer full) (nullable): the compressed bytes
 */
GBytes *
lf_world_cloud_compress(
	GBytes  *data,
	GError **error
);

/**
 * lf_world_cloud_decompress:
 * @data: zlib bytes
 * @limit: the most bytes the result may hold
 * @error: return location for a #GError
 * Returns: (transfer full) (nullable): the bytes, or %NULL with
 *   %LF_ERROR_INVALID_DATA for damaged data or more than @limit bytes
 */
GBytes *
lf_world_cloud_decompress(
	GBytes  *data,
	gsize    limit,
	GError **error
);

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
 * LfOnlineWorld::cloud-list:
 * @world: the #LfOnlineWorld
 * @list: the list ("(a(sxsuu))")
 * The realm listed the account's cloud saves.
 */

/**
 * LfOnlineWorld::cloud-save:
 * @world: the #LfOnlineWorld
 * @slot: the slot
 * @saved: when it was stored (Unix seconds)
 * @data: the save file (decompressed)
 * The realm sent a cloud save.
 */

/**
 * LfOnlineWorld::journey:
 * @world: the #LfOnlineWorld
 * @planned: the travel target asked for
 * @arrival: the travel target the journey ends at (another one when it
 *   was interrupted)
 * @name: the destination's name
 * @minutes: the game minutes the journey took
 * @gold: the gold the realm charged for it
 * @interrupted: whether an ambush stopped it on the way
 * The realm's wait is over and it decided the journey: the game runs it.
 */

/**
 * LfOnlineWorld::changed:
 * @world: the #LfOnlineWorld
 * @opcode: the message that changed the view (character, card, mailbox,
 *   contents, receipt), as an unsigned integer
 * The view changed.
 */

/**
 * lf_online_world_list_raids:
 * @self: an #LfOnlineWorld
 *
 * M19 (U19.3): the realm's raids that stand, as its raid-site events
 * told them (their rooms, sites and gates' planes), by id.
 *
 * Returns: (transfer container) (element-type LfRaid): the raids
 */
GPtrArray *
lf_online_world_list_raids(LfOnlineWorld *self);

/**
 * lf_online_world_is_wrecked:
 * @self: an #LfOnlineWorld
 * @room: (nullable): a town's room key ("exterior:X,Y")
 * @building_key: a building key (lf_building_directory_make_key())
 *
 * M19 (U19.3): whether a lost raid left the building wrecked (the realm's
 * town events); the game keeps its doors shut.
 *
 * Returns: %TRUE when it lies wrecked
 */
gboolean
lf_online_world_is_wrecked(
	LfOnlineWorld *self,
	const gchar   *room,
	gint           building_key
);

/**
 * lf_online_world_get_wrecked_count:
 * @self: an #LfOnlineWorld
 * @room: (nullable): a town's room key
 *
 * Returns: the town's wrecked buildings the realm told of
 */
guint
lf_online_world_get_wrecked_count(
	LfOnlineWorld *self,
	const gchar   *room
);

/**
 * lf_online_world_find_raid:
 * @self: an #LfOnlineWorld
 * @room: (nullable): a room key
 *
 * M19 (U19.3): the standing raid fought in @room (its site's room or its
 * gate's plane), the oldest when several are.
 *
 * Returns: (transfer full) (nullable): the raid, %NULL for none
 */
LfRaid *
lf_online_world_find_raid(
	LfOnlineWorld *self,
	const gchar   *room
);

/**
 * lf_online_world_get_sigil:
 * @self: an #LfOnlineWorld
 * @room: (nullable): a gate's plane room key
 * @out: (out caller-allocates) (array fixed-size=3): the sigil stone's
 *   centre in the plane
 *
 * M19 (U19.3): where the sigil stone of a gate's plane stands, as the
 * realm told when the player stepped in.
 *
 * Returns: %TRUE when known
 */
gboolean
lf_online_world_get_sigil(
	LfOnlineWorld *self,
	const gchar   *room,
	gdouble       *out
);

/**
 * lf_online_world_get_for_session:
 * @session: a session
 *
 * M19 (U19.3): the realm's view of the session's online client while it
 * plays on a realm (the HUD, the travel map and the game window read the
 * raids from it).
 *
 * Returns: (transfer none) (nullable): the view, %NULL offline
 */
LfOnlineWorld *
lf_online_world_get_for_session(LfSession *session);

/**
 * lf_online_world_get_raid_mark:
 * @self: an #LfOnlineWorld
 * @session: the player's session
 * @out_sigil: (out) (optional): %TRUE when the mark is a gate's sigil
 *   stone (the player is in its plane), %FALSE for a raid's site
 * @out: (out caller-allocates) (array fixed-size=3): the mark in engine
 *   space (a site outside stands on the terrain)
 * @out_raid: (out) (optional) (transfer full) (nullable): the raid marked
 *
 * M19 (U19.3): what the compass and the game window mark of the realm's
 * raids where the player is: the sigil stone of the gate's plane the
 * player is in, else the site of a raid standing in the player's room,
 * else, outside, the nearest raid standing in a map pixel loaded round
 * the player (a boss's spot, a gate's portal south of its town, a raided
 * town's site).
 *
 * Returns: %TRUE when there is one
 */
gboolean
lf_online_world_get_raid_mark(
	LfOnlineWorld *self,
	LfSession     *session,
	gboolean      *out_sigil,
	gfloat        *out,
	LfRaid       **out_raid
);

G_END_DECLS

#endif /* LF_ONLINE_WORLD_H */
