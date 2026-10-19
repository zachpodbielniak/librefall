/*
 * lf-server-config.c - the configuration of librefall-server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  The values live in one GValue per property (as in
 * LfConfig), so the YAML loader, --set, --print-config and the typed
 * accessors share the property specs as the single schema.
 */

#include "librefall.h"

#include <yaml-glib.h>
#include <math.h>
#include <string.h>

struct _LfServerConfig {
	GObject parent_instance;
	GValue *values;   /* one per property, indexed by PROP_* */
};

enum {
	PROP_0,
	PROP_REALM_NAME,
	PROP_MOTD,
	PROP_BIND,
	PROP_PORT,
	PROP_STORE,
	PROP_TLS_CERTIFICATE,
	PROP_TLS_KEY,
	PROP_ALLOW_PLAINTEXT,
	PROP_MAX_PLAYERS,
	PROP_ROOM_CAPACITY,
	PROP_MAX_ROOMS,
	PROP_ALLOW_GUESTS,
	PROP_ALLOW_REGISTRATION,
	PROP_GUEST_TOKEN_SECONDS,
	PROP_HELLO_TIMEOUT,
	PROP_IDLE_TIMEOUT,
	PROP_MAX_SPEED,
	PROP_INTEREST_RADIUS,
	PROP_PAGE_BUDGET,
	PROP_AUTH_BURST,
	PROP_AUTH_RATE,
	PROP_FLOOD_STRIKES,
	/* U16.2: presence */
	PROP_SAY_DISTANCE,
	PROP_CHAT_MAX_LENGTH,
	PROP_CHAT_BURST,
	PROP_CHAT_RATE,
	PROP_SOCIAL_BURST,
	PROP_SOCIAL_RATE,
	PROP_MAX_FRIENDS,
	PROP_MAX_IGNORES,
	PROP_MAX_CHANNELS,
	PROP_FLOOD_MUTE,
	PROP_GROUP_OFFLINE_TIMEOUT,
	PROP_GROUP_RANGE,
	/* M16 (U16.5): server-side mods */
	PROP_MODS_DIR,
	PROP_MODS_ALLOW,
	PROP_MOD_TICK_BUDGET,
	PROP_MOD_BUDGET_STRIKES,
	PROP_WORLD_TIME_SCALE,
	PROP_RECEIPT_KEY,
	PROP_ARENA2,
	PROP_ROOM_MEMORY_SECONDS,
	PROP_FOE_RESPAWN_SECONDS,
	PROP_RESPAWN_SECONDS,
	PROP_DEATH_GOLD_PERCENT,
	PROP_REST_HEAL_RATE,
	PROP_INN_HEAL_FACTOR,
	PROP_MAIL_DELAY,
	PROP_MELEE_REACH,
	PROP_ATTACK_INTERVAL,
	PROP_FOE_AGGRO_RADIUS,
	PROP_FOE_ATTACK_INTERVAL,
	PROP_TRAVEL_WAIT_PER_HOUR,
	PROP_TRAVEL_WAIT_MAX,
	PROP_CLOUD_SLOTS,
	PROP_TRAVEL_ENCOUNTERS,
	PROP_BOTS_ENABLED,
	PROP_BOTS_MAX,
	PROP_BOTS_PARTY_SIZE,
	PROP_BOTS_ROOMS,
	PROP_BOTS_PER_ROOM,
	PROP_BOTS_LEVEL,
	PROP_BOTS_DIFFICULTY,
	PROP_BOTS_LOOT,
	PROP_BOTS_FILL_PERIOD,
	PROP_BOTS_THINKS_PER_TICK,
	PROP_ROOM_NAVIGATION,
	PROP_FOE_RANGED,
	PROP_SHOOT_RANGE,
	PROP_SPELL_RANGE,
	/* M18 (U18.1): trade and the auction houses */
	PROP_MARKET,
	PROP_MARKET_CUT,
	PROP_MARKET_REALM_CUT,
	PROP_MARKET_DEPOSIT,
	PROP_MARKET_MIN_DEPOSIT,
	PROP_MARKET_MAX_LISTINGS,
	PROP_MARKET_HOUSE_LISTINGS,
	PROP_MARKET_MAX_PRICE,
	PROP_MARKET_PRICE_FACTOR,
	PROP_MARKET_MAX_DEPOSIT_GOLD,
	PROP_MARKET_RATE,
	PROP_MARKET_BURST,
	PROP_TRADE_DISTANCE,
	/* M18 (U18.2): professions and crafting orders */
	PROP_CRAFTING,
	PROP_CRAFTING_CUT,
	PROP_CRAFTING_CLAIM_SECONDS,
	PROP_CRAFTING_MAX_ORDERS,
	PROP_CRAFTING_BOARD_SIZE,
	PROP_CRAFTING_MAX_FEE,
	PROP_CRAFTING_MAX_MATERIALS,
	PROP_CRAFTING_GATHER_COOLDOWN,
	PROP_CRAFTING_WRIT_REWARD,
	PROP_CRAFTING_RATE,
	PROP_CRAFTING_BURST,
	/* M18 (U18.3): the estate and the wagon warden */
	PROP_ESTATE_ENABLED,
	PROP_ESTATE_PRICE_PERCENT,
	PROP_ESTATE_SALE_CUT,
	PROP_ESTATE_ARREARS,
	PROP_ESTATE_WEEK_SECONDS,
	PROP_WARDEN_TOW_HOURS,
	PROP_WARDEN_TOW_FEE,
	PROP_WARDEN_REACH,
	PROP_FINDER_ENABLED,
	PROP_FINDER_QUEUE_TIMEOUT,
	PROP_FINDER_ACCEPT_SECONDS,
	PROP_FINDER_FILL_AFTER,
	PROP_FINDER_LEVEL_SPREAD,
	PROP_FINDER_RAID_SIZE,
	PROP_FINDER_RAIDS,
	PROP_FINDER_INSTANCES_MAX,
	PROP_FINDER_INSTANCE_EMPTY_SECONDS,
	PROP_FINDER_INSTANCE_LIFETIME,
	PROP_FINDER_OBJECTIVE_PERCENT,
	PROP_FINDER_REWARD_GOLD,
	PROP_FINDER_OFFLINE_SECONDS,
	PROP_FINDER_DUNGEONS,
	PROP_PVP_ENABLED,
	PROP_PVP_WILD_ZONES,
	PROP_PVP_PROTECT_SECONDS,
	PROP_PVP_KILL_HONOR,
	PROP_PVP_HONOR_REPEAT_SECONDS,
	PROP_PVP_DUEL_RANGE,
	PROP_PVP_DUEL_SECONDS,
	PROP_PVP_QUEUE_SECONDS,
	PROP_PVP_RATING_SPREAD,
	PROP_PVP_BOT_FILL_SECONDS,
	PROP_PVP_BATTLEGROUND_SIZE,
	PROP_PVP_ENTER_SECONDS,
	PROP_PVP_COUNTDOWN_SECONDS,
	PROP_PVP_END_SECONDS,
	PROP_PVP_ARENA_SECONDS,
	PROP_PVP_BATTLEGROUND_SECONDS,
	PROP_PVP_RESPAWN_SECONDS,
	PROP_PVP_RECONNECT_SECONDS,
	PROP_PVP_DESERTER_SECONDS,
	PROP_PVP_FLAG_CAPTURES,
	PROP_PVP_RESOURCE_TARGET,
	PROP_PVP_SIEGE_HOLD_SECONDS,
	PROP_PVP_GATE_HEALTH,
	PROP_PVP_SEASON_DAYS,
	PROP_PVP_BASE_RATING,
	PROP_PVP_RATING_K,
	PROP_PVP_WIN_HONOR,
	PROP_PVP_LOSS_HONOR,
	PROP_PVP_SEASON_HONOR,
	PROP_RAIDS_ENABLED,
	PROP_RAIDS_SITES,
	PROP_RAIDS_TAG_RANGE,
	PROP_RAIDS_TAG_SECONDS,
	PROP_RAIDS_MIN_SHARE,
	PROP_RAIDS_BOSS_INTERVAL_HOURS,
	PROP_RAIDS_GATE_INTERVAL_HOURS,
	PROP_RAIDS_GATE_CHANCE,
	PROP_RAIDS_GATE_LIFETIME_HOURS,
	PROP_RAIDS_GATE_WAVE_SECONDS,
	PROP_RAIDS_GATE_WAVES,
	PROP_RAIDS_TOWN_INTERVAL_HOURS,
	PROP_RAIDS_TOWN_CHANCE,
	PROP_RAIDS_TOWN_LIMIT_SECONDS,
	PROP_RAIDS_TOWN_WAVES,
	PROP_RAIDS_WAVE_SIZE,
	PROP_RAIDS_HEALTH_BASE,
	PROP_RAIDS_HEALTH_PER_LEVEL,
	PROP_RAIDS_RESET_SECONDS,
	PROP_RAIDS_LOCKOUT_DAY,
	PROP_RAIDS_LOCKOUT_HOUR,
	PROP_RAIDS_MOUNT_CHANCE,
	PROP_RAIDS_TOWN_WATCH,
	PROP_RAIDS_REPAIR_HOURS,
	PROP_RAIDS_PLANE_BLOCKS,
	PROP_CONTENT_ENABLED,
	PROP_CONTENT_SUPER_DUNGEONS,
	PROP_CONTENT_ELITE_GATES,
	PROP_CONTENT_SERPENTS,
	PROP_CONTENT_QUESTS,
	PROP_CONTENT_SEA_PIXELS,
	PROP_CONTENT_RUN_SECONDS,
	PROP_CONTENT_CATALOGUE,
	PROP_FOE_TACTICS,
	PROP_DATAGRAMS,
	/* the gaps unit G5: the realm's WoW style death */
	PROP_DEATH_SPIRIT,
	PROP_DEATH_SPIRIT_CORPSE_RADIUS,
	PROP_DEATH_SPIRIT_HEALER_REACH,
	PROP_DEATH_SPIRIT_OFFER_SECONDS,
	PROP_DEATH_SPIRIT_HEALTH,
	PROP_DEATH_SPIRIT_SICKNESS_SECONDS,
	PROP_DEATH_SPIRIT_SICKNESS_ATTRIBUTES,
	PROP_DEATH_SPIRIT_DURABILITY_LOSS,
	PROP_REALM_LAW,
	PROP_REALM_LAW_GUARDS,
	PROP_TOWN_WATCH,
	PROP_BANK_VAULT,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE(LfServerConfig, lf_server_config, G_TYPE_OBJECT)

#define RW_FLAGS (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY)

static void
lf_server_config_finalize(GObject *object)
{
	LfServerConfig *self;
	guint i;

	self = LF_SERVER_CONFIG(object);
	for (i = 1; i < N_PROPS; i++)
		g_value_unset(&self->values[i]);
	g_free(self->values);

	G_OBJECT_CLASS(lf_server_config_parent_class)->finalize(object);
}

static void
lf_server_config_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfServerConfig *self;

	self = LF_SERVER_CONFIG(object);
	if (prop_id == 0 || prop_id >= N_PROPS) {
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		return;
	}
	g_value_copy(&self->values[prop_id], value);
}

static void
lf_server_config_set_property(
	GObject      *object,
	guint         prop_id,
	const GValue *value,
	GParamSpec   *pspec
){
	LfServerConfig *self;

	self = LF_SERVER_CONFIG(object);
	if (prop_id == 0 || prop_id >= N_PROPS) {
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		return;
	}
	if (g_param_values_cmp(pspec, &self->values[prop_id], value) == 0)
		return;
	g_value_copy(value, &self->values[prop_id]);
	g_object_notify_by_pspec(object, pspec);
}

