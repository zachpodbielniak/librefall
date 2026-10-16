/*
 * test-m6-quests.c - live quests in towns (M6, unit U6.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The quest lists (offerable quests from the names of the user's
 * quests), the site helpers (building types, quest markers of RMB
 * blocks), the machine's held offers, and LfQuestSessionWorld on a
 * session of the synthetic town with interiors: places bound to
 * buildings, dungeons and exteriors; persons placed as NPCs and clicked;
 * quest items in containers and the inventory; foes at markers;
 * reputation; macros; offers; the notebook; the save section; and the
 * message box, journal and offer windows.  Everything runs on invented
 * data (tests/fixtures/lf-test-m6.c, U6.7 block).
 */

#include <librefall.h>
#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-quest.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "quest/lf-quest-machine-private.h"
#include "quest/lf-quest-session-world-private.h"

/* the spaces world's town blocks: building 1 has the interior */
#define TAVERN (1)

/* the factions of lf_tm6_faction_txt() the tests use */
#define SWORDS     LF_TM6_FACTION_SWORDS
#define MERCHANTS  LF_TM6_FACTION_MERCHANTS

/* ------------------------------------------------------------------ */
/* the session fixture                                                 */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld       world;
	gchar          *dfu;        /* the quest pack */
	gchar          *saves;
	LfSession      *session;
	LfQuestMachine *machine;
	LfQuestSessionWorld *qworld;
	GPtrArray      *messages;   /* gchar *: "kind:first line" of show-message */
	GPtrArray      *requests;   /* gchar *: request names */
	gint            spawn_calls;
} Fx;

/* copies the summer archives as the winter ones (a new game is winter) */
static void
add_winter_textures(const gchar *arena2)
{
	static const gchar *pairs[][2] = {
		{ "TEXTURE.302", "TEXTURE.303" },
		{ "TEXTURE.504", "TEXTURE.505" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(pairs); i++) {
		g_autofree gchar *from = NULL;
		g_autofree gchar *to = NULL;
		g_autofree gchar *contents = NULL;
		gsize length;

		from = g_build_filename(arena2, pairs[i][0], NULL);
		to = g_build_filename(arena2, pairs[i][1], NULL);
		if (g_file_test(to, G_FILE_TEST_EXISTS))
			continue;
		g_assert_true(g_file_get_contents(from, &contents, &length, NULL));
		g_assert_true(g_file_set_contents(to, contents, (gssize)length, NULL));
	}
}

/* a site building with one spawn and one item marker inside */
static LfQuestSiteBuilding *
site(
	guint bx,
	guint by,
	guint record,
	gint  type,
	gint  faction
){
	LfQuestSiteBuilding *b;
	LfQuestMarker marker;

	b = lf_quest_site_building_new(bx, by, record, type);
	b->faction_id = faction;
	b->quality = 10;
	marker.position[0] = 2.0f;
	marker.position[1] = 0.0f;
	marker.position[2] = -3.0f;
	g_array_append_val(b->spawn_markers, marker);
	marker.position[0] = 4.0f;
	g_array_append_val(b->item_markers, marker);
	return b;
}

/*
 * the town's buildings as quest sites: the spaces world's town has three
 * blocks whose building 1 has an interior (building 0's is empty); the
 * sites call block 0's a tavern, block 1's the Swords' guild hall and
 * block 2's a house
 */
static GPtrArray *
fake_buildings(
	LfQuestSessionWorld *world,
	LfLocation          *location,
	gpointer             user_data
){
	GPtrArray *out;

	(void)world;
	(void)user_data;
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_site_building_free);
	if (g_strcmp0(lf_location_get_name(location), LF_TS_TOWN_NAME) != 0)
		return out;
	g_ptr_array_add(out, site(0, 0, TAVERN, LF_BUILDING_TYPE_TAVERN, 0));
	g_ptr_array_add(out, site(1, 0, TAVERN, LF_BUILDING_TYPE_GUILD_HALL, SWORDS));
	g_ptr_array_add(out, site(2, 0, TAVERN, LF_BUILDING_TYPE_HOUSE1, 0));
	return out;
}

/* the dungeon of Castle Test has two quest spawn markers and one item marker */
static gboolean
fake_dungeon(
	LfQuestSessionWorld *world,
	LfLocation          *location,
	GArray              *spawn,
	GArray              *item,
	gpointer             user_data
){
	LfQuestMarker marker;

	(void)world;
	(void)user_data;
	if (!lf_location_has_dungeon(location))
		return TRUE;
	marker.position[0] = 1.0f;
	marker.position[1] = 0.5f;
	marker.position[2] = -1.0f;
	g_array_append_val(spawn, marker);
	marker.position[0] = 3.0f;
	g_array_append_val(spawn, marker);
	marker.position[0] = 5.0f;
	g_array_append_val(item, marker);
	return TRUE;
}

static void
on_message(
	LfQuestSessionWorld *world,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	gchar              **lines,
	gpointer             user_data
){
	Fx *f;

	(void)world;
	(void)uid;
	(void)message;
	f = (Fx *)user_data;
	g_ptr_array_add(f->messages, g_strdup_printf("%s:%s",
	                lf_enum_to_nick(LF_TYPE_QUEST_MESSAGE_KIND, (gint)kind),
	                lines != NULL && lines[0] != NULL ? lines[0] : ""));
}

static void
on_request(
	LfQuestSessionWorld *world,
	guint64              uid,
	const gchar         *what,
	gint                 value,
	const gchar         *text,
	gpointer             user_data
){
	(void)world;
	(void)uid;
	(void)value;
	(void)text;
	g_ptr_array_add(((Fx *)user_data)->requests, g_strdup(what));
}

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
	add_winter_textures(f->world.arena2);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_m6_data(f->world.arena2);
	g_clear_object(&f->world.vfs);
	f->world.vfs = lf_vfs_new(f->world.arena2);

	f->dfu = g_build_filename(f->world.root, "dfu", NULL);
	lf_tm6_write_quest_pack(f->dfu);
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y,
	             "start-in-dungeon", FALSE, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0,
	             "saves-dir", f->saves, "quests-source", "dfu", "quests-dfu-path", f->dfu,
	             NULL);

	f->session = lf_ts_world_new_session(&f->world);
	f->machine = lf_session_get_quest_machine(f->session);
	f->qworld = lf_session_get_quest_world(f->session);
	g_assert_nonnull(f->machine);
	g_assert_nonnull(f->qworld);
	g_assert_nonnull(lf_session_get_quest_library(f->session));
	lf_quest_session_world_set_sites_funcs(f->qworld, fake_buildings, fake_dungeon, NULL);
	f->messages = g_ptr_array_new_with_free_func(g_free);
	f->requests = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(f->qworld, "show-message", G_CALLBACK(on_message), f);
	g_signal_connect(f->qworld, "request", G_CALLBACK(on_request), f);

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
	if (f->qworld != NULL)
		g_signal_handlers_disconnect_by_data(f->qworld, f);
	g_clear_object(&f->session);
	g_clear_pointer(&f->messages, g_ptr_array_unref);
	g_clear_pointer(&f->requests, g_ptr_array_unref);
	g_clear_pointer(&f->dfu, g_free);
	g_clear_pointer(&f->saves, g_free);
	lf_ts_world_teardown(&f->world);
}

/* runs the session for @frames ticks (quests tick at 10 Hz of 60) */
static void
run(
	Fx    *f,
	guint  frames
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_session_run_headless(f->session, frames, &error));
	g_assert_no_error(error);
}

static guint64
start(
	Fx          *f,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	guint64 uid;

	uid = lf_quest_machine_start_quest_by_name(f->machine, name, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, >, 0);
	return uid;
}

static const LfQuestBinding *
binding(
	Fx          *f,
	guint64      uid,
	const gchar *symbol
){
	const LfQuestBinding *b;

	b = lf_quest_machine_get_binding(f->machine, uid, symbol);
	g_assert_nonnull(b);
	return b;
}

static guint
resource(
	Fx          *f,
	guint64      uid,
	const gchar *symbol
){
	gint index;

	index = lf_quest_find_resource(lf_quest_machine_get_quest(f->machine, uid), symbol);
	g_assert_cmpint(index, >=, 0);
	return (guint)index;
}

