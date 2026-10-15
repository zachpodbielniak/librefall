/*
 * test-mods.c - LfModHost and LfScriptApi tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Mods are written into the isolated $XDG_DATA_HOME/librefall/mods of each
 * test (G_TEST_OPTION_ISOLATE_DIRS), so nothing touches the real home.
 * Every scripting backend libregnum was built with runs a real script mod
 * that registers lf.on() handlers; backends missing from the build are
 * skipped with a reason, and the compile-time LRG_HAS_* flags are checked
 * against what the linked libregnum reports.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "fixtures/lf-test-data.h"

typedef struct {
	LfConfig  *config;
	LfHookBus *hooks;
	LfVfs     *vfs;
	LfModHost *host;
	gint64     mods_loaded_count;
	guint      mods_loaded_emits;
} Fixture;

/* --- helpers --- */

static gchar *
mods_dir(void)
{
	return g_build_filename(g_get_user_data_dir(), "librefall", "mods", NULL);
}

/* writes @contents to @root/@relative, creating directories */
static gchar *
write_file(
	const gchar *root,
	const gchar *relative,
	const gchar *contents
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	gchar *path;

	path = g_build_filename(root, relative, NULL);
	dir = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, contents, -1, &error));
	g_assert_no_error(error);
	return path;
}

/* writes a mod folder with a manifest and an optional entry file */
static void
write_mod(
	const gchar *root,
	const gchar *id,
	const gchar *manifest,
	const gchar *entry_name,
	const gchar *entry_source
){
	g_autofree gchar *mod_root = NULL;
	g_autofree gchar *manifest_path = NULL;

	mod_root = g_build_filename(root, id, NULL);
	manifest_path = write_file(mod_root, "mod.yaml", manifest);
	if (entry_name != NULL) {
		g_autofree gchar *entry_path = NULL;

		entry_path = write_file(mod_root, entry_name, entry_source);
	}
}

/* a data mod with optional dependency list and one override file */
static void
write_data_mod(
	const gchar *root,
	const gchar *id,
	const gchar *dependencies,
	const gchar *override_file
){
	g_autofree gchar *manifest = NULL;

	manifest = g_strdup_printf("id: %s\nname: %s\nversion: 1.2.3\ntype: data\n"
	                           "data_path: data\ndependencies: [%s]\n",
	                           id, id, dependencies != NULL ? dependencies : "");
	write_mod(root, id, manifest, NULL, NULL);
	if (override_file != NULL) {
		g_autofree gchar *data_root = NULL;
		g_autofree gchar *path = NULL;

		data_root = g_strdup_printf("%s/%s/data", root, id);
		path = write_file(data_root, override_file, id);
	}
}

static gboolean
count_mods_loaded(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;

	f = (Fixture *)user_data;
	f->mods_loaded_count = lf_hook_event_get_int(event, "count", -1);
	f->mods_loaded_emits++;
	return FALSE;
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *arena2 = NULL;

	(void)data;
	arena2 = g_build_filename(g_get_user_data_dir(), "ARENA2", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0700), ==, 0);

	f->config = lf_config_new();
	f->hooks = lf_hook_bus_new();
	f->vfs = lf_vfs_new(arena2);
	f->host = lf_mod_host_new(f->config, f->hooks, f->vfs);
	f->mods_loaded_count = -1;
	f->mods_loaded_emits = 0;
	lf_hook_bus_connect_full(f->hooks, LF_HOOK_MODS_LOADED, "test", count_mods_loaded, f, NULL, 0);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->host);
	g_clear_object(&f->vfs);
	g_clear_object(&f->hooks);
	g_clear_object(&f->config);
}

static void
assert_state(
	Fixture     *f,
	const gchar *mod_id,
	const gchar *expected
){
	const gchar *state;

	state = NULL;
	g_assert_true(lf_mod_host_get_mod_info(f->host, mod_id, NULL, NULL, &state, NULL));
	g_assert_cmpstr(state, ==, expected);
}

/* index of @id in a NULL-terminated list, or -1 */
static gint
index_of(
	gchar       **ids,
	const gchar  *id
){
	gint i;

	for (i = 0; ids[i] != NULL; i++) {
		if (g_strcmp0(ids[i], id) == 0)
			return i;
	}
	return -1;
}

/* --- discovery, order, disabled, search paths --- */

