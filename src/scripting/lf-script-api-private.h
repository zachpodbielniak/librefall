/*
 * lf-script-api-private.h - internals shared by the lf.* script API modules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 *
 * The script API is split into area modules, one file each:
 *
 *   lf-script-api.c          the LfScriptApi object, script hook dispatch,
 *                            backend detection, preludes, shared helpers
 *   lf-script-api-<area>.c   host functions of one area, exported as a
 *                            NULL-terminated LfHostFunction table named
 *                            lf_script_api_<area>_functions
 *
 * Adding an area (M2: player, world, test; M3: entity, items, save, ui;
 * M4: chargen, progression, music, lighting, frontend; M5: magic; the
 * lanes applied by the M6 contract: travel, weather, automap, quest; M6:
 * npc, talk, society, economy, crime; the lanes applied by the M7
 * contract: special, nav; M7: mainquest; M8: guidance, task, actionbar,
 * macro, slash, camera, hud, character, achievements) means
 * one new file and one X(<area>) line in LF_SCRIPT_API_MODULES below;
 * nothing else changes.  Registration and the `lf` namespace prelude
 * follow the order of the list, then the order of each table.
 *
 * Namespacing inside `lf`: a flat name "lf_player_position" becomes
 * `lf.player_position` in every prelude.  For the areas listed in
 * LF_SCRIPT_API_NESTED_AREAS, build_prelude() (lf-script-api.c) also
 * binds nested tables (`lf.player.position`, `lf.test.quit`) from the
 * same tables, splitting the member at the area name; the flat names
 * stay registered for crispy C and native modules.
 */

#ifndef LF_SCRIPT_API_PRIVATE_H
#define LF_SCRIPT_API_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/*
 * The module table.  Keep "core", "event" and "game" first and in this
 * order: their registration order is part of the M1 behaviour.
 */
#define LF_SCRIPT_API_MODULES(X) \
	X(core) \
	X(event) \
	X(game) \
	X(player) \
	X(world) \
	X(test) \
	X(entity) \
	X(items) \
	X(save) \
	X(ui) \
	X(chargen) \
	X(progression) \
	X(music) \
	X(lighting) \
	X(frontend) \
	X(magic) \
	X(travel) \
	X(weather) \
	X(automap) \
	X(quest) \
	X(npc) \
	X(talk) \
	X(society) \
	X(economy) \
	X(crime) \
	X(special) \
	X(nav) \
	X(mainquest) \
	X(guidance) \
	X(task) \
	X(actionbar) \
	X(macro) \
	X(slash) \
	X(camera) \
	X(hud) \
	X(character) \
	X(achievements) \
	X(agent) \
	X(mod) \
	X(console) \
	X(look) \
	X(explore) \
	X(models) \
	X(worlddata) \
	X(l10n) \
	X(map) \
	X(roads) \
	X(steeds) \
	X(parkour) \
	X(gear) \
	X(foes) \
	X(rules) \
	X(combat) \
	X(revenants) \
	X(watch) \
	X(delves) \
	X(professions) \
	X(fish) \
	X(worldquests) \
	X(hunts) \
	X(gates) \
	X(bosses) \
	X(estate) \
	X(business) \
	X(invest) \
	X(living) \
	X(survival) \
	X(law) \
	X(activities) \
	X(morrowind) \
	X(fx) \
	X(a11y) \
	X(sea) \
	X(naval) \
	X(captain) \
	X(online) \
	X(party) \
	X(multibox) \
	X(server) \
	X(bots) \
	X(market) \
	X(crafting) \
	X(realty) \
	X(finder) \
	X(pvp) \
	X(bigcontent) \
	X(transmog) \
	X(tooltip) \
	X(lootfilter) \
	X(photo) \
	X(spirit) \
	X(target) \
	X(overhauls) \
	X(brain)

/*
 * Areas whose functions also form a nested namespace: every flat name
 * "lf_<area>_<member>" of these areas is bound as lf.<area>.<member>
 * (and still as lf.<area>_<member>).  core, event and game keep their
 * M1 flat-only layout.
 */
#define LF_SCRIPT_API_NESTED_AREAS { "player", "world", "test", "entity", "items", "save", "ui", \
                                     "chargen", "progression", "music", "lighting", "frontend", \
                                     "magic", "travel", "weather", "automap", "quest", "npc", \
                                     "talk", "society", "economy", "crime", "special", "nav", \
                                     "mainquest", "guidance", "actionbar", "macro", "slash", "camera", \
                                     "hud", "character", "achievements", "agent", "mod", "console", "look", \
                                     "explore", "models", "worlddata", "l10n", "map", "roads", "steeds", "parkour", "gear", "foes", "rules", "combat", "revenants", "watch", "delves", "professions", "fish", "worldquests", "hunts", "gates", "bosses", "estate", "business", "invest", "living", "survival", "law", "activities", "morrowind", "fx", "a11y", "sea", "naval", "captain", "online", "party", "multibox", "server", "bots", "market", "crafting", "realty", "finder", "pvp", "bigcontent", "transmog", "tooltip", "lootfilter", "photo", "spirit", "target", "overhauls", "brain", NULL }

