/*
 * test-look.c - U8.8: the colour presets, the grade and the ambient floor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The presets' parameters and their mapping onto libregnum's
 * LrgColorGrade (classic is the identity), the options adjusting a
 * preset, the floor in every space, the lighting's ambient in the
 * fixture's dungeon with and without a floor, YAML and the script
 * functions (docs/look/colour.org).
 */

#include <librefall.h>
#include <libregnum.h>
#include <string.h>

#include "fixtures/lf-test-session.h"

#define EPS (0.002f)

static const gfloat samples[5][3] = {
	{ 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 0.25f, 0.25f, 0.25f },
	{ 0.5f, 0.3f, 0.1f }, { 0.9f, 0.1f, 0.4f }
};

static gfloat
luminance(const gfloat *c)
{
	return c[0] * 0.2126f + c[1] * 0.7152f + c[2] * 0.0722f;
}

/* the spread of a colour around its luminance (its saturation) */
static gfloat
spread(const gfloat *c)
{
	gfloat lum;

	lum = luminance(c);
	return fabsf(c[0] - lum) + fabsf(c[1] - lum) + fabsf(c[2] - lum);
}

static void
test_presets(void)
{
	gint p;

	/* classic: the identity and no floor; every other preset changes the view */
	for (p = 0; p < LF_COLOUR_PRESET_COUNT; p++) {
		g_autoptr(LfColourGrade) look = lf_colour_grade_new_for_preset((LfColourPreset)p);
		g_autoptr(LrgColorGrade) effect = lrg_color_grade_new();

		g_assert_cmpint(look->preset, ==, p);
		lf_colour_grade_configure(look, effect);
		g_assert_cmpint(lf_colour_grade_is_identity(look), ==, p == LF_COLOUR_PRESET_CLASSIC);
		g_assert_cmpint(lrg_color_grade_is_identity(effect), ==, p == LF_COLOUR_PRESET_CLASSIC);
		g_assert_cmpint(lf_colour_grade_has_floor(look), ==, p != LF_COLOUR_PRESET_CLASSIC);
		g_assert_nonnull(lf_colour_preset_get_label((LfColourPreset)p));
		g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_COLOUR_PRESET, p), !=, NULL);
	}
	/* an unknown preset falls back to classic */
	{
		g_autoptr(LfColourGrade) look = lf_colour_grade_new_for_preset((LfColourPreset)99);

		g_assert_cmpint(look->preset, ==, LF_COLOUR_PRESET_CLASSIC);
		g_assert_true(lf_colour_grade_is_identity(look));
		g_assert_cmpstr(lf_colour_preset_get_label((LfColourPreset)99), ==, "?");
	}
}

static void
test_mapping(void)
{
	g_autoptr(LfColourGrade) classic = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_CLASSIC);
	g_autoptr(LfColourGrade) bright = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_BRIGHT);
	g_autoptr(LfColourGrade) soft = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_SOFT);
	g_autoptr(LfColourGrade) vivid = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_VIVID);
	g_autoptr(LrgColorGrade) effect = lrg_color_grade_new();
	gfloat out[3];
	gfloat ref[3];
	guint i;

	/* classic changes no colour */
	for (i = 0; i < G_N_ELEMENTS(samples); i++) {
		lf_colour_grade_apply_rgb(classic, samples[i], out);
		g_assert_cmpfloat_with_epsilon(out[0], samples[i][0], EPS);
		g_assert_cmpfloat_with_epsilon(out[1], samples[i][1], EPS);
		g_assert_cmpfloat_with_epsilon(out[2], samples[i][2], EPS);
	}

	/* the parameters reach the effect as they are */
	lf_colour_grade_configure(bright, effect);
	g_assert_cmpfloat_with_epsilon(lrg_color_grade_get_exposure(effect), (gfloat)bright->exposure, EPS);
	g_assert_cmpfloat_with_epsilon(lrg_color_grade_get_saturation(effect), (gfloat)bright->saturation, EPS);
	g_assert_cmpfloat_with_epsilon(lrg_color_grade_get_contrast(effect), (gfloat)bright->contrast, EPS);
	g_assert_cmpfloat_with_epsilon(lrg_color_grade_get_temperature(effect), (gfloat)bright->warmth, EPS);
	{
		gfloat r;
		gfloat g;
		gfloat b;

		lrg_color_grade_get_gamma(effect, &r, &g, &b);
		g_assert_cmpfloat_with_epsilon(r, (gfloat)bright->gamma, EPS);
		g_assert_cmpfloat_with_epsilon(b, (gfloat)bright->gamma, EPS);
		lrg_color_grade_get_gain(effect, &r, &g, &b);
		g_assert_cmpfloat_with_epsilon(g, 1.0f, EPS);
	}
	/* and the view is what the effect makes of a colour */
	lf_colour_grade_apply_rgb(bright, samples[3], out);
	lrg_color_grade_apply_rgb(effect, samples[3], ref);
	g_assert_cmpfloat_with_epsilon(out[0], ref[0], EPS);
	g_assert_cmpfloat_with_epsilon(out[2], ref[2], EPS);

	/* bright lifts a dark grey, keeps black black */
	lf_colour_grade_apply_rgb(bright, samples[2], out);
	g_assert_cmpfloat(luminance(out), >, 0.25f + 0.1f);
	lf_colour_grade_apply_rgb(bright, samples[0], out);
	g_assert_cmpfloat_with_epsilon(luminance(out), 0.0f, EPS);
	/* soft calms the colour and warms it; vivid strengthens it */
	lf_colour_grade_apply_rgb(soft, samples[4], out);
	g_assert_cmpfloat(spread(out), <, spread(samples[4]));
	lf_colour_grade_apply_rgb(soft, samples[2], out);
	g_assert_cmpfloat(out[0], >, out[2]);
	lf_colour_grade_apply_rgb(vivid, samples[3], out);
	g_assert_cmpfloat(spread(out), >, spread(samples[3]));
}

