/*
 * test-talk.c - talk, macros and rumours (M6, U6.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  The rules (lf-talk-private.h) are checked as pure code;
 * LfMacros without a session (contexts, registered macros, symbols, the
 * scan) and with one on the synthetic world of lf-test-session with the
 * invented TEXT.RSC talk records of lf-test-m6 (lf_tm6_add_talk_data());
 * the rumour mill (weights, filters, quests, expiry, RUMOR.DAT import,
 * saves); the talk manager through a new game in "Castle Test" (begin,
 * refusal, greeting, hooks, topics, questions, answers, quest topics,
 * work, saves); the HUD's macro expansion; the talk window driven by
 * clicks on its named frames.
 *
 * The faction and building directory rules are U6.2's (tested in
 * test-society); these tests check the talk rules on their own inputs
 * against the faction table of the invented FACTION.TXT.
 */

#include <librefall.h>
#include "talk/lf-talk-private.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* Rules                                                                */

static GPtrArray *
tokens_of(const gchar *bytes, gsize length)
{
	g_autoptr(GBytes) data = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *tokens;

	data = g_bytes_new(bytes, length);
	tokens = lf_text_rsc_parse_tokens(data, 0xfe, &error);
	g_assert_no_error(error);
	return tokens;
}

static void
test_rules_text(void)
{
	static const gchar record[] = "First line\xfc" "second line\xfc\xff" "Other\xfe";
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GPtrArray) variants = NULL;
	const gchar *end;

	tokens = tokens_of(record, sizeof(record) - 1);
	variants = lf_talk_tokens_to_variants(tokens, " ");
	g_assert_cmpuint(variants->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(variants, 0), ==, "First line second line");
	g_assert_cmpstr(g_ptr_array_index(variants, 1), ==, "Other");
	g_clear_pointer(&variants, g_ptr_array_unref);
	variants = lf_talk_tokens_to_variants(tokens, "\n");
	g_assert_cmpstr(g_ptr_array_index(variants, 0), ==, "First line\nsecond line");

	/* macros end at DFU's terminators */
	end = lf_talk_macro_end("%pcn, then");
	g_assert_cmpstr(end, ==, ", then");
	g_assert_cmpstr(lf_talk_macro_end("%di|ern"), ==, "|ern");
	g_assert_cmpstr(lf_talk_macro_end("%"), ==, "");

	/* quest symbols */
	g_assert_cmpstr(lf_talk_symbol_end("_qgiver_ says"), ==, " says");
	g_assert_cmpstr(lf_talk_symbol_end("=qgiver_'s"), ==, "'s");
	g_assert_cmpstr(lf_talk_symbol_end("__place_."), ==, ".");
	g_assert_cmpstr(lf_talk_symbol_end("___place_"), ==, "");
	g_assert_null(lf_talk_symbol_end("_ alone"));
	g_assert_null(lf_talk_symbol_end("plain"));
	g_assert_null(lf_talk_symbol_end("_noclose"));

	g_assert_cmpstr(lf_talk_day_suffix(1), ==, "st");
	g_assert_cmpstr(lf_talk_day_suffix(22), ==, "nd");
	g_assert_cmpstr(lf_talk_day_suffix(23), ==, "rd");
	g_assert_cmpstr(lf_talk_day_suffix(11), ==, "th");
	g_assert_cmpstr(lf_talk_month_name(8), ==, "Hearthfire");
	g_assert_cmpstr(lf_talk_weekday_name(1), ==, "Morndas");
	g_assert_cmpstr(lf_talk_birth_sign_name(9), ==, "The Tower");
	g_assert_cmpstr(lf_talk_season_name(3), ==, "Winter");
	g_assert_cmpstr(lf_talk_race_name(LF_RACE_DARK_ELF), ==, "Dark Elf");
	g_assert_null(lf_talk_race_name(LF_RACE_NONE));
	g_assert_cmpint(lf_talk_faction_race(LF_RACE_BRETON), ==, 3);
	g_assert_cmpint(lf_talk_faction_race(LF_RACE_NONE), ==, -1);
	g_assert_cmpstr(lf_talk_ruler_title(2), ==, "Queen");
	g_assert_cmpstr(lf_talk_ruler_title(0), ==, "Lord");
	g_assert_cmpstr(lf_talk_crime_name(LF_CRIME_MURDER), ==, "Murder");
	g_assert_cmpstr(lf_talk_crime_name(LF_CRIME_NONE), ==, "None");
	g_assert_cmpstr(lf_talk_legal_reputation_name(0), ==, "a common citizen");
	g_assert_cmpstr(lf_talk_legal_reputation_name(90), ==, "revered");
	g_assert_cmpstr(lf_talk_legal_reputation_name(-30), ==, "a criminal");
	g_assert_cmpstr(lf_talk_legal_reputation_name(-5), ==, "undependable");
	g_assert_cmpstr(lf_talk_location_type_name(LF_LOCATION_TYPE_TOWN_VILLAGE), ==, "village");
	g_assert_cmpstr(lf_talk_pronoun(LF_MOBILE_GENDER_FEMALE, 2), ==, "her");
	g_assert_cmpstr(lf_talk_pronoun(LF_MOBILE_GENDER_MALE, 5), ==, "himself");
	{
		g_autofree gchar *capital = lf_talk_capitalize("she");

		g_assert_cmpstr(capital, ==, "She");
	}
}

