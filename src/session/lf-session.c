/*
 * lf-session.c - the GPU-free simulation root
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The session owns everything a running game needs without a window:
 * the world archives, the asset store, the world clock, the world and
 * its collision, the player motor, the action system, the activation,
 * the quick-start character, a seeded random source and the queue of
 * quests waiting for the quest machine (M7); since M3 also the game
 * tables, the player entity, the entity manager, the loot system, the
 * melee state and the save game (wired here by the M3 contract, U3.0;
 * each subsystem's behaviour is its unit's).  LfGame (U2.4) presents a
 * session; `librefall --no-window --new-game` runs it headless through
 * lf_session_run_headless().
 *
 * Time model (see LfSession in lf-session.h): lf_session_step() runs
 * whole simulation ticks.  With a fixed dt the step delta feeds an
 * accumulator so the simulation is deterministic regardless of frame
 * timing; otherwise one tick of the clamped frame delta runs.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "combat/lf-casting-private.h"
#include "items/lf-items-private.h"
#include "professions/lf-professions-private.h"

#include <math.h>
#include <string.h>

static void
apply_bow_left_hand(LfSession *self);

/* a step's accumulator may undershoot one fixed dt by rounding noise;
 * this much slack still counts as a full tick */

/* M24: fall_rescue(): how far under the terrain (outside) or under where
 * it last stood (inside) a falling body is lost, and how deep a floor is
 * looked for under it inside */
#define FALL_RESCUE_DEPTH (20.0f)
#define FALL_RESCUE_PROBE (200.0f)
/* ... and a move of the feet longer than this (flat, summed axes) in one
 * tick is a teleport: what was stood on before is forgotten */
#define FALL_RESCUE_JUMP  (30.0f)
/* ... and a body wedged (lf_player_motor_is_wedged()) and asked to walk
 * this many seconds is put back where it last stood on a floor */
#define FALL_RESCUE_WEDGED (4.0)
#define LF_SESSION_DT_EPSILON (1e-9)

/* the headless loop's frame length without a fixed dt (60 Hz) */
#define LF_SESSION_HEADLESS_DT (1.0 / 60.0)

/* M4: the save section of LfProgression's state */
#define LF_SESSION_PROGRESSION_SECTION "progression"

/* seed mixes of the weather's and the encounters' own random streams */
#define LF_SESSION_WEATHER_STREAM   (G_GUINT64_CONSTANT(0x5745415448455221))
#define LF_SESSION_ENCOUNTER_STREAM (G_GUINT64_CONSTANT(0x454e434f554e5452))

/* the hook owner of the session's own handlers */
#define LF_SESSION_HOOK_OWNER "session"

/* Daggerfall Unity's StreamingWorld start-up passes (main.c --overworld) */
#define LF_SESSION_COAST_PASSES     (2)
#define LF_SESSION_SMOOTH_THRESHOLD (20)

struct _LfSession {
	GObject         parent_instance;

	gdouble         message_seconds;  /* while "message" is emitted: the
	                                   * poster's display time, 0 default */

	LfConfig       *config;      /* owned */
	LfHookBus      *hooks;       /* owned */
	LfVfs          *vfs;         /* owned */
	LfAssets       *assets;      /* owned */
	LfMapsFile     *maps;        /* owned */
	LfBlocksFile   *blocks;      /* owned */
	LfWoodsFile    *woods;       /* owned, nullable */
	LfWorldTime    *clock;       /* owned */
	LfWorld        *world;       /* owned */
	LfPlayerMotor  *motor;       /* owned */
	LfActionSystem *actions;     /* owned */
	LfActivation   *activation;  /* owned */

	/* M7 acceptance: walk-on and walk-into triggers (contact_triggers()):
	 * session seconds, and when each object last received one */
	gdouble         contact_clock;
	GHashTable     *contact_times;   /* guint64* load id -> gdouble* */

	/* M3: game data (each nullable: missing data degrades) */
	LfTables            *tables;      /* owned (the shared default) */
	GPtrArray           *classes;     /* owned LfCareer*, nullable */
	LfMonsterFile       *monsters;    /* owned, nullable */
	LfItemsFile         *items_file;  /* owned, nullable */
	LfItemTemplateTable *templates;   /* owned, nullable */
	LfEnemyCatalog      *enemies;     /* owned, nullable */
	LfLootGenerator     *loot_gen;    /* owned, nullable */

	/* M3: simulation */
	LfRandom            *random;      /* owned */
	LfPlayer            *player;      /* owned */
	LfEntityManager     *entities;    /* owned */
	LfLootSystem        *loot;        /* owned */
	LfMelee             *melee;       /* owned */
	LfSaveGame          *save;        /* owned */
	guint                spawned_hook; /* entity-spawned: enemy equipment */

	/* M4: progression, rest, music, ambience, lighting (all GPU-free) */
	LfProgression       *progression; /* owned */
	LfRest              *rest;        /* owned */
	LfMusic             *music;       /* owned */
	LfAmbience          *ambience;    /* owned */
	LfLighting          *lighting;    /* owned */
	gboolean             player_dead;
	gfloat               last_ground[3];   /* M24: where the body last stood (fall_rescue()) */
	gboolean             has_last_ground;
	LfSpace              last_ground_space;
	gfloat               rescue_prev[3];   /* the feet at the last tick */
	gdouble              wedged_time;      /* seconds wedged, asked to walk */

	/* M5: magic (GPU-free) */
	LfMagic             *magic;       /* owned */
	LfSpellCast         *spell_cast;  /* owned */
	guint                magic_hooks[2]; /* new-game, load: round clock reset */

	/* lanes applied by the M6 contract: travel, encounters, weather
	 * (M8), automap (M8), quests (M7) */
	LfTravel            *travel;      /* owned */
	LfEncounters        *encounters;  /* owned */
	LfWeather           *weather;     /* owned */
	LfAutomap           *automap;     /* owned */
	LfQuestLibrary      *quest_library; /* owned, nullable (no quest data) */
	LfQuestSessionWorld *quest_world; /* owned */
	LfQuestMachine      *quest_machine; /* owned */

	/* M6: towns (GPU-free) */
	LfFactionTable      *factions;    /* owned */
	LfGuildManager      *guilds;      /* owned */
	LfBuildingDirectory *buildings;   /* owned */
	LfNpcManager        *npcs;        /* owned */
	LfMacros            *macros;      /* owned */
	LfTalkManager       *talk;        /* owned */
	LfEconomy           *economy;     /* owned */
	LfCrimeSystem       *crime;       /* owned */
	LfQuestLists        *quest_lists; /* owned, nullable (no quest data) */
	GArray              *m6_hooks;    /* guint handler ids on self->hooks */

	/* M7 contract: the lanes (movement, special) and the main quest */
	LfMovement          *movement;    /* owned: breath, drowning, motor skills */
	LfCurses            *curses;      /* owned: vampirism, lycanthropy */
	LfDaedraSummoning   *summoning;   /* owned: Daedra summoning service */
	LfCinematics        *cinematics;  /* owned: in-game videos */
	LfMainQuest         *main_quest;  /* owned: endings, story rules */
	gboolean             suppress_spawns; /* the next space keeps its enemies out */
	GPtrArray           *sections;    /* gchar * save sections registered */
	GRand          *rand;        /* owned */
	GPtrArray      *quests;      /* owned gchar *, NULL-terminated */
	gchar          *player_name;
	gchar          *player_class;
	LfMotorInput    input;       /* latched; yaw replaced per tick */
	gfloat          yaw;
	gfloat          pitch;
	/* M14 (U14.7): a VR controller's aim, lf_session_set_aim_ray() */
	gboolean        aim_set;
	gfloat          aim_origin[3];
	gfloat          aim_direction[3];
	gdouble         fixed_dt;
	gdouble         accumulator;
	gdouble         time;
	guint64         ticks;
	guint32         seed;
	gint            exit_code;
	/* M22 integration: a quit may be asked from the signal thread
	 * (SIGINT / SIGTERM, main.c): quit_claimed picks the first request,
	 * exit_code is written before quit is published, both atomically */
	gint            quit_claimed;
	gint            quit;
	/* M22 (U22.1): the control layer's pause and simulation speed */
	gboolean        paused;
	gdouble         time_scale;

	/* M15 (U15.1): the helm takes the player's input */
	LfSessionInputFilter input_filter;
	gpointer             input_filter_data;
	GDestroyNotify       input_filter_notify;
};

G_DEFINE_FINAL_TYPE(LfSession, lf_session, G_TYPE_OBJECT)

enum {
	SIGNAL_MESSAGE,
	SIGNAL_SOUND,
	SIGNAL_CONTAINER_OPENED,
	SIGNAL_PLAYER_DIED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_session_dispose(GObject *object)
{
	LfSession *self;

	self = LF_SESSION(object);

	/* U8.7: the formulas stop reporting to a bus that goes with us */
	if (self->hooks != NULL)
		lf_formula_hooks_uninstall(self->hooks);

	/* M3 dependants first: they hold the world and the player */
	if (self->spawned_hook != 0 && self->hooks != NULL)
		lf_hook_bus_disconnect(self->hooks, self->spawned_hook);
	self->spawned_hook = 0;
	{
		guint i;

		for (i = 0; i < G_N_ELEMENTS(self->magic_hooks); i++) {
			if (self->magic_hooks[i] != 0 && self->hooks != NULL)
				lf_hook_bus_disconnect(self->hooks, self->magic_hooks[i]);
			self->magic_hooks[i] = 0;
		}
	}
	if (self->save != NULL)
		lf_save_game_unregister_section(self->save, LF_SESSION_PROGRESSION_SECTION);
	/* M6 contract: the lanes' and M6 hooks, save sections and objects */
	if (self->m6_hooks != NULL) {
		guint i;

		for (i = 0; i < self->m6_hooks->len; i++)
			if (self->hooks != NULL)
				lf_hook_bus_disconnect(self->hooks, g_array_index(self->m6_hooks, guint, i));
		g_clear_pointer(&self->m6_hooks, g_array_unref);
	}
	if (self->sections != NULL) {
		guint i;

		for (i = 0; i < self->sections->len; i++)
			if (self->save != NULL)
				lf_save_game_unregister_section(self->save,
				                                (const gchar *)g_ptr_array_index(self->sections, i));
		g_clear_pointer(&self->sections, g_ptr_array_unref);
	}
	if (self->npcs != NULL)
		lf_npc_manager_attach(self->npcs, NULL);
	if (self->quest_world != NULL)
		lf_quest_session_world_attach(self->quest_world, NULL);
	/* M7 contract: the lanes' objects let go of the session first */
	if (self->movement != NULL)
		lf_movement_detach(self->movement);
	if (self->main_quest != NULL)
		lf_main_quest_detach(self->main_quest);
	if (self->curses != NULL)
		g_signal_handlers_disconnect_by_data(self->curses, self);
	if (self->summoning != NULL)
		g_signal_handlers_disconnect_by_data(self->summoning, self);
	g_clear_object(&self->main_quest);
	g_clear_object(&self->cinematics);
	g_clear_object(&self->summoning);
	g_clear_object(&self->curses);
	g_clear_object(&self->movement);
	g_clear_object(&self->quest_lists);
	g_clear_object(&self->crime);
	g_clear_object(&self->economy);
	g_clear_object(&self->talk);
	g_clear_object(&self->macros);
	g_clear_object(&self->npcs);
	g_clear_object(&self->buildings);
	g_clear_object(&self->guilds);
	g_clear_object(&self->factions);
	g_clear_object(&self->quest_machine);
	g_clear_object(&self->quest_world);
	g_clear_object(&self->quest_library);
	/* the automap's world connection goes with either object */
	g_clear_object(&self->automap);
	g_clear_object(&self->weather);
	g_clear_object(&self->encounters);
	g_clear_object(&self->travel);
	g_clear_object(&self->spell_cast);
	g_clear_object(&self->magic);
	g_clear_object(&self->lighting);
	g_clear_object(&self->ambience);
	g_clear_object(&self->music);
	g_clear_object(&self->rest);
	g_clear_object(&self->progression);
	g_clear_object(&self->save);
	g_clear_object(&self->melee);
	g_clear_object(&self->loot);
	g_clear_object(&self->entities);
	g_clear_object(&self->player);
	g_clear_object(&self->random);
	g_clear_object(&self->loot_gen);
	g_clear_object(&self->enemies);
	g_clear_object(&self->templates);
	g_clear_object(&self->items_file);
	g_clear_object(&self->monsters);
	g_clear_pointer(&self->classes, g_ptr_array_unref);
	g_clear_object(&self->tables);

	/* dependants first: activation and actions hold the world */
	g_clear_object(&self->activation);
	g_clear_object(&self->actions);
	g_clear_object(&self->motor);
	g_clear_object(&self->world);
	g_clear_object(&self->clock);
	g_clear_object(&self->assets);
	g_clear_object(&self->woods);
	g_clear_object(&self->blocks);
	g_clear_object(&self->maps);
	g_clear_object(&self->vfs);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	lf_session_set_input_filter(self, NULL, NULL, NULL);

	G_OBJECT_CLASS(lf_session_parent_class)->dispose(object);
}

static void
lf_session_finalize(GObject *object)
{
	LfSession *self;

	self = LF_SESSION(object);
	g_free(self->player_name);
	g_free(self->player_class);
	g_clear_pointer(&self->quests, g_ptr_array_unref);
	g_clear_pointer(&self->rand, g_rand_free);
	g_clear_pointer(&self->contact_times, g_hash_table_unref);

	G_OBJECT_CLASS(lf_session_parent_class)->finalize(object);
}

static void
lf_session_class_init(LfSessionClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_session_dispose;
	object_class->finalize = lf_session_finalize;

	/* documented in lf-session.h (LfSession::message) */
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);

	/* M3; documented in lf-session.h */
	signals[SIGNAL_SOUND] = g_signal_new("sound",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 6, G_TYPE_INT, G_TYPE_BOOLEAN, G_TYPE_DOUBLE, G_TYPE_DOUBLE,
		G_TYPE_DOUBLE, G_TYPE_DOUBLE);
	signals[SIGNAL_CONTAINER_OPENED] = g_signal_new("container-opened",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_CONTAINER);
	signals[SIGNAL_PLAYER_DIED] = g_signal_new("player-died",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_ENTITY);
}

static void
lf_session_init(LfSession *self)
{
	/* the quest queue is kept NULL-terminated for the getter */
	self->quests = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(self->quests, NULL);
	self->contact_times = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->time_scale = 1.0;
}

/* ------------------------------------------------------------------ */
/* Construction                                                         */

/*
 * forward_message:
 * "message" of LfActivation / LfActionSystem -> LfSession::message.
 */
static void
forward_message(
	GObject     *source,
	const gchar *text,
	gpointer     user_data
){
	(void)source;
	if (text != NULL)
		lf_session_post_message(LF_SESSION(user_data), text);
}

/*
 * on_space_changed:
 * Every transition, whoever started it (a new game, an activated door,
 * a script, a teleport action), puts the player at the world's arrival
 * point facing its heading; the pitch is kept.  LfWorld never moves the
 * player itself (docs/world/spaces.org).
 */
static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	LfSession *self;
	LfArrivalPoint arrival;

	(void)space;
	(void)previous;
	self = LF_SESSION(user_data);
	/* M5: missiles never cross into another space */
	if (self->spell_cast != NULL)
		lf_spell_cast_clear(self->spell_cast);
	if (!lf_world_get_arrival(world, &arrival))
		return;
	lf_session_teleport_player(self, arrival.position);
	lf_session_set_player_look(self, arrival.yaw, self->pitch);
}

/*
 * on_teleport_player:
 * "teleport-player" of LfActivation (ladders) and LfActionSystem
 * (teleport actions): feet position and heading in engine space.
 */
static void
on_teleport_player(
	GObject  *source,
	gdouble   x,
	gdouble   y,
	gdouble   z,
	gdouble   yaw,
	gpointer  user_data
){
	LfSession *self;
	gfloat feet[3];

	(void)source;
	self = LF_SESSION(user_data);
	feet[0] = (gfloat)x;
	feet[1] = (gfloat)y;
	feet[2] = (gfloat)z;
	lf_session_teleport_player(self, feet);
	lf_session_set_player_look(self, (gfloat)yaw, self->pitch);
}

