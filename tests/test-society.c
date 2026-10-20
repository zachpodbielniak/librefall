/*
 * test-society.c - factions, reputation, guilds, buildings and the guild window (U6.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the invented FACTION.TXT, TEXT.RSC, FALL.EXE name pool and
 * town of tests/fixtures/lf-test-m6.c (U6.2 block) and the session
 * world fixture.  Checks the faction table (queries, Daggerfall Unity's
 * reputation propagation, power and politics, relations, the legal
 * store, saves), which guild a faction belongs to, the guild rules
 * (services by rank, benefits, rank checks, eligibility), the manager's
 * services (joining, rank changes and expulsion, the initiation quests,
 * visiting, curing, donating, summoning, teleporting, the knights'
 * armor and house, saves), the building directory (the MAPS merge,
 * names from the name pool, hours, doors and the building-locked hook,
 * discovery, the town map's plates, houses for sale, saves, the
 * session attachment), the guild window (join, a service, the message
 * box and list, a coven, the crafting gate) and the lf.society script
 * module headless.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"

/* --- helpers --- */

static LfFactionTable *
society_table(LfHookBus *hooks)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFactionFile) file = NULL;
	g_autoptr(GError) error = NULL;

	bytes = lf_tm6_society_faction_txt();
	file = lf_faction_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_faction_file_get_count(file), ==, LF_TM6S_FACTION_COUNT);
	return lf_faction_table_new(file, hooks);
}

/* counts and remembers reputation-changed events */
typedef struct {
	guint  count;
	guint  legal;
	gint   last_faction;
	gint   last_delta;
	gchar *last_reason;
} RepLog;

static gboolean
on_reputation(
	LfHookEvent *event,
	gpointer     user_data
){
	RepLog *log;

	log = (RepLog *)user_data;
	log->count++;
	if (g_strcmp0(lf_hook_event_get_string(event, "kind"), "legal") == 0)
		log->legal++;
	log->last_faction = lf_hook_event_get_int(event, "faction", 0);
	log->last_delta = lf_hook_event_get_int(event, "delta", 0);
	g_free(log->last_reason);
	log->last_reason = g_strdup(lf_hook_event_get_string(event, "reason"));
	return FALSE;
}

/* --- the faction table --- */

static void
test_faction_queries(void)
{
	g_autoptr(LfFactionTable) table = NULL;
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GArray) children = NULL;
	g_autoptr(GArray) found = NULL;
	const LfFactionData *data;

	table = society_table(NULL);
	g_assert_cmpuint(lf_faction_table_get_count(table), ==, LF_TM6S_FACTION_COUNT);
	ids = lf_faction_table_get_ids(table);
	g_assert_cmpuint(ids->len, ==, LF_TM6S_FACTION_COUNT);
	g_assert_cmpint(g_array_index(ids, gint, 0), ==, LF_TM6S_HIRCINE);

	data = lf_faction_table_get_faction(table, LF_TM6S_FIGHTERS);
	g_assert_nonnull(data);
	g_assert_cmpstr(data->name, ==, "Guild of Blades");
	g_assert_null(lf_faction_table_get_faction(table, 12345));
	g_assert_cmpint(lf_faction_table_find(table, "guild OF blades"), ==, LF_TM6S_FIGHTERS);
	g_assert_cmpint(lf_faction_table_find(table, "Nobody"), ==, -1);
	g_assert_cmpint(lf_faction_table_find(table, NULL), ==, -1);
	g_assert_cmpstr(lf_faction_table_get_name(table, LF_TM6S_DEITY), ==, "Deity of Tests");
	g_assert_null(lf_faction_table_get_name(table, 12345));
	g_assert_cmpint(lf_faction_table_get_faction_type(table, LF_TM6S_DEITY), ==, LF_FACTION_TYPE_GOD);
	g_assert_cmpint(lf_faction_table_get_faction_type(table, 12345), ==, LF_FACTION_TYPE_NONE);
	g_assert_cmpint(lf_faction_table_get_guild_group(table, LF_TM6S_MAGES), ==,
	                LF_GUILD_GROUP_MAGES_GUILD);
	g_assert_cmpint(lf_faction_table_get_guild_group(table, LF_TM6S_DEITY), ==, LF_GUILD_GROUP_NONE);
	g_assert_cmpint(lf_faction_table_get_social_group(table, LF_TM6S_THIEVES), ==, 4);
	g_assert_cmpint(lf_faction_table_get_social_group(table, 12345), ==, -1);
	g_assert_cmpint(lf_faction_table_get_parent(table, LF_TM6S_TEMPLE), ==, LF_TM6S_DEITY);
	g_assert_cmpint(lf_faction_table_get_parent(table, LF_TM6S_DEITY), ==, 0);
	g_assert_cmpint(lf_faction_table_get_region_faction(table, 0), ==, LF_TM6S_REALM);
	g_assert_cmpint(lf_faction_table_get_region_faction(table, 5), ==, -1);
	g_assert_cmpint(lf_faction_table_get_region_faction(table, -1), ==, -1);

	children = lf_faction_table_get_children(table, LF_TM6S_FIGHTERS);
	g_assert_cmpuint(children->len, ==, 2);
	g_assert_cmpint(g_array_index(children, gint, 0), ==, LF_TM6S_FIGHTER_TRAIN);
	g_assert_cmpint(g_array_index(children, gint, 1), ==, LF_TM6S_FIGHTER_QUEST);

	found = lf_faction_table_find_factions(table, LF_FACTION_TYPE_WITCHES_COVEN, -1, -1, -1);
	g_assert_cmpuint(found->len, ==, 2);
	g_assert_cmpint(lf_faction_table_find_by_type_and_region(table, LF_FACTION_TYPE_PROVINCE, 0),
	                ==, LF_TM6S_REALM);
	g_assert_cmpint(lf_faction_table_find_by_type_and_region(table, LF_FACTION_TYPE_PROVINCE, 9),
	                ==, -1);
	g_assert_cmpint(lf_faction_table_get_parent_group(table, LF_TM6S_TEMPLE_TRAIN), ==,
	                LF_TM6S_TEMPLE);
	g_assert_cmpint(lf_faction_table_get_parent_group(table, LF_TM6S_FIGHTER_TRAIN), ==,
	                LF_TM6S_FIGHTERS);

	/* without FACTION.TXT: an empty, working table */
	{
		g_autoptr(LfFactionTable) empty = NULL;

		empty = lf_faction_table_new(NULL, NULL);
		g_assert_cmpuint(lf_faction_table_get_count(empty), ==, 0);
		g_assert_cmpint(lf_faction_table_change_reputation(empty, 41, 5, TRUE, NULL), ==, 0);
	}
}

static void
test_reputation_propagation(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfFactionTable) table = NULL;
	RepLog log;

	memset(&log, 0, sizeof(log));
	hooks = lf_hook_bus_new();
	lf_hook_bus_connect(hooks, LF_HOOK_REPUTATION_CHANGED, on_reputation, &log, NULL, 0);
	table = society_table(hooks);

	/* plain changes clamp and emit */
	g_assert_true(lf_faction_table_set_reputation(table, LF_TM6S_MAGES, 150, "script"));
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_MAGES), ==, LF_REPUTATION_MAX);
	g_assert_cmpuint(log.count, ==, 1);
	g_assert_cmpstr(log.last_reason, ==, "script");
	g_assert_false(lf_faction_table_set_reputation(table, 12345, 1, NULL));
	g_assert_cmpint(lf_faction_table_change_reputation(table, LF_TM6S_MAGES, -300, FALSE, NULL),
	                ==, LF_REPUTATION_MIN);
	lf_faction_table_reset(table);
	log.count = 0;

	/* a guild: allies + half, enemies - half, then the tree from the
	 * root: the root and the faction full, questors full, the rest half */
	lf_faction_table_change_reputation(table, LF_TM6S_FIGHTERS, 10, TRUE, "quest");
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_MAGES), ==, 5);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_THIEVES), ==, -5);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_FIGHTERS), ==, 10);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_FIGHTER_TRAIN), ==, 5);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_FIGHTER_QUEST), ==, 10);
	g_assert_cmpuint(log.count, ==, 5);
	g_assert_cmpstr(log.last_reason, ==, "quest");
	lf_faction_table_reset(table);

	/* a knightly order: itself, then the generic order's tree */
	lf_faction_table_change_reputation(table, LF_TM6S_ORDER, 10, TRUE, NULL);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_ORDER), ==, 10);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_GENERIC_ORDER), ==, 10);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_ORDER_SMITH), ==, 5);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_REALM), ==, 0);
	lf_faction_table_reset(table);

	/* a temple: its god's tree, then the generic temple's */
	lf_faction_table_change_reputation(table, LF_TM6S_TEMPLE, 10, TRUE, NULL);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_DEITY), ==, 10);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_TEMPLE), ==, 10);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_TEMPLE_TRAIN), ==, 5);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_GENERIC_TEMPLE), ==, 10);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_TEMPLE_HEALERS), ==, 5);

	/* a leaf without a tree changes alone */
	lf_faction_table_reset(table);
	lf_faction_table_change_reputation(table, LF_TM6S_HIRCINE, -7, TRUE, NULL);
	g_assert_cmpint(lf_faction_table_get_reputation(table, LF_TM6S_HIRCINE), ==, -7);
	g_free(log.last_reason);
}

