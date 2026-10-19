/*
 * lf-npc-manager.c - the people of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.3 (m6-npcs), on the M6 contract's list and click dispatch.  Ports
 * from Daggerfall Unity (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop):
 *
 * - StaticNPC placement: RMBLayout.AddMiscBlockFlats and
 *   AddExteriorBlockFlats (exterior flats with a faction),
 *   DaggerfallInterior.AddPeople (people records, the closed-building
 *   rule) and RDBLayout.AddFlat (people archives in dungeons), with the
 *   NPCData of StaticNPC.SetLayoutData (faction, flags, name seed, race,
 *   gender) and GetDisplayName (individuals by their faction's name,
 *   everyone else from NAMEGEN seeded with the name seed);
 * - PopulationManager: townsfolk around the player in towns by day,
 *   recycled when far, stuck or at night, popping in and out only out
 *   of sight; MobilePersonNPC.RandomiseNPC for each of them;
 * - PlayerActivate.StaticNPCClick's choice of service and the click
 *   dispatch (the contract's part);
 * - PlayerEntity.SpawnCityGuards: the city watch from guards among the
 *   townsfolk, else near the player out of sight, or at the door inside.
 *
 * Static people are drawn by their scene (the interior builder, the
 * location builder and the dungeon builder put their billboards there,
 * animated like every flat); the manager only hides the billboard of a
 * dead person or of a closed building.  Townsfolk are drawn here, with
 * MobilePersonBillboard's eight-direction walk and idle records.
 *
 * Townsfolk roll from a stream of their own seeded from the session's
 * random seed (as the weather and the encounters do), so walkers never
 * shift combat, loot or AI rolls.  See docs/entity/npcs.org.
 */

#include "librefall.h"
#include "entity/lf-npc-private.h"
#include "entity/lf-entity-private.h"
#include "living/lf-living-private.h"
#include "quest/lf-quest-session-world-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* the stream townsfolk roll from: the session seed xor this */
#define NPC_STREAM               (G_GUINT64_CONSTANT(0x6e70632d77616c6b))

/* load ids of townsfolk: never saved, never a layout id */
#define MOBILE_LOAD_ID_FLAG      (G_GUINT64_CONSTANT(0x8000000000000000))

/* matching a person to its scene billboard: same texture, this close */
#define FLAT_MATCH_DISTANCE      (0.5f)

/* the location builder's block flat offset and the RMB block depth */
#define BLOCK_FLATS_OFFSET_Y     (-6.0f)

/* billboard size without texture data (headless tests) */
#define DEFAULT_WIDTH            (0.8f)
#define DEFAULT_HEIGHT           (1.8f)

/* GameManager.AreEnemiesNearby: an enemy this close keeps townsfolk walking */
#define ENEMY_NEAR_DISTANCE      (1024.0f * LF_WORLD_SCALE)

/* save state keys */
#define KEY_VERSION              "version"
#define KEY_DEAD                 "dead"
#define KEY_QUEST_PERSONS        "quest-persons"

/*
 * Body:
 * What the manager keeps per person besides the LfNpc: the scene
 * billboard (static people), the size used for picking, and whether a
 * click goes to the person or to the billboard's own action.
 */
typedef struct {
	gboolean has_flat;
	guint    flat_index;
	gboolean exterior;       /* the flat lives in the town's pixel scene */
	gint     map_x;
	gint     map_y;
	gboolean sized;
	gfloat   width;
	gfloat   height;
	gboolean action;         /* a ShowText flat: the activation runs it */
	gint     pose_model;     /* G2: the lying mesh's scene model + 1, 0 for none */
	gboolean seated;         /* G2: a patron on a seat */
} Body;

/* a quest person kept across visits (lf_npc_set_quest_person) */
typedef struct {
	LfNpc *npc;
	gchar *space_key;
} Kept;

struct _LfNpcManager {
	GObject             parent_instance;

	LfConfig           *config;       /* owned */
	LfHookBus          *hooks;        /* owned */
	LfRandom           *random;       /* owned: the session's (its seed) */
	LfRandom           *stream;       /* owned: townsfolk rolls */
	LfRandom           *names;        /* owned: classic name generator */
	LfSession          *session;      /* weak */
	LfWorld            *world;        /* owned while attached */
	gulong              space_handler;
	guint               new_game_hook;
	guint               crime_hook;

	GPtrArray          *npcs;         /* owned LfNpc, the active space */
	GHashTable         *bodies;       /* LfNpc* -> Body* */
	GPtrArray          *mobiles;      /* owned LfMobileNpc */
	LfCityNavigation   *navigation;   /* owned, the town's grid */
	gchar              *space_key;    /* the space the people belong to */
	gboolean            town_pending; /* outside: the town waits for its pixel */
	gint                town_pixel[2];
	gint                region;
	gint                location_index;
	LfRace              population_race;
	gint                people_faction;
	guint               max_population;
	gdouble             population_timer;
	guint64             next_mobile;
	guint               lying;        /* G2: sleepers laid on beds so far */
	guint               seated;       /* G2: patrons seated so far */

	LfNpcDrawFunc       draw_func;    /* M14: the Morrowind bodies, nullable */
	gpointer            draw_data;
	GDestroyNotify      draw_destroy;

	GHashTable         *dead;         /* guint64* load ids, killed persons */
	GPtrArray          *kept;         /* Kept*, quest persons */

	LfNameGenerator    *name_generator;
	LfNamegenFile      *namegen;
	gboolean            namegen_tried;
	LfFlatsFile        *flats;
	gboolean            flats_tried;

	LrgBillboardBatch  *batch;        /* townsfolk billboards (GPU) */
	GHashTable         *frames;       /* archive << 8 | record -> frame count */
};

G_DEFINE_FINAL_TYPE(LfNpcManager, lf_npc_manager, G_TYPE_OBJECT)

enum {
	SIGNAL_NPC_ACTIVATED,
	SIGNAL_NPC_ADDED,
	SIGNAL_NPC_REMOVED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void detach_world(LfNpcManager *self);
static void clear_people(LfNpcManager *self);

static void
kept_free(gpointer data)
{
	Kept *kept;

	kept = (Kept *)data;
	g_object_unref(kept->npc);
	g_free(kept->space_key);
	g_free(kept);
}

static void
lf_npc_manager_dispose(GObject *object)
{
	LfNpcManager *self;

	self = LF_NPC_MANAGER(object);
	lf_npc_manager_set_draw_func(self, NULL, NULL, NULL);
	detach_world(self);
	g_clear_weak_pointer(&self->session);
	if (self->hooks != NULL) {
		if (self->new_game_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->new_game_hook);
		if (self->crime_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->crime_hook);
		self->new_game_hook = 0;
		self->crime_hook = 0;
	}
	if (self->npcs != NULL)
		clear_people(self);
	g_clear_pointer(&self->npcs, g_ptr_array_unref);
	g_clear_pointer(&self->bodies, g_hash_table_unref);
	g_clear_pointer(&self->mobiles, g_ptr_array_unref);
	g_clear_pointer(&self->dead, g_hash_table_unref);
	g_clear_pointer(&self->kept, g_ptr_array_unref);
	g_clear_pointer(&self->frames, g_hash_table_unref);
	g_clear_pointer(&self->space_key, g_free);
	g_clear_object(&self->navigation);
	g_clear_object(&self->batch);
	g_clear_object(&self->name_generator);
	g_clear_object(&self->namegen);
	g_clear_object(&self->flats);
	g_clear_object(&self->names);
	g_clear_object(&self->stream);
	g_clear_object(&self->random);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_npc_manager_parent_class)->dispose(object);
}

static void
lf_npc_manager_class_init(LfNpcManagerClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_npc_manager_dispose;

	/* documented in lf-npc-manager.h */
	signals[SIGNAL_NPC_ACTIVATED] = g_signal_new("npc-activated",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, LF_TYPE_NPC, LF_TYPE_NPC_SERVICE);
	signals[SIGNAL_NPC_ADDED] = g_signal_new("npc-added",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_NPC);
	signals[SIGNAL_NPC_REMOVED] = g_signal_new("npc-removed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_NPC);
}

static void
lf_npc_manager_init(LfNpcManager *self)
{
	self->npcs = g_ptr_array_new_with_free_func(g_object_unref);
	self->bodies = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->mobiles = g_ptr_array_new_with_free_func(g_object_unref);
	self->dead = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->kept = g_ptr_array_new_with_free_func(kept_free);
	self->frames = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->town_pixel[0] = -1;
	self->town_pixel[1] = -1;
	self->region = -1;
	self->population_race = LF_RACE_BRETON;
}

/* --- small helpers --- */

static Body *
body_of(
	LfNpcManager *self,
	LfNpc        *npc
){
	Body *body;

	body = (Body *)g_hash_table_lookup(self->bodies, npc);
	if (body == NULL) {
		body = g_new0(Body, 1);
		g_hash_table_insert(self->bodies, npc, body);
	}
	return body;
}

static gboolean
is_dead_id(
	LfNpcManager *self,
	guint64       load_id
){
	return g_hash_table_contains(self->dead, &load_id);
}

static void
mark_dead_id(
	LfNpcManager *self,
	guint64       load_id
){
	guint64 *key;

	if (is_dead_id(self, load_id))
		return;
	key = g_new(guint64, 1);
	*key = load_id;
	g_hash_table_add(self->dead, key);
}

/* the scene a static person's billboard lives in, NULL when gone */
static LfScene *
body_scene(
	LfNpcManager *self,
	const Body   *body
){
	LfWorld *world;

	if (self->session == NULL || !body->has_flat)
		return NULL;
	world = lf_session_get_world(self->session);
	if (world == NULL)
		return NULL;
	if (body->exterior) {
		LfOverworld *overworld;

		overworld = lf_world_get_overworld(world);
		return overworld != NULL ? lf_overworld_get_pixel_scene(overworld, body->map_x, body->map_y)
		                         : NULL;
	}
	return lf_world_get_scene(world);
}

static void
hide_flat(
	LfNpcManager *self,
	LfNpc        *npc
){
	Body *body;
	LfScene *scene;

	body = (Body *)g_hash_table_lookup(self->bodies, npc);
	if (body == NULL)
		return;
	scene = body_scene(self, body);
	/* G2: a sleeper's lying mesh goes with it */
	if (scene != NULL && body->pose_model > 0 && (guint)(body->pose_model - 1) < lf_scene_get_model_count(scene))
		lf_scene_set_model_visible(scene, (guint)(body->pose_model - 1), FALSE);
	if (!body->has_flat)
		return;
	if (scene != NULL && body->flat_index < lf_scene_get_flat_count(scene))
		lf_scene_set_flat_visible(scene, body->flat_index, FALSE);
}

/* the walker of @npc, NULL for static people */
static LfMobileNpc *
walker_of(
	LfNpcManager *self,
	LfNpc        *npc,
	guint        *out_index
){
	guint i;

	for (i = 0; i < self->mobiles->len; i++) {
		LfMobileNpc *walker;

		walker = (LfMobileNpc *)g_ptr_array_index(self->mobiles, i);
		if (lf_mobile_npc_get_npc(walker) == npc) {
			if (out_index != NULL)
				*out_index = i;
			return walker;
		}
	}
	return NULL;
}

/*
 * drop_person:
 * Takes @npc out of the active space: its walker releases its tiles,
 * its body goes, npc-removed is emitted.  The flat is left as it is
 * (callers hide it when the person is dead).
 */
static void
drop_person(
	LfNpcManager *self,
	guint         index
){
	g_autoptr(LfNpc) npc = NULL;
	LfMobileNpc *walker;
	guint walker_index;

	npc = (LfNpc *)g_object_ref(g_ptr_array_index(self->npcs, index));
	walker = walker_of(self, npc, &walker_index);
	if (walker != NULL) {
		if (self->navigation != NULL)
			lf_mobile_npc_release(walker, self->navigation);
		g_ptr_array_remove_index(self->mobiles, walker_index);
	}
	g_hash_table_remove(self->bodies, npc);
	g_ptr_array_remove_index(self->npcs, index);
	g_signal_emit(self, signals[SIGNAL_NPC_REMOVED], 0, npc);
}

/* everyone leaves (a space change); kept quest persons stay kept */
static void
clear_people(LfNpcManager *self)
{
	while (self->npcs->len > 0)
		drop_person(self, self->npcs->len - 1);
	g_ptr_array_set_size(self->mobiles, 0);
	g_hash_table_remove_all(self->bodies);
	g_clear_object(&self->navigation);
	self->town_pixel[0] = -1;
	self->town_pixel[1] = -1;
	self->town_pending = FALSE;
	self->max_population = 0;
}

/* places @npc without the dedup of lf_npc_manager_add() */
static void
add_person(
	LfNpcManager *self,
	LfNpc        *npc
){
	g_ptr_array_add(self->npcs, g_object_ref(npc));
	(void)body_of(self, npc);
	g_signal_emit(self, signals[SIGNAL_NPC_ADDED], 0, npc);
}

/* --- data files read on first use (NAMEGEN.DAT, FLATS.CFG) --- */

static LfNameGenerator *
name_generator(LfNpcManager *self)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;

	if (self->name_generator != NULL || self->namegen_tried || self->session == NULL)
		return self->name_generator;
	self->namegen_tried = TRUE;
	bytes = lf_vfs_map_arena2(lf_session_get_vfs(self->session), "NAMEGEN.DAT", &error);
	if (bytes != NULL)
		self->namegen = lf_namegen_file_new_from_bytes(bytes, &error);
	{
		LfNamegenFile *localized;

		/* M9: a translation pack's name banks over NAMEGEN.DAT */
		localized = lf_l10n_localize_namegen(lf_l10n_get_default(), self->namegen);
		g_clear_object(&self->namegen);
		self->namegen = localized;
	}
	if (self->namegen == NULL) {
		g_debug("npcs: NAMEGEN.DAT unavailable, people stay nameless: %s",
		        error != NULL ? error->message : "?");
		return NULL;
	}
	self->name_generator = lf_name_generator_new(self->namegen);
	return self->name_generator;
}

