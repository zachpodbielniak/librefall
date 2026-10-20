/*
 * test-m6-contract.c - the stable parts of the M6 contract
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Checks what every M6 unit codes against and must never drift: the
 * hook nicks, numbering and reductions (the merged quest lane's and
 * M6's), the new enums and window kinds, the configuration keys and the
 * quest journal binding, the session's lane and M6 objects with their
 * save sections, the windows' roots and routing (travel map, automaps,
 * the M6 windows, the npc-activated dispatch), the parts of the M6 types
 * the contract implements (LfNpc, the NPC list and click dispatch,
 * LfMacroTable and registered macros, building keys and the automap name
 * fallback, the boxed records), the lane and M6 script modules in a
 * headless run, and the shared fixture.  Unit behaviour is tested in the
 * units' own files, so nothing here asserts LF_ERROR_NOT_IMPLEMENTED.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"

/* --- hooks --- */

static void
test_hook_nicks_and_reductions(void)
{
	static const struct {
		LfHookPoint      point;
		const gchar     *nick;
		LfHookReduction  reduction;
	} expected[] = {
		{ LF_HOOK_QUEST_STARTED, "quest-started", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_QUEST_ENDED, "quest-ended", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_QUEST_TASK_SET, "quest-task-set", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_QUEST_MESSAGE, "quest-message", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_QUEST_PROMPT, "quest-prompt", LF_HOOK_REDUCTION_CONSUMABLE },
		{ LF_HOOK_QUEST_REQUEST, "quest-request", LF_HOOK_REDUCTION_CONSUMABLE },
		{ LF_HOOK_NPC_CLICKED, "npc-clicked", LF_HOOK_REDUCTION_CONSUMABLE },
		{ LF_HOOK_TALK_STARTED, "talk-started", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_TALK_ENDED, "talk-ended", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_TOPIC_ASKED, "topic-asked", LF_HOOK_REDUCTION_TRANSFORM },
		{ LF_HOOK_REPUTATION_CHANGED, "reputation-changed", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_FACTION_JOINED, "faction-joined", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_GUILD_PROMOTED, "guild-promoted", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_ITEM_BOUGHT, "item-bought", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_ITEM_SOLD, "item-sold", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_CRIME_COMMITTED, "crime-committed", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_ARRESTED, "arrested", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_SENTENCED, "sentenced", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_BUILDING_LOCKED, "building-locked", LF_HOOK_REDUCTION_DECISION },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		gint value;

		g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)expected[i].point), ==,
		                expected[i].nick);
		g_assert_true(lf_enum_from_nick(LF_TYPE_HOOK_POINT, expected[i].nick, &value));
		g_assert_cmpint(value, ==, (gint)expected[i].point);
		g_assert_cmpint(lf_hook_point_get_reduction(expected[i].point), ==,
		                expected[i].reduction);
	}

	/* append-only numbering: the quest lane's points follow magic-round,
	 * M6's follow quest-request */
	g_assert_cmpint(LF_HOOK_QUEST_STARTED, ==, LF_HOOK_MAGIC_ROUND + 1);
	g_assert_cmpint(LF_HOOK_NPC_CLICKED, ==, LF_HOOK_QUEST_REQUEST + 1);
	/* the M7 contract's points follow building-locked */
	g_assert_cmpint(LF_HOOK_BUILDING_LOCKED + 1, ==, LF_HOOK_CURSE_CHANGED);
}

/* --- enums --- */