static void
test_faction_politics(void)
{
	g_autoptr(LfFactionTable) table = NULL;
	g_autoptr(LfFactionTable) twin = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) random2 = NULL;
	gint bonus;
	guint32 seed;
	gint twin_bonus;
	guint32 twin_seed;
	guint events;
	guint i;
	g_autoptr(GArray) ids = NULL;

	table = society_table(NULL);
	twin = society_table(NULL);

	/* power, flags, rulers */
	g_assert_cmpint(lf_faction_table_get_power(table, LF_TM6S_REALM), ==, 50);
	g_assert_true(lf_faction_table_change_power(table, LF_TM6S_REALM, 100));
	g_assert_cmpint(lf_faction_table_get_power(table, LF_TM6S_REALM), ==, 100);
	g_assert_true(lf_faction_table_change_power(table, LF_TM6S_REALM, -500));
	g_assert_cmpint(lf_faction_table_get_power(table, LF_TM6S_REALM), ==, 1);
	g_assert_false(lf_faction_table_change_power(table, 12345, 1));
	g_assert_false(lf_faction_table_get_flag(table, LF_TM6S_HIRCINE, 0x40));
	g_assert_true(lf_faction_table_set_flag(table, LF_TM6S_HIRCINE, 0x40, TRUE));
	g_assert_true(lf_faction_table_get_flag(table, LF_TM6S_HIRCINE, 0x40));
	g_assert_true(lf_faction_table_set_flag(table, LF_TM6S_HIRCINE, 0x40, FALSE));
	g_assert_false(lf_faction_table_get_flag(table, LF_TM6S_HIRCINE, 0x40));
	g_assert_true(lf_faction_table_set_ruler(table, LF_TM6S_REALM, 3));
	g_assert_cmpint(lf_faction_table_get_faction(table, LF_TM6S_REALM)->ruler, ==, 3);
	g_assert_true(lf_faction_table_get_ruler_data(table, LF_TM6S_REALM, &bonus, &seed));
	g_assert_true(lf_faction_table_get_ruler_data(twin, LF_TM6S_REALM, &twin_bonus, &twin_seed));
	g_assert_cmpint(bonus, >=, 20);
	g_assert_cmpint(bonus, <=, 70);
	g_assert_cmpint(bonus, ==, twin_bonus);
	g_assert_cmpuint(seed, ==, twin_seed);

	/* allies, enemies, relations */
	g_assert_true(lf_faction_table_is_ally(table, LF_TM6S_FIGHTERS, LF_TM6S_MAGES));
	g_assert_false(lf_faction_table_is_ally(table, LF_TM6S_MAGES, LF_TM6S_FIGHTERS));
	g_assert_true(lf_faction_table_is_enemy(table, LF_TM6S_THIEVES, LF_TM6S_FIGHTERS));
	g_assert_true(lf_faction_table_start_allies(table, LF_TM6S_REALM, 1, LF_TM6S_ORDER));
	g_assert_true(lf_faction_table_is_ally(table, LF_TM6S_REALM, LF_TM6S_ORDER));
	g_assert_true(lf_faction_table_is_ally(table, LF_TM6S_ORDER, LF_TM6S_REALM));
	g_assert_true(lf_faction_table_end_allies(table, LF_TM6S_REALM, LF_TM6S_ORDER));
	g_assert_false(lf_faction_table_is_ally(table, LF_TM6S_ORDER, LF_TM6S_REALM));
	g_assert_true(lf_faction_table_start_enemies(table, LF_TM6S_MAGES, 0, LF_TM6S_BROTHERHOOD));
	g_assert_true(lf_faction_table_is_enemy(table, LF_TM6S_BROTHERHOOD, LF_TM6S_MAGES));
	g_assert_true(lf_faction_table_end_enemies(table, LF_TM6S_MAGES, LF_TM6S_BROTHERHOOD));
	g_assert_false(lf_faction_table_is_enemy(table, LF_TM6S_MAGES, LF_TM6S_BROTHERHOOD));
	g_assert_false(lf_faction_table_start_allies(table, LF_TM6S_MAGES, 0, 12345));
	g_assert_cmpint(lf_faction_table_get_relation(table, LF_TM6S_TEMPLE, LF_TM6S_TEMPLE), ==, 0);
	g_assert_cmpint(lf_faction_table_get_relation(table, LF_TM6S_TEMPLE_TRAIN, LF_TM6S_DEITY), ==, 1);
	g_assert_cmpint(lf_faction_table_get_relation(table, LF_TM6S_DEITY, LF_TM6S_TEMPLE_TRAIN), ==, 3);
	g_assert_cmpint(lf_faction_table_get_relation(table, LF_TM6S_ORDER, LF_TM6S_COVEN), ==, 2);
	g_assert_cmpint(lf_faction_table_get_relation(table, LF_TM6S_MAGES, LF_TM6S_DEITY), ==, -1);
	g_assert_true(lf_faction_table_is_related(table, LF_TM6S_FIGHTER_TRAIN, LF_TM6S_THIEVES));
	g_assert_false(lf_faction_table_is_related(table, LF_TM6S_HIRCINE, LF_TM6S_MAGES));
	g_assert_cmpint(lf_faction_table_count_common_relations(table, LF_TM6S_MAGES,
	                                                        LF_TM6S_BROTHERHOOD), >=, 0);

	/* politics: the first call remembers, every 7 days the powers move,
	 * every 38 the relations; the same rolls give the same politics */
	random = lf_random_new(77);
	random2 = lf_random_new(77);
	events = 0;
	g_assert_cmpuint(lf_faction_table_advance(table, 100000, random), ==, 0);
	g_assert_cmpuint(lf_faction_table_advance(twin, 100000, random2), ==, 0);
	g_assert_cmpuint(lf_faction_table_advance(table, 100000 + 10080 * 2, random), ==, 2);
	g_assert_cmpuint(lf_faction_table_advance(twin, 100000 + 10080 * 2, random2), ==, 2);
	ids = lf_faction_table_get_ids(table);
	for (i = 0; i < ids->len; i++) {
		gint id;
		gint power;

		id = g_array_index(ids, gint, i);
		power = lf_faction_table_get_power(table, id);
		if (id == LF_TM6S_REALM)
			continue;
		g_assert_cmpint(power, ==, lf_faction_table_get_power(twin, id));
		if (lf_faction_table_get_faction_type(table, id) == LF_FACTION_TYPE_GROUP &&
		    id != LF_TM6S_GENERIC_ORDER) {
			g_assert_cmpint(power, >=, 1);
			g_assert_cmpint(power, <=, 100);
		}
	}
	/* the god takes no part */
	g_assert_cmpint(lf_faction_table_get_power(table, LF_TM6S_DEITY), ==, 0);
	/* a long stretch crosses relation updates too */
	g_assert_cmpuint(lf_faction_table_advance(table, 100000 + 10080 * 2 + 54720 * 3, random), >,
	                 0);
	(void)events;
	/* going back in time (a load) only resets the bookkeeping */
	g_assert_cmpuint(lf_faction_table_advance(table, 10, random), ==, 0);
}

static guint politics_count;

static void
on_politics(
	LfFactionTable *table,
	const gchar    *event,
	gint            faction,
	gint            other,
	gpointer        user_data
){
	(void)table;
	(void)faction;
	(void)other;
	(void)user_data;
	g_assert_nonnull(event);
	politics_count++;
}

static void
test_politics_signal(void)
{
	g_autoptr(LfFactionTable) table = NULL;
	g_autoptr(LfRandom) random = NULL;

	table = society_table(NULL);
	g_signal_connect(table, "politics", G_CALLBACK(on_politics), NULL);
	random = lf_random_new(5);
	politics_count = 0;
	lf_faction_table_advance(table, 1, random);
	/* 30 relation updates: something happens */
	lf_faction_table_advance(table, 54720u * 30u, random);
	g_assert_cmpuint(politics_count, >, 0);
}

static void
test_faction_legal_and_saves(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfFactionTable) table = NULL;
	g_autoptr(LfFactionTable) other = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	RepLog log;

	memset(&log, 0, sizeof(log));
	hooks = lf_hook_bus_new();
	lf_hook_bus_connect(hooks, LF_HOOK_REPUTATION_CHANGED, on_reputation, &log, NULL, 0);
	table = society_table(hooks);

	/* the legal store */
	g_assert_cmpint(lf_faction_table_change_legal_reputation(table, 3, -30, "crime"), ==, -30);
	g_assert_cmpint(lf_faction_table_change_legal_reputation(table, 3, -300, "crime"), ==,
	                LF_REPUTATION_MIN);
	g_assert_cmpint(lf_faction_table_get_legal_reputation(table, 3), ==, LF_REPUTATION_MIN);
	g_assert_cmpint(lf_faction_table_get_legal_reputation(table, 99), ==, 0);
	g_assert_cmpint(lf_faction_table_change_legal_reputation(table, -1, 5, NULL), ==, 0);
	g_assert_cmpuint(log.legal, ==, 2);

	/* a round trip keeps reputations, flags, politics and the legal store */
	lf_faction_table_change_reputation(table, LF_TM6S_MAGES, 12, FALSE, NULL);
	lf_faction_table_set_flag(table, LF_TM6S_HIRCINE, 0x40, TRUE);
	lf_faction_table_change_power(table, LF_TM6S_FIGHTERS, 7);
	lf_faction_table_start_allies(table, LF_TM6S_REALM, 2, LF_TM6S_ORDER);
	state = lf_faction_table_save_state(table);
	other = society_table(NULL);
	g_assert_true(lf_faction_table_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_faction_table_get_reputation(other, LF_TM6S_MAGES), ==, 12);
	g_assert_true(lf_faction_table_get_flag(other, LF_TM6S_HIRCINE, 0x40));
	g_assert_cmpint(lf_faction_table_get_power(other, LF_TM6S_FIGHTERS), ==, 47);
	g_assert_true(lf_faction_table_is_ally(other, LF_TM6S_ORDER, LF_TM6S_REALM));
	g_assert_cmpint(lf_faction_table_get_legal_reputation(other, 3), ==, LF_REPUTATION_MIN);

	/* a reset forgets */
	lf_faction_table_reset(other);
	g_assert_cmpint(lf_faction_table_get_reputation(other, LF_TM6S_MAGES), ==, 0);
	g_assert_cmpint(lf_faction_table_get_legal_reputation(other, 3), ==, 0);

	/* bad states leave the table reset */
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(99));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_faction_table_restore_state(other, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(1));
	g_variant_builder_add(&builder, "{sv}", "factions", g_variant_new_string("nonsense"));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_faction_table_restore_state(other, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new_string("not a dict"));
	g_assert_false(lf_faction_table_restore_state(other, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_free(log.last_reason);
}

/* --- guilds --- */

static void
test_guild_resolution(void)
{
	g_autoptr(LfFactionTable) table = NULL;
	g_autoptr(LfGuildManager) guilds = NULL;
	g_autoptr(LfFactionTable) shared = NULL;
	g_autoptr(LfGuildManager) shared_guilds = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFactionFile) file = NULL;
	g_autoptr(GArray) services = NULL;
	LfGuild *guild;

	table = society_table(NULL);
	guilds = lf_guild_manager_new(table, NULL);

	guild = lf_guild_manager_get_guild(guilds, LF_TM6S_FIGHTERS);
	g_assert_nonnull(guild);
	g_assert_cmpint(lf_guild_get_kind(guild), ==, LF_GUILD_KIND_FIGHTERS_GUILD);
	g_assert_cmpint(lf_guild_get_faction_id(guild), ==, LF_TM6S_FIGHTERS);
	/* the same object for the guild's service people */
	g_assert_true(lf_guild_manager_get_guild(guilds, LF_TM6S_FIGHTER_TRAIN) == guild);
	g_assert_true(lf_guild_manager_get_guild(guilds, LF_TM6S_FIGHTER_QUEST) == guild);
	g_assert_cmpint(lf_guild_get_faction_id(lf_guild_manager_get_guild(guilds, LF_TM6S_MAGE_QUEST)),
	                ==, LF_TM6S_MAGES);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, LF_TM6S_THIEVES), ==,
	                LF_GUILD_KIND_THIEVES_GUILD);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, LF_TM6S_BROTHERHOOD), ==,
	                LF_GUILD_KIND_DARK_BROTHERHOOD);
	/* a god (by its first child) and its temple are one temple */
	guild = lf_guild_manager_get_guild(guilds, LF_TM6S_DEITY);
	g_assert_nonnull(guild);
	g_assert_cmpint(lf_guild_get_kind(guild), ==, LF_GUILD_KIND_TEMPLE);
	g_assert_cmpint(lf_guild_get_faction_id(guild), ==, LF_TM6S_DEITY);
	g_assert_true(lf_guild_manager_get_guild(guilds, LF_TM6S_TEMPLE) == guild);
	g_assert_true(lf_guild_manager_get_guild(guilds, LF_TM6S_TEMPLE_TRAIN) == guild);
	/* generic temple people: a temple, but which one the hall says */
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, LF_TM6S_TEMPLE_HEALERS), ==,
	                LF_GUILD_KIND_TEMPLE);
	g_assert_null(lf_guild_manager_get_guild(guilds, LF_TM6S_TEMPLE_HEALERS));
	g_assert_cmpint(lf_guild_manager_get_hall_faction(guilds, LF_TM6S_TEMPLE_HEALERS,
	                                                  LF_TM6S_DEITY), ==, LF_TM6S_DEITY);
	g_assert_cmpint(lf_guild_manager_get_hall_faction(guilds, LF_TM6S_FIGHTER_TRAIN, 0), ==,
	                LF_TM6S_FIGHTER_TRAIN);
	g_assert_null(lf_guild_manager_get_guild(guilds, LF_TM6S_GENERIC_TEMPLE));
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, LF_TM6S_ORDER), ==,
	                LF_GUILD_KIND_KNIGHTLY_ORDER);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, LF_TM6S_ORDER_SMITH), ==,
	                LF_GUILD_KIND_KNIGHTLY_ORDER);
	g_assert_null(lf_guild_manager_get_guild(guilds, LF_TM6S_ORDER_SMITH));
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, LF_TM6S_COVEN), ==,
	                LF_GUILD_KIND_WITCHES_COVEN);
	g_assert_null(lf_guild_manager_get_guild(guilds, LF_TM6S_SHOPS));
	g_assert_null(lf_guild_manager_get_guild(guilds, LF_TM6S_REALM));
	g_assert_null(lf_guild_manager_get_guild(guilds, 0));

	/* the NPC services */
	services = lf_guild_manager_get_npc_services(guilds, LF_TM6S_FIGHTER_TRAIN);
	g_assert_cmpuint(services->len, ==, 1);
	g_assert_cmpint(g_array_index(services, LfGuildService, 0), ==, LF_GUILD_SERVICE_TRAINING);
	g_clear_pointer(&services, g_array_unref);
	services = lf_guild_manager_get_npc_services(guilds, LF_TM6S_COVEN);
	g_assert_cmpuint(services->len, ==, 2);
	g_assert_cmpint(g_array_index(services, LfGuildService, 0), ==, LF_GUILD_SERVICE_DAEDRA_SUMMONING);
	g_clear_pointer(&services, g_array_unref);
	services = lf_guild_manager_get_npc_services(guilds, LF_TM6S_REALM);
	g_assert_cmpuint(services->len, ==, 0);

	/* the shared M6 fixture: guild groups without the classic ids */
	bytes = lf_tm6_faction_txt();
	file = lf_faction_file_new_from_bytes(bytes, NULL);
	shared = lf_faction_table_new(file, NULL);
	shared_guilds = lf_guild_manager_new(shared, NULL);
	g_assert_cmpint(lf_guild_get_faction_id(lf_guild_manager_get_guild(shared_guilds,
	                LF_TM6_FACTION_SWORDS)), ==, LF_TM6_FACTION_SWORDS);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(shared_guilds, LF_TM6_FACTION_SPARKS), ==,
	                LF_GUILD_KIND_MAGES_GUILD);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(shared_guilds, LF_TM6_FACTION_TEMPLE), ==,
	                LF_GUILD_KIND_TEMPLE);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(shared_guilds, LF_TM6_FACTION_THIEVES), ==,
	                LF_GUILD_KIND_THIEVES_GUILD);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(shared_guilds, LF_TM6_FACTION_MERCHANTS), ==,
	                LF_GUILD_KIND_NONE);
}

