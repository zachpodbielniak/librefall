/*
 * lf-server-raids.c - world raids run by the realm: world bosses, Oblivion
 *                     gates and town raids (M19, U19.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-server-raids.h and docs/online/raids.org.  A raid is a small
 * state machine over the shared world's rooms (lf-server-world.c): its foes
 * are transient plan foes stood in the room of its site (now, when the room
 * runs, and through the world's foe provider whenever the room opens), its
 * contributors are an #LrgMmoTagBoard keyed by the raid's id, its weekly
 * lockouts an #LrgMmoLockout.  Everything runs on the realm's thread; a
 * raid's timers are the realm clock's (spawns, a gate's life) or real time
 * (waves, a town's limit, the leash).
 */

#include "librefall.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "online/lf-server-world-private.h"
#include "online/lf-server-raids-private.h"

/* the raids think twice a second */
#define TICK_PERIOD (0.5)

/* a raid's foes are ids FOE_BASE + raid * FOES_PER_RAID + slot */
#define FOE_BASE (0x20000000u)
#define FOES_PER_RAID (64u)
#define RAID_ID_MAX (0x1fffffu)

/* the most foes a wave or a phase's call brings */
#define MAX_WAVE_FOES (24u)
#define MAX_PHASE_ADDS (12u)

/* nobody of the sites' text, names or positions may exceed these */
#define NAME_LIMIT (48)
#define COORD_LIMIT (1.0e7)

typedef enum {
	ROLE_BOSS,
	ROLE_ADD,
	ROLE_WAVE
} Role;

typedef struct {
	LfRaidSiteKind  kind;
	gint            region;
	gchar          *region_name;
	gchar          *town;
	gchar          *room;
	gdouble         pos[3];
	guint           level;
} Site;

typedef struct {
	Site        *site;
	guint        cycle;
	guint        defeats;
	LfRaidState  state;        /* WAITING or ACTIVE */
	guint64      next_spawn;   /* realm clock seconds */
	guint        raid_id;      /* the raid while ACTIVE, 0 else */
} Region;

typedef struct {
	gint         region;
	guint        cycle;
	guint        defeats;
	LfRaidState  state;
	guint64      next_spawn;
} SavedRegion;

typedef struct {
	guint32  id;
	Role     role;
	gchar   *name;
	gint     mobile;
	guint    level;
	gboolean alive;
	gdouble  pos[3];
} RaidFoe;

typedef struct {
	guint        id;
	LfRaidKind   kind;
	Site        *site;
	gchar       *name;
	guint        level;
	LfRaidState  state;
	guint        phase;
	guint        wave;
	guint        waves;
	guint        size;           /* players it is scaled for (only grows until a reset) */
	gint64       next_wave_us;   /* gates: the next wave, real time */
	gint64       limit_us;       /* towns: the limit, real time (0: none) */
	guint64      ends;           /* gates: the realm clock second the gate collapses at */
	GPtrArray   *foes;           /* RaidFoe* */
	gint64       alone_since_us; /* nobody in range since (0: somebody is) */
	gboolean     engaged;        /* somebody fought it since the last reset */
	gboolean     standing;       /* its foes stand in a running room */
	guint        cycle;          /* a boss's cycle when it stirred */
	gboolean     captain;        /* town raids: the captain was sent */
} Raid;

struct _LfServerRaids {
	GObject               parent_instance;
	LfServer             *server;       /* borrowed: the server owns its raids */
	LfServerWorld        *world;        /* borrowed */
	GPtrArray            *sites;        /* Site* */
	GHashTable           *regions;      /* GINT region -> Region* */
	GHashTable           *saved;        /* GINT region -> SavedRegion* (sites not added yet) */
	GPtrArray            *raids;        /* Raid*, active */
	LrgMmoTagBoard       *board;
	LrgMmoLockout        *lockout;
	GHashTable           *mounts;       /* "account\x1fregion" -> TRUE */
	guint                 next_id;
	guint                 won[3];
	guint                 failed[3];
	gdouble               accumulated;
	gboolean              started;
	gboolean              dirty;
	guint                 due_id;
	guint                 hurt_id;
	guint                 died_id;
	GRand                *rand;
	LfServerRaidLootFunc  loot_func;
	gpointer              loot_data;
	GDestroyNotify        loot_destroy;
	LfItemTemplateTable  *templates;    /* borrowed */
};

G_DEFINE_FINAL_TYPE(LfServerRaids, lf_server_raids, G_TYPE_OBJECT)

enum {
	SIGNAL_STARTED,
	SIGNAL_PHASE,
	SIGNAL_WON,
	SIGNAL_FAILED,
	SIGNAL_MOUNT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_ENUM_TYPE(LfRaidKind, lf_raid_kind,
	G_DEFINE_ENUM_VALUE(LF_RAID_KIND_WORLD_BOSS, "world-boss"),
	G_DEFINE_ENUM_VALUE(LF_RAID_KIND_GATE, "gate"),
	G_DEFINE_ENUM_VALUE(LF_RAID_KIND_TOWN, "town"))

G_DEFINE_ENUM_TYPE(LfRaidState, lf_raid_state,
	G_DEFINE_ENUM_VALUE(LF_RAID_STATE_WAITING, "waiting"),
	G_DEFINE_ENUM_VALUE(LF_RAID_STATE_ACTIVE, "active"),
	G_DEFINE_ENUM_VALUE(LF_RAID_STATE_WON, "won"),
	G_DEFINE_ENUM_VALUE(LF_RAID_STATE_FAILED, "failed"))

G_DEFINE_ENUM_TYPE(LfRaidNotice, lf_raid_notice,
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_ANNOUNCE, "announce"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_PHASE, "phase"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_WAVE, "wave"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_WON, "won"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_FAILED, "failed"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_REWARD, "reward"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_LOCKED, "locked"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_STATUS, "status"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_LIST, "list"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_TAGGED, "tagged"))

G_DEFINE_ENUM_TYPE(LfRaidSiteKind, lf_raid_site_kind,
	G_DEFINE_ENUM_VALUE(LF_RAID_SITE_BOSS, "boss"),
	G_DEFINE_ENUM_VALUE(LF_RAID_SITE_TOWN, "town"))

/* ------------------------------------------------------------------ */
/* LfRaid                                                             */

static LfRaid *
raid_snapshot_new(void)
{
	LfRaid *self;

	self = g_new0(LfRaid, 1);
	self->ref_count = 1;
	self->region = -1;
	self->name = g_strdup("");
	self->region_name = g_strdup("");
	self->town = g_strdup("");
	self->room = g_strdup("");
	self->tagged_by = g_strdup("");
	self->phase = 1;
	self->health_percent = 100;
	return self;
}

LfRaid *
lf_raid_ref(LfRaid *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_raid_unref(LfRaid *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self->region_name);
	g_free(self->town);
	g_free(self->room);
	g_free(self->tagged_by);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfRaid, lf_raid, lf_raid_ref, lf_raid_unref)

/* ------------------------------------------------------------------ */
/* Pure rules                                                         */

void
lf_server_raids_scale(
	LfRaidKind  kind,
	guint       party_size,
	gdouble    *out_health,
	gdouble    *out_damage
){
	gdouble health;
	gdouble damage;

	party_size = CLAMP(party_size, 1u, (guint)LF_SERVER_RAIDS_MAX_SIZE);
	/* level 1: only the party's share (the raid's level is in its base numbers) */
	if (kind == LF_RAID_KIND_WORLD_BOSS)
		lf_world_bosses_scale(1, party_size, &health, &damage);
	else
		lf_gates_scale(1, party_size, &health, &damage);
	if (out_health != NULL)
		*out_health = health;
	if (out_damage != NULL)
		*out_damage = damage;
}

gchar *
lf_server_raids_lockout_key(
	LfRaidKind kind,
	gint       region
){
	if (kind != LF_RAID_KIND_WORLD_BOSS)
		return g_strdup("");
	return g_strdup_printf("boss:%d", region);
}

/* a hash of four numbers (FNV-1a over the bytes) */
static guint64
mix(
	guint64 a,
	guint64 b,
	guint64 c,
	guint64 salt
){
	guint64 values[4];
	guint64 hash;
	guint i;
	guint j;

	values[0] = a;
	values[1] = b;
	values[2] = c;
	values[3] = salt;
	hash = G_GUINT64_CONSTANT(14695981039346656037);
	for (i = 0; i < 4; i++)
		for (j = 0; j < 8; j++)
			hash = (hash ^ ((values[i] >> (8 * j)) & 0xff)) * G_GUINT64_CONSTANT(1099511628211);
	return hash;
}

static guint64
hash_text(const gchar *text)
{
	guint64 hash;

	hash = G_GUINT64_CONSTANT(14695981039346656037);
	for (; text != NULL && *text != '\0'; text++)
		hash = (hash ^ (guint8)*text) * G_GUINT64_CONSTANT(1099511628211);
	return hash;
}

gchar *
lf_server_raids_make_mount(
	const gchar  *boss,
	gint          region,
	const gchar **out_coat
){
	static const gchar * const coats[] = { "white", "palomino", "black", "grey" };
	g_autofree gchar *first = NULL;
	guint64 hash;
	const gchar *coat;
	const gchar *space;
	glong length;

	g_return_val_if_fail(boss != NULL, NULL);

	hash = mix(hash_text(boss), (guint64)region, 0, 77);
	coat = coats[hash % G_N_ELEMENTS(coats)];
	/*
	 * "<First>'s Charger": a steed's name holds 24 characters
	 * (LF_STEED_NAME_MAX), so the boss's first word (at most 14
	 * characters, never cutting one) is what the mount is named for.
	 */
	space = strchr(boss, ' ');
	first = space != NULL ? g_strndup(boss, (gsize)(space - boss)) : g_strdup(boss);
	length = g_utf8_strlen(first, -1);
	if (length > 14) {
		gchar *cut;

		cut = g_utf8_substring(first, 0, 14);
		g_free(first);
		first = cut;
	}
	if (first[0] == '\0') {
		g_free(first);
		first = g_strdup("Boss");
	}
	if (out_coat != NULL)
		*out_coat = coat;
	return g_strdup_printf("%s's Charger", first);
}

/* ------------------------------------------------------------------ */
/* Small things                                                       */

static LfServerConfig *
config(LfServerRaids *self)
{
	return lf_server_get_config(self->server);
}

static gdouble
distance(
	const gdouble *a,
	const gdouble *b
){
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	            (a[2] - b[2]) * (a[2] - b[2]));
}

static guint32
seed_of(LfServerRaids *self)
{
	return (guint32)(hash_text(lf_server_get_realm_name(self->server)) & 0xffffffffu);
}

static guint64
world_seconds(LfServerRaids *self)
{
	return lf_server_world_get_world_seconds(self->world);
}

static const gchar *
kind_label(LfRaidKind kind)
{
	return kind == LF_RAID_KIND_WORLD_BOSS ? "world boss" : kind == LF_RAID_KIND_GATE ? "gate" : "town raid";
}

static void
site_free(gpointer data)
{
	Site *site;

	site = (Site *)data;
	g_free(site->region_name);
	g_free(site->town);
	g_free(site->room);
	g_free(site);
}

static void
raid_foe_free(gpointer data)
{
	g_free(((RaidFoe *)data)->name);
	g_free(data);
}

static void
raid_free(gpointer data)
{
	Raid *raid;

	raid = (Raid *)data;
	g_free(raid->name);
	g_ptr_array_unref(raid->foes);
	g_free(raid);
}