/* how events are handed to script functions; see lf-script-api.c */
typedef enum {
	LF_SCRIPT_FLAVOR_SCALAR,
	LF_SCRIPT_FLAVOR_SCRIPTABLE,
	LF_SCRIPT_FLAVOR_NATIVE
} LfScriptFlavor;

/* which `lf` namespace prelude a backend understands */
typedef enum {
	LF_SCRIPT_PRELUDE_NONE,
	LF_SCRIPT_PRELUDE_LUA,
	LF_SCRIPT_PRELUDE_PYTHON,
	LF_SCRIPT_PRELUDE_JS
} LfScriptPrelude;

struct _LfScriptApi {
	GObject          parent_instance;

	LfHookBus       *hooks;          /* owned */
	LfConfig        *config;         /* owned */
	gchar           *owner;
	LrgScripting    *scripting;      /* weak pointer: the context owns us */
	LfScriptFlavor   flavor;
	LfHookEvent     *last_location;  /* last location/dungeon-enter (owned) */
	LfGame          *game;           /* weak pointer, from world-ready */
	LfSession       *session;        /* weak pointer, from world-ready or the host */
	GHashTable      *handler_ids;    /* ids lf.on() returned; lf.off() scope */
	gboolean         installed;

	/* lf.player: the movement intent this script latched */
	LfMotorInput     input;
	gboolean         walking;        /* lf.player.walk_to() in progress */
	gfloat           walk_target[2]; /* engine X, Z */
	gfloat           walk_tolerance;
	gboolean         jump_pending;   /* lf.player.jump() not yet handed to a tick */
	guint            walk_handler;   /* input_tick() pre-update handler, 0 before first use */
	gboolean         flying;         /* lf.player.fly_to() in progress */
	gfloat          *fly_points;     /* its route, 3 floats a waypoint (owned) */
	guint            fly_count;      /* waypoints */
	guint            fly_index;      /* the waypoint flown to now */
	gfloat           fly_tolerance;  /* the last waypoint's */

	/* lf.test: watched hooks */
	GHashTable      *watch_counts;   /* hook nick -> GUINT_TO_POINTER(count) */
	GString         *watch_log;      /* nicks in firing order, comma separated */
	guint            assert_failures;

	/* lf.test quest helpers (M7, lf-script-api-test-quest.c): what the
	 * quests did since the first helper call or lf.test.quest_watch() */
	LfQuestRecorder *quest_recorder; /* owned, nullable */

	/* lf.save.register_section() names (U8.1; owned, nullable) */
	GPtrArray       *save_sections;
	/* G7: options set with lf.config_set_scoped() -> their value before (text); put back when the script goes */
	GHashTable      *scoped_config;

	/* lf.mod.*: the mod host's settings (U8.7; owned, nullable) */
	LfModSettings   *mod_settings;
	gulong           autoplay_handler; /* LfAgent::control-released, lf.player.play_itself() */
	LfAgent         *autoplay_agent;   /* weak pointer while connected */
};

/* one host function: flat name ("lf_" + namespace member) and callback */
typedef struct {
	const gchar           *name;
	LrgScriptingCFunction  func;
} LfHostFunction;

/* every module exports its NULL-terminated table */
#define LF_SCRIPT_API_DECLARE_MODULE(area) \
	G_GNUC_INTERNAL extern const LfHostFunction lf_script_api_##area##_functions[];

LF_SCRIPT_API_MODULES(LF_SCRIPT_API_DECLARE_MODULE)

/*
 * The certification helpers of lf.test (M7 contract; U7.2 owns
 * lf-script-api-test-quest.c): host functions listed in the test
 * module's table (lf-script-api-test.c) so they nest as lf.test.*.
 */
#define LF_SCRIPT_API_DECLARE_HOST(fn) \
	G_GNUC_INTERNAL gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                            GValue *return_value, gpointer user_data, GError **error);

LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_watch)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_log)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_message_seen)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_task_seen)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_ended)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_goto)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_meet)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_defeat)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_take)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_quest_describe)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_cinematics)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_give_gold)

