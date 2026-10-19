/*
 * lf-world-bosses.c - rare named bosses in each region on a timer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.4 (docs/events/world-bosses.org).  Our own design.  One
 * record per region the player has been to, a small state machine:
 *
 *   waiting --(timer up)--> stirring --(player near the site)--> standing
 *      ^                                                            |
 *      +---------------------------(killed)-------------------------+
 *
 * A standing boss is an ordinary enemy of the exterior (a dynamic spawn
 * the entity manager remembers and saves), made a champion by #LfFoes
 * and then strengthened here; its record keeps its load id, so a load or
 * a return to the street finds it again (its name is put back on
 * entity-spawned).  Names, kinds, sites and signatures are hashes of the
 * game's seed, the region and the region's cycle.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <libregnum.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BOSSES_DATA_KEY "lf-world-bosses"

#define HOUR (G_GUINT64_CONSTANT(3600))

/* adds spread round the boss */
#define ADD_SPREAD (2.5f)

G_DEFINE_ENUM_TYPE(LfWorldBossState, lf_world_boss_state,
	G_DEFINE_ENUM_VALUE(LF_WORLD_BOSS_STATE_WAITING, "waiting"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_BOSS_STATE_STIRRING, "stirring"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_BOSS_STATE_STANDING, "standing"))

/* --- LfWorldBoss --- */

LfWorldBoss *
lf_world_boss_ref(LfWorldBoss *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_world_boss_unref(LfWorldBoss *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->region_name);
	g_free(self->name);
	g_free(self->near);
	g_free(self->tagged_by);
	g_free(self->signature);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfWorldBoss, lf_world_boss, lf_world_boss_ref, lf_world_boss_unref)

static LfWorldBoss *
boss_new(gint region)
{
	LfWorldBoss *boss;

	boss = g_new0(LfWorldBoss, 1);
	boss->ref_count = 1;
	boss->region = region;
	boss->region_name = g_strdup("");
	boss->name = g_strdup("");
	boss->near = g_strdup("");
	boss->signature = g_strdup("");
	boss->mobile_id = -1;
	boss->site_x = -1;
	boss->site_y = -1;
	boss->phase = 1;
	boss->level = 1;
	return boss;
}

static LfWorldBoss *
boss_copy(const LfWorldBoss *boss)
{
	LfWorldBoss *copy;

	copy = g_new0(LfWorldBoss, 1);
	*copy = *boss;
	copy->ref_count = 1;
	copy->region_name = g_strdup(boss->region_name);
	copy->name = g_strdup(boss->name);
	copy->near = g_strdup(boss->near);
	copy->tagged_by = g_strdup(boss->tagged_by);
	copy->signature = g_strdup(boss->signature);
	return copy;
}

/* --- pure rules --- */

static guint64
mix64(guint64 value)
{
	value += G_GUINT64_CONSTANT(0x9E3779B97F4A7C15);
	value = (value ^ (value >> 30)) * G_GUINT64_CONSTANT(0xBF58476D1CE4E5B9);
	value = (value ^ (value >> 27)) * G_GUINT64_CONSTANT(0x94D049BB133111EB);
	return value ^ (value >> 31);
}

static guint64
boss_hash(
	guint32 seed,
	gint    region,
	guint   cycle,
	guint   salt
){
	return mix64(mix64(((guint64)seed << 24) ^ (guint64)(guint32)region) ^ ((guint64)cycle << 16) ^ salt);
}

/* our own syllables and epithets: no game text */
static const gchar * const name_heads[] = {
	"Vor", "Kal", "Mor", "Ash", "Gral", "Thul", "Zer", "Bram", "Ilth", "Dra", "Skar", "Ven", "Ul", "Har", "Xan",
	"Oth", NULL
};
static const gchar * const name_tails[] = {
	"gath", "dun", "rak", "mire", "thos", "vane", "grim", "loth", "ric", "zul", "brand", "orn", "eth", "ax",
	"mund", "sar", NULL
};
static const gchar * const epithets[] = {
	"the Ashen", "the Unbound", "the Hollow King", "Bonegrinder", "the Last Winter", "of the Black Fen",
	"the Ruinous", "Stormcaller", "the Devourer", "the Grey Tide", "Oathbreaker", "the Pale Hunger",
	"of the Sunken Road", "the Thrice-Burned", "Wyrmheart", "the Gallows Lord", NULL
};

static const gchar *
pick(
	const gchar * const *list,
	guint64              hash
){
	guint n;

	n = g_strv_length((gchar **)list);
	return list[hash % n];
}

gchar *
lf_world_bosses_make_name(
	guint32 seed,
	gint    region,
	guint   cycle
){
	g_autofree gchar *first = NULL;

	first = g_strconcat(pick(name_heads, boss_hash(seed, region, cycle, 1)),
	                    pick(name_tails, boss_hash(seed, region, cycle, 2)), NULL);
	return g_strdup_printf("%s %s", first, pick(epithets, boss_hash(seed, region, cycle, 3)));
}

/* boss kinds by level (data/tables/enemies.yaml mobile ids) */
static const gint bosses_low[] = { 24, 16, 14 };          /* orc warlord, giant, wereboar */
static const gint bosses_mid[] = { 16, 22, 9, 24 };       /* giant, gargoyle, werewolf, orc warlord */
static const gint bosses_high[] = { 22, 32, 34, 30 };     /* gargoyle, lich, dragonling, ancient vampire */
static const gint bosses_top[] = { 33, 31, 30, 34 };      /* ancient lich, Daedra Lord, ancient vampire, dragonling */

gint
lf_world_bosses_pick_mobile(
	guint32 seed,
	gint    region,
	guint   cycle,
	gint    level
){
	guint64 hash;

	hash = boss_hash(seed, region, cycle, 4);
	if (level < 6)
		return bosses_low[hash % G_N_ELEMENTS(bosses_low)];
	if (level < 12)
		return bosses_mid[hash % G_N_ELEMENTS(bosses_mid)];
	if (level < 18)
		return bosses_high[hash % G_N_ELEMENTS(bosses_high)];
	return bosses_top[hash % G_N_ELEMENTS(bosses_top)];
}

void
lf_world_bosses_scale(
	gint     level,
	guint    party_size,
	gdouble *out_health,
	gdouble *out_damage
){
	gint past;
	guint party;

	g_return_if_fail(out_health != NULL && out_damage != NULL);

	past = MAX(level, 1) - 1;
	party = MAX(party_size, 1u) - 1;
	*out_health = (1.0 + 0.05 * (gdouble)past) * (1.0 + 0.9 * (gdouble)party);
	*out_damage = (1.0 + 0.02 * (gdouble)past) * (1.0 + 0.1 * (gdouble)party);
}

guint
lf_world_bosses_phase_for(
	gint health,
	gint max_health
){
	gdouble share;

	if (max_health <= 0)
		return 1;
	share = (gdouble)health / (gdouble)max_health;
	if (share > LF_WORLD_BOSSES_PHASE_TWO)
		return 1;
	if (share > LF_WORLD_BOSSES_PHASE_THREE)
		return 2;
	return 3;
}

