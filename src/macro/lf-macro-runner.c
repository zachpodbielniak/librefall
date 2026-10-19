/*
 * lf-macro-runner.c - running macros and script tasks in a session
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Layout of the runner:
 *
 *   scheduler   the session's LrgScriptScheduler, stepped on every
 *               pre-update with the session's delta; budgets from
 *               macros.frame-budget-ms, macros.instruction-budget and
 *               macros.watchdog-ms
 *   runs        a macro run is a C step task (LrgScriptTaskCallback)
 *               named "macro:<id>" walking the program's lines, at most
 *               LF_MACRO_RUNNER_LINES_PER_FRAME a frame; a /run line in
 *               Lua becomes a coroutine task "macro-run:<id>" the run
 *               waits for (a condition wait); other runtimes run the
 *               code to its end at once
 *   runtimes    one LrgScripting context per runtime name, made on first
 *               use, with the lf.* API owned by LF_MACRO_RUNNER_OWNER (the
 *               Lua one with the JIT off, so every loop is preemptible)
 *   commands    the built-in slash commands (a table below) and the
 *               registered ones (mods)
 *   input       a pressed input-action hook cancels the macros
 *               (lf_macro_runner_cancel_on_input())
 *   book        the macros; the character's are the save section
 *               "macros", the account's live in the account file and
 *               are written back after every change
 */

#include "librefall.h"
#include "config/lf-config-compiler-private.h"
#include "entity/lf-progression-private.h"
#include "scripting/lf-script-api-private.h"
#include "save/lf-save-migrations-private.h"
#include "macro/lf-macro-python-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define RUNNER_DATA_KEY  "lf-macro-runner"
#define RUN_PREFIX       "macro:"
#define SCRIPT_PREFIX    "macro-run:"
#define MACROS_SECTION   "macros"

/* what one line did */
typedef enum {
	LINE_NEXT,
	LINE_WAIT,     /* a wait is set on the task */
	LINE_STOP,     /* the run ends (/stopmacro, /stop) */
	LINE_FAIL      /* error set */
} LineResult;

/* one run of a macro: the data of its step task */
typedef struct {
	LfMacroRunner  *runner;   /* borrowed: the runner's scheduler owns the task */
	LfMacroProgram *program;
	gchar          *macro_id; /* nullable for a text run */
	gchar          *name;
	gchar          *runtime;
	guint           line;
	guint           depth;
	guint           child;    /* a task waited for, 0 none */
} MacroRun;

/* a registered command */
typedef struct {
	gchar              *name;
	gchar              *help;
	gchar              *owner;
	LfSlashCommandFunc  func;
	gpointer            user_data;
	GDestroyNotify      destroy;
	gboolean            overrides;  /* takes a built-in's place (M16 U16.2) */
} Command;

struct _LfMacroRunner {
	GObject             parent_instance;

	LfSession          *session;    /* weak pointer */
	LfHookBus          *hooks;      /* owned, nullable */
	LfConfig           *config;     /* owned */
	LrgScriptScheduler *scheduler;  /* owned */
	LfUserMacroBook    *book;       /* owned */
	GHashTable         *runtimes;   /* runtime name -> LrgScripting (owned) */
	GHashTable         *commands;   /* name -> Command */
	GWeakRef            target;
	guint               modifiers;
	gchar              *account_path;
	gboolean            loading_account;
	GArray             *hook_ids;
	gulong              config_id;
	GHashTable         *failed;     /* task id -> error message, until a run reads it */
	gboolean            macros_loaded;  /* this load's save had "macros" */
	/* M16 (U16.4): the group's conditions and named units */
	LfMacroStateFunc    state_func;
	LfMacroUnitFunc     unit_func;
	gpointer            units_data;
	GDestroyNotify      units_destroy;
	/* tab targeting: the unit of the line running now (borrowed from the
	 * program, valid while the line runs) */
	const gchar        *line_unit;
	guint               python_serial;  /* G7: ids of the Python harness runs */
	/* G7: the code running to its end at once (Gjs, crispy C): its frame budget's
	 * end, 0 while none runs (lf_macro_runner_should_yield()) */
	gint64              foreign_deadline;
	guint               foreign_depth;
};

G_DEFINE_FINAL_TYPE(LfMacroRunner, lf_macro_runner, G_TYPE_OBJECT)

enum {
	SIGNAL_TARGET_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

typedef LineResult (*BuiltinFunc)(LfMacroRunner  *self,
                                  MacroRun       *run,
                                  LrgScriptTask  *task,
                                  const gchar    *argument,
                                  GError        **error);

static gboolean start_run(LfMacroRunner *self, LfMacroProgram *program, const gchar *macro_id,
                          const gchar *name, const gchar *runtime, guint depth, guint *out_id,
                          GError **error);

/* ------------------------------------------------------------------ */
/* small helpers                                                        */
/* ------------------------------------------------------------------ */

static void
command_free(gpointer data)
{
	Command *command;

	command = (Command *)data;
	if (command->destroy != NULL && command->user_data != NULL)
		command->destroy(command->user_data);
	g_free(command->name);
	g_free(command->help);
	g_free(command->owner);
	g_free(command);
}

static void
macro_run_free(gpointer data)
{
	MacroRun *run;

	run = (MacroRun *)data;
	if (run->program != NULL)
		lf_macro_program_unref(run->program);
	g_free(run->macro_id);
	g_free(run->name);
	g_free(run->runtime);
	g_free(run);
}

/* a refusal or a note for the player: the message line and the log */
static void
post(
	LfMacroRunner *self,
	const gchar   *text
){
	g_message("macro: %s", text);
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

static LfEntity *
player_of(LfMacroRunner *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/* "macro:c3" -> "c3" (NULL for other names) */
static const gchar *
task_macro_id(LrgScriptTask *task)
{
	const gchar *name;

	name = lrg_script_task_get_name(task);
	if (name == NULL)
		return NULL;
	if (g_str_has_prefix(name, RUN_PREFIX))
		return name + strlen(RUN_PREFIX);
	if (g_str_has_prefix(name, SCRIPT_PREFIX))
		return name + strlen(SCRIPT_PREFIX);
	return NULL;
}

/* ------------------------------------------------------------------ */
/* runtimes                                                             */
/* ------------------------------------------------------------------ */

gboolean
lf_macro_runner_runtime_is_available(
	LfMacroRunner *self,
	const gchar   *runtime
){
	LrgScriptingManager *manager;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	if (!lf_user_macro_runtime_is_known(runtime))
		return FALSE;
	manager = lrg_scripting_manager_get_default();
	if (strcmp(runtime, "lua") == 0)
		return lrg_scripting_manager_is_available(manager, LRG_SCRIPT_LANGUAGE_LUA);
	if (strcmp(runtime, "python") == 0 || strcmp(runtime, "pygobject") == 0)
		return lrg_scripting_manager_is_available(manager, LRG_SCRIPT_LANGUAGE_PYTHON);
	if (strcmp(runtime, "js") == 0)
		return lrg_scripting_manager_is_available(manager, LRG_SCRIPT_LANGUAGE_GJS);
	if (strcmp(runtime, "c") == 0)
		return lrg_scripting_manager_is_available(manager, LRG_SCRIPT_LANGUAGE_CRISPY);
	return FALSE;
}

/* a new context for @runtime (NULL when this build lacks it) */
static LrgScripting *
create_context(const gchar *runtime)
{
	LrgScriptingManager *manager;

	manager = lrg_scripting_manager_get_default();
	if (strcmp(runtime, "lua") == 0) {
		LrgScripting *lua;

		lua = lrg_scripting_manager_create_context(manager, LRG_SCRIPT_LANGUAGE_LUA);
#ifdef LRG_HAS_LUAJIT
		/* compiled traces skip the budget's hook: interpret everything */
		if (lua != NULL && LRG_IS_SCRIPTING_LUA(lua))
			lrg_scripting_lua_set_jit_enabled(LRG_SCRIPTING_LUA(lua), FALSE);
#endif
		return lua;
	}
	if (strcmp(runtime, "python") == 0)
		return lrg_scripting_manager_create_context(manager, LRG_SCRIPT_LANGUAGE_PYTHON);
	if (strcmp(runtime, "pygobject") == 0) {
#ifdef LRG_HAS_PYTHON
		return LRG_SCRIPTING(lrg_scripting_pygobject_new());
#else
		return NULL;
#endif
	}
	if (strcmp(runtime, "js") == 0)
		return lrg_scripting_manager_create_context(manager, LRG_SCRIPT_LANGUAGE_GJS);
	if (strcmp(runtime, "c") == 0) {
		LrgScripting *crispy;

		crispy = lrg_scripting_manager_create_context(manager, LRG_SCRIPT_LANGUAGE_CRISPY);
#ifdef LRG_HAS_CRISPY
		/* librefall's headers, builds cached apart from the mods' */
		if (crispy != NULL && LRG_IS_SCRIPTING_CRISPY(crispy)) {
			g_autofree gchar *flags = NULL;
			g_autofree gchar *cache_dir = NULL;

			flags = lf_config_compiler_get_include_flags();
			if (flags[0] != '\0')
				lrg_scripting_crispy_add_cflags(LRG_SCRIPTING_CRISPY(crispy), flags);
			cache_dir = g_build_filename(g_get_user_cache_dir(), "librefall", "macros", NULL);
			lrg_scripting_crispy_set_cache_dir(LRG_SCRIPTING_CRISPY(crispy), cache_dir);
		}
#endif
		return crispy;
	}
	return NULL;
}

gpointer
lf_macro_runner_get_runtime(
	LfMacroRunner  *self,
	const gchar    *runtime,
	GError        **error
){
	g_autoptr(LrgScripting) context = NULL;
	g_autoptr(LfScriptApi) api = NULL;
	LrgScripting *known;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), NULL);

	if (runtime == NULL)
		runtime = LF_USER_MACRO_DEFAULT_RUNTIME;
	known = (LrgScripting *)g_hash_table_lookup(self->runtimes, runtime);
	if (known != NULL)
		return known;
	if (!lf_macro_runner_runtime_is_available(self, runtime)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "the macro runtime '%s' is not available in this build", runtime);
		return NULL;
	}
	context = create_context(runtime);
	if (context == NULL || self->hooks == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "could not create a '%s' macro runtime", runtime);
		return NULL;
	}

	/* --- the lf.* API, owned by the macros, acting on the session --- */
	api = lf_script_api_new(self->hooks, self->config, LF_MACRO_RUNNER_OWNER);
	if (self->session != NULL)
		lf_script_api_set_session(api, self->session);
	if (!lf_script_api_install(api, context, error))
		return NULL;
	g_hash_table_insert(self->runtimes, g_strdup(runtime), g_object_ref(context));
	return context;
}

