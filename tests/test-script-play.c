/*
 * test-script-play.c - the lf.player / lf.world / lf.test script API and
 *                      lf_mod_host_load_script_file() (M2, U2.8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: scripts are written into the isolated $XDG_DATA_HOME of each
 * test (G_TEST_OPTION_ISOLATE_DIRS).  Most tests drive a bare LfSession
 * (g_object_new without lf_session_new(): no world, no motor), which is
 * enough for everything the session itself implements since U2.0 (look,
 * quit request, character, tick counter).  World transitions need a real
 * session over a synthetic ARENA2 (/script-play/world/synthetic-dungeon).
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-world.h"

typedef struct {
	LfConfig  *config;
	LfHookBus *hooks;
	LfModHost *host;
	LfSession *session;  /* bare: see the file comment */
} Fixture;

/* --- helpers --- */

/* writes @contents to $XDG_DATA_HOME/scripts/@name; returns the path */
static gchar *
write_script(
	const gchar *name,
	const gchar *contents
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	gchar *path;

	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, contents, -1, &error));
	g_assert_no_error(error);
	return path;
}

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

/* writes and loads a Lua script, asserting success; returns the owner */
static gchar *
load_lua(
	Fixture     *f,
	const gchar *name,
	const gchar *source
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	gchar *owner;

	path = write_script(name, source);
	owner = lf_mod_host_load_script_file(f->host, path, &error);
	if (owner == NULL)
		g_error("%s failed to load: %s", name, error->message);
	return owner;
}

/* reads a Lua global as a GValue the caller unsets */
static void
get_global(
	Fixture     *f,
	const gchar *owner,
	const gchar *name,
	GValue      *out
){
	LrgScripting *scripting;
	g_autoptr(GError) error = NULL;

	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(f->host, owner));
	g_assert_nonnull(scripting);
	g_assert_true(lrg_scripting_get_global(scripting, name, out, &error));
	g_assert_no_error(error);
}

static gboolean
global_boolean(
	Fixture     *f,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	gboolean result;

	get_global(f, owner, name, &value);
	g_assert_true(G_VALUE_HOLDS_BOOLEAN(&value));
	result = g_value_get_boolean(&value);
	g_value_unset(&value);
	return result;
}

static gchar *
global_string(
	Fixture     *f,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	gchar *result;

	get_global(f, owner, name, &value);
	result = G_VALUE_HOLDS_STRING(&value) ? g_value_dup_string(&value) : NULL;
	if (G_IS_VALUE(&value))
		g_value_unset(&value);
	return result;
}

static gdouble
global_number(
	Fixture     *f,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	gdouble result;

	get_global(f, owner, name, &value);
	if (G_VALUE_HOLDS_DOUBLE(&value))
		result = g_value_get_double(&value);
	else if (G_VALUE_HOLDS_INT64(&value))
		result = (gdouble)g_value_get_int64(&value);
	else
		g_assert_not_reached();
	g_value_unset(&value);
	return result;
}

/* emits a field-less hook */
static void
emit(
	Fixture     *f,
	LfHookPoint  point
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(point);
	if (point == LF_HOOK_PRE_UPDATE || point == LF_HOOK_POST_UPDATE)
		lf_hook_event_set_double(event, "delta", 1.0 / 60.0);
	lf_hook_bus_emit(f->hooks, event);
}

/* the session's requested exit code, or -1 without a quit request */
static gint
quit_code(LfSession *session)
{
	gint code;

	if (!lf_session_get_quit_requested(session, &code))
		return -1;
	return code;
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	f->config = lf_config_new();
	f->hooks = lf_hook_bus_new();
	f->host = lf_mod_host_new(f->config, f->hooks, NULL);
	f->session = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->host);
	g_clear_object(&f->session);
	g_clear_object(&f->hooks);
	g_clear_object(&f->config);
}

/* --- loading script files --- */

static void
test_load_errors(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *missing = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *bad = NULL;
	g_autofree gchar *again = NULL;
	gchar *owner;

	(void)data;

	/* a missing file and an unknown extension */
	missing = g_build_filename(g_get_user_data_dir(), "scripts", "missing.lua", NULL);
	g_assert_null(lf_mod_host_load_script_file(f->host, missing, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	text = write_script("notes.txt", "not a script\n");
	g_assert_null(lf_mod_host_load_script_file(f->host, text, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);

	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	/* a script that raises leaves nothing behind */
	bad = write_script("bad.lua", "lf.on('startup', 'f')\nerror('boom')\n");
	g_assert_null(lf_mod_host_load_script_file(f->host, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "boom"));
	g_clear_error(&error);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 0);
	g_assert_null(lf_mod_host_get_scripting(f->host, "script:bad.lua"));

	/* the owner tag, lookups, duplicate loads and unloading */
	owner = load_lua(f, "ok.lua", "lf.on('startup', 'f')\nfunction f(ev) end\n");
	g_assert_cmpstr(owner, ==, "script:ok.lua");
	g_assert_nonnull(lf_mod_host_get_scripting(f->host, owner));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 1);

	again = write_script("ok.lua", "lf.on('startup', 'f')\nfunction f(ev) end\n");
	g_assert_null(lf_mod_host_load_script_file(f->host, again, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	g_assert_true(lf_mod_host_unload_mod(f->host, owner));
	g_assert_false(lf_mod_host_unload_mod(f->host, owner));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 0);
	g_assert_null(lf_mod_host_get_scripting(f->host, owner));
	g_free(owner);

	/* disposing the host unloads scripts too */
	owner = load_lua(f, "kept.lua", "lf.on('startup', 'f')\nfunction f(ev) end\n");
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 1);
	g_clear_object(&f->host);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 0);
	g_free(owner);
}

