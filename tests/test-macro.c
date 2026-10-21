/*
 * test-macro.c - macros: the language, the book and the runner (M8, U8.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The macro language (LfMacroProgram: lines, alternatives, condition
 * groups, units, directives, /run continuation lines, every condition
 * against a hand-made state, the parse errors), the macro book
 * (LfUserMacroBook: scopes, ids, names, refusals, states, the account
 * file), and the runner on a session of the synthetic world: slash
 * commands, /wait, /run Lua with lf.wait loops as coroutines, the
 * per-frame instruction budget a busy loop is held to (fixed-dt steps,
 * measured every frame), cancellation by a key (the input-action hook),
 * by /stop and its grace frame, registered and mod commands, lf.spawn
 * from any script, the macro-finished hook, other runtimes when the
 * build has them, and the save round trip.  No real game data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <string.h>
#include <glib/gstdio.h>
#include <utime.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* ------------------------------------------------------------------ */
/* the language                                                         */
/* ------------------------------------------------------------------ */

static LfMacroProgram *
parse_ok(const gchar *body)
{
	g_autoptr(GError) error = NULL;
	LfMacroProgram *program;

	program = lf_macro_program_parse(body, &error);
	g_assert_no_error(error);
	g_assert_nonnull(program);
	return program;
}

static void
test_program_lines(void)
{
	g_autoptr(LfMacroProgram) program = NULL;
	g_autofree gchar *text = NULL;
	LfMacroState state;

	program = parse_ok(
		"#showtooltip Fireball\n"
		"#runtime lua\n"
		"\n"
		"/cast [combat,nomod] Fireball; [mod:shift] Heal; Light\n"
		"/SAY   Hello there  \n"
		"/run local n = 0\n"
		"  while n < 3 do n = n + 1 end\n"
		"# a comment inside the script\n"
		"/stopmacro\n");
	g_assert_cmpuint(lf_macro_program_get_line_count(program), ==, 4);
	g_assert_cmpstr(lf_macro_program_get_directive(program, "showtooltip"), ==, "Fireball");
	g_assert_cmpstr(lf_macro_program_get_directive(program, "runtime"), ==, "lua");
	g_assert_null(lf_macro_program_get_directive(program, "other"));
	g_assert_cmpstr(lf_macro_program_get_command(program, 0), ==, "cast");
	g_assert_cmpuint(lf_macro_program_get_source_line(program, 0), ==, 4);
	g_assert_cmpuint(lf_macro_program_get_alternative_count(program, 0), ==, 3);
	g_assert_cmpstr(lf_macro_program_get_command(program, 1), ==, "say");
	g_assert_true(lf_macro_program_is_script(program, 2));
	g_assert_false(lf_macro_program_is_script(program, 0));
	g_assert_null(lf_macro_program_get_command(program, 9));

	/* the script and its continuation lines (the # line is code) */
	memset(&state, 0, sizeof(state));
	g_assert_cmpstr(lf_macro_program_select(program, 2, &state), ==,
	                "local n = 0\n  while n < 3 do n = n + 1 end\n# a comment inside the script");
	g_assert_cmpstr(lf_macro_program_select(program, 1, &state), ==, "Hello there");

	text = lf_macro_program_describe(program);
	g_assert_cmpstr(text, ==,
		"cast [combat,nomod] Fireball; [mod:shift] Heal; Light\n"
		"say Hello there\n"
		"run local n = 0\n  while n < 3 do n = n + 1 end\n# a comment inside the script\n"
		"stopmacro ");
}

