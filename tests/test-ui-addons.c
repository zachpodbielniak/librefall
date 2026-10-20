/*
 * test-ui-addons.c - UI addons (M10): event catalogue and bridge,
 * declarative frames, the addon host, lf.ui and saved variables
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: G_TEST_OPTION_ISOLATE_DIRS gives every test its own XDG
 * directories (account variables land there); addons are written into
 * a temporary search path; the UI manager runs without a skin or GPU.
 * Tests that run Lua skip when libregnum was built without it; the
 * game-query test uses the synthetic session world of lf-test-session.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

#include <libregnum.h>
#include <glib/gstdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
	gchar         *root;     /* temporary directory */
	gchar         *addons;   /* search path */
	LfConfig      *config;
	LfHookBus     *hooks;
	LfUiManager   *ui;
	LfUiAddonHost *host;
	GPtrArray     *events;   /* "EVENT:field" strings recorded by the probe */
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	f->root = g_dir_make_tmp("lf-ui-addons-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->addons = g_build_filename(f->root, "addons", NULL);
	g_assert_cmpint(g_mkdir_with_parents(f->addons, 0700), ==, 0);
	f->config = lf_config_new();
	f->hooks = lf_hook_bus_new();
	f->ui = lf_ui_manager_new(f->config, f->hooks);
	f->host = lf_ui_addon_host_new(f->ui, f->config, f->hooks);
	lf_ui_addon_host_add_search_path(f->host, f->addons);
	f->events = g_ptr_array_new_with_free_func(g_free);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->host);
	g_clear_object(&f->ui);
	g_clear_object(&f->hooks);
	g_clear_object(&f->config);
	g_ptr_array_unref(f->events);
	lf_td_rm_rf(f->root);
	g_free(f->addons);
	g_free(f->root);
}

/* TRUE when Lua scripts can run (the test skips otherwise) */
static gboolean
have_lua(void)
{
	if (lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                       LRG_SCRIPT_LANGUAGE_LUA))
		return TRUE;
	g_test_skip("the lua scripting backend is not built into libregnum");
	return FALSE;
}