static void
test_discovery_order(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *user = NULL;
	g_autofree gchar *extra = NULL;
	g_autofree gchar *version = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) ids = NULL;
	g_auto(GStrv) paths = NULL;
	const gchar *mod_version;
	const gchar *mod_type;
	GLogLevelFlags fatal_mask;

	(void)data;
	user = mods_dir();
	extra = g_build_filename(g_get_user_data_dir(), "extra-mods", NULL);

	/* alpha needs zeta, so zeta loads first despite sorting later */
	write_data_mod(user, "alpha", "zeta", NULL);
	write_data_mod(user, "zeta", NULL, NULL);
	write_data_mod(user, "gamma", NULL, NULL);
	/* a configured search path, and a duplicate id the user dir shadows */
	write_data_mod(extra, "extra", NULL, NULL);
	write_data_mod(extra, "zeta", "does-not-exist", NULL);

	g_assert_true(lf_config_set_from_string(f->config, "mods.search-paths", extra, &error));
	g_assert_true(lf_config_set_from_string(f->config, "mods.disabled", "gamma", &error));
	g_assert_no_error(error);

	paths = lf_mod_host_get_search_paths(f->host);
	g_assert_cmpuint(g_strv_length(paths), ==, 2);
	g_assert_cmpstr(paths[0], ==, user);
	g_assert_cmpstr(paths[1], ==, extra);

	/* libregnum warns about the shadowed duplicate; the warning is the
	 * expected outcome here, not a test failure (g_test_expect_message()
	 * cannot be used: libregnum also logs at INFO level meanwhile) */
	fatal_mask = g_log_set_always_fatal((GLogLevelFlags)(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL));
	g_assert_cmpuint(lf_mod_host_discover(f->host, &error), ==, 4);
	g_log_set_always_fatal(fatal_mask);
	g_assert_no_error(error);
	ids = lf_mod_host_list_mods(f->host);
	g_assert_cmpint(index_of(ids, "zeta"), <, index_of(ids, "alpha"));
	g_assert_cmpint(index_of(ids, "extra"), >=, 0);

	g_assert_true(lf_mod_host_load_all(f->host, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mod_host_get_loaded_count(f->host), ==, 3);
	g_assert_true(lf_mod_host_is_loaded(f->host, "alpha"));
	g_assert_true(lf_mod_host_is_loaded(f->host, "extra"));
	g_assert_false(lf_mod_host_is_loaded(f->host, "gamma"));
	assert_state(f, "gamma", "disabled");
	assert_state(f, "zeta", "loaded");

	g_assert_true(lf_mod_host_get_mod_info(f->host, "alpha", &mod_version, &mod_type, NULL, NULL));
	g_assert_cmpstr(mod_version, ==, "1.2.3");
	g_assert_cmpstr(mod_type, ==, "data");
	g_assert_false(lf_mod_host_get_mod_info(f->host, "nope", NULL, NULL, NULL, NULL));

	/* mods-loaded fired once with the number of loaded mods */
	g_assert_cmpuint(f->mods_loaded_emits, ==, 1);
	g_assert_cmpint(f->mods_loaded_count, ==, 3);
}