/*
 * seed_random:
 * debug.seed > 0 is used as is; 0 derives a seed from the clocks.  A
 * derived seed is never 0, so lf_session_get_seed() always reports a
 * value that reproduces the run when given back as debug.seed.
 */
static void
seed_random(
	LfSession *self,
	gint       configured
){
	guint64 mix;

	if (configured > 0) {
		self->seed = (guint32)configured;
	} else {
		mix = (guint64)g_get_real_time() ^ ((guint64)g_get_monotonic_time() << 17);
		self->seed = (guint32)(mix ^ (mix >> 32));
		/* debug.seed is a non-negative gint: stay inside it */
		self->seed &= (guint32)G_MAXINT;
		if (self->seed == 0)
			self->seed = 1;
	}
	self->rand = g_rand_new_with_seed(self->seed);
}

/*
 * load_asset_world_data:
 * Every WorldData directory (any case, down to LF_ASSET_STORE_SEARCH_DEPTH)
 * of each installed asset pack, owned by "asset:ID", at
 * LF_WORLD_DATA_PRIORITY_ASSETS plus the pack's place in the load order:
 * below the loose directory, above the mods.  Earlier registrations of
 * these owners are dropped first, so a second session sees the packs as
 * they are now.
 */
static void
load_asset_world_data(
	LfSession   *self,
	LfWorldData *world_data
){
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(GPtrArray) installed = NULL;
	gboolean mount_dream;
	guint i;

	store = lf_asset_store_new_for_config(self->config);
	installed = lf_asset_store_list_installed(store, lf_asset_catalog_get_default());
	g_object_get(self->config, "world-pack-dream", &mount_dream, NULL);
	for (i = 0; i < installed->len; i++) {
		g_auto(GStrv) dirs = NULL;
		g_autofree gchar *owner = NULL;
		LfAssetManifest *manifest;
		guint j;

		manifest = (LfAssetManifest *)g_ptr_array_index(installed, i);
		/* the switch off leaves an installed DREAM pack out of the world data */
		if (!mount_dream && g_strcmp0(manifest->id, "dream") == 0)
			continue;
		owner = g_strdup_printf("asset:%s", manifest->id);
		lf_world_data_remove_owner(world_data, owner);
		dirs = lf_asset_store_find_dirs_named(store, manifest->id, LF_WORLD_DATA_DIRECTORY);
		for (j = 0; dirs[j] != NULL; j++) {
			g_autoptr(GError) load_error = NULL;
			gint loaded;

			loaded = lf_world_data_load_directory(world_data, dirs[j], owner,
			                                     LF_WORLD_DATA_PRIORITY_ASSETS + (gint)i, &load_error);
			if (loaded < 0)
				g_message("session: world data %s: %s", dirs[j], load_error->message);
			else if (loaded > 0)
				g_message("session: %d world-data override(s) from asset pack %s", loaded, manifest->id);
		}
	}
}

/*
 * attach_world_data:
 * M9 (U9.5): serves MAPS.BSA and BLOCKS.BSA through the VFS's world-data
 * registry (filled by the mods as they loaded) after loading the loose
 * WorldData directory into it, which wins over every mod, and the
 * downloaded asset packs' WorldData below it.  Reloading the
 * loose files first makes a second session on the same VFS see the
 * directory as it is now.  mods.world-data off keeps the classic data.
 */
static gboolean
attach_world_data(
	LfSession  *self,
	GError    **error
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) load_error = NULL;
	LfWorldData *world_data;
	gboolean enabled;
	gint loaded;

	g_object_get(self->config, "mods-world-data", &enabled, "mods-world-data-path", &path, NULL);
	if (path == NULL || path[0] == '\0') {
		g_free(path);
		path = g_build_filename(g_get_user_data_dir(), "librefall", LF_WORLD_DATA_DIRECTORY, NULL);
	} else {
		gchar *expanded;

		/* a leading ~/ is the home directory; the stored option stays as written */
		expanded = lf_fs_expand_user_path(path);
		g_free(path);
		path = expanded;
	}

	/*
	 * mods.world-data off still resolves the directory, so a pack switch
	 * can name it.  It does not load the loose files: that switch stays
	 * the one that mounts them.
	 */
	world_data = lf_world_data_get_for_vfs(self->vfs);
	if (enabled) {
		lf_world_data_remove_owner(world_data, "loose");
		loaded = lf_world_data_load_directory(world_data, path, "loose",
		                                     LF_WORLD_DATA_PRIORITY_LOOSE, &load_error);
		if (loaded < 0)
			g_message("session: world data %s: %s", path, load_error->message);
		else if (loaded > 0)
			g_message("session: %d world-data override(s) from %s", loaded, path);
		load_asset_world_data(self, world_data);

		lf_maps_file_set_world_data(self->maps, world_data);
		lf_blocks_file_set_world_data(self->blocks, world_data);
	}
	return lf_world_packs_check(self->config, path, world_data, error);
}

/*
 * open_archives:
 * MAPS.BSA (its sibling CLIMATE.PAK / POLITIC.PAK attach themselves)
 * and BLOCKS.BSA are required; WOODS.WLD is optional: without it the
 * dungeon and interiors still work, only the streamed exterior is
 * unavailable (LfWorld reports that when it is asked for one).  A file
 * that exists but cannot be read is always an error.
 */
static gboolean
open_archives(
	LfSession  *self,
	GError    **error
){
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *woods_path = NULL;

	maps_path = lf_vfs_find_arena2(self->vfs, "MAPS.BSA");
	blocks_path = lf_vfs_find_arena2(self->vfs, "BLOCKS.BSA");
	if (maps_path == NULL || blocks_path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s missing from %s", maps_path == NULL ? "MAPS.BSA" : "BLOCKS.BSA",
		            lf_vfs_get_arena2_path(self->vfs));
		return FALSE;
	}

	self->maps = lf_maps_file_new_from_file(maps_path, error);
	if (self->maps == NULL)
		return FALSE;
	self->blocks = lf_blocks_file_new_from_file(blocks_path, error);
	if (self->blocks == NULL)
		return FALSE;
	if (!attach_world_data(self, error))
		return FALSE;

	woods_path = lf_vfs_find_arena2(self->vfs, "WOODS.WLD");
	if (woods_path == NULL) {
		g_debug("session: WOODS.WLD missing from %s; no streamed exterior",
		        lf_vfs_get_arena2_path(self->vfs));
		return TRUE;
	}
	self->woods = lf_woods_file_new_from_file(woods_path, error);
	if (self->woods == NULL)
		return FALSE;

	/* StreamingWorld start-up: soften coasts and location surroundings */
	lf_terrain_dilate_coastal_climate(self->maps, LF_SESSION_COAST_PASSES);
	/* World of Daggerfall - Biomes: its climate map over the dilated coast */
	(void)lf_wod_biomes_apply_for_vfs(self->vfs, self->maps);
	if (!lf_terrain_smooth_location_neighbourhood(self->woods, self->maps,
	                                              LF_SESSION_SMOOTH_THRESHOLD, error))
		return FALSE;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* M3: game data and gameplay subsystems                                 */

/*
 * report_data:
 * Optional game data that is missing only degrades the game: a debug
 * line.  Data that exists but is broken or of an unknown version is
 * worth a warning.
 */
static void
report_data(
	const gchar  *what,
	const GError *error
){
	if (error == NULL)
		return;
	if (g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
		g_debug("session: %s unavailable: %s", what, error->message);
	else
		g_warning("session: %s unavailable: %s", what, error->message);
}

/*
 * load_game_data:
 * CLASS*.CFG, MONSTER.BSA and FALL.EXE, then what is built from them
 * (enemy catalog, item templates, loot generator).  Nothing here fails
 * the session: without monsters no enemy spawns, without FALL.EXE
 * containers stay empty and the player has no starting gear.
 */
static void
load_game_data(LfSession *self)
{
	g_autofree gchar *monster_path = NULL;
	g_autofree gchar *fall_exe = NULL;

	self->tables = (LfTables *)g_object_ref(lf_tables_get_default());

	{
		g_autoptr(GError) error = NULL;

		self->classes = lf_class_file_load_classes(self->vfs, &error);
		report_data("CLASS*.CFG", error);
	}

	monster_path = lf_vfs_find_arena2(self->vfs, "MONSTER.BSA");
	if (monster_path != NULL) {
		g_autoptr(GError) error = NULL;

		self->monsters = lf_monster_file_new_from_file(monster_path, &error);
		report_data("MONSTER.BSA", error);
	}

	fall_exe = lf_items_file_find(self->vfs);
	if (fall_exe != NULL) {
		g_autoptr(GError) error = NULL;

		self->items_file = lf_items_file_new_from_file(fall_exe, &error);
		report_data("FALL.EXE item templates", error);
	} else {
		/*
		 * find() is silent.  Say so at the default log level.
		 * g_message rather than g_warning: the test suite treats
		 * warnings as fatal, and a synthetic ARENA2 need not
		 * carry FALL.EXE.
		 */
		g_message("session: FALL.EXE item templates unavailable: "
		          "no FALL.EXE beside or inside ARENA2");
	}
	if (self->items_file != NULL) {
		g_autoptr(GError) error = NULL;

		self->templates = lf_item_template_table_new(self->items_file, self->tables, &error);
		report_data("item template table", error);
		apply_bow_left_hand(self);
	}
	if (self->templates != NULL) {
		g_autoptr(GError) error = NULL;

		self->loot_gen = lf_loot_generator_new(self->templates, self->tables, &error);
		report_data("loot tables", error);
		/* M7: loot books are real books at their price (U7.4's catalog) */
		if (self->loot_gen != NULL)
			lf_loot_generator_set_book_catalog(self->loot_gen, lf_book_catalog_for_session(self));
	}
	if (self->monsters != NULL || self->classes != NULL) {
		g_autoptr(GError) error = NULL;

		self->enemies = lf_enemy_catalog_new(self->tables, self->monsters, self->classes, &error);
		report_data("enemy catalog", error);
	}
}

/*
 * on_entity_died:
 * Every death, the player's or an enemy's: lf_death_handle() (corpse,
 * loot, the player-died hook; U3.5), then for the player the dead flag
 * and LfSession::player-died for the presentation.
 */
static void
on_entity_died(
	LfEntity *entity,
	LfEntity *killer,
	gpointer  user_data
){
	LfSession *self;

	self = LF_SESSION(user_data);
	lf_death_handle(self, entity, killer);
	if (self->player != NULL && entity == LF_ENTITY(self->player)) {
		self->player_dead = TRUE;
		g_signal_emit(self, signals[SIGNAL_PLAYER_DIED], 0, killer);
	}
}

/* every entity the manager adds reports its death to the session */
static void
on_entity_added(
	LfEntityManager *entities,
	LfEntity        *entity,
	gpointer         user_data
){
	(void)entities;
	g_signal_connect_object(entity, "died", G_CALLBACK(on_entity_died), user_data,
	                        (GConnectFlags)0);
	/* M5: the entity's magic reaches the session (registry, random, hooks) */
	lf_effect_manager_set_session(lf_entity_get_effects(entity), LF_SESSION(user_data));
}

/* LfEntityManager::sound: enemy barks and attack sounds, positional */
static void
on_entity_sound(
	LfEntityManager *entities,
	gint             clip,
	gdouble          x,
	gdouble          y,
	gdouble          z,
	gpointer         user_data
){
	gfloat position[3];

	(void)entities;
	position[0] = (gfloat)x;
	position[1] = (gfloat)y;
	position[2] = (gfloat)z;
	lf_session_play_sound(LF_SESSION(user_data), clip, position, 1.0f);
}

/*
 * on_entity_spawned:
 * A newly placed enemy (not one coming back from a previous visit or a
 * save, whose inventory and spells are part of its record) learns its
 * spells (M5, lf_enemy_spells_assign()) and gets DFU's starting
 * equipment: orcs, centaurs and class enemies are armed and armored
 * (lf_loot_generator_assign_enemy_equipment()).  Worn armor lowers the
 * enemy's armor values where it is better than the career's.
 */
static gboolean
on_entity_spawned(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSession *self;
	LfEnemy *enemy;
	gint values[LF_BODY_PART_FEET + 1];
	gint equipment_id;
	gint variant;
	gint level;
	guint i;

	self = LF_SESSION(user_data);
	if (lf_hook_event_get_boolean(event, "restored", FALSE))
		return FALSE;
	if (!LF_IS_ENEMY(lf_hook_event_get_subject(event)))
		return FALSE;
	enemy = LF_ENEMY(lf_hook_event_get_subject(event));

	/* M5: spellcasting enemies learn their spells (U5.3) */
	if (self->magic != NULL && !lf_entity_is_dead(LF_ENTITY(enemy))) {
		g_autoptr(GError) error = NULL;

		if (!lf_enemy_spells_assign(enemy, self->magic, &error))
			g_warning("session: enemy spells: %s", error->message);
	}
	if (self->loot_gen == NULL)
		return FALSE;
	if (lf_entity_is_dead(LF_ENTITY(enemy)) ||
	    lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(enemy))) > 0)
		return FALSE;
	/* an enemy pack's EquipmentTable arms a class as the class it names */
	equipment_id = lf_enemy_get_definition(enemy) != NULL
	               ? lf_mobile_enemy_get_equipment_id(lf_enemy_get_definition(enemy))
	               : lf_enemy_get_mobile_id(enemy);
	variant = lf_loot_generator_get_equipment_variant(self->loot_gen, equipment_id,
	                                                  lf_entity_get_kind(LF_ENTITY(enemy)),
	                                                  self->random);
	if (variant < 0)
		return FALSE;
	level = self->player != NULL ? lf_entity_get_level(LF_ENTITY(self->player)) : 1;
	lf_loot_generator_assign_enemy_equipment(self->loot_gen, LF_ENTITY(enemy), equipment_id, level,
	                                         variant, self->random);
	lf_equip_table_get_armor_values(lf_entity_get_equipment(LF_ENTITY(enemy)), values);
	for (i = 0; i <= (guint)LF_BODY_PART_FEET; i++) {
		if (values[i] < lf_entity_get_armor_value(LF_ENTITY(enemy), (LfBodyPart)i))
			lf_entity_set_armor_value(LF_ENTITY(enemy), (LfBodyPart)i, values[i]);
	}
	return FALSE;
}

/* debug.god-mode changed (a script, the console): the player follows */
static void
on_god_mode_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfSession *self;
	gboolean god_mode;

	(void)pspec;
	self = LF_SESSION(user_data);
	if (self->player == NULL)
		return;
	g_object_get(config, "debug-god-mode", &god_mode, NULL);
	lf_player_set_god_mode(self->player, god_mode);
}

/* M4: the progression's save section (lf_save_game_register_section()) */
static GVariant *
save_progression(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_progression_save_state(LF_PROGRESSION(user_data));
}

static gboolean
load_progression(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	return lf_progression_restore_state(LF_PROGRESSION(user_data), state, error);
}

/*
 * create_m4:
 * M4 subsystems (wired by the M4 contract, U4.0): progression and rest
 * (U4.3), song manager and ambience (U4.5), lighting (U4.6).  Created
 * before the default player so lf_session_set_player() reaches them.
 */
static void
create_m4(LfSession *self)
{
	self->progression = lf_progression_new(self->config, self->hooks);
	self->rest = lf_rest_new(self->config, self->hooks);
	self->music = lf_music_new(self->config, self->hooks, self->tables);
	self->ambience = lf_ambience_new(self->config);
	self->lighting = lf_lighting_new(self->config);
	if (self->save != NULL)
		lf_save_game_register_section(self->save, LF_SESSION_PROGRESSION_SECTION,
		                              LF_SAVE_VERSION_PROGRESSION, save_progression, load_progression,
		                              g_object_ref(self->progression), g_object_unref);
}

/* M5: a new game or a load restarts the magic round clock */
static gboolean
on_magic_clock_reset(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSession *self;

	(void)event;
	self = LF_SESSION(user_data);
	if (self->magic != NULL)
		lf_magic_reset_round_clock(self->magic, self->clock);
	return FALSE;
}

