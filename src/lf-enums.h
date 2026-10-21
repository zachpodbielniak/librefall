/*
 * lf-enums.h - enumerations shared across librefall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every enum is registered as a GType so it is visible to GObject
 * Introspection and its value nicks double as the stable string names
 * used by YAML configuration and scripting mods (e.g. "location-enter").
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENUMS_H
#define LF_ENUMS_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LfHookPoint:
 * @LF_HOOK_CONFIG_LOADED: YAML and C configuration have been applied
 * @LF_HOOK_STARTUP: the engine is starting, before the first frame
 * @LF_HOOK_ARENA2_MOUNTED: the Daggerfall data directory was resolved
 * @LF_HOOK_MODS_LOADED: every enabled mod finished loading
 * @LF_HOOK_WORLD_READY: the first world view finished building
 * @LF_HOOK_PRE_UPDATE: start of a frame's simulation step
 * @LF_HOOK_POST_UPDATE: end of a frame's simulation step
 * @LF_HOOK_PRE_DRAW: before the world is drawn
 * @LF_HOOK_POST_DRAW: after the world is drawn, before the HUD
 * @LF_HOOK_DRAW_HUD: 2D overlay drawing
 * @LF_HOOK_LOCATION_ENTER: the player entered a location's area
 * @LF_HOOK_LOCATION_EXIT: the player left a location's area
 * @LF_HOOK_DUNGEON_ENTER: the player entered a dungeon
 * @LF_HOOK_DUNGEON_EXIT: the player left a dungeon
 * @LF_HOOK_INTERIOR_ENTER: the player entered a building interior
 * @LF_HOOK_INTERIOR_EXIT: the player left a building interior
 * @LF_HOOK_MAP_PIXEL_CHANGED: the player crossed into another world map pixel
 * @LF_HOOK_TIME_OF_DAY: the in-game hour changed
 * @LF_HOOK_WEATHER_CHANGED: the active weather changed
 * @LF_HOOK_CAMERA_MODE_CHANGED: the camera switched between free, first and third person
 * @LF_HOOK_SAVE: a save is being written; handlers add their own data
 * @LF_HOOK_LOAD: a save was read; handlers restore their own data
 * @LF_HOOK_SHUTDOWN: the engine is shutting down
 * @LF_HOOK_INPUT_ACTION: an input action fired (consumable)
 * @LF_HOOK_CHAT_COMMAND: a chat or console command was entered (consumable)
 * @LF_HOOK_ASSET_TEXTURE: a texture is being loaded (transform)
 * @LF_HOOK_ASSET_MODEL: a 3D model is being loaded (transform)
 * @LF_HOOK_ASSET_BLOCK: an RMB/RDB block is being loaded (transform)
 * @LF_HOOK_ASSET_LOCATION: a location record is being loaded (transform)
 * @LF_HOOK_SPAWN_FLAT: a billboard flat is about to be placed (transform)
 * @LF_HOOK_TRAVEL_REQUEST: the player asked to travel (decision)
 * @LF_HOOK_ENTER_BUILDING: the player tries to enter a building (decision)
 * @LF_HOOK_SPACE_CHANGED: the active world space changed (exterior,
 *   dungeon, interior); fires after the matching enter/exit hooks
 * @LF_HOOK_NEW_GAME: a new game started and the player stands at the start
 * @LF_HOOK_ACTIVATE: the player activated something (consumable; a
 *   handler that consumes it replaces the default behaviour)
 * @LF_HOOK_ACTION_TRIGGERED: an RDB action of a scene object ran
 * @LF_HOOK_DOOR_OPENED: an action door finished opening or closing
 * @LF_HOOK_PLAYER_LANDED: the player touched the ground after a jump or fall
 * @LF_HOOK_UI_EVENT: a UI event was fired to the frames registered for it
 * @LF_HOOK_UI_FRAME_CREATED: a UI frame was created
 * @LF_HOOK_ENTITY_SPAWNED: an entity (enemy, the player) entered the
 *   active space
 * @LF_HOOK_ENTITY_DIED: an entity's health reached zero
 * @LF_HOOK_DAMAGE: an entity is about to take damage (transform; a
 *   handler may change the "amount" field, 0 cancels the hit)
 * @LF_HOOK_ITEM_PICKED_UP: the player took an item into the inventory
 * @LF_HOOK_INVENTORY_CHANGED: an entity's inventory or equipment changed
 * @LF_HOOK_PLAYER_DIED: the player died (after %LF_HOOK_ENTITY_DIED)
 * @LF_HOOK_LEVEL_UP: an entity, usually the player, gained a level
 * @LF_HOOK_SAVE_SLOT_WRITTEN: a save slot was written to disk
 * @LF_HOOK_CHARACTER_CREATED: character creation finished; the new
 *   player entity exists, before the new game's start transition
 * @LF_HOOK_REST_START: the player asks to rest or loiter (decision; a
 *   deny vote refuses the rest)
 * @LF_HOOK_REST_END: a rest or loiter ended (finished, healed,
 *   interrupted or cancelled)
 * @LF_HOOK_MUSIC_CHANGED: the song manager picked another song or
 *   playlist, or stopped the music
 * @LF_HOOK_VIDEO_STARTED: a cinematic (VID or FLC) started playing
 * @LF_HOOK_VIDEO_FINISHED: a cinematic ended or was skipped
 * @LF_HOOK_SPELL_CAST: an entity is about to cast a spell (decision; a
 *   deny vote cancels the cast before any magicka is spent)
 * @LF_HOOK_SPELL_HIT: a cast spell reached a target (touch, a missile
 *   or an area) and its bundle is about to be assigned to it
 * @LF_HOOK_EFFECT_STARTED: a magic effect started on an entity (it
 *   passed resistances, chance and saving throws)
 * @LF_HOOK_EFFECT_ENDED: a magic effect ended (expired, cured, dispelled
 *   or its bundle was removed)
 * @LF_HOOK_EFFECT_ROUND: a script-registered effect runs a magic round
 *   (only effects registered through lf.magic.register_effect())
 * @LF_HOOK_MAGIC_ROUND: a magic round passed (once per game minute)
 * @LF_HOOK_QUEST_STARTED: a quest run started (M7 quest lane, wired by
 *   the M6 contract)
 * @LF_HOOK_QUEST_ENDED: a quest run ended and was tombstoned
 * @LF_HOOK_QUEST_TASK_SET: a quest task was set or cleared
 * @LF_HOOK_QUEST_MESSAGE: a quest showed a message (popup, note, rumour)
 * @LF_HOOK_QUEST_PROMPT: a quest asks the player a question
 *   (consumable: a consuming handler answers it itself)
 * @LF_HOOK_QUEST_REQUEST: a quest asks for something no subsystem
 *   performs yet (consumable: a consuming handler performed it)
 * @LF_HOOK_NPC_CLICKED: the player activated a person, static or
 *   mobile (consumable: a consuming handler replaces the default talk,
 *   trade or service reaction; M6)
 * @LF_HOOK_TALK_STARTED: a conversation with an NPC began (M6)
 * @LF_HOOK_TALK_ENDED: the conversation ended (M6)
 * @LF_HOOK_TOPIC_ASKED: the player asked a topic in the talk window
 *   (transform: a handler may replace the answer; M6)
 * @LF_HOOK_REPUTATION_CHANGED: the player's reputation with a faction
 *   or the legal reputation of a region changed (M6)
 * @LF_HOOK_FACTION_JOINED: the player joined a guild, temple, order or
 *   other joinable faction (M6)
 * @LF_HOOK_GUILD_PROMOTED: the player's rank in a guild rose (M6)
 * @LF_HOOK_ITEM_BOUGHT: the player bought an item (M6)
 * @LF_HOOK_ITEM_SOLD: the player sold an item (M6)
 * @LF_HOOK_CRIME_COMMITTED: the player committed a crime that counts
 *   (seen, or found out; M6)
 * @LF_HOOK_ARRESTED: guards arrested the player (M6)
 * @LF_HOOK_SENTENCED: a court sentenced the player (M6)
 * @LF_HOOK_BUILDING_LOCKED: the game decides whether a building's door
 *   is locked (decision: allow opens it, deny locks it; M6)
 * @LF_HOOK_CURSE_CHANGED: the player became a vampire or a werecreature,
 *   or was cured (M7 contract, special lane)
 * @LF_HOOK_DAEDRA_SUMMONED: a Daedra summoning was answered (summoned,
 *   summoned before, failed; M7 contract, special lane)
 * @LF_HOOK_ENEMY_SOUND: an enemy is about to make a sound (consumable:
 *   a consuming handler mutes or replaces it; M7 contract, enemy AI lane)
 * @LF_HOOK_ENEMY_PACIFIED: a language skill pacified an enemy (M7
 *   contract, enemy AI lane)
 * @LF_HOOK_ENEMY_PATH: an enemy planned a walk-grid path (M7 contract,
 *   enemy AI lane)
 * @LF_HOOK_QUEST_VIDEO: a cinematic is about to play outside the intro
 *   (quest "play video", a curse's dream, an ending; consumable: a
 *   consuming handler skips it; M7)
 * @LF_HOOK_GAME_COMPLETED: the main quest ended with an ending (M7)
 * @LF_HOOK_QUEST_TRACKED: a quest was tracked or untracked on the quest
 *   log (broadcast; U8.2)
 * @LF_HOOK_QUEST_ABANDONED: the player is about to abandon or reclaim a
 *   quest (decision: deny keeps it as it is; U8.2)
 * @LF_HOOK_QUEST_HERALD: the herald announces a quest event (journal
 *   updated, done, failed, last day; consumable: a consuming handler
 *   shows its own announcement; U8.2)
 * @LF_HOOK_ACTION_USED: an action bar slot is about to be used (by its
 *   key, a click or a script; decision: deny leaves it unused; U8.3)
 * @LF_HOOK_MACRO_FINISHED: a macro run ended: finished, stopped
 *   (cancelled) or failed (broadcast; U8.3)
 * @LF_HOOK_DAMAGE_APPLIED: an entity lost health to damage, after
 *   %LF_HOOK_DAMAGE and the hit itself (broadcast; hit numbers, the
 *   target frame, the damage flash, combat logs; U8.4)
 * @LF_HOOK_WORLD_TOOLTIP: the world tooltip of what is under the
 *   crosshair is about to change; handlers may rewrite its title, action
 *   and detail or hide it (transform; U8.4)
 * @LF_HOOK_SKILL_RAISED: a skill of the player rose a point at a skill
 *   check (broadcast; the skills tracker's recent gains, achievements;
 *   U8.5)
 * @LF_HOOK_ACHIEVEMENT_UNLOCKED: the player earned an achievement
 *   (broadcast; toasts, mods; U8.5)
 * @LF_HOOK_FORMULA_TO_HIT: the chance in percent that an attack connects
 *   (transform of the field "value"; U8.7, docs/rules/formula-hooks.org)
 * @LF_HOOK_FORMULA_ARMOR: the armour value of the struck body part that
 *   is added to the chance to hit (transform; U8.7)
 * @LF_HOOK_FORMULA_ATTACK_DAMAGE: the damage an attack rolled, before
 *   %LF_HOOK_DAMAGE (transform; U8.7)
 * @LF_HOOK_FORMULA_SKILL_GAIN: the uses a skill tallies for one success
 *   (transform; U8.7)
 * @LF_HOOK_FORMULA_PRICE: a shop's price for buying or selling an item
 *   (transform; U8.7)
 * @LF_HOOK_FORMULA_LOOT_LEVEL: the level loot is rolled for
 *   (transform; U8.7)
 * @LF_HOOK_FORMULA_GOLD: the gold a loot roll puts into a pile or a
 *   body (transform; U8.7)
 * @LF_HOOK_FORMULA_ENCUMBRANCE: the weight the player can carry
 *   (transform; U8.7)
 * @LF_HOOK_FORMULA_LOCKPICK: the chance in percent to pick a lock
 *   (transform; U8.7)
 * @LF_HOOK_FORMULA_MOVE_SPEED: the player's speed this step, engine
 *   units per second (transform; U8.7)
 * @LF_HOOK_FORMULA_FALL_DAMAGE: the damage a fall does on landing
 *   (transform; U8.7)
 * @LF_HOOK_MOD_SETTING_CHANGED: a mod's setting changed (broadcast;
 *   U8.7, docs/mods/settings.org)
 * @LF_HOOK_AUTOPLAY_CHANGED: "play itself" started or handed control
 *   back to the player (broadcast; U8.7, docs/mods/agent.org)
 * @LF_HOOK_TRAVEL_STARTED: a real-time journey or the road autopilot
 *   set out (broadcast; U10.2, docs/travel/realtime.org)
 * @LF_HOOK_TRAVEL_STOPPED: a real-time journey or the road autopilot
 *   stopped, with the reason (broadcast; U10.2)
 * @LF_HOOK_LOOT_GENERATED: a treasure pile or a foe's body was just
 *   filled from the loot tables; handlers may change its items (transform;
 *   M11 U11.1, docs/items/tiers.org: gear tiers roll here)
 * @LF_HOOK_LOOT_TIER: a piece's tier and item level were rolled; handlers
 *   may change them (transform; M11 U11.1)
 * @LF_HOOK_ENEMY_PROMOTED: a freshly spawned foe is about to become an
 *   elite or a champion; handlers may change its rank, name and powers
 *   (transform; M11 U11.2)
 * @LF_HOOK_FORMULA_LOOT_MATERIAL: the material a random weapon or armour
 *   piece of loot, a shop's shelf or a foe's kit rolls (transform of the
 *   field "value"; M11 U11.3, docs/rules/formula-hooks.org)
 * @LF_HOOK_FORMULA_CLIMB: the chance in percent of one climbing check
 *   (transform; M11 U11.3)
 * @LF_HOOK_ITEM_USED: the player uses an item, before any classic use;
 *   consuming it replaces the classic use (consumable; M11 U11.3: the
 *   bandage of Roleplay & Realism)
 * @LF_HOOK_FORMULA_SPELL_COST: the spell points a spell costs its caster
 *   (transform of "value"; M11 U11.4: specialisations, master perks and
 *   signature spells lower it)
 * @LF_HOOK_FORMULA_SPELL_MAGNITUDE: the magnitude a spell's effect rolled,
 *   before the target's saving throw (transform; M11 U11.4)
 * @LF_HOOK_PLAYER_RESPAWN: the dead player is about to come back
 *   (death.mode respawn); handlers may change the penalties or cancel
 *   (transform; M11 U11.5, docs/combat/feel.org)
 * @LF_HOOK_ARROW_LANDED: one of the player's arrows hit a foe or the
 *   world; handlers may change whether it is recovered (transform; M11
 *   U11.5)
 * @LF_HOOK_REVENANT_CREATED: a foe that killed the player or escaped
 *   became a revenant, or a revenant did so again (broadcast; M12 U12.3,
 *   docs/entity/revenants.org)
 * @LF_HOOK_REVENANT_RETURNED: a revenant stood again in the world, with
 *   its band (broadcast; M12 U12.3)
 * @LF_HOOK_REVENANT_ENDED: a feud ended: the revenant was killed, spared
 *   as an ally, beaten in its lair, slain by another or forgotten
 *   (broadcast; M12 U12.3)
 * @LF_HOOK_WATCH_CALLED: the town watch answered a monster in town
 *   (broadcast; U12.4, docs/crime/town-watch.org)
 * @LF_HOOK_DELVE_STARTED: the player entered a delve run (broadcast;
 *   M12 U12.5, docs/delves/delves.org)
 * @LF_HOOK_DELVE_COMPLETED: a delve run's keeper fell and its rewards
 *   were given (broadcast; M12 U12.5)
 * @LF_HOOK_PROFESSION_GATHERED: a gather (a node, a corpse) yielded a
 *   material; handlers may change its count and tier (transform; M13
 *   U13.1, docs/professions/professions.org)
 * @LF_HOOK_PROFESSION_CRAFTED: a craft finished (broadcast; M13 U13.1)
 * @LF_HOOK_FISH_CAUGHT: a cast ended with a catch (broadcast; M13 U13.1,
 *   docs/professions/fishing.org)
 * @LF_HOOK_WORLD_QUEST_STARTED: a world quest of a region's board was
 *   taken up (broadcast; M13 U13.2, docs/quests/world-quests.org)
 * @LF_HOOK_WORLD_QUEST_COMPLETED: a world quest's objective was met and
 *   its rewards handed out (broadcast; M13 U13.2)
 * @LF_HOOK_WORLD_QUEST_EXPIRED: a world quest's time ran out before it
 *   was done; the board rolls its replacement (broadcast; M13 U13.2)
 * @LF_HOOK_HUNT_STARTED: the player took a prey from a hunt board
 *   (broadcast; M13 U13.3, docs/entity/hunts.org)
 * @LF_HOOK_HUNT_ENDED: a hunt ended: the prey slain or spared, the hunt
 *   abandoned or failed (broadcast; M13 U13.3)
 * @LF_HOOK_GATE_OPENED: an Oblivion gate opened near a town (broadcast;
 *   M13 U13.4, docs/events/gates.org)
 * @LF_HOOK_GATE_CLOSED: an Oblivion gate closed: its sigil stone was
 *   taken, it collapsed or a script closed it (broadcast; M13 U13.4)
 * @LF_HOOK_WORLD_BOSS_SPAWNED: a region's world boss stood up at its
 *   site (broadcast; M13 U13.4, docs/events/world-bosses.org)
 * @LF_HOOK_WORLD_BOSS_DEFEATED: a world boss fell (broadcast; M13 U13.4)
 * @LF_HOOK_ESTATE_PRICE: a property's market value (transform: field
 *   "value"; M13 U13.5, docs/economy/estate.org)
 * @LF_HOOK_ESTATE_EVENT: something happened to a property: bought,
 *   sold, rented, let, a tenant's rent or damage, upkeep (broadcast;
 *   M13 U13.5)
 * @LF_HOOK_BUSINESS_DEMAND: a business's customers of the week
 *   (transform: field "value"; M13 U13.5, docs/economy/business.org)
 * @LF_HOOK_BUSINESS_EVENT: something happened to a business: opened,
 *   its week, theft, inspection, a rival, hires (broadcast; M13 U13.5)
 * @LF_HOOK_INVESTMENT_EVENT: something happened to an investment:
 *   interest, a venture's return or loss, coupons, a default
 *   (broadcast; M13 U13.5, docs/economy/investments.org)
 * @LF_HOOK_LIVING_ACTIVITY: a townsperson's activity of the hour under
 *   `living.schedules` (transform; U13.6, docs/living/day-plans.org)
 * @LF_HOOK_LIVING_GROUP_SPAWNED: a party took to the roads (broadcast;
 *   U13.6, docs/living/roads.org)
 * @LF_HOOK_CARAVAN_ATTACKED: bandits are about to beset a caravan or
 *   travellers (consumable: consuming calls it off; U13.6)
 * @LF_HOOK_RAID_ANNOUNCED: a raiding party set out for a town
 *   (broadcast; U13.6)
 * @LF_HOOK_RAID_DEFEND: a raid reached its town: the defenders'
 *   strength (transform; U13.6, the town watch's seam)
 * @LF_HOOK_RAID_ENDED: a raid was repelled or plundered its town
 *   (broadcast; U13.6)
 * @LF_HOOK_SURVIVAL_THRESHOLD: a survival need (hunger, thirst, sleep,
 *   wetness, the felt temperature) entered another stage (broadcast; M13
 *   U13.7, docs/survival/survival.org)
 * @LF_HOOK_LAW_CHALLENGED: a guard stops a known criminal (broadcast;
 *   M13 U13.8, docs/crime/law.org)
 * @LF_HOOK_LAW_ANSWERED: the player answered a guard's challenge
 *   (broadcast; M13 U13.8)
 * @LF_HOOK_BOUNTY_CHANGED: a region's bounty changed (broadcast; M13
 *   U13.8)
 * @LF_HOOK_BANISHMENT_CHANGED: a banishment started or ended (court,
 *   term, pardon; broadcast; M13 U13.8)
 * @LF_HOOK_PENANCE_DONE: a temple penance was done (broadcast; M13
 *   U13.8)
 * @LF_HOOK_GUILD_EXPELLING: a guild is about to expel the player; a
 *   deny keeps the membership (decision; M13 U13.8: probation)
 * @LF_HOOK_GUILD_PROBATION: a guild probation started, cleared or
 *   ended in expulsion (broadcast; M13 U13.8)
 * @LF_HOOK_ITEM_FENCED: a fence bought a stolen item (broadcast; M13
 *   U13.8)
 * @LF_HOOK_COMMUNITY_SERVICE: community service started, was done or
 *   failed (broadcast; M13 U13.8)
 * @LF_HOOK_ACTIVITY_EVENT: something happened in one of the activities:
 *   a bounty taken or paid, a search, an item picked up, an ambient line,
 *   a gravestone read, an heir, a hand or game won or lost, an arena
 *   bout (broadcast; M13 U13.9, docs/activities/00_index.org)
 * @LF_HOOK_NAVAL_ENGAGED: a hostile ship engaged the player at sea
 *   (broadcast; M15 U15.2, docs/sea/naval.org)
 * @LF_HOOK_SHIP_SUNK: a ship went down: a naval one or the player's
 *   (broadcast; M15 U15.2)
 * @LF_HOOK_SHIP_CAPTURED: a won ship is taken as a prize or plundered;
 *   handlers may change the cargo's gold (transform; M15 U15.2)
 * @LF_HOOK_PEER_BODY_DRAW: another player's body is about to be drawn
 *   as a billboard; a handler returning %TRUE draws it itself (a
 *   Morrowind body; consumable; M16 U16.2)
 * @LF_HOOK_CHAT_RECEIVED: a chat line, emote or roll reached the chat
 *   log; a handler returning %TRUE hides it from the chat window and the
 *   HUD (consumable; M16 U16.2)
 * @LF_HOOK_PARTY_KILL_CREDIT: a member of the player's online group near
 *   the player killed a foe (broadcast; M16 U16.3, docs/online/parties.org)
 * @LF_HOOK_SERVER_PLAYER_JOINED: a player logged in on the realm server
 *   (broadcast, the server's bus; M16 U16.5, docs/online/server-mods.org)
 * @LF_HOOK_SERVER_PLAYER_LEFT: a player left the realm server
 *   (broadcast, the server's bus; M16 U16.5)
 * @LF_HOOK_SERVER_ROOM_OPENED: a room opened on the realm server
 *   (broadcast, the server's bus; M16 U16.5)
 * @LF_HOOK_SERVER_ROOM_CLOSED: a room closed on the realm server
 *   (broadcast, the server's bus; M16 U16.5)
 * @LF_HOOK_SERVER_CHAT: a chat line reaches the realm server; handlers
 *   may rewrite or block it (transform, the server's bus; M16 U16.5)
 * @LF_HOOK_SERVER_COMMAND: a player's slash command or a console line
 *   no server mod registered by name; a handler may take it
 *   (consumable, the server's bus; M16 U16.5)
 * @LF_HOOK_BOT_CHAT: a bot is about to say a line; a handler that
 *   consumes it speaks instead (consumable; M17 U17.2, docs/bots/bots.org)
 * @LF_HOOK_FINDER_ENTER: the player goes into a group finder instance; a
 *   handler that consumes it takes the player in itself (an M12 delve's
 *   layout), else the classic dungeon is entered (consumable; M19 U19.1,
 *   docs/online/finder.org)
 * @LF_HOOK_BIG_CONTENT_EVENT: something happened in the big content: a
 *   sigil found, a Firmament point earned, a super dungeon wing
 *   entered or cleared, a super dungeon completed, an Elite Gate opened
 *   or closed, a sea serpent risen, slain or gone (broadcast: fields
 *   "kind", "id", "number"; M19 U19.4, docs/bigcontent/00_index.org)
 * @LF_HOOK_APPEARANCE_UNLOCKED: an appearance entered the player's collection
 *   (broadcast; M21 U21.2, docs/items/transmog.org)
 * @LF_HOOK_TRANSMOG_APPLIED: an item's look was changed, reset or hidden at
 *   a transmogrifier (broadcast; M21 U21.2)
 * @LF_HOOK_ITEM_TOOLTIP: an item's tooltip was assembled; handlers add,
 *   replace or remove lines through lf.tooltip or
 *   lf_item_tooltips_get_building() (broadcast; M21 U21.3,
 *   docs/mods/tooltips.org)
 * @LF_HOOK_LOOT_FILTER_PREDICATE: a loot filter rule with a custom
 *   predicate asks whether an item matches it; an allow vote means it
 *   does (decision; M21 U21.4, docs/items/loot-filter.org)
 * @LF_HOOK_LOOT_FILTER_DECIDE: the loot filter chose an action for an
 *   item; handlers may change "action" (transform; M21 U21.4)
 * @LF_HOOK_SPIRIT_RELEASE: the dead player releases the spirit (WoW style
 *   death, death.mode spirit); "cancel" keeps the player at the prompt
 *   (transform; M21 U21.6, docs/combat/death.org)
 * @LF_HOOK_SPIRIT_HEALER: the spirit healer (or resurrection stone) the
 *   released ghost goes to is chosen; handlers may name another (transform;
 *   M21 U21.6)
 * @LF_HOOK_SPIRIT_RESURRECT: the ghost (or the dead at the prompt) is about
 *   to be resurrected; the penalties are read back and "cancel" refuses
 *   (transform; M21 U21.6)
 * @LF_HOOK_LOCATION_DISCOVERED: a location showed on the map for the first
 *   time (entered, found on approach, asked about, a quest's; gaps unit
 *   G7, achievements "map discovery")
 * @LF_HOOK_LAST: number of hook points; not a valid hook
 *
 * Every point where configuration, built-in features and mods can
 * attach behaviour.  See #LfHookReduction for how each point combines
 * handler results.
 *
 * Values are append-only: compiled C configurations and native mods
 * carry the numeric values, so new points are added before
 * %LF_HOOK_LAST in the milestone that introduces them, whatever their
 * reduction.  Scripts use the nicks.
 */