static void
test_guild_rules(void)
{
	g_autoptr(LfGuild) fighters = NULL;
	g_autoptr(LfGuild) mages = NULL;
	g_autoptr(LfGuild) temple = NULL;
	g_autoptr(LfGuild) order = NULL;
	g_autoptr(LfGuild) thieves = NULL;
	g_autoptr(GArray) skills = NULL;

	fighters = lf_guild_new(LF_GUILD_KIND_FIGHTERS_GUILD, 41);
	g_assert_false(lf_guild_is_member(fighters));
	g_assert_cmpint(lf_guild_get_rank(fighters), ==, -1);
	g_assert_cmpint(lf_guild_get_required_reputation(fighters, 3), ==, 30);
	g_assert_cmpint(lf_guild_get_required_reputation(fighters, 99), ==, 0);
	g_assert_true(lf_guild_offers_service(fighters, LF_GUILD_SERVICE_REPAIR));
	g_assert_false(lf_guild_offers_service(fighters, LF_GUILD_SERVICE_TELEPORT));
	g_assert_false(lf_guild_can_access_service(fighters, LF_GUILD_SERVICE_TRAINING));
	g_assert_true(lf_guild_can_access_service(fighters, LF_GUILD_SERVICE_QUESTS));
	g_assert_cmpint(lf_guild_get_training_price(fighters, 3), ==, 1200);
	g_assert_cmpint(lf_guild_alter_reward(fighters, 1000), ==, 1000);
	g_assert_false(lf_guild_can_rest(fighters));
	skills = lf_guild_get_training_skills(fighters);
	g_assert_cmpuint(skills->len, ==, 11);
	g_clear_pointer(&skills, g_array_unref);
	skills = lf_guild_get_guild_skills(fighters);
	g_assert_cmpuint(skills->len, ==, 7);
	g_clear_pointer(&skills, g_array_unref);
	g_assert_cmpint(lf_guild_get_training_max(fighters, LF_SKILL_AXE), ==, 50);

	mages = lf_guild_new(LF_GUILD_KIND_MAGES_GUILD, 40);
	g_assert_cmpint(lf_guild_get_service_rank(mages, LF_GUILD_SERVICE_TELEPORT), ==, 8);
	g_assert_cmpint(lf_guild_get_service_rank(mages, LF_GUILD_SERVICE_IDENTIFY), ==, -1);
	g_assert_cmpint(lf_guild_get_service_rank(mages, LF_GUILD_SERVICE_REPAIR), ==,
	                LF_GUILD_RANK_NEVER);
	g_assert_true(lf_guild_can_access_service(mages, LF_GUILD_SERVICE_BUY_SPELLS_MAGES));
	g_assert_false(lf_guild_can_access_service(mages, LF_GUILD_SERVICE_MAKE_SPELLS));

	temple = lf_guild_new(LF_GUILD_KIND_TEMPLE, 21);
	g_assert_true(lf_guild_can_access_service(temple, LF_GUILD_SERVICE_TRAINING));
	g_assert_true(lf_guild_can_access_service(temple, LF_GUILD_SERVICE_CURE_DISEASE));
	g_assert_false(lf_guild_free_healing(temple));
	g_assert_cmpint(lf_guild_reduced_cure_cost(temple, 1000), ==, 1000);
	g_assert_cmpint(lf_guild_get_service_rank(temple, LF_GUILD_SERVICE_BUY_SOULGEMS), ==, 4);
	skills = lf_guild_get_training_skills(temple);
	g_assert_cmpuint(skills->len, ==, 9);
	g_clear_pointer(&skills, g_array_unref);

	/* Kynareth's temple lengthens a member's deep breath (the movement's
	 * deep breath asks every membership); not a member: unchanged */
	{
		g_autoptr(LfGuild) kynareth = NULL;

		kynareth = lf_guild_new(LF_GUILD_KIND_TEMPLE, 35);
		g_assert_cmpint(lf_guild_deep_breath(kynareth, 20), ==, 20);
		g_assert_cmpint(lf_guild_deep_breath(temple, 20), ==, 20);
	}

	/* a temple of a deity the table does not know uses the default row */
	{
		g_autoptr(LfGuild) other = NULL;

		other = lf_guild_new(LF_GUILD_KIND_TEMPLE, 204);
		g_assert_cmpint(lf_guild_get_service_rank(other, LF_GUILD_SERVICE_BUY_POTIONS), ==, 2);
	}

	order = lf_guild_new(LF_GUILD_KIND_KNIGHTLY_ORDER, 368);
	g_assert_false(lf_guild_free_tavern_rooms(order, 0));
	skills = lf_guild_get_training_skills(order);
	g_assert_cmpuint(skills->len, ==, 0);

	thieves = lf_guild_new(LF_GUILD_KIND_THIEVES_GUILD, 42);
	g_assert_cmpint(lf_guild_calculate_rank(thieves, NULL, -50), ==, 0);
	g_assert_cmpint(lf_guild_calculate_rank(fighters, NULL, -50), ==, -1);
	g_assert_cmpint(lf_guild_calculate_rank(fighters, NULL, 50), ==, -1);
	g_assert_false(lf_guild_is_eligible(fighters, NULL, 50));
	g_assert_null(lf_guild_get_rank_title(fighters, 0));
}

/* --- a session with the society data --- */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfEntity  *player;
} Soc;

static void
soc_setup(
	Soc           *t,
	gconstpointer  data
){
	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_society_data(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	t->player = LF_ENTITY(lf_session_get_player(t->session));
	g_assert_nonnull(t->player);
}

static void
soc_teardown(
	Soc           *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

/* gives the player the skills of a rank: two guild skills at @value */
static void
train_player(
	Soc     *t,
	LfSkill  first,
	LfSkill  second,
	gint     value
){
	lf_entity_set_skill(t->player, first, value);
	lf_entity_set_skill(t->player, second, value);
}

/* restores a membership at @rank (the quickest way to a rank) */
static void
set_member(
	LfGuildManager *guilds,
	gint            faction,
	gint            rank,
	guint32         last_change
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) previous = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	GVariantBuilder memberships;
	GVariantIter iter;
	gint f;
	gint r;
	gint64 l;
	g_autoptr(GVariant) old = NULL;

	previous = lf_guild_manager_save_state(guilds);
	old = g_variant_lookup_value(previous, "memberships", G_VARIANT_TYPE("a(iix)"));
	g_variant_builder_init(&memberships, G_VARIANT_TYPE("a(iix)"));
	g_variant_iter_init(&iter, old);
	while (g_variant_iter_next(&iter, "(iix)", &f, &r, &l)) {
		if (lf_guild_manager_get_guild_kind(guilds, f) != lf_guild_manager_get_guild_kind(guilds, faction))
			g_variant_builder_add(&memberships, "(iix)", f, r, l);
	}
	g_variant_builder_add(&memberships, "(iix)", faction, rank, (gint64)last_change);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(1));
	g_variant_builder_add(&builder, "{sv}", "memberships", g_variant_builder_end(&memberships));
	state = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_true(lf_guild_manager_restore_state(guilds, state, &error));
	g_assert_no_error(error);
}

static guint joined_count;
static guint promoted_count;
static gint promoted_rank;

static gboolean
on_joined(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	joined_count++;
	g_assert_cmpint(lf_hook_event_get_int(event, "rank", -1), ==, 0);
	g_assert_nonnull(lf_hook_event_get_string(event, "guild"));
	return FALSE;
}

static gboolean
on_promoted(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	promoted_count++;
	promoted_rank = lf_hook_event_get_int(event, "rank", -1);
	return FALSE;
}