gdouble
lf_world_bosses_phase_damage(guint phase)
{
	switch (phase) {
	case 2:
		return 1.25;
	case 3:
		return 1.5;
	default:
		return 1.0;
	}
}

/* --- the object --- */

enum {
	HOOK_POST_UPDATE,
	HOOK_DAMAGE,
	HOOK_DIED,
	HOOK_LOOT,
	HOOK_SPAWNED,
	HOOK_NEW_GAME,
	HOOK_PLAYER_DIED,
	N_HOOKS
};

enum {
	SIGNAL_STIRRED,
	SIGNAL_SPAWNED,
	SIGNAL_PHASE,
	SIGNAL_DEFEATED,
	SIGNAL_ANNOUNCE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfWorldBosses {
	GObject      parent_instance;

	LfSession   *session;       /* weak */
	LfHookBus   *hooks;         /* owned */
	guint        hook_ids[N_HOOKS];

	GHashTable  *bosses;        /* GINT_TO_POINTER(region + 1) -> LfWorldBoss * (mutable, ours) */
	GHashTable  *fallen;        /* guint64 * load id -> LfWorldBoss * copy at its death (until its loot) */
	gboolean     spawning;      /* our own adds and bosses are being spawned */
	LrgMmoLockout *lockout;     /* M19: the weekly loot lockout, in game seconds */
	GHashTable  *mounts;        /* GINT_TO_POINTER(region + 1): the mounts won */
};

G_DEFINE_FINAL_TYPE(LfWorldBosses, lf_world_bosses, G_TYPE_OBJECT)

static void
lf_world_bosses_dispose(GObject *object)
{
	LfWorldBosses *self;
	guint i;

	self = LF_WORLD_BOSSES(object);
	if (self->hooks != NULL) {
		for (i = 0; i < N_HOOKS; i++) {
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
			self->hook_ids[i] = 0;
		}
	}
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_world_bosses_parent_class)->dispose(object);
}

static void
lf_world_bosses_finalize(GObject *object)
{
	LfWorldBosses *self;

	self = LF_WORLD_BOSSES(object);
	g_hash_table_unref(self->bosses);
	g_hash_table_unref(self->fallen);
	g_hash_table_unref(self->mounts);
	g_clear_object(&self->lockout);
	G_OBJECT_CLASS(lf_world_bosses_parent_class)->finalize(object);
}

static void
lf_world_bosses_class_init(LfWorldBossesClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_world_bosses_dispose;
	object_class->finalize = lf_world_bosses_finalize;

	signals[SIGNAL_STIRRED] = g_signal_new("stirred", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                       NULL, G_TYPE_NONE, 1, LF_TYPE_WORLD_BOSS);
	signals[SIGNAL_SPAWNED] = g_signal_new("spawned", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                       NULL, G_TYPE_NONE, 2, LF_TYPE_WORLD_BOSS, LF_TYPE_ENEMY);
	signals[SIGNAL_PHASE] = g_signal_new("phase", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                     NULL, G_TYPE_NONE, 2, LF_TYPE_WORLD_BOSS, G_TYPE_UINT);
	signals[SIGNAL_DEFEATED] = g_signal_new("defeated", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                        NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_WORLD_BOSS);
	signals[SIGNAL_ANNOUNCE] = g_signal_new("announce", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                        NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_world_bosses_init(LfWorldBosses *self)
{
	self->bosses = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                     (GDestroyNotify)lf_world_boss_unref);
	self->fallen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
	                                     (GDestroyNotify)lf_world_boss_unref);
	self->mounts = g_hash_table_new(g_direct_hash, g_direct_equal);
	/* the weekly lockout counts game seconds: a week of the game's own clock */
	self->lockout = lrg_mmo_lockout_new(NULL, LRG_RESET_PERIOD_WEEKLY);
}

/* --- helpers --- */

