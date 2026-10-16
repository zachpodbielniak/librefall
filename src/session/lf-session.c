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
#include "combat/lf-casting-private.h"

#include <math.h>
#include <string.h>

/* a step's accumulator may undershoot one fixed dt by rounding noise;
 * this much slack still counts as a full tick */
#define LF_SESSION_DT_EPSILON (1e-9)

/* the headless loop's frame length without a fixed dt (60 Hz) */
#define LF_SESSION_HEADLESS_DT (1.0 / 60.0)

/* M4: the save section of LfProgression's state */
#define LF_SESSION_PROGRESSION_SECTION "progression"

/* Daggerfall Unity's StreamingWorld start-up passes (main.c --overworld) */
#define LF_SESSION_COAST_PASSES     (2)
#define LF_SESSION_SMOOTH_THRESHOLD (20)

struct _LfSession {
	GObject         parent_instance;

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

	/* M5: magic (GPU-free) */
	LfMagic             *magic;       /* owned */
	LfSpellCast         *spell_cast;  /* owned */
	guint                magic_hooks[2]; /* new-game, load: round clock reset */
	GRand          *rand;        /* owned */
	GPtrArray      *quests;      /* owned gchar *, NULL-terminated */
	gchar          *player_name;
	gchar          *player_class;
	LfMotorInput    input;       /* latched; yaw replaced per tick */
	gfloat          yaw;
	gfloat          pitch;
	gdouble         fixed_dt;
	gdouble         accumulator;
	gdouble         time;
	guint64         ticks;
	guint32         seed;
	gint            exit_code;
	gboolean        quit;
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
	}
	if (self->items_file != NULL) {
		g_autoptr(GError) error = NULL;

		self->templates = lf_item_template_table_new(self->items_file, self->tables, &error);
		report_data("item template table", error);
	}
	if (self->templates != NULL) {
		g_autoptr(GError) error = NULL;

		self->loot_gen = lf_loot_generator_new(self->templates, self->tables, &error);
		report_data("loot tables", error);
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
	variant = lf_loot_generator_get_equipment_variant(self->loot_gen,
	                                                  lf_enemy_get_mobile_id(enemy),
	                                                  lf_entity_get_kind(LF_ENTITY(enemy)),
	                                                  self->random);
	if (variant < 0)
		return FALSE;
	level = self->player != NULL ? lf_entity_get_level(LF_ENTITY(self->player)) : 1;
	lf_loot_generator_assign_enemy_equipment(self->loot_gen, LF_ENTITY(enemy),
	                                         lf_enemy_get_mobile_id(enemy), level, variant,
	                                         self->random);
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
		                              save_progression, load_progression,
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
	g_signal_connect_object(self->entities, "entity-added", G_CALLBACK(on_entity_added),
	                        self, (GConnectFlags)0);
	g_signal_connect_object(self->entities, "sound", G_CALLBACK(on_entity_sound),
	                        self, (GConnectFlags)0);
	self->loot = lf_loot_system_new(self->hooks, self->world, self->templates,
	                                self->loot_gen, self->random);
	self->melee = lf_melee_new(self);
	self->save = lf_save_game_new(self);
	if (self->loot_gen != NULL)
		self->spawned_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_SPAWNED,
		                                              "session", on_entity_spawned, self,
		                                              NULL, -100);

	create_m4(self);
	create_m5(self);

	/* a default character until a new game or a load replaces it */
	player = lf_player_new(NULL, NULL);
	lf_session_set_player(self, player);
	/* M5: enchanted items follow the player's equipment (U5.5); hits
	 * infect, poisons and curses react to the game (U5.2c) */
	lf_enchant_attach(self);
	lf_effects_attach(self);
	/* M5 integration: cast-spell actions (spell traps) */
	lf_spell_trap_attach(self);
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

	/* --- data: a failure here drops the half-built session --- */
	if (!open_archives(self, error))
		return NULL;
	self->assets = lf_assets_new(vfs, hooks);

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

/*
 * run_tick:
 * One simulation tick of @delta seconds, in the documented order:
 * pre-update, motor, world (floating origin follows the motor),
 * actions, clock, post-update, counters.
 */
static void
run_tick(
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
	/* M4: a resting player does not move (the rest passes the hours) */
	if (!self->player_dead && !(self->rest != NULL && lf_rest_is_resting(self->rest)))
		lf_player_motor_step(self->motor, &input, (gfloat)delta);
	self->input.jump = FALSE;

	/* --- world: streaming, scene animation, floating origin --- */
	lf_player_motor_get_position(self->motor, feet);
	if (lf_world_update(self->world, feet, delta, offset)) {
		lf_player_motor_translate(self->motor, offset);
		if (self->entities != NULL)
			lf_entity_manager_translate(self->entities, offset);
		if (self->loot != NULL)
			lf_loot_system_translate(self->loot, offset);
		if (self->spell_cast != NULL)
			lf_spell_cast_translate(self->spell_cast, offset);
	}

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
	lf_music_update(self->music, self, delta);
	lf_ambience_update(self->ambience, self, delta);
	lf_lighting_update(self->lighting, self, delta);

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

	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;

	if (self->fixed_dt <= 0.0) {
		run_tick(self, MIN(delta, LF_SESSION_MAX_DELTA));
		return 1;
	}

	ran = 0;
	self->accumulator += delta;
	while (self->accumulator + LF_SESSION_DT_EPSILON >= self->fixed_dt &&
	       ran < LF_SESSION_MAX_TICKS_PER_STEP && !self->quit) {
		run_tick(self, self->fixed_dt);
		self->accumulator -= self->fixed_dt;
		ran++;
	}

	/* a backlog beyond the cap is dropped (keeping the partial tick);
	 * rounding slack never leaves the accumulator negative */
	if (ran == LF_SESSION_MAX_TICKS_PER_STEP && self->accumulator >= self->fixed_dt)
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
		if (self->quit)
			break;
		lf_session_step(self, dt);
	}
	g_debug("session: headless loop ended after %u frame(s), %" G_GUINT64_FORMAT " tick(s)",
	        i, self->ticks);
	return TRUE;
}

/* the first request wins, so a failing assert's code is not overwritten */
void
lf_session_request_quit(
	LfSession *self,
	gint       exit_code
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (self->quit)
		return;
	self->quit = TRUE;
	self->exit_code = exit_code;
}

gboolean
lf_session_get_quit_requested(
	LfSession *self,
	gint      *exit_code
){
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	if (exit_code != NULL)
		*exit_code = self->exit_code;
	return self->quit;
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

	return lf_activation_activate(self->activation, eye, direction, out_result, error);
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
