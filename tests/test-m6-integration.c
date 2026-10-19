/*
 * test-m6-integration.c - the M6 systems wired together (M6 integration)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  What the units left to integration, on the synthetic world
 * of lf-test-session with building interiors (lf_tl_make_spaces_world():
 * record 1 of every block is a tavern) and the society fixture's
 * factions (lf_tm6_add_society_data(): the fighters 41 who may rest in
 * their halls, the Knights of Tests 368):
 *
 * - the faction table's politics become rumours (DFU AddNonQuestRumor);
 * - a talker of the building a "work" answer named offers the work
 *   (lf_talk_manager_take_work());
 * - resting inside a town's building needs a room, a house or a hall;
 * - knights rent rooms for free and sail and sleep at inns for free on
 *   the travel plan; guild fast travel shortens trips;
 * - a melee swing strikes a walking townsperson: murder or assault.
 */

#include <librefall.h>
#include "talk/lf-talk-private.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#include <math.h>
#include <string.h>

#define KNIGHTS   (368)
#define FIGHTERS  (41)
#define TAVERN    (1)

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	gchar     *dfu;
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_td_rm_rf(f->world.arena2);
	g_clear_pointer(&f->world.arena2, g_free);
	f->world.arena2 = lf_tl_make_spaces_world(f->world.root);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_m6_data(f->world.arena2);
	lf_tm6_add_society_data(f->world.arena2);
	g_clear_object(&f->world.vfs);
	f->world.vfs = lf_vfs_new(f->world.arena2);
	f->dfu = g_build_filename(f->world.root, "dfu", NULL);
	lf_tm6_write_quest_pack(f->dfu);
	g_object_set(f->world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y,
	             "start-in-dungeon", FALSE, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0,
	             "world-weather", FALSE, "quests-source", "dfu", "quests-dfu-path", f->dfu, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(f->session, 2, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_EXTERIOR);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	g_clear_pointer(&f->dfu, g_free);
	lf_ts_world_teardown(&f->world);
}

/* the town the game starts in */
static LfLocation *
town(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;
	LfLocation *location;
	guint r;
	guint l;

	maps = lf_world_get_maps(lf_session_get_world(f->session));
	g_assert_true(lf_maps_file_find_location(maps, NULL, LF_TS_TOWN_NAME, &r, &l, &error));
	location = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	return location;
}

/* the player's guild memberships as a save would hold them */
static void
set_memberships(
	Fx         *f,
	const gint *factions,
	const gint *ranks,
	guint       count
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	GVariantBuilder members;
	guint i;

	g_variant_builder_init(&members, G_VARIANT_TYPE("a(iix)"));
	for (i = 0; i < count; i++)
		g_variant_builder_add(&members, "(iix)", factions[i], ranks[i], (gint64)0);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_GUILD_MANAGER_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "memberships", g_variant_builder_end(&members));
	state = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_true(lf_guild_manager_restore_state(lf_session_get_guilds(f->session), state, &error));
	g_assert_no_error(error);
}

/* ------------------------------------------------------------------ */
/* politics become news                                                 */