static LfFlatsFile *
flats_file(LfNpcManager *self)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;

	if (self->flats != NULL || self->flats_tried || self->session == NULL)
		return self->flats;
	self->flats_tried = TRUE;
	bytes = lf_vfs_map_arena2(lf_session_get_vfs(self->session), "FLATS.CFG", &error);
	if (bytes != NULL)
		self->flats = lf_flats_file_new_from_bytes(bytes, &error);
	if (self->flats == NULL)
		g_debug("npcs: FLATS.CFG unavailable, no portraits from it: %s",
		        error != NULL ? error->message : "?");
	return self->flats;
}

static LfFactionTable *
factions(LfNpcManager *self)
{
	return self->session != NULL ? lf_session_get_factions(self->session) : NULL;
}

static const LfFactionData *
faction_data(
	LfNpcManager *self,
	gint          faction_id
){
	LfFactionTable *table;

	table = factions(self);
	return table != NULL && faction_id != 0 ? lf_faction_table_get_faction(table, faction_id) : NULL;
}

/*
 * people_faction:
 * PlayerGPS.GetPeopleOfCurrentRegion: the "people" faction (commoners,
 * general populace) of the region; 0 when the table has none.
 */
static gint
people_faction(
	LfNpcManager *self,
	gint          region
){
	LfFactionTable *table;
	g_autoptr(GArray) ids = NULL;
	guint i;

	table = factions(self);
	if (table == NULL || region < 0)
		return 0;
	ids = lf_faction_table_get_ids(table);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		const LfFactionData *data;

		data = lf_faction_table_get_faction(table, g_array_index(ids, gint, i));
		if (data != NULL && data->type == LF_FACTION_TYPE_PEOPLE &&
		    data->sgroup == LF_SOCIAL_GROUP_COMMONERS &&
		    data->ggroup == LF_GUILD_GROUP_GENERAL_POPULACE && data->region == region)
			return data->id;
	}
	return 0;
}

/*
 * display_name:
 * StaticNPC.GetDisplayName: an individual is its faction's name,
 * anyone else a NAMEGEN name of the region's bank drawn with the
 * classic generator seeded by the name seed (DFRandom.srand).
 */
static gchar *
display_name(
	LfNpcManager        *self,
	const LfFactionData *faction,
	gint                 name_seed,
	LfMobileGender       gender
){
	LfNameGenerator *generator;

	if (faction != NULL && faction->type == LF_FACTION_TYPE_INDIVIDUAL && faction->name != NULL)
		return g_strdup(faction->name);
	generator = name_generator(self);
	if (generator == NULL)
		return NULL;
	lf_random_classic_seed(self->names, (guint32)name_seed);
	return lf_name_generator_full_name(generator, lf_npc_region_name_bank(self->region), gender,
	                                   self->names);
}

/* --- matching people to their scene billboards --- */

/*
 * find_flat:
 * The scene billboard of the same texture nearest to @base (within
 * FLAT_MATCH_DISTANCE; @horizontal ignores Y for dungeon flats, which
 * are placed by their centre).  Returns the index and the flat's base.
 */
static gboolean
find_flat(
	LfScene      *scene,
	gint          archive,
	gint          record,
	const gfloat *base,
	gboolean      horizontal,
	guint        *out_index,
	gfloat       *out_base
){
	gfloat best;
	gboolean found;
	guint i;
	guint n;

	if (scene == NULL)
		return FALSE;
	found = FALSE;
	best = FLAT_MATCH_DISTANCE * FLAT_MATCH_DISTANCE;
	n = lf_scene_get_flat_count(scene);
	for (i = 0; i < n; i++) {
		guint a;
		guint r;
		gfloat p[3];
		gfloat dx;
		gfloat dy;
		gfloat dz;
		gfloat d;

		if (!lf_scene_get_flat(scene, i, &a, &r, p) || (gint)a != archive || (gint)r != record)
			continue;
		dx = p[0] - base[0];
		dy = horizontal ? 0.0f : p[1] - base[1];
		dz = p[2] - base[2];
		d = dx * dx + dy * dy + dz * dz;
		if (d <= best) {
			best = d;
			found = TRUE;
			*out_index = i;
			if (out_base != NULL)
				memcpy(out_base, p, sizeof(p));
		}
	}
	return found;
}

/* the RMB / RDB record position as the builders convert it (Y down, Z mirrored) */
static void
record_to_engine(
	gint32  x,
	gint32  y,
	gint32  z,
	gfloat *out
){
	out[0] = (gfloat)x * LF_WORLD_SCALE;
	out[1] = -(gfloat)y * LF_WORLD_SCALE;
	out[2] = -(gfloat)z * LF_WORLD_SCALE;
}

/*
 * make_static:
 * One static person from layout data (StaticNPC.SetLayoutData): faction,
 * flags (gender), billboard, name seed, race (the faction's, else the
 * region's), the display name, the FLATS.CFG portrait, the building.
 */
static LfNpc *
make_static(
	LfNpcManager   *self,
	guint64         load_id,
	gint            faction_id,
	guint           flags,
	gint            archive,
	gint            record,
	gint            name_seed,
	gint            building_key,
	LfMobileGender  gender
){
	g_autofree gchar *name = NULL;
	const LfFactionData *faction;
	const LfFlatData *flat;
	LfFlatsFile *cfg;
	LfNpc *npc;
	gint face;

	(void)flags;
	faction = faction_data(self, faction_id);
	cfg = flats_file(self);
	flat = cfg != NULL ? lf_flats_file_lookup(cfg, archive, record) : NULL;
	face = flat != NULL ? flat->face_index : -1;

	npc = lf_npc_new(LF_NPC_KIND_STATIC, load_id);
	lf_npc_set_faction_id(npc, faction_id);
	lf_npc_set_appearance(npc, lf_npc_race_for_faction(faction, self->region), gender, archive,
	                      record, face);
	name = display_name(self, faction, name_seed, gender);
	lf_npc_set_name(npc, name);
	lf_npc_set_building_key(npc, building_key);
	return npc;
}

/* the default service of a static person (StaticNPCClick) */
static void
assign_service(
	LfNpcManager        *self,
	LfNpc               *npc,
	gint                 building_type,
	const LfFactionData *building_faction
){
	g_autoptr(GArray) services = NULL;
	LfGuildManager *guilds;
	gint faction_id;

	faction_id = lf_npc_get_faction_id(npc);
	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	if (guilds != NULL && faction_id != 0)
		services = lf_guild_manager_get_npc_services(guilds, faction_id);
	lf_npc_set_service(npc, lf_npc_default_service(faction_data(self, faction_id),
	                                               services != NULL && services->len > 0,
	                                               building_type, building_faction));
}

/* --- placing static people --- */

/*
 * building_facts:
 * The type and owner of a building: the directory's record when it
 * knows the town, else the block's building data (what the directory
 * reads too).
 */
static void
building_facts(
	LfNpcManager *self,
	LfRmbBlock   *block,
	guint         record,
	gint          key,
	gint         *out_type,
	gint         *out_faction
){
	const LfBuildingInfo *info;
	const LfRmbBuildingData *data;
	guint n;

	info = self->session != NULL ? lf_building_directory_lookup(lf_session_get_buildings(self->session), key)
	                             : NULL;
	if (info != NULL) {
		*out_type = (gint)info->building_type;
		*out_faction = info->faction_id;
		return;
	}
	data = lf_rmb_block_get_building_data(block, &n);
	if (data != NULL && record < n) {
		*out_type = (gint)data[record].building_type;
		*out_faction = (gint)data[record].faction_id;
		return;
	}
	*out_type = lf_interior_builder_get_building_type(block, record);
	*out_faction = 0;
}

/*
 * building_open:
 * PlayerActivate.IsBuildingOpen through the building directory when it
 * knows the building, else by its type's hours; open without hours.
 */
static gboolean
building_open(
	LfNpcManager *self,
	gint          key,
	gint          building_type
){
	LfBuildingDirectory *directory;
	LfWorldTime *clock;
	gint open_hour;
	gint close_hour;
	gint hour;

	if (self->session == NULL)
		return TRUE;
	directory = lf_session_get_buildings(self->session);
	clock = lf_session_get_world_time(self->session);
	if (directory != NULL && clock != NULL && lf_building_directory_lookup(directory, key) != NULL)
		return lf_building_directory_is_open(directory, key, clock);
	if (clock == NULL || !lf_building_directory_get_hours((LfBuildingType)building_type, &open_hour,
	                                                      &close_hour))
		return TRUE;
	hour = (gint)lf_world_time_get_hour(clock);
	return open_hour <= hour && close_hour > hour;
}

/*
 * place_patrons:
 * M13 (U13.6), living.schedules: the hour's extra patrons of a tavern
 * (lf_day_plan_tavern_patrons()), each looking like one of the
 * building's own people and standing 1.2 .. 2.6 m from one of them on
 * open floor: a ray down finds the floor level with theirs and a ray
 * across finds no wall, counter or table between.  Their load ids are
 * scoped like the building's people with positions past the records'.
 */
static void
place_patrons(
	LfNpcManager            *self,
	LfWorld                 *world,
	LfScene                 *scene,
	const gchar             *scope,
	guint                    record,
	const LfRmbPeopleRecord *people,
	guint                    n_people,
	gint                     building_key
){
	LfCollisionWorld *collision;
	guint wanted;
	guint placed;
	guint attempt;

	if (people == NULL || n_people == 0 || scene == NULL)
		return;
	collision = lf_world_get_collision(world);
	wanted = lf_day_plan_tavern_patrons(lf_living_session_hour(self->session), (guint32)building_key);
	placed = 0;
	for (attempt = 0; placed < wanted && attempt < wanted * 12u; attempt++) {
		g_autoptr(LfNpc) npc = NULL;
		g_autoptr(GError) error = NULL;
		const LfRmbPeopleRecord *like;
		LfCollisionHit hit;
		gfloat base[3];
		gfloat at[3];
		gfloat from[3];
		gfloat across[3];
		gfloat down[3] = { 0.0f, -1.0f, 0.0f };
		gfloat angle;
		gfloat radius;
		gfloat length;
		guint index;
		guint64 load_id;
		Body *body;
		gboolean seated;
		gfloat seat_y;

		like = &people[(attempt * 7u + (guint)building_key) % n_people];
		record_to_engine(like->x_pos, like->y_pos, like->z_pos, base);
		angle = (gfloat)attempt * 2.3999632f;   /* the golden angle: spread about them */
		radius = 1.2f + 1.4f * (gfloat)((attempt * 5u) % 7u) / 6.0f;
		at[0] = base[0] + cosf(angle) * radius;
		at[1] = base[1];
		at[2] = base[2] + sinf(angle) * radius;

		/* --- G2: a seat (a chair's, a bench's top) first; else open floor,
		 * level with the person's; nothing in between --- */
		seated = FALSE;
		if (collision != NULL && lf_living_find_seat(collision, at, base[1], &seat_y)) {
			seated = TRUE;
			at[1] = seat_y;
		} else if (collision != NULL && attempt < wanted * 6u) {
			continue;   /* the first tries look for seats only */
		}
		if (collision != NULL && !seated) {
			from[0] = at[0];
			from[1] = base[1] + 1.0f;
			from[2] = at[2];
			if (!lf_collision_world_raycast(collision, from, down, 2.0f, &hit) ||
			    fabsf(from[1] - hit.distance - base[1]) > 0.3f)
				continue;
			at[1] = from[1] - hit.distance;
		}
		if (collision != NULL) {
			from[0] = base[0];
			from[1] = base[1] + 1.0f;
			from[2] = base[2];
			across[0] = at[0] - base[0];
			across[1] = 0.0f;
			across[2] = at[2] - base[2];
			length = sqrtf(across[0] * across[0] + across[2] * across[2]);
			if (lf_collision_world_raycast(collision, from, across, length + 0.4f, &hit))
				continue;
		}

		load_id = lf_scene_object_make_load_id(scope, record, (guint32)(0x8000u + placed));
		if (is_dead_id(self, load_id))
			continue;
		index = lf_scene_get_flat_count(scene);
		{
			gfloat flat_at[3];
			gfloat width;
			gfloat height;

			/* G2: a seated patron's billboard sinks into the seat */
			memcpy(flat_at, at, sizeof(flat_at));
			if (seated && lf_scene_get_assets(scene) != NULL &&
			    lf_assets_get_billboard_size(lf_scene_get_assets(scene), (guint)like->texture_archive,
			                                 (guint)like->texture_record, &width, &height, NULL))
				flat_at[1] = lf_living_sit_height(at[1], height);
			if (!lf_scene_add_flat(scene, (guint)like->texture_archive, (guint)like->texture_record, flat_at,
			                       &error)) {
				g_debug("npcs: no patron billboard: %s", error->message);
				return;
			}
		}
		npc = make_static(self, load_id, like->faction_id, like->flags, like->texture_archive,
		                  like->texture_record,
		                  lf_npc_name_seed((gint)(0x8000u + placed), building_key, self->location_index),
		                  building_key, lf_npc_gender_from_flags(like->flags));
		lf_npc_set_position(npc, at);
		lf_npc_set_service(npc, LF_NPC_SERVICE_TALK);
		add_person(self, npc);
		body = body_of(self, npc);
		body->has_flat = index < lf_scene_get_flat_count(scene);
		body->flat_index = index;
		body->seated = seated;
		if (seated)
			self->seated++;
		placed++;
	}
}