static void
test_joining(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;
	LfFactionTable *factions;
	g_autoptr(GArray) memberships = NULL;

	(void)data;
	guilds = lf_session_get_guilds(t->session);
	factions = lf_session_get_factions(t->session);
	joined_count = 0;
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_FACTION_JOINED, on_joined, NULL, NULL, 0);

	/* weak skills: refused, with the reason */
	train_player(t, LF_SKILL_AXE, LF_SKILL_ARCHERY, 1);
	lf_entity_set_skill(t->player, LF_SKILL_LONG_BLADE, 1);
	lf_entity_set_skill(t->player, LF_SKILL_SHORT_BLADE, 1);
	lf_entity_set_skill(t->player, LF_SKILL_BLUNT_WEAPON, 1);
	lf_entity_set_skill(t->player, LF_SKILL_GIANTISH, 1);
	lf_entity_set_skill(t->player, LF_SKILL_ORCISH, 1);
	g_assert_false(lf_guild_manager_can_join(guilds, t->session, LF_TM6S_FIGHTERS, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "skills"));
	g_clear_error(&error);

	/* a bad reputation */
	train_player(t, LF_SKILL_AXE, LF_SKILL_ARCHERY, 30);
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, -5, NULL);
	g_assert_false(lf_guild_manager_join(guilds, t->session, LF_TM6S_FIGHTERS, &error));
	g_assert_nonnull(strstr(error->message, "reputation"));
	g_clear_error(&error);
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, 0, NULL);

	/* joining */
	g_assert_true(lf_guild_manager_join(guilds, t->session, LF_TM6S_FIGHTERS, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(joined_count, ==, 1);
	g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
	g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTER_TRAIN));
	g_assert_cmpint(lf_guild_manager_get_rank(guilds, LF_TM6S_FIGHTERS), ==, 0);
	g_assert_false(lf_guild_manager_join(guilds, t->session, LF_TM6S_FIGHTERS, &error));
	g_assert_nonnull(strstr(error->message, "already"));
	g_clear_error(&error);
	memberships = lf_guild_manager_get_memberships(guilds);
	g_assert_cmpuint(memberships->len, ==, 1);
	g_assert_true(lf_guild_manager_get_membership(guilds, LF_GUILD_KIND_FIGHTERS_GUILD) ==
	              lf_guild_manager_get_guild(guilds, LF_TM6S_FIGHTERS));

	/* the thieves and covens are not joined by asking; nor is a non-guild */
	g_assert_false(lf_guild_manager_can_join(guilds, t->session, LF_TM6S_THIEVES, &error));
	g_clear_error(&error);
	g_assert_false(lf_guild_manager_can_join(guilds, t->session, LF_TM6S_COVEN, &error));
	g_clear_error(&error);
	g_assert_false(lf_guild_manager_can_join(guilds, t->session, LF_TM6S_REALM, &error));
	g_clear_error(&error);

	/* an enemy of a guild the player belongs to refuses */
	lf_faction_table_start_enemies(factions, LF_TM6S_MAGES, 0, LF_TM6S_FIGHTERS);
	train_player(t, LF_SKILL_DESTRUCTION, LF_SKILL_ALTERATION, 30);
	g_assert_false(lf_guild_manager_can_join(guilds, t->session, LF_TM6S_MAGES, &error));
	g_assert_nonnull(strstr(error->message, "member of"));
	g_clear_error(&error);
	lf_faction_table_end_enemies(factions, LF_TM6S_MAGES, LF_TM6S_FIGHTERS);
	g_assert_true(lf_guild_manager_join(guilds, t->session, LF_TM6S_MAGES, &error));

	/* leaving */
	g_assert_true(lf_guild_manager_leave(guilds, LF_TM6S_MAGES, FALSE));
	g_assert_false(lf_guild_manager_leave(guilds, LF_TM6S_MAGES, FALSE));
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_MAGES));

	/* the rank titles come from FALL.EXE's name pool */
	lf_guild_manager_update(guilds, t->session);
	{
		g_autofree gchar *expected = lf_tm6_society_pool_word(62);

		g_assert_cmpstr(lf_guild_manager_get_rank_title(guilds, LF_TM6S_FIGHTERS), ==, expected);
	}
	g_assert_null(lf_guild_manager_get_rank_title(guilds, LF_TM6S_MAGES));

	/* a new game forgets */
	lf_guild_manager_reset(guilds);
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
}

static void
test_rank_checks(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;
	LfFactionTable *factions;
	LfWorldTime *clock;
	guint32 now;

	(void)data;
	guilds = lf_session_get_guilds(t->session);
	factions = lf_session_get_factions(t->session);
	clock = lf_session_get_world_time(t->session);
	promoted_count = 0;
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_GUILD_PROMOTED, on_promoted, NULL, NULL, 0);

	train_player(t, LF_SKILL_AXE, LF_SKILL_ARCHERY, 40);
	g_assert_true(lf_guild_manager_join(guilds, t->session, LF_TM6S_FIGHTERS, &error));
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, 25, NULL);

	/* nothing before 28 days */
	g_assert_cmpuint(lf_guild_manager_update(guilds, t->session), ==, 0);
	lf_world_time_raise_time(clock, 27.0 * 86400.0);
	g_assert_cmpuint(lf_guild_manager_update(guilds, t->session), ==, 0);
	/* then a promotion to the rank the reputation and skills allow */
	lf_world_time_raise_time(clock, 2.0 * 86400.0);
	g_assert_cmpuint(lf_guild_manager_update(guilds, t->session), ==, 1);
	g_assert_cmpuint(promoted_count, ==, 1);
	g_assert_cmpint(promoted_rank, ==, 2);
	g_assert_cmpint(lf_guild_manager_get_rank(guilds, LF_TM6S_FIGHTERS), ==, 2);
	now = lf_world_time_to_classic(clock);
	g_assert_cmpuint(lf_guild_get_last_rank_change(lf_guild_manager_get_guild(guilds,
	                 LF_TM6S_FIGHTERS)), ==, now);

	/* a fallen reputation: demotion, then expulsion */
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, 5, NULL);
	lf_world_time_raise_time(clock, 29.0 * 86400.0);
	g_assert_cmpuint(lf_guild_manager_update(guilds, t->session), ==, 1);
	g_assert_cmpint(lf_guild_manager_get_rank(guilds, LF_TM6S_FIGHTERS), ==, 0);
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, -1, NULL);
	lf_world_time_raise_time(clock, 29.0 * 86400.0);
	g_assert_cmpuint(lf_guild_manager_update(guilds, t->session), ==, 1);
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));

	/* the thieves never expel */
	set_member(guilds, LF_TM6S_THIEVES, 1, 0);
	lf_faction_table_set_reputation(factions, LF_TM6S_THIEVES, -50, NULL);
	g_assert_cmpuint(lf_guild_manager_update(guilds, t->session), ==, 1);
	g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_THIEVES));
	g_assert_cmpint(lf_guild_manager_get_rank(guilds, LF_TM6S_THIEVES), ==, 0);
}

static void
test_initiation(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(LfHookEvent) failed = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;

	(void)data;
	guilds = lf_session_get_guilds(t->session);

	/* a failed initiation does nothing */
	failed = lf_hook_event_new(LF_HOOK_QUEST_ENDED);
	lf_hook_event_set_string(failed, "quest", "L0A01L00");
	lf_hook_event_set_boolean(failed, "success", FALSE);
	lf_hook_bus_emit(t->world.hooks, failed);
	lf_guild_manager_update(guilds, t->session);
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_BROTHERHOOD));

	/* a won one waits for the next update; it survives a save */
	event = lf_hook_event_new(LF_HOOK_QUEST_ENDED);
	lf_hook_event_set_string(event, "quest", "O0A0AL00");
	lf_hook_event_set_boolean(event, "success", TRUE);
	lf_hook_bus_emit(t->world.hooks, event);
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_THIEVES));
	state = lf_guild_manager_save_state(guilds);
	lf_guild_manager_reset(guilds);
	g_assert_true(lf_guild_manager_restore_state(guilds, state, &error));
	lf_guild_manager_update(guilds, t->session);
	g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_THIEVES));
}

static void
test_services(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;

	(void)data;
	guilds = lf_session_get_guilds(t->session);

	/* visitors */
	g_assert_true(lf_guild_manager_check_service(guilds, t->session, LF_TM6S_MAGES,
	                                             LF_GUILD_SERVICE_IDENTIFY, &error));
	g_assert_false(lf_guild_manager_check_service(guilds, t->session, LF_TM6S_MAGES,
	                                              LF_GUILD_SERVICE_MAKE_SPELLS, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "members"));
	g_clear_error(&error);
	g_assert_true(lf_guild_manager_check_service(guilds, t->session, LF_TM6S_TEMPLE,
	                                             LF_GUILD_SERVICE_TRAINING, &error));
	/* without a guild: the non-member's services */
	g_assert_true(lf_guild_manager_check_service(guilds, t->session, LF_TM6S_REALM,
	                                             LF_GUILD_SERVICE_IDENTIFY, &error));
	g_assert_false(lf_guild_manager_check_service(guilds, t->session, LF_TM6S_REALM,
	                                              LF_GUILD_SERVICE_TELEPORT, &error));
	g_clear_error(&error);

	/* members by rank */
	set_member(guilds, LF_TM6S_MAGES, 0, 0);
	g_assert_true(lf_guild_manager_check_service(guilds, t->session, LF_TM6S_MAGE_QUEST,
	                                             LF_GUILD_SERVICE_MAKE_SPELLS, &error));
	g_assert_false(lf_guild_manager_check_service(guilds, t->session, LF_TM6S_MAGES,
	                                              LF_GUILD_SERVICE_BUY_MAGIC_ITEMS, &error));
	g_assert_nonnull(strstr(error->message, "rank"));
	g_clear_error(&error);
	g_assert_false(lf_guild_manager_check_service(guilds, t->session, LF_TM6S_MAGES,
	                                              LF_GUILD_SERVICE_REPAIR, &error));
	g_clear_error(&error);

	/* training prices and skills */
	g_assert_cmpint(lf_guild_manager_get_training_price(guilds, t->session, LF_TM6S_MAGES), ==,
	                100 * lf_entity_get_level(t->player));
	g_assert_cmpint(lf_guild_manager_get_training_price(guilds, t->session, LF_TM6S_FIGHTERS),
	                ==, 400 * lf_entity_get_level(t->player));
	{
		g_autoptr(GArray) skills = NULL;

		skills = lf_guild_manager_get_training_skills(guilds, LF_TM6S_TEMPLE_TRAIN);
		g_assert_cmpuint(skills->len, ==, 9);
	}
}