/*
 * The session is learnt two ways: the API's own world-ready tracker
 * (scripts loaded before world-ready) and lf_mod_host_set_session()
 * (scripts loaded during or after it, as --script is), which also
 * switches scripts already loaded.
 */
static void
test_session_discovery(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) ready = NULL;
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;
	g_autofree gchar *handed = NULL;
	static const gchar source[] =
		"no_session = not pcall(lf.test.ticks)\n"
		"function probe(ev) has_session = pcall(lf.test.ticks) end\n"
		"lf.on('startup', 'probe')\n";

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	/* before world-ready: no session yet, the API's tracker learns it */
	before = load_lua(f, "before.lua", source);
	g_assert_true(global_boolean(f, before, "no_session"));

	ready = lf_hook_event_new(LF_HOOK_WORLD_READY);
	lf_hook_event_set_string(ready, "title", "test");
	lf_hook_event_set_object(ready, "session", G_OBJECT(f->session));
	lf_hook_bus_emit(f->hooks, ready);

	/* after world-ready: nothing to learn it from until it is handed over */
	after = load_lua(f, "after.lua", source);
	g_assert_true(global_boolean(f, after, "no_session"));
	emit(f, LF_HOOK_STARTUP);
	g_assert_true(global_boolean(f, before, "has_session"));
	g_assert_false(global_boolean(f, after, "has_session"));

	/* the hand-over reaches loaded scripts and the ones loaded next */
	lf_mod_host_set_session(f->host, f->session);
	emit(f, LF_HOOK_STARTUP);
	g_assert_true(global_boolean(f, after, "has_session"));
	handed = load_lua(f, "handed.lua", source);
	g_assert_false(global_boolean(f, handed, "no_session"));

	/* the weak pointers follow the session's lifetime (the event held a ref) */
	g_clear_object(&ready);
	g_clear_object(&f->session);
	emit(f, LF_HOOK_STARTUP);
	g_assert_false(global_boolean(f, before, "has_session"));
	g_assert_false(global_boolean(f, handed, "has_session"));
}

/* --- every backend: nested namespaces (or flat names), look, watch, quit --- */

static const gchar lua_common[] =
	"assert(lf.player.x == lf_player_x and lf.player_x == lf_player_x)\n"
	"assert(lf.world.space == lf_world_space and lf.test.quit == lf_test_quit)\n"
	"assert(lf.player.class() == 'Spellsword' and lf.player.name() == 'Tester')\n"
	"lf.player.look(30, 10)\n"
	"lf.test.watch('startup')\n"
	"lf.test.expect_hook('startup')\n"
	"function tick(ev) lf.test.quit(lf.test.count('startup') + 40) end\n"
	"lf.on('post-update', 'tick')\n";

static const gchar python_common[] =
	"assert lf.player.x is lf_player_x and lf.player_x is lf_player_x\n"
	"assert lf.world.space is lf_world_space and lf.test.quit is lf_test_quit\n"
	"assert getattr(lf.player, 'class')() == 'Spellsword'\n"
	"assert lf.player.name() == 'Tester'\n"
	"lf.player.look(30, 10)\n"
	"lf.test.watch('startup')\n"
	"lf.test.expect_hook('startup')\n"
	"def tick(ev):\n"
	"    lf.test.quit(lf.test.count('startup') + 40)\n"
	"lf.on('post-update', 'tick')\n";

static const gchar gjs_common[] =
	"if (lf.player.x !== lf_player_x || lf.test.quit !== lf_test_quit)\n"
	"    throw new Error('nested namespace');\n"
	"if (lf.player['class']() !== 'Spellsword' || lf.player.name() !== 'Tester')\n"
	"    throw new Error('character');\n"
	"lf.player.look(30, 10);\n"
	"lf.test.watch('startup');\n"
	"lf.test.expect_hook('startup');\n"
	"function tick(hook) { lf.test.quit(Number(lf.test.count('startup')) + 40); }\n"
	"lf.on('post-update', 'tick');\n";