static void
lf_server_config_class_init(LfServerConfigClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->finalize = lf_server_config_finalize;
	object_class->get_property = lf_server_config_get_property;
	object_class->set_property = lf_server_config_set_property;

	/**
	 * LfServerConfig:realm-name:
	 *
	 * The realm's name, shown by the client's connect window.
	 */
	properties[PROP_REALM_NAME] = g_param_spec_string("realm-name", NULL,
		"The realm's name, shown in the client's connect window and HUD",
		"librefall", RW_FLAGS);

	/**
	 * LfServerConfig:motd:
	 *
	 * The message of the day.
	 */
	properties[PROP_MOTD] = g_param_spec_string("motd", NULL,
		"The message of the day, shown to every player who logs in (empty: none)",
		"", RW_FLAGS);

	/**
	 * LfServerConfig:bind:
	 *
	 * The listen address.
	 */
	properties[PROP_BIND] = g_param_spec_string("bind", NULL,
		"The address to listen on (empty: every interface)",
		"", RW_FLAGS);

	/**
	 * LfServerConfig:port:
	 *
	 * The TCP port.
	 */
	properties[PROP_PORT] = g_param_spec_uint("port", NULL,
		"The TCP port to listen on (0: any free port, reported at start)",
		0, 65535, LF_ONLINE_DEFAULT_PORT, RW_FLAGS);

	/**
	 * LfServerConfig:store:
	 *
	 * Where accounts and realm state live.
	 */
	properties[PROP_STORE] = g_param_spec_string("store", NULL,
		"The persistent store: a SQLite file, or postgres: and a libpq connection string "
		"(empty: $XDG_DATA_HOME/librefall-server/realm.db)",
		"", RW_FLAGS);

	/**
	 * LfServerConfig:tls-certificate:
	 *
	 * The server's PEM certificate.
	 */
	properties[PROP_TLS_CERTIFICATE] = g_param_spec_string("tls-certificate", NULL,
		"The server's PEM certificate (chain) for TLS (librefall-server --generate-cert makes one)",
		"", RW_FLAGS);

	/**
	 * LfServerConfig:tls-key:
	 *
	 * The server's PEM private key.
	 */
	properties[PROP_TLS_KEY] = g_param_spec_string("tls-key", NULL,
		"The server's PEM private key for TLS",
		"", RW_FLAGS);

	/**
	 * LfServerConfig:allow-plaintext:
	 *
	 * Development only: no TLS on a loopback address.
	 */
	properties[PROP_ALLOW_PLAINTEXT] = g_param_spec_boolean("allow-plaintext", NULL,
		"Development only: run without TLS, allowed only when bind is a loopback address",
		FALSE, RW_FLAGS);

	/**
	 * LfServerConfig:max-players:
	 *
	 * The most simultaneous players.
	 */
	properties[PROP_MAX_PLAYERS] = g_param_spec_uint("max-players", NULL,
		"The most players (and open connections) at once",
		1, 100000, 64, RW_FLAGS);

	/**
	 * LfServerConfig:room-capacity:
	 *
	 * The most players in one room.
	 */
	properties[PROP_ROOM_CAPACITY] = g_param_spec_uint("room-capacity", NULL,
		"The most players in one room (a map pixel, dungeon or interior)",
		1, 10000, 64, RW_FLAGS);

	/**
	 * LfServerConfig:max-rooms:
	 *
	 * The most rooms open at once.
	 */
	properties[PROP_MAX_ROOMS] = g_param_spec_uint("max-rooms", NULL,
		"The most rooms open at once; entering another space is refused beyond it",
		1, 1000000, 4096, RW_FLAGS);

	/**
	 * LfServerConfig:allow-guests:
	 *
	 * Whether guests may play.
	 */
	properties[PROP_ALLOW_GUESTS] = g_param_spec_boolean("allow-guests", NULL,
		"Whether players may join as guests without an account",
		TRUE, RW_FLAGS);

	/**
	 * LfServerConfig:allow-registration:
	 *
	 * Whether clients may create accounts.
	 */
	properties[PROP_ALLOW_REGISTRATION] = g_param_spec_boolean("allow-registration", NULL,
		"Whether clients may create accounts (off: librefall-server --create-account only)",
		TRUE, RW_FLAGS);

	/**
	 * LfServerConfig:guest-token-seconds:
	 *
	 * How long a guest's token lasts.
	 */
	properties[PROP_GUEST_TOKEN_SECONDS] = g_param_spec_uint("guest-token-seconds", NULL,
		"How long a guest's session token resumes the guest, in seconds",
		60, 7 * 86400, 3600, RW_FLAGS);

	/**
	 * LfServerConfig:hello-timeout:
	 *
	 * Seconds a new connection has to log in.
	 */
	properties[PROP_HELLO_TIMEOUT] = g_param_spec_uint("hello-timeout", NULL,
		"Seconds a new connection has to send its hello before it is closed",
		1, 300, 10, RW_FLAGS);

	/**
	 * LfServerConfig:idle-timeout:
	 *
	 * Seconds of silence before a player is logged out.
	 */
	properties[PROP_IDLE_TIMEOUT] = g_param_spec_uint("idle-timeout", NULL,
		"Seconds without any message before a player is logged out",
		5, 86400, 120, RW_FLAGS);

	/**
	 * LfServerConfig:max-speed:
	 *
	 * The fastest a player may move.
	 */
	properties[PROP_MAX_SPEED] = g_param_spec_double("max-speed", NULL,
		"The fastest a player may move, in world units per second; faster input is clamped",
		1.0, 100000.0, 60.0, RW_FLAGS);

	/**
	 * LfServerConfig:interest-radius:
	 *
	 * How far players see replicated entities.
	 */
	properties[PROP_INTEREST_RADIUS] = g_param_spec_double("interest-radius", NULL,
		"How far a player sees other players and replicated objects, in world units",
		1.0, 100000.0, 200.0, RW_FLAGS);

	/**
	 * LfServerConfig:page-budget:
	 *
	 * The largest replication page.
	 */
	properties[PROP_PAGE_BUDGET] = g_param_spec_uint("page-budget", NULL,
		"The largest replication page sent to one player per tick, in bytes",
		128, 1000000, 16384, RW_FLAGS);

	/**
	 * LfServerConfig:auth-burst:
	 *
	 * Hellos one address may send at once.
	 */
	properties[PROP_AUTH_BURST] = g_param_spec_uint("auth-burst", NULL,
		"Log-in attempts one address may make at once",
		1, 1000, 5, RW_FLAGS);

	/**
	 * LfServerConfig:auth-rate:
	 *
	 * Hellos per second one address regains.
	 */
	properties[PROP_AUTH_RATE] = g_param_spec_double("auth-rate", NULL,
		"Log-in attempts per second one address regains",
		0.001, 1000.0, 0.2, RW_FLAGS);

	/**
	 * LfServerConfig:flood-strikes:
	 *
	 * Dropped messages before a flooding player is removed.
	 */
	properties[PROP_FLOOD_STRIKES] = g_param_spec_uint("flood-strikes", NULL,
		"Messages dropped by the rate limit before a flooding player is removed",
		1, 100000, 50, RW_FLAGS);

	/**
	 * LfServerConfig:say-distance:
	 *
	 * How far /say and emotes carry in a room, in world units (U16.2).
	 */
	properties[PROP_SAY_DISTANCE] = g_param_spec_double("say-distance", NULL,
		"How far /say and emotes carry in a room, in world units",
		1.0, 100000.0, 40.0, RW_FLAGS);

	/**
	 * LfServerConfig:chat-max-length:
	 *
	 * The longest chat line in characters (U16.2).
	 */
	properties[PROP_CHAT_MAX_LENGTH] = g_param_spec_uint("chat-max-length", NULL,
		"The longest chat line in characters",
		1, 500, 255, RW_FLAGS);

	/**
	 * LfServerConfig:chat-burst:
	 *
	 * Chat lines, emotes and rolls one player may send at once (U16.2).
	 */
	properties[PROP_CHAT_BURST] = g_param_spec_uint("chat-burst", NULL,
		"Chat lines, emotes and rolls one player may send at once",
		1, 1000, 5, RW_FLAGS);

	/**
	 * LfServerConfig:chat-rate:
	 *
	 * Chat lines per second a player regains (U16.2).
	 */
	properties[PROP_CHAT_RATE] = g_param_spec_double("chat-rate", NULL,
		"Chat lines per second a player regains",
		0.001, 1000.0, 1.0, RW_FLAGS);

	/**
	 * LfServerConfig:social-burst:
	 *
	 * Friend, ignore, channel, report and staff requests one player may make at once (U16.2).
	 */
	properties[PROP_SOCIAL_BURST] = g_param_spec_uint("social-burst", NULL,
		"Friend, ignore, channel, report and staff requests one player may make at once",
		1, 1000, 10, RW_FLAGS);

	/**
	 * LfServerConfig:social-rate:
	 *
	 * Social requests per second a player regains (U16.2).
	 */
	properties[PROP_SOCIAL_RATE] = g_param_spec_double("social-rate", NULL,
		"Social requests per second a player regains",
		0.001, 1000.0, 0.5, RW_FLAGS);

	/**
	 * LfServerConfig:max-friends:
	 *
	 * Friends and pending requests one account keeps (U16.2).
	 */
	properties[PROP_MAX_FRIENDS] = g_param_spec_uint("max-friends", NULL,
		"Friends and pending requests one account keeps",
		1, 1000, 100, RW_FLAGS);

	/**
	 * LfServerConfig:max-ignores:
	 *
	 * Players one account may ignore (U16.2).
	 */
	properties[PROP_MAX_IGNORES] = g_param_spec_uint("max-ignores", NULL,
		"Players one account may ignore",
		1, 1000, 100, RW_FLAGS);

	/**
	 * LfServerConfig:max-channels:
	 *
	 * Chat channels one player may be in (realm and trade count) (U16.2).
	 */
	properties[PROP_MAX_CHANNELS] = g_param_spec_uint("max-channels", NULL,
		"Chat channels one player may be in (realm and trade count)",
		2, 100, 10, RW_FLAGS);

	/**
	 * LfServerConfig:flood-mute:
	 *
	 * Seconds a player is muted after ten chat lines dropped by the rate limit within a minute (0: never) (U16.2).
	 */
	properties[PROP_FLOOD_MUTE] = g_param_spec_uint("flood-mute", NULL,
		"Seconds a player is muted after ten chat lines dropped by the rate limit within a minute (0: never)",
		0, 86400, 300, RW_FLAGS);

	/**
	 * LfServerConfig:group-offline-timeout:
	 *
	 * Seconds a group keeps an offline member (U16.3); 0 keeps them
	 * until they leave.
	 */
	properties[PROP_GROUP_OFFLINE_TIMEOUT] = g_param_spec_uint("group-offline-timeout", NULL,
		"Seconds a party or raid group keeps a member who went offline (0: until they leave)",
		0, 30 * 24 * 3600, 1800, RW_FLAGS);

	/**
	 * LfServerConfig:group-range:
	 *
	 * How near a group member must be (in the same room) to share kill
	 * credit and loot (U16.3).
	 */
	properties[PROP_GROUP_RANGE] = g_param_spec_double("group-range", NULL,
		"How near, in the same room, a group member shares kill credit and loot (world units)",
		1.0, 100000.0, 100.0, RW_FLAGS);

	/**
	 * LfServerConfig:mods-dir:
	 *
	 * Where the server's mods live (M16 U16.5).
	 */
	properties[PROP_MODS_DIR] = g_param_spec_string("mods-dir", NULL,
		"The directory of server-side mods, one sub-directory each (empty: no mods)",
		"", RW_FLAGS);

	/**
	 * LfServerConfig:mods-allow:
	 *
	 * The server mods that may load (M16 U16.5).
	 */
	properties[PROP_MODS_ALLOW] = g_param_spec_string("mods-allow", NULL,
		"The ids of the server mods that may load, comma separated; a mod not listed never "
		"runs (server mods run with the server's privileges)",
		"", RW_FLAGS);

	/**
	 * LfServerConfig:mod-tick-budget:
	 *
	 * Microseconds of every tick one mod may spend (M16 U16.5).
	 */
	properties[PROP_MOD_TICK_BUDGET] = g_param_spec_uint("mod-tick-budget", NULL,
		"Microseconds of every 50 ms tick one mod's tick function may run",
		100, 1000000, 2000, RW_FLAGS);

	/**
	 * LfServerConfig:mod-budget-strikes:
	 *
	 * Ticks in a row over budget before a mod is suspended (M16 U16.5).
	 */
	properties[PROP_MOD_BUDGET_STRIKES] = g_param_spec_uint("mod-budget-strikes", NULL,
		"Ticks in a row a mod may run over its budget before it is suspended",
		1, 100000, 20, RW_FLAGS);
	/* LfServerConfig:world-time-scale (U17.1) */
	properties[PROP_WORLD_TIME_SCALE] = g_param_spec_double("world-time-scale", NULL,
		"Game seconds per real second of the realm clock (U17.1)",
		0.0, 1000.0, 12.0, RW_FLAGS);

	/* LfServerConfig:receipt-key (U17.1) */
	properties[PROP_RECEIPT_KEY] = g_param_spec_string("receipt-key", NULL,
		"The file of the server's receipt signing key (empty: receipt.key next to the store; created mode 0600 when missing) (U17.1)",
		"", RW_FLAGS);

	/* LfServerConfig:arena2 (U17.1) */
	properties[PROP_ARENA2] = g_param_spec_string("arena2", NULL,
		"The server's own ARENA2 directory: rooms are built by a headless session from it (empty: rooms hold only what plans give them) (U17.1)",
		"", RW_FLAGS);

	/* LfServerConfig:room-memory-seconds (U17.1) */
	properties[PROP_ROOM_MEMORY_SECONDS] = g_param_spec_uint("room-memory-seconds", NULL,
		"Seconds an empty room remembers its cleared foes, opened doors and taken loot (0: forgets when empty) (U17.1)",
		0, 30 * 24 * 3600, 3600, RW_FLAGS);

	/* LfServerConfig:foe-respawn-seconds (U17.1) */
	properties[PROP_FOE_RESPAWN_SECONDS] = g_param_spec_uint("foe-respawn-seconds", NULL,
		"Seconds before a slain foe stands again (0: not while the room remembers it) (U17.1)",
		0, 30 * 24 * 3600, 900, RW_FLAGS);

	/* LfServerConfig:respawn-seconds (U17.1) */
	properties[PROP_RESPAWN_SECONDS] = g_param_spec_uint("respawn-seconds", NULL,
		"Seconds a dead player waits before standing again at the room's start (U17.1)",
		0, 3600, 5, RW_FLAGS);

	/* LfServerConfig:death-gold-percent (U17.1) */
	properties[PROP_DEATH_GOLD_PERCENT] = g_param_spec_uint("death-gold-percent", NULL,
		"Percent of the realm character's gold a death costs (U17.1)",
		0, 100, 10, RW_FLAGS);

	/* LfServerConfig:rest-heal-rate (U17.1) */
	properties[PROP_REST_HEAL_RATE] = g_param_spec_double("rest-heal-rate", NULL,
		"Health a resting player regains per real second (U17.1)",
		0.0, 1000.0, 1.0, RW_FLAGS);

	/* LfServerConfig:inn-heal-factor (U17.1) */
	properties[PROP_INN_HEAL_FACTOR] = g_param_spec_double("inn-heal-factor", NULL,
		"How much faster rest heals in an inn (U17.1)",
		1.0, 100.0, 3.0, RW_FLAGS);

	/* LfServerConfig:mail-delay (U17.1) */
	properties[PROP_MAIL_DELAY] = g_param_spec_uint("mail-delay", NULL,
		"Seconds before a letter is delivered (U17.1)",
		0, 7 * 24 * 3600, 60, RW_FLAGS);

	/* LfServerConfig:melee-reach (U17.1) */
	properties[PROP_MELEE_REACH] = g_param_spec_double("melee-reach", NULL,
		"How far a player's blow reaches a foe or a hand reaches a door or container, world units (U17.1)",
		0.5, 100.0, 3.0, RW_FLAGS);

	/* LfServerConfig:attack-interval (U17.1) */
	properties[PROP_ATTACK_INTERVAL] = g_param_spec_double("attack-interval", NULL,
		"The shortest time between two blows of a player, seconds (U17.1)",
		0.05, 10.0, 0.4, RW_FLAGS);

	/* LfServerConfig:foe-aggro-radius (U17.1) */
	properties[PROP_FOE_AGGRO_RADIUS] = g_param_spec_double("foe-aggro-radius", NULL,
		"How near a player draws a foe of a server-run room, world units (U17.1)",
		0.0, 1000.0, 12.0, RW_FLAGS);

	/* LfServerConfig:foe-attack-interval (U17.1) */
	properties[PROP_FOE_ATTACK_INTERVAL] = g_param_spec_double("foe-attack-interval", NULL,
		"Seconds between two blows of a foe (U17.1)",
		0.05, 60.0, 1.5, RW_FLAGS);

	/* LfServerConfig:travel-wait-per-hour (U17.1) */
	properties[PROP_TRAVEL_WAIT_PER_HOUR] = g_param_spec_double("travel-wait-per-hour", NULL,
		"Real seconds a fast journey online waits per game hour it takes (the realm's time never skips) (U17.1)",
		0.0, 3600.0, 0.5, RW_FLAGS);

	/* LfServerConfig:travel-wait-max (U17.1) */
	properties[PROP_TRAVEL_WAIT_MAX] = g_param_spec_double("travel-wait-max", NULL,
		"The longest real wait of a fast journey online, seconds (U17.1)",
		0.0, 3600.0, 60.0, RW_FLAGS);

	/* LfServerConfig:cloud-slots (U17.1) */
	properties[PROP_CLOUD_SLOTS] = g_param_spec_uint("cloud-slots", NULL,
		"Cloud save slots per account (0: no cloud saves) (U17.1)",
		0, 64, 5, RW_FLAGS);

	/* LfServerConfig:travel-encounters (U17.1) */
	properties[PROP_TRAVEL_ENCOUNTERS] = g_param_spec_boolean("travel-encounters", NULL,
		"Online fast journeys may be cut short by an ambush (librefall's travel encounters; classic: never) (U17.1)",
		FALSE, RW_FLAGS);

	/* LfServerConfig:bots-enabled (U17.3) */
	properties[PROP_BOTS_ENABLED] = g_param_spec_boolean("bots-enabled", NULL,
		"Whether the realm runs bots: fill-ins a party asks for and the crews of bots-rooms (U17.3)",
		FALSE, RW_FLAGS);

	/* LfServerConfig:bots-max (U17.3) */
	properties[PROP_BOTS_MAX] = g_param_spec_uint("bots-max", NULL,
		"The most bots playing at once; each takes a seat, which a player gets back when the realm is full (U17.3)",
		0, 4096, 32, RW_FLAGS);

	/* LfServerConfig:bots-party-size (U17.3) */
	properties[PROP_BOTS_PARTY_SIZE] = g_param_spec_uint("bots-party-size", NULL,
		"A party filled with bots grows to at most this many members; a bot leaves when a player would not fit (U17.3)",
		2, LF_PARTY_MAX_MEMBERS, LF_PARTY_MAX_MEMBERS, RW_FLAGS);

	/* LfServerConfig:bots-rooms (U17.3) */
	properties[PROP_BOTS_ROOMS] = g_param_spec_string("bots-rooms", NULL,
		"Room keys, separated by semicolons, where a crew of bots plays while too few players are there (U17.3)",
		"", RW_FLAGS);

	/* LfServerConfig:bots-per-room (U17.3) */
	properties[PROP_BOTS_PER_ROOM] = g_param_spec_uint("bots-per-room", NULL,
		"Bots and players a room of bots-rooms is kept at: bots leave as players come (U17.3)",
		0, LF_PARTY_MAX_MEMBERS, 4, RW_FLAGS);

	/* LfServerConfig:bots-level (U17.3) */
	properties[PROP_BOTS_LEVEL] = g_param_spec_uint("bots-level", NULL,
		"The level of a room crew's bots (a party's fill-ins take the level of the player who asked) (U17.3)",
		1, 100, 5, RW_FLAGS);

	/* LfServerConfig:bots-difficulty (U17.3) */
	properties[PROP_BOTS_DIFFICULTY] = g_param_spec_string("bots-difficulty", NULL,
		"How well the bots play: easy, normal, hard or expert (U17.3)",
		"normal", RW_FLAGS);

	/* LfServerConfig:bots-loot (U17.3) */
	properties[PROP_BOTS_LOOT] = g_param_spec_string("bots-loot", NULL,
		"What bots take from piles and bodies: none, gold, valuables or all (U17.3)",
		"none", RW_FLAGS);

	/* LfServerConfig:bots-fill-period (U17.3) */
	properties[PROP_BOTS_FILL_PERIOD] = g_param_spec_uint("bots-fill-period", NULL,
		"Game seconds between two checks that bring crews back to bots-rooms (U17.3)",
		60, 7 * 24 * 3600, 600, RW_FLAGS);

	/* LfServerConfig:bots-thinks-per-tick (U17.3) */
	properties[PROP_BOTS_THINKS_PER_TICK] = g_param_spec_uint("bots-thinks-per-tick", NULL,
		"The most bot decisions per realm tick (50 ms): the bots' share of the server's time (U17.3)",
		1, 100000, 64, RW_FLAGS);

	/* LfServerConfig:room-navigation (U17.5) */
	properties[PROP_ROOM_NAVIGATION] = g_param_spec_boolean("room-navigation", NULL,
		"Bake the walk and sight mesh of rooms whose plan carries geometry: foes path round walls and through doors, shots and spells need a clear line (U17.5)",
		TRUE, RW_FLAGS);

	/* LfServerConfig:foe-ranged (U17.5) */
	properties[PROP_FOE_RANGED] = g_param_spec_boolean("foe-ranged", NULL,
		"Foes with Daggerfall's ranged combat shoot arrows and spellcasting foes cast their spells (U17.5)",
		TRUE, RW_FLAGS);

	/* LfServerConfig:shoot-range (U17.5) */
	properties[PROP_SHOOT_RANGE] = g_param_spec_double("shoot-range", NULL,
		"The longest shot of a player's bow, world units (U17.5)",
		1.0, 1000.0, 51.2, RW_FLAGS);

	/* LfServerConfig:spell-range (U17.5) */
	properties[PROP_SPELL_RANGE] = g_param_spec_double("spell-range", NULL,
		"The longest reach of a spell cast at range, world units (U17.5)",
		1.0, 1000.0, 51.2, RW_FLAGS);
	/* --- M18 (U18.1): trade and the auction houses --- */

	/**
	 * LfServerConfig:market:
	 *
	 * Whether the realm runs player trade and the auction houses.
	 */
	properties[PROP_MARKET] = g_param_spec_boolean("market", NULL,
		"Run player trade and the auction houses",
		TRUE, RW_FLAGS);

	/**
	 * LfServerConfig:market-cut:
	 *
	 * The regional houses' share of a sale, per mille.
	 */
	properties[PROP_MARKET_CUT] = g_param_spec_uint("market-cut", NULL,
		"The regional houses' cut of a sale, per mille (50 = 5 %)",
		0, 1000, 50, RW_FLAGS);

	/**
	 * LfServerConfig:market-realm-cut:
	 *
	 * The realm-wide house's share of a sale, per mille.
	 */
	properties[PROP_MARKET_REALM_CUT] = g_param_spec_uint("market-realm-cut", NULL,
		"The realm-wide house's cut of a sale, per mille",
		0, 1000, 75, RW_FLAGS);

	/**
	 * LfServerConfig:market-deposit:
	 *
	 * The deposit of a short lot, per mille of its minimum bid.
	 */
	properties[PROP_MARKET_DEPOSIT] = g_param_spec_uint("market-deposit", NULL,
		"The deposit of a 12-hour lot, per mille of its minimum bid (doubled for 24 hours, four times for 48)",
		0, 1000, 20, RW_FLAGS);

	/**
	 * LfServerConfig:market-min-deposit:
	 *
	 * The smallest deposit of a short lot.
	 */
	properties[PROP_MARKET_MIN_DEPOSIT] = g_param_spec_uint("market-min-deposit", NULL,
		"The smallest deposit of a 12-hour lot, in gold",
		0, 1000000, 1, RW_FLAGS);

	/**
	 * LfServerConfig:market-max-listings:
	 *
	 * Open lots one account may have in all houses together.
	 */
	properties[PROP_MARKET_MAX_LISTINGS] = g_param_spec_uint("market-max-listings", NULL,
		"Open lots one account may have in all houses together",
		1, 1000, 20, RW_FLAGS);

	/**
	 * LfServerConfig:market-house-listings:
	 *
	 * Open lots one house holds.
	 */
	properties[PROP_MARKET_HOUSE_LISTINGS] = g_param_spec_uint("market-house-listings", NULL,
		"Open lots one house holds",
		1, 800, 500, RW_FLAGS);

	/**
	 * LfServerConfig:market-max-price:
	 *
	 * The highest minimum bid, buyout or bid.
	 */
	properties[PROP_MARKET_MAX_PRICE] = g_param_spec_uint("market-max-price", NULL,
		"The highest minimum bid, buyout or bid, in gold",
		1, G_MAXUINT32, 10000000, RW_FLAGS);

	/**
	 * LfServerConfig:market-price-factor:
	 *
	 * The highest price as a multiple of the item's value (0: no bound).
	 */
	properties[PROP_MARKET_PRICE_FACTOR] = g_param_spec_uint("market-price-factor", NULL,
		"The highest minimum bid or buyout as a multiple of the item's value (0: no such bound)",
		0, 1000000, 1000, RW_FLAGS);

	/**
	 * LfServerConfig:market-max-deposit-gold:
	 *
	 * The most gold one deposit into the purse may bring.
	 */
	properties[PROP_MARKET_MAX_DEPOSIT_GOLD] = g_param_spec_uint("market-max-deposit-gold", NULL,
		"The most gold one deposit into a purse may bring",
		1, G_MAXUINT32, 1000000, RW_FLAGS);

	/**
	 * LfServerConfig:market-rate:
	 *
	 * Market and trade requests per second one player regains.
	 */
	properties[PROP_MARKET_RATE] = g_param_spec_double("market-rate", NULL,
		"Market and trade requests per second one player regains",
		0.01, 1000.0, 4.0, RW_FLAGS);

	/**
	 * LfServerConfig:market-burst:
	 *
	 * Market and trade requests one player may make at once.
	 */
	properties[PROP_MARKET_BURST] = g_param_spec_uint("market-burst", NULL,
		"Market and trade requests one player may make at once",
		1, 10000, 20, RW_FLAGS);

	/**
	 * LfServerConfig:trade-distance:
	 *
	 * How close two players stand to trade.
	 */
	properties[PROP_TRADE_DISTANCE] = g_param_spec_double("trade-distance", NULL,
		"How close two players stand to trade, in metres, in the same room",
		0.5, 1000.0, 5.0, RW_FLAGS);

	/* --- M18 (U18.2): professions and crafting orders --- */

	/**
	 * LfServerConfig:crafting:
	 *
	 * Run online professions, the notice board and crafting orders.
	 */
	properties[PROP_CRAFTING] = g_param_spec_boolean("crafting", NULL,
		"Run online professions, the notice board and crafting orders",
		TRUE, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-cut:
	 *
	 * The guild's cut of a crafting order's fee, per mille.
	 */
	properties[PROP_CRAFTING_CUT] = g_param_spec_uint("crafting-cut", NULL,
		"The guild's cut of a crafting order's fee, per mille",
		0, 1000, 50, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-claim-seconds:
	 *
	 * How long a crafter holds a claimed order before others may take it, in seconds.
	 */
	properties[PROP_CRAFTING_CLAIM_SECONDS] = g_param_spec_uint("crafting-claim-seconds", NULL,
		"How long a crafter holds a claimed order before others may take it, in seconds",
		60, 604800, 3600, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-max-orders:
	 *
	 * Open crafting orders one account may post.
	 */
	properties[PROP_CRAFTING_MAX_ORDERS] = g_param_spec_uint("crafting-max-orders", NULL,
		"Open crafting orders one account may post",
		1, 1000, 10, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-board-size:
	 *
	 * Open crafting orders the notice board holds.
	 */
	properties[PROP_CRAFTING_BOARD_SIZE] = g_param_spec_uint("crafting-board-size", NULL,
		"Open crafting orders the notice board holds",
		1, 100000, 500, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-max-fee:
	 *
	 * The highest fee of a crafting order, in gold.
	 */
	properties[PROP_CRAFTING_MAX_FEE] = g_param_spec_uint("crafting-max-fee", NULL,
		"The highest fee of a crafting order, in gold",
		1, G_MAXUINT32, 1000000, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-max-materials:
	 *
	 * The most units one material deposit may bring into the realm materials.
	 */
	properties[PROP_CRAFTING_MAX_MATERIALS] = g_param_spec_uint("crafting-max-materials", NULL,
		"The most units one material deposit may bring into the realm materials",
		1, 1000000, 1000, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-gather-cooldown:
	 *
	 * Seconds between two gathers of one node kind by one account.
	 */
	properties[PROP_CRAFTING_GATHER_COOLDOWN] = g_param_spec_uint("crafting-gather-cooldown", NULL,
		"Seconds between two gathers of one node kind by one account",
		0, 86400, 5, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-writ-reward:
	 *
	 * The base reward of a writ in gold (more for harder recipes).
	 */
	properties[PROP_CRAFTING_WRIT_REWARD] = g_param_spec_uint("crafting-writ-reward", NULL,
		"The base reward of a writ in gold (more for harder recipes)",
		0, 1000000, 25, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-rate:
	 *
	 * Crafting requests per second one player regains.
	 */
	properties[PROP_CRAFTING_RATE] = g_param_spec_double("crafting-rate", NULL,
		"Crafting requests per second one player regains",
		0.01, 1000.0, 4.0, RW_FLAGS);

	/**
	 * LfServerConfig:crafting-burst:
	 *
	 * Crafting requests one player may make at once.
	 */
	properties[PROP_CRAFTING_BURST] = g_param_spec_uint("crafting-burst", NULL,
		"Crafting requests one player may make at once",
		1, 10000, 20, RW_FLAGS);

	/**
	 * LfServerConfig:estate-enabled:
	 *
	 * M18: online real estate, businesses, investments and the wagon
	 * warden.
	 */
	properties[PROP_ESTATE_ENABLED] = g_param_spec_boolean("estate-enabled", NULL,
		"Online real estate, player businesses, investments between players and the wagon warden",
		TRUE, RW_FLAGS);

	/**
	 * LfServerConfig:estate-price-percent:
	 *
	 * M18: the realm's price of an unclaimed building in percent of its
	 * market value.
	 */
	properties[PROP_ESTATE_PRICE_PERCENT] = g_param_spec_uint("estate-price-percent", NULL,
		"The realm's price of an unclaimed building, in percent of its market value",
		1, 10000, 100, RW_FLAGS);

	/**
	 * LfServerConfig:estate-sale-cut:
	 *
	 * M18: the realm's fee on a sale between players, per mille.
	 */
	properties[PROP_ESTATE_SALE_CUT] = g_param_spec_uint("estate-sale-cut", NULL,
		"The realm's fee on a deed sold between players, per mille of the price",
		0, 1000, 50, RW_FLAGS);

	/**
	 * LfServerConfig:estate-arrears:
	 *
	 * M18: unpaid rent periods in a row that end a lease.
	 */
	properties[PROP_ESTATE_ARREARS] = g_param_spec_uint("estate-arrears", NULL,
		"Unpaid rent periods in a row that end a lease (the deposit pays the owner)",
		1, 52, 2, RW_FLAGS);

	/**
	 * LfServerConfig:estate-week-seconds:
	 *
	 * M18: real seconds per estate week (a rent period, a business week).
	 */
	properties[PROP_ESTATE_WEEK_SECONDS] = g_param_spec_uint("estate-week-seconds", NULL,
		"Real seconds of one estate week online: a rent period and a business week",
		60, 31536000, 86400, RW_FLAGS);

	/**
	 * LfServerConfig:warden-tow-hours:
	 *
	 * M18: hours a parked wagon waits before the warden tows it to the yard.
	 */
	properties[PROP_WARDEN_TOW_HOURS] = g_param_spec_uint("warden-tow-hours", NULL,
		"Hours a wagon left in the warden's care waits before it is towed to the yard",
		1, 8760, 72, RW_FLAGS);

	/**
	 * LfServerConfig:warden-tow-fee:
	 *
	 * M18: coins the owner pays to take a towed wagon back.
	 */
	properties[PROP_WARDEN_TOW_FEE] = g_param_spec_uint("warden-tow-fee", NULL,
		"Coins the owner pays the yard to take a towed wagon back",
		0, 1000000, 50, RW_FLAGS);

	/**
	 * LfServerConfig:warden-reach:
	 *
	 * M18: how close a player must stand to park or open a wagon.
	 */
	properties[PROP_WARDEN_REACH] = g_param_spec_double("warden-reach", NULL,
		"How close (engine units) a player must stand to a wagon to park or open it",
		0.5, 1000.0, 12.0, RW_FLAGS);


	/* LfServerConfig:finder-enabled (U19.1) */
	properties[PROP_FINDER_ENABLED] = g_param_spec_boolean("finder-enabled", NULL,
		"Whether the realm runs the group finder: role queues for dungeons, delves and raids, and their instances (U19.1)",
		TRUE, RW_FLAGS);

	/* LfServerConfig:finder-queue-timeout (U19.1) */
	properties[PROP_FINDER_QUEUE_TIMEOUT] = g_param_spec_uint("finder-queue-timeout", NULL,
		"Seconds a ticket waits in a finder queue before it expires (U19.1)",
		60, 86400, 1800, RW_FLAGS);

	/* LfServerConfig:finder-accept-seconds (U19.1) */
	properties[PROP_FINDER_ACCEPT_SECONDS] = g_param_spec_uint("finder-accept-seconds", NULL,
		"Seconds every member has to accept a group the finder proposes; silence is a decline (U19.1)",
		5, 600, 30, RW_FLAGS);

	/* LfServerConfig:finder-fill-after (U19.1) */
	properties[PROP_FINDER_FILL_AFTER] = g_param_spec_uint("finder-fill-after", NULL,
		"Seconds the oldest ticket of a queue waits before its group starts short; bots take the empty seats when bots-enabled (0: at once) (U19.1)",
		0, 86400, 120, RW_FLAGS);

	/* LfServerConfig:finder-level-spread (U19.1) */
	properties[PROP_FINDER_LEVEL_SPREAD] = g_param_spec_uint("finder-level-spread", NULL,
		"The largest difference of levels inside a group the finder forms (U19.1)",
		0, 1000, 10, RW_FLAGS);

	/* LfServerConfig:finder-raid-size (U19.1) */
	properties[PROP_FINDER_RAID_SIZE] = g_param_spec_uint("finder-raid-size", NULL,
		"The seats of a finder raid: two tanks, a healer per five seats (at least two), damage in the rest (U19.1)",
		6, 40, 10, RW_FLAGS);

	/* LfServerConfig:finder-raids (U19.1) */
	properties[PROP_FINDER_RAIDS] = g_param_spec_string("finder-raids", NULL,
		"The dungeons the raid queue offers, as x,y=Name separated by semicolons (empty: any dungeon) (U19.1)",
		"", RW_FLAGS);

	/* LfServerConfig:finder-instances-max (U19.1) */
	properties[PROP_FINDER_INSTANCES_MAX] = g_param_spec_uint("finder-instances-max", NULL,
		"The most finder instances open at once; a group found while all are in use waits in the queue (U19.1)",
		1, 10000, 64, RW_FLAGS);

	/* LfServerConfig:finder-instance-empty-seconds (U19.1) */
	properties[PROP_FINDER_INSTANCE_EMPTY_SECONDS] = g_param_spec_uint("finder-instance-empty-seconds", NULL,
		"Seconds an instance nobody is inside stays open (U19.1)",
		30, 86400, 900, RW_FLAGS);

	/* LfServerConfig:finder-instance-lifetime (U19.1) */
	properties[PROP_FINDER_INSTANCE_LIFETIME] = g_param_spec_uint("finder-instance-lifetime", NULL,
		"Seconds an instance stays open at most (U19.1)",
		600, 604800, 14400, RW_FLAGS);

	/* LfServerConfig:finder-objective-percent (U19.1) */
	properties[PROP_FINDER_OBJECTIVE_PERCENT] = g_param_spec_uint("finder-objective-percent", NULL,
		"The share of the foes of an instance its group slays to complete the shared quest (U19.1)",
		1, 100, 60, RW_FLAGS);

	/* LfServerConfig:finder-reward-gold (U19.1) */
	properties[PROP_FINDER_REWARD_GOLD] = g_param_spec_uint("finder-reward-gold", NULL,
		"Gold each member gets for a completed dungeon (a delve more by tier, a raid twice) (U19.1)",
		0, 100000, 150, RW_FLAGS);

	/* LfServerConfig:finder-dungeons (U19.1) */
	properties[PROP_FINDER_DUNGEONS] = g_param_spec_string("finder-dungeons", NULL,
		"The dungeons the random-dungeon queue picks from, as x,y=Name separated by semicolons (empty: no random queue) (U19.1)",
		"", RW_FLAGS);

	/* LfServerConfig:finder-offline-seconds (U19.1) */
	properties[PROP_FINDER_OFFLINE_SECONDS] = g_param_spec_uint("finder-offline-seconds", NULL,
		"Seconds an instance member who went offline keeps the seat, and a restarted realm keeps the tickets of players not back yet (U19.1)",
		10, 86400, 300, RW_FLAGS);

	/* LfServerConfig:pvp-enabled (U19.2) */
	properties[PROP_PVP_ENABLED] = g_param_spec_boolean("pvp-enabled", NULL,
		"Whether the realm has fights between players: duels, the wild zone, the arenas and battlegrounds and their queues (U19.2)",
		FALSE, RW_FLAGS);

	/* LfServerConfig:pvp-wild-zones (U19.2) */
	properties[PROP_PVP_WILD_ZONES] = g_param_spec_string("pvp-wild-zones", NULL,
		"Room keys of the wild zone, separated by semicolons; a key ending in * names every room starting with it (U19.2)",
		"", RW_FLAGS);

	/* LfServerConfig:pvp-protect-seconds (U19.2) */
	properties[PROP_PVP_PROTECT_SECONDS] = g_param_spec_uint("pvp-protect-seconds", NULL,
		"Seconds a player entering the wild zone, or standing up in it, cannot be struck (striking ends it) (U19.2)",
		0, 3600, 10, RW_FLAGS);

	/* LfServerConfig:pvp-kill-honor (U19.2) */
	properties[PROP_PVP_KILL_HONOR] = g_param_spec_uint("pvp-kill-honor", NULL,
		"Honour for a kill in the wild zone or a battleground (U19.2)",
		0, 10000, 5, RW_FLAGS);

	/* LfServerConfig:pvp-honor-repeat-seconds (U19.2) */
	properties[PROP_PVP_HONOR_REPEAT_SECONDS] = g_param_spec_uint("pvp-honor-repeat-seconds", NULL,
		"Seconds before the same victim gives a killer honour again in the wild zone (U19.2)",
		0, 604800, 300, RW_FLAGS);

	/* LfServerConfig:pvp-duel-range (U19.2) */
	properties[PROP_PVP_DUEL_RANGE] = g_param_spec_double("pvp-duel-range", NULL,
		"How near two players stand to begin a duel; twice that from the duel's middle is fleeing (U19.2)",
		1.0, 1000.0, 15.0, RW_FLAGS);

	/* LfServerConfig:pvp-duel-seconds (U19.2) */
	properties[PROP_PVP_DUEL_SECONDS] = g_param_spec_uint("pvp-duel-seconds", NULL,
		"The longest duel: a draw after that, seconds (U19.2)",
		10, 3600, 180, RW_FLAGS);

	/* LfServerConfig:pvp-queue-seconds (U19.2) */
	properties[PROP_PVP_QUEUE_SECONDS] = g_param_spec_uint("pvp-queue-seconds", NULL,
		"How long a queue ticket waits before it lapses, seconds (U19.2)",
		10, 86400, 900, RW_FLAGS);

	/* LfServerConfig:pvp-rating-spread (U19.2) */
	properties[PROP_PVP_RATING_SPREAD] = g_param_spec_uint("pvp-rating-spread", NULL,
		"The widest rating difference in a match at first; it widens by 5 every second the queue waits (U19.2)",
		0, 100000, 300, RW_FLAGS);

	/* LfServerConfig:pvp-bot-fill-seconds (U19.2) */
	properties[PROP_PVP_BOT_FILL_SECONDS] = g_param_spec_uint("pvp-bot-fill-seconds", NULL,
		"Seconds a queue waits before bots fill it (0: never; needs bots-enabled) (U19.2)",
		0, 86400, 30, RW_FLAGS);

	/* LfServerConfig:pvp-battleground-size (U19.2) */
	properties[PROP_PVP_BATTLEGROUND_SIZE] = g_param_spec_uint("pvp-battleground-size", NULL,
		"Players on each side of a battleground (U19.2)",
		1, 15, 5, RW_FLAGS);

	/* LfServerConfig:pvp-enter-seconds (U19.2) */
	properties[PROP_PVP_ENTER_SECONDS] = g_param_spec_uint("pvp-enter-seconds", NULL,
		"Seconds a match's players have to reach its map; who does not come deserted (U19.2)",
		5, 600, 60, RW_FLAGS);

	/* LfServerConfig:pvp-countdown-seconds (U19.2) */
	properties[PROP_PVP_COUNTDOWN_SECONDS] = g_param_spec_uint("pvp-countdown-seconds", NULL,
		"The countdown before a match's fight, seconds (U19.2)",
		0, 120, 10, RW_FLAGS);

	/* LfServerConfig:pvp-end-seconds (U19.2) */
	properties[PROP_PVP_END_SECONDS] = g_param_spec_uint("pvp-end-seconds", NULL,
		"Seconds the scoreboard stays before a match's players leave its map (U19.2)",
		0, 600, 15, RW_FLAGS);

	/* LfServerConfig:pvp-arena-seconds (U19.2) */
	properties[PROP_PVP_ARENA_SECONDS] = g_param_spec_uint("pvp-arena-seconds", NULL,
		"The longest arena fight: a draw after that, seconds (U19.2)",
		30, 7200, 300, RW_FLAGS);

	/* LfServerConfig:pvp-battleground-seconds (U19.2) */
	properties[PROP_PVP_BATTLEGROUND_SECONDS] = g_param_spec_uint("pvp-battleground-seconds", NULL,
		"The longest battleground: the score decides after that (the siege: the defenders win), seconds (U19.2)",
		60, 14400, 900, RW_FLAGS);

	/* LfServerConfig:pvp-respawn-seconds (U19.2) */
	properties[PROP_PVP_RESPAWN_SECONDS] = g_param_spec_uint("pvp-respawn-seconds", NULL,
		"Seconds before a fallen battleground player stands again at its base (U19.2)",
		0, 600, 8, RW_FLAGS);

	/* LfServerConfig:pvp-reconnect-seconds (U19.2) */
	properties[PROP_PVP_RECONNECT_SECONDS] = g_param_spec_uint("pvp-reconnect-seconds", NULL,
		"Seconds a disconnected player keeps its place in a match (U19.2)",
		0, 3600, 30, RW_FLAGS);

	/* LfServerConfig:pvp-deserter-seconds (U19.2) */
	properties[PROP_PVP_DESERTER_SECONDS] = g_param_spec_uint("pvp-deserter-seconds", NULL,
		"Seconds a deserter (left a running match, or never came) cannot queue (U19.2)",
		0, 86400, 600, RW_FLAGS);

	/* LfServerConfig:pvp-flag-captures (U19.2) */
	properties[PROP_PVP_FLAG_CAPTURES] = g_param_spec_uint("pvp-flag-captures", NULL,
		"Flag captures that win capture the flag (U19.2)",
		1, 100, 3, RW_FLAGS);

	/* LfServerConfig:pvp-resource-target (U19.2) */
	properties[PROP_PVP_RESOURCE_TARGET] = g_param_spec_uint("pvp-resource-target", NULL,
		"Points that win resource control (each held node gives one a second) (U19.2)",
		1, 100000, 300, RW_FLAGS);

	/* LfServerConfig:pvp-siege-hold-seconds (U19.2) */
	properties[PROP_PVP_SIEGE_HOLD_SECONDS] = g_param_spec_uint("pvp-siege-hold-seconds", NULL,
		"Seconds the attackers hold the keep's banner alone to win the siege (U19.2)",
		1, 600, 10, RW_FLAGS);

	/* LfServerConfig:pvp-gate-health (U19.2) */
	properties[PROP_PVP_GATE_HEALTH] = g_param_spec_uint("pvp-gate-health", NULL,
		"The health of each siege gate (U19.2)",
		1, 100000, 200, RW_FLAGS);

	/* LfServerConfig:pvp-season-days (U19.2) */
	properties[PROP_PVP_SEASON_DAYS] = g_param_spec_uint("pvp-season-days", NULL,
		"Days an arena season lasts (0: one season that never ends) (U19.2)",
		0, 3650, 28, RW_FLAGS);

	/* LfServerConfig:pvp-base-rating (U19.2) */
	properties[PROP_PVP_BASE_RATING] = g_param_spec_uint("pvp-base-rating", NULL,
		"The rating every arena player starts a season with (U19.2)",
		1, 100000, 1500, RW_FLAGS);

	/* LfServerConfig:pvp-rating-k (U19.2) */
	properties[PROP_PVP_RATING_K] = g_param_spec_uint("pvp-rating-k", NULL,
		"The most one arena match moves a rating (the Elo K factor) (U19.2)",
		1, 1000, 32, RW_FLAGS);

	/* LfServerConfig:pvp-win-honor (U19.2) */
	properties[PROP_PVP_WIN_HONOR] = g_param_spec_uint("pvp-win-honor", NULL,
		"Honour for winning a match (U19.2)",
		0, 100000, 30, RW_FLAGS);

	/* LfServerConfig:pvp-loss-honor (U19.2) */
	properties[PROP_PVP_LOSS_HONOR] = g_param_spec_uint("pvp-loss-honor", NULL,
		"Honour for losing a match (a draw gives the mean) (U19.2)",
		0, 100000, 10, RW_FLAGS);

	/* LfServerConfig:pvp-season-honor (U19.2) */
	properties[PROP_PVP_SEASON_HONOR] = g_param_spec_uint("pvp-season-honor", NULL,
		"Honour for every player who played a rated match when a season ends (U19.2)",
		0, 100000, 100, RW_FLAGS);

	/* LfServerConfig:raids-enabled (U19.3) */
	properties[PROP_RAIDS_ENABLED] = g_param_spec_boolean("raids-enabled", NULL,
		"Whether the realm runs world raids: a boss per region, Oblivion gates, town raids (M19 U19.3)",
		FALSE, RW_FLAGS);

	/* LfServerConfig:raids-sites (U19.3) */
	properties[PROP_RAIDS_SITES] = g_param_spec_string("raids-sites", NULL,
		"The raid sites, separated by semicolons: boss|REGION|Region name|Town|ROOM|X|Y|Z|LEVEL and town|Town|ROOM|X|Y|Z|LEVEL (M19 U19.3)",
		"", RW_FLAGS);

	/* LfServerConfig:raids-tag-range (U19.3) */
	properties[PROP_RAIDS_TAG_RANGE] = g_param_spec_double("raids-tag-range", NULL,
		"Units from a raid's anchor within which a player counts as fighting it (tags it, scales it) (M19 U19.3)",
		0.0, 1000.0, 60.0, RW_FLAGS);

	/* LfServerConfig:raids-tag-seconds (U19.3) */
	properties[PROP_RAIDS_TAG_SECONDS] = g_param_spec_double("raids-tag-seconds", NULL,
		"Seconds in range that earn a player a raid's rewards without a blow (M19 U19.3)",
		0.0, 3600.0, 6.0, RW_FLAGS);

	/* LfServerConfig:raids-min-share (U19.3) */
	properties[PROP_RAIDS_MIN_SHARE] = g_param_spec_uint("raids-min-share", NULL,
		"Percent of a raid's damage that earns a player its rewards (M19 U19.3)",
		0, 100, 2, RW_FLAGS);

	/* LfServerConfig:raids-boss-interval-hours (U19.3) */
	properties[PROP_RAIDS_BOSS_INTERVAL_HOURS] = g_param_spec_uint("raids-boss-interval-hours", NULL,
		"Game hours after a kill before the region's next world boss stirs (M19 U19.3)",
		1, 8760, 120, RW_FLAGS);

	/* LfServerConfig:raids-gate-interval-hours (U19.3) */
	properties[PROP_RAIDS_GATE_INTERVAL_HOURS] = g_param_spec_uint("raids-gate-interval-hours", NULL,
		"Game hours of one window in which an Oblivion gate may open (M19 U19.3)",
		1, 8760, 72, RW_FLAGS);

	/* LfServerConfig:raids-gate-chance (U19.3) */
	properties[PROP_RAIDS_GATE_CHANCE] = g_param_spec_uint("raids-gate-chance", NULL,
		"Per mille of windows that open a gate (M19 U19.3)",
		0, 1000, 600, RW_FLAGS);

	/* LfServerConfig:raids-gate-lifetime-hours (U19.3) */
	properties[PROP_RAIDS_GATE_LIFETIME_HOURS] = g_param_spec_uint("raids-gate-lifetime-hours", NULL,
		"Game hours before an unclosed gate collapses (M19 U19.3)",
		1, 8760, 168, RW_FLAGS);

	/* LfServerConfig:raids-gate-wave-seconds (U19.3) */
	properties[PROP_RAIDS_GATE_WAVE_SECONDS] = g_param_spec_uint("raids-gate-wave-seconds", NULL,
		"Real seconds between two waves of Daedra from an open gate (M19 U19.3)",
		5, 3600, 60, RW_FLAGS);

	/* LfServerConfig:raids-gate-waves (U19.3) */
	properties[PROP_RAIDS_GATE_WAVES] = g_param_spec_uint("raids-gate-waves", NULL,
		"Waves of Daedra a gate sends while its warden stands (M19 U19.3)",
		1, 16, 4, RW_FLAGS);

	/* LfServerConfig:raids-town-interval-hours (U19.3) */
	properties[PROP_RAIDS_TOWN_INTERVAL_HOURS] = g_param_spec_uint("raids-town-interval-hours", NULL,
		"Game hours of one window in which a town may be raided (M19 U19.3)",
		1, 8760, 96, RW_FLAGS);

	/* LfServerConfig:raids-town-chance (U19.3) */
	properties[PROP_RAIDS_TOWN_CHANCE] = g_param_spec_uint("raids-town-chance", NULL,
		"Per mille of windows that raid a town (M19 U19.3)",
		0, 1000, 500, RW_FLAGS);

	/* LfServerConfig:raids-town-limit-seconds (U19.3) */
	properties[PROP_RAIDS_TOWN_LIMIT_SECONDS] = g_param_spec_uint("raids-town-limit-seconds", NULL,
		"Real seconds the town has to beat the raiders and their captain (M19 U19.3)",
		30, 86400, 900, RW_FLAGS);

	/* LfServerConfig:raids-town-waves (U19.3) */
	properties[PROP_RAIDS_TOWN_WAVES] = g_param_spec_uint("raids-town-waves", NULL,
		"Waves of raiders a town raid sends before its captain (M19 U19.3)",
		1, 8, 3, RW_FLAGS);

	/* LfServerConfig:raids-wave-size (U19.3) */
	properties[PROP_RAIDS_WAVE_SIZE] = g_param_spec_uint("raids-wave-size", NULL,
		"Foes of a wave before the scaling by the players present (M19 U19.3)",
		1, 32, 3, RW_FLAGS);

	/* LfServerConfig:raids-health-base (U19.3) */
	properties[PROP_RAIDS_HEALTH_BASE] = g_param_spec_uint("raids-health-base", NULL,
		"A raid boss's health at level 0 before the scaling by the players present (M19 U19.3)",
		1, 50000, 200, RW_FLAGS);

	/* LfServerConfig:raids-health-per-level (U19.3) */
	properties[PROP_RAIDS_HEALTH_PER_LEVEL] = g_param_spec_uint("raids-health-per-level", NULL,
		"Health a boss gains per level (M19 U19.3)",
		0, 5000, 60, RW_FLAGS);

	/* LfServerConfig:raids-reset-seconds (U19.3) */
	properties[PROP_RAIDS_RESET_SECONDS] = g_param_spec_uint("raids-reset-seconds", NULL,
		"Real seconds without a player near before a wounded raid boss heals and the raid resets (M19 U19.3)",
		1, 3600, 45, RW_FLAGS);

	/* LfServerConfig:raids-lockout-day (U19.3) */
	properties[PROP_RAIDS_LOCKOUT_DAY] = g_param_spec_uint("raids-lockout-day", NULL,
		"The weekday (1 Monday .. 7 Sunday) the weekly world boss lockout resets on, UTC (M19 U19.3)",
		1, 7, 2, RW_FLAGS);

	/* LfServerConfig:raids-lockout-hour (U19.3) */
	properties[PROP_RAIDS_LOCKOUT_HOUR] = g_param_spec_uint("raids-lockout-hour", NULL,
		"The hour (UTC) of the weekly lockout reset (M19 U19.3)",
		0, 23, 4, RW_FLAGS);

	/* LfServerConfig:raids-mount-chance (U19.3) */
	properties[PROP_RAIDS_MOUNT_CHANCE] = g_param_spec_uint("raids-mount-chance", NULL,
		"Per mille of paid players that win the region's mount from a world boss, once per mount (M19 U19.3)",
		0, 1000, 100, RW_FLAGS);

	/* LfServerConfig:raids-town-watch (U19.3) */
	properties[PROP_RAIDS_TOWN_WATCH] = g_param_spec_uint("raids-town-watch", NULL,
		"Guards of the town watch a town sends against a town raid or a gate's Daedra, less its dead "
		"not yet replaced (M19 U19.3; 0: no watch)",
		0, 12, 4, RW_FLAGS);

	/* LfServerConfig:raids-repair-hours (U19.3) */
	properties[PROP_RAIDS_REPAIR_HOURS] = g_param_spec_uint("raids-repair-hours", NULL,
		"Game hours of the realm clock a raided town takes to rebuild one wrecked building or replace "
		"one of its dead (M19 U19.3)",
		1, 8760, 24, RW_FLAGS);

	/* LfServerConfig:raids-plane-blocks (U19.3) */
	properties[PROP_RAIDS_PLANE_BLOCKS] = g_param_spec_uint("raids-plane-blocks", NULL,
		"Dungeon blocks of an Oblivion gate's plane, its sigil keep included, when the realm has its own "
		"ARENA2 (M19 U19.3; 0: the gate is fought at its portal)",
		0, 8, 5, RW_FLAGS);

	/* LfServerConfig:content-enabled (M19 U19.4) */
	properties[PROP_CONTENT_ENABLED] = g_param_spec_boolean("content-enabled", NULL,
		"Whether the realm runs the big content: super dungeons and Elite Gates for groups, the sea serpent "
		"and the shared world quests of a region (M19 U19.4)",
		FALSE, RW_FLAGS);

	/* LfServerConfig:content-super-dungeons (M19 U19.4) */
	properties[PROP_CONTENT_SUPER_DUNGEONS] = g_param_spec_boolean("content-super-dungeons", NULL,
		"With content-enabled, groups may start super dungeon runs (/content start super ID) (M19 U19.4)",
		TRUE, RW_FLAGS);

	/* LfServerConfig:content-elite-gates (M19 U19.4) */
	properties[PROP_CONTENT_ELITE_GATES] = g_param_spec_boolean("content-elite-gates", NULL,
		"With content-enabled, Elite Gates open on the realm clock for groups to run (M19 U19.4)",
		TRUE, RW_FLAGS);

	/* LfServerConfig:content-serpents (M19 U19.4) */
	properties[PROP_CONTENT_SERPENTS] = g_param_spec_boolean("content-serpents", NULL,
		"With content-enabled, a sea serpent rises on the realm clock in a room of content-sea-pixels where "
		"enough ships sail (M19 U19.4)",
		TRUE, RW_FLAGS);

	/* LfServerConfig:content-quests (M19 U19.4) */
	properties[PROP_CONTENT_QUESTS] = g_param_spec_boolean("content-quests", NULL,
		"With content-enabled, every region has a shared world quest board rolled from the realm's seed "
		"that everyone in the region contributes to (M19 U19.4)",
		TRUE, RW_FLAGS);

	/* LfServerConfig:content-sea-pixels (M19 U19.4) */
	properties[PROP_CONTENT_SEA_PIXELS] = g_param_spec_string("content-sea-pixels", NULL,
		"Map pixels of open sea, \"X,Y\" separated by semicolons, whose exterior rooms host the sea serpent "
		"(M19 U19.4)",
		"", RW_FLAGS);

	/* LfServerConfig:content-run-seconds (M19 U19.4) */
	properties[PROP_CONTENT_RUN_SECONDS] = g_param_spec_uint("content-run-seconds", NULL,
		"Real seconds a super dungeon or Elite Gate run may last before it collapses (M19 U19.4)",
		60, 86400, 5400, RW_FLAGS);

	/* LfServerConfig:content-catalogue (M19 U19.4) */
	properties[PROP_CONTENT_CATALOGUE] = g_param_spec_string("content-catalogue", NULL,
		"Big content overlay files (the layout of data/big-content.yaml), separated by semicolons, read in order "
		"over the built-in catalogue: the realm's own super dungeons, gates, serpents, sigils and stars (M19 U19.4)",
		"", RW_FLAGS);

	/* LfServerConfig:foe-tactics (the gaps unit) */
	properties[PROP_FOE_TACTICS] = g_param_spec_boolean("foe-tactics", NULL,
		"Foes fight with Daggerfall Unity's enhanced combat moves on the server: they size a player up and fall back for a while, and sidestep around their target",
		FALSE, RW_FLAGS);

	/* LfServerConfig:datagrams (the gaps unit) */
	properties[PROP_DATAGRAMS] = g_param_spec_boolean("datagrams", NULL,
		"Offer the room state over a DTLS datagram channel (a UDP port per player on the TLS port's address, "
		"certificates issued per session) to clients that ask; the TLS stream stays the fallback",
		FALSE, RW_FLAGS);

	/* LfServerConfig:death-spirit (the gaps unit G5) */
	properties[PROP_DEATH_SPIRIT] = g_param_spec_boolean("death-spirit", NULL,
		"A realm death is WoW style and run by the server: the corpse stays, the released ghost stands at the "
		"stone nearest by path (dungeons) or the spirit healer nearest the corpse's map pixel, and rises at its "
		"corpse, at the healer (sickness and wear) or by another player's offer; off: the timed respawn",
		FALSE, RW_FLAGS);

	/* LfServerConfig:death-spirit-corpse-radius (the gaps unit G5) */
	properties[PROP_DEATH_SPIRIT_CORPSE_RADIUS] = g_param_spec_double("death-spirit-corpse-radius", NULL,
		"How near its corpse a ghost rises there, and how near the corpse another player offers a resurrection, "
		"in world units",
		1.0, 1000.0, 30.0, RW_FLAGS);

	/* LfServerConfig:death-spirit-healer-reach (the gaps unit G5) */
	properties[PROP_DEATH_SPIRIT_HEALER_REACH] = g_param_spec_double("death-spirit-healer-reach", NULL,
		"How near a resurrection stone a ghost rises there, in world units (a spirit healer: anywhere in its "
		"map pixel)",
		1.0, 1000.0, 12.0, RW_FLAGS);

	/* LfServerConfig:death-spirit-offer-seconds (the gaps unit G5) */
	properties[PROP_DEATH_SPIRIT_OFFER_SECONDS] = g_param_spec_uint("death-spirit-offer-seconds", NULL,
		"Seconds another player's offer of a resurrection stands (0: until declined or the death ends)",
		0, 86400, 60, RW_FLAGS);

	/* LfServerConfig:death-spirit-health (the gaps unit G5) */
	properties[PROP_DEATH_SPIRIT_HEALTH] = g_param_spec_uint("death-spirit-health", NULL,
		"Percent of the health and spell points a resurrected player rises with",
		1, 100, 50, RW_FLAGS);

	/* LfServerConfig:death-spirit-sickness-seconds (the gaps unit G5) */
	properties[PROP_DEATH_SPIRIT_SICKNESS_SECONDS] = g_param_spec_uint("death-spirit-sickness-seconds", NULL,
		"Real seconds the resurrection sickness lasts after rising at a healer or stone (0: none)",
		0, 86400, 300, RW_FLAGS);

	/* LfServerConfig:death-spirit-sickness-attributes (the gaps unit G5) */
	properties[PROP_DEATH_SPIRIT_SICKNESS_ATTRIBUTES] = g_param_spec_uint("death-spirit-sickness-attributes", NULL,
		"Points every attribute of the realm character loses while the resurrection sickness lasts",
		0, 50, 10, RW_FLAGS);

	/* LfServerConfig:death-spirit-durability-loss (the gaps unit G5) */
	properties[PROP_DEATH_SPIRIT_DURABILITY_LOSS] = g_param_spec_uint("death-spirit-durability-loss", NULL,
		"Percent of its maximum condition every worn realm item loses at a healer's or stone's resurrection "
		"(at least 1, never broken; 0: none)",
		0, 100, 10, RW_FLAGS);

	/* LfServerConfig:realm-law (the gaps unit G5) */
	properties[PROP_REALM_LAW] = g_param_spec_boolean("realm-law", NULL,
		"Picking or bashing a locked door of a realm-run building is (attempted) breaking and entering when "
		"another player or a guard of the town watch sees it: the criminal's game counts the crime and the "
		"realm's city watch comes for the criminal; off: the realm's doors know no law",
		FALSE, RW_FLAGS);

	/* LfServerConfig:realm-law-guards (the gaps unit G5) */
	properties[PROP_REALM_LAW_GUARDS] = g_param_spec_uint("realm-law-guards", NULL,
		"Guards of the city watch the realm's law sends into the room for a criminal (0: none)",
		0, 6, 3, RW_FLAGS);

	/* LfServerConfig:town-watch (the gaps unit G5) */
	properties[PROP_TOWN_WATCH] = g_param_spec_uint("town-watch", NULL,
		"Guards of the town watch that come into a realm-run room of a town when its foes fight a player there "
		"(M12's town watch for the realm's ordinary fights; 0: none, the raids' own watch aside)",
		0, 6, 0, RW_FLAGS);

	/* LfServerConfig:bank-vault (the gaps unit, G4) */
	properties[PROP_BANK_VAULT] = g_param_spec_boolean("bank-vault", NULL,
		"Banks keep a vault of items for every imported realm character (Daggerfall's banks keep gold only)",
		FALSE, RW_FLAGS);

	g_object_class_install_properties(object_class, N_PROPS, properties);
}

static void
lf_server_config_init(LfServerConfig *self)
{
	guint i;

	self->values = g_new0(GValue, N_PROPS);
	for (i = 1; i < N_PROPS; i++) {
		g_value_init(&self->values[i], G_PARAM_SPEC_VALUE_TYPE(properties[i]));
		g_param_value_set_default(properties[i], &self->values[i]);
	}
}

LfServerConfig *
lf_server_config_new(void)
{
	return (LfServerConfig *)g_object_new(LF_TYPE_SERVER_CONFIG, NULL);
}

/* ------------------------------------------------------------------ */
/* Text values                                                        */

/*
 * value_from_text:
 * Converts YAML scalar text to the property's type and checks the
 * property's range.  @value is initialised here.
 */
static gboolean
value_from_text(
	GParamSpec   *pspec,
	const gchar  *text,
	GValue       *value,
	GError      **error
){
	GType type;

	type = G_PARAM_SPEC_VALUE_TYPE(pspec);
	g_value_init(value, type);
	if (text == NULL)
		text = "";

	if (type == G_TYPE_STRING) {
		g_value_set_string(value, text);
	} else if (type == G_TYPE_BOOLEAN) {
		if (g_ascii_strcasecmp(text, "true") == 0 || g_ascii_strcasecmp(text, "yes") == 0 ||
		    g_ascii_strcasecmp(text, "on") == 0)
			g_value_set_boolean(value, TRUE);
		else if (g_ascii_strcasecmp(text, "false") == 0 || g_ascii_strcasecmp(text, "no") == 0 ||
		         g_ascii_strcasecmp(text, "off") == 0)
			g_value_set_boolean(value, FALSE);
		else
			goto bad;
	} else if (type == G_TYPE_UINT) {
		guint64 number;

		if (!g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT32, &number, NULL))
			goto bad;
		g_value_set_uint(value, (guint)number);
	} else if (type == G_TYPE_DOUBLE) {
		gchar *end;
		gdouble number;

		number = g_ascii_strtod(text, &end);
		if (end == text || *end != '\0' || !isfinite(number))
			goto bad;
		g_value_set_double(value, number);
	} else {
		goto bad;
	}

	/* out of the property's range: an error, never a silent clamp */
	if (g_param_value_validate(pspec, value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s: %s is out of range",
		            g_param_spec_get_name(pspec), text);
		g_value_unset(value);
		return FALSE;
	}
	return TRUE;

bad:
	g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s: '%s' is not a valid %s",
	            g_param_spec_get_name(pspec), text, g_type_name(type));
	g_value_unset(value);
	return FALSE;
}

static gchar *
value_to_text(const GValue *value)
{
	GType type;

	type = G_VALUE_TYPE(value);
	if (type == G_TYPE_STRING) {
		const gchar *text;

		text = g_value_get_string(value);
		return g_strdup_printf("\"%s\"", text != NULL ? text : "");
	}
	if (type == G_TYPE_BOOLEAN)
		return g_strdup(g_value_get_boolean(value) ? "true" : "false");
	if (type == G_TYPE_UINT)
		return g_strdup_printf("%u", g_value_get_uint(value));
	if (type == G_TYPE_DOUBLE) {
		gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

		return g_strdup(g_ascii_dtostr(buffer, sizeof(buffer), g_value_get_double(value)));
	}
	return g_strdup("");
}

gboolean
lf_server_config_set_from_string(
	LfServerConfig  *self,
	const gchar     *key,
	const gchar     *value,
	GError         **error
){
	GParamSpec *pspec;
	GValue gv = G_VALUE_INIT;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(self), key);
	if (pspec == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "unknown server option '%s'", key);
		return FALSE;
	}
	if (!value_from_text(pspec, value, &gv, error))
		return FALSE;
	g_object_set_property(G_OBJECT(self), key, &gv);
	g_value_unset(&gv);
	return TRUE;
}

typedef struct {
	GParamSpec *pspec;
	GValue      value;
} Staged;

static void
staged_free(gpointer data)
{
	Staged *staged;

	staged = (Staged *)data;
	g_value_unset(&staged->value);
	g_free(staged);
}

gboolean
lf_server_config_load_data(
	LfServerConfig  *self,
	const gchar     *data,
	gssize           length,
	GError         **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	YamlNode *root;
	YamlMapping *mapping;
	guint i;
	guint n;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), FALSE);
	g_return_val_if_fail(data != NULL, FALSE);

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, data, length, error))
		return FALSE;
	root = yaml_parser_get_root(parser);
	if (root == NULL || yaml_node_get_node_type(root) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(root) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "server configuration: expected a mapping of keys");
		return FALSE;
	}

	/* stage every value first: one bad key leaves the config unchanged */
	staged = g_ptr_array_new_with_free_func(staged_free);
	mapping = yaml_node_get_mapping(root);
	n = yaml_mapping_get_size(mapping);
	for (i = 0; i < n; i++) {
		const gchar *key;
		YamlNode *node;
		GParamSpec *pspec;
		Staged *entry;
		YamlNodeType kind;

		key = yaml_mapping_get_key(mapping, i);
		node = yaml_mapping_get_member(mapping, key);
		pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(self), key);
		if (pspec == NULL) {
			/* a server must not run with a misspelt security option */
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "unknown server option '%s'", key);
			return FALSE;
		}
		kind = yaml_node_get_node_type(node);
		if (kind != YAML_NODE_SCALAR && kind != YAML_NODE_NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s: expected a scalar", key);
			return FALSE;
		}
		entry = g_new0(Staged, 1);
		entry->pspec = pspec;
		if (!value_from_text(pspec, kind == YAML_NODE_NULL ? "" : yaml_node_get_scalar(node),
		                     &entry->value, error)) {
			g_free(entry);
			return FALSE;
		}
		g_ptr_array_add(staged, entry);
	}

	for (i = 0; i < staged->len; i++) {
		Staged *entry;

		entry = (Staged *)g_ptr_array_index(staged, i);
		g_object_set_property(G_OBJECT(self), g_param_spec_get_name(entry->pspec), &entry->value);
	}
	return TRUE;
}