static LfConfig *
config_of(LfWorldBosses *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gint
option_int(
	LfWorldBosses *self,
	const gchar   *name,
	gint           fallback
){
	LfConfig *config;
	gint value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static gboolean
option_bool(
	LfWorldBosses *self,
	const gchar   *name,
	gboolean       fallback
){
	LfConfig *config;
	gboolean value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static gdouble
option_double(
	LfWorldBosses *self,
	const gchar   *name,
	gdouble        fallback
){
	LfConfig *config;
	gdouble value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static guint64
now_of(LfWorldBosses *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? lf_world_time_to_seconds(clock) : 0;
}

static LfEntity *
player_of(LfWorldBosses *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static gint
player_level(LfWorldBosses *self)
{
	LfEntity *player;

	player = player_of(self);
	return player != NULL ? MAX(1, lf_entity_get_level(player)) : 1;
}

static LfWorld *
world_of(LfWorldBosses *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

static LfWorldBoss *
record_of(
	LfWorldBosses *self,
	gint           region
){
	return (LfWorldBoss *)g_hash_table_lookup(self->bosses, GINT_TO_POINTER(region + 1));
}

static void
announce(
	LfWorldBosses *self,
	const gchar   *text
){
	g_message("world bosses: %s", text);
	g_signal_emit(self, signals[SIGNAL_ANNOUNCE], 0, text);
}

static gint
player_region(LfWorldBosses *self)
{
	LfWorld *world;
	LfLocation *location;
	gint map_x;
	gint map_y;
	gint region;

	world = world_of(self);
	if (world == NULL || !lf_world_get_map_pixel(world, &map_x, &map_y))
		return -1;
	region = lf_maps_file_get_region_for_map_pixel(lf_world_get_maps(world), map_x, map_y);
	if (region >= 0)
		return region;
	location = lf_world_get_location(world);
	return location != NULL ? (gint)lf_location_get_region_index(location) : -1;
}

static void
emit_boss_hook(
	LfWorldBosses     *self,
	LfHookPoint        point,
	const LfWorldBoss *boss,
	LfEnemy           *enemy
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(point);
	if (enemy != NULL)
		lf_hook_event_set_subject(event, G_OBJECT(enemy));
	lf_hook_event_set_int(event, "region", boss->region);
	lf_hook_event_set_string(event, "region-name", boss->region_name);
	lf_hook_event_set_string(event, "name", boss->name);
	lf_hook_event_set_int(event, "mobile-id", boss->mobile_id);
	lf_hook_event_set_int(event, "level", boss->level);
	lf_hook_event_set_int(event, "load-id", (gint64)boss->load_id);
	lf_hook_event_set_int(event, "site-x", boss->site_x);
	lf_hook_event_set_int(event, "site-y", boss->site_y);
	lf_hook_event_set_string(event, "near", boss->near);
	lf_hook_event_set_int(event, "party-size", option_int(self, "world-bosses-party-size", 1));
	lf_hook_event_set_string(event, "signature", boss->signature);
	if (point == LF_HOOK_WORLD_BOSS_DEFEATED) {
		lf_hook_event_set_string(event, "tagged-by", boss->tagged_by != NULL ? boss->tagged_by : "");
		lf_hook_event_set_int(event, "defeats", boss->defeats);
	}
	lf_hook_bus_emit(self->hooks, event);
}

/* the region's record, made on the first visit with its first timer */
static LfWorldBoss *
ensure_record(
	LfWorldBosses *self,
	gint           region
){
	g_autoptr(LfRegion) decoded = NULL;
	LfWorldBoss *boss;
	LfWorld *world;
	guint64 interval;

	boss = record_of(self, region);
	if (boss != NULL || region < 0)
		return boss;
	boss = boss_new(region);
	world = world_of(self);
	if (world != NULL)
		decoded = lf_maps_file_get_region(lf_world_get_maps(world), (guint)region, NULL);
	if (decoded != NULL) {
		g_free(boss->region_name);
		boss->region_name = g_strdup(lf_region_get_name(decoded));
	}
	/* the first boss of a region stirs within a quarter of the interval */
	interval = (guint64)MAX(1, option_int(self, "world-bosses-interval-hours", 120)) * HOUR;
	boss->next_spawn = now_of(self) +
	                   boss_hash(lf_session_get_seed(self->session), region, 0, 5) % MAX(interval / 4, HOUR);
	g_hash_table_replace(self->bosses, GINT_TO_POINTER(region + 1), boss);
	return boss;
}

/*
 * choose_site:
 * A wilderness map pixel 2 .. 4 pixels from one of the region's
 * locations (a hash of the seed, the region and the cycle picks both):
 * no location of its own, in the region when the region map says so;
 * when no candidate is in the region (a map without regions) the first
 * empty one serves.
 */
static gboolean
choose_site(
	LfWorldBosses *self,
	LfWorldBoss   *boss,
	GError       **error
){
	g_autoptr(LfRegion) decoded = NULL;
	const LfLocationSummary *summaries;
	const LfLocationSummary *town;
	LfMapsFile *maps;
	LfWorld *world;
	guint32 seed;
	gint fallback[2] = { -1, -1 };
	guint n;
	guint attempt;

	world = world_of(self);
	if (world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no world for a boss site");
		return FALSE;
	}
	maps = lf_world_get_maps(world);
	decoded = lf_maps_file_get_region(maps, (guint)boss->region, error);
	if (decoded == NULL)
		return FALSE;
	summaries = lf_region_get_locations(decoded, &n);
	if (n == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "region %d has no locations for a boss site",
		            boss->region);
		return FALSE;
	}
	seed = lf_session_get_seed(self->session);
	town = &summaries[boss_hash(seed, boss->region, boss->cycle, 6) % n];
	for (attempt = 0; attempt < 24; attempt++) {
		guint64 hash;
		gint dx;
		gint dy;
		gint x;
		gint y;

		hash = boss_hash(seed, boss->region, boss->cycle, 100 + attempt);
		dx = 2 + (gint)(hash % 3);
		dy = 2 + (gint)((hash >> 8) % 3);
		x = town->map_pixel_x + ((hash >> 16) & 1 ? dx : -dx);
		y = town->map_pixel_y + ((hash >> 17) & 1 ? dy : -dy);
		if (x < 0 || y < 0 || x >= 1000 || y >= 500)
			continue;
		if (lf_maps_file_find_location_at_map_pixel(maps, x, y, NULL, NULL, NULL))
			continue;
		if (fallback[0] < 0) {
			fallback[0] = x;
			fallback[1] = y;
		}
		if (lf_maps_file_get_region_for_map_pixel(maps, x, y) == boss->region) {
			fallback[0] = x;
			fallback[1] = y;
			break;
		}
	}
	if (fallback[0] < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no wilderness near %s for a boss", town->name);
		return FALSE;
	}
	boss->site_x = fallback[0];
	boss->site_y = fallback[1];
	g_free(boss->near);
	boss->near = g_strdup(town->name);
	return TRUE;
}

/* two strings of a strv, for qsort() */
static int
compare_ids(
	const void *a,
	const void *b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

/* the region's legendary ids, sorted, for a stable signature pick */
static gchar *
pick_signature(
	LfWorldBosses *self,
	LfWorldBoss   *boss
){
	g_auto(GStrv) ids = NULL;
	LfGear *gear;
	guint n;

	gear = lf_gear_get_for_session(self->session);
	if (gear == NULL)
		return g_strdup("");
	ids = lf_gear_table_get_legendary_ids(lf_gear_get_table(gear));
	n = ids != NULL ? g_strv_length(ids) : 0;
	if (n == 0)
		return g_strdup("");
	qsort(ids, n, sizeof(gchar *), compare_ids);
	return g_strdup(ids[boss_hash(lf_session_get_seed(self->session), boss->region, boss->cycle, 7) % n]);
}

/* the boss of the region's cycle: its name, kind, level, site */
static gboolean
stir(
	LfWorldBosses *self,
	LfWorldBoss   *boss,
	GError       **error
){
	g_autofree gchar *text = NULL;
	g_autoptr(LfWorldBoss) snapshot = NULL;
	guint32 seed;

	if (!choose_site(self, boss, error))
		return FALSE;
	seed = lf_session_get_seed(self->session);
	boss->level = player_level(self);
	g_free(boss->name);
	boss->name = lf_world_bosses_make_name(seed, boss->region, boss->cycle);
	boss->mobile_id = lf_world_bosses_pick_mobile(seed, boss->region, boss->cycle, boss->level);
	g_free(boss->signature);
	boss->signature = pick_signature(self, boss);
	boss->state = LF_WORLD_BOSS_STATE_STIRRING;
	boss->phase = 1;
	boss->load_id = 0;
	g_clear_pointer(&boss->tagged_by, g_free);
	text = g_strdup_printf("%s stirs in the wilds near %s", boss->name, boss->near);
	announce(self, text);
	snapshot = boss_copy(boss);
	g_signal_emit(self, signals[SIGNAL_STIRRED], 0, snapshot);
	return TRUE;
}

/* the champion of a boss record at @feet */
static LfEnemy *
stand_up(
	LfWorldBosses *self,
	LfWorldBoss   *boss,
	const gfloat  *feet,
	GError       **error
){
	g_autoptr(LfWorldBoss) snapshot = NULL;
	g_autofree gchar *text = NULL;
	LfEntityManager *entities;
	LfEntity *player;
	LfEntity *entity;
	LfEnemy *enemy;
	LfFoes *foes;
	gdouble health;
	gdouble damage;
	gint base;
	gint value;

	entities = lf_session_get_entities(self->session);
	if (entities == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no entities to stand a boss among");
		return NULL;
	}
	self->spawning = TRUE;
	enemy = lf_entity_manager_spawn_enemy(entities, boss->mobile_id, feet, error);
	self->spawning = FALSE;
	if (enemy == NULL)
		return NULL;
	entity = LF_ENTITY(enemy);
	base = lf_entity_get_max_health(entity);

	/* --- a champion with two powers (three from level 12), then a boss --- */
	foes = lf_foes_get_for_session(self->session);
	if (foes != NULL && lf_enemy_get_rank(enemy) == LF_FOE_RANK_PLAIN)
		lf_foes_promote(foes, enemy, LF_FOE_RANK_CHAMPION,
		                boss->level >= 12 ? (1u << LF_FOE_AFFIX_SUMMONER) | (1u << LF_FOE_AFFIX_SHIELDING) |
		                                    (1u << LF_FOE_AFFIX_FIRE_AURA)
		                                  : (1u << LF_FOE_AFFIX_SHIELDING) | (1u << LF_FOE_AFFIX_SWIFT));
	if (lf_enemy_get_rank(enemy) == LF_FOE_RANK_PLAIN)
		lf_enemy_set_rank(enemy, LF_FOE_RANK_CHAMPION, 1u << LF_FOE_AFFIX_SHIELDING, 1.0);
	lf_world_bosses_scale(boss->level, (guint)option_int(self, "world-bosses-party-size", 1), &health, &damage);
	value = (gint)CLAMP(round((gdouble)base * option_double(self, "world-bosses-health", 8.0) * health), 1.0,
	                    1000000.0);
	lf_entity_set_max_health(entity, value);
	lf_entity_set_health(entity, value);
	lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
	                  option_double(self, "world-bosses-damage", 1.5) * damage);
	lf_entity_set_name(entity, boss->name);
	lf_enemy_set_hostile(enemy, TRUE);
	player = player_of(self);
	if (player != NULL && lf_enemy_get_ai(enemy) != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(enemy), player);

	boss->state = LF_WORLD_BOSS_STATE_STANDING;
	boss->load_id = lf_entity_get_load_id(entity);
	boss->phase = 1;
	emit_boss_hook(self, LF_HOOK_WORLD_BOSS_SPAWNED, boss, enemy);
	text = g_strdup_printf("%s has risen near %s!", boss->name, boss->near);
	announce(self, text);
	snapshot = boss_copy(boss);
	g_signal_emit(self, signals[SIGNAL_SPAWNED], 0, snapshot, enemy);
	return enemy;
}

/* the boss's entity in the active space, NULL elsewhere */
static LfEnemy *
boss_entity(
	LfWorldBosses     *self,
	const LfWorldBoss *boss
){
	LfEntityManager *entities;
	LfEntity *entity;

	if (boss->load_id == 0 || self->session == NULL)
		return NULL;
	entities = lf_session_get_entities(self->session);
	entity = entities != NULL ? lf_entity_manager_find(entities, boss->load_id) : NULL;
	return entity != NULL && LF_IS_ENEMY(entity) ? LF_ENEMY(entity) : NULL;
}

/* the phase change of a standing boss: harder blows, adds */
static void
check_phase(
	LfWorldBosses *self,
	LfWorldBoss   *boss,
	LfEnemy       *enemy
){
	g_autoptr(LfWorldBoss) snapshot = NULL;
	g_autofree gchar *text = NULL;
	LfEntityManager *entities;
	LfEntity *entity;
	LfEntity *player;
	gdouble base_damage;
	gdouble health;
	gdouble damage;
	gfloat feet[3];
	guint phase;
	guint adds;
	guint i;

	entity = LF_ENTITY(enemy);
	if (lf_entity_is_dead(entity))
		return;
	phase = lf_world_bosses_phase_for(lf_entity_get_health(entity), lf_entity_get_max_health(entity));
	if (phase <= boss->phase)
		return;
	boss->phase = phase;
	lf_world_bosses_scale(boss->level, (guint)option_int(self, "world-bosses-party-size", 1), &health, &damage);
	base_damage = option_double(self, "world-bosses-damage", 1.5) * damage;
	lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
	                  base_damage * lf_world_bosses_phase_damage(phase));

	/* --- the adds: the kind of its first phase's company --- */
	adds = (guint)option_int(self, "world-bosses-adds", 2);
	entities = lf_session_get_entities(self->session);
	player = player_of(self);
	lf_entity_get_position(entity, feet);
	for (i = 0; entities != NULL && i < adds; i++) {
		gfloat angle;
		gfloat at[3];
		LfEnemy *add;

		angle = (gfloat)i * 2.0f * (gfloat)G_PI / (gfloat)MAX(adds, 1u) + (gfloat)phase;
		at[0] = feet[0] + cosf(angle) * ADD_SPREAD;
		at[1] = feet[1];
		at[2] = feet[2] + sinf(angle) * ADD_SPREAD;
		self->spawning = TRUE;
		add = lf_entity_manager_spawn_enemy(entities, boss->level < 12 ? 7 : 15, at, NULL);
		self->spawning = FALSE;
		if (add == NULL)
			continue;
		lf_enemy_set_summoner(add, boss->load_id);
		lf_enemy_set_hostile(add, TRUE);
		if (player != NULL && lf_enemy_get_ai(add) != NULL)
			lf_enemy_ai_set_target(lf_enemy_get_ai(add), player);
	}
	text = g_strdup_printf(phase == 2 ? "%s calls for aid!" : "%s rages!", boss->name);
	announce(self, text);
	snapshot = boss_copy(boss);
	g_signal_emit(self, signals[SIGNAL_PHASE], 0, snapshot, phase);
}

/* --- the leash --- */

/* the ground of a boss's site, where it stood up; FALSE while its pixel is not loaded */
static gboolean
site_feet(
	LfWorldBosses     *self,
	const LfWorldBoss *boss,
	gfloat            *feet
){
	LfOverworld *overworld;
	LfWorld *world;

	world = world_of(self);
	overworld = world != NULL ? lf_world_get_overworld(world) : NULL;
	return overworld != NULL && lf_overworld_is_pixel_loaded(overworld, boss->site_x, boss->site_y) &&
	       lf_overworld_get_map_pixel_start(overworld, boss->site_x, boss->site_y, feet);
}

gboolean
lf_world_bosses_leash_boss(
	LfWorldBosses *self,
	gint           region
){
	g_autofree gchar *text = NULL;
	LfEntityManager *entities;
	LfWorldBoss *boss;
	LfEnemy *enemy;
	LfEntity *entity;
	gdouble health;
	gdouble damage;
	gfloat feet[3];
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), FALSE);

	boss = record_of(self, region);
	if (boss == NULL || boss->state != LF_WORLD_BOSS_STATE_STANDING)
		return FALSE;
	enemy = boss_entity(self, boss);
	if (enemy == NULL || lf_entity_is_dead(LF_ENTITY(enemy)) || !site_feet(self, boss, feet))
		return FALSE;
	entity = LF_ENTITY(enemy);

	/* --- the adds it called leave with the fight --- */
	entities = lf_session_get_entities(self->session);
	for (i = lf_entity_manager_get_count(entities); i > 0; i--) {
		LfEntity *other;

		other = lf_entity_manager_get_entity(entities, i - 1);
		if (other != NULL && other != entity && LF_IS_ENEMY(other) &&
		    lf_enemy_get_summoner(LF_ENEMY(other)) == boss->load_id)
			lf_entity_manager_remove(entities, other);
	}

	/* --- the boss itself: home, whole, first phase, forgetting the fight --- */
	lf_entity_set_position(entity, feet);
	lf_entity_set_health(entity, lf_entity_get_max_health(entity));
	lf_world_bosses_scale(boss->level, (guint)option_int(self, "world-bosses-party-size", 1), &health, &damage);
	lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
	                  option_double(self, "world-bosses-damage", 1.5) * damage);
	if (lf_enemy_get_ai(enemy) != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(enemy), NULL);
	boss->phase = 1;
	g_clear_pointer(&boss->tagged_by, g_free);
	text = g_strdup_printf("%s breaks off and returns to its lair.", boss->name);
	announce(self, text);
	return TRUE;
}

/* a standing boss drawn too far from its site breaks off (world-bosses.leash) */
static void
check_leash(
	LfWorldBosses *self,
	LfWorldBoss   *boss,
	LfEnemy       *enemy
){
	gfloat feet[3];
	gfloat at[3];
	gdouble leash;
	gfloat dx;
	gfloat dz;

	leash = option_double(self, "world-bosses-leash", 150.0);
	if (leash <= 0.0 || lf_entity_is_dead(LF_ENTITY(enemy)) || !site_feet(self, boss, feet))
		return;
	lf_entity_get_position(LF_ENTITY(enemy), at);
	dx = at[0] - feet[0];
	dz = at[2] - feet[2];
	if ((gdouble)(dx * dx + dz * dz) > leash * leash)
		(void)lf_world_bosses_leash_boss(self, boss->region);
}

/* the player's death resets every standing boss: the fight is over */
static gboolean
on_player_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldBosses *self;
	g_autoptr(GList) regions = NULL;
	GHashTableIter iter;
	gpointer value;
	GList *node;

	(void)event;
	self = LF_WORLD_BOSSES(user_data);
	/* the table is not changed by a reset, but collect the regions first anyway */
	g_hash_table_iter_init(&iter, self->bosses);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((LfWorldBoss *)value)->state == LF_WORLD_BOSS_STATE_STANDING)
			regions = g_list_prepend(regions, GINT_TO_POINTER(((LfWorldBoss *)value)->region + 1));
	for (node = regions; node != NULL; node = node->next)
		(void)lf_world_bosses_leash_boss(self, GPOINTER_TO_INT(node->data) - 1);
	return FALSE;
}