/* crispy C reaches the flat names through lrg_scripting_native_call_host() */
static const gchar crispy_common[] =
	"#include <librefall/librefall.h>\n"
	"#include <libregnum.h>\n"
	"\n"
	"static gboolean\n"
	"call_str(struct _LrgScripting *s, const gchar *fn, const gchar *a, const gchar *b,\n"
	"         GValue *ret, GError **error)\n"
	"{\n"
	"\tGValue args[2] = { G_VALUE_INIT, G_VALUE_INIT };\n"
	"\tguint n;\n"
	"\tgboolean ok;\n"
	"\n"
	"\tn = 0;\n"
	"\tg_value_init(&args[n], G_TYPE_STRING);\n"
	"\tg_value_set_string(&args[n++], a);\n"
	"\tif (b != NULL) {\n"
	"\t\tg_value_init(&args[n], G_TYPE_STRING);\n"
	"\t\tg_value_set_string(&args[n++], b);\n"
	"\t}\n"
	"\tok = lrg_scripting_native_call_host(s, fn, n, args, ret, error);\n"
	"\tg_value_unset(&args[0]);\n"
	"\tif (n == 2)\n"
	"\t\tg_value_unset(&args[1]);\n"
	"\treturn ok;\n"
	"}\n"
	"\n"
	"G_MODULE_EXPORT gboolean\n"
	"lrg_mod_init(struct _LrgScripting *s, guint n, const GValue *a, GValue *r, GError **error)\n"
	"{\n"
	"\tGValue look[2] = { G_VALUE_INIT, G_VALUE_INIT };\n"
	"\tgboolean ok;\n"
	"\n"
	"\t(void)n;\n"
	"\t(void)a;\n"
	"\t(void)r;\n"
	"\tg_value_init(&look[0], G_TYPE_DOUBLE);\n"
	"\tg_value_set_double(&look[0], 30.0);\n"
	"\tg_value_init(&look[1], G_TYPE_DOUBLE);\n"
	"\tg_value_set_double(&look[1], 10.0);\n"
	"\tok = lrg_scripting_native_call_host(s, \"lf_player_look\", 2, look, NULL, error);\n"
	"\tg_value_unset(&look[0]);\n"
	"\tg_value_unset(&look[1]);\n"
	"\treturn ok &&\n"
	"\t       call_str(s, \"lf_test_watch\", \"startup\", NULL, NULL, error) &&\n"
	"\t       call_str(s, \"lf_on\", \"post-update\", \"tick\", NULL, error);\n"
	"}\n"
	"\n"
	"G_MODULE_EXPORT gboolean\n"
	"tick(struct _LrgScripting *s, guint n, const GValue *a, GValue *r, GError **error)\n"
	"{\n"
	"\tGValue count = G_VALUE_INIT;\n"
	"\tGValue code = G_VALUE_INIT;\n"
	"\tgboolean ok;\n"
	"\n"
	"\t(void)n;\n"
	"\t(void)a;\n"
	"\t(void)r;\n"
	"\tif (!call_str(s, \"lf_test_count\", \"startup\", NULL, &count, error))\n"
	"\t\treturn FALSE;\n"
	"\tg_value_init(&code, G_TYPE_INT64);\n"
	"\tg_value_set_int64(&code, g_value_get_int64(&count) + 40);\n"
	"\tok = lrg_scripting_native_call_host(s, \"lf_test_quit\", 1, &code, NULL, error);\n"
	"\tg_value_unset(&count);\n"
	"\tg_value_unset(&code);\n"
	"\treturn ok;\n"
	"}\n";

typedef struct {
	const gchar       *name;
	LrgScriptLanguage  language;
	const gchar       *file;
	const gchar       *source;
} Backend;

static const Backend backends[] = {
	{ "lua", LRG_SCRIPT_LANGUAGE_LUA, "common.lua", lua_common },
	{ "python", LRG_SCRIPT_LANGUAGE_PYTHON, "common.py", python_common },
	{ "gjs", LRG_SCRIPT_LANGUAGE_GJS, "common.js", gjs_common },
	{ "crispy", LRG_SCRIPT_LANGUAGE_CRISPY, "common.c", crispy_common }
};

static void
test_backend(
	Fixture       *f,
	gconstpointer  data
){
	const Backend *backend;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	gfloat yaw;
	gfloat pitch;

	backend = (const Backend *)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        backend->language)) {
		g_autofree gchar *reason = NULL;

		reason = g_strdup_printf("the %s scripting backend is not built into libregnum",
		                         backend->name);
		g_test_skip(reason);
		return;
	}

	lf_session_set_player_character(f->session, "Tester", "Spellsword");
	lf_mod_host_set_session(f->host, f->session);
	path = write_script(backend->file, backend->source);
	owner = lf_mod_host_load_script_file(f->host, path, &error);
	if (owner == NULL)
		g_error("%s script failed to load: %s", backend->name, error->message);

	/* the top level ran: look set, startup watched (twice is one watch) */
	lf_session_get_player_look(f->session, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 30.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(pitch, 10.0f, 1e-4f);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 1);

	/* a tick runs the state machine, which quits with count + 40 */
	emit(f, LF_HOOK_STARTUP);
	emit(f, LF_HOOK_STARTUP);
	g_assert_cmpint(quit_code(f->session), ==, -1);
	emit(f, LF_HOOK_POST_UPDATE);
	g_assert_cmpint(quit_code(f->session), ==, 42);

	/* unloading removes the handlers, watches included */
	g_assert_true(lf_mod_host_unload_mod(f->host, owner));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_POST_UPDATE), ==, 0);
}

/* --- lf.test --- */