static void
test_enum_nicks(void)
{
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_TRAVEL_MAP), ==,
	                "travel-map");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_AUTOMAP), ==,
	                "automap");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND,
	                                LF_UI_WINDOW_KIND_EXTERIOR_AUTOMAP), ==, "exterior-automap");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_MESSAGE_BOX), ==,
	                "message-box");
	g_assert_cmpint(LF_UI_WINDOW_KIND_TRAVEL_MAP, ==, LF_UI_WINDOW_KIND_EFFECT_CHOICE + 1);

	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_FACTION_TYPE, LF_FACTION_TYPE_TEMPLE), ==, "temple");
	g_assert_cmpint(LF_FACTION_TYPE_PEOPLE, ==, 15);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_GUILD_GROUP, LF_GUILD_GROUP_MAGES_GUILD), ==,
	                "mages-guild");
	g_assert_cmpint(LF_GUILD_GROUP_HOLY_ORDER, ==, 17);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_GUILD_SERVICE, LF_GUILD_SERVICE_MAKE_SPELLS), ==,
	                "make-spells");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_NPC_SERVICE, LF_NPC_SERVICE_TAVERN), ==, "tavern");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_TALK_QUESTION, LF_TALK_QUESTION_WHERE_AM_I), ==,
	                "where-am-i");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_TALK_TONE, LF_TALK_TONE_BLUNT), ==, "blunt");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_TRADE_MODE, LF_TRADE_MODE_SELL_MAGIC), ==,
	                "sell-magic");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_BANK_TRANSACTION, LF_BANK_TRANSACTION_SELL_SHIP), ==,
	                "sell-ship");
	/* classic crime numbers (SAVEVARS, reputationLossPerCrime index) */
	g_assert_cmpint(LF_CRIME_MURDER, ==, 5);
	g_assert_cmpint(LF_CRIME_LOAN_DEFAULT, ==, 15);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_CRIME, LF_CRIME_BREAKING_AND_ENTERING), ==,
	                "breaking-and-entering");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_PUNISHMENT, LF_PUNISHMENT_BANISHMENT), ==,
	                "banishment");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_COURT_PLEA, LF_COURT_PLEA_NOT_GUILTY_BRIBE), ==,
	                "not-guilty-bribe");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_ACTIVATION_OUTCOME, LF_ACTIVATION_OUTCOME_NPC), ==,
	                "npc");
}

/* --- configuration --- */