typedef enum {
	/* broadcast */
	LF_HOOK_CONFIG_LOADED,
	LF_HOOK_STARTUP,
	LF_HOOK_ARENA2_MOUNTED,
	LF_HOOK_MODS_LOADED,
	LF_HOOK_WORLD_READY,
	LF_HOOK_PRE_UPDATE,
	LF_HOOK_POST_UPDATE,
	LF_HOOK_PRE_DRAW,
	LF_HOOK_POST_DRAW,
	LF_HOOK_DRAW_HUD,
	LF_HOOK_LOCATION_ENTER,
	LF_HOOK_LOCATION_EXIT,
	LF_HOOK_DUNGEON_ENTER,
	LF_HOOK_DUNGEON_EXIT,
	LF_HOOK_INTERIOR_ENTER,
	LF_HOOK_INTERIOR_EXIT,
	LF_HOOK_MAP_PIXEL_CHANGED,
	LF_HOOK_TIME_OF_DAY,
	LF_HOOK_WEATHER_CHANGED,
	LF_HOOK_CAMERA_MODE_CHANGED,
	LF_HOOK_SAVE,
	LF_HOOK_LOAD,
	LF_HOOK_SHUTDOWN,

	/* consumable */
	LF_HOOK_INPUT_ACTION,
	LF_HOOK_CHAT_COMMAND,

	/* transform */
	LF_HOOK_ASSET_TEXTURE,
	LF_HOOK_ASSET_MODEL,
	LF_HOOK_ASSET_BLOCK,
	LF_HOOK_ASSET_LOCATION,
	LF_HOOK_SPAWN_FLAT,

	/* decision */
	LF_HOOK_TRAVEL_REQUEST,
	LF_HOOK_ENTER_BUILDING,

	/* M2 (walk the opening); reductions in lf_hook_point_get_reduction() */
	LF_HOOK_SPACE_CHANGED,
	LF_HOOK_NEW_GAME,
	LF_HOOK_ACTIVATE,
	LF_HOOK_ACTION_TRIGGERED,
	LF_HOOK_DOOR_OPENED,
	LF_HOOK_PLAYER_LANDED,
	LF_HOOK_UI_EVENT,
	LF_HOOK_UI_FRAME_CREATED,

	/* M3 (fight, loot, save); reductions in lf_hook_point_get_reduction() */
	LF_HOOK_ENTITY_SPAWNED,
	LF_HOOK_ENTITY_DIED,
	LF_HOOK_DAMAGE,
	LF_HOOK_ITEM_PICKED_UP,
	LF_HOOK_INVENTORY_CHANGED,
	LF_HOOK_PLAYER_DIED,
	LF_HOOK_LEVEL_UP,
	LF_HOOK_SAVE_SLOT_WRITTEN,

	/* M4 (front end, character creation, progression, audio, lighting);
	 * reductions in lf_hook_point_get_reduction() */
	LF_HOOK_CHARACTER_CREATED,
	LF_HOOK_REST_START,
	LF_HOOK_REST_END,
	LF_HOOK_MUSIC_CHANGED,
	LF_HOOK_VIDEO_STARTED,
	LF_HOOK_VIDEO_FINISHED,

	/* M5 (magic); reductions in lf_hook_point_get_reduction() */
	LF_HOOK_SPELL_CAST,
	LF_HOOK_SPELL_HIT,
	LF_HOOK_EFFECT_STARTED,
	LF_HOOK_EFFECT_ENDED,
	LF_HOOK_EFFECT_ROUND,
	LF_HOOK_MAGIC_ROUND,

	/* M7 quest lane (applied by the M6 contract) */
	LF_HOOK_QUEST_STARTED,
	LF_HOOK_QUEST_ENDED,
	LF_HOOK_QUEST_TASK_SET,
	LF_HOOK_QUEST_MESSAGE,
	LF_HOOK_QUEST_PROMPT,
	LF_HOOK_QUEST_REQUEST,

	/* M6 (towns); reductions in lf_hook_point_get_reduction() */
	LF_HOOK_NPC_CLICKED,
	LF_HOOK_TALK_STARTED,
	LF_HOOK_TALK_ENDED,
	LF_HOOK_TOPIC_ASKED,
	LF_HOOK_REPUTATION_CHANGED,
	LF_HOOK_FACTION_JOINED,
	LF_HOOK_GUILD_PROMOTED,
	LF_HOOK_ITEM_BOUGHT,
	LF_HOOK_ITEM_SOLD,
	LF_HOOK_CRIME_COMMITTED,
	LF_HOOK_ARRESTED,
	LF_HOOK_SENTENCED,
	LF_HOOK_BUILDING_LOCKED,

	/* M7 contract: the special and enemy AI lanes, cinematics, endings;
	 * reductions in lf_hook_point_get_reduction() */
	LF_HOOK_CURSE_CHANGED,
	LF_HOOK_DAEDRA_SUMMONED,
	LF_HOOK_ENEMY_SOUND,
	LF_HOOK_ENEMY_PACIFIED,
	LF_HOOK_ENEMY_PATH,
	LF_HOOK_QUEST_VIDEO,
	LF_HOOK_GAME_COMPLETED,

	/* M8 (U8.2): the quest log and guidance */
	LF_HOOK_QUEST_TRACKED,
	LF_HOOK_QUEST_ABANDONED,
	LF_HOOK_QUEST_HERALD,

	/* M8 (U8.3): action bars and macros */
	LF_HOOK_ACTION_USED,
	LF_HOOK_MACRO_FINISHED,

	/* M8 (U8.4): camera and HUD */
	LF_HOOK_DAMAGE_APPLIED,
	LF_HOOK_WORLD_TOOLTIP,

	/* M8 (U8.5): character windows and achievements */
	LF_HOOK_SKILL_RAISED,
	LF_HOOK_ACHIEVEMENT_UNLOCKED,

	/* M8 (U8.7): formula hooks, mod settings, play itself */
	LF_HOOK_FORMULA_TO_HIT,
	LF_HOOK_FORMULA_ARMOR,
	LF_HOOK_FORMULA_ATTACK_DAMAGE,
	LF_HOOK_FORMULA_SKILL_GAIN,
	LF_HOOK_FORMULA_PRICE,
	LF_HOOK_FORMULA_LOOT_LEVEL,
	LF_HOOK_FORMULA_GOLD,
	LF_HOOK_FORMULA_ENCUMBRANCE,
	LF_HOOK_FORMULA_LOCKPICK,
	LF_HOOK_FORMULA_MOVE_SPEED,
	LF_HOOK_FORMULA_FALL_DAMAGE,
	LF_HOOK_MOD_SETTING_CHANGED,
	LF_HOOK_AUTOPLAY_CHANGED,
	/* M10 (U10.2) */
	LF_HOOK_TRAVEL_STARTED,
	LF_HOOK_TRAVEL_STOPPED,
	/* M13 (U13.6) */
	LF_HOOK_LIVING_ACTIVITY,
	LF_HOOK_LIVING_GROUP_SPAWNED,
	LF_HOOK_CARAVAN_ATTACKED,
	LF_HOOK_RAID_ANNOUNCED,
	LF_HOOK_RAID_DEFEND,
	LF_HOOK_RAID_ENDED,

	/* M11 (U11.1): gear tiers */
	LF_HOOK_LOOT_GENERATED,
	LF_HOOK_LOOT_TIER,

	/* M11 (U11.2): elite and champion foes */
	LF_HOOK_ENEMY_PROMOTED,

	/* M11 (U11.3): rule mods */
	LF_HOOK_FORMULA_LOOT_MATERIAL,
	LF_HOOK_FORMULA_CLIMB,
	LF_HOOK_ITEM_USED,
	/* M11 (U11.4): progression */
	LF_HOOK_FORMULA_SPELL_COST,
	LF_HOOK_FORMULA_SPELL_MAGNITUDE,
	/* M11 (U11.5): combat feel */
	LF_HOOK_PLAYER_RESPAWN,
	LF_HOOK_ARROW_LANDED,
	/* M12 (U12.3): revenants and feuds */
	LF_HOOK_REVENANT_CREATED,
	LF_HOOK_REVENANT_RETURNED,
	LF_HOOK_REVENANT_ENDED,
	/* M12 (U12.4): the town watch */
	LF_HOOK_WATCH_CALLED,

	/* M12 (U12.5): delves */
	LF_HOOK_DELVE_STARTED,
	LF_HOOK_DELVE_COMPLETED,

	/* M13 (U13.1): professions and fishing */
	LF_HOOK_PROFESSION_GATHERED,
	LF_HOOK_PROFESSION_CRAFTED,
	LF_HOOK_FISH_CAUGHT,

	/* M13 (U13.2): world quests */
	LF_HOOK_WORLD_QUEST_STARTED,
	LF_HOOK_WORLD_QUEST_COMPLETED,
	LF_HOOK_WORLD_QUEST_EXPIRED,

	/* M13 (U13.3): hunts */
	LF_HOOK_HUNT_STARTED,
	LF_HOOK_HUNT_ENDED,

	/* M13 (U13.4): Oblivion gates and world bosses */
	LF_HOOK_GATE_OPENED,
	LF_HOOK_GATE_CLOSED,
	LF_HOOK_WORLD_BOSS_SPAWNED,
	LF_HOOK_WORLD_BOSS_DEFEATED,

	/* M13 (U13.5): real estate, businesses, investments */
	LF_HOOK_ESTATE_PRICE,
	LF_HOOK_ESTATE_EVENT,
	LF_HOOK_BUSINESS_DEMAND,
	LF_HOOK_BUSINESS_EVENT,
	LF_HOOK_INVESTMENT_EVENT,

	/* M13 (U13.7): survival */
	LF_HOOK_SURVIVAL_THRESHOLD,

	/* M13 (U13.8): law and standing */
	LF_HOOK_LAW_CHALLENGED,
	LF_HOOK_LAW_ANSWERED,
	LF_HOOK_BOUNTY_CHANGED,
	LF_HOOK_BANISHMENT_CHANGED,
	LF_HOOK_PENANCE_DONE,
	LF_HOOK_GUILD_EXPELLING,
	LF_HOOK_GUILD_PROBATION,
	LF_HOOK_ITEM_FENCED,
	LF_HOOK_COMMUNITY_SERVICE,
	/* M13 (U13.9): things to do */
	LF_HOOK_ACTIVITY_EVENT,
	/* M15 (U15.2): naval combat */
	LF_HOOK_NAVAL_ENGAGED,
	LF_HOOK_SHIP_SUNK,
	LF_HOOK_SHIP_CAPTURED,
	/* M16 (U16.2): presence */
	LF_HOOK_PEER_BODY_DRAW,
	LF_HOOK_CHAT_RECEIVED,
	/* M16 (U16.3): parties and raid groups */
	LF_HOOK_PARTY_KILL_CREDIT,
	/* M16 (U16.5): the realm server's bus (server-side mods) */
	LF_HOOK_SERVER_PLAYER_JOINED,
	LF_HOOK_SERVER_PLAYER_LEFT,
	LF_HOOK_SERVER_ROOM_OPENED,
	LF_HOOK_SERVER_ROOM_CLOSED,
	LF_HOOK_SERVER_CHAT,
	LF_HOOK_SERVER_COMMAND,
	/* M17 (U17.2): bots */
	LF_HOOK_BOT_CHAT,
	/* M19 (U19.1): the group finder */
	LF_HOOK_FINDER_ENTER,
	/* M19 (U19.4): the big content */
	LF_HOOK_BIG_CONTENT_EVENT,
	/* M21 (U21.2): appearance collection and transmog */
	LF_HOOK_APPEARANCE_UNLOCKED,
	LF_HOOK_TRANSMOG_APPLIED,

	/* M21 (U21.3): item tooltips */
	LF_HOOK_ITEM_TOOLTIP,
	/* M21 (U21.4): the loot filter's predicate and decision hooks */
	LF_HOOK_LOOT_FILTER_PREDICATE,
	LF_HOOK_LOOT_FILTER_DECIDE,
	/* M21 (U21.6): WoW style death */
	LF_HOOK_SPIRIT_RELEASE,
	LF_HOOK_SPIRIT_HEALER,
	LF_HOOK_SPIRIT_RESURRECT,
	/* G7: the map's discoveries */
	LF_HOOK_LOCATION_DISCOVERED,

	LF_HOOK_LAST
} LfHookPoint;

GType lf_hook_point_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HOOK_POINT (lf_hook_point_get_type())

/**
 * LfHookReduction:
 * @LF_HOOK_REDUCTION_BROADCAST: every handler runs; results are ignored
 * @LF_HOOK_REDUCTION_CONSUMABLE: handlers run in order until one returns %TRUE
 * @LF_HOOK_REDUCTION_TRANSFORM: every handler runs and may replace the
 *   event's subject; each sees the previous handler's result
 * @LF_HOOK_REDUCTION_DECISION: every handler may vote allow or deny;
 *   any deny wins, otherwise any allow wins, otherwise the caller's default
 *
 * How a hook point combines the results of its handlers.
 */
typedef enum {
	LF_HOOK_REDUCTION_BROADCAST,
	LF_HOOK_REDUCTION_CONSUMABLE,
	LF_HOOK_REDUCTION_TRANSFORM,
	LF_HOOK_REDUCTION_DECISION
} LfHookReduction;

GType lf_hook_reduction_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HOOK_REDUCTION (lf_hook_reduction_get_type())

/**
 * LfHookDecision:
 * @LF_HOOK_DECISION_NO_OPINION: the handler does not care
 * @LF_HOOK_DECISION_ALLOW: the handler allows the action
 * @LF_HOOK_DECISION_DENY: the handler forbids the action
 *
 * A vote cast by a handler on a %LF_HOOK_REDUCTION_DECISION hook.
 */
typedef enum {
	LF_HOOK_DECISION_NO_OPINION,
	LF_HOOK_DECISION_ALLOW,
	LF_HOOK_DECISION_DENY
} LfHookDecision;

GType lf_hook_decision_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HOOK_DECISION (lf_hook_decision_get_type())

/**
 * LfInstallSource:
 * @LF_INSTALL_SOURCE_ENV: the `LIBREFALL_ARENA2` environment variable
 * @LF_INSTALL_SOURCE_CLI: the `--arena2` command line option
 * @LF_INSTALL_SOURCE_C_CONFIG: the compiled C configuration
 * @LF_INSTALL_SOURCE_YAML_CONFIG: the YAML `arena2.path` key
 * @LF_INSTALL_SOURCE_STEAM: a native Steam library
 * @LF_INSTALL_SOURCE_STEAM_FLATPAK: a Flatpak Steam library
 * @LF_INSTALL_SOURCE_HEROIC: the Heroic launcher (GOG), native install
 * @LF_INSTALL_SOURCE_HEROIC_FLATPAK: the Heroic launcher (GOG), Flatpak install
 * @LF_INSTALL_SOURCE_WINE: a Wine or Bottles prefix
 * @LF_INSTALL_SOURCE_DFU: the path configured in Daggerfall Unity's settings
 * @LF_INSTALL_SOURCE_SEARCH_PATH: a user-configured `arena2.search-paths` entry
 * @LF_INSTALL_SOURCE_STANDARD: a well-known directory
 *
 * Where a candidate Daggerfall installation came from.  Values are in
 * precedence order: lower values win.
 */
typedef enum {
	LF_INSTALL_SOURCE_ENV,
	LF_INSTALL_SOURCE_CLI,
	LF_INSTALL_SOURCE_C_CONFIG,
	LF_INSTALL_SOURCE_YAML_CONFIG,
	LF_INSTALL_SOURCE_STEAM,
	LF_INSTALL_SOURCE_STEAM_FLATPAK,
	LF_INSTALL_SOURCE_HEROIC,
	LF_INSTALL_SOURCE_HEROIC_FLATPAK,
	LF_INSTALL_SOURCE_WINE,
	LF_INSTALL_SOURCE_DFU,
	LF_INSTALL_SOURCE_SEARCH_PATH,
	LF_INSTALL_SOURCE_STANDARD
} LfInstallSource;

GType lf_install_source_get_type(void) G_GNUC_CONST;
#define LF_TYPE_INSTALL_SOURCE (lf_install_source_get_type())

/**
 * LfInstallStatus:
 * @LF_INSTALL_STATUS_VALID: an ARENA2 directory with every required file
 * @LF_INSTALL_STATUS_INCOMPLETE: an ARENA2 directory missing required files
 * @LF_INSTALL_STATUS_NOT_FOUND: no ARENA2 directory at or below the path
 *
 * Validation result for a candidate installation.
 */
typedef enum {
	LF_INSTALL_STATUS_VALID,
	LF_INSTALL_STATUS_INCOMPLETE,
	LF_INSTALL_STATUS_NOT_FOUND
} LfInstallStatus;

GType lf_install_status_get_type(void) G_GNUC_CONST;
#define LF_TYPE_INSTALL_STATUS (lf_install_status_get_type())

/**
 * LfCameraMode:
 * @LF_CAMERA_MODE_FREE: detached fly camera (viewer and debugging)
 * @LF_CAMERA_MODE_FIRST_PERSON: classic first-person view
 * @LF_CAMERA_MODE_THIRD_PERSON: over-the-shoulder orbit camera
 *
 * Player camera modes.
 */
typedef enum {
	LF_CAMERA_MODE_FREE,
	LF_CAMERA_MODE_FIRST_PERSON,
	LF_CAMERA_MODE_THIRD_PERSON
} LfCameraMode;

GType lf_camera_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CAMERA_MODE (lf_camera_mode_get_type())

/**
 * LfSpace:
 * @LF_SPACE_NONE: nothing is loaded yet (a session before its start)
 * @LF_SPACE_EXTERIOR: the streamed overworld (#LfOverworld)
 * @LF_SPACE_DUNGEON: a dungeon built from RDB blocks
 * @LF_SPACE_INTERIOR: a building interior built from an RMB block
 *
 * The world space the player is in; see #LfWorld.
 */
typedef enum {
	LF_SPACE_NONE,
	LF_SPACE_EXTERIOR,
	LF_SPACE_DUNGEON,
	LF_SPACE_INTERIOR
} LfSpace;

GType lf_space_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPACE (lf_space_get_type())

/**
 * LfArrival:
 * @LF_ARRIVAL_ORIGIN: the map pixel's location start marker, or the
 *   pixel's centre on the ground without a location (Daggerfall Unity's
 *   `RepositionMethods.Origin`)
 * @LF_ARRIVAL_RANDOM_START_MARKER: a random start marker of the
 *   location, chosen with the session's seeded random source
 * @LF_ARRIVAL_DUNGEON_ENTRANCE: outside the location's dungeon entrance,
 *   facing away from it (`RepositionMethods.DungeonEntrance`)
 * @LF_ARRIVAL_KEEP: keep the player's position relative to the map
 *   pixel (fast travel within a pixel, script teleports)
 *
 * Where lf_world_teleport_map_pixel() puts the player.
 */
typedef enum {
	LF_ARRIVAL_ORIGIN,
	LF_ARRIVAL_RANDOM_START_MARKER,
	LF_ARRIVAL_DUNGEON_ENTRANCE,
	LF_ARRIVAL_KEEP
} LfArrival;

GType lf_arrival_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ARRIVAL (lf_arrival_get_type())

/**
 * LfSceneObjectKind:
 * @LF_SCENE_OBJECT_KIND_ACTION: an RDB model with an action record
 *   (moving walls, levers, platforms, switches)
 * @LF_SCENE_OBJECT_KIND_DOOR: an action door (RDB door models, RMB
 *   interior doors) that swings open around its hinge
 * @LF_SCENE_OBJECT_KIND_CONTAINER: a lootable container (filled in M3)
 * @LF_SCENE_OBJECT_KIND_STATIC_DOOR: a building entrance or exit
 *   trigger (RMB exterior door, interior exit door, dungeon exit door);
 *   has no model of its own
 *
 * What a movable or activatable #LfSceneObject is.
 */
typedef enum {
	LF_SCENE_OBJECT_KIND_ACTION,
	LF_SCENE_OBJECT_KIND_DOOR,
	LF_SCENE_OBJECT_KIND_CONTAINER,
	LF_SCENE_OBJECT_KIND_STATIC_DOOR
} LfSceneObjectKind;

GType lf_scene_object_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SCENE_OBJECT_KIND (lf_scene_object_kind_get_type())

/**
 * LfActionKind:
 * @LF_ACTION_KIND_NONE: no action
 * @LF_ACTION_KIND_TRANSLATION: move along the action axis
 * @LF_ACTION_KIND_POSITIVE_X: move along +X
 * @LF_ACTION_KIND_NEGATIVE_X: move along -X
 * @LF_ACTION_KIND_POSITIVE_Y: move along +Y
 * @LF_ACTION_KIND_NEGATIVE_Y: move along -Y
 * @LF_ACTION_KIND_POSITIVE_Z: move along +Z
 * @LF_ACTION_KIND_NEGATIVE_Z: move along -Z
 * @LF_ACTION_KIND_ROTATION: rotate around the action axis
 * @LF_ACTION_KIND_CAST_SPELL: cast a spell at the player (M5)
 * @LF_ACTION_KIND_SHOW_TEXT: show a TEXT.RSC message
 * @LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT: show a message and ask for input
 * @LF_ACTION_KIND_TELEPORT: move the player to the target object
 * @LF_ACTION_KIND_LOCK_DOOR: lock the target door
 * @LF_ACTION_KIND_UNLOCK_DOOR: unlock the target door
 * @LF_ACTION_KIND_OPEN_DOOR: unlock and open the target door
 * @LF_ACTION_KIND_CLOSE_DOOR: close the target door (relock if it started locked)
 * @LF_ACTION_KIND_HURT21: hurt the player, random range
 * @LF_ACTION_KIND_HURT22: hurt the player, level times magnitude
 * @LF_ACTION_KIND_HURT23: hurt the player, level times magnitude
 * @LF_ACTION_KIND_HURT24: hurt the player, level times magnitude
 * @LF_ACTION_KIND_HURT25: hurt the player, level times magnitude
 * @LF_ACTION_KIND_POISON: poison the player
 * @LF_ACTION_KIND_UNKNOWN27: unknown classic action 27
 * @LF_ACTION_KIND_DRAIN_MAGICKA: drain magicka by the magnitude
 * @LF_ACTION_KIND_DIALOGUE: start a dialogue
 * @LF_ACTION_KIND_ACTIVATE: activate the next object in the chain
 * @LF_ACTION_KIND_SET_GLOBAL_VAR: set a quest global variable
 * @LF_ACTION_KIND_UNKNOWN32: unknown classic action 32
 * @LF_ACTION_KIND_UNKNOWN50: unknown classic action 50
 * @LF_ACTION_KIND_DOOR_TEXT: show text when clicked in info mode
 * @LF_ACTION_KIND_UNKNOWN100: unknown classic action 100
 *
 * RDB action types.  The values are the classic action byte (Daggerfall
 * Unity's `DFBlock.RdbActionFlags`), so a block's byte converts with a
 * cast after checking it is a member.
 */
typedef enum {
	LF_ACTION_KIND_NONE = 0x00,
	LF_ACTION_KIND_TRANSLATION = 0x01,
	LF_ACTION_KIND_POSITIVE_X = 0x02,
	LF_ACTION_KIND_NEGATIVE_X = 0x03,
	LF_ACTION_KIND_POSITIVE_Y = 0x04,
	LF_ACTION_KIND_NEGATIVE_Y = 0x05,
	LF_ACTION_KIND_POSITIVE_Z = 0x06,
	LF_ACTION_KIND_NEGATIVE_Z = 0x07,
	LF_ACTION_KIND_ROTATION = 0x08,
	LF_ACTION_KIND_CAST_SPELL = 0x09,
	LF_ACTION_KIND_SHOW_TEXT = 0x0B,
	LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT = 0x0C,
	LF_ACTION_KIND_TELEPORT = 0x0E,
	LF_ACTION_KIND_LOCK_DOOR = 0x10,
	LF_ACTION_KIND_UNLOCK_DOOR = 0x11,
	LF_ACTION_KIND_OPEN_DOOR = 0x12,
	LF_ACTION_KIND_CLOSE_DOOR = 0x14,
	LF_ACTION_KIND_HURT21 = 0x15,
	LF_ACTION_KIND_HURT22 = 0x16,
	LF_ACTION_KIND_HURT23 = 0x17,
	LF_ACTION_KIND_HURT24 = 0x18,
	LF_ACTION_KIND_HURT25 = 0x19,
	LF_ACTION_KIND_POISON = 0x1A,
	LF_ACTION_KIND_UNKNOWN27 = 0x1B,
	LF_ACTION_KIND_DRAIN_MAGICKA = 0x1C,
	LF_ACTION_KIND_DIALOGUE = 0x1D,
	LF_ACTION_KIND_ACTIVATE = 0x1E,
	LF_ACTION_KIND_SET_GLOBAL_VAR = 0x1F,
	LF_ACTION_KIND_UNKNOWN32 = 0x20,
	LF_ACTION_KIND_UNKNOWN50 = 0x32,
	LF_ACTION_KIND_DOOR_TEXT = 0x63,
	LF_ACTION_KIND_UNKNOWN100 = 0x64
} LfActionKind;

GType lf_action_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTION_KIND (lf_action_kind_get_type())

/**
 * LfActivationMode:
 * @LF_ACTIVATION_MODE_STEAL: steal (pickpocket, take owned items)
 * @LF_ACTIVATION_MODE_GRAB: the default mode: use, open, take
 * @LF_ACTIVATION_MODE_INFO: describe what is under the crosshair
 * @LF_ACTIVATION_MODE_TALK: talk to people
 *
 * Daggerfall's activation modes (Daggerfall Unity's
 * `PlayerActivateModes`).
 */
typedef enum {
	LF_ACTIVATION_MODE_STEAL,
	LF_ACTIVATION_MODE_GRAB,
	LF_ACTIVATION_MODE_INFO,
	LF_ACTIVATION_MODE_TALK
} LfActivationMode;

GType lf_activation_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTIVATION_MODE (lf_activation_mode_get_type())

/**
 * LfActivationOutcome:
 * @LF_ACTIVATION_OUTCOME_NOTHING: the ray hit nothing activatable
 * @LF_ACTIVATION_OUTCOME_OUT_OF_REACH: something activatable, too far away
 * @LF_ACTIVATION_OUTCOME_CONSUMED: an %LF_HOOK_ACTIVATE handler took over
 * @LF_ACTIVATION_OUTCOME_DOOR_TOGGLED: an action door started opening or closing
 * @LF_ACTIVATION_OUTCOME_DOOR_LOCKED: the door is locked
 * @LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED: an action chain started
 * @LF_ACTIVATION_OUTCOME_ENTERED_BUILDING: the player entered a building
 * @LF_ACTIVATION_OUTCOME_BUILDING_DENIED: %LF_HOOK_ENTER_BUILDING denied entry
 * @LF_ACTIVATION_OUTCOME_EXITED: the player left an interior or dungeon
 * @LF_ACTIVATION_OUTCOME_LADDER: the player climbed a ladder
 * @LF_ACTIVATION_OUTCOME_INFO: info mode described the target
 * @LF_ACTIVATION_OUTCOME_CONTAINER_OPENED: a treasure pile, corpse or
 *   dropped loot within reach opened (#LfSession::container-opened; M3)
 * @LF_ACTIVATION_OUTCOME_NPC: a person within reach was clicked
 *   (lf_npc_manager_click(); M6)
 *
 * What one lf_activation_activate() call did.
 */
typedef enum {
	LF_ACTIVATION_OUTCOME_NOTHING,
	LF_ACTIVATION_OUTCOME_OUT_OF_REACH,
	LF_ACTIVATION_OUTCOME_CONSUMED,
	LF_ACTIVATION_OUTCOME_DOOR_TOGGLED,
	LF_ACTIVATION_OUTCOME_DOOR_LOCKED,
	LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED,
	LF_ACTIVATION_OUTCOME_ENTERED_BUILDING,
	LF_ACTIVATION_OUTCOME_BUILDING_DENIED,
	LF_ACTIVATION_OUTCOME_EXITED,
	LF_ACTIVATION_OUTCOME_LADDER,
	LF_ACTIVATION_OUTCOME_INFO,
	LF_ACTIVATION_OUTCOME_CONTAINER_OPENED,
	LF_ACTIVATION_OUTCOME_NPC
} LfActivationOutcome;

GType lf_activation_outcome_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTIVATION_OUTCOME (lf_activation_outcome_get_type())

/**
 * LfMotorState:
 * @LF_MOTOR_STATE_IDLE: on the ground, not moving
 * @LF_MOTOR_STATE_WALK: on the ground, walking
 * @LF_MOTOR_STATE_RUN: on the ground, running
 * @LF_MOTOR_STATE_SNEAK: on the ground, sneaking (half speed, quiet)
 * @LF_MOTOR_STATE_CROUCH: on the ground, crouched (lower capsule)
 * @LF_MOTOR_STATE_JUMP: airborne, rising from a jump
 * @LF_MOTOR_STATE_FALL: airborne, falling
 * @LF_MOTOR_STATE_NOCLIP: `debug.noclip`: flying through geometry
 *
 * What the #LfPlayerMotor is doing.  Swimming, climbing and levitation
 * are added by later milestones (append-only).
 */
typedef enum {
	LF_MOTOR_STATE_IDLE,
	LF_MOTOR_STATE_WALK,
	LF_MOTOR_STATE_RUN,
	LF_MOTOR_STATE_SNEAK,
	LF_MOTOR_STATE_CROUCH,
	LF_MOTOR_STATE_JUMP,
	LF_MOTOR_STATE_FALL,
	LF_MOTOR_STATE_NOCLIP
} LfMotorState;

GType lf_motor_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOTOR_STATE (lf_motor_state_get_type())

/**
 * LfUiSkinKind:
 * @LF_UI_SKIN_KIND_CLASSIC: Daggerfall's own art: 320x200 virtual
 *   canvas, FNT fonts, IMG/CIF textures
 * @LF_UI_SKIN_KIND_MODERN: libregnum's themed widgets at native resolution
 * @LF_UI_SKIN_KIND_PLUS: M14 (U14.5): the modern canvas and text with
 *   librefall's own procedural nine-slice panels, shadows and hover glows
 *
 * The UI skins selectable with `ui.skin`.
 */
typedef enum {
	LF_UI_SKIN_KIND_CLASSIC,
	LF_UI_SKIN_KIND_MODERN,
	LF_UI_SKIN_KIND_PLUS
} LfUiSkinKind;

GType lf_ui_skin_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_SKIN_KIND (lf_ui_skin_kind_get_type())

/**
 * LfUiTheme:
 * @LF_UI_THEME_ELLESMERE: dark panels and a teal accent (the default).
 *   The colours are librefall's own, inspired by the look of EllesmereUI;
 *   none of that addon's code or art is included
 * @LF_UI_THEME_GILT: the original Plus panels, dark slate with a gilt rim
 *
 * Colour sets for the modern and Plus skins, selected with `ui.theme`.
 */
typedef enum {
	LF_UI_THEME_ELLESMERE,
	LF_UI_THEME_GILT
} LfUiTheme;

