/*
 * lf-server-config.h - the configuration of librefall-server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Like #LfConfig, the GObject properties are the
 * schema: property "realm-name" is the YAML key `realm-name:` of the
 * server's own file (`--config server.yaml`) and `--set realm-name=...`
 * on the command line.  Precedence: defaults < YAML < --set < the
 * dedicated flags (--port, --store, ...).  Loading stages and validates
 * everything before applying, so a bad file changes nothing.  Every key
 * is documented in docs/online/server-admin.org (a test checks it).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_CONFIG_H
#define LF_SERVER_CONFIG_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_SERVER_CONFIG (lf_server_config_get_type())
G_DECLARE_FINAL_TYPE(LfServerConfig, lf_server_config, LF, SERVER_CONFIG, GObject)

/**
 * lf_server_config_new:
 *
 * Returns: (transfer full): a configuration with every default
 */
LfServerConfig *
lf_server_config_new(void);

/**
 * lf_server_config_load_file:
 * @self: an #LfServerConfig
 * @path: a YAML file: one mapping of keys to scalars
 * @error: return location for a #GError
 *
 * Unknown keys and bad values are %LF_ERROR_CONFIG naming the key; on
 * any error nothing is applied.
 *
 * Returns: %TRUE when the file was applied
 */
gboolean
lf_server_config_load_file(
	LfServerConfig  *self,
	const gchar     *path,
	GError         **error
);

/**
 * lf_server_config_load_data:
 * @self: an #LfServerConfig
 * @data: YAML text
 * @length: its length, or -1 when NUL-terminated
 * @error: return location for a #GError
 *
 * As lf_server_config_load_file() for text.
 *
 * Returns: %TRUE when the text was applied
 */
gboolean
lf_server_config_load_data(
	LfServerConfig  *self,
	const gchar     *data,
	gssize           length,
	GError         **error
);

/**
 * lf_server_config_set_from_string:
 * @self: an #LfServerConfig
 * @key: a key (a property name)
 * @value: its value as YAML scalar text
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the value was set
 */
gboolean
lf_server_config_set_from_string(
	LfServerConfig  *self,
	const gchar     *key,
	const gchar     *value,
	GError         **error
);

/**
 * lf_server_config_validate:
 * @self: an #LfServerConfig
 * @error: return location for a #GError
 *
 * The checks a server makes before it starts: a TLS certificate and key
 * (both or neither), plaintext only with allow-plaintext on a loopback
 * address, a store path, sane limits.
 *
 * Returns: %TRUE when the server may start with this configuration
 */
gboolean
lf_server_config_validate(
	LfServerConfig  *self,
	GError         **error
);

/**
 * lf_server_config_to_yaml:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer full): every key with its current value, with a
 *   comment line per key (`librefall-server --print-config`)
 */
gchar *
lf_server_config_to_yaml(LfServerConfig *self);

/**
 * lf_server_config_list_keys:
 *
 * Returns: (transfer full): the keys, in schema order
 */
GStrv
lf_server_config_list_keys(void);

/**
 * lf_server_config_get_default_store:
 *
 * Returns: (transfer full): the store used when `store` is empty:
 *   $XDG_DATA_HOME/librefall-server/realm.db
 */
gchar *
lf_server_config_get_default_store(void);

/* --- typed accessors (the properties of the same names) --- */

/**
 * lf_server_config_get_realm_name:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the realm's name
 */
const gchar *
lf_server_config_get_realm_name(LfServerConfig *self);

/**
 * lf_server_config_get_motd:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the message of the day (may be empty)
 */
const gchar *
lf_server_config_get_motd(LfServerConfig *self);

/**
 * lf_server_config_get_bind:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the listen address, empty for every interface
 */
const gchar *
lf_server_config_get_bind(LfServerConfig *self);

/**
 * lf_server_config_get_port:
 * @self: an #LfServerConfig
 *
 * Returns: the TCP port, 0 for any free port
 */
guint
lf_server_config_get_port(LfServerConfig *self);

/**
 * lf_server_config_get_store:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the store: a SQLite path, ":memory:", or
 *   "postgres:" and a libpq connection string; empty for the default
 */
const gchar *
lf_server_config_get_store(LfServerConfig *self);

/**
 * lf_server_config_get_tls_certificate:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the PEM certificate path (may be empty)
 */
const gchar *
lf_server_config_get_tls_certificate(LfServerConfig *self);

/**
 * lf_server_config_get_tls_key:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the PEM key path (may be empty)
 */
const gchar *
lf_server_config_get_tls_key(LfServerConfig *self);

/**
 * lf_server_config_get_allow_plaintext:
 * @self: an #LfServerConfig
 *
 * Returns: whether a loopback server may run without TLS (development)
 */
gboolean
lf_server_config_get_allow_plaintext(LfServerConfig *self);

/**
 * lf_server_config_get_max_players:
 * @self: an #LfServerConfig
 *
 * Returns: the most simultaneous players (and connections)
 */
guint
lf_server_config_get_max_players(LfServerConfig *self);

/**
 * lf_server_config_get_room_capacity:
 * @self: an #LfServerConfig
 *
 * Returns: the most players in one room
 */
guint
lf_server_config_get_room_capacity(LfServerConfig *self);

/**
 * lf_server_config_get_max_rooms:
 * @self: an #LfServerConfig
 *
 * Returns: the most rooms open at once
 */
guint
lf_server_config_get_max_rooms(LfServerConfig *self);

/**
 * lf_server_config_get_allow_guests:
 * @self: an #LfServerConfig
 *
 * Returns: whether guests may play
 */
gboolean
lf_server_config_get_allow_guests(LfServerConfig *self);