/* ------------------------------------------------------------------ */
/* conditions                                                           */
/* ------------------------------------------------------------------ */

void
lf_macro_runner_set_modifiers(
	LfMacroRunner *self,
	guint          modifiers
){
	g_return_if_fail(LF_IS_MACRO_RUNNER(self));
	self->modifiers = modifiers & (LF_MACRO_MOD_SHIFT | LF_MACRO_MOD_CTRL | LF_MACRO_MOD_ALT);
}

guint
lf_macro_runner_get_modifiers(LfMacroRunner *self)
{
	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), 0);
	return self->modifiers;
}

LfEntity *
lf_macro_runner_get_target(LfMacroRunner *self)
{
	LfEntity *target;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), NULL);
	/* the weak reference's strong one is dropped at once: the session
	 * keeps its entities alive while they are in the world */
	target = (LfEntity *)g_weak_ref_get(&self->target);
	if (target != NULL)
		g_object_unref(target);
	return target;
}

void
lf_macro_runner_set_target(
	LfMacroRunner *self,
	LfEntity      *target
){
	g_return_if_fail(LF_IS_MACRO_RUNNER(self));
	g_return_if_fail(target == NULL || LF_IS_ENTITY(target));
	g_weak_ref_set(&self->target, target);
	g_signal_emit(self, signals[SIGNAL_TARGET_CHANGED], 0, target);
}

void
lf_macro_runner_set_units(
	LfMacroRunner    *self,
	LfMacroStateFunc  state_func,
	LfMacroUnitFunc   unit_func,
	gpointer          user_data,
	GDestroyNotify    destroy
){
	g_return_if_fail(LF_IS_MACRO_RUNNER(self));

	/* the previous provider's data goes first */
	if (self->units_destroy != NULL && self->units_data != NULL)
		self->units_destroy(self->units_data);
	self->state_func = state_func;
	self->unit_func = unit_func;
	self->units_data = user_data;
	self->units_destroy = destroy;
}

/* tab targeting: the units only the targeting knows */
static gboolean
targeting_token(const gchar *unit)
{
	return g_ascii_strcasecmp(unit, "focus") == 0 || g_ascii_strcasecmp(unit, "targettarget") == 0 ||
	       g_ascii_strcasecmp(unit, "focustarget") == 0 || g_ascii_strcasecmp(unit, "mouseover") == 0;
}

/* the targeting's view of a unit; with @select it becomes the target.
 * Entities by name stay /target's own (the nearest foe of that name), so
 * only the slots, the party slots, players and people resolve here. */
static gboolean
resolve_targeting(
	LfMacroRunner    *self,
	const gchar      *unit,
	gboolean          select,
	LfMacroUnitState *out_state
){
	g_autoptr(LfTargetUnit) found = NULL;
	LfTargeting *targeting;

	targeting = self->session != NULL ? lf_targeting_get_for_session(self->session) : NULL;
	if (targeting == NULL)
		return FALSE;
	found = lf_targeting_resolve(targeting, unit);
	if (found == NULL)
		return FALSE;
	if (!targeting_token(unit) && strncmp(unit, "party", 5) != 0 && found->kind == LF_TARGET_KIND_ENTITY)
		return FALSE;
	out_state->exists = TRUE;
	out_state->dead = found->dead;
	out_state->hostile = found->reaction == LF_TARGET_REACTION_HOSTILE;
	out_state->member = found->member;
	if (select)
		lf_targeting_set_target(targeting, found->kind, found->id);
	return TRUE;
}

gboolean
lf_macro_runner_resolve_unit(
	LfMacroRunner    *self,
	const gchar      *unit,
	gboolean          select,
	LfMacroUnitState *out_state
){
	LfMacroUnitState ignored;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	if (out_state == NULL)
		out_state = &ignored;
	memset(out_state, 0, sizeof(*out_state));
	if (unit == NULL || *unit == '\0')
		return FALSE;
	/* tab targeting: @focus, @targettarget, @focustarget, @mouseover */
	if (targeting_token(unit))
		return resolve_targeting(self, unit, select, out_state);
	if (self->unit_func != NULL && self->unit_func(unit, select, out_state, self->units_data))
		return TRUE;
	memset(out_state, 0, sizeof(*out_state));
	/* tab targeting: @party1 .. @party4 and other players or people by name */
	return resolve_targeting(self, unit, select, out_state);
}

/* the program's resolver: the provider's, without selecting */
static gboolean
resolve_for_program(
	const gchar      *unit,
	gboolean          select,
	LfMacroUnitState *out_state,
	gpointer          user_data
){
	(void)select;
	return lf_macro_runner_resolve_unit(LF_MACRO_RUNNER(user_data), unit, FALSE, out_state);
}