/*
 * create_m5:
 * M5 subsystems (wired by the M5 contract, U5.0): the magic system
 * (registry, SPELLS.STD, MAGIC.DEF, round clock) and the spell caster
 * (U5.3).  Created before the default player so lf_session_set_player()
 * hands the player's effect manager the session.
 */
static void
create_m5(LfSession *self)
{
	self->magic = lf_magic_new(self->config, self->hooks, self->vfs);
	self->spell_cast = lf_spell_cast_new(self);
	self->magic_hooks[0] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, "session",
	                                                on_magic_clock_reset, self, NULL, -100);
	self->magic_hooks[1] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, "session",
	                                                on_magic_clock_reset, self, NULL, -100);
}

/* ------------------------------------------------------------------ */
/* Lanes and M6 (wired by the M6 contract, U6.0)                        */

/*
 * SESSION_SECTION:
 * The save section adapters of one subsystem: save is its
 * <prefix>_save_state(), load its <prefix>_restore_state().  A section
 * that fails to restore is logged and skipped (the subsystem keeps a
 * fresh state) rather than failing the whole load, as the lanes asked
 * for the automap and the quests; an absent section (an older save)
 * leaves the subsystem as it is.
 */
#define SESSION_SECTION(name, Type, prefix) \
static GVariant * \
save_##name( \
	gpointer   user_data, \
	GError   **error \
){ \
	(void)error; \
	return prefix##_save_state((Type *)user_data); \
} \
\
static gboolean \
load_##name( \
	GVariant  *state, \
	gpointer   user_data, \
	GError   **error \
){ \
	g_autoptr(GError) local = NULL; \
\
	(void)error; \
	if (!prefix##_restore_state((Type *)user_data, state, &local)) \
		g_message("session: save section \"%s\" skipped: %s", #name, local->message); \
	return TRUE; \
}

SESSION_SECTION(travel, LfTravel, lf_travel)
SESSION_SECTION(weather, LfWeather, lf_weather)
SESSION_SECTION(automap, LfAutomap, lf_automap)
SESSION_SECTION(quests, LfQuestMachine, lf_quest_machine)
SESSION_SECTION(factions, LfFactionTable, lf_faction_table)
SESSION_SECTION(guilds, LfGuildManager, lf_guild_manager)
SESSION_SECTION(buildings, LfBuildingDirectory, lf_building_directory)
SESSION_SECTION(npcs, LfNpcManager, lf_npc_manager)
SESSION_SECTION(talk, LfTalkManager, lf_talk_manager)
SESSION_SECTION(economy, LfEconomy, lf_economy)
SESSION_SECTION(crime, LfCrimeSystem, lf_crime_system)
SESSION_SECTION(curses, LfCurses, lf_curses)
SESSION_SECTION(daedra, LfDaedraSummoning, lf_daedra_summoning)
SESSION_SECTION(mainquest, LfMainQuest, lf_main_quest)

/* registers one section and remembers its name for dispose */
static void
add_section(
	LfSession          *self,
	const gchar        *name,
	guint               version,
	LfSaveSectionSave   save,
	LfSaveSectionLoad   load,
	gpointer            object
){
	if (self->save == NULL)
		return;
	lf_save_game_register_section(self->save, name, version, save, load, g_object_ref(object),
	                              g_object_unref);
	g_ptr_array_add(self->sections, g_strdup(name));
}

/* connects a session handler and remembers it for dispose */
static void
add_hook(
	LfSession      *self,
	LfHookPoint     point,
	LfHookFunc      callback,
	gint            priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, LF_SESSION_HOOK_OWNER, callback, self,
	                              NULL, priority);
	g_array_append_val(self->m6_hooks, id);
}

/* --- quest machine and session world signals become hooks --- */

/* the quest name of a run, or "" */
static const gchar *
quest_name_of(
	LfSession *self,
	guint64    uid
){
	LfQuest *quest;

	quest = self->quest_machine != NULL ? lf_quest_machine_get_quest(self->quest_machine, uid)
	                                    : NULL;
	return quest != NULL && lf_quest_get_name(quest) != NULL ? lf_quest_get_name(quest) : "";
}

static void
on_quest_started(
	LfQuestMachine *machine,
	guint64         uid,
	const gchar    *name,
	gpointer        user_data
){
	g_autoptr(LfHookEvent) event = NULL;
	LfSession *self;
	LfQuest *quest;
	const gchar *nick;

	self = LF_SESSION(user_data);
	event = lf_hook_event_new(LF_HOOK_QUEST_STARTED);
	lf_hook_event_set_int(event, "uid", (gint64)uid);
	lf_hook_event_set_string(event, "quest", name != NULL ? name : "");
	quest = lf_quest_machine_get_quest(machine, uid);
	if (quest != NULL) {
		nick = lf_enum_to_nick(LF_TYPE_QUEST_SOURCE_KIND, (gint)lf_quest_get_source(quest));
		if (nick != NULL)
			lf_hook_event_set_string(event, "source", nick);
		if (lf_quest_get_display_name(quest) != NULL)
			lf_hook_event_set_string(event, "display-name", lf_quest_get_display_name(quest));
	}
	lf_hook_bus_emit(self->hooks, event);
}

static void
on_quest_ended(
	LfQuestMachine *machine,
	guint64         uid,
	const gchar    *name,
	gboolean        success,
	gpointer        user_data
){
	g_autoptr(LfHookEvent) event = NULL;

	(void)machine;
	event = lf_hook_event_new(LF_HOOK_QUEST_ENDED);
	lf_hook_event_set_int(event, "uid", (gint64)uid);
	lf_hook_event_set_string(event, "quest", name != NULL ? name : "");
	lf_hook_event_set_boolean(event, "success", success);
	lf_hook_bus_emit(LF_SESSION(user_data)->hooks, event);
}

static void
on_quest_task_changed(
	LfQuestMachine *machine,
	guint64         uid,
	const gchar    *task,
	gboolean        set,
	gpointer        user_data
){
	g_autoptr(LfHookEvent) event = NULL;
	LfSession *self;

	(void)machine;
	self = LF_SESSION(user_data);
	if (lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_QUEST_TASK_SET) == 0)
		return;
	event = lf_hook_event_new(LF_HOOK_QUEST_TASK_SET);
	lf_hook_event_set_int(event, "uid", (gint64)uid);
	lf_hook_event_set_string(event, "quest", quest_name_of(self, uid));
	lf_hook_event_set_string(event, "task", task != NULL ? task : "");
	lf_hook_event_set_boolean(event, "set", set);
	lf_hook_bus_emit(self->hooks, event);
}

static void
on_quest_show_message(
	LfQuestSessionWorld *world,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	gchar              **lines,
	gpointer             user_data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *text = NULL;
	LfSession *self;
	const gchar *nick;

	(void)world;
	self = LF_SESSION(user_data);
	event = lf_hook_event_new(LF_HOOK_QUEST_MESSAGE);
	lf_hook_event_set_int(event, "uid", (gint64)uid);
	lf_hook_event_set_string(event, "quest", quest_name_of(self, uid));
	lf_hook_event_set_int(event, "message", (gint64)message);
	nick = lf_enum_to_nick(LF_TYPE_QUEST_MESSAGE_KIND, (gint)kind);
	if (nick != NULL)
		lf_hook_event_set_string(event, "kind", nick);
	text = lines != NULL ? g_strjoinv("\n", lines) : g_strdup("");
	lf_hook_event_set_string(event, "text", text);
	lf_hook_bus_emit(self->hooks, event);
}

static void
on_quest_show_prompt(
	LfQuestSessionWorld *world,
	guint64              uid,
	guint                prompt,
	guint                message,
	gchar              **lines,
	gpointer             user_data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *text = NULL;
	LfSession *self;

	(void)world;
	self = LF_SESSION(user_data);
	event = lf_hook_event_new(LF_HOOK_QUEST_PROMPT);
	lf_hook_event_set_int(event, "uid", (gint64)uid);
	lf_hook_event_set_string(event, "quest", quest_name_of(self, uid));
	lf_hook_event_set_int(event, "prompt", (gint64)prompt);
	lf_hook_event_set_int(event, "message", (gint64)message);
	text = lines != NULL ? g_strjoinv("\n", lines) : g_strdup("");
	lf_hook_event_set_string(event, "text", text);
	/* consumed: a handler (a script, the message box) answers it */
	lf_hook_bus_emit(self->hooks, event);
}

static void
on_quest_request(
	LfQuestSessionWorld *world,
	guint64              uid,
	const gchar         *request,
	gint                 value,
	const gchar         *text,
	gpointer             user_data
){
	g_autoptr(LfHookEvent) event = NULL;
	LfSession *self;

	(void)world;
	self = LF_SESSION(user_data);
	event = lf_hook_event_new(LF_HOOK_QUEST_REQUEST);
	lf_hook_event_set_int(event, "uid", (gint64)uid);
	lf_hook_event_set_string(event, "request", request != NULL ? request : "");
	lf_hook_event_set_int(event, "value", value);
	lf_hook_event_set_string(event, "text", text != NULL ? text : "");
	if (!lf_hook_bus_emit(self->hooks, event))
		g_debug("session: quest %" G_GUINT64_FORMAT " request %s (%d) not handled", uid,
		        request != NULL ? request : "?", value);
}

/*
 * on_location_enter:
 * The traveller knows the place (PlayerGPS.DiscoverLocation), the
 * building directory follows the town, quests hear "pc enters".
 */
static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSession *self;
	LfLocation *location;
	gint map_x;
	gint map_y;

	(void)event;
	self = LF_SESSION(user_data);
	location = self->world != NULL ? lf_world_get_location(self->world) : NULL;
	if (self->world != NULL && lf_world_get_map_pixel(self->world, &map_x, &map_y) &&
	    self->travel != NULL)
		lf_travel_discover(self->travel, map_x, map_y);
	if (self->buildings != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_building_directory_set_location(self->buildings, location, self->blocks,
		                                        self->factions, &error))
			g_warning("session: building directory: %s", error->message);
	}
	if (self->quest_machine != NULL)
		lf_quest_machine_location_entered(self->quest_machine,
			location != NULL ? (gint)lf_location_get_summary(location)->location_type : -1);
	return FALSE;
}

/* "pc exits"; the directory forgets the town */
static gboolean
on_location_exit(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSession *self;

	(void)event;
	self = LF_SESSION(user_data);
	if (self->quest_machine != NULL)
		lf_quest_machine_location_exited(self->quest_machine);
	return FALSE;
}

/* the quests the new game queued (_TUTOR__, _BRISIEN), minus quests.disabled */
static void
start_pending_quests(LfSession *self)
{
	g_auto(GStrv) disabled = NULL;
	const gchar * const *pending;
	guint i;

	if (self->quest_machine == NULL || self->quest_library == NULL)
		return;
	g_object_get(self->config, "quests-disabled", &disabled, NULL);
	pending = lf_session_get_pending_quests(self);
	for (i = 0; pending[i] != NULL; i++) {
		g_autoptr(GError) error = NULL;

		if (disabled != NULL && g_strv_contains((const gchar * const *)disabled, pending[i]))
			continue;
		if (lf_quest_machine_start_quest_by_name(self->quest_machine, pending[i], &error) != 0)
			continue;
		/* data without the quest (a demo, a test tree) only degrades */
		if (g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
			g_debug("session: quest %s: %s", pending[i], error->message);
		else
			g_message("session: quest %s: %s", pending[i], error->message);
	}
	lf_session_clear_pending_quests(self);
}

/*
 * Fixed Desert Architecture ships THIEBL00.RMB_bubissidata for
 * Bubissidata (location 20-2, Sentinel).  A new game clears variants
 * first, and a load applies the save first, so this runs at the end of
 * both hooks and wins while the bundle is mounted.  Absent, a saved
 * choice is left as the save has it.
 */
static void
select_fixed_desert_architecture(LfSession *self)
{
	g_autoptr(GPtrArray) sources = NULL;
	LfWorldData *world_data;
	gboolean mounted;
	guint i;

	if (self->vfs == NULL)
		return;
	sources = lf_vfs_get_sources(self->vfs);
	mounted = FALSE;
	for (i = 0; sources != NULL && i < sources->len; i++) {
		GObject *source;

		source = (GObject *)g_ptr_array_index(sources, i);
		if (LF_IS_DFMOD(source) && lf_dfmod_is_fixed_desert_architecture(LF_DFMOD(source))) {
			mounted = TRUE;
			break;
		}
	}
	if (!mounted)
		return;
	world_data = lf_world_data_get_for_vfs(self->vfs);
	if (world_data == NULL)
		return;
	(void)lf_world_data_select_variant(world_data, "THIEBL00.RMB.json@20-2", "_bubissidata");
}

/*
 * on_new_game:
 * A new game: fresh towns and law, an empty automap, then the start
 * quests.  Runs early so later handlers see the quests running.
 */
static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSession *self;

	(void)event;
	self = LF_SESSION(user_data);
	lf_faction_table_reset(self->factions);
	lf_guild_manager_reset(self->guilds);
	lf_talk_manager_reset(self->talk);
	lf_economy_reset(self->economy);
	lf_crime_system_reset(self->crime);
	lf_automap_hide_all(self->automap);
	/* G7: the old game's chosen world-data variants */
	if (self->vfs != NULL)
		lf_world_data_clear_variants(lf_world_data_get_for_vfs(self->vfs));
	if (self->encounters != NULL)
		lf_encounters_prevent_spawns(self->encounters, self);
	/* the old game's quests end with it: a second new game in the same
	 * session (death screen without saves, title -> New Game) would
	 * otherwise run _TUTOR__ and _BRISIEN twice */
	if (self->quest_machine != NULL)
		lf_quest_machine_reset(self->quest_machine);
	/* M7 contract: the special lane and the main quest start over */
	if (self->curses != NULL)
		lf_curses_session_reset(self->curses, FALSE);
	if (self->summoning != NULL)
		lf_daedra_summoning_reset(self->summoning);
	if (self->cinematics != NULL)
		lf_cinematics_clear(self->cinematics);
	if (self->main_quest != NULL)
		lf_main_quest_reset(self->main_quest);
	start_pending_quests(self);
	select_fixed_desert_architecture(self);
	return FALSE;
}

/* a load: no wandering monster right at the arrival */
static gboolean
on_loaded(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSession *self;

	(void)event;
	self = LF_SESSION(user_data);
	if (self->encounters != NULL)
		lf_encounters_prevent_spawns(self->encounters, self);
	/* M7 contract: a save without the "curses" section adopts the
	 * loaded player; queued cinematics belong to the old game */
	if (self->curses != NULL)
		lf_curses_session_reset(self->curses, TRUE);
	if (self->cinematics != NULL)
		lf_cinematics_clear(self->cinematics);
	select_fixed_desert_architecture(self);
	return FALSE;
}

/*
 * apply_loot_filter_config:
 * M21 (U21.4): loot.filter-enabled, loot.filter-profile and
 * loot.filter-auto-take.  A profile is (re)loaded only when the option's
 * name changed, so the editor's live edits survive unrelated config
 * changes; a profile that does not load is reported and the classic
 * filter stays.
 */
static void
apply_loot_filter_config(LfSession *self)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *profile = NULL;
	LfLootFilter *filter;
	gboolean enabled;
	gboolean auto_take;

	if (self->loot == NULL)
		return;
	g_object_get(self->config, "loot-filter-enabled", &enabled, "loot-filter-profile", &profile,
	             "loot-filter-auto-take", &auto_take, NULL);
	filter = lf_loot_system_get_filter(self->loot);
	if (profile != NULL && g_strcmp0(profile, (const gchar *)g_object_get_data(G_OBJECT(filter), "lf-loaded-profile")) != 0) {
		g_object_set_data_full(G_OBJECT(filter), "lf-loaded-profile", g_strdup(profile), g_free);

		/* the editor saves a profile and names it here: it is what the filter holds already */
		if (g_strcmp0(profile, lf_loot_filter_get_name(filter)) != 0 &&
		    !lf_loot_filter_load_profile(filter, NULL, profile, &error)) {
			g_warning("loot filter: %s; the classic filter stays", error->message);
			lf_loot_filter_apply_preset(filter, "classic");
		}
	}
	lf_loot_filter_set_enabled(filter, enabled);
	lf_loot_system_set_auto_take(self->loot, auto_take);
}