/* enters the building a site was bound to */
static void
enter_site(
	Fx                   *f,
	const LfQuestBinding *b
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) town = NULL;
	guint bx;
	guint by;
	guint record;

	g_assert_cmpint(b->site_kind, ==, LF_QUEST_SITE_BUILDING);
	town = lf_maps_file_get_location(lf_world_get_maps(lf_session_get_world(f->session)),
	                                 (guint)b->region, (guint)b->location, &error);
	g_assert_no_error(error);
	lf_building_directory_split_key(b->building, &bx, &by, &record);
	lf_world_enter_building(lf_session_get_world(f->session), town, bx, by, record, -1, &error);
	g_assert_no_error(error);
	run(f, 12);
}

static void
leave(Fx *f)
{
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_world_exit_interior(lf_session_get_world(f->session), &error));
	g_assert_no_error(error);
	run(f, 12);
}

static gboolean
logged(
	Fx          *f,
	const gchar *prefix
){
	guint i;

	for (i = 0; i < f->messages->len; i++) {
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(f->messages, i), prefix))
			return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* lists                                                               */
/* ------------------------------------------------------------------ */

static void
test_lists_parse_name(void)
{
	LfQuestListEntry entry;

	g_assert_true(lf_quest_list_entry_parse_name("M0B20Y92", &entry));
	g_assert_cmpstr(entry.name, ==, "M0B20Y92");
	g_assert_cmpint(entry.guild_group, ==, LF_GUILD_GROUP_FIGHTERS_GUILD);
	g_assert_cmpint(entry.social_group, ==, -1);
	g_assert_true(entry.member);
	g_assert_cmpint(entry.min_reputation, ==, 2);
	g_assert_false(entry.one_time);
	g_assert_cmpint(entry.deity, ==, -1);
	g_free(entry.name);

	g_assert_true(lf_quest_list_entry_parse_name("k0c01y95", &entry));
	g_assert_cmpstr(entry.name, ==, "K0C01Y95");
	g_assert_cmpint(entry.guild_group, ==, LF_GUILD_GROUP_NONE);
	g_assert_cmpint(entry.social_group, ==, LF_SOCIAL_GROUP_MERCHANTS);
	g_assert_false(entry.member);
	g_assert_true(entry.one_time);
	g_free(entry.name);

	g_assert_true(lf_quest_list_entry_parse_name("E0B00Y93", &entry));
	g_assert_cmpint(entry.guild_group, ==, LF_GUILD_GROUP_HOLY_ORDER);
	g_assert_cmpint(entry.deity, ==, 21);
	g_free(entry.name);

	g_assert_true(lf_quest_list_entry_parse_name("Q0C4XY01", &entry));
	g_assert_cmpint(entry.guild_group, ==, LF_GUILD_GROUP_WITCHES);
	g_assert_true(entry.adult);
	g_free(entry.name);

	/* not offered from lists: Daedra, prospects, main quest, malformed */
	g_assert_false(lf_quest_list_entry_parse_name("Z0C00Y98", &entry));
	g_assert_false(lf_quest_list_entry_parse_name("M0A00Y99", &entry));
	g_assert_false(lf_quest_list_entry_parse_name("_BRISIEN", &entry));
	g_assert_false(lf_quest_list_entry_parse_name("M0B0", &entry));
	g_assert_false(lf_quest_list_entry_parse_name("M1B00Y00", &entry));
	g_assert_false(lf_quest_list_entry_parse_name("M0BX0Y00", &entry));
	g_assert_false(lf_quest_list_entry_parse_name("M0B05Y00", &entry));
	g_assert_false(lf_quest_list_entry_parse_name("A0B00Y00", &entry));
	g_assert_false(lf_quest_list_entry_parse_name(NULL, &entry));
}

/* the pack's library in Daggerfall Unity text mode */
static LfQuestLists *
pack_lists(gchar **out_root)
{
	g_autoptr(LfQuestLibrary) library = NULL;
	g_autoptr(GError) error = NULL;
	gchar *root;

	root = g_dir_make_tmp("lf-quests-XXXXXX", NULL);
	lf_tm6_write_quest_pack(root);
	library = lf_quest_library_new(NULL, root, LF_QUEST_SOURCE_MODE_DFU, &error);
	g_assert_no_error(error);
	*out_root = root;
	return lf_quest_lists_new(library);
}

static gboolean
has_name(
	GPtrArray   *entries,
	const gchar *name
){
	guint i;

	for (i = 0; entries != NULL && i < entries->len; i++) {
		if (g_strcmp0(((const LfQuestListEntry *)g_ptr_array_index(entries, i))->name, name) == 0)
			return TRUE;
	}
	return FALSE;
}

static void
test_lists_pools(void)
{
	g_autoptr(LfQuestLists) lists = NULL;
	g_autoptr(GPtrArray) pool = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autofree gchar *root = NULL;
	g_auto(GStrv) accepted = NULL;
	const gchar *names[] = { "K0C01Y95", NULL };

	lists = pack_lists(&root);
	g_assert_cmpuint(lf_quest_lists_get_count(lists), ==, LF_TM6_LISTED_QUESTS);
	g_assert_nonnull(lf_quest_lists_get_entry(lists, "m0c00y90"));
	g_assert_null(lf_quest_lists_get_entry(lists, "TQTOWN"));
	random = lf_random_new(5);

	/* non-members: joining quests without requirements only */
	pool = lf_quest_lists_get_guild_quests(lists, LF_GUILD_GROUP_FIGHTERS_GUILD, FALSE, 50);
	g_assert_cmpuint(pool->len, ==, 1);
	g_assert_true(has_name(pool, "M0C00Y90"));
	g_clear_pointer(&pool, g_ptr_array_unref);

	/* members: requirements below 10 are ranks */
	pool = lf_quest_lists_get_guild_quests_ranked(lists, LF_GUILD_GROUP_FIGHTERS_GUILD, TRUE, 0, 0, -1);
	g_assert_true(has_name(pool, "M0B00Y91"));
	g_assert_false(has_name(pool, "M0B20Y92"));
	g_clear_pointer(&pool, g_ptr_array_unref);
	pool = lf_quest_lists_get_guild_quests_ranked(lists, LF_GUILD_GROUP_FIGHTERS_GUILD, TRUE, 2, 0, -1);
	g_assert_cmpuint(pool->len, ==, 2);
	g_clear_pointer(&pool, g_ptr_array_unref);
	/* the unranked call takes the rank from the reputation (ten per rank) */
	pool = lf_quest_lists_get_guild_quests(lists, LF_GUILD_GROUP_FIGHTERS_GUILD, TRUE, 25);
	g_assert_true(has_name(pool, "M0B20Y92"));
	g_clear_pointer(&pool, g_ptr_array_unref);

	/* temples: a divine's quests only in that divine's temple */
	pool = lf_quest_lists_get_guild_quests_ranked(lists, LF_GUILD_GROUP_HOLY_ORDER, TRUE, 0, 0, 21);
	g_assert_true(has_name(pool, "E0B00Y93"));
	g_assert_true(has_name(pool, "C0B00Y94"));
	g_clear_pointer(&pool, g_ptr_array_unref);
	pool = lf_quest_lists_get_guild_quests_ranked(lists, LF_GUILD_GROUP_HOLY_ORDER, TRUE, 0, 0, 22);
	g_assert_false(has_name(pool, "E0B00Y93"));
	g_assert_true(has_name(pool, "C0B00Y94"));
	g_clear_pointer(&pool, g_ptr_array_unref);

	/* picks */
	g_assert_cmpstr(lf_quest_lists_pick_guild_quest(lists, random, LF_GUILD_GROUP_FIGHTERS_GUILD,
	                                                FALSE, 0), ==, "M0C00Y90");
	g_assert_null(lf_quest_lists_pick_guild_quest(lists, random, LF_GUILD_GROUP_MAGES_GUILD, FALSE, 0));
	g_assert_cmpstr(lf_quest_lists_pick_social_quest_leveled(lists, random, LF_SOCIAL_GROUP_NOBILITY,
	                                                        0, 1), ==, "R0C00Y97");
	g_assert_cmpstr(lf_quest_lists_pick_social_quest(lists, random, LF_SOCIAL_GROUP_MERCHANTS, 0),
	                ==, "K0C01Y95");
	g_assert_null(lf_quest_lists_pick_social_quest_leveled(lists, random, LF_SOCIAL_GROUP_SCHOLARS,
	                                                       0, 9));
	g_assert_null(lf_quest_lists_pick_social_quest_leveled(lists, random, -1, 0, 9));

	/* one-time quests are offered once */
	lf_quest_lists_mark_accepted(lists, "k0c01y95");
	lf_quest_lists_mark_accepted(lists, "M0C00Y90");          /* not one-time: not recorded */
	accepted = lf_quest_lists_get_accepted(lists);
	g_assert_cmpstrv(accepted, names);
	g_assert_null(lf_quest_lists_pick_social_quest(lists, random, LF_SOCIAL_GROUP_MERCHANTS, 0));
	g_assert_cmpstr(lf_quest_lists_pick_social_quest_leveled(lists, random, LF_SOCIAL_GROUP_MERCHANTS,
	                                                        0, 3), ==, "K0C30Y96");
	/* ... unless the reputation passes a requirement of 10 or more */
	lf_quest_lists_set_accepted(lists, NULL);
	g_assert_cmpstr(lf_quest_lists_pick_social_quest(lists, random, LF_SOCIAL_GROUP_MERCHANTS, 0),
	                ==, "K0C01Y95");
	lf_td_rm_rf(root);
}

