/*
 * test-formula-hooks.c - the central formulas as transform hook points (U8.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every formula hook point: a C handler connected to the installed bus
 * changes the formula's result, and without a handler (or a bus) the
 * formula is unchanged.  The motor's two (speed, fall damage) run in a
 * real session over the synthetic overworld.
 */

#include <librefall.h>
#include "economy/lf-economy-private.h"

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-world.h"

#include <libregnum.h>

/* what the handlers do with "value" */
typedef struct {
	gdouble  factor;    /* multiply, unless set >= 0 */
	gdouble  set;       /* a fixed value when >= 0 */
	guint    calls;
	gchar   *fields;    /* the last event's field names */
} Change;

static gboolean
change_value(
	LfHookEvent *event,
	gpointer     user_data
){
	g_auto(GStrv) fields = NULL;
	Change *change;
	gdouble value;

	change = (Change *)user_data;
	change->calls++;
	fields = lf_hook_event_list_fields(event);
	g_free(change->fields);
	change->fields = g_strjoinv(",", fields);
	value = lf_hook_event_get_double(event, "value", 0.0);
	if (change->set >= 0.0)
		value = change->set;
	else
		value *= change->factor;
	lf_hook_event_set_double(event, "value", value);
	return FALSE;
}

/* a fresh bus installed for the formulas, with one handler on @point */
static LfHookBus *
bus_with(
	LfHookPoint  point,
	Change      *change
){
	LfHookBus *hooks;

	hooks = lf_hook_bus_new();
	lf_formula_hooks_install(hooks);
	if (change != NULL)
		lf_hook_bus_connect(hooks, point, change_value, change, NULL, LF_HOOK_PRIORITY_DEFAULT);
	return hooks;
}

static gboolean
has_field(
	const Change *change,
	const gchar  *field
){
	g_auto(GStrv) fields = NULL;

	fields = g_strsplit(change->fields != NULL ? change->fields : "", ",", -1);
	return g_strv_contains((const gchar * const *)fields, field);
}

/* --- the plumbing --- */

static void
test_plumbing(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	Change change = { 2.0, -1.0, 0, NULL };
	LfHookEvent *event;

	/* nothing installed: no event, values stay */
	lf_formula_hooks_install(NULL);
	g_assert_null(lf_formula_hooks_get_bus());
	g_assert_null(lf_formula_hooks_begin(LF_HOOK_FORMULA_GOLD));
	g_assert_cmpint(lf_formula_hooks_finish_int(NULL, 7), ==, 7);
	g_assert_cmpfloat(lf_formula_hooks_finish_double(NULL, 1.5), ==, 1.5);
	g_assert_true(lf_formula_hooks_is_formula(LF_HOOK_FORMULA_TO_HIT));
	g_assert_true(lf_formula_hooks_is_formula(LF_HOOK_FORMULA_FALL_DAMAGE));
	g_assert_false(lf_formula_hooks_is_formula(LF_HOOK_DAMAGE));
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_FORMULA_PRICE), ==, LF_HOOK_REDUCTION_TRANSFORM);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_MOD_SETTING_CHANGED), ==, LF_HOOK_REDUCTION_BROADCAST);

	/* a bus without a handler on the point: still the fast path */
	hooks = bus_with(LF_HOOK_FORMULA_GOLD, NULL);
	g_assert_true(lf_formula_hooks_get_bus() == hooks);
	g_assert_null(lf_formula_hooks_begin(LF_HOOK_FORMULA_GOLD));

	/* a handler: floating results are rounded for integer formulas */
	lf_hook_bus_connect(hooks, LF_HOOK_FORMULA_GOLD, change_value, &change, NULL, LF_HOOK_PRIORITY_DEFAULT);
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_GOLD);
	g_assert_nonnull(event);
	change.factor = 1.25;
	g_assert_cmpint(lf_formula_hooks_finish_int(event, 10), ==, 13);
	g_assert_cmpuint(change.calls, ==, 1);

	/* a non-finite result is ignored */
	change.factor = NAN;
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_GOLD);
	g_assert_cmpint(lf_formula_hooks_finish_int(event, 10), ==, 10);

	/* uninstalling another bus keeps this one; the bus going clears it */
	{
		g_autoptr(LfHookBus) other = NULL;

		other = lf_hook_bus_new();
		lf_formula_hooks_uninstall(other);
		g_assert_true(lf_formula_hooks_get_bus() == hooks);
	}
	g_clear_object(&hooks);
	g_assert_null(lf_formula_hooks_get_bus());
	g_free(change.fields);
}