/* the loot.filter-* options changed */
static void
on_loot_filter_option_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	(void)pspec;
	apply_loot_filter_config(LF_SESSION(user_data));
}

/* map.*, debug.reveal-automap, travel.*, world.random-encounters */
static void
apply_lane_config(LfSession *self)
{
	gboolean travel_encounters;
	gboolean ship_passage;
	gboolean world_encounters;
	gint memory;

	g_object_get(self->config,
	             "travel-random-encounters", &travel_encounters,
	             "travel-ship-passage", &ship_passage,
	             "world-random-encounters", &world_encounters,
	             "map-dungeon-memory", &memory,
	             NULL);
	lf_travel_set_encounters(self->travel, travel_encounters);
	lf_travel_set_ship_passage(self->travel, ship_passage);
	lf_encounters_set_enabled(self->encounters, world_encounters);
	lf_automap_set_memory_limit(self->automap, (guint)memory);
	apply_loot_filter_config(self);
}

static gboolean
on_config_loaded(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	apply_lane_config(LF_SESSION(user_data));
	return FALSE;
}

/* debug.reveal-automap: every space whole on arrival */
static void
on_automap_space(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	LfSession *self;
	gboolean reveal;

	(void)world;
	(void)space;
	(void)previous;
	self = LF_SESSION(user_data);
	g_object_get(self->config, "debug-reveal-automap", &reveal, NULL);
	if (reveal && self->automap != NULL)
		lf_automap_reveal_all(self->automap);
}

/*
 * create_quests:
 * The quest library (quests.source, quests.dfu-path) on the install's
 * ARENA2; a configuration error is reported and the game runs without
 * quests.  The session world and the machine always exist, so scripts
 * and saves find them.
 */
static void
create_quests(LfSession *self)
{
	g_autofree gchar *source = NULL;
	g_autofree gchar *dfu_path = NULL;
	LfQuestSourceMode mode;
	gboolean countdown;

	g_object_get(self->config, "quests-source", &source, "quests-dfu-path", &dfu_path,
	             "ui-quest-clocks-as-countdown", &countdown, NULL);
	if (!lf_quest_source_mode_parse(source, &mode)) {
		g_warning("session: quests.source \"%s\" is not qbn, dfu or qbn+dfu-override; "
		          "using qbn", source != NULL ? source : "");
		mode = LF_QUEST_SOURCE_MODE_QBN;
	}
	{
		g_autoptr(GError) error = NULL;

		self->quest_library = lf_quest_library_new(lf_vfs_get_arena2_path(self->vfs),
		                                           dfu_path != NULL && *dfu_path != '\0'
		                                           ? dfu_path : NULL,
		                                           mode, &error);
		if (self->quest_library == NULL)
			g_message("session: no quests: %s", error->message);
	}
	/* foes.expansion: the pack's new enemies are quest foes by name */
	if (self->quest_library != NULL && self->enemies != NULL &&
	    lf_quest_library_get_tables(self->quest_library) != NULL)
		lf_enemy_expansion_register_quest_foes(self->enemies,
		                                       lf_quest_library_get_tables(self->quest_library));

	self->quest_world = lf_quest_session_world_new(self);
	self->quest_machine = lf_quest_machine_new(LF_QUEST_WORLD(self->quest_world));
	lf_quest_machine_set_seed(self->quest_machine, (guint64)self->seed);
	lf_quest_machine_set_clocks_as_countdown(self->quest_machine, countdown);
	if (self->quest_library != NULL) {
		lf_quest_library_attach(self->quest_library, self->quest_machine);
		self->quest_lists = lf_quest_lists_new(self->quest_library);
	}
	lf_quest_session_world_attach(self->quest_world, self->quest_machine);

	g_signal_connect_object(self->quest_machine, "quest-started",
	                        G_CALLBACK(on_quest_started), self, (GConnectFlags)0);
	g_signal_connect_object(self->quest_machine, "quest-ended",
	                        G_CALLBACK(on_quest_ended), self, (GConnectFlags)0);
	g_signal_connect_object(self->quest_machine, "task-changed",
	                        G_CALLBACK(on_quest_task_changed), self, (GConnectFlags)0);
	g_signal_connect_object(self->quest_world, "show-message",
	                        G_CALLBACK(on_quest_show_message), self, (GConnectFlags)0);
	g_signal_connect_object(self->quest_world, "show-prompt",
	                        G_CALLBACK(on_quest_show_prompt), self, (GConnectFlags)0);
	g_signal_connect_object(self->quest_world, "request",
	                        G_CALLBACK(on_quest_request), self, (GConnectFlags)0);
	add_section(self, "quests", LF_SAVE_VERSION_QUESTS, save_quests, load_quests, self->quest_machine);
}

/*
 * save_world_variants, load_world_variants:
 * G7: the world-data variants the game chose (a quest's world update, a
 * script's lf.worlddata.select_variant()), section "world-variants"
 * version 1: an a{sv} with "variants" (a(ss): file name, variant).  A
 * save without it has none; a broken one is refused and costs only them.
 */
static GVariant *
save_world_variants(
	gpointer   user_data,
	GError   **error
){
	g_auto(GStrv) chosen = NULL;
	GVariantBuilder builder;
	GVariantBuilder list;
	guint i;

	(void)error;
	chosen = lf_world_data_list_variants(LF_WORLD_DATA(user_data));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_init(&list, G_VARIANT_TYPE("a(ss)"));
	for (i = 0; chosen[i] != NULL; i++) {
		gchar *tab;

		tab = strchr(chosen[i], '\t');
		if (tab == NULL)
			continue;
		*tab = '\0';
		g_variant_builder_add(&list, "(ss)", chosen[i], tab + 1);
	}
	g_variant_builder_add(&builder, "{sv}", "variants", g_variant_builder_end(&list));
	return g_variant_builder_end(&builder);
}

static gboolean
load_world_variants(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) variants = NULL;
	g_autoptr(GPtrArray) files = NULL;
	g_autoptr(GPtrArray) names = NULL;
	LfWorldData *world_data;
	GVariantDict dict;
	GVariantIter iter;
	const gchar *file;
	const gchar *variant;
	guint i;

	world_data = LF_WORLD_DATA(user_data);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world variants: the state is not a{sv}");
		return FALSE;
	}
	g_variant_dict_init(&dict, state);
	variants = g_variant_dict_lookup_value(&dict, "variants", G_VARIANT_TYPE("a(ss)"));
	g_variant_dict_clear(&dict);
	if (variants == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world variants: \"variants\" is missing or mistyped");
		return FALSE;
	}

	/* staged first; a file that names no place is skipped by the selection */
	files = g_ptr_array_new_with_free_func(g_free);
	names = g_ptr_array_new_with_free_func(g_free);
	g_variant_iter_init(&iter, variants);
	while (g_variant_iter_next(&iter, "(&s&s)", &file, &variant)) {
		g_ptr_array_add(files, g_strdup(file));
		g_ptr_array_add(names, g_strdup(variant));
	}
	lf_world_data_clear_variants(world_data);
	for (i = 0; i < files->len; i++)
		lf_world_data_select_variant(world_data, (const gchar *)g_ptr_array_index(files, i),
		                             (const gchar *)g_ptr_array_index(names, i));
	return TRUE;
}

/*
 * on_travel_discovered:
 * G7: a location showed on the map for the first time: %LF_HOOK_LOCATION_DISCOVERED
 * (the "map discovery" achievements count it by its pixel).
 */
static void
on_travel_discovered(
	LfTravel *travel,
	gint      map_x,
	gint      map_y,
	gpointer  user_data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(LfLocation) location = NULL;
	LfSession *self;
	LfMapsFile *maps;
	guint region;
	guint index;

	(void)travel;
	self = LF_SESSION(user_data);
	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_LOCATION_DISCOVERED);
	lf_hook_event_set_int(event, "map-x", map_x);
	lf_hook_event_set_int(event, "map-y", map_y);
	lf_hook_event_set_int(event, "pixel", lf_map_coords_get_map_pixel_id(map_x, map_y));
	maps = self->world != NULL ? lf_world_get_maps(self->world) : NULL;
	if (maps != NULL && lf_maps_file_find_location_at_map_pixel(maps, map_x, map_y, &region, &index, NULL))
		location = lf_maps_file_get_location(maps, region, index, NULL);
	lf_hook_event_set_string(event, "name", location != NULL ? lf_location_get_name(location) : "");
	lf_hook_event_set_string(event, "region", location != NULL ? lf_location_get_region_name(location) : "");
	lf_hook_bus_emit(self->hooks, event);
}

/*
 * create_lanes:
 * The merged lanes' session objects: fast travel, random encounters,
 * the weather (M8 travel lane), the automap (M8 automap lane) and the
 * quest machine (M7 quest lane), with their save sections and hooks.
 */
static void
create_lanes(LfSession *self)
{
	self->travel = lf_travel_new();
	g_signal_connect(self->travel, "discovered", G_CALLBACK(on_travel_discovered), self);
	self->encounters = lf_encounters_new();
	self->weather = lf_weather_new(self->tables, self->hooks);
	/* streams of their own (DFU rolls weather and wandering monsters apart
	 * from its game random), so neither shifts combat, loot or AI rolls */
	{
		g_autoptr(LfRandom) weather_random = NULL;
		g_autoptr(LfRandom) encounter_random = NULL;

		weather_random = lf_random_new((guint64)self->seed ^ LF_SESSION_WEATHER_STREAM);
		encounter_random = lf_random_new((guint64)self->seed ^ LF_SESSION_ENCOUNTER_STREAM);
		lf_weather_set_random(self->weather, weather_random);
		lf_encounters_set_random(self->encounters, encounter_random);
	}
	self->automap = lf_automap_new();
	lf_automap_attach(self->automap, self);
	apply_lane_config(self);
	g_signal_connect_object(self->world, "space-changed", G_CALLBACK(on_automap_space),
	                        self, G_CONNECT_AFTER);

	add_section(self, "travel", LF_SAVE_VERSION_TRAVEL, save_travel, load_travel, self->travel);
	/* G7: the world-data variants chosen (the registry belongs to the VFS) */
	if (self->vfs != NULL)
		add_section(self, "world-variants", LF_SAVE_VERSION_WORLD_VARIANTS, save_world_variants,
		            load_world_variants, lf_world_data_get_for_vfs(self->vfs));
	add_section(self, "weather", LF_SAVE_VERSION_WEATHER, save_weather, load_weather, self->weather);
	add_section(self, "automap", LF_SAVE_VERSION_AUTOMAP, save_automap, load_automap, self->automap);

	create_quests(self);
}

/*
 * create_m6:
 * M6 subsystems (wired by the M6 contract, U6.0; each unit implements
 * its own): factions and guilds (U6.2), the building directory (U6.2),
 * the people (U6.3), macros and talk (U6.4), the economy (U6.5), the law
 * (U6.6).  Missing FACTION.TXT degrades to an empty faction table.
 */
static void
create_m6(LfSession *self)
{
	{
		g_autoptr(GError) error = NULL;

		self->factions = lf_faction_table_new_from_vfs(self->vfs, self->hooks, &error);
		report_data("FACTION.TXT", error);
		if (self->factions == NULL)
			self->factions = lf_faction_table_new(NULL, self->hooks);
	}
	self->guilds = lf_guild_manager_new(self->factions, self->hooks);
	self->buildings = lf_building_directory_new();
	self->npcs = lf_npc_manager_new(self->config, self->hooks, self->random);
	lf_npc_manager_attach(self->npcs, self);
	self->macros = lf_macros_new(self);
	self->talk = lf_talk_manager_new(self);
	self->economy = lf_economy_new(self);
	self->crime = lf_crime_system_new(self->config, self->hooks);

	add_section(self, "factions", LF_SAVE_VERSION_FACTIONS, save_factions, load_factions, self->factions);
	add_section(self, "guilds", LF_SAVE_VERSION_GUILDS, save_guilds, load_guilds, self->guilds);
	add_section(self, "buildings", LF_SAVE_VERSION_BUILDINGS, save_buildings, load_buildings, self->buildings);
	add_section(self, "npcs", LF_SAVE_VERSION_NPCS, save_npcs, load_npcs, self->npcs);
	add_section(self, "talk", LF_SAVE_VERSION_TALK, save_talk, load_talk, self->talk);
	add_section(self, "economy", LF_SAVE_VERSION_ECONOMY, save_economy, load_economy, self->economy);
	add_section(self, "crime", LF_SAVE_VERSION_CRIME, save_crime, load_crime, self->crime);

	add_hook(self, LF_HOOK_NEW_GAME, on_new_game, -90);
	add_hook(self, LF_HOOK_LOAD, on_loaded, -90);
	add_hook(self, LF_HOOK_LOCATION_ENTER, on_location_enter, -100);
	add_hook(self, LF_HOOK_LOCATION_EXIT, on_location_exit, -100);
	add_hook(self, LF_HOOK_CONFIG_LOADED, on_config_loaded, 0);
}

/* --- M7 contract: the special lane, cinematics and the main quest --- */

/* LfCurses::video-requested: an unskippable cinematic (DFU EndOnAnyKey
 * false for the infection's dream and the vampire's death) */
static void
on_curse_video(
	LfCurses    *curses,
	const gchar *name,
	gpointer     user_data
){
	LfSession *self;
	const gchar *names[2];

	(void)curses;
	self = LF_SESSION(user_data);
	if (self->cinematics == NULL || name == NULL || *name == '\0')
		return;
	names[0] = name;
	names[1] = NULL;
	lf_cinematics_request(self->cinematics, names, LF_CINEMATIC_REASON_CURSE, FALSE, NULL);
}

/* curse-changed: transformed or cured */
static void
emit_curse_changed(
	LfSession *self,
	LfCurse    curse,
	LfCurse    previous
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEffectManager *effects;

	if (lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_CURSE_CHANGED) == 0)
		return;
	effects = self->player != NULL ? lf_entity_get_effects(LF_ENTITY(self->player)) : NULL;
	event = lf_hook_event_new(LF_HOOK_CURSE_CHANGED);
	lf_hook_event_set_string(event, "curse", lf_enum_to_nick(LF_TYPE_CURSE, (gint)curse));
	lf_hook_event_set_string(event, "previous", lf_enum_to_nick(LF_TYPE_CURSE, (gint)previous));
	lf_hook_event_set_string(event, "clan",
	                         lf_enum_to_nick(LF_TYPE_VAMPIRE_CLAN,
	                                         effects != NULL ?
	                                         (gint)lf_curses_get_vampire_clan(effects) :
	                                         (gint)LF_VAMPIRE_CLAN_NONE));
	lf_hook_event_set_string(event, "stage",
	                         lf_enum_to_nick(LF_TYPE_CURSE_STAGE,
	                                         effects != NULL ?
	                                         (gint)lf_curses_get_stage(effects) : 0));
	lf_hook_bus_emit(self->hooks, event);
}

static void
on_curse_transformed(
	LfCurses *curses,
	LfCurse   curse,
	gpointer  user_data
){
	(void)curses;
	emit_curse_changed(LF_SESSION(user_data), curse, LF_CURSE_NONE);
}

/*
 * on_curse_cured:
 * DFU EndVampireQuests / EndLycanthropyQuests: every running quest of
 * the curse ends (vampires: the "P0" racial quests; werecreatures:
 * $CUREWER), then curse-changed.
 */
static void
on_curse_cured(
	LfCurses *curses,
	LfCurse   curse,
	gpointer  user_data
){
	LfSession *self;

	(void)curses;
	self = LF_SESSION(user_data);
	if (self->quest_machine != NULL) {
		g_autofree guint64 *uids = NULL;
		guint n_uids;
		guint i;

		uids = lf_quest_machine_get_quest_uids(self->quest_machine, &n_uids);
		for (i = 0; i < n_uids; i++) {
			const gchar *name;

			if (lf_quest_machine_get_status(self->quest_machine, uids[i]) != LF_QUEST_STATUS_ACTIVE)
				continue;
			name = quest_name_of(self, uids[i]);
			if ((curse == LF_CURSE_VAMPIRE && g_ascii_strncasecmp(name, "P0", 2) == 0) ||
			    (curse != LF_CURSE_VAMPIRE && g_ascii_strcasecmp(name, "$CUREWER") == 0))
				lf_quest_machine_end_quest(self->quest_machine, uids[i]);
		}
	}
	emit_curse_changed(self, LF_CURSE_NONE, curse);
}

