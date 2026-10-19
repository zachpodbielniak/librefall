/*
 * test-survival.c - survival: needs, temperature, fires, camping, taverns (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The built-in tables and refused edits of them; the felt temperature
 * by climate, season, hour, space and altitude; clothing warmth from
 * equipped items, resistances; the rates of hunger, thirst and sleep
 * awake and asleep, by climate and season; wetness from rain and
 * swimming and its drying; the fires' warmth radius; eating and
 * drinking from the pack; the stages' penalties, signal, hurts and
 * auto-consume; the tavern menus by region and buying; the session:
 * off by default, the clock, the hook, the magic round's penalties, the
 * warning before resting diseased, campfires, camping, the save section
 * round trip and a save without it, lf.survival from Lua.  Hermetic:
 * free-standing states over the built-in tables, the synthetic world
 * (fixtures/lf-test-session.c) with saves in its temporary directory.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

/* a free-standing state over the built-in tables */
static LfSurvival *
new_survival(void)
{
	g_autoptr(GError) error = NULL;
	LfSurvival *s;

	s = lf_survival_new(&error);
	g_assert_no_error(error);
	g_assert_nonnull(s);
	return s;
}

/* an environment at @climate, @month, @hour */
static void
env_at(
	LfSurvivalEnv *env,
	gint           climate,
	guint          month,
	gdouble        hour
){
	lf_survival_env_init(env);
	env->climate = climate;
	env->month = month;
	env->hour = hour;
}

/* =========================================================================
 * The tables
 * ========================================================================= */

/* the source text of a table, edited: @from replaced by @to (once) */
static GVariant *
edited_table(
	const gchar *name,
	const gchar *from,
	const gchar *to
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;
	GString *edited;
	gchar *at;
	GVariant *data;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "data", "tables", name, NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_no_error(error);
	at = strstr(text, from);
	g_assert_nonnull(at);
	edited = g_string_new_len(text, at - text);
	g_string_append(edited, to);
	g_string_append(edited, at + strlen(from));
	data = lf_ti_yaml_data(edited->str);
	g_string_free(edited, TRUE);
	return data;
}

static void
test_tables(void)
{
	g_autoptr(LfSurvival) s = NULL;
	g_auto(GStrv) provisions = NULL;
	g_auto(GStrv) rows = NULL;
	static const struct {
		const gchar *table;
		const gchar *from;
		const gchar *to;
		const gchar *names;
	} refusals[] = {
		{ "survival.yaml", "month: [-18,", "month: [-18, 5,", "month" },
		{ "survival.yaml", "hunger-stages: [240, 720, 1440]", "hunger-stages: [240, 100, 1440]", "rise" },
		{ "survival.yaml", "cloak1: 8", "cloak9: 8", "cloak9" },
		{ "survival.yaml", "fire-radius: 4.0", "fire-radius: -1", "fire-radius" },
		{ "survival.yaml", "kind: food, hunger: 300", "kind: snack, hunger: 300", "snack" },
		{ "survival.yaml", "kind: skin, capacity: 8", "kind: skin, capacity: 0", "holds nothing" },
		{ "survival.yaml", "{rations: 3,", "{biscuits: 3,", "biscuits" },
		{ "survival.yaml", "water-flats: [[212, 0]", "water-flats: [[999, 0]", "water-flats" },
		{ "tavern-menus.yaml", "- [fish-pie, 5]", "- [dragon-pie, 5]", "dragon-pie" },
		{ "tavern-menus.yaml", "- [roast-fowl, 7]", "- [roast-fowl, -7]", "price" },
		{ "tavern-menus.yaml", "    - id: default", "    - id: plain", "default" },
		{ "tavern-menus.yaml", "region-climates: [226, 230, 231, 232]\n      map-rows: [0, 99]",
		  "region-climates: [99, 230, 231, 232]\n      map-rows: [0, 99]", "region-climates" },
		{ "tavern-menus.yaml", "map-rows: [0, 99]", "map-rows: [99, 0]", "map-rows" },
		{ "survival.yaml", "fire-models: [41116, 41117]", "fire-models: [41116, -3]", "fire-models" },
		{ "tavern-menus.yaml", "kind: drink, thirst: 35", "kind: drink, thirst: 0", "thirst" }
	};
	guint i;

	s = new_survival();
	provisions = lf_survival_get_provisions(s);
	g_assert_true(g_strv_contains((const gchar *const *)provisions, "rations"));
	g_assert_true(g_strv_contains((const gchar *const *)provisions, "waterskin"));
	g_assert_true(g_strv_contains((const gchar *const *)provisions, "tent"));
	g_assert_cmpstr(lf_survival_get_provision_name(s, "rations"), ==, "Travel Rations");
	g_assert_cmpstr(lf_survival_get_provision_name(s, "mulled-wine"), ==, "Mulled Wine");
	g_assert_null(lf_survival_get_provision_name(s, "unobtainium"));
	rows = lf_survival_get_menu_rows(s, "default");
	g_assert_nonnull(rows);
	g_assert_cmpstr(rows[0], ==, "Barley Stew (4)");
	g_assert_null(lf_survival_get_menu_rows(s, "nowhere"));
	g_assert_cmpstr(lf_survival_stage_nick(LF_SURVIVAL_NEED_HUNGER, 3), ==, "starving");
	g_assert_cmpstr(lf_survival_stage_nick(LF_SURVIVAL_NEED_TEMPERATURE, -3), ==, "freezing");
	g_assert_cmpstr(lf_survival_stage_nick(LF_SURVIVAL_NEED_WETNESS, 4), ==, "drenched");
	g_assert_null(lf_survival_stage_nick(LF_SURVIVAL_NEED_THIRST, 4));
	g_assert_null(lf_survival_stage_nick(LF_SURVIVAL_NEED_TEMPERATURE, 4));

	/* every refused edit names what is wrong and builds nothing */
	for (i = 0; i < G_N_ELEMENTS(refusals); i++) {
		g_autoptr(GVariant) survival = NULL;
		g_autoptr(GVariant) menus = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(LfSurvival) bad = NULL;

		if (strcmp(refusals[i].table, "survival.yaml") == 0) {
			survival = edited_table("survival.yaml", refusals[i].from, refusals[i].to);
			menus = lf_ti_table_data("tavern-menus");
		} else {
			survival = lf_ti_table_data("survival");
			menus = edited_table("tavern-menus.yaml", refusals[i].from, refusals[i].to);
		}
		bad = lf_survival_new_from_tables(survival, menus, &error);
		g_assert_null(bad);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		if (strstr(error->message, refusals[i].names) == NULL)
			g_error("refusal %u: \"%s\" does not name %s", i, error->message, refusals[i].names);
	}
}

/* =========================================================================
 * The felt temperature
 * ========================================================================= */