static void
test_politics(
	Fx            *f,
	gconstpointer  data
){
	LfRumorMill *mill;
	LfFactionTable *factions;
	guint before;

	(void)data;
	factions = lf_session_get_factions(f->session);
	mill = lf_talk_manager_get_rumor_mill(lf_session_get_talk(f->session));
	lf_rumor_mill_clear(mill);
	before = lf_rumor_mill_peek(mill)->len;

	/* a record the data lacks makes no rumour */
	g_signal_emit_by_name(factions, "politics", "no-such-event", FIGHTERS, 40);
	g_assert_cmpuint(lf_rumor_mill_peek(mill)->len, ==, before);

	/* every politics event whose record the TEXT.RSC has is told */
	g_signal_emit_by_name(factions, "politics", "alliance-started", FIGHTERS, 40);
	g_signal_emit_by_name(factions, "politics", "rivalry-started", FIGHTERS, 42);
	g_signal_emit_by_name(factions, "politics", "alliance-ended", FIGHTERS, 40);
	g_signal_emit_by_name(factions, "politics", "rivalry-ended", FIGHTERS, 42);
	g_signal_emit_by_name(factions, "politics", "new-ruler", FIGHTERS, 0);
	g_test_message("rumours after politics: %u", lf_rumor_mill_peek(mill)->len);
	{
		LfMacros *macros;
		guint expected;
		gint ids[] = { 1400, 1401, 1402, 1403, 1480 };
		guint i;

		macros = lf_session_get_macros(f->session);
		expected = before;
		for (i = 0; i < G_N_ELEMENTS(ids); i++) {
			g_autofree gchar *text = NULL;

			text = lf_macros_get_record_text(macros, (guint)ids[i]);
			if (text != NULL)
				expected++;
		}
		g_assert_cmpuint(lf_rumor_mill_peek(mill)->len, ==, expected);
		/* the society fixture has every record: five spoken rumours */
		g_assert_cmpuint(expected, ==, before + 5);
	}
}

/* ------------------------------------------------------------------ */
/* the work questor's building                                         */

static void
test_work(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNpc) asker = NULL;
	g_autoptr(LfNpc) talker = NULL;
	g_autoptr(LfNpc) elsewhere = NULL;
	g_autoptr(LfNpc) shopkeeper = NULL;
	g_autoptr(GPtrArray) topics = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *answer = NULL;
	LfTalkManager *talk;
	LfNpc *questor;
	gint key;

	(void)data;
	talk = lf_session_get_talk(f->session);
	asker = lf_npc_new(LF_NPC_KIND_MOBILE, 9001);
	lf_npc_set_name(asker, "Asker Fixture");
	talker = lf_npc_new(LF_NPC_KIND_STATIC, 9002);
	lf_npc_set_service(talker, LF_NPC_SERVICE_TALK);

	/* no work told: nobody offers any */
	lf_npc_set_building_key(talker, lf_building_directory_make_key(0, 0, TAVERN));
	g_assert_false(lf_talk_manager_take_work(talk, talker));

	/* "any work?" asked of a townsperson who likes the player */
	lf_faction_table_change_reputation(lf_session_get_factions(f->session), 600, 60, FALSE, "test");
	g_assert_true(lf_talk_manager_begin(talk, asker, &error));
	g_assert_no_error(error);
	topics = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_WORK);
	g_assert_cmpuint(topics->len, ==, 1);
	answer = lf_talk_manager_ask(talk, g_ptr_array_index(topics, 0), LF_TALK_TONE_POLITE, &error);
	g_assert_no_error(error);
	g_test_message("work: %s", answer);
	lf_talk_manager_end(talk);
	/* the people of the docks are merchants: a social quest's questor */
	questor = lf_talk_manager_get_work_questor(talk);
	g_assert_nonnull(questor);
	g_assert_nonnull(lf_talk_manager_get_work_quest(talk));
	key = lf_npc_get_building_key(questor);
	g_assert_cmpint(key, !=, LF_BUILDING_KEY_NONE);

	/* people elsewhere, or with another service, are not the questor */
	elsewhere = lf_npc_new(LF_NPC_KIND_STATIC, 9003);
	lf_npc_set_service(elsewhere, LF_NPC_SERVICE_TALK);
	lf_npc_set_building_key(elsewhere, key + 1);
	g_assert_false(lf_talk_manager_take_work(talk, elsewhere));
	shopkeeper = lf_npc_new(LF_NPC_KIND_STATIC, 9004);
	lf_npc_set_service(shopkeeper, LF_NPC_SERVICE_MERCHANT);
	lf_npc_set_building_key(shopkeeper, key);
	g_assert_false(lf_talk_manager_take_work(talk, shopkeeper));
	g_assert_false(lf_talk_manager_take_work(talk, asker));

	/* the talker of that building takes it, once */
	lf_npc_set_building_key(talker, key);
	g_assert_true(lf_talk_manager_take_work(talk, talker));
	g_assert_null(lf_talk_manager_get_work_questor(talk));
	g_assert_false(lf_talk_manager_take_work(talk, talker));
}