gboolean
lf_server_config_load_file(
	LfServerConfig  *self,
	const gchar     *path,
	GError         **error
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GError) local = NULL;
	gsize length;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	if (!g_file_get_contents(path, &contents, &length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s: %s", path, local->message);
		return FALSE;
	}
	if (!lf_server_config_load_data(self, contents, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s: %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Validation and listing                                             */

static gboolean
is_loopback(const gchar *address)
{
	g_autoptr(GInetAddress) inet = NULL;

	if (address == NULL || address[0] == '\0')
		return FALSE;
	if (g_strcmp0(address, "localhost") == 0)
		return TRUE;
	inet = g_inet_address_new_from_string(address);
	return inet != NULL && g_inet_address_get_is_loopback(inet);
}

gboolean
lf_server_config_validate(
	LfServerConfig  *self,
	GError         **error
){
	const gchar *cert;
	const gchar *key;
	gboolean has_cert;
	gboolean has_key;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), FALSE);

	cert = lf_server_config_get_tls_certificate(self);
	key = lf_server_config_get_tls_key(self);
	has_cert = cert != NULL && cert[0] != '\0';
	has_key = key != NULL && key[0] != '\0';
	if (has_cert != has_key) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "tls-certificate and tls-key go together: set both or neither");
		return FALSE;
	}
	if (!has_cert) {
		if (!lf_server_config_get_allow_plaintext(self)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "no TLS certificate: set tls-certificate and tls-key "
			            "(librefall-server --generate-cert HOST makes a self-signed pair)");
			return FALSE;
		}
		if (!is_loopback(lf_server_config_get_bind(self))) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "allow-plaintext needs bind to be a loopback address (127.0.0.1, ::1)");
			return FALSE;
		}
	}
	if (lf_server_config_get_room_capacity(self) > lf_server_config_get_max_players(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "room-capacity (%u) is larger than max-players (%u)",
		            lf_server_config_get_room_capacity(self),
		            lf_server_config_get_max_players(self));
		return FALSE;
	}
	/* M19 (U19.3): the raid sites */
	if (!lf_server_raids_check_sites(lf_server_config_get_raids_sites(self), error))
		return FALSE;
	/* U17.3: the bots' words and rooms */
	{
		g_auto(GStrv) rooms = NULL;
		gint value;
		guint i;

		if (!lf_enum_from_nick(LF_TYPE_BOT_DIFFICULTY, lf_server_config_get_bots_difficulty(self),
		                       &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "bots-difficulty must be easy, normal, hard or expert, not \"%s\"",
			            lf_server_config_get_bots_difficulty(self));
			return FALSE;
		}
		if (!lf_enum_from_nick(LF_TYPE_BOT_LOOT_RULE, lf_server_config_get_bots_loot(self), &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "bots-loot must be none, gold, valuables or all, not \"%s\"",
			            lf_server_config_get_bots_loot(self));
			return FALSE;
		}
		rooms = lf_server_config_list_bots_rooms(self);
		for (i = 0; rooms[i] != NULL; i++) {
			if (!lf_online_room_key_parse(rooms[i], NULL, NULL, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "bots-rooms: \"%s\" is not a room key",
				            rooms[i]);
				return FALSE;
			}
		}
	}
	/* U19.1: the raids the finder offers must read */
	{
		g_autoptr(GError) local = NULL;

		if (!lf_server_config_find_finder_raid(self, -1, -1, NULL, &local) && local != NULL) {
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
		if (lf_server_config_count_finder_dungeons(self) == G_MAXUINT) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "finder-dungeons: an entry is not x,y=Name");
			return FALSE;
		}
	}
	/* U19.2: the wild zone's keys (a trailing * names a prefix) */
	{
		g_auto(GStrv) zones = NULL;
		guint i;

		zones = g_strsplit(lf_server_config_get_pvp_wild_zones(self), ";", -1);
		for (i = 0; zones[i] != NULL; i++) {
			gchar *zone;
			gsize len;

			zone = g_strstrip(zones[i]);
			len = strlen(zone);
			if (len == 0 || (zone[len - 1] == '*' && len > 1 && strchr(zone, ':') != NULL &&
			                 strchr(zone, '*') == zone + len - 1))
				continue;
			if (!lf_online_room_key_parse(zone, NULL, NULL, NULL) ||
			    g_str_has_prefix(zone, LF_PVP_ROOM_PREFIX)) {
				g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
				            "pvp-wild-zones: \"%s\" is not a room key (or KIND:PREFIX*)", zone);
				return FALSE;
			}
		}
	}
	/* M19 (U19.4): the sea serpent's pixels are exterior rooms */
	{
		g_auto(GStrv) pixels = NULL;
		guint i;

		pixels = lf_server_config_list_content_sea_pixels(self);
		for (i = 0; pixels[i] != NULL; i++) {
			g_autofree gchar *key = NULL;
			LfOnlineSpaceKind kind;

			key = g_strconcat("exterior:", pixels[i], NULL);
			if (!lf_online_room_key_parse(key, &kind, NULL, NULL) || kind != LF_ONLINE_SPACE_EXTERIOR) {
				g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
				            "content-sea-pixels: \"%s\" is not a map pixel \"X,Y\"", pixels[i]);
				return FALSE;
			}
		}
	}
	return TRUE;
}

