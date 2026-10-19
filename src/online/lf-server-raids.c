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
#include "living/lf-town-damage-private.h"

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

/* the town watch: Daggerfall's city watch mobile (MobileTypes.Knight_CityWatch) */
#define GUARD_MOBILE (LF_CRIME_CITY_WATCH_MOBILE)
#define GUARD_NAME "Guard of the town watch"

/* how near a player stands to a gate's portal to step in, to the sigil to take it */
#define PORTAL_REACH (6.0)
#define SIGIL_REACH (4.0)

/* the levels of the default sites made from the world map */
#define DERIVED_BOSS_LEVEL (20u)
#define DERIVED_TOWN_LEVEL (12u)

/* a town record's shape in the raids section: name, wrecked keys, dead, next repair */
#define TOWN_TYPE "(saiut)"

typedef enum {
	ROLE_BOSS,
	ROLE_ADD,
	ROLE_WAVE,
	ROLE_GUARD      /* the town watch: an ally of the players */
} Role;

typedef struct {
	LfRaidSiteKind  kind;
	gint            region;
	gchar          *region_name;
	gchar          *town;
	gchar          *room;
	gdouble         pos[3];
	guint           level;
	gint            map_x;      /* the room's map pixel, -1 for a room of no pixel */
	gint            map_y;
	gint            town_x;     /* the town's own pixel (its buildings), -1 none (an administrator
	                             * may put a site in the pixel south of its town: the town is found north) */
	gint            town_y;
	gboolean        derived;    /* made from the world map (not the administrator's) */
	gboolean        grounded;   /* its height was read from the realm's terrain */
} Site;


/* what a player who was away is owed: the renown, the mounts won */
typedef struct {
	gint       renown;
	GPtrArray *mounts;      /* gchar* "name\x1fcoat" */
	GPtrArray *raids;       /* gchar* the raids' names, for the line */
} Owed;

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
	guint32      id;
	Role         role;
	gchar       *name;
	gint         mobile;
	guint        level;
	gboolean     alive;
	gdouble      pos[3];
	const gchar *room;      /* borrowed: the raid's site room or its plane's */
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
	gchar       *plane_room;     /* gates: the Oblivion plane's room, NULL: fought at the portal */
	LfCustomDungeon *plane;      /* gates: the plane (sent to the players who step in) */
	gdouble      sigil[3];       /* gates: the sigil stone in the plane (its centre) */
	gboolean     warden_down;    /* gates: the warden fell, the sigil may be taken */
	gboolean     watch_called;   /* the town watch took up arms */
	guint        guards_fallen;  /* guards of the watch that fell in this raid */
	GHashTable  *plane_base;     /* the gaps unit G5: a plane's own Daedra by id -> their plan's
	                              * health and blow (guint[3]), scaled with the raid */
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
	LfTownDamageBook     *towns;        /* M19 integration: M13's town damage book (owned) */
	GHashTable           *owed;         /* account -> Owed* */
	LfServerSessionSource *source;      /* the realm's game data, NULL */
	gulong                joined_id;
	GVariant             *refused;      /* a stored section that could not be read: kept as stored */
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
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_TAGGED, "tagged"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_WATCH, "watch"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_SIGIL, "sigil"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_DAMAGE, "damage"),
	G_DEFINE_ENUM_VALUE(LF_RAID_NOTICE_OWED, "owed"))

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
	self->plane_room = g_strdup("");
	self->phase = 1;
	self->health_percent = 100;
	return self;
}

LfRaid *
lf_raid_new(
	guint        id,
	LfRaidKind   kind,
	const gchar *name,
	const gchar *room
){
	LfRaid *self;

	self = raid_snapshot_new();
	self->id = id;
	self->kind = kind;
	self->state = LF_RAID_STATE_ACTIVE;
	g_free(self->name);
	self->name = g_strdup(name != NULL ? name : "");
	g_free(self->room);
	self->room = g_strdup(room != NULL ? room : "");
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
	g_free(self->plane_room);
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
	g_free(raid->plane_room);
	g_clear_pointer(&raid->plane, lf_custom_dungeon_unref);
	g_clear_pointer(&raid->plane_base, g_hash_table_unref);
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
	/* a gate's plane hears it too */
	if (raid->plane_room != NULL) {
		g_autoptr(GPtrArray) inside = NULL;

		inside = lf_server_list_room_players(self->server, raid->plane_room);
		for (i = 0; i < inside->len; i++)
			notice_account(self, (const gchar *)g_ptr_array_index(inside, i), raid, kind, text);
	}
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
	if (boss == NULL || !boss->alive)
		return boss != NULL ? 0 : 100;
	if (!lf_server_world_find_foe(self->world, boss->room, boss->id, &view) || view.max_health == 0)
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
	memcpy(out->position, raid->site->pos, sizeof(out->position));
	g_free(out->plane_room);
	out->plane_room = g_strdup(raid->plane_room != NULL ? raid->plane_room : "");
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
	memcpy(out->position, region->site->pos, sizeof(out->position));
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
	if (foe->role == ROLE_GUARD) {
		/* the town's own: a third of a boss's health, a raider's hand, never scaled to the players */
		health_mult = 1.0;
		damage_mult = 1.0;
		base /= 3.0;
		dmin = 1.0 + (gdouble)(raid->level / 2);
		dmax = 2.0 + (gdouble)raid->level;
	} else if (foe->role == ROLE_BOSS) {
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
	g_variant_dict_insert(&dict, "armor", "u", foe->role == ROLE_BOSS ? 10u : foe->role == ROLE_GUARD ? 20u : 0u);
	g_variant_dict_insert(&dict, "speed", "d", foe->role == ROLE_GUARD ? 4.0 : 3.5);
	g_variant_dict_insert(&dict, "x", "d", foe->pos[0]);
	g_variant_dict_insert(&dict, "y", "d", foe->pos[1]);
	g_variant_dict_insert(&dict, "z", "d", foe->pos[2]);
	g_variant_dict_insert(&dict, "gold", "u", 0u);
	g_variant_dict_insert(&dict, "transient", "b", TRUE);
	if (foe->role == ROLE_GUARD)
		g_variant_dict_insert(&dict, "ally", "b", TRUE);
	return g_variant_dict_end(&dict);
}

/* every living foe of @raid in @room as an aa{sv} (floating) */
static GVariant *
foes_of(
	LfServerRaids *self,
	Raid          *raid,
	const gchar   *room
){
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < raid->foes->len; i++) {
		RaidFoe *foe;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i);
		if (foe->alive && g_strcmp0(foe->room, room) == 0)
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
	foe->room = raid->site->room;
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

/* the gaps unit G5: the places of a raiders' company (melee, melee, caster, archer) */
#define RAIDER_ROSTER (4)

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
	/*
	 * The gaps unit G5: a company is not all blades.  Every fourth is an
	 * archer and every third (of four) a spellcaster, whose bows and
	 * spells the realm's combat runs (U17.5: a body of the mobile with a
	 * ranged attack shoots, one with spells casts; a realm without item
	 * templates or spells lets them fight in melee).  Orcs early with an
	 * orc shaman and an archer, skeletal warriors and orc warlords later
	 * with a sorcerer and a ranger (DFU MobileTypes).
	 */
	{
		static const gint early[RAIDER_ROSTER] = { 7, 7, 21, 141 };
		static const gint late[RAIDER_ROSTER] = { 15, 24, 131, 142 };

		return raid->level < 12 ? early[order % RAIDER_ROSTER] : late[order % RAIDER_ROSTER];
	}
}

/* the room the raid's boss stands in: a gate's plane, else the site's room */
static const gchar *
boss_room(Raid *raid)
{
	return raid->plane_room != NULL ? raid->plane_room : raid->site->room;
}

/* puts @entries of @raid into @room: now when the room runs, else when it opens */
static void
raid_materialize(
	LfServerRaids *self,
	Raid          *raid,
	const gchar   *room,
	GVariant      *entries
){
	g_autoptr(GError) error = NULL;

	if (!lf_server_world_add_foes(self->world, room, entries, &error))
		g_warning("online server: the foes of raid %u (%s) are refused: %s", raid->id, raid->name,
		          error->message);
	raid->standing = lf_server_world_is_room_run(self->world, boss_room(raid));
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
	raid_materialize(self, raid, raid->site->room, g_variant_builder_end(&builder));
	text = raid->kind == LF_RAID_KIND_GATE
	       ? g_strdup_printf("Wave %u of %u pours out of the gate.", raid->wave, raid->waves)
	       : g_strdup_printf("Wave %u of %u of the raiders attacks.", raid->wave, raid->waves);
	notice_room(self, raid, LF_RAID_NOTICE_WAVE, text);
}

/* the living foes of a gate's plane that are not the raid's own */
typedef struct {
	Raid   *raid;
	GArray *views;     /* guint[4]: id, health, damage min, damage max */
} PlaneScan;