/* ------------------------------------------------------------------ */
/* resting inside a building                                           */

static void
test_rest_inside(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfEconomy *economy;
	LfRest *rest;
	LfWorld *world;
	gint key;
	const gint fighters[] = { FIGHTERS };
	const gint rank0[] = { 0 };

	(void)data;
	world = lf_session_get_world(f->session);
	rest = lf_session_get_rest(f->session);
	economy = lf_session_get_economy(f->session);
	location = town(f);
	g_assert_true(lf_world_enter_building(world, location, 0, 0, TAVERN, -1, &error));
	g_assert_no_error(error);
	key = lf_building_directory_make_key(0, 0, TAVERN);
	g_assert_cmpint(lf_economy_lookup_building(economy, key)->building_type, ==, LF_BUILDING_TYPE_TAVERN);

	/* no room: refused; loitering is always allowed */
	g_assert_false(lf_rest_start(rest, f->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "rented"));
	g_clear_error(&error);
	g_assert_true(lf_rest_start(rest, f->session, LF_REST_MODE_LOITER, 1, &error));
	g_assert_no_error(error);
	lf_rest_cancel(rest);

	/* a fighter's hall lets members rest, but a tavern is never a hall */
	set_memberships(f, fighters, rank0, 1);
	g_assert_false(lf_rest_start(rest, f->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_clear_error(&error);

	/* a rented room: the rest starts */
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(f->session)), 1000);
	g_assert_true(lf_economy_rent_room(economy, key, 1, &error));
	g_assert_no_error(error);
	g_assert_true(lf_rest_start(rest, f->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_assert_no_error(error);
	lf_rest_cancel(rest);
}

/* ------------------------------------------------------------------ */
/* knights and travel                                                  */

static void
test_knights(
	Fx            *f,
	gconstpointer  data
){
	LfTravelOptions options;
	LfTravelPlan plan;
	LfTravelPlan faster;
	g_autoptr(GError) error = NULL;
	LfTravel *travel;
	LfEconomy *economy;
	gint key;
	gint price;
	const gint knights[] = { KNIGHTS };
	const gint rank9[] = { 9 };
	const gint rank0[] = { 0 };

	(void)data;
	travel = lf_session_get_travel(f->session);
	economy = lf_session_get_economy(f->session);
	key = lf_building_directory_make_key(0, 0, TAVERN);

	/* nobody: inns and ships are paid */
	lf_travel_options_init(&options);
	lf_travel_fill_player_options(travel, f->session, &options);
	g_assert_false(options.has_ship);
	g_assert_false(options.free_tavern_rooms);
	price = lf_economy_get_room_price(economy, key, 3);
	g_assert_cmpint(price, >, 0);
	options.sleep_inn = TRUE;
	g_assert_true(lf_travel_plan(travel, f->session, LF_TS_TOWN_X + 40, LF_TS_TOWN_Y, &options, &plan, &error));
	g_assert_no_error(error);
	g_assert_cmpint(plan.pieces_cost, >, 0);

	/* a novice knight in the order's own region: free inns, paid ships */
	set_memberships(f, knights, rank0, 1);
	lf_travel_options_init(&options);
	lf_travel_fill_player_options(travel, f->session, &options);
	g_assert_false(options.has_ship);
	g_assert_true(options.free_tavern_rooms);

	/* a high knight: free inns and ships, free rooms */
	set_memberships(f, knights, rank9, 1);
	lf_travel_options_init(&options);
	lf_travel_fill_player_options(travel, f->session, &options);
	g_assert_true(options.has_ship);
	g_assert_true(options.free_tavern_rooms);
	g_assert_cmpint(lf_economy_get_room_price(economy, key, 3), ==, 0);
	options.sleep_inn = TRUE;
	g_assert_true(lf_travel_plan(travel, f->session, LF_TS_TOWN_X + 40, LF_TS_TOWN_Y, &options, &faster, &error));
	g_assert_no_error(error);
	g_assert_cmpint(faster.pieces_cost, ==, 0);
	/* knights travel no faster than anyone (no fast-travel benefit) */
	g_assert_cmpint(faster.minutes, ==, plan.minutes);

	/* G1 (U17.1): the realm reads the same benefits from a realm character's
	 * guilds (G4's section: guild, rank, title) through the server's session */
	{
		g_autoptr(LfServerSessionSource) source = NULL;
		g_autoptr(GVariant) high = NULL;
		g_autoptr(GVariant) novice = NULL;
		g_autoptr(GVariant) strange = NULL;
		const gchar *name;

		source = lf_server_session_source_new(f->session);
		name = lf_faction_table_get_name(lf_session_get_factions(f->session), KNIGHTS);
		g_assert_nonnull(name);
		high = g_variant_ref_sink(g_variant_new_parsed("[(%s, uint32 9, 'Lord')]", name));
		novice = g_variant_ref_sink(g_variant_new_parsed("[(%s, uint32 0, 'Squire')]", name));
		strange = g_variant_ref_sink(g_variant_new_parsed("[('Nobody of Nowhere', uint32 9, '')]"));
		lf_travel_options_init(&options);
		g_assert_cmpint(lf_server_session_source_guild_travel(high, -1, &options, -1, source), ==, -1);
		g_assert_true(options.has_ship);
		g_assert_true(options.free_tavern_rooms);
		lf_travel_options_init(&options);
		lf_server_session_source_guild_travel(novice, -1, &options, -1, source);
		g_assert_false(options.has_ship);
		g_assert_false(options.free_tavern_rooms);
		lf_travel_options_init(&options);
		lf_server_session_source_guild_travel(strange, -1, &options, -1, source);
		g_assert_false(options.has_ship);
		/* and no faster */
		g_assert_cmpint(lf_server_session_source_guild_travel(high, -1, NULL, 300, source), ==, 300);
	}
}

/* ------------------------------------------------------------------ */
/* striking townsfolk                                                  */

/* swings until the melee resolves (or 120 ticks pass) */
static void
swing(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfMelee *melee;
	guint i;

	melee = lf_session_get_melee(f->session);
	if (!lf_melee_is_ready(melee))
		g_assert_true(lf_melee_toggle_ready(melee));
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
	for (i = 0; i < 120 && lf_melee_is_swinging(melee); i++) {
		g_assert_true(lf_session_run_headless(f->session, 1, &error));
		g_assert_no_error(error);
	}
}

/* a walking person @distance metres in front of the player's eye */
static LfNpc *
person_ahead(
	Fx        *f,
	LfNpcKind  kind,
	guint64    load_id,
	gfloat     distance
){
	LfNpc *npc;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;

	lf_session_get_player_position(f->session, feet);
	lf_session_get_player_look(f->session, &yaw, &pitch);
	lf_session_set_player_look(f->session, yaw, 0.0f);
	feet[0] += distance * sinf(yaw * (gfloat)G_PI / 180.0f);
	feet[2] += distance * cosf(yaw * (gfloat)G_PI / 180.0f);
	npc = lf_npc_new(kind, load_id);
	lf_npc_set_name(npc, "Walker Fixture");
	lf_npc_set_position(npc, feet);
	lf_npc_manager_add(lf_session_get_npcs(f->session), npc);
	return npc;
}

static void
test_strike_townsfolk(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNpc) walker = NULL;
	g_autoptr(LfNpc) guard = NULL;
	g_autoptr(LfNpc) far = NULL;
	LfCrimeSystem *crime;
	LfNpcManager *npcs;
	gint region;
	gint before;

	(void)data;
	crime = lf_session_get_crime(f->session);
	npcs = lf_session_get_npcs(f->session);
	region = lf_crime_get_player_region(f->session);
	g_assert_cmpint(region, >=, 0);
	before = lf_crime_system_get_legal_reputation(crime, region);

	/* out of reach: nothing */
	far = person_ahead(f, LF_NPC_KIND_MOBILE, 9101, 6.0f);
	swing(f);
	g_assert_false(lf_npc_is_dead(far));
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_NONE);
	lf_npc_manager_remove(npcs, far);

	/* a townsperson in reach dies: murder */
	walker = person_ahead(f, LF_NPC_KIND_MOBILE, 9102, 1.2f);
	swing(f);
	g_assert_true(lf_npc_is_dead(walker));
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_MURDER);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime, region), <, before);
	lf_crime_system_clear_crime(crime);

	/* a guard is not killed: assault */
	lf_npc_manager_remove(npcs, walker);
	guard = person_ahead(f, LF_NPC_KIND_GUARD, 9103, 1.2f);
	swing(f);
	g_assert_false(lf_npc_is_dead(guard));
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_ASSAULT);
}

