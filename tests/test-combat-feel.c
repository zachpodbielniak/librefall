/*
 * test-combat-feel.c - M11 unit U11.5: combat feel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfCombatFeel on synthetic sessions (fixtures/lf-test-session.c with
 * the M3 and M5 data): the respawn's penalties and placement (the
 * dungeon's entrance, a town, the hook's changes and refusal), arrow
 * recovery by seeded draws and the stuck piles, fletching, the wallet's
 * limits (the bank, the ground, the loot window's take, the weight of
 * gold), the healing supply's cooldown, repair kits, the dual-wield off
 * hand, the hit flash and sprays, the readied hands' gate, the save
 * state and its refusals, a save round trip and lf.combat from Lua.
 * Nothing reads the developer's game data.
 */

#include <glib.h>
#include <math.h>
#include <string.h>

#include "librefall.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-session.h"

#define TEMPLATE_DAGGER (113)
#define TEMPLATE_STAFF  (115)

/* =========================================================================
 * Pure rules
 * ========================================================================= */

static void
test_rules(void)
{
	/* the gold a respawn takes: rounded down, never more than carried */
	g_assert_cmpint(lf_combat_feel_gold_loss(1000, 10), ==, 100);
	g_assert_cmpint(lf_combat_feel_gold_loss(999, 10), ==, 99);
	g_assert_cmpint(lf_combat_feel_gold_loss(5, 10), ==, 0);
	g_assert_cmpint(lf_combat_feel_gold_loss(500, 0), ==, 0);
	g_assert_cmpint(lf_combat_feel_gold_loss(500, 250), ==, 500);
	g_assert_cmpint(lf_combat_feel_gold_loss(0, 50), ==, 0);
	g_assert_cmpint(lf_combat_feel_gold_loss(-10, 50), ==, 0);

	/* a worn piece's loss: at least 1 when anything is taken */
	g_assert_cmpint(lf_combat_feel_condition_loss(1000, 10), ==, 100);
	g_assert_cmpint(lf_combat_feel_condition_loss(5, 10), ==, 1);
	g_assert_cmpint(lf_combat_feel_condition_loss(1000, 0), ==, 0);
	g_assert_cmpint(lf_combat_feel_condition_loss(0, 10), ==, 0);

	/* bandages: percent plus a tenth of Medical, at least 1 */
	g_assert_cmpint(lf_combat_feel_bandage_heal(100, 15, 0), ==, 15);
	g_assert_cmpint(lf_combat_feel_bandage_heal(100, 15, 50), ==, 20);
	g_assert_cmpint(lf_combat_feel_bandage_heal(200, 10, 100), ==, 40);
	g_assert_cmpint(lf_combat_feel_bandage_heal(3, 1, 0), ==, 1);
	g_assert_cmpint(lf_combat_feel_bandage_heal(0, 15, 50), ==, 0);

	/* repair kits: a share of the maximum, at least 1 */
	g_assert_cmpint(lf_combat_feel_repair_amount(1000, 25), ==, 250);
	g_assert_cmpint(lf_combat_feel_repair_amount(3, 25), ==, 1);
	g_assert_cmpint(lf_combat_feel_repair_amount(0, 25), ==, 0);

	/* the sprays of the blood indices */
	g_assert_cmpint(lf_combat_feel_impact_for_blood(0), ==, LF_IMPACT_KIND_BLOOD);
	g_assert_cmpint(lf_combat_feel_impact_for_blood(1), ==, LF_IMPACT_KIND_DUST);
	g_assert_cmpint(lf_combat_feel_impact_for_blood(2), ==, LF_IMPACT_KIND_SPARKS);
	g_assert_cmpint(lf_combat_feel_impact_for_blood(9), ==, LF_IMPACT_KIND_BLOOD);

	/* the nicks saves and scripts use */
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_DEATH_MODE, LF_DEATH_MODE_RESPAWN), ==, "respawn");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_RESPAWN_KIND, LF_RESPAWN_KIND_DUNGEON), ==, "dungeon");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SUPPLY_KIND, LF_SUPPLY_KIND_REPAIR_KIT), ==, "repair-kit");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_PLAYER_RESPAWN), ==, "player-respawn");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_ARROW_LANDED), ==, "arrow-landed");
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_PLAYER_RESPAWN), ==, LF_HOOK_REDUCTION_TRANSFORM);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_ARROW_LANDED), ==, LF_HOOK_REDUCTION_TRANSFORM);
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld     world;
	LfSession    *session;
	LfCombatFeel *feel;
} Fx;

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
	lf_tm5_add_m5_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->feel = lf_combat_feel_get_for_session(f->session);
	g_assert_nonnull(f->feel);
	g_assert_true(lf_combat_feel_attach(f->session) == f->feel);
	g_assert_true(lf_combat_feel_get_session(f->feel) == f->session);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

static LfItemTemplateTable *
templates(Fx *f)
{
	LfItemTemplateTable *table;

	table = lf_session_get_item_templates(f->session);
	g_assert_nonnull(table);
	return table;
}

/* a new carried item; returns the stack holding it */
static LfItem *
carry(
	Fx     *f,
	LfItem *item
){
	g_autoptr(LfItem) owned = item;   /* (transfer full): the inventory keeps its own */

	g_assert_nonnull(owned);
	return lf_item_collection_add(lf_entity_get_items(player(f)), owned);
}

static LfItem *
make_weapon(
	Fx   *f,
	gint  template_index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_builder_create_weapon(templates(f), template_index, 0, LF_MOBILE_GENDER_MALE,
	                                     lf_session_get_random(f->session), &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* the stacks of @group / @group_index the player carries */
static gint
count_carried(
	Fx          *f,
	LfItemGroup  group,
	gint         group_index
){
	LfItemCollection *items;
	gint count;
	guint i;

	items = lf_entity_get_items(player(f));
	count = 0;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_group(item) == group && lf_item_get_group_index(item) == group_index)
			count += lf_item_get_stack_count(item);
	}
	return count;
}

/* the player's ordinary arrows */
static gint
count_arrows(Fx *f)
{
	LfItemCollection *items;
	gint count;
	guint i;

	items = lf_entity_get_items(player(f));
	count = 0;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS && lf_item_get_template_index(item) == 131)
			count += lf_item_get_stack_count(item);
	}
	return count;
}

/* runs the session for @seconds in tenth-second steps */
static void
step_seconds(
	Fx      *f,
	gdouble  seconds
){
	gdouble done;

	for (done = 0.0; done < seconds; done += 0.1)
		lf_session_step(f->session, 0.1);
}

static gfloat
distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	             (a[2] - b[2]) * (a[2] - b[2]));
}

/* =========================================================================
 * Respawn
 * ========================================================================= */

typedef struct {
	guint     calls;
	gchar    *kind;
	gint      set_gold_loss;   /* -1: leave */
	gboolean  cancel;
} RespawnSpy;

static gboolean
on_respawn_spy(
	LfHookEvent *event,
	gpointer     user_data
){
	RespawnSpy *spy;

	spy = (RespawnSpy *)user_data;
	spy->calls++;
	g_free(spy->kind);
	spy->kind = g_strdup(lf_hook_event_get_string(event, "kind"));
	g_assert_true(LF_IS_PLAYER(lf_hook_event_get_subject(event)));
	g_assert_cmpint(lf_hook_event_get_int(event, "health", 0), ==, 50);
	if (spy->set_gold_loss >= 0)
		lf_hook_event_set_int(event, "gold-loss", spy->set_gold_loss);
	if (spy->cancel)
		lf_hook_event_set_boolean(event, "cancel", TRUE);
	return FALSE;
}