/* ------------------------------------------------------------------ */
/* sites                                                               */
/* ------------------------------------------------------------------ */

static void
test_sites_types(void)
{
	LfLocationSummary summary;

	g_assert_cmpint(lf_quest_sites_wanted_type(15, 0), ==, 15);
	g_assert_cmpint(lf_quest_sites_wanted_type(-1, 0), ==, LF_QUEST_SITES_ANY_VALID);
	g_assert_cmpint(lf_quest_sites_wanted_type(-1, 1), ==, LF_QUEST_SITES_ANY_HOUSE);
	g_assert_cmpint(lf_quest_sites_wanted_type(-1, 2), ==, LF_QUEST_SITES_ANY_SHOP);

	g_assert_true(lf_quest_sites_type_matches(15, 15));
	g_assert_false(lf_quest_sites_type_matches(14, 15));
	g_assert_true(lf_quest_sites_type_matches(17, LF_QUEST_SITES_ANY_HOUSE));
	g_assert_false(lf_quest_sites_type_matches(21, LF_QUEST_SITES_ANY_HOUSE));
	g_assert_true(lf_quest_sites_type_matches(9, LF_QUEST_SITES_ANY_SHOP));
	g_assert_false(lf_quest_sites_type_matches(3, LF_QUEST_SITES_ANY_SHOP));    /* banks are not shops */
	g_assert_true(lf_quest_sites_type_matches(3, LF_QUEST_SITES_ANY_VALID));
	g_assert_false(lf_quest_sites_type_matches(16, LF_QUEST_SITES_ANY_VALID));  /* palaces are not */

	g_assert_true(lf_quest_sites_player_at_building_type(11, 202, 11, 0));
	g_assert_true(lf_quest_sites_player_at_building_type(11, 202, 11, 202));
	g_assert_false(lf_quest_sites_player_at_building_type(11, 202, 11, 203));
	g_assert_true(lf_quest_sites_player_at_building_type(18, 0, -1, 1));
	g_assert_false(lf_quest_sites_player_at_building_type(18, 0, -1, 2));
	g_assert_false(lf_quest_sites_player_at_building_type(18, 0, -1, 7));
	g_assert_true(lf_quest_sites_player_at_building_type(15, 0, 15, 0));

	g_assert_true(lf_quest_sites_is_residence(17));
	g_assert_false(lf_quest_sites_is_residence(21));
	g_assert_true(lf_quest_sites_is_dungeon_location(LF_LOCATION_TYPE_GRAVEYARD));
	g_assert_false(lf_quest_sites_is_dungeon_location(LF_LOCATION_TYPE_TOWN_CITY));

	memset(&summary, 0, sizeof(summary));
	summary.location_type = LF_LOCATION_TYPE_DUNGEON_KEEP;
	summary.dungeon_type = LF_DUNGEON_TYPE_RUINED_CASTLE;
	g_assert_true(lf_quest_sites_dungeon_matches(&summary, -1));
	g_assert_true(lf_quest_sites_dungeon_matches(&summary, 11));
	g_assert_false(lf_quest_sites_dungeon_matches(&summary, 6));
	summary.dungeon_type = (LfDungeonType)17;
	g_assert_false(lf_quest_sites_dungeon_matches(&summary, -1));
	summary.location_type = LF_LOCATION_TYPE_TOWN_CITY;
	summary.dungeon_type = LF_DUNGEON_TYPE_CRYPT;
	g_assert_false(lf_quest_sites_dungeon_matches(&summary, 0));
}

/* the RMB fixture under Sentinel Docks' block names: buildings, merge, markers */
static void
test_sites_collect_buildings(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfLocation) town = NULL;
	g_autoptr(LfLocation) keep = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GPtrArray) found = NULL;
	g_autoptr(GArray) spawn = NULL;
	g_autoptr(GArray) item = NULL;
	g_autoptr(GError) error = NULL;
	const gchar * const *names;
	const LfQuestSiteBuilding *b;
	guint n;

	maps = lf_tm_open_fixture();
	town = lf_maps_file_get_location(maps, 0, 0, &error);
	g_assert_no_error(error);
	names = lf_location_get_block_names(town, &n);
	g_assert_cmpuint(n, ==, 3);
	bytes = lf_tm6_quest_blocks(names);
	blocks = lf_blocks_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	found = lf_quest_sites_collect_buildings(town, blocks);
	g_assert_cmpuint(found->len, ==, 12);

	/* block 0: the tavern took the town's one MAPS.BSA tavern record */
	b = (const LfQuestSiteBuilding *)g_ptr_array_index(found, 0);
	g_assert_cmpint(b->key, ==, lf_building_directory_make_key(0, 0, 0));
	g_assert_cmpint(b->building_type, ==, LF_BUILDING_TYPE_TAVERN);
	g_assert_cmpint(b->faction_id, ==, 42);
	g_assert_cmpint(b->quality, ==, 17);
	g_assert_cmpuint(b->name_seed, ==, 500);
	g_assert_cmpuint(b->spawn_markers->len, ==, 1);
	g_assert_cmpuint(b->item_markers->len, ==, 1);
	g_assert_cmpfloat_with_epsilon(g_array_index(b->spawn_markers, LfQuestMarker, 0).position[0],
	                               100.0f * LF_WORLD_SCALE, 1e-4);
	g_assert_cmpfloat_with_epsilon(g_array_index(b->spawn_markers, LfQuestMarker, 0).position[2],
	                               -200.0f * LF_WORLD_SCALE, 1e-4);
	g_assert_true(lf_quest_site_building_has_markers(b));

	/* the guild hall keeps its own data (the pool has no hall) */
	b = (const LfQuestSiteBuilding *)g_ptr_array_index(found, 1);
	g_assert_cmpint(b->building_type, ==, LF_BUILDING_TYPE_GUILD_HALL);
	g_assert_cmpint(b->faction_id, ==, 202);
	g_assert_cmpint(b->quality, ==, 9);
	g_assert_cmpuint(b->item_markers->len, ==, 0);

	/* the house has an item marker only; the alchemist none */
	b = (const LfQuestSiteBuilding *)g_ptr_array_index(found, 2);
	g_assert_cmpuint(b->spawn_markers->len, ==, 0);
	g_assert_cmpuint(b->item_markers->len, ==, 1);
	b = (const LfQuestSiteBuilding *)g_ptr_array_index(found, 3);
	g_assert_false(lf_quest_site_building_has_markers(b));

	/* block 1's tavern: the pool is used up, the block's own data stays */
	b = (const LfQuestSiteBuilding *)g_ptr_array_index(found, 4);
	g_assert_cmpint(b->key, ==, lf_building_directory_make_key(1, 0, 0));
	g_assert_cmpint(b->faction_id, ==, 0);
	g_assert_cmpuint(b->name_seed, ==, 11);

	/* dungeon markers: none in a location without a dungeon */
	spawn = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
	item = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
	g_assert_false(lf_quest_sites_collect_dungeon_markers(town, blocks, spawn, item));
	keep = lf_maps_file_get_location(maps, 0, 1, &error);
	g_assert_no_error(error);
	g_assert_true(lf_quest_sites_collect_dungeon_markers(keep, blocks, spawn, item));
	g_assert_cmpuint(spawn->len, ==, 0);
}