/**
 * lf_server_config_get_allow_registration:
 * @self: an #LfServerConfig
 *
 * Returns: whether clients may create accounts
 */
gboolean
lf_server_config_get_allow_registration(LfServerConfig *self);

/**
 * lf_server_config_get_guest_token_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: how long a guest's token resumes the guest
 */
guint
lf_server_config_get_guest_token_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_hello_timeout:
 * @self: an #LfServerConfig
 *
 * Returns: seconds a new connection has to send its hello
 */
guint
lf_server_config_get_hello_timeout(LfServerConfig *self);

/**
 * lf_server_config_get_idle_timeout:
 * @self: an #LfServerConfig
 *
 * Returns: seconds without a message before a player is logged out
 */
guint
lf_server_config_get_idle_timeout(LfServerConfig *self);

/**
 * lf_server_config_get_max_speed:
 * @self: an #LfServerConfig
 *
 * Returns: the fastest a player may move, in world units per second
 */
gdouble
lf_server_config_get_max_speed(LfServerConfig *self);

/**
 * lf_server_config_get_interest_radius:
 * @self: an #LfServerConfig
 *
 * Returns: how far a player sees replicated entities
 */
gdouble
lf_server_config_get_interest_radius(LfServerConfig *self);

/**
 * lf_server_config_get_page_budget:
 * @self: an #LfServerConfig
 *
 * Returns: the largest replication page in bytes
 */
guint
lf_server_config_get_page_budget(LfServerConfig *self);

/**
 * lf_server_config_get_auth_burst:
 * @self: an #LfServerConfig
 *
 * Returns: hellos one address may send at once
 */
guint
lf_server_config_get_auth_burst(LfServerConfig *self);

/**
 * lf_server_config_get_auth_rate:
 * @self: an #LfServerConfig
 *
 * Returns: hellos per second one address regains
 */
gdouble
lf_server_config_get_auth_rate(LfServerConfig *self);

/**
 * lf_server_config_get_flood_strikes:
 * @self: an #LfServerConfig
 *
 * Returns: dropped messages after which a flooding player is removed
 */
guint
lf_server_config_get_flood_strikes(LfServerConfig *self);

/**
 * lf_server_config_get_say_distance:
 * @self: an #LfServerConfig
 *
 * Returns: how far say, emotes and rolls carry, in world units (U16.2)
 */
gdouble
lf_server_config_get_say_distance(LfServerConfig *self);

/**
 * lf_server_config_get_chat_max_length:
 * @self: an #LfServerConfig
 *
 * Returns: the longest chat line in characters (U16.2)
 */
guint
lf_server_config_get_chat_max_length(LfServerConfig *self);

/**
 * lf_server_config_get_chat_burst:
 * @self: an #LfServerConfig
 *
 * Returns: chat lines one player may send at once (U16.2)
 */
guint
lf_server_config_get_chat_burst(LfServerConfig *self);

/**
 * lf_server_config_get_chat_rate:
 * @self: an #LfServerConfig
 *
 * Returns: chat lines per second a player regains (U16.2)
 */
gdouble
lf_server_config_get_chat_rate(LfServerConfig *self);

/**
 * lf_server_config_get_social_burst:
 * @self: an #LfServerConfig
 *
 * Returns: social requests one player may make at once (U16.2)
 */
guint
lf_server_config_get_social_burst(LfServerConfig *self);

/**
 * lf_server_config_get_social_rate:
 * @self: an #LfServerConfig
 *
 * Returns: social requests per second a player regains (U16.2)
 */
gdouble
lf_server_config_get_social_rate(LfServerConfig *self);

/**
 * lf_server_config_get_max_friends:
 * @self: an #LfServerConfig
 *
 * Returns: friends and requests one account keeps (U16.2)
 */
guint
lf_server_config_get_max_friends(LfServerConfig *self);

/**
 * lf_server_config_get_max_ignores:
 * @self: an #LfServerConfig
 *
 * Returns: players one account may ignore (U16.2)
 */
guint
lf_server_config_get_max_ignores(LfServerConfig *self);

/**
 * lf_server_config_get_max_channels:
 * @self: an #LfServerConfig
 *
 * Returns: channels one player may be in (U16.2)
 */
guint
lf_server_config_get_max_channels(LfServerConfig *self);

/**
 * lf_server_config_get_flood_mute:
 * @self: an #LfServerConfig
 *
 * Returns: seconds of the automatic mute for chat floods, 0 for none (U16.2)
 */
guint
lf_server_config_get_flood_mute(LfServerConfig *self);

/**
 * lf_server_config_get_group_offline_timeout:
 * @self: an #LfServerConfig
 *
 * Returns: seconds a group keeps an offline member (0: until they leave)
 */
guint
lf_server_config_get_group_offline_timeout(LfServerConfig *self);

/**
 * lf_server_config_get_group_range:
 * @self: an #LfServerConfig
 *
 * Returns: how near group members share kill credit and loot
 */
gdouble
lf_server_config_get_group_range(LfServerConfig *self);

/**
 * lf_server_config_get_mods_dir:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the directory of server mods ("" for none)
 */
const gchar *
lf_server_config_get_mods_dir(LfServerConfig *self);

/**
 * lf_server_config_get_mods_allow:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the allowed server mod ids, comma separated
 */
const gchar *
lf_server_config_get_mods_allow(LfServerConfig *self);

/**
 * lf_server_config_get_mod_tick_budget:
 * @self: an #LfServerConfig
 *
 * Returns: microseconds of every tick one mod may spend
 */
guint
lf_server_config_get_mod_tick_budget(LfServerConfig *self);