static void
plane_scan(
	const LfServerFoeView *foe,
	gpointer               user_data
){
	PlaneScan *scan;
	guint entry[4];
	guint i;

	scan = (PlaneScan *)user_data;
	if (!foe->alive)
		return;
	for (i = 0; i < scan->raid->foes->len; i++)
		if (((RaidFoe *)g_ptr_array_index(scan->raid->foes, i))->id == foe->id)
			return;
	entry[0] = foe->id;
	entry[1] = foe->max_health;
	entry[2] = foe->damage_min;
	entry[3] = foe->damage_max;
	g_array_append_vals(scan->views, entry, 1);
}

/*
 * plane_rescale:
 * The gaps unit G5: the Daedra a gate's plane plans scale with the raid
 * as its waves do (lf_server_raids_scale() for the players present, as
 * gates.party-size scales them offline): each one's plan numbers are
 * kept the first time it is seen and scaled from them.
 */
static void
plane_rescale(
	LfServerRaids *self,
	Raid          *raid
){
	g_autoptr(GArray) views = NULL;
	PlaneScan scan;
	gdouble health_mult;
	gdouble damage_mult;
	guint i;

	if (raid->plane_room == NULL)
		return;
	if (raid->plane_base == NULL)
		raid->plane_base = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	views = g_array_new(FALSE, FALSE, 4 * sizeof(guint));
	scan.raid = raid;
	scan.views = views;
	if (!lf_server_world_foreach_foe(self->world, raid->plane_room, plane_scan, &scan))
		return;
	lf_server_raids_scale(raid->kind, raid->size, &health_mult, &damage_mult);
	for (i = 0; i < views->len; i++) {
		const guint *view;
		guint *base;

		view = &g_array_index(views, guint, i * 4);
		base = (guint *)g_hash_table_lookup(raid->plane_base, GUINT_TO_POINTER(view[0]));
		if (base == NULL) {
			base = g_new(guint, 3);
			base[0] = view[1];
			base[1] = view[2];
			base[2] = view[3];
			g_hash_table_replace(raid->plane_base, GUINT_TO_POINTER(view[0]), base);
		}
		lf_server_world_rescale_foe(self->world, raid->plane_room, view[0],
		                            (guint)CLAMP((gdouble)base[0] * health_mult, 1.0, 100000.0),
		                            (guint)CLAMP((gdouble)base[1] * damage_mult, 0.0, 100000.0),
		                            (guint)CLAMP((gdouble)base[2] * damage_mult, 0.0, 100000.0));
	}
}

/* rescales every living foe of @raid to its size and phase */
static void
raid_rescale(
	LfServerRaids *self,
	Raid          *raid
){
	guint i;

	/* the gaps unit G5: a gate's plane's own Daedra too */
	plane_rescale(self, raid);

	for (i = 0; i < raid->foes->len; i++) {
		RaidFoe *foe;
		guint health;
		guint damage_min;
		guint damage_max;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i);
		/* the town watch is the town's: it never scales with the players */
		if (!foe->alive || foe->role == ROLE_GUARD)
			continue;
		foe_stats(self, raid, foe, &health, &damage_min, &damage_max);
		lf_server_world_rescale_foe(self->world, foe->room, foe->id, health, damage_min, damage_max);
	}
}

/* takes a foe of @raid out of the world and the list */
static void
raid_drop_foe(
	LfServerRaids *self,
	Raid          *raid,
	RaidFoe       *foe
){
	lf_server_world_remove_foe(self->world, foe->room, foe->id);
	g_ptr_array_remove(raid->foes, foe);
}

/* takes every foe (or only the company the boss called) out of the world */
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
		if (only_company && foe->role != ROLE_ADD)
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

static void site_ground(LfServerRaids *self, Site *site);
static void site_pixel(Site *site);
static gint compare_keys(gconstpointer a, gconstpointer b);

/*
 * The site of a raid for the players' games (a world event of kind
 * raid-site): "KIND|ROOM|X|Y|Z|PLANE" with the site in the room's frame
 * and the gate's plane room ("" none); number 1 while it stands, 0 when
 * it is over.  The games mark it on the map and the compass and stand a
 * gate's portal there.
 */
static gchar *
raid_site_text(Raid *raid)
{
	gchar x[G_ASCII_DTOSTR_BUF_SIZE];
	gchar y[G_ASCII_DTOSTR_BUF_SIZE];
	gchar z[G_ASCII_DTOSTR_BUF_SIZE];

	g_ascii_formatd(x, sizeof(x), "%.2f", raid->site->pos[0]);
	g_ascii_formatd(y, sizeof(y), "%.2f", raid->site->pos[1]);
	g_ascii_formatd(z, sizeof(z), "%.2f", raid->site->pos[2]);
	return g_strdup_printf("%s|%s|%s|%s|%s|%s", lf_enum_to_nick(LF_TYPE_RAID_KIND, (gint)raid->kind),
	                       raid->site->room, x, y, z, raid->plane_room != NULL ? raid->plane_room : "");
}

/* tells @account (or everybody, NULL) where @raid stands, or that it is over */
static void
announce_site(
	LfServerRaids *self,
	Raid          *raid,
	const gchar   *account,
	gboolean       standing
){
	g_autofree gchar *text = NULL;

	text = raid_site_text(raid);
	if (account != NULL)
		lf_server_world_notify(self->world, account, LF_WORLD_EVENT_RAID_SITE, raid->id, raid->name, text,
		                       standing ? 1 : 0);
	else
		lf_server_world_broadcast(self->world, LF_WORLD_EVENT_RAID_SITE, raid->id, raid->name, text,
		                          standing ? 1 : 0);
}

/*
 * The town watch takes up arms against a town raid or a gate's Daedra
 * (M12's town watch, M13's raids' defence, on the realm): raids-town-watch
 * guards less the town's dead not yet replaced stand round the site as
 * allies of the players (the world's "ally" foes): they fight the
 * raiders, the raiders fight back, and a guard who falls is one more of
 * the town's dead.
 */
static void
call_watch(
	LfServerRaids *self,
	Raid          *raid
){
	g_autofree gchar *text = NULL;
	GVariantBuilder builder;
	guint guards;
	guint lost;
	guint i;

	if (raid->watch_called || raid->kind == LF_RAID_KIND_WORLD_BOSS)
		return;
	raid->watch_called = TRUE;
	guards = lf_server_config_get_raids_town_watch(config(self));
	if (guards == 0)
		return;
	lost = MIN(lf_town_damage_book_get_casualties(self->towns, raid->site->town), guards);
	guards -= lost;
	if (guards == 0) {
		text = g_strdup_printf("The town watch of %s lies dead or wounded from the last raid: nobody "
		                       "stands guard.", raid->site->town);
		notice_room(self, raid, LF_RAID_NOTICE_WATCH, text);
		return;
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < guards; i++) {
		RaidFoe *guard;

		guard = raid_add_foe(raid, ROLE_GUARD, GUARD_NAME, GUARD_MOBILE, i, guards);
		if (guard == NULL)
			break;
		/* a wider ring than the raiders': the guards come from the streets round it */
		guard->pos[0] = raid->site->pos[0] + cos((gdouble)i * 2.0 * G_PI / (gdouble)guards + 0.4) * 7.0;
		guard->pos[2] = raid->site->pos[2] + sin((gdouble)i * 2.0 * G_PI / (gdouble)guards + 0.4) * 7.0;
		g_variant_builder_add_value(&builder, foe_entry(self, raid, guard));
	}
	raid_materialize(self, raid, raid->site->room, g_variant_builder_end(&builder));
	text = lost > 0
	       ? g_strdup_printf("The town watch of %s takes up arms: %u guards (%u still missing since the "
	                         "last raid).", raid->site->town, guards, lost)
	       : g_strdup_printf("The town watch of %s takes up arms: %u guards.", raid->site->town, guards);
	notice_room(self, raid, LF_RAID_NOTICE_WATCH, text);
}

/*
 * An Oblivion gate's plane on the realm (M13's planes, online): with the
 * realm's own game data and raids-plane-blocks the gate grows a plane as
 * a player's gate does (lf_gates_make_plane(): the same blocks for the
 * same seed), the realm's session source builds it as the room
 * "dungeon:X,Y:plane-<id>" (its Daedra are the plan's, from the plane's
 * markers), the sigil stone is placed in its keep (lf_gates_locate_sigil())
 * and the warden stands before it.  Without them the gate is fought at
 * its portal.
 */