/* --- the update --- */

void
lf_world_bosses_update(LfWorldBosses *self)
{
	LfWorldBoss *boss;
	LfOverworld *overworld;
	LfWorld *world;
	LfEnemy *enemy;
	gint region;
	gint map_x;
	gint map_y;
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_WORLD_BOSSES(self));

	world = world_of(self);
	if (self->session == NULL || world == NULL)
		return;

	/* the standing bosses of the active space change phase */
	g_hash_table_iter_init(&iter, self->bosses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		boss = (LfWorldBoss *)value;
		if (boss->state != LF_WORLD_BOSS_STATE_STANDING)
			continue;
		enemy = boss_entity(self, boss);
		if (enemy != NULL) {
			check_phase(self, boss, enemy);
			check_leash(self, boss, enemy);
		}
	}

	if (!lf_world_bosses_is_enabled(self))
		return;

	/* the player's region gets its record; waiting: the timer */
	region = player_region(self);
	boss = ensure_record(self, region);
	if (boss != NULL && boss->state == LF_WORLD_BOSS_STATE_WAITING && now_of(self) >= boss->next_spawn) {
		g_autoptr(GError) error = NULL;

		if (!stir(self, boss, &error)) {
			/* try again in an hour of game time */
			boss->next_spawn = now_of(self) + HOUR;
			g_message("world bosses: region %d: %s", region, error->message);
		}
	}

	/* stirring: any boss stands up when the player is near its site
	 * outside (a site may lie where the region map says nothing) */
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR || !lf_world_get_map_pixel(world, &map_x, &map_y))
		return;
	overworld = lf_world_get_overworld(world);
	if (overworld == NULL)
		return;
	g_hash_table_iter_init(&iter, self->bosses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autoptr(GError) error = NULL;
		gfloat feet[3];

		boss = (LfWorldBoss *)value;
		if (boss->state != LF_WORLD_BOSS_STATE_STIRRING ||
		    ABS(map_x - boss->site_x) > LF_WORLD_BOSSES_SITE_RANGE ||
		    ABS(map_y - boss->site_y) > LF_WORLD_BOSSES_SITE_RANGE ||
		    !lf_overworld_is_pixel_loaded(overworld, boss->site_x, boss->site_y))
			continue;
		if (lf_overworld_get_map_pixel_start(overworld, boss->site_x, boss->site_y, feet) &&
		    stand_up(self, boss, feet, &error) == NULL && error != NULL)
			g_message("world bosses: %s: %s", boss->name, error->message);
		/* one at a time: the table may not change under the iterator */
		break;
	}
}