/* M7 polish: keys through the game's input (lf-script-api-test-input.c) */
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_press_key)
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_keys_held)
/* M21 (U21.1): a made-up pad (lf-script-api-test-input.c) */
LF_SCRIPT_API_DECLARE_HOST(lf_script_test_controller)

/*
 * lets lf.mod.* read and change mod settings (U8.7): the mod host hands
 * its store to every script it loads
 */
G_GNUC_INTERNAL void
lf_script_api_set_mod_settings(
	LfScriptApi   *self,
	LfModSettings *settings
);

/*
 * lets lf.worlddata.* register overrides before the session exists (M9
 * U9.5): the mod host hands its VFS's registry to every script it loads
 * (lf-script-api-worlddata.c; NULL forgets it)
 */
G_GNUC_INTERNAL void
lf_script_api_set_world_data(
	LfScriptApi *self,
	LfWorldData *world_data
);

/* lf.player.play_itself() bookkeeping: drops the agent connection (U8.7) */
G_GNUC_INTERNAL void
lf_script_api_forget_autoplay(LfScriptApi *self);

/* U8.7: the rest of lf.player (lf-script-api-player-actions.c) */
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_run)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_walk)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_turn)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_rise)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_face_entity)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_attack_at)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_cast)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_use_item)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_equip)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_unequip)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_loot)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_talk)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_topics)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_ask)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_buy)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_sell)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_rest)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_travel)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_answer)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_message)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_play_itself_task)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_autoplay)
LF_SCRIPT_API_DECLARE_HOST(lf_script_player_stop_playing)

/* hands the latched lf.player input over now and before every tick (U8.7) */
G_GNUC_INTERNAL void
lf_script_api_player_latch(LfScriptApi *self);

/* drops the script's save sections (lf-script-api-save.c, U8.1) */
G_GNUC_INTERNAL void
lf_script_api_save_forget(LfScriptApi *self);

/* the API's quest recorder, created on first use (lf-script-api-test-quest.c) */
G_GNUC_INTERNAL LfQuestRecorder *
lf_script_api_quest_recorder(LfScriptApi *self);

/* --- GValue helpers --- */

/* the string in @value, or NULL when it holds anything else */
G_GNUC_INTERNAL const gchar *
lf_script_value_get_string(const GValue *value);

/* reads any integer-like or floating value as gint64 */
G_GNUC_INTERNAL gboolean
lf_script_value_get_int64(
	const GValue *value,
	gint64       *out
);

/* Lua/Python/JavaScript common truthiness */
G_GNUC_INTERNAL gboolean
lf_script_value_is_truthy(const GValue *value);

/* a scalar spelled as YAML would, or NULL for non-scalars */
G_GNUC_INTERNAL gchar *
lf_script_value_to_text(const GValue *value);

/* --- argument helpers --- */

/* checks the argument count of a host function or method */
G_GNUC_INTERNAL gboolean
lf_script_check_arity(
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
);

/* fetches a required string argument */
G_GNUC_INTERNAL const gchar *
lf_script_require_string(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
);

/* reads a numeric argument as a double */
G_GNUC_INTERNAL gboolean
lf_script_require_number(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gdouble       *out,
	GError       **error
);

/* reads arguments [first, first + 3) as an engine position */
G_GNUC_INTERNAL gboolean
lf_script_require_position(
	const gchar   *name,
	const GValue  *args,
	guint          first,
	gfloat        *position,
	GError       **error
);

/* --- event helpers --- */

/* copies field @key of @event into the uninitialized @out (unset if absent) */
G_GNUC_INTERNAL void
lf_script_field_get(
	LfHookEvent *event,
	const gchar *key,
	GValue      *out
);

/* stores a script value as an event field; nil removes it */
G_GNUC_INTERNAL gboolean
lf_script_field_set(
	LfHookEvent   *event,
	const gchar   *key,
	const GValue  *value,
	GError       **error
);

/* "a,b,c" from the sorted field names */
G_GNUC_INTERNAL gchar *
lf_script_fields_join(LfHookEvent *event);

/* casts @text ("allow", "deny", "no-opinion") as the handler's vote */
G_GNUC_INTERNAL gboolean
lf_script_vote_nick(
	LfHookEvent  *event,
	const gchar  *text,
	GError      **error
);

/* the event of the running script handler, or an error outside handlers */
G_GNUC_INTERNAL LfHookEvent *
lf_script_require_current_event(
	const gchar  *name,
	GError      **error
);

/* --- API state --- */

/*
 * the running game (learnt from world-ready), or LF_ERROR_UNSUPPORTED
 * before it
 */