/* ------------------------------------------------------------------ */
/* held offers in the machine                                          */
/* ------------------------------------------------------------------ */

static void
test_machine_held(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) runs = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;
	guint before;
	guint i;

	world = lf_tqm_world_new();
	machine = lf_quest_machine_new(LF_QUEST_WORLD(world));
	lf_quest_machine_set_loader(machine, lf_tqm_loader, NULL, NULL);
	quest = lf_tqm_parse(lf_tqm_quest_main);

	uid = lf_quest_machine_prepare_quest(machine, quest, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, >, 0);
	g_assert_true(lf_quest_machine_is_held(machine, uid));
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_SCHEDULED);
	g_assert_nonnull(lf_quest_machine_get_binding(machine, uid, "inn"));
	g_assert_cmpuint(lf_quest_machine_get_start_time(machine, uid), ==, world->time);

	/* a held run neither ticks nor saves */
	before = lf_tqm_world_count(world, "message:");
	for (i = 0; i < 5; i++)
		lf_quest_machine_tick(machine);
	g_assert_true(lf_quest_machine_is_held(machine, uid));
	g_assert_cmpuint(lf_tqm_world_count(world, "message:"), ==, before);
	state = lf_quest_machine_save_state(machine);
	runs = g_variant_lookup_value(state, "quests", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(runs), ==, 0);

	/* release starts it */
	g_assert_true(lf_quest_machine_release_quest(machine, uid));
	g_assert_false(lf_quest_machine_release_quest(machine, uid));
	g_assert_false(lf_quest_machine_is_held(machine, uid));
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_ACTIVE);
	g_assert_false(lf_quest_machine_discard_quest(machine, uid));

	/* discard drops another without a trace */
	g_clear_object(&quest);
	quest = lf_tqm_parse(lf_tqm_quest_sub);
	uid = lf_quest_machine_prepare_quest(machine, quest, &error);
	g_assert_no_error(error);
	lf_tqm_world_clear_log(world);
	g_assert_true(lf_quest_machine_discard_quest(machine, uid));
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_NONE);
	lf_tqm_world_assert_logged(world, "ended:TQSUB");
	g_assert_cmpuint(lf_tqm_world_count(world, "reputation:"), ==, 0);
	g_assert_cmpuint(lf_quest_machine_get_start_time(machine, uid), ==, 0);
}

/* ------------------------------------------------------------------ */
/* the session world                                                   */
/* ------------------------------------------------------------------ */

/* a town quest end to end: sites, NPC, item, foes, click, reward */
static void
test_world_town_quest(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) finished = NULL;
	g_auto(GStrv) messages = NULL;
	g_autoptr(GPtrArray) log = NULL;
	const LfQuestBinding *inn;
	const LfQuestBinding *home;
	const LfQuestBinding *keeper;
	LfLootSystem *loot;
	LfContainer *container;
	LfNpcManager *npcs;
	LfNpc *npc;
	LfEntity *player;
	guint64 uid;
	guint64 container_id;
	gint gold;
	gfloat feet[3];
	guint i;

	(void)data;
	uid = start(f, "TQTOWN");
	inn = binding(f, uid, "inn");
	home = binding(f, uid, "home");
	keeper = binding(f, uid, "keeper");

	/* the places are buildings of the town the player is in */
	g_assert_cmpint(inn->site_kind, ==, LF_QUEST_SITE_BUILDING);
	g_assert_cmpint(inn->map_x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(inn->map_y, ==, LF_TS_TOWN_Y);
	g_assert_cmpstr(inn->location_name, ==, LF_TS_TOWN_NAME);
	g_assert_nonnull(inn->region_name);
	/* named by the building directory: without FALL.EXE "<town> <type>" */
	g_assert_cmpstr(inn->name, ==, LF_TS_TOWN_NAME " Tavern");
	g_assert_cmpint(home->site_kind, ==, LF_QUEST_SITE_BUILDING);
	g_assert_cmpstr(home->place_name, ==, home->name);
	{
		guint bx;
		guint by;
		guint record;

		lf_building_directory_split_key(inn->building, &bx, &by, &record);
		g_assert_cmpuint(record, ==, TAVERN);
		g_assert_cmpuint(bx, ==, 0);
		lf_building_directory_split_key(home->building, &bx, &by, &record);
		g_assert_cmpuint(bx, ==, 2);
	}

	/* the innkeeper: a merchant with a name and a home in the town */
	g_assert_cmpint(keeper->faction_id, ==, 510);
	g_assert_cmpint(keeper->gender, ==, LF_QUEST_GENDER_MALE);
	g_assert_nonnull(keeper->name);
	g_assert_cmpint(keeper->site_kind, ==, LF_QUEST_SITE_BUILDING);
	g_assert_cmpstr(keeper->location_name, ==, LF_TS_TOWN_NAME);
	npc = lf_quest_session_world_get_person(f->qworld, uid, resource(f, uid, "keeper"));
	g_assert_nonnull(npc);
	g_assert_cmpstr(lf_npc_get_name(npc), ==, keeper->name);
	g_assert_cmpuint(lf_npc_get_load_id(npc), ==, LF_QUEST_PERSON_LOAD_ID(uid, resource(f, uid, "keeper")));

	/* the start-up task ran: the journal names the places, macros expanded */
	run(f, 12);
	log = lf_quest_machine_get_log(f->machine, uid);
	g_assert_cmpuint(log->len, ==, 1);
	g_assert_nonnull(strstr(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->lines[0], "3E 405"));
	g_assert_nonnull(strstr(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->lines[0], LF_TS_TOWN_NAME));
	g_assert_nonnull(strstr(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->lines[0], keeper->name));

	/* outside: nobody is placed yet */
	npcs = lf_session_get_npcs(f->session);
	g_assert_null(lf_npc_manager_find(npcs, lf_npc_get_load_id(npc)));

	/* the house: the letter waits at its item marker, the rats spawn */
	enter_site(f, home);
	loot = lf_session_get_loot(f->session);
	container_id = LF_QUEST_ITEM_LOAD_ID(uid, resource(f, uid, "note"));
	container = lf_loot_system_find(loot, container_id);
	g_assert_nonnull(container);
	lf_container_get_position(container, feet);
	g_assert_cmpfloat_with_epsilon(feet[0], 4.0f, 1e-4);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(container)), ==, 1);
	{
		guint64 foe_uid;
		guint foes;
		LfEntityManager *entities;

		entities = lf_session_get_entities(f->session);
		foes = 0;
		for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
			if (lf_quest_session_world_find_foe(f->qworld,
			        lf_entity_get_load_id(lf_entity_manager_get_entity(entities, i)), &foe_uid, NULL) &&
			    foe_uid == uid)
				foes++;
		}
		g_assert_cmpuint(foes, ==, 2);
	}
	g_assert_false(lf_quest_world_player_has_item(LF_QUEST_WORLD(f->qworld),
	                                              lf_quest_machine_get_quest(f->machine, uid), uid,
	                                              resource(f, uid, "note")));
	g_assert_true(lf_loot_system_take(loot, container,
	                                  lf_item_collection_get_item(lf_container_get_items(container), 0)));
	g_assert_true(lf_quest_world_player_has_item(LF_QUEST_WORLD(f->qworld),
	                                             lf_quest_machine_get_quest(f->machine, uid), uid,
	                                             resource(f, uid, "note")));
	leave(f);

	/* the tavern: the innkeeper stands at the spawn marker */
	enter_site(f, inn);
	npc = lf_npc_manager_find(npcs, LF_QUEST_PERSON_LOAD_ID(uid, resource(f, uid, "keeper")));
	g_assert_nonnull(npc);
	lf_npc_get_position(npc, feet);
	g_assert_cmpfloat_with_epsilon(feet[0], 2.0f, 1e-4);
	g_assert_cmpint(lf_npc_get_building_key(npc), ==, inn->building);

	/* clicking him delivers the letter */
	player = LF_ENTITY(lf_session_get_player(f->session));
	gold = lf_entity_get_gold(player);
	g_assert_true(lf_npc_manager_click(npcs, f->session, npc, LF_ACTIVATION_MODE_TALK, &error));
	g_assert_no_error(error);
	run(f, 30);
	g_assert_true(lf_quest_machine_get_success(f->machine, uid) ||
	              lf_quest_machine_get_status(f->machine, uid) >= LF_QUEST_STATUS_COMPLETE);
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold + 10);
	g_assert_cmpint(lf_quest_world_get_reputation(LF_QUEST_WORLD(f->qworld), 510), ==, 7);
	g_assert_true(logged(f, "popup:"));
	messages = lf_quest_session_world_get_messages(f->qworld);
	g_assert_cmpuint(g_strv_length(messages), >=, 1);
	g_assert_nonnull(strstr(messages[g_strv_length(messages) - 1], " he nods"));
	g_assert_nonnull(strstr(messages[g_strv_length(messages) - 1], keeper->name));

	/* tombstoned: the journal moved to the notebook, the innkeeper left */
	run(f, 30);
	g_assert_cmpint(lf_quest_machine_get_status(f->machine, uid), ==, LF_QUEST_STATUS_TOMBSTONED);
	finished = lf_quest_session_world_get_finished_quests(f->qworld);
	g_assert_cmpuint(g_strv_length(finished), ==, 1);
	g_assert_null(lf_npc_manager_find(npcs, LF_QUEST_PERSON_LOAD_ID(uid, resource(f, uid, "keeper"))));
	g_assert_null(lf_quest_session_world_get_person(f->qworld, uid, resource(f, uid, "keeper")));
}