static void
test_assert(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *message = NULL;
	g_autoptr(LfSession) second = NULL;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	lf_mod_host_set_session(f->host, f->session);

	/* passing asserts return true; failing ones raise inside pcall */
	owner = load_lua(f, "assert.lua",
		"pass = lf.test.assert(1 == 1, 'math') and lf.test.assert('x')\n"
		"eq_numbers = lf.test.assert_eq(3, 3.0, 'numbers')\n"
		"eq_strings = lf.test.assert_eq('dungeon', 'dungeon')\n"
		"eq_nil = lf.test.assert_eq(nil, nil, 'nils')\n"
		"local ok, err = pcall(lf.test.assert_eq, 'exterior', 'dungeon', 'space')\n"
		"eq_failed = not ok\n"
		"eq_message = tostring(err)\n"
		"function tick(ev) lf.test.assert(false, 'tick check') end\n"
		"lf.on('post-update', 'tick')\n");
	g_assert_true(global_boolean(f, owner, "pass"));
	g_assert_true(global_boolean(f, owner, "eq_numbers"));
	g_assert_true(global_boolean(f, owner, "eq_strings"));
	g_assert_true(global_boolean(f, owner, "eq_nil"));
	g_assert_true(global_boolean(f, owner, "eq_failed"));
	message = global_string(f, owner, "eq_message");
	g_assert_nonnull(strstr(message, "ASSERT FAILED: space (got exterior, expected dungeon)"));

	/* the first failure already requested status 1; later ones keep it */
	g_assert_cmpint(quit_code(f->session), ==, 1);
	emit(f, LF_HOOK_POST_UPDATE);
	g_assert_cmpint(quit_code(f->session), ==, 1);

	/* a failure at the top level fails the load and quits with 1 */
	second = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	lf_mod_host_set_session(f->host, second);
	path = write_script("toplevel.lua",
		"lf.on('startup', 'f')\nfunction f(ev) end\nlf.test.fail('not in the dungeon')\n");
	g_assert_null(lf_mod_host_load_script_file(f->host, path, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "not in the dungeon"));
	g_assert_cmpint(quit_code(second), ==, 1);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 0);
}

static void
test_quit_and_counters(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *owner = NULL;
	g_autofree gchar *log = NULL;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	lf_mod_host_set_session(f->host, f->session);

	owner = load_lua(f, "counters.lua",
		"ticks = lf.test.ticks()\n"
		"frame = lf.test.frame()\n"
		"time = lf.test.time()\n"
		"lf.test.watch('startup')\n"
		"lf.test.watch('shutdown')\n"
		"unknown_watch = not pcall(lf.test.watch, 'no-such-hook')\n"
		"unwatched = lf.test.count('pre-draw')\n"
		"bad_code = not pcall(lf.test.quit, 300)\n"
		"function snap(ev)\n"
		"  starts = lf.test.count('startup')\n"
		"  stops = lf.test.count('shutdown')\n"
		"  log = lf.test.log()\n"
		"  lf.test.quit()\n"
		"end\n"
		"lf.on('post-update', 'snap')\n");
	g_assert_cmpfloat(global_number(f, owner, "ticks"), ==, 0.0);
	g_assert_cmpfloat(global_number(f, owner, "frame"), ==, 0.0);
	g_assert_cmpfloat(global_number(f, owner, "time"), ==, 0.0);
	g_assert_true(global_boolean(f, owner, "unknown_watch"));
	g_assert_cmpfloat(global_number(f, owner, "unwatched"), ==, 0.0);
	g_assert_true(global_boolean(f, owner, "bad_code"));
	g_assert_cmpint(quit_code(f->session), ==, -1);

	emit(f, LF_HOOK_STARTUP);
	emit(f, LF_HOOK_SHUTDOWN);
	emit(f, LF_HOOK_STARTUP);
	emit(f, LF_HOOK_POST_UPDATE);
	g_assert_cmpfloat(global_number(f, owner, "starts"), ==, 2.0);
	g_assert_cmpfloat(global_number(f, owner, "stops"), ==, 1.0);
	log = global_string(f, owner, "log");
	g_assert_cmpstr(log, ==, "startup,shutdown,startup");
	g_assert_cmpint(quit_code(f->session), ==, 0);
}

/* --- lf.player --- */