static void
test_mods_disabled_globally(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *user = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	user = mods_dir();
	write_data_mod(user, "alpha", NULL, NULL);
	g_assert_true(lf_config_set_from_string(f->config, "mods.enabled", "false", &error));

	g_assert_cmpuint(lf_mod_host_discover(f->host, &error), ==, 1);
	g_assert_true(lf_mod_host_load_all(f->host, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mod_host_get_loaded_count(f->host), ==, 0);
	g_assert_cmpuint(f->mods_loaded_emits, ==, 1);
	g_assert_cmpint(f->mods_loaded_count, ==, 0);
}

/* --- VFS overlays --- */

static void
test_overlays(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *user = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *contents = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *owner;

	(void)data;
	user = mods_dir();
	/* both override the same texture; "later" loads after "base" */
	write_data_mod(user, "base", NULL, "textures/TEXTURE.210/3-0.png");
	write_data_mod(user, "later", "base", "textures/TEXTURE.210/3-0.png");
	write_data_mod(user, "nodata", NULL, NULL);

	lf_mod_host_discover(f->host, &error);
	g_assert_true(lf_mod_host_load_all(f->host, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_vfs_get_overlay_count(f->vfs), ==, 2);

	owner = NULL;
	found = lf_vfs_find_override(f->vfs, "textures/texture.210/3-0.png", &owner);
	g_assert_nonnull(found);
	g_assert_cmpstr(owner, ==, "later");
	g_assert_true(g_file_get_contents(found, &contents, NULL, NULL));
	g_assert_cmpstr(contents, ==, "later");

	/* unloading removes exactly that mod's overlay */
	g_assert_true(lf_mod_host_unload_mod(f->host, "later"));
	g_assert_false(lf_mod_host_unload_mod(f->host, "later"));
	g_assert_cmpuint(lf_vfs_get_overlay_count(f->vfs), ==, 1);
	g_clear_pointer(&found, g_free);
	found = lf_vfs_find_override(f->vfs, "textures/TEXTURE.210/3-0.png", &owner);
	g_assert_nonnull(found);
	g_assert_cmpstr(owner, ==, "base");

	lf_mod_host_unload_all(f->host);
	g_assert_cmpuint(lf_vfs_get_overlay_count(f->vfs), ==, 0);
	g_assert_cmpuint(lf_mod_host_get_loaded_count(f->host), ==, 0);
}

/* --- failures --- */

static void
test_failure_isolation(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *user = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *failures;
	const gchar *mod_error;
	guint i;

	(void)data;
	user = mods_dir();
	write_data_mod(user, "good", NULL, NULL);
	write_data_mod(user, "needs-missing", "nope", NULL);
	write_data_mod(user, "needs-broken", "missing-entry", NULL);
	write_mod(user, "broken-manifest", "name: no id here\n", NULL, NULL);
	write_mod(user, "missing-entry", "id: missing-entry\ntype: script\nentry_point: absent.lua\n",
	          NULL, NULL);
	write_mod(user, "unknown-language",
	          "id: unknown-language\ntype: script\nentry_point: main.cobol\n",
	          "main.cobol", "DISPLAY 'HELLO'.\n");

	g_assert_cmpuint(lf_mod_host_discover(f->host, &error), ==, 6);
	g_assert_false(lf_mod_host_load_all(f->host, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "5 mod(s) failed"));

	/* one failure per broken mod, each naming its mod */
	failures = lf_mod_host_get_failures(f->host);
	g_assert_cmpuint(failures->len, ==, 5);
	for (i = 0; i < failures->len; i++)
		g_assert_error((GError *)g_ptr_array_index(failures, i), LF_ERROR, LF_ERROR_FAILED);

	g_assert_true(lf_mod_host_is_loaded(f->host, "good"));
	g_assert_cmpint(f->mods_loaded_count, ==, 1);
	assert_state(f, "needs-missing", "failed");
	assert_state(f, "broken-manifest", "failed");
	assert_state(f, "unknown-language", "failed");
	g_assert_true(lf_mod_host_get_mod_info(f->host, "missing-entry", NULL, NULL, NULL, &mod_error));
	g_assert_nonnull(strstr(mod_error, "Entry point not found"));
	g_assert_true(lf_mod_host_get_mod_info(f->host, "needs-broken", NULL, NULL, NULL, &mod_error));
	g_assert_nonnull(strstr(mod_error, "missing-entry"));
}

/*
 * Backends absent from this libregnum build must be reported as such,
 * never skipped silently.  When every backend is built there is nothing
 * to provoke, which the test says.
 */
static void
test_missing_backend_reported(
	Fixture       *f,
	gconstpointer  data
){
	static const struct {
		LrgScriptLanguage  language;
		const gchar       *file;
	} probes[] = {
		{ LRG_SCRIPT_LANGUAGE_LUA, "main.lua" },
		{ LRG_SCRIPT_LANGUAGE_PYTHON, "main.py" },
		{ LRG_SCRIPT_LANGUAGE_GJS, "main.js" },
		{ LRG_SCRIPT_LANGUAGE_CRISPY, "main.c" }
	};
	LrgScriptingManager *manager;
	g_autofree gchar *user = NULL;
	g_autoptr(GError) error = NULL;
	guint missing;
	guint i;

	(void)data;
	manager = lrg_scripting_manager_get_default();
	user = mods_dir();
	missing = 0;
	for (i = 0; i < G_N_ELEMENTS(probes); i++) {
		g_autofree gchar *id = NULL;
		g_autofree gchar *manifest = NULL;

		if (lrg_scripting_manager_is_available(manager, probes[i].language))
			continue;
		id = g_strdup_printf("needs-%u", i);
		manifest = g_strdup_printf("id: %s\ntype: script\nentry_point: %s\n", id, probes[i].file);
		write_mod(user, id, manifest, probes[i].file, "\n");
		missing++;
	}
	if (missing == 0) {
		g_test_skip("every scripting backend is built; no missing backend to report");
		return;
	}

	lf_mod_host_discover(f->host, &error);
	g_assert_false(lf_mod_host_load_all(f->host, &error));
	g_assert_cmpuint(lf_mod_host_get_failures(f->host)->len, ==, missing);
	for (i = 0; i < missing; i++) {
		GError *failure;

		failure = (GError *)g_ptr_array_index(lf_mod_host_get_failures(f->host), i);
		g_assert_nonnull(strstr(failure->message, "not available in this build"));
	}
}

/* --- script backends --- */

static const gchar lua_mod[] =
	"teleport_ok = pcall(lf.teleport, 'Daggerfall')\n"
	"version = lf.version()\n"
	"lf.on('location-enter', 'on_enter')\n"
	"lf.on('chat-command', 'on_chat', -5)\n"
	"lf.on('travel-request', 'on_travel')\n"
	"local dropped = lf.on('startup', 'on_enter')\n"
	"off_ok = lf.off(dropped)\n"
	"off_foreign = lf.off(1)\n"
	"function on_enter(ev)\n"
	"  ev:set('seen', 'lua')\n"
	"  ev:set('echo', ev:get('location-name'))\n"
	"  ev:set('hook-name', ev:hook())\n"
	"  lf.config_set('video.target-fps', 30)\n"
	"  lf.log('entered', ev:get('location-name'))\n"
	"end\n"
	"function on_chat(ev) return ev:get('command') == 'ping' end\n"
	"function on_travel(ev) return 'deny' end\n";

static const gchar python_mod[] =
	"lf.on('location-enter', 'on_enter')\n"
	"lf.on('chat-command', 'on_chat', -5)\n"
	"lf.on('travel-request', 'on_travel')\n"
	"def on_enter(ev):\n"
	"    ev.set('seen', 'python')\n"
	"    ev.set('echo', ev.get('location-name'))\n"
	"    ev.set('hook-name', ev.hook())\n"
	"    lf.config_set('video.target-fps', 30)\n"
	"def on_chat(ev):\n"
	"    return ev.get('command') == 'ping'\n"
	"def on_travel(ev):\n"
	"    return 'deny'\n";

static const gchar gjs_mod[] =
	"lf.on('location-enter', 'on_enter');\n"
	"lf.on('chat-command', 'on_chat', -5);\n"
	"lf.on('travel-request', 'on_travel');\n"
	"function on_enter(hook) {\n"
	"    lf.event_set('seen', 'gjs');\n"
	"    lf.event_set('echo', lf.event_get('location-name'));\n"
	"    lf.event_set('hook-name', hook);\n"
	"    lf.config_set('video.target-fps', 30);\n"
	"}\n"
	"function on_chat(hook) { return lf.event_get('command') === 'ping'; }\n"
	"function on_travel(hook) { return 'deny'; }\n";

static const gchar crispy_mod[] =
	"#include <librefall/librefall.h>\n"
	"#include <libregnum.h>\n"
	"\n"
	"static gboolean\n"
	"call_on(struct _LrgScripting *s, const gchar *hook, const gchar *fn,\n"
	"        gint64 priority, GError **error)\n"
	"{\n"
	"\tGValue args[3] = { G_VALUE_INIT, G_VALUE_INIT, G_VALUE_INIT };\n"
	"\tgboolean ok;\n"
	"\tguint i;\n"
	"\n"
	"\tg_value_init(&args[0], G_TYPE_STRING);\n"
	"\tg_value_set_string(&args[0], hook);\n"
	"\tg_value_init(&args[1], G_TYPE_STRING);\n"
	"\tg_value_set_string(&args[1], fn);\n"
	"\tg_value_init(&args[2], G_TYPE_INT64);\n"
	"\tg_value_set_int64(&args[2], priority);\n"
	"\tok = lrg_scripting_native_call_host(s, \"lf_on\", 3, args, NULL, error);\n"
	"\tfor (i = 0; i < 3; i++)\n"
	"\t\tg_value_unset(&args[i]);\n"
	"\treturn ok;\n"
	"}\n"
	"\n"
	"static gboolean\n"
	"on_start(LfHookEvent *event, gpointer data)\n"
	"{\n"
	"\t(void)event;\n"
	"\t(void)data;\n"
	"\treturn FALSE;\n"
	"}\n"
	"\n"
	"G_MODULE_EXPORT gboolean\n"
	"lrg_mod_init(struct _LrgScripting *s, guint n, const GValue *a, GValue *r, GError **error)\n"
	"{\n"
	"\tGValue bus = G_VALUE_INIT;\n"
	"\n"
	"\t(void)n;\n"
	"\t(void)a;\n"
	"\t(void)r;\n"
	"\tif (!call_on(s, \"location-enter\", \"on_enter\", 0, error) ||\n"
	"\t    !call_on(s, \"chat-command\", \"on_chat\", -5, error) ||\n"
	"\t    !call_on(s, \"travel-request\", \"on_travel\", 0, error))\n"
	"\t\treturn FALSE;\n"
	"\t/* the C API without an owner: the host's default owner applies */\n"
	"\tif (!lrg_scripting_native_call_host(s, \"lf_hooks\", 0, NULL, &bus, error))\n"
	"\t\treturn FALSE;\n"
	"\tlf_hook_bus_connect(LF_HOOK_BUS(g_value_get_object(&bus)), LF_HOOK_STARTUP,\n"
	"\t                    on_start, NULL, NULL, 0);\n"
	"\tg_value_unset(&bus);\n"
	"\treturn TRUE;\n"
	"}\n"
	"\n"
	"G_MODULE_EXPORT gboolean\n"
	"on_enter(struct _LrgScripting *s, guint n, const GValue *a, GValue *r, GError **error)\n"
	"{\n"
	"\tLfHookEvent *event;\n"
	"\tGValue args[2] = { G_VALUE_INIT, G_VALUE_INIT };\n"
	"\tgboolean ok;\n"
	"\n"
	"\t(void)n;\n"
	"\t(void)r;\n"
	"\tevent = LF_HOOK_EVENT(g_value_get_object(&a[0]));\n"
	"\tlf_hook_event_set_string(event, \"seen\", \"crispy\");\n"
	"\tlf_hook_event_set_string(event, \"echo\",\n"
	"\t                         lf_hook_event_get_string(event, \"location-name\"));\n"
	"\tlf_hook_event_set_string(event, \"hook-name\", \"location-enter\");\n"
	"\tg_value_init(&args[0], G_TYPE_STRING);\n"
	"\tg_value_set_string(&args[0], \"video.target-fps\");\n"
	"\tg_value_init(&args[1], G_TYPE_INT64);\n"
	"\tg_value_set_int64(&args[1], 30);\n"
	"\tok = lrg_scripting_native_call_host(s, \"lf_config_set\", 2, args, NULL, error);\n"
	"\tg_value_unset(&args[0]);\n"
	"\tg_value_unset(&args[1]);\n"
	"\treturn ok;\n"
	"}\n"
	"\n"
	"G_MODULE_EXPORT gboolean\n"
	"on_chat(struct _LrgScripting *s, guint n, const GValue *a, GValue *r, GError **error)\n"
	"{\n"
	"\tLfHookEvent *event;\n"
	"\n"
	"\t(void)s;\n"
	"\t(void)n;\n"
	"\t(void)error;\n"
	"\tevent = LF_HOOK_EVENT(g_value_get_object(&a[0]));\n"
	"\tg_value_init(r, G_TYPE_BOOLEAN);\n"
	"\tg_value_set_boolean(r, g_strcmp0(lf_hook_event_get_string(event, \"command\"), \"ping\") == 0);\n"
	"\treturn TRUE;\n"
	"}\n"
	"\n"
	"G_MODULE_EXPORT gboolean\n"
	"on_travel(struct _LrgScripting *s, guint n, const GValue *a, GValue *r, GError **error)\n"
	"{\n"
	"\t(void)s;\n"
	"\t(void)n;\n"
	"\t(void)a;\n"
	"\t(void)error;\n"
	"\tg_value_init(r, G_TYPE_STRING);\n"
	"\tg_value_set_static_string(r, \"deny\");\n"
	"\treturn TRUE;\n"
	"}\n";

typedef struct {
	const gchar       *name;      /* also the value the mod stores in "seen" */
	LrgScriptLanguage  language;
	const gchar       *entry;
	const gchar       *source;
	gboolean           built;     /* LRG_HAS_* at compile time */
} Backend;

static const Backend backends[] = {
	{ "lua", LRG_SCRIPT_LANGUAGE_LUA, "main.lua", lua_mod,
#ifdef LRG_HAS_LUAJIT
	  TRUE
#else
	  FALSE
#endif
	},
	{ "python", LRG_SCRIPT_LANGUAGE_PYTHON, "main.py", python_mod,
#ifdef LRG_HAS_PYTHON
	  TRUE
#else
	  FALSE
#endif
	},
	{ "gjs", LRG_SCRIPT_LANGUAGE_GJS, "main.js", gjs_mod,
#ifdef LRG_HAS_GJS
	  TRUE
#else
	  FALSE
#endif
	},
	{ "crispy", LRG_SCRIPT_LANGUAGE_CRISPY, "main.c", crispy_mod,
#ifdef LRG_HAS_CRISPY
	  TRUE
#else
	  FALSE
#endif
	}
};

/* emits location-enter, chat-command and travel-request at the mod */
static void
exercise_handlers(
	Fixture     *f,
	const gchar *backend
){
	g_autoptr(LfHookEvent) enter = NULL;
	g_autoptr(LfHookEvent) ping = NULL;
	g_autoptr(LfHookEvent) pong = NULL;
	g_autoptr(LfHookEvent) travel = NULL;
	g_autofree gchar *fps = NULL;

	/* broadcast: the handler sees the fields and may add its own */
	enter = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);
	lf_hook_event_set_string(enter, "location-name", "Daggerfall");
	lf_hook_event_set_string(enter, "region-name", "Daggerfall");
	lf_hook_bus_emit(f->hooks, enter);
	g_assert_cmpstr(lf_hook_event_get_string(enter, "seen"), ==, backend);
	g_assert_cmpstr(lf_hook_event_get_string(enter, "echo"), ==, "Daggerfall");
	g_assert_cmpstr(lf_hook_event_get_string(enter, "hook-name"), ==, "location-enter");
	fps = lf_config_get_value_string(f->config, "video.target-fps");
	g_assert_cmpstr(fps, ==, "30");

	/* consumable: a truthy return consumes */
	ping = lf_hook_event_new(LF_HOOK_CHAT_COMMAND);
	lf_hook_event_set_string(ping, "command", "ping");
	g_assert_true(lf_hook_bus_emit(f->hooks, ping));
	pong = lf_hook_event_new(LF_HOOK_CHAT_COMMAND);
	lf_hook_event_set_string(pong, "command", "pong");
	g_assert_false(lf_hook_bus_emit(f->hooks, pong));

	/* decision: returning "deny" votes */
	travel = lf_hook_event_new(LF_HOOK_TRAVEL_REQUEST);
	g_assert_false(lf_hook_bus_emit(f->hooks, travel));
	g_assert_cmpint(lf_hook_event_get_decision(travel), ==, LF_HOOK_DECISION_DENY);
}

static void
test_backend(
	Fixture       *f,
	gconstpointer  data
){
	const Backend *backend;
	g_autofree gchar *user = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *id = NULL;
	g_autoptr(GError) error = NULL;
	gboolean available;

	backend = (const Backend *)data;
	available = lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                               backend->language);
	/* the compile-time flags must describe the linked libregnum */
	g_assert_cmpint(available, ==, backend->built);
	if (!available) {
		g_autofree gchar *reason = NULL;

		reason = g_strdup_printf("the %s scripting backend is not built into libregnum",
		                         backend->name);
		g_test_skip(reason);
		return;
	}

	user = mods_dir();
	id = g_strdup_printf("example-%s", backend->name);
	manifest = g_strdup_printf("id: %s\nversion: 0.1.0\ntype: script\nentry_point: %s\n",
	                           id, backend->entry);
	write_mod(user, id, manifest, backend->entry, backend->source);

	lf_mod_host_discover(f->host, &error);
	g_assert_no_error(error);
	if (!lf_mod_host_load_all(f->host, &error))
		g_error("%s mod failed to load: %s", backend->name, error->message);
	g_assert_nonnull(lf_mod_host_get_scripting(f->host, id));

	exercise_handlers(f, backend->name);

	/* the crispy mod also connected a C handler without an owner */
	if (backend->language == LRG_SCRIPT_LANGUAGE_CRISPY)
		g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 1);

	/* Lua also checks the unavailable calls and lf.off() scoping */
	if (backend->language == LRG_SCRIPT_LANGUAGE_LUA) {
		LrgScripting *scripting;
		GValue value = G_VALUE_INIT;

		scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(f->host, id));
		g_assert_true(lrg_scripting_get_global(scripting, "teleport_ok", &value, NULL));
		g_assert_false(g_value_get_boolean(&value));
		g_value_unset(&value);
		g_assert_true(lrg_scripting_get_global(scripting, "off_ok", &value, NULL));
		g_assert_true(g_value_get_boolean(&value));
		g_value_unset(&value);
		g_assert_true(lrg_scripting_get_global(scripting, "off_foreign", &value, NULL));
		g_assert_false(g_value_get_boolean(&value));
		g_value_unset(&value);
		g_assert_true(lrg_scripting_get_global(scripting, "version", &value, NULL));
		g_assert_cmpstr(g_value_get_string(&value), ==, lf_get_version());
		g_value_unset(&value);
		g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 0);
	}

	/* unloading removes every handler the mod owned */
	g_assert_true(lf_mod_host_unload_mod(f->host, id));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_LOCATION_ENTER), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_CHAT_COMMAND), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_TRAVEL_REQUEST), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_MODS_LOADED), ==, 1);
}