static void
test_temperature(void)
{
	g_autoptr(LfSurvival) s = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(GError) error = NULL;
	LfSurvivalEnv env;
	LfItem *cloak;
	LfItem *shirt;
	gdouble summer;
	gdouble winter;
	gdouble street;
	gdouble noon;
	gdouble night;
	gdouble dungeon;

	s = new_survival();

	/* the climates: a desert summer noon scorches, a mountain winter night freezes */
	env_at(&env, 224, 6, 12.0);
	g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), >, 50.0);
	env_at(&env, 226, 0, 0.0);
	env.weather = LF_WEATHER_TYPE_SNOW;
	g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), <, -50.0);
	/* the hot desert is hotter than the desert, the haunted woods colder than the woods */
	env_at(&env, 225, 6, 12.0);
	summer = lf_survival_get_natural_temperature(s, &env);
	env_at(&env, 224, 6, 12.0);
	g_assert_cmpfloat(summer, >, lf_survival_get_natural_temperature(s, &env));
	env_at(&env, 232, 6, 12.0);
	winter = lf_survival_get_natural_temperature(s, &env);
	env_at(&env, 231, 6, 12.0);
	g_assert_cmpfloat(winter, <, lf_survival_get_natural_temperature(s, &env));
	/* an unknown climate reads as the woodlands */
	env_at(&env, 7, 6, 12.0);
	street = lf_survival_get_natural_temperature(s, &env);
	env_at(&env, 231, 6, 12.0);
	g_assert_cmpfloat(street, ==, lf_survival_get_natural_temperature(s, &env));

	/* the seasons and the hours: summer above winter, noon above midnight;
	 * the desert's day swings wider than the woods' */
	env_at(&env, 231, 6, 12.0);
	summer = lf_survival_get_natural_temperature(s, &env);
	env.month = 0;
	winter = lf_survival_get_natural_temperature(s, &env);
	g_assert_cmpfloat(summer - winter, >=, 30.0);
	env_at(&env, 231, 6, 13.0);
	noon = lf_survival_get_natural_temperature(s, &env);
	env.hour = 2.0;
	night = lf_survival_get_natural_temperature(s, &env);
	g_assert_cmpfloat(noon, >, night);
	env_at(&env, 224, 6, 13.0);
	summer = lf_survival_get_natural_temperature(s, &env);
	env.hour = 2.0;
	g_assert_cmpfloat(summer - lf_survival_get_natural_temperature(s, &env), >, noon - night);

	/* the weather: rain and snow are colder than sun */
	env_at(&env, 231, 6, 12.0);
	street = lf_survival_get_natural_temperature(s, &env);
	env.weather = LF_WEATHER_TYPE_RAIN;
	g_assert_cmpfloat(lf_survival_get_natural_temperature(s, &env), <, street);

	/* under a roof softer, underground a chill that ignores the hour and sky */
	env_at(&env, 226, 0, 0.0);
	street = lf_survival_get_natural_temperature(s, &env);
	env.space = LF_SPACE_INTERIOR;
	g_assert_cmpfloat(fabs(lf_survival_get_natural_temperature(s, &env)), <, fabs(street) / 2.0);
	env.space = LF_SPACE_DUNGEON;
	dungeon = lf_survival_get_natural_temperature(s, &env);
	env.hour = 13.0;
	env.weather = LF_WEATHER_TYPE_THUNDER;
	g_assert_cmpfloat(lf_survival_get_natural_temperature(s, &env), ==, dungeon);
	g_assert_cmpfloat(dungeon, <, -10.0);
	g_assert_cmpfloat(dungeon, >, -30.0);

	/* altitude: colder above the start, never in a dungeon */
	env_at(&env, 231, 6, 12.0);
	street = lf_survival_get_natural_temperature(s, &env);
	env.altitude = 260.0;
	g_assert_cmpfloat(lf_survival_get_natural_temperature(s, &env), ==, street - 10.0);

	/* clothes warm (half when the world is warm), wetness eats them and chills */
	env_at(&env, 231, 0, 0.0);
	street = lf_survival_compute_temperature(s, &env);
	env.warmth = 20.0;
	g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), ==, street + 20.0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_WETNESS, 150.0);
	g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), ==, street + 10.0 - 7.5);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_WETNESS, 0.0);
	env_at(&env, 224, 6, 12.0);
	street = lf_survival_compute_temperature(s, &env);
	env.warmth = 20.0;
	g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), ==, street + 10.0);

	/* resistances take the world toward comfort */
	env_at(&env, 226, 0, 0.0);
	street = lf_survival_compute_temperature(s, &env);
	env.frost_resist = 50;
	g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), ==, street / 2.0);
	env.frost_resist = 0;
	env.fire_resist = 100;
	g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), ==, street);

	/* a fire warms */
	env.fire = 18.0;
	g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), ==, street + 18.0);

	/* the warmth of what is worn: a cloak and a shirt, by their slots */
	table = lf_ti_template_table();
	player = lf_player_new("Tester", NULL);
	g_assert_cmpfloat(lf_survival_get_worn_warmth(s, LF_ENTITY(player)), ==, 0.0);
	cloak = lf_item_new(table, LF_ITEM_GROUP_MENS_CLOTHING, 13, &error);
	g_assert_no_error(error);
	shirt = lf_item_new(table, LF_ITEM_GROUP_MENS_CLOTHING, 24, &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), cloak);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), shirt);
	g_object_unref(cloak);
	g_object_unref(shirt);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), cloak, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	g_assert_cmpfloat(lf_survival_get_worn_warmth(s, LF_ENTITY(player)), ==, 8.0);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), shirt, NULL), ==,
	                LF_EQUIP_SLOT_CHEST_CLOTHES);
	g_assert_cmpfloat(lf_survival_get_worn_warmth(s, LF_ENTITY(player)), ==, 13.0);
}

/* =========================================================================
 * The rates
 * ========================================================================= */

static void
test_rates(void)
{
	g_autoptr(LfSurvival) s = NULL;
	LfSurvivalEnv env;
	gdouble woods;
	gdouble desert;
	gdouble winter;

	s = new_survival();

	/* hunger: a minute a minute awake, half asleep */
	env_at(&env, 231, 6, 12.0);
	lf_survival_advance(s, &env, 240, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 240.0);
	g_assert_cmpint(lf_survival_get_stage(s, LF_SURVIVAL_NEED_HUNGER), ==, 1);
	lf_survival_advance(s, &env, 240, LF_SURVIVAL_REST_BED);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 360.0);

	/* thirst by climate: the woods' summer noon a little over the base, the
	 * desert's scorching sun more than twice the base */
	lf_survival_reset(s);
	env_at(&env, 231, 6, 12.0);
	lf_survival_advance(s, &env, 60, LF_SURVIVAL_REST_NONE);
	woods = lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST);
	g_assert_cmpfloat(woods, >, 6.0);
	g_assert_cmpfloat(woods, <, 7.5);
	lf_survival_reset(s);
	env_at(&env, 224, 6, 12.0);
	lf_survival_advance(s, &env, 60, LF_SURVIVAL_REST_NONE);
	desert = lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST);
	g_assert_cmpfloat(desert, >, 12.0);
	g_assert_cmpfloat(desert, >, 1.5 * woods);
	/* and by season: the desert's winter is kinder */
	lf_survival_reset(s);
	env_at(&env, 224, 0, 12.0);
	lf_survival_advance(s, &env, 60, LF_SURVIVAL_REST_NONE);
	winter = lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST);
	g_assert_cmpfloat(winter, <, desert);
	/* the mountains' cold: the base rate, never less */
	lf_survival_reset(s);
	env_at(&env, 226, 0, 0.0);
	lf_survival_advance(s, &env, 60, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(fabs(lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST) - 6.0), <, 1e-9);
	g_assert_cmpint(lf_survival_get_stage(s, LF_SURVIVAL_NEED_TEMPERATURE), ==, -3);

	/* sleep: no debt in the first eight hours awake, half an hour an hour after */
	lf_survival_reset(s);
	env_at(&env, 231, 6, 12.0);
	lf_survival_advance(s, &env, 480, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_SLEEP), ==, 0.0);
	g_assert_cmpfloat(lf_survival_get_awake_hours(s), ==, 8.0);
	lf_survival_advance(s, &env, 540, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(fabs(lf_survival_get_value(s, LF_SURVIVAL_NEED_SLEEP) - 4.5), <, 1e-6);
	g_assert_cmpint(lf_survival_get_stage(s, LF_SURVIVAL_NEED_SLEEP), ==, 1);
	/* a bed pays an hour and a half an hour and wakes the sleeper */
	lf_survival_advance(s, &env, 120, LF_SURVIVAL_REST_BED);
	g_assert_cmpfloat(fabs(lf_survival_get_value(s, LF_SURVIVAL_NEED_SLEEP) - 1.5), <, 1e-6);
	g_assert_cmpfloat(lf_survival_get_awake_hours(s), ==, 0.0);
	/* the ground never pays below its floor; a fire pays more than the ground */
	lf_survival_set_value(s, LF_SURVIVAL_NEED_SLEEP, 6.0);
	lf_survival_advance(s, &env, 600, LF_SURVIVAL_REST_ROUGH);
	g_assert_cmpfloat(fabs(lf_survival_get_value(s, LF_SURVIVAL_NEED_SLEEP) - 2.0), <, 1e-6);
	g_assert_cmpfloat(lf_survival_get_rest_pay(s, LF_SURVIVAL_REST_FIRE), >,
	                  lf_survival_get_rest_pay(s, LF_SURVIVAL_REST_ROUGH));
	g_assert_cmpfloat(lf_survival_get_rest_pay(s, LF_SURVIVAL_REST_CAMP), >,
	                  lf_survival_get_rest_pay(s, LF_SURVIVAL_REST_FIRE));
	g_assert_cmpfloat(lf_survival_get_rest_pay(s, LF_SURVIVAL_REST_BED), >=,
	                  lf_survival_get_rest_pay(s, LF_SURVIVAL_REST_CAMP));
	g_assert_cmpfloat(lf_survival_get_rest_pay(s, LF_SURVIVAL_REST_NONE), ==, 0.0);

	/* survival off: nothing moves */
	lf_survival_reset(s);
	lf_survival_set_enabled(s, FALSE);
	lf_survival_advance(s, &env, 2000, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 0.0);
	g_assert_false(lf_survival_is_enabled(s));
}

