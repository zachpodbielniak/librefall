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

G_END_DECLS

#endif /* LF_SERVER_CONFIG_H */