static guint
raid_id_of_foe(guint32 foe)
{
	if (foe < FOE_BASE)
		return 0;
	return (guint)((foe - FOE_BASE) / FOES_PER_RAID);
}

static Raid *
raid_find(
	LfServerRaids *self,
	guint          id
){
	guint i;

	for (i = 0; id != 0 && i < self->raids->len; i++)
		if (((Raid *)g_ptr_array_index(self->raids, i))->id == id)
			return (Raid *)g_ptr_array_index(self->raids, i);
	return NULL;
}

static RaidFoe *
raid_boss_of(Raid *raid)
{
	guint i;

	for (i = 0; i < raid->foes->len; i++)
		if (((RaidFoe *)g_ptr_array_index(raid->foes, i))->role == ROLE_BOSS)
			return (RaidFoe *)g_ptr_array_index(raid->foes, i);
	return NULL;
}

static guint
raid_alive(
	Raid *raid,
	Role  role
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < raid->foes->len; i++) {
		RaidFoe *foe;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i);
		if (foe->alive && foe->role == role)
			n++;
	}
	return n;
}

/* a player we pay: a person, not one of the realm's bots */
static gboolean
is_person(const gchar *account)
{
	return !lf_server_account_is_bot(account);
}

/* ------------------------------------------------------------------ */
/* Messages                                                           */

static void
notice_account(
	LfServerRaids *self,
	const gchar   *account,
	Raid          *raid,
	LfRaidNotice   kind,
	const gchar   *text
){
	lf_server_world_notify(self->world, account, LF_WORLD_EVENT_RAID,
	                       raid != NULL ? (guint64)raid->id : 0, raid != NULL ? raid->name : "",
	                       text, (gint)kind);
}

static void
notice_room(
	LfServerRaids *self,
	Raid          *raid,
	LfRaidNotice   kind,
	const gchar   *text
){
	g_autoptr(GPtrArray) players = NULL;
	guint i;

	players = lf_server_list_room_players(self->server, raid->site->room);
	for (i = 0; i < players->len; i++)
		notice_account(self, (const gchar *)g_ptr_array_index(players, i), raid, kind, text);
}

static void
notice_all(
	LfServerRaids *self,
	Raid          *raid,
	LfRaidNotice   kind,
	const gchar   *text
){
	lf_server_world_broadcast(self->world, LF_WORLD_EVENT_RAID, raid != NULL ? (guint64)raid->id : 0,
	                          raid != NULL ? raid->name : "", text, (gint)kind);
}

/* ------------------------------------------------------------------ */
/* Snapshots                                                          */

static guint
raid_health_percent(
	LfServerRaids *self,
	Raid          *raid
){
	LfServerFoeView view;
	RaidFoe *boss;

	boss = raid_boss_of(raid);
	if (boss == NULL || !boss->alive || !raid->standing ||
	    !lf_server_world_find_foe(self->world, raid->site->room, boss->id, &view) ||
	    view.max_health == 0)
		return 100;
	return (guint)MIN(((guint64)view.health * 100 + view.max_health - 1) / view.max_health, 100u);
}

static LfRaid *
snapshot_raid(
	LfServerRaids *self,
	Raid          *raid
){
	LfRaid *out;
	const gchar *first;

	out = raid_snapshot_new();
	out->id = raid->id;
	out->kind = raid->kind;
	out->state = raid->state;
	g_free(out->name);
	out->name = g_strdup(raid->name);
	out->region = raid->site->kind == LF_RAID_SITE_BOSS ? raid->site->region : -1;
	g_free(out->region_name);
	out->region_name = g_strdup(raid->site->region_name != NULL ? raid->site->region_name : "");
	g_free(out->town);
	out->town = g_strdup(raid->site->town);
	g_free(out->room);
	out->room = g_strdup(raid->site->room);
	out->level = raid->level;
	out->phase = raid->phase;
	out->wave = raid->wave;
	out->waves = raid->waves;
	out->participants = raid->size;
	out->health_percent = raid_health_percent(self, raid);
	out->ends = raid->ends;
	first = lrg_mmo_tag_board_get_first(self->board, raid->id);
	g_free(out->tagged_by);
	out->tagged_by = g_strdup(first != NULL ? first : "");
	if (raid->site->kind == LF_RAID_SITE_BOSS) {
		Region *region;

		region = (Region *)g_hash_table_lookup(self->regions, GINT_TO_POINTER(raid->site->region));
		if (region != NULL)
			out->defeats = region->defeats;
	}
	return out;
}

static LfRaid *
snapshot_waiting(Region *region)
{
	LfRaid *out;

	out = raid_snapshot_new();
	out->kind = LF_RAID_KIND_WORLD_BOSS;
	/* a boss the realm owes (it stood when the realm stopped) stands again at the next tick */
	out->state = region->state;
	out->region = region->site->region;
	g_free(out->region_name);
	out->region_name = g_strdup(region->site->region_name);
	g_free(out->town);
	out->town = g_strdup(region->site->town);
	g_free(out->room);
	out->room = g_strdup(region->site->room);
	out->level = region->site->level;
	out->next_spawn = region->next_spawn;
	out->defeats = region->defeats;
	return out;
}

/* ------------------------------------------------------------------ */
/* A raid's foes                                                      */

/* the health and damage of a foe of @raid now (clamped to what plans allow) */
static void
foe_stats(
	LfServerRaids *self,
	Raid          *raid,
	RaidFoe       *foe,
	guint         *health,
	guint         *damage_min,
	guint         *damage_max
){
	gdouble health_mult;
	gdouble damage_mult;
	gdouble base;
	gdouble dmin;
	gdouble dmax;

	lf_server_raids_scale(raid->kind, raid->size, &health_mult, &damage_mult);
	base = (gdouble)lf_server_config_get_raids_health_base(config(self)) +
	       (gdouble)lf_server_config_get_raids_health_per_level(config(self)) * (gdouble)raid->level;
	if (foe->role == ROLE_BOSS) {
		dmin = 2.0 + (gdouble)raid->level;
		dmax = 4.0 + 2.0 * (gdouble)raid->level;
		damage_mult *= 1.5 * lf_world_bosses_phase_damage(raid->phase);
	} else {
		/* the company of a boss: a sixth of its health, a lighter hand */
		base /= 6.0;
		dmin = 1.0 + (gdouble)(raid->level / 2);
		dmax = 2.0 + (gdouble)raid->level;
	}
	*health = (guint)CLAMP(base * health_mult, 1.0, 100000.0);
	*damage_min = (guint)CLAMP(dmin * damage_mult, 1.0, 100000.0);
	*damage_max = (guint)CLAMP(dmax * damage_mult, (gdouble)*damage_min, 100000.0);
}

/* one entry of a plan's "foes" for @foe (a floating a{sv}) */
static GVariant *
foe_entry(
	LfServerRaids *self,
	Raid          *raid,
	RaidFoe       *foe
){
	GVariantDict dict;
	guint health;
	guint damage_min;
	guint damage_max;

	foe_stats(self, raid, foe, &health, &damage_min, &damage_max);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "u", foe->id);
	g_variant_dict_insert(&dict, "name", "s", foe->name);
	g_variant_dict_insert(&dict, "mobile", "i", (gint32)foe->mobile);
	g_variant_dict_insert(&dict, "level", "u", foe->level);
	g_variant_dict_insert(&dict, "health", "u", health);
	g_variant_dict_insert(&dict, "damage-min", "u", damage_min);
	g_variant_dict_insert(&dict, "damage-max", "u", damage_max);
	g_variant_dict_insert(&dict, "armor", "u", foe->role == ROLE_BOSS ? 10u : 0u);
	g_variant_dict_insert(&dict, "speed", "d", 3.5);
	g_variant_dict_insert(&dict, "x", "d", foe->pos[0]);
	g_variant_dict_insert(&dict, "y", "d", foe->pos[1]);
	g_variant_dict_insert(&dict, "z", "d", foe->pos[2]);
	g_variant_dict_insert(&dict, "gold", "u", 0u);
	g_variant_dict_insert(&dict, "transient", "b", TRUE);
	return g_variant_dict_end(&dict);
}

/* every living foe of @raid as an aa{sv} (floating) */
static GVariant *
foes_of(
	LfServerRaids *self,
	Raid          *raid
){
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < raid->foes->len; i++) {
		RaidFoe *foe;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i);
		if (foe->alive)
			g_variant_builder_add_value(&builder, foe_entry(self, raid, foe));
	}
	return g_variant_builder_end(&builder);
}

/* the lowest free slot of a raid's ids, or 64 when it is full */
static guint
free_slot(Raid *raid)
{
	guint slot;
	guint i;

	for (slot = 0; slot < FOES_PER_RAID; slot++) {
		gboolean used;

		used = FALSE;
		for (i = 0; i < raid->foes->len && !used; i++)
			used = ((RaidFoe *)g_ptr_array_index(raid->foes, i))->id ==
			       FOE_BASE + raid->id * FOES_PER_RAID + slot;
		if (!used)
			return slot;
	}
	return FOES_PER_RAID;
}

/* a new foe of @raid (not yet in the world); NULL when the raid's ids are full */
static RaidFoe *
raid_add_foe(
	Raid        *raid,
	Role         role,
	const gchar *name,
	gint         mobile,
	guint        order,
	guint        of
){
	RaidFoe *foe;
	guint slot;
	gdouble angle;
	gdouble radius;

	slot = free_slot(raid);
	if (slot >= FOES_PER_RAID)
		return NULL;
	foe = g_new0(RaidFoe, 1);
	foe->id = FOE_BASE + raid->id * FOES_PER_RAID + slot;
	foe->role = role;
	foe->name = g_strdup(name);
	foe->mobile = mobile;
	foe->level = raid->level;
	foe->alive = TRUE;
	memcpy(foe->pos, raid->site->pos, sizeof(foe->pos));
	if (role != ROLE_BOSS || order > 0) {
		/* round the site on a ring, the ring wider with every foe */
		angle = (gdouble)order * 2.0 * G_PI / (gdouble)MAX(of, 1u) + (gdouble)raid->wave;
		radius = 3.0 + (gdouble)(order % 3);
		foe->pos[0] += cos(angle) * radius;
		foe->pos[2] += sin(angle) * radius;
	}
	g_ptr_array_add(raid->foes, foe);
	return foe;
}

/* the foes of a wave or a call: how many for the players present */
static guint
wave_foes(
	LfServerRaids *self,
	Raid          *raid
){
	return MIN(lf_server_config_get_raids_wave_size(config(self)) + (raid->size - 1) / 2,
	           MAX_WAVE_FOES);
}

/* the mobile of one raider by role and place in the wave */
static gint
raider_mobile(
	LfServerRaids *self,
	Raid          *raid,
	guint          order
){
	const gint *roster;
	guint n;

	if (raid->kind == LF_RAID_KIND_GATE) {
		roster = lf_gates_roster_for_level((gint)raid->level, &n);
		return n > 0 ? roster[mix(seed_of(self), raid->id, raid->wave, order) % n] : 7;
	}
	/* orcs early, skeletal warriors later (a boss's company in the offline game) */
	return raid->level < 12 ? 7 : 15;
}