/* DaggerfallInterior.AddPeople */
static void
place_interior(
	LfNpcManager *self,
	LfWorld      *world
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *scope = NULL;
	const LfRmbPeopleRecord *people;
	const LfFactionData *building_faction;
	LfLocation *location;
	LfBuildingKey key;
	LfGuildManager *guilds;
	LfScene *scene;
	gboolean hidden;
	gboolean hall_anytime;
	gboolean member;
	gint building_key;
	gint building_type;
	gint building_faction_id;
	gint ignored_type;
	guint n_people;
	guint i;
	LfLiving *living;
	GArray *beds;
	guint next_bed;

	location = lf_world_get_location(world);
	if (location == NULL || !lf_world_get_interior(world, &key, &ignored_type))
		return;
	block = lf_npc_load_rmb(lf_world_get_blocks(world), location, key.block_x, key.block_y, &error);
	if (block == NULL) {
		g_debug("npcs: no people inside: %s", error->message);
		return;
	}

	/* --- the building: type, owner, open now --- */
	building_key = lf_building_directory_make_key(key.block_x, key.block_y, key.record);
	building_facts(self, block, key.record, building_key, &building_type, &building_faction_id);
	building_faction = faction_data(self, building_faction_id);
	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	hall_anytime = FALSE;
	member = FALSE;
	if (guilds != NULL && building_faction_id != 0) {
		LfGuild *guild;

		guild = lf_guild_manager_get_guild(guilds, building_faction_id);
		hall_anytime = guild != NULL && lf_guild_hall_access_anytime(guild);
		member = lf_guild_manager_is_member(guilds, building_faction_id);
	}
	hidden = lf_npc_people_hidden(building_type, building_open(self, building_key, building_type),
	                              hall_anytime, member, building_faction_id);

	/* --- the people records --- */
	scene = lf_world_get_scene(world);
	scope = g_strdup_printf("npc:%d:%d:%s:%u,%u", self->region, self->location_index,
	                        lf_rmb_block_get_name(block) != NULL ? lf_rmb_block_get_name(block) : "RMB",
	                        key.block_x, key.block_y);
	people = lf_rmb_block_get_people(block, key.record, LF_RMB_BLOCK_PART_INTERIOR, &n_people);
	/* M13 (U13.6): under living.schedules each person's day decides, and
	 * the classic rule only says whether the doors are open now */
	living = self->session != NULL ? lf_living_get_for_session(self->session) : NULL;
	if (living != NULL && !lf_living_schedules_enabled(living))
		living = NULL;
	beds = living != NULL ? lf_living_collect_bed_poses(block, key.record) : NULL;
	next_bed = 0;
	for (i = 0; i < n_people; i++) {
		g_autoptr(LfNpc) npc = NULL;
		gfloat base[3];
		guint flat_index;
		gboolean has_flat;
		guint64 load_id;
		LfLivingPresence presence;
		Body *body;
		gint lying;

		record_to_engine(people[i].x_pos, people[i].y_pos, people[i].z_pos, base);
		has_flat = find_flat(scene, people[i].texture_archive, people[i].texture_record, base,
		                     FALSE, &flat_index, base);
		load_id = lf_scene_object_make_load_id(scope, key.record, (guint32)people[i].position);

		/* a closed shop or house, or a killed person: the billboard goes */
		if ((living == NULL && hidden) || is_dead_id(self, load_id)) {
			if (has_flat)
				lf_scene_set_flat_visible(scene, flat_index, FALSE);
			continue;
		}

		npc = make_static(self, load_id, people[i].faction_id, people[i].flags,
		                  people[i].texture_archive, people[i].texture_record,
		                  lf_npc_name_seed(people[i].position, building_key, self->location_index),
		                  building_key, lf_npc_gender_from_flags(people[i].flags));
		lf_npc_set_position(npc, base);
		assign_service(self, npc, building_type, building_faction);

		/* --- the day plan: away, here, or abed (on a bed when there is one).
		 * Named individuals (a faction of their own) and the world NPCs a
		 * running quest binds (its questor) keep Daggerfall's placement,
		 * so quests always find them (the M13 integration: the temple's
		 * certification met no questor under living.schedules) --- */
		presence = LF_LIVING_PRESENCE_PRESENT;
		if (living != NULL) {
			const LfFactionData *individual;
			LfQuestSessionWorld *quests;

			individual = faction_data(self, people[i].faction_id);
			quests = lf_session_get_quest_world(self->session);
			if ((individual == NULL || individual->type != LF_FACTION_TYPE_INDIVIDUAL) &&
			    (quests == NULL || !lf_qsw_is_questor(quests, load_id)))
				presence = lf_living_presence_of(living, npc, building_type, !hidden);
		}
		if (presence == LF_LIVING_PRESENCE_AWAY) {
			if (has_flat)
				lf_scene_set_flat_visible(scene, flat_index, FALSE);
			continue;
		}
		lying = -1;
		if (presence == LF_LIVING_PRESENCE_ASLEEP) {
			if (beds != NULL && next_bed < beds->len) {
				LfLivingBed bed;
				gfloat floor_y;

				bed = g_array_index(beds, LfLivingBed, next_bed);
				floor_y = base[1];
				base[0] = bed.at[0];
				base[2] = bed.at[2];
				next_bed++;
				lf_npc_set_position(npc, base);
				/* G2: lying on the bed: the person's flat laid on its top */
				if (scene != NULL && lf_scene_get_assets(scene) != NULL) {
					g_autoptr(LfMesh) mesh = NULL;
					g_autoptr(GError) pose_error = NULL;

					bed.at[1] = floor_y;
					bed.yaw = lf_living_bed_long_yaw(lf_scene_get_assets(scene), &bed);
					mesh = lf_living_lying_mesh(lf_scene_get_assets(scene), (guint)people[i].texture_archive,
					                            (guint)people[i].texture_record, &pose_error);
					if (mesh != NULL)
						lying = lf_living_place_lying(scene, mesh, &bed,
						                              lf_living_bed_top(lf_world_get_collision(world), bed.at,
						                                                floor_y), &pose_error);
					if (lying < 0)
						g_debug("npcs: a sleeper lies hidden: %s",
						        pose_error != NULL ? pose_error->message : "no mesh");
				}
			}
			lf_npc_set_service(npc, LF_NPC_SERVICE_NONE);
			if (has_flat)
				lf_scene_set_flat_visible(scene, flat_index, FALSE);
		}
		add_person(self, npc);
		body = body_of(self, npc);
		body->has_flat = has_flat;
		body->flat_index = flat_index;
		if (lying >= 0) {
			body->pose_model = lying + 1;
			self->lying++;
		}
	}
	if (beds != NULL)
		g_array_unref(beds);

	/* M13 (U13.6): a tavern fills in the evening */
	if (living != NULL && building_type == LF_BUILDING_TYPE_TAVERN)
		place_patrons(self, world, scene, scope, key.record, people, n_people, building_key);
}

/* RDBLayout.AddFlat: people archives in the dungeon's blocks */
static void
place_dungeon(
	LfNpcManager *self,
	LfWorld      *world
){
	const LfDungeonBlock *list;
	LfLocation *location;
	LfScene *scene;
	LfAssets *assets;
	guint n;
	guint i;

	location = lf_world_get_location(world);
	if (location == NULL)
		return;
	scene = lf_world_get_scene(world);
	assets = self->session != NULL ? lf_session_get_assets(self->session) : NULL;
	list = lf_location_get_dungeon_blocks(location, &n);
	for (i = 0; i < n; i++) {
		g_autoptr(LfRdbBlock) block = NULL;
		g_autoptr(GError) error = NULL;
		const gchar *scope;
		gfloat origin[3];
		guint index;
		guint grid;
		guint root;

		if (list[i].block_name == NULL ||
		    !lf_blocks_file_find_block(lf_world_get_blocks(world), list[i].block_name, &index))
			continue;
		block = lf_blocks_file_get_rdb(lf_world_get_blocks(world), index, &error);
		if (block == NULL)
			continue;

		/* DaggerfallDungeon.LayoutDungeon: the block at (X, 0, Z) * RDBSide;
		 * load ids scoped like the dungeon builder's objects */
		origin[0] = (gfloat)list[i].x * LF_RDB_SIDE;
		origin[1] = 0.0f;
		origin[2] = (gfloat)list[i].z * LF_RDB_SIDE;
		scope = lf_rdb_block_get_name(block) != NULL ? lf_rdb_block_get_name(block) : "RDB";
		grid = (((guint)list[i].x & 0xffffu) << 16) | ((guint)list[i].z & 0xffffu);

		for (root = 0; root < lf_rdb_block_get_root_count(block); root++) {
			const LfRdbObject *objects;
			guint n_objects;
			guint o;

			objects = lf_rdb_block_get_objects(block, root, &n_objects);
			for (o = 0; o < n_objects; o++) {
				g_autoptr(LfNpc) npc = NULL;
				const LfRdbFlatResource *flat;
				gfloat centre[3];
				gfloat base[3];
				gfloat width;
				gfloat height;
				guint flat_index;
				gboolean has_flat;
				guint64 load_id;
				Body *body;

				if (objects[o].type != LF_RDB_RESOURCE_TYPE_FLAT)
					continue;
				flat = &objects[o].resources.flat_resource;
				if (!lf_npc_is_people_archive(flat->texture_archive))
					continue;

				/* the builder's point_position: the billboard's centre */
				centre[0] = origin[0] + (gfloat)objects[o].x_pos * LF_WORLD_SCALE;
				centre[1] = origin[1] - (gfloat)objects[o].y_pos * LF_WORLD_SCALE;
				centre[2] = -(origin[2] + (gfloat)objects[o].z_pos * LF_WORLD_SCALE);
				memcpy(base, centre, sizeof(base));
				has_flat = find_flat(scene, flat->texture_archive, flat->texture_record, centre,
				                     TRUE, &flat_index, base);
				if (!has_flat) {
					height = DEFAULT_HEIGHT;
					if (assets != NULL)
						(void)lf_assets_get_billboard_size(assets, (guint)flat->texture_archive,
						                                   (guint)flat->texture_record,
						                                   &width, &height, NULL);
					base[1] = centre[1] - height / 2.0f;
				}

				load_id = lf_scene_object_make_load_id(scope, grid, (guint32)objects[o].position);
				if (is_dead_id(self, load_id)) {
					if (has_flat)
						lf_scene_set_flat_visible(scene, flat_index, FALSE);
					continue;
				}

				npc = make_static(self, load_id, (gint)flat->faction_or_mobile_id, flat->flags,
				                  flat->texture_archive, flat->texture_record,
				                  lf_npc_name_seed(flat->position, LF_BUILDING_KEY_NONE,
				                                   self->location_index),
				                  LF_BUILDING_KEY_NONE, lf_npc_gender_from_flags(flat->flags));
				lf_npc_set_position(npc, base);
				assign_service(self, npc, -1, NULL);
				add_person(self, npc);
				body = body_of(self, npc);
				body->has_flat = has_flat;
				body->flat_index = flat_index;
				/* PlayerActivate.ActivateStaticNPC: ShowText people belong
				 * to their action (the castle gate guard) */
				body->action = flat->action == LF_ACTION_KIND_SHOW_TEXT ||
				               flat->action == LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT;
			}
		}
	}
}

/*
 * place_town_flat:
 * One exterior flat with a faction (RMBLayout: "a non-zero faction id
 * is an exterior NPC"); @local is its base in the pixel scene's space.
 */
