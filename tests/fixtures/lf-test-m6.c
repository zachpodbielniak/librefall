/*
 * lf-test-m6.c - synthetic M6 game data: FACTION.TXT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-m6.h.  The FACTION.TXT layout follows the reader's own
 * test (test-formats-tables.c).
 */

#include <librefall.h>
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* invented factions; ids and fields chosen for the M6 rules */
static const gchar faction_text[] =
	"; invented factions for the M6 fixture\r\n"
	";\r\n"
	"\r\n"
	"#201\r\n"
	"\tname: Realm of Fixtures\r\n"
	"\ttype: 7\r\n"
	"\tregion: 1\r\n"
	"\tsgroup: 0\r\n"
	"\tggroup: 15\r\n"
	"\r\n"
	"\t#202\r\n"
	"\t\tname: Guild of Swords\r\n"
	"\t\ttype: 2\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 11\r\n"
	"\t\tenemy: 207\r\n"
	"\t\tflat: 182 3\r\n"
	"\t#203\r\n"
	"\t\tname: Guild of Sparks\r\n"
	"\t\ttype: 2\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 10\r\n"
	"\t\tflat: 182 4\r\n"
	"\t#204\r\n"
	"\t\tname: Temple of Testing\r\n"
	"\t\ttype: 9\r\n"
	"\t\trep: 5\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 17\r\n"
	"\t#205\r\n"
	"\t\tname: Merchants of Mock\r\n"
	"\t\ttype: 12\r\n"
	"\t\tsgroup: 1\r\n"
	"\t\tggroup: 4\r\n"
	"\t#206\r\n"
	"\t\tname: Lord Fixture\r\n"
	"\t\ttype: 4\r\n"
	"\t\tsgroup: 3\r\n"
	"\t\tggroup: 15\r\n"
	"\t\tally: 201\r\n"
	"\t#207\r\n"
	"\t\tname: Shadows of Stubs\r\n"
	"\t\ttype: 13\r\n"
	"\t\tsgroup: 4\r\n"
	"\t\tggroup: 4\r\n"
	"\t\tenemy: 202\r\n";

GBytes *
lf_tm6_faction_txt(void)
{
	return g_bytes_new_static(faction_text, strlen(faction_text));
}

void
lf_tm6_add_m6_data(const gchar *arena2)
{
	g_autoptr(GBytes) factions = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	factions = lf_tm6_faction_txt();
	path = g_build_filename(arena2, "FACTION.TXT", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(factions, NULL),
	                                  (gssize)g_bytes_get_size(factions), &error));
	g_assert_no_error(error);
}

/* --- U6.2 (society) block --- */

/* --- U6.3 (npcs) block --- */

/* --- U6.4 (talk) block --- */

/* --- U6.5 (economy) block --- */

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */

/* the building records of lf_tm6_quest_rmb(): type, faction, quality, seed */
typedef struct {
	guint8   type;
	guint16  faction;
	guint8   quality;
	guint16  seed;
	gint32   spawn[3];     /* x, y, z, or x = -1: none */
	gint32   item[3];
} TqBuilding;

static const TqBuilding tq_buildings[4] = {
	{ 15, 0, 5, 11, { 100, 0, 200 }, { 300, 0, 400 } },
	{ 11, 202, 9, 12, { 64, 0, 64 }, { -1, 0, 0 } },
	{ 17, 0, 3, 13, { -1, 0, 0 }, { 32, 0, 32 } },
	{ 0, 0, 1, 14, { -1, 0, 0 }, { -1, 0, 0 } }
};

/* one RMB flat record */
static void
tq_flat(
	GByteArray *b,
	gint32      x,
	gint32      y,
	gint32      z,
	guint16     archive,
	guint16     record
){
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u16(b, (guint16)(archive << 7 | record));
	lf_tw_i16(b, 0);
	lf_tw_u8(b, 0);
}

