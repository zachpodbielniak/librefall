/*
 * lf-script-api-test.c - lf.test.*: assertions, hook counters, quitting
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M2, U2.8), bound as the nested
 * table lf.test and as the flat names lf_test_*.  It is what scripted
 * play-throughs (the Lua files in tests/play, `librefall --script`) use to check
 * the game and to end the run:
 *
 *   quit(code)              the session stops after this tick, exit code
 *   assert(cond, message)   a failure logs "ASSERT FAILED", requests quit
 *                           status 1 and raises a script error
 *   assert_eq(a, b, msg)    as assert, comparing strings or numbers
 *   fail(message)           an unconditional failed assert
 *   ticks(), frame()        simulation ticks so far
 *   time()                  simulated seconds so far
 *   watch(hook)             start counting a hook (expect_hook is an alias)
 *   count(hook)             how often a watched hook fired since watch()
 *   log()                   watched hooks in firing order, comma separated
 *   screenshot(path)        windowed runs: the next drawn frame as a PNG
 *   screenshot_done()       the capture was written (raises when it failed)
 *   camera_clearance([max]) room around the camera's eye (M7 acceptance:
 *                           lf_camera_rig_get_clearance(), windowed runs)
 *
 * M7 contract: the certification helpers (lf-script-api-test-quest.c,
 * U7.2; docs/testing/certification.org):
 *
 *   quest_watch()                   start recording what the quests do
 *   quest_log()                     the recorder's lines, "\n" separated
 *   quest_message_seen(quest, id)   a quest (nil: any) showed message id
 *   quest_task_seen(quest, task)    a task was set
 *   quest_ended(quest)              nil while running, else its success
 *   quest_goto(uid, place)          the player goes to a quest place
 *   quest_meet(uid, person)         ... stands before a person and clicks
 *   quest_defeat(uid, foe)          ... kills a quest foe
 *   quest_take(uid, item)           ... takes a quest item
 *   quest_describe(uid)             a run's tasks, timers and bindings
 *   cinematics()                    videos played, comma separated
 *   give_gold(amount)               a certification's purse grows
 *   set_skill(skill, value)         a play script's character trained (M10)
 *
 * M7 polish (lf-script-api-test-input.c): press_key(name[, frames]),
 * keys_held() - keys through the game's input, windowed runs only.
 * controller(family) - a made-up pad of a family (M21), windowed runs only.
 *
 * There are no coroutines and no waits: a script registers
 * lf.on("post-update", fn) and advances its own state machine one tick at
 * a time, which every backend (Lua, Python, Gjs, crispy C) supports.
 * Script errors inside hook handlers never stop the game, so a failed
 * assert requests the quit itself before it raises.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* lf.test.quit([code]): ends the run with @code (default 0) */
static gboolean
host_test_quit(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfSession *session;
	gint64 code;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.test.quit", n_args, 0, 1, error))
		return FALSE;
	code = 0;
	if (n_args == 1 && !lf_script_value_get_int64(&args[0], &code)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.test.quit: argument 1 (exit code) must be a number");
		return FALSE;
	}
	if (code < 0 || code > 255) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.test.quit: exit code %" G_GINT64_FORMAT " is outside 0..255", code);
		return FALSE;
	}
	session = lf_script_api_require_session(self, "lf.test.quit", error);
	if (session == NULL)
		return FALSE;

	g_message("[%s] quit %" G_GINT64_FORMAT " at tick %" G_GUINT64_FORMAT,
	          self->owner, code, lf_session_get_tick_count(session));
	lf_session_request_quit(session, (gint)code);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/*
 * fail_assert:
 * The common failure path: one log line with the tick, a quit with
 * status 1 when there is a session (the first quit request wins, so the
 * first failure decides), and the error the script sees raised.
 */
static gboolean
fail_assert(
	LfScriptApi  *self,
	const gchar  *message,
	GError      **error
){
	self->assert_failures++;
	if (self->session != NULL) {
		g_message("[%s] ASSERT FAILED at tick %" G_GUINT64_FORMAT ": %s", self->owner,
		          lf_session_get_tick_count(self->session), message);
		lf_session_request_quit(self->session, 1);
	} else {
		g_message("[%s] ASSERT FAILED: %s", self->owner, message);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "ASSERT FAILED: %s", message);
	return FALSE;
}

