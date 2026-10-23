/*
 * test-dfmod-settings.c - a .dfmod bundle's mod settings, changeable by the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * dfmod-settings unit.  A synthetic bundle carries a `modsettings` text
 * asset in Daggerfall Unity's layout with every key type (ToggleKey,
 * SliderIntKey, SliderFloatKey, MultipleChoiceKey, TextKey, ColorKey,
 * TupleIntKey), a key without a $type, a slider whose value is past its
 * Max, a toggle whose value is a number and a key of an unknown type.
 * Checked: the defaults and the types read (the bad keys left out, the
 * slider clamped); a store attached takes the player's values, writes
 * them to its YAML file and a new store reads them back for a newly
 * opened bundle; stored values that do not fit (out of range, the wrong
 * type, not a choice) are ignored for the defaults; a change emits
 * LfDfmod::setting-changed; the default store reaches open and later
 * bundles; two bundles of one name share one registration; lookups by id.
 * Hermetic: G_TEST_OPTION_ISOLATE_DIRS, files in a temporary directory.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-dfmod.h"

#define ID "dfmod:settingsmod"

static const gchar SETTINGS[] =
	"{ \"Version\": \"1\", \"Sections\": ["
	" { \"Name\": \"General\", \"Description\": \"General settings\", \"IsAdvanced\": false, \"Keys\": ["
	"  { \"Min\": 1, \"Max\": 10, \"Value\": 6, \"Name\": \"CropDensity\","
	"    \"Description\": \"Sets the density of crops in cropfields\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.SliderIntKey\" },"
	"  { \"Value\": true, \"Name\": \"Smoke\", \"Description\": \"Chimneys smoke\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.ToggleKey\" },"
	"  { \"Min\": 0.5, \"Max\": 2.0, \"Value\": 1.25, \"Name\": \"Scale\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.SliderFloatKey\" },"
	"  { \"Options\": [ \"Low\", \"Medium\", \"High\" ], \"Value\": 1, \"Name\": \"Quality\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.MultipleChoiceKey\" },"
	" ] },"
	" { \"Name\": \"Extra\", \"Keys\": ["
	"  { \"Value\": \"hello\", \"Name\": \"Greeting\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.TextKey\" },"
	"  { \"Value\": { \"r\": 255, \"g\": 128, \"b\": 0, \"a\": 255 }, \"Name\": \"Tint\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.ColorKey\" },"
	"  { \"Value\": { \"First\": 2, \"Second\": 5 }, \"Name\": \"Range\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.TupleIntKey\" },"
	"  { \"Value\": 4, \"Name\": \"Plain\" },"
	"  { \"Min\": 1, \"Max\": 10, \"Value\": 50, \"Name\": \"TooBig\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.SliderIntKey\" },"
	"  { \"Value\": 3, \"Name\": \"BadToggle\","
	"    \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.ToggleKey\" },"
	"  { \"Value\": 1, \"Name\": \"Mystery\", \"$type\": \"Some.Other.FancyKey\" }"
	" ] } ] }";

/* a bundle named @name carrying SETTINGS (or @text) */
static LfDfmod *
open_bundle(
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
	asset.container = "assets/game/mods/settingsmod/modsettings.json";
	asset.data = g_bytes_new_static(text != NULL ? text : SETTINGS, strlen(text != NULL ? text : SETTINGS));
	bytes = lf_test_dfmod_build(NULL, &asset, 1);
	g_bytes_unref(asset.data);
	mod = lf_dfmod_new_from_bytes(bytes, name, &error);
	g_assert_no_error(error);
	g_assert_nonnull(mod);
	return mod;
}