static void
test_rules_reaction(void)
{
	/* GetReactionToPlayer, with a criminal's legal reputation */
	g_assert_cmpint(lf_talk_reaction_to_player(10, 5, -3, 20), ==, 12);
	g_assert_cmpint(lf_talk_reaction_to_player(10, 5, -3, -30), ==, -18);

	g_assert_cmpint(lf_talk_classic_question_index(LF_TALK_QUESTION_LOCAL_BUILDING), ==, 0);
	g_assert_cmpint(lf_talk_classic_question_index(LF_TALK_QUESTION_PERSON), ==, 1);
	g_assert_cmpint(lf_talk_classic_question_index(LF_TALK_QUESTION_WORK), ==, 3);
	g_assert_cmpint(lf_talk_classic_question_index(LF_TALK_QUESTION_ORGANIZATION), ==, 4);
	g_assert_cmpint(lf_talk_classic_question_index(LF_TALK_QUESTION_QUEST_ITEM), ==, 6);
	g_assert_cmpint(lf_talk_classic_question_index(LF_TALK_QUESTION_NEWS), ==, 2);

	/* polite uses Etiquette's table, blunt Streetwise's; the roll adds 5 or -10 */
	g_assert_cmpint(lf_talk_tone_modifier(LF_TALK_TONE_NORMAL, 3, TRUE), ==, 0);
	g_assert_cmpint(lf_talk_tone_modifier(LF_TALK_TONE_POLITE, LF_SOCIAL_GROUP_NOBILITY, FALSE), ==, 20);
	g_assert_cmpint(lf_talk_tone_modifier(LF_TALK_TONE_POLITE, LF_SOCIAL_GROUP_UNDERWORLD, TRUE), ==, -25);
	g_assert_cmpint(lf_talk_tone_modifier(LF_TALK_TONE_BLUNT, LF_SOCIAL_GROUP_UNDERWORLD, FALSE), ==, 20);
	/* groups above underworld count as merchants */
	g_assert_cmpint(lf_talk_tone_modifier(LF_TALK_TONE_BLUNT, 7, FALSE), ==, 10);

	/* personality / 5 + question modifier + tone vs the roll */
	g_assert_cmpint(lf_talk_reaction_value(50, LF_TALK_QUESTION_LOCAL_BUILDING, 0), ==, 15);
	g_assert_cmpint(lf_talk_reaction_value(50, LF_TALK_QUESTION_PERSON, 0), ==, 10);
	g_assert_cmpint(lf_talk_reaction_level(50, LF_TALK_QUESTION_PERSON, 0, 11), ==, 0);
	g_assert_cmpint(lf_talk_reaction_level(50, LF_TALK_QUESTION_PERSON, 0, 10), ==, 1);
	g_assert_cmpint(lf_talk_reaction_level(100, LF_TALK_QUESTION_PERSON, 0, 0), ==, 2);
	g_assert_cmpint(lf_talk_reaction_level_of(19, 0), ==, 1);
	g_assert_cmpint(lf_talk_reaction_level_of(20, 0), ==, 2);

	/* knowledge: modifiers[question * 5 + group] + 10 */
	g_assert_cmpint(lf_talk_knowledge_roll_to_beat(LF_TALK_QUESTION_LOCAL_BUILDING, 0), ==, 15);
	g_assert_cmpint(lf_talk_knowledge_roll_to_beat(LF_TALK_QUESTION_PERSON, 4), ==, 17);
	g_assert_cmpint(lf_talk_knowledge_roll_to_beat(LF_TALK_QUESTION_QUEST_ITEM, 1), ==, 5);

	/* answers: does not know (first 15), knows (last 15) */
	g_assert_cmpuint(lf_talk_answer_record(TRUE, FALSE, 0, 0), ==, 7251);
	g_assert_cmpuint(lf_talk_answer_record(TRUE, FALSE, 4, 0), ==, 7304);
	g_assert_cmpuint(lf_talk_answer_record(TRUE, TRUE, 0, 2), ==, 7286);
	g_assert_cmpuint(lf_talk_answer_record(FALSE, TRUE, 1, 1), ==, 7275);
	g_assert_cmpuint(lf_talk_answer_record(FALSE, TRUE, 4, 2), ==, 7294);

	g_assert_cmpuint(lf_talk_greeting_record(0), ==, 8550);
	g_assert_cmpuint(lf_talk_greeting_record(13), ==, 8562);
	g_assert_cmpuint(lf_talk_greeting_record(26), ==, 8571);
	g_assert_cmpuint(lf_talk_greeting_record(99), ==, 8571);
	g_assert_cmpuint(lf_talk_mood_greeting_record(-1), ==, 7206);
	g_assert_cmpuint(lf_talk_mood_greeting_record(0), ==, 7207);
	g_assert_cmpuint(lf_talk_mood_greeting_record(10), ==, 7208);
	g_assert_cmpuint(lf_talk_mood_greeting_record(30), ==, 7209);
}

static void
test_rules_places(void)
{
	gboolean by_type;

	g_assert_cmpstr(lf_talk_direction_name(1.0f, 0.0f), ==, "east");
	g_assert_cmpstr(lf_talk_direction_name(1.0f, 1.0f), ==, "northeast");
	g_assert_cmpstr(lf_talk_direction_name(0.0f, 5.0f), ==, "north");
	g_assert_cmpstr(lf_talk_direction_name(-1.0f, 1.0f), ==, "northwest");
	g_assert_cmpstr(lf_talk_direction_name(-3.0f, 0.0f), ==, "west");
	g_assert_cmpstr(lf_talk_direction_name(-1.0f, -1.0f), ==, "southwest");
	g_assert_cmpstr(lf_talk_direction_name(0.0f, -2.0f), ==, "south");
	g_assert_cmpstr(lf_talk_direction_name(1.0f, -1.0f), ==, "southeast");
	g_assert_cmpstr(lf_talk_direction_name(0.0f, 0.0f), ==, "this place");

	g_assert_cmpstr(lf_talk_building_group(LF_BUILDING_TYPE_TAVERN), ==, "Taverns");
	g_assert_cmpstr(lf_talk_building_group(LF_BUILDING_TYPE_TEMPLE), ==, "Local temples");
	g_assert_null(lf_talk_building_group(LF_BUILDING_TYPE_HOUSE1));
	g_assert_null(lf_talk_building_group(LF_BUILDING_TYPE_PALACE));

	g_assert_cmpint(lf_talk_organization_faction(0), ==, 42);
	g_assert_cmpint(lf_talk_organization_faction(LF_TALK_ORGANIZATION_COUNT - 1), ==, 98);
	g_assert_cmpint(lf_talk_organization_faction(LF_TALK_ORGANIZATION_COUNT), ==, -1);

	g_assert_cmpstr(lf_talk_regional_name(20), ==, "Any Tavern");
	g_assert_null(lf_talk_regional_name(LF_TALK_REGIONAL_COUNT));
	g_assert_cmpint(lf_talk_regional_target(0, &by_type), ==, 0x1A);
	g_assert_false(by_type);
	g_assert_cmpint(lf_talk_regional_target(25, &by_type), ==, LF_BUILDING_TYPE_BANK);
	g_assert_true(by_type);
	g_assert_cmpint(lf_talk_regional_order_region(8), ==, 0x05);
	g_assert_cmpint(lf_talk_regional_order_region(3), ==, -1);

	/* MAPS.BSA key bits: the tavern is the store byte's low bit, the bank
	 * bit 4, Akatosh the temple byte's low bit, the mages guild bit 2 of
	 * the guild byte */
	g_assert_cmpint(lf_talk_regional_in_location(0x00000100u, 20), ==, 1);
	g_assert_cmpint(lf_talk_regional_in_location(0x00000000u, 20), ==, 0);
	g_assert_cmpint(lf_talk_regional_in_location(0x00001000u, 25), ==, 1);
	g_assert_cmpint(lf_talk_regional_in_location(0x00000001u, 0), ==, 1);
	g_assert_cmpint(lf_talk_regional_in_location(0x00040000u, 18), ==, 1);
	g_assert_cmpint(lf_talk_regional_in_location(0xffffffffu, LF_TALK_REGIONAL_COUNT), ==, 0);
}