static gboolean
raid_open_plane(
	LfServerRaids *self,
	Raid          *raid,
	gfloat        *out_warden
){
	g_autoptr(LfCustomDungeon) plane = NULL;
	g_autoptr(GVariant) plan = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *tag = NULL;
	g_autofree gchar *key = NULL;
	LfWorld *world;
	gfloat sigil[3];
	gfloat approach[3];
	guint32 seed;
	gint keep_x;
	gint keep_z;

	if (self->source == NULL || lf_server_config_get_raids_plane_blocks(config(self)) < 2 ||
	    raid->site->map_x < 0 || !g_str_has_prefix(raid->site->room, "exterior:"))
		return FALSE;
	world = lf_session_get_world(lf_server_session_source_get_session(self->source));
	seed = (guint32)(mix(seed_of(self), raid->id, (guint64)(raid->site->map_x * 1000 + raid->site->map_y), 13) &
	                 0xffffffffu);
	tag = g_strdup_printf("%s%u", LF_GATES_PLANE_TAG_PREFIX, raid->id);
	plane = lf_gates_make_plane(lf_world_get_blocks(world), seed, tag, (gint)raid->level,
	                            lf_server_config_get_raids_plane_blocks(config(self)), &keep_x, &keep_z, &error);
	key = g_strdup_printf("dungeon:%d,%d:%s", raid->site->map_x, raid->site->map_y, tag);
	if (plane == NULL ||
	    !lf_server_session_source_add_custom_dungeon(self->source, key, plane, &error) ||
	    (plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(self->source), key, &error)) == NULL) {
		g_warning("online server: the plane of %s: %s", raid->name, error != NULL ? error->message : "none");
		if (plane != NULL)
			lf_server_session_source_remove_custom_dungeon(self->source, key);
		return FALSE;
	}
	if (!lf_gates_locate_sigil(world, keep_x, keep_z, sigil, approach)) {
		g_warning("online server: the plane of %s has no place for its sigil", raid->name);
		lf_server_session_source_remove_custom_dungeon(self->source, key);
		return FALSE;
	}
	lf_gates_warden_feet(sigil, approach, out_warden);
	raid->sigil[0] = sigil[0];
	raid->sigil[1] = sigil[1];
	raid->sigil[2] = sigil[2];
	raid->plane_room = g_steal_pointer(&key);
	raid->plane = lf_custom_dungeon_ref(plane);
	return TRUE;
}

/* a raid stands: it is listed, its foes are in the world, everyone hears of it */
static void
raid_begin(
	LfServerRaids *self,
	Raid          *raid,
	const gchar   *announcement
){
	g_autoptr(LfRaid) snapshot = NULL;

	g_ptr_array_add(self->raids, raid);
	raid_materialize(self, raid, raid->site->room, foes_of(self, raid, raid->site->room));
	if (raid->plane_room != NULL)
		raid_materialize(self, raid, raid->plane_room, foes_of(self, raid, raid->plane_room));
	notice_all(self, raid, LF_RAID_NOTICE_ANNOUNCE, announcement);
	announce_site(self, raid, NULL, TRUE);
	call_watch(self, raid);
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

	site_ground(self, region->site);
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
	RaidFoe *boss;
	Raid *raid;
	gfloat feet[3];
	guint n;
	guint i;

	site_ground(self, site);
	name = g_strdup_printf("Oblivion Gate of %s", site->town);
	raid = raid_new(self, LF_RAID_KIND_GATE, site, name);
	raid->waves = lf_server_config_get_raids_gate_waves(config(self));
	raid->ends = world_seconds(self) +
	             (guint64)lf_server_config_get_raids_gate_lifetime_hours(config(self)) * 3600u;
	warden = g_strdup_printf("Warden of the Gate of %s", site->town);
	boss = raid_add_foe(raid, ROLE_BOSS, warden, lf_gates_warden_for_level((gint)raid->level), 0, 1);
	/* the warden guards the sigil in the plane when the realm can grow one, else the portal */
	if (boss != NULL && raid_open_plane(self, raid, feet)) {
		boss->room = raid->plane_room;
		boss->pos[0] = feet[0];
		boss->pos[1] = feet[1];
		boss->pos[2] = feet[2];
		g_free(boss->name);
		boss->name = g_strdup_printf("Warden of the Sigil of %s", site->town);
	}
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

	site_ground(self, site);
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

/* a raid that is over leaves the list; its foes leave the world, its plane the source */
static void
raid_end(
	LfServerRaids *self,
	Raid          *raid
){
	raid_drop_foes(self, raid, FALSE);
	lrg_mmo_tag_board_clear(self->board, raid->id);
	announce_site(self, raid, NULL, FALSE);
	if (raid->plane_room != NULL && self->source != NULL)
		lf_server_session_source_remove_custom_dungeon(self->source, raid->plane_room);
	/* M19 integration: a plane's key is never entered again (until the
	 * raid ids wrap), so its room memory is dropped, never kept */
	if (raid->plane_room != NULL)
		lf_server_world_forget_room(self->world, raid->plane_room);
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

/* what a player away is owed, made on first need */
static Owed *
owed_get(
	LfServerRaids *self,
	const gchar   *account
){
	Owed *owed;

	owed = (Owed *)g_hash_table_lookup(self->owed, account);
	if (owed == NULL) {
		owed = g_new0(Owed, 1);
		owed->mounts = g_ptr_array_new_with_free_func(g_free);
		owed->raids = g_ptr_array_new_with_free_func(g_free);
		g_hash_table_replace(self->owed, g_strdup(account), owed);
	}
	return owed;
}

static void
owed_free(gpointer data)
{
	Owed *owed;

	owed = (Owed *)data;
	g_ptr_array_unref(owed->mounts);
	g_ptr_array_unref(owed->raids);
	g_free(owed);
}

/*
 * Pays everyone who earned the won raid; the accounts paid come back.
 * Everyone the tag board names is paid wherever they are: a player who
 * died in the fight is paid like the living, and one who left the realm
 * gets the gold and the loot as a letter of the realm (U17.1's mail,
 * waiting in the mailbox) and the renown and any mount when they next
 * come (the "owed" of the raids' section).  Both are locked out like the
 * others.  The gaps unit G5: a guest that left has no mailbox; the realm
 * holds its gold and loot for its next log-in with its guest token
 * (lf_server_world_hold_guest_award(), through the realm's mail), and
 * its renown and mount wait in "owed" as anyone's.
 */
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
		g_autofree gchar *mount_name = NULL;
		g_autoptr(GVariant) loot = NULL;
		g_autoptr(GError) error = NULL;
		const gchar *account;
		const gchar *coat;
		guint gold;
		gint renown;
		gboolean playing;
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

		/* --- the reward: in hand when playing (alive or dead), else by the realm's mail --- */
		playing = g_strcmp0(lf_server_find_player(self->server, account), account) == 0;
		if (playing) {
			if (!lf_server_world_grant_reward(self->world, account, gold,
			                                  loot, raid->name))
				continue;
			lf_server_world_add_renown(self->world, account, renown, raid->name);
		} else {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("Your share of the reward for %s, earned in the fight: %u gold%s. "
			                       "The renown is yours when you come back.", raid->name, gold,
			                       loot != NULL ? " and the spoils" : "");
			if (!lf_server_world_mail_reward(self->world, account, "The realm", raid->name, text, gold,
			                                 loot, &error)) {
				g_message("online server: %s's share of %s is not sent: %s", account, raid->name,
				          error->message);
				continue;
			}
			owed_get(self, account)->renown += renown;
			g_ptr_array_add(owed_get(self, account)->raids, g_strdup(raid->name));
		}
		g_ptr_array_add(paid, g_strdup(account));
		if (lock_key[0] != '\0')
			lrg_mmo_lockout_lock(self->lockout, account, lock_key, now);
		self->dirty = TRUE;

		/* --- the rare mount, once per account and region --- */
		if (raid->kind == LF_RAID_KIND_WORLD_BOSS && !mount_key_has(self, account, raid->site->region) &&
		    g_rand_int_range(self->rand, 0, 1000) <
		    (gint32)lf_server_config_get_raids_mount_chance(config(self))) {
			g_autofree gchar *key = NULL;

			mount_name = lf_server_raids_make_mount(raid->name, raid->site->region, &coat);
			key = g_strdup_printf("%s\x1f%d", account, raid->site->region);
			g_hash_table_add(self->mounts, g_steal_pointer(&key));
			if (playing)
				lf_server_world_notify(self->world, account, LF_WORLD_EVENT_MOUNT, raid->id, mount_name,
				                       coat, (gint)raid->id);
			else
				g_ptr_array_add(owed_get(self, account)->mounts,
				                g_strdup_printf("%s\x1f%s", mount_name, coat));
			g_signal_emit(self, signals[SIGNAL_MOUNT], 0, account, mount_name, snapshot);
		}
		if (playing) {
			line = g_strdup_printf("%s paid you %u gold and %d renown%s.", raid->name, gold, renown,
			                       mount_name != NULL ? "; a mount is yours" : "");
			notice_account(self, account, raid, LF_RAID_NOTICE_REWARD, line);
		}
	}
	return paid;
}

/* ------------------------------------------------------------------ */
/* Towns: the damage of lost raids                                    */

/*
 * Whether raiders wreck a building of this type: shops, taverns and
 * houses (M13's town damage, feat/m13-gaps lf-living.c wreckable(): the
 * same rule, so the realm's and a player's damage agree).
 */