static gboolean
entity_dead(LfEntity *entity)
{
	return lf_entity_get_health(entity) <= 0;
}

void
lf_macro_runner_get_state(
	LfMacroRunner *self,
	LfMacroState  *out_state
){
	LfPlayerMotor *motor;
	LfEntity *target;
	LfWorld *world;

	g_return_if_fail(LF_IS_MACRO_RUNNER(self));
	g_return_if_fail(out_state != NULL);

	memset(out_state, 0, sizeof(*out_state));
	out_state->modifiers = self->modifiers;
	if (self->session == NULL) {
		if (self->state_func != NULL)
			self->state_func(out_state, self->units_data);
		return;
	}

	/* --- the player's surroundings --- */
	out_state->combat = lf_progression_enemy_near(self->session, LF_REST_ENEMY_RANGE);
	world = lf_session_get_world(self->session);
	if (world != NULL) {
		LfSpace space;

		space = lf_world_get_space(world);
		out_state->indoors = space == LF_SPACE_DUNGEON || space == LF_SPACE_INTERIOR;
		out_state->dungeon = space == LF_SPACE_DUNGEON;
	}
	motor = lf_session_get_player_motor(self->session);
	if (motor != NULL) {
		out_state->swimming = lf_player_motor_get_mode(motor) == LF_MOTOR_MODE_SWIM;
		out_state->stealth = lf_player_motor_get_state(motor) == LF_MOTOR_STATE_SNEAK;
	}
	if (lf_transport_get_for_session(self->session) != NULL)
		out_state->mounted = lf_transport_is_riding(lf_transport_get_for_session(self->session));
	out_state->casting = lf_session_get_spell_cast(self->session) != NULL &&
	                     lf_spell_cast_is_casting(lf_session_get_spell_cast(self->session));
	out_state->player_dead = lf_session_is_player_dead(self->session);

	/* --- the target --- */
	target = lf_macro_runner_get_target(self);
	if (target != NULL) {
		out_state->target_exists = TRUE;
		out_state->target_dead = entity_dead(target);
		out_state->target_hostile = LF_IS_ENEMY(target) && lf_enemy_is_hostile(LF_ENEMY(target));
	}
	/* tab targeting: the target may be a player or a person, and a realm
	 * foe's puppet is hostile (the targeting's sources know) */
	if (lf_targeting_get_for_session(self->session) != NULL &&
	    lf_targeting_is_enabled(lf_targeting_get_for_session(self->session))) {
		g_autoptr(LfTargetUnit) unit = NULL;

		unit = lf_targeting_get_target_unit(lf_targeting_get_for_session(self->session));
		if (unit != NULL) {
			out_state->target_exists = TRUE;
			out_state->target_dead = unit->dead;
			out_state->target_hostile = unit->reaction == LF_TARGET_REACTION_HOSTILE;
			out_state->target_member = unit->member;
		}
	}

	/* --- M16: the group (and a member as the target) --- */
	if (self->state_func != NULL)
		self->state_func(out_state, self->units_data);
}

/* ------------------------------------------------------------------ */
/* the built-in commands                                                */
/* ------------------------------------------------------------------ */

static LineResult
cmd_cast(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	g_autoptr(GError) refused = NULL;
	LfEffectBundleSettings *spell;

	(void)run;
	(void)task;
	if (*argument == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/cast needs a spell name");
		return LINE_FAIL;
	}
	spell = self->session != NULL ? lf_player_actions_find_spell(self->session, argument) : NULL;
	/* tab targeting: "/cast [@focus] Heal" aims at that unit */
	if (spell != NULL && self->line_unit != NULL && lf_targeting_get_for_session(self->session) != NULL) {
		g_autoptr(LfTargetUnit) unit = NULL;
		LfTargeting *targeting;

		targeting = lf_targeting_get_for_session(self->session);
		unit = lf_targeting_resolve(targeting, self->line_unit);
		if (unit != NULL)
			lf_targeting_set_cast_unit(targeting, unit->kind, unit->id);
	}
	if (spell == NULL) {
		g_autofree gchar *note = g_strdup_printf("You do not know the spell '%s'.", argument);

		post(self, note);
		return LINE_NEXT;
	}
	if (!lf_player_actions_cast_spell(self->session, spell, &refused))
		post(self, refused->message);
	else if (lf_action_bars_get_for_session(self->session) != NULL)
		lf_action_bars_note_cast(lf_action_bars_get_for_session(self->session));
	return LINE_NEXT;
}

static LineResult
cmd_use(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	g_autoptr(GError) refused = NULL;
	LfItem *item;

	(void)run;
	(void)task;
	if (*argument == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/use needs an item name or id");
		return LINE_FAIL;
	}
	item = self->session != NULL ? lf_player_actions_find_item(self->session, argument) : NULL;
	if (item == NULL) {
		g_autofree gchar *note = g_strdup_printf("You carry no '%s'.", argument);

		post(self, note);
		return LINE_NEXT;
	}
	if (lf_player_actions_use_item(self->session, item, &refused) == NULL)
		post(self, refused->message);
	return LINE_NEXT;
}

static LineResult
cmd_equipset(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	g_autoptr(GError) refused = NULL;
	LfActionBars *bars;
	LfEntity *player;

	(void)run;
	(void)task;
	(void)error;
	bars = self->session != NULL ? lf_action_bars_get_for_session(self->session) : NULL;
	player = player_of(self);
	if (bars == NULL || player == NULL ||
	    !lf_equipment_sets_equip(lf_action_bars_get_equipment_sets(bars), argument, player, NULL, NULL,
	                             &refused)) {
		post(self, refused != NULL ? refused->message : "You cannot change your equipment now.");
		return LINE_NEXT;
	}
	lf_player_actions_notify_inventory(self->session, "equip-set", NULL);
	return LINE_NEXT;
}

static LineResult
cmd_stop(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	(void)run;
	(void)task;
	(void)argument;
	(void)error;
	lf_macro_runner_stop(self, NULL);
	return LINE_STOP;
}

static LineResult
cmd_stopmacro(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	(void)self;
	(void)run;
	(void)task;
	(void)argument;
	(void)error;
	return LINE_STOP;
}

static LineResult
cmd_say(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	(void)run;
	(void)task;
	(void)error;
	if (*argument != '\0')
		post(self, argument);
	return LINE_NEXT;
}

/* the nearest living foe within range (hostile only when asked) */
static LfEntity *
nearest_foe(
	LfMacroRunner *self,
	const gchar   *name,
	gboolean       hostile_only
){
	LfEntityManager *entities;
	LfEntity *player;
	LfEntity *best;
	gfloat at[3];
	gdouble best_distance;
	guint i;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	player = player_of(self);
	if (entities == NULL || player == NULL)
		return NULL;
	lf_entity_get_position(player, at);
	best = NULL;
	best_distance = LF_MACRO_RUNNER_TARGET_RANGE;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		gfloat where[3];
		gdouble distance;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || entity == player || entity_dead(entity))
			continue;
		if (hostile_only && !(LF_IS_ENEMY(entity) && lf_enemy_is_hostile(LF_ENEMY(entity))))
			continue;
		if (name != NULL) {
			g_autofree gchar *folded = NULL;
			g_autofree gchar *wanted = NULL;
			const gchar *entity_name;

			entity_name = lf_entity_get_name(entity);
			if (entity_name == NULL)
				continue;
			folded = g_utf8_casefold(entity_name, -1);
			wanted = g_utf8_casefold(name, -1);
			if (strstr(folded, wanted) == NULL)
				continue;
		}
		lf_entity_get_position(entity, where);
		distance = sqrt((gdouble)((where[0] - at[0]) * (where[0] - at[0]) +
		                          (where[1] - at[1]) * (where[1] - at[1]) +
		                          (where[2] - at[2]) * (where[2] - at[2])));
		if (distance <= best_distance) {
			best_distance = distance;
			best = entity;
		}
	}
	return best;
}