/* the kinds, defaults, ranges and choices read from the document */
static void
test_defaults(void)
{
	g_autoptr(LfDfmod) mod = NULL;
	g_autofree gchar *text = NULL;
	const gchar * const *choices;
	LfModSetting *setting;
	GPtrArray *schema;
	gdouble low;
	gdouble high;

	mod = open_bundle("settingsmod", NULL);
	g_assert_cmpstr(lf_dfmod_get_settings_id(mod), ==, ID);
	schema = lf_dfmod_get_settings(mod);
	/* 11 keys, BadToggle and Mystery left out */
	g_assert_cmpuint(schema->len, ==, 9);
	g_assert_null(lf_dfmod_find_setting(mod, NULL, "BadToggle"));
	g_assert_null(lf_dfmod_find_setting(mod, NULL, "Mystery"));
	g_assert_null(lf_dfmod_get_settings_store(mod));

	/* --- SliderIntKey: "Section.Key", its range on the label --- */
	setting = lf_dfmod_find_setting(mod, "General", "CropDensity");
	g_assert_nonnull(setting);
	g_assert_cmpstr(lf_mod_setting_get_name(setting), ==, "General.CropDensity");
	g_assert_cmpstr(lf_mod_setting_get_label(setting), ==, "CropDensity (1-10)");
	g_assert_cmpstr(lf_mod_setting_get_description(setting), ==, "Sets the density of crops in cropfields");
	g_assert_cmpint(lf_mod_setting_get_kind(setting), ==, LF_MOD_SETTING_KIND_INT);
	g_assert_true(lf_mod_setting_get_range(setting, &low, &high));
	g_assert_cmpfloat(low, ==, 1.0);
	g_assert_cmpfloat(high, ==, 10.0);
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, "General", "CropDensity", -1), ==, 6);
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "CropDensity", -1), ==, 6);
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, "Extra", "CropDensity", -1), ==, -1);

	/* --- the other types --- */
	g_assert_true(lf_dfmod_get_setting_boolean(mod, "General", "Smoke", FALSE));
	g_assert_cmpint(lf_mod_setting_get_kind(lf_dfmod_find_setting(mod, NULL, "Scale")), ==,
	                LF_MOD_SETTING_KIND_FLOAT);
	g_assert_cmpfloat_with_epsilon(lf_dfmod_get_setting_double(mod, NULL, "Scale", 0.0), 1.25, 1e-9);
	setting = lf_dfmod_find_setting(mod, NULL, "Quality");
	g_assert_cmpint(lf_mod_setting_get_kind(setting), ==, LF_MOD_SETTING_KIND_ENUM);
	choices = lf_mod_setting_get_choices(setting);
	g_assert_cmpuint(g_strv_length((gchar **)choices), ==, 3);
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "Quality", -1), ==, 1);
	text = lf_dfmod_get_setting_string(mod, NULL, "Quality");
	g_assert_cmpstr(text, ==, "Medium");
	g_clear_pointer(&text, g_free);
	text = lf_dfmod_get_setting_string(mod, "Extra", "Greeting");
	g_assert_cmpstr(text, ==, "hello");
	g_clear_pointer(&text, g_free);
	text = lf_dfmod_get_setting_string(mod, NULL, "Tint");
	g_assert_cmpstr(text, ==, "#FF8000FF");
	g_clear_pointer(&text, g_free);
	text = lf_dfmod_get_setting_string(mod, NULL, "Range");
	g_assert_cmpstr(text, ==, "2, 5");
	/* no $type: typed by its value */
	g_assert_cmpint(lf_mod_setting_get_kind(lf_dfmod_find_setting(mod, NULL, "Plain")), ==,
	                LF_MOD_SETTING_KIND_INT);
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "Plain", -1), ==, 4);
	/* past its Max: clamped */
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "TooBig", -1), ==, 10);

	/* --- wrong-type reads give the fallback; unknown keys too --- */
	g_assert_true(lf_dfmod_get_setting_boolean(mod, NULL, "CropDensity", TRUE));
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "Greeting", 7), ==, 7);
	g_assert_null(lf_dfmod_get_setting(mod, NULL, "Nothing"));
	g_assert_null(lf_dfmod_get_setting_string(mod, NULL, "Nothing"));
}