G_GNUC_INTERNAL LfGame *
lf_script_api_require_game(
	LfScriptApi  *self,
	const gchar  *name,
	GError      **error
);

/*
 * the running session (learnt from world-ready's "session" field or
 * given by the mod host), or LF_ERROR_UNSUPPORTED without one
 */
G_GNUC_INTERNAL LfSession *
lf_script_api_require_session(
	LfScriptApi  *self,
	const gchar  *name,
	GError      **error
);

/*
 * the session's world, or LF_ERROR_UNSUPPORTED without a session or
 * before the session has a world
 */
G_GNUC_INTERNAL LfWorld *
lf_script_api_require_world(
	LfScriptApi  *self,
	const gchar  *name,
	GError      **error
);

/*
 * lets the API act on @session (weak pointer; NULL forgets it).  Used by
 * the mod host for scripts loaded while world-ready is being emitted,
 * whose own world-ready tracker cannot see that emission any more.
 */
G_GNUC_INTERNAL void
lf_script_api_set_session(
	LfScriptApi *self,
	LfSession   *session
);

/*
 * lets the API act on @game (weak pointer; NULL forgets it): lf.ui and
 * lf.test.screenshot need the window.  The mod host hands it over for
 * scripts loaded during world-ready, like the session.
 */
G_GNUC_INTERNAL void
lf_script_api_set_game(
	LfScriptApi *self,
	LfGame      *game
);

/* --- return helpers (initialize the uninitialized @out) --- */

G_GNUC_INTERNAL void
lf_script_return_boolean(
	GValue   *out,
	gboolean  value
);

G_GNUC_INTERNAL void
lf_script_return_double(
	GValue  *out,
	gdouble  value
);

G_GNUC_INTERNAL void
lf_script_return_int(
	GValue *out,
	gint64  value
);

/* copies @value; NULL leaves @out unset (nil) */
G_GNUC_INTERNAL void
lf_script_return_string(
	GValue      *out,
	const gchar *value
);

/* a load id as a decimal string (64-bit ids do not fit script numbers) */
G_GNUC_INTERNAL void
lf_script_return_load_id(
	GValue  *out,
	guint64  load_id
);

/*
 * reads a load id argument: a decimal string (the bridge form) or a
 * non-negative integer
 */
G_GNUC_INTERNAL gboolean
lf_script_require_load_id(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint64       *out,
	GError       **error
);

/* reads an optional enum nick argument; absent or nil gives @fallback */
G_GNUC_INTERNAL gboolean
lf_script_optional_nick(
	const gchar   *name,
	GType          enum_type,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint           fallback,
	gint          *out,
	GError       **error
);

/* --- scene objects of the active space (lf-script-api-world.c) --- */

/* one object of the active space and the engine origin of its scene */
typedef struct {
	LfSceneObject *object;     /* borrowed from its scene */
	gfloat         origin[3];  /* add to scene positions for engine space */
} LfScriptObjectRef;

/*
 * the objects of the active space in a stable order, optionally only of
 * @kind (-1 for every kind): the dungeon or interior scene, or outside
 * the loaded pixel scenes of the 3x3 map pixels around the player (row
 * by row, north-west first).  Returns a GArray of LfScriptObjectRef.
 */
G_GNUC_INTERNAL GArray *
lf_script_world_collect_objects(
	LfWorld *world,
	gint     kind
);

/* finds @load_id among the active space's objects; FALSE when absent */
G_GNUC_INTERNAL gboolean
lf_script_world_find_object(
	LfWorld           *world,
	guint64            load_id,
	LfScriptObjectRef *out
);

/*
 * the engine-space point the player aims at: the centre of the object's
 * local bounds through its transform, or its position without bounds
 */
G_GNUC_INTERNAL void
lf_script_object_center(
	const LfScriptObjectRef *ref,
	gfloat                  *out
);

/* the object's position (transform translation) in engine space */
G_GNUC_INTERNAL void
lf_script_object_position(
	const LfScriptObjectRef *ref,
	gfloat                  *out
);

/* the outcome of an activation as the nick scripts see */
G_GNUC_INTERNAL void
lf_script_return_outcome(
	GValue                   *out,
	const LfActivationResult *result
);

/*
 * connects script function @function to the hook named @hook_name,
 * owned by the API's owner and remembered for lf.off(); returns the
 * handler id or 0 with @error set
 */
G_GNUC_INTERNAL guint
lf_script_api_connect_script_handler(
	LfScriptApi  *self,
	const gchar  *hook_name,
	const gchar  *function,
	gint          priority,
	GError      **error
);

G_END_DECLS

#endif /* LF_SCRIPT_API_PRIVATE_H */
