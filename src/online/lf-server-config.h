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

G_END_DECLS

#endif /* LF_SERVER_CONFIG_H */