/* =========================================================================
 * Wetness
 * ========================================================================= */

static void
test_wetness(void)
{
	g_autoptr(LfSurvival) s = NULL;
	LfSurvivalEnv env;
	gdouble wet;

	s = new_survival();

	/* rain outside: two a minute, a storm three, snow half */
	env_at(&env, 231, 6, 12.0);
	env.weather = LF_WEATHER_TYPE_RAIN;
	lf_survival_advance(s, &env, 10, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS), ==, 20.0);
	g_assert_cmpint(lf_survival_get_stage(s, LF_SURVIVAL_NEED_WETNESS), ==, 1);
	env.weather = LF_WEATHER_TYPE_THUNDER;
	lf_survival_advance(s, &env, 10, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS), ==, 50.0);
	g_assert_cmpint(lf_survival_get_stage(s, LF_SURVIVAL_NEED_WETNESS), ==, 2);
	/* under a roof or a tent the rain does not reach: it dries */
	env.space = LF_SPACE_INTERIOR;
	lf_survival_advance(s, &env, 10, LF_SURVIVAL_REST_NONE);
	wet = lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS);
	g_assert_cmpfloat(wet, <, 50.0);
	env.space = LF_SPACE_EXTERIOR;
	env.sheltered = TRUE;
	lf_survival_advance(s, &env, 10, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS), <, wet);

	/* swimming soaks at once, under water drenches */
	lf_survival_reset(s);
	env_at(&env, 231, 6, 12.0);
	env.water = LF_WATER_DEPTH_SWIMMING;
	lf_survival_advance(s, &env, 1, LF_SURVIVAL_REST_NONE);
	g_assert_cmpint(lf_survival_get_stage(s, LF_SURVIVAL_NEED_WETNESS), ==, 3);
	env.water = LF_WATER_DEPTH_SUBMERGED;
	lf_survival_advance(s, &env, 1, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS), ==, 300.0);
	g_assert_cmpint(lf_survival_get_stage(s, LF_SURVIVAL_NEED_WETNESS), ==, 4);
	/* wading wets slowly */
	env.water = LF_WATER_DEPTH_SHALLOW;
	lf_survival_set_value(s, LF_SURVIVAL_NEED_WETNESS, 0.0);
	lf_survival_advance(s, &env, 4, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS), ==, 4.0);

	/* drying: faster in warmth, faster still by a fire */
	env.water = LF_WATER_DEPTH_NONE;
	lf_survival_set_value(s, LF_SURVIVAL_NEED_WETNESS, 100.0);
	env_at(&env, 226, 0, 0.0);
	lf_survival_advance(s, &env, 10, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS), ==, 95.0);
	env.fire = 18.0;
	lf_survival_advance(s, &env, 10, LF_SURVIVAL_REST_NONE);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS), ==, 60.0);
}

/* =========================================================================
 * Fires
 * ========================================================================= */

