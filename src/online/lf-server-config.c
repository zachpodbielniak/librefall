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