static void
test_options(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfColourGrade) defaults = NULL;
	g_autoptr(LfColourGrade) adjusted = NULL;
	g_autoptr(LfColourGrade) preset = NULL;
	g_autoptr(GError) error = NULL;
	gint value;

	/* a plain configuration is the base game */
	defaults = lf_colour_grade_new_from_config(config);
	g_assert_cmpint(defaults->preset, ==, LF_COLOUR_PRESET_CLASSIC);
	g_assert_true(lf_colour_grade_is_identity(defaults));
	g_assert_false(lf_colour_grade_has_floor(defaults));

	/* the options adjust the preset: added, multiplied, the higher floor */
	g_object_set(config, "colour-preset", LF_COLOUR_PRESET_BRIGHT, "colour-exposure", 0.5,
	             "colour-saturation", 0.5, "colour-warmth", 0.99, "colour-gamma", 2.0,
	             "colour-contrast", 1.2, "colour-dungeon-ambient-floor", 0.9,
	             "colour-night-ambient-floor", 0.0, NULL);
	adjusted = lf_colour_grade_new_from_config(config);
	preset = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_BRIGHT);
	g_assert_cmpfloat_with_epsilon(adjusted->exposure, preset->exposure + 0.5, EPS);
	g_assert_cmpfloat_with_epsilon(adjusted->saturation, preset->saturation * 0.5, EPS);
	g_assert_cmpfloat_with_epsilon(adjusted->warmth, 1.0, EPS);
	g_assert_cmpfloat_with_epsilon(adjusted->gamma, preset->gamma * 2.0, EPS);
	g_assert_cmpfloat_with_epsilon(adjusted->contrast, preset->contrast * 1.2, EPS);
	g_assert_cmpfloat_with_epsilon(adjusted->dungeon_floor, 0.9, EPS);
	g_assert_cmpfloat_with_epsilon(adjusted->night_floor, preset->night_floor, EPS);

	/* the nicks are the YAML values; a bad one leaves the option alone */
	g_assert_true(lf_config_load_yaml_data(config, "colour:\n  preset: vivid\n", -1, &error));
	g_assert_no_error(error);
	g_object_get(config, "colour-preset", &value, NULL);
	g_assert_cmpint(value, ==, LF_COLOUR_PRESET_VIVID);
	g_assert_false(lf_config_load_yaml_data(config, "colour:\n  preset: neon\n", -1, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_object_get(config, "colour-preset", &value, NULL);
	g_assert_cmpint(value, ==, LF_COLOUR_PRESET_VIVID);
}

static void
test_floor(void)
{
	g_autoptr(LfColourGrade) classic = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_CLASSIC);
	g_autoptr(LfColourGrade) bright = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_BRIGHT);
	gfloat ambient[3];

	/* classic: never */
	ambient[0] = ambient[1] = ambient[2] = 0.05f;
	g_assert_false(lf_colour_grade_apply_floor(classic, LF_SPACE_DUNGEON, FALSE, ambient));
	g_assert_cmpfloat_with_epsilon(ambient[0], 0.05f, EPS);

	/* bright: dungeons, and outside by night, per channel */
	ambient[0] = 0.05f;
	ambient[1] = 0.9f;
	ambient[2] = 0.05f;
	g_assert_true(lf_colour_grade_apply_floor(bright, LF_SPACE_DUNGEON, FALSE, ambient));
	g_assert_cmpfloat_with_epsilon(ambient[0], (gfloat)bright->dungeon_floor, EPS);
	g_assert_cmpfloat_with_epsilon(ambient[1], 0.9f, EPS);
	ambient[0] = ambient[1] = ambient[2] = 0.05f;
	g_assert_false(lf_colour_grade_apply_floor(bright, LF_SPACE_EXTERIOR, FALSE, ambient));
	g_assert_true(lf_colour_grade_apply_floor(bright, LF_SPACE_EXTERIOR, TRUE, ambient));
	g_assert_cmpfloat_with_epsilon(ambient[2], (gfloat)bright->night_floor, EPS);
	/* interiors keep their own light */
	ambient[0] = ambient[1] = ambient[2] = 0.05f;
	g_assert_false(lf_colour_grade_apply_floor(bright, LF_SPACE_INTERIOR, TRUE, ambient));
	g_assert_false(lf_colour_grade_apply_floor(bright, LF_SPACE_NONE, TRUE, ambient));
}