static void
test_config(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *source = NULL;
	g_auto(GStrv) disabled = NULL;
	gboolean flag;
	gint value;

	config = lf_config_new();
	g_object_get(config, "quests-source", &source, "quests-rumor-weight", &value, NULL);
	g_assert_cmpstr(source, ==, "qbn");
	g_assert_cmpint(value, ==, 50);
	g_object_get(config, "travel-ship-passage", &flag, NULL);
	g_assert_true(flag);
	g_object_get(config, "travel-random-encounters", &flag, NULL);
	g_assert_false(flag);
	g_object_get(config, "world-weather", &flag, "map-dungeon-memory", &value, NULL);
	g_assert_true(flag);
	g_assert_cmpint(value, ==, 50);
	g_object_get(config, "ui-addons-enabled", &flag, NULL);
	g_assert_true(flag);
	g_object_get(config, "enhancements-guild-quest-list-box", &flag, NULL);
	g_assert_false(flag);
	g_object_get(config, "ui-modern-talk-style", &flag, NULL);
	g_assert_false(flag);
	g_object_get(config, "ui-shop-quality", &value, NULL);
	g_assert_cmpint(value, ==, LF_SHOP_QUALITY_PRESENTATION_POPUP);
	g_object_get(config, "ui-illegal-rest-warning", &flag, NULL);
	g_assert_true(flag);

	/* the YAML / --set keys */
	g_assert_true(lf_config_set_from_string(config, "quests.source", "qbn+dfu-override", &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_set_from_string(config, "quests.disabled", "_BRISIEN,_TUTOR__", &error));
	g_assert_no_error(error);
	g_object_get(config, "quests-disabled", &disabled, NULL);
	g_assert_nonnull(disabled);
	g_assert_cmpstr(disabled[0], ==, "_BRISIEN");
	g_assert_cmpstr(disabled[1], ==, "_TUTOR__");
	g_assert_true(lf_config_set_from_string(config, "ui.shop-quality", "hud", &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_set_from_string(config, "map.dungeon-memory", "7", &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_set_from_string(config, "debug.reveal-automap", "true", &error));
	g_assert_no_error(error);

	/* the quest journal (L), nameplates (V) and the lanes' maps (RightShift+V, M) */
	g_assert_cmpstr(lf_config_get_binding(config, "quest-journal")[0], ==, "L");
	g_assert_cmpstr(lf_config_get_binding(config, "nameplates")[0], ==, "V");
	g_assert_cmpstr(lf_config_get_binding(config, "travel-map")[0], ==, "RightShift+V");
	g_assert_cmpstr(lf_config_get_binding(config, "automap")[0], ==, "M");
}

/* --- session --- */

static void
test_session_objects(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_m6_data(world.arena2);
	session = lf_ts_world_new_session(&world);

	/* the lanes */
	g_assert_true(LF_IS_TRAVEL(lf_session_get_travel(session)));
	g_assert_true(lf_travel_get_for_session(session) == lf_session_get_travel(session));
	g_assert_true(LF_IS_ENCOUNTERS(lf_session_get_encounters(session)));
	g_assert_true(lf_encounters_get_for_session(session) == lf_session_get_encounters(session));
	g_assert_true(LF_IS_WEATHER(lf_session_get_weather(session)));
	g_assert_true(lf_weather_get_for_session(session) == lf_session_get_weather(session));
	g_assert_true(LF_IS_AUTOMAP(lf_session_get_automap(session)));
	g_assert_true(LF_IS_QUEST_MACHINE(lf_session_get_quest_machine(session)));
	g_assert_true(LF_IS_QUEST_SESSION_WORLD(lf_session_get_quest_world(session)));
	g_assert_true(lf_quest_session_world_get_session(lf_session_get_quest_world(session)) ==
	              session);

	/* M6 */
	g_assert_true(LF_IS_FACTION_TABLE(lf_session_get_factions(session)));
	g_assert_true(LF_IS_GUILD_MANAGER(lf_session_get_guilds(session)));
	g_assert_true(LF_IS_BUILDING_DIRECTORY(lf_session_get_buildings(session)));
	g_assert_true(LF_IS_NPC_MANAGER(lf_session_get_npcs(session)));
	g_assert_true(LF_IS_MACROS(lf_session_get_macros(session)));
	g_assert_true(LF_IS_TALK_MANAGER(lf_session_get_talk(session)));
	g_assert_true(LF_IS_RUMOR_MILL(lf_talk_manager_get_rumor_mill(lf_session_get_talk(session))));
	g_assert_true(LF_IS_ECONOMY(lf_session_get_economy(session)));
	g_assert_true(LF_IS_BANK(lf_economy_get_bank(lf_session_get_economy(session))));
	g_assert_true(LF_IS_CRIME_SYSTEM(lf_session_get_crime(session)));

	/* map.dungeon-memory reaches the automap */
	g_object_set(world.config, "map-dungeon-memory", 9, NULL);
	lf_hook_bus_emit_simple(world.hooks, LF_HOOK_CONFIG_LOADED);
	g_assert_cmpuint(lf_automap_get_memory_limit(lf_session_get_automap(session)), ==, 9);

	/* a new game ticks every subsystem; a save and a load carry their sections */
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_null(lf_session_get_pending_quests(session)[0]);
	lf_session_step(session, 1.0 / 60.0);
	g_assert_true(lf_save_game_save(lf_session_get_save_game(session), "m6-contract",
	                                LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_load(lf_session_get_save_game(session), "m6-contract", &error));
	g_assert_no_error(error);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- NPCs: the record, the list and the click dispatch --- */

typedef struct {
	guint         clicked;
	gboolean      consume;
	guint         activated;
	LfNpcService  service;
} ClickLog;

static gboolean
on_npc_clicked(
	LfHookEvent *event,
	gpointer     user_data
){
	ClickLog *log;

	log = (ClickLog *)user_data;
	log->clicked++;
	g_assert_cmpstr(lf_hook_event_get_string(event, "name"), ==, "Invented Smith");
	g_assert_cmpint(lf_hook_event_get_int(event, "faction", 0), ==, LF_TM6_FACTION_MERCHANTS);
	g_assert_cmpstr(lf_hook_event_get_string(event, "service"), ==, "merchant");
	g_assert_true(LF_IS_NPC(lf_hook_event_get_subject(event)));
	return log->consume;
}

static void
on_npc_activated(
	LfNpcManager *npcs,
	LfNpc        *npc,
	LfNpcService  service,
	gpointer      user_data
){
	ClickLog *log;

	(void)npcs;
	(void)npc;
	log = (ClickLog *)user_data;
	log->activated++;
	log->service = service;
}

static void
test_npcs(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNpc) smith = NULL;
	g_autoptr(GError) error = NULL;
	LfNpcManager *npcs;
	ClickLog log;
	gfloat where[3] = { 1.0f, 2.0f, 3.0f };
	gfloat back[3];
	guint64 uid;
	guint resource;
	gint archive;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	npcs = lf_session_get_npcs(session);

	/* the record */
	smith = lf_npc_new(LF_NPC_KIND_STATIC, 4242);
	g_assert_cmpint(lf_npc_get_building_key(smith), ==, LF_BUILDING_KEY_NONE);
	g_assert_false(lf_npc_get_flat(smith, NULL, NULL));
	lf_npc_set_name(smith, "Invented Smith");
	lf_npc_set_faction_id(smith, LF_TM6_FACTION_MERCHANTS);
	lf_npc_set_appearance(smith, LF_RACE_NORD, LF_MOBILE_GENDER_FEMALE, 182, 5, 3);
	lf_npc_set_position(smith, where);
	lf_npc_set_building_key(smith, lf_building_directory_make_key(1, 2, 3));
	lf_npc_set_service(smith, LF_NPC_SERVICE_MERCHANT);
	g_assert_true(lf_npc_get_flat(smith, &archive, NULL));
	g_assert_cmpint(archive, ==, 182);
	g_assert_cmpint(lf_npc_get_face(smith), ==, 3);
	lf_npc_get_position(smith, back);
	g_assert_cmpmem(back, sizeof(back), where, sizeof(where));
	g_assert_false(lf_npc_get_quest_person(smith, NULL, NULL));
	lf_npc_set_quest_person(smith, 7, 2);
	g_assert_true(lf_npc_get_quest_person(smith, &uid, &resource));
	g_assert_cmpuint(uid, ==, 7);
	g_assert_cmpuint(resource, ==, 2);
	lf_npc_set_quest_person(smith, 0, 0);

	/* the list */
	lf_npc_manager_add(npcs, smith);
	lf_npc_manager_add(npcs, smith);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 1);
	g_assert_true(lf_npc_manager_find(npcs, 4242) == smith);
	g_assert_true(lf_npc_manager_find_in_building(npcs, lf_building_directory_make_key(1, 2, 3),
	                                              LF_TM6_FACTION_MERCHANTS) == smith);
	g_assert_null(lf_npc_manager_find_in_building(npcs, lf_building_directory_make_key(1, 2, 4),
	                                              0));

	/* a click: the hook first, then the default service */
	memset(&log, 0, sizeof(log));
	lf_hook_bus_connect(world.hooks, LF_HOOK_NPC_CLICKED, on_npc_clicked, &log, NULL, 0);
	g_signal_connect(npcs, "npc-activated", G_CALLBACK(on_npc_activated), &log);
	g_assert_true(lf_npc_manager_click(npcs, session, smith, LF_ACTIVATION_MODE_TALK, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(log.clicked, ==, 1);
	g_assert_cmpuint(log.activated, ==, 1);
	g_assert_cmpint(log.service, ==, LF_NPC_SERVICE_MERCHANT);
	/* a consumed click replaces the default */
	log.consume = TRUE;
	g_assert_true(lf_npc_manager_click(npcs, session, smith, LF_ACTIVATION_MODE_GRAB, &error));
	g_assert_cmpuint(log.clicked, ==, 2);
	g_assert_cmpuint(log.activated, ==, 1);
	/* the dead offer nothing and are not clicked */
	lf_npc_kill(smith);
	g_assert_cmpint(lf_npc_get_service(smith), ==, LF_NPC_SERVICE_NONE);
	g_assert_false(lf_npc_manager_click(npcs, session, smith, LF_ACTIVATION_MODE_TALK, &error));
	g_assert_cmpuint(log.clicked, ==, 2);

	g_assert_true(lf_npc_manager_remove(npcs, smith));
	g_assert_false(lf_npc_manager_remove(npcs, smith));
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 0);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- macros, buildings, records --- */

static gchar *
answer_custom(
	const gchar    *macro,
	LfMacroContext *context,
	gpointer        user_data
){
	(void)context;
	return g_strdup_printf("%s=%s", macro, (const gchar *)user_data);
}

static void
test_macros_and_records(void)
{
	g_autoptr(LfMacroTable) parent = NULL;
	g_autoptr(LfMacroTable) table = NULL;
	g_autoptr(LfMacros) macros = NULL;
	g_autofree gchar *value = NULL;
	g_autofree gchar *custom = NULL;
	g_autoptr(LfBuildingDirectory) directory = NULL;
	g_autoptr(LfBuildingInfo) info_copy = NULL;
	g_autoptr(LfTalkTopic) topic = NULL;
	g_autoptr(LfTalkTopic) topic_copy = NULL;
	g_autofree gchar *plate = NULL;
	LfBuildingInfo info;
	LfExteriorAutomapBuilding building;
	LfSentence sentence;
	LfSentence *sentence_copy;
	guint bx;
	guint by;
	guint record;

	/* a table falls back to its parent; registered macros come after it */
	parent = lf_macro_table_new(NULL);
	lf_macro_table_set(parent, "%cn", "Invented Town");
	table = lf_macro_table_new(LF_MACRO_CONTEXT(parent));
	lf_macro_table_set(table, "%pcn", "Hero");
	g_assert_cmpuint(lf_macro_table_get_count(table), ==, 1);
	macros = lf_macros_new(NULL);
	value = lf_macros_resolve(macros, "%cn", LF_MACRO_CONTEXT(table));
	g_assert_cmpstr(value, ==, "Invented Town");
	lf_macros_register(macros, "%zz", answer_custom, (gpointer)"ok", NULL);
	custom = lf_macros_resolve(macros, "%zz", NULL);
	g_assert_cmpstr(custom, ==, "%zz=ok");
	g_assert_null(lf_macros_resolve(macros, "%unknown", NULL));
	g_assert_true(lf_macros_unregister(macros, "%zz"));
	g_assert_false(lf_macros_unregister(macros, "%zz"));
	lf_macro_table_set(table, "%pcn", NULL);
	g_assert_cmpuint(lf_macro_table_get_count(table), ==, 0);

	/* DFU's building keys */
	g_assert_cmpint(lf_building_directory_make_key(2, 3, 4), ==, (2 << 16) + (3 << 8) + 4);
	lf_building_directory_split_key(lf_building_directory_make_key(5, 6, 7), &bx, &by, &record);
	g_assert_cmpuint(bx, ==, 5);
	g_assert_cmpuint(by, ==, 6);
	g_assert_cmpuint(record, ==, 7);

	/* the town map's name plates without names: the type, none for houses */
	directory = lf_building_directory_new();
	memset(&building, 0, sizeof(building));
	building.building_type = LF_BUILDING_TYPE_TAVERN;
	plate = lf_automap_name_provider_get_building_name(LF_AUTOMAP_NAME_PROVIDER(directory), NULL,
	                                                   &building);
	g_assert_cmpstr(plate, ==, lf_exterior_automap_type_name(LF_BUILDING_TYPE_TAVERN));
	building.building_type = LF_BUILDING_TYPE_HOUSE1;
	g_assert_null(lf_automap_name_provider_get_building_name(LF_AUTOMAP_NAME_PROVIDER(directory),
	                                                         NULL, &building));

	/* boxed records */
	memset(&info, 0, sizeof(info));
	info.key = 77;
	info.name = (gchar *)"Invented Hall";
	info_copy = lf_building_info_copy(&info);
	g_assert_cmpint(info_copy->key, ==, 77);
	g_assert_cmpstr(info_copy->name, ==, "Invented Hall");
	g_assert_true(info_copy->name != info.name);

	topic = lf_talk_topic_new(LF_TALK_QUESTION_ORGANIZATION, "Guild of Swords");
	g_assert_cmpint(topic->building_key, ==, LF_BUILDING_KEY_NONE);
	g_assert_cmpint(topic->faction_id, ==, -1);
	topic->key = g_strdup("_swords_");
	topic_copy = lf_talk_topic_copy(topic);
	g_assert_cmpstr(topic_copy->caption, ==, "Guild of Swords");
	g_assert_cmpstr(topic_copy->key, ==, "_swords_");

	memset(&sentence, 0, sizeof(sentence));
	sentence.crime = LF_CRIME_THEFT;
	sentence.punishment = LF_PUNISHMENT_FINE;
	sentence.fine = 300;
	sentence_copy = lf_sentence_copy(&sentence);
	g_assert_cmpint(sentence_copy->fine, ==, 300);
	g_assert_cmpint(sentence_copy->crime, ==, LF_CRIME_THEFT);
	lf_sentence_free(sentence_copy);
}

/* --- windows --- */

static void
test_windows_installed(void)
{
	static const struct {
		LfUiWindowKind  kind;
		const gchar    *name;
	} m6[] = {
		{ LF_UI_WINDOW_KIND_TALK, LF_UI_TALK_WINDOW_NAME },
		{ LF_UI_WINDOW_KIND_MERCHANT_SERVICES, LF_UI_MERCHANT_SERVICES_NAME },
		{ LF_UI_WINDOW_KIND_TRADE, LF_UI_TRADE_WINDOW_NAME },
		{ LF_UI_WINDOW_KIND_GUILD_SERVICES, LF_UI_GUILD_SERVICES_NAME },
		{ LF_UI_WINDOW_KIND_BANK, LF_UI_BANK_WINDOW_NAME },
		{ LF_UI_WINDOW_KIND_TAVERN, LF_UI_TAVERN_WINDOW_NAME },
		{ LF_UI_WINDOW_KIND_COURT, LF_UI_COURT_WINDOW_NAME },
		{ LF_UI_WINDOW_KIND_QUEST_JOURNAL, LF_UI_QUEST_JOURNAL_NAME },
		{ LF_UI_WINDOW_KIND_QUEST_OFFER, LF_UI_QUEST_OFFER_NAME },
		{ LF_UI_WINDOW_KIND_MESSAGE_BOX, LF_UI_MESSAGE_BOX_NAME },
	};
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) keeper = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	ui = lf_ui_manager_new(world.config, world.hooks);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);

	/* the lanes' windows */
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_TRAVEL_MAP_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_AUTOMAP_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME));
	/* the automap view is a known widget now */
	g_assert_true(LF_IS_UI_AUTOMAP_VIEW(lf_ui_manager_get_frame(ui, "AutomapWindowView")));

	/* the M6 windows: a root each, opened and closed through the stack */
	for (i = 0; i < G_N_ELEMENTS(m6); i++) {
		g_assert_nonnull(lf_ui_manager_get_frame(ui, m6[i].name));
		g_assert_true(lf_ui_windows_open(ui, m6[i].kind));
		g_assert_true(lf_ui_windows_is_open(ui, m6[i].kind));
		g_assert_true(lf_ui_windows_any_open(ui));
		g_assert_true(lf_ui_windows_close(ui, m6[i].kind));
		g_assert_false(lf_ui_windows_any_open(ui));
	}

	/* the quest journal action toggles */
	g_assert_true(lf_ui_windows_handle_action(ui, "quest-journal"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL));
	g_assert_true(lf_ui_windows_handle_action(ui, "quest-journal"));
	g_assert_false(lf_ui_windows_any_open(ui));

	/* a person's service opens its window */
	keeper = lf_npc_new(LF_NPC_KIND_STATIC, 99);
	lf_npc_set_service(keeper, LF_NPC_SERVICE_TAVERN);
	lf_npc_manager_add(lf_session_get_npcs(session), keeper);
	g_assert_true(lf_npc_manager_click(lf_session_get_npcs(session), session, keeper,
	                                   LF_ACTIVATION_MODE_TALK, &error));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TAVERN));
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(ui));

	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- the lanes' and M6 script modules, headless --- */