static void
test_respawn_dungeon(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRespawnPoint point;
	RespawnSpy spy;
	LfEquipTable *equipment;
	LfItem *dagger;
	gfloat feet[3];
	gfloat away[3];
	gint attributes;
	gint strength_mod;
	gint max_condition;
	guint id;

	(void)data;
	/* --- the new game's dungeon is the first point --- */
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_combat_feel_get_respawn_point(f->feel, &point));
	g_assert_cmpint(point.kind, ==, LF_RESPAWN_KIND_DUNGEON);
	g_assert_cmpint(point.map_x, ==, 101);
	g_assert_cmpint(point.map_y, ==, 200);

	/* --- classic: no respawn, and none for the living --- */
	g_assert_cmpint(lf_combat_feel_get_death_mode(f->feel), ==, LF_DEATH_MODE_CLASSIC);
	g_assert_false(lf_combat_feel_respawn(f->feel, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(f->world.config, "death-mode", LF_DEATH_MODE_RESPAWN, NULL);
	g_assert_false(lf_combat_feel_respawn(f->feel, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the player walks off with gold and a dagger, and dies --- */
	equipment = lf_entity_get_equipment(player(f));
	lf_equip_table_clear(equipment);
	dagger = carry(f, make_weapon(f, TEMPLATE_DAGGER));
	g_assert_cmpint(lf_equip_table_equip(equipment, dagger, NULL), !=, LF_EQUIP_SLOT_NONE);
	max_condition = lf_item_get_max_condition(dagger);
	g_assert_cmpint(max_condition, >, 10);
	lf_item_set_condition(dagger, max_condition);
	lf_entity_set_gold(player(f), 1000);
	lf_session_get_player_position(f->session, feet);
	memcpy(away, feet, sizeof(away));
	away[0] += 4.0f;
	lf_session_teleport_player(f->session, away);
	lf_entity_die(player(f), NULL);
	g_assert_true(lf_session_is_player_dead(f->session));

	/* --- a hook may refuse: the player stays dead --- */
	memset(&spy, 0, sizeof(spy));
	spy.set_gold_loss = -1;
	spy.cancel = TRUE;
	id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_PLAYER_RESPAWN, on_respawn_spy, &spy, NULL, 0);
	g_assert_false(lf_combat_feel_respawn(f->feel, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_session_is_player_dead(f->session));
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 1000);

	/* --- the respawn: back at the entrance with the penalties --- */
	spy.cancel = FALSE;
	g_assert_true(lf_combat_feel_respawn(f->feel, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(spy.calls, ==, 2);
	g_assert_cmpstr(spy.kind, ==, "dungeon");
	g_assert_false(lf_session_is_player_dead(f->session));
	g_assert_false(lf_entity_is_dead(player(f)));
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 900);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, MAX(lf_entity_get_max_health(player(f)) / 2, 1));
	g_assert_cmpint(lf_item_get_condition(dagger), ==,
	                max_condition - lf_combat_feel_condition_loss(max_condition, 10));
	lf_session_get_player_position(f->session, away);
	g_assert_cmpfloat(distance(away, point.feet), <, 0.5f);

	/* the penalty: ten points off every attribute for 300 seconds */
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(f->feel, &attributes), ==, 300.0);
	g_assert_cmpint(attributes, ==, 10);
	lf_session_step(f->session, 0.02);
	strength_mod = lf_effect_manager_get_stat_mod(lf_entity_get_effects(player(f)), LF_ATTRIBUTE_STRENGTH);
	g_assert_cmpint(strength_mod, ==, -10);

	/* --- a second death: the hook halves the purse instead --- */
	lf_entity_die(player(f), NULL);
	spy.set_gold_loss = 50;
	g_assert_true(lf_combat_feel_respawn(f->feel, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 450);
	/* the penalty restarts, never twice over */
	lf_session_step(f->session, 0.02);
	g_assert_cmpint(lf_effect_manager_get_stat_mod(lf_entity_get_effects(player(f)), LF_ATTRIBUTE_STRENGTH),
	                ==, -10);
	lf_hook_bus_disconnect(f->world.hooks, id);
	g_free(spy.kind);

	/* --- the penalty's clock runs out on the ticks --- */
	g_object_set(f->world.config, "death-debuff-seconds", 1, NULL);
	lf_entity_die(player(f), NULL);
	g_assert_true(lf_combat_feel_respawn(f->feel, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(f->feel, NULL), ==, 1.0);
	step_seconds(f, 1.5);
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(f->feel, &attributes), ==, 0.0);
	g_assert_cmpint(attributes, ==, 0);
	g_assert_cmpint(lf_effect_manager_get_stat_mod(lf_entity_get_effects(player(f)), LF_ATTRIBUTE_STRENGTH),
	                ==, 0);
}

static void
test_respawn_town(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRespawnPoint dungeon;
	LfRespawnPoint point;
	LfArrivalPoint arrival;
	LfWorld *world;
	gfloat feet[3];
	gfloat came[3];
	gfloat frame[3];

	(void)data;
	world = lf_session_get_world(f->session);
	g_object_set(f->world.config, "death-mode", LF_DEATH_MODE_RESPAWN, "death-gold-loss", 0, NULL);
	g_assert_true(lf_combat_feel_get_respawn_point(f->feel, &dungeon));

	/* --- out of the dungeon: the town around it is the point --- */
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	g_assert_true(lf_combat_feel_get_respawn_point(f->feel, &point));
	g_assert_cmpint(point.kind, ==, LF_RESPAWN_KIND_TOWN);
	g_assert_cmpint(point.map_x, ==, 101);
	g_assert_cmpint(point.map_y, ==, 200);
	/* G1 (U11.5): where the player came out, in the map pixel's fixed frame */
	lf_session_get_player_position(f->session, came);
	g_assert_true(lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), 101, 200, frame));
	g_assert_cmpfloat(fabsf(point.feet[0] - (came[0] - frame[0])), <, 0.01f);
	g_assert_cmpfloat(fabsf(point.feet[2] - (came[2] - frame[2])), <, 0.01f);
	/* noting the same space again changes nothing */
	g_assert_false(lf_combat_feel_note_space(f->feel));

	/* --- a death out here: where the player came into the town --- */
	lf_entity_set_gold(player(f), 300);
	lf_entity_die(player(f), NULL);
	g_assert_true(lf_combat_feel_respawn(f->feel, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 300);
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), 101, 200, frame));
	g_assert_cmpfloat(fabsf(feet[0] - (frame[0] + point.feet[0])), <, 0.5f);
	g_assert_cmpfloat(fabsf(feet[2] - (frame[2] + point.feet[2])), <, 0.5f);

	/* --- a town point of an older save (no feet): the pixel's arrival --- */
	{
		LfRespawnPoint older;

		older = point;
		memset(older.feet, 0, sizeof(older.feet));
		lf_combat_feel_set_respawn_point(f->feel, &older);
		lf_entity_die(player(f), NULL);
		g_assert_true(lf_combat_feel_respawn(f->feel, &error));
		g_assert_no_error(error);
		g_assert_true(lf_world_get_arrival(world, &arrival));
		lf_session_get_player_position(f->session, feet);
		g_assert_cmpfloat(distance(feet, arrival.position), <, 0.5f);
	}

	/* --- a point in another space: the dungeon is entered again --- */
	lf_combat_feel_set_respawn_point(f->feel, &dungeon);
	lf_entity_die(player(f), NULL);
	g_assert_true(lf_combat_feel_respawn(f->feel, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat(distance(feet, dungeon.feet), <, 0.5f);

	/* --- no point at all: where the space let the player in --- */
	lf_combat_feel_set_respawn_point(f->feel, NULL);
	g_assert_false(lf_combat_feel_get_respawn_point(f->feel, &point));
	g_assert_cmpint(point.kind, ==, LF_RESPAWN_KIND_NONE);
	lf_entity_die(player(f), NULL);
	g_assert_true(lf_combat_feel_respawn(f->feel, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat(distance(feet, arrival.position), <, 0.5f);

	/* --- a point that cannot be entered: an error, still dead --- */
	point = dungeon;
	point.map_x = 400;
	point.map_y = 400;
	lf_combat_feel_set_respawn_point(f->feel, &point);
	lf_entity_die(player(f), NULL);
	g_assert_false(lf_combat_feel_respawn(f->feel, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_true(lf_session_is_player_dead(f->session));
}

/* =========================================================================
 * Arrows
 * ========================================================================= */

static gboolean
on_arrow_keep(
	LfHookEvent *event,
	gpointer     user_data
){
	guint *calls;

	calls = (guint *)user_data;
	(*calls)++;
	lf_hook_event_set_boolean(event, "recover", TRUE);
	return FALSE;
}

/* the stuck piles of the active space and the arrows in them */
static guint
stuck_piles(
	Fx   *f,
	gint *out_arrows
){
	LfLootSystem *loot;
	guint piles;
	guint i;

	loot = lf_session_get_loot(f->session);
	piles = 0;
	*out_arrows = 0;
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		LfItemCollection *items;
		guint k;

		container = lf_loot_system_get_container(loot, i);
		if (g_strcmp0(lf_container_get_name(container), LF_COMBAT_FEEL_STUCK_ARROWS_NAME) != 0)
			continue;
		g_assert_cmpint(lf_container_get_kind(container), ==, LF_CONTAINER_KIND_DROPPED_LOOT);
		piles++;
		items = lf_container_get_items(container);
		for (k = 0; k < lf_item_collection_get_count(items); k++)
			*out_arrows += lf_item_get_stack_count(lf_item_collection_get_item(items, k));
	}
	return piles;
}

static void
test_arrows(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];
	gfloat wall[3];
	gfloat far_wall[3];
	gint arrows;
	guint hits;
	guint misses;
	guint calls;
	guint id;
	guint i;

	(void)data;
	lf_session_get_player_position(f->session, feet);
	feet[0] += 3.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	memcpy(wall, feet, sizeof(wall));
	wall[1] += 1.0f;
	memcpy(far_wall, wall, sizeof(far_wall));
	far_wall[2] += 5.0f;

	/* --- classic: a hit is kept, a miss is lost --- */
	g_assert_true(lf_combat_feel_land_arrow(f->feel, LF_ENTITY(enemy), wall));
	g_assert_false(lf_combat_feel_land_arrow(f->feel, NULL, wall));
	g_assert_cmpuint(stuck_piles(f, &arrows), ==, 0);

	/* --- recovery: the seeded draws land near their chances --- */
	g_object_set(f->world.config, "arrows-recovery", TRUE, "arrows-hit-recovery", 50,
	             "arrows-miss-recovery", 75, NULL);
	hits = 0;
	misses = 0;
	for (i = 0; i < 400; i++) {
		if (lf_combat_feel_land_arrow(f->feel, LF_ENTITY(enemy), wall))
			hits++;
		if (lf_combat_feel_land_arrow(f->feel, NULL, wall))
			misses++;
	}
	g_assert_cmpuint(hits, >, 160);
	g_assert_cmpuint(hits, <, 240);
	g_assert_cmpuint(misses, >, 260);
	g_assert_cmpuint(misses, <, 340);
	/* every recovered miss joined one pile at that spot */
	g_assert_cmpuint(stuck_piles(f, &arrows), ==, 1);
	g_assert_cmpint(arrows, ==, (gint)misses);

	/* --- certain and never --- */
	g_object_set(f->world.config, "arrows-hit-recovery", 0, "arrows-miss-recovery", 100, NULL);
	g_assert_false(lf_combat_feel_land_arrow(f->feel, LF_ENTITY(enemy), wall));
	g_assert_true(lf_combat_feel_land_arrow(f->feel, NULL, far_wall));
	g_assert_cmpuint(stuck_piles(f, &arrows), ==, 2);
	g_assert_cmpint(arrows, ==, (gint)misses + 1);

	/* --- a mod keeps every arrow --- */
	g_object_set(f->world.config, "arrows-miss-recovery", 0, NULL);
	calls = 0;
	id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_ARROW_LANDED, on_arrow_keep, &calls, NULL, 0);
	g_assert_true(lf_combat_feel_land_arrow(f->feel, LF_ENTITY(enemy), wall));
	g_assert_true(lf_combat_feel_land_arrow(f->feel, NULL, far_wall));
	g_assert_cmpuint(calls, ==, 2);
	lf_hook_bus_disconnect(f->world.hooks, id);
	g_assert_cmpuint(stuck_piles(f, &arrows), ==, 2);
	g_assert_cmpint(arrows, ==, (gint)misses + 2);

	/* --- the player takes a pile: arrows into the quiver, the pile goes --- */
	{
		LfLootSystem *loot;
		LfContainer *pile;
		gint before;

		loot = lf_session_get_loot(f->session);
		pile = lf_combat_feel_stick_arrow(f->feel, far_wall);
		g_assert_nonnull(pile);
		before = count_arrows(f);
		g_assert_true(lf_loot_system_take_all(loot, pile));
		g_assert_cmpint(count_arrows(f), ==, before + 3);
		g_assert_cmpuint(stuck_piles(f, &arrows), ==, 1);
	}
}

static void
test_fletching(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) torch = NULL;
	g_autoptr(LfItem) feather = NULL;
	LfItem *staff;
	gint before;

	(void)data;
	staff = carry(f, make_weapon(f, TEMPLATE_STAFF));
	g_assert_cmpint(lf_combat_feel_fletch_yield(staff), ==, LF_COMBAT_FEEL_STAFF_ARROWS);
	torch = lf_item_new(templates(f), LF_ITEM_GROUP_USELESS_ITEMS2, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_combat_feel_fletch_yield(torch), ==, LF_COMBAT_FEEL_TORCH_ARROWS);
	carry(f, g_object_ref(torch));
	feather = lf_item_new(templates(f), LF_ITEM_GROUP_CREATURE_INGREDIENTS2, 0, &error);
	g_assert_no_error(error);
	g_assert_false(lf_combat_feel_is_feather(staff));
	lf_item_set_custom_name(feather, "Griffin Feather");
	g_assert_true(lf_combat_feel_is_feather(feather));
	carry(f, g_object_ref(feather));
	before = count_arrows(f);

	/* --- off: nothing --- */
	g_assert_cmpint(lf_combat_feel_fletch(f->feel, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the staff with the feather first, then the torch alone --- */
	g_object_set(f->world.config, "arrows-fletching", TRUE, NULL);
	g_assert_cmpint(lf_combat_feel_fletch(f->feel, &error), ==,
	                LF_COMBAT_FEEL_STAFF_ARROWS + LF_COMBAT_FEEL_FEATHER_BONUS);
	g_assert_no_error(error);
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(player(f)), staff));
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(player(f)), feather));
	g_assert_cmpint(count_arrows(f), ==, before + LF_COMBAT_FEEL_STAFF_ARROWS + LF_COMBAT_FEEL_FEATHER_BONUS);
	g_assert_cmpint(lf_combat_feel_fletch(f->feel, &error), ==, LF_COMBAT_FEEL_TORCH_ARROWS);
	g_assert_no_error(error);
	g_assert_cmpint(count_arrows(f), ==, before + LF_COMBAT_FEEL_STAFF_ARROWS + LF_COMBAT_FEEL_FEATHER_BONUS +
	                                     LF_COMBAT_FEEL_TORCH_ARROWS);

	/* --- with the professions on, arrows have one source: the fletching
	 * profession.  The wood is cut into the bag's rough timber and the
	 * feather kept as feathers; no arrow is made here (M13 gaps) --- */
	{
		g_autoptr(LfItem) second_feather = NULL;
		LfProfessions *professions;
		LfMaterialsBag *bag;
		gint arrows;

		professions = lf_professions_get_for_session(f->session);
		g_assert_nonnull(professions);
		bag = lf_professions_get_bag(professions);
		g_object_set(f->world.config, "professions-enabled", TRUE, NULL);
		carry(f, make_weapon(f, TEMPLATE_STAFF));
		second_feather = lf_item_new(templates(f), LF_ITEM_GROUP_CREATURE_INGREDIENTS2, 0, &error);
		g_assert_no_error(error);
		lf_item_set_custom_name(second_feather, "Eagle Feather");
		carry(f, g_object_ref(second_feather));
		arrows = count_arrows(f);
		g_assert_cmpint(lf_combat_feel_fletch(f->feel, &error), ==,
		                LF_COMBAT_FEEL_STAFF_TIMBER + LF_COMBAT_FEEL_FEATHER_BONUS);
		g_assert_no_error(error);
		g_assert_cmpint(count_arrows(f), ==, arrows);
		g_assert_cmpint(lf_materials_bag_get_total(bag, "rough-timber"), ==, LF_COMBAT_FEEL_STAFF_TIMBER);
		g_assert_cmpint(lf_materials_bag_get_total(bag, "feather"), ==, LF_COMBAT_FEEL_FEATHER_BONUS);
		g_assert_false(lf_item_collection_contains(lf_entity_get_items(player(f)), second_feather));
		g_object_set(f->world.config, "professions-enabled", FALSE, NULL);
	}

	/* --- no wood left (a worn staff does not count) --- */
	{
		LfItem *worn;

		worn = carry(f, make_weapon(f, TEMPLATE_STAFF));
		lf_equip_table_clear(lf_entity_get_equipment(player(f)));
		g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(player(f)), worn, NULL), !=,
		                LF_EQUIP_SLOT_NONE);
	}
	g_assert_cmpint(lf_combat_feel_fletch(f->feel, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* =========================================================================
 * The wallet
 * ========================================================================= */

static void
test_wallet(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) coins = NULL;
	LfLootSystem *loot;
	LfContainer *pile;
	LfBank *bank;
	gint banked;
	gdouble weight;

	(void)data;
	loot = lf_session_get_loot(f->session);
	bank = lf_economy_get_bank(lf_session_get_economy(f->session));
	g_assert_nonnull(bank);

	/* --- off: no limit at all --- */
	lf_entity_set_gold(player(f), 20000);
	g_assert_cmpint(lf_combat_feel_get_wallet_capacity(f->feel), ==, -1);
	g_assert_cmpint(lf_combat_feel_get_wallet_room(f->feel), ==, -1);
	g_assert_cmpint(lf_combat_feel_enforce_wallet(f->feel, &banked), ==, 0);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 20000);
	g_assert_cmpint(lf_loot_system_get_gold_limit(loot), ==, -1);

	/* --- on: the overflow goes to the region's bank --- */
	g_object_set(f->world.config, "wallet-enabled", TRUE, "wallet-capacity", 1000, NULL);
	lf_entity_set_gold(player(f), 1500);
	g_assert_cmpint(lf_combat_feel_get_wallet_capacity(f->feel), ==, 1000);
	g_assert_cmpint(lf_combat_feel_get_wallet_room(f->feel), ==, 0);
	g_assert_cmpint(lf_combat_feel_enforce_wallet(f->feel, &banked), ==, 500);
	g_assert_cmpint(banked, ==, 500);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 1000);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 500);
	g_assert_cmpint(lf_loot_system_get_gold_limit(loot), ==, 1000);

	/* --- or onto the ground --- */
	g_object_set(f->world.config, "wallet-overflow-to-bank", FALSE, NULL);
	lf_entity_set_gold(player(f), 1200);
	g_assert_cmpint(lf_combat_feel_enforce_wallet(f->feel, &banked), ==, 200);
	g_assert_cmpint(banked, ==, 0);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 1000);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 500);
	pile = lf_loot_system_get_container(loot, lf_loot_system_get_count(loot) - 1);
	g_assert_cmpstr(lf_container_get_name(pile), ==, "Gold");
	g_assert_cmpint(lf_item_collection_count_gold(lf_container_get_items(pile)), ==, 200);

	/* --- the loot window takes only what fits --- */
	lf_entity_set_gold(player(f), 900);
	coins = lf_item_new_gold(templates(f), 800);
	g_assert_nonnull(coins);
	{
		gfloat at[3];

		lf_session_get_player_position(f->session, at);
		pile = lf_loot_system_add_pile(loot, coins, at, "Purse");
	}
	g_assert_true(lf_loot_system_take(loot, pile, coins));
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 1000);
	g_assert_cmpint(lf_item_collection_count_gold(lf_container_get_items(pile)), ==, 700);
	/* full: refused, the pile keeps its gold */
	g_assert_false(lf_loot_system_take(loot, pile, coins));
	g_assert_cmpint(lf_item_collection_count_gold(lf_container_get_items(pile)), ==, 700);
	/* the wallet off: the rest comes along */
	g_object_set(f->world.config, "wallet-enabled", FALSE, NULL);
	lf_session_step(f->session, 0.02);
	g_assert_cmpint(lf_loot_system_get_gold_limit(loot), ==, -1);
	g_assert_true(lf_loot_system_take(loot, pile, coins));
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 1700);

	/* --- the weight of gold (classic 400 pieces a kilogram) --- */
	lf_entity_set_gold(player(f), 800);
	weight = lf_player_get_encumbrance(LF_PLAYER(player(f)));
	g_assert_cmpint(lf_player_get_gold_per_kilogram(LF_PLAYER(player(f))), ==, 400);
	g_object_set(f->world.config, "wallet-gold-per-kilogram", 100, NULL);
	lf_session_step(f->session, 0.02);
	g_assert_cmpint(lf_player_get_gold_per_kilogram(LF_PLAYER(player(f))), ==, 100);
	g_assert_cmpfloat(fabs(lf_player_get_encumbrance(LF_PLAYER(player(f))) - (weight + 8.0 - 2.0)), <, 1e-6);
}