static LineResult
cmd_target(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	LfEntity *found;
	gboolean any;

	(void)run;
	(void)task;
	(void)error;
	any = *argument == '\0' || g_ascii_strcasecmp(argument, "nearest") == 0 ||
	      g_ascii_strcasecmp(argument, "enemy") == 0;
	/* M16: a member of the player's group (the party target) before a foe */
	if (!any) {
		lf_macro_runner_set_target(self, NULL);
		if (lf_macro_runner_resolve_unit(self, argument, TRUE, NULL))
			return LINE_NEXT;
	}
	found = nearest_foe(self, any ? NULL : argument, any);
	lf_macro_runner_set_target(self, found);
	if (found == NULL)
		post(self, "There is no one to target.");
	return LINE_NEXT;
}

static LineResult
cmd_targetenemy(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	(void)argument;
	/* tab targeting: Tab's own order (the next hostile in front) */
	if (self->session != NULL && lf_targeting_get_for_session(self->session) != NULL &&
	    lf_targeting_is_enabled(lf_targeting_get_for_session(self->session))) {
		if (!lf_targeting_cycle(lf_targeting_get_for_session(self->session), LF_TARGET_FILTER_HOSTILE, FALSE))
			post(self, "There is no one to target.");
		return LINE_NEXT;
	}
	return cmd_target(self, run, task, "", error);
}

static LineResult
cmd_cleartarget(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	(void)run;
	(void)task;
	(void)argument;
	(void)error;
	lf_macro_runner_set_target(self, NULL);
	/* tab targeting: a player's or a person's body is a target too */
	if (self->session != NULL && lf_targeting_get_for_session(self->session) != NULL)
		lf_targeting_clear_target(lf_targeting_get_for_session(self->session));
	return LINE_NEXT;
}

static LineResult
cmd_wait(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	gdouble seconds;
	gchar *end;

	(void)self;
	(void)run;
	seconds = g_ascii_strtod(argument, &end);
	if (end == argument || *end != '\0' || !(seconds >= 0.0) || seconds > 3600.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/wait needs seconds (0 .. 3600)");
		return LINE_FAIL;
	}
	if (task == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "/wait works inside macros only");
		return LINE_FAIL;
	}
	lrg_script_task_wait_seconds(task, seconds);
	return LINE_WAIT;
}

/* the waited-for task is gone or done */
static gboolean
child_done(
	LrgScriptTask *task,
	gpointer       user_data
){
	MacroRun *run;
	LrgScriptTask *child;

	(void)task;
	run = (MacroRun *)user_data;
	child = lrg_script_scheduler_get_task(run->runner->scheduler, run->child);
	return child == NULL || lrg_script_task_is_done(child);
}

static LineResult
cmd_macro(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	g_autoptr(LfMacroProgram) program = NULL;
	LfUserMacro *macro;
	guint depth;
	guint id;

	macro = lf_user_macro_book_get(self->book, argument);
	if (macro == NULL)
		macro = lf_user_macro_book_find(self->book, argument);
	if (macro == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/macro: there is no macro '%s'", argument);
		return LINE_FAIL;
	}
	depth = run != NULL ? run->depth + 1 : 0;
	if (depth > LF_MACRO_RUNNER_MAX_DEPTH) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "/macro: macros nest %d deep at most",
		            LF_MACRO_RUNNER_MAX_DEPTH);
		return LINE_FAIL;
	}
	program = lf_macro_program_parse(lf_user_macro_get_body(macro), error);
	if (program == NULL)
		return LINE_FAIL;
	if (!start_run(self, program, lf_user_macro_get_id(macro), lf_user_macro_get_name(macro),
	               lf_user_macro_get_runtime(macro), depth, &id, error))
		return LINE_FAIL;
	/* inside a run the nested macro is waited for */
	if (run == NULL || task == NULL)
		return LINE_NEXT;
	run->child = id;
	lrg_script_task_wait_condition(task, child_done, run, NULL, 0.0);
	return LINE_WAIT;
}

static LineResult
cmd_page(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	LfActionBars *bars;
	LrgActionBar *bar;
	guint64 page;

	(void)run;
	(void)task;
	bars = self->session != NULL ? lf_action_bars_get_for_session(self->session) : NULL;
	bar = bars != NULL ? (LrgActionBar *)lf_action_bars_get_bar(bars, 0) : NULL;
	if (bar == NULL)
		return LINE_NEXT;
	if (g_ascii_strcasecmp(argument, "next") == 0 || *argument == '\0') {
		lf_action_bars_turn_page(bars, 0, TRUE);
	} else if (g_ascii_strcasecmp(argument, "prev") == 0 || g_ascii_strcasecmp(argument, "previous") == 0) {
		lf_action_bars_turn_page(bars, 0, FALSE);
	} else if (g_ascii_string_to_unsigned(argument, 10, 1, lrg_action_bar_get_page_count(bar), &page, NULL)) {
		lrg_action_bar_set_page(bar, (guint)page - 1);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/page needs next, previous or 1 .. %u",
		            lrg_action_bar_get_page_count(bar));
		return LINE_FAIL;
	}
	return LINE_NEXT;
}

static LineResult
cmd_action(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	g_autoptr(GError) refused = NULL;
	LfActionBars *bars;

	(void)run;
	(void)task;
	(void)error;
	bars = self->session != NULL ? lf_action_bars_get_for_session(self->session) : NULL;
	if (bars == NULL || !lf_action_bars_do_action(bars, argument, &refused))
		post(self, refused != NULL ? refused->message : "That cannot be done now.");
	return LINE_NEXT;
}

static LineResult cmd_help(LfMacroRunner *self, MacroRun *run, LrgScriptTask *task,
                           const gchar *argument, GError **error);

static const struct {
	const gchar *name;
	BuiltinFunc  func;
	const gchar *help;
} builtins[] = {
	{ "cast", cmd_cast, "/cast Spell - cast a spell of the spellbook" },
	{ "use", cmd_use, "/use Item - drink, use, wear or read a carried item (name or #id)" },
	{ "equipset", cmd_equipset, "/equipset Name - put on an equipment set" },
	{ "stop", cmd_stop, "/stop - stop every running macro and its scripts" },
	{ "stopmacro", cmd_stopmacro, "/stopmacro - end this macro" },
	{ "say", cmd_say, "/say Text - show a line on the message line" },
	{ "s", cmd_say, "/s Text - /say" },
	{ "echo", cmd_say, "/echo Text - /say" },
	{ "target", cmd_target, "/target [name] - target a group member, or the nearest foe (of that name)" },
	{ "targetenemy", cmd_targetenemy, "/targetenemy - target the nearest hostile foe" },
	{ "cleartarget", cmd_cleartarget, "/cleartarget - forget the target" },
	{ "wait", cmd_wait, "/wait Seconds - pause the macro" },
	{ "macro", cmd_macro, "/macro Name - run another macro and wait for it" },
	{ "page", cmd_page, "/page next|previous|N - turn the first action bar's page" },
	{ "changeactionbar", cmd_page, "/changeactionbar N - /page" },
	{ "action", cmd_action, "/action Name - do an input action (jump, rest, travel-map)" },
	{ "help", cmd_help, "/help - list the slash commands" }
};

static gint
builtin_index(const gchar *name)
{
	guint i;

	for (i = 0; name != NULL && i < G_N_ELEMENTS(builtins); i++) {
		if (strcmp(builtins[i].name, name) == 0)
			return (gint)i;
	}
	return -1;
}