/* one RMB 3D object record of model @model_id at the origin */
static void
tq_model(
	GByteArray *b,
	guint32     model_id
){
	lf_tw_i16(b, (gint16)(model_id / 100));
	lf_tw_u8(b, (guint8)(model_id % 100));
	lf_tw_u8(b, 0);
	lf_tw_zeros(b, 12 + 8);
	lf_tw_zeros(b, 6 * 4);
	lf_tw_u32(b, 0);
	lf_tw_i16(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_zeros(b, 4 + 4 + 2);
}

/* an RMB record set header: models, flats, section 3, people, doors */
static void
tq_header(
	GByteArray *b,
	guint8      models,
	guint8      flats
){
	lf_tw_u8(b, models);
	lf_tw_u8(b, flats);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_zeros(b, 12);
}

GBytes *
lf_tm6_quest_rmb(void)
{
	GByteArray *b;
	gsize sizes;
	gsize start;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, 4);     /* buildings */
	lf_tw_u8(b, 0);     /* misc models */
	lf_tw_u8(b, 0);     /* misc flats */

	/* block positions */
	for (i = 0; i < 32; i++) {
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_i32(b, i < 4 ? (gint32)(i * 1024) : 0);
		lf_tw_i32(b, i < 4 ? 512 : 0);
		lf_tw_i32(b, 0);
	}
	/* building data: seed, 16 unknown bytes, faction, sector, location id, type, quality */
	for (i = 0; i < 32; i++) {
		if (i < 4) {
			lf_tw_u16(b, tq_buildings[i].seed);
			lf_tw_zeros(b, 16);
			lf_tw_u16(b, tq_buildings[i].faction);
			lf_tw_i16(b, 0);
			lf_tw_u16(b, 0);
			lf_tw_u8(b, tq_buildings[i].type);
			lf_tw_u8(b, tq_buildings[i].quality);
		} else {
			lf_tw_zeros(b, 26);
		}
	}
	lf_tw_zeros(b, 32 * 4);    /* section 2 */
	sizes = b->len;
	lf_tw_zeros(b, 32 * 4);

	lf_tw_zeros(b, 8);
	lf_tw_zeros(b, 256);       /* ground tiles */
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, 0xff);
	lf_tw_zeros(b, 4096);
	lf_tw_fixed(b, "TQ.RMB", 13);
	lf_tw_zeros(b, 32 * 13);

	for (i = 0; i < 4; i++) {
		guint8 flats;

		start = b->len;
		tq_header(b, 1, 0);
		tq_model(b, 1000);
		flats = (guint8)((tq_buildings[i].spawn[0] >= 0 ? 1 : 0) +
		                 (tq_buildings[i].item[0] >= 0 ? 1 : 0) + 1);
		tq_header(b, 0, flats);
		if (tq_buildings[i].spawn[0] >= 0)
			tq_flat(b, tq_buildings[i].spawn[0], tq_buildings[i].spawn[1],
			        tq_buildings[i].spawn[2], 199, 11);
		if (tq_buildings[i].item[0] >= 0)
			tq_flat(b, tq_buildings[i].item[0], tq_buildings[i].item[1],
			        tq_buildings[i].item[2], 199, 18);
		/* an editor flat that is no quest marker */
		tq_flat(b, 10, 0, 10, 199, 19);
		lf_tw_patch_u32(b, sizes + 4 * i, (guint32)(b->len - start));
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm6_quest_blocks(const gchar * const *names)
{
	g_autoptr(GPtrArray) records = NULL;
	guint n;
	guint i;

	n = g_strv_length((gchar **)names);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (i = 0; i < n; i++)
		g_ptr_array_add(records, lf_tm6_quest_rmb());
	return lf_tw_bsa_names(n, names, (GBytes * const *)records->pdata);
}

/* invented Quests-*.txt tables (made-up names and numbers) */
static const struct {
	const gchar *file;
	const gchar *text;
} tq_tables[] = {
	{ "Quests-Places.txt",
	  "-- invented test places\n"
	  "schema: *name,p1,p2,p3\n"
	  "tavern,       0, 15, 0\n"
	  "house,        0, -1, 1\n"
	  "guildhall,    0, 11, 0\n"
	  "dungeon,      1, -1, 0\n"
	  "ruinedcastle, 1, 11, 0\n"
	  "keepland,     2, 7, 0\n"
	  "docks,        1234, 0, -1\n"
	  "oldkeep,      4322, 0, -1\n" },
	{ "Quests-Foes.txt",
	  "schema: id,*name\n"
	  "0,   Rat\n" },
	{ "Quests-Items.txt",
	  "schema: *name,p1,p2\n"
	  "letter,  9, 5\n" },
	{ "Quests-Factions.txt",
	  "schema: *name,p1,p2,p3\n"
	  "Innkeeper,     0, 15, 0\n"
	  "Questor,       0, 21, 0\n"
	  "Lord_Fixture,  0, -1, 206\n" },
	{ "Quests-GlobalVars.txt",
	  "schema: id,*name\n"
	  "0, TestFlagA\n" },
	{ "Quests-StaticMessages.txt",
	  "schema: id,*name\n"
	  "0,    Message\n"
	  "1000, QuestorOffer\n"
	  "1001, RefuseQuest\n"
	  "1002, AcceptQuest\n"
	  "1003, QuestFail\n"
	  "1004, QuestComplete\n"
	  "1010, QuestLogEntry\n" }
};

/* invented quests: name, text */
static const struct {
	const gchar *name;
	const gchar *text;
} tq_quests[] = {
	{ "TQTOWN",
	  "Quest: TQTOWN\n"
	  "DisplayName: The Tavern Test\n"
	  "-- An invented quest for the hermetic tests.\n"
	  "\n"
	  "QRC:\n"
	  "\n"
	  "QuestorOffer:  [1000]\n"
	  "<ce>Take this note to _keeper_ at _inn_, %pcn.\n"
	  "\n"
	  "RefuseQuest:  [1001]\n"
	  "<ce>Pity.\n"
	  "\n"
	  "AcceptQuest:  [1002]\n"
	  "<ce>Hurry to ___inn_.\n"
	  "\n"
	  "QuestLogEntry:  [1010]\n"
	  "%qdt: I must find _keeper_ at _inn_ in __inn_.\n"
	  "\n"
	  "Message:  1011\n"
	  "_keeper_ reads the note and %g1 nods.\n"
	  "\n"
	  "Message:  1012\n"
	  "The note says hello.\n"
	  "\n"
	  "Message:  1013\n"
	  "Ask _keeper_ about the note.\n"
	  "\n"
	  "QBN:\n"
	  "Item _note_ letter used 1012\n"
	  "Item _reward_ gold range 10 to 10\n"
	  "\n"
	  "Person _keeper_ group Innkeeper male local anyInfo 1013\n"
	  "\n"
	  "Place _inn_ local tavern\n"
	  "Place _home_ local house\n"
	  "\n"
	  "Foe _rats_ is 2 Rat\n"
	  "\n"
	  "--\tQuest start-up:\n"
	  "\tlog 1010 step 0\n"
	  "\tplace npc _keeper_ at _inn_\n"
	  "\tplace item _note_ at _home_\n"
	  "\tplace foe _rats_ at _home_\n"
	  "\tadd dialog for person _keeper_\n"
	  "\trumor mill 1013\n"
	  "\n"
	  "_delivered_ task:\n"
	  "\ttoting _note_ and _keeper_ clicked saying 1011\n"
	  "\tgive pc _reward_\n"
	  "\tchange repute with _keeper_ by +7\n"
	  "\tend quest\n" },
	{ "TQFAR",
	  "Quest: TQFAR\n"
	  "QRC:\n"
	  "\n"
	  "Message:  1011\n"
	  "Off to ___ruin_.\n"
	  "\n"
	  "QBN:\n"
	  "Person _lord_ named Lord_Fixture\n"
	  "\n"
	  "Place _docks_ permanent docks\n"
	  "Place _ruin_ remote ruinedcastle\n"
	  "Place _area_ remote keepland\n"
	  "\n"
	  "--\tQuest start-up:\n"
	  "\tplace npc _lord_ at _ruin_\n"
	  "\treveal _area_\n"
	  "\n"
	  "variable _go_\n"
	  "\n"
	  "_travel_ task:\n"
	  "\twhen _go_\n"
	  "\tsay 1011\n"
	  "\tteleport pc to _ruin_\n" },
	{ "TQKEEP",
	  "Quest: TQKEEP\n"
	  "QRC:\n"
	  "Message:  1011\n"
	  "The keep.\n"
	  "\n"
	  "QBN:\n"
	  "Place _keep_ permanent oldkeep\n"
	  "\n"
	  "\tpc at _keep_ set _there_\n"
	  "\n"
	  "variable _there_\n" },
	{ "M0C00Y90",
	  "Quest: M0C00Y90\n"
	  "DisplayName: Swords Wanted\n"
	  "QRC:\n"
	  "\n"
	  "QuestorOffer:  [1000]\n"
	  "<ce>_giver_ needs rats culled at _den_.\n"
	  "\n"
	  "RefuseQuest:  [1001]\n"
	  "<ce>Another time, then.\n"
	  "\n"
	  "AcceptQuest:  [1002]\n"
	  "<ce>Go to _den_.\n"
	  "\n"
	  "QuestLogEntry:  [1010]\n"
	  "_giver_ wants _den_ cleared.\n"
	  "\n"
	  "QBN:\n"
	  "Person _giver_ group Questor\n"
	  "\n"
	  "Place _den_ remote dungeon\n"
	  "\n"
	  "Foe _rats_ is 2 Rat\n"
	  "\n"
	  "--\tQuest start-up:\n"
	  "\tlog 1010 step 0\n"
	  "\tplace foe _rats_ at _den_\n"
	  "\n"
	  "_cleared_ task:\n"
	  "\tkilled 2 _rats_\n"
	  "\tend quest\n" },
	{ "M0B00Y91", "Quest: M0B00Y91\nQRC:\nQuestorOffer:  [1000]\nWork for members.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "M0B20Y92", "Quest: M0B20Y92\nQRC:\nQuestorOffer:  [1000]\nWork for veterans.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "E0B00Y93", "Quest: E0B00Y93\nQRC:\nQuestorOffer:  [1000]\nWork for one divine.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "C0B00Y94", "Quest: C0B00Y94\nQRC:\nQuestorOffer:  [1000]\nWork for any temple.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "K0C01Y95", "Quest: K0C01Y95\nQRC:\nQuestorOffer:  [1000]\nTrade once.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "K0C30Y96", "Quest: K0C30Y96\nQRC:\nQuestorOffer:  [1000]\nTrade later.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "R0C00Y97", "Quest: R0C00Y97\nQRC:\nQuestorOffer:  [1000]\nCourtly work.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "Z0C00Y98", "Quest: Z0C00Y98\nQRC:\nQuestorOffer:  [1000]\nA summoning.\n\nQBN:\n\tlog 1000 step 0\n" },
	{ "M0A00Y99", "Quest: M0A00Y99\nQRC:\nQuestorOffer:  [1000]\nAn invitation.\n\nQBN:\n\tlog 1000 step 0\n" }
};

void
lf_tm6_write_quest_pack(const gchar *dir)
{
	g_autofree gchar *tables = NULL;
	g_autofree gchar *quests = NULL;
	guint i;

	tables = g_build_filename(dir, "Tables", NULL);
	quests = g_build_filename(dir, "Quests", NULL);
	g_assert_cmpint(g_mkdir_with_parents(tables, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(quests, 0700), ==, 0);
	for (i = 0; i < G_N_ELEMENTS(tq_tables); i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(GError) error = NULL;

		path = g_build_filename(tables, tq_tables[i].file, NULL);
		g_assert_true(g_file_set_contents(path, tq_tables[i].text, -1, &error));
		g_assert_no_error(error);
	}
	for (i = 0; i < G_N_ELEMENTS(tq_quests); i++) {
		g_autofree gchar *file = NULL;
		g_autofree gchar *path = NULL;
		g_autoptr(GError) error = NULL;

		file = g_strdup_printf("%s.txt", tq_quests[i].name);
		path = g_build_filename(quests, file, NULL);
		g_assert_true(g_file_set_contents(path, tq_quests[i].text, -1, &error));
		g_assert_no_error(error);
	}
}