/* a bow and arrows equipped by the player (short bow, arrows) */
static void
arm_bow(Fx *f)
{
	g_autoptr(LfItem) bow = NULL;
	g_autoptr(LfItem) arrows = NULL;
	g_autoptr(GError) error = NULL;
	LfItemTemplateTable *templates;
	LfEntity *player;
	LfItem *stored;

	player = LF_ENTITY(lf_session_get_player(f->session));
	templates = lf_session_get_item_templates(f->session);
	bow = lf_item_new_weapon(templates, 16, 0, &error);
	g_assert_no_error(error);
	arrows = lf_item_new_weapon(templates, 18, 0, &error);
	g_assert_no_error(error);
	lf_item_set_stack_count(arrows, 10);
	stored = lf_item_collection_add(lf_entity_get_items(player), bow);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(player), stored, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	lf_item_collection_add(lf_entity_get_items(player), arrows);
}

/* shoots, then lets the arrow fly for a second */
static void
shoot(Fx *f)
{
	g_autoptr(GError) error = NULL;

	swing(f);
	g_assert_true(lf_session_run_headless(f->session, 60, &error));
	g_assert_no_error(error);
}

static void
test_shoot_townsfolk(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNpc) walker = NULL;
	g_autoptr(LfNpc) guard = NULL;
	LfCrimeSystem *crime;
	LfNpcManager *npcs;

	(void)data;
	crime = lf_session_get_crime(f->session);
	npcs = lf_session_get_npcs(f->session);
	arm_bow(f);

	/* a townsperson ten metres off, far out of a sword's reach, takes
	 * the arrow and falls: murder */
	walker = person_ahead(f, LF_NPC_KIND_MOBILE, 9201, 10.0f);
	shoot(f);
	g_assert_true(lf_npc_is_dead(walker));
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_MURDER);
	lf_crime_system_clear_crime(crime);
	lf_npc_manager_remove(npcs, walker);

	/* a guard is not killed: assault */
	guard = person_ahead(f, LF_NPC_KIND_GUARD, 9202, 10.0f);
	shoot(f);
	g_assert_false(lf_npc_is_dead(guard));
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_ASSAULT);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/m6-integration/politics", Fx, NULL, fx_setup, test_politics, fx_teardown);
	g_test_add("/m6-integration/work", Fx, NULL, fx_setup, test_work, fx_teardown);
	g_test_add("/m6-integration/rest-inside", Fx, NULL, fx_setup, test_rest_inside, fx_teardown);
	g_test_add("/m6-integration/knights", Fx, NULL, fx_setup, test_knights, fx_teardown);
	g_test_add("/m6-integration/strike-townsfolk", Fx, NULL, fx_setup, test_strike_townsfolk, fx_teardown);
	g_test_add("/m6-integration/shoot-townsfolk", Fx, NULL, fx_setup, test_shoot_townsfolk, fx_teardown);
	return g_test_run();
}