/* ------------------------------------------------------------------ */
/* Macros without a session                                            */

static gchar *
counting_macro(
	const gchar    *macro,
	LfMacroContext *context,
	gpointer        user_data
){
	guint *calls;

	(void)context;
	calls = (guint *)user_data;
	(*calls)++;
	return g_strdup_printf("<%s:%u>", macro, *calls);
}

static void
test_macros_expand(void)
{
	g_autoptr(LfMacros) macros = NULL;
	g_autoptr(LfMacroTable) table = NULL;
	g_autofree gchar *plain = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *symbols = NULL;
	g_autofree gchar *suffix = NULL;
	g_autofree gchar *cached = NULL;
	g_auto(GStrv) lines = NULL;
	const gchar *input[] = { "a %x", "b", NULL };
	guint calls;

	macros = lf_macros_new(NULL);
	g_assert_null(lf_macros_expand(macros, NULL, NULL));
	plain = lf_macros_expand(macros, "no macros here", NULL);
	g_assert_cmpstr(plain, ==, "no macros here");

	/* unknown macros stay; a lone % is a percent sign */
	text = lf_macros_expand(macros, "50% of %zzz, %pcn.", NULL);
	g_assert_cmpstr(text, ==, "50% of %zzz, %pcn.");

	/* a context answers macros and quest symbols */
	table = lf_macro_table_new(NULL);
	lf_macro_table_set(table, "%di", "north");
	lf_macro_table_set(table, "_qgiver_", "Sela");
	lf_macro_table_set(table, "=qgiver_", "Sela Fixture");
	lf_macro_table_set(table, "__house_", "Testburg");
	symbols = lf_macros_expand(macros, "_qgiver_ (=qgiver_) of __house_ waits; a_b_c stays, _unknown_ too.",
	                           LF_MACRO_CONTEXT(table));
	g_assert_cmpstr(symbols, ==, "Sela (Sela Fixture) of Testburg waits; a_b_c stays, _unknown_ too.");

	/* the '|' after a macro is eaten (DFU "%di|ern") */
	suffix = lf_macros_expand(macros, "the %di|ern part", LF_MACRO_CONTEXT(table));
	g_assert_cmpstr(suffix, ==, "the northern part");

	/* each macro is evaluated once per text */
	calls = 0;
	lf_macros_register(macros, "%x", counting_macro, &calls, NULL);
	cached = lf_macros_expand(macros, "%x and %x", NULL);
	g_assert_cmpstr(cached, ==, "<%x:1> and <%x:1>");
	g_assert_cmpuint(calls, ==, 1);
	lines = lf_macros_expand_lines(macros, input, NULL);
	g_assert_cmpstr(lines[0], ==, "a <%x:2>");
	g_assert_cmpstr(lines[1], ==, "b");
	g_assert_null(lines[2]);

	/* the context wins over a registered macro */
	lf_macro_table_set(table, "%x", "context");
	g_clear_pointer(&cached, g_free);
	cached = lf_macros_expand(macros, "%x", LF_MACRO_CONTEXT(table));
	g_assert_cmpstr(cached, ==, "context");

	/* without TEXT.RSC records fail cleanly */
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_macros_expand_record(macros, 7206, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}
	lf_macros_set_rumor(macros, -1, -1, -1);
}

/* ------------------------------------------------------------------ */
/* The session fixture                                                 */

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfPlayer   *player;     /* borrowed */
	GPtrArray  *events;     /* "hook:field=value" strings */
	gboolean    replace;    /* topic-asked replaces "where am I" */
} Tk;

static gboolean
on_talk_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Tk *t;

	t = (Tk *)user_data;
	if (lf_hook_event_get_point(event) == LF_HOOK_TOPIC_ASKED) {
		g_ptr_array_add(t->events, g_strdup_printf("topic-asked:%s:%s",
			lf_hook_event_get_string(event, "question"), lf_hook_event_get_string(event, "tone")));
		if (t->replace && g_strcmp0(lf_hook_event_get_string(event, "question"), "where-am-i") == 0)
			lf_hook_event_set_string(event, "answer", "Replaced by a hook.");
	} else {
		g_ptr_array_add(t->events, g_strdup_printf("%s:%s:%" G_GINT64_FORMAT,
			lf_hook_event_get_point(event) == LF_HOOK_TALK_STARTED ? "talk-started" : "talk-ended",
			lf_hook_event_get_string(event, "name"), lf_hook_event_get_int(event, "load-id", -1)));
	}
	return FALSE;
}

static void
tk_setup(
	Tk            *t,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_talk_data(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	t->player = lf_session_get_player(t->session);
	g_assert_nonnull(t->player);
	lf_entity_set_name(LF_ENTITY(t->player), "Tess Fixture");
	t->events = g_ptr_array_new_with_free_func(g_free);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_TALK_STARTED, on_talk_hook, t, NULL, 0);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_TALK_ENDED, on_talk_hook, t, NULL, 0);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_TOPIC_ASKED, on_talk_hook, t, NULL, 0);
}

static void
tk_teardown(
	Tk            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	g_clear_pointer(&t->events, g_ptr_array_unref);
	lf_ts_world_teardown(&t->world);
}

/* a person of no faction (the people of the region speak for them) */
static LfNpc *
make_npc(
	guint64      load_id,
	const gchar *name
){
	LfNpc *npc;

	npc = lf_npc_new(LF_NPC_KIND_STATIC, load_id);
	lf_npc_set_name(npc, name);
	lf_npc_set_appearance(npc, LF_RACE_BRETON, LF_MOBILE_GENDER_FEMALE, -1, -1, 3);
	return npc;
}

/* ------------------------------------------------------------------ */
/* Macros with a session                                               */

