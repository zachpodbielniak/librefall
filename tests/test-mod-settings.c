/*
 * test-mod-settings.c - per-mod settings: schemas, values, the file, lf.mod (U8.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: manifests and the values file live in the isolated XDG
 * directories of each test.  Schemas are read the way the mod host
 * reads them (lrg_mod_manifest_new_from_file() then the manifest's
 * extra fields).
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-dfmod.h"

/* writes @text to @dir/@name */
static gchar *
write_file(
	const gchar *dir,
	const gchar *name,
	const gchar *text
){
	g_autoptr(GError) error = NULL;
	gchar *path;

	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	g_assert_no_error(error);
	return path;
}

/* the manifest extra of a mod.yaml whose settings are @settings */
static GVariant *
manifest_extra(const gchar *settings)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgModManifest) manifest = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;

	dir = g_build_filename(g_get_user_data_dir(), "manifests", NULL);
	text = g_strdup_printf("id: test-mod\nname: Test\nversion: \"1\"\ntype: script\n%s", settings);
	path = write_file(dir, "mod.yaml", text);
	manifest = lrg_mod_manifest_new_from_file(path, &error);
	g_assert_no_error(error);
	return g_variant_ref(lrg_mod_manifest_get_extra(manifest));
}

static const gchar *const good_schema =
	"settings:\n"
	"  - name: multiplier\n"
	"    type: float\n"
	"    default: 2\n"
	"    min: 1\n"
	"    max: 10\n"
	"    label: \"Gold found\"\n"
	"    description: \"How much more gold\"\n"
	"  - name: count\n"
	"    type: int\n"
	"    default: 3\n"
	"    max: 5\n"
	"  - name: enabled\n"
	"    type: bool\n"
	"    default: yes\n"
	"  - name: greeting\n"
	"    type: string\n"
	"    default: \"hello there\"\n"
	"  - name: mode\n"
	"    type: enum\n"
	"    choices: [piles, bodies, both]\n"
	"    default: both\n";