static LineResult
cmd_help(
	LfMacroRunner  *self,
	MacroRun       *run,
	LrgScriptTask  *task,
	const gchar    *argument,
	GError        **error
){
	g_auto(GStrv) names = NULL;
	GString *text;
	guint i;

	(void)run;
	(void)task;
	(void)argument;
	(void)error;
	names = lf_macro_runner_list_commands(self);
	text = g_string_new("Slash commands:");
	for (i = 0; names[i] != NULL; i++)
		g_string_append_printf(text, " /%s", names[i]);
	post(self, text->str);
	g_string_free(text, TRUE);
	return LINE_NEXT;
}

/* ------------------------------------------------------------------ */
/* running lines                                                        */
/* ------------------------------------------------------------------ */

/*
 * start_script:
 * A /run line: Lua code becomes a coroutine task the run waits for
 * (*out_child), other runtimes run it to the end now (*out_child 0).
 */
static gboolean
start_script(
	LfMacroRunner  *self,
	const gchar    *runtime,
	const gchar    *macro_id,
	const gchar    *name,
	const gchar    *code,
	guint          *out_child,
	GError        **error
){
	g_autofree gchar *task_name = NULL;
	g_autofree gchar *chunk = NULL;
	LrgScripting *context;

	*out_child = 0;
	context = (LrgScripting *)lf_macro_runner_get_runtime(self, runtime, error);
	if (context == NULL)
		return FALSE;
	task_name = g_strdup_printf("%s%s", SCRIPT_PREFIX, macro_id != NULL ? macro_id : name);
	chunk = g_strdup_printf("=macro %s", name);
#ifdef LRG_HAS_LUAJIT
	if (LRG_IS_SCRIPTING_LUA(context)) {
		g_autoptr(LrgScriptTask) task = NULL;

		task = lrg_script_task_lua_new_from_string(LRG_SCRIPTING_LUA(context), chunk, code, error);
		if (task == NULL)
			return FALSE;
		lrg_script_task_set_name(task, task_name);
		lrg_script_task_set_owner(task, LF_MACRO_RUNNER_OWNER);
		*out_child = lrg_script_scheduler_add(self->scheduler, task);
		return TRUE;
	}
#endif
	/* G7: Python and PyGObject run /run code in a thread the scheduler hands one budget a
	 * frame at a time, so a loop is preempted like a Lua one */
	if (lf_macro_python_is_runtime(context)) {
		g_autoptr(LrgScriptTask) task = NULL;

		task = lf_macro_python_task_new(context, self->scheduler, (gint64)++self->python_serial,
		                                chunk, code, error);
		if (task == NULL)
			return FALSE;
		lrg_script_task_set_name(task, task_name);
		lrg_script_task_set_owner(task, LF_MACRO_RUNNER_OWNER);
		*out_child = lrg_script_scheduler_add(self->scheduler, task);
		return TRUE;
	}
	/* the other runtimes (Gjs, crispy C) cannot be suspended: once, to the end (lf.spawn()
	 * steps for loops) */
	{
		gint64 started;
		gint64 took;
		gboolean ok;

		started = g_get_monotonic_time();
		/* G7: the cooperative interrupt point: lf_macro_runner_should_yield() (the C API,
		 * lf.macro.should_yield() in JavaScript) turns TRUE once the frame's budget is
		 * spent, so a loop can end or hand its rest to an lf.spawn step task */
		if (self->foreign_depth++ == 0)
			self->foreign_deadline = started + MAX(lrg_script_scheduler_get_frame_budget_us(self->scheduler), 1);
		ok = lrg_scripting_load_string(context, chunk, code, error);
		if (--self->foreign_depth == 0)
			self->foreign_deadline = 0;
		took = g_get_monotonic_time() - started;
		if (took > lrg_script_scheduler_get_watchdog_us(self->scheduler))
			g_message("macro %s: its %s code held the frame %" G_GINT64_FORMAT " us", name, runtime, took);
		return ok;
	}
}

/* the command of a line: an override, a built-in, a registered one */
static LineResult
dispatch_line(
	LfMacroRunner  *self,
	const gchar    *command,
	const gchar    *argument,
	MacroRun       *run,
	LrgScriptTask  *task,
	GError        **error
){
	Command *registered;
	gint builtin;

	/* an override (lf_macro_runner_override_command()) comes first */
	registered = (Command *)g_hash_table_lookup(self->commands, command);
	if (registered != NULL && registered->overrides)
		return registered->func(self, command, argument, registered->user_data, error) ? LINE_NEXT
		                                                                              : LINE_FAIL;
	builtin = builtin_index(command);
	if (builtin >= 0)
		return builtins[builtin].func(self, run, task, argument, error);
	if (registered != NULL)
		return registered->func(self, command, argument, registered->user_data, error) ? LINE_NEXT
		                                                                              : LINE_FAIL;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "unknown command /%s", command);
	return LINE_FAIL;
}

/* one line of a run (run and task NULL: a typed line) */
static LineResult
run_line(
	LfMacroRunner   *self,
	LfMacroProgram  *program,
	guint            line,
	MacroRun        *run,
	LrgScriptTask   *task,
	const gchar     *runtime,
	const gchar     *macro_id,
	const gchar     *name,
	GError         **error
){
	const gchar *command;
	const gchar *argument;
	const gchar *unit;
	LfMacroState state;
	LineResult result;

	command = lf_macro_program_get_command(program, line);

	/* --- /run, /script --- */
	if (lf_macro_program_is_script(program, line)) {
		LfMacroState any;
		guint child;

		memset(&any, 0, sizeof(any));
		argument = lf_macro_program_select(program, line, &any);
		if (!start_script(self, runtime, macro_id, name, argument != NULL ? argument : "", &child, error))
			return LINE_FAIL;
		if (child == 0 || run == NULL || task == NULL)
			return LINE_NEXT;
		run->child = child;
		lrg_script_task_wait_condition(task, child_done, run, NULL, 0.0);
		return LINE_WAIT;
	}

	/* --- the alternative the conditions choose --- */
	lf_macro_runner_get_state(self, &state);
	argument = lf_macro_program_select_unit(program, line, &state, resolve_for_program, self, &unit);
	if (argument == NULL)
		return LINE_NEXT;
	/* M16: "/invite [@Brienne,nomember]": a named unit is the argument of
	 * a command given none */
	if (*argument == '\0' && unit != NULL && strcmp(unit, "target") != 0 &&
	    strcmp(unit, "player") != 0)
		argument = unit;

	/* tab targeting: the unit the conditions chose ("/cast [@focus] Heal") */
	self->line_unit = unit;
	result = dispatch_line(self, command, argument, run, task, error);
	self->line_unit = NULL;
	return result;
}

/* the step of a run's task: lines until a wait, the end, or a frame's worth */
static gboolean
run_step(
	LrgScriptTask  *task,
	gpointer        user_data,
	GError        **error
){
	MacroRun *run;
	guint count;
	guint n;

	run = (MacroRun *)user_data;
	/* the grace step of a cancelled run: its script goes with it */
	if (lrg_script_task_is_cancel_requested(task)) {
		if (run->child != 0)
			lrg_script_scheduler_cancel(run->runner->scheduler, run->child);
		return TRUE;
	}
	/* what this run waited for failed: so does the run */
	if (run->child != 0) {
		const gchar *message;

		message = (const gchar *)g_hash_table_lookup(run->runner->failed, GUINT_TO_POINTER(run->child));
		if (message != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", message);
			g_hash_table_remove(run->runner->failed, GUINT_TO_POINTER(run->child));
			run->child = 0;
			return FALSE;
		}
	}
	run->child = 0;
	count = lf_macro_program_get_line_count(run->program);
	for (n = 0; n < LF_MACRO_RUNNER_LINES_PER_FRAME; n++) {
		g_autoptr(GError) local = NULL;
		LineResult result;
		guint line;

		if (run->line >= count) {
			lrg_script_task_finish(task);
			return TRUE;
		}
		line = run->line++;
		result = run_line(run->runner, run->program, line, run, task, run->runtime, run->macro_id,
		                  run->name, &local);
		switch (result) {
		case LINE_WAIT:
			return TRUE;
		case LINE_STOP:
			lrg_script_task_finish(task);
			return TRUE;
		case LINE_FAIL:
			g_propagate_prefixed_error(error, g_steal_pointer(&local), "line %u: ",
			                           lf_macro_program_get_source_line(run->program, line));
			return FALSE;
		case LINE_NEXT:
		default:
			break;
		}
	}
	lrg_script_task_wait_frames(task, 1);
	return TRUE;
}