/* is_player_at / is_player_at_type in a building, and macros */
static void
test_world_where(
	Fx            *f,
	gconstpointer  data
){
	LfQuestWorld *w;
	const LfQuestBinding *inn;
	guint64 uid;
	gchar *value;

	(void)data;
	w = LF_QUEST_WORLD(f->qworld);
	uid = start(f, "TQTOWN");
	inn = binding(f, uid, "inn");
	g_assert_false(lf_quest_world_is_player_at(w, inn));
	g_assert_false(lf_quest_world_is_player_at_type(w, 0, 15, 0));
	enter_site(f, inn);
	g_assert_true(lf_quest_world_is_player_at(w, inn));
	g_assert_true(lf_quest_world_is_player_at_type(w, 0, 15, 0));
	g_assert_true(lf_quest_world_is_player_at_type(w, 0, -1, 0));
	g_assert_false(lf_quest_world_is_player_at_type(w, 0, -1, 1));
	g_assert_false(lf_quest_world_is_player_at_type(w, 1, -1, 0));
	g_assert_false(lf_quest_world_is_player_at(w, binding(f, uid, "home")));
	g_assert_cmpint(lf_quest_world_get_travel_minutes(w, inn), >=, 0);

	/* the quest's pronouns follow its person; the player's name */
	value = lf_quest_world_expand_macro(w, lf_quest_machine_get_quest(f->machine, uid), uid, "%g2");
	g_assert_cmpstr(value, ==, "him");
	g_free(value);
	value = lf_quest_world_expand_macro(w, lf_quest_machine_get_quest(f->machine, uid), uid, "%pcn");
	g_assert_cmpstr(value, ==, lf_session_get_player_name(f->session));
	g_free(value);
	value = lf_quest_world_expand_macro(w, lf_quest_machine_get_quest(f->machine, uid), uid, "%qdt");
	g_assert_nonnull(value);
	g_assert_true(g_str_has_suffix(value, "3E 405"));
	g_free(value);
	value = lf_quest_world_expand_macro(w, lf_quest_machine_get_quest(f->machine, uid), uid, "%zzz");
	g_assert_null(value);

	/* ui.quest-clocks-as-countdown reaches the machine at run time */
	g_object_set(lf_session_get_config(f->session), "ui-quest-clocks-as-countdown", TRUE, NULL);
	g_assert_true(f->machine->clocks_countdown);
	g_object_set(lf_session_get_config(f->session), "ui-quest-clocks-as-countdown", FALSE, NULL);
	g_assert_false(f->machine->clocks_countdown);
	leave(f);
	g_assert_false(lf_quest_world_is_player_at(w, inn));
}