static void
test_schema(void)
{
	g_autoptr(GVariant) extra = NULL;
	g_autoptr(GVariant) settings = NULL;
	g_autoptr(GPtrArray) schema = NULL;
	g_autoptr(GError) error = NULL;
	LfModSetting *setting;
	gdouble minimum;
	gdouble maximum;

	extra = manifest_extra(good_schema);
	settings = g_variant_lookup_value(extra, "settings", NULL);
	g_assert_nonnull(settings);
	schema = lf_mod_settings_parse_schema(settings, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(schema->len, ==, 5);

	setting = (LfModSetting *)g_ptr_array_index(schema, 0);
	g_assert_cmpstr(lf_mod_setting_get_name(setting), ==, "multiplier");
	g_assert_cmpint(lf_mod_setting_get_kind(setting), ==, LF_MOD_SETTING_KIND_FLOAT);
	g_assert_cmpstr(lf_mod_setting_get_label(setting), ==, "Gold found");
	g_assert_cmpstr(lf_mod_setting_get_description(setting), ==, "How much more gold");
	g_assert_cmpfloat(g_variant_get_double(lf_mod_setting_get_default(setting)), ==, 2.0);
	g_assert_true(lf_mod_setting_get_range(setting, &minimum, &maximum));
	g_assert_cmpfloat(minimum, ==, 1.0);
	g_assert_cmpfloat(maximum, ==, 10.0);

	setting = (LfModSetting *)g_ptr_array_index(schema, 1);
	g_assert_cmpint(g_variant_get_int64(lf_mod_setting_get_default(setting)), ==, 3);
	g_assert_cmpstr(lf_mod_setting_get_label(setting), ==, "count");
	setting = (LfModSetting *)g_ptr_array_index(schema, 2);
	g_assert_true(g_variant_get_boolean(lf_mod_setting_get_default(setting)));
	g_assert_false(lf_mod_setting_get_range(setting, NULL, NULL));
	setting = (LfModSetting *)g_ptr_array_index(schema, 3);
	g_assert_cmpstr(g_variant_get_string(lf_mod_setting_get_default(setting), NULL), ==, "hello there");
	setting = (LfModSetting *)g_ptr_array_index(schema, 4);
	g_assert_cmpstr(lf_mod_setting_get_choices(setting)[2], ==, "both");
	g_assert_null(lf_mod_setting_get_choices((LfModSetting *)g_ptr_array_index(schema, 0)));
}

/* every broken schema fails with LF_ERROR_INVALID_DATA */
static void
test_bad_schemas(void)
{
	static const gchar *const bad[] = {
		/* not a list */
		"settings: 3\n",
		"settings:\n  name: x\n",
		/* entries */
		"settings:\n  - 3\n",
		"settings:\n  - type: int\n",
		"settings:\n  - name: Bad Name\n    type: int\n",
		"settings:\n  - name: x\n    type: number\n",
		"settings:\n  - name: x\n",
		"settings:\n  - name: x\n    type: int\n  - name: x\n    type: bool\n",
		"settings:\n  - name: x\n    type: int\n    colour: red\n",
		/* defaults */
		"settings:\n  - name: x\n    type: int\n    default: 2.5\n",
		"settings:\n  - name: x\n    type: bool\n    default: maybe\n",
		"settings:\n  - name: x\n    type: float\n    default: 20\n    max: 10\n",
		"settings:\n  - name: x\n    type: int\n    min: 5\n",
		"settings:\n  - name: x\n    type: int\n    default: [1, 2]\n",
		/* ranges and choices */
		"settings:\n  - name: x\n    type: int\n    min: 9\n    max: 2\n    default: 3\n",
		"settings:\n  - name: x\n    type: bool\n    min: 0\n",
		"settings:\n  - name: x\n    type: float\n    max: lots\n",
		"settings:\n  - name: x\n    type: enum\n",
		"settings:\n  - name: x\n    type: enum\n    choices: []\n",
		"settings:\n  - name: x\n    type: enum\n    choices: [a, a]\n",
		"settings:\n  - name: x\n    type: enum\n    choices: [a, b]\n    default: c\n",
		"settings:\n  - name: x\n    type: string\n    choices: [a]\n",
		NULL
	};
	guint i;

	for (i = 0; bad[i] != NULL; i++) {
		g_autoptr(GVariant) extra = NULL;
		g_autoptr(GVariant) settings = NULL;
		g_autoptr(GPtrArray) schema = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(LfModSettings) store = NULL;

		extra = manifest_extra(bad[i]);
		settings = g_variant_lookup_value(extra, "settings", NULL);
		g_assert_nonnull(settings);
		schema = lf_mod_settings_parse_schema(settings, &error);
		if (schema != NULL)
			g_error("schema %u was accepted:\n%s", i, bad[i]);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		/* registering the manifest fails the same way and registers nothing */
		store = lf_mod_settings_new();
		g_assert_false(lf_mod_settings_register_from_manifest(store, "test-mod", extra, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_assert_false(lf_mod_settings_has_mod(store, "test-mod"));
	}

	/* no settings at all is fine */
	{
		g_autoptr(GVariant) extra = NULL;
		g_autoptr(LfModSettings) store = NULL;
		g_autoptr(GError) error = NULL;

		extra = manifest_extra("description: none\n");
		store = lf_mod_settings_new();
		g_assert_true(lf_mod_settings_register_from_manifest(store, "test-mod", extra, &error));
		g_assert_no_error(error);
		g_assert_false(lf_mod_settings_has_mod(store, "test-mod"));
	}
}

/* counts "changed" and the hook */
typedef struct {
	guint  signals;
	guint  hooks;
	gchar *value;
} Changes;

static void
on_changed(
	LfModSettings *store,
	const gchar   *mod_id,
	const gchar   *name,
	gpointer       user_data
){
	(void)store;
	(void)mod_id;
	(void)name;
	((Changes *)user_data)->signals++;
}

static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Changes *changes;

	changes = (Changes *)user_data;
	changes->hooks++;
	g_free(changes->value);
	changes->value = g_strdup_printf("%s.%s=%s", lf_hook_event_get_string(event, "mod"),
	                                 lf_hook_event_get_string(event, "name"),
	                                 lf_hook_event_get_string(event, "value"));
	return FALSE;
}

/* a store with the good schema registered as "test-mod" */
static LfModSettings *
good_store(void)
{
	g_autoptr(GVariant) extra = NULL;
	g_autoptr(GError) error = NULL;
	LfModSettings *store;

	extra = manifest_extra(good_schema);
	store = lf_mod_settings_new();
	g_assert_true(lf_mod_settings_register_from_manifest(store, "test-mod", extra, &error));
	g_assert_no_error(error);
	return store;
}

static void
test_values(void)
{
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) mods = NULL;
	g_autofree gchar *text = NULL;
	Changes changes = { 0, 0, NULL };

	store = good_store();
	hooks = lf_hook_bus_new();
	lf_mod_settings_set_hooks(store, hooks);
	g_signal_connect(store, "changed", G_CALLBACK(on_changed), &changes);
	lf_hook_bus_connect(hooks, LF_HOOK_MOD_SETTING_CHANGED, on_hook, &changes, NULL, LF_HOOK_PRIORITY_DEFAULT);
	mods = lf_mod_settings_list_mods(store);
	g_assert_cmpstrv(mods, ((const gchar *[]){ "test-mod", NULL }));

	/* defaults */
	g_assert_cmpfloat(lf_mod_settings_get_double(store, "test-mod", "multiplier", 0.0), ==, 2.0);
	g_assert_cmpint(lf_mod_settings_get_int(store, "test-mod", "count", 0), ==, 3);
	g_assert_true(lf_mod_settings_get_boolean(store, "test-mod", "enabled", FALSE));
	g_assert_cmpint(lf_mod_settings_get_int(store, "test-mod", "missing", -7), ==, -7);
	g_assert_null(lf_mod_settings_get_value(store, "other-mod", "count"));

	/* typed values; an integer is a fine float, text is parsed */
	g_assert_true(lf_mod_settings_set_value(store, "test-mod", "multiplier", g_variant_new_int64(4), &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_mod_settings_get_double(store, "test-mod", "multiplier", 0.0), ==, 4.0);
	g_assert_true(lf_mod_settings_set_text(store, "test-mod", "count", "5", &error));
	g_assert_true(lf_mod_settings_set_text(store, "test-mod", "enabled", "off", &error));
	g_assert_true(lf_mod_settings_set_value(store, "test-mod", "mode", g_variant_new_string("piles"), &error));
	g_assert_no_error(error);
	text = lf_mod_settings_get_text(store, "test-mod", "mode");
	g_assert_cmpstr(text, ==, "piles");
	g_assert_cmpuint(changes.signals, ==, 4);
	g_assert_cmpuint(changes.hooks, ==, 4);
	g_assert_cmpstr(changes.value, ==, "test-mod.mode=piles");

	/* the same value again: no notification */
	g_assert_true(lf_mod_settings_set_text(store, "test-mod", "mode", "piles", &error));
	g_assert_cmpuint(changes.signals, ==, 4);

	/* refusals change nothing */
	g_assert_false(lf_mod_settings_set_text(store, "test-mod", "multiplier", "11", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_mod_settings_set_value(store, "test-mod", "count", g_variant_new_double(2.5), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_mod_settings_set_value(store, "test-mod", "enabled", g_variant_new_int64(1), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_mod_settings_set_text(store, "test-mod", "mode", "everything", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_mod_settings_set_text(store, "test-mod", "nothing", "1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpfloat(lf_mod_settings_get_double(store, "test-mod", "multiplier", 0.0), ==, 4.0);
	g_assert_cmpuint(changes.signals, ==, 4);

	/* reset */
	lf_mod_settings_reset(store, "test-mod", "count");
	g_assert_cmpint(lf_mod_settings_get_int(store, "test-mod", "count", 0), ==, 3);
	lf_mod_settings_reset(store, "test-mod", NULL);
	g_assert_cmpfloat(lf_mod_settings_get_double(store, "test-mod", "multiplier", 0.0), ==, 2.0);
	g_assert_cmpuint(changes.signals, ==, 8);
	g_free(changes.value);
}

static void
test_persistence(void)
{
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfModSettings) again = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *before = NULL;

	/* the default path follows the account's config directory */
	path = lf_mod_settings_get_default_path();
	expected = g_build_filename(g_get_user_config_dir(), "librefall", LF_MOD_SETTINGS_FILE_NAME, NULL);
	g_assert_cmpstr(path, ==, expected);

	/* values written at once; defaults are not written */
	store = good_store();
	lf_mod_settings_set_path(store, path);
	g_assert_true(lf_mod_settings_load(store, &error));
	g_assert_no_error(error);
	g_assert_true(lf_mod_settings_set_text(store, "test-mod", "multiplier", "3.5", &error));
	g_assert_true(lf_mod_settings_set_text(store, "test-mod", "mode", "bodies", &error));
	g_assert_no_error(error);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_nonnull(strstr(text, "version: 1"));
	g_assert_nonnull(strstr(text, "multiplier"));
	g_assert_null(strstr(text, "greeting"));

	/* a mod the file knows but no schema yet: its values wait and survive a save */
	g_clear_pointer(&text, g_free);
	g_assert_true(g_file_set_contents(path,
		"version: 1\n"
		"mods:\n"
		"  test-mod:\n"
		"    multiplier: \"3.5\"\n"
		"    mode: bodies\n"
		"    count: \"99\"\n"
		"  later-mod:\n"
		"    speed: \"7\"\n", -1, &error));
	again = lf_mod_settings_new();
	lf_mod_settings_set_path(again, path);
	g_assert_true(lf_mod_settings_load(again, &error));
	g_assert_no_error(error);
	g_clear_object(&store);
	store = good_store();
	lf_mod_settings_set_path(store, path);
	g_assert_true(lf_mod_settings_load(store, &error));
	g_assert_cmpfloat(lf_mod_settings_get_double(store, "test-mod", "multiplier", 0.0), ==, 3.5);
	text = lf_mod_settings_get_text(store, "test-mod", "mode");
	g_assert_cmpstr(text, ==, "bodies");
	/* 99 is above count's max: the default */
	g_assert_cmpint(lf_mod_settings_get_int(store, "test-mod", "count", 0), ==, 3);
	g_assert_true(lf_mod_settings_save(store, &error));
	g_clear_pointer(&text, g_free);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_nonnull(strstr(text, "later-mod"));

	/* a malformed file is refused and changes nothing */
	before = lf_mod_settings_get_text(store, "test-mod", "multiplier");
	g_assert_true(g_file_set_contents(path, "mods:\n  test-mod: [1, 2]\n", -1, &error));
	g_assert_false(lf_mod_settings_load(store, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&text, g_free);
	text = lf_mod_settings_get_text(store, "test-mod", "multiplier");
	g_assert_cmpstr(text, ==, before);
	g_assert_true(g_file_set_contents(path, "version: 9\n", -1, &error));
	g_assert_false(lf_mod_settings_load(store, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
}

/* --- the mod host: bad schemas fail the mod, lf.mod.* in a Lua mod --- */

/* dfmod-settings: a bundle @name whose modsettings is @text */
static LfDfmod *
settings_bundle(
	const gchar *name,
	const gchar *text
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfTestDfmodAsset asset;
	LfDfmod *mod;

	memset(&asset, 0, sizeof(asset));
	asset.kind = LF_TEST_DFMOD_TEXT;
	asset.name = "modsettings";
	asset.container = "assets/game/mods/test/modsettings.json";
	asset.data = g_bytes_new_static(text, strlen(text));
	bytes = lf_test_dfmod_build(NULL, &asset, 1);
	g_bytes_unref(asset.data);
	mod = lf_dfmod_new_from_bytes(bytes, name, &error);
	g_assert_no_error(error);
	return mod;
}

/* a Lua number, integer or floating */
static gint
value_number(const GValue *value)
{
	if (G_VALUE_HOLDS_INT64(value))
		return (gint)g_value_get_int64(value);
	if (G_VALUE_HOLDS_DOUBLE(value))
		return (gint)g_value_get_double(value);
	g_assert_not_reached();
	return 0;
}

static gchar *
write_mod(
	const gchar *root,
	const gchar *id,
	const gchar *settings,
	const gchar *script
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *yaml = NULL;
	g_autofree gchar *lua = NULL;

	dir = g_build_filename(root, id, NULL);
	manifest = g_strdup_printf("id: %s\nname: %s\nversion: \"1\"\ntype: script\nentry_point: main.lua\n%s",
	                           id, id, settings);
	yaml = write_file(dir, "mod.yaml", manifest);
	lua = write_file(dir, "main.lua", script);
	return g_strdup(dir);
}

static void
test_host(void)
{
	g_autoptr(LfDfmod) bundle = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *good = NULL;
	g_autofree gchar *broken = NULL;
	LfModSettings *store;
	const gchar *state;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	root = g_build_filename(g_get_user_data_dir(), "librefall", "mods", NULL);
	good = write_mod(root, "settings-mod",
		"settings:\n"
		"  - name: amount\n"
		"    type: int\n"
		"    default: 3\n"
		"    min: 0\n"
		"    max: 10\n"
		"  - name: label\n"
		"    type: string\n"
		"    default: hi\n",
		"seen = {}\n"
		"function on_setting(name) seen[#seen + 1] = name .. '=' .. tostring(lf.mod.setting(name)) end\n"
		"lf.mod.on_setting('on_setting')\n"
		"start = lf.mod.setting('amount')\n"
		"names = lf.mod.settings()\n"
		"kind = lf.mod.setting_type('amount')\n"
		"lf.mod.set_setting('amount', 7)\n"
		"ok, why = pcall(lf.mod.set_setting, 'amount', 70)\n"
		"refused = not ok\n"
		"after = lf.mod.setting('amount')\n"
		"lf.mod.set_setting('label', 'there')\n"
		"default_label = lf.mod.setting_default('label')\n"
		"unknown = lf.mod.setting('nope')\n");
	broken = write_mod(root, "broken-settings", "settings:\n  - name: x\n    type: wrong\n", "x = 1\n");

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	host = lf_mod_host_new(config, hooks, NULL);
	store = lf_mod_host_get_settings(host);
	g_assert_nonnull(store);
	/* dfmod-settings: a bundle's registration outlives the discovery */
	bundle = settings_bundle("hostmod", "{ \"Sections\": [ { \"Name\": \"S\", \"Keys\": ["
	                         " { \"Value\": true, \"Name\": \"On\" } ] } ] }");
	lf_dfmod_set_settings_store(bundle, store);
	g_assert_cmpuint(lf_mod_host_discover(host, &error), ==, 2);
	g_assert_no_error(error);
	g_assert_true(lf_mod_settings_has_mod(store, "dfmod:hostmod"));
	/* the schemas were checked at discovery: the broken mod failed */
	g_assert_true(lf_mod_settings_has_mod(store, "settings-mod"));
	g_assert_false(lf_mod_settings_has_mod(store, "broken-settings"));
	g_assert_true(lf_mod_host_get_mod_info(host, "broken-settings", NULL, NULL, &state, NULL));
	g_assert_cmpstr(state, ==, "failed");
	g_assert_false(lf_mod_host_load_all(host, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "broken-settings"));
	g_clear_error(&error);
	g_assert_true(lf_mod_host_is_loaded(host, "settings-mod"));

	/* what the Lua mod saw */
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, "settings-mod"));
	g_assert_true(lrg_scripting_get_global(scripting, "start", &value, &error));
	g_assert_cmpint(value_number(&value), ==, 3);
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "after", &value, &error));
	g_assert_cmpint(value_number(&value), ==, 7);
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "refused", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "names", &value, &error));
	g_assert_cmpstr(g_value_get_string(&value), ==, "amount,label");
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "kind", &value, &error));
	g_assert_cmpstr(g_value_get_string(&value), ==, "int");
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "default_label", &value, &error));
	g_assert_cmpstr(g_value_get_string(&value), ==, "hi");
	g_value_unset(&value);
	g_assert_cmpint(lf_mod_settings_get_int(store, "settings-mod", "amount", 0), ==, 7);

	/* a change from outside (the window) reaches the mod's handler */
	g_assert_true(lf_mod_settings_set_text(store, "settings-mod", "amount", "9", &error));
	g_assert_no_error(error);
	g_assert_true(lrg_scripting_load_string(scripting, "check",
		"last = seen[#seen]\ncount = #seen\n", &error));
	g_assert_no_error(error);
	g_assert_true(lrg_scripting_get_global(scripting, "last", &value, &error));
	g_assert_cmpstr(g_value_get_string(&value), ==, "amount=9");
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "count", &value, &error));
	/* amount=7 and label=there from the script, amount=9 from outside */
	g_assert_cmpint(value_number(&value), ==, 3);
	g_value_unset(&value);

	/* written to the account's file */
	{
		g_autofree gchar *text = NULL;

		g_assert_true(g_file_get_contents(lf_mod_settings_get_path(store), &text, NULL, &error));
		g_assert_nonnull(strstr(text, "settings-mod"));
	}
}