/* --- combat --- */

static LfEnemy *
make_enemy(void)
{
	LfEnemy *enemy;
	gfloat feet[3] = { 0.0f, 0.0f, 1.5f };

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_entity_set_name(LF_ENTITY(enemy), "Test Rat");
	lf_entity_set_load_id(LF_ENTITY(enemy), G_GUINT64_CONSTANT(4242));
	lf_entity_set_max_health(LF_ENTITY(enemy), 30);
	lf_entity_set_health(LF_ENTITY(enemy), 30);
	return enemy;
}

static void
test_to_hit(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(LfRandom) random = NULL;
	Change change = { 1.0, 0.0, 0, NULL };
	guint hits;
	guint i;

	player = lf_player_new("Me", NULL);
	enemy = make_enemy();
	random = lf_random_new(3);
	hooks = bus_with(LF_HOOK_FORMULA_TO_HIT, &change);

	/* chance 0: never hits */
	hits = 0;
	for (i = 0; i < 50; i++)
		hits += lf_formulas_calculate_successful_hit(LF_ENTITY(player), LF_ENTITY(enemy), 0,
		                                             LF_BODY_PART_CHEST, random) ? 1 : 0;
	g_assert_cmpuint(hits, ==, 0);
	g_assert_cmpuint(change.calls, ==, 50);
	g_assert_true(has_field(&change, "attacker"));
	g_assert_true(has_field(&change, "target"));
	g_assert_true(has_field(&change, "body-part"));
	g_assert_true(has_field(&change, "player"));

	/* chance 100: always */
	change.set = 100.0;
	hits = 0;
	for (i = 0; i < 50; i++)
		hits += lf_formulas_calculate_successful_hit(LF_ENTITY(player), LF_ENTITY(enemy), 0,
		                                             LF_BODY_PART_CHEST, random) ? 1 : 0;
	g_assert_cmpuint(hits, ==, 50);
	g_free(change.fields);
}

static void
test_armor_and_damage(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(LfRandom) random = NULL;
	Change armor = { 1.0, 42.0, 0, NULL };
	Change damage = { 1.0, 77.0, 0, NULL };
	Change sure = { 1.0, 100.0, 0, NULL };
	LfAttackResult result;
	gint classic;

	player = lf_player_new("Me", NULL);
	enemy = make_enemy();
	random = lf_random_new(5);

	/* armour: the struck part's value as the handler says */
	lf_formula_hooks_install(NULL);
	classic = lf_formulas_armor_to_hit(LF_ENTITY(enemy), LF_BODY_PART_HEAD);
	hooks = bus_with(LF_HOOK_FORMULA_ARMOR, &armor);
	g_assert_cmpint(lf_formulas_armor_to_hit(LF_ENTITY(enemy), LF_BODY_PART_HEAD), ==, 42);
	g_assert_cmpint(classic, !=, 42);
	g_assert_true(has_field(&armor, "target"));

	/* damage: every attack lands (to-hit 100) and does what the handler says */
	lf_hook_bus_connect(hooks, LF_HOOK_FORMULA_TO_HIT, change_value, &sure, NULL, LF_HOOK_PRIORITY_DEFAULT);
	lf_hook_bus_connect(hooks, LF_HOOK_FORMULA_ATTACK_DAMAGE, change_value, &damage, NULL, LF_HOOK_PRIORITY_DEFAULT);
	lf_formulas_calculate_attack(LF_ENTITY(player), LF_ENTITY(enemy), NULL, LF_SWING_DIRECTION_DOWN, FALSE,
	                             0.0f, random, &result);
	g_assert_true(result.hit);
	g_assert_cmpint(result.damage, ==, 77);
	g_assert_true(has_field(&damage, "hit"));
	g_assert_true(has_field(&damage, "weapon-template"));

	/* a negative damage is clamped to none */
	damage.set = 0.0;
	damage.factor = -1.0;
	damage.set = -1.0;
	lf_formulas_calculate_attack(LF_ENTITY(player), LF_ENTITY(enemy), NULL, LF_SWING_DIRECTION_DOWN, FALSE,
	                             0.0f, random, &result);
	g_assert_cmpint(result.damage, ==, 0);
	g_free(armor.fields);
	g_free(damage.fields);
	g_free(sure.fields);
}