/* the optional message argument at @index, or @fallback */
static const gchar *
message_arg(
	const GValue *args,
	guint         n_args,
	guint         index,
	const gchar  *fallback
){
	const gchar *text;

	if (index >= n_args)
		return fallback;
	text = lf_script_value_get_string(&args[index]);
	return text != NULL ? text : fallback;
}

/* lf.test.assert(cond[, message]) -> true, or a raised failure */
static gboolean
host_test_assert(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.test.assert", n_args, 1, 2, error))
		return FALSE;
	if (!lf_script_value_is_truthy(&args[0]))
		return fail_assert(self, message_arg(args, n_args, 1, "assertion"), error);

	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.test.fail(message): an assert that always fails */
static gboolean
host_test_fail(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)return_value;
	if (!lf_script_check_arity("lf.test.fail", n_args, 0, 1, error))
		return FALSE;
	return fail_assert(LF_SCRIPT_API(user_data), message_arg(args, n_args, 0, "failed"), error);
}

/* TRUE when @value is nil (unset, or a NULL pointer from the bridge) */
static gboolean
value_is_nil(const GValue *value)
{
	return !G_IS_VALUE(value) ||
	       (G_VALUE_HOLDS_POINTER(value) && g_value_get_pointer(value) == NULL);
}

/*
 * values_equal:
 * Script equality across bridges: numbers compare by value whatever
 * their GType (Lua passes doubles, crispy C may pass int64), strings by
 * content, booleans by value, nil equals only nil.
 */
static gboolean
values_equal(
	const GValue *a,
	const GValue *b
){
	gdouble x;
	gdouble y;

	if (value_is_nil(a) || value_is_nil(b))
		return value_is_nil(a) && value_is_nil(b);
	if (G_VALUE_HOLDS_STRING(a) || G_VALUE_HOLDS_STRING(b)) {
		return G_VALUE_HOLDS_STRING(a) && G_VALUE_HOLDS_STRING(b) &&
		       g_strcmp0(g_value_get_string(a), g_value_get_string(b)) == 0;
	}
	if (G_VALUE_HOLDS_BOOLEAN(a) || G_VALUE_HOLDS_BOOLEAN(b)) {
		return G_VALUE_HOLDS_BOOLEAN(a) && G_VALUE_HOLDS_BOOLEAN(b) &&
		       !g_value_get_boolean(a) == !g_value_get_boolean(b);
	}
	if (lf_script_require_number("lf.test.assert_eq", a, 0, &x, NULL) &&
	    lf_script_require_number("lf.test.assert_eq", b, 0, &y, NULL))
		return x == y;
	return FALSE;
}

/* lf.test.assert_eq(a, b[, message]) -> true, or a raised failure */
static gboolean
host_test_assert_eq(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	g_autofree gchar *left = NULL;
	g_autofree gchar *right = NULL;
	g_autofree gchar *message = NULL;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.test.assert_eq", n_args, 2, 3, error))
		return FALSE;
	if (values_equal(&args[0], &args[1])) {
		lf_script_return_boolean(return_value, TRUE);
		return TRUE;
	}

	/* the failure names both values so logs explain themselves */
	left = lf_script_value_to_text(&args[0]);
	right = lf_script_value_to_text(&args[1]);
	message = g_strdup_printf("%s (got %s, expected %s)",
	                          message_arg(args, n_args, 2, "values differ"),
	                          left != NULL ? left : "nil", right != NULL ? right : "nil");
	return fail_assert(self, message, error);
}

/* lf.test.ticks() / lf.test.frame() -> simulation ticks so far */
static gboolean
host_test_ticks(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.test.ticks", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.test.ticks", error);
	if (session == NULL)
		return FALSE;

	lf_script_return_int(return_value, (gint64)lf_session_get_tick_count(session));
	return TRUE;
}

/* lf.test.time() -> simulated seconds so far */
static gboolean
host_test_time(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.test.time", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.test.time", error);
	if (session == NULL)
		return FALSE;

	lf_script_return_double(return_value, lf_session_get_time(session));
	return TRUE;
}

/*
 * count_watched:
 * The counting handler of lf.test.watch(): earliest priority, never
 * consumes, so it sees every emission without changing any outcome.
 */