GType lf_ui_theme_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_THEME (lf_ui_theme_get_type())

/**
 * LfNameplateMode:
 * @LF_NAMEPLATE_MODE_OFF: no plates
 * @LF_NAMEPLATE_MODE_ENEMIES: hostile foes only
 * @LF_NAMEPLATE_MODE_ALL: hostile foes, allies, town defenders and
 *   living people
 *
 * The nameplate cycle (`ui.nameplates`).  V steps off, then enemies,
 * then enemies and friendlies, then off again.
 */
typedef enum {
	LF_NAMEPLATE_MODE_OFF,
	LF_NAMEPLATE_MODE_ENEMIES,
	LF_NAMEPLATE_MODE_ALL
} LfNameplateMode;

GType lf_nameplate_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NAMEPLATE_MODE (lf_nameplate_mode_get_type())

/**
 * LfUiStrata:
 * @LF_UI_STRATA_BACKGROUND: below everything
 * @LF_UI_STRATA_LOW: HUD decorations
 * @LF_UI_STRATA_MEDIUM: the default for new frames
 * @LF_UI_STRATA_HIGH: windows above the HUD
 * @LF_UI_STRATA_DIALOG: modal dialogs
 * @LF_UI_STRATA_FULLSCREEN: full-screen windows (maps, inventory)
 * @LF_UI_STRATA_FULLSCREEN_DIALOG: dialogs over full-screen windows
 * @LF_UI_STRATA_TOOLTIP: tooltips, always on top
 *
 * Draw layers of #LfUiFrame, bottom to top (World of Warcraft's frame
 * strata).  Within a stratum, frames draw by level, then creation order.
 */
typedef enum {
	LF_UI_STRATA_BACKGROUND,
	LF_UI_STRATA_LOW,
	LF_UI_STRATA_MEDIUM,
	LF_UI_STRATA_HIGH,
	LF_UI_STRATA_DIALOG,
	LF_UI_STRATA_FULLSCREEN,
	LF_UI_STRATA_FULLSCREEN_DIALOG,
	LF_UI_STRATA_TOOLTIP
} LfUiStrata;

GType lf_ui_strata_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_STRATA (lf_ui_strata_get_type())

/**
 * LfUiPoint:
 * @LF_UI_POINT_TOP_LEFT: top-left corner
 * @LF_UI_POINT_TOP: middle of the top edge
 * @LF_UI_POINT_TOP_RIGHT: top-right corner
 * @LF_UI_POINT_LEFT: middle of the left edge
 * @LF_UI_POINT_CENTER: centre
 * @LF_UI_POINT_RIGHT: middle of the right edge
 * @LF_UI_POINT_BOTTOM_LEFT: bottom-left corner
 * @LF_UI_POINT_BOTTOM: middle of the bottom edge
 * @LF_UI_POINT_BOTTOM_RIGHT: bottom-right corner
 *
 * Anchor points of a frame's rectangle.
 */
typedef enum {
	LF_UI_POINT_TOP_LEFT,
	LF_UI_POINT_TOP,
	LF_UI_POINT_TOP_RIGHT,
	LF_UI_POINT_LEFT,
	LF_UI_POINT_CENTER,
	LF_UI_POINT_RIGHT,
	LF_UI_POINT_BOTTOM_LEFT,
	LF_UI_POINT_BOTTOM,
	LF_UI_POINT_BOTTOM_RIGHT
} LfUiPoint;

GType lf_ui_point_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_POINT (lf_ui_point_get_type())

/**
 * LfUiScript:
 * @LF_UI_SCRIPT_ON_LOAD: the frame was created and its template applied
 * @LF_UI_SCRIPT_ON_UPDATE: every UI update; args "elapsed" (double)
 * @LF_UI_SCRIPT_ON_EVENT: a registered event fired; args "event" plus the
 *   event's own fields
 * @LF_UI_SCRIPT_ON_SHOW: the frame became shown
 * @LF_UI_SCRIPT_ON_HIDE: the frame became hidden
 * @LF_UI_SCRIPT_ON_CLICK: clicked; args "button" (int), "x", "y"
 * @LF_UI_SCRIPT_ON_ENTER: the pointer entered the frame
 * @LF_UI_SCRIPT_ON_LEAVE: the pointer left the frame
 * @LF_UI_SCRIPT_ON_KEY_DOWN: a key went down while the frame had keyboard
 *   focus; args "key" (string)
 * @LF_UI_SCRIPT_ON_DRAG_START: a drag started on the frame
 * @LF_UI_SCRIPT_ON_DRAG_STOP: a drag ended
 * @LF_UI_SCRIPT_ON_VALUE_CHANGED: a slider/check/edit value changed;
 *   args "value"
 *
 * Script slots of an #LfUiFrame (World of Warcraft's `OnLoad`, ...).  The
 * nicks are "on-load", "on-update", ...; the `lf.ui` script API also
 * accepts the WoW spelling ("OnLoad").
 */
typedef enum {
	LF_UI_SCRIPT_ON_LOAD,
	LF_UI_SCRIPT_ON_UPDATE,
	LF_UI_SCRIPT_ON_EVENT,
	LF_UI_SCRIPT_ON_SHOW,
	LF_UI_SCRIPT_ON_HIDE,
	LF_UI_SCRIPT_ON_CLICK,
	LF_UI_SCRIPT_ON_ENTER,
	LF_UI_SCRIPT_ON_LEAVE,
	LF_UI_SCRIPT_ON_KEY_DOWN,
	LF_UI_SCRIPT_ON_DRAG_START,
	LF_UI_SCRIPT_ON_DRAG_STOP,
	LF_UI_SCRIPT_ON_VALUE_CHANGED
} LfUiScript;

GType lf_ui_script_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_SCRIPT (lf_ui_script_get_type())

/**
 * LfUiJustify:
 * @LF_UI_JUSTIFY_LEFT: left (or top) aligned
 * @LF_UI_JUSTIFY_CENTER: centred
 * @LF_UI_JUSTIFY_RIGHT: right (or bottom) aligned
 *
 * Text alignment of an #LfUiFontString.
 */
typedef enum {
	LF_UI_JUSTIFY_LEFT,
	LF_UI_JUSTIFY_CENTER,
	LF_UI_JUSTIFY_RIGHT
} LfUiJustify;

GType lf_ui_justify_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_JUSTIFY (lf_ui_justify_get_type())


/* ------------------------------------------------------------------ */
/* M3 (fight, loot, save): entities, items, combat, saves               */

/**
 * LfAttribute:
 * @LF_ATTRIBUTE_STRENGTH: Strength: damage modifier, encumbrance
 * @LF_ATTRIBUTE_INTELLIGENCE: Intelligence: spell points
 * @LF_ATTRIBUTE_WILLPOWER: Willpower: magic resistance
 * @LF_ATTRIBUTE_AGILITY: Agility: to-hit modifier
 * @LF_ATTRIBUTE_ENDURANCE: Endurance: hit points, healing
 * @LF_ATTRIBUTE_PERSONALITY: Personality: reactions, prices
 * @LF_ATTRIBUTE_SPEED: Speed: movement and attack speed
 * @LF_ATTRIBUTE_LUCK: Luck: a little of everything
 *
 * The eight primary attributes (Daggerfall Unity's `DFCareer.Stats`).
 * Values index #LfCareer.attributes and lf_entity_get_attribute().
 */
typedef enum {
	LF_ATTRIBUTE_STRENGTH,
	LF_ATTRIBUTE_INTELLIGENCE,
	LF_ATTRIBUTE_WILLPOWER,
	LF_ATTRIBUTE_AGILITY,
	LF_ATTRIBUTE_ENDURANCE,
	LF_ATTRIBUTE_PERSONALITY,
	LF_ATTRIBUTE_SPEED,
	LF_ATTRIBUTE_LUCK
} LfAttribute;

GType lf_attribute_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ATTRIBUTE (lf_attribute_get_type())

/**
 * LfSkill:
 * @LF_SKILL_NONE: no skill
 * @LF_SKILL_MEDICAL: Medical
 * @LF_SKILL_ETIQUETTE: Etiquette
 * @LF_SKILL_STREETWISE: Streetwise
 * @LF_SKILL_JUMPING: Jumping
 * @LF_SKILL_ORCISH: Orcish
 * @LF_SKILL_HARPY: Harpy
 * @LF_SKILL_GIANTISH: Giantish
 * @LF_SKILL_DRAGONISH: Dragonish
 * @LF_SKILL_NYMPH: Nymph
 * @LF_SKILL_DAEDRIC: Daedric
 * @LF_SKILL_SPRIGGAN: Spriggan
 * @LF_SKILL_CENTAURIAN: Centaurian
 * @LF_SKILL_IMPISH: Impish
 * @LF_SKILL_LOCKPICKING: Lockpicking
 * @LF_SKILL_MERCANTILE: Mercantile
 * @LF_SKILL_PICKPOCKET: Pickpocket
 * @LF_SKILL_STEALTH: Stealth
 * @LF_SKILL_SWIMMING: Swimming
 * @LF_SKILL_CLIMBING: Climbing
 * @LF_SKILL_BACKSTABBING: Backstabbing
 * @LF_SKILL_DODGING: Dodging
 * @LF_SKILL_RUNNING: Running
 * @LF_SKILL_DESTRUCTION: Destruction
 * @LF_SKILL_RESTORATION: Restoration
 * @LF_SKILL_ILLUSION: Illusion
 * @LF_SKILL_ALTERATION: Alteration
 * @LF_SKILL_THAUMATURGY: Thaumaturgy
 * @LF_SKILL_MYSTICISM: Mysticism
 * @LF_SKILL_SHORT_BLADE: Short Blade
 * @LF_SKILL_LONG_BLADE: Long Blade
 * @LF_SKILL_HAND_TO_HAND: Hand-to-Hand
 * @LF_SKILL_AXE: Axe
 * @LF_SKILL_BLUNT_WEAPON: Blunt Weapon
 * @LF_SKILL_ARCHERY: Archery
 * @LF_SKILL_CRITICAL_STRIKE: Critical Strike
 *
 * The 35 skills (Daggerfall Unity's `DFCareer.Skills`); the values are the
 * classic skill numbers used by CLASS*.CFG and ENEMY*.CFG.  %LF_SKILL_NONE
 * marks an empty primary/major/minor slot.
 */
typedef enum {
	LF_SKILL_NONE = -1,
	LF_SKILL_MEDICAL = 0,
	LF_SKILL_ETIQUETTE = 1,
	LF_SKILL_STREETWISE = 2,
	LF_SKILL_JUMPING = 3,
	LF_SKILL_ORCISH = 4,
	LF_SKILL_HARPY = 5,
	LF_SKILL_GIANTISH = 6,
	LF_SKILL_DRAGONISH = 7,
	LF_SKILL_NYMPH = 8,
	LF_SKILL_DAEDRIC = 9,
	LF_SKILL_SPRIGGAN = 10,
	LF_SKILL_CENTAURIAN = 11,
	LF_SKILL_IMPISH = 12,
	LF_SKILL_LOCKPICKING = 13,
	LF_SKILL_MERCANTILE = 14,
	LF_SKILL_PICKPOCKET = 15,
	LF_SKILL_STEALTH = 16,
	LF_SKILL_SWIMMING = 17,
	LF_SKILL_CLIMBING = 18,
	LF_SKILL_BACKSTABBING = 19,
	LF_SKILL_DODGING = 20,
	LF_SKILL_RUNNING = 21,
	LF_SKILL_DESTRUCTION = 22,
	LF_SKILL_RESTORATION = 23,
	LF_SKILL_ILLUSION = 24,
	LF_SKILL_ALTERATION = 25,
	LF_SKILL_THAUMATURGY = 26,
	LF_SKILL_MYSTICISM = 27,
	LF_SKILL_SHORT_BLADE = 28,
	LF_SKILL_LONG_BLADE = 29,
	LF_SKILL_HAND_TO_HAND = 30,
	LF_SKILL_AXE = 31,
	LF_SKILL_BLUNT_WEAPON = 32,
	LF_SKILL_ARCHERY = 33,
	LF_SKILL_CRITICAL_STRIKE = 34
} LfSkill;

GType lf_skill_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SKILL (lf_skill_get_type())

/**
 * LfResistance:
 * @LF_RESISTANCE_PARALYSIS: paralysis
 * @LF_RESISTANCE_MAGIC: magic
 * @LF_RESISTANCE_POISON: poison
 * @LF_RESISTANCE_FIRE: fire
 * @LF_RESISTANCE_FROST: frost
 * @LF_RESISTANCE_SHOCK: shock
 * @LF_RESISTANCE_DISEASE: disease
 *
 * The effect kinds a career tolerates (Daggerfall Unity's `DFCareer`
 * tolerance fields and `EffectFlags`, bit = 1 << value).  Values index
 * #LfCareer.tolerances.
 */
typedef enum {
	LF_RESISTANCE_PARALYSIS,
	LF_RESISTANCE_MAGIC,
	LF_RESISTANCE_POISON,
	LF_RESISTANCE_FIRE,
	LF_RESISTANCE_FROST,
	LF_RESISTANCE_SHOCK,
	LF_RESISTANCE_DISEASE
} LfResistance;

GType lf_resistance_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RESISTANCE (lf_resistance_get_type())

/**
 * LfTolerance:
 * @LF_TOLERANCE_NORMAL: no special tolerance
 * @LF_TOLERANCE_IMMUNE: immune
 * @LF_TOLERANCE_RESISTANT: resistant
 * @LF_TOLERANCE_LOW_TOLERANCE: low tolerance
 * @LF_TOLERANCE_CRITICAL_WEAKNESS: critical weakness
 *
 * How a career tolerates an #LfResistance (Daggerfall Unity's
 * `DFCareer.Tolerance`).
 */
typedef enum {
	LF_TOLERANCE_NORMAL,
	LF_TOLERANCE_IMMUNE,
	LF_TOLERANCE_RESISTANT,
	LF_TOLERANCE_LOW_TOLERANCE,
	LF_TOLERANCE_CRITICAL_WEAKNESS
} LfTolerance;

GType lf_tolerance_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TOLERANCE (lf_tolerance_get_type())

/**
 * LfProficiencyGroup:
 * @LF_PROFICIENCY_GROUP_SHORT_BLADES: short blades
 * @LF_PROFICIENCY_GROUP_LONG_BLADES: long blades
 * @LF_PROFICIENCY_GROUP_HAND_TO_HAND: hand-to-hand
 * @LF_PROFICIENCY_GROUP_AXES: axes
 * @LF_PROFICIENCY_GROUP_BLUNT_WEAPONS: blunt weapons
 * @LF_PROFICIENCY_GROUP_MISSILE_WEAPONS: missile weapons
 *
 * Weapon groups a career is forbidden or expert in (Daggerfall Unity's
 * `DFCareer.ProficiencyFlags`, bit = 1 << value).  Values index
 * #LfCareer.proficiencies.
 */
typedef enum {
	LF_PROFICIENCY_GROUP_SHORT_BLADES,
	LF_PROFICIENCY_GROUP_LONG_BLADES,
	LF_PROFICIENCY_GROUP_HAND_TO_HAND,
	LF_PROFICIENCY_GROUP_AXES,
	LF_PROFICIENCY_GROUP_BLUNT_WEAPONS,
	LF_PROFICIENCY_GROUP_MISSILE_WEAPONS
} LfProficiencyGroup;

GType lf_proficiency_group_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PROFICIENCY_GROUP (lf_proficiency_group_get_type())

/**
 * LfProficiency:
 * @LF_PROFICIENCY_NORMAL: normal
 * @LF_PROFICIENCY_FORBIDDEN: forbidden
 * @LF_PROFICIENCY_EXPERT: expert
 *
 * Skill level of a career with a weapon group (Daggerfall Unity's
 * `DFCareer.Proficiency`).
 */
typedef enum {
	LF_PROFICIENCY_NORMAL,
	LF_PROFICIENCY_FORBIDDEN,
	LF_PROFICIENCY_EXPERT
} LfProficiency;

GType lf_proficiency_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PROFICIENCY (lf_proficiency_get_type())

/**
 * LfAttackModifier:
 * @LF_ATTACK_MODIFIER_NORMAL: no modifier
 * @LF_ATTACK_MODIFIER_BONUS: bonus to hit and damage
 * @LF_ATTACK_MODIFIER_PHOBIA: phobia: penalty
 *
 * A career's attitude towards an enemy group (Daggerfall Unity's
 * `DFCareer.AttackModifier`).
 */
typedef enum {
	LF_ATTACK_MODIFIER_NORMAL,
	LF_ATTACK_MODIFIER_BONUS,
	LF_ATTACK_MODIFIER_PHOBIA
} LfAttackModifier;

GType lf_attack_modifier_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ATTACK_MODIFIER (lf_attack_modifier_get_type())

/**
 * LfEntityKind:
 * @LF_ENTITY_KIND_PLAYER: the player (#LfPlayer)
 * @LF_ENTITY_KIND_MONSTER: a monster (#LfEnemy, MONSTER.BSA career ENEMY000..042)
 * @LF_ENTITY_KIND_CLASS: a humanoid enemy with a class career (#LfEnemy, ids 128..146)
 * @LF_ENTITY_KIND_NPC: a town person (M6)
 *
 * What an #LfEntity is.
 */
typedef enum {
	LF_ENTITY_KIND_PLAYER,
	LF_ENTITY_KIND_MONSTER,
	LF_ENTITY_KIND_CLASS,
	LF_ENTITY_KIND_NPC
} LfEntityKind;

GType lf_entity_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ENTITY_KIND (lf_entity_kind_get_type())

/**
 * LfMobileTeam:
 * @LF_MOBILE_TEAM_PLAYER_ENEMY: hostile to the player only
 * @LF_MOBILE_TEAM_PLAYER_ALLY: the player and allies
 * @LF_MOBILE_TEAM_VERMIN: rats, bats
 * @LF_MOBILE_TEAM_SPRIGGANS: spriggans
 * @LF_MOBILE_TEAM_BEARS: bears
 * @LF_MOBILE_TEAM_TIGERS: tigers
 * @LF_MOBILE_TEAM_SPIDERS: spiders
 * @LF_MOBILE_TEAM_ORCS: orcs
 * @LF_MOBILE_TEAM_CENTAURS: centaurs
 * @LF_MOBILE_TEAM_WERECREATURES: werecreatures
 * @LF_MOBILE_TEAM_NYMPHS: nymphs
 * @LF_MOBILE_TEAM_AQUATIC: water creatures
 * @LF_MOBILE_TEAM_HARPIES: harpies
 * @LF_MOBILE_TEAM_UNDEAD: undead
 * @LF_MOBILE_TEAM_GIANTS: giants
 * @LF_MOBILE_TEAM_SCORPIONS: scorpions
 * @LF_MOBILE_TEAM_MAGIC: atronachs, imps
 * @LF_MOBILE_TEAM_DAEDRA: daedra
 * @LF_MOBILE_TEAM_DRAGONLINGS: dragonlings
 * @LF_MOBILE_TEAM_KNIGHTS_AND_MAGES: knights and mages
 * @LF_MOBILE_TEAM_CRIMINALS: criminals
 * @LF_MOBILE_TEAM_CITY_WATCH: the city watch
 *
 * Enemy teams (Daggerfall Unity's `MobileTeams`); enemies of different
 * teams fight each other with `enhancements.enemy-infighting`.
 */
typedef enum {
	LF_MOBILE_TEAM_PLAYER_ENEMY,
	LF_MOBILE_TEAM_PLAYER_ALLY,
	LF_MOBILE_TEAM_VERMIN,
	LF_MOBILE_TEAM_SPRIGGANS,
	LF_MOBILE_TEAM_BEARS,
	LF_MOBILE_TEAM_TIGERS,
	LF_MOBILE_TEAM_SPIDERS,
	LF_MOBILE_TEAM_ORCS,
	LF_MOBILE_TEAM_CENTAURS,
	LF_MOBILE_TEAM_WERECREATURES,
	LF_MOBILE_TEAM_NYMPHS,
	LF_MOBILE_TEAM_AQUATIC,
	LF_MOBILE_TEAM_HARPIES,
	LF_MOBILE_TEAM_UNDEAD,
	LF_MOBILE_TEAM_GIANTS,
	LF_MOBILE_TEAM_SCORPIONS,
	LF_MOBILE_TEAM_MAGIC,
	LF_MOBILE_TEAM_DAEDRA,
	LF_MOBILE_TEAM_DRAGONLINGS,
	LF_MOBILE_TEAM_KNIGHTS_AND_MAGES,
	LF_MOBILE_TEAM_CRIMINALS,
	LF_MOBILE_TEAM_CITY_WATCH
} LfMobileTeam;

GType lf_mobile_team_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOBILE_TEAM (lf_mobile_team_get_type())

/**
 * LfMobileBehaviour:
 * @LF_MOBILE_BEHAVIOUR_GENERAL: walks on the ground
 * @LF_MOBILE_BEHAVIOUR_FLYING: flies
 * @LF_MOBILE_BEHAVIOUR_AQUATIC: swims, water only
 * @LF_MOBILE_BEHAVIOUR_SPECTRAL: flies, translucent
 * @LF_MOBILE_BEHAVIOUR_GUARD: the city watch
 *
 * Movement class of an enemy (Daggerfall Unity's `MobileBehaviour`).
 */
typedef enum {
	LF_MOBILE_BEHAVIOUR_GENERAL,
	LF_MOBILE_BEHAVIOUR_FLYING,
	LF_MOBILE_BEHAVIOUR_AQUATIC,
	LF_MOBILE_BEHAVIOUR_SPECTRAL,
	LF_MOBILE_BEHAVIOUR_GUARD
} LfMobileBehaviour;

GType lf_mobile_behaviour_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOBILE_BEHAVIOUR (lf_mobile_behaviour_get_type())

/**
 * LfMobileAffinity:
 * @LF_MOBILE_AFFINITY_NONE: no affinity
 * @LF_MOBILE_AFFINITY_DAYLIGHT: daylight creatures
 * @LF_MOBILE_AFFINITY_DARKNESS: darkness creatures
 * @LF_MOBILE_AFFINITY_UNDEAD: undead
 * @LF_MOBILE_AFFINITY_ANIMAL: animals
 * @LF_MOBILE_AFFINITY_DAEDRA: daedra
 * @LF_MOBILE_AFFINITY_GOLEM: golems
 * @LF_MOBILE_AFFINITY_WATER: water creatures
 * @LF_MOBILE_AFFINITY_HUMAN: humans
 *
 * Enemy grouping for resistances and attack modifiers (Daggerfall
 * Unity's `MobileAffinity`).
 */
typedef enum {
	LF_MOBILE_AFFINITY_NONE,
	LF_MOBILE_AFFINITY_DAYLIGHT,
	LF_MOBILE_AFFINITY_DARKNESS,
	LF_MOBILE_AFFINITY_UNDEAD,
	LF_MOBILE_AFFINITY_ANIMAL,
	LF_MOBILE_AFFINITY_DAEDRA,
	LF_MOBILE_AFFINITY_GOLEM,
	LF_MOBILE_AFFINITY_WATER,
	LF_MOBILE_AFFINITY_HUMAN
} LfMobileAffinity;

GType lf_mobile_affinity_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOBILE_AFFINITY (lf_mobile_affinity_get_type())

/**
 * LfMobileGender:
 * @LF_MOBILE_GENDER_UNSPECIFIED: monsters, or pick at random
 * @LF_MOBILE_GENDER_FEMALE: female
 * @LF_MOBILE_GENDER_MALE: male
 *
 * Gender of a mobile (Daggerfall Unity's `MobileGender`); humanoid
 * enemies pick male or female textures.
 */
typedef enum {
	LF_MOBILE_GENDER_UNSPECIFIED,
	LF_MOBILE_GENDER_FEMALE,
	LF_MOBILE_GENDER_MALE
} LfMobileGender;

GType lf_mobile_gender_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOBILE_GENDER (lf_mobile_gender_get_type())

/**
 * LfMobileState:
 * @LF_MOBILE_STATE_MOVE: walking or flying (records 0-4)
 * @LF_MOBILE_STATE_PRIMARY_ATTACK: melee attack (records 5-9)
 * @LF_MOBILE_STATE_HURT: struck (records 10-14)
 * @LF_MOBILE_STATE_IDLE: standing (records 15-19)
 * @LF_MOBILE_STATE_RANGED_ATTACK1: bow attack (records 20-24)
 * @LF_MOBILE_STATE_SPELL: casting (ranged or primary attack frames)
 * @LF_MOBILE_STATE_RANGED_ATTACK2: second bow attack (records 25-29)
 * @LF_MOBILE_STATE_SEDUCER_TRANSFORM1: Daedra Seducer crouch (record 23)
 * @LF_MOBILE_STATE_SEDUCER_TRANSFORM2: Daedra Seducer wings (record 22)
 *
 * Animation of a directional enemy billboard (Daggerfall Unity's
 * `MobileStates`); see #LfMobileBillboard.
 */
typedef enum {
	LF_MOBILE_STATE_MOVE,
	LF_MOBILE_STATE_PRIMARY_ATTACK,
	LF_MOBILE_STATE_HURT,
	LF_MOBILE_STATE_IDLE,
	LF_MOBILE_STATE_RANGED_ATTACK1,
	LF_MOBILE_STATE_SPELL,
	LF_MOBILE_STATE_RANGED_ATTACK2,
	LF_MOBILE_STATE_SEDUCER_TRANSFORM1,
	LF_MOBILE_STATE_SEDUCER_TRANSFORM2
} LfMobileState;

GType lf_mobile_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOBILE_STATE (lf_mobile_state_get_type())

/**
 * LfEnemyAiState:
 * @LF_ENEMY_AI_STATE_IDLE: no target; standing or wandering
 * @LF_ENEMY_AI_STATE_PURSUING: moving towards a sensed target
 * @LF_ENEMY_AI_STATE_ATTACKING: in an attack animation
 * @LF_ENEMY_AI_STATE_SEARCHING: target lost; going to its last known position
 * @LF_ENEMY_AI_STATE_FLEEING: running away (low health with enhanced combat AI)
 * @LF_ENEMY_AI_STATE_DEAD: dead; no more thinking
 *
 * What an #LfEnemyAi is doing.
 */
typedef enum {
	LF_ENEMY_AI_STATE_IDLE,
	LF_ENEMY_AI_STATE_PURSUING,
	LF_ENEMY_AI_STATE_ATTACKING,
	LF_ENEMY_AI_STATE_SEARCHING,
	LF_ENEMY_AI_STATE_FLEEING,
	LF_ENEMY_AI_STATE_DEAD
} LfEnemyAiState;

GType lf_enemy_ai_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ENEMY_AI_STATE (lf_enemy_ai_state_get_type())

/**
 * LfSpawnKind:
 * @LF_SPAWN_KIND_FIXED_ENEMY: a fixed enemy (editor flat 199.16; the mobile id is in faction_or_mobile_id)
 * @LF_SPAWN_KIND_RANDOM_ENEMY: a random enemy for the dungeon type (editor flat 199.15)
 * @LF_SPAWN_KIND_RANDOM_TREASURE: a random treasure pile (editor flat 199.19)
 * @LF_SPAWN_KIND_FIXED_TREASURE: a placed treasure flat (TEXTURE.216)
 *
 * What an #LfSceneSpawn places when a space is entered (RDB editor
 * flats, Daggerfall Unity's `RDBLayout`).
 */
typedef enum {
	LF_SPAWN_KIND_FIXED_ENEMY,
	LF_SPAWN_KIND_RANDOM_ENEMY,
	LF_SPAWN_KIND_RANDOM_TREASURE,
	LF_SPAWN_KIND_FIXED_TREASURE
} LfSpawnKind;

GType lf_spawn_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPAWN_KIND (lf_spawn_kind_get_type())