static void
test_program_conditions(void)
{
	g_autoptr(LfMacroProgram) program = NULL;
	LfMacroState state;

	program = parse_ok(
		"/cast [combat,nomod] Fireball; [mod:shift] Heal; Light\n"
		"/cast [mod:ctrl/alt] A; [nocombat] B\n"
		"/cast [@target,harm] Strike; [help] Mend; [@player,help] Self\n"
		"/cast [dead] Raise; [noexists] Nobody\n"
		"/cast [indoors] In; [outdoors] Out\n"
		"/cast [dungeon,swimming] Deep; [stealth] Hide; [mounted] Ride; [casting] Busy\n"
		"/cast [combat] [mod] Either\n"
		"/cast [target=player,dead] Ghost\n"
		"/cast [] Always\n");

	memset(&state, 0, sizeof(state));
	g_assert_cmpstr(lf_macro_program_select(program, 0, &state), ==, "Light");
	state.combat = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 0, &state), ==, "Fireball");
	state.modifiers = LF_MACRO_MOD_SHIFT;
	g_assert_cmpstr(lf_macro_program_select(program, 0, &state), ==, "Heal");
	g_assert_null(lf_macro_program_select(program, 1, &state));
	state.modifiers = LF_MACRO_MOD_ALT;
	g_assert_cmpstr(lf_macro_program_select(program, 1, &state), ==, "A");
	state.modifiers = 0;
	state.combat = FALSE;
	g_assert_cmpstr(lf_macro_program_select(program, 1, &state), ==, "B");

	/* units: the target by default */
	g_assert_cmpstr(lf_macro_program_select(program, 2, &state), ==, "Self");
	state.target_exists = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 2, &state), ==, "Mend");
	state.target_hostile = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 2, &state), ==, "Strike");
	g_assert_null(lf_macro_program_select(program, 3, &state));
	state.target_dead = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 3, &state), ==, "Raise");
	state.target_exists = FALSE;
	g_assert_cmpstr(lf_macro_program_select(program, 3, &state), ==, "Nobody");

	g_assert_cmpstr(lf_macro_program_select(program, 4, &state), ==, "Out");
	state.indoors = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 4, &state), ==, "In");
	g_assert_null(lf_macro_program_select(program, 5, &state));
	state.casting = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 5, &state), ==, "Busy");
	state.mounted = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 5, &state), ==, "Ride");
	state.stealth = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 5, &state), ==, "Hide");
	state.dungeon = TRUE;
	state.swimming = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 5, &state), ==, "Deep");

	/* groups are alternatives: combat or any modifier */
	memset(&state, 0, sizeof(state));
	g_assert_null(lf_macro_program_select(program, 6, &state));
	state.modifiers = LF_MACRO_MOD_CTRL;
	g_assert_cmpstr(lf_macro_program_select(program, 6, &state), ==, "Either");
	g_assert_null(lf_macro_program_select(program, 7, &state));
	state.player_dead = TRUE;
	g_assert_cmpstr(lf_macro_program_select(program, 7, &state), ==, "Ghost");
	g_assert_cmpstr(lf_macro_program_select(program, 8, &state), ==, "Always");
}