/* a script that fails after lf.on() leaves no handlers behind */
static void
test_failing_script_cleanup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *user = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	user = mods_dir();
	write_mod(user, "boom", "id: boom\ntype: script\nentry_point: main.lua\n", "main.lua",
	          "lf.on('startup', 'h')\nlf.on('location-enter', 'h')\nerror('boom')\n");
	write_data_mod(user, "fine", NULL, "a.txt");

	lf_mod_host_discover(f->host, &error);
	g_assert_false(lf_mod_host_load_all(f->host, &error));
	g_assert_nonnull(strstr(error->message, "boom"));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_STARTUP), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_LOCATION_ENTER), ==, 0);
	g_assert_true(lf_mod_host_is_loaded(f->host, "fine"));
	g_assert_cmpuint(lf_vfs_get_overlay_count(f->vfs), ==, 1);
}

/* the event accessors work outside the mod host, on a PyGObject context */
static void
test_pygobject_api(
	Fixture       *f,
	gconstpointer  data
){
#ifdef LRG_HAS_PYTHON
	g_autoptr(LrgScriptingPyGObject) scripting = NULL;
	g_autoptr(LfScriptApi) api = NULL;
	g_autoptr(LfHookEvent) enter = NULL;
	g_autoptr(GError) error = NULL;
	GValue value = G_VALUE_INIT;

	(void)data;
	scripting = lrg_scripting_pygobject_new();
	api = lf_script_api_new(f->hooks, f->config, "pyg");
	g_assert_true(lf_script_api_install(api, scripting, &error));
	g_assert_no_error(error);
	g_assert_false(lf_script_api_install(api, scripting, &error));
	g_clear_error(&error);
	g_assert_true(lf_script_api_get_scripting(api) == (gpointer)scripting);

	g_assert_true(lrg_scripting_load_string(LRG_SCRIPTING(scripting), "pyg",
		"has_globals = hooks is not None and config is not None\n"
		"lf.on('location-enter', 'on_enter')\n"
		"def on_enter(ev):\n"
		"    ev.set('seen', 'pygobject:' + lf.mod_id())\n", &error));
	g_assert_no_error(error);
	g_assert_true(lrg_scripting_get_global(LRG_SCRIPTING(scripting), "has_globals", &value, NULL));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);

	enter = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);
	lf_hook_bus_emit(f->hooks, enter);
	g_assert_cmpstr(lf_hook_event_get_string(enter, "seen"), ==, "pygobject:pyg");
	g_assert_null(lf_script_api_get_current_event());

	g_assert_cmpuint(lf_hook_bus_disconnect_owner(f->hooks, "pyg"), >, 0);