/*
 * start_curse_quest:
 * LfCursesQuestFunc: the racial and cure quests by name ($CUREVAM,
 * $CUREWER, P0A01L00); a NULL name asks for a quest of the vampire guild
 * group for the clan's faction at the player's reputation (DFU
 * GetGuildQuest(Vampires)).
 */
static gboolean
start_curse_quest(
	const gchar *name,
	gint         faction_id,
	gboolean     is_cure,
	gpointer     user_data
){
	LfSession *self;
	g_autoptr(GError) error = NULL;
	const gchar *pick;

	(void)is_cure;
	self = LF_SESSION(user_data);
	if (self->quest_machine == NULL)
		return FALSE;
	pick = name;
	if (pick == NULL && self->quest_lists != NULL) {
		gint reputation;

		reputation = self->factions != NULL ?
		             lf_faction_table_get_reputation(self->factions, faction_id) : 0;
		pick = lf_quest_lists_pick_guild_quest(self->quest_lists, self->random,
		                                       LF_GUILD_GROUP_VAMPIRES, TRUE, reputation);
	}
	if (pick == NULL)
		return FALSE;
	if (lf_quest_machine_start_quest_by_name(self->quest_machine, pick, &error) == 0) {
		g_message("session: the curse's quest %s did not start: %s", pick, error->message);
		return FALSE;
	}
	return TRUE;
}

/*
 * on_daedra_quest:
 * LfDaedraSummoning::quest-requested: the accepted Daedra quest starts
 * with the summoner's faction as its giver (DFU
 * QuestListsManager.GetQuest(quest, factionId)).
 */
static void
on_daedra_quest(
	LfDaedraSummoning *summoning,
	const gchar       *quest_name,
	gint               faction_id,
	gpointer           user_data
){
	LfSession *self;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;

	(void)summoning;
	self = LF_SESSION(user_data);
	if (self->quest_machine == NULL || self->quest_library == NULL || quest_name == NULL)
		return;
	quest = lf_quest_library_load(self->quest_library, quest_name, &error);
	if (quest == NULL) {
		g_message("session: the Daedra quest %s: %s", quest_name, error->message);
		return;
	}
	lf_quest_set_faction_id(quest, faction_id);
	if (lf_quest_machine_start_quest(self->quest_machine, quest, &error) == 0)
		g_message("session: the Daedra quest %s did not start: %s", quest_name, error->message);
}

/* daedra-summoned (special lane request 3) */
static void
on_daedra_summoned(
	LfDaedraSummoning    *summoning,
	const LfDaedra       *daedra,
	LfDaedraSummonResult  result,
	gpointer              user_data
){
	LfSession *self;
	g_autoptr(LfHookEvent) event = NULL;

	(void)summoning;
	self = LF_SESSION(user_data);
	if (daedra == NULL || lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_DAEDRA_SUMMONED) == 0)
		return;
	event = lf_hook_event_new(LF_HOOK_DAEDRA_SUMMONED);
	lf_hook_event_set_int(event, "daedra", daedra->faction_id);
	lf_hook_event_set_int(event, "index", (gint64)daedra->index);
	lf_hook_event_set_string(event, "result",
	                         lf_enum_to_nick(LF_TYPE_DAEDRA_SUMMON_RESULT, (gint)result));
	lf_hook_event_set_string(event, "quest", daedra->quest != NULL ? daedra->quest : "");
	lf_hook_event_set_string(event, "video", daedra->video != NULL ? daedra->video : "");
	lf_hook_bus_emit(self->hooks, event);
}

/*
 * apply_texture_filter:
 * video.texture-filter (render lane) on the session's assets: new
 * uploads use it; an unknown name keeps the current filter.  Already
 * uploaded textures keep theirs until their scene uploads again (the
 * next space), so a live change never drops textures a drawn scene
 * still uses.
 */
static void
apply_texture_filter(LfSession *self)
{
	g_autofree gchar *filter = NULL;

	g_object_get(self->config, "video-texture-filter", &filter, NULL);
	if (filter == NULL)
		return;
	if (!lf_assets_set_texture_filter(self->assets, filter))
		g_warning("video.texture-filter: unknown filter \"%s\"; keeping %s", filter,
		          lf_assets_get_texture_filter(self->assets));
}

/*
 * M7: enhancements.bow-left-hand-with-switching decides whether bows
 * take the left hand only (the item template table's equip rule)
 */
static void
apply_bow_left_hand(LfSession *self)
{
	gboolean left_hand;

	if (self->templates == NULL)
		return;
	g_object_get(self->config, "enhancements-bow-left-hand-with-switching", &left_hand, NULL);
	lf_item_template_table_set_bow_left_hand(self->templates, left_hand);
}

static void
on_bow_left_hand_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	(void)pspec;
	apply_bow_left_hand(LF_SESSION(user_data));
}

static void
on_texture_filter_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	(void)pspec;
	apply_texture_filter(LF_SESSION(user_data));
}

/*
 * on_space_suppressed:
 * After every handler of LfWorld::space-changed (the entity manager
 * placed the space's enemies): a requested suppression removes them and
 * keeps wandering monsters away for the arrival (DFU PlayerEnterExit
 * with importEnemies false, then PreventEnemySpawns).
 */
static void
on_space_suppressed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	LfSession *self;

	(void)world;
	(void)space;
	(void)previous;
	self = LF_SESSION(user_data);
	if (!self->suppress_spawns)
		return;
	self->suppress_spawns = FALSE;
	if (self->entities != NULL)
		lf_entity_manager_clear(self->entities);
	if (self->encounters != NULL)
		lf_encounters_prevent_spawns(self->encounters, self);
}

/*
 * create_m7:
 * The lanes merged by the M7 contract and the main quest: the movement
 * rules (they register their own "movement" save section and tick from
 * their pre- and post-update handlers), the curses and the Daedra
 * summoning (saved as "curses" and "daedra", ticked by run_tick()), the
 * cinematics and the main quest ("mainquest").  Runs after the player
 * and its effects exist.
 */
static void
create_m7(LfSession *self)
{
	self->movement = lf_movement_new(self);

	self->curses = lf_curses_new(self);
	lf_curses_session_reset(self->curses, FALSE);
	lf_curses_set_quest_func(self->curses, start_curse_quest, self, NULL);
	g_signal_connect(self->curses, "video-requested", G_CALLBACK(on_curse_video), self);
	g_signal_connect(self->curses, "transformed", G_CALLBACK(on_curse_transformed), self);
	g_signal_connect(self->curses, "cured", G_CALLBACK(on_curse_cured), self);

	self->summoning = lf_daedra_summoning_new(self);
	g_signal_connect(self->summoning, "quest-requested", G_CALLBACK(on_daedra_quest), self);
	g_signal_connect(self->summoning, "summoned", G_CALLBACK(on_daedra_summoned), self);

	self->cinematics = lf_cinematics_new(self->hooks);
	self->main_quest = lf_main_quest_new(self);
	g_signal_connect_object(self->world, "space-changed", G_CALLBACK(on_space_suppressed), self,
	                        G_CONNECT_AFTER);

	add_section(self, "curses", LF_SAVE_VERSION_CURSES, save_curses, load_curses, self->curses);
	add_section(self, "daedra", LF_SAVE_VERSION_DAEDRA, save_daedra, load_daedra, self->summoning);
	add_section(self, LF_MAIN_QUEST_SAVE_SECTION, LF_SAVE_VERSION_MAINQUEST, save_mainquest, load_mainquest, self->main_quest);

	/* U7.3 (m7-parity): riding, the wagon and the ship; the backstory;
	 * the location alerts; the escorted people's faces.  They attach as
	 * object data, with their own save sections where they keep state. */
	lf_transport_attach(self);
	lf_player_history_attach(self);
	lf_location_alerts_attach(self);
	lf_escort_faces_attach(self);

	/* U8.2: the quest log's model and the world guidance (object data,
	 * its own save section "guidance") */
	lf_quest_guidance_attach(self);

	/* U8.3: the binding catalogue, the macros with the session's script
	 * scheduler (save section "macros"), and the action bars with the
	 * equipment sets (sections "action-bars", "equipment-sets") */
	lf_key_bindings_attach(self);
	lf_macro_runner_attach(self);
	lf_action_bars_attach(self);

	/* U8.4: the modern HUD's models (tooltips, quick loot, target frame,
	 * pickup feed, hit numbers, mode wheel) and the account's HUD layout;
	 * nothing saved with the character */
	lf_hud_attach(self);
	/* tab targeting: the target, the focus, auto-attack (nothing saved) */
	lf_targeting_attach(self);

	/* U8.5: the skills tracker's recent gains (save section
	 * "skill-gains") and the achievements (section "achievements", the
	 * account's file) */
	lf_skill_tracker_attach(self);
	lf_achievements_attach(self);

	/* U8.6: the tutorials (the profile's seen file) and, with
	 * debug.console or in debug builds, the developer console */
	lf_tutorials_attach(self);
	lf_dev_console_attach(self);
	/* U8.8: the map pins (save section "map-pins"), the dungeon sense
	 * pulse and the lever echo (nothing saved) */
	lf_map_pins_attach(self);
	lf_dungeon_sense_attach(self);
	/* U12.4: the town watch fighting monsters in town (nothing saved
	 * here; the defenders' flag rides the enemy records) */
	lf_town_watch_attach(self);
	/* U8.8, base-game leftovers: the towns' bulletin boards and the
	 * animals' calls near the player */
	lf_bulletin_boards_attach(self);
	lf_animal_sounds_attach(self);
	lf_book_catalog_attach_naming(self);
	/* M10 (U10.2): roads and real-time travel (save section "journey",
	 * which also holds the Portal Stone's places) */
	lf_portal_stone_attach(self);
	lf_journey_attach(self);
	lf_carriages_attach(self);
	/* M10 (U10.3): owned horses and wagons (save section "steeds"),
	 * the caravan's interior, the merchant yards (steeds.*) */
	lf_steeds_attach(self);
	/* U11.1: gear tiers on generated loot (loot.tiers), the codex and the
	 * services' materials (save section "gear"), the worn affixes' fold */
	lf_gear_attach(self);
	/* U11.2: elite and champion foes, the plain-foe loot cap, Meaner
	 * Monsters (saved with each foe in the entities section) */
	lf_foes_attach(self);
	/* M23 follow-up: an enemy pack's corpses that get back up (the burnt
	 * flag rides the enemy records) */
	lf_enemy_expansion_attach(self);
	/* U11.4: skills past 100, master perks, the leveling mode,
	 * specialisations and signature spells (save section "mastery") */
	lf_mastery_attach(self);
	/* U11.5: combat feel (respawn, arrows, hits, wallet, supplies; save
	 * section "combat") */
	lf_combat_feel_attach(self);
	/* M21 (U21.6): WoW style death (save section "spirit") */
	lf_spirit_attach(self);
	/* U12.3: revenants and feuds (save section "revenants" and the
	 * ledger file of the profile) */
	lf_revenants_attach(self);
	/* U12.5: delves (save section "delves") */
	lf_delves_attach(self);
	/* U13.1: professions (save section "professions", the materials bag
	 * that takes over the gear's materials) and fishing */
	lf_professions_attach(self);
	lf_fishing_attach(self);
	/* U13.2: the world quest boards (save section "worldquests"), the
	 * quest log's objective source; idle while worldquests.enabled is off */
	lf_world_quests_attach(self);
	/* U13.3: hunts (save section "hunts"; after the ledger: revenants
	 * can be prey) */
	lf_hunts_attach(self);
	/* M13 (U13.4): Oblivion gates and world bosses (after the foes: they
	 * promote their wardens and bosses through them) */
	lf_gates_attach(self);
	lf_world_bosses_attach(self);
	/* U13.5: real estate, businesses and investments (save sections
	 * "estate", "businesses", "investments") */
	lf_estate_attach(self);
	/* M13 integration: the professions' bag is the businesses' "crafted"
	 * stock source */
	lf_professions_stock_register(self);
	/* M13 (U13.6): the living world (save section "living") */
	lf_living_attach(self);
	/* M23 (U23.3): farm raids (save section "farms"; town raids stay in living) */
	lf_farm_raids_attach(self);
	/* M23 (U23.4): an owned airship (save section "airship"), a wind through
	 * a hand-opened dungeon door, sitting, and chalk marks (save section "chalk") */
	lf_airship_attach(self);
	lf_drafty_doors_attach(self);
	lf_seat_attach(self);
	lf_chalk_attach(self);
	/* Rosy's Resources: beds, the organ and the prison portals (idle
	 * until that bundle is mounted; nothing saved) */
	lf_rosy_attach(self);
	/* pack-behaviours: harvestable crops (save section "harvest"; idle
	 * without a pack naming crops) */
	lf_harvest_attach(self);
	/* M23 (U23.5): singers, outdoor events, the city sheet, thief tools.
	 * None of these adds a save section. */
	lf_bards_attach(self);
	lf_little_events_attach(self);
	lf_courier_attach(self);
	lf_thief_gear_attach(self);
	/* U13.7: survival (survival.*, save section "survival") */
	lf_survival_attach(self);
	/* U13.8: law and standing (save section "law"; off by default) */
	lf_law_attach(self);
	/* M13 (U13.9): things to do (save section "activities"; the family
	 * tree is the account's file) */
	lf_activities_attach(self);
	/* M14 (U14.2): weather fronts, the daily wind, lying snow (save
	 * section "atmosphere"; weather.*) */
	lf_atmosphere_attach(self);
	/* M14 (U14.6): immersive footsteps and armour sway, Better Ambience
	 * (reverb zones, low-pass, dungeon fog), the sound beds (nothing
	 * saved) */
	lf_footsteps_attach(self);
	lf_better_ambience_attach(self);
	lf_sound_beds_attach(self);
	/* M15 (U15.1): owned ships at the helm, the harbours, deep water
	 * (save section "sea", sea.*) */
	lf_sea_attach(self);
	/* M15 (U15.2): naval combat, crews, sea lanes, ambushes (save
	 * section "naval", sea.combat and the rest) */
	lf_naval_attach(self);
	/* M15 (U15.3): Captain's Sea, cabins, ocean holes, the Eltheric Ocean
	 * (save section "captain", sea.captain and the other sea.* options) */
	lf_captain_attach(self);
	/* M15 (U15.4): Captain's Sea hears naval combat's attacks and
	 * sinkings (hunts, letters of marque) */
	if (lf_captain_get_for_session(self) != NULL && lf_naval_get_for_session(self) != NULL)
		lf_captain_add_objective_source(lf_captain_get_for_session(self),
		                                LF_SEA_OBJECTIVE_SOURCE(lf_naval_get_for_session(self)));
	/* M17 (U17.2): bot brains and companions (save section "bots";
	 * bots.*: nothing runs while off) */
	lf_bots_attach(self);
	/* M19 (U19.4): sigils, the Firmament, super dungeons, Elite Gates and
	 * the sea serpent (save section "bigcontent"; bigcontent.*: nothing
	 * runs while off); after the gates and the sea it follows */
	lf_big_content_attach(self);
	/* M21 (U21.2): the appearance collection and transmogrification (save
	 * section "transmog", the profile's appearances.yaml, transmog.*) */
	lf_transmog_attach(self);
	/* M21 (U21.3): the item tooltip sections and the item-tooltip hook */
	lf_item_tooltips_attach(self);
	/* the gaps unit (G4): the banks' item vaults (save section
	 * "bank-vault", wallet.bank-vault) */
	lf_bank_vault_attach(self);
}

/*
 * create_gameplay:
 * The M3 subsystems, in dependency order: random source, default
 * player, entity manager, loot system, melee, save game.
 */