static void
test_program_errors(void)
{
	static const struct {
		const gchar *body;
		const gchar *message;
	} broken[] = {
		{ "/cast [combat Fireball", "line 1: '[' without ']'" },
		{ "/say ok\n/cast [battle] Fireball", "line 2: unknown condition 'battle'" },
		{ "/cast [mod:meta] Heal", "line 1: unknown modifier 'meta'" },
		{ "/cast [combat:yes] Heal", "line 1: 'combat' takes no value" },
		{ "/cast [@] Heal", "line 1: bad unit ''" },
		{ "/cast [@a/b] Heal", "line 1: bad unit 'a/b'" },
		{ "/follow [group:guild] Bob", "line 1: unknown group 'guild'" },
		{ "/follow [follow:yes] Bob", "line 1: 'follow' takes no value" },
		{ "hello world", "line 1: expected a /command or a #directive" },
		{ "/say a\n/ x", "line 2: a '/' without a command" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(broken); i++) {
		g_autoptr(GError) error = NULL;
		LfMacroProgram *program;

		program = lf_macro_program_parse(broken[i].body, &error);
		g_assert_null(program);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_assert_true(g_str_has_prefix(error->message, broken[i].message));
	}
	/* an empty body is a program of no lines */
	{
		g_autoptr(LfMacroProgram) empty = parse_ok("");

		g_assert_cmpuint(lf_macro_program_get_line_count(empty), ==, 0);
	}
}

/* ------------------------------------------------------------------ */
/* the book                                                             */
/* ------------------------------------------------------------------ */

static void
test_book(void)
{
	g_autoptr(LfUserMacroBook) book = lf_user_macro_book_new();
	g_autoptr(LfUserMacroBook) copy = lf_user_macro_book_new();
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *long_body = NULL;
	LfUserMacro *heal;
	LfUserMacro *fish;
	LfUserMacro *shared;

	heal = lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_CHARACTER, "  Heal  ", "spell:3",
	                                 "/cast Heal", NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_user_macro_get_id(heal), ==, "c1");
	g_assert_cmpstr(lf_user_macro_get_name(heal), ==, "Heal");
	g_assert_cmpstr(lf_user_macro_get_runtime(heal), ==, "lua");
	fish = lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_CHARACTER, "Fish", NULL,
	                                 "/run lf.log('x')", "python", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_user_macro_get_id(fish), ==, "c2");
	shared = lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_ACCOUNT, "heal", NULL, "/say shared",
	                                   NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_user_macro_get_id(shared), ==, "a1");
	g_assert_cmpint(lf_user_macro_get_scope(shared), ==, LF_USER_MACRO_SCOPE_ACCOUNT);

	/* refusals */
	g_assert_null(lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_CHARACTER, "HEAL", NULL, "", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_CHARACTER, "  ", NULL, "", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_CHARACTER, "X", NULL, "", "ruby", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	long_body = g_strnfill(LF_USER_MACRO_BODY_MAX + 1, 'x');
	g_assert_null(lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_CHARACTER, "X", NULL, long_body,
	                                        NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* finding: the character's first */
	g_assert_true(lf_user_macro_book_find(book, "HEAL") == heal);
	g_assert_true(lf_user_macro_book_get(book, "a1") == shared);
	g_assert_null(lf_user_macro_book_get(book, "c9"));

	/* an edit keeps the id */
	heal = lf_user_macro_book_update(book, "c1", "Mend", NULL, "/cast Mend", "lua", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_user_macro_get_id(heal), ==, "c1");
	g_assert_cmpstr(lf_user_macro_get_body(heal), ==, "/cast Mend");
	g_assert_null(lf_user_macro_get_icon(heal));
	g_assert_null(lf_user_macro_book_update(book, "c2", "Mend", NULL, "", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_user_macro_book_update(book, "c7", "Z", NULL, "", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* states: the character's round trip, the ids go on */
	state = lf_user_macro_book_save_state(book, LF_USER_MACRO_SCOPE_CHARACTER);
	g_assert_true(lf_user_macro_book_restore_state(copy, LF_USER_MACRO_SCOPE_CHARACTER, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_user_macro_book_get_count(copy, LF_USER_MACRO_SCOPE_CHARACTER), ==, 2);
	g_assert_cmpstr(lf_user_macro_get_runtime(lf_user_macro_book_get(copy, "c2")), ==, "python");
	g_assert_cmpstr(lf_user_macro_get_id(lf_user_macro_book_create(copy, LF_USER_MACRO_SCOPE_CHARACTER,
	                "New", NULL, "", NULL, NULL)), ==, "c3");
	bad = g_variant_ref_sink(g_variant_new_parsed("(uint32 3, [('a1', 'n', '', '', 'lua')])"));
	g_assert_false(lf_user_macro_book_restore_state(copy, LF_USER_MACRO_SCOPE_CHARACTER, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_user_macro_book_get_count(copy, LF_USER_MACRO_SCOPE_CHARACTER), ==, 3);

	g_assert_true(lf_user_macro_book_remove(book, "c2"));
	g_assert_false(lf_user_macro_book_remove(book, "c2"));
	lf_user_macro_book_clear(book, LF_USER_MACRO_SCOPE_CHARACTER);
	g_assert_cmpuint(lf_user_macro_book_get_count(book, LF_USER_MACRO_SCOPE_CHARACTER), ==, 0);
	g_assert_cmpuint(lf_user_macro_book_get_count(book, LF_USER_MACRO_SCOPE_ACCOUNT), ==, 1);
}

/*
 * M22 integration: saving the account's macros writes only when the file
 * would change, and an empty book creates no file (agents and tests
 * starting games must not rewrite the player's macros.yaml)
 */
static void
test_book_file_unchanged(void)
{
	g_autoptr(LfUserMacroBook) book = lf_user_macro_book_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	struct utimbuf old_time;
	GStatBuf st;

	path = g_build_filename(g_get_user_config_dir(), "librefall", "unchanged", "macros.yaml", NULL);
	/* empty and missing: nothing is created */
	g_assert_true(lf_user_macro_book_save_file(book, path, &error));
	g_assert_no_error(error);
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));

	/* a macro: written */
	lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_ACCOUNT, "Hello", NULL, "/say hello", NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_user_macro_book_save_file(book, path, &error));
	g_assert_no_error(error);
	g_assert_true(g_file_test(path, G_FILE_TEST_IS_REGULAR));

	/* the same again: the file keeps its (backdated) time */
	old_time.actime = 1000000;
	old_time.modtime = 1000000;
	g_assert_cmpint(g_utime(path, &old_time), ==, 0);
	g_assert_true(lf_user_macro_book_save_file(book, path, &error));
	g_assert_no_error(error);
	g_assert_cmpint(g_stat(path, &st), ==, 0);
	g_assert_cmpint((gint64)st.st_mtime, ==, 1000000);

	/* a change: written again */
	lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_ACCOUNT, "Bye", NULL, "/say bye", NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_user_macro_book_save_file(book, path, &error));
	g_assert_no_error(error);
	g_assert_cmpint(g_stat(path, &st), ==, 0);
	g_assert_cmpint((gint64)st.st_mtime, !=, 1000000);
}

static void
test_book_file(void)
{
	g_autoptr(LfUserMacroBook) book = lf_user_macro_book_new();
	g_autoptr(LfUserMacroBook) other = lf_user_macro_book_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	LfUserMacro *loop;

	path = g_build_filename(g_get_user_config_dir(), "librefall", "macros.yaml", NULL);
	/* missing: an empty scope */
	g_assert_true(lf_user_macro_book_load_file(other, path, &error));
	g_assert_no_error(error);

	lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_ACCOUNT, "Loop", "spell:7",
	                          "#showtooltip\n/run while not lf.cancelled() do\n  lf.wait(2)\nend\n/say \"done\": yes",
	                          "lua", &error);
	g_assert_no_error(error);
	lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_CHARACTER, "Mine only", NULL, "/say mine", NULL, NULL);
	g_assert_true(lf_user_macro_book_save_file(book, path, &error));
	g_assert_no_error(error);
	g_assert_true(lf_user_macro_book_load_file(other, path, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_user_macro_book_get_count(other, LF_USER_MACRO_SCOPE_ACCOUNT), ==, 1);
	g_assert_cmpuint(lf_user_macro_book_get_count(other, LF_USER_MACRO_SCOPE_CHARACTER), ==, 0);
	loop = lf_user_macro_book_get(other, "a1");
	g_assert_nonnull(loop);
	g_assert_cmpstr(lf_user_macro_get_body(loop), ==, lf_user_macro_get_body(lf_user_macro_book_get(book, "a1")));
	g_assert_cmpstr(lf_user_macro_get_icon(loop), ==, "spell:7");
	g_assert_cmpstr(lf_user_macro_get_id(lf_user_macro_book_create(other, LF_USER_MACRO_SCOPE_ACCOUNT, "Two",
	                NULL, "", NULL, NULL)), ==, "a2");

	/* a broken file leaves the account's macros as they were */
	broken = g_build_filename(g_get_user_config_dir(), "librefall", "broken.yaml", NULL);
	g_assert_true(g_file_set_contents(broken, "macros:\n  - id: c1\n    name: wrong scope\n", -1, NULL));
	g_assert_false(lf_user_macro_book_load_file(other, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(g_file_set_contents(broken, "macros: [unclosed\n", -1, NULL));
	g_assert_false(lf_user_macro_book_load_file(other, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_user_macro_book_get_count(other, LF_USER_MACRO_SCOPE_ACCOUNT), ==, 2);
}

/* ------------------------------------------------------------------ */
/* the runner on a session                                              */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld      world;
	LfSession     *session;
	LfMacroRunner *runner;
	GString       *finished;   /* "name:state;" per macro-finished */
} Fx;

static gboolean
on_finished(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	g_string_append_printf(f->finished, "%s:%s;", lf_hook_event_get_string(event, "name"),
	                       lf_hook_event_get_string(event, "state"));
	return FALSE;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(f->runner);
	f->finished = g_string_new(NULL);
	lf_hook_bus_connect_full(lf_session_get_hooks(f->session), LF_HOOK_MACRO_FINISHED, "test",
	                         on_finished, f, NULL, 0);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_string_free(f->finished, TRUE);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
frames(
	Fx    *f,
	guint  n
){
	guint i;

	for (i = 0; i < n; i++)
		lf_session_step(f->session, 1.0 / 60.0);
}

static gint64
lua_int(
	Fx          *f,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	LrgScripting *lua;
	gint64 out;

	lua = LRG_SCRIPTING(lf_macro_runner_get_runtime(f->runner, "lua", NULL));
	g_assert_nonnull(lua);
	if (!lrg_scripting_get_global(lua, name, &value, NULL))
		return -1;
	out = -1;
	if (G_VALUE_HOLDS_INT64(&value))
		out = g_value_get_int64(&value);
	else if (G_VALUE_HOLDS_DOUBLE(&value))
		out = (gint64)g_value_get_double(&value);
	else if (G_VALUE_HOLDS_BOOLEAN(&value))
		out = g_value_get_boolean(&value) ? 1 : 0;
	if (G_IS_VALUE(&value))
		g_value_unset(&value);
	return out;
}

static LfUserMacro *
make_macro(
	Fx          *f,
	const gchar *name,
	const gchar *body
){
	g_autoptr(GError) error = NULL;
	LfUserMacro *macro;

	macro = lf_user_macro_book_create(lf_macro_runner_get_book(f->runner), LF_USER_MACRO_SCOPE_CHARACTER,
	                                  name, NULL, body, NULL, &error);
	g_assert_no_error(error);
	return macro;
}

static void
test_runner_commands(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUserMacro *macro;
	guint id;

	(void)data;
	g_assert_true(lf_macro_runner_runtime_is_available(f->runner, "lua"));
	macro = make_macro(f, "Greet", "/say Hello from a macro\n/wait 0.5\n/say [combat] fight; calm\n");
	id = lf_macro_runner_run(f->runner, "greet", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
	g_assert_true(lf_macro_runner_is_running(f->runner, lf_user_macro_get_id(macro)));
	frames(f, 2);
	g_assert_true(lf_macro_runner_is_running(f->runner, lf_user_macro_get_id(macro)));
	frames(f, 40);
	g_assert_false(lf_macro_runner_is_running(f->runner, lf_user_macro_get_id(macro)));
	g_assert_cmpstr(f->finished->str, ==, "Greet:finished;");

	/* refusals */
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "nobody", &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_macro_runner_run_text(f->runner, "bad", "/cast [what] x", NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* an unknown command fails the run, which says so */
	g_string_truncate(f->finished, 0);
	g_assert_cmpuint(lf_macro_runner_run_text(f->runner, "typo", "/sya hi", NULL, &error), >, 0);
	frames(f, 2);
	g_assert_cmpstr(f->finished->str, ==, "typo:failed;");

	/* a typed line runs at once; /wait needs a macro */
	g_assert_true(lf_macro_runner_execute(f->runner, "/say [nocombat] at once", &error));
	g_assert_no_error(error);
	g_assert_false(lf_macro_runner_execute(f->runner, "/wait 1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(f->runner, "/nothing", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* /macro runs another and waits for it; nesting is bounded */
	make_macro(f, "Inner", "/wait 0.2\n/run inner_done = true");
	make_macro(f, "Outer", "/macro Inner\n/run outer_after = inner_done");
	g_string_truncate(f->finished, 0);
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "Outer", &error), >, 0);
	frames(f, 30);
	g_assert_cmpint(lua_int(f, "outer_after"), ==, 1);
	g_assert_cmpstr(f->finished->str, ==, "Outer:finished;");
	make_macro(f, "Self", "/macro Self");
	g_string_truncate(f->finished, 0);
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "Self", &error), >, 0);
	frames(f, 12);
	g_assert_nonnull(strstr(f->finished->str, "Self:failed;"));
	g_assert_cmpuint(lf_macro_runner_get_running_count(f->runner), ==, 0);
}

static void
test_runner_lua_loop(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUserMacro *macro;

	(void)data;
	/* the loop of the roadmap, with an existing action instead of lf.fish */
	macro = make_macro(f, "Loop",
		"/run rounds = 0\n"
		"while not lf.cancelled() do\n"
		"  rounds = rounds + 1\n"
		"  lf.macro.execute('/say round')\n"
		"  lf.wait(2)\n"
		"end\n"
		"stopped_cleanly = true\n");
	g_assert_cmpuint(lf_macro_runner_run(f->runner, lf_user_macro_get_id(macro), &error), >, 0);
	g_assert_no_error(error);
	frames(f, 60 * 5);
	g_assert_cmpint(lua_int(f, "rounds"), ==, 3);
	g_assert_true(lf_macro_runner_is_running(f->runner, "c1"));

	/* a modifier key does not stop it, any other key does (grace frame) */
	g_assert_cmpuint(lf_macro_runner_cancel_on_input(f->runner, "run"), ==, 0);
	{
		g_autoptr(LfHookEvent) press = NULL;

		press = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
		lf_hook_event_set_string(press, "action", "move-forward");
		lf_hook_event_set_boolean(press, "pressed", TRUE);
		lf_hook_bus_emit(lf_session_get_hooks(f->session), press);
	}
	frames(f, 3);
	g_assert_false(lf_macro_runner_is_running(f->runner, "c1"));
	g_assert_cmpint(lua_int(f, "stopped_cleanly"), ==, 1);
	g_assert_cmpint(lua_int(f, "rounds"), ==, 3);
	g_assert_cmpstr(f->finished->str, ==, "Loop:cancelled;");

	/* /stop from another macro stops it too */
	g_string_truncate(f->finished, 0);
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "Loop", &error), >, 0);
	frames(f, 10);
	g_assert_true(lf_macro_runner_is_running(f->runner, "c1"));
	g_assert_true(lf_macro_runner_execute(f->runner, "/stop", &error));
	g_assert_no_error(error);
	frames(f, 3);
	g_assert_false(lf_macro_runner_is_running(f->runner, "c1"));
	g_assert_cmpstr(f->finished->str, ==, "Loop:cancelled;");
}

static void
test_runner_budget(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LrgScriptScheduler *scheduler;
	gint64 last;
	guint i;

	(void)data;
	/* the instruction budget is the limit (the time budget is generous) */
	g_object_set(f->world.config, "macros-instruction-budget", 50000, "macros-frame-budget-ms", 50.0, NULL);
	scheduler = LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(f->runner));
	g_assert_cmpuint(lrg_script_scheduler_get_instruction_budget(scheduler), ==, 50000);
	make_macro(f, "Busy", "/run spins = 0\nwhile true do spins = spins + 1 end");
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "Busy", &error), >, 0);
	g_assert_no_error(error);
	frames(f, 2);
	last = -1;
	for (i = 0; i < 60; i++) {
		gint64 now;

		frames(f, 1);
		/* every frame: the loop ran, within the budget, and gave the frame back */
		g_assert_cmpuint(lrg_script_scheduler_get_last_frame_instructions(scheduler), <=, 50000);
		g_assert_cmpuint(lrg_script_scheduler_get_last_frame_instructions(scheduler), >=, 40000);
		now = lua_int(f, "spins");
		g_assert_cmpint(now, >, last);
		last = now;
	}
	g_assert_true(lf_macro_runner_is_running(f->runner, "c1"));
	g_assert_cmpuint(lrg_script_scheduler_get_max_frame_instructions(scheduler), <=, 50000);
	lf_macro_runner_stop(f->runner, NULL);
	frames(f, 2);
	g_assert_cmpuint(lf_macro_runner_get_running_count(f->runner), ==, 0);
}