static gboolean
wreckable(LfBuildingType type)
{
	switch (type) {
	case LF_BUILDING_TYPE_ALCHEMIST:
	case LF_BUILDING_TYPE_ARMORER:
	case LF_BUILDING_TYPE_BOOKSELLER:
	case LF_BUILDING_TYPE_CLOTHING_STORE:
	case LF_BUILDING_TYPE_FURNITURE_STORE:
	case LF_BUILDING_TYPE_GEM_STORE:
	case LF_BUILDING_TYPE_GENERAL_STORE:
	case LF_BUILDING_TYPE_LIBRARY:
	case LF_BUILDING_TYPE_PAWN_SHOP:
	case LF_BUILDING_TYPE_WEAPON_SMITH:
	case LF_BUILDING_TYPE_TAVERN:
	case LF_BUILDING_TYPE_HOUSE1:
	case LF_BUILDING_TYPE_HOUSE2:
	case LF_BUILDING_TYPE_HOUSE3:
	case LF_BUILDING_TYPE_HOUSE4:
	case LF_BUILDING_TYPE_HOUSE5:
	case LF_BUILDING_TYPE_HOUSE6:
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * The wreckable buildings of the town at the site's pixel, by key
 * (LfBuildingDirectory's, as the players' games number them), from the
 * realm's own game data; empty without it or for a pixel of no town.
 */
static GArray *
town_buildings(
	LfServerRaids *self,
	Site          *site
){
	g_autoptr(LfBuildingDirectory) directory = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfMapsFile *maps;
	GArray *keys;
	guint region;
	guint index;
	guint i;

	keys = g_array_new(FALSE, FALSE, sizeof(gint));
	if (self->source == NULL || site->town_x < 0)
		return keys;
	world = lf_session_get_world(lf_server_session_source_get_session(self->source));
	maps = lf_world_get_maps(world);
	if (maps == NULL)
		return keys;
	/* a portal's site south of its town: the town is the pixel north of it */
	if (!lf_maps_file_find_location_at_map_pixel(maps, site->town_x, site->town_y, &region, &index, NULL) &&
	    site->town_y > 0 &&
	    lf_maps_file_find_location_at_map_pixel(maps, site->town_x, site->town_y - 1, &region, &index, NULL))
		site->town_y--;
	if (!lf_maps_file_find_location_at_map_pixel(maps, site->town_x, site->town_y, &region, &index, NULL) ||
	    (location = lf_maps_file_get_location(maps, region, index, &error)) == NULL)
		return keys;
	directory = lf_building_directory_new();
	if (!lf_building_directory_set_location(directory, location, lf_world_get_blocks(world), NULL, &error)) {
		g_message("online server: the buildings of %s: %s", site->town, error->message);
		return keys;
	}
	for (i = 0; i < lf_building_directory_get_count(directory); i++) {
		const LfBuildingInfo *info;

		info = lf_building_directory_get_building(directory, i);
		if (info != NULL && wreckable(info->building_type))
			g_array_append_val(keys, info->key);
	}
	return keys;
}

/*
 * The town's damage for the players' games: "Town|key,key,...|dead"
 * (kind town, number wrecked), named by the town's own room (its pixel,
 * where its buildings stand), not the room of a portal south of it.
 */
static void
announce_town(
	LfServerRaids *self,
	Site          *site,
	const gchar   *account
){
	g_autoptr(GString) text = NULL;
	g_autoptr(GArray) wrecked = NULL;
	g_autofree gchar *room = NULL;
	guint count;
	guint i;

	room = site->town_x >= 0 && g_str_has_prefix(site->room, "exterior:")
	       ? g_strdup_printf("exterior:%d,%d", site->town_x, site->town_y) : g_strdup(site->room);
	wrecked = lf_town_damage_book_get_wrecked(self->towns, site->town);
	count = wrecked != NULL ? wrecked->len : 0;
	text = g_string_new(site->town);
	g_string_append_c(text, '|');
	for (i = 0; i < count; i++)
		g_string_append_printf(text, "%s%d", i > 0 ? "," : "", g_array_index(wrecked, gint, i));
	g_string_append_printf(text, "|%u", lf_town_damage_book_get_casualties(self->towns, site->town));
	if (account != NULL)
		lf_server_world_notify(self->world, account, LF_WORLD_EVENT_TOWN, 0, room, text->str, (gint)count);
	else
		lf_server_world_broadcast(self->world, LF_WORLD_EVENT_TOWN, 0, room, text->str, (gint)count);
}

/*
 * A lost raid leaves its town damaged (M13's town damage on the realm):
 * half the raiders still standing, and one more, wreck as many buildings
 * not wrecked yet (the realm's game data names them; without it no
 * building is named and only the dead are counted), each wrecked
 * building costs a life, and so does every guard who fell.  The town
 * rebuilds a building, or replaces one of its dead, every
 * raids-repair-hours of the realm clock.  Returns the buildings newly
 * wrecked.
 */
static guint
damage_town(
	LfServerRaids *self,
	Raid          *raid,
	gboolean       lost
){
	g_autoptr(GArray) keys = NULL;
	g_autoptr(GArray) picked = NULL;
	guint wanted;
	guint wrecked;
	guint dead;
	guint i;

	dead = raid->guards_fallen;
	wrecked = 0;
	if (!lost && dead == 0)
		return 0;
	picked = g_array_new(FALSE, FALSE, sizeof(gint));
	if (lost) {
		guint standing;

		standing = raid_alive(raid, ROLE_WAVE) + raid_alive(raid, ROLE_BOSS) + raid_alive(raid, ROLE_ADD);
		wanted = (standing + 1) / 2 + 1;
		keys = town_buildings(self, raid->site);
		/* the pick: from a hash of the realm and the raid, buildings already wrecked skipped */
		for (i = 0; i < keys->len && wrecked < wanted; i++) {
			gint key;
			guint j;
			gboolean taken;

			key = g_array_index(keys, gint, (guint)((mix(seed_of(self), raid->id, i, 21) + i) % keys->len));
			taken = lf_town_damage_book_is_wrecked(self->towns, raid->site->town, key);
			for (j = 0; j < picked->len && !taken; j++)
				taken = g_array_index(picked, gint, j) == key;
			if (taken)
				continue;
			g_array_append_val(picked, key);
			wrecked++;
		}
		/* the townspeople: one for each building burnt, at least one */
		dead += MAX(wrecked, 1u);
	}
	/* M19 integration: M13's book keeps it (its rule: a new raid on a
	 * mending town starts the repair clock again) */
	lf_town_damage_book_add(self->towns, raid->site->town, (const gint *)(gpointer)picked->data, picked->len,
	                        dead, world_seconds(self) +
	                        (guint64)lf_server_config_get_raids_repair_hours(config(self)) * 3600u);
	self->dirty = TRUE;
	announce_town(self, raid->site, NULL);
	return wrecked;
}

/* whether the book's record of @town differs in two saves of it */
static gboolean
town_changed(
	GVariant    *before,
	GVariant    *after,
	const gchar *town
){
	g_autofree gchar *folded = NULL;
	GVariant *saves[2];
	GVariant *found[2];
	gboolean changed;
	guint k;

	folded = g_utf8_strdown(town != NULL ? town : "", -1);
	saves[0] = before;
	saves[1] = after;
	for (k = 0; k < 2; k++) {
		GVariantIter iter;
		GVariant *row;

		found[k] = NULL;
		g_variant_iter_init(&iter, saves[k]);
		while ((row = g_variant_iter_next_value(&iter)) != NULL) {
			const gchar *name;

			g_variant_get_child(row, 0, "&s", &name);
			if (found[k] == NULL && g_strcmp0(name, folded) == 0)
				found[k] = g_variant_ref(row);
			g_variant_unref(row);
		}
	}
	changed = (found[0] == NULL) != (found[1] == NULL) ||
	          (found[0] != NULL && !g_variant_equal(found[0], found[1]));
	for (k = 0; k < 2; k++)
		if (found[k] != NULL)
			g_variant_unref(found[k]);
	return changed;
}

/* the towns mend on the realm clock: one building, or one of the dead, a
 * period (M13's town damage book's own rule); the towns that changed are
 * told to the players again */
static void
repair_towns(LfServerRaids *self)
{
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	guint64 period;
	guint j;

	period = (guint64)lf_server_config_get_raids_repair_hours(config(self)) * 3600u;
	before = g_variant_ref_sink(lf_town_damage_book_save(self->towns));
	lf_town_damage_book_advance(self->towns, world_seconds(self), period);
	after = g_variant_ref_sink(lf_town_damage_book_save(self->towns));
	if (g_variant_equal(before, after))
		return;
	self->dirty = TRUE;
	for (j = 0; j < self->sites->len; j++) {
		Site *site;

		site = (Site *)g_ptr_array_index(self->sites, j);
		if (site->kind == LF_RAID_SITE_TOWN && town_changed(before, after, site->town))
			announce_town(self, site, NULL);
	}
}

/* the raid is over: won (the boss fell, the sigil was taken) or failed */
static void
raid_finish(
	LfServerRaids *self,
	Raid          *raid,
	gboolean       won
){
	g_autoptr(LfRaid) snapshot = NULL;
	g_autoptr(GPtrArray) paid = NULL;
	g_autofree gchar *text = NULL;
	guint wrecked;
	guint k;
	guint i;

	k = (guint)raid->kind;
	raid->state = won ? LF_RAID_STATE_WON : LF_RAID_STATE_FAILED;
	wrecked = 0;
	if (won) {
		paid = raid_pay(self, raid);
		self->won[k]++;
		text = g_strdup_printf(raid->kind == LF_RAID_KIND_WORLD_BOSS ? "%s has fallen!"
		                       : raid->kind == LF_RAID_KIND_GATE
		                         ? (raid->plane_room != NULL ? "%s is closed: its sigil stone is taken!"
		                                                     : "%s is closed: its warden has fallen!")
		                       : "%s is beaten back!", raid->name);
	} else {
		self->failed[k]++;
		text = g_strdup_printf(raid->kind == LF_RAID_KIND_GATE ? "%s collapsed unclosed: its Daedra had their way."
		                       : "%s was lost: the raiders have their way.", raid->name);
	}
	/* a town keeps its dead guards, and a lost raid wrecks it (gates and town raids) */
	if (raid->kind != LF_RAID_KIND_WORLD_BOSS)
		wrecked = damage_town(self, raid, !won);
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
	if (!won && raid->kind != LF_RAID_KIND_WORLD_BOSS) {
		g_autofree gchar *line = NULL;

		line = g_strdup_printf("%s lies wrecked: %u buildings burnt, %u dead to mourn.", raid->site->town,
		                       wrecked, lf_town_damage_book_get_casualties(self->towns, raid->site->town));
		notice_all(self, raid, LF_RAID_NOTICE_DAMAGE, line);
	}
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
		if (add == NULL)
			continue;
		/* at the boss's side, in its room (a gate's plane) */
		if (boss != NULL) {
			guint j;

			for (j = 0; j < 3; j++)
				add->pos[j] = boss->pos[j] + (add->pos[j] - raid->site->pos[j]);
			add->room = boss->room;
		}
		g_variant_builder_add_value(&builder, foe_entry(self, raid, add));
	}
	raid_materialize(self, raid, boss_room(raid), g_variant_builder_end(&builder));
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
			lf_server_world_heal_foe(self->world, boss->room, boss->id);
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

/*
 * Whether @account fights @raid now: alive, and in range of its site in
 * the site's room, or anywhere in a gate's plane (the plane is the
 * raid's own).
 */
static gboolean
fighting(
	LfServerRaids *self,
	Raid          *raid,
	const gchar   *account
){
	LfServerVitals vitals;
	const gchar *room;
	gdouble at[3];

	room = lf_server_get_player_room(self->server, account);
	if (room == NULL || !lf_server_get_player_position(self->server, account, at))
		return FALSE;
	if (!lf_server_world_get_vitals(self->world, account, &vitals) || vitals.dead)
		return FALSE;
	if (raid->plane_room != NULL && g_strcmp0(room, raid->plane_room) == 0)
		return TRUE;
	return g_strcmp0(room, raid->site->room) == 0 &&
	       distance(at, raid->site->pos) <= lf_server_config_get_raids_tag_range(config(self));
}

/* the players of the raid's rooms (its site's and its plane's) */
static GPtrArray *
raid_players(
	LfServerRaids *self,
	Raid          *raid
){
	GPtrArray *players;

	players = lf_server_list_room_players(self->server, raid->site->room);
	if (raid->plane_room != NULL) {
		g_autoptr(GPtrArray) inside = NULL;
		guint i;

		inside = lf_server_list_room_players(self->server, raid->plane_room);
		for (i = 0; i < inside->len; i++)
			g_ptr_array_add(players, g_ptr_array_index(inside, i));
		/* the copies move to @players, which frees them */
		g_ptr_array_set_free_func(inside, NULL);
	}
	return players;
}

/*
 * A town raid's limit passed while nobody fought in the street (its room
 * asleep, so nothing ran there): the town watch meets the raiders alone,
 * M13's way (the living world's raids): each guard is worth
 * LF_TOWN_WATCH_RAID_STRENGTH, each raider still to come one, the
 * captain three.  The watch holds the town when it is the stronger; the
 * fight costs it a guard in three either way.
 */
static gboolean
watch_holds(
	LfServerRaids *self,
	Raid          *raid
){
	guint guards;
	guint lost;
	guint strength;
	guint raiders;

	guards = lf_server_config_get_raids_town_watch(config(self));
	lost = MIN(lf_town_damage_book_get_casualties(self->towns, raid->site->town), guards);
	guards -= lost;
	guards = guards > raid->guards_fallen ? guards - raid->guards_fallen : 0;
	strength = guards * LF_TOWN_WATCH_RAID_STRENGTH;
	raiders = raid_alive(raid, ROLE_WAVE) + (raid->waves > raid->wave ? raid->waves - raid->wave : 0) *
	          wave_foes(self, raid) + (raid->captain ? raid_alive(raid, ROLE_BOSS) : 1u) * 3u;
	raid->guards_fallen += (guards + 2) / 3;
	return strength > raiders;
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
	gboolean street;
	guint i;

	now = lf_server_world_now_us(self->world);
	boss = raid_boss_of(raid);
	street = lf_server_world_is_room_run(self->world, raid->site->room);

	/* the boss's room slept (nobody was there): its foes are gone and the raid starts over */
	if (raid->standing && !lf_server_world_is_room_run(self->world, boss_room(raid))) {
		raid->standing = FALSE;
		if (raid->engaged || raid->phase > 1)
			raid_reset(self, raid, FALSE);
	} else if (!raid->standing && lf_server_world_is_room_run(self->world, boss_room(raid))) {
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
		gboolean held;

		/* nobody came: the watch alone decides (with players there, the fight did) */
		held = !raid->engaged && !street && watch_holds(self, raid);
		if (held) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("The town watch of %s drove the raiders off alone.", raid->site->town);
			notice_all(self, raid, LF_RAID_NOTICE_WATCH, text);
		}
		raid_finish(self, raid, held);
		return;
	}

	/* who fights: in range of the site (or in the plane), alive: tagged, counted, scaled for */
	in_range = 0;
	players = raid_players(self, raid);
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
			raid_reset(self, raid, raid->standing);
			return;
		}
	}

	/* the boss's phase follows its health */
	if (boss != NULL && boss->alive && raid->standing &&
	    lf_server_world_find_foe(self->world, boss->room, boss->id, &view) && view.alive) {
		guint phase;

		phase = lf_world_bosses_phase_for((gint)view.health, (gint)view.max_health);
		/* every phase crossed in turn: blows that land in one tick (a heavy
		 * hitter, a loaded realm) skip no call for aid */
		while (raid->phase < phase && raid->standing)
			raid_enter_phase(self, raid, raid->phase + 1);
	}

	/* a gate's waves pour into the street while it stands (its warden lives, or its plane is open) */
	if (raid->kind == LF_RAID_KIND_GATE && raid->wave < raid->waves && boss != NULL &&
	    (boss->alive || raid->plane_room != NULL) && street && now >= raid->next_wave_us) {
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
			raid_materialize(self, raid, raid->site->room, g_variant_builder_end(&builder));
			text = g_strdup_printf("%s leads the raiders in person!", name);
			notice_room(self, raid, LF_RAID_NOTICE_WAVE, text);
		}
	}
}