/* --- hooks --- */

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_world_bosses_update(LF_WORLD_BOSSES(user_data));
	return FALSE;
}

/* the first hurt tags a standing boss: offline the player is "solo" */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldBosses *self;
	LfEntity *player;
	GObject *subject;
	gint region;

	self = LF_WORLD_BOSSES(user_data);
	subject = (GObject *)lf_hook_event_get_subject(event);
	player = player_of(self);
	if (subject == NULL || !LF_IS_ENEMY(subject) || player == NULL ||
	    !lf_hook_event_has_field(event, "attacker-load-id") ||
	    (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0) != lf_entity_get_load_id(player))
		return FALSE;
	region = lf_world_bosses_find(self, lf_entity_get_load_id(LF_ENTITY(subject)));
	if (region >= 0)
		lf_world_bosses_tag(self, region, LF_WORLD_BOSSES_SOLO);
	return FALSE;
}

static gboolean
on_died(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfWorldBoss) snapshot = NULL;
	g_autofree gchar *text = NULL;
	LfWorldBosses *self;
	LfWorldBoss *boss;
	guint64 *key;
	guint64 load_id;
	gint region;

	self = LF_WORLD_BOSSES(user_data);
	load_id = (guint64)lf_hook_event_get_int(event, "load-id", 0);
	region = lf_world_bosses_find(self, load_id);
	if (region < 0)
		return FALSE;
	boss = record_of(self, region);
	boss->defeats++;
	snapshot = boss_copy(boss);
	/* its body's loot still to come knows who it was */
	key = g_new(guint64, 1);
	*key = load_id;
	g_hash_table_replace(self->fallen, key, lf_world_boss_ref(snapshot));

	boss->state = LF_WORLD_BOSS_STATE_WAITING;
	boss->load_id = 0;
	boss->cycle++;
	boss->phase = 1;
	boss->next_spawn = now_of(self) + (guint64)MAX(1, option_int(self, "world-bosses-interval-hours", 120)) * HOUR;
	emit_boss_hook(self, LF_HOOK_WORLD_BOSS_DEFEATED, snapshot,
	               LF_IS_ENEMY(lf_hook_event_get_subject(event)) ? LF_ENEMY(lf_hook_event_get_subject(event)) : NULL);
	text = g_strdup_printf("%s has fallen!", snapshot->name);
	announce(self, text);
	g_signal_emit(self, signals[SIGNAL_DEFEATED], 0, snapshot);
	return FALSE;
}

/*
 * roll_mount:
 * The boss's rare mount (M19): world-bosses.mount-chance per mille of the
 * kills that pay, once per region: a horse in one of the rarest coats
 * named for the boss, added to the player's stable.  With steeds off
 * there is no stable: the mount is not won (nothing is marked) and the
 * log says so.
 */