/* puts @entries of @raid into the world: now when its room runs, else when it opens */
static void
raid_materialize(
	LfServerRaids *self,
	Raid          *raid,
	GVariant      *entries
){
	g_autoptr(GError) error = NULL;

	if (!lf_server_world_add_foes(self->world, raid->site->room, entries, &error))
		g_warning("online server: the foes of raid %u (%s) are refused: %s", raid->id, raid->name,
		          error->message);
	raid->standing = lf_server_world_is_room_run(self->world, raid->site->room);
}

/* sends a wave: new foes into the world, told to the room */
static void
raid_send_wave(
	LfServerRaids *self,
	Raid          *raid
){
	g_autofree gchar *text = NULL;
	GVariantBuilder builder;
	guint n;
	guint i;

	n = wave_foes(self, raid);
	raid->wave++;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < n; i++) {
		g_autofree gchar *name = NULL;
		RaidFoe *foe;
		gint mobile;

		mobile = raider_mobile(self, raid, i);
		name = g_strdup_printf("%s", raid->kind == LF_RAID_KIND_GATE ? "Daedra of the gate" : "Raider");
		foe = raid_add_foe(raid, ROLE_WAVE, name, mobile, i, n);
		if (foe != NULL)
			g_variant_builder_add_value(&builder, foe_entry(self, raid, foe));
	}
	raid_materialize(self, raid, g_variant_builder_end(&builder));
	text = raid->kind == LF_RAID_KIND_GATE
	       ? g_strdup_printf("Wave %u of %u pours out of the gate.", raid->wave, raid->waves)
	       : g_strdup_printf("Wave %u of %u of the raiders attacks.", raid->wave, raid->waves);
	notice_room(self, raid, LF_RAID_NOTICE_WAVE, text);
}

/* rescales every living foe of @raid to its size and phase */
static void
raid_rescale(
	LfServerRaids *self,
	Raid          *raid
){
	guint i;

	for (i = 0; i < raid->foes->len; i++) {
		RaidFoe *foe;
		guint health;
		guint damage_min;
		guint damage_max;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i);
		if (!foe->alive)
			continue;
		foe_stats(self, raid, foe, &health, &damage_min, &damage_max);
		lf_server_world_rescale_foe(self->world, raid->site->room, foe->id, health, damage_min,
		                            damage_max);
	}
}

/* takes a foe of @raid out of the world and the list */
static void
raid_drop_foe(
	LfServerRaids *self,
	Raid          *raid,
	RaidFoe       *foe
){
	lf_server_world_remove_foe(self->world, raid->site->room, foe->id);
	g_ptr_array_remove(raid->foes, foe);
}

/* takes every foe (or only the company of the boss) out of the world */
static void
raid_drop_foes(
	LfServerRaids *self,
	Raid          *raid,
	gboolean       only_company
){
	guint i;

	for (i = raid->foes->len; i > 0; i--) {
		RaidFoe *foe;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i - 1);
		if (only_company && foe->role == ROLE_BOSS)
			continue;
		raid_drop_foe(self, raid, foe);
	}
}

/* ------------------------------------------------------------------ */
/* Raids                                                              */

static Raid *
raid_new(
	LfServerRaids *self,
	LfRaidKind     kind,
	Site          *site,
	const gchar   *name
){
	Raid *raid;

	raid = g_new0(Raid, 1);
	/* ids count up and wrap; one that is in use is skipped */
	do {
		self->next_id = self->next_id >= RAID_ID_MAX ? 1 : self->next_id + 1;
	} while (raid_find(self, self->next_id) != NULL);
	raid->id = self->next_id;
	raid->kind = kind;
	raid->site = site;
	raid->name = g_strdup(name);
	raid->level = site->level;
	raid->state = LF_RAID_STATE_ACTIVE;
	raid->phase = 1;
	raid->size = 1;
	raid->foes = g_ptr_array_new_with_free_func(raid_foe_free);
	self->dirty = TRUE;
	return raid;
}

/* a raid stands: it is listed, its foes are in the world, everyone hears of it */
static void
raid_begin(
	LfServerRaids *self,
	Raid          *raid,
	const gchar   *announcement
){
	g_autoptr(LfRaid) snapshot = NULL;
	g_autoptr(GVariant) entries = NULL;

	g_ptr_array_add(self->raids, raid);
	entries = g_variant_ref_sink(foes_of(self, raid));
	raid_materialize(self, raid, g_variant_ref(entries));
	notice_all(self, raid, LF_RAID_NOTICE_ANNOUNCE, announcement);
	snapshot = snapshot_raid(self, raid);
	g_signal_emit(self, signals[SIGNAL_STARTED], 0, snapshot);
}

static Raid *
start_boss(
	LfServerRaids *self,
	Region        *region
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *text = NULL;
	Raid *raid;
	gint mobile;

	name = lf_world_bosses_make_name(seed_of(self), region->site->region, region->cycle);
	mobile = lf_world_bosses_pick_mobile(seed_of(self), region->site->region, region->cycle,
	                                     (gint)region->site->level);
	raid = raid_new(self, LF_RAID_KIND_WORLD_BOSS, region->site, name);
	raid->cycle = region->cycle;
	raid_add_foe(raid, ROLE_BOSS, name, mobile, 0, 1);
	region->state = LF_RAID_STATE_ACTIVE;
	region->raid_id = raid->id;
	text = g_strdup_printf("%s has risen near %s in %s!", name, region->site->town,
	                       region->site->region_name);
	raid_begin(self, raid, text);
	return raid;
}

static Raid *
start_gate(
	LfServerRaids *self,
	Site          *site
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *warden = NULL;
	g_autofree gchar *text = NULL;
	Raid *raid;
	guint n;
	guint i;

	name = g_strdup_printf("Oblivion Gate of %s", site->town);
	raid = raid_new(self, LF_RAID_KIND_GATE, site, name);
	raid->waves = lf_server_config_get_raids_gate_waves(config(self));
	raid->ends = world_seconds(self) +
	             (guint64)lf_server_config_get_raids_gate_lifetime_hours(config(self)) * 3600u;
	warden = g_strdup_printf("Warden of the Gate of %s", site->town);
	raid_add_foe(raid, ROLE_BOSS, warden, lf_gates_warden_for_level((gint)raid->level), 0, 1);
	raid->next_wave_us = lf_server_world_now_us(self->world) +
	                     (gint64)lf_server_config_get_raids_gate_wave_seconds(config(self)) * G_USEC_PER_SEC;
	/* the first wave comes with the gate */
	n = wave_foes(self, raid);
	raid->wave = 1;
	for (i = 0; i < n; i++)
		raid_add_foe(raid, ROLE_WAVE, "Daedra of the gate", raider_mobile(self, raid, i), i, n);
	text = g_strdup_printf("An Oblivion gate has opened near %s!", site->town);
	raid_begin(self, raid, text);
	return raid;
}

static Raid *
start_town(
	LfServerRaids *self,
	Site          *site
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *text = NULL;
	Raid *raid;
	guint n;
	guint i;

	name = g_strdup_printf("Raid on %s", site->town);
	raid = raid_new(self, LF_RAID_KIND_TOWN, site, name);
	raid->waves = lf_server_config_get_raids_town_waves(config(self));
	raid->limit_us = lf_server_world_now_us(self->world) +
	                 (gint64)lf_server_config_get_raids_town_limit_seconds(config(self)) * G_USEC_PER_SEC;
	n = wave_foes(self, raid);
	raid->wave = 1;
	for (i = 0; i < n; i++)
		raid_add_foe(raid, ROLE_WAVE, "Raider", raider_mobile(self, raid, i), i, n);
	text = g_strdup_printf("Raiders march on %s!", site->town);
	raid_begin(self, raid, text);
	return raid;
}

/* a raid that is over leaves the list; its foes leave the world */
static void
raid_end(
	LfServerRaids *self,
	Raid          *raid
){
	raid_drop_foes(self, raid, FALSE);
	lrg_mmo_tag_board_clear(self->board, raid->id);
	if (raid->site->kind == LF_RAID_SITE_BOSS) {
		Region *region;

		region = (Region *)g_hash_table_lookup(self->regions, GINT_TO_POINTER(raid->site->region));
		if (region != NULL && region->raid_id == raid->id)
			region->raid_id = 0;
	}
	g_ptr_array_remove(self->raids, raid);
	self->dirty = TRUE;
}

/* ------------------------------------------------------------------ */
/* Rewards                                                            */

static gboolean
mount_key_has(
	LfServerRaids *self,
	const gchar   *account,
	gint           region
){
	g_autofree gchar *key = NULL;

	key = g_strdup_printf("%s\x1f%d", account, region);
	return g_hash_table_contains(self->mounts, key);
}

/* the time of a lockout's end for a message */
static gchar *
format_time(gint64 unix_time)
{
	g_autoptr(GDateTime) when = NULL;

	when = g_date_time_new_from_unix_utc(unix_time);
	if (when == NULL)
		return g_strdup("a later time");
	return g_date_time_format(when, "%Y-%m-%d %H:%M UTC");
}

/* pays everyone who earned the won raid; the accounts paid come back */
static GPtrArray *
raid_pay(
	LfServerRaids *self,
	Raid          *raid
){
	g_autoptr(LfRaid) snapshot = NULL;
	g_auto(GStrv) eligible = NULL;
	g_autofree gchar *lock_key = NULL;
	GPtrArray *paid;
	gint64 now;
	guint i;
	gdouble share;

	paid = g_ptr_array_new_with_free_func(g_free);
	snapshot = snapshot_raid(self, raid);
	now = lf_server_world_unix_now(self->world);
	lock_key = lf_server_raids_lockout_key(raid->kind, raid->site->region);
	share = (gdouble)lf_server_config_get_raids_min_share(config(self)) / 100.0;
	eligible = lrg_mmo_tag_board_get_eligible(self->board, raid->id, share,
	                                          lf_server_config_get_raids_tag_seconds(config(self)));
	for (i = 0; eligible[i] != NULL; i++) {
		g_autofree gchar *line = NULL;
		g_autofree gchar *until = NULL;
		g_autoptr(GVariant) loot = NULL;
		const gchar *account;
		guint gold;
		gint renown;
		gboolean mount;
		gint64 reset;

		account = eligible[i];
		if (!is_person(account))
			continue;
		/* the weekly lockout: one reward per region per week */
		if (lock_key[0] != '\0' && lrg_mmo_lockout_is_locked(self->lockout, account, lock_key, now)) {
			reset = lrg_mmo_lockout_get_reset(self->lockout, account, lock_key, now);
			until = format_time(reset);
			line = g_strdup_printf("You are locked out of %s's rewards until %s.", raid->name, until);
			notice_account(self, account, raid, LF_RAID_NOTICE_LOCKED, line);
			continue;
		}
		gold = (raid->kind == LF_RAID_KIND_WORLD_BOSS ? 300u : 150u) + 40u * raid->level +
		       5u * raid->size;
		renown = (gint)(raid->kind == LF_RAID_KIND_WORLD_BOSS ? 20u + 3u * raid->level
		                : raid->kind == LF_RAID_KIND_GATE ? 15u + 2u * raid->level
		                : 10u + 2u * raid->level);
		if (self->loot_func != NULL)
			loot = self->loot_func(snapshot, account, self->loot_data);
		if (loot != NULL)
			g_variant_ref_sink(loot);
		if (!lf_server_world_grant_reward(self->world, account, gold, loot, raid->name))
			continue;
		loot = NULL;
		lf_server_world_add_renown(self->world, account, renown, raid->name);
		g_ptr_array_add(paid, g_strdup(account));
		if (lock_key[0] != '\0') {
			lrg_mmo_lockout_lock(self->lockout, account, lock_key, now);
			self->dirty = TRUE;
		}
		mount = FALSE;
		if (raid->kind == LF_RAID_KIND_WORLD_BOSS && !mount_key_has(self, account, raid->site->region) &&
		    g_rand_int_range(self->rand, 0, 1000) <
		    (gint32)lf_server_config_get_raids_mount_chance(config(self))) {
			g_autofree gchar *mount_name = NULL;
			g_autofree gchar *key = NULL;
			const gchar *coat;

			mount_name = lf_server_raids_make_mount(raid->name, raid->site->region, &coat);
			key = g_strdup_printf("%s\x1f%d", account, raid->site->region);
			g_hash_table_add(self->mounts, g_steal_pointer(&key));
			lf_server_world_notify(self->world, account, LF_WORLD_EVENT_MOUNT, raid->id, mount_name,
			                       coat, (gint)raid->id);
			g_signal_emit(self, signals[SIGNAL_MOUNT], 0, account, mount_name, snapshot);
			mount = TRUE;
		}
		line = g_strdup_printf("%s paid you %u gold and %d renown%s.", raid->name, gold, renown,
		                       mount ? "; a mount is yours" : "");
		notice_account(self, account, raid, LF_RAID_NOTICE_REWARD, line);
	}
	return paid;
}