/* writes @text to <addons>/<dir>/<relative>, creating directories */
static void
write_file(
	Fixture     *f,
	const gchar *dir,
	const gchar *relative,
	const gchar *text
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(f->addons, dir, relative, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_file_set_contents(path, text, -1, &error);
	g_assert_no_error(error);
}

/* a minimal addon manifest; @ui_body is the indented ui: section */
static void
write_addon(
	Fixture     *f,
	const gchar *id,
	const gchar *ui_body
){
	g_autofree gchar *text = NULL;

	text = g_strdup_printf("id: %s\nname: \"%s addon\"\nversion: \"1.0\"\n%s%s", id, id,
	                       ui_body != NULL ? "ui:\n" : "", ui_body != NULL ? ui_body : "");
	write_file(f, id, "mod.yaml", text);
}

/* a C probe frame that records every registered event it receives */
static void
probe_on_event(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	Fixture *f;
	const gchar *addon;

	(void)frame;
	(void)slot;
	f = (Fixture *)user_data;
	addon = lf_hook_event_get_string(args, "addon");
	g_ptr_array_add(f->events, g_strdup_printf("%s:%s", lf_hook_event_get_string(args, "event"),
	                                           addon != NULL ? addon : ""));
}

static LfUiFrame *
add_probe(
	Fixture             *f,
	const gchar * const *events
){
	LfUiFrame *probe;
	g_autoptr(GError) error = NULL;
	guint i;

	probe = lf_ui_manager_create_frame(f->ui, "Frame", "TestProbe", NULL, "test", &error);
	g_assert_no_error(error);
	for (i = 0; events[i] != NULL; i++)
		lf_ui_frame_register_event(probe, events[i]);
	lf_ui_frame_set_script(probe, LF_UI_SCRIPT_ON_EVENT, probe_on_event, f, NULL);
	return probe;
}

/* the text of a font string by name */
static const gchar *
text_of(
	Fixture     *f,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(f->ui, name);
	g_assert_nonnull(frame);
	g_assert_true(LF_IS_UI_FONT_STRING(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

/* ------------------------------------------------------------------ */
/* a started game on the synthetic world                               */
/* ------------------------------------------------------------------ */

/* the session world with M3 data (items, classes) and a new game started */
static LfSession *
start_world(LfTsWorld *world)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfSession *session;

	lf_ts_world_setup(world);
	lf_tm_add_m3_data(world->arena2);
	saves = g_build_filename(world->root, "saves", NULL);
	g_object_set(world->config, "debug-seed", 7, "saves-dir", saves, NULL);
	session = lf_ts_world_new_session(world);
	options = lf_new_game_options_new_from_config(world->config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	return session;
}

/* ------------------------------------------------------------------ */
/* the event catalogue and bridge                                      */
/* ------------------------------------------------------------------ */

static void
test_catalogue(void)
{
	g_auto(GStrv) names = NULL;
	g_autoptr(LfHookEvent) args = NULL;
	g_autoptr(GError) error = NULL;
	LfHookPoint point;

	names = lf_ui_events_list();
	g_assert_true(g_strv_contains((const gchar * const *)names, "PLAYER_ENTERING_WORLD"));
	g_assert_true(g_strv_contains((const gchar * const *)names, "WINDOW_OPENED"));
	g_assert_true(g_strv_contains((const gchar * const *)names, LF_UI_EVENT_ADDON_LOADED));
	g_assert_true(g_strv_contains((const gchar * const *)names,
	                              LF_UI_EVENT_PLAYER_VITALS_CHANGED));
	g_assert_true(lf_ui_events_is_known("PLAYER_LEVEL_UP"));
	g_assert_false(lf_ui_events_is_known("MYADDON_THING"));

	/* sources and hooks */
	g_assert_cmpint(lf_ui_events_get_source("WINDOW_OPENED"), ==, LF_UI_EVENT_SOURCE_BUILTIN);
	g_assert_cmpint(lf_ui_events_get_source("PLAYER_LEVEL_UP"), ==, LF_UI_EVENT_SOURCE_HOOK);
	g_assert_cmpint(lf_ui_events_get_source(LF_UI_EVENT_ADDON_LOADED), ==,
	                LF_UI_EVENT_SOURCE_ADDON_HOST);
	g_assert_true(lf_ui_events_get_hook("PLAYER_LEVEL_UP", &point));
	g_assert_cmpint(point, ==, LF_HOOK_LEVEL_UP);
	g_assert_false(lf_ui_events_get_hook("WINDOW_OPENED", NULL));
	g_assert_cmpstr(lf_ui_events_for_hook(LF_HOOK_ENTITY_DIED), ==, "ENTITY_DIED");
	g_assert_null(lf_ui_events_for_hook(LF_HOOK_PRE_DRAW));
	g_assert_cmpstr(lf_ui_events_get_fields("WINDOW_OPENED"), ==, "window:string");
	g_assert_nonnull(lf_ui_events_get_description("GAME_SAVED"));
	g_assert_null(lf_ui_events_get_fields("NOPE"));

	/* typed validation */
	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_hook_event_set_int(args, "level", 3);
	lf_hook_event_set_string(args, "event", "PLAYER_LEVEL_UP");
	g_assert_true(lf_ui_events_validate("PLAYER_LEVEL_UP", args, &error));
	g_assert_no_error(error);
	lf_hook_event_set_string(args, "level", "three");
	g_assert_false(lf_ui_events_validate("PLAYER_LEVEL_UP", args, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lf_hook_event_set_int(args, "level", 3);
	lf_hook_event_set_int(args, "levle", 3);
	g_assert_false(lf_ui_events_validate("PLAYER_LEVEL_UP", args, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* an addon's own event passes; doubles accept ints */
	g_assert_true(lf_ui_events_validate("MYADDON_THING", args, NULL));
	g_clear_object(&args);
	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_hook_event_set_int(args, "x", 3);
	g_assert_true(lf_ui_events_validate("DOOR_OPENED", args, NULL));
}

static void
test_bridge(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar *const events[] = { "PLAYER_LEVEL_UP", "ENTITY_DIED", "INVENTORY_CHANGED",
	                                       NULL };
	g_autoptr(LfUiEventBridge) bridge = NULL;
	g_autoptr(LfHookEvent) level = NULL;
	g_autoptr(LfHookEvent) inventory = NULL;
	g_autoptr(LfHookEvent) died = NULL;
	guint handlers;

	(void)data;
	add_probe(f, events);
	handlers = lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_LEVEL_UP);
	bridge = lf_ui_event_bridge_new(f->ui, f->hooks);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_LEVEL_UP), ==, handlers + 1);

	level = lf_hook_event_new(LF_HOOK_LEVEL_UP);
	lf_hook_event_set_int(level, "level", 4);
	lf_hook_bus_emit(f->hooks, level);
	died = lf_hook_event_new(LF_HOOK_ENTITY_DIED);
	lf_hook_event_set_string(died, "name", "Rat");
	lf_hook_bus_emit(f->hooks, died);
	/* a built-in event is not bridged a second time */
	inventory = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_bus_emit(f->hooks, inventory);

	g_assert_cmpuint(f->events->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(f->events, 0), ==, "PLAYER_LEVEL_UP:");
	g_assert_cmpstr(g_ptr_array_index(f->events, 1), ==, "ENTITY_DIED:");
	g_assert_cmpuint(lf_ui_event_bridge_get_fired_count(bridge), ==, 2);
	/* no session: polling does nothing */
	g_assert_cmpuint(lf_ui_event_bridge_poll(bridge), ==, 0);

	/* disposing disconnects */
	g_clear_object(&bridge);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_LEVEL_UP), ==, handlers);
	lf_hook_bus_emit(f->hooks, level);
	g_assert_cmpuint(f->events->len, ==, 2);
}

/* ------------------------------------------------------------------ */
/* declarative frames                                                  */
/* ------------------------------------------------------------------ */

static const gchar layout_text[] =
	"templates:\n"
	"  BarTemplate:\n"
	"    type: Frame\n"
	"    size: [40, 6]\n"
	"    strata: low\n"
	"    children:\n"
	"      - type: Texture\n"
	"        name: $parentFill\n"
	"        all-points: true\n"
	"        color: [1, 0, 0]\n"
	"  LabelledBarTemplate:\n"
	"    inherits: BarTemplate\n"
	"    events: [PLAYER_LEVEL_UP]\n"
	"    children:\n"
	"      - type: FontString\n"
	"        name: $parentLabel\n"
	"        text: \"HP\"\n"
	"        justify: center\n"
	"frames:\n"
	"  - name: TestBar\n"
	"    inherits: LabelledBarTemplate\n"
	"    size: [50, 8]\n"
	"    level: 3\n"
	"    anchors:\n"
	"      - point: bottom-left\n"
	"        relative-to: UIParent\n"
	"        x: 10\n"
	"        y: -10\n"
	"  - name: TestHidden\n"
	"    type: Button\n"
	"    parent: TestBar\n"
	"    shown: false\n"
	"    text: \"Click\"\n"
	"    mouse: true\n";

static void
test_layout(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUiFrame *bar;
	LfUiFrame *fill;
	LfUiFrame *label;
	LfUiFrame *hidden;
	LfUiFrame *made;
	gfloat width;
	gfloat height;
	guint count;

	(void)data;
	g_assert_true(lf_ui_addon_host_load_frames(f->host, "layout-test", layout_text, "layout.yaml",
	                                           &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_addon_host_has_template(f->host, "BarTemplate"));

	/* inheritance: own size wins, strata and children come from templates */
	bar = lf_ui_manager_get_frame(f->ui, "TestBar");
	g_assert_nonnull(bar);
	g_assert_cmpstr(lf_ui_frame_get_owner(bar), ==, "layout-test");
	lf_ui_frame_get_size(bar, &width, &height);
	g_assert_cmpfloat(width, ==, 50.0f);
	g_assert_cmpfloat(height, ==, 8.0f);
	g_assert_cmpint(lf_ui_frame_get_strata(bar), ==, LF_UI_STRATA_LOW);
	g_assert_cmpint(lf_ui_frame_get_level(bar), ==, 3);
	g_assert_true(lf_ui_frame_is_event_registered(bar, "PLAYER_LEVEL_UP"));
	g_assert_cmpuint(lf_ui_frame_get_point_count(bar), ==, 1);
	fill = lf_ui_manager_get_frame(f->ui, "TestBarFill");
	label = lf_ui_manager_get_frame(f->ui, "TestBarLabel");
	g_assert_nonnull(fill);
	g_assert_nonnull(label);
	g_assert_true(lf_ui_frame_get_parent(fill) == bar);
	g_assert_true(LF_IS_UI_TEXTURE(fill));
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(label)), ==, "HP");
	g_assert_cmpint(lf_ui_font_string_get_justify(LF_UI_FONT_STRING(label)), ==,
	                LF_UI_JUSTIFY_CENTER);
	hidden = lf_ui_manager_get_frame(f->ui, "TestHidden");
	g_assert_true(lf_ui_frame_get_parent(hidden) == bar);
	g_assert_false(lf_ui_frame_is_shown(hidden));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(hidden)), ==, "Click");

	/* CreateFrame with a template; unnamed frames get a name */
	made = lf_ui_addon_host_create_frame(f->host, NULL, "MadeBar", NULL, "BarTemplate",
	                                     "layout-test", &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_ui_manager_get_frame(f->ui, "MadeBarFill"));
	g_assert_true(lf_ui_frame_get_parent(made) == lf_ui_manager_get_root(f->ui));
	made = lf_ui_addon_host_create_frame(f->host, "Frame", NULL, bar, NULL, "layout-test", &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_ui_frame_get_name(made));

	/* errors: unknown template, unknown key, template clash, scripts without a context */
	count = lf_ui_manager_get_frame_count(f->ui);
	g_assert_null(lf_ui_addon_host_create_frame(f->host, NULL, "Bad", NULL, "NoSuchTemplate",
	                                            "layout-test", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_ui_addon_host_load_frames(f->host, "other",
		"frames:\n  - name: Typo\n    sise: [1, 2]\n", "typo.yaml", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "sise"));
	g_clear_error(&error);
	g_assert_false(lf_ui_addon_host_load_frames(f->host, "other",
		"templates:\n  BarTemplate:\n    type: Frame\n", "clash.yaml", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_ui_addon_host_load_frames(f->host, "other",
		"templates:\n  LoopA:\n    inherits: LoopB\n  LoopB:\n    inherits: LoopA\n"
		"frames:\n  - name: Loop\n    inherits: LoopA\n", "loop.yaml", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_ui_addon_host_has_template(f->host, "LoopA"));
	g_assert_false(lf_ui_addon_host_load_frames(f->host, "other",
		"frames:\n  - name: Scripted\n    scripts:\n      on-load: Nope\n", "s.yaml", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_false(lf_ui_addon_host_load_frames(f->host, "other",
		"frames:\n  - name: Anchored\n    anchors:\n      - point: center\n"
		"        relative-to: Missing\n", "a.yaml", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_ui_manager_get_frame_count(f->ui), ==, count);
	g_assert_null(lf_ui_manager_get_frame(f->ui, "Anchored"));
}

/* ------------------------------------------------------------------ */
/* the addon host                                                      */
/* ------------------------------------------------------------------ */

static void
test_discover_load(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar *const events[] = { LF_UI_EVENT_ADDON_LOADED, LF_UI_EVENT_ADDON_UNLOADED,
	                                       NULL };
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) ids = NULL;
	g_auto(GStrv) deps = NULL;
	const gchar *title;
	const gchar *message;
	gboolean lod;

	(void)data;
	if (!have_lua())
		return;
	add_probe(f, events);

	/* a: lua, needs b; b: frames only; c: load on demand, needs b */
	write_addon(f, "a-addon", "  title: \"Alpha\"\n  dependencies: [b-addon]\n"
	                          "  scripts: [main.lua]\n");
	write_file(f, "a-addon", "main.lua",
	           "lf.ui.create_frame('Frame', 'AlphaFrame')\n"
	           "lf.ui.set_point('AlphaFrame', 'center', 'BetaFrame')\n");
	write_addon(f, "b-addon", "  frames: [ui/b.yaml]\n");
	write_file(f, "b-addon", "ui/b.yaml", "frames:\n  - name: BetaFrame\n    size: [4, 4]\n");
	write_addon(f, "c-addon", "  load-on-demand: true\n  dependencies: b-addon\n"
	                          "  optional-dependencies: [nowhere]\n  frames: [ui/c.yaml]\n");
	write_file(f, "c-addon", "ui/c.yaml", "frames:\n  - name: GammaFrame\n");
	/* d: a bad ui key; e: no ui section (a plain mod); g: missing dependency */
	write_addon(f, "d-addon", "  colour: red\n");
	write_addon(f, "e-mod", NULL);
	write_addon(f, "g-addon", "  dependencies: [missing-addon]\n");
	/* h: needs a newer interface; i: a script outside the addon */
	write_addon(f, "h-addon", "  interface: \"99\"\n");
	write_addon(f, "i-addon", "  scripts: [../a-addon/main.lua]\n");

	g_assert_cmpuint(lf_ui_addon_host_discover(f->host, &error), ==, 7);
	g_assert_no_error(error);
	ids = lf_ui_addon_host_list_addons(f->host);
	g_assert_false(g_strv_contains((const gchar * const *)ids, "e-mod"));
	g_assert_cmpint(lf_ui_addon_host_get_state(f->host, "d-addon"), ==, LF_UI_ADDON_STATE_FAILED);
	g_assert_true(lf_ui_addon_host_get_addon_info(f->host, "h-addon", NULL, NULL, &message, NULL));
	g_assert_nonnull(strstr(message, "interface"));
	g_assert_cmpint(lf_ui_addon_host_get_state(f->host, "i-addon"), ==, LF_UI_ADDON_STATE_FAILED);

	/* load_all: failures reported, the rest loaded in dependency order */
	g_assert_false(lf_ui_addon_host_load_all(f->host, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "d-addon"));
	g_assert_nonnull(strstr(error->message, "missing-addon"));
	g_clear_error(&error);
	g_assert_cmpint(lf_ui_addon_host_get_state(f->host, "a-addon"), ==, LF_UI_ADDON_STATE_LOADED);
	g_assert_cmpint(lf_ui_addon_host_get_state(f->host, "b-addon"), ==, LF_UI_ADDON_STATE_LOADED);
	g_assert_cmpint(lf_ui_addon_host_get_state(f->host, "c-addon"), ==,
	                LF_UI_ADDON_STATE_DISCOVERED);
	g_assert_cmpint(lf_ui_addon_host_get_state(f->host, "g-addon"), ==, LF_UI_ADDON_STATE_FAILED);
	g_assert_cmpuint(f->events->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(f->events, 0), ==, "ADDON_LOADED:b-addon");
	g_assert_cmpstr(g_ptr_array_index(f->events, 1), ==, "ADDON_LOADED:a-addon");
	g_assert_nonnull(lf_ui_manager_get_frame(f->ui, "AlphaFrame"));
	g_assert_cmpstr(lf_ui_frame_get_owner(lf_ui_manager_get_frame(f->ui, "AlphaFrame")), ==,
	                "a-addon");
	g_assert_nonnull(lf_ui_addon_host_get_scripting(f->host, "a-addon"));
	g_assert_true(lf_ui_addon_host_get_addon_info(f->host, "a-addon", &title, NULL, NULL, &lod));
	g_assert_cmpstr(title, ==, "Alpha");
	g_assert_false(lod);
	deps = lf_ui_addon_host_get_dependencies(f->host, "c-addon", FALSE);
	g_assert_cmpstr(deps[0], ==, "b-addon");

	/* load on demand */
	g_assert_null(lf_ui_manager_get_frame(f->ui, "GammaFrame"));
	g_assert_true(lf_ui_addon_host_load_addon(f->host, "c-addon", &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_ui_manager_get_frame(f->ui, "GammaFrame"));
	g_assert_false(lf_ui_addon_host_load_addon(f->host, "nope", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* unloading b takes its dependents (c, a) first */
	g_ptr_array_set_size(f->events, 0);
	g_assert_true(lf_ui_addon_host_unload_addon(f->host, "b-addon"));
	g_assert_cmpuint(f->events->len, ==, 3);
	g_assert_cmpstr(g_ptr_array_index(f->events, 0), ==, "ADDON_UNLOADED:c-addon");
	g_assert_cmpstr(g_ptr_array_index(f->events, 1), ==, "ADDON_UNLOADED:a-addon");
	g_assert_cmpstr(g_ptr_array_index(f->events, 2), ==, "ADDON_UNLOADED:b-addon");
	g_assert_null(lf_ui_manager_get_frame(f->ui, "AlphaFrame"));
	g_assert_null(lf_ui_manager_get_frame(f->ui, "BetaFrame"));
	g_assert_null(lf_ui_addon_host_get_scripting(f->host, "a-addon"));

	/* switching an addon off persists in the account directory */
	g_assert_true(lf_ui_addon_host_set_addon_enabled(f->host, "a-addon", FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_ui_addon_host_get_state(f->host, "a-addon"), ==, LF_UI_ADDON_STATE_DISABLED);
	g_assert_false(lf_ui_addon_host_load_addon(f->host, "a-addon", &error));
	g_clear_error(&error);
	{
		g_autoptr(LfUiAddonHost) other = NULL;
		g_autoptr(LfUiManager) ui = NULL;

		g_clear_object(&f->host);
		ui = lf_ui_manager_new(f->config, f->hooks);
		other = lf_ui_addon_host_new(ui, f->config, f->hooks);
		lf_ui_addon_host_add_search_path(other, f->addons);
		lf_ui_addon_host_discover(other, NULL);
		g_assert_false(lf_ui_addon_host_is_addon_enabled(other, "a-addon"));
		g_assert_true(lf_ui_addon_host_is_addon_enabled(other, "b-addon"));
		g_assert_true(lf_ui_addon_host_set_addon_enabled(other, "a-addon", TRUE, &error));
		g_assert_no_error(error);
		/* configuration wins over the account list */
		lf_ui_addon_host_set_disabled(other, (const gchar * const []){ "b-addon", NULL });
		g_assert_false(lf_ui_addon_host_set_addon_enabled(other, "b-addon", TRUE, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
		g_clear_error(&error);
		/* a needs the disabled b */
		g_assert_false(lf_ui_addon_host_load_addon(other, "a-addon", &error));
		g_assert_nonnull(strstr(error->message, "b-addon"));
		g_clear_error(&error);
		/* addons off altogether */
		lf_ui_addon_host_set_enabled(other, FALSE);
		g_assert_false(lf_ui_addon_host_load_addon(other, "c-addon", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_assert_true(lf_ui_addon_host_load_all(other, NULL));
	}
}

static void
test_replace_builtin(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	LfUiFrame *hud;
	LfUiFrame *mine;
	LfUiFrame *late;
	const gchar *replacement;

	(void)data;
	if (!have_lua())
		return;

	/* the built-in HUD, then an addon that replaces it */
	session = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	g_assert_true(lf_ui_hud_create(f->ui, session, &error));
	g_assert_no_error(error);
	write_addon(f, "my-hud", "  scripts: [hud.lua]\n");
	write_file(f, "my-hud", "hud.lua",
	           "lf.ui.create_frame('Frame', 'MyHud')\n"
	           "lf.ui.create_frame('FontString', 'MyHudText', 'MyHud')\n"
	           "lf.ui.set_text('MyHudText', 'mine')\n"
	           "lf.ui.replace('HudFrame', 'MyHud')\n"
	           "lf.ui.replace('LateWindow', 'MyHud')\n"
	           "assert(lf.ui.replaced('HudFrame') == 'MyHud')\n"
	           "assert(lf.ui.replaced('UIParent') == nil)\n"
	           "assert(not pcall(lf.ui.destroy, 'HudFrame'))\n");
	lf_ui_addon_host_discover(f->host, NULL);
	g_assert_true(lf_ui_addon_host_load_all(f->host, &error));
	g_assert_no_error(error);

	hud = lf_ui_manager_get_frame(f->ui, LF_UI_HUD_NAME);
	mine = lf_ui_manager_get_frame(f->ui, "MyHud");
	g_assert_true(lf_ui_frame_is_shown(hud));
	g_assert_false(lf_ui_frame_is_visible(hud));
	g_assert_true(lf_ui_frame_is_visible(mine));
	g_assert_true(lf_ui_addon_host_get_replacement(f->host, LF_UI_HUD_NAME, &replacement));
	g_assert_cmpstr(replacement, ==, "MyHud");

	/* the built-in code still shows and hides its frame: the replacement follows */
	lf_ui_frame_hide(hud);
	lf_ui_manager_update(f->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(mine));
	lf_ui_frame_show(hud);
	lf_ui_addon_host_sync(f->host);
	g_assert_true(lf_ui_frame_is_shown(mine));
	g_assert_false(lf_ui_frame_is_visible(hud));

	/* moving the original back (as built-in code might) is undone */
	lf_ui_frame_set_parent(hud, NULL);
	lf_ui_manager_update(f->ui, 0.016);
	g_assert_false(lf_ui_frame_is_visible(hud));

	/* a frame created after the replacement was asked for is parked at once */
	late = lf_ui_manager_create_frame(f->ui, "Frame", "LateWindow", NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_false(lf_ui_frame_is_visible(late));

	/* errors */
	g_assert_false(lf_ui_addon_host_replace_frame(f->host, LF_UI_ROOT_NAME, NULL, "x", &error));
	g_clear_error(&error);
	g_assert_false(lf_ui_addon_host_replace_frame(f->host, "HudFrame", "NoSuchFrame", "x", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* unloading the addon puts the built-ins back */
	g_assert_true(lf_ui_addon_host_unload_addon(f->host, "my-hud"));
	g_assert_null(lf_ui_manager_get_frame(f->ui, "MyHud"));
	g_assert_true(lf_ui_frame_is_visible(hud));
	g_assert_true(lf_ui_frame_get_parent(hud) == lf_ui_manager_get_root(f->ui));
	g_assert_true(lf_ui_frame_is_visible(late));
	g_assert_false(lf_ui_addon_host_get_replacement(f->host, LF_UI_HUD_NAME, NULL));

	/* hiding only (no replacement) through the C API */
	g_assert_true(lf_ui_addon_host_replace_frame(f->host, LF_UI_HUD_NAME, NULL, "c-test", &error));
	g_assert_false(lf_ui_frame_is_visible(hud));
	g_assert_true(lf_ui_addon_host_restore_frame(f->host, LF_UI_HUD_NAME));
	g_assert_true(lf_ui_frame_is_visible(hud));
	g_assert_false(lf_ui_addon_host_restore_frame(f->host, LF_UI_HUD_NAME));
}

static void
test_script_api(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) action = NULL;
	g_autoptr(LfHookEvent) args = NULL;
	g_autoptr(GVariant) value = NULL;
	LfUiFrame *panel;

	(void)data;
	if (!have_lua())
		return;
	write_addon(f, "api-addon", "  scripts: [api.lua]\n  frames: [ui/panel.yaml]\n");
	write_file(f, "api-addon", "ui/panel.yaml",
	           "frames:\n"
	           "  - name: ApiPanel\n"
	           "    events: [API_PING, PLAYER_LEVEL_UP]\n"
	           "    scripts:\n"
	           "      on-load: Api_OnLoad\n"
	           "      on-event: Api_OnEvent\n"
	           "      on-update: Api_OnUpdate\n");
	write_file(f, "api-addon", "api.lua",
	           "loaded = 0\n"
	           "updates = 0\n"
	           "function Api_OnLoad(frame, slot)\n"
	           "  assert(frame == 'ApiPanel' and slot == 'on-load')\n"
	           "  loaded = loaded + 1\n"
	           "  lf.ui.create_frame('FontString', 'ApiText', frame)\n"
	           "  lf.ui.set_point('ApiText', 'center', frame)\n"
	           "  lf.ui.set_size(frame, 30, 10)\n"
	           "  assert(lf.ui.width(frame) == 30)\n"
	           "  assert(lf.ui.get('ApiText') == 'FontString')\n"
	           "  assert(lf.ui.get('Nope') == nil)\n"
	           "end\n"
	           "function Api_OnEvent(frame, event)\n"
	           "  if event == 'API_PING' then\n"
	           "    lf.ui.set_text('ApiText', 'ping ' .. tostring(lf.ui.arg('n')))\n"
	           "  else\n"
	           "    lf.ui.set_text('ApiText', 'level ' .. tostring(lf.ui.arg('level')))\n"
	           "  end\n"
	           "end\n"
	           "function Api_OnUpdate(frame, slot)\n"
	           "  updates = updates + 1\n"
	           "  lf.ui.saved_set('updates', updates, 'character')\n"
	           "end\n"
	           "function Api_Inventory(binding)\n"
	           "  lf.ui.set_text('ApiText', 'bound ' .. binding)\n"
	           "end\n"
	           "function Api_Fire()\n"
	           "  assert(lf.ui.fire_event('API_PING', 'n', 7) == 1)\n"
	           "  local ok = pcall(lf.ui.fire_event, 'PLAYER_LEVEL_UP', 'level', 'high')\n"
	           "  assert(not ok, 'typed catalogue fields are checked')\n"
	           "  assert(lf.ui.fire_event('PLAYER_LEVEL_UP', 'level', 5) == 1)\n"
	           "  assert(not pcall(lf.ui.arg, 'x'), 'arg outside frame scripts')\n"
	           "  assert(string.find(lf.ui.events(), 'ADDON_LOADED'))\n"
	           "  assert(lf.ui.addons() == 'api-addon')\n"
	           "  assert(lf.ui.addon_state('api-addon') == 'loaded')\n"
	           "  lf.ui.set_binding('inventory', 'Api_Inventory')\n"
	           "  lf.ui.set_binding('key:F9', 'Api_Inventory')\n"
	           "  assert(lf.ui.binding('inventory') == 'Api_Inventory')\n"
	           "  lf.ui.saved_set('greeting', 'hello')\n"
	           "  lf.ui.saved_set('ratio', 0.5)\n"
	           "  lf.ui.saved_set('flag', true)\n"
	           "  assert(lf.ui.saved_get('greeting') == 'hello')\n"
	           "  assert(lf.ui.saved_keys() == 'flag,greeting,ratio')\n"
	           "  lf.ui.saved_set('flag', nil)\n"
	           "  assert(lf.ui.saved_get('flag') == nil)\n"
	           "  assert(not pcall(lf.ui.player, 'health'), 'no session yet')\n"
	           "  assert(lf.ui.quests() == 0)\n"
	           "  assert(not pcall(lf.ui.set_text, 'ApiPanel', 'x'), 'not a font string')\n"
	           "  assert(not pcall(lf.ui.set_texture, 'ApiText', 'bogus:thing'))\n"
	           "end\n");
	lf_ui_addon_host_discover(f->host, NULL);
	g_assert_true(lf_ui_addon_host_load_all(f->host, &error));
	g_assert_no_error(error);
	panel = lf_ui_manager_get_frame(f->ui, "ApiPanel");
	g_assert_nonnull(panel);

	/* the script's own checks */
	{
		LrgScripting *scripting;

		scripting = LRG_SCRIPTING(lf_ui_addon_host_get_scripting(f->host, "api-addon"));
		g_assert_true(lrg_scripting_call_function(scripting, "Api_Fire", NULL, 0, NULL, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpstr(text_of(f, "ApiText"), ==, "level 5");

	/* events fired from C reach the Lua OnEvent with typed fields */
	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_hook_event_set_int(args, "n", 3);
	lf_ui_manager_fire_event(f->ui, "API_PING", args);
	g_assert_cmpstr(text_of(f, "ApiText"), ==, "ping 3");

	/* OnUpdate runs for visible frames */
	lf_ui_manager_update(f->ui, 0.016);
	lf_ui_manager_update(f->ui, 0.016);
	value = lf_ui_addon_host_get_saved_variable(f->host, "api-addon", LF_UI_ADDON_SCOPE_CHARACTER,
	                                            "updates");
	g_assert_nonnull(value);
	g_assert_cmpint(g_variant_get_int64(value), ==, 2);

	/* bindings: an input action press is taken, a release passes */
	action = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
	lf_hook_event_set_string(action, "action", "inventory");
	lf_hook_event_set_boolean(action, "pressed", TRUE);
	g_assert_true(lf_hook_bus_emit(f->hooks, action));
	g_assert_cmpstr(text_of(f, "ApiText"), ==, "bound inventory");
	g_clear_object(&action);
	action = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
	lf_hook_event_set_string(action, "action", "inventory");
	lf_hook_event_set_boolean(action, "pressed", FALSE);
	g_assert_false(lf_hook_bus_emit(f->hooks, action));
	g_assert_true(lf_ui_addon_host_handle_key(f->host, "F9", TRUE));
	g_assert_cmpstr(text_of(f, "ApiText"), ==, "bound key:F9");
	g_assert_false(lf_ui_addon_host_handle_key(f->host, "F10", TRUE));

	/* unloading removes the bindings and the frames */
	g_assert_true(lf_ui_addon_host_unload_addon(f->host, "api-addon"));
	g_assert_null(lf_ui_addon_host_get_binding(f->host, "inventory", NULL));
	g_assert_null(lf_ui_manager_get_frame(f->ui, "ApiPanel"));
	g_assert_false(lf_ui_addon_host_handle_key(f->host, "F9", TRUE));
}

/* ------------------------------------------------------------------ */
/* saved variables                                                     */
/* ------------------------------------------------------------------ */

static void
test_saved_variables(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autofree gchar *file = NULL;
	g_auto(GStrv) keys = NULL;

	(void)data;

	/* declared names restrict an addon; other owners are free */
	write_addon(f, "vars-addon", "  saved-variables: [Count]\n"
	                             "  saved-variables-per-character: Seen, Name\n");
	lf_ui_addon_host_discover(f->host, NULL);
	g_assert_true(lf_ui_addon_host_set_saved_variable(f->host, "vars-addon",
		LF_UI_ADDON_SCOPE_ACCOUNT, "Count", g_variant_new_int64(41), &error));
	g_assert_no_error(error);
	g_assert_false(lf_ui_addon_host_set_saved_variable(f->host, "vars-addon",
		LF_UI_ADDON_SCOPE_ACCOUNT, "Other", g_variant_new_int64(1), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_ui_addon_host_set_saved_variable(f->host, "script:x.lua",
		LF_UI_ADDON_SCOPE_ACCOUNT, "", g_variant_new_int64(1), &error));
	g_clear_error(&error);
	g_assert_false(lf_ui_addon_host_set_saved_variable(f->host, "script:x.lua",
		LF_UI_ADDON_SCOPE_ACCOUNT, "list", g_variant_new_strv(NULL, 0), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_ui_addon_host_set_saved_variable(f->host, "script:x.lua",
		LF_UI_ADDON_SCOPE_ACCOUNT, "title", g_variant_new_string("a \"quoted\" title"), NULL));
	g_assert_true(lf_ui_addon_host_set_saved_variable(f->host, "script:x.lua",
		LF_UI_ADDON_SCOPE_ACCOUNT, "ratio", g_variant_new_double(0.25), NULL));
	g_assert_true(lf_ui_addon_host_set_saved_variable(f->host, "script:x.lua",
		LF_UI_ADDON_SCOPE_ACCOUNT, "on", g_variant_new_boolean(TRUE), NULL));

	/* character scope: a save game round trip through the variant */
	g_assert_true(lf_ui_addon_host_set_saved_variable(f->host, "vars-addon",
		LF_UI_ADDON_SCOPE_CHARACTER, "Seen", g_variant_new_int64(3), NULL));
	g_assert_true(lf_ui_addon_host_set_saved_variable(f->host, "vars-addon",
		LF_UI_ADDON_SCOPE_CHARACTER, "Name", g_variant_new_string("Ada"), NULL));
	state = lf_ui_addon_host_save_character_variables(f->host);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	lf_ui_addon_host_clear_character_variables(f->host);
	g_assert_null(lf_ui_addon_host_get_saved_variable(f->host, "vars-addon",
		LF_UI_ADDON_SCOPE_CHARACTER, "Seen"));
	g_assert_true(lf_ui_addon_host_restore_character_variables(f->host, state, &error));
	g_assert_no_error(error);
	value = lf_ui_addon_host_get_saved_variable(f->host, "vars-addon",
		LF_UI_ADDON_SCOPE_CHARACTER, "Seen");
	g_assert_cmpint(g_variant_get_int64(value), ==, 3);
	g_clear_pointer(&value, g_variant_unref);
	keys = lf_ui_addon_host_list_saved_variables(f->host, "vars-addon",
		LF_UI_ADDON_SCOPE_CHARACTER);
	g_assert_cmpuint(g_strv_length(keys), ==, 2);

	/* a bad state is refused and changes nothing */
	bad = g_variant_ref_sink(g_variant_new_parsed("{'vars-addon': <{'Seen': <[1, 2]>}>}"));
	g_assert_false(lf_ui_addon_host_restore_character_variables(f->host, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	value = lf_ui_addon_host_get_saved_variable(f->host, "vars-addon",
		LF_UI_ADDON_SCOPE_CHARACTER, "Name");
	g_assert_cmpstr(g_variant_get_string(value, NULL), ==, "Ada");
	g_clear_pointer(&value, g_variant_unref);

	/* account scope: written as YAML, read back by a fresh host */
	g_assert_true(lf_ui_addon_host_write_account_variables(f->host, NULL, &error));
	g_assert_no_error(error);
	file = g_build_filename(lf_ui_addon_host_get_account_dir(f->host), "script_x.lua.yaml", NULL);
	g_assert_true(g_file_test(file, G_FILE_TEST_IS_REGULAR));
	g_assert_true(g_str_has_prefix(lf_ui_addon_host_get_account_dir(f->host),
	                               g_get_user_config_dir()));
	{
		g_autoptr(LfUiManager) ui = NULL;
		g_autoptr(LfUiAddonHost) other = NULL;

		ui = lf_ui_manager_new(f->config, f->hooks);
		other = lf_ui_addon_host_new(ui, f->config, f->hooks);
		value = lf_ui_addon_host_get_saved_variable(other, "vars-addon",
			LF_UI_ADDON_SCOPE_ACCOUNT, "Count");
		g_assert_nonnull(value);
		g_assert_cmpint(g_variant_get_int64(value), ==, 41);
		g_clear_pointer(&value, g_variant_unref);
		value = lf_ui_addon_host_get_saved_variable(other, "script:x.lua",
			LF_UI_ADDON_SCOPE_ACCOUNT, "title");
		g_assert_cmpstr(g_variant_get_string(value, NULL), ==, "a \"quoted\" title");
		g_clear_pointer(&value, g_variant_unref);
		value = lf_ui_addon_host_get_saved_variable(other, "script:x.lua",
			LF_UI_ADDON_SCOPE_ACCOUNT, "ratio");
		g_assert_cmpfloat(g_variant_get_double(value), ==, 0.25);
		g_clear_pointer(&value, g_variant_unref);
		value = lf_ui_addon_host_get_saved_variable(other, "script:x.lua",
			LF_UI_ADDON_SCOPE_ACCOUNT, "on");
		g_assert_true(g_variant_get_boolean(value));
		g_clear_pointer(&value, g_variant_unref);
		/* the character scope is per save, never on disk */
		g_assert_null(lf_ui_addon_host_get_saved_variable(other, "vars-addon",
			LF_UI_ADDON_SCOPE_CHARACTER, "Seen"));
	}

	/* a broken account file is ignored, not fatal */
	g_file_set_contents(file, "variables: [not, a, mapping]\n", -1, NULL);
	{
		g_autoptr(LfUiManager) ui = NULL;
		g_autoptr(LfUiAddonHost) other = NULL;

		ui = lf_ui_manager_new(f->config, f->hooks);
		other = lf_ui_addon_host_new(ui, f->config, f->hooks);
		g_assert_null(lf_ui_addon_host_get_saved_variable(other, "script:x.lua",
			LF_UI_ADDON_SCOPE_ACCOUNT, "title"));
	}
}

/*
 * test_save_game_round_trip:
 * The character scope through a real LfSaveGame slot: saved with the
 * section, cleared, restored by loading the slot.
 */
static void
test_save_game_round_trip(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfUiAddonHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) value = NULL;
	LfSaveGame *save_game;

	session = start_world(&world);
	ui = lf_ui_manager_new(world.config, world.hooks);
	host = lf_ui_addon_host_new(ui, world.config, world.hooks);
	save_game = lf_session_get_save_game(session);
	g_assert_true(lf_ui_addon_host_attach_save_game(host, save_game));
	g_assert_false(lf_ui_addon_host_attach_save_game(host, save_game));

	g_assert_true(lf_ui_addon_host_set_saved_variable(host, "my-addon",
		LF_UI_ADDON_SCOPE_CHARACTER, "kills", g_variant_new_int64(12), NULL));
	g_assert_true(lf_save_game_save(save_game, "addons", LF_SAVE_KIND_MANUAL, "test", &error));
	g_assert_no_error(error);
	lf_ui_addon_host_clear_character_variables(host);
	g_assert_true(lf_save_game_load(save_game, "addons", &error));
	g_assert_no_error(error);
	value = lf_ui_addon_host_get_saved_variable(host, "my-addon", LF_UI_ADDON_SCOPE_CHARACTER,
	                                            "kills");
	g_assert_nonnull(value);
	g_assert_cmpint(g_variant_get_int64(value), ==, 12);

	g_clear_object(&host);
	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* the shipped example addon and game queries                         */
/* ------------------------------------------------------------------ */

static void
test_example_addon(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfUiAddonHost) host = NULL;
	g_autoptr(LfUiEventBridge) bridge = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) visits = NULL;
	g_autoptr(GVariant) where = NULL;
	g_autoptr(LfHookEvent) args = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *expected = NULL;
	LfUiFrame *panel;
	LfEntity *player;

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	session = start_world(&world);

	ui = lf_ui_manager_new(world.config, world.hooks);
	host = lf_ui_addon_host_new(ui, world.config, world.hooks);
	bridge = lf_ui_event_bridge_new(ui, world.hooks);
	lf_ui_event_bridge_set_session(bridge, session);
	lf_ui_addon_host_set_session(host, session);
	mods = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
	lf_ui_addon_host_add_search_path(host, mods);
	g_assert_cmpuint(lf_ui_addon_host_discover(host, &error), ==, 1);
	g_assert_no_error(error);
	g_assert_true(lf_ui_addon_host_load_all(host, &error));
	g_assert_no_error(error);

	/* the declarative panel, its template children and the scripted lines */
	panel = lf_ui_manager_get_frame(ui, "ExampleHudPanel");
	g_assert_nonnull(panel);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, "ExampleHudPanelBackground"));
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
		lf_ui_manager_get_frame(ui, "ExampleHudPanelTitle"))), ==, "Example HUD");
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
		lf_ui_manager_get_frame(ui, "ExampleHudHealth"))), ==, "Health -");
	{
		LfHud *hud;
		LfHudLayout *layout;
		LfUiFrame *window;

		/* a low top-level panel is an obstacle; its lines and a window are not */
		hud = lf_hud_get_for_session(session);
		g_assert_nonnull(hud);
		layout = lf_hud_get_layout(hud);
		g_assert_cmpstr(lf_hud_layout_find_by_frame(layout, "ExampleHudPanel"), ==, "ExampleHudPanel");
		g_assert_false(lf_hud_layout_is_placed(layout, "ExampleHudPanel"));
		g_assert_cmpint(lf_hud_layout_get_region(layout, "ExampleHudPanel", LF_HUD_ARRANGEMENT_CLASSIC),
		                ==, LF_HUD_REGION_NONE);
		g_assert_cmpint(lf_hud_layout_get_region(layout, "ExampleHudPanel", LF_HUD_ARRANGEMENT_MODERN),
		                ==, LF_HUD_REGION_NONE);
		g_assert_null(lf_hud_layout_find_by_frame(layout, "ExampleHudHealth"));
		window = lf_ui_addon_host_create_frame(host, "Frame", "ExampleWindow", NULL, NULL,
		                                       "example-ui-addon", &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_ui_frame_get_strata(window), ==, LF_UI_STRATA_MEDIUM);
		g_assert_null(lf_hud_layout_find_by_frame(layout, "ExampleWindow"));
	}
	visits = lf_ui_addon_host_get_saved_variable(host, "example-ui-addon",
		LF_UI_ADDON_SCOPE_ACCOUNT, "visits");
	g_assert_nonnull(visits);
	g_assert_cmpint(g_variant_get_int64(visits), ==, 1);

	/* entering the world: health and location from the game queries */
	lf_ui_manager_fire_event(ui, "PLAYER_ENTERING_WORLD", NULL);
	player = LF_ENTITY(lf_session_get_player(session));
	expected = g_strdup_printf("Health %d/%d", lf_entity_get_health(player),
	                           lf_entity_get_max_health(player));
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
		lf_ui_manager_get_frame(ui, "ExampleHudHealth"))), ==, expected);
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
		lf_ui_manager_get_frame(ui, "ExampleHudLocation"))), ==, LF_TS_DUNGEON_NAME);

	/* damage reaches the panel through the bridge's vitals poll */
	lf_ui_event_bridge_poll(bridge);
	lf_entity_set_health(player, lf_entity_get_health(player) - 1);
	g_assert_cmpuint(lf_ui_event_bridge_poll(bridge), ==, 1);
	g_free(expected);
	expected = g_strdup_printf("Health %d/%d", lf_entity_get_health(player),
	                           lf_entity_get_max_health(player));
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
		lf_ui_manager_get_frame(ui, "ExampleHudHealth"))), ==, expected);

	/* a location event names the place; the character variable follows */
	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_hook_event_set_string(args, "location-name", "Daggerfall");
	lf_ui_manager_fire_event(ui, "LOCATION_ENTERED", args);
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
		lf_ui_manager_get_frame(ui, "ExampleHudLocation"))), ==, "Daggerfall");
	where = lf_ui_addon_host_get_saved_variable(host, "example-ui-addon",
		LF_UI_ADDON_SCOPE_CHARACTER, "last-location");
	g_assert_cmpstr(g_variant_get_string(where, NULL), ==, "Daggerfall");

	g_clear_object(&bridge);
	g_clear_object(&host);
	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/*
 * The bundled search paths reach the source tree's data/mods (the game
 * adds them after the mod directories), where discovery finds the
 * example addon and only it: the script example mods are no addons.
 */
static void
test_bundled_paths(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfUiAddonHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) paths = NULL;
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *tree = NULL;
	g_autofree gchar *user = NULL;
	guint i;
	gboolean found;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	ui = lf_ui_manager_new(config, hooks);
	host = lf_ui_addon_host_new(ui, config, hooks);
	user = g_build_filename(g_get_user_data_dir(), "librefall", "mods", NULL);
	lf_ui_addon_host_add_search_path(host, user);
	lf_ui_addon_host_add_bundled_search_paths(host);
	paths = lf_ui_addon_host_get_search_paths(host);
	tree = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
	/* the user's directory stays first */
	g_assert_cmpstr(paths[0], ==, user);
	found = FALSE;
	for (i = 0; paths[i] != NULL; i++)
		if (g_strcmp0(paths[i], tree) == 0)
			found = TRUE;
	g_assert_true(found);

	g_assert_cmpuint(lf_ui_addon_host_discover(host, &error), ==, 1);
	g_assert_no_error(error);
	ids = lf_ui_addon_host_list_addons(host);
	g_assert_cmpstr(ids[0], ==, "example-ui-addon");
	g_assert_null(ids[1]);
}