/*
 * One entry of finder-raids: "x,y=Name" (the name may be left out).
 * FALSE for a malformed one.
 */
static gboolean
parse_raid(
	const gchar  *entry,
	gint         *x,
	gint         *y,
	gchar       **name
){
	g_auto(GStrv) halves = NULL;
	g_auto(GStrv) pixel = NULL;
	gchar *end;
	gint64 px;
	gint64 py;

	halves = g_strsplit(entry, "=", 2);
	pixel = g_strsplit(halves[0], ",", -1);
	if (g_strv_length(pixel) != 2)
		return FALSE;
	g_strstrip(pixel[0]);
	g_strstrip(pixel[1]);
	px = g_ascii_strtoll(pixel[0], &end, 10);
	if (end == pixel[0] || *end != '\0' || px < 0 || px >= 1000)
		return FALSE;
	py = g_ascii_strtoll(pixel[1], &end, 10);
	if (end == pixel[1] || *end != '\0' || py < 0 || py >= 500)
		return FALSE;
	*x = (gint)px;
	*y = (gint)py;
	if (name != NULL)
		*name = g_strstrip(g_strdup(halves[1] != NULL ? halves[1] : ""));
	return TRUE;
}

gboolean
lf_server_config_find_finder_raid(
	LfServerConfig  *self,
	gint             map_x,
	gint             map_y,
	gchar          **out_name,
	GError         **error
){
	g_auto(GStrv) parts = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), FALSE);

	parts = g_strsplit(lf_server_config_get_finder_raids(self), ";", -1);
	for (i = 0; parts[i] != NULL; i++) {
		g_autofree gchar *name = NULL;
		gint x;
		gint y;

		g_strstrip(parts[i]);
		if (parts[i][0] == '\0')
			continue;
		if (!parse_raid(parts[i], &x, &y, &name)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "finder-raids: \"%s\" is not x,y=Name", parts[i]);
			return FALSE;
		}
		if (x == map_x && y == map_y) {
			if (out_name != NULL)
				*out_name = g_steal_pointer(&name);
			return TRUE;
		}
	}
	return FALSE;
}