/* --- the settings window --- */

static void
test_window(void)
{
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *row = NULL;
	LfTsWorld world;

	/* a new game's session: the windows need a player */
	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	ui = lf_ui_manager_new(world.config, world.hooks);
	store = good_store();

	/* no store, no windows: nothing opens */
	g_assert_false(lf_ui_mod_settings_window_open(ui, "test-mod"));
	lf_ui_mod_settings_window_set_store(ui, store);
	g_assert_true(lf_ui_mod_settings_window_get_store(ui) == store);
	g_assert_false(lf_ui_mod_settings_window_open(ui, "test-mod"));
	g_assert_true(lf_ui_hud_create(ui, session, &error));
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	g_assert_false(lf_ui_mod_settings_window_open(ui, "unknown-mod"));

	g_assert_true(lf_ui_mod_settings_window_open(ui, "test-mod"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MOD_SETTINGS));
	g_assert_cmpstr(lf_ui_mod_settings_window_get_mod(ui), ==, "test-mod");
	row = lf_ui_mod_settings_window_get_row(ui, 0);
	g_assert_cmpstr(row, ==, "Gold found: 2");
	g_clear_pointer(&row, g_free);
	g_assert_null(lf_ui_mod_settings_window_get_row(ui, 7));

	/* "+" steps the float within its range (1 .. 10: 0.45 a step) */
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row0More"));
	g_assert_cmpfloat_with_epsilon(lf_mod_settings_get_double(store, "test-mod", "multiplier", 0.0), 2.45, 1e-9);
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row0Less"));
	g_assert_cmpfloat_with_epsilon(lf_mod_settings_get_double(store, "test-mod", "multiplier", 0.0), 2.0, 1e-9);
	/* the int stops at its max */
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row1More"));
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row1More"));
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row1More"));
	g_assert_cmpint(lf_mod_settings_get_int(store, "test-mod", "count", 0), ==, 5);
	/* a bool toggles, an enum cycles, a text setting is typed */
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row2Value"));
	g_assert_false(lf_mod_settings_get_boolean(store, "test-mod", "enabled", TRUE));
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row4Value"));
	row = lf_ui_mod_settings_window_get_row(ui, 4);
	g_assert_cmpstr(row, ==, "mode: piles");
	g_clear_pointer(&row, g_free);
	/* G7: a text setting is typed: a click starts it, Escape leaves it as it was ... */
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row3Value"));
	g_assert_true(lf_ui_mod_settings_window_key(ui, "x"));
	g_assert_true(lf_ui_mod_settings_window_key(ui, "Escape"));
	row = lf_ui_mod_settings_window_get_row(ui, 3);
	g_assert_cmpstr(row, ==, "greeting: hello there");
	g_clear_pointer(&row, g_free);
	g_assert_false(lf_ui_mod_settings_window_key(ui, "x"));
	/* ... Enter keeps what was typed (Backspace erases) */
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row3Value"));
	g_assert_true(lf_ui_mod_settings_window_key(ui, "Backspace"));
	g_assert_true(lf_ui_mod_settings_window_key(ui, "e"));
	g_assert_true(lf_ui_mod_settings_window_key(ui, "Space"));
	g_assert_true(lf_ui_mod_settings_window_key(ui, "!"));
	g_assert_true(lf_ui_mod_settings_window_key(ui, "Enter"));
	row = lf_ui_mod_settings_window_get_row(ui, 3);
	g_assert_cmpstr(row, ==, "greeting: hello there !");
	g_clear_pointer(&row, g_free);
	g_assert_false(lf_ui_mod_settings_window_key(ui, "x"));
	/* numbers' buttons only: a bool row has no "+" shown */
	g_assert_false(lf_ui_mod_settings_window_click(ui, "Row2More"));

	/* reset, close */
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Reset"));
	g_assert_cmpint(lf_mod_settings_get_int(store, "test-mod", "count", 0), ==, 3);
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MOD_SETTINGS));
	g_assert_null(lf_ui_mod_settings_window_get_mod(ui));
	g_assert_false(lf_ui_mod_settings_window_click(ui, "Reset"));

	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/*
 * dfmod-settings: a Daggerfall Unity bundle's settings in the same
 * window: the slider steps within its range and the bundle reads the
 * player's value at once, the toggle toggles, the choice cycles.
 */