static void
create_gameplay(LfSession *self)
{
	g_autoptr(LfPlayer) player = NULL;

	self->random = lf_random_new((guint64)self->seed);
	self->entities = lf_entity_manager_new(self->config, self->hooks, self->world,
	                                       self->enemies, self->random);
	lf_entity_manager_set_item_templates(self->entities, self->templates);
	g_signal_connect_object(self->entities, "entity-added", G_CALLBACK(on_entity_added),
	                        self, (GConnectFlags)0);
	g_signal_connect_object(self->entities, "sound", G_CALLBACK(on_entity_sound),
	                        self, (GConnectFlags)0);
	self->loot = lf_loot_system_new(self->hooks, self->world, self->templates,
	                                self->loot_gen, self->random);
	apply_loot_filter_config(self);
	g_signal_connect_object(self->config, "notify::loot-filter-enabled",
	                        G_CALLBACK(on_loot_filter_option_changed), self, (GConnectFlags)0);
	g_signal_connect_object(self->config, "notify::loot-filter-profile",
	                        G_CALLBACK(on_loot_filter_option_changed), self, (GConnectFlags)0);
	g_signal_connect_object(self->config, "notify::loot-filter-auto-take",
	                        G_CALLBACK(on_loot_filter_option_changed), self, (GConnectFlags)0);
	self->melee = lf_melee_new(self);
	self->save = lf_save_game_new(self);
	if (self->loot_gen != NULL)
		self->spawned_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_SPAWNED,
		                                              "session", on_entity_spawned, self,
		                                              NULL, -100);

	create_m4(self);
	create_m5(self);
	/* M6 contract: the merged lanes, then the towns */
	self->m6_hooks = g_array_new(FALSE, FALSE, sizeof(guint));
	self->sections = g_ptr_array_new_with_free_func(g_free);
	create_lanes(self);
	create_m6(self);

	/* a default character until a new game or a load replaces it */
	player = lf_player_new(NULL, NULL);
	lf_session_set_player(self, player);
	/* M5: enchanted items follow the player's equipment (U5.5); hits
	 * infect, poisons and curses react to the game (U5.2c) */
	lf_enchant_attach(self);
	lf_effects_attach(self);
	/* M5 integration: cast-spell actions (spell traps) */
	lf_spell_trap_attach(self);
	/* M6 integration: the towns' systems follow the session from the
	 * start (they would also attach on their first tick): the building
	 * directory follows towns, interiors and the doors' rules, the law
	 * finds the world's doors */
	lf_building_directory_attach(self->buildings, self);
	lf_crime_system_attach(self->crime, self);
	/* M7 contract: the lanes and the main quest (after the player) */
	create_m7(self);
	g_signal_connect_object(self->config, "notify::debug-god-mode",
	                        G_CALLBACK(on_god_mode_changed), self, (GConnectFlags)0);
}

LfSession *
lf_session_new(
	LfConfig   *config,
	LfHookBus  *hooks,
	LfVfs      *vfs,
	GError    **error
){
	g_autoptr(LfSession) self = NULL;
	gint seed;
	gdouble fixed_dt;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	self = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->vfs = (LfVfs *)g_object_ref(vfs);

	/* U8.7: the central formulas report to this session's bus */
	lf_formula_hooks_install(self->hooks);

	/* --- data: a failure here drops the half-built session --- */
	if (!open_archives(self, error))
		return NULL;
	self->assets = lf_assets_new(vfs, hooks);
	apply_texture_filter(self);
	g_signal_connect_object(config, "notify::video-texture-filter",
	                        G_CALLBACK(on_texture_filter_changed), self, (GConnectFlags)0);
	/* M7: bows in the left hand (applied again once the tables load) */
	g_signal_connect_object(config, "notify::enhancements-bow-left-hand-with-switching",
	                        G_CALLBACK(on_bow_left_hand_changed), self, (GConnectFlags)0);

	/* --- simulation: clock, world, player, interaction --- */
	self->clock = lf_world_time_new_from_config(config);
	self->world = lf_world_new(config, hooks, self->assets, self->maps, self->blocks,
	                           self->woods, self->clock);
	self->motor = lf_player_motor_new(config, hooks);
	lf_player_motor_set_collision_world(self->motor, lf_world_get_collision(self->world));
	self->actions = lf_action_system_new(hooks, self->world);
	self->activation = lf_activation_new(config, hooks, self->world, self->actions);

	/* player-facing messages of both end up on LfSession::message */
	g_signal_connect_object(self->activation, "message", G_CALLBACK(forward_message),
	                        self, (GConnectFlags)0);
	g_signal_connect_object(self->actions, "message", G_CALLBACK(forward_message),
	                        self, (GConnectFlags)0);

	/* the player follows transitions, ladders and teleport actions */
	g_signal_connect_object(self->world, "space-changed", G_CALLBACK(on_space_changed),
	                        self, (GConnectFlags)0);
	g_signal_connect_object(self->activation, "teleport-player", G_CALLBACK(on_teleport_player),
	                        self, (GConnectFlags)0);
	g_signal_connect_object(self->actions, "teleport-player", G_CALLBACK(on_teleport_player),
	                        self, (GConnectFlags)0);

	/* --- time and randomness (debug.seed, debug.fixed-dt) --- */
	g_object_get(config, "debug-seed", &seed, "debug-fixed-dt", &fixed_dt, NULL);
	seed_random(self, seed);
	lf_session_set_fixed_dt(self, fixed_dt);
	lf_world_time_poll_changes(self->clock);

	/* --- M3: game data, then the gameplay subsystems --- */
	load_game_data(self);
	/*
	 * M23 (U23.3): expansion tables, a catalog when farm raids need one,
	 * and the animal-frame overlay. A broken path fails the session.
	 * The option off ignores a stale expansion path.
	 */
	if (!lf_enemy_expansion_prepare(self->config, self->vfs, self->tables, &self->enemies, error) ||
	    !lf_farm_raids_ensure_catalog(self->config, self->tables, &self->enemies, error) ||
	    !lf_animal_frames_install(self->config, self->vfs, error))
		return NULL;
	create_gameplay(self);

	/* the camera rig's default heading: looking north (-Z) */
	self->yaw = 180.0f;
	self->pitch = 0.0f;

	g_debug("session: seed %u, fixed dt %g", self->seed, self->fixed_dt);
	return (LfSession *)g_steal_pointer(&self);
}

/* ------------------------------------------------------------------ */
/* Ticks                                                                */

static void
emit_delta(
	LfSession   *self,
	LfHookPoint  point,
	gdouble      delta
){
	g_autoptr(LfHookEvent) event = NULL;

	if (lf_hook_bus_get_handler_count(self->hooks, point) == 0)
		return;
	event = lf_hook_event_new(point);
	lf_hook_event_set_double(event, "delta", delta);
	lf_hook_bus_emit(self->hooks, event);
}

/* time-of-day: hour, day, month, year (day and month zero-based) */
static void
emit_time_of_day(LfSession *self)
{
	g_autoptr(LfHookEvent) event = NULL;

	if (lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_TIME_OF_DAY) == 0)
		return;
	event = lf_hook_event_new(LF_HOOK_TIME_OF_DAY);
	lf_hook_event_set_int(event, "hour", lf_world_time_get_hour(self->clock));
	lf_hook_event_set_int(event, "day", lf_world_time_get_day(self->clock));
	lf_hook_event_set_int(event, "month", lf_world_time_get_month(self->clock));
	lf_hook_event_set_int(event, "year", lf_world_time_get_year(self->clock));
	lf_hook_bus_emit(self->hooks, event);
}

/* seconds between two collision triggers of one object
 * (DaggerfallActionCollision.Timeout) */
#define LF_SESSION_CONTACT_TIMEOUT (0.12)