static void
test_temple_services(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;
	LfFactionTable *factions;
	LfEffectManager *effects;
	g_autoptr(LfEffectBundle) disease = NULL;
	gint price;
	gint gold;
	guint visit;

	(void)data;
	guilds = lf_session_get_guilds(t->session);
	factions = lf_session_get_factions(t->session);
	effects = lf_entity_get_effects(t->player);

	/* not diseased */
	g_assert_cmpint(lf_guild_manager_get_cure_price(guilds, t->session, LF_TM6S_DEITY, 10), ==, -1);
	g_assert_false(lf_guild_manager_cure(guilds, t->session, LF_TM6S_DEITY, 10, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* a disease: a price by the temple's quality; Arkay's members pay less */
	disease = lf_effect_manager_create_disease(effects, LF_DISEASE_PLAGUE);
	g_assert_nonnull(lf_effect_manager_assign_bundle(effects, disease, LF_ASSIGN_FLAGS_NONE));
	g_assert_cmpuint(lf_effect_manager_count_bundles(effects, LF_BUNDLE_TYPE_DISEASE), ==, 1);
	price = lf_guild_manager_get_cure_price(guilds, t->session, LF_TM6S_DEITY, 10);
	g_assert_cmpint(price, >, 0);
	g_assert_cmpint(lf_guild_manager_get_cure_price(guilds, t->session, LF_TM6S_DEITY, 20), >, price);
	/* (the rank check is not due: the change is today) */
	set_member(guilds, LF_TM6S_DEITY, 5,
	           lf_world_time_to_classic(lf_session_get_world_time(t->session)));
	g_assert_cmpint(lf_guild_manager_get_cure_price(guilds, t->session, LF_TM6S_DEITY, 10), <, price);
	price = lf_guild_manager_get_cure_price(guilds, t->session, LF_TM6S_DEITY, 10);

	lf_entity_set_gold(t->player, 0);
	g_assert_false(lf_guild_manager_cure(guilds, t->session, LF_TM6S_DEITY, 10, &error));
	g_assert_nonnull(strstr(error->message, "gold"));
	g_clear_error(&error);
	lf_entity_set_gold(t->player, price + 7);
	g_assert_true(lf_guild_manager_cure(guilds, t->session, LF_TM6S_DEITY, 10, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 7);
	g_assert_cmpuint(lf_effect_manager_count_bundles(effects, LF_BUNDLE_TYPE_DISEASE), ==, 0);

	/* free healing at the healing rank (Arkay: 0) */
	lf_entity_set_health(t->player, 1);
	visit = lf_guild_manager_visit(guilds, t->session, LF_TM6S_TEMPLE);
	g_assert_true((visit & LF_GUILD_VISIT_HEALED) != 0);
	g_assert_cmpint(lf_entity_get_health(t->player), ==, lf_entity_get_max_health(t->player));
	lf_guild_manager_restore_attributes(guilds, t->session);

	/* donations */
	g_assert_false(lf_guild_manager_donate(guilds, t->session, LF_TM6S_TEMPLE, 0, &error));
	g_clear_error(&error);
	g_assert_false(lf_guild_manager_donate(guilds, t->session, LF_TM6S_TEMPLE, 1000, &error));
	g_assert_nonnull(strstr(error->message, "gold"));
	g_clear_error(&error);
	lf_entity_set_gold(t->player, 100000);
	gold = 100000;
	g_assert_true(lf_guild_manager_donate(guilds, t->session, LF_TM6S_TEMPLE, 50000, &error));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, gold - 50000);
	/* 2 x 50000 / 1 + 1: certain */
	g_assert_cmpint(lf_faction_table_get_reputation(factions, LF_TM6S_DEITY), ==, 1);
}

static void
test_summoning(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *quest = NULL;
	gchar *first_quest;
	LfGuildManager *guilds;
	LfFactionTable *factions;
	LfWorldTime *clock;
	gint daedra;
	gint cost;
	gint result;
	gint first;

	(void)data;
	guilds = lf_session_get_guilds(t->session);
	factions = lf_session_get_factions(t->session);
	clock = lf_session_get_world_time(t->session);

	/* the Glenmoril witches always call the prince of hunts */
	g_assert_true(lf_guild_manager_get_summoning(guilds, t->session, LF_TM6S_COVEN, &daedra, &cost));
	g_assert_cmpint(daedra, ==, LF_TM6S_HIRCINE);
	g_assert_cmpint(cost, ==, 200000 - 10 * 1000);

	/* another coven: one prince per day */
	g_assert_true(lf_guild_manager_get_summoning(guilds, t->session, LF_TM6S_COVEN2, &first, NULL));
	g_assert_true(lf_guild_manager_get_summoning(guilds, t->session, LF_TM6S_COVEN2, &daedra, NULL));
	g_assert_cmpint(first, ==, daedra);

	/* a temple only on a summoning day: day 155 is the prince of hunts' */
	lf_world_time_set(clock, 405, 0, 1, 12, 0, 0.0);
	g_assert_false(lf_guild_manager_get_summoning(guilds, t->session, LF_TM6S_TEMPLE, &daedra, NULL));
	g_assert_cmpint(lf_guild_manager_summon(guilds, t->session, LF_TM6S_TEMPLE, NULL, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_world_time_set(clock, 405, 5, 4, 12, 0, 0.0);
	g_assert_cmpint((gint)lf_world_time_get_day_of_year(clock), ==, 155);
	g_assert_true(lf_guild_manager_get_summoning(guilds, t->session, LF_TM6S_TEMPLE, &daedra, &cost));
	g_assert_cmpint(daedra, ==, LF_TM6S_HIRCINE);

	/* not enough gold */
	lf_entity_set_gold(t->player, 10);
	g_assert_cmpint(lf_guild_manager_summon(guilds, t->session, LF_TM6S_COVEN, NULL, &error), ==, -1);
	g_assert_nonnull(strstr(error->message, "gold"));
	g_clear_error(&error);

	/* a prince who likes the player comes and offers a quest once */
	lf_faction_table_set_reputation(factions, LF_TM6S_HIRCINE, 100, NULL);
	lf_faction_table_set_reputation(factions, LF_TM6S_SHEOGORATH, 100, NULL);
	lf_entity_set_gold(t->player, 1000000);
	result = lf_guild_manager_summon(guilds, t->session, LF_TM6S_COVEN, &quest, &error);
	g_assert_no_error(error);
	g_assert_cmpint(result, ==, LF_GUILD_SUMMON_QUEST);
	g_assert_nonnull(quest);
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 1000000 - (200000 - 10 * 1000));
	first_quest = g_steal_pointer(&quest);
	/* summoned before: no second quest from the same prince (Sheogorath
	 * steps in one time in twenty, on either summoning, with his own) */
	result = lf_guild_manager_summon(guilds, t->session, LF_TM6S_COVEN, &quest, &error);
	g_assert_cmpint(result, !=, LF_GUILD_SUMMON_FAILED);
	if (result == LF_GUILD_SUMMON_QUEST) {
		g_assert_nonnull(quest);
		g_assert_cmpstr(quest, !=, first_quest);
		g_assert_true(g_strcmp0(quest, "60C00Y00") == 0 || g_strcmp0(first_quest, "60C00Y00") == 0);
	}
	g_clear_pointer(&quest, g_free);
	g_clear_pointer(&first_quest, g_free);

	/* a prince who hates the player stays away; a coven's failure calls foes */
	lf_faction_table_set_reputation(factions, LF_TM6S_HIRCINE, -100, NULL);
	lf_faction_table_set_reputation(factions, LF_TM6S_SHEOGORATH, -100, NULL);
	result = lf_guild_manager_summon(guilds, t->session, LF_TM6S_COVEN, NULL, &error);
	g_assert_cmpint(result, ==, LF_GUILD_SUMMON_FAILED);
}

static void
test_teleport_and_knights(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) armor = NULL;
	LfGuildManager *guilds;

	(void)data;
	guilds = lf_session_get_guilds(t->session);

	/* teleportation needs the Mages Guild's eighth rank */
	g_assert_false(lf_guild_manager_teleport(guilds, t->session, LF_TM6S_MAGES, NULL,
	                                         LF_TS_TOWN_NAME, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	set_member(guilds, LF_TM6S_MAGES, 8, 0);
	g_assert_false(lf_guild_manager_teleport(guilds, t->session, LF_TM6S_MAGES, NULL,
	                                         "Nowhere At All", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_guild_manager_teleport(guilds, t->session, LF_TM6S_MAGES, NULL,
	                                        LF_TS_TOWN_NAME, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(lf_session_get_world(t->session))),
	                ==, LF_TS_TOWN_NAME);

	/* the knights: armor once per rank, a house at the top */
	g_assert_null(lf_guild_manager_offer_armor(guilds, t->session, LF_TM6S_ORDER, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	set_member(guilds, LF_TM6S_ORDER, 1, 0);
	armor = lf_guild_manager_offer_armor(guilds, t->session, LF_TM6S_ORDER, &error);
	g_assert_no_error(error);
	g_assert_nonnull(armor);
	{
		g_assert_cmpuint(armor->len, >=, 3);
		g_assert_cmpuint(armor->len, <=, 6);
		g_assert_true(lf_guild_manager_take_armor(guilds, t->session, LF_TM6S_ORDER,
		                                          LF_ITEM(g_ptr_array_index(armor, 0)), &error));
		g_assert_false(lf_guild_manager_take_armor(guilds, t->session, LF_TM6S_ORDER,
		                                           LF_ITEM(g_ptr_array_index(armor, 1)), &error));
		g_clear_error(&error);
		g_assert_null(lf_guild_manager_offer_armor(guilds, t->session, LF_TM6S_ORDER, &error));
		g_assert_nonnull(strstr(error->message, "already"));
	}
	g_clear_error(&error);
	g_assert_false(lf_guild_manager_receive_house(guilds, t->session, LF_TM6S_ORDER, &error));
	g_assert_nonnull(strstr(error->message, "highest rank"));
	g_clear_error(&error);

	/* the knights' flags survive a save */
	{
		g_autoptr(GVariant) state = NULL;

		state = lf_guild_manager_save_state(guilds);
		lf_guild_manager_reset(guilds);
		g_assert_true(lf_guild_manager_restore_state(guilds, state, &error));
		g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_ORDER));
		g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_MAGES));
		g_assert_cmpint(lf_guild_manager_get_rank(guilds, LF_TM6S_MAGES), ==, 8);
	}
}

/* one offer at a debug seed, before anything else draws from GRand */
static void
offer_armor_count(
	gint  seed,
	guint expect
){
	Soc t;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) armor = NULL;
	LfGuildManager *guilds;

	lf_ts_world_setup(&t.world);
	g_object_set(t.world.config, "debug-seed", seed, NULL);
	lf_tm_add_m3_data(t.world.arena2);
	lf_tm6_add_society_data(t.world.arena2);
	t.session = lf_ts_world_new_session(&t.world);
	t.player = LF_ENTITY(lf_session_get_player(t.session));
	g_assert_nonnull(t.player);
	guilds = lf_session_get_guilds(t.session);
	set_member(guilds, LF_TM6S_ORDER, 1, 0);
	armor = lf_guild_manager_offer_armor(guilds, t.session, LF_TM6S_ORDER, &error);
	g_assert_no_error(error);
	g_assert_nonnull(armor);
	g_assert_cmpuint(armor->len, ==, expect);
	g_clear_object(&t.session);
	lf_ts_world_teardown(&t.world);
}

static void
test_knight_armor_bounds(void)
{
	/* First g_rand_int_range(3, 7) of these seeds is 3 and 6.  The old
	 * loop ran once more, so the same offers came out as 4 and 7. */
	offer_armor_count(2, 3);
	offer_armor_count(5, 6);
}

static void
test_guild_saves(void)
{
	g_autoptr(LfFactionTable) table = NULL;
	g_autoptr(LfGuildManager) guilds = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;

	table = society_table(NULL);
	guilds = lf_guild_manager_new(table, NULL);
	set_member(guilds, LF_TM6S_FIGHTERS, 3, 1440 * 5);
	set_member(guilds, LF_TM6S_DEITY, 2, 0);
	g_assert_cmpint(lf_guild_manager_get_rank(guilds, LF_TM6S_FIGHTERS), ==, 3);
	g_assert_cmpint(lf_guild_manager_get_rank(guilds, LF_TM6S_TEMPLE), ==, 2);

	/* a member's benefits (FightersGuild, Temple of Arkay) */
	{
		LfGuild *fighters;
		LfGuild *temple;

		fighters = lf_guild_manager_get_guild(guilds, LF_TM6S_FIGHTERS);
		g_assert_true(lf_guild_can_rest(fighters));
		g_assert_false(lf_guild_hall_access_anytime(fighters));
		g_assert_cmpint(lf_guild_alter_reward(fighters, 1000), ==, 1296);
		g_assert_cmpint(lf_guild_reduced_repair_cost(fighters, 1000), ==, 699);
		g_assert_cmpint(lf_guild_reduced_identify_cost(fighters, 100), ==, 100);
		g_assert_true(lf_guild_can_access_service(fighters, LF_GUILD_SERVICE_TRAINING));
		g_assert_cmpint(lf_guild_get_training_price(fighters, 2), ==, 200);
		g_assert_cmpuint(lf_guild_get_last_rank_change(fighters), ==, 1440 * 5);
		set_member(guilds, LF_TM6S_FIGHTERS, 6, 0);
		g_assert_true(lf_guild_hall_access_anytime(fighters));
		temple = lf_guild_manager_get_guild(guilds, LF_TM6S_DEITY);
		g_assert_true(lf_guild_free_healing(temple));
		g_assert_true(lf_guild_can_access_library(fighters) == FALSE);
		g_assert_cmpint(lf_guild_reduced_cure_cost(temple, 1000), ==, 796);
		g_assert_cmpint(lf_guild_fast_travel(temple, 100), ==, 100);
		g_assert_cmpint(lf_guild_get_avoid_death_chance(temple), ==, 0);
		g_assert_cmpint(lf_guild_get_service_rank(temple, LF_GUILD_SERVICE_BUY_SOULGEMS), ==, 4);
		g_assert_false(lf_guild_can_access_service(temple, LF_GUILD_SERVICE_BUY_SOULGEMS));
		set_member(guilds, LF_TM6S_ORDER, 4, 0);
		g_assert_true(lf_guild_free_tavern_rooms(lf_guild_manager_get_guild(guilds, LF_TM6S_ORDER), 7));
		g_assert_false(lf_guild_free_ship_travel(lf_guild_manager_get_guild(guilds, LF_TM6S_ORDER)));
	}

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(2));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_guild_manager_restore_state(guilds, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
	g_clear_pointer(&bad, g_variant_unref);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(1));
	g_variant_builder_add(&builder, "{sv}", "memberships", g_variant_new_int32(3));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_guild_manager_restore_state(guilds, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- the building directory --- */

typedef struct {
	LfMapsFile          *maps;
	LfBlocksFile        *blocks;
	LfLocation          *location;
	LfFactionTable      *factions;
	LfBuildingDirectory *directory;
	gchar               *root;
	LfVfs               *vfs;
} Town;

static void
town_setup(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(GBytes) maps = NULL;
	g_autoptr(GBytes) blocks = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *arena2 = NULL;
	guint region;
	guint index;

	(void)data;
	maps = lf_tm6_society_maps();
	blocks = lf_tm6_society_blocks();
	t->maps = lf_maps_file_new_from_bytes(maps, &error);
	g_assert_no_error(error);
	t->blocks = lf_blocks_file_new_from_bytes(blocks, &error);
	g_assert_no_error(error);
	g_assert_true(lf_maps_file_find_location(t->maps, NULL, LF_TM6S_TOWN_NAME, &region, &index,
	                                         &error));
	t->location = lf_maps_file_get_location(t->maps, region, index, &error);
	g_assert_no_error(error);
	t->factions = society_table(NULL);
	t->directory = lf_building_directory_new();

	/* the name data in a temporary ARENA2 */
	t->root = g_dir_make_tmp("lf-society-XXXXXX", &error);
	g_assert_no_error(error);
	arena2 = g_build_filename(t->root, "ARENA2", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0700), ==, 0);
	lf_tm_add_m3_data(arena2);
	lf_tm6_add_society_data(arena2);
	t->vfs = lf_vfs_new(arena2);
}

static void
town_teardown(
	Town          *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->directory);
	g_clear_object(&t->factions);
	g_clear_pointer(&t->location, lf_location_unref);
	g_clear_object(&t->blocks);
	g_clear_object(&t->maps);
	g_clear_object(&t->vfs);
	lf_td_rm_rf(t->root);
	g_free(t->root);
}

/* the name GenerateBuildingName gives a two-part building with the fixture pool */
static gchar *
expected_two_part(
	guint        seed,
	const gint  *a_list,
	guint        a_count,
	const gint  *b_list,
	guint        b_count
){
	g_autoptr(LfRandom) classic = NULL;
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	gint bi;
	gint ai;

	classic = lf_random_new(0);
	lf_random_classic_seed(classic, seed);
	bi = lf_random_classic_range(classic, 0, (gint)b_count);
	ai = lf_random_classic_range(classic, 0, (gint)a_count);
	a = lf_tm6_society_pool_word(a_list[ai]);
	b = lf_tm6_society_pool_word(b_list[bi]);
	return g_strdup_printf("%s %s", a, b);
}

static void
test_directory_collect(
	Town          *t,
	gconstpointer  data
){
	static const gint taverns_a[] = { 716, 717, 718, 719, 720, 721, 722, 723, 724, 725, 726, 727,
	                                  728, 729, 730, 731, 732, 733, 734, 735, 736, 737, 738, 739,
	                                  740, 741, 742, 743, 744, 745, 746, 747, 748, 749, 750, 751 };
	static const gint taverns_b[] = { 752, 753, 754, 755, 756, 757, 758, 759, 760, 461, 761, 445,
	                                  762, 763, 764, 765, 766, 767, 768, 769, 770, 771, 772, 773,
	                                  774, 775, 776, 777, 778, 779, 780, 781, 782, 15, 783, 784 };
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) halls = NULL;
	g_autoptr(GPtrArray) owned = NULL;
	g_autofree gchar *tavern = NULL;
	g_autofree gchar *bank = NULL;
	const LfBuildingInfo *info;
	gint key;

	(void)data;
	lf_building_directory_set_data(t->directory, t->vfs);
	g_assert_true(lf_building_directory_set_location(t->directory, t->location, t->blocks,
	                                                 t->factions, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_building_directory_get_count(t->directory), ==, 12);
	g_assert_true(lf_building_directory_get_location(t->directory) == t->location);
	g_assert_null(lf_building_directory_get_building(t->directory, 12));

	/* the MAPS merge: the tavern takes the first named building */
	key = lf_building_directory_make_key(0, 0, 0);
	info = lf_building_directory_lookup(t->directory, key);
	g_assert_nonnull(info);
	g_assert_cmpint(info->building_type, ==, LF_BUILDING_TYPE_TAVERN);
	g_assert_cmpuint(info->name_seed, ==, 500);
	g_assert_cmpint(info->quality, ==, 12);
	tavern = expected_two_part(500, taverns_a, G_N_ELEMENTS(taverns_a), taverns_b,
	                           G_N_ELEMENTS(taverns_b));
	g_assert_cmpstr(info->name, ==, tavern);
	g_assert_cmpint(lf_building_directory_find_by_name(t->directory, tavern), ==, key);

	/* residences keep their block data and have no name */
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(0, 0, 1));
	g_assert_cmpint(info->building_type, ==, LF_BUILDING_TYPE_HOUSE1);
	g_assert_null(info->name);
	g_assert_cmpint(info->quality, ==, 5);
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(0, 0, 2));
	g_assert_cmpint(info->faction_id, ==, 205);
	g_assert_cmpint(info->quality, ==, 8);
	g_assert_nonnull(info->name);

	/* faction names: the temple's first child, a guild hall's own */
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(1, 0, 0));
	g_assert_cmpstr(info->name, ==, "Order of Testing");
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(1, 0, 1));
	g_assert_cmpstr(info->name, ==, "Guild of Blades");
	g_assert_cmpint(info->quality, ==, 15);
	bank = g_strdup_printf("The Bank of %s", lf_location_get_region_name(t->location));
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(1, 0, 2));
	g_assert_cmpstr(info->name, ==, bank);
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(1, 0, 3));
	g_assert_cmpstr(info->name, ==, "Palace");

	/* classic's special block: the hall becomes the raven order's */
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(2, 0, 0));
	g_assert_cmpint(info->building_type, ==, LF_BUILDING_TYPE_GUILD_HALL);
	g_assert_cmpint(info->faction_id, ==, 414);
	g_assert_cmpstr(info->name, ==, "Fixton Guild Hall");
	/* the pool ran out: zero data */
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(2, 0, 2));
	g_assert_cmpint(info->faction_id, ==, 0);
	g_assert_cmpuint(info->name_seed, ==, 0);
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(2, 0, 1));
	g_assert_cmpstr(info->name, ==, "House for Sale");
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(2, 0, 3));
	g_assert_cmpstr(info->name, ==, "City Wall");

	/* searches */
	halls = lf_building_directory_find_by_type(t->directory, LF_BUILDING_TYPE_GUILD_HALL);
	g_assert_cmpuint(halls->len, ==, 2);
	owned = lf_building_directory_find_by_faction(t->directory, LF_TM6S_FIGHTERS);
	g_assert_cmpuint(owned->len, ==, 1);
	g_assert_cmpint(lf_building_directory_find_by_name(t->directory, "no such place"), ==,
	                LF_BUILDING_KEY_NONE);
	g_assert_cmpstr(lf_building_directory_get_display_name(t->directory,
	                lf_building_directory_make_key(0, 0, 1)), ==, "Residence");
	g_assert_null(lf_building_directory_get_display_name(t->directory, 999999));

	/* positions follow the layout; an origin moves them */
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(1, 0, 0));
	{
		gfloat before;
		gfloat origin[3] = { 100.0f, 5.0f, -50.0f };
		gfloat offset[3] = { 1.0f, 0.0f, 2.0f };

		before = info->position[0];
		lf_building_directory_set_origin(t->directory, origin);
		g_assert_cmpfloat_with_epsilon(info->position[0], before + 100.0f, 0.01f);
		g_assert_cmpfloat_with_epsilon(info->position[1], 5.0f, 0.01f);
		lf_building_directory_translate(t->directory, offset);
		g_assert_cmpfloat_with_epsilon(info->position[0], before + 101.0f, 0.01f);
	}

	/* the same town keeps everything; another forgets */
	g_assert_true(lf_building_directory_set_location(t->directory, t->location, t->blocks,
	                                                 t->factions, &error));
	g_assert_cmpuint(lf_building_directory_get_count(t->directory), ==, 12);
	g_assert_true(lf_building_directory_set_location(t->directory, NULL, NULL, NULL, &error));
	g_assert_cmpuint(lf_building_directory_get_count(t->directory), ==, 0);
}