static void
test_player(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *owner = NULL;
	g_autofree gchar *name = NULL;
	gfloat yaw;
	gfloat pitch;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	/* --- before a session: every call fails cleanly --- */
	owner = load_lua(f, "player.lua",
		"early = not pcall(lf.player.x) and not pcall(lf.player.look, 1, 2)\n"
		"function check(ev)\n"
		"  x, y, z = lf.player.x(), lf.player.y(), lf.player.z()\n"
		"  nameless = lf.player.name() == nil\n"
		"  bad_look = not pcall(lf.player.look, 'north')\n"
		"  bad_move = not pcall(lf.player.move, 1)\n"
		"  moved = lf.player.move(2, -0.5, true) and lf.player.stop() and lf.player.jump()\n"
		"  toggled = lf.player.crouch(true) and lf.player.sneak() and lf.player.crouch(false)\n"
		"  teleported = lf.player.teleport(1, 2, 3)\n"
		"  no_motor = not pcall(lf.player.state) and not pcall(lf.player.grounded)\n"
		"  no_activation = not pcall(lf.player.activate)\n"
		"  no_object = not pcall(lf.player.face, '12345')\n"
		"  lf.player.look(-90, 120)\n"
		"  yaw, pitch = lf.player.yaw(), lf.player.pitch()\n"
		"  lf.player.walk_to(10, 10)\n"
		"  walking = lf.player.walking()\n"
		"end\n"
		"lf.on('startup', 'check')\n"
		"function arrive(ev) lf.player.walk_to(0, 0.1, 0.5) end\n"
		"lf.on('shutdown', 'arrive')\n"
		"function still() still_walking = lf.player.walking() end\n"
		"lf.on('post-update', 'still')\n");
	g_assert_true(global_boolean(f, owner, "early"));

	/* --- with a bare session (no motor, no world) --- */
	lf_mod_host_set_session(f->host, f->session);
	emit(f, LF_HOOK_STARTUP);
	g_assert_cmpfloat(global_number(f, owner, "x"), ==, 0.0);
	g_assert_cmpfloat(global_number(f, owner, "y"), ==, 0.0);
	g_assert_cmpfloat(global_number(f, owner, "z"), ==, 0.0);
	g_assert_true(global_boolean(f, owner, "nameless"));
	g_assert_true(global_boolean(f, owner, "bad_look"));
	g_assert_true(global_boolean(f, owner, "bad_move"));
	g_assert_true(global_boolean(f, owner, "moved"));
	g_assert_true(global_boolean(f, owner, "toggled"));
	g_assert_true(global_boolean(f, owner, "teleported"));
	g_assert_true(global_boolean(f, owner, "no_motor"));
	g_assert_true(global_boolean(f, owner, "no_activation"));
	g_assert_true(global_boolean(f, owner, "no_object"));
	/* lf_session_set_player_look() normalises the yaw to [0, 360) */
	g_assert_cmpfloat(global_number(f, owner, "yaw"), ==, 270.0);
	g_assert_cmpfloat(global_number(f, owner, "pitch"), ==, 89.0);
	g_assert_true(global_boolean(f, owner, "walking"));

	/* walk_to steers at pre-update: (0,0) -> (10,10) is yaw 45, pitch kept */
	emit(f, LF_HOOK_PRE_UPDATE);
	lf_session_get_player_look(f->session, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 45.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(pitch, 89.0f, 1e-3f);
	emit(f, LF_HOOK_POST_UPDATE);
	g_assert_true(global_boolean(f, owner, "still_walking"));

	/* within tolerance the walk ends at the next pre-update */
	emit(f, LF_HOOK_SHUTDOWN);
	emit(f, LF_HOOK_PRE_UPDATE);
	emit(f, LF_HOOK_POST_UPDATE);
	g_assert_false(global_boolean(f, owner, "still_walking"));

	/* the character once a game recorded one */
	lf_session_set_player_character(f->session, "Tester", "Battlemage");
	g_assert_true(lrg_scripting_load_string(
		LRG_SCRIPTING(lf_mod_host_get_scripting(f->host, owner)), "probe",
		"name = lf.player.name() .. '/' .. lf.player.class()\n", NULL));
	name = global_string(f, owner, "name");
	g_assert_cmpstr(name, ==, "Tester/Battlemage");
}

/* --- lf.world --- */

static void
test_world_without_world(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *owner = NULL;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	lf_mod_host_set_session(f->host, f->session);

	/* argument checks run first; then "no world yet" for a bare session */
	owner = load_lua(f, "noworld.lua",
		"local ok, err = pcall(lf.world.space)\n"
		"no_world = not ok and tostring(err):find('no world') ~= nil\n"
		"bad_kind = not pcall(lf.world.object_count, 'dragon')\n"
		"bad_index = not pcall(lf.world.object_id, -1)\n"
		"bad_pixel = not pcall(lf.world.teleport, 1000, 0)\n"
		"bad_arrival = not pcall(lf.world.teleport, 1, 1, 'sideways')\n"
		"no_exit = not pcall(lf.world.exit)\n"
		"no_dungeon = not pcall(lf.world.enter_dungeon, 'Castle Test')\n"
		"bad_id = not pcall(lf.world.activate, 'not-a-number')\n");
	g_assert_true(global_boolean(f, owner, "no_world"));
	g_assert_true(global_boolean(f, owner, "bad_kind"));
	g_assert_true(global_boolean(f, owner, "bad_index"));
	g_assert_true(global_boolean(f, owner, "bad_pixel"));
	g_assert_true(global_boolean(f, owner, "bad_arrival"));
	g_assert_true(global_boolean(f, owner, "no_exit"));
	g_assert_true(global_boolean(f, owner, "no_dungeon"));
	g_assert_true(global_boolean(f, owner, "bad_id"));
}

/*
 * A real session over the synthetic overworld: enter the fixture's
 * dungeon ("Castle Test", map pixel 101, 200) by name, look at its
 * objects, leave it and check the exterior pixel.  Needs U2.4 (world
 * transitions) and U2.6 (lf_session_new); skipped until they are merged.
 */
static const gchar synthetic_opening[] =
	"lf.test.watch('dungeon-enter')\n"
	"lf.test.watch('dungeon-exit')\n"
	"lf.test.watch('space-changed')\n"
	"lf.test.assert_eq(lf.world.space(), 'none', 'a fresh session is nowhere')\n"
	"lf.world.enter_dungeon('Castle Test')\n"
	"lf.test.assert_eq(lf.world.space(), 'dungeon', 'inside')\n"
	"lf.test.assert_eq(lf.world.location(), 'Castle Test', 'its location')\n"
	"lf.test.assert_eq(lf.world.map_x(), 101, 'map x')\n"
	"lf.test.assert_eq(lf.world.map_y(), 200, 'map y')\n"
	"local n = lf.world.object_count()\n"
	"for i = 0, n - 1 do\n"
	"  local id = lf.world.object_id(i)\n"
	"  lf.test.assert(type(id) == 'string', 'load ids are strings')\n"
	"  lf.test.assert(lf.world.object_kind(id) ~= nil, 'every object has a kind')\n"
	"end\n"
	"lf.test.assert(lf.world.object_id(n) == nil, 'past the end')\n"
	"lf.world.exit()\n"
	"lf.test.assert_eq(lf.world.space(), 'exterior', 'outside again')\n"
	"lf.test.assert_eq(lf.world.map_x(), 101, 'at the dungeon pixel')\n"
	"lf.test.assert_eq(lf.test.count('dungeon-enter'), 1, 'one dungeon-enter')\n"
	"lf.test.assert_eq(lf.test.count('dungeon-exit'), 1, 'one dungeon-exit')\n"
	"lf.test.assert_eq(lf.test.count('space-changed'), 2, 'two transitions')\n"
	"local start = lf.world.hour()\n"
	"lf.test.assert(start >= 0 and start < 24, 'the time of day')\n"
	"local passed = lf.world.advance_to_hour(12)\n"
	"lf.test.assert(math.abs(lf.world.hour() - 12) < 1 / 3600, 'noon')\n"
	"lf.test.assert(math.abs(passed - (12 - start) % 24) < 1 / 3600, 'the hours to noon')\n"
	"lf.test.assert_eq(lf.world.advance_to_hour(12), 0, 'noon already')\n"
	"lf.test.assert_eq(lf.world.advance_to_hour(0), 12, 'forward to midnight')\n"
	"lf.test.assert(lf.world.hour() < 1 / 3600, 'midnight')\n"
	"lf.test.assert(not pcall(lf.world.advance_to_hour, 24), 'no hour 24')\n"
	"lf.test.assert(not pcall(lf.world.advance_to_hour, 1.5), 'whole hours only')\n"
	"lf.test.quit(0)\n";

static void
test_world_synthetic(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *path = NULL;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	root = g_build_filename(g_get_user_data_dir(), "game", NULL);
	g_assert_cmpint(g_mkdir_with_parents(root, 0700), ==, 0);
	arena2 = lf_tl_make_overworld(root);
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(f->config, f->hooks, vfs, &error);
	g_assert_no_error(error);

	lf_mod_host_set_session(f->host, session);
	path = write_script("synthetic.lua", synthetic_opening);
	owner = lf_mod_host_load_script_file(f->host, path, &error);
	g_assert_no_error(error);
	g_assert_cmpint(quit_code(session), ==, 0);
}

/*
 * A windowed game writes the keyboard's input into the session at the
 * start of every frame (lf-game.c, session_input()).  A script's latched
 * lf.player.move() must survive that: its pre-update handler hands the
 * input over again before each tick.  Once the script stops, the
 * keyboard's input is left alone.
 */
static void
test_player_input_survives_frames(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	LfMotorInput keyboard;
	gfloat before[3];
	gfloat after[3];
	guint i;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	root = g_build_filename(g_get_user_data_dir(), "game", NULL);
	g_assert_cmpint(g_mkdir_with_parents(root, 0700), ==, 0);
	arena2 = lf_tl_make_overworld(root);
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(f->config, f->hooks, vfs, &error);
	g_assert_no_error(error);
	lf_mod_host_set_session(f->host, session);

	/* outside the fixture's dungeon (terrain to stand on), settled, then a latched walk */
	owner = load_lua(f, "move.lua",
		"lf.world.enter_dungeon('Castle Test')\n"
		"lf.world.exit()\n"
		"lf.test.assert_eq(lf.world.space(), 'exterior', 'outside')\n");
	for (i = 0; i < 120; i++)
		lf_session_step(session, 1.0 / 60.0);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(f->host, owner));
	g_assert_true(lrg_scripting_load_string(scripting, "move", "lf.player.move(1, 0)\n", &error));
	g_assert_no_error(error);

	/* every frame the "window" hands over an idle keyboard first */
	lf_session_get_player_position(session, before);
	for (i = 0; i < 30; i++) {
		lf_session_set_player_input(session, NULL);
		lf_session_step(session, 1.0 / 60.0);
	}
	lf_session_get_player_position(session, after);
	g_assert_cmpfloat(hypotf(after[0] - before[0], after[2] - before[2]), >, 0.1f);

	/* stopped: the script no longer overrides, the keyboard walks */
	g_assert_true(lrg_scripting_load_string(scripting, "stop", "lf.player.stop()\n", &error));
	g_assert_no_error(error);
	for (i = 0; i < 30; i++)
		lf_session_step(session, 1.0 / 60.0);
	lf_session_get_player_position(session, before);
	memset(&keyboard, 0, sizeof(keyboard));
	keyboard.forward = -1.0f;
	for (i = 0; i < 30; i++) {
		lf_session_set_player_input(session, &keyboard);
		lf_session_step(session, 1.0 / 60.0);
	}
	lf_session_get_player_position(session, after);
	g_assert_cmpfloat(hypotf(after[0] - before[0], after[2] - before[2]), >, 0.1f);
	g_assert_cmpint(quit_code(session), ==, -1);
}