static gboolean
count_watched(
	LfHookEvent *event,
	gpointer     user_data
){
	LfScriptApi *self;
	const gchar *nick;
	gpointer count;

	self = LF_SCRIPT_API(user_data);
	nick = lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)lf_hook_event_get_point(event));
	if (nick == NULL)
		return FALSE;
	count = g_hash_table_lookup(self->watch_counts, nick);
	g_hash_table_replace(self->watch_counts, g_strdup(nick),
	                     GUINT_TO_POINTER(GPOINTER_TO_UINT(count) + 1));
	if (self->watch_log->len > 0)
		g_string_append_c(self->watch_log, ',');
	g_string_append(self->watch_log, nick);
	return FALSE;
}

/* lf.test.watch(hook) / lf.test.expect_hook(hook) -> true; idempotent */
static gboolean
host_test_watch(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *nick;
	gint point;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.test.watch", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.test.watch", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_HOOK_POINT, nick, &point)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.test.watch: unknown hook '%s'", nick);
		return FALSE;
	}

	/* the handler belongs to the script's owner: unloading removes it */
	if (!g_hash_table_contains(self->watch_counts, nick)) {
		g_hash_table_insert(self->watch_counts, g_strdup(nick), GUINT_TO_POINTER(0));
		lf_hook_bus_connect_full(self->hooks, (LfHookPoint)point, self->owner,
		                         count_watched, g_object_ref(self), g_object_unref, G_MININT);
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.test.count(hook) -> emissions since watch(hook); 0 when not watched */
static gboolean
host_test_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *nick;
	gint point;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.test.count", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.test.count", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_HOOK_POINT, nick, &point)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.test.count: unknown hook '%s'", nick);
		return FALSE;
	}

	lf_script_return_int(return_value,
		(gint64)GPOINTER_TO_UINT(g_hash_table_lookup(self->watch_counts, nick)));
	return TRUE;
}

/* lf.test.log() -> "space-changed,dungeon-exit,..." */
static gboolean
host_test_log(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.test.log", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, LF_SCRIPT_API(user_data)->watch_log->str);
	return TRUE;
}

/*
 * lf.test.screenshot(path) -> true
 * Queues a capture of the next frame the game window draws (all of it:
 * 3D, weapon, HUD, windows) as a PNG at @path (relative paths from the
 * working directory).  Needs a windowed game: headless runs draw
 * nothing and raise LF_ERROR_UNSUPPORTED.
 */
static gboolean
host_test_screenshot(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;
	const gchar *path;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.screenshot", n_args, 1, 1, error))
		return FALSE;
	path = lf_script_require_string("lf.test.screenshot", args, 0, error);
	if (path == NULL)
		return FALSE;
	if (*path == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.test.screenshot: argument 1 (path) must not be empty");
		return FALSE;
	}
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.test.screenshot", error);
	if (game == NULL)
		return FALSE;

	lf_game_request_screenshot(game, path);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/*
 * lf.test.screenshot_done() -> bool
 * false while the last lf.test.screenshot() waits for its frame, true
 * once the PNG is written; a failed capture raises its message (so an
 * assert-free script still fails on it).
 */
static gboolean
host_test_screenshot_done(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;
	const gchar *failure;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.test.screenshot_done", n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.test.screenshot_done",
	                                  error);
	if (game == NULL)
		return FALSE;

	failure = lf_game_get_screenshot_error(game);
	if (failure != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "lf.test.screenshot: %s", failure);
		return FALSE;
	}
	lf_script_return_boolean(return_value, !lf_game_get_screenshot_pending(game));
	return TRUE;
}

/*
 * lf.test.camera_clearance([max]) -> number
 * The distance from the camera's eye to the nearest solid geometry, at
 * most @max (default 2 units); -1 without a collision world, an error
 * without a game window.  Windowed checks assert the third-person camera is not inside
 * or against a wall.
 */
static gboolean
host_test_camera_clearance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfGame *game;
	gdouble max_distance;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.test.camera_clearance", n_args, 0, 1, error))
		return FALSE;
	max_distance = 2.0;
	if (n_args > 0 && !lf_script_require_number("lf.test.camera_clearance", args, 0,
	                                            &max_distance, error))
		return FALSE;
	game = lf_script_api_require_game(self, "lf.test.camera_clearance", error);
	if (game == NULL)
		return FALSE;
	g_value_init(return_value, G_TYPE_DOUBLE);
	g_value_set_double(return_value,
	                   (gdouble)lf_camera_rig_get_clearance(lf_game_get_rig(game),
	                                                        (gfloat)max_distance));
	return TRUE;
}