static void
roll_mount(
	LfWorldBosses *self,
	LfWorldBoss   *boss
){
	g_autoptr(LfSteed) horse = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *mount = NULL;
	g_autofree gchar *text = NULL;
	LfRandom *random;
	LfSteeds *steeds;
	const gchar *coat;
	gint coat_value;
	gint chance;

	chance = option_int(self, "world-bosses-mount-chance", 50);
	random = lf_session_get_random(self->session);
	if (chance <= 0 || random == NULL || g_hash_table_contains(self->mounts, GINT_TO_POINTER(boss->region + 1)))
		return;
	if (lf_random_range(random, 0, 1000) >= chance)
		return;
	steeds = lf_steeds_get_for_session(self->session);
	if (steeds == NULL || !lf_steeds_is_enabled(steeds)) {
		g_message("world bosses: %s's mount is not won: steeds are off", boss->name);
		return;
	}
	mount = lf_server_raids_make_mount(boss->name, boss->region, &coat);
	if (!lf_enum_from_nick(LF_TYPE_HORSE_COAT, coat, &coat_value))
		coat_value = LF_HORSE_COAT_WHITE;
	horse = lf_steed_new_horse(mount, (LfHorseCoat)coat_value);
	if (lf_steeds_add(steeds, horse, &error) == 0) {
		g_message("world bosses: %s's mount is not won: %s", boss->name, error->message);
		return;
	}
	g_hash_table_add(self->mounts, GINT_TO_POINTER(boss->region + 1));
	text = g_strdup_printf("%s drops %s: a rare charger joins your stable!", boss->name, mount);
	announce(self, text);
}

/*
 * on_loot:
 * A boss's body (before gear tiers roll, priority -1500): two more
 * pieces for the tiers to roll as a boss's, and the signature legendary
 * on the region's first kill, then at world-bosses.signature-chance.
 */
static gboolean
on_loot(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldBosses *self;
	LfItemTemplateTable *templates;
	LfItemCollection *items;
	LfContainer *container;
	LfWorldBoss *boss;
	LfRandom *random;
	LfEntity *player;
	LfGear *gear;
	guint64 load_id;
	gint region;
	gint chance;
	gboolean locked;

	self = LF_WORLD_BOSSES(user_data);
	if (g_strcmp0(lf_hook_event_get_string(event, "kind"), "corpse") != 0 ||
	    !LF_IS_CONTAINER(lf_hook_event_get_subject(event)))
		return FALSE;
	load_id = (guint64)lf_hook_event_get_int(event, "load-id", 0);
	boss = (LfWorldBoss *)g_hash_table_lookup(self->fallen, &load_id);
	region = boss == NULL ? lf_world_bosses_find(self, load_id) : boss->region;
	if (boss == NULL)
		boss = region >= 0 ? record_of(self, region) : NULL;
	if (boss == NULL)
		return FALSE;
	lf_world_boss_ref(boss);

	container = LF_CONTAINER(lf_hook_event_get_subject(event));
	items = lf_container_get_items(container);
	templates = lf_session_get_item_templates(self->session);
	random = lf_session_get_random(self->session);
	player = player_of(self);
	if (templates != NULL && random != NULL) {
		g_autoptr(LfItem) weapon = NULL;
		g_autoptr(LfItem) armor = NULL;
		LfMobileGender gender;

		gender = player != NULL ? lf_entity_get_gender(player) : LF_MOBILE_GENDER_MALE;
		weapon = lf_item_builder_create_random_weapon(templates, boss->level, gender, random);
		armor = lf_item_builder_create_random_armor(templates, boss->level, gender, random);
		if (weapon != NULL)
			lf_item_collection_add(items, weapon);
		if (armor != NULL)
			lf_item_collection_add(items, armor);
	}

	/*
	 * The weekly lockout (M19): the signature and the mount pay once per
	 * region per game week; a kill in the same week drops the body's pieces
	 * above and nothing more.
	 */
	locked = FALSE;
	if (option_bool(self, "world-bosses-weekly-lockout", FALSE)) {
		g_autofree gchar *key = NULL;

		key = lf_server_raids_lockout_key(LF_RAID_KIND_WORLD_BOSS, boss->region);
		if (!lrg_mmo_lockout_lock(self->lockout, LF_WORLD_BOSSES_SOLO, key, (gint64)now_of(self))) {
			g_autofree gchar *text = NULL;

			locked = TRUE;
			text = g_strdup_printf("%s's hoard is out of your reach until the week turns.", boss->name);
			announce(self, text);
		}
	}
	if (!locked)
		roll_mount(self, boss);

	/* the signature: the region's first kill, then the chance */
	chance = option_int(self, "world-bosses-signature-chance", 250);
	gear = lf_gear_get_for_session(self->session);
	if (!locked && gear != NULL && templates != NULL && boss->signature != NULL && *boss->signature != '\0' &&
	    (boss->defeats <= 1 || (random != NULL && lf_random_range(random, 0, 1000) < chance))) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfItem) legendary = NULL;

		legendary = lf_gear_create_legendary(gear, templates, boss->signature, MAX(boss->level, 1) + 5, &error);
		if (legendary != NULL)
			lf_item_collection_add(items, legendary);
		else
			g_message("world bosses: the signature of %s: %s", boss->name, error->message);
	}
	g_hash_table_remove(self->fallen, &load_id);
	lf_world_boss_unref(boss);
	return FALSE;
}

/* a standing boss restored (a load, back to the street) is still named */
static gboolean
on_spawned(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldBosses *self;
	LfWorldBoss *boss;
	GObject *subject;
	gint region;

	self = LF_WORLD_BOSSES(user_data);
	subject = (GObject *)lf_hook_event_get_subject(event);
	if (self->spawning || subject == NULL || !LF_IS_ENEMY(subject))
		return FALSE;
	region = lf_world_bosses_find(self, lf_entity_get_load_id(LF_ENTITY(subject)));
	if (region < 0)
		return FALSE;
	boss = record_of(self, region);
	lf_entity_set_name(LF_ENTITY(subject), boss->name);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_world_bosses_reset(LF_WORLD_BOSSES(user_data));
	return FALSE;
}