static void
place_town_flat(
	LfNpcManager          *self,
	LfScene               *scene,
	const gfloat          *origin,
	const gchar           *scope,
	guint                  record_key,
	const LfRmbFlatRecord *flat,
	const gfloat          *local,
	gint                   map_x,
	gint                   map_y
){
	g_autoptr(LfNpc) npc = NULL;
	const LfFlatData *cfg;
	LfFlatsFile *flats;
	LfMobileGender gender;
	gfloat base[3];
	guint flat_index;
	gboolean has_flat;
	guint64 load_id;
	Body *body;

	memcpy(base, local, sizeof(base));
	has_flat = find_flat(scene, flat->texture_archive, flat->texture_record, local, FALSE,
	                     &flat_index, base);
	load_id = lf_scene_object_make_load_id(scope, record_key, (guint32)flat->position);
	if (is_dead_id(self, load_id)) {
		if (has_flat)
			lf_scene_set_flat_visible(scene, flat_index, FALSE);
		return;
	}

	/* exterior people: FLATS.CFG decides the gender */
	flats = flats_file(self);
	cfg = flats != NULL ? lf_flats_file_lookup(flats, flat->texture_archive, flat->texture_record) : NULL;
	gender = lf_npc_gender_from_flats_cfg(cfg != NULL ? cfg->gender : NULL,
	                                      lf_npc_gender_from_flags(flat->flags));

	npc = make_static(self, load_id, flat->faction_id, flat->flags, flat->texture_archive,
	                  flat->texture_record,
	                  lf_npc_name_seed(flat->position, LF_BUILDING_KEY_NONE, self->location_index),
	                  LF_BUILDING_KEY_NONE, gender);
	base[0] += origin[0];
	base[1] += origin[1];
	base[2] += origin[2];
	lf_npc_set_position(npc, base);
	assign_service(self, npc, -1, NULL);
	add_person(self, npc);
	body = body_of(self, npc);
	body->has_flat = has_flat;
	body->flat_index = flat_index;
	body->exterior = TRUE;
	body->map_x = map_x;
	body->map_y = map_y;
}

/*
 * place_town:
 * The town of the player's map pixel: its exterior people, its grid
 * and its population size.  Waits (returns FALSE) while the pixel scene
 * is not loaded; a pixel without a town settles with nobody.
 */
static gboolean
place_town(
	LfNpcManager *self,
	LfWorld      *world
){
	LfLocation *location;
	LfOverworld *overworld;
	LfScene *scene;
	LfClimateSettings climate;
	g_autoptr(GError) error = NULL;
	gfloat origin[3];
	guint width;
	guint height;
	guint total;
	guint bx;
	guint by;
	gint map_x;
	gint map_y;

	location = lf_world_get_location(world);
	overworld = lf_world_get_overworld(world);
	if (location == NULL || overworld == NULL || !lf_world_get_map_pixel(world, &map_x, &map_y))
		return TRUE;
	self->region = (gint)lf_location_get_region_index(location);
	self->location_index = (gint)lf_location_get_location_index(location);
	width = lf_location_get_width(location);
	height = lf_location_get_height(location);
	if (width == 0 || height == 0)
		return TRUE;
	scene = lf_overworld_get_pixel_scene(overworld, map_x, map_y);
	if (scene == NULL || !lf_overworld_get_pixel_scene_origin(overworld, map_x, map_y, origin))
		return FALSE;

	self->town_pixel[0] = map_x;
	self->town_pixel[1] = map_y;
	lf_location_get_climate_settings(location, &climate);
	self->population_race = lf_npc_mobile_population_race(climate.people);
	self->people_faction = people_faction(self, self->region);

	/* --- the exterior people of every block --- */
	for (by = 0; by < height; by++) {
		for (bx = 0; bx < width; bx++) {
			g_autoptr(LfRmbBlock) block = NULL;
			g_autoptr(GError) block_error = NULL;
			g_autofree gchar *scope = NULL;
			const LfRmbFlatRecord *flats;
			const LfRmbSubRecord *subs;
			guint n_flats;
			guint n_subs;
			guint i;
			guint s;

			block = lf_npc_load_rmb(lf_world_get_blocks(world), location, bx, by, &block_error);
			if (block == NULL) {
				g_debug("npcs: %s", block_error->message);
				continue;
			}
			scope = g_strdup_printf("npc:%d:%d:%s:%u,%u", self->region, self->location_index,
			                        lf_rmb_block_get_name(block) != NULL ? lf_rmb_block_get_name(block)
			                                                             : "RMB", bx, by);

			/* block flats (RMBLayout.AddMiscBlockFlats) */
			flats = lf_rmb_block_get_misc_flats(block, &n_flats);
			for (i = 0; i < n_flats; i++) {
				gfloat local[3];

				if (flats[i].faction_id == 0 ||
				    flats[i].texture_archive == LF_CLIMATE_ARCHIVE_EDITOR_FLATS)
					continue;
				local[0] = (gfloat)bx * LF_RMB_SIDE + (gfloat)flats[i].x_pos * LF_WORLD_SCALE;
				local[1] = (-(gfloat)flats[i].y_pos + BLOCK_FLATS_OFFSET_Y) * LF_WORLD_SCALE;
				local[2] = -((gfloat)by * LF_RMB_SIDE +
				             ((gfloat)flats[i].z_pos + LF_BLOCKS_RMB_DIMENSION) * LF_WORLD_SCALE);
				place_town_flat(self, scene, origin, scope, 0xffffu, &flats[i], local, map_x, map_y);
			}

			/* building exterior flats (RMBLayout.AddExteriorBlockFlats) */
			subs = lf_rmb_block_get_subrecords(block, &n_subs);
			for (s = 0; s < n_subs; s++) {
				flats = lf_rmb_block_get_flats(block, s, LF_RMB_BLOCK_PART_EXTERIOR, &n_flats);
				for (i = 0; i < n_flats; i++) {
					gfloat local[3];

					if (flats[i].faction_id == 0 ||
					    flats[i].texture_archive == LF_CLIMATE_ARCHIVE_EDITOR_FLATS)
						continue;
					local[0] = (gfloat)bx * LF_RMB_SIDE +
					           ((gfloat)flats[i].x_pos + (gfloat)subs[s].x_pos) * LF_WORLD_SCALE;
					local[1] = (-(gfloat)flats[i].y_pos + BLOCK_FLATS_OFFSET_Y) * LF_WORLD_SCALE;
					local[2] = -((gfloat)by * LF_RMB_SIDE +
					             ((gfloat)flats[i].z_pos + LF_BLOCKS_RMB_DIMENSION -
					              (gfloat)subs[s].z_pos) * LF_WORLD_SCALE);
					place_town_flat(self, scene, origin, scope, s, &flats[i], local, map_x, map_y);
				}
			}
		}
	}

	/* --- the grid and the population (PopulationManager.Start) --- */
	self->navigation = lf_city_navigation_new(location, lf_world_get_blocks(world), origin, &error);
	if (self->navigation == NULL) {
		g_debug("npcs: %s has no navigation grid: %s", lf_location_get_name(location),
		        error->message);
		return TRUE;
	}
	lf_city_navigation_set_ground_func(self->navigation, lf_overworld_ground_func, overworld);
	total = width * height;
	self->max_population = (guint)CLAMP(total / 16u, 1u, 4u) * LF_NPC_POPULATION_PER_16_BLOCKS;
	return TRUE;
}

/* kept quest persons of the space come back */
static void
restore_kept(LfNpcManager *self)
{
	guint i;

	for (i = 0; i < self->kept->len; i++) {
		Kept *kept;

		kept = (Kept *)g_ptr_array_index(self->kept, i);
		if (g_strcmp0(kept->space_key, self->space_key) != 0 || lf_npc_is_dead(kept->npc) ||
		    lf_npc_manager_find(self, lf_npc_get_load_id(kept->npc)) != NULL)
			continue;
		add_person(self, kept->npc);
	}
}

void
lf_npc_manager_place(
	LfNpcManager *self,
	LfSession    *session
){
	LfWorld *world;
	LfLocation *location;

	g_return_if_fail(LF_IS_NPC_MANAGER(self));
	g_return_if_fail(LF_IS_SESSION(session));

	clear_people(self);
	g_clear_pointer(&self->space_key, g_free);
	world = lf_session_get_world(session);
	if (world == NULL)
		return;
	self->space_key = lf_world_get_space_key(world);

	/* where: region and location index seed names and pick name banks */
	location = lf_world_get_location(world);
	self->region = location != NULL ? (gint)lf_location_get_region_index(location) : -1;
	self->location_index = location != NULL ? (gint)lf_location_get_location_index(location) : 0;

	switch (lf_world_get_space(world)) {
	case LF_SPACE_INTERIOR:
		place_interior(self, world);
		break;
	case LF_SPACE_DUNGEON:
		place_dungeon(self, world);
		break;
	case LF_SPACE_EXTERIOR:
		self->town_pending = !place_town(self, world);
		break;
	default:
		break;
	}
	restore_kept(self);
}

/* LfWorld::space-changed: a new space, new people */
static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	LfNpcManager *self;

	(void)world;
	(void)space;
	(void)previous;
	self = LF_NPC_MANAGER(user_data);
	if (self->session != NULL)
		lf_npc_manager_place(self, self->session);
}

/* new-game: nobody died yet, no quest person waits, the walkers' stream restarts */
static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfNpcManager *self;

	(void)event;
	self = LF_NPC_MANAGER(user_data);
	g_hash_table_remove_all(self->dead);
	g_ptr_array_set_size(self->kept, 0);
	lf_random_reseed(self->stream, lf_random_get_seed(self->random) ^ NPC_STREAM);
	if (self->session != NULL)
		lf_npc_manager_place(self, self->session);
	return FALSE;
}

/* crime-committed: townsfolk in earshot run from the player */
static gboolean
on_crime(
	LfHookEvent *event,
	gpointer     user_data
){
	LfNpcManager *self;
	gfloat player[3];
	guint i;

	(void)event;
	self = LF_NPC_MANAGER(user_data);
	if (self->session == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, player);
	for (i = 0; i < self->mobiles->len; i++) {
		LfMobileNpc *walker;
		gfloat feet[3];
		gfloat dx;
		gfloat dz;

		walker = (LfMobileNpc *)g_ptr_array_index(self->mobiles, i);
		lf_npc_get_position(lf_mobile_npc_get_npc(walker), feet);
		dx = feet[0] - player[0];
		dz = feet[2] - player[2];
		if (dx * dx + dz * dz <= LF_NPC_FLEE_RANGE * LF_NPC_FLEE_RANGE)
			lf_mobile_npc_flee(walker, player, LF_NPC_FLEE_SECONDS);
	}
	return FALSE;
}

LfNpcManager *
lf_npc_manager_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfRandom  *random
){
	LfNpcManager *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	self = (LfNpcManager *)g_object_new(LF_TYPE_NPC_MANAGER, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->random = (LfRandom *)g_object_ref(random);
	self->stream = lf_random_new(lf_random_get_seed(random) ^ NPC_STREAM);
	self->names = lf_random_new(0);
	self->new_game_hook = lf_hook_bus_connect(hooks, LF_HOOK_NEW_GAME, on_new_game, self, NULL, -80);
	self->crime_hook = lf_hook_bus_connect(hooks, LF_HOOK_CRIME_COMMITTED, on_crime, self, NULL, 0);
	return self;
}

static void
detach_world(LfNpcManager *self)
{
	if (self->world != NULL) {
		if (self->space_handler != 0)
			g_signal_handler_disconnect(self->world, self->space_handler);
		self->space_handler = 0;
		g_clear_object(&self->world);
	}
}

/*
 * lf_npc_manager_attach:
 * The weak session, and the world's space changes (after the session's
 * own handlers, which put the player at the arrival).
 */
void
lf_npc_manager_attach(
	LfNpcManager *self,
	LfSession    *session
){
	LfWorld *world;

	g_return_if_fail(LF_IS_NPC_MANAGER(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	detach_world(self);
	g_set_weak_pointer(&self->session, session);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world != NULL) {
		self->world = (LfWorld *)g_object_ref(world);
		self->space_handler = g_signal_connect_after(world, "space-changed",
		                                             G_CALLBACK(on_space_changed), self);
	}
}

guint
lf_npc_manager_get_count(LfNpcManager *self)
{
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);

	return self->npcs->len;
}

LfNpc *
lf_npc_manager_get_npc(
	LfNpcManager *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	return index < self->npcs->len ? (LfNpc *)g_ptr_array_index(self->npcs, index) : NULL;
}

LfNpc *
lf_npc_manager_find(
	LfNpcManager *self,
	guint64       load_id
){
	guint i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	for (i = 0; i < self->npcs->len; i++) {
		LfNpc *npc;

		npc = (LfNpc *)g_ptr_array_index(self->npcs, i);
		if (lf_npc_get_load_id(npc) == load_id)
			return npc;
	}
	return NULL;
}

LfNpc *
lf_npc_manager_find_in_building(
	LfNpcManager *self,
	gint          key,
	gint          faction_id
){
	guint i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	for (i = 0; i < self->npcs->len; i++) {
		LfNpc *npc;

		npc = (LfNpc *)g_ptr_array_index(self->npcs, i);
		if (lf_npc_get_building_key(npc) != key || lf_npc_is_dead(npc))
			continue;
		if (faction_id == 0 || lf_npc_get_faction_id(npc) == faction_id)
			return npc;
	}
	return NULL;
}

/* the kept record of @npc, NULL when it is not kept */
static Kept *
kept_of(
	LfNpcManager *self,
	LfNpc        *npc,
	guint        *out_index
){
	guint i;

	for (i = 0; i < self->kept->len; i++) {
		Kept *kept;

		kept = (Kept *)g_ptr_array_index(self->kept, i);
		if (kept->npc == npc ||
		    lf_npc_get_load_id(kept->npc) == lf_npc_get_load_id(npc)) {
			if (out_index != NULL)
				*out_index = i;
			return kept;
		}
	}
	return NULL;
}

/*
 * lf_npc_manager_add:
 * A person placed by someone else (a quest, a script).  A different
 * person with the same load id is replaced (a quest re-placing its
 * person after a load); a quest person is kept for later visits of
 * this space.
 */
void
lf_npc_manager_add(
	LfNpcManager *self,
	LfNpc        *npc
){
	LfNpc *existing;
	guint index;

	g_return_if_fail(LF_IS_NPC_MANAGER(self));
	g_return_if_fail(LF_IS_NPC(npc));

	if (g_ptr_array_find(self->npcs, npc, NULL))
		return;
	existing = lf_npc_manager_find(self, lf_npc_get_load_id(npc));
	if (existing != NULL && g_ptr_array_find(self->npcs, existing, &index))
		drop_person(self, index);
	add_person(self, npc);

	if (lf_npc_get_quest_person(npc, NULL, NULL)) {
		Kept *kept;
		guint kept_index;

		kept = kept_of(self, npc, &kept_index);
		if (kept != NULL)
			g_ptr_array_remove_index(self->kept, kept_index);
		kept = g_new0(Kept, 1);
		kept->npc = (LfNpc *)g_object_ref(npc);
		kept->space_key = g_strdup(self->space_key != NULL ? self->space_key : "none");
		g_ptr_array_add(self->kept, kept);
	}
}

gboolean
lf_npc_manager_remove(
	LfNpcManager *self,
	LfNpc        *npc
){
	guint index;
	guint kept_index;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);

	/* a removed quest person is not brought back either */
	if (kept_of(self, npc, &kept_index) != NULL)
		g_ptr_array_remove_index(self->kept, kept_index);
	if (!g_ptr_array_find(self->npcs, npc, &index))
		return FALSE;
	drop_person(self, index);
	return TRUE;
}