/* the raid is over: won (the boss fell) or failed */
static void
raid_finish(
	LfServerRaids *self,
	Raid          *raid,
	gboolean       won
){
	g_autoptr(LfRaid) snapshot = NULL;
	g_autoptr(GPtrArray) paid = NULL;
	g_autofree gchar *text = NULL;
	g_auto(GStrv) accounts = NULL;
	guint k;
	guint i;

	k = (guint)raid->kind;
	raid->state = won ? LF_RAID_STATE_WON : LF_RAID_STATE_FAILED;
	if (won) {
		paid = raid_pay(self, raid);
		self->won[k]++;
		text = g_strdup_printf(raid->kind == LF_RAID_KIND_WORLD_BOSS ? "%s has fallen!"
		                       : raid->kind == LF_RAID_KIND_GATE ? "%s is closed: its warden has fallen!"
		                       : "%s is beaten back!", raid->name);
	} else {
		self->failed[k]++;
		text = g_strdup_printf(raid->kind == LF_RAID_KIND_GATE ? "%s collapsed unclosed."
		                       : "%s was lost: the raiders have their way.", raid->name);
	}
	snapshot = snapshot_raid(self, raid);
	snapshot->state = raid->state;
	/* a world boss's region starts its next timer; one boss at a time */
	if (raid->site->kind == LF_RAID_SITE_BOSS) {
		Region *region;

		region = (Region *)g_hash_table_lookup(self->regions, GINT_TO_POINTER(raid->site->region));
		if (region != NULL) {
			region->cycle++;
			if (won)
				region->defeats++;
			region->state = LF_RAID_STATE_WAITING;
			region->next_spawn = world_seconds(self) +
			                     (guint64)lf_server_config_get_raids_boss_interval_hours(config(self)) * 3600u;
			snapshot->defeats = region->defeats;
		}
	}
	notice_all(self, raid, won ? LF_RAID_NOTICE_WON : LF_RAID_NOTICE_FAILED, text);
	raid_end(self, raid);
	self->dirty = TRUE;
	if (won) {
		GPtrArray *names;

		names = g_ptr_array_new();
		for (i = 0; i < paid->len; i++)
			g_ptr_array_add(names, g_ptr_array_index(paid, i));
		g_ptr_array_add(names, NULL);
		g_signal_emit(self, signals[SIGNAL_WON], 0, snapshot, (gchar **)names->pdata);
		g_ptr_array_free(names, TRUE);
	} else {
		g_signal_emit(self, signals[SIGNAL_FAILED], 0, snapshot);
	}
}

/* ------------------------------------------------------------------ */
/* Updating a raid                                                    */

/* a call for aid and harder blows at a new phase */
static void
raid_enter_phase(
	LfServerRaids *self,
	Raid          *raid,
	guint          phase
){
	g_autoptr(LfRaid) snapshot = NULL;
	g_autofree gchar *text = NULL;
	RaidFoe *boss;
	GVariantBuilder builder;
	guint adds;
	guint i;

	boss = raid_boss_of(raid);
	raid->phase = phase;
	/* harder blows now, a company at its side */
	raid_rescale(self, raid);
	adds = MIN(MAX(wave_foes(self, raid) / 2, 2u), MAX_PHASE_ADDS);
	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < adds; i++) {
		RaidFoe *add;

		add = raid_add_foe(raid, ROLE_ADD, "Servant", raider_mobile(self, raid, i), i, adds);
		if (add != NULL)
			g_variant_builder_add_value(&builder, foe_entry(self, raid, add));
	}
	raid_materialize(self, raid, g_variant_builder_end(&builder));
	text = g_strdup_printf(phase == 2 ? "%s calls for aid!" : "%s rages!",
	                       boss != NULL ? boss->name : raid->name);
	notice_room(self, raid, LF_RAID_NOTICE_PHASE, text);
	snapshot = snapshot_raid(self, raid);
	g_signal_emit(self, signals[SIGNAL_PHASE], 0, snapshot, phase);
}

/* nobody left: the boss heals, its company leaves, the contributors are forgotten */
static void
raid_reset(
	LfServerRaids *self,
	Raid          *raid,
	gboolean       in_room
){
	RaidFoe *boss;

	boss = raid_boss_of(raid);
	if (in_room) {
		raid_drop_foes(self, raid, TRUE);
		if (boss != NULL)
			lf_server_world_heal_foe(self->world, raid->site->room, boss->id);
	} else {
		/* the room slept: its foes are gone with it; the company too */
		guint i;

		for (i = raid->foes->len; i > 0; i--) {
			RaidFoe *foe;

			foe = (RaidFoe *)g_ptr_array_index(raid->foes, i - 1);
			if (foe->role == ROLE_ADD)
				g_ptr_array_remove(raid->foes, foe);
		}
	}
	lrg_mmo_tag_board_clear(self->board, raid->id);
	raid->phase = 1;
	raid->size = 1;
	raid->engaged = FALSE;
	raid->alone_since_us = 0;
	if (in_room)
		raid_rescale(self, raid);
}

/* the player's life: in the room, in range of the raid's site, alive */
static gboolean
fighting(
	LfServerRaids *self,
	Raid          *raid,
	const gchar   *account
){
	LfServerVitals vitals;
	gdouble at[3];

	if (!lf_server_get_player_position(self->server, account, at))
		return FALSE;
	if (!lf_server_world_get_vitals(self->world, account, &vitals) || vitals.dead)
		return FALSE;
	return distance(at, raid->site->pos) <= lf_server_config_get_raids_tag_range(config(self));
}

static void
raid_update(
	LfServerRaids *self,
	Raid          *raid,
	gdouble        step
){
	g_autoptr(GPtrArray) players = NULL;
	LfServerFoeView view;
	RaidFoe *boss;
	gint64 now;
	guint in_range;
	guint i;

	now = lf_server_world_now_us(self->world);
	boss = raid_boss_of(raid);

	/* the room slept (nobody was there): its foes are gone and the raid starts over */
	if (raid->standing && !lf_server_world_is_room_run(self->world, raid->site->room)) {
		raid->standing = FALSE;
		if (raid->engaged || raid->phase > 1)
			raid_reset(self, raid, FALSE);
	} else if (!raid->standing && lf_server_world_is_room_run(self->world, raid->site->room)) {
		raid->standing = TRUE;
	}

	/* corpses go: a foe of the raid that fell is taken out of the room and the list */
	for (i = raid->foes->len; i > 0; i--) {
		RaidFoe *foe;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i - 1);
		if (!foe->alive && foe->role != ROLE_BOSS)
			raid_drop_foe(self, raid, foe);
	}

	/* limits */
	if (raid->kind == LF_RAID_KIND_GATE && world_seconds(self) >= raid->ends) {
		raid_finish(self, raid, FALSE);
		return;
	}
	if (raid->kind == LF_RAID_KIND_TOWN && raid->limit_us > 0 && now >= raid->limit_us) {
		raid_finish(self, raid, FALSE);
		return;
	}

	/* who fights: in the room, in range, alive: tagged, counted, scaled for */
	in_range = 0;
	players = lf_server_list_room_players(self->server, raid->site->room);
	for (i = 0; i < players->len; i++) {
		const gchar *account;

		account = (const gchar *)g_ptr_array_index(players, i);
		if (!fighting(self, raid, account))
			continue;
		in_range++;
		if (lrg_mmo_tag_board_add_presence(self->board, raid->id, account, step) && is_person(account)) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("You join the fight against %s.", raid->name);
			notice_account(self, account, raid, LF_RAID_NOTICE_TAGGED, text);
		}
	}
	if (in_range > 0) {
		raid->alone_since_us = 0;
		raid->engaged = TRUE;
		in_range = MIN(in_range, (guint)LF_SERVER_RAIDS_MAX_SIZE);
		if (in_range > raid->size) {
			raid->size = in_range;
			raid_rescale(self, raid);
		}
	} else if (raid->engaged) {
		/* the leash: nobody near for a while, the raid heals and resets */
		if (raid->alone_since_us == 0)
			raid->alone_since_us = now;
		else if (now - raid->alone_since_us >=
		         (gint64)lf_server_config_get_raids_reset_seconds(config(self)) * G_USEC_PER_SEC) {
			if (raid->standing)
				raid_reset(self, raid, TRUE);
			else
				raid_reset(self, raid, FALSE);
			return;
		}
	}

	/* the boss's phase follows its health */
	if (boss != NULL && boss->alive && raid->standing &&
	    lf_server_world_find_foe(self->world, raid->site->room, boss->id, &view) && view.alive) {
		guint phase;

		phase = lf_world_bosses_phase_for((gint)view.health, (gint)view.max_health);
		if (phase > raid->phase)
			raid_enter_phase(self, raid, phase);
	}

	/* waves */
	if (raid->kind == LF_RAID_KIND_GATE && raid->wave < raid->waves && boss != NULL && boss->alive &&
	    raid->standing && now >= raid->next_wave_us) {
		raid->next_wave_us = now + (gint64)lf_server_config_get_raids_gate_wave_seconds(config(self)) *
		                           G_USEC_PER_SEC;
		raid_send_wave(self, raid);
	}
	if (raid->kind == LF_RAID_KIND_TOWN && raid_alive(raid, ROLE_WAVE) == 0 && !raid->captain) {
		if (raid->wave < raid->waves) {
			raid_send_wave(self, raid);
		} else {
			g_autofree gchar *name = NULL;
			g_autofree gchar *text = NULL;
			RaidFoe *captain;
			GVariantBuilder builder;

			/* the last wave is down: the captain comes out */
			raid->captain = TRUE;
			name = lf_world_bosses_make_name(seed_of(self), 1000 + (gint)(hash_text(raid->site->town) % 1000),
			                                 raid->id);
			captain = raid_add_foe(raid, ROLE_BOSS, name,
			                       lf_world_bosses_pick_mobile(seed_of(self), 2000, raid->id, 1), 0, 1);
			g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
			if (captain != NULL)
				g_variant_builder_add_value(&builder, foe_entry(self, raid, captain));
			raid_materialize(self, raid, g_variant_builder_end(&builder));
			text = g_strdup_printf("%s leads the raiders in person!", name);
			notice_room(self, raid, LF_RAID_NOTICE_WAVE, text);
		}
	}
}