#else
	(void)f;
	(void)data;
	g_test_skip("the python scripting backend (PyGObject) is not built into libregnum");
#endif
}

/* --- game calls: teleport, spawn_flat, set_camera_mode --- */

static const gchar lua_game_mod[] =
	"before_ok = pcall(lf.set_camera_mode, 'free')\n"
	"lf.on('world-ready', 'on_ready')\n"
	"function on_ready(ev)\n"
	"  cam_ok = lf.set_camera_mode('third-person')\n"
	"  bad_mode_ok = pcall(lf.set_camera_mode, 'sideways')\n"
	"  tp_ok = lf.teleport(1, 2.5, -3)\n"
	"  bad_tp_ok = pcall(lf.teleport, 'Daggerfall')\n"
	"  flat = lf.spawn_flat(504, 0, 4, 5, 6)\n"
	"end\n";

static gboolean
lua_global_bool(
	LrgScripting *scripting,
	const gchar  *name
){
	GValue value = G_VALUE_INIT;
	gboolean result;

	g_assert_true(lrg_scripting_get_global(scripting, name, &value, NULL));
	result = g_value_get_boolean(&value);
	g_value_unset(&value);
	return result;
}

static void
test_game_calls(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *user = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfGame) game = NULL;
	g_autoptr(LfHookEvent) ready = NULL;
	LrgScripting *scripting;
	GValue value = G_VALUE_INIT;
	gfloat p[3];
	guint archive;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	user = mods_dir();
	write_mod(user, "game-calls", "id: game-calls\nversion: 0.1.0\ntype: script\n"
	          "entry_point: main.lua\n", "main.lua", lua_game_mod);
	lf_mod_host_discover(f->host, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_load_all(f->host, &error));
	g_assert_no_error(error);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(f->host, "game-calls"));

	/* without a running game the calls fail cleanly */
	g_assert_false(lua_global_bool(scripting, "before_ok"));

	root = g_dir_make_tmp("lf-mods-game-XXXXXX", &error);
	g_assert_no_error(error);
	arena2 = lf_td_make_arena2(root);
	vfs = lf_vfs_new(arena2);
	assets = lf_assets_new(vfs, f->hooks);
	scene = lf_scene_new(assets, f->hooks);
	game = lf_game_new(f->config, f->hooks, scene, "Mods");

	/* what LfGame's world state emits once the scene is up */
	ready = lf_hook_event_new(LF_HOOK_WORLD_READY);
	lf_hook_event_set_string(ready, "title", "Mods");
	lf_hook_event_set_object(ready, "game", G_OBJECT(game));
	lf_hook_bus_emit(f->hooks, ready);

	g_assert_true(lua_global_bool(scripting, "cam_ok"));
	g_assert_false(lua_global_bool(scripting, "bad_mode_ok"));
	g_assert_cmpint(lf_camera_rig_get_mode(lf_game_get_rig(game)), ==, LF_CAMERA_MODE_THIRD_PERSON);

	g_assert_true(lua_global_bool(scripting, "tp_ok"));
	g_assert_false(lua_global_bool(scripting, "bad_tp_ok"));
	lf_camera_rig_get_player_position(lf_game_get_rig(game), p);
	g_assert_cmpfloat_with_epsilon(p[0], 1.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(p[1], 2.5f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(p[2], -3.0f, 1e-5f);

	g_assert_true(lrg_scripting_get_global(scripting, "flat", &value, NULL));
	g_assert_cmpint((gint)g_value_get_int64(&value), ==, 0);
	g_value_unset(&value);
	g_assert_cmpuint(lf_scene_get_flat_count(scene), ==, 1);
	g_assert_true(lf_scene_get_flat(scene, 0, &archive, NULL, NULL));
	g_assert_cmpuint(archive, ==, 504);

	g_assert_true(lf_mod_host_unload_mod(f->host, "game-calls"));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_WORLD_READY), ==, 0);
	lf_td_rm_rf(root);
}