GStrv
lf_server_config_list_content_sea_pixels(LfServerConfig *self)
{
	g_auto(GStrv) parts = NULL;
	GStrvBuilder *builder;
	GStrv out;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), NULL);

	builder = g_strv_builder_new();
	parts = g_strsplit(lf_server_config_get_content_sea_pixels(self), ";", -1);
	for (i = 0; parts[i] != NULL; i++) {
		g_strstrip(parts[i]);
		if (parts[i][0] != '\0')
			g_strv_builder_add(builder, parts[i]);
	}
	out = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return out;
}

GStrv
lf_server_config_list_content_catalogue(LfServerConfig *self)
{
	g_auto(GStrv) parts = NULL;
	GStrvBuilder *builder;
	GStrv out;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), NULL);

	builder = g_strv_builder_new();
	parts = g_strsplit(lf_server_config_get_content_catalogue(self), ";", -1);
	for (i = 0; parts[i] != NULL; i++) {
		g_strstrip(parts[i]);
		if (parts[i][0] != '\0')
			g_strv_builder_add(builder, parts[i]);
	}
	out = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return out;
}

GStrv
lf_server_config_list_bots_rooms(LfServerConfig *self)
{
	g_auto(GStrv) parts = NULL;
	GStrvBuilder *builder;
	GStrv out;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), NULL);

	builder = g_strv_builder_new();
	parts = g_strsplit(lf_server_config_get_bots_rooms(self), ";", -1);
	for (i = 0; parts[i] != NULL; i++) {
		g_strstrip(parts[i]);
		if (parts[i][0] != '\0')
			g_strv_builder_add(builder, parts[i]);
	}
	out = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return out;
}