/* ------------------------------------------------------------------ */
/* The world's signals                                                */

static void
on_foe_hurt(
	LfServerWorld *world,
	const gchar   *room,
	guint          id,
	const gchar   *account,
	guint          damage,
	guint          health,
	gpointer       user_data
){
	LfServerRaids *self;
	Raid *raid;

	(void)world;
	(void)health;
	self = LF_SERVER_RAIDS(user_data);
	raid = raid_find(self, raid_id_of_foe(id));
	if (raid == NULL || g_strcmp0(raid->site->room, room) != 0)
		return;
	/* everyone who hurts a raid's foe tags the raid */
	if (lrg_mmo_tag_board_tag(self->board, raid->id, account, (gdouble)damage) && is_person(account)) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("You join the fight against %s.", raid->name);
		notice_account(self, account, raid, LF_RAID_NOTICE_TAGGED, text);
	}
	raid->engaged = TRUE;
	raid->alone_since_us = 0;
}

static void
on_foe_died(
	LfServerWorld *world,
	const gchar   *room,
	guint          id,
	const gchar   *killer,
	gpointer       user_data
){
	LfServerRaids *self;
	Raid *raid;
	guint i;

	(void)world;
	(void)killer;
	self = LF_SERVER_RAIDS(user_data);
	raid = raid_find(self, raid_id_of_foe(id));
	if (raid == NULL || g_strcmp0(raid->site->room, room) != 0)
		return;
	for (i = 0; i < raid->foes->len; i++) {
		RaidFoe *foe;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i);
		if (foe->id != id)
			continue;
		foe->alive = FALSE;
		if (foe->role == ROLE_BOSS)
			raid_finish(self, raid, TRUE);
		return;
	}
}

/* the foes of the raids a room opens with */
static GVariant *
provide_foes(
	const gchar *room,
	gpointer     user_data
){
	LfServerRaids *self;
	GVariantBuilder builder;
	gboolean any;
	guint i;

	self = LF_SERVER_RAIDS(user_data);
	any = FALSE;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->raids->len; i++) {
		Raid *raid;
		guint j;

		raid = (Raid *)g_ptr_array_index(self->raids, i);
		if (g_strcmp0(raid->site->room, room) != 0)
			continue;
		for (j = 0; j < raid->foes->len; j++) {
			RaidFoe *foe;

			foe = (RaidFoe *)g_ptr_array_index(raid->foes, j);
			if (foe->alive) {
				g_variant_builder_add_value(&builder, foe_entry(self, raid, foe));
				any = TRUE;
			}
		}
	}
	if (!any) {
		g_variant_builder_clear(&builder);
		return NULL;
	}
	return g_variant_builder_end(&builder);
}

static gboolean
town_busy(
	LfServerRaids *self,
	const gchar   *town
){
	guint i;

	for (i = 0; i < self->raids->len; i++) {
		Raid *raid;

		raid = (Raid *)g_ptr_array_index(self->raids, i);
		if (raid->kind != LF_RAID_KIND_WORLD_BOSS && g_strcmp0(raid->site->town, town) == 0)
			return TRUE;
	}
	return FALSE;
}

static gboolean
kind_active(
	LfServerRaids *self,
	LfRaidKind     kind
){
	guint i;

	for (i = 0; i < self->raids->len; i++)
		if (((Raid *)g_ptr_array_index(self->raids, i))->kind == kind)
			return TRUE;
	return FALSE;
}

/* the sites of towns that no raid stands at */
static Site *
pick_town_site(
	LfServerRaids *self,
	guint64        roll
){
	g_autoptr(GPtrArray) free_sites = NULL;
	guint i;

	free_sites = g_ptr_array_new();
	for (i = 0; i < self->sites->len; i++) {
		Site *site;

		site = (Site *)g_ptr_array_index(self->sites, i);
		if (site->kind == LF_RAID_SITE_TOWN && !town_busy(self, site->town))
			g_ptr_array_add(free_sites, site);
	}
	if (free_sites->len == 0)
		return NULL;
	return (Site *)g_ptr_array_index(free_sites, roll % free_sites->len);
}

/* a window of the realm clock came: a gate may open, a town may be raided */
static void
on_event_due(
	LfServerWorld *world,
	const gchar   *name,
	guint64        occurrence,
	gpointer       user_data
){
	LfServerRaids *self;
	LfRaidKind kind;
	guint chance;
	guint64 roll;
	Site *site;

	(void)world;
	self = LF_SERVER_RAIDS(user_data);
	if (!lf_server_raids_is_enabled(self))
		return;
	if (g_strcmp0(name, LF_SERVER_RAIDS_GATE_EVENT) == 0) {
		kind = LF_RAID_KIND_GATE;
		chance = lf_server_config_get_raids_gate_chance(config(self));
	} else if (g_strcmp0(name, LF_SERVER_RAIDS_TOWN_EVENT) == 0) {
		kind = LF_RAID_KIND_TOWN;
		chance = lf_server_config_get_raids_town_chance(config(self));
	} else {
		return;
	}
	/* the same realm and window draw the same: the realm's name and the window decide */
	roll = mix(seed_of(self), occurrence, (guint64)kind, 5);
	if ((roll >> 20) % 1000 >= chance)
		return;
	/* one gate at a time, one town raid at a time */
	if (kind_active(self, kind))
		return;
	site = pick_town_site(self, roll >> 40);
	if (site == NULL)
		return;
	if (kind == LF_RAID_KIND_GATE)
		start_gate(self, site);
	else
		start_town(self, site);
}

/* ------------------------------------------------------------------ */
/* Sites                                                              */

/* a name of a site or region: 1 .. 48 bytes of printable UTF-8 without the separators */
static gboolean
name_ok(const gchar *name)
{
	gsize i;

	if (name == NULL || name[0] == '\0' || strlen(name) > NAME_LIMIT || !g_utf8_validate(name, -1, NULL))
		return FALSE;
	for (i = 0; name[i] != '\0'; i++)
		if ((guint8)name[i] < 0x20 || name[i] == '|' || name[i] == ';' || name[i] == 0x7f)
			return FALSE;
	return TRUE;
}

static gboolean
coord_ok(gdouble value)
{
	return isfinite(value) && fabs(value) <= COORD_LIMIT;
}

static gboolean
site_check(
	LfRaidSiteKind   kind,
	gint             region,
	const gchar     *region_name,
	const gchar     *town,
	const gchar     *room,
	gdouble          x,
	gdouble          y,
	gdouble          z,
	guint            level,
	GError         **error
){
	if (kind == LF_RAID_SITE_BOSS && (region < 0 || region > 255 || !name_ok(region_name))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "raid site: a boss site needs a region of 0 .. 255 and a name of 1 .. %d bytes",
		            NAME_LIMIT);
		return FALSE;
	}
	if (!name_ok(town)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "raid site: a town name of 1 .. %d bytes without | or ;", NAME_LIMIT);
		return FALSE;
	}
	if (!lf_online_room_key_parse(room, NULL, NULL, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "raid site: \"%s\" is not a room key",
		            room != NULL ? room : "");
		return FALSE;
	}
	if (!coord_ok(x) || !coord_ok(y) || !coord_ok(z)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "raid site: a position is not finite");
		return FALSE;
	}
	if (level < 1 || level > 100) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "raid site: the level is 1 .. 100");
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_server_raids_add_site(
	LfServerRaids   *self,
	LfRaidSiteKind   kind,
	gint             region,
	const gchar     *region_name,
	const gchar     *town,
	const gchar     *room,
	gdouble          x,
	gdouble          y,
	gdouble          z,
	guint            level,
	GError         **error
){
	Site *site;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!site_check(kind, region, region_name, town, room, x, y, z, level, error))
		return FALSE;
	if (self->sites->len >= LF_SERVER_RAIDS_MAX_SITES) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "raid site: the realm has %d sites already",
		            LF_SERVER_RAIDS_MAX_SITES);
		return FALSE;
	}
	for (i = 0; i < self->sites->len; i++) {
		Site *other;

		other = (Site *)g_ptr_array_index(self->sites, i);
		if (other->kind != kind)
			continue;
		if ((kind == LF_RAID_SITE_BOSS && other->region == region) ||
		    (kind == LF_RAID_SITE_TOWN && g_strcmp0(other->town, town) == 0)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "raid site: the %s \"%s\" has a site already",
			            kind == LF_RAID_SITE_BOSS ? "region" : "town",
			            kind == LF_RAID_SITE_BOSS ? other->region_name : other->town);
			return FALSE;
		}
	}
	site = g_new0(Site, 1);
	site->kind = kind;
	site->region = kind == LF_RAID_SITE_BOSS ? region : -1;
	site->region_name = g_strdup(kind == LF_RAID_SITE_BOSS ? region_name : "");
	site->town = g_strdup(town);
	site->room = g_strdup(room);
	site->pos[0] = x;
	site->pos[1] = y;
	site->pos[2] = z;
	site->level = level;
	g_ptr_array_add(self->sites, site);
	if (kind == LF_RAID_SITE_BOSS) {
		Region *record;
		SavedRegion *saved;

		record = g_new0(Region, 1);
		record->site = site;
		record->state = LF_RAID_STATE_WAITING;
		saved = (SavedRegion *)g_hash_table_lookup(self->saved, GINT_TO_POINTER(region));
		if (saved != NULL) {
			/* the stored timer of a realm that was running */
			record->cycle = saved->cycle;
			record->defeats = saved->defeats;
			record->state = saved->state;
			record->next_spawn = saved->next_spawn;
			g_hash_table_remove(self->saved, GINT_TO_POINTER(region));
		} else {
			/* a new region: its first boss stirs after a share of the interval, at most a quarter */
			record->next_spawn = world_seconds(self) + 60u +
			                     mix(seed_of(self), (guint64)region, 0, 11) %
			                     ((guint64)lf_server_config_get_raids_boss_interval_hours(config(self)) * 900u + 1u);
		}
		g_hash_table_replace(self->regions, GINT_TO_POINTER(region), record);
		self->dirty = TRUE;
	}
	return TRUE;
}

guint
lf_server_raids_get_site_count(LfServerRaids *self)
{
	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), 0);

	return self->sites->len;
}

static gboolean
parse_number(
	const gchar *text,
	gdouble     *out
){
	gchar *end;

	*out = g_ascii_strtod(text, &end);
	return text[0] != '\0' && *end == '\0' && isfinite(*out);
}

/*
 * Reads raids-sites: entries separated by semicolons, fields by bars:
 *   boss|REGION|Region name|Town|ROOM|X|Y|Z|LEVEL
 *   town|Town|ROOM|X|Y|Z|LEVEL
 * Each entry is added to @self when given (the whole text is checked
 * before the first is added: a bad entry adds nothing), else only checked.
 */