static void
test_macros_session(
	Tk            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(LfMacroTable) person = NULL;
	g_autoptr(LfMacroTable) place = NULL;
	g_autoptr(LfMacroTable) building = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *record = NULL;
	g_autofree gchar *variant = NULL;
	g_autofree gchar *names = NULL;
	g_autofree gchar *place_text = NULL;
	g_autofree gchar *shop = NULL;
	g_autofree gchar *time_text = NULL;
	g_auto(GStrv) lines = NULL;
	g_auto(GStrv) hud = NULL;
	LfBuildingInfo info;
	LfLocation *location;
	LfWorldTime *clock;
	LfMacros *macros;
	gint day;

	(void)data;
	macros = lf_session_get_macros(t->session);
	clock = lf_session_get_world_time(t->session);
	location = lf_world_get_location(lf_session_get_world(t->session));
	g_assert_nonnull(location);
	g_assert_cmpstr(lf_location_get_name(location), ==, LF_TS_DUNGEON_NAME);

	/* the player, the place and the time */
	text = lf_macros_expand(macros, "%pcn / %pcf / %pcl / %cn / %crn / %hnr / %%", NULL);
	expected = g_strdup_printf("Tess Fixture / Tess / Fixture / %s / %s / %s / %%%%",
	                           LF_TS_DUNGEON_NAME,
	                           lf_maps_file_get_region_name(lf_location_get_region_index(location)),
	                           lf_entity_get_gender(LF_ENTITY(t->player)) == LF_MOBILE_GENDER_FEMALE ? "Ma'am" : "Sir");
	g_assert_cmpstr(text, ==, expected);

	day = lf_world_time_get_day_of_month(clock);
	time_text = lf_macros_expand(macros, "%tim|%dat|%year|%monn|%sea", NULL);
	g_clear_pointer(&expected, g_free);
	expected = g_strdup_printf("%02d:%02d%s the %d%s of %s%d%s%s", lf_world_time_get_hour(clock),
	                           lf_world_time_get_minute(clock),
	                           lf_talk_weekday_name((gint)lf_world_time_get_weekday(clock)), day,
	                           lf_talk_day_suffix(day), lf_talk_month_name(lf_world_time_get_month(clock)),
	                           lf_world_time_get_year(clock), lf_talk_month_name(lf_world_time_get_month(clock)),
	                           lf_talk_season_name((gint)lf_world_time_get_season(clock)));
	g_assert_cmpstr(time_text, ==, expected);

	/* TEXT.RSC records: variants, lines, macros */
	record = lf_macros_expand_record(macros, LF_TM6_TEXT_MACROS, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(g_str_has_prefix(record, "Hi Tess Fixture of " LF_TS_DUNGEON_NAME ", "));
	g_assert_true(g_str_has_suffix(record, ". %zzz 50%"));
	variant = lf_macros_expand_record(macros, LF_TM6_TEXT_VARIANTS, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(g_strcmp0(variant, "First Tess") == 0 || g_strcmp0(variant, "Second Tess") == 0 ||
	              g_strcmp0(variant, "Third") == 0);
	lines = lf_macros_expand_record_lines(macros, LF_TM6_TEXT_LINES, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lines[0], ==, "Line one Tess Fixture");
	g_assert_cmpstr(lines[1], ==, "Line two");
	g_assert_null(lines[2]);
	g_assert_null(lf_macros_expand_record(macros, 4242, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* %jok and the region's oath come from TEXT.RSC */
	names = lf_macros_expand(macros, "%jok", NULL);
	g_assert_true(g_strcmp0(names, "Joke one.") == 0 || g_strcmp0(names, "Joke two.") == 0);

	/* a person's context */
	npc = make_npc(4100, "Mira Fixture");
	person = lf_macros_new_npc_context(macros, npc, NULL);
	g_clear_pointer(&text, g_free);
	text = lf_macros_expand(macros, "%n: %G sees %g2; %oth", LF_MACRO_CONTEXT(person));
	g_assert_cmpstr(text, ==, "Mira Fixture: She sees her; By oath 204!");

	/* another place */
	place = lf_macros_new_place_context(macros, "Elsewhere", 2, NULL);
	place_text = lf_macros_expand(macros, "%cn in %reg", LF_MACRO_CONTEXT(place));
	g_clear_pointer(&expected, g_free);
	expected = g_strdup_printf("Elsewhere in %s", lf_maps_file_get_region_name(2));
	g_assert_cmpstr(place_text, ==, expected);

	/* a building's */
	memset(&info, 0, sizeof(info));
	info.key = lf_building_directory_make_key(1, 2, 3);
	info.building_type = LF_BUILDING_TYPE_ARMORER;
	info.name = (gchar *)"The Mock Anvil";
	building = lf_macros_new_building_context(macros, &info, NULL);
	shop = lf_macros_expand(macros, "Welcome to %cpn.", LF_MACRO_CONTEXT(building));
	g_assert_cmpstr(shop, ==, "Welcome to The Mock Anvil.");

	/* the HUD's TEXT.RSC lines go through the same macros */
	tokens = lf_text_rsc_get_tokens(lf_macros_get_text(macros), LF_TM6_TEXT_LINES, &error);
	g_assert_no_error(error);
	hud = lf_ui_hud_format_text_tokens(tokens, t->session);
	g_assert_cmpstr(hud[0], ==, "Line one Tess Fixture");
}

/* ------------------------------------------------------------------ */
/* The rumour mill                                                      */

static void
write_rumor(
	GByteArray  *b,
	guint16      faction1,
	guint8       region,
	guint8       flags,
	guint32      npc_id,
	const gchar *text
){
	lf_tw_u16(b, faction1);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 100);
	lf_tw_u8(b, region);
	lf_tw_u8(b, flags);
	lf_tw_u8(b, 0);
	lf_tw_fixed(b, "", 9);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, npc_id);
	lf_tw_u32(b, (guint32)strlen(text));
	lf_tw_u32(b, 5000);
	lf_tw_bytes(b, text, strlen(text));
}

static void
test_rumor_mill(void)
{
	g_autoptr(LfRumorMill) mill = NULL;
	g_autoptr(LfRumorMill) copy = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRumorFile) file = NULL;
	const gchar *quest_lines[] = { "The quest", "rumour.", NULL };
	const gchar *other_lines[] = { "Another variant.", NULL };
	GByteArray *b;
	guint quest_picks;
	guint i;

	mill = lf_rumor_mill_new();
	random = lf_random_new(7);
	g_assert_null(lf_rumor_mill_pick(mill, random, 0, 50));

	/* general rumours: region filter, signs never told */
	lf_rumor_mill_add_rumor(mill, 0, 0, 3, LF_TALK_RUMOR_TYPE_GENERAL, 8, 0, 0, "Only in region 3.");
	lf_rumor_mill_add_rumor(mill, 0, 0, -1, LF_TALK_RUMOR_TYPE_GENERAL, 1, 0, 0, "A sign.");
	g_assert_cmpuint(lf_rumor_mill_get_count(mill), ==, 2);
	g_assert_null(lf_rumor_mill_pick(mill, random, 0, 50));
	{
		g_autofree gchar *told = lf_rumor_mill_pick(mill, random, 3, 50);

		g_assert_cmpstr(told, ==, "Only in region 3.");
	}

	/* a quest rumour weighs quests.rumor-weight against 1 */
	lf_rumor_mill_add_quest_rumor(mill, 99, quest_lines);
	lf_rumor_mill_add_quest_rumor(mill, 99, other_lines);
	g_assert_cmpuint(lf_rumor_mill_get_count(mill), ==, 3);
	quest_picks = 0;
	for (i = 0; i < 200; i++) {
		g_autofree gchar *told = lf_rumor_mill_pick(mill, random, 3, 100);

		if (g_strcmp0(told, "The quest rumour.") == 0 || g_strcmp0(told, "Another variant.") == 0)
			quest_picks++;
	}
	g_assert_cmpuint(quest_picks, >, 170);
	quest_picks = 0;
	for (i = 0; i < 200; i++) {
		g_autofree gchar *told = lf_rumor_mill_pick(mill, random, 3, 1);

		if (g_strcmp0(told, "Only in region 3.") != 0)
			quest_picks++;
	}
	g_assert_cmpuint(quest_picks, >, 60);
	g_assert_cmpuint(quest_picks, <, 140);

	/* saves */
	lf_rumor_mill_add_rumor(mill, 202, 207, -1, 100, 8, 1000, 1401, "%fx1 vs %fx2");
	state = lf_rumor_mill_save_state(mill);
	copy = lf_rumor_mill_new();
	g_assert_true(lf_rumor_mill_restore_state(copy, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_rumor_mill_get_count(copy), ==, 4);
	g_assert_cmpuint(((const LfTalkRumor *)g_ptr_array_index(lf_rumor_mill_peek(copy), 3))->text_id, ==, 1401);
	g_assert_cmpuint(((const LfTalkRumor *)g_ptr_array_index(lf_rumor_mill_peek(copy), 2))->variants->len, ==, 2);
	bad = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_rumor_mill_restore_state(copy, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_rumor_mill_get_count(copy), ==, 4);

	/* expiry and quests ending */
	g_assert_cmpuint(lf_rumor_mill_expire(mill, 2000), ==, 1);
	g_assert_cmpuint(lf_rumor_mill_remove_quest(mill, 99), ==, 1);
	g_assert_cmpuint(lf_rumor_mill_remove_quest(mill, 99), ==, 0);
	g_assert_cmpuint(lf_rumor_mill_get_count(mill), ==, 2);
	lf_rumor_mill_clear(mill);
	g_assert_cmpuint(lf_rumor_mill_get_count(mill), ==, 0);

	/* RUMOR.DAT: spoken general rumours only */
	b = g_byte_array_new();
	write_rumor(b, 202, 0xff, 8, 0, "Imported news\xfc" "goes on.\xfe");
	write_rumor(b, 0, 2, 1, 0, "A sign\xfe");
	write_rumor(b, 0, 2, 4, 0, "A quest\xfe");
	write_rumor(b, 0, 2, 8, 33, "A greeting\xfe");
	bytes = g_byte_array_free_to_bytes(b);
	file = lf_rumor_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_rumor_mill_add_records(mill, file), ==, 1);
	{
		const LfTalkRumor *rumor;
		g_autofree gchar *told = NULL;

		rumor = (const LfTalkRumor *)g_ptr_array_index(lf_rumor_mill_peek(mill), 0);
		g_assert_cmpint(rumor->region, ==, -1);
		g_assert_cmpint(rumor->faction1, ==, 202);
		g_assert_cmpuint(rumor->time_limit, ==, 5000);
		told = lf_rumor_mill_pick(mill, random, 4, 50);
		g_assert_cmpstr(told, ==, "Imported news goes on.");
	}
}

/* ------------------------------------------------------------------ */
/* The talk manager                                                     */

static const LfTalkTopic *
find_topic(
	GPtrArray      *topics,
	LfTalkQuestion  question
){
	guint i;

	for (i = 0; i < topics->len; i++)
		if (((const LfTalkTopic *)g_ptr_array_index(topics, i))->question == question)
			return (const LfTalkTopic *)g_ptr_array_index(topics, i);
	return NULL;
}

static void
test_talk_conversation(
	Tk            *t,
	gconstpointer  data
){
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) about = NULL;
	g_autoptr(GPtrArray) news = NULL;
	g_autoptr(GPtrArray) work = NULL;
	g_autoptr(GPtrArray) things = NULL;
	g_autoptr(GPtrArray) where = NULL;
	g_autofree gchar *greeting = NULL;
	g_autofree gchar *question = NULL;
	g_autofree gchar *follow = NULL;
	g_autofree gchar *answer = NULL;
	g_autofree gchar *again = NULL;
	g_autofree gchar *where_am_i = NULL;
	g_autofree gchar *work_answer = NULL;
	g_autofree gchar *started = NULL;
	LfTalkManager *talk;

	(void)data;
	talk = lf_session_get_talk(t->session);
	g_assert_null(lf_talk_manager_get_npc(talk));
	npc = make_npc(4200, "Mira Fixture");

	/* not talking: asking fails */
	{
		g_autoptr(LfTalkTopic) topic = lf_talk_topic_new(LF_TALK_QUESTION_NEWS, "Any news?");

		g_assert_null(lf_talk_manager_ask(talk, topic, LF_TALK_TONE_NORMAL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}

	/* a neutral person greets with 7207 */
	g_assert_cmpint(lf_talk_manager_get_reaction(talk, npc, LF_TALK_TONE_NORMAL), ==, 0);
	g_assert_true(lf_talk_manager_begin(talk, npc, &error));
	g_assert_no_error(error);
	g_assert_true(lf_talk_manager_get_npc(talk) == npc);
	greeting = lf_talk_manager_get_greeting(talk);
	g_assert_cmpstr(greeting, ==, "Greet neutral Tess.");
	started = g_strdup_printf("talk-started:Mira Fixture:%d", 4200);
	g_assert_cmpuint(t->events->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(t->events, 0), ==, started);

	/* tell me about: news and where am I first */
	about = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_ORGANIZATION);
	g_assert_cmpuint(about->len, >=, 2);
	g_assert_cmpint(((const LfTalkTopic *)g_ptr_array_index(about, 0))->question, ==, LF_TALK_QUESTION_NEWS);
	g_assert_cmpint(((const LfTalkTopic *)g_ptr_array_index(about, 1))->question, ==, LF_TALK_QUESTION_WHERE_AM_I);
	things = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_THING);
	g_assert_cmpuint(things->len, ==, 0);
	where = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_LOCAL_BUILDING);
	g_assert_nonnull(find_topic(where, LF_TALK_QUESTION_NONE));     /* "Regional" */
	g_assert_nonnull(find_topic(where, LF_TALK_QUESTION_REGIONAL));

	/* the first question opens with the player's greeting, a stranger
	 * at reaction 0 (7215 + tone with 7221 + tone) */
	news = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_NEWS);
	g_assert_cmpuint(news->len, ==, 1);
	question = lf_talk_manager_get_question(talk, g_ptr_array_index(news, 0), LF_TALK_TONE_POLITE);
	g_assert_cmpstr(question, ==, "Greetings, good sir. Pray, any news?");

	/* news: the mill's rumour, its macros expanded; one per conversation */
	lf_rumor_mill_add_rumor(lf_talk_manager_get_rumor_mill(talk), 0, 0, -1, LF_TALK_RUMOR_TYPE_GENERAL, 8, 0, 0,
	                        "Fixture rumour about %cn.");
	answer = lf_talk_manager_ask(talk, g_ptr_array_index(news, 0), LF_TALK_TONE_NORMAL, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(answer, ==, "Fixture rumour about " LF_TS_DUNGEON_NAME ".");
	again = lf_talk_manager_ask(talk, g_ptr_array_index(news, 0), LF_TALK_TONE_NORMAL, &error);
	g_assert_cmpstr(again, ==, "No news today.");
	follow = lf_talk_manager_get_question(talk, g_ptr_array_index(news, 0), LF_TALK_TONE_BLUNT);
	g_assert_cmpstr(follow, ==, "And, News?");

	/* where am I, replaced by a topic-asked handler */
	t->replace = TRUE;
	where_am_i = lf_talk_manager_ask(talk, find_topic(about, LF_TALK_QUESTION_WHERE_AM_I), LF_TALK_TONE_NORMAL, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(where_am_i, ==, "Replaced by a hook.");
	g_assert_cmpstr(g_ptr_array_index(t->events, t->events->len - 1), ==, "topic-asked:where-am-i:normal");

	/* work: the town's directory has no named building here */
	work = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_WORK);
	g_assert_cmpuint(work->len, ==, 1);
	g_assert_cmpstr(((const LfTalkTopic *)g_ptr_array_index(work, 0))->caption, ==, "Any work?");
	work_answer = lf_talk_manager_ask(talk, g_ptr_array_index(work, 0), LF_TALK_TONE_NORMAL, &error);
	g_assert_cmpstr(work_answer, ==, "There is no work here.");
	g_assert_null(lf_talk_manager_get_work_questor(talk));
	g_assert_null(lf_talk_manager_get_work_quest(talk));

	/* a group header is no question */
	{
		g_autoptr(LfTalkTopic) header = lf_talk_topic_new(LF_TALK_QUESTION_NONE, "Taverns");

		g_assert_null(lf_talk_manager_ask(talk, header, LF_TALK_TONE_NORMAL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
	}

	/* the end */
	lf_talk_manager_end(talk);
	g_assert_null(lf_talk_manager_get_npc(talk));
	lf_talk_manager_end(talk);
}

static void
test_talk_where_am_i(
	Tk            *t,
	gconstpointer  data
){
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfTalkTopic) topic = NULL;
	g_autofree gchar *answer = NULL;
	g_autofree gchar *expected = NULL;
	LfTalkManager *talk;
	LfLocation *location;

	(void)data;
	talk = lf_session_get_talk(t->session);
	npc = make_npc(4300, "Oren Fixture");
	g_assert_true(lf_talk_manager_begin(talk, npc, &error));
	topic = lf_talk_topic_new(LF_TALK_QUESTION_WHERE_AM_I, "Where am I?");
	answer = lf_talk_manager_ask(talk, topic, LF_TALK_TONE_NORMAL, &error);
	g_assert_no_error(error);
	location = lf_world_get_location(lf_session_get_world(t->session));
	expected = g_strdup_printf("You are in %s in %s.", LF_TS_DUNGEON_NAME, lf_location_get_region_name(location));
	g_assert_cmpstr(answer, ==, expected);
	g_assert_cmpstr(g_ptr_array_index(t->events, t->events->len - 1), ==, "topic-asked:where-am-i:normal");
	lf_talk_manager_end(talk);
	g_assert_true(g_str_has_prefix(g_ptr_array_index(t->events, t->events->len - 1), "talk-ended:Oren Fixture:"));
}

static void
test_talk_refusal(
	Tk            *t,
	gconstpointer  data
){
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(LfNpc) dead = NULL;
	g_autoptr(GError) error = NULL;
	LfTalkManager *talk;

	(void)data;
	talk = lf_session_get_talk(t->session);
	npc = make_npc(4400, "Grim Fixture");

	/* the commoners hate the player: no response */
	lf_player_set_reputation(t->player, LF_SOCIAL_GROUP_COMMONERS, -50);
	g_assert_cmpint(lf_talk_manager_get_reaction(talk, npc, LF_TALK_TONE_NORMAL), ==, -50);
	g_assert_false(lf_talk_manager_begin(talk, npc, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpstr(error->message, ==, "Nobody answers you.");
	g_clear_error(&error);
	g_assert_null(lf_talk_manager_get_npc(talk));
	g_assert_cmpuint(t->events->len, ==, 0);

	/* the biography's reaction modifier lifts it; dislike greets with 7206 */
	lf_player_set_biography_modifier(t->player, LF_BIOGRAPHY_MODIFIER_REACTION, 40);
	g_assert_cmpint(lf_talk_manager_get_reaction(talk, npc, LF_TALK_TONE_NORMAL), ==, -10);
	g_assert_true(lf_talk_manager_begin(talk, npc, &error));
	g_assert_no_error(error);
	{
		g_autofree gchar *greeting = lf_talk_manager_get_greeting(talk);

		g_assert_cmpstr(greeting, ==, "Greet dislike Tess.");
	}
	lf_player_set_biography_modifier(t->player, LF_BIOGRAPHY_MODIFIER_REACTION, 80);
	g_assert_true(lf_talk_manager_begin(talk, npc, &error));
	{
		g_autofree gchar *greeting = lf_talk_manager_get_greeting(talk);

		g_assert_cmpstr(greeting, ==, "Greet very like Tess.");
	}

	/* the dead do not talk */
	dead = make_npc(4401, "Late Fixture");
	lf_npc_kill(dead);
	g_assert_false(lf_talk_manager_begin(talk, dead, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	/* a refused begin ended the previous conversation */
	g_assert_null(lf_talk_manager_get_npc(talk));
}

static void
test_talk_quest_topics(
	Tk            *t,
	gconstpointer  data
){
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) items = NULL;
	g_autoptr(GPtrArray) about = NULL;
	g_autoptr(GPtrArray) people = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(LfTalkManager) copy = NULL;
	g_autoptr(GPtrArray) copied = NULL;
	const gchar *answers[] = { "The amulet is in the crypt.", NULL };
	const gchar *rumour[] = { "Someone lost an amulet.", NULL };
	const LfTalkTopic *topic;
	LfTalkManager *talk;
	gboolean answered;
	guint tone;

	(void)data;
	talk = lf_session_get_talk(t->session);
	lf_talk_manager_add_quest_topic(talk, 31, LF_TALK_QUESTION_QUEST_ITEM, "_amulet_", "Fixture Amulet", answers);
	lf_talk_manager_add_quest_topic(talk, 31, LF_TALK_QUESTION_QUEST_PERSON, "_qgiver_", "Mira Fixture", NULL);
	lf_rumor_mill_add_quest_rumor(lf_talk_manager_get_rumor_mill(talk), 31, rumour);

	items = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_QUEST_ITEM);
	g_assert_cmpuint(items->len, ==, 1);
	topic = g_ptr_array_index(items, 0);
	g_assert_cmpstr(topic->caption, ==, "Fixture Amulet");
	g_assert_cmpstr(topic->key, ==, "_amulet_");
	g_assert_cmpuint(topic->quest_uid, ==, 31);

	/* talking to the quest person hides their own topic; nobody else is
	 * placed here, so "where is: people" stays empty */
	npc = make_npc(4500, "Mira Fixture");
	g_assert_true(lf_talk_manager_begin(talk, npc, &error));
	about = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_ORGANIZATION);
	g_assert_nonnull(find_topic(about, LF_TALK_QUESTION_QUEST_ITEM));
	g_assert_null(find_topic(about, LF_TALK_QUESTION_QUEST_PERSON));
	people = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_PERSON);
	g_assert_cmpuint(people->len, ==, 0);

	/* tell me about: a "knows" answer carries the quest's hint (%hnt),
	 * a "does not know" one names the subject (%key); after one real
	 * answer the person has nothing more (DFU's one per conversation) */
	answered = FALSE;
	for (tone = 0; tone < 3; tone++) {
		g_autofree gchar *answer = NULL;

		answer = lf_talk_manager_ask(talk, topic, (LfTalkTone)tone, &error);
		g_assert_no_error(error);
		g_assert_true(g_str_has_prefix(answer, "Answer 72"));
		if (g_str_has_suffix(answer, "The amulet is in the crypt.")) {
			g_assert_false(answered);
			answered = TRUE;
		} else {
			g_assert_true(g_str_has_suffix(answer, "I know nothing of Fixture Amulet."));
		}
	}
	lf_talk_manager_end(talk);

	/* saves carry the topics and the mill */
	state = lf_talk_manager_save_state(talk);
	copy = lf_talk_manager_new(NULL);
	g_assert_true(lf_talk_manager_restore_state(copy, state, &error));
	g_assert_no_error(error);
	copied = lf_talk_manager_get_topics(copy, LF_TALK_QUESTION_QUEST_PERSON);
	g_assert_cmpuint(copied->len, ==, 1);
	g_assert_cmpuint(lf_rumor_mill_get_count(lf_talk_manager_get_rumor_mill(copy)), ==, 1);
	bad = g_variant_ref_sink(g_variant_new_parsed("{'version': <uint32 99>}"));
	g_assert_false(lf_talk_manager_restore_state(copy, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&copied, g_ptr_array_unref);
	copied = lf_talk_manager_get_topics(copy, LF_TALK_QUESTION_QUEST_PERSON);
	g_assert_cmpuint(copied->len, ==, 0);

	/* the quest ends */
	g_assert_cmpuint(lf_talk_manager_remove_quest_topics(talk, 31), ==, 2);
	g_assert_cmpuint(lf_rumor_mill_get_count(lf_talk_manager_get_rumor_mill(talk)), ==, 0);

	/* a session save and load keep the section */
	lf_talk_manager_add_quest_topic(talk, 32, LF_TALK_QUESTION_QUEST_LOCATION, "_crypt_", "Fixture Crypt", NULL);
	g_assert_true(lf_save_game_save(lf_session_get_save_game(t->session), "talk", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_talk_manager_reset(talk);
	g_assert_true(lf_save_game_load(lf_session_get_save_game(t->session), "talk", &error));
	g_assert_no_error(error);
	g_clear_pointer(&copied, g_ptr_array_unref);
	copied = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_QUEST_LOCATION);
	g_assert_cmpuint(copied->len, ==, 1);
	g_assert_cmpstr(((const LfTalkTopic *)g_ptr_array_index(copied, 0))->caption, ==, "Fixture Crypt");
}

/* the talk manager is the context of its texts */
static void
test_talk_context(
	Tk            *t,
	gconstpointer  data
){
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfTalkTopic) topic = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *pronoun = NULL;
	g_autofree gchar *regional = NULL;
	LfTalkManager *talk;
	LfMacros *macros;

	(void)data;
	talk = lf_session_get_talk(t->session);
	macros = lf_session_get_macros(t->session);
	g_assert_true(LF_IS_MACRO_CONTEXT(talk));
	npc = make_npc(4600, "Kel Fixture");
	g_assert_true(lf_talk_manager_begin(talk, npc, &error));
	topic = lf_talk_topic_new(LF_TALK_QUESTION_REGIONAL, "Any Tavern");
	topic->key = g_strdup("regional:20");
	regional = lf_talk_manager_ask(talk, topic, LF_TALK_TONE_NORMAL, &error);
	g_assert_no_error(error);
	/* the synthetic region's keys have no tavern bits, or one town does */
	g_assert_true(g_strcmp0(regional, "No any Tavern in this region.") == 0 || g_str_has_prefix(regional, "Try "));
	key = lf_macros_expand(macros, "[%key]", LF_MACRO_CONTEXT(talk));
	g_assert_cmpstr(key, ==, "[any Tavern]");
	/* without a work questor the pronouns are male (DFU) */
	pronoun = lf_macros_expand(macros, "%G2self", LF_MACRO_CONTEXT(talk));
	g_assert_cmpstr(pronoun, ==, "Himself");
	lf_talk_manager_end(talk);
}

/* ------------------------------------------------------------------ */
/* The talk window                                                      */

static const gchar *
label_text(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static void
click(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

/* the conversation rows joined (wrapping undone) */
static gchar *
conversation(LfUiManager *ui)
{
	GString *all;
	guint i;

	all = g_string_new(NULL);
	for (i = 0; i < 15; i++) {
		g_autofree gchar *name = g_strdup_printf("TalkWindowLine%u", i);
		const gchar *text;

		text = label_text(ui, name);
		if (text != NULL && text[0] != '\0') {
			if (all->len > 0)
				g_string_append_c(all, ' ');
			g_string_append(all, text);
		} else if (all->len > 0 && all->str[all->len - 1] != '|') {
			g_string_append(all, " |");
		}
	}
	return g_string_free(all, FALSE);
}

/* the notebook's notes */
static guint
count_notes(LfSession *session)
{
	g_auto(GStrv) notes = NULL;

	notes = lf_quest_session_world_get_notes(lf_session_get_quest_world(session));
	return notes != NULL ? g_strv_length(notes) : 0;
}

static void
test_talk_window(
	Tk            *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(LfNpc) hater = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *says = NULL;
	g_autofree gchar *rows = NULL;
	g_autofree gchar *expected = NULL;
	LfTalkManager *talk;
	LfLocation *location;
	guint notes_before;

	(void)data;
	talk = lf_session_get_talk(t->session);
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);

	npc = make_npc(4700, "Mira Fixture");
	g_assert_true(lf_ui_talk_window_open(ui, npc, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TALK));
	g_assert_true(lf_talk_manager_get_npc(talk) == npc);
	g_assert_cmpstr(label_text(ui, "TalkWindowName"), ==, "Mira Fixture");
	g_assert_cmpstr(label_text(ui, "TalkWindowLine0"), ==, "Greet neutral Tess.");
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(lf_ui_manager_get_frame(ui, "TalkWindowPortrait"))),
	                ==, "cif:TFAC00I0.RCI/3/0");
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(lf_ui_manager_get_frame(ui, "TalkWindowBackground"))),
	                ==, "classic:TALK01I0.IMG");
	/* where is / location: the categories other than location are grey */
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TalkWindowCategoryGray0")));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TalkWindowCategoryGray1")));

	/* tell me about: news first; a click selects it and shows the question */
	click(ui, "TalkWindowTellMeAbout");
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TalkWindowCategoryGray0")));
	g_assert_cmpstr(label_text(ui, "TalkWindowTopicText0"), ==, "Any news?");
	g_assert_cmpstr(label_text(ui, "TalkWindowTopicText1"), ==, "Where am I?");
	click(ui, "TalkWindowTopic0");
	says = g_strdup(label_text(ui, "TalkWindowPlayerSays"));
	g_strdelimit(says, "\n", ' ');
	g_assert_cmpstr(says, ==, "Hello, stranger. Any news?");

	/* "where am I": a click selects, a second click asks it; the
	 * conversation shows the question, then the answer */
	click(ui, "TalkWindowTopic1");
	g_assert_cmpstr(label_text(ui, "TalkWindowPlayerSays"), ==, "Where am I?");
	click(ui, "TalkWindowTopic1");
	rows = conversation(ui);
	location = lf_world_get_location(lf_session_get_world(t->session));
	expected = g_strdup_printf("Greet neutral Tess. | Where am I? | You are in %s in %s. |", LF_TS_DUNGEON_NAME,
	                           lf_location_get_region_name(location));
	g_assert_cmpstr(rows, ==, expected);

	/* the tones move the mark */
	click(ui, "TalkWindowToneBlunt");
	{
		LfUiRect rect;

		lf_ui_manager_layout(ui, 320, 200);
		lf_ui_frame_get_rect(lf_ui_manager_get_frame(ui, "TalkWindowToneMark"), &rect);
		g_assert_cmpfloat(rect.y, >, 30.0f);
	}

	/* M7 parity: the logbook button marks the selected row (twice
	 * unmarks it); closing copies the marked rows into the notebook,
	 * a blank line between separated runs */
	notes_before = count_notes(t->session);
	click(ui, "TalkWindowLineButton2");
	click(ui, "TalkWindowLogbook");
	click(ui, "TalkWindowLineButton4");
	click(ui, "TalkWindowLogbook");
	click(ui, "TalkWindowLogbook");
	click(ui, "TalkWindowLineButton0");
	click(ui, "TalkWindowLogbook");

	/* goodbye closes the window and ends the conversation */
	click(ui, "TalkWindowGoodbye");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TALK));
	g_assert_null(lf_talk_manager_get_npc(talk));
	g_assert_cmpuint(count_notes(t->session), ==, notes_before + 1);
	{
		g_auto(GStrv) notes = NULL;

		notes = lf_quest_session_world_get_notes(lf_session_get_quest_world(t->session));
		g_assert_cmpstr(notes[notes_before], ==, "Greet neutral Tess.\n\nWhere am I?");
	}

	/* nothing marked: no note */
	g_assert_true(lf_ui_talk_window_open(ui, npc, &error));
	click(ui, "TalkWindowLineButton0");
	click(ui, "TalkWindowGoodbye");
	g_assert_cmpuint(count_notes(t->session), ==, notes_before + 1);

	/* a refusal keeps the window closed */
	hater = make_npc(4701, "Grim Fixture");
	lf_player_set_reputation(t->player, LF_SOCIAL_GROUP_COMMONERS, -60);
	g_assert_false(lf_ui_talk_window_open(ui, hater, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TALK));
}