/**
 * LfItemGroup:
 * @LF_ITEM_GROUP_NONE: no group
 * @LF_ITEM_GROUP_DRUGS: drugs
 * @LF_ITEM_GROUP_USELESS_ITEMS1: useless items
 * @LF_ITEM_GROUP_ARMOR: armor
 * @LF_ITEM_GROUP_WEAPONS: weapons
 * @LF_ITEM_GROUP_MAGIC_ITEMS: magic items
 * @LF_ITEM_GROUP_ARTIFACTS: artifacts
 * @LF_ITEM_GROUP_MENS_CLOTHING: men's clothing
 * @LF_ITEM_GROUP_BOOKS: books
 * @LF_ITEM_GROUP_FURNITURE: furniture
 * @LF_ITEM_GROUP_USELESS_ITEMS2: useless items
 * @LF_ITEM_GROUP_RELIGIOUS_ITEMS: religious items
 * @LF_ITEM_GROUP_MAPS: maps
 * @LF_ITEM_GROUP_WOMENS_CLOTHING: women's clothing
 * @LF_ITEM_GROUP_PAINTINGS: paintings
 * @LF_ITEM_GROUP_GEMS: gems
 * @LF_ITEM_GROUP_PLANT_INGREDIENTS1: plant ingredients
 * @LF_ITEM_GROUP_PLANT_INGREDIENTS2: plant ingredients
 * @LF_ITEM_GROUP_CREATURE_INGREDIENTS1: creature ingredients
 * @LF_ITEM_GROUP_CREATURE_INGREDIENTS2: creature ingredients
 * @LF_ITEM_GROUP_CREATURE_INGREDIENTS3: creature ingredients
 * @LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS1: miscellaneous ingredients
 * @LF_ITEM_GROUP_METAL_INGREDIENTS: metal ingredients
 * @LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS2: miscellaneous ingredients
 * @LF_ITEM_GROUP_TRANSPORTATION: horse, cart, ship
 * @LF_ITEM_GROUP_DEEDS: house deeds
 * @LF_ITEM_GROUP_JEWELLERY: jewellery
 * @LF_ITEM_GROUP_QUEST_ITEMS: quest items
 * @LF_ITEM_GROUP_MISC_ITEMS: miscellaneous items
 * @LF_ITEM_GROUP_CURRENCY: gold, letters of credit
 *
 * Item template groups (Daggerfall Unity's `ItemGroups`); an item is
 * identified by its group and its index inside the group.
 */
typedef enum {
	LF_ITEM_GROUP_NONE = -1,
	LF_ITEM_GROUP_DRUGS = 0,
	LF_ITEM_GROUP_USELESS_ITEMS1 = 1,
	LF_ITEM_GROUP_ARMOR = 2,
	LF_ITEM_GROUP_WEAPONS = 3,
	LF_ITEM_GROUP_MAGIC_ITEMS = 4,
	LF_ITEM_GROUP_ARTIFACTS = 5,
	LF_ITEM_GROUP_MENS_CLOTHING = 6,
	LF_ITEM_GROUP_BOOKS = 7,
	LF_ITEM_GROUP_FURNITURE = 8,
	LF_ITEM_GROUP_USELESS_ITEMS2 = 9,
	LF_ITEM_GROUP_RELIGIOUS_ITEMS = 10,
	LF_ITEM_GROUP_MAPS = 11,
	LF_ITEM_GROUP_WOMENS_CLOTHING = 12,
	LF_ITEM_GROUP_PAINTINGS = 13,
	LF_ITEM_GROUP_GEMS = 14,
	LF_ITEM_GROUP_PLANT_INGREDIENTS1 = 15,
	LF_ITEM_GROUP_PLANT_INGREDIENTS2 = 16,
	LF_ITEM_GROUP_CREATURE_INGREDIENTS1 = 17,
	LF_ITEM_GROUP_CREATURE_INGREDIENTS2 = 18,
	LF_ITEM_GROUP_CREATURE_INGREDIENTS3 = 19,
	LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS1 = 20,
	LF_ITEM_GROUP_METAL_INGREDIENTS = 21,
	LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS2 = 22,
	LF_ITEM_GROUP_TRANSPORTATION = 23,
	LF_ITEM_GROUP_DEEDS = 24,
	LF_ITEM_GROUP_JEWELLERY = 25,
	LF_ITEM_GROUP_QUEST_ITEMS = 26,
	LF_ITEM_GROUP_MISC_ITEMS = 27,
	LF_ITEM_GROUP_CURRENCY = 28
} LfItemGroup;

GType lf_item_group_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ITEM_GROUP (lf_item_group_get_type())

/**
 * LfEquipSlot:
 * @LF_EQUIP_SLOT_NONE: not equipped
 * @LF_EQUIP_SLOT_AMULET0: amulet or torc
 * @LF_EQUIP_SLOT_AMULET1: second amulet
 * @LF_EQUIP_SLOT_BRACELET0: bracelet
 * @LF_EQUIP_SLOT_BRACELET1: second bracelet
 * @LF_EQUIP_SLOT_RING0: ring
 * @LF_EQUIP_SLOT_RING1: second ring
 * @LF_EQUIP_SLOT_BRACER0: bracer
 * @LF_EQUIP_SLOT_BRACER1: second bracer
 * @LF_EQUIP_SLOT_MARK0: mark
 * @LF_EQUIP_SLOT_MARK1: second mark
 * @LF_EQUIP_SLOT_CRYSTAL0: crystal
 * @LF_EQUIP_SLOT_CRYSTAL1: second crystal
 * @LF_EQUIP_SLOT_HEAD: helm
 * @LF_EQUIP_SLOT_RIGHT_ARM: right pauldron
 * @LF_EQUIP_SLOT_CLOAK1: cloak
 * @LF_EQUIP_SLOT_LEFT_ARM: left pauldron
 * @LF_EQUIP_SLOT_CLOAK2: second cloak
 * @LF_EQUIP_SLOT_CHEST_CLOTHES: shirt, robe
 * @LF_EQUIP_SLOT_CHEST_ARMOR: cuirass
 * @LF_EQUIP_SLOT_RIGHT_HAND: right weapon or two-handed weapon
 * @LF_EQUIP_SLOT_GLOVES: gauntlets
 * @LF_EQUIP_SLOT_LEFT_HAND: left weapon or shield
 * @LF_EQUIP_SLOT_UNKNOWN1: unused
 * @LF_EQUIP_SLOT_LEGS_ARMOR: greaves
 * @LF_EQUIP_SLOT_LEGS_CLOTHES: trousers, skirt
 * @LF_EQUIP_SLOT_UNKNOWN2: unused
 * @LF_EQUIP_SLOT_FEET: boots, shoes
 *
 * Equipment slots (Daggerfall Unity's `EquipSlots`).
 */
typedef enum {
	LF_EQUIP_SLOT_NONE = -1,
	LF_EQUIP_SLOT_AMULET0 = 0,
	LF_EQUIP_SLOT_AMULET1 = 1,
	LF_EQUIP_SLOT_BRACELET0 = 2,
	LF_EQUIP_SLOT_BRACELET1 = 3,
	LF_EQUIP_SLOT_RING0 = 4,
	LF_EQUIP_SLOT_RING1 = 5,
	LF_EQUIP_SLOT_BRACER0 = 6,
	LF_EQUIP_SLOT_BRACER1 = 7,
	LF_EQUIP_SLOT_MARK0 = 8,
	LF_EQUIP_SLOT_MARK1 = 9,
	LF_EQUIP_SLOT_CRYSTAL0 = 10,
	LF_EQUIP_SLOT_CRYSTAL1 = 11,
	LF_EQUIP_SLOT_HEAD = 12,
	LF_EQUIP_SLOT_RIGHT_ARM = 13,
	LF_EQUIP_SLOT_CLOAK1 = 14,
	LF_EQUIP_SLOT_LEFT_ARM = 15,
	LF_EQUIP_SLOT_CLOAK2 = 16,
	LF_EQUIP_SLOT_CHEST_CLOTHES = 17,
	LF_EQUIP_SLOT_CHEST_ARMOR = 18,
	LF_EQUIP_SLOT_RIGHT_HAND = 19,
	LF_EQUIP_SLOT_GLOVES = 20,
	LF_EQUIP_SLOT_LEFT_HAND = 21,
	LF_EQUIP_SLOT_UNKNOWN1 = 22,
	LF_EQUIP_SLOT_LEGS_ARMOR = 23,
	LF_EQUIP_SLOT_LEGS_CLOTHES = 24,
	LF_EQUIP_SLOT_UNKNOWN2 = 25,
	LF_EQUIP_SLOT_FEET = 26
} LfEquipSlot;

GType lf_equip_slot_get_type(void) G_GNUC_CONST;
#define LF_TYPE_EQUIP_SLOT (lf_equip_slot_get_type())

/**
 * LfWeaponType:
 * @LF_WEAPON_TYPE_NONE: no weapon shown
 * @LF_WEAPON_TYPE_LONG_BLADE: long blade
 * @LF_WEAPON_TYPE_LONG_BLADE_MAGIC: magic long blade
 * @LF_WEAPON_TYPE_STAFF: staff
 * @LF_WEAPON_TYPE_STAFF_MAGIC: magic staff
 * @LF_WEAPON_TYPE_DAGGER: dagger
 * @LF_WEAPON_TYPE_DAGGER_MAGIC: magic dagger
 * @LF_WEAPON_TYPE_MACE: mace
 * @LF_WEAPON_TYPE_MACE_MAGIC: magic mace
 * @LF_WEAPON_TYPE_FLAIL: flail
 * @LF_WEAPON_TYPE_FLAIL_MAGIC: magic flail
 * @LF_WEAPON_TYPE_WARHAMMER: warhammer
 * @LF_WEAPON_TYPE_WARHAMMER_MAGIC: magic warhammer
 * @LF_WEAPON_TYPE_BATTLEAXE: battle axe
 * @LF_WEAPON_TYPE_BATTLEAXE_MAGIC: magic battle axe
 * @LF_WEAPON_TYPE_BOW: bow
 * @LF_WEAPON_TYPE_MELEE: hand-to-hand
 * @LF_WEAPON_TYPE_WERECREATURE: werecreature claws
 *
 * First-person weapon animation sets (Daggerfall Unity's
 * `WeaponTypes`); each maps to a WEAPONxx.CIF (see
 * lf_weapon_view_get_cif_name()).
 */
typedef enum {
	LF_WEAPON_TYPE_NONE = -1,
	LF_WEAPON_TYPE_LONG_BLADE = 0,
	LF_WEAPON_TYPE_LONG_BLADE_MAGIC = 1,
	LF_WEAPON_TYPE_STAFF = 2,
	LF_WEAPON_TYPE_STAFF_MAGIC = 3,
	LF_WEAPON_TYPE_DAGGER = 4,
	LF_WEAPON_TYPE_DAGGER_MAGIC = 5,
	LF_WEAPON_TYPE_MACE = 6,
	LF_WEAPON_TYPE_MACE_MAGIC = 7,
	LF_WEAPON_TYPE_FLAIL = 8,
	LF_WEAPON_TYPE_FLAIL_MAGIC = 9,
	LF_WEAPON_TYPE_WARHAMMER = 10,
	LF_WEAPON_TYPE_WARHAMMER_MAGIC = 11,
	LF_WEAPON_TYPE_BATTLEAXE = 12,
	LF_WEAPON_TYPE_BATTLEAXE_MAGIC = 13,
	LF_WEAPON_TYPE_BOW = 14,
	LF_WEAPON_TYPE_MELEE = 15,
	LF_WEAPON_TYPE_WERECREATURE = 16
} LfWeaponType;

GType lf_weapon_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WEAPON_TYPE (lf_weapon_type_get_type())

/**
 * LfWeaponState:
 * @LF_WEAPON_STATE_IDLE: held still (record 0)
 * @LF_WEAPON_STATE_STRIKE_DOWN: chop (record 1)
 * @LF_WEAPON_STATE_STRIKE_DOWN_LEFT: diagonal (record 2)
 * @LF_WEAPON_STATE_STRIKE_LEFT: swing left (record 3)
 * @LF_WEAPON_STATE_STRIKE_RIGHT: swing right (record 4)
 * @LF_WEAPON_STATE_STRIKE_DOWN_RIGHT: diagonal (record 5)
 * @LF_WEAPON_STATE_STRIKE_UP: thrust (record 6)
 *
 * First-person weapon animations (Daggerfall Unity's `WeaponStates`);
 * the value is the WEAPONxx.CIF record.
 */
typedef enum {
	LF_WEAPON_STATE_IDLE,
	LF_WEAPON_STATE_STRIKE_DOWN,
	LF_WEAPON_STATE_STRIKE_DOWN_LEFT,
	LF_WEAPON_STATE_STRIKE_LEFT,
	LF_WEAPON_STATE_STRIKE_RIGHT,
	LF_WEAPON_STATE_STRIKE_DOWN_RIGHT,
	LF_WEAPON_STATE_STRIKE_UP
} LfWeaponState;

GType lf_weapon_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WEAPON_STATE (lf_weapon_state_get_type())

/**
 * LfSwingDirection:
 * @LF_SWING_DIRECTION_NONE: no gesture
 * @LF_SWING_DIRECTION_UP_LEFT: up and left
 * @LF_SWING_DIRECTION_UP: up
 * @LF_SWING_DIRECTION_UP_RIGHT: up and right
 * @LF_SWING_DIRECTION_LEFT: left
 * @LF_SWING_DIRECTION_RIGHT: right
 * @LF_SWING_DIRECTION_DOWN_LEFT: down and left
 * @LF_SWING_DIRECTION_DOWN: down
 * @LF_SWING_DIRECTION_DOWN_RIGHT: down and right
 *
 * Mouse gesture of an attack (Daggerfall Unity's
 * `WeaponManager.MouseDirections`).
 */
typedef enum {
	LF_SWING_DIRECTION_NONE,
	LF_SWING_DIRECTION_UP_LEFT,
	LF_SWING_DIRECTION_UP,
	LF_SWING_DIRECTION_UP_RIGHT,
	LF_SWING_DIRECTION_LEFT,
	LF_SWING_DIRECTION_RIGHT,
	LF_SWING_DIRECTION_DOWN_LEFT,
	LF_SWING_DIRECTION_DOWN,
	LF_SWING_DIRECTION_DOWN_RIGHT
} LfSwingDirection;

GType lf_swing_direction_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SWING_DIRECTION (lf_swing_direction_get_type())

/**
 * LfWeaponSwingMode:
 * @LF_WEAPON_SWING_MODE_VANILLA: hold attack and drag the mouse (classic)
 * @LF_WEAPON_SWING_MODE_CLICK: each click swings in a random direction
 * @LF_WEAPON_SWING_MODE_HOLD: holding attack keeps swinging
 *
 * How the attack input swings the weapon (`controls.weapon-swing-mode`,
 * Daggerfall Unity's `WeaponSwingMode`).
 */
typedef enum {
	LF_WEAPON_SWING_MODE_VANILLA,
	LF_WEAPON_SWING_MODE_CLICK,
	LF_WEAPON_SWING_MODE_HOLD
} LfWeaponSwingMode;

GType lf_weapon_swing_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WEAPON_SWING_MODE (lf_weapon_swing_mode_get_type())

/**
 * LfRetroMode:
 * @LF_RETRO_MODE_OFF: the 3D view at the window's resolution
 * @LF_RETRO_MODE_320X200: the 3D view drawn 200 pixels high (classic
 *   Daggerfall's 320 x 200 at 16:10) and scaled up with point sampling
 * @LF_RETRO_MODE_640X400: the 3D view drawn 400 pixels high and scaled up
 *
 * Retro rendering of the 3D view (`video.retro-mode`, Daggerfall
 * Unity's `RetroRenderingMode`, M7 acceptance); the HUD and windows stay
 * at the window's resolution.  Nicks: "off", "320x200", "640x400".
 */
typedef enum {
	LF_RETRO_MODE_OFF,
	LF_RETRO_MODE_320X200,
	LF_RETRO_MODE_640X400
} LfRetroMode;

GType lf_retro_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RETRO_MODE (lf_retro_mode_get_type())

/**
 * LfDungeonTextureMode:
 * @LF_DUNGEON_TEXTURE_MODE_CLASSIC: classic Daggerfall's per-dungeon
 *   texture table (seeded by the dungeon's location id, chosen by the
 *   climate as classic does; its swamp and woodland sets unused)
 * @LF_DUNGEON_TEXTURE_MODE_CLIMATE: textures by climate, the main story
 *   dungeons classic
 * @LF_DUNGEON_TEXTURE_MODE_CLIMATE_ALL: textures by climate for every
 *   dungeon
 * @LF_DUNGEON_TEXTURE_MODE_RANDOM: randomized among every dungeon set,
 *   the main story dungeons classic
 * @LF_DUNGEON_TEXTURE_MODE_RANDOM_ALL: randomized for every dungeon
 *
 * How a dungeon's texture table is chosen (`video.dungeon-textures`,
 * Daggerfall Unity's `RandomDungeonTextures` 0 .. 4; post-M7).  Nicks:
 * "classic", "climate", "climate-all", "random", "random-all".
 */
typedef enum {
	LF_DUNGEON_TEXTURE_MODE_CLASSIC,
	LF_DUNGEON_TEXTURE_MODE_CLIMATE,
	LF_DUNGEON_TEXTURE_MODE_CLIMATE_ALL,
	LF_DUNGEON_TEXTURE_MODE_RANDOM,
	LF_DUNGEON_TEXTURE_MODE_RANDOM_ALL
} LfDungeonTextureMode;

GType lf_dungeon_texture_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DUNGEON_TEXTURE_MODE (lf_dungeon_texture_mode_get_type())

/**
 * LfDungeonExteriorMode:
 * @LF_DUNGEON_EXTERIOR_MODE_CLASSIC: the exterior block the map stored
 * @LF_DUNGEON_EXTERIOR_MODE_MATCHED: an exterior block of the game's own
 *   set that agrees with the dungeon's type and name
 *
 * How a dungeon's exterior block is chosen (`world.dungeon-exteriors`,
 * M23).  Nicks: "classic", "matched".  =matched= is applied as the
 * location is built; it is not saved.
 */
typedef enum {
	LF_DUNGEON_EXTERIOR_MODE_CLASSIC,
	LF_DUNGEON_EXTERIOR_MODE_MATCHED
} LfDungeonExteriorMode;

GType lf_dungeon_exterior_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DUNGEON_EXTERIOR_MODE (lf_dungeon_exterior_mode_get_type())

/**
 * LfHudAlignment:
 * @LF_HUD_ALIGNMENT_CENTER: centred
 * @LF_HUD_ALIGNMENT_LEFT: at the left edge
 * @LF_HUD_ALIGNMENT_RIGHT: at the right edge
 *
 * Where an undocked large HUD sits along the bottom of the screen
 * (`ui.large-hud-undocked-alignment`, Daggerfall Unity's
 * `LargeHUDUndockedAlignment`, whose "none" is centred; post-M7).
 * Nicks: "center", "left", "right".
 */
typedef enum {
	LF_HUD_ALIGNMENT_CENTER,
	LF_HUD_ALIGNMENT_LEFT,
	LF_HUD_ALIGNMENT_RIGHT
} LfHudAlignment;

GType lf_hud_alignment_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HUD_ALIGNMENT (lf_hud_alignment_get_type())

/**
 * LfHandedness:
 * @LF_HANDEDNESS_RIGHT: right hand (classic)
 * @LF_HANDEDNESS_LEFT: left hand, mirrored
 * @LF_HANDEDNESS_BY_HAND: the hand the weapon is equipped in
 * @LF_HANDEDNESS_DUAL_WIELD: by hand, alternating two weapons
 *
 * How the first-person weapon is drawn (`controls.handedness`,
 * Daggerfall Unity's `Handedness`).
 */
typedef enum {
	LF_HANDEDNESS_RIGHT,
	LF_HANDEDNESS_LEFT,
	LF_HANDEDNESS_BY_HAND,
	LF_HANDEDNESS_DUAL_WIELD
} LfHandedness;

GType lf_handedness_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HANDEDNESS (lf_handedness_get_type())

/**
 * LfCameraRecoil:
 * @LF_CAMERA_RECOIL_OFF: no recoil
 * @LF_CAMERA_RECOIL_LOW: low
 * @LF_CAMERA_RECOIL_MEDIUM: medium
 * @LF_CAMERA_RECOIL_HIGH: high
 * @LF_CAMERA_RECOIL_VERY_HIGH: very high
 *
 * Strength of the camera shake when the player is hit
 * (`controls.camera-recoil`, Daggerfall Unity's `CameraRecoilSetting`).
 */
typedef enum {
	LF_CAMERA_RECOIL_OFF,
	LF_CAMERA_RECOIL_LOW,
	LF_CAMERA_RECOIL_MEDIUM,
	LF_CAMERA_RECOIL_HIGH,
	LF_CAMERA_RECOIL_VERY_HIGH
} LfCameraRecoil;

GType lf_camera_recoil_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CAMERA_RECOIL (lf_camera_recoil_get_type())

/**
 * LfDamageSource:
 * @LF_DAMAGE_SOURCE_MELEE: a weapon hit
 * @LF_DAMAGE_SOURCE_HAND_TO_HAND: an unarmed or monster natural attack
 * @LF_DAMAGE_SOURCE_RANGED: an arrow or thrown missile
 * @LF_DAMAGE_SOURCE_FALL: falling
 * @LF_DAMAGE_SOURCE_ACTION: an RDB trap action (hurt21..25)
 * @LF_DAMAGE_SOURCE_SPELL: a spell effect (M5)
 * @LF_DAMAGE_SOURCE_POISON: poison or disease
 * @LF_DAMAGE_SOURCE_SCRIPT: a script or console command
 * @LF_DAMAGE_SOURCE_EXPOSURE: hunger, thirst, cold or heat (survival;
 *   M13 U13.7)
 *
 * Where damage comes from (field "source" of %LF_HOOK_DAMAGE).
 */
typedef enum {
	LF_DAMAGE_SOURCE_MELEE,
	LF_DAMAGE_SOURCE_HAND_TO_HAND,
	LF_DAMAGE_SOURCE_RANGED,
	LF_DAMAGE_SOURCE_FALL,
	LF_DAMAGE_SOURCE_ACTION,
	LF_DAMAGE_SOURCE_SPELL,
	LF_DAMAGE_SOURCE_POISON,
	LF_DAMAGE_SOURCE_SCRIPT,
	LF_DAMAGE_SOURCE_EXPOSURE
} LfDamageSource;

GType lf_damage_source_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DAMAGE_SOURCE (lf_damage_source_get_type())

/**
 * LfContainerKind:
 * @LF_CONTAINER_KIND_RANDOM_TREASURE: a dungeon treasure pile
 * @LF_CONTAINER_KIND_CORPSE: a dead enemy's body
 * @LF_CONTAINER_KIND_DROPPED_LOOT: items the player dropped
 * @LF_CONTAINER_KIND_SHOP_SHELVES: shop shelves (M6)
 * @LF_CONTAINER_KIND_HOUSE_CONTAINER: furniture in a house (M6)
 *
 * What an #LfContainer is (Daggerfall Unity's `LootContainerTypes`).
 */
typedef enum {
	LF_CONTAINER_KIND_RANDOM_TREASURE,
	LF_CONTAINER_KIND_CORPSE,
	LF_CONTAINER_KIND_DROPPED_LOOT,
	LF_CONTAINER_KIND_SHOP_SHELVES,
	LF_CONTAINER_KIND_HOUSE_CONTAINER
} LfContainerKind;

GType lf_container_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CONTAINER_KIND (lf_container_kind_get_type())

/**
 * LfSaveKind:
 * @LF_SAVE_KIND_MANUAL: named save from the save window or a script
 * @LF_SAVE_KIND_QUICK: quicksave (F9)
 * @LF_SAVE_KIND_AUTO: autosave (`saves.autosave`, on transitions with `saves.autosave-on-transition`)
 *
 * Why a save slot was written.
 */
typedef enum {
	LF_SAVE_KIND_MANUAL,
	LF_SAVE_KIND_QUICK,
	LF_SAVE_KIND_AUTO
} LfSaveKind;

GType lf_save_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SAVE_KIND (lf_save_kind_get_type())

/**
 * LfSaveUpgradeStatus:
 * @LF_SAVE_UPGRADE_CURRENT: the slot was already in the current format;
 *   nothing was written
 * @LF_SAVE_UPGRADE_CONVERTED: the slot was converted and written back,
 *   the original kept as `<slot>.v<N>.yaml`
 * @LF_SAVE_UPGRADE_FAILED: the slot cannot be converted; it is untouched
 *
 * What lf_save_upgrade_directory() did with one slot (U8.1).
 */
typedef enum {
	LF_SAVE_UPGRADE_CURRENT,
	LF_SAVE_UPGRADE_CONVERTED,
	LF_SAVE_UPGRADE_FAILED
} LfSaveUpgradeStatus;

GType lf_save_upgrade_status_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SAVE_UPGRADE_STATUS (lf_save_upgrade_status_get_type())