gboolean
lf_npc_manager_hide(
	LfNpcManager *self,
	LfNpc        *npc
){
	guint index;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);

	if (!g_ptr_array_find(self->npcs, npc, &index))
		return FALSE;
	hide_flat(self, npc);
	drop_person(self, index);
	return TRUE;
}

/*
 * lf_npc_manager_click:
 * The hook first; an unconsumed click does the mode's default.  Steal
 * (pickpocketing) is the crime system's (U6.6,
 * lf_crime_system_pickpocket()): townsfolk and guards are pickpocketed,
 * a static person answers a steal click as any other click (DFU
 * PlayerActivate.ActivateStaticNPC).
 */
gboolean
lf_npc_manager_click(
	LfNpcManager      *self,
	LfSession         *session,
	LfNpc             *npc,
	LfActivationMode   mode,
	GError           **error
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *nick;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_npc_is_dead(npc))
		return FALSE;

	/* --- the consumable hook: quest persons, mods --- */
	event = lf_hook_event_new(LF_HOOK_NPC_CLICKED);
	lf_hook_event_set_int(event, "load-id", (gint64)lf_npc_get_load_id(npc));
	if (lf_npc_get_name(npc) != NULL)
		lf_hook_event_set_string(event, "name", lf_npc_get_name(npc));
	lf_hook_event_set_int(event, "faction", lf_npc_get_faction_id(npc));
	nick = lf_enum_to_nick(LF_TYPE_NPC_KIND, (gint)lf_npc_get_kind(npc));
	if (nick != NULL)
		lf_hook_event_set_string(event, "kind", nick);
	nick = lf_enum_to_nick(LF_TYPE_NPC_SERVICE, (gint)lf_npc_get_service(npc));
	if (nick != NULL)
		lf_hook_event_set_string(event, "service", nick);
	lf_hook_event_set_int(event, "building-key", lf_npc_get_building_key(npc));
	nick = lf_enum_to_nick(LF_TYPE_ACTIVATION_MODE, (gint)mode);
	if (nick != NULL)
		lf_hook_event_set_string(event, "mode", nick);
	lf_hook_event_set_subject(event, G_OBJECT(npc));
	if (lf_hook_bus_emit(self->hooks, event))
		return TRUE;

	/* --- the mode's default --- */
	switch (mode) {
	case LF_ACTIVATION_MODE_INFO:
		if (lf_npc_get_name(npc) != NULL) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("You see %s.", lf_npc_get_name(npc));
			lf_session_post_message(session, text);
		}
		return TRUE;
	case LF_ACTIVATION_MODE_STEAL:
		/* U6.6 (m6-crime): pickpocketing */
		if (lf_npc_get_kind(npc) != LF_NPC_KIND_STATIC && lf_session_get_crime(session) != NULL)
			return lf_crime_system_pickpocket(lf_session_get_crime(session), session, npc, error);
		g_signal_emit(self, signals[SIGNAL_NPC_ACTIVATED], 0, npc, lf_npc_get_service(npc));
		return TRUE;
	default:
		g_signal_emit(self, signals[SIGNAL_NPC_ACTIVATED], 0, npc, lf_npc_get_service(npc));
		return TRUE;
	}
}

/* --- townsfolk --- */

/*
 * spawn_mobile:
 * MobilePersonNPC.RandomiseNPC on a free tile: one in 32 is a guard
 * (male, first outfit), else a random gender and outfit; the climate's
 * race, a NAMEGEN name of the region's bank, a random face of the
 * outfit.
 */
static void
spawn_mobile_as(
	LfNpcManager *self,
	gint          x,
	gint          y,
	gboolean      watch
);

static void
spawn_mobile(
	LfNpcManager *self,
	gint          x,
	gint          y
){
	spawn_mobile_as(self, x, y, FALSE);
}

/* G2: @watch makes the walker one of the town watch (a guard) */
static void
spawn_mobile_as(
	LfNpcManager *self,
	gint          x,
	gint          y,
	gboolean      watch
){
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(LfMobileNpc) walker = NULL;
	g_autofree gchar *name = NULL;
	LfNameGenerator *generator;
	LfMobileGender gender;
	gfloat position[3];
	gboolean guard;
	gint variant;
	gint face_variant;

	guard = lf_random_range(self->stream, 0, LF_NPC_GUARD_CHANCE) == 0 || watch;
	if (guard) {
		gender = LF_MOBILE_GENDER_MALE;
		variant = 0;
	} else {
		gender = lf_random_range(self->stream, 0, 2) == 1 ? LF_MOBILE_GENDER_FEMALE
		                                                  : LF_MOBILE_GENDER_MALE;
		variant = lf_random_range(self->stream, 0, LF_NPC_OUTFIT_VARIANTS);
	}
	face_variant = lf_random_range(self->stream, 0, LF_NPC_FACE_VARIANTS);

	npc = lf_npc_new(guard ? LF_NPC_KIND_GUARD : LF_NPC_KIND_MOBILE,
	                 MOBILE_LOAD_ID_FLAG | ++self->next_mobile);
	lf_npc_set_appearance(npc, self->population_race, gender,
	                      lf_npc_mobile_archive(self->population_race, gender, variant, guard), 0,
	                      lf_npc_mobile_face(self->population_race, gender, variant, face_variant));
	lf_npc_set_faction_id(npc, self->people_faction);
	/* townsfolk, the watch's among them, talk (TalkManager.TalkToMobileNPC) */
	lf_npc_set_service(npc, LF_NPC_SERVICE_TALK);
	generator = name_generator(self);
	if (generator != NULL) {
		lf_random_classic_seed(self->names, lf_random_next_u32(self->stream));
		name = lf_name_generator_full_name(generator, lf_npc_region_name_bank(self->region), gender,
		                                   self->names);
		lf_npc_set_name(npc, name);
	}
	lf_city_navigation_cell_to_world(self->navigation, x, y, position);
	lf_npc_set_position(npc, position);

	walker = lf_mobile_npc_new(npc, x, y);
	lf_city_navigation_set_occupied(self->navigation, x, y, TRUE);
	g_ptr_array_add(self->mobiles, g_object_ref(walker));
	add_person(self, npc);
}

/*
 * pop_allowed:
 * PopulationManager.AllowMobileActivationChange: townsfolk appear and
 * vanish only beyond 120 m or outside the player's 180 degree view.
 */
static gboolean
pop_allowed(
	const gfloat *position,
	const gfloat *player,
	gfloat        player_yaw
){
	gfloat dx;
	gfloat dz;
	gfloat distance;
	gfloat rad;

	dx = position[0] - player[0];
	dz = position[2] - player[2];
	distance = sqrtf(dx * dx + dz * dz);
	if (distance > LF_NPC_VISIBLE_POP_RANGE)
		return TRUE;
	if (distance <= 0.0f)
		return FALSE;
	rad = player_yaw * (gfloat)G_PI / 180.0f;
	/* behind the player: the direction to the walker against the view */
	return dx * sinf(rad) + dz * cosf(rad) < 0.0f;
}

/* the town's rectangle plus PopulationManager's margin contains @p */
static gboolean
in_town_range(
	LfNpcManager *self,
	const gfloat *p
){
	gfloat origin[3];
	guint width;
	guint height;

	lf_city_navigation_get_origin(self->navigation, origin);
	lf_city_navigation_get_size(self->navigation, &width, &height);
	return p[0] >= origin[0] - LF_NPC_OUTSIDE_RECT_MARGIN &&
	       p[0] <= origin[0] + (gfloat)width * LF_CITY_NAVIGATION_TILE_SIDE + LF_NPC_OUTSIDE_RECT_MARGIN &&
	       p[2] <= origin[2] + LF_NPC_OUTSIDE_RECT_MARGIN &&
	       p[2] >= origin[2] - (gfloat)height * LF_CITY_NAVIGATION_TILE_SIDE - LF_NPC_OUTSIDE_RECT_MARGIN;
}

/*
 * player_stopping:
 * MobilePersonMotor's stop condition besides the distance: the player
 * stands still with the weapon sheathed and no enemy is near.
 */
static gboolean
player_stopping(
	LfNpcManager *self,
	const gfloat *player
){
	LfPlayerMotor *motor;
	LfPlayer *entity;
	LfEntityManager *entities;
	gfloat velocity[3];
	guint i;

	motor = lf_session_get_player_motor(self->session);
	if (motor != NULL) {
		lf_player_motor_get_velocity(motor, velocity);
		if (velocity[0] * velocity[0] + velocity[2] * velocity[2] > 0.01f)
			return FALSE;
	}
	entity = lf_session_get_player(self->session);
	if (entity != NULL && lf_player_is_weapon_ready(entity))
		return FALSE;
	entities = lf_session_get_entities(self->session);
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *e;
		gfloat at[3];
		gfloat dx;
		gfloat dz;

		e = lf_entity_manager_get_entity(entities, i);
		if (!LF_IS_ENEMY(e) || lf_entity_is_dead(e) || !lf_enemy_is_hostile(LF_ENEMY(e)))
			continue;
		lf_entity_get_position(e, at);
		dx = at[0] - player[0];
		dz = at[2] - player[2];
		if (dx * dx + dz * dz < ENEMY_NEAR_DISTANCE * ENEMY_NEAR_DISTANCE)
			return FALSE;
	}
	return TRUE;
}