/* =========================================================================
 * G9: combat wear, arrows in foes, the wallet and the bank, bandages
 * ========================================================================= */

static void
test_wear(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autofree gchar *line = NULL;
	LfEnemy *foe;
	LfEntity *wearer;
	gfloat feet[3];
	gint sword_before;
	gint cuirass_before;

	(void)data;
	/* the pure numbers */
	g_assert_cmpint(lf_combat_wear_weapon_amount(0), ==, 0);
	g_assert_cmpint(lf_combat_wear_weapon_amount(5), ==, 1);
	g_assert_cmpint(lf_combat_wear_weapon_amount(24), ==, 2);
	g_assert_cmpint(lf_combat_wear_armor_amount(0), ==, 0);
	g_assert_cmpint(lf_combat_wear_armor_amount(5), ==, 1);
	g_assert_cmpint(lf_combat_wear_armor_amount(24), ==, 4);

	/* the pieces: a sword in the player's hand, a cuirass on a foe's chest */
	lf_session_get_player_position(f->session, feet);
	feet[0] += 2.0f;
	foe = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	wearer = LF_ENTITY(foe);
	sword = lf_item_new(templates(f), LF_ITEM_GROUP_WEAPONS, 2, &error);
	g_assert_no_error(error);
	g_assert_nonnull(sword);
	lf_item_collection_add(lf_entity_get_items(player(f)), sword);
	cuirass = lf_item_new(templates(f), LF_ITEM_GROUP_ARMOR, 0, &error);
	g_assert_no_error(error);
	g_assert_nonnull(cuirass);
	lf_item_collection_add(lf_entity_get_items(wearer), cuirass);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(wearer), cuirass, NULL), !=, LF_EQUIP_SLOT_NONE);
	sword_before = lf_item_get_condition(sword);
	cuirass_before = lf_item_get_condition(cuirass);

	/* a blow of 24 on the chest: 2 off the sword, 4 off the cuirass */
	line = lf_combat_wear_blow(player(f), sword, wearer, 24, LF_BODY_PART_CHEST);
	g_assert_null(line);
	g_assert_cmpint(sword_before - lf_item_get_condition(sword), ==, 2);
	g_assert_cmpint(cuirass_before - lf_item_get_condition(cuirass), ==, 4);

	/* the helm is bare: nothing there to wear; fists wear no weapon */
	line = lf_combat_wear_blow(player(f), NULL, wearer, 24, LF_BODY_PART_HEAD);
	g_assert_null(line);
	g_assert_cmpint(sword_before - lf_item_get_condition(sword), ==, 2);
	g_assert_cmpint(cuirass_before - lf_item_get_condition(cuirass), ==, 4);
	/* no damage, no wear */
	line = lf_combat_wear_blow(player(f), sword, wearer, 0, LF_BODY_PART_CHEST);
	g_assert_null(line);
	g_assert_cmpint(sword_before - lf_item_get_condition(sword), ==, 2);

	/* the sword breaks: the player is told, and it leaves the pack */
	lf_item_set_condition(sword, 1);
	line = lf_combat_wear_blow(player(f), sword, wearer, 24, LF_BODY_PART_CHEST);
	g_assert_nonnull(line);
	g_assert_nonnull(strstr(line, "breaks"));
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(player(f)), sword));

	/* the player's own armour breaking is the line the player hears */
	{
		g_autoptr(LfItem) mail = NULL;

		mail = lf_item_new(templates(f), LF_ITEM_GROUP_ARMOR, 0, &error);
		g_assert_no_error(error);
		lf_item_collection_add(lf_entity_get_items(player(f)), mail);
		lf_equip_table_equip(lf_entity_get_equipment(player(f)), mail, NULL);
		lf_item_set_condition(mail, 1);
		g_free(line);
		line = lf_combat_wear_blow(wearer, NULL, player(f), 12, LF_BODY_PART_CHEST);
		g_assert_nonnull(line);
		g_assert_nonnull(strstr(line, "breaks"));
		g_assert_false(lf_item_collection_contains(lf_entity_get_items(player(f)), mail));
	}
}