/**
 * LfUiWindowKind:
 * @LF_UI_WINDOW_KIND_INVENTORY: the classic inventory and paper doll
 * @LF_UI_WINDOW_KIND_LOOT: inventory beside a container
 * @LF_UI_WINDOW_KIND_PAUSE: the pause menu (Escape with a free pointer)
 * @LF_UI_WINDOW_KIND_SAVE: the save window
 * @LF_UI_WINDOW_KIND_LOAD: the load window
 * @LF_UI_WINDOW_KIND_DEATH: the death screen
 * @LF_UI_WINDOW_KIND_CHARACTER_SHEET: the classic character sheet (M4)
 * @LF_UI_WINDOW_KIND_REST: the rest / loiter window (M4)
 * @LF_UI_WINDOW_KIND_OPTIONS: the options window (M4; also opened
 *   from the title menu)
 * @LF_UI_WINDOW_KIND_SPELLBOOK: the spellbook: pick a spell to cast,
 *   delete spells (M5)
 * @LF_UI_WINDOW_KIND_SPELLMAKER: the mages guild spellmaker (M5)
 * @LF_UI_WINDOW_KIND_POTION_MAKER: the potion maker (M5)
 * @LF_UI_WINDOW_KIND_ITEM_MAKER: the item maker, enchanting items (M5)
 * @LF_UI_WINDOW_KIND_USE_MAGIC_ITEM: the list of usable magic items (M5)
 * @LF_UI_WINDOW_KIND_EFFECT_CHOICE: the choice an effect waits for
 *   (Create Item, Dispel Magic, Teleport, Identify; M5)
 * @LF_UI_WINDOW_KIND_TRAVEL_MAP: the travel map and its travel popup
 *   (M8 travel lane; V)
 * @LF_UI_WINDOW_KIND_AUTOMAP: the dungeon and interior automap (M8
 *   automap lane; M inside)
 * @LF_UI_WINDOW_KIND_EXTERIOR_AUTOMAP: the town map (M8 automap lane;
 *   M outside)
 * @LF_UI_WINDOW_KIND_TALK: the talk window (M6, U6.4)
 * @LF_UI_WINDOW_KIND_MERCHANT_SERVICES: the shopkeeper's service popup
 *   (talk, sell, buy, repair, identify; M6, U6.5)
 * @LF_UI_WINDOW_KIND_TRADE: the trade window (buy, sell, repair,
 *   identify; M6, U6.5)
 * @LF_UI_WINDOW_KIND_GUILD_SERVICES: a guild's, temple's or order's
 *   service popup (join, training, quests, spells, ...; M6, U6.2)
 * @LF_UI_WINDOW_KIND_BANK: the banking window (M6, U6.5)
 * @LF_UI_WINDOW_KIND_TAVERN: the tavern popup (rooms, drinks; M6, U6.5)
 * @LF_UI_WINDOW_KIND_COURT: the court window (sentencing; M6, U6.6)
 * @LF_UI_WINDOW_KIND_QUEST_JOURNAL: the quest journal and notes (M6,
 *   U6.7)
 * @LF_UI_WINDOW_KIND_QUEST_OFFER: a questor's or guild's quest offer,
 *   or the guild quest list (M6, U6.7)
 * @LF_UI_WINDOW_KIND_MESSAGE_BOX: the classic message box: quest
 *   popups and letters, prompts, shop quality, notices (M6, U6.7)
 * @LF_UI_WINDOW_KIND_DAEDRA_SUMMONED: a summoned Daedra speaks over its
 *   FLC animation (M7 contract, special lane)
 * @LF_UI_WINDOW_KIND_CREDITS: the end of the game after an ending
 *   cinematic (`quests.after-ending` "credits"; M7, U7.1)
 * @LF_UI_WINDOW_KIND_BOOK_READER: a book from ARENA2/BOOKS over
 *   BOOK00I0.IMG (M7, U7.3)
 * @LF_UI_WINDOW_KIND_TRANSPORT: foot, horse, cart or ship (M7, U7.3)
 * @LF_UI_WINDOW_KIND_PLAYER_HISTORY: the character's backstory over
 *   LGBK00I0.IMG (M7, U7.3)
 * @LF_UI_WINDOW_KIND_INPUT_BOX: the stand-alone text input box
 *   (DaggerfallInputMessageBox; M7, U7.3)
 * @LF_UI_WINDOW_KIND_TELEPORT: the Mages Guild's teleport question over
 *   the travel map (M7, U7.3)
 * @LF_UI_WINDOW_KIND_MACROS: the macro window: the character's and the
 *   account's macros, name, icon, body and runtime (M8, U8.3)
 * @LF_UI_WINDOW_KIND_KEYBINDINGS: the key binding catalogue: grouped
 *   actions, mod actions, quick-keybind mode, conflicts (M8, U8.3)
 * @LF_UI_WINDOW_KIND_QUEST_LOG: the quest log: tracked quests, objectives,
 *   abandon and reclaim, filter, sort and search (M8, U8.2)
 * @LF_UI_WINDOW_KIND_HUD_LAYOUT: the HUD layout editor: move, lock and
 *   reset the HUD's pieces, the HUD text size (M8, U8.4)
 * @LF_UI_WINDOW_KIND_SKILLS: the skills tracker: every skill's progress to
 *   its next point, recent gains, what levels the character (M8, U8.5)
 * @LF_UI_WINDOW_KIND_REPUTATION: the reputation window: factions and
 *   guilds with standing, rank and the next rank (M8, U8.5)
 * @LF_UI_WINDOW_KIND_ACHIEVEMENTS: the achievements window: categories,
 *   progress bars, points and dates (M8, U8.5)
 * @LF_UI_WINDOW_KIND_MOD_SETTINGS: one mod's settings, opened by the Mods
 *   page (lf_ui_mod_settings_window_open(); M8, U8.7)
 * @LF_UI_WINDOW_KIND_PROFILES: the profiles page: select, create, delete
 *   (M8, U8.6)
 * @LF_UI_WINDOW_KIND_MODS: the mods page: the installed mods, enable and
 *   disable, their settings (M8, U8.6)
 * @LF_UI_WINDOW_KIND_TUTORIALS: the tutorials list to revisit them (M8, U8.6)
 * @LF_UI_WINDOW_KIND_GALLERY: the screenshot gallery (M8, U8.6)
 * @LF_UI_WINDOW_KIND_FEATURES: the features pane: every enhancement on or
 *   off (M8, U8.6)
 * @LF_UI_WINDOW_KIND_TUTORIAL: one tutorial's popup (M8, U8.6)
 * @LF_UI_WINDOW_KIND_OVERHAULS: the Overhauls picker: the replacement
 *   packs found, their order and on/off state (M9, U9.1)
 * @LF_UI_WINDOW_KIND_MAP: the one map window with its world, region, town
 *   and dungeon tabs (M10, U10.1)
 * @LF_UI_WINDOW_KIND_STEED_YARD: a stable's or wagon yard's offers (M10,
 *   U10.3)
 * @LF_UI_WINDOW_KIND_HOLDINGS: the owned horses, wagons and cargo (M10,
 *   U10.3)
 * @LF_UI_WINDOW_KIND_LOOT_CODEX: the loot codex: tiers and legendaries
 *   found (M11, U11.1)
 * @LF_UI_WINDOW_KIND_DELVES: the delve window: the delves near, the tier,
 *   the week's affixes, the companion (M12, U12.5)
 * @LF_UI_WINDOW_KIND_PROFESSIONS: the professions window (M13, U13.1)
 * @LF_UI_WINDOW_KIND_RECIPES: a profession's recipes and the crafting
 *   timing act (M13, U13.1)
 * @LF_UI_WINDOW_KIND_MATERIALS_BAG: the materials bag (M13, U13.1)
 * @LF_UI_WINDOW_KIND_WORLD_QUESTS: the world quest board of the
 *   player's region (M13, U13.2)
 * @LF_UI_WINDOW_KIND_HUNT_BOARD: the hunt board: prey to take, the hunt
 *   under way, the hunt vendor (M13, U13.3)
 * @LF_UI_WINDOW_KIND_PROPERTY_MARKET: the property market of the town
 *   (M13, U13.5)
 * @LF_UI_WINDOW_KIND_PROPERTIES: the player's properties: tenants,
 *   repairs, furniture, storage (M13, U13.5)
 * @LF_UI_WINDOW_KIND_BUSINESS: business management: staff, prices,
 *   stock, accounts (M13, U13.5)
 * @LF_UI_WINDOW_KIND_LEDGER: the investments and the ledger (M13, U13.5)
 * @LF_UI_WINDOW_KIND_LAW: the law page: each region's laws, the bounties,
 *   standing, banishments and probations (M13, U13.8)
 * @LF_UI_WINDOW_KIND_BOUNTY_BOARD: a town's bounty board (M13, U13.9)
 * @LF_UI_WINDOW_KIND_CARD_GAME: Twenty-One against a patron (M13, U13.9)
 * @LF_UI_WINDOW_KIND_BOARD_GAME: the mill board against a patron (M13,
 *   U13.9)
 * @LF_UI_WINDOW_KIND_ARENA: the arena league (M13, U13.9)
 * @LF_UI_WINDOW_KIND_FAMILY_LINE: the family tree (M13, U13.9)
 * @LF_UI_WINDOW_KIND_HARBOUR: a harbour's shipyard or crew hall offers
 *   (M15, U15.1)
 * @LF_UI_WINDOW_KIND_HARBOURMASTER: a harbourmaster's contracts, letters of
 *   marque, charts and market (M15, U15.3)
 * @LF_UI_WINDOW_KIND_ONLINE: the online window: server, account, log in
 *   (M16, U16.1)
 * @LF_UI_WINDOW_KIND_CHAT: the chat window: the log by channel tabs, typing
 *   (M16, U16.2)
 * @LF_UI_WINDOW_KIND_ROSTER: the roster window: who is online, friends,
 *   ignores (M16, U16.2)
 * @LF_UI_WINDOW_KIND_MARKET: the auction house window (M18, U18.1)
 * @LF_UI_WINDOW_KIND_PLAYER_TRADE: the trade window between two players
 *   (M18, U18.1)
 * @LF_UI_WINDOW_KIND_CRAFTING_ORDERS: the notice board of crafting
 *   orders, writs and the realm professions (M18, U18.2)
 * @LF_UI_WINDOW_KIND_REALTY: the realm's houses, businesses, shares and
 *   the wagon warden (M18, U18.3)
 * @LF_UI_WINDOW_KIND_FINDER: the group finder: queue for a dungeon, a
 *   delve or a raid by role, answer a proposal, the instance (M19, U19.1)
 * @LF_UI_WINDOW_KIND_PVP_QUEUE: the PvP window: queues, the match, the duel
 *   (M19, U19.2)
 * @LF_UI_WINDOW_KIND_PVP_SCOREBOARD: a match's scoreboard (U19.2)
 * @LF_UI_WINDOW_KIND_PVP_RATINGS: the season's ratings and the player's
 *   PvP tally (U19.2)
 * @LF_UI_WINDOW_KIND_COLLECTIONS: the appearance collection, by slot, with
 *   a paper doll preview (M21, U21.2)
 * @LF_UI_WINDOW_KIND_TRANSMOG: the transmogrifier's window: change an
 *   equipped item's look, outfits (M21, U21.2)
 * @LF_UI_WINDOW_KIND_LOOT_FILTER: the loot filter editor: profiles, presets,
 *   the ordered rules (M21, U21.4)
 * @LF_UI_WINDOW_KIND_PERKS: the perks window: specialisation, perk tree,
 *   signature spell, master perks (G9)
 * @LF_UI_WINDOW_KIND_SURVIVAL: the survival page: the needs, the
 *   temperature and the pack's provisions to use (gaps G10, U13.7)
 * @LF_UI_WINDOW_KIND_PICKER: a list to pick a row from with up to four
 *   buttons: a bookshelf's titles, the map pins (G7)
 *
 * The built-in windows (lf_ui_windows_open()).  Values are append-only.
 */
typedef enum {
	LF_UI_WINDOW_KIND_INVENTORY,
	LF_UI_WINDOW_KIND_LOOT,
	LF_UI_WINDOW_KIND_PAUSE,
	LF_UI_WINDOW_KIND_SAVE,
	LF_UI_WINDOW_KIND_LOAD,
	LF_UI_WINDOW_KIND_DEATH,
	LF_UI_WINDOW_KIND_CHARACTER_SHEET,
	LF_UI_WINDOW_KIND_REST,
	LF_UI_WINDOW_KIND_OPTIONS,
	LF_UI_WINDOW_KIND_SPELLBOOK,
	LF_UI_WINDOW_KIND_SPELLMAKER,
	LF_UI_WINDOW_KIND_POTION_MAKER,
	LF_UI_WINDOW_KIND_ITEM_MAKER,
	LF_UI_WINDOW_KIND_USE_MAGIC_ITEM,
	LF_UI_WINDOW_KIND_EFFECT_CHOICE,
	LF_UI_WINDOW_KIND_TRAVEL_MAP,
	LF_UI_WINDOW_KIND_AUTOMAP,
	LF_UI_WINDOW_KIND_EXTERIOR_AUTOMAP,
	LF_UI_WINDOW_KIND_TALK,
	LF_UI_WINDOW_KIND_MERCHANT_SERVICES,
	LF_UI_WINDOW_KIND_TRADE,
	LF_UI_WINDOW_KIND_GUILD_SERVICES,
	LF_UI_WINDOW_KIND_BANK,
	LF_UI_WINDOW_KIND_TAVERN,
	LF_UI_WINDOW_KIND_COURT,
	LF_UI_WINDOW_KIND_QUEST_JOURNAL,
	LF_UI_WINDOW_KIND_QUEST_OFFER,
	LF_UI_WINDOW_KIND_MESSAGE_BOX,
	LF_UI_WINDOW_KIND_DAEDRA_SUMMONED,
	LF_UI_WINDOW_KIND_CREDITS,
	LF_UI_WINDOW_KIND_BOOK_READER,
	LF_UI_WINDOW_KIND_TRANSPORT,
	LF_UI_WINDOW_KIND_PLAYER_HISTORY,
	LF_UI_WINDOW_KIND_INPUT_BOX,
	LF_UI_WINDOW_KIND_TELEPORT,
	LF_UI_WINDOW_KIND_QUEST_LOG,
	LF_UI_WINDOW_KIND_MACROS,
	LF_UI_WINDOW_KIND_KEYBINDINGS,
	LF_UI_WINDOW_KIND_HUD_LAYOUT,
	LF_UI_WINDOW_KIND_SKILLS,
	LF_UI_WINDOW_KIND_REPUTATION,
	LF_UI_WINDOW_KIND_ACHIEVEMENTS,
	LF_UI_WINDOW_KIND_MOD_SETTINGS,
	LF_UI_WINDOW_KIND_PROFILES,
	LF_UI_WINDOW_KIND_MODS,
	LF_UI_WINDOW_KIND_TUTORIALS,
	LF_UI_WINDOW_KIND_GALLERY,
	LF_UI_WINDOW_KIND_FEATURES,
	LF_UI_WINDOW_KIND_TUTORIAL,
	LF_UI_WINDOW_KIND_OVERHAULS,
	LF_UI_WINDOW_KIND_MAP,
	LF_UI_WINDOW_KIND_STEED_YARD,
	LF_UI_WINDOW_KIND_HOLDINGS,
	LF_UI_WINDOW_KIND_LOOT_CODEX,
	LF_UI_WINDOW_KIND_DELVES,
	LF_UI_WINDOW_KIND_PROFESSIONS,
	LF_UI_WINDOW_KIND_RECIPES,
	LF_UI_WINDOW_KIND_MATERIALS_BAG,
	LF_UI_WINDOW_KIND_WORLD_QUESTS,
	LF_UI_WINDOW_KIND_HUNT_BOARD,
	LF_UI_WINDOW_KIND_PROPERTY_MARKET,
	LF_UI_WINDOW_KIND_PROPERTIES,
	LF_UI_WINDOW_KIND_BUSINESS,
	LF_UI_WINDOW_KIND_LEDGER,
	LF_UI_WINDOW_KIND_LAW,
	LF_UI_WINDOW_KIND_BOUNTY_BOARD,
	LF_UI_WINDOW_KIND_CARD_GAME,
	LF_UI_WINDOW_KIND_BOARD_GAME,
	LF_UI_WINDOW_KIND_ARENA,
	LF_UI_WINDOW_KIND_FAMILY_LINE,
	LF_UI_WINDOW_KIND_HARBOUR,
	LF_UI_WINDOW_KIND_HARBOURMASTER,
	LF_UI_WINDOW_KIND_ONLINE,
	LF_UI_WINDOW_KIND_CHAT,
	LF_UI_WINDOW_KIND_ROSTER,
	LF_UI_WINDOW_KIND_MARKET,
	LF_UI_WINDOW_KIND_PLAYER_TRADE,
	LF_UI_WINDOW_KIND_CRAFTING_ORDERS,
	LF_UI_WINDOW_KIND_REALTY,
	LF_UI_WINDOW_KIND_FINDER,
	LF_UI_WINDOW_KIND_PVP_QUEUE,
	LF_UI_WINDOW_KIND_PVP_SCOREBOARD,
	LF_UI_WINDOW_KIND_PVP_RATINGS,
	/* M21 (U21.2) */
	LF_UI_WINDOW_KIND_COLLECTIONS,
	LF_UI_WINDOW_KIND_TRANSMOG,
	/* M21 (U21.4) */
	LF_UI_WINDOW_KIND_LOOT_FILTER,
	/* G9 */
	LF_UI_WINDOW_KIND_PERKS,
	/* gaps (G10, U13.7) */
	LF_UI_WINDOW_KIND_SURVIVAL,
	/* G7 */
	LF_UI_WINDOW_KIND_PICKER
} LfUiWindowKind;

GType lf_ui_window_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_WINDOW_KIND (lf_ui_window_kind_get_type())


/**
 * LfBodyPart:
 * @LF_BODY_PART_HEAD: head
 * @LF_BODY_PART_RIGHT_ARM: right arm
 * @LF_BODY_PART_LEFT_ARM: left arm
 * @LF_BODY_PART_CHEST: chest
 * @LF_BODY_PART_HANDS: hands
 * @LF_BODY_PART_LEGS: legs
 * @LF_BODY_PART_FEET: feet
 *
 * Body parts an attack can strike; each has its own armor value
 * (Daggerfall Unity's `BodyParts`).
 */
typedef enum {
	LF_BODY_PART_HEAD,
	LF_BODY_PART_RIGHT_ARM,
	LF_BODY_PART_LEFT_ARM,
	LF_BODY_PART_CHEST,
	LF_BODY_PART_HANDS,
	LF_BODY_PART_LEGS,
	LF_BODY_PART_FEET
} LfBodyPart;

GType lf_body_part_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BODY_PART (lf_body_part_get_type())

/* ------------------------------------------------------------------ */
/* M4 (front end, character creation, progression, audio, lighting)     */

/**
 * LfRace:
 * @LF_RACE_NONE: no race (enemies, an unfinished character)
 * @LF_RACE_BRETON: Breton
 * @LF_RACE_REDGUARD: Redguard
 * @LF_RACE_NORD: Nord
 * @LF_RACE_DARK_ELF: Dark Elf
 * @LF_RACE_HIGH_ELF: High Elf
 * @LF_RACE_WOOD_ELF: Wood Elf
 * @LF_RACE_KHAJIIT: Khajiit
 * @LF_RACE_ARGONIAN: Argonian
 *
 * The playable races, numbered as Daggerfall Unity's `Races` (and the
 * classic race ids of the save format).
 */
typedef enum {
	LF_RACE_NONE = 0,
	LF_RACE_BRETON = 1,
	LF_RACE_REDGUARD = 2,
	LF_RACE_NORD = 3,
	LF_RACE_DARK_ELF = 4,
	LF_RACE_HIGH_ELF = 5,
	LF_RACE_WOOD_ELF = 6,
	LF_RACE_KHAJIIT = 7,
	LF_RACE_ARGONIAN = 8
} LfRace;

GType lf_race_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RACE (lf_race_get_type())

/**
 * LF_RACE_COUNT:
 *
 * Number of playable races (%LF_RACE_BRETON .. %LF_RACE_ARGONIAN).
 */
#define LF_RACE_COUNT (8)

/**
 * LfReflexes:
 * @LF_REFLEXES_VERY_HIGH: very high reflexes
 * @LF_REFLEXES_HIGH: high reflexes
 * @LF_REFLEXES_AVERAGE: average reflexes
 * @LF_REFLEXES_LOW: low reflexes
 * @LF_REFLEXES_VERY_LOW: very low reflexes
 *
 * The player's reflexes chosen in character creation (Daggerfall
 * Unity's `PlayerReflexes`): higher reflexes make the game harder
 * (monsters attack more often and sooner) and advance skills faster;
 * lower reflexes the reverse.  The values are the integer the formulas
 * take (lf_formulas_*() "reflexes" arguments).
 */
typedef enum {
	LF_REFLEXES_VERY_HIGH = 0,
	LF_REFLEXES_HIGH = 1,
	LF_REFLEXES_AVERAGE = 2,
	LF_REFLEXES_LOW = 3,
	LF_REFLEXES_VERY_LOW = 4
} LfReflexes;

GType lf_reflexes_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REFLEXES (lf_reflexes_get_type())

/**
 * LfBiographyModifier:
 * @LF_BIOGRAPHY_MODIFIER_RESIST_DISEASE: bonus to resisting disease (BIOG "RD")
 * @LF_BIOGRAPHY_MODIFIER_RESIST_MAGIC: bonus to resisting magic (BIOG "MR")
 * @LF_BIOGRAPHY_MODIFIER_AVOID_HIT: chance to avoid hits (BIOG "TH")
 * @LF_BIOGRAPHY_MODIFIER_RESIST_POISON: bonus to resisting poison (BIOG "RP")
 * @LF_BIOGRAPHY_MODIFIER_FATIGUE: maximum fatigue modifier (BIOG "FT")
 * @LF_BIOGRAPHY_MODIFIER_REACTION: NPC reaction modifier (BIOG "RR")
 *
 * Lasting player modifiers a biography answer can give (Daggerfall
 * Unity's PlayerEntity `biography*Mod` fields, set by
 * `BiogFile.ApplyPlayerEffect`).
 */
typedef enum {
	LF_BIOGRAPHY_MODIFIER_RESIST_DISEASE,
	LF_BIOGRAPHY_MODIFIER_RESIST_MAGIC,
	LF_BIOGRAPHY_MODIFIER_AVOID_HIT,
	LF_BIOGRAPHY_MODIFIER_RESIST_POISON,
	LF_BIOGRAPHY_MODIFIER_FATIGUE,
	LF_BIOGRAPHY_MODIFIER_REACTION
} LfBiographyModifier;

GType lf_biography_modifier_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BIOGRAPHY_MODIFIER (lf_biography_modifier_get_type())

/**
 * LF_BIOGRAPHY_MODIFIER_COUNT:
 *
 * Number of #LfBiographyModifier values.
 */
#define LF_BIOGRAPHY_MODIFIER_COUNT (6)

/**
 * LfSocialGroup:
 * @LF_SOCIAL_GROUP_COMMONERS: commoners
 * @LF_SOCIAL_GROUP_MERCHANTS: merchants
 * @LF_SOCIAL_GROUP_SCHOLARS: scholars
 * @LF_SOCIAL_GROUP_NOBILITY: nobility
 * @LF_SOCIAL_GROUP_UNDERWORLD: the underworld
 *
 * The social groups whose reputation character creation sets (custom
 * class reputation, biography answers; Daggerfall Unity's
 * `FactionFile.SocialGroups` 0 .. 4).  M6 extends reputation to
 * factions.
 */
typedef enum {
	LF_SOCIAL_GROUP_COMMONERS,
	LF_SOCIAL_GROUP_MERCHANTS,
	LF_SOCIAL_GROUP_SCHOLARS,
	LF_SOCIAL_GROUP_NOBILITY,
	LF_SOCIAL_GROUP_UNDERWORLD
} LfSocialGroup;

GType lf_social_group_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SOCIAL_GROUP (lf_social_group_get_type())

/**
 * LF_SOCIAL_GROUP_COUNT:
 *
 * Number of #LfSocialGroup values.
 */
#define LF_SOCIAL_GROUP_COUNT (5)

/**
 * LfChargenStep:
 * @LF_CHARGEN_STEP_RACE: the race map (CreateCharRaceSelect)
 * @LF_CHARGEN_STEP_GENDER: male or female
 * @LF_CHARGEN_STEP_CLASS_METHOD: generate a class from questions or pick one
 * @LF_CHARGEN_STEP_CLASS_QUESTIONS: the ten CLASSES.DAT questions
 * @LF_CHARGEN_STEP_CLASS_LIST: the class list (and "Custom")
 * @LF_CHARGEN_STEP_CUSTOM_CLASS: the custom class builder (skills,
 *   attributes, hit points, special advantages and disadvantages,
 *   reputation)
 * @LF_CHARGEN_STEP_BIOGRAPHY_METHOD: answer the biography questions or
 *   let them be answered at random
 * @LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS: the BIOG??T0.TXT questions
 * @LF_CHARGEN_STEP_NAME: the name (with NAMEGEN random names)
 * @LF_CHARGEN_STEP_FACE: the face
 * @LF_CHARGEN_STEP_BONUS_STATS: distribute the bonus attribute points
 * @LF_CHARGEN_STEP_BONUS_SKILLS: distribute the bonus skill points
 * @LF_CHARGEN_STEP_REFLEXES: the reflexes
 * @LF_CHARGEN_STEP_SUMMARY: the summary sheet (accept, or go back)
 * @LF_CHARGEN_STEP_DONE: the character is finished
 *
 * The steps of classic character creation, in Daggerfall Unity's
 * `StartNewGameWizard.WizardStages` order.
 */
typedef enum {
	LF_CHARGEN_STEP_RACE,
	LF_CHARGEN_STEP_GENDER,
	LF_CHARGEN_STEP_CLASS_METHOD,
	LF_CHARGEN_STEP_CLASS_QUESTIONS,
	LF_CHARGEN_STEP_CLASS_LIST,
	LF_CHARGEN_STEP_CUSTOM_CLASS,
	LF_CHARGEN_STEP_BIOGRAPHY_METHOD,
	LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS,
	LF_CHARGEN_STEP_NAME,
	LF_CHARGEN_STEP_FACE,
	LF_CHARGEN_STEP_BONUS_STATS,
	LF_CHARGEN_STEP_BONUS_SKILLS,
	LF_CHARGEN_STEP_REFLEXES,
	LF_CHARGEN_STEP_SUMMARY,
	LF_CHARGEN_STEP_DONE
} LfChargenStep;

GType lf_chargen_step_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CHARGEN_STEP (lf_chargen_step_get_type())

/**
 * LfRestMode:
 * @LF_REST_MODE_UNTIL_HEALED: rest until health, fatigue and magicka are full
 * @LF_REST_MODE_FOR_HOURS: rest a number of hours
 * @LF_REST_MODE_LOITER: pass hours without recovering (limited by
 *   `enhancements.loiter-limit-hours`)
 *
 * How the player rests (Daggerfall Unity's `DaggerfallRestWindow`
 * rest modes).
 */
typedef enum {
	LF_REST_MODE_UNTIL_HEALED,
	LF_REST_MODE_FOR_HOURS,
	LF_REST_MODE_LOITER
} LfRestMode;

GType lf_rest_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REST_MODE (lf_rest_mode_get_type())

/**
 * LfRestEndReason:
 * @LF_REST_END_REASON_FINISHED: the hours asked for have passed
 * @LF_REST_END_REASON_HEALED: health, fatigue and magicka are full
 * @LF_REST_END_REASON_INTERRUPTED: an enemy appeared or attacked
 * @LF_REST_END_REASON_CANCELLED: the player stopped resting
 * @LF_REST_END_REASON_LOITER_LIMIT: loitering reached
 *   `enhancements.loiter-limit-hours`
 *
 * Why a rest ended (field "reason" of %LF_HOOK_REST_END).
 */
typedef enum {
	LF_REST_END_REASON_FINISHED,
	LF_REST_END_REASON_HEALED,
	LF_REST_END_REASON_INTERRUPTED,
	LF_REST_END_REASON_CANCELLED,
	LF_REST_END_REASON_LOITER_LIMIT
} LfRestEndReason;

GType lf_rest_end_reason_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REST_END_REASON (lf_rest_end_reason_get_type())

/**
 * LfMusicEnvironment:
 * @LF_MUSIC_ENVIRONMENT_CASTLE: inside a castle
 * @LF_MUSIC_ENVIRONMENT_CITY: outside, inside a location's area
 * @LF_MUSIC_ENVIRONMENT_DUNGEON_EXTERIOR: outside, at a dungeon's location
 * @LF_MUSIC_ENVIRONMENT_DUNGEON_INTERIOR: inside a dungeon
 * @LF_MUSIC_ENVIRONMENT_GRAVEYARD: outside, at a graveyard
 * @LF_MUSIC_ENVIRONMENT_MAGES_GUILD: inside a Mages Guild
 * @LF_MUSIC_ENVIRONMENT_FIGHTER_TRAINERS: inside a Fighters Guild or
 *   knightly order
 * @LF_MUSIC_ENVIRONMENT_INTERIOR: inside any other building
 * @LF_MUSIC_ENVIRONMENT_PALACE: inside a palace
 * @LF_MUSIC_ENVIRONMENT_SHOP: inside a shop
 * @LF_MUSIC_ENVIRONMENT_TAVERN: inside a tavern
 * @LF_MUSIC_ENVIRONMENT_TEMPLE_GOOD: inside a temple of a good god
 * @LF_MUSIC_ENVIRONMENT_TEMPLE_NEUTRAL: inside a temple of a neutral god
 * @LF_MUSIC_ENVIRONMENT_TEMPLE_BAD: inside a temple of a bad god
 * @LF_MUSIC_ENVIRONMENT_WILDERNESS: outside, away from locations
 *
 * Where the player is, as the song manager sees it (Daggerfall Unity's
 * `SongManager.PlayerMusicEnvironment`).
 */
typedef enum {
	LF_MUSIC_ENVIRONMENT_CASTLE,
	LF_MUSIC_ENVIRONMENT_CITY,
	LF_MUSIC_ENVIRONMENT_DUNGEON_EXTERIOR,
	LF_MUSIC_ENVIRONMENT_DUNGEON_INTERIOR,
	LF_MUSIC_ENVIRONMENT_GRAVEYARD,
	LF_MUSIC_ENVIRONMENT_MAGES_GUILD,
	LF_MUSIC_ENVIRONMENT_FIGHTER_TRAINERS,
	LF_MUSIC_ENVIRONMENT_INTERIOR,
	LF_MUSIC_ENVIRONMENT_PALACE,
	LF_MUSIC_ENVIRONMENT_SHOP,
	LF_MUSIC_ENVIRONMENT_TAVERN,
	LF_MUSIC_ENVIRONMENT_TEMPLE_GOOD,
	LF_MUSIC_ENVIRONMENT_TEMPLE_NEUTRAL,
	LF_MUSIC_ENVIRONMENT_TEMPLE_BAD,
	LF_MUSIC_ENVIRONMENT_WILDERNESS
} LfMusicEnvironment;

GType lf_music_environment_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MUSIC_ENVIRONMENT (lf_music_environment_get_type())

/**
 * LfMusicWeather:
 * @LF_MUSIC_WEATHER_SUNNY: clear sky
 * @LF_MUSIC_WEATHER_CLOUDY: clouds
 * @LF_MUSIC_WEATHER_OVERCAST: overcast or fog
 * @LF_MUSIC_WEATHER_RAIN: rain or thunderstorm
 * @LF_MUSIC_WEATHER_SNOW: snow
 *
 * The weather as the song manager sees it (Daggerfall Unity's
 * `SongManager.PlayerMusicWeather`).  Until weather lands (M8) it is
 * always %LF_MUSIC_WEATHER_SUNNY.
 */
typedef enum {
	LF_MUSIC_WEATHER_SUNNY,
	LF_MUSIC_WEATHER_CLOUDY,
	LF_MUSIC_WEATHER_OVERCAST,
	LF_MUSIC_WEATHER_RAIN,
	LF_MUSIC_WEATHER_SNOW
} LfMusicWeather;

GType lf_music_weather_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MUSIC_WEATHER (lf_music_weather_get_type())