/* --- the lighting in the fixture's dungeon --- */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	lf_ts_world_setup(&f->world);
	f->session = lf_ts_world_new_session(&f->world);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
enter_dungeon(Fixture *f)
{
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	guint r;
	guint l;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_DUNGEON_NAME, &r, &l,
	                                         &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
}

static void
test_dungeon_floor(
	Fixture       *f,
	gconstpointer  data
){
	LfLighting *lighting;
	gfloat dark[3];
	gfloat lit[3];

	(void)data;
	enter_dungeon(f);
	lighting = lf_session_get_lighting(f->session);

	/* classic: DFU's dark dungeon ambient */
	lf_lighting_update(lighting, f->session, 10.0);
	lf_lighting_get_ambient(lighting, dark);
	g_assert_cmpfloat(dark[0], <, 0.2f);

	/* the bright preset's floor: lit without a torch, on the next snap */
	g_object_set(lf_session_get_config(f->session), "colour-preset", LF_COLOUR_PRESET_BRIGHT, NULL);
	enter_dungeon(f);
	lf_lighting_update(lighting, f->session, 10.0);
	lf_lighting_get_ambient(lighting, lit);
	g_assert_cmpfloat(lit[0], >=, 0.38f - EPS);
	g_assert_cmpfloat(lit[1], >=, 0.38f - EPS);

	/* an explicit floor above the preset's wins */
	g_object_set(lf_session_get_config(f->session), "colour-dungeon-ambient-floor", 0.6, NULL);
	enter_dungeon(f);
	lf_lighting_update(lighting, f->session, 10.0);
	lf_lighting_get_ambient(lighting, lit);
	g_assert_cmpfloat_with_epsilon(lit[2], 0.6f, EPS);
}

static void
test_script(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	static const gchar source[] =
		"assert(lf.look.presets() == 'classic,bright,soft,vivid')\n"
		"assert(lf.look.preset() == 'classic')\n"
		"assert(lf.look.identity())\n"
		"assert(lf.look.apply(0.25, 0.5, 0.75) == '0.2500,0.5000,0.7500')\n"
		"assert(lf.look.set_preset('soft'))\n"
		"assert(lf.look.preset() == 'soft')\n"
		"assert(not lf.look.identity())\n"
		"local e, s = string.match(lf.look.grade('vivid'), '^([^,]+),([^,]+)')\n"
		"assert(tonumber(s) > 1.2)\n"
		"assert(not pcall(lf.look.set_preset, 'neon'))\n"
		"assert(not pcall(lf.look.grade, 'neon'))\n"
		"assert(string.match(lf.look.ambient(), '^[%d.]+,[%d.]+,[%d.]+$'))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "look.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/look/presets", test_presets);
	g_test_add_func("/look/mapping", test_mapping);
	g_test_add_func("/look/options", test_options);
	g_test_add_func("/look/floor", test_floor);
	g_test_add("/look/dungeon-floor", Fixture, NULL, fixture_setup, test_dungeon_floor, fixture_teardown);
	g_test_add("/look/script", Fixture, NULL, fixture_setup, test_script, fixture_teardown);
	return g_test_run();
}