/* fixed places, remote dungeons and exteriors, an individual, reveal, teleport */
static void
test_world_far(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) keep = NULL;
	g_autoptr(GError) error = NULL;
	const LfQuestBinding *b;
	LfNpc *lord;
	guint64 uid;
	LfTravel *travel;

	(void)data;
	uid = start(f, "TQFAR");
	b = binding(f, uid, "docks");
	g_assert_cmpint(b->site_kind, ==, LF_QUEST_SITE_EXTERIOR);
	g_assert_cmpint(b->map_x, ==, LF_TS_TOWN_X);
	g_assert_cmpstr(b->name, ==, LF_TS_TOWN_NAME);
	b = binding(f, uid, "ruin");
	g_assert_cmpint(b->site_kind, ==, LF_QUEST_SITE_DUNGEON);
	g_assert_cmpint(b->map_x, ==, LF_TS_DUNGEON_X);
	b = binding(f, uid, "area");
	g_assert_cmpint(b->site_kind, ==, LF_QUEST_SITE_EXTERIOR);
	g_assert_cmpstr(b->name, ==, LF_TS_DUNGEON_NAME);

	/* the individual keeps the faction's name and is placed in the ruin */
	b = binding(f, uid, "lord");
	g_assert_cmpstr(b->name, ==, "Lord Fixture");
	g_assert_cmpint(b->faction_id, ==, 206);
	g_assert_cmpstr(b->faction_name, ==, "Lord Fixture");
	run(f, 12);

	/* reveal: the keep shows on the travel map */
	travel = lf_session_get_travel(f->session);
	keep = lf_maps_file_get_location(lf_world_get_maps(lf_session_get_world(f->session)), 0, 1, &error);
	g_assert_no_error(error);
	g_assert_true(lf_travel_is_discovered(travel, lf_location_get_summary(keep)));

	/* the teleport task moves the player into the ruin, where the lord waits */
	g_assert_true(lf_quest_machine_set_task(f->machine, uid, "go", TRUE));
	run(f, 30);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_DUNGEON);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(lf_session_get_world(f->session))), ==,
	                LF_TS_DUNGEON_NAME);
	g_assert_true(logged(f, "popup:Off to"));
	lord = lf_npc_manager_find(lf_session_get_npcs(f->session),
	                           LF_QUEST_PERSON_LOAD_ID(uid, resource(f, uid, "lord")));
	g_assert_nonnull(lord);
	g_assert_cmpstr(lf_npc_get_name(lord), ==, "Lord Fixture");

	/* a second remote dungeon quest finds the ruin taken: no site left */
	g_assert_cmpuint(lf_quest_machine_start_quest_by_name(f->machine, "M0C00Y90", &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* a fixed dungeon by location id, and "pc at" it */
static void
test_world_fixed_dungeon(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) keep = NULL;
	g_autoptr(GError) error = NULL;
	const LfQuestBinding *b;
	guint64 uid;

	(void)data;
	uid = start(f, "TQKEEP");
	b = binding(f, uid, "keep");
	g_assert_cmpint(b->site_kind, ==, LF_QUEST_SITE_DUNGEON);
	g_assert_cmpstr(b->name, ==, LF_TS_DUNGEON_NAME);
	g_assert_cmpint(b->map_x, ==, LF_TS_DUNGEON_X);
	run(f, 12);
	g_assert_false(lf_quest_machine_is_task_set(f->machine, uid, "there"));
	keep = lf_maps_file_get_location(lf_world_get_maps(lf_session_get_world(f->session)), 0, 1, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(lf_session_get_world(f->session), keep, FALSE, &error));
	g_assert_no_error(error);
	run(f, 12);
	g_assert_true(lf_quest_machine_is_task_set(f->machine, uid, "there"));
	g_assert_true(lf_quest_world_is_player_at_type(LF_QUEST_WORLD(f->qworld), 1, -1, 0));
	g_assert_true(lf_quest_world_is_player_at_type(LF_QUEST_WORLD(f->qworld), 1, 11, 0));
	g_assert_false(lf_quest_world_is_player_at_type(LF_QUEST_WORLD(f->qworld), 1, 6, 0));
}

/* a questor of the Swords offers the joining quest; refusing and accepting */
static void
test_world_offers(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNpc) questor = NULL;
	g_autoptr(LfNpc) merchant = NULL;
	g_autoptr(LfNpc) nobody = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	g_auto(GStrv) offer = NULL;
	g_auto(GStrv) listed = NULL;
	g_autoptr(GPtrArray) log = NULL;
	const LfQuestBinding *giver;
	LfQuest *quest;
	guint64 uid;

	(void)data;
	questor = lf_npc_new(LF_NPC_KIND_STATIC, 777);
	lf_npc_set_name(questor, "Gorm Testblade");
	lf_npc_set_faction_id(questor, SWORDS);
	lf_npc_set_appearance(questor, LF_RACE_NORD, LF_MOBILE_GENDER_MALE, 182, 3, 0);

	name = lf_quest_session_world_get_offer(f->qworld, questor, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(name, ==, "M0C00Y90");
	listed = lf_quest_session_world_list_offers(f->qworld, questor);
	g_assert_cmpuint(g_strv_length(listed), ==, 1);

	/* prepared: bound to the questor, held, the offer names him */
	uid = lf_quest_session_world_prepare_offer(f->qworld, name, questor, &error);
	g_assert_no_error(error);
	g_assert_true(lf_quest_machine_is_held(f->machine, uid));
	giver = binding(f, uid, "giver");
	g_assert_cmpstr(giver->name, ==, "Gorm Testblade");
	g_assert_cmpint(giver->faction_id, ==, SWORDS);
	offer = lf_quest_machine_expand_message(f->machine, uid, LF_QUEST_MSG_ID_QUESTOR_OFFER, 0);
	g_assert_nonnull(strstr(offer[0], "Gorm Testblade"));
	g_assert_nonnull(strstr(offer[0], LF_TS_DUNGEON_NAME));
	g_assert_true(lf_quest_session_world_get_person(f->qworld, uid, resource(f, uid, "giver")) == questor);

	/* refused: gone, the questor is no quest person */
	g_assert_true(lf_quest_session_world_refuse_offer(f->qworld));
	g_assert_false(lf_quest_session_world_refuse_offer(f->qworld));
	g_assert_cmpint(lf_quest_machine_get_status(f->machine, uid), ==, LF_QUEST_STATUS_NONE);
	g_assert_false(lf_npc_get_quest_person(questor, NULL, NULL));
	g_assert_null(lf_quest_session_world_get_person(f->qworld, uid, 0));

	/* accepted: runs with the guild's faction for its reputation */
	uid = lf_quest_session_world_accept_offer(f->qworld, name, questor, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_quest_machine_get_status(f->machine, uid), ==, LF_QUEST_STATUS_ACTIVE);
	quest = lf_quest_machine_get_quest(f->machine, uid);
	g_assert_cmpint(lf_quest_get_faction_id(quest), ==, SWORDS);
	g_assert_true(lf_npc_get_quest_person(questor, NULL, NULL));
	run(f, 12);
	log = lf_quest_machine_get_log(f->machine, uid);
	g_assert_cmpuint(log->len, ==, 1);

	/* a merchant offers the merchants' one-time quest, once */
	merchant = lf_npc_new(LF_NPC_KIND_STATIC, 778);
	lf_npc_set_faction_id(merchant, MERCHANTS);
	g_clear_pointer(&name, g_free);
	name = lf_quest_session_world_get_offer(f->qworld, merchant, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(name, ==, "K0C01Y95");
	g_assert_cmpuint(lf_quest_session_world_accept_offer(f->qworld, name, merchant, &error), >, 0);
	g_assert_no_error(error);
	g_clear_pointer(&name, g_free);
	name = lf_quest_session_world_get_offer(f->qworld, merchant, &error);
	g_assert_null(name);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* people of no group have no work */
	nobody = lf_npc_new(LF_NPC_KIND_STATIC, 779);
	g_assert_null(lf_quest_session_world_get_offer(f->qworld, nobody, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_quest_session_world_accept_offer(f->qworld, "NOSUCHQ", nobody, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* clicks: quest persons take them; muted ones and strangers do not */
static void
test_world_clicks(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNpc) stranger = NULL;
	g_autoptr(GError) error = NULL;
	LfNpc *keeper;
	guint64 uid;
	guint index;

	(void)data;
	uid = start(f, "TQTOWN");
	run(f, 12);
	keeper = lf_quest_session_world_get_person(f->qworld, uid, resource(f, uid, "keeper"));
	g_assert_true(lf_quest_session_world_npc_clicked(f->qworld, keeper));
	stranger = lf_npc_new(LF_NPC_KIND_STATIC, 4242);
	lf_npc_set_faction_id(stranger, SWORDS);
	g_assert_false(lf_quest_session_world_npc_clicked(f->qworld, stranger));

	/* the hook: info clicks are not the quest's; talk clicks are */
	lf_npc_manager_add(lf_session_get_npcs(f->session), keeper);
	g_assert_true(lf_npc_manager_click(lf_session_get_npcs(f->session), f->session, keeper,
	                                   LF_ACTIVATION_MODE_INFO, &error));
	g_assert_no_error(error);

	/* muted: the click goes on to the talk */
	index = resource(f, uid, "keeper");
	{
		LfQuestRun *r;

		r = lf_quest_machine_find_run(f->machine, uid);
		r->resources[index].flags |= LF_QUEST_RESOURCE_FLAG_MUTED;
	}
	g_assert_false(lf_quest_session_world_npc_clicked(f->qworld, keeper));
}

/* quest items: use shows the "used" message, drops come back */
static void
test_world_items(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *item_uid = NULL;
	LfEntity *player;
	LfItem *note;
	LfLootSystem *loot;
	LfContainer *dropped;
	guint64 uid;
	gfloat feet[3];
	guint i;

	(void)data;
	uid = start(f, "TQTOWN");
	run(f, 6);
	player = LF_ENTITY(lf_session_get_player(f->session));
	lf_quest_world_give_item(LF_QUEST_WORLD(f->qworld), lf_quest_machine_get_quest(f->machine, uid),
	                         uid, resource(f, uid, "note"), -1, LF_QUEST_GIVE_PC_SILENTLY);
	note = NULL;
	for (i = 0; i < lf_item_collection_get_count(lf_entity_get_items(player)); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(lf_entity_get_items(player), i);
		if (lf_quest_session_world_is_quest_item(f->qworld, item))
			note = item;
	}
	g_assert_nonnull(note);

	/* using it reads it */
	g_assert_true(lf_quest_session_world_use_item(f->qworld, note));
	run(f, 12);
	g_assert_true(logged(f, "popup:The note says hello."));

	/* dropping it: back in the inventory (quests.can-drop-items off) */
	loot = lf_session_get_loot(f->session);
	lf_session_get_player_position(f->session, feet);
	g_object_ref(note);
	dropped = lf_loot_system_drop(loot, note, feet);
	g_assert_nonnull(dropped);
	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_string(event, "reason", "drop");
	item_uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(note));
	lf_hook_event_set_string(event, "uid", item_uid);
	lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	g_assert_nonnull(lf_item_collection_find(lf_entity_get_items(player), lf_item_get_uid(note)));
	g_assert_null(lf_item_collection_find(lf_container_get_items(dropped), lf_item_get_uid(note)));

	/* allowed: it stays where it fell */
	g_object_set(lf_session_get_config(f->session), "quests-can-drop-items", TRUE, NULL);
	dropped = lf_loot_system_drop(loot, note, feet);
	lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	g_assert_null(lf_item_collection_find(lf_entity_get_items(player), lf_item_get_uid(note)));
	g_assert_nonnull(lf_item_collection_find(lf_container_get_items(dropped), lf_item_get_uid(note)));
	g_object_unref(note);
}

/* reputation, legal reputation, notes, and the new game's reset */
static void
test_world_notebook_reset(
	Fx            *f,
	gconstpointer  data
){
	g_auto(GStrv) notes = NULL;
	LfQuestWorld *w;

	(void)data;
	w = LF_QUEST_WORLD(f->qworld);
	lf_quest_world_change_reputation(w, SWORDS, 12);
	lf_quest_world_change_reputation(w, SWORDS, 200);
	g_assert_cmpint(lf_quest_world_get_reputation(w, SWORDS), ==, LF_REPUTATION_MAX);
	lf_quest_world_change_legal_reputation(w, -3);

	lf_quest_session_world_add_note(f->qworld, "Buy bread\nand cheese");
	lf_quest_session_world_add_note(f->qworld, "Second");
	notes = lf_quest_session_world_get_notes(f->qworld);
	g_assert_cmpuint(g_strv_length(notes), ==, 2);
	g_assert_cmpstr(notes[0], ==, "Buy bread\nand cheese");
	g_assert_true(lf_quest_session_world_remove_note(f->qworld, 1));
	g_assert_false(lf_quest_session_world_remove_note(f->qworld, 5));
	g_clear_pointer(&notes, g_strfreev);

	start(f, "TQTOWN");
	run(f, 6);
	g_assert_cmpuint(lf_quest_session_world_get_placement_count(f->qworld), >, 0);
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	notes = lf_quest_session_world_get_notes(f->qworld);
	g_assert_cmpuint(g_strv_length(notes), ==, 0);
	g_assert_cmpuint(lf_quest_session_world_get_placement_count(f->qworld), ==, 0);
}

/* the names of every run of the machine, oldest first, "," separated */
static gchar *
run_names(Fx *f)
{
	g_autofree guint64 *uids = NULL;
	GString *out;
	guint n;
	guint i;

	uids = lf_quest_machine_get_quest_uids(f->machine, &n);
	out = g_string_new(NULL);
	for (i = 0; i < n; i++) {
		LfQuest *quest;

		quest = lf_quest_machine_get_quest(f->machine, uids[i]);
		if (i > 0)
			g_string_append_c(out, ',');
		g_string_append(out, quest != NULL ? lf_quest_get_name(quest) : "?");
	}
	return g_string_free(out, FALSE);
}

/*
 * A second new game in the same session (the death screen without
 * saves, the title's New Game after Exit to title) starts the new
 * game's quests once: the old game's runs, globals and prompts go.
 */
static void
test_world_second_new_game(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *during = NULL;
	g_autofree gchar *second = NULL;
	g_autofree guint64 *uids = NULL;
	guint n;

	(void)data;
	/* the fixture's new game queued the start quests the data has */
	first = run_names(f);
	start(f, "TQTOWN");
	lf_quest_machine_set_global(f->machine, 3, TRUE);
	run(f, 6);
	during = run_names(f);
	g_assert_nonnull(strstr(during, "TQTOWN"));

	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	second = run_names(f);
	g_assert_cmpstr(second, ==, first);
	g_assert_false(lf_quest_machine_get_global(f->machine, 3));
	/* uids start over as in a fresh session */
	uids = lf_quest_machine_get_quest_uids(f->machine, &n);
	if (n > 0)
		g_assert_cmpuint(uids[0], ==, 1);
}

/* the save section keeps persons, placements, items and the notebook */
static void
test_world_save_load(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) notes = NULL;
	LfSaveGame *save;
	const LfQuestBinding *inn;
	LfNpc *keeper;
	guint64 uid;
	guint placements;

	(void)data;
	save = lf_session_get_save_game(f->session);
	uid = start(f, "TQTOWN");
	run(f, 12);
	lf_quest_session_world_add_note(f->qworld, "A note to keep");
	inn = binding(f, uid, "inn");
	enter_site(f, inn);
	g_assert_nonnull(lf_npc_manager_find(lf_session_get_npcs(f->session),
	                                     LF_QUEST_PERSON_LOAD_ID(uid, resource(f, uid, "keeper"))));
	placements = lf_quest_session_world_get_placement_count(f->qworld);
	g_assert_true(lf_save_game_save(save, "quests", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);

	/* a different state, then the save again */
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	g_assert_cmpuint(lf_quest_session_world_get_placement_count(f->qworld), ==, 0);
	g_assert_true(lf_save_game_load(save, "quests", &error));
	g_assert_no_error(error);
	run(f, 12);
	g_assert_cmpuint(lf_quest_session_world_get_placement_count(f->qworld), ==, placements);
	notes = lf_quest_session_world_get_notes(f->qworld);
	g_assert_cmpuint(g_strv_length(notes), ==, 1);
	keeper = lf_quest_session_world_get_person(f->qworld, uid, resource(f, uid, "keeper"));
	g_assert_nonnull(keeper);
	g_assert_cmpstr(lf_npc_get_name(keeper), ==, binding(f, uid, "keeper")->name);
	g_assert_nonnull(lf_npc_manager_find(lf_session_get_npcs(f->session), lf_npc_get_load_id(keeper)));
	g_assert_cmpint(lf_quest_machine_get_status(f->machine, uid), ==, LF_QUEST_STATUS_ACTIVE);
}

/* requests for what no subsystem performs */
static void
test_world_requests(
	Fx            *f,
	gconstpointer  data
){
	LfQuestWorld *w;
	LfQuestBinding none;

	(void)data;
	w = LF_QUEST_WORLD(f->qworld);
	/* since the M7 contract a video is a cinematic, not a request */
	lf_quest_world_play_media(w, LF_QUEST_MEDIA_VIDEO, 4, NULL);
	g_assert_cmpuint(lf_cinematics_get_pending_count(lf_session_get_cinematics(f->session)), ==, 1);
	lf_quest_world_player_effect(w, LF_QUEST_EFFECT_DISEASE, 3, NULL);
	lf_quest_world_player_effect(w, LF_QUEST_EFFECT_ENEMIES_CLEAR, 0, NULL);
	g_assert_cmpuint(f->requests->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(f->requests, 0), ==, "effect:disease");

	/* teleporting to nowhere fails quietly */
	lf_quest_binding_init(&none, NULL);
	g_assert_false(lf_quest_world_teleport(w, &none, -1));
	lf_quest_binding_clear(&none);
}

/* ------------------------------------------------------------------ */
/* windows                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
	gint answers[4];
	guint n;
} Answers;

static void
record_answer(
	gint     button,
	gpointer user_data
){
	Answers *a;

	a = (Answers *)user_data;
	a->answers[a->n++] = button;
}

static LfUiManager *
make_ui(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfUiManager *ui;

	ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	return ui;
}

static void
test_windows_message_box(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_auto(GStrv) lines = NULL;
	static const gchar *const first[] = { "<ce>First box", NULL };
	static const gchar *const second[] = { "Second box", "line two", NULL };
	static const gchar *const yes_no[] = { "Yes", "No", NULL };
	Answers a;
	LfUiFrame *button;

	(void)data;
	memset(&a, 0, sizeof(a));
	ui = make_ui(f);
	g_assert_true(lf_ui_message_box_show(ui, first, yes_no, record_answer, &a, NULL));
	g_assert_true(lf_ui_message_box_show(ui, second, NULL, record_answer, &a, NULL));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 2);
	lines = lf_ui_message_box_get_lines(ui);
	g_assert_cmpstr(lines[0], ==, "<ce>First box");
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "MessageBoxWindowButton1")));
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "MessageBoxWindowButton2")));

	/* No (a click on the second button), then the next box */
	button = lf_ui_manager_get_frame(ui, "MessageBoxWindowButton1");
	lf_ui_button_click(LF_UI_BUTTON(button), 0);
	g_assert_cmpuint(a.n, ==, 1);
	g_assert_cmpint(a.answers[0], ==, 1);
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 1);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_false(lf_ui_message_box_answer(ui, 0));     /* no buttons */

	/* a click anywhere closes a box without buttons */
	lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "MessageBoxWindowAnywhere")), 0);
	g_assert_cmpuint(a.n, ==, 2);
	g_assert_cmpint(a.answers[1], ==, -1);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_null(lf_ui_message_box_get_lines(ui));

	/* closing the window dismisses the head box and shows the next */
	g_assert_true(lf_ui_message_box_show(ui, first, yes_no, record_answer, &a, NULL));
	g_assert_true(lf_ui_message_box_show(ui, second, yes_no, record_answer, &a, NULL));
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_cmpint(a.answers[2], ==, -1);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_true(lf_ui_message_box_answer(ui, 0));
	g_assert_cmpint(a.answers[3], ==, 0);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
}