/**
 * LfMusicPlaylist:
 * @LF_MUSIC_PLAYLIST_NONE: no music
 * @LF_MUSIC_PLAYLIST_DUNGEON: dungeon interiors
 * @LF_MUSIC_PLAYLIST_SUNNY: outside by day, clear sky
 * @LF_MUSIC_PLAYLIST_CLOUDY: outside by day, clouds
 * @LF_MUSIC_PLAYLIST_OVERCAST: outside by day, overcast
 * @LF_MUSIC_PLAYLIST_RAIN: outside by day, rain
 * @LF_MUSIC_PLAYLIST_SNOW: outside by day, snow
 * @LF_MUSIC_PLAYLIST_SNEAKING: sneaking (unused by the classic rules)
 * @LF_MUSIC_PLAYLIST_TEMPLE_GOOD: temples of good gods
 * @LF_MUSIC_PLAYLIST_TEMPLE_NEUTRAL: temples of neutral gods
 * @LF_MUSIC_PLAYLIST_TEMPLE_BAD: temples of bad gods
 * @LF_MUSIC_PLAYLIST_TAVERN: taverns
 * @LF_MUSIC_PLAYLIST_NIGHT: outside at night, graveyards, dungeon exteriors
 * @LF_MUSIC_PLAYLIST_SHOP: shops
 * @LF_MUSIC_PLAYLIST_MAGES_GUILD: the Mages Guild
 * @LF_MUSIC_PLAYLIST_INTERIOR: other buildings
 * @LF_MUSIC_PLAYLIST_PALACE: palaces
 * @LF_MUSIC_PLAYLIST_CASTLE: castles
 * @LF_MUSIC_PLAYLIST_COURT: a court (crime and punishment, M6)
 * @LF_MUSIC_PLAYLIST_KNIGHT: the Fighters Guild and knightly orders
 *
 * The song lists of Daggerfall Unity's `SongManager`; the songs of each
 * (MIDI.BSA indices, classic and `audio.alternate-music` variants) live
 * in `data/tables/music.yaml`.
 */
typedef enum {
	LF_MUSIC_PLAYLIST_NONE,
	LF_MUSIC_PLAYLIST_DUNGEON,
	LF_MUSIC_PLAYLIST_SUNNY,
	LF_MUSIC_PLAYLIST_CLOUDY,
	LF_MUSIC_PLAYLIST_OVERCAST,
	LF_MUSIC_PLAYLIST_RAIN,
	LF_MUSIC_PLAYLIST_SNOW,
	LF_MUSIC_PLAYLIST_SNEAKING,
	LF_MUSIC_PLAYLIST_TEMPLE_GOOD,
	LF_MUSIC_PLAYLIST_TEMPLE_NEUTRAL,
	LF_MUSIC_PLAYLIST_TEMPLE_BAD,
	LF_MUSIC_PLAYLIST_TAVERN,
	LF_MUSIC_PLAYLIST_NIGHT,
	LF_MUSIC_PLAYLIST_SHOP,
	LF_MUSIC_PLAYLIST_MAGES_GUILD,
	LF_MUSIC_PLAYLIST_INTERIOR,
	LF_MUSIC_PLAYLIST_PALACE,
	LF_MUSIC_PLAYLIST_CASTLE,
	LF_MUSIC_PLAYLIST_COURT,
	LF_MUSIC_PLAYLIST_KNIGHT
} LfMusicPlaylist;

GType lf_music_playlist_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MUSIC_PLAYLIST (lf_music_playlist_get_type())

/**
 * LfAmbientPreset:
 * @LF_AMBIENT_PRESET_NONE: no ambient sounds
 * @LF_AMBIENT_PRESET_DUNGEON: dungeon drips, groans and rattles
 * @LF_AMBIENT_PRESET_RAIN: rain
 * @LF_AMBIENT_PRESET_STORM: rain with thunder
 * @LF_AMBIENT_PRESET_SUNNY_DAY: birds by day
 * @LF_AMBIENT_PRESET_CLEAR_NIGHT: crickets and owls at night
 *
 * Random ambient sound sets (Daggerfall Unity's
 * `AmbientEffectsPlayer.AmbientSoundPresets`).
 */
typedef enum {
	LF_AMBIENT_PRESET_NONE,
	LF_AMBIENT_PRESET_DUNGEON,
	LF_AMBIENT_PRESET_RAIN,
	LF_AMBIENT_PRESET_STORM,
	LF_AMBIENT_PRESET_SUNNY_DAY,
	LF_AMBIENT_PRESET_CLEAR_NIGHT
} LfAmbientPreset;

GType lf_ambient_preset_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AMBIENT_PRESET (lf_ambient_preset_get_type())

/**
 * LfFrontEndStage:
 * @LF_FRONT_END_STAGE_INTRO: the intro cinematics (`video.intro`)
 * @LF_FRONT_END_STAGE_TITLE: the title screen and main menu (New Game,
 *   Load, Options, Exit)
 * @LF_FRONT_END_STAGE_CHARGEN: classic character creation
 * @LF_FRONT_END_STAGE_GAME: the session plays (a new game was started
 *   or a save loaded)
 *
 * The stages of the windowed front end (#LfFrontEnd), in launch order.
 */
typedef enum {
	LF_FRONT_END_STAGE_INTRO,
	LF_FRONT_END_STAGE_TITLE,
	LF_FRONT_END_STAGE_CHARGEN,
	LF_FRONT_END_STAGE_GAME
} LfFrontEndStage;

GType lf_front_end_stage_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FRONT_END_STAGE (lf_front_end_stage_get_type())

/**
 * LfSceneLightKind:
 * @LF_SCENE_LIGHT_KIND_FLAT: a light billboard (torch, candle, brazier:
 *   the light flats of TEXTURE.210)
 * @LF_SCENE_LIGHT_KIND_MARKER: an editor light marker of an RDB/RMB block
 * @LF_SCENE_LIGHT_KIND_MODEL: a model that gives light (lamps, fires)
 *
 * Where a scene light record (#LfSceneLight) came from.
 */
typedef enum {
	LF_SCENE_LIGHT_KIND_FLAT,
	LF_SCENE_LIGHT_KIND_MARKER,
	LF_SCENE_LIGHT_KIND_MODEL
} LfSceneLightKind;

GType lf_scene_light_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SCENE_LIGHT_KIND (lf_scene_light_kind_get_type())

/* ------------------------------------------------------------------ */
/* M5 (magic): effects, bundles, spells, enchantments                  */

/**
 * LfEffectTarget:
 * @LF_EFFECT_TARGET_NONE: no target
 * @LF_EFFECT_TARGET_CASTER: the caster only
 * @LF_EFFECT_TARGET_TOUCH: an entity in touch range in front of the caster
 * @LF_EFFECT_TARGET_SINGLE_AT_RANGE: a missile that hits one entity
 * @LF_EFFECT_TARGET_AREA_AROUND_CASTER: every entity in a radius around
 *   the caster
 * @LF_EFFECT_TARGET_AREA_AT_RANGE: a missile that explodes over a radius
 *
 * How a bundle reaches its targets (Daggerfall Unity's `TargetTypes`).
 * The values are bits: an effect's allowed targets are a mask of them
 * (#LfEffectProperties.allowed_targets, %LF_EFFECT_TARGETS_OTHER, ...);
 * a bundle has exactly one.  Classic spell records number them 0 .. 4
 * (lf_effect_target_from_classic()).
 */
typedef enum {
	LF_EFFECT_TARGET_NONE = 0,
	LF_EFFECT_TARGET_CASTER = 1,
	LF_EFFECT_TARGET_TOUCH = 2,
	LF_EFFECT_TARGET_SINGLE_AT_RANGE = 4,
	LF_EFFECT_TARGET_AREA_AROUND_CASTER = 8,
	LF_EFFECT_TARGET_AREA_AT_RANGE = 16
} LfEffectTarget;

GType lf_effect_target_get_type(void) G_GNUC_CONST;
#define LF_TYPE_EFFECT_TARGET (lf_effect_target_get_type())

/**
 * LF_EFFECT_TARGETS_OTHER:
 *
 * Mask of the targets that reach other entities (DFU `TargetFlags_Other`).
 */
#define LF_EFFECT_TARGETS_OTHER (LF_EFFECT_TARGET_TOUCH | LF_EFFECT_TARGET_SINGLE_AT_RANGE | \
                                 LF_EFFECT_TARGET_AREA_AROUND_CASTER | LF_EFFECT_TARGET_AREA_AT_RANGE)

/**
 * LF_EFFECT_TARGETS_ALL:
 *
 * Mask of every target (DFU `TargetFlags_All`).
 */
#define LF_EFFECT_TARGETS_ALL (LF_EFFECT_TARGET_CASTER | LF_EFFECT_TARGETS_OTHER)

/**
 * LfEffectElement:
 * @LF_EFFECT_ELEMENT_NONE: no element
 * @LF_EFFECT_ELEMENT_FIRE: fire
 * @LF_EFFECT_ELEMENT_COLD: cold (frost)
 * @LF_EFFECT_ELEMENT_POISON: poison
 * @LF_EFFECT_ELEMENT_SHOCK: shock
 * @LF_EFFECT_ELEMENT_MAGIC: magic (no element)
 *
 * How a bundle manifests: cast animation, missile, resistance (DFU
 * `ElementTypes`).  Values are bits; an effect allows a mask of them.
 * Classic spell records number them 0 .. 4
 * (lf_effect_element_from_classic()).
 */
typedef enum {
	LF_EFFECT_ELEMENT_NONE = 0,
	LF_EFFECT_ELEMENT_FIRE = 1,
	LF_EFFECT_ELEMENT_COLD = 2,
	LF_EFFECT_ELEMENT_POISON = 4,
	LF_EFFECT_ELEMENT_SHOCK = 8,
	LF_EFFECT_ELEMENT_MAGIC = 16
} LfEffectElement;

GType lf_effect_element_get_type(void) G_GNUC_CONST;
#define LF_TYPE_EFFECT_ELEMENT (lf_effect_element_get_type())

/**
 * LF_EFFECT_ELEMENTS_ALL:
 *
 * Mask of every element (DFU `ElementFlags_All`).
 */
#define LF_EFFECT_ELEMENTS_ALL (LF_EFFECT_ELEMENT_FIRE | LF_EFFECT_ELEMENT_COLD | \
                                LF_EFFECT_ELEMENT_POISON | LF_EFFECT_ELEMENT_SHOCK | \
                                LF_EFFECT_ELEMENT_MAGIC)

/**
 * LfResistElement:
 * @LF_RESIST_ELEMENT_FIRE: fire
 * @LF_RESIST_ELEMENT_FROST: frost
 * @LF_RESIST_ELEMENT_DISEASE_OR_POISON: disease or poison
 * @LF_RESIST_ELEMENT_SHOCK: shock
 * @LF_RESIST_ELEMENT_MAGIC: magic
 *
 * The elements an entity resists with live resistance values and the
 * chances of Elemental Resistance effects (DFU `DFCareer.Elements`,
 * `DaggerfallResistances`).  Values index lf_effect_get_resistance_mods()
 * and lf_effect_manager_get_resistance_mod().
 */
typedef enum {
	LF_RESIST_ELEMENT_FIRE,
	LF_RESIST_ELEMENT_FROST,
	LF_RESIST_ELEMENT_DISEASE_OR_POISON,
	LF_RESIST_ELEMENT_SHOCK,
	LF_RESIST_ELEMENT_MAGIC
} LfResistElement;

GType lf_resist_element_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RESIST_ELEMENT (lf_resist_element_get_type())

/**
 * LfMagicStation:
 * @LF_MAGIC_STATION_NONE: no crafting station
 * @LF_MAGIC_STATION_SPELLMAKER: the spellmaker offers the effect
 * @LF_MAGIC_STATION_POTION_MAKER: the potion maker brews it
 * @LF_MAGIC_STATION_ITEM_MAKER: the item maker enchants with it
 *
 * Magic crafting stations (DFU `MagicCraftingStations`); bits, an effect
 * allows a mask of them.
 */
typedef enum {
	LF_MAGIC_STATION_NONE = 0,
	LF_MAGIC_STATION_SPELLMAKER = 1,
	LF_MAGIC_STATION_POTION_MAKER = 2,
	LF_MAGIC_STATION_ITEM_MAKER = 4
} LfMagicStation;

GType lf_magic_station_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAGIC_STATION (lf_magic_station_get_type())

/**
 * LfItemMakerFlags:
 * @LF_ITEM_MAKER_FLAGS_NONE: nothing special
 * @LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY: several primary instances
 * @LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_SECONDARY: several secondary instances
 * @LF_ITEM_MAKER_FLAGS_ALPHA_SORT_SECONDARY: sort the secondary list
 * @LF_ITEM_MAKER_FLAGS_WEAPON_ONLY: only weapons take it
 *
 * Item maker features of an enchantment effect (DFU `ItemMakerFlags`); bits.
 */
typedef enum {
	LF_ITEM_MAKER_FLAGS_NONE = 0,
	LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY = 1,
	LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_SECONDARY = 2,
	LF_ITEM_MAKER_FLAGS_ALPHA_SORT_SECONDARY = 4,
	LF_ITEM_MAKER_FLAGS_WEAPON_ONLY = 8
} LfItemMakerFlags;

GType lf_item_maker_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ITEM_MAKER_FLAGS (lf_item_maker_flags_get_type())

/**
 * LfPayloadFlags:
 * @LF_PAYLOAD_FLAGS_NONE: never
 * @LF_PAYLOAD_FLAGS_ENCHANTED: once, when the item maker enchants the item
 * @LF_PAYLOAD_FLAGS_USED: the item is used (inventory or the use magic
 *   item window)
 * @LF_PAYLOAD_FLAGS_EQUIPPED: every time the item is equipped
 * @LF_PAYLOAD_FLAGS_UNEQUIPPED: every time the item is unequipped
 * @LF_PAYLOAD_FLAGS_HELD: while the item is equipped (a held bundle)
 * @LF_PAYLOAD_FLAGS_STRIKES: a weapon hits an entity
 * @LF_PAYLOAD_FLAGS_BREAKS: the item breaks
 * @LF_PAYLOAD_FLAGS_MAGIC_ROUND: once per magic round while held
 * @LF_PAYLOAD_FLAGS_REROLL_EFFECT: the held effects are recast
 *
 * When an enchantment delivers its payload (DFU `EnchantmentPayloadFlags`);
 * bits.
 */
typedef enum {
	LF_PAYLOAD_FLAGS_NONE = 0,
	LF_PAYLOAD_FLAGS_ENCHANTED = 1,
	LF_PAYLOAD_FLAGS_USED = 2,
	LF_PAYLOAD_FLAGS_EQUIPPED = 4,
	LF_PAYLOAD_FLAGS_UNEQUIPPED = 8,
	LF_PAYLOAD_FLAGS_HELD = 16,
	LF_PAYLOAD_FLAGS_STRIKES = 32,
	LF_PAYLOAD_FLAGS_BREAKS = 64,
	LF_PAYLOAD_FLAGS_MAGIC_ROUND = 128,
	LF_PAYLOAD_FLAGS_REROLL_EFFECT = 256
} LfPayloadFlags;

GType lf_payload_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PAYLOAD_FLAGS (lf_payload_flags_get_type())

/**
 * LfBundleType:
 * @LF_BUNDLE_TYPE_NONE: no particular kind (curses: vampirism, lycanthropy)
 * @LF_BUNDLE_TYPE_SPELL: a spell (cast, from a spellbook or an item)
 * @LF_BUNDLE_TYPE_DISEASE: a disease
 * @LF_BUNDLE_TYPE_POISON: a poison
 * @LF_BUNDLE_TYPE_HELD_MAGIC_ITEM: the constant effects of an equipped item
 * @LF_BUNDLE_TYPE_POTION: a drunk potion
 *
 * What a bundle is, which decides its lifetime and how it is resisted
 * (DFU `BundleTypes`).
 */
typedef enum {
	LF_BUNDLE_TYPE_NONE,
	LF_BUNDLE_TYPE_SPELL,
	LF_BUNDLE_TYPE_DISEASE,
	LF_BUNDLE_TYPE_POISON,
	LF_BUNDLE_TYPE_HELD_MAGIC_ITEM,
	LF_BUNDLE_TYPE_POTION
} LfBundleType;

GType lf_bundle_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BUNDLE_TYPE (lf_bundle_type_get_type())

/**
 * LfChanceFunction:
 * @LF_CHANCE_FUNCTION_ON_CAST: the manager rolls the chance when the
 *   bundle arrives and rejects the effect on failure
 * @LF_CHANCE_FUNCTION_CUSTOM: the effect always lands and uses its
 *   lf_effect_get_chance_success() itself
 *
 * Where an effect's chance is rolled (DFU `ChanceFunction`).
 */
typedef enum {
	LF_CHANCE_FUNCTION_ON_CAST,
	LF_CHANCE_FUNCTION_CUSTOM
} LfChanceFunction;

GType lf_chance_function_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CHANCE_FUNCTION (lf_chance_function_get_type())

/**
 * LfAssignFlags:
 * @LF_ASSIGN_FLAGS_NONE: the usual checks
 * @LF_ASSIGN_FLAGS_SHOW_NON_PLAYER_FAILURES: report resisted effects on
 *   other entities too
 * @LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS: no reflection, resistance or
 *   saving throw
 * @LF_ASSIGN_FLAGS_SPECIAL_INFECTION: vampirism / lycanthropy infections
 *   ignore disease immunity
 * @LF_ASSIGN_FLAGS_BYPASS_CHANCE: on-cast chance always succeeds
 *
 * Options of lf_effect_manager_assign_bundle() (DFU `AssignBundleFlags`);
 * bits.
 */
typedef enum {
	LF_ASSIGN_FLAGS_NONE = 0,
	LF_ASSIGN_FLAGS_SHOW_NON_PLAYER_FAILURES = 1,
	LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS = 2,
	LF_ASSIGN_FLAGS_SPECIAL_INFECTION = 4,
	LF_ASSIGN_FLAGS_BYPASS_CHANCE = 8
} LfAssignFlags;

GType lf_assign_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ASSIGN_FLAGS (lf_assign_flags_get_type())

/**
 * LfEntityEffectFlags:
 * @LF_ENTITY_EFFECT_FLAGS_NONE: nothing
 * @LF_ENTITY_EFFECT_FLAGS_PARALYZED: cannot move or act
 * @LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS: paralysis does not land
 * @LF_ENTITY_EFFECT_FLAGS_IMMUNE_DISEASE: diseases do not land
 * @LF_ENTITY_EFFECT_FLAGS_SILENCED: cannot cast spells
 * @LF_ENTITY_EFFECT_FLAGS_WATER_WALKING: walks on water
 * @LF_ENTITY_EFFECT_FLAGS_WATER_BREATHING: breathes under water
 * @LF_ENTITY_EFFECT_FLAGS_ENHANCED_CLIMBING: climbs better
 * @LF_ENTITY_EFFECT_FLAGS_ENHANCED_JUMPING: jumps higher
 * @LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING: falls slowly, no fall damage
 * @LF_ENTITY_EFFECT_FLAGS_ABSORBING_SPELLS: absorbs incoming destruction
 *   spells (special advantages, items)
 * @LF_ENTITY_EFFECT_FLAGS_LEVITATING: levitates
 * @LF_ENTITY_EFFECT_FLAGS_IMPROVED_ACUTE_HEARING: improved acute hearing
 * @LF_ENTITY_EFFECT_FLAGS_IMPROVED_ATHLETICISM: improved athleticism
 * @LF_ENTITY_EFFECT_FLAGS_IMPROVED_ADRENALINE_RUSH: improved adrenaline rush
 *
 * Constant state the live effects of an entity set every tick (DFU
 * `DaggerfallEntity` IsParalyzed, IsSilenced, ...; cleared by
 * `ClearConstantEffects`); bits of lf_effect_manager_get_flags().
 */
typedef enum {
	LF_ENTITY_EFFECT_FLAGS_NONE = 0,
	LF_ENTITY_EFFECT_FLAGS_PARALYZED = 1 << 0,
	LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS = 1 << 1,
	LF_ENTITY_EFFECT_FLAGS_IMMUNE_DISEASE = 1 << 2,
	LF_ENTITY_EFFECT_FLAGS_SILENCED = 1 << 3,
	LF_ENTITY_EFFECT_FLAGS_WATER_WALKING = 1 << 4,
	LF_ENTITY_EFFECT_FLAGS_WATER_BREATHING = 1 << 5,
	LF_ENTITY_EFFECT_FLAGS_ENHANCED_CLIMBING = 1 << 6,
	LF_ENTITY_EFFECT_FLAGS_ENHANCED_JUMPING = 1 << 7,
	LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING = 1 << 8,
	LF_ENTITY_EFFECT_FLAGS_ABSORBING_SPELLS = 1 << 9,
	LF_ENTITY_EFFECT_FLAGS_LEVITATING = 1 << 10,
	LF_ENTITY_EFFECT_FLAGS_IMPROVED_ACUTE_HEARING = 1 << 11,
	LF_ENTITY_EFFECT_FLAGS_IMPROVED_ATHLETICISM = 1 << 12,
	LF_ENTITY_EFFECT_FLAGS_IMPROVED_ADRENALINE_RUSH = 1 << 13
} LfEntityEffectFlags;

GType lf_entity_effect_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ENTITY_EFFECT_FLAGS (lf_entity_effect_flags_get_type())

/**
 * LfConcealment:
 * @LF_CONCEALMENT_NONE: visible
 * @LF_CONCEALMENT_INVISIBLE_NORMAL: Invisibility (broken by attacking)
 * @LF_CONCEALMENT_INVISIBLE_TRUE: True Invisibility
 * @LF_CONCEALMENT_BLENDING_NORMAL: Chameleon (broken by attacking)
 * @LF_CONCEALMENT_BLENDING_TRUE: True Chameleon
 * @LF_CONCEALMENT_SHADE_NORMAL: Shadow form (broken by attacking)
 * @LF_CONCEALMENT_SHADE_TRUE: True Shadow form
 *
 * Magical concealment (DFU `MagicalConcealmentFlags`); bits of
 * lf_effect_manager_get_concealment().
 */
typedef enum {
	LF_CONCEALMENT_NONE = 0,
	LF_CONCEALMENT_INVISIBLE_NORMAL = 1,
	LF_CONCEALMENT_INVISIBLE_TRUE = 2,
	LF_CONCEALMENT_BLENDING_NORMAL = 4,
	LF_CONCEALMENT_BLENDING_TRUE = 8,
	LF_CONCEALMENT_SHADE_NORMAL = 16,
	LF_CONCEALMENT_SHADE_TRUE = 32
} LfConcealment;

GType lf_concealment_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CONCEALMENT (lf_concealment_get_type())

/**
 * LfEffectModifier:
 * @LF_EFFECT_MODIFIER_MAX_MAGICKA: added to the maximum magicka
 * @LF_EFFECT_MODIFIER_MAX_HEALTH_LIMITER: caps the maximum health (0 none)
 * @LF_EFFECT_MODIFIER_WEIGHT_ALLOWANCE: percent added to the carrying
 *   capacity
 * @LF_EFFECT_MODIFIER_INCREASED_ARMOR: armor value bonus
 * @LF_EFFECT_MODIFIER_DECREASED_ARMOR: armor value malus
 * @LF_EFFECT_MODIFIER_CHANCE_TO_HIT: to-hit bonus
 *
 * Integer modifiers constant effects accumulate every tick (DFU
 * `DaggerfallEntity` MaxMagickaModifier, MaxHealthLimiter,
 * IncreasedWeightAllowanceMultiplier, Increased/DecreasedArmorValueModifier,
 * ChanceToHitModifier).
 */
typedef enum {
	LF_EFFECT_MODIFIER_MAX_MAGICKA,
	LF_EFFECT_MODIFIER_MAX_HEALTH_LIMITER,
	LF_EFFECT_MODIFIER_WEIGHT_ALLOWANCE,
	LF_EFFECT_MODIFIER_INCREASED_ARMOR,
	LF_EFFECT_MODIFIER_DECREASED_ARMOR,
	LF_EFFECT_MODIFIER_CHANCE_TO_HIT
} LfEffectModifier;

GType lf_effect_modifier_get_type(void) G_GNUC_CONST;
#define LF_TYPE_EFFECT_MODIFIER (lf_effect_modifier_get_type())

/**
 * LfDisease:
 * @LF_DISEASE_NONE: no disease
 * @LF_DISEASE_WITCHES_POX: Witches' Pox
 * @LF_DISEASE_PLAGUE: Plague
 * @LF_DISEASE_YELLOW_FEVER: Yellow Fever
 * @LF_DISEASE_STOMACH_ROT: Stomach Rot
 * @LF_DISEASE_CONSUMPTION: Consumption
 * @LF_DISEASE_BRAIN_FEVER: Brain Fever
 * @LF_DISEASE_SWAMP_ROT: Swamp Rot
 * @LF_DISEASE_CALIRONS_CURSE: Caliron's Curse
 * @LF_DISEASE_CHOLERA: Cholera
 * @LF_DISEASE_LEPROSY: Leprosy
 * @LF_DISEASE_WOUND_ROT: Wound Rot
 * @LF_DISEASE_RED_DEATH: Red Death
 * @LF_DISEASE_BLOOD_ROT: Blood Rot
 * @LF_DISEASE_TYPHOID_FEVER: Typhoid Fever
 * @LF_DISEASE_DEMENTIA: Dementia
 * @LF_DISEASE_CHRONDIASIS: Chrondiasis
 * @LF_DISEASE_WIZARD_FEVER: Wizard Fever
 *
 * The classic diseases (DFU `Diseases`, the numbers enemies' disease
 * lists use).  The effect key of each is "Disease-<DFU name>"
 * (lf_disease_get_effect_key()).
 */
typedef enum {
	LF_DISEASE_NONE = -1,
	LF_DISEASE_WITCHES_POX = 0,
	LF_DISEASE_PLAGUE = 1,
	LF_DISEASE_YELLOW_FEVER = 2,
	LF_DISEASE_STOMACH_ROT = 3,
	LF_DISEASE_CONSUMPTION = 4,
	LF_DISEASE_BRAIN_FEVER = 5,
	LF_DISEASE_SWAMP_ROT = 6,
	LF_DISEASE_CALIRONS_CURSE = 7,
	LF_DISEASE_CHOLERA = 8,
	LF_DISEASE_LEPROSY = 9,
	LF_DISEASE_WOUND_ROT = 10,
	LF_DISEASE_RED_DEATH = 11,
	LF_DISEASE_BLOOD_ROT = 12,
	LF_DISEASE_TYPHOID_FEVER = 13,
	LF_DISEASE_DEMENTIA = 14,
	LF_DISEASE_CHRONDIASIS = 15,
	LF_DISEASE_WIZARD_FEVER = 16
} LfDisease;

GType lf_disease_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DISEASE (lf_disease_get_type())

/**
 * LfPoison:
 * @LF_POISON_NONE: no poison
 * @LF_POISON_NUX_VOMICA: Nux Vomica
 * @LF_POISON_ARSENIC: Arsenic
 * @LF_POISON_MOONSEED: Moonseed
 * @LF_POISON_DROTHWEED: Drothweed
 * @LF_POISON_SOMNALIUS: Somnalius
 * @LF_POISON_PYRRHIC_ACID: Pyrrhic Acid
 * @LF_POISON_MAGEBANE: Magebane
 * @LF_POISON_THYRWORT: Thyrwort
 * @LF_POISON_INDULCET: Indulcet
 * @LF_POISON_SURSUM: Sursum
 * @LF_POISON_QUAESTO_VIL: Quaesto Vil
 * @LF_POISON_AEGROTAT: Aegrotat
 *
 * The classic poisons (DFU `Poisons`; the numbers are the poison item
 * template indices 128 .. 139).  The effect key of each is
 * "Poison-<DFU name>" (lf_poison_get_effect_key()).
 */
typedef enum {
	LF_POISON_NONE = -1,
	LF_POISON_NUX_VOMICA = 128,
	LF_POISON_ARSENIC = 129,
	LF_POISON_MOONSEED = 130,
	LF_POISON_DROTHWEED = 131,
	LF_POISON_SOMNALIUS = 132,
	LF_POISON_PYRRHIC_ACID = 133,
	LF_POISON_MAGEBANE = 134,
	LF_POISON_THYRWORT = 135,
	LF_POISON_INDULCET = 136,
	LF_POISON_SURSUM = 137,
	LF_POISON_QUAESTO_VIL = 138,
	LF_POISON_AEGROTAT = 139
} LfPoison;

GType lf_poison_get_type(void) G_GNUC_CONST;
#define LF_TYPE_POISON (lf_poison_get_type())