static gboolean
cmd_count(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	(void)runner;
	(void)command;
	if (g_strcmp0(argument, "fail") == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "asked to fail");
		return FALSE;
	}
	g_string_append_printf((GString *)user_data, "[%s]", argument);
	return TRUE;
}

static void
test_runner_slash(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GString) seen = g_string_new(NULL);
	g_autoptr(GError) error = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *script = NULL;
	g_autofree gchar *owner = NULL;
	g_auto(GStrv) names = NULL;

	(void)data;
	g_assert_true(lf_macro_runner_register_command(f->runner, "/Count", "counts", "tests", cmd_count, seen,
	                                               NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_macro_runner_has_command(f->runner, "count"));
	g_assert_false(lf_macro_runner_register_command(f->runner, "count", NULL, NULL, cmd_count, seen, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_register_command(f->runner, "cast", NULL, NULL, cmd_count, seen, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_register_command(f->runner, "bad name", NULL, NULL, cmd_count, seen, NULL,
	                                                &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	names = lf_macro_runner_list_commands(f->runner);
	g_assert_true(g_strv_contains((const gchar * const *)names, "count"));
	g_assert_true(g_strv_contains((const gchar * const *)names, "run"));

	g_assert_true(lf_macro_runner_execute(f->runner, "/count [nocombat] one; two", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(seen->str, ==, "[one]");
	g_assert_false(lf_macro_runner_execute(f->runner, "/count fail", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* a mod's command, its task and its removal with the mod */
	dir = g_build_filename(f->world.root, "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	script = g_build_filename(dir, "fishing.lua", NULL);
	g_assert_true(g_file_set_contents(script,
		"function on_fish(arg)\n"
		"  fished = arg\n"
		"  lf.spawn(function() lf.wait(0.25) fish_task_done = true end, 'fish')\n"
		"end\n"
		"assert(lf.slash.register('fish', 'on_fish', 'cast a line'))\n"
		"assert(not pcall(lf.wait, 1), 'lf.wait outside a task raises')\n"
		"assert(lf.cancelled() == false)\n", -1, NULL));
	host = lf_mod_host_new(f->world.config, lf_session_get_hooks(f->session), NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, script, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	g_assert_true(lf_macro_runner_has_command(f->runner, "fish"));
	g_assert_true(lf_macro_runner_execute(f->runner, "/fish trout", &error));
	g_assert_no_error(error);
	{
		LrgScripting *mod;
		GValue value = G_VALUE_INIT;

		mod = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
		g_assert_nonnull(mod);
		frames(f, 30);
		g_assert_true(lrg_scripting_get_global(mod, "fish_task_done", &value, NULL));
		g_assert_true(G_VALUE_HOLDS_BOOLEAN(&value) && g_value_get_boolean(&value));
		g_value_unset(&value);
	}
	g_assert_true(lf_mod_host_unload_mod(host, owner));
	g_assert_false(lf_macro_runner_has_command(f->runner, "fish"));
	g_assert_cmpuint(lf_macro_runner_unregister_owner(f->runner, "tests"), ==, 1);
	g_assert_false(lf_macro_runner_has_command(f->runner, "count"));

	/* M16 (U16.2): a built-in overridden (the online feature's /say),
	 * listed once, and back when the override goes */
	g_string_truncate(seen, 0);
	g_assert_true(lf_macro_runner_override_command(f->runner, "/say", "online", "online", cmd_count,
	                                               seen, NULL, &error));
	g_assert_no_error(error);
	g_assert_false(lf_macro_runner_override_command(f->runner, "say", NULL, NULL, cmd_count, seen,
	                                                NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_override_command(f->runner, "nosuch", NULL, NULL, cmd_count, seen,
	                                                NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_macro_runner_execute(f->runner, "/say hello", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(seen->str, ==, "[hello]");
	{
		g_auto(GStrv) listed = lf_macro_runner_list_commands(f->runner);
		guint i;
		guint says;

		says = 0;
		for (i = 0; listed[i] != NULL; i++)
			says += g_strcmp0(listed[i], "say") == 0;
		g_assert_cmpuint(says, ==, 1);
	}
	g_assert_cmpuint(lf_macro_runner_unregister_owner(f->runner, "online"), ==, 1);
	g_assert_true(lf_macro_runner_execute(f->runner, "/say back to the message line", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(seen->str, ==, "[hello]");
}

static void
test_runner_runtimes(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUserMacro *loop;
	LfUserMacro *bad;

	(void)data;
	g_assert_false(lf_macro_runner_runtime_is_available(f->runner, "ruby"));
	g_assert_null(lf_macro_runner_get_runtime(f->runner, "ruby", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	if (!lf_macro_runner_runtime_is_available(f->runner, "python")) {
		g_test_skip("this build has no Python backend");
		return;
	}
	/* a step that cannot be cut short is failed past the frame budget
	 * plus macros.watchdog-ms of wall time; the first Python step starts
	 * the worker thread and compiles, which a machine running many tests
	 * at once can stretch past the 250 ms default.  This test is about
	 * what Python does, not the watchdog (test_runner_budget and
	 * lrg-script-task's own tests cover that), so the watchdog is lifted
	 * to its maximum here */
	g_object_set(f->world.config, "macros-watchdog-ms", 10000.0, NULL);
	g_assert_cmpint(lrg_script_scheduler_get_watchdog_us(
		LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(f->runner))), ==, 10000000);
	/* a Python /run line runs to its end at once; its lf.spawn steps */
	make_macro(f, "Py", "#runtime python\n/run lf.config_set('ui.quest-herald', True)\n");
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "Py", &error), >, 0);
	g_assert_no_error(error);
	frames(f, 3);
	{
		gboolean herald;

		g_object_get(f->world.config, "ui-quest-herald", &herald, NULL);
		g_assert_true(herald);
	}
	g_assert_cmpstr(f->finished->str, ==, "Py:finished;");

	/* G7: Python code is preempted by the frame budget like Lua: a loop that never ends
	 * lets the frames go by, and a stop ends it (the worker leaves, the run is cancelled) */
	loop = make_macro(f, "PyLoop", "#runtime python\n/run n_loop = 0\nwhile True:\n    n_loop += 1\n");
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "PyLoop", &error), >, 0);
	g_assert_no_error(error);
	frames(f, 6);
	g_assert_true(lf_macro_runner_is_running(f->runner, lf_user_macro_get_id(loop)));
	g_assert_cmpuint(lf_macro_runner_stop(f->runner, lf_user_macro_get_id(loop)), >=, 1);
	frames(f, 4);
	g_assert_false(lf_macro_runner_is_running(f->runner, lf_user_macro_get_id(loop)));

	/* an exception ends the run with its text */
	bad = make_macro(f, "PyBad", "#runtime python\n/run raise ValueError('nope')\n");
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "PyBad", &error), >, 0);
	frames(f, 4);
	g_assert_false(lf_macro_runner_is_running(f->runner, lf_user_macro_get_id(bad)));
	g_assert_nonnull(strstr(f->finished->str, "PyBad:"));
}

static void
test_runner_save(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUserMacroBook *book;
	LfSaveGame *save;

	(void)data;
	book = lf_macro_runner_get_book(f->runner);
	save = lf_session_get_save_game(f->session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, "macros"), ==, 1);
	make_macro(f, "Kept", "/say kept");
	lf_user_macro_book_create(book, LF_USER_MACRO_SCOPE_ACCOUNT, "Everyone", NULL, "/say all", NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_save_game_save(save, "macros", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);

	/* a new game forgets the character's, never the account's */
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	g_assert_cmpuint(lf_user_macro_book_get_count(book, LF_USER_MACRO_SCOPE_CHARACTER), ==, 0);
	g_assert_cmpuint(lf_user_macro_book_get_count(book, LF_USER_MACRO_SCOPE_ACCOUNT), ==, 1);
	g_assert_true(lf_save_game_load(save, "macros", &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_user_macro_book_find(book, "Kept"));

	/* the account's file was written with the change */
	{
		g_autoptr(LfUserMacroBook) other = lf_user_macro_book_new();

		g_assert_true(lf_user_macro_book_load_file(other, lf_macro_runner_get_account_path(f->runner), &error));
		g_assert_no_error(error);
		g_assert_nonnull(lf_user_macro_book_find(other, "Everyone"));
	}
}

/* G7: functions defined outside a task are preempted too: in the macro
 * runtime (its JIT off from the start) and in a mod's state (lf.spawn turns
 * the JIT off), and code run at once can ask lf.macro.should_yield() */
static void
test_runner_outside_task(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *script = NULL;
	g_autofree gchar *owner = NULL;
	LrgScriptScheduler *scheduler;
	LrgScripting *mod;
	GValue value = G_VALUE_INIT;
	gint64 last;
	guint i;

	(void)data;
	g_object_set(f->world.config, "macros-instruction-budget", 50000, "macros-frame-budget-ms", 50.0, NULL);
	scheduler = LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(f->runner));
	g_assert_false(lf_macro_runner_should_yield(f->runner));

	/* --- the macro runtime: a function one /run defined, a loop another runs --- */
	make_macro(f, "Define", "/run function spin_outside() while true do spin_out = spin_out + 1 end end");
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "Define", &error), >, 0);
	frames(f, 3);
	g_assert_cmpuint(lf_macro_runner_get_running_count(f->runner), ==, 0);
	make_macro(f, "Spin", "/run spin_out = 0\nspin_outside()");
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "Spin", &error), >, 0);
	g_assert_no_error(error);
	frames(f, 2);
	last = -1;
	for (i = 0; i < 10; i++) {
		gint64 now;

		frames(f, 1);
		g_assert_cmpuint(lrg_script_scheduler_get_last_frame_instructions(scheduler), <=, 50000);
		now = lua_int(f, "spin_out");
		g_assert_cmpint(now, >, last);
		last = now;
	}
	lf_macro_runner_stop(f->runner, NULL);
	frames(f, 3);
	g_assert_cmpuint(lf_macro_runner_get_running_count(f->runner), ==, 0);

	/* --- a mod's state (the JIT on): a top-level function a task calls --- */
	dir = g_build_filename(f->world.root, "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	script = g_build_filename(dir, "heavy.lua", NULL);
	g_assert_true(g_file_set_contents(script,
		"jit_was_on = jit ~= nil and jit.status() or false\n"
		"function heavy()\n"
		"  local x = 0\n"
		"  for i = 1, 400000000 do x = x + i end\n"
		"  heavy_done = true\n"
		"end\n"
		"lf.spawn(function() heavy() end, 'heavy')\n"
		"jit_now_on = jit ~= nil and jit.status() or false\n", -1, NULL));
	host = lf_mod_host_new(f->world.config, lf_session_get_hooks(f->session), NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, script, &error);
	g_assert_no_error(error);
	mod = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(mod, "jit_now_on", &value, NULL));
	g_assert_false(G_VALUE_HOLDS_BOOLEAN(&value) && g_value_get_boolean(&value));
	g_value_unset(&value);
	/* every frame the loop gives the frame back within the budget */
	for (i = 0; i < 6; i++) {
		frames(f, 1);
		g_assert_cmpuint(lrg_script_scheduler_get_last_frame_instructions(scheduler), <=, 50000);
	}
	g_assert_false(lrg_scripting_get_global(mod, "heavy_done", &value, NULL) &&
	               G_VALUE_HOLDS_BOOLEAN(&value) && g_value_get_boolean(&value));
	if (G_IS_VALUE(&value))
		g_value_unset(&value);
	g_assert_true(lf_mod_host_unload_mod(host, owner));
	frames(f, 2);

	/* --- code run at once asks when to give the frame back (JavaScript) --- */
	if (!lf_macro_runner_runtime_is_available(f->runner, "js")) {
		g_test_message("this build has no Gjs backend: lf.macro.should_yield() in JavaScript not run");
		return;
	}
	make_macro(f, "JsYield", "#runtime js\n/run let n = 0; while (!lf.macro.should_yield()) n++; "
	                         "lf.config_set('ui.quest-herald', n > 0);");
	g_object_set(f->world.config, "ui-quest-herald", FALSE, NULL);
	g_assert_cmpuint(lf_macro_runner_run(f->runner, "JsYield", &error), >, 0);
	frames(f, 3);
	{
		gboolean herald;

		g_object_get(f->world.config, "ui-quest-herald", &herald, NULL);
		g_assert_true(herald);
	}
	g_assert_false(lf_macro_runner_should_yield(f->runner));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/macro/program/lines", test_program_lines);
	g_test_add_func("/macro/program/conditions", test_program_conditions);
	g_test_add_func("/macro/program/errors", test_program_errors);
	g_test_add_func("/macro/book", test_book);
	g_test_add_func("/macro/book/file", test_book_file);
	g_test_add_func("/macro/book/file-unchanged", test_book_file_unchanged);
	g_test_add("/macro/runner/commands", Fx, NULL, fx_setup, test_runner_commands, fx_teardown);
	g_test_add("/macro/runner/lua-loop", Fx, NULL, fx_setup, test_runner_lua_loop, fx_teardown);
	g_test_add("/macro/runner/budget", Fx, NULL, fx_setup, test_runner_budget, fx_teardown);
	g_test_add("/macro/runner/slash", Fx, NULL, fx_setup, test_runner_slash, fx_teardown);
	g_test_add("/macro/runner/runtimes", Fx, NULL, fx_setup, test_runner_runtimes, fx_teardown);
	g_test_add("/macro/runner/save", Fx, NULL, fx_setup, test_runner_save, fx_teardown);
	g_test_add("/macro/runner/outside-task", Fx, NULL, fx_setup, test_runner_outside_task, fx_teardown);

	return g_test_run();
}