/* PopulationManager.Update's spawn and recycle pass (10 times a second) */
static void
population_pass(
	LfNpcManager *self,
	const gfloat *player,
	gfloat        yaw,
	gboolean      in_range,
	guint         allowed,
	guint         watch
){
	guint guards;
	guint i;

	/* G2: the watch on patrol walks beside the hour's townsfolk */
	guards = 0;
	for (i = 0; i < self->mobiles->len; i++)
		if (lf_npc_get_kind(lf_mobile_npc_get_npc((LfMobileNpc *)g_ptr_array_index(self->mobiles, i))) ==
		    LF_NPC_KIND_GUARD)
			guards++;
	if (in_range && guards < watch && self->mobiles->len < self->max_population + watch) {
		gint x;
		gint y;

		if (lf_city_navigation_find_spawn_cell(self->navigation, self->stream, player, 0.0f,
		                                       (gfloat)LF_NPC_SPAWN_RADIUS_CELLS *
		                                       LF_CITY_NAVIGATION_TILE_SIDE, &x, &y)) {
			gfloat at[3];

			lf_city_navigation_cell_to_world(self->navigation, x, y, at);
			if (pop_allowed(at, player, yaw)) {
				spawn_mobile_as(self, x, y, TRUE);
				guards++;
			}
		}
	}
	allowed += MIN(guards, watch);

	/* --- SpawnAvailableMobile: one at a time, by day, near the town;
	 * M7 (special lane request 7): nobody comes out while the player is
	 * a beast (DFU LycanthropyEffect.SuppressPopulationSpawns) --- */
	if (in_range && self->mobiles->len < MIN(allowed, self->max_population) &&
	    !(self->session != NULL && lf_session_get_player(self->session) != NULL &&
	      lf_entity_get_effects(LF_ENTITY(lf_session_get_player(self->session))) != NULL &&
	      lf_curses_suppresses_population(lf_entity_get_effects(
	          LF_ENTITY(lf_session_get_player(self->session)))))) {
		gint x;
		gint y;

		if (lf_city_navigation_find_spawn_cell(self->navigation, self->stream, player, 0.0f,
		                                       (gfloat)LF_NPC_SPAWN_RADIUS_CELLS *
		                                       LF_CITY_NAVIGATION_TILE_SIDE, &x, &y)) {
			gfloat at[3];

			lf_city_navigation_cell_to_world(self->navigation, x, y, at);
			if (pop_allowed(at, player, yaw))
				spawn_mobile(self, x, y);
		}
	}

	/* --- recycle the far, the stuck and those past the hour's allowance
	 * (classic: everyone at night) --- */
	for (i = self->mobiles->len; i > 0; i--) {
		LfMobileNpc *walker;
		LfNpc *npc;
		gfloat feet[3];
		gfloat dx;
		gfloat dz;
		guint index;

		walker = (LfMobileNpc *)g_ptr_array_index(self->mobiles, i - 1);
		npc = lf_mobile_npc_get_npc(walker);
		lf_npc_get_position(npc, feet);
		dx = feet[0] - player[0];
		dz = feet[2] - player[2];
		if ((lf_mobile_npc_get_seek_count(walker) > LF_NPC_MOBILE_MAX_SEEKS ||
		     dx * dx + dz * dz > LF_NPC_RECYCLE_DISTANCE * LF_NPC_RECYCLE_DISTANCE ||
		     self->mobiles->len > allowed) &&
		    pop_allowed(feet, player, yaw) && g_ptr_array_find(self->npcs, npc, &index))
			drop_person(self, index);
	}
}

/* killed people leave; their ids are remembered (static ones for saves) */
static void
collect_dead(LfNpcManager *self)
{
	guint i;

	for (i = self->npcs->len; i > 0; i--) {
		LfNpc *npc;

		npc = (LfNpc *)g_ptr_array_index(self->npcs, i - 1);
		if (!lf_npc_is_dead(npc))
			continue;
		if (lf_npc_get_kind(npc) == LF_NPC_KIND_STATIC)
			mark_dead_id(self, lf_npc_get_load_id(npc));
		hide_flat(self, npc);
		drop_person(self, i - 1);
	}
}

/*
 * lf_npc_manager_update:
 * Settles a town that waited for its pixel (or a new pixel walked into),
 * removes the dead, steps the walkers and runs the population pass.
 */
void
lf_npc_manager_update(
	LfNpcManager *self,
	LfSession    *session,
	gdouble       delta
){
	LfWorld *world;
	LfCollisionWorld *collision;
	gfloat player[3];
	gfloat yaw;
	gboolean stopping;
	gboolean in_range;
	gboolean day;
	guint i;

	g_return_if_fail(LF_IS_NPC_MANAGER(self));
	g_return_if_fail(LF_IS_SESSION(session));

	world = lf_session_get_world(session);
	if (world == NULL)
		return;
	collect_dead(self);

	/* --- outside: the town of the player's pixel --- */
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		gint map_x;
		gint map_y;

		if (lf_world_get_map_pixel(world, &map_x, &map_y) && !self->town_pending &&
		    self->town_pixel[0] >= 0 && (map_x != self->town_pixel[0] || map_y != self->town_pixel[1]))
			lf_npc_manager_place(self, session);
		else if (self->town_pixel[0] < 0 && !self->town_pending && lf_world_get_location(world) != NULL &&
		         lf_location_get_width(lf_world_get_location(world)) > 0 &&
		         g_strcmp0(self->space_key, "exterior") == 0)
			self->town_pending = TRUE;
		if (self->town_pending)
			self->town_pending = !place_town(self, world);
	}
	if (self->navigation == NULL || delta <= 0.0)
		return;

	/* --- the walkers --- */
	lf_session_get_player_position(session, player);
	lf_session_get_player_look(session, &yaw, NULL);
	stopping = player_stopping(self, player);
	collision = lf_world_get_collision(world);
	for (i = 0; i < self->mobiles->len; i++) {
		LfMobileNpc *walker;

		walker = (LfMobileNpc *)g_ptr_array_index(self->mobiles, i);
		lf_mobile_npc_set_surroundings(walker, player, stopping, collision);
		lf_mobile_npc_update(walker, self->navigation, self->stream, (gfloat)delta);
	}

	/* --- the population, ten times a second --- */
	self->population_timer += delta;
	if (self->population_timer < LF_NPC_POPULATION_TICK)
		return;
	self->population_timer = 0.0;
	in_range = in_town_range(self, player);
	day = lf_world_time_is_day(lf_session_get_world_time(session));
	/* M13 (U13.6): living.schedules sets the hour's share of walkers */
	population_pass(self, player, yaw, in_range,
	                lf_living_street_allowance(session, self->max_population, day),
	                lf_living_watch_on_patrol(session));
}

void
lf_npc_manager_translate(
	LfNpcManager *self,
	const gfloat *offset
){
	guint i;

	g_return_if_fail(LF_IS_NPC_MANAGER(self));
	g_return_if_fail(offset != NULL);

	for (i = 0; i < self->npcs->len; i++) {
		LfNpc *npc;
		gfloat p[3];

		npc = (LfNpc *)g_ptr_array_index(self->npcs, i);
		lf_npc_get_position(npc, p);
		p[0] += offset[0];
		p[1] += offset[1];
		p[2] += offset[2];
		lf_npc_set_position(npc, p);
	}
	for (i = 0; i < self->mobiles->len; i++)
		lf_mobile_npc_translate((LfMobileNpc *)g_ptr_array_index(self->mobiles, i), offset);
	if (self->navigation != NULL)
		lf_city_navigation_translate(self->navigation, offset);
}

/* --- picking --- */

/* the billboard size of a person (its texture, else a default human) */
static void
person_size(
	LfNpcManager *self,
	LfNpc        *npc,
	Body         *body,
	gfloat       *width,
	gfloat       *height
){
	gint archive;
	gint record;

	if (!body->sized) {
		body->width = DEFAULT_WIDTH;
		body->height = DEFAULT_HEIGHT;
		if (self->session != NULL && lf_npc_get_flat(npc, &archive, &record) &&
		    !lf_assets_get_billboard_size(lf_session_get_assets(self->session), (guint)archive,
		                                  (guint)record, &body->width, &body->height, NULL)) {
			body->width = DEFAULT_WIDTH;
			body->height = DEFAULT_HEIGHT;
		}
		body->sized = TRUE;
	}
	*width = body->width;
	*height = body->height;
}

/*
 * ray_hits_upright:
 * The ray against an upright cylinder standing on @feet (the billboard
 * turns to the viewer, so its silhouette is the same from every side):
 * the nearest distance within @reach at which the ray is inside it.
 */
static gboolean
ray_hits_upright(
	const gfloat *origin,
	const gfloat *direction,
	gfloat        reach,
	const gfloat *feet,
	gfloat        radius,
	gfloat        height,
	gfloat       *out
){
	gfloat ox;
	gfloat oz;
	gfloat a;
	gfloat b;
	gfloat c;
	gfloat t0;
	gfloat t1;
	gfloat y0;
	gfloat y1;

	ox = origin[0] - feet[0];
	oz = origin[2] - feet[2];
	a = direction[0] * direction[0] + direction[2] * direction[2];
	c = ox * ox + oz * oz - radius * radius;

	/* --- the horizontal interval inside the circle --- */
	if (a < 1e-8f) {
		if (c > 0.0f)
			return FALSE;
		t0 = 0.0f;
		t1 = reach;
	} else {
		gfloat disc;
		gfloat root;

		b = 2.0f * (ox * direction[0] + oz * direction[2]);
		disc = b * b - 4.0f * a * c;
		if (disc < 0.0f)
			return FALSE;
		root = sqrtf(disc);
		t0 = (-b - root) / (2.0f * a);
		t1 = (-b + root) / (2.0f * a);
	}
	t0 = MAX(t0, 0.0f);
	t1 = MIN(t1, reach);
	if (t0 > t1)
		return FALSE;

	/* --- the part of it between the feet and the head --- */
	if (fabsf(direction[1]) < 1e-8f) {
		if (origin[1] < feet[1] || origin[1] > feet[1] + height)
			return FALSE;
		*out = t0;
		return TRUE;
	}
	y0 = (feet[1] - origin[1]) / direction[1];
	y1 = (feet[1] + height - origin[1]) / direction[1];
	if (y0 > y1) {
		gfloat swap;

		swap = y0;
		y0 = y1;
		y1 = swap;
	}
	t0 = MAX(t0, y0);
	t1 = MIN(t1, y1);
	if (t0 > t1)
		return FALSE;
	*out = t0;
	return TRUE;
}

/*
 * lf_npc_manager_pick:
 * The nearest living, visible person whose billboard the ray meets.
 * People whose flat runs an action of its own and townsfolk that have
 * not finished their first step (still hidden) are skipped.
 */
LfNpc *
lf_npc_manager_pick(
	LfNpcManager *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        reach,
	gfloat       *distance
){
	gfloat dir[3];
	gfloat length;
	gfloat best;
	LfNpc *found;
	guint i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);
	g_return_val_if_fail(origin != NULL && direction != NULL, NULL);

	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	if (length <= 0.0f || reach <= 0.0f)
		return NULL;
	dir[0] = direction[0] / length;
	dir[1] = direction[1] / length;
	dir[2] = direction[2] / length;

	found = NULL;
	best = reach;
	for (i = 0; i < self->npcs->len; i++) {
		LfNpc *npc;
		LfMobileNpc *walker;
		Body *body;
		gfloat feet[3];
		gfloat width;
		gfloat height;
		gfloat hit;

		npc = (LfNpc *)g_ptr_array_index(self->npcs, i);
		if (lf_npc_is_dead(npc))
			continue;
		body = body_of(self, npc);
		if (body->action)
			continue;
		walker = walker_of(self, npc, NULL);
		if (walker != NULL && lf_mobile_npc_get_move_count(walker) == 0)
			continue;
		lf_npc_get_position(npc, feet);
		person_size(self, npc, body, &width, &height);
		if (ray_hits_upright(origin, dir, best, feet, MAX(width / 2.0f, 0.25f), height, &hit) &&
		    (found == NULL || hit < best)) {
			found = npc;
			best = hit;
		}
	}
	if (found != NULL && distance != NULL)
		*distance = best;
	return found;
}

LfCityNavigation *
lf_npc_manager_get_navigation(LfNpcManager *self)
{
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	return self->navigation;
}

/* --- the city watch --- */

/* living city watch enemies of the space */
static guint
count_guards(LfEntityManager *entities)
{
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *e;

		e = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(e) && !lf_entity_is_dead(e) &&
		    lf_enemy_get_mobile_id(LF_ENEMY(e)) == LF_NPC_CITY_WATCH_MOBILE_ID)
			count++;
	}
	return count;
}

/*
 * spawn_guard:
 * SpawnCityGuard: a city watch enemy at @feet facing @yaw.  Answering a
 * crime (@target the player) it is hostile and knows the player at
 * once; as a town watch defender (U12.4, @defender) it stays friendly
 * to the player and goes for the monster @target.  Returns the guard
 * (owned by the entity manager), NULL with @error set.
 */
static LfEnemy *
spawn_guard(
	LfEntityManager  *entities,
	const gfloat     *feet,
	gfloat            yaw,
	LfEntity         *target,
	gboolean          defender,
	GError          **error
){
	LfEnemy *guard;

	guard = lf_entity_manager_spawn_enemy(entities, LF_NPC_CITY_WATCH_MOBILE_ID, feet, error);
	if (guard == NULL)
		return NULL;
	lf_entity_set_yaw(LF_ENTITY(guard), yaw);
	lf_enemy_set_hostile(guard, !defender);
	lf_enemy_set_defender(guard, defender);
	if (target != NULL && lf_enemy_get_ai(guard) != NULL)
		lf_enemy_ai_respond_private(lf_enemy_get_ai(guard), target);
	return guard;
}

/*
 * lf_npc_manager_spawn_guards:
 * PlayerEntity.SpawnCityGuards with a count (0: Daggerfall Unity's
 * random 2 .. 5).  Inside an open shop, a tavern or a house the watch
 * comes in at the door; outside, guards among the townsfolk within
 * 77.5 m turn into the watch first, the rest appear 12.8 .. 51.2 m from
 * the player, out of sight where possible.  Nothing more spawns while
 * more than five are about.
 */
