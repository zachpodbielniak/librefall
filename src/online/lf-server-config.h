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
 * lf_server_config_list_bots_rooms:
 * @self: an #LfServerConfig
 *
 * Returns: (transfer full): the room keys of bots-rooms, trimmed
 */
GStrv
lf_server_config_list_bots_rooms(LfServerConfig *self);

G_END_DECLS

#endif /* LF_SERVER_CONFIG_H */