/* sends @trigger to object @load_id unless it had one in the timeout */
static void
contact_trigger(
	LfSession       *self,
	guint64          load_id,
	LfActionTrigger  trigger
){
	LfSceneObject *object;
	gdouble *last;

	if (load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
		return;
	object = lf_action_system_find_object(self->actions, load_id);
	if (object == NULL)
		return;
	last = (gdouble *)g_hash_table_lookup(self->contact_times, &load_id);
	if (last != NULL && self->contact_clock - *last < LF_SESSION_CONTACT_TIMEOUT)
		return;
	if (last == NULL) {
		guint64 *key;

		/* objects of earlier spaces go once the table grows */
		if (g_hash_table_size(self->contact_times) > 256)
			g_hash_table_remove_all(self->contact_times);
		key = g_new(guint64, 1);
		*key = load_id;
		last = g_new(gdouble, 1);
		g_hash_table_insert(self->contact_times, key, last);
	}
	*last = self->contact_clock;
	lf_action_system_receive(self->actions, object, trigger, NULL);
}

/*
 * contact_triggers:
 * M7 acceptance, Daggerfall Unity DaggerfallActionCollision: while the
 * player actively moves (forward, back or sideways; floating, climbing
 * and jumping in place do not count), the object stood on receives a
 * walk-on trigger and the object walked into a walk-into trigger (a
 * walk-on object walked into from the side counts only when stood on,
 * which the ground contact covers), each at most every 0.12 seconds.
 * The action system checks them against the objects' trigger flags:
 * teleport pads, pressure plates, traps.
 */
static void
contact_triggers(
	LfSession          *self,
	const LfMotorInput *input,
	gdouble             delta
){
	guint64 ground;
	guint64 wall;

	self->contact_clock += delta;
	if (self->actions == NULL || (input->forward == 0.0f && input->right == 0.0f))
		return;
	lf_player_motor_get_contacts(self->motor, &ground, &wall);
	contact_trigger(self, ground, LF_ACTION_TRIGGER_WALK_ON);
	if (wall != ground) {
		LfSceneObject *object;
		const LfSceneObjectAction *action;

		object = wall != LF_SCENE_OBJECT_LOAD_ID_NONE
		         ? lf_action_system_find_object(self->actions, wall) : NULL;
		action = object != NULL ? lf_scene_object_get_action(object) : NULL;
		if (action != NULL && action->trigger_flags != LF_ACTION_TRIGGER_FLAG_WALK_ON)
			contact_trigger(self, wall, LF_ACTION_TRIGGER_WALK_INTO);
	}
}

/*
 * fall_rescue:
 * M24, DFU's "fell through the world" repositioning.  While the body
 * stands, its feet are remembered (per space).  A body falling with
 * nothing under it is put back where it last stood, its fall cleared
 * (no damage) when it is FALL_RESCUE_DEPTH under where it last stood
 * with no floor within FALL_RESCUE_PROBE under it, or outside when its
 * feet are FALL_RESCUE_DEPTH under the terrain's height.  Two
 * brain runs fell through Daggerfall's street at (700.44, 319.63, -317)
 * and fell on until a save stored the body 533 m down at 29571 m/s.
 * A body wedged (standing on steep faces only, a gutter between a roof
 * and a wall) and asked to walk FALL_RESCUE_WEDGED seconds goes back
 * too, when there is somewhere to go: a brain run hung 7 m over that
 * street at (700.44, 326.65, -316.80).
 */
static void
fall_rescue(
	LfSession *self,
	gdouble    delta
){
	LfSpace space;
	gfloat feet[3];
	gfloat ground;
	gboolean lost;
	gboolean has_height;

	if (self->motor == NULL || self->world == NULL || self->player_dead)
		return;
	space = lf_world_get_space(self->world);
	lf_player_motor_get_position(self->motor, feet);
	/* another space, or a teleport (a journey's arrival, a door): what
	 * was stood on before is not this place's */
	if (space != self->last_ground_space ||
	    fabsf(feet[0] - self->rescue_prev[0]) + fabsf(feet[2] - self->rescue_prev[2]) > FALL_RESCUE_JUMP)
		self->has_last_ground = FALSE;
	memcpy(self->rescue_prev, feet, sizeof(feet));
	if (lf_player_motor_is_wedged(self->motor)) {
		/* the clock runs while it is asked to walk (a player standing
		 * still on a steep face is not stuck) */
		if (self->input.forward != 0.0f || self->input.right != 0.0f)
			self->wedged_time += delta;
		/* (a wedged stand is not remembered as a floor) */
		if (self->wedged_time < FALL_RESCUE_WEDGED)
			return;
	} else {
		self->wedged_time = 0.0;
	}
	if (lf_player_motor_is_grounded(self->motor) && self->wedged_time == 0.0) {
		memcpy(self->last_ground, feet, sizeof(feet));
		self->has_last_ground = TRUE;
		self->last_ground_space = space;
		return;
	}
	lost = self->wedged_time > 0.0;
	ground = feet[1];
	/* anywhere: far under where it stood, with no floor under it (outside,
	 * a terrain tile whose collision is not there) */
	{
		LfCollisionWorld *collision = lf_world_get_collision(self->world);

		lost = lost || (collision != NULL && self->has_last_ground &&
		       feet[1] < self->last_ground[1] - FALL_RESCUE_DEPTH &&
		       !lf_collision_world_probe_ground(collision, feet, FALL_RESCUE_PROBE, NULL));
	}
	/* outside: under the terrain's height */
	has_height = FALSE;
	if (space == LF_SPACE_EXTERIOR) {
		LfOverworld *overworld = lf_world_get_overworld(self->world);

		has_height = overworld != NULL && lf_overworld_get_ground_height(overworld, feet[0], feet[2], &ground);
		if (!lost)
			lost = has_height && feet[1] < ground - FALL_RESCUE_DEPTH;
	}
	if (!lost)
		return;
	/* wedged with nowhere to go (inside, nothing stood on yet): its
	 * clock starts again */
	if (!self->has_last_ground && !has_height) {
		self->wedged_time = 0.0;
		return;
	}
	if (self->has_last_ground) {
		memcpy(feet, self->last_ground, sizeof(feet));
	} else {
		/* outside with nothing remembered: the terrain at this spot */
		feet[1] = ground;
	}
	feet[1] += 0.05f;
	g_message("the player %s: back at %.2f %.2f %.2f",
	          self->wedged_time > 0.0 ? "was wedged" : "fell through the world",
	          (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2]);
	self->wedged_time = 0.0;
	lf_player_motor_set_position(self->motor, feet);
}

/*
 * run_tick:
 * One simulation tick of @delta seconds, in the documented order:
 * pre-update, motor, world (floating origin follows the motor),
 * actions, clock, post-update, counters.
 */
static void run_tick_body(LfSession *self, gdouble delta);

/* G7: the session's formulas report to its own bus during its tick */
static void
run_tick(
	LfSession *self,
	gdouble    delta
){
	lf_formula_hooks_push(self->hooks);
	run_tick_body(self, delta);
	lf_formula_hooks_pop();
}

static void
run_tick_body(
	LfSession *self,
	gdouble    delta
){
	LfMotorInput input;
	gfloat feet[3];
	gfloat offset[3];

	emit_delta(self, LF_HOOK_PRE_UPDATE, delta);

	/* --- player: the latched intent with the session's look (a dead
	 * player stands still) --- */
	input = self->input;
	input.yaw = self->yaw;
	/* movement lane: levitation flies along the look */
	input.pitch = self->pitch;
	/* M23 (U23.4): seated, the walk keys do nothing and the body crouches;
	 * the motor still steps so the eye can drop */
	lf_seat_apply_input(self, &input);
	/* M4: a resting player does not move (the rest passes the hours) */
	if (!self->player_dead && !(self->rest != NULL && lf_rest_is_resting(self->rest)) &&
	    /* M15 (U15.1): at a ship's helm the keys steer the ship */
	    !(self->input_filter != NULL &&
	      self->input_filter(self, &input, delta, self->input_filter_data))) {
		lf_player_motor_step(self->motor, &input, (gfloat)delta);
		/* M7 acceptance: walk-on and walk-into triggers */
		contact_triggers(self, &input, delta);
	}
	self->input.jump = FALSE;

	/* --- world: streaming, scene animation, floating origin --- */
	lf_player_motor_get_position(self->motor, feet);
	if (lf_world_update(self->world, feet, delta, offset)) {
		lf_player_motor_translate(self->motor, offset);
		self->last_ground[0] += offset[0];
		self->last_ground[1] += offset[1];
		self->last_ground[2] += offset[2];
		self->rescue_prev[0] += offset[0];
		self->rescue_prev[1] += offset[1];
		self->rescue_prev[2] += offset[2];
		if (self->entities != NULL)
			lf_entity_manager_translate(self->entities, offset);
		if (self->loot != NULL)
			lf_loot_system_translate(self->loot, offset);
		if (self->spell_cast != NULL)
			lf_spell_cast_translate(self->spell_cast, offset);
		/* M6: the people and the town's buildings */
		if (self->npcs != NULL)
			lf_npc_manager_translate(self->npcs, offset);
		if (self->buildings != NULL)
			lf_building_directory_translate(self->buildings, offset);
	}

	/* --- M7 (movement lane request 1.3): outside, water is a terrain
	 * tile (record 0, PlayerMotor.GetOnExteriorWaterMethod) --- */
	{
		LfOverworld *overworld;
		guint64 ground;
		guint record;

		overworld = lf_world_get_space(self->world) == LF_SPACE_EXTERIOR
		            ? lf_world_get_overworld(self->world) : NULL;
		lf_player_motor_get_position(self->motor, feet);
		/* M15 (U15.3): a body standing on an object (a ship's deck over
		 * the sea) is not on the water tile under it */
		lf_player_motor_get_contacts(self->motor, &ground, NULL);
		lf_player_motor_set_on_water_tile(self->motor,
		                                  overworld != NULL && ground == LF_SCENE_OBJECT_LOAD_ID_NONE &&
		                                  lf_overworld_get_tile_at(overworld, feet[0], feet[2], &record) &&
		                                  record == 0);
		/* pack-behaviours: rivers and ponds are water volumes to dive in */
		if (self->movement != NULL)
			lf_movement_lay_inland_water(self->movement, overworld);
	}

	/* --- M24: a body fallen through the world comes back --- */
	fall_rescue(self, delta);

	/* --- doors, platforms and their collision --- */
	lf_action_system_update(self->actions, (gfloat)delta);

	/* --- M3: the player entity follows the motor; attacks; enemies --- */
	if (self->player != NULL) {
		lf_player_motor_get_position(self->motor, feet);
		lf_entity_set_position(LF_ENTITY(self->player), feet);
		lf_entity_set_yaw(LF_ENTITY(self->player), self->yaw);
	}
	if (self->melee != NULL && !self->player_dead)
		lf_melee_update(self->melee, (gfloat)delta);
	/* --- M8 lane: the automap follows the player (before the enemies);
	 * M6: the people of the space walk --- */
	if (self->automap != NULL)
		lf_automap_update(self->automap, self, delta);
	if (self->npcs != NULL)
		lf_npc_manager_update(self->npcs, self, delta);
	if (self->entities != NULL)
		lf_entity_manager_update(self->entities, (gfloat)delta);

	/* --- M5: casts and missiles, then magic rounds and effects --- */
	if (self->spell_cast != NULL)
		lf_spell_cast_update(self->spell_cast, delta);
	if (self->magic != NULL)
		lf_magic_update(self->magic, self, delta);

	/* --- M4: resting or progression, then music, ambience, lighting --- */
	if (lf_rest_is_resting(self->rest))
		lf_rest_step(self->rest, self, delta);
	else if (!self->player_dead)
		lf_progression_step(self->progression, self, delta);
	/* --- M8 lane: wandering monsters (a spawn near a resting player
	 * ends the rest at its next hour), then the weather the music,
	 * ambience and lighting read (world.weather off keeps it sunny) --- */
	if (self->encounters != NULL)
		lf_encounters_update(self->encounters, self, delta);
	if (self->weather != NULL) {
		gboolean weather_on;

		g_object_get(self->config, "world-weather", &weather_on, NULL);
		if (weather_on)
			lf_weather_update(self->weather, self, delta);
	}
	lf_music_update(self->music, self, delta);
	lf_ambience_update(self->ambience, self, delta);
	lf_lighting_update(self->lighting, self, delta);

	/* --- M7 lane: the quest machine after the world and the entities,
	 * then the foes it placed at the player's site --- */
	if (self->quest_machine != NULL)
		lf_quest_machine_update(self->quest_machine, delta);
	if (self->quest_world != NULL)
		lf_quest_session_world_update(self->quest_world);

	/* --- M6: guild ranks, the economy, the law (each follows the clock) --- */
	if (self->guilds != NULL)
		lf_guild_manager_update(self->guilds, self);
	if (self->economy != NULL)
		lf_economy_update(self->economy, self);
	if (self->crime != NULL)
		lf_crime_system_update(self->crime, self, delta);

	/* --- M7 contract: the curses follow the player (infections,
	 * dreams, transformations, racial quests), the Oghma Infinium's
	 * level up, the cinematics without a presenter, the main quest --- */
	if (self->curses != NULL)
		lf_curses_update(self->curses);
	lf_artifacts_take_oghma_level_up(self);
	if (self->cinematics != NULL)
		lf_cinematics_update(self->cinematics);
	if (self->main_quest != NULL)
		lf_main_quest_update(self->main_quest, delta);

	/* --- world clock --- */
	lf_world_time_update(self->clock, delta);
	if (lf_world_time_poll_changes(self->clock) & LF_WORLD_TIME_CHANGE_HOUR)
		emit_time_of_day(self);

	emit_delta(self, LF_HOOK_POST_UPDATE, delta);
	self->time += delta;
	self->ticks++;
}

/*
 * lf_session_step:
 * Fixed dt: the delta feeds the accumulator, whole ticks run (at most
 * LF_SESSION_MAX_TICKS_PER_STEP, the rest of the backlog is dropped).
 * Variable: one tick of the delta clamped to [0, LF_SESSION_MAX_DELTA].
 * A quit request stops after the tick that made it.
 */
guint
lf_session_step(
	LfSession *self,
	gdouble    delta
){
	guint ran;

	guint cap;

	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;

	/* M22 (U22.1): paused, nothing runs; a faster simulation runs more
	 * ticks per step (the cap grows with the scale) */
	if (self->paused)
		return 0;
	cap = LF_SESSION_MAX_TICKS_PER_STEP;
	if (self->time_scale != 1.0) {
		delta *= self->time_scale;
		cap = (guint)(LF_SESSION_MAX_TICKS_PER_STEP * MAX(1.0, ceil(self->time_scale)));
	}

	if (self->fixed_dt <= 0.0) {
		guint pieces;
		guint i;

		/* real time: one tick, a hitch's time dropped beyond the max delta (classic) */
		if (self->time_scale == 1.0) {
			run_tick(self, MIN(delta, LF_SESSION_MAX_DELTA));
			return 1;
		}
		/* a scaled step is cut in pieces no longer than the max delta, at most the cap */
		pieces = delta > LF_SESSION_MAX_DELTA ? (guint)MIN(ceil(delta / LF_SESSION_MAX_DELTA), (gdouble)cap) : 1;
		for (i = 0; i < pieces && !g_atomic_int_get(&self->quit); i++)
			run_tick(self, MIN(delta / (gdouble)pieces, LF_SESSION_MAX_DELTA));
		return pieces;
	}

	ran = 0;
	self->accumulator += delta;
	while (self->accumulator + LF_SESSION_DT_EPSILON >= self->fixed_dt &&
	       ran < cap && !g_atomic_int_get(&self->quit)) {
		run_tick(self, self->fixed_dt);
		self->accumulator -= self->fixed_dt;
		ran++;
	}

	/* a backlog beyond the cap is dropped (keeping the partial tick);
	 * rounding slack never leaves the accumulator negative */
	if (ran == cap && self->accumulator >= self->fixed_dt)
		self->accumulator = fmod(self->accumulator, self->fixed_dt);
	if (self->accumulator < 0.0)
		self->accumulator = 0.0;
	return ran;
}

/*
 * lf_session_run_headless:
 * Frames step by the fixed dt (exactly one tick each) or 1/60 s.  The
 * quit flag is checked before every frame, so a quit requested before
 * the loop (a script's top level) runs no frame at all.
 */
gboolean
lf_session_run_headless(
	LfSession  *self,
	guint       frames,
	GError    **error
){
	gdouble dt;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	dt = self->fixed_dt > 0.0 ? self->fixed_dt : LF_SESSION_HEADLESS_DT;
	for (i = 0; frames == 0 || i < frames; i++) {
		if (g_atomic_int_get(&self->quit))
			break;
		lf_session_step(self, dt);
	}
	g_debug("session: headless loop ended after %u frame(s), %" G_GUINT64_FORMAT " tick(s)",
	        i, self->ticks);
	return TRUE;
}

/*
 * The first request wins, so a failing assert's code is not overwritten.
 * Thread-safe (M22 integration): main.c's signal thread asks too, while
 * the game's loop reads the flag every frame; the code is stored before
 * the flag is published, so a reader that sees the flag sees the code.
 */
void
lf_session_request_quit(
	LfSession *self,
	gint       exit_code
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (!g_atomic_int_compare_and_exchange(&self->quit_claimed, 0, 1))
		return;
	g_atomic_int_set(&self->exit_code, exit_code);
	g_atomic_int_set(&self->quit, TRUE);
}

gboolean
lf_session_get_quit_requested(
	LfSession *self,
	gint      *exit_code
){
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	if (!g_atomic_int_get(&self->quit)) {
		if (exit_code != NULL)
			*exit_code = 0;
		return FALSE;
	}
	if (exit_code != NULL)
		*exit_code = g_atomic_int_get(&self->exit_code);
	return TRUE;
}

guint64
lf_session_get_tick_count(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	return self->ticks;
}

gdouble
lf_session_get_time(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	return self->time;
}

gdouble
lf_session_get_fixed_dt(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	return self->fixed_dt;
}

/* a change of tick length forgets the partial tick of the old length */
void
lf_session_set_fixed_dt(
	LfSession *self,
	gdouble    fixed_dt
){
	g_return_if_fail(LF_IS_SESSION(self));

	self->fixed_dt = (isfinite(fixed_dt) && fixed_dt > 0.0) ? fixed_dt : 0.0;
	self->accumulator = 0.0;
}

/* ------------------------------------------------------------------ */
/* Randomness                                                           */

guint32
lf_session_get_seed(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	return self->seed;
}

/* an empty range [begin, begin) yields begin without consuming a draw */
gint32
lf_session_random_int_range(
	LfSession *self,
	gint32     begin,
	gint32     end
){
	g_return_val_if_fail(LF_IS_SESSION(self), begin);

	if (end <= begin || self->rand == NULL)
		return begin;
	return g_rand_int_range(self->rand, begin, end);
}

gdouble
lf_session_random_double(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	if (self->rand == NULL)
		return 0.0;
	return g_rand_double(self->rand);
}

/* ------------------------------------------------------------------ */
/* The player                                                           */

void
lf_session_set_player_input(
	LfSession          *self,
	const LfMotorInput *input
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (input == NULL)
		memset(&self->input, 0, sizeof(self->input));
	else
		self->input = *input;
}

/* yaw is normalised to [0, 360) like LfCameraRig; pitch clamped */
void
lf_session_set_player_look(
	LfSession *self,
	gfloat     yaw,
	gfloat     pitch
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (!isfinite(yaw))
		yaw = 0.0f;
	if (!isfinite(pitch))
		pitch = 0.0f;
	self->yaw = fmodf(yaw, 360.0f);
	if (self->yaw < 0.0f)
		self->yaw += 360.0f;
	self->pitch = CLAMP(pitch, -89.0f, 89.0f);
}

void
lf_session_get_player_look(
	LfSession *self,
	gfloat    *yaw,
	gfloat    *pitch
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (yaw != NULL)
		*yaw = self->yaw;
	if (pitch != NULL)
		*pitch = self->pitch;
}

void
lf_session_get_player_position(
	LfSession *self,
	gfloat    *feet
){
	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(feet != NULL);

	if (self->motor == NULL) {
		memset(feet, 0, 3 * sizeof(gfloat));
		return;
	}
	lf_player_motor_get_position(self->motor, feet);
}

void
lf_session_teleport_player(
	LfSession    *self,
	const gfloat *feet
){
	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(feet != NULL);

	if (self->motor != NULL)
		lf_player_motor_set_position(self->motor, feet);
}

/*
 * activate_as_ghost:
 * M21 (U21.6).  The spirit's sights first (lf_spirit_activate()); then
 * doors: a static door (a building's, a dungeon's entrance or exit) is
 * passed, the door of an instance that holds the corpse leading back
 * into it (lf_spirit_ghost_door()), and an action door opens as for the
 * living (a ghost runs back through the dungeon it died in); everything
 * else (containers, people, levers) is refused.
 */
static gboolean
activate_as_ghost(
	LfSession           *self,
	const gfloat        *eye,
	const gfloat        *direction,
	LfActivationResult  *out_result,
	GError             **error
){
	g_autoptr(GError) local = NULL;
	LfSpirit *spirit;
	LfSceneObject *object;
	LfSceneObjectKind kind;
	gboolean handled;

	spirit = lf_spirit_get_for_session(self);
	if (out_result != NULL)
		memset(out_result, 0, sizeof(*out_result));
	if (lf_spirit_activate(spirit, eye, direction, NULL, &local)) {
		if (out_result != NULL) {
			out_result->outcome = LF_ACTIVATION_OUTCOME_CONSUMED;
			out_result->hit = TRUE;
		}
		return TRUE;
	}
	if (!g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}

	object = lf_activation_probe(self->activation, eye, direction, NULL, NULL);
	kind = object != NULL ? lf_scene_object_get_kind(object) : LF_SCENE_OBJECT_KIND_ACTION;
	if (object == NULL || (kind != LF_SCENE_OBJECT_KIND_STATIC_DOOR && kind != LF_SCENE_OBJECT_KIND_DOOR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "A ghost touches nothing.");
		return FALSE;
	}
	handled = FALSE;
	if (!lf_spirit_ghost_door(spirit, object, &handled, error))
		return FALSE;
	if (handled) {
		if (out_result != NULL) {
			out_result->outcome = LF_ACTIVATION_OUTCOME_ENTERED_BUILDING;
			out_result->hit = TRUE;
		}
		return TRUE;
	}
	return lf_activation_activate(self->activation, eye, direction, out_result, error);
}

/*
 * lf_session_activate:
 * The look direction is LfCameraRig's forward vector:
 * (sin yaw cos pitch, sin pitch, cos yaw cos pitch).
 */
gboolean
lf_session_activate(
	LfSession           *self,
	LfActivationResult  *out_result,
	GError             **error
){
	gfloat eye[3];
	gfloat direction[3];
	gfloat yaw;
	gfloat pitch;

	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a session made without lf_session_new() has no player or world */
	if (self->motor == NULL || self->activation == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the session has no player to activate with (not made by lf_session_new)");
		return FALSE;
	}
	yaw = (gfloat)((gdouble)self->yaw * G_PI / 180.0);
	pitch = (gfloat)((gdouble)self->pitch * G_PI / 180.0);
	direction[0] = sinf(yaw) * cosf(pitch);
	direction[1] = sinf(pitch);
	direction[2] = cosf(yaw) * cosf(pitch);
	lf_player_motor_get_eye_position(self->motor, eye);
	/* M14 (U14.7): a VR controller points instead of the eyes */
	if (self->aim_set) {
		memcpy(eye, self->aim_origin, sizeof(self->aim_origin));
		memcpy(direction, self->aim_direction, sizeof(self->aim_direction));
	}

	/* --- M21 (U21.6): a ghost speaks to its spirit healer, touches its
	 * stone or its corpse, and passes doorways; it touches nothing else --- */
	if (lf_spirit_session_is_ghost(self))
		return activate_as_ghost(self, eye, direction, out_result, error);

	/* M23 (U23.4): a chair, bench or stool sits; a throne returns false
	 * so the rest of Activate still runs */
	if (lf_seat_activate(self, eye, direction)) {
		if (out_result != NULL) {
			memset(out_result, 0, sizeof(*out_result));
			out_result->outcome = LF_ACTIVATION_OUTCOME_CONSUMED;
			out_result->hit = TRUE;
		}
		return TRUE;
	}

	/* --- M3: a container in reach, not behind the first wall, opens --- */
	if (self->loot != NULL) {
		LfContainer *container;
		LfCollisionHit hit;
		gfloat distance;

		container = lf_loot_system_pick(self->loot, eye, direction, LF_LOOT_SYSTEM_REACH, &distance);
		if (container != NULL &&
		    (!lf_collision_world_raycast(lf_world_get_collision(self->world), eye, direction,
		                                 distance, &hit) || hit.distance >= distance)) {
			lf_session_open_container(self, container);
			if (out_result != NULL) {
				memset(out_result, 0, sizeof(*out_result));
				out_result->outcome = LF_ACTIVATION_OUTCOME_CONTAINER_OPENED;
				out_result->hit = TRUE;
				out_result->distance = distance;
				out_result->position[0] = eye[0] + direction[0] * distance;
				out_result->position[1] = eye[1] + direction[1] * distance;
				out_result->position[2] = eye[2] + direction[2] * distance;
				out_result->object_load_id = lf_container_get_load_id(container);
				out_result->object_kind = LF_SCENE_OBJECT_KIND_CONTAINER;
			}
			return TRUE;
		}
	}

	/* --- M6: a person in reach, not behind the first wall --- */
	if (self->npcs != NULL) {
		LfNpc *npc;
		LfCollisionHit hit;
		gfloat distance;

		npc = lf_npc_manager_pick(self->npcs, eye, direction, LF_NPC_REACH, &distance);
		if (npc != NULL &&
		    (!lf_collision_world_raycast(lf_world_get_collision(self->world), eye, direction,
		                                 distance, &hit) || hit.distance >= distance)) {
			if (out_result != NULL) {
				memset(out_result, 0, sizeof(*out_result));
				out_result->outcome = LF_ACTIVATION_OUTCOME_NPC;
				out_result->hit = TRUE;
				out_result->distance = distance;
				out_result->position[0] = eye[0] + direction[0] * distance;
				out_result->position[1] = eye[1] + direction[1] * distance;
				out_result->position[2] = eye[2] + direction[2] * distance;
				out_result->object_load_id = lf_npc_get_load_id(npc);
			}
			return lf_npc_manager_click(self->npcs, self, npc,
			                            lf_activation_get_mode(self->activation), error);
		}
	}

	return lf_activation_activate(self->activation, eye, direction, out_result, error);
}

/*
 * lf_session_get_player_ray:
 * The ray lf_session_activate() casts: the motor's eye and the look.
 */
gboolean
lf_session_get_player_ray(
	LfSession *self,
	gfloat    *eye,
	gfloat    *direction
){
	gfloat yaw;
	gfloat pitch;

	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);
	g_return_val_if_fail(eye != NULL && direction != NULL, FALSE);

	if (self->motor == NULL)
		return FALSE;
	yaw = (gfloat)((gdouble)self->yaw * G_PI / 180.0);
	pitch = (gfloat)((gdouble)self->pitch * G_PI / 180.0);
	direction[0] = sinf(yaw) * cosf(pitch);
	direction[1] = sinf(pitch);
	direction[2] = cosf(yaw) * cosf(pitch);
	lf_player_motor_get_eye_position(self->motor, eye);
	/* M14 (U14.7): the VR controller's aim */
	if (self->aim_set) {
		memcpy(eye, self->aim_origin, sizeof(self->aim_origin));
		memcpy(direction, self->aim_direction, sizeof(self->aim_direction));
	}
	return TRUE;
}