static gboolean
parse_sites(
	LfServerRaids  *self,
	const gchar    *text,
	GError        **error
){
	g_auto(GStrv) entries = NULL;
	g_autoptr(GPtrArray) parsed = NULL;
	guint i;

	if (text == NULL || text[0] == '\0')
		return TRUE;
	parsed = g_ptr_array_new_with_free_func(g_free);
	entries = g_strsplit(text, ";", -1);
	for (i = 0; entries[i] != NULL; i++) {
		g_auto(GStrv) f = NULL;
		g_autoptr(GError) local = NULL;
		LfRaidSiteKind kind;
		gdouble num[5];
		const gchar *region_name;
		const gchar *town;
		const gchar *room;
		guint n;
		guint p;
		guint first;

		g_strstrip(entries[i]);
		if (entries[i][0] == '\0')
			continue;
		f = g_strsplit(entries[i], "|", -1);
		n = g_strv_length(f);
		for (p = 0; p < n; p++)
			g_strstrip(f[p]);
		if (g_strcmp0(f[0], "boss") == 0 && n == 9) {
			kind = LF_RAID_SITE_BOSS;
			region_name = f[2];
			town = f[3];
			room = f[4];
			first = 5;
			if (!parse_number(f[1], &num[4]))
				goto bad;
		} else if (g_strcmp0(f[0], "town") == 0 && n == 7) {
			kind = LF_RAID_SITE_TOWN;
			region_name = "";
			town = f[1];
			room = f[2];
			first = 3;
			num[4] = -1.0;
		} else {
			goto bad;
		}
		if (!parse_number(f[first], &num[0]) || !parse_number(f[first + 1], &num[1]) ||
		    !parse_number(f[first + 2], &num[2]) || !parse_number(f[first + 3], &num[3]))
			goto bad;
		if (num[3] < 1.0 || num[3] > 100.0 || num[3] != floor(num[3]) || (kind == LF_RAID_SITE_BOSS &&
		    (num[4] < 0.0 || num[4] > 255.0 || num[4] != floor(num[4]))))
			goto bad;
		if (!site_check(kind, (gint)num[4], region_name, town, room, num[0], num[1], num[2],
		                (guint)num[3], &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "raids-sites: \"%s\": %s", entries[i],
			            local->message);
			return FALSE;
		}
		g_ptr_array_add(parsed, g_strdup(entries[i]));
		continue;
bad:
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "raids-sites: \"%s\" is not boss|REGION|Region name|Town|ROOM|X|Y|Z|LEVEL or "
		            "town|Town|ROOM|X|Y|Z|LEVEL", entries[i]);
		return FALSE;
	}
	if (self == NULL)
		return TRUE;
	/* every entry is good: add them (a taken region or town is the administrator's error) */
	for (i = 0; i < parsed->len; i++) {
		g_auto(GStrv) f = NULL;
		g_autoptr(GError) local = NULL;
		gdouble num[5];
		gboolean ok;

		f = g_strsplit((const gchar *)g_ptr_array_index(parsed, i), "|", -1);
		if (g_strcmp0(f[0], "boss") == 0) {
			parse_number(f[1], &num[4]);
			parse_number(f[5], &num[0]);
			parse_number(f[6], &num[1]);
			parse_number(f[7], &num[2]);
			parse_number(f[8], &num[3]);
			ok = lf_server_raids_add_site(self, LF_RAID_SITE_BOSS, (gint)num[4], g_strstrip(f[2]),
			                              g_strstrip(f[3]), g_strstrip(f[4]), num[0], num[1], num[2],
			                              (guint)num[3], &local);
		} else {
			parse_number(f[3], &num[0]);
			parse_number(f[4], &num[1]);
			parse_number(f[5], &num[2]);
			parse_number(f[6], &num[3]);
			ok = lf_server_raids_add_site(self, LF_RAID_SITE_TOWN, -1, "", g_strstrip(f[1]),
			                              g_strstrip(f[2]), num[0], num[1], num[2], (guint)num[3], &local);
		}
		if (!ok) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "raids-sites: %s", local->message);
			return FALSE;
		}
	}
	return TRUE;
}

gboolean
lf_server_raids_check_sites(
	const gchar  *text,
	GError      **error
){
	return parse_sites(NULL, text, error);
}

gboolean
lf_server_raids_add_sites(
	LfServerRaids  *self,
	const gchar    *text,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), FALSE);

	return parse_sites(self, text, error);
}

/* ------------------------------------------------------------------ */
/* Starting raids by hand                                             */

static Region *
region_for(
	LfServerRaids *self,
	gint           region
){
	return (Region *)g_hash_table_lookup(self->regions, GINT_TO_POINTER(region));
}

static Site *
town_site(
	LfServerRaids *self,
	const gchar   *town
){
	guint i;

	for (i = 0; town != NULL && i < self->sites->len; i++) {
		Site *site;

		site = (Site *)g_ptr_array_index(self->sites, i);
		if (site->kind == LF_RAID_SITE_TOWN && g_strcmp0(site->town, town) == 0)
			return site;
	}
	return NULL;
}

LfRaid *
lf_server_raids_stir_boss(
	LfServerRaids  *self,
	gint            region,
	GError        **error
){
	Region *record;
	Raid *raid;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), NULL);

	record = region_for(self, region);
	if (record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no boss site for region %d", region);
		return NULL;
	}
	if (record->state == LF_RAID_STATE_ACTIVE) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the boss of %s stands already",
		            record->site->region_name);
		return NULL;
	}
	raid = start_boss(self, record);
	return snapshot_raid(self, raid);
}

LfRaid *
lf_server_raids_open_gate(
	LfServerRaids  *self,
	const gchar    *town,
	GError        **error
){
	Site *site;
	Raid *raid;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), NULL);

	site = town_site(self, town);
	if (site == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no town site for \"%s\"",
		            town != NULL ? town : "");
		return NULL;
	}
	if (town_busy(self, town)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a raid stands at %s already", town);
		return NULL;
	}
	raid = start_gate(self, site);
	return snapshot_raid(self, raid);
}

LfRaid *
lf_server_raids_start_town_raid(
	LfServerRaids  *self,
	const gchar    *town,
	GError        **error
){
	Site *site;
	Raid *raid;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), NULL);

	site = town_site(self, town);
	if (site == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no town site for \"%s\"",
		            town != NULL ? town : "");
		return NULL;
	}
	if (town_busy(self, town)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a raid stands at %s already", town);
		return NULL;
	}
	raid = start_town(self, site);
	return snapshot_raid(self, raid);
}

/* ------------------------------------------------------------------ */
/* Queries                                                            */

gboolean
lf_server_raids_is_enabled(LfServerRaids *self)
{
	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), FALSE);

	return lf_server_config_get_raids_enabled(config(self));
}

static gint
compare_regions(
	gconstpointer a,
	gconstpointer b
){
	return (*(Region * const *)a)->site->region - (*(Region * const *)b)->site->region;
}

GPtrArray *
lf_server_raids_list(LfServerRaids *self)
{
	g_autoptr(GPtrArray) regions = NULL;
	GPtrArray *out;
	GHashTableIter iter;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_raid_unref);
	for (i = 0; i < self->raids->len; i++)
		g_ptr_array_add(out, snapshot_raid(self, (Raid *)g_ptr_array_index(self->raids, i)));
	regions = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->regions);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		/* a waiting boss, or one the realm owes that has not stood yet (a restart) */
		if (((Region *)value)->state == LF_RAID_STATE_WAITING || ((Region *)value)->raid_id == 0)
			g_ptr_array_add(regions, value);
	g_ptr_array_sort(regions, compare_regions);
	for (i = 0; i < regions->len; i++)
		g_ptr_array_add(out, snapshot_waiting((Region *)g_ptr_array_index(regions, i)));
	return out;
}

LfRaid *
lf_server_raids_get(
	LfServerRaids *self,
	guint          id
){
	Raid *raid;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), NULL);

	raid = raid_find(self, id);
	return raid != NULL ? snapshot_raid(self, raid) : NULL;
}

LfRaid *
lf_server_raids_get_boss(
	LfServerRaids *self,
	gint           region
){
	Region *record;
	Raid *raid;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), NULL);

	record = region_for(self, region);
	if (record == NULL)
		return NULL;
	raid = record->state == LF_RAID_STATE_ACTIVE ? raid_find(self, record->raid_id) : NULL;
	return raid != NULL ? snapshot_raid(self, raid) : snapshot_waiting(record);
}

guint64
lf_server_raids_get_boss_entity(
	LfServerRaids *self,
	guint          id
){
	Raid *raid;
	RaidFoe *boss;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), 0);

	raid = raid_find(self, id);
	boss = raid != NULL ? raid_boss_of(raid) : NULL;
	if (boss == NULL || !boss->alive)
		return 0;
	return lf_server_world_get_entity_id(self->world, raid->site->room, boss->id);
}

guint
lf_server_raids_get_foe_count(
	LfServerRaids *self,
	guint          id
){
	Raid *raid;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), 0);

	raid = raid_find(self, id);
	n = 0;
	for (i = 0; raid != NULL && i < raid->foes->len; i++)
		if (((RaidFoe *)g_ptr_array_index(raid->foes, i))->alive)
			n++;
	return n;
}

gint64
lf_server_raids_get_lockout_until(
	LfServerRaids *self,
	const gchar   *account,
	LfRaidKind     kind,
	gint           region
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), 0);
	g_return_val_if_fail(account != NULL, 0);

	key = lf_server_raids_lockout_key(kind, region);
	if (key[0] == '\0')
		return 0;
	return lrg_mmo_lockout_get_reset(self->lockout, account, key,
	                                 lf_server_world_unix_now(self->world));
}

gboolean
lf_server_raids_has_mount(
	LfServerRaids *self,
	const gchar   *account,
	gint           region
){
	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), FALSE);
	g_return_val_if_fail(account != NULL, FALSE);

	return mount_key_has(self, account, region);
}

guint
lf_server_raids_get_count(
	LfServerRaids *self,
	LfRaidKind     kind,
	LfRaidState    state
){
	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), 0);
	g_return_val_if_fail((guint)kind < 3, 0);

	if (state == LF_RAID_STATE_WON)
		return self->won[kind];
	if (state == LF_RAID_STATE_FAILED)
		return self->failed[kind];
	return 0;
}

void
lf_server_raids_set_loot_func(
	LfServerRaids         *self,
	LfServerRaidLootFunc   func,
	gpointer               user_data,
	GDestroyNotify         destroy
){
	g_return_if_fail(LF_IS_SERVER_RAIDS(self));

	if (self->loot_destroy != NULL)
		self->loot_destroy(self->loot_data);
	self->loot_func = func;
	self->loot_data = user_data;
	self->loot_destroy = destroy;
}

/* one weapon or armour piece of the realm's templates, rarer for the harder raids */
static GVariant *
templates_loot(
	LfRaid      *raid,
	const gchar *account,
	gpointer     user_data
){
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *self;
	GVariantBuilder builder;
	LfItemGroup group;
	guint count;
	guint64 roll;
	const gchar *name;

	self = LF_SERVER_RAIDS(user_data);
	if (self->templates == NULL)
		return NULL;
	roll = mix(raid->id, hash_text(account), (guint64)lf_server_world_unix_now(self->world), 3);
	group = (roll & 1) != 0 ? LF_ITEM_GROUP_WEAPONS : LF_ITEM_GROUP_ARMOR;
	count = lf_item_template_table_get_group_count(self->templates, group);
	if (count == 0)
		return NULL;
	item = lf_item_new(self->templates, group, (gint)((roll >> 8) % count), &error);
	if (item == NULL)
		return NULL;
	lf_item_set_tier(item, raid->kind == LF_RAID_KIND_GATE ? LF_ITEM_TIER_UNCOMMON : LF_ITEM_TIER_RARE);
	state = g_variant_ref_sink(lf_item_save_state(item));
	normal = g_variant_get_normal_form(state);
	name = lf_item_get_name(item);
	if (name == NULL || name[0] == '\0' || strlen(name) > 64 ||
	    g_variant_get_size(normal) > LF_PARTY_ITEM_STATE_LIMIT)
		return NULL;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&builder, "(syu@ay)", name, (guint8)lf_item_get_tier(item),
	                      (guint32)MAX(lf_item_get_value(item), 0),
	                      g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, g_variant_get_data(normal),
	                                              g_variant_get_size(normal), TRUE,
	                                              (GDestroyNotify)g_variant_unref,
	                                              g_variant_ref(normal)));
	return g_variant_builder_end(&builder);
}