/* ------------------------------------------------------------------ */
/* The world's signals                                                */

/* the raid whose foe @id stands in @room, NULL */
static Raid *
raid_of_foe(
	LfServerRaids *self,
	const gchar   *room,
	guint          id,
	RaidFoe      **out_foe
){
	Raid *raid;
	guint i;

	raid = raid_find(self, raid_id_of_foe(id));
	for (i = 0; raid != NULL && i < raid->foes->len; i++) {
		RaidFoe *foe;

		foe = (RaidFoe *)g_ptr_array_index(raid->foes, i);
		if (foe->id == id && g_strcmp0(foe->room, room) == 0) {
			if (out_foe != NULL)
				*out_foe = foe;
			return raid;
		}
	}
	return NULL;
}

/* the gate whose plane is @room, NULL */
static Raid *
raid_of_plane(
	LfServerRaids *self,
	const gchar   *room
){
	guint i;

	for (i = 0; room != NULL && i < self->raids->len; i++) {
		Raid *raid;

		raid = (Raid *)g_ptr_array_index(self->raids, i);
		if (raid->plane_room != NULL && g_strcmp0(raid->plane_room, room) == 0)
			return raid;
	}
	return NULL;
}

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
	/* a raid's own foe, or any foe of a gate's plane (its Daedra are the plan's) */
	raid = raid_of_foe(self, room, id, NULL);
	if (raid == NULL)
		raid = raid_of_plane(self, room);
	if (raid == NULL || account == NULL || account[0] == '\0')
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
	RaidFoe *foe;
	Raid *raid;

	(void)world;
	(void)killer;
	self = LF_SERVER_RAIDS(user_data);
	foe = NULL;
	raid = raid_of_foe(self, room, id, &foe);
	if (raid == NULL || foe == NULL || !foe->alive)
		return;
	foe->alive = FALSE;
	if (foe->role == ROLE_GUARD) {
		g_autofree gchar *text = NULL;

		/* one more of the town's dead (counted when the raid ends) */
		raid->guards_fallen++;
		text = g_strdup_printf("A guard of the town watch of %s falls.", raid->site->town);
		notice_room(self, raid, LF_RAID_NOTICE_WATCH, text);
		return;
	}
	if (foe->role != ROLE_BOSS)
		return;
	if (raid->kind == LF_RAID_KIND_GATE && raid->plane_room != NULL) {
		g_autofree gchar *text = NULL;

		/* in a plane the gate closes when its sigil is taken: the warden only guarded it */
		raid->warden_down = TRUE;
		text = g_strdup_printf("%s falls: the sigil stone is unguarded. Take it to close the gate "
		                       "(/raids sigil).", foe->name);
		notice_room(self, raid, LF_RAID_NOTICE_SIGIL, text);
		return;
	}
	raid_finish(self, raid, TRUE);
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
		for (j = 0; j < raid->foes->len; j++) {
			RaidFoe *foe;

			foe = (RaidFoe *)g_ptr_array_index(raid->foes, j);
			if (foe->alive && g_strcmp0(foe->room, room) == 0) {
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
	site_pixel(site);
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
	return lf_server_world_get_entity_id(self->world, boss->room, boss->id);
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
	/* the raid's foes, not the town watch beside them */
	for (i = 0; raid != NULL && i < raid->foes->len; i++)
		if (((RaidFoe *)g_ptr_array_index(raid->foes, i))->alive &&
		    ((RaidFoe *)g_ptr_array_index(raid->foes, i))->role != ROLE_GUARD)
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

	/* the towns mend */
	if (lf_town_damage_book_get_town_count(self->towns) > 0)
		repair_towns(self);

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
/* A player comes                                                     */

/*
 * A player comes: what the realm owed them for raids won while they were
 * away (the renown, any mount; the gold and the spoils came as a letter),
 * where the raids stand (for the map and the compass) and which towns
 * are wrecked (for the doors).
 */
static void
on_player_joined(
	LfServer    *server,
	const gchar *account,
	const gchar *display_name,
	gpointer     user_data
){
	LfServerRaids *self;
	Owed *owed;
	guint i;

	(void)server;
	(void)display_name;
	self = LF_SERVER_RAIDS(user_data);
	if (!lf_server_raids_is_enabled(self) || account == NULL || !is_person(account))
		return;
	owed = (Owed *)g_hash_table_lookup(self->owed, account);
	if (owed != NULL && lf_server_world_add_renown(self->world, account, owed->renown, "raids")) {
		g_autofree gchar *names = NULL;
		g_autofree gchar *line = NULL;

		g_ptr_array_add(owed->raids, NULL);
		names = g_strjoinv(", ", (gchar **)owed->raids->pdata);
		g_ptr_array_remove_index(owed->raids, owed->raids->len - 1);
		line = g_strdup_printf("While you were away %s paid you %d renown; the gold and the spoils wait in "
		                       "your mailbox (/mail list).", names, owed->renown);
		notice_account(self, account, NULL, LF_RAID_NOTICE_OWED, line);
		for (i = 0; i < owed->mounts->len; i++) {
			const gchar *joined;
			const gchar *split;
			g_autofree gchar *name = NULL;

			joined = (const gchar *)g_ptr_array_index(owed->mounts, i);
			split = strchr(joined, '\x1f');
			name = g_strndup(joined, (gsize)(split - joined));
			lf_server_world_notify(self->world, account, LF_WORLD_EVENT_MOUNT, 0, name, split + 1, 0);
		}
		g_hash_table_remove(self->owed, account);
		self->dirty = TRUE;
	}
	for (i = 0; i < self->raids->len; i++)
		announce_site(self, (Raid *)g_ptr_array_index(self->raids, i), account, TRUE);
	for (i = 0; i < self->sites->len; i++) {
		Site *site;

		site = (Site *)g_ptr_array_index(self->sites, i);
		if (site->kind == LF_RAID_SITE_TOWN &&
		    (lf_town_damage_book_get_wrecked_count(self->towns, site->town) > 0 ||
		     lf_town_damage_book_get_casualties(self->towns, site->town) > 0))
			announce_town(self, site, account);
	}
}

gboolean
lf_server_raids_get_town_damage(
	LfServerRaids *self,
	const gchar   *town,
	guint         *out_wrecked,
	guint         *out_casualties
){
	guint wrecked;
	guint casualties;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), FALSE);
	g_return_val_if_fail(town != NULL, FALSE);

	wrecked = lf_town_damage_book_get_wrecked_count(self->towns, town);
	casualties = lf_town_damage_book_get_casualties(self->towns, town);
	if (out_wrecked != NULL)
		*out_wrecked = wrecked;
	if (out_casualties != NULL)
		*out_casualties = casualties;
	return wrecked > 0 || casualties > 0;
}