static void
test_directory_without_names(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfBlocksFile) empty = NULL;
	const LfBuildingInfo *info;

	(void)data;
	/* no name data: the town and the type */
	g_assert_true(lf_building_directory_set_location(t->directory, t->location, t->blocks,
	                                                 t->factions, &error));
	info = lf_building_directory_lookup(t->directory, lf_building_directory_make_key(0, 0, 0));
	g_assert_cmpstr(info->name, ==, "Fixton Tavern");

	/* a missing block: the error, an empty directory */
	g_assert_true(lf_building_directory_set_location(t->directory, NULL, NULL, NULL, &error));
	{
		g_autoptr(GBytes) bsa = NULL;
		const gchar *names[] = { "OTHER.RMB" };
		g_autoptr(GBytes) record = NULL;
		GBytes *records[1];

		record = g_bytes_new_static("x", 1);
		records[0] = record;
		bsa = lf_tw_bsa_names(1, names, records);
		empty = lf_blocks_file_new_from_bytes(bsa, NULL);
	}
	if (empty != NULL) {
		g_assert_false(lf_building_directory_set_location(t->directory, t->location, empty,
		                                                  t->factions, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_assert_cmpuint(lf_building_directory_get_count(t->directory), ==, 0);
	}
}

static guint locked_votes;
static LfHookDecision locked_vote;

static gboolean
on_locked(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	locked_votes++;
	g_assert_true(lf_hook_event_has_field(event, "locked"));
	g_assert_nonnull(lf_hook_event_get_string(event, "building-type"));
	lf_hook_event_vote(event, locked_vote);
	return FALSE;
}

static void
test_directory_hours_and_doors(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(LfWorldTime) clock = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(GError) error = NULL;
	gint open;
	gint close;
	gint store;
	gint tavern;
	gint hall;
	gint thieves;
	gint house;

	(void)data;
	g_assert_true(lf_building_directory_get_hours(LF_BUILDING_TYPE_GENERAL_STORE, &open, &close));
	g_assert_cmpint(open, ==, 6);
	g_assert_cmpint(close, ==, 23);
	g_assert_true(lf_building_directory_get_hours(LF_BUILDING_TYPE_TAVERN, &open, &close));
	g_assert_cmpint(close, ==, 25);
	g_assert_false(lf_building_directory_get_hours(LF_BUILDING_TYPE_HOUSE1, NULL, NULL));
	g_assert_false(lf_building_directory_get_hours(LF_BUILDING_TYPE_SPECIAL1, NULL, NULL));

	g_assert_true(lf_building_directory_set_location(t->directory, t->location, t->blocks,
	                                                 t->factions, &error));
	store = lf_building_directory_make_key(0, 0, 2);
	tavern = lf_building_directory_make_key(0, 0, 0);
	hall = lf_building_directory_make_key(1, 0, 1);
	thieves = lf_building_directory_make_key(0, 0, 3);
	house = lf_building_directory_make_key(0, 0, 1);
	clock = lf_world_time_new();

	/* noon of an ordinary day */
	lf_world_time_set(clock, 405, 1, 1, 12, 0, 0.0);
	g_assert_true(lf_building_directory_is_open(t->directory, store, clock));
	g_assert_true(lf_building_directory_is_open(t->directory, tavern, clock));
	g_assert_false(lf_building_directory_is_open(t->directory, 999999, clock));
	g_assert_false(lf_building_directory_is_door_locked(t->directory, NULL, store, clock));
	g_assert_false(lf_building_directory_is_door_locked(t->directory, NULL, hall, clock));
	g_assert_true(lf_building_directory_is_door_locked(t->directory, NULL, house, clock));
	/* the thieves' house: members only (no session: nobody) */
	g_assert_true(lf_building_directory_is_door_locked(t->directory, NULL, thieves, clock));

	/* night: shops and halls close, taverns stay open */
	lf_world_time_set(clock, 405, 1, 1, 23, 30, 0.0);
	g_assert_false(lf_building_directory_is_open(t->directory, store, clock));
	g_assert_true(lf_building_directory_is_door_locked(t->directory, NULL, store, clock));
	g_assert_true(lf_building_directory_is_door_locked(t->directory, NULL, hall, clock));
	g_assert_false(lf_building_directory_is_door_locked(t->directory, NULL, tavern, clock));

	/* Sun's Rest (day 200) closes the shops all day */
	lf_world_time_set(clock, 405, 6, 19, 12, 0, 0.0);
	g_assert_cmpint((gint)lf_world_time_get_day_of_year(clock), ==, 200);
	g_assert_false(lf_building_directory_is_open(t->directory, store, clock));
	g_assert_true(lf_building_directory_is_open(t->directory, tavern, clock));

	/* the building-locked decision overrides the rule */
	hooks = lf_hook_bus_new();
	lf_hook_bus_connect(hooks, LF_HOOK_BUILDING_LOCKED, on_locked, NULL, NULL, 0);
	locked_votes = 0;
	locked_vote = LF_HOOK_DECISION_ALLOW;
	g_assert_false(lf_building_directory_is_door_locked(t->directory, hooks, store, clock));
	locked_vote = LF_HOOK_DECISION_DENY;
	g_assert_true(lf_building_directory_is_door_locked(t->directory, hooks, tavern, clock));
	locked_vote = LF_HOOK_DECISION_NO_OPINION;
	g_assert_false(lf_building_directory_is_door_locked(t->directory, hooks, tavern, clock));
	g_assert_cmpuint(locked_votes, ==, 3);
}

static void
test_directory_discovery(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(LfBuildingDirectory) other = NULL;
	g_autoptr(GPtrArray) houses = NULL;
	g_autoptr(GPtrArray) again = NULL;
	g_autofree gchar *plate = NULL;
	LfExteriorAutomapBuilding building;
	LfAutomapNameProvider *provider;
	const LfBuildingInfo *tavern;
	gint key;

	(void)data;
	lf_building_directory_set_data(t->directory, t->vfs);
	g_assert_true(lf_building_directory_set_location(t->directory, t->location, t->blocks,
	                                                 t->factions, &error));
	provider = LF_AUTOMAP_NAME_PROVIDER(t->directory);
	key = lf_building_directory_make_key(0, 0, 0);
	tavern = lf_building_directory_lookup(t->directory, key);

	/* plates: undiscovered buildings show nothing (DFU's empty plate) */
	memset(&building, 0, sizeof(building));
	building.key.block_x = 0;
	building.key.block_y = 0;
	building.key.record = 0;
	building.building_type = LF_BUILDING_TYPE_TAVERN;
	g_assert_null(lf_automap_name_provider_get_building_name(provider, NULL, &building));
	g_assert_false(lf_building_directory_is_discovered(t->directory, key));
	lf_building_directory_mark_discovered(t->directory, key);
	g_assert_true(lf_building_directory_is_discovered(t->directory, key));
	plate = lf_automap_name_provider_get_building_name(provider, NULL, &building);
	g_assert_cmpstr(plate, ==, tavern->name);
	g_clear_pointer(&plate, g_free);
	lf_building_directory_mark_discovered(t->directory, 999999);

	/* residences: nothing, unless a quest names one */
	building.key.record = 1;
	building.building_type = LF_BUILDING_TYPE_HOUSE1;
	g_assert_null(lf_automap_name_provider_get_building_name(provider, NULL, &building));
	g_assert_true(lf_building_directory_set_custom_name(t->directory,
	              lf_building_directory_make_key(0, 0, 1), "Old Mill"));
	plate = lf_automap_name_provider_get_building_name(provider, NULL, &building);
	g_assert_cmpstr(plate, ==, "Old Mill");
	g_assert_cmpint(lf_building_directory_find_by_name(t->directory, "old mill"), ==,
	                lf_building_directory_make_key(0, 0, 1));
	g_assert_true(lf_building_directory_set_custom_name(t->directory,
	              lf_building_directory_make_key(0, 0, 1), NULL));
	g_assert_false(lf_building_directory_set_custom_name(t->directory, 999999, "x"));

	/* houses for sale: the house for sale and some houses, the same all month */
	houses = lf_building_directory_get_houses_for_sale(t->directory, 3);
	again = lf_building_directory_get_houses_for_sale(t->directory, 3);
	g_assert_cmpuint(houses->len, ==, 1);
	g_assert_cmpuint(again->len, ==, houses->len);

	/* saves keep the discovered buildings of every town */
	state = lf_building_directory_save_state(t->directory);
	other = lf_building_directory_new();
	g_assert_true(lf_building_directory_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_true(lf_building_directory_set_location(other, t->location, t->blocks, t->factions,
	                                                 &error));
	g_assert_true(lf_building_directory_is_discovered(other, key));
	g_assert_true(lf_building_directory_is_discovered(other, lf_building_directory_make_key(0, 0, 1)));
	bad = g_variant_ref_sink(g_variant_new_string("x"));
	g_assert_false(lf_building_directory_restore_state(other, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_false(lf_building_directory_is_discovered(other, key));
}

static void
test_directory_attached(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GBytes) maps = NULL;
	g_autoptr(GBytes) blocks = NULL;
	g_autoptr(LfMapsFile) maps_file = NULL;
	g_autoptr(LfBlocksFile) blocks_file = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	LfBuildingDirectory *directory;
	LfGuildManager *guilds;
	guint region;
	guint index;
	gint thieves;

	(void)data;
	directory = lf_session_get_buildings(t->session);
	guilds = lf_session_get_guilds(t->session);
	/* the guild manager attaches the directory on its first update */
	lf_guild_manager_update(guilds, t->session);

	maps = lf_tm6_society_maps();
	blocks = lf_tm6_society_blocks();
	maps_file = lf_maps_file_new_from_bytes(maps, NULL);
	blocks_file = lf_blocks_file_new_from_bytes(blocks, NULL);
	g_assert_true(lf_maps_file_find_location(maps_file, NULL, LF_TM6S_TOWN_NAME, &region, &index,
	                                         NULL));
	location = lf_maps_file_get_location(maps_file, region, index, NULL);
	g_assert_true(lf_building_directory_set_location(directory, location, blocks_file,
	                                                 lf_session_get_factions(t->session), &error));
	/* the session's data named the tavern from the pool */
	g_assert_cmpstr(strchr(lf_building_directory_lookup(directory,
	                lf_building_directory_make_key(0, 0, 0))->name, ' ') != NULL ? "two" : "one",
	                ==, "two");

	/* entering a building discovers it */
	event = lf_hook_event_new(LF_HOOK_INTERIOR_ENTER);
	lf_hook_event_set_int(event, "block-x", 1);
	lf_hook_event_set_int(event, "block-y", 0);
	lf_hook_event_set_int(event, "building-index", 1);
	lf_hook_bus_emit(t->world.hooks, event);
	g_assert_true(lf_building_directory_is_discovered(directory,
	              lf_building_directory_make_key(1, 0, 1)));

	/* the thieves' house opens to members; arriving shows their halls */
	thieves = lf_building_directory_make_key(0, 0, 3);
	clock = lf_world_time_new();
	lf_world_time_set(clock, 405, 1, 1, 12, 0, 0.0);
	g_assert_true(lf_building_directory_is_door_locked(directory, NULL, thieves, clock));
	set_member(guilds, LF_TM6S_THIEVES, 0, 0);
	g_assert_false(lf_building_directory_is_door_locked(directory, NULL, thieves, clock));
	g_assert_false(lf_building_directory_is_discovered(directory, thieves));
	g_assert_true(lf_building_directory_set_location(directory, NULL, NULL, NULL, &error));
	g_assert_true(lf_building_directory_set_location(directory, location, blocks_file,
	                                                 lf_session_get_factions(t->session), &error));
	g_assert_true(lf_building_directory_is_discovered(directory, thieves));
}

/* --- the guild window --- */

static LfUiFrame *
frame_of(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	return frame;
}

static void
click(
	LfUiManager *ui,
	const gchar *name
){
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame_of(ui, name)), 0));
}