static void
test_foe_arrows(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEnemy *foe;
	gfloat feet[3];
	gfloat wall[3];
	guint i;

	(void)data;
	lf_session_get_player_position(f->session, feet);
	feet[0] += 3.0f;
	foe = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	memcpy(wall, feet, sizeof(wall));
	wall[1] += 1.0f;

	/* classic: the arrow goes into the body and nothing is drawn */
	g_assert_cmpuint(lf_combat_feel_get_foe_arrow_count(f->feel), ==, 0);
	g_assert_true(lf_combat_feel_land_arrow(f->feel, LF_ENTITY(foe), wall));
	g_assert_cmpuint(lf_combat_feel_get_foe_arrow_count(f->feel), ==, 1);

	/* four at most in one foe */
	for (i = 0; i < 10; i++)
		lf_combat_feel_land_arrow(f->feel, LF_ENTITY(foe), wall);
	g_assert_cmpuint(lf_combat_feel_get_foe_arrow_count(f->feel), ==, 4);

	/* a missed arrow is no arrow in a foe */
	g_object_set(f->world.config, "arrows-recovery", TRUE, "arrows-miss-recovery", 100, NULL);
	lf_combat_feel_land_arrow(f->feel, NULL, wall);
	g_assert_cmpuint(lf_combat_feel_get_foe_arrow_count(f->feel), ==, 4);

	/* a new game starts clean (the foes are gone) */
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_NEW_GAME);
		lf_hook_bus_emit(f->world.hooks, event);
	}
	g_assert_cmpuint(lf_combat_feel_get_foe_arrow_count(f->feel), ==, 0);
}