static void
test_fires(void)
{
	g_autoptr(LfSurvival) s = NULL;
	LfSurvivalEnv env;
	gfloat at[3] = { 10.0f, 0.0f, 10.0f };
	gfloat near[3] = { 13.0f, 0.5f, 10.0f };
	gfloat edge[3] = { 14.0f, 0.0f, 10.0f };
	gfloat far[3] = { 14.5f, 0.0f, 10.0f };
	gfloat position[3];
	gdouble hours;
	guint i;

	s = new_survival();
	g_assert_cmpfloat(lf_survival_get_heat_at(s, at), ==, 0.0);
	g_assert_cmpuint(lf_survival_add_fire(s, at, 8.0), ==, 0);
	g_assert_cmpuint(lf_survival_get_fire_count(s), ==, 1);
	/* the radius: four metres */
	g_assert_cmpfloat(lf_survival_get_heat_at(s, at), ==, 18.0);
	g_assert_cmpfloat(lf_survival_get_heat_at(s, near), ==, 18.0);
	g_assert_cmpfloat(lf_survival_get_heat_at(s, edge), ==, 18.0);
	g_assert_cmpfloat(lf_survival_get_heat_at(s, far), ==, 0.0);
	g_assert_true(lf_survival_get_fire(s, 0, position, &hours));
	g_assert_cmpfloat(position[0], ==, 10.0f);
	g_assert_cmpfloat(hours, ==, 8.0);
	g_assert_false(lf_survival_get_fire(s, 1, NULL, NULL));

	/* it burns down */
	env_at(&env, 231, 6, 12.0);
	lf_survival_advance(s, &env, 7 * 60, LF_SURVIVAL_REST_NONE);
	g_assert_true(lf_survival_get_fire(s, 0, NULL, &hours));
	g_assert_cmpfloat(hours, ==, 1.0);
	lf_survival_advance(s, &env, 60, LF_SURVIVAL_REST_NONE);
	g_assert_cmpuint(lf_survival_get_fire_count(s), ==, 0);
	g_assert_cmpfloat(lf_survival_get_heat_at(s, at), ==, 0.0);

	/* at most eight: the oldest goes out */
	for (i = 0; i < LF_SURVIVAL_MAX_FIRES + 2; i++) {
		gfloat p[3] = { (gfloat)i * 20.0f, 0.0f, 0.0f };

		lf_survival_add_fire(s, p, 2.0);
	}
	g_assert_cmpuint(lf_survival_get_fire_count(s), ==, LF_SURVIVAL_MAX_FIRES);
	g_assert_true(lf_survival_get_fire(s, 0, position, NULL));
	g_assert_cmpfloat(position[0], ==, 40.0f);
	lf_survival_clear_fires(s);
	g_assert_cmpuint(lf_survival_get_fire_count(s), ==, 0);

	/* without a session no campfire can be lit (where?) */
	{
		g_autoptr(GError) error = NULL;

		g_assert_false(lf_survival_place_campfire(s, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	}
}

/* =========================================================================
 * Eating and drinking
 * ========================================================================= */

static void
test_eating(void)
{
	g_autoptr(LfSurvival) s = NULL;
	g_autoptr(GError) error = NULL;
	gdouble hunger;
	gdouble thirst;

	s = new_survival();

	/* the pack */
	g_assert_cmpint(lf_survival_add(s, "rations", 2, &error), ==, 2);
	g_assert_no_error(error);
	g_assert_cmpint(lf_survival_add(s, "biscuits", 1, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpint(lf_survival_add(s, "rations", -5, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpfloat(lf_survival_get_pack_weight(s), ==, 1.0);

	/* food: not when fed */
	g_assert_false(lf_survival_eat(s, "rations", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpstr(error->message, ==, "You are not hungry.");
	g_clear_error(&error);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 500.0);
	g_assert_true(lf_survival_eat(s, "rations", &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 200.0);
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, 1);
	g_assert_false(lf_survival_eat(s, "bedroll", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_survival_eat(s, "salt-meat", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* salted meat makes thirsty */
	lf_survival_add(s, "salt-meat", 1, NULL);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 400.0);
	g_assert_true(lf_survival_eat(s, "salt-meat", NULL));
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST), ==, 6.0);

	/* water lives in skins */
	g_assert_cmpint(lf_survival_add(s, "water", 3, NULL), ==, 0);
	g_assert_cmpint(lf_survival_add(s, "waterskin", 1, NULL), ==, 1);
	g_assert_cmpint(lf_survival_add(s, "water", 10, NULL), ==, 8);
	g_assert_cmpint(lf_survival_fill_skins(s), ==, 0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_THIRST, 0.0);
	g_assert_false(lf_survival_eat(s, "water", &error));
	g_assert_cmpstr(error->message, ==, "You are not thirsty.");
	g_clear_error(&error);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_THIRST, 60.0);
	/* no water source without a session: drinking takes a draught */
	g_assert_false(lf_survival_find_water(s));
	g_assert_true(lf_survival_drink(s, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST), ==, 30.0);
	g_assert_cmpint(lf_survival_get_count(s, "water"), ==, 7);
	g_assert_cmpint(lf_survival_fill_skins(s), ==, 1);

	/* the survival key: the worse need first */
	lf_survival_set_value(s, LF_SURVIVAL_NEED_THIRST, 90.0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 300.0);
	g_assert_true(lf_survival_use(s, NULL));
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST), ==, 60.0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_THIRST, 0.0);
	g_assert_true(lf_survival_use(s, NULL));
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, 0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 0.0);
	g_assert_false(lf_survival_use(s, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the professions' bag foods (U13.1's meals) */
	g_assert_true(lf_survival_get_bag_food(s, "grilled-fish", &hunger, &thirst));
	g_assert_cmpfloat(hunger, ==, 240.0);
	g_assert_cmpfloat(thirst, ==, 0.0);
	g_assert_false(lf_survival_get_bag_food(s, "iron-ore", NULL, NULL));
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 600.0);
	g_assert_true(lf_survival_eat_bag_food(s, "hunters-stew"));
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 120.0);
	g_assert_false(lf_survival_eat_bag_food(s, "iron-ore"));

	/* a hot meal warms for three hours */
	{
		LfSurvivalEnv env;
		gdouble cold;

		env_at(&env, 231, 0, 0.0);
		cold = lf_survival_compute_temperature(s, &env);
		lf_survival_eat_food(s, 300.0, 0.0, 6.0);
		g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), ==, cold + 6.0);
		lf_survival_advance(s, &env, 180, LF_SURVIVAL_REST_NONE);
		g_assert_cmpfloat(lf_survival_compute_temperature(s, &env), ==, cold);
	}

	/* the starting pack */
	lf_survival_reset(s);
	lf_survival_give_starting_pack(s);
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, 3);
	g_assert_cmpint(lf_survival_get_count(s, "water"), ==, 8);
	g_assert_cmpint(lf_survival_get_count(s, "bedroll"), ==, 1);
	g_assert_cmpint(lf_survival_get_count(s, "tinder"), ==, 1);

	/* survival off refuses */
	lf_survival_set_enabled(s, FALSE);
	g_assert_false(lf_survival_eat(s, "rations", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* =========================================================================
 * Stages: penalties, the signal, hurts, auto-consume
 * ========================================================================= */

typedef struct {
	guint need;
	gint  stage;
	gint  previous;
	guint count;
} Threshold;

static void
on_threshold(
	LfSurvival *s,
	guint       need,
	gint        stage,
	gint        previous,
	gpointer    user_data
){
	Threshold *t;

	(void)s;
	t = (Threshold *)user_data;
	t->need = need;
	t->stage = stage;
	t->previous = previous;
	t->count++;
}

static void
test_thresholds(void)
{
	g_autoptr(LfSurvival) s = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfSurvivalEnv env;
	Threshold t = { 0, 0, 0, 0 };
	gint health;
	gint fatigue;

	s = new_survival();
	player = lf_player_new("Tester", NULL);
	lf_survival_set_player(s, LF_ENTITY(player));
	g_signal_connect(s, "threshold", G_CALLBACK(on_threshold), &t);

	/* hungry, then starving: the penalties grow */
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 800.0);
	g_assert_cmpuint(t.count, ==, 1);
	g_assert_cmpuint(t.need, ==, LF_SURVIVAL_NEED_HUNGER);
	g_assert_cmpint(t.stage, ==, 2);
	g_assert_cmpint(t.previous, ==, 0);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_STRENGTH), ==, -2);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 1500.0);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_STRENGTH), ==, -5);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_SPEED), ==, -3);
	/* and the other needs add theirs */
	lf_survival_set_value(s, LF_SURVIVAL_NEED_SLEEP, 13.0);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_INTELLIGENCE), ==, -8);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_SPEED), ==, -8);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_LUCK), ==, 0);
	/* off: no penalties */
	lf_survival_set_enabled(s, FALSE);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_STRENGTH), ==, 0);
	lf_survival_set_enabled(s, TRUE);

	/* starving hurts every half hour */
	env_at(&env, 231, 6, 12.0);
	health = lf_entity_get_health(LF_ENTITY(player));
	g_assert_cmpint(health, >, 2);
	lf_survival_advance(s, &env, 29, LF_SURVIVAL_REST_NONE);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, health);
	lf_survival_advance(s, &env, 1, LF_SURVIVAL_REST_NONE);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, health - 1);

	/* the cold costs fatigue; freezing hurts more */
	lf_survival_reset(s);
	lf_entity_set_fatigue(LF_ENTITY(player), lf_entity_get_max_fatigue(LF_ENTITY(player)));
	fatigue = lf_entity_get_fatigue(LF_ENTITY(player));
	health = lf_entity_get_health(LF_ENTITY(player));
	env_at(&env, 226, 0, 0.0);
	env.weather = LF_WEATHER_TYPE_SNOW;
	lf_survival_advance(s, &env, 30, LF_SURVIVAL_REST_NONE);
	g_assert_cmpint(lf_survival_get_stage(s, LF_SURVIVAL_NEED_TEMPERATURE), ==, -3);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(player)), <, fatigue);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, health - 2);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_AGILITY), ==, -8);
	/* survival.damage off (here: no session, always on) is the session test's */

	/* auto-consume: hungry eats a ration, thirsty drinks */
	lf_survival_reset(s);
	lf_survival_add(s, "rations", 1, NULL);
	lf_survival_add(s, "waterskin", 1, NULL);
	lf_survival_add(s, "water", 1, NULL);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 710.0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_THIRST, 49.0);
	env_at(&env, 231, 6, 12.0);
	lf_survival_advance(s, &env, 20, LF_SURVIVAL_REST_NONE);
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, 0);
	g_assert_cmpint(lf_survival_get_count(s, "water"), ==, 0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), <, 500.0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST), <, 30.0);

	/* the status line */
	{
		g_autofree gchar *status = NULL;

		status = lf_survival_get_status(s);
		g_assert_nonnull(strstr(status, "hunger"));
		g_assert_nonnull(strstr(status, "temperature"));
	}
}