/*
 * lf.player.fly_to(): a levitating player (a Levitate bundle) in the
 * synthetic exterior
 * flies to a point above and beside them (yaw and pitch steered each
 * tick along lf_flight_path_find()); flying() reports the flight until
 * it arrives; stop() ends one; without a route it returns false.
 */
static void
test_player_fly_to(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundle) levitate = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *code = NULL;
	LrgScripting *scripting;
	LfEffectManager *effects;
	gfloat start[3];
	gfloat feet[3];
	gfloat goal[3];
	guint i;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	root = g_build_filename(g_get_user_data_dir(), "game", NULL);
	g_assert_cmpint(g_mkdir_with_parents(root, 0700), ==, 0);
	arena2 = lf_tl_make_overworld(root);
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(f->config, f->hooks, vfs, &error);
	g_assert_no_error(error);
	lf_mod_host_set_session(f->host, session);

	/* outside, settled on the terrain */
	owner = load_lua(f, "fly.lua",
		"lf.world.enter_dungeon('Castle Test')\n"
		"lf.world.exit()\n"
		"bad_goal = not pcall(lf.player.fly_to, 1, 2)\n"
		"bad_tolerance = not pcall(lf.player.fly_to, 1, 2, 3, 0)\n");
	g_assert_true(global_boolean(f, owner, "bad_goal"));
	g_assert_true(global_boolean(f, owner, "bad_tolerance"));
	for (i = 0; i < 120; i++)
		lf_session_step(session, 1.0 / 60.0);
	lf_session_get_player_position(session, start);

	/* levitating (a Levitate bundle on the player): fly 4 m up and 6 m over */
	effects = lf_entity_get_effects(LF_ENTITY(lf_session_get_player(session)));
	levitate = lf_effect_manager_create_bundle_for_key(effects, LF_BUNDLE_TYPE_SPELL, "Levitate");
	g_assert_nonnull(lf_effect_manager_assign_bundle(effects, levitate,
	                                                 LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS));
	lf_effect_manager_update(effects, 0.0);
	g_assert_true(lf_effect_manager_has_flag(effects, LF_ENTITY_EFFECT_FLAGS_LEVITATING));
	goal[0] = start[0] + 6.0f;
	goal[1] = start[1] + 4.0f;
	goal[2] = start[2] - 3.0f;
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(f->host, owner));
	code = g_strdup_printf("started = lf.player.fly_to(%f, %f, %f, 0.25)\n"
	                       "flying = lf.player.flying()\n",
	                       (gdouble)goal[0], (gdouble)goal[1], (gdouble)goal[2]);
	g_assert_true(lrg_scripting_load_string(scripting, "fly", code, &error));
	g_assert_no_error(error);
	g_assert_true(global_boolean(f, owner, "started"));
	g_assert_true(global_boolean(f, owner, "flying"));

	/* a window's idle keyboard every frame does not stop the flight;
	 * where it ends (before the short default Levitate wears off) */
	for (i = 0; i < 600 && global_boolean(f, owner, "flying"); i++) {
		lf_session_set_player_input(session, NULL);
		lf_session_step(session, 1.0 / 60.0);
		g_assert_true(lrg_scripting_load_string(scripting, "check", "flying = lf.player.flying()\n",
		                                        &error));
		g_assert_no_error(error);
	}
	lf_session_get_player_position(session, feet);
	g_assert_false(global_boolean(f, owner, "flying"));
	g_assert_true(lf_effect_manager_has_flag(effects, LF_ENTITY_EFFECT_FLAGS_LEVITATING));
	g_assert_cmpfloat(fabsf(feet[0] - goal[0]), <, 0.5f);
	g_assert_cmpfloat(fabsf(feet[1] - goal[1]), <, 0.5f);
	g_assert_cmpfloat(fabsf(feet[2] - goal[2]), <, 0.5f);

	/* stop() ends a flight in progress */
	g_clear_pointer(&code, g_free);
	code = g_strdup_printf("lf.player.fly_to(%f, %f, %f)\n"
	                       "lf.player.stop()\n"
	                       "flying = lf.player.flying()\n",
	                       (gdouble)start[0], (gdouble)(start[1] + 2.0f), (gdouble)start[2]);
	g_assert_true(lrg_scripting_load_string(scripting, "stop", code, &error));
	g_assert_no_error(error);
	g_assert_false(global_boolean(f, owner, "flying"));

	/* into the ground: no route */
	g_clear_pointer(&code, g_free);
	code = g_strdup_printf("routed = lf.player.fly_to(%f, %f, %f)\n", (gdouble)start[0],
	                       (gdouble)(start[1] - 50.0f), (gdouble)start[2]);
	g_assert_true(lrg_scripting_load_string(scripting, "buried", code, &error));
	g_assert_no_error(error);
	g_assert_false(global_boolean(f, owner, "routed"));
}