/*
 * lf_session_set_aim_ray:
 * M14 (U14.7): the controller's ray replaces the look's for aiming.
 */
void
lf_session_set_aim_ray(
	LfSession    *self,
	const gfloat *origin,
	const gfloat *direction
){
	gfloat length;

	g_return_if_fail(LF_IS_SESSION(self));

	self->aim_set = FALSE;
	if (origin == NULL || direction == NULL)
		return;
	if (!isfinite(origin[0]) || !isfinite(origin[1]) || !isfinite(origin[2]) ||
	    !isfinite(direction[0]) || !isfinite(direction[1]) || !isfinite(direction[2]))
		return;
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	if (length < 1e-6f)
		return;
	memcpy(self->aim_origin, origin, sizeof(self->aim_origin));
	self->aim_direction[0] = direction[0] / length;
	self->aim_direction[1] = direction[1] / length;
	self->aim_direction[2] = direction[2] / length;
	self->aim_set = TRUE;
}

gboolean
lf_session_get_aim_ray(
	LfSession *self,
	gfloat    *origin,
	gfloat    *direction
){
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	if (!self->aim_set)
		return FALSE;
	if (origin != NULL)
		memcpy(origin, self->aim_origin, sizeof(self->aim_origin));
	if (direction != NULL)
		memcpy(direction, self->aim_direction, sizeof(self->aim_direction));
	return TRUE;
}

const gchar *
lf_session_get_player_name(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->player_name;
}

const gchar *
lf_session_get_player_class(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->player_class;
}

void
lf_session_set_player_character(
	LfSession   *self,
	const gchar *name,
	const gchar *class_name
){
	gchar *new_name;
	gchar *new_class;

	g_return_if_fail(LF_IS_SESSION(self));

	/* copy first: @name may be the current record */
	new_name = (name != NULL && class_name != NULL) ? g_strdup(name) : NULL;
	new_class = (name != NULL && class_name != NULL) ? g_strdup(class_name) : NULL;
	g_free(self->player_name);
	g_free(self->player_class);
	self->player_name = new_name;
	self->player_class = new_class;
}

/* ------------------------------------------------------------------ */
/* Pending quests (M7 starts them)                                      */

void
lf_session_add_pending_quest(
	LfSession   *self,
	const gchar *quest_name
){
	guint i;

	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(quest_name != NULL && *quest_name != '\0');

	/* the last slot is the terminator */
	for (i = 0; i + 1 < self->quests->len; i++) {
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(self->quests, i), quest_name) == 0)
			return;
	}
	g_ptr_array_insert(self->quests, (gint)self->quests->len - 1, g_strdup(quest_name));
}

const gchar * const *
lf_session_get_pending_quests(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return (const gchar * const *)self->quests->pdata;
}

void
lf_session_clear_pending_quests(LfSession *self)
{
	g_return_if_fail(LF_IS_SESSION(self));

	g_ptr_array_set_size(self->quests, 0);
	g_ptr_array_add(self->quests, NULL);
}

/* ------------------------------------------------------------------ */
/* Getters and messages                                                 */

LfConfig *
lf_session_get_config(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->config;
}

LfHookBus *
lf_session_get_hooks(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->hooks;
}

LfVfs *
lf_session_get_vfs(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->vfs;
}

LfAssets *
lf_session_get_assets(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->assets;
}

LfWorld *
lf_session_get_world(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->world;
}

LfWorldTime *
lf_session_get_world_time(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->clock;
}

LfPlayerMotor *
lf_session_get_player_motor(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->motor;
}

LfActionSystem *
lf_session_get_action_system(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->actions;
}

LfActivation *
lf_session_get_activation(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->activation;
}

/* headless runs have no HUD: the debug log is the message line */
void
lf_session_post_message(
	LfSession   *session,
	const gchar *text
){
	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(text != NULL);

	g_debug("session message: %s", text);
	g_signal_emit(session, signals[SIGNAL_MESSAGE], 0, text);
}

/*
 * lf_session_post_message_for:
 * The display time rides along on the instance for the length of the
 * emission (the "message" signal keeps its one-string signature, so
 * every existing handler still hears the text); nested posts restore
 * the outer value.
 */
void
lf_session_post_message_for(
	LfSession   *session,
	const gchar *text,
	gdouble      seconds
){
	gdouble outer;

	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(text != NULL);

	outer = session->message_seconds;
	session->message_seconds = MAX(seconds, 0.0);
	lf_session_post_message(session, text);
	session->message_seconds = outer;
}

gdouble
lf_session_get_message_seconds(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), 0.0);

	return session->message_seconds;
}

/* ------------------------------------------------------------------ */
/* M3 contract (U3.0): fight, loot, save                                 */

LfRandom *
lf_session_get_random(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->random;
}

LfTables *
lf_session_get_tables(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->tables != NULL ? self->tables : lf_tables_get_default();
}

GPtrArray *
lf_session_get_classes(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->classes;
}

LfMonsterFile *
lf_session_get_monsters(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->monsters;
}

LfItemsFile *
lf_session_get_items_file(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->items_file;
}

LfItemTemplateTable *
lf_session_get_item_templates(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->templates;
}

LfEnemyCatalog *
lf_session_get_enemies(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->enemies;
}

LfPlayer *
lf_session_get_player(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->player;
}

/*
 * lf_session_set_player:
 * The old player's death handler goes with it; the subsystems that hold
 * the player follow; god mode comes from debug.god-mode; the M2
 * character record (name, class) mirrors the entity.
 */
void
lf_session_set_player(
	LfSession *self,
	LfPlayer  *player
){
	LfCareer *career;
	gboolean god_mode;

	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(LF_IS_PLAYER(player));

	if (self->player != NULL)
		g_signal_handlers_disconnect_by_data(self->player, self);
	g_set_object(&self->player, player);
	self->player_dead = lf_entity_is_dead(LF_ENTITY(player));
	g_signal_connect_object(player, "died", G_CALLBACK(on_entity_died), self, (GConnectFlags)0);
	lf_entity_set_hook_bus(LF_ENTITY(player), self->hooks);

	g_object_get(self->config, "debug-god-mode", &god_mode, NULL);
	lf_player_set_god_mode(player, god_mode);
	if (self->entities != NULL)
		lf_entity_manager_set_player(self->entities, player);
	if (self->loot != NULL)
		lf_loot_system_set_player(self->loot, player);
	if (self->progression != NULL)
		lf_progression_set_player(self->progression, player);
	/* M6: the faction table reads the player's social standing */
	if (self->factions != NULL)
		lf_faction_table_set_player(self->factions, player);
	lf_effect_manager_set_session(lf_entity_get_effects(LF_ENTITY(player)), self);

	career = lf_entity_get_career(LF_ENTITY(player));
	if (lf_entity_get_name(LF_ENTITY(player))[0] != '\0' && career != NULL && career->name != NULL)
		lf_session_set_player_character(self, lf_entity_get_name(LF_ENTITY(player)), career->name);
}

gboolean
lf_session_is_player_dead(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	return self->player_dead;
}

/*
 * lf_session_revive_player:
 * M11 (U11.5): the respawn; the dead flag of the session follows the
 * player's.
 */
gboolean
lf_session_revive_player(
	LfSession *self,
	gint       health
){
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	if (self->player == NULL)
		return FALSE;
	lf_entity_revive(LF_ENTITY(self->player), health);
	self->player_dead = FALSE;
	return TRUE;
}

LfEntityManager *
lf_session_get_entities(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->entities;
}

LfLootSystem *
lf_session_get_loot(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->loot;
}

LfMelee *
lf_session_get_melee(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->melee;
}

LfSaveGame *
lf_session_get_save_game(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->save;
}

/* the simulation only asks; LfSfx (presentation) plays */
void
lf_session_play_sound(
	LfSession    *self,
	gint          clip,
	const gfloat *position,
	gfloat        volume
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (clip < 0)
		return;
	g_signal_emit(self, signals[SIGNAL_SOUND], 0, clip, position != NULL,
	              position != NULL ? (gdouble)position[0] : 0.0,
	              position != NULL ? (gdouble)position[1] : 0.0,
	              position != NULL ? (gdouble)position[2] : 0.0,
	              (gdouble)CLAMP(volume, 0.0f, 1.0f));
}

/*
 * lf_session_open_container:
 * Contents are rolled by the loot system when the container was placed
 * (U3.4); opening only announces it to the presentation and scripts.
 */
void
lf_session_open_container(
	LfSession   *self,
	LfContainer *container
){
	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(LF_IS_CONTAINER(container));

	/* M21 (U21.4): the loot filter takes what it is told to take on opening;
	 * when that was everything, there is nothing left to show */
	if (self->loot != NULL) {
		gint clip;
		guint taken;

		clip = -1;
		g_object_ref(container);
		taken = lf_loot_system_apply_open(self->loot, container, &clip);
		if (clip >= 0)
			lf_session_play_sound(self, clip, NULL, 1.0f);
		if (taken > 0 && lf_item_collection_get_count(lf_container_get_items(container)) == 0) {
			g_object_unref(container);
			return;
		}
		g_object_unref(container);
	}
	g_signal_emit(self, signals[SIGNAL_CONTAINER_OPENED], 0, container);
}

/* --- M4 subsystems (contract U4.0) --- */

LfProgression *
lf_session_get_progression(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->progression;
}

LfRest *
lf_session_get_rest(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->rest;
}

LfMusic *
lf_session_get_music(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->music;
}

LfAmbience *
lf_session_get_ambience(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->ambience;
}

LfLighting *
lf_session_get_lighting(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->lighting;
}

/* --- M5 --- */

LfMagic *
lf_session_get_magic(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->magic;
}

LfSpellCast *
lf_session_get_spell_cast(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->spell_cast;
}

/* ------------------------------------------------------------------ */
/* Lanes and M6 getters (M6 contract)                                   */

LfTravel *
lf_session_get_travel(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->travel;
}

LfEncounters *
lf_session_get_encounters(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->encounters;
}

LfWeather *
lf_session_get_weather(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->weather;
}

LfAutomap *
lf_session_get_automap(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->automap;
}

LfQuestMachine *
lf_session_get_quest_machine(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->quest_machine;
}

LfQuestLibrary *
lf_session_get_quest_library(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->quest_library;
}

LfQuestSessionWorld *
lf_session_get_quest_world(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->quest_world;
}

LfQuestLists *
lf_session_get_quest_lists(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->quest_lists;
}

LfFactionTable *
lf_session_get_factions(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->factions;
}

LfGuildManager *
lf_session_get_guilds(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->guilds;
}

LfBuildingDirectory *
lf_session_get_buildings(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->buildings;
}

LfNpcManager *
lf_session_get_npcs(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->npcs;
}

LfMacros *
lf_session_get_macros(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->macros;
}

LfTalkManager *
lf_session_get_talk(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->talk;
}

LfEconomy *
lf_session_get_economy(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->economy;
}

LfCrimeSystem *
lf_session_get_crime(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->crime;
}

/* --- M7 contract getters --- */

LfMovement *
lf_session_get_movement(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->movement;
}

LfCurses *
lf_session_get_curses(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->curses;
}

LfDaedraSummoning *
lf_session_get_daedra_summoning(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->summoning;
}

LfCinematics *
lf_session_get_cinematics(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->cinematics;
}

LfMainQuest *
lf_session_get_main_quest(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->main_quest;
}

void
lf_session_suppress_enemy_spawns(LfSession *self)
{
	g_return_if_fail(LF_IS_SESSION(self));

	self->suppress_spawns = TRUE;
}

void
lf_session_set_input_filter(
	LfSession            *self,
	LfSessionInputFilter  filter,
	gpointer              user_data,
	GDestroyNotify        notify
){
	GDestroyNotify old_notify;
	gpointer old_data;

	g_return_if_fail(LF_IS_SESSION(self));

	old_notify = self->input_filter_notify;
	old_data = self->input_filter_data;
	self->input_filter = filter;
	self->input_filter_data = user_data;
	self->input_filter_notify = notify;
	if (old_notify != NULL)
		old_notify(old_data);
}

/* ------------------------------------------------------------------ */
/* M22 (U22.1): pause and simulation speed                              */

void
lf_session_set_paused(
	LfSession *self,
	gboolean   paused
){
	g_return_if_fail(LF_IS_SESSION(self));

	self->paused = paused ? TRUE : FALSE;
}

gboolean
lf_session_get_paused(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	return self->paused;
}

void
lf_session_set_time_scale(
	LfSession *self,
	gdouble    scale
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (!isfinite(scale))
		scale = 1.0;
	self->time_scale = CLAMP(scale, LF_SESSION_MIN_TIME_SCALE, LF_SESSION_MAX_TIME_SCALE);
}

gdouble
lf_session_get_time_scale(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 1.0);

	return self->time_scale;
}