/* quest popups and prompts reach the message box through the routing */
static void
test_windows_quest_messages(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_auto(GStrv) lines = NULL;
	guint64 uid;

	(void)data;
	ui = make_ui(f);
	uid = start(f, "TQTOWN");
	run(f, 6);
	lf_quest_world_give_item(LF_QUEST_WORLD(f->qworld), lf_quest_machine_get_quest(f->machine, uid),
	                         uid, resource(f, uid, "note"), -1, LF_QUEST_GIVE_PC_SILENTLY);
	lf_quest_machine_item_used(f->machine, uid, resource(f, uid, "note"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	lines = lf_ui_message_box_get_lines(ui);
	g_assert_cmpstr(lines[0], ==, "The note says hello.");
	g_assert_true(lf_ui_message_box_answer(ui, -1));
}

static void
test_windows_journal(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfUiFrame *text;

	(void)data;
	ui = make_ui(f);
	start(f, "TQTOWN");
	run(f, 12);
	lf_quest_session_world_add_note(f->qworld, "My own note");
	g_assert_true(lf_ui_quest_journal_window_open(ui, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL));
	g_assert_cmpuint(lf_ui_quest_journal_window_get_entry_count(ui), ==, 1);
	text = lf_ui_manager_get_frame(ui, "QuestJournalWindowText");
	g_assert_nonnull(text);
	g_assert_nonnull(strstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(text)), "Sentinel"));

	/* the dialog button: finished quests (none), then the notebook */
	lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "QuestJournalWindowDialog")), 0);
	g_assert_cmpuint(lf_ui_quest_journal_window_get_entry_count(ui), ==, 0);
	lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "QuestJournalWindowDialog")), 0);
	g_assert_cmpuint(lf_ui_quest_journal_window_get_entry_count(ui), ==, 1);
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(text)), ==, "My own note\n");
	g_assert_true(lf_ui_quest_journal_window_set_page(ui, LF_UI_QUEST_JOURNAL_PAGE_MESSAGES));
	g_assert_false(lf_ui_quest_journal_window_set_page(ui, (LfUiQuestJournalPage)9));
	lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "QuestJournalWindowExit")), 0);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL));
}