static const gchar modules_script[] =
	"-- every module of the M6 contract answers\n"
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then lf.log('m6 contract: ' .. what) ; ok = false end\n"
	"end\n"
	"function on_tick(ev)\n"
	"  check(lf.quest.list() ~= nil, 'quest list')\n"
	"  check(lf.quest.log() ~= nil, 'quest log')\n"
	"  check(lf.weather.current() ~= nil, 'weather')\n"
	"  check(lf.travel.x() ~= nil, 'travel')\n"
	"  check(lf.automap.revealed() >= 0, 'automap')\n"
	"  check(lf.npc.count() == 0, 'npc count')\n"
	"  check(lf.crime.current() == 'none', 'crime')\n"
	"  check(lf.society.faction('Nobody At All') == -1, 'society')\n"
	"  check(lf.talk.expand('plain') == 'plain', 'talk expand')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_headless_modules_script(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "50",
	                        "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_m6_data(world.arena2);
	script = g_build_filename(world.root, "m6.lua", NULL);
	g_assert_true(g_file_set_contents(script, modules_script, -1, NULL));
	args[6] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

/* --- fixtures --- */

static void
test_fixtures(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFactionFile) factions = NULL;
	g_autoptr(GError) error = NULL;
	const LfFactionData *swords;
	const LfFactionData *temple;

	bytes = lf_tm6_faction_txt();
	factions = lf_faction_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_faction_file_get_count(factions), ==, LF_TM6_FACTION_COUNT);
	swords = lf_faction_file_lookup(factions, LF_TM6_FACTION_SWORDS);
	g_assert_nonnull(swords);
	g_assert_cmpstr(swords->name, ==, "Guild of Swords");
	g_assert_cmpint(swords->parent, ==, LF_TM6_FACTION_REALM);
	g_assert_cmpint(swords->ggroup, ==, LF_GUILD_GROUP_FIGHTERS_GUILD);
	g_assert_cmpint(swords->enemy1, ==, LF_TM6_FACTION_THIEVES);
	temple = lf_faction_file_lookup(factions, LF_TM6_FACTION_TEMPLE);
	g_assert_cmpint(temple->type, ==, LF_FACTION_TYPE_TEMPLE);
	g_assert_cmpint(temple->rep, ==, 5);
	g_assert_cmpint(lf_faction_file_lookup(factions, LF_TM6_FACTION_REALM)->region, ==, 0);
	g_assert_cmpint(lf_faction_file_lookup(factions, LF_TM6_FACTION_THIEVES)->sgroup, ==, 4);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m6-contract/hooks/nicks-and-reductions", test_hook_nicks_and_reductions);
	g_test_add_func("/m6-contract/enums/nicks", test_enum_nicks);
	g_test_add_func("/m6-contract/config/keys-and-bindings", test_config);
	g_test_add_func("/m6-contract/session/objects", test_session_objects);
	g_test_add_func("/m6-contract/npcs/record-list-click", test_npcs);
	g_test_add_func("/m6-contract/records/macros-buildings", test_macros_and_records);
	g_test_add_func("/m6-contract/windows/installed", test_windows_installed);
	g_test_add_func("/m6-contract/cli/modules-script", test_headless_modules_script);
	g_test_add_func("/m6-contract/fixtures/readers", test_fixtures);
	return g_test_run();
}
