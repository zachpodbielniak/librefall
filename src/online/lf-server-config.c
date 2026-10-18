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
	PROP_GROUP_OFFLINE_TIMEOUT,
	PROP_GROUP_RANGE,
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
	return TRUE;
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
UINT_GETTER(lf_server_config_get_group_offline_timeout, PROP_GROUP_OFFLINE_TIMEOUT)
DOUBLE_GETTER(lf_server_config_get_group_range, PROP_GROUP_RANGE)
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