/* --- character, economy, loot, crime --- */

static void
test_skill_gain_and_encumbrance(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfPlayer) player = NULL;
	Change gain = { 3.0, -1.0, 0, NULL };
	Change carry = { 2.0, -1.0, 0, NULL };
	gint before;

	player = lf_player_new("Me", NULL);
	hooks = bus_with(LF_HOOK_FORMULA_SKILL_GAIN, &gain);
	before = lf_player_get_skill_uses(player, LF_SKILL_LONG_BLADE);
	lf_player_tally_skill(player, LF_SKILL_LONG_BLADE, 1);
	g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_LONG_BLADE), ==, before + 3);
	g_assert_true(has_field(&gain, "skill"));

	/* 1.5 x Strength, doubled */
	g_assert_cmpint(lf_formulas_max_encumbrance(50), ==, 75);
	lf_hook_bus_connect(hooks, LF_HOOK_FORMULA_ENCUMBRANCE, change_value, &carry, NULL, LF_HOOK_PRIORITY_DEFAULT);
	g_assert_cmpint(lf_formulas_max_encumbrance(50), ==, 150);
	g_assert_true(has_field(&carry, "strength"));
	g_free(gain.fields);
	g_free(carry.fields);
}

static void
test_price_and_lockpick(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfSession) session = NULL;
	Change price = { 0.5, -1.0, 0, NULL };
	Change pick = { 1.0, 100.0, 0, NULL };
	gint buying;
	gint selling;

	/* a bare session: no player, the merchant's own skills */
	session = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	lf_formula_hooks_install(NULL);
	buying = lf_economy_trade_price(session, 1000, 10, FALSE);
	selling = lf_economy_trade_price(session, 1000, 10, TRUE);
	hooks = bus_with(LF_HOOK_FORMULA_PRICE, &price);
	g_assert_cmpint(lf_economy_trade_price(session, 1000, 10, FALSE), ==, (buying + 1) / 2);
	g_assert_cmpint(lf_economy_trade_price(session, 1000, 10, TRUE), ==, (selling + 1) / 2);
	g_assert_true(has_field(&price, "selling"));
	g_assert_true(has_field(&price, "cost"));

	/* a hopeless lock: certain with the handler */
	g_assert_cmpint(lf_crime_exterior_lockpick_chance(20, 5), <, 100);
	lf_hook_bus_connect(hooks, LF_HOOK_FORMULA_LOCKPICK, change_value, &pick, NULL, LF_HOOK_PRIORITY_DEFAULT);
	g_assert_cmpint(lf_crime_exterior_lockpick_chance(20, 5), ==, 100);
	g_assert_cmpint(lf_crime_interior_lockpick_chance(1, 20, 5), ==, 100);
	g_assert_true(has_field(&pick, "interior"));
	g_assert_true(has_field(&pick, "lock-value"));
	g_free(price.fields);
	g_free(pick.fields);
}

static void
test_loot(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfItemCollection) items = NULL;
	g_autoptr(GError) error = NULL;
	Change gold = { 10.0, -1.0, 0, NULL };
	Change level = { 1.0, 4.0, 0, NULL };
	gint found;

	templates = lf_ti_template_table();
	generator = lf_ti_loot_generator(templates);
	random = lf_random_new(9);

	/* "J": 50 .. 150 gold times the level; the level is 4 by the
	 * handler, the gold ten times what the roll gave */
	hooks = bus_with(LF_HOOK_FORMULA_LOOT_LEVEL, &level);
	lf_hook_bus_connect(hooks, LF_HOOK_FORMULA_GOLD, change_value, &gold, NULL, LF_HOOK_PRIORITY_DEFAULT);
	items = lf_item_collection_new();
	g_assert_true(lf_loot_generator_generate(generator, "J", 1, random, items, &error));
	g_assert_no_error(error);
	found = lf_item_collection_count_gold(items);
	g_assert_cmpint(found, >=, 50 * 4 * 10);
	g_assert_cmpint(found, <=, 150 * 4 * 10);
	g_assert_cmpint(found % 40, ==, 0);
	g_assert_cmpuint(level.calls, ==, 1);
	g_assert_true(has_field(&gold, "level"));
	g_free(gold.fields);
	g_free(level.fields);
}