guint
lf_npc_manager_spawn_guards(
	LfNpcManager  *self,
	LfSession     *session,
	guint          count,
	GError       **error
){
	LfEntityManager *entities;
	LfWorld *world;
	LfEntity *player_entity;
	gfloat player[3];
	gfloat yaw;
	guint spawned;
	guint attempts;
	guint i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	world = lf_session_get_world(session);
	entities = lf_session_get_entities(session);
	if (world == NULL || entities == NULL || lf_entity_manager_get_catalog(entities) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no city watch without enemy data");
		return 0;
	}
	player_entity = lf_entity_manager_get_player(entities) != NULL
	                ? LF_ENTITY(lf_entity_manager_get_player(entities)) : NULL;
	if (count_guards(entities) > LF_NPC_MAX_ACTIVE_GUARDS)
		return 0;
	if (count == 0)
		count = (guint)lf_random_range_inclusive(self->stream, 2, 5);
	lf_session_get_player_position(session, player);
	lf_session_get_player_look(session, &yaw, NULL);
	spawned = 0;

	/* --- inside: at the way in, in open shops, taverns and houses --- */
	if (lf_world_get_space(world) == LF_SPACE_INTERIOR) {
		LfArrivalPoint arrival;
		LfBuildingKey key;
		gint type;

		if (!lf_world_get_interior(world, &key, &type) ||
		    !(lf_npc_building_is_shop(type) || type == LF_BUILDING_TYPE_TAVERN ||
		      (type >= LF_BUILDING_TYPE_HOUSE1 && type <= LF_BUILDING_TYPE_HOUSE6)) ||
		    !lf_world_get_arrival(world, &arrival)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "the city watch does not come into this building");
			return 0;
		}
		for (i = 0; i < count; i++) {
			if (spawn_guard(entities, arrival.position, arrival.yaw, player_entity, FALSE, error) == NULL)
				return spawned;
			spawned++;
		}
		return spawned;
	}

	/* --- outside: only in a town --- */
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR || self->navigation == NULL ||
	    !in_town_range(self, player)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no city watch outside a town");
		return 0;
	}

	/* guards among the townsfolk nearby become the watch */
	for (i = self->mobiles->len; i > 0 && spawned < count; i--) {
		LfMobileNpc *walker;
		LfNpc *npc;
		gfloat feet[3];
		gfloat dx;
		gfloat dz;
		guint index;

		walker = (LfMobileNpc *)g_ptr_array_index(self->mobiles, i - 1);
		npc = lf_mobile_npc_get_npc(walker);
		if (lf_npc_get_kind(npc) != LF_NPC_KIND_GUARD)
			continue;
		lf_npc_get_position(npc, feet);
		dx = feet[0] - player[0];
		dz = feet[2] - player[2];
		if (dx * dx + dz * dz > LF_NPC_GUARD_FROM_NPC_RANGE * LF_NPC_GUARD_FROM_NPC_RANGE)
			continue;
		if (spawn_guard(entities, feet, lf_mobile_npc_get_yaw(walker), player_entity, FALSE,
		                error) == NULL)
			return spawned;
		spawned++;
		if (g_ptr_array_find(self->npcs, npc, &index))
			drop_person(self, index);
	}

	/* the rest from walkable tiles around the player, preferably unseen */
	for (attempts = 0; spawned < count && attempts < count * 8; attempts++) {
		gfloat at[3];
		gint x;
		gint y;

		if (!lf_city_navigation_find_spawn_cell(self->navigation, self->stream, player,
		                                        LF_NPC_GUARD_SPAWN_MIN, LF_NPC_GUARD_SPAWN_MAX,
		                                        &x, &y))
			continue;
		lf_city_navigation_cell_to_world(self->navigation, x, y, at);
		if (!pop_allowed(at, player, yaw) && attempts < count * 4)
			continue;
		if (spawn_guard(entities, at, lf_entity_yaw_towards(at, player), player_entity, FALSE,
		                error) == NULL)
			return spawned;
		spawned++;
	}
	return spawned;
}

/*
 * lf_npc_manager_spawn_defenders_private:
 * The town watch answering a monster (U12.4, after Daggerfall Online's
 * townWatch: the crime response's places, around the monster instead
 * of the player): guards among the townsfolk within @radius of the
 * monster are converted where they stand, the rest come from walkable
 * tiles 12.8 m .. @radius (at most 51.2 m) from it, out of the
 * player's view where possible.  Outside in a town, or (G9) inside one
 * of its shops, taverns or houses, where they come in at the way in as
 * the crime response does; the city watch's cap of five counts every
 * guard about.
 */
guint
lf_npc_manager_spawn_defenders_private(
	LfNpcManager  *self,
	LfSession     *session,
	LfEntity      *monster,
	guint          count,
	gfloat         radius,
	GPtrArray     *out,
	GError       **error
){
	LfEntityManager *entities;
	LfWorld *world;
	LfEnemy *guard;
	gfloat player[3];
	gfloat center[3];
	gfloat yaw;
	gfloat far;
	guint spawned;
	guint attempts;
	guint about;
	guint i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);
	g_return_val_if_fail(LF_IS_ENTITY(monster), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	world = lf_session_get_world(session);
	entities = lf_session_get_entities(session);
	if (world == NULL || entities == NULL || lf_entity_manager_get_catalog(entities) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no town watch without enemy data");
		return 0;
	}
	lf_session_get_player_position(session, player);

	/* --- G9: inside a town's building, at the way in --- */
	if (lf_world_get_space(world) == LF_SPACE_INTERIOR) {
		LfArrivalPoint arrival;
		LfBuildingKey key;
		gint type;

		if (!lf_world_get_interior(world, &key, &type) ||
		    !(lf_npc_building_is_shop(type) || type == LF_BUILDING_TYPE_TAVERN ||
		      (type >= LF_BUILDING_TYPE_HOUSE1 && type <= LF_BUILDING_TYPE_HOUSE6)) ||
		    !lf_world_get_arrival(world, &arrival)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the town watch does not come into this building");
			return 0;
		}
		about = count_guards(entities);
		if (about >= LF_NPC_MAX_ACTIVE_GUARDS)
			return 0;
		count = MIN(count, LF_NPC_MAX_ACTIVE_GUARDS - about);
		lf_entity_get_position(monster, center);
		spawned = 0;
		for (i = 0; i < count; i++) {
			gfloat at[3];

			/* side by side at the door, half a metre apart */
			at[0] = arrival.position[0] + ((gfloat)i - (gfloat)(count - 1) * 0.5f) * 0.5f;
			at[1] = arrival.position[1];
			at[2] = arrival.position[2];
			guard = spawn_guard(entities, at, lf_entity_yaw_towards(at, center), monster, TRUE, error);
			if (guard == NULL)
				return spawned;
			if (out != NULL)
				g_ptr_array_add(out, guard);
			spawned++;
		}
		return spawned;
	}

	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR || self->navigation == NULL ||
	    !in_town_range(self, player)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no town watch outside a town");
		return 0;
	}
	/* the shared cap: never more than five of the watch about */
	about = count_guards(entities);
	if (about >= LF_NPC_MAX_ACTIVE_GUARDS)
		return 0;
	count = MIN(count, LF_NPC_MAX_ACTIVE_GUARDS - about);
	lf_session_get_player_look(session, &yaw, NULL);
	lf_entity_get_position(monster, center);
	spawned = 0;

	/* --- guards among the townsfolk near the monster turn out --- */
	for (i = self->mobiles->len; i > 0 && spawned < count; i--) {
		LfMobileNpc *walker;
		LfNpc *npc;
		gfloat feet[3];
		gfloat dx;
		gfloat dz;
		guint index;

		walker = (LfMobileNpc *)g_ptr_array_index(self->mobiles, i - 1);
		npc = lf_mobile_npc_get_npc(walker);
		if (lf_npc_get_kind(npc) != LF_NPC_KIND_GUARD)
			continue;
		lf_npc_get_position(npc, feet);
		dx = feet[0] - center[0];
		dz = feet[2] - center[2];
		if (dx * dx + dz * dz > radius * radius)
			continue;
		guard = spawn_guard(entities, feet, lf_entity_yaw_towards(feet, center), monster, TRUE, error);
		if (guard == NULL)
			return spawned;
		if (out != NULL)
			g_ptr_array_add(out, guard);
		spawned++;
		if (g_ptr_array_find(self->npcs, npc, &index))
			drop_person(self, index);
	}

	/* --- the rest come from nearby streets, preferably unseen --- */
	far = MAX(MIN(radius, LF_NPC_GUARD_SPAWN_MAX), LF_NPC_GUARD_SPAWN_MIN + 1.0f);
	for (attempts = 0; spawned < count && attempts < count * 8; attempts++) {
		gfloat at[3];
		gint x;
		gint y;

		if (!lf_city_navigation_find_spawn_cell(self->navigation, self->stream, center,
		                                        LF_NPC_GUARD_SPAWN_MIN, far, &x, &y))
			continue;
		lf_city_navigation_cell_to_world(self->navigation, x, y, at);
		if (!pop_allowed(at, player, yaw) && attempts < count * 4)
			continue;
		guard = spawn_guard(entities, at, lf_entity_yaw_towards(at, center), monster, TRUE, error);
		if (guard == NULL)
			return spawned;
		if (out != NULL)
			g_ptr_array_add(out, guard);
		spawned++;
	}
	return spawned;
}

/* --- drawing (presentation only) --- */

/* frames of a TEXTURE record, cached (1 when unknown) */
static guint
record_frames(
	LfNpcManager *self,
	LfAssets     *assets,
	gint          archive,
	gint          record
){
	gpointer cached;
	LfTextureFile *file;
	guint frames;
	guint key;

	key = ((guint)archive << 8) | ((guint)record & 0xffu);
	cached = g_hash_table_lookup(self->frames, GUINT_TO_POINTER(key));
	if (cached != NULL)
		return GPOINTER_TO_UINT(cached);
	file = lf_assets_get_texture_file(assets, (guint)archive, NULL);
	frames = file != NULL && record >= 0 && (guint)record < lf_texture_file_get_record_count(file)
	         ? lf_texture_file_get_frame_count(file, (guint)record) : 1;
	frames = MAX(frames, 1u);
	g_hash_table_insert(self->frames, GUINT_TO_POINTER(key), GUINT_TO_POINTER(frames));
	return frames;
}

/*
 * lf_npc_manager_draw:
 * The townsfolk as upright, camera-facing quads (MobilePersonBillboard):
 * walking, the record of the viewing direction at 4 frames per second;
 * standing, the idle record facing the viewer at 1 frame per second.
 * Static people are their scenes' billboards and are not drawn here.
 */
void
lf_npc_manager_draw(
	LfNpcManager *self,
	LfAssets     *assets,
	const gfloat *eye
){
	GrlVector3 camera;
	guint i;

	g_return_if_fail(LF_IS_NPC_MANAGER(self));
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	if (self->mobiles->len == 0)
		return;
	if (self->batch == NULL)
		self->batch = lrg_billboard_batch_new();
	lrg_billboard_batch_clear(self->batch);

	for (i = 0; i < self->mobiles->len; i++) {
		LfMobileNpc *walker;
		LfNpc *npc;
		GrlTexture *texture;
		GrlVector3 position;
		GrlRectangle uv;
		gfloat feet[3];
		gfloat width;
		gfloat height;
		gboolean flip;
		gint archive;
		gint record;
		gint frame;
		guint frames;
		guint index;

		walker = (LfMobileNpc *)g_ptr_array_index(self->mobiles, i);
		npc = lf_mobile_npc_get_npc(walker);
		if (lf_npc_is_dead(npc) || lf_mobile_npc_get_move_count(walker) == 0 ||
		    !lf_npc_get_flat(npc, &archive, NULL))
			continue;
		lf_npc_get_position(npc, feet);
		if (self->draw_func != NULL && self->draw_func(npc, walker, eye, self->draw_data))
			continue;

		/* --- record and frame --- */
		if (lf_mobile_npc_get_state(walker) == LF_MOBILE_NPC_STATE_IDLE) {
			record = archive == LF_NPC_GUARD_ARCHIVE ? LF_NPC_MOBILE_GUARD_IDLE_RECORD
			                                         : LF_NPC_MOBILE_IDLE_RECORD;
			flip = FALSE;
			frame = (gint)(lf_mobile_npc_get_anim_time(walker) * LF_NPC_MOBILE_IDLE_FPS);
		} else {
			lf_npc_mobile_view(lf_npc_view_orientation(feet, lf_mobile_npc_get_yaw(walker), eye),
			                   &record, &flip);
			frame = (gint)(lf_mobile_npc_get_anim_time(walker) * LF_NPC_MOBILE_MOVE_FPS);
		}
		frames = record_frames(self, assets, archive, record);
		frame = frame % (gint)frames;

		texture = lf_assets_get_texture(assets, (guint)archive, (guint)record, (guint)frame, TRUE,
		                                NULL);
		if (texture == NULL ||
		    !lf_assets_get_billboard_size(assets, (guint)archive, (guint)record, &width, &height, NULL))
			continue;

		/* --- the quad --- */
		position.x = feet[0];
		position.y = feet[1];
		position.z = feet[2];
		index = lrg_billboard_batch_add(self->batch, i, &position, width, height);
		lrg_billboard_batch_set_material_texture(self->batch, i, texture);
		uv.x = flip ? 1.0f : 0.0f;
		uv.y = 0.0f;
		uv.width = flip ? -1.0f : 1.0f;
		uv.height = 1.0f;
		lrg_billboard_batch_set_uv(self->batch, index, &uv);
	}

	if (lrg_billboard_batch_get_count(self->batch) == 0)
		return;
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	/* gaps G8: receives the sun's shadows and casts next frame */
	lf_lighting_billboard_actor(self->batch);
	lrg_billboard_batch_draw(self->batch, &camera);
}