static void
test_wallet_bank(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBank *bank;

	(void)data;
	bank = lf_economy_get_bank(lf_session_get_economy(f->session));
	lf_entity_set_gold(player(f), 5000);
	g_assert_true(lf_bank_transact(bank, f->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 0, 4000, &error));
	g_assert_no_error(error);

	/* no wallet: everything comes out */
	g_assert_true(lf_bank_transact(bank, f->session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, 0, 1000, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 2000);

	/* a 2400 purse holding 2000: 400 more fit, 500 do not */
	g_object_set(f->world.config, "wallet-enabled", TRUE, "wallet-capacity", 2400, NULL);
	g_assert_false(lf_bank_transact(bank, f->session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, 0, 500, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "purse holds only 400"));
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 2000);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 3000);
	g_assert_true(lf_bank_transact(bank, f->session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, 0, 400, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 2400);
}

static void
test_stackable_bandages(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) one = NULL;
	g_autoptr(LfItem) two = NULL;

	(void)data;
	one = lf_item_new(templates(f), LF_ITEM_GROUP_USELESS_ITEMS2, 2, &error);
	g_assert_no_error(error);
	two = lf_item_new(templates(f), LF_ITEM_GROUP_USELESS_ITEMS2, 2, &error);
	g_assert_no_error(error);
	g_assert_nonnull(one);

	g_assert_false(lf_item_template_table_get_stackable_bandages(templates(f)));
	g_assert_false(lf_formulas_is_item_stackable(one));
	g_object_set(f->world.config, "supply-stackable-bandages", TRUE, NULL);
	g_assert_true(lf_item_template_table_get_stackable_bandages(templates(f)));
	g_assert_true(lf_formulas_is_item_stackable(one));
	g_assert_true(lf_item_is_stackable_with(one, two));
	lf_item_collection_add(lf_entity_get_items(player(f)), one);
	lf_item_collection_add(lf_entity_get_items(player(f)), two);
	g_assert_cmpint(lf_item_get_stack_count(lf_item_collection_get_item(lf_entity_get_items(player(f)),
	                lf_item_collection_get_count(lf_entity_get_items(player(f))) - 1)), >=, 1);
	g_object_set(f->world.config, "supply-stackable-bandages", FALSE, NULL);
	g_assert_false(lf_item_template_table_get_stackable_bandages(templates(f)));
	g_assert_false(lf_formulas_is_item_stackable(one));
}

/* =========================================================================
 * The healing supply and repair kits
 * ========================================================================= */

/* the session's healing recipe (the built-in table) */
static gint
healing_recipe(Fx *f)
{
	g_autoptr(GArray) keys = NULL;
	LfEffectRegistry *registry;
	guint i;

	registry = lf_effect_manager_get_registry(lf_entity_get_effects(player(f)));
	g_assert_nonnull(registry);
	keys = lf_effect_registry_get_recipe_keys(registry);
	for (i = 0; i < keys->len; i++) {
		const LfPotionRecipe *recipe;

		recipe = lf_effect_registry_get_recipe(registry, g_array_index(keys, gint, i));
		if (recipe != NULL && g_strcmp0(recipe->effect_key, LF_EFFECT_KEY_HEAL_HEALTH) == 0)
			return g_array_index(keys, gint, i);
	}
	g_assert_not_reached();
	return 0;
}