/*
 * lf.test.set_skill(skill, value) -> int: the player's permanent skill
 * (an LfSkill nick, 0 .. 100) for a play script that needs a trained
 * character (M10 U10.4: tests/play/m10-parkour.lua climbs a city wall)
 */
static gboolean
host_test_set_skill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	const gchar *nick;
	gdouble value;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.set_skill", n_args, 2, 2, error))
		return FALSE;
	nick = lf_script_require_string("lf.test.set_skill", args, 0, error);
	if (nick == NULL || !lf_script_require_number("lf.test.set_skill", args, 1, &value, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_SKILL, nick, &skill)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.test.set_skill: unknown skill '%s'", nick);
		return FALSE;
	}
	if (!(value >= 0.0 && value <= 100.0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.test.set_skill: value must be in 0 .. 100");
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.test.set_skill", error);
	if (session == NULL)
		return FALSE;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.test.set_skill: no player");
		return FALSE;
	}
	lf_entity_set_skill(LF_ENTITY(player), (LfSkill)skill, (gint)value);
	lf_script_return_int(return_value, lf_entity_get_skill(LF_ENTITY(player), (LfSkill)skill));
	return TRUE;
}

/* lf.test.set_level(level) -> the player's level afterwards (M19: content gated by level) */
static gboolean
host_test_set_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	gdouble value;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.set_level", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.test.set_level", args, 0, &value, error))
		return FALSE;
	if (!(value >= 1.0 && value <= 100.0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.test.set_level: level must be in 1 .. 100");
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.test.set_level", error);
	if (session == NULL)
		return FALSE;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.test.set_level: no player");
		return FALSE;
	}
	lf_entity_set_level(LF_ENTITY(player), (gint)value);
	lf_script_return_int(return_value, lf_entity_get_level(LF_ENTITY(player)));
	return TRUE;
}

const LfHostFunction lf_script_api_test_functions[] = {
	{ "lf_test_camera_clearance", host_test_camera_clearance },
	{ "lf_test_quit", host_test_quit },
	{ "lf_test_assert", host_test_assert },
	{ "lf_test_assert_eq", host_test_assert_eq },
	{ "lf_test_fail", host_test_fail },
	{ "lf_test_ticks", host_test_ticks },
	{ "lf_test_frame", host_test_ticks },
	{ "lf_test_time", host_test_time },
	{ "lf_test_watch", host_test_watch },
	{ "lf_test_expect_hook", host_test_watch },
	{ "lf_test_count", host_test_count },
	{ "lf_test_log", host_test_log },
	{ "lf_test_screenshot", host_test_screenshot },
	{ "lf_test_screenshot_done", host_test_screenshot_done },
	/* M7 contract: the certification helpers (lf-script-api-test-quest.c) */
	{ "lf_test_quest_watch", lf_script_test_quest_watch },
	{ "lf_test_quest_log", lf_script_test_quest_log },
	{ "lf_test_quest_message_seen", lf_script_test_quest_message_seen },
	{ "lf_test_quest_task_seen", lf_script_test_quest_task_seen },
	{ "lf_test_quest_ended", lf_script_test_quest_ended },
	{ "lf_test_quest_goto", lf_script_test_quest_goto },
	{ "lf_test_quest_meet", lf_script_test_quest_meet },
	{ "lf_test_quest_defeat", lf_script_test_quest_defeat },
	{ "lf_test_quest_take", lf_script_test_quest_take },
	{ "lf_test_quest_describe", lf_script_test_quest_describe },
	{ "lf_test_cinematics", lf_script_test_cinematics },
	{ "lf_test_give_gold", lf_script_test_give_gold },
	/* M7 polish: keys through the input (lf-script-api-test-input.c) */
	{ "lf_test_press_key", lf_script_test_press_key },
	{ "lf_test_keys_held", lf_script_test_keys_held },
	/* M21 (U21.1): a made-up pad for the controller watch */
	{ "lf_test_controller", lf_script_test_controller },
	/* M10 (U10.4) */
	{ "lf_test_set_skill", host_test_set_skill },
	/* M19 (U19.4) */
	{ "lf_test_set_level", host_test_set_level },
	{ NULL, NULL }
};