/**
 * lf_server_config_get_mod_budget_strikes:
 * @self: an #LfServerConfig
 *
 * Returns: ticks in a row over budget before a mod is suspended
 */
guint
lf_server_config_get_mod_budget_strikes(LfServerConfig *self);
/* --- U17.1: the shared world --- */

/**
 * lf_server_config_get_world_time_scale:
 * @self: an #LfServerConfig
 *
 * Returns: the realm clock's game seconds per real second
 */
gdouble
lf_server_config_get_world_time_scale(LfServerConfig *self);

/**
 * lf_server_config_get_receipt_key:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the receipt key file (empty: next to the store)
 */
const gchar *
lf_server_config_get_receipt_key(LfServerConfig *self);

/**
 * lf_server_config_get_arena2:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the server's ARENA2 directory (empty: none)
 */
const gchar *
lf_server_config_get_arena2(LfServerConfig *self);

/**
 * lf_server_config_get_room_memory_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds an empty room keeps its memory
 */
guint
lf_server_config_get_room_memory_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_foe_respawn_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds before a slain foe respawns (0: never while remembered)
 */
guint
lf_server_config_get_foe_respawn_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_respawn_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds a dead player waits to respawn
 */
guint
lf_server_config_get_respawn_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_death_gold_percent:
 * @self: an #LfServerConfig
 *
 * Returns: percent of the gold a death costs
 */
guint
lf_server_config_get_death_gold_percent(LfServerConfig *self);

/**
 * lf_server_config_get_rest_heal_rate:
 * @self: an #LfServerConfig
 *
 * Returns: health per real second of online rest
 */
gdouble
lf_server_config_get_rest_heal_rate(LfServerConfig *self);

/**
 * lf_server_config_get_inn_heal_factor:
 * @self: an #LfServerConfig
 *
 * Returns: how much faster rest heals in an inn
 */
gdouble
lf_server_config_get_inn_heal_factor(LfServerConfig *self);

/**
 * lf_server_config_get_mail_delay:
 * @self: an #LfServerConfig
 *
 * Returns: seconds before a letter is delivered
 */
guint
lf_server_config_get_mail_delay(LfServerConfig *self);

/**
 * lf_server_config_get_melee_reach:
 * @self: an #LfServerConfig
 *
 * Returns: how far a blow or a hand reaches
 */
gdouble
lf_server_config_get_melee_reach(LfServerConfig *self);

/**
 * lf_server_config_get_attack_interval:
 * @self: an #LfServerConfig
 *
 * Returns: seconds between a player's blows
 */
gdouble
lf_server_config_get_attack_interval(LfServerConfig *self);

/**
 * lf_server_config_get_foe_aggro_radius:
 * @self: an #LfServerConfig
 *
 * Returns: how near a player draws a foe
 */
gdouble
lf_server_config_get_foe_aggro_radius(LfServerConfig *self);

/**
 * lf_server_config_get_foe_attack_interval:
 * @self: an #LfServerConfig
 *
 * Returns: seconds between a foe's blows
 */
gdouble
lf_server_config_get_foe_attack_interval(LfServerConfig *self);

/**
 * lf_server_config_get_travel_wait_per_hour:
 * @self: an #LfServerConfig
 *
 * Returns: real seconds a fast journey waits per game hour
 */
gdouble
lf_server_config_get_travel_wait_per_hour(LfServerConfig *self);

/**
 * lf_server_config_get_travel_wait_max:
 * @self: an #LfServerConfig
 *
 * Returns: the longest real wait of a fast journey, seconds
 */
gdouble
lf_server_config_get_travel_wait_max(LfServerConfig *self);

/**
 * lf_server_config_get_cloud_slots:
 * @self: an #LfServerConfig
 *
 * Returns: cloud save slots per account (0: none)
 */
guint
lf_server_config_get_cloud_slots(LfServerConfig *self);

/**
 * lf_server_config_get_travel_encounters:
 * @self: an #LfServerConfig
 *
 * Returns: whether online journeys may be cut short by an ambush
 */
gboolean
lf_server_config_get_travel_encounters(LfServerConfig *self);

/**
 * lf_server_config_get_bots_enabled:
 * @self: an #LfServerConfig
 *
 * Returns: whether the realm runs bots (U17.3)
 */
gboolean
lf_server_config_get_bots_enabled(LfServerConfig *self);

/**
 * lf_server_config_get_bots_max:
 * @self: an #LfServerConfig
 *
 * Returns: the most bots playing at once
 */
guint
lf_server_config_get_bots_max(LfServerConfig *self);

/**
 * lf_server_config_get_bots_party_size:
 * @self: an #LfServerConfig
 *
 * Returns: the members a party filled with bots grows to
 */
guint
lf_server_config_get_bots_party_size(LfServerConfig *self);

/**
 * lf_server_config_get_bots_rooms:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the rooms of the bot crews, separated by semicolons (lf_server_config_list_bots_rooms())
 */
const gchar *
lf_server_config_get_bots_rooms(LfServerConfig *self);

/**
 * lf_server_config_get_bots_per_room:
 * @self: an #LfServerConfig
 *
 * Returns: bots and players a crew room is kept at
 */
guint
lf_server_config_get_bots_per_room(LfServerConfig *self);

/**
 * lf_server_config_get_bots_level:
 * @self: an #LfServerConfig
 *
 * Returns: a room crew's level
 */
guint
lf_server_config_get_bots_level(LfServerConfig *self);

/**
 * lf_server_config_get_bots_difficulty:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the bots' #LfBotDifficulty nick
 */
const gchar *
lf_server_config_get_bots_difficulty(LfServerConfig *self);