gint
lf_server_raids_get_owed(
	LfServerRaids *self,
	const gchar   *account
){
	Owed *owed;

	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), 0);
	g_return_val_if_fail(account != NULL, 0);

	owed = (Owed *)g_hash_table_lookup(self->owed, account);
	return owed != NULL ? owed->renown : 0;
}

/* ------------------------------------------------------------------ */
/* The realm's own game data: default sites, the ground               */

/* the map pixel of a site's room, -1 for a room of no pixel */
static void
site_pixel(Site *site)
{
	LfOnlineSpaceKind kind;
	gint x;
	gint y;

	site->map_x = -1;
	site->map_y = -1;
	if (lf_online_room_key_parse(site->room, &kind, &x, &y) && !g_str_has_prefix(site->room, "interior:custom:")) {
		site->map_x = x;
		site->map_y = y;
	}
	site->town_x = site->map_x;
	site->town_y = site->map_y;
}

/*
 * With the realm's game data a site outside stands on the ground: the
 * height of the terrain at its place in its pixel, read once from the
 * realm's own session (it enters the pixel outside), so a portal, a boss
 * and the players who come to them agree.  A boss site made from the map
 * also takes the spot a player arriving at the pixel stands on.  Without
 * the data a site keeps the height it was given.
 */
static void
site_ground(
	LfServerRaids *self,
	Site          *site
){
	g_autoptr(GError) error = NULL;
	LfOverworld *overworld;
	LfSession *session;
	LfWorld *world;
	g_autoptr(GVariant) ground = NULL;
	gfloat origin[3];
	gfloat height;
	GVariantDict state;

	if (site->grounded || self->source == NULL || site->map_x < 0 || !g_str_has_prefix(site->room, "exterior:"))
		return;
	site->grounded = TRUE;
	session = lf_server_session_source_get_session(self->source);
	world = lf_session_get_world(session);
	g_variant_dict_init(&state, NULL);
	g_variant_dict_insert(&state, "space", "s", "exterior");
	g_variant_dict_insert(&state, "map-x", "i", (gint32)site->map_x);
	g_variant_dict_insert(&state, "map-y", "i", (gint32)site->map_y);
	/* the world borrows the state: hold the only reference here */
	ground = g_variant_ref_sink(g_variant_dict_end(&state));
	if (!lf_world_restore_state(world, ground, &error)) {
		g_message("online server: the ground of %s: %s", site->town, error->message);
		return;
	}
	overworld = lf_world_get_overworld(world);
	if (overworld == NULL ||
	    !lf_overworld_get_pixel_frame_origin(overworld, site->map_x, site->map_y, origin))
		return;
	/* G1: a town site made from the map was placed from the town's origin
	 * (its south-west corner); the room's frame is the pixel's fixed one */
	if (site->kind == LF_RAID_SITE_TOWN && site->derived) {
		gfloat scene[3];

		if (lf_overworld_get_pixel_scene_origin(overworld, site->map_x, site->map_y, scene)) {
			site->pos[0] += (gdouble)(scene[0] - origin[0]);
			site->pos[2] += (gdouble)(scene[2] - origin[2]);
		}
	}
	if (site->kind == LF_RAID_SITE_BOSS && site->derived) {
		gfloat feet[3];

		/* a boss stands where a player arriving at the pixel would */
		if (lf_overworld_get_map_pixel_start(overworld, site->map_x, site->map_y, feet)) {
			site->pos[0] = (gdouble)(feet[0] - origin[0]);
			site->pos[1] = (gdouble)(feet[1] - origin[1]);
			site->pos[2] = (gdouble)(feet[2] - origin[2]);
			return;
		}
	}
	if (lf_overworld_get_ground_height(overworld, origin[0] + (gfloat)site->pos[0],
	                                   origin[2] + (gfloat)site->pos[2], &height))
		site->pos[1] = (gdouble)(height - origin[1]);
}

/*
 * The default sites of a realm with its own ARENA2 and no raids-sites:
 * for every region with locations, a boss site on a wilderness pixel two
 * to four pixels from one of its locations (a hash of the realm's name
 * and the region picks both, as an offline game picks a boss's site),
 * and a town site at each of its cities, its portal before the middle of
 * the town's south edge (where an offline gate's portal stands), until
 * the realm's 256 sites are full.  Bosses come before towns.
 */