static gboolean
shown(
	LfUiManager *ui,
	const gchar *name
){
	return lf_ui_frame_is_shown(frame_of(ui, name));
}

static const gchar *
text_of(
	LfUiManager *ui,
	const gchar *name
){
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame_of(ui, name)));
}

static void
test_window_join_and_train(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) trainer = NULL;
	g_autoptr(LfNpc) talker = NULL;
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;

	(void)data;
	guilds = lf_session_get_guilds(t->session);
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);

	trainer = lf_npc_new(LF_NPC_KIND_STATIC, 501);
	lf_npc_set_faction_id(trainer, LF_TM6S_FIGHTER_TRAIN);
	lf_npc_set_service(trainer, LF_NPC_SERVICE_GUILD);
	g_assert_true(lf_ui_guild_window_open(ui, trainer, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES));
	g_assert_true(shown(ui, "GuildServicesWindowJoin"));
	g_assert_cmpstr(text_of(ui, "GuildServicesWindowServiceLabel"), ==, "TRAINING");
	g_assert_false(shown(ui, "GuildServicesWindowMessage"));

	/* training is for members: a refusal in the message box */
	click(ui, "GuildServicesWindowService");
	g_assert_true(shown(ui, "GuildServicesWindowMessage"));
	g_assert_false(shown(ui, "GuildServicesWindowMessageYes"));
	g_assert_nonnull(strstr(text_of(ui, "GuildServicesWindowMessageLine0"), "members"));
	/* the box is modal: the exit does nothing until it closes */
	click(ui, "GuildServicesWindowExit");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES));
	click(ui, "GuildServicesWindowMessageDismiss");
	g_assert_false(shown(ui, "GuildServicesWindowMessage"));

	/* joining: weak skills first */
	click(ui, "GuildServicesWindowJoin");
	g_assert_true(shown(ui, "GuildServicesWindowMessage"));
	g_assert_cmpstr(text_of(ui, "GuildServicesWindowMessageLine0"), ==,
	                "Invented: your skills are poor.");
	click(ui, "GuildServicesWindowMessageDismiss");
	train_player(t, LF_SKILL_AXE, LF_SKILL_ARCHERY, 30);
	click(ui, "GuildServicesWindowJoin");
	g_assert_true(shown(ui, "GuildServicesWindowMessageYes"));
	g_assert_cmpstr(text_of(ui, "GuildServicesWindowMessageLine0"), ==,
	                "Invented: Guild of Blades will take you.");
	g_assert_cmpstr(text_of(ui, "GuildServicesWindowMessageLine1"), ==, "Join?");
	click(ui, "GuildServicesWindowMessageNo");
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
	click(ui, "GuildServicesWindowJoin");
	click(ui, "GuildServicesWindowMessageYes");
	g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
	g_assert_true(g_str_has_prefix(text_of(ui, "GuildServicesWindowMessageLine0"),
	                               "Invented: welcome, "));
	click(ui, "GuildServicesWindowMessageDismiss");
	g_assert_false(shown(ui, "GuildServicesWindowJoin"));

	/* training: the offer with the price, the gold, the skill list */
	lf_entity_set_gold(t->player, 0);
	click(ui, "GuildServicesWindowService");
	g_assert_true(shown(ui, "GuildServicesWindowMessageYes"));
	click(ui, "GuildServicesWindowMessageYes");
	g_assert_true(shown(ui, "GuildServicesWindowMessage"));
	g_assert_false(shown(ui, "GuildServicesWindowList"));
	click(ui, "GuildServicesWindowMessageDismiss");
	lf_entity_set_gold(t->player, 100000);
	click(ui, "GuildServicesWindowService");
	click(ui, "GuildServicesWindowMessageYes");
	g_assert_true(shown(ui, "GuildServicesWindowList"));
	g_assert_true(shown(ui, "GuildServicesWindowListRow0"));
	g_assert_false(shown(ui, "GuildServicesWindowListRow9") &&
	               !shown(ui, "GuildServicesWindowListRow0"));
	click(ui, "GuildServicesWindowListDown");
	click(ui, "GuildServicesWindowListUp");
	/* too skilled for the trainers */
	lf_entity_set_skill(t->player, LF_SKILL_ARCHERY, 90);
	click(ui, "GuildServicesWindowListRow0");
	g_assert_false(shown(ui, "GuildServicesWindowList"));
	g_assert_cmpstr(text_of(ui, "GuildServicesWindowMessageLine0"), ==, "Invented: too skilled.");
	click(ui, "GuildServicesWindowMessageDismiss");

	/* talk and exit close the popup */
	click(ui, "GuildServicesWindowExit");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES));
	g_assert_true(lf_ui_guild_window_open(ui, trainer, &error));
	click(ui, "GuildServicesWindowTalk");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES));

	/* a person without a guild service talks */
	talker = lf_npc_new(LF_NPC_KIND_STATIC, 502);
	lf_npc_set_faction_id(talker, LF_TM6S_REALM);
	lf_ui_guild_window_open(ui, talker, NULL);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES));
	g_clear_object(&ui);
}