/**
 * lf_server_config_get_bots_loot:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the bots' #LfBotLootRule nick
 */
const gchar *
lf_server_config_get_bots_loot(LfServerConfig *self);

/**
 * lf_server_config_get_bots_fill_period:
 * @self: an #LfServerConfig
 *
 * Returns: game seconds between two crew checks
 */
guint
lf_server_config_get_bots_fill_period(LfServerConfig *self);

/**
 * lf_server_config_get_bots_thinks_per_tick:
 * @self: an #LfServerConfig
 *
 * Returns: the most bot decisions per realm tick
 */
guint
lf_server_config_get_bots_thinks_per_tick(LfServerConfig *self);

/* --- U19.2: player against player --- */

/**
 * lf_server_config_get_pvp_enabled:
 * @self: an #LfServerConfig
 *
 * Returns: whether the realm has PvP
 */
gboolean
lf_server_config_get_pvp_enabled(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_wild_zones:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the wild zone's room keys
 */
const gchar *
lf_server_config_get_pvp_wild_zones(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_protect_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds of wild-zone protection
 */
guint
lf_server_config_get_pvp_protect_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_kill_honor:
 * @self: an #LfServerConfig
 *
 * Returns: honour per kill
 */
guint
lf_server_config_get_pvp_kill_honor(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_honor_repeat_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds before the same victim gives honour again
 */
guint
lf_server_config_get_pvp_honor_repeat_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_duel_range:
 * @self: an #LfServerConfig
 *
 * Returns: the duel range
 */
gdouble
lf_server_config_get_pvp_duel_range(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_duel_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the longest duel in seconds
 */
guint
lf_server_config_get_pvp_duel_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_queue_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the queue tickets' lifetime in seconds
 */
guint
lf_server_config_get_pvp_queue_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_rating_spread:
 * @self: an #LfServerConfig
 *
 * Returns: the first rating spread
 */
guint
lf_server_config_get_pvp_rating_spread(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_bot_fill_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds before bots fill a queue
 */
guint
lf_server_config_get_pvp_bot_fill_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_battleground_size:
 * @self: an #LfServerConfig
 *
 * Returns: players per battleground side
 */
guint
lf_server_config_get_pvp_battleground_size(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_enter_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds to reach a match
 */
guint
lf_server_config_get_pvp_enter_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_countdown_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the countdown in seconds
 */
guint
lf_server_config_get_pvp_countdown_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_end_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds the scoreboard stays
 */
guint
lf_server_config_get_pvp_end_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_arena_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the longest arena fight in seconds
 */
guint
lf_server_config_get_pvp_arena_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_battleground_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the longest battleground in seconds
 */
guint
lf_server_config_get_pvp_battleground_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_respawn_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds before standing again in a battleground
 */
guint
lf_server_config_get_pvp_respawn_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_reconnect_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the reconnection grace in seconds
 */
guint
lf_server_config_get_pvp_reconnect_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_deserter_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the deserter's wait in seconds
 */
guint
lf_server_config_get_pvp_deserter_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_flag_captures:
 * @self: an #LfServerConfig
 *
 * Returns: the captures that win
 */
guint
lf_server_config_get_pvp_flag_captures(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_resource_target:
 * @self: an #LfServerConfig
 *
 * Returns: the points that win resource control
 */
guint
lf_server_config_get_pvp_resource_target(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_siege_hold_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds to hold the banner
 */
guint
lf_server_config_get_pvp_siege_hold_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_gate_health:
 * @self: an #LfServerConfig
 *
 * Returns: a siege gate's health
 */
guint
lf_server_config_get_pvp_gate_health(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_season_days:
 * @self: an #LfServerConfig
 *
 * Returns: days per season
 */
guint
lf_server_config_get_pvp_season_days(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_base_rating:
 * @self: an #LfServerConfig
 *
 * Returns: the season's first rating
 */
guint
lf_server_config_get_pvp_base_rating(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_rating_k:
 * @self: an #LfServerConfig
 *
 * Returns: the Elo K factor
 */
guint
lf_server_config_get_pvp_rating_k(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_win_honor:
 * @self: an #LfServerConfig
 *
 * Returns: honour for a win
 */
guint
lf_server_config_get_pvp_win_honor(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_loss_honor:
 * @self: an #LfServerConfig
 *
 * Returns: honour for a loss
 */
guint
lf_server_config_get_pvp_loss_honor(LfServerConfig *self);

/**
 * lf_server_config_get_pvp_season_honor:
 * @self: an #LfServerConfig
 *
 * Returns: the season's honour
 */
guint
lf_server_config_get_pvp_season_honor(LfServerConfig *self);

/**
 * lf_server_config_get_room_navigation:
 * @self: an #LfServerConfig
 *
 * Returns: whether rooms whose plan carries geometry get a walk and
 *   sight mesh (U17.5)
 */
gboolean
lf_server_config_get_room_navigation(LfServerConfig *self);

/**
 * lf_server_config_get_foe_ranged:
 * @self: an #LfServerConfig
 *
 * Returns: whether ranged foes shoot and spellcasting foes cast (U17.5)
 */
gboolean
lf_server_config_get_foe_ranged(LfServerConfig *self);

/**
 * lf_server_config_get_shoot_range:
 * @self: an #LfServerConfig
 *
 * Returns: the longest shot of a player's bow, world units (U17.5)
 */
gdouble
lf_server_config_get_shoot_range(LfServerConfig *self);

/**
 * lf_server_config_get_spell_range:
 * @self: an #LfServerConfig
 *
 * Returns: the longest reach of a spell cast at range (U17.5)
 */
gdouble
lf_server_config_get_spell_range(LfServerConfig *self);

/**
 * lf_server_config_get_raids_enabled:
 * @self: an #LfServerConfig
 *
 * Returns: whether raids-enabled (M19 U19.3)
 */
gboolean
lf_server_config_get_raids_enabled(LfServerConfig *self);

/**
 * lf_server_config_get_raids_sites:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the text of raids-sites (M19 U19.3)
 */
const gchar *
lf_server_config_get_raids_sites(LfServerConfig *self);

/**
 * lf_server_config_get_raids_tag_range:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-tag-range (M19 U19.3)
 */
gdouble
lf_server_config_get_raids_tag_range(LfServerConfig *self);

/**
 * lf_server_config_get_raids_tag_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-tag-seconds (M19 U19.3)
 */
gdouble
lf_server_config_get_raids_tag_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_raids_min_share:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-min-share (M19 U19.3)
 */
guint
lf_server_config_get_raids_min_share(LfServerConfig *self);

/**
 * lf_server_config_get_raids_boss_interval_hours:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-boss-interval-hours (M19 U19.3)
 */
guint
lf_server_config_get_raids_boss_interval_hours(LfServerConfig *self);

/**
 * lf_server_config_get_raids_gate_interval_hours:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-gate-interval-hours (M19 U19.3)
 */
guint
lf_server_config_get_raids_gate_interval_hours(LfServerConfig *self);

/**
 * lf_server_config_get_raids_gate_chance:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-gate-chance (M19 U19.3)
 */
guint
lf_server_config_get_raids_gate_chance(LfServerConfig *self);

/**
 * lf_server_config_get_raids_gate_lifetime_hours:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-gate-lifetime-hours (M19 U19.3)
 */
guint
lf_server_config_get_raids_gate_lifetime_hours(LfServerConfig *self);

/**
 * lf_server_config_get_raids_gate_wave_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-gate-wave-seconds (M19 U19.3)
 */
guint
lf_server_config_get_raids_gate_wave_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_raids_gate_waves:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-gate-waves (M19 U19.3)
 */
guint
lf_server_config_get_raids_gate_waves(LfServerConfig *self);

/**
 * lf_server_config_get_raids_town_interval_hours:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-town-interval-hours (M19 U19.3)
 */
guint
lf_server_config_get_raids_town_interval_hours(LfServerConfig *self);

/**
 * lf_server_config_get_raids_town_chance:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-town-chance (M19 U19.3)
 */
guint
lf_server_config_get_raids_town_chance(LfServerConfig *self);

/**
 * lf_server_config_get_raids_town_limit_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-town-limit-seconds (M19 U19.3)
 */
guint
lf_server_config_get_raids_town_limit_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_raids_town_waves:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-town-waves (M19 U19.3)
 */
guint
lf_server_config_get_raids_town_waves(LfServerConfig *self);

/**
 * lf_server_config_get_raids_wave_size:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-wave-size (M19 U19.3)
 */
guint
lf_server_config_get_raids_wave_size(LfServerConfig *self);

/**
 * lf_server_config_get_raids_health_base:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-health-base (M19 U19.3)
 */
guint
lf_server_config_get_raids_health_base(LfServerConfig *self);

/**
 * lf_server_config_get_raids_health_per_level:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-health-per-level (M19 U19.3)
 */
guint
lf_server_config_get_raids_health_per_level(LfServerConfig *self);

/**
 * lf_server_config_get_raids_reset_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-reset-seconds (M19 U19.3)
 */
guint
lf_server_config_get_raids_reset_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_raids_lockout_day:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-lockout-day (M19 U19.3)
 */
guint
lf_server_config_get_raids_lockout_day(LfServerConfig *self);

/**
 * lf_server_config_get_raids_lockout_hour:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-lockout-hour (M19 U19.3)
 */
guint
lf_server_config_get_raids_lockout_hour(LfServerConfig *self);

/**
 * lf_server_config_get_raids_mount_chance:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-mount-chance (M19 U19.3)
 */
guint
lf_server_config_get_raids_mount_chance(LfServerConfig *self);

/**
 * lf_server_config_get_raids_town_watch:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-town-watch (M19 U19.3)
 */
guint
lf_server_config_get_raids_town_watch(LfServerConfig *self);

/**
 * lf_server_config_get_raids_repair_hours:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-repair-hours (M19 U19.3)
 */
guint
lf_server_config_get_raids_repair_hours(LfServerConfig *self);

/**
 * lf_server_config_get_raids_plane_blocks:
 * @self: an #LfServerConfig
 *
 * Returns: the value of raids-plane-blocks (M19 U19.3)
 */
guint
lf_server_config_get_raids_plane_blocks(LfServerConfig *self);

/**
 * lf_server_config_list_bots_rooms:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer full): the room keys of bots-rooms, trimmed
 */
GStrv
lf_server_config_list_bots_rooms(LfServerConfig *self);
/* --- M18 (U18.1): trade and the auction houses --- */

/**
 * lf_server_config_get_market:
 * @self: an #LfServerConfig
 *
 * Returns: whether the realm runs player trade and the auction houses (default %TRUE)
 */
gboolean
lf_server_config_get_market(LfServerConfig *self);

/**
 * lf_server_config_get_market_cut:
 * @self: an #LfServerConfig
 *
 * Returns: the regional houses' cut of a sale, per mille
 */
guint
lf_server_config_get_market_cut(LfServerConfig *self);

/**
 * lf_server_config_get_market_realm_cut:
 * @self: an #LfServerConfig
 *
 * Returns: the realm-wide house's cut, per mille
 */
guint
lf_server_config_get_market_realm_cut(LfServerConfig *self);

/**
 * lf_server_config_get_market_deposit:
 * @self: an #LfServerConfig
 *
 * Returns: the deposit of a 12-hour lot, per mille of its minimum bid
 */
guint
lf_server_config_get_market_deposit(LfServerConfig *self);

/**
 * lf_server_config_get_market_min_deposit:
 * @self: an #LfServerConfig
 *
 * Returns: the smallest deposit of a 12-hour lot
 */
guint
lf_server_config_get_market_min_deposit(LfServerConfig *self);

/**
 * lf_server_config_get_market_max_listings:
 * @self: an #LfServerConfig
 *
 * Returns: open lots per account in all houses
 */
guint
lf_server_config_get_market_max_listings(LfServerConfig *self);

/**
 * lf_server_config_get_market_house_listings:
 * @self: an #LfServerConfig
 *
 * Returns: open lots per house
 */
guint
lf_server_config_get_market_house_listings(LfServerConfig *self);

/**
 * lf_server_config_get_market_max_price:
 * @self: an #LfServerConfig
 *
 * Returns: the highest price in gold
 */
guint
lf_server_config_get_market_max_price(LfServerConfig *self);

/**
 * lf_server_config_get_market_price_factor:
 * @self: an #LfServerConfig
 *
 * Returns: the highest price as a multiple of the item value, 0 for none
 */
guint
lf_server_config_get_market_price_factor(LfServerConfig *self);

/**
 * lf_server_config_get_market_max_deposit_gold:
 * @self: an #LfServerConfig
 *
 * Returns: the most gold one purse deposit brings
 */
guint
lf_server_config_get_market_max_deposit_gold(LfServerConfig *self);

/**
 * lf_server_config_get_market_rate:
 * @self: an #LfServerConfig
 *
 * Returns: market and trade requests per second a player regains
 */
gdouble
lf_server_config_get_market_rate(LfServerConfig *self);

/**
 * lf_server_config_get_market_burst:
 * @self: an #LfServerConfig
 *
 * Returns: market and trade requests a player may make at once
 */
guint
lf_server_config_get_market_burst(LfServerConfig *self);

/**
 * lf_server_config_get_trade_distance:
 * @self: an #LfServerConfig
 *
 * Returns: how close two traders stand, in metres
 */
gdouble
lf_server_config_get_trade_distance(LfServerConfig *self);

/* --- M18 (U18.2): professions and crafting orders --- */

/**
 * lf_server_config_get_crafting:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting key
 */
gboolean
lf_server_config_get_crafting(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_cut:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-cut key
 */
guint
lf_server_config_get_crafting_cut(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_claim_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-claim-seconds key
 */
guint
lf_server_config_get_crafting_claim_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_max_orders:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-max-orders key
 */
guint
lf_server_config_get_crafting_max_orders(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_board_size:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-board-size key
 */
guint
lf_server_config_get_crafting_board_size(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_max_fee:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-max-fee key
 */
guint
lf_server_config_get_crafting_max_fee(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_max_materials:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-max-materials key
 */
guint
lf_server_config_get_crafting_max_materials(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_gather_cooldown:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-gather-cooldown key
 */
guint
lf_server_config_get_crafting_gather_cooldown(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_writ_reward:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-writ-reward key
 */
guint
lf_server_config_get_crafting_writ_reward(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_rate:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-rate key
 */
gdouble
lf_server_config_get_crafting_rate(LfServerConfig *self);

/**
 * lf_server_config_get_crafting_burst:
 * @self: an #LfServerConfig
 *
 * Returns: the crafting-burst key
 */
guint
lf_server_config_get_crafting_burst(LfServerConfig *self);

/**
 * lf_server_config_get_estate_enabled:
 * @self: an #LfServerConfig
 *
 * Returns: whether the estate (M18) answers requests
 */
gboolean
lf_server_config_get_estate_enabled(LfServerConfig *self);

/**
 * lf_server_config_get_estate_price_percent:
 * @self: an #LfServerConfig
 *
 * Returns: the realm's price of an unclaimed building in percent of its
 *   market value
 */
guint
lf_server_config_get_estate_price_percent(LfServerConfig *self);

/**
 * lf_server_config_get_estate_sale_cut:
 * @self: an #LfServerConfig
 *
 * Returns: the realm's fee on a sale between players, per mille
 */
guint
lf_server_config_get_estate_sale_cut(LfServerConfig *self);

/**
 * lf_server_config_get_estate_arrears:
 * @self: an #LfServerConfig
 *
 * Returns: unpaid rent periods in a row that end a lease
 */
guint
lf_server_config_get_estate_arrears(LfServerConfig *self);

/**
 * lf_server_config_get_estate_week_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: real seconds of one estate week
 */
guint
lf_server_config_get_estate_week_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_warden_tow_hours:
 * @self: an #LfServerConfig
 *
 * Returns: hours before the warden tows a parked wagon
 */
guint
lf_server_config_get_warden_tow_hours(LfServerConfig *self);

/**
 * lf_server_config_get_warden_tow_fee:
 * @self: an #LfServerConfig
 *
 * Returns: the coins a towed wagon costs to take back
 */
guint
lf_server_config_get_warden_tow_fee(LfServerConfig *self);

/**
 * lf_server_config_get_warden_reach:
 * @self: an #LfServerConfig
 *
 * Returns: how close a player must stand to a wagon
 */
gdouble
lf_server_config_get_warden_reach(LfServerConfig *self);

/**
 * lf_server_config_get_finder_enabled:
 * @self: an #LfServerConfig
 *
 * Returns: whether the realm runs the group finder: role queues for dungeons, delves and raids, and their instances (U19.1)
 */
gboolean
lf_server_config_get_finder_enabled(LfServerConfig *self);

/**
 * lf_server_config_get_finder_queue_timeout:
 * @self: an #LfServerConfig
 *
 * Returns: seconds a ticket waits in a finder queue before it expires (U19.1)
 */
guint
lf_server_config_get_finder_queue_timeout(LfServerConfig *self);

/**
 * lf_server_config_get_finder_accept_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds every member has to accept a group the finder proposes; silence is a decline (U19.1)
 */
guint
lf_server_config_get_finder_accept_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_finder_fill_after:
 * @self: an #LfServerConfig
 *
 * Returns: seconds the oldest ticket of a queue waits before its group starts short; bots take the empty seats when bots-enabled (0: at once) (U19.1)
 */
guint
lf_server_config_get_finder_fill_after(LfServerConfig *self);

/**
 * lf_server_config_get_finder_level_spread:
 * @self: an #LfServerConfig
 *
 * Returns: the largest difference of levels inside a group the finder forms (U19.1)
 */
guint
lf_server_config_get_finder_level_spread(LfServerConfig *self);

/**
 * lf_server_config_get_finder_raid_size:
 * @self: an #LfServerConfig
 *
 * Returns: the seats of a finder raid: two tanks, a healer per five seats (at least two), damage in the rest (U19.1)
 */
guint
lf_server_config_get_finder_raid_size(LfServerConfig *self);

/**
 * lf_server_config_get_finder_raids:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the dungeons the raid queue offers, as x,y=Name separated by semicolons (empty: any dungeon) (U19.1)
 */
const gchar *
lf_server_config_get_finder_raids(LfServerConfig *self);

/**
 * lf_server_config_get_finder_instances_max:
 * @self: an #LfServerConfig
 *
 * Returns: the most finder instances open at once; a group found while all are in use waits in the queue (U19.1)
 */
guint
lf_server_config_get_finder_instances_max(LfServerConfig *self);

/**
 * lf_server_config_get_finder_instance_empty_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds an instance nobody is inside stays open (U19.1)
 */
guint
lf_server_config_get_finder_instance_empty_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_finder_instance_lifetime:
 * @self: an #LfServerConfig
 *
 * Returns: seconds an instance stays open at most (U19.1)
 */
guint
lf_server_config_get_finder_instance_lifetime(LfServerConfig *self);

/**
 * lf_server_config_get_finder_objective_percent:
 * @self: an #LfServerConfig
 *
 * Returns: the share of the foes of an instance its group slays to complete the shared quest (U19.1)
 */
guint
lf_server_config_get_finder_objective_percent(LfServerConfig *self);

/**
 * lf_server_config_get_finder_reward_gold:
 * @self: an #LfServerConfig
 *
 * Returns: gold each member gets for a completed dungeon (a delve more by tier, a raid twice) (U19.1)
 */
guint
lf_server_config_get_finder_reward_gold(LfServerConfig *self);

/**
 * lf_server_config_get_finder_offline_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds an instance member who went offline keeps the seat, and a restarted realm keeps the tickets of players not back yet (U19.1)
 */
guint
lf_server_config_get_finder_offline_seconds(LfServerConfig *self);

/**
 * lf_server_config_find_finder_raid:
 * @self: an #LfServerConfig
 * @map_x: a map pixel
 * @map_y: a map pixel
 * @out_name: (out) (optional) (transfer full): the raid's name in finder-raids
 * @error: return location for a #GError (a malformed entry)
 *
 * Looks the dungeon at the map pixel up in finder-raids (U19.1).
 *
 * Returns: whether finder-raids names it; %FALSE with @error set for a
 *   malformed finder-raids
 */
gboolean
lf_server_config_find_finder_raid(
	LfServerConfig  *self,
	gint             map_x,
	gint             map_y,
	gchar          **out_name,
	GError         **error
);

/**
 * lf_server_config_get_finder_dungeons:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the dungeons of the random-dungeon queue, as x,y=Name separated by semicolons (U19.1)
 */
const gchar *
lf_server_config_get_finder_dungeons(LfServerConfig *self);

/**
 * lf_server_config_count_finder_dungeons:
 * @self: an #LfServerConfig
 *
 * Returns: the entries of finder-dungeons, %G_MAXUINT when one is malformed (U19.1)
 */
guint
lf_server_config_count_finder_dungeons(LfServerConfig *self);

/**
 * lf_server_config_get_finder_dungeon:
 * @self: an #LfServerConfig
 * @index: an entry of finder-dungeons (from 0)
 * @out_map_x: (out): its map pixel
 * @out_map_y: (out): its map pixel
 * @out_name: (out) (optional) (transfer full): its name
 *
 * Returns: whether the entry exists and reads (U19.1)
 */
gboolean
lf_server_config_get_finder_dungeon(
	LfServerConfig  *self,
	guint            index,
	gint            *out_map_x,
	gint            *out_map_y,
	gchar          **out_name
);

/**
 * lf_server_config_get_content_enabled:
 * @self: an #LfServerConfig
 *
 * Returns: whether the realm runs the big content (M19 U19.4)
 */
gboolean
lf_server_config_get_content_enabled(LfServerConfig *self);

/**
 * lf_server_config_get_content_super_dungeons:
 * @self: an #LfServerConfig
 *
 * Returns: whether groups may start super dungeon runs
 */
gboolean
lf_server_config_get_content_super_dungeons(LfServerConfig *self);

/**
 * lf_server_config_get_content_elite_gates:
 * @self: an #LfServerConfig
 *
 * Returns: whether Elite Gates open on the realm clock
 */
gboolean
lf_server_config_get_content_elite_gates(LfServerConfig *self);

/**
 * lf_server_config_get_content_serpents:
 * @self: an #LfServerConfig
 *
 * Returns: whether sea serpents rise on the realm clock
 */
gboolean
lf_server_config_get_content_serpents(LfServerConfig *self);

/**
 * lf_server_config_get_content_quests:
 * @self: an #LfServerConfig
 *
 * Returns: whether the regions have shared world quest boards
 */
gboolean
lf_server_config_get_content_quests(LfServerConfig *self);

/**
 * lf_server_config_get_content_sea_pixels:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the map pixels of open sea, "X,Y" separated
 *   by semicolons (lf_server_config_list_content_sea_pixels())
 */
const gchar *
lf_server_config_get_content_sea_pixels(LfServerConfig *self);

/**
 * lf_server_config_get_content_run_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: the real seconds a run may last
 */
guint
lf_server_config_get_content_run_seconds(LfServerConfig *self);

/**
 * lf_server_config_list_content_sea_pixels:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer full): the "X,Y" words of content-sea-pixels, trimmed
 */
GStrv
lf_server_config_list_content_sea_pixels(LfServerConfig *self);

/**
 * lf_server_config_get_content_catalogue:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer none): the big content overlay files, separated by
 *   semicolons (lf_server_config_list_content_catalogue())
 */
const gchar *
lf_server_config_get_content_catalogue(LfServerConfig *self);

/**
 * lf_server_config_list_content_catalogue:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer full): the overlay files of content-catalogue,
 *   trimmed, in the order they are read
 */
GStrv
lf_server_config_list_content_catalogue(LfServerConfig *self);

/**
 * lf_server_config_get_foe_tactics:
 * @self: an #LfServerConfig
 *
 * Returns: foes fight with Daggerfall Unity's enhanced combat moves on the server: they size a player up and fall back for a while, and sidestep around their target (the gaps unit)
 */
gboolean
lf_server_config_get_foe_tactics(LfServerConfig *self);

/**
 * lf_server_config_get_death_spirit:
 * @self: an #LfServerConfig
 *
 * Returns: whether a realm death is WoW style and run by the server (release, ghost, stones and spirit healers, resurrection; the gaps unit G5)
 */
gboolean
lf_server_config_get_death_spirit(LfServerConfig *self);

/**
 * lf_server_config_get_death_spirit_corpse_radius:
 * @self: an #LfServerConfig
 *
 * Returns: how near its corpse a ghost rises there and another player offers a resurrection (the gaps unit G5)
 */
gdouble
lf_server_config_get_death_spirit_corpse_radius(LfServerConfig *self);

/**
 * lf_server_config_get_death_spirit_healer_reach:
 * @self: an #LfServerConfig
 *
 * Returns: how near a resurrection stone a ghost rises there (the gaps unit G5)
 */
gdouble
lf_server_config_get_death_spirit_healer_reach(LfServerConfig *self);

/**
 * lf_server_config_get_death_spirit_offer_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: seconds an offered resurrection stands, 0 until declined (the gaps unit G5)
 */
guint
lf_server_config_get_death_spirit_offer_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_death_spirit_health:
 * @self: an #LfServerConfig
 *
 * Returns: percent of the health and spell points a resurrected player rises with (the gaps unit G5)
 */
guint
lf_server_config_get_death_spirit_health(LfServerConfig *self);

/**
 * lf_server_config_get_death_spirit_sickness_seconds:
 * @self: an #LfServerConfig
 *
 * Returns: real seconds the resurrection sickness lasts (the gaps unit G5)
 */
guint
lf_server_config_get_death_spirit_sickness_seconds(LfServerConfig *self);

/**
 * lf_server_config_get_death_spirit_sickness_attributes:
 * @self: an #LfServerConfig
 *
 * Returns: points every attribute loses while the sickness lasts (the gaps unit G5)
 */
guint
lf_server_config_get_death_spirit_sickness_attributes(LfServerConfig *self);

/**
 * lf_server_config_get_death_spirit_durability_loss:
 * @self: an #LfServerConfig
 *
 * Returns: percent of its maximum condition every worn realm item loses at a healer's resurrection (the gaps unit G5)
 */
guint
lf_server_config_get_death_spirit_durability_loss(LfServerConfig *self);

/**
 * lf_server_config_get_realm_law:
 * @self: an #LfServerConfig
 *
 * Returns: whether picking or bashing a locked door of a realm-run
 *   building seen by another player or the town watch is a crime (the
 *   gaps unit G5)
 */
gboolean
lf_server_config_get_realm_law(LfServerConfig *self);

/**
 * lf_server_config_get_realm_law_guards:
 * @self: an #LfServerConfig
 *
 * Returns: the guards of the city watch the realm's law sends for a
 *   criminal (the gaps unit G5)
 */
guint
lf_server_config_get_realm_law_guards(LfServerConfig *self);

/**
 * lf_server_config_get_town_watch:
 * @self: an #LfServerConfig
 *
 * Returns: the guards of the town watch that defend a realm-run room of a
 *   town whose foes fight a player (the gaps unit G5; 0: none)
 */
guint
lf_server_config_get_town_watch(LfServerConfig *self);

/**
 * lf_server_config_get_bank_vault:
 * @self: an #LfServerConfig
 *
 * Returns: banks keep a vault of items for every imported realm character (Daggerfall's banks keep gold only; the gaps unit, G4)
 */
gboolean
lf_server_config_get_bank_vault(LfServerConfig *self);

G_END_DECLS

#endif /* LF_SERVER_CONFIG_H */