static void
test_healing(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) potion = NULL;
	LfItem *bandages;
	gboolean handled;
	gdouble duration;
	gint max_health;
	gint expected;
	gint before;

	(void)data;
	max_health = lf_entity_get_max_health(player(f));
	bandages = carry(f, lf_combat_feel_create_supply(f->feel, LF_SUPPLY_KIND_BANDAGE, 3));
	g_assert_cmpint(lf_combat_feel_supply_kind(f->feel, bandages), ==, LF_SUPPLY_KIND_BANDAGE);
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 2), ==, 3);

	/* --- off: the classic way (bandages are not usable) --- */
	g_assert_false(lf_combat_feel_item_is_usable(f->feel, bandages));
	g_assert_false(lf_player_actions_item_is_usable(f->session, bandages));
	g_assert_null(lf_combat_feel_use_item(f->feel, bandages, &handled, &error));
	g_assert_false(handled);
	g_assert_no_error(error);
	g_assert_null(lf_combat_feel_quick_heal(f->feel, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- on: a bandage heals, the cooldown starts --- */
	g_object_set(f->world.config, "supply-quick-heal", TRUE, "supply-cooldown", 20, "supply-bandage-heal", 15,
	             NULL);
	lf_entity_set_skill(player(f), LF_SKILL_MEDICAL, 30);
	g_assert_true(lf_player_actions_item_is_usable(f->session, bandages));
	/* full health: refused, nothing used */
	lf_entity_set_health(player(f), max_health);
	g_assert_null(lf_combat_feel_use_item(f->feel, bandages, &handled, &error));
	g_assert_true(handled);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 2), ==, 3);

	lf_entity_set_health(player(f), 1);
	expected = MIN(1 + lf_combat_feel_bandage_heal(max_health, 15, 30), max_health);
	g_assert_cmpstr(lf_player_actions_use_item(f->session, bandages, &error), ==, "bandage");
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, expected);
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 2), ==, 2);
	g_assert_cmpfloat(lf_combat_feel_get_cooldown(f->feel, &duration), ==, 20.0);
	g_assert_cmpfloat(duration, ==, 20.0);
	g_assert_cmpfloat(lf_combat_feel_get_item_cooldown(f->feel, bandages, NULL), ==, 20.0);

	/* --- the cooldown refuses the next one, then runs out --- */
	before = lf_entity_get_health(player(f));
	g_assert_null(lf_combat_feel_quick_heal(f->feel, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_player_actions_use_item(f->session, bandages, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, before);
	{
		g_autoptr(GVariant) saved = NULL;
		g_autoptr(GVariant) state = NULL;
		GVariantDict dict;

		/* a shorter clock for the test: one second left */
		saved = g_variant_ref_sink(lf_combat_feel_save_state(f->feel));
		g_variant_dict_init(&dict, saved);
		g_variant_dict_insert(&dict, "cooldown", "d", 1.0);
		state = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_true(lf_combat_feel_restore_state(f->feel, state, &error));
		g_assert_no_error(error);
	}
	step_seconds(f, 1.5);
	g_assert_cmpfloat(lf_combat_feel_get_cooldown(f->feel, NULL), ==, 0.0);

	/* --- quick-heal: a healing potion before the bandages --- */
	potion = lf_potion_create_item(lf_effect_manager_get_registry(lf_entity_get_effects(player(f))),
	                               templates(f), healing_recipe(f), 2, &error);
	g_assert_no_error(error);
	g_assert_nonnull(potion);
	g_assert_cmpint(lf_combat_feel_supply_kind(f->feel, potion), ==, LF_SUPPLY_KIND_HEALING_POTION);
	carry(f, g_object_ref(potion));
	lf_entity_set_health(player(f), 1);
	g_assert_cmpstr(lf_combat_feel_quick_heal(f->feel, &error), ==, "drink");
	g_assert_no_error(error);
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS1, lf_item_get_group_index(potion)), ==, 1);
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 2), ==, 2);
	g_assert_cmpfloat(lf_combat_feel_get_item_cooldown(f->feel, potion, NULL), >, 0.0);

	/* --- nothing left to heal with --- */
	lf_combat_feel_reset(f->feel);
	lf_item_collection_remove(lf_entity_get_items(player(f)), potion);
	lf_item_collection_remove(lf_entity_get_items(player(f)), bandages);
	lf_entity_set_health(player(f), 1);
	g_assert_null(lf_combat_feel_quick_heal(f->feel, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* an item-used handler that takes the use (as Roleplay & Realism's
 * bandage does) and counts it */
static gboolean
take_use(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(*(gint *)user_data)++;
	return TRUE;
}

/*
 * test_one_item_path:
 * M11 integration (U11.6): a bandage takes one path.  A mod's item-used
 * handler that consumes the use wins over the healing supply in the
 * player actions, the inventory window's order and the quick heal; the
 * supply does not heal on top of it, and the quick heal still starts the
 * shared cooldown.  Without the handler the supply heals as before.
 */
static void
test_one_item_path(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfItem *bandages;
	LfHookBus *hooks;
	gint taken;
	gint max_health;

	(void)data;
	taken = 0;
	hooks = lf_session_get_hooks(f->session);
	max_health = lf_entity_get_max_health(player(f));
	bandages = carry(f, lf_combat_feel_create_supply(f->feel, LF_SUPPLY_KIND_BANDAGE, 3));
	g_object_set(f->world.config, "supply-quick-heal", TRUE, "supply-cooldown", 20, NULL);
	lf_hook_bus_connect_full(hooks, LF_HOOK_ITEM_USED, "test", take_use, &taken, NULL, 0);

	/* the player actions: the mod's use, no supply heal, no cooldown */
	lf_entity_set_health(player(f), 1);
	g_assert_cmpstr(lf_player_actions_use_item(f->session, bandages, &error), ==, "mod");
	g_assert_no_error(error);
	g_assert_cmpint(taken, ==, 1);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, 1);
	g_assert_cmpfloat(lf_combat_feel_get_cooldown(f->feel, NULL), ==, 0.0);

	/* the quick heal: the mod's use too, under the shared cooldown */
	g_assert_cmpstr(lf_combat_feel_quick_heal(f->feel, &error), ==, "mod");
	g_assert_no_error(error);
	g_assert_cmpint(taken, ==, 2);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, 1);
	g_assert_cmpfloat(lf_combat_feel_get_cooldown(f->feel, NULL), ==, 20.0);
	g_assert_null(lf_combat_feel_quick_heal(f->feel, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(taken, ==, 2);

	/* without the mod the supply heals again */
	lf_hook_bus_disconnect_owner(hooks, "test");
	lf_combat_feel_reset(f->feel);
	g_assert_cmpstr(lf_player_actions_use_item(f->session, bandages, &error), ==, "bandage");
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_health(player(f)), >, 1);
	g_assert_cmpint(lf_entity_get_health(player(f)), <=, max_health);
	g_assert_cmpint(taken, ==, 2);
}

static void
test_repair(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	LfEquipTable *equipment;
	LfItem *kits;
	LfItem *dagger;
	LfItem *staff;
	gboolean handled;
	gint max_condition;

	(void)data;
	equipment = lf_entity_get_equipment(player(f));
	lf_equip_table_clear(equipment);
	dagger = carry(f, make_weapon(f, TEMPLATE_DAGGER));
	g_assert_cmpint(lf_equip_table_equip(equipment, dagger, NULL), !=, LF_EQUIP_SLOT_NONE);
	max_condition = lf_item_get_max_condition(dagger);
	g_assert_cmpint(max_condition, >=, 8);
	kits = carry(f, lf_combat_feel_create_supply(f->feel, LF_SUPPLY_KIND_REPAIR_KIT, 2));
	name = lf_item_get_name(kits);
	g_assert_cmpstr(name, ==, "Repair kit");
	g_assert_cmpint(lf_combat_feel_supply_kind(f->feel, kits), ==, LF_SUPPLY_KIND_REPAIR_KIT);

	/* --- off: not handled --- */
	lf_item_set_condition(dagger, 1);
	g_assert_null(lf_combat_feel_use_item(f->feel, kits, &handled, &error));
	g_assert_false(handled);
	g_assert_cmpint(lf_combat_feel_repair(f->feel, kits, NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- a kit mends a quarter of the maximum, on the most worn piece --- */
	g_object_set(f->world.config, "supply-repair-kits", TRUE, "supply-repair-amount", 25, NULL);
	g_assert_true(lf_player_actions_item_is_usable(f->session, kits));
	g_assert_cmpstr(lf_player_actions_use_item(f->session, kits, &error), ==, "repair");
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_condition(dagger), ==, 1 + lf_combat_feel_repair_amount(max_condition, 25));
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 3), ==, 1);

	/* --- never past the maximum --- */
	lf_item_set_condition(dagger, max_condition - 1);
	g_assert_cmpint(lf_combat_feel_repair(f->feel, kits, dagger, &error), ==, 1);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_condition(dagger), ==, max_condition);
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 3), ==, 0);

	/* --- nothing to mend, and a staff is not a kit --- */
	kits = carry(f, lf_combat_feel_create_supply(f->feel, LF_SUPPLY_KIND_REPAIR_KIT, 1));
	g_assert_cmpint(lf_combat_feel_repair(f->feel, kits, NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	staff = carry(f, make_weapon(f, TEMPLATE_STAFF));
	g_assert_cmpint(lf_combat_feel_repair(f->feel, staff, dagger, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 3), ==, 1);
}

/* =========================================================================
 * Hands: the off hand, the readied hands
 * ========================================================================= */

static void
test_off_hand(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfWeaponView) view = NULL;
	LfEquipTable *equipment;
	LfMelee *melee;
	LfItem *right;
	LfItem *left;
	LfItem *off;
	gboolean off_left;

	(void)data;
	melee = lf_session_get_melee(f->session);
	g_assert_nonnull(melee);
	equipment = lf_entity_get_equipment(player(f));
	lf_equip_table_clear(equipment);
	right = carry(f, make_weapon(f, TEMPLATE_DAGGER));
	left = carry(f, make_weapon(f, TEMPLATE_DAGGER));
	g_assert_cmpint(lf_equip_table_equip(equipment, right, NULL), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_cmpint(lf_equip_table_equip(equipment, left, NULL), ==, LF_EQUIP_SLOT_LEFT_HAND);

	/* --- right-handed: no off hand --- */
	g_object_set(f->world.config, "controls-handedness", LF_HANDEDNESS_RIGHT, NULL);
	g_assert_null(lf_melee_get_off_hand(melee, &off_left));

	/* --- dual-wield: the hand that does not swing next --- */
	g_object_set(f->world.config, "controls-handedness", LF_HANDEDNESS_DUAL_WIELD, NULL);
	off = lf_melee_get_off_hand(melee, &off_left);
	g_assert_nonnull(off);
	g_assert_true(off != lf_melee_get_weapon(melee));
	g_assert_true(off == (lf_melee_is_left_hand(melee) ? right : left));
	g_assert_cmpint(off_left, ==, !lf_melee_is_left_hand(melee));

	/* --- the weapon view draws it only with combat.both-hands --- */
	view = lf_weapon_view_new(f->world.config, lf_session_get_assets(f->session));
	lf_weapon_view_update(view, melee, 0.016f, FALSE);
	g_assert_false(lf_weapon_view_is_off_hand_shown(view));
	g_object_set(f->world.config, "combat-both-hands", TRUE, NULL);
	lf_weapon_view_update(view, melee, 0.016f, FALSE);
	g_assert_true(lf_weapon_view_is_off_hand_shown(view));

	/* --- one weapon only: none --- */
	lf_equip_table_unequip(equipment, left);
	g_assert_null(lf_melee_get_off_hand(melee, NULL));
	lf_weapon_view_update(view, melee, 0.016f, FALSE);
	g_assert_false(lf_weapon_view_is_off_hand_shown(view));
}

static void
test_readied(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectSettings settings;
	LfEffectManager *effects;
	LfSpellCast *cast;
	LfEffectElement element;

	(void)data;
	cast = lf_session_get_spell_cast(f->session);
	g_assert_nonnull(cast);
	effects = lf_entity_get_effects(player(f));
	g_assert_false(lf_spell_cast_get_readied_element(cast, &element));

	lf_effect_settings_init_default(&settings);
	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER, LF_EFFECT_ELEMENT_FIRE);
	lf_effect_bundle_settings_set_name(spell, "Kindle");
	lf_effect_bundle_settings_add_effect(spell, LF_EFFECT_KEY_HEAL_HEALTH, &settings);
	g_assert_true(lf_effect_manager_set_ready_spell(effects, spell, TRUE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_spell_cast_get_readied_element(cast, &element));
	g_assert_cmpint(element, ==, LF_EFFECT_ELEMENT_FIRE);

	/* the dead hold nothing up; nor does an aborted spell */
	lf_entity_die(player(f), NULL);
	g_assert_false(lf_spell_cast_get_readied_element(cast, NULL));
	g_object_set(f->world.config, "death-mode", LF_DEATH_MODE_RESPAWN, NULL);
	g_assert_true(lf_combat_feel_respawn(f->feel, &error));
	g_assert_true(lf_spell_cast_get_readied_element(cast, NULL));
	lf_effect_manager_abort_ready_spell(effects);
	g_assert_false(lf_spell_cast_get_readied_element(cast, NULL));
}

/* =========================================================================
 * Hits: the flash and the sprays
 * ========================================================================= */

static guint
all_sprays(Fx *f)
{
	return lf_combat_feel_get_spray_particles(f->feel, LF_IMPACT_KIND_BLOOD) +
	       lf_combat_feel_get_spray_particles(f->feel, LF_IMPACT_KIND_DUST) +
	       lf_combat_feel_get_spray_particles(f->feel, LF_IMPACT_KIND_SPARKS);
}

static void
on_impact(
	LfCombatFeel *feel,
	gint          kind,
	gpointer      point,
	gpointer      direction,
	gpointer      user_data
){
	(void)feel;
	(void)point;
	(void)direction;
	*(gint *)user_data = kind;
}

static void
test_hits(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMobileBillboard *billboard;
	const LfMobileEnemy *definition;
	LfEnemy *enemy;
	gfloat feet[3];
	gfloat rgb[3];
	gint kind;
	guint i;

	(void)data;
	lf_session_get_player_position(f->session, feet);
	feet[0] += 6.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	billboard = lf_enemy_get_billboard(enemy);
	g_assert_nonnull(billboard);
	definition = lf_enemy_get_definition(enemy);
	g_assert_nonnull(definition);
	lf_entity_set_max_health(LF_ENTITY(enemy), 500);
	lf_entity_set_health(LF_ENTITY(enemy), 500);

	/* --- off: a hit shows nothing --- */
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(enemy), 5, LF_DAMAGE_SOURCE_MELEE, player(f)), ==, 5);
	g_assert_cmpfloat(lf_mobile_billboard_get_flash(billboard, NULL), ==, 0.0f);
	g_assert_cmpuint(all_sprays(f), ==, 0);

	/* --- on: the flash and the spray of its blood --- */
	g_object_set(f->world.config, "combat-hit-flash", TRUE, "combat-impact-sprays", TRUE, NULL);
	kind = -1;
	g_signal_connect(f->feel, "impact", G_CALLBACK(on_impact), &kind);
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(enemy), 5, LF_DAMAGE_SOURCE_MELEE, player(f)), ==, 5);
	g_assert_cmpfloat(lf_mobile_billboard_get_flash(billboard, rgb), ==, LF_COMBAT_FEEL_FLASH_SECONDS);
	g_assert_cmpfloat(rgb[0], ==, 1.0f);
	g_assert_cmpint(kind, ==, (gint)lf_combat_feel_impact_for_blood(definition->blood_index));
	g_assert_cmpuint(lf_combat_feel_get_spray_particles(f->feel, (LfImpactKind)kind), >, 0);

	/* --- the flash fades, the particles fall and die --- */
	for (i = 0; i < 90; i++)
		lf_session_step(f->session, 0.0166);
	g_assert_cmpfloat(lf_mobile_billboard_get_flash(billboard, NULL), ==, 0.0f);
	g_assert_cmpuint(all_sprays(f), ==, 0);

	/* --- no damage, no show; the other kinds burst on request --- */
	lf_combat_feel_hit(f->feel, LF_ENTITY(enemy), 0);
	g_assert_cmpuint(all_sprays(f), ==, 0);
	lf_combat_feel_hit(f->feel, player(f), 9);
	g_assert_cmpuint(all_sprays(f), ==, 0);
	lf_combat_feel_spray(f->feel, LF_IMPACT_KIND_SPARKS, feet);
	g_assert_cmpint(kind, ==, LF_IMPACT_KIND_SPARKS);
	g_assert_cmpuint(lf_combat_feel_get_spray_particles(f->feel, LF_IMPACT_KIND_SPARKS), >, 0);
	lf_combat_feel_spray(f->feel, LF_IMPACT_KIND_DUST, feet);
	g_assert_cmpuint(lf_combat_feel_get_spray_particles(f->feel, LF_IMPACT_KIND_DUST), >, 0);
}