void
lf_npc_manager_set_draw_func(
	LfNpcManager   *self,
	LfNpcDrawFunc   func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	g_return_if_fail(LF_IS_NPC_MANAGER(self));

	if (self->draw_destroy != NULL && self->draw_data != NULL)
		self->draw_destroy(self->draw_data);
	self->draw_func = func;
	self->draw_data = user_data;
	self->draw_destroy = destroy;
}

/* the batch keeps texture references; drop them with the GPU */
void
lf_npc_manager_release_gpu(LfNpcManager *self)
{
	g_return_if_fail(LF_IS_NPC_MANAGER(self));

	g_clear_object(&self->batch);
}

/* --- saves --- */

/* one kept quest person as a{sv} (keys in docs/entity/npcs.org) */
static GVariant *
kept_to_variant(const Kept *kept)
{
	GVariantBuilder builder;
	LfNpc *npc;
	gfloat p[3];
	gint archive;
	gint record;
	guint64 uid;
	guint resource;

	npc = kept->npc;
	lf_npc_get_position(npc, p);
	if (!lf_npc_get_flat(npc, &archive, &record)) {
		archive = -1;
		record = -1;
	}
	uid = 0;
	resource = 0;
	(void)lf_npc_get_quest_person(npc, &uid, &resource);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "load-id", g_variant_new_uint64(lf_npc_get_load_id(npc)));
	g_variant_builder_add(&builder, "{sv}", "space", g_variant_new_string(kept->space_key));
	g_variant_builder_add(&builder, "{sv}", "kind",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_NPC_KIND, (gint)lf_npc_get_kind(npc))));
	if (lf_npc_get_name(npc) != NULL)
		g_variant_builder_add(&builder, "{sv}", "name", g_variant_new_string(lf_npc_get_name(npc)));
	g_variant_builder_add(&builder, "{sv}", "faction", g_variant_new_int32(lf_npc_get_faction_id(npc)));
	g_variant_builder_add(&builder, "{sv}", "race", g_variant_new_int32((gint32)lf_npc_get_race(npc)));
	g_variant_builder_add(&builder, "{sv}", "gender", g_variant_new_int32((gint32)lf_npc_get_gender(npc)));
	g_variant_builder_add(&builder, "{sv}", "archive", g_variant_new_int32(archive));
	g_variant_builder_add(&builder, "{sv}", "record", g_variant_new_int32(record));
	g_variant_builder_add(&builder, "{sv}", "face", g_variant_new_int32(lf_npc_get_face(npc)));
	g_variant_builder_add(&builder, "{sv}", "x", g_variant_new_double((gdouble)p[0]));
	g_variant_builder_add(&builder, "{sv}", "y", g_variant_new_double((gdouble)p[1]));
	g_variant_builder_add(&builder, "{sv}", "z", g_variant_new_double((gdouble)p[2]));
	g_variant_builder_add(&builder, "{sv}", "building-key",
	                      g_variant_new_int32(lf_npc_get_building_key(npc)));
	g_variant_builder_add(&builder, "{sv}", "service",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_NPC_SERVICE,
	                                                           (gint)lf_npc_get_service(npc))));
	g_variant_builder_add(&builder, "{sv}", "quest-uid", g_variant_new_uint64(uid));
	g_variant_builder_add(&builder, "{sv}", "quest-resource", g_variant_new_uint32(resource));
	return g_variant_builder_end(&builder);
}

GVariant *
lf_npc_manager_save_state(LfNpcManager *self)
{
	GVariantBuilder builder;
	GVariantBuilder dead;
	GVariantBuilder persons;
	GHashTableIter iter;
	gpointer key;
	guint i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	/* the dead: static people killed anywhere (sorted, so saves compare) */
	{
		g_autoptr(GArray) ids = NULL;

		ids = g_array_new(FALSE, FALSE, sizeof(guint64));
		g_hash_table_iter_init(&iter, self->dead);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			g_array_append_val(ids, *(guint64 *)key);
		g_array_sort(ids, (GCompareFunc)lf_npc_compare_load_ids);
		g_variant_builder_init(&dead, G_VARIANT_TYPE("at"));
		for (i = 0; i < ids->len; i++)
			g_variant_builder_add(&dead, "t", g_array_index(ids, guint64, i));
	}

	/* the quest persons still assigned to a quest */
	g_variant_builder_init(&persons, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->kept->len; i++) {
		Kept *kept;

		kept = (Kept *)g_ptr_array_index(self->kept, i);
		if (lf_npc_is_dead(kept->npc) || !lf_npc_get_quest_person(kept->npc, NULL, NULL))
			continue;
		g_variant_builder_add_value(&persons, kept_to_variant(kept));
	}

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", KEY_VERSION,
	                      g_variant_new_uint32(LF_NPC_MANAGER_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", KEY_DEAD, g_variant_builder_end(&dead));
	g_variant_builder_add(&builder, "{sv}", KEY_QUEST_PERSONS, g_variant_builder_end(&persons));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* a quest person from its dictionary; NULL with an error when malformed */
static Kept *
kept_from_variant(
	GVariant  *dict,
	GError   **error
){
	g_autoptr(LfNpc) npc = NULL;
	g_autofree gchar *space = NULL;
	g_autofree gchar *kind_nick = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *service_nick = NULL;
	Kept *kept;
	guint64 load_id;
	guint64 uid;
	guint32 resource;
	gint32 faction;
	gint32 race;
	gint32 gender;
	gint32 archive;
	gint32 record;
	gint32 face;
	gint32 building_key;
	gdouble x;
	gdouble y;
	gdouble z;
	gint kind;
	gint service;
	gfloat p[3];

	if (!g_variant_lookup(dict, "load-id", "t", &load_id) ||
	    !g_variant_lookup(dict, "space", "s", &space) ||
	    !g_variant_lookup(dict, "quest-uid", "t", &uid) || uid == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "npcs: a quest person lacks its load id, space or quest");
		return NULL;
	}
	if (!g_variant_lookup(dict, "kind", "s", &kind_nick) ||
	    !lf_enum_from_nick(LF_TYPE_NPC_KIND, kind_nick, &kind))
		kind = LF_NPC_KIND_STATIC;
	resource = 0;
	faction = 0;
	race = LF_RACE_BRETON;
	gender = LF_MOBILE_GENDER_MALE;
	archive = -1;
	record = -1;
	face = -1;
	building_key = LF_BUILDING_KEY_NONE;
	x = 0.0;
	y = 0.0;
	z = 0.0;
	(void)g_variant_lookup(dict, "quest-resource", "u", &resource);
	(void)g_variant_lookup(dict, "faction", "i", &faction);
	(void)g_variant_lookup(dict, "race", "i", &race);
	(void)g_variant_lookup(dict, "gender", "i", &gender);
	(void)g_variant_lookup(dict, "archive", "i", &archive);
	(void)g_variant_lookup(dict, "record", "i", &record);
	(void)g_variant_lookup(dict, "face", "i", &face);
	(void)g_variant_lookup(dict, "building-key", "i", &building_key);
	(void)g_variant_lookup(dict, "x", "d", &x);
	(void)g_variant_lookup(dict, "y", "d", &y);
	(void)g_variant_lookup(dict, "z", "d", &z);
	(void)g_variant_lookup(dict, "name", "s", &name);

	npc = lf_npc_new((LfNpcKind)kind, load_id);
	lf_npc_set_name(npc, name);
	lf_npc_set_faction_id(npc, faction);
	lf_npc_set_appearance(npc, (LfRace)race, (LfMobileGender)gender, archive, record, face);
	p[0] = (gfloat)x;
	p[1] = (gfloat)y;
	p[2] = (gfloat)z;
	lf_npc_set_position(npc, p);
	lf_npc_set_building_key(npc, building_key);
	if (g_variant_lookup(dict, "service", "s", &service_nick) &&
	    lf_enum_from_nick(LF_TYPE_NPC_SERVICE, service_nick, &service))
		lf_npc_set_service(npc, (LfNpcService)service);
	lf_npc_set_quest_person(npc, uid, resource);

	kept = g_new0(Kept, 1);
	kept->npc = (LfNpc *)g_steal_pointer(&npc);
	kept->space_key = (gchar *)g_steal_pointer(&space);
	return kept;
}

/*
 * lf_npc_manager_restore_state:
 * Everything is checked before anything changes.  The people already
 * placed for the current space follow: the dead leave, the restored
 * quest persons of this space come in.
 */
gboolean
lf_npc_manager_restore_state(
	LfNpcManager  *self,
	GVariant      *state,
	GError       **error
){
	g_autoptr(GVariant) dead = NULL;
	g_autoptr(GVariant) persons = NULL;
	g_autoptr(GPtrArray) kept = NULL;
	guint32 version;
	GVariantIter iter;
	GVariant *child;
	gsize n;
	gsize i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "npcs: state is not a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, KEY_VERSION, "u", &version) ||
	    version > LF_NPC_MANAGER_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "npcs: missing or unsupported state version");
		return FALSE;
	}
	dead = g_variant_lookup_value(state, KEY_DEAD, NULL);
	persons = g_variant_lookup_value(state, KEY_QUEST_PERSONS, NULL);
	if ((dead != NULL && !g_variant_is_of_type(dead, G_VARIANT_TYPE("at"))) ||
	    (persons != NULL && !g_variant_is_of_type(persons, G_VARIANT_TYPE("aa{sv}")))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "npcs: malformed dead or quest persons");
		return FALSE;
	}

	/* --- stage the quest persons --- */
	kept = g_ptr_array_new_with_free_func(kept_free);
	if (persons != NULL) {
		g_variant_iter_init(&iter, persons);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			Kept *one;

			one = kept_from_variant(child, error);
			g_variant_unref(child);
			if (one == NULL)
				return FALSE;
			g_ptr_array_add(kept, one);
		}
	}

	/* --- apply --- */
	g_hash_table_remove_all(self->dead);
	if (dead != NULL) {
		const guint64 *ids;

		ids = (const guint64 *)g_variant_get_fixed_array(dead, &n, sizeof(guint64));
		for (i = 0; i < n; i++)
			mark_dead_id(self, ids[i]);
	}
	for (i = self->npcs->len; i > 0; i--) {
		LfNpc *npc;

		npc = (LfNpc *)g_ptr_array_index(self->npcs, i - 1);
		if (lf_npc_get_quest_person(npc, NULL, NULL) || is_dead_id(self, lf_npc_get_load_id(npc))) {
			if (is_dead_id(self, lf_npc_get_load_id(npc)))
				hide_flat(self, npc);
			drop_person(self, (guint)(i - 1));
		}
	}
	g_ptr_array_set_size(self->kept, 0);
	for (i = 0; i < kept->len; i++)
		g_ptr_array_add(self->kept, g_ptr_array_index(kept, i));
	g_ptr_array_set_free_func(kept, NULL);
	restore_kept(self);
	return TRUE;
}

/* --- private (lf-npc-private.h) --- */

gint
lf_npc_compare_load_ids(
	gconstpointer a,
	gconstpointer b
){
	guint64 x;
	guint64 y;

	x = *(const guint64 *)a;
	y = *(const guint64 *)b;
	return x < y ? -1 : (x > y ? 1 : 0);
}

LfMobileNpc *
lf_npc_manager_get_walker(
	LfNpcManager *self,
	LfNpc        *npc
){
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);
	g_return_val_if_fail(LF_IS_NPC(npc), NULL);

	return walker_of(self, npc, NULL);
}

guint
lf_npc_manager_get_mobile_count(LfNpcManager *self)
{
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);

	return self->mobiles->len;
}

guint
lf_npc_manager_get_max_population(LfNpcManager *self)
{
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);

	return self->max_population;
}

gboolean
lf_npc_manager_get_flat_index(
	LfNpcManager *self,
	LfNpc        *npc,
	guint        *index
){
	Body *body;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);

	body = (Body *)g_hash_table_lookup(self->bodies, npc);
	if (body == NULL || !body->has_flat)
		return FALSE;
	if (index != NULL)
		*index = body->flat_index;
	return TRUE;
}

guint
lf_npc_manager_get_pose_count(
	LfNpcManager *self,
	gboolean      seated
){
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);
	return seated ? self->seated : self->lying;
}

gint
lf_npc_manager_get_npc_pose(
	LfNpcManager *self,
	LfNpc        *npc
){
	Body *body;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);

	body = npc != NULL ? (Body *)g_hash_table_lookup(self->bodies, npc) : NULL;
	if (body == NULL)
		return 0;
	if (body->pose_model > 0)
		return 1;
	return body->seated ? 2 : 0;
}