/**
 * LfLycanthropy:
 * @LF_LYCANTHROPY_NONE: not a lycanthrope
 * @LF_LYCANTHROPY_WEREWOLF: werewolf
 * @LF_LYCANTHROPY_WEREBOAR: wereboar
 *
 * Lycanthropy kinds (DFU `LycanthropyTypes`).
 */
typedef enum {
	LF_LYCANTHROPY_NONE,
	LF_LYCANTHROPY_WEREWOLF,
	LF_LYCANTHROPY_WEREBOAR
} LfLycanthropy;

GType lf_lycanthropy_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LYCANTHROPY (lf_lycanthropy_get_type())

/**
 * LfEnchantmentType:
 * @LF_ENCHANTMENT_TYPE_NONE: no enchantment
 * @LF_ENCHANTMENT_TYPE_CAST_WHEN_USED: casts a spell when used
 * @LF_ENCHANTMENT_TYPE_CAST_WHEN_HELD: casts a spell while equipped
 * @LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES: casts a spell on a hit
 * @LF_ENCHANTMENT_TYPE_EXTRA_SPELL_PTS: extra spell points
 * @LF_ENCHANTMENT_TYPE_POTENT_VS: more damage against a kind of enemy
 * @LF_ENCHANTMENT_TYPE_REGENS_HEALTH: regenerates health
 * @LF_ENCHANTMENT_TYPE_VAMPIRIC_EFFECT: vampiric effect
 * @LF_ENCHANTMENT_TYPE_INCREASED_WEIGHT_ALLOWANCE: carries more
 * @LF_ENCHANTMENT_TYPE_REPAIRS_OBJECTS: repairs items
 * @LF_ENCHANTMENT_TYPE_ABSORBS_SPELLS: absorbs spells
 * @LF_ENCHANTMENT_TYPE_ENHANCES_SKILL: raises a skill
 * @LF_ENCHANTMENT_TYPE_FEATHER_WEIGHT: weighs nothing
 * @LF_ENCHANTMENT_TYPE_STRENGTHENS_ARMOR: better armor
 * @LF_ENCHANTMENT_TYPE_IMPROVES_TALENTS: improves talents
 * @LF_ENCHANTMENT_TYPE_GOOD_REP_WITH: better reputation with a group
 * @LF_ENCHANTMENT_TYPE_SOUL_BOUND: holds a trapped soul
 * @LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES: deteriorates
 * @LF_ENCHANTMENT_TYPE_USER_TAKES_DAMAGE: hurts its user
 * @LF_ENCHANTMENT_TYPE_VISION_PROBLEMS: vision problems
 * @LF_ENCHANTMENT_TYPE_WALKING_PROBLEMS: walking problems
 * @LF_ENCHANTMENT_TYPE_LOW_DAMAGE_VS: less damage against a kind of enemy
 * @LF_ENCHANTMENT_TYPE_HEALTH_LEECH: drains health
 * @LF_ENCHANTMENT_TYPE_BAD_REACTIONS_FROM: bad reactions from a group
 * @LF_ENCHANTMENT_TYPE_EXTRA_WEIGHT: extra weight
 * @LF_ENCHANTMENT_TYPE_WEAKENS_ARMOR: weaker armor
 * @LF_ENCHANTMENT_TYPE_BAD_REP_WITH: worse reputation with a group
 * @LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT: an artifact's own power
 *
 * Classic enchantment types (DFU `EnchantmentTypes`): the type numbers
 * of MAGIC.DEF templates and of the enchantments items carry
 * (lf_item_get_enchantment()).
 */
typedef enum {
	LF_ENCHANTMENT_TYPE_NONE = -1,
	LF_ENCHANTMENT_TYPE_CAST_WHEN_USED = 0,
	LF_ENCHANTMENT_TYPE_CAST_WHEN_HELD = 1,
	LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES = 2,
	LF_ENCHANTMENT_TYPE_EXTRA_SPELL_PTS = 3,
	LF_ENCHANTMENT_TYPE_POTENT_VS = 4,
	LF_ENCHANTMENT_TYPE_REGENS_HEALTH = 5,
	LF_ENCHANTMENT_TYPE_VAMPIRIC_EFFECT = 6,
	LF_ENCHANTMENT_TYPE_INCREASED_WEIGHT_ALLOWANCE = 7,
	LF_ENCHANTMENT_TYPE_REPAIRS_OBJECTS = 8,
	LF_ENCHANTMENT_TYPE_ABSORBS_SPELLS = 9,
	LF_ENCHANTMENT_TYPE_ENHANCES_SKILL = 10,
	LF_ENCHANTMENT_TYPE_FEATHER_WEIGHT = 11,
	LF_ENCHANTMENT_TYPE_STRENGTHENS_ARMOR = 12,
	LF_ENCHANTMENT_TYPE_IMPROVES_TALENTS = 13,
	LF_ENCHANTMENT_TYPE_GOOD_REP_WITH = 14,
	LF_ENCHANTMENT_TYPE_SOUL_BOUND = 15,
	LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES = 16,
	LF_ENCHANTMENT_TYPE_USER_TAKES_DAMAGE = 17,
	LF_ENCHANTMENT_TYPE_VISION_PROBLEMS = 18,
	LF_ENCHANTMENT_TYPE_WALKING_PROBLEMS = 19,
	LF_ENCHANTMENT_TYPE_LOW_DAMAGE_VS = 20,
	LF_ENCHANTMENT_TYPE_HEALTH_LEECH = 21,
	LF_ENCHANTMENT_TYPE_BAD_REACTIONS_FROM = 22,
	LF_ENCHANTMENT_TYPE_EXTRA_WEIGHT = 23,
	LF_ENCHANTMENT_TYPE_WEAKENS_ARMOR = 24,
	LF_ENCHANTMENT_TYPE_BAD_REP_WITH = 25,
	LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT = 26
} LfEnchantmentType;

GType lf_enchantment_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ENCHANTMENT_TYPE (lf_enchantment_type_get_type())

/*
 * M6 (towns; docs/design/m6-contract.org).
 */

/**
 * LfFactionType:
 * @LF_FACTION_TYPE_NONE: no type
 * @LF_FACTION_TYPE_DAEDRA: a Daedra prince
 * @LF_FACTION_TYPE_GOD: a god (temples follow one)
 * @LF_FACTION_TYPE_GROUP: a group (guilds, orders, the Dark Brotherhood)
 * @LF_FACTION_TYPE_SUBGROUP: a subgroup of a group
 * @LF_FACTION_TYPE_INDIVIDUAL: an individual (rulers, quest givers)
 * @LF_FACTION_TYPE_OFFICIAL: an official
 * @LF_FACTION_TYPE_VAMPIRE_CLAN: a vampire clan
 * @LF_FACTION_TYPE_PROVINCE: a province or region
 * @LF_FACTION_TYPE_WITCHES_COVEN: a witches coven
 * @LF_FACTION_TYPE_TEMPLE: a temple
 * @LF_FACTION_TYPE_KNIGHTLY_GUARD: a knightly order or guard
 * @LF_FACTION_TYPE_MAGIC_USER: magic users
 * @LF_FACTION_TYPE_GENERIC: a generic group
 * @LF_FACTION_TYPE_THIEVES: thieves
 * @LF_FACTION_TYPE_COURTS: a court
 * @LF_FACTION_TYPE_PEOPLE: the people of a region
 *
 * The type field of a FACTION.TXT faction (Daggerfall Unity's
 * `FactionFile.FactionTypes`).
 */
typedef enum {
	LF_FACTION_TYPE_NONE = -1,
	LF_FACTION_TYPE_DAEDRA = 0,
	LF_FACTION_TYPE_GOD = 1,
	LF_FACTION_TYPE_GROUP = 2,
	LF_FACTION_TYPE_SUBGROUP = 3,
	LF_FACTION_TYPE_INDIVIDUAL = 4,
	LF_FACTION_TYPE_OFFICIAL = 5,
	LF_FACTION_TYPE_VAMPIRE_CLAN = 6,
	LF_FACTION_TYPE_PROVINCE = 7,
	LF_FACTION_TYPE_WITCHES_COVEN = 8,
	LF_FACTION_TYPE_TEMPLE = 9,
	LF_FACTION_TYPE_KNIGHTLY_GUARD = 10,
	LF_FACTION_TYPE_MAGIC_USER = 11,
	LF_FACTION_TYPE_GENERIC = 12,
	LF_FACTION_TYPE_THIEVES = 13,
	LF_FACTION_TYPE_COURTS = 14,
	LF_FACTION_TYPE_PEOPLE = 15
} LfFactionType;

GType lf_faction_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FACTION_TYPE (lf_faction_type_get_type())

/**
 * LfGuildGroup:
 * @LF_GUILD_GROUP_NONE: no guild group
 * @LF_GUILD_GROUP_GGROUP0: unnamed group 0
 * @LF_GUILD_GROUP_GGROUP1: unnamed group 1
 * @LF_GUILD_GROUP_OBLIVION: Oblivion (Daedra)
 * @LF_GUILD_GROUP_DARK_BROTHERHOOD: the Dark Brotherhood
 * @LF_GUILD_GROUP_GENERAL_POPULACE: the general populace (the Thieves
 *   Guild when the social group is the underworld)
 * @LF_GUILD_GROUP_BARDS: bards
 * @LF_GUILD_GROUP_THE_FEY: the fey
 * @LF_GUILD_GROUP_PROSTITUTES: prostitutes
 * @LF_GUILD_GROUP_GGROUP8: unnamed group 8
 * @LF_GUILD_GROUP_KNIGHTLY_ORDER: a knightly order
 * @LF_GUILD_GROUP_MAGES_GUILD: the Mages Guild
 * @LF_GUILD_GROUP_FIGHTERS_GUILD: the Fighters Guild
 * @LF_GUILD_GROUP_GGROUP12: unnamed group 12
 * @LF_GUILD_GROUP_GGROUP13: unnamed group 13
 * @LF_GUILD_GROUP_NECROMANCERS: necromancers
 * @LF_GUILD_GROUP_REGION: a region
 * @LF_GUILD_GROUP_GGROUP16: unnamed group 16
 * @LF_GUILD_GROUP_HOLY_ORDER: a temple (holy order)
 * @LF_GUILD_GROUP_GGROUP18: unnamed group 18
 * @LF_GUILD_GROUP_GGROUP19: unnamed group 19
 * @LF_GUILD_GROUP_GGROUP20: unnamed group 20
 * @LF_GUILD_GROUP_GGROUP21: unnamed group 21
 * @LF_GUILD_GROUP_WITCHES: witches
 * @LF_GUILD_GROUP_VAMPIRES: vampires
 * @LF_GUILD_GROUP_ORSINIUM: Orsinium
 *
 * The ggroup field of a FACTION.TXT faction (Daggerfall Unity's
 * `FactionFile.GuildGroups`); it decides which guild a faction's NPCs
 * and halls belong to.
 */
typedef enum {
	LF_GUILD_GROUP_NONE = -1,
	LF_GUILD_GROUP_GGROUP0 = 0,
	LF_GUILD_GROUP_GGROUP1 = 1,
	LF_GUILD_GROUP_OBLIVION = 2,
	LF_GUILD_GROUP_DARK_BROTHERHOOD = 3,
	LF_GUILD_GROUP_GENERAL_POPULACE = 4,
	LF_GUILD_GROUP_BARDS = 5,
	LF_GUILD_GROUP_THE_FEY = 6,
	LF_GUILD_GROUP_PROSTITUTES = 7,
	LF_GUILD_GROUP_GGROUP8 = 8,
	LF_GUILD_GROUP_KNIGHTLY_ORDER = 9,
	LF_GUILD_GROUP_MAGES_GUILD = 10,
	LF_GUILD_GROUP_FIGHTERS_GUILD = 11,
	LF_GUILD_GROUP_GGROUP12 = 12,
	LF_GUILD_GROUP_GGROUP13 = 13,
	LF_GUILD_GROUP_NECROMANCERS = 14,
	LF_GUILD_GROUP_REGION = 15,
	LF_GUILD_GROUP_GGROUP16 = 16,
	LF_GUILD_GROUP_HOLY_ORDER = 17,
	LF_GUILD_GROUP_GGROUP18 = 18,
	LF_GUILD_GROUP_GGROUP19 = 19,
	LF_GUILD_GROUP_GGROUP20 = 20,
	LF_GUILD_GROUP_GGROUP21 = 21,
	LF_GUILD_GROUP_WITCHES = 22,
	LF_GUILD_GROUP_VAMPIRES = 23,
	LF_GUILD_GROUP_ORSINIUM = 24
} LfGuildGroup;

GType lf_guild_group_get_type(void) G_GNUC_CONST;
#define LF_TYPE_GUILD_GROUP (lf_guild_group_get_type())

/**
 * LfGuildKind:
 * @LF_GUILD_KIND_NONE: not a joinable guild
 * @LF_GUILD_KIND_FIGHTERS_GUILD: the Fighters Guild
 * @LF_GUILD_KIND_MAGES_GUILD: the Mages Guild
 * @LF_GUILD_KIND_THIEVES_GUILD: the Thieves Guild
 * @LF_GUILD_KIND_DARK_BROTHERHOOD: the Dark Brotherhood
 * @LF_GUILD_KIND_TEMPLE: one of the eight temples (holy orders)
 * @LF_GUILD_KIND_KNIGHTLY_ORDER: one of the knightly orders
 * @LF_GUILD_KIND_WITCHES_COVEN: a witches coven (services only)
 *
 * The guild implementations of Daggerfall Unity's `Game/Guilds`
 * (FightersGuild, MagesGuild, ThievesGuild, DarkBrotherhood, Temple,
 * KnightlyOrder; witches covens are a non-member guild).
 */
typedef enum {
	LF_GUILD_KIND_NONE,
	LF_GUILD_KIND_FIGHTERS_GUILD,
	LF_GUILD_KIND_MAGES_GUILD,
	LF_GUILD_KIND_THIEVES_GUILD,
	LF_GUILD_KIND_DARK_BROTHERHOOD,
	LF_GUILD_KIND_TEMPLE,
	LF_GUILD_KIND_KNIGHTLY_ORDER,
	LF_GUILD_KIND_WITCHES_COVEN
} LfGuildKind;

GType lf_guild_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_GUILD_KIND (lf_guild_kind_get_type())

/**
 * LfGuildService:
 * @LF_GUILD_SERVICE_TRAINING: skill training for gold
 * @LF_GUILD_SERVICE_QUESTS: the guild's quests
 * @LF_GUILD_SERVICE_REPAIR: item repair
 * @LF_GUILD_SERVICE_IDENTIFY: identifying magic items
 * @LF_GUILD_SERVICE_DONATE: a donation (temples)
 * @LF_GUILD_SERVICE_CURE_DISEASE: curing diseases (temples)
 * @LF_GUILD_SERVICE_BUY_POTIONS: buying potions
 * @LF_GUILD_SERVICE_MAKE_POTIONS: the potion maker
 * @LF_GUILD_SERVICE_BUY_SPELLS: buying spells (temples, orders)
 * @LF_GUILD_SERVICE_BUY_SPELLS_MAGES: buying spells in the Mages Guild
 * @LF_GUILD_SERVICE_MAKE_SPELLS: the spellmaker
 * @LF_GUILD_SERVICE_BUY_MAGIC_ITEMS: buying magic items
 * @LF_GUILD_SERVICE_MAKE_MAGIC_ITEMS: the item maker
 * @LF_GUILD_SERVICE_SELL_MAGIC_ITEMS: selling magic items
 * @LF_GUILD_SERVICE_TELEPORT: the Mages Guild teleport service
 * @LF_GUILD_SERVICE_DAEDRA_SUMMONING: summoning a Daedra prince
 * @LF_GUILD_SERVICE_SPYMASTER: the Thieves Guild spymaster
 * @LF_GUILD_SERVICE_BUY_SOULGEMS: buying soul gems
 * @LF_GUILD_SERVICE_RECEIVE_ARMOR: a knightly order's armor
 * @LF_GUILD_SERVICE_RECEIVE_HOUSE: a knightly order's house
 *
 * A service a guild NPC offers (Daggerfall Unity's
 * `Guilds.GuildServices`).
 */
typedef enum {
	LF_GUILD_SERVICE_TRAINING,
	LF_GUILD_SERVICE_QUESTS,
	LF_GUILD_SERVICE_REPAIR,
	LF_GUILD_SERVICE_IDENTIFY,
	LF_GUILD_SERVICE_DONATE,
	LF_GUILD_SERVICE_CURE_DISEASE,
	LF_GUILD_SERVICE_BUY_POTIONS,
	LF_GUILD_SERVICE_MAKE_POTIONS,
	LF_GUILD_SERVICE_BUY_SPELLS,
	LF_GUILD_SERVICE_BUY_SPELLS_MAGES,
	LF_GUILD_SERVICE_MAKE_SPELLS,
	LF_GUILD_SERVICE_BUY_MAGIC_ITEMS,
	LF_GUILD_SERVICE_MAKE_MAGIC_ITEMS,
	LF_GUILD_SERVICE_SELL_MAGIC_ITEMS,
	LF_GUILD_SERVICE_TELEPORT,
	LF_GUILD_SERVICE_DAEDRA_SUMMONING,
	LF_GUILD_SERVICE_SPYMASTER,
	LF_GUILD_SERVICE_BUY_SOULGEMS,
	LF_GUILD_SERVICE_RECEIVE_ARMOR,
	LF_GUILD_SERVICE_RECEIVE_HOUSE
} LfGuildService;

GType lf_guild_service_get_type(void) G_GNUC_CONST;
#define LF_TYPE_GUILD_SERVICE (lf_guild_service_get_type())

/**
 * LfNpcKind:
 * @LF_NPC_KIND_STATIC: a static person placed by an RMB block or an
 *   interior (shopkeepers, guild members, nobles, quest givers)
 * @LF_NPC_KIND_MOBILE: a townsperson walking the city navigation grid
 * @LF_NPC_KIND_GUARD: a city guard (spawned for crimes)
 *
 * What kind of person an #LfNpc is.
 */
typedef enum {
	LF_NPC_KIND_STATIC,
	LF_NPC_KIND_MOBILE,
	LF_NPC_KIND_GUARD
} LfNpcKind;

GType lf_npc_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NPC_KIND (lf_npc_kind_get_type())

/**
 * LfNpcService:
 * @LF_NPC_SERVICE_TALK: a conversation (the talk window)
 * @LF_NPC_SERVICE_MERCHANT: a shopkeeper's services (buy, sell, repair,
 *   identify, talk)
 * @LF_NPC_SERVICE_GUILD: a guild, temple or order member's services
 * @LF_NPC_SERVICE_BANK: a banker (the banking window)
 * @LF_NPC_SERVICE_TAVERN: an innkeeper (rooms, drinks, talk)
 * @LF_NPC_SERVICE_NONE: nothing (a guard, a dead or busy person)
 *
 * What clicking a person offers by default (Daggerfall Unity's
 * StaticNPC / PlayerActivate service dispatch); a consumed
 * %LF_HOOK_NPC_CLICKED (a quest person, a mod) replaces it.
 */
typedef enum {
	LF_NPC_SERVICE_TALK,
	LF_NPC_SERVICE_MERCHANT,
	LF_NPC_SERVICE_GUILD,
	LF_NPC_SERVICE_BANK,
	LF_NPC_SERVICE_TAVERN,
	LF_NPC_SERVICE_NONE
} LfNpcService;

GType lf_npc_service_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NPC_SERVICE (lf_npc_service_get_type())

/**
 * LfTalkTone:
 * @LF_TALK_TONE_POLITE: polite
 * @LF_TALK_TONE_NORMAL: normal
 * @LF_TALK_TONE_BLUNT: blunt
 *
 * The tone the player asks in (Daggerfall Unity's
 * `DaggerfallTalkWindow.TalkTone`); it shifts the reaction roll.
 */
typedef enum {
	LF_TALK_TONE_POLITE,
	LF_TALK_TONE_NORMAL,
	LF_TALK_TONE_BLUNT
} LfTalkTone;

GType lf_talk_tone_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TALK_TONE (lf_talk_tone_get_type())

/**
 * LfTalkQuestion:
 * @LF_TALK_QUESTION_NONE: not a question (a group or navigation entry)
 * @LF_TALK_QUESTION_NEWS: "any news?" (rumours)
 * @LF_TALK_QUESTION_WHERE_AM_I: "where am I?"
 * @LF_TALK_QUESTION_ORGANIZATION: "tell me about" an organization
 * @LF_TALK_QUESTION_WORK: "where is" work
 * @LF_TALK_QUESTION_LOCAL_BUILDING: "where is" a building of the town
 * @LF_TALK_QUESTION_REGIONAL: "where is" a location of the region
 * @LF_TALK_QUESTION_PERSON: "where is" a person
 * @LF_TALK_QUESTION_THING: "where is" a thing (not used by classic)
 * @LF_TALK_QUESTION_QUEST_LOCATION: "tell me about" a quest place
 * @LF_TALK_QUESTION_QUEST_PERSON: "tell me about" a quest person
 * @LF_TALK_QUESTION_QUEST_ITEM: "tell me about" a quest item
 *
 * The question of a talk topic (Daggerfall Unity's
 * `TalkManager.QuestionType`).
 */
typedef enum {
	LF_TALK_QUESTION_NONE,
	LF_TALK_QUESTION_NEWS,
	LF_TALK_QUESTION_WHERE_AM_I,
	LF_TALK_QUESTION_ORGANIZATION,
	LF_TALK_QUESTION_WORK,
	LF_TALK_QUESTION_LOCAL_BUILDING,
	LF_TALK_QUESTION_REGIONAL,
	LF_TALK_QUESTION_PERSON,
	LF_TALK_QUESTION_THING,
	LF_TALK_QUESTION_QUEST_LOCATION,
	LF_TALK_QUESTION_QUEST_PERSON,
	LF_TALK_QUESTION_QUEST_ITEM
} LfTalkQuestion;

GType lf_talk_question_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TALK_QUESTION (lf_talk_question_get_type())

/**
 * LfTradeMode:
 * @LF_TRADE_MODE_SELL: the player sells to a shop
 * @LF_TRADE_MODE_BUY: the player buys the shop's stock
 * @LF_TRADE_MODE_REPAIR: the shop repairs the player's items
 * @LF_TRADE_MODE_IDENTIFY: the shop identifies magic items
 * @LF_TRADE_MODE_SELL_MAGIC: the player sells magic items to a guild
 *
 * What a trade window does (Daggerfall Unity's
 * `DaggerfallTradeWindow.WindowModes` without Inventory).
 */
typedef enum {
	LF_TRADE_MODE_SELL,
	LF_TRADE_MODE_BUY,
	LF_TRADE_MODE_REPAIR,
	LF_TRADE_MODE_IDENTIFY,
	LF_TRADE_MODE_SELL_MAGIC
} LfTradeMode;

GType lf_trade_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TRADE_MODE (lf_trade_mode_get_type())

/**
 * LfShopQualityPresentation:
 * @LF_SHOP_QUALITY_PRESENTATION_POPUP: a message box on entering, as
 *   classic Daggerfall
 * @LF_SHOP_QUALITY_PRESENTATION_HUD: a HUD line for
 *   `ui.shop-quality-hud-delay` seconds
 * @LF_SHOP_QUALITY_PRESENTATION_NONE: nothing
 *
 * How entering a shop tells its quality (`ui.shop-quality`, Daggerfall
 * Unity's ShopQualityPresentation).
 */
typedef enum {
	LF_SHOP_QUALITY_PRESENTATION_POPUP,
	LF_SHOP_QUALITY_PRESENTATION_HUD,
	LF_SHOP_QUALITY_PRESENTATION_NONE
} LfShopQualityPresentation;

GType lf_shop_quality_presentation_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SHOP_QUALITY_PRESENTATION (lf_shop_quality_presentation_get_type())

/**
 * LfBankTransaction:
 * @LF_BANK_TRANSACTION_DEPOSIT_GOLD: deposit gold
 * @LF_BANK_TRANSACTION_WITHDRAW_GOLD: withdraw gold
 * @LF_BANK_TRANSACTION_DEPOSIT_LOC: deposit a letter of credit
 * @LF_BANK_TRANSACTION_WITHDRAW_LOC: withdraw as a letter of credit
 * @LF_BANK_TRANSACTION_LOAN: take a loan
 * @LF_BANK_TRANSACTION_REPAY_LOAN: repay a loan
 * @LF_BANK_TRANSACTION_BUY_HOUSE: buy a house of the region
 * @LF_BANK_TRANSACTION_SELL_HOUSE: sell the region's house
 * @LF_BANK_TRANSACTION_BUY_SHIP: buy a ship
 * @LF_BANK_TRANSACTION_SELL_SHIP: sell the ship
 *
 * A banking window transaction (Daggerfall Unity's
 * `DaggerfallBankManager.TransactionType`).
 */
typedef enum {
	LF_BANK_TRANSACTION_DEPOSIT_GOLD,
	LF_BANK_TRANSACTION_WITHDRAW_GOLD,
	LF_BANK_TRANSACTION_DEPOSIT_LOC,
	LF_BANK_TRANSACTION_WITHDRAW_LOC,
	LF_BANK_TRANSACTION_LOAN,
	LF_BANK_TRANSACTION_REPAY_LOAN,
	LF_BANK_TRANSACTION_BUY_HOUSE,
	LF_BANK_TRANSACTION_SELL_HOUSE,
	LF_BANK_TRANSACTION_BUY_SHIP,
	LF_BANK_TRANSACTION_SELL_SHIP
} LfBankTransaction;

GType lf_bank_transaction_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BANK_TRANSACTION (lf_bank_transaction_get_type())

/**
 * LfCrime:
 * @LF_CRIME_NONE: no crime
 * @LF_CRIME_ATTEMPTED_BREAKING_AND_ENTERING: a failed lock pick on a
 *   building door
 * @LF_CRIME_TRESPASSING: being in a closed building
 * @LF_CRIME_BREAKING_AND_ENTERING: entering by a picked lock
 * @LF_CRIME_ASSAULT: attacking a person or guard
 * @LF_CRIME_MURDER: killing a person or guard
 * @LF_CRIME_TAX_EVASION: tax evasion (quests)
 * @LF_CRIME_CRIMINAL_CONSPIRACY: criminal conspiracy (quests)
 * @LF_CRIME_VAGRANCY: resting in town where it is illegal
 * @LF_CRIME_SMUGGLING: smuggling (quests)
 * @LF_CRIME_PIRACY: piracy (quests)
 * @LF_CRIME_HIGH_TREASON: high treason (quests)
 * @LF_CRIME_PICKPOCKETING: pickpocketing
 * @LF_CRIME_THEFT: theft from a shop or house
 * @LF_CRIME_TREASON: treason (quests)
 * @LF_CRIME_LOAN_DEFAULT: an unpaid bank loan
 *
 * Daggerfall Unity's `PlayerEntity.Crimes` (the values are classic's).
 */
typedef enum {
	LF_CRIME_NONE = 0,
	LF_CRIME_ATTEMPTED_BREAKING_AND_ENTERING = 1,
	LF_CRIME_TRESPASSING = 2,
	LF_CRIME_BREAKING_AND_ENTERING = 3,
	LF_CRIME_ASSAULT = 4,
	LF_CRIME_MURDER = 5,
	LF_CRIME_TAX_EVASION = 6,
	LF_CRIME_CRIMINAL_CONSPIRACY = 7,
	LF_CRIME_VAGRANCY = 8,
	LF_CRIME_SMUGGLING = 9,
	LF_CRIME_PIRACY = 10,
	LF_CRIME_HIGH_TREASON = 11,
	LF_CRIME_PICKPOCKETING = 12,
	LF_CRIME_THEFT = 13,
	LF_CRIME_TREASON = 14,
	LF_CRIME_LOAN_DEFAULT = 15
} LfCrime;

GType lf_crime_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CRIME (lf_crime_get_type())

/**
 * LfPunishment:
 * @LF_PUNISHMENT_NONE: acquitted or released
 * @LF_PUNISHMENT_FINE: a fine
 * @LF_PUNISHMENT_PRISON: days in prison
 * @LF_PUNISHMENT_BANISHMENT: banishment from the region
 * @LF_PUNISHMENT_EXECUTION: execution (the game ends)
 *
 * The sentence of the court window (Daggerfall Unity's
 * `DaggerfallCourtWindow`).
 */
typedef enum {
	LF_PUNISHMENT_NONE,
	LF_PUNISHMENT_FINE,
	LF_PUNISHMENT_PRISON,
	LF_PUNISHMENT_BANISHMENT,
	LF_PUNISHMENT_EXECUTION
} LfPunishment;