/* =========================================================================
 * The taverns
 * ========================================================================= */

static void
test_taverns(void)
{
	g_autoptr(LfSurvival) s = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) north = NULL;
	g_auto(GStrv) sands = NULL;
	const gchar *item;
	gint price;
	guint i;
	gint row;

	s = new_survival();

	/* without the world maps a region is unknown: the pixel's climate, then the default */
	g_assert_false(lf_survival_get_region_profile(s, 17, NULL, NULL));
	g_assert_cmpstr(lf_survival_get_menu_id(s, 17, 231), ==, "default");
	/* gaps (G10): by the region's geography (the real world's numbers, from CLIMATE.PAK and POLITIC.PAK) */
	lf_survival_set_region_profile(s, 17, 231, 180);    /* Daggerfall: woodland, the bay */
	lf_survival_set_region_profile(s, 5, 231, 69);      /* the north coast */
	lf_survival_set_region_profile(s, 20, 229, 387);    /* Sentinel: subtropical, south */
	lf_survival_set_region_profile(s, 0, 224, 447);     /* the Alik'r: desert */
	lf_survival_set_region_profile(s, 1, 226, 412);     /* the Dragontail Mountains, south */
	g_assert_cmpstr(lf_survival_get_menu_id(s, 17, 231), ==, "high-rock-heartland");
	g_assert_cmpstr(lf_survival_get_menu_id(s, 5, 231), ==, "high-rock-north");
	g_assert_cmpstr(lf_survival_get_menu_id(s, 20, 224), ==, "hammerfell-coast");
	g_assert_cmpstr(lf_survival_get_menu_id(s, 0, 224), ==, "hammerfell-sands");
	g_assert_cmpstr(lf_survival_get_menu_id(s, 1, 226), ==, "hammerfell-sands");
	{
		gint climate;
		gint row;

		g_assert_true(lf_survival_get_region_profile(s, 20, &climate, &row));
		g_assert_cmpint(climate, ==, 229);
		g_assert_cmpint(row, ==, 387);
		g_assert_false(lf_survival_get_region_profile(s, 30, NULL, NULL));
	}
	/* a region not set falls to the pixel's climate */
	g_assert_cmpstr(lf_survival_get_menu_id(s, 30, 224), ==, "hammerfell-sands");
	g_assert_cmpstr(lf_survival_get_menu_id(s, -1, 225), ==, "hammerfell-sands");
	g_assert_cmpstr(lf_survival_get_menu_id(s, -1, 231), ==, "default");
	g_assert_cmpstr(lf_survival_get_local_menu_id(s), ==, "default");
	/* the regions' menus differ */
	north = lf_survival_get_menu_rows(s, "high-rock-north");
	sands = lf_survival_get_menu_rows(s, "hammerfell-sands");
	g_assert_true(g_strv_contains((const gchar *const *)north, "Mulled Wine (4)"));
	g_assert_false(g_strv_contains((const gchar *const *)sands, "Mulled Wine (4)"));
	g_assert_true(g_strv_contains((const gchar *const *)sands, "Mint Tea (1)"));
	g_assert_true(lf_survival_get_menu_row(s, "hammerfell-sands", 0, &item, &price));
	g_assert_cmpstr(item, ==, "spiced-lamb");
	g_assert_cmpint(price, ==, 6);
	g_assert_false(lf_survival_get_menu_row(s, "hammerfell-sands", 99, NULL, NULL));

	/* buying: a dish at the table, a provision into the pack */
	player = lf_player_new("Tester", NULL);
	lf_entity_set_gold(LF_ENTITY(player), 10);
	lf_survival_set_player(s, LF_ENTITY(player));
	g_assert_false(lf_survival_buy(s, "default", 0, NULL, &error));
	g_assert_cmpstr(error->message, ==, "You are not hungry.");
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 10);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 600.0);
	g_assert_true(lf_survival_buy(s, "default", 0, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 6);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 180.0);
	row = -1;
	for (i = 0; lf_survival_get_menu_row(s, "default", i, &item, NULL); i++)
		if (strcmp(item, "rations") == 0)
			row = (gint)i;
	g_assert_cmpint(row, >=, 0);
	g_assert_true(lf_survival_buy(s, "default", (guint)row, NULL, NULL));
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, 1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 2);
	/* a skin from a tavern comes full */
	lf_entity_set_gold(LF_ENTITY(player), 100);
	for (i = 0; lf_survival_get_menu_row(s, "default", i, &item, NULL); i++)
		if (strcmp(item, "waterskin") == 0)
			row = (gint)i;
	g_assert_true(lf_survival_buy(s, "default", (guint)row, NULL, NULL));
	g_assert_cmpint(lf_survival_get_count(s, "water"), ==, 8);
	/* gold */
	lf_entity_set_gold(LF_ENTITY(player), 1);
	g_assert_false(lf_survival_buy(s, "default", (guint)row, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* a free cup of water, when thirsty */
	lf_survival_set_value(s, LF_SURVIVAL_NEED_THIRST, 40.0);
	for (i = 0; lf_survival_get_menu_row(s, "default", i, &item, &price); i++)
		if (strcmp(item, "spring-water") == 0)
			row = (gint)i;
	g_assert_true(lf_survival_buy(s, "default", (guint)row, NULL, NULL));
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_THIRST), ==, 10.0);
	/* unknown menus and rows */
	g_assert_false(lf_survival_buy(s, "nowhere", 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_survival_buy(s, "default", 999, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* =========================================================================
 * The state
 * ========================================================================= */

static void
test_state(void)
{
	g_autoptr(LfSurvival) s = NULL;
	g_autoptr(LfSurvival) t = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	gfloat at[3] = { 1.0f, 2.0f, 3.0f };
	GVariantBuilder bad;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;

	s = new_survival();
	t = new_survival();
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 333.0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_THIRST, 44.0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_SLEEP, 5.5);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_WETNESS, 120.0);
	lf_survival_add(s, "tent", 1, NULL);
	lf_survival_add(s, "waterskin", 2, NULL);
	lf_survival_add(s, "water", 12, NULL);
	lf_survival_add_fire(s, at, 5.0);
	state = g_variant_ref_sink(lf_survival_save_state(s));
	g_assert_true(lf_survival_restore_state(t, state, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_survival_get_value(t, LF_SURVIVAL_NEED_HUNGER), ==, 333.0);
	g_assert_cmpfloat(lf_survival_get_value(t, LF_SURVIVAL_NEED_THIRST), ==, 44.0);
	g_assert_cmpfloat(lf_survival_get_value(t, LF_SURVIVAL_NEED_SLEEP), ==, 5.5);
	g_assert_cmpfloat(lf_survival_get_value(t, LF_SURVIVAL_NEED_WETNESS), ==, 120.0);
	g_assert_cmpint(lf_survival_get_count(t, "tent"), ==, 1);
	g_assert_cmpint(lf_survival_get_count(t, "water"), ==, 12);
	g_assert_cmpuint(lf_survival_get_fire_count(t), ==, 1);
	g_assert_cmpint(lf_survival_get_stage(t, LF_SURVIVAL_NEED_WETNESS), ==, 3);
	g_assert_cmpint(lf_survival_get_attribute_penalty(t, LF_ATTRIBUTE_INTELLIGENCE), ==, -1);

	/* a bad value refuses the whole state and leaves the survival as it was */
	g_variant_builder_init(&bad, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		if (strcmp(key, "thirst") == 0)
			g_variant_builder_add(&bad, "{sv}", key, g_variant_new_double(9999.0));
		else
			g_variant_builder_add(&bad, "{sv}", key, value);
		g_variant_unref(value);
	}
	lf_survival_reset(t);
	{
		g_autoptr(GVariant) broken = NULL;

		broken = g_variant_ref_sink(g_variant_builder_end(&bad));
		g_assert_false(lf_survival_restore_state(t, broken, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	g_assert_cmpfloat(lf_survival_get_value(t, LF_SURVIVAL_NEED_HUNGER), ==, 0.0);
	{
		g_autoptr(GVariant) wrong = NULL;

		wrong = g_variant_ref_sink(g_variant_new_string("survival"));
		g_assert_false(lf_survival_restore_state(t, wrong, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* =========================================================================
 * The session
 * ========================================================================= */

typedef struct {
	gchar *need;
	gchar *stage;
	guint  count;
} HookSeen;

static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	HookSeen *seen;

	seen = (HookSeen *)user_data;
	g_free(seen->need);
	g_free(seen->stage);
	seen->need = g_strdup(lf_hook_event_get_string(event, "need"));
	seen->stage = g_strdup(lf_hook_event_get_string(event, "stage"));
	g_assert_nonnull(lf_hook_event_get_string(event, "previous"));
	seen->count++;
	return FALSE;
}

/* steps the session until the rest ends (at most @limit steps) */
static void
rest_out(
	LfSession *session,
	guint      limit
){
	guint i;

	for (i = 0; i < limit && lf_rest_is_resting(lf_session_get_rest(session)); i++)
		lf_session_step(session, 1.0 / 30.0);
	g_assert_false(lf_rest_is_resting(lf_session_get_rest(session)));
}

static void
test_session(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	HookSeen seen = { NULL, NULL, 0 };
	LfSurvival *s;
	LfEntity *player;
	LfEffectManager *effects;
	LfWorldTime *clock;
	LfSaveGame *save;
	LfEffectBundle *disease;
	gfloat feet[3];
	gint permanent;
	guint handler;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "saves-dir", saves, "start-cell-x", LF_TS_EMPTY_X, "start-cell-y", LF_TS_EMPTY_Y,
	             "start-in-dungeon", FALSE, "start-tutorial", FALSE, "debug-seed", 7, NULL);
	session = lf_ts_world_new_session(&world);
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	/* no wandering monsters: the rests below must not be interrupted */
	lf_encounters_set_enabled(lf_encounters_get_for_session(session), FALSE);
	s = lf_survival_get_for_session(session);
	g_assert_nonnull(s);
	g_assert_true(lf_survival_attach(session) == s);
	player = LF_ENTITY(lf_session_get_player(session));
	effects = lf_entity_get_effects(player);
	clock = lf_session_get_world_time(session);

	/* off by default: the base game; the clock charges nothing */
	g_assert_false(lf_survival_is_enabled(s));
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, 0);
	lf_session_step(session, 1.0 / 60.0);
	lf_world_time_raise_time(clock, 3 * 3600);
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 0.0);
	g_assert_cmpint(lf_survival_get_attribute_penalty(s, LF_ATTRIBUTE_STRENGTH), ==, 0);
	{
		g_autoptr(GError) local = NULL;

		g_assert_false(lf_survival_camp(s, 8, &local));
		g_assert_error(local, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	}

	/* on: the clock charges the minutes it moves */
	g_object_set(world.config, "survival-enabled", TRUE, NULL);
	g_assert_true(lf_survival_is_enabled(s));
	lf_session_step(session, 1.0 / 60.0);
	lf_world_time_raise_time(clock, 2 * 3600);
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), >=, 120.0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), <, 125.0);
	/* a long awake jump is travel: nights at inns, at most two days */
	lf_world_time_raise_time(clock, 5 * 24 * 3600);
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), <, 120.0 + 1500.0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_SLEEP), ==, 0.0);
	lf_survival_reset(s);
	lf_session_step(session, 1.0 / 60.0);

	/* the integration's seam: a professions meal eaten from the bag also
	 * answers hunger (grilled fish: 240 minutes, survival.yaml) */
	{
		LfProfessions *professions;

		professions = lf_professions_get_for_session(session);
		g_assert_nonnull(professions);
		lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 600.0);
		lf_materials_bag_add(lf_professions_get_bag(professions), "grilled-fish", LF_ITEM_TIER_COMMON, 1);
		g_assert_true(lf_professions_eat(professions, "grilled-fish", player, &error));
		g_assert_no_error(error);
		g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), <=, 600.0 - 240.0 + 0.001);
		lf_survival_reset(s);
		lf_session_step(session, 1.0 / 60.0);
	}

	/* the hook */
	handler = lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_SURVIVAL_THRESHOLD, "test", on_hook,
	                                   &seen, NULL, 0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 800.0);
	g_assert_cmpuint(seen.count, ==, 1);
	g_assert_cmpstr(seen.need, ==, "hunger");
	g_assert_cmpstr(seen.stage, ==, "hungry");
	lf_hook_bus_disconnect(lf_session_get_hooks(session), handler);

	/* the magic round merges the penalties into the live attributes */
	permanent = lf_entity_get_permanent_attribute(player, LF_ATTRIBUTE_STRENGTH);
	lf_world_time_raise_time(clock, 60);
	lf_session_step(session, 1.0 / 60.0);
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH), ==, permanent - 2);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 0.0);
	lf_world_time_raise_time(clock, 60);
	lf_session_step(session, 1.0 / 60.0);
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH), ==, permanent);

	/* the warning before resting diseased (survival.rest-warning) */
	disease = lf_effect_manager_create_disease(effects, LF_DISEASE_PLAGUE);
	g_assert_nonnull(lf_effect_manager_assign_bundle(effects, disease, LF_ASSIGN_FLAGS_NONE));
	g_object_unref(disease);
	g_assert_cmpuint(lf_effect_manager_count_bundles(effects, LF_BUNDLE_TYPE_DISEASE), ==, 1);
	if (!lf_rest_start(lf_session_get_rest(session), session, LF_REST_MODE_FOR_HOURS, 1, &error))
		g_error("rest: %s", error->message);
	rest_out(session, 200);
	g_object_set(world.config, "survival-rest-warning", TRUE, NULL);
	g_assert_false(lf_rest_start(lf_session_get_rest(session), session, LF_REST_MODE_FOR_HOURS, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "diseased"));
	g_clear_error(&error);
	g_assert_true(lf_rest_start(lf_session_get_rest(session), session, LF_REST_MODE_FOR_HOURS, 1, &error));
	g_assert_no_error(error);
	/* a rough rest: the ground */
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpint(lf_survival_get_rest_kind(s), ==, LF_SURVIVAL_REST_ROUGH);
	rest_out(session, 200);
	g_assert_cmpint(lf_survival_get_rest_kind(s), ==, LF_SURVIVAL_REST_NONE);
	lf_effect_manager_cure_all_diseases(effects);

	/* a campfire: firewood and tinder, a pace ahead, warm at the feet */
	lf_survival_reset(s);
	g_assert_false(lf_survival_find_water(s));
	g_assert_false(lf_survival_place_campfire(s, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	lf_survival_add(s, "firewood", 1, NULL);
	lf_survival_add(s, "tinder", 1, NULL);
	g_assert_true(lf_survival_place_campfire(s, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_survival_get_count(s, "firewood"), ==, 0);
	g_assert_cmpint(lf_survival_get_count(s, "tinder"), ==, 1);
	g_assert_cmpuint(lf_survival_get_fire_count(s), ==, 1);
	lf_session_get_player_position(session, feet);
	g_assert_cmpfloat(lf_survival_get_heat_at(s, feet), >, 0.0);
	/* a rest by it is a fireside rest */
	g_assert_true(lf_rest_start(lf_session_get_rest(session), session, LF_REST_MODE_FOR_HOURS, 1, &error));
	g_assert_no_error(error);
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpint(lf_survival_get_rest_kind(s), ==, LF_SURVIVAL_REST_FIRE);
	rest_out(session, 200);

	/* camping: gear needed; the camp pays, wards and shelters */
	lf_survival_clear_fires(s);
	g_assert_false(lf_survival_camp(s, 8, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	lf_survival_add(s, "bedroll", 1, NULL);
	lf_survival_add(s, "tent", 1, NULL);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_SLEEP, 9.0);
	g_assert_true(lf_survival_camp(s, 4, &error));
	g_assert_no_error(error);
	g_assert_true(lf_rest_is_resting(lf_session_get_rest(session)));
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpint(lf_survival_get_rest_kind(s), ==, LF_SURVIVAL_REST_CAMP);
	g_assert_cmpuint(lf_survival_get_rest_ward(s), ==, 50);
	g_assert_cmpfloat(lf_survival_get_rest_pay(s, LF_SURVIVAL_REST_CAMP), ==, 1.5);
	{
		LfSurvivalEnv env;

		g_assert_true(lf_survival_sample_env(s, &env));
		g_assert_true(env.sheltered);
		g_assert_cmpint(env.space, ==, LF_SPACE_EXTERIOR);
	}
	rest_out(session, 400);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_SLEEP), <=, 9.0 - 4.0 * 1.5 + 0.01);
	g_assert_cmpint(lf_survival_get_count(s, "tent"), ==, 1);
	g_assert_cmpuint(lf_survival_get_rest_ward(s), ==, 0);

	/* the save section round trip */
	save = lf_session_get_save_game(session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_SURVIVAL_SAVE_SECTION), ==, 1);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 333.0);
	lf_survival_set_value(s, LF_SURVIVAL_NEED_WETNESS, 77.0);
	lf_survival_add(s, "rations", 4, NULL);
	g_assert_true(lf_save_game_save(save, "surv", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_survival_reset(s);
	g_assert_true(lf_save_game_load(save, "surv", &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 333.0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_WETNESS), ==, 77.0);
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, 4);
	g_assert_cmpint(lf_survival_get_count(s, "tent"), ==, 1);
	/* the load charged nothing */
	lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), <, 334.0);

	/* a save without the section (older than M13) loads fed and rested */
	g_assert_true(lf_save_game_unregister_section(save, LF_SURVIVAL_SAVE_SECTION));
	g_assert_true(lf_save_game_save(save, "old", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_load(save, "old", &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), ==, 0.0);
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, 0);

	/* lf.survival from Lua (region 17's geography as the real maps give it: Daggerfall, woodland, the bay) */
	lf_survival_set_region_profile(s, 17, 231, 180);
	if (lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_autoptr(LfModHost) host = NULL;
		g_autofree gchar *dir = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *owner = NULL;
		GValue value = G_VALUE_INIT;
		LrgScripting *scripting;
		static const gchar source[] =
			"assert(lf.survival.enabled())\n"
			"assert(lf.survival.get('hunger') == 0)\n"
			"assert(lf.survival.set('hunger', 800) == 'hungry')\n"
			"assert(lf.survival.stage('hunger') == 'hungry')\n"
			"assert(lf.survival.level('hunger') == 2)\n"
			"assert(lf.survival.penalty('strength') == -2)\n"
			"assert(not pcall(lf.survival.get, 'boredom'))\n"
			"assert(string.find(lf.survival.status(), 'hunger hungry 800'))\n"
			"assert(type(lf.survival.temperature()) == 'number')\n"
			"assert(type(lf.survival.natural()) == 'number')\n"
			"assert(lf.survival.warmth() >= 0)\n"
			"assert(string.find(lf.survival.advance(60), 'hunger hungry 860'))\n"
			"assert(lf.survival.add('rations', 2) == 2)\n"
			"assert(lf.survival.count('rations') == 2)\n"
			"assert(not pcall(lf.survival.add, 'unobtainium', 1))\n"
			"assert(lf.survival.eat('rations'))\n"
			"assert(lf.survival.get('hunger') == 560)\n"
			"assert(string.find(lf.survival.provisions(), 'rations:1'))\n"
			"assert(lf.survival.starting_pack())\n"
			"assert(lf.survival.count('bedroll') == 1)\n"
			"assert(lf.survival.eat_bag_food('grilled-fish'))\n"
			"assert(not lf.survival.eat_bag_food('iron-ore'))\n"
			"assert(lf.survival.water() == false)\n"
			"lf.survival.set('thirst', 60)\n"
			"assert(lf.survival.drink())\n"
			"assert(lf.survival.get('thirst') == 30)\n"
			"assert(lf.survival.use())\n"
			"assert(lf.survival.add_fire(0, 0, 0, 2) == 0)\n"
			"assert(lf.survival.fires() == 1)\n"
			"assert(string.find(lf.survival.fire(0), '^0%.00 0%.00 0%.00 2%.00'))\n"
			"assert(lf.survival.fire(1) == nil)\n"
			"assert(lf.survival.heat(1, 0, 0) == 18)\n"
			"assert(lf.survival.heat(9, 0, 0) == 0)\n"
			"assert(lf.survival.rest_kind() == 'none')\n"
			"assert(lf.survival.menu(17, 231) == 'high-rock-heartland')\n"
			"assert(lf.survival.menu() ~= nil)\n"
			"assert(string.find(lf.survival.menu_rows('default'), '^Barley Stew %(4%);'))\n"
			"assert(lf.survival.menu_rows('nowhere') == nil)\n"
			"assert(not pcall(lf.survival.buy, 'nowhere', 0))\n"
			"assert(lf.survival.campfire())\n"
			"assert(lf.survival.fires() == 2)\n"
			"assert(lf.survival.enabled(false) == false)\n"
			"assert(not pcall(lf.survival.eat, 'rations'))\n"
			"assert(lf.survival.enabled(true))\n"
			"ok = true\n";

		dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
		path = g_build_filename(dir, "survival.lua", NULL);
		lf_survival_reset(s);
		g_assert_true(g_file_set_contents(path, source, -1, &error));
		host = lf_mod_host_new(world.config, world.hooks, NULL);
		lf_mod_host_set_session(host, session);
		owner = lf_mod_host_load_script_file(host, path, &error);
		g_assert_no_error(error);
		g_assert_nonnull(owner);
		scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
		g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
		g_assert_true(g_value_get_boolean(&value));
		g_value_unset(&value);
	}

	g_free(seen.need);
	g_free(seen.stage);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* in a town: no camping; the survival key with nothing to eat says so */