static void
derive_sites(LfServerRaids *self)
{
	LfMapsFile *maps;
	LfWorld *world;
	guint regions;
	guint region;
	guint pass;

	world = lf_session_get_world(lf_server_session_source_get_session(self->source));
	maps = lf_world_get_maps(world);
	if (maps == NULL)
		return;
	regions = lf_maps_file_get_region_count(maps);
	for (pass = 0; pass < 2; pass++) {
		for (region = 0; region < regions && self->sites->len < LF_SERVER_RAIDS_MAX_SITES; region++) {
			g_autoptr(LfRegion) decoded = NULL;
			g_autoptr(GError) error = NULL;
			const LfLocationSummary *summaries;
			const gchar *region_name;
			guint n;
			guint i;

			region_name = lf_maps_file_get_region_name(region);
			decoded = lf_maps_file_get_region(maps, region, &error);
			if (decoded == NULL || region_name == NULL || !name_ok(region_name))
				continue;
			summaries = lf_region_get_locations(decoded, &n);
			if (n == 0)
				continue;
			if (pass == 0) {
				const LfLocationSummary *town;
				g_autofree gchar *room = NULL;
				guint attempt;

				town = &summaries[mix(seed_of(self), region, 0, 6) % n];
				for (attempt = 0; attempt < 24; attempt++) {
					guint64 hash;
					gint x;
					gint y;
					gint dx;
					gint dy;

					hash = mix(seed_of(self), region, attempt, 100);
					dx = 2 + (gint)(hash % 3);
					dy = 2 + (gint)((hash >> 8) % 3);
					x = town->map_pixel_x + ((hash >> 16) & 1 ? dx : -dx);
					y = town->map_pixel_y + ((hash >> 17) & 1 ? dy : -dy);
					if (x < 0 || y < 0 || x >= 1000 || y >= 500 ||
					    lf_maps_file_find_location_at_map_pixel(maps, x, y, NULL, NULL, NULL) ||
					    lf_maps_file_get_region_for_map_pixel(maps, x, y) != (gint)region)
						continue;
					room = g_strdup_printf("exterior:%d,%d", x, y);
					break;
				}
				if (room != NULL && name_ok(town->name) &&
				    lf_server_raids_add_site(self, LF_RAID_SITE_BOSS, (gint)region, region_name, town->name,
				                             room, 0.0, 0.0, 0.0, DERIVED_BOSS_LEVEL, NULL))
					((Site *)g_ptr_array_index(self->sites, self->sites->len - 1))->derived = TRUE;
				continue;
			}
			for (i = 0; i < n && self->sites->len < LF_SERVER_RAIDS_MAX_SITES; i++) {
				g_autoptr(LfLocation) location = NULL;
				g_autofree gchar *room = NULL;
				gdouble x;
				gdouble z;

				if (summaries[i].location_type != LF_LOCATION_TYPE_TOWN_CITY || !name_ok(summaries[i].name))
					continue;
				location = lf_maps_file_get_location(maps, region, i, NULL);
				x = location != NULL ? (gdouble)lf_location_get_width(location) * LF_RMB_SIDE * 0.5 : 0.0;
				/*
				 * The portal stands at the middle of the town's south edge, as an
				 * offline gate's does, but LF_GATES_TOWN_DISTANCE inside it rather
				 * than outside: a room is one map pixel (the town's, whose frame
				 * runs from its origin at the south-west towards -Z), and the
				 * players fighting there must be in the site's room.
				 */
				room = g_strdup_printf("exterior:%d,%d", summaries[i].map_pixel_x, summaries[i].map_pixel_y);
				z = -(gdouble)LF_GATES_TOWN_DISTANCE;
				if (lf_server_raids_add_site(self, LF_RAID_SITE_TOWN, -1, "", summaries[i].name, room, x, 0.0, z,
				                             DERIVED_TOWN_LEVEL, NULL)) {
					Site *added;

					added = (Site *)g_ptr_array_index(self->sites, self->sites->len - 1);
					added->derived = TRUE;
					added->town_x = summaries[i].map_pixel_x;
					added->town_y = summaries[i].map_pixel_y;
				}
			}
		}
	}
	g_message("online server: %u raid sites from the world map", self->sites->len);
}

void
lf_server_raids_set_world_source(
	LfServerRaids         *self,
	LfServerSessionSource *source
){
	g_return_if_fail(LF_IS_SERVER_RAIDS(self));
	g_return_if_fail(source == NULL || LF_IS_SERVER_SESSION_SOURCE(source));

	g_set_object(&self->source, source);
	/* the administrator's list overrides: the map's sites only stand in for none */
	if (source != NULL && self->sites->len == 0)
		derive_sites(self);
}

/* ------------------------------------------------------------------ */
/* /raids                                                             */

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
		if (g_strcmp0(raid->site->room, room) != 0 && g_strcmp0(raid->plane_room, room) != 0)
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

/*
 * /raids enter: a player at a gate's portal steps into its plane.  The
 * realm sends the plane (a world event of kind plane: the room's key and
 * the plane in lf_custom_dungeon_to_text()'s form); the game builds it
 * from its own BLOCKS.BSA and enters it, and its room key is the plane's.
 */
static void
answer_enter(
	LfServerRaids *self,
	const gchar   *account
){
	g_autofree gchar *text = NULL;
	const gchar *room;
	gdouble at[3];
	guint i;

	room = lf_server_get_player_room(self->server, account);
	if (room == NULL || !lf_server_get_player_position(self->server, account, at)) {
		notice_account(self, account, NULL, LF_RAID_NOTICE_STATUS, "You are not at a gate.");
		return;
	}
	for (i = 0; i < self->raids->len; i++) {
		Raid *raid;

		raid = (Raid *)g_ptr_array_index(self->raids, i);
		/* within reach on the ground (a site's height is the terrain's, a player's its own feet) */
		if (raid->kind != LF_RAID_KIND_GATE || g_strcmp0(raid->site->room, room) != 0 ||
		    hypot(at[0] - raid->site->pos[0], at[2] - raid->site->pos[2]) > PORTAL_REACH ||
		    fabs(at[1] - raid->site->pos[1]) > LF_GATES_PORTAL_HEIGHT * 2.0)
			continue;
		if (raid->plane == NULL) {
			notice_account(self, account, raid, LF_RAID_NOTICE_STATUS,
			               "This gate leads nowhere the realm keeps: fight its warden here.");
			return;
		}
		{
			g_autofree gchar *plane = NULL;
			gchar x[G_ASCII_DTOSTR_BUF_SIZE];
			gchar y[G_ASCII_DTOSTR_BUF_SIZE];
			gchar z[G_ASCII_DTOSTR_BUF_SIZE];

			/* "X,Y,Z#PLANE": where the sigil stone stands, then the plane */
			plane = lf_custom_dungeon_to_text(raid->plane);
			g_ascii_formatd(x, sizeof(x), "%.2f", raid->sigil[0]);
			g_ascii_formatd(y, sizeof(y), "%.2f", raid->sigil[1]);
			g_ascii_formatd(z, sizeof(z), "%.2f", raid->sigil[2]);
			text = g_strdup_printf("%s,%s,%s#%s", x, y, z, plane);
		}
		lf_server_world_notify(self->world, account, LF_WORLD_EVENT_PLANE, raid->id, raid->plane_room, text, 0);
		return;
	}
	notice_account(self, account, NULL, LF_RAID_NOTICE_STATUS, "You are not at a gate.");
}

/*
 * /raids sigil: a player in a gate's plane, within reach of its sigil
 * stone and its warden fallen, takes the stone: the gate closes and
 * everyone who earned it is paid.
 */
static void
answer_sigil(
	LfServerRaids *self,
	const gchar   *account
){
	LfServerVitals vitals;
	const gchar *room;
	gdouble at[3];
	Raid *raid;

	room = lf_server_get_player_room(self->server, account);
	raid = raid_of_plane(self, room);
	if (raid == NULL || !lf_server_get_player_position(self->server, account, at)) {
		notice_account(self, account, NULL, LF_RAID_NOTICE_STATUS, "There is no sigil stone here.");
		return;
	}
	if (!lf_server_world_get_vitals(self->world, account, &vitals) || vitals.dead) {
		notice_account(self, account, raid, LF_RAID_NOTICE_STATUS, "The dead cannot take the sigil stone.");
		return;
	}
	if (distance(at, raid->sigil) > SIGIL_REACH) {
		notice_account(self, account, raid, LF_RAID_NOTICE_STATUS, "The sigil stone is out of reach.");
		return;
	}
	if (!raid->warden_down) {
		notice_account(self, account, raid, LF_RAID_NOTICE_STATUS, "The warden guards the sigil stone.");
		return;
	}
	/* the hand that takes it counts as the last blow */
	lrg_mmo_tag_board_tag(self->board, raid->id, account, 0.0);
	raid_finish(self, raid, TRUE);
}