GStrv
lf_server_config_list_keys(void)
{
	GStrvBuilder *builder;
	GStrv keys;
	guint i;

	/* the class holds the specs: make sure it exists */
	g_type_class_unref(g_type_class_ref(LF_TYPE_SERVER_CONFIG));
	builder = g_strv_builder_new();
	for (i = 1; i < N_PROPS; i++)
		g_strv_builder_add(builder, g_param_spec_get_name(properties[i]));
	keys = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return keys;
}

gchar *
lf_server_config_to_yaml(LfServerConfig *self)
{
	GString *out;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), NULL);

	out = g_string_new("# librefall-server configuration (librefall-server --print-config)\n");
	for (i = 1; i < N_PROPS; i++) {
		g_autofree gchar *text = NULL;

		text = value_to_text(&self->values[i]);
		g_string_append_printf(out, "\n# %s\n%s: %s\n", g_param_spec_get_blurb(properties[i]),
		                       g_param_spec_get_name(properties[i]), text);
	}
	return g_string_free(out, FALSE);
}

gchar *
lf_server_config_get_default_store(void)
{
	return g_build_filename(g_get_user_data_dir(), "librefall-server", "realm.db", NULL);
}

/* ------------------------------------------------------------------ */
/* Accessors                                                          */

#define STRING_GETTER(fn, prop) \
	const gchar * \
	fn(LfServerConfig *self) \
	{ \
		const gchar *value; \
		g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), ""); \
		value = g_value_get_string(&self->values[prop]); \
		return value != NULL ? value : ""; \
	}