GType lf_punishment_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PUNISHMENT (lf_punishment_get_type())

/**
 * LfCourtPlea:
 * @LF_COURT_PLEA_GUILTY: plead guilty (a lighter sentence)
 * @LF_COURT_PLEA_NOT_GUILTY_DEBATE: plead not guilty and argue
 *   (Etiquette / Streetwise check)
 * @LF_COURT_PLEA_NOT_GUILTY_BRIBE: plead not guilty and bribe the judge
 *   (Mercantile check, gold)
 *
 * What the player says in court.
 */
typedef enum {
	LF_COURT_PLEA_GUILTY,
	LF_COURT_PLEA_NOT_GUILTY_DEBATE,
	LF_COURT_PLEA_NOT_GUILTY_BRIBE
} LfCourtPlea;

GType lf_court_plea_get_type(void) G_GNUC_CONST;
#define LF_TYPE_COURT_PLEA (lf_court_plea_get_type())

/**
 * LF_REPUTATION_MIN:
 *
 * The lowest reputation with a faction or legal reputation of a region
 * (Daggerfall Unity clamps both to -100 .. 100).
 */
#define LF_REPUTATION_MIN (-100)

/**
 * LF_REPUTATION_MAX:
 *
 * The highest reputation with a faction or legal reputation.
 */
#define LF_REPUTATION_MAX (100)

/**
 * LF_REGION_COUNT:
 *
 * Number of regions of the world map (Daggerfall's 62 region slots).
 */
#define LF_REGION_COUNT (62)

/**
 * LF_GUILD_RANK_COUNT:
 *
 * Ranks of a guild, 0 (the lowest) .. 9 (Daggerfall Unity's
 * `Guild.rankReqReputation` table).
 */
#define LF_GUILD_RANK_COUNT (10)

/**
 * LF_BODY_PART_COUNT:
 *
 * Number of #LfBodyPart values.
 */
#define LF_BODY_PART_COUNT (7)

/**
 * LF_ATTRIBUTE_COUNT:
 *
 * Number of #LfAttribute values.
 */
#define LF_ATTRIBUTE_COUNT (8)

/**
 * LF_SKILL_COUNT:
 *
 * Number of skills (%LF_SKILL_MEDICAL .. %LF_SKILL_CRITICAL_STRIKE).
 */
#define LF_SKILL_COUNT (35)

/**
 * LF_RESISTANCE_COUNT:
 *
 * Number of #LfResistance values.
 */
#define LF_RESISTANCE_COUNT (7)

/**
 * LF_PROFICIENCY_GROUP_COUNT:
 *
 * Number of #LfProficiencyGroup values.
 */
#define LF_PROFICIENCY_GROUP_COUNT (6)

/**
 * LF_EQUIP_SLOT_COUNT:
 *
 * Number of equipment slots (%LF_EQUIP_SLOT_AMULET0 .. %LF_EQUIP_SLOT_FEET).
 */
#define LF_EQUIP_SLOT_COUNT (27)

/**
 * LF_RESIST_ELEMENT_COUNT:
 *
 * Number of #LfResistElement values.
 */
#define LF_RESIST_ELEMENT_COUNT (5)

/**
 * LF_EFFECT_MODIFIER_COUNT:
 *
 * Number of #LfEffectModifier values.
 */
#define LF_EFFECT_MODIFIER_COUNT (6)

/* --- M7: main quest, endings, cinematics (M7 contract) --- */

/**
 * LfEnding:
 * @LF_ENDING_NONE: no ending (the main quest is not finished)
 * @LF_ENDING_DAGGERFALL: the Mantella went to Daggerfall (Gothryd)
 * @LF_ENDING_SENTINEL: to Sentinel (Akorithi)
 * @LF_ENDING_WAYREST: to Wayrest (Eadwyre)
 * @LF_ENDING_ORSINIUM: to Orsinium (Gortwog)
 * @LF_ENDING_KING_OF_WORMS: to the King of Worms
 * @LF_ENDING_UNDERKING: to the Underking
 * @LF_ENDING_BLADES: to the Blades for the Emperor (Brisienna)
 *
 * The seven endings of the main quest: whom the player gave the
 * Mantella (the Numidium).  Each ending is one global quest variable the
 * final quest sets (DFU Quests-GlobalVars.txt: 11, 17, 13, 14, 12, 16,
 * 18; lf_ending_get_global_var()) and one ending cinematic, which the
 * main quest reads from the user's quest data.  Values are append-only.
 */
typedef enum {
	LF_ENDING_NONE,
	LF_ENDING_DAGGERFALL,
	LF_ENDING_SENTINEL,
	LF_ENDING_WAYREST,
	LF_ENDING_ORSINIUM,
	LF_ENDING_KING_OF_WORMS,
	LF_ENDING_UNDERKING,
	LF_ENDING_BLADES
} LfEnding;

GType lf_ending_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ENDING (lf_ending_get_type())

/**
 * LF_ENDING_COUNT:
 *
 * The number of real endings (%LF_ENDING_NONE excluded).
 */
#define LF_ENDING_COUNT (7)

/**
 * LfCinematicReason:
 * @LF_CINEMATIC_REASON_SCRIPT: a script or mod asked for it
 * @LF_CINEMATIC_REASON_QUEST: a quest's "play video" action
 * @LF_CINEMATIC_REASON_CURSE: a curse's dream or transformation (the
 *   special lane's #LfCurses::video-requested)
 * @LF_CINEMATIC_REASON_ENDING: the main quest's ending
 * @LF_CINEMATIC_REASON_INTRO: the new game's intro (the front end plays
 *   the launch intro itself; this is for a scripted replay)
 *
 * Why an #LfCinematics request was made (the `reason` field of
 * %LF_HOOK_QUEST_VIDEO).  Values are append-only.
 */
typedef enum {
	LF_CINEMATIC_REASON_SCRIPT,
	LF_CINEMATIC_REASON_QUEST,
	LF_CINEMATIC_REASON_CURSE,
	LF_CINEMATIC_REASON_ENDING,
	LF_CINEMATIC_REASON_INTRO
} LfCinematicReason;

GType lf_cinematic_reason_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CINEMATIC_REASON (lf_cinematic_reason_get_type())

/**
 * LfAfterEnding:
 * @LF_AFTER_ENDING_CONTINUE: the game goes on after the ending
 *   cinematic (Daggerfall Unity)
 * @LF_AFTER_ENDING_CREDITS: the credits window, then the game goes on
 * @LF_AFTER_ENDING_TITLE: back to the title menu (classic Daggerfall
 *   ends the program)
 *
 * What follows an ending (`quests.after-ending`).
 */
typedef enum {
	LF_AFTER_ENDING_CONTINUE,
	LF_AFTER_ENDING_CREDITS,
	LF_AFTER_ENDING_TITLE
} LfAfterEnding;

GType lf_after_ending_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AFTER_ENDING (lf_after_ending_get_type())

/**
 * LfQuestGuidanceTier:
 * @LF_QUEST_GUIDANCE_TIER_JOURNAL: classic: the journal's words only; no
 *   markers, no waypoint, no beacon
 * @LF_QUEST_GUIDANCE_TIER_TOWN: the town or dungeon of a target is
 *   marked (travel map, compass, waypoint to the place), never the
 *   building or the spot inside
 * @LF_QUEST_GUIDANCE_TIER_EXACT: the door, the room, the person: the
 *   waypoint leads through doors and dungeon levels to the target
 *
 * How much the quest guidance shows (`quests.guidance`, U8.2).
 */
typedef enum {
	LF_QUEST_GUIDANCE_TIER_JOURNAL,
	LF_QUEST_GUIDANCE_TIER_TOWN,
	LF_QUEST_GUIDANCE_TIER_EXACT
} LfQuestGuidanceTier;

GType lf_quest_guidance_tier_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_GUIDANCE_TIER (lf_quest_guidance_tier_get_type())

/**
 * LfActionSlotKind:
 * @LF_ACTION_SLOT_KIND_SPELL: a spell of the spellbook, by name
 * @LF_ACTION_SLOT_KIND_ITEM: a carried item, by its stable id (a potion is
 *   drunk, a magic item's power used, a wearable put on or off)
 * @LF_ACTION_SLOT_KIND_EQUIPMENT_SET: a named equipment set, put on
 * @LF_ACTION_SLOT_KIND_MACRO: a macro, by its id
 * @LF_ACTION_SLOT_KIND_ACTION: an input action ("jump", "rest"), done as
 *   if its key was pressed
 *
 * What an action bar slot holds (U8.3).  The nicks are the
 * #LrgActionSlot kinds, the save's and the scripts' names.
 */
typedef enum {
	LF_ACTION_SLOT_KIND_SPELL,
	LF_ACTION_SLOT_KIND_ITEM,
	LF_ACTION_SLOT_KIND_EQUIPMENT_SET,
	LF_ACTION_SLOT_KIND_MACRO,
	LF_ACTION_SLOT_KIND_ACTION
} LfActionSlotKind;

GType lf_action_slot_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTION_SLOT_KIND (lf_action_slot_kind_get_type())

/**
 * LfUserMacroScope:
 * @LF_USER_MACRO_SCOPE_CHARACTER: saved with the character (save section
 *   "macros")
 * @LF_USER_MACRO_SCOPE_ACCOUNT: shared by every character, kept in the
 *   configuration directory (`macros.yaml`)
 *
 * Where a macro is kept (U8.3).
 */
typedef enum {
	LF_USER_MACRO_SCOPE_CHARACTER,
	LF_USER_MACRO_SCOPE_ACCOUNT
} LfUserMacroScope;

GType lf_user_macro_scope_get_type(void) G_GNUC_CONST;
#define LF_TYPE_USER_MACRO_SCOPE (lf_user_macro_scope_get_type())

/**
 * LfZoomModifier:
 * @LF_ZOOM_MODIFIER_OFF: the mouse wheel never zooms the camera
 * @LF_ZOOM_MODIFIER_CTRL: Ctrl and the wheel zoom (the default)
 * @LF_ZOOM_MODIFIER_ALT: Alt and the wheel zoom
 * @LF_ZOOM_MODIFIER_SHIFT: Shift and the wheel zoom (except over an
 *   action bar, where Shift and the wheel turn its page)
 * @LF_ZOOM_MODIFIER_NONE: the wheel alone zooms (except while the
 *   quick-loot plaque shows, where it cycles the loot)
 *
 * Which key turns the mouse wheel into the camera zoom
 * (`controls.camera-zoom-modifier`, U8.4).
 */
typedef enum {
	LF_ZOOM_MODIFIER_OFF,
	LF_ZOOM_MODIFIER_CTRL,
	LF_ZOOM_MODIFIER_ALT,
	LF_ZOOM_MODIFIER_SHIFT,
	LF_ZOOM_MODIFIER_NONE
} LfZoomModifier;

GType lf_zoom_modifier_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ZOOM_MODIFIER (lf_zoom_modifier_get_type())

/**
 * LfWorldTooltipKind:
 * @LF_WORLD_TOOLTIP_KIND_NONE: nothing to describe
 * @LF_WORLD_TOOLTIP_KIND_PERSON: a townsperson or quest person
 * @LF_WORLD_TOOLTIP_KIND_ENEMY: a living foe (or a creature)
 * @LF_WORLD_TOOLTIP_KIND_CORPSE: a body that can be searched
 * @LF_WORLD_TOOLTIP_KIND_LOOT: a treasure pile or dropped items
 * @LF_WORLD_TOOLTIP_KIND_DOOR: an action door
 * @LF_WORLD_TOOLTIP_KIND_BUILDING: the door of a building outside
 * @LF_WORLD_TOOLTIP_KIND_EXIT: the way out of an interior or dungeon
 * @LF_WORLD_TOOLTIP_KIND_ENTRANCE: a dungeon's entrance
 * @LF_WORLD_TOOLTIP_KIND_ACTION: a lever, switch or other usable thing
 * @LF_WORLD_TOOLTIP_KIND_LADDER: a ladder
 *
 * What a world tooltip describes (#LfWorldTooltip, U8.4).
 */
typedef enum {
	LF_WORLD_TOOLTIP_KIND_NONE,
	LF_WORLD_TOOLTIP_KIND_PERSON,
	LF_WORLD_TOOLTIP_KIND_ENEMY,
	LF_WORLD_TOOLTIP_KIND_CORPSE,
	LF_WORLD_TOOLTIP_KIND_LOOT,
	LF_WORLD_TOOLTIP_KIND_DOOR,
	LF_WORLD_TOOLTIP_KIND_BUILDING,
	LF_WORLD_TOOLTIP_KIND_EXIT,
	LF_WORLD_TOOLTIP_KIND_ENTRANCE,
	LF_WORLD_TOOLTIP_KIND_ACTION,
	LF_WORLD_TOOLTIP_KIND_LADDER
} LfWorldTooltipKind;

GType lf_world_tooltip_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_TOOLTIP_KIND (lf_world_tooltip_kind_get_type())

/**
 * LfSkillGroup:
 * @LF_SKILL_GROUP_PRIMARY: one of the career's three primary skills
 * @LF_SKILL_GROUP_MAJOR: one of its three major skills
 * @LF_SKILL_GROUP_MINOR: one of its six minor skills
 * @LF_SKILL_GROUP_MISCELLANEOUS: any other skill
 *
 * How a skill stands in the character's career (the skills tracker,
 * M8 U8.5): the primary skills, the major skills but the lowest and the
 * highest minor skill make the level-up skill sum.
 */
typedef enum {
	LF_SKILL_GROUP_PRIMARY,
	LF_SKILL_GROUP_MAJOR,
	LF_SKILL_GROUP_MINOR,
	LF_SKILL_GROUP_MISCELLANEOUS
} LfSkillGroup;

GType lf_skill_group_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SKILL_GROUP (lf_skill_group_get_type())

/**
 * LfReputationFilter:
 * @LF_REPUTATION_FILTER_KNOWN: the guilds the player belongs to, then
 *   every faction whose reputation is not 0
 * @LF_REPUTATION_FILTER_GUILDS: every guild, temple and order of the
 *   world, joined or not
 * @LF_REPUTATION_FILTER_ALL: every faction of FACTION.TXT
 *
 * Which rows the reputation window lists (M8 U8.5).
 */
typedef enum {
	LF_REPUTATION_FILTER_KNOWN,
	LF_REPUTATION_FILTER_GUILDS,
	LF_REPUTATION_FILTER_ALL
} LfReputationFilter;

GType lf_reputation_filter_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REPUTATION_FILTER (lf_reputation_filter_get_type())

/**
 * LfMainMenuStyle:
 * @LF_MAIN_MENU_STYLE_CLASSIC: Daggerfall's title (PICK03I0.IMG with Load
 *   Game, Start New Game and Exit, and librefall's Options)
 * @LF_MAIN_MENU_STYLE_FULL: librefall's main menu: Continue, New Game,
 *   Load, Options, Mods, Achievements, Profiles, Tutorials, Gallery,
 *   Features, Credits, Quit (in both skins)
 *
 * Which menu the front end shows (`ui.main-menu`, M8 U8.6).
 */
typedef enum {
	LF_MAIN_MENU_STYLE_CLASSIC,
	LF_MAIN_MENU_STYLE_FULL
} LfMainMenuStyle;

GType lf_main_menu_style_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAIN_MENU_STYLE (lf_main_menu_style_get_type())

/**
 * LfMainMenuItem:
 * @LF_MAIN_MENU_ITEM_CONTINUE: load the newest save
 * @LF_MAIN_MENU_ITEM_NEW_GAME: character creation
 * @LF_MAIN_MENU_ITEM_LOAD: the load window
 * @LF_MAIN_MENU_ITEM_OPTIONS: the options window
 * @LF_MAIN_MENU_ITEM_MODS: the mods page
 * @LF_MAIN_MENU_ITEM_ACHIEVEMENTS: the achievements window
 * @LF_MAIN_MENU_ITEM_PROFILES: the profiles page
 * @LF_MAIN_MENU_ITEM_TUTORIALS: the tutorials list
 * @LF_MAIN_MENU_ITEM_GALLERY: the screenshot gallery
 * @LF_MAIN_MENU_ITEM_FEATURES: the features pane
 * @LF_MAIN_MENU_ITEM_CREDITS: the credits
 * @LF_MAIN_MENU_ITEM_QUIT: quit
 *
 * The entries of the full main menu, in their order (M8 U8.6).
 */
typedef enum {
	LF_MAIN_MENU_ITEM_CONTINUE,
	LF_MAIN_MENU_ITEM_NEW_GAME,
	LF_MAIN_MENU_ITEM_LOAD,
	LF_MAIN_MENU_ITEM_OPTIONS,
	LF_MAIN_MENU_ITEM_MODS,
	LF_MAIN_MENU_ITEM_ACHIEVEMENTS,
	LF_MAIN_MENU_ITEM_PROFILES,
	LF_MAIN_MENU_ITEM_TUTORIALS,
	LF_MAIN_MENU_ITEM_GALLERY,
	LF_MAIN_MENU_ITEM_FEATURES,
	LF_MAIN_MENU_ITEM_CREDITS,
	LF_MAIN_MENU_ITEM_QUIT
} LfMainMenuItem;

GType lf_main_menu_item_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAIN_MENU_ITEM (lf_main_menu_item_get_type())

/**
 * LfGraphicsPreset:
 * @LF_GRAPHICS_PRESET_CUSTOM: the video options do not match a preset
 * @LF_GRAPHICS_PRESET_LOW: the lightest settings (slow machines)
 * @LF_GRAPHICS_PRESET_MEDIUM: librefall's defaults
 * @LF_GRAPHICS_PRESET_HIGH: a longer view and smoother textures
 * @LF_GRAPHICS_PRESET_ULTRA: the longest view
 *
 * The graphics presets of the options window (lf_graphics_preset_apply(),
 * M8 U8.6).
 */
typedef enum {
	LF_GRAPHICS_PRESET_CUSTOM,
	LF_GRAPHICS_PRESET_LOW,
	LF_GRAPHICS_PRESET_MEDIUM,
	LF_GRAPHICS_PRESET_HIGH,
	LF_GRAPHICS_PRESET_ULTRA
} LfGraphicsPreset;

GType lf_graphics_preset_get_type(void) G_GNUC_CONST;
#define LF_TYPE_GRAPHICS_PRESET (lf_graphics_preset_get_type())

/**
 * LfNavigatorKind:
 * @LF_NAVIGATOR_KIND_GRID: the walk grid (#LfNavGrid): floor samples
 *   every half metre, linked by rays (librefall's since M7)
 * @LF_NAVIGATOR_KIND_NAVMESH: the navigation mesh (#LfNavMesh): the
 *   level voxel-baked into polygons for the enemies' capsule (M12)
 *
 * Which navigator dungeons and interiors use (`ai.navigation`): the
 * enemies, the agent and the quest guidance all ask it through
 * #LfNavigator.
 */
typedef enum {
	LF_NAVIGATOR_KIND_GRID,
	LF_NAVIGATOR_KIND_NAVMESH
} LfNavigatorKind;

GType lf_navigator_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NAVIGATOR_KIND (lf_navigator_kind_get_type())

/**
 * LfEnemyTactic:
 * @LF_ENEMY_TACTIC_NONE: no tactic (`ai.tactics` off, no target in sight, or out of the engage range): the classic motor
 * @LF_ENEMY_TACTIC_ENGAGE: holds a strike token: steps in and strikes
 * @LF_ENEMY_TACTIC_RING: waits its turn on the ring just outside reach, circling on its own slot
 * @LF_ENEMY_TACTIC_RECOVER: struck: backs out of reach for a beat and hands its token on
 * @LF_ENEMY_TACTIC_BACK_OFF: hurt badly in a short time: backs off and circles before it comes back
 * @LF_ENEMY_TACTIC_FLEE: a coward (an animal, a thief's or mage's kind) at low health runs
 * @LF_ENEMY_TACTIC_COVER: a shooter or caster between shots behind cover (a pillar, a door frame, a large prop)
 * @LF_ENEMY_TACTIC_PEEK: a shooter or caster stepping out of cover to shoot
 * @LF_ENEMY_TACTIC_KITE: a shooter backing away from a target that closed in
 * @LF_ENEMY_TACTIC_STAGGERED: staggered (`combat.poise`): does nothing for a moment
 *
 * What the M12 tactics layer has an enemy do (lf_enemy_ai_get_tactic()).
 */
typedef enum {
	LF_ENEMY_TACTIC_NONE,
	LF_ENEMY_TACTIC_ENGAGE,
	LF_ENEMY_TACTIC_RING,
	LF_ENEMY_TACTIC_RECOVER,
	LF_ENEMY_TACTIC_BACK_OFF,
	LF_ENEMY_TACTIC_FLEE,
	LF_ENEMY_TACTIC_COVER,
	LF_ENEMY_TACTIC_PEEK,
	LF_ENEMY_TACTIC_KITE,
	LF_ENEMY_TACTIC_STAGGERED
} LfEnemyTactic;

GType lf_enemy_tactic_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ENEMY_TACTIC (lf_enemy_tactic_get_type())

/**
 * LfWeaponTechnique:
 * @LF_WEAPON_TECHNIQUE_NONE: a plain swing
 * @LF_WEAPON_TECHNIQUE_POWER_ATTACK: a charged swing of any weapon: more damage and poise damage
 * @LF_WEAPON_TECHNIQUE_LUNGE: a charged thrust of a blade: a longer reach
 * @LF_WEAPON_TECHNIQUE_SWEEP: a charged side swing of an axe: strikes every foe in the arc
 * @LF_WEAPON_TECHNIQUE_STUN_BASH: a charged chop of a blunt weapon: staggers what it hits
 *
 * The player's weapon techniques (`combat.techniques`, M12), chosen by
 * lf_weapon_technique_choose() from the weapon and the swing direction.
 */
typedef enum {
	LF_WEAPON_TECHNIQUE_NONE,
	LF_WEAPON_TECHNIQUE_POWER_ATTACK,
	LF_WEAPON_TECHNIQUE_LUNGE,
	LF_WEAPON_TECHNIQUE_SWEEP,
	LF_WEAPON_TECHNIQUE_STUN_BASH
} LfWeaponTechnique;

GType lf_weapon_technique_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WEAPON_TECHNIQUE (lf_weapon_technique_get_type())

/**
 * LfUiPlusPanel:
 * @LF_UI_PLUS_PANEL_FRAME: the frame around a window's art: a gilt rim
 *   with corner studs over a dark border
 * @LF_UI_PLUS_PANEL_PLATE: the body of a filled plate (librefall's own
 *   windows): a vertical gradient with a thin rim, tinted by the fill
 * @LF_UI_PLUS_PANEL_GLOW: the hover glow of a button: a soft rim, clear
 *   centre
 *
 * The nine-slice panels the Plus skin draws (M14, U14.5); every one is
 * generated at run time (lf_ui_skin_plus_build_panel_image()).
 */
typedef enum {
	LF_UI_PLUS_PANEL_FRAME,
	LF_UI_PLUS_PANEL_PLATE,
	LF_UI_PLUS_PANEL_GLOW
} LfUiPlusPanel;

GType lf_ui_plus_panel_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_PLUS_PANEL (lf_ui_plus_panel_get_type())

/**
 * LfFpShieldShape:
 * @LF_FP_SHIELD_SHAPE_NONE: no shield in the off hand
 * @LF_FP_SHIELD_SHAPE_BUCKLER: a small round buckler
 * @LF_FP_SHIELD_SHAPE_ROUND: a round shield
 * @LF_FP_SHIELD_SHAPE_KITE: a kite shield
 * @LF_FP_SHIELD_SHAPE_TOWER: a tall tower shield
 *
 * The outline the first-person shield widget draws (M14, U14.5), by the
 * shield's template.
 */
typedef enum {
	LF_FP_SHIELD_SHAPE_NONE,
	LF_FP_SHIELD_SHAPE_BUCKLER,
	LF_FP_SHIELD_SHAPE_ROUND,
	LF_FP_SHIELD_SHAPE_KITE,
	LF_FP_SHIELD_SHAPE_TOWER
} LfFpShieldShape;

GType lf_fp_shield_shape_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FP_SHIELD_SHAPE (lf_fp_shield_shape_get_type())

/**
 * LfFpLightKind:
 * @LF_FP_LIGHT_KIND_NONE: no light source carried
 * @LF_FP_LIGHT_KIND_TORCH: a torch
 * @LF_FP_LIGHT_KIND_LANTERN: a lantern
 * @LF_FP_LIGHT_KIND_CANDLE: a candle
 *
 * The handheld light the first-person torch widget draws (M14, U14.5).
 */
typedef enum {
	LF_FP_LIGHT_KIND_NONE,
	LF_FP_LIGHT_KIND_TORCH,
	LF_FP_LIGHT_KIND_LANTERN,
	LF_FP_LIGHT_KIND_CANDLE
} LfFpLightKind;

GType lf_fp_light_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FP_LIGHT_KIND (lf_fp_light_kind_get_type())

/**
 * LfControllerFamily:
 * @LF_CONTROLLER_FAMILY_UNKNOWN: no controller connected
 * @LF_CONTROLLER_FAMILY_GENERIC: a controller that matches no family (the
 *   Xbox glyphs)
 * @LF_CONTROLLER_FAMILY_XBOX_360: Xbox 360 controller (also the pad Steam
 *   Input and xpad present for any controller away from a Deck)
 * @LF_CONTROLLER_FAMILY_XBOX_ONE: Xbox One controller
 * @LF_CONTROLLER_FAMILY_XBOX_SERIES: Xbox Series X|S or Elite Series 2
 * @LF_CONTROLLER_FAMILY_DUALSHOCK4: Sony DualShock 4
 * @LF_CONTROLLER_FAMILY_DUALSENSE: Sony DualSense
 * @LF_CONTROLLER_FAMILY_DUALSENSE_EDGE: Sony DualSense Edge
 * @LF_CONTROLLER_FAMILY_SWITCH_PRO: Nintendo Switch Pro controller
 * @LF_CONTROLLER_FAMILY_STEAM_CONTROLLER: Valve's original Steam Controller
 * @LF_CONTROLLER_FAMILY_STEAM_DECK: the Steam Deck's built-in controls
 * @LF_CONTROLLER_FAMILY_STEAM_FRAME: the Steam Frame's controllers
 *
 * The family of the connected controller (M21, U21.1): the glyphs shown,
 * the preset applied.  Mirrors libregnum's LrgControllerFamily value for
 * value (the nicks are the same: "xbox-series", "dualsense", "steam-deck",
 * ... and the values of `controller.family` besides "auto").  Values are
 * append-only.
 */
typedef enum {
	LF_CONTROLLER_FAMILY_UNKNOWN,
	LF_CONTROLLER_FAMILY_GENERIC,
	LF_CONTROLLER_FAMILY_XBOX_360,
	LF_CONTROLLER_FAMILY_XBOX_ONE,
	LF_CONTROLLER_FAMILY_XBOX_SERIES,
	LF_CONTROLLER_FAMILY_DUALSHOCK4,
	LF_CONTROLLER_FAMILY_DUALSENSE,
	LF_CONTROLLER_FAMILY_DUALSENSE_EDGE,
	LF_CONTROLLER_FAMILY_SWITCH_PRO,
	LF_CONTROLLER_FAMILY_STEAM_CONTROLLER,
	LF_CONTROLLER_FAMILY_STEAM_DECK,
	LF_CONTROLLER_FAMILY_STEAM_FRAME
} LfControllerFamily;

GType lf_controller_family_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CONTROLLER_FAMILY (lf_controller_family_get_type())

/**
 * lf_enum_from_nick:
 * @enum_type: a #GType derived from %G_TYPE_ENUM
 * @nick: a value nick, e.g. "third-person"
 * @out_value: (out): location for the matching value
 *
 * Looks up an enum value by its nick.  Used by YAML and script bridges.
 *
 * Returns: %TRUE if @nick names a value of @enum_type
 */
gboolean
lf_enum_from_nick(
	GType        enum_type,
	const gchar *nick,
	gint        *out_value
);

/**
 * lf_enum_to_nick:
 * @enum_type: a #GType derived from %G_TYPE_ENUM
 * @value: an enum value
 *
 * Returns: (transfer none) (nullable): the nick for @value, or %NULL
 *   when @value is not a member of @enum_type
 */
const gchar *
lf_enum_to_nick(
	GType enum_type,
	gint  value
);

G_END_DECLS

#endif /* LF_ENUMS_H */