gint
main(
	gint    argc,
	gchar **argv
){
	guint i;

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/mods/host/discovery-order", Fixture, NULL,
	           fixture_setup, test_discovery_order, fixture_teardown);
	g_test_add("/mods/host/disabled-globally", Fixture, NULL,
	           fixture_setup, test_mods_disabled_globally, fixture_teardown);
	g_test_add("/mods/host/overlays", Fixture, NULL,
	           fixture_setup, test_overlays, fixture_teardown);
	g_test_add("/mods/host/failure-isolation", Fixture, NULL,
	           fixture_setup, test_failure_isolation, fixture_teardown);
	g_test_add("/mods/host/missing-backend", Fixture, NULL,
	           fixture_setup, test_missing_backend_reported, fixture_teardown);
	g_test_add("/mods/host/failing-script-cleanup", Fixture, NULL,
	           fixture_setup, test_failing_script_cleanup, fixture_teardown);
	for (i = 0; i < G_N_ELEMENTS(backends); i++) {
		g_autofree gchar *path = NULL;

		path = g_strdup_printf("/mods/backend/%s", backends[i].name);
		g_test_add(path, Fixture, &backends[i], fixture_setup, test_backend, fixture_teardown);
	}
	g_test_add("/mods/api/game-calls", Fixture, NULL,
	           fixture_setup, test_game_calls, fixture_teardown);
	g_test_add("/mods/api/pygobject", Fixture, NULL,
	           fixture_setup, test_pygobject_api, fixture_teardown);

	return g_test_run();
}