void
lf_server_raids_use_item_templates(
	LfServerRaids        *self,
	LfItemTemplateTable  *templates
){
	g_return_if_fail(LF_IS_SERVER_RAIDS(self));

	self->templates = templates;
	if (templates != NULL)
		lf_server_raids_set_loot_func(self, templates_loot, self, NULL);
	else
		lf_server_raids_set_loot_func(self, NULL, NULL, NULL);
}

/* ------------------------------------------------------------------ */
/* The tick                                                           */

/* the windows of gates and town raids on the realm clock */
static void
start_schedules(LfServerRaids *self)
{
	lf_server_world_schedule(self->world, LF_SERVER_RAIDS_GATE_EVENT,
	                         (guint64)lf_server_config_get_raids_gate_interval_hours(config(self)) * 3600u,
	                         0, FALSE);
	lf_server_world_schedule(self->world, LF_SERVER_RAIDS_TOWN_EVENT,
	                         (guint64)lf_server_config_get_raids_town_interval_hours(config(self)) * 3600u,
	                         0, FALSE);
}

void
lf_server_raids_tick(
	LfServerRaids *self,
	gdouble        step
){
	g_autoptr(GPtrArray) copy = NULL;
	GHashTableIter iter;
	gpointer value;
	guint64 seconds;
	guint i;

	g_return_if_fail(LF_IS_SERVER_RAIDS(self));

	if (!lf_server_raids_is_enabled(self))
		return;
	self->accumulated += step;
	if (self->accumulated < TICK_PERIOD)
		return;
	step = self->accumulated;
	self->accumulated = 0.0;
	if (!self->started) {
		self->started = TRUE;
		start_schedules(self);
	}

	/* bosses whose timers are up, and bosses a restarted realm still owes */
	seconds = world_seconds(self);
	g_hash_table_iter_init(&iter, self->regions);
	copy = g_ptr_array_new();
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(copy, value);
	g_ptr_array_sort(copy, compare_regions);
	for (i = 0; i < copy->len; i++) {
		Region *region;

		region = (Region *)g_ptr_array_index(copy, i);
		if ((region->state == LF_RAID_STATE_WAITING && seconds >= region->next_spawn) ||
		    (region->state == LF_RAID_STATE_ACTIVE && region->raid_id == 0))
			start_boss(self, region);
	}

	/* the raids: who fights, phases, waves, limits (a raid may end while we go) */
	g_ptr_array_set_size(copy, 0);
	for (i = 0; i < self->raids->len; i++)
		g_ptr_array_add(copy, g_ptr_array_index(self->raids, i));
	for (i = 0; i < copy->len; i++)
		if (raid_find(self, ((Raid *)g_ptr_array_index(copy, i))->id) == g_ptr_array_index(copy, i))
			raid_update(self, (Raid *)g_ptr_array_index(copy, i), step);
}

void
lf_server_raids_clear(LfServerRaids *self)
{
	g_return_if_fail(LF_IS_SERVER_RAIDS(self));

	while (self->raids->len > 0) {
		Raid *raid;

		raid = (Raid *)g_ptr_array_index(self->raids, 0);
		raid_end(self, raid);
	}
}

/* ------------------------------------------------------------------ */
/* /raid                                                              */

static const gchar *
state_text(LfRaid *raid)
{
	return raid->state == LF_RAID_STATE_WAITING ? "waits" : "stands";
}

static void
answer_list(
	LfServerRaids *self,
	const gchar   *account
){
	g_autoptr(GPtrArray) raids = NULL;
	guint64 now;
	guint i;

	raids = lf_server_raids_list(self);
	now = world_seconds(self);
	if (raids->len == 0)
		notice_account(self, account, NULL, LF_RAID_NOTICE_LIST, "The realm has no raids.");
	for (i = 0; i < raids->len; i++) {
		g_autofree gchar *line = NULL;
		LfRaid *raid;

		raid = (LfRaid *)g_ptr_array_index(raids, i);
		if (raid->state == LF_RAID_STATE_WAITING) {
			guint64 hours;

			hours = raid->next_spawn > now ? (raid->next_spawn - now + 3599u) / 3600u : 0u;
			line = g_strdup_printf("%s: the next boss stirs in about %" G_GUINT64_FORMAT
			                       " game hours (killed %u times).", raid->region_name, hours,
			                       raid->defeats);
		} else {
			line = g_strdup_printf("%s (%s, level %u, %s): %s at %s, %s; %u fighting, %u%%.",
			                       raid->name, kind_label(raid->kind), raid->level, state_text(raid),
			                       raid->kind == LF_RAID_KIND_GATE ? "wave" : "phase",
			                       raid->town, raid->room, raid->participants, raid->health_percent);
		}
		notice_account(self, account, raid->id != 0 ? raid_find(self, raid->id) : NULL,
		               LF_RAID_NOTICE_LIST, line);
	}
}

static void
answer_status(
	LfServerRaids *self,
	const gchar   *account
){
	const gchar *room;
	guint i;

	room = lf_server_get_player_room(self->server, account);
	for (i = 0; room != NULL && i < self->raids->len; i++) {
		g_autofree gchar *line = NULL;
		g_autoptr(LfRaid) snapshot = NULL;
		Raid *raid;

		raid = (Raid *)g_ptr_array_index(self->raids, i);
		if (g_strcmp0(raid->site->room, room) != 0)
			continue;
		snapshot = snapshot_raid(self, raid);
		if (raid->waves > 0)
			line = g_strdup_printf("%s: phase %u, %u fighting, the boss at %u%%, wave %u of %u.",
			                       raid->name, snapshot->phase, snapshot->participants,
			                       snapshot->health_percent, raid->wave, raid->waves);
		else
			line = g_strdup_printf("%s: phase %u, %u fighting, the boss at %u%%.", raid->name,
			                       snapshot->phase, snapshot->participants, snapshot->health_percent);
		notice_account(self, account, raid, LF_RAID_NOTICE_STATUS, line);
		return;
	}
	notice_account(self, account, NULL, LF_RAID_NOTICE_STATUS, "You are not at a raid.");
}

static void
answer_lockouts(
	LfServerRaids *self,
	const gchar   *account
){
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	const gchar *key;
	gint64 reset;
	gint64 now;
	guint n;

	now = lf_server_world_unix_now(self->world);
	list = lrg_mmo_lockout_list(self->lockout, account, now);
	n = 0;
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "(&sx)", &key, &reset)) {
		g_autofree gchar *until = NULL;
		g_autofree gchar *line = NULL;

		until = format_time(reset);
		line = g_strdup_printf("Locked out of %s until %s.", key, until);
		notice_account(self, account, NULL, LF_RAID_NOTICE_LIST, line);
		n++;
	}
	if (n == 0)
		notice_account(self, account, NULL, LF_RAID_NOTICE_LIST, "You are not locked out of any raid.");
}

gboolean
lf_server_raids_handle(
	LfServerRaids *self,
	const gchar   *account,
	guint          opcode,
	GVariant      *payload
){
	guint8 action;
	guint64 target;
	const gchar *text;
	guint32 number;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), FALSE);

	if (opcode != LF_ONLINE_OPCODE_WORLD_ACTION || !lf_server_raids_is_enabled(self))
		return FALSE;
	g_variant_get(payload, "(yt&su)", &action, &target, &text, &number);
	if (action != LF_WORLD_ACTION_RAID)
		return FALSE;
	(void)target;
	(void)number;
	if (g_strcmp0(text, "list") == 0 || text[0] == '\0')
		answer_list(self, account);
	else if (g_strcmp0(text, "status") == 0)
		answer_status(self, account);
	else if (g_strcmp0(text, "lockouts") == 0)
		answer_lockouts(self, account);
	else
		lf_server_world_notify(self->world, account, LF_WORLD_EVENT_REFUSED, 0, "",
		                       "raid: list, status or lockouts", 0);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Saving                                                             */

static gint
compare_keys(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

GVariant *
lf_server_raids_save_state(LfServerRaids *self)
{
	GVariantBuilder regions;
	GVariantBuilder mounts;
	GVariantBuilder won;
	GVariantBuilder failed;
	GVariantDict dict;
	g_autoptr(GPtrArray) sorted = NULL;
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter iter;
	gpointer value;
	gpointer key;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), NULL);

	sorted = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->regions);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(sorted, value);
	g_ptr_array_sort(sorted, compare_regions);
	g_variant_builder_init(&regions, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < sorted->len; i++) {
		Region *region;
		GVariantDict one;

		region = (Region *)g_ptr_array_index(sorted, i);
		g_variant_dict_init(&one, NULL);
		g_variant_dict_insert(&one, "region", "i", (gint32)region->site->region);
		g_variant_dict_insert(&one, "cycle", "u", region->cycle);
		g_variant_dict_insert(&one, "defeats", "u", region->defeats);
		g_variant_dict_insert(&one, "state", "y", (guint8)region->state);
		g_variant_dict_insert(&one, "next-spawn", "t", region->next_spawn);
		g_variant_builder_add_value(&regions, g_variant_dict_end(&one));
	}
	/* regions of a stored realm whose sites were not added: kept as they were */
	g_hash_table_iter_init(&iter, self->saved);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		SavedRegion *saved;
		GVariantDict one;

		saved = (SavedRegion *)value;
		g_variant_dict_init(&one, NULL);
		g_variant_dict_insert(&one, "region", "i", (gint32)saved->region);
		g_variant_dict_insert(&one, "cycle", "u", saved->cycle);
		g_variant_dict_insert(&one, "defeats", "u", saved->defeats);
		g_variant_dict_insert(&one, "state", "y", (guint8)saved->state);
		g_variant_dict_insert(&one, "next-spawn", "t", saved->next_spawn);
		g_variant_builder_add_value(&regions, g_variant_dict_end(&one));
	}
	keys = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->mounts);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(keys, key);
	g_ptr_array_sort(keys, compare_keys);
	g_variant_builder_init(&mounts, G_VARIANT_TYPE("a(ss)"));
	for (i = 0; i < keys->len; i++) {
		const gchar *joined;
		const gchar *split;
		g_autofree gchar *account = NULL;

		joined = (const gchar *)g_ptr_array_index(keys, i);
		split = strchr(joined, '\x1f');
		account = g_strndup(joined, (gsize)(split - joined));
		g_variant_builder_add(&mounts, "(ss)", account, split + 1);
	}
	g_variant_builder_init(&won, G_VARIANT_TYPE("au"));
	g_variant_builder_init(&failed, G_VARIANT_TYPE("au"));
	for (i = 0; i < 3; i++) {
		g_variant_builder_add(&won, "u", self->won[i]);
		g_variant_builder_add(&failed, "u", self->failed[i]);
	}
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next-id", "u", self->next_id);
	g_variant_dict_insert_value(&dict, "regions", g_variant_builder_end(&regions));
	g_variant_dict_insert_value(&dict, "lockouts", lrg_mmo_lockout_to_variant(self->lockout));
	g_variant_dict_insert_value(&dict, "mounts", g_variant_builder_end(&mounts));
	g_variant_dict_insert_value(&dict, "won", g_variant_builder_end(&won));
	g_variant_dict_insert_value(&dict, "failed", g_variant_builder_end(&failed));
	return g_variant_dict_end(&dict);
}