#define UINT_GETTER(fn, prop) \
	guint \
	fn(LfServerConfig *self) \
	{ \
		g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), 0); \
		return g_value_get_uint(&self->values[prop]); \
	}

#define BOOL_GETTER(fn, prop) \
	gboolean \
	fn(LfServerConfig *self) \
	{ \
		g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), FALSE); \
		return g_value_get_boolean(&self->values[prop]); \
	}

#define DOUBLE_GETTER(fn, prop) \
	gdouble \
	fn(LfServerConfig *self) \
	{ \
		g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), 0.0); \
		return g_value_get_double(&self->values[prop]); \
	}

STRING_GETTER(lf_server_config_get_realm_name, PROP_REALM_NAME)
STRING_GETTER(lf_server_config_get_motd, PROP_MOTD)
STRING_GETTER(lf_server_config_get_bind, PROP_BIND)
UINT_GETTER(lf_server_config_get_port, PROP_PORT)
STRING_GETTER(lf_server_config_get_store, PROP_STORE)
STRING_GETTER(lf_server_config_get_tls_certificate, PROP_TLS_CERTIFICATE)
STRING_GETTER(lf_server_config_get_tls_key, PROP_TLS_KEY)
BOOL_GETTER(lf_server_config_get_allow_plaintext, PROP_ALLOW_PLAINTEXT)
UINT_GETTER(lf_server_config_get_max_players, PROP_MAX_PLAYERS)
UINT_GETTER(lf_server_config_get_room_capacity, PROP_ROOM_CAPACITY)
UINT_GETTER(lf_server_config_get_max_rooms, PROP_MAX_ROOMS)
BOOL_GETTER(lf_server_config_get_allow_guests, PROP_ALLOW_GUESTS)
BOOL_GETTER(lf_server_config_get_allow_registration, PROP_ALLOW_REGISTRATION)
UINT_GETTER(lf_server_config_get_guest_token_seconds, PROP_GUEST_TOKEN_SECONDS)
UINT_GETTER(lf_server_config_get_hello_timeout, PROP_HELLO_TIMEOUT)
UINT_GETTER(lf_server_config_get_idle_timeout, PROP_IDLE_TIMEOUT)
DOUBLE_GETTER(lf_server_config_get_max_speed, PROP_MAX_SPEED)
DOUBLE_GETTER(lf_server_config_get_interest_radius, PROP_INTEREST_RADIUS)
UINT_GETTER(lf_server_config_get_page_budget, PROP_PAGE_BUDGET)
UINT_GETTER(lf_server_config_get_auth_burst, PROP_AUTH_BURST)
DOUBLE_GETTER(lf_server_config_get_auth_rate, PROP_AUTH_RATE)
UINT_GETTER(lf_server_config_get_flood_strikes, PROP_FLOOD_STRIKES)
/* U16.2 */
DOUBLE_GETTER(lf_server_config_get_say_distance, PROP_SAY_DISTANCE)
UINT_GETTER(lf_server_config_get_chat_max_length, PROP_CHAT_MAX_LENGTH)
UINT_GETTER(lf_server_config_get_chat_burst, PROP_CHAT_BURST)
DOUBLE_GETTER(lf_server_config_get_chat_rate, PROP_CHAT_RATE)
UINT_GETTER(lf_server_config_get_social_burst, PROP_SOCIAL_BURST)
DOUBLE_GETTER(lf_server_config_get_social_rate, PROP_SOCIAL_RATE)
UINT_GETTER(lf_server_config_get_max_friends, PROP_MAX_FRIENDS)
UINT_GETTER(lf_server_config_get_max_ignores, PROP_MAX_IGNORES)
UINT_GETTER(lf_server_config_get_max_channels, PROP_MAX_CHANNELS)
UINT_GETTER(lf_server_config_get_flood_mute, PROP_FLOOD_MUTE)
UINT_GETTER(lf_server_config_get_group_offline_timeout, PROP_GROUP_OFFLINE_TIMEOUT)
DOUBLE_GETTER(lf_server_config_get_group_range, PROP_GROUP_RANGE)
STRING_GETTER(lf_server_config_get_mods_dir, PROP_MODS_DIR)
STRING_GETTER(lf_server_config_get_mods_allow, PROP_MODS_ALLOW)
UINT_GETTER(lf_server_config_get_mod_tick_budget, PROP_MOD_TICK_BUDGET)
UINT_GETTER(lf_server_config_get_mod_budget_strikes, PROP_MOD_BUDGET_STRIKES)
DOUBLE_GETTER(lf_server_config_get_world_time_scale, PROP_WORLD_TIME_SCALE)
STRING_GETTER(lf_server_config_get_receipt_key, PROP_RECEIPT_KEY)
STRING_GETTER(lf_server_config_get_arena2, PROP_ARENA2)
UINT_GETTER(lf_server_config_get_room_memory_seconds, PROP_ROOM_MEMORY_SECONDS)
UINT_GETTER(lf_server_config_get_foe_respawn_seconds, PROP_FOE_RESPAWN_SECONDS)
UINT_GETTER(lf_server_config_get_respawn_seconds, PROP_RESPAWN_SECONDS)
UINT_GETTER(lf_server_config_get_death_gold_percent, PROP_DEATH_GOLD_PERCENT)
DOUBLE_GETTER(lf_server_config_get_rest_heal_rate, PROP_REST_HEAL_RATE)
DOUBLE_GETTER(lf_server_config_get_inn_heal_factor, PROP_INN_HEAL_FACTOR)
UINT_GETTER(lf_server_config_get_mail_delay, PROP_MAIL_DELAY)
DOUBLE_GETTER(lf_server_config_get_melee_reach, PROP_MELEE_REACH)
DOUBLE_GETTER(lf_server_config_get_attack_interval, PROP_ATTACK_INTERVAL)
DOUBLE_GETTER(lf_server_config_get_foe_aggro_radius, PROP_FOE_AGGRO_RADIUS)
DOUBLE_GETTER(lf_server_config_get_foe_attack_interval, PROP_FOE_ATTACK_INTERVAL)
DOUBLE_GETTER(lf_server_config_get_travel_wait_per_hour, PROP_TRAVEL_WAIT_PER_HOUR)
DOUBLE_GETTER(lf_server_config_get_travel_wait_max, PROP_TRAVEL_WAIT_MAX)
UINT_GETTER(lf_server_config_get_cloud_slots, PROP_CLOUD_SLOTS)
BOOL_GETTER(lf_server_config_get_travel_encounters, PROP_TRAVEL_ENCOUNTERS)
BOOL_GETTER(lf_server_config_get_bots_enabled, PROP_BOTS_ENABLED)
UINT_GETTER(lf_server_config_get_bots_max, PROP_BOTS_MAX)
UINT_GETTER(lf_server_config_get_bots_party_size, PROP_BOTS_PARTY_SIZE)
STRING_GETTER(lf_server_config_get_bots_rooms, PROP_BOTS_ROOMS)
UINT_GETTER(lf_server_config_get_bots_per_room, PROP_BOTS_PER_ROOM)
UINT_GETTER(lf_server_config_get_bots_level, PROP_BOTS_LEVEL)
STRING_GETTER(lf_server_config_get_bots_difficulty, PROP_BOTS_DIFFICULTY)
STRING_GETTER(lf_server_config_get_bots_loot, PROP_BOTS_LOOT)
UINT_GETTER(lf_server_config_get_bots_fill_period, PROP_BOTS_FILL_PERIOD)
UINT_GETTER(lf_server_config_get_bots_thinks_per_tick, PROP_BOTS_THINKS_PER_TICK)
BOOL_GETTER(lf_server_config_get_room_navigation, PROP_ROOM_NAVIGATION)
BOOL_GETTER(lf_server_config_get_foe_ranged, PROP_FOE_RANGED)
DOUBLE_GETTER(lf_server_config_get_shoot_range, PROP_SHOOT_RANGE)
DOUBLE_GETTER(lf_server_config_get_spell_range, PROP_SPELL_RANGE)
/* M18 (U18.1) */
BOOL_GETTER(lf_server_config_get_market, PROP_MARKET)
UINT_GETTER(lf_server_config_get_market_cut, PROP_MARKET_CUT)
UINT_GETTER(lf_server_config_get_market_realm_cut, PROP_MARKET_REALM_CUT)
UINT_GETTER(lf_server_config_get_market_deposit, PROP_MARKET_DEPOSIT)
UINT_GETTER(lf_server_config_get_market_min_deposit, PROP_MARKET_MIN_DEPOSIT)
UINT_GETTER(lf_server_config_get_market_max_listings, PROP_MARKET_MAX_LISTINGS)
UINT_GETTER(lf_server_config_get_market_house_listings, PROP_MARKET_HOUSE_LISTINGS)
UINT_GETTER(lf_server_config_get_market_max_price, PROP_MARKET_MAX_PRICE)
UINT_GETTER(lf_server_config_get_market_price_factor, PROP_MARKET_PRICE_FACTOR)
UINT_GETTER(lf_server_config_get_market_max_deposit_gold, PROP_MARKET_MAX_DEPOSIT_GOLD)
DOUBLE_GETTER(lf_server_config_get_market_rate, PROP_MARKET_RATE)
UINT_GETTER(lf_server_config_get_market_burst, PROP_MARKET_BURST)
DOUBLE_GETTER(lf_server_config_get_trade_distance, PROP_TRADE_DISTANCE)
/* M18 (U18.2) */
BOOL_GETTER(lf_server_config_get_crafting, PROP_CRAFTING)
UINT_GETTER(lf_server_config_get_crafting_cut, PROP_CRAFTING_CUT)
UINT_GETTER(lf_server_config_get_crafting_claim_seconds, PROP_CRAFTING_CLAIM_SECONDS)
UINT_GETTER(lf_server_config_get_crafting_max_orders, PROP_CRAFTING_MAX_ORDERS)
UINT_GETTER(lf_server_config_get_crafting_board_size, PROP_CRAFTING_BOARD_SIZE)
UINT_GETTER(lf_server_config_get_crafting_max_fee, PROP_CRAFTING_MAX_FEE)
UINT_GETTER(lf_server_config_get_crafting_max_materials, PROP_CRAFTING_MAX_MATERIALS)
UINT_GETTER(lf_server_config_get_crafting_gather_cooldown, PROP_CRAFTING_GATHER_COOLDOWN)
UINT_GETTER(lf_server_config_get_crafting_writ_reward, PROP_CRAFTING_WRIT_REWARD)
DOUBLE_GETTER(lf_server_config_get_crafting_rate, PROP_CRAFTING_RATE)
UINT_GETTER(lf_server_config_get_crafting_burst, PROP_CRAFTING_BURST)
BOOL_GETTER(lf_server_config_get_estate_enabled, PROP_ESTATE_ENABLED)
UINT_GETTER(lf_server_config_get_estate_price_percent, PROP_ESTATE_PRICE_PERCENT)
UINT_GETTER(lf_server_config_get_estate_sale_cut, PROP_ESTATE_SALE_CUT)
UINT_GETTER(lf_server_config_get_estate_arrears, PROP_ESTATE_ARREARS)
UINT_GETTER(lf_server_config_get_estate_week_seconds, PROP_ESTATE_WEEK_SECONDS)
UINT_GETTER(lf_server_config_get_warden_tow_hours, PROP_WARDEN_TOW_HOURS)
UINT_GETTER(lf_server_config_get_warden_tow_fee, PROP_WARDEN_TOW_FEE)
DOUBLE_GETTER(lf_server_config_get_warden_reach, PROP_WARDEN_REACH)
BOOL_GETTER(lf_server_config_get_finder_enabled, PROP_FINDER_ENABLED)
UINT_GETTER(lf_server_config_get_finder_queue_timeout, PROP_FINDER_QUEUE_TIMEOUT)
UINT_GETTER(lf_server_config_get_finder_accept_seconds, PROP_FINDER_ACCEPT_SECONDS)
UINT_GETTER(lf_server_config_get_finder_fill_after, PROP_FINDER_FILL_AFTER)
UINT_GETTER(lf_server_config_get_finder_level_spread, PROP_FINDER_LEVEL_SPREAD)
UINT_GETTER(lf_server_config_get_finder_raid_size, PROP_FINDER_RAID_SIZE)
STRING_GETTER(lf_server_config_get_finder_raids, PROP_FINDER_RAIDS)
UINT_GETTER(lf_server_config_get_finder_instances_max, PROP_FINDER_INSTANCES_MAX)
UINT_GETTER(lf_server_config_get_finder_instance_empty_seconds, PROP_FINDER_INSTANCE_EMPTY_SECONDS)
UINT_GETTER(lf_server_config_get_finder_instance_lifetime, PROP_FINDER_INSTANCE_LIFETIME)
UINT_GETTER(lf_server_config_get_finder_objective_percent, PROP_FINDER_OBJECTIVE_PERCENT)
UINT_GETTER(lf_server_config_get_finder_reward_gold, PROP_FINDER_REWARD_GOLD)
UINT_GETTER(lf_server_config_get_finder_offline_seconds, PROP_FINDER_OFFLINE_SECONDS)
STRING_GETTER(lf_server_config_get_finder_dungeons, PROP_FINDER_DUNGEONS)