static void
test_windows_offer(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNpc) questor = NULL;
	g_auto(GStrv) lines = NULL;
	g_autofree guint64 *uids = NULL;
	guint n;

	(void)data;
	ui = make_ui(f);
	questor = lf_npc_new(LF_NPC_KIND_STATIC, 901);
	lf_npc_set_name(questor, "Gorm Testblade");
	lf_npc_set_faction_id(questor, SWORDS);

	/* refused */
	g_assert_true(lf_ui_quest_offer_window_open(ui, questor, &error));
	g_assert_no_error(error);
	lines = lf_ui_message_box_get_lines(ui);
	g_assert_nonnull(strstr(lines[0], "Gorm Testblade"));
	g_clear_pointer(&lines, g_strfreev);
	g_assert_true(lf_ui_message_box_answer(ui, 1));
	lines = lf_ui_message_box_get_lines(ui);
	g_assert_cmpstr(lines[0], ==, "<ce>Another time, then.");
	g_clear_pointer(&lines, g_strfreev);
	g_assert_true(lf_ui_message_box_answer(ui, -1));
	uids = lf_quest_machine_get_quest_uids(f->machine, &n);
	g_assert_cmpuint(n, ==, 0);
	g_clear_pointer(&uids, g_free);

	/* accepted */
	g_assert_true(lf_ui_quest_offer_window_open(ui, questor, &error));
	g_assert_true(lf_ui_message_box_answer(ui, 0));
	lines = lf_ui_message_box_get_lines(ui);
	g_assert_nonnull(lines);
	g_assert_true(g_str_has_prefix(lines[0], "<ce>Go to "));
	uids = lf_quest_machine_get_quest_uids(f->machine, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(lf_quest_machine_get_status(f->machine, uids[0]), ==, LF_QUEST_STATUS_ACTIVE);
	g_assert_true(lf_ui_message_box_answer(ui, -1));

	/* its dungeon is free again once the quest is over */
	g_assert_true(lf_quest_machine_end_quest(f->machine, uids[0]));
	run(f, 12);
	g_assert_cmpint(lf_quest_machine_get_status(f->machine, uids[0]), ==, LF_QUEST_STATUS_TOMBSTONED);

	/* the list box enhancement lists the guild's quests first */
	g_object_set(lf_session_get_config(f->session), "enhancements-guild-quest-list-box", TRUE, NULL);
	g_assert_true(lf_ui_quest_offer_window_open(ui, questor, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_OFFER));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "QuestOfferWindowEntry0")));
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "QuestOfferWindowEntry1")));
	lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "QuestOfferWindowEntry0")), 0);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_OFFER));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_true(lf_ui_message_box_answer(ui, 1));
	g_assert_true(lf_ui_message_box_answer(ui, -1));

	/* nobody offers nothing */
	{
		g_autoptr(LfNpc) nobody = NULL;

		nobody = lf_npc_new(LF_NPC_KIND_STATIC, 902);
		g_assert_false(lf_ui_quest_offer_window_open(ui, nobody, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m6-quests/lists/parse-name", test_lists_parse_name);
	g_test_add_func("/m6-quests/lists/pools", test_lists_pools);
	g_test_add_func("/m6-quests/sites/types", test_sites_types);
	g_test_add_func("/m6-quests/sites/collect-buildings", test_sites_collect_buildings);
	g_test_add_func("/m6-quests/machine/held", test_machine_held);
	g_test_add("/m6-quests/world/town-quest", Fx, NULL, fx_setup, test_world_town_quest, fx_teardown);
	g_test_add("/m6-quests/world/where", Fx, NULL, fx_setup, test_world_where, fx_teardown);
	g_test_add("/m6-quests/world/far", Fx, NULL, fx_setup, test_world_far, fx_teardown);
	g_test_add("/m6-quests/world/fixed-dungeon", Fx, NULL, fx_setup, test_world_fixed_dungeon,
	           fx_teardown);
	g_test_add("/m6-quests/world/offers", Fx, NULL, fx_setup, test_world_offers, fx_teardown);
	g_test_add("/m6-quests/world/clicks", Fx, NULL, fx_setup, test_world_clicks, fx_teardown);
	g_test_add("/m6-quests/world/items", Fx, NULL, fx_setup, test_world_items, fx_teardown);
	g_test_add("/m6-quests/world/notebook-reset", Fx, NULL, fx_setup, test_world_notebook_reset,
	           fx_teardown);
	g_test_add("/m6-quests/world/save-load", Fx, NULL, fx_setup, test_world_save_load, fx_teardown);
	g_test_add("/m6-quests/world/second-new-game", Fx, NULL, fx_setup, test_world_second_new_game,
	           fx_teardown);
	g_test_add("/m6-quests/world/requests", Fx, NULL, fx_setup, test_world_requests, fx_teardown);
	g_test_add("/m6-quests/windows/message-box", Fx, NULL, fx_setup, test_windows_message_box,
	           fx_teardown);
	g_test_add("/m6-quests/windows/quest-messages", Fx, NULL, fx_setup, test_windows_quest_messages,
	           fx_teardown);
	g_test_add("/m6-quests/windows/journal", Fx, NULL, fx_setup, test_windows_journal, fx_teardown);
	g_test_add("/m6-quests/windows/offer", Fx, NULL, fx_setup, test_windows_offer, fx_teardown);
	return g_test_run();
}