/* =========================================================================
 * Save
 * ========================================================================= */

static void
test_save_state(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	LfRespawnPoint point;
	LfRespawnPoint back;
	gint attributes;
	guint i;
	static const gchar * const broken[] = {
		"{'debuff-seconds': <1.0>}",
		"{'respawn': <{'kind': <'castle'>, 'map-x': <1>, 'map-y': <1>, 'block-x': <0>, 'block-y': <0>, "
		"'record': <0>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>, 'yaw': <0.0>}>, 'debuff-seconds': <0.0>, "
		"'debuff-attributes': <0>, 'cooldown': <0.0>, 'cooldown-duration': <0.0>}",
		"{'respawn': <{'kind': <'town'>, 'map-x': <1>}>, 'debuff-seconds': <0.0>, "
		"'debuff-attributes': <0>, 'cooldown': <0.0>, 'cooldown-duration': <0.0>}",
		"{'respawn': <{'kind': <'town'>, 'map-x': <1200>, 'map-y': <1>, 'block-x': <0>, 'block-y': <0>, "
		"'record': <0>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>, 'yaw': <0.0>}>, 'debuff-seconds': <0.0>, "
		"'debuff-attributes': <0>, 'cooldown': <0.0>, 'cooldown-duration': <0.0>}",
		"{'respawn': <{'kind': <'town'>, 'map-x': <1>, 'map-y': <1>, 'block-x': <0>, 'block-y': <0>, "
		"'record': <0>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>, 'yaw': <0.0>}>, 'debuff-seconds': <-5.0>, "
		"'debuff-attributes': <0>, 'cooldown': <0.0>, 'cooldown-duration': <0.0>}"
	};

	(void)data;
	memset(&point, 0, sizeof(point));
	point.kind = LF_RESPAWN_KIND_TEMPLE;
	point.map_x = 100;
	point.map_y = 200;
	point.block_x = 1;
	point.block_y = 2;
	point.record = 3;
	point.feet[0] = 1.5f;
	point.feet[1] = -2.0f;
	point.feet[2] = 7.25f;
	point.yaw = 90.0f;
	lf_combat_feel_set_respawn_point(f->feel, &point);
	state = g_variant_ref_sink(lf_combat_feel_save_state(f->feel));

	/* --- a round trip through the state --- */
	lf_combat_feel_reset(f->feel);
	g_assert_false(lf_combat_feel_get_respawn_point(f->feel, &back));
	g_assert_true(lf_combat_feel_restore_state(f->feel, state, &error));
	g_assert_no_error(error);
	g_assert_true(lf_combat_feel_get_respawn_point(f->feel, &back));
	g_assert_cmpint(back.kind, ==, LF_RESPAWN_KIND_TEMPLE);
	g_assert_cmpint(back.map_x, ==, 100);
	g_assert_cmpint(back.block_y, ==, 2);
	g_assert_cmpint(back.record, ==, 3);
	g_assert_cmpfloat(back.feet[2], ==, 7.25f);
	g_assert_cmpfloat(back.yaw, ==, 90.0f);

	/* --- broken states change nothing --- */
	for (i = 0; i < G_N_ELEMENTS(broken); i++) {
		g_autoptr(GVariant) bad = NULL;

		bad = g_variant_parse(G_VARIANT_TYPE_VARDICT, broken[i], NULL, NULL, &error);   /* non-floating, full */
		g_assert_no_error(error);
		g_assert_false(lf_combat_feel_restore_state(f->feel, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_true(lf_combat_feel_get_respawn_point(f->feel, &back));
		g_assert_cmpint(back.kind, ==, LF_RESPAWN_KIND_TEMPLE);
	}
	{
		g_autoptr(GVariant) scalar = NULL;

		scalar = g_variant_ref_sink(g_variant_new_int32(3));
		g_assert_false(lf_combat_feel_restore_state(f->feel, scalar, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* --- a save game keeps the point and the penalty --- */
	{
		LfSaveGame *save;

		g_object_set(f->world.config, "death-mode", LF_DEATH_MODE_RESPAWN, NULL);
		lf_entity_die(player(f), NULL);
		lf_combat_feel_set_respawn_point(f->feel, NULL);
		g_assert_true(lf_combat_feel_respawn(f->feel, &error));
		g_assert_no_error(error);
		lf_combat_feel_set_respawn_point(f->feel, &point);
		save = lf_session_get_save_game(f->session);
		g_assert_true(lf_save_game_save(save, "combat", LF_SAVE_KIND_MANUAL, "Respawned", &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_save_game_get_section_version(save, LF_COMBAT_FEEL_SAVE_SECTION), ==, 1);
		lf_combat_feel_reset(f->feel);
		g_assert_true(lf_save_game_load(save, "combat", &error));
		g_assert_no_error(error);
		g_assert_true(lf_combat_feel_get_respawn_point(f->feel, &back));
		g_assert_cmpint(back.kind, ==, LF_RESPAWN_KIND_TEMPLE);
		g_assert_cmpint(back.record, ==, 3);
		g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(f->feel, &attributes), >, 299.0);
		g_assert_cmpint(attributes, ==, 10);
		/* the penalty is merged again after the load, once (the live
		 * modifiers are summed on the next tick) */
		lf_session_step(f->session, 0.02);
		g_assert_cmpint(lf_effect_manager_get_stat_mod(lf_entity_get_effects(player(f)),
		                                               LF_ATTRIBUTE_AGILITY), ==, -10);
	}
}

/* =========================================================================
 * lf.combat from Lua
 * ========================================================================= */

static void
test_script(
	Fx            *f,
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
		"assert(lf.combat.death_mode() == 'classic')\n"
		"assert(lf.combat.respawn_kind() == 'dungeon')\n"
		"assert(lf.combat.respawn_map() == '101,200')\n"
		"assert(lf.combat.respawn() == false)\n"
		"assert(lf.combat.debuff() == 0)\n"
		"assert(lf.combat.gold_loss(1000, 10) == 100)\n"
		"assert(lf.combat.wallet_capacity() == -1)\n"
		"assert(lf.combat.wallet_room() == -1)\n"
		"assert(lf.combat.fletch() == 0)\n"
		"assert(lf.combat.stuck_arrows() == 0)\n"
		"assert(lf.combat.stick_arrow(1, 2, 3))\n"
		"assert(lf.combat.stick_arrow(1.2, 2, 3))\n"
		"assert(lf.combat.stuck_arrows() == 2)\n"
		"assert(lf.combat.sprays() == 0)\n"
		"lf.combat.spray('sparks', 0, 1, 0)\n"
		"assert(lf.combat.sprays() > 0)\n"
		"assert(not pcall(lf.combat.spray, 'ink', 0, 1, 0))\n"
		"assert(lf.combat.off_hand() == nil)\n"
		"assert(lf.combat.readied() == false)\n"
		"assert(lf.combat.quick_heal() == nil)\n"
		"assert(lf.combat.cooldown() == 0)\n"
		"assert(lf.combat.give_supply('repair-kit', 2))\n"
		"assert(lf.combat.give_supply('bandage', 1))\n"
		"assert(not pcall(lf.combat.give_supply, 'ale', 1))\n"
		"assert(lf.combat.repair() == 0)\n"
		"assert(not pcall(lf.combat.hit, '424242', 3))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "combat.lua", NULL);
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
	/* the supplies reached the inventory */
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 3), ==, 2);
	g_assert_cmpint(count_carried(f, LF_ITEM_GROUP_USELESS_ITEMS2, 2), ==, 1);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/combat-feel/rules", test_rules);

#define ADD(path, func) g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)
	ADD("/combat-feel/respawn/dungeon", test_respawn_dungeon);
	ADD("/combat-feel/respawn/town", test_respawn_town);
	ADD("/combat-feel/arrows", test_arrows);
	ADD("/combat-feel/fletching", test_fletching);
	ADD("/combat-feel/wallet", test_wallet);
	ADD("/combat-feel/wear", test_wear);
	ADD("/combat-feel/foe-arrows", test_foe_arrows);
	ADD("/combat-feel/wallet-bank", test_wallet_bank);
	ADD("/combat-feel/stackable-bandages", test_stackable_bandages);
	ADD("/combat-feel/healing", test_healing);
	ADD("/combat-feel/one-item-path", test_one_item_path);
	ADD("/combat-feel/repair", test_repair);
	ADD("/combat-feel/off-hand", test_off_hand);
	ADD("/combat-feel/readied", test_readied);
	ADD("/combat-feel/hits", test_hits);
	ADD("/combat-feel/save", test_save_state);
	ADD("/combat-feel/script", test_script);
#undef ADD

	return g_test_run();
}