/* --- the save section --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_world_bosses_save_state(LF_WORLD_BOSSES(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	if (!lf_world_bosses_restore_state(LF_WORLD_BOSSES(user_data), state, &local))
		g_message("world bosses: save section skipped: %s", local->message);
	return TRUE;
}

static gint
compare_ints(
	gconstpointer a,
	gconstpointer b
){
	return *(const gint *)a - *(const gint *)b;
}

GVariant *
lf_world_bosses_save_state(LfWorldBosses *self)
{
	GVariantBuilder bosses;
	GVariantBuilder mounts;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), NULL);

	g_variant_builder_init(&bosses, G_VARIANT_TYPE("aa{sv}"));
	g_hash_table_iter_init(&iter, self->bosses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		const LfWorldBoss *boss;
		GVariantDict one;

		boss = (const LfWorldBoss *)value;
		g_variant_dict_init(&one, NULL);
		g_variant_dict_insert(&one, "region", "i", (gint32)boss->region);
		g_variant_dict_insert(&one, "region-name", "s", boss->region_name);
		g_variant_dict_insert(&one, "state", "s", lf_enum_to_nick(LF_TYPE_WORLD_BOSS_STATE, (gint)boss->state));
		g_variant_dict_insert(&one, "cycle", "u", boss->cycle);
		g_variant_dict_insert(&one, "name", "s", boss->name);
		g_variant_dict_insert(&one, "mobile-id", "i", (gint32)boss->mobile_id);
		g_variant_dict_insert(&one, "level", "i", (gint32)boss->level);
		g_variant_dict_insert(&one, "site-x", "i", (gint32)boss->site_x);
		g_variant_dict_insert(&one, "site-y", "i", (gint32)boss->site_y);
		g_variant_dict_insert(&one, "near", "s", boss->near);
		g_variant_dict_insert(&one, "next-spawn", "t", boss->next_spawn);
		g_variant_dict_insert(&one, "load-id", "t", boss->load_id);
		g_variant_dict_insert(&one, "phase", "u", boss->phase);
		g_variant_dict_insert(&one, "defeats", "u", boss->defeats);
		g_variant_dict_insert(&one, "tagged-by", "s", boss->tagged_by != NULL ? boss->tagged_by : "");
		g_variant_dict_insert(&one, "signature", "s", boss->signature);
		g_variant_builder_add_value(&bosses, g_variant_dict_end(&one));
	}
	g_variant_builder_init(&mounts, G_VARIANT_TYPE("ai"));
	{
		g_autoptr(GArray) regions = NULL;
		guint i;

		regions = g_array_new(FALSE, FALSE, sizeof(gint));
		g_hash_table_iter_init(&iter, self->mounts);
		while (g_hash_table_iter_next(&iter, &value, NULL)) {
			gint region;

			region = GPOINTER_TO_INT(value) - 1;
			g_array_append_val(regions, region);
		}
		g_array_sort(regions, compare_ints);
		for (i = 0; i < regions->len; i++)
			g_variant_builder_add(&mounts, "i", (gint32)g_array_index(regions, gint, i));
	}
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "bosses", g_variant_builder_end(&bosses));
	{
		/* a full reference: the dictionary takes its own */
		g_autoptr(GVariant) lockouts = lrg_mmo_lockout_to_variant(self->lockout);

		g_variant_dict_insert_value(&dict, "lockouts", lockouts);
	}
	g_variant_dict_insert_value(&dict, "mounts", g_variant_builder_end(&mounts));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static gboolean
need(
	GVariant     *dict,
	const gchar  *key,
	const gchar  *format,
	gpointer      out,
	GError      **error
){
	if (g_variant_lookup(dict, key, format, out))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world bosses state: \"%s\" missing or not %s", key,
	            format);
	return FALSE;
}

gboolean
lf_world_bosses_restore_state(
	LfWorldBosses  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GHashTable) bosses = NULL;
	g_autoptr(GHashTable) mounts = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GVariant) lockouts = NULL;
	g_autoptr(GVariant) list_mounts = NULL;
	g_autoptr(LrgMmoLockout) probe = NULL;
	GVariantIter iter;
	GVariant *child;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world bosses state: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	list = g_variant_lookup_value(state, "bosses", G_VARIANT_TYPE("aa{sv}"));
	if (list == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world bosses state: \"bosses\" missing or mistyped");
		return FALSE;
	}
	bosses = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, (GDestroyNotify)lf_world_boss_unref);
	g_variant_iter_init(&iter, list);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) one = child;
		g_autoptr(LfWorldBoss) boss = NULL;
		const gchar *text;
		const gchar *nick;
		gint32 region;
		gint32 number;
		gint state_value;

		if (!need(one, "region", "i", &region, error))
			return FALSE;
		if (region < 0 || g_hash_table_contains(bosses, GINT_TO_POINTER(region + 1))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world bosses state: region %d is bad or twice",
			            region);
			return FALSE;
		}
		boss = boss_new(region);
		if (!need(one, "state", "&s", &nick, error))
			return FALSE;
		if (!lf_enum_from_nick(LF_TYPE_WORLD_BOSS_STATE, nick, &state_value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world bosses state: unknown state \"%s\"", nick);
			return FALSE;
		}
		boss->state = (LfWorldBossState)state_value;
		if (!need(one, "region-name", "&s", &text, error))
			return FALSE;
		g_free(boss->region_name);
		boss->region_name = g_strdup(text);
		if (!need(one, "name", "&s", &text, error))
			return FALSE;
		g_free(boss->name);
		boss->name = g_strdup(text);
		if (!need(one, "near", "&s", &text, error))
			return FALSE;
		g_free(boss->near);
		boss->near = g_strdup(text);
		if (!need(one, "signature", "&s", &text, error))
			return FALSE;
		g_free(boss->signature);
		boss->signature = g_strdup(text);
		if (!need(one, "tagged-by", "&s", &text, error))
			return FALSE;
		boss->tagged_by = *text != '\0' ? g_strdup(text) : NULL;
		if (!need(one, "cycle", "u", &boss->cycle, error) || !need(one, "next-spawn", "t", &boss->next_spawn, error) ||
		    !need(one, "load-id", "t", &boss->load_id, error) || !need(one, "phase", "u", &boss->phase, error) ||
		    !need(one, "defeats", "u", &boss->defeats, error))
			return FALSE;
		if (!need(one, "mobile-id", "i", &number, error))
			return FALSE;
		boss->mobile_id = number;
		if (!need(one, "level", "i", &number, error))
			return FALSE;
		boss->level = MAX(1, number);
		if (!need(one, "site-x", "i", &number, error))
			return FALSE;
		boss->site_x = number;
		if (!need(one, "site-y", "i", &number, error))
			return FALSE;
		boss->site_y = number;
		if (boss->phase < 1 || boss->phase > 3 ||
		    (boss->state != LF_WORLD_BOSS_STATE_WAITING && boss->mobile_id < 0)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "world bosses state: region %d: phase %u or kind %d out of range", region, boss->phase,
			            boss->mobile_id);
			return FALSE;
		}
		if (boss->state != LF_WORLD_BOSS_STATE_STANDING)
			boss->load_id = 0;
		g_hash_table_replace(bosses, GINT_TO_POINTER(region + 1), g_steal_pointer(&boss));
	}

	/* M19 (version 2): the weekly lockouts and the mounts won, checked before anything changes */
	probe = lrg_mmo_lockout_new(NULL, LRG_RESET_PERIOD_WEEKLY);
	lockouts = g_variant_lookup_value(state, "lockouts", NULL);
	if (lockouts != NULL) {
		g_autoptr(GError) local = NULL;

		if (!lrg_mmo_lockout_restore(probe, lockouts, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world bosses state: lockouts: %s",
			            local->message);
			return FALSE;
		}
	}
	mounts = g_hash_table_new(g_direct_hash, g_direct_equal);
	list_mounts = g_variant_lookup_value(state, "mounts", NULL);
	if (list_mounts != NULL) {
		gint32 region;

		if (!g_variant_is_of_type(list_mounts, G_VARIANT_TYPE("ai"))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world bosses state: \"mounts\" is not ai");
			return FALSE;
		}
		g_variant_iter_init(&iter, list_mounts);
		while (g_variant_iter_next(&iter, "i", &region)) {
			if (region < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "world bosses state: a mount of region %d", region);
				return FALSE;
			}
			g_hash_table_add(mounts, GINT_TO_POINTER(region + 1));
		}
	}

	/* commit */
	g_hash_table_unref(self->bosses);
	self->bosses = (GHashTable *)g_steal_pointer(&bosses);
	g_hash_table_remove_all(self->fallen);
	lrg_mmo_lockout_restore(self->lockout, lockouts, NULL);
	g_hash_table_unref(self->mounts);
	self->mounts = (GHashTable *)g_steal_pointer(&mounts);
	return TRUE;
}