/* --- the motor, in a session --- */

typedef struct {
	gint   damage;
	guint  landed;
} Landing;

static gboolean
on_landed(
	LfHookEvent *event,
	gpointer     user_data
){
	Landing *landing;

	landing = (Landing *)user_data;
	landing->damage = (gint)lf_hook_event_get_int(event, "damage", -1);
	landing->landed++;
	return FALSE;
}

/* walks @ticks steps forward in the synthetic exterior; the distance */
static gfloat
walk(
	LfSession *session,
	guint      ticks
){
	LfMotorInput input;
	gfloat before[3];
	gfloat after[3];
	guint i;

	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	lf_session_get_player_position(session, before);
	for (i = 0; i < ticks; i++) {
		lf_session_set_player_input(session, &input);
		lf_session_step(session, 1.0 / 60.0);
	}
	lf_session_get_player_position(session, after);
	lf_session_set_player_input(session, NULL);
	return hypotf(after[0] - before[0], after[2] - before[2]);
}

static void
test_motor(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *script = NULL;
	g_autofree gchar *owner = NULL;
	g_autoptr(LfModHost) host = NULL;
	Change speed = { 2.0, -1.0, 0, NULL };
	Change fall = { 1.0, 3.0, 0, NULL };
	Landing landing = { -1, 0 };
	gfloat classic;
	gfloat faster;
	gfloat feet[3];
	guint i;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	root = g_build_filename(g_get_user_data_dir(), "game", NULL);
	g_assert_cmpint(g_mkdir_with_parents(root, 0700), ==, 0);
	arena2 = lf_tl_make_overworld(root);
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	/* the session installed its bus */
	g_assert_true(lf_formula_hooks_get_bus() == hooks);

	/* outside the fixture's dungeon: terrain to walk on (lf.world, Lua) */
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	host = lf_mod_host_new(config, hooks, vfs);
	lf_mod_host_set_session(host, session);
	script = g_build_filename(root, "outside.lua", NULL);
	g_assert_true(g_file_set_contents(script, "lf.world.enter_dungeon('Castle Test')\nlf.world.exit()\n", -1,
	                                  &error));
	owner = lf_mod_host_load_script_file(host, script, &error);
	g_assert_no_error(error);

	/* settle on the terrain, then walk with and without the handler */
	for (i = 0; i < 120; i++)
		lf_session_step(session, 1.0 / 60.0);
	classic = walk(session, 60);
	lf_hook_bus_connect(hooks, LF_HOOK_FORMULA_MOVE_SPEED, change_value, &speed, NULL, LF_HOOK_PRIORITY_DEFAULT);
	faster = walk(session, 60);
	g_assert_cmpfloat(classic, >, 0.5f);
	g_assert_cmpfloat(faster, >, classic * 1.7f);
	g_assert_true(has_field(&speed, "running"));
	g_assert_true(has_field(&speed, "swimming"));

	/* a fall from 20 m: the handler's damage is what player-landed reports */
	lf_hook_bus_connect(hooks, LF_HOOK_FORMULA_FALL_DAMAGE, change_value, &fall, NULL, LF_HOOK_PRIORITY_DEFAULT);
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, LF_HOOK_PRIORITY_DEFAULT);
	lf_session_get_player_position(session, feet);
	feet[1] += 20.0f;
	lf_session_teleport_player(session, feet);
	for (i = 0; i < 600 && landing.landed == 0; i++)
		lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpuint(landing.landed, ==, 1);
	g_assert_cmpint(landing.damage, ==, 3);
	g_assert_true(has_field(&fall, "fall-distance"));

	/* the session's dispose uninstalls its bus */
	g_clear_object(&session);
	g_assert_null(lf_formula_hooks_get_bus());
	g_free(speed.fields);
	g_free(fall.fields);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formula-hooks/plumbing", test_plumbing);
	g_test_add_func("/formula-hooks/to-hit", test_to_hit);
	g_test_add_func("/formula-hooks/armor-and-damage", test_armor_and_damage);
	g_test_add_func("/formula-hooks/skill-gain-and-encumbrance", test_skill_gain_and_encumbrance);
	g_test_add_func("/formula-hooks/price-and-lockpick", test_price_and_lockpick);
	g_test_add_func("/formula-hooks/loot", test_loot);
	g_test_add_func("/formula-hooks/motor", test_motor);
	return g_test_run();
}