static gboolean
start_run(
	LfMacroRunner   *self,
	LfMacroProgram  *program,
	const gchar     *macro_id,
	const gchar     *name,
	const gchar     *runtime,
	guint            depth,
	guint           *out_id,
	GError         **error
){
	g_autoptr(LrgScriptTask) task = NULL;
	g_autofree gchar *task_name = NULL;
	const gchar *directive;
	MacroRun *run;

	/* the body's #runtime wins over the macro's own runtime */
	directive = lf_macro_program_get_directive(program, "runtime");
	if (directive != NULL && *directive != '\0')
		runtime = directive;
	if (runtime == NULL)
		runtime = LF_USER_MACRO_DEFAULT_RUNTIME;
	if (!lf_user_macro_runtime_is_known(runtime)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "unknown macro runtime '%s'", runtime);
		return FALSE;
	}

	run = g_new0(MacroRun, 1);
	run->runner = self;
	run->program = lf_macro_program_ref(program);
	run->macro_id = g_strdup(macro_id);
	run->name = g_strdup(name != NULL ? name : "macro");
	run->runtime = g_strdup(runtime);
	run->depth = depth;
	task = lrg_script_task_callback_new(run_step, run, macro_run_free);
	task_name = g_strdup_printf("%s%s", RUN_PREFIX, macro_id != NULL ? macro_id : run->name);
	lrg_script_task_set_name(task, task_name);
	lrg_script_task_set_owner(task, LF_MACRO_RUNNER_OWNER);
	/* the depth rides along for the finished hook (top-level runs only) */
	g_object_set_data(G_OBJECT(task), "lf-macro-depth", GUINT_TO_POINTER(depth + 1));
	g_object_set_data_full(G_OBJECT(task), "lf-macro-name", g_strdup(run->name), g_free);
	*out_id = lrg_script_scheduler_add(self->scheduler, task);
	return TRUE;
}

guint
lf_macro_runner_run(
	LfMacroRunner  *self,
	const gchar    *macro,
	GError        **error
){
	g_autoptr(LfMacroProgram) program = NULL;
	LfUserMacro *found;
	guint id;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), 0);

	found = lf_user_macro_book_get(self->book, macro);
	if (found == NULL)
		found = lf_user_macro_book_find(self->book, macro);
	if (found == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no macro '%s'", macro != NULL ? macro : "");
		return 0;
	}
	program = lf_macro_program_parse(lf_user_macro_get_body(found), error);
	if (program == NULL)
		return 0;
	if (!start_run(self, program, lf_user_macro_get_id(found), lf_user_macro_get_name(found),
	               lf_user_macro_get_runtime(found), 0, &id, error))
		return 0;
	return id;
}

guint
lf_macro_runner_run_text(
	LfMacroRunner  *self,
	const gchar    *name,
	const gchar    *body,
	const gchar    *runtime,
	GError        **error
){
	g_autoptr(LfMacroProgram) program = NULL;
	guint id;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), 0);
	g_return_val_if_fail(body != NULL, 0);

	program = lf_macro_program_parse(body, error);
	if (program == NULL)
		return 0;
	if (!start_run(self, program, NULL, name != NULL ? name : "text", runtime, 0, &id, error))
		return 0;
	return id;
}

gboolean
lf_macro_runner_execute(
	LfMacroRunner  *self,
	const gchar    *line,
	GError        **error
){
	g_autoptr(LfMacroProgram) program = NULL;
	g_autoptr(GError) local = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	g_return_val_if_fail(line != NULL, FALSE);

	program = lf_macro_program_parse(line, error);
	if (program == NULL)
		return FALSE;
	for (i = 0; i < lf_macro_program_get_line_count(program); i++) {
		if (run_line(self, program, i, NULL, NULL, lf_macro_program_get_directive(program, "runtime"),
		             NULL, "typed", &local) == LINE_FAIL) {
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* stopping                                                             */
/* ------------------------------------------------------------------ */

gboolean
lf_macro_runner_is_running(
	LfMacroRunner *self,
	const gchar   *macro
){
	g_autoptr(GPtrArray) tasks = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	tasks = lrg_script_scheduler_get_tasks(self->scheduler);
	for (i = 0; macro != NULL && i < tasks->len; i++) {
		LrgScriptTask *task;

		task = (LrgScriptTask *)g_ptr_array_index(tasks, i);
		if (!lrg_script_task_is_done(task) && g_strcmp0(task_macro_id(task), macro) == 0 &&
		    g_str_has_prefix(lrg_script_task_get_name(task), RUN_PREFIX))
			return TRUE;
	}
	return FALSE;
}

guint
lf_macro_runner_get_running_count(LfMacroRunner *self)
{
	g_autoptr(GPtrArray) tasks = NULL;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), 0);
	tasks = lrg_script_scheduler_get_tasks(self->scheduler);
	count = 0;
	for (i = 0; i < tasks->len; i++) {
		LrgScriptTask *task;

		task = (LrgScriptTask *)g_ptr_array_index(tasks, i);
		if (!lrg_script_task_is_done(task) && task_macro_id(task) != NULL)
			count++;
	}
	return count;
}

guint
lf_macro_runner_stop(
	LfMacroRunner *self,
	const gchar   *macro
){
	g_autoptr(GPtrArray) tasks = NULL;
	guint cancelled;
	guint i;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), 0);
	if (macro == NULL)
		return lrg_script_scheduler_cancel_owner(self->scheduler, LF_MACRO_RUNNER_OWNER);
	tasks = lrg_script_scheduler_get_tasks(self->scheduler);
	cancelled = 0;
	for (i = 0; i < tasks->len; i++) {
		LrgScriptTask *task;

		task = (LrgScriptTask *)g_ptr_array_index(tasks, i);
		if (!lrg_script_task_is_done(task) && g_strcmp0(task_macro_id(task), macro) == 0 &&
		    lrg_script_scheduler_cancel(self->scheduler, lrg_script_task_get_id(task)))
			cancelled++;
	}
	return cancelled;
}

guint
lf_macro_runner_cancel_on_input(
	LfMacroRunner *self,
	const gchar   *action
){
	static const gchar *const modifiers[] = { "run", "sneak", "slide", NULL };
	guint bar;
	guint index;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), 0);
	if (action == NULL || g_strv_contains(modifiers, action))
		return 0;
	/* a slot of a running macro toggles it itself */
	if (lf_action_bars_parse_action_name(action, &bar, &index) && self->session != NULL &&
	    lf_action_bars_get_for_session(self->session) != NULL) {
		LfActionSlotKind kind;
		const gchar *id;

		id = lf_action_bars_get_kind(lf_action_bars_get_for_session(self->session), bar, index, &kind);
		if (id != NULL && kind == LF_ACTION_SLOT_KIND_MACRO && lf_macro_runner_is_running(self, id))
			return 0;
	}
	return lf_macro_runner_stop(self, NULL);
}

void
lf_macro_runner_update(
	LfMacroRunner *self,
	gdouble        delta
){
	g_return_if_fail(LF_IS_MACRO_RUNNER(self));
	lrg_script_scheduler_update(self->scheduler, delta);
}