/* --- lf.ui and lf.test.screenshot need the game's window --- */

static void
test_ui_without_game(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *owner = NULL;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	lf_mod_host_set_session(f->host, f->session);

	/* argument checks first, then "needs a running game" (headless) */
	owner = load_lua(f, "nogame.lua",
		"local ok, err = pcall(lf.ui.open, 'inventory')\n"
		"no_game = not ok and tostring(err):find('running game') ~= nil\n"
		"bad_kind = not pcall(lf.ui.open, 'dragon')\n"
		"loot_refused = not pcall(lf.ui.open, 'loot')\n"
		"bad_arity = not pcall(lf.ui.any_open, 1)\n"
		"no_close = not pcall(lf.ui.close, 'pause')\n"
		"no_query = not pcall(lf.ui.is_open, 'pause') and not pcall(lf.ui.any_open)\n"
		"empty_path = not pcall(lf.test.screenshot, '')\n"
		"no_shot = not pcall(lf.test.screenshot, 'x.png')\n"
		"no_done = not pcall(lf.test.screenshot_done)\n");
	g_assert_true(global_boolean(f, owner, "no_game"));
	g_assert_true(global_boolean(f, owner, "bad_kind"));
	g_assert_true(global_boolean(f, owner, "loot_refused"));
	g_assert_true(global_boolean(f, owner, "bad_arity"));
	g_assert_true(global_boolean(f, owner, "no_close"));
	g_assert_true(global_boolean(f, owner, "no_query"));
	g_assert_true(global_boolean(f, owner, "empty_path"));
	g_assert_true(global_boolean(f, owner, "no_shot"));
	g_assert_true(global_boolean(f, owner, "no_done"));
	/* a failed lf.ui call is a script error, never a quit */
	g_assert_cmpint(quit_code(f->session), ==, -1);
}