static void
test_window_dfmod(void)
{
	static const gchar SETTINGS[] =
		"{ \"Sections\": [ { \"Name\": \"Options\", \"Keys\": ["
		" { \"Min\": 1, \"Max\": 10, \"Value\": 6, \"Name\": \"Density\", \"Description\": \"How many\","
		"   \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.SliderIntKey\" },"
		" { \"Value\": false, \"Name\": \"Cheat\","
		"   \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.ToggleKey\" },"
		" { \"Options\": [ \"Low\", \"High\" ], \"Value\": 0, \"Name\": \"Quality\","
		"   \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.MultipleChoiceKey\" } ] } ] }";
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *row = NULL;
	LfTsWorld world;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	ui = lf_ui_manager_new(world.config, world.hooks);
	g_assert_true(lf_ui_hud_create(ui, session, &error));
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);

	mod = settings_bundle("windowmod", SETTINGS);
	store = lf_mod_settings_new();
	lf_dfmod_set_settings_store(mod, store);
	lf_ui_mod_settings_window_set_store(ui, store);

	g_assert_true(lf_ui_mod_settings_window_open(ui, "dfmod:windowmod"));
	row = lf_ui_mod_settings_window_get_row(ui, 0);
	g_assert_cmpstr(row, ==, "Density (1-10): 6");
	g_clear_pointer(&row, g_free);
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row0More"));
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, "Options", "Density", 0), ==, 7);
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row1Value"));
	g_assert_true(lf_dfmod_get_setting_boolean(mod, "Options", "Cheat", FALSE));
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Row2Value"));
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, "Options", "Quality", -1), ==, 1);
	row = lf_ui_mod_settings_window_get_row(ui, 2);
	g_assert_cmpstr(row, ==, "Quality: High");
	g_clear_pointer(&row, g_free);
	g_assert_true(lf_ui_mod_settings_window_click(ui, "Close"));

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

	g_test_add_func("/mod-settings/schema", test_schema);
	g_test_add_func("/mod-settings/bad-schemas", test_bad_schemas);
	g_test_add_func("/mod-settings/values", test_values);
	g_test_add_func("/mod-settings/persistence", test_persistence);
	g_test_add_func("/mod-settings/host", test_host);
	g_test_add_func("/mod-settings/window", test_window);
	g_test_add_func("/mod-settings/window-dfmod", test_window_dfmod);
	return g_test_run();
}