/* ------------------------------------------------------------------ */
/* registered commands                                                  */
/* ------------------------------------------------------------------ */

static gboolean
valid_command_name(const gchar *name)
{
	const gchar *p;

	if (name == NULL || *name == '\0' || strlen(name) > 32)
		return FALSE;
	for (p = name; *p != '\0'; p++) {
		if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_')
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_macro_runner_register_command(
	LfMacroRunner       *self,
	const gchar         *name,
	const gchar         *help,
	const gchar         *owner,
	LfSlashCommandFunc   func,
	gpointer             user_data,
	GDestroyNotify       destroy,
	GError             **error
){
	g_autofree gchar *lower = NULL;
	Command *command;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	g_return_val_if_fail(func != NULL, FALSE);

	if (name != NULL && name[0] == '/')
		name++;
	if (!valid_command_name(name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a slash command is 1 to 32 letters, digits, '-' or '_'");
		if (destroy != NULL && user_data != NULL)
			destroy(user_data);
		return FALSE;
	}
	lower = g_ascii_strdown(name, -1);
	if (builtin_index(lower) >= 0 || strcmp(lower, "run") == 0 || strcmp(lower, "script") == 0 ||
	    g_hash_table_contains(self->commands, lower)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "/%s exists already", lower);
		if (destroy != NULL && user_data != NULL)
			destroy(user_data);
		return FALSE;
	}
	command = g_new0(Command, 1);
	command->name = g_strdup(lower);
	command->help = g_strdup(help);
	command->owner = g_strdup(owner);
	command->func = func;
	command->user_data = user_data;
	command->destroy = destroy;
	g_hash_table_insert(self->commands, g_strdup(lower), command);
	return TRUE;
}

gboolean
lf_macro_runner_override_command(
	LfMacroRunner       *self,
	const gchar         *name,
	const gchar         *help,
	const gchar         *owner,
	LfSlashCommandFunc   func,
	gpointer             user_data,
	GDestroyNotify       destroy,
	GError             **error
){
	g_autofree gchar *lower = NULL;
	Command *command;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	g_return_val_if_fail(func != NULL, FALSE);

	if (name != NULL && name[0] == '/')
		name++;
	lower = name != NULL ? g_ascii_strdown(name, -1) : NULL;
	/* only a built-in may be overridden, and only once at a time */
	if (lower == NULL || builtin_index(lower) < 0 || g_hash_table_contains(self->commands, lower)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "/%s is not a built-in command free to override", lower != NULL ? lower : "");
		if (destroy != NULL && user_data != NULL)
			destroy(user_data);
		return FALSE;
	}
	command = g_new0(Command, 1);
	command->name = g_strdup(lower);
	command->help = g_strdup(help);
	command->owner = g_strdup(owner);
	command->func = func;
	command->user_data = user_data;
	command->destroy = destroy;
	command->overrides = TRUE;
	g_hash_table_insert(self->commands, g_strdup(lower), command);
	return TRUE;
}

gboolean
lf_macro_runner_unregister_command(
	LfMacroRunner *self,
	const gchar   *name
){
	g_autofree gchar *lower = NULL;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	if (name == NULL)
		return FALSE;
	lower = g_ascii_strdown(name[0] == '/' ? name + 1 : name, -1);
	return g_hash_table_remove(self->commands, lower);
}

guint
lf_macro_runner_unregister_owner(
	LfMacroRunner *self,
	const gchar   *owner
){
	GHashTableIter iter;
	gpointer value;
	guint removed;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	removed = 0;
	g_hash_table_iter_init(&iter, self->commands);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (g_strcmp0(((Command *)value)->owner, owner) == 0) {
			g_hash_table_iter_remove(&iter);
			removed++;
		}
	}
	lrg_script_scheduler_cancel_owner(self->scheduler, owner);
	return removed;
}

gboolean
lf_macro_runner_has_command(
	LfMacroRunner *self,
	const gchar   *name
){
	g_autofree gchar *lower = NULL;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	if (name == NULL)
		return FALSE;
	lower = g_ascii_strdown(name[0] == '/' ? name + 1 : name, -1);
	return builtin_index(lower) >= 0 || strcmp(lower, "run") == 0 || strcmp(lower, "script") == 0 ||
	       g_hash_table_contains(self->commands, lower);
}

gchar **
lf_macro_runner_list_commands(LfMacroRunner *self)
{
	GPtrArray *names;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), NULL);

	names = g_ptr_array_new();
	for (i = 0; i < G_N_ELEMENTS(builtins); i++)
		g_ptr_array_add(names, g_strdup(builtins[i].name));
	g_ptr_array_add(names, g_strdup("run"));
	g_ptr_array_add(names, g_strdup("script"));
	g_hash_table_iter_init(&iter, self->commands);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		/* an override's name is a built-in's, listed above */
		if (!((Command *)value)->overrides)
			g_ptr_array_add(names, g_strdup((const gchar *)key));
	}
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

/* ------------------------------------------------------------------ */
/* the account file                                                     */
/* ------------------------------------------------------------------ */

const gchar *
lf_macro_runner_get_account_path(LfMacroRunner *self)
{
	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), NULL);
	return self->account_path;
}

gboolean
lf_macro_runner_set_account_path(
	LfMacroRunner  *self,
	const gchar    *path,
	GError        **error
){
	gboolean ok;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	g_free(self->account_path);
	self->account_path = g_strdup(path);
	self->loading_account = TRUE;
	ok = lf_user_macro_book_load_file(self->book, path, error);
	self->loading_account = FALSE;
	return ok;
}

/* an account macro changed: write the file again */
static void
on_book_changed(
	LfUserMacroBook *book,
	const gchar     *id,
	gpointer         user_data
){
	g_autoptr(GError) error = NULL;
	LfMacroRunner *self;

	self = LF_MACRO_RUNNER(user_data);
	if (self->loading_account || self->account_path == NULL)
		return;
	/* character macros ("c<N>") live in the save; a scope-wide change
	 * (NULL) might be either and costs one small write */
	if (id != NULL && id[0] != 'a')
		return;
	if (!lf_user_macro_book_save_file(book, self->account_path, &error))
		g_warning("macros: the account macros could not be written: %s", error->message);
}

/* ------------------------------------------------------------------ */
/* the session                                                          */
/* ------------------------------------------------------------------ */

static void
apply_budgets(LfMacroRunner *self)
{
	gdouble frame_ms;
	gdouble watchdog_ms;
	gint instructions;

	g_object_get(self->config, "macros-frame-budget-ms", &frame_ms,
	             "macros-instruction-budget", &instructions,
	             "macros-watchdog-ms", &watchdog_ms, NULL);
	lrg_script_scheduler_set_frame_budget_us(self->scheduler, (gint64)(frame_ms * 1000.0));
	lrg_script_scheduler_set_instruction_budget(self->scheduler, (guint64)MAX(instructions, 1));
	lrg_script_scheduler_set_watchdog_us(self->scheduler, (gint64)(watchdog_ms * 1000.0));
}

static void
on_config_notify(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	if (g_str_has_prefix(pspec->name, "macros-"))
		apply_budgets(LF_MACRO_RUNNER(user_data));
}