/* /raids towns: the damage the realm's towns carry (by the sites' names) */
static void
answer_towns(
	LfServerRaids *self,
	const gchar   *account
){
	g_autoptr(GHashTable) told = NULL;
	guint said;
	guint i;

	told = g_hash_table_new(g_str_hash, g_str_equal);
	said = 0;
	for (i = 0; i < self->sites->len; i++) {
		g_autofree gchar *line = NULL;
		Site *site;
		guint wrecked;
		guint dead;

		site = (Site *)g_ptr_array_index(self->sites, i);
		if (site->town == NULL || g_hash_table_contains(told, site->town))
			continue;
		g_hash_table_add(told, site->town);
		wrecked = lf_town_damage_book_get_wrecked_count(self->towns, site->town);
		dead = lf_town_damage_book_get_casualties(self->towns, site->town);
		if (wrecked == 0 && dead == 0)
			continue;
		line = g_strdup_printf("%s: %u buildings wrecked, %u dead to replace.", site->town, wrecked, dead);
		notice_account(self, account, NULL, LF_RAID_NOTICE_LIST, line);
		said++;
	}
	if (said == 0)
		notice_account(self, account, NULL, LF_RAID_NOTICE_LIST, "No town carries the marks of a raid.");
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
	else if (g_strcmp0(text, "enter") == 0)
		answer_enter(self, account);
	else if (g_strcmp0(text, "sigil") == 0)
		answer_sigil(self, account);
	else if (g_strcmp0(text, "towns") == 0)
		answer_towns(self, account);
	else
		lf_server_world_notify(self->world, account, LF_WORLD_EVENT_REFUSED, 0, "",
		                       "raid: list, status, lockouts, enter, sigil or towns", 0);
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
	GVariantBuilder owed;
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
	/* v2: the towns' damage: M13's town damage book saves itself (its
	 * shape is the section's, sorted by name) */
	/* v2: what players away are owed, sorted by account */
	g_ptr_array_set_size(keys, 0);
	g_hash_table_iter_init(&iter, self->owed);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(keys, key);
	g_ptr_array_sort(keys, compare_keys);
	g_variant_builder_init(&owed, G_VARIANT_TYPE("a(sia(ss)as)"));
	for (i = 0; i < keys->len; i++) {
		GVariantBuilder mounts_of;
		GVariantBuilder raids_of;
		Owed *one;
		guint j;

		one = (Owed *)g_hash_table_lookup(self->owed, g_ptr_array_index(keys, i));
		g_variant_builder_init(&mounts_of, G_VARIANT_TYPE("a(ss)"));
		for (j = 0; j < one->mounts->len; j++) {
			const gchar *joined;
			const gchar *split;
			g_autofree gchar *name = NULL;

			joined = (const gchar *)g_ptr_array_index(one->mounts, j);
			split = strchr(joined, '\x1f');
			name = g_strndup(joined, (gsize)(split - joined));
			g_variant_builder_add(&mounts_of, "(ss)", name, split + 1);
		}
		g_variant_builder_init(&raids_of, G_VARIANT_TYPE("as"));
		for (j = 0; j < one->raids->len; j++)
			g_variant_builder_add(&raids_of, "s", (const gchar *)g_ptr_array_index(one->raids, j));
		g_variant_builder_add(&owed, "(si@a(ss)@as)", (const gchar *)g_ptr_array_index(keys, i), one->renown,
		                      g_variant_builder_end(&mounts_of), g_variant_builder_end(&raids_of));
	}

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next-id", "u", self->next_id);
	g_variant_dict_insert_value(&dict, "regions", g_variant_builder_end(&regions));
	g_variant_dict_insert_value(&dict, "towns", lf_town_damage_book_save(self->towns));
	g_variant_dict_insert_value(&dict, "owed", g_variant_builder_end(&owed));
	{
		/* a full reference: the dictionary takes its own */
		g_autoptr(GVariant) lockouts = lrg_mmo_lockout_to_variant(self->lockout);

		g_variant_dict_insert_value(&dict, "lockouts", lockouts);
	}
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
	g_autoptr(GVariant) towns = NULL;
	g_autoptr(GVariant) owed = NULL;
	g_autoptr(LrgMmoLockout) probe = NULL;
	g_autoptr(GHashTable) staged_regions = NULL;
	g_autoptr(GHashTable) staged_mounts = NULL;
	g_autoptr(LfTownDamageBook) staged_towns = NULL;
	g_autoptr(GHashTable) staged_owed = NULL;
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
		lf_town_damage_book_clear(self->towns);
		g_hash_table_remove_all(self->owed);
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

	/* v2: the towns' damage (a v1 section, converted by its step, has none):
	 * M13's book checks it and changes nothing when it is refused */
	staged_towns = lf_town_damage_book_new();
	towns = g_variant_lookup_value(state, "towns", NULL);
	if (towns != NULL) {
		g_autoptr(GError) local = NULL;

		g_autoptr(GHashTable) seen = NULL;
		GVariant *keys;
		const gchar *name;
		guint32 dead;
		guint64 repair;

		if (!g_variant_is_of_type(towns, G_VARIANT_TYPE("a" TOWN_TYPE)))
			return bad_state(error, "towns are not a" TOWN_TYPE);
		/* the realm's own rules on top of the book's: a named town once,
		 * a bounded list, damage with a repair time */
		seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		g_variant_iter_init(&iter, towns);
		while (g_variant_iter_next(&iter, "(&s@aiut)", &name, &keys, &dead, &repair)) {
			g_autofree gchar *folded = NULL;
			gsize n;

			n = g_variant_n_children(keys);
			g_variant_unref(keys);
			folded = g_utf8_strdown(name, -1);
			if (!name_ok(name) || g_hash_table_contains(seen, folded) || n > 4096 ||
			    (repair == 0 && (n > 0 || dead > 0)))
				return bad_state(error, "a town is malformed or repeated");
			g_hash_table_add(seen, g_steal_pointer(&folded));
		}
		if (!lf_town_damage_book_restore(staged_towns, towns, &local))
			return bad_state(error, local->message);
	}

	/* v2: what players away are owed */
	staged_owed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, owed_free);
	owed = g_variant_lookup_value(state, "owed", NULL);
	if (owed != NULL) {
		GVariant *mounts_of;
		GVariant *raids_of;
		const gchar *account;
		gint32 renown;

		if (!g_variant_is_of_type(owed, G_VARIANT_TYPE("a(sia(ss)as)")))
			return bad_state(error, "owed is not a(sia(ss)as)");
		g_variant_iter_init(&iter, owed);
		while (g_variant_iter_next(&iter, "(&si@a(ss)@as)", &account, &renown, &mounts_of, &raids_of)) {
			g_autoptr(GVariant) own_mounts = mounts_of;
			g_autoptr(GVariant) own_raids = raids_of;
			GVariantIter inner;
			const gchar *mount;
			const gchar *coat;
			const gchar *raid_name;
			Owed *one;

			if (account[0] == '\0' || strlen(account) > 128 || renown < 0 ||
			    g_hash_table_contains(staged_owed, account))
				return bad_state(error, "an owed reward is malformed or repeated");
			one = g_new0(Owed, 1);
			one->renown = renown;
			one->mounts = g_ptr_array_new_with_free_func(g_free);
			one->raids = g_ptr_array_new_with_free_func(g_free);
			g_hash_table_replace(staged_owed, g_strdup(account), one);
			g_variant_iter_init(&inner, own_mounts);
			while (g_variant_iter_next(&inner, "(&s&s)", &mount, &coat)) {
				if (mount[0] == '\0' || strchr(mount, '\x1f') != NULL || strlen(mount) > 64 ||
				    coat[0] == '\0' || strlen(coat) > 32)
					return bad_state(error, "an owed mount is malformed");
				g_ptr_array_add(one->mounts, g_strdup_printf("%s\x1f%s", mount, coat));
			}
			g_variant_iter_init(&inner, own_raids);
			while (g_variant_iter_next(&inner, "&s", &raid_name))
				g_ptr_array_add(one->raids, g_strdup(raid_name));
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
	lf_town_damage_book_free(self->towns);
	self->towns = g_steal_pointer(&staged_towns);
	g_hash_table_unref(self->owed);
	self->owed = g_steal_pointer(&staged_owed);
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
	LfServerRaids *self;

	self = LF_SERVER_RAIDS(user_data);
	/* a stored section the realm could not read is written back as it was: never lost
	 * (not floating: the world's dictionary takes its own reference) */
	if (self->refused != NULL)
		return self->refused;
	return lf_server_raids_save_state(self);
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_raids_finalize(GObject *object)
{
	LfServerRaids *self;

	self = LF_SERVER_RAIDS(object);
	if (self->server != NULL && self->joined_id != 0)
		g_signal_handler_disconnect(self->server, self->joined_id);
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
	g_clear_pointer(&self->towns, lf_town_damage_book_free);
	g_clear_pointer(&self->owed, g_hash_table_unref);
	g_clear_pointer(&self->refused, g_variant_unref);
	g_clear_object(&self->source);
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
	self->towns = lf_town_damage_book_new();
	self->owed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, owed_free);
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
	/* after the world's own handler: the character plays when the raids greet it */
	self->joined_id = g_signal_connect(server, "player-joined", G_CALLBACK(on_player_joined), self);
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
			/* never lost: the realm runs the defaults and every save writes the section back as stored */
			g_warning("online server: the stored raids are refused (kept as stored): %s", error->message);
			self->refused = g_variant_ref(section);
			g_clear_error(&error);
		}
	} else if (!g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_warning("online server: the raids' record: %s", error->message);
	}
	return self;
}

gdouble
lf_server_raids_get_presence(
	LfServerRaids *self,
	guint          raid,
	const gchar   *account
){
	g_return_val_if_fail(LF_IS_SERVER_RAIDS(self), 0.0);
	g_return_val_if_fail(account != NULL, 0.0);

	return lrg_mmo_tag_board_get_presence(self->board, (guint64)raid, account);
}