static gboolean
bad_state(
	GError      **error,
	const gchar  *why
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "raids state: %s", why);
	return FALSE;
}

gboolean
lf_server_raids_restore_state(
	LfServerRaids  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) regions = NULL;
	g_autoptr(GVariant) lockouts = NULL;
	g_autoptr(GVariant) mounts = NULL;
	g_autoptr(GVariant) won = NULL;
	g_autoptr(GVariant) failed = NULL;
	g_autoptr(LrgMmoLockout) probe = NULL;
	g_autoptr(GHashTable) staged_regions = NULL;
	g_autoptr(GHashTable) staged_mounts = NULL;
	GVariantIter iter;
	guint32 next_id;
	guint32 counters[2][3];
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (state == NULL) {
		/* a world record from before the raids: nothing was ever stored */
		lrg_mmo_lockout_clear(self->lockout);
		g_hash_table_remove_all(self->mounts);
		g_hash_table_remove_all(self->saved);
		memset(self->won, 0, sizeof(self->won));
		memset(self->failed, 0, sizeof(self->failed));
		self->next_id = 0;
		return TRUE;
	}
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT))
		return bad_state(error, "not an a{sv}");

	/* --- stage everything first: a bad section changes nothing --- */
	next_id = 0;
	(void)g_variant_lookup(state, "next-id", "u", &next_id);
	if (next_id > RAID_ID_MAX)
		return bad_state(error, "next-id is beyond the raid ids");

	staged_regions = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	regions = g_variant_lookup_value(state, "regions", NULL);
	if (regions != NULL) {
		GVariant *entry;

		if (!g_variant_is_of_type(regions, G_VARIANT_TYPE("aa{sv}")))
			return bad_state(error, "regions are not aa{sv}");
		g_variant_iter_init(&iter, regions);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			SavedRegion *saved;
			gint32 region;
			guint8 st;

			saved = g_new0(SavedRegion, 1);
			if (!g_variant_lookup(owned, "region", "i", &region) || region < 0 || region > 255 ||
			    !g_variant_lookup(owned, "cycle", "u", &saved->cycle) ||
			    !g_variant_lookup(owned, "defeats", "u", &saved->defeats) ||
			    !g_variant_lookup(owned, "state", "y", &st) ||
			    st > (guint8)LF_RAID_STATE_ACTIVE ||
			    !g_variant_lookup(owned, "next-spawn", "t", &saved->next_spawn) ||
			    g_hash_table_contains(staged_regions, GINT_TO_POINTER(region))) {
				g_free(saved);
				return bad_state(error, "a region is malformed or repeated");
			}
			saved->region = region;
			saved->state = (LfRaidState)st;
			g_hash_table_replace(staged_regions, GINT_TO_POINTER(region), saved);
		}
	}

	probe = lrg_mmo_lockout_new(lrg_mmo_lockout_get_schedule(self->lockout),
	                            lrg_mmo_lockout_get_period(self->lockout));
	lockouts = g_variant_lookup_value(state, "lockouts", NULL);
	if (lockouts != NULL) {
		g_autoptr(GError) local = NULL;

		if (!lrg_mmo_lockout_restore(probe, lockouts, &local))
			return bad_state(error, local->message);
	}

	staged_mounts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	mounts = g_variant_lookup_value(state, "mounts", NULL);
	if (mounts != NULL) {
		const gchar *account;
		const gchar *key;
		gchar *end;
		guint64 region;

		if (!g_variant_is_of_type(mounts, G_VARIANT_TYPE("a(ss)")))
			return bad_state(error, "mounts are not a(ss)");
		g_variant_iter_init(&iter, mounts);
		while (g_variant_iter_next(&iter, "(&s&s)", &account, &key)) {
			region = g_ascii_strtoull(key, &end, 10);
			if (account[0] == '\0' || strlen(account) > 128 || strchr(account, '\x1f') != NULL ||
			    key[0] == '\0' || *end != '\0' || region > 255)
				return bad_state(error, "a mount is malformed");
			g_hash_table_add(staged_mounts, g_strdup_printf("%s\x1f%s", account, key));
		}
	}

	memset(counters, 0, sizeof(counters));
	won = g_variant_lookup_value(state, "won", NULL);
	failed = g_variant_lookup_value(state, "failed", NULL);
	for (i = 0; i < 2; i++) {
		GVariant *list;

		list = i == 0 ? won : failed;
		if (list == NULL)
			continue;
		if (!g_variant_is_of_type(list, G_VARIANT_TYPE("au")) || g_variant_n_children(list) != 3)
			return bad_state(error, "the counters are not three numbers");
		{
			guint j;

			for (j = 0; j < 3; j++)
				g_variant_get_child(list, j, "u", &counters[i][j]);
		}
	}

	/* --- apply --- */
	self->next_id = next_id;
	lrg_mmo_lockout_restore(self->lockout, lockouts, NULL);
	g_hash_table_remove_all(self->mounts);
	{
		GHashTableIter it;
		gpointer key;

		g_hash_table_iter_init(&it, staged_mounts);
		while (g_hash_table_iter_next(&it, &key, NULL)) {
			g_hash_table_iter_steal(&it);
			g_hash_table_add(self->mounts, key);
		}
	}
	for (i = 0; i < 3; i++) {
		self->won[i] = counters[0][i];
		self->failed[i] = counters[1][i];
	}
	g_hash_table_remove_all(self->saved);
	{
		GHashTableIter it;
		gpointer key;
		gpointer value;

		g_hash_table_iter_init(&it, staged_regions);
		while (g_hash_table_iter_next(&it, &key, &value)) {
			Region *region;
			SavedRegion *saved;

			saved = (SavedRegion *)value;
			region = region_for(self, saved->region);
			if (region != NULL) {
				region->cycle = saved->cycle;
				region->defeats = saved->defeats;
				region->state = saved->state;
				region->next_spawn = saved->next_spawn;
				region->raid_id = 0;
			} else {
				g_hash_table_iter_steal(&it);
				g_hash_table_replace(self->saved, key, saved);
			}
		}
	}
	return TRUE;
}

static GVariant *
section_provider(gpointer user_data)
{
	return lf_server_raids_save_state(LF_SERVER_RAIDS(user_data));
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_raids_finalize(GObject *object)
{
	LfServerRaids *self;

	self = LF_SERVER_RAIDS(object);
	if (self->world != NULL) {
		g_signal_handler_disconnect(self->world, self->due_id);
		g_signal_handler_disconnect(self->world, self->hurt_id);
		g_signal_handler_disconnect(self->world, self->died_id);
		lf_server_world_remove_foe_provider(self->world, provide_foes, self);
		lf_server_world_remove_section_provider(self->world, LF_SERVER_RAIDS_SECTION);
	}
	if (self->loot_destroy != NULL)
		self->loot_destroy(self->loot_data);
	g_clear_pointer(&self->raids, g_ptr_array_unref);
	g_clear_pointer(&self->regions, g_hash_table_unref);
	g_clear_pointer(&self->saved, g_hash_table_unref);
	g_clear_pointer(&self->mounts, g_hash_table_unref);
	g_clear_pointer(&self->sites, g_ptr_array_unref);
	g_clear_object(&self->board);
	g_clear_object(&self->lockout);
	g_clear_pointer(&self->rand, g_rand_free);

	G_OBJECT_CLASS(lf_server_raids_parent_class)->finalize(object);
}

static void
lf_server_raids_class_init(LfServerRaidsClass *klass)
{
	GType types_phase[2];
	GType types_won[2];
	GType types_mount[3];

	G_OBJECT_CLASS(klass)->finalize = lf_server_raids_finalize;

	/* LfServerRaids::started (raid) */
	signals[SIGNAL_STARTED] = g_signal_new("started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_RAID);
	/* LfServerRaids::phase (raid, phase) */
	types_phase[0] = LF_TYPE_RAID;
	types_phase[1] = G_TYPE_UINT;
	signals[SIGNAL_PHASE] = g_signal_newv("phase", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, NULL,
		NULL, NULL, NULL, G_TYPE_NONE, 2, types_phase);
	/* LfServerRaids::won (raid, paid accounts) */
	types_won[0] = LF_TYPE_RAID;
	types_won[1] = G_TYPE_STRV;
	signals[SIGNAL_WON] = g_signal_newv("won", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, NULL,
		NULL, NULL, NULL, G_TYPE_NONE, 2, types_won);
	/* LfServerRaids::failed (raid) */
	signals[SIGNAL_FAILED] = g_signal_new("failed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_RAID);
	/* LfServerRaids::mount (account, mount name, raid) */
	types_mount[0] = G_TYPE_STRING;
	types_mount[1] = G_TYPE_STRING;
	types_mount[2] = LF_TYPE_RAID;
	signals[SIGNAL_MOUNT] = g_signal_newv("mount", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, NULL,
		NULL, NULL, NULL, G_TYPE_NONE, 3, types_mount);
}

static void
lf_server_raids_init(LfServerRaids *self)
{
	self->sites = g_ptr_array_new_with_free_func(site_free);
	self->regions = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->saved = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->raids = g_ptr_array_new_with_free_func(raid_free);
	self->board = lrg_mmo_tag_board_new();
	self->mounts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->rand = g_rand_new();
}

LfServerRaids *
lf_server_raids_new(LfServer *server)
{
	g_autoptr(LrgResetSchedule) schedule = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) error = NULL;
	LfServerRaids *self;
	LfServerConfig *cfg;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = g_object_new(LF_TYPE_SERVER_RAIDS, NULL);
	self->server = server;
	self->world = lf_server_get_world(server);
	cfg = lf_server_get_config(server);
	schedule = lrg_reset_schedule_new(lf_server_config_get_raids_lockout_hour(cfg),
	                                  lf_server_config_get_raids_lockout_day(cfg), 0);
	self->lockout = lrg_mmo_lockout_new(schedule, LRG_RESET_PERIOD_WEEKLY);

	self->due_id = g_signal_connect(self->world, "event-due", G_CALLBACK(on_event_due), self);
	self->hurt_id = g_signal_connect(self->world, "foe-hurt", G_CALLBACK(on_foe_hurt), self);
	self->died_id = g_signal_connect(self->world, "foe-died", G_CALLBACK(on_foe_died), self);
	lf_server_world_add_foe_provider(self->world, provide_foes, self, NULL);
	lf_server_world_add_section_provider(self->world, LF_SERVER_RAIDS_SECTION, section_provider, self,
	                                     NULL);

	/* what a realm that was running stored (a record from before the raids has none) */
	record = lf_server_store_load_record(lf_server_get_store(server), LF_SERVER_RECORD_WORLD, NULL,
	                                     &error);
	if (record != NULL) {
		g_autoptr(GVariant) section = NULL;

		section = g_variant_lookup_value(record, LF_SERVER_RAIDS_SECTION, G_VARIANT_TYPE_VARDICT);
		if (section != NULL && !lf_server_raids_restore_state(self, section, &error)) {
			/* never replaced: the realm runs the defaults and the record is left until the next save */
			g_warning("online server: the stored raids are refused: %s", error->message);
			g_clear_error(&error);
		}
	} else if (!g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_warning("online server: the raids' record: %s", error->message);
	}
	return self;
}