/* a bundle without settings, and a document that does not read */
static void
test_no_settings(void)
{
	g_autoptr(LfDfmod) broken = NULL;
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(GError) error = NULL;

	broken = open_bundle("brokenmod", "{ \"Sections\": [ ");
	g_assert_cmpuint(lf_dfmod_get_settings(broken)->len, ==, 0);
	store = lf_mod_settings_new();
	lf_dfmod_set_settings_store(broken, store);
	g_assert_false(lf_mod_settings_has_mod(store, "dfmod:brokenmod"));
	g_assert_false(lf_dfmod_set_setting(broken, NULL, "Anything", g_variant_new_boolean(TRUE), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
on_setting_changed(
	LfDfmod     *mod,
	const gchar *section,
	const gchar *key,
	gpointer     user_data
){
	(void)mod;
	g_string_append_printf((GString *)user_data, "%s.%s;", section, key);
}

/* the player's values: set, persisted, read back, checked */
static void
test_player_values(void)
{
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmod) reopened = NULL;
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfModSettings) again = NULL;
	g_autoptr(GString) changes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *file = NULL;

	dir = g_dir_make_tmp("lf-dfmod-settings-XXXXXX", &error);
	g_assert_no_error(error);
	path = g_build_filename(dir, LF_MOD_SETTINGS_FILE_NAME, NULL);

	/* --- registered with the bundle's title --- */
	mod = open_bundle("settingsmod", NULL);
	store = lf_mod_settings_new();
	lf_mod_settings_set_path(store, path);
	changes = g_string_new(NULL);
	g_signal_connect(mod, "setting-changed", G_CALLBACK(on_setting_changed), changes);
	g_assert_false(lf_dfmod_set_setting(mod, NULL, "Smoke", g_variant_new_boolean(FALSE), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	lf_dfmod_set_settings_store(mod, store);
	g_assert_true(lf_dfmod_get_settings_store(mod) == store);
	g_assert_true(lf_mod_settings_has_mod(store, ID));
	g_assert_cmpstr(lf_mod_settings_get_title(store, ID), ==, "settingsmod");
	g_assert_cmpuint(lf_mod_settings_get_schema(store, ID)->len, ==, 9);

	/* --- changes: the signal, the value, the file --- */
	g_assert_true(lf_dfmod_set_setting(mod, "General", "CropDensity", g_variant_new_int64(9), &error));
	g_assert_no_error(error);
	g_assert_true(lf_mod_settings_set_text(store, ID, "General.Smoke", "false", &error));
	g_assert_no_error(error);
	g_assert_true(lf_dfmod_set_setting(mod, NULL, "Quality", g_variant_new_string("High"), &error));
	g_assert_no_error(error);
	g_assert_cmpstr(changes->str, ==, "General.CropDensity;General.Smoke;General.Quality;");
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "CropDensity", -1), ==, 9);
	g_assert_false(lf_dfmod_get_setting_boolean(mod, NULL, "Smoke", TRUE));
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "Quality", -1), ==, 2);
	g_assert_true(g_file_get_contents(path, &file, NULL, NULL));
	g_assert_nonnull(strstr(file, "dfmod:settingsmod"));
	g_assert_nonnull(strstr(file, "General.CropDensity"));

	/* --- refused: out of range, the wrong type, not a choice --- */
	g_assert_false(lf_dfmod_set_setting(mod, NULL, "CropDensity", g_variant_new_int64(11), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_dfmod_set_setting(mod, NULL, "Smoke", g_variant_new_int64(1), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_dfmod_set_setting(mod, NULL, "Quality", g_variant_new_string("Ultra"), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "CropDensity", -1), ==, 9);

	/* --- a new store and a newly opened bundle read them back --- */
	g_signal_handlers_disconnect_by_data(mod, changes);
	g_clear_object(&mod);
	g_assert_false(lf_mod_settings_has_mod(store, ID));   /* the last bundle gone */
	again = lf_mod_settings_new();
	lf_mod_settings_set_path(again, path);
	g_assert_true(lf_mod_settings_load(again, &error));
	g_assert_no_error(error);
	reopened = open_bundle("settingsmod", NULL);
	lf_dfmod_set_settings_store(reopened, again);
	g_assert_cmpint(lf_dfmod_get_setting_int(reopened, NULL, "CropDensity", -1), ==, 9);
	g_assert_false(lf_dfmod_get_setting_boolean(reopened, NULL, "Smoke", TRUE));
	g_assert_cmpint(lf_dfmod_get_setting_int(reopened, NULL, "Quality", -1), ==, 2);
	/* untouched keys keep the bundle's defaults */
	g_assert_cmpfloat_with_epsilon(lf_dfmod_get_setting_double(reopened, NULL, "Scale", 0.0), 1.25, 1e-9);

	/* --- reset: the defaults again --- */
	lf_mod_settings_reset(again, ID, NULL);
	g_assert_cmpint(lf_dfmod_get_setting_int(reopened, NULL, "CropDensity", -1), ==, 6);

	g_clear_object(&reopened);
	g_unlink(path);
	g_rmdir(dir);
}

/* a hand-edited file with values that do not fit: ignored, the defaults kept */
static void
test_bad_stored_values(void)
{
	static const gchar FILE_TEXT[] =
		"version: 1\n"
		"mods:\n"
		"  \"dfmod:settingsmod\":\n"
		"    General.CropDensity: \"99\"\n"
		"    General.Smoke: \"maybe\"\n"
		"    General.Quality: \"Ultra\"\n"
		"    General.Scale: \"1.5\"\n";
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;

	dir = g_dir_make_tmp("lf-dfmod-settings-XXXXXX", &error);
	g_assert_no_error(error);
	path = g_build_filename(dir, LF_MOD_SETTINGS_FILE_NAME, NULL);
	g_assert_true(g_file_set_contents(path, FILE_TEXT, -1, NULL));
	store = lf_mod_settings_new();
	lf_mod_settings_set_path(store, path);
	g_assert_true(lf_mod_settings_load(store, &error));
	g_assert_no_error(error);
	mod = open_bundle("settingsmod", NULL);
	lf_dfmod_set_settings_store(mod, store);
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "CropDensity", -1), ==, 6);
	g_assert_true(lf_dfmod_get_setting_boolean(mod, NULL, "Smoke", FALSE));
	g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, "Quality", -1), ==, 1);
	/* the one that fits applies */
	g_assert_cmpfloat_with_epsilon(lf_dfmod_get_setting_double(mod, NULL, "Scale", 0.0), 1.5, 1e-9);
	g_clear_object(&mod);
	g_unlink(path);
	g_rmdir(dir);
}