/* U19.1: the entries of finder-dungeons (G_MAXUINT: a malformed one) */
guint
lf_server_config_count_finder_dungeons(LfServerConfig *self)
{
	g_auto(GStrv) parts = NULL;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), 0);

	count = 0;
	parts = g_strsplit(lf_server_config_get_finder_dungeons(self), ";", -1);
	for (i = 0; parts[i] != NULL; i++) {
		gint x;
		gint y;

		g_strstrip(parts[i]);
		if (parts[i][0] == '\0')
			continue;
		if (!parse_raid(parts[i], &x, &y, NULL))
			return G_MAXUINT;
		count++;
	}
	return count;
}

gboolean
lf_server_config_get_finder_dungeon(
	LfServerConfig  *self,
	guint            index,
	gint            *out_map_x,
	gint            *out_map_y,
	gchar          **out_name
){
	g_auto(GStrv) parts = NULL;
	guint seen;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(self), FALSE);

	seen = 0;
	parts = g_strsplit(lf_server_config_get_finder_dungeons(self), ";", -1);
	for (i = 0; parts[i] != NULL; i++) {
		g_strstrip(parts[i]);
		if (parts[i][0] == '\0')
			continue;
		if (seen++ == index)
			return parse_raid(parts[i], out_map_x, out_map_y, out_name);
	}
	return FALSE;
}
BOOL_GETTER(lf_server_config_get_pvp_enabled, PROP_PVP_ENABLED)
STRING_GETTER(lf_server_config_get_pvp_wild_zones, PROP_PVP_WILD_ZONES)
UINT_GETTER(lf_server_config_get_pvp_protect_seconds, PROP_PVP_PROTECT_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_kill_honor, PROP_PVP_KILL_HONOR)
UINT_GETTER(lf_server_config_get_pvp_honor_repeat_seconds, PROP_PVP_HONOR_REPEAT_SECONDS)
DOUBLE_GETTER(lf_server_config_get_pvp_duel_range, PROP_PVP_DUEL_RANGE)
UINT_GETTER(lf_server_config_get_pvp_duel_seconds, PROP_PVP_DUEL_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_queue_seconds, PROP_PVP_QUEUE_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_rating_spread, PROP_PVP_RATING_SPREAD)
UINT_GETTER(lf_server_config_get_pvp_bot_fill_seconds, PROP_PVP_BOT_FILL_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_battleground_size, PROP_PVP_BATTLEGROUND_SIZE)
UINT_GETTER(lf_server_config_get_pvp_enter_seconds, PROP_PVP_ENTER_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_countdown_seconds, PROP_PVP_COUNTDOWN_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_end_seconds, PROP_PVP_END_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_arena_seconds, PROP_PVP_ARENA_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_battleground_seconds, PROP_PVP_BATTLEGROUND_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_respawn_seconds, PROP_PVP_RESPAWN_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_reconnect_seconds, PROP_PVP_RECONNECT_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_deserter_seconds, PROP_PVP_DESERTER_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_flag_captures, PROP_PVP_FLAG_CAPTURES)
UINT_GETTER(lf_server_config_get_pvp_resource_target, PROP_PVP_RESOURCE_TARGET)
UINT_GETTER(lf_server_config_get_pvp_siege_hold_seconds, PROP_PVP_SIEGE_HOLD_SECONDS)
UINT_GETTER(lf_server_config_get_pvp_gate_health, PROP_PVP_GATE_HEALTH)
UINT_GETTER(lf_server_config_get_pvp_season_days, PROP_PVP_SEASON_DAYS)
UINT_GETTER(lf_server_config_get_pvp_base_rating, PROP_PVP_BASE_RATING)
UINT_GETTER(lf_server_config_get_pvp_rating_k, PROP_PVP_RATING_K)
UINT_GETTER(lf_server_config_get_pvp_win_honor, PROP_PVP_WIN_HONOR)
UINT_GETTER(lf_server_config_get_pvp_loss_honor, PROP_PVP_LOSS_HONOR)
UINT_GETTER(lf_server_config_get_pvp_season_honor, PROP_PVP_SEASON_HONOR)
BOOL_GETTER(lf_server_config_get_raids_enabled, PROP_RAIDS_ENABLED)
STRING_GETTER(lf_server_config_get_raids_sites, PROP_RAIDS_SITES)
DOUBLE_GETTER(lf_server_config_get_raids_tag_range, PROP_RAIDS_TAG_RANGE)
DOUBLE_GETTER(lf_server_config_get_raids_tag_seconds, PROP_RAIDS_TAG_SECONDS)
UINT_GETTER(lf_server_config_get_raids_min_share, PROP_RAIDS_MIN_SHARE)
UINT_GETTER(lf_server_config_get_raids_boss_interval_hours, PROP_RAIDS_BOSS_INTERVAL_HOURS)
UINT_GETTER(lf_server_config_get_raids_gate_interval_hours, PROP_RAIDS_GATE_INTERVAL_HOURS)
UINT_GETTER(lf_server_config_get_raids_gate_chance, PROP_RAIDS_GATE_CHANCE)
UINT_GETTER(lf_server_config_get_raids_gate_lifetime_hours, PROP_RAIDS_GATE_LIFETIME_HOURS)
UINT_GETTER(lf_server_config_get_raids_gate_wave_seconds, PROP_RAIDS_GATE_WAVE_SECONDS)
UINT_GETTER(lf_server_config_get_raids_gate_waves, PROP_RAIDS_GATE_WAVES)
UINT_GETTER(lf_server_config_get_raids_town_interval_hours, PROP_RAIDS_TOWN_INTERVAL_HOURS)
UINT_GETTER(lf_server_config_get_raids_town_chance, PROP_RAIDS_TOWN_CHANCE)
UINT_GETTER(lf_server_config_get_raids_town_limit_seconds, PROP_RAIDS_TOWN_LIMIT_SECONDS)
UINT_GETTER(lf_server_config_get_raids_town_waves, PROP_RAIDS_TOWN_WAVES)
UINT_GETTER(lf_server_config_get_raids_wave_size, PROP_RAIDS_WAVE_SIZE)
UINT_GETTER(lf_server_config_get_raids_health_base, PROP_RAIDS_HEALTH_BASE)
UINT_GETTER(lf_server_config_get_raids_health_per_level, PROP_RAIDS_HEALTH_PER_LEVEL)
UINT_GETTER(lf_server_config_get_raids_reset_seconds, PROP_RAIDS_RESET_SECONDS)
UINT_GETTER(lf_server_config_get_raids_lockout_day, PROP_RAIDS_LOCKOUT_DAY)
UINT_GETTER(lf_server_config_get_raids_lockout_hour, PROP_RAIDS_LOCKOUT_HOUR)
UINT_GETTER(lf_server_config_get_raids_mount_chance, PROP_RAIDS_MOUNT_CHANCE)
UINT_GETTER(lf_server_config_get_raids_town_watch, PROP_RAIDS_TOWN_WATCH)
UINT_GETTER(lf_server_config_get_raids_repair_hours, PROP_RAIDS_REPAIR_HOURS)
UINT_GETTER(lf_server_config_get_raids_plane_blocks, PROP_RAIDS_PLANE_BLOCKS)
BOOL_GETTER(lf_server_config_get_content_enabled, PROP_CONTENT_ENABLED)
BOOL_GETTER(lf_server_config_get_content_super_dungeons, PROP_CONTENT_SUPER_DUNGEONS)
BOOL_GETTER(lf_server_config_get_content_elite_gates, PROP_CONTENT_ELITE_GATES)
BOOL_GETTER(lf_server_config_get_content_serpents, PROP_CONTENT_SERPENTS)
BOOL_GETTER(lf_server_config_get_content_quests, PROP_CONTENT_QUESTS)
STRING_GETTER(lf_server_config_get_content_sea_pixels, PROP_CONTENT_SEA_PIXELS)
UINT_GETTER(lf_server_config_get_content_run_seconds, PROP_CONTENT_RUN_SECONDS)
STRING_GETTER(lf_server_config_get_content_catalogue, PROP_CONTENT_CATALOGUE)
BOOL_GETTER(lf_server_config_get_foe_tactics, PROP_FOE_TACTICS)
BOOL_GETTER(lf_server_config_get_death_spirit, PROP_DEATH_SPIRIT)
DOUBLE_GETTER(lf_server_config_get_death_spirit_corpse_radius, PROP_DEATH_SPIRIT_CORPSE_RADIUS)
DOUBLE_GETTER(lf_server_config_get_death_spirit_healer_reach, PROP_DEATH_SPIRIT_HEALER_REACH)
UINT_GETTER(lf_server_config_get_death_spirit_offer_seconds, PROP_DEATH_SPIRIT_OFFER_SECONDS)
UINT_GETTER(lf_server_config_get_death_spirit_health, PROP_DEATH_SPIRIT_HEALTH)
UINT_GETTER(lf_server_config_get_death_spirit_sickness_seconds, PROP_DEATH_SPIRIT_SICKNESS_SECONDS)
UINT_GETTER(lf_server_config_get_death_spirit_sickness_attributes, PROP_DEATH_SPIRIT_SICKNESS_ATTRIBUTES)
UINT_GETTER(lf_server_config_get_death_spirit_durability_loss, PROP_DEATH_SPIRIT_DURABILITY_LOSS)
BOOL_GETTER(lf_server_config_get_realm_law, PROP_REALM_LAW)
UINT_GETTER(lf_server_config_get_realm_law_guards, PROP_REALM_LAW_GUARDS)
UINT_GETTER(lf_server_config_get_town_watch, PROP_TOWN_WATCH)
BOOL_GETTER(lf_server_config_get_bank_vault, PROP_BANK_VAULT)