/*
 * Every tests/play and tests/window script must at least compile: make
 * test-play and make test-window need real data (and the latter a
 * display), so this is the hermetic guard against syntax errors.  Runs
 * from the source root (make tests' working directory).
 */
static void
test_play_scripts_compile(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar *const dirs[] = { "tests/play", "tests/window" };
	g_autoptr(LrgScripting) lua = NULL;
	const gchar *name;
	guint compiled;
	guint d;

	(void)f;
	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	if (!g_file_test("tests/play", G_FILE_TEST_IS_DIR)) {
		g_test_skip("tests/play not found (run from the source root)");
		return;
	}

	lua = lrg_scripting_manager_create_context(lrg_scripting_manager_get_default(),
	                                           LRG_SCRIPT_LANGUAGE_LUA);
	/* the headless play-throughs and the windowed checks (make test-window) */
	for (d = 0; d < G_N_ELEMENTS(dirs); d++) {
		g_autoptr(GDir) dir = NULL;

		dir = g_dir_open(dirs[d], 0, NULL);
		g_assert_nonnull(dir);
		compiled = 0;
		while ((name = g_dir_read_name(dir)) != NULL) {
			g_autoptr(GError) error = NULL;
			g_autofree gchar *code = NULL;

			if (!g_str_has_suffix(name, ".lua"))
				continue;
			/* loadfile() compiles without running the script */
			code = g_strdup_printf("local chunk, err = loadfile([[%s/%s]])\n"
			                       "if not chunk then error(err) end\n", dirs[d], name);
			if (!lrg_scripting_load_string(lua, name, code, &error))
				g_error("%s/%s does not compile: %s", dirs[d], name, error->message);
			compiled++;
		}
		g_assert_cmpuint(compiled, >=, 1);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	guint i;

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/script-play/load/errors", Fixture, NULL,
	           fixture_setup, test_load_errors, fixture_teardown);
	g_test_add("/script-play/load/session-discovery", Fixture, NULL,
	           fixture_setup, test_session_discovery, fixture_teardown);
	for (i = 0; i < G_N_ELEMENTS(backends); i++) {
		g_autofree gchar *path = NULL;

		path = g_strdup_printf("/script-play/backend/%s", backends[i].name);
		g_test_add(path, Fixture, &backends[i], fixture_setup, test_backend, fixture_teardown);
	}
	g_test_add("/script-play/test/assert", Fixture, NULL,
	           fixture_setup, test_assert, fixture_teardown);
	g_test_add("/script-play/test/quit-and-counters", Fixture, NULL,
	           fixture_setup, test_quit_and_counters, fixture_teardown);
	g_test_add("/script-play/player/bare-session", Fixture, NULL,
	           fixture_setup, test_player, fixture_teardown);
	g_test_add("/script-play/world/without-world", Fixture, NULL,
	           fixture_setup, test_world_without_world, fixture_teardown);
	g_test_add("/script-play/world/synthetic-dungeon", Fixture, NULL,
	           fixture_setup, test_world_synthetic, fixture_teardown);
	g_test_add("/script-play/player/input-survives-frames", Fixture, NULL,
	           fixture_setup, test_player_input_survives_frames, fixture_teardown);
	g_test_add("/script-play/player/fly-to", Fixture, NULL,
	           fixture_setup, test_player_fly_to, fixture_teardown);
	g_test_add("/script-play/ui/without-game", Fixture, NULL,
	           fixture_setup, test_ui_without_game, fixture_teardown);
	g_test_add("/script-play/play/scripts-compile", Fixture, NULL,
	           fixture_setup, test_play_scripts_compile, fixture_teardown);
	return g_test_run();
}