static void
test_session_town(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfSurvival *s;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	g_object_set(world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y, "start-in-dungeon", FALSE,
	             "start-tutorial", FALSE, "survival-enabled", TRUE, NULL);
	session = lf_ts_world_new_session(&world);
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	s = lf_survival_get_for_session(session);
	/* survival on at the new game: the starting pack */
	g_assert_cmpint(lf_survival_get_count(s, "bedroll"), ==, 1);
	g_assert_false(lf_survival_camp(s, 8, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpstr(error->message, ==, "You can only make camp in the wilderness.");
	g_clear_error(&error);
	g_assert_false(lf_rest_is_resting(lf_session_get_rest(session)));
	/* the town's region picks its tavern menu: gaps (G10) by the region's
	 * geography, counted from the fixture's CLIMATE.PAK and POLITIC.PAK
	 * (region 0: a High Rock climate, its centre above row 250) */
	{
		gint climate;
		gint row;

		g_assert_true(lf_survival_get_region_profile(s, 0, &climate, &row));
		g_test_message("fixture region 0: climate %d, centre row %d", climate, row);
		g_assert_cmpint(row, <, 250);
	}
	g_assert_cmpstr(lf_survival_get_local_menu_id(s), ==, "high-rock-heartland");
	lf_survival_reset(s);
	g_assert_false(lf_survival_use(s, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* gaps (G10): a fireplace model (ARCH3D 41116) placed beside the player warms; a cabinet does not */
	{
		LfWorld *w = lf_session_get_world(session);
		LfOverworld *overworld = lf_world_get_overworld(w);
		LfScene *pixel_scene;
		gfloat feet[3];
		gfloat origin[3];
		gfloat at[3];
		gint mx;
		gint my;

		g_assert_nonnull(overworld);
		g_assert_true(lf_world_get_map_pixel(w, &mx, &my));
		pixel_scene = lf_overworld_get_pixel_scene(overworld, mx, my);
		g_assert_nonnull(pixel_scene);
		g_assert_true(lf_overworld_get_pixel_scene_origin(overworld, mx, my, origin));
		lf_session_get_player_position(session, feet);
		lf_survival_clear_fires(s);
		g_assert_cmpfloat(lf_survival_get_heat_at(s, feet), ==, 0.0);
		at[0] = feet[0] - origin[0] + 3.0f;
		at[1] = feet[1] - origin[1] + 1.0f;
		at[2] = feet[2] - origin[2];
		lf_scene_add_placement(pixel_scene, 41124, at, 0.5f);
		g_assert_cmpfloat(lf_survival_get_heat_at(s, feet), ==, 0.0);
		lf_scene_add_placement(pixel_scene, 41116, at, 0.5f);
		g_assert_cmpfloat(lf_survival_get_heat_at(s, feet), >, 0.0);
		feet[0] += 20.0f;
		g_assert_cmpfloat(lf_survival_get_heat_at(s, feet), ==, 0.0);
	}

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* gaps (G10, U13.7): the survival page shows the needs and the pack and uses a provision */
static void
test_window(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *heading = NULL;
	g_autofree gchar *chosen_line = NULL;
	LfSurvival *s;
	gint rations;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	g_object_set(world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y, "start-in-dungeon", FALSE,
	             "start-tutorial", FALSE, "survival-enabled", TRUE, NULL);
	session = lf_ts_world_new_session(&world);
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	s = lf_survival_get_for_session(session);
	ui = lf_ui_manager_new(world.config, world.hooks);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);

	/* the survival-pack action opens it: the needs, the temperature, the pack */
	lf_survival_set_value(s, LF_SURVIVAL_NEED_HUNGER, 400.0);
	g_assert_true(lf_ui_windows_handle_action(ui, "survival-pack"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL));
	first = lf_ui_survival_window_get_line(ui, 0);
	g_assert_nonnull(first);
	g_assert_true(g_str_has_prefix(first, "Hunger: "));
	g_assert_nonnull(strstr(first, "(400)"));
	heading = lf_ui_survival_window_get_line(ui, 6);
	g_assert_nonnull(heading);
	g_assert_true(g_str_has_prefix(heading, "The pack, "));
	/* the starting pack's first provision is chosen: the rations */
	g_assert_cmpstr(lf_ui_survival_window_get_chosen(ui), ==, "rations");
	chosen_line = lf_ui_survival_window_get_line(ui, 7);
	g_assert_nonnull(chosen_line);
	g_assert_true(g_str_has_prefix(chosen_line, "> Travel Rations x3"));

	/* Use eats the chosen food */
	rations = lf_survival_get_count(s, "rations");
	g_assert_true(lf_ui_survival_window_click(ui, "Use"));
	g_assert_cmpint(lf_survival_get_count(s, "rations"), ==, rations - 1);
	g_assert_cmpstr(lf_ui_survival_window_get_status(ui), ==, "You eat the Travel Rations.");
	g_assert_cmpfloat(lf_survival_get_value(s, LF_SURVIVAL_NEED_HUNGER), <, 400.0);
	/* Use again: not hungry enough, the reason said */
	g_assert_true(lf_ui_survival_window_click(ui, "Use"));
	g_assert_cmpstr(lf_ui_survival_window_get_status(ui), ==, "You are not hungry.");

	/* Item chooses the next provision held */
	g_assert_true(lf_ui_survival_window_click(ui, "Item"));
	g_assert_cmpstr(lf_ui_survival_window_get_chosen(ui), !=, "rations");
	g_assert_nonnull(lf_ui_survival_window_get_chosen(ui));

	/* in town no camp: the page says why and stays open */
	g_assert_true(lf_ui_survival_window_click(ui, "Camp"));
	g_assert_cmpstr(lf_ui_survival_window_get_status(ui), ==, "You can only make camp in the wilderness.");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL));

	/* Close, and the action toggles */
	g_assert_true(lf_ui_survival_window_click(ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL));
	g_assert_null(lf_ui_survival_window_get_line(ui, 0));
	g_assert_true(lf_ui_windows_handle_action(ui, "survival-pack"));
	g_assert_true(lf_ui_windows_handle_action(ui, "survival-pack"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL));

	/* survival off: no page */
	g_object_set(world.config, "survival-enabled", FALSE, NULL);
	g_assert_false(lf_ui_survival_window_open(ui));

	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/survival/tables", test_tables);
	g_test_add_func("/survival/temperature", test_temperature);
	g_test_add_func("/survival/rates", test_rates);
	g_test_add_func("/survival/wetness", test_wetness);
	g_test_add_func("/survival/fires", test_fires);
	g_test_add_func("/survival/eating", test_eating);
	g_test_add_func("/survival/thresholds", test_thresholds);
	g_test_add_func("/survival/taverns", test_taverns);
	g_test_add_func("/survival/state", test_state);
	g_test_add_func("/survival/session", test_session);
	g_test_add_func("/survival/session-town", test_session_town);
	g_test_add_func("/survival/window", test_window);

	return g_test_run();
}