static void
test_window_stations_and_coven(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) maker = NULL;
	g_autoptr(LfNpc) witch = NULL;
	g_autoptr(LfNpc) healer = NULL;
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;

	(void)data;
	guilds = lf_session_get_guilds(t->session);
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));

	/* the spellmaker key is refused outside a guild */
	g_assert_false(lf_ui_windows_handle_action(ui, "spellmaker"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SPELLMAKER));

	/* a member's guild hall opens it */
	set_member(guilds, LF_TM6S_MAGES, 0,
	           lf_world_time_to_classic(lf_session_get_world_time(t->session)));
	maker = lf_npc_new(LF_NPC_KIND_STATIC, 601);
	lf_npc_set_faction_id(maker, 64);
	g_assert_true(lf_ui_guild_window_open(ui, maker, &error));
	g_assert_cmpstr(text_of(ui, "GuildServicesWindowServiceLabel"), ==, "MAKE SPELLS");
	g_assert_false(shown(ui, "GuildServicesWindowJoin"));
	click(ui, "GuildServicesWindowService");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_SPELLMAKER);
	/* the grant ends with the tick */
	lf_session_step(t->session, lf_session_get_fixed_dt(t->session));
	g_assert_false(lf_ui_windows_handle_action(ui, "spellmaker"));

	/* a coven: summon and quests */
	witch = lf_npc_new(LF_NPC_KIND_STATIC, 602);
	lf_npc_set_faction_id(witch, LF_TM6S_COVEN);
	g_assert_true(lf_ui_guild_window_open(ui, witch, &error));
	g_assert_true(shown(ui, "GuildServicesWindowServiceTwo"));
	g_assert_false(shown(ui, "GuildServicesWindowJoin"));
	lf_entity_set_gold(t->player, 0);
	click(ui, "GuildServicesWindowService");
	g_assert_true(shown(ui, "GuildServicesWindowMessageYes"));
	g_assert_nonnull(strstr(text_of(ui, "GuildServicesWindowMessageLine0"), "Prince of Hunts"));
	click(ui, "GuildServicesWindowMessageYes");
	g_assert_nonnull(strstr(text_of(ui, "GuildServicesWindowMessageLine0"), "old"));
	click(ui, "GuildServicesWindowMessageDismiss");
	click(ui, "GuildServicesWindowExit");

	/* a temple healer in no hall: curing for anyone, "not diseased" */
	healer = lf_npc_new(LF_NPC_KIND_STATIC, 603);
	lf_npc_set_faction_id(healer, LF_TM6S_TEMPLE_HEALERS);
	g_assert_true(lf_ui_guild_window_open(ui, healer, &error));
	click(ui, "GuildServicesWindowService");
	g_assert_cmpstr(text_of(ui, "GuildServicesWindowMessageLine0"), ==,
	                "Invented: you are healthy.");
	click(ui, "GuildServicesWindowMessageDismiss");
	click(ui, "GuildServicesWindowExit");
	g_clear_object(&ui);
}

/*
 * test_daedra_window_modal:
 * The Daedra summoned window is modal: the game's keys (F7 and the
 * rest) neither close it nor open anything over it, Escape waits for
 * Y / N like the window's own key.  A forced close (lf_ui_windows_close(),
 * a script's lf.ui.close) closes the window itself, not only its root:
 * the offer is refused (the refusal's foes come) and the FLC stops
 * drawing (lf_ui_daedra_window_get_open() is NULL).
 */
static void
test_daedra_window_modal(
	Soc           *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfDaedraSummoning *summoning;
	LfUiDaedraWindow *window;
	LfEntityManager *entities;
	guint before;

	(void)data;
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	summoning = lf_session_get_daedra_summoning(t->session);
	entities = lf_session_get_entities(t->session);

	/* an offer opens the window */
	g_signal_emit_by_name(summoning, "summoned", lf_daedra_get(0), LF_DAEDRA_SUMMON_OFFERED);
	window = lf_ui_daedra_window_get_open(ui);
	g_assert_nonnull(window);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_DAEDRA_SUMMONED));

	/* the game's keys are swallowed: nothing opens, nothing closes */
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	g_assert_true(lf_ui_windows_handle_action(ui, "inventory"));
	g_assert_true(lf_ui_windows_handle_action(ui, "automap"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_true(lf_ui_daedra_window_get_open(ui) == window);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_DAEDRA_SUMMONED));

	/* Escape while the offer waits does nothing */
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_true(lf_ui_daedra_window_get_open(ui) == window);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PAUSE));

	/* the forced close refuses the offer and closes the window itself */
	before = lf_entity_manager_get_count(entities);
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_DAEDRA_SUMMONED));
	g_assert_null(lf_ui_daedra_window_get_open(ui));
	g_assert_null(lf_ui_manager_get_frame(ui, LF_UI_DAEDRA_WINDOW_NAME));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_DAEDRA_SUMMONED));
	g_assert_false(lf_ui_windows_any_open(ui));
	g_assert_cmpuint(lf_entity_manager_get_count(entities), >, before);

	/* the keys work again: F7 opens the character sheet */
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET);

	/* an answered window: Escape reads on and closes it */
	g_signal_emit_by_name(summoning, "summoned", lf_daedra_get(0), LF_DAEDRA_SUMMON_OFFERED);
	window = lf_ui_daedra_window_get_open(ui);
	g_assert_nonnull(window);
	while (!lf_ui_daedra_window_is_waiting(window))
		g_assert_true(lf_ui_daedra_window_click(window));
	g_assert_true(lf_ui_daedra_window_answer(window, TRUE));
	while (lf_ui_daedra_window_get_open(ui) != NULL)
		g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_DAEDRA_SUMMONED));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PAUSE));
	g_clear_object(&ui);
}

/* --- the script module, headless --- */

static const gchar society_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then lf.log('society: ' .. what) ; ok = false end\n"
	"end\n"
	"function on_tick(ev)\n"
	"  check(lf.society.faction('Guild of Blades') == 41, 'faction')\n"
	"  check(lf.society.guild_kind(41) == 'fighters-guild', 'kind')\n"
	"  check(lf.society.set_reputation(41, 20), 'set')\n"
	"  check(lf.society.reputation(41) == 20, 'reputation')\n"
	"  check(lf.society.change_reputation(41, 5) == 25, 'change')\n"
	"  check(lf.society.can_join(42) ~= true, 'can join thieves')\n"
	"  check(lf.society.check_service(40, 'identify') == true, 'service')\n"
	"  check(lf.society.check_service(40, 'teleport') ~= true, 'teleport')\n"
	"  check(lf.society.is_member(41) == false, 'member')\n"
	"  check(lf.society.rank(41) == -1, 'rank')\n"
	"  check(lf.society.title(41) == nil, 'title')\n"
	"  check(lf.society.leave(41) == false, 'leave')\n"
	"  check(lf.society.power(41) >= 1, 'power')\n"
	"  check(lf.society.legal(0) == 0, 'legal')\n"
	"  check(lf.society.building('Nowhere') == -1, 'building')\n"
	"  check(lf.society.discovered(5) == false, 'discovered')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script_module(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "50",
	                        "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_society_data(world.arena2);
	script = g_build_filename(world.root, "society.lua", NULL);
	g_assert_true(g_file_set_contents(script, society_script, -1, NULL));
	args[6] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, &err);
	if (status != 0)
		g_printerr("%s\n%s\n", out != NULL ? out : "", err != NULL ? err : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint   argc,
	gchar *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/society/factions/queries", test_faction_queries);
	g_test_add_func("/society/factions/propagation", test_reputation_propagation);
	g_test_add_func("/society/factions/politics", test_faction_politics);
	g_test_add_func("/society/factions/politics-signal", test_politics_signal);
	g_test_add_func("/society/factions/legal-and-saves", test_faction_legal_and_saves);
	g_test_add_func("/society/guilds/resolution", test_guild_resolution);
	g_test_add_func("/society/guilds/rules", test_guild_rules);
	g_test_add_func("/society/guilds/saves", test_guild_saves);
	g_test_add("/society/guilds/joining", Soc, NULL, soc_setup, test_joining, soc_teardown);
	g_test_add("/society/guilds/rank-checks", Soc, NULL, soc_setup, test_rank_checks, soc_teardown);
	g_test_add("/society/guilds/initiation", Soc, NULL, soc_setup, test_initiation, soc_teardown);
	g_test_add("/society/guilds/services", Soc, NULL, soc_setup, test_services, soc_teardown);
	g_test_add("/society/guilds/temple", Soc, NULL, soc_setup, test_temple_services,
	           soc_teardown);
	g_test_add("/society/guilds/summoning", Soc, NULL, soc_setup, test_summoning, soc_teardown);
	g_test_add("/society/guilds/daedra-window-modal", Soc, NULL, soc_setup,
	           test_daedra_window_modal, soc_teardown);
	g_test_add("/society/guilds/teleport-knights", Soc, NULL, soc_setup,
	           test_teleport_and_knights, soc_teardown);
	g_test_add_func("/society/guilds/knight-armor-count", test_knight_armor_bounds);
	g_test_add("/society/buildings/collect", Town, NULL, town_setup, test_directory_collect,
	           town_teardown);
	g_test_add("/society/buildings/without-names", Town, NULL, town_setup,
	           test_directory_without_names, town_teardown);
	g_test_add("/society/buildings/hours-doors", Town, NULL, town_setup,
	           test_directory_hours_and_doors, town_teardown);
	g_test_add("/society/buildings/discovery", Town, NULL, town_setup, test_directory_discovery,
	           town_teardown);
	g_test_add("/society/buildings/attached", Soc, NULL, soc_setup, test_directory_attached,
	           soc_teardown);
	g_test_add("/society/window/join-train", Soc, NULL, soc_setup, test_window_join_and_train,
	           soc_teardown);
	g_test_add("/society/window/stations-coven", Soc, NULL, soc_setup,
	           test_window_stations_and_coven, soc_teardown);
	g_test_add_func("/society/script", test_script_module);
	return g_test_run();
}