/* a top-level run ended: macro-finished, and the reason of a failure */
static void
on_task_finished(
	LrgScriptScheduler *scheduler,
	LrgScriptTask      *task,
	gpointer            user_data
){
	g_autoptr(LfHookEvent) event = NULL;
	LfMacroRunner *self;
	const gchar *state;
	const GError *error;
	guint depth;

	(void)scheduler;
	self = LF_MACRO_RUNNER(user_data);
	if (task_macro_id(task) == NULL)
		return;
	error = lrg_script_task_get_error(task);
	depth = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(task), "lf-macro-depth"));
	if (lrg_script_task_get_state(task) == LRG_SCRIPT_TASK_STATE_FAILED && error != NULL) {
		/* a run or script waited for passes it on; the top run says it */
		if (depth != 1)
			g_hash_table_replace(self->failed, GUINT_TO_POINTER(lrg_script_task_get_id(task)),
			                     g_strdup(error->message));
		else {
			g_autofree gchar *note = NULL;

			note = g_strdup_printf("Macro %s: %s",
			                       (const gchar *)g_object_get_data(G_OBJECT(task), "lf-macro-name"),
			                       error->message);
			post(self, note);
		}
	}
	if (depth != 1 || self->hooks == NULL)
		return;
	state = lf_enum_to_nick(LRG_TYPE_SCRIPT_TASK_STATE, (gint)lrg_script_task_get_state(task));
	event = lf_hook_event_new(LF_HOOK_MACRO_FINISHED);
	lf_hook_event_set_string(event, "macro", task_macro_id(task));
	lf_hook_event_set_string(event, "name", (const gchar *)g_object_get_data(G_OBJECT(task), "lf-macro-name"));
	lf_hook_event_set_string(event, "state", state != NULL ? state : "finished");
	lf_hook_event_set_int(event, "task", (gint64)lrg_script_task_get_id(task));
	if (error != NULL)
		lf_hook_event_set_string(event, "error", error->message);
	lf_hook_bus_emit(self->hooks, event);
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_macro_runner_update(LF_MACRO_RUNNER(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

static gboolean
on_input_action(
	LfHookEvent *event,
	gpointer     user_data
){
	if (lf_hook_event_get_boolean(event, "pressed", FALSE))
		lf_macro_runner_cancel_on_input(LF_MACRO_RUNNER(user_data),
		                                lf_hook_event_get_string(event, "action"));
	return FALSE;
}

/* a new game or a load: running macros stop, a new game forgets the
 * character's macros */
static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMacroRunner *self;

	(void)event;
	self = LF_MACRO_RUNNER(user_data);
	lf_macro_runner_stop(self, NULL);
	lf_macro_runner_set_target(self, NULL);
	lf_user_macro_book_clear(self->book, LF_USER_MACRO_SCOPE_CHARACTER);
	return FALSE;
}

/* after every section; a save without "macros" has a character without any */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMacroRunner *self;

	(void)event;
	self = LF_MACRO_RUNNER(user_data);
	lf_macro_runner_stop(self, NULL);
	lf_macro_runner_set_target(self, NULL);
	if (!self->macros_loaded)
		lf_user_macro_book_clear(self->book, LF_USER_MACRO_SCOPE_CHARACTER);
	self->macros_loaded = FALSE;
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_user_macro_book_save_state(LF_MACRO_RUNNER(user_data)->book, LF_USER_MACRO_SCOPE_CHARACTER);
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	LF_MACRO_RUNNER(user_data)->macros_loaded = TRUE;
	/* a broken section costs the macros, never the character */
	if (!lf_user_macro_book_restore_state(LF_MACRO_RUNNER(user_data)->book, LF_USER_MACRO_SCOPE_CHARACTER,
	                                      state, &local))
		g_message("macros: save section skipped: %s", local->message);
	return TRUE;
}

static void
lf_macro_runner_dispose(GObject *object)
{
	LfMacroRunner *self;

	self = LF_MACRO_RUNNER(object);
	if (self->hooks != NULL) {
		guint i;

		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
		g_array_set_size(self->hook_ids, 0);
		/* handlers macro code connected go with the runtimes */
		lf_hook_bus_disconnect_owner(self->hooks, LF_MACRO_RUNNER_OWNER);
	}
	if (self->config_id != 0 && self->config != NULL) {
		g_signal_handler_disconnect(self->config, self->config_id);
		self->config_id = 0;
	}
	if (self->scheduler != NULL)
		lrg_script_scheduler_drop_all(self->scheduler);
	g_clear_pointer(&self->runtimes, g_hash_table_unref);
	g_clear_pointer(&self->commands, g_hash_table_unref);
	g_clear_object(&self->scheduler);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	lf_macro_runner_set_units(self, NULL, NULL, NULL, NULL);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_macro_runner_parent_class)->dispose(object);
}

static void
lf_macro_runner_finalize(GObject *object)
{
	LfMacroRunner *self;

	self = LF_MACRO_RUNNER(object);
	g_clear_object(&self->book);
	g_weak_ref_clear(&self->target);
	g_free(self->account_path);
	g_array_unref(self->hook_ids);
	g_hash_table_unref(self->failed);
	G_OBJECT_CLASS(lf_macro_runner_parent_class)->finalize(object);
}

static void
lf_macro_runner_class_init(LfMacroRunnerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_macro_runner_dispose;
	object_class->finalize = lf_macro_runner_finalize;

	/* LfMacroRunner::target-changed (documented in lf-macro-runner.h) */
	signals[SIGNAL_TARGET_CHANGED] = g_signal_new("target-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_ENTITY);
}

static void
lf_macro_runner_init(LfMacroRunner *self)
{
	self->scheduler = lrg_script_scheduler_new();
	self->book = lf_user_macro_book_new();
	self->runtimes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->commands = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, command_free);
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->failed = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	g_weak_ref_init(&self->target, NULL);
	g_signal_connect(self->scheduler, "task-finished", G_CALLBACK(on_task_finished), self);
	g_signal_connect(self->book, "changed", G_CALLBACK(on_book_changed), self);
}

static void
connect_hook(
	LfMacroRunner *self,
	LfHookPoint    point,
	LfHookFunc     func,
	gint           priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, "macro-runner", func, self, NULL, priority);
	g_array_append_val(self->hook_ids, id);
}

LfMacroRunner *
lf_macro_runner_attach(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LfMacroRunner *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_macro_runner_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfMacroRunner *)g_object_new(LF_TYPE_MACRO_RUNNER, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	g_object_set_data_full(G_OBJECT(session), RUNNER_DATA_KEY, self, g_object_unref);
	apply_budgets(self);
	self->config_id = g_signal_connect(self->config, "notify", G_CALLBACK(on_config_notify), self);

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_PRE_UPDATE, on_pre_update, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_INPUT_ACTION, on_input_action, LF_HOOK_PRIORITY_EARLY);
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -95);
		connect_hook(self, LF_HOOK_LOAD, on_load, LF_HOOK_PRIORITY_EARLY);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, MACROS_SECTION, LF_SAVE_VERSION_MACROS, section_save,
		                              section_load, g_object_ref(self), g_object_unref);

	/* the account's macros: the active profile's file (U8.6) */
	path = lf_profile_build_config_path(lf_profile_get_active(), LF_USER_MACRO_FILE_NAME);
	if (!lf_macro_runner_set_account_path(self, path, &error))
		g_message("macros: %s", error->message);
	return self;
}

LfMacroRunner *
lf_macro_runner_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfMacroRunner *)g_object_get_data(G_OBJECT(session), RUNNER_DATA_KEY);
}

LfSession *
lf_macro_runner_get_session(LfMacroRunner *self)
{
	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), NULL);
	return self->session;
}

gpointer
lf_macro_runner_get_scheduler(LfMacroRunner *self)
{
	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), NULL);
	return self->scheduler;
}

LfUserMacroBook *
lf_macro_runner_get_book(LfMacroRunner *self)
{
	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), NULL);
	return self->book;
}

gboolean
lf_macro_runner_should_yield(LfMacroRunner *self)
{
	g_return_val_if_fail(LF_IS_MACRO_RUNNER(self), FALSE);

	/* no code running at once: nothing to give back */
	if (self->foreign_depth == 0 || self->foreign_deadline == 0)
		return FALSE;
	return g_get_monotonic_time() >= self->foreign_deadline;
}