void
lf_world_bosses_reset(LfWorldBosses *self)
{
	g_return_if_fail(LF_IS_WORLD_BOSSES(self));
	g_hash_table_remove_all(self->bosses);
	g_hash_table_remove_all(self->fallen);
	g_hash_table_remove_all(self->mounts);
	lrg_mmo_lockout_clear(self->lockout);
}

/* --- the public object --- */

LfWorldBosses *
lf_world_bosses_attach(LfSession *session)
{
	LfWorldBosses *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_world_bosses_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfWorldBosses *)g_object_new(LF_TYPE_WORLD_BOSSES, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), BOSSES_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_POST_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE,
			LF_WORLD_BOSSES_HOOK_OWNER, on_post_update, self, NULL, 0);
		self->hook_ids[HOOK_DAMAGE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_DAMAGE,
			LF_WORLD_BOSSES_HOOK_OWNER, on_damage, self, NULL, 100);
		self->hook_ids[HOOK_DIED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_DIED,
			LF_WORLD_BOSSES_HOOK_OWNER, on_died, self, NULL, 0);
		/* before gear tiers (-1000): the pieces added here roll too */
		self->hook_ids[HOOK_LOOT] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOOT_GENERATED,
			LF_WORLD_BOSSES_HOOK_OWNER, on_loot, self, NULL, -1500);
		self->hook_ids[HOOK_SPAWNED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_SPAWNED,
			LF_WORLD_BOSSES_HOOK_OWNER, on_spawned, self, NULL, 100);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME,
			LF_WORLD_BOSSES_HOOK_OWNER, on_new_game, self, NULL, 0);
		self->hook_ids[HOOK_PLAYER_DIED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PLAYER_DIED,
			LF_WORLD_BOSSES_HOOK_OWNER, on_player_died, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_WORLD_BOSSES_SAVE_SECTION, LF_SAVE_VERSION_WORLD_BOSSES,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfWorldBosses *
lf_world_bosses_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfWorldBosses *)g_object_get_data(G_OBJECT(session), BOSSES_DATA_KEY);
}

LfSession *
lf_world_bosses_get_session(LfWorldBosses *self)
{
	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), NULL);
	return self->session;
}

gint64
lf_world_bosses_get_lockout_until(
	LfWorldBosses *self,
	gint           region
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), 0);

	key = lf_server_raids_lockout_key(LF_RAID_KIND_WORLD_BOSS, region);
	return lrg_mmo_lockout_get_reset(self->lockout, LF_WORLD_BOSSES_SOLO, key, (gint64)now_of(self));
}

gboolean
lf_world_bosses_has_mount(
	LfWorldBosses *self,
	gint           region
){
	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), FALSE);

	return g_hash_table_contains(self->mounts, GINT_TO_POINTER(region + 1));
}

gboolean
lf_world_bosses_is_enabled(LfWorldBosses *self)
{
	LfConfig *config;
	gboolean enabled;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), FALSE);
	config = config_of(self);
	if (config == NULL)
		return FALSE;
	g_object_get(config, "world-bosses-enabled", &enabled, NULL);
	return enabled;
}

gint
lf_world_bosses_get_player_region(LfWorldBosses *self)
{
	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), -1);
	return player_region(self);
}

static gint
compare_region(
	gconstpointer a,
	gconstpointer b
){
	const LfWorldBoss *x;
	const LfWorldBoss *y;

	x = *(const LfWorldBoss * const *)a;
	y = *(const LfWorldBoss * const *)b;
	return x->region - y->region;
}

GPtrArray *
lf_world_bosses_list(LfWorldBosses *self)
{
	GHashTableIter iter;
	GPtrArray *list;
	gpointer value;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), NULL);

	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_boss_unref);
	g_hash_table_iter_init(&iter, self->bosses);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(list, boss_copy((const LfWorldBoss *)value));
	g_ptr_array_sort(list, compare_region);
	return list;
}

LfWorldBoss *
lf_world_bosses_get(
	LfWorldBosses *self,
	gint           region
){
	LfWorldBoss *boss;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), NULL);
	boss = record_of(self, region);
	return boss != NULL ? boss_copy(boss) : NULL;
}

LfWorldBoss *
lf_world_bosses_stir(
	LfWorldBosses  *self,
	gint            region,
	GError        **error
){
	LfWorldBoss *boss;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), NULL);

	if (self->session == NULL || region < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no region %d for a boss", region);
		return NULL;
	}
	boss = ensure_record(self, region);
	if (boss->state == LF_WORLD_BOSS_STATE_STANDING) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s already stands", boss->name);
		return NULL;
	}
	if (!stir(self, boss, error))
		return NULL;
	return boss_copy(boss);
}

LfEnemy *
lf_world_bosses_spawn_near_player(
	LfWorldBosses  *self,
	gfloat          distance,
	GError        **error
){
	LfWorldBoss *boss;
	LfEntity *player;
	gfloat eye[3];
	gfloat direction[3];
	gfloat feet[3];
	gfloat length;
	gint region;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), NULL);

	player = player_of(self);
	region = player_region(self);
	if (player == NULL || region < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no player or region for a boss");
		return NULL;
	}
	boss = ensure_record(self, region);
	if (boss->state == LF_WORLD_BOSS_STATE_STANDING) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s already stands", boss->name);
		return NULL;
	}
	if (boss->state == LF_WORLD_BOSS_STATE_WAITING && !stir(self, boss, error))
		return NULL;
	lf_session_get_player_position(self->session, feet);
	if (lf_session_get_player_ray(self->session, eye, direction)) {
		length = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
		if (length > 1e-3f) {
			feet[0] += direction[0] / length * distance;
			feet[2] += direction[2] / length * distance;
		}
	} else {
		feet[0] += distance;
	}
	return stand_up(self, boss, feet, error);
}

gint
lf_world_bosses_find(
	LfWorldBosses *self,
	guint64        load_id
){
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), -1);

	if (load_id == 0)
		return -1;
	g_hash_table_iter_init(&iter, self->bosses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		const LfWorldBoss *boss;

		boss = (const LfWorldBoss *)value;
		if (boss->state == LF_WORLD_BOSS_STATE_STANDING && boss->load_id == load_id)
			return boss->region;
	}
	return -1;
}

gboolean
lf_world_bosses_tag(
	LfWorldBosses *self,
	gint           region,
	const gchar   *party
){
	LfWorldBoss *boss;

	g_return_val_if_fail(LF_IS_WORLD_BOSSES(self), FALSE);

	boss = record_of(self, region);
	if (boss == NULL || boss->state != LF_WORLD_BOSS_STATE_STANDING || party == NULL || *party == '\0' ||
	    boss->tagged_by != NULL)
		return FALSE;
	boss->tagged_by = g_strdup(party);
	return TRUE;
}