/* ------------------------------------------------------------------ */

gint
main(
	gint   argc,
	gchar *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/talk/rules/text", test_rules_text);
	g_test_add_func("/talk/rules/reaction", test_rules_reaction);
	g_test_add_func("/talk/rules/places", test_rules_places);
	g_test_add_func("/talk/macros/expand", test_macros_expand);
	g_test_add_func("/talk/rumors/mill", test_rumor_mill);
	g_test_add("/talk/macros/session", Tk, NULL, tk_setup, test_macros_session, tk_teardown);
	g_test_add("/talk/manager/conversation", Tk, NULL, tk_setup, test_talk_conversation, tk_teardown);
	g_test_add("/talk/manager/where-am-i", Tk, NULL, tk_setup, test_talk_where_am_i, tk_teardown);
	g_test_add("/talk/manager/refusal", Tk, NULL, tk_setup, test_talk_refusal, tk_teardown);
	g_test_add("/talk/manager/quest-topics", Tk, NULL, tk_setup, test_talk_quest_topics, tk_teardown);
	g_test_add("/talk/manager/context", Tk, NULL, tk_setup, test_talk_context, tk_teardown);
	g_test_add("/talk/window", Tk, NULL, tk_setup, test_talk_window, tk_teardown);
	return g_test_run();
}