/* the default store: open and later bundles join it; lookups by id;
 * two bundles of one name share one registration */
static void
test_default_store(void)
{
	g_autoptr(LfDfmod) first = NULL;
	g_autoptr(LfDfmod) second = NULL;
	g_autoptr(LfDfmod) found = NULL;
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(GError) error = NULL;

	first = open_bundle("sharedmod", NULL);
	g_assert_null(lf_dfmod_lookup("dfmod:nothing"));
	found = lf_dfmod_lookup("dfmod:sharedmod");
	g_assert_true(found == first);
	g_clear_object(&found);

	store = lf_mod_settings_new();
	lf_dfmod_set_default_settings_store(store);
	g_assert_true(lf_dfmod_get_default_settings_store() == store);
	g_assert_true(lf_dfmod_get_settings_store(first) == store);
	g_assert_true(lf_mod_settings_has_mod(store, "dfmod:sharedmod"));
	g_assert_true(lf_dfmod_set_setting(first, NULL, "CropDensity", g_variant_new_int64(2), &error));
	g_assert_no_error(error);

	/* a second bundle of the name: the same values, one registration */
	second = open_bundle("sharedmod", NULL);
	g_assert_true(lf_dfmod_get_settings_store(second) == store);
	g_assert_cmpint(lf_dfmod_get_setting_int(second, NULL, "CropDensity", -1), ==, 2);
	found = lf_dfmod_lookup("dfmod:sharedmod");
	g_assert_true(found == second);   /* the latest opened */
	g_clear_object(&found);
	g_clear_object(&first);
	g_assert_true(lf_mod_settings_has_mod(store, "dfmod:sharedmod"));
	g_assert_cmpint(lf_dfmod_get_setting_int(second, NULL, "CropDensity", -1), ==, 2);
	g_clear_object(&second);
	g_assert_false(lf_mod_settings_has_mod(store, "dfmod:sharedmod"));
	g_assert_null(lf_dfmod_lookup("dfmod:sharedmod"));

	/* the store's reference is weak */
	g_clear_object(&store);
	g_assert_null(lf_dfmod_get_default_settings_store());
}

/* lf_mod_setting_new(): the looser names, the default checked */
static void
test_setting_new(void)
{
	g_autoptr(LfModSetting) ok = NULL;
	g_autoptr(LfModSetting) bad = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar *const choices[] = { "a", "b", NULL };

	ok = lf_mod_setting_new("Section.Some Key", LF_MOD_SETTING_KIND_ENUM, NULL, NULL,
	                        g_variant_new_string("b"), -G_MAXDOUBLE, G_MAXDOUBLE, choices, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_mod_setting_get_label(ok), ==, "Section.Some Key");
	bad = lf_mod_setting_new("x", LF_MOD_SETTING_KIND_INT, NULL, NULL, g_variant_new_int64(20), 1.0, 10.0,
	                         NULL, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	bad = lf_mod_setting_new("", LF_MOD_SETTING_KIND_BOOL, NULL, NULL, g_variant_new_boolean(TRUE),
	                         -G_MAXDOUBLE, G_MAXDOUBLE, NULL, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	bad = lf_mod_setting_new("e", LF_MOD_SETTING_KIND_ENUM, NULL, NULL, g_variant_new_string("a"),
	                         -G_MAXDOUBLE, G_MAXDOUBLE, NULL, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/dfmod-settings/defaults", test_defaults);
	g_test_add_func("/dfmod-settings/no-settings", test_no_settings);
	g_test_add_func("/dfmod-settings/player-values", test_player_values);
	g_test_add_func("/dfmod-settings/bad-stored-values", test_bad_stored_values);
	g_test_add_func("/dfmod-settings/default-store", test_default_store);
	g_test_add_func("/dfmod-settings/setting-new", test_setting_new);
	return g_test_run();
}