/*
 * test_game_queries:
 * lf.ui.player/inventory/equip/use_item/cast against a started game.
 */
static void
test_game_queries(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfUiAddonHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *addons = NULL;
	LrgScripting *scripting;

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	session = start_world(&world);
	ui = lf_ui_manager_new(world.config, world.hooks);
	host = lf_ui_addon_host_new(ui, world.config, world.hooks);
	lf_ui_addon_host_set_session(host, session);

	addons = g_build_filename(world.root, "addons", NULL);
	dir = g_build_filename(addons, "query-addon", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	{
		g_autofree gchar *manifest = NULL;
		g_autofree gchar *script = NULL;

		manifest = g_build_filename(dir, "mod.yaml", NULL);
		script = g_build_filename(dir, "q.lua", NULL);
		g_file_set_contents(manifest, "id: query-addon\nui:\n  scripts: [q.lua]\n", -1, NULL);
		g_file_set_contents(script,
			"function Query()\n"
			"  assert(lf.ui.player('name') ~= nil)\n"
			"  assert(lf.ui.player('level') >= 1)\n"
			"  assert(lf.ui.player('health') <= lf.ui.player('max-health'))\n"
			"  assert(lf.ui.player('space') == 'dungeon')\n"
			"  assert(lf.ui.player('location') == 'Castle Test')\n"
			"  assert(lf.ui.player('map-x') == 101)\n"
			"  assert(lf.ui.player('dead') == false)\n"
			"  assert(not pcall(lf.ui.player, 'shoe-size'))\n"
			"  local n = lf.ui.inventory()\n"
			"  assert(n > 0, 'the quick character carries gear')\n"
			"  for i = 0, n - 1 do\n"
			"    local uid = lf.ui.inventory_item(i, 'uid')\n"
			"    assert(type(uid) == 'string')\n"
			"    assert(lf.ui.inventory_item(i, 'name') ~= nil)\n"
			"    if lf.ui.inventory_item(i, 'group') == 'weapons' then\n"
			"      local first = lf.ui.use_item(uid)\n"
			"      local second = lf.ui.use_item(uid)\n"
			"      assert(first ~= second)\n"
			"      lf.ui.equip(uid)\n"
			"      assert(lf.ui.inventory_item(i, 'equipped'))\n"
			"      assert(lf.ui.unequip(uid))\n"
			"    end\n"
			"  end\n"
			"  assert(not pcall(lf.ui.inventory_item, n, 'uid'))\n"
			"  assert(not pcall(lf.ui.equip, '999999999'))\n"
			"  assert(not pcall(lf.ui.cast, 'Fireball'))\n"
			"  return true\n"
			"end\n"
			"function Cast()\n"
			"  assert(lf.ui.cast('balm') == true, 'a spellbook spell by name')\n"
			"  assert(lf.ui.cast(0) == false, 'refused while the hand still casts')\n"
			"  assert(not pcall(lf.ui.cast, 5))\n"
			"  return true\n"
			"end\n"
			"function CastAgain()\n"
			"  assert(lf.ui.cast(0) == true, 'by index once the cast is over')\n"
			"  return true\n"
			"end\n"
			"function Drink(uid)\n"
			"  assert(lf.ui.use_item(uid) == 'drink')\n"
			"  return true\n"
			"end\n"
			"function Unusable(uid)\n"
			"  local ok, err = pcall(lf.ui.use_item, uid)\n"
			"  assert(not ok and string.find(tostring(err), 'cannot be used'), tostring(err))\n"
			"  return true\n"
			"end\n", -1, NULL);
	}
	lf_ui_addon_host_add_search_path(host, addons);
	lf_ui_addon_host_discover(host, NULL);
	g_assert_true(lf_ui_addon_host_load_all(host, &error));
	g_assert_no_error(error);
	scripting = LRG_SCRIPTING(lf_ui_addon_host_get_scripting(host, "query-addon"));
	g_assert_true(lrg_scripting_call_function(scripting, "Query", NULL, 0, NULL, &error));
	g_assert_no_error(error);

	/* --- lf.ui.cast: the spellbook's pick and the attack that casts it --- */
	{
		g_autoptr(LfEffectBundleSettings) balm = NULL;
		LfEffectManager *effects;
		LfEntity *player;
		guint i;

		player = LF_ENTITY(lf_session_get_player(session));
		effects = lf_entity_get_effects(player);
		balm = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
		                                     LF_EFFECT_ELEMENT_MAGIC);
		lf_effect_bundle_settings_set_name(balm, "Balm");
		lf_effect_bundle_settings_add_effect(balm, "Heal-Health", NULL);
		lf_spellbook_clear(lf_entity_get_spellbook(player));
		lf_spellbook_add_spell(lf_entity_get_spellbook(player), balm);
		g_object_set(world.config, "debug-unlimited-magicka", TRUE, NULL);
		g_assert_true(lrg_scripting_call_function(scripting, "Cast", NULL, 0, NULL, &error));
		g_assert_no_error(error);
		/* the cast plays out and leaves nothing readied */
		g_assert_true(lf_spell_cast_is_casting(lf_session_get_spell_cast(session)));
		for (i = 0; i < 240 && lf_spell_cast_is_casting(lf_session_get_spell_cast(session)); i++)
			lf_session_step(session, 1.0 / 60.0);
		g_assert_false(lf_spell_cast_is_casting(lf_session_get_spell_cast(session)));
		g_assert_null(lf_effect_manager_get_ready_spell(effects));
		g_assert_true(lrg_scripting_call_function(scripting, "CastAgain", NULL, 0, NULL, &error));
		g_assert_no_error(error);
	}

	/* --- lf.ui.use_item: a potion is drunk, one bottle less --- */
	{
		g_autoptr(LfItem) potion = NULL;
		g_autoptr(LfRandom) random = NULL;
		g_autofree gchar *uid = NULL;
		GValue arg = G_VALUE_INIT;
		LfEffectManager *effects;
		LfEntity *player;
		guint before;

		player = LF_ENTITY(lf_session_get_player(session));
		effects = lf_entity_get_effects(player);
		random = lf_random_new(3);
		potion = lf_potion_create_random(lf_effect_manager_get_registry(effects),
		                                 lf_session_get_item_templates(session), random, &error);
		g_assert_no_error(error);
		g_assert_nonnull(potion);
		lf_item_set_stack_count(potion, 2);
		lf_item_collection_add(lf_entity_get_items(player), potion);
		before = lf_item_get_stack_count(potion);
		uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(potion));
		g_value_init(&arg, G_TYPE_STRING);
		g_value_set_string(&arg, uid);
		g_assert_true(lrg_scripting_call_function(scripting, "Drink", NULL, 1, &arg, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_item_get_stack_count(potion), ==, before - 1);
		g_value_unset(&arg);
	}

	/* --- an item of no use (neither potion, power, wearable nor quest) --- */
	{
		LfItemCollection *items;
		LfItem *useless;
		g_autofree gchar *uid = NULL;
		GValue arg = G_VALUE_INIT;
		guint i;

		items = lf_entity_get_items(LF_ENTITY(lf_session_get_player(session)));
		useless = NULL;
		for (i = 0; useless == NULL && i < lf_item_collection_get_count(items); i++) {
			LfItem *candidate;

			candidate = lf_item_collection_get_item(items, i);
			if (lf_item_get_equip_slot(candidate) == LF_EQUIP_SLOT_NONE &&
			    lf_item_get_potion_recipe(candidate) == 0)
				useless = candidate;
		}
		/* the quick character carries one (asserted, so the case runs) */
		g_assert_nonnull(useless);
		uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(useless));
		g_value_init(&arg, G_TYPE_STRING);
		g_value_set_string(&arg, uid);
		g_assert_true(lrg_scripting_call_function(scripting, "Unusable", NULL, 1, &arg, &error));
		g_assert_no_error(error);
		g_value_unset(&arg);
	}

	g_clear_object(&host);
	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/ui-addons/events/catalogue", test_catalogue);
	g_test_add("/ui-addons/events/bridge", Fixture, NULL, fixture_setup, test_bridge,
	           fixture_teardown);
	g_test_add("/ui-addons/frames/declarative", Fixture, NULL, fixture_setup, test_layout,
	           fixture_teardown);
	g_test_add("/ui-addons/host/discover-load", Fixture, NULL, fixture_setup,
	           test_discover_load, fixture_teardown);
	g_test_add("/ui-addons/host/replace-builtin", Fixture, NULL, fixture_setup,
	           test_replace_builtin, fixture_teardown);
	g_test_add("/ui-addons/script/api", Fixture, NULL, fixture_setup, test_script_api,
	           fixture_teardown);
	g_test_add("/ui-addons/saved/variables", Fixture, NULL, fixture_setup, test_saved_variables,
	           fixture_teardown);
	g_test_add_func("/ui-addons/saved/save-game", test_save_game_round_trip);
	g_test_add_func("/ui-addons/example", test_example_addon);
	g_test_add_func("/ui-addons/bundled-paths", test_bundled_paths);
	g_test_add_func("/ui-addons/game-queries", test_game_queries);
	return g_test_run();
}
